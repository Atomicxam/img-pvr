/*
 * PVRSRV_MEMALLOCFLAGS_T bit layout of the PowerVR Services DDK 1.13.5776728
 * (include/pvrsrv_memallocflags.h, include/rgx_memallocflags.h, Dual
 * MIT/GPLv2), plus the CONNECT flags and capability bits of
 * include/services_km.h.
 *
 * Written out by hand and then *proved* by probe/abi_check_memflags113.c,
 * which asserts every value below against the real macro.  Do not trust a
 * value here that the check does not cover.
 *
 * Why this file exists at all: the bit layout moved between 1.11 and 1.13 and
 * the winsys inherited the 1.11 positions from img-pvr.  Known moves (1.11 ->
 * 1.13), all of which silently corrupt an allocation if left alone:
 *
 *   GPU_UNCACHED              0U<<8  ->  1U<<8   (0U<<8 is now GPU_WRITE_COMBINE)
 *   SVM_ALLOC                 bit 18 ->  bit 17
 *   SPARSE_NO_DUMMY_BACKING   bit 19 ->  bit 18
 *   CPU_CACHE_CLEAN           bit 20 ->  bit 19
 *   SPARSE_ZERO_BACKING       bit 23 ->  bit 20
 *   DEVICE_FLAGS_OFFSET       24     ->  26
 *   (new in 1.13)                        FW_ALLOC_TYPE bits 21-22,
 *                                        FW_ALLOC_OSID bits 23-25,
 *                                        NO_CACHE_LINE_ALIGN bit 28
 *
 * Trap kept as the DDK has it: DEVICE_FLAGS_OFFSET is 26 while
 * DEVICE_FLAGS_MASK is 0x0f000000 (bits 24-27), so DEVICE_FLAG(n) only yields
 * a non-zero value for n = 1..3 and only bits 26-27 are reachable.  That
 * inconsistency is in the vendor header, not here; the assert file pins both.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef PVR_SRV_MEMFLAGS_DDK113_H
#define PVR_SRV_MEMFLAGS_DDK113_H

#include <stdint.h>

/* PVRSRV_MEMALLOCFLAGS_T is IMG_UINT32 here: this build defines neither
 * SUPPORT_VALIDATION nor SUPPORT_SECURITY_VALIDATION, so the 64-bit
 * VAL_SECURE_* flags (bits 32-34) do not exist and must never be sent. */
#define DDK113_MEMALLOCFLAGS_WIDTH 4

#define DDK113_MEMALLOCFLAG_GPU_READABLE (1U << 0)
#define DDK113_MEMALLOCFLAG_GPU_WRITEABLE (1U << 1)
#define DDK113_MEMALLOCFLAG_GPU_READ_PERMITTED (1U << 2)
#define DDK113_MEMALLOCFLAG_GPU_WRITE_PERMITTED (1U << 3)
#define DDK113_MEMALLOCFLAG_CPU_READABLE (1U << 4)
#define DDK113_MEMALLOCFLAG_CPU_WRITEABLE (1U << 5)
#define DDK113_MEMALLOCFLAG_CPU_READ_PERMITTED (1U << 6)
#define DDK113_MEMALLOCFLAG_CPU_WRITE_PERMITTED (1U << 7)

#define DDK113_MEMALLOCFLAG_GPU_WRITE_COMBINE (0U << 8)
#define DDK113_MEMALLOCFLAG_GPU_UNCACHED (1U << 8)
#define DDK113_MEMALLOCFLAG_GPU_CACHE_COHERENT (2U << 8)
#define DDK113_MEMALLOCFLAG_GPU_CACHE_INCOHERENT (3U << 8)
#define DDK113_MEMALLOCFLAG_GPU_CACHED (7U << 8)
#define DDK113_MEMALLOCFLAG_GPU_CACHE_MODE_MASK (7U << 8)

#define DDK113_MEMALLOCFLAG_CPU_WRITE_COMBINE (0U << 11)
#define DDK113_MEMALLOCFLAG_CPU_UNCACHED (1U << 11)
#define DDK113_MEMALLOCFLAG_CPU_CACHE_COHERENT (2U << 11)
#define DDK113_MEMALLOCFLAG_CPU_CACHE_INCOHERENT (3U << 11)
/*
 * DANGER: CPU_CACHED is an OUTPUT of DevmemCPUCacheMode(), never an input.
 * services/server/include/devicemem_server_utils.h:60 switches on
 * PVRSRV_CPU_CACHE_MODE(flags) and has cases only for CPU_UNCACHED (1<<11),
 * CPU_WRITE_COMBINE (0<<11), CPU_CACHE_INCOHERENT (3<<11) and
 * CPU_CACHE_COHERENT (2<<11).  7<<11 hits the default and the allocation fails
 * with PVRSRV_ERROR_UNSUPPORTED_CACHE_MODE after logging
 *   "DevmemCPUCacheMode: Unknown CPU cache mode 0x00003800"
 * which is exactly what a SM-T220 did on 2026-12-23 [VERIFICADO].
 *
 * To ask for cached CPU memory, pass CPU_CACHE_INCOHERENT: the kernel turns it
 * into CPU_CACHED for you.  Do not pass CPU_CACHE_COHERENT on this platform
 * either -- with no snooping in either direction it silently degrades to
 * WRITE_COMBINE (same file, lines 74-90), so the memory would not be cached and
 * a cache-flush test would prove nothing.
 */
#define DDK113_MEMALLOCFLAG_CPU_CACHED (7U << 11)
#define DDK113_MEMALLOCFLAG_CPU_CACHE_MODE_MASK (7U << 11)

#define DDK113_MEMALLOCFLAG_KERNEL_CPU_MAPPABLE (1U << 14)
#define DDK113_MEMALLOCFLAG_NO_OSPAGES_ON_ALLOC (1U << 15)
#define DDK113_MEMALLOCFLAG_CPU_LOCAL (1U << 16)
#define DDK113_MEMALLOCFLAG_SVM_ALLOC (1U << 17)
#define DDK113_MEMALLOCFLAG_SPARSE_NO_DUMMY_BACKING (1U << 18)
#define DDK113_MEMALLOCFLAG_CPU_CACHE_CLEAN (1U << 19)
#define DDK113_MEMALLOCFLAG_SPARSE_ZERO_BACKING (1U << 20)

#define DDK113_MEMALLOCFLAG_FW_ALLOC_TYPE_SHIFT 21
#define DDK113_MEMALLOCFLAG_FW_ALLOC_TYPE_MASK (3U << 21)
#define DDK113_MEMALLOCFLAG_FW_ALLOC_NO_FW_ACCESS (0U << 21)
#define DDK113_MEMALLOCFLAG_FW_ALLOC_MAIN (1U << 21)
#define DDK113_MEMALLOCFLAG_FW_ALLOC_CONFIG (2U << 21)
#define DDK113_MEMALLOCFLAG_FW_ALLOC_RAW (3U << 21)
#define DDK113_MEMALLOCFLAG_FW_ALLOC_OSID_SHIFT 23
#define DDK113_MEMALLOCFLAG_FW_ALLOC_OSID_MASK (7U << 23)

#define DDK113_MEMALLOCFLAG_DEVICE_FLAGS_OFFSET 26
#define DDK113_MEMALLOCFLAG_DEVICE_FLAGS_MASK 0x0f000000U
#define DDK113_MEMALLOCFLAG_DEVICE_FLAG(n) \
   ((((unsigned)(n)) << DDK113_MEMALLOCFLAG_DEVICE_FLAGS_OFFSET) & \
    DDK113_MEMALLOCFLAG_DEVICE_FLAGS_MASK)

#define DDK113_MEMALLOCFLAG_NO_CACHE_LINE_ALIGN (1U << 28)
#define DDK113_MEMALLOCFLAG_POISON_ON_FREE (1U << 29)
#define DDK113_MEMALLOCFLAG_POISON_ON_ALLOC (1U << 30)
#define DDK113_MEMALLOCFLAG_ZERO_ON_ALLOC (1U << 31)

/* include/rgx_memallocflags.h: the two RGX device-specific MMU flags that
 * DEVICE_FLAG(n) carries.  n is the flag *index*, so PMMETA_PROTECT is
 * DEVICE_FLAG(1) and FIRMWARE_CACHED is DEVICE_FLAG(2). */
#define DDK113_RGX_MEMALLOCFLAG_PMMETA_PROTECT (1U << 0)
#define DDK113_RGX_MEMALLOCFLAG_FIRMWARE_CACHED (1U << 1)

/* A plain buffer a Vulkan device and the CPU both touch: readable/writeable
 * both sides, permissions granted, GPU uncached (so no CPU-side flush is
 * needed for correctness) and CPU write-combined for streaming writes. */
#define DDK113_MEMALLOCFLAGS_PROBE_BUFFER                                 \
   (DDK113_MEMALLOCFLAG_GPU_READABLE | DDK113_MEMALLOCFLAG_GPU_WRITEABLE | \
    DDK113_MEMALLOCFLAG_GPU_READ_PERMITTED |                              \
    DDK113_MEMALLOCFLAG_GPU_WRITE_PERMITTED |                             \
    DDK113_MEMALLOCFLAG_CPU_READABLE | DDK113_MEMALLOCFLAG_CPU_WRITEABLE | \
    DDK113_MEMALLOCFLAG_CPU_READ_PERMITTED |                              \
    DDK113_MEMALLOCFLAG_CPU_WRITE_PERMITTED |                             \
    DDK113_MEMALLOCFLAG_GPU_UNCACHED |                                    \
    DDK113_MEMALLOCFLAG_CPU_UNCACHED |                                    \
    DDK113_MEMALLOCFLAG_KERNEL_CPU_MAPPABLE |                             \
    DDK113_MEMALLOCFLAG_ZERO_ON_ALLOC)

#endif /* PVR_SRV_MEMFLAGS_DDK113_H */
