#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
Re-read RGXFW_ALIGN_CHECKS_INIT out of the stock vendor libsrv_um.so.

The 43-word array that the Services client sends to SRVCORE/ALIGNMENTCHECK sits
as plain initialised data in /vendor/lib64/libsrv_um.so.  Eight of its entries
are the sizes and register offsets of the four client kick commands, and those
are the numbers rgx_fwif_client.h would have told us if Imagination shipped it.

This script does not trust a hardcoded file offset: it searches for the array by
its 35 known values (the ones measured from the kernel drop) and only then reads
the 8 unknown ones out of the match.  So if the library changes, it either finds
the array or says it cannot.

Usage:
  tools/read_align_table.py /path/to/libsrv_um.so
"""

import struct
import sys

COUNT = 43

NAMES = [
    "sizeof(RGXFWIF_TRACEBUF)",
    "offsetof(RGXFWIF_TRACEBUF, ui32LogType)",
    "offsetof(RGXFWIF_TRACEBUF, sTraceBuf)",
    "offsetof(RGXFWIF_TRACEBUF, ui32TraceBufSizeInDWords)",
    "offsetof(RGXFWIF_TRACEBUF, ui32TracebufFlags)",
    "sizeof(RGXFWIF_SYSDATA)",
    "offsetof(RGXFWIF_SYSDATA, ePowState)",
    "offsetof(RGXFWIF_SYSDATA, ui32HWPerfDropCount)",
    "offsetof(RGXFWIF_SYSDATA, ui32LastDropOrdinal)",
    "offsetof(RGXFWIF_SYSDATA, ui32FWFaults)",
    "offsetof(RGXFWIF_SYSDATA, ui32HWRStateFlags)",
    "sizeof(RGXFWIF_OSDATA)",
    "offsetof(RGXFWIF_OSDATA, ui32HostSyncCheckMark)",
    "offsetof(RGXFWIF_OSDATA, ui32KCCBCmdsExecuted)",
    "sizeof(RGXFWIF_HWRINFOBUF)",
    "offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmLockedUpCount)",
    "offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmOverranCount)",
    "offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmRecoveredCount)",
    "offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmFalseDetectCount)",
    "sizeof(RGXFWIF_CMDTA)",
    "offsetof(RGXFWIF_CMDTA, sGeomRegs)",
    "sizeof(RGXFWIF_CMD3D)",
    "offsetof(RGXFWIF_CMD3D, s3DRegs)",
    "sizeof(RGXFWIF_CMDTRANSFER)",
    "offsetof(RGXFWIF_CMDTRANSFER, sTransRegs)",
    "sizeof(RGXFWIF_CMD_COMPUTE)",
    "offsetof(RGXFWIF_CMD_COMPUTE, sCDMRegs)",
    "sizeof(RGXFWIF_FREELIST)",
    "offsetof(RGXFWIF_FREELIST, psFreeListDevVAddr)",
    "offsetof(RGXFWIF_FREELIST, ui32MaxPages)",
    "offsetof(RGXFWIF_FREELIST, ui32CurrentPages)",
    "sizeof(RGXFWIF_HWRTDATA)",
    "offsetof(RGXFWIF_HWRTDATA, psVHeapTableDevVAddr)",
    "offsetof(RGXFWIF_HWRTDATA, psPMMListDevVAddr)",
    "offsetof(RGXFWIF_HWRTDATA, apsFreeLists)",
    "offsetof(RGXFWIF_HWRTDATA, ui64VCECatBase)",
    "offsetof(RGXFWIF_HWRTDATA, eState)",
    "sizeof(RGXFWIF_HWRTDATA_COMMON)",
    "offsetof(RGXFWIF_HWRTDATA_COMMON, bTACachesNeedZeroing)",
    "sizeof(RGXFWIF_HWPERF_CTL_BLK)",
    "offsetof(RGXFWIF_HWPERF_CTL_BLK, aui64CounterCfg)",
    "sizeof(RGXFWIF_HWPERF_CTL)",
    "offsetof(RGXFWIF_HWPERF_CTL, SelCntr)",
]

# The 35 entries measured by compiling the kernel drop with
# include/config_kernel_user_mt6765.h.  index -> value.
KNOWN = {
    0: 440, 1: 0, 2: 8, 3: 432, 4: 436,
    5: 3632, 6: 8, 7: 28, 8: 40, 9: 3576, 10: 3604,
    11: 576, 12: 8, 13: 560,
    14: 2144, 15: 2064, 16: 2084, 17: 2104, 18: 2124,
    27: 56, 28: 0, 29: 20, 30: 28,
    31: 384, 32: 200, 33: 16, 34: 184, 35: 24, 36: 8,
    37: 8, 38: 0,
    39: 64, 40: 16, 41: 4608, 42: 8,
}

UNKNOWN = [i for i in range(COUNT) if i not in KNOWN]


def main(argv):
    if len(argv) != 2:
        sys.exit(__doc__.strip())

    blob = open(argv[1], "rb").read()

    # Anchor on the first five words, which are distinctive enough, then verify
    # all 35 known entries before believing the match.
    anchor = struct.pack("<5I", *(KNOWN[i] for i in range(5)))
    hits = []
    pos = blob.find(anchor)
    while pos != -1:
        if pos + COUNT * 4 <= len(blob):
            words = struct.unpack_from("<%dI" % COUNT, blob, pos)
            if all(words[i] == v for i, v in KNOWN.items()):
                hits.append((pos, words))
        pos = blob.find(anchor, pos + 1)

    if not hits:
        sys.exit("no 43-word array matching all 35 known entries was found; "
                 "either this is not a 1.13.5776728 libsrv_um.so or the array "
                 "shape changed")
    if len({h[1] for h in hits}) != 1:
        sys.exit("found %d candidate arrays that disagree with each other; "
                 "refusing to pick one" % len(hits))

    off, words = hits[0]
    print("found RGXFW_ALIGN_CHECKS_INIT at file offset 0x%x "
          "(%d matching copies), all 35 known entries agree\n" % (off, len(hits)))
    for i, (w, n) in enumerate(zip(words, NAMES)):
        tag = "  <-- recovered" if i in UNKNOWN else ""
        print("%2d  %-56s %6u%s" % (i, n, w, tag))

    print("\nrecovered client command layout:")
    print("  CMDTA        %3u  regs @ %2u" % (words[19], words[20]))
    print("  CMD3D        %3u  regs @ %2u" % (words[21], words[22]))
    print("  CMDTRANSFER  %3u  regs @ %2u" % (words[23], words[24]))
    print("  CMD_COMPUTE  %3u  regs @ %2u" % (words[25], words[26]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
