#!/bin/bash
# Writes the Classic (smooth) skin:
#   build_skin.sh <build folder> [skin folder]
# The build folder is a CMake build of this repository configured with
# -DWINBOLO_BUILD_SKIN_GEN=ON; classic_smooth is built there (target SkinGenClassicSmooth).
# With no skin folder the skin goes to <build folder>/skin-gen/out/classic-smooth.
# The skin folder's skin.ini and 3d/ are replaced.
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
if [ $# -lt 1 ]; then
  echo "usage: build_skin.sh <build folder> [skin folder]" >&2
  exit 2
fi
BUILD="$(cd "$1" && pwd)"
SKIN="${2:-$BUILD/skin-gen/out/classic-smooth}"
SKIN="$(realpath -m "$SKIN")"
case "$SKIN/" in
  "$REPO/data/skins/"*)
    echo "build_skin.sh: will not write into the repository's data/skins" >&2
    exit 2 ;;
esac
mkdir -p "$SKIN"
cmake --build "$BUILD" --target SkinGenClassicSmooth
rm -rf "$SKIN/3d" "$SKIN/skin.ini"
"$BUILD/skin-gen/classic_smooth" "$SKIN"
echo "skin written to $SKIN"
