/*
 * pvrkick - the first real work this GPU is asked to do.
 *
 * Two kicks, in increasing order of risk.  Neither runs unless --kick says so.
 *
 *   --kick=sync   RGXKICKSYNC/RGXKickSync2 (136, 2).  The firmware dequeues a
 *                 RGXFWIF_CCB_CMD_TYPE_NULL command on RGXFWIF_DM_GP and the
 *                 only thing it does is the UFO updates.  No control stream, no
 *                 PDS program, no shader, no device address that this process
 *                 chose: the only addresses involved are the UFO addresses the
 *                 kernel itself computed from a sync prim block handle.  There
 *                 is nothing here that can page-fault.  It is, as far as this
 *                 driver is concerned, the minimum possible proof that the
 *                 firmware is alive and executing client commands.
 *
 *   --kick=cdm    RGXCMP/RGXKickCDM2 (129, 6) with a real RGXFWIF_CMD_COMPUTE.
 *                 The compute data master runs a CDM control stream that
 *                 contains nothing but CDMCTRL_STREAM_TERMINATE, so no shader
 *                 runs, but the CDM itself fetches and retires the stream.
 *                 This is the first time the 3D core proper is given work.
 *
 * Both prove completion the same way, and it is a real memory result rather
 * than a return code: the kick carries one client UFO update against a sync
 * primitive block that this process has mmap()ed.  The block is allocated by
 * RGXAllocUFOBlock() with ZERO_ON_ALLOC, GPU_UNCACHED and CPU_WRITE_COMBINE
 * (rgxinit.c), so it starts at zero, the firmware's write is not sitting in a
 * cache, and this process can simply read the word.  When it changes from 0 to
 * the value we asked for, the firmware has executed the command.  Nothing else
 * in the system writes that word.
 *
 * The wait is a bounded poll, never a blocking ioctl and never infinite.
 *
 * Steps
 *    1  open the PVR render node, read the DRM version
 *    2  SRVCORE/CONNECT                                   (1,   0)
 *    3  SRVCORE/ALIGNMENTCHECK, all 43 entries known      (1,  10)
 *    4  MM/HEAPCFGHEAPCOUNT + HEAPCFGHEAPDETAILS          (6,  30/32)
 *    5  MM/DEVMEMINTCTXCREATE                             (6,  15)
 *    6  MM/DEVMEMINTHEAPCREATE                            (6,  17)
 *    7  SYNC/ALLOCSYNCPRIMITIVEBLOCK, then mmap it        (2,   0)
 *    8  cdm only: PMR for the control stream, reserve, map, mmap, fill
 *    9  cdm only: CACHE/CACHEOPQUEUE over the stream      (13,  0)
 *   10  create the context: kicksync (136, 0) or compute (129, 0)
 *   11  THE KICK, only with --kick                        (136, 2) / (129, 6)
 *   12  poll the sync prim word until it changes, with --timeout-ms
 *   13  teardown, always, in reverse order
 *
 * Recovery: every server object this creates is owned by the connection, so
 * killing the process closes the fd, which runs PVRSRVDeviceRelease and tears
 * the whole thing down.  If a kick is lost the poll times out and says so; the
 * teardown still runs and the destroys retry while the firmware holds on.
 *
 * SPDX-License-Identifier: MIT
 */

#include "pvr_probe_common.h"
#include "pvr_srv_memflags_ddk113.h"
#include "fw-api/pvr_rogue_fwif_ddk113.h"

#include <sys/mman.h>
#include <time.h>

#define PVR_HEAPNAME_MAX 64
#define PVR_MAX_HEAPS 64
#define PVR_DESTROY_RETRIES 500U /* ~0.5 s at 1 ms */

/* include/public/powervr/pvrsrv_sync_ext.h */
#define PVR_NO_FENCE (-1)
#define PVR_NO_TIMELINE (-1)
#define PVR_SYNC_NAME_LENGTH 32 /* the server copies exactly this many bytes */

/* include/cache_ops.h */
#define PVR_CACHE_OP_NONE 0x0U
#define PVR_CACHE_OP_CLEAN 0x1U
#define PVR_CACHE_OP_INVALIDATE 0x2U
#define PVR_CACHE_OP_FLUSH 0x3U

/* services/include/rgx_common.h */
#define PVR_CONTEXT_PRIORITY_NORMAL 2U

/*
 * ui32PackedCCBSizeU88: log2 of the client CCB allocation in the low byte, log2
 * of the maximum in the high byte.  rgxccb.h puts the safe range at 13..18 and
 * FASE 3 confirmed on the device that 12 is rejected.  Zero means "use the
 * per-DM default", which is what PVRSRVRGXCreateKickSyncContextKM does, so the
 * kicksync context asks for nothing.
 */
#define PVRKICK_CCB_SIZE_LOG2 13U
#define PVRKICK_CCB_MAX_SIZE_LOG2 14U
#define PVRKICK_PACKED_CCB_SIZE \
   ((PVRKICK_CCB_MAX_SIZE_LOG2 << 8) | PVRKICK_CCB_SIZE_LOG2)

/* The value the firmware is asked to write into the sync prim.  Any non-zero
 * value would do; this one is recognisable in a hexdump and is not a plausible
 * accident. */
#define PVRKICK_UPDATE_VALUE 0x5ACA0001U

/* PVRSRVRGXFrameworkCreateKM() passes the size straight to DevmemFwAllocate(),
 * so "no framework" is one zero word, not a zero-length allocation. */
static const uint32_t pvrkick_rf_cmd_disabled;

static const uint32_t align_values[] = { DDK113_ALIGN_CHECK_VALUES };
static const char *const align_names[] = { DDK113_ALIGN_CHECK_NAMES };

enum kick_kind {
   KICK_NONE = 0,
   KICK_SYNC,
   KICK_CDM,
};

struct heap_desc {
   char name[PVR_HEAPNAME_MAX];
   uint64_t base;
   uint64_t length;
   uint64_t reserved;
   uint32_t log2_page_size;
   uint32_t log2_import_align;
};

struct kick_state {
   int fd;
   bool connected;

   uint32_t heap_count;
   int heap_index;
   struct heap_desc heaps[PVR_MAX_HEAPS];
   uint32_t page_size;

   uint64_t devmem_ctx;
   uint64_t devmem_priv;
   uint64_t srv_heap;

   /* sync prim block: the completion evidence */
   uint64_t sync_handle;
   uint64_t sync_pmr;          /* PMR_LOCAL_EXPORT_HANDLE, not mmap()able */
   uint64_t sync_ext;          /* process-wide import handle for it */
   uint64_t sync_map_pmr;      /* PHYSMEM_PMR, the one mmap() accepts */
   uint32_t sync_fw_addr;
   uint32_t sync_block_size;
   volatile uint32_t *sync_map;
   size_t sync_map_size;

   /* CDM control stream */
   uint64_t stream_pmr;
   uint64_t stream_reservation;
   uint64_t stream_mapping;
   uint64_t stream_dev_addr;
   void *stream_map;
   size_t stream_map_size;

   uint32_t cache_op_seq_num;

   uint64_t kicksync_ctx;
   uint64_t compute_ctx;
};

/* eError sits in a packed payload; pass its offset, never its address. */
#define E_OFF offsetof(__typeof__(out), eError)

static void usage(const char *argv0)
{
   fprintf(stderr,
      "usage: %s [options]\n"
      "\n"
      "Without --kick nothing is submitted: every resource is built, the exact\n"
      "bytes that would be sent are printed, and it all comes back down again.\n"
      "\n"
      "  --kick=sync      submit RGXKICKSYNC/RGXKickSync2 (CCB_CMD_TYPE_NULL on\n"
      "                   DM_GP): no stream, no shader, nothing that can fault\n"
      "  --kick=cdm       submit RGXCMP/RGXKickCDM2 with a CDM control stream\n"
      "                   that is a single CDMCTRL_STREAM_TERMINATE\n"
      "  --all-slots      put the stream address in all three slots at once;\n"
      "                   the pre-2026-12-23 behaviour, kept to reproduce it\n"
      "  --hwr-settle-ms=N  how long to let a fault be accounted for before\n"
      "                   reading the HWR count back, default 50\n"
      "  --ignore-hwr     report the UFO result even if the HWR count rose;\n"
      "                   for deliberately faulting experiments\n"
      "  --cdm-slot=N     put the stream address in only slot N (0, 8 or 24) of\n"
      "                   RGXFWIF_CMD_COMPUTE instead of all three; use this to\n"
      "                   work out which slot is CDM_CTRL_STREAM_BASE\n"
      "  --cached-stream  allocate the control stream CPU-cached, so the\n"
      "                   CACHE/CACHEOPQUEUE flush in step 9 is load-bearing\n"
      "  --timeout-ms=N   completion poll timeout, default 1000, never infinite\n"
      "  --repeat=N       do steps 10-12 N times on the same context\n"
      "  --dry-run        describe every ioctl, issue none\n"
      "  --step           stop and ask before each step\n"
      "  --stop-after=N   run up to step N, then tear down\n"
      "  --node=PATH      use this DRM node instead of scanning /dev/dri\n"
      "  --heap-name=NAME heap to take the control stream from\n"
      "  --force          continue even if the DRM version is not 1.13.5776728\n"
      "  -v, --verbose\n"
      "  -h, --help\n",
      argv0);
}

static bool step_gate(const struct pvr_probe_opts *o, unsigned n, const char *what)
{
   if (o->stop_after && n > o->stop_after) {
      printf("step %-2u %-54s SKIPPED (--stop-after=%u)\n", n, what, o->stop_after);
      return false;
   }
   printf("\nstep %-2u %s\n", n, what);
   if (o->step && !o->dry_run) {
      printf("        press Enter to run this step, Ctrl-C to stop here: ");
      fflush(stdout);
      int c;
      while ((c = getchar()) != '\n' && c != EOF)
         ;
      if (c == EOF)
         return false;
   }
   return true;
}

static bool call_ok(struct kick_state *s, const struct pvr_probe_opts *o,
                    const char *what, uint32_t group, uint32_t func, void *in,
                    uint32_t in_size, void *out, uint32_t out_size,
                    size_t e_offset)
{
   uint32_t e;

   if (pvr_bridge_call(s->fd, o, what, group, func, in, in_size, out, out_size) < 0)
      return false;
   if (o->dry_run)
      return false; /* nothing came back; the payload must not be trusted */

   memcpy(&e, (const char *)out + e_offset, sizeof(e));
   printf("    eError           %" PRIu32 " (%s)\n", e, pvr_srv_error_name(e));
   return e == DDK113_PVRSRV_OK;
}

static void call_destroy(struct kick_state *s, const struct pvr_probe_opts *o,
                         const char *what, uint32_t group, uint32_t func,
                         void *in, uint32_t in_size, void *out,
                         uint32_t out_size, size_t e_offset)
{
   for (uint32_t tries = 0; tries < PVR_DESTROY_RETRIES; tries++) {
      static const uint32_t sentinel = 0xdeadbeefU;
      uint32_t e;

      memcpy((char *)out + e_offset, &sentinel, sizeof(sentinel));
      if (pvr_bridge_call(s->fd, o, what, group, func, in, in_size, out,
                          out_size) < 0)
         return;
      if (o->dry_run)
         return;

      memcpy(&e, (const char *)out + e_offset, sizeof(e));
      if (e != DDK113_PVRSRV_ERROR_RETRY) {
         printf("    eError           %" PRIu32 " (%s)\n", e,
                pvr_srv_error_name(e));
         return;
      }
      {
         struct timespec ts = { .tv_sec = 0, .tv_nsec = 1000000 };
         nanosleep(&ts, NULL);
      }
   }
   printf("    still PVRSRV_ERROR_RETRY after %u tries; giving up on this "
          "object, closing the fd will clean it up\n", PVR_DESTROY_RETRIES);
}

static void hexdump(const char *label, const void *p, size_t n)
{
   const unsigned char *b = p;
   printf("    %s (%zu bytes)\n", label, n);
   for (size_t i = 0; i < n; i += 16) {
      printf("      %04zx ", i);
      for (size_t j = 0; j < 16 && i + j < n; j++)
         printf("%02x%s", b[i + j], j == 7 ? "  " : " ");
      printf("\n");
   }
}

static uint64_t now_ms(void)
{
   struct timespec ts;
   clock_gettime(CLOCK_MONOTONIC, &ts);
   return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000);
}

/* ------------------------------------------------------------------ step 11
 *
 * RGXKickSync2.  One client UFO update, no check fence, no update timeline.
 * With iUpdateTimeline == PVRSRV_NO_TIMELINE the server creates no output
 * fence at all (rgxkicksync.c mirrors rgxcompute.c here), so no sw_sync device
 * and no fence fd are needed: the client sync prim update IS the completion
 * signal, which is precisely what this probe wants to observe.
 */
static bool kick_sync(struct kick_state *s, const struct pvr_probe_opts *o,
                      uint32_t update_value)
{
   uint64_t block = s->sync_handle;
   uint32_t offset = 0;
   uint32_t value = update_value;
   char name[PVR_SYNC_NAME_LENGTH] = "pvrkick";

   struct ddk113_in_rgxkicksync2 in = {
      .hKickSyncContext = s->kicksync_ctx,
      .ui32ClientCacheOpSeqNum = s->cache_op_seq_num,
      .ui32ClientUpdateCount = 1,
      .phUpdateUFODevVarBlock = (uint64_t)(uintptr_t)&block,
      .pui32UpdateDevVarOffset = (uint64_t)(uintptr_t)&offset,
      .pui32UpdateValue = (uint64_t)(uintptr_t)&value,
      .hCheckFenceFD = PVR_NO_FENCE,
      .hTimelineFenceFD = PVR_NO_TIMELINE,
      .puiUpdateFenceName = (uint64_t)(uintptr_t)name,
      .ui32ExtJobRef = 0x7220,
   };
   struct ddk113_out_rgxkicksync2 out = { .eError = 0xdeadbeefU };

   printf("    update           sync prim block %#" PRIx64
          " offset %u -> 0x%08" PRIx32 "\n", block, offset, value);
   printf("    check fence      none (%d)   update timeline  none (%d)\n",
          PVR_NO_FENCE, PVR_NO_TIMELINE);
   printf("    cache op seq     %" PRIu32 "\n", s->cache_op_seq_num);
   if (o->verbose)
      hexdump("PVRSRV_BRIDGE_IN_RGXKICKSYNC2", &in, sizeof(in));

   if (!call_ok(s, o, "RGXKICKSYNC/RGXKICKSYNC2",
                DDK113_BRIDGE_GROUP_RGXKICKSYNC,
                DDK113_BRIDGE_RGXKICKSYNC_RGXKICKSYNC2, &in, sizeof(in), &out,
                sizeof(out), E_OFF))
      return false;

   printf("    update fence fd  %d (expected %d, no timeline was asked for)\n",
          out.hUpdateFenceFD, PVR_NO_FENCE);
   if (out.hUpdateFenceFD >= 0) {
      /* Should not happen without a timeline, but never leak an fd. */
      close(out.hUpdateFenceFD);
   }
   return true;
}

/* RGXKickCDM2 with a terminate-only control stream. */
static bool kick_cdm(struct kick_state *s, const struct pvr_probe_opts *o,
                     uint32_t update_value, int cdm_slot, bool all_slots)
{
   struct ddk113_fwif_cmd_compute cmd;
   uint64_t block = s->sync_handle;
   uint32_t offset = 0;
   uint32_t value = update_value;
   char name[PVR_SYNC_NAME_LENGTH] = "pvrkick-cdm";

   if (all_slots)
      ddk113_cdm_cmd_init_all_slots(&cmd, s->stream_dev_addr);
   else if (cdm_slot >= 0)
      ddk113_cdm_cmd_init_one_slot(&cmd, s->stream_dev_addr, (unsigned)cdm_slot);
   else
      ddk113_cdm_cmd_init(&cmd, s->stream_dev_addr);

   struct ddk113_in_rgxkickcdm2 in = {
      .hComputeContext = s->compute_ctx,
      .ui32ClientCacheOpSeqNum = s->cache_op_seq_num,
      .ui32ClientUpdateCount = 1,
      .phClientUpdateUFOSyncPrimBlock = (uint64_t)(uintptr_t)&block,
      .pui32ClientUpdateOffset = (uint64_t)(uintptr_t)&offset,
      .pui32ClientUpdateValue = (uint64_t)(uintptr_t)&value,
      .hCheckFenceFd = PVR_NO_FENCE,
      .hUpdateTimeline = PVR_NO_TIMELINE,
      .puiUpdateFenceName = (uint64_t)(uintptr_t)name,
      .ui32CmdSize = (uint32_t)sizeof(cmd),
      .psDMCmd = (uint64_t)(uintptr_t)&cmd,
      .ui32PDumpFlags = 0,
      .ui32ExtJobRef = 0x7221,
      .ui32NumOfWorkgroups = 0,
      .ui32NumOfWorkitems = 0,
      .ui64DeadlineInus = 0,
   };
   struct ddk113_out_rgxkickcdm2 out = { .eError = 0xdeadbeefU };

   printf("    control stream   device VA %#" PRIx64
          ", first dword 0x%08" PRIx32 " (CDMCTRL_STREAM_TERMINATE)\n",
          s->stream_dev_addr, DDK113_CDMCTRL_STREAM_TERMINATE);
   if (all_slots)
      printf("    command slots    all three 8-byte slots (0, 8, 24) hold that "
             "address (reproducing the old experiment)\n");
   else if (cdm_slot >= 0)
      printf("    command slots    only slot %d holds that address; the other "
             "two are zero%s\n", cdm_slot,
             cdm_slot == 8 ? "" : "   *** EXPECTED TO FAULT ***");
   else
      printf("    command slots    cdm_ctrl_stream_base (byte 8) only; the "
             "other two are zero\n");
   printf("    update           sync prim block %#" PRIx64
          " offset %u -> 0x%08" PRIx32 "\n", block, offset, value);
   printf("    cache op seq     %" PRIu32 "\n", s->cache_op_seq_num);
   hexdump("RGXFWIF_CMD_COMPUTE", &cmd, sizeof(cmd));
   if (o->verbose)
      hexdump("PVRSRV_BRIDGE_IN_RGXKICKCDM2", &in, sizeof(in));

   if (!call_ok(s, o, "RGXCMP/RGXKICKCDM2", DDK113_BRIDGE_GROUP_RGXCMP,
                DDK113_BRIDGE_RGXCMP_RGXKICKCDM2, &in, sizeof(in), &out,
                sizeof(out), E_OFF))
      return false;

   printf("    update fence     %d (expected %d)\n", out.hUpdateFence,
          PVR_NO_FENCE);
   if (out.hUpdateFence >= 0)
      close(out.hUpdateFence);
   return true;
}

/* ------------------------------------------------------------------ step 12
 *
 * Bounded poll of the mmap()ed sync prim.  The block is CPU write-combined and
 * GPU uncached, so there is nothing to invalidate; a plain volatile read sees
 * the firmware's store.  Returns true if it reached the expected value.
 */
/*
 * The HWR counter.  This is the only honest completion test.
 *
 * A client UFO update is performed by the firmware's recovery path as well as
 * by normal retirement: on a SM-T220, a CDM control-stream page fault still
 * ends with the sync prim holding the expected value [VERIFICADO 2026-12-23].
 * So "the sync prim changed" does NOT mean "the work ran".  What distinguishes
 * them is RGXFWIF_HWRINFOBUF: pvr_debug.c:1063 prints the sum of
 * aui32HwrDmLockedUpCount over every DM as "HWR Event Count".  A clean kick
 * leaves it alone; a faulted one bumps it by one.
 */
#define PVRKICK_STATUS_PATH "/proc/pvr/status"

static bool read_hwr_count(uint32_t *out, const char **why)
{
   FILE *f = fopen(PVRKICK_STATUS_PATH, "re");
   char line[256];

   if (!f) {
      *why = strerror(errno);
      return false;
   }
   while (fgets(line, sizeof(line), f)) {
      unsigned long v;
      if (sscanf(line, "HWR Event Count: %lu", &v) == 1) {
         fclose(f);
         *out = (uint32_t)v;
         return true;
      }
   }
   fclose(f);
   *why = "no \"HWR Event Count:\" line";
   return false;
}

/*
 * Read it again after giving the firmware time to notice a fault.  The UFO
 * update can land before the HWR is accounted for, so sampling immediately
 * after the sync prim changes can miss the very event we are looking for.
 */
static bool hwr_settled(uint32_t before, unsigned settle_ms, bool *rose)
{
   const char *why = "";
   uint32_t after = 0;
   struct timespec ts = {
      .tv_sec = settle_ms / 1000,
      .tv_nsec = (long)(settle_ms % 1000) * 1000000L,
   };

   nanosleep(&ts, NULL);
   if (!read_hwr_count(&after, &why)) {
      printf("    HWR count       unreadable after the kick (%s)\n", why);
      return false;
   }
   *rose = after > before;
   printf("    HWR count       %" PRIu32 " -> %" PRIu32 "%s\n", before, after,
          *rose ? "   *** THE GPU FAULTED ***" : "   (unchanged)");
   return true;
}

static bool wait_for_update(struct kick_state *s, uint32_t expect,
                            unsigned timeout_ms)
{
   const uint64_t deadline = now_ms() + timeout_ms;
   uint32_t seen = 0;
   uint64_t polls = 0;

   if (!s->sync_map) {
      printf("    no CPU mapping of the sync prim block; cannot observe "
             "completion\n");
      return false;
   }

   for (;;) {
      seen = s->sync_map[0];
      polls++;
      if (seen == expect) {
         printf("    sync prim became 0x%08" PRIx32 " after %" PRIu64
                " polls, %" PRIu64 " ms\n", seen, polls,
                timeout_ms - (deadline - now_ms()));
         /*
          * Deliberately NOT "the firmware executed the command": a fault
          * reaches here too, because the recovery path performs the UFO update
          * as well.  The verdict is step 12b, against the HWR counter.
          */
         return true;
      }
      if (seen != 0) {
         printf("    sync prim is 0x%08" PRIx32 ", which is neither 0 nor the "
                "0x%08" PRIx32 " that was asked for; something else wrote it\n",
                seen, expect);
         return false;
      }
      if (now_ms() >= deadline)
         break;
      {
         struct timespec ts = { .tv_sec = 0, .tv_nsec = 200000 }; /* 0.2 ms */
         nanosleep(&ts, NULL);
      }
   }

   printf("    TIMEOUT after %u ms: sync prim is still 0x%08" PRIx32
          " (%" PRIu64 " polls).\n", timeout_ms, seen, polls);
   printf("    The kick was accepted but nothing completed.  Look for an MMU\n"
          "    page fault, a firmware lockup or an HWR in dmesg before trying\n"
          "    again, and do not repeat it blindly.\n");
   return false;
}

int main(int argc, char **argv)
{
   struct pvr_probe_opts o = { 0 };
   struct kick_state s = { .fd = -1, .heap_index = -1 };
   enum kick_kind kick = KICK_NONE;
   unsigned timeout_ms = 1000;
   unsigned repeat = 1;
   int cdm_slot = -1;
   bool cached_stream = false;
   bool all_slots = false;
   bool ignore_hwr = false;
   unsigned hwr_settle_ms = 50;
   const char *want_heap_name = NULL;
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
      else if (!strcmp(a, "--cached-stream"))
         cached_stream = true;
      else if (!strcmp(a, "--all-slots"))
         all_slots = true;
      else if (!strncmp(a, "--hwr-settle-ms=", 16))
         hwr_settle_ms = (unsigned)strtoul(a + 16, NULL, 10);
      else if (!strcmp(a, "--ignore-hwr"))
         ignore_hwr = true;
      else if (!strcmp(a, "--kick=sync"))
         kick = KICK_SYNC;
      else if (!strcmp(a, "--kick=cdm"))
         kick = KICK_CDM;
      else if (!strncmp(a, "--node=", 7))
         o.node = a + 7;
      else if (!strncmp(a, "--heap-name=", 12))
         want_heap_name = a + 12;
      else if (!strncmp(a, "--stop-after=", 13))
         o.stop_after = (unsigned)strtoul(a + 13, NULL, 10);
      else if (!strncmp(a, "--timeout-ms=", 13))
         timeout_ms = (unsigned)strtoul(a + 13, NULL, 10);
      else if (!strncmp(a, "--repeat=", 9))
         repeat = (unsigned)strtoul(a + 9, NULL, 10);
      else if (!strncmp(a, "--cdm-slot=", 11))
         cdm_slot = (int)strtol(a + 11, NULL, 10);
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
      fprintf(stderr, "pvrkick: 64-bit client only; rebuild for aarch64\n");
      return 2;
   }
   if (cdm_slot != -1 && cdm_slot != 0 && cdm_slot != 8 && cdm_slot != 24) {
      fprintf(stderr, "pvrkick: --cdm-slot must be 0, 8 or 24\n");
      return 2;
   }
   if (all_slots && cdm_slot != -1) {
      fprintf(stderr, "pvrkick: --all-slots and --cdm-slot are exclusive\n");
      return 2;
   }
   if (hwr_settle_ms > 10000) {
      fprintf(stderr, "pvrkick: --hwr-settle-ms must be <= 10000\n");
      return 2;
   }
   if (repeat < 1)
      repeat = 1;
   if (timeout_ms == 0) {
      fprintf(stderr, "pvrkick: --timeout-ms=0 is not allowed; the wait is "
                      "never infinite\n");
      return 2;
   }

   printf("pvrkick: Services DDK %u.%u build %u\n", DDK113_VERSION_MAJ,
          DDK113_VERSION_MIN, DDK113_VERSION_BUILD);
   printf("  kick                 %s\n",
          kick == KICK_NONE ? "NONE (build everything, submit nothing)"
          : kick == KICK_SYNC ? "RGXKICKSYNC/RGXKickSync2 (136, 2)"
                              : "RGXCMP/RGXKickCDM2 (129, 6)");
   printf("  completion proof     one client UFO update on a mmap()ed sync "
          "prim block\n");
   printf("  poll timeout         %u ms (bounded, never infinite)\n", timeout_ms);
   printf("  repeats              %u\n", repeat);
   printf("  RGXFWIF_CMD_COMPUTE  %zu bytes, registers at %u\n",
          sizeof(struct ddk113_fwif_cmd_compute),
          (unsigned)DDK113_FWIF_CMD_COMPUTE_REGS_OFFSET);
   if (o.dry_run)
      printf("  mode                 dry run, no ioctl will be issued\n");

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
    * Every one of the 43 entries is a known value now, so unlike in FASE 3
    * the expected answer is PVRSRV_OK.  If it is not, the client command
    * layout this binary was built with does not match this firmware and a kick
    * must not be attempted: stop.
    */
   if (step_gate(&o, 3, "SRVCORE/ALIGNMENTCHECK (the firmware must agree about "
                        "all 43 entries)")) {
      uint32_t send[DDK113_ALIGN_CHECKS_UM_COUNT];
      unsigned unknown = 0;

      for (unsigned i = 0; i < DDK113_ALIGN_CHECKS_UM_COUNT; i++) {
         send[i] = align_values[i];
         if (align_values[i] == DDK113_ALIGN_UNKNOWN)
            unknown++;
      }
      if (unknown) {
         fprintf(stderr, "    %u entries are still DDK113_ALIGN_UNKNOWN; this "
                         "binary must not kick\n", unknown);
         goto teardown;
      }

      struct ddk113_in_alignmentcheck in = {
         .ui32AlignChecksSize = DDK113_ALIGN_CHECKS_UM_COUNT,
         .pui32AlignChecks = (uint64_t)(uintptr_t)send,
      };
      struct ddk113_out_alignmentcheck out = { .eError = 0xdeadbeefU };

      printf("    sending          %u entries, including CMD_COMPUTE size %u "
             "offset %u\n", (unsigned)DDK113_ALIGN_CHECKS_UM_COUNT,
             send[DDK113_ALIGN_IDX_CMD_COMPUTE_SIZE],
             send[DDK113_ALIGN_IDX_CMD_COMPUTE_REGS]);

      if (!call_ok(&s, &o, "SRVCORE/ALIGNMENTCHECK",
                   DDK113_BRIDGE_GROUP_SRVCORE,
                   DDK113_BRIDGE_SRVCORE_ALIGNMENTCHECK, &in, sizeof(in), &out,
                   sizeof(out), E_OFF)) {
         if (!o.dry_run) {
            fprintf(stderr,
                    "    the firmware disagrees with the layout this binary\n"
                    "    was built with.  Run\n"
                    "      dmesg | grep ALIGN_CHECKS_INIT\n"
                    "    to see which entries, and do NOT kick.  Expected\n"
                    "    entries, for reference:\n");
            for (unsigned i = 0; i < DDK113_ALIGN_CHECKS_UM_COUNT; i++)
               fprintf(stderr, "      [%2u] %-56s %u\n", i, align_names[i],
                       send[i]);
            goto teardown;
         }
      } else {
         printf("    the firmware agrees with all %u entries: the client "
                "command layout is right\n",
                (unsigned)DDK113_ALIGN_CHECKS_UM_COUNT);
      }
   }

   /* ------------------------------------------------------------- step 4 */
   if (step_gate(&o, 4, "MM/HEAPCFGHEAPCOUNT and HEAPCFGHEAPDETAILS")) {
      struct ddk113_in_heapcfgheapcount cin = { .ui32HeapConfigIndex = 0 };
      struct ddk113_out_heapcfgheapcount cout = { .eError = 0xdeadbeefU };

      if (call_ok(&s, &o, "MM/HEAPCFGHEAPCOUNT", DDK113_BRIDGE_GROUP_MM,
                  DDK113_BRIDGE_MM_HEAPCFGHEAPCOUNT, &cin, sizeof(cin), &cout,
                  sizeof(cout), offsetof(__typeof__(cout), eError))) {
         s.heap_count = cout.ui32NumHeaps;
         if (s.heap_count > PVR_MAX_HEAPS)
            s.heap_count = PVR_MAX_HEAPS;
         printf("    heaps            %" PRIu32 "\n", s.heap_count);
      } else if (!o.dry_run) {
         goto teardown;
      }

      for (uint32_t i = 0; i < s.heap_count; i++) {
         struct heap_desc *h = &s.heaps[i];
         struct ddk113_in_heapcfgheapdetails in = {
            .ui32HeapConfigIndex = 0,
            .ui32HeapIndex = i,
            .ui32HeapNameBufSz = sizeof(h->name),
            .puiHeapNameOut = (uint64_t)(uintptr_t)h->name,
         };
         struct ddk113_out_heapcfgheapdetails out = {
            .puiHeapNameOut = in.puiHeapNameOut,
            .eError = 0xdeadbeefU,
         };

         if (pvr_bridge_call(s.fd, &o, "MM/HEAPCFGHEAPDETAILS",
                             DDK113_BRIDGE_GROUP_MM,
                             DDK113_BRIDGE_MM_HEAPCFGHEAPDETAILS, &in,
                             sizeof(in), &out, sizeof(out)) < 0)
            goto teardown;
         if (o.dry_run || out.eError != DDK113_PVRSRV_OK)
            break;

         h->name[sizeof(h->name) - 1] = '\0';
         h->base = out.sDevVAddrBase;
         h->length = out.uiHeapLength;
         h->reserved = out.uiReservedRegionLength;
         h->log2_page_size = out.ui32Log2DataPageSizeOut;
         h->log2_import_align = out.ui32Log2ImportAlignmentOut;
         printf("    [%2" PRIu32 "] %-28s base %#012" PRIx64 " len %#010" PRIx64
                " reserved %#06" PRIx64 " page 2^%" PRIu32 "\n",
                i, h->name, h->base, h->length, h->reserved, h->log2_page_size);
      }

      if (want_heap_name) {
         for (uint32_t i = 0; i < s.heap_count; i++)
            if (!strcmp(s.heaps[i].name, want_heap_name))
               s.heap_index = (int)i;
      } else {
         for (uint32_t i = 0; i < s.heap_count; i++) {
            const struct heap_desc *h = &s.heaps[i];
            if (h->log2_page_size >= 12 && h->log2_page_size <= 21 &&
                h->length > h->reserved + (UINT64_C(1) << h->log2_page_size)) {
               s.heap_index = (int)i;
               break;
            }
         }
      }
      if (!o.dry_run) {
         if (s.heap_index < 0) {
            fprintf(stderr, "    no usable heap\n");
            goto teardown;
         }
         printf("    using heap %d (\"%s\")\n", s.heap_index,
                s.heaps[s.heap_index].name);
      }
   }
   if (s.heap_index < 0)
      s.heap_index = 0;
   s.page_size = o.dry_run
                    ? 4096U
                    : (uint32_t)(UINT64_C(1)
                                 << s.heaps[s.heap_index].log2_page_size);

   /* ------------------------------------------------------------- step 5 */
   if (step_gate(&o, 5, "MM/DEVMEMINTCTXCREATE")) {
      struct ddk113_in_devmemintctxcreate in = { .bbKernelMemoryCtx = 0 };
      struct ddk113_out_devmemintctxcreate out = { .eError = 0xdeadbeefU };

      if (call_ok(&s, &o, "MM/DEVMEMINTCTXCREATE", DDK113_BRIDGE_GROUP_MM,
                  DDK113_BRIDGE_MM_DEVMEMINTCTXCREATE, &in, sizeof(in), &out,
                  sizeof(out), E_OFF)) {
         s.devmem_ctx = out.hDevMemServerContext;
         s.devmem_priv = out.hPrivData;
         printf("    context          %#" PRIx64 "  priv %#" PRIx64 "\n",
                s.devmem_ctx, s.devmem_priv);
      } else if (!o.dry_run) {
         goto teardown;
      }
   }

   /* ------------------------------------------------------------- step 6 */
   if (step_gate(&o, 6, "MM/DEVMEMINTHEAPCREATE")) {
      const struct heap_desc *h = &s.heaps[s.heap_index];
      struct ddk113_in_devmemintheapcreate in = {
         .hDevmemCtx = s.devmem_ctx,
         .sHeapBaseAddr = h->base,
         .uiHeapLength = h->length,
         .ui32Log2DataPageSize = h->log2_page_size,
      };
      struct ddk113_out_devmemintheapcreate out = { .eError = 0xdeadbeefU };

      if (call_ok(&s, &o, "MM/DEVMEMINTHEAPCREATE", DDK113_BRIDGE_GROUP_MM,
                  DDK113_BRIDGE_MM_DEVMEMINTHEAPCREATE, &in, sizeof(in), &out,
                  sizeof(out), E_OFF)) {
         s.srv_heap = out.hDevmemHeapPtr;
         printf("    server heap      %#" PRIx64 "\n", s.srv_heap);
      } else if (!o.dry_run) {
         goto teardown;
      }
   }

   /* ------------------------------------------------------------- step 7
    *
    * The sync prim block is the whole point: it is the only thing in this
    * program that the firmware writes and this process reads.
    */
   if (step_gate(&o, 7, "SYNC/ALLOCSYNCPRIMITIVEBLOCK, then mmap it")) {
      struct ddk113_in_allocsyncprimitiveblock in = {
         .ui32EmptyStructPlaceholder = 0,
      };
      struct ddk113_out_allocsyncprimitiveblock out = { .eError = 0xdeadbeefU };

      if (call_ok(&s, &o, "SYNC/ALLOCSYNCPRIMITIVEBLOCK",
                  DDK113_BRIDGE_GROUP_SYNC,
                  DDK113_BRIDGE_SYNC_ALLOCSYNCPRIMITIVEBLOCK, &in, sizeof(in),
                  &out, sizeof(out), E_OFF)) {
         s.sync_handle = out.hSyncHandle;
         s.sync_pmr = out.hhSyncPMR;
         s.sync_fw_addr = out.ui32SyncPrimVAddr;
         s.sync_block_size = out.ui32SyncPrimBlockSize;
         printf("    handle           %#" PRIx64 "  PMR %#" PRIx64 "\n",
                s.sync_handle, s.sync_pmr);
         printf("    firmware addr    %#" PRIx32 "  block size %" PRIu32 "\n",
                s.sync_fw_addr, s.sync_block_size);

         /*
          * hhSyncPMR is a PMR_LOCAL_EXPORT_HANDLE and PVRSRV_MMap() only looks
          * up PHYSMEM_PMR (HANDLE_TYPE_MISMATCH otherwise).  Turn it into a
          * process import handle, then import that as a mappable PMR.
          */
         struct ddk113_in_pmrmakelocalimporthandle min = {
            .hBuffer = s.sync_pmr,
         };
         struct ddk113_out_pmrmakelocalimporthandle mout = {
            .eError = 0xdeadbeefU,
         };
         if (!call_ok(&s, &o, "MM/PMRMAKELOCALIMPORTHANDLE",
                      DDK113_BRIDGE_GROUP_MM,
                      DDK113_BRIDGE_MM_PMRMAKELOCALIMPORTHANDLE, &min,
                      sizeof(min), &mout, sizeof(mout),
                      offsetof(__typeof__(mout), eError)))
            goto teardown;
         s.sync_ext = mout.hExtMem;

         struct ddk113_in_pmrlocalimportpmr iin = { .hExtHandle = s.sync_ext };
         struct ddk113_out_pmrlocalimportpmr iout = { .eError = 0xdeadbeefU };
         if (!call_ok(&s, &o, "MM/PMRLOCALIMPORTPMR", DDK113_BRIDGE_GROUP_MM,
                      DDK113_BRIDGE_MM_PMRLOCALIMPORTPMR, &iin, sizeof(iin),
                      &iout, sizeof(iout),
                      offsetof(__typeof__(iout), eError)))
            goto teardown;
         s.sync_map_pmr = iout.hPMR;
         printf("    mappable PMR     %#" PRIx64 "  size %" PRIu64 "\n",
                s.sync_map_pmr, (uint64_t)iout.uiSize);

         const long page = sysconf(_SC_PAGESIZE);
         const off_t off = (off_t)((uint64_t)s.sync_map_pmr * (uint64_t)page);
         s.sync_map_size = s.sync_block_size ? s.sync_block_size
                                             : (size_t)page;
         if (s.sync_map_size < (size_t)page)
            s.sync_map_size = (size_t)page;

         void *m = mmap(NULL, s.sync_map_size, PROT_READ | PROT_WRITE,
                        MAP_SHARED, s.fd, off);
         if (m == MAP_FAILED) {
            fprintf(stderr, "    mmap of the sync prim block failed: %s\n",
                    strerror(errno));
            fprintf(stderr, "    without it there is no way to observe "
                            "completion; stopping\n");
            goto teardown;
         }
         s.sync_map = m;
         printf("    CPU mapping      %p\n", m);
         printf("    value as alloc   0x%08" PRIx32
                " (RGXAllocUFOBlock asks for ZERO_ON_ALLOC)\n", s.sync_map[0]);
         if (s.sync_map[0] != 0) {
            fprintf(stderr, "    the sync prim is not zero to begin with; "
                            "completion could not be told apart from noise. "
                            "Stopping.\n");
            goto teardown;
         }
      } else if (!o.dry_run) {
         goto teardown;
      }
   }

   /* ------------------------------------------------------------- step 8 */
   if (kick == KICK_CDM || o.dry_run) {
      if (step_gate(&o, 8, "control stream: PMR, reserve, map, mmap, fill with "
                           "CDMCTRL_STREAM_TERMINATE")) {
         static const char annotation[] = "pvrkick CDM control stream";
         uint32_t mapping_table = 0;
         uint32_t flags = DDK113_MEMALLOCFLAGS_PROBE_BUFFER;

         if (cached_stream) {
            /*
             * NOT CPU_CACHED (7<<11): that is an output of
             * DevmemCPUCacheMode(), not an input, and the allocation fails with
             * "Unknown CPU cache mode 0x00003800" [VERIFICADO on a SM-T220].
             * CPU_CACHE_INCOHERENT (3<<11) is the input the kernel turns into
             * CPU_CACHED.  CPU_CACHE_COHERENT would degrade to WRITE_COMBINE
             * here, since nothing snoops, and prove nothing.
             */
            flags &= ~DDK113_MEMALLOCFLAG_CPU_CACHE_MODE_MASK;
            flags |= DDK113_MEMALLOCFLAG_CPU_CACHE_INCOHERENT;
            printf("    --cached-stream: CPU_CACHE_INCOHERENT (the kernel maps "
                   "it to CPU_CACHED), so the step 9 flush is what makes the "
                   "stream visible to the GPU\n");
         }

         struct ddk113_in_physmemnewrambackedlockedpmr pin = {
            .uiSize = s.page_size,
            .uiChunkSize = s.page_size,
            .ui32NumPhysChunks = 1,
            .ui32NumVirtChunks = 1,
            .pui32MappingTable = (uint64_t)(uintptr_t)&mapping_table,
            .ui32Log2PageSize = s.heaps[s.heap_index].log2_page_size,
            .uiFlags = flags,
            .ui32AnnotationLength = (uint32_t)sizeof(annotation),
            .puiAnnotation = (uint64_t)(uintptr_t)annotation,
            .ui32PID = (uint32_t)getpid(),
            .ui32PDumpFlags = 0,
         };
         struct ddk113_out_physmemnewrambackedlockedpmr pout = {
            .eError = 0xdeadbeefU,
         };
         if (call_ok(&s, &o, "MM/PHYSMEMNEWRAMBACKEDLOCKEDPMR",
                     DDK113_BRIDGE_GROUP_MM,
                     DDK113_BRIDGE_MM_PHYSMEMNEWRAMBACKEDLOCKEDPMR, &pin,
                     sizeof(pin), &pout, sizeof(pout),
                     offsetof(__typeof__(pout), eError))) {
            s.stream_pmr = pout.hPMRPtr;
            printf("    PMR              %#" PRIx64 "\n", s.stream_pmr);
         } else if (!o.dry_run) {
            goto teardown;
         }

         const struct heap_desc *h = &s.heaps[s.heap_index];
         uint64_t mask = (uint64_t)s.page_size - 1;
         s.stream_dev_addr = (h->base + h->reserved + mask) & ~mask;

         struct ddk113_in_devmemintreserverange rin = {
            .hDevmemServerHeap = s.srv_heap,
            .sAddress = s.stream_dev_addr,
            .uiLength = s.page_size,
         };
         struct ddk113_out_devmemintreserverange rout = { .eError = 0xdeadbeefU };
         printf("    device VA        %#012" PRIx64 " length %u\n",
                s.stream_dev_addr, s.page_size);
         if (call_ok(&s, &o, "MM/DEVMEMINTRESERVERANGE",
                     DDK113_BRIDGE_GROUP_MM,
                     DDK113_BRIDGE_MM_DEVMEMINTRESERVERANGE, &rin, sizeof(rin),
                     &rout, sizeof(rout), offsetof(__typeof__(rout), eError))) {
            s.stream_reservation = rout.hReservation;
         } else if (!o.dry_run) {
            goto teardown;
         }

         struct ddk113_in_devmemintmappmr min = {
            .hDevmemServerHeap = s.srv_heap,
            .hReservation = s.stream_reservation,
            .hPMR = s.stream_pmr,
            .uiMapFlags = flags,
         };
         struct ddk113_out_devmemintmappmr mout = { .eError = 0xdeadbeefU };
         if (call_ok(&s, &o, "MM/DEVMEMINTMAPPMR", DDK113_BRIDGE_GROUP_MM,
                     DDK113_BRIDGE_MM_DEVMEMINTMAPPMR, &min, sizeof(min),
                     &mout, sizeof(mout), offsetof(__typeof__(mout), eError))) {
            s.stream_mapping = mout.hMapping;
            printf("    GPU mapping      %#" PRIx64 "\n", s.stream_mapping);
         } else if (!o.dry_run) {
            goto teardown;
         }

         if (!o.dry_run) {
            const long page = sysconf(_SC_PAGESIZE);
            const off_t off = (off_t)((uint64_t)s.stream_pmr * (uint64_t)page);
            s.stream_map_size = s.page_size;
            void *m = mmap(NULL, s.stream_map_size, PROT_READ | PROT_WRITE,
                           MAP_SHARED, s.fd, off);
            if (m == MAP_FAILED) {
               fprintf(stderr, "    mmap of the stream PMR failed: %s\n",
                       strerror(errno));
               goto teardown;
            }
            s.stream_map = m;

            /*
             * Fill the whole page with terminate tokens except the last
             * GUARD_SIZE bytes, which cdm.xml says must not contain a LINK or
             * TERMINATE block.  One token at offset 0 is all the hardware
             * should ever read; the rest is belt and braces, so that a CDM
             * which starts anywhere in this page still terminates instead of
             * interpreting zeroes as a COMPUTE_KERNEL block.
             */
            uint32_t *w = m;
            const size_t words =
               (s.page_size - DDK113_CDMCTRL_GUARD_SIZE) / sizeof(uint32_t);
            for (size_t i = 0; i < words; i++)
               w[i] = DDK113_CDMCTRL_STREAM_TERMINATE;
            memset((char *)m + words * sizeof(uint32_t), 0,
                   s.page_size - words * sizeof(uint32_t));

            printf("    CPU mapping      %p\n", m);
            printf("    filled           %zu terminate tokens "
                   "(0x%08" PRIx32 "), last %u bytes left zero\n",
                   words, DDK113_CDMCTRL_STREAM_TERMINATE,
                   DDK113_CDMCTRL_GUARD_SIZE);
            printf("    read back [0]    0x%08" PRIx32 "\n", w[0]);
         }
      }
   }

   /* ------------------------------------------------------------- step 9
    *
    * There is no cache coherency in either direction on this platform: the
    * CONNECT capability flags came back as 0x200, with none of bits 0..2 set
    * (FASE 3).  So anything the CPU writes for the GPU to read needs an
    * explicit clean.  CACHEOPQUEUE also hands back the sequence number that
    * the kick carries as ui32ClientCacheOpSeqNum, which is how the server
    * knows the kick must not run before the clean has been applied.
    */
   if (kick == KICK_CDM || o.dry_run) {
      if (step_gate(&o, 9, "CACHE/CACHEOPQUEUE: clean the control stream out to "
                           "memory")) {
         uint64_t pmr = s.stream_pmr;
         uint64_t addr = (uint64_t)(uintptr_t)s.stream_map;
         uint64_t offs = 0;
         uint64_t size = s.page_size;
         uint32_t op = PVR_CACHE_OP_CLEAN;

         struct ddk113_in_cacheopqueue in = {
            .ui32NumCacheOps = 1,
            .phPMR = (uint64_t)(uintptr_t)&pmr,
            .pui64Address = (uint64_t)(uintptr_t)&addr,
            .puiOffset = (uint64_t)(uintptr_t)&offs,
            .puiSize = (uint64_t)(uintptr_t)&size,
            .piuCacheOp = (uint64_t)(uintptr_t)&op,
            .ui32OpTimeline = (uint32_t)PVR_NO_TIMELINE,
            .ui32CurrentFenceSeqNum = s.cache_op_seq_num,
         };
         struct ddk113_out_cacheopqueue out = { .eError = 0xdeadbeefU };

         printf("    op               PVRSRV_CACHE_OP_CLEAN on PMR %#" PRIx64
                ", offset 0, %u bytes\n", pmr, s.page_size);
         if (call_ok(&s, &o, "CACHE/CACHEOPQUEUE", DDK113_BRIDGE_GROUP_CACHE,
                     DDK113_BRIDGE_CACHE_CACHEOPQUEUE, &in, sizeof(in), &out,
                     sizeof(out), E_OFF)) {
            s.cache_op_seq_num = out.ui32NextFenceSeqNum;
            printf("    next seq num     %" PRIu32
                   " (goes into the kick as ui32ClientCacheOpSeqNum)\n",
                   s.cache_op_seq_num);
         } else if (!o.dry_run) {
            fprintf(stderr, "    the cache op was refused; a CDM kick would be "
                            "reading stale memory.  Stopping.\n");
            goto teardown;
         }
      }
   }

   /* ------------------------------------------------------------ step 10 */
   if (step_gate(&o, 10, kick == KICK_CDM
                            ? "RGXCMP/RGXCREATECOMPUTECONTEXT"
                            : "RGXKICKSYNC/RGXCREATEKICKSYNCCONTEXT")) {
      if (kick == KICK_CDM) {
         struct ddk113_fwif_static_computecontext_state state = { 0 };
         struct ddk113_in_rgxcreatecomputecontext in = {
            .ui32Priority = PVR_CONTEXT_PRIORITY_NORMAL,
            .ui32FrameworkCmdize = sizeof(pvrkick_rf_cmd_disabled),
            .psFrameworkCmd = (uint64_t)(uintptr_t)&pvrkick_rf_cmd_disabled,
            .hPrivData = s.devmem_priv,
            .ui32StaticComputeContextStateSize = sizeof(state),
            .psStaticComputeContextState = (uint64_t)(uintptr_t)&state,
            .ui32PackedCCBSizeU88 = PVRKICK_PACKED_CCB_SIZE,
            .ui32ContextFlags = 0,
            .ui64RobustnessAddress = 0,
            .ui32MaxDeadlineMS = 0,
         };
         struct ddk113_out_rgxcreatecomputecontext out = { .eError = 0xdeadbeefU };

         printf("    static state     %u bytes, all zero "
                "(cdm_context_state_base_addr stays 0: ASSUMED)\n",
                in.ui32StaticComputeContextStateSize);
         printf("    packed CCB       %#x (alloc 2^%u, max 2^%u)\n",
                PVRKICK_PACKED_CCB_SIZE, PVRKICK_CCB_SIZE_LOG2,
                PVRKICK_CCB_MAX_SIZE_LOG2);
         if (call_ok(&s, &o, "RGXCMP/RGXCREATECOMPUTECONTEXT",
                     DDK113_BRIDGE_GROUP_RGXCMP,
                     DDK113_BRIDGE_RGXCMP_RGXCREATECOMPUTECONTEXT, &in,
                     sizeof(in), &out, sizeof(out), E_OFF)) {
            s.compute_ctx = out.hComputeContext;
            printf("    compute context  %#" PRIx64 "\n", s.compute_ctx);
         } else if (!o.dry_run) {
            goto teardown;
         }
      } else {
         /* PVRSRVRGXCreateKickSyncContextKM falls back to
          * RGX_KICKSYNC_CCB_SIZE_LOG2 when the packed size is zero, which is
          * the size the DDK itself picked for this DM. */
         struct ddk113_in_rgxcreatekicksynccontext in = {
            .hPrivData = s.devmem_priv,
            .ui32PackedCCBSizeU88 = 0,
            .ui32ContextFlags = 0,
         };
         struct ddk113_out_rgxcreatekicksynccontext out = { .eError = 0xdeadbeefU };

         printf("    packed CCB       0 (let the server use its own "
                "RGX_KICKSYNC_CCB_SIZE_LOG2)\n");
         if (call_ok(&s, &o, "RGXKICKSYNC/RGXCREATEKICKSYNCCONTEXT",
                     DDK113_BRIDGE_GROUP_RGXKICKSYNC,
                     DDK113_BRIDGE_RGXKICKSYNC_RGXCREATEKICKSYNCCONTEXT, &in,
                     sizeof(in), &out, sizeof(out), E_OFF)) {
            s.kicksync_ctx = out.hKickSyncContext;
            printf("    kicksync context %#" PRIx64 "\n", s.kicksync_ctx);
         } else if (!o.dry_run) {
            goto teardown;
         }
      }
   }

   /* --------------------------------------------------------- steps 11-12 */
   if (kick == KICK_NONE) {
      printf("\nsteps 11-12 (kick, wait) not run: --kick was not given.\n"
             "  Everything a kick needs has been built and checked.  Re-run "
             "with\n"
             "  --kick=sync for the firmware-only command, or --kick=cdm for "
             "the\n  compute data master.\n");
      rc = 0;
      goto teardown;
   }

   for (unsigned r = 0; r < repeat; r++) {
      const uint32_t want = PVRKICK_UPDATE_VALUE + r;
      char what[96];

      snprintf(what, sizeof(what), "THE KICK (%u of %u): %s", r + 1, repeat,
               kick == KICK_CDM ? "RGXCMP/RGXKICKCDM2"
                                : "RGXKICKSYNC/RGXKICKSYNC2");
      if (!step_gate(&o, 11, what))
         break;

      if (!o.dry_run && s.sync_map) {
         /* Each repeat needs a fresh zero to watch. */
         if (r > 0) {
            struct ddk113_in_syncprimset in = {
               .hSyncHandle = s.sync_handle,
               .ui32Index = 0,
               .ui32Value = 0,
            };
            struct ddk113_out_syncprimset out = { .eError = 0xdeadbeefU };
            (void)call_ok(&s, &o, "SYNC/SYNCPRIMSET", DDK113_BRIDGE_GROUP_SYNC,
                          DDK113_BRIDGE_SYNC_SYNCPRIMSET, &in, sizeof(in),
                          &out, sizeof(out), offsetof(__typeof__(out), eError));
         }
         printf("    sync prim before 0x%08" PRIx32 "\n", s.sync_map[0]);
      }

      /*
       * Sample the HWR counter BEFORE the kick.  Without this the UFO update
       * alone would be taken as success, which on a SM-T220 it is not: a CDM
       * control-stream fault still lands the update.
       */
      uint32_t hwr_before = 0;
      bool hwr_usable = false;
      if (!o.dry_run) {
         const char *why = "";
         hwr_usable = read_hwr_count(&hwr_before, &why);
         if (hwr_usable) {
            printf("    HWR count before %" PRIu32 "\n", hwr_before);
         } else {
            printf("    HWR count       unreadable (%s): %s\n", why,
                   ignore_hwr ? "continuing, --ignore-hwr was given"
                              : "completion cannot be proven");
            if (!ignore_hwr) {
               fprintf(stderr,
                       "    refusing to kick without the only reliable "
                       "completion test; mount /proc or pass --ignore-hwr\n");
               goto teardown;
            }
         }
      }

      bool sent = kick == KICK_CDM
                     ? kick_cdm(&s, &o, want, cdm_slot, all_slots)
                     : kick_sync(&s, &o, want);
      if (o.dry_run) {
         rc = 0;
         break;
      }
      if (!sent) {
         fprintf(stderr, "    the kick was refused; nothing was queued\n");
         goto teardown;
      }

      if (!step_gate(&o, 12, "wait for the firmware to update the sync prim"))
         break;
      bool updated = wait_for_update(&s, want, timeout_ms);

      /* ------------------------------------------------------ step 12b */
      if (!step_gate(&o, 12, "re-read the HWR count: did the GPU fault?"))
         break;
      bool faulted = false;
      if (hwr_usable) {
         bool rose = false;
         if (!hwr_settled(hwr_before, hwr_settle_ms, &rose)) {
            printf("    the HWR count became unreadable; treating the result "
                   "as unproven\n");
            faulted = !ignore_hwr;
         } else if (rose) {
            faulted = true;
            printf("\n    THE GPU FAULTED.  The sync prim %s, but that is the\n"
                   "    firmware's recovery path performing the UFO update, not\n"
                   "    the command running.  Read dmesg for the faulting unit\n"
                   "    and address.\n",
                   updated ? "still reached the expected value" : "did not land");
         }
      }

      if (!updated) {
         goto teardown;
      }
      if (faulted && !ignore_hwr) {
         rc = 1;
         goto teardown;
      }
      if (faulted) {
         printf("    --ignore-hwr: reporting success despite the fault, as "
                "asked\n");
      } else {
         printf("    THE FIRMWARE EXECUTED THE COMMAND: sync prim updated and "
                "the HWR count did not move.\n");
      }
      rc = 0;
   }

teardown:
   printf("\nstep 13 teardown, in reverse order\n");

   if (s.compute_ctx) {
      struct ddk113_in_rgxdestroycomputecontext in = {
         .hComputeContext = s.compute_ctx,
      };
      struct ddk113_out_rgxdestroycomputecontext out = { .eError = 0xdeadbeefU };
      call_destroy(&s, &o, "RGXCMP/RGXDESTROYCOMPUTECONTEXT",
                   DDK113_BRIDGE_GROUP_RGXCMP,
                   DDK113_BRIDGE_RGXCMP_RGXDESTROYCOMPUTECONTEXT, &in,
                   sizeof(in), &out, sizeof(out), E_OFF);
      s.compute_ctx = 0;
   }

   if (s.kicksync_ctx) {
      struct ddk113_in_rgxdestroykicksynccontext in = {
         .hKickSyncContext = s.kicksync_ctx,
      };
      struct ddk113_out_rgxdestroykicksynccontext out = { .eError = 0xdeadbeefU };
      call_destroy(&s, &o, "RGXKICKSYNC/RGXDESTROYKICKSYNCCONTEXT",
                   DDK113_BRIDGE_GROUP_RGXKICKSYNC,
                   DDK113_BRIDGE_RGXKICKSYNC_RGXDESTROYKICKSYNCCONTEXT, &in,
                   sizeof(in), &out, sizeof(out), E_OFF);
      s.kicksync_ctx = 0;
   }

   if (s.stream_map) {
      if (munmap(s.stream_map, s.stream_map_size) < 0)
         printf("  munmap(stream): %s\n", strerror(errno));
      s.stream_map = NULL;
   }

   if (s.stream_mapping) {
      struct ddk113_in_devmemintunmappmr in = { .hMapping = s.stream_mapping };
      struct ddk113_out_devmemintunmappmr out = { .eError = 0xdeadbeefU };
      call_destroy(&s, &o, "MM/DEVMEMINTUNMAPPMR", DDK113_BRIDGE_GROUP_MM,
                   DDK113_BRIDGE_MM_DEVMEMINTUNMAPPMR, &in, sizeof(in), &out,
                   sizeof(out), E_OFF);
      s.stream_mapping = 0;
   }

   if (s.stream_reservation) {
      struct ddk113_in_devmemintunreserverange in = {
         .hReservation = s.stream_reservation,
      };
      struct ddk113_out_devmemintunreserverange out = { .eError = 0xdeadbeefU };
      call_destroy(&s, &o, "MM/DEVMEMINTUNRESERVERANGE",
                   DDK113_BRIDGE_GROUP_MM,
                   DDK113_BRIDGE_MM_DEVMEMINTUNRESERVERANGE, &in, sizeof(in),
                   &out, sizeof(out), E_OFF);
      s.stream_reservation = 0;
   }

   if (s.stream_pmr) {
      struct ddk113_in_pmrunrefunlockpmr in = { .hPMR = s.stream_pmr };
      struct ddk113_out_pmrunrefunlockpmr out = { .eError = 0xdeadbeefU };
      call_destroy(&s, &o, "MM/PMRUNREFUNLOCKPMR", DDK113_BRIDGE_GROUP_MM,
                   DDK113_BRIDGE_MM_PMRUNREFUNLOCKPMR, &in, sizeof(in), &out,
                   sizeof(out), E_OFF);
      s.stream_pmr = 0;
   }

   if (s.sync_map) {
      printf("  sync prim final  0x%08" PRIx32 "\n", s.sync_map[0]);
      if (munmap((void *)s.sync_map, s.sync_map_size) < 0)
         printf("  munmap(sync): %s\n", strerror(errno));
      s.sync_map = NULL;
   }

   if (s.sync_map_pmr) {
      struct ddk113_in_pmrunrefpmr in = { .hPMR = s.sync_map_pmr };
      struct ddk113_out_pmrunrefpmr out = { .eError = 0xdeadbeefU };
      call_destroy(&s, &o, "MM/PMRUNREFPMR", DDK113_BRIDGE_GROUP_MM,
                   DDK113_BRIDGE_MM_PMRUNREFPMR, &in, sizeof(in), &out,
                   sizeof(out), E_OFF);
      s.sync_map_pmr = 0;
   }

   if (s.sync_ext) {
      struct ddk113_in_pmrunmakelocalimporthandle in = {
         .hExtMem = s.sync_ext,
      };
      struct ddk113_out_pmrunmakelocalimporthandle out = {
         .eError = 0xdeadbeefU,
      };
      call_destroy(&s, &o, "MM/PMRUNMAKELOCALIMPORTHANDLE",
                   DDK113_BRIDGE_GROUP_MM,
                   DDK113_BRIDGE_MM_PMRUNMAKELOCALIMPORTHANDLE, &in,
                   sizeof(in), &out, sizeof(out), E_OFF);
      s.sync_ext = 0;
   }

   if (s.sync_handle) {
      struct ddk113_in_freesyncprimitiveblock in = {
         .hSyncHandle = s.sync_handle,
      };
      struct ddk113_out_freesyncprimitiveblock out = { .eError = 0xdeadbeefU };
      call_destroy(&s, &o, "SYNC/FREESYNCPRIMITIVEBLOCK",
                   DDK113_BRIDGE_GROUP_SYNC,
                   DDK113_BRIDGE_SYNC_FREESYNCPRIMITIVEBLOCK, &in, sizeof(in),
                   &out, sizeof(out), E_OFF);
      s.sync_handle = 0;
   }

   if (s.srv_heap) {
      struct ddk113_in_devmemintheapdestroy in = { .hDevmemHeap = s.srv_heap };
      struct ddk113_out_devmemintheapdestroy out = { .eError = 0xdeadbeefU };
      call_destroy(&s, &o, "MM/DEVMEMINTHEAPDESTROY", DDK113_BRIDGE_GROUP_MM,
                   DDK113_BRIDGE_MM_DEVMEMINTHEAPDESTROY, &in, sizeof(in),
                   &out, sizeof(out), E_OFF);
      s.srv_heap = 0;
   }

   if (s.devmem_ctx) {
      struct ddk113_in_devmemintctxdestroy in = {
         .hDevmemServerContext = s.devmem_ctx,
      };
      struct ddk113_out_devmemintctxdestroy out = { .eError = 0xdeadbeefU };
      call_destroy(&s, &o, "MM/DEVMEMINTCTXDESTROY", DDK113_BRIDGE_GROUP_MM,
                   DDK113_BRIDGE_MM_DEVMEMINTCTXDESTROY, &in, sizeof(in), &out,
                   sizeof(out), E_OFF);
      s.devmem_ctx = 0;
   }

   if (s.connected)
      pvr_disconnect(s.fd, &o);

   if (s.fd >= 0)
      close(s.fd);

   printf("\npvrkick: %s\n", rc == 0 ? "done" : "stopped on error");
   return rc;
}
