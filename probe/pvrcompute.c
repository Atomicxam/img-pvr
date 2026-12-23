/*
 * pvrcompute - the smallest compute job that can be attempted on the GE8320,
 * staged so each step can be stopped at and inspected.
 *
 * Read this before running it
 * ---------------------------
 * The kick itself is NOT reachable in this tree, on purpose.  A compute kick
 * carries an RGXFWIF_CMD_COMPUTE, and that structure is defined in
 * rgx_fwif_client.h, which Imagination ships only with the user-mode DDK.  It
 * is not in the kernel drop, so its layout for 1.13 is unknown.  The fields it
 * carries are firmware addresses; sending a guessed layout does not fail
 * cleanly, it points the firmware at the wrong memory.
 *
 * So steps 6 to 9 sit behind PVR_FWIF113_CMD_LAYOUT_CONFIRMED and this file
 * will not compile them until the layout has been established with
 * probe/pvralign on this exact device.  Steps 1 to 5 and the teardown are
 * complete and are worth running on their own: step 5 is the first use of the
 * ported RGXCMP/CreateComputeContext and of the 1.13 static compute context
 * state, which is the part of the compute path that can be tested without
 * knowing anything about commands.
 *
 * What is still missing even after the layout is known, stated plainly:
 *   - the CDM control stream, the PDS program and the USC shader that would
 *     write a value to memory.  Generating those by hand is possible but is a
 *     separate piece of work; the intended source is Mesa's own compiler, which
 *     cannot be built on this host (no LLVM/SPIRV-LLVM-Translator/libclc, see
 *     tools/t220_cross_build.sh).  Until then step 6 has nothing to assemble.
 *
 * Steps
 *   1  open the PVR render node, read the DRM version
 *   2  SRVCORE/CONNECT                                  (group 1,   func 0)
 *   3  SRVCORE/ALIGNMENTCHECK                           (group 1,   func 10)
 *   4  MM/DEVMEMINTCTXCREATE                            (group 6,   func 15)
 *   5  RGXCMP/RGXCREATECOMPUTECONTEXT                   (group 129, func 0)
 *   6  [GATED] assemble PDS/USC and the CDM control stream
 *   7  [GATED] RGXCMP/RGXKICKCDM2                       (group 129, func 6)
 *   8  [GATED] wait on the update fence, with a short timeout, never forever
 *   9  [GATED] read the result back and dump it
 *  10  RGXCMP/RGXDESTROYCOMPUTECONTEXT                  (group 129, func 1)
 *  11  MM/DEVMEMINTCTXDESTROY                           (group 6,   func 16)
 *  12  SRVCORE/DISCONNECT                               (group 1,   func 1)
 *
 * Teardown always runs, in reverse order, even after a failure or a
 * --stop-after.  Closing the fd is a valid recovery for anything left behind:
 * pvr_drm_release -> PVRSRVDeviceRelease tears down the whole connection.
 *
 * SPDX-License-Identifier: MIT
 */

#include "pvr_probe_common.h"
#include "fw-api/pvr_rogue_fwif_ddk113.h"

/* RGX_CONTEXT_PRIORITY, services/include/rgx_common.h: normal priority. */
#define PVRCOMPUTE_PRIORITY_NORMAL 2U

/*
 * ui32PackedCCBSizeU88: log2 of the client CCB allocation size in the low
 * byte, log2 of the maximum in the high byte.  The server clamps both against
 * RGX_CCB_SIZE_MIN/MAX_LOG2, so keep this small -- the CCB is firmware-shared
 * memory and this probe never writes a command into it.
 */
#define PVRCOMPUTE_CCB_SIZE_LOG2 12U
#define PVRCOMPUTE_CCB_MAX_SIZE_LOG2 14U
#define PVRCOMPUTE_PACKED_CCB_SIZE \
   ((PVRCOMPUTE_CCB_MAX_SIZE_LOG2 << 8) | PVRCOMPUTE_CCB_SIZE_LOG2)

/* PVRSRVRGXFrameworkCreateKM() calls DevmemFwAllocate() with the size given,
 * and a zero-byte firmware allocation is not something to find out about the
 * hard way.  img-pvr sends one zero word for "framework disabled"; do the same. */
static const uint32_t pvrcompute_rf_cmd_disabled;

struct compute_state {
   int fd;
   uint64_t devmem_ctx;
   uint64_t devmem_priv_data;
   uint64_t compute_ctx;
   bool connected;
};

static const uint32_t align_values[] = { DDK113_ALIGN_CHECK_VALUES };
static const char *const align_names[] = { DDK113_ALIGN_CHECK_NAMES };

static void usage(const char *argv0)
{
   fprintf(stderr,
      "usage: %s [options]\n"
      "\n"
      "Stages a minimal compute job.  Steps 6-9 (assemble, kick, wait, read)\n"
      "are compiled out until the client command layout is confirmed with\n"
      "pvralign; see the comment at the top of probe/pvrcompute.c.\n"
      "\n"
      "  --dry-run        describe every ioctl, issue none\n"
      "  --step           stop and ask before each step\n"
      "  --stop-after=N   run up to step N, then tear down\n"
      "  --node=PATH      use this DRM node instead of scanning /dev/dri\n"
      "  --timeout-ms=N   fence wait timeout, default 1000, never infinite\n"
      "  --force          continue even if the DRM version is not 1.13.5776728\n"
      "  -v, --verbose\n"
      "  -h, --help\n",
      argv0);
}

/* Returns true if step n should run.  Honours --stop-after and --step. */
static bool step_gate(const struct pvr_probe_opts *o, unsigned n, const char *what)
{
   if (o->stop_after && n > o->stop_after) {
      printf("step %-2u %-50s  SKIPPED (--stop-after=%u)\n", n, what,
             o->stop_after);
      return false;
   }
   printf("\nstep %-2u %s\n", n, what);
   if (o->step && !o->dry_run) {
      printf("        press Enter to run this step, Ctrl-C to stop here: ");
      fflush(stdout);
      int c;
      while ((c = getchar()) != '\n' && c != EOF)
         ;
   }
   return true;
}

int main(int argc, char **argv)
{
   struct pvr_probe_opts o = { 0 };
   struct compute_state s = { .fd = -1 };
   unsigned timeout_ms = 1000;
   int rc = 1;

   for (int i = 1; i < argc; i++) {
      const char *a = argv[i];
      if (!strcmp(a, "--dry-run"))
         o.dry_run = true;
      else if (!strcmp(a, "--step"))
         o.step = true;
      else if (!strcmp(a, "--force"))
         o.force = true;
      else if (!strcmp(a, "-v") || !strcmp(a, "--verbose"))
         o.verbose = true;
      else if (!strncmp(a, "--node=", 7))
         o.node = a + 7;
      else if (!strncmp(a, "--stop-after=", 13))
         o.stop_after = (unsigned)strtoul(a + 13, NULL, 10);
      else if (!strncmp(a, "--timeout-ms=", 13))
         timeout_ms = (unsigned)strtoul(a + 13, NULL, 10);
      else if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
         usage(argv[0]);
         return 0;
      } else {
         fprintf(stderr, "%s: unknown argument \"%s\"\n", argv[0], a);
         usage(argv[0]);
         return 2;
      }
   }

   if (sizeof(void *) != 8) {
      fprintf(stderr, "pvrcompute: 64-bit client only; rebuild for aarch64\n");
      return 2;
   }

   printf("pvrcompute: Services DDK %u.%u build %u, RGXCMP group %u\n",
          DDK113_VERSION_MAJ, DDK113_VERSION_MIN, DDK113_VERSION_BUILD,
          (unsigned)DDK113_BRIDGE_GROUP_RGXCMP);
   printf("  static compute context state  %zu bytes (1.13 layout, proven)\n",
          sizeof(struct ddk113_fwif_static_computecontext_state));
   printf("  fence wait timeout            %u ms\n", timeout_ms);
#if !defined(PVR_FWIF113_CMD_LAYOUT_CONFIRMED)
   printf("  kick                          NOT COMPILED IN "
          "(PVR_FWIF113_CMD_LAYOUT_CONFIRMED undefined)\n");
#endif
   if (o.dry_run)
      printf("  mode                          dry run, no ioctl will be issued\n");

   /* ------------------------------------------------------------- step 1 */
   if (step_gate(&o, 1, "open the PVR render node and read the DRM version")) {
      if (o.dry_run) {
         printf("  (dry run: not opening a node)\n");
      } else {
         s.fd = pvr_open_pvr_node(&o, NULL, 0);
         if (s.fd < 0)
            goto teardown;
      }
   }

   /* ------------------------------------------------------------- step 2 */
   if (step_gate(&o, 2, "SRVCORE/CONNECT")) {
      if (pvr_connect(s.fd, &o) != 0)
         goto teardown;
      s.connected = true;
   }

   /* ------------------------------------------------------------- step 3
    *
    * Not ceremony.  Everything after step 5 depends on the client command
    * layout, and this is the only way to check it against the firmware.  A
    * mismatch here is a hard stop.
    */
   if (step_gate(&o, 3, "SRVCORE/ALIGNMENTCHECK (confirm the firmware agrees)")) {
      uint32_t send[DDK113_ALIGN_CHECKS_UM_COUNT];
      unsigned unknown = 0;

      for (unsigned i = 0; i < DDK113_ALIGN_CHECKS_UM_COUNT; i++) {
         if (align_values[i] == DDK113_ALIGN_UNKNOWN) {
            unknown++;
            send[i] = 0xDEADBEDEU;
         } else {
            send[i] = align_values[i];
         }
      }

      struct ddk113_in_alignmentcheck in = {
         .ui32AlignChecksSize = DDK113_ALIGN_CHECKS_UM_COUNT,
         .pui32AlignChecks = (uint64_t)(uintptr_t)send,
      };
      struct ddk113_out_alignmentcheck out = { .eError = 0xdeadbeefU };

      if (pvr_bridge_call(s.fd, &o, "SRVCORE/ALIGNMENTCHECK",
                          DDK113_BRIDGE_GROUP_SRVCORE,
                          DDK113_BRIDGE_SRVCORE_ALIGNMENTCHECK,
                          &in, sizeof(in), &out, sizeof(out)) != 0)
         goto teardown;

      if (!o.dry_run) {
         printf("    eError           %u (%s)\n", out.eError,
                pvr_srv_error_name(out.eError));
         if (unknown) {
            printf("    %u of %u entries are still unknown and were sent as\n"
                   "    sentinels, so a mismatch here is expected.  Read the\n"
                   "    firmware's values with:\n"
                   "      dmesg | grep ALIGN_CHECKS_INIT\n"
                   "    and check that only the sentinel indices are listed:\n",
                   unknown, (unsigned)DDK113_ALIGN_CHECKS_UM_COUNT);
            for (unsigned i = 0; i < DDK113_ALIGN_CHECKS_UM_COUNT; i++)
               if (send[i] == 0xDEADBEDEU)
                  printf("      [%2u] %s\n", i, align_names[i]);
         } else if (out.eError != 0) {
            fprintf(stderr,
                    "    every entry was a proven value and the firmware still\n"
                    "    disagrees.  Something about this build or this device\n"
                    "    is not what the headers say.  Stopping.\n");
            goto teardown;
         } else {
            printf("    firmware agrees with all %u entries\n",
                   (unsigned)DDK113_ALIGN_CHECKS_UM_COUNT);
         }
      }
   }

   /* ------------------------------------------------------------- step 4
    *
    * The compute context needs a device memory context: the server resolves
    * hPrivData through RGXGetFWMemDescFromMemoryContextHandle() to find the
    * firmware memory context to attach the CDM context to.
    */
   if (step_gate(&o, 4, "MM/DEVMEMINTCTXCREATE (the compute context needs its "
                        "firmware memory context)")) {
      struct ddk113_in_devmemintctxcreate in = { .bbKernelMemoryCtx = 0 };
      struct ddk113_out_devmemintctxcreate out = { .eError = 0xdeadbeefU };

      if (pvr_bridge_call(s.fd, &o, "MM/DEVMEMINTCTXCREATE",
                          DDK113_BRIDGE_GROUP_MM,
                          DDK113_BRIDGE_MM_DEVMEMINTCTXCREATE,
                          &in, sizeof(in), &out, sizeof(out)) != 0)
         goto teardown;

      if (!o.dry_run) {
         printf("    eError           %u (%s)\n", out.eError,
                pvr_srv_error_name(out.eError));
         if (out.eError != 0)
            goto teardown;
         s.devmem_ctx = out.hDevMemServerContext;
         s.devmem_priv_data = out.hPrivData;
         printf("    context          %#" PRIx64 "\n", s.devmem_ctx);
         printf("    priv data        %#" PRIx64 "\n", s.devmem_priv_data);
         printf("    CPU cache line   %u bytes\n", out.ui32CPUCacheLineSize);
      }
   }

   /* ------------------------------------------------------------- step 5
    *
    * The first exercise of the ported RGXCMP/CreateComputeContext and of the
    * 1.13 static compute context state.  No command is involved, so this is
    * testable without knowing the kick layout.
    *
    * The static state is sent all-zero: this probe has no context-switch
    * programs to point it at, and a compute context that is never kicked never
    * context-switches.  cdm_context_state_base_addr is therefore zero, which is
    * also what img-pvr's working 1.11 port leaves it at.
    */
   if (step_gate(&o, 5, "RGXCMP/RGXCREATECOMPUTECONTEXT")) {
      struct ddk113_fwif_static_computecontext_state state = { 0 };
      struct ddk113_in_rgxcreatecomputecontext in = {
         .ui32Priority = PVRCOMPUTE_PRIORITY_NORMAL,
         .ui32FrameworkCmdize = sizeof(pvrcompute_rf_cmd_disabled),
         .psFrameworkCmd = (uint64_t)(uintptr_t)&pvrcompute_rf_cmd_disabled,
         .hPrivData = s.devmem_priv_data,
         .ui32StaticComputeContextStateSize = sizeof(state),
         .psStaticComputeContextState = (uint64_t)(uintptr_t)&state,
         .ui32PackedCCBSizeU88 = PVRCOMPUTE_PACKED_CCB_SIZE,
         .ui32ContextFlags = 0,
         .ui64RobustnessAddress = 0,
         .ui32MaxDeadlineMS = 0,
      };
      struct ddk113_out_rgxcreatecomputecontext out = { .eError = 0xdeadbeefU };

      printf("    static state     %u bytes, all zero\n",
             in.ui32StaticComputeContextStateSize);
      printf("    packed CCB size  %#x (alloc 2^%u, max 2^%u)\n",
             PVRCOMPUTE_PACKED_CCB_SIZE, PVRCOMPUTE_CCB_SIZE_LOG2,
             PVRCOMPUTE_CCB_MAX_SIZE_LOG2);

      if (pvr_bridge_call(s.fd, &o, "RGXCMP/RGXCREATECOMPUTECONTEXT",
                          DDK113_BRIDGE_GROUP_RGXCMP,
                          DDK113_BRIDGE_RGXCMP_RGXCREATECOMPUTECONTEXT,
                          &in, sizeof(in), &out, sizeof(out)) != 0)
         goto teardown;

      if (!o.dry_run) {
         printf("    eError           %u (%s)\n", out.eError,
                pvr_srv_error_name(out.eError));
         if (out.eError != 0)
            goto teardown;
         s.compute_ctx = out.hComputeContext;
         printf("    compute context  %#" PRIx64 "\n", s.compute_ctx);
      }
   }

#if defined(PVR_FWIF113_CMD_LAYOUT_CONFIRMED)
#error "steps 6-9 are not implemented: confirming the command layout is necessary but not sufficient. A compute kick also needs a CDM control stream, a PDS program and a USC shader, and none of those are generated yet (see the header comment). Implement them before defining this macro."
#else
   if (!o.stop_after || o.stop_after >= 6) {
      printf("\nsteps 6-9 (assemble, kick, wait, read) are not compiled in.\n"
             "  RGXFWIF_CMD_COMPUTE's layout is unknown for 1.13 and this probe\n"
             "  refuses to assemble a kick from a guess.  Run pvralign and read\n"
             "  its dmesg output first.  Even then, the CDM control stream, the\n"
             "  PDS program and the USC shader still have to be produced.\n");
   }
#endif

   rc = 0;

teardown:
   /* ------------------------------------------------------- steps 10-12 */
   if (s.compute_ctx) {
      printf("\nstep 10 RGXCMP/RGXDESTROYCOMPUTECONTEXT\n");
      struct ddk113_in_rgxdestroycomputecontext in = {
         .hComputeContext = s.compute_ctx,
      };
      struct ddk113_out_rgxdestroycomputecontext out = { .eError = 0xdeadbeefU };
      if (pvr_bridge_call(s.fd, &o, "RGXCMP/RGXDESTROYCOMPUTECONTEXT",
                          DDK113_BRIDGE_GROUP_RGXCMP,
                          DDK113_BRIDGE_RGXCMP_RGXDESTROYCOMPUTECONTEXT,
                          &in, sizeof(in), &out, sizeof(out)) == 0
          && !o.dry_run) {
         printf("    eError           %u (%s)\n", out.eError,
                pvr_srv_error_name(out.eError));
      }
   }

   if (s.devmem_ctx) {
      printf("\nstep 11 MM/DEVMEMINTCTXDESTROY\n");
      struct ddk113_in_devmemintctxdestroy in = {
         .hDevmemServerContext = s.devmem_ctx,
      };
      struct ddk113_out_devmemintctxdestroy out = { .eError = 0xdeadbeefU };
      if (pvr_bridge_call(s.fd, &o, "MM/DEVMEMINTCTXDESTROY",
                          DDK113_BRIDGE_GROUP_MM,
                          DDK113_BRIDGE_MM_DEVMEMINTCTXDESTROY,
                          &in, sizeof(in), &out, sizeof(out)) == 0
          && !o.dry_run) {
         printf("    eError           %u (%s)\n", out.eError,
                pvr_srv_error_name(out.eError));
      }
   }

   if (s.connected) {
      printf("\nstep 12 SRVCORE/DISCONNECT\n");
      pvr_disconnect(s.fd, &o);
   }

   if (s.fd >= 0)
      close(s.fd);

   printf("\npvrcompute: %s\n", rc == 0 ? "done" : "stopped on error");
   return rc;
}
