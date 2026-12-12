/*
 * Codec round-trip + apply-path coverage for the lobby ControlEvent
 * variants this branch added or extended:
 *
 *   CTRL_LOBBY_SETTINGS   — extended with lobbyOpenHost,
 *                            lobbyAutoLockOnGameStart, lobbyServerLocks
 *   CTRL_LOBBY_TEAM_META  — new
 *   CTRL_LOBBY_BOT_CONFIG — new
 *   CTRL_LOBBY_BOT_BRAIN  — new
 *   CTRL_LOBBY_BRAIN_LIST — new
 *
 * Each test fills a ControlEvent, runs it through the encoder table
 * (transportControlCodecEncoder), recovers it via the decoder table
 * keyed by the encoded packet's wire type, and asserts every field
 * survives. Then it builds a fresh ClientSim, dispatches the same
 * event through clientSimApplyControl, and asserts the matching
 * ClientSim mirror fields. The two halves test different surfaces:
 * the codec verifies wire layout, the apply verifies the dispatcher
 * in client_sim_control.c.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "global.h"
#include "client_sim.h"
#include "client_sim_internal.h"
#include "client_sim_control.h"
#include "control_event.h"
#include "brain_list.h"
#include "lobby_bot_pools.h"
#include "transport_control_codec.h"
#include "transport_udp_internal.h"  /* PACKET_HEADER_SIZE */
#include "netpacks.h"                /* PACKET_LOBBY_* IDs */
#include "test_harness.h"

/* Encode `in` via the codec, then locate the decoder by the packet
 * type the encoder stamped into the header (byte 2 of the 8-byte
 * header) and decode the payload back into `out`. Returns 0 on
 * success, negative on failure. */
static int codec_roundtrip(ControlEventType type,
                           const ControlEvent *in,
                           ControlEvent *out) {
    uint8_t buf[MAX_CONTROL_PACKET];
    size_t outLen = 0;
    ControlEncodeFn enc = transportControlCodecEncoder(type);
    if (enc == NULL) return -1;
    EncodeResult r = enc(in, NULL, buf, sizeof(buf), &outLen);
    if (r != ENCODE_OK) return -2;
    if (outLen < PACKET_HEADER_SIZE) return -3;
    /* packHeader writes the packet type at byte 2. */
    uint8_t packetType = buf[2];
    ControlDecodeFn dec = transportControlCodecDecoder(packetType);
    if (dec == NULL) return -4;
    if (!dec(buf + PACKET_HEADER_SIZE, outLen - PACKET_HEADER_SIZE, out)) {
        return -5;
    }
    return 0;
}

static ClientSim *fresh_client_sim(void) {
    ClientSim *cs = clientSimAlloc();
    if (cs == NULL) return NULL;
    clientSimCreate(cs);
    clientSimSetPlayerNum(cs, 0);
    return cs;
}

/* ================================================================
 * CTRL_LOBBY_SETTINGS — extended with three trailing Layout A
 * fields. Round-trip every field; verify the apply path drops them
 * onto the matching ClientSim fields.
 * ================================================================ */
int run_lobby_settings_codec_and_apply(void) {
    ControlEvent in, out;
    memset(&in, 0, sizeof(in));
    in.type = CTRL_LOBBY_SETTINGS;
    strncpy(in.u.lobbySettings.mapName, "TestMap",
            sizeof(in.u.lobbySettings.mapName) - 1);
    in.u.lobbySettings.lobbyGameType            = gameOpen;
    in.u.lobbySettings.lobbyHiddenMines         = true;
    in.u.lobbySettings.lobbyAiType              = 2;
    in.u.lobbySettings.lobbyTimeLimit           = 90000;
    in.u.lobbySettings.lobbyPillCount           = 11;
    in.u.lobbySettings.lobbyBaseCount           = 7;
    in.u.lobbySettings.lobbyStartCount          = 16;
    in.u.lobbySettings.mapSkipAvailable         = true;
    in.u.lobbySettings.netStat                  = netRunning;
    in.u.lobbySettings.hasLobby                  = false;
    in.u.lobbySettings.lobbyOpenHost            = true;
    in.u.lobbySettings.lobbyAutoLockOnGameStart = true;
    in.u.lobbySettings.lobbyServerLocks         = 0xABCD1234u;
    in.u.lobbySettings.lobbyRanked              = true;
    in.u.lobbySettings.lobbyAllowNewPlayers     = false;
    in.u.lobbySettings.lobbyWbnAvailable        = true;
    in.u.lobbySettings.hostSlot                 = 3;
    in.u.lobbySettings.viewPolicy[viewCategoryPill]    = viewPolicyKey;
    in.u.lobbySettings.viewPolicy[viewCategoryBase]    = viewPolicyDecay;
    in.u.lobbySettings.viewPolicy[viewCategoryAlly]    = viewPolicyOff;
    in.u.lobbySettings.viewDecaySecs[viewCategoryPill] = 45;
    in.u.lobbySettings.viewDecaySecs[viewCategoryBase] = 600;
    in.u.lobbySettings.viewDecaySecs[viewCategoryAlly] = 5;
    in.u.lobbySettings.lobbyClassicMode                = true;
    in.u.lobbySettings.lobbyAlliesInTrees              = true;
    in.u.lobbySettings.voiceMode                       = serverVoiceOff;
    in.u.lobbySettings.lobbyOverviewWindow             =
        (uint8_t)overviewWindowClassic;
    in.u.lobbySettings.lobbyLineOfSight                =
        (uint8_t)lineOfSightBuildingsAndTrees;
    in.u.lobbySettings.lobbySmartPingsOff              = true;
    in.u.lobbySettings.lobbyModsOff                    = true;

    UT_ASSERT_MSG(codec_roundtrip(CTRL_LOBBY_SETTINGS, &in, &out) == 0,
                  "codec_roundtrip failed");
    UT_ASSERT(out.type == CTRL_LOBBY_SETTINGS);
    UT_ASSERT(strcmp(out.u.lobbySettings.mapName, "TestMap") == 0);
    UT_ASSERT(out.u.lobbySettings.lobbyGameType            == gameOpen);
    UT_ASSERT(out.u.lobbySettings.lobbyHiddenMines         == true);
    UT_ASSERT(out.u.lobbySettings.lobbyAiType              == 2);
    UT_ASSERT(out.u.lobbySettings.lobbyTimeLimit           == 90000);
    UT_ASSERT(out.u.lobbySettings.lobbyPillCount           == 11);
    UT_ASSERT(out.u.lobbySettings.lobbyBaseCount           == 7);
    UT_ASSERT(out.u.lobbySettings.lobbyStartCount          == 16);
    UT_ASSERT(out.u.lobbySettings.mapSkipAvailable         == true);
    UT_ASSERT(out.u.lobbySettings.netStat                  == netRunning);
    UT_ASSERT(out.u.lobbySettings.hasLobby                  == false);
    UT_ASSERT(out.u.lobbySettings.lobbyOpenHost            == true);
    UT_ASSERT(out.u.lobbySettings.lobbyAutoLockOnGameStart == true);
    UT_ASSERT_MSG(out.u.lobbySettings.lobbyServerLocks == 0xABCD1234u,
                  "serverLocks got 0x%08X want 0xABCD1234",
                  (unsigned)out.u.lobbySettings.lobbyServerLocks);
    UT_ASSERT_MSG(out.u.lobbySettings.lobbyRanked == true,
                  "lobbyRanked did not survive codec round-trip");
    UT_ASSERT_MSG(out.u.lobbySettings.lobbyAllowNewPlayers == false,
                  "lobbyAllowNewPlayers did not survive codec round-trip");
    UT_ASSERT_MSG(out.u.lobbySettings.lobbyWbnAvailable == true,
                  "lobbyWbnAvailable did not survive codec round-trip");
    UT_ASSERT_MSG(out.u.lobbySettings.hostSlot == 3,
                  "hostSlot did not survive codec round-trip");
    UT_ASSERT_MSG(out.u.lobbySettings.viewPolicy[viewCategoryPill] == viewPolicyKey &&
                  out.u.lobbySettings.viewPolicy[viewCategoryBase] == viewPolicyDecay &&
                  out.u.lobbySettings.viewPolicy[viewCategoryAlly] == viewPolicyOff,
                  "view policies did not survive codec round-trip (got %d/%d/%d)",
                  (int)out.u.lobbySettings.viewPolicy[viewCategoryPill],
                  (int)out.u.lobbySettings.viewPolicy[viewCategoryBase],
                  (int)out.u.lobbySettings.viewPolicy[viewCategoryAlly]);
    UT_ASSERT_MSG(out.u.lobbySettings.viewDecaySecs[viewCategoryPill] == 45 &&
                  out.u.lobbySettings.viewDecaySecs[viewCategoryBase] == 600 &&
                  out.u.lobbySettings.viewDecaySecs[viewCategoryAlly] == 5,
                  "view decay seconds did not survive codec round-trip (got %u/%u/%u)",
                  (unsigned)out.u.lobbySettings.viewDecaySecs[viewCategoryPill],
                  (unsigned)out.u.lobbySettings.viewDecaySecs[viewCategoryBase],
                  (unsigned)out.u.lobbySettings.viewDecaySecs[viewCategoryAlly]);
    UT_ASSERT_MSG(out.u.lobbySettings.lobbyClassicMode == true,
                  "lobbyClassicMode did not survive codec round-trip");
    UT_ASSERT_MSG(out.u.lobbySettings.lobbyAlliesInTrees == true,
                  "lobbyAlliesInTrees did not survive codec round-trip");
    UT_ASSERT_MSG(out.u.lobbySettings.voiceMode == serverVoiceOff,
                  "voiceMode did not survive codec round-trip (got %d)",
                  (int)out.u.lobbySettings.voiceMode);
    UT_ASSERT_MSG(out.u.lobbySettings.lobbyOverviewWindow ==
                      (uint8_t)overviewWindowClassic,
                  "overview window did not survive codec round-trip (got %u)",
                  (unsigned)out.u.lobbySettings.lobbyOverviewWindow);
    UT_ASSERT_MSG(out.u.lobbySettings.lobbyLineOfSight ==
                      (uint8_t)lineOfSightBuildingsAndTrees,
                  "line of sight did not survive codec round-trip (got %u)",
                  (unsigned)out.u.lobbySettings.lobbyLineOfSight);
    UT_ASSERT_MSG(out.u.lobbySettings.lobbySmartPingsOff == true,
                  "smart-pings-off did not survive codec round-trip");
    UT_ASSERT_MSG(out.u.lobbySettings.lobbyModsOff == true,
                  "mods-off did not survive codec round-trip");

    /* A sender that stops before the view tail (the payload shape from
     * before these fields existed) must still decode, leaving the view
     * fields at their zero-init values rather than reading past the
     * buffer. Encode a full event, then hand the decoder a body length
     * that is twenty-one bytes shorter (3 policies + 3 u16 decay values +
     * classic mode + allies in trees + voice mode + overview window +
     * line of sight + smart pings off + mods off + positional sound +
     * pillboxes start heated + heated pillbox count + pauses per
     * player + host bot capacity). */
    {
        uint8_t buf[MAX_CONTROL_PACKET];
        size_t encLen = 0;
        ControlEncodeFn enc = transportControlCodecEncoder(CTRL_LOBBY_SETTINGS);
        UT_ASSERT(enc != NULL);
        UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &encLen) == ENCODE_OK);
        ControlDecodeFn dec = transportControlCodecDecoder(buf[2]);
        UT_ASSERT(dec != NULL);

        ControlEvent shortOut;
        size_t shortBody = encLen - PACKET_HEADER_SIZE - 21;
        UT_ASSERT_MSG(dec(buf + PACKET_HEADER_SIZE, shortBody, &shortOut),
                      "short lobby-settings payload failed to decode");
        UT_ASSERT_MSG(shortOut.u.lobbySettings.hostSlot == 3,
                      "short payload lost a field that was still present");
        for (int vc = 0; vc < VIEW_CATEGORY_COUNT; vc++) {
            UT_ASSERT_MSG(shortOut.u.lobbySettings.viewPolicy[vc] == viewPolicyAlways,
                          "short payload view policy %d = %d, want 0",
                          vc, (int)shortOut.u.lobbySettings.viewPolicy[vc]);
            UT_ASSERT_MSG(shortOut.u.lobbySettings.viewDecaySecs[vc] == 0,
                          "short payload view decay %d = %u, want 0",
                          vc, (unsigned)shortOut.u.lobbySettings.viewDecaySecs[vc]);
        }
        UT_ASSERT_MSG(shortOut.u.lobbySettings.lobbyClassicMode == false,
                      "short payload must leave classic mode off");
        UT_ASSERT_MSG(shortOut.u.lobbySettings.lobbyAlliesInTrees == false,
                      "short payload must leave allies in trees off");
        UT_ASSERT_MSG(shortOut.u.lobbySettings.voiceMode == serverVoiceOn,
                      "short payload must leave voice on, got %d",
                      (int)shortOut.u.lobbySettings.voiceMode);
        UT_ASSERT_MSG(shortOut.u.lobbySettings.lobbyOverviewWindow ==
                          (uint8_t)overviewWindowExpanded,
                      "short payload must leave the overview window expanded");
        UT_ASSERT_MSG(shortOut.u.lobbySettings.lobbyLineOfSight ==
                          (uint8_t)lineOfSightOff,
                      "short payload must leave line of sight off");
        /* The polarity pin. The event that was encoded had smart pings
         * BANNED; a sender that stops before the byte must still read as
         * ALLOWED, because that is what every server did before the setting
         * existed. If the field is ever flipped to a positive sense this
         * assertion is the one that fails. */
        UT_ASSERT_MSG(shortOut.u.lobbySettings.lobbySmartPingsOff == false,
                      "a payload with no smart-ping byte must read as "
                      "pings ALLOWED");
        /* The same pin for the mods byte. The event that was encoded had the
         * mods OFF; a sender that stops before the byte must still read as
         * composing them, because that is what every server did before the
         * setting existed. */
        UT_ASSERT_MSG(shortOut.u.lobbySettings.lobbyModsOff == false,
                      "a payload with no mods byte must read as mods ON");
    }

    /* The voice mode over the body tables, which is what the reliable
     * carrier actually calls. Every mode survives, and a byte outside the
     * enum reads as on rather than silently disabling voice. */
    {
        ControlEncodeBodyFn benc =
            transportControlCodecBodyEncoder(CTRL_LOBBY_SETTINGS);
        ControlDecodeBodyFn bdec =
            transportControlCodecBodyDecoder(CTRL_LOBBY_SETTINGS);
        UT_ASSERT(benc != NULL && bdec != NULL);

        const ServerVoiceMode modes[] = { serverVoiceOn, serverVoiceOff,
                                          serverVoiceProximity };
        for (size_t m = 0; m < sizeof(modes) / sizeof(modes[0]); m++) {
            uint8_t body[MAX_CONTROL_PACKET];
            size_t bodyLen = 0;
            ControlEvent bin = in, bout;
            bin.u.lobbySettings.voiceMode = modes[m];
            UT_ASSERT(benc(&bin, NULL, body, sizeof(body), &bodyLen) == ENCODE_OK);
            memset(&bout, 0, sizeof(bout));
            UT_ASSERT_MSG(bdec(body, bodyLen, &bout),
                          "body decode failed for voice mode %d", (int)modes[m]);
            UT_ASSERT_MSG(bout.u.lobbySettings.voiceMode == modes[m],
                          "body round-trip lost voice mode %d (got %d)",
                          (int)modes[m], (int)bout.u.lobbySettings.voiceMode);

            /* The mode is the tenth byte from the end: the overview window,
             * line of sight, smart-pings-off, mods-off, positional sound,
             * the two pillbox start bytes, the pauses per player byte and
             * the host bot capacity follow it. */
            body[bodyLen - 10] = 0x7F;
            memset(&bout, 0, sizeof(bout));
            UT_ASSERT(bdec(body, bodyLen, &bout));
            UT_ASSERT_MSG(bout.u.lobbySettings.voiceMode == serverVoiceOn,
                          "an unknown voice-mode byte must read as on, got %d",
                          (int)bout.u.lobbySettings.voiceMode);
        }
    }

    ClientSim *cs = fresh_client_sim();
    UT_ASSERT(cs != NULL);
    clientSimApplyControl(cs, &in);
    UT_ASSERT(strcmp(cs->mapName, "TestMap") == 0);
    UT_ASSERT(cs->lobbyGameType            == gameOpen);
    UT_ASSERT(cs->lobbyHiddenMines         == true);
    UT_ASSERT(cs->lobbyAiType              == 2);
    UT_ASSERT(cs->lobbyTimeLimit           == 90000);
    UT_ASSERT(cs->lobbyPillCount           == 11);
    UT_ASSERT(cs->lobbyBaseCount           == 7);
    UT_ASSERT(cs->lobbyStartCount          == 16);
    UT_ASSERT(cs->mapSkipAvailable         == true);
    UT_ASSERT(cs->netStat                  == netRunning);
    UT_ASSERT(cs->inLobby                  == false);
    UT_ASSERT(cs->lobbyOpenHost            == true);
    UT_ASSERT(cs->lobbyAutoLockOnGameStart == true);
    UT_ASSERT(cs->lobbyServerLocks         == 0xABCD1234u);
    UT_ASSERT(cs->lobbyRanked              == true);
    UT_ASSERT(cs->lobbyAllowNewPlayers     == false);
    UT_ASSERT(cs->lobbyWbnAvailable        == true);
    UT_ASSERT(cs->lobbyHostSlot            == 3);
    UT_ASSERT(clientSimGetViewPolicy(cs, viewCategoryPill) == viewPolicyKey);
    UT_ASSERT(clientSimGetViewPolicy(cs, viewCategoryBase) == viewPolicyDecay);
    UT_ASSERT(clientSimGetViewPolicy(cs, viewCategoryAlly) == viewPolicyOff);
    UT_ASSERT(clientSimGetViewDecaySecs(cs, viewCategoryPill) == 45);
    UT_ASSERT(clientSimGetViewDecaySecs(cs, viewCategoryBase) == 600);
    UT_ASSERT(clientSimGetViewDecaySecs(cs, viewCategoryAlly) == 5);
    UT_ASSERT_MSG(clientSimGetClassicMode(cs) == true,
                  "classic mode did not reach the client mirror");
    UT_ASSERT_MSG(clientSimGetAlliesInTrees(cs) == true,
                  "allies in trees did not reach the client mirror");
    UT_ASSERT_MSG(clientSimGetServerVoiceMode(cs) == serverVoiceOff,
                  "voice mode did not reach the client mirror (got %d)",
                  (int)clientSimGetServerVoiceMode(cs));
    UT_ASSERT_MSG(clientSimGetOverviewWindow(cs) ==
                      (uint8_t)overviewWindowClassic,
                  "overview window did not reach the client mirror (got %u)",
                  (unsigned)clientSimGetOverviewWindow(cs));
    UT_ASSERT_MSG(clientSimGetLineOfSight(cs) ==
                      (uint8_t)lineOfSightBuildingsAndTrees,
                  "line of sight did not reach the client mirror (got %u)",
                  (unsigned)clientSimGetLineOfSight(cs));
    /* The event banned smart pings, and the positive accessor the UI reads
     * has to say so. A fresh ClientSim that has applied nothing answers
     * true, which the block below pins. */
    UT_ASSERT_MSG(clientSimIsLobbyAllowSmartPings(cs) == false,
                  "smart-pings-off did not reach the client mirror");
    /* And the client honours them where it counts: the test the overview and
     * the scroll keys actually ask answers from the mirror the server wrote,
     * so Classic really does put the block on the classic view. */
    UT_ASSERT_MSG(clientSimOverviewWindowFollowsView(cs) == true,
                  "the Classic overview window the server asked for did not "
                  "reach the block placement");
    clientSimDestroy(cs);

    /* A byte outside either enum reads as the default rather than wrapping
     * onto a value the server did not ask for. */
    {
        ControlEvent odd = in;
        odd.u.lobbySettings.lobbyOverviewWindow = 0x7F;
        odd.u.lobbySettings.lobbyLineOfSight    = 0x7F;
        ClientSim *oddCs = fresh_client_sim();
        UT_ASSERT(oddCs != NULL);
        clientSimApplyControl(oddCs, &odd);
        UT_ASSERT_MSG(clientSimGetOverviewWindow(oddCs) ==
                          (uint8_t)overviewWindowExpanded,
                      "an unknown overview-window byte must read as expanded, "
                      "got %u", (unsigned)clientSimGetOverviewWindow(oddCs));
        UT_ASSERT_MSG(clientSimGetLineOfSight(oddCs) == (uint8_t)lineOfSightOff,
                      "an unknown line-of-sight byte must read as off, got %u",
                      (unsigned)clientSimGetLineOfSight(oddCs));
        clientSimDestroy(oddCs);
    }

    /* A client that has applied no lobby settings at all — the state it is
     * in while talking to a server too old to send them — must read as
     * smart pings ALLOWED. Together with the short-payload assertion above
     * this pins both ways a zero can arrive. */
    {
        ClientSim *freshCs = fresh_client_sim();
        UT_ASSERT(freshCs != NULL);
        UT_ASSERT_MSG(clientSimIsLobbyAllowSmartPings(freshCs) == true,
                      "a client with no lobby settings yet must read as "
                      "pings ALLOWED");
        clientSimDestroy(freshCs);
    }

    /* Nothing to put back: both settings live on the ClientSim, so the next
     * case's own sim starts on Expanded with line of sight off. */
    return 0;
}

/* ================================================================
 * CTRL_LOBBY_SETTINGS — the scenario the map is running, from the
 * event onto the ClientSim and back out through the accessors.
 *
 * Both shapes, because the interesting half is the empty one: a
 * settings body from a lobby with no scenario carries none of these
 * bytes at all, so what the mirrors hold afterwards has to come from
 * the decoder's own zeroing rather than from anything the apply path
 * does. A lobby that had a scenario and then does not is the case
 * that would leave a stale name on screen.
 * ================================================================ */
int run_lobby_settings_scenario_apply(void) {
    ControlEvent in;
    ClientSim   *cs;

    memset(&in, 0, sizeof(in));
    in.type = CTRL_LOBBY_SETTINGS;
    strncpy(in.u.lobbySettings.mapName, "ScriptedMap",
            sizeof(in.u.lobbySettings.mapName) - 1);
    in.u.lobbySettings.lobbyGameType   = gameScripted;
    in.u.lobbySettings.scenarioSource  = lobbyScenarioMap;
    strncpy(in.u.lobbySettings.scenarioName, "Wave Defense",
            sizeof(in.u.lobbySettings.scenarioName) - 1);
    strncpy(in.u.lobbySettings.scenarioFileName, "wave.lua",
            sizeof(in.u.lobbySettings.scenarioFileName) - 1);
    strncpy(in.u.lobbySettings.scenarioDescription,
            "Hold the base against ten waves.",
            sizeof(in.u.lobbySettings.scenarioDescription) - 1);
    in.u.lobbySettings.scenarioExtraTeams = true;
    in.u.lobbySettings.scenarioBaseGame   = (uint8_t)gameStrictTournament;

    cs = fresh_client_sim();
    UT_ASSERT(cs != NULL);
    clientSimApplyControl(cs, &in);

    UT_ASSERT_MSG(clientSimGetLobbyScenarioSource(cs) ==
                      (uint8_t)lobbyScenarioMap,
                  "the scenario source reached the client as %u, wanted %u",
                  (unsigned)clientSimGetLobbyScenarioSource(cs),
                  (unsigned)lobbyScenarioMap);
    UT_ASSERT_MSG(strcmp(clientSimGetLobbyScenarioName(cs),
                         "Wave Defense") == 0,
                  "the scenario name reached the client as \"%s\"",
                  clientSimGetLobbyScenarioName(cs));
    UT_ASSERT_MSG(strcmp(clientSimGetLobbyScenarioFileName(cs),
                         "wave.lua") == 0,
                  "the scenario file name reached the client as \"%s\"",
                  clientSimGetLobbyScenarioFileName(cs));
    UT_ASSERT_MSG(strcmp(clientSimGetLobbyScenarioDescription(cs),
                         "Hold the base against ten waves.") == 0,
                  "the scenario description reached the client as \"%s\"",
                  clientSimGetLobbyScenarioDescription(cs));
    UT_ASSERT_MSG(clientSimGetLobbyScenarioExtraTeams(cs),
                  "the extra-teams flag did not reach the client");
    UT_ASSERT_MSG(clientSimGetLobbyGameType(cs) == gameScripted,
                  "the scripted game type did not reach the client (got %d)",
                  (int)clientSimGetLobbyGameType(cs));
    /* The base game lands on the GameSim, where gameTypeResolve reads it —
       the client predicts its first life's loadout and start through there,
       and the lobby mirrors have nowhere to put it. */
    UT_ASSERT_MSG(clientSimGetGameSim(cs)->scenarioBaseGame ==
                      gameStrictTournament,
                  "the base game type reached the client as %d, wanted %d",
                  (int)clientSimGetGameSim(cs)->scenarioBaseGame,
                  (int)gameStrictTournament);

    /* The same client, told about a map with no scenario. Everything the
       previous settings left has to go, or the lobby keeps naming a
       scenario that is not running. */
    {
        ControlEvent plain;
        memset(&plain, 0, sizeof(plain));
        plain.type = CTRL_LOBBY_SETTINGS;
        strncpy(plain.u.lobbySettings.mapName, "PlainMap",
                sizeof(plain.u.lobbySettings.mapName) - 1);
        plain.u.lobbySettings.lobbyGameType = gameTournament;
        clientSimApplyControl(cs, &plain);

        UT_ASSERT_MSG(clientSimGetLobbyScenarioSource(cs) ==
                          (uint8_t)lobbyScenarioNone,
                      "a plain map left the source at %u",
                      (unsigned)clientSimGetLobbyScenarioSource(cs));
        UT_ASSERT_MSG(clientSimGetLobbyScenarioName(cs)[0] == '\0',
                      "a plain map left the scenario name \"%s\" behind",
                      clientSimGetLobbyScenarioName(cs));
        UT_ASSERT_MSG(clientSimGetLobbyScenarioFileName(cs)[0] == '\0',
                      "a plain map left the scenario file name \"%s\" behind",
                      clientSimGetLobbyScenarioFileName(cs));
        UT_ASSERT_MSG(clientSimGetLobbyScenarioDescription(cs)[0] == '\0',
                      "a plain map left the description \"%s\" behind",
                      clientSimGetLobbyScenarioDescription(cs));
        UT_ASSERT_MSG(!clientSimGetLobbyScenarioExtraTeams(cs),
                      "a plain map left the extra-teams flag set");
        UT_ASSERT_MSG(clientSimGetGameSim(cs)->scenarioBaseGame == (gameType)0,
                      "a plain map left the base game type %d behind",
                      (int)clientSimGetGameSim(cs)->scenarioBaseGame);
    }

    /* And the whole way round: a scripted event that has been through the
       codec applies the same, so the tail the encoder writes is the tail
       the mirrors end up holding. */
    {
        ControlEvent out;
        ClientSim   *wireCs;
        memset(&out, 0, sizeof(out));
        UT_ASSERT_MSG(codec_roundtrip(CTRL_LOBBY_SETTINGS, &in, &out) == 0,
                      "the scripted settings event did not survive the codec");
        wireCs = fresh_client_sim();
        UT_ASSERT(wireCs != NULL);
        clientSimApplyControl(wireCs, &out);
        UT_ASSERT_MSG(strcmp(clientSimGetLobbyScenarioName(wireCs),
                             "Wave Defense") == 0,
                      "the name off the wire reached the client as \"%s\"",
                      clientSimGetLobbyScenarioName(wireCs));
        UT_ASSERT_MSG(strcmp(clientSimGetLobbyScenarioDescription(wireCs),
                             "Hold the base against ten waves.") == 0,
                      "the description off the wire reached the client as "
                      "\"%s\"", clientSimGetLobbyScenarioDescription(wireCs));
        UT_ASSERT_MSG(clientSimGetGameSim(wireCs)->scenarioBaseGame ==
                          gameStrictTournament,
                      "the base game off the wire reached the client as %d, "
                      "wanted %d",
                      (int)clientSimGetGameSim(wireCs)->scenarioBaseGame,
                      (int)gameStrictTournament);
        clientSimDestroy(wireCs);
    }

    clientSimDestroy(cs);
    return 0;
}

/* ================================================================
 * CTRL_LOBBY_SETTINGS — whether the server runs its scenario scripts
 * without the sandbox, from the event onto the ClientSim and out
 * through clientSimGetLobbyScenarioUnsafe.
 *
 * True first, since false is what a fresh ClientSim already holds.
 * Then a plain map, which carries no scenario tail and so no mode
 * byte, has to take it back to false: a lobby that went on warning
 * after the script left would be warning about nothing. And once
 * through the codec, so the byte the encoder writes is the one the
 * mirror ends up holding.
 * ================================================================ */
int run_lobby_settings_scenario_unsafe_apply(void) {
    ControlEvent in;
    ClientSim   *cs;

    memset(&in, 0, sizeof(in));
    in.type = CTRL_LOBBY_SETTINGS;
    strncpy(in.u.lobbySettings.mapName, "ScriptedMap",
            sizeof(in.u.lobbySettings.mapName) - 1);
    in.u.lobbySettings.lobbyGameType  = gameScripted;
    in.u.lobbySettings.scenarioSource = lobbyScenarioMap;
    strncpy(in.u.lobbySettings.scenarioFileName, "wave.lua",
            sizeof(in.u.lobbySettings.scenarioFileName) - 1);
    in.u.lobbySettings.scenarioUnsafe = true;

    cs = fresh_client_sim();
    UT_ASSERT(cs != NULL);
    UT_ASSERT_MSG(!clientSimGetLobbyScenarioUnsafe(cs),
                  "setup: a fresh client already reads the server as unsafe");
    clientSimApplyControl(cs, &in);
    UT_ASSERT_MSG(clientSimGetLobbyScenarioUnsafe(cs),
                  "the unsafe flag did not reach the client");

    {
        ControlEvent plain;
        memset(&plain, 0, sizeof(plain));
        plain.type = CTRL_LOBBY_SETTINGS;
        strncpy(plain.u.lobbySettings.mapName, "PlainMap",
                sizeof(plain.u.lobbySettings.mapName) - 1);
        plain.u.lobbySettings.lobbyGameType = gameTournament;
        clientSimApplyControl(cs, &plain);
        UT_ASSERT_MSG(!clientSimGetLobbyScenarioUnsafe(cs),
                      "a plain map left the unsafe flag set");
    }

    {
        ControlEvent out;
        ClientSim   *wireCs;
        memset(&out, 0, sizeof(out));
        UT_ASSERT_MSG(codec_roundtrip(CTRL_LOBBY_SETTINGS, &in, &out) == 0,
                      "the unsafe settings event did not survive the codec");
        wireCs = fresh_client_sim();
        UT_ASSERT(wireCs != NULL);
        clientSimApplyControl(wireCs, &out);
        UT_ASSERT_MSG(clientSimGetLobbyScenarioUnsafe(wireCs),
                      "the unsafe flag off the wire did not reach the client");
        clientSimDestroy(wireCs);
    }

    clientSimDestroy(cs);
    return 0;
}

/* ================================================================
 * CTRL_LOBBY_TEAM_META — `in_use` is not on the wire; the decoder
 * reconstructs it from (nameLen>0 || color!=0 || pool!=0 ||
 * startSide!=0). Sub-cases exercise both sides of that branch, plus
 * a team whose only non-default field is its start side.
 * ================================================================ */
int run_lobby_team_meta_codec_and_apply(void) {
    /* Populated team: name + color + pool + side all set → in_use
     * reconstructs to 1 */
    ControlEvent in, out;
    memset(&in, 0, sizeof(in));
    in.type = CTRL_LOBBY_TEAM_META;
    in.u.lobbyTeamMeta.teamId     = 3;
    in.u.lobbyTeamMeta.in_use     = 1;
    in.u.lobbyTeamMeta.color      = 5;
    in.u.lobbyTeamMeta.namingPool = 2;
    in.u.lobbyTeamMeta.startSide  = 3;
    strncpy(in.u.lobbyTeamMeta.name, "Phoenix",
            sizeof(in.u.lobbyTeamMeta.name) - 1);

    UT_ASSERT_MSG(codec_roundtrip(CTRL_LOBBY_TEAM_META, &in, &out) == 0,
                  "codec_roundtrip failed (populated)");
    UT_ASSERT(out.type == CTRL_LOBBY_TEAM_META);
    UT_ASSERT(out.u.lobbyTeamMeta.teamId     == 3);
    UT_ASSERT(out.u.lobbyTeamMeta.in_use     == 1);
    UT_ASSERT(out.u.lobbyTeamMeta.color      == 5);
    UT_ASSERT(out.u.lobbyTeamMeta.namingPool == 2);
    UT_ASSERT(out.u.lobbyTeamMeta.startSide  == 3);
    UT_ASSERT(strcmp(out.u.lobbyTeamMeta.name, "Phoenix") == 0);

    /* Empty team: name="", color=0, pool=0, side=0 → in_use reconstructs
     * to 0 even if the caller had set in_use=1 (it's recomputed). */
    ControlEvent empty_in, empty_out;
    memset(&empty_in, 0, sizeof(empty_in));
    empty_in.type = CTRL_LOBBY_TEAM_META;
    empty_in.u.lobbyTeamMeta.teamId = 4;
    empty_in.u.lobbyTeamMeta.in_use = 1; /* will be overwritten by decoder */
    UT_ASSERT_MSG(codec_roundtrip(CTRL_LOBBY_TEAM_META,
                                  &empty_in, &empty_out) == 0,
                  "codec_roundtrip failed (empty)");
    UT_ASSERT(empty_out.u.lobbyTeamMeta.teamId == 4);
    UT_ASSERT_MSG(empty_out.u.lobbyTeamMeta.in_use == 0,
                  "decoder should clear in_use when name/color/pool/side are zero, got %u",
                  (unsigned)empty_out.u.lobbyTeamMeta.in_use);
    UT_ASSERT(empty_out.u.lobbyTeamMeta.name[0] == '\0');
    UT_ASSERT(empty_out.u.lobbyTeamMeta.startSide == 0);

    /* Side-only team: name="", color=0, pool=0 but a start side set →
     * in_use reconstructs to 1, so a team whose only choice is its side
     * is not dropped back to defaults on the client. */
    ControlEvent side_in, side_out;
    memset(&side_in, 0, sizeof(side_in));
    side_in.type = CTRL_LOBBY_TEAM_META;
    side_in.u.lobbyTeamMeta.teamId    = 5;
    side_in.u.lobbyTeamMeta.startSide = 2;
    UT_ASSERT_MSG(codec_roundtrip(CTRL_LOBBY_TEAM_META,
                                  &side_in, &side_out) == 0,
                  "codec_roundtrip failed (side only)");
    UT_ASSERT(side_out.u.lobbyTeamMeta.teamId    == 5);
    UT_ASSERT(side_out.u.lobbyTeamMeta.startSide == 2);
    UT_ASSERT(side_out.u.lobbyTeamMeta.color     == 0);
    UT_ASSERT(side_out.u.lobbyTeamMeta.namingPool == 0);
    UT_ASSERT(side_out.u.lobbyTeamMeta.name[0]   == '\0');
    UT_ASSERT_MSG(side_out.u.lobbyTeamMeta.in_use == 1,
                  "decoder should set in_use when only startSide is non-zero, got %u",
                  (unsigned)side_out.u.lobbyTeamMeta.in_use);

    /* Apply: the populated event should land on cs->lobbyTeam* arrays. */
    ClientSim *cs = fresh_client_sim();
    UT_ASSERT(cs != NULL);
    clientSimApplyControl(cs, &in);
    UT_ASSERT(cs->lobbyTeamInUse[3] == 1);
    UT_ASSERT(cs->lobbyTeamColor[3] == 5);
    UT_ASSERT(cs->lobbyTeamPool[3]  == 2);
    UT_ASSERT(cs->lobbyTeamStartSide[3] == 3);
    UT_ASSERT(clientSimGetLobbyTeamStartSide(cs, 3) == 3);
    UT_ASSERT(strcmp(cs->lobbyTeamName[3], "Phoenix") == 0);
    /* Untouched neighbour stays zero. */
    UT_ASSERT(cs->lobbyTeamInUse[4] == 0);
    UT_ASSERT(cs->lobbyTeamStartSide[4] == 0);
    UT_ASSERT(cs->lobbyTeamName[4][0] == '\0');
    clientSimDestroy(cs);
    return 0;
}

/* ================================================================
 * CTRL_LOBBY_BOT_CONFIG — the wire carries name but the apply path
 * intentionally ignores it (players.c is source of truth via the
 * lobbySlot path). Test both halves.
 * ================================================================ */
int run_lobby_bot_config_codec_and_apply(void) {
    ControlEvent in, out;
    memset(&in, 0, sizeof(in));
    in.type = CTRL_LOBBY_BOT_CONFIG;
    in.u.lobbyBotConfig.slot        = 5;
    in.u.lobbyBotConfig.difficulty  = 3;
    in.u.lobbyBotConfig.personality = 7;
    in.u.lobbyBotConfig.mode        = 2;
    strncpy(in.u.lobbyBotConfig.name, "BotOnFive",
            sizeof(in.u.lobbyBotConfig.name) - 1);

    UT_ASSERT_MSG(codec_roundtrip(CTRL_LOBBY_BOT_CONFIG, &in, &out) == 0,
                  "codec_roundtrip failed");
    UT_ASSERT(out.type == CTRL_LOBBY_BOT_CONFIG);
    UT_ASSERT(out.u.lobbyBotConfig.slot        == 5);
    UT_ASSERT(out.u.lobbyBotConfig.difficulty  == 3);
    UT_ASSERT(out.u.lobbyBotConfig.personality == 7);
    UT_ASSERT(out.u.lobbyBotConfig.mode        == 2);
    UT_ASSERT(strcmp(out.u.lobbyBotConfig.name, "BotOnFive") == 0);

    /* Apply: difficulty + personality land on the cs arrays. The name
     * field is informational on this event and must NOT stomp the
     * slot's playerName — the lobbySlot path owns that. */
    ClientSim *cs = fresh_client_sim();
    UT_ASSERT(cs != NULL);
    /* Seed slot 5 with a known playerName so we can prove apply
     * didn't touch it. */
    strncpy(cs->lobbySlots[5].playerName, "ExistingSlotName",
            sizeof(cs->lobbySlots[5].playerName) - 1);
    clientSimApplyControl(cs, &in);
    UT_ASSERT(cs->lobbyBotDifficulty[5]  == 3);
    UT_ASSERT(cs->lobbyBotPersonality[5] == 7);
    UT_ASSERT(cs->lobbyBotMode[5]        == 2);
    UT_ASSERT_MSG(
        strcmp(cs->lobbySlots[5].playerName, "ExistingSlotName") == 0,
        "lobbyBotConfig.name should not stomp lobbySlots[].playerName, got '%s'",
        cs->lobbySlots[5].playerName);
    clientSimDestroy(cs);
    return 0;
}

/* ================================================================
 * CTRL_LOBBY_BOT_BRAIN — index round-trip and 0xFF "server default"
 * sentinel. The apply path resolves the index through the client's
 * brain-list mirror, so the test seeds that catalogue first.
 * ================================================================ */
int run_lobby_bot_brain_codec_and_apply(void) {
    ControlEvent in, out;
    memset(&in, 0, sizeof(in));
    in.type = CTRL_LOBBY_BOT_BRAIN;
    in.u.lobbyBotBrain.slot     = 2;
    in.u.lobbyBotBrain.brainIdx = 3;

    UT_ASSERT_MSG(codec_roundtrip(CTRL_LOBBY_BOT_BRAIN, &in, &out) == 0,
                  "codec_roundtrip failed (in-range index)");
    UT_ASSERT(out.type == CTRL_LOBBY_BOT_BRAIN);
    UT_ASSERT(out.u.lobbyBotBrain.slot == 2);
    UT_ASSERT(out.u.lobbyBotBrain.brainIdx == 3);

    /* 0xFF "use server default" sentinel round-trip. */
    ControlEvent default_in, default_out;
    memset(&default_in, 0, sizeof(default_in));
    default_in.type = CTRL_LOBBY_BOT_BRAIN;
    default_in.u.lobbyBotBrain.slot     = 6;
    default_in.u.lobbyBotBrain.brainIdx = 0xFF;
    UT_ASSERT_MSG(codec_roundtrip(CTRL_LOBBY_BOT_BRAIN,
                                  &default_in, &default_out) == 0,
                  "codec_roundtrip failed (0xFF sentinel)");
    UT_ASSERT(default_out.u.lobbyBotBrain.slot == 6);
    UT_ASSERT(default_out.u.lobbyBotBrain.brainIdx == 0xFF);

    /* Apply writes the index straight onto cs->lobbyBotBrainIdx, but
     * clamps any in-range-looking value that lies past the brain
     * catalogue to the 0xFF sentinel — so we still have to seed the
     * count. 0xFF passes the clamp untouched. */
    ClientSim *cs = fresh_client_sim();
    UT_ASSERT(cs != NULL);
    cs->lobbyBrainList.count = 4;
    clientSimApplyControl(cs, &in);
    UT_ASSERT(cs->lobbyBotBrainIdx[2] == 3);
    clientSimApplyControl(cs, &default_in);
    UT_ASSERT(cs->lobbyBotBrainIdx[6] == 0xFF);
    clientSimDestroy(cs);
    return 0;
}

/* ================================================================
 * CTRL_LOBBY_BRAIN_LIST — name/version round-trip. Tests a
 * single-entry list and a BRAIN_LIST_MAX-entry list to exercise
 * the worst-case encode path (~897 bytes payload, comfortably
 * inside MAX_CONTROL_PACKET's single-datagram budget). Disk paths
 * are server-private and never appear on the wire.
 * ================================================================ */
int run_lobby_brain_list_codec_and_apply(void) {
    /* Single entry. */
    {
        ControlEvent in, out;
        memset(&in, 0, sizeof(in));
        in.type = CTRL_LOBBY_BRAIN_LIST;
        in.u.lobbyBrainList.list.count = 1;
        strncpy(in.u.lobbyBrainList.list.entries[0].name,    "GoalHunter",
                BRAIN_LIST_NAME_LEN - 1);
        strncpy(in.u.lobbyBrainList.list.entries[0].version, "2026-05-11 12:30",
                BRAIN_LIST_VER_LEN - 1);

        UT_ASSERT_MSG(codec_roundtrip(CTRL_LOBBY_BRAIN_LIST, &in, &out) == 0,
                      "codec_roundtrip failed (single entry)");
        UT_ASSERT(out.type == CTRL_LOBBY_BRAIN_LIST);
        UT_ASSERT(out.u.lobbyBrainList.list.count == 1);
        UT_ASSERT(strcmp(out.u.lobbyBrainList.list.entries[0].name,
                         "GoalHunter") == 0);
        UT_ASSERT(strcmp(out.u.lobbyBrainList.list.entries[0].version,
                         "2026-05-11 12:30") == 0);
    }

    /* Full BRAIN_LIST_MAX entries — worst-case wire size. Each entry
     * gets a unique name/version so we can spot misordering. */
    ControlEvent full_in, full_out;
    memset(&full_in, 0, sizeof(full_in));
    full_in.type = CTRL_LOBBY_BRAIN_LIST;
    full_in.u.lobbyBrainList.list.count = BRAIN_LIST_MAX;
    int i;
    for (i = 0; i < BRAIN_LIST_MAX; i++) {
        snprintf(full_in.u.lobbyBrainList.list.entries[i].name,
                 BRAIN_LIST_NAME_LEN, "Brain%02d", i);
        snprintf(full_in.u.lobbyBrainList.list.entries[i].version,
                 BRAIN_LIST_VER_LEN, "v%d", i);
    }

    UT_ASSERT_MSG(codec_roundtrip(CTRL_LOBBY_BRAIN_LIST,
                                  &full_in, &full_out) == 0,
                  "codec_roundtrip failed (BRAIN_LIST_MAX entries)");
    UT_ASSERT(full_out.u.lobbyBrainList.list.count == BRAIN_LIST_MAX);
    for (i = 0; i < BRAIN_LIST_MAX; i++) {
        char wantName[BRAIN_LIST_NAME_LEN];
        char wantVer [BRAIN_LIST_VER_LEN];
        snprintf(wantName, sizeof(wantName), "Brain%02d", i);
        snprintf(wantVer,  sizeof(wantVer),  "v%d", i);
        UT_ASSERT_MSG(strcmp(full_out.u.lobbyBrainList.list.entries[i].name,
                             wantName) == 0,
                      "entry %d name mismatch: got '%s' want '%s'",
                      i, full_out.u.lobbyBrainList.list.entries[i].name, wantName);
        UT_ASSERT(strcmp(full_out.u.lobbyBrainList.list.entries[i].version,
                         wantVer) == 0);
    }

    /* Apply: cs->lobbyBrainList is a straight struct copy. */
    ClientSim *cs = fresh_client_sim();
    UT_ASSERT(cs != NULL);
    clientSimApplyControl(cs, &full_in);
    UT_ASSERT(cs->lobbyBrainList.count == BRAIN_LIST_MAX);
    UT_ASSERT(strcmp(cs->lobbyBrainList.entries[0].name,  "Brain00") == 0);
    UT_ASSERT(strcmp(cs->lobbyBrainList.entries[BRAIN_LIST_MAX - 1].name,
                     "Brain15") == 0);
    clientSimDestroy(cs);
    return 0;
}

/* ================================================================
 * CTRL_LOBBY_BRAIN_DOCS_CHUNK — one fragment of one brain's lobby
 * texts. The fragment carries a brain index as well as the seq/count
 * pair, because the server streams a separate run of fragments for
 * each brain that ships announce.txt / commands.txt.
 * ================================================================ */
int run_lobby_brain_docs_chunk_codec_roundtrip(void) {
    ControlEvent in, out;
    int i;

    /* A middle fragment at the maximum payload, with a byte pattern that
     * would show up any off-by-one in the length field. */
    memset(&in, 0, sizeof(in));
    in.type = CTRL_LOBBY_BRAIN_DOCS_CHUNK;
    in.u.lobbyBrainDocsChunk.brainIdx = BRAIN_LIST_MAX - 1;
    in.u.lobbyBrainDocsChunk.seq      = 3;
    in.u.lobbyBrainDocsChunk.count    = 19;
    in.u.lobbyBrainDocsChunk.fragLen  = LOBBY_BRAIN_DOCS_FRAG_MAX;
    for (i = 0; i < LOBBY_BRAIN_DOCS_FRAG_MAX; i++) {
        in.u.lobbyBrainDocsChunk.frag[i] = (uint8_t)(i & 0xFF);
    }
    UT_ASSERT_MSG(codec_roundtrip(CTRL_LOBBY_BRAIN_DOCS_CHUNK, &in, &out) == 0,
                  "codec_roundtrip failed (full fragment)");
    UT_ASSERT(out.type == CTRL_LOBBY_BRAIN_DOCS_CHUNK);
    UT_ASSERT(out.u.lobbyBrainDocsChunk.brainIdx == BRAIN_LIST_MAX - 1);
    UT_ASSERT(out.u.lobbyBrainDocsChunk.seq   == 3);
    UT_ASSERT(out.u.lobbyBrainDocsChunk.count == 19);
    UT_ASSERT_MSG(out.u.lobbyBrainDocsChunk.fragLen == LOBBY_BRAIN_DOCS_FRAG_MAX,
                  "fragLen %u", (unsigned)out.u.lobbyBrainDocsChunk.fragLen);
    UT_ASSERT(memcmp(out.u.lobbyBrainDocsChunk.frag,
                     in.u.lobbyBrainDocsChunk.frag,
                     LOBBY_BRAIN_DOCS_FRAG_MAX) == 0);

    /* A single short fragment — the common case for a brain whose two
     * texts together fit one datagram. */
    memset(&in, 0, sizeof(in));
    in.type = CTRL_LOBBY_BRAIN_DOCS_CHUNK;
    in.u.lobbyBrainDocsChunk.brainIdx = 0;
    in.u.lobbyBrainDocsChunk.seq      = 0;
    in.u.lobbyBrainDocsChunk.count    = 1;
    in.u.lobbyBrainDocsChunk.fragLen  = 5;
    memcpy(in.u.lobbyBrainDocsChunk.frag, "hello", 5);
    UT_ASSERT_MSG(codec_roundtrip(CTRL_LOBBY_BRAIN_DOCS_CHUNK, &in, &out) == 0,
                  "codec_roundtrip failed (short fragment)");
    UT_ASSERT(out.u.lobbyBrainDocsChunk.fragLen == 5);
    UT_ASSERT(memcmp(out.u.lobbyBrainDocsChunk.frag, "hello", 5) == 0);

    /* The type is retired: nothing sends it, and a client that meets one
     * (an old recording) steps over it rather than installing texts from
     * it. A whole blob in one fragment would have installed under the old
     * reader, so an empty table afterwards is the check. */
    {
        static const uint8_t kBlob[] = { 0, 5, 'h', 'e', 'l', 'l', 'o',
                                         0, 3, 'a', 'b', 'c' };
        ClientSim *cs = fresh_client_sim();
        UT_ASSERT(cs != NULL);
        memset(&in, 0, sizeof(in));
        in.type = CTRL_LOBBY_BRAIN_DOCS_CHUNK;
        in.u.lobbyBrainDocsChunk.brainIdx = 2;
        in.u.lobbyBrainDocsChunk.seq      = 0;
        in.u.lobbyBrainDocsChunk.count    = 1;
        in.u.lobbyBrainDocsChunk.fragLen  = (uint16_t)sizeof(kBlob);
        memcpy(in.u.lobbyBrainDocsChunk.frag, kBlob, sizeof(kBlob));
        UT_ASSERT(codec_roundtrip(CTRL_LOBBY_BRAIN_DOCS_CHUNK, &in, &out) == 0);
        clientSimApplyControl(cs, &out);
        UT_ASSERT_MSG(clientSimGetLobbyBrainAnnounce(cs, 2)[0] == '\0',
                      "a retired docs chunk installed an announce line: '%s'",
                      clientSimGetLobbyBrainAnnounce(cs, 2));
        UT_ASSERT(clientSimGetLobbyBrainDocs(cs, 2)[0] == '\0');
        UT_ASSERT(!clientSimLobbyBrainHasDocs(cs, 2));
        clientSimDestroy(cs);
    }
    return 0;
}

/* ================================================================
 * CTRL_LOBBY_SYNC_COMPLETE — header-only marker the server delivers
 * as the final event of the join sync replay. No payload, so the
 * round-trip just confirms the type survives encode/decode.
 * ================================================================ */
int run_lobby_sync_complete_codec_roundtrip(void) {
    ControlEvent in, out;
    memset(&in, 0, sizeof(in));
    in.type = CTRL_LOBBY_SYNC_COMPLETE;

    UT_ASSERT_MSG(codec_roundtrip(CTRL_LOBBY_SYNC_COMPLETE, &in, &out) == 0,
                  "codec_roundtrip failed");
    UT_ASSERT(out.type == CTRL_LOBBY_SYNC_COMPLETE);
    return 0;
}

/* ================================================================
 * CTRL_ROUND_RATING_POSTED — who posted, and the WinBolo.net key of
 * the round they posted against. Delivered body-only on
 * CHANNEL_CONTROL with no full-packet wrapper and no PACKET_* type,
 * so this one resolves the pair through the body tables the live path
 * uses rather than through codec_roundtrip above.
 * ================================================================ */
int run_lobby_rating_posted_codec_roundtrip(void) {
    ControlEncodeBodyFn enc =
        transportControlCodecBodyEncoder(CTRL_ROUND_RATING_POSTED);
    ControlDecodeBodyFn dec =
        transportControlCodecBodyDecoder(CTRL_ROUND_RATING_POSTED);
    UT_ASSERT_MSG(enc != NULL, "no body encoder for CTRL_ROUND_RATING_POSTED");
    UT_ASSERT_MSG(dec != NULL, "no body decoder for CTRL_ROUND_RATING_POSTED");

    ControlEvent in, out;
    uint8_t buf[MAX_CONTROL_PACKET];
    size_t outLen = 0;
    const char *key = "0123456789abcdef0123456789abcdef";  /* fills the field */

    memset(&in, 0, sizeof(in));
    in.type = CTRL_ROUND_RATING_POSTED;
    in.u.ratingPosted.fromPlayer = 9;
    memcpy(in.u.ratingPosted.key, key, strlen(key));

    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &outLen) == ENCODE_OK);
    UT_ASSERT_MSG(outLen == 1 + (ROUND_STATS_LOGKEY_LEN - 1),
                  "body len = %zu (want %zu)", outLen,
                  (size_t)(1 + (ROUND_STATS_LOGKEY_LEN - 1)));

    memset(&out, 0, sizeof(out));
    UT_ASSERT_MSG(dec(buf, outLen, &out), "decode failed");
    UT_ASSERT(out.type == CTRL_ROUND_RATING_POSTED);
    UT_ASSERT(out.u.ratingPosted.fromPlayer == 9);
    UT_ASSERT(strcmp(out.u.ratingPosted.key, key) == 0);

    /* A short key is NUL-padded out, so the body is the same size and the
     * key still comes back terminated. */
    memset(&in, 0, sizeof(in));
    in.type = CTRL_ROUND_RATING_POSTED;
    in.u.ratingPosted.fromPlayer = 0;
    memcpy(in.u.ratingPosted.key, "abc123", 6);
    outLen = 0;
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &outLen) == ENCODE_OK);
    memset(&out, 0, sizeof(out));
    UT_ASSERT_MSG(dec(buf, outLen, &out), "decode failed (short key)");
    UT_ASSERT(out.u.ratingPosted.fromPlayer == 0);
    UT_ASSERT(strcmp(out.u.ratingPosted.key, "abc123") == 0);

    /* Fixed-length body: a truncated one is refused. */
    memset(&out, 0, sizeof(out));
    UT_ASSERT_MSG(!dec(buf, outLen - 1, &out),
                  "decoder must reject a short body");
    return 0;
}

/* ================================================================
 * CTRL_LOBBY_BRAIN_DOCS_CHUNK — the LENGTH the two encoders answer
 * with.
 *
 * codec_roundtrip above proves the bytes survive the trip, but it
 * reads the length back out of the same variable the encoder was
 * asked to fill: an encoder that never writes *outLen leaves the
 * caller's own number standing, and a caller that zeroed it first
 * sends an empty datagram while every field still "round-trips".
 * Nothing but the number is checked here, against the wire format
 * the file's comment states:
 *
 *   body   = brainIdx 1 + seq 1 + count 1 + fragLen 2 + frag
 *   packet = PACKET_HEADER_SIZE + body
 *
 * Both ends of the fragment range, because a zero-length fragment is
 * the one case where a forgotten write and a correct one could agree.
 * ================================================================ */
int run_lobby_brain_docs_chunk_len_is_exact(void) {
    ControlEncodeFn     enc = transportControlCodecEncoder(CTRL_LOBBY_BRAIN_DOCS_CHUNK);
    ControlEncodeBodyFn bodyEnc =
        transportControlCodecBodyEncoder(CTRL_LOBBY_BRAIN_DOCS_CHUNK);
    ControlDecodeBodyFn bodyDec =
        transportControlCodecBodyDecoder(CTRL_LOBBY_BRAIN_DOCS_CHUNK);
    ControlEvent in, out;
    uint8_t      buf[MAX_CONTROL_PACKET];
    size_t       len;
    int          i;

    UT_ASSERT_MSG(enc != NULL, "no packet encoder");
    UT_ASSERT_MSG(bodyEnc != NULL, "no body encoder");
    UT_ASSERT_MSG(bodyDec != NULL, "no body decoder");

    /* A full fragment — the largest datagram this packet ever sends. */
    memset(&in, 0, sizeof(in));
    in.type = CTRL_LOBBY_BRAIN_DOCS_CHUNK;
    in.u.lobbyBrainDocsChunk.brainIdx = BRAIN_LIST_MAX - 1;
    in.u.lobbyBrainDocsChunk.seq      = 18;
    in.u.lobbyBrainDocsChunk.count    = 19;
    in.u.lobbyBrainDocsChunk.fragLen  = LOBBY_BRAIN_DOCS_FRAG_MAX;
    for (i = 0; i < LOBBY_BRAIN_DOCS_FRAG_MAX; i++) {
        in.u.lobbyBrainDocsChunk.frag[i] = (uint8_t)((i * 7) & 0xFF);
    }

    /* The number the caller already held must be overwritten, not left. */
    len = 12345;
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    UT_ASSERT_MSG(len == (size_t)(PACKET_HEADER_SIZE + 5 +
                                  LOBBY_BRAIN_DOCS_FRAG_MAX),
                  "the packet encoder answered %zu bytes, expected %zu",
                  len, (size_t)(PACKET_HEADER_SIZE + 5 +
                                LOBBY_BRAIN_DOCS_FRAG_MAX));
    UT_ASSERT_MSG(buf[2] == PACKET_LOBBY_BRAIN_DOCS_CHUNK,
                  "the header names packet type %u", (unsigned)buf[2]);

    memset(&out, 0, sizeof(out));
    UT_ASSERT_MSG(bodyDec(buf + PACKET_HEADER_SIZE, len - PACKET_HEADER_SIZE,
                          &out),
                  "the body the packet encoder wrote would not decode");
    UT_ASSERT(out.u.lobbyBrainDocsChunk.brainIdx == BRAIN_LIST_MAX - 1);
    UT_ASSERT(out.u.lobbyBrainDocsChunk.seq   == 18);
    UT_ASSERT(out.u.lobbyBrainDocsChunk.count == 19);
    UT_ASSERT(out.u.lobbyBrainDocsChunk.fragLen == LOBBY_BRAIN_DOCS_FRAG_MAX);
    UT_ASSERT(memcmp(out.u.lobbyBrainDocsChunk.frag,
                     in.u.lobbyBrainDocsChunk.frag,
                     LOBBY_BRAIN_DOCS_FRAG_MAX) == 0);

    /* The body encoder on its own answers the body length alone. */
    len = 12345;
    UT_ASSERT(bodyEnc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    UT_ASSERT_MSG(len == (size_t)(5 + LOBBY_BRAIN_DOCS_FRAG_MAX),
                  "the body encoder answered %zu bytes, expected %zu",
                  len, (size_t)(5 + LOBBY_BRAIN_DOCS_FRAG_MAX));

    /* A zero-length fragment: five bytes of body and nothing after it. */
    memset(&in, 0, sizeof(in));
    in.type = CTRL_LOBBY_BRAIN_DOCS_CHUNK;
    in.u.lobbyBrainDocsChunk.brainIdx = 0;
    in.u.lobbyBrainDocsChunk.seq      = 0;
    in.u.lobbyBrainDocsChunk.count    = 1;
    in.u.lobbyBrainDocsChunk.fragLen  = 0;

    len = 12345;
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    UT_ASSERT_MSG(len == (size_t)(PACKET_HEADER_SIZE + 5),
                  "an empty fragment made a %zu-byte packet, expected %zu",
                  len, (size_t)(PACKET_HEADER_SIZE + 5));

    memset(&out, 0, sizeof(out));
    UT_ASSERT(bodyDec(buf + PACKET_HEADER_SIZE, len - PACKET_HEADER_SIZE,
                      &out));
    UT_ASSERT(out.u.lobbyBrainDocsChunk.brainIdx == 0);
    UT_ASSERT(out.u.lobbyBrainDocsChunk.count    == 1);
    UT_ASSERT_MSG(out.u.lobbyBrainDocsChunk.fragLen == 0,
                  "fragLen came back %u",
                  (unsigned)out.u.lobbyBrainDocsChunk.fragLen);

    len = 12345;
    UT_ASSERT(bodyEnc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    UT_ASSERT_MSG(len == 5, "an empty fragment made a %zu-byte body, "
                  "expected 5", len);
    return 0;
}

/* A body-only round trip for the announce event, through the tables the
 * live path uses. */
static int announce_roundtrip(const ControlEvent *in, ControlEvent *out,
                              size_t *outLen) {
    ControlEncodeBodyFn enc =
        transportControlCodecBodyEncoder(CTRL_LOBBY_BRAIN_ANNOUNCE);
    ControlDecodeBodyFn dec =
        transportControlCodecBodyDecoder(CTRL_LOBBY_BRAIN_ANNOUNCE);
    uint8_t buf[MAX_CONTROL_PACKET];
    size_t  len = 12345;
    if (enc == NULL || dec == NULL) return 1;
    if (enc(in, NULL, buf, sizeof(buf), &len) != ENCODE_OK) return 2;
    if (outLen != NULL) *outLen = len;
    memset(out, 0, sizeof(*out));
    if (!dec(buf, len, out)) return 3;
    return 0;
}

/* Build one brain's announce event. */
static void announce_event(ControlEvent *evt, uint8_t idx, const char *text,
                           uint32_t gen, uint16_t docsLen) {
    size_t n = strlen(text);
    memset(evt, 0, sizeof(*evt));
    evt->type = CTRL_LOBBY_BRAIN_ANNOUNCE;
    evt->u.lobbyBrainAnnounce.brainIdx    = idx;
    evt->u.lobbyBrainAnnounce.docsGen     = gen;
    evt->u.lobbyBrainAnnounce.docsLen     = docsLen;
    evt->u.lobbyBrainAnnounce.announceLen = (uint16_t)n;
    memcpy(evt->u.lobbyBrainAnnounce.announce, text, n + 1);
}

/* ================================================================
 * CTRL_LOBBY_BRAIN_ANNOUNCE — one brain's announce line, and the length
 * and generation of its commands.txt without the text.
 *
 * The codec half: a full-size announce survives, the body is exactly
 * 9 + announceLen bytes, and each body a sender could not have written
 * is refused — a brain index past the table, a docs length past the
 * cap, a generation of 0 with docs or docs of 0 with a generation, and
 * a body with a byte missing or a byte left over.
 *
 * The apply half: the line installs, the brain reads as having docs
 * while none have been fetched, and a brain with no docs reads as
 * having none.
 * ================================================================ */
int run_lobby_brain_announce_codec_and_apply(void) {
    ControlEncodeBodyFn enc =
        transportControlCodecBodyEncoder(CTRL_LOBBY_BRAIN_ANNOUNCE);
    ControlDecodeBodyFn dec =
        transportControlCodecBodyDecoder(CTRL_LOBBY_BRAIN_ANNOUNCE);
    ControlEvent in, out;
    uint8_t      buf[MAX_CONTROL_PACKET];
    size_t       len;
    char         big[BRAIN_ANNOUNCE_MAX + 1];
    ClientSim   *cs;
    int          i;

    UT_ASSERT_MSG(enc != NULL && dec != NULL,
                  "CTRL_LOBBY_BRAIN_ANNOUNCE has no body codec");

    /* The largest body this event ever sends. */
    for (i = 0; i < BRAIN_ANNOUNCE_MAX; i++) big[i] = (char)('A' + (i % 26));
    big[BRAIN_ANNOUNCE_MAX] = '\0';
    announce_event(&in, BRAIN_LIST_MAX - 1, big, 0xDEADBEEFu, BRAIN_DOCS_MAX);
    UT_ASSERT(announce_roundtrip(&in, &out, &len) == 0);
    UT_ASSERT_MSG(len == (size_t)(9 + BRAIN_ANNOUNCE_MAX),
                  "the body is %zu bytes, expected %d", len,
                  9 + BRAIN_ANNOUNCE_MAX);
    UT_ASSERT(out.type == CTRL_LOBBY_BRAIN_ANNOUNCE);
    UT_ASSERT(out.u.lobbyBrainAnnounce.brainIdx == BRAIN_LIST_MAX - 1);
    UT_ASSERT(out.u.lobbyBrainAnnounce.docsGen == 0xDEADBEEFu);
    UT_ASSERT(out.u.lobbyBrainAnnounce.docsLen == BRAIN_DOCS_MAX);
    UT_ASSERT(out.u.lobbyBrainAnnounce.announceLen == BRAIN_ANNOUNCE_MAX);
    UT_ASSERT(strcmp(out.u.lobbyBrainAnnounce.announce, big) == 0);

    /* A brain with an announce line and no docs, and one with docs and no
     * announce line. */
    announce_event(&in, 0, "hello", 0, 0);
    UT_ASSERT(announce_roundtrip(&in, &out, &len) == 0);
    UT_ASSERT(len == 9 + 5);
    UT_ASSERT(out.u.lobbyBrainAnnounce.docsGen == 0 &&
              out.u.lobbyBrainAnnounce.docsLen == 0);
    announce_event(&in, 3, "", 7, 100);
    UT_ASSERT(announce_roundtrip(&in, &out, &len) == 0);
    UT_ASSERT(len == 9 && out.u.lobbyBrainAnnounce.announce[0] == '\0');

    /* What a sender cannot have written is not encoded ... */
    announce_event(&in, BRAIN_LIST_MAX, "x", 1, 1);
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) != ENCODE_OK);
    announce_event(&in, 0, "x", 0, 10);
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) != ENCODE_OK);
    announce_event(&in, 0, "x", 10, 0);
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) != ENCODE_OK);

    /* ... nor decoded. Start from a good body and spoil one thing at a time. */
    announce_event(&in, 1, "abc", 9, 40);
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    UT_ASSERT(len == 12);
    UT_ASSERT_MSG(!dec(buf, len - 1, &out), "a body a byte short decoded");
    UT_ASSERT_MSG(!dec(buf, len + 1, &out), "a body a byte long decoded");
    buf[0] = BRAIN_LIST_MAX;
    UT_ASSERT_MSG(!dec(buf, len, &out), "a brain index past the table decoded");
    buf[0] = 1;
    buf[5] = 0xFF; buf[6] = 0xFF;                     /* docsLen 65535 */
    UT_ASSERT_MSG(!dec(buf, len, &out), "a docs length past the cap decoded");
    buf[5] = 0; buf[6] = 0;                           /* docsLen 0, gen 9 */
    UT_ASSERT_MSG(!dec(buf, len, &out),
                  "a generation with no docs decoded");
    buf[6] = 40;
    UT_ASSERT(dec(buf, len, &out));

    /* APPLY. */
    cs = fresh_client_sim();
    UT_ASSERT(cs != NULL);
    announce_event(&in, 2, "Line one.\n\nLine two, after a gap.", 9, 40);
    UT_ASSERT(announce_roundtrip(&in, &out, NULL) == 0);
    clientSimApplyControl(cs, &out);
    announce_event(&in, 4, "No docs here.", 0, 0);
    UT_ASSERT(announce_roundtrip(&in, &out, NULL) == 0);
    clientSimApplyControl(cs, &out);

    UT_ASSERT(strcmp(clientSimGetLobbyBrainAnnounce(cs, 2),
                     "Line one.\n\nLine two, after a gap.") == 0);
    UT_ASSERT_MSG(clientSimLobbyBrainHasDocs(cs, 2),
                  "a brain announced with docs does not say it has them");
    UT_ASSERT_MSG(clientSimGetLobbyBrainDocs(cs, 2)[0] == '\0',
                  "docs appeared that nobody sent");
    UT_ASSERT(clientSimGetLobbyBrainDocsState(cs, 2) == CLIENT_BRAIN_DOCS_WAITING);
    UT_ASSERT(strcmp(clientSimGetLobbyBrainAnnounce(cs, 4), "No docs here.") == 0);
    UT_ASSERT(!clientSimLobbyBrainHasDocs(cs, 4));
    UT_ASSERT(clientSimGetLobbyBrainDocsState(cs, 4) == CLIENT_BRAIN_DOCS_NONE);
    /* Asking for docs a brain does not have does nothing. */
    clientSimLobbyBrainDocsWant(cs, 4, true);
    UT_ASSERT(clientSimGetLobbyBrainDocsState(cs, 4) == CLIENT_BRAIN_DOCS_NONE);

    /* A brain nobody announced reads as empty, never NULL, and so does an
     * index past the table. */
    UT_ASSERT(clientSimGetLobbyBrainAnnounce(cs, 0)[0] == '\0');
    UT_ASSERT(clientSimGetLobbyBrainDocs(cs, 0)[0] == '\0');
    UT_ASSERT(clientSimGetLobbyBrainAnnounce(cs, -1)[0] == '\0');
    UT_ASSERT(clientSimGetLobbyBrainDocs(cs, BRAIN_LIST_MAX)[0] == '\0');
    UT_ASSERT(!clientSimLobbyBrainHasDocs(cs, BRAIN_LIST_MAX));
    clientSimDestroy(cs);
    return 0;
}

/* ================================================================
 * CTRL_LOBBY_BOT_POOL_INFO — which bot-name catalogue the server holds.
 *
 * The codec half: 8 bytes exactly, and the bodies a sender could not have
 * written are refused (an id with no length, a length with no id, a length
 * past LOBBY_BOT_CATALOG_WIRE_MAX).
 *
 * The apply half: a client whose own pools have the id is done, one whose
 * pools differ wants the catalogue, and a server with none leaves the client
 * on its own. The retired chunk event changes nothing.
 * ================================================================ */
int run_lobby_bot_pool_info_codec_and_apply(void) {
    ControlEncodeBodyFn enc =
        transportControlCodecBodyEncoder(CTRL_LOBBY_BOT_POOL_INFO);
    ControlDecodeBodyFn dec =
        transportControlCodecBodyDecoder(CTRL_LOBBY_BOT_POOL_INFO);
    ControlEvent in, out;
    uint8_t      buf[MAX_CONTROL_PACKET];
    size_t       len = 12345;
    ClientSim   *cs;
    uint32_t     ownId;

    UT_ASSERT_MSG(enc != NULL && dec != NULL,
                  "CTRL_LOBBY_BOT_POOL_INFO has no body codec");

    memset(&in, 0, sizeof(in));
    in.type = CTRL_LOBBY_BOT_POOL_INFO;
    in.u.lobbyBotPoolInfo.id  = 0xCAFEF00Du;
    in.u.lobbyBotPoolInfo.len = LOBBY_BOT_CATALOG_WIRE_MAX;
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    UT_ASSERT_MSG(len == 8, "the body is %zu bytes, expected 8", len);
    memset(&out, 0, sizeof(out));
    UT_ASSERT(dec(buf, len, &out));
    UT_ASSERT(out.type == CTRL_LOBBY_BOT_POOL_INFO);
    UT_ASSERT(out.u.lobbyBotPoolInfo.id == 0xCAFEF00Du);
    UT_ASSERT(out.u.lobbyBotPoolInfo.len == LOBBY_BOT_CATALOG_WIRE_MAX);
    UT_ASSERT(!dec(buf, len - 1, &out));
    UT_ASSERT(!dec(buf, len + 1, &out));

    /* None at all: both 0. */
    in.u.lobbyBotPoolInfo.id  = 0;
    in.u.lobbyBotPoolInfo.len = 0;
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    UT_ASSERT(dec(buf, len, &out) && out.u.lobbyBotPoolInfo.id == 0);

    /* Refused both ways. */
    in.u.lobbyBotPoolInfo.id  = 5;
    in.u.lobbyBotPoolInfo.len = 0;
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) != ENCODE_OK);
    in.u.lobbyBotPoolInfo.id  = 0;
    in.u.lobbyBotPoolInfo.len = 5;
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) != ENCODE_OK);
    in.u.lobbyBotPoolInfo.id  = 5;
    in.u.lobbyBotPoolInfo.len = LOBBY_BOT_CATALOG_WIRE_MAX + 1;
    UT_ASSERT(enc(&in, NULL, buf, sizeof(buf), &len) != ENCODE_OK);
    memset(buf, 0, 8);
    buf[3] = 5;                                          /* id 5, len 0 */
    UT_ASSERT_MSG(!dec(buf, 8, &out), "an id with no length decoded");
    buf[3] = 0; buf[7] = 5;                              /* id 0, len 5 */
    UT_ASSERT_MSG(!dec(buf, 8, &out), "a length with no id decoded");
    buf[3] = 5; buf[4] = 0xFF;                           /* len past the cap */
    UT_ASSERT_MSG(!dec(buf, 8, &out), "a length past the cap decoded");

    /* APPLY. */
    lobbyBotPoolsReset();
    ownId = lobbyBotPoolsCatalogId();
    UT_ASSERT(ownId != 0);
    cs = fresh_client_sim();
    UT_ASSERT(cs != NULL);

    memset(&in, 0, sizeof(in));
    in.type = CTRL_LOBBY_BOT_POOL_INFO;
    in.u.lobbyBotPoolInfo.id  = ownId;
    in.u.lobbyBotPoolInfo.len = 100;
    clientSimApplyControl(cs, &in);
    UT_ASSERT_MSG(cs->lobbyPoolState == CLIENT_BOT_POOL_S_HAVE,
                  "a client holding the server's pools wants them anyway "
                  "(state %u)", (unsigned)cs->lobbyPoolState);

    in.u.lobbyBotPoolInfo.id = ownId ^ 0x1u;
    clientSimApplyControl(cs, &in);
    UT_ASSERT(cs->lobbyPoolState == CLIENT_BOT_POOL_S_WANTED);
    UT_ASSERT(cs->lobbyPoolId == (ownId ^ 0x1u) && cs->lobbyPoolLen == 100);

    in.u.lobbyBotPoolInfo.id  = 0;
    in.u.lobbyBotPoolInfo.len = 0;
    clientSimApplyControl(cs, &in);
    UT_ASSERT(cs->lobbyPoolState == CLIENT_BOT_POOL_S_NONE);

    /* The retired chunk: nothing moves, and the pools stay the client's. */
    memset(&in, 0, sizeof(in));
    in.type = CTRL_LOBBY_BOT_POOL_CHUNK;
    in.u.lobbyBotPoolChunk.seq     = 0;
    in.u.lobbyBotPoolChunk.count   = 1;
    in.u.lobbyBotPoolChunk.fragLen = 4;
    clientSimApplyControl(cs, &in);
    UT_ASSERT(cs->lobbyPoolState == CLIENT_BOT_POOL_S_NONE);
    UT_ASSERT(lobbyBotPoolsCatalogId() == ownId);

    clientSimDestroy(cs);
    return 0;
}

/* THE DOCS A CLIENT SHOWS ARE THE GENERATION IT WAS TOLD ABOUT.
 *
 * The announce says which generation of a brain's commands.txt the server
 * holds, and the docs arrive later on another channel. Between the two the
 * server can re-read the file (a round handing the lobby back re-reads any
 * brain whose files changed), so an answer can be for a generation the
 * client no longer expects. This pins what the client does with each case:
 *
 *   - docs for another generation, or another length, are not installed;
 *   - the right ones are, whole;
 *   - the same generation announced again keeps them, so a round ending
 *     does not make every player fetch the text again;
 *   - a new generation drops them, so a player never reads docs the
 *     server has replaced;
 *   - bytes that do not inflate leave the brain FAILED, which a plain Want
 *     leaves alone and a Want that asks for a retry does not. */
int run_lobby_brain_docs_put_follows_generation(void) {
    ControlEvent in, out;
    ClientSim   *cs = fresh_client_sim();
    static char  docs[3000];
    static uint8_t z[BRAIN_DOCS_Z_MAX];
    size_t       zLen;
    int          i;

    UT_ASSERT(cs != NULL);
    for (i = 0; i < (int)sizeof(docs) - 1; i++) {
        docs[i] = "fire at will\n"[i % 13];
    }
    docs[sizeof(docs) - 1] = '\0';
    zLen = brainDocsCompress(docs, sizeof(docs) - 1, z, sizeof(z));
    UT_ASSERT(zLen > 0);

    announce_event(&in, 5, "hi", 7, (uint16_t)(sizeof(docs) - 1));
    UT_ASSERT(announce_roundtrip(&in, &out, NULL) == 0);
    clientSimApplyControl(cs, &out);

    UT_ASSERT_MSG(!clientSimLobbyBrainDocsPut(cs, 5, 6, z, zLen,
                                              sizeof(docs) - 1),
                  "docs of generation 6 installed for a brain announced at 7");
    UT_ASSERT(!clientSimLobbyBrainDocsPut(cs, 5, 7, z, zLen, sizeof(docs) - 2));
    UT_ASSERT(clientSimGetLobbyBrainDocs(cs, 5)[0] == '\0');
    UT_ASSERT(clientSimGetLobbyBrainDocsState(cs, 5) == CLIENT_BRAIN_DOCS_WAITING);

    UT_ASSERT(clientSimLobbyBrainDocsPut(cs, 5, 7, z, zLen, sizeof(docs) - 1));
    UT_ASSERT(clientSimGetLobbyBrainDocsState(cs, 5) == CLIENT_BRAIN_DOCS_READY);
    UT_ASSERT(strcmp(clientSimGetLobbyBrainDocs(cs, 5), docs) == 0);

    /* The same generation again: kept. */
    clientSimApplyControl(cs, &out);
    UT_ASSERT_MSG(strcmp(clientSimGetLobbyBrainDocs(cs, 5), docs) == 0,
                  "re-announcing the same generation dropped the docs");
    /* Asking again for docs already held does nothing either. */
    clientSimLobbyBrainDocsWant(cs, 5, true);
    UT_ASSERT(clientSimGetLobbyBrainDocsState(cs, 5) == CLIENT_BRAIN_DOCS_READY);

    /* A new generation: dropped, and the brain waits for the new text. */
    announce_event(&in, 5, "hi", 8, (uint16_t)(sizeof(docs) - 1));
    UT_ASSERT(announce_roundtrip(&in, &out, NULL) == 0);
    clientSimApplyControl(cs, &out);
    UT_ASSERT_MSG(clientSimGetLobbyBrainDocs(cs, 5)[0] == '\0',
                  "docs of generation 7 survived an announce of generation 8");
    UT_ASSERT(clientSimGetLobbyBrainDocsState(cs, 5) == CLIENT_BRAIN_DOCS_WAITING);

    /* Bytes that do not inflate: FAILED. */
    memset(z, 0x5A, 32);
    UT_ASSERT(!clientSimLobbyBrainDocsPut(cs, 5, 8, z, 32, sizeof(docs) - 1));
    UT_ASSERT(clientSimGetLobbyBrainDocsState(cs, 5) == CLIENT_BRAIN_DOCS_FAILED);
    clientSimLobbyBrainDocsWant(cs, 5, false);
    UT_ASSERT_MSG(clientSimGetLobbyBrainDocsState(cs, 5) == CLIENT_BRAIN_DOCS_FAILED,
                  "a plain Want re-armed a brain that failed, which the dialog "
                  "calls every frame and would ask forever");
    clientSimLobbyBrainDocsWant(cs, 5, true);
    UT_ASSERT(clientSimGetLobbyBrainDocsState(cs, 5) == CLIENT_BRAIN_DOCS_WAITING);

    clientSimDestroy(cs);
    return 0;
}

/* A NEW BRAIN LIST THROWS THE OLD TEXTS AWAY.
 *
 * The texts are held by catalogue INDEX, not by brain name: entry 2's
 * announce line is "whatever brain 2 is". Reconnect to a different server and
 * its entry 2 is a different brain — but the table still held the previous
 * server's text, so the lobby showed one server's announce line under another
 * server's brain name, and clicking it opened the wrong docs.
 *
 * CTRL_LOBBY_BRAIN_LIST is the event that makes the old indices meaningless,
 * so it is where the table is cleared. The announces for the new list follow
 * it in the same sync replay, so nothing that is still wanted is lost.
 *
 * Fetched docs go with it: they are keyed by the same index. */
int run_lobby_brain_list_clears_stale_texts(void) {
    ControlEvent in, out;
    ClientSim   *cs = fresh_client_sim();
    static const char kAnnounce[] = "Server one's brain 2 speaking";
    static const char kDocs[] = "server one's commands";
    uint8_t      z[256];
    size_t       zLen;

    UT_ASSERT(cs != NULL);
    zLen = brainDocsCompress(kDocs, strlen(kDocs), z, sizeof(z));
    UT_ASSERT(zLen > 0);

    announce_event(&in, 2, kAnnounce, 3, (uint16_t)strlen(kDocs));
    UT_ASSERT(announce_roundtrip(&in, &out, NULL) == 0);
    clientSimApplyControl(cs, &out);
    UT_ASSERT(clientSimLobbyBrainDocsPut(cs, 2, 3, z, zLen, strlen(kDocs)));

    UT_ASSERT_MSG(strcmp(clientSimGetLobbyBrainAnnounce(cs, 2), kAnnounce) == 0,
                  "the fixture did not install the texts in the first place: "
                  "'%s'", clientSimGetLobbyBrainAnnounce(cs, 2));
    UT_ASSERT(strcmp(clientSimGetLobbyBrainDocs(cs, 2), kDocs) == 0);

    /* Now a different server's catalogue arrives. */
    memset(&in, 0, sizeof(in));
    in.type = CTRL_LOBBY_BRAIN_LIST;
    in.u.lobbyBrainList.list.count = 3;
    snprintf(in.u.lobbyBrainList.list.entries[0].name,
             BRAIN_LIST_NAME_LEN, "%s", "OtherA");
    snprintf(in.u.lobbyBrainList.list.entries[1].name,
             BRAIN_LIST_NAME_LEN, "%s", "OtherB");
    snprintf(in.u.lobbyBrainList.list.entries[2].name,
             BRAIN_LIST_NAME_LEN, "%s", "OtherC");
    UT_ASSERT(codec_roundtrip(CTRL_LOBBY_BRAIN_LIST, &in, &out) == 0);
    clientSimApplyControl(cs, &out);

    UT_ASSERT_MSG(clientSimGetLobbyBrainAnnounce(cs, 2)[0] == '\0',
                  "the previous server's announce line survived a new brain "
                  "list: '%s'. Index 2 is a different brain now",
                  clientSimGetLobbyBrainAnnounce(cs, 2));
    UT_ASSERT_MSG(clientSimGetLobbyBrainDocs(cs, 2)[0] == '\0',
                  "the previous server's commands.txt survived a new brain "
                  "list");
    UT_ASSERT_MSG(!clientSimLobbyBrainHasDocs(cs, 2),
                  "a new brain list left the old server's docs generation");

    /* The new server's own announce still installs, even at the same
       generation number the old server used: the clear drops what is stale,
       not the channel. */
    announce_event(&in, 2, "Server two", 3, (uint16_t)strlen(kDocs));
    UT_ASSERT(announce_roundtrip(&in, &out, NULL) == 0);
    clientSimApplyControl(cs, &out);
    UT_ASSERT(strcmp(clientSimGetLobbyBrainAnnounce(cs, 2), "Server two") == 0);
    UT_ASSERT_MSG(clientSimGetLobbyBrainDocs(cs, 2)[0] == '\0',
                  "the old server's docs came back under the new announce");

    clientSimDestroy(cs);
    return 0;
}

/* ONE FUNCTION OWNS THE "name: text" LINE.
 *
 * The lobby's bot-announce poll appends a line to team chat and then searches
 * the history for it, because a chat buffer near full drops an append without
 * a word and only what actually landed may have the brain's docs hung off it.
 * That search only works while the searcher spells the line exactly as the
 * append did — and the two used to build it separately, one with strcat in
 * client_sim.c and one with an SDL_snprintf("%s: %s") in imgui_lobby.cpp.
 * Nothing tied them together, so a change to either spelling would have
 * turned the search into a permanent miss and no bot would ever have carried
 * its docs again.
 *
 * clientSimFormatLobbyChatLine is now that one spelling. This case checks
 * what both sides depend on: the formatter's output is what the append
 * actually writes, so a search for the former finds the latter. */
int run_lobby_chat_line_format_is_what_is_appended(void) {
    ClientSim  *cs = fresh_client_sim();
    char        line[LOBBY_CHAT_LINE_MAX];
    const char *history;
    int         n;

    UT_ASSERT(cs != NULL);

    n = clientSimFormatLobbyChatLine(line, sizeof(line), "Bot1",
                                     "I fetch pills and hold ground");
    UT_ASSERT_MSG(n > 0, "the formatter refused an ordinary line (%d)", n);
    UT_ASSERT_MSG(strcmp(line, "Bot1: I fetch pills and hold ground") == 0,
                  "the line reads \"%s\"", line);
    UT_ASSERT_MSG(n == (int)strlen(line),
                  "the formatter returned %d for a %d-character line",
                  n, (int)strlen(line));

    /* Team chat: exactly what the lobby's announce poll does. */
    clientSimAppendLobbyTeamChat(cs, "Bot1", "I fetch pills and hold ground");
    history = clientSimGetLobbyTeamChatHistory(cs);
    UT_ASSERT_MSG(history != NULL && strstr(history, line) != NULL,
                  "the appended team-chat line is not the formatted one: "
                  "history \"%s\" does not contain \"%s\"",
                  history ? history : "(null)", line);

    /* And the broadcast log, which is the same shape. */
    clientSimAppendLobbyChat(cs, "Bot1", "I fetch pills and hold ground");
    history = clientSimGetLobbyChatHistory(cs);
    UT_ASSERT_MSG(history != NULL && strstr(history, line) != NULL,
                  "the appended broadcast line is not the formatted one");

    /* A second line is newline-separated, so the search for the first still
       matches and the two do not run together. */
    clientSimAppendLobbyTeamChat(cs, "Bot2", "and I mine");
    history = clientSimGetLobbyTeamChatHistory(cs);
    UT_ASSERT_MSG(strstr(history, line) != NULL,
                  "the first line stopped matching once a second was added");
    UT_ASSERT_MSG(strstr(history, "\nBot2: and I mine") != NULL,
                  "the second line did not start on a line of its own: "
                  "\"%s\"", history);

    /* No room means no line, and the caller is told so rather than being
       handed a half-written one to search for. */
    {
        char tiny[8];
        UT_ASSERT_MSG(clientSimFormatLobbyChatLine(tiny, sizeof(tiny),
                                                   "AVeryLongBotName",
                                                   "and a long announce") < 0,
                      "a line that cannot fit was reported as written");
        UT_ASSERT_MSG(tiny[0] == '\0',
                      "a refused line left \"%s\" in the buffer", tiny);
    }

    clientSimDestroy(cs);
    return 0;
}
