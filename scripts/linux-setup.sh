#!/usr/bin/env bash
# From your own SSX On Tour rip to a playable Linux build, in one command:
#
#   scripts/linux-setup.sh <rip folder | disc image .iso>
#
# 1. checks the tools and libraries the build needs, and says what to install
#    (it never runs sudo itself),
# 2. puts the game in game/: from a folder, default.xbe is copied and the rest
#    linked (regen writes beside the XBE, never into your rip); an ISO is
#    extracted (extract-xiso, xdvdfs or tools/xiso_extract.py),
# 3. checks default.xbe is SSX On Tour, the build this project was made for,
# 4. runs scripts/setup.sh, scripts/regen.sh and the CMake/Ninja build.
#
# Safe to re-run: an existing game/ is kept, setup.sh skips what is done.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="${1:-}"
if [ -z "$SRC" ] || [ ! -e "$SRC" ]; then
    echo "usage: scripts/linux-setup.sh <rip folder with default.xbe and data/ | disc image .iso>" >&2
    exit 2
fi
SRC="$(realpath "$SRC")"

# ── 1. dependencies ─────────────────────────────────────────────────────
missing=()
for c in git python3 cmake ninja cc glslc pkg-config; do
    command -v "$c" >/dev/null || missing+=("$c")
done
if command -v pkg-config >/dev/null; then
    for m in sdl2 epoxy openssl vulkan; do
        pkg-config --exists "$m" || missing+=("lib:$m")
    done
    for m in SDL2_ttf fontconfig; do
        pkg-config --exists "$m" || echo "note: $m not found: the game builds, the launcher is skipped"
    done
fi
if [ ${#missing[@]} -gt 0 ]; then
    echo "missing: ${missing[*]}" >&2
    id=$(. /etc/os-release 2>/dev/null && echo "${ID:-} ${ID_LIKE:-}")
    case " $id " in
        *" fedora "*|*" rhel "*)
            echo "  sudo dnf install gcc gcc-c++ cmake ninja-build git python3 sdl2-compat-devel SDL2_ttf-devel \\" >&2
            echo "      fontconfig-devel libepoxy-devel openssl-devel vulkan-headers vulkan-loader-devel glslc" >&2 ;;
        *" arch "*)
            echo "  sudo pacman -S --needed base-devel cmake ninja git python sdl2 sdl2_ttf fontconfig libepoxy \\" >&2
            echo "      openssl vulkan-headers vulkan-icd-loader shaderc" >&2 ;;
        *" debian "*|*" ubuntu "*)
            echo "  sudo apt-get install build-essential cmake ninja-build git python3 pkg-config libsdl2-dev \\" >&2
            echo "      libsdl2-ttf-dev libfontconfig-dev libepoxy-dev libssl-dev libvulkan-dev glslc" >&2 ;;
        *)
            echo "  a C toolchain, cmake, ninja, pkg-config, SDL2, SDL2_ttf, fontconfig, libepoxy, OpenSSL," >&2
            echo "  the Vulkan headers and loader, and glslc (all with headers)" >&2 ;;
    esac
    exit 1
fi

# The renderer needs the Vulkan 1.4 headers. No package to suggest: an older distribution has only its own.
# shellcheck disable=SC2046  # pkg-config's flags are separate words
if ! cc $(pkg-config --cflags vulkan) -fsyntax-only -x c - 2>/dev/null <<'EOF'
#include <vulkan/vulkan.h>
#ifndef VK_API_VERSION_1_4
#error older than 1.4
#endif
EOF
then
    echo "The Vulkan headers 1.4 or newer are needed, and yours are older (Ubuntu 24.04 and Mint 22 have 1.3)." >&2
    echo "Use the setup AppImage instead, it brings its own build tools:" >&2
    echo "  https://github.com/fedetammaro/SSXOnTour-recomp/releases/latest" >&2
    exit 1
fi

# ── 2. the game files ───────────────────────────────────────────────────
GAME="$HERE/game"
if [ -L "$GAME" ] && [ ! -e "$GAME" ]; then
    echo "game/ is a link to a folder that is gone ($(readlink "$GAME")): remove it or remount, then re-run" >&2
    exit 1
elif [ -e "$GAME/default.xbe" ] || [ -e "$GAME/DEFAULT.XBE" ]; then
    echo "game/: already there, kept"
elif [ -d "$SRC" ]; then
    xbe=default.xbe
    [ -e "$SRC/$xbe" ] || xbe=DEFAULT.XBE
    # A softmodded console patches header bytes of default.xbe and keeps the
    # original beside it: use the original.
    orig=""
    [ -e "$SRC/default.xbe_orig" ] && orig="$SRC/default.xbe_orig"
    [ -e "$SRC/$xbe" ] || {
        echo "$SRC has no default.xbe: pick the folder that holds default.xbe and data/" >&2; exit 1; }
    [ -e "$GAME" ] && { echo "game/ exists but has no default.xbe: move it away first" >&2; exit 1; }
    # The XBE is copied (3 MB) because regen writes its analysis beside it; the
    # rest (2 GB of data/) is linked, so your rip is read, never written.
    mkdir "$GAME"
    cp "${orig:-$SRC/$xbe}" "$GAME/$xbe"
    for f in "$SRC"/*; do
        case "$(basename "$f")" in "$xbe"|default.xbe_orig) continue ;; esac
        ln -s "$f" "$GAME/$(basename "$f")"
    done
    echo "game/: ${orig:+default.xbe_orig as }$xbe copied, the rest linked from $SRC"
else
    [ -e "$GAME" ] && { echo "game/ exists but has no default.xbe (an unfinished earlier run?): move it away first" >&2; exit 1; }
    mkdir "$GAME"
    # game/ is ours from here: a failed or interrupted extraction must not leave it behind
    trap 'rm -rf "$GAME"; exit 130' INT TERM
    if command -v extract-xiso >/dev/null; then
        extract=(extract-xiso -x "$SRC" -d "$GAME")
    elif command -v xdvdfs >/dev/null; then
        extract=(xdvdfs unpack "$SRC" "$GAME")
    else
        extract=(python3 -I "$HERE/tools/xiso_extract.py" "$SRC" "$GAME")
    fi
    "${extract[@]}" || { rm -rf "$GAME"; exit 1; }
    trap - INT TERM
fi
XBE="$GAME/default.xbe"
[ -e "$XBE" ] || XBE="$GAME/DEFAULT.XBE"

# ── 3. is it this build of SSX On Tour? ─────────────────────────────────
python3 -I "$HERE/tools/check_xbe.py" "$XBE"

# ── 4. toolkit, lift, build ─────────────────────────────────
"$HERE/scripts/setup.sh"
XBE="$XBE" "$HERE/scripts/regen.sh"
cmake -S "$HERE" -B "$HERE/build-linux" -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C "$HERE/build-linux"

echo
echo "Done. Play: build-linux/launcher (settings window), or tools/play.sh"
