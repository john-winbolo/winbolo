/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * view3d_setting_prefs.c - the game's 3D View setting and its key for the
 * LogViewer and MapEditor programs (view3d_setting.h), read from and written
 * to the preferences file they share with the game. The names and values are
 * the game's own (gamefront.c): [WINDOW] "3D View" is "Yes" or "No", and
 * [KEYS] "3D View" is a scancode, F3 until Key Setup changes it. WinBolo has
 * the other body, in sdl3imgui.cpp.
 */

#include "view3d_setting.h"

#include <stdlib.h>

#include "../../common/prefs.h"

/* The game's default for the key, DEFAULT_VIEW3D in gui/gamefront.h. */
#define VIEW3D_SETTING_DEFAULT_KEY SDL_SCANCODE_F3

static int view3dSettingKey(void) {
    char def[16];
    char buff[16];
    SDL_snprintf(def, sizeof(def), "%d", (int)VIEW3D_SETTING_DEFAULT_KEY);
    buff[0] = '\0';
    prefsGetString("KEYS", "3D View", def, buff, sizeof(buff));
    return atoi(buff);
}

bool view3dSettingOn(void) {
    char buff[16];
    buff[0] = '\0';
    prefsGetString("WINDOW", "3D View", "No", buff, sizeof(buff));
    return buff[0] == 'Y' || buff[0] == 'y';
}

void view3dSettingSet(bool on) {
    /* The LogViewer writes on its own frame (merge-on-save); the MapEditor
       writes here. */
    prefsSetString("WINDOW", "3D View", on ? "Yes" : "No");
}

bool view3dSettingIsSwitchPress(const SDL_Event *ev) {
    int key;
    if (ev == NULL || ev->type != SDL_EVENT_KEY_DOWN || ev->key.repeat) {
        return false;
    }
    key = view3dSettingKey();
    return key > 0 && (int)ev->key.scancode == key;
}

const char *view3dSettingKeyName(void) {
    int key = view3dSettingKey();
    const char *name = key > 0 ? SDL_GetScancodeName((SDL_Scancode)key) : "";
    return (name != NULL && name[0] != '\0') ? name : NULL;
}
