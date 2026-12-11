#!/bin/sh
# Boot iOS under ikernel on UT, as the app's Kernel.boot/GuestFiles.install do.
#   idroid-boot.sh [ikernel options]    |   idroid-boot.sh stop
cd "$(dirname "$0")"
H=$(pwd)
R=$H/root
pids() { for p in $(pgrep -x ikernel; pgrep -u "$(id -u)" -f "^$H/ikernel"; pgrep -u "$(id -u)" -f "^gpu/bin/gpu-host"); do echo $p; done | sort -u; }
stop() {
  systemctl --user stop ios-ikernel.scope 2>/dev/null
  pids | xargs -r kill -9
}
if [ "$1" = stop ]; then stop; exit 0; fi
stop

mkdir -p "$R/Library/Audio/Plug-Ins/HAL" "$R/usr/libexec"
cp -r assets/audio/iDroidAudio.driver "$R/Library/Audio/Plug-Ins/HAL/"
cp assets/daemons/* "$R/usr/libexec/" && chmod 755 "$R"/usr/libexec/idroid-*
./fwprep job -root "$R" > fwprep-job.log 2>&1 || echo "fwprep job failed"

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
if [ -d assets/reims-graphics.bundle ]; then
  rm -rf "$R/System/Library/Extensions/reims-graphics.bundle"
  cp -r assets/reims-graphics.bundle "$R/System/Library/Extensions/"
fi

# In a scope of its own with a memory ceiling: past it iOS's daemons get killed and
# restarted by launchd, instead of the whole phone freezing.
CAP="systemd-run --user --scope --collect --unit=ios-ikernel -p MemoryHigh=${IOS_MEM_HIGH:-2500M} -p MemoryMax=${IOS_MEM_MAX:-3500M} -p MemorySwapMax=${IOS_SWAP_MAX:-1500M}"
systemctl --user is-system-running >/dev/null 2>&1 || [ $? -eq 1 ] || CAP=
IKERNEL_ARGS="$*" $CAP setsid "$H/ios-run.sh" > ikernel.log 2>&1 < /dev/null &
echo "booting, pid $!"
