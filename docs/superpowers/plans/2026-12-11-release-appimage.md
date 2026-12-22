# Setup AppImage and README refresh Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A small setup AppImage that builds SSX On Tour from the player's own disc files inside podman (sniper SDK) and
installs the one-folder game, plus a README rewritten around it and the desktop script.

**Architecture:** One shell driver, `tools/release/setup_in_container.sh`, chains what exists today (toolkit setup,
regen, `tools/portable/build_portable.sh`, `collect_libs.sh`, `make_bundle.sh`) in a work folder and prints progress
lines. The launcher gets a setup page that runs the driver and shows those lines. `build_appimage.sh` packs the
launcher, this repo, the patched toolkit and the shaders' SPIR-V into an AppImage, never anything from the game.

**Tech Stack:** bash, Python 3 (standard library), C with SDL2/SDL2_ttf (launcher), podman + Steam Runtime sniper
SDK, mksquashfs + AppImage type-2 runtime, CMake/ctest.

**Spec:** `docs/superpowers/specs/2026-12-11-release-appimage-design.md`

## Global Constraints

- No release asset, CI artifact or commit may hold `src/recomp/gen/`, `game/`, `decomp/`, any `.xbe`, or a mod made
  from game files.
- The setup never uses root, never installs packages, writes only under `$HOME` (work folder `~/.cache/ssxot-setup/`,
  install folder default `~/Games/SSX On Tour`).
- Linux x86-64; the built game and the AppImage's launcher need glibc 2.29 or newer.
- The container build is the existing `tools/portable/` path (sniper image
  `registry.gitlab.steamos.cloud/steamrt/sniper/sdk:latest`), not a second one.
- New player-side dependency: podman only. New maintainer-side tool: the AppImage type-2 runtime, pinned and checked
  by sha256 (approved by the user 2026-12-11).
- Disk needed, as the setup states it: about 10 GB free.
- A re-run (update) keeps `bin/launcher.ini`, `mods/load-order.txt` (make_bundle.sh already does) and the saves.
- The Deck's installation and saves are never modified (user, 2026-12-12). On the Deck: build only under
  `~/.cache/ssxot-gate/` or install into `~/Games/SSX On Tour (setup test)`; never write to `~/Games/SSX On Tour/`;
  run every test copy of the game with `XDG_DATA_HOME="$HOME/.cache/ssxot-gate/data"` so it never reads or writes
  the real saves in `~/.local/share/xboxrecomp/`; never run `install-shortcuts.sh` there (it rewrites
  `~/.local/share/applications/ssxot-*.desktop`). The game files under `~/Games/SSX On Tour/game/` are only read,
  mounted read-only (`:ro`) in podman.
- Repository text in English; user-facing messages in plain words, no jargon.

## Review Focus

1. Paths with spaces and quotes: the default install folder is `~/Games/SSX On Tour`; game files are often under
   `~/Downloads/SSX On Tour (USA)/`. Every step must work with both. (Test in Task 3.)
2. Redump-style `.iso` with the video partition in front: the XDVDFS volume is not at offset 0. (Test in Task 1.)
3. A run stopped half-way (Deck sleeps, network drops during the 3.9 GB pull, window closed): the next run resumes
   from the last finished step, and an install folder is never left half-replaced. (Test in Task 3.)
4. An install folder that already holds the player's settings and mods order: an update keeps them. (Test in Task 3.)
5. The AppImage started from a folder where it cannot write (read-only USB stick, `noexec` mount): it says so
   instead of failing silently. (Test in Task 5.)

---

### Task 0: Feasibility gate on the Deck (no code)

**Files:** none committed. Results go to the section at the end of this plan.

- [ ] **Step 1:** On the Deck (`deck@192.168.1.9`), copy this repo's tracked files, the patched toolkit
  (`../xboxrecomp-ssxot`, no `.venv`, no `tools/*/output`) and `build-portable-spv/` into `~/.cache/ssxot-gate/`.
  Game files: the Deck's existing `~/Games/SSX On Tour/game/`, mounted read-only, never copied off the Deck and
  never written (see Global Constraints).
- [ ] **Step 2:** Run there, by hand: `podman pull` of the sniper image; inside it, `scripts/setup.sh`'s venv step and
  `scripts/regen.sh`; then `tools/portable/build_portable.sh`, `collect_libs.sh` in the image, and `make_bundle.sh`
  into `~/.cache/ssxot-gate/out-folder`. Expected: a folder whose `Play SSX On Tour.sh` starts the game (started with the test `XDG_DATA_HOME`).
- [ ] **Step 3:** Record: pull time and size, peak disk use (`du -sh` of the gate folder + `podman system df`), time
  per step, whether pip installs capstone inside the image, anything rootless podman on SteamOS refuses.
- [ ] **Step 4:** If a step fails with no simple fix: stop and report to the user before Task 1.
- [ ] **Step 5:** Check `~/Games/SSX On Tour/` and `~/.local/share/xboxrecomp/` are unchanged (compare a
  `find -printf '%p %s %T@'` list taken before Step 1). Remove `~/.cache/ssxot-gate/` (keep the image: Task 6 reuses it).

### Task 0b: Toolkit runs on the image's Python 3.9 (added after Task 0)

**Files:**
- Modify: `../xboxrecomp-ssxot` branch `ssxot/backports`, `tools/recomp/function_split.py`
- Modify: `patches/xboxrecomp-local.patch` (regenerated)

- [ ] **Step 1 (red):** In the sniper image (already pulled), with the toolkit mounted read-only,
  `python3 -c "import sys; sys.path.insert(0,'tools/recomp'); import function_split"`. Expected: TypeError on the
  `str | Callable[...]` annotation (Task 0 saw it on Python 3.9.2).
- [ ] **Step 2:** Add `from __future__ import annotations` at the top of `function_split.py`; commit on
  `ssxot/backports`. Grep the toolkit's `tools/` for other `X | Y` annotations, `match` statements and other 3.10+
  syntax; fix the same way only what 3.9 fails on.
- [ ] **Step 3 (green):** Step 1's command passes in the image; the toolkit's own Python tests still pass on the host.
- [ ] **Step 4:** Regenerate the patch byte-exact:
  `git diff --src-prefix=i/ --dst-prefix=w/ 193e299 HEAD > ../ssxot-recomp/patches/xboxrecomp-local.patch`, then
  `git apply --reverse --check` and a fresh-base tree compare. Commit the patch in this repo.

### Task 1: Disc image reader and the shared XBE check

**Files:**
- Create: `tools/xiso_extract.py`, `tools/check_xbe.py`
- Modify: `scripts/linux-setup.sh` (the ISO branch in "2. the game files"; step 3's inline Python becomes a call)
- Test: `tests/xiso_extract_test.py` (registered in `CMakeLists.txt` next to `apt_test`)

**Interfaces:**
- Produces: `python3 -I tools/xiso_extract.py <image.iso> <out dir>`: exit 0 and the disc's tree in `<out dir>`;
  exit 1 with `not an Xbox disc image: <path>` on stderr when no volume is found. In the module:
  `find_volume(f) -> int` (byte offset of the XDVDFS volume) and `extract(iso_path, out_dir) -> int` (files written).
- Produces: `python3 -I tools/check_xbe.py <default.xbe>`: today's step-3 check moved as it is (same messages, exit
  codes and success line).

- [ ] **Step 1: Write the failing test.** It builds tiny XDVDFS images in a temp folder (no game data): header
  `MICROSOFT*XBOX*MEDIA` at volume sector 32 (byte 0x10000), root directory sector and size after it; entries as the
  binary tree (u16 left, u16 right in dwords, u32 sector, u32 size, u8 attributes, u8 name length, name, padded to
  4 bytes, 0xFF fill at sector ends). Cases: `test_flat_at_offset_0` (two files round-trip),
  `test_nested_dirs_and_spaces` (`data/fe/a b.big`), `test_volume_after_video_partition` (the image placed at
  `0x18300000`, `0x2080000`, `0xFD90000` in a sparse file), `test_not_xbox` (random bytes: exit 1 and the message),
  `test_empty_file` (size 0 extracts as an empty file).
- [ ] **Step 2:** `python3 tests/xiso_extract_test.py`. Expected: FAIL, module not found.
- [ ] **Step 3:** Implement `tools/xiso_extract.py` (standard library; seeks, never loads the image; refuses names
  with `/` or `..`).
- [ ] **Step 4:** Run the test. Expected: PASS.
- [ ] **Step 5:** Move step 3 of `linux-setup.sh` into `tools/check_xbe.py`; the ISO branch tries extract-xiso, then
  xdvdfs, then `tools/xiso_extract.py` (the "install extract-xiso or xdvdfs" error goes). Check: on the real rip the
  same `default.xbe: ... NTSC-U build` line; on a non-SSX XBE the same message as before.
- [ ] **Step 6:** `ctest` in build-linux: all pass. Commit `Setup: read Xbox disc images without extra tools`.

### Task 2: A toolkit that arrives already patched

**Files:**
- Modify: `scripts/setup.sh`

**Interfaces:**
- Produces: when `$TK/.ssxot-toolkit` exists (one line: `193e299+<sha256 of patches/xboxrecomp-local.patch>`),
  `setup.sh` skips clone/checkout/apply if that line matches the current base and patch and prints
  `toolkit: bundled, patch <first 12 hex>`; a mismatch exits 1 with `bundled toolkit does not match this repo`.
  No marker: today's behaviour.

- [ ] **Step 1:** Check by hand in a temp parent: a toolkit copy without `.git` plus a correct marker → setup.sh
  succeeds and makes the venv; a wrong marker → exit 1 and the message; the real `../xboxrecomp-ssxot` → today's
  output (`local patch already applied`).
- [ ] **Step 2:** Implement. Commit `Setup: accept a bundled, already patched toolkit`.

### Task 3: The setup driver

**Files:**
- Create: `tools/release/setup_in_container.sh`
- Modify: `tools/portable/build_portable.sh` (only if Task 0 found something it must do differently)
- Test: `tests/setup_driver_test.py` (ctest)

**Interfaces:**
- Consumes: Task 1's `xiso_extract.py`, `check_xbe.py`; Task 2's marker; `build_portable.sh` (`SSXOT_REPO`,
  `SPV_DIR`, `SNIPER_IMAGE`), `collect_libs.sh BUILD_DIR OUT`, `make_bundle.sh BUILD_OUT DEST`.
- Produces: `setup_in_container.sh <game files: folder or .iso> <install folder>`, environment: `SSXOT_BUNDLE`
  (holds `ssxot-recomp/`, `xboxrecomp-ssxot/`, `spv/`; default two levels above the script), `SSXOT_WORK` (default
  `~/.cache/ssxot-setup`), `PODMAN` (default `podman`; tests put a stub here), `SSXOT_MIN_FREE_GB` (default 10).
- Produces: stdout protocol, one line each, read by Task 4: `@@step <n> <total> <text>`, `@@progress <0-100>`
  (pull and ninja), `@@error <plain sentence>`, `@@done <install folder>`. Anything else is log text. Exit 0 only
  after `@@done`. The full log also goes to `<work>/setup.log`.
- Produces: `<install folder>/bin/setup-version` holding `SSXOT_VERSION` (default: `bundle/VERSION`, else `dev`),
  written last.

Driver steps (each skipped when `<work>/done-<n>` exists and its inputs are unchanged): 1 podman and free space;
2 copy the bundled sources to the work folder; 3 game files (link a folder's contents as `linux-setup.sh` does, except `default.xbe`, which is
copied: `regen.sh` needs a real file and writes `default_analysis.json` next to it, never into the player's folder;
extract an `.iso` to `<work>/game`); 4 `check_xbe.py`; 5 pull the image; 6 toolkit venv + regen inside the image;
7 `build_portable.sh`; 8 `collect_libs.sh` in the image; 9 `make_bundle.sh` into `<install>.new` seeded with the old
folder's `bin/launcher.ini` and `mods/load-order.txt`, then swap (old folder renamed `<install>.old`, removed only
after the swap).

- [ ] **Step 1: Write the failing tests** (stub podman: logs its arguments; for `run` it executes the `bash -c`
  payload on the host with `cmake`/`ninja`/`gcc` stubs that create the expected outputs). Paths contain spaces and `'`.
  `test_no_podman` → `@@error` naming the apt/dnf/pacman install line, exit 1, nothing written;
  `test_low_disk` (`SSXOT_MIN_FREE_GB=999999`) → `@@error` with free and needed GB;
  `test_wrong_game` (an XBE with another title id, made by the test) → `@@error` with check_xbe's message;
  `test_not_xbox_iso` → `@@error` containing `not an Xbox disc image`;
  `test_pull_fails` (stub `pull` exits 125) → `@@error` saying the build tools could not be downloaded and to check
  the internet connection;
  `test_happy_path` → steps 1..9 in order, `@@done`, `setup-version` present, no `.new`/`.old` left;
  `test_resume` (stub fails step 7 once) → the second run starts at step 7 (no second pull in the stub's log);
  `test_update_keeps_settings` (install folder with a `launcher.ini` and `load-order.txt`) → both unchanged.
- [ ] **Step 2:** `python3 tests/setup_driver_test.py`. Expected: FAIL (no driver).
- [ ] **Step 3:** Implement the driver (bash, `set -euo pipefail`, every path quoted; one `fail()` that prints
  `@@error`, the log's last lines, exits 1).
- [ ] **Step 4:** Tests PASS; `ctest` all pass.
- [ ] **Step 5:** Real run here (real podman, real rip, `SSXOT_WORK` and install folder in the scratchpad): the
  folder's `bin/ssxot_recomp` passes the headless check from CLAUDE.md. Commit
  `Release: setup driver that builds the game in the Steam Runtime image`.

### Task 4: The launcher's setup page

**Files:**
- Create: `src/launcher/setup_proto.c`, `src/launcher/setup_proto.h`
- Modify: `src/launcher/launcher_sdl.c` (new `--setup <bundle dir>` mode in `main`), `CMakeLists.txt` (source + test)
- Test: `tests/setup_proto_test.c`

**Interfaces:**
- Produces in `setup_proto.h`:
  ```c
  typedef enum { SP_LOG, SP_STEP, SP_PROGRESS, SP_ERROR, SP_DONE } SetupLineKind;
  typedef struct { SetupLineKind kind; int step, total, percent; char text[512]; } SetupLine;
  void setup_parse_line(const char *line, SetupLine *out);  /* malformed @@ lines become SP_LOG */
  int setup_version_matches(const char *install_dir, const char *version);  /* 1: bin/setup-version == version */
  ```
- Consumes: Task 3's protocol, `setup.log` and `setup-version`.

- [ ] **Step 1: Write the failing test:** `@@step 3 9 Translating the game` → SP_STEP 3, 9, text; `@@progress 41` →
  41; `@@progress 140` and `@@step x y` → SP_LOG; `@@error ...` and `@@done /a b` → their kinds and text; plain text →
  SP_LOG; a 600-byte line is cut, not overflowed; `setup_version_matches` equal / different / missing file, in a path
  with spaces.
- [ ] **Step 2:** Build and run: FAIL (missing symbols). **Step 3:** Implement `setup_proto.c`. **Step 4:** PASS.
- [ ] **Step 5:** The page in `launcher_sdl.c` with the existing widgets (`button`, the text field, `browse` via
  zenity/kdialog, which offers a folder or an `.iso`): rows "Game files" and "Install to" (default
  `~/Games/SSX On Tour`), button Build (Update when an older `setup-version` is there). Running: "Step n of total" and
  its text, a bar for `@@progress`, the last 6 log lines. `@@error`: the sentence in red, "Open logs" (the work
  folder) and "Try again". `@@done`: Play (runs the installed `Play SSX On Tour.sh`) and one line on adding it to
  Steam. The driver is a child with a pipe (`posix_spawn`, non-blocking reads each frame); closing the window while
  it runs asks first, then stops it.
- [ ] **Step 6:** Check with the headless shim (LD_PRELOAD on `SDL_RenderPresent`, `SDL_VIDEODRIVER=dummy`) and a fake
  driver printing a scripted protocol: frames for idle, step 5 at 41 %, error, done. Keep them for the PR. Commit
  `Launcher: setup page for the first build`.

### Task 5: AppRun and the AppImage build

**Files:**
- Create: `tools/release/build_appimage.sh`, `tools/release/AppRun`, `tools/release/check_release_tree.sh`,
  `tools/release/ssxot.desktop`, `tools/release/ssxot.png` (our own icon, no game art)
- Test: `tests/release_tree_test.sh` (ctest)

**Interfaces:**
- Produces: `check_release_tree.sh <dir>`: exit 1 listing every forbidden path (`src/recomp/gen/`, `game/`,
  `decomp/`, `*.xbe`, `*.xbe_orig`, `*.big`, `*.viv`, `mods/graphics-menu*`, `mods/shop-preview*`), else exit 0.
- Produces: `build_appimage.sh [out dir]` → `SSX_On_Tour-setup-<version>-x86_64.AppImage`, `<version>` from
  `git describe --tags --always`. AppDir: `AppRun`, `ssxot.desktop`, `ssxot.png`, `usr/bin/launcher` + `usr/lib/`
  (collect_libs on the launcher), `bundle/ssxot-recomp/` (`git archive HEAD`), `bundle/xboxrecomp-ssxot/` (patched
  toolkit + Task 2 marker; no `.git`, `.venv`, `tools/*/output`), `bundle/spv/` (prepare_spv.sh output),
  `bundle/VERSION`.
- Produces: `AppRun`: if `$SSXOT_INSTALL` (default `~/Games/SSX On Tour`) has `bin/setup-version` equal to
  `bundle/VERSION`, exec that folder's `SSX On Tour Settings.sh`; else exec the bundled launcher with
  `--setup "$APPDIR/bundle"`.
- Runtime: the AppImage project's type-2 runtime, its newest tagged release when this task runs; URL and sha256 are
  constants in `build_appimage.sh`; the download is checked before use and cached in `build-appimage/`.

- [ ] **Step 1: Write the failing test** `tests/release_tree_test.sh`: a temp tree with each forbidden path → exit 1,
  each named; a clean tree → exit 0; names with spaces.
- [ ] **Step 2:** Run: FAIL. **Step 3:** Implement `check_release_tree.sh`. **Step 4:** PASS.
- [ ] **Step 5:** Implement `build_appimage.sh` and `AppRun`; the script runs `check_release_tree.sh` on the AppDir
  and stops on a hit. It must work in a clone without `game/` (run it in a fresh `git worktree`).
- [ ] **Step 6:** Checks: `unsquashfs -l` of the AppImage passes `check_release_tree.sh`; size under 100 MB;
  `--appimage-extract-and-run` with a temp `HOME` shows the setup page; with `SSXOT_INSTALL` on a read-only path the
  page says where it cannot write (Review Focus 5).
- [ ] **Step 7:** Commit `Release: setup AppImage`.

### Task 6: End to end, here and on the Deck

- [ ] **Step 1:** Here: the AppImage with a fresh temp `HOME` (image already pulled), the real rip as a folder, Build,
  Play: the game starts (headless check). Then as an `.iso`: a real one if the user has it, else one made from the
  folder with the Task 1 test's image writer; note which.
- [ ] **Step 2:** Start it again: the installed launcher opens directly. Change `bundle/VERSION` (extracted AppDir):
  it offers Update, and the settings survive.
- [ ] **Step 3:** Push the branch, open the PR on the fork (`-R fedetammaro/SSXOnTour-recomp`): work done, changed
  files, outcome (functional), setup page screenshots, and a Deck checklist with boxes. The checklist never touches
  the existing install or saves: `~/Games/SSX On Tour/` and `~/.local/share/xboxrecomp/` stay unchanged (compare
  `find -printf '%p %s %T@'` lists taken before and after). Every AppImage start in it keeps
  `XDG_DATA_HOME="$HOME/.cache/ssxot-gate/data"`: Play and the second start pass the environment to the game, and
  without it the game would use the real saves. The boxes:
  - [ ] Before: at least 10 GB free in `/home`. This run downloads the 3.9 GB build image again, into
    `~/.cache/ssxot-gate/data/containers` (podman keeps its images under `XDG_DATA_HOME`); the Deck's own image
    store is not used.
  - [ ] Copy the AppImage to the Deck. Desktop Mode, from a terminal:
    `SSXOT_INSTALL="$HOME/Games/SSX On Tour (setup test)" XDG_DATA_HOME="$HOME/.cache/ssxot-gate/data" ./<AppImage>`;
    pick the game files, Build (note the time), Play: the game starts.
  - [ ] Stop and start again: Build, close the window mid-build and choose "Stop and close"; reopen the AppImage at
    once (same variables) and press Build: it runs, or at worst says "Another setup is already running" for a few
    seconds, and runs when pressed again.
  - [ ] Add the test folder's `Play SSX On Tour.sh` to Steam with launch options
    `XDG_DATA_HOME="$HOME/.cache/ssxot-gate/data" %command%`; start it in Game Mode.
  - [ ] Start the AppImage again with the same variables: the test folder's launcher opens directly, its settings
    survive.
  - [ ] An install on another folder: start the AppImage with only `XDG_DATA_HOME="$HOME/.cache/ssxot-gate/data"`
    (no `SSXOT_INSTALL`): it opens straight into the test folder's launcher (the setup remembered the folder in
    `~/.config/ssxot-setup/install-path`). With an SD card in: one more Build with "Install to" on the card (for
    example `/run/media/deck/<card>/SSX On Tour (setup test)`), then the same start opens the card's launcher.
    Never press Build with "Install to" on `~/Games/SSX On Tour` (the page then says "A game is already installed
    there").
  - [ ] `~/Games/SSX On Tour/` and `~/.local/share/xboxrecomp/` unchanged.
  - [ ] Cleanup: remove the test folders, the Steam shortcut, `~/.config/ssxot-setup/` and
    `~/.cache/ssxot-setup/` (the setup's work folder), then
    `XDG_DATA_HOME="$HOME/.cache/ssxot-gate/data" podman unshare sh -c 'umount "$HOME/.cache/ssxot-gate/data/containers/storage/overlay" 2>/dev/null; rm -rf "$HOME/.cache/ssxot-gate"'`.
    A plain `rm -rf`, and even a plain `podman unshare rm -rf`, fail with "Device or resource busy": podman
    bind-mounts the store's overlay folder on itself. Never `podman system reset`: its runroot is shared with the
    Deck's real store.

### Task 7: Release workflow (draft only)

**Files:**
- Create: `.github/workflows/release.yml`

- [ ] **Step 1:** On a `v*` tag: Ubuntu runner; install podman, glslc, squashfs-tools; `scripts/setup.sh` (toolkit),
  `tools/portable/prepare_spv.sh`, `tools/release/build_appimage.sh`; attach the AppImage to a **draft** release.
  No game files exist on the runner; the release tree check is the guard.
- [ ] **Step 2:** Validate with `act` if installed; otherwise ask the user before pushing a test tag to the fork.
  Commit `CI: build the setup AppImage on a tag (draft release)`.

### Task 8: README refresh and screenshots (branch `docs/grand-opening` from master, after the PR above merges)

**Files:**
- Modify: `README.md`, `docs/README.md`, `docs/LINUX.md` (only what is stale), `docs/screenshots/launcher.png`
- Create: `docs/screenshots/setup.png`

- [ ] **Step 1:** "Get started" in two routes: "Steam Deck and beginners" (the AppImage from Releases, what it does,
  10 GB, the podman line for Ubuntu/Mint, adding it to Steam) and "Linux desktop" (clone + `scripts/linux-setup.sh`,
  which now reads `.iso` files with nothing else installed).
- [ ] **Step 2:** Stale items: toolkit PR #265 merged upstream (#266 open); "Play on another computer" points most
  people to the AppImage; the manual mod commands (the setup makes the mods); `docs/README.md`'s SSX 3 notes checked
  per doc.
- [ ] **Step 3:** "What you get" / "What works": Steam Deck Game Mode and external monitor, sound without clicks, the
  loading-crash and results-screen fixes, Vulkan validation-clean renderer only if it reads naturally. No small fixes.
- [ ] **Step 4:** New `launcher.png` and `setup.png`, taken as before (copy run under X11, `xprop` + `import`), in Git LFS.
- [ ] **Step 5:** Every link resolves (repo links with `gh api`, local paths exist). PR with before/after screenshots
  of the README's launcher section.

## Results (filled in while executing)

### Task 0 (feasibility gate on the Deck, 2026-12-12): passed, with one toolkit fix needed

Result: the whole chain ran on the Deck inside the sniper image, and the built game started with the test
`XDG_DATA_HOME`. One real problem: the toolkit does not run on the image's Python 3.9 (see below).

- Image pull: about 2 min 15 s (log timestamps), 3.9 GB (`podman images`).
- Peak disk: gate folder 2.5 GB (out-folder 2.0 GB of it, plus build and `src/recomp/gen`) + image 3.9 GB;
  `/home` free space dropped by 6.3 GB in total (185.1 to 191.4 GB used). `podman system df`: images 4.3 GB.
- Times (rough, from file timestamps; `time` output was lost in two of the logs):
  `scripts/setup.sh` in the image: 1 s; `regen.sh` (all): about 4 min until it failed at the lift;
  `regen.sh lift` after the fix: about 2 min; `build_portable.sh` (ninja, 191 steps): about 3.5 min;
  `collect_libs.sh`: 0.4 s; `make_bundle.sh`: 4 s.
  Binaries need GLIBC 2.29 (ssxot_recomp) and 2.15 (launcher).
- capstone: `pip` is not in the image. Its Python 3.9.2 has no `ensurepip`, so `python3 -m venv` fails and
  `setup.sh` takes its fallback: a pip-less venv plus the hash-checked wheel from files.pythonhosted.org
  (the container had network). Output: "capstone ok". The venv must be made inside the image (Python 3.9),
  not with the Deck's Python 3.14.
- Failure and fix: `tools/recomp/function_split.py` (xboxrecomp-local.patch) annotates
  `repl: str | Callable[[re.Match[str]], str]`, which Python 3.9 cannot evaluate (TypeError at import, in
  `tools.recomp`). The disasm, func_id, abi_analysis and split steps passed. One line fixed it in the gate copy only:
  `from __future__ import annotations` before the imports. No other 3.9 problem showed up in the lift.
  Task 1 must put this in the toolkit patch (or the setup must use a newer Python).
- Rootless podman: nothing refused. `podman pull`, `run -v ...:z` on a path under `~/.cache`, files written by
  the container owned by `deck` afterwards, container network for the wheel: all worked. No sudo.
- `build_portable.sh` and `make_bundle.sh` ran on the Deck host as they are (host has python3 3.14, `objdump`).
  `regen.sh` needs `game/default.xbe` as a real file (not a link): the gate had a copy of the XBE (3.7 MB) and
  `game/data` as a symlink to the real install (only read, by `cp -rL`). It writes `default_analysis.json` into
  the gate's `game/`, never into `~/Games`.
- Game start: `Play SSX On Tour.sh` from the out-folder, `XDG_DATA_HOME=~/.cache/ssxot-gate/data`,
  `DISPLAY=:0`, 60 s timeout (exit 124 = still running when killed; no other `ssxot_recomp` was running).
  Game Mode (gamescope) was active and its Xwayland accepted the window. The log shows the Vulkan device
  (AMD Custom GPU 0932, RADV VANGOGH), the framebuffer window open and frames being drawn, then the game's
  file probes ("game file missing" for `.viv|` entries, the same lines as in the real install's logs).
  A fresh `data/xboxrecomp` save tree was made in the test folder. Not checked by eye: no screenshot.
- Step 5: the `find -printf '%p %s %T@'` lists of `~/Games/SSX On Tour` and `~/.local/share/xboxrecomp`
  (218 entries) before and after: diff empty. `~/.local/share/applications/ssxot-*.desktop` are from 2026-12-09
  (not made by this run). The gate folder and the two list files were removed; the sniper image is kept.
- Deviations: (1) `setup.sh` was run in the image and checked out the toolkit base and applied the patch itself,
  instead of using my copied working tree; this tests the patch and gave the same tree. (2) The one-line
  Python fix above. (3) `regen.sh` was started in the background with `setsid nohup`; a first `nohup` attempt
  died with the SSH session. (4) Time per step is approximate, see above.

### Task 6, Steps 1-2 (this PC, 2026-12-12): passed

Result: the setup AppImage (HEAD dd179a9) built and installed a game that starts, from the rip folder and from the
real `SSX on Tour.iso` (7.8 GB); a second start opens the installed settings window; a changed `bundle/VERSION`
offers Update and the update keeps the settings. Setup page driven headless (SDL dummy driver + the Task 4
`SDL_RenderPresent` shim): Build and Update were pressed on the page every time; Play was not (see below).

- Isolation: real `HOME`, but `SSXOT_WORK`, `SSXOT_INSTALL` and `XDG_DATA_HOME` under `~/.cache/ssxot-e2e/`.
  Note: podman's rootless image store lives under `XDG_DATA_HOME`, so the test `XDG_DATA_HOME` made the first run
  pull the 3.9 GB image again into the test folder (removed with it). The real store and saves were not used.
- Run 1, rip folder, page Build: 12 min 38 s in all, pull included. 2.0 GB install, 510 MB work folder.
- Stop and close mid-build (step 6, container running): the dialog asked once, the page closed;
  `podman ps -a` still listed the build container at the moment the launcher exited and showed none 5 s later.
- Update (`VERSION` changed to `dd179a9-e2e`, bundle sources the same): the page said "A different version is
  installed there. Update keeps your settings...", button "Update". Steps 2-5 skipped, steps 6-9 rerun: 10 min 32 s.
  `bin/setup-version` changed; `bin/launcher.ini` sha256 identical before and after (a marker line added by hand
  survived); no `.old`/`.new` left.
- Run 4, real `.iso`, page Update (version back to `dd179a9`): 10 min 50 s, work folder grew to 2.4 GB (disc
  contents extracted); the XBE in the work folder is byte-identical to the rip's `default.xbe`; settings kept.
- Second start (installed version = bundle version): the AppImage opens the installed settings window directly.
- Game start: `bin/ssxot_recomp` from the install folder, CLAUDE.md headless command, 60 s: still running
  (rc 137), Vulkan device found, "Starting game...", 4180 ERROR lines and 39 "game file missing" lines, the same
  as in Task 3's baseline, for both the folder-built and the iso-built install. `Play SSX On Tour.sh` was started
  headless and its `ssxot_recomp` process was seen running; its own stdout stays empty (launcher `--play` execs it).
- Screenshots: `.superpowers/sdd/2026-12-11-release-appimage/task-6-frames/` (idle, running, done, update).
