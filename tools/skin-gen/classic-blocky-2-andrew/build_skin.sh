#!/bin/bash
# Writes the Classic (blocky) 2 Andrew skin:
#   build_skin.sh <build folder> [skin folder]
# The build folder is a CMake build of this repository configured with
# -DWINBOLO_BUILD_SKIN_GEN=ON; classic_blocky_2_andrew is built there (target SkinGenClassicBlocky2Andrew).
# With no skin folder the skin goes to <build folder>/skin-gen/out/classic-blocky-2-andrew.
# The skin folder's skin.ini and 3d/ are replaced.
# The models are made from the repository's data/tile.bmp.
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
if [ $# -lt 1 ]; then
  echo "usage: build_skin.sh <build folder> [skin folder]" >&2
  exit 2
fi
BUILD="$(cd "$1" && pwd)"
SKIN="${2:-$BUILD/skin-gen/out/classic-blocky-2-andrew}"
SKIN="$(realpath -m "$SKIN")"
case "$SKIN/" in
  "$REPO/data/skins/"*)
    echo "build_skin.sh: will not write into the repository's data/skins" >&2
    exit 2 ;;
esac
mkdir -p "$SKIN"
cmake --build "$BUILD" --target SkinGenClassicBlocky2Andrew
rm -rf "$SKIN/3d" "$SKIN/skin.ini"
"$BUILD/skin-gen/classic_blocky_2_andrew" "$REPO/data/tile.bmp" "$SKIN"
echo "skin written to $SKIN"
