/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
*Name:          Post-Game Coach
*Filename:      post_game_coach.h
*Purpose:
*  The numbers behind the recap's Post-Game Coach view: how a
*  two-sided round went as stages (the opening, the pillbox
*  war and its pill lines, bases closed off), each side's
*  spikes, and why a pill line broke.
*
*  coachRoundDerive reads one round's recording, the log.dat
*  and attribution.trk members of a .wbv already inflated,
*  and fills a CoachRound. It is a pure pass: no globals, no
*  simulation and no viewer decoder, so it may run on a
*  worker thread while the embedded viewer plays the same
*  bytes. coachRoundFromWbv (post_game_coach_zip.c) inflates the
*  members first.
*
*  Side 0 is always the viewer's side and side 1 the other.
*  Times are milliseconds from the round's start, the base
*  lvEmbedSeekToClip takes.
*********************************************************/

#ifndef POST_GAME_COACH_H
#define POST_GAME_COACH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COACH_SLOTS            16
#define COACH_NAME_LEN         36
#define COACH_SAMPLE_MS        5000u
#define COACH_SAMPLES_MAX      1440   /* two hours at one sample every 5 s */
#define COACH_MINUTES_MAX      120
#define COACH_LINE_EVENTS_MAX  24
#define COACH_SPIKES_MAX       12
#define COACH_DEAD_MARKS_MAX   16
#define COACH_NONE_MS          0xFFFFFFFFu

/* Why there is no coaching for a recording. */
typedef enum {
    COACH_OK = 0,
    COACH_FAIL_FORMAT,        /* not a framed log, or cut short before a round */
    COACH_FAIL_NO_TRACK,      /* no attribution track, so no sides and no captures,
                                 or a log from before there was one */
    COACH_FAIL_NOT_CLASSIC,   /* an open game or a scenario's round */
    COACH_FAIL_SIDES,         /* not exactly two sides */
    COACH_FAIL_VIEWER,        /* the viewer is on neither side */
    COACH_FAIL_SHORT,         /* under a minute of play */
    COACH_FAIL_MEMORY
} CoachFail;

/* What happened to a pill line. */
typedef enum {
    COACH_LINE_FORMED = 1,
    COACH_LINE_BROKEN,        /* it went and the other side ended up with its pillboxes */
    COACH_LINE_ENDED,         /* it stopped being a line and its owner kept the pillboxes:
                              lifted, moved, or the front moved away from it */
    COACH_LINE_REFORMED
} CoachLineKind;

typedef struct {
    uint32_t ms;
    uint8_t  kind;         /* CoachLineKind */
    uint8_t  x, y;         /* the line's middle */
    uint8_t  span;         /* map squares the line's pillboxes cover, the widest way */
} CoachLineEvent;

/* Who ended up with a pillbox. */
typedef enum {
    COACH_TAKER_STANDING = 0, /* still there at the end of the round */
    COACH_TAKER_OWN,          /* its own side took it back */
    COACH_TAKER_ENEMY,        /* the other side kept it */
    COACH_TAKER_DEAD          /* shot down and left where it fell */
} CoachTaker;

/* A pillbox put down in reach of an enemy base. */
typedef struct {
    uint32_t ms;
    uint32_t lifeMs;       /* how long it stood */
    uint8_t  x, y;
    uint8_t  beside;       /* right beside the base, not just in reach */
    uint8_t  alone;        /* none of its side's pillboxes close by */
    uint8_t  enemyPills;   /* enemy pillboxes that reach it */
    uint8_t  taker;        /* CoachTaker */
} CoachSpike;

/* How a cause of a broken line reads on the card. */
typedef enum {
    COACH_CAUSE_HIDDEN = 0,   /* nothing worth saying */
    COACH_CAUSE_COST,         /* this cost the line */
    COACH_CAUSE_SMALL,        /* a small part */
    COACH_CAUSE_FINE          /* this was fine */
} CoachCauseTag;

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
    uint8_t  weakX[COACH_SLOTS], weakY[COACH_SLOTS]; /* where the weak ones were, weakPills of them */
    uint8_t  tagTanks;         /* CoachCauseTag for each cause */
    uint8_t  tagThin;
    uint8_t  tagLosses;
    uint8_t  tagBases;
} CoachWhy;

typedef struct {
    uint8_t  present;
    uint8_t  side;             /* 0 the viewer's, 1 the other */
    uint8_t  isBot;
    char     name[COACH_NAME_LEN];
    uint16_t pillsTaken;       /* pillboxes captured, from anyone */
    uint16_t basesTaken;
    uint16_t pillsPlaced;
    uint16_t tanksLost;
    uint16_t buildersLost;
    uint16_t heatHits;         /* shots at their own side's standing pillboxes, to heat them */
} CoachPlayer;

/* ── one player's own play (post_game_coach_player.c) ────────────── */

/* One thing the player themselves could fix. A death counts under one of
 * these at most, the first that fits. */
typedef enum {
    COACH_SELF_NONE = 0,
    COACH_SELF_WATER,      /* drowned */
    COACH_SELF_REFUEL,     /* went in range of a pillbox on low armour and it killed them */
    COACH_SELF_MANY,       /* killed by a pillbox with several in range */
    COACH_SELF_NOTHING,    /* hit again and again by pillboxes, damaged none, died */
    COACH_SELF_STAY,       /* stayed in range on very low armour and died */
    COACH_SELF_SOONER,     /* a long time before their first hit on a pillbox */
    COACH_SELF_COUNT
} CoachSelfFix;

/* One thing the player did well. */
typedef enum {
    COACH_SELF_WELL_NONE = 0,
    COACH_SELF_WELL_KILLS, /* shot down pillboxes and lived */
    COACH_SELF_WELL_PICKUP,/* the pillboxes they shot down were picked up by their side */
    COACH_SELF_WELL_STEALS,/* took pillboxes from the other side */
    COACH_SELF_WELL_LIFE,  /* a long life */
    COACH_SELF_WELL_START, /* an early first hit on a pillbox */
    COACH_SELF_WELL_COUNT
} CoachSelfWell;

#define COACH_SELF_PILLS_MAX 6

/* How often something happened, and the worst (or best) time it did. */
typedef struct {
    uint16_t count;
    uint16_t value;        /* the worst one's number: armour, pillboxes, hits or seconds */
    uint32_t ms;           /* when the worst one ended, a death for most */
    uint32_t fromMs;       /* when it began */
    uint8_t  x, y;         /* where; 0 when the recording does not say */
    uint8_t  nPills;       /* the pillboxes in range then */
    uint8_t  pillX[COACH_SELF_PILLS_MAX], pillY[COACH_SELF_PILLS_MAX];
} CoachSelfThing;

typedef struct {
    uint8_t  present;
    uint8_t  hasArmour;        /* the recording says how much armour the tank had */
    uint8_t  slot;
    uint32_t aliveMs;
    uint16_t deaths;
    uint32_t firstHitMs;       /* from their first moment on the map; COACH_NONE_MS if never */
    uint32_t longestLifeMs;
    uint16_t attacks;          /* times in range of a pillbox */
    uint16_t pillsShotDown;    /* not their own side's */
    CoachSelfThing fix[COACH_SELF_COUNT];
    CoachSelfThing well[COACH_SELF_WELL_COUNT];
} CoachSelf;

/* A count out of a total, for a row that is a share. */
typedef struct {
    uint16_t num, den;
} CoachShare;

typedef struct {
    uint8_t  fail;                 /* CoachFail; everything below is zero unless COACH_OK */
    uint8_t  sideSize[2];          /* tanks on each side, AI players included */
    uint8_t  equalSides;           /* 1, 2 or 3 when both sides have that many; else 0 */
    int8_t   winner;               /* 0 the viewer's side, 1 the other, -1 nobody */
    uint8_t  logVersion;
    uint8_t  pillRange;            /* map squares a pillbox reaches */
    uint32_t durMs;

    /* One sample every COACH_SAMPLE_MS. */
    uint16_t nSamples;
    uint8_t  pills[2][COACH_SAMPLES_MAX];      /* live pillboxes on the map */
    uint8_t  bases[2][COACH_SAMPLES_MAX];
    uint8_t  safeBases[2][COACH_SAMPLES_MAX];  /* bases no enemy pillbox reaches */
    uint8_t  linePills[2][COACH_SAMPLES_MAX];  /* pillboxes in the side's pill line */
    uint16_t nMinutes;
    uint8_t  steals[2][COACH_MINUTES_MAX];     /* pillboxes taken from the other side, each minute */

    /* Stages. */
    uint32_t openEndMs;            /* the first pillbox taken from the other side; durMs if none */
    uint8_t  openX, openY;         /* where that pillbox was; 0 if none */
    uint8_t  basesAtOpen[2];
    uint8_t  pillsAtOpen[2];
    uint8_t  nLineEvents[2];
    CoachLineEvent lineEvents[2][COACH_LINE_EVENTS_MAX];
    uint32_t lineFormedMs[2];      /* COACH_NONE_MS when the side never had a line */
    uint32_t lineBrokenMs[2];      /* the side's line first broken; COACH_NONE_MS if never */
    uint8_t  lineMax[2];           /* most pillboxes the line held before then */
    uint8_t  stealsNearBreak[2];   /* pillboxes each side took around the first break */
    uint32_t closedMs[2];          /* the side down to two safe bases or fewer for a minute,
                                      with an enemy pillbox reaching at least one of its bases */
    uint8_t  basesAtClosed[2];     /* bases the side still owned then */
    uint8_t  safeAtClosed[2];
    uint8_t  closedX[2], closedY[2];   /* one of the side's bases an enemy pillbox reached then */
    uint8_t  nClosedPills[2];      /* the enemy pillboxes that reached the side's bases then */
    uint8_t  closedPillX[2][COACH_SLOTS], closedPillY[2][COACH_SLOTS];

    /* Spikes, each side's own. */
    uint8_t  nSpikes[2];
    CoachSpike spikes[2][COACH_SPIKES_MAX];

    /* The rows of "How each stage went", each side's own. */
    CoachShare stealShare[2];   /* of all pillboxes taken from the other side, this side's */
    CoachShare deadLost[2];     /* own pillboxes shot down by the enemy, kept by the enemy */
    uint32_t deadLostMs[2];        /* the first of those shot down; COACH_NONE_MS if none */
    uint8_t  deadLostX[2], deadLostY[2];
    uint8_t  nDeadKept[2];         /* of deadLost's kept ones, how many have a place below */
    uint8_t  deadKeptX[2][COACH_DEAD_MARKS_MAX], deadKeptY[2][COACH_DEAD_MARKS_MAX]; /* where each was shot down */
    CoachShare lonePlaced[2];   /* pillboxes put down in enemy reach, with none of its own close */
    CoachShare fewSafe[2];      /* samples like that, of those after minute two */
    CoachShare spikesDown[2];   /* spikes that stood under a minute */

    /* Heating: each side's shots at its own pillboxes that were not low on
     * armour. Not drawn yet. */
    uint16_t heatHits[2];

    CoachWhy why;
    CoachWhy ownLine;           /* the same for the viewer's own line, when it broke */
    CoachPlayer players[COACH_SLOTS];
    CoachSelf   self;              /* the viewer's own play */
} CoachRound;

/* What coachRoundDerive needs besides the recording. */
typedef struct {
    const char *viewerName;   /* the viewer's player name; the side it is on is side 0 */
    int         pillRange;    /* map squares a pillbox reaches when the recording does not say; 0 = classic */
    bool        bySlot;       /* the viewer is slot, not viewerName */
    int         slot;         /* bySlot: a player's slot; -1 for the first with a tank */
} CoachOptions;

/* Fills *out from one round's log.dat and attribution.trk. Returns true and
 * leaves out->fail COACH_OK when there is coaching; false with the reason in
 * out->fail otherwise. rulesJson is the scripts.json member's text or NULL. */
bool coachRoundDerive(const uint8_t *logDat, size_t logLen,
                    const uint8_t *track, size_t trackLen,
                    const char *rulesJson,
                    const CoachOptions *opt, CoachRound *out);

/* The same from the bytes of a whole .wbv (post_game_coach_zip.c). */
bool coachRoundFromWbv(const uint8_t *wbv, size_t wbvLen,
                     const CoachOptions *opt, CoachRound *out);

/* The winning sides' range for one row, read from data/post_game_coach_bands.txt. */
typedef struct {
    uint8_t have;             /* 0 when the file gave no range for this row */
    uint8_t lowPct, midPct, highPct;   /* quartiles of winning sides, 0..100 */
} CoachBand;

typedef enum {
    COACH_BAND_STEAL_SHARE = 0,
    COACH_BAND_DEAD_LOST,
    COACH_BAND_FEW_SAFE,
    COACH_BAND_COUNT
} CoachBandRow;

typedef struct {
    uint8_t      loaded;
    uint32_t     games[4];                        /* games behind each shape; [1] 1v1 .. [3] 3v3 */
    CoachBand band[4][COACH_BAND_COUNT];          /* by players a side, 1..3 */
} CoachBands;

/* Reads the bands file's text ("key=value" lines). Unknown keys are skipped.
 * Returns false when the text holds no band at all. */
bool coachBandsParse(const char *text, size_t len, CoachBands *out);

/* ── the coach (post_game_coach_pages.c) ───────────────────────────────── */

/* One thing the viewer's side could fix. */
typedef enum {
    COACH_FIX_NONE = 0,
    COACH_FIX_LINE_THIN,      /* its pill line broke, and the line was thin */
    COACH_FIX_LINE_TANKS,     /* ... and it was outnumbered or absent at the line */
    COACH_FIX_LINE_BASES,     /* ... and it had no safe base near the line */
    COACH_FIX_LINE_BUILDERS,  /* ... and it lost builders in the last minute */
    COACH_FIX_NO_LINE,        /* the other side formed a pill line and it never did */
    COACH_FIX_DEAD_PILLS,     /* the enemy kept most of the pillboxes it shot down */
    COACH_FIX_CLOSED,         /* its bases were closed off */
    COACH_FIX_LONE_SPIKES,    /* spikes put down alone and gone inside a minute */
    COACH_FIX_OPENING,        /* it came out of the opening well behind */
    COACH_FIX_COUNT
} CoachFix;

/* One thing the viewer's side did that winning sides do. */
typedef enum {
    COACH_WELL_NONE = 0,
    COACH_WELL_BROKE_LINE,    /* it broke the other side's pill line */
    COACH_WELL_LINE_HELD,     /* it had a pill line and it was never broken */
    COACH_WELL_KEPT_DEAD,     /* it got most of its shot-down pillboxes back */
    COACH_WELL_CLOSED,        /* it closed off the other side's bases */
    COACH_WELL_STEALS,        /* it took more pillboxes than it lost */
    COACH_WELL_OPENING,       /* it came out of the opening level or ahead */
    COACH_WELL_SPIKE,         /* a spike of its own stood for three minutes or more */
    COACH_WELL_COUNT
} CoachWell;

#define COACH_FIX_MAX   3
#define COACH_WELL_MAX  2

typedef struct {
    uint8_t  kind;         /* CoachFix or CoachWell; 0 when it does not apply */
    uint8_t  variant;      /* COACH_FIX_LINE_TANKS: 1 when nobody was there, 0 when outnumbered */
    uint8_t  x, y;         /* where to watch; 0 when there is nowhere */
    uint8_t  span;         /* map squares what happened there covers, the widest way; 0 for one spot */
    uint8_t  lostIn10;     /* fixes: of ten recorded sides this happened to, how many lost */
    uint16_t score;        /* how much it cost: the weight times how badly it happened */
    uint32_t ms;           /* when to watch from; COACH_NONE_MS when there is no moment */
    uint32_t atMs;         /* the time the page names */
    uint32_t spanMs;       /* COACH_WELL_SPIKE: how long it stood; the length of a life or the wait
                              before a first hit on the player's own pages */
    uint16_t a, b;         /* the two counts the page names */
} CoachItem;

typedef struct {
    uint8_t self;                 /* the pages are on the player's own play: the kinds are
                                     CoachSelfFix and CoachSelfWell */
    uint8_t nFix;
    CoachItem fix[COACH_FIX_MAX];    /* biggest first */
    uint8_t nWell;
    CoachItem well[COACH_WELL_MAX];  /* strongest first */
} CoachPages;

/* Every candidate, indexed by kind: kind is 0 in the ones that did not happen
 * in this round or that the recorded games say make no difference. */
void coachPagesCandidates(const CoachRound *g, CoachItem fixes[COACH_FIX_COUNT],
                             CoachItem wells[COACH_WELL_COUNT]);

/* The pages: up to three fixes for a side that did not win and one for a side
 * that did, and up to two things that went well. */
void coachPagesBuild(const CoachRound *g, CoachPages *out);

/* The pages on the viewer's own play, from g->self: what cost them most often,
 * then what they did well. On a fix, a is the worst one's number (CoachSelfThing
 * value) and b is how many times it happened. */
void coachSelfPagesBuild(const CoachRound *g, CoachPages *out);

/* How many more of a hundred players lost with a CoachSelfFix than without. */
int coachSelfFixWeight(int fix);

/* The weight a candidate is ranked by; 0 when it is never shown. */
int coachFixWeight(int fix);
int coachWellWeight(int well);

#ifdef __cplusplus
}
#endif

#endif /* POST_GAME_COACH_H */
