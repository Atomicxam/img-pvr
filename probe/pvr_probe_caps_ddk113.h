/*
 * CONNECT capability flags, DDK 1.13.
 *
 * Source: services/shared/include/device_connection.h of the DDK the device
 * kernel is built from.  Split out of pvr_probe_common.h so that
 * probe/abi_check_caps113.c can include both this and the real DDK header in
 * one translation unit and assert every bit (the DDK header drags in enough
 * that the probes themselves must not include it).
 *
 * Layout, from the comment block at the top of that header:
 *   bits 0-2   cache coherency (device / CPU / emulated)
 *   bit  4     PDump is recording
 *   bit  7     non-mappable local memory present
 *   bits 8-10  SVM allocation (unsupported / supported / can fail)
 *   bit  11    FBCDC v3.1 in use
 * Bits 3, 5, 6 are unused.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef PVR_PROBE_CAPS_DDK113_H
#define PVR_PROBE_CAPS_DDK113_H

#define PVR_SRV_CACHE_COHERENT_DEVICE_FLAG 0x1U       /* 1U << 0  */
#define PVR_SRV_CACHE_COHERENT_CPU_FLAG 0x2U          /* 2U << 0  */
#define PVR_SRV_CACHE_COHERENT_EMULATE_FLAG 0x4U      /* 4U << 0  */
#define PVR_SRV_CACHE_COHERENT_MASK 0x7U
#define PVR_SRV_PDUMP_IS_RECORDING 0x10U              /* 1U << 4  */
#define PVR_SRV_NONMAPPABLE_MEMORY_PRESENT_FLAG 0x80U /* 1U << 7  */
#define PVR_SRV_DEVMEM_SVM_ALLOC_UNSUPPORTED 0x100U   /* 1U << 8  */
#define PVR_SRV_DEVMEM_SVM_ALLOC_SUPPORTED 0x200U     /* 2U << 8  */
#define PVR_SRV_DEVMEM_SVM_ALLOC_CANFAIL 0x400U       /* 4U << 8  */
#define PVR_SRV_FBCDC_V3_1_USED 0x800U                /* 1U << 11 */

#endif /* PVR_PROBE_CAPS_DDK113_H */
