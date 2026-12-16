/*
 * Policy-driven viewport rects (test_view_policy_rects.c).
 *
 * serverSimBuildViewports builds each recipient's visibility set from the
 * server's per-category ViewPolicy: allied pillboxes, allied bases and allied
 * tanks each contribute a screen-sized rect under viewPolicyAlways, nothing by
 * sweep under viewPolicyOff and viewPolicyKey, and under viewPolicyDecay only
 * while the recipient's proximity clock for that item is unexpired. A client
 * with no tank keeps a rect at its last known position rather than seeing the
 * whole map. What a claimed key view adds on top is test_view_state.c's.
 *
 * The same rects decide which pill squares a recipient is shown. A pill inside
 * one of them reports its real square with the position-current bit set; one
 * outside every rect reports the square that recipient was last given, bit
 * clear, while its owner, armour and in-tank flag stay real and keep arriving.
 * Cases 6 to 9 read that back out of a built snapshot and out of the
 * EVENT_PILL_UPDATE the builder reshapes, including the advantage-brain
 * exemption.
 *
 * Every case drives ut_make_running_sim and pokes the GameSim directly (the
 * unittests profile permits T2-internal access), then reads the result back
 * through inAnyViewport.
 */

#include <string.h>

#include "global.h"
#include "client_command.h"         /* VIEW_KIND_* */
#include "server_sim.h"
#include "server_sim_internal.h"   /* serverSimBuildViewports / ViewportRect / view state */
#include "game_sim.h"
#include "bolo_map.h"              /* mapSetPos — a square a pill can land on */
#include "tank.h"
#include "pillbox.h"
#include "bases.h"
#include "players.h"
#include "shells.h"                /* shellsAddItem */
#include "view_policy.h"
#include "test_harness.h"

/* The world centre of a map square. */
static WORLD vp_world(BYTE mapCoord) {
    return (WORLD)(((int)mapCoord << M_W_SHIFT_SIZE) + MAP_SQUARE_MIDDLE);
}

/* Hand every pill and base to nobody, so only what a case sets can produce a
 * rect regardless of what the loaded map ships with. */
static void vp_clear_owners(GameSim *gs) {
    BYTE n;
    BYTE i;

    n = pillsGetNumPills(&gs->pb);
    for (i = 0; i < n; i++) {
        gs->pb->item[i].owner  = NEUTRAL;
        gs->pb->item[i].inTank = FALSE;
    }
    n = basesGetNumBases(&gs->bs);
    for (i = 0; i < n; i++) {
        gs->bs->item[i].owner = NEUTRAL;
    }
}

/* Park a live tank on a map square. The death cases set deathWait afterwards. */
static void vp_place_tank(GameSim *gs, BYTE slot, BYTE mx, BYTE my) {
    tankSetWorld(gs, &gs->tanks[slot], vp_world(mx), vp_world(my), 0, false);
    gs->tanks[slot]->deathWait = 0;
}

/* Own a live pillbox at a map square. */
static void vp_place_pill(GameSim *gs, BYTE idx, BYTE owner, BYTE mx, BYTE my) {
    gs->pb->item[idx].owner  = owner;
    gs->pb->item[idx].armour = PILLS_MAX_ARMOUR;
    gs->pb->item[idx].inTank = FALSE;
    gs->pb->item[idx].x      = mx;
    gs->pb->item[idx].y      = my;
}

/* 1. Pills always, base off, ally always, with nobody allied: the rect set is
 *    the tank screen plus each live owned pillbox, and a dead pillbox
 *    contributes nothing. The case is about what "always" grants, so it sets
 *    the policies rather than leaning on what a fresh sim holds. */
int run_view_rects_default_baseline(void) {
    ServerSim *sim = ut_make_running_sim("P0");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");

    GameSim *gs = serverSimGetGameSim(sim);
    UT_ASSERT_MSG(gs != NULL, "serverSimGetGameSim returned NULL");
    UT_ASSERT_MSG(pillsGetNumPills(&gs->pb) >= 1,
                  "Everard map has no pills (%u) — test needs one",
                  pillsGetNumPills(&gs->pb));
    UT_ASSERT_MSG(gs->tanks[0] != NULL, "slot-0 tank not valid for positioning");

    serverSimSetViewPolicy(sim, viewCategoryPill, viewPolicyAlways,
                           VIEW_DECAY_DEFAULT_SECS);
    serverSimSetViewPolicy(sim, viewCategoryBase, viewPolicyOff,
                           VIEW_DECAY_DEFAULT_SECS);
    serverSimSetViewPolicy(sim, viewCategoryAlly, viewPolicyAlways,
                           VIEW_DECAY_DEFAULT_SECS);
    UT_ASSERT_MSG(serverSimGetViewPolicy(sim, viewCategoryPill) == viewPolicyAlways,
                  "pill policy is not always (%d)",
                  (int)serverSimGetViewPolicy(sim, viewCategoryPill));
    UT_ASSERT_MSG(serverSimGetViewPolicy(sim, viewCategoryBase) == viewPolicyOff,
                  "base policy is not off (%d)",
                  (int)serverSimGetViewPolicy(sim, viewCategoryBase));
    UT_ASSERT_MSG(serverSimGetViewPolicy(sim, viewCategoryAlly) == viewPolicyAlways,
                  "ally policy is not always (%d)",
                  (int)serverSimGetViewPolicy(sim, viewCategoryAlly));

    vp_clear_owners(gs);
    vp_place_tank(gs, 0, 50, 50);
    vp_place_pill(gs, 0, 0, 200, 200);

    ViewportRect vps[MAX_VIEWPORTS];
    int n = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(n == 2, "expected tank + one owned pill rect, got %d", n);
    UT_ASSERT_MSG(inAnyViewport(vps, n, 50, 50), "tank square not covered");
    UT_ASSERT_MSG(inAnyViewport(vps, n, 200, 200), "owned pill square not covered");
    UT_ASSERT_MSG(!inAnyViewport(vps, n, 125, 125),
                  "midpoint (125,125) should be outside both rects");

    /* A dead pillbox is not viewable, so it grants no rect. */
    gs->pb->item[0].armour = 0;
    n = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(n == 1, "dead pill should leave only the tank rect, got %d", n);
    UT_ASSERT_MSG(!inAnyViewport(vps, n, 200, 200),
                  "dead pill square must not be covered");

    serverSimDestroy(sim);
    return 0;
}

/* 2. viewPolicyAlways for bases and allies: an allied base and an allied live
 *    tank are covered; an enemy base, a neutral base, an enemy tank and a dead
 *    ally are not. */
int run_view_rects_always_base_ally(void) {
    ServerSim *sim = ut_make_running_sim("P0");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");
    serverSimAddPlayer(sim, 1, "P1", false);
    serverSimAddPlayer(sim, 2, "P2", false);

    GameSim *gs = serverSimGetGameSim(sim);
    UT_ASSERT_MSG(gs != NULL, "serverSimGetGameSim returned NULL");
    UT_ASSERT_MSG(basesGetNumBases(&gs->bs) >= 2,
                  "Everard map has < 2 bases (%u) — test needs two",
                  basesGetNumBases(&gs->bs));
    UT_ASSERT_MSG(gs->tanks[0] != NULL && gs->tanks[1] != NULL && gs->tanks[2] != NULL,
                  "slots 0/1/2 need tanks for positioning");

    vp_clear_owners(gs);
    playersAcceptAlliance(gs, &gs->plyrs, NEUTRAL, 0, 1, TRUE);
    UT_ASSERT_MSG(playersIsAllie(&gs->plyrs, 0, 1) == TRUE,
                  "players 0 and 1 should be allied for this test");
    UT_ASSERT_MSG(playersIsAllie(&gs->plyrs, 0, 2) != TRUE,
                  "players 0 and 2 must stay un-allied for the enemy cases");

    serverSimSetViewPolicy(sim, viewCategoryBase, viewPolicyAlways,
                           VIEW_DECAY_DEFAULT_SECS);
    serverSimSetViewPolicy(sim, viewCategoryAlly, viewPolicyAlways,
                           VIEW_DECAY_DEFAULT_SECS);

    vp_place_tank(gs, 0, 50, 50);
    vp_place_tank(gs, 1, 200, 50);    /* ally */
    vp_place_tank(gs, 2, 50, 200);    /* enemy */
    gs->bs->item[0].owner = 1;  gs->bs->item[0].x = 200; gs->bs->item[0].y = 200;
    gs->bs->item[1].owner = 2;  gs->bs->item[1].x = 20;  gs->bs->item[1].y = 220;

    ViewportRect vps[MAX_VIEWPORTS];
    int n = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(inAnyViewport(vps, n, 200, 200), "allied base square not covered");
    UT_ASSERT_MSG(!inAnyViewport(vps, n, 20, 220),
                  "enemy base square must not be covered");
    UT_ASSERT_MSG(inAnyViewport(vps, n, 200, 50), "allied tank square not covered");
    UT_ASSERT_MSG(!inAnyViewport(vps, n, 50, 200),
                  "enemy tank square must not be covered");

    /* A neutral base belongs to nobody, so it grants nothing either. */
    gs->bs->item[1].owner = NEUTRAL;
    n = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(!inAnyViewport(vps, n, 20, 220),
                  "neutral base square must not be covered");

    /* An ally waiting out its death does not show its surroundings. */
    gs->tanks[1]->deathWait = 10;
    n = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(!inAnyViewport(vps, n, 200, 50),
                  "dead ally square must not be covered");
    UT_ASSERT_MSG(inAnyViewport(vps, n, 200, 200),
                  "allied base square should still be covered");

    serverSimDestroy(sim);
    return 0;
}

/* 3. viewPolicyOff for all three categories: only the tank screen survives,
 *    with an allied pill, base and tank all present. */
int run_view_rects_off(void) {
    ServerSim *sim = ut_make_running_sim("P0");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");
    serverSimAddPlayer(sim, 1, "P1", false);

    GameSim *gs = serverSimGetGameSim(sim);
    UT_ASSERT_MSG(gs != NULL, "serverSimGetGameSim returned NULL");
    UT_ASSERT_MSG(pillsGetNumPills(&gs->pb) >= 1 && basesGetNumBases(&gs->bs) >= 1,
                  "test needs at least one pill and one base");
    UT_ASSERT_MSG(gs->tanks[0] != NULL && gs->tanks[1] != NULL,
                  "slots 0/1 need tanks for positioning");

    vp_clear_owners(gs);
    playersAcceptAlliance(gs, &gs->plyrs, NEUTRAL, 0, 1, TRUE);

    serverSimSetViewPolicy(sim, viewCategoryPill, viewPolicyOff, VIEW_DECAY_DEFAULT_SECS);
    serverSimSetViewPolicy(sim, viewCategoryBase, viewPolicyOff, VIEW_DECAY_DEFAULT_SECS);
    serverSimSetViewPolicy(sim, viewCategoryAlly, viewPolicyOff, VIEW_DECAY_DEFAULT_SECS);

    vp_place_tank(gs, 0, 50, 50);
    vp_place_tank(gs, 1, 200, 50);
    vp_place_pill(gs, 0, 0, 200, 200);
    gs->bs->item[0].owner = 1; gs->bs->item[0].x = 20; gs->bs->item[0].y = 220;

    ViewportRect vps[MAX_VIEWPORTS];
    int n = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(n == 1, "all categories off should leave one tank rect, got %d", n);
    UT_ASSERT_MSG(inAnyViewport(vps, n, 50, 50), "tank square not covered");
    UT_ASSERT_MSG(!inAnyViewport(vps, n, 200, 200), "owned pill square must not be covered");
    UT_ASSERT_MSG(!inAnyViewport(vps, n, 20, 220), "allied base square must not be covered");
    UT_ASSERT_MSG(!inAnyViewport(vps, n, 200, 50), "allied tank square must not be covered");

    serverSimDestroy(sim);
    return 0;
}

/* 4. viewPolicyDecay: an item is viewable only after the recipient has been
 *    within VIEW_DECAY_NEAR_TILES of it, stays viewable for decaySecs, expires
 *    one tick later, and re-arms on a second approach. Player leave and the
 *    round reset clear the clocks. */
int run_view_rects_decay(void) {
    ServerSim *sim = ut_make_running_sim("P0");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");

    GameSim *gs = serverSimGetGameSim(sim);
    UT_ASSERT_MSG(gs != NULL, "serverSimGetGameSim returned NULL");
    UT_ASSERT_MSG(pillsGetNumPills(&gs->pb) >= 1, "test needs at least one pill");
    UT_ASSERT_MSG(gs->tanks[0] != NULL, "slot-0 tank not valid for positioning");

    const uint32_t armedTick = 1000;
    const uint32_t window = (uint32_t)VIEW_DECAY_MIN_SECS * GAME_NUMTOTALTICKS_SEC;

    vp_clear_owners(gs);
    serverSimSetViewPolicy(sim, viewCategoryPill, viewPolicyDecay, VIEW_DECAY_MIN_SECS);
    serverSimSetViewPolicy(sim, viewCategoryAlly, viewPolicyOff, VIEW_DECAY_DEFAULT_SECS);

    vp_place_tank(gs, 0, 50, 50);
    vp_place_pill(gs, 0, 0, 100, 100);

    ViewportRect vps[MAX_VIEWPORTS];
    int n;

    /* Never approached: the pill is owned and alive but grants no rect. */
    sim->tick = armedTick;
    serverSimUpdateViewDecay(sim);
    UT_ASSERT_MSG(sim->pillNearTick[0][0] == 0,
                  "a far pill should not be stamped (%u)",
                  (unsigned)sim->pillNearTick[0][0]);
    n = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(!inAnyViewport(vps, n, 100, 100),
                  "un-approached pill must not be covered under decay");

    /* Drive past it (5 squares away, inside VIEW_DECAY_NEAR_TILES), then leave. */
    vp_place_tank(gs, 0, 105, 105);
    serverSimUpdateViewDecay(sim);
    UT_ASSERT_MSG(sim->pillNearTick[0][0] == armedTick,
                  "approach should stamp the clock with the sim tick (%u)",
                  (unsigned)sim->pillNearTick[0][0]);
    vp_place_tank(gs, 0, 50, 50);

    n = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(inAnyViewport(vps, n, 100, 100),
                  "pill must be covered right after the approach");

    sim->tick = armedTick + window;
    n = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(inAnyViewport(vps, n, 100, 100),
                  "pill must still be covered at the end of the window");

    sim->tick = armedTick + window + 1;
    n = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(!inAnyViewport(vps, n, 100, 100),
                  "pill must expire one tick past the window");

    /* A second approach re-arms it. */
    vp_place_tank(gs, 0, 105, 105);
    serverSimUpdateViewDecay(sim);
    vp_place_tank(gs, 0, 50, 50);
    UT_ASSERT_MSG(sim->pillNearTick[0][0] == sim->tick,
                  "re-approach should re-stamp the clock (%u vs %u)",
                  (unsigned)sim->pillNearTick[0][0], (unsigned)sim->tick);
    n = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(inAnyViewport(vps, n, 100, 100),
                  "pill must be covered again after the second approach");

    /* Player leave clears the departing slot's clocks — its own row, and its
     * column in the ally clocks, where it was another player's target. */
    serverSimAddPlayer(sim, 1, "P1", false);
    UT_ASSERT_MSG(gs->tanks[1] != NULL, "slot-1 tank not valid for positioning");
    playersAcceptAlliance(gs, &gs->plyrs, NEUTRAL, 0, 1, TRUE);
    serverSimSetViewPolicy(sim, viewCategoryAlly, viewPolicyDecay, VIEW_DECAY_MIN_SECS);
    /* Both tanks near each other and near the pill, so one update stamps the
     * ally clocks in both directions and slot 1's pill clock. */
    vp_place_tank(gs, 0, 105, 105);
    vp_place_tank(gs, 1, 108, 108);
    serverSimUpdateViewDecay(sim);
    UT_ASSERT_MSG(sim->allyNearTick[0][1] == sim->tick &&
                  sim->allyNearTick[1][0] == sim->tick,
                  "both ally clocks should be stamped (%u / %u)",
                  (unsigned)sim->allyNearTick[0][1],
                  (unsigned)sim->allyNearTick[1][0]);
    UT_ASSERT_MSG(sim->pillNearTick[1][0] != 0,
                  "slot 1 should have stamped the nearby pill");
    /* Give slot 1 a last known position too, so the leave path has one to drop. */
    (void)serverSimBuildViewports(sim, 1, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(sim->lastTankValid[1],
                  "building for slot 1 should record its position");

    serverSimRemovePlayer(sim, 1);
    UT_ASSERT_MSG(sim->allyNearTick[0][1] == 0,
                  "leaver must be cleared from every other slot's ally clocks (%u)",
                  (unsigned)sim->allyNearTick[0][1]);
    UT_ASSERT_MSG(sim->allyNearTick[1][0] == 0 && sim->pillNearTick[1][0] == 0,
                  "leaver's own clocks must be cleared (%u / %u)",
                  (unsigned)sim->allyNearTick[1][0],
                  (unsigned)sim->pillNearTick[1][0]);
    UT_ASSERT_MSG(!sim->lastTankValid[1],
                  "leaver's last known position must be dropped");

    /* The round reset clears every clock and the last known positions. */
    UT_ASSERT_MSG(sim->pillNearTick[0][0] != 0 && sim->lastTankValid[0],
                  "slot 0 should still hold view state before the reset");
    serverSimResetGameWorld(sim);
    UT_ASSERT_MSG(sim->pillNearTick[0][0] == 0,
                  "round reset must clear the pill clocks (%u)",
                  (unsigned)sim->pillNearTick[0][0]);
    UT_ASSERT_MSG(!sim->lastTankValid[0],
                  "round reset must clear the last known positions");

    serverSimDestroy(sim);
    return 0;
}

/* 5. A player whose tank has gone keeps one screen-sized rect where the tank
 *    last was, not the whole map, and a slot that never had a tank gets
 *    nothing. */
int run_view_rects_dead_player(void) {
    ServerSim *sim = ut_make_running_sim("P0");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");

    GameSim *gs = serverSimGetGameSim(sim);
    UT_ASSERT_MSG(gs != NULL, "serverSimGetGameSim returned NULL");
    UT_ASSERT_MSG(gs->tanks[0] != NULL, "slot-0 tank not valid for positioning");

    vp_clear_owners(gs);
    serverSimSetViewPolicy(sim, viewCategoryPill, viewPolicyOff, VIEW_DECAY_DEFAULT_SECS);
    serverSimSetViewPolicy(sim, viewCategoryAlly, viewPolicyOff, VIEW_DECAY_DEFAULT_SECS);
    vp_place_tank(gs, 0, 50, 50);

    ViewportRect vps[MAX_VIEWPORTS];
    int n = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(n == 1, "expected one tank rect, got %d", n);
    UT_ASSERT_MSG(inAnyViewport(vps, n, 50, 50), "tank square not covered");

    /* Tank gone: the view is held where it last was. Put it back afterwards so
     * serverSimDestroy tears it down as usual. */
    tank saved = gs->tanks[0];
    gs->tanks[0] = NULL;
    n = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(n == 1, "tankless player should get one frozen rect, got %d", n);
    UT_ASSERT_MSG(inAnyViewport(vps, n, 50, 50),
                  "frozen rect should still cover the last known square");
    UT_ASSERT_MSG(!inAnyViewport(vps, n, 200, 200),
                  "a far corner must not be covered — the frozen rect is one screen");

    /* A slot that never had a tank has nothing to freeze. */
    n = serverSimBuildViewports(sim, 1, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(n == 0, "a slot that never had a tank should get no rects, got %d", n);

    gs->tanks[0] = saved;
    serverSimDestroy(sim);
    return 0;
}

/* Force the full sync that carries the pill block and build one recipient's
 * snapshot. The tank, shell, explosion and base arrays are scratch no case
 * reads, so they live here rather than in each of them. */
static void vp_build_snapshot(ServerSim *sim, BYTE slot, SnapshotHeader *hdr,
                              PillSnapshot *pillsOut, GameEvent *eventsOut) {
    static TankSnapshot tk[MAX_TANKS];
    static ShellSnapshot sh[MAX_SNAPSHOT_SHELLS];
    static TkExplosionSnapshot te[MAX_SNAPSHOT_TK_EXPLOSIONS];
    static BaseSnapshot bo[MAX_SNAPSHOT_BASES];

    memset(hdr, 0, sizeof(*hdr));
    sim->lastFullSyncTick[slot] = 0;
    serverSimBuildSnapshot(sim, slot, hdr, tk, MAX_TANKS, sh, MAX_SNAPSHOT_SHELLS,
                           te, MAX_SNAPSHOT_TK_EXPLOSIONS, bo, MAX_SNAPSHOT_BASES,
                           pillsOut, MAX_SNAPSHOT_PILLS, eventsOut,
                           MAX_SNAPSHOT_EVENTS, false);
}

/* Where a built snapshot carries the EVENT_PILL_UPDATE for pill p, or -1 when
 * it carries none. */
static int vp_find_pill_event(const GameEvent *ev, int count, BYTE p) {
    int i;
    for (i = 0; i < count; i++) {
        if (ev[i].type == EVENT_PILL_UPDATE && ev[i].data[0] == p) return i;
    }
    return -1;
}

/* 6. A pill inside the recipient's rects reports its real square with the
 *    position-current bit set; one outside every rect reports the bit clear and
 *    the square that recipient was last given, while its owner, armour and
 *    in-tank flag stay live and keep arriving. */
int run_view_pill_pos_current(void) {
    ServerSim *sim = ut_make_running_sim("P0");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");
    serverSimAddPlayer(sim, 1, "P1", false);

    GameSim *gs = serverSimGetGameSim(sim);
    UT_ASSERT_MSG(gs != NULL, "serverSimGetGameSim returned NULL");
    UT_ASSERT_MSG(pillsGetNumPills(&gs->pb) >= 2,
                  "the map carries %u pills; this case needs two",
                  (unsigned)pillsGetNumPills(&gs->pb));
    UT_ASSERT_MSG(gs->tanks[0] != NULL && gs->tanks[1] != NULL,
                  "slots 0/1 need tanks for positioning");

    vp_clear_owners(gs);
    vp_place_tank(gs, 0, 50, 50);
    vp_place_tank(gs, 1, 200, 50);
    vp_place_pill(gs, 0, NEUTRAL, 55, 55);
    vp_place_pill(gs, 1, NEUTRAL, 60, 60);
    serverSimPillShadowTick(sim);

    /* Pill 1 leaves slot 0's screen. Its record keeps 60,60 — the last square
     * slot 0 was given — while the live pill stands at 200,200. */
    gs->pb->item[1].x = 200;
    gs->pb->item[1].y = 200;
    serverSimPillShadowTick(sim);

    SnapshotHeader hdr;
    PillSnapshot po[MAX_SNAPSHOT_PILLS];
    GameEvent ev[MAX_SNAPSHOT_EVENTS];

    vp_build_snapshot(sim, 0, &hdr, po, ev);
    UT_ASSERT_MSG(hdr.pillCount >= 2,
                  "the full sync carried %u pill entries, this case needs two",
                  (unsigned)hdr.pillCount);
    UT_ASSERT_MSG(po[0].x == 55 && po[0].y == 55,
                  "the pill in view reports %u,%u, not its real square 55,55",
                  (unsigned)po[0].x, (unsigned)po[0].y);
    UT_ASSERT_MSG(pillPosCurrentFromByte(po[0].pillFlags),
                  "the pill in view is not marked position-current");
    UT_ASSERT_MSG(po[1].x == 60 && po[1].y == 60,
                  "the pill out of view reports %u,%u, not the square slot 0 "
                  "was last given, 60,60",
                  (unsigned)po[1].x, (unsigned)po[1].y);
    UT_ASSERT_MSG(!pillPosCurrentFromByte(po[1].pillFlags),
                  "the pill out of view must not be marked position-current");

    /* Everything but the square is public and keeps updating while the pill is
     * unseen: someone picks it up damaged and slot 0 is told all of it. */
    gs->pb->item[1].owner  = 1;
    gs->pb->item[1].armour = 7;
    gs->pb->item[1].inTank = TRUE;
    serverSimPillShadowTick(sim);
    vp_build_snapshot(sim, 0, &hdr, po, ev);
    UT_ASSERT_MSG(po[1].owner == 1,
                  "the unseen pill's owner reports %u, not 1",
                  (unsigned)po[1].owner);
    UT_ASSERT_MSG(po[1].armour == 7,
                  "the unseen pill's armour reports %u, not 7",
                  (unsigned)po[1].armour);
    UT_ASSERT_MSG(pillInTankFromByte(po[1].pillFlags),
                  "the unseen pill's in-tank flag did not arrive");
    UT_ASSERT_MSG(po[1].x == 60 && po[1].y == 60 &&
                      !pillPosCurrentFromByte(po[1].pillFlags),
                  "the unseen pill's square leaked as %u,%u",
                  (unsigned)po[1].x, (unsigned)po[1].y);

    serverSimDestroy(sim);
    return 0;
}

/* 7. A pill that moves while nobody is watching keeps reporting the square it
 *    was last seen on; bring the recipient's screen over its new square and the
 *    real one arrives, marked current. */
int run_view_pill_pos_reveal(void) {
    ServerSim *sim = ut_make_running_sim("P0");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");

    GameSim *gs = serverSimGetGameSim(sim);
    UT_ASSERT_MSG(gs != NULL, "serverSimGetGameSim returned NULL");
    UT_ASSERT_MSG(pillsGetNumPills(&gs->pb) >= 1, "this case needs one pill");
    UT_ASSERT_MSG(gs->tanks[0] != NULL, "slot-0 tank not valid for positioning");

    vp_clear_owners(gs);
    vp_place_tank(gs, 0, 50, 50);
    vp_place_pill(gs, 0, NEUTRAL, 55, 55);
    serverSimPillShadowTick(sim);

    gs->pb->item[0].x = 200;
    gs->pb->item[0].y = 200;
    serverSimPillShadowTick(sim);

    SnapshotHeader hdr;
    PillSnapshot po[MAX_SNAPSHOT_PILLS];
    GameEvent ev[MAX_SNAPSHOT_EVENTS];

    vp_build_snapshot(sim, 0, &hdr, po, ev);
    UT_ASSERT_MSG(po[0].x == 55 && po[0].y == 55 &&
                      !pillPosCurrentFromByte(po[0].pillFlags),
                  "a pill that moved unseen reports %u,%u — it should still be "
                  "the withheld 55,55", (unsigned)po[0].x, (unsigned)po[0].y);

    /* Drive over there: the square enters the recipient's screen and corrects
     * itself, exactly as a stale tile does. */
    vp_place_tank(gs, 0, 200, 200);
    serverSimPillShadowTick(sim);
    UT_ASSERT_MSG(sim->clientKnownPillX[0][0] == 200 &&
                      sim->clientKnownPillY[0][0] == 200,
                  "the record still holds %u,%u after the pill came into view",
                  (unsigned)sim->clientKnownPillX[0][0],
                  (unsigned)sim->clientKnownPillY[0][0]);

    vp_build_snapshot(sim, 0, &hdr, po, ev);
    UT_ASSERT_MSG(po[0].x == 200 && po[0].y == 200,
                  "the pill now in view reports %u,%u, not 200,200",
                  (unsigned)po[0].x, (unsigned)po[0].y);
    UT_ASSERT_MSG(pillPosCurrentFromByte(po[0].pillFlags),
                  "the pill now in view is not marked position-current");

    serverSimDestroy(sim);
    return 0;
}

/* 8. EVENT_PILL_UPDATE through the builder's per-recipient filter: the
 *    recipient who can see the pill gets the real square marked current, the
 *    one who cannot gets its own square with the bit clear — and still gets the
 *    event, because it is the only carrier for armour, owner and the in-tank
 *    flag between full syncs. */
int run_view_pill_update_event_fogged(void) {
    ServerSim *sim = ut_make_running_sim("P0");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");
    serverSimAddPlayer(sim, 1, "P1", false);

    GameSim *gs = serverSimGetGameSim(sim);
    UT_ASSERT_MSG(gs != NULL, "serverSimGetGameSim returned NULL");
    UT_ASSERT_MSG(pillsGetNumPills(&gs->pb) >= 1, "this case needs one pill");
    UT_ASSERT_MSG(gs->tanks[0] != NULL && gs->tanks[1] != NULL,
                  "slots 0/1 need tanks for positioning");

    vp_clear_owners(gs);
    vp_place_tank(gs, 0, 50, 50);
    vp_place_tank(gs, 1, 200, 200);
    vp_place_pill(gs, 0, NEUTRAL, 205, 205);   /* slot 1 sees it, slot 0 does not */
    serverSimPillShadowTick(sim);

    /* It is carried onto slot 0's screen and drops damaged. Slot 0 is shown the
     * new square; slot 1 keeps the one it was given. */
    gs->pb->item[0].x      = 55;
    gs->pb->item[0].y      = 55;
    gs->pb->item[0].armour = 9;
    serverSimPillShadowTick(sim);

    GameEvent move;
    move.type = EVENT_PILL_UPDATE;
    memset(move.data, 0, sizeof(move.data));
    move.data[0] = 0;
    move.data[1] = 55;
    move.data[2] = 55;
    move.data[3] = gs->pb->item[0].owner;
    move.data[4] = pillSetInTank(0, false);
    move.data[5] = 9;
    serverSimAddEvent(sim, &move);

    SnapshotHeader hdr;
    PillSnapshot po[MAX_SNAPSHOT_PILLS];
    GameEvent ev[MAX_SNAPSHOT_EVENTS];
    int idx;

    vp_build_snapshot(sim, 0, &hdr, po, ev);
    idx = vp_find_pill_event(ev, hdr.reliableEventCount, 0);
    UT_ASSERT_MSG(idx >= 0, "the watching recipient was sent no pill event");
    UT_ASSERT_MSG(ev[idx].data[1] == 55 && ev[idx].data[2] == 55,
                  "the watching recipient's event carries %u,%u, not 55,55",
                  (unsigned)ev[idx].data[1], (unsigned)ev[idx].data[2]);
    UT_ASSERT_MSG(pillPosCurrentFromByte(ev[idx].data[4]),
                  "the watching recipient's event is not marked position-current");

    vp_build_snapshot(sim, 1, &hdr, po, ev);
    idx = vp_find_pill_event(ev, hdr.reliableEventCount, 0);
    UT_ASSERT_MSG(idx >= 0,
                  "the event was dropped for the recipient that cannot see the "
                  "pill — it carries armour and owner too");
    UT_ASSERT_MSG(ev[idx].data[1] == 205 && ev[idx].data[2] == 205,
                  "the unseeing recipient's event carries %u,%u, not the square "
                  "it was last given, 205,205",
                  (unsigned)ev[idx].data[1], (unsigned)ev[idx].data[2]);
    UT_ASSERT_MSG(!pillPosCurrentFromByte(ev[idx].data[4]),
                  "the unseeing recipient's event claims a current position");
    UT_ASSERT_MSG(ev[idx].data[5] == 9,
                  "the unseeing recipient's event lost the armour (%u, not 9)",
                  (unsigned)ev[idx].data[5]);
    UT_ASSERT_MSG(ev[idx].data[3] == gs->pb->item[0].owner,
                  "the unseeing recipient's event lost the owner");

    serverSimDestroy(sim);
    return 0;
}

/* 9. The advantage settings promise a brain the location of every pillbox on
 *    the map, and that promise is served out of the bot's own client data — so
 *    an aiYesAdvantage or aiFull bot is sent every pill's real square whatever
 *    its rects hold. A plain computer player is fogged like a human. */
int run_view_pill_pos_bot_advantage(void) {
    ServerSim *sim = ut_make_running_sim("P0");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");
    serverSimAddPlayer(sim, 1, "Bot", false);

    GameSim *gs = serverSimGetGameSim(sim);
    UT_ASSERT_MSG(gs != NULL, "serverSimGetGameSim returned NULL");
    UT_ASSERT_MSG(pillsGetNumPills(&gs->pb) >= 1, "this case needs one pill");
    UT_ASSERT_MSG(gs->tanks[1] != NULL, "slot-1 tank not valid for positioning");

    /* A real bot needs a brain file. serverSimIsBot answers yes to a live bot
     * pool entry or to a roster seat marked as a bot; the pool flag is the
     * half set here, and the exemption reads the .ai beside it. */
    sim->botMgr.bots[1].active = true;
    sim->botMgr.bots[1].ai     = aiYes;
    UT_ASSERT_MSG(serverSimIsBot(sim, 1), "slot 1 is not seen as a bot");

    vp_clear_owners(gs);
    vp_place_tank(gs, 0, 50, 50);
    vp_place_tank(gs, 1, 50, 50);
    vp_place_pill(gs, 0, NEUTRAL, 55, 55);
    serverSimPillShadowTick(sim);

    gs->pb->item[0].x = 200;
    gs->pb->item[0].y = 200;
    serverSimPillShadowTick(sim);

    SnapshotHeader hdr;
    PillSnapshot po[MAX_SNAPSHOT_PILLS];
    GameEvent ev[MAX_SNAPSHOT_EVENTS];

    vp_build_snapshot(sim, 1, &hdr, po, ev);
    UT_ASSERT_MSG(po[0].x == 55 && po[0].y == 55 &&
                      !pillPosCurrentFromByte(po[0].pillFlags),
                  "a plain computer player was shown %u,%u — it should get the "
                  "same fog a human does", (unsigned)po[0].x, (unsigned)po[0].y);

    sim->botMgr.bots[1].ai = aiYesAdvantage;
    serverSimPillShadowTick(sim);
    vp_build_snapshot(sim, 1, &hdr, po, ev);
    UT_ASSERT_MSG(po[0].x == 200 && po[0].y == 200,
                  "an advantage bot was shown %u,%u, not the pill's real square "
                  "200,200", (unsigned)po[0].x, (unsigned)po[0].y);
    UT_ASSERT_MSG(pillPosCurrentFromByte(po[0].pillFlags),
                  "an advantage bot's pill is not marked position-current");

    gs->pb->item[0].x = 20;
    gs->pb->item[0].y = 220;
    sim->botMgr.bots[1].ai = aiFull;
    serverSimPillShadowTick(sim);
    vp_build_snapshot(sim, 1, &hdr, po, ev);
    UT_ASSERT_MSG(po[0].x == 20 && po[0].y == 220 &&
                      pillPosCurrentFromByte(po[0].pillFlags),
                  "an aiFull bot was shown %u,%u, not 20,220",
                  (unsigned)po[0].x, (unsigned)po[0].y);

    sim->botMgr.bots[1].active = false;
    serverSimDestroy(sim);
    return 0;
}

/* 10. A player is always told where their own and their allies' pills are,
 *     in view or not; an enemy pill keeps the view-area rule, and so does
 *     every pill for a bot, so what a brain is told does not change. */
int run_view_pill_pos_allied(void) {
    ServerSim *sim = ut_make_running_sim("P0");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");
    serverSimAddPlayer(sim, 1, "P1", false);
    serverSimAddPlayer(sim, 2, "P2", false);

    GameSim *gs = serverSimGetGameSim(sim);
    UT_ASSERT_MSG(gs != NULL, "serverSimGetGameSim returned NULL");
    UT_ASSERT_MSG(pillsGetNumPills(&gs->pb) >= 3,
                  "the map carries %u pills; this case needs three",
                  (unsigned)pillsGetNumPills(&gs->pb));
    UT_ASSERT_MSG(gs->tanks[0] != NULL && gs->tanks[1] != NULL &&
                      gs->tanks[2] != NULL,
                  "slots 0-2 need tanks for positioning");

    playersAcceptAlliance(gs, &gs->plyrs, NEUTRAL, 0, 1, TRUE);
    UT_ASSERT_MSG(playersIsAllie(&gs->plyrs, 0, 1) == TRUE,
                  "players 0 and 1 should be allied for this case");
    UT_ASSERT_MSG(playersIsAllie(&gs->plyrs, 0, 2) != TRUE,
                  "players 0 and 2 must stay un-allied for the enemy pill");

    /* Every pill starts on slot 0's screen, so the records hold them. */
    vp_clear_owners(gs);
    vp_place_tank(gs, 0, 50, 50);
    vp_place_tank(gs, 1, 50, 50);
    vp_place_tank(gs, 2, 50, 50);
    vp_place_pill(gs, 0, 0, 52, 52);   /* slot 0's own */
    vp_place_pill(gs, 1, 1, 54, 54);   /* its ally's */
    vp_place_pill(gs, 2, 2, 56, 56);   /* its enemy's */
    serverSimPillShadowTick(sim);

    /* All three are carried far off slot 0's screen. */
    gs->pb->item[0].x = 200; gs->pb->item[0].y = 200;
    gs->pb->item[1].x = 202; gs->pb->item[1].y = 202;
    gs->pb->item[2].x = 204; gs->pb->item[2].y = 204;
    serverSimPillShadowTick(sim);

    SnapshotHeader hdr;
    PillSnapshot po[MAX_SNAPSHOT_PILLS];
    GameEvent ev[MAX_SNAPSHOT_EVENTS];

    vp_build_snapshot(sim, 0, &hdr, po, ev);
    UT_ASSERT_MSG(po[0].x == 200 && po[0].y == 200 &&
                      pillPosCurrentFromByte(po[0].pillFlags),
                  "the player's own pill reports %u,%u — it should be the real "
                  "square 200,200, marked current",
                  (unsigned)po[0].x, (unsigned)po[0].y);
    UT_ASSERT_MSG(po[1].x == 202 && po[1].y == 202 &&
                      pillPosCurrentFromByte(po[1].pillFlags),
                  "the ally's pill reports %u,%u — it should be the real "
                  "square 202,202, marked current",
                  (unsigned)po[1].x, (unsigned)po[1].y);
    UT_ASSERT_MSG(po[2].x == 56 && po[2].y == 56 &&
                      !pillPosCurrentFromByte(po[2].pillFlags),
                  "the enemy's pill reports %u,%u — it should still be the "
                  "withheld 56,56", (unsigned)po[2].x, (unsigned)po[2].y);

    /* The pill update event is rewritten by the same rule. */
    {
        GameEvent move;
        move.type = EVENT_PILL_UPDATE;
        memset(move.data, 0, sizeof(move.data));
        move.data[0] = 1;
        move.data[1] = 202;
        move.data[2] = 202;
        move.data[3] = 1;
        move.data[4] = pillSetInTank(0, false);
        move.data[5] = PILLS_MAX_ARMOUR;
        serverSimFogPillUpdateEvent(sim, 0, &move, NULL, 0);
        UT_ASSERT_MSG(move.data[1] == 202 && move.data[2] == 202 &&
                          pillPosCurrentFromByte(move.data[4]),
                      "the ally's pill event carries %u,%u, not its real "
                      "square marked current",
                      (unsigned)move.data[1], (unsigned)move.data[2]);
    }

    /* Slot 1, a plain computer player allied to slot 0, keeps the view-area
     * rule. Under the stock key policy its view areas take in every allied
     * pillbox's screen, so slot 0's pill is in view and its square is sent. */
    sim->botMgr.bots[1].active = true;
    sim->botMgr.bots[1].ai     = aiYes;
    UT_ASSERT_MSG(serverSimIsBot(sim, 1), "slot 1 is not seen as a bot");
    vp_place_tank(gs, 1, 20, 20);
    gs->pb->item[0].x = 210; gs->pb->item[0].y = 210;
    serverSimPillShadowTick(sim);
    vp_build_snapshot(sim, 1, &hdr, po, ev);
    UT_ASSERT_MSG(po[0].x == 210 && po[0].y == 210 &&
                      pillPosCurrentFromByte(po[0].pillFlags),
                  "under key a bot was shown its ally's pill at %u,%u, not "
                  "the real square 210,210 marked current",
                  (unsigned)po[0].x, (unsigned)po[0].y);

    /* With pill view off the bot gets no pillbox screens, so a pill moved
     * out of its own view stays withheld: the bot is still sent the square
     * it holds, 210,210, not marked current. */
    serverSimSetViewPolicy(sim, viewCategoryPill, viewPolicyOff,
                           VIEW_DECAY_DEFAULT_SECS);
    gs->pb->item[0].x = 212; gs->pb->item[0].y = 212;
    serverSimPillShadowTick(sim);
    vp_build_snapshot(sim, 1, &hdr, po, ev);
    UT_ASSERT_MSG(!pillPosCurrentFromByte(po[0].pillFlags) &&
                      po[0].x == 210 && po[0].y == 210,
                  "a bot was shown its ally's out-of-view pill at %u,%u",
                  (unsigned)po[0].x, (unsigned)po[0].y);

    sim->botMgr.bots[1].active = false;
    serverSimDestroy(sim);
    return 0;
}

/* Stands in for a scenario's on_tick that puts a carried pill straight back
 * down: pill 1, where it was lifted from. */
static void vp_put_pill_1_down(void *ctx) {
    GameSim *gs = (GameSim *)ctx;
    gs->pb->item[1].inTank = FALSE;
}

/* Whether the stand-in below got its pill back onto the map. */
static bool vp_pill_1_relaid;

/* Another stand-in for a scenario's tick hook: pill 1 handed to slot 1's tank
 * and put straight back on the square it came from, which is what
 * game.give_pill followed by game.drop_pill runs. */
static void vp_lift_and_relay_pill_1(void *ctx) {
    GameSim *gs = (GameSim *)ctx;
    tankTakePill(gs, &gs->tanks[1], 2);
    vp_pill_1_relaid = (tankDropPillAt(gs, &gs->tanks[1], 2, 120, 120) != FALSE);
}

/* 11. A pill that moved while out of a player's view areas asks for a full
 *     sync the tick it comes back into view, so the client is handed the new
 *     square at once. A pill that never moved does not, and neither does a
 *     bot's view. */
int run_view_pill_reveal_full_sync(void) {
    ServerSim *sim = ut_make_running_sim("P0");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");
    serverSimAddPlayer(sim, 1, "Bot", false);

    GameSim *gs = serverSimGetGameSim(sim);
    UT_ASSERT_MSG(gs != NULL, "serverSimGetGameSim returned NULL");
    UT_ASSERT_MSG(pillsGetNumPills(&gs->pb) >= 2, "this case needs two pills");
    UT_ASSERT_MSG(gs->tanks[0] != NULL && gs->tanks[1] != NULL,
                  "slots 0/1 need tanks for positioning");
    sim->botMgr.bots[1].active = true;
    sim->botMgr.bots[1].ai     = aiYes;

    vp_clear_owners(gs);
    vp_place_tank(gs, 0, 50, 50);
    vp_place_tank(gs, 1, 50, 50);
    vp_place_pill(gs, 0, NEUTRAL, 55, 55);
    vp_place_pill(gs, 1, NEUTRAL, 120, 120);   /* never in view, never moves */
    /* The squares the case just laid out are where each player starts. */
    serverSimPillShadowSeed(sim, 0);
    serverSimPillShadowSeed(sim, 1);
    serverSimPillShadowTick(sim);

    SnapshotHeader hdr;
    PillSnapshot po[MAX_SNAPSHOT_PILLS];
    GameEvent ev[MAX_SNAPSHOT_EVENTS];

    /* Pill 0 is carried away out of sight. */
    gs->pb->item[0].x = 200;
    gs->pb->item[0].y = 200;
    serverSimPillShadowTick(sim);
    UT_ASSERT_MSG(sim->clientPillRevealDue[0][0],
                  "a pill that moved unseen should be marked for reveal");
    UT_ASSERT_MSG(!sim->clientPillRevealDue[0][1],
                  "a pill that did not move must not be marked for reveal");
    /* The full sync says so: the square the player holds, marked as one the
     * pill has left. The pill that did not move carries no such mark. */
    vp_build_snapshot(sim, 0, &hdr, po, ev);
    UT_ASSERT_MSG(po[0].x == 55 && po[0].y == 55 &&
                      !pillPosCurrentFromByte(po[0].pillFlags) &&
                      pillPosLeftFromByte(po[0].pillFlags),
                  "the moved pill went out at %u,%u with flags 0x%02x, not the "
                  "held square marked left", (unsigned)po[0].x,
                  (unsigned)po[0].y, (unsigned)po[0].pillFlags);
    UT_ASSERT_MSG(!pillPosLeftFromByte(po[1].pillFlags),
                  "a pill that did not move went out marked left");

    /* Carried back unseen to the square the player holds: the reveal stays
     * due, because the client was told the pill had left and draws it nowhere
     * until it is sent a square marked current. The tank goes over to pill 1
     * first so 55,55 is out of its view. */
    vp_place_tank(gs, 0, 120, 120);
    gs->pb->item[0].x = 55;
    gs->pb->item[0].y = 55;
    serverSimPillShadowTick(sim);
    UT_ASSERT_MSG(sim->clientPillRevealDue[0][0],
                  "a pill back on the square the player holds should stay "
                  "marked for reveal until that square is sent as current");
    /* And it still goes out marked left, so the mark cannot be read as "it is
     * back where you last saw it". */
    vp_build_snapshot(sim, 0, &hdr, po, ev);
    UT_ASSERT_MSG(pillPosLeftFromByte(po[0].pillFlags),
                  "a pill put back on the held square out of sight went out "
                  "unmarked, which tells the client where it is");

    /* Out again: still marked. */
    gs->pb->item[0].x = 200;
    gs->pb->item[0].y = 200;
    serverSimPillShadowTick(sim);
    UT_ASSERT_MSG(sim->clientPillRevealDue[0][0],
                  "a pill that moved unseen again should still be marked");

    /* Drive over to the pill that never moved: no full sync. */
    sim->lastFullSyncTick[0] = 77;
    vp_place_tank(gs, 0, 120, 120);
    serverSimPillShadowTick(sim);
    UT_ASSERT_MSG(sim->lastFullSyncTick[0] == 77,
                  "a pill seen again on the square the player holds forced "
                  "a full sync");

    /* Drive over to the moved one: the full sync is asked for once. */
    sim->lastFullSyncTick[1] = 77;
    vp_place_tank(gs, 0, 200, 200);
    vp_place_tank(gs, 1, 200, 200);
    serverSimPillShadowTick(sim);
    UT_ASSERT_MSG(sim->lastFullSyncTick[0] == 0,
                  "the moved pill came back into view and no full sync was "
                  "asked for (lastFullSyncTick %u)",
                  (unsigned)sim->lastFullSyncTick[0]);
    UT_ASSERT_MSG(!sim->clientPillRevealDue[0][0],
                  "the reveal mark should clear once the square is sent");
    UT_ASSERT_MSG(sim->lastFullSyncTick[1] == 77,
                  "a bot's view forced a full sync");

    sim->lastFullSyncTick[0] = 88;
    serverSimPillShadowTick(sim);
    UT_ASSERT_MSG(sim->lastFullSyncTick[0] == 88,
                  "a pill sitting in view asked for a full sync again");

    /* Pill 1, now out of view, is lifted into a tank and put down again on
     * the very square it came from. The client saw the in-tank flag come and
     * go and stopped drawing it, so the reveal is due all the same, and
     * driving back into view asks for the full sync that confirms it. */
    gs->pb->item[1].inTank = TRUE;
    serverSimPillShadowTick(sim);
    vp_build_snapshot(sim, 0, &hdr, po, ev);
    UT_ASSERT_MSG(!pillPosLeftFromByte(po[1].pillFlags),
                  "a carried pill went out marked left — it is on no square");
    gs->pb->item[1].inTank = FALSE;
    serverSimPillShadowTick(sim);
    UT_ASSERT_MSG(sim->clientPillRevealDue[0][1],
                  "a pill lifted and put back unseen should be marked for "
                  "reveal");
    vp_build_snapshot(sim, 0, &hdr, po, ev);
    UT_ASSERT_MSG(pillPosLeftFromByte(po[1].pillFlags),
                  "a pill lifted and put back unseen went out unmarked");
    sim->lastFullSyncTick[0] = 77;
    vp_place_tank(gs, 0, 120, 120);
    serverSimPillShadowTick(sim);
    UT_ASSERT_MSG(sim->lastFullSyncTick[0] == 0 &&
                      !sim->clientPillRevealDue[0][1],
                  "the pill put back on its square came into view and no full "
                  "sync was asked for (lastFullSyncTick %u)",
                  (unsigned)sim->lastFullSyncTick[0]);
    vp_build_snapshot(sim, 0, &hdr, po, ev);
    UT_ASSERT_MSG(po[1].x == 120 && po[1].y == 120 &&
                      pillPosCurrentFromByte(po[1].pillFlags) &&
                      !pillPosLeftFromByte(po[1].pillFlags),
                  "the pill back in view went out at %u,%u with flags 0x%02x, "
                  "not its square marked current", (unsigned)po[1].x,
                  (unsigned)po[1].y, (unsigned)po[1].pillFlags);

    /* Lifted, and put straight back on its square by a scenario before the
     * frame ends, with the player away again. The shadow tick never sees it
     * carried, but the clients are told it was, so the reveal is due. */
    sim->botMgr.bots[1].active = false;
    vp_place_tank(gs, 0, 200, 200);
    serverSimPillShadowTick(sim);
    UT_ASSERT_MSG(!sim->clientPillRevealDue[0][1],
                  "pill 1 is marked for reveal before anything has happened "
                  "to it");
    gs->pb->item[1].inTank = TRUE;
    sim->scenarioTick    = vp_put_pill_1_down;
    sim->scenarioTickCtx = gs;
    serverSimTick(sim);
    sim->scenarioTick    = NULL;
    sim->scenarioTickCtx = NULL;
    UT_ASSERT_MSG(gs->pb->item[1].inTank == FALSE,
                  "the stand-in scenario hook did not put the pill down");
    UT_ASSERT_MSG(sim->clientPillRevealDue[0][1],
                  "a pill lifted and put back inside one frame should be "
                  "marked for reveal");

    /* Lifted and put back inside the scenario's hook itself, which runs after
     * both of the frame's pill comparisons: nothing ever sees the pill in a
     * tank. It is marked all the same, or it would go out unmarked where one
     * put down a square away goes out as having left. The pill is made dead
     * and slot 1's own first, and a frame run to settle that, so the lift and
     * drop leave its record exactly as it was — the case in which no pill
     * comparison has anything to report. The mark from the case above is then
     * cleared by driving over to the pill and away again, and the square is
     * made one a pill can land on whatever the map has there. */
    gs->pb->item[1].owner  = 1;
    gs->pb->item[1].armour = 0;
    serverSimTick(sim);
    vp_place_tank(gs, 0, 120, 120);
    serverSimPillShadowTick(sim);
    vp_place_tank(gs, 0, 200, 200);
    serverSimPillShadowTick(sim);
    UT_ASSERT_MSG(!sim->clientPillRevealDue[0][1],
                  "pill 1 is still marked for reveal after being seen on its "
                  "square");
    mapSetPos(gs, &gs->mp, 120, 120, GRASS, TRUE, TRUE);
    vp_pill_1_relaid     = false;
    sim->scenarioTick    = vp_lift_and_relay_pill_1;
    sim->scenarioTickCtx = gs;
    serverSimTick(sim);
    sim->scenarioTick    = NULL;
    sim->scenarioTickCtx = NULL;
    UT_ASSERT_MSG(vp_pill_1_relaid && gs->pb->item[1].inTank == FALSE &&
                      gs->pb->item[1].x == 120 && gs->pb->item[1].y == 120,
                  "the stand-in scenario hook did not put the pill back on "
                  "120,120");
    UT_ASSERT_MSG(playersIsAllie(&gs->plyrs, gs->pb->item[1].owner, 0) != TRUE,
                  "slot 0 is allied to the pill's new owner, so it is never "
                  "out of its sight");
    UT_ASSERT_MSG(sim->clientPillRevealDue[0][1],
                  "a pill lifted and put back inside the scenario hook should "
                  "be marked for reveal");
    vp_build_snapshot(sim, 0, &hdr, po, ev);
    UT_ASSERT_MSG(po[1].x == 120 && po[1].y == 120 &&
                      !pillPosCurrentFromByte(po[1].pillFlags) &&
                      pillPosLeftFromByte(po[1].pillFlags),
                  "the pill put back inside the hook went out at %u,%u with "
                  "flags 0x%02x, not the held square marked left",
                  (unsigned)po[1].x, (unsigned)po[1].y,
                  (unsigned)po[1].pillFlags);

    /* The player is not left waiting for a full sync to hear it: the next
     * frame's pill comparison sends an update for the pill although nothing
     * in its record differs, and that update goes to slot 0 marked left. */
    serverSimTick(sim);
    {
        ViewportRect vps[MAX_VIEWPORTS];
        int numVps = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
        const GameEvent *frame = serverSimGetEvents(sim);
        int frameCount = (int)serverSimGetEventCount(sim);
        bool sent = false;
        int e;

        for (e = 0; e < frameCount; e++) {
            GameEvent fogged;

            if (frame[e].type != EVENT_PILL_UPDATE || frame[e].data[0] != 1) {
                continue;
            }
            fogged = frame[e];
            serverSimFogPillUpdateEvent(sim, 0, &fogged, vps, numVps);
            UT_ASSERT_MSG(!pillPosCurrentFromByte(fogged.data[4]) &&
                              pillPosLeftFromByte(fogged.data[4]),
                          "the update for the pill put back inside the hook "
                          "reached slot 0 with flags 0x%02x, not marked left",
                          (unsigned)fogged.data[4]);
            sent = true;
        }
        UT_ASSERT_MSG(sent,
                      "no pill update followed a lift and drop that left the "
                      "record unchanged, so slot 0 waits for a full sync");
    }

    /* A pill update is queued by a pill comparison and filtered when the
     * frame is over, and a scenario can lift the pill in between. The update
     * still says the pill is on the map, so it has to be marked for a pill on
     * the map: read off the pill as it stands by then, in a tank, it went out
     * with neither bit, which tells the client the pill is on the square it
     * holds. The other way round, an update that says the pill is carried is
     * never marked, whatever the pill has done since. */
    {
        ViewportRect vps[MAX_VIEWPORTS];
        int numVps = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
        GameEvent queued;
        GameEvent fogged;

        UT_ASSERT_MSG(sim->clientPillRevealDue[0][1] &&
                          !serverSimPillPosVisible(sim, 0, 1, vps, numVps),
                      "pill 1 should still be out of slot 0's sight with its "
                      "reveal due");
        memset(&queued, 0, sizeof(queued));
        queued.type    = EVENT_PILL_UPDATE;
        queued.data[0] = 1;
        queued.data[1] = gs->pb->item[1].x;
        queued.data[2] = gs->pb->item[1].y;
        queued.data[3] = gs->pb->item[1].owner;
        queued.data[4] = pillSetInTank(0, false);

        gs->pb->item[1].inTank = TRUE;
        fogged = queued;
        serverSimFogPillUpdateEvent(sim, 0, &fogged, vps, numVps);
        UT_ASSERT_MSG(!pillPosCurrentFromByte(fogged.data[4]) &&
                          pillPosLeftFromByte(fogged.data[4]),
                      "an update queued for a pill on the map and filtered "
                      "after it was lifted went out with flags 0x%02x, not "
                      "marked left", (unsigned)fogged.data[4]);

        gs->pb->item[1].inTank = FALSE;
        queued.data[4] = pillSetInTank(0, true);
        fogged = queued;
        serverSimFogPillUpdateEvent(sim, 0, &fogged, vps, numVps);
        UT_ASSERT_MSG(!pillPosCurrentFromByte(fogged.data[4]) &&
                          !pillPosLeftFromByte(fogged.data[4]),
                      "an update that says the pill is carried went out with "
                      "flags 0x%02x — a carried pill is on no square to have "
                      "left", (unsigned)fogged.data[4]);

        /* And a scenario can move the pill into the player's view in between.
         * The square that goes out marked current has to be the one the pill
         * was found visible on: the queued one is where it stood before, which
         * the player may never have been told. */
        {
            ViewportRect seen;

            seen.minMX = seen.maxMX = gs->pb->item[1].x;
            seen.minMY = seen.maxMY = gs->pb->item[1].y;
            queued.data[1] = (BYTE)(gs->pb->item[1].x + 40);
            queued.data[2] = (BYTE)(gs->pb->item[1].y + 40);
            queued.data[4] = pillSetInTank(0, false);
            fogged = queued;
            serverSimFogPillUpdateEvent(sim, 0, &fogged, &seen, 1);
            UT_ASSERT_MSG(pillPosCurrentFromByte(fogged.data[4]) &&
                              fogged.data[1] == gs->pb->item[1].x &&
                              fogged.data[2] == gs->pb->item[1].y,
                          "an update queued before the pill moved into view "
                          "went out as %u,%u with flags 0x%02x, not the square "
                          "it is on marked current", (unsigned)fogged.data[1],
                          (unsigned)fogged.data[2], (unsigned)fogged.data[4]);
        }
    }

    serverSimDestroy(sim);
    return 0;
}

/* Whether a built snapshot's tank array carries a full entry for slot. A slot
 * culled away is sent as a one-byte stub with TANK_SNAPSHOT_HIDDEN_FLAG set,
 * which does not count. */
static bool vp_tank_entry_sent(const TankSnapshot *tk, int count, BYTE slot) {
    int i;
    for (i = 0; i < count; i++) {
        if (tk[i].playerNum == slot) return true;
    }
    return false;
}

/* Build slot's snapshot and say whether it carries hostile slot's tank as a
 * full entry rather than the hidden stub. When shellSent is not NULL it also
 * says whether the snapshot carries a shell fired by hostile. */
static bool vp_snapshot_sends_tank(ServerSim *sim, BYTE slot, BYTE hostile,
                                   bool *shellSent) {
    static TankSnapshot tk[MAX_TANKS];
    static ShellSnapshot sh[MAX_SNAPSHOT_SHELLS];
    static TkExplosionSnapshot te[MAX_SNAPSHOT_TK_EXPLOSIONS];
    static BaseSnapshot bo[MAX_SNAPSHOT_BASES];
    static PillSnapshot po[MAX_SNAPSHOT_PILLS];
    static GameEvent ev[MAX_SNAPSHOT_EVENTS];
    SnapshotHeader hdr;
    int i;

    memset(&hdr, 0, sizeof(hdr));
    serverSimBuildSnapshot(sim, slot, &hdr, tk, MAX_TANKS, sh, MAX_SNAPSHOT_SHELLS,
                           te, MAX_SNAPSHOT_TK_EXPLOSIONS, bo, MAX_SNAPSHOT_BASES,
                           po, MAX_SNAPSHOT_PILLS, ev, MAX_SNAPSHOT_EVENTS,
                           false);
    if (shellSent != NULL) {
        *shellSent = false;
        for (i = 0; i < (int)hdr.shellCount; i++) {
            if (sh[i].owner == hostile) *shellSent = true;
        }
    }
    return vp_tank_entry_sent(tk, (int)hdr.tankCount, hostile);
}

/* The scene shared by the bot pill view cases below. Slot 0 is a human and
 * slot 1 a plain computer player, allied to each other; slot 2 is hostile to
 * both. The human sits at 50,50 and the bot at 20,20, both far from the team's
 * one pillbox (pill 0, owned by the human) at 200,200. The hostile tank is two
 * squares off that pillbox on open grass, so no tree hides it. Nothing touches
 * the view policies, so pills are on the stock key policy. */
static int vp_setup_bot_ally_scene(ServerSim **out) {
    ServerSim *sim = ut_make_running_sim("P0");
    GameSim *gs;

    *out = sim;
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");
    serverSimAddPlayer(sim, 1, "Bot", false);
    serverSimAddPlayer(sim, 2, "P2", false);

    gs = serverSimGetGameSim(sim);
    UT_ASSERT_MSG(gs != NULL, "serverSimGetGameSim returned NULL");
    UT_ASSERT_MSG(pillsGetNumPills(&gs->pb) >= 1, "this case needs one pill");
    UT_ASSERT_MSG(gs->tanks[0] != NULL && gs->tanks[1] != NULL &&
                      gs->tanks[2] != NULL,
                  "slots 0-2 need tanks for positioning");
    UT_ASSERT_MSG(serverSimGetViewPolicy(sim, viewCategoryPill) == viewPolicyKey,
                  "a fresh server's pill policy is %d, expected key",
                  (int)serverSimGetViewPolicy(sim, viewCategoryPill));

    sim->botMgr.bots[1].active = true;
    sim->botMgr.bots[1].ai     = aiYes;
    UT_ASSERT_MSG(serverSimIsBot(sim, 1), "slot 1 is not seen as a bot");
    UT_ASSERT_MSG(!serverSimIsBot(sim, 0), "slot 0 must be a human");

    playersAcceptAlliance(gs, &gs->plyrs, NEUTRAL, 0, 1, TRUE);
    UT_ASSERT_MSG(playersIsAllie(&gs->plyrs, 0, 1) == TRUE,
                  "players 0 and 1 should be allied for this case");
    UT_ASSERT_MSG(playersIsAllie(&gs->plyrs, 0, 2) != TRUE &&
                      playersIsAllie(&gs->plyrs, 1, 2) != TRUE,
                  "player 2 must stay hostile to both");

    vp_clear_owners(gs);
    vp_place_tank(gs, 0, 50, 50);
    vp_place_tank(gs, 1, 20, 20);
    vp_place_pill(gs, 0, 0, 200, 200);
    mapSetPos(gs, &gs->mp, 202, 202, GRASS, FALSE, TRUE);
    vp_place_tank(gs, 2, 202, 202);
    UT_ASSERT_MSG(sim->viewKind[0] == VIEW_KIND_TANK &&
                      sim->viewKind[1] == VIEW_KIND_TANK,
                  "neither recipient should be watching a pillbox");
    return 0;
}

static void vp_teardown_bot_ally_scene(ServerSim *sim) {
    if (sim == NULL) return;
    sim->botMgr.bots[1].active = false;
    serverSimDestroy(sim);
}

/* 11. A bot never picks a pill view, so under the stock key policy the server
 *     sends a bot every allied pillbox's screen on its own. A hostile tank
 *     beside an allied pillbox and far outside the bot's own tank screen
 *     arrives as a full entry for the bot, and so does a shell it fires there,
 *     while a human recipient on the same team, watching nothing, is still
 *     sent only the hidden stub and no shell. With pill view off the bot gets
 *     neither. */
int run_view_bot_ally_pill_sends_tank(void) {
    ServerSim *sim = NULL;
    GameSim *gs;
    bool shellSent = false;

    if (vp_setup_bot_ally_scene(&sim) != 0) {
        vp_teardown_bot_ally_scene(sim);
        return 1;
    }
    gs = serverSimGetGameSim(sim);

    /* A shell from the hostile tank, one square off the pillbox. */
    shellsAddItem(gs, &gs->shs, vp_world(201), vp_world(201), 0, 8, 2, NEUTRAL,
                  DMG_NO_PILL, FALSE);

    /* (a) The bot is sent the tank and its shell by its ally's pillbox. */
    UT_ASSERT_MSG(vp_snapshot_sends_tank(sim, 1, 2, &shellSent),
                  "under stock key the bot was not sent the hostile tank "
                  "beside its allied pillbox");
    UT_ASSERT_MSG(shellSent, "under stock key the bot was not sent the "
                  "hostile shell beside its allied pillbox");

    /* (b) The human is not: key with nothing watched grants no pill screen. */
    {
        ViewportRect vps[MAX_VIEWPORTS];
        int n = serverSimBuildViewports(sim, 0, vps, MAX_VIEWPORTS);
        UT_ASSERT_MSG(n == 1, "the human should get its tank screen alone, "
                      "got %d rects", n);
    }
    UT_ASSERT_MSG(!vp_snapshot_sends_tank(sim, 0, 2, &shellSent),
                  "under stock key the human was sent the hostile tank "
                  "beside the allied pillbox");
    UT_ASSERT_MSG(!shellSent, "under stock key the human was sent the "
                  "hostile shell beside the allied pillbox");

    /* (c) Pill view off: the bot gets no pillbox screens either. */
    serverSimSetViewPolicy(sim, viewCategoryPill, viewPolicyOff,
                           VIEW_DECAY_DEFAULT_SECS);
    UT_ASSERT_MSG(!vp_snapshot_sends_tank(sim, 1, 2, &shellSent),
                  "with pill view off the bot was sent the hostile tank");
    UT_ASSERT_MSG(!shellSent,
                  "with pill view off the bot was sent the hostile shell");
    UT_ASSERT_MSG(!vp_snapshot_sends_tank(sim, 0, 2, NULL),
                  "with pill view off the human was sent the hostile tank");

    vp_teardown_bot_ally_scene(sim);
    return 0;
}

/* 12. Under decay a bot is sent every allied pillbox's screen without the
 *     decay window: neither recipient has ever been near the pillbox, so its
 *     proximity clock is 0 for both. The bot is still sent the hostile tank
 *     beside it; the human, whose window is shut, gets the hidden stub. */
int run_view_bot_ally_pill_decay_bypass(void) {
    ServerSim *sim = NULL;

    if (vp_setup_bot_ally_scene(&sim) != 0) {
        vp_teardown_bot_ally_scene(sim);
        return 1;
    }
    serverSimSetViewPolicy(sim, viewCategoryPill, viewPolicyDecay,
                           VIEW_DECAY_DEFAULT_SECS);
    UT_ASSERT_MSG(sim->pillNearTick[0][0] == 0 && sim->pillNearTick[1][0] == 0,
                  "neither recipient should have been near the pillbox");

    UT_ASSERT_MSG(vp_snapshot_sends_tank(sim, 1, 2, NULL),
                  "under decay the bot was not sent the hostile tank beside "
                  "an allied pillbox outside its decay window");
    UT_ASSERT_MSG(!vp_snapshot_sends_tank(sim, 0, 2, NULL),
                  "under decay the human was sent the hostile tank beside an "
                  "allied pillbox outside its decay window");

    vp_teardown_bot_ally_scene(sim);
    return 0;
}

/* 13. Under always the normal sweep already gives every recipient each allied
 *     pillbox's screen, and the bot path adds nothing on top: the bot gets its
 *     tank screen and exactly one screen for the one allied pillbox. */
int run_view_bot_ally_pill_always_one_rect(void) {
    ServerSim *sim = NULL;
    ViewportRect vps[MAX_VIEWPORTS];
    int n, i, onPill = 0;

    if (vp_setup_bot_ally_scene(&sim) != 0) {
        vp_teardown_bot_ally_scene(sim);
        return 1;
    }
    serverSimSetViewPolicy(sim, viewCategoryPill, viewPolicyAlways,
                           VIEW_DECAY_DEFAULT_SECS);

    n = serverSimBuildViewports(sim, 1, vps, MAX_VIEWPORTS);
    UT_ASSERT_MSG(n == 2, "under always the bot should get its tank screen "
                  "and one pillbox screen, got %d rects", n);
    for (i = 0; i < n; i++) {
        if (vps[i].minMX <= 200 && vps[i].maxMX >= 200 &&
            vps[i].minMY <= 200 && vps[i].maxMY >= 200) {
            onPill++;
        }
    }
    UT_ASSERT_MSG(onPill == 1, "under always %d of the bot's rects cover the "
                  "pillbox, expected exactly one", onPill);

    vp_teardown_bot_ally_scene(sim);
    return 0;
}
