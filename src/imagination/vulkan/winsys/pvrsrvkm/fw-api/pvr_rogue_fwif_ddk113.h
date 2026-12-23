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
 * The 35 entries measured from the kernel drop, with the 8 unknown slots left
 * at DDK113_ALIGN_UNKNOWN.  probe/abi_check_fwif113.c asserts every one of the
 * 35 against the real headers, so these numbers cannot rot silently.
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
#define DDK113_ALIGN_V19 DDK113_ALIGN_UNKNOWN /* sizeof(RGXFWIF_CMDTA) */
#define DDK113_ALIGN_V20 DDK113_ALIGN_UNKNOWN /* offsetof(RGXFWIF_CMDTA, sGeomRegs) */
#define DDK113_ALIGN_V21 DDK113_ALIGN_UNKNOWN /* sizeof(RGXFWIF_CMD3D) */
#define DDK113_ALIGN_V22 DDK113_ALIGN_UNKNOWN /* offsetof(RGXFWIF_CMD3D, s3DRegs) */
#define DDK113_ALIGN_V23 DDK113_ALIGN_UNKNOWN /* sizeof(RGXFWIF_CMDTRANSFER) */
#define DDK113_ALIGN_V24 DDK113_ALIGN_UNKNOWN /* offsetof(RGXFWIF_CMDTRANSFER, sTransRegs) */
#define DDK113_ALIGN_V25 DDK113_ALIGN_UNKNOWN /* sizeof(RGXFWIF_CMD_COMPUTE) */
#define DDK113_ALIGN_V26 DDK113_ALIGN_UNKNOWN /* offsetof(RGXFWIF_CMD_COMPUTE, sCDMRegs) */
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
 * PART B - CANDIDATE client command layouts.  NOT PROVEN.  See the header
 * comment.  Everything below is reasoning from the 1.11 reconstruction and
 * the Mesa 1.17 definitions, and may simply be wrong.
 * ======================================================================== */

/*
 * RGXFWIF_CMD_COMPUTE candidate.
 *
 * Two things point at a leading RGXFWIF_CMDCOMMON in 1.13 where 1.11 had none:
 * the align-check member is named sCDMRegs/sGeomRegs (the post-1.11 naming,
 * matching Mesa's cmn+regs commands), and 1.17 keeps exactly that shape.  If
 * so offsetof(sCDMRegs) is 8, not 0.  pvralign decides it.
 *
 * The register block is the 1.17 one minus the features this core lacks.  From
 * rgxconfig_km_22.V.104.18.h the GE8320 has none of CDM_USER_MODE_QUEUE,
 * COMPUTE_MORTON_CAPABLE, CLUSTER_GROUPING, TPU_DM_GLOBAL_REGISTERS or
 * GPU_MULTICORE_SUPPORT, and rgxcore_km_22.87.104.18.h does not list BRN 49927.
 * Whether the vendor's 1.13 header drops those fields per-feature or keeps
 * them unconditionally is exactly what the size entry will tell us.
 */
struct ddk113_fwif_cmd_common_candidate {
   uint32_t frame_num;
};

struct ddk113_fwif_cdm_regs_candidate {
   uint64_t tpu_border_colour_table;
   uint64_t cdm_ctrl_stream_base;
   uint64_t cdm_context_state_base_addr;
   uint32_t tpu;
   uint32_t cdm_resume_pds1;
};

struct ddk113_fwif_cmd_compute_candidate {
   _Alignas(8) struct ddk113_fwif_cmd_common_candidate cmn;
   _Alignas(8) struct ddk113_fwif_cdm_regs_candidate regs;
   _Alignas(8) uint32_t flags;
   uint32_t num_temp_regions;
};

/*
 * Gate.  Anything that serialises a kick command must sit behind this, and it
 * must stay undefined in the tree.  Define it only on a build where pvralign
 * has reported "firmware agrees" for indices 19..26 on this exact device, and
 * record the firmware's numbers next to it.
 */
#if defined(PVR_FWIF113_CMD_LAYOUT_CONFIRMED)
_Static_assert(PVR_FWIF113_CMD_COMPUTE_SIZE_FW
                  == sizeof(struct ddk113_fwif_cmd_compute_candidate),
               "the candidate CMD_COMPUTE does not match the firmware size "
               "that was passed in; fix the struct, do not raise the gate");
_Static_assert(PVR_FWIF113_CMD_COMPUTE_REGS_FW
                  == offsetof(struct ddk113_fwif_cmd_compute_candidate, regs),
               "the candidate CMD_COMPUTE register offset does not match the "
               "firmware value that was passed in");
#endif

#endif /* PVR_ROGUE_FWIF_DDK113_H */
