# ikpanel

A Lomiri app that shows iOS running under iDroid's `ikernel` on the same Ubuntu Touch phone.
It is a client of ikernel's panel link (frames in, touches and keys out, `127.0.0.1:27042`)
and audio link (`:27043`, played through PulseAudio). It can start and stop the system with
`~/idroid/boot.sh` (`$IKPANEL_BOOT`).

Hold three fingers on the screen for the menu (restart, stop iOS, close the window).

## Build (arm64, Qt 5.15)

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build

## Install on the phone

    ~/ikpanel/{ikpanel,ikpanel.sh,ikpanel.png}
    ~/.local/share/applications/ikpanel.desktop   (data/ikpanel.desktop)
    ~/idroid/boot.sh                             (data/boot.sh)

`data/ipswget.py` fetches the firmware's members from Apple by HTTP range; `fwprep install`
(iDroid's tools/fwprep, built for linux/arm64) makes the root in `~/idroid/root`.
