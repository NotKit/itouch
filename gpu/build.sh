#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 TheKit <thekit@disroot.org>
#
# Builds what iTouch runs, for arm64: ikernel (iDroid's, with the Android NDK: a static
# binary, which runs as is on Ubuntu Touch), and for glibc: fwprep (static),
# reims-vgpu with its compile helper (Rust, --features vulkan,linux-headless), gpu-host, and
# Mesa's Turnip on KGSL with headless WSI, and PanVK on kbase. CI and local builds both run this.
#
#   gpu/build.sh IDROID OUT
#
# IDROID: an iDroid checkout from gpu/sources.sh. OUT gets bin/fwprep, gpu/bin/{gpu-host,
# reims-vgpu-compile}, gpu/lib/{libreims_vgpu.so,libvulkan_freedreno.so,libvulkan_panfrost.so}, gpu/include.
# On an x86_64 host it cross-compiles with aarch64-linux-gnu-{gcc,g++}; arm64 zlib for Mesa
# comes from the system's arm64 pkg-config dir, or from ZLIB_SYSROOT (include/, lib/,
# lib/pkgconfig/zlib.pc). Needs rustup, go, meson >= 1.7, ninja, python3-mako, python3-yaml.
# ANDROID_NDK: NDK r29 (29.0.14206865), for ikernel. ONLY=ikernel|fwprep|rust|gpu-host|mesa|panvk
# builds one part.
set -eu
IDROID=$(cd "${1:?iDroid checkout}" && pwd)
mkdir -p "${2:?output dir}"
OUT=$(cd "$2" && pwd)
SRC=${IDROID_GPU_SRC:-$IDROID/work/src}
T=aarch64-unknown-linux-gnu
want() { [ -z "${ONLY:-}" ] || [ "$ONLY" = "$1" ]; }

if [ "$(uname -m)" = aarch64 ]; then
  CC=gcc CXX=g++ STRIP=strip CROSS=
else
  CC=aarch64-linux-gnu-gcc CXX=aarch64-linux-gnu-g++ STRIP=aarch64-linux-gnu-strip CROSS=1
  export CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER=$CC
  export CC_aarch64_unknown_linux_gnu=$CC CXX_aarch64_unknown_linux_gnu=$CXX
  export AR_aarch64_unknown_linux_gnu=aarch64-linux-gnu-ar
fi
mkdir -p "$OUT/bin" "$OUT/gpu/bin" "$OUT/gpu/lib" "$OUT/gpu/include"

if want ikernel; then
  # iDroid's scripts/build.sh, ikernel alone.
  NDK=${ANDROID_NDK:?the Android NDK r29, for ikernel}
  cmake -S "$IDROID" -B "$OUT/.ikernel" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-33 >/dev/null
  cmake --build "$OUT/.ikernel" --target ikernel
  install -m 755 "$OUT/.ikernel/ikernel" "$OUT/bin/ikernel"
  "$NDK"/toolchains/llvm/prebuilt/*/bin/llvm-strip "$OUT/bin/ikernel"
fi

if want fwprep; then
  # Static, with lzfse through cgo; FWPREP_DROP_IMAGES is gpu/patches/idroid.patch's.
  # with-apfs.sh builds it against iDroid's patched go-apfs, as its build-fwprep.sh does. Go's
  # own user and DNS lookups: a static glibc's NSS would load the phone's other glibc.
  (cd "$IDROID/tools/fwprep" &&
    CGO_ENABLED=1 GOOS=linux GOARCH=arm64 CC=$CC ./with-apfs.sh build -trimpath -tags osusergo,netgo \
      -ldflags='-s -w -extldflags=-static' -o "$OUT/bin/fwprep" . 2>&1 |
    grep -v -e "__packed" -e "cdefs.h" -e "lzfse-cgo" || true)
  [ -x "$OUT/bin/fwprep" ]
fi

RVG=$SRC/reims-vgpu
if want rust; then
  (cd "$RVG" &&
    rustup target add --toolchain "$(sed -n 's/^channel *= *"\(.*\)"/\1/p' rust-toolchain.toml)" $T &&
    cargo rustc --release --target $T -p reims-vgpu-c --lib --crate-type cdylib \
      --no-default-features --features vulkan,linux-headless -- -C link-arg=-Wl,-soname,libreims_vgpu.so &&
    cargo build --release --target $T -p reims-vgpu-c -p reims-vgpu-vulkan \
      --no-default-features --features reims-vgpu-c/vulkan --bin reims-vgpu-compile)
  cp "$RVG/target/$T/release/libreims_vgpu_c.so" "$OUT/gpu/lib/libreims_vgpu.so"
  # Beside gpu-host: the library runs it from the executable's directory.
  cp "$RVG/target/$T/release/reims-vgpu-compile" "$OUT/gpu/bin/"
  cp "$RVG/crates/reims-vgpu-c/include/reims_vgpu.h" "$OUT/gpu/include/"
fi

if want gpu-host; then
  $CXX -std=c++17 -O2 -g -Wall -Wextra -Wno-unused-parameter -I "$OUT/gpu/include" \
    -I "$RVG/crates/reims-vgpu-graphics/include" -I "$RVG/guest/kext/src" -I "$IDROID/kernel" \
    "$IDROID/gpu/host/gpu-host.cpp" -o "$OUT/gpu/bin/gpu-host" -L "$OUT/gpu/lib" -lreims_vgpu -ldl -lpthread \
    -Wl,-rpath,'$ORIGIN/../lib:$ORIGIN'
fi

# Meson's cross file for the Mesa builds, in DIR: XFILE names it, empty on an arm64 host.
cross_file() {  # DIR
  XFILE=
  [ -n "$CROSS" ] || return 0
  if [ -n "${ZLIB_SYSROOT:-}" ]; then PCDIR=$ZLIB_SYSROOT/lib/pkgconfig
  else PCDIR=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig; fi
  cat > "$1/cross.txt" <<CROSS
[binaries]
c = 'aarch64-linux-gnu-gcc'
cpp = 'aarch64-linux-gnu-g++'
ar = 'aarch64-linux-gnu-ar'
strip = 'aarch64-linux-gnu-strip'
pkg-config = ['env', 'PKG_CONFIG_LIBDIR=$PCDIR', 'pkg-config']
[host_machine]
system = 'linux'
cpu_family = 'aarch64'
cpu = 'armv8'
endian = 'little'
CROSS
  XFILE="--cross-file $1/cross.txt"
}

if want mesa; then
  M=${MESA_BUILD:-$OUT/.mesa}
  mkdir -p "$M"
  cross_file "$M"
  # No window system: Turnip's headless WSI (mesa.patch) gives metal2vulkan its VK_KHR_surface.
  [ -f "$M/build/build.ninja" ] || meson setup "$M/build" "$SRC/mesa" $XFILE \
    -Dbuildtype=release -Db_ndebug=true -Dplatforms= -Dgallium-drivers= -Dvideo-codecs= \
    -Dvulkan-drivers=freedreno -Dfreedreno-kmds=kgsl -Degl=disabled -Dglx=disabled -Dgles1=disabled \
    -Dgles2=disabled -Dopengl=false -Dzstd=disabled -Dxmlconfig=disabled -Dllvm=disabled \
    -Dexpat=disabled -Dvalgrind=disabled -Dlibunwind=disabled
  ninja -C "$M/build" src/freedreno/vulkan/libvulkan_freedreno.so
  cp "$M/build/src/freedreno/vulkan/libvulkan_freedreno.so" "$OUT/gpu/lib/"
fi

# PanVK for Mali on ARM's kbase driver, from the kbase fork of Mesa (gpu/sources.sh). Its
# shaders are precompiled at build time by mesa_clc, vtn_bindgen2 and panfrost_compile, built
# for the build machine first (LLVM, clang, libclc and SPIRV-LLVM-Translator). Needs arm64
# libdrm too: the system's, else Mesa's libdrm subproject. Without panfrost's Rust parts (they
# want rust and bindgen for the target). MESA_KBASE_ARGS adds meson options.
if want panvk; then
  K=${MESA_KBASE_BUILD:-$OUT/.mesa-kbase}
  KSRC=${MESA_KBASE_SRC:-$SRC/mesa-kbase}
  mkdir -p "$K"
  [ -f "$K/host/build.ninja" ] || meson setup "$K/host" "$KSRC" \
    -Dbuildtype=release -Dplatforms= -Dgallium-drivers= -Dvulkan-drivers=panfrost -Dvideo-codecs= \
    -Dmesa-clc=enabled -Dinstall-mesa-clc=true -Dprecomp-compiler=enabled -Dinstall-precomp-compiler=true \
    -Dallow-fallback-for=libdrm \
    -Degl=disabled -Dglx=disabled -Dgles1=disabled -Dgles2=disabled -Dopengl=false -Dgbm=disabled \
    -Dzstd=disabled -Dxmlconfig=disabled -Dexpat=disabled -Dvalgrind=disabled -Dlibunwind=disabled \
    -Dpanfrost-rust=false
  ninja -C "$K/host" src/compiler/clc/mesa_clc src/compiler/spirv/vtn_bindgen2 \
    src/panfrost/clc/panfrost_compile
  mkdir -p "$K/tools"
  cp "$K/host/src/compiler/clc/mesa_clc" "$K/host/src/compiler/spirv/vtn_bindgen2" \
    "$K/host/src/panfrost/clc/panfrost_compile" "$K/tools/"
  cross_file "$K"
  [ -f "$K/build/build.ninja" ] || PATH="$K/tools:$PATH" meson setup "$K/build" "$KSRC" $XFILE \
    -Dbuildtype=release -Db_ndebug=true -Dplatforms= -Dgallium-drivers= -Dvideo-codecs= \
    -Dvulkan-drivers=panfrost -Dmesa-clc=system -Dprecomp-compiler=system -Dllvm=disabled \
    -Dallow-fallback-for=libdrm \
    -Degl=disabled -Dglx=disabled -Dgles1=disabled -Dgles2=disabled -Dopengl=false -Dgbm=disabled \
    -Dzstd=disabled -Dxmlconfig=disabled -Dexpat=disabled -Dvalgrind=disabled -Dlibunwind=disabled \
    -Dpanfrost-rust=false ${MESA_KBASE_ARGS:-}
  PATH="$K/tools:$PATH" ninja -C "$K/build" src/panfrost/vulkan/libvulkan_panfrost.so
  cp "$K/build/src/panfrost/vulkan/libvulkan_panfrost.so" "$OUT/gpu/lib/"
fi

for f in "$OUT"/gpu/lib/*.so "$OUT"/gpu/bin/*; do [ -f "$f" ] && $STRIP "$f"; done
echo "built into $OUT"
