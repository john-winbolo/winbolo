/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef WINBOLO_KEY_CLAIMS_H
#define WINBOLO_KEY_CLAIMS_H

#include <stdbool.h>

#include "../input.h"   /* keyItems */

/* True when `scancode` is bound to an in-game action. A window that also
   drives the game must leave such a key alone: the player's binding wins
   and the window does without it. Scancode 0 means "unbound", and is never
   claimed, so an unset binding cannot swallow a key.

   Every field of keyItems is compared but the two voice keys (kiPushToTalk
   and kiMuteMic), which keyIsTakenByPlayer adds — any other field added
   there and not added here is a key the game owns and a second window
   silently steals. The 3D view's keys and the frame graph's are compared
   only in the builds that have them; elsewhere the game has no action on
   them. */
static inline bool keyIsClaimedByGame(const keyItems *k, int scancode) {
    int i;
    if (!k || scancode <= 0) return false;
    /* The ping slots hold chords, not scancodes: a slot bound to a key claims
       that key whatever modifiers ride with it (a second window has no idea
       which modifiers were down when the player learned the binding), and a
       slot bound to a mouse button claims no key at all. */
    for (i = 0; i < PING_BIND_SLOTS; i++) {
        if (pingBindingScancode(k->kiPing[i]) == scancode) return true;
    }
    /* The direct pings are chords on the same terms — one slot per kind, all
       unbound until the player binds one — so they claim their keys too. */
    for (i = 0; i < PING_BIND_DIRECT_SLOTS; i++) {
        if (pingBindingScancode(k->kiPingDirect[i]) == scancode) return true;
    }
    /* The chat line's keys are chords as well. */
    for (i = 0; i < MESSAGE_BIND_SLOTS; i++) {
        if (pingBindingScancode(k->kiMessage[i]) == scancode) return true;
    }
    return scancode == k->kiForward      || scancode == k->kiBackward     ||
           scancode == k->kiLeft         || scancode == k->kiRight        ||
           scancode == k->kiShoot        || scancode == k->kiLayMine      ||
           scancode == k->kiGunIncrease  || scancode == k->kiGunDecrease  ||
           scancode == k->kiTankView     || scancode == k->kiPillView     ||
           scancode == k->kiOverviewZoom   || scancode == k->kiOverviewFollow  ||
           scancode == k->kiOverviewZoomIn || scancode == k->kiOverviewZoomOut ||
           scancode == k->kiScrollUp     || scancode == k->kiScrollDown   ||
           scancode == k->kiScrollLeft   || scancode == k->kiScrollRight  ||
           scancode == k->kiAllyView     || scancode == k->kiBaseView     ||
           scancode == k->kiQuickTree    || scancode == k->kiQuickRoad    ||
           scancode == k->kiQuickWall    || scancode == k->kiQuickPillbox ||
           scancode == k->kiQuickMine    || scancode == k->kiPause
#if defined(WINBOLO_SCENE3D)
           /* The 3D view's keys, in the builds that have the view. */
           || scancode == k->kiView3d
           || scancode == k->kiView3dSlideUp || scancode == k->kiView3dSlideDown
           || scancode == k->kiView3dStraightDown
           || scancode == k->kiPhotoMode
#endif
#if defined(WINBOLO_FRAME_GRAPH)
           || scancode == k->kiFrameGraph
#endif
           ;
}

/* True when `scancode` is already one of the player's bindings in `k`: any
   key claimed above, or a voice key. Used on loading the preferences to keep
   a default key that a newer build brought in off a key the player had
   already given to something else. The caller clears the field it is
   deciding about before asking, so it does not find itself. */
static inline bool keyIsTakenByPlayer(const keyItems *k, int scancode) {
    if (!k || scancode <= 0) return false;
    return keyIsClaimedByGame(k, scancode) || scancode == k->kiPushToTalk ||
           scancode == k->kiMuteMic;
}

/* Decides a key whose default a newer build brought in. `*field` is a field
   of `k` holding that default, and `playerSet` says whether the player's
   preferences named the key. A key the player set is kept as it is. A
   default that another of the player's bindings already uses is cleared to 0
   (unbound), so one press does not do two things; the player's own binding is
   never changed. True when the default was cleared. */
static inline bool keyDefaultGiveWay(keyItems *k, int *field, bool playerSet) {
    int code;
    if (!k || !field || playerSet) return false;
    code = *field;
    *field = 0;
    if (keyIsTakenByPlayer(k, code)) return true;
    *field = code;
    return false;
}

/* The same decision for a default chord in one of the chord slots (kiPing,
   kiPingDirect, kiMessage). Another chord takes it only when it is the same
   chord: Enter and Ctrl+Enter are two. The game reads its plain keys whatever
   modifiers are held, so with `plainTakes` a plain key on the chord's scancode
   takes it too. Ctrl+M passes false: it has always opened chat while M alone
   is Base View (the default), and the press is hidden from the game. */
static inline bool keyChordDefaultGiveWay(keyItems *k, int *field, bool playerSet,
                                          bool plainTakes) {
    keyItems plain;
    int chord, i;
    bool taken = false;
    if (!k || !field || playerSet) return false;
    chord = *field;
    if (!pingBindingIsSet(chord)) return false;
    *field = 0;
    for (i = 0; i < PING_BIND_SLOTS; i++)        taken |= k->kiPing[i] == chord;
    for (i = 0; i < PING_BIND_DIRECT_SLOTS; i++) taken |= k->kiPingDirect[i] == chord;
    for (i = 0; i < MESSAGE_BIND_SLOTS; i++)     taken |= k->kiMessage[i] == chord;
    plain = *k;
    for (i = 0; i < PING_BIND_SLOTS; i++)        plain.kiPing[i] = 0;
    for (i = 0; i < PING_BIND_DIRECT_SLOTS; i++) plain.kiPingDirect[i] = 0;
    for (i = 0; i < MESSAGE_BIND_SLOTS; i++)     plain.kiMessage[i] = 0;
    if (plainTakes && keyIsTakenByPlayer(&plain, pingBindingScancode(chord))) taken = true;
    if (!taken) *field = chord;
    return taken;
}

#endif /* WINBOLO_KEY_CLAIMS_H */
