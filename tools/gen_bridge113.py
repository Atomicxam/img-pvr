#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
Generate pvr_srv_bridge_ddk113.h (userspace wire view of the PowerVR Services
DDK 1.13.5776728 bridge) and abi_check_ddk113.c (a compile-time proof that the
generated view matches the real kernel headers field by field).

Input: the DDK 1.13 source tree that the running kernel was built from, e.g.
  .../gpu_rgx/m1.13ED5776728
Only generated/<arch>/<group>_bridge/common_<group>_bridge.h is read; those
files are Dual MIT/GPLv2.

Nothing from the DDK is copied verbatim: only command numbers (facts about the
ABI) and a re-expressed, fixed-width description of each payload.

Usage:
  gen_bridge113.py <ddk-root> <out-header> <out-abi-check> [<out-error-header>]
"""

import os
import re
import sys

# Bridge group numbers, services/include/pvr_bridge.h and rgx_bridge.h (1.13).
GROUPS = [
    ("srvcore", 1),
    ("sync", 2),
    ("mm", 6),
    ("dmabuf", 11),
    ("cache", 13),
    ("rgxtq", 128),
    ("rgxcmp", 129),
    ("rgxta3d", 130),
    ("rgxhwperf", 134),
    ("rgxkicksync", 136),
    ("rgxtq2", 138),
]

# How each DDK type appears on the bridge wire for a 64-bit kernel.
# Widths were measured on the real headers (see FASE2 report), not guessed.
SCALARS = {
    "IMG_CHAR": ("char", 1),
    "IMG_BYTE": ("uint8_t", 1),
    "IMG_UINT8": ("uint8_t", 1),
    "IMG_UINT16": ("uint16_t", 2),
    "IMG_UINT32": ("uint32_t", 4),
    "IMG_UINT64": ("uint64_t", 8),
    "IMG_INT": ("int32_t", 4),
    "IMG_INT32": ("int32_t", 4),
    "IMG_INT64": ("int64_t", 8),
    "IMG_PID": ("uint32_t", 4),
    "IMG_HANDLE": ("uint64_t", 8),            # void * in the kernel
    "IMG_DEV_VIRTADDR": ("uint64_t", 8),      # struct { IMG_UINT64 }
    "IMG_DEVMEM_SIZE_T": ("uint64_t", 8),
    "IMG_DEVMEM_ALIGN_T": ("uint64_t", 8),
    "IMG_DEVMEM_OFFSET_T": ("uint64_t", 8),
    "PVRSRV_MEMALLOCFLAGS_T": ("uint32_t", 4),  # 4 without SUPPORT_VALIDATION
    "PDUMP_FLAGS_T": ("uint32_t", 4),
    "PVRSRV_ERROR": ("uint32_t", 4),          # enum
    "IMG_BOOL": ("uint32_t", 4),              # enum
    "PVRSRV_CACHE_OP": ("uint32_t", 4),       # enum
    "PDUMP_POLL_OPERATOR": ("uint32_t", 4),   # enum
    "PVRSRV_FENCE": ("int32_t", 4),
    "PVRSRV_TIMELINE": ("int32_t", 4),
}

# Composite DDK types that appear by value in a payload: kept opaque with the
# size measured from the real headers on this build configuration.
OPAQUE = {
    "RGX_HWPERF_BVNC": 160,
    "RGX_HWPERF_CONFIG_CNTBLK": 72,
}

STRUCT_RE = re.compile(
    r"^typedef struct PVRSRV_BRIDGE_(IN|OUT)_([A-Z0-9_]+)_TAG\s*$"
    r"(.*?)"
    r"^\}\s*__attribute__\s*\(\(\s*packed\s*\)\)\s*PVRSRV_BRIDGE_(?:IN|OUT)_[A-Z0-9_]+;",
    re.S | re.M,
)

FIELD_RE = re.compile(
    r"^\s*(?:const\s+)?(?:volatile\s+)?"
    r"([A-Za-z_][A-Za-z0-9_]*)\s*"
    r"(\*+)?\s*"
    r"([A-Za-z_][A-Za-z0-9_]*)"
    r"\s*(\[\s*([A-Za-z0-9_+* ]+)\s*\])?\s*;\s*$"
)


class Field:
    def __init__(self, ctype, name, count, note, opaque=False):
        self.ctype = ctype
        self.name = name
        self.count = count        # None for scalars
        self.note = note
        # opaque: the real field is a struct we re-expressed as a byte array,
        # so only the whole-field size can be compared, not element [0].
        self.opaque = opaque

    def decl(self):
        arr = "[%s]" % self.count if self.count else ""
        note = " /* %s */" % self.note if self.note else ""
        return "   %s %s%s;%s" % (self.ctype, self.name, arr, note)


def parse_fields(body, where):
    out = []
    for raw in body.splitlines():
        line = re.sub(r"/\*.*?\*/", "", raw).strip()
        if not line or line in ("{", "}"):
            continue
        m = FIELD_RE.match(line)
        if not m:
            raise SystemExit("%s: cannot parse field %r" % (where, raw))
        base, stars, name, _, count = m.groups()
        if stars:
            out.append(Field("uint64_t", name, None, "%s%s" % (base, stars)))
        elif base in SCALARS:
            out.append(Field(SCALARS[base][0], name, count, None))
        elif base in OPAQUE:
            out.append(Field("uint8_t", name, str(OPAQUE[base]), base, opaque=True))
        else:
            raise SystemExit("%s: unmapped type %r in %r" % (where, base, raw))
    return out


def parse_group(path, group):
    """Return (ids, structs). ids: [(FUNC, n)], structs: {(dir, NAME): [Field]}."""
    text = open(path, encoding="utf-8", errors="replace").read()

    ids = []
    pat = re.compile(
        r"^#define\s+PVRSRV_BRIDGE_%s_([A-Z0-9_]+)\s+"
        r"PVRSRV_BRIDGE_%s_CMD_FIRST\s*\+\s*(\d+)\s*$" % (group.upper(), group.upper()),
        re.M,
    )
    for m in pat.finditer(text):
        ids.append((m.group(1), int(m.group(2))))

    structs = {}
    for m in STRUCT_RE.finditer(text):
        direction, name, body = m.group(1), m.group(2), m.group(3)
        structs[(direction, name)] = parse_fields(
            body, "%s %s_%s" % (os.path.basename(path), direction, name))
    return ids, structs


HEADER_TOP = """/*
 * Generated by tools/gen_bridge113.py from the PowerVR Services DDK
 * 1.13.5776728 bridge headers (generated/rogue/<group>_bridge/
 * common_<group>_bridge.h, Copyright Imagination Technologies Ltd,
 * Dual MIT/GPLv2).  Do not edit.
 *
 * This is the *userspace wire view* of the bridge for a 64-bit kernel:
 * handles and user pointers are 8 bytes, enums are 4 bytes, every payload is
 * packed exactly as the kernel's CopyFromUser/CopyToUser expects it.
 *
 * The kernel reads sizeof(the server-side struct) out of its bridge buffer
 * regardless of in_data_size, so a payload that is one field short makes the
 * server read stale pool memory.  Every struct here is proved field by field
 * against the real headers by probe/abi_check_ddk113.c; do not hand-edit.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef PVR_SRV_BRIDGE_DDK113_H
#define PVR_SRV_BRIDGE_DDK113_H

#include <stdint.h>

/* services/include/pvrversion.h of the DDK the kernel was built from. */
#define DDK113_VERSION_MAJ 1U
#define DDK113_VERSION_MIN 13U
#define DDK113_VERSION_BUILD 5776728U
#define DDK113_VERSION_PACKED ((DDK113_VERSION_MAJ << 16) | DDK113_VERSION_MIN)

/* Bridge group ids (services/include/pvr_bridge.h, services/include/rgx_bridge.h). */
"""

HEADER_BOTTOM = """
#endif /* PVR_SRV_BRIDGE_DDK113_H */
"""


def parse_errors(root):
    """PVRSRV_ERROR is `PVRSRV_OK,` followed by pvrsrv_errors.h's PVRE() list,
    so the numeric value of each error is simply its position in that list."""
    path = os.path.join(root, "include", "pvrsrv_errors.h")
    names = ["PVRSRV_OK"]
    for m in re.finditer(r"^PVRE\(\s*([A-Z0-9_]+)\s*\)\s*$",
                         open(path, encoding="utf-8", errors="replace").read(),
                         re.M):
        names.append(m.group(1))
    if len(names) < 50:
        raise SystemExit("pvrsrv_errors.h: only %d entries, parse failed"
                         % len(names))
    return names


def opaque_asserts():
    """_Static_assert lines for the OPAQUE table, derived from the table.

    These sizes depend on the kernel configuration and until FASE 4 nothing
    checked them anywhere: this generator is a text parser, it never runs
    the preprocessor and so never sees config_kernel_user_mt6765.h.  The
    payloads that embed one of these types would have been silently the
    wrong size.  Generated from the table so the two cannot diverge.
    """
    return "".join(
        '_Static_assert(sizeof(%s) == %d, "%s");\n' % (t, n, t)
        for t, n in sorted(OPAQUE.items())
    )


def main():
    if len(sys.argv) not in (4, 5):
        raise SystemExit(__doc__)
    root, out_h, out_c = sys.argv[1:4]
    out_e = sys.argv[4] if len(sys.argv) == 5 else None

    h = [HEADER_TOP]
    for name, num in GROUPS:
        h.append("#define DDK113_BRIDGE_GROUP_%-10s %uU\n" % (name.upper(), num))
    h.append("\n")

    checks = []
    for group, _num in GROUPS:
        path = os.path.join(root, "generated", "rogue",
                            "%s_bridge" % group, "common_%s_bridge.h" % group)
        ids, structs = parse_group(path, group)

        h.append("/* ---- %s ---- */\n" % group)
        for func, n in ids:
            h.append("#define DDK113_BRIDGE_%s_%s %uU\n" % (group.upper(), func, n))
        h.append("\n")

        checks.append('/* ---- %s ---- */\n' % group)
        checks.append('#include "common_%s_bridge.h"\n' % group)
        for func, n in ids:
            checks.append(
                "_Static_assert(DDK113_BRIDGE_%s_%s == "
                "(uint32_t)(PVRSRV_BRIDGE_%s_%s), \"id %s.%s\");\n"
                % (group.upper(), func, group.upper(), func, group, func))

        for (direction, name) in sorted(structs):
            fields = structs[(direction, name)]
            sname = "ddk113_%s_%s" % (direction.lower(), name.lower())
            h.append("struct %s {\n" % sname)
            if not fields:
                h.append("   uint32_t ui32EmptyStructPlaceholder;\n")
            for f in fields:
                h.append(f.decl() + "\n")
            h.append("} __attribute__((packed));\n\n")

            real = "PVRSRV_BRIDGE_%s_%s" % (direction, name)
            checks.append(
                "_Static_assert(sizeof(struct %s) == sizeof(%s), \"size %s\");\n"
                % (sname, real, sname))
            for f in fields:
                checks.append(
                    "_Static_assert(offsetof(struct %s, %s) == offsetof(%s, %s), "
                    "\"offset %s.%s\");\n" % (sname, f.name, real, f.name,
                                              sname, f.name))
                arr = "[0]" if (f.count and not f.opaque) else ""
                checks.append(
                    "_Static_assert(sizeof(((struct %s *)0)->%s%s) == "
                    "sizeof(((%s *)0)->%s%s), \"width %s.%s\");\n"
                    % (sname, f.name, arr, real, f.name, arr, sname, f.name))

    h.append(HEADER_BOTTOM)
    with open(out_h, "w", encoding="utf-8") as fh:
        fh.write("".join(h))

    with open(out_c, "w", encoding="utf-8") as fh:
        fh.write(("""/*
 * Generated by tools/gen_bridge113.py.  Do not edit.
 *
 * Compile-time proof that pvr_srv_bridge_ddk113.h matches the real DDK 1.13
 * headers: every command id, every payload size, and every field offset and
 * width.  Build it against the kernel source tree that the device runs:
 *
 *   see probe/Makefile target `abi-check`
 *
 * It is a host-only test (nothing here talks to a device) and it compiles to
 * an empty object: all the work is in _Static_assert.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stddef.h>
#include <stdint.h>

#include <powervr/mem_types.h>
#include <powervr/pvrsrv_sync_ext.h>

#include "pvrversion.h"
#include "img_types.h"
#include "pvrsrv_error.h"
#include "pvrsrv_memallocflags.h"
#include "devicemem_typedefs.h"
#include "pvrsrv_device_types.h"
#include "pvrsrv_sync_km.h"
#include "cache_ops.h"
#include "pdump.h"
#include "pdumpdefs.h"
#include "rgx_bridge.h"
#include "rgx_fwif_shared.h"
#include "rgx_hwperf.h"

#include "pvr_srv_bridge_ddk113.h"

/* Types the generator folded into fixed-width fields. */
_Static_assert(sizeof(IMG_HANDLE) == 8, "IMG_HANDLE");
_Static_assert(sizeof(void *) == 8, "kernel pointer width");
_Static_assert(sizeof(PVRSRV_ERROR) == 4, "PVRSRV_ERROR");
_Static_assert(sizeof(IMG_BOOL) == 4, "IMG_BOOL");
_Static_assert(sizeof(IMG_DEV_VIRTADDR) == 8, "IMG_DEV_VIRTADDR");
_Static_assert(sizeof(IMG_DEVMEM_SIZE_T) == 8, "IMG_DEVMEM_SIZE_T");
_Static_assert(sizeof(IMG_DEVMEM_ALIGN_T) == 8, "IMG_DEVMEM_ALIGN_T");
_Static_assert(sizeof(PVRSRV_MEMALLOCFLAGS_T) == 4, "PVRSRV_MEMALLOCFLAGS_T");

/* Composite DDK types kept opaque, with the size baked in by the generator.
 * Config-dependent, so they are asserted rather than trusted. */
@OPAQUE_ASSERTS@
/* Group ids. */
_Static_assert(DDK113_BRIDGE_GROUP_SRVCORE == PVRSRV_BRIDGE_SRVCORE, "grp srvcore");
_Static_assert(DDK113_BRIDGE_GROUP_SYNC == PVRSRV_BRIDGE_SYNC, "grp sync");
_Static_assert(DDK113_BRIDGE_GROUP_MM == PVRSRV_BRIDGE_MM, "grp mm");
_Static_assert(DDK113_BRIDGE_GROUP_DMABUF == PVRSRV_BRIDGE_DMABUF, "grp dmabuf");
_Static_assert(DDK113_BRIDGE_GROUP_CACHE == PVRSRV_BRIDGE_CACHE, "grp cache");
_Static_assert(DDK113_BRIDGE_GROUP_RGXTQ == PVRSRV_BRIDGE_RGXTQ, "grp rgxtq");
_Static_assert(DDK113_BRIDGE_GROUP_RGXCMP == PVRSRV_BRIDGE_RGXCMP, "grp rgxcmp");
_Static_assert(DDK113_BRIDGE_GROUP_RGXTA3D == PVRSRV_BRIDGE_RGXTA3D, "grp rgxta3d");
_Static_assert(DDK113_BRIDGE_GROUP_RGXHWPERF == PVRSRV_BRIDGE_RGXHWPERF, "grp rgxhwperf");
_Static_assert(DDK113_BRIDGE_GROUP_RGXTQ2 == PVRSRV_BRIDGE_RGXTQ2, "grp rgxtq2");

/* Version, from the same tree. */
_Static_assert(DDK113_VERSION_MAJ == PVRVERSION_MAJ, "version maj");
_Static_assert(DDK113_VERSION_MIN == PVRVERSION_MIN, "version min");
_Static_assert(DDK113_VERSION_BUILD == PVRVERSION_BUILD, "version build");

""").replace("@OPAQUE_ASSERTS@", opaque_asserts()))
        fh.write("".join(checks))

        if out_e:
            errors = parse_errors(root)
            with open(out_e, "w", encoding="utf-8") as eh:
                eh.write("""/*
 * Generated by tools/gen_bridge113.py from the PowerVR Services DDK
 * 1.13.5776728 (include/pvrsrv_error.h + include/pvrsrv_errors.h,
 * Dual MIT/GPLv2).  Do not edit.
 *
 * PVRSRV_ERROR is `PVRSRV_OK = 0` followed by the PVRE() list, so each value
 * here is a position in that list.  Checked against the real enum by
 * probe/abi_check_ddk113.c.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef PVR_SRV_ERROR_DDK113_H
#define PVR_SRV_ERROR_DDK113_H

""")
                for i, n in enumerate(errors):
                    eh.write("#define DDK113_%s %uU\n" % (n, i))
                eh.write("\n#define DDK113_ERROR_COUNT %uU\n\n" % len(errors))
                eh.write("#define DDK113_ERROR_NAMES \\\n")
                eh.write(" \\\n".join('   "%s",' % n for n in errors))
                eh.write("\n\n#endif /* PVR_SRV_ERROR_DDK113_H */\n")
            fh.write("\n/* ---- PVRSRV_ERROR ---- */\n")
            fh.write('#include "pvr_srv_error_ddk113.h"\n')
            for n in errors:
                fh.write("_Static_assert(DDK113_%s == (uint32_t)%s, \"err %s\");\n"
                         % (n, n, n))

        fh.write("\nint pvr_abi_check_ddk113_ok(void);\n"
                 "int pvr_abi_check_ddk113_ok(void) { return 1; }\n")

    sys.stderr.write("wrote %s and %s\n" % (out_h, out_c))


if __name__ == "__main__":
    main()
