/*
 * Tests for src/gui/sdl3/view3d_setting_prefs.c: the game's 3D View setting
 * and its key as the LogViewer and MapEditor programs read them from the
 * preferences file they share with the game.
 *
 *   - view3d_setting_prefs_value: [WINDOW] "3D View" is the choice, off
 *                                 when absent; a set writes the game's
 *                                 "Yes" / "No" and reads back
 *   - view3d_setting_prefs_key:   F3 when [KEYS] "3D View" is absent, the
 *                                 key Key Setup saved when it is there;
 *                                 a repeat, a key up, another key and an
 *                                 unset key are no press; the key's name
 */

#include "test_harness.h"

#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "common/prefs.h"
#include "gui/sdl3/view3d_setting.h"

static SDL_Event keyEvent(Uint32 type, SDL_Scancode code, bool repeat) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = type;
    ev.key.scancode = code;
    ev.key.repeat = repeat;
    return ev;
}

int run_view3d_setting_prefs_value(void) {
    char path[1024];
    char got[32];

    UT_ASSERT(utScratchPath(path, sizeof(path), "WinBolo.json"));
    remove(path);
    prefsInit(path);

    UT_ASSERT(!view3dSettingOn());

    view3dSettingSet(true);
    UT_ASSERT(view3dSettingOn());
    prefsGetString("WINDOW", "3D View", "", got, sizeof(got));
    UT_ASSERT(strcmp(got, "Yes") == 0);

    view3dSettingSet(false);
    UT_ASSERT(!view3dSettingOn());
    prefsGetString("WINDOW", "3D View", "", got, sizeof(got));
    UT_ASSERT(strcmp(got, "No") == 0);

    /* What the game writes is what is read. */
    prefsSetString("WINDOW", "3D View", "Yes");
    UT_ASSERT(view3dSettingOn());

    prefsShutdown();
    remove(path);
    return 0;
}

int run_view3d_setting_prefs_key(void) {
    char path[1024];
    char value[16];
    SDL_Event ev;
    const char *name;

    UT_ASSERT(utScratchPath(path, sizeof(path), "WinBolo.json"));
    remove(path);
    prefsInit(path);

    /* No saved key: the game's default, F3. */
    ev = keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_F3, false);
    UT_ASSERT(view3dSettingIsSwitchPress(&ev));
    ev = keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_F3, true);
    UT_ASSERT(!view3dSettingIsSwitchPress(&ev));
    ev = keyEvent(SDL_EVENT_KEY_UP, SDL_SCANCODE_F3, false);
    UT_ASSERT(!view3dSettingIsSwitchPress(&ev));
    ev = keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_F4, false);
    UT_ASSERT(!view3dSettingIsSwitchPress(&ev));
    UT_ASSERT(!view3dSettingIsSwitchPress(NULL));
    name = view3dSettingKeyName();
    UT_ASSERT(name != NULL && strcmp(name, "F3") == 0);

    /* The key Key Setup saved, as the scancode the game writes. */
    snprintf(value, sizeof(value), "%d", (int)SDL_SCANCODE_V);
    prefsSetString("KEYS", "3D View", value);
    ev = keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_V, false);
    UT_ASSERT(view3dSettingIsSwitchPress(&ev));
    ev = keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_F3, false);
    UT_ASSERT(!view3dSettingIsSwitchPress(&ev));
    name = view3dSettingKeyName();
    UT_ASSERT(name != NULL && strcmp(name, "V") == 0);

    /* No key at all: nothing is a press, and there is no name. */
    prefsSetString("KEYS", "3D View", "0");
    ev = keyEvent(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_UNKNOWN, false);
    UT_ASSERT(!view3dSettingIsSwitchPress(&ev));
    UT_ASSERT(view3dSettingKeyName() == NULL);

    prefsShutdown();
    remove(path);
    return 0;
}
