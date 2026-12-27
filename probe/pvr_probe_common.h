/*
 * Shared plumbing for the standalone PowerVR Services DDK 1.13 probes.
 *
 * Self-contained on purpose: no Mesa, no libdrm, no DDK sources at build time.
 * The ABI it encodes is proved twice:
 *   - here, by _Static_assert against the generated pvr_srv_bridge_ddk113.h;
 *   - in probe/abi_check_ddk113.c, which asserts that generated header field
 *     by field against the real kernel headers (make DDK=... abi-check).
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef PVR_PROBE_COMMON_H
#define PVR_PROBE_COMMON_H

#define _GNU_SOURCE

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "pvr_probe_caps_ddk113.h"
#include "pvr_srv_bridge_ddk113.h"
#include "pvr_srv_error_ddk113.h"

/* ------------------------------------------------------------------ DRM core
 *
 * include/uapi/drm/drm.h of the device kernel (Samsung 4.19.191).  Declared
 * here rather than included so the probe builds with nothing but a libc.
 */

struct pvr_drm_version {
   int version_major;
   int version_minor;
   int version_patchlevel;
   size_t name_len;
   char *name;
   size_t date_len;
   char *date;
   size_t desc_len;
   char *desc;
};

/* 64-bit userspace talking to a 64-bit kernel: 3 ints, 4 bytes of padding,
 * then three (size_t, char *) pairs. */
_Static_assert(sizeof(struct pvr_drm_version) == 64, "drm_version size");
_Static_assert(offsetof(struct pvr_drm_version, name_len) == 16, "drm_version.name_len");
_Static_assert(offsetof(struct pvr_drm_version, name) == 24, "drm_version.name");
_Static_assert(offsetof(struct pvr_drm_version, desc) == 56, "drm_version.desc");

#define PVR_DRM_IOCTL_BASE 'd'
#define PVR_DRM_IOCTL_VERSION _IOWR(PVR_DRM_IOCTL_BASE, 0x00, struct pvr_drm_version)

/* ------------------------------------------------------ PVR Services on DRM
 *
 * include/drm/pvr_drm.h: a single driver ioctl at DRM_COMMAND_BASE + 0 that
 * carries (group, function) plus pointers to separate in/out buffers.  There
 * is no DRM_SRVKM_INIT in 1.13: drm_open() already builds the connection
 * (pvr_drm_open -> PVRSRVDeviceOpen), and PVRSRV_BridgeDispatchKM only needs
 * a live CONNECTION_DATA.
 */

struct pvr_drm_srvkm_cmd {
   uint32_t bridge_id;
   uint32_t bridge_func_id;
   uint64_t in_data_ptr;
   uint64_t out_data_ptr;
   uint32_t in_data_size;
   uint32_t out_data_size;
};

_Static_assert(sizeof(struct pvr_drm_srvkm_cmd) == 32, "drm_pvr_srvkm_cmd size");
_Static_assert(offsetof(struct pvr_drm_srvkm_cmd, in_data_ptr) == 8, "cmd.in_data_ptr");
_Static_assert(offsetof(struct pvr_drm_srvkm_cmd, out_data_ptr) == 16, "cmd.out_data_ptr");
_Static_assert(offsetof(struct pvr_drm_srvkm_cmd, in_data_size) == 24, "cmd.in_data_size");

#define PVR_DRM_COMMAND_BASE 0x40
#define PVR_DRM_IOCTL_SRVKM_CMD \
   _IOWR(PVR_DRM_IOCTL_BASE, PVR_DRM_COMMAND_BASE + 0, struct pvr_drm_srvkm_cmd)

/* The driver's own name/version, pvr_drm.c:
 *   .name = PVR_DRM_NAME ("pvr"), .major/.minor/.patchlevel = PVRVERSION_*  */
#define PVR_DRM_DRIVER_NAME "pvr"
#define PVR_DRM_DRIVER_DESC "Imagination Technologies PVR DRM"

/* ------------------------------------------------------------- CONNECT input
 *
 * include/services_km.h.  SRV_FLAGS_CLIENT_64BIT_COMPAT must be set by a
 * 64-bit client or the kernel records this process as 32-bit.
 * SRV_NO_HWPERF_CLIENT_STREAM keeps PVRSRVConnectKM from creating a per-client
 * transport-layer stream, which is the only allocation CONNECT makes; the
 * probes set it so a CONNECT leaves as little behind as possible.
 */
#define PVR_SRV_NO_HWPERF_CLIENT_STREAM (1U << 4)
#define PVR_SRV_FLAGS_CLIENT_64BIT_COMPAT (1U << 5)
#define PVR_SRV_FLAGS_CLIENT_SLR_DISABLED (1U << 6)
#define PVR_SRV_FLAGS_PDUMPCTRL (1U << 31)

/*
 * include/rogue/rgx_options.h evaluated with include/config_kernel_user_mt6765.h
 * (the release config this kernel is built with): of the KM option bits only
 * SUPPORT_RGX (bit 4) is set, so RGX_BUILD_OPTIONS_KM == 0x10.  PVRSRVConnectKM
 * masks the client value with RGX_BUILD_OPTIONS_MASK_KM (0xffff) and compares;
 * sending exactly 0x10 takes the "build options match" path with no warning.
 */
#define PVR_SRV_RGX_BUILD_OPTIONS_KM 0x00000010U

/* Capability flags CONNECT reports back.  Values and names come from
 * services/shared/include/device_connection.h and are asserted against it in
 * probe/abi_check_caps113.c -- FASE 2 had five of these wrong. */

/* Expected sizes, written out so a regenerated header cannot silently move. */
_Static_assert(sizeof(struct ddk113_in_connect) == 16, "IN_CONNECT");
_Static_assert(sizeof(struct ddk113_out_connect) == 17, "OUT_CONNECT");
_Static_assert(offsetof(struct ddk113_out_connect, ui8KernelArch) == 0, "OUT_CONNECT.arch");
_Static_assert(offsetof(struct ddk113_out_connect, ui32CapabilityFlags) == 1, "OUT_CONNECT.caps");
_Static_assert(offsetof(struct ddk113_out_connect, ui64PackedBvnc) == 5, "OUT_CONNECT.bvnc");
_Static_assert(offsetof(struct ddk113_out_connect, eError) == 13, "OUT_CONNECT.eError");

/* ---------------------------------------------------------------- BVNC -----
 * srvcore.c calls rgx_bvnc_pack(B, V, N, C) -> 16 bits each, B in the top
 * word.  hwdefs/rogue/km/rgx_bvnc_table_km.h lists 0x0016005700680012 for the
 * GE8320 in the MT6765, i.e. 22.87.104.18.
 */
#define PVR_BVNC_EXPECTED UINT64_C(0x0016005700680012)

static inline void pvr_bvnc_unpack(uint64_t packed, unsigned out[4])
{
   out[0] = (unsigned)((packed >> 48) & 0xffff); /* B */
   out[1] = (unsigned)((packed >> 32) & 0xffff); /* V */
   out[2] = (unsigned)((packed >> 16) & 0xffff); /* N */
   out[3] = (unsigned)(packed & 0xffff);         /* C */
}

/* ------------------------------------------------------------- error names */

static const char *const pvr_srv_error_names[] = { DDK113_ERROR_NAMES };

static inline const char *pvr_srv_error_name(uint32_t e)
{
   if (e < sizeof(pvr_srv_error_names) / sizeof(pvr_srv_error_names[0]))
      return pvr_srv_error_names[e];
   return "PVRSRV_ERROR_<out of range>";
}

/* ------------------------------------------------------------- probe state */

struct pvr_probe_opts {
   bool dry_run;    /* describe every ioctl, issue none */
   bool verbose;
   bool force;      /* go on even if the DRM version is not 1.13.5776728 */
   bool hwperf_stream; /* let CONNECT create the client HWPerf TL stream */
   bool step;       /* stop and ask before each step (pvrmem) */
   const char *node;
   unsigned stop_after; /* pvrmem: highest step to run, 0 = all */
};

static inline void pvr_say(const struct pvr_probe_opts *o, const char *fmt, ...)
{
   if (!o->verbose)
      return;
   va_list ap;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

/* ------------------------------------------------------------ bridge call --
 *
 * One ioctl.  In dry-run mode it prints what it would have sent and reports
 * success with eError left at whatever the caller pre-set, so callers must
 * always check pvr_probe_opts::dry_run before trusting an output payload.
 *
 * Returns 0 on a successful ioctl, -1 otherwise (errno is set).  A non-zero
 * eError inside the output payload is a Services-level failure and is the
 * caller's business.
 */
static inline int pvr_bridge_call(int fd,
                                  const struct pvr_probe_opts *o,
                                  const char *what,
                                  uint32_t group,
                                  uint32_t func,
                                  void *in,
                                  uint32_t in_size,
                                  void *out,
                                  uint32_t out_size)
{
   struct pvr_drm_srvkm_cmd cmd = {
      .bridge_id = group,
      .bridge_func_id = func,
      .in_data_ptr = (uint64_t)(uintptr_t)in,
      .out_data_ptr = (uint64_t)(uintptr_t)out,
      .in_data_size = in_size,
      .out_data_size = out_size,
   };

   printf("  bridge %-42s group=%-3u func=%-3u in=%-3u out=%-3u\n",
          what, group, func, in_size, out_size);

   if (o->dry_run) {
      printf("    (dry run: no ioctl issued)\n");
      return 0;
   }

   if (ioctl(fd, PVR_DRM_IOCTL_SRVKM_CMD, &cmd) < 0) {
      printf("    ioctl failed: %s\n", strerror(errno));
      return -1;
   }

   return 0;
}

/* --------------------------------------------------------------- DRM node --
 *
 * Open a render node and ask DRM core who owns it.  Only after the name
 * matches "pvr" may a caller send a Services command: the driver ioctl number
 * 0x40 means something entirely different to every other DRM driver.
 */
struct pvr_node_info {
   char name[32];
   char date[32];
   char desc[64];
   int major, minor, patchlevel;
};

static inline int pvr_drm_get_version(int fd, struct pvr_node_info *info)
{
   struct pvr_drm_version v;

   memset(info, 0, sizeof(*info));
   memset(&v, 0, sizeof(v));

   /* First pass: lengths only (all pointers NULL). */
   if (ioctl(fd, PVR_DRM_IOCTL_VERSION, &v) < 0)
      return -1;

   info->major = v.version_major;
   info->minor = v.version_minor;
   info->patchlevel = v.version_patchlevel;

   /* Second pass: bounded reads into fixed buffers. */
   char name[sizeof(info->name)] = { 0 };
   char date[sizeof(info->date)] = { 0 };
   char desc[sizeof(info->desc)] = { 0 };

   v.name_len = v.name_len < sizeof(name) - 1 ? v.name_len : sizeof(name) - 1;
   v.date_len = v.date_len < sizeof(date) - 1 ? v.date_len : sizeof(date) - 1;
   v.desc_len = v.desc_len < sizeof(desc) - 1 ? v.desc_len : sizeof(desc) - 1;
   v.name = name;
   v.date = date;
   v.desc = desc;

   if (ioctl(fd, PVR_DRM_IOCTL_VERSION, &v) < 0)
      return -1;

   memcpy(info->name, name, sizeof(name));
   memcpy(info->date, date, sizeof(date));
   memcpy(info->desc, desc, sizeof(desc));
   return 0;
}

static inline bool pvr_node_is_pvr(const struct pvr_node_info *info)
{
   return strcmp(info->name, PVR_DRM_DRIVER_NAME) == 0;
}

static inline bool pvr_node_is_ddk113(const struct pvr_node_info *info)
{
   return info->major == (int)DDK113_VERSION_MAJ &&
          info->minor == (int)DDK113_VERSION_MIN &&
          info->patchlevel == (int)DDK113_VERSION_BUILD;
}

#define PVR_NODE_PATH_MAX 64

/* Collect /dev/dri/renderD* in name order.  Returns the count, fills paths. */
static inline int pvr_list_render_nodes(char paths[][PVR_NODE_PATH_MAX], int max)
{
   static const char dir[] = "/dev/dri";
   DIR *d = opendir(dir);
   int n = 0;

   if (!d)
      return -1;

   for (struct dirent *e; (e = readdir(d)) != NULL;) {
      if (strncmp(e->d_name, "renderD", 7) != 0)
         continue;
      if (strlen(e->d_name) + sizeof(dir) + 1 > PVR_NODE_PATH_MAX)
         continue;
      if (n >= max)
         break;
      memcpy(paths[n], dir, sizeof(dir) - 1);
      paths[n][sizeof(dir) - 1] = '/';
      strcpy(paths[n] + sizeof(dir), e->d_name);
      n++;
   }
   closedir(d);

   for (int i = 1; i < n; i++) {
      char tmp[PVR_NODE_PATH_MAX];
      int j = i;
      memcpy(tmp, paths[i], sizeof(tmp));
      while (j > 0 && strcmp(paths[j - 1], tmp) > 0) {
         memcpy(paths[j], paths[j - 1], sizeof(tmp));
         j--;
      }
      memcpy(paths[j], tmp, sizeof(tmp));
   }
   return n;
}


/* ----------------------------------------------------- open / connect -----
 *
 * Shared by pvralign and pvrcompute.  pvrmem.c predates these and keeps its
 * own equivalent; it has been run end to end on the device, so it is left
 * alone deliberately.
 */

/* Pick the PVR render node: the one given with --node, else the first node
 * whose DRM name is "pvr".  Never sends a Services command to a node it has
 * not identified. */
static inline int pvr_find_pvr_node(const struct pvr_probe_opts *o,
                                    char path[PVR_NODE_PATH_MAX])
{
   char nodes[16][PVR_NODE_PATH_MAX];

   if (o->node) {
      if (strlen(o->node) >= PVR_NODE_PATH_MAX)
         return -1;
      memcpy(path, o->node, strlen(o->node) + 1);
      return 0;
   }

   int n = pvr_list_render_nodes(nodes, 16);
   if (n <= 0)
      return -1;

   for (int i = 0; i < n; i++) {
      int fd = open(nodes[i], O_RDWR | O_CLOEXEC);
      if (fd < 0)
         continue;
      struct pvr_node_info info;
      bool match = pvr_drm_get_version(fd, &info) == 0 && pvr_node_is_pvr(&info);
      close(fd);
      if (match) {
         memcpy(path, nodes[i], PVR_NODE_PATH_MAX);
         return 0;
      }
   }
   return -1;
}

/* Open the PVR node and verify the driver name and version before any
 * Services command goes out.  Returns the fd, or -1. */
static inline int pvr_open_pvr_node(const struct pvr_probe_opts *o,
                                    char *path_out, size_t path_out_size)
{
   char path[PVR_NODE_PATH_MAX];

   if (pvr_find_pvr_node(o, path) != 0) {
      fprintf(stderr, "no PVR render node found (looked for DRM name \"%s\")\n",
              PVR_DRM_DRIVER_NAME);
      return -1;
   }

   int fd = open(path, O_RDWR | O_CLOEXEC);
   if (fd < 0) {
      fprintf(stderr, "open %s: %s\n", path, strerror(errno));
      return -1;
   }

   struct pvr_node_info info;
   if (pvr_drm_get_version(fd, &info) != 0) {
      fprintf(stderr, "%s: DRM_IOCTL_VERSION: %s\n", path, strerror(errno));
      close(fd);
      return -1;
   }

   printf("  node               %s\n", path);
   printf("  driver             \"%s\" %d.%d.%d\n", info.name, info.major,
          info.minor, info.patchlevel);

   if (!pvr_node_is_pvr(&info)) {
      fprintf(stderr,
              "%s: driver is \"%s\", not \"%s\"; refusing to send a Services "
              "command (ioctl 0x%x means something else entirely on another "
              "DRM driver)\n",
              path, info.name, PVR_DRM_DRIVER_NAME,
              (unsigned)PVR_DRM_IOCTL_SRVKM_CMD);
      close(fd);
      return -1;
   }

   if (!pvr_node_is_ddk113(&info)) {
      if (!o->force) {
         fprintf(stderr,
                 "%s: DRM version %d.%d.%d is not %u.%u.%u; use --force to go "
                 "on anyway\n",
                 path, info.major, info.minor, info.patchlevel,
                 DDK113_VERSION_MAJ, DDK113_VERSION_MIN, DDK113_VERSION_BUILD);
         close(fd);
         return -1;
      }
      fprintf(stderr, "%s: --force: continuing on DRM version %d.%d.%d\n", path,
              info.major, info.minor, info.patchlevel);
   }

   if (path_out && path_out_size)
      snprintf(path_out, path_out_size, "%s", path);
   return fd;
}

/* One SRVCORE/CONNECT.  Prints the BVNC and the capability flags.  Returns 0
 * only if the ioctl went through and eError was PVRSRV_OK. */
static inline int pvr_connect(int fd, const struct pvr_probe_opts *o)
{
   struct ddk113_in_connect in = {
      .ui32Flags = PVR_SRV_FLAGS_CLIENT_64BIT_COMPAT
                   | (o->hwperf_stream ? 0u : PVR_SRV_NO_HWPERF_CLIENT_STREAM),
      .ui32ClientBuildOptions = PVR_SRV_RGX_BUILD_OPTIONS_KM,
      .ui32ClientDDKVersion = DDK113_VERSION_PACKED,
      .ui32ClientDDKBuild = DDK113_VERSION_BUILD,
   };
   struct ddk113_out_connect out = { 0 };

   if (pvr_bridge_call(fd, o, "SRVCORE/CONNECT", DDK113_BRIDGE_GROUP_SRVCORE,
                       DDK113_BRIDGE_SRVCORE_CONNECT, &in, sizeof(in), &out,
                       sizeof(out)) != 0)
      return -1;

   if (o->dry_run)
      return 0;

   printf("    eError           %u (%s)\n", out.eError,
          pvr_srv_error_name(out.eError));
   if (out.eError != 0)
      return -1;

   unsigned bvnc[4];
   pvr_bvnc_unpack(out.ui64PackedBvnc, bvnc);
   printf("    kernel arch      %u-bit\n", out.ui8KernelArch ? 64u : 32u);
   printf("    BVNC             %u.%u.%u.%u%s\n", bvnc[0], bvnc[1], bvnc[2],
          bvnc[3],
          out.ui64PackedBvnc == PVR_BVNC_EXPECTED ? " (GE8320, as expected)"
                                                  : " (UNEXPECTED)");
   printf("    capability flags 0x%08" PRIx32 "\n", out.ui32CapabilityFlags);
   return 0;
}

static inline void pvr_disconnect(int fd, const struct pvr_probe_opts *o)
{
   struct ddk113_in_disconnect in = { .ui32EmptyStructPlaceholder = 0 };
   struct ddk113_out_disconnect out = { 0 };

   (void)pvr_bridge_call(fd, o, "SRVCORE/DISCONNECT",
                         DDK113_BRIDGE_GROUP_SRVCORE,
                         DDK113_BRIDGE_SRVCORE_DISCONNECT, &in, sizeof(in),
                         &out, sizeof(out));
}

#endif /* PVR_PROBE_COMMON_H */
