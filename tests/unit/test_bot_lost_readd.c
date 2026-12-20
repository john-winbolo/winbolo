/*
 * The bots that left a game because the server's own Bot Host child was
 * lost for it (botManagerLoseBot) are added again at the next game: on the
 * return to the lobby, or on a no-lobby map rotation. Each comes back once,
 * through the normal add, with the settings it had, in its own seat when
 * that is free, in another free seat when not, and not at all when no seat
 * is free. A bot removed any other way never comes back.
 *
 * The brains are the test stub's (ut_brain_stub_arm): the unit binary has
 * no Lua brain.
 */

#include <stdint.h>
#include <string.h>

#include "global.h"
#include "server_sim.h"
#include "server_sim_internal.h"   /* sim->botMgr, playerConnected, lobbyPlayers */
#include "server_sim_lifecycle.h"  /* serverSimReAddLostBots, serverSimApplyInstanceConfig */
#include "server_lifecycle.h"      /* serverInstanceTick, ServerInstanceConfig */
#include "bot_manager.h"
#include "scenario_table.h"
#include "everard_map.h"
#include "threads.h"
#include "test_harness.h"

#define LR_BRAIN "brains/GoalHunter/init.lua"
#define LR_HUMAN 0
#define LR_BOT   3

static ServerSim *lr_make_sim(bool lobby) {
    BYTE emap[6000] = E_MAP;
    ServerSim *sim = serverSimCreateCompressed(emap, E_MAP_LEN,
                                               "Everard Island",
                                               gameOpen, false, 0, -1);
    if (sim == NULL) return NULL;
    serverSimSetLobbyEnabled(sim, lobby);
    serverSimSetBotAiType(sim, aiFull);
    serverSimSetBotBrainPath(sim, LR_BRAIN);
    if (!lobby) serverSimStartGame(sim);
    return sim;
}

/* A bot with every setting away from its default: team 2, mode 0, level
 * hard, personality sniper, an init table. */
static bool lr_add_bot(ServerSim *sim, BYTE slot, const char *name) {
    ScnTable init;
    LobbyBotConfig *cfg;
    scnTableClear(&init);
    (void)scnTableSet(&init, "role", "scout");
    serverSimSetBotConfigQuiet(sim, slot, 0, BOT_DIFFICULTY_HARD);
    cfg = serverSimGetBotConfigMut(sim, slot);
    if (cfg != NULL) cfg->personality = 3;
    if (!serverSimCreateBot(sim, slot, LR_BRAIN, name, aiFull, gameOpen,
                            false, SERVER_SIM_BOT_TEAM_DEFAULT, &init)) {
        return false;
    }
    serverSimSetTeam(sim, slot, 2);
    return true;
}

/* The bot in slot is the one lr_add_bot made, with every setting. */
static const char *lr_check_bot(ServerSim *sim, BYTE slot, const char *name) {
    char got[PLAYER_NAME_LEN];
    const LobbyBotConfig *cfg;
    const ScnTable *init;
    const char *role;
    if (!botManagerIsBot(sim, slot) || !sim->playerConnected[slot]) {
        return "the bot is not back";
    }
    playersGetPlayerName(&sim->sim.plyrs, slot, got, sizeof(got), TRUE);
    if (strcmp(got, name) != 0) return "the bot came back with another name";
    if (strcmp(sim->botMgr.bots[slot].brainPath, LR_BRAIN) != 0) {
        return "the bot came back with another brain";
    }
    if (sim->botMgr.bots[slot].ai != aiFull) {
        return "the bot came back with another AI type";
    }
    if (sim->lobbyPlayers[slot].teamNumber != 2) {
        return "the bot came back on another team";
    }
    cfg = serverSimGetBotConfig(sim, slot);
    if (cfg == NULL || cfg->mode != 0 ||
        cfg->difficulty != BOT_DIFFICULTY_HARD || cfg->personality != 3) {
        return "the bot came back with another mode, level or personality";
    }
    init = botManagerGetBotInitTable(sim, slot);
    role = init != NULL ? scnTableGet(init, "role") : NULL;
    if (role == NULL || strcmp(role, "scout") != 0) {
        return "the bot came back without its init table";
    }
    return NULL;
}

static int lr_count_named(ServerSim *sim, const char *name) {
    char got[PLAYER_NAME_LEN];
    int i, n = 0;
    for (i = 0; i < MAX_TANKS; i++) {
        if (!sim->playerConnected[i]) continue;
        playersGetPlayerName(&sim->sim.plyrs, (BYTE)i, got, sizeof(got), TRUE);
        if (strcmp(got, name) == 0) n++;
    }
    return n;
}

/* Lobby server: the bot is back in the lobby the game returns to, in its
 * own seat, with every setting. A second loss in the next game is the
 * same. A bot the operator removed stays out. */
int run_bot_lost_readd_lobby(void) {
    const char *fail = NULL;
    int game;
    ServerSim *sim = lr_make_sim(true);
    UT_ASSERT(sim != NULL);
    ut_brain_stub_arm(true);
    ut_brain_stub_lua(true);
    threadsWaitForMutex();
    serverSimAddPlayer(sim, LR_HUMAN, "Person", false);
    if (!lr_add_bot(sim, LR_BOT, "Lost") || !lr_add_bot(sim, 5, "Removed")) {
        fail = "setup: the bots were not added";
    }
    for (game = 0; game < 2 && fail == NULL; game++) {
        serverSimStartGame(sim);
        botManagerLoseBot(sim, LR_BOT);
        if (game == 0) serverSimRemoveBot(sim, 5);
        if (botManagerIsBot(sim, LR_BOT) || sim->playerConnected[LR_BOT]) {
            fail = "the lost bot stayed in the game";
        } else if (botManagerLostCount(sim) != 1) {
            fail = "the lost bot was not kept to come back";
        }
        if (fail == NULL) {
            serverSimReturnToLobby(sim);
            fail = lr_check_bot(sim, LR_BOT, "Lost");
        }
        if (fail == NULL && botManagerLostCount(sim) != 0) {
            fail = "the list was not cleared after the bot came back";
        }
        if (fail == NULL && lr_count_named(sim, "Removed") != 0) {
            fail = "a bot the operator removed came back";
        }
        if (fail == NULL && lr_count_named(sim, "Lost") != 1) {
            fail = "the lost bot came back more than once";
        }
    }
    threadsReleaseMutex();
    serverSimDestroy(sim);
    ut_brain_stub_arm(false);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* Its seat was taken while it was out: it comes back in another free seat
 * and the player keeps theirs. With every seat taken it stays out. */
int run_bot_lost_readd_seat_taken(void) {
    const char *fail = NULL;
    int i;
    ServerSim *sim = lr_make_sim(true);
    UT_ASSERT(sim != NULL);
    ut_brain_stub_arm(true);
    ut_brain_stub_lua(true);
    threadsWaitForMutex();
    serverSimAddPlayer(sim, LR_HUMAN, "Person", false);
    if (!lr_add_bot(sim, LR_BOT, "Lost")) fail = "setup: the bot was not added";
    if (fail == NULL) {
        serverSimStartGame(sim);
        botManagerLoseBot(sim, LR_BOT);
        serverSimAddPlayer(sim, LR_BOT, "Joiner", false);
        serverSimReturnToLobby(sim);
        if (botManagerIsBot(sim, LR_BOT) ||
            serverSimIsBot(sim, LR_BOT)) {
            fail = "the bot took the seat a player had taken";
        } else if (lr_count_named(sim, "Lost") != 1) {
            fail = "the bot did not come back in another free seat";
        } else {
            for (i = 0; i < MAX_TANKS; i++) {
                char got[PLAYER_NAME_LEN];
                if (!sim->playerConnected[i]) continue;
                playersGetPlayerName(&sim->sim.plyrs, (BYTE)i, got,
                                     sizeof(got), TRUE);
                if (strcmp(got, "Lost") == 0) {
                    fail = lr_check_bot(sim, (BYTE)i, "Lost");
                }
            }
        }
    }
    /* Now with no free seat at all. */
    if (fail == NULL) {
        for (i = 0; i < MAX_TANKS; i++) {
            char got[PLAYER_NAME_LEN];
            if (!sim->playerConnected[i]) continue;
            playersGetPlayerName(&sim->sim.plyrs, (BYTE)i, got, sizeof(got),
                                 TRUE);
            if (strcmp(got, "Lost") == 0) {
                serverSimStartGame(sim);
                botManagerLoseBot(sim, (BYTE)i);
                break;
            }
        }
        for (i = 0; i < MAX_TANKS; i++) {
            if (!sim->playerConnected[i]) {
                serverSimAddPlayer(sim, (BYTE)i, "Filler", false);
            }
        }
        serverSimReturnToLobby(sim);
        if (lr_count_named(sim, "Lost") != 0) {
            fail = "the bot came back with no free seat";
        } else if (botManagerLostCount(sim) != 0) {
            fail = "a bot with no room was kept for another try";
        }
    }
    threadsReleaseMutex();
    serverSimDestroy(sim);
    ut_brain_stub_arm(false);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* -nolobby -maprotate: the bot is back when the next map starts, and it
 * runs in it (the game start that follows arms it). */
int run_bot_lost_readd_rotation(void) {
    const char *fail = NULL;
    ServerSim *sim = lr_make_sim(false);
    uint32_t starts;
    UT_ASSERT(sim != NULL);
    ut_brain_stub_arm(true);
    ut_brain_stub_lua(true);
    serverSimSetMapRotate(sim, true);
    threadsWaitForMutex();
    serverSimAddPlayer(sim, LR_HUMAN, "Person", false);
    if (!lr_add_bot(sim, LR_BOT, "Lost")) fail = "setup: the bot was not added";
    if (fail == NULL) {
        botManagerLoseBot(sim, LR_BOT);
        /* The empty-server check latched on the person, as a tick of the
           running game does. */
        (void)serverSimCheckAutoClose(sim);
        serverSimRemovePlayer(sim, LR_HUMAN);
    }
    threadsReleaseMutex();
    starts = sim->botMgr.gameStarts;
    /* The last person left: the next tick rotates to a new game. */
    if (fail == NULL) serverInstanceTick(sim);
    threadsWaitForMutex();
    if (fail == NULL && sim->botMgr.gameStarts == starts) {
        fail = "setup: the server did not rotate to a new game";
    }
    if (fail == NULL) fail = lr_check_bot(sim, LR_BOT, "Lost");
    if (fail == NULL && sim->botMgr.bots[LR_BOT].brain.L == NULL) {
        fail = "the bot that came back has no brain in the new game";
    }
    if (fail == NULL && botManagerLostCount(sim) != 0) {
        fail = "the list was not cleared after the bot came back";
    }
    threadsReleaseMutex();
    serverSimDestroy(sim);
    ut_brain_stub_arm(false);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* A player took the bot's name while it was out: the bot stays out, so no
 * two tanks share a name, and it is not kept for another try. */
int run_bot_lost_readd_name_taken(void) {
    const char *fail = NULL;
    ServerSim *sim = lr_make_sim(true);
    UT_ASSERT(sim != NULL);
    ut_brain_stub_arm(true);
    ut_brain_stub_lua(true);
    threadsWaitForMutex();
    serverSimAddPlayer(sim, LR_HUMAN, "Person", false);
    if (!lr_add_bot(sim, LR_BOT, "Lost")) fail = "setup: the bot was not added";
    if (fail == NULL) {
        serverSimStartGame(sim);
        botManagerLoseBot(sim, LR_BOT);
        serverSimAddPlayer(sim, 6, "Lost", false);
        serverSimReturnToLobby(sim);
        if (lr_count_named(sim, "Lost") != 1) {
            fail = "the bot came back under a name a player has";
        } else if (botManagerIsBot(sim, LR_BOT) || serverSimIsBot(sim, 6)) {
            fail = "the bot came back, or took the player's seat";
        } else if (botManagerLostCount(sim) != 0) {
            fail = "a bot whose name was taken was kept for another try";
        }
    }
    threadsReleaseMutex();
    serverSimDestroy(sim);
    ut_brain_stub_arm(false);
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}

/* The role the bot's live init table holds now, or "" for none. */
static const char *lr_role(ServerSim *sim, BYTE slot) {
    const ScnTable *init = botManagerGetBotInitTable(sim, slot);
    const char *role = init != NULL ? scnTableGet(init, "role") : NULL;
    return role != NULL ? role : "";
}

/* The slot a bot of this name is in now, or -1. */
static int lr_slot_of(ServerSim *sim, const char *name) {
    char got[PLAYER_NAME_LEN];
    int i;
    for (i = 0; i < MAX_TANKS; i++) {
        if (!sim->playerConnected[i]) continue;
        playersGetPlayerName(&sim->sim.plyrs, (BYTE)i, got, sizeof(got), TRUE);
        if (strcmp(got, name) == 0) return i;
    }
    return -1;
}

/* A scenario handed the bot temporary orders (game.bot_init) before it
 * left: it comes back with the table it was added with, through the lobby
 * and through a map rotation, and the next plain game gets that table.
 * With an empty table at the add it comes back with an empty table. */
int run_bot_lost_readd_scenario_init(void) {
    const char *fail = NULL;
    int lobby, empty;
    for (lobby = 1; lobby >= 0 && fail == NULL; lobby--) {
        for (empty = 0; empty < 2 && fail == NULL; empty++) {
            ServerSim *sim = lr_make_sim(lobby != 0);
            ScnTable orders;
            const char *want = empty ? "" : "scout";
            int slot;
            UT_ASSERT(sim != NULL);
            ut_brain_stub_arm(true);
            ut_brain_stub_lua(true);
            if (!lobby) serverSimSetMapRotate(sim, true);
            threadsWaitForMutex();
            serverSimAddPlayer(sim, LR_HUMAN, "Person", false);
            if (empty) {
                if (!serverSimCreateBot(sim, LR_BOT, LR_BRAIN, "Lost", aiFull,
                                        gameOpen, false,
                                        SERVER_SIM_BOT_TEAM_DEFAULT, NULL)) {
                    fail = "setup: the bot was not added";
                }
            } else if (!lr_add_bot(sim, LR_BOT, "Lost")) {
                fail = "setup: the bot was not added";
            }
            if (fail == NULL) {
                if (lobby) serverSimStartGame(sim);
                scnTableClear(&orders);
                (void)scnTableSet(&orders, "role", "horde");
                if (!botManagerSetBotInitTable(sim, LR_BOT, &orders) ||
                    strcmp(lr_role(sim, LR_BOT), "horde") != 0) {
                    fail = "setup: the scenario's orders were not taken";
                }
            }
            if (fail == NULL) {
                botManagerLoseBot(sim, LR_BOT);
                if (lobby) {
                    serverSimReturnToLobby(sim);
                } else {
                    (void)serverSimCheckAutoClose(sim);
                    serverSimRemovePlayer(sim, LR_HUMAN);
                }
            }
            threadsReleaseMutex();
            if (fail == NULL && !lobby) serverInstanceTick(sim);
            threadsWaitForMutex();
            slot = fail == NULL ? lr_slot_of(sim, "Lost") : -1;
            if (fail == NULL && slot < 0) {
                fail = "setup: the bot did not come back";
            } else if (fail == NULL &&
                       strcmp(lr_role(sim, (BYTE)slot), want) != 0) {
                fail = "the bot came back with the scenario's orders in "
                       "place of the table it was added with";
            }
            /* The next plain game. */
            if (fail == NULL) {
                if (lobby) {
                    serverSimStartGame(sim);
                } else {
                    botManagerOnGameStart(sim);
                }
                if (strcmp(lr_role(sim, (BYTE)slot), want) != 0) {
                    fail = "the next game gave the bot that came back the "
                           "scenario's orders";
                }
            }
            threadsReleaseMutex();
            serverSimDestroy(sim);
            ut_brain_stub_arm(false);
        }
    }
    if (fail != NULL) UT_FAIL("%s", fail);
    return 0;
}
