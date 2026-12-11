#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 TheKit <thekit@disroot.org>
#
# Boots iOS under ikernel on Ubuntu Touch, as iDroid's Kernel.boot and GuestFiles.install do.
#   boot.sh [ikernel options]    |   boot.sh stop
#
# Two layouts. The click (iTouch): ITOUCH_APP is the installed click, ITOUCH_DATA the app's
# data (root/, logs, settings). Without them, everything is beside this script (~/idroid).
if [ -n "${ITOUCH_APP:-}" ]; then
  A=$ITOUCH_APP
  D=${ITOUCH_DATA:-${XDG_DATA_HOME:-$HOME/.local/share}/itouch.thekit}
  IKERNEL=$A/bin/ikernel FWPREP=$A/bin/fwprep ASSETS=$A/share/itouch/assets RUN=$A/share/itouch/ios-run.sh
  GPU=$A/lib/itouch/gpu
else
  A=$(cd "$(dirname "$0")" && pwd)
  D=$A
  IKERNEL=$A/ikernel FWPREP=$A/fwprep ASSETS=$A/assets RUN=$A/ios-run.sh GPU=$A/gpu
fi
[ -n "${ITOUCH_APP:-}" ] && export ITOUCH_APP
export ITOUCH_DATA=$D
mkdir -p "$D"
cd "$D" || exit 1
R=$D/root

pids() {
  { pgrep -u "$(id -u)" -f "^$IKERNEL" ; pgrep -u "$(id -u)" -f "^$GPU/bin/gpu-host"; } | sort -u
}
stop() {
  systemctl --user stop ios-ikernel.scope 2>/dev/null
  pids | xargs -r kill -9
}
if [ "${1:-}" = stop ]; then stop; exit 0; fi
stop
[ -e "$R/sbin/launchd" ] || { echo "no system in $R" >&2; exit 1; }

mkdir -p "$R/Library/Audio/Plug-Ins/HAL" "$R/usr/libexec"
cp -r "$ASSETS/audio/iDroidAudio.driver" "$R/Library/Audio/Plug-Ins/HAL/"
cp "$ASSETS"/daemons/* "$R/usr/libexec/" && chmod 755 "$R"/usr/libexec/idroid-*
"$FWPREP" job -root "$R" > fwprep-job.log 2>&1 || echo "fwprep job failed"

P="$R/private/var/Managed Preferences/mobile/.GlobalPreferences.plist"
if ! grep -qs CAEnableDeepFramebuffer "$P"; then
  mkdir -p "$(dirname "$P")"
  printf '%s\n' '<?xml version="1.0" encoding="UTF-8"?>' \
    '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">' \
    '<plist version="1.0">' '<dict>' '	<key>CAEnableDeepFramebuffer</key>' '	<false/>' '</dict>' '</plist>' > "$P"
fi

Z=$(timedatectl show -p Timezone --value 2>/dev/null)
if [ -n "$Z" ] && [ -f "$R/usr/share/zoneinfo.default/$Z" ]; then
  mkdir -p "$R/private/var/db/timezone"
  ln -sfn "/var/db/timezone/zoneinfo/$Z" "$R/private/var/db/timezone/localtime"
fi

# The Metal driver iOS loads for the GPU's accelerator (iDroid's bundle).
if [ -d "$ASSETS/reims-graphics.bundle" ]; then
  rm -rf "$R/System/Library/Extensions/reims-graphics.bundle"
  cp -r "$ASSETS/reims-graphics.bundle" "$R/System/Library/Extensions/"
fi

# In a scope of its own with a memory ceiling: past it iOS's daemons get killed and
# restarted by launchd, instead of the whole phone freezing. The scope outlives the app.
CAP="systemd-run --user --scope --collect --unit=ios-ikernel -p MemoryHigh=${IOS_MEM_HIGH:-2500M} -p MemoryMax=${IOS_MEM_MAX:-3500M} -p MemorySwapMax=${IOS_SWAP_MAX:-1500M}"
systemctl --user is-system-running >/dev/null 2>&1 || [ $? -eq 1 ] || CAP=
IKERNEL_ARGS="$*" $CAP setsid "$RUN" > ikernel.log 2>&1 < /dev/null &
echo "booting, pid $!"
