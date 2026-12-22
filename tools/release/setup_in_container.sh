#!/usr/bin/env bash
# Build SSX On Tour from the player's own game files inside the Steam Runtime
# image (podman) and install the one-folder game (docs/LINUX.md).
#
#   setup_in_container.sh <game files: folder or .iso> <install folder>
#
# Environment: SSXOT_BUNDLE (holds ssxot-recomp/, xboxrecomp-ssxot/, spv/ and
# maybe VERSION; default: the folder holding this repo), SSXOT_WORK (default
# ~/.cache/ssxot-setup), PODMAN (default podman), SSXOT_MIN_FREE_GB (default 10),
# SSXOT_VERSION (default: bundle VERSION, else dev).
#
# Stdout, one line each, for the launcher's setup page:
#   @@step <n> <total> <text>   @@progress <0-100>   @@error <sentence>   @@done <install folder>
# Anything else is log text. The full log is <work>/setup.log.
# A step that finished is skipped on the next run while its inputs are the same.
set -Eeuo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUNDLE="${SSXOT_BUNDLE:-$(dirname "$(dirname "$(dirname "$HERE")")")}"
WORK="${SSXOT_WORK:-$HOME/.cache/ssxot-setup}"
PODMAN="${PODMAN:-podman}"
MIN_GB="${SSXOT_MIN_FREE_GB:-10}"
VERSION="${SSXOT_VERSION:-$(cat "$BUNDLE/VERSION" 2>/dev/null || echo dev)}"
IMG="${SNIPER_IMAGE:-registry.gitlab.steamos.cloud/steamrt/sniper/sdk:latest}"
CONF="${XDG_CONFIG_HOME:-$HOME/.config}/ssxot-setup"   # what the next start remembers
TOTAL=9

if ! mkdir -p "$WORK" 2>/dev/null; then
    echo "@@error The work folder $WORK cannot be created."
    exit 1
fi
LOG="$WORK/setup.log"
# What plain mv/cp/ln/mkdir print goes to the log too. Started before the lock, so tee does not hold it.
exec 2> >(tee -a "$LOG" >&2)
# One setup at a time: two would write the same work folder. Commands get no fd 9 (9>&-): a child
# that outlives this run (conmon, a container) must not keep the next one out.
exec 9> "$WORK/lock"
if ! flock -n 9; then
    echo "@@error Another setup is already running. Wait for it to finish, then try again."
    exit 1
fi
SRCDIR="$WORK/src"          # ssxot-recomp/ and xboxrecomp-ssxot/ side by side, as setup.sh expects
R="$SRCDIR/ssxot-recomp"
OUT="$SRCDIR/build-out"     # collect_libs.sh output, inside the folder mounted in the image

say() { printf '%s\n' "$*" | tee -a "$LOG"; }
fail() {
    local last
    # without the protocol lines in it, which the reader would take as new
    last="$(tail -n 20 "$LOG" 2>/dev/null | grep -v '^@@' || true)"
    say "@@error $*"
    if [ -n "$last" ]; then printf '%s\n' "$last"; fi
    exit 1
}
trap 'fail "The setup stopped unexpectedly (line $LINENO). The log has the details."' ERR
# Command output goes to the log only; ninja's [n/N] lines also become @@progress.
run() {
    local p last=-1
    "$@" 2>&1 9>&- | while IFS= read -r l; do
        printf '%s\n' "$l" >> "$LOG"
        if [[ $l =~ ^\[([0-9]+)/([0-9]+)\] ]]; then
            p=$((100 * BASH_REMATCH[1] / BASH_REMATCH[2]))
            if [ "$p" != "$last" ]; then echo "@@progress $p"; last=$p; fi
        fi
    done
}
# --init: a stopped setup kills podman, not the container (conmon lives on); the init passes TERM on and ends it.
in_image() { run "$PODMAN" run --rm --init -v "$SRCDIR:$SRCDIR:z" -w "$R" "$IMG" "$@"; }

KEY=""
# begin <n> <text> <inputs...>: 0 if step n must run (announces it), 1 if it is done
# with the same inputs. Each key folds in the one before it, so a step that runs
# again makes every later step run again.
begin() {
    local n=$1 text=$2; shift 2
    KEY="$(printf '%s\n' "$KEY" "$@" | sha256sum | cut -d' ' -f1)"
    if [ -f "$WORK/done-$n" ] && [ "$(cat "$WORK/done-$n")" = "$KEY" ]; then
        echo "step $n already done" >> "$LOG"
        return 1
    fi
    local m
    for ((m = n; m <= TOTAL; m++)); do rm -f "$WORK/done-$m"; done
    say "@@step $n $TOTAL $text"
}
finish() { printf '%s\n' "$KEY" > "$WORK/done-$1"; }

echo "---- $(date) setup $VERSION" >> "$LOG"
GAME_SRC="${1:-}"
INSTALL="${2:-}"
[ -n "$GAME_SRC" ] && [ -n "$INSTALL" ] || fail "Usage: setup_in_container.sh <game files folder or .iso> <install folder>."
[ -e "$GAME_SRC" ] || fail "The game files were not found: $GAME_SRC"
GAME_SRC="$(realpath "$GAME_SRC")"
INSTALL="$(realpath -m "$INSTALL")"
NEW="$INSTALL.new"
OLD="$INSTALL.old"
# podman's -v splits on ':'
case "$WORK" in *:*) fail "The work folder path must not contain ':': $WORK" ;; esac
[[ $MIN_GB =~ ^[0-9]+$ ]] || fail "SSXOT_MIN_FREE_GB must be a whole number, not $MIN_GB."
for d in ssxot-recomp xboxrecomp-ssxot spv; do
    [ -d "$BUNDLE/$d" ] || fail "The setup's own files are incomplete ($d is missing in $BUNDLE)."
done

# ── 1. podman and free space (always checked) ──────────────────────────
say "@@step 1 $TOTAL Checking podman and free disk space"
command -v "$PODMAN" > /dev/null || fail "Podman is needed to build the game and is not installed. Install it \
with your package manager (sudo apt install podman, sudo dnf install podman or sudo pacman -S podman), then try again."
command -v python3 > /dev/null || fail "Python 3 is needed and is not installed. Install python3 with your package manager, then try again."
# A previous install is replaced as a whole: never take over a folder that holds anything else.
if [ -e "$INSTALL" ] && { [ ! -d "$INSTALL" ] || { [ -n "$(ls -A "$INSTALL")" ] && [ ! -e "$INSTALL/Play SSX On Tour.sh" ]; }; }; then
    fail "The install folder $INSTALL already holds other files. Pick an empty folder or a new name."
fi
# <install>.old and <install>.new are ours only when an interrupted swap of this install left them (swap-target
# names it); a folder the player made with such a name is never touched.
SWAP_MARK="$WORK/swap-target"
swap_is_ours() { [ -f "$SWAP_MARK" ] && [ "$(cat "$SWAP_MARK")" = "$INSTALL" ]; }
no_foreign_swap_folders() {
    local d
    if swap_is_ours; then return 0; fi
    for d in "$OLD" "$NEW"; do
        if [ -e "$d" ] || [ -L "$d" ]; then fail "$d already exists, rename or remove it, then try again."; fi
    done
}
no_foreign_swap_folders
need_kb=$((MIN_GB * 1024 * 1024))
if "$PODMAN" image exists "$IMG" 2>/dev/null; then need_kb=$((need_kb - 4 * 1024 * 1024)); fi  # the 3.9 GB image is there
# shortcut: only the work folder's disk is checked; an install folder on another disk needs ~2 GB more there.
free_kb="$(df -Pk "$WORK" | awk 'NR==2{print $4}')"
have_kb=$((free_kb + $(du -sk "$WORK" | cut -f1)))   # what the work folder holds is reused
if [ "$have_kb" -lt "$need_kb" ]; then
    fail "There is not enough free disk space: $((free_kb / 1048576)) GB free, about $MIN_GB GB needed. Free some space, then try again."
fi
mkdir -p "$WORK/bin"
# build_portable.sh calls podman by name
ln -sfn "$(command -v "$PODMAN")" "$WORK/bin/podman"
export PATH="$WORK/bin:$PATH"
# --init needs podman's init helper on this machine. Checked as soon as the image is here, never pulling early.
init_checked=""
check_init() {
    local out
    if out="$("$PODMAN" run --rm --init "$IMG" true 2>&1 9>&-)"; then init_checked=1; return 0; fi
    printf '%s\n' "$out" >> "$LOG"
    case "$out" in
        *catatonit* | *container-init*) fail "Podman's init helper (catatonit) is missing. Install the catatonit package with your \
package manager (sudo apt install catatonit, sudo dnf install catatonit or sudo pacman -S catatonit), then try again." ;;
        *) fail "Podman could not start the build tools: $(printf '%s\n' "$out" | tail -n 1)" ;;
    esac
}
if "$PODMAN" image exists "$IMG" 2>/dev/null; then check_init; fi

# ── 2. the build files ─────────────────────────────────────────────────
bundle_sum="$(find "$BUNDLE/ssxot-recomp" "$BUNDLE/xboxrecomp-ssxot" "$BUNDLE/spv" -printf '%P %s %T@\n' | sort | sha256sum)"
if begin 2 "Copying the build files" "$VERSION" "$bundle_sum"; then
    if [ -d "$SRCDIR" ]; then chmod -R u+w "$SRCDIR"; fi
    rm -rf "$SRCDIR" "$WORK/spv"
    mkdir -p "$SRCDIR"
    cp -r "$BUNDLE/ssxot-recomp" "$BUNDLE/xboxrecomp-ssxot" "$SRCDIR/"
    cp -r "$BUNDLE/spv" "$WORK/spv"
    # files from a read-only AppImage arrive read-only
    chmod -R u+w "$SRCDIR" "$WORK/spv"
    finish 2
fi

# ── 3. the game files ──────────────────────────────────────────────────
GAME="$R/game"
xbe=""
if [ -d "$GAME_SRC" ]; then
    if [ -e "$GAME_SRC/default.xbe" ]; then xbe=default.xbe; elif [ -e "$GAME_SRC/DEFAULT.XBE" ]; then xbe=DEFAULT.XBE; fi
    [ -n "$xbe" ] || fail "The folder $GAME_SRC has no default.xbe. Pick the folder that holds default.xbe and data."
fi
if begin 3 "Reading the game files" "$GAME_SRC" "$(stat -L -c '%s %Y' "$GAME_SRC" ${xbe:+"$GAME_SRC/$xbe"})"; then
    rm -rf "$GAME"     # ours: a copied XBE and links, never the player's files
    mkdir "$GAME"
    if [ -n "$xbe" ]; then
        # A softmodded console patches default.xbe and keeps the original beside it: use the original.
        src_xbe="$GAME_SRC/$xbe"
        if [ -e "$GAME_SRC/default.xbe_orig" ]; then src_xbe="$GAME_SRC/default.xbe_orig"; fi
        # A copy, not a link: regen.sh writes default_analysis.json beside it, never into the player's folder.
        cp "$src_xbe" "$GAME/default.xbe"
        for f in "$GAME_SRC"/*; do
            # default_analysis.json: regen's own output (a folder from an earlier build); a link would write through
            case "$(basename "$f")" in "$xbe" | default.xbe_orig | default_analysis.json) continue ;; esac
            ln -s "$f" "$GAME/$(basename "$f")"
        done
    else
        if ! python3 -I "$R/tools/xiso_extract.py" "$GAME_SRC" "$GAME" > /dev/null 2> "$WORK/extract.err"; then
            cat "$WORK/extract.err" >> "$LOG"
            rm -rf "$GAME"
            fail "The disc image could not be read: $(tail -n 1 "$WORK/extract.err")"
        fi
        if [ ! -e "$GAME/default.xbe" ] && [ -e "$GAME/DEFAULT.XBE" ]; then mv "$GAME/DEFAULT.XBE" "$GAME/default.xbe"; fi
        [ -e "$GAME/default.xbe" ] || fail "The disc image has no default.xbe: it is not an SSX On Tour disc."
    fi
    finish 3
fi

# ── 4. is it this build of SSX On Tour? ────────────────────────────────
if begin 4 "Checking the game files"; then
    if ! python3 -I "$R/tools/check_xbe.py" "$GAME/default.xbe" > "$WORK/check.out" 2>&1; then
        cat "$WORK/check.out" >> "$LOG"
        fail "These are not the right game files: $(tail -n 1 "$WORK/check.out")"
    fi
    tee -a "$LOG" < "$WORK/check.out"
    finish 4
fi

# The setup page fills "Game files" in from this on its next start.
if ! { mkdir -p "$CONF" && printf '%s\n' "$GAME_SRC" > "$CONF/game-path"; }; then
    say "Could not write $CONF/game-path: the next start does not fill the game files in."
fi

# ── 5. the Steam Runtime image ─────────────────────────────────────────
if ! "$PODMAN" image exists "$IMG" 2>/dev/null; then rm -f "$WORK/done-5"; fi
if begin 5 "Downloading the build tools (about 4 GB, a few minutes)" "$IMG"; then
    # An image already here is used as it is: no network needed.
    if ! "$PODMAN" image exists "$IMG" 2>/dev/null; then
        echo "@@progress 0"
        # podman prints no byte counts when its output is not a terminal: 0, then 100 when done
        run "$PODMAN" pull "$IMG" || fail "The build tools could not be downloaded. Check the internet connection, then try again."
        echo "@@progress 100"
    fi
    finish 5
fi
if [ -z "$init_checked" ]; then check_init; fi

# ── 6. translate the game's code (toolkit + regen, on the image's Python) ──
if begin 6 "Translating the game's code (about 6 minutes)"; then
    in_image bash -c 'scripts/setup.sh' \
        || fail "The translation tools could not be set up. Check the internet connection, then try again."
    in_image bash -c 'scripts/regen.sh' || fail "Translating the game's code failed. The log has the details."
    finish 6
fi

# ── 7. build ───────────────────────────────────────────────────────────
if begin 7 "Building the game (about 4 minutes)"; then
    SSXOT_REPO="$R" SPV_DIR="$WORK/spv" SNIPER_IMAGE="$IMG" run "$R/tools/portable/build_portable.sh" \
        || fail "Building the game failed. The log has the details."
    finish 7
fi

# ── 8. the libraries the game needs ────────────────────────────────────
if begin 8 "Collecting the libraries"; then
    in_image sh tools/portable/collect_libs.sh build-portable "$OUT" \
        || fail "Collecting the game's libraries failed. The log has the details."
    finish 8
fi

# ── 9. install: build beside the old folder, then swap (always runs) ───
say "@@step 9 $TOTAL Installing the game"
# The player's own files in the old folder (texture dumps, added mods, keys.ini, logs) move to the new one.
carry_over() {
    local f rel
    for f in "$1"/* "$1"/mods/*; do
        rel="${f#"$1"/}"
        if [ -e "$f" ] && [ ! -e "$2/$rel" ] && [ ! -L "$2/$rel" ]; then mv "$f" "$2/$rel"; fi
    done
}
# A run stopped half-way here left the old folder beside the new one, or in its place.
no_foreign_swap_folders
if swap_is_ours && [ -d "$OLD" ]; then
    if [ -e "$INSTALL" ]; then carry_over "$OLD" "$INSTALL"; rm -rf "$OLD"; else mv "$OLD" "$INSTALL"; fi
fi
printf '%s\n' "$INSTALL" > "$SWAP_MARK"
rm -rf "$NEW"
mkdir -p "$NEW/bin" "$NEW/mods"
# make_bundle.sh keeps the settings and mods order already in its destination
if [ -f "$INSTALL/bin/launcher.ini" ]; then cp "$INSTALL/bin/launcher.ini" "$NEW/bin/"; fi
if [ -f "$INSTALL/mods/load-order.txt" ]; then cp "$INSTALL/mods/load-order.txt" "$NEW/mods/"; fi
# make_bundle.sh turns the graphics menu on only for a folder that never had it
if [ -d "$INSTALL/mods/graphics-menu" ]; then mkdir "$NEW/mods/graphics-menu"; fi
run "$R/tools/portable/make_bundle.sh" "$OUT" "$NEW" || fail "Installing the game failed. The log has the details."
if [ -d "$INSTALL" ]; then mv "$INSTALL" "$OLD"; fi
if ! mv "$NEW" "$INSTALL"; then
    if [ -d "$OLD" ]; then
        mv "$OLD" "$INSTALL" || fail "Installing failed, and your old game folder is now called $OLD. Rename it back to $INSTALL."
    fi
    fail "Installing the game failed. The log has the details."
fi
if [ -d "$OLD" ]; then carry_over "$OLD" "$INSTALL"; rm -rf "$OLD"; fi
rm -f "$SWAP_MARK"
printf '%s\n' "$VERSION" > "$INSTALL/bin/setup-version"
# The AppImage opens this install on its next start (AppRun), wherever it is.
if ! { mkdir -p "$CONF" && printf '%s\n' "$INSTALL" > "$CONF/install-path"; }; then
    say "Could not write $CONF/install-path: the next start shows the setup page, with Install to on the default folder."
fi
say "@@done $INSTALL"
