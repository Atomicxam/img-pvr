#!/bin/sh
# Syntax-check the pvrsrvkm winsys for both Services DDK targets without
# configuring Mesa.  This is not a build: it proves the version selection in
# pvr_srv_bridge_sel.h compiles both ways and that nothing in the ported paths
# depends on a 1.11-only name.
#
#   tools/syntax_check_winsys.sh            # uses /tmp/pvr-gen for codegen
#   GEN=/somewhere tools/syntax_check_winsys.sh
#
# Three translation units still need Mesa generated headers this script does
# not produce (vk_physical_device_properties.h, u_format_gen.h, the csbgen
# ROGUE_KMD_STREAM_HDR pack struct).  They fail identically for 111 and 113, so
# the script reports them rather than pretending to cover them.
set -eu

cd "$(dirname "$0")/.."
GEN=${GEN:-/tmp/pvr-gen}
XML=src/vulkan/registry/vk.xml
W=src/imagination/vulkan/winsys/pvrsrvkm

mkdir -p "$GEN/csbgen/rogue"

gen() {
   [ -f "$2" ] || python3 "$1" --beta false --xml "$XML" ${3:+$3} "$2" >/dev/null
}

[ -f "$GEN/vk_dispatch_table.h" ] || python3 src/vulkan/util/vk_dispatch_table_gen.py \
   --beta false --xml "$XML" --out-h "$GEN/vk_dispatch_table.h" \
   --out-c "$GEN/vk_dispatch_table.c"
[ -f "$GEN/vk_enum_to_str.h" ] || python3 src/vulkan/util/gen_enum_to_str.py \
   --beta false --xml "$XML" --out-h "$GEN/vk_enum_to_str.h" \
   --out-c "$GEN/vk_enum_to_str.c" --out-d "$GEN/deps"
[ -f "$GEN/vk_extensions.h" ] || python3 src/vulkan/util/vk_extensions_gen.py \
   --xml "$XML" --out-h "$GEN/vk_extensions.h" --out-c "$GEN/vk_extensions.c"
[ -f "$GEN/vk_struct_type_cast.h" ] || python3 src/vulkan/util/vk_struct_type_cast_gen.py \
   --beta false --xml "$XML" --out "$GEN/vk_struct_type_cast.h"
[ -f "$GEN/vk_physical_device_features.h" ] || \
   python3 src/vulkan/util/vk_physical_device_features_gen.py --beta false --xml "$XML" \
   --out-h "$GEN/vk_physical_device_features.h" \
   --out-c "$GEN/vk_physical_device_features.c"
for x in src/imagination/csbgen/rogue/*.xml; do
   b=$(basename "$x" .xml)
   [ -f "$GEN/csbgen/rogue/$b.h" ] || \
      python3 src/imagination/csbgen/gen_pack_header.py "$x" > "$GEN/csbgen/rogue/$b.h"
done

INC="-I src/imagination/vulkan -I src/imagination/vulkan/winsys -I $W
     -I src/imagination/common -I src/imagination/csbgen -I src/imagination
     -I src/imagination/include -I src -I include -I src/util -I src/vulkan/util
     -I src/vulkan/runtime -I src/compiler -I src/gallium/include
     -I /usr/include/libdrm -I $GEN"
DEF="-DUTIL_ARCH_LITTLE_ENDIAN=1 -DUTIL_ARCH_BIG_ENDIAN=0 -DHAVE_PTHREAD=1
     -DHAVE_STRUCT_TIMESPEC=1 -DHAVE_TIMESPEC_GET=1"

FILES="$W/pvr_srv_bridge.c $W/pvr_srv_bo.c $W/pvr_srv.c $W/pvr_srv_sync.c
       $W/pvr_srv_sync_prim.c $W/pvr_srv_job_common.c $W/pvr_srv_job_compute.c
       $W/pvr_srv_job_render.c $W/pvr_srv_job_transfer.c $W/pvr_srv_job_null.c
       $W/pvr_arch_srv_job_compute.c $W/pvr_arch_srv_job_render.c
       $W/pvr_arch_srv_job_transfer.c"

rc=0
# "default" means no -D at all, which is what the real meson build does: the
# version comes from pvr_srv_bridge_sel.h's own default.  Always forcing the
# macro here once hid a live bug -- a header guarded by
# PVR_SRV_DDK_VERSION == 113 was silently skipped in the real build, where the
# macro is not yet defined at that point in the file.  Check the unforced path
# first, and treat meson as the authority rather than this harness.
for v in default 113 111; do
   if [ "$v" = default ]; then
      vflag=""
      echo "### PVR_SRV_DDK_VERSION unset (the meson path) ###"
   else
      vflag="-DPVR_SRV_DDK_VERSION=$v"
      echo "### PVR_SRV_DDK_VERSION=$v ###"
   fi
   for f in $FILES; do
      # shellcheck disable=SC2086
      if out=$(${CC:-clang} -fsyntax-only -std=gnu11 -Wall $INC $DEF \
                            $vflag "$f" 2>&1) && [ -z "$out" ]; then
         echo "  OK   $(basename "$f")"
      else
         echo "  FAIL $(basename "$f")"
         echo "$out" | head -6 | sed 's/^/       /'
         case $(basename "$f") in
            pvr_srv_bridge.c|pvr_srv_bo.c) rc=1 ;;
         esac
      fi
   done
done
exit $rc
