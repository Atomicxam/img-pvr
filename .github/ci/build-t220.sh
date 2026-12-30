#!/bin/sh
set -eu
test "$(uname -m)" = aarch64
mkdir -p /work /out
apk add --no-cache \
  build-base bash git python3 py3-mako py3-yaml py3-packaging py3-ply \
  meson ninja-build pkgconf cmake bison flex linux-headers \
  clang23-dev llvm23-dev llvm23-static lld23 libclc-dev \
  spirv-llvm-translator-dev spirv-tools-dev spirv-headers \
  libdrm-dev wayland-dev wayland-protocols zlib-dev zstd-dev expat-dev \
  libffi-dev libunwind-dev elfutils-dev
apk info -vv | sort > /out/alpine-packages.txt
cat /etc/apk/repositories > /out/alpine-repositories.txt
git config --global --add safe.directory /src
test "$(git -C /src rev-parse HEAD)" = "$SOURCE_SHA"
export CC=clang CXX=clang++ LDFLAGS="-fuse-ld=lld -Wl,--build-id=sha1"
mkdir -p /work/bin
if ! command -v llvm-config >/dev/null 2>&1; then
  ln -s "$(command -v llvm-config-23 || command -v llvm23-config)" /work/bin/llvm-config
fi
export PATH="/work/bin:/usr/lib/ninja-build/bin:$PATH"
{
  clang --version
  llvm-config --version
  ld.lld --version
  meson --version
  ninja --version
  pkgconf --modversion libdrm wayland-client wayland-protocols
} > /out/toolchain.txt 2>&1
cat /out/toolchain.txt
cd /work
set -- -Dbuildtype=release -Db_ndebug=true \
  -Dvulkan-drivers=imagination -Dgallium-drivers= -Dplatforms=wayland \
  -Dglx=disabled -Degl=disabled -Dgbm=disabled \
  -Dopengl=false -Dgles1=disabled -Dgles2=disabled \
  -Dvideo-codecs= -Dbuild-tests=false -Dimagination-srv=true
trap 'for phase in tools driver; do
  if [ -f "/work/build-$phase/meson-logs/meson-log.txt" ]; then
    cp "/work/build-$phase/meson-logs/meson-log.txt" "/out/meson-$phase.log"
  fi
done' EXIT
meson setup build-tools /src "$@" \
  -Dllvm=enabled -Dshared-llvm=enabled \
  -Dmesa-clc=enabled -Dprecomp-compiler=enabled \
  -Dinstall-mesa-clc=true -Dinstall-precomp-compiler=true \
  --wrap-mode=nofallback
meson compile -C build-tools -j 3 mesa_clc vtn_bindgen2 pco_clc pdsc_precomp:executable
for tool in mesa_clc vtn_bindgen2 pco_clc pdsc_precomp; do
  binary="$(find build-tools -type f -name "$tool" -perm -111 -print)"
  test -n "$binary"
  test "$(printf '%s\n' "$binary" | wc -l)" -eq 1
  cp "$binary" "/work/bin/$tool"
  test -x "/work/bin/$tool"
done
sha256sum /work/bin/mesa_clc /work/bin/vtn_bindgen2 /work/bin/pco_clc /work/bin/pdsc_precomp > /out/compiler-sha256.txt
export CFLAGS="-g" CXXFLAGS="-g"
meson setup build-driver /src "$@" \
  -Dllvm=disabled -Dmesa-clc=system -Dprecomp-compiler=system \
  -Dstrip=false --prefix=/usr --libdir=lib --wrap-mode=nofallback
meson configure build-driver > /out/meson-driver-options.txt
meson compile -C build-driver -j 3 vulkan_powervr_mesa powervr_mesa_icd
lib=build-driver/src/imagination/vulkan/libvulkan_powervr_mesa.so
test -s "$lib"
readelf -h "$lib" > /out/elf-header.txt
readelf -d "$lib" > /out/elf-dynamic.txt
readelf -n "$lib" > /out/elf-notes.txt
readelf -SW "$lib" > /out/elf-sections.txt
readelf --version-info "$lib" > /out/elf-versions.txt
grep -E 'Build ID: [[:xdigit:]]{40}$' /out/elf-notes.txt | tee /out/build-id.txt
test -s /out/build-id.txt
grep -Eq '[[:space:]]\.symtab[[:space:]]' /out/elf-sections.txt
grep -Eq '[[:space:]]\.debug_info[[:space:]]' /out/elf-sections.txt
grep -Eq 'Machine:.*AArch64' /out/elf-header.txt
grep -F 'libc.musl-aarch64.so.1' /out/elf-dynamic.txt
readelf -Ws "$lib" | grep -F vk_icdGetInstanceProcAddr > /out/elf-icd-symbol.txt
mkdir -p /out/driver
cp "$lib" /out/driver/
find build-driver/src/imagination/vulkan -maxdepth 1 -type f -name 'powervr_mesa_icd*.json' -exec cp {} /out/driver/ \;
test -n "$(find /out/driver -name '*.json' -print)"
cd /out/driver
sha256sum ./* > ../SHA256SUMS
cat ../SHA256SUMS
sha256sum -c ../SHA256SUMS

apk add --no-cache vulkan-loader-dev vulkan-headers
"$CC" -std=c11 -Wall -Wextra -Werror -O2 /src/probe/host-event.c -o /out/host-event -lvulkan
readelf -h /out/host-event | grep -E 'Machine:.*AArch64'
readelf -d /out/host-event | grep -F 'libvulkan.so.1'
cd /out
sha256sum host-event > host-event.sha256
