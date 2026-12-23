# Standalone PowerVR Services DDK 1.13 probes for the SM-T220 (GE8320).
#
# Nothing here links against Mesa.  Two separate programs:
#   pvrprobe  - DRM version + one SRVCORE/CONNECT.  Safe-ish, see README.t220.md.
#   pvrmem    - step-by-step MM walk (heaps, context, PMR, map).  Riskier.
#
# Native build (x86_64, for warnings only -- the ioctls would go to no device):
#   make
# Cross build for postmarketOS/Alpine (musl, aarch64, static):
#   make SYSROOT=$HOME/t220_gpu_c/sysroot aarch64
# Prove the generated bridge header against the real DDK 1.13 sources:
#   make DDK=/path/to/m1.13ED5776728 abi-check

CC      ?= cc
CFLAGS  ?= -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter
INC      = -I../src/imagination/vulkan/winsys/pvrsrvkm
FWINC    = -I../src/imagination/vulkan/winsys/pvrsrvkm

BINS = pvrprobe pvrmem pvralign pvrcompute pvrkick

all: $(BINS)

pvrprobe: pvrprobe.c pvr_probe_common.h
	$(CC) $(CFLAGS) $(INC) -o $@ $<

pvrmem: pvrmem.c pvr_probe_common.h
	$(CC) $(CFLAGS) $(INC) -o $@ $<

pvralign: pvralign.c pvr_probe_common.h
	$(CC) $(CFLAGS) $(INC) $(FWINC) -o $@ $<

pvrcompute: pvrcompute.c pvr_probe_common.h
	$(CC) $(CFLAGS) $(INC) $(FWINC) -o $@ $<

pvrkick: pvrkick.c pvr_probe_common.h
	$(CC) $(CFLAGS) $(INC) $(FWINC) -o $@ $<

# ---- aarch64 / musl / static -------------------------------------------------
SYSROOT   ?= $(HOME)/t220_gpu_c/sysroot
GCCLIBDIR ?= $(firstword $(wildcard $(SYSROOT)/usr/lib/gcc/aarch64-alpine-linux-musl/*))
XCC       ?= clang
XFLAGS     = --target=aarch64-alpine-linux-musl -fuse-ld=lld --sysroot=$(SYSROOT) \
             -B$(GCCLIBDIR) -L$(GCCLIBDIR) -static

aarch64: pvrprobe.aarch64 pvrmem.aarch64 pvralign.aarch64 pvrcompute.aarch64 pvrkick.aarch64

pvrprobe.aarch64: pvrprobe.c pvr_probe_common.h
	$(XCC) $(XFLAGS) $(CFLAGS) $(INC) -o $@ $<

pvrmem.aarch64: pvrmem.c pvr_probe_common.h
	$(XCC) $(XFLAGS) $(CFLAGS) $(INC) -o $@ $<

pvralign.aarch64: pvralign.c pvr_probe_common.h
	$(XCC) $(XFLAGS) $(CFLAGS) $(INC) $(FWINC) -o $@ $<

pvrcompute.aarch64: pvrcompute.c pvr_probe_common.h
	$(XCC) $(XFLAGS) $(CFLAGS) $(INC) $(FWINC) -o $@ $<

pvrkick.aarch64: pvrkick.c pvr_probe_common.h
	$(XCC) $(XFLAGS) $(CFLAGS) $(INC) $(FWINC) -o $@ $<

# ---- ABI proof against the real kernel sources (host only, read-only) --------
# DDK must point at the tree the running kernel was built from, e.g.
#   .../drivers/gpu/mediatek/gpu_rgx/m1.13ED5776728
DDK ?=
DDK_CORE ?= cores/rgxcore_km_22.87.104.18.h
DDK_CFG  ?= configs/rgxconfig_km_22.V.104.18.h
DDK_INC = -I$(DDK)/include -I$(DDK)/include/public -I$(DDK)/include/rogue \
          -I$(DDK)/services/include -I$(DDK)/services/include/rogue -I$(DDK)/services/include/shared -I$(DDK)/services/shared/include -I$(DDK)/hwdefs/rogue -I$(DDK)/hwdefs/rogue/km \
          $(patsubst %,-I%,$(wildcard $(DDK)/generated/rogue/*_bridge))
# The header the kernel is really built with.  Without it the firmware structs
# come out wrong (PVRSRV_STALLED_CCB_ACTION, SUPPORT_POWMON_COMPONENT), as
# the firmware itself pointed out on 2026-12-23.
DDK_CONFIG ?= $(DDK)/include/config_kernel_user_mt6765.h
DDK_DEFS = -include $(DDK_CONFIG)

abi-check:
	@test -n "$(DDK)" || { echo "set DDK=<path to m1.13ED5776728>"; exit 2; }
	$(CC) -std=gnu11 -O0 -c -Wall -Wextra -Werror $(INC) $(DDK_INC) $(DDK_DEFS) \
	      -o abi_check_ddk113.o abi_check_ddk113.c
	$(CC) -std=gnu11 -O0 -c -Wall -Wextra -Werror $(INC) $(DDK_INC) $(DDK_DEFS) \
	      -o abi_check_memflags113.o abi_check_memflags113.c
	$(CC) -std=gnu11 -O0 -c -Wall -Wextra -Werror $(INC) $(DDK_INC) -Iddk-shim $(DDK_DEFS) \
	      -o abi_check_caps113.o abi_check_caps113.c
	$(CC) -std=gnu11 -O0 -c -Wall -Wextra -Werror $(INC) $(DDK_INC) $(DDK_DEFS) \
	      -o abi_check_fwif113.o abi_check_fwif113.c
	@echo "ABI check OK: bridge ids/structs, memalloc flags, capability flags and FWIF structs match DDK 1.13 at $(DDK)"

clean:
	rm -f $(BINS) pvrprobe.aarch64 pvrmem.aarch64 pvralign.aarch64 pvrcompute.aarch64 pvrkick.aarch64 abi_check_ddk113.o abi_check_memflags113.o abi_check_caps113.o abi_check_fwif113.o

.PHONY: all aarch64 abi-check clean
