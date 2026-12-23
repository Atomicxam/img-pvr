/*
 * pvralign - read the firmware's own structure-layout table off the device.
 *
 * Why this exists
 * ---------------
 * The four client kick commands (RGXFWIF_CMDTA, CMD3D, CMDTRANSFER,
 * CMD_COMPUTE) are defined in rgx_fwif_client.h, which Imagination ships only
 * with the user-mode DDK.  It is not in the kernel source drop, so their
 * layouts cannot be asserted against anything and a kick built from a guessed
 * layout writes firmware addresses into the wrong fields.
 *
 * The firmware knows them, though, and the driver will tell us:
 *
 *   - RGXFWSetupAlignChecks() (rgxfwutils.c:583) allocates a firmware-shared
 *     buffer laid out as <KM count><KM array><UM count><UM array>, fills the
 *     KM half and sets the UM count to zero for the firmware to fill in.
 *   - RGXAlignmentCheck() (rgxinit.c:1816) takes a client array, compares the
 *     count, then compares element by element, and for every difference logs
 *       "size/offset mismatch in RGXFW_ALIGN_CHECKS_INIT[%d] between UM(%d) and FW(%d)"
 *     at PVR_DBG_ERROR.  config_kernel_user_mt6765.h defines PVRSRV_NEED_PVR_DPF,
 *     so this reaches dmesg on the shipping build.
 *   - The path in is SRVCORE/ALIGNMENTCHECK (group 1, function 10).
 *
 * So: send the 35 entries we can prove from the kernel headers, put a sentinel
 * in the 8 we cannot, and read the firmware's numbers out of dmesg.  If the 35
 * proven ones produce no mismatch lines, that simultaneously confirms the
 * array length and the index of every slot, which is what makes the 8 answers
 * trustworthy.
 *
 * What it costs
 * -------------
 * RGXAlignmentCheck only acquires an already-mapped CPU address for the
 * firmware allocation, compares integers, and releases it.  It allocates
 * nothing, queues nothing to the GPU, and changes no client state.  A mismatch
 * is reported as PVRSRV_ERROR_INVALID_ALIGNMENT in eError and nothing else
 * happens.  This is the cheapest useful thing that can be asked of the
 * firmware.
 *
 * SPDX-License-Identifier: MIT
 */

#include "pvr_probe_common.h"
#include "fw-api/pvr_rogue_fwif_ddk113.h"

#include <sys/mman.h>

static const uint32_t align_values[] = { DDK113_ALIGN_CHECK_VALUES };
static const char *const align_names[] = { DDK113_ALIGN_CHECK_NAMES };

_Static_assert(sizeof(align_values) / sizeof(align_values[0])
                  == DDK113_ALIGN_CHECKS_UM_COUNT,
               "align value count");
_Static_assert(sizeof(align_names) / sizeof(align_names[0])
                  == DDK113_ALIGN_CHECKS_UM_COUNT,
               "align name count");
_Static_assert(DDK113_ALIGN_CHECKS_UM_COUNT <= DDK113_FWIF_ALIGN_CHECKS_UM_MAX,
               "the server rejects a longer array with BRIDGE_ARRAY_SIZE_TOO_BIG");

/*
 * The sentinel the unknown slots are sent as.  Requirements: it must differ
 * from any plausible size or offset so the firmware value is always printed,
 * and it must survive the uint32 round trip.  The kernel prints both values
 * with %d, so this shows up as -559038754 in the log; that is fine and makes
 * the sentinel lines easy to grep.
 */
#define PVRALIGN_SENTINEL 0xDEADBEDEU

struct align_result {
   bool seen;
   uint32_t fw_value;
};

static void usage(const char *argv0)
{
   fprintf(stderr,
      "usage: %s [options]\n"
      "\n"
      "Sends one SRVCORE/ALIGNMENTCHECK so the firmware's structure layout\n"
      "table can be recovered from dmesg.  Allocates nothing and queues no GPU\n"
      "work; see the comment at the top of probe/pvralign.c.\n"
      "\n"
      "  --dry-run        print the array and the ioctl, send nothing\n"
      "  --node=PATH      use this DRM node instead of scanning /dev/dri\n"
      "  --probe-count    find the firmware's array length instead of assuming 43\n"
      "  --all-sentinel   send sentinels in all 43 slots, not just the 8 unknown\n"
      "  --force          continue even if the DRM version is not 1.13.5776728\n"
      "  -v, --verbose\n"
      "  -h, --help\n",
      argv0);
}

/* Print the array we are about to send, so the dmesg indices can be read
 * against something without going back to the source. */
static void dump_array(const uint32_t *v, unsigned n, bool all_sentinel)
{
   printf("  align-check array: %u entries (RGXFW_ALIGN_CHECKS_INIT0, no TLA, no FASTRENDER_DM)\n", n);
   for (unsigned i = 0; i < n; i++) {
      bool unknown = (v[i] == PVRALIGN_SENTINEL);
      printf("    [%2u] %-12s %-56s", i,
             unknown ? "SENTINEL" : "proven", align_names[i]);
      if (unknown)
         printf(" <- firmware will print its value\n");
      else
         printf(" = %u\n", v[i]);
   }
   if (all_sentinel)
      printf("    (--all-sentinel: every slot is a sentinel, so the firmware\n"
             "     prints all %u of its values and nothing is taken on trust)\n", n);
}

int main(int argc, char **argv)
{
   struct pvr_probe_opts o = { 0 };
   bool probe_count = false;
   bool all_sentinel = false;

   for (int i = 1; i < argc; i++) {
      const char *a = argv[i];
      if (!strcmp(a, "--dry-run"))
         o.dry_run = true;
      else if (!strcmp(a, "-v") || !strcmp(a, "--verbose"))
         o.verbose = true;
      else if (!strcmp(a, "--force"))
         o.force = true;
      else if (!strcmp(a, "--probe-count"))
         probe_count = true;
      else if (!strcmp(a, "--all-sentinel"))
         all_sentinel = true;
      else if (!strncmp(a, "--node=", 7))
         o.node = a + 7;
      else if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
         usage(argv[0]);
         return 0;
      } else {
         fprintf(stderr, "%s: unknown option %s\n", argv[0], a);
         usage(argv[0]);
         return 2;
      }
   }

   printf("pvralign: PowerVR Services DDK %u.%u build %u\n",
          DDK113_VERSION_MAJ, DDK113_VERSION_MIN, DDK113_VERSION_BUILD);
   printf("  SRVKM ioctl        0x%lx\n", (unsigned long)PVR_DRM_IOCTL_SRVKM_CMD);
   printf("  bridge             SRVCORE/ALIGNMENTCHECK group=%u func=%u\n",
          (unsigned)DDK113_BRIDGE_GROUP_SRVCORE,
          (unsigned)DDK113_BRIDGE_SRVCORE_ALIGNMENTCHECK);
   if (o.dry_run)
      printf("  mode               dry run, no ioctl will be issued\n");

   /* Build the array. */
   uint32_t send[DDK113_ALIGN_CHECKS_UM_COUNT];
   for (unsigned i = 0; i < DDK113_ALIGN_CHECKS_UM_COUNT; i++) {
      if (all_sentinel || align_values[i] == DDK113_ALIGN_UNKNOWN)
         send[i] = PVRALIGN_SENTINEL;
      else
         send[i] = align_values[i];
   }
   dump_array(send, DDK113_ALIGN_CHECKS_UM_COUNT, all_sentinel);

   int fd = -1;
   char node[PVR_NODE_PATH_MAX];
   if (!o.dry_run) {
      fd = pvr_open_pvr_node(&o, node, sizeof(node));
      if (fd < 0)
         return 1;
      if (pvr_connect(fd, &o) != 0) {
         close(fd);
         return 1;
      }
   }

   int rc = 0;

   /*
    * Optionally establish the firmware's array length first.  RGXAlignmentCheck
    * compares the count before touching the elements, so a wrong count is
    * reported as a size mismatch and costs one line of log rather than 43.
    * We only need this if the 43 we derived from the feature flags is wrong.
    */
   if (probe_count) {
      printf("\n--probe-count: the firmware's count is whatever makes the size\n"
             "  mismatch line disappear.  Watch dmesg for\n"
             "    \"Mismatching sizes of RGXFW_ALIGN_CHECKS_INIT array between UM(n) and FW(m)\"\n"
             "  Note the kernel prints the wrong thing for FW there (it reports\n"
             "  the first array element, not the count: rgxinit.c post-increments\n"
             "  the pointer before the PVR_DPF), so read UM(n) and the fact that\n"
             "  it complained, not FW(m).\n");
   }

   struct ddk113_in_alignmentcheck in = {
      .ui32AlignChecksSize = DDK113_ALIGN_CHECKS_UM_COUNT,
      .pui32AlignChecks = (uint64_t)(uintptr_t)send,
   };
   struct ddk113_out_alignmentcheck out = { .eError = 0 };

   printf("\n");
   if (pvr_bridge_call(fd, &o, "SRVCORE/ALIGNMENTCHECK",
                       DDK113_BRIDGE_GROUP_SRVCORE,
                       DDK113_BRIDGE_SRVCORE_ALIGNMENTCHECK,
                       &in, sizeof(in), &out, sizeof(out)) != 0) {
      rc = 1;
      goto out_close;
   }

   if (!o.dry_run) {
      printf("  eError             %u (%s)\n", out.eError,
             pvr_srv_error_name(out.eError));

      switch (out.eError) {
      case 0:
         if (all_sentinel) {
            printf("\n  Unexpected: PVRSRV_OK with every slot a sentinel.  That can\n"
                   "  only mean the firmware's UM array is all 0x%08x too, i.e. it\n"
                   "  was never filled in.  Treat the dmesg values as unavailable.\n",
                   PVRALIGN_SENTINEL);
         } else {
            /*
             * Since 2026-12-23 the table is complete, so this is the PASS path:
             * a SM-T220 running 1.13.5776728 answers PVRSRV_OK with an empty
             * dmesg [VERIFICADO].  The control is --all-sentinel, which must
             * then report 43 mismatches.
             */
            printf("\n  PVRSRV_OK: the firmware agrees with all %u entries.\n"
                   "  This is the expected result and the layout this binary was\n"
                   "  built with is this firmware's layout.  dmesg should contain\n"
                   "  no ALIGN_CHECKS_INIT line at all.\n"
                   "\n"
                   "  Control, to prove the check is live rather than vacuous:\n"
                   "    %s --all-sentinel        (expect 43 mismatch lines)\n",
                   DDK113_ALIGN_CHECKS_UM_COUNT, argv[0]);
         }
         break;
      default:
         if (all_sentinel) {
            printf("\n  A non-zero eError is the expected outcome for\n"
                   "  --all-sentinel: every slot is meant to mismatch.  Read the\n"
                   "  firmware's numbers out of dmesg.\n");
         } else {
            printf("\n  FAILED: the firmware disagrees with an entry this binary\n"
                   "  treats as known.  The layout compiled in is NOT this\n"
                   "  firmware's.  Do not kick anything: read the dmesg line, which\n"
                   "  names the index and gives both values, and re-derive the\n"
                   "  table before using any of it.\n");
         }
         break;
      }

      printf("\n  Next step, as root on the device:\n"
             "    dmesg | grep -E 'ALIGN_CHECKS_INIT|Mismatching sizes'\n"
             "\n"
             "  Expect exactly %u line(s) of the form\n"
             "    size/offset mismatch in RGXFW_ALIGN_CHECKS_INIT[i] between UM(u) and FW(f)\n"
             "  A mismatch on an entry that is NOT a sentinel means this array is\n"
             "  not the array this firmware expects and every index below is\n"
             "  meaningless -- stop and re-derive it before using any of it.\n",
             all_sentinel ? DDK113_ALIGN_CHECKS_UM_COUNT : 0u);

      printf("\n  Slots whose firmware value is being sought:\n");
      for (unsigned i = 0; i < DDK113_ALIGN_CHECKS_UM_COUNT; i++)
         if (send[i] == PVRALIGN_SENTINEL)
            printf("    [%2u] %s\n", i, align_names[i]);

      if (out.eError != 0)
         rc = 0; /* a mismatch is success for this probe */
   }

out_close:
   if (fd >= 0) {
      pvr_disconnect(fd, &o);
      close(fd);
   }
   return rc;
}
