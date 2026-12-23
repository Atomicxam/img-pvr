#!/usr/bin/env python3
"""Enumerate every client-command layout consistent with what the firmware said.

Background
----------
The four client kick commands live in rgx_fwif_client.h, a user-mode-only DDK
header.  It is in neither the Samsung kernel drop nor the ChromiumOS
img-rogue/1.13 drop (checked: both ship rgx_fwif_shared.h and rgx_fwif_km.h and
no client header), so there is nothing to copy.  What we do have is eight exact
numbers, reported by the firmware on the device through
SRVCORE/ALIGNMENTCHECK and independently confirmed byte-for-byte in the stock
vendor libsrv_um.so (DDK 1.13@5776728, the same build as the kernel), where the
whole 43-word RGXFW_ALIGN_CHECKS_INIT array sits in .rodata:

    sizeof(RGXFWIF_CMDTA)        = 80    offsetof(sGeomRegs)  = 16
    sizeof(RGXFWIF_CMD3D)        = 320   offsetof(s3DRegs)    = 16
    sizeof(RGXFWIF_CMDTRANSFER)  = 152   offsetof(sTransRegs) = 0
    sizeof(RGXFWIF_CMD_COMPUTE)  = 32    offsetof(sCDMRegs)   = 0

Two numbers per command do not determine a layout.  This script says exactly
how underdetermined each one is: it takes the union of the fields known from
the recovered 1.11 layouts and from Mesa's 1.17 definitions, marks each field
present / absent / unknown with a reason, and enumerates every subset of the
unknown ones that reproduces both numbers under natural alignment.

The point is NOT to pick a winner.  A field in the wrong slot writes a device
address where the firmware expects something else, so a layout is only usable
once it is the unique survivor or has been confirmed directly.

Run:  python3 -I tools/derive_fwif_cmds.py [compute|transfer|ta|3d|all]
"""

import itertools
import sys

PRESENT, ABSENT, UNKNOWN = "present", "absent", "unknown"


class F:
    """A candidate field: name, size in bytes, status, and why."""

    def __init__(self, name, size, status, why):
        self.name, self.size, self.status, self.why = name, size, status, why

    def __repr__(self):
        return "%s:%d" % (self.name, self.size)


def layout_size(fields, start=0):
    """Offsets and total size with natural alignment; 8-byte struct alignment
    whenever any member is 8 bytes wide (RGXFW_ALIGN is 8)."""
    off = start
    offsets = []
    maxa = 1
    for f in fields:
        a = min(f.size, 8)
        maxa = max(maxa, a)
        off = (off + a - 1) // a * a
        offsets.append((f.name, off, f.size))
        off += f.size
    total = (off + maxa - 1) // maxa * maxa
    return offsets, total


def enumerate_cmd(title, want_size, want_regs_off, header, regs, trailing, notes):
    print("=" * 78)
    print("%s   target: sizeof = %d, offsetof(regs) = %d" % (title, want_size, want_regs_off))
    print("=" * 78)
    for n in notes:
        print("  note: %s" % n)

    def split(fields):
        fixed = [f for f in fields if f.status == PRESENT]
        unk = [f for f in fields if f.status == UNKNOWN]
        return fields, fixed, unk

    _, _, hdr_unk = split(header)
    _, _, regs_unk = split(regs)
    _, _, trl_unk = split(trailing)

    print("\n  fields taken as PRESENT:")
    for f in header + regs + trailing:
        if f.status == PRESENT:
            print("    %-34s %d  (%s)" % (f.name, f.size, f.why))
    print("  fields taken as ABSENT:")
    for f in header + regs + trailing:
        if f.status == ABSENT:
            print("    %-34s %d  (%s)" % (f.name, f.size, f.why))
    print("  fields of UNKNOWN presence (enumerated):")
    for f in hdr_unk + regs_unk + trl_unk:
        print("    %-34s %d  (%s)" % (f.name, f.size, f.why))

    def subsets(unk):
        for r in range(len(unk) + 1):
            for c in itertools.combinations(unk, r):
                yield set(id(x) for x in c)

    hits = []
    for hsel in subsets(hdr_unk):
        hf = [f for f in header if f.status == PRESENT or id(f) in hsel]
        _, hsize = layout_size(hf) if hf else ([], 0)
        if hsize != want_regs_off:
            continue
        for rsel in subsets(regs_unk):
            rf = [f for f in regs if f.status == PRESENT or id(f) in rsel]
            if not rf:
                continue
            _, rsize = layout_size(rf)
            for tsel in subsets(trl_unk):
                tf = [f for f in trailing if f.status == PRESENT or id(f) in tsel]
                _, total = layout_size(hf + rf + tf)
                if total == want_size:
                    hits.append((tuple(hf), tuple(rf), rsize, tuple(tf)))

    print("\n  layouts consistent with BOTH numbers: %d" % len(hits))
    if not hits:
        print("  -> none.  The field catalogue is wrong or incomplete; do not")
        print("     invent a field to make it fit.")
        return hits

    sizes = sorted({h[2] for h in hits})
    print("  -> sizeof(regs) is %s across them: %s"
          % ("PINNED" if len(sizes) == 1 else "AMBIGUOUS", sizes))
    for i, (hf, rf, rsize, tf) in enumerate(hits, 1):
        print("\n  candidate %d:  regs = %d bytes" % (i, rsize))
        offs, _ = layout_size(list(hf) + list(rf) + list(tf))
        for name, off, size in offs:
            tag = "regs." if any(name == f.name for f in rf) else ""
            print("      +%-4d %-2d  %s%s" % (off, size, tag, name))
    return hits


# ----------------------------------------------------------------- COMPUTE --
def cmd_compute():
    header = []  # offsetof(sCDMRegs)==0 proves there is no leading cmn
    regs = [
        F("tpu_border_colour_table", 8, PRESENT,
          "in both 1.11 and 1.17, unconditional"),
        F("tpu_yuv_csc_table", 8, UNKNOWN,
          "1.11 carries it; 1.17 drops it for a fixed heap offset, and 1.13 has "
          "no fixed-offset scheme at all (no FIXED_OFFSET/YUV_CSC anywhere in "
          "the drop), so it is probably carried"),
        F("cdm_cb_queue", 8, ABSENT, "feature CDM_USER_MODE_QUEUE not on this core"),
        F("cdm_cb_base", 8, ABSENT, "feature CDM_USER_MODE_QUEUE not on this core"),
        F("cdm_cb", 8, ABSENT, "feature CDM_USER_MODE_QUEUE not on this core"),
        F("cdm_ctrl_stream_base", 8, PRESENT,
          "no CDM_USER_MODE_QUEUE, and the firmware log mentions the CDM "
          "control stream explicitly"),
        F("cdm_context_state_base_addr", 8, UNKNOWN,
          "1.17 keeps it in the command; in 1.13 it is the first member of "
          "RGXFWIF_CDM_REGISTERS_CSWITCH (proven), so it may not be in the "
          "command at all"),
        F("tpu", 8, UNKNOWN,
          "1.11 has it as u64; 1.17 has it as u32 gated on BRN 49927, which "
          "rgxcore_km_22.87.104.18.h does not list"),
        F("tpu_u32", 4, UNKNOWN, "the 1.17 spelling of the same register"),
        F("cdm_resume_pds1", 4, UNKNOWN,
          "present in both, but 1.11 models it outside the register block"),
        F("cdm_item", 4, ABSENT, "feature COMPUTE_MORTON_CAPABLE not on this core"),
        F("compute_cluster", 4, ABSENT, "feature CLUSTER_GROUPING not on this core"),
        F("tpu_tag_cdm_ctrl", 4, ABSENT,
          "feature TPU_DM_GLOBAL_REGISTERS not on this core"),
        F("regs_padding", 4, UNKNOWN, "explicit tail padding, as in 1.17"),
    ]
    trailing = [
        F("flags", 4, PRESENT, "present in 1.11 and 1.17"),
        F("num_temp_regions", 4, UNKNOWN,
          "1.17 gates it on UNIFIED_STORE_VIRTUAL_PARTITIONING, which this core "
          "does not have, yet the 1.11 reconstruction found it mattered on the "
          "same GPU family"),
        F("stream_start_offset", 4, ABSENT, "feature CDM_USER_MODE_QUEUE absent"),
        F("execute_count", 4, ABSENT, "feature GPU_MULTICORE_SUPPORT absent"),
        F("cmd_padding", 4, UNKNOWN, "explicit tail padding"),
    ]
    return enumerate_cmd("RGXFWIF_CMD_COMPUTE", 32, 0, header, regs, trailing, [
        "offsetof(sCDMRegs) == 0 rules out a leading RGXFWIF_CMDCOMMON, so the "
        "FASE 3 candidate (1.17-shaped, cmn first) is dead.",
        "1.11's command was 64 bytes; 1.13's is 32, so roughly half of it went "
        "away.",
    ])


# ---------------------------------------------------------------- TRANSFER --
def cmd_transfer():
    header = []  # offsetof(sTransRegs)==0: no cmn, unlike 1.17
    regs = [
        F("isp_bgobjvals", 4, PRESENT, "in both 1.11 and 1.17"),
        F("usc_pixel_output_ctrl", 4, PRESENT, "in both"),
        F("usc_clear_register0", 4, PRESENT, "in both"),
        F("usc_clear_register1", 4, UNKNOWN, "1.11 has 4; count varies by core"),
        F("usc_clear_register2", 4, UNKNOWN, "1.11 has 4; count varies by core"),
        F("usc_clear_register3", 4, UNKNOWN, "1.11 has 4; count varies by core"),
        F("isp_mtile_size", 4, PRESENT, "in both"),
        F("isp_render_origin", 4, PRESENT, "in both"),
        F("isp_ctl", 4, PRESENT, "in both"),
        F("isp_aa", 4, PRESENT, "in both"),
        F("event_pixel_pds_info", 4, PRESENT, "in both"),
        F("event_pixel_pds_code", 4, UNKNOWN,
          "1.17 replaces it with a fixed PDS heap offset; 1.13 has no fixed "
          "offsets, so probably carried"),
        F("event_pixel_pds_data", 4, PRESENT, "in both"),
        F("isp_scissor_base", 8, UNKNOWN, "1.11 only"),
        F("isp_dbias_base", 8, UNKNOWN, "1.11 only"),
        F("isp_oclqry_base", 8, UNKNOWN, "1.11 only"),
        F("pds_bgnd0_base", 8, PRESENT, "in both"),
        F("pds_bgnd1_base", 8, PRESENT, "in both"),
        F("pds_bgnd2_base", 8, PRESENT, "in both"),
        F("pds_bgnd3_sizeinfo", 8, PRESENT, "in both"),
        F("isp_mtile_base", 8, PRESENT, "in both"),
        F("isp_render", 8, UNKNOWN, "1.11 observed as constant 3"),
        F("isp_rgn", 8, UNKNOWN, "1.11 lists it among unidentified words"),
        F("tpu_border_colour_table", 8, UNKNOWN, "carried by the TA/3D commands"),
        F("tpu_yuv_csc_table", 8, UNKNOWN, "no fixed-offset scheme in 1.13"),
        F("pbe_wordx_mrty_0", 8, PRESENT, "at least one render target"),
        F("pbe_wordx_mrty_1", 8, UNKNOWN, "1.11 has 3 words per target"),
        F("pbe_wordx_mrty_2", 8, UNKNOWN, "1.11 has 3 words per target"),
        F("pbe_wordx_mrty_3", 8, UNKNOWN, "second target"),
        F("pbe_wordx_mrty_4", 8, UNKNOWN, "second target"),
        F("pbe_wordx_mrty_5", 8, UNKNOWN, "second target"),
        F("pbe_wordx_mrty_6", 8, UNKNOWN, "third target"),
        F("pbe_wordx_mrty_7", 8, UNKNOWN, "third target"),
        F("pbe_wordx_mrty_8", 8, UNKNOWN, "third target"),
    ]
    trailing = [
        F("flags", 4, PRESENT, "present in 1.11 and 1.17"),
        F("cmd_padding", 4, UNKNOWN, "explicit tail padding, as in 1.17"),
    ]
    return enumerate_cmd("RGXFWIF_CMDTRANSFER", 152, 0, header, regs, trailing, [
        "offsetof(sTransRegs) == 0 means no leading cmn, unlike 1.17 where it "
        "is at 8.  1.11 also had the registers first.",
        "1.11's command was 208 bytes; 1.13's is 152.",
        "The unknown set here is large, so expect many survivors: the useful "
        "output is the set of possible sizeof(regs), not a layout.",
    ])


# ---------------------------------------------------------------- TA and 3D --
def cmd_ta():
    header = [
        F("cmn.frame_num", 4, PRESENT, "RGXFWIF_CMD_TA_3D_SHARED starts with it"),
        F("hw_rt_data", 4, PRESENT,
          "the firmware log prints 'RTD 0x%08x' on every TA kick"),
        F("pr_buffers_0", 4, PRESENT, "RGXFWIF_PRBUFFER_MAXSUPPORTED is 2 (proven)"),
        F("pr_buffers_1", 4, PRESENT, "RGXFWIF_PRBUFFER_MAXSUPPORTED is 2 (proven)"),
    ]
    regs = [
        F("vdm_ctrl_stream_base", 8, PRESENT, "in both"),
        F("tpu_border_colour_table", 8, PRESENT, "in both"),
        F("tpu_yuv_csc_table", 8, UNKNOWN, "no fixed-offset scheme in 1.13"),
        F("vdm_sync_pds_data", 8, UNKNOWN,
          "1.11 carries it; 1.17 uses a fixed PDS heap offset"),
        F("vdm_draw_indirect0", 8, ABSENT, "feature VDM_DRAWINDIRECT not on this core"),
        F("vdm_draw_indirect1", 4, ABSENT, "feature VDM_DRAWINDIRECT not on this core"),
        F("ppp_ctrl", 4, PRESENT, "in both"),
        F("te_psg", 4, PRESENT, "in both"),
        F("tpu", 4, UNKNOWN, "1.17 gates the u32 spelling on BRN 49927"),
        F("vdm_context_resume_task0_size", 4, PRESENT, "in both"),
        F("vdm_context_resume_task3_size", 4, UNKNOWN, "1.17 only"),
        F("pds_ctrl", 4, PRESENT, "1.11 found it mandatory on every kick"),
        F("view_idx", 4, UNKNOWN, "1.17 only"),
        F("pds_coeff_free_prog", 4, UNKNOWN, "1.17 only"),
        F("regs_padding", 4, UNKNOWN, "explicit tail padding"),
    ]
    trailing = [
        F("flags", 4, PRESENT, "FIRSTKICK/LASTKICK, printed by the firmware log"),
        F("partial_render_ta_3d_fence", 8, UNKNOWN, "an RGXFWIF_UFO, present in both"),
        F("dummy_rgnhdr_init_geom_regs", 8, ABSENT,
          "1.17 gates it on BRN 61484/66333; this core lists neither"),
        F("brn61484_66333_live_rt", 4, ABSENT, "same BRNs"),
        F("cmd_padding", 4, UNKNOWN, "explicit tail padding"),
    ]
    return enumerate_cmd("RGXFWIF_CMDTA", 80, 16, header, regs, trailing, [
        "offsetof(sGeomRegs) == 16 is exactly sizeof(RGXFWIF_CMD_TA_3D_SHARED) "
        "for PRBUFFER_MAXSUPPORTED == 2: frame_num + hw_rt_data + 2 pr_buffers. "
        "That pins the header; 1.11 instead put those fields at the end.",
        "So regs + trailing must come to 64 bytes.",
    ])


def cmd_3d():
    print("=" * 78)
    print("RGXFWIF_CMD3D   target: sizeof = 320, offsetof(s3DRegs) = 16")
    print("=" * 78)
    print("  The header is the same 16-byte RGXFWIF_CMD_TA_3D_SHARED as CMDTA,")
    print("  so regs + trailing = 304 bytes.  1.11's 3D registers were 296 bytes")
    print("  with eight 2-word PBE entries; 1.17 uses three words per target.")
    print("  Not enumerated: the PBE array dominates the budget and its shape")
    print("  (words per target x number of targets) is not pinned by one size.")
    print("  Settle CMD_COMPUTE first; the PBE question is better answered by")
    print("  the vendor blob than by arithmetic.")
    return []


def main():
    which = (sys.argv[1] if len(sys.argv) > 1 else "all").lower()
    table = {"compute": cmd_compute, "transfer": cmd_transfer,
             "ta": cmd_ta, "3d": cmd_3d}
    if which == "all":
        for fn in (cmd_compute, cmd_transfer, cmd_ta, cmd_3d):
            fn()
            print()
    elif which in table:
        table[which]()
    else:
        raise SystemExit("usage: %s [compute|transfer|ta|3d|all]" % sys.argv[0])


if __name__ == "__main__":
    main()
