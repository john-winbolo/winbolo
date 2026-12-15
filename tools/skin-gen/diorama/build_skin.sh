#!/bin/bash
# Writes the Diorama skin:
#   build_skin.sh <build folder> [skin folder] [--pills=A|B|AB|0] [--facing=1|0] [--look=1|0]
# The build folder is a CMake build of this repository configured with
# -DWINBOLO_BUILD_SKIN_GEN=ON; builtin_2d is built there (target
# SkinGenDiorama). With no skin folder the skin goes to
# <build folder>/skin-gen/out/diorama. The skin folder's PNGs, skin.ini and
# 3d/base.glb are replaced.
# --pills=AB (the default here) is how the installed skin's pillboxes are made.
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
if [ $# -lt 1 ]; then
  echo "usage: build_skin.sh <build folder> [skin folder] [--pills=A|B|AB|0] [--facing=1|0] [--look=1|0]" >&2
  exit 2
fi
BUILD="$(cd "$1" && pwd)"
shift
SKIN="$BUILD/skin-gen/out/diorama"
if [ $# -gt 0 ] && [ "${1#--}" = "$1" ]; then
  SKIN="$1"
  shift
fi
OPTS=("$@")
case " ${OPTS[*]-} " in
  *" --pills="*) ;;
  *) OPTS+=("--pills=AB") ;;
esac
SKIN="$(realpath -m "$SKIN")"
case "$SKIN/" in
  "$REPO/data/skins/"*)
    echo "build_skin.sh: will not write into the repository's data/skins" >&2
    exit 2 ;;
esac
mkdir -p "$SKIN"
cmake --build "$BUILD" --target SkinGenDiorama
rm -f "$SKIN"/*.png "$SKIN/skin.ini" "$SKIN/3d/base.glb"
"$BUILD/skin-gen/builtin_2d" "$SKIN" "${OPTS[@]}"
echo "skin written to $SKIN"
