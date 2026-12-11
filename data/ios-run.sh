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
  env LD_LIBRARY_PATH="$H/gpu/lib" VK_ICD_FILENAMES="$ICD" VK_DRIVER_FILES="$ICD" TU_DEBUG=noubwc \
    TMPDIR="$H/gpu/tmp" gpu/bin/gpu-host -v "$SOCK" > gpu-host.log 2>&1 &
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
exec "$H/ikernel" --root "$H/root" "$@" $IKERNEL_ARGS /sbin/launchd
