#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 TheKit <thekit@disroot.org>
# iTouch's entry: Lomiri starts it in the click's directory. Logs go to the app's data dir.
A=$(cd "$(dirname "$0")" && pwd)
D=${XDG_DATA_HOME:-$HOME/.local/share}/itouch.thekit
mkdir -p "$D"
exec >> "$D/ikpanel.log" 2>&1
echo "=== $(date '+%F %T') iTouch"
export ITOUCH_APP=$A ITOUCH_DATA=$D
export GLIBC_TUNABLES=glibc.rtld.optional_static_tls=4096  # libhybris EGL on 24.04+
exec "$A/bin/ikpanel" "$@"
