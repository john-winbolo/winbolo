/*
 * Pillboxes start calm: a game starts every pillbox at the normal fire
 * interval, whatever speed the map file gives it, unless the game keeps the
 * map's speeds.
 *
 * What is pinned here:
 *
 *   1. With nothing set, a game on a map with heated pillboxes starts every
 *      pillbox at pill_attack_ticks with no cooldown running, and one that
 *      was already at the normal interval is not changed.
 *
 *   2. The lobby option, LST_PILLS_START_HEATED, keeps the map's speeds. It
 *      takes exactly one byte, reads any non-zero value as on, and has its
 *      own lock bit, which adds no other lock.
 *
 *   3. The rule pill_start_from_map set to 1 by the game's own script keeps
 *      the map's speeds with the lobby option off.
 *
 *   4. The lobby-settings event says how many of the map's pillboxes are
 *      heated and whether the option is on, and both bytes survive the
 *      codec. A body that stops before them reads as off and none.
 *
 *   5. A map change puts the option back to what the server started with.
 *
 *   6. A pillbox speed written at the normal interval stops the cooldown, so
 *      the pillbox does not end one tick past normal.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "global.h"
#include "pillbox.h"
#include "game_sim.h"
#include "client_sim.h"
#include "client_sim_control.h"           /* clientSimApplyControl */
#include "control_event.h"
#include "transport_control_codec.h"
#include "server_sim.h"
#include "server_sim_internal.h"
#include "server_sim_lifecycle.h"         /* serverSimApplyLobbySetting,
                                             serverSimStartGameInPlace */
#include "server_lifecycle.h"             /* ServerInstanceConfig */
#include "wire_limits.h"
#include "everard_map.h"
#include "test_harness.h"

#define PSC_HEATED_SPEED 50

/* A lobby on Everard Island with one player seated and pillboxes 1 and 2
 * written at PSC_HEATED_SPEED, as a map file that starts them heated would
 * leave them. Every other pillbox is put at the normal interval first, so
 * the count the cases read is exactly two whatever the map itself holds. */
static ServerSim *psc_make_sim(void) {
    BYTE       emap[6000] = E_MAP;
    ServerSim *sim = serverSimCreateCompressed(emap, E_MAP_LEN,
                                               "Everard Island",
                                               gameOpen, false, 0, -1);
    GameSim   *gs;
    BYTE       n;

    if (sim == NULL) return NULL;
    serverSimSetLobbyEnabled(sim, true);
    serverSimAddPlayer(sim, 0, "P0", false);
    gs = serverSimGetGameSim(sim);
    for (n = 1; n <= pillsGetNumPills(&gs->pb); n++) {
        pillbox item;
        memset(&item, 0, sizeof(item));
        pillsGetPill(&gs->pb, &item, n);
        item.speed = (n <= 2) ? PSC_HEATED_SPEED
                              : (BYTE)gs->rules.pill_attack_ticks;
        pillsSetPill(gs, &gs->pb, &item, n);
    }
    return sim;
}

static BYTE psc_speed(ServerSim *sim, BYTE n) {
    GameSim *gs = serverSimGetGameSim(sim);
    pillbox  item;
    memset(&item, 0, sizeof(item));
    pillsGetPill(&gs->pb, &item, n);
    return item.speed;
}

static BYTE psc_cooldown(ServerSim *sim, BYTE n) {
    GameSim *gs = serverSimGetGameSim(sim);
    pillbox  item;
    memset(&item, 0, sizeof(item));
    pillsGetPill(&gs->pb, &item, n);
    return item.coolDown;
}

/* ── 1. The default: every pillbox starts at the normal interval ───────── */

int run_pills_start_calm_default(void) {
    ServerSim *sim = psc_make_sim();
    GameSim   *gs;
    BYTE       n;
    BYTE       calm;

    UT_ASSERT(sim != NULL);
    gs = serverSimGetGameSim(sim);
    UT_ASSERT(pillsGetNumPills(&gs->pb) >= 3);
    UT_ASSERT_MSG(!serverSimGetPillsStartHeated(sim),
                  "a fresh sim must not keep the map's pillbox speeds");
    UT_ASSERT(!serverSimGetPillsStartHeated(NULL));
    serverSimSetPillsStartHeated(NULL, true);  /* NULL-safe */
    UT_ASSERT(psc_speed(sim, 1) == PSC_HEATED_SPEED);
    UT_ASSERT_MSG(psc_cooldown(sim, 1) > 0,
                  "a heated pillbox should have its cooldown running");

    serverSimStartGameInPlace(sim);
    UT_ASSERT(sim->state == serverStateRunning);

    calm = (BYTE)gs->rules.pill_attack_ticks;
    for (n = 1; n <= pillsGetNumPills(&gs->pb); n++) {
        UT_ASSERT_MSG(psc_speed(sim, n) == calm,
                      "pillbox %u started at %u, want the normal %u",
                      (unsigned)n, (unsigned)psc_speed(sim, n),
                      (unsigned)calm);
        UT_ASSERT_MSG(psc_cooldown(sim, n) == 0,
                      "pillbox %u started with its cooldown at %u, want 0",
                      (unsigned)n, (unsigned)psc_cooldown(sim, n));
    }
    UT_ASSERT(pillsCountHeated(gs, &gs->pb) == 0);

    serverSimDestroy(sim);
    return 0;
}

/* ── 2. The lobby option keeps the map's speeds ────────────────────────── */

int run_pills_start_heated_lobby_option(void) {
    ServerSim *sim = psc_make_sim();
    GameSim   *gs;
    uint8_t    value[2];

    UT_ASSERT(sim != NULL);
    gs = serverSimGetGameSim(sim);

    /* A payload of the wrong length is refused and changes nothing. */
    value[0] = 1;
    value[1] = 1;
    UT_ASSERT(!serverSimApplyLobbySetting(sim, LST_PILLS_START_HEATED, value, 0));
    UT_ASSERT(!serverSimApplyLobbySetting(sim, LST_PILLS_START_HEATED, value, 2));
    UT_ASSERT(!serverSimGetPillsStartHeated(sim));

    /* On, off, and any non-zero byte reads as on. */
    UT_ASSERT(serverSimApplyLobbySetting(sim, LST_PILLS_START_HEATED, value, 1));
    UT_ASSERT(serverSimGetPillsStartHeated(sim));
    value[0] = 0;
    UT_ASSERT(serverSimApplyLobbySetting(sim, LST_PILLS_START_HEATED, value, 1));
    UT_ASSERT(!serverSimGetPillsStartHeated(sim));
    value[0] = 2;
    UT_ASSERT(serverSimApplyLobbySetting(sim, LST_PILLS_START_HEATED, value, 1));
    UT_ASSERT(serverSimGetPillsStartHeated(sim));

    /* The lock bit is the setting's own, and locking it locks nothing
     * else: no other setting writes this value. */
    UT_ASSERT_MSG(serverSimGetSettingLockBit(LST_PILLS_START_HEATED)
                      == LOBBY_LOCK_PILLS_HEATED,
                  "LST_PILLS_START_HEATED lock bit = 0x%08X, want 0x%08X",
                  (unsigned)serverSimGetSettingLockBit(LST_PILLS_START_HEATED),
                  (unsigned)LOBBY_LOCK_PILLS_HEATED);
    UT_ASSERT(serverSimAddImpliedLocks(LOBBY_LOCK_PILLS_HEATED)
                  == LOBBY_LOCK_PILLS_HEATED);
    UT_ASSERT(!serverSimIsSettingLocked(sim, LST_PILLS_START_HEATED));
    serverSimSetServerLocks(sim, LOBBY_LOCK_PILLS_HEATED);
    UT_ASSERT(serverSimIsSettingLocked(sim, LST_PILLS_START_HEATED));
    serverSimSetServerLocks(sim, 0u);

    serverSimStartGameInPlace(sim);
    UT_ASSERT(sim->state == serverStateRunning);

    UT_ASSERT_MSG(psc_speed(sim, 1) == PSC_HEATED_SPEED,
                  "pillbox 1 started at %u with the option on, want the "
                  "map's %u",
                  (unsigned)psc_speed(sim, 1), (unsigned)PSC_HEATED_SPEED);
    UT_ASSERT(psc_speed(sim, 2) == PSC_HEATED_SPEED);
    UT_ASSERT_MSG(psc_cooldown(sim, 1) > 0,
                  "a pillbox kept heated must still cool down");
    UT_ASSERT(psc_speed(sim, 3) == (BYTE)gs->rules.pill_attack_ticks);

    serverSimDestroy(sim);
    return 0;
}

/* ── 3. The rule keeps the map's speeds ────────────────────────────────── */

/* Stands in for a script's boot: the start resets the table to classic and
 * then makes this call, which is where a script's own rules are written. */
static void psc_boot_sets_rule(void *ctx) {
    ServerSim *sim = (ServerSim *)ctx;
    sim->sim.rules.pill_start_from_map = 1;
}

int run_pills_start_heated_rule(void) {
    ServerSim *sim = psc_make_sim();

    UT_ASSERT(sim != NULL);
    UT_ASSERT(!serverSimGetPillsStartHeated(sim));
    sim->scenarioRoundBoot    = psc_boot_sets_rule;
    sim->scenarioRoundBootCtx = sim;

    serverSimStartGameInPlace(sim);
    UT_ASSERT(sim->state == serverStateRunning);
    UT_ASSERT(sim->sim.rules.pill_start_from_map == 1);

    UT_ASSERT_MSG(psc_speed(sim, 1) == PSC_HEATED_SPEED,
                  "pillbox 1 started at %u with pill_start_from_map 1, want "
                  "the map's %u",
                  (unsigned)psc_speed(sim, 1), (unsigned)PSC_HEATED_SPEED);
    UT_ASSERT(psc_speed(sim, 2) == PSC_HEATED_SPEED);

    sim->scenarioRoundBoot    = NULL;
    sim->scenarioRoundBootCtx = NULL;
    serverSimDestroy(sim);
    return 0;
}

/* ── 4. What the lobby is told ─────────────────────────────────────────── */

int run_pills_start_heated_lobby_event(void) {
    ControlEncodeBodyFn benc =
        transportControlCodecBodyEncoder(CTRL_LOBBY_SETTINGS);
    ControlDecodeBodyFn bdec =
        transportControlCodecBodyDecoder(CTRL_LOBBY_SETTINGS);
    ServerSim   *sim = psc_make_sim();
    uint8_t      body[MAX_CONTROL_PACKET];
    ControlEvent in, out;
    size_t       len = 0;
    uint8_t      value[1];

    UT_ASSERT(sim != NULL);
    UT_ASSERT(benc != NULL && bdec != NULL);

    /* The count of heated pillboxes, with the option off and then on. */
    memset(&in, 0, sizeof(in));
    serverSimFillLobbySettingsEvent(sim, &in);
    UT_ASSERT_MSG(in.u.lobbySettings.lobbyHeatedPillCount == 2,
                  "the lobby was told %u heated pillboxes, want 2",
                  (unsigned)in.u.lobbySettings.lobbyHeatedPillCount);
    UT_ASSERT(!in.u.lobbySettings.lobbyPillsStartHeated);

    value[0] = 1;
    UT_ASSERT(serverSimApplyLobbySetting(sim, LST_PILLS_START_HEATED, value, 1));
    memset(&in, 0, sizeof(in));
    serverSimFillLobbySettingsEvent(sim, &in);
    UT_ASSERT(in.u.lobbySettings.lobbyPillsStartHeated);
    UT_ASSERT(in.u.lobbySettings.lobbyHeatedPillCount == 2);

    /* Out and back. Positional sound is set too, so the byte ahead of the
     * pair is a 1 and a read one place out shows. */
    in.u.lobbySettings.lobbyPositionalSound = true;
    UT_ASSERT(benc(&in, NULL, body, sizeof(body), &len) == ENCODE_OK);
    memset(&out, 0, sizeof(out));
    UT_ASSERT(bdec(body, len, &out));
    UT_ASSERT_MSG(out.u.lobbySettings.lobbyPillsStartHeated,
                  "the option on did not survive the codec");
    UT_ASSERT_MSG(out.u.lobbySettings.lobbyHeatedPillCount == 2,
                  "the heated count read back as %u, want 2",
                  (unsigned)out.u.lobbySettings.lobbyHeatedPillCount);
    UT_ASSERT(out.u.lobbySettings.lobbyPositionalSound);

    /* A body with no scenario ends on the pair, the pauses per player byte
     * and the host bot capacity byte behind it, so a body four bytes short
     * has neither of the pair: off, none, and the byte ahead of them kept. */
    UT_ASSERT(in.u.lobbySettings.scenarioSource == lobbyScenarioNone);
    memset(&out, 0, sizeof(out));
    UT_ASSERT_MSG(bdec(body, len - 4, &out),
                  "a body with no pillbox start bytes failed to decode");
    UT_ASSERT_MSG(!out.u.lobbySettings.lobbyPillsStartHeated,
                  "a body with no pillbox start bytes must read as off");
    UT_ASSERT(out.u.lobbySettings.lobbyHeatedPillCount == 0);
    UT_ASSERT(out.u.lobbySettings.lobbyPositionalSound);

    /* The client mirrors both. */
    {
        ClientSim *cs = clientSimAlloc();
        UT_ASSERT(cs != NULL);
        clientSimCreate(cs);
        UT_ASSERT(!clientSimIsLobbyPillsStartHeated(cs));
        UT_ASSERT(clientSimGetLobbyHeatedPillCount(cs) == 0);
        clientSimApplyControl(cs, &in);
        UT_ASSERT_MSG(clientSimIsLobbyPillsStartHeated(cs),
                      "the client did not take the option from the event");
        UT_ASSERT(clientSimGetLobbyHeatedPillCount(cs) == 2);
        clientSimDestroy(cs);
    }

    serverSimDestroy(sim);
    return 0;
}

/* ── 5. A map change puts the option back ──────────────────────────────── */

int run_pills_start_heated_map_change_resets(void) {
    BYTE                 emap[6000] = E_MAP;
    ServerSim           *sim;
    ServerInstanceConfig cfg;
    uint8_t              value[1];

    /* A server started with the option off: a host's tick lasts until the
     * next map. serverSimApplyInstanceConfig is what startup runs, and its
     * tail takes the snapshot the map change restores from. */
    sim = psc_make_sim();
    UT_ASSERT(sim != NULL);
    memset(&cfg, 0, sizeof(cfg));
    serverSimApplyInstanceConfig(sim, &cfg);
    value[0] = 1;
    UT_ASSERT(serverSimApplyLobbySetting(sim, LST_PILLS_START_HEATED, value, 1));
    UT_ASSERT(serverSimGetPillsStartHeated(sim));
    UT_ASSERT(serverSimReloadCompressedInMemory(sim, emap, E_MAP_LEN,
                                                "Everard Island"));
    UT_ASSERT_MSG(!serverSimGetPillsStartHeated(sim),
                  "the option stayed on across a map change");
    serverSimDestroy(sim);

    /* A server started with it on keeps it on across a map change, and gets
     * it back on after a host turned it off for one map. */
    sim = psc_make_sim();
    UT_ASSERT(sim != NULL);
    serverSimSetPillsStartHeated(sim, true);
    memset(&cfg, 0, sizeof(cfg));
    serverSimApplyInstanceConfig(sim, &cfg);
    value[0] = 0;
    UT_ASSERT(serverSimApplyLobbySetting(sim, LST_PILLS_START_HEATED, value, 1));
    UT_ASSERT(!serverSimGetPillsStartHeated(sim));
    UT_ASSERT(serverSimReloadCompressedInMemory(sim, emap, E_MAP_LEN,
                                                "Everard Island"));
    UT_ASSERT_MSG(serverSimGetPillsStartHeated(sim),
                  "the operator's value was not restored on a map change");
    serverSimDestroy(sim);
    return 0;
}

/* ── 6. A speed written at normal stops the cooldown ───────────────────── */

int run_pills_set_normal_speed_stops_cooldown(void) {
    ServerSim *sim = psc_make_sim();
    GameSim   *gs;
    pillbox    item;
    BYTE       calm;

    UT_ASSERT(sim != NULL);
    gs   = serverSimGetGameSim(sim);
    calm = (BYTE)gs->rules.pill_attack_ticks;
    UT_ASSERT(psc_speed(sim, 1) == PSC_HEATED_SPEED);
    UT_ASSERT(psc_cooldown(sim, 1) > 0);

    memset(&item, 0, sizeof(item));
    pillsGetPill(&gs->pb, &item, 1);
    item.speed = calm;
    pillsSetPill(gs, &gs->pb, &item, 1);

    UT_ASSERT(psc_speed(sim, 1) == calm);
    UT_ASSERT_MSG(psc_cooldown(sim, 1) == 0,
                  "a pillbox written at the normal interval kept its "
                  "cooldown at %u; it would end at one past normal",
                  (unsigned)psc_cooldown(sim, 1));

    /* pillsCalmAll leaves the same state, and says how many it changed. */
    UT_ASSERT(pillsCountHeated(gs, &gs->pb) == 1);
    UT_ASSERT(pillsCalmAll(gs, &gs->pb) == 1);
    UT_ASSERT(psc_speed(sim, 2) == calm);
    UT_ASSERT(psc_cooldown(sim, 2) == 0);
    UT_ASSERT(pillsCalmAll(gs, &gs->pb) == 0);

    serverSimDestroy(sim);
    return 0;
}
