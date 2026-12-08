#!/bin/bash
# Writes the Miniature skin's 2D map sprites:
#   build_skin.sh <build folder> [skin folder] [--pills=A|B|AB]
# The build folder is a CMake build of this repository configured with
# -DWINBOLO_BUILD_SKIN_GEN=ON; the programs are built here (target
# SkinGenMiniature).
# With no skin folder, the skin goes to <build folder>/skin-gen/out/miniature:
# a fresh copy of data/skins/miniature with its sprites written again. Given a
# skin folder, only its sprites are written, skin.ini and 3d/ are left as they
# are; give data/skins/miniature to write the repository's own sprites.
# --pills=AB (the default here) is how the committed skin's pillboxes are
# made. The pieces craters join with are made to match the skin's own lone
# crater (its crater@4x.png, read before anything is written), as the
# committed skin's are.
# What runs: hoods (checks the edge pieces, writes hoods.txt); make_swatch.py
# (the map the grounds are drawn from); capture.py (the 3D drawer's pictures,
# several minutes on lavapipe); mini_2d.py (the sprites, and mappalette.txt
# for skin.ini's [MapPalette]). Everything but the sprites goes in
# <build folder>/skin-gen/miniature-work.
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
if [ $# -lt 1 ]; then
  echo "usage: build_skin.sh <build folder> [skin folder] [--pills=A|B|AB]" >&2
  exit 2
fi
BUILD="$(cd "$1" && pwd)"
SKIN=""
PILLS="--pills=AB"
shift
for a in "$@"; do
  case "$a" in
    --pills=*) PILLS="$a" ;;
    *) SKIN="$a" ;;
  esac
done
WORK="$BUILD/skin-gen/miniature-work"
mkdir -p "$WORK"
if [ -z "$SKIN" ]; then
  SKIN="$BUILD/skin-gen/out/miniature"
  rm -rf "$SKIN"
  mkdir -p "$(dirname "$SKIN")"
  cp -r "$REPO/data/skins/miniature" "$SKIN"
fi
cp "$SKIN/crater@4x.png" "$WORK/lone-crater@4x.png"
cmake --build "$BUILD" --target SkinGenMiniature
"$BUILD/skin-gen/hoods" > "$WORK/hoods.txt"
python3 "$HERE/make_swatch.py" "$WORK/swatch.map" > "$WORK/swatch.txt"
python3 "$HERE/capture.py" "$BUILD" "$WORK"
python3 "$HERE/mini_2d.py" "$SKIN" "$WORK" "$PILLS" --lone-crater="$WORK/lone-crater@4x.png"
echo "sprites written to $SKIN"
