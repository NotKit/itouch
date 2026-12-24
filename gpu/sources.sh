#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 TheKit <thekit@disroot.org>
#
# Sets up what gpu/build.sh builds from: iDroid at the commit our patches are against, with
# gpu/patches/idroid.patch (gpu-host without Android's display, fwprep FWPREP_DROP_IMAGES)
# and ikernel-dns-socket.patch (ikernel --dns-socket: netd's protocol off /dev/socket), then iDroid's own scripts/gpu-sources.sh (reims-vgpu, metal2vulkan, mesa at their pinned
# commits with iDroid's patches), then our reims-vgpu.patch (linux-headless window, the copy
# notice on Linux), mesa.patch (Turnip's headless WSI) and metal2vulkan.patch (tessellation where
# the GPU has it: PanVK lacks it; 2x MSAA made at 4x on Mali, which has no 2x). Last, the kbase
# fork of Mesa for PanVK
# on Mali (work/src/mesa-kbase).
#
#   gpu/sources.sh DIR      DIR: where iDroid goes (made if missing; an existing one is kept)
set -eu
IDROID_REPO=https://github.com/tiann/iDroid
IDROID_REV=6e72b03ac9772cc225ad05ea156bbb59d97615f8  # main, after v0.12.0
MESA_KBASE_REPO=https://gitlab.com/NotKit/mesa.git
MESA_KBASE_REV=2f7b10318d3da5338e1ab7b8a32cade83a17d566  # kbase-csf-idroid
P=$(cd "$(dirname "$0")" && pwd)/patches
D=${1:?iDroid checkout dir}

if [ ! -d "$D/.git" ]; then
  mkdir -p "$D"
  git -C "$D" init -q
  git -C "$D" remote add origin "$IDROID_REPO"
  git -C "$D" fetch -q --depth 1 origin "$IDROID_REV"
  git -C "$D" checkout -q --detach FETCH_HEAD
fi
[ "$(git -C "$D" rev-parse HEAD)" = "$IDROID_REV" ] || { echo "$D is not at $IDROID_REV" >&2; exit 1; }
# Each patch once: a reverse check that passes means it is in already.
apply() {  # DIR PATCH
  if git -C "$1" apply --reverse --check "$2" 2>/dev/null; then return; fi
  git -C "$1" apply --whitespace=nowarn "$2"
}
apply "$D" "$P/idroid.patch"
apply "$D" "$P/ikernel-dns-socket.patch"
bash "$D/scripts/gpu-sources.sh" >/dev/null || true  # it reports our changes on top as a mismatch
for s in reims-vgpu metal2vulkan mesa; do
  [ -d "$D/work/src/$s/.git" ] || { echo "gpu-sources.sh did not fetch $s" >&2; exit 1; }
done
apply "$D/work/src/reims-vgpu" "$P/reims-vgpu.patch"
apply "$D/work/src/mesa" "$P/mesa.patch"
apply "$D/work/src/metal2vulkan" "$P/metal2vulkan.patch"
K=$D/work/src/mesa-kbase
if [ ! -d "$K/.git" ]; then
  git -C "$D" init -q "$K"
  git -C "$K" remote add origin "$MESA_KBASE_REPO"
fi
if [ "$(git -C "$K" rev-parse -q --verify HEAD || true)" != "$MESA_KBASE_REV" ]; then
  git -C "$K" fetch -q --depth 1 origin "$MESA_KBASE_REV"
  git -C "$K" checkout -q --detach FETCH_HEAD
fi
echo "iDroid sources with the UT patches in $D"
