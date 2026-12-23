/*
 * pvrmem -- walk the DDK 1.13 memory-management bridge one step at a time.
 *
 * This is the *second* probe and it is meaningfully riskier than pvrprobe: it
 * creates server-side objects (a device-memory context, a client heap, a PMR,
 * a reservation, a GPU mapping and a CPU mapping) and then releases them in
 * reverse.  Run pvrprobe first; only run this once CONNECT reports
 * eError = PVRSRV_OK and the expected BVNC.
 *
 * Step list (--stop-after=N runs 1..N; --step waits for Enter between steps):
 *    1  open the render node, DRM_IOCTL_VERSION, check "pvr" and 1.13.5776728
 *    2  SRVCORE/CONNECT                                      (group 1,  func 0)
 *    3  MM/HEAPCFGHEAPCONFIGCOUNT                            (group 6,  func 29)
 *    4  MM/HEAPCFGHEAPCONFIGNAME for the chosen config       (group 6,  func 31)
 *    5  MM/HEAPCFGHEAPCOUNT                                  (group 6,  func 30)
 *    6  MM/HEAPCFGHEAPDETAILS for every heap                 (group 6,  func 32)
 *    7  MM/DEVMEMINTCTXCREATE                                (group 6,  func 15)
 *    8  MM/DEVMEMINTHEAPCREATE on the selected heap          (group 6,  func 17)
 *    9  MM/PHYSMEMNEWRAMBACKEDLOCKEDPMR, one page            (group 6,  func 10)
 *   10  MM/DEVMEMINTRESERVERANGE, one page at the heap base  (group 6,  func 21)
 *   11  MM/DEVMEMINTMAPPMR                                   (group 6,  func 19)
 *   12  mmap() the PMR into this process
 *   13  teardown: munmap, UNMAPPMR(20), UNRESERVERANGE(22), PMRUNREFUNLOCKPMR(8),
 *       HEAPDESTROY(18), CTXDESTROY(16), DISCONNECT(1), close
 *
 * Notes read from the kernel this device runs:
 *   - The CPU mapping goes through PVRSRV_MMap (services/server/env/linux/
 *     pvr_bridge_k.c), which takes the PMR *handle* out of vm_pgoff.  So the
 *     mmap offset is (uintptr_t)hPMR << PAGE_SHIFT and the kernel looks the
 *     handle up in this connection's handle base; a wrong value gets ENOENT,
 *     not a stray mapping.
 *   - PVRSRV_MMap derives its protection from VM_READ/VM_WRITE, so the PMR
 *     must carry CPU_READABLE/CPU_WRITEABLE for PROT_READ|PROT_WRITE to stick.
 *   - Teardown order matters: a mapping pins the reservation, the reservation
 *     pins the heap, the heap pins the context.  Destroying out of order
 *     returns PVRSRV_ERROR_RETRY, and 1.13 still answers RETRY in eError
 *     rather than as an ioctl error, so each destroy here retries briefly.
 *
 * Residual risk if a step fails halfway: server objects stay alive until the
 * fd is closed; closing it runs PVRSRVDeviceRelease, which tears the whole
 * connection down.  So "kill the process" is a valid recovery.
 *
 * SPDX-License-Identifier: MIT
 */

#include "pvr_probe_common.h"
#include "pvr_srv_memflags_ddk113.h"

#include <sys/mman.h>

#define PVR_HEAPNAME_MAX 64
#define PVR_MAX_HEAPS 64
#define PVR_DESTROY_RETRIES 500U /* ~0.5 s at 1 ms */

/* eError sits in a packed payload; pass its offset, never its address. */
#define E_OFF offsetof(__typeof__(out), eError)

static void usage(const char *argv0)
{
   fprintf(stderr,
           "usage: %s [options]\n"
           "  --node=/dev/dri/XXX  render node (default: first \"pvr\" one)\n"
           "  --dry-run            print the whole plan, issue no ioctl\n"
           "  --step               wait for Enter before each step\n"
           "  --stop-after=N       run steps 1..N only (default: all)\n"
           "  --config=N           heap config index (default 0)\n"
           "  --heap=N             heap index to exercise (default: first "
           "usable one)\n"
           "  --heap-name=NAME     heap to exercise, by name\n"
           "  --force              ignore a DRM version that is not 1.13.5776728\n"
           "  -v, --verbose\n",
           argv0);
}

struct heap_desc {
   char name[PVR_HEAPNAME_MAX];
   uint64_t base;
   uint64_t length;
   uint64_t reserved;
   uint32_t log2_page_size;
   uint32_t log2_import_align;
};

struct mem_state {
   int fd;
   uint32_t config_index;
   uint32_t heap_count;
   int heap_index;
   struct heap_desc heaps[PVR_MAX_HEAPS];
   uint64_t ctx;        /* hDevMemServerContext */
   uint64_t ctx_priv;   /* hPrivData */
   uint64_t srv_heap;   /* hDevmemHeapPtr */
   uint64_t pmr;        /* hPMRPtr */
   uint64_t reservation;
   uint64_t mapping;
   void *cpu_map;
   size_t cpu_map_size;
   uint64_t dev_addr;
   uint32_t page_size;
};

static bool step_gate(const struct pvr_probe_opts *o, unsigned n, const char *title)
{
   if (o->stop_after && n > o->stop_after) {
      printf("step %u %s: skipped (--stop-after=%u)\n", n, title, o->stop_after);
      return false;
   }
   printf("step %u: %s\n", n, title);
   if (o->step && !o->dry_run) {
      printf("  press Enter to run this step, or Ctrl-C to stop here: ");
      fflush(stdout);
      int c;
      while ((c = getchar()) != '\n' && c != EOF)
         ;
      if (c == EOF)
         return false;
   }
   return true;
}

/* Returns true when the call went through and eError says OK. */
static bool call_ok(struct mem_state *s,
                    const struct pvr_probe_opts *o,
                    const char *what,
                    uint32_t group,
                    uint32_t func,
                    void *in,
                    uint32_t in_size,
                    void *out,
                    uint32_t out_size,
                    size_t e_offset)
{
   uint32_t e;

   if (pvr_bridge_call(s->fd, o, what, group, func, in, in_size, out, out_size) < 0)
      return false;
   if (o->dry_run)
      return false; /* nothing came back; callers must not use the payload */

   /* eError lives in a packed struct, so copy it out rather than point at it. */
   memcpy(&e, (const char *)out + e_offset, sizeof(e));
   printf("    eError %" PRIu32 " (%s)\n", e, pvr_srv_error_name(e));
   return e == DDK113_PVRSRV_OK;
}

/* Destroy-style call: 1.13 reports PVRSRV_ERROR_RETRY inside eError while the
 * firmware still holds the object.  Give it a bounded number of tries. */
static bool call_destroy(struct mem_state *s,
                         const struct pvr_probe_opts *o,
                         const char *what,
                         uint32_t group,
                         uint32_t func,
                         void *in,
                         uint32_t in_size,
                         void *out,
                         uint32_t out_size,
                         size_t e_offset)
{
   for (uint32_t tries = 0; tries < PVR_DESTROY_RETRIES; tries++) {
      static const uint32_t sentinel = 0xdeadbeefU;
      uint32_t e;

      memcpy((char *)out + e_offset, &sentinel, sizeof(sentinel));
      if (pvr_bridge_call(s->fd, o, what, group, func, in, in_size, out, out_size) < 0)
         return false;
      if (o->dry_run)
         return true;
      memcpy(&e, (const char *)out + e_offset, sizeof(e));
      if (e != DDK113_PVRSRV_ERROR_RETRY) {
         printf("    eError %" PRIu32 " (%s)\n", e, pvr_srv_error_name(e));
         return e == DDK113_PVRSRV_OK;
      }
      usleep(1000);
   }
   printf("    still PVRSRV_ERROR_RETRY after %u tries\n", PVR_DESTROY_RETRIES);
   return false;
}

static int find_pvr_node(const struct pvr_probe_opts *o,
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

int main(int argc, char **argv)
{
   struct pvr_probe_opts o = { 0 };
   struct mem_state s = { .fd = -1, .heap_index = -1 };
   const char *want_heap_name = NULL;
   int want_heap = -1;
   int rc = 1;

   for (int i = 1; i < argc; i++) {
      const char *a = argv[i];
      if (!strcmp(a, "--dry-run") || !strcmp(a, "--dry"))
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
      else if (!strncmp(a, "--config=", 9))
         s.config_index = (uint32_t)strtoul(a + 9, NULL, 10);
      else if (!strncmp(a, "--heap=", 7))
         want_heap = (int)strtol(a + 7, NULL, 10);
      else if (!strncmp(a, "--heap-name=", 12))
         want_heap_name = a + 12;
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
      fprintf(stderr, "pvrmem: 64-bit client only; rebuild for aarch64\n");
      return 2;
   }

   printf("pvrmem: Services DDK %u.%u build %u, MM group %u\n\n",
          DDK113_VERSION_MAJ, DDK113_VERSION_MIN, DDK113_VERSION_BUILD,
          DDK113_BRIDGE_GROUP_MM);

   /* ---------------------------------------------------------- step 1 */
   char path[PVR_NODE_PATH_MAX] = "/dev/dri/renderD128";
   if (step_gate(&o, 1, "open the render node and read the DRM version")) {
      if (!o.dry_run) {
         if (find_pvr_node(&o, path) < 0) {
            fprintf(stderr, "  no \"pvr\" render node found\n");
            return 1;
         }
         s.fd = open(path, O_RDWR | O_CLOEXEC);
         if (s.fd < 0) {
            fprintf(stderr, "  open %s: %s\n", path, strerror(errno));
            return 1;
         }
         struct pvr_node_info info;
         if (pvr_drm_get_version(s.fd, &info) < 0) {
            fprintf(stderr, "  DRM_IOCTL_VERSION: %s\n", strerror(errno));
            goto out;
         }
         printf("  %s -> \"%s\" %d.%d.%d\n", path, info.name,
                info.major, info.minor, info.patchlevel);
         if (!pvr_node_is_pvr(&info)) {
            fprintf(stderr, "  not the PVR driver; stopping before any Services call\n");
            goto out;
         }
         if (!pvr_node_is_ddk113(&info) && !o.force) {
            fprintf(stderr, "  not DDK 1.13.5776728; use --force to continue\n");
            goto out;
         }
      } else {
         printf("  (dry run) would open %s\n", path);
      }
   }

   /* ---------------------------------------------------------- step 2 */
   if (step_gate(&o, 2, "SRVCORE/CONNECT")) {
      struct ddk113_in_connect in = {
         .ui32Flags = PVR_SRV_FLAGS_CLIENT_64BIT_COMPAT |
                      PVR_SRV_NO_HWPERF_CLIENT_STREAM,
         .ui32ClientBuildOptions = PVR_SRV_RGX_BUILD_OPTIONS_KM,
         .ui32ClientDDKVersion = DDK113_VERSION_PACKED,
         .ui32ClientDDKBuild = DDK113_VERSION_BUILD,
      };
      struct ddk113_out_connect out = { .eError = 0xdeadbeefU };

      if (!call_ok(&s, &o, "SRVCORE/CONNECT", DDK113_BRIDGE_GROUP_SRVCORE,
                   DDK113_BRIDGE_SRVCORE_CONNECT, &in, sizeof(in), &out,
                   sizeof(out), E_OFF) && !o.dry_run)
         goto out;
      if (!o.dry_run) {
         unsigned bvnc[4];
         pvr_bvnc_unpack(out.ui64PackedBvnc, bvnc);
         printf("    arch %u-bit, BVNC %u.%u.%u.%u\n",
                out.ui8KernelArch, bvnc[0], bvnc[1], bvnc[2], bvnc[3]);
         if (out.ui64PackedBvnc != PVR_BVNC_EXPECTED && !o.force) {
            fprintf(stderr, "    BVNC is not 22.87.104.18; use --force\n");
            goto teardown;
         }
      }
   }

   /* ---------------------------------------------------------- step 3 */
   if (step_gate(&o, 3, "MM/HEAPCFGHEAPCONFIGCOUNT")) {
      struct ddk113_in_heapcfgheapconfigcount in = { 0 };
      struct ddk113_out_heapcfgheapconfigcount out = { .eError = 0xdeadbeefU };

      if (call_ok(&s, &o, "MM/HEAPCFGHEAPCONFIGCOUNT", DDK113_BRIDGE_GROUP_MM,
                  DDK113_BRIDGE_MM_HEAPCFGHEAPCONFIGCOUNT, &in, sizeof(in),
                  &out, sizeof(out), E_OFF)) {
         printf("    %" PRIu32 " heap configuration(s)\n", out.ui32NumHeapConfigs);
         if (s.config_index >= out.ui32NumHeapConfigs) {
            fprintf(stderr, "    config %u is out of range\n", s.config_index);
            goto teardown;
         }
      } else if (!o.dry_run) {
         goto teardown;
      }
   }

   /* ---------------------------------------------------------- step 4 */
   if (step_gate(&o, 4, "MM/HEAPCFGHEAPCONFIGNAME")) {
      char name[PVR_HEAPNAME_MAX] = { 0 };
      struct ddk113_in_heapcfgheapconfigname in = {
         .ui32HeapConfigIndex = s.config_index,
         .ui32HeapConfigNameBufSz = sizeof(name),
         .puiHeapConfigName = (uint64_t)(uintptr_t)name,
      };
      struct ddk113_out_heapcfgheapconfigname out = {
         .puiHeapConfigName = in.puiHeapConfigName,
         .eError = 0xdeadbeefU,
      };

      if (call_ok(&s, &o, "MM/HEAPCFGHEAPCONFIGNAME", DDK113_BRIDGE_GROUP_MM,
                  DDK113_BRIDGE_MM_HEAPCFGHEAPCONFIGNAME, &in, sizeof(in),
                  &out, sizeof(out), E_OFF)) {
         name[sizeof(name) - 1] = '\0';
         printf("    config %u is \"%s\"\n", s.config_index, name);
      } else if (!o.dry_run) {
         printf("    (not fatal: the name is informational)\n");
      }
   }

   /* ---------------------------------------------------------- step 5 */
   if (step_gate(&o, 5, "MM/HEAPCFGHEAPCOUNT")) {
      struct ddk113_in_heapcfgheapcount in = { .ui32HeapConfigIndex = s.config_index };
      struct ddk113_out_heapcfgheapcount out = { .eError = 0xdeadbeefU };

      if (call_ok(&s, &o, "MM/HEAPCFGHEAPCOUNT", DDK113_BRIDGE_GROUP_MM,
                  DDK113_BRIDGE_MM_HEAPCFGHEAPCOUNT, &in, sizeof(in),
                  &out, sizeof(out), E_OFF)) {
         s.heap_count = out.ui32NumHeaps;
         printf("    %" PRIu32 " heap(s) in config %u\n", s.heap_count, s.config_index);
         if (s.heap_count > PVR_MAX_HEAPS) {
            printf("    clamping to %u for display\n", PVR_MAX_HEAPS);
            s.heap_count = PVR_MAX_HEAPS;
         }
      } else if (!o.dry_run) {
         goto teardown;
      }
   }

   /* ---------------------------------------------------------- step 6 */
   if (step_gate(&o, 6, "MM/HEAPCFGHEAPDETAILS for every heap")) {
      for (uint32_t i = 0; i < s.heap_count; i++) {
         struct heap_desc *h = &s.heaps[i];
         struct ddk113_in_heapcfgheapdetails in = {
            .ui32HeapConfigIndex = s.config_index,
            .ui32HeapIndex = i,
            .ui32HeapNameBufSz = sizeof(h->name),
            .puiHeapNameOut = (uint64_t)(uintptr_t)h->name,
         };
         struct ddk113_out_heapcfgheapdetails out = {
            .puiHeapNameOut = in.puiHeapNameOut,
            .eError = 0xdeadbeefU,
         };

         if (!call_ok(&s, &o, "MM/HEAPCFGHEAPDETAILS", DDK113_BRIDGE_GROUP_MM,
                      DDK113_BRIDGE_MM_HEAPCFGHEAPDETAILS, &in, sizeof(in),
                      &out, sizeof(out), E_OFF))
            break;

         h->name[sizeof(h->name) - 1] = '\0';
         h->base = out.sDevVAddrBase;
         h->length = out.uiHeapLength;
         h->reserved = out.uiReservedRegionLength;
         h->log2_page_size = out.ui32Log2DataPageSizeOut;
         h->log2_import_align = out.ui32Log2ImportAlignmentOut;

         printf("    [%2" PRIu32 "] %-28s base 0x%012" PRIx64
                " len 0x%010" PRIx64 " reserved 0x%06" PRIx64
                " page 2^%" PRIu32 " import-align 2^%" PRIu32 "\n",
                i, h->name, h->base, h->length, h->reserved,
                h->log2_page_size, h->log2_import_align);
      }

      /* Pick the heap to exercise. */
      if (want_heap >= 0) {
         s.heap_index = want_heap;
      } else if (want_heap_name) {
         for (uint32_t i = 0; i < s.heap_count; i++) {
            if (!strcmp(s.heaps[i].name, want_heap_name)) {
               s.heap_index = (int)i;
               break;
            }
         }
      } else {
         /* First heap with a sane page size and room past its reserved
          * carveout.  "General" is the usual answer on Rogue. */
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
         if (s.heap_index < 0 || (uint32_t)s.heap_index >= s.heap_count) {
            fprintf(stderr, "    no usable heap selected\n");
            goto teardown;
         }
         printf("    exercising heap %d (\"%s\")\n",
                s.heap_index, s.heaps[s.heap_index].name);
      }
   }

   if (s.heap_index < 0)
      s.heap_index = 0;
   s.page_size = o.dry_run ? 4096U
                           : (uint32_t)(UINT64_C(1) << s.heaps[s.heap_index].log2_page_size);

   /* ---------------------------------------------------------- step 7 */
   if (step_gate(&o, 7, "MM/DEVMEMINTCTXCREATE")) {
      struct ddk113_in_devmemintctxcreate in = { .bbKernelMemoryCtx = 0 };
      struct ddk113_out_devmemintctxcreate out = { .eError = 0xdeadbeefU };

      if (call_ok(&s, &o, "MM/DEVMEMINTCTXCREATE", DDK113_BRIDGE_GROUP_MM,
                  DDK113_BRIDGE_MM_DEVMEMINTCTXCREATE, &in, sizeof(in),
                  &out, sizeof(out), E_OFF)) {
         s.ctx = out.hDevMemServerContext;
         s.ctx_priv = out.hPrivData;
         printf("    context 0x%016" PRIx64 " priv 0x%016" PRIx64
                " cpu cache line %" PRIu32 "\n",
                s.ctx, s.ctx_priv, out.ui32CPUCacheLineSize);
      } else if (!o.dry_run) {
         goto teardown;
      }
   }

   /* ---------------------------------------------------------- step 8 */
   if (step_gate(&o, 8, "MM/DEVMEMINTHEAPCREATE")) {
      const struct heap_desc *h = &s.heaps[s.heap_index];
      struct ddk113_in_devmemintheapcreate in = {
         .hDevmemCtx = s.ctx,
         .sHeapBaseAddr = h->base,
         .uiHeapLength = h->length,
         .ui32Log2DataPageSize = h->log2_page_size,
      };
      struct ddk113_out_devmemintheapcreate out = { .eError = 0xdeadbeefU };

      if (call_ok(&s, &o, "MM/DEVMEMINTHEAPCREATE", DDK113_BRIDGE_GROUP_MM,
                  DDK113_BRIDGE_MM_DEVMEMINTHEAPCREATE, &in, sizeof(in),
                  &out, sizeof(out), E_OFF)) {
         s.srv_heap = out.hDevmemHeapPtr;
         printf("    server heap 0x%016" PRIx64 "\n", s.srv_heap);
      } else if (!o.dry_run) {
         goto teardown;
      }
   }

   /* ---------------------------------------------------------- step 9 */
   if (step_gate(&o, 9, "MM/PHYSMEMNEWRAMBACKEDLOCKEDPMR (one page)")) {
      static const char annotation[] = "pvrmem probe page";
      uint32_t mapping_table = 0;
      struct ddk113_in_physmemnewrambackedlockedpmr in = {
         .uiSize = s.page_size,
         .uiChunkSize = s.page_size,
         .ui32NumPhysChunks = 1,
         .ui32NumVirtChunks = 1,
         .pui32MappingTable = (uint64_t)(uintptr_t)&mapping_table,
         .ui32Log2PageSize = s.heaps[s.heap_index].log2_page_size,
         .uiFlags = DDK113_MEMALLOCFLAGS_PROBE_BUFFER,
         .ui32AnnotationLength = (uint32_t)sizeof(annotation),
         .puiAnnotation = (uint64_t)(uintptr_t)annotation,
         .ui32PID = (uint32_t)getpid(),
         /* New in 1.13 and absent from the 1.11 payload: leaving it out is
          * what makes a 1.11-shaped request read stale bridge-pool bytes. */
         .ui32PDumpFlags = 0,
      };
      struct ddk113_out_physmemnewrambackedlockedpmr out = { .eError = 0xdeadbeefU };

      printf("    size %u, log2 page %" PRIu32 ", flags 0x%08" PRIx32 "\n",
             s.page_size, in.ui32Log2PageSize, in.uiFlags);

      if (call_ok(&s, &o, "MM/PHYSMEMNEWRAMBACKEDLOCKEDPMR", DDK113_BRIDGE_GROUP_MM,
                  DDK113_BRIDGE_MM_PHYSMEMNEWRAMBACKEDLOCKEDPMR, &in, sizeof(in),
                  &out, sizeof(out), E_OFF)) {
         s.pmr = out.hPMRPtr;
         printf("    PMR 0x%016" PRIx64 "\n", s.pmr);
      } else if (!o.dry_run) {
         goto teardown;
      }
   }

   /* --------------------------------------------------------- step 10 */
   if (step_gate(&o, 10, "MM/DEVMEMINTRESERVERANGE (one page)")) {
      const struct heap_desc *h = &s.heaps[s.heap_index];
      /* Past the heap's reserved region, aligned up to a page. */
      uint64_t mask = (uint64_t)s.page_size - 1;
      s.dev_addr = (h->base + h->reserved + mask) & ~mask;

      struct ddk113_in_devmemintreserverange in = {
         .hDevmemServerHeap = s.srv_heap,
         .sAddress = s.dev_addr,
         .uiLength = s.page_size,
      };
      struct ddk113_out_devmemintreserverange out = { .eError = 0xdeadbeefU };

      printf("    device VA 0x%012" PRIx64 " length %u\n", s.dev_addr, s.page_size);

      if (call_ok(&s, &o, "MM/DEVMEMINTRESERVERANGE", DDK113_BRIDGE_GROUP_MM,
                  DDK113_BRIDGE_MM_DEVMEMINTRESERVERANGE, &in, sizeof(in),
                  &out, sizeof(out), E_OFF)) {
         s.reservation = out.hReservation;
         printf("    reservation 0x%016" PRIx64 "\n", s.reservation);
      } else if (!o.dry_run) {
         goto teardown;
      }
   }

   /* --------------------------------------------------------- step 11 */
   if (step_gate(&o, 11, "MM/DEVMEMINTMAPPMR")) {
      struct ddk113_in_devmemintmappmr in = {
         .hDevmemServerHeap = s.srv_heap,
         .hReservation = s.reservation,
         .hPMR = s.pmr,
         .uiMapFlags = DDK113_MEMALLOCFLAGS_PROBE_BUFFER,
      };
      struct ddk113_out_devmemintmappmr out = { .eError = 0xdeadbeefU };

      if (call_ok(&s, &o, "MM/DEVMEMINTMAPPMR", DDK113_BRIDGE_GROUP_MM,
                  DDK113_BRIDGE_MM_DEVMEMINTMAPPMR, &in, sizeof(in),
                  &out, sizeof(out), E_OFF)) {
         s.mapping = out.hMapping;
         printf("    GPU mapping 0x%016" PRIx64 " at device VA 0x%012" PRIx64 "\n",
                s.mapping, s.dev_addr);
      } else if (!o.dry_run) {
         goto teardown;
      }
   }

   /* --------------------------------------------------------- step 12 */
   if (step_gate(&o, 12, "mmap the PMR into this process")) {
      /* PVRSRV_MMap reads the PMR handle straight out of vm_pgoff. */
      const long page = sysconf(_SC_PAGESIZE);
      const off_t offset = (off_t)((uint64_t)s.pmr * (uint64_t)page);

      printf("    mmap(NULL, %u, PROT_READ|PROT_WRITE, MAP_SHARED, fd, "
             "0x%llx)  [pmr << PAGE_SHIFT]\n",
             s.page_size, (unsigned long long)offset);

      if (!o.dry_run) {
         s.cpu_map_size = s.page_size;
         s.cpu_map = mmap(NULL, s.cpu_map_size, PROT_READ | PROT_WRITE,
                          MAP_SHARED, s.fd, offset);
         if (s.cpu_map == MAP_FAILED) {
            s.cpu_map = NULL;
            printf("    mmap failed: %s\n", strerror(errno));
            goto teardown;
         }
         printf("    CPU mapping %p\n", s.cpu_map);

         volatile uint32_t *p = s.cpu_map;
         printf("    first word as allocated: 0x%08" PRIx32
                " (ZERO_ON_ALLOC was requested)\n", p[0]);
         p[0] = 0xa5a5a5a5U;
         printf("    wrote 0xa5a5a5a5, read back 0x%08" PRIx32 "\n", p[0]);
      }
   }

   rc = 0;

teardown:
   /* --------------------------------------------------------- step 13 */
   if (o.stop_after == 0 || o.stop_after >= 13)
      printf("step 13: teardown, in reverse order\n");

   if (s.cpu_map) {
      printf("  munmap(%p)\n", s.cpu_map);
      if (munmap(s.cpu_map, s.cpu_map_size) < 0)
         printf("    munmap: %s\n", strerror(errno));
      s.cpu_map = NULL;
   }

   if (s.mapping) {
      struct ddk113_in_devmemintunmappmr in = { .hMapping = s.mapping };
      struct ddk113_out_devmemintunmappmr out = { .eError = 0xdeadbeefU };
      call_destroy(&s, &o, "MM/DEVMEMINTUNMAPPMR", DDK113_BRIDGE_GROUP_MM,
                   DDK113_BRIDGE_MM_DEVMEMINTUNMAPPMR, &in, sizeof(in),
                   &out, sizeof(out), E_OFF);
      s.mapping = 0;
   }

   if (s.reservation) {
      struct ddk113_in_devmemintunreserverange in = { .hReservation = s.reservation };
      struct ddk113_out_devmemintunreserverange out = { .eError = 0xdeadbeefU };
      call_destroy(&s, &o, "MM/DEVMEMINTUNRESERVERANGE", DDK113_BRIDGE_GROUP_MM,
                   DDK113_BRIDGE_MM_DEVMEMINTUNRESERVERANGE, &in, sizeof(in),
                   &out, sizeof(out), E_OFF);
      s.reservation = 0;
   }

   if (s.pmr) {
      struct ddk113_in_pmrunrefunlockpmr in = { .hPMR = s.pmr };
      struct ddk113_out_pmrunrefunlockpmr out = { .eError = 0xdeadbeefU };
      call_destroy(&s, &o, "MM/PMRUNREFUNLOCKPMR", DDK113_BRIDGE_GROUP_MM,
                   DDK113_BRIDGE_MM_PMRUNREFUNLOCKPMR, &in, sizeof(in),
                   &out, sizeof(out), E_OFF);
      s.pmr = 0;
   }

   if (s.srv_heap) {
      struct ddk113_in_devmemintheapdestroy in = { .hDevmemHeap = s.srv_heap };
      struct ddk113_out_devmemintheapdestroy out = { .eError = 0xdeadbeefU };
      call_destroy(&s, &o, "MM/DEVMEMINTHEAPDESTROY", DDK113_BRIDGE_GROUP_MM,
                   DDK113_BRIDGE_MM_DEVMEMINTHEAPDESTROY, &in, sizeof(in),
                   &out, sizeof(out), E_OFF);
      s.srv_heap = 0;
   }

   if (s.ctx) {
      struct ddk113_in_devmemintctxdestroy in = { .hDevmemServerContext = s.ctx };
      struct ddk113_out_devmemintctxdestroy out = { .eError = 0xdeadbeefU };
      call_destroy(&s, &o, "MM/DEVMEMINTCTXDESTROY", DDK113_BRIDGE_GROUP_MM,
                   DDK113_BRIDGE_MM_DEVMEMINTCTXDESTROY, &in, sizeof(in),
                   &out, sizeof(out), E_OFF);
      s.ctx = 0;
   }

   if (s.fd >= 0 || o.dry_run) {
      struct ddk113_in_disconnect in = { 0 };
      struct ddk113_out_disconnect out = { .eError = 0xdeadbeefU };
      call_destroy(&s, &o, "SRVCORE/DISCONNECT", DDK113_BRIDGE_GROUP_SRVCORE,
                   DDK113_BRIDGE_SRVCORE_DISCONNECT, &in, sizeof(in),
                   &out, sizeof(out), E_OFF);
   }

out:
   if (s.fd >= 0) {
      printf("  close(%s)  [PVRSRVDeviceRelease tears down anything left]\n", path);
      close(s.fd);
   }

   printf("\npvrmem: %s\n", rc == 0 ? "all requested steps completed" :
                                      "stopped early, see above");
   return rc;
}
