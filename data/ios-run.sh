#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 TheKit <thekit@disroot.org>
#
# Runs inside the ios-ikernel scope (boot.sh): the GPU's host where it takes the device, then
# iOS drawing with it, or on the CPU without it (or with a file no-gpu in the data dir).
# Layouts as boot.sh's: ITOUCH_APP/ITOUCH_DATA (the click), or all beside this script. The
# device's root, logs and sockets are in its home, ITOUCH_HOME (boot.sh's).
if [ -n "${ITOUCH_APP:-}" ]; then
  A=$ITOUCH_APP
  D=${ITOUCH_DATA:?}
  IKERNEL=$A/bin/ikernel IKBATTERY=$A/bin/ikbattery IKDNS=$A/bin/ikdnsproxyd IKCAMERAD=$A/bin/ikcamerad GPU=$A/lib/itouch/gpu
else
  A=$(cd "$(dirname "$0")" && pwd)
  D=$A
  IKERNEL=$A/ikernel IKBATTERY=$A/ikbattery IKDNS=$A/ikdnsproxyd IKCAMERAD=$A/ikcamerad GPU=$A/gpu
fi
H=${ITOUCH_HOME:-$D}
cd "$H" || exit 1
SOCK=@ios-ikernel.gpu
KIND=${ITOUCH_KIND:-ios}
set --
# The Mac draws a landscape panel the size of this screen (Ios::macPanel), gpu-host likewise.
MODE=
if [ "$KIND" = mac ]; then
  PANEL=${ITOUCH_MAC_PANEL:-1920x1080@416}
  MODE="--mode ${PANEL%@*}"
elif [ "$KIND" != watch ]; then
  # The panel of the identity fwprep wrote (none where it is the iPhone's, gpu-host's default).
  MODE=$(sed -n 's/^panel_width=\([0-9][0-9]*\).*/w \1/p; s/^panel_height=\([0-9][0-9]*\).*/h \1/p' \
    "$H/root/System/Library/Caches/idroid/identity" 2>/dev/null |
    awk '{ v[$1] = $2 } END { if (v["w"] > 0 && v["h"] > 0) print "--mode " v["w"] "x" v["h"] }')
fi
# The cameras (ikcamerad.c), where boot.sh installed the provider. ikernel hides the camera from
# iOS unless cameracaptured draws on the GPU (its preview graph is Metal).
CAMERA=
[ -x "$IKCAMERAD" ] && [ ! -e "$D/no-camera" ] && [ -f "$H/root/System/Library/MediaCapture/ISP.mediacapture" ] && CAMERA=1
# The Vulkan driver: Turnip on Adreno (KGSL), PanVK on Mali (ARM's kbase driver); none, the CPU.
VKDRV=
if [ -e /dev/kgsl-3d0 ]; then
  VKDRV=freedreno
elif [ -e /dev/mali0 ] && [ -f "$GPU/lib/libvulkan_panfrost.so" ]; then
  VKDRV=panfrost
  # PanVK calls the G615's generation (v11) untested and wants this to run there.
  export PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1
fi
if [ ! -e "$D/no-gpu" ] && [ -n "$VKDRV" ] && [ -x "$GPU/bin/gpu-host" ]; then
  mkdir -p gpu/tmp
  # Shaders another build's libreims_vgpu.so translated go (iDroid's Gpu.invalidateStaleCache);
  # the driver's own pipeline caches stay, checked as they load.
  CACHE=${XDG_CACHE_HOME:-$HOME/.cache}/reims-vgpu-rt
  BUILD=$(cksum < "$GPU/lib/libreims_vgpu.so")
  if [ "$(cat "$D/gpu-cache-build" 2>/dev/null)" != "$BUILD" ]; then
    [ ! -d "$CACHE" ] || find "$CACHE" -mindepth 1 -maxdepth 1 ! -name 'pipelines-*' -exec rm -rf {} +
    echo "$BUILD" > "$D/gpu-cache-build"
  fi
  # The ICD names the driver by absolute path, which moves with every click version.
  ICD=$H/gpu/${VKDRV}_icd.json
  printf '{"file_format_version": "1.0.0", "ICD": {"library_path": "%s", "api_version": "1.4.335"}}\n' \
    "$GPU/lib/libvulkan_$VKDRV.so" > "$ICD"
  # The display: the library's window swapchain over ikpanel's buffers (VK_LAYER_UT_ikdisplay);
  # without ikpanel the panel link carries the pictures as before.
  DISPLAY_ARGS=
  if [ -f "$GPU/layer/libVkLayer_ikdisplay.so" ] && [ ! -e "$D/no-zero-copy" ]; then
    DISPLAY_ARGS="--display layer"
    export VK_ADD_LAYER_PATH="$GPU/layer" VK_INSTANCE_LAYERS=VK_LAYER_UT_ikdisplay \
      IKDISPLAY_LAYER_SO="$GPU/layer/libVkLayer_ikdisplay.so"
  fi
  env LD_LIBRARY_PATH="$GPU/lib" VK_ICD_FILENAMES="$ICD" VK_DRIVER_FILES="$ICD" TU_DEBUG=noubwc \
    TMPDIR="$H/gpu/tmp" "$GPU/bin/gpu-host" -v $DISPLAY_ARGS $MODE "$SOCK" > gpu-host.log 2>&1 &
  G=$!
  i=0
  while [ $i -lt 150 ] && kill -0 $G 2>/dev/null && ! grep -q "listening on" gpu-host.log; do
    sleep 0.1; i=$((i + 1))
  done
  if grep -q "listening on" gpu-host.log; then
    # What iDroid's Gpu.addRenderingEnvironment gives a GPU boot with Mesa's drivers (the Mac
    # keeps its precompiled pipelines; iOS clamps vibrancy for the 8-bit framebuffer).
    set -- --gpu "$SOCK" --system-env RB_DISABLE_GPU=1 --system-env CA_DISABLE_COMPUTE_BLUR=1 \
      --system-env CA_DISABLE_BACKDROP_COMPUTE=1 --system-env CA_DISABLE_COMPUTE_COPY_BASE_MIP=1 \
      --system-env CA_DISABLE_COMPUTE_DOWNSAMPLE_BLUR=1
    [ "$KIND" = mac ] || set -- "$@" --system-env CA_DISABLE_PRECOMPILED_PIPELINES=1 \
      --system-env CA_DISABLE_COMPRESSED_CG_IMAGES=1
    [ "$KIND" = ios ] && set -- "$@" --system-env CA_VIBRANT_CLAMP_LIMIT=1
    [ -n "$CAMERA" ] || set -- "$@" --gpu-not cameracaptured
    echo "ios-run: drawing on the GPU"
  else
    kill $G 2>/dev/null
    echo "ios-run: no GPU host (gpu-host.log), drawing on the CPU"
  fi
fi
# On the CPU iOS's backboardd can abort going Home without this (iDroid's Kernel.boot).
[ $# -eq 0 ] && [ "$KIND" = ios ] && set -- --system-env CA_DISABLE_ASYNCHRONOUS=1
[ "$KIND" = mac ] && set -- --panel "$PANEL" --touch-rotate 0 "$@"
unset VK_ADD_LAYER_PATH VK_INSTANCE_LAYERS IKDISPLAY_LAYER_SO PAN_I_WANT_A_BROKEN_VULKAN_DRIVER
# The phone's battery for iOS's powerd (sysfs, ikbattery.c); it connects once ikernel listens.
if [ -x "$IKBATTERY" ]; then
  rm -f "$H/battery.sock"
  "$IKBATTERY" "$H/battery.sock" &
  set -- --battery-socket "$H/battery.sock" "$@"
fi
# Name lookups (ikernel's resolve4 speaks netd's dnsproxyd protocol) through UT's resolver.
if [ -x "$IKDNS" ]; then
  rm -f "$H/dns.sock"
  "$IKDNS" "$H/dns.sock" > "$H/dns.log" 2>&1 &
  set -- --dns-socket "$H/dns.sock" "$@"
fi
# ikernel connects the guest's capture service to camera.sock beside the root.
if [ -n "$CAMERA" ]; then
  "$IKCAMERAD" "$H/camera.sock" > "$H/camera.log" 2>&1 &
fi
exec "$IKERNEL" --root "$H/root" "$@" $IKERNEL_ARGS /sbin/launchd
