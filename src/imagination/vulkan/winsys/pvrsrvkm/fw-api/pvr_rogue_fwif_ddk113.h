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
 *   from PART B until probe/pvralign has confirmed it against the firmware.
 *   (Fase 7 update: the actual gate ended up being the runtime
 *   PVR_T220_ENABLE_RENDER=1 env var checked in pvr_arch_srv_job_render.c's
 *   PVR_PER_ARCH(srv_winsys_render_submit), not a compile-time macro named
 *   PVR_FWIF113_CMD_LAYOUT_CONFIRMED as this paragraph originally
 *   forward-referenced -- same intent, see PART C below for the structs
 *   this unlocks and exactly how unconfirmed they still are.)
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
 * SETTLED ON HARDWARE 2026-12-23 [VERIFICADO]: byte 8 is CDM_CTRL_STREAM_BASE.
 *
 *   Run on the SM-T220 with the stream address in exactly one slot at a time,
 *   each case repeated and scored by the HWR Event Count in /proc/pvr/status:
 *
 *     slot  8 alone  -> kick completes, 0 HWR, repeatable (also --repeat=5)
 *     slot  0 alone  -> "CDM (Control Stream), Reading from 0x0", +1 HWR
 *     slot 24 alone  -> "CDM (Control Stream), Reading from 0x0", +1 HWR
 *
 *   The two failures are identical because in both of them byte 8 is zero and
 *   the CDM fetches its stream from 0x0.  So they prove byte 8 and say nothing
 *   about which of 0 and 24 is which.
 *
 * STILL NOT MEASURED [DERIVADO, not [VERIFICADO]]: which of byte 0 and byte 24
 * is TPU_BORDER_COLOUR_TABLE and which is CDM_CONTEXT_STATE_BASE_ADDR.  The
 * assignment below is an inference from three converging layouts, not a test:
 *
 *   - 1.11 (pvr_rogue_fwif_ddk111.h, the fork's working port): regs are
 *     tpu_border_colour_table@0, tpu_yuv_csc_table@8, tpu@16,
 *     cdm_ctrl_stream_base@24.
 *   - 1.17 (Mesa upstream pvr_rogue_fwif.h) reduced to THIS core's features
 *     (no CDM_USER_MODE_QUEUE, no BRN 49927, no COMPUTE_MORTON_CAPABLE, no
 *     CLUSTER_GROUPING, no TPU_DM_GLOBAL_REGISTERS): tpu_border_colour_table@0,
 *     cdm_ctrl_stream_base@8, cdm_context_state_base_addr@16, then a u32
 *     cdm_resume_pds1 and a u32 pad.  Byte 8 agrees with the hardware result.
 *   - TPU_BORDER_COLOUR_TABLE is the FIRST register in every DDK whose layout
 *     is known (1.11 and 1.17 both put it at 0).
 *
 *   1.13 cannot be exactly 1.17's tail: that would put the PDS1 word at byte
 *   24, and the vendor client demonstrably writes it at byte 20.  With byte 8
 *   fixed by hardware and the border-colour table first in every known
 *   version, byte 0 is taken to be TPU_BORDER_COLOUR_TABLE, which leaves byte
 *   24 for CDM_CONTEXT_STATE_BASE_ADDR.
 *
 *   What would actually prove it: a compute shader doing a texture fetch that
 *   samples the border colour, with a deliberately unmapped address in byte 0.
 *   The TPU only dereferences the border-colour table on such a fetch, and the
 *   context state base is only touched on a context switch, which is why a
 *   terminate-only stream cannot tell them apart.  That needs the shader
 *   toolchain, i.e. CLC.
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
/* Measured on the device, not derived: see the PART B comment above. */
#define DDK113_FWIF_CMD_COMPUTE_CTRL_STREAM_OFFSET 8U

/*
 * RGXFWIF_CMD_COMPUTE for 1.13 on a 22.87.104.18.
 *
 * byte 8 is named from a hardware result; bytes 0 and 24 are named from the
 * converging-layout argument above and are still [DERIVADO].  The slot_ aliases
 * are kept so an experiment can talk about "byte 24" without asserting what it
 * is.  Use the ddk113_cdm_cmd_* helpers; do not assign to the slots by hand.
 */
struct ddk113_fwif_cmd_compute {
   /* byte 0: [DERIVADO] first register in 1.11 and 1.17 alike */
   uint64_t tpu_border_colour_table;
   /* byte 8: [VERIFICADO on a SM-T220] the only slot that completes a kick */
   uint64_t cdm_ctrl_stream_base;
   uint32_t ui32TPU;          /* byte 16 : [ASSUMED] RGX_CR_TPU */
   uint32_t ui32CDMResumePDS1; /* byte 20 : [VERIFIED] CDM_CONTEXT_PDS1 shape */
   /* byte 24: [DERIVADO] the only named u64 left once 0 and 8 are taken */
   uint64_t cdm_context_state_base_addr;
};

/* Byte-addressed aliases, for experiments that must not presume the names. */
#define ddk113_cdm_slot0 tpu_border_colour_table
#define ddk113_cdm_slot8 cdm_ctrl_stream_base
#define ddk113_cdm_slot24 cdm_context_state_base_addr

_Static_assert(sizeof(struct ddk113_fwif_cmd_compute)
                  == DDK113_FWIF_CMD_COMPUTE_SIZE,
               "RGXFWIF_CMD_COMPUTE must be exactly the 32 bytes the firmware "
               "and the vendor libsrv_um.so both report");
_Static_assert(offsetof(struct ddk113_fwif_cmd_compute, tpu_border_colour_table)
                  == DDK113_FWIF_CMD_COMPUTE_REGS_OFFSET,
               "the register block starts at byte 0: no leading CMDCOMMON");
_Static_assert(offsetof(struct ddk113_fwif_cmd_compute, ui32CDMResumePDS1) == 20,
               "the vendor client writes the PDS1 word at byte 20");
_Static_assert(offsetof(struct ddk113_fwif_cmd_compute, cdm_ctrl_stream_base)
                  == DDK113_FWIF_CMD_COMPUTE_CTRL_STREAM_OFFSET,
               "a SM-T220 completes a CDM kick only with the control stream "
               "address at byte 8; 0 and 24 both fault at 0x0");

/*
 * Fill a compute command for a kick whose only device address that really
 * matters is the control stream.  The same address goes in all three slots on
 * purpose; see the PART B comment.  dev_addr must be page aligned and the page
 * must be GPU readable and writeable.
 */
/*
 * The correct one, now that byte 8 is known: the control stream address goes in
 * CDM_CTRL_STREAM_BASE and nowhere else.  The other two device addresses are
 * left at zero, which is what the firmware gets from the static context state
 * anyway, and neither is dereferenced by a stream that only terminates.
 */
static inline void
ddk113_cdm_cmd_init(struct ddk113_fwif_cmd_compute *cmd, uint64_t stream_addr)
{
   cmd->tpu_border_colour_table = 0;
   cmd->cdm_ctrl_stream_base = stream_addr;
   cmd->cdm_context_state_base_addr = 0;
   cmd->ui32TPU = 0;
   cmd->ui32CDMResumePDS1 = 0;
}

/*
 * The shotgun: the same address in all three slots.  This is what was used
 * before byte 8 was known, and it is kept only so the original experiment can
 * be reproduced.  It cannot fault, but it also proves nothing about the order.
 */
static inline void
ddk113_cdm_cmd_init_all_slots(struct ddk113_fwif_cmd_compute *cmd,
                              uint64_t dev_addr)
{
   cmd->tpu_border_colour_table = dev_addr;
   cmd->cdm_ctrl_stream_base = dev_addr;
   cmd->cdm_context_state_base_addr = dev_addr;
   cmd->ui32TPU = 0;
   cmd->ui32CDMResumePDS1 = 0;
}

/* Only one slot gets the address.  slot is 0, 8 or 24.  On a SM-T220 only 8
 * completes; 0 and 24 fault the CDM at 0x0 and cost one HWR each. */
static inline void
ddk113_cdm_cmd_init_one_slot(struct ddk113_fwif_cmd_compute *cmd,
                             uint64_t dev_addr, unsigned slot)
{
   cmd->tpu_border_colour_table = slot == 0 ? dev_addr : 0;
   cmd->cdm_ctrl_stream_base = slot == 8 ? dev_addr : 0;
   cmd->cdm_context_state_base_addr = slot == 24 ? dev_addr : 0;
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

/* ========================================================================
 * PART C (fase 8) - RGXFWIF_CMDTA / RGXFWIF_CMD3D.
 *
 * MEASURED (SRVCORE/ALIGNMENTCHECK, fase 3-5; DDK113_FWIF_CMDTA_SIZE etc.
 * above): CMDTA is 80 bytes, register block at byte 16 (64 bytes left);
 * CMD3D is 320 bytes, register block also at byte 16 (304 bytes left).
 * Both totals are exact: 16 (header) + regs, no slack left over for a tail
 * of the kind 1.11 has after its own register block (hw_rt_data,
 * pr_buffers, a UFO fence...).  Fase 7 already found where that tail went
 * for CMDTA/CMD3D as a whole: RGXKICKTA3D2's bridge payload
 * (ddk113_in_rgxkickta3d2, PART of this file read straight from the
 * kernel's generated header) carries hHWRTDataSet etc. directly, so the
 * firmware command itself never needed room for them in 1.13.
 *
 * Fase 7 tried to derive the CONTENT of the two register blocks by analogy
 * with 1.11 ("1.11's order minus whatever 1.13 drops") and documented why
 * that is not safe on its own: the one register block actually measured on
 * a SM-T220 byte by byte (RGXFWIF_CMD_COMPUTE, PART B above) does not just
 * drop a register, it REORDERS: 1.11 puts cdm_ctrl_stream_base (an
 * address) fourth of four; 1.13 measured puts it second, with address-type
 * fields grouped ahead of the one 32-bit control word that is left.
 *
 * Fase 8 found two more, independent instances of the exact same pattern,
 * in this fork's own code for the SAME hardware registers:
 *
 *   - pvr_geom_state_stream_init() (pvr_arch_job_render.c, the modern
 *     DRM-in-tree "powervr" winsys's TA stream, a different wire format but
 *     the same TA/VDM/PPP hardware) packs CR_VDM_CTRL_STREAM_BASE and
 *     CR_TPU_BORDER_COLOUR_TABLE_VDM (both addresses) FIRST, then
 *     CR_PPP_CTRL and CR_TE_PSG (both small control words) AFTER.
 *   - pvr_frag_state_stream_init() (same file, the 3D stream) packs all six
 *     ISP address registers (isp_scissor_base .. isp_stencil_load_base),
 *     then PBE/TPU border colour/PDS background (also addresses), and only
 *     THEN the 32-bit control words (usc_pixel_output_ctrl,
 *     isp_bgobjdepth/vals/aa/ctl, event_pixel_pds_info/data).
 *
 * Three independent sources (one of them a hardware measurement) agree:
 * 1.13-and-newer groups address-type registers first and small control
 * words last, the opposite of 1.11's order. ddk113_fwif_ta_regs and
 * ddk113_fwif_3d_regs below apply that grouping. This is [DERIVADO]:
 * reasoned from cross-version/cross-architecture analogy that converges
 * from three directions, not read byte-by-byte from a 1.13 binary. It is a
 * real improvement over fase 7's SUPUESTO (which kept 1.11's order and
 * admitted it was argued only by arithmetic), but it is still not proof.
*
 * [DERIVADO, NO CONFIRMADO] -- Corvis's own words reviewing this draft, and
 * right to say it: the modern stream's order is defined by a DIFFERENT
 * kernel ABI (the DRM-in-tree "powervr" winsys), not DDK 1.13. The
 * CMD_COMPUTE byte-8 result IS [VERIFICADO] on real hardware; the other two
 * "sources" above are the SAME fork's own code for the same hardware
 * registers under a different wire protocol, which is a reasonable prior,
 * not evidence about 1.13's actual byte layout. That the arithmetic closes
 * does not fix the order either -- it only fixes the total size.
 *
 * Fase 8 also went one level further up vulkan.mt6765.so's call chain (past
 * RGXKickTA, into its caller at offset 0x67800) looking for direct [UM]
 * writes into an actual CMD3D buffer, and found something -- but it is
 * AMBIGUOUS, not confirmation: a function there memcpy()s exactly 320 bytes
 * (sizeof CMD3D) between two pointer fields, then writes a 32-bit value at
 * absolute offset 0x40 and eight 16-byte slots at absolute offsets
 * 0x78..0xe8 into the destination (which, if that pointer really is byte 0
 * of a 1.13 CMD3D, would be regs-relative 0x30 and 0x68..0xd8 -- NEITHER
 * matches where this layout puts a lone 32-bit field or the PBE block).
 * Elsewhere in the same function the "previous" buffer gets writes at
 * absolute 0x100/0x110 sourced from an offset (0x508) that is nowhere near
 * a 320-byte struct, which means the 320-byte memcpy'd region may well be
 * the FIRST 320 bytes of a BIGGER vendor-internal wrapper struct, not CMD3D
 * starting at byte 0 at all. Written up in full in
 * proyectos/t220-gpu/FASE8-codigo-20261223.md section on "rastreo en
 * vulkan.mt6765.so"; not acted on here because it raises more questions
 * than it answers about which pointer is actually CMD3D's byte 0.
 *
 * Net effect: treat every offset below as a hypothesis to be tested with
 * PVR_T220_DUMP_CMD=1 and the device tools in entrega8/android/
 * (srvspy.so/gles_probe/analiza.py), not as settled. PVR_T220_ENABLE_RENDER=1
 * stays required for exactly this reason.
 *
 * ddk113_fwif_ta_regs (64 B): 1.11's 9 TA registers minus
 * tpu_yuv_csc_table (the same register PART B proved 1.13 drops from the
 * analogous compute block: 72 - 8 = 64, exact), reordered addresses-first:
 * vdm_ctrl_stream_base, tpu_border_colour_table, tpu, vdm_sync_pds_data,
 * then ppp_ctrl, te_psg, vdm_context_resume_task0_size, pds_ctrl.
 *
 * ddk113_fwif_3d_regs (304 B): this is the new result of fase 8. Fase 7
 * could not even close the SIZE with "1.11 minus a register" (296 - 8 =
 * 288, not 304: 1.13 needs MORE room here, not less). The fix is not to
 * drop a register, it is to notice that 1.11's cmd_3d tail (flags,
 * hw_rt_data, pr_buffers, and two fields the 1.11 header guesses are
 * zls_stride/sls_stride) has NO equivalent space in 1.13's CMD3D (320 =
 * 16 + 304 exactly, same "no slack" argument as CMDTA above) -- and
 * pvr_frag_state_stream_init(), completely independently, confirms by name
 * that zls_stride/sls_stride are real registers that belong at the very
 * end of the stream. Moving those two 32-bit fields INTO the register
 * block, at the end, closes the size exactly: 296 (1.11's full 3d_regs,
 * nothing dropped this time) + 4 + 4 = 304. Field set: identical to 1.11's
 * (tpu_yuv_csc_table is KEPT here -- dropping it would make the size 288,
 * worse, not better), reordered addresses-first using the same grouping as
 * pvr_frag_state_stream_init, with zls_stride/sls_stride appended at the
 * end to match where the modern stream writes them.
 *
 * What could still be wrong: if 1.13 uses three 64-bit PBE words per render
 * target instead of 1.11's two (the 1.11 header's own comment says "two...
 * three in 1.17"), this layout's size stops closing. There is no 1.13-
 * specific evidence either way; two was kept because it is the form 1.11
 * actually measured, not because it is proven for 1.13.
 *
 * The 16-byte header ahead of both register blocks: 1.11 puts flags AFTER
 * the register block; 1.13 measurably puts the register block at byte 16,
 * i.e. something 16 bytes long comes first. header_word0 = flags (moved to
 * the front) is a somewhat better-supported guess than fase 7's version of
 * it, for the same "control info moves earlier" reason the register blocks
 * do -- still [SUPUESTO], not measured. header_word1..3 are undocumented in
 * either direction and are left as plain reserved words.
 *
 * CR_TPU in the 3D block matters specifically on this core: GE8320 has BRN
 * 49927 (src/imagination/common/device_info/ge8320.h), the same erratum
 * PART B already has to handle for CMD_COMPUTE (see the ui32TPU comment
 * there, and pvr_srv_bridge.c's existing "Mesa always sends CR_TPU for it"
 * note on the compute translation). With fase 7's entirely-zeroed CMD3D
 * regs, CR_TPU for 3D was unconditionally 0 -- the layout below gives it a
 * named slot so pvr_srv_rgx_kick_render2() can carry the real value through
 * and refuse (not truncate) if it does not fit, the same pattern already
 * used for compute.
 *
 * The only way to actually settle any of this for real is the same
 * one-byte-at-a-time probing probe/pvralign and probe/pvrkick used to find
 * CMD_COMPUTE's byte 8, this time on CMDTA/CMD3D -- NOT attempted here,
 * there is no tablet in this session. The caller
 * (pvr_arch_srv_job_render.c, PVR_PER_ARCH(srv_winsys_render_submit))
 * refuses to build or send either of these unless
 * PVR_T220_ENABLE_RENDER=1 is set, for exactly this reason.
 */
struct ddk113_fwif_ta_regs {
   uint64_t vdm_ctrl_stream_base;
   uint64_t tpu_border_colour_table;
   uint64_t tpu;
   uint64_t vdm_sync_pds_data;
   uint64_t ppp_ctrl;
   uint64_t te_psg;
   uint64_t vdm_context_resume_task0_size;
   uint64_t pds_ctrl;
};

struct ddk113_fwif_cmd_ta {
   uint32_t flags;        /* [SUPUESTO], see PART C comment above */
   uint32_t header_word1; /* [SUPUESTO] reserved/unidentified */
   uint32_t header_word2; /* [SUPUESTO] reserved/unidentified */
   uint32_t header_word3; /* [SUPUESTO] reserved/unidentified */
   struct ddk113_fwif_ta_regs regs;
};

struct ddk113_fwif_3d_regs {
   uint64_t isp_scissor_base;
   uint64_t isp_dbias_base;
   uint64_t isp_oclqry_base;
   uint64_t isp_zlsctl;
   uint64_t isp_zload_store_base;
   uint64_t isp_stencil_load_store_base;
   uint64_t pbe_word[8][2];
   uint64_t tpu_border_colour_table;
   uint64_t tpu_yuv_csc_table;
   uint64_t pds_bgnd[3];
   uint64_t pds_pr_bgnd[3];
   uint32_t usc_pixel_output_ctrl;
   uint32_t usc_clear_register[4];
   uint32_t isp_bgobjdepth;
   uint32_t isp_bgobjvals;
   uint32_t isp_aa;
   uint32_t isp_ctl;
   uint32_t tpu; /* BRN 49927: must not be left rejected or zero, see above */
   uint32_t event_pixel_pds_info;
   uint32_t unknown_2c; /* [SUPUESTO] unidentified, kept as 1.11 does */
   uint32_t event_pixel_pds_code;
   uint32_t event_pixel_pds_data;
   /* New in this layout vs. 1.11: moved in from 1.11's CMD3D tail, which
    * 1.13 has no room for (see PART C comment). Confirmed by name (not by
    * offset) in pvr_frag_state_stream_init(). */
   uint32_t zls_stride;
   uint32_t sls_stride;
};

struct ddk113_fwif_cmd_3d {
   uint32_t flags;        /* [SUPUESTO], see PART C comment above */
   uint32_t header_word1; /* [SUPUESTO] reserved/unidentified */
   uint32_t header_word2; /* [SUPUESTO] reserved/unidentified */
   uint32_t header_word3; /* [SUPUESTO] reserved/unidentified */
   struct ddk113_fwif_3d_regs regs;
};

_Static_assert(sizeof(struct ddk113_fwif_cmd_ta) == DDK113_FWIF_CMDTA_SIZE,
               "CMDTA size");
_Static_assert(offsetof(struct ddk113_fwif_cmd_ta, regs)
                  == DDK113_FWIF_CMDTA_REGS_OFFSET,
               "CMDTA regs offset");
_Static_assert(sizeof(struct ddk113_fwif_ta_regs) == 64U, "CMDTA regs size");
_Static_assert(offsetof(struct ddk113_fwif_ta_regs, tpu) == 16U,
               "CMDTA regs: addresses grouped first (DERIVADO, see comment)");
_Static_assert(offsetof(struct ddk113_fwif_ta_regs, ppp_ctrl) == 32U,
               "CMDTA regs: control words start after the 4 addresses");

_Static_assert(sizeof(struct ddk113_fwif_cmd_3d) == DDK113_FWIF_CMD3D_SIZE,
               "CMD3D size");
_Static_assert(offsetof(struct ddk113_fwif_cmd_3d, regs)
                  == DDK113_FWIF_CMD3D_REGS_OFFSET,
               "CMD3D regs offset");
_Static_assert(sizeof(struct ddk113_fwif_3d_regs) == 304U, "CMD3D regs size");
_Static_assert(offsetof(struct ddk113_fwif_3d_regs, pbe_word) == 48U,
               "CMD3D regs: 6 ISP address registers first (DERIVADO)");
_Static_assert(offsetof(struct ddk113_fwif_3d_regs, usc_pixel_output_ctrl)
                  == 240U,
               "CMD3D regs: control words start after the address group");
_Static_assert(offsetof(struct ddk113_fwif_3d_regs, zls_stride) == 296U,
               "CMD3D regs: zls_stride/sls_stride moved in at the end "
               "(fase 8, see PART C comment) -- this is the field that "
               "fase 7 could not place anywhere");

#endif /* PVR_ROGUE_FWIF_DDK113_H */
