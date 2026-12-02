/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Map Editor Map Keys
 *Filename:      mapeditor_keys.h
 *Purpose:
 *  When the keys that move the map (the arrows, + and -,
 *  Home, and over the 3D view Page Up and Page Down) reach
 *  it although a panel has the keyboard. From the moment
 *  the editor opens until the map is clicked, keyboard
 *  navigation has a panel focused, and ImGui asks for the
 *  keyboard because of it; the map's keys work anyway
 *  unless a text field or a popup has them or the pointer
 *  is over a panel.
 *********************************************************/

#ifndef MAPEDITOR_KEYS_H
#define MAPEDITOR_KEYS_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Whether the map's keys reach the map whichever panel keyboard navigation
 * has focused, in the 2D canvas and the 3D view alike: no text field being
 * typed in and no popup or modal open (typingOrPopup), and the pointer not
 * over a panel (pointerOnPanel). Keys only the 3D view has also need it to
 * be showing. */
static inline bool meMapKeysFree(bool typingOrPopup, bool pointerOnPanel) {
    return !typingOrPopup && !pointerOnPanel;
}

#ifdef __cplusplus
}
#endif

#endif /* MAPEDITOR_KEYS_H */
