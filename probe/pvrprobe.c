#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
struct srvkm_cmd { uint32_t bridge_id, bridge_func_id; uint64_t in_data_ptr, out_data_ptr; uint32_t in_data_size, out_data_size; };
struct connect_in { uint32_t flags, build_options, ddk_version, ddk_build; } __attribute__((packed));
struct connect_out { uint8_t kernel_arch; uint32_t capability_flags; uint64_t packed_bvnc; uint32_t error; } __attribute__((packed));
#define DRM_IOCTL_SRVKM_CMD _IOWR('d', 0x40, struct srvkm_cmd)
#define CLIENT_64BIT_COMPAT (1U << 5)
int main(int argc, char **argv)
{
   struct connect_in in = { CLIENT_64BIT_COMPAT, 0x80000fdfU, (1U << 16) | 13U, 5776728U };
   struct connect_out out = {0};
   struct srvkm_cmd cmd = { 1U, 0U, (uint64_t)(uintptr_t)&in, (uint64_t)(uintptr_t)&out, sizeof(in), sizeof(out) };
   int dry = argc == 2 && strcmp(argv[1], "--dry") == 0;
   if (argc > 2 || (argc == 2 && !dry)) { fprintf(stderr, "usage: %s [--dry]\n", argv[0]); return 2; }
   printf("ioctl=0x%lx bridge=%u function=%u in_size=%u out_size=%u\n", (unsigned long)DRM_IOCTL_SRVKM_CMD, cmd.bridge_id, cmd.bridge_func_id, cmd.in_data_size, cmd.out_data_size);
   printf("CONNECT input flags=0x%08" PRIx32 " options=0x%08" PRIx32 " ddk=%u.%u build=%u\n", in.flags, in.build_options, in.ddk_version >> 16, in.ddk_version & 0xffff, in.ddk_build);
   if (dry) return 0;
   int fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
   if (fd < 0) { fprintf(stderr, "open: %s\n", strerror(errno)); return 1; }
   if (ioctl(fd, DRM_IOCTL_SRVKM_CMD, &cmd) < 0) { fprintf(stderr, "SRVCORE CONNECT ioctl: %s\n", strerror(errno)); close(fd); return 1; }
   close(fd);
   printf("kernel_arch=%u capability_flags=0x%08" PRIx32 " packed_bvnc=0x%016" PRIx64 " error=%" PRIu32 "\n", out.kernel_arch, out.capability_flags, out.packed_bvnc, out.error);
   return out.error ? 1 : 0;
}
