#!/usr/bin/env bash
# scripts/linux-setup.sh: the Vulkan headers check. Stub tools and made-up headers; it must stop before
# game/ is made when the headers are older than 1.4, and go on to the game files when they are not.
set -Eeuo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
fails=0
fail() { echo "FAIL $*"; fails=$((fails + 1)); }

mkdir -p "$T/repo/scripts" "$T/stubs" "$T/inc/vulkan" "$T/not a rip"
cp "$REPO/scripts/linux-setup.sh" "$T/repo/scripts/"
for c in git python3 cmake ninja glslc; do printf '#!/bin/sh\nexit 0\n' > "$T/stubs/$c"; done
# every library is there; the compiler is the real one
printf '#!/bin/sh\n[ "$1" = --cflags ] && echo "-I%s"\nexit 0\n' "$T/inc" > "$T/stubs/pkg-config"
chmod +x "$T/stubs/"*

# expect <what> <words in the output>: the script stops with exit 1 and says so, without a game/ folder
expect() {
    local what=$1 words=$2 out rc=0
    out="$(PATH="$T/stubs:$PATH" bash "$T/repo/scripts/linux-setup.sh" "$T/not a rip" 2>&1)" || rc=$?
    [ "$rc" = 1 ] || fail "$what: exit $rc, not 1"
    case "$out" in *"$words"*) ;; *) fail "$what: no [$words] in [$out]" ;; esac
    [ ! -e "$T/repo/game" ] || fail "$what: made game/"
}
header() { printf '%s\n' "$@" > "$T/inc/vulkan/vulkan.h"; }

header '#define VK_API_VERSION_1_3 13'
expect "1.3 headers" "Vulkan headers 1.4"
expect "1.3 headers, what to do" "setup AppImage"
header '#error "a broken header"'
expect "unusable headers" "Vulkan headers 1.4"
header '#define VK_API_VERSION_1_3 13' '#define VK_API_VERSION_1_4 14'
expect "1.4 headers" "has no default.xbe"

if [ "$fails" -gt 0 ]; then exit 1; fi
echo "linux_setup_test: ok"
