/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*********************************************************
 * Name:          settings_shortcut.h
 * Purpose:       The key that opens Settings: Ctrl+comma, or
 *                Cmd+comma on Apple, as most desktop programs
 *                have it.
 *
 *   The game's welcome screen and game window and the map
 *   editor all read it here. It is a fixed key, like the other
 *   menu shortcuts (Ctrl+M, Ctrl+K, Alt+Enter): it is not in
 *   the key setup, so no game binding can take it over.
 *
 *   Which key is the comma is the caller's to say, so each
 *   program reads it the way its other shortcuts are read: the
 *   game by the key's place (SDL_Scancode), as its Ctrl+letter
 *   shortcuts are, and the map editor by the character it types
 *   (SDL_Keycode), as its own are.
 *
 *   The primary modifier must be held and none of the others:
 *   Shift, Alt (AltGr on Windows arrives as Ctrl+Alt), the
 *   other of Ctrl and Cmd, and the AltGr level keys all stop
 *   it. Caps Lock, Num Lock and Scroll Lock are not read. It
 *   does nothing on a key repeat, while a text box has the
 *   caret, or while key setup is waiting for a key to bind.
 *
 *   On macOS the game's and the map editor's menu bars carry
 *   the key as the Preferences item's Cmd+comma. SDL hands the
 *   key press to the program first and to the menu bar second,
 *   so both get it: the game window leaves its Cmd shortcuts to
 *   the menu bar, and the welcome screen, which reads the key
 *   itself, takes back the request the Preferences item made.
 *********************************************************/

#ifndef SETTINGS_SHORTCUT_H
#define SETTINGS_SHORTCUT_H

#include <stdbool.h>
#include <SDL3/SDL_keycode.h>

#ifdef __APPLE__
  #define SETTINGS_SHORTCUT_MOD    SDL_KMOD_GUI
  #define SETTINGS_SHORTCUT_LABEL  "Cmd+,"
#else
  #define SETTINGS_SHORTCUT_MOD    SDL_KMOD_CTRL
  #define SETTINGS_SHORTCUT_LABEL  "Ctrl+,"
#endif

/* The modifiers the shortcut reads. Every one of them other than the
   primary one stops it. */
#define SETTINGS_SHORTCUT_MODS_READ                                   \
    (SDL_KMOD_CTRL | SDL_KMOD_SHIFT | SDL_KMOD_ALT | SDL_KMOD_GUI |    \
     SDL_KMOD_MODE | SDL_KMOD_LEVEL5)

/* Is this key press the Settings shortcut with `primary` as the modifier?
   Split from settingsShortcutMatches so a test can check both platforms'
   modifiers from one build. */
static inline bool settingsShortcutMatchesWith(SDL_Keymod primary,
                                               bool commaKey, SDL_Keymod mod,
                                               bool repeat, bool typing,
                                               bool capturingKey) {
    SDL_Keymod held;
    if (!commaKey || repeat || typing || capturingKey) return false;
    held = (SDL_Keymod)(mod & SETTINGS_SHORTCUT_MODS_READ);
    if ((held & primary) == 0) return false;
    return (held & (SDL_Keymod)~primary) == 0;
}

/* The same with this platform's modifier. */
static inline bool settingsShortcutMatches(bool commaKey, SDL_Keymod mod,
                                           bool repeat, bool typing,
                                           bool capturingKey) {
    return settingsShortcutMatchesWith(SETTINGS_SHORTCUT_MOD, commaKey, mod,
                                       repeat, typing, capturingKey);
}

#endif /* SETTINGS_SHORTCUT_H */
