#!/usr/bin/env bash
# tools/release/check_release_tree.sh: every forbidden path makes it fail and is
# named; a clean tree passes; names with spaces are reported whole.
set -Eeuo pipefail
CHECK="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/tools/release/check_release_tree.sh"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
fails=0
fail() { echo "FAIL $*"; fails=$((fails + 1)); }

# A clean tree, with names close to the forbidden ones.
clean="$T/clean tree"
mkdir -p "$clean/src/recomp" "$clean/games" "$clean/mods/other mod" "$clean/my game files" "$clean/tools"
touch "$clean/src/recomp/gen.txt" "$clean/notes.xbe.txt" "$clean/mods/graphics.ini" "$clean/tools/check_xbe.py"
if ! out="$("$CHECK" "$clean" 2>&1)"; then fail "clean tree rejected: $out"; fi

# Each forbidden path alone, deep in the tree.
for p in "src/recomp/gen/" "bundle/ssxot-recomp/game/" "x/decomp/" "a b/default.xbe" "default.xbe_orig" \
         "data/My Track.big" "data/fe.viv" "bundle/mods/graphics-menu/" "mods/graphics-menu-old/" \
         "mods/shop-preview/" "mods/shop-preview copy/" "DEFAULT.XBE" "data/FE.BIG" "data/Menu.Viv" "Game/" \
         "SRC/Recomp/Gen/" "Decomp/" "mods/Graphics-Menu/" "MODS/Shop-Preview/" "default.XBE_ORIG"; do
    t="$T/case"
    rm -rf "$t"
    case "$p" in
        */) mkdir -p "$t/$p" ;;
        *) mkdir -p "$t/$(dirname "$p")" && touch "$t/$p" ;;
    esac
    if out="$("$CHECK" "$t" 2>&1)"; then
        fail "$p: passed"
    elif ! grep -qF "${p%/}" <<< "$out"; then
        fail "$p: not named in: $out"
    fi
done

# A symlink named game counts too (the setup links the player's files).
t="$T/link"
mkdir -p "$t"
ln -s /nonexistent "$t/game"
if "$CHECK" "$t" > /dev/null 2>&1; then fail "a game symlink passed"; fi

# Several hits: all named.
t="$T/many"
mkdir -p "$t/game" "$t/decomp" "$t/src/recomp/gen"
touch "$t/x.xbe" "$t/y.big"
out="$("$CHECK" "$t" 2>&1)" && fail "many: passed"
for p in game decomp src/recomp/gen x.xbe y.big; do
    grep -qF "$p" <<< "$out" || fail "many: $p not named"
done

# No folder, or not a folder: an error, never a pass.
if "$CHECK" "$T/missing" > /dev/null 2>&1; then fail "a missing folder passed"; fi
if "$CHECK" > /dev/null 2>&1; then fail "no argument passed"; fi

if [ "$fails" -ne 0 ]; then echo "release_tree_test: $fails failed"; exit 1; fi
echo "release_tree_test: all passed"
