/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * post_game_coach_work.h — what the Post-Game Coach's reader
 * (post_game_coach.c) gathers from a recording, shared with the checks on one
 * player's own play (post_game_coach_player.c). Not for anything else.
 */

#ifndef POST_GAME_COACH_WORK_H
#define POST_GAME_COACH_WORK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "post_game_coach.h"

#define COACH_FRAME_MS        200u
#define COACH_ARMOUR_UNKNOWN  255

enum { PILL_ON_MAP = 0, PILL_IN_TANK = 1, PILL_DEAD = 2 };

typedef struct {
    uint32_t ms;
    uint8_t  owner;   /* slot, or NEUTRAL */
    uint8_t  state;
    uint8_t  x, y;
} PillCh;

typedef struct {
    uint32_t ms;
    uint8_t  owner;
} BaseCh;

typedef struct {
    uint32_t ms;
    uint8_t  armour;
} ArmourCh;

typedef struct {
    uint32_t ms;
    uint8_t  a, b, c, d, x, y;
} TrkEv;

typedef struct {
    TrkEv *v;
    int    n, cap;
} TrkList;

typedef struct {
    uint32_t tick, ms;
} Anchor;

typedef struct {
    uint8_t  n;         /* pillboxes in the side's line */
    uint16_t mask;      /* which ones */
    float    cx, cy;    /* their middle; valid when n > 0 */
    uint8_t  span;      /* map squares they cover, the widest way */
} LineSample;

/* Where a tank was and its armour, once every COACH_FRAME_MS. */
typedef struct {
    uint8_t x, y;      /* 0 = no tank on the map */
    uint8_t sub;
    uint8_t armour;    /* COACH_ARMOUR_UNKNOWN when the log had not given it */
} TankFrame;

typedef struct {
    /* decode state */
    const uint8_t *d;
    size_t   len, p;
    uint8_t  ver;
    uint8_t  gameType;
    uint8_t  voteSlot, voteTeam;    /* who started the surrender vote now open, and for which team */
    bool     surrendered;           /* a surrender vote passed */
    uint8_t  surrenderSlot, surrenderTeam;
    bool     started;
    bool     bad;
    bool     oom;
    uint64_t ticks;
    uint32_t startAbsMs;
    uint32_t endMs;                 /* round-relative */

    int      nPills, nBases;
    uint8_t  pillCur[COACH_SLOTS][5];  /* x, y, owner, armour, inTank */
    uint8_t  baseCur[COACH_SLOTS][3];  /* x, y, owner */
    PillCh  *pch[COACH_SLOTS];
    int      pchN[COACH_SLOTS], pchCap[COACH_SLOTS];
    BaseCh  *bch[COACH_SLOTS];
    int      bchN[COACH_SLOTS], bchCap[COACH_SLOTS];
    ArmourCh *ach[COACH_SLOTS];        /* each pillbox's armour, as it changed */
    int      achN[COACH_SLOTS], achCap[COACH_SLOTS];

    uint8_t  tankX[COACH_SLOTS], tankY[COACH_SLOTS];   /* 0 = no tank on the map */
    uint8_t  tankSub[COACH_SLOTS];     /* the place inside the square, x and y in sixteenths */
    uint8_t  tankArmour[COACH_SLOTS];  /* COACH_ARMOUR_UNKNOWN until the log gives it */
    TankFrame *frames;                 /* [frame * COACH_SLOTS + slot] */
    int      nFrames, capFrames;
    uint8_t *tx, *ty;               /* [slot * COACH_SECONDS_MAX + second] */
    uint32_t nSecs;
    bool     seen[COACH_SLOTS];

    Anchor  *anchors;
    int      nAnchors, capAnchors;
    TrkList  logKills;              /* the log's own kill events: ms, and the slot killed in a */
    int      pillRange;

    /* track */
    uint8_t  team[COACH_SLOTS], isBot[COACH_SLOTS];
    char     name[COACH_SLOTS][COACH_NAME_LEN];
    int8_t   side[COACH_SLOTS];
    TrkList  caps, kills, lgms, places, deadPills, pillHits, tankHits;

    LineSample *line[2];
} Work;

/* Fills g->self from what slot did in the round. */
void coachPlayerDerive(const Work *w, int slot, CoachSelf *out);

#endif /* POST_GAME_COACH_WORK_H */
