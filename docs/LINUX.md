# Linux build

To play without the build tools, use the setup AppImage (README, "Steam Deck and beginners"). This page is for
building from the source code.

One command does all of it, from your rip folder or disc image (it checks the
dependencies and says what to install):

```bash
scripts/linux-setup.sh ~/SSXOnTour    # or: scripts/linux-setup.sh ssxot.iso
```

By hand (the README says what `game/` must hold):

```bash
scripts/setup.sh                          # the toolkit at the pinned version, with the patch
mkdir -p game && cp ~/SSXOnTour/default.xbe game/ && ln -s ~/SSXOnTour/data game/data
scripts/regen.sh                          # lifts game/default.xbe (~5 min)
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build-linux && tools/play.sh       # keyboard = player 1, logs in play_std*.txt
build-linux/launcher                      # or: the settings window, then Play
```

`build-linux/launcher` (src/launcher/launcher_sdl.c, SDL2 + SDL2_ttf +
fontconfig; skipped by CMake when those are missing) is the Windows launcher's
counterpart. It uses the same `launcher.ini` next to it and the same `RECOMP_*` hand-off, but shows only the
settings this game honours (resolution, aspect ratio, anti-aliasing, texture filtering, fullscreen, HUD position,
CRT, Ink & Color, intro movies, log detail, mods). "Auto" resolution comes from the desktop the launcher is on, and
`RECOMP_USB_PADS` comes from the number of controllers. There are no FPS counter or 5.1 rows, because the Linux game
window and audio don't support them yet. The folder picker is zenity
or kdialog, and you can also type the path. The game starts in the launcher's
folder, or its parent when `game/` is there (`build-linux/` in this tree, `bin/` in the
one-folder build). Without a terminal, its output goes to `logs/` beside the game folder.

Deps: `tools/linux/install_deps.sh` in the toolkit (SDL2, libepoxy, OpenSSL),
plus the Vulkan headers (1.4 or newer; Ubuntu 24.04 has 1.3) and glslc for the renderer (Arch: `vulkan-headers`,
`shaderc`; Fedora: `vulkan-headers vulkan-loader-devel glslc`). Tested on
aarch64 (Asahi) with GCC 16, on x86-64 (Arch, GCC, NVIDIA RTX 4080 SUPER),
and on x86-64 Fedora 44 (KDE Plasma, Wayland, GCC 16, AMD RX 6800 XT on
RADV), where boot, menus, races, Conquer the Mountain and audio work.

Fedora 44 ships SDL2 as `sdl2-compat` on top of SDL3, and the game runs on it
as is. Everything for the game and the launcher:

```bash
sudo dnf install gcc gcc-c++ cmake ninja-build git git-lfs python3 sdl2-compat-devel \
    SDL2_ttf-devel fontconfig-devel libepoxy-devel openssl-devel \
    vulkan-headers vulkan-loader-devel glslc
```

Fedora's ffmpeg has no libx264, which `RECOMP_RECORD` uses.

## One folder for another Linux machine

`tools/portable/` makes a folder that needs glibc 2.29 or newer and a Vulkan 1.3 loader and driver, plus the
machine's own X11/Wayland and ALSA/PulseAudio client libraries:

```bash
tools/portable/prepare_spv.sh                  # shaders, from build-linux (needs glslc)
tools/portable/build_portable.sh               # compile in Valve's Steam Runtime 3 "sniper" SDK (podman)
podman run --rm -v "$PWD:$PWD:z" -w "$PWD" registry.gitlab.steamos.cloud/steamrt/sniper/sdk:latest \
    sh tools/portable/collect_libs.sh build-portable build-portable/out
tools/portable/make_bundle.sh build-portable/out ~/Games/"SSX On Tour"
```

The folder has `Play SSX On Tour.sh` (`launcher --play`: the saved settings, straight into the game, no window;
add it to Steam as a non-Steam game), `SSX On Tour Settings.sh` (the launcher), `install-shortcuts.sh` (app-menu
entries), and `bin/ lib/ game/ mods/`. `lib/` holds every library except glibc, the Vulkan loader and the
display and sound stack. sdl2-compat loads SDL3 with dlopen, so `ldd` does not list it: `collect_libs.sh` adds
SDL3 by name, with the libraries SDL3 links (libdecor among them). The folder holds your game files: keep it to yourself.

Checked (2026-10-26, Observed): `Play SSX On Tour.sh` reaches "Please Press START" headless in plain Ubuntu
24.04 (llvmpipe, Vulkan 1.4) and 22.04 (llvmpipe, Vulkan 1.3) containers with `libvulkan1 mesa-vulkan-drivers` and
the X/Wayland/audio client libraries (`libxtst6` among them: the bundled SDL3 links libXtst), and on Fedora 44 with
RADV. The SSX 3 build this came from was checked in races the same way. The game fetches `vkCmdPushDescriptorSet` from the
device, because loaders before 1.4 do not export it (the game stopped at its first draw with `undefined symbol`),
and uses `VK_KHR_push_descriptor` on a Vulkan 1.3 driver.

## How it works on Linux

- Audio: an SDL2 audio queue behind the `xa2_*` interface (apu_xaudio2.c).
- `src/mmio_posix.c`: SIGSEGV handler decodes the host load/store for APU / OHCI
  registers (device callbacks, `xbox_OhciMmioAccess`) and steps over it.
  aarch64: LDP/STP, SIMD and exclusives are declined. x86-64: moves,
  movzx/movsx/movsxd, ALU/test/cmp with a register or an immediate, xchg,
  inc/dec, SSE movd/movq; string instructions are declined. A declined access
  shows up as a `[CRASH]` with its instruction bytes.
- AC'97 bus-master reset (RR bit) trap: page made read-only, writes emulated in
  `main.c` (`ac97_arm`).
- Hardware TSO (`PR_SET_MEM_MODEL`, Apple cores) for the guest's x86 ordering.
- Guest memory reserved at 0x100000000000 so the 0xFD000000+ apertures fit.
- Case-insensitive path resolution (`fix_path_case`). Partition images like on
  Windows: `Partition0.img` with the table and sparse `Partition1-5.img` in the
  system dir (`~/.local/share/xboxrecomp`, or `RECOMP_SYSTEM_DIR`). The bare
  device name opens the image, which XAPI formats as the cache drive at boot.
  With a trailing separator it opens the rules-table directory (the E: mount).
  Without the images the cache format failed (partition length 0) and the title
  quit to the dashboard at boot.
- `video/fb_present_sdl.c`: framebuffer window, BMP dump, `RECOMP_SNAP_TRIGGER`.
- Thread dump (`RECOMP_THREAD_DUMP_SECS`, SIGUSR2) and `RECOMP_PEEK_EVERY_MS`.

## Not ported

- `RECOMP_WATCH` (hardware watchpoints), Toolhelp-based dumps.
- SEH (`RtlUnwind`, `RaiseException`) is a shim in `win32_compat.c`.
