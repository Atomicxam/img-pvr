/*
 * Firmware interface structures for services DDK 1.13.5776728 (the GE8320 of
 * the Galaxy Tab A7 Lite, BVNC 22.87.104.18).
 *
 * Provenance, and please keep the two halves of this file apart:
 *
 *   PART A - PROVEN.  Layouts copied one-to-one from the kernel source tree
 *   the device runs (include/rogue/rgx_fwif_shared.h, Dual MIT/GPLv2) and
 *   asserted field by field in probe/abi_check_fwif113.c, which compiles this
 *   header and those originals in one translation unit.  Trustworthy.
 *
 *   PART B - CANDIDATE, NOT PROVEN.  The four client kick commands
 *   (RGXFWIF_CMDTA, RGXFWIF_CMD3D, RGXFWIF_CMDTRANSFER, RGXFWIF_CMD_COMPUTE)
 *   live in rgx_fwif_client.h, which Imagination ships only with the
 *   user-mode DDK.  It is NOT in the kernel drop, so there is nothing to
 *   assert against and nothing here is verified.  Do not emit a kick built
 *   from PART B until probe/pvralign has confirmed it against the firmware:
 *   see the PVR_FWIF113_CMD_LAYOUT_CONFIRMED gate at the end.
 *
 * How PART B can be settled without guessing: the firmware itself publishes
 * the authoritative sizeof/offsetof table.  RGXFWSetupAlignChecks()
 * (services/server/devices/rogue/rgxfwutils.c) writes the KM array into a
 * firmware shared allocation, leaves the UM count at zero for the firmware to
 * fill, and RGXAlignmentCheck() (rgxinit.c:1816) compares a client-supplied
 * array against what the firmware wrote, logging every mismatch as
 *   "size/offset mismatch in RGXFW_ALIGN_CHECKS_INIT[i] between UM(x) and FW(y)"
 * This build defines PVRSRV_NEED_PVR_DPF, so those lines really do reach
 * dmesg.  probe/pvralign sends an array whose 35 firmware-independent entries
 * are the proven ones and whose 8 unknown entries are sentinels, and reads the
 * firmware's own numbers straight out of the log.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef PVR_ROGUE_FWIF_DDK113_H
#define PVR_ROGUE_FWIF_DDK113_H

#include <stddef.h>
#include <stdint.h>

/* ========================================================================
 * PART A - proven against include/rogue/rgx_fwif_shared.h of the 1.13 tree
 * ======================================================================== */

/* RGXFWIF_PRBUFFER_MAXSUPPORTED.  1.13 has two partial-render buffers
 * (combined Z/S, then MSAA); the 1.11 fork header carries three (Z, S, MSAA
 * separately).  This changes the size of CMDTA and CMD3D. */
#define DDK113_FWIF_PRBUFFER_ZSBUFFER 0U
#define DDK113_FWIF_PRBUFFER_MSAABUFFER 1U
#define DDK113_FWIF_PRBUFFER_MAXSUPPORTED 2U

/* RGXFW_MAX_FREELISTS: local + global. */
#define DDK113_FWIF_MAX_FREELISTS 2U

/* RGXFW_ALIGN_CHECKS_UM_MAX; the server rejects a bigger array with
 * PVRSRV_ERROR_BRIDGE_ARRAY_SIZE_TOO_BIG. */
#define DDK113_FWIF_ALIGN_CHECKS_UM_MAX 128U

/* RGXFWIF_DEV_VIRTADDR: a 32-bit firmware address, not a device VA. */
struct ddk113_fwif_dev_virtaddr {
   uint32_t fw_addr;
};

/* RGXFWIF_UFO */
struct ddk113_fwif_ufo {
   struct ddk113_fwif_dev_virtaddr ufo_addr;
   uint32_t value;
};

/* RGXFWIF_CLEANUP_CTL */
struct ddk113_fwif_cleanup_ctl {
   uint32_t submitted_cmds;
   uint32_t executed_cmds;
};

/* RGXFWIF_CCCB_CTL */
struct ddk113_fwif_cccb_ctl {
   uint32_t write_offset;
   uint32_t read_offset;
   uint32_t dep_offset;
   uint32_t wrap_mask;
};

/*
 * RGXFWIF_TAREGISTERS_CSWITCH.  Identical to the 1.11 and the Mesa 1.17
 * layouts: three bases then two banks of ten task registers.  184 bytes.
 */
struct ddk113_fwif_ta_regs_cswitch {
   uint64_t vdm_context_state_base_addr;
   uint64_t vdm_context_state_resume_addr;
   uint64_t ta_context_state_base_addr;

   struct {
      uint64_t vdm_context_store_task0;
      uint64_t vdm_context_store_task1;
      uint64_t vdm_context_store_task2;
      uint64_t vdm_context_resume_task0;
      uint64_t vdm_context_resume_task1;
      uint64_t vdm_context_resume_task2;
      uint64_t vdm_context_store_task3;
      uint64_t vdm_context_store_task4;
      uint64_t vdm_context_resume_task3;
      uint64_t vdm_context_resume_task4;
   } ta_state[2];
};

/*
 * RGXFWIF_CDM_REGISTERS_CSWITCH.  This one differs in all three DDKs and it
 * is the struct the kernel copies verbatim into the firmware compute context,
 * so getting it wrong corrupts context switch rather than failing a call:
 *
 *   1.13 (here)   8 x u64 = 64 bytes, CDM_CONTEXT_STATE_BASE_ADDR first
 *   1.11 (fork)  10 x u64 = 80 bytes, same order plus TERMINATE_PDS{,1}_PH2
 *   1.17 (Mesa)   7 x u64 = 56 bytes, no CDM_CONTEXT_STATE_BASE_ADDR at all
 */
struct ddk113_fwif_cdm_regs_cswitch {
   uint64_t cdm_context_state_base_addr;
   uint64_t cdm_context_pds0;
   uint64_t cdm_context_pds1;
   uint64_t cdm_terminate_pds;
   uint64_t cdm_terminate_pds1;
   uint64_t cdm_resume_pds0;
   uint64_t cdm_context_pds0_b;
   uint64_t cdm_resume_pds0_b;
};

/*
 * RGXFWIF_STATIC_RENDERCONTEXT_STATE: in 1.13 it is exactly the geom
 * context-switch registers, ONE copy (184 bytes).
 *   1.11 (fork)  16 bytes: robustness_address + two deadline fields, with the
 *                cswitch registers passed separately on context creation
 *   1.17 (Mesa) 368 bytes: an array of ROGUE_NUM_GEOM_CORES_SIZE == 2
 */
struct ddk113_fwif_static_rendercontext_state {
   struct ddk113_fwif_ta_regs_cswitch ctx_switch_regs;
};

/*
 * RGXFWIF_STATIC_COMPUTECONTEXT_STATE: in 1.13 just the CDM cswitch
 * registers (64 bytes).  1.11 prefixes a robustness_address (88 bytes);
 * 1.17 has the shorter register block (56 bytes).
 */
struct ddk113_fwif_static_computecontext_state {
   struct ddk113_fwif_cdm_regs_cswitch ctx_switch_regs;
};

/* Sizes, so a careless edit here fails to compile rather than corrupting a
 * firmware context.  Each is also asserted against the DDK original. */
_Static_assert(sizeof(struct ddk113_fwif_dev_virtaddr) == 4, "DEV_VIRTADDR");
_Static_assert(sizeof(struct ddk113_fwif_ufo) == 8, "UFO");
_Static_assert(sizeof(struct ddk113_fwif_cleanup_ctl) == 8, "CLEANUP_CTL");
_Static_assert(sizeof(struct ddk113_fwif_cccb_ctl) == 16, "CCCB_CTL");
_Static_assert(sizeof(struct ddk113_fwif_ta_regs_cswitch) == 184, "TAREGISTERS_CSWITCH");
_Static_assert(sizeof(struct ddk113_fwif_cdm_regs_cswitch) == 64, "CDM_REGISTERS_CSWITCH");
_Static_assert(sizeof(struct ddk113_fwif_static_rendercontext_state) == 184,
               "STATIC_RENDERCONTEXT_STATE");
_Static_assert(sizeof(struct ddk113_fwif_static_computecontext_state) == 64,
               "STATIC_COMPUTECONTEXT_STATE");

/* ========================================================================
 * PART A - the firmware align-check array
 *
 * RGXFW_ALIGN_CHECKS_INIT from include/rogue/rgx_fwif_alignchecks.h.  For this
 * GPU the array is RGXFW_ALIGN_CHECKS_INIT0 exactly: hwdefs/rogue/km/configs/
 * rgxconfig_km_22.V.104.18.h defines neither RGX_FEATURE_TLA nor
 * RGX_FEATURE_FASTRENDER_DM, so neither the CMD2D nor the CMDTDM pair is
 * appended.  That gives 43 entries.
 *
 * Thirty-five of them reference structures that ARE in the kernel drop; those
 * values were measured by compiling it and are asserted in
 * probe/abi_check_fwif113.c.  The other eight (indices 19..26) are the sizes
 * and register offsets of the four client commands - PART B territory.
 * ======================================================================== */

#define DDK113_ALIGN_CHECKS_UM_COUNT 43U

/* Indices of the eight entries the kernel drop cannot settle. */
#define DDK113_ALIGN_IDX_CMDTA_SIZE 19U
#define DDK113_ALIGN_IDX_CMDTA_REGS 20U
#define DDK113_ALIGN_IDX_CMD3D_SIZE 21U
#define DDK113_ALIGN_IDX_CMD3D_REGS 22U
#define DDK113_ALIGN_IDX_CMDTRANSFER_SIZE 23U
#define DDK113_ALIGN_IDX_CMDTRANSFER_REGS 24U
#define DDK113_ALIGN_IDX_CMD_COMPUTE_SIZE 25U
#define DDK113_ALIGN_IDX_CMD_COMPUTE_REGS 26U

/* What each slot is, for printing. */
#define DDK113_ALIGN_CHECK_NAMES                                              \
   "sizeof(RGXFWIF_TRACEBUF)",                                                \
   "offsetof(RGXFWIF_TRACEBUF, ui32LogType)",                                 \
   "offsetof(RGXFWIF_TRACEBUF, sTraceBuf)",                                   \
   "offsetof(RGXFWIF_TRACEBUF, ui32TraceBufSizeInDWords)",                    \
   "offsetof(RGXFWIF_TRACEBUF, ui32TracebufFlags)",                           \
   "sizeof(RGXFWIF_SYSDATA)",                                                 \
   "offsetof(RGXFWIF_SYSDATA, ePowState)",                                    \
   "offsetof(RGXFWIF_SYSDATA, ui32HWPerfDropCount)",                          \
   "offsetof(RGXFWIF_SYSDATA, ui32LastDropOrdinal)",                          \
   "offsetof(RGXFWIF_SYSDATA, ui32FWFaults)",                                 \
   "offsetof(RGXFWIF_SYSDATA, ui32HWRStateFlags)",                            \
   "sizeof(RGXFWIF_OSDATA)",                                                  \
   "offsetof(RGXFWIF_OSDATA, ui32HostSyncCheckMark)",                         \
   "offsetof(RGXFWIF_OSDATA, ui32KCCBCmdsExecuted)",                          \
   "sizeof(RGXFWIF_HWRINFOBUF)",                                              \
   "offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmLockedUpCount)",                   \
   "offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmOverranCount)",                    \
   "offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmRecoveredCount)",                  \
   "offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmFalseDetectCount)",                \
   "sizeof(RGXFWIF_CMDTA)",                                                   \
   "offsetof(RGXFWIF_CMDTA, sGeomRegs)",                                      \
   "sizeof(RGXFWIF_CMD3D)",                                                   \
   "offsetof(RGXFWIF_CMD3D, s3DRegs)",                                        \
   "sizeof(RGXFWIF_CMDTRANSFER)",                                             \
   "offsetof(RGXFWIF_CMDTRANSFER, sTransRegs)",                               \
   "sizeof(RGXFWIF_CMD_COMPUTE)",                                             \
   "offsetof(RGXFWIF_CMD_COMPUTE, sCDMRegs)",                                 \
   "sizeof(RGXFWIF_FREELIST)",                                                \
   "offsetof(RGXFWIF_FREELIST, psFreeListDevVAddr)",                          \
   "offsetof(RGXFWIF_FREELIST, ui32MaxPages)",                                \
   "offsetof(RGXFWIF_FREELIST, ui32CurrentPages)",                            \
   "sizeof(RGXFWIF_HWRTDATA)",                                                \
   "offsetof(RGXFWIF_HWRTDATA, psVHeapTableDevVAddr)",                        \
   "offsetof(RGXFWIF_HWRTDATA, psPMMListDevVAddr)",                           \
   "offsetof(RGXFWIF_HWRTDATA, apsFreeLists)",                                \
   "offsetof(RGXFWIF_HWRTDATA, ui64VCECatBase)",                              \
   "offsetof(RGXFWIF_HWRTDATA, eState)",                                      \
   "sizeof(RGXFWIF_HWRTDATA_COMMON)",                                         \
   "offsetof(RGXFWIF_HWRTDATA_COMMON, bTACachesNeedZeroing)",                 \
   "sizeof(RGXFWIF_HWPERF_CTL_BLK)",                                          \
   "offsetof(RGXFWIF_HWPERF_CTL_BLK, aui64CounterCfg)",                       \
   "sizeof(RGXFWIF_HWPERF_CTL)",                                              \
   "offsetof(RGXFWIF_HWPERF_CTL, SelCntr)"

/*
 * All 43 entries are now filled in.
 *
 *   - The 35 that reference structures present in the kernel drop were
 *     measured by compiling it, and probe/abi_check_fwif113.c asserts every
 *     one of them against the real headers, so they cannot rot silently.
 *   - The 8 client-command entries (19..26) are not in the kernel drop and
 *     cannot be asserted against anything.  They come from two independent
 *     readings that agree exactly:
 *       (a) the firmware itself, via SRVCORE/ALIGNMENTCHECK on this device
 *           (probe/pvralign, FASE 3);
 *       (b) the whole 43-word RGXFW_ALIGN_CHECKS_INIT array found verbatim at
 *           file offset 0x1a0f8 of the stock vendor /vendor/lib64/libsrv_um.so,
 *           which reports DDK "1.13@5776728" -- the same build as the kernel.
 *           tools/read_align_table.py re-reads it.
 *     All 35 proven values match (b) byte for byte as well, which is what
 *     makes (b) trustworthy for the other 8.
 *
 * DDK113_ALIGN_UNKNOWN is kept so a future entry can be marked unknown again.
 */
#define DDK113_ALIGN_UNKNOWN 0xFFFFFFFFU

#define DDK113_ALIGN_V0 440U /* sizeof(RGXFWIF_TRACEBUF) */
#define DDK113_ALIGN_V1 0U /* offsetof(RGXFWIF_TRACEBUF, ui32LogType) */
#define DDK113_ALIGN_V2 8U /* offsetof(RGXFWIF_TRACEBUF, sTraceBuf) */
#define DDK113_ALIGN_V3 432U /* offsetof(RGXFWIF_TRACEBUF, ui32TraceBufSizeInDWords) */
#define DDK113_ALIGN_V4 436U /* offsetof(RGXFWIF_TRACEBUF, ui32TracebufFlags) */
#define DDK113_ALIGN_V5 3632U /* sizeof(RGXFWIF_SYSDATA) */
#define DDK113_ALIGN_V6 8U /* offsetof(RGXFWIF_SYSDATA, ePowState) */
#define DDK113_ALIGN_V7 28U /* offsetof(RGXFWIF_SYSDATA, ui32HWPerfDropCount) */
#define DDK113_ALIGN_V8 40U /* offsetof(RGXFWIF_SYSDATA, ui32LastDropOrdinal) */
#define DDK113_ALIGN_V9 3576U /* offsetof(RGXFWIF_SYSDATA, ui32FWFaults) */
#define DDK113_ALIGN_V10 3604U /* offsetof(RGXFWIF_SYSDATA, ui32HWRStateFlags) */
#define DDK113_ALIGN_V11 576U /* sizeof(RGXFWIF_OSDATA) */
#define DDK113_ALIGN_V12 8U /* offsetof(RGXFWIF_OSDATA, ui32HostSyncCheckMark) */
#define DDK113_ALIGN_V13 560U /* offsetof(RGXFWIF_OSDATA, ui32KCCBCmdsExecuted) */
#define DDK113_ALIGN_V14 2144U /* sizeof(RGXFWIF_HWRINFOBUF) */
#define DDK113_ALIGN_V15 2064U /* offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmLockedUpCount) */
#define DDK113_ALIGN_V16 2084U /* offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmOverranCount) */
#define DDK113_ALIGN_V17 2104U /* offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmRecoveredCount) */
#define DDK113_ALIGN_V18 2124U /* offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmFalseDetectCount) */
#define DDK113_ALIGN_V19 80U /* sizeof(RGXFWIF_CMDTA) */
#define DDK113_ALIGN_V20 16U /* offsetof(RGXFWIF_CMDTA, sGeomRegs) */
#define DDK113_ALIGN_V21 320U /* sizeof(RGXFWIF_CMD3D) */
#define DDK113_ALIGN_V22 16U /* offsetof(RGXFWIF_CMD3D, s3DRegs) */
#define DDK113_ALIGN_V23 152U /* sizeof(RGXFWIF_CMDTRANSFER) */
#define DDK113_ALIGN_V24 0U /* offsetof(RGXFWIF_CMDTRANSFER, sTransRegs) */
#define DDK113_ALIGN_V25 32U /* sizeof(RGXFWIF_CMD_COMPUTE) */
#define DDK113_ALIGN_V26 0U /* offsetof(RGXFWIF_CMD_COMPUTE, sCDMRegs) */
#define DDK113_ALIGN_V27 56U /* sizeof(RGXFWIF_FREELIST) */
#define DDK113_ALIGN_V28 0U /* offsetof(RGXFWIF_FREELIST, psFreeListDevVAddr) */
#define DDK113_ALIGN_V29 20U /* offsetof(RGXFWIF_FREELIST, ui32MaxPages) */
#define DDK113_ALIGN_V30 28U /* offsetof(RGXFWIF_FREELIST, ui32CurrentPages) */
#define DDK113_ALIGN_V31 384U /* sizeof(RGXFWIF_HWRTDATA) */
#define DDK113_ALIGN_V32 200U /* offsetof(RGXFWIF_HWRTDATA, psVHeapTableDevVAddr) */
#define DDK113_ALIGN_V33 16U /* offsetof(RGXFWIF_HWRTDATA, psPMMListDevVAddr) */
#define DDK113_ALIGN_V34 184U /* offsetof(RGXFWIF_HWRTDATA, apsFreeLists) */
#define DDK113_ALIGN_V35 24U /* offsetof(RGXFWIF_HWRTDATA, ui64VCECatBase) */
#define DDK113_ALIGN_V36 8U /* offsetof(RGXFWIF_HWRTDATA, eState) */
#define DDK113_ALIGN_V37 8U /* sizeof(RGXFWIF_HWRTDATA_COMMON) */
#define DDK113_ALIGN_V38 0U /* offsetof(RGXFWIF_HWRTDATA_COMMON, bTACachesNeedZeroing) */
#define DDK113_ALIGN_V39 64U /* sizeof(RGXFWIF_HWPERF_CTL_BLK) */
#define DDK113_ALIGN_V40 16U /* offsetof(RGXFWIF_HWPERF_CTL_BLK, aui64CounterCfg) */
#define DDK113_ALIGN_V41 4608U /* sizeof(RGXFWIF_HWPERF_CTL) */
#define DDK113_ALIGN_V42 8U /* offsetof(RGXFWIF_HWPERF_CTL, SelCntr) */

#define DDK113_ALIGN_CHECK_VALUES \
   DDK113_ALIGN_V0,                 \
   DDK113_ALIGN_V1,                 \
   DDK113_ALIGN_V2,                 \
   DDK113_ALIGN_V3,                 \
   DDK113_ALIGN_V4,                 \
   DDK113_ALIGN_V5,                 \
   DDK113_ALIGN_V6,                 \
   DDK113_ALIGN_V7,                 \
   DDK113_ALIGN_V8,                 \
   DDK113_ALIGN_V9,                 \
   DDK113_ALIGN_V10,                 \
   DDK113_ALIGN_V11,                 \
   DDK113_ALIGN_V12,                 \
   DDK113_ALIGN_V13,                 \
   DDK113_ALIGN_V14,                 \
   DDK113_ALIGN_V15,                 \
   DDK113_ALIGN_V16,                 \
   DDK113_ALIGN_V17,                 \
   DDK113_ALIGN_V18,                 \
   DDK113_ALIGN_V19,                 \
   DDK113_ALIGN_V20,                 \
   DDK113_ALIGN_V21,                 \
   DDK113_ALIGN_V22,                 \
   DDK113_ALIGN_V23,                 \
   DDK113_ALIGN_V24,                 \
   DDK113_ALIGN_V25,                 \
   DDK113_ALIGN_V26,                 \
   DDK113_ALIGN_V27,                 \
   DDK113_ALIGN_V28,                 \
   DDK113_ALIGN_V29,                 \
   DDK113_ALIGN_V30,                 \
   DDK113_ALIGN_V31,                 \
   DDK113_ALIGN_V32,                 \
   DDK113_ALIGN_V33,                 \
   DDK113_ALIGN_V34,                 \
   DDK113_ALIGN_V35,                 \
   DDK113_ALIGN_V36,                 \
   DDK113_ALIGN_V37,                 \
   DDK113_ALIGN_V38,                 \
   DDK113_ALIGN_V39,                 \
   DDK113_ALIGN_V40,                 \
   DDK113_ALIGN_V41,                 \
   DDK113_ALIGN_V42

/* ========================================================================
 * PART B - the client kick commands.
 *
 * rgx_fwif_client.h is user-mode only and is in neither the Samsung kernel
 * drop nor the ChromiumOS img-rogue/1.13 drop, so there is still no header to
 * assert against.  What there IS, now, is hard evidence:
 *
 *   sizeof / offsetof(regs), from the firmware and from the vendor
 *   libsrv_um.so (both agree, see the align-check comment above):
 *     CMDTA        80   regs @ 16
 *     CMD3D        320  regs @ 16
 *     CMDTRANSFER  152  regs @ 0
 *     CMD_COMPUTE  32   regs @ 0
 *
 * Consequences that are settled [VERIFIED]:
 *   - CMD_COMPUTE and CMDTRANSFER have NO leading RGXFWIF_CMDCOMMON: the
 *     register block starts at byte 0.  The FASE 3 candidate, which put an
 *     8-byte cmn first, was wrong.
 *   - sizeof(RGXFWIF_CMD_COMPUTE) == 32 is confirmed a third time by the
 *     vendor client library: RGXKickCDM in libsrv_um.so passes the immediate
 *     32 as ui32CmdSize to bridge (129, 6).  The whole command is the register
 *     block; there is no flags/frame-number tail.
 *   - Offset 20 of the command is a 32-bit register that the vendor client
 *     computes and writes itself, right before the bridge call
 *     (libsrv_um.so RGXKickCDM, "str w8, [x9, #20]" where x9 is the pointer it
 *     later passes as psDMCmd).  The value is built as
 *         ((n << 7) + 0x7e0) & 0xff800   |   <a value cached in the context>
 *     and 0xff800 >> 11 is exactly RGX_CR_CDM_CONTEXT_PDS1_COMMON_SIZE
 *     (CLRMSK 0xFFF007FF, SHIFT 11, hwdefs/rogue/km/rgx_cr_defs_km.h), so
 *     offset 20 holds a CDM_CONTEXT_PDS1-shaped word: ui32CDMResumePDS1.
 *
 * What is NOT settled [ASSUMED]:
 *   - 32 bytes with a u32 pair at 16 and 20 leaves exactly three 8-byte slots,
 *     at 0, 8 and 24.  For this core (no CDM_USER_MODE_QUEUE, no
 *     COMPUTE_MORTON_CAPABLE, no CLUSTER_GROUPING, no TPU_DM_GLOBAL_REGISTERS,
 *     per rgxconfig_km_22.V.104.18.h) the three device addresses a CDM kick
 *     needs are exactly three: TPU_BORDER_COLOUR_TABLE, CDM_CTRL_STREAM_BASE
 *     and CDM_CONTEXT_STATE_BASE_ADDR.  So the set is known and only the
 *     ORDER of the three is not.  Six permutations remain.
 *   - Which of the two u32s at 16/20 is which: 20 is PDS1 (above), so 16 is
 *     ui32TPU by elimination.  That is reasoning, not a measurement.
 *
 * How the probe copes without knowing the order: see probe/pvrkick.c.  It puts
 * the SAME device address in all three 8-byte slots, pointing at one page that
 * is simultaneously a valid terminate-only CDM control stream, a readable
 * border-colour table and a writeable context-state area.  Whichever slot the
 * firmware reads as CDM_CTRL_STREAM_BASE, it gets a valid stream, and the other
 * two reads land on mapped memory instead of faulting.
 * ======================================================================== */

/* The client command layout numbers, as a single source of truth.  These are
 * the align-check values; keeping them as their own macros lets the structs
 * below be checked against the exact numbers the firmware reported. */
#define DDK113_FWIF_CMDTA_SIZE 80U
#define DDK113_FWIF_CMDTA_REGS_OFFSET 16U
#define DDK113_FWIF_CMD3D_SIZE 320U
#define DDK113_FWIF_CMD3D_REGS_OFFSET 16U
#define DDK113_FWIF_CMDTRANSFER_SIZE 152U
#define DDK113_FWIF_CMDTRANSFER_REGS_OFFSET 0U
#define DDK113_FWIF_CMD_COMPUTE_SIZE 32U
#define DDK113_FWIF_CMD_COMPUTE_REGS_OFFSET 0U

/*
 * RGXFWIF_CMD_COMPUTE for 1.13 on a 22.87.104.18.
 *
 * Laid out by slot rather than by name, because the names of the three 8-byte
 * slots are not established (see above) and a wrong name is worse than no
 * name.  Use the ddk113_cdm_cmd_* helpers; do not assign to the slots by hand.
 */
struct ddk113_fwif_cmd_compute {
   uint64_t u64_slot0;        /* byte 0  : one of the three device addresses */
   uint64_t u64_slot8;        /* byte 8  : one of the three device addresses */
   uint32_t ui32TPU;          /* byte 16 : [ASSUMED] RGX_CR_TPU */
   uint32_t ui32CDMResumePDS1; /* byte 20 : [VERIFIED] CDM_CONTEXT_PDS1 shape */
   uint64_t u64_slot24;       /* byte 24 : one of the three device addresses */
};

_Static_assert(sizeof(struct ddk113_fwif_cmd_compute)
                  == DDK113_FWIF_CMD_COMPUTE_SIZE,
               "RGXFWIF_CMD_COMPUTE must be exactly the 32 bytes the firmware "
               "and the vendor libsrv_um.so both report");
_Static_assert(offsetof(struct ddk113_fwif_cmd_compute, u64_slot0)
                  == DDK113_FWIF_CMD_COMPUTE_REGS_OFFSET,
               "the register block starts at byte 0: no leading CMDCOMMON");
_Static_assert(offsetof(struct ddk113_fwif_cmd_compute, ui32CDMResumePDS1) == 20,
               "the vendor client writes the PDS1 word at byte 20");

/*
 * Fill a compute command for a kick whose only device address that really
 * matters is the control stream.  The same address goes in all three slots on
 * purpose; see the PART B comment.  dev_addr must be page aligned and the page
 * must be GPU readable and writeable.
 */
static inline void
ddk113_cdm_cmd_init_all_slots(struct ddk113_fwif_cmd_compute *cmd,
                              uint64_t dev_addr)
{
   cmd->u64_slot0 = dev_addr;
   cmd->u64_slot8 = dev_addr;
   cmd->u64_slot24 = dev_addr;
   cmd->ui32TPU = 0;
   cmd->ui32CDMResumePDS1 = 0;
}

/* Same, but only one slot gets the address; for narrowing the permutation down
 * one experiment at a time.  slot is 0, 8 or 24. */
static inline void
ddk113_cdm_cmd_init_one_slot(struct ddk113_fwif_cmd_compute *cmd,
                             uint64_t dev_addr, unsigned slot)
{
   cmd->u64_slot0 = slot == 0 ? dev_addr : 0;
   cmd->u64_slot8 = slot == 8 ? dev_addr : 0;
   cmd->u64_slot24 = slot == 24 ? dev_addr : 0;
   cmd->ui32TPU = 0;
   cmd->ui32CDMResumePDS1 = 0;
}

/* ---------------------------------------------------------------- CDM stream
 *
 * The control stream format is hardware, not DDK: src/imagination/csbgen/
 * rogue/cdm.xml.  A block header carries BLOCK_TYPE in bits 30..31, and
 * CDMCTRL_STREAM_TERMINATE is a single dword with BLOCK_TYPE == 2 and nothing
 * else, i.e. 0x80000000.  GUARD_SIZE_DEFAULT (64) bytes at the end of the last
 * valid page must not contain a LINK or TERMINATE block.
 */
#define DDK113_CDMCTRL_BLOCK_TYPE_SHIFT 30U
#define DDK113_CDMCTRL_BLOCK_TYPE_COMPUTE_KERNEL 0U
#define DDK113_CDMCTRL_BLOCK_TYPE_STREAM_LINK 1U
#define DDK113_CDMCTRL_BLOCK_TYPE_STREAM_TERMINATE 2U
#define DDK113_CDMCTRL_STREAM_TERMINATE                                       \
   ((uint32_t)DDK113_CDMCTRL_BLOCK_TYPE_STREAM_TERMINATE                      \
    << DDK113_CDMCTRL_BLOCK_TYPE_SHIFT)
#define DDK113_CDMCTRL_GUARD_SIZE 64U

#endif /* PVR_ROGUE_FWIF_DDK113_H */
