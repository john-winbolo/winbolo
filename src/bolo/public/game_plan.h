/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
*Name:          Game Plan
*Filename:      game_plan.h
*Purpose:
*  The numbers behind the recap's Game plan view: how a
*  two-sided round went as stages (the opening, the pillbox
*  war and its pill lines, bases closed off), each side's
*  spikes, and why a pill line broke.
*
*  gamePlanDerive reads one round's recording, the log.dat
*  and attribution.trk members of a .wbv already inflated,
*  and fills a GamePlan. It is a pure pass: no globals, no
*  simulation and no viewer decoder, so it may run on a
*  worker thread while the embedded viewer plays the same
*  bytes. gamePlanFromWbv (game_plan_zip.c) inflates the
*  members first.
*
*  Side 0 is always the viewer's side and side 1 the other.
*  Times are milliseconds from the round's start, the base
*  lvEmbedSeekToClip takes.
*********************************************************/

#ifndef GAME_PLAN_H
#define GAME_PLAN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GP_SLOTS            16
#define GP_NAME_LEN         36
#define GP_SAMPLE_MS        5000u
#define GP_SAMPLES_MAX      1440   /* two hours at one sample every 5 s */
#define GP_MINUTES_MAX      120
#define GP_LINE_EVENTS_MAX  24
#define GP_SPIKES_MAX       12
#define GP_DEAD_MARKS_MAX   16
#define GP_NONE_MS          0xFFFFFFFFu

/* Why there is no plan for a recording. */
typedef enum {
    GP_OK = 0,
    GP_FAIL_FORMAT,        /* not a framed log, or cut short before a round */
    GP_FAIL_NO_TRACK,      /* no attribution track, so no sides and no captures */
    GP_FAIL_NOT_CLASSIC,   /* an open game or a scenario's round */
    GP_FAIL_SIDES,         /* not exactly two sides */
    GP_FAIL_VIEWER,        /* the viewer is on neither side */
    GP_FAIL_SHORT,         /* under a minute of play */
    GP_FAIL_MEMORY
} GamePlanFail;

/* What happened to a pill line. */
typedef enum {
    GP_LINE_FORMED = 1,
    GP_LINE_BROKEN,        /* it went and the other side ended up with its pillboxes */
    GP_LINE_ENDED,         /* it stopped being a line and its owner kept the pillboxes:
                              lifted, moved, or the front moved away from it */
    GP_LINE_REFORMED
} GamePlanLineKind;

typedef struct {
    uint32_t ms;
    uint8_t  kind;         /* GamePlanLineKind */
    uint8_t  x, y;         /* the line's middle */
    uint8_t  span;         /* map squares the line's pillboxes cover, the widest way */
} GamePlanLineEvent;

/* Who ended up with a pillbox. */
typedef enum {
    GP_TAKER_STANDING = 0, /* still there at the end of the round */
    GP_TAKER_OWN,          /* its own side took it back */
    GP_TAKER_ENEMY,        /* the other side kept it */
    GP_TAKER_DEAD          /* shot down and left where it fell */
} GamePlanTaker;

/* A pillbox put down in reach of an enemy base. */
typedef struct {
    uint32_t ms;
    uint32_t lifeMs;       /* how long it stood */
    uint8_t  x, y;
    uint8_t  beside;       /* right beside the base, not just in reach */
    uint8_t  alone;        /* none of its side's pillboxes close by */
    uint8_t  enemyPills;   /* enemy pillboxes that reach it */
    uint8_t  taker;        /* GamePlanTaker */
} GamePlanSpike;

/* How a cause of a broken line reads on the card. */
typedef enum {
    GP_CAUSE_HIDDEN = 0,   /* nothing worth saying */
    GP_CAUSE_COST,         /* this cost the line */
    GP_CAUSE_SMALL,        /* a small part */
    GP_CAUSE_FINE          /* this was fine */
} GamePlanCauseTag;

/* The last minute before a pill line broke. owner is the side whose line it
 * was: 0 when the viewer's line broke, 1 when the viewer's side broke the
 * other's. Defenders are owner's tanks, attackers the other side's. */
typedef struct {
    uint8_t  present;
    uint8_t  owner;
    uint32_t ms;               /* when it broke */
    uint32_t lineMs;           /* when the line stood at its fullest in the minute before */
    uint8_t  x, y;             /* the line's middle */
    uint8_t  span;             /* map squares the line's pillboxes cover, the widest way */
    uint8_t  linePills;        /* pillboxes in the line before the attack */
    uint8_t  weakPills;        /* of those, with one or none of their own close by */
    uint8_t  enemyPills;       /* attackers' pillboxes that reach the line */
    uint8_t  outnumberedPct;   /* share of the minute the attackers had more tanks there */
    uint8_t  noDefenderPct;    /* share of the minute no defender was there */
    uint16_t tailNoDefenderS;  /* seconds at the end with no defender there */
    uint8_t  tailAttackers;    /* most attackers there in those seconds */
    uint8_t  tanksLost;        /* defenders' tanks lost in the minute */
    uint8_t  tanksLostToPills; /* of those, to pillboxes */
    uint8_t  buildersLost;     /* defenders' builders lost in the minute */
    uint8_t  safeBasesNear;    /* defenders' safe bases near the line */
    uint8_t  safeBaseX, safeBaseY; /* the first of those; 0 when there was none */
    uint8_t  weakX[GP_SLOTS], weakY[GP_SLOTS]; /* where the weak ones were, weakPills of them */
    uint8_t  tagTanks;         /* GamePlanCauseTag for each cause */
    uint8_t  tagThin;
    uint8_t  tagLosses;
    uint8_t  tagBases;
} GamePlanWhy;

typedef struct {
    uint8_t  present;
    uint8_t  side;             /* 0 the viewer's, 1 the other */
    uint8_t  isBot;
    char     name[GP_NAME_LEN];
    uint16_t pillsTaken;       /* pillboxes captured, from anyone */
    uint16_t basesTaken;
    uint16_t pillsPlaced;
    uint16_t tanksLost;
    uint16_t buildersLost;
    uint16_t heatHits;         /* shots at their own side's standing pillboxes, to heat them */
} GamePlanPlayer;

/* A count out of a total, for a row that is a share. */
typedef struct {
    uint16_t num, den;
} GamePlanShare;

typedef struct {
    uint8_t  fail;                 /* GamePlanFail; everything below is zero unless GP_OK */
    uint8_t  sideSize[2];          /* tanks on each side, AI players included */
    uint8_t  equalSides;           /* 1, 2 or 3 when both sides have that many; else 0 */
    int8_t   winner;               /* 0 the viewer's side, 1 the other, -1 nobody */
    uint8_t  logVersion;
    uint8_t  pillRange;            /* map squares a pillbox reaches */
    uint32_t durMs;

    /* One sample every GP_SAMPLE_MS. */
    uint16_t nSamples;
    uint8_t  pills[2][GP_SAMPLES_MAX];      /* live pillboxes on the map */
    uint8_t  bases[2][GP_SAMPLES_MAX];
    uint8_t  safeBases[2][GP_SAMPLES_MAX];  /* bases no enemy pillbox reaches */
    uint8_t  linePills[2][GP_SAMPLES_MAX];  /* pillboxes in the side's pill line */
    uint16_t nMinutes;
    uint8_t  steals[2][GP_MINUTES_MAX];     /* pillboxes taken from the other side, each minute */

    /* Stages. */
    uint32_t openEndMs;            /* the first pillbox taken from the other side; durMs if none */
    uint8_t  openX, openY;         /* where that pillbox was; 0 if none */
    uint8_t  basesAtOpen[2];
    uint8_t  pillsAtOpen[2];
    uint8_t  nLineEvents[2];
    GamePlanLineEvent lineEvents[2][GP_LINE_EVENTS_MAX];
    uint32_t lineFormedMs[2];      /* GP_NONE_MS when the side never had a line */
    uint32_t lineBrokenMs[2];      /* the side's line first broken; GP_NONE_MS if never */
    uint8_t  lineMax[2];           /* most pillboxes the line held before then */
    uint8_t  stealsNearBreak[2];   /* pillboxes each side took around the first break */
    uint32_t closedMs[2];          /* the side down to two safe bases or fewer for a minute,
                                      with an enemy pillbox reaching at least one of its bases */
    uint8_t  basesAtClosed[2];     /* bases the side still owned then */
    uint8_t  safeAtClosed[2];
    uint8_t  closedX[2], closedY[2];   /* one of the side's bases an enemy pillbox reached then */
    uint8_t  nClosedPills[2];      /* the enemy pillboxes that reached the side's bases then */
    uint8_t  closedPillX[2][GP_SLOTS], closedPillY[2][GP_SLOTS];

    /* Spikes, each side's own. */
    uint8_t  nSpikes[2];
    GamePlanSpike spikes[2][GP_SPIKES_MAX];

    /* The rows of "How each stage went", each side's own. */
    GamePlanShare stealShare[2];   /* of all pillboxes taken from the other side, this side's */
    GamePlanShare deadLost[2];     /* own pillboxes shot down by the enemy, kept by the enemy */
    uint32_t deadLostMs[2];        /* the first of those shot down; GP_NONE_MS if none */
    uint8_t  deadLostX[2], deadLostY[2];
    uint8_t  nDeadKept[2];         /* of deadLost's kept ones, how many have a place below */
    uint8_t  deadKeptX[2][GP_DEAD_MARKS_MAX], deadKeptY[2][GP_DEAD_MARKS_MAX]; /* where each was shot down */
    GamePlanShare lonePlaced[2];   /* pillboxes put down in enemy reach, with none of its own close */
    GamePlanShare fewSafe[2];      /* samples like that, of those after minute two */
    GamePlanShare spikesDown[2];   /* spikes that stood under a minute */

    /* Heating: each side's shots at its own pillboxes that were not low on
     * armour. Not drawn yet. */
    uint16_t heatHits[2];

    GamePlanWhy why;
    GamePlanWhy ownLine;           /* the same for the viewer's own line, when it broke */
    GamePlanPlayer players[GP_SLOTS];
} GamePlan;

/* What gamePlanDerive needs besides the recording. */
typedef struct {
    const char *viewerName;   /* the viewer's player name; the side it is on is side 0 */
    int         pillRange;    /* map squares a pillbox reaches when the recording does not say; 0 = classic */
} GamePlanOptions;

/* Fills *out from one round's log.dat and attribution.trk. Returns true and
 * leaves out->fail GP_OK when there is a plan; false with the reason in
 * out->fail otherwise. rulesJson is the scripts.json member's text or NULL. */
bool gamePlanDerive(const uint8_t *logDat, size_t logLen,
                    const uint8_t *track, size_t trackLen,
                    const char *rulesJson,
                    const GamePlanOptions *opt, GamePlan *out);

/* The same from the bytes of a whole .wbv (game_plan_zip.c). */
bool gamePlanFromWbv(const uint8_t *wbv, size_t wbvLen,
                     const GamePlanOptions *opt, GamePlan *out);

/* The winning sides' range for one row, read from data/gameplan_bands.txt. */
typedef struct {
    uint8_t have;             /* 0 when the file gave no range for this row */
    uint8_t lowPct, midPct, highPct;   /* quartiles of winning sides, 0..100 */
} GamePlanBand;

typedef enum {
    GP_BAND_STEAL_SHARE = 0,
    GP_BAND_DEAD_LOST,
    GP_BAND_FEW_SAFE,
    GP_BAND_COUNT
} GamePlanBandRow;

typedef struct {
    uint8_t      loaded;
    uint32_t     games[4];                        /* games behind each shape; [1] 1v1 .. [3] 3v3 */
    GamePlanBand band[4][GP_BAND_COUNT];          /* by players a side, 1..3 */
} GamePlanBands;

/* Reads the bands file's text ("key=value" lines). Unknown keys are skipped.
 * Returns false when the text holds no band at all. */
bool gamePlanBandsParse(const char *text, size_t len, GamePlanBands *out);

/* ── the coach (game_plan_coach.c) ───────────────────────────────── */

/* One thing the viewer's side could fix. */
typedef enum {
    GP_FIX_NONE = 0,
    GP_FIX_LINE_THIN,      /* its pill line broke, and the line was thin */
    GP_FIX_LINE_TANKS,     /* ... and it was outnumbered or absent at the line */
    GP_FIX_LINE_BASES,     /* ... and it had no safe base near the line */
    GP_FIX_LINE_BUILDERS,  /* ... and it lost builders in the last minute */
    GP_FIX_NO_LINE,        /* the other side formed a pill line and it never did */
    GP_FIX_DEAD_PILLS,     /* the enemy kept most of the pillboxes it shot down */
    GP_FIX_CLOSED,         /* its bases were closed off */
    GP_FIX_LONE_SPIKES,    /* spikes put down alone and gone inside a minute */
    GP_FIX_OPENING,        /* it came out of the opening well behind */
    GP_FIX_COUNT
} GamePlanFix;

/* One thing the viewer's side did that winning sides do. */
typedef enum {
    GP_WELL_NONE = 0,
    GP_WELL_BROKE_LINE,    /* it broke the other side's pill line */
    GP_WELL_LINE_HELD,     /* it had a pill line and it was never broken */
    GP_WELL_KEPT_DEAD,     /* it got most of its shot-down pillboxes back */
    GP_WELL_CLOSED,        /* it closed off the other side's bases */
    GP_WELL_STEALS,        /* it took more pillboxes than it lost */
    GP_WELL_OPENING,       /* it came out of the opening level or ahead */
    GP_WELL_SPIKE,         /* a spike of its own stood for three minutes or more */
    GP_WELL_COUNT
} GamePlanWell;

#define GP_COACH_FIX_MAX   3
#define GP_COACH_WELL_MAX  2

typedef struct {
    uint8_t  kind;         /* GamePlanFix or GamePlanWell; 0 when it does not apply */
    uint8_t  variant;      /* GP_FIX_LINE_TANKS: 1 when nobody was there, 0 when outnumbered */
    uint8_t  x, y;         /* where to watch; 0 when there is nowhere */
    uint8_t  span;         /* map squares what happened there covers, the widest way; 0 for one spot */
    uint8_t  lostIn10;     /* fixes: of ten recorded sides this happened to, how many lost */
    uint16_t score;        /* how much it cost: the weight times how badly it happened */
    uint32_t ms;           /* when to watch from; GP_NONE_MS when there is no moment */
    uint32_t atMs;         /* the time the page names */
    uint32_t spanMs;       /* GP_WELL_SPIKE: how long it stood */
    uint16_t a, b;         /* the two counts the page names */
} GamePlanCoachItem;

typedef struct {
    uint8_t nFix;
    GamePlanCoachItem fix[GP_COACH_FIX_MAX];    /* biggest first */
    uint8_t nWell;
    GamePlanCoachItem well[GP_COACH_WELL_MAX];  /* strongest first */
} GamePlanCoach;

/* Every candidate, indexed by kind: kind is 0 in the ones that did not happen
 * in this round or that the recorded games say make no difference. */
void gamePlanCoachCandidates(const GamePlan *g, GamePlanCoachItem fixes[GP_FIX_COUNT],
                             GamePlanCoachItem wells[GP_WELL_COUNT]);

/* The pages: up to three fixes for a side that did not win and one for a side
 * that did, and up to two things that went well. */
void gamePlanCoach(const GamePlan *g, GamePlanCoach *out);

/* The weight a candidate is ranked by; 0 when it is never shown. */
int gamePlanCoachFixWeight(int fix);
int gamePlanCoachWellWeight(int well);

#ifdef __cplusplus
}
#endif

#endif /* GAME_PLAN_H */
