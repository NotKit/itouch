#!/bin/sh
# Runs inside the ios-ikernel scope (boot.sh): the GPU's host where it takes the device, then
# iOS drawing with it, or on the CPU without it (or with a file no-gpu here).
cd "$(dirname "$0")"
H=$(pwd)
SOCK=@ios-ikernel.gpu
set --
if [ ! -e no-gpu ] && [ -x gpu/bin/gpu-host ]; then
  mkdir -p gpu/tmp
  ICD=$H/gpu/lib/freedreno_icd.json
  # The display: the library's window swapchain over ikpanel's buffers (VK_LAYER_UT_ikdisplay);
  # without ikpanel the panel link carries the pictures as before.
  DISPLAY_ARGS=
  if [ -f gpu/layer/libVkLayer_ikdisplay.so ] && [ ! -e no-zero-copy ]; then
    DISPLAY_ARGS="--display layer"
    export VK_ADD_LAYER_PATH="$H/gpu/layer" VK_INSTANCE_LAYERS=VK_LAYER_UT_ikdisplay \
      IKDISPLAY_LAYER_SO="$H/gpu/layer/libVkLayer_ikdisplay.so" IKDISPLAY_STATS=1
  fi
  env LD_LIBRARY_PATH="$H/gpu/lib" VK_ICD_FILENAMES="$ICD" VK_DRIVER_FILES="$ICD" TU_DEBUG=noubwc \
    TMPDIR="$H/gpu/tmp" gpu/bin/gpu-host -v $DISPLAY_ARGS "$SOCK" > gpu-host.log 2>&1 &
  G=$!
  i=0
  while [ $i -lt 150 ] && kill -0 $G 2>/dev/null && ! grep -q "listening on" gpu-host.log; do
    sleep 0.1; i=$((i + 1))
  done
  if grep -q "listening on" gpu-host.log; then
    # What iDroid's Gpu.options gives a GPU boot.
    set -- --gpu "$SOCK" --gpu-not cameracaptured \
      --guest-env CA_DISABLE_PRECOMPILED_PIPELINES=1 --guest-env CA_DISABLE_COMPRESSED_CG_IMAGES=1 \
      --guest-env RB_DISABLE_GPU=1 --guest-env CA_DISABLE_COMPUTE_BLUR=1 \
      --guest-env CA_DISABLE_BACKDROP_COMPUTE=1
    echo "ios-run: drawing on the GPU"
  else
    kill $G 2>/dev/null
    echo "ios-run: no GPU host (gpu-host.log), drawing on the CPU"
  fi
fi
[ $# -eq 0 ] && set -- --guest-env CA_DISABLE_ASYNCHRONOUS=1
unset VK_ADD_LAYER_PATH VK_INSTANCE_LAYERS IKDISPLAY_LAYER_SO IKDISPLAY_STATS
# Name lookups (ikernel's resolve4 speaks netd's dnsproxyd protocol) through UT's resolver.
if [ -x "$H/ikdnsproxyd" ]; then
  rm -f "$H/dns.sock"
  "$H/ikdnsproxyd" "$H/dns.sock" > "$H/dns.log" 2>&1 &
  set -- --dns-socket "$H/dns.sock" "$@"
fi
# The phone's battery for iOS's powerd (sysfs, ikbattery.c); it connects once ikernel listens.
if [ -x "$H/ikbattery" ]; then
  rm -f "$H/battery.sock"
  "$H/ikbattery" "$H/battery.sock" &
  set -- --battery-socket "$H/battery.sock" "$@"
fi
exec "$H/ikernel" --root "$H/root" "$@" $IKERNEL_ARGS /sbin/launchd
