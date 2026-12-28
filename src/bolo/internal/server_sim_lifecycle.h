/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef BOLO_INTERNAL_SERVER_SIM_LIFECYCLE_H
#define BOLO_INTERNAL_SERVER_SIM_LIFECYCLE_H

#include "server_sim.h"
#include "../../server/server_lifecycle.h"  /* ServerInstanceConfig */

/* Lobby/round lifecycle transitions. Callers: the all-ready
 * detector and the countdown, dedicated server admin /start,
 * headless --cmd-stdin scripted ops, gamefront SP host.
 *
 * serverSimStartGameInPlace starts a round on the world as it stands,
 * with no countdown and no world reset. No game path calls it; unit
 * tests use it to start a round on a world they have set up by hand,
 * which serverSimStartGame's reset would reload. */
void serverSimStartGameInPlace(ServerSim *sim);
void serverSimStartGame(ServerSim *sim);
void serverSimEnterLobby(ServerSim *sim);
void serverSimReturnToLobby(ServerSim *sim);
void serverSimEnterGameOver(ServerSim *sim);

/* The round's result, for WinBolo.net (server/game_over). Defined in
 * server_sim_result.c.
 *
 * serverSimRoundStaysBegin starts the round's list of stays with a stay for
 * every seat that is taken; both round starts call it once the state reads
 * running. serverSimRoundStayOpen adds one for a seat taken during the round
 * and serverSimRoundStayClose ends the seat's stay when its player leaves,
 * before the seat's name and team are cleared. Neither does anything outside
 * a running round or for a seat with no stay to act on.
 *
 * serverSimRoundStayKeepKey copies the WinBolo.net key a seat holds into its
 * stay. The server calls it just before winboloNetClientLeaveGame, which
 * empties the seat's key.
 *
 * serverSimBuildGameResult fills out with the result of the round the sim
 * is in or has just ended, for the reason given (a RETURN_REASON_* value).
 * It reads the alliances, the teams, who owns what and the scenario's
 * scores as they stand, so it is called before any of them is reset.
 *
 * serverSimReportGameOver builds the result and hands it to WinBolo.net,
 * once per round: a second call for the same round does nothing, and nor
 * does a call with no round running or just ended. The game-over edge
 * calls it; the endings that never reach that edge (an empty server
 * resetting or rotating, the server closing) call it themselves. */
struct WbnGameResult;
void serverSimRoundStaysBegin(ServerSim *sim);
void serverSimRoundStayOpen(ServerSim *sim, BYTE playerNum);
void serverSimRoundStayClose(ServerSim *sim, BYTE playerNum, bool wasBot);
void serverSimRoundStayKeepKey(ServerSim *sim, BYTE playerNum);
bool serverSimBuildGameResult(ServerSim *sim, uint8_t reason,
                              struct WbnGameResult *out);
void serverSimReportGameOver(ServerSim *sim, uint8_t reason);
void serverSimLobbyCheckAllReady(ServerSim *sim);

/* The lobby template, applied by the engine. Defined in
 * server_sim_scenario.c; called from the three points a lobby is built or
 * rebuilt. The sim owns all of this — none of it calls back into whoever
 * read the scenario off disk.
 *
 * ReconcileLobby is the softer one a returning round gets: it keeps what the
 * host did between rounds, cuts a team back to maxBots, and returns the
 * seats a script fielded to being held. ClearSeats is the first half of
 * serverSimScenarioSeatLobby on its own. OnMapChanged tells whoever owns the
 * scenario about the new map and then seats what they leave behind, where
 * that is a different template from the one the lobby was seated from; a
 * template that did not change leaves every bot where it is.
 *
 * serverSimScenarioSeatLobby and serverSimScenarioApplyLobbyRules are on
 * server_sim.h instead: a process booting onto a scripted map makes both
 * calls itself, and the dedicated server, the headless runner and the
 * desktop host see only the public header. */
void serverSimScenarioClearSeats(ServerSim *sim);
void serverSimScenarioReconcileLobby(ServerSim *sim);
void serverSimScenarioOnMapChanged(ServerSim *sim, const char *mapPath);

/* A map commit: OnMapChanged, told that in a lobby the map is the host's
 * newest choice (serverSimScenarioMapIsNewer). Where the new map's own
 * script is a scenario and it loads, it plays in place of any scenario
 * picked before it, and those picks come off the list; mods stay. A
 * cancelled preview goes through OnMapChanged instead, because putting the
 * old map back is not a new choice. */
void serverSimScenarioOnMapCommitted(ServerSim *sim, const char *mapPath);

/* Whether the map at mapPath has a script beside it, asked through whatever
 * the process registered with serverSimSetScenarioMapScripted. False with
 * nothing registered, which is what a build carrying no scenario library
 * answers for every map. */
bool serverSimScenarioMapIsScripted(const ServerSim *sim, const char *mapPath);

/* The pair a preview and its cancel use. SeatCounts reads the template seats
 * each team holds into out[], indexed by team id and MAX_TANKS long, and
 * answers false without writing when no template is attached. TrimSeatsTo
 * takes each of the template's teams back down to the matching count, the
 * way ReconcileLobby cuts one back to maxBots; a team below its count is
 * left alone, because this never seats upward. */
bool serverSimScenarioSeatCounts(const ServerSim *sim, BYTE *out);
void serverSimScenarioTrimSeatsTo(ServerSim *sim, const BYTE *counts);

/* Per-slot lobby state setter. Driven by UDP PACKET_LOBBY_READY handlers
 * and by client_net.c's local-transport branches. */
void serverSimSetReady(ServerSim *sim, BYTE playerNum, bool ready);

/* Per-slot reserved-start write. Stores idx (1-based map start, or 0xFF
 * for none) in lobbyPlayers[slot].startIdx with no clustering or
 * publish — the CMD_LOBBY_CLAIM_START dispatcher arm validates the
 * index and republishes the affected slots itself. */
void serverSimSetLobbyStartIdx(ServerSim *sim, BYTE slot, BYTE idx);

/* Per-slot team assignment. Writes lobbyPlayers[playerNum].teamNumber,
 * rebakes the alliance graph so any same-team pairs become allies, then
 * re-clusters the slot's reserved start to the new team (the slot's own
 * current start stays a candidate; no-op outside lobby state). All three
 * complete before the call returns. Drivers: UDP PACKET_LOBBY_TEAM_SET /
 * PACKET_LOBBY_ADD_BOT handlers, the SP-host local-transport branch
 * of clientSimNetSendTeamSet, the headless cmd-stdin CMD_OP_SET_TEAM
 * handler. Loop callers use serverSimSetTeamBatch instead — see that
 * declaration. */
void serverSimSetTeam(ServerSim *sim, BYTE playerNum, BYTE teamNumber);

/* Same write as serverSimSetTeam but skips the alliance rebake; the
 * caller must follow up with serverSimReapplyTeamAlliances when its
 * batch of set calls is done. Suitable for loop callers where the
 * O(N²) rebake would otherwise run on every iteration: balance apply,
 * the bg_game lobby-background animation, the servermain CLI bot
 * setup, and the braintest setup loop. */
void serverSimSetTeamBatch(ServerSim *sim, BYTE playerNum, BYTE teamNumber);

/* viewPlayer — which player perspective the sim renders from.
 * Set at startup from cfg->viewPlayer; mutated transiently by the
 * bg_game camera-perspective override (per-file T2 grant). */
void serverSimSetViewPlayer(ServerSim *sim, BYTE playerNum);

/* In-memory analogue of serverSimReloadMap: loads the supplied
 * compressed map blob directly instead of reading from a file. The
 * caller-supplied mapName is used as the display name (no basename
 * or suffix stripping). Same return contract, same side effects as
 * serverSimReloadMap. Driven by the UDP MAP_UPLOAD_DONE handler and
 * the SP-host local-transport branch of
 * clientSimNetSendLobbyMapUploadBytes. */
bool serverSimReloadCompressedInMemory(ServerSim *sim,
                                       const uint8_t *bytes, int len,
                                       const char *mapName);

/* Startup-time config setters. Applied by serverInstanceStartup from
 * ServerInstanceConfig fields. The Ranked / AutoLockOnGameStart /
 * BotAiType variants are also mutated by serverSimApplyLobbySetting
 * (LST_RANKED / LST_AUTO_LOCK_ON_GAME / LST_AI_POLICY). */
void serverSimSetHasPassword(ServerSim *sim, bool hasPassword);
void serverSimSetPassword(ServerSim *sim, const char *pw, size_t len);
const char *serverSimGetPassword(const ServerSim *sim);
void serverSimSetBotBrainPath(ServerSim *sim, const char *path);
void serverSimSetOpenHost(ServerSim *sim, bool v);
/* serverSimSetHostSlot — set the lobby host slot and publish the lobby
 * settings. Publish-only: unlike serverSimSetOpenHost it does NOT
 * auto-unready players. */
void serverSimSetHostSlot(ServerSim *sim, BYTE slot);
void serverSimSetServerLocks(ServerSim *sim, uint32_t locks);
void serverSimSetLobbyEnabled(ServerSim *sim, bool enabled);
void serverSimSetBotAiType(ServerSim *sim, aiType ai);
void serverSimSetAutoLockOnGameStart(ServerSim *sim, bool v);
void serverSimSetRanked(ServerSim *sim, bool v);
/* Whether the host lets logged-out web players (guests) join. Startup
 * only: no lobby setting changes it. The server only reports it to
 * WinBolo.net, which applies it when it issues join codes. */
void serverSimSetAllowGuests(ServerSim *sim, bool v);

/* Apply ServerInstanceConfig's cfg-driven setter cluster onto sim.
 * Called by serverInstanceStartup (production) and
 * braintest_lifecycle_stub.c (BrainTest's minimal alternative).
 * Covers every cfg field that isn't transport / WBN / tracker / NAT
 * setup — those are gated on cfg->acceptRemoteClients and stay in
 * serverInstanceStartup. */
void serverSimApplyInstanceConfig(ServerSim *sim,
                                  const ServerInstanceConfig *cfg);

/* Runtime lobby-state toggles. Mutated only by their in-process
 * packet handlers and lifecycle code. */
void serverSimSetAllowNewPlayers(ServerSim *sim, bool v);
void serverSimSetBalanceBroadcastNeeded(ServerSim *sim, bool needed);
void serverSimSetBalanceRequestInFlight(ServerSim *sim, bool inFlight);
void serverSimSetBalanceIncludeBots(ServerSim *sim, bool includeBots);

/* Mutable lobby accessors. Callers: UDP PACKET_LOBBY_* handlers and
 * client_net.c's local-transport branches. */
TeamMetadata    *serverSimGetTeamMetaMut(ServerSim *sim, BYTE teamId);
LobbyBotConfig  *serverSimGetBotConfigMut(ServerSim *sim, BYTE slot);
LobbyPlayer     *serverSimGetLobbyPlayerMut(ServerSim *sim, BYTE n);

/* Adds again the bots that left a game because the server's own Bot Host
 * child was lost for it (botManagerLoseBot), once each, through the normal
 * add: the same name, brain, init table, team, mode, difficulty and
 * personality, in the same seat when it is free, else in the first free
 * one. A bot with no free seat, whose name another player or bot has now,
 * or that cannot be added stays out, with one log line. The
 * list is forgotten after. Called where the next game begins: the return
 * to the lobby (after the reset and the scenario's seats), the empty
 * reset, and a no-lobby map rotation (before botManagerOnGameStart). */
void serverSimReAddLostBots(ServerSim *sim);

/* Server-side map I/O root. Returns the operator-configured -mapdir
 * path when set, otherwise the built-in "data/maps". Callers: the
 * server's directory enumerate/search functions and the
 * PACKET_LOBBY_SET_MAP / PACKET_LOBBY_MAP_USE_LOCAL path resolvers in
 * transport_udp_server.c. The returned pointer has no trailing slash;
 * concatenate with "/<rel>". */
const char *serverSimGetMapDirRoot(const ServerSim *sim);

/* serverSimSetScenarioDir / serverSimGetScenarioDir: moved to
 * public/server_sim.h — unlike the map root, a desktop host sets this one
 * from its own preferences, and a GUI translation unit sees public/ only. */

/* Absolute directory backing the virtual "Uploads/" folder for
 * PERSIST-policy uploads. Pass NULL or "" to leave it unset (uploads then
 * resolve under "<mapDirRoot>/Uploads"). The enumerate/search/read resolvers
 * redirect the "Uploads"/"Uploads/<name>" prefix here when set. */
void serverSimSetUploadPersistDir(ServerSim *sim, const char *dir);

/* Auto-unready on meaningful lobby change. Called after each apply
 * from PACKET_LOBBY_* handlers and client_net.c local-transport
 * branches. */
void lobbyAutoUnreadyOnChange(ServerSim *sim);

/* Apply the LST_* setting cluster shared by PACKET_LOBBY_SET_SETTING
 * (UDP) and the SP-host local-transport branch of
 * clientSimNetSendLobbySetting. Caller validates lock-bit / authority
 * gates; on success this publishes CTRL_LOBBY_SETTINGS and clears
 * humans' ready state before returning true. Returns false on
 * malformed payload, out-of-range value, or cross-setting invariant
 * rejection (e.g. ranked forbids gameOpen / non-aiNone / autoLock
 * off, or the map's scenario fixes the value).
 *
 * The Result form is that same call saying why it refused, so the
 * sender can be told: CMD_REJECT_SCENARIO for one of the three the
 * attached scenario fixes — the game type, ranked, and the AI policy
 * that runs no bots — and CMD_REJECT_INVALID for everything else. The
 * command dispatcher calls that one; the bool is the same answer with
 * the reason dropped. */
CmdResult serverSimApplyLobbySettingResult(ServerSim *sim,
                                           uint8_t lst,
                                           const uint8_t *value, size_t len);
bool serverSimApplyLobbySetting(ServerSim *sim,
                                uint8_t lst,
                                const uint8_t *value, size_t len);

/* serverSimSetBotConfig lives on public/server_sim.h — the SP-host GUI
 * (gamefront.c) writes a bot's difficulty through it before creating the
 * bot, and the GUI only sees public/. */

/* Apply a team-metadata change atomically — write color, naming pool
 * (with the in-use-pool rewrite when another team owns the requested
 * pool), start side (a value outside the START_SIDE_* range is stored
 * as START_SIDE_ANY), and name, publish CTRL_LOBBY_TEAM_META, and clear
 * humans' ready state. Callers (UDP PACKET_LOBBY_TEAM_META handler,
 * SP-host clientSimNetSendLobbyTeamMeta) just hand over the validated
 * payload. nameLen 0 leaves the team's name empty. */
void serverSimSetTeamMeta(ServerSim *sim, BYTE teamId,
                           uint8_t color, uint8_t namingPool,
                           uint8_t startSide,
                           const uint8_t *name, uint8_t nameLen);

/* Give a team a bot naming pool that no other in-use team holds, and
 * return the pool the team then has. choice selects one of the free
 * pools (choice modulo the number of free pools), so a caller passes a
 * random number to get a random free pool. Only the themed pools are
 * offered (lobbyBotPoolThemedCount: every themed pool, or only the ones
 * -botnames named by label), never the generated "Numbered Bots" pool;
 * when every themed pool is held, the team shares one. The
 * write goes through
 * serverSimSetTeamMeta with the team's own colour, side and name, so
 * clients get the pool in CTRL_LOBBY_TEAM_META; a team not in use yet is
 * marked in use with the default colour and "Team N" name. An in-use
 * team that already has the selected pool is not written. Caller: the dedicated
 * server's -bots start-up, which names each team's bots from the
 * returned pool. Returns 0 for team 0 or an out-of-range team. */
uint8_t serverSimPickTeamNamingPool(ServerSim *sim, BYTE teamId, uint32_t choice);

/* Size of one name in serverSimDrawStartBotNames' output. */
#define SERVER_START_BOT_NAME_LEN 64

/* Names for the dedicated server's -bots start bots, written to
 * names[0..numBots-1] (numBots is clamped to MAX_TANKS). botTeam[i] is
 * bot i's team (serverSimStartBotTeams). Each team with bots gets its
 * pool from serverSimPickTeamNamingPool, so the pool is a themed one
 * that no other team holds where one is free, and is stored on the team;
 * bots on no team share one random themed pool. Names are unique across
 * all the bots. A team whose pool runs out of names gets "<label> N"
 * (lobbyBotPoolPick). The draws are wrapped in a bolo_rand save/restore,
 * so the game's random stream for a given -seed is not changed. */
void serverSimDrawStartBotNames(ServerSim *sim, int numBots,
                                const int *botTeam,
                                char names[][SERVER_START_BOT_NAME_LEN]);

/* The team each of the dedicated server's -bots start bots goes on,
 * written to botTeam[0..numBots-1] (numBots is clamped to MAX_TANKS).
 * The inputs are the parsed command-line values. allyTeam is the
 * -allybots team (0 = none). teamSizes[0..numTeamSizes-1] are the
 * -teams a,b,c block sizes. numTeams is the -teams N count. Rules:
 * every bot starts on allyTeam; with block sizes, the first
 * teamSizes[0] bots go on team 1, the next teamSizes[1] on team 2, and
 * the bots past the listed total keep allyTeam; else with numTeams >= 2
 * bot i goes on team (i % numTeams) + 1. A team number of MAX_TANKS or
 * more becomes team 1, as serverSimSetTeamBatch does. The start-up
 * code uses this one table both to name the bots and to place them on
 * their teams. Uses no ServerSim and draws no random numbers. */
void serverSimStartBotTeams(int numBots, int allyTeam,
                            const int *teamSizes, int numTeamSizes,
                            int numTeams, int *botTeam);

/* The seat each of the dedicated server's -bots start bots takes: the
 * first numBots seats nobody holds, in order, written to botSeat. A seat
 * a scenario holds for a bot that is not on the field yet is not free,
 * though an add would accept it. Returns how many bots found a seat. */
int serverSimStartBotSeats(const ServerSim *sim, int numBots, BYTE *botSeat);

/* Whether the dedicated server looks for a default brain file at start-up.
 * brainGiven is whether -brain named one, aiAllowed whether -ai is
 * anything but "no", numBots the -bots count after it is clamped. True
 * when no brain was given and either the AI policy lets the lobby add bots
 * or -bots asks for some. Changes no setting: -bots does not turn -ai on. */
bool serverSimStartWantsDefaultBrain(bool brainGiven, bool aiAllowed,
                                     int numBots);

/* Clear a team's metadata back to zero (in_use=0, color=0, pool=0,
 * empty name), publish CTRL_LOBBY_TEAM_META, and clear humans' ready
 * state. Callers (UDP PACKET_LOBBY_TEAM_CLEAR handler, SP-host
 * clientSimNetSendLobbyTeamClear). */
void serverSimClearTeamMeta(ServerSim *sim, BYTE teamId);

/* The lobby and round steps of the server's tick that a game with no
 * remote clients still needs. Defined in server_sim_lifecycle_local.c.
 * serverInstanceTick calls each at its point in the tick, between the
 * network work around it, and the browser client's local tick calls the
 * same functions. None takes a lock: the caller's lock covers them.
 *
 * BotTick runs the bots for a running round, before the sim tick.
 * OnGameOver is the running -> game-over edge (resolve, the game-over
 * publishes, the round stats). PublishBalanceProposal sends a finished
 * team-balance proposal after a non-running sim tick. OnGameStart is the
 * countdown -> running edge (the running publish, the bots' game start,
 * the alliance re-assert). CountdownTick publishes the seconds left once a
 * second during the countdown. OnReturnToLobby is the game-over -> lobby
 * edge (brain list and announces, lobby settings, every slot, the pending
 * win message). LobbySlotHeartbeat republishes the connected slots every
 * 250th tick of the caller's tickCount in the lobby or countdown. */
void serverSimLocalBotTick(ServerSim *sim);
void serverSimLocalOnGameOver(ServerSim *sim);
void serverSimLocalPublishBalanceProposal(ServerSim *sim);
void serverSimLocalOnGameStart(ServerSim *sim);
void serverSimLocalCountdownTick(ServerSim *sim);
void serverSimLocalOnReturnToLobby(ServerSim *sim);
void serverSimLocalLobbySlotHeartbeat(ServerSim *sim, uint32_t tickCount);

/* The one sequence that runs the steps above around a sim tick, so the
 * dedicated server's tick and the browser client's local tick cannot drift
 * apart on the order or the conditions. Defined in
 * server_sim_lifecycle_local.c.
 *
 * In the running state: BotTick, the sim tick, and on the running ->
 * game-over edge the beforeGameOver hook and then OnGameOver. While the game
 * is paused, serverSimPausedGameFrame in place of BotTick and the sim tick,
 * and the same game-over edge when a passed vote's countdown ends in it. In
 * every other state: the sim tick, PublishBalanceProposal, then on the countdown
 * -> running edge the beforeGameStart hook and OnGameStart (or CountdownTick
 * while the countdown goes on), on the game-over -> lobby edge the
 * beforeReturnToLobby hook and OnReturnToLobby, then LobbySlotHeartbeat and
 * the queued bot-config publishes while in the lobby or countdown.
 *
 * The hooks are the network server's work that has to sit between two of
 * those steps: the transport queue reset before the RUNNING publish, the
 * WinBolo.net session rotation before the lobby republish, the brain
 * recording's end before the game-over resolve. hooks may be NULL, and so
 * may any hook in it. Work that follows the sequence (a map rotation after
 * game over, a snapshot after game start) keys off the returned edge.
 *
 * tickCount is the caller's tick counter for the heartbeat. outSimMs, when
 * not NULL, takes the wall-clock milliseconds the sim tick itself took.
 * Takes no lock: the caller's lock covers it. */
typedef enum {
  serverLocalEdgeNone,
  serverLocalEdgeGameOver,       /* running -> game over this tick */
  serverLocalEdgeGameStart,      /* countdown -> running this tick */
  serverLocalEdgeReturnToLobby   /* game over -> lobby this tick */
} ServerLocalEdge;

typedef struct ServerSimLocalTickHooks {
  void *ctx;
  void (*beforeGameOver)(ServerSim *sim, void *ctx);
  void (*beforeGameStart)(ServerSim *sim, void *ctx);
  void (*beforeReturnToLobby)(ServerSim *sim, void *ctx);
} ServerSimLocalTickHooks;

ServerLocalEdge serverSimLocalTick(ServerSim *sim, uint32_t tickCount,
                                   const ServerSimLocalTickHooks *hooks,
                                   double *outSimMs);

/* The steps of serverSimLocalTick for the bot pause and the game pause
 * (server_sim_pause.c, server_sim_tick.c; the pause API is in
 * server_sim.h). */
/* Once a frame, from serverSimLocalTick, in every state: counts the frames
 * that the pause seconds are measured in, with -pausewhenempty decides
 * whether the game waits for a human player, and runs a player's pause: its
 * time limit, its countdown and the cooldown after it. */
void serverSimPauseFrame(ServerSim *sim);
/* A new game, from serverSimResetGameWorld: clears every player's count of
 * pauses and the cooldown, and ends a player's pause that is on at once,
 * with no countdown. */
void serverSimPauseResetGame(ServerSim *sim);
/* A game that ends while it is paused, from serverSimPausedGameFrame just
 * before it enters game over: ends a player's pause that is on at once, with
 * no countdown, as serverSimPauseResetGame does, so the log_Resume is in the
 * recording before the game-over events close it and clients are told the
 * pause is off. The counts and the cooldown are left to
 * serverSimPauseResetGame. A manual pause is not touched. */
void serverSimPauseEndForGameOver(ServerSim *sim);
/* From serverSimRemovePlayer, before the seat is cleared: sets this slot's
 * count of pauses to 0, so the next player in the slot has every pause, and
 * when the leaving player has a pause on whose countdown has not started,
 * the countdown starts at once. */
void serverSimPauseNotePlayerLeft(ServerSim *sim, BYTE slot);
/* A running frame of a paused game, in place of the bot tick and
 * serverSimTick: clears the frame's event buffers and takes every queued
 * input off without running it, so the tanks stay still and nothing builds
 * up for the resume. It also runs the in-game votes and the return-to-lobby
 * countdown of a passed vote, which may move the state to game over; the
 * caller then runs the game-over edge as it does after a running tick. */
void serverSimPausedGameFrame(ServerSim *sim);

#endif
