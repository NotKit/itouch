#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 TheKit <thekit@disroot.org>
#
# Takes from iDroid's beta APK what cannot be built off a Mac: the guest's pieces (the
# audio driver, iDroid's daemons, the camera provider, the gamepad plugin, the Metal bundle the
# system loads for the GPU, each for iOS and for macOS, and the watch's bundle, which
# tvOS's is made of; Apple-toolchain
# builds, ad-hoc signed). ikernel is built (gpu/build.sh); FETCH_IKERNEL=1 takes the APK's.
# REV is the iDroid commit in gpu/sources.sh: its reims-graphics bundle speaks the wire version of
# the reims-vgpu that commit pins. iDroid replaces its beta APK with each change to its main, so
# the one of REV is kept as a release of ours, idroid-REV.
#
#   gpu/fetch-idroid.sh OUT         (IDROID_APK=FILE: an APK already downloaded)
set -eu
REV=6e72b03
URL=https://github.com/NotKit/itouch/releases/download/idroid-$REV/iDroid-beta-$REV.apk
SHA256=06638301cc63a10d371177adba48e38f8eeaf08781c5969fd8f3f90c7a6a0f39
mkdir -p "${1:?output dir}"
OUT=$(cd "$1" && pwd)
APK=${IDROID_APK:-$OUT/.iDroid-$REV.apk}
[ -f "$APK" ] || curl -fL --retry 3 -o "$APK" "$URL"
echo "$SHA256  $APK" | sha256sum -c - >/dev/null || { echo "$APK: not iDroid $REV's APK" >&2; exit 1; }
X=$(mktemp -d)
trap 'rm -rf "$X"' EXIT
unzip -q "$APK" 'lib/arm64-v8a/libikernel.so' 'assets/audio/*' 'assets/audio-mac/*' 'assets/daemons/*' \
  'assets/daemons-mac/*' 'assets/camera/*' 'assets/gamepad/*' 'assets/gpu/*' 'assets/gpu-mac/*' 'assets/gpu-watch/*' -d "$X"
mkdir -p "$OUT/bin" "$OUT/assets"
[ -n "${FETCH_IKERNEL:-}" ] && install -m 755 "$X/lib/arm64-v8a/libikernel.so" "$OUT/bin/ikernel"
rm -rf "$OUT"/assets/audio* "$OUT"/assets/daemons* "$OUT"/assets/camera "$OUT"/assets/gamepad "$OUT"/assets/reims-graphics.bundle "$OUT"/assets/gpu-*
cp -r "$X"/assets/audio "$X"/assets/audio-mac "$X"/assets/daemons "$X"/assets/daemons-mac "$X"/assets/camera \
  "$X"/assets/gamepad "$OUT/assets/"
cp -r "$X/assets/gpu/reims-graphics.bundle" "$OUT/assets/"
mkdir -p "$OUT/assets/gpu-mac" "$OUT/assets/gpu-watch"
cp -r "$X/assets/gpu-mac/reims-graphics.bundle" "$OUT/assets/gpu-mac/"
cp -r "$X/assets/gpu-watch/reims-graphics.bundle" "$OUT/assets/gpu-watch/"
chmod 755 "$OUT"/assets/daemons*/*
echo "iDroid $REV's guest assets in $OUT"
