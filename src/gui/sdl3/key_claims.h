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

   Every field of keyItems is compared — a field added there and not added
   here is a key the game owns and a second window silently steals. */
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
           scancode == k->kiQuickMine    || scancode == k->kiPause        ||
           scancode == k->kiView3d       ||
           scancode == k->kiView3dSlideUp || scancode == k->kiView3dSlideDown ||
           scancode == k->kiFrameGraph   ||
           scancode == k->kiPhotoMode;
}

#endif /* WINBOLO_KEY_CLAIMS_H */
