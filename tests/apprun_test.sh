#!/usr/bin/env bash
# tools/release/AppRun: which install it opens. SSXOT_INSTALL, else the folder the last setup
# remembered (when it still exists), else ~/Games/SSX On Tour; the setup page when that folder
# does not hold this version. Stub launcher and settings scripts print what was started.
set -Eeuo pipefail
APPRUN="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/tools/release/AppRun"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
fails=0
fail() { echo "FAIL $*"; fails=$((fails + 1)); }

app="$T/app dir"
mkdir -p "$app/bundle" "$app/usr/bin"
echo "1.0" > "$app/bundle/VERSION"
printf '#!/bin/sh\necho "setup page"\n' > "$app/usr/bin/launcher"
chmod +x "$app/usr/bin/launcher"
# installed <folder> <version>: a finished install of that version
installed() {
    mkdir -p "$1/bin"
    echo "$2" > "$1/bin/setup-version"
    printf '#!/bin/sh\necho "settings in %s"\n' "$1" > "$1/SSX On Tour Settings.sh"
    chmod +x "$1/SSX On Tour Settings.sh"
}
home="$T/home 'x'"
sd="$T/run/media/deck/SD card/SSX On Tour"
# expect <what> <wanted output> [VAR=value...]
expect() {
    local what=$1 want=$2 got
    shift 2
    got="$(env -u SSXOT_INSTALL -u XDG_CONFIG_HOME HOME="$home" APPDIR="$app" "$@" bash "$APPRUN" 2>&1)" || true
    [ "$got" = "$want" ] || fail "$what: got [$got], want [$want]"
}
remember() { mkdir -p "$home/.config/ssxot-setup"; printf '%s\n' "$1" > "$home/.config/ssxot-setup/install-path"; }

mkdir -p "$home"
expect "nothing installed" "setup page"
installed "$home/Games/SSX On Tour" 1.0
expect "default folder" "settings in $home/Games/SSX On Tour"
installed "$sd" 1.0
remember "$sd"
expect "remembered folder" "settings in $sd"
expect "SSXOT_INSTALL first" "settings in $home/Games/SSX On Tour" SSXOT_INSTALL="$home/Games/SSX On Tour"
mkdir -p "$T/conf"
mv "$home/.config/ssxot-setup" "$T/conf/"
expect "XDG_CONFIG_HOME" "settings in $sd" XDG_CONFIG_HOME="$T/conf"
expect "XDG_CONFIG_HOME, no file there" "settings in $home/Games/SSX On Tour" XDG_CONFIG_HOME="$T/empty"
mv "$T/conf/ssxot-setup" "$home/.config/"
echo "0.9" > "$sd/bin/setup-version"
expect "remembered folder, older version" "setup page"
mv "$sd" "$sd moved"
expect "remembered folder gone" "settings in $home/Games/SSX On Tour"

if [ "$fails" -ne 0 ]; then echo "apprun_test: $fails failed"; exit 1; fi
echo "apprun_test: all passed"
