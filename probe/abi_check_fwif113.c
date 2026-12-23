/*
 * Compile-time proof for PART A of pvr_rogue_fwif_ddk113.h: the firmware
 * interface structures and the 35 settled entries of the align-check array.
 *
 * Includes our header and the DDK 1.13 originals in one translation unit and
 * asserts them against each other.  Host-only, compiles to an empty object.
 *   see probe/Makefile target `abi-check`
 *
 * What this does NOT prove: the four client kick commands (PART B).  Their
 * definitions are not in the kernel drop; indices 19..26 of the array are
 * DDK113_ALIGN_UNKNOWN here and are settled by probe/pvralign on the device.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stddef.h>
#include <stdint.h>

#include <powervr/mem_types.h>
#include "img_types.h"
#include "rgx_common.h"
#include "rgx_fwif_shared.h"
#include "rgx_fwif_km.h"
#include "rgx_fwif_hwperf.h"
#include "rgx_fwif_alignchecks.h"

#include "fw-api/pvr_rogue_fwif_ddk113.h"

/* ---------------------------------------------------------------- constants */

_Static_assert(DDK113_FWIF_PRBUFFER_MAXSUPPORTED == RGXFWIF_PRBUFFER_MAXSUPPORTED,
               "PRBUFFER_MAXSUPPORTED");
_Static_assert(DDK113_FWIF_MAX_FREELISTS == RGXFW_MAX_FREELISTS, "MAX_FREELISTS");
_Static_assert(DDK113_FWIF_ALIGN_CHECKS_UM_MAX == RGXFW_ALIGN_CHECKS_UM_MAX,
               "ALIGN_CHECKS_UM_MAX");
_Static_assert(DDK113_FWIF_PRBUFFER_ZSBUFFER == 0, "PRBUFFER_ZSBUFFER");
_Static_assert(DDK113_FWIF_PRBUFFER_MSAABUFFER == 1, "PRBUFFER_MSAABUFFER");

/* -------------------------------------------------------- shared structures */

#define SAME_SIZE(ours, theirs) \
   _Static_assert(sizeof(struct ours) == sizeof(theirs), #theirs " size")

SAME_SIZE(ddk113_fwif_dev_virtaddr, RGXFWIF_DEV_VIRTADDR);
SAME_SIZE(ddk113_fwif_ufo, RGXFWIF_UFO);
SAME_SIZE(ddk113_fwif_cleanup_ctl, RGXFWIF_CLEANUP_CTL);
SAME_SIZE(ddk113_fwif_cccb_ctl, RGXFWIF_CCCB_CTL);
SAME_SIZE(ddk113_fwif_ta_regs_cswitch, RGXFWIF_TAREGISTERS_CSWITCH);
SAME_SIZE(ddk113_fwif_cdm_regs_cswitch, RGXFWIF_CDM_REGISTERS_CSWITCH);
SAME_SIZE(ddk113_fwif_static_rendercontext_state, RGXFWIF_STATIC_RENDERCONTEXT_STATE);
SAME_SIZE(ddk113_fwif_static_computecontext_state, RGXFWIF_STATIC_COMPUTECONTEXT_STATE);

/* Field-by-field, for the two that the kernel copies into a firmware context.
 * A matching total size would not be enough: a register in the wrong slot is
 * a silently wrong context-switch base address. */
#define SAME_OFF(ours, om, theirs, tm) \
   _Static_assert(offsetof(struct ours, om) == offsetof(theirs, tm), \
                  #theirs "." #tm " offset")

SAME_OFF(ddk113_fwif_ta_regs_cswitch, vdm_context_state_base_addr,
         RGXFWIF_TAREGISTERS_CSWITCH, uTAReg_VDM_CONTEXT_STATE_BASE_ADDR);
SAME_OFF(ddk113_fwif_ta_regs_cswitch, vdm_context_state_resume_addr,
         RGXFWIF_TAREGISTERS_CSWITCH, uTAReg_VDM_CONTEXT_STATE_RESUME_ADDR);
SAME_OFF(ddk113_fwif_ta_regs_cswitch, ta_context_state_base_addr,
         RGXFWIF_TAREGISTERS_CSWITCH, uTAReg_TA_CONTEXT_STATE_BASE_ADDR);
SAME_OFF(ddk113_fwif_ta_regs_cswitch, ta_state, RGXFWIF_TAREGISTERS_CSWITCH, asTAState);
_Static_assert(sizeof(((struct ddk113_fwif_ta_regs_cswitch *)0)->ta_state)
                  == sizeof(((RGXFWIF_TAREGISTERS_CSWITCH *)0)->asTAState),
               "TAREGISTERS_CSWITCH.asTAState size");
_Static_assert(sizeof(((struct ddk113_fwif_ta_regs_cswitch *)0)->ta_state[0])
                  == sizeof(((RGXFWIF_TAREGISTERS_CSWITCH *)0)->asTAState[0]),
               "TAREGISTERS_CSWITCH.asTAState[0] size");

SAME_OFF(ddk113_fwif_cdm_regs_cswitch, cdm_context_state_base_addr,
         RGXFWIF_CDM_REGISTERS_CSWITCH, uCDMReg_CDM_CONTEXT_STATE_BASE_ADDR);
SAME_OFF(ddk113_fwif_cdm_regs_cswitch, cdm_context_pds0,
         RGXFWIF_CDM_REGISTERS_CSWITCH, uCDMReg_CDM_CONTEXT_PDS0);
SAME_OFF(ddk113_fwif_cdm_regs_cswitch, cdm_context_pds1,
         RGXFWIF_CDM_REGISTERS_CSWITCH, uCDMReg_CDM_CONTEXT_PDS1);
SAME_OFF(ddk113_fwif_cdm_regs_cswitch, cdm_terminate_pds,
         RGXFWIF_CDM_REGISTERS_CSWITCH, uCDMReg_CDM_TERMINATE_PDS);
SAME_OFF(ddk113_fwif_cdm_regs_cswitch, cdm_terminate_pds1,
         RGXFWIF_CDM_REGISTERS_CSWITCH, uCDMReg_CDM_TERMINATE_PDS1);
SAME_OFF(ddk113_fwif_cdm_regs_cswitch, cdm_resume_pds0,
         RGXFWIF_CDM_REGISTERS_CSWITCH, uCDMReg_CDM_RESUME_PDS0);
SAME_OFF(ddk113_fwif_cdm_regs_cswitch, cdm_context_pds0_b,
         RGXFWIF_CDM_REGISTERS_CSWITCH, uCDMReg_CDM_CONTEXT_PDS0_B);
SAME_OFF(ddk113_fwif_cdm_regs_cswitch, cdm_resume_pds0_b,
         RGXFWIF_CDM_REGISTERS_CSWITCH, uCDMReg_CDM_RESUME_PDS0_B);

SAME_OFF(ddk113_fwif_static_rendercontext_state, ctx_switch_regs,
         RGXFWIF_STATIC_RENDERCONTEXT_STATE, sCtxSwitch_Regs);
SAME_OFF(ddk113_fwif_static_computecontext_state, ctx_switch_regs,
         RGXFWIF_STATIC_COMPUTECONTEXT_STATE, sCtxSwitch_Regs);

/* The DDK's own size macros, in case a future drop changes them. */
_Static_assert(RGXFWIF_TAREGISTERS_CSWITCH_SIZE
                  == sizeof(struct ddk113_fwif_ta_regs_cswitch),
               "TAREGISTERS_CSWITCH_SIZE");
_Static_assert(RGXFWIF_STATIC_RENDERCONTEXT_SIZE
                  == sizeof(struct ddk113_fwif_static_rendercontext_state),
               "STATIC_RENDERCONTEXT_SIZE");
_Static_assert(RGXFWIF_STATIC_COMPUTECONTEXT_SIZE
                  == sizeof(struct ddk113_fwif_static_computecontext_state),
               "STATIC_COMPUTECONTEXT_SIZE");

/* ------------------------------------------------------- align-check array --
 *
 * The array this build's user mode must send.  Neither RGX_FEATURE_TLA nor
 * RGX_FEATURE_FASTRENDER_DM is defined for 22.V.104.18, so RGXFW_ALIGN_CHECKS_INIT
 * collapses to RGXFW_ALIGN_CHECKS_INIT0.  Assert that, rather than assume it:
 * if a future core header turned either feature on, the count would change and
 * the whole array would shift under us.
 */
#if defined(RGX_FEATURE_TLA)
#error "RGX_FEATURE_TLA is set for this core: RGXFW_ALIGN_CHECKS_INIT gains the CMD2D pair and DDK113_ALIGN_CHECKS_UM_COUNT is no longer 43"
#endif
#if defined(RGX_FEATURE_FASTRENDER_DM)
#error "RGX_FEATURE_FASTRENDER_DM is set for this core: RGXFW_ALIGN_CHECKS_INIT gains the CMDTDM pair, transfers go through TDM/RGXTQ2, and DDK113_ALIGN_CHECKS_UM_COUNT is no longer 43"
#endif

/* Our table, and the firmware-independent part of the real one.  The real
 * RGXFW_ALIGN_CHECKS_INIT cannot be instantiated here because it names the
 * four client commands, so the KM-visible entries are listed in the same order
 * and each is asserted individually below. */
static const uint32_t ddk113_align_ours[] = { DDK113_ALIGN_CHECK_VALUES };
static const char *const ddk113_align_names[] = { DDK113_ALIGN_CHECK_NAMES };

_Static_assert(sizeof(ddk113_align_ours) / sizeof(ddk113_align_ours[0])
                  == DDK113_ALIGN_CHECKS_UM_COUNT,
               "align-check value count");
_Static_assert(sizeof(ddk113_align_names) / sizeof(ddk113_align_names[0])
                  == DDK113_ALIGN_CHECKS_UM_COUNT,
               "align-check name count");

/* Index i of DDK113_ALIGN_CHECK_VALUES must equal the real expression. */
#define AT(i) DDK113_ALIGN_V##i
#define ALIGN_ENTRY(i, expr) \
   _Static_assert(AT(i) == (uint32_t)(expr), "align-check entry " #i " (" #expr ")")

ALIGN_ENTRY(0, sizeof(RGXFWIF_TRACEBUF));
ALIGN_ENTRY(1, offsetof(RGXFWIF_TRACEBUF, ui32LogType));
ALIGN_ENTRY(2, offsetof(RGXFWIF_TRACEBUF, sTraceBuf));
ALIGN_ENTRY(3, offsetof(RGXFWIF_TRACEBUF, ui32TraceBufSizeInDWords));
ALIGN_ENTRY(4, offsetof(RGXFWIF_TRACEBUF, ui32TracebufFlags));

ALIGN_ENTRY(5, sizeof(RGXFWIF_SYSDATA));
ALIGN_ENTRY(6, offsetof(RGXFWIF_SYSDATA, ePowState));
ALIGN_ENTRY(7, offsetof(RGXFWIF_SYSDATA, ui32HWPerfDropCount));
ALIGN_ENTRY(8, offsetof(RGXFWIF_SYSDATA, ui32LastDropOrdinal));
ALIGN_ENTRY(9, offsetof(RGXFWIF_SYSDATA, ui32FWFaults));
ALIGN_ENTRY(10, offsetof(RGXFWIF_SYSDATA, ui32HWRStateFlags));

ALIGN_ENTRY(11, sizeof(RGXFWIF_OSDATA));
ALIGN_ENTRY(12, offsetof(RGXFWIF_OSDATA, ui32HostSyncCheckMark));
ALIGN_ENTRY(13, offsetof(RGXFWIF_OSDATA, ui32KCCBCmdsExecuted));

ALIGN_ENTRY(14, sizeof(RGXFWIF_HWRINFOBUF));
ALIGN_ENTRY(15, offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmLockedUpCount));
ALIGN_ENTRY(16, offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmOverranCount));
ALIGN_ENTRY(17, offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmRecoveredCount));
ALIGN_ENTRY(18, offsetof(RGXFWIF_HWRINFOBUF, aui32HwrDmFalseDetectCount));

/* 19..26: the four client commands.  Must stay unknown in the tree. */
_Static_assert(AT(19) == DDK113_ALIGN_UNKNOWN, "CMDTA size must stay unknown");
_Static_assert(AT(20) == DDK113_ALIGN_UNKNOWN, "CMDTA regs must stay unknown");
_Static_assert(AT(21) == DDK113_ALIGN_UNKNOWN, "CMD3D size must stay unknown");
_Static_assert(AT(22) == DDK113_ALIGN_UNKNOWN, "CMD3D regs must stay unknown");
_Static_assert(AT(23) == DDK113_ALIGN_UNKNOWN, "CMDTRANSFER size must stay unknown");
_Static_assert(AT(24) == DDK113_ALIGN_UNKNOWN, "CMDTRANSFER regs must stay unknown");
_Static_assert(AT(25) == DDK113_ALIGN_UNKNOWN, "CMD_COMPUTE size must stay unknown");
_Static_assert(AT(26) == DDK113_ALIGN_UNKNOWN, "CMD_COMPUTE regs must stay unknown");

ALIGN_ENTRY(27, sizeof(RGXFWIF_FREELIST));
ALIGN_ENTRY(28, offsetof(RGXFWIF_FREELIST, psFreeListDevVAddr));
ALIGN_ENTRY(29, offsetof(RGXFWIF_FREELIST, ui32MaxPages));
ALIGN_ENTRY(30, offsetof(RGXFWIF_FREELIST, ui32CurrentPages));

ALIGN_ENTRY(31, sizeof(RGXFWIF_HWRTDATA));
ALIGN_ENTRY(32, offsetof(RGXFWIF_HWRTDATA, psVHeapTableDevVAddr));
ALIGN_ENTRY(33, offsetof(RGXFWIF_HWRTDATA, psPMMListDevVAddr));
ALIGN_ENTRY(34, offsetof(RGXFWIF_HWRTDATA, apsFreeLists));
ALIGN_ENTRY(35, offsetof(RGXFWIF_HWRTDATA, ui64VCECatBase));
ALIGN_ENTRY(36, offsetof(RGXFWIF_HWRTDATA, eState));

ALIGN_ENTRY(37, sizeof(RGXFWIF_HWRTDATA_COMMON));
ALIGN_ENTRY(38, offsetof(RGXFWIF_HWRTDATA_COMMON, bTACachesNeedZeroing));

ALIGN_ENTRY(39, sizeof(RGXFWIF_HWPERF_CTL_BLK));
ALIGN_ENTRY(40, offsetof(RGXFWIF_HWPERF_CTL_BLK, aui64CounterCfg));

ALIGN_ENTRY(41, sizeof(RGXFWIF_HWPERF_CTL));
ALIGN_ENTRY(42, offsetof(RGXFWIF_HWPERF_CTL, SelCntr));

/* Keep the arrays referenced so -Wunused does not fire with -Werror. */
const void *const ddk113_align_check_keepalive[] = {
   ddk113_align_ours,
   ddk113_align_names,
};
