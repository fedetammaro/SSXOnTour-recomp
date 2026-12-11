# Release for newcomers: setup AppImage, desktop script, README refresh

Date: 2026-12-11. Status: design, waiting for approval.

## Intent

The fork is about to be shown to people who find it by chance ("grand opening"). Two kinds of visitor must get from
the GitHub page to playing with as little effort as possible:

- **Newcomer / Steam Deck owner**: never used a terminal. Downloads one file, picks the game files, waits, plays.
- **Linux desktop user**: fine with a terminal and a package or two. Clones the repo and runs one script.

The fixed constraint: the playable program is the game's own code translated to C, so it is built on the player's
machine from their own disc. No release may contain the translated code, the program, the mods made from game files,
or any game data. A release holds only what is in this repository and the toolkit (both free software).

## Goals

1. A **setup AppImage** published as a GitHub release asset on the fork: one file, ~tens of MB, that turns the
   player's disc files into the ready-to-play one-folder game, with a GUI, and then starts it.
2. **Desktop path** (`scripts/linux-setup.sh`): already checks packages, translates, builds. Kept, polished where
   the README pass finds gaps; the README points to it as the second route.
3. **README refresh**: remove what is no longer true, add the medium-big improvements, "Get started" rewritten
   around the two routes, new launcher screenshot(s).

## Non-goals

- A prebuilt game program, a Flatpak, or a Flathub entry (Flathub cannot host something built from the user's disc).
- Windows, macOS, PAL (issues #8, #9 stay open).
- Adding the game to Steam automatically (writing Steam's `shortcuts.vdf`). The README explains "Add a Non-Steam
  Game" instead. Possible later.
- A smaller builder image of our own (later, see Approaches).
- Controller navigation of the launcher. On the Deck the touchscreen and trackpads act as a mouse.

## Anti-goals

- Anything in a release asset or CI artifact that comes from the game (the check: the AppImage builds with no game
  files on the machine, and its file list holds none).
- A setup that touches the system: no root, no package installs, no writes outside the player's home.
- A second build route that drifts from the one we test: the container build must be the same `tools/portable/`
  path the Deck builds already use.

## Approaches (picked: A)

- **A. Small setup AppImage that builds in podman with Valve's sniper SDK (picked by the user).** Nothing to install
  on SteamOS, Bazzite, Fedora (podman is there; checked on the user's Deck: podman yes, gcc/cmake no). Costs a
  one-time 3.9 GB image download plus the build time; Ubuntu/Mint users install podman first.
- B. Self-contained AppImage carrying gcc, cmake, ninja, python, glslc: no podman, offline, ~200-300 MB, but a
  portable toolchain is much more work and breaks per distro. Rejected for now.
- C. Only a guided script: least work, but SteamOS's read-only system cannot take build packages. Rejected as the
  newcomer route; it stays as the desktop route.

A later, smaller option for A: publish our own lean builder image (compiler, SDL headers, glslc, capstone; no game
data) instead of the 3.9 GB SDK. Not in this work.

## Design

### What the player sees (newcomer route)

```
Download SSX_On_Tour-setup-x86_64.AppImage  ->  double-click it (Dolphin asks to make it executable once)

[ SSX On Tour - first setup ]
  Game files:  [ /home/deck/Xbox/SSX On Tour.iso        ] [Browse]
               (a folder with default.xbe and data/, or a disc image .iso)
  Install to:  [ ~/Games/SSX On Tour                    ] [Browse]
                                   [ Build ]
  -- progress -----------------------------------------------
  Downloading the build tools (one time, 3.9 GB) ...  41 %
  Translating the game ...
  Building ...  [312/450]
  Making the graphics menu and shop preview ...
  Done.                                        [ Play ]  [ Open logs ]
```

After the first setup the same AppImage opens straight to the normal launcher (settings + Play) of the installed
folder. A newer AppImage notices that the installed folder was built by an older version and offers "Update"
(same build; keeps `bin/launcher.ini`, `mods/load-order.txt`; saves already live in `~/.local/share`).

The installed folder is the existing one-folder bundle (`tools/portable/make_bundle.sh` output): it also works
without the AppImage, and it can be added to Steam as a non-Steam game (the README shows how).

### Parts

1. **`tools/release/build_appimage.sh`** (maintainer side, runs with no game files): builds the launcher in the
   sniper SDK (as `build_portable.sh` does), then makes `AppDir/` with: the launcher and its libraries, this
   repository's tracked files at the release tag (`git archive`), the toolkit at its pinned commit with
   `patches/xboxrecomp-local.patch` applied (no network for the toolkit at setup time), the shaders' SPIR-V from
   `tools/portable/prepare_spv.sh` (machine-independent and made from our own shaders, so the player needs no
   glslc; `glslc-prebuilt` serves it in the container as today), and `AppRun`. Packs it with
   `mksquashfs` + the AppImage type-2 runtime. Fails if any `src/recomp/gen`, `game/`, `decomp/` or `.xbe` is inside.
2. **`AppRun`**: if the install folder holds a game built by this AppImage's version, run that folder's launcher;
   otherwise start the bundled launcher in setup mode.
3. **Setup mode in the launcher** (`src/launcher/`): the screen above, reusing the launcher's widgets and its
   zenity/kdialog picker. It runs the setup script as a child process and shows its progress lines; errors are shown
   in plain words with "Open logs".
4. **`tools/release/setup_in_container.sh`** (runs from the AppImage on the player's machine): checks podman (if
   missing: a plain message with the one-line install for apt/dnf/pacman), copies the bundled sources to a work
   folder in `~/.cache/ssxot-setup/`, extracts an `.iso` if given, then inside the sniper container:
   `scripts/setup.sh` (venv + capstone from the bundled toolkit), the game files placed as `linux-setup.sh` does,
   `scripts/regen.sh`, the portable build, `collect_libs.sh`, and `make_bundle.sh` into the install folder. Prints
   one progress line per step for the launcher. Re-runnable; resumes from the last finished step.
5. **ISO reading without new tools**: `tools/xiso_extract.py`, a small read-only reader for the Xbox disc format
   (XDVDFS, standard library only), used by both routes. `linux-setup.sh` keeps extract-xiso and xdvdfs when
   installed and falls back to it.
6. **CI** (last, optional): a GitHub Actions workflow that runs `build_appimage.sh` on a tag and attaches the
   AppImage to a draft release. Publishing the release stays the user's action.
7. **README refresh** (own branch and PR, after 1-5 work):
   - "Get started" with two routes: "Steam Deck and beginners: the setup AppImage" and "Linux desktop: the script".
   - Remove the stale items: toolkit PR #265 is merged upstream (#266 still open); `docs/README.md`'s notes on SSX 3
     examples (check each doc, fix or keep the note); the manual mod commands where the setup now makes the mods.
   - Add the medium-big improvements since the README was written: Steam Deck in Game Mode and on an external
     monitor, the sound fix (no more clicks), the loading crash fix, the results-screen fix; check the graphics menu
     text. Small fixes are not listed.
   - New launcher screenshot(s), including the setup screen, taken as before (copy run under X11, `import`).

### First step: a feasibility gate

Before any launcher or AppImage work: run the container build by hand on the user's Deck (rootless podman on SteamOS
has never been tried here), and measure image download, disk use and build time. If it fails, stop and come back
with what failed.

### Errors the setup must explain in plain words

No podman; not enough disk space (about 10 GB free: 3.9 GB image, ~2 GB game copy, build); no network for the image
download; files that are not NTSC-U SSX On Tour (the existing title/version check); an `.iso` that is not an Xbox
disc; the build failing (show the last log lines and where the full log is).

## Constraints

- Linux x86-64 only. glibc 2.29 or newer for the built game (as today); the AppImage's launcher the same.
- Setup works in the Deck's Desktop Mode; playing in Game Mode. Setup in Game Mode is nice to have, not required.
- No new dependency for the player beyond podman. For the maintainer: the AppImage type-2 runtime (a ~1 MB file from
  the AppImage project's releases, pinned version, checked by sha256); `mksquashfs` is already on this machine.

## Left to the builder

The exact progress-line format, the work-folder layout, how `AppRun` records the version, the setup screen's layout
within the existing widgets, and the test split (script tests with a stub `podman`, launcher tests as the existing
ones, one full end-to-end run here and one on the Deck).

## Calls made without the user (open to correction)

- Install folder `~/Games/SSX On Tour` (where the user's own copy lives today), changeable on the setup screen.
- No automatic Steam shortcut; README instructions instead.
- Our own small ISO reader instead of bundling extract-xiso or xdvdfs.
- Setup UI inside the existing launcher rather than zenity/kdialog dialogs (same in Game Mode, same look as the rest).
- README work after the AppImage, on its own branch, so "Get started" describes what exists.
