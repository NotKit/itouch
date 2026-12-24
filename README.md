# iTouch

iOS on an Ubuntu Touch phone, with iDroid's `ikernel` ([tiann/iDroid](https://github.com/tiann/iDroid)):
every iOS process is a Linux process, without an emulator and without Waydroid. iTouch is the
app around it, a click package. It has iDroid's setup guide (checks, device choice, the firmware
from Apple's servers, `fwprep`), a full-screen window onto iOS (`ikpanel`: touch, keys, sound,
zero-copy GPU frames) and the settings.

Hold three fingers on the screen for the menu (restart, stop, settings, close the window).

## Install (testers)

Take the `.click` from [Releases](https://github.com/NotKit/itouch/releases): a `vX.Y.Z` release,
or one of the last three test builds of `main` (`build-N`, prereleases). Copy it to the phone and
install it:

    pkcon install-local --allow-untrusted itouch.thekit_*_arm64.click

The guide checks the phone, asks which device to be (iPhone 14, iPad mini 6, MacBook Air M1,
Apple Watch Series 9, Apple TV 4K or Apple HomeView, as in iDroid) and then downloads that firmware: ~10.8 GB for the iPhone or
iPad build with ~34 GB free, ~13.7 GB for macOS with ~42 GB free, 5 GB for tvOS with ~21 GB, 7.4 GB for the HomeView with ~24 GB (each image is deleted once
unpacked). Unpacking takes about ten minutes, and the first boot several more.

macOS (an experiment, as in iDroid) draws a landscape desktop the size of the screen; on a phone
held upright the window shows it turned a quarter clockwise. Touches work as a touchscreen, a
hardware keyboard's keys and a scroll wheel go through as well.

The Apple TV and the HomeView are experiments of iDroid's, without sound. On the TV the screen is
the remote: swipe to move, tap to select, tap with two fingers for Back, hold for the TV button;
arrows, Enter, Escape, Home and Space do the same on a keyboard. The HomeView takes touches.

Each device keeps its own system. Settings lists them: tap one to switch to it (the running one
powers off and the other boots, or downloads its firmware first if it has none), or, for the
device the app is now, to restart, power off or delete it.
On the iPhone or the iPad, Settings also installs apps: "Install IPA" picks `.ipa` or `.tipa` files
through Content Hub (from the File Manager, say), and the history shows each one's progress until
iOS has registered it. An IPA chosen while iOS is not running is installed at its next start.

Requirements: arm64 with LSE atomics, Linux 5.13+ where the processor has pointer authentication (any kernel from 5.4 without it; below 5.10 is untested), 8 GB
of RAM recommended. iOS draws on the GPU only with an Adreno (`/dev/kgsl-3d0`, Turnip);
otherwise it draws on the processor, slowly. Tested on a OnePlus 11 (UT 26.04).

### AppArmor: unconfined

`ikernel` traps iOS's system calls with seccomp, maps memfd arenas, drives `/dev/kgsl-3d0`, and
runs iOS in a `systemd-run --user` scope with a memory cap, so that iOS outlives the window. None
of this fits a confined profile, so the click uses the `unconfined` template. The OpenStore's
review rejects that (`clickable build --skip-review`), so testers install the click by hand as
above.

## What runs

| Piece | From | Where in the click |
|---|---|---|
| `ikernel` | iDroid at the commit in `gpu/sources.sh`, with `gpu/patches/ikernel-dns-socket.patch`, built with NDK r29 (a static binary) | `bin/` |
| `fwprep` | iDroid `tools/fwprep`, with `FWPREP_DROP_IMAGES` (`gpu/patches/idroid.patch`), static | `bin/` |
| `gpu-host`, `reims-vgpu-compile`, `libreims_vgpu.so` | iDroid's `gpu/host` and reims-vgpu, with `gpu/patches/{idroid,reims-vgpu}.patch` | `lib/itouch/gpu/` |
| `libvulkan_freedreno.so` | Mesa Turnip (KGSL), with headless WSI (`gpu/patches/mesa.patch`) | `lib/itouch/gpu/lib/` |
| `libvulkan.so.1` | the Khronos loader from Ubuntu 24.04 (UT's own is libhybris') | `lib/itouch/gpu/lib/` |
| `VK_LAYER_UT_ikdisplay` | `gpu/display-layer`: gpu-host's swapchain over ikpanel's gralloc buffers | `lib/itouch/gpu/layer/` |
| `ikbattery` | `helpers/`: sysfs to ikernel's battery link | `bin/` |
| `ikdnsproxyd` | `helpers/`: netd's DNS protocol, answered by UT's resolver (`--dns-socket`) | `bin/` |
| `ikcamerad` | `helpers/`: the phone's cameras over Android's Camera2 NDK (libhybris), as iDroid's camera link | `bin/` |
| audio driver, iDroid's daemons, the camera provider (`ISP.mediacapture`), the gamepad plugin, `reims-graphics.bundle` (iOS, macOS and watchOS builds) | iDroid's beta APK of the commit in `gpu/sources.sh` (Apple-toolchain builds, `gpu/fetch-idroid.sh`) | `share/itouch/assets/` |
| `boot.sh`, `ios-run.sh` | `data/` | `share/itouch/` |
| `libminizip.so.1`, `libplist-2.0.so.4` | Ubuntu 24.04's (IPA archives and their `Info.plist`) | `lib/` |

Everything iTouch writes goes to `~/.local/share/itouch.thekit`. That covers the settings files
(`no-gpu`, `no-zero-copy`, `no-camera`, `device`), `ikpanel.log`, and each device's home with its `root/`,
`firmware/` and logs (`ikernel.log`, `gpu-host.log`, `fwprep.log`, `dns.log`, `camera.log`), named after its
model: `iphone14-7/`, `ipad14-1/`, `macbookair10-1/`, `watch7-1/`,
`appletv14-1/`, `homeaccessory17-1/`. (iDroid keeps the iPhone's in
its top directory; a dir per model leaves room for more of each kind.) A system installed before
devices had homes moves into its own at the next start.

The scripts also run from a plain directory (the older `~/idroid` layout), with everything
beside them, when `ITOUCH_APP` is unset.

## Licenses

iTouch is GPL-3.0-or-later (`LICENSE`). Bundled:

- iDroid (ikernel, fwprep, gpu-host, its guest assets): GPL-3.0-or-later. Their source is iDroid's
  repository at the pinned commit plus `gpu/patches`.
- reims-vgpu and metal2vulkan: GPL-2.0-or-later OR LGPL-3.0-or-later.
- Mesa (Turnip): MIT. Vulkan-Loader: Apache-2.0.

The iOS firmware is Apple's and is not part of the click. The app downloads it from Apple's
servers to the phone, as iDroid's Android app does.

## Build

CI: `.github/workflows/click.yml`. Locally (x86_64 host with `aarch64-linux-gnu-g++`, rustup, Go
1.26, meson >= 1.7, ninja, the NDK r29, clickable):

    gpu/sources.sh ../iDroid-src                 # iDroid + GPU sources at their commits, patched
    ANDROID_NDK=... gpu/build.sh ../iDroid-src prebuilt
    gpu/fetch-idroid.sh prebuilt
    clickable build --arch arm64 --skip-review

Patches against the pinned upstreams are in `gpu/patches/`. Rebuild them from a working tree
with `git diff --full-index`. For reims-vgpu, diff on top of iDroid's own
`gpu/patches/reims-vgpu.patch`.

Checks off the phone: `ITOUCH_SCREENSHOT=out.png IKPANEL_WINDOWED=1 QT_QPA_PLATFORM=offscreen
QT_QUICK_BACKEND=software build/ikpanel` saves the window after 3 s.
