#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 TheKit <thekit@disroot.org>
#
# Takes from iDroid's release APK what cannot be built off a Mac: the guest's pieces (the
# audio driver, iDroid's daemons, the Metal bundle iOS loads for the GPU; Apple-toolchain
# builds, ad-hoc signed). ikernel is built (gpu/build.sh); FETCH_IKERNEL=1 takes the APK's.
# The reims-graphics bundle speaks wire version 3, which the reims-vgpu commit in
# gpu/sources.sh matches.
#
#   gpu/fetch-idroid.sh OUT         (IDROID_APK=FILE: an APK already downloaded)
set -eu
VERSION=v0.4
URL=https://github.com/tiann/iDroid/releases/download/$VERSION/iDroid-$VERSION.apk
SHA256=97b92b83d5e005abaaf82fc82d21cccb77fa3340f2cdf9d8c10118683c21f679
mkdir -p "${1:?output dir}"
OUT=$(cd "$1" && pwd)
APK=${IDROID_APK:-$OUT/.iDroid-$VERSION.apk}
[ -f "$APK" ] || curl -fL --retry 3 -o "$APK" "$URL"
echo "$SHA256  $APK" | sha256sum -c - >/dev/null || { echo "$APK: not iDroid $VERSION's APK" >&2; exit 1; }
X=$(mktemp -d)
trap 'rm -rf "$X"' EXIT
unzip -q "$APK" 'lib/arm64-v8a/libikernel.so' 'assets/audio/*' 'assets/daemons/*' 'assets/gpu/*' -d "$X"
mkdir -p "$OUT/bin" "$OUT/assets"
[ -n "${FETCH_IKERNEL:-}" ] && install -m 755 "$X/lib/arm64-v8a/libikernel.so" "$OUT/bin/ikernel"
rm -rf "$OUT/assets/audio" "$OUT/assets/daemons" "$OUT/assets/reims-graphics.bundle"
cp -r "$X/assets/audio" "$X/assets/daemons" "$OUT/assets/"
cp -r "$X/assets/gpu/reims-graphics.bundle" "$OUT/assets/"
chmod 755 "$OUT"/assets/daemons/*
echo "iDroid $VERSION's guest assets in $OUT"
