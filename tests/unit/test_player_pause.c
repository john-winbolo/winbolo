/*
 * Pauses per player: the setting that says how many times each human player
 * may pause the game in one game, 0 (players cannot pause) to
 * SIM_PAUSES_PER_PLAYER_MAX.
 *
 * What is pinned here:
 *
 *   1. The server's setter stores a value above the top as the top, and a
 *      NULL sim reads as 0.
 *
 *   2. The lobby setting, LST_PAUSES_PER_PLAYER. The host changes it through
 *      CMD_LOBBY_SETTING and a non-host is refused the same way as every
 *      other setting on that arm; a byte above the top is refused. The value
 *      reaches a client through the lobby-settings event and its codec, and
 *      a byte above the top from the wire reads as the top. An emptied lobby
 *      goes back to the value the server started with.
 *
 *   2a. Where that starting value comes from. A sim, and a server started
 *      from a zeroed config (single player, the web client, the bot-only
 *      tools), starts at 0. A desktop host sets its [HOSTING] value on the
 *      sim before startup: the lobby starts with it, a lobby change lasts
 *      across games until the lobby empties, and then the hosting value
 *      comes back. The preference reader clamps a damaged value.
 *
 *   3. The recorded game settings carry the count in their last byte, and a
 *      recording one byte shorter, made before the byte existed, reads as 0.
 *
 *   4. A player's own pause (serverSimPlayerPause, CMD_PLAYER_PAUSE): the
 *      count per player, kept by slot and cleared when the player leaves,
 *      the setting at none, the time limit, the 30 second rule for other
 *      players, the countdown with no tick in it, the cooldown, the pauser
 *      leaving, the seats and states
 *      that may not pause, a console pause during a player's pause, the
 *      console's resume, the command's wire packet and its dispatch. The
 *      records each end writes are in test_log_roundtrip.c
 *      (player_pause_records), beside the walk of a recording.
 *
 *   5. What the players are told by CTRL_PAUSE_STATE: the fields of a
 *      player's pause, one event for each change of the countdown and the
 *      cooldown and none between, nothing new from a server with the
 *      setting at 0, the join sync, and the counts a new game gives back.
 *      The codec is in test_pause_state_codec.c and a spectator's copy at
 *      the countdown in test_sim_pause.c.
 *
 *   6. The client's copy of that state and its times counted down.
 *
 *   7. Votes in a player's pause: a vote passed in the pause ends the game
 *      from the pause, after the return-to-lobby countdown, with the pause
 *      ended and no tick run; a vote nobody else answers fails at its
 *      deadline in the pause. Two clients over loopback are in
 *      test_sim_pause.c (loopback_player_pause_vote_to_lobby).
 *
 * The -playerpauses option itself, and the dedicated server's default of
 * SIM_PAUSES_PER_PLAYER_NETWORK_DEFAULT without it, are in servermain.c's
 * main(), which the unit test binary does not link, so they are not driven
 * here.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "global.h"
#include "client_command.h"               /* CMD_LOBBY_SETTING, CmdResult */
#include "client_sim.h"
#include "client_sim_control.h"           /* clientSimApplyControl */
#include "control_event.h"
#include "transport_control_codec.h"
#include "server_sim.h"
#include "server_sim_lifecycle.h"         /* serverSimApplyInstanceConfig,
                                             serverSimApplyLobbySetting */
#include "server_lifecycle.h"             /* ServerInstanceConfig */
#include "server/sim/server_sim_shared.h" /* serverSimResetLobbyToDefaults */
#include "server_dedicated_log.h"         /* serverDedicatedLogBuildSettings */
#include "game_settings_blob.h"           /* the log viewer's decode */
#include "threads.h"
#include "wire_limits.h"                  /* LST_PAUSES_PER_PLAYER */
#include "everard_map.h"
#include "bolo_addr.h"                    /* boloAddrParse */
#include "server_sim_internal.h"          /* the pause state and the sim's
                                             state, start delay and bots */
#include "client_sim_internal.h"          /* the arrival time of the pause
                                             event, the seat and spectator
                                             flag */
#include "server_sim_join.h"              /* serverSimSetRejoinAddress */
#include "transport_command_codec.h"      /* commandCodecEncode / Decode */
#include "netpacks.h"                     /* PACKET_PLAYER_PAUSE */
#include "test_harness.h"

static ServerSim *pp_make_lobby_sim(void) {
    BYTE emap[6000] = E_MAP;
    ServerSim *sim = serverSimCreateCompressed(emap, E_MAP_LEN,
                                               "Everard Island",
                                               gameOpen, false, 0, -1);
    if (sim == NULL) return NULL;
    serverSimSetLobbyEnabled(sim, true);
    return sim;
}

/* The command the lobby's Pauses per player combo sends, driven through the
 * dispatcher the way a real client reaches it. The dispatcher asserts the
 * threads mutex, so it is held across the call. */
static CmdResult pp_apply(ServerSim *sim, int senderSlot, uint8_t count) {
    ClientCommand cmd;
    CmdResult     r;

    memset(&cmd, 0, sizeof(cmd));
    cmd.type   = CMD_LOBBY_SETTING;
    cmd.cmdSeq = 1;
    cmd.u.lobbySetting.settingType = LST_PAUSES_PER_PLAYER;
    cmd.u.lobbySetting.valueLen    = 1;
    cmd.u.lobbySetting.value[0]    = count;
    threadsWaitForMutex();
    r = serverSimApplyCommand(sim, senderSlot, &cmd);
    threadsReleaseMutex();
    return r;
}

/* What a client reads after the server's lobby-settings event has been
 * through the body codec and applied, as the control channel delivers it. */
static int pp_client_reads(const ControlEvent *in, uint8_t *outCount) {
    ControlEncodeBodyFn benc =
        transportControlCodecBodyEncoder(CTRL_LOBBY_SETTINGS);
    ControlDecodeBodyFn bdec =
        transportControlCodecBodyDecoder(CTRL_LOBBY_SETTINGS);
    uint8_t      body[MAX_CONTROL_PACKET];
    size_t       len = 0;
    ControlEvent out;
    ClientSim   *cs;

    UT_ASSERT(benc != NULL && bdec != NULL);
    UT_ASSERT(benc(in, NULL, body, sizeof(body), &len) == ENCODE_OK);
    memset(&out, 0, sizeof(out));
    UT_ASSERT(bdec(body, len, &out));

    cs = clientSimAlloc();
    UT_ASSERT(cs != NULL);
    clientSimCreate(cs);
    UT_ASSERT_MSG(clientSimGetPausesPerPlayer(cs) == 0,
                  "a client with no settings event must read 0");
    clientSimApplyControl(cs, &out);
    *outCount = clientSimGetPausesPerPlayer(cs);
    clientSimDestroy(cs);
    return 0;
}

/* ── 1. The setter's range ─────────────────────────────────────────── */

int run_player_pauses_setting_clamps(void) {
    ServerSim *sim = pp_make_lobby_sim();
    UT_ASSERT(sim != NULL);

    UT_ASSERT_MSG(serverSimGetPausesPerPlayer(sim) == 0,
                  "a new server must start with no player pauses");

    serverSimSetPausesPerPlayer(sim, 0);
    UT_ASSERT(serverSimGetPausesPerPlayer(sim) == 0);
    serverSimSetPausesPerPlayer(sim, 2);
    UT_ASSERT(serverSimGetPausesPerPlayer(sim) == 2);
    serverSimSetPausesPerPlayer(sim, 3);
    UT_ASSERT(serverSimGetPausesPerPlayer(sim) == 3);
    serverSimSetPausesPerPlayer(sim, 7);
    UT_ASSERT_MSG(serverSimGetPausesPerPlayer(sim) == 3,
                  "7 was stored as %u, want 3",
                  (unsigned)serverSimGetPausesPerPlayer(sim));

    UT_ASSERT(serverSimGetPausesPerPlayer(NULL) == 0);
    serverSimSetPausesPerPlayer(NULL, 2);  /* NULL-safe */

    serverSimDestroy(sim);
    return 0;
}

/* ── 2. The lobby setting, from the host to a client ───────────────── */

int run_player_pauses_lobby_setting(void) {
    ServerSim           *sim = pp_make_lobby_sim();
    ServerInstanceConfig cfg;
    ControlEvent         evt;
    uint8_t              got = 0xFF;
    uint8_t              value[1];
    UT_ASSERT(sim != NULL);

    /* No lock bit, but a known setting: 0, not the unknown answer the
       dispatcher drops without applying. */
    UT_ASSERT(serverSimGetSettingLockBit(LST_PAUSES_PER_PLAYER) == 0u);

    /* Host in slot 0, so lobbyClientMayEdit(sim, 0) answers true. */
    serverSimAddPlayer(sim, 0, "Host", false);
    UT_ASSERT_MSG(pp_apply(sim, 0, 2) == CMD_OK,
                  "the host's Pauses per player edit was refused");
    UT_ASSERT(serverSimGetPausesPerPlayer(sim) == 2);

    /* A byte above the top is a malformed command, not a clamp. */
    UT_ASSERT_MSG(pp_apply(sim, 0, 4) == CMD_REJECT_INVALID,
                  "a count of 4 must be refused as INVALID");
    UT_ASSERT(serverSimGetPausesPerPlayer(sim) == 2);

    /* A player who is not the host and has no open-host grant cannot set
       it, the same as every other setting on this arm. */
    serverSimAddPlayer(sim, 1, "Joiner", false);
    UT_ASSERT_MSG(pp_apply(sim, 1, 3) == CMD_REJECT_NOT_HOST,
                  "a non-host's edit must be refused as NOT_HOST");
    UT_ASSERT_MSG(serverSimGetPausesPerPlayer(sim) == 2,
                  "a refused non-host edit still changed the value");

    /* The event every viewer is sent, and the join sync, carries it, and a
       client reads it back. */
    memset(&evt, 0, sizeof(evt));
    serverSimFillLobbySettingsEvent(sim, &evt);
    UT_ASSERT(evt.u.lobbySettings.lobbyPausesPerPlayer == 2);
    UT_ASSERT(pp_client_reads(&evt, &got) == 0);
    UT_ASSERT_MSG(got == 2, "the client read %u, want 2", (unsigned)got);

    /* A byte above the top from the wire reads as the top. */
    evt.u.lobbySettings.lobbyPausesPerPlayer = 9;
    UT_ASSERT(pp_client_reads(&evt, &got) == 0);
    UT_ASSERT_MSG(got == 3, "a wire count of 9 read as %u, want 3",
                  (unsigned)got);

    /* A NULL client reads 0. */
    UT_ASSERT(clientSimGetPausesPerPlayer(NULL) == 0);

    serverSimDestroy(sim);

    /* The server starts with 1, as -playerpauses 1 sets it; a host makes it
       3; the emptied lobby goes back to 1. serverSimApplyInstanceConfig is
       what server startup runs, and its tail takes the snapshot the reset
       restores from. */
    sim = pp_make_lobby_sim();
    UT_ASSERT(sim != NULL);
    serverSimSetPausesPerPlayer(sim, 1);
    memset(&cfg, 0, sizeof(cfg));
    serverSimApplyInstanceConfig(sim, &cfg);
    value[0] = 3;
    UT_ASSERT(serverSimApplyLobbySetting(sim, LST_PAUSES_PER_PLAYER, value, 1));
    UT_ASSERT(serverSimGetPausesPerPlayer(sim) == 3);
    serverSimResetLobbyToDefaults(sim);
    UT_ASSERT_MSG(serverSimGetPausesPerPlayer(sim) == 1,
                  "the emptied lobby read %u, want the startup value 1",
                  (unsigned)serverSimGetPausesPerPlayer(sim));
    serverSimDestroy(sim);
    return 0;
}

/* ── 2a. Where a server's starting value comes from ────────────────── */

/* A lobby server built the way gameFrontSetupServer builds a game hosted
 * from the desktop: the [HOSTING] Pauses Per Player value set on the sim,
 * then a config with no pauses field brought up through
 * serverSimApplyInstanceConfig, the startup step that takes the lobby
 * snapshot. perPlayer < 0 leaves the sim's own value, as every other server
 * that starts from a zeroed config does. */
static ServerSim *pp_make_started_lobby(int perPlayer) {
    BYTE emap[6000] = E_MAP;
    ServerInstanceConfig cfg;
    ServerSim *sim = serverSimCreateCompressed(emap, E_MAP_LEN,
                                               "Everard Island",
                                               gameOpen, false, 0, -1);
    if (sim == NULL) return NULL;
    if (perPlayer >= 0) {
        serverSimSetPausesPerPlayer(sim, (uint8_t)perPlayer);
    }
    memset(&cfg, 0, sizeof(cfg));
    cfg.lobbyEnabled      = true;
    cfg.emptyResetEnabled = true;
    serverSimApplyInstanceConfig(sim, &cfg);
    return sim;
}

/* A sim starts with players unable to pause, and a server started from a
 * zeroed config (single player, the web client, bg_game, braintest, the gym)
 * keeps that: the network default of 2 is set only by the dedicated server
 * and the desktop host. With a lobby, an emptied lobby stays at 0; with no
 * lobby, the running game is at 0. */
int run_player_pauses_zeroed_config_none(void) {
    BYTE emap[6000] = E_MAP;
    ServerInstanceConfig cfg;
    ServerSim *sim;

    UT_ASSERT(SIM_PAUSES_PER_PLAYER_NETWORK_DEFAULT == 2);

    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                    gameOpen, false, 0, -1);
    UT_ASSERT(sim != NULL);
    UT_ASSERT_MSG(serverSimGetPausesPerPlayer(sim) == 0,
                  "a new sim started with %u pauses per player, want 0",
                  (unsigned)serverSimGetPausesPerPlayer(sim));
    serverSimDestroy(sim);

    sim = pp_make_started_lobby(-1);
    UT_ASSERT(sim != NULL);
    UT_ASSERT_MSG(serverSimGetPausesPerPlayer(sim) == 0,
                  "a lobby from a zeroed config started with %u, want 0",
                  (unsigned)serverSimGetPausesPerPlayer(sim));
    serverSimAddPlayer(sim, 0, "Host", false);
    serverSimRemovePlayer(sim, 0);
    UT_ASSERT(serverSimGetNumHumans(sim) == 0);
    UT_ASSERT_MSG(serverSimGetPausesPerPlayer(sim) == 0,
                  "the emptied lobby read %u, want 0",
                  (unsigned)serverSimGetPausesPerPlayer(sim));
    serverSimDestroy(sim);

    sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                    gameOpen, false, 0, -1);
    UT_ASSERT(sim != NULL);
    memset(&cfg, 0, sizeof(cfg));
    cfg.skipLobby = true;
    serverSimApplyInstanceConfig(sim, &cfg);
    UT_ASSERT_MSG(serverSimGetPausesPerPlayer(sim) == 0,
                  "a no-lobby server from a zeroed config started with %u, "
                  "want 0", (unsigned)serverSimGetPausesPerPlayer(sim));
    serverSimDestroy(sim);
    return 0;
}

/* The desktop host's [HOSTING] value, 1 and then 3: the lobby starts with
 * it; the host changes it in the lobby; the change lasts through a game and
 * the return to the lobby, and into the next game; the last player leaving
 * puts the lobby back to the hosting value. */
int run_player_pauses_hosting_value_carries(void) {
    static const uint8_t hosting[2] = { 1, 3 };
    for (int i = 0; i < 2; i++) {
        uint8_t    start  = hosting[i];
        uint8_t    lobby  = (uint8_t)(start == 1 ? 3 : 1);
        ServerSim *sim    = pp_make_started_lobby(start);
        UT_ASSERT(sim != NULL);
        UT_ASSERT_MSG(serverSimGetPausesPerPlayer(sim) == start,
                      "the hosted lobby started with %u, want the hosting "
                      "value %u", (unsigned)serverSimGetPausesPerPlayer(sim),
                      (unsigned)start);

        serverSimAddPlayer(sim, 0, "Host", false);
        UT_ASSERT_MSG(pp_apply(sim, 0, lobby) == CMD_OK,
                      "the host's lobby change to %u was refused",
                      (unsigned)lobby);
        UT_ASSERT(serverSimGetPausesPerPlayer(sim) == lobby);

        serverSimStartGame(sim);
        UT_ASSERT_MSG(serverSimGetPausesPerPlayer(sim) == lobby,
                      "the game started with %u, want the lobby's %u",
                      (unsigned)serverSimGetPausesPerPlayer(sim),
                      (unsigned)lobby);
        serverSimReturnToLobby(sim);
        UT_ASSERT_MSG(serverSimGetPausesPerPlayer(sim) == lobby,
                      "back in the lobby after the game it read %u, want "
                      "the lobby's %u", (unsigned)serverSimGetPausesPerPlayer(sim),
                      (unsigned)lobby);
        serverSimStartGame(sim);
        UT_ASSERT_MSG(serverSimGetPausesPerPlayer(sim) == lobby,
                      "the second game started with %u, want %u",
                      (unsigned)serverSimGetPausesPerPlayer(sim),
                      (unsigned)lobby);
        serverSimReturnToLobby(sim);

        serverSimRemovePlayer(sim, 0);
        UT_ASSERT(serverSimGetNumHumans(sim) == 0);
        UT_ASSERT_MSG(serverSimGetPausesPerPlayer(sim) == start,
                      "the emptied lobby read %u, want the hosting value %u",
                      (unsigned)serverSimGetPausesPerPlayer(sim),
                      (unsigned)start);
        serverSimDestroy(sim);
    }
    return 0;
}

/* The [HOSTING] Pauses Per Player preference as gameFrontGetPrefs reads it:
 * no value or a damaged one gives the network default, a number in range
 * reads as written, and one out of range reads as the nearest end. */
int run_player_pauses_hosting_pref(void) {
    UT_ASSERT(hostingPausesPerPlayerResolve(NULL) ==
              SIM_PAUSES_PER_PLAYER_NETWORK_DEFAULT);
    UT_ASSERT(hostingPausesPerPlayerResolve("") ==
              SIM_PAUSES_PER_PLAYER_NETWORK_DEFAULT);
    UT_ASSERT(hostingPausesPerPlayerResolve("abc") ==
              SIM_PAUSES_PER_PLAYER_NETWORK_DEFAULT);
    UT_ASSERT(hostingPausesPerPlayerResolve("2x") ==
              SIM_PAUSES_PER_PLAYER_NETWORK_DEFAULT);

    UT_ASSERT_MSG(hostingPausesPerPlayerResolve("0") == 0,
                  "0 must read as players cannot pause");
    UT_ASSERT(hostingPausesPerPlayerResolve("1") == 1);
    UT_ASSERT(hostingPausesPerPlayerResolve("2") == 2);
    UT_ASSERT(hostingPausesPerPlayerResolve("3") == 3);

    UT_ASSERT(hostingPausesPerPlayerResolve("4") == SIM_PAUSES_PER_PLAYER_MAX);
    UT_ASSERT(hostingPausesPerPlayerResolve("99999999999999999999") ==
              SIM_PAUSES_PER_PLAYER_MAX);
    UT_ASSERT(hostingPausesPerPlayerResolve("-1") == 0);
    UT_ASSERT(hostingPausesPerPlayerResolve("-99999999999999999999") == 0);
    return 0;
}

/* ── 3. The recorded game settings ─────────────────────────────────── */

int run_player_pauses_settings_blob(void) {
    ServerSim *sim;
    char blob[64];
    const unsigned char *payload;
    int len;
    LvGameSettings got;

    sim = ut_make_running_sim("Tester");
    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim failed");
    serverSimSetPausesPerPlayer(sim, 2);
    /* Set so the byte ahead of the count is not zero, and a reader one
       place out shows. */
    serverSimSetPositionalSound(sim, true);

    memset(blob, 0x5A, sizeof(blob));
    serverDedicatedLogBuildSettings(sim, blob);
    len = (unsigned char)blob[0];
    payload = (const unsigned char *)blob + 1;

    UT_ASSERT_MSG(len == LOG_SETTINGS_PAYLOAD_LEN &&
                      len == LV_GAME_SETTINGS_FULL_LEN && len == 18,
                  "settings length byte = %d, want 18", len);
    UT_ASSERT_MSG(payload[17] == 2, "the count at offset 17 is %u, want 2",
                  (unsigned)payload[17]);

    memset(&got, 0, sizeof(got));
    UT_ASSERT_MSG(lvGameSettingsDecode(payload, len, &got),
                  "decode of a full-length payload failed");
    UT_ASSERT_MSG(got.pausesPerPlayer == 2, "decoded %d, want 2",
                  got.pausesPerPlayer);
    UT_ASSERT(got.positionalSound);

    /* A recording from before the byte: one byte shorter. The count reads
       as 0 and the byte ahead of it is still read. */
    memset(&got, 0, sizeof(got));
    got.pausesPerPlayer = 7;  /* so a decode that leaves it alone shows */
    UT_ASSERT_MSG(lvGameSettingsDecode(payload, len - 1, &got),
                  "decode of the old length failed");
    UT_ASSERT_MSG(got.pausesPerPlayer == 0,
                  "a recording without the byte decoded %d, want 0",
                  got.pausesPerPlayer);
    UT_ASSERT_MSG(got.positionalSound,
                  "the old length lost the settings-flags byte ahead of it");

    serverSimDestroy(sim);
    return 0;
}

/* ── 4. A player's own pause ───────────────────────────────────────── */

/* Frames a second, as server_sim_pause.c counts them, and the limits in
 * frames. */
#define TP_FPS             50u
#define TP_COUNTDOWN       ((uint32_t)SIM_TIMEOUT_COUNTDOWN_SECONDS * TP_FPS)
#define TP_COOLDOWN        ((uint32_t)SIM_TIMEOUT_COOLDOWN_SECONDS * TP_FPS)
#define TP_OTHERS_RESUME   ((uint32_t)SIM_TIMEOUT_OTHERS_RESUME_SECONDS * TP_FPS)
#define TP_MAX             ((uint32_t)SIM_TIMEOUT_MAX_SECONDS * TP_FPS)

static uint32_t tpFrame;

/* n frames the way the server loop runs them: the pause step every frame,
 * and a tick only when the game is not paused. */
static void tp_frames(ServerSim *sim, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        serverSimLocalTick(sim, tpFrame++, NULL, NULL);
    }
}

/* The address a seat's player connects from, as the UDP join gives it. Two
 * players behind one address still have a count each. */
static void tp_set_addr(ServerSim *sim, BYTE slot, const char *text) {
    BoloAddr addr;
    if (boloAddrParse(text, 27500, &addr)) {
        serverSimSetRejoinAddress(sim, slot, &addr);
    }
}

/* A running no-lobby game with two human players, Alice in slot 0 and Bob
 * in slot 1, and the setting at perPlayer. */
static ServerSim *tp_make_game(uint8_t perPlayer) {
    ServerSim *sim = ut_make_running_sim("Alice");
    if (sim == NULL) return NULL;
    serverSimAddPlayer(sim, 1, "Bob", false);
    serverSimSetPausesPerPlayer(sim, perPlayer);
    tpFrame = 0;
    return sim;
}

/* Through the countdown to the first frame that runs a tick again. */
static void tp_end_countdown(ServerSim *sim) {
    tp_frames(sim, TP_COUNTDOWN + 1);
}

int run_player_pause_count(void) {
    ServerSim *sim = tp_make_game(2);
    UT_ASSERT(sim != NULL);
    UT_ASSERT(serverSimGetPlayerPausesLeft(sim, 0) == 2);

    for (int i = 0; i < 2; i++) {
        SimPlayerPauseResult r = serverSimPlayerPause(sim, 0, true);
        UT_ASSERT_MSG(r == SIM_PLAYER_PAUSE_OK, "pause %d refused (%d)", i + 1,
                      (int)r);
        UT_ASSERT(serverSimIsGamePaused(sim) && serverSimIsPlayerTimeout(sim));
        UT_ASSERT(serverSimGetPlayerTimeoutSlot(sim) == 0);
        UT_ASSERT_MSG(serverSimGetPlayerPausesLeft(sim, 0) == (uint8_t)(1 - i),
                      "after pause %d: %u left", i + 1,
                      (unsigned)serverSimGetPlayerPausesLeft(sim, 0));
        tp_frames(sim, TP_FPS);
        UT_ASSERT(serverSimPlayerPause(sim, 0, false) == SIM_PLAYER_PAUSE_OK);
        tp_end_countdown(sim);
        UT_ASSERT(!serverSimIsGamePaused(sim) && !serverSimIsPlayerTimeout(sim));
        tp_frames(sim, TP_COOLDOWN);
        UT_ASSERT(serverSimGetPlayerPauseCooldown(sim) == 0);
    }

    SimPlayerPauseResult r = serverSimPlayerPause(sim, 0, true);
    UT_ASSERT_MSG(r == SIM_PLAYER_PAUSE_NONE_LEFT,
                  "a third pause must be refused NONE_LEFT (got %d)", (int)r);
    UT_ASSERT(!serverSimIsGamePaused(sim));
    UT_ASSERT(serverSimGetPlayerPausesLeft(sim, 0) == 0);
    UT_ASSERT_MSG(serverSimGetPlayerPausesLeft(sim, 1) == 2,
                  "Alice's pauses were counted against Bob");
    serverSimDestroy(sim);
    return 0;
}

int run_player_pause_setting_none(void) {
    ServerSim *sim = tp_make_game(0);
    UT_ASSERT(sim != NULL);
    for (BYTE s = 0; s < 2; s++) {
        UT_ASSERT(serverSimPlayerPause(sim, s, true) == SIM_PLAYER_PAUSE_OFF);
        UT_ASSERT(serverSimPlayerPause(sim, s, false) == SIM_PLAYER_PAUSE_OFF);
        UT_ASSERT(serverSimGetPlayerPausesLeft(sim, s) == 0);
    }
    UT_ASSERT(serverSimGetPauseFlags(sim) == 0 && !serverSimIsPlayerTimeout(sim));
    serverSimDestroy(sim);
    return 0;
}

int run_player_pause_time_limit(void) {
    ServerSim *sim = tp_make_game(1);
    UT_ASSERT(sim != NULL);
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    UT_ASSERT(serverSimGetPlayerTimeoutSecondsLeft(sim) == SIM_TIMEOUT_MAX_SECONDS);
    tp_frames(sim, 30 * TP_FPS);
    UT_ASSERT_MSG(serverSimGetPlayerTimeoutSecondsLeft(sim) ==
                      SIM_TIMEOUT_MAX_SECONDS - 30,
                  "%u s left after 30 s",
                  (unsigned)serverSimGetPlayerTimeoutSecondsLeft(sim));

    tp_frames(sim, TP_MAX - 30 * TP_FPS - 1);
    UT_ASSERT_MSG(serverSimGetPlayerTimeoutCountdown(sim) == 0 &&
                      serverSimGetPlayerTimeoutSecondsLeft(sim) == 1,
                  "the countdown started before the time limit");
    tp_frames(sim, 1);
    UT_ASSERT_MSG(serverSimGetPlayerTimeoutCountdown(sim) ==
                      SIM_TIMEOUT_COUNTDOWN_SECONDS,
                  "the time limit did not start the countdown (%u)",
                  (unsigned)serverSimGetPlayerTimeoutCountdown(sim));
    UT_ASSERT(serverSimGetPlayerTimeoutSecondsLeft(sim) == 0);
    UT_ASSERT(sim->pause.timeout.endReason == SIM_PAUSE_REASON_TIME_LIMIT &&
              sim->pause.timeout.resumer == SIM_PAUSE_WHO_NONE);
    tp_frames(sim, TP_COUNTDOWN);
    UT_ASSERT(serverSimIsGamePaused(sim));
    tp_frames(sim, 1);
    UT_ASSERT_MSG(!serverSimIsGamePaused(sim) && !serverSimIsPlayerTimeout(sim),
                  "the game did not run after the countdown");
    serverSimDestroy(sim);
    return 0;
}

int run_player_pause_other_resume(void) {
    ServerSim *sim = tp_make_game(2);
    UT_ASSERT(sim != NULL);

    /* The pauser may resume after one second; Bob may not. */
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    tp_frames(sim, TP_FPS);
    UT_ASSERT(serverSimPlayerPause(sim, 1, false) == SIM_PLAYER_PAUSE_TOO_SOON);
    UT_ASSERT(serverSimGetPlayerTimeoutCountdown(sim) == 0);
    UT_ASSERT(serverSimPlayerPause(sim, 0, false) == SIM_PLAYER_PAUSE_OK);
    UT_ASSERT(sim->pause.timeout.resumer == 0 &&
              sim->pause.timeout.endReason == SIM_PAUSE_REASON_PLAYER);
    tp_end_countdown(sim);
    tp_frames(sim, TP_COOLDOWN);

    /* Bob is refused up to the last frame before 30 seconds, and taken at
     * 30 seconds. */
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    tp_frames(sim, TP_OTHERS_RESUME - 1);
    UT_ASSERT(serverSimPlayerPause(sim, 1, false) == SIM_PLAYER_PAUSE_TOO_SOON);
    tp_frames(sim, 1);
    UT_ASSERT_MSG(serverSimPlayerPause(sim, 1, false) == SIM_PLAYER_PAUSE_OK,
                  "Bob's resume at 30 seconds was refused");
    UT_ASSERT(sim->pause.timeout.resumer == 1 &&
              sim->pause.timeout.endReason == SIM_PAUSE_REASON_PLAYER);
    tp_end_countdown(sim);
    UT_ASSERT(!serverSimIsGamePaused(sim));
    serverSimDestroy(sim);
    return 0;
}

int run_player_pause_countdown_no_tick(void) {
    ServerSim *sim = tp_make_game(1);
    UT_ASSERT(sim != NULL);
    tp_frames(sim, 10);
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    tp_frames(sim, TP_FPS);
    UT_ASSERT(serverSimPlayerPause(sim, 0, false) == SIM_PLAYER_PAUSE_OK);
    UT_ASSERT(serverSimGetPlayerTimeoutCountdown(sim) ==
              SIM_TIMEOUT_COUNTDOWN_SECONDS);

    uint32_t tick = serverSimGetTick(sim);
    for (uint32_t f = 0; f < TP_COUNTDOWN; f++) {
        tp_frames(sim, 1);
        UT_ASSERT_MSG(serverSimIsGamePaused(sim),
                      "the game resumed in countdown frame %u", (unsigned)f + 1);
        UT_ASSERT_MSG(serverSimGetTick(sim) == tick,
                      "the tick moved in countdown frame %u", (unsigned)f + 1);
        if (f + 1 == TP_FPS) {
            UT_ASSERT(serverSimGetPlayerTimeoutCountdown(sim) ==
                      SIM_TIMEOUT_COUNTDOWN_SECONDS - 1);
        }
    }
    tp_frames(sim, 1);
    UT_ASSERT_MSG(!serverSimIsGamePaused(sim) && serverSimGetTick(sim) > tick,
                  "the frame after the countdown must run a tick (%u, %u)",
                  (unsigned)tick, (unsigned)serverSimGetTick(sim));
    serverSimDestroy(sim);
    return 0;
}

int run_player_pause_cooldown(void) {
    ServerSim *sim = tp_make_game(2);
    UT_ASSERT(sim != NULL);
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    UT_ASSERT(serverSimPlayerPause(sim, 0, false) == SIM_PLAYER_PAUSE_OK);
    tp_end_countdown(sim);
    UT_ASSERT(serverSimGetPlayerPauseCooldown(sim) == SIM_TIMEOUT_COOLDOWN_SECONDS);

    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_COOLDOWN);
    UT_ASSERT(serverSimPlayerPause(sim, 1, true) == SIM_PLAYER_PAUSE_COOLDOWN);
    tp_frames(sim, TP_COOLDOWN - 1);
    UT_ASSERT(serverSimGetPlayerPauseCooldown(sim) == 1);
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_COOLDOWN);
    UT_ASSERT(serverSimPlayerPause(sim, 1, true) == SIM_PLAYER_PAUSE_COOLDOWN);
    UT_ASSERT(!serverSimIsGamePaused(sim));
    tp_frames(sim, 1);
    UT_ASSERT(serverSimGetPlayerPauseCooldown(sim) == 0);
    UT_ASSERT_MSG(serverSimPlayerPause(sim, 1, true) == SIM_PLAYER_PAUSE_OK,
                  "a pause after the cooldown was refused");
    /* A refused pause in the cooldown counted nothing. */
    UT_ASSERT(serverSimGetPlayerPausesLeft(sim, 0) == 1);
    UT_ASSERT(serverSimGetPlayerPausesLeft(sim, 1) == 1);
    serverSimDestroy(sim);
    return 0;
}

int run_player_pause_pauser_leaves(void) {
    ServerSim *sim = tp_make_game(1);
    UT_ASSERT(sim != NULL);
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    tp_frames(sim, TP_FPS);
    serverSimRemovePlayer(sim, 0);
    UT_ASSERT_MSG(serverSimGetPlayerTimeoutCountdown(sim) ==
                      SIM_TIMEOUT_COUNTDOWN_SECONDS,
                  "the pauser leaving did not start the countdown");
    UT_ASSERT(sim->pause.timeout.endReason == SIM_PAUSE_REASON_PAUSER_LEFT &&
              sim->pause.timeout.resumer == SIM_PAUSE_WHO_NONE);
    tp_frames(sim, TP_COUNTDOWN);
    UT_ASSERT(serverSimIsGamePaused(sim));
    tp_frames(sim, 1);
    UT_ASSERT(!serverSimIsGamePaused(sim) && !serverSimIsPlayerTimeout(sim));
    serverSimDestroy(sim);
    return 0;
}

int run_player_pause_leave_clears_count(void) {
    ServerSim *sim = tp_make_game(2);
    UT_ASSERT(sim != NULL);
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    UT_ASSERT(serverSimPlayerPause(sim, 0, false) == SIM_PLAYER_PAUSE_OK);
    tp_end_countdown(sim);
    UT_ASSERT(serverSimGetPlayerPausesLeft(sim, 0) == 1);

    /* Alice leaves: her slot's count goes with her. Carol takes the same
     * slot and has the full count. */
    serverSimRemovePlayer(sim, 0);
    UT_ASSERT_MSG(sim->pause.timeout.used[0] == 0,
                  "slot 0 still counts %u pauses after its player left",
                  (unsigned)sim->pause.timeout.used[0]);
    serverSimAddPlayer(sim, 0, "Carol", false);
    UT_ASSERT_MSG(serverSimGetPlayerPausesLeft(sim, 0) == 2,
                  "the next player in the slot has %u pauses, want 2",
                  (unsigned)serverSimGetPlayerPausesLeft(sim, 0));
    UT_ASSERT(serverSimGetPlayerPausesLeft(sim, 1) == 2);

    /* A new game clears every count and the cooldown. */
    UT_ASSERT(serverSimGetPlayerPauseCooldown(sim) > 0);
    sim->pause.timeout.used[1] = 1;
    serverSimStartGame(sim);
    UT_ASSERT(serverSimGetState(sim) == serverStateRunning);
    for (BYTE s = 0; s < MAX_TANKS; s++) {
        UT_ASSERT_MSG(sim->pause.timeout.used[s] == 0,
                      "a new game left slot %u counting %u pauses",
                      (unsigned)s, (unsigned)sim->pause.timeout.used[s]);
    }
    UT_ASSERT_MSG(serverSimGetPlayerPausesLeft(sim, 1) == 2,
                  "a new game left %u pauses, want 2",
                  (unsigned)serverSimGetPlayerPausesLeft(sim, 1));
    UT_ASSERT(serverSimGetPlayerPauseCooldown(sim) == 0);
    serverSimDestroy(sim);

    /* Two players behind one address, as two players in one house are:
     * Alice's pause is counted against her alone. */
    sim = tp_make_game(2);
    UT_ASSERT(sim != NULL);
    tp_set_addr(sim, 0, "10.0.0.1:27500");
    tp_set_addr(sim, 1, "10.0.0.1:40000");
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    UT_ASSERT(serverSimGetPlayerPausesLeft(sim, 0) == 1);
    UT_ASSERT_MSG(serverSimGetPlayerPausesLeft(sim, 1) == 2,
                  "Bob, on Alice's address, has %u pauses, want 2",
                  (unsigned)serverSimGetPlayerPausesLeft(sim, 1));
    serverSimDestroy(sim);
    return 0;
}

int run_player_pause_bot_refused(void) {
    ServerSim *sim = tp_make_game(2);
    UT_ASSERT(sim != NULL);
    serverSimAddPlayer(sim, 2, "Bot1", false);
    sim->botMgr.bots[2].active = true;
    UT_ASSERT(serverSimIsBot(sim, 2));

    UT_ASSERT(serverSimPlayerPause(sim, 2, true) == SIM_PLAYER_PAUSE_NOT_PLAYER);
    UT_ASSERT(serverSimGetPlayerPausesLeft(sim, 2) == 0);
    /* An empty seat and a slot past the end. */
    UT_ASSERT(serverSimPlayerPause(sim, 5, true) == SIM_PLAYER_PAUSE_NOT_PLAYER);
    UT_ASSERT(serverSimPlayerPause(sim, MAX_TANKS, true) ==
              SIM_PLAYER_PAUSE_NOT_PLAYER);
    UT_ASSERT(serverSimGetPauseFlags(sim) == 0);

    /* Nor may a bot resume a player's pause. */
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    tp_frames(sim, TP_OTHERS_RESUME);
    UT_ASSERT(serverSimPlayerPause(sim, 2, false) == SIM_PLAYER_PAUSE_NOT_PLAYER);
    UT_ASSERT(serverSimGetPlayerTimeoutCountdown(sim) == 0);

    sim->botMgr.bots[2].active = false;
    serverSimDestroy(sim);
    return 0;
}

int run_player_pause_not_in_game(void) {
    /* The lobby. */
    ServerSim *sim = pp_make_lobby_sim();
    UT_ASSERT(sim != NULL);
    serverSimAddPlayer(sim, 0, "Alice", false);
    serverSimSetPausesPerPlayer(sim, 2);
    UT_ASSERT(serverSimGetState(sim) == serverStateLobby);
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_NOT_IN_GAME);
    serverSimDestroy(sim);

    sim = tp_make_game(2);
    UT_ASSERT(sim != NULL);
    /* The start countdown, the start delay and game over. */
    sim->state = serverStateCountdown;
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_NOT_IN_GAME);
    sim->state = serverStateGameOver;
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_NOT_IN_GAME);
    sim->state = serverStateRunning;
    sim->startDelay = 100;
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_NOT_IN_GAME);
    sim->startDelay = 0;
    UT_ASSERT(serverSimGetPauseFlags(sim) == 0);

    /* A console pause: no pause, and no resume of it by a player. */
    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, true,
                                      SIM_PAUSE_WHO_CONSOLE));
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_ALREADY);
    UT_ASSERT(serverSimPlayerPause(sim, 0, false) == SIM_PLAYER_PAUSE_ALREADY);
    UT_ASSERT(serverSimIsManualPause(sim, SIM_PAUSE_GAME));
    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, false,
                                      SIM_PAUSE_WHO_CONSOLE));

    /* Another player's pause, and its countdown. */
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    UT_ASSERT(serverSimPlayerPause(sim, 1, true) == SIM_PLAYER_PAUSE_ALREADY);
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_ALREADY);
    UT_ASSERT(serverSimPlayerPause(sim, 0, false) == SIM_PLAYER_PAUSE_OK);
    UT_ASSERT(serverSimPlayerPause(sim, 1, true) == SIM_PLAYER_PAUSE_ALREADY);
    UT_ASSERT(serverSimPlayerPause(sim, 0, false) == SIM_PLAYER_PAUSE_ALREADY);
    UT_ASSERT_MSG(serverSimGetPlayerPausesLeft(sim, 1) == 2,
                  "a refused pause was counted");
    serverSimDestroy(sim);
    return 0;
}

int run_player_pause_manual_holds(void) {
    char status[256];
    ServerSim *sim = tp_make_game(2);
    UT_ASSERT(sim != NULL);
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    tp_frames(sim, TP_FPS);
    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, true,
                                      SIM_PAUSE_WHO_CONSOLE));
    serverSimFormatPauseStatus(sim, status, sizeof(status));
    UT_ASSERT_MSG(strstr(status, "game: paused (manual + player Alice, 1 s, ") != NULL,
                  "status: '%s'", status);

    /* The pauser ends the player's pause; the console's pause holds. */
    UT_ASSERT(serverSimPlayerPause(sim, 0, false) == SIM_PLAYER_PAUSE_OK);
    tp_end_countdown(sim);
    UT_ASSERT(!serverSimIsPlayerTimeout(sim));
    UT_ASSERT_MSG(serverSimIsGamePaused(sim),
                  "the game ran with the console's pause on");
    UT_ASSERT(serverSimPlayerPause(sim, 0, false) == SIM_PLAYER_PAUSE_ALREADY);
    UT_ASSERT(serverSimPlayerPause(sim, 1, false) == SIM_PLAYER_PAUSE_ALREADY);
    UT_ASSERT(serverSimPlayerPause(sim, 1, true) == SIM_PLAYER_PAUSE_ALREADY);
    tp_frames(sim, 10);
    UT_ASSERT(serverSimIsGamePaused(sim));

    /* The console's resume, as resumegame makes it. */
    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, false,
                                      SIM_PAUSE_WHO_CONSOLE));
    UT_ASSERT(!serverSimConsoleEndPlayerPause(sim));
    UT_ASSERT(!serverSimIsGamePaused(sim));
    uint32_t tick = serverSimGetTick(sim);
    tp_frames(sim, 1);
    UT_ASSERT(serverSimGetTick(sim) > tick);
    serverSimDestroy(sim);
    return 0;
}

int run_player_pause_console_resume(void) {
    char status[256];
    ServerSim *sim = tp_make_game(1);
    UT_ASSERT(sim != NULL);
    UT_ASSERT(!serverSimConsoleEndPlayerPause(sim));
    UT_ASSERT(serverSimPlayerPause(sim, 1, true) == SIM_PLAYER_PAUSE_OK);
    tp_frames(sim, 2 * TP_FPS);
    serverSimFormatPauseStatus(sim, status, sizeof(status));
    UT_ASSERT_MSG(strstr(status, "game: paused (player Bob, 2 s, 118 s left)") != NULL,
                  "status: '%s'", status);

    /* resumegame: the manual pause had nothing to end, the player's pause
     * starts its countdown. */
    UT_ASSERT(!serverSimSetManualPause(sim, SIM_PAUSE_GAME, false,
                                       SIM_PAUSE_WHO_CONSOLE));
    UT_ASSERT(serverSimConsoleEndPlayerPause(sim));
    UT_ASSERT(sim->pause.timeout.resumer == SIM_PAUSE_WHO_CONSOLE &&
              sim->pause.timeout.endReason == SIM_PAUSE_REASON_PLAYER);
    UT_ASSERT(serverSimGetPlayerTimeoutCountdown(sim) ==
              SIM_TIMEOUT_COUNTDOWN_SECONDS);
    serverSimFormatPauseStatus(sim, status, sizeof(status));
    UT_ASSERT_MSG(strstr(status, "game: paused (player Bob, 2 s, countdown 3 s)") != NULL,
                  "status: '%s'", status);
    UT_ASSERT_MSG(!serverSimConsoleEndPlayerPause(sim),
                  "a second resume restarted the countdown");
    tp_end_countdown(sim);
    UT_ASSERT(!serverSimIsGamePaused(sim) && !serverSimIsPlayerTimeout(sim));
    serverSimDestroy(sim);
    return 0;
}

int run_player_pause_command_codec(void) {
    for (int v = 0; v < 2; v++) {
        ClientCommand in;
        ClientCommand out;
        uint8_t buf[64];
        size_t len = 0;
        memset(&in, 0, sizeof(in));
        in.type = CMD_PLAYER_PAUSE;
        in.cmdSeq = 77 + (uint32_t)v;
        in.u.playerPause.paused = (v == 1);
        UT_ASSERT_MSG(commandCodecEncode(&in, buf, sizeof(buf), &len),
                      "CMD_PLAYER_PAUSE must encode");
        UT_ASSERT(buf[2] == PACKET_PLAYER_PAUSE);
        memset(&out, 0, sizeof(out));
        UT_ASSERT(commandCodecDecode(buf, len, &out));
        UT_ASSERT(out.type == CMD_PLAYER_PAUSE && out.cmdSeq == in.cmdSeq &&
                  out.u.playerPause.paused == (v == 1));
        UT_ASSERT_MSG(!commandCodecDecode(buf, len - 1, &out),
                      "a short packet must not decode");
    }
    return 0;
}

static CmdResult tp_apply(ServerSim *sim, int sender, int type, bool paused) {
    ClientCommand cmd;
    CmdResult r;
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = (ClientCommandType)type;
    cmd.cmdSeq = 1;
    if (type == CMD_PLAYER_PAUSE) {
        cmd.u.playerPause.paused = paused;
    } else {
        cmd.u.pauseSet.target = SIM_PAUSE_GAME;
        cmd.u.pauseSet.paused = paused;
    }
    threadsWaitForMutex();
    r = serverSimApplyCommand(sim, sender, &cmd);
    threadsReleaseMutex();
    return r;
}

int run_player_pause_command_dispatch(void) {
    /* The setting on: Bob's command pauses the game and resumes it. */
    ServerSim *sim = tp_make_game(2);
    UT_ASSERT(sim != NULL);
    UT_ASSERT(tp_apply(sim, 1, CMD_PLAYER_PAUSE, true) == CMD_OK);
    UT_ASSERT(serverSimIsGamePaused(sim) && serverSimGetPlayerTimeoutSlot(sim) == 1);
    UT_ASSERT(tp_apply(sim, 0, CMD_PLAYER_PAUSE, true) == CMD_REJECT_BAD_STATE);
    UT_ASSERT(tp_apply(sim, 0, CMD_PLAYER_PAUSE, false) == CMD_REJECT_COOLDOWN);
    /* CMD_PAUSE_SET stays refused, the setting on or not. */
    UT_ASSERT(tp_apply(sim, 1, CMD_PAUSE_SET, false) == CMD_REJECT_NOT_HOST);
    UT_ASSERT(!serverSimIsManualPause(sim, SIM_PAUSE_GAME));
    UT_ASSERT(tp_apply(sim, 1, CMD_PLAYER_PAUSE, false) == CMD_OK);
    tp_end_countdown(sim);
    UT_ASSERT(!serverSimIsGamePaused(sim));
    UT_ASSERT(tp_apply(sim, 0, CMD_PLAYER_PAUSE, true) == CMD_REJECT_COOLDOWN);
    /* A sender that holds no slot, as a spectator would be, is refused
     * before the arm. */
    UT_ASSERT(tp_apply(sim, MAX_TANKS, CMD_PLAYER_PAUSE, true) == CMD_REJECT_INVALID);
    UT_ASSERT(tp_apply(sim, -1, CMD_PLAYER_PAUSE, true) == CMD_REJECT_INVALID);
    serverSimDestroy(sim);

    /* The setting at none: refused, and nothing is paused. */
    sim = tp_make_game(0);
    UT_ASSERT(sim != NULL);
    UT_ASSERT(tp_apply(sim, 0, CMD_PLAYER_PAUSE, true) == CMD_REJECT_LOCKED);
    UT_ASSERT(serverSimGetPauseFlags(sim) == 0);
    serverSimDestroy(sim);
    return 0;
}

/* ── 5. What the players are told (CTRL_PAUSE_STATE) ──────────────── */

/* What a bus subscriber has been sent: how many CTRL_PAUSE_STATE, the last
 * one, and where in the stream the first of them and the first
 * CTRL_PLAYER_JOIN came. */
typedef struct {
    int          count;
    ControlEvent last;
    int          seen;        /* events of every type so far */
    int          firstPause;  /* index of the first CTRL_PAUSE_STATE, or -1 */
    int          firstJoin;   /* index of the first CTRL_PLAYER_JOIN, or -1 */
} PeSeen;

static void pe_reset(PeSeen *s) {
    memset(s, 0, sizeof(*s));
    s->firstPause = -1;
    s->firstJoin  = -1;
}

static void pe_count(void *ctx, const ControlEvent *evt) {
    PeSeen *s = (PeSeen *)ctx;
    if (evt->type == CTRL_PAUSE_STATE) {
        if (s->firstPause < 0) {
            s->firstPause = s->seen;
        }
        s->count++;
        s->last = *evt;
    } else if (evt->type == CTRL_PLAYER_JOIN && s->firstJoin < 0) {
        s->firstJoin = s->seen;
    }
    s->seen++;
}

/* The last event's pause fields, for a failure message. */
#define PE_LAST(s) (unsigned)(s).last.u.pauseState.flags,          \
                   (unsigned)(s).last.u.pauseState.reason,         \
                   (unsigned)(s).last.u.pauseState.who,            \
                   (unsigned)(s).last.u.pauseState.timeLeftSec,    \
                   (unsigned)(s).last.u.pauseState.countdownSec,   \
                   (unsigned)(s).last.u.pauseState.cooldownSec
#define PE_LAST_FMT "flags %u reason %u who %u timeLeft %u countdown %u cooldown %u"

/* Setting 2, Alice pauses: the event names her pause, its full time, the
 * setting, and each seat's count: Alice's one left, Bob's two, a bot's
 * none. */
int run_pause_event_fields(void) {
    ServerSim *sim = tp_make_game(2);
    PeSeen seen;
    SubscriberHandle h;
    UT_ASSERT(sim != NULL);
    pe_reset(&seen);
    h = serverSimRegisterSubscriber(sim, pe_count, &seen);
    UT_ASSERT(h != SUBSCRIBER_HANDLE_INVALID);
    /* No frame runs with the bot in, so its brain is never asked. */
    serverSimAddPlayer(sim, 2, "Bot1", false);
    sim->botMgr.bots[2].active = true;
    UT_ASSERT(serverSimIsBot(sim, 2));

    int before = seen.count;
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    UT_ASSERT_MSG(seen.count == before + 1, "the pause published %d events",
                  seen.count - before);
    UT_ASSERT_MSG(seen.last.u.pauseState.flags == SIM_PAUSE_FLAG_GAME &&
                      seen.last.u.pauseState.reason == SIM_PAUSE_REASON_PLAYER &&
                      seen.last.u.pauseState.who == 0 &&
                      seen.last.u.pauseState.timeLeftSec == SIM_TIMEOUT_MAX_SECONDS &&
                      seen.last.u.pauseState.countdownSec == 0 &&
                      seen.last.u.pauseState.cooldownSec == 0,
                  "the pause event: " PE_LAST_FMT, PE_LAST(seen));
    UT_ASSERT(seen.last.u.pauseState.pausesPerPlayer == 2);
    UT_ASSERT_MSG(seen.last.u.pauseState.pausesLeft[0] == 1 &&
                      seen.last.u.pauseState.pausesLeft[1] == 2 &&
                      seen.last.u.pauseState.pausesLeft[2] == 0 &&
                      seen.last.u.pauseState.pausesLeft[3] == 0,
                  "counts: Alice %u Bob %u bot %u empty %u (want 1 2 0 0)",
                  (unsigned)seen.last.u.pauseState.pausesLeft[0],
                  (unsigned)seen.last.u.pauseState.pausesLeft[1],
                  (unsigned)seen.last.u.pauseState.pausesLeft[2],
                  (unsigned)seen.last.u.pauseState.pausesLeft[3]);

    serverSimUnregisterSubscriber(sim, h);
    sim->botMgr.bots[2].active = false;
    serverSimDestroy(sim);
    return 0;
}

/* Every frame from a player's pause to the end of the cooldown after it,
 * counting the events: the resume request gives one with the countdown
 * (on the next frame), the end of the countdown one with flags 0 and the
 * cooldown, the end of the cooldown one with the cooldown at 0, and nothing
 * in between. */
int run_pause_event_countdown_published(void) {
    ServerSim *sim = tp_make_game(2);
    PeSeen seen;
    SubscriberHandle h;
    UT_ASSERT(sim != NULL);
    tp_frames(sim, 1);
    pe_reset(&seen);
    h = serverSimRegisterSubscriber(sim, pe_count, &seen);
    UT_ASSERT(h != SUBSCRIBER_HANDLE_INVALID);
    tp_frames(sim, 1);
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    tp_frames(sim, TP_FPS);
    int atPause = seen.count;
    UT_ASSERT(seen.last.u.pauseState.timeLeftSec == SIM_TIMEOUT_MAX_SECONDS);

    UT_ASSERT(serverSimPlayerPause(sim, 0, false) == SIM_PLAYER_PAUSE_OK);
    tp_frames(sim, 1);
    UT_ASSERT_MSG(seen.count == atPause + 1 &&
                      seen.last.u.pauseState.flags == SIM_PAUSE_FLAG_GAME &&
                      seen.last.u.pauseState.countdownSec ==
                          SIM_TIMEOUT_COUNTDOWN_SECONDS &&
                      seen.last.u.pauseState.timeLeftSec == 0,
                  "after the resume request: %d new event(s), last " PE_LAST_FMT,
                  seen.count - atPause, PE_LAST(seen));

    /* The countdown: nothing more until the game runs again. */
    uint32_t f = 0;
    while (serverSimIsGamePaused(sim) && f < TP_COUNTDOWN + 10) {
        tp_frames(sim, 1);
        f++;
        if (serverSimIsGamePaused(sim)) {
            UT_ASSERT_MSG(seen.count == atPause + 1,
                          "countdown frame %u published an event", (unsigned)f);
        }
    }
    UT_ASSERT_MSG(!serverSimIsGamePaused(sim), "the countdown did not end");
    UT_ASSERT_MSG(seen.count == atPause + 2 &&
                      seen.last.u.pauseState.flags == 0 &&
                      seen.last.u.pauseState.countdownSec == 0 &&
                      seen.last.u.pauseState.cooldownSec ==
                          SIM_TIMEOUT_COOLDOWN_SECONDS,
                  "at the countdown's end: %d new event(s), last " PE_LAST_FMT,
                  seen.count - atPause, PE_LAST(seen));

    /* The cooldown: nothing more until it ends. */
    f = 0;
    while (serverSimGetPlayerPauseCooldown(sim) > 0 && f < TP_COOLDOWN + 10) {
        tp_frames(sim, 1);
        f++;
        if (serverSimGetPlayerPauseCooldown(sim) > 0) {
            UT_ASSERT_MSG(seen.count == atPause + 2,
                          "cooldown frame %u published an event", (unsigned)f);
        }
    }
    UT_ASSERT_MSG(seen.count == atPause + 3 &&
                      seen.last.u.pauseState.flags == 0 &&
                      seen.last.u.pauseState.cooldownSec == 0,
                  "at the cooldown's end: %d new event(s), last " PE_LAST_FMT,
                  seen.count - atPause, PE_LAST(seen));
    tp_frames(sim, TP_FPS);
    UT_ASSERT_MSG(seen.count == atPause + 3,
                  "a second of play after the cooldown published %d event(s)",
                  seen.count - atPause - 3);
    UT_ASSERT(seen.last.u.pauseState.pausesLeft[0] == 1 &&
              seen.last.u.pauseState.pausesLeft[1] == 2);

    serverSimUnregisterSubscriber(sim, h);
    serverSimDestroy(sim);
    return 0;
}

/* The setting at 0: a console pause and resume publish what they always
 * did, every new field 0, and frames with nothing changing publish none. */
int run_pause_event_setting_zero_unchanged(void) {
    static const uint8_t noPauses[MAX_TANKS];
    ServerSim *sim = tp_make_game(0);
    PeSeen seen;
    SubscriberHandle h;
    UT_ASSERT(sim != NULL);
    tp_frames(sim, 1);
    pe_reset(&seen);
    h = serverSimRegisterSubscriber(sim, pe_count, &seen);
    UT_ASSERT(h != SUBSCRIBER_HANDLE_INVALID);
    UT_ASSERT_MSG(seen.count == 0, "the sync sent %d event(s)", seen.count);
    tp_frames(sim, 500);
    UT_ASSERT_MSG(seen.count == 0, "500 frames published %d event(s)",
                  seen.count);

    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, true,
                                      SIM_PAUSE_WHO_CONSOLE));
    UT_ASSERT_MSG(seen.count == 1 &&
                      seen.last.u.pauseState.flags == SIM_PAUSE_FLAG_GAME &&
                      seen.last.u.pauseState.reason == SIM_PAUSE_REASON_MANUAL &&
                      seen.last.u.pauseState.who == SIM_PAUSE_WHO_CONSOLE &&
                      seen.last.u.pauseState.timeLeftSec == 0 &&
                      seen.last.u.pauseState.countdownSec == 0 &&
                      seen.last.u.pauseState.cooldownSec == 0,
                  "the console pause: %d event(s), last " PE_LAST_FMT,
                  seen.count, PE_LAST(seen));
    UT_ASSERT(seen.last.u.pauseState.pausesPerPlayer == 0 &&
              memcmp(seen.last.u.pauseState.pausesLeft, noPauses,
                     sizeof(noPauses)) == 0);
    tp_frames(sim, 500);
    UT_ASSERT_MSG(seen.count == 1, "500 paused frames published %d more",
                  seen.count - 1);

    UT_ASSERT(serverSimSetManualPause(sim, SIM_PAUSE_GAME, false,
                                      SIM_PAUSE_WHO_CONSOLE));
    UT_ASSERT_MSG(seen.count == 2 && seen.last.u.pauseState.flags == 0 &&
                      seen.last.u.pauseState.reason == SIM_PAUSE_REASON_NONE &&
                      seen.last.u.pauseState.who == SIM_PAUSE_WHO_NONE,
                  "the console resume: %d event(s), last " PE_LAST_FMT,
                  seen.count, PE_LAST(seen));
    tp_frames(sim, 500);
    UT_ASSERT_MSG(seen.count == 2, "500 frames after the resume published %d",
                  seen.count - 2);

    serverSimUnregisterSubscriber(sim, h);
    serverSimDestroy(sim);
    return 0;
}

/* Nothing paused: a joiner's sync carries the event, ahead of the
 * player-join roster, when players may pause, and none when they may
 * not. */
int run_pause_event_join_sync(void) {
    ServerSim *sim = tp_make_game(2);
    PeSeen seen;
    SubscriberHandle h;
    UT_ASSERT(sim != NULL);
    UT_ASSERT(serverSimGetPauseFlags(sim) == 0);
    pe_reset(&seen);
    h = serverSimRegisterSubscriber(sim, pe_count, &seen);
    UT_ASSERT(h != SUBSCRIBER_HANDLE_INVALID);
    UT_ASSERT_MSG(seen.count == 1 && seen.last.u.pauseState.flags == 0 &&
                      seen.last.u.pauseState.pausesPerPlayer == 2,
                  "setting 2: %d event(s), setting %u", seen.count,
                  (unsigned)seen.last.u.pauseState.pausesPerPlayer);
    UT_ASSERT(seen.last.u.pauseState.pausesLeft[0] == 2 &&
              seen.last.u.pauseState.pausesLeft[1] == 2);
    UT_ASSERT_MSG(seen.firstJoin >= 0 && seen.firstPause < seen.firstJoin,
                  "CTRL_PAUSE_STATE came at %d, the first CTRL_PLAYER_JOIN "
                  "at %d", seen.firstPause, seen.firstJoin);
    serverSimUnregisterSubscriber(sim, h);
    serverSimDestroy(sim);

    sim = tp_make_game(0);
    UT_ASSERT(sim != NULL);
    pe_reset(&seen);
    h = serverSimRegisterSubscriber(sim, pe_count, &seen);
    UT_ASSERT(h != SUBSCRIBER_HANDLE_INVALID);
    UT_ASSERT_MSG(seen.count == 0, "setting 0: the sync sent %d event(s)",
                  seen.count);
    UT_ASSERT(seen.firstJoin >= 0);
    serverSimUnregisterSubscriber(sim, h);
    serverSimDestroy(sim);
    return 0;
}

/* Alice uses a pause; a new game gives it back, and the players are told. */
int run_pause_event_new_game_counts(void) {
    ServerSim *sim = tp_make_game(2);
    PeSeen seen;
    SubscriberHandle h;
    UT_ASSERT(sim != NULL);
    tp_frames(sim, 1);
    pe_reset(&seen);
    h = serverSimRegisterSubscriber(sim, pe_count, &seen);
    UT_ASSERT(h != SUBSCRIBER_HANDLE_INVALID);
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    UT_ASSERT(serverSimPlayerPause(sim, 0, false) == SIM_PLAYER_PAUSE_OK);
    tp_end_countdown(sim);
    UT_ASSERT(!serverSimIsGamePaused(sim));
    UT_ASSERT(seen.last.u.pauseState.pausesLeft[0] == 1);

    int before = seen.count;
    serverSimStartGame(sim);
    UT_ASSERT(serverSimGetState(sim) == serverStateRunning);
    tp_frames(sim, 1);
    UT_ASSERT_MSG(seen.count > before, "the new game published no event");
    UT_ASSERT_MSG(seen.last.u.pauseState.pausesLeft[0] == 2 &&
                      seen.last.u.pauseState.pausesLeft[1] == 2 &&
                      seen.last.u.pauseState.cooldownSec == 0,
                  "after the new game: Alice %u Bob %u cooldown %u (want 2 2 0)",
                  (unsigned)seen.last.u.pauseState.pausesLeft[0],
                  (unsigned)seen.last.u.pauseState.pausesLeft[1],
                  (unsigned)seen.last.u.pauseState.cooldownSec);

    serverSimUnregisterSubscriber(sim, h);
    serverSimDestroy(sim);
    return 0;
}

/* ── 6. What the client keeps of it ────────────────────────────────── */

/* Applying the event sets every accessor; the times count down from its
 * arrival, round up and stop at 0; a flags-0 event clears the pause and
 * keeps the setting, the counts and the cooldown. */
int run_client_pause_state_applied(void) {
    ClientSim   *cs = clientSimAlloc();
    ControlEvent evt;
    uint64_t     t;
    UT_ASSERT(cs != NULL);
    clientSimCreate(cs);
    cs->isSpectator = false;
    cs->myPlayerNum = 1;
    UT_ASSERT(clientSimGetServerPausesPerPlayer(cs) == 0);
    UT_ASSERT(clientSimGetMyPausesLeft(cs) == 0);

    /* Bob, in slot 1, has paused: 120 s left. */
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_PAUSE_STATE;
    evt.u.pauseState.flags           = SIM_PAUSE_FLAG_GAME;
    evt.u.pauseState.reason          = SIM_PAUSE_REASON_PLAYER;
    evt.u.pauseState.who             = 1;
    evt.u.pauseState.timeLeftSec     = SIM_TIMEOUT_MAX_SECONDS;
    evt.u.pauseState.pausesPerPlayer = 2;
    evt.u.pauseState.pausesLeft[0]   = 2;
    evt.u.pauseState.pausesLeft[1]   = 1;
    clientSimApplyControl(cs, &evt);
    t = cs->serverPauseArrivedMs;
    UT_ASSERT(clientSimGetServerPauseFlags(cs) == SIM_PAUSE_FLAG_GAME);
    UT_ASSERT(clientSimGetServerPauseReason(cs) == SIM_PAUSE_REASON_PLAYER);
    UT_ASSERT(clientSimGetServerPauseWho(cs) == 1);
    UT_ASSERT(clientSimGetServerPausesPerPlayer(cs) == 2);
    UT_ASSERT(clientSimGetMyPausesLeft(cs) == 1);
    UT_ASSERT(clientSimGetPausesLeftOf(cs, 0) == 2);
    UT_ASSERT(clientSimGetPausesLeftOf(cs, 2) == 0);
    UT_ASSERT(clientSimGetPausesLeftOf(cs, MAX_TANKS) == 0);
    UT_ASSERT(clientSimGetServerPauseSecondsLeft(cs, t) == 120);
    UT_ASSERT_MSG(clientSimGetServerPauseSecondsLeft(cs, t + 999) == 120,
                  "999 ms in must still read 120 (rounded up)");
    UT_ASSERT(clientSimGetServerPauseSecondsLeft(cs, t + 1000) == 119);
    UT_ASSERT(clientSimGetServerPauseSecondsLeft(cs, t + 119001) == 1);
    UT_ASSERT(clientSimGetServerPauseSecondsLeft(cs, t + 120000) == 0);
    UT_ASSERT(clientSimGetServerPauseSecondsLeft(cs, t + 500000) == 0);
    UT_ASSERT(clientSimGetServerPauseOthersResumeIn(cs, t) ==
              SIM_TIMEOUT_OTHERS_RESUME_SECONDS);
    UT_ASSERT(clientSimGetServerPauseOthersResumeIn(cs, t + 29001) == 1);
    UT_ASSERT(clientSimGetServerPauseOthersResumeIn(cs, t + 30000) == 0);
    UT_ASSERT(clientSimGetServerPauseOthersResumeIn(cs, t + 90000) == 0);
    UT_ASSERT(clientSimGetServerPauseCountdown(cs, t) == 0);
    UT_ASSERT(clientSimGetServerPauseCooldown(cs, t) == 0);

    /* The same pause sent 100 s in: 20 s left, the others' wait over. */
    evt.u.pauseState.timeLeftSec = 20;
    clientSimApplyControl(cs, &evt);
    t = cs->serverPauseArrivedMs;
    UT_ASSERT(clientSimGetServerPauseSecondsLeft(cs, t) == 20);
    UT_ASSERT(clientSimGetServerPauseOthersResumeIn(cs, t) == 0);

    /* The countdown. */
    evt.u.pauseState.timeLeftSec  = 0;
    evt.u.pauseState.countdownSec = SIM_TIMEOUT_COUNTDOWN_SECONDS;
    clientSimApplyControl(cs, &evt);
    t = cs->serverPauseArrivedMs;
    UT_ASSERT(clientSimGetServerPauseCountdown(cs, t) == 3);
    UT_ASSERT(clientSimGetServerPauseCountdown(cs, t + 2500) == 1);
    UT_ASSERT(clientSimGetServerPauseCountdown(cs, t + 3000) == 0);
    UT_ASSERT(clientSimGetServerPauseCountdown(cs, t + 9000) == 0);
    UT_ASSERT(clientSimGetServerPauseSecondsLeft(cs, t) == 0);
    UT_ASSERT(clientSimGetServerPauseOthersResumeIn(cs, t) == 0);

    /* Play starts again: flags 0, the cooldown, the setting and the counts
     * kept. */
    evt.u.pauseState.flags        = 0;
    evt.u.pauseState.reason       = SIM_PAUSE_REASON_NONE;
    evt.u.pauseState.who          = SIM_PAUSE_WHO_NONE;
    evt.u.pauseState.countdownSec = 0;
    evt.u.pauseState.cooldownSec  = SIM_TIMEOUT_COOLDOWN_SECONDS;
    clientSimApplyControl(cs, &evt);
    t = cs->serverPauseArrivedMs;
    UT_ASSERT(clientSimGetServerPauseFlags(cs) == 0);
    UT_ASSERT(clientSimGetServerPauseReason(cs) == SIM_PAUSE_REASON_NONE);
    UT_ASSERT(clientSimGetServerPausesPerPlayer(cs) == 2);
    UT_ASSERT(clientSimGetMyPausesLeft(cs) == 1);
    UT_ASSERT(clientSimGetServerPauseCountdown(cs, t) == 0);
    UT_ASSERT(clientSimGetServerPauseCooldown(cs, t) == 60);
    UT_ASSERT(clientSimGetServerPauseCooldown(cs, t + 59500) == 1);
    UT_ASSERT(clientSimGetServerPauseCooldown(cs, t + 60000) == 0);

    /* A spectator holds no slot. */
    cs->isSpectator = true;
    UT_ASSERT(clientSimGetMyPausesLeft(cs) == 0);

    UT_ASSERT(clientSimGetServerPauseWho(NULL) == SIM_PAUSE_WHO_NONE);
    UT_ASSERT(clientSimGetServerPausesPerPlayer(NULL) == 0);
    UT_ASSERT(clientSimGetMyPausesLeft(NULL) == 0);
    UT_ASSERT(clientSimGetPausesLeftOf(NULL, 0) == 0);
    UT_ASSERT(clientSimGetServerPauseSecondsLeft(NULL, t) == 0);
    UT_ASSERT(clientSimGetServerPauseCountdown(NULL, t) == 0);
    UT_ASSERT(clientSimGetServerPauseCooldown(NULL, t) == 0);
    UT_ASSERT(clientSimGetServerPauseOthersResumeIn(NULL, t) == 0);
    clientSimDestroy(cs);
    return 0;
}

/* ── 7. Votes in a paused game ─────────────────────────────────────── */

/* What a vote's end in a paused game publishes, in the order it comes. */
typedef struct {
    int          gameOver;       /* CTRL_GAME_OVER events */
    int          pauseBeforeEnd; /* CTRL_PAUSE_STATE events before the first
                                    CTRL_GAME_OVER */
    ControlEvent lastPause;      /* the last CTRL_PAUSE_STATE before it */
} VpSeen;

static void vp_count(void *ctx, const ControlEvent *evt) {
    VpSeen *s = (VpSeen *)ctx;
    if (evt->type == CTRL_GAME_OVER) {
        s->gameOver++;
    } else if (evt->type == CTRL_PAUSE_STATE && s->gameOver == 0) {
        s->pauseBeforeEnd++;
        s->lastPause = *evt;
    }
}

/* tp_make_game on a server with a lobby, where votes exist, with one
 * running frame behind it. */
static ServerSim *vp_make_game(void) {
    ServerSim *sim = tp_make_game(1);
    if (sim == NULL) return NULL;
    serverSimSetLobbyEnabled(sim, true);
    tp_frames(sim, 1);
    return sim;
}

/* Alice pauses and both players vote to go back to the lobby. The vote
 * passes at the second vote, in the pause. The return-to-lobby countdown
 * runs out over the same 350 frames it takes in play, with the game paused
 * and its tick still the whole time; then the game is over through the
 * game-over edge, with Alice's pause ended just before it and the players
 * told so, and after the game-over hold the server is in the lobby. */
int run_player_pause_vote_passes_in_pause(void) {
    ServerSim *sim = vp_make_game();
    VpSeen seen;
    SubscriberHandle h;
    UT_ASSERT(sim != NULL);
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    tp_frames(sim, TP_FPS);
    UT_ASSERT(serverSimIsGamePaused(sim));
    memset(&seen, 0, sizeof(seen));
    h = serverSimRegisterSubscriber(sim, vp_count, &seen);
    UT_ASSERT(h != SUBSCRIBER_HANDLE_INVALID);
    seen.pauseBeforeEnd = 0;

    serverSimGameVoteToggle(sim, 0, GAME_VOTE_KIND_BACK_TO_LOBBY,
                            GAME_VOTE_TOGGLE_OPEN_ONLY);
    UT_ASSERT(serverSimGameVoteIsRunning(sim, GAME_VOTE_KIND_BACK_TO_LOBBY));
    tp_frames(sim, 1);
    UT_ASSERT_MSG(serverSimGameVoteIsRunning(sim, GAME_VOTE_KIND_BACK_TO_LOBBY),
                  "one vote of two ended the vote in the pause");
    serverSimGameVoteToggle(sim, 1, GAME_VOTE_KIND_BACK_TO_LOBBY,
                            GAME_VOTE_TOGGLE_YES);
    UT_ASSERT_MSG(sim->returnToLobbyTicks == 700 &&
                      sim->returnToLobbyReason == RETURN_REASON_MANUAL_VOTE,
                  "the second vote did not pass the vote (ticks %d reason %u)",
                  (int)sim->returnToLobbyTicks,
                  (unsigned)sim->returnToLobbyReason);

    /* The countdown, with the game paused and its tick still. */
    uint32_t tick = serverSimGetTick(sim);
    uint32_t f = 0;
    while (serverSimGetState(sim) == serverStateRunning && f < 400) {
        int32_t before = sim->returnToLobbyTicks;
        UT_ASSERT_MSG(serverSimIsGamePaused(sim),
                      "the game resumed %u frames into the countdown",
                      (unsigned)f);
        tp_frames(sim, 1);
        f++;
        UT_ASSERT_MSG(serverSimGetTick(sim) == tick,
                      "the game ticked %u frames into the countdown",
                      (unsigned)f);
        if (serverSimGetState(sim) == serverStateRunning) {
            UT_ASSERT_MSG(sim->returnToLobbyTicks == before - 2,
                          "frame %u took the countdown from %d to %d",
                          (unsigned)f, (int)before,
                          (int)sim->returnToLobbyTicks);
        }
    }
    UT_ASSERT_MSG(serverSimGetState(sim) == serverStateGameOver && f == 350,
                  "the game did not end at the countdown's end (state %d after "
                  "%u frames, want game over after 350)",
                  (int)serverSimGetState(sim), (unsigned)f);
    UT_ASSERT(sim->returnToLobbyTicks == 0);
    UT_ASSERT_MSG(seen.gameOver == 1,
                  "the game-over edge published %d CTRL_GAME_OVER",
                  seen.gameOver);
    UT_ASSERT_MSG(!serverSimIsPlayerTimeout(sim) &&
                      !serverSimIsGamePaused(sim),
                  "Alice's pause is still on at game over");
    UT_ASSERT_MSG(seen.pauseBeforeEnd >= 1 &&
                      seen.lastPause.u.pauseState.flags == 0,
                  "the players were not told the pause ended before the game "
                  "over (%d events, last flags %u)", seen.pauseBeforeEnd,
                  (unsigned)seen.lastPause.u.pauseState.flags);
    UT_ASSERT(sim->returnToLobbyReason == RETURN_REASON_MANUAL_VOTE);

    tp_frames(sim, GAMEOVER_HOLD_TICKS + 1);
    UT_ASSERT_MSG(serverSimGetState(sim) == serverStateLobby,
                  "the server is not in the lobby after the game-over hold "
                  "(state %d)", (int)serverSimGetState(sim));
    UT_ASSERT(!serverSimIsGamePaused(sim) && !serverSimIsPlayerTimeout(sim));
    UT_ASSERT(serverSimGetPlayerPauseCooldown(sim) == 0);

    serverSimUnregisterSubscriber(sim, h);
    serverSimDestroy(sim);
    return 0;
}

/* Alice pauses and opens a vote to go back to the lobby, and Bob never
 * answers. The vote runs on in the pause, and fails at its deadline, still
 * in the pause, from the paused frame. The deadline is moved to the wall
 * time the vote driver last saw, which is what 60 seconds of waiting would
 * do, so the test does not wait them. */
int run_player_pause_vote_deadline_in_pause(void) {
    ServerSim *sim = vp_make_game();
    ServerGameVoteSnapshot snap;
    UT_ASSERT(sim != NULL);
    UT_ASSERT(serverSimPlayerPause(sim, 0, true) == SIM_PLAYER_PAUSE_OK);
    tp_frames(sim, 1);

    serverSimGameVoteToggle(sim, 0, GAME_VOTE_KIND_BACK_TO_LOBBY,
                            GAME_VOTE_TOGGLE_OPEN_ONLY);
    UT_ASSERT(serverSimGameVoteIsRunning(sim, GAME_VOTE_KIND_BACK_TO_LOBBY));
    tp_frames(sim, TP_FPS);
    UT_ASSERT_MSG(serverSimGameVoteIsRunning(sim, GAME_VOTE_KIND_BACK_TO_LOBBY),
                  "the vote ended before its deadline");
    UT_ASSERT(serverSimGetGameVoteSnapshot(sim, GAME_VOTE_KIND_BACK_TO_LOBBY,
                                           &snap));
    UT_ASSERT_MSG(snap.secondsRemaining > 0 &&
                      snap.secondsRemaining <= GAME_VOTE_DEADLINE_SECONDS,
                  "the vote reads %u seconds left",
                  (unsigned)snap.secondsRemaining);

    sim->gameVotes[0].deadlineMs = sim->gameVoteWallMs;
    tp_frames(sim, 1);
    UT_ASSERT_MSG(!serverSimGameVoteIsRunning(sim, GAME_VOTE_KIND_BACK_TO_LOBBY) &&
                      sim->gameVotes[0].active == GAME_VOTE_ACTIVE_FAILED,
                  "the vote did not fail at its deadline in the pause "
                  "(active %u)", (unsigned)sim->gameVotes[0].active);
    UT_ASSERT(sim->returnToLobbyTicks == 0);
    UT_ASSERT(serverSimIsGamePaused(sim) && serverSimIsPlayerTimeout(sim));
    UT_ASSERT(serverSimGetState(sim) == serverStateRunning);
    serverSimDestroy(sim);
    return 0;
}
