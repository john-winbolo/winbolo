# cmake/bolo_heights.cmake
#
# Ground heights: maps with hills, and everything that goes with them - the
# height chunk of a map file, the three height rules, hills on random maps,
# the Map Editor's height brushes, height shading, and sight and bot
# pathfinding over the ground.
#
# OFF by default: a build without it reads every map as flat and has none of
# those controls, rules or options. The 3D view's own relief on a flat map
# (craters, rubble, swamp, roads) is not part of this and is in every build.
#
# Each platform's CMake root (top-level CMakeLists.txt,
# android/app/CMakeLists.txt, src/wasm/CMakeLists.txt,
# src/logviewer/wasm/CMakeLists.txt) includes this file before it declares a
# target. The define is for the whole directory rather than one target: the
# rule table (SimRules) changes size with it, and so does the list of rules
# the rules control event carries, so every source file in a build has to
# agree.
option(WINBOLO_HEIGHTS "Build ground heights: maps with hills, the height rules and the height tools" OFF)
if(WINBOLO_HEIGHTS)
    add_compile_definitions(WINBOLO_HEIGHTS=1)
endif()
