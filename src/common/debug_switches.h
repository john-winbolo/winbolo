/*
 * debug_switches.h
 *
 * Environment switches that exist only for debugging and automated runs
 * (the WINBOLO_DEBUG_* family and the scripts that drive the game, the Log
 * Viewer and the Map Editor) are read through debugSwitchGet. The CMake
 * option WINBOLO_DEBUG_SWITCHES of the desktop build defines the macro of
 * the same name; it is on for Debug and RelWithDebInfo builds and off for
 * Release and MinSizeRel. The iOS, Android and web builds never define it.
 * With it off debugSwitchGet is the constant NULL: the variable is never
 * read and its name is not in the program.
 *
 * Switches meant for players do not go through here and work in every
 * build: WINBOLO_GPU_RENDERER, WINBOLO_SCENE3D_QUALITY, and
 * WINBOLO_DEBUG_SKIN3D, which docs/SKINS_3D.md gives skin authors for trying a
 * skin's 3D parts.
 */
#ifndef WB_DEBUG_SWITCHES_H
#define WB_DEBUG_SWITCHES_H

#if defined(WINBOLO_DEBUG_SWITCHES)
#include <SDL3/SDL.h>
/* The value of a debug switch, or NULL when it is not set. */
#define debugSwitchGet(name) SDL_getenv(name)
#else
#define debugSwitchGet(name) ((const char *)0)
#endif

#endif /* WB_DEBUG_SWITCHES_H */
