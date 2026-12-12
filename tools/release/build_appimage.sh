#!/usr/bin/env bash
# Make the setup AppImage: the launcher's setup page plus everything the setup
# driver needs to build the game from the player's own game files. It holds no
# game code or data (check_release_tree.sh checks the AppDir before packing).
#
#   tools/release/build_appimage.sh [out dir]   -> SSX_On_Tour-setup-<version>-x86_64.AppImage
#
# Needs: podman with the sniper image (the launcher is built there, for glibc
# 2.31), glslc and a host build (prepare_spv.sh), mksquashfs, curl. Works in a
# clone without game/. XBOXRECOMP_DIR: the toolkit clone, default ../xboxrecomp-ssxot;
# it only needs its base commit: the bundled toolkit is made from that commit and
# patches/xboxrecomp-local.patch. Work and download cache: build-appimage/.
set -Eeuo pipefail
TOOLS="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HERE="$(cd "$TOOLS/../.." && pwd)"
TK="$(realpath "${XBOXRECOMP_DIR:-$HERE/../xboxrecomp-ssxot}")"
CACHE="$HERE/build-appimage"
OUT="${1:-$CACHE}"
IMG="${SNIPER_IMAGE:-registry.gitlab.steamos.cloud/steamrt/sniper/sdk:latest}"
# The AppImage project's type-2 runtime, newest dated release on 2026-12-12
# (github.com/AppImage/type2-runtime; "continuous" is rebuilt in place, so not pinnable).
RUNTIME_URL=https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64
RUNTIME_SHA256=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d

trap 'echo "build_appimage.sh: stopped at line $LINENO" >&2' ERR
die() { echo "$*" >&2; exit 1; }
for t in podman mksquashfs curl git sha256sum; do
    command -v "$t" > /dev/null || die "$t is needed and is not installed"
done
git -C "$TK" cat-file -e "$(sed -n 's/^XBOXRECOMP_BASE=\([0-9a-f]*\).*/\1/p' "$HERE/scripts/setup.sh")^{commit}" 2> /dev/null \
    || die "no toolkit clone with the base commit at $TK (set XBOXRECOMP_DIR)"
case "$HERE$TK" in *:*) die "podman's -v cannot mount a path with ':' in it" ;; esac
VERSION="$(git -C "$HERE" describe --tags --always)"
# The launcher and spv/ come from the working tree, the bundle and VERSION from HEAD: they must be the same.
if [ -n "$(git -C "$HERE" status --porcelain --untracked-files=no)" ]; then
    die "uncommitted changes in $HERE: commit or stash them first (the bundle is made from the last commit)"
fi
mkdir -p "$CACHE" "$OUT"

echo "runtime"
rt="$CACHE/runtime-x86_64-$RUNTIME_SHA256"
if [ ! -f "$rt" ]; then
    curl -fsSL --retry 3 -o "$rt.part" "$RUNTIME_URL"
    mv "$rt.part" "$rt"
fi
if ! echo "$RUNTIME_SHA256  $rt" | sha256sum --quiet -c; then
    rm -f "$rt"
    die "the downloaded AppImage runtime has the wrong sha256: removed, not used"
fi

echo "launcher (in the Steam Runtime image)"
podman image exists "$IMG" || podman pull -q "$IMG" > /dev/null
podman run --rm --init -v "$HERE:$HERE:z" -v "$TK:$TK:ro,z" -v "$TOOLS/../portable/glslc-prebuilt:/usr/local/bin/glslc:ro,z" \
    -w "$HERE" -e CC=gcc-14 -e B="$CACHE/launcher-build" -e TK="$TK" "$IMG" bash -c '
    set -e
    cmake -S . -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release -DXBOXRECOMP_DIR="$TK" > "$B.cmake.log"
    ninja -C "$B" launcher
    LAUNCHER_ONLY=1 sh tools/portable/collect_libs.sh "$B" "$B/out"
' > "$CACHE/launcher-build.log" 2>&1 || die "the launcher build failed: $CACHE/launcher-build.log"

APPDIR="$CACHE/AppDir"
B="$APPDIR/bundle"
rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr" "$B/ssxot-recomp" "$B/xboxrecomp-ssxot"
cp "$TOOLS/AppRun" "$TOOLS/ssxot.desktop" "$TOOLS/ssxot.png" "$APPDIR/"
cp -r "$CACHE/launcher-build/out/bin" "$CACHE/launcher-build/out/lib" "$APPDIR/usr/"

echo "shaders"
[ -f "$HERE/build-linux/build.ninja" ] || cmake -S "$HERE" -B "$HERE/build-linux" -G Ninja -DXBOXRECOMP_DIR="$TK" > /dev/null
"$TOOLS/../portable/prepare_spv.sh" "$B/spv"

echo "bundle"
git -C "$HERE" archive HEAD | tar -x -C "$B/ssxot-recomp"
base="$(sed -n 's/^XBOXRECOMP_BASE=\([0-9a-f]*\).*/\1/p' "$B/ssxot-recomp/scripts/setup.sh")"
patch="$B/ssxot-recomp/patches/xboxrecomp-local.patch"
git -C "$TK" archive "$base" | tar -x -C "$B/xboxrecomp-ssxot"
# The ceiling keeps git apply from taking this repo as the toolkit's.
(cd "$B/xboxrecomp-ssxot" && GIT_CEILING_DIRECTORIES="$B" git apply --whitespace=nowarn "$patch")
# The toolkit's own test program, an .xbe: only its tests use it, and no .xbe is ever released.
rm -f "$B/xboxrecomp-ssxot/tools/conformance/test.xbe"
# scripts/setup.sh takes a toolkit with this marker as already patched (one line, no CR).
printf '%s\n' "$base+$(sha256sum "$patch" | cut -d' ' -f1)" > "$B/xboxrecomp-ssxot/.ssxot-toolkit"
printf '%s\n' "$VERSION" > "$B/VERSION"

echo "checking for game code or data"
"$TOOLS/check_release_tree.sh" "$APPDIR"

echo "packing"
img="$OUT/SSX_On_Tour-setup-$VERSION-x86_64.AppImage"
mksquashfs "$APPDIR" "$CACHE/AppDir.squashfs" -root-owned -noappend -comp zstd -quiet > /dev/null
cat "$rt" "$CACHE/AppDir.squashfs" > "$img.part"
chmod +x "$img.part"
mv "$img.part" "$img"
rm -f "$CACHE/AppDir.squashfs"
echo "done: $img ($(du -h "$img" | cut -f1))"
