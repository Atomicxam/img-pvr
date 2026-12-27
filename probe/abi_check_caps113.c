/*
 * Compile-time proof for the CONNECT capability-flag bits used by the probes.
 *
 * FASE 2 sourced these from "services_km.h" and got five of the eight wrong
 * (NONMAPPABLE 0x8 vs 0x80, FBCDC 0x10 vs 0x800, and the three SVM_ALLOC bits
 * off by a factor of eight), and missed PDUMP_IS_RECORDING entirely.  They
 * actually live in services/shared/include/device_connection.h.  Each bit is
 * now asserted against that header, so the table cannot drift again.
 *
 * Host-only; compiles to an empty object.  See probe/Makefile target abi-check.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stddef.h>
#include <stdint.h>

#include <powervr/mem_types.h>
#include "img_types.h"
#include "device_connection.h"

#include "pvr_probe_caps_ddk113.h"

_Static_assert(PVR_SRV_CACHE_COHERENT_DEVICE_FLAG == PVRSRV_CACHE_COHERENT_DEVICE_FLAG,
               "CACHE_COHERENT_DEVICE");
_Static_assert(PVR_SRV_CACHE_COHERENT_CPU_FLAG == PVRSRV_CACHE_COHERENT_CPU_FLAG,
               "CACHE_COHERENT_CPU");
_Static_assert(PVR_SRV_CACHE_COHERENT_EMULATE_FLAG == PVRSRV_CACHE_COHERENT_EMULATE_FLAG,
               "CACHE_COHERENT_EMULATE");
_Static_assert(PVR_SRV_CACHE_COHERENT_MASK == PVRSRV_CACHE_COHERENT_MASK,
               "CACHE_COHERENT_MASK");
_Static_assert(PVR_SRV_PDUMP_IS_RECORDING == PVRSRV_PDUMP_IS_RECORDING,
               "PDUMP_IS_RECORDING");
_Static_assert(PVR_SRV_NONMAPPABLE_MEMORY_PRESENT_FLAG == PVRSRV_NONMAPPABLE_MEMORY_PRESENT_FLAG,
               "NONMAPPABLE_MEMORY_PRESENT");
_Static_assert(PVR_SRV_DEVMEM_SVM_ALLOC_UNSUPPORTED == PVRSRV_DEVMEM_SVM_ALLOC_UNSUPPORTED,
               "SVM_ALLOC_UNSUPPORTED");
_Static_assert(PVR_SRV_DEVMEM_SVM_ALLOC_SUPPORTED == PVRSRV_DEVMEM_SVM_ALLOC_SUPPORTED,
               "SVM_ALLOC_SUPPORTED");
_Static_assert(PVR_SRV_DEVMEM_SVM_ALLOC_CANFAIL == PVRSRV_DEVMEM_SVM_ALLOC_CANFAIL,
               "SVM_ALLOC_CANFAIL");
_Static_assert(PVR_SRV_FBCDC_V3_1_USED == PVRSRV_FBCDC_V3_1_USED, "FBCDC_V3_1_USED");

/* The value the SM-T220 actually reported on 2026-12-23 was 0x200 and nothing
 * else.  Pin what that means, because it drives two porting decisions:
 *   - SVM allocation is supported, so the General heap top VA covers the
 *     process VA space (no SVM carve-out workaround needed);
 *   - no cache-coherency bit is set at all, so the GPU does not snoop the CPU
 *     caches and the CPU does not snoop the GPU's.  Every CPU-written buffer
 *     the GPU reads needs an explicit flush, and vice versa.
 */
_Static_assert(0x200U == PVRSRV_DEVMEM_SVM_ALLOC_SUPPORTED, "observed caps 0x200");
_Static_assert((0x200U & PVRSRV_CACHE_COHERENT_MASK) == 0, "observed caps: no coherency");
