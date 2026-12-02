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
 *   3. The recorded game settings carry the count in their last byte, and a
 *      recording one byte shorter, made before the byte existed, reads as 0.
 *
 * The -playerpauses option itself is parsed in servermain.c's main(), which
 * the unit test binary does not link, so it is not driven here.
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
