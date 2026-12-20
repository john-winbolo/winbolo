#!/bin/bash
# Writes the Alien skin:
#   build_skin.sh <build folder> [skin folder]
# The build folder is a CMake build of this repository configured with
# -DWINBOLO_BUILD_SKIN_GEN=ON; alien_skin is built there (target SkinGenAlien).
# With no skin folder the skin goes to <build folder>/skin-gen/out/alien.
# The skin folder's skin.ini and 3d/ are replaced (but for
# ALIEN_WATERBIRDS_ONLY, below).
# Its 2D sprites, which lie beside skin.ini, are written over too.
# ALIEN_WATERBIRDS_ONLY=1 writes only 3d/gull.glb, duck.glb and
# duck_sitting.glb (alien_waterbirds.c), to add to an Alien skin made
# without them.
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
if [ $# -lt 1 ]; then
  echo "usage: build_skin.sh <build folder> [skin folder]" >&2
  exit 2
fi
BUILD="$(cd "$1" && pwd)"
SKIN="${2:-$BUILD/skin-gen/out/alien}"
SKIN="$(realpath -m "$SKIN")"
case "$SKIN/" in
  "$REPO/data/skins/"*)
    echo "build_skin.sh: will not write into the repository's data/skins" >&2
    exit 2 ;;
esac
mkdir -p "$SKIN"
cmake --build "$BUILD" --target SkinGenAlien
if [ -z "${ALIEN_WATERBIRDS_ONLY:-}" ]; then
  rm -rf "$SKIN/3d" "$SKIN/skin.ini"
fi
"$BUILD/skin-gen/alien_skin" "$SKIN"
echo "skin written to $SKIN"
