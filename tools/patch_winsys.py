#!/usr/bin/env python3
"""Rewrite the pvrsrvkm winsys so MM/SYNC/SRVCORE/DMABUF are version-selected
and the job bridges fail closed instead of emitting DDK 1.11 command numbers.

Run from the repository root.  Idempotent-ish: refuses to run twice.
"""
import re
import sys

C = "src/imagination/vulkan/winsys/pvrsrvkm/pvr_srv_bridge.c"
BO = "src/imagination/vulkan/winsys/pvrsrvkm/pvr_srv_bo.h"

PAYLOADS = """connect disconnect allocsyncprimitiveblock freesyncprimitiveblock
syncprimset heapcfgheapcount heapcfgheapdetails devmemintctxcreate
devmemintctxdestroy devmemintheapcreate devmemintheapdestroy
devmemintreserverange devmemintunreserverange physmemnewrambackedlockedpmr
pmrunrefunlockpmr devmemintmappages devmemintunmappages devmemintmappmr
devmemintunmappmr physmemimportdmabuf physmemexportdmabuf""".split()

FUNCS = [
    "SRVCORE_CONNECT", "SRVCORE_DISCONNECT",
    "SYNC_ALLOCSYNCPRIMITIVEBLOCK", "SYNC_FREESYNCPRIMITIVEBLOCK",
    "SYNC_SYNCPRIMSET",
    "MM_HEAPCFGHEAPCOUNT", "MM_HEAPCFGHEAPDETAILS",
    "MM_DEVMEMINTCTXCREATE", "MM_DEVMEMINTCTXDESTROY",
    "MM_DEVMEMINTHEAPCREATE", "MM_DEVMEMINTHEAPDESTROY",
    "MM_DEVMEMINTRESERVERANGE", "MM_DEVMEMINTUNRESERVERANGE",
    "MM_PHYSMEMNEWRAMBACKEDLOCKEDPMR", "MM_PMRUNREFUNLOCKPMR",
    "MM_DEVMEMINTMAPPAGES", "MM_DEVMEMINTUNMAPPAGES",
    "MM_DEVMEMINTMAPPMR", "MM_DEVMEMINTUNMAPPMR",
    "DMABUF_PHYSMEMIMPORTDMABUF", "DMABUF_PHYSMEMEXPORTDMABUF",
]

# (function name, "VkResult"|"void", what to say)
JOBS = [
    ("pvr_srv_rgx_create_transfer_context", "VkResult", "RGXTQ CreateTransferContext"),
    ("pvr_srv_rgx_destroy_transfer_context", "void", "RGXTQ DestroyTransferContext"),
    ("pvr_srv_rgx_submit_transfer2", "VkResult", "RGXTQ SubmitTransfer"),
    ("pvr_srv_rgx_create_compute_context", "VkResult", "RGXCMP CreateComputeContext"),
    ("pvr_srv_rgx_destroy_compute_context", "void", "RGXCMP DestroyComputeContext"),
    ("pvr_srv_rgx_kick_compute2", "VkResult", "RGXCMP KickCDM"),
    ("pvr_srv_rgx_create_hwrt_dataset", "VkResult", "RGXTA3D CreateHWRTData"),
    ("pvr_srv_rgx_destroy_hwrt_dataset", "void", "RGXTA3D DestroyHWRTData"),
    ("pvr_srv_rgx_create_free_list", "VkResult", "RGXTA3D CreateFreeList"),
    ("pvr_srv_rgx_destroy_free_list", "void", "RGXTA3D DestroyFreeList"),
    ("pvr_srv_rgx_create_render_context", "VkResult", "RGXTA3D CreateRenderContext"),
    ("pvr_srv_rgx_destroy_render_context", "void", "RGXTA3D DestroyRenderContext"),
    ("pvr_srv_rgx_kick_render2", "VkResult", "RGXTA3D KickTA3D"),
]


def guard(kind, what):
    if kind == "VkResult":
        body = '   return PVR_SRV_UNPORTED("%s");\n' % what
    else:
        body = '   PVR_SRV_UNPORTED("%s");\n   return;\n' % what
    return ("#if PVR_SRV_DDK_VERSION != 111\n"
            "   /* Job bridges are still 1.11-shaped; see pvr_srv_bridge_sel.h. */\n"
            + body +
            "#endif\n")


def patch_bridge_c(t):
    if "pvr_srv_bridge_sel.h" in t:
        sys.exit("pvr_srv_bridge.c already patched")

    t = t.replace('#include "pvr_srv_bridge_ddk111.h"\n',
                  '#include "pvr_srv_bridge_ddk111.h"\n'
                  '#include "pvr_srv_bridge_sel.h"\n')

    # Payload structs used by the ported calls.
    for n in PAYLOADS:
        for d in ("in", "out"):
            t = t.replace("struct ddk111_%s_%s" % (d, n), "pvr_srv_%s_%s" % (d, n))

    # Command numbers for the ported calls.
    for f in FUNCS:
        t = re.sub(r"\bDDK111_BRIDGE_%s\b" % f, "PVR_SRV_FN_%s" % f, t)

    # Version/build/build-options sent by CONNECT.
    t = t.replace(".ui32ClientBuildOptions = RGX_BUILD_OPTIONS,",
                  ".ui32ClientBuildOptions = PVR_SRV_CLIENT_BUILD_OPTIONS,")
    t = t.replace(".ui32ClientDDKVersion = PVR_SRV_VERSION,",
                  ".ui32ClientDDKVersion = PVR_SRV_DDK_VERSION_PACKED,")
    t = t.replace(".ui32ClientDDKBuild = PVR_SRV_VERSION_BUILD,",
                  ".ui32ClientDDKBuild = PVR_SRV_DDK_VERSION_BUILD,")

    # CONNECT: keep Services from building a per-client HWPerf stream we never
    # read.  PVRSRVConnectKM makes no other allocation.
    t = t.replace(".ui32Flags = PVR_SRV_FLAGS_CLIENT_64BIT_COMPAT,",
                  ".ui32Flags = PVR_SRV_FLAGS_CLIENT_64BIT_COMPAT |\n"
                  "                   PVR_SRV_FLAGS_NO_HWPERF_CLIENT_STREAM,")

    # HEAPCFGHEAPDETAILS: 1.13 answers with the heap's reserved region.
    old = """   /* 1.11 reserves nothing at the heap base, but Mesa places its static data (VDM sync and
    * EOT programs, YUV CSC tables) in a carveout there. Every client heap is private to our
    * memory context, so the first 64 KiB are simply claimed for it. */
   if (reserved_size_out)
      *reserved_size_out = PVR_SRV_CARVEOUT_SIZE_GRANULARITY;"""
    new = """   if (reserved_size_out) {
#if PVR_SRV_HAVE_HEAP_RESERVED_REGION
      /* 1.13 grew uiReservedRegionLength in this payload (which is also why
       * the reply is 44 bytes, not 1.11's 40): the kernel already keeps a
       * carveout at the heap base for Mesa's static data (VDM sync and EOT
       * programs, YUV CSC tables), so take its size instead of assuming one.
       * It can legitimately be 0 on heaps that have no reserved region. */
      *reserved_size_out = out.uiReservedRegionLength;
#else
      /* 1.11 reserves nothing at the heap base, but Mesa places its static
       * data there anyway.  Every client heap is private to our memory
       * context, so the first 64 KiB are simply claimed for it. */
      *reserved_size_out = PVR_SRV_CARVEOUT_SIZE_GRANULARITY;
#endif
   }"""
    if old not in t:
        sys.exit("heap details carveout block not found")
    t = t.replace(old, new)

    # PHYSMEMNEWRAMBACKEDLOCKEDPMR: 1.13 added a trailing ui32PDumpFlags.  The
    # server reads sizeof(its struct) out of the bridge pool regardless of
    # in_data_size, so omitting it is not "a shorter request", it is a request
    # whose last field is whatever the previous bridge call left behind.
    old = """      .ui32PID = pid,
   };"""
    new = """      .ui32PID = pid,
#if PVR_SRV_HAVE_PMR_PDUMP_FLAGS
      /* New in 1.13.  Must be present: the server reads sizeof(its own
       * struct) from the bridge buffer, not in_data_size. */
      .ui32PDumpFlags = 0,
#endif
   };"""
    if t.count(old) != 1:
        sys.exit("alloc_pmr initialiser not found exactly once")
    t = t.replace(old, new)

    # Fail-closed guards on the job entry points.
    for name, kind, what in JOBS:
        ins = None
        for m in re.finditer(r"\b%s\(" % re.escape(name), t):
            brace = t.find("\n{\n", m.start())
            if brace < 0:
                continue
            # A definition: no statement terminator between the name and the
            # opening brace of its body.
            if ";" in t[m.start():brace]:
                continue
            ins = brace + len("\n{\n")
            break
        if ins is None:
            sys.exit("job function %s definition not found" % name)
        t = t[:ins] + guard(kind, what) + t[ins:]

    # Header comment.
    t = t.replace(
        " * XCLIPSE: this file is being adapted to Services DDK 1.13.5776728. Some request and response\n"
        " * structs still come from pvr_srv_bridge_ddk111.h and must be audited against 1.13 before use.\n",
        " * Services DDK bridge for the pvrsrvkm winsys.  The connection, memory\n"
        " * (heap enumeration, device-memory context, client heaps, PMRs, range\n"
        " * reservation and mapping) and sync-primitive paths are selected between DDK\n"
        " * 1.11.5425693 and 1.13.5776728 by pvr_srv_bridge_sel.h; for 1.13 the command\n"
        " * numbers and payloads come from the generated, assert-proved\n"
        " * pvr_srv_bridge_ddk113.h.  The job bridges (RGXTQ/RGXCMP/RGXTA3D) are still\n"
        " * 1.11-only and refuse to run under 1.13 rather than emit a 1.11 command.\n")
    return t


def patch_bo_h(t):
    if "PVR_SRV_DDK_VERSION" in t:
        sys.exit("pvr_srv_bo.h already patched")

    t = t.replace('#include "pvr_srv.h"\n',
                  '#include "pvr_srv.h"\n#include "pvr_srv_bridge_sel.h"\n')

    old_head = """/* XCLIPSE: the services DDK 1.11 layout (include/pvrsrv_memallocflags.h and
 * rgx_memallocflags.h of 1.11ED5425693): 32-bit flags, several bits elsewhere than in 1.17,
 * and the cache modes encoded differently (GPU/CPU uncached is 0, write-combine is 1). The
 * 1.17-only flags (firmware OSID, validation buffers, physical heap hint) are 0 here. */
"""
    new_head = """/*
 * PVRSRV_MEMALLOCFLAGS_T is 32 bits on both DDK 1.11 and 1.13 here (neither
 * SUPPORT_VALIDATION nor SUPPORT_SECURITY_VALIDATION is set in this kernel's
 * config), but the bit *positions* are not the same, and nothing in the bridge
 * would complain: a 1.11 flag word is a valid 1.13 flag word that means
 * something else.  The 1.13 column comes from pvr_srv_memflags_ddk113.h, which
 * probe/abi_check_memflags113.c asserts against the kernel header.
 *
 * Moves that matter (1.11 -> 1.13): GPU_UNCACHED 0U<<8 -> 1U<<8 (0U<<8 became
 * GPU_WRITE_COMBINE), SVM_ALLOC 18 -> 17, SPARSE_NO_DUMMY_BACKING 19 -> 18,
 * CPU_CACHE_CLEAN 20 -> 19, SPARSE_ZERO_BACKING 23 -> 20, device MMU flags
 * offset 24 -> 26.  The 1.17-only flags (physical heap hint, validation
 * buffers) are 0 in both.
 */
#if PVR_SRV_DDK_VERSION == 113

#define PVR_SRV_MEMALLOCFLAG_DEVICE_FLAGS_OFFSET \\
   DDK113_MEMALLOCFLAG_DEVICE_FLAGS_OFFSET
#define PVR_SRV_MEMALLOCFLAG_DEVICE_FLAGS_MASK \\
   DDK113_MEMALLOCFLAG_DEVICE_FLAGS_MASK
#define PVR_SRV_MEMALLOCFLAG_CPU_CACHE_CLEAN DDK113_MEMALLOCFLAG_CPU_CACHE_CLEAN
#define PVR_SRV_MEMALLOCFLAG_KERNEL_CPU_MAPPABLE \\
   DDK113_MEMALLOCFLAG_KERNEL_CPU_MAPPABLE
#define PVR_SRV_MEMALLOCFLAG_ZERO_ON_ALLOC DDK113_MEMALLOCFLAG_ZERO_ON_ALLOC
#define PVR_SRV_MEMALLOCFLAG_SVM_ALLOC DDK113_MEMALLOCFLAG_SVM_ALLOC
#define PVR_SRV_MEMALLOCFLAG_POISON_ON_ALLOC DDK113_MEMALLOCFLAG_POISON_ON_ALLOC
#define PVR_SRV_MEMALLOCFLAG_POISON_ON_FREE DDK113_MEMALLOCFLAG_POISON_ON_FREE
#define PVR_SRV_MEMALLOCFLAG_GPU_READABLE DDK113_MEMALLOCFLAG_GPU_READABLE
#define PVR_SRV_MEMALLOCFLAG_GPU_WRITEABLE DDK113_MEMALLOCFLAG_GPU_WRITEABLE
#define PVR_SRV_MEMALLOCFLAG_GPU_CACHE_MODE_MASK \\
   DDK113_MEMALLOCFLAG_GPU_CACHE_MODE_MASK
#define PVR_SRV_MEMALLOCFLAG_CPU_READABLE DDK113_MEMALLOCFLAG_CPU_READABLE
#define PVR_SRV_MEMALLOCFLAG_CPU_WRITEABLE DDK113_MEMALLOCFLAG_CPU_WRITEABLE
#define PVR_SRV_MEMALLOCFLAG_CPU_CACHE_MODE_MASK \\
   DDK113_MEMALLOCFLAG_CPU_CACHE_MODE_MASK
#define PVR_SRV_MEMALLOCFLAG_CPU_CACHE_INCOHERENT \\
   DDK113_MEMALLOCFLAG_CPU_CACHE_INCOHERENT
#define PVR_SRV_MEMALLOCFLAG_NO_OSPAGES_ON_ALLOC \\
   DDK113_MEMALLOCFLAG_NO_OSPAGES_ON_ALLOC
#define PVR_SRV_MEMALLOCFLAG_SPARSE_NO_DUMMY_BACKING \\
   DDK113_MEMALLOCFLAG_SPARSE_NO_DUMMY_BACKING
#define PVR_SRV_MEMALLOCFLAG_SPARSE_ZERO_BACKING \\
   DDK113_MEMALLOCFLAG_SPARSE_ZERO_BACKING
#define PVR_SRV_MEMALLOCFLAG_FW_ALLOC_OSID_MASK \\
   DDK113_MEMALLOCFLAG_FW_ALLOC_OSID_MASK
#define PVR_SRV_MEMALLOCFLAG_VAL_SECURE_BUFFER 0ULL
#define PVR_SRV_MEMALLOCFLAG_VAL_SHARED_BUFFER 0ULL
#define PVR_SRV_PHYS_HEAP_HINT_SHIFT (60U)
#define PVR_SRV_PHYS_HEAP_HINT_MASK 0ULL
#define PVR_SRV_MEMALLOCFLAG_GPU_UNCACHED DDK113_MEMALLOCFLAG_GPU_UNCACHED
#define PVR_SRV_MEMALLOCFLAG_GPU_CACHE_INCOHERENT \\
   DDK113_MEMALLOCFLAG_GPU_CACHE_INCOHERENT
#define PVR_SRV_MEMALLOCFLAG_CPU_UNCACHED_WC DDK113_MEMALLOCFLAG_CPU_UNCACHED
#define PVR_SRV_MEMALLOCFLAG_GPU_READ_PERMITTED \\
   DDK113_MEMALLOCFLAG_GPU_READ_PERMITTED
#define PVR_SRV_MEMALLOCFLAG_GPU_WRITE_PERMITTED \\
   DDK113_MEMALLOCFLAG_GPU_WRITE_PERMITTED
#define PVR_SRV_MEMALLOCFLAG_CPU_READ_PERMITTED \\
   DDK113_MEMALLOCFLAG_CPU_READ_PERMITTED
#define PVR_SRV_MEMALLOCFLAG_CPU_WRITE_PERMITTED \\
   DDK113_MEMALLOCFLAG_CPU_WRITE_PERMITTED
#define PVR_SRV_MEMALLOCFLAGS_GPU_MMUFLAGSMASK                               \\
   (PVR_SRV_MEMALLOCFLAG_GPU_READABLE | PVR_SRV_MEMALLOCFLAG_GPU_WRITEABLE | \\
    PVR_SRV_MEMALLOCFLAG_GPU_CACHE_MODE_MASK)
#define PVR_SRV_MEMALLOCFLAGS_CPU_MMUFLAGSMASK                               \\
   (PVR_SRV_MEMALLOCFLAG_CPU_READABLE | PVR_SRV_MEMALLOCFLAG_CPU_WRITEABLE | \\
    PVR_SRV_MEMALLOCFLAG_CPU_CACHE_MODE_MASK)

#else /* DDK 1.11 (original img-pvr target), unchanged */

"""
    if old_head not in t:
        sys.exit("pvr_srv_bo.h flag comment not found")
    t = t.replace(old_head, new_head)

    # Close the #else right after the last 1.11 flag define.
    tail = "#define PVR_SRV_MEMALLOCFLAG_CPU_WRITE_PERMITTED BITFIELD_BIT(7U)\n"
    if t.count(tail) != 1:
        sys.exit("pvr_srv_bo.h 1.11 tail not found exactly once")
    t = t.replace(tail, tail + "\n#endif /* PVR_SRV_DDK_VERSION */\n")
    return t


def main():
    # Compute both results before writing anything: a failed check must leave
    # the tree untouched.
    new_c = patch_bridge_c(open(C).read())
    new_bo = patch_bo_h(open(BO).read())
    with open(C, "w") as f:
        f.write(new_c)
    with open(BO, "w") as f:
        f.write(new_bo)
    print("patched")


main()
