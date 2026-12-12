#!/usr/bin/env bash
# A release tree (the AppImage's AppDir, or its unsquashfs listing unpacked)
# must hold no game code or data: lists every forbidden path and exits 1, else 0.
#
#   check_release_tree.sh <dir>
set -Eeuo pipefail
DIR="${1:-}"
[ -d "$DIR" ] || { echo "usage: check_release_tree.sh <folder> (not a folder: '$DIR')" >&2; exit 2; }

# -prune: a forbidden folder is named once, not with everything in it.
hits="$(cd "$DIR" && find . \( -path '*/src/recomp/gen' -o -name game -o -name decomp -o -name '*.xbe' \
    -o -name '*.xbe_orig' -o -name '*.big' -o -name '*.viv' -o -path '*/mods/graphics-menu*' \
    -o -path '*/mods/shop-preview*' \) -print -prune | sed 's|^\./||' | sort)"
if [ -n "$hits" ]; then
    echo "Game code or data found in $DIR, it must not be released:" >&2
    printf '%s\n' "$hits" >&2
    exit 1
fi
