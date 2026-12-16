/*
 * Stub implementations of frontend / WinBoloNet / DNS / dialog
 * callbacks for the WinBoloUnitTests binary. Same surface as
 * braintest_frontend.c minus the threads stubs — the unit-test
 * binary links threads_static so cross-thread tests actually
 * serialise on a recursive SDL mutex.
 */

#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>
#include <lua.h>
#include <lauxlib.h>
#include "global.h"
#include "client_sim.h"
#include "client_sim_internal.h"  /* clientSimGetBoundServerSim — the brain stub */
#include "frontend.h"
#include "server_sim.h"
#include "../../src/winbolonet/winbolonet_server.h"
#include "../../src/winbolonet/winbolonet_core.h"  /* WINBOLO_NET_EVENT_* */
#include "../../src/winbolonet/winbolonetthread.h" /* WbnResultHandler,
                                                    WBN_JOB_REGISTER,
                                                    WBN_JOB_VERIFY */
#include "luabrainshandler.h"
#include "lang_message.h"
#include "nat_portmap.h"
#include "test_harness.h"  /* ut_sound_* — the played-sound recorder below */

bool isInMenu = FALSE;

/* Localized-string accessors live in src/gui/sdl3/lang.c, which we
 * don't link (it pulls SDL3-IO + INI parsing). bolo TUs sprinkle
 * langGetText / langGetTextFmt into message-formatting paths
 * (brain_data.c, client_sim.c, players.c, etc.). Return a fixed
 * placeholder so anything that actually reaches a message render in
 * the tests sees a non-NULL string rather than crashing. */
char       *langGetText(langid id);
const char *langGetTextFmt(langid id, const MessageArgs *args);

static char s_lang_placeholder[] = "?";

char *langGetText(langid id) {
  (void)id;
  return s_lang_placeholder;
}

const char *langGetTextFmt(langid id, const MessageArgs *args) {
  (void)id; (void)args;
  return s_lang_placeholder;
}

/* bot_manager.c (linked from bolo_static) references these five
 * Lua-brain entry points. None are reachable at runtime because the
 * unit tests never call serverSimBotPoolInit / serverSimAddBot, so
 * link-time stubs are sufficient — and they let us avoid pulling
 * luabrainshandler.c (and its clientmutex.c / gamefront.c / lang.c
 * dependency closure) into the test binary. */
/* The create stub doubles as a fixture brain. It refuses by default, which
 * is what every test that never meant to build a bot wants and what the
 * unit binary did before it could be armed. A test that drives a bot all
 * the way through botManagerAddBot arms it, and it then reports success and
 * writes down what its bot was made with: the init table, which is the last
 * thing the sim does with that table before a real brain VM would read it,
 * and the team the slot held at that moment, which is the team the add had
 * already picked the slot's lobby start from. */
static bool     s_brainStubArmed = false;
static ScnTable s_brainStubInit[MAX_TANKS];
static bool     s_brainStubMade[MAX_TANKS];
static BYTE     s_brainStubTeam[MAX_TANKS];
/* How many brains each slot has been asked for, and how many have been
 * destroyed in all. s_brainStubMade answers whether a slot ever had one,
 * which cannot tell a seat fielded once from a seat fielded, taken off the
 * field and fielded again — the count can. The destroys are a total rather
 * than per slot because luaBrainInstanceDestroy is handed an instance and no
 * player number, so there is nothing to file them under. */
static int      s_brainStubCreates[MAX_TANKS];
static int      s_brainStubDestroys;
/* Opt-in: hand each instance a real, bare lua_State. The cheap stub leaves
 * the instance zeroed, so bot_manager skips every brain-facing path — which
 * is what nearly every case wants and is why this is off by default. A case
 * that has to watch what the sim writes INTO a brain needs a state to write
 * into, and this is the smallest one that will do: no libraries, nothing
 * loaded, so a tick is still the stub's no-op. */
static bool     s_brainStubLua = false;
/* Opt-in: a tick reports success, so a bot is not counted as crashing and
 * kicked after 100 ticks. For a case that runs bots for many ticks. */
static bool     s_brainStubTickOk = false;

void ut_brain_stub_arm(bool succeed) {
  s_brainStubArmed = succeed;
  s_brainStubLua   = false;
  s_brainStubTickOk = false;
  memset(s_brainStubInit, 0, sizeof(s_brainStubInit));
  memset(s_brainStubMade, 0, sizeof(s_brainStubMade));
  memset(s_brainStubTeam, 0, sizeof(s_brainStubTeam));
  memset(s_brainStubCreates, 0, sizeof(s_brainStubCreates));
  s_brainStubDestroys = 0;
}

int ut_brain_stub_team(int player_num) {
  if (player_num < 0 || player_num >= MAX_TANKS) return 0;
  return (int)s_brainStubTeam[player_num];
}

bool ut_brain_stub_made(int player_num) {
  if (player_num < 0 || player_num >= MAX_TANKS) return false;
  return s_brainStubMade[player_num];
}

const ScnTable *ut_brain_stub_init(int player_num) {
  if (player_num < 0 || player_num >= MAX_TANKS) return NULL;
  if (!s_brainStubMade[player_num]) return NULL;
  return &s_brainStubInit[player_num];
}

int ut_brain_stub_creates(int player_num) {
  if (player_num < 0 || player_num >= MAX_TANKS) return 0;
  return s_brainStubCreates[player_num];
}

int ut_brain_stub_destroys(void) {
  return s_brainStubDestroys;
}

void ut_brain_stub_lua(bool withState) {
  s_brainStubLua = withState;
}

void ut_brain_stub_tick_ok(bool ok) {
  s_brainStubTickOk = ok;
}

bool luaBrainInstanceCreate(LuaBrainInstance *inst, const char *path,
                            const char *name, struct ClientSim *cs,
                            aiType aiMode, bool debug_mode,
                            int player_num, const ScnTable *init) {
  (void)path; (void)name; (void)aiMode; (void)debug_mode;
  if (!s_brainStubArmed) {
    (void)cs; (void)player_num; (void)init;
    return false;
  }
  /* Zeroed the way the real create leaves an instance it is about to fill:
   * bot_manager reads L, pathfinder and worldsim straight after this and
   * skips each one when it is NULL. */
  memset(inst, 0, sizeof(*inst));
  if (s_brainStubLua) {
    inst->L = luaL_newstate();
    inst->running = (inst->L != NULL);
  }
  if (player_num >= 0 && player_num < MAX_TANKS) {
    struct ServerSim *sim = cs ? clientSimGetBoundServerSim(cs) : NULL;
    s_brainStubMade[player_num] = true;
    s_brainStubCreates[player_num]++;
    if (init != NULL) {
      s_brainStubInit[player_num] = *init;
    } else {
      memset(&s_brainStubInit[player_num], 0, sizeof(s_brainStubInit[0]));
    }
    /* The team on the slot as the brain is made. serverSimAddBot has
     * already run by this point in the add, so this is the team it wrote
     * and picked the slot's lobby start from — a caller that sets the team
     * after the add records 0 here. */
    if (sim != NULL) {
      const LobbyPlayer *lp = serverSimGetLobbyPlayer(sim, (BYTE)player_num);
      s_brainStubTeam[player_num] = lp ? lp->teamNumber : 0;
    }
  }
  return true;
}

bool luaBrainInstanceTick(LuaBrainInstance *inst) {
  (void)inst;
  return s_brainStubTickOk;
}

/* Counted whether or not a brain was ever made for the instance.
 * botTearDownRunner calls this for every runner it takes down, and the count
 * is of the work the teardown asks for. */
void luaBrainInstanceDestroy(LuaBrainInstance *inst) {
  if (inst != NULL && inst->L != NULL) {
    lua_close(inst->L);
    inst->L = NULL;
    inst->running = false;
  }
  s_brainStubDestroys++;
}

/* Lua seeding (ec47fa43 / 73ba4e7a): the bot manager forwards -brain-lua-seed
 * here; nothing in the unit suite runs a Lua brain. */
void luaBrainSeedRandom(LuaBrainInstance *inst, long seed) {
  (void)inst; (void)seed;
}

void luaBrainSetDefaultRandomSeed(long seed) {
  (void)seed;
}

void luaBrainSetTickInputs(LuaBrainInstance *inst,
                           double lastThinkMs,
                           double targetMs,
                           bool   wasKilled,
                           int    tierOverride,
                           int    hostTier) {
  (void)inst; (void)lastThinkMs; (void)targetMs; (void)wasKilled; (void)tierOverride;
  (void)hostTier;
}

bool luaBrainGetHostTierCfg(LuaBrainInstance *inst, double out[6]) {
  (void)inst; (void)out;
  return false;
}

void luaBrainSetDeadline(LuaBrainInstance *inst, double deadlineUs,
                         double lastRetUs, double lastPostUs) {
  (void)inst; (void)deadlineUs; (void)lastRetUs; (void)lastPostUs;
}

void luaBrainSetGap(LuaBrainInstance *inst, const LuaBrainGap *g) {
  (void)inst; (void)g;
}

void luaBrainInstanceSetDebugMode(LuaBrainInstance *inst, bool enabled) {
  (void)inst; (void)enabled;
}

/* A per-bot BRAIN_INIT_ARG is staged through this before serverSimCreateBot
 * (servermain.c and braintest_main.c both do it). luabrainshandler.c is a
 * GUI-side file that the test binary does not link, so the symbol has to
 * resolve here even though no test spawns a bot with an init arg. */
void luaBrainsSetNextInitArg(const char *arg);
void luaBrainsSetNextInitArg(const char *arg) {
  (void)arg;
}

/* bot_manager reads the staged arg back so it can APPEND its
 * "difficulty=<word>" token instead of clobbering a -bot-init suffix.
 * Nothing is staged in the test binary, so this reports the empty string —
 * the same answer the real one gives an unstaged create. */
const char *luaBrainsPeekNextInitArg(void);
const char *luaBrainsPeekNextInitArg(void) {
  return "";
}

/* bot_manager.c seeds a freshly created brain's tick counter from the engine
 * tick through this, the same way it stages the init arg above. No test
 * creates a bot brain, so the symbol only has to resolve. */
void luaBrainsSetNextStartEngineTick(unsigned int tick);
void luaBrainsSetNextStartEngineTick(unsigned int tick) {
  (void)tick;
}

/* udp_server_botrec.c reads which brain-debug parts are on, to tell the
 * Bot Hosts what to record. The tests run no brains: all parts are on, the
 * default of the real one. */
void luaBrainsGetDebugParts(int *print2_on, int *pool_on, int *viz_on,
                            int *jsonl_on);
void luaBrainsGetDebugParts(int *print2_on, int *pool_on, int *viz_on,
                            int *jsonl_on) {
  if (print2_on) *print2_on = 1;
  if (pool_on)   *pool_on   = 1;
  if (viz_on)    *viz_on    = 1;
  if (jsonl_on)  *jsonl_on  = 1;
}

/* client_sim.c::netProcessedDnsLookup pairs clientMutexWaitFor with
 * clientMutexRelease around a player-location write. The tests never
 * exercise the DNS-lookup completion path, but the symbols still need
 * to resolve at link time. Stubbed empty rather than linking
 * src/gui/sdl3/clientmutex.c (which would also drag the SDL3 GUI's
 * gamefront/lang dependency closure). */
bool clientMutexCreate(void)        { return TRUE; }
void clientMutexDestroy(void)       {}
void clientMutexWaitFor(void)       {}
bool clientMutexTryWaitFor(void)    { return TRUE; }
void clientMutexRelease(void)       {}

void frontEndUpdateTankStatusBars(ClientSim *cs, BYTE shells, BYTE mines, BYTE armour, BYTE trees) {
  (void)cs; (void)shells; (void)mines; (void)armour; (void)trees;
}

void frontEndUpdateBaseStatusBars(ClientSim *cs, BYTE shells, BYTE mines, BYTE armour) {
  (void)cs; (void)shells; (void)mines; (void)armour;
}

/* What frontEndPlaySound was handed, so a test can assert which variant of a
   sound the client played and at what gains. Bounded: once the array is full,
   further sounds are neither stored nor counted. */
#define UT_SOUND_MAX 64
static int s_ut_sounds[UT_SOUND_MAX];
static int s_ut_sound_gain_l[UT_SOUND_MAX];
static int s_ut_sound_gain_r[UT_SOUND_MAX];
static int s_ut_sound_count;

void ut_sound_reset(void) {
  s_ut_sound_count = 0;
}

int ut_sound_count(void) {
  return s_ut_sound_count;
}

int ut_sound_get(int index) {
  if (index < 0 || index >= s_ut_sound_count) {
    return -1;
  }
  return s_ut_sounds[index];
}

int ut_sound_get_gain_left(int index) {
  if (index < 0 || index >= s_ut_sound_count) {
    return -1;
  }
  return s_ut_sound_gain_l[index];
}

int ut_sound_get_gain_right(int index) {
  if (index < 0 || index >= s_ut_sound_count) {
    return -1;
  }
  return s_ut_sound_gain_r[index];
}

void frontEndPlaySoundPan(ClientSim *cs, sndEffects value,
                          uint16_t gainL, uint16_t gainR) {
  (void)cs;
  if (s_ut_sound_count < UT_SOUND_MAX) {
    s_ut_sounds[s_ut_sound_count] = (int)value;
    s_ut_sound_gain_l[s_ut_sound_count] = (int)gainL;
    s_ut_sound_gain_r[s_ut_sound_count] = (int)gainR;
    s_ut_sound_count++;
  }
}

void frontEndPlaySound(ClientSim *cs, sndEffects value) {
  frontEndPlaySoundPan(cs, value, SOUND_GAIN_UNITY, SOUND_GAIN_UNITY);
}

void frontEndDrawMainScreen(ClientSim *cs, screen *value, screenMines *mineView, screenTanks *tks,
                            screenGunsight *gs, screenBullets *sBullet, screenLgm *lgms,
                            int32_t srtDelay, bool isPillView,
                            int edgeX, int edgeY) {
  (void)cs; (void)value; (void)mineView; (void)tks; (void)gs; (void)sBullet;
  (void)lgms; (void)srtDelay; (void)isPillView;
  (void)edgeX; (void)edgeY;
}

void frontEndStatusPillbox(ClientSim *cs, BYTE pillNum, pillAlliance pb) {
  (void)cs; (void)pillNum; (void)pb;
}

/* What frontEndStatusTank was last handed. playersSetPlayer works out the
   status tile for a join or a rename itself and hands it straight to the front
   end, so this is the only place a test can read the answer it came to. The
   player number is the 1-based one the call takes; -1 until the first call. */
static int s_ut_statusTankPlayer   = -1;
static int s_ut_statusTankAlliance = -1;

int ut_status_tank_last_player(void) {
  return s_ut_statusTankPlayer;
}

int ut_status_tank_last_alliance(void) {
  return s_ut_statusTankAlliance;
}

void frontEndStatusTank(ClientSim *cs, BYTE tankNum, tankAlliance ts) {
  (void)cs;
  s_ut_statusTankPlayer   = (int)tankNum;
  s_ut_statusTankAlliance = (int)ts;
}

void frontEndStatusBase(ClientSim *cs, BYTE baseNum, baseAlliance bs) {
  (void)cs; (void)baseNum; (void)bs;
}

/* The two newswire lines frontEndMessages was last handed, so a test can read
   what the front end was told to show. Empty until the first call. Sized well
   past MESSAGE_LINE_BYTES (68 cells of up to 4 bytes each). */
static char s_ut_messagesTop[512]    = "";
static char s_ut_messagesBottom[512] = "";

const char *ut_messages_last_top(void) {
  return s_ut_messagesTop;
}

const char *ut_messages_last_bottom(void) {
  return s_ut_messagesBottom;
}

void frontEndMessages(ClientSim *cs, char *top, char *bottom) {
  (void)cs;
  SDL_strlcpy(s_ut_messagesTop, top ? top : "", sizeof(s_ut_messagesTop));
  SDL_strlcpy(s_ut_messagesBottom, bottom ? bottom : "",
              sizeof(s_ut_messagesBottom));
}

void frontEndKillsDeaths(ClientSim *cs, int kills, int deaths) {
  (void)cs; (void)kills; (void)deaths;
}

void frontEndManStatus(ClientSim *cs, bool isDead, TURNTYPE angle) {
  (void)cs; (void)isDead; (void)angle;
}

void frontEndManClear(ClientSim *cs) {
  (void)cs;
}

void frontEndGameOver(ClientSim *cs) {
  (void)cs;
}

void frontEndClearPlayer(struct ClientSim *cs, playerNumbers value) {
  (void)cs; (void)value;
}

void frontEndSetPlayer(ClientSim *cs, playerNumbers value, char *str, const char *countryCode, uint16_t ping, uint8_t clientType, uint8_t clientFlags) {
  (void)cs; (void)value; (void)str; (void)countryCode; (void)ping; (void)clientType; (void)clientFlags;
}

void frontEndUpdatePlayerPing(struct ClientSim *cs, playerNumbers value, uint16_t ping) {
  (void)cs; (void)value; (void)ping;
}

void frontEndUpdatePlayerFlags(struct ClientSim *cs, playerNumbers value, uint8_t clientType, uint8_t clientFlags) {
  (void)cs; (void)value; (void)clientType; (void)clientFlags;
}

void frontEndDrawDownload(ClientSim *cs, bool justBlack) {
  (void)cs; (void)justBlack;
}

void frontEndDrawReturningToLobby(ClientSim *cs) {
  (void)cs;
}

void frontEndAudioReturningToLobby(bool active) {
  (void)active;
}

void frontEndSetPlayerCheckState(struct ClientSim *cs, playerNumbers value, bool isChecked) {
  (void)cs; (void)value; (void)isChecked;
}

void frontEndApplyLocalTankPrefs(struct ClientSim *cs) { (void)cs; }

void frontEndSetActiveClientSim(struct ClientSim *cs) {
  (void)cs;
}

void frontEndEnableRequestAllyMenu(bool enabled) {
  (void)enabled;
}

void frontEndEnableLeaveAllyMenu(bool enabled) {
  (void)enabled;
}

void frontEndShowGunsight(ClientSim *cs, bool isShown) {
  (void)cs; (void)isShown;
}

void frontEndRedrawAll(ClientSim *cs) {
  (void)cs;
}


void windowRedrawAll(ClientSim *cs) {
  (void)cs;
}

bool windowShowAllianceRequest(void) {
  return FALSE;
}

void windowAllowPlayerNameChange(bool allow) {
  (void)allow;
}

bool soundSetup(void) {
  return TRUE;
}

void soundCleanup(void) {
}

void soundPlayEffect(sndEffects value) {
  (void)value;
}

void soundKeepalive(bool on) {
  (void)on;
}

bool soundIsPlayingEffect(sndEffects value) {
  (void)value;
  return FALSE;
}

void gameFrontReloadSkins(void) {
}

void gameFrontShutdownServer(void) {
}

void *dialogAllianceCreate(void) {
  return NULL;
}

void dialogAllianceDestroy(void *dlg) {
  (void)dlg;
}

void dialogAllianceSetName(char *playerName, BYTE playerNum) {
  (void)playerName; (void)playerNum;
}

void moveMousePointer(updateType value) {
  (void)value;
}

bool dnsLookupsCreate(ClientSim *cs) { (void)cs; return TRUE; }
void dnsLookupsDestroy(void) {}
void dnsLookupsAddRequest(char *ip, void *func) { (void)ip; (void)func; }
void netRemovePlayer(BYTE playerNum) { (void)playerNum; }
void netRequestStartPosition(void) {}
void netErrorOccured(void) {}

/* Test-controllable gamepad state for input_source.c, which the unit-test
 * target links. Defaults match a run with no controller attached;
 * test_input_source.c flips them to drive the auto-slowdown assist. */
bool gamepadStubConnected = FALSE;
bool gamepadStubActivity = FALSE;
bool inputGamepadRealControllerConnected(void) { return gamepadStubConnected; }
bool inputGamepadActivityDetected(void) { return gamepadStubActivity; }

/* Test-controllable WBN state. Defaults match a WBN-off run so every
 * other test is unaffected; the session-rotation test flips
 * wbnStubRunning on and watches wbnStubLobbyUpdateCalls to prove the
 * next round's map is never reported on the old server_key. */
bool wbnStubRunning = FALSE;
int  wbnStubLobbyUpdateCalls = 0;

/* winboloNetSendLock spy: the auto-lock-on-game-start tests watch these to
 * prove the lock state is reported to WinBolo.net (and with which value). */
int  wbnStubSendLockCalls = 0;
bool wbnStubLastLockReported = FALSE;

/* winbolonetAddEvent WIN spy: the game-over resolve tests watch these to
 * prove which side a finished round credited with the win (and that a
 * round nobody won credits nobody). Only WINBOLO_NET_EVENT_WIN is
 * recorded; every other event type stays unobserved as before. */
int      wbnStubWinEventCalls = 0;
uint16_t wbnStubWinEventMask  = 0;   /* bit i = a win credited to slot i */

/* winbolonetAddEvent TANK_KILL spy: the tank-arm tests watch these to prove a
 * scripted kill is reported the way any other kill is, and with which slots. */
int  wbnStubKillEventCalls = 0;
BYTE wbnStubLastKiller = 0xFF;
BYTE wbnStubLastKilled = 0xFF;

/* winbolonetAddEvent LGM_LOST / LGM_KILL spies: the builder-arm tests watch
 * these to prove a scripted builder death is reported the way an explosion's
 * is, and that a death nobody caused credits nobody with the kill. */
int  wbnStubLgmLostCalls = 0;
BYTE wbnStubLastLgmLost = 0xFF;
int  wbnStubLgmKillCalls = 0;
BYTE wbnStubLastLgmKiller = 0xFF;
BYTE wbnStubLastLgmKilled = 0xFF;

/* The per-slot WinBolo.net keys the real winbolonet_core owns. Empty until a
 * verify is accepted, which only winbolonetApplyVerifyResult below does, so
 * every case that never settles a verify reads exactly as it did: no key, and
 * winboloNetIsPlayerParticipant FALSE. */
char wbnStubPlayerKey[MAX_TANKS][WINBOLONET_KEY_LEN];

/* winbolonetAddEvent PLAYER_JOIN spy: the reauth cases watch these to prove
 * a verified re-authentication emits the deferred join exactly once, and for
 * which slot.
 *
 * wbnStubLastJoinKey is the slot's key AT PUBLISH TIME, which is what says
 * whether the join announced an account or an unidentified player: the real
 * winbolonetAddEvent reads winboloNetPlayerKey[playerA] when it is called and
 * winbolonetServerUpdate leaves player_a out when that key is empty. Empty
 * here means the join went out un-keyed. */
int      wbnStubJoinEventCalls = 0;
uint16_t wbnStubJoinEventMask  = 0;   /* bit i = a join emitted for slot i */
char     wbnStubLastJoinKey[WINBOLONET_KEY_LEN] = "";

bool winbolonetIsRunning(void) { return wbnStubRunning; }
void winbolonetDestroy(bool isServer) { (void)isServer; }
void winbolonetAddEvent(BYTE eventType, bool isServer, BYTE playerA, BYTE playerB, bool aIsBot, bool bIsBot) {
  (void)isServer; (void)aIsBot; (void)bIsBot;
  if (eventType == WINBOLO_NET_EVENT_WIN) {
    wbnStubWinEventCalls++;
    if (playerA < MAX_TANKS) {
      wbnStubWinEventMask |= (uint16_t)(1u << playerA);
    }
  } else if (eventType == WINBOLO_NET_EVENT_TANK_KILL) {
    wbnStubKillEventCalls++;
    wbnStubLastKiller = playerA;
    wbnStubLastKilled = playerB;
  } else if (eventType == WINBOLO_NET_EVENT_LGM_LOST) {
    wbnStubLgmLostCalls++;
    wbnStubLastLgmLost = playerA;
  } else if (eventType == WINBOLO_NET_EVENT_LGM_KILL) {
    wbnStubLgmKillCalls++;
    wbnStubLastLgmKiller = playerA;
    wbnStubLastLgmKilled = playerB;
  } else if (eventType == WINBOLO_NET_EVENT_PLAYER_JOIN) {
    wbnStubJoinEventCalls++;
    wbnStubLastJoinKey[0] = '\0';
    if (playerA < MAX_TANKS) {
      wbnStubJoinEventMask |= (uint16_t)(1u << playerA);
      SDL_strlcpy(wbnStubLastJoinKey, wbnStubPlayerKey[playerA],
                  WINBOLONET_KEY_LEN);
    }
  }
}
/* The session key the server is holding. Empty unless a test sets one, which
 * keeps every case that never looks at it reading exactly as it did. The
 * round-transition case needs a non-empty one: transportUdpServerSendWbnRekey
 * drops the broadcast when the server has no key. */
char wbnStubServerKey[WINBOLONET_KEY_LEN] = "";

void winboloNetGetServerKey(char *keyBuff) {
  if (keyBuff) {
    /* Fill the whole field. logStart writes all 32 bytes of it into the
     * header, so bytes left unset would differ from round to round. */
    SDL_memset(keyBuff, 0, WINBOLONET_KEY_LEN);
    SDL_strlcpy(keyBuff, wbnStubServerKey, WINBOLONET_KEY_LEN);
  }
}
/* winboloNetClientLeaveGame spy: the web reauth cases watch these to prove a
 * leave is posted for a slot that holds a key, and under which key. The real
 * one posts client/leave only when the slot has a key, and reads it when it
 * is called, so wbnStubLeaveCalls counts keyed leaves only and
 * wbnStubLastLeaveKey is the key at that moment. */
int  wbnStubLeaveCalls = 0;
char wbnStubLastLeaveKey[WINBOLONET_KEY_LEN] = "";

void winboloNetClientLeaveGame(BYTE playerNum, BYTE numPlayers, BYTE freeBases, BYTE freePills) {
  (void)numPlayers; (void)freeBases; (void)freePills;
  if (playerNum < MAX_TANKS && wbnStubPlayerKey[playerNum][0] != '\0') {
    wbnStubLeaveCalls++;
    SDL_strlcpy(wbnStubLastLeaveKey, wbnStubPlayerKey[playerNum],
                WINBOLONET_KEY_LEN);
    /* The real one empties the slot's key once the leave is queued. */
    wbnStubPlayerKey[playerNum][0] = '\0';
  }
}
void winboloNetSendLock(bool isLocked) {
  wbnStubSendLockCalls++;
  wbnStubLastLockReported = isLocked;
}
bool winboloNetIsPlayerParticipant(BYTE playerNum) {
  if (playerNum >= MAX_TANKS) return FALSE;
  return wbnStubPlayerKey[playerNum][0] != '\0' ? TRUE : FALSE;
}
/* The real one answers "" with WinBolo.net off; here the keys are whatever a
 * test put in wbnStubPlayerKey, so a case can give a seat a key without
 * settling a verify. */
void winboloNetGetPlayerKey(BYTE playerNum, char *keyBuff) {
  if (keyBuff == NULL) return;
  keyBuff[0] = '\0';
  if (playerNum >= MAX_TANKS) return;
  SDL_strlcpy(keyBuff, wbnStubPlayerKey[playerNum], WINBOLONET_KEY_LEN);
}

/* winbolonetServerSetGameOver spy: the round-result cases read the last
 * result the sim handed over and count the calls. The real one holds the
 * result until the session's quit and each quit posts it first; here
 * wbnStubGameOverHeld is that held state, and the two quits below record a
 * "game_over" job ahead of their "quit" when it is set, so a lifecycle case
 * reads the order the real module sends in. */
int           wbnStubGameOverCalls = 0;
bool          wbnStubGameOverHeld = FALSE;
WbnGameResult wbnStubLastGameOver;

static uint32_t wbnStubRecordJob(const char *what);

void winbolonetServerSetGameOver(const WbnGameResult *result) {
  if (wbnStubRunning != TRUE || result == NULL) return;
  wbnStubGameOverCalls++;
  wbnStubGameOverHeld = TRUE;
  wbnStubLastGameOver = *result;
}

static void wbnStubSendHeldGameOver(void) {
  if (wbnStubGameOverHeld == TRUE) {
    wbnStubGameOverHeld = FALSE;
    wbnStubRecordJob("game_over");
  }
}
bool winboloNetVerifyClientKey(const char *playerKey, const char *playerName,
                               BYTE playerNum, char *errorMsg,
                               bool *hasSteam, bool *isSupporter) {
  (void)playerKey; (void)playerName; (void)playerNum; (void)errorMsg;
  if (hasSteam)    *hasSteam    = FALSE;
  if (isSupporter) *isSupporter = FALSE;
  return FALSE;
}
bool winboloNetVerifyJoinCode(const char *joinCode, char *playerNameOut,
                              bool *isLoggedInOut, char *countryOut,
                              int *userIdOut, char *playerKeyOut,
                              bool *isSupporterOut,
                              char *errorMsg) {
  (void)joinCode;
  if (playerKeyOut)  playerKeyOut[0]  = '\0';
  if (isSupporterOut) *isSupporterOut = FALSE;
  if (playerNameOut) playerNameOut[0] = '\0';
  if (isLoggedInOut) *isLoggedInOut   = FALSE;
  if (countryOut)    countryOut[0]    = '\0';
  if (userIdOut)    *userIdOut        = -1;
  if (errorMsg)      errorMsg[0]      = '\0';
  return FALSE;
}
bool winboloNetVerifySpectatorKey(const char *spectatorKey, const char *playerName,
                                  char *errorMsg, bool *isLoggedIn) {
  (void)spectatorKey; (void)playerName;
  if (errorMsg)    errorMsg[0]  = '\0';
  if (isLoggedIn) *isLoggedIn   = FALSE;
  return FALSE;
}
void winboloNetSpectatorLeaveGame(const char *spectatorKey) {
  (void)spectatorKey;
}

bool winbolonetClientJoinSession(const char *apiToken, const char *serverKey,
                                 char *playerKeyOut, char *errorMsg) {
  (void)apiToken; (void)serverKey;
  if (playerKeyOut) playerKeyOut[0] = '\0';
  if (errorMsg)     errorMsg[0]     = '\0';
  return FALSE;
}
bool winbolonetClientJoinSpectatorSession(const char *apiToken, const char *serverKey,
                                          const char *playerName, char *spectatorKeyOut,
                                          char *errorMsg) {
  (void)apiToken; (void)serverKey; (void)playerName;
  if (spectatorKeyOut) spectatorKeyOut[0] = '\0';
  if (errorMsg)        errorMsg[0]        = '\0';
  return FALSE;
}

bool winbolonetServerRequestBalance(uint8_t totalPlayers, uint8_t teamSize,
                                     const uint8_t *botSlots, uint8_t numBotSlots,
                                     BalanceProposal *outProposal) {
  (void)totalPlayers; (void)teamSize;
  (void)botSlots; (void)numBotSlots;
  (void)outProposal;
  return FALSE;
}

void winbolonetSendMapChange(char *mapName, BYTE numBases, BYTE numPills, BYTE freeBases, BYTE freePills) {
  (void)mapName; (void)numBases; (void)numPills; (void)freeBases; (void)freePills;
}

/* winbolonetSetLobbyInfo spy: the lobby-info fill tests read the last struct
 * the sim handed over. */
WbnLobbyInfo wbnStubLastLobbyInfo;

void winbolonetSetLobbyInfo(const WbnLobbyInfo *info) {
  if (info != NULL) wbnStubLastLobbyInfo = *info;
}

void winbolonetSendLobbyUpdate(void) { wbnStubLobbyUpdateCalls++; }

/* Stubbed because server_lifecycle.c references these but they live
 * outside server_static (per-target client networking dependencies:
 * winbolonet.c with its libcurl + tweetnacl chain, nat_portmap.c with
 * libplum). acceptRemoteClients=false makes the call paths unreachable
 * at test runtime. */

bool winbolonetCreateServer(char *mapName, unsigned short port, BYTE gameType, BYTE ai,
                            bool mines, bool password, BYTE numBases, BYTE numPills,
                            BYTE freeBases, BYTE freePills, BYTE numPlayers) {
  (void)mapName; (void)port; (void)gameType; (void)ai; (void)mines; (void)password;
  (void)numBases; (void)numPills; (void)freeBases; (void)freePills; (void)numPlayers;
  return FALSE;
}

/* ── Round-transition queue spy (test_round_transition_tick.c) ──────────
 * The lifecycle queues server/quit, the round-log upload and
 * server/register for the WinBolo.net worker instead of posting them, and
 * picks the register's reply up later through winbolonetThreadDrainResults.
 * These record what was queued and in what order, and hold the reply until
 * a test releases it. */
#define WBN_STUB_MAX_JOBS 8
int      wbnStubJobCount = 0;
char     wbnStubJobs[WBN_STUB_MAX_JOBS][16];
uint32_t wbnStubRegisterJobId = 0;
bool     wbnStubRegisterResultReady = FALSE;
int      wbnStubRegisterResultStatus = 200;
int      wbnStubApplyRegisterCalls = 0;
bool     wbnStubApplyRegisterOk = TRUE;

static uint32_t wbnStubNextJobId = 1;

static uint32_t wbnStubRecordJob(const char *what) {
  if (wbnStubJobCount >= 0 && wbnStubJobCount < WBN_STUB_MAX_JOBS) {
    SDL_strlcpy(wbnStubJobs[wbnStubJobCount], what,
                sizeof(wbnStubJobs[wbnStubJobCount]));
  }
  wbnStubJobCount++;
  return wbnStubNextJobId++;
}

/* The synchronous pair the lifecycle falls back to when the worker refuses
 * the rotation (serverLifecycleQueueRotation). Both record themselves in
 * the same job list as the queued forms, so a test reads one order for
 * either path. */
int  wbnStubEndSessionCalls = 0;
int  wbnStubBeginSessionCalls = 0;
bool wbnStubBeginSessionOk = FALSE;
bool wbnStubWorkerRefuses = FALSE;

void winbolonetEndSession(uint32_t drainMaxMs) {
  (void)drainMaxMs;
  wbnStubEndSessionCalls++;
  wbnStubSendHeldGameOver();
  wbnStubRecordJob("quit");
}

bool winbolonetQueueEndSession(void) {
  if (wbnStubWorkerRefuses == TRUE) {
    /* What the real call answers with no worker: nothing queued, and the
     * caller sends the rotation itself. */
    return FALSE;
  }
  wbnStubSendHeldGameOver();
  wbnStubRecordJob("quit");
  return TRUE;
}

uint32_t winbolonetQueueBeginSession(char *mapName, unsigned short port,
                                     BYTE gameType, BYTE ai, bool mines,
                                     bool password, BYTE numBases,
                                     BYTE numPills, BYTE freeBases,
                                     BYTE freePills, BYTE numPlayers) {
  (void)mapName; (void)port; (void)gameType; (void)ai; (void)mines;
  (void)password; (void)numBases; (void)numPills; (void)freeBases;
  (void)freePills; (void)numPlayers;
  if (wbnStubWorkerRefuses == TRUE) {
    wbnStubRegisterJobId = 0;
    return 0;
  }
  wbnStubRegisterJobId = wbnStubRecordJob("register");
  return wbnStubRegisterJobId;
}

bool winbolonetApplyRegisterResult(int status, const char *response) {
  (void)status; (void)response;
  wbnStubApplyRegisterCalls++;
  return wbnStubApplyRegisterOk;
}

/* server/announce spy (test_round_transition_tick.c): counts the calls the
 * lifecycle makes after a register has succeeded. */
int wbnStubAnnounceCalls = 0;

void winbolonetServerAnnounce(void) {
  wbnStubAnnounceCalls++;
}

/* ── client/verify queue spy (test_reauth_result.c) ─────────────────────
 * The reauth path queues client/verify for the worker and stamps the slot
 * from udpServerApplyReauthResult when the reply lands. These record the
 * enqueue, hold the reply until a test releases it, and decide what the
 * reply says.
 *
 * wbnStubVerifyOk defaults FALSE, which is what winboloNetVerifyClientKey
 * has always answered here, so a case that never sets it sees the failure
 * arm exactly as before. */
int      wbnStubVerifyQueueCalls = 0;
uint32_t wbnStubVerifyJobId = 0;
char     wbnStubVerifyLastKey[96] = "";   /* >= WBN_JOIN_KEY_WIRE_LEN */
char     wbnStubVerifyLastName[96] = "";  /* >= PACKET_MAX_PLAYER_NAME */
bool     wbnStubVerifyResultReady = FALSE;
int      wbnStubVerifyResultStatus = 200;
int      wbnStubApplyVerifyCalls = 0;
bool     wbnStubVerifyOk = FALSE;
bool     wbnStubVerifyHasSteam = FALSE;
bool     wbnStubVerifySupporter = FALSE;

uint32_t winbolonetQueueVerifyClientKey(const char *playerKey,
                                        const char *playerName) {
  wbnStubVerifyQueueCalls++;
  SDL_strlcpy(wbnStubVerifyLastKey, playerKey ? playerKey : "",
              sizeof(wbnStubVerifyLastKey));
  SDL_strlcpy(wbnStubVerifyLastName, playerName ? playerName : "",
              sizeof(wbnStubVerifyLastName));
  wbnStubVerifyJobId = wbnStubNextJobId++;
  return wbnStubVerifyJobId;
}

bool winbolonetApplyVerifyResult(int status, const char *response,
                                 const char *playerKey, BYTE playerNum,
                                 char *errorMsg, bool *hasSteam,
                                 bool *isSupporter) {
  (void)status; (void)response;
  wbnStubApplyVerifyCalls++;
  if (errorMsg)    errorMsg[0]  = '\0';
  if (hasSteam)    *hasSteam    = wbnStubVerifyHasSteam;
  if (isSupporter) *isSupporter = wbnStubVerifySupporter;
  if (wbnStubVerifyOk != TRUE) {
    if (errorMsg) SDL_strlcpy(errorMsg, "stub verify refused", 256);
    return FALSE;
  }
  /* The real apply writes the slot's key here, on the draining thread. */
  if (playerNum < MAX_TANKS) {
    SDL_strlcpy(wbnStubPlayerKey[playerNum], playerKey ? playerKey : "",
                WINBOLONET_KEY_LEN);
  }
  return TRUE;
}

/* The real one stores the key of a player that WinBolo.net accepted before
 * the seat (the locked game's sign-in check), as the apply above does. */
void winbolonetSetPlayerKey(BYTE playerNum, const char *playerKey) {
  if (playerNum < MAX_TANKS) {
    SDL_strlcpy(wbnStubPlayerKey[playerNum], playerKey ? playerKey : "",
                WINBOLONET_KEY_LEN);
  }
}

uint32_t winbolonetThreadAddUpload(const char *fileName, const char *key) {
  uint32_t id;
  (void)fileName; (void)key;
  /* Recorded either way: the queued upload and the one the dedicated log
   * posts itself when this is refused are the same step of the rotation,
   * and a test reads the order, not which thread sent it. */
  id = wbnStubRecordJob("upload");
  if (wbnStubWorkerRefuses == TRUE) {
    return 0;
  }
  return id;
}

/* ── client/verify_join_code queue spy (test_reauth_result.c) ───────────
 * A web slot's reauth presents a join_code and takes the read-only
 * verify_join_code route, queued for the worker like the key route and
 * placed by the same handler. Shares wbnStubVerifyJobId and the verify
 * result-ready flag, so the drain below delivers either kind.
 *
 * wbnStubJoinCodeOk defaults FALSE, which is what winboloNetVerifyJoinCode
 * has always answered here. wbnStubJoinCodePlayerKey is the player_key the
 * reply carries, empty for a reply without one. */
int      wbnStubJoinCodeQueueCalls = 0;
char     wbnStubJoinCodeLast[128] = "";
int      wbnStubApplyJoinCodeCalls = 0;
bool     wbnStubJoinCodeOk = FALSE;
bool     wbnStubJoinCodeLoggedIn = FALSE;
char     wbnStubJoinCodeName[PACKET_MAX_PLAYER_NAME] = "";
char     wbnStubJoinCodeCountry[3] = "";
char     wbnStubJoinCodePlayerKey[WINBOLONET_KEY_LEN] = "";
bool     wbnStubJoinCodeSupporter = FALSE;

uint32_t winbolonetQueueVerifyJoinCode(const char *joinCode) {
  wbnStubJoinCodeQueueCalls++;
  SDL_strlcpy(wbnStubJoinCodeLast, joinCode ? joinCode : "",
              sizeof(wbnStubJoinCodeLast));
  wbnStubVerifyJobId = wbnStubNextJobId++;
  return wbnStubVerifyJobId;
}

bool winbolonetApplyVerifyJoinCodeResult(int status, const char *response,
                                         char *playerNameOut,
                                         bool *isLoggedInOut,
                                         char *countryOut, int *userIdOut,
                                         char *playerKeyOut,
                                         bool *isSupporterOut,
                                         char *errorMsg) {
  (void)status; (void)response;
  wbnStubApplyJoinCodeCalls++;
  if (playerKeyOut)  playerKeyOut[0]  = '\0';
  if (isSupporterOut) *isSupporterOut = FALSE;
  if (playerNameOut) playerNameOut[0] = '\0';
  if (isLoggedInOut) *isLoggedInOut   = FALSE;
  if (countryOut)    countryOut[0]    = '\0';
  if (userIdOut)    *userIdOut        = -1;
  if (errorMsg)      errorMsg[0]      = '\0';
  if (wbnStubJoinCodeOk != TRUE) {
    if (errorMsg) SDL_strlcpy(errorMsg, "stub join code refused", 256);
    return FALSE;
  }
  if (playerNameOut) {
    SDL_strlcpy(playerNameOut, wbnStubJoinCodeName, PACKET_MAX_PLAYER_NAME);
  }
  if (isLoggedInOut) *isLoggedInOut = wbnStubJoinCodeLoggedIn;
  if (countryOut)    SDL_strlcpy(countryOut, wbnStubJoinCodeCountry, 3);
  if (userIdOut)    *userIdOut = 4242;
  if (playerKeyOut) {
    SDL_strlcpy(playerKeyOut, wbnStubJoinCodePlayerKey, WINBOLONET_KEY_LEN);
  }
  if (isSupporterOut) *isSupporterOut = wbnStubJoinCodeSupporter;
  return TRUE;
}

void winbolonetThreadDrainResults(WbnResultHandler handler, void *ctx) {
  if (handler == NULL) {
    return;
  }
  if (wbnStubRegisterResultReady == TRUE) {
    wbnStubRegisterResultReady = FALSE;
    handler(wbnStubRegisterJobId, WBN_JOB_REGISTER, wbnStubRegisterResultStatus,
            "{}", ctx);
  }
  if (wbnStubVerifyResultReady == TRUE) {
    wbnStubVerifyResultReady = FALSE;
    handler(wbnStubVerifyJobId, WBN_JOB_VERIFY, wbnStubVerifyResultStatus,
            "{}", ctx);
  }
}

bool winbolonetBeginSession(char *mapName, unsigned short port, BYTE gameType, BYTE ai,
                            bool mines, bool password, BYTE numBases, BYTE numPills,
                            BYTE freeBases, BYTE freePills, BYTE numPlayers) {
  (void)mapName; (void)port; (void)gameType; (void)ai; (void)mines; (void)password;
  (void)numBases; (void)numPills; (void)freeBases; (void)freePills; (void)numPlayers;
  wbnStubBeginSessionCalls++;
  wbnStubRecordJob("register");
  return wbnStubBeginSessionOk;
}

void winbolonetSendLobbyStatus(bool inLobby) { (void)inLobby; }

void winbolonetServerUpdate(BYTE numPlayers, BYTE numFreeBases, BYTE numFreePills, bool sendNow) {
  (void)numPlayers; (void)numFreeBases; (void)numFreePills; (void)sendNow;
}

void natPortMapRequest(unsigned short internalPort, NatPortMap *out) {
  if (out) {
    memset(out, 0, sizeof(*out));
    out->internalPort = internalPort;
  }
}

void natPortMapRelease(NatPortMap *map)       { (void)map; }
void natPortMapRenewIfNeeded(NatPortMap *map) { (void)map; }

/* The cloud-prefs transport lives in http.c (libcurl + tweetnacl). The
 * test links wbn_prefs_sync.c standalone, whose wbnPrefsSyncOnce references
 * these two symbols; stubbing them here keeps http.o (and curl) out of the
 * link. wbnPrefsSyncOnce itself is never exercised by the unit tests — only
 * the pure helpers (wbnPrefsBuildPutBody, the parsers, the decision) are. */
int wbn_prefs_get(const char *bearerToken, char **response_out) {
  (void)bearerToken;
  if (response_out) *response_out = NULL;
  return -1;
}

int wbn_prefs_put(const char *bearerToken, const char *json_body,
                  char **response_out) {
  (void)bearerToken; (void)json_body;
  if (response_out) *response_out = NULL;
  return -1;
}

/* The public game-list transport lives in http.c; stubbed here to keep curl
 * out of the link. Every request is refused. The path of the last one is
 * kept so a test can read the request wbnFetchServerList made; empty until
 * the first call. */
static char s_ut_getPublicPath[256] = "";

const char *ut_wbn_get_public_last_path(void) {
  return s_ut_getPublicPath;
}

/* The cancel flag the last of the two was handed: NULL from the plain form,
 * which takes none. */
static volatile int *s_ut_getPublicCancelFlag = NULL;

volatile int *ut_wbn_get_public_last_cancel_flag(void) {
  return s_ut_getPublicCancelFlag;
}

int wbn_api_get_public(const char *path, char **response_out) {
  SDL_strlcpy(s_ut_getPublicPath, path ? path : "", sizeof(s_ut_getPublicPath));
  s_ut_getPublicCancelFlag = NULL;
  if (response_out) *response_out = NULL;
  return -1;
}

/* The form wbnFetchServerList calls. A request whose flag is already set
 * is given up on (-2), as the real transport does before it sends. */
int wbn_api_get_public_cancellable(const char *path, char **response_out,
                                   volatile int *cancel_flag,
                                   int *retry_after_out) {
  SDL_strlcpy(s_ut_getPublicPath, path ? path : "", sizeof(s_ut_getPublicPath));
  s_ut_getPublicCancelFlag = cancel_flag;
  if (response_out) *response_out = NULL;
  if (retry_after_out) *retry_after_out = -1;
  return (cancel_flag != NULL && *cancel_flag) ? -2 : -1;
}

/* POST transport lives in http.c; stubbed to keep curl out of the link.
 * It answers with whatever test_wbn_map.c put in these two, and with a
 * transport failure (-1, no body) when left alone. */
int         g_stubWbnApiPostCode = -1;
const char *g_stubWbnApiPostBody = NULL;
int wbn_api_post(const char *endpoint, const char *json_body, char **response_out) {
  (void)endpoint; (void)json_body;
  if (response_out) {
    *response_out = NULL;
    if (g_stubWbnApiPostBody != NULL) {
      size_t n = strlen(g_stubWbnApiPostBody) + 1;
      *response_out = malloc(n);
      if (*response_out != NULL) memcpy(*response_out, g_stubWbnApiPostBody, n);
    }
  }
  return g_stubWbnApiPostCode;
}

/* GET transport lives in http.c; stubbed to keep curl out of the link. The
 * wbn_news worker routes through a test seam (wbn_news_set_api_get_for_test),
 * so test_wbn_news_fetch never calls this — it is only the link-time default
 * the seam's function pointer is initialised to. */
int wbn_api_get(const char *path, char **response_out) {
  (void)path;
  if (response_out) *response_out = NULL;
  return -1;
}
