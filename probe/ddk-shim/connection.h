/*
 * Minimal stand-in for the DDK's user-mode services/include/connection.h,
 * which is not shipped with the kernel-side drop.
 *
 * services/shared/include/device_connection.h includes it, outside __KERNEL__,
 * only to have a type to point SHARED_DEV_CONNECTION at.  We include that
 * header solely to assert the CONNECT capability-flag bits, so a forward
 * declaration is all that is needed and nothing here invents DDK ABI.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef PVR_PROBE_DDK_SHIM_CONNECTION_H
#define PVR_PROBE_DDK_SHIM_CONNECTION_H

/* device_connection.h's inline GetBridgeHandle() dereferences ->hServices,
 * so the type has to be complete.  Only that member is referenced; the real
 * UM struct has more, and nothing in this build depends on its size. */
struct PVRSRV_DEV_CONNECTION_TAG {
   IMG_HANDLE hServices;
};

#endif
