#!/bin/bash
# Writes the skins that ship with the game as files and are made by the
# generators here into the repository's data/skins:
#   build_shipped_skins.sh <build folder> [folder to write them in]
# data/skins/clean, data/skins/classic-3d and data/skins/alien are each made
# afresh and replaced whole, so nothing a changed generator no longer writes
# is left behind. The build folder is a CMake build of this repository
# configured with -DWINBOLO_BUILD_SKIN_GEN=ON; use a Release build. A folder
# given as the second argument is written in instead of data/skins, to compare
# with what is there. No build runs this: run it by hand after changing a
# generator or a built-in model or colour it draws from, and commit what
# changed. Miniature is written by miniature/build_skin.sh.
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
if [ $# -lt 1 ] || [ $# -gt 2 ]; then
  echo "usage: build_shipped_skins.sh <build folder> [folder to write them in]" >&2
  exit 2
fi
BUILD="$(cd "$1" && pwd)"
OUT="$(realpath -m "${2:-$REPO/data/skins}")"
cmake --build "$BUILD" --target SkinGenClean SkinGenClassic3d SkinGenAlien
# All three are written here first, so a generator that fails leaves the
# skins as they were.
WORK="$BUILD/skin-gen/shipped"
rm -rf "$WORK"
mkdir -p "$WORK/clean" "$WORK/classic-3d" "$WORK/alien" "$OUT"
"$BUILD/skin-gen/clean_skin" "$WORK/clean" --pills=AB
"$BUILD/skin-gen/classic_3d" "$REPO/data/tile.bmp" "$WORK/classic-3d" --trees=blocky
"$BUILD/skin-gen/alien_skin" "$WORK/alien"
for skin in clean classic-3d alien; do
  rm -rf "${OUT:?}/$skin"
  cp -r "$WORK/$skin" "$OUT/$skin"
  echo "skin written to $OUT/$skin"
done
rm -rf "$WORK"
