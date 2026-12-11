#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 TheKit <thekit@disroot.org>
# Builds iDroid's GPU host for arm64 glibc (Ubuntu Touch): reims-vgpu + metal2vulkan (Rust),
# gpu-host, and Mesa's Turnip on KGSL with headless WSI. Run on an x86_64 host with
# aarch64-linux-gnu-{gcc,g++}, rustup, meson; IDROID = an iDroid checkout after
# scripts/gpu-sources.sh, with the two patches here applied (gpu-host to IDROID, Turnip to work/src/mesa).
# ZLIB_SYSROOT: a dir with include/zlib.h, lib/libz.so (arm64) and lib/pkgconfig/zlib.pc.
set -eu
IDROID=${IDROID:?iDroid checkout}
OUT=${OUT:-$IDROID/build/gpu-linux}
T=aarch64-unknown-linux-gnu
export CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER=aarch64-linux-gnu-gcc
export CC_aarch64_unknown_linux_gnu=aarch64-linux-gnu-gcc CXX_aarch64_unknown_linux_gnu=aarch64-linux-gnu-g++
export AR_aarch64_unknown_linux_gnu=aarch64-linux-gnu-ar
RVG=$IDROID/work/src/reims-vgpu
(cd "$RVG" &&
  cargo rustc --release --target $T -p reims-vgpu-c --lib --crate-type cdylib \
    --no-default-features --features vulkan -- -C link-arg=-Wl,-soname,libreims_vgpu.so &&
  cargo build --release --target $T -p reims-vgpu-c -p reims-vgpu-vulkan \
    --no-default-features --features reims-vgpu-c/vulkan --bin reims-vgpu-compile)
mkdir -p "$OUT/bin" "$OUT/lib" "$OUT/include"
cp "$RVG/target/$T/release/libreims_vgpu_c.so" "$OUT/lib/libreims_vgpu.so"
cp "$RVG/target/$T/release/reims-vgpu-compile" "$OUT/bin/"
cp "$RVG/crates/reims-vgpu-c/include/reims_vgpu.h" "$OUT/include/"
aarch64-linux-gnu-g++ -std=c++17 -O2 -g -Wall -Wextra -Wno-unused-parameter -I "$OUT/include" \
  -I "$RVG/crates/reims-vgpu-graphics/include" -I "$RVG/guest/kext/src" -I "$IDROID/kernel" \
  "$IDROID/gpu/host/gpu-host.cpp" -o "$OUT/bin/gpu-host" -L "$OUT/lib" -lreims_vgpu -ldl -lpthread \
  -Wl,-rpath,'$ORIGIN/../lib:$ORIGIN'

M=$OUT/mesa
mkdir -p "$M"
cat > "$M/cross.txt" <<CROSS
[binaries]
c = 'aarch64-linux-gnu-gcc'
cpp = 'aarch64-linux-gnu-g++'
ar = 'aarch64-linux-gnu-ar'
strip = 'aarch64-linux-gnu-strip'
pkg-config = ['env', 'PKG_CONFIG_LIBDIR=${ZLIB_SYSROOT:?}/lib/pkgconfig', 'pkg-config']
[host_machine]
system = 'linux'
cpu_family = 'aarch64'
cpu = 'armv8'
endian = 'little'
CROSS
[ -f "$M/build/build.ninja" ] || meson setup "$M/build" "$IDROID/work/src/mesa" --cross-file "$M/cross.txt" \
  -Dbuildtype=release -Db_ndebug=true -Dplatforms= -Dgallium-drivers= -Dvideo-codecs= \
  -Dvulkan-drivers=freedreno -Dfreedreno-kmds=kgsl -Degl=disabled -Dglx=disabled -Dgles1=disabled \
  -Dgles2=disabled -Dopengl=false -Dzstd=disabled -Dxmlconfig=disabled -Dllvm=disabled \
  -Dexpat=disabled -Dvalgrind=disabled -Dlibunwind=disabled
ninja -C "$M/build" src/freedreno/vulkan/libvulkan_freedreno.so
cp "$M/build/src/freedreno/vulkan/libvulkan_freedreno.so" "$OUT/lib/"
aarch64-linux-gnu-strip "$OUT/lib/"*.so "$OUT/bin/"*
# Also needed in lib/: libvulkan.so.1, the Khronos loader (UT's own is libhybris'), from libvulkan1:arm64,
# and freedreno_icd.json naming the installed libvulkan_freedreno.so.
echo "built $OUT"
