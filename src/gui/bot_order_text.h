/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Bot Order Text
 *Filename:      bot_order_text.h
 *Purpose:
 *  The words and the colour for a bot's order status
 *  (BotOrderStatusView, client_sim.h): what the order was,
 *  and how the bot is getting on with it. A value this build
 *  does not know gets the general line for its group.
 *********************************************************/

#ifndef WINBOLO_BOT_ORDER_TEXT_H
#define WINBOLO_BOT_ORDER_TEXT_H

#include "input_packet.h"   /* BOT_ORDER_* */
#include "lang.h"

static inline langid botOrderKindTextId(unsigned char kind) {
    switch (kind) {
    case BOT_ORDER_KIND_GOTO:         return STR_BOTORDER_GOTO;
    case BOT_ORDER_KIND_ATTACK_PILL:  return STR_BOTORDER_ATTACK_PILL;
    case BOT_ORDER_KIND_ATTACK_BASE:  return STR_BOTORDER_ATTACK_BASE;
    case BOT_ORDER_KIND_CAPTURE_PILL: return STR_BOTORDER_CAPTURE_PILL;
    case BOT_ORDER_KIND_CAPTURE_BASE: return STR_BOTORDER_CAPTURE_BASE;
    case BOT_ORDER_KIND_DEFEND_PILL:  return STR_BOTORDER_DEFEND_PILL;
    case BOT_ORDER_KIND_ATTACK_TANK:  return STR_BOTORDER_ATTACK_TANK;
    case BOT_ORDER_KIND_TAKE_COVER:   return STR_BOTORDER_TAKE_COVER;
    case BOT_ORDER_KIND_KILL_BUILDER: return STR_BOTORDER_KILL_BUILDER;
    default:                          return STR_BOTORDER_ORDER;
    }
}

static inline langid botOrderStateTextId(unsigned char state,
                                         unsigned char reason) {
    switch (state) {
    case BOT_ORDER_STATE_ON_WAY:  return STR_BOTORDER_ON_WAY;
    case BOT_ORDER_STATE_WORKING: return STR_BOTORDER_WORKING;
    case BOT_ORDER_STATE_CHASING: return STR_BOTORDER_CHASING;
    case BOT_ORDER_STATE_PAUSED:
        switch (reason) {
        case BOT_ORDER_REASON_REFUEL:  return STR_BOTORDER_REFUELLING;
        case BOT_ORDER_REASON_COVER:   return STR_BOTORDER_COVER;
        case BOT_ORDER_REASON_BUILDER: return STR_BOTORDER_BUILDER;
        case BOT_ORDER_REASON_STUCK:   return STR_BOTORDER_STUCK;
        default:                       return STR_BOTORDER_BUSY;
        }
    default:
        switch (reason) {
        case BOT_ORDER_REASON_DONE:      return STR_BOTORDER_DONE;
        case BOT_ORDER_REASON_LAPSED:    return STR_BOTORDER_LAPSED;
        case BOT_ORDER_REASON_DIED:      return STR_BOTORDER_DIED;
        case BOT_ORDER_REASON_CANCELLED: return STR_BOTORDER_CANCELLED;
        case BOT_ORDER_REASON_SWITCHED:  return STR_BOTORDER_SWITCHED;
        case BOT_ORDER_REASON_LOST:      return STR_BOTORDER_LOST;
        case BOT_ORDER_REASON_STUCK:     return STR_BOTORDER_NO_WAY;
        default:                         return STR_BOTORDER_STOPPED;
        }
    }
}

/* Blue for coming, green for there or done, amber for held up, and red for
 * an order that will not be done. */
static inline void botOrderColour(unsigned char state, unsigned char reason,
                                  unsigned char rgb[3]) {
    static const unsigned char blue[3]  = { 90, 200, 255 };
    static const unsigned char green[3] = { 90, 225, 115 };
    static const unsigned char amber[3] = { 255, 200, 50 };
    static const unsigned char red[3]   = { 255, 110, 95 };
    const unsigned char *c = red;
    int i;
    if (state == BOT_ORDER_STATE_ON_WAY || state == BOT_ORDER_STATE_CHASING) {
        c = blue;
    } else if (state == BOT_ORDER_STATE_WORKING ||
               (state == BOT_ORDER_STATE_ENDED &&
                reason == BOT_ORDER_REASON_DONE)) {
        c = green;
    } else if (state == BOT_ORDER_STATE_PAUSED) {
        c = amber;
    }
    for (i = 0; i < 3; i++) rgb[i] = c[i];
}

#endif /* WINBOLO_BOT_ORDER_TEXT_H */
