/*
 * Which Services DDK this winsys talks to.
 *
 * img-pvr was written against DDK 1.11.5425693 (Redmi 9C, Android).  The
 * SM-T220 runs 1.13.5776728, and the two are not the same ABI: command numbers
 * moved in both directions inside the MM group, two payloads changed size, and
 * the memalloc flag bits shifted.  Rather than fork the file, every call site
 * is written once against the names below and this header binds them to one
 * version.
 *
 *   -DPVR_SRV_DDK_VERSION=113   (default) the SM-T220 kernel
 *   -DPVR_SRV_DDK_VERSION=111   the original img-pvr target, unchanged
 *
 * For 113 the ids and payloads come from pvr_srv_bridge_ddk113.h, which is
 * generated from the kernel sources and proved field by field by
 * probe/abi_check_ddk113.c.  Nothing here is hand-copied.
 *
 * Anything that is not ported yet must fail closed: see PVR_SRV_UNPORTED() and
 * its users in pvr_srv_bridge.c.  Emitting a 1.11 command number at a 1.13
 * kernel is not a harmless error - the group/function pair lands on a
 * different server function, which then reads a payload of the wrong shape.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef PVR_SRV_BRIDGE_SEL_H
#define PVR_SRV_BRIDGE_SEL_H

#ifndef PVR_SRV_DDK_VERSION
#define PVR_SRV_DDK_VERSION 113
#endif

#if PVR_SRV_DDK_VERSION != 111 && PVR_SRV_DDK_VERSION != 113
#error "PVR_SRV_DDK_VERSION must be 111 or 113"
#endif

#include "pvr_srv_bridge_ddk111.h"

#if PVR_SRV_DDK_VERSION == 113
#include "pvr_srv_bridge_ddk113.h"
#include "pvr_srv_error_ddk113.h"
#include "pvr_srv_memflags_ddk113.h"
#endif

/* Bridge group numbers are the same in 1.11 and 1.13 (pvr_bridge.h,
 * rgx_bridge.h), so they stay in pvr_srv_bridge.h. */

/*
 * include/services_km.h, both versions.  Setting this keeps PVRSRVConnectKM
 * from creating a per-client transport-layer stream for HWPerf that this
 * driver never reads; that stream is the only allocation CONNECT makes.
 */
#define PVR_SRV_FLAGS_NO_HWPERF_CLIENT_STREAM (1U << 4)

#if PVR_SRV_DDK_VERSION == 113

#define PVR_SRV_DDK_VERSION_PACKED DDK113_VERSION_PACKED
#define PVR_SRV_DDK_VERSION_BUILD DDK113_VERSION_BUILD

/*
 * RGX_BUILD_OPTIONS_KM of this kernel, recomputed from
 * include/config_kernel_user_mt6765.h and include/rogue/rgx_options.h: of the
 * KM option bits only SUPPORT_RGX (bit 4) is defined in the release build, so
 * the value is 0x10.  PVRSRVConnectKM masks the client value with
 * RGX_BUILD_OPTIONS_MASK_KM (0xffff) before comparing, so sending exactly 0x10
 * takes the "build options match" path instead of the tolerated-mismatch one.
 */
#define PVR_SRV_CLIENT_BUILD_OPTIONS 0x00000010U

/*
 * RGXCMP.  The context pair and the kick are bound; everything else in the
 * group is still unused.
 *
 * The ids moved between 1.11 and 1.13 and they moved onto each other, which is
 * why no 1.11 number may ever reach a 1.13 kernel:
 *
 *   id | 1.11                  | 1.13
 *   ---+-----------------------+--------------------------------
 *    2 | RGXKickCDM            | RGXFlushComputeData
 *    6 | NotifyWriteOffsetUpdt | RGXKickCDM2
 *    7 | RGXKickCDM2           | RGXSetComputeContextProperty
 *
 * So the 1.11 kick id would flush a context under 1.13, and the 1.11 KickCDM2
 * id would set a context property.  Both are silent wrong answers rather than
 * errors, which is exactly what PVR_SRV_UNPORTED() exists to prevent.
 */
#define PVR_SRV_FN_RGXCMP_CREATECOMPUTECONTEXT \
   DDK113_BRIDGE_RGXCMP_RGXCREATECOMPUTECONTEXT
#define PVR_SRV_FN_RGXCMP_DESTROYCOMPUTECONTEXT \
   DDK113_BRIDGE_RGXCMP_RGXDESTROYCOMPUTECONTEXT
#define PVR_SRV_FN_RGXCMP_KICKCDM2 DDK113_BRIDGE_RGXCMP_RGXKICKCDM2

/*
 * RGXTA3D (free list + render context pair, fase 6) and RGXTQ (transfer
 * context pair, fase 6).  Same trap as RGXCMP above, worse: almost every id
 * moved.
 *
 *   id | 1.11 (RGXTA3D)            | 1.13 (RGXTA3D)
 *   ---+---------------------------+-----------------------------
 *    2 | RGXCreateRenderTarget     | RGXCreateZSBuffer
 *    6 | RGXPopulateZSBuffer       | RGXCreateFreeList
 *    8 | RGXDestroyFreeList        | RGXCreateRenderContext
 *   10 | RGXCreateRenderContext    | RGXSetRenderContextPriority
 *   12 | RGXKickTA3D               | RGXKickTA3D2
 *
 * A 1.11 CreateFreeList (id 8) would hit 1.13's CreateRenderContext; a 1.11
 * CreateRenderContext (id 10) would hit 1.13's SetRenderContextPriority.  Both
 * silently "succeed" instead of failing.  RGXTQ moved by less (ids 0 and 1
 * agree; RGXSubmitTransfer2 is 4 in 1.11 and 3 in 1.13) but is just as
 * dangerous for the same reason, so it gets the same treatment: every
 * function used below comes from DDK113_BRIDGE_*, never from the 1.11 header,
 * and anything not listed here (HWRTDataSet, ZSBuffer, the TA3D/transfer
 * kicks, SetPriority/SetProperty) stays behind PVR_SRV_UNPORTED().
 */
#define PVR_SRV_FN_RGXTA3D_CREATEFREELIST DDK113_BRIDGE_RGXTA3D_RGXCREATEFREELIST
#define PVR_SRV_FN_RGXTA3D_DESTROYFREELIST DDK113_BRIDGE_RGXTA3D_RGXDESTROYFREELIST
#define PVR_SRV_FN_RGXTA3D_CREATERENDERCONTEXT \
   DDK113_BRIDGE_RGXTA3D_RGXCREATERENDERCONTEXT
#define PVR_SRV_FN_RGXTA3D_DESTROYRENDERCONTEXT \
   DDK113_BRIDGE_RGXTA3D_RGXDESTROYRENDERCONTEXT
#define PVR_SRV_FN_RGXTQ_CREATETRANSFERCONTEXT \
   DDK113_BRIDGE_RGXTQ_RGXCREATETRANSFERCONTEXT
#define PVR_SRV_FN_RGXTQ_DESTROYTRANSFERCONTEXT \
   DDK113_BRIDGE_RGXTQ_RGXDESTROYTRANSFERCONTEXT
#define PVR_SRV_FN_RGXTQ_SUBMITTRANSFER2 DDK113_BRIDGE_RGXTQ_RGXSUBMITTRANSFER2

/*
 * Fase 7: RGXCreateHWRTDataSet/DestroyHWRTDataSet (ids 0/1, same numbers as
 * 1.11's CreateHWRTData/DestroyHWRTData -- but NEVER assume that from the
 * number alone; it is coincidence, re-verified against DDK113_BRIDGE_* like
 * everything else here) and RGXKickTA3D2 (id 13; 1.11's RGXKickTA3D is 12 --
 * one slot over, so a 1.11 kick id would hit 1.13's
 * RGXGetLastRenderContextResetReason instead of a real kick. Good: a wrong id
 * there reads state instead of submitting garbage to the GPU, but it is
 * still exactly the kind of silent-wrong-function bug this file exists to
 * prevent).
 */
#define PVR_SRV_FN_RGXTA3D_CREATEHWRTDATASET \
   DDK113_BRIDGE_RGXTA3D_RGXCREATEHWRTDATASET
#define PVR_SRV_FN_RGXTA3D_DESTROYHWRTDATASET \
   DDK113_BRIDGE_RGXTA3D_RGXDESTROYHWRTDATASET
#define PVR_SRV_FN_RGXTA3D_KICKTA3D2 DDK113_BRIDGE_RGXTA3D_RGXKICKTA3D2

#define PVR_SRV_FN_SRVCORE_CONNECT DDK113_BRIDGE_SRVCORE_CONNECT
#define PVR_SRV_FN_SRVCORE_DISCONNECT DDK113_BRIDGE_SRVCORE_DISCONNECT
#define PVR_SRV_FN_SYNC_ALLOCSYNCPRIMITIVEBLOCK \
   DDK113_BRIDGE_SYNC_ALLOCSYNCPRIMITIVEBLOCK
#define PVR_SRV_FN_SYNC_FREESYNCPRIMITIVEBLOCK \
   DDK113_BRIDGE_SYNC_FREESYNCPRIMITIVEBLOCK
#define PVR_SRV_FN_SYNC_SYNCPRIMSET DDK113_BRIDGE_SYNC_SYNCPRIMSET
#define PVR_SRV_FN_MM_HEAPCFGHEAPCOUNT DDK113_BRIDGE_MM_HEAPCFGHEAPCOUNT
#define PVR_SRV_FN_MM_HEAPCFGHEAPDETAILS DDK113_BRIDGE_MM_HEAPCFGHEAPDETAILS
#define PVR_SRV_FN_MM_DEVMEMINTCTXCREATE DDK113_BRIDGE_MM_DEVMEMINTCTXCREATE
#define PVR_SRV_FN_MM_DEVMEMINTCTXDESTROY DDK113_BRIDGE_MM_DEVMEMINTCTXDESTROY
#define PVR_SRV_FN_MM_DEVMEMINTHEAPCREATE DDK113_BRIDGE_MM_DEVMEMINTHEAPCREATE
#define PVR_SRV_FN_MM_DEVMEMINTHEAPDESTROY DDK113_BRIDGE_MM_DEVMEMINTHEAPDESTROY
#define PVR_SRV_FN_MM_DEVMEMINTRESERVERANGE DDK113_BRIDGE_MM_DEVMEMINTRESERVERANGE
#define PVR_SRV_FN_MM_DEVMEMINTUNRESERVERANGE \
   DDK113_BRIDGE_MM_DEVMEMINTUNRESERVERANGE
#define PVR_SRV_FN_MM_PHYSMEMNEWRAMBACKEDLOCKEDPMR \
   DDK113_BRIDGE_MM_PHYSMEMNEWRAMBACKEDLOCKEDPMR
#define PVR_SRV_FN_MM_PMRUNREFUNLOCKPMR DDK113_BRIDGE_MM_PMRUNREFUNLOCKPMR
#define PVR_SRV_FN_MM_DEVMEMINTMAPPAGES DDK113_BRIDGE_MM_DEVMEMINTMAPPAGES
#define PVR_SRV_FN_MM_DEVMEMINTUNMAPPAGES DDK113_BRIDGE_MM_DEVMEMINTUNMAPPAGES
#define PVR_SRV_FN_MM_DEVMEMINTMAPPMR DDK113_BRIDGE_MM_DEVMEMINTMAPPMR
#define PVR_SRV_FN_MM_DEVMEMINTUNMAPPMR DDK113_BRIDGE_MM_DEVMEMINTUNMAPPMR
#define PVR_SRV_FN_DMABUF_PHYSMEMIMPORTDMABUF \
   DDK113_BRIDGE_DMABUF_PHYSMEMIMPORTDMABUF
#define PVR_SRV_FN_DMABUF_PHYSMEMEXPORTDMABUF \
   DDK113_BRIDGE_DMABUF_PHYSMEMEXPORTDMABUF

/* Payload aliases: the winsys names a payload once, this binds it. */
typedef struct ddk113_in_connect pvr_srv_in_connect;
typedef struct ddk113_out_connect pvr_srv_out_connect;
typedef struct ddk113_in_disconnect pvr_srv_in_disconnect;
typedef struct ddk113_out_disconnect pvr_srv_out_disconnect;
typedef struct ddk113_in_allocsyncprimitiveblock pvr_srv_in_allocsyncprimitiveblock;
typedef struct ddk113_out_allocsyncprimitiveblock pvr_srv_out_allocsyncprimitiveblock;
typedef struct ddk113_in_freesyncprimitiveblock pvr_srv_in_freesyncprimitiveblock;
typedef struct ddk113_out_freesyncprimitiveblock pvr_srv_out_freesyncprimitiveblock;
typedef struct ddk113_in_syncprimset pvr_srv_in_syncprimset;
typedef struct ddk113_out_syncprimset pvr_srv_out_syncprimset;
typedef struct ddk113_in_heapcfgheapcount pvr_srv_in_heapcfgheapcount;
typedef struct ddk113_out_heapcfgheapcount pvr_srv_out_heapcfgheapcount;
typedef struct ddk113_in_heapcfgheapdetails pvr_srv_in_heapcfgheapdetails;
typedef struct ddk113_out_heapcfgheapdetails pvr_srv_out_heapcfgheapdetails;
typedef struct ddk113_in_devmemintctxcreate pvr_srv_in_devmemintctxcreate;
typedef struct ddk113_out_devmemintctxcreate pvr_srv_out_devmemintctxcreate;
typedef struct ddk113_in_devmemintctxdestroy pvr_srv_in_devmemintctxdestroy;
typedef struct ddk113_out_devmemintctxdestroy pvr_srv_out_devmemintctxdestroy;
typedef struct ddk113_in_devmemintheapcreate pvr_srv_in_devmemintheapcreate;
typedef struct ddk113_out_devmemintheapcreate pvr_srv_out_devmemintheapcreate;
typedef struct ddk113_in_devmemintheapdestroy pvr_srv_in_devmemintheapdestroy;
typedef struct ddk113_out_devmemintheapdestroy pvr_srv_out_devmemintheapdestroy;
typedef struct ddk113_in_devmemintreserverange pvr_srv_in_devmemintreserverange;
typedef struct ddk113_out_devmemintreserverange pvr_srv_out_devmemintreserverange;
typedef struct ddk113_in_devmemintunreserverange pvr_srv_in_devmemintunreserverange;
typedef struct ddk113_out_devmemintunreserverange pvr_srv_out_devmemintunreserverange;
typedef struct ddk113_in_physmemnewrambackedlockedpmr pvr_srv_in_physmemnewrambackedlockedpmr;
typedef struct ddk113_out_physmemnewrambackedlockedpmr pvr_srv_out_physmemnewrambackedlockedpmr;
typedef struct ddk113_in_pmrunrefunlockpmr pvr_srv_in_pmrunrefunlockpmr;
typedef struct ddk113_out_pmrunrefunlockpmr pvr_srv_out_pmrunrefunlockpmr;
typedef struct ddk113_in_devmemintmappages pvr_srv_in_devmemintmappages;
typedef struct ddk113_out_devmemintmappages pvr_srv_out_devmemintmappages;
typedef struct ddk113_in_devmemintunmappages pvr_srv_in_devmemintunmappages;
typedef struct ddk113_out_devmemintunmappages pvr_srv_out_devmemintunmappages;
typedef struct ddk113_in_devmemintmappmr pvr_srv_in_devmemintmappmr;
typedef struct ddk113_out_devmemintmappmr pvr_srv_out_devmemintmappmr;
typedef struct ddk113_in_devmemintunmappmr pvr_srv_in_devmemintunmappmr;
typedef struct ddk113_out_devmemintunmappmr pvr_srv_out_devmemintunmappmr;
typedef struct ddk113_in_physmemimportdmabuf pvr_srv_in_physmemimportdmabuf;
typedef struct ddk113_out_physmemimportdmabuf pvr_srv_out_physmemimportdmabuf;
typedef struct ddk113_in_physmemexportdmabuf pvr_srv_in_physmemexportdmabuf;
typedef struct ddk113_out_physmemexportdmabuf pvr_srv_out_physmemexportdmabuf;

/* 1.13 reports the heap's reserved region, so Mesa's carveout no longer has
 * to be assumed; 1.11 does not have the field at all. */
#define PVR_SRV_HAVE_HEAP_RESERVED_REGION 1
/* 1.13's PHYSMEMNEWRAMBACKEDLOCKEDPMR takes a trailing ui32PDumpFlags. */
#define PVR_SRV_HAVE_PMR_PDUMP_FLAGS 1

#else /* PVR_SRV_DDK_VERSION == 111 */

#define PVR_SRV_DDK_VERSION_PACKED ((1U << 16) | 11U)
#define PVR_SRV_DDK_VERSION_BUILD 5425693U
#define PVR_SRV_CLIENT_BUILD_OPTIONS (0x00000fdfU | (1U << 31))

#define PVR_SRV_FN_SRVCORE_CONNECT DDK111_BRIDGE_SRVCORE_CONNECT
#define PVR_SRV_FN_SRVCORE_DISCONNECT DDK111_BRIDGE_SRVCORE_DISCONNECT
#define PVR_SRV_FN_SYNC_ALLOCSYNCPRIMITIVEBLOCK \
   DDK111_BRIDGE_SYNC_ALLOCSYNCPRIMITIVEBLOCK
#define PVR_SRV_FN_SYNC_FREESYNCPRIMITIVEBLOCK \
   DDK111_BRIDGE_SYNC_FREESYNCPRIMITIVEBLOCK
#define PVR_SRV_FN_SYNC_SYNCPRIMSET DDK111_BRIDGE_SYNC_SYNCPRIMSET
#define PVR_SRV_FN_MM_HEAPCFGHEAPCOUNT DDK111_BRIDGE_MM_HEAPCFGHEAPCOUNT
#define PVR_SRV_FN_MM_HEAPCFGHEAPDETAILS DDK111_BRIDGE_MM_HEAPCFGHEAPDETAILS
#define PVR_SRV_FN_MM_DEVMEMINTCTXCREATE DDK111_BRIDGE_MM_DEVMEMINTCTXCREATE
#define PVR_SRV_FN_MM_DEVMEMINTCTXDESTROY DDK111_BRIDGE_MM_DEVMEMINTCTXDESTROY
#define PVR_SRV_FN_MM_DEVMEMINTHEAPCREATE DDK111_BRIDGE_MM_DEVMEMINTHEAPCREATE
#define PVR_SRV_FN_MM_DEVMEMINTHEAPDESTROY DDK111_BRIDGE_MM_DEVMEMINTHEAPDESTROY
#define PVR_SRV_FN_MM_DEVMEMINTRESERVERANGE DDK111_BRIDGE_MM_DEVMEMINTRESERVERANGE
#define PVR_SRV_FN_MM_DEVMEMINTUNRESERVERANGE \
   DDK111_BRIDGE_MM_DEVMEMINTUNRESERVERANGE
#define PVR_SRV_FN_MM_PHYSMEMNEWRAMBACKEDLOCKEDPMR \
   DDK111_BRIDGE_MM_PHYSMEMNEWRAMBACKEDLOCKEDPMR
#define PVR_SRV_FN_MM_PMRUNREFUNLOCKPMR DDK111_BRIDGE_MM_PMRUNREFUNLOCKPMR
#define PVR_SRV_FN_MM_DEVMEMINTMAPPAGES DDK111_BRIDGE_MM_DEVMEMINTMAPPAGES
#define PVR_SRV_FN_MM_DEVMEMINTUNMAPPAGES DDK111_BRIDGE_MM_DEVMEMINTUNMAPPAGES
#define PVR_SRV_FN_MM_DEVMEMINTMAPPMR DDK111_BRIDGE_MM_DEVMEMINTMAPPMR
#define PVR_SRV_FN_MM_DEVMEMINTUNMAPPMR DDK111_BRIDGE_MM_DEVMEMINTUNMAPPMR
#define PVR_SRV_FN_DMABUF_PHYSMEMIMPORTDMABUF \
   DDK111_BRIDGE_DMABUF_PHYSMEMIMPORTDMABUF
#define PVR_SRV_FN_DMABUF_PHYSMEMEXPORTDMABUF \
   DDK111_BRIDGE_DMABUF_PHYSMEMEXPORTDMABUF

typedef struct ddk111_in_connect pvr_srv_in_connect;
typedef struct ddk111_out_connect pvr_srv_out_connect;
typedef struct ddk111_in_disconnect pvr_srv_in_disconnect;
typedef struct ddk111_out_disconnect pvr_srv_out_disconnect;
typedef struct ddk111_in_allocsyncprimitiveblock pvr_srv_in_allocsyncprimitiveblock;
typedef struct ddk111_out_allocsyncprimitiveblock pvr_srv_out_allocsyncprimitiveblock;
typedef struct ddk111_in_freesyncprimitiveblock pvr_srv_in_freesyncprimitiveblock;
typedef struct ddk111_out_freesyncprimitiveblock pvr_srv_out_freesyncprimitiveblock;
typedef struct ddk111_in_syncprimset pvr_srv_in_syncprimset;
typedef struct ddk111_out_syncprimset pvr_srv_out_syncprimset;
typedef struct ddk111_in_heapcfgheapcount pvr_srv_in_heapcfgheapcount;
typedef struct ddk111_out_heapcfgheapcount pvr_srv_out_heapcfgheapcount;
typedef struct ddk111_in_heapcfgheapdetails pvr_srv_in_heapcfgheapdetails;
typedef struct ddk111_out_heapcfgheapdetails pvr_srv_out_heapcfgheapdetails;
typedef struct ddk111_in_devmemintctxcreate pvr_srv_in_devmemintctxcreate;
typedef struct ddk111_out_devmemintctxcreate pvr_srv_out_devmemintctxcreate;
typedef struct ddk111_in_devmemintctxdestroy pvr_srv_in_devmemintctxdestroy;
typedef struct ddk111_out_devmemintctxdestroy pvr_srv_out_devmemintctxdestroy;
typedef struct ddk111_in_devmemintheapcreate pvr_srv_in_devmemintheapcreate;
typedef struct ddk111_out_devmemintheapcreate pvr_srv_out_devmemintheapcreate;
typedef struct ddk111_in_devmemintheapdestroy pvr_srv_in_devmemintheapdestroy;
typedef struct ddk111_out_devmemintheapdestroy pvr_srv_out_devmemintheapdestroy;
typedef struct ddk111_in_devmemintreserverange pvr_srv_in_devmemintreserverange;
typedef struct ddk111_out_devmemintreserverange pvr_srv_out_devmemintreserverange;
typedef struct ddk111_in_devmemintunreserverange pvr_srv_in_devmemintunreserverange;
typedef struct ddk111_out_devmemintunreserverange pvr_srv_out_devmemintunreserverange;
typedef struct ddk111_in_physmemnewrambackedlockedpmr pvr_srv_in_physmemnewrambackedlockedpmr;
typedef struct ddk111_out_physmemnewrambackedlockedpmr pvr_srv_out_physmemnewrambackedlockedpmr;
typedef struct ddk111_in_pmrunrefunlockpmr pvr_srv_in_pmrunrefunlockpmr;
typedef struct ddk111_out_pmrunrefunlockpmr pvr_srv_out_pmrunrefunlockpmr;
typedef struct ddk111_in_devmemintmappages pvr_srv_in_devmemintmappages;
typedef struct ddk111_out_devmemintmappages pvr_srv_out_devmemintmappages;
typedef struct ddk111_in_devmemintunmappages pvr_srv_in_devmemintunmappages;
typedef struct ddk111_out_devmemintunmappages pvr_srv_out_devmemintunmappages;
typedef struct ddk111_in_devmemintmappmr pvr_srv_in_devmemintmappmr;
typedef struct ddk111_out_devmemintmappmr pvr_srv_out_devmemintmappmr;
typedef struct ddk111_in_devmemintunmappmr pvr_srv_in_devmemintunmappmr;
typedef struct ddk111_out_devmemintunmappmr pvr_srv_out_devmemintunmappmr;
typedef struct ddk111_in_physmemimportdmabuf pvr_srv_in_physmemimportdmabuf;
typedef struct ddk111_out_physmemimportdmabuf pvr_srv_out_physmemimportdmabuf;
typedef struct ddk111_in_physmemexportdmabuf pvr_srv_in_physmemexportdmabuf;
typedef struct ddk111_out_physmemexportdmabuf pvr_srv_out_physmemexportdmabuf;

#define PVR_SRV_HAVE_HEAP_RESERVED_REGION 0
#define PVR_SRV_HAVE_PMR_PDUMP_FLAGS 0

#endif

/*
 * Jobs (RGXTQ 128, RGXCMP 129, RGXTA3D 130) are still mostly 1.11-only in
 * this fork.  As of fase 6, RGXCMP's compute context pair + kick, RGXTA3D's
 * free-list + render-context pair and RGXTQ's transfer-context pair are
 * ported to 1.13 (see the PVR_SRV_FN_* aliases above); everything else in
 * those groups -- both kicks that submit real GPU work (RGXKickTA3D2,
 * RGXSubmitTransfer2) and HWRTDataSet/ZSBuffer -- still returns this instead
 * of putting a possibly-colliding command number on the wire.
 */
#define PVR_SRV_UNPORTED(what)                                       \
   vk_errorf(NULL,                                                   \
             VK_ERROR_FEATURE_NOT_PRESENT,                           \
             "%s is not ported to Services DDK 1.13 yet; refusing "  \
             "to emit a DDK 1.11 bridge command",                    \
             (what))

#endif /* PVR_SRV_BRIDGE_SEL_H */
