#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 TheKit <thekit@disroot.org>
#
# Boots iOS (or the iPad's, the watch's, the TV's or the Mac's system) under ikernel on Ubuntu Touch, as
# iDroid's Kernel.boot and GuestFiles.install do.
#   boot.sh [ikernel options]    |   boot.sh stop
#
# Two layouts. The click (iTouch): ITOUCH_APP is the installed click, ITOUCH_DATA the app's
# data (root/, logs, settings). Without them, everything is beside this script (~/idroid).
if [ -n "${ITOUCH_APP:-}" ]; then
  A=$ITOUCH_APP
  D=${ITOUCH_DATA:-${XDG_DATA_HOME:-$HOME/.local/share}/itouch.thekit}
  IKERNEL=$A/bin/ikernel FWPREP=$A/bin/fwprep CAMERAD=$A/bin/ikcamerad ASSETS=$A/share/itouch/assets RUN=$A/share/itouch/ios-run.sh
  GPU=$A/lib/itouch/gpu
else
  A=$(cd "$(dirname "$0")" && pwd)
  D=$A
  IKERNEL=$A/ikernel FWPREP=$A/fwprep CAMERAD=$A/ikcamerad ASSETS=$A/assets RUN=$A/ios-run.sh GPU=$A/gpu
fi
[ -n "${ITOUCH_APP:-}" ] && export ITOUCH_APP
export ITOUCH_DATA=$D
mkdir -p "$D"
cd "$D" || exit 1

# The device the app is (the guide's or Settings' choice, files/device in iDroid); none: the
# iPhone. Each model has its own home, named as Device::dir does (iPhone14,7: iphone14-7).
DEVICE=$(cat device 2>/dev/null)
DEVICE=${DEVICE:-iPhone14,7}
case "$DEVICE" in
  MacBook*) KIND=mac ;;
  Watch*) KIND=watch ;;
  AppleTV*|HomeAccessory*) KIND=tv ;;  # tvOS, a HomeView's too
  *) KIND=ios ;;
esac
export ITOUCH_KIND=$KIND
H=$D/$(printf %s "$DEVICE" | tr 'A-Z,' 'a-z-')
export ITOUCH_HOME=$H
R=$H/root

pids() {
  { pgrep -u "$(id -u)" -f "^$IKERNEL" ; pgrep -u "$(id -u)" -f "^$GPU/bin/gpu-host"; } | sort -u
}
stop() {
  # ikernel ignores SIGTERM: a plain stop would wait out systemd's 90 s, and the pids below
  # miss a system started from another path. The scope holds every process of it.
  systemctl --user kill -s SIGKILL ios-ikernel.scope 2>/dev/null
  systemctl --user stop ios-ikernel.scope 2>/dev/null
  pids | xargs -r kill -9
}
if [ "${1:-}" = stop ]; then stop; exit 0; fi
stop
[ -e "$R/sbin/launchd" ] || { echo "no system in $R" >&2; exit 1; }
mkdir -p "$H" && cd "$H" || exit 1

# iDroid's guest files, as its GuestFiles.install: the speaker's driver and its daemons are
# built for iOS or for macOS, the gamepad plugin for iOS; a watch or a TV takes none.
if [ $KIND = ios ] || [ $KIND = mac ]; then
  SUF=; [ $KIND = mac ] && SUF=-mac
  rm -rf "$R/Library/Audio/Plug-Ins/HAL/iDroidAudio.driver"
  mkdir -p "$R/Library/Audio/Plug-Ins/HAL" "$R/usr/libexec"
  cp -r "$ASSETS/audio$SUF/iDroidAudio.driver" "$R/Library/Audio/Plug-Ins/HAL/"
  cp "$ASSETS/daemons$SUF"/* "$R/usr/libexec/" && chmod 755 "$R"/usr/libexec/idroid-*
  if [ $KIND = ios ] && [ -d "$ASSETS/gamepad" ]; then
    mkdir -p "$R/System/Library/HIDPlugins/ServiceFilters"
    cp -r "$ASSETS/gamepad"/* "$R/System/Library/HIDPlugins/ServiceFilters/"
  fi
fi
# Interrupted boots can otherwise send tvOS's PreBoard into hardware recovery.
[ $KIND = tv ] && rm -f "$R/private/var/mobile/Library/Caches/com.apple.PreBoard/BootCount"
"$FWPREP" job -root "$R" > fwprep-job.log 2>&1 || echo "fwprep job failed"
# The IOKit registry of this fwprep, made again where an older one made it.
"$FWPREP" registry -root "$R" > fwprep-registry.log 2>&1 || echo "fwprep registry failed"

# The phone's cameras, as iDroid's GuestFiles.camera: the provider, the D27 profile made for
# the lenses ikcamerad finds, and their IOKit services. A file no-camera in the data dir: none.
if [ $KIND = ios ] && [ ! -e "$D/no-camera" ] && [ -f "$ASSETS/camera/ISP.mediacapture" ] && [ -x "$CAMERAD" ]; then
  if "$CAMERAD" --caps > camera-capabilities.json 2> fwprep-camera.log && grep -q width camera-capabilities.json; then
    "$FWPREP" camera "$R" "$ASSETS/camera/ISP.mediacapture" camera-capabilities.json >> fwprep-camera.log 2>&1 ||
      echo "fwprep camera failed"
  else
    echo "no camera for iOS (fwprep-camera.log)"
  fi
fi

P="$R/private/var/Managed Preferences/mobile/.GlobalPreferences.plist"
if [ $KIND = ios ] && ! grep -qs CAEnableDeepFramebuffer "$P"; then
  mkdir -p "$(dirname "$P")"
  printf '%s\n' '<?xml version="1.0" encoding="UTF-8"?>' \
    '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">' \
    '<plist version="1.0">' '<dict>' '	<key>CAEnableDeepFramebuffer</key>' '	<false/>' '</dict>' '</plist>' > "$P"
fi

Z=$(timedatectl show -p Timezone --value 2>/dev/null)
if [ $KIND != watch ] && [ -n "$Z" ] && [ -f "$R/usr/share/zoneinfo.default/$Z" ]; then
  mkdir -p "$R/private/var/db/timezone"
  ln -sfn "/var/db/timezone/zoneinfo/$Z" "$R/private/var/db/timezone/localtime"
  # macOS's menu bar reads /etc/localtime, a link of its own.
  [ $KIND = mac ] && ln -sfn "/var/db/timezone/zoneinfo/$Z" "$R/private/etc/localtime"
fi

# The Metal driver the system loads for the GPU's accelerator (iDroid's bundle, one a kind).
B="$ASSETS/gpu-$KIND/reims-graphics.bundle"
[ $KIND = ios ] && B="$ASSETS/reims-graphics.bundle"
if [ $KIND = tv ]; then
  # tvOS's is the watch's, which fwprep changes the platform of.
  "$FWPREP" tv-graphics "$ASSETS/gpu-watch/reims-graphics.bundle" \
    "$R/System/Library/Extensions/reims-graphics.bundle" > fwprep-tv-graphics.log 2>&1 || echo "fwprep tv-graphics failed"
elif [ -d "$B" ]; then
  rm -rf "$R/System/Library/Extensions/reims-graphics.bundle"
  cp -r "$B" "$R/System/Library/Extensions/"
fi

# In a scope of its own with a memory ceiling: past it iOS's daemons get killed and
# restarted by launchd, instead of the whole phone freezing. The scope outlives the app.
CAP="systemd-run --user --scope --collect --unit=ios-ikernel -p MemoryHigh=${IOS_MEM_HIGH:-2500M} -p MemoryMax=${IOS_MEM_MAX:-3500M} -p MemorySwapMax=${IOS_SWAP_MAX:-1500M}"
systemctl --user is-system-running >/dev/null 2>&1 || [ $? -eq 1 ] || CAP=
IKERNEL_ARGS="$*" $CAP setsid "$RUN" > ikernel.log 2>&1 < /dev/null &
echo "booting, pid $!"
