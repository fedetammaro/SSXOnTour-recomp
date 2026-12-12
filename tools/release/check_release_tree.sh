#!/usr/bin/env bash
# A release tree (the AppImage's AppDir, or its unsquashfs listing unpacked)
# must hold no game code or data: lists every forbidden path and exits 1, else 0.
#
#   check_release_tree.sh <dir>
set -Eeuo pipefail
DIR="${1:-}"
[ -d "$DIR" ] || { echo "usage: check_release_tree.sh <folder> (not a folder: '$DIR')" >&2; exit 2; }

# -prune: a forbidden folder is named once. -i: disc file names are often upper case.
hits="$(cd "$DIR" && find . \( -ipath '*/src/recomp/gen' -o -iname game -o -iname decomp -o -iname '*.xbe' \
    -o -iname '*.xbe_orig' -o -iname '*.big' -o -iname '*.viv' -o -ipath '*/mods/graphics-menu*' \
    -o -ipath '*/mods/shop-preview*' \) -print -prune | sed 's|^\./||' | sort)"
if [ -n "$hits" ]; then
    echo "Game code or data found in $DIR, it must not be released:" >&2
    printf '%s\n' "$hits" >&2
    exit 1
fi
