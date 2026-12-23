/*
 * pvrprobe -- is there a PowerVR Services DDK 1.13 GPU behind /dev/dri/renderD*,
 * and will it accept a connection from this userspace?
 *
 * What it does, in order, and nothing else:
 *   1. enumerate /dev/dri/renderD*;
 *   2. for each, open(O_RDWR) and DRM_IOCTL_VERSION (a DRM core ioctl, served
 *      by drm_version(), no driver code involved);
 *   3. skip any node whose driver name is not "pvr";
 *   4. on a pvr node, issue exactly ONE SRVCORE/CONNECT.
 *
 * Why that is a reasonable first contact (read from the kernel source this
 * device runs, drivers/gpu/mediatek/gpu_rgx/m1.13ED5776728):
 *   - pvr_drm.c registers DRM_IOCTL_DEF_DRV(PVR_SRVKM_CMD, ..., DRM_RENDER_ALLOW),
 *     so a render node is the supported entry point and needs no DRM master.
 *   - There is no DRM_SRVKM_INIT in 1.13; drm_open() -> pvr_drm_open() ->
 *     PVRSRVDeviceOpen() already created the connection, and
 *     PVRSRV_BridgeDispatchKM() only refuses when that connection is gone.
 *   - BridgedDispatchKM() range-checks group and function against the dispatch
 *     table (PVRSRV_ERROR_BRIDGE_EINVAL), caps in/out sizes against
 *     PVRSRV_MAX_BRIDGE_IN_SIZE/OUT_SIZE (PVRSRV_ERROR_BRIDGE_ERANGE), and a
 *     group that is not built returns PVRSRV_ERROR_BRIDGE_ENOTTY from DummyBW.
 *     All of those are clean returns, not faults.
 *   - PVRSRVConnectKM() validates build options, DDK version and DDK build with
 *     PVR_GOTO_WITH_ERROR; only the DDK *version* is fatal, and the build
 *     revision is a warning because PVRSRV_STRICT_COMPAT_CHECK is not defined.
 *
 * What it still costs on the device: CONNECT is not read-only.  It stamps
 * PVRSRV_DATA::sDriverInfo with this client's build info and, unless
 * SRV_NO_HWPERF_CLIENT_STREAM is set, creates a per-client transport-layer
 * stream.  This probe sets that flag by default, so a run allocates nothing in
 * Services beyond the connection drm_open() already made, and closing the fd
 * tears it down (pvr_drm_release -> PVRSRVDeviceRelease).
 *
 * The one real hazard is sending a payload that is shorter than the struct the
 * server dereferences: BridgedDispatchKM copies in_data_size bytes into a
 * pooled buffer and the server then reads sizeof(its own struct) from it, so a
 * short payload makes the server act on stale bytes from a previous call.
 * Every size this program sends is pinned by _Static_assert, and
 * probe/abi_check_ddk113.c proves those sizes against the real headers.
 *
 * SPDX-License-Identifier: MIT
 */

#include "pvr_probe_common.h"

#define MAX_NODES 16

static void usage(const char *argv0)
{
   fprintf(stderr,
           "usage: %s [options]\n"
           "  --dry-run            describe every ioctl, issue none\n"
           "  --node=/dev/dri/XXX  probe only this node\n"
           "  --force              CONNECT even if the DRM version is not 1.13.5776728\n"
           "  --hwperf-stream      let CONNECT create the client HWPerf TL stream\n"
           "  -v, --verbose        extra detail on stderr\n"
           "  -h, --help\n",
           argv0);
}

static void print_caps(uint32_t caps)
{
   static const struct {
      uint32_t bit;
      const char *name;
   } bits[] = {
      { PVR_SRV_CACHE_COHERENT_DEVICE_FLAG, "CACHE_COHERENT_DEVICE" },
      { PVR_SRV_CACHE_COHERENT_CPU_FLAG, "CACHE_COHERENT_CPU" },
      { PVR_SRV_CACHE_COHERENT_EMULATE_FLAG, "CACHE_COHERENT_EMULATE" },
      { PVR_SRV_PDUMP_IS_RECORDING, "PDUMP_IS_RECORDING" },
      { PVR_SRV_NONMAPPABLE_MEMORY_PRESENT_FLAG, "NONMAPPABLE_MEMORY_PRESENT" },
      { PVR_SRV_DEVMEM_SVM_ALLOC_UNSUPPORTED, "DEVMEM_SVM_ALLOC_UNSUPPORTED" },
      { PVR_SRV_DEVMEM_SVM_ALLOC_SUPPORTED, "DEVMEM_SVM_ALLOC_SUPPORTED" },
      { PVR_SRV_DEVMEM_SVM_ALLOC_CANFAIL, "DEVMEM_SVM_ALLOC_CANFAIL" },
      { PVR_SRV_FBCDC_V3_1_USED, "FBCDC_V3_1_USED" },
   };

   printf("  capability flags   0x%08" PRIx32, caps);
   for (size_t i = 0; i < sizeof(bits) / sizeof(bits[0]); i++) {
      if (caps & bits[i].bit)
         printf(" %s", bits[i].name);
   }
   uint32_t known = 0;
   for (size_t i = 0; i < sizeof(bits) / sizeof(bits[0]); i++)
      known |= bits[i].bit;
   if (caps & ~known)
      printf(" (unknown bits 0x%08" PRIx32 ")", caps & ~known);
   printf("\n");
}

/* Returns: 0 connected, 1 not a pvr node / skipped, 2 failed. */
static int probe_node(const char *path, const struct pvr_probe_opts *o)
{
   struct pvr_node_info info;
   int fd = -1;
   int rc = 2;

   printf("%s:\n", path);

   if (o->dry_run) {
      printf("  (dry run: not opening the node)\n");
   } else {
      fd = open(path, O_RDWR | O_CLOEXEC);
      if (fd < 0) {
         printf("  open: %s\n", strerror(errno));
         return 2;
      }
   }

   if (o->dry_run) {
      memset(&info, 0, sizeof(info));
      snprintf(info.name, sizeof(info.name), "%s", PVR_DRM_DRIVER_NAME);
      snprintf(info.desc, sizeof(info.desc), "%s", PVR_DRM_DRIVER_DESC);
      info.major = (int)DDK113_VERSION_MAJ;
      info.minor = (int)DDK113_VERSION_MIN;
      info.patchlevel = (int)DDK113_VERSION_BUILD;
      printf("  DRM_IOCTL_VERSION  (dry run: assuming the expected answer)\n");
   } else if (pvr_drm_get_version(fd, &info) < 0) {
      printf("  DRM_IOCTL_VERSION: %s\n", strerror(errno));
      goto out;
   }

   printf("  driver             \"%s\" %d.%d.%d  date \"%s\"\n",
          info.name, info.major, info.minor, info.patchlevel, info.date);
   printf("  desc               \"%s\"\n", info.desc);

   if (!pvr_node_is_pvr(&info)) {
      printf("  -> not the PVR driver (expected \"%s\"); no Services command sent\n",
             PVR_DRM_DRIVER_NAME);
      rc = 1;
      goto out;
   }

   if (!pvr_node_is_ddk113(&info)) {
      printf("  -> PVR driver, but DDK %d.%d build %d, not %u.%u build %u\n",
             info.major, info.minor, info.patchlevel,
             DDK113_VERSION_MAJ, DDK113_VERSION_MIN, DDK113_VERSION_BUILD);
      if (!o->force) {
         printf("     refusing to CONNECT; the payload layout is only proved for "
                "1.13.5776728 (use --force to try anyway)\n");
         rc = 1;
         goto out;
      }
      printf("     --force given: continuing with the 1.13 payload layout\n");
   }

   /* --------------------------------------------------------- one CONNECT */
   struct ddk113_in_connect in = {
      .ui32Flags = PVR_SRV_FLAGS_CLIENT_64BIT_COMPAT |
                   (o->hwperf_stream ? 0U : PVR_SRV_NO_HWPERF_CLIENT_STREAM),
      .ui32ClientBuildOptions = PVR_SRV_RGX_BUILD_OPTIONS_KM,
      .ui32ClientDDKVersion = DDK113_VERSION_PACKED,
      .ui32ClientDDKBuild = DDK113_VERSION_BUILD,
   };
   /* Pre-set to a value the kernel never returns, so "the kernel wrote this"
    * can be told apart from "nothing came back". */
   struct ddk113_out_connect out = { .eError = 0xdeadbeefU };

   printf("  CONNECT input      flags=0x%08" PRIx32 " options=0x%08" PRIx32
          " ddk=%u.%u build=%" PRIu32 "\n",
          in.ui32Flags, in.ui32ClientBuildOptions,
          in.ui32ClientDDKVersion >> 16, in.ui32ClientDDKVersion & 0xffff,
          in.ui32ClientDDKBuild);

   if (pvr_bridge_call(fd, o, "SRVCORE/CONNECT",
                       DDK113_BRIDGE_GROUP_SRVCORE, DDK113_BRIDGE_SRVCORE_CONNECT,
                       &in, (uint32_t)sizeof(in), &out, (uint32_t)sizeof(out)) < 0)
      goto out;

   if (o->dry_run) {
      rc = 0;
      goto out;
   }

   printf("  eError             %" PRIu32 " (%s)\n",
          out.eError, pvr_srv_error_name(out.eError));

   if (out.eError != DDK113_PVRSRV_OK) {
      if (out.eError == DDK113_PVRSRV_ERROR_DDK_VERSION_MISMATCH)
         printf("     -> the kernel is not DDK 1.13; check pvrversion.h of the "
                "tree it was built from\n");
      else if (out.eError == DDK113_PVRSRV_ERROR_BUILD_OPTIONS_MISMATCH)
         printf("     -> RGX_BUILD_OPTIONS_KM differs; recompute it from the "
                "kernel's config_kernel_*.h and rgx_options.h\n");
      else if (out.eError == DDK113_PVRSRV_ERROR_BRIDGE_ENOTTY)
         printf("     -> the SRVCORE bridge group is not built into this kernel\n");
      rc = 2;
      goto out;
   }

   unsigned bvnc[4];
   pvr_bvnc_unpack(out.ui64PackedBvnc, bvnc);

   printf("  kernel arch        %u-bit\n", out.ui8KernelArch);
   print_caps(out.ui32CapabilityFlags);
   printf("  packed BVNC        0x%016" PRIx64 " -> %u.%u.%u.%u%s\n",
          out.ui64PackedBvnc, bvnc[0], bvnc[1], bvnc[2], bvnc[3],
          out.ui64PackedBvnc == PVR_BVNC_EXPECTED ? " (GE8320, as expected)" : "");

   if (out.ui8KernelArch != 64)
      printf("  !! kernel reports %u-bit; this build assumes 8-byte handles\n",
             out.ui8KernelArch);
   if (out.ui64PackedBvnc != PVR_BVNC_EXPECTED)
      printf("  !! BVNC is not 22.87.104.18; this is a different Rogue core\n");

   rc = 0;

out:
   if (fd >= 0)
      close(fd);
   return rc;
}

int main(int argc, char **argv)
{
   struct pvr_probe_opts o = { .hwperf_stream = false };

   for (int i = 1; i < argc; i++) {
      const char *a = argv[i];
      if (!strcmp(a, "--dry-run") || !strcmp(a, "--dry"))
         o.dry_run = true;
      else if (!strcmp(a, "--force"))
         o.force = true;
      else if (!strcmp(a, "--hwperf-stream"))
         o.hwperf_stream = true;
      else if (!strcmp(a, "-v") || !strcmp(a, "--verbose"))
         o.verbose = true;
      else if (!strncmp(a, "--node=", 7))
         o.node = a + 7;
      else if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
         usage(argv[0]);
         return 0;
      } else {
         fprintf(stderr, "%s: unknown argument \"%s\"\n", argv[0], a);
         usage(argv[0]);
         return 2;
      }
   }

   printf("pvrprobe: PowerVR Services DDK %u.%u build %u, client pointer size %zu\n",
          DDK113_VERSION_MAJ, DDK113_VERSION_MIN, DDK113_VERSION_BUILD,
          sizeof(void *));
   printf("  SRVKM ioctl        0x%08lx (_IOWR('d', 0x%02x, %zu))\n",
          (unsigned long)PVR_DRM_IOCTL_SRVKM_CMD, PVR_DRM_COMMAND_BASE,
          sizeof(struct pvr_drm_srvkm_cmd));
   printf("  DRM version ioctl  0x%08lx\n", (unsigned long)PVR_DRM_IOCTL_VERSION);
   if (o.dry_run)
      printf("  mode               dry run, no ioctl will be issued\n");
   printf("\n");

   if (sizeof(void *) != 8) {
      fprintf(stderr,
              "pvrprobe: this build is 32-bit; handles on the wire are 8 bytes and\n"
              "          the payload layout here assumes a 64-bit client. Rebuild "
              "for aarch64.\n");
      return 2;
   }

   char nodes[MAX_NODES][PVR_NODE_PATH_MAX];
   int n;

   if (o.node) {
      if (strlen(o.node) >= sizeof(nodes[0])) {
         fprintf(stderr, "pvrprobe: --node path too long\n");
         return 2;
      }
      snprintf(nodes[0], sizeof(nodes[0]), "%s", o.node);
      n = 1;
   } else if (o.dry_run) {
      snprintf(nodes[0], sizeof(nodes[0]), "/dev/dri/renderD128");
      n = 1;
      printf("(dry run: pretending /dev/dri/renderD128 exists)\n");
   } else {
      n = pvr_list_render_nodes(nodes, MAX_NODES);
      if (n < 0) {
         fprintf(stderr, "pvrprobe: /dev/dri: %s\n", strerror(errno));
         return 2;
      }
      if (n == 0) {
         fprintf(stderr, "pvrprobe: no /dev/dri/renderD* found\n");
         return 2;
      }
   }

   int connected = 0, skipped = 0, failed = 0;
   for (int i = 0; i < n; i++) {
      switch (probe_node(nodes[i], &o)) {
      case 0: connected++; break;
      case 1: skipped++; break;
      default: failed++; break;
      }
      printf("\n");
   }

   printf("pvrprobe: %d connected, %d skipped, %d failed\n",
          connected, skipped, failed);
   return connected ? 0 : 1;
}
