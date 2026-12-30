/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * server_sim_internal.h
 *
 * Implementation-only header for the ServerSim type.
 * Files that include this header see the full struct
 * definition and may access its fields directly.
 *
 * Outside src/server/server_sim.c,
 * src/server/server_lifecycle.c and the sources under
 * src/server/sim/, callers must include server_sim.h
 * (which exposes only a forward declaration) and use the
 * public accessor/mutator API.
 *********************************************************/
#ifndef SERVER_SIM_INTERNAL_H
#define SERVER_SIM_INTERNAL_H

#include <stddef.h>
#include <time.h>
#include "server_sim.h"
#include "control_event.h"  /* ControlEvent — stored by value in the lobby-chat buffer */
#include "game_sim.h"        /* GameSim layout — used by the sim field below */
#include "position_history.h" /* PosHistory — used by posHistory / lgmPosHistory */
#include "mapgen.h" /* MapGenConfig — embedded by value in randomMapConfig */
#include "brain_list_internal.h" /* BRAIN_LIST_PATH_LEN — brainPaths mirror */
#include "brain_list.h"      /* BRAIN_MODE_KEY_LEN — the remembered bot mode/level keys */
#include "upload_policy.h"  /* UploadPolicy — broadcast in lobby-settings event */
#include "view_policy.h"    /* ViewPolicy / ViewCategory — broadcast in lobby-settings event */
#include "server_voice_mode.h" /* ServerVoiceMode — the voiceMode field below */
#include "bot_manager.h"    /* BotManager — embedded by value below */
#include "round_stats.h"    /* AwardId, AwardResult — computeAwards output */
#include "attribution_track.h" /* AttrSlotIdentity — per-slot identity snapshot */
#include "transport_udp.h"  /* MAX_SPECTATORS — subscriber capacity */
#include "input_packet.h"   /* PING_SPAM_MAX_5S / PING_SPAM_MAX_30S — ping anti-spam caps */
#include "scenario_defs.h"  /* ScenarioPolicy — the vtable pointer below */
#include "scenario_details.h" /* SCN_DETAILS_MAX — the map script's details */
#include "scenario_settings.h" /* SCN_SETTINGS_BLOB_MAX — its settings */
#include "server_text.h"    /* SERVER_NAME_LEN / SERVER_DESC_LEN — the finder text below */

/* PlayerRoundStats, NotableType, NotableEvent and NOTABLE_EVENTS_MAX are the
 * shared accumulator/timeline types, defined in round_stats.h (included above)
 * so the offline log viewer rebuilds them from the same records. */

/* Control-event subscriber capacity: two slots per tank, one for the local
 * host/SP ClientSim, one per possible spectator, and one each for the
 * server's own two observers, the round log (-log) and the scenario host. A
 * bot whose brain runs on a Bot Host holds two subscriptions: the
 * in-process bot keeps its own and the host's bot connection adds a
 * second. Single source of truth for both the subscriber arrays below and
 * every loop bound in server_sim_control.c. */
#define SUBSCRIBER_SERVER_OBSERVERS 2
#define SUBSCRIBER_SLOT_COUNT \
    (2 * MAX_TANKS + 1 + MAX_SPECTATORS + SUBSCRIBER_SERVER_OBSERVERS)

/* Cap on the current-session lobby-chat catch-up buffer (oldest dropped). */
#define LOBBY_CHAT_BUFFER_MAX 200

/* Why a return-to-lobby countdown is running, which decides what the
 * returning lobby is told and who gets credited with the win. NONE also
 * covers a game-over that arrives with no countdown at all — a game-time
 * or tick limit expiring — which reports whatever the base sweep says. */
#define RETURN_REASON_NONE        0
#define RETURN_REASON_MANUAL_VOTE 1
#define RETURN_REASON_SURRENDER   2
#define RETURN_REASON_BASE_WIN    3
#define RETURN_REASON_ABANDONED   4
/* A scenario op ended the round: it brings its own lobby line and credits
 * nobody, so the base sweep neither speaks for it nor wins for it. */
#define RETURN_REASON_SCENARIO    5
/* Endings with no countdown behind them. The returning lobby is told what it
 * is told for NONE; what they add is the reason WinBolo.net is given for the
 * round (serverSimBuildGameResult). A limit sets its reason only when no
 * other is set, so a round a passed vote was already ending stays the
 * vote's. SHUTDOWN is never stored: the server passes it when it closes
 * with a round running. */
#define RETURN_REASON_TIME_LIMIT   6
#define RETURN_REASON_TICK_LIMIT   7
#define RETURN_REASON_SERVER_EMPTY 8
#define RETURN_REASON_SHUTDOWN     9

/* One unbroken spell of one player in one seat during a round. A player who
 * leaves and comes back has two. The round's result names every one, so a
 * player who left before the end is still in it. */
#define ROUND_STAYS_MAX 64       /* WBN_GAME_RESULT_STAYS_MAX */
#define ROUND_STAY_KEY_LEN 33    /* WINBOLONET_KEY_LEN */
#define ROUND_STAY_BRAIN_LEN 64  /* WBN_GAME_RESULT_BRAIN_LEN */
typedef struct {
    bool     open;        /* the player is still in the seat: name, team and
                           * the rest are read from the seat, not from here */
    bool     left;        /* left while the round was running */
    bool     bot;
    bool     hasScore;    /* a scenario had written the seat a score */
    uint8_t  slot;
    uint8_t  team;        /* 0 for none */
    int32_t  score;
    uint32_t joinedTick;  /* sim->tick when the stay began */
    uint32_t leftTick;    /* sim->tick when it ended; read only when left */
    char     name[PLAYER_NAME_LEN];
    char     brain[ROUND_STAY_BRAIN_LEN];     /* bots only */
    char     playerKey[ROUND_STAY_KEY_LEN];   /* the WinBolo.net key the seat
                                               * held when the player left */
} RoundStay;

/* roundLogStartTick before the round's first log entry has been written. Not a
 * plausible tick, so it doubles as the "not latched yet" flag. */
#define ROUND_LOG_START_UNSET     0xFFFFFFFFu

/* THREE SHOTS = GO THERE.
 *
 * Three of one player's shells that run their full range — no pill, tank,
 * base, wall, building or forest in the way — and land on the SAME open
 * square inside a short window are an order to the bots on that player's
 * team: go to that square and hold there.
 *
 * The detector keeps the last three expiry squares per player. SHOT_ORDER_
 * SHOTS is how many make an order, and SHOT_ORDER_WINDOW_TICKS is how long
 * the three have to be FIRED in: ticks count 100 a second (the keys/game
 * half-step alternation), so 200 is the two seconds the design asks for.
 *
 * EVERY TIMING TEST IS ON THE SERVER FIRE TICK, NOT THE LANDING. A shell
 * lands later than it was fired — 104 server ticks later at full range, see
 * shellsAddItem — and three shells fired in a burst can land in a different
 * order than they left the gun when the ranges differ. The server's own
 * tick at the moment the shell was created rides with the shell (shells.h
 * serverFireTick) and the shell-death callback hands it back, so the
 * detector reads the three shots the way the player fired them. The landing
 * square is still what names the place.
 *
 * THE SERVER'S TICK, NOT THE CLIENT'S. A shell also carries the client
 * input tick that fired it (shells.h fireTick), and that number belongs to
 * the client: a player who joined mid-round has a counter starting near
 * zero, so its burst would read as fired a thousand ticks ago and the quiet
 * second after it would already be over; a modified client could send any
 * tick it wanted and order the bots about at will. Bots stamp the server
 * tick, which is why they never showed the fault. Nothing here reads the
 * client's number.
 *
 * The order also has to be DELIBERATE, which is a quiet second either side:
 * nothing of that player's fired in SHOT_ORDER_QUIET_TICKS before the first
 * of the three, and nothing fired in the same stretch after the third. The
 * second half cannot be known when the third shell lands, so the third shot
 * only ARMS the order; the per-tick poll (serverSimShotOrderTick) sends it
 * a quiet second after the third shot left the gun, and any shell fired in
 * between takes the armed order away again — that shot may start a run of
 * its own instead.
 *
 * SHOT_ORDER_FIRE_LOG is how many of a player's recent shells the quiet
 * tests have to look back over. A gun reloads far slower than that, so the
 * log covers both quiet seconds several times over.
 *
 * Constants rather than sim rules: the detector is server-side only, so
 * there is nothing for a client to agree with, and a rule would put a new
 * field on the wire for numbers nobody tunes per round.
 *
 * Ticks are read from the sim alone, never from a clock, so a seeded run
 * fires the order on the same tick every time. */
#define SHOT_ORDER_SHOTS        3
#define SHOT_ORDER_WINDOW_TICKS 200
#define SHOT_ORDER_QUIET_TICKS  100
#define SHOT_ORDER_FIRE_LOG     16

typedef struct {
    /* The last three full-range landings, oldest first. tick[] is the
     * SERVER fire tick of each, which is what the window and the quiet
     * second read. */
    BYTE     mx[SHOT_ORDER_SHOTS];    /* oldest first; [SHOTS-1] is the last */
    BYTE     my[SHOT_ORDER_SHOTS];
    uint32_t tick[SHOT_ORDER_SHOTS];
    uint8_t  count;                   /* filled slots, held at SHOT_ORDER_SHOTS */

    /* Every shell of this player's the server has heard of, by SERVER fire
     * tick — a shell that HIT something counts here, because the player
     * still fired it. This is what the two quiet seconds are read off. */
    uint32_t fire[SHOT_ORDER_FIRE_LOG];
    uint8_t  fireCount;               /* filled slots, held at the cap */
    uint8_t  fireNext;                /* where the next fire tick goes */

    /* The order waiting out its quiet second. armFireTick is the SERVER
     * fire tick of the third shot: the poll sends the order at armFireTick +
     * SHOT_ORDER_QUIET_TICKS and a shell fired before then cancels it. The
     * poll compares it against sim->tick, so both sides are server ticks. */
    bool     armed;
    BYTE     armMx, armMy;
    uint32_t armFireTick;
} ShotOrderRing;

/* The last hit a tank took this life from a tank it is not allied with,
 * which the kill_credit question is handed. Observation only: nothing in
 * the sim reads it, and a death credits nobody new unless a script answers.
 * Zeroed with the three-shot log above, and for the victim at each death. */
typedef struct {
    bool     set;                     /* false: no such hit this life */
    BYTE     by;                      /* the seat whose shell or mine it was */
    uint32_t at;                      /* sim->tick of the hit */
} KillCreditHit;

/* One roster change waiting its turn. A spawn carries the whole payload
 * because the seat, the brain and the init table are all read when it
 * lands rather than when it was asked for; a removal needs only the slot;
 * a new init table carries the table and the seat it is for.
 *
 * A kind rather than the one flag it began as: a third change would be a
 * second flag, and two flags spell a state that is neither. */
typedef enum {
    SCN_ROSTER_SPAWN = 0,
    SCN_ROSTER_REMOVE,
    SCN_ROSTER_BOT_INIT
} ScnRosterQueueKind;

typedef struct {
    ScnRosterQueueKind  kind;
    ScnOpRosterSpawnBot spawn;        /* read for SCN_ROSTER_SPAWN */
    BYTE                removeSlot;   /* read for SCN_ROSTER_REMOVE */
    ScnOpRosterBotInit  botInit;      /* read for SCN_ROSTER_BOT_INIT */
} ScnRosterQueueEntry;

/* The destinations a presentation event can be addressed to, as one flat
 * index: 0 is everyone, 1..MAX_TANKS-1 is that team number, and
 * MAX_TANKS + slot is that 0-based player slot. Thirty-two in all. */
#define SCN_PANEL_TARGETS (2 * MAX_TANKS)

/* One script's last list for one panel and one destination. The three
 * fields ahead of bytes total seven, so the struct is SCN_PANEL_MAX + 7
 * bytes (1024 today, with no tail padding). The sim holds one per panel,
 * destination and script: 1 x 32 x 10 of them, 320 KB, all zeroed when a
 * round's presentation resets. */
typedef struct {
    uint32_t tick;                  /* the sim tick the list was stored at */
    uint16_t len;                   /* bytes of the list, 0 for a cleared panel */
    bool     valid;                 /* a list has been stored for this key */
    uint8_t  bytes[SCN_PANEL_MAX];
} ScnPanelStore;

/* One score row. valid tells a reader a scenario set this row apart from a
 * row that still reads zero because nothing has. */
typedef struct {
    bool    valid;
    int32_t score;
    char    label[16];
} ScnScoreRow;

/* One map marker, as the marker op last placed it. valid is false for an id
 * nothing has placed and for one a clear removed. The fields are the ones
 * the CTRL_SCN_MARKER that placed it carried, destination pair included. */
typedef struct {
    bool    valid;
    uint8_t kind;          /* SCN_MARKER_KIND_SQUARE or _FOLLOW */
    uint8_t x, y;          /* the square, for SCN_MARKER_KIND_SQUARE */
    uint8_t slot;          /* the 0-based slot, for SCN_MARKER_KIND_FOLLOW */
    uint8_t colour;
    uint8_t destTeam;      /* 0 = everyone, else the team */
    uint8_t destPlayer;    /* 0xFF = everyone, else a 0-based slot */
} ScnMarkerRow;

/* One destination's status line, as the status op last set it. valid is
 * false for a destination nothing has set and for one a clear emptied.
 * seq is the write order: 0 for a row never written, else the value of
 * ServerSim.scenarioStatusSeq when the row was last set or cleared. A client
 * keeps the newest line addressed to it, so the store needs the order to
 * know what each seat shows. */
typedef struct {
    bool     valid;
    uint32_t seq;
    uint32_t endsAt;       /* SCN_STATUS_NO_COUNTDOWN for none */
    char     text[PACKET_MAX_CHAT_MESSAGE + 1];
} ScnStatusRow;

struct ServerSim {
    GameSim      sim;    /* MUST be first member */

    /* Tick state */
    uint32_t     tick;
    /* The tick the current round's log segment starts at, latched the first
     * time serverSimLogTick writes while running. Clip times are measured from
     * it: ticks that ran before the log did (the startDelay hold advances the
     * sim without writing an entry) are not part of the round the viewer sees.
     * ROUND_LOG_START_UNSET until that first write, and reset to it whenever
     * tick is. */
    uint32_t     roundLogStartTick;
    /* Both in 20 ms frames, 50 a second (GAME_NUMGAMETICKS_SEC), not in
     * half-steps: the running state takes one off each on the world
     * half-step only, once a frame. gameLength is UNLIMITED_GAME_TIME for a
     * round with no time limit. */
    int32_t      startDelay;
    int32_t      gameLength;
    int32_t      tickLimit;          /* 0 = unlimited; counts running game-ticks */
    int32_t      ticksRun;           /* Running-state tick counter */
    int32_t      gameTickLimit;      /* 0 = unlimited; ends the running game when reached (no loop exit). */
    int32_t      gameTicksRun;       /* Running-state tick counter paired with gameTickLimit; resets each game. */

    /* Periodic state-snapshot hook (-snapjson/-snapinterval in WinBoloDS).
     * snapshotTicks counts exactly the same running half-steps ticksRun
     * does; the callback fires from inside simRunHalfStep every
     * snapshotInterval of them, before the half-step does any work, so the
     * observer sees fully settled state. 0 interval = disabled. */
    void       (*snapshotCb)(ServerSim *sim);
    int32_t      snapshotInterval;
    int32_t      snapshotTicks;

    /* Server state machine */
    ServerState  state;
    bool         lobbyEnabled;       /* false = no-lobby mode (skip lobby, play immediately) */
    LobbyPlayer  lobbyPlayers[MAX_TANKS];

    /* ── Lobby Layout A — auto-ally team metadata + bot configs ────
     * teams[] is presentation: name, color, naming pool — keyed by
     * teamNumber 1..MAX_TANKS-1. teams[0] is reserved for "Unassigned"
     * and never has metadata. Persists across rounds with the rest of
     * the lobby state. */
    TeamMetadata    teams[MAX_TANKS];
    LobbyBotConfig  botConfigs[MAX_TANKS];

    /* The mode and difficulty the host last chose BY HAND for any bot, so
     * the next bot added with Add Bot starts there instead of back at the
     * default. Setting up a lobby means picking a difficulty once and adding
     * five bots, and re-picking it five times is the kind of chore nobody
     * should have to do twice.
     *
     * Written only by serverSimRememberManualBotPick — CMD_LOBBY_BOT_CONFIG,
     * when it changes mode or difficulty — and never by an automatic write
     * (a scenario seed, single player's own add path, the CLI). Otherwise
     * the game's defaults pass for the host's choice: that is how single
     * player's skill guess used to override the Hard that Survival's
     * template names for its horde.
     *
     * Stored as the brain's own KEYS, not the indices that are kept in
     * botConfigs. An index only means something against one manifest: mode
     * 1 is whatever that brain's modes.txt lists second and could be
     * anything at all in another brain, so copying the number onto a bot
     * running a different brain would silently pick the wrong mode. Keys
     * are re-resolved against whatever brain the new bot actually runs, and
     * a key that brain has never heard of is simply dropped.
     *
     * Empty strings mean "nothing chosen yet this lobby session" — bots are
     * added at the ordinary default. The lifetime is one lobby session: the
     * pick is remembered from entering the lobby until the game starts, and
     * is cleared at every NEW lobby, which is exactly three places —
     *   - the server is created (the memset in serverSimCreate),
     *   - the last human leaves the lobby (serverSimResetLobbyToDefaults),
     *   - every return to the lobby after a round, humans remaining or not
     *     (serverSimReturnToLobby).
     * A map change within one lobby session is NOT a new lobby: the pick
     * survives it. Unlike the rest of the lobby state, this does not persist
     * across rounds. */
    char            lastBotModeKey[BRAIN_MODE_KEY_LEN];
    char            lastBotLevelKey[BRAIN_MODE_KEY_LEN];

    /* The same memory again, but PER TEAM, and only the level: the last
     * difficulty a person chose by hand for a seat on a team the attached
     * scenario templates. Indexed by team number, so entry 0 is the seat
     * with no team and is never read.
     *
     * A templated team owns its bots' MODE — the template names it and the
     * host's dropdown may move one seat but never the next Add Bot — so the
     * pair above is the wrong memory for those teams: it would carry the
     * mode across as well, and it would carry a level chosen on the
     * defenders' team onto the horde. Survival is the shape: the horde is
     * the default mode at whatever difficulty a human last set on a HORDE
     * seat, and the defenders are whatever the host picks for themselves.
     *
     * Written by the same one writer as the pair above, cleared in the same
     * three places, and read only by serverSimResolveNewBotConfig, for a
     * team the template names a mode or a difficulty on. */
    char            lastTeamBotLevelKey[MAX_TANKS][BRAIN_MODE_KEY_LEN];

    /* One bit per slot: a CTRL_LOBBY_BOT_CONFIG still to publish. Set by
     * serverSimApplyNewBotDefaults, sent a couple per lobby tick by
     * serverSimFlushBotConfigPublishes, so a scenario seed's ten bots do not
     * add ten events to the burst it already makes in one call stack. */
    uint16_t        botConfigPublishPending;

    /* One bit per slot: a person changed this bot's MODE by hand (the gear
     * popup's Mode dropdown, through CMD_LOBBY_BOT_CONFIG). A seat with the
     * bit keeps its mode when the host changes the game type; a seat without
     * it follows the new type's starting mode (brainModesStartMode). Set only
     * by serverSimMarkBotModeSetByHand, cleared when the seat's player leaves
     * (serverSimRemovePlayer) and when new-bot defaults are applied. */
    uint16_t        botModeSetByHand;

    BotManager      botMgr;  /* per-sim bot manager — initialised by botManagerInitInSim */

    /* The last three expired shells of each player, for the three-shot
     * order above. Zeroed when the sim is built, when a round starts and
     * when a player leaves, so a slot never inherits the shots of whoever
     * sat in it before. */
    ShotOrderRing   shotOrder[MAX_TANKS];

    /* Each seat's last hit from a tank not allied with it, for the
     * kill_credit question. Cleared where shotOrder is and at each death. */
    KillCreditHit   lastEnemyHit[MAX_TANKS];

    /* Per-bot brain selection as an index into brainList. 0xFF means
     * "use the global botBrainPath" (the CLI-configured default). The
     * lobby AiConfig dropdown writes here via
     * PACKET_LOBBY_SET_BOT_BRAIN so different bots in the same lobby
     * can run different brains. */
    uint8_t         botBrainIdx[MAX_TANKS];

    /* Discovered brain codebases under brains/ — sent to clients via
     * PACKET_LOBBY_BRAIN_LIST so the AiConfig combo can list them. */
    BrainList       brainList;

    /* Server-private mirror of the on-disk paths for each entry in
     * brainList. Populated in lockstep with brainList by brainListScan
     * and indexed identically (brainPaths[i] is the disk path for
     * brainList.entries[i]). Kept off the public catalogue so the path
     * never appears on the public API or the wire. */
    char            brainPaths[BRAIN_LIST_MAX][BRAIN_LIST_PATH_LEN];

    /* The brains' lobby texts, read off disk ONCE: each brain's announce
     * line, which CTRL_LOBBY_BRAIN_ANNOUNCE carries, and its commands.txt
     * compressed, ready for a PACKET_LOBBY_BRAIN_DOCS_REQ answer.
     *
     * These used to be read at the moment they were sent. The send is inside
     * serverSimSyncSubscriber, which the delayed spectator ring's control
     * snapshot also runs — and that snapshot is rebuilt on every lobby
     * keyframe, for a WinBoloDS that defaults to 16 spectator slots. Two
     * files per brain, nine brains, both multiplied by the ring's keyframe
     * rate, on the tick thread.
     *
     * About 8 KB plus the compressed docs, allocated on first fill and
     * freed with the sim rather than sitting in every ServerSim that never
     * hosts a lobby.
     * serverSimRefreshBrainDocs fills it and re-reads a brain whose files
     * have a newer mtime, so an operator editing a brain's announce.txt
     * between rounds still sees the change without a restart. */
    struct ServerBrainDocsCache *brainDocs;

    /* The bot-name catalogue this server hands out: lobbyBotPoolsSerialize's
     * compressed blob of the pools loaded when the sim was made, its length,
     * and its id (lobbyBotPoolsCatalogId). A joiner is told the id and the
     * length (CTRL_LOBBY_BOT_POOL_INFO) and asks for the blob on
     * CHANNEL_BULK only when its own pools differ. Kept rather than made
     * per request so that the id a joiner was told and the blob it is then
     * sent are always the same catalogue. NULL, 0, 0 when the pools hold no
     * themed pool. */
    uint8_t     *botPoolBlob;
    uint32_t     botPoolBlobLen;
    uint32_t     botPoolId;

    /* Layout A lobby flags — all persist across rounds. */
    bool     openHost;             /* anyone can edit when true */
    BYTE     hostSlot;             /* current lobby host's player slot; 0 = slot 0 */
    bool     allowNewPlayers;      /* live state — drives PACKET_LOCK_TOGGLE */
    bool     autoLockOnGameStart;  /* if true, set allowNewPlayers=false on game start */
    bool     savedAllowNewPlayers; /* what allowNewPlayers was before autoLockOnGameStart fired */
    bool     allowGuests;          /* host lets logged-out web players join. Set at
                                    * startup only (-noguests / the host setting);
                                    * reported to WinBolo.net, which enforces it when
                                    * it issues join codes. Not a lobby setting. */
    bool     ranked;               /* LST_RANKED — server enforces bots-off and
                                    * rejects gameType=Open while true. Toggle-on
                                    * also removes existing bots from teams. */
    bool     firstJoinerBecomesHost; /* dedicated-server promotion mode. Set
                                      * via -firstjoinhost. When true and slot
                                      * 0 is empty (or unowned), the next
                                      * incoming player is promoted to host.
                                      * Consumed by the join handler. */
    uint32_t serverLocks;          /* LOBBY_LOCK_* bitmask, set from CLI */
    /* WBN lobby_update batching: lobby/setting/map changes mark the
     * snapshot dirty; it is flushed on the periodic WBN tick at most
     * every WBN_LOBBY_UPDATE_INTERVAL seconds, and force-sent before
     * the lobby countdown starts. */
    bool     wbnLobbyDirty;        /* a lobby field changed since last send */
    time_t   wbnLobbyLastSent;     /* last server/lobby_update send time */
    bool     wbnSessionRotating;   /* TRUE between round-end and the next
                                      * session's register: suppresses
                                      * lobby_update so the next round's map
                                      * never reports against the old (just-
                                      * quit) server_key. The change is held
                                      * as dirty and flushed on the new key. */
    uint32_t wbnRegisterJob;       /* id of the server/register job queued
                                      * for the WinBolo.net worker and not yet
                                      * answered; 0 when none is out. */
    bool     wbnRotateDeferred;    /* a round ended while wbnRegisterJob was
                                      * out: the next quit / upload / register
                                      * runs when that register's result
                                      * lands, against the key it installs. */
    uint8_t  mapMd5[16];           /* MD5 of the active map's BMAPBOLO bytes */
    bool     mapMd5Valid;          /* mapMd5 holds a usable hash */
    char     mapMd5Hex[33];        /* mapMd5 as 32 lowercase hex chars + NUL; "" when invalid */
    UploadPolicy uploadPolicy;     /* mirrored from server-startup config */
    ScriptUploadPolicy scriptUploadPolicy;  /* mirrored from server-startup config */
    bool               scriptSharingOff;    /* refuse copies of this server's scripts;
                                             * negative so a zeroed sim shares */
    /* Where a script a player uploads lands under the policy in force, and
     * the lowest directory of the merged script listing. "" under OFF.
     * Resolved once by serverInstanceStartup. */
    char     scriptUploadDir[FILENAME_MAX];
    /* The session directory ALLOW lands in, on a host that takes remote
     * clients; "" otherwise. Emptied at startup, at shutdown and by
     * serverSimResetLobbyToDefaults. */
    char     scriptSessionDir[FILENAME_MAX];
    /* Per-category visibility rules, indexed by ViewCategory. Set from
     * the CLI / hosting prefs at startup and from the lobby via
     * LST_PILL_VIEW / LST_BASE_VIEW / LST_ALLY_VIEW; broadcast in the
     * lobby-settings event. decaySecs only matters for viewPolicyDecay
     * but is carried for every category so the lobby UI can keep the
     * host's value while they flip between modes. */
    ViewPolicy viewPolicy[VIEW_CATEGORY_COUNT];
    uint16_t   viewDecaySecs[VIEW_CATEGORY_COUNT];
    bool     classicMode;          /* host asked for the classic Bolo view.
                                    * Setting it forces pill view to key and
                                    * base and ally view to off, and blocks
                                    * lobby edits to those three while on. */
    bool     alliesInTrees;        /* allied tanks standing in trees are sent
                                    * to their allies instead of being
                                    * withheld; off is the classic
                                    * behaviour. */
    bool     positionalSound;      /* sound events tell a human which side a
                                    * sound is on and roughly how far; off
                                    * sends every sound centred, which is the
                                    * classic behaviour. */
    bool     pillsStartHeated;     /* the game starts each pillbox at the
                                    * speed the map file gives it. Off, the
                                    * default, starts every pillbox at the
                                    * normal interval. Put back to the
                                    * operator's value on every map change,
                                    * because it is a choice about one map. */
    uint8_t  overviewWindow;      /* OverviewWindow — which block of squares
                                    * the map overview keeps live round the
                                    * player's own tank. Expanded (0) is
                                    * today's behaviour. */
    uint8_t  lineOfSight;          /* LineOfSightMode — what blocks sight
                                    * inside that block. Off (0) is today's
                                    * behaviour. */
    bool     smartPingsOff;        /* host banned smart pings; CMD_PING is
                                    * refused while it is set. Stored in the
                                    * negative sense on purpose, matching
                                    * LST_SMART_PINGS_OFF: false — the value
                                    * a zeroed struct and an absent wire byte
                                    * both give — has to mean pings ALLOWED,
                                    * because that is what every build before
                                    * this one did. */
    bool     modsOff;              /* the round composes none of the scripts
                                    * on the pick list, mods and picked
                                    * scenarios alike, and not the map's own
                                    * script either. Stored in the negative
                                    * sense for the same reason as
                                    * smartPingsOff above. The pick list is
                                    * left alone, so this is what a host turns
                                    * the mods off with rather than emptying
                                    * the list and building it again. Read at
                                    * compose time by scnDecideScenario
                                    * (src/scenario/scenario_host.c). */
    ServerVoiceMode voiceMode;     /* how client voice is handled; fixed at
                                    * startup, read by the advertisement
                                    * paths. */
    bool     scenarioVoiceEveryone; /* a script's game.set_voice_everyone:
                                    * true sends voice in a running round to
                                    * every player, not only to allies.
                                    * Cleared by serverSimResetGameWorld,
                                    * serverSimStartGameInPlace and a
                                    * scenario detach, so it never reaches a
                                    * later round. */
    char     playerLang[MAX_TANKS][SERVER_PLAYER_LANG_LEN];
                                   /* the language each seat's player reads,
                                    * lowercased ("de", "pt-br"); "" when the
                                    * server was not told. Only a client in
                                    * the same process tells it (the single-
                                    * player frontend), so a remote seat
                                    * stays "". Cleared when the seat's
                                    * player leaves. Read by game.lang. */
    BYTE     playerInput[MAX_TANKS]; /* SERVER_PLAYER_INPUT_*; 0 is the
                                      * keyboard, so a seat never told
                                      * reads as one */
    uint16_t tutorialDoneSeats;    /* a bit for each seat a script's
                                    * game.tutorial_done named. Taken and
                                    * cleared by serverSimTakeTutorialDone,
                                    * which only the single-player frontend
                                    * in the same process calls. Cleared
                                    * when the seat's player leaves. */
    BYTE     maxPlayers;           /* cap on join slots; 0 falls back to MAX_TANKS */
    int      hostBotCapacity;      /* how many bots this server runs in its
                                    * own process at full strength (the CPU
                                    * speed test, or -botcapacity): 0..16,
                                    * SERVER_HOST_BOT_CAPACITY_NONE for no
                                    * cap, _MEASURING while the test runs.
                                    * Set by server_bot_capacity.c: the
                                    * dedicated server, and the desktop
                                    * client for a game it hosts.
                                    * The number the lobby shows as
                                    * Server max bots. */
    int      hostBotCapacityLess;  /* the top of the "less capacity" band
                                    * of hostBotCapacity (the brain's
                                    * capacity_bands), 1..16, or -1 for
                                    * none */
    int      serverBotSlots;       /* -botcapacity's number, 0..16, or -1
                                    * to follow hostBotCapacity */
    int      serverBotSlotsFloor;  /* the slot floor: the UDP server's bots
                                    * that the Bot Hosts have no room for;
                                    * 0 for none */
    int      serverBotSlotsBots;   /* the bots it runs */
    int      gameBotLimit;         /* the game bot limit (the server's bot
                                    * slots plus each Bot Host's), when
                                    * gameBotLimitSet; else the limit is
                                    * the server's own */
    bool     gameBotLimitSet;
    BYTE     maxSpectators;        /* 0 = spectating disabled */
    uint32_t specDelayTicks;       /* spectator view delay in ticks (50 ticks/s) */

    /* Game-settings mirrors — needed for live mid-lobby change broadcasts.
     * The authoritative values live in GameSim/serverSim CLI args; these
     * track the most recently broadcast value so we can detect/refuse
     * locked changes and emit SETTING_CHG diffs cleanly. */
    uint8_t  aiPolicy;             /* mirrors aiType passed at create */
    bool     timeLimit;            /* derived from gameLength != UNLIMITED */
    uint16_t timeMinutes;          /* user-facing minutes (display + edit) */

    int32_t      countdownTicks;     /* Countdown timer (in ticks) */
    int32_t      lobbyCountdownTicks; /* Length the all-ready check starts
                                       * the countdown at:
                                       * LOBBY_COUNTDOWN_TICKS, or
                                       * LOBBY_COUNTDOWN_TICKS_LOCAL on a
                                       * server that takes no remote clients
                                       * (serverSimApplyInstanceConfig). */
    int32_t      originalGameLength; /* Cached for reset between rounds; frames, 50/s */

    /* Operator-configured lobby settings captured once at startup (end of
     * serverSimApplyInstanceConfig). Restored by serverSimResetLobbyToDefaults
     * when the last human leaves the lobby, so the next joiner lands in the
     * server's configured defaults instead of whatever the previous occupants
     * left behind. */
    struct {
        bool     valid;
        gameType gameType;
        bool     hiddenMines;
        aiType   botAiType;
        uint8_t  aiPolicy;
        bool     timeLimit;
        uint16_t timeMinutes;
        int32_t  gameLength;
        bool     openHost;
        bool     autoLockOnGameStart;
        bool     ranked;
        uint32_t serverLocks;
        ViewPolicy viewPolicy[VIEW_CATEGORY_COUNT];
        uint16_t   viewDecaySecs[VIEW_CATEGORY_COUNT];
        bool       classicMode;
        bool       alliesInTrees;
        bool       positionalSound;
        uint8_t    overviewWindow;
        uint8_t    lineOfSight;
        bool       smartPingsOff;
        bool       modsOff;
        bool       pillsStartHeated;
        uint8_t    pausesPerPlayer;
    } originalLobbySettings;
    bool         hadPlayersEver;     /* For auto-close detection */
    bool         roundHadHuman;      /* A human was present during this running
                                      * round; gates the return-to-lobby when
                                      * the last human leaves so a bot-only
                                      * game start doesn't loop. */
    bool         quitOnWin;          /* Server should check for win condition */
    bool         autoCloseOnEmpty;   /* Server should close when all players leave */
    bool         mapRotateEnabled;   /* No-lobby map-rotation mode: a win or an
                                      * empty server boots everyone, picks the
                                      * next map, and restarts a fresh round
                                      * instead of quitting. Set by -maprotate. */
    char         pendingWinMessage[512]; /* Win message to send after returning to lobby */
    bool         emptyResetEnabled;  /* Reset to lobby when empty for emptyResetMinutes */
    int          emptyResetMinutes;  /* Minutes before empty reset (default 5) */
    int32_t      emptyResetTicks;    /* Countdown remaining in 20 ms frames, 50/s: serverSimCheckEmptyReset runs once a frame (-1 = not counting) */

    /* The bot pause and the game pause (server_sim_pause.c). Each target
     * has a manual pause from the server console or -cmd-stdin, which
     * stays until a manual resume. The game has a second cause,
     * waiting: with -pausewhenempty on a no-lobby server, a game that has
     * not started stays paused while no human player is connected, and so
     * does a game paused where it stands when the empty time ran out with
     * -noemptyreset. frames counts every serverSimLocalTick call, so the
     * seconds in the status are wall seconds, also while the game clock is
     * stopped. */
    struct {
        bool     manual[SIM_PAUSE_TARGET_COUNT];
        bool     whenEmpty;       /* the -pausewhenempty setting */
        bool     waiting;         /* the game is paused because no human
                                     player is connected */
        bool     newGameWhenEmpty; /* when the empty time is up: start a new
                                      game (true), or pause the game where
                                      it stands (false, -noemptyreset) */
        bool     gameHadHuman;    /* a human player has been connected
                                     during this game */
        int32_t  emptyFrames;     /* frames left of the empty time, counted
                                     by serverSimPauseWhenEmptyCheck once a
                                     frame; 0 or less = not counting (-1
                                     when a count is stopped; a zeroed sim
                                     has 0) */
        uint32_t frames;          /* frames since the sim was made */
        uint32_t sinceFrame[SIM_PAUSE_TARGET_COUNT]; /* frames at the start */
        uint8_t  flags;           /* SIM_PAUSE_FLAG_* now on */
        uint8_t  who[SIM_PAUSE_TARGET_COUNT]; /* the slot or SIM_PAUSE_WHO_*
                                                 that turned the pause on */
        /* The last CTRL_PAUSE_STATE published, in the terms compared for a
         * change: the flags, reason and who; whether the countdown and the
         * cooldown were running; the setting; each slot's pauses left. The
         * sim is made zeroed, and an event with no flags always has reason
         * none and who none, so while sentFlags is 0 those two are not
         * compared. The seconds are not kept: the client counts them down. */
        uint8_t  sentFlags;
        uint8_t  sentReason;
        uint8_t  sentWho;
        bool     sentCountdown;
        bool     sentCooldown;
        uint8_t  sentPerPlayer;
        uint8_t  sentPausesLeft[MAX_TANKS];
        /* For the log_Pause and log_Resume records. heldReason is the
         * SimPauseReason holding each target's pause after the last change
         * (the reason a resume names); startMs the SDL_GetTicks time its
         * flag came on (the length a resume gives). */
        uint8_t  heldReason[SIM_PAUSE_TARGET_COUNT];
        uint64_t startMs[SIM_PAUSE_TARGET_COUNT];
        /* The single player freeze (serverSimNoteSoloFreeze): whether the
         * game client has the ticks stopped, and since when. */
        bool     soloFrozen;
        uint64_t soloStartMs;
        /* The Pauses per player setting, 0 to SIM_PAUSES_PER_PLAYER_MAX:
         * how many times each human player may pause the game in one
         * game. Set by -playerpauses and LST_PAUSES_PER_PLAYER. */
        uint8_t  perPlayer;
        /* A player's own pause of the game (serverSimPlayerPause), the
         * game's third cause. Every count is in frames of
         * serverSimPauseFrame. on stays true through the countdown; the
         * game flag comes off with it. */
        struct SimPlayerTimeout {
            bool     on;              /* a player's pause holds the game */
            uint8_t  slot;            /* the pauser */
            uint32_t startFrame;      /* frames when it came on */
            bool     counting;        /* its countdown has started */
            uint32_t countdownFrames; /* paused frames of countdown left */
            uint8_t  endReason;       /* SimPauseReason it ended for */
            uint8_t  resumer;         /* the slot or SIM_PAUSE_WHO_* that
                                         ended it, for the log_Resume */
            uint32_t cooldownFrames;  /* frames left in which nobody may
                                         pause */
            /* The pauses the player in each slot has used in this game.
             * A slot's count is set to 0 when its player leaves
             * (serverSimPauseNotePlayerLeft), so the next player in the
             * slot, or the same player joining again, has every pause;
             * every count is set to 0 at each new game
             * (serverSimPauseResetGame). */
            uint8_t  used[MAX_TANKS];
        } timeout;
    } pause;

    /* Map reload — cached compressed map for between-round resets */
    BYTE        *cachedMapData;      /* Compressed map buffer (malloc'd) */
    int          cachedMapDataLen;   /* Length of compressed data */

    /* Lobby preview-map state. When a player picks a map from the
     * chooser (Server Maps click OR a completed upload), the server
     * stashes the prior committed map here before applying the
     * preview — so Cancel can revert without re-reading from disk.
     * NULL when no preview is pending; freed on Commit. Stays
     * preserved across successive previews (we keep the ORIGINAL
     * committed map, not the most-recent preview, so one Cancel
     * rolls back to where the user started). */
    BYTE        *previousMapData;
    int          previousMapDataLen;
    char         previousMapName[MAP_STR_SIZE];
    /* The file the previous committed map was read from, beside the name,
     * so cancelling a preview can look for a scenario beside it again.
     * Empty when that map came from bytes rather than a file. */
    char         previousMapPath[FILENAME_MAX];
    /* The previous committed map's md5, beside its path, so cancelling a
     * preview reports the old map to WinBolo.net again. Invalid and empty
     * when that map had none, as a generated map has none. */
    bool         previousMapMd5Valid;
    uint8_t      previousMapMd5[16];
    char         previousMapMd5Hex[33];
    /* Whether the previous committed map was a random server's generated
     * map, so cancelling a file preview turns the round-end regenerate back
     * on. A file preview turns randomMapEnabled off; the config and the
     * fixed-seed flag are not touched by a preview, so they need no copy. */
    bool         previousRandomMapEnabled;

    /* How many template seats each team held when the preview started,
     * indexed by team id. Cancelling re-seats the template from scratch, so
     * without these a host's trim is lost; kept alongside the map above and
     * across a chain of previews for the same reason. previousSeatsValid is
     * separate because a team the host emptied records a zero and must come
     * back empty, which is not the same answer as nothing being recorded —
     * that is what a map with no scenario template leaves. */
    bool         previousSeatsValid;
    BYTE         previousSeats[MAX_TANKS];

    /* The host's script list as it stood when the preview started, and the
     * place it was holding for the map's own row (scenarioMapScriptHeld
     * below). A preview of a map with a scenario of its own takes the picked
     * scenarios off the live list, because that is what Set Map would do and
     * the preview shows what Set Map would give. Every preview decides from
     * this list rather than from the one the last preview left, so browsing
     * past a scripted map to a plain one gives the picks back, and Cancel
     * puts this list back before the old map is decided again. Written with
     * the map above and forgotten with it. */
    ScnDirEntry  previousScripts[LOBBY_SCRIPT_LIST_MAX];
    int          previousScriptCount;
    bool         previousMapScriptHeld;
    int          previousMapScriptHeldAt;

    /* The file the live map was read from, kept because a scenario is
     * discovered beside its .map and the display name is not enough to find
     * it. Set by the loaders handed a path and cleared by the ones that are
     * not — an upload, a generated random map, a preview rolled back — so it
     * is either the live map's own file or empty, never a stale one. */
    char         mapFilePath[FILENAME_MAX];

    /* Info packet fields — stored at creation for server browser responses */
    char         mapName[MAP_STR_SIZE];
    uint32_t     timeCreated;
    unsigned short serverPort;
    /* Per-player input queues — allows 2 inputs per server timer callback */
#define SERVER_INPUT_QUEUE_SIZE 16  /* Must be power of 2 */
    InputPacket  inputQueue[MAX_TANKS][SERVER_INPUT_QUEUE_SIZE];
    uint8_t      inputQueueHead[MAX_TANKS];  /* Next slot to write */
    uint8_t      inputQueueTail[MAX_TANKS];  /* Next slot to read */
    bool         playerConnected[MAX_TANKS];
    uint32_t     lastProcessedInput[MAX_TANKS];  /* Tick of last processed input per player */
    uint32_t     newestInputTick[MAX_TANKS];     /* Newest input tick ever received per
                                                  * player, accepted or rebased */
    uint32_t     newestDequeuedTick[MAX_TANKS];  /* Newest input tick ever taken from
                                                  * the queue, applied or dropped */
    uint8_t      lastInputButtons[MAX_TANKS];    /* Last button bitmask for stall continuity */
    uint32_t     lastActionAppliedTick[MAX_TANKS]; /* newest input tick whose one-shot
                                                    * action (mine/build) was
                                                    * executed or harvested */
    uint8_t      pendingHarvestActions[MAX_TANKS]; /* harvested LAY_MINE bit awaiting
                                                    * the next applied input */
    BYTE         pendingHarvestBuildAction[MAX_TANKS]; /* harvested build (0 = none) */
    BYTE         pendingHarvestBuildX[MAX_TANKS];
    BYTE         pendingHarvestBuildY[MAX_TANKS];
    uint16_t     playerPing[MAX_TANKS];           /* Per-player ping in ms (server-measured RTT) */
    /* The round trip the lag-compensation ping estimate uses
     * (transportUdpServerGetLagCompPingMs). The same as playerPing for a
     * human; for a bot on a remote Bot Host, the host's lag, where playerPing
     * (the ping shown) is 0. */
    uint16_t     lagCompPingMs[MAX_TANKS];

    /* Input jitter buffer — delay processing until buffer reaches target depth */
#define JITTER_BUFFER_MIN       1   /* Minimum buffer depth (ticks) */
#define JITTER_BUFFER_MAX       6   /* Maximum buffer depth (ticks) — 6 ≈ 60ms,
                                     * headroom for ~25ms jitter plus the
                                     * send-cadence bunching it rides on */
#define JITTER_BUFFER_DEFAULT   2   /* Starting depth before we have data */
#define JITTER_GROW_THRESHOLD   2   /* Consecutive stalls before growing */
#define JITTER_STARVE_GROW_THRESHOLD 2 /* Drain events before growing — a queue
                                        * that empties when input was expected
                                        * is the reliable too-shallow signal,
                                        * counted even while re-filling */
#define JITTER_SHRINK_INTERVAL 100  /* Ticks of no stalls before shrinking */
#define LAG_COMP_MAX_TICKS 14       /* 280ms max rewind (14 history entries); viewTick measures
                                     * the true view age (~ping+20ms+jitterWait), ~2x the old
                                     * ping/2 estimate, so the cap is raised from 12 to keep the
                                     * high-ping case from clipping. POSITION_HISTORY_SIZE=16
                                     * (320ms) has headroom. */
/* Consecutive dry half-steps before a stall is treated as genuine loss
 * and the server stall-advances (consumes the tick). At/below this, a
 * dry half-step may be routine send-burst cadence ripple: hold the tank
 * state and wait, so the in-flight real input still applies exactly once
 * at its true tick. After this grace period, substitutes advance both the
 * tank and lastProcessedInput.
 *
 * 6 half-steps is 60 ms, three input packets. An input rides in four
 * consecutive packets, so the packet after a burst of three lost ones still
 * carries every tick the burst held. With the tick or two the jitter buffer
 * holds, 6 keeps the server waiting until that packet lands; at 4 it had
 * already substituted, and the real inputs were dropped as stale. */
#define STALL_ADVANCE_DRY_TICKS 6
    uint8_t inputBufferFilled[MAX_TANKS];  /* true once initial fill reached */
    uint8_t  jitterTarget[MAX_TANKS];      /* Current adaptive buffer depth */
    uint8_t  jitterStallCount[MAX_TANKS];  /* Consecutive ticks queue was empty when expected */
    uint8_t  jitterStarveCount[MAX_TANKS]; /* Recent drain events (queue emptied when input expected) */
    uint16_t jitterStableTicks[MAX_TANKS]; /* Ticks since last stall */
    uint32_t inputDryTicks[MAX_TANKS]; /* consecutive half-steps with no fresh
                                       * input; gates stall-advance vs wait */

    /* Per-player input-pipeline instrumentation — window counters reset
     * each logged second, plus one gauge. Reads/writes only; never gate
     * sim behaviour on these. Logged once per second by the [netstat] line. */
    uint16_t statStallTicks[MAX_TANKS];         /* stall-branch executions this window */
    uint16_t statGapFillTicks[MAX_TANKS];       /* gap-filled ticks this window */
    uint16_t statDroppedStaleInputs[MAX_TANKS]; /* stale queue entries skipped this window */
    uint16_t statDroppedEdge[MAX_TANKS];  /* stale drops that were a recent button change (diagnostic) */
    uint16_t statCatchupTicks[MAX_TANKS];       /* extra catch-up dequeues this window —
                                                 * one per backlog-bleed apply when
                                                 * post-dequeue depth > jitterTarget + 1 */
    uint8_t  statLastRewindTicks[MAX_TANKS];    /* gauge: most recent lag-comp rewind */

    /* The last log_PlayerLag record written for each slot, so the log gets a
     * new one only when it is due (serverSimLagLogDue). lagLogWritten is
     * false until the first record after the slot connects. Reads only;
     * never gate sim behaviour on these. */
    bool     lagLogWritten[MAX_TANKS];
    uint32_t lagLogTick[MAX_TANKS];             /* sim->tick of the last record */
    uint16_t lagLogRttMs[MAX_TANKS];            /* RTT the last record carried */
    uint8_t  lagLogRewind[MAX_TANKS];           /* rewind the last record carried */
    bool     lagLogPending[MAX_TANKS];          /* a change came in the gap after the
                                                 * last record (serverSimLagLogStep) */

    /* The wall-clock time of three parts of the current server frame, in
     * SDL_GetPerformanceCounter counts, for the log_SlowTick record
     * (slow_tick_record.h): the bots' think, the scenario hook with its
     * queued work, and the round log's tick. serverSimLocalTick and
     * serverSimTick add to them; the server's tick (serverInstanceTick)
     * zeroes them before the frame and reads them after. Reads only;
     * never gate sim behaviour on these. */
    uint64_t tickPartBots;
    uint64_t tickPartScenario;
    uint64_t tickPartRecording;

#ifdef WB_NETDEBUG
    /* Net-debug rig: sim-executed turn half-steps and mine lays per
     * player. Test-only — never compiled into production builds. */
    uint32_t dbgExecTurnTicks[MAX_TANKS];
    uint32_t dbgMineLays[MAX_TANKS];
#endif

    PosHistory   posHistory[MAX_TANKS];           /* Position history for lag compensation */
    PosHistory   lgmPosHistory[MAX_TANKS];        /* LGM position history for lag compensation */

    /* Which player is currently being processed in the tick loop.
     * Used by serverSimCbMessageAdd to target assistant messages. */
    uint8_t      currentTickPlayer;

    /* Event buffer — populated during tick, consumed by snapshot sender */
    GameEvent    events[MAX_SNAPSHOT_EVENTS];
    uint8_t      eventCount;

    /* Separate map-change event buffer — never competes with sound/game
     * events for slots, so map changes are never silently dropped. */
#define MAX_MAP_EVENTS 256
    GameEvent    mapEvents[MAX_MAP_EVENTS];
    uint16_t     mapEventCount;

    /* Map changes made while a running round is between ticks: a player who
     * quits, is kicked or times out is removed during packet receive, and the
     * pills his tank drops can clear a square (pillsDropSpiralFind). Those
     * changes cannot go in mapEvents, because serverSimTick clears it at the
     * top of the next frame, before anything sends it. They wait here and
     * serverSimTick copies them in right after that clear, so clients and
     * the shadow maps get them with the next frame. */
    GameEvent    pendingMapEvents[MAX_MAP_EVENTS];
    uint16_t     pendingMapEventCount;

    /* What each connected client's copy of the terrain looks like: every
     * tile the server has actually sent it. Identical to the real map for a
     * slot that is handed every map event, and behind it by whatever a culled
     * slot has not been sent yet; the CRC in that client's snapshot header
     * and its resync blob read this copy, so the two ends agree about the
     * map the client was really given. The handle array holds
     * &clientKnownMapObj[i] so the bolo_map.c entry points, which all take a
     * `map *`, can be called against a slot's copy. */
    struct mapObj clientKnownMapObj[MAX_TANKS];
    map           clientKnownMap[MAX_TANKS];

    /* The terrain as it stood when the current map was installed — sim create,
     * a map load, a lobby map change, the round reset — which for a running
     * game is the terrain the round started on. A player joining a running
     * game over the wire is handed this instead of the live map, so arriving
     * (or rejoining) tells it nothing about what has happened since; it learns
     * the differences from the catch-up sweep as its viewports cover them.
     * roundStartMap holds &roundStartMapObj once a map has been copied in, and
     * is NULL until then. */
    struct mapObj roundStartMapObj;
    map           roundStartMap;

    /* The pill squares each client has actually been sent — the position half
     * of the copy above, kept because mapCalcChecksum folds the tile under
     * every pill, so the checksum a client can compute depends on the pill
     * list it holds as much as on its terrain. Seeded, captured and written
     * alongside the terrain copy so the two can never describe different
     * moments. Valid[slot] false means the slot has not been seeded and a
     * reader falls back to the live list. */
    BYTE clientKnownPillX[MAX_TANKS][MAX_PILLS];
    BYTE clientKnownPillY[MAX_TANKS][MAX_PILLS];
    bool clientKnownPillValid[MAX_TANKS];

    /* Set when a pill is carried, or is found off the square the slot holds
     * while the slot cannot see it — the two things that make the client stop
     * drawing it. It stays set until the pill is on the map in one of the
     * slot's view areas: that tick clears it and asks for a full sync, so the
     * client is handed the square at once rather than at the next
     * FULL_SYNC_INTERVAL. A pill put back on the very square the slot holds
     * does not clear it, since the client has no way to know that. While it is
     * set and the pill is out of sight, the square goes out with
     * PILL_POS_LEFT. Cleared by every seed. */
    bool clientPillRevealDue[MAX_TANKS][MAX_PILLS];

    /* The pill squares as they stood when the current map was installed — the
     * counterpart of roundStartMapObj, and what a player joining a running
     * game is handed with the round-start terrain. */
    BYTE roundStartPillX[MAX_PILLS];
    BYTE roundStartPillY[MAX_PILLS];
    BYTE roundStartPillCount;
    bool roundStartPillsValid;

    /* Bit i set: slot i's copy is written by the UDP transport rather than by
     * the tick, because that transport only sends it the changes inside its
     * viewports. The transport sets the bit when it takes the slot and clears
     * it when the slot goes; every other slot — the local host player, bots,
     * anything in-process — keeps its bit clear and takes every change. */
    uint16_t      shadowCulledSlots;

    /* Previous pill/base state for change detection */
    PillSnapshot prevPills[MAX_SNAPSHOT_PILLS];
    BaseSnapshot prevBases[MAX_SNAPSHOT_BASES];
    uint8_t      prevPillCount;
    uint8_t      prevBaseCount;

    /* Set when a tank takes a pill, and cleared by the next pill comparison,
     * which sends an update for that pill whether or not its record differs.
     * A scenario can take a dead pill and put it back on its square with the
     * same owner between two comparisons, and then nothing differs: the
     * reveal is due and no update goes out to say so, so a player out of
     * sight would go on drawing the pill until the next full sync. */
    bool         pillUpdateOwed[MAX_PILLS];

    /* Per-recipient last closest base (1-based, or BASE_NOT_FOUND). When a
     * recipient's closest base changes, its current stock is pushed immediately
     * so ammo appears on arrival instead of waiting for the next full-sync. */
    uint8_t      lastClosestBase[MAX_TANKS];

    /* Alliance requests not yet accepted. Bit N of entry A means seat N has
     * asked seat A. CMD_ALLIANCE_REQUEST sets it, and CMD_ALLIANCE_ACCEPT
     * goes ahead only if it is set and clears it, so a client cannot ally
     * itself with a seat that never asked. A seat leaving clears its entry
     * and its bit in every other entry; serverSimResetGameWorld clears all
     * of it. A declined request is not reported to the server and stays
     * here until one of those happens. */
    uint16_t     allianceAskedBy[MAX_TANKS];

    /* Full state sync tracking, per recipient. Each client's own per-client
     * snapshot build manages its own full-sync cadence; a scalar here let the
     * first client built each interval consume it and starve the rest. */
    uint32_t     lastFullSyncTick[MAX_TANKS];

    /* The sim tick of the last snapshot built for each recipient that carried
     * the pill list, on a full sync or between two (PILL_LIST_INTERVAL). No
     * reset of its own: everything that forces a full sync zeroes
     * lastFullSyncTick, and a full sync carries the list and writes this. */
    uint32_t     lastPillListTick[MAX_TANKS];

    /* viewPolicyDecay: last sim tick the player's tank was within
     * VIEW_DECAY_NEAR_TILES of the item. 0 = never (not viewable). */
    uint32_t     pillNearTick[MAX_TANKS][MAX_PILLS];
    uint32_t     baseNearTick[MAX_TANKS][MAX_BASES];
    uint32_t     allyNearTick[MAX_TANKS][MAX_TANKS];

    /* What each player last reported viewing (CMD_VIEW_STATE). Only
     * consulted when a category's policy is viewPolicyKey. */
    uint8_t      viewKind[MAX_TANKS];     /* 0=tank, 1=pill, 2=base, 3=ally */
    uint8_t      viewTarget[MAX_TANKS];

    /* Smart-ping anti-spam limit (CMD_PING). A minimum gap stops a held key
     * machine-gunning the team's view; on top of it two nested sliding windows
     * cap a determined spammer at PING_SPAM_MAX_5S pings per 5 seconds AND
     * PING_SPAM_MAX_30S per 30 seconds (the caps and the window durations are
     * shared with the client render backstop — see input_packet.h). Ticks are
     * 20ms (50/s), so the min gap reads as 300ms and the windows as 5s / 30s. */
#define PING_RATE_MIN_GAP_TICKS     15
    /* Sim ticks per second — reuse the engine's own constant (game_sim.h,
     * 1000/20 = 50) so the window sizes cannot drift from the real tick rate. */
#define PING_SPAM_WINDOW_5S_TICKS   (PING_SPAM_WINDOW_5S_SECONDS  * GAME_NUMGAMETICKS_SEC)
#define PING_SPAM_WINDOW_30S_TICKS  (PING_SPAM_WINDOW_30S_SECONDS * GAME_NUMGAMETICKS_SEC)
    /* One ring entry per accepted ping, so the 30s cap (the larger) fixes the
     * ring size; the 5s cap is a count over the recent tail of the same ring. */
#define PING_SPAM_RING              PING_SPAM_MAX_30S

    /* Smart-ping limit state, per slot. Every stored tick holds the accepted
     * tick PLUS ONE, so 0 means "no ping yet": tick 0 is a real tick — the
     * first one of a round — and storing it raw would read as never having
     * pinged and let the second ping of the game through on the same tick as
     * the first. pingBurstTicks is a ring of the last PING_SPAM_RING accepted
     * ticks, oldest overwritten first; a new ping is refused when the ring
     * already holds PING_SPAM_MAX_5S entries inside the 5s window or
     * PING_SPAM_MAX_30S inside the 30s window. Ticks, not wall clock: a paused
     * or slow server slows the allowance with everything else. */
    uint32_t     pingLastTick[MAX_TANKS];
    uint32_t     pingBurstTicks[MAX_TANKS][PING_SPAM_RING];
    uint8_t      pingBurstIdx[MAX_TANKS];

    /* Pings accepted since the last frame's event drain, one slot per sender
     * (a sender is rate-limited to at most one accepted ping per frame). This
     * is the queue for an accepted ping: the CMD_PING arm records it here and
     * nowhere else, because commands run during packet receive — before
     * serverSimTick clears the per-frame event buffer, which would wipe
     * anything buffered at dispatch time before the post-tick UDP drain could
     * send it. serverSimFlushPendingPings buffers these into the freshly-
     * cleared buffer at the top of the running tick, and is the single point at
     * which an EVENT_PING enters sim->events — so every recipient, wire or
     * in-process, sees the ping exactly once. */
    GameEvent    pendingPing[MAX_TANKS];
    bool         hasPendingPing[MAX_TANKS];

    /* Order statuses from bots (CMD_BOT_ORDER_STATUS), per bot. A bot may
     * send BOT_ORDER_BURST at once and gets one back every
     * BOT_ORDER_REFILL_TICKS sim ticks. botOrderSpent is how many of the
     * burst are used and botOrderRefillTick the tick the next refill counts
     * from; all zero is a full allowance.
     *
     * An accepted status waits in botOrderQueue, oldest first, for the same
     * reason a ping waits in pendingPing. serverSimFlushPendingBotOrders is
     * the only place an EVENT_BOT_ORDER_STATUS enters sim->events. */
#define BOT_ORDER_BURST         4
#define BOT_ORDER_REFILL_TICKS  50
#define BOT_ORDER_QUEUE_LEN     4
    uint8_t      botOrderSpent[MAX_TANKS];
    uint32_t     botOrderRefillTick[MAX_TANKS];
    GameEvent    botOrderQueue[MAX_TANKS][BOT_ORDER_QUEUE_LEN];
    uint8_t      botOrderQueued[MAX_TANKS];
    /* The route that came with each bot's newest status, waiting to go out
     * after the statuses. count 0 is none; a newer status replaces it. */
    struct {
        uint8_t  to, count;
        uint8_t  xy[2 * BOT_ORDER_ROUTE_MAX];
    } botOrderRoute[MAX_TANKS];

    /* Last map square the builder saw this player's tank at; keeps a dead
     * or tankless player's view anchored instead of falling back to the
     * whole map. */
    uint8_t      lastTankMX[MAX_TANKS];
    uint8_t      lastTankMY[MAX_TANKS];
    bool         lastTankValid[MAX_TANKS];

    /* Slots whose in-process consumer reads a sound's map square (the gym
     * agent). Set through
     * serverSimSetSoundSquares; never reachable from the wire. Cleared when
     * the slot is joined or freed. */
    bool         soundSquares[MAX_TANKS];

    /* Per-recipient smart-ping mute. Bit N of pingMuteMask[r] set = recipient
     * r has muted player N's pings; serverSimPingReachesClient consults it so a
     * muted sender's EVENT_PING never reaches r (its own copy is unaffected —
     * a player cannot mute itself). Set through serverSimSetPingMute from the
     * CMD_PLAYER_PING_MUTE dispatch arm; independent of the transport's
     * voiceMuteMask, which gates voice. Session-scoped: cleared, both
     * a leaver's own row and every other row's bit for the leaver, when a slot
     * is released (server_sim_players.c). */
    PlayerBitMap pingMuteMask[MAX_TANKS];

    /* The team a rejoining player was on when leaving, read from the rejoin
     * record when the player joins again (addPlayerInternal) and used once,
     * by serverSimPlaceJoiner and serverSimRestoreRejoinTeam, to put the
     * player back on it. 0 when the join is not a rejoin or no team was kept. */
    BYTE         rejoinTeam[MAX_TANKS];

    /* True for a seat that rejoined under the name of a player who was
     * signed in to WinBolo.net when leaving. Its team, pillboxes and bases
     * stay in the rejoin record until WinBolo.net confirms the seat under
     * that name (serverSimRejoinSignedIn). Cleared when that happens, when
     * the seat leaves and at every round reset. */
    bool         rejoinAwaitSignIn[MAX_TANKS];

    /* The team serverSimPlaceJoiner gave a rejoining seat, 0 for none. The
     * restore puts the seat back on its old team only while it is still
     * on this team, so a script that moved the seat in on_player_join
     * keeps its choice. */
    BYTE         rejoinJoinTeam[MAX_TANKS];

    /* The address of the person in each seat, given by the transport
     * (serverSimSetRejoinAddress). The rejoin record made when the seat
     * leaves keeps it, so that a rejoin on a locked game can be matched by
     * address (host only, never port). Empty when not known, and for bots.
     * Cleared when the seat leaves. */
    BoloAddr     rejoinAddr[MAX_TANKS];

    /* The person in each seat verified a web join code
     * (serverSimSetRejoinWeb). With the seat's client type, it marks the
     * rejoin record made when the seat leaves as a web player's, whose
     * address is never matched. Cleared when the seat leaves. */
    bool         rejoinWeb[MAX_TANKS];

    /* Bot configuration — cached from CLI args for lobby bot creation */
    char         botBrainPath[260];       /* Brain path for lobby bot creation */
    aiType       botAiType;               /* AI advantage level for bots */

    /* WBN registration — cached from CLI args for re-registration between rounds */
    bool         hasPassword;             /* Server has a password set */
    char         password[MAP_STR_SIZE];  /* Runtime join-handshake password text */

    /* What the game finder shows for this server: the host's short name and
     * longer description, already sanitised. "" when not given. */
    char         serverName[SERVER_NAME_LEN];
    char         serverDescription[SERVER_DESC_LEN];

    /* WBN team balance proposal */
    BalanceProposal balanceProposal;

    bool mapSkipVotes[MAX_TANKS]; /* per-slot map skip vote */

    /* In-game vote state (back-to-lobby + surrender). Indexed by
     * (kind - 1). See netpacks.h GAME_VOTE_KIND_*. */
    struct ServerGameVote {
        uint8_t  kind;             /* GAME_VOTE_KIND_* (BACK_TO_LOBBY/SURRENDER) */
        uint8_t  active;           /* GAME_VOTE_ACTIVE_* */
        uint8_t  triggerSrc;       /* GAME_VOTE_TRIGGER_* */
        uint8_t  teamId;           /* surrender only; 0 = all-teams */
        uint16_t votesMask;        /* bit i = slot i voted yes */
        uint16_t answeredMask;     /* bit i = slot i has answered (yes or no) */
        uint64_t startMs;          /* SDL_GetTicks-style epoch (server frame time) */
        uint64_t deadlineMs;       /* startMs + GAME_VOTE_DEADLINE_SECONDS*1000 */
        uint64_t lastHeartbeatMs;  /* drives 1Hz broadcast */
        uint64_t concludedAtMs;    /* >0 once active != RUNNING; for auto-dismiss */
        /* Pre-pass grace: once the vote first becomes unanimous we
         * give voters 5 s to change their mind before concluding
         * PASSED. 0 = not pending, else the wall-clock at which the
         * pass will actually fire. If a voter retracts during the
         * grace (yesCount drops below threshold), this clears back
         * to 0 and the vote keeps running normally. */
        uint64_t pendingPassUntilMs;
    } gameVotes[2];
    uint64_t gameVoteWallMs;       /* monotonic ms since serverSim start */

    /* Forced return-to-lobby countdown (e.g. from a vote-pass). When
     * > 0, the running-state tick decrements this each call; at 0
     * we call serverSimEnterGameOver. Carried in every snapshot
     * header so clients can render their own "Returning to lobby in
     * N" indicator off the value. */
    int32_t  returnToLobbyTicks;
    /* Why the current countdown is running, or why the round just ended —
     * see RETURN_REASON_*. Decides the message the returning lobby gets,
     * whether WinBolo.net win events are credited and the reason in the
     * round's result. Reset by
     * serverSimGameVoteResetAll. */
    uint8_t  returnToLobbyReason;
    /* The team that gave up, when returnToLobbyReason is SURRENDER. The
     * opposing side is credited with the win; the base sweep never fires on
     * a surrender. Reset by serverSimGameVoteResetAll. */
    uint8_t  returnToLobbyTeamId;

    /* Map directory rotation — validated map file paths for random selection */
    char       **mapDirFiles;             /* Array of validated map file paths (malloc'd) */
    int          mapDirCount;             /* Number of valid maps in the array */
    /* Operator-configured root for all server-side map I/O: lobby map
     * list, SET_MAP path resolution, search. NULL → fall back to the
     * built-in "data/maps". Captured in serverSimMapDirBuild from the
     * -mapdir CLI arg with any trailing slash stripped. */
    char        *mapDirPath;
    /* Absolute directory backing the virtual "Uploads/" folder for
     * PERSIST-policy uploads. Empty → "<mapDirPath>/Uploads". Set from
     * ServerInstanceConfig.uploadPersistDir at startup. */
    char         uploadPersistDir[FILENAME_MAX];
    /* Absolute directory backing the virtual "Workshop/" folder: where a
     * desktop host copies its subscribed Workshop items. Empty → no Workshop
     * folder, and "Workshop/<name>" resolves under the map root like any
     * other path. Set by the host through serverSimSetWorkshopMapDir; the
     * dedicated server never sets it. */
    char         workshopMapDir[FILENAME_MAX];
    /* The scenarios this server offers on their own, independently of any
     * map: the -scenariodir CLI arg on the dedicated server and the
     * "Scenario Dir" preference on a desktop host. Empty → the built-in
     * "data/scenarios". A directory that is not there is not an error — it
     * means the server offers no scenarios of its own. Read by the lobby
     * scenario-list handler, which hands it to scnDirList. */
    char         scenarioDirPath[FILENAME_MAX];
    /* Which of the scenarios in that directory the host has picked, by the
       file name the lister reported; empty means none. Written by the
       CMD_SET_SCRIPT_LIST case and read back through
       serverSimGetSelectedScenario, which is what whoever owns the scenario
       asks when it decides what plays: a pick here beats the committed map's
       own script, and empty hands the map its own back. Survives a lobby
       reset, so the scenario the host chose is still the one playing when
       the next player arrives.

       A list and not one name since the lobby can run a scenario with mods
       behind it. Entry 0 is what serverSimGetSelectedScenario answers, which
       is what decides what plays; the rest are recorded and published so a
       chooser can show the list a host has built. The whole ScnDirEntry is
       kept rather than the file name alone because the list event carries
       the manifest's name and its two flags per entry, and re-reading the
       directory to answer a publish would open every file in it.

       One row of this list may be the committed map's own script rather than
       a file out of the directory, and bound is what says which. It is there
       because the host said where on the list the map's script goes, and it
       is the only bound row the command bus lets through. Everything that
       walks the list has to know which of the two kinds a row is: the
       compose reads the map through it instead of the directory, and the
       lobby list stops prepending the map's row when it finds it here.

       Written only by serverSimSetScriptList in server_sim_maps.c, so there
       is one place that holds the count and
       the rows in step — and by serverSimSetMapScript, which keeps that one
       bound row agreeing with the row below it. */
    ScnDirEntry  scenarioScripts[LOBBY_SCRIPT_LIST_MAX];
    int          scenarioScriptCount;

    /* The committed map's own script, when it has one and it loaded. It is a
       row of the published list like any other and carries bound, because it
       arrived with the map and is not the host's to remove.

       Held apart from the array above on purpose. That array is what the
       host picked and this row is what the map brought, and a map commit
       must not rewrite what the host picked.

       The array may hold a copy of this row all the same, and at most one.
       What that copy carries is a position and nothing else: the row itself
       is this one, written over the copy whenever a commit publishes a new
       one and taken out of the array again when a committed map brings no
       script. Both of those happen in serverSimSetMapScript, and
       scriptListMapOwnAt in src/server/sim/server_sim_maps.c is where the
       copy is found.

       Written only by whoever owns the scenario, through
       serverSimSetMapScript, as it decides what plays: it is the one caller
       that knows whether the file was there and whether it loaded. An empty
       file name means the committed map brought nothing. */
    ScnDirEntry  scenarioMapScript;
    /* Where the host's list had the map's own row when Mods/Scenario off
       took it off, so the row goes back to that place when the box is on
       again. The row is not on the list while the box is off, because the
       script is not playing and the lobby draws no row for it; but the map
       still brings it, and the place is the host's. Set by
       serverSimHoldMapScript, used and forgotten by the next
       serverSimSetMapScript. */
    bool         scenarioMapScriptHeld;
    int          scenarioMapScriptHeldAt;
    /* True only while a lobby map commit is being decided, so the decision
       knows the map is the host's newest choice. Set and cleared by
       serverSimScenarioOnMapCommitted. */
    bool         scenarioMapIsNewer;
    /* That script's details (scenario_details.h), which the lobby's details
       dialog asks for by the row's file name. Kept beside the row rather than
       in it: every other ScnDirEntry is a directory row, and the directory's
       details are read one file at a time when a dialog asks, never carried
       on the listing. Written by serverSimSetMapScriptDetails and forgotten
       by serverSimSetMapScript. */
    uint8_t      scenarioMapScriptDetails[SCN_DETAILS_MAX];
    uint16_t     scenarioMapScriptDetailsLen;
    /* And its settings block (scenario_settings.h), for the same reason and
       on the same terms: written by serverSimSetMapScriptSettings and
       forgotten by serverSimSetMapScript. */
    uint8_t      scenarioMapScriptSettings[SCN_SETTINGS_BLOB_MAX];
    uint16_t     scenarioMapScriptSettingsLen;

    /* The scripts the operator named on the dedicated server's command line
       (-mod, -mod-required, -mod-locked), in the order they were named, each
       with the strength of the strongest flag that named it
       (ServerModStrength). Rows out of the scenarios directory, resolved
       once at startup, so putting them back on the list never reads the
       directory again.

       Not the list. scenarioScripts above is what the round plays; these
       are what serverSimRecordOperatorMods puts back on it at every new
       lobby, and what the CMD_SET_SCRIPT_LIST arm will not let a host take
       off. Written only by serverSimAddOperatorMod.

       operatorModsLocked is set by any -mod-locked, whether or not its name
       resolved: the operator asked for a list nobody edits, and a typo in
       one name is not a reason to open the list to every host. */
    ScnDirEntry  operatorMods[LOBBY_SCRIPT_LIST_MAX];
    uint8_t      operatorModStrength[LOBBY_SCRIPT_LIST_MAX];
    int          operatorModCount;
    bool         operatorModsLocked;
    /* The values the operator's -setting gave the settings of those rows,
       keyed like scriptSettingValues below and checked against the
       declaration when recorded. Put back into scriptSettingValues with
       the rows at every new lobby (serverSimRecordOperatorMods). Held
       against the host only for a fixed row (serverSimOperatorModFixed):
       a -mod row's value is a default the host may move for one game.
       Written only by serverSimRecordOperatorSetting. */
    struct {
        char    file[LOBBY_SCENARIO_FILE_LEN];
        char    id[SCN_SETTING_ID_LEN];
        int32_t value;
    }            operatorSettings[SERVER_OPERATOR_SETTINGS_MAX];
    int          operatorSettingCount;
    /* The values the host chose for scripts' settings this session, keyed by
       the script's file name and the setting's id. A value equal to the
       declared default is not kept: a missing value is the default. Kept
       across rounds and map changes, never saved. Written only by
       serverSimSetScriptSetting, which checks each value against the
       declaration first. */
    struct {
        char    file[LOBBY_SCENARIO_FILE_LEN];
        char    id[SCN_SETTING_ID_LEN];
        int32_t value;
    }            scriptSettingValues[SERVER_SCRIPT_SETTING_VALUES_MAX];
    int          scriptSettingValueCount;

    /* Random map generation (for -randommap mode) */
    bool         randomMapEnabled;       /* true when using -randommap */
    MapGenConfig randomMapConfig;        /* last used config */
    bool         randomMapFixedSeed;     /* true = same map every round */

    /* Server message configuration (was servermessages.c globals) */
    bool         isServerQuiet;
    char         serverMessageLogFile[FILENAME_MAX];
    bool         serverMessageUseLogFile;

    /* Log recording configuration (set from CLI args, used by serverSimStartGame) */
    bool         wantLogging;
    char         userLogFileName[512];

    /* Post-game stats accumulator — populated during running, reset per round. */
    PlayerRoundStats roundStats[MAX_TANKS];
    NotableEvent     notableEvents[NOTABLE_EVENTS_MAX];
    int              notableEventCount;

    /* Per-round attribution record stream (packed attribution_track.h records),
     * appended during a running round and reset each round. */
    uint8_t         *trackBuf;         /* growable per-round attribution record stream */
    size_t           trackLen;         /* bytes used */
    size_t           trackCap;         /* bytes allocated */
    uint32_t         trackRecordCount; /* records appended this round */
    bool             trackTruncated;   /* set once ATTRIBUTION_TRACK_CAP_BYTES is hit */
    AttrSlotIdentity trackIdentity[MAX_TANKS]; /* snapshot at game-over freeze */
    /* Who was in the running round and when, oldest stay first. Begun by
     * each round start, added to by a join and closed by a leave. When a
     * round has more stays than fit, the oldest finished one is dropped and
     * roundStaysTruncated says so. */
    RoundStay        roundStays[ROUND_STAYS_MAX];
    uint8_t          roundStayCount;
    bool             roundStaysTruncated;
    uint32_t         roundStartTick;      /* sim->tick when the round began */
    bool             roundResultReported; /* this round's result has been
                                             handed to WinBolo.net */
    uint8_t          trackTeam[MAX_TANKS];     /* each seat's last ATTR_REC_TEAM
                                                  team; 0xFF before the first */
    bool             sidesMismatchLogged;      /* the running tick's sides
                                                  check has logged the break
                                                  it is seeing (#424) */

    /* In-process control event subscribers (bot ClientSims, SP humanSim,
     * and live-lobby spectators). */
    ControlSubscriber subscribers[SUBSCRIBER_SLOT_COUNT];
    uint16_t          subscriberGen[SUBSCRIBER_SLOT_COUNT];
    int               numSubscribers;
    int               numEventSubscribers; /* slots with a deliverEvent set */
    bool              publishing;          /* inside serverSimPublishControl's deliver loop */
    bool              publishingEvent;     /* inside serverSimAddEvent's deliver loop */

    /* Scenario attachment. scenario is the host's own state and the only
     * scenario data on any engine struct; everything else here is what
     * the sim needs to call back into it.
     *
     * inScenarioPolicy counts the policy calls in progress. A policy
     * callback is a question asked mid-operation and must answer without
     * changing anything, so the op funnel's prelude refuses an op while
     * the count is above zero. A depth rather than a flag so a question
     * asked inside another does not open the funnel when it returns.
     *
     * startInProgress is set for the duration of both start functions.
     * A start publishes while the state is still lobby, and a subscriber
     * that edits the roster from that publish re-enters
     * serverSimLobbyCheckAllReady with every player still ready — which
     * would start a second game on top of the one being set up. The
     * detector returns at its first line while this is set. (The
     * Ready-click crash was exactly this: botManagerOnGameStart walked a
     * half-removed bot.)
     *
     * scenarioSetupWindow is open across each of the two calls a start
     * makes into the scenario: the boot, ahead of the start batch, where
     * the round's own Lua state and its rules come into force, and the
     * round-start callback after it, at a point where the world and the
     * roster are already built. A start is not a settled point and
     * startInProgress refuses every op, but the one thing that guard
     * exists for is the roster edit re-entering the all-ready detector
     * mid-start. So while the window is open the funnel admits every op
     * except the six roster handlers, which keep refusing.
     *
     * scenarioActing is who caused what the engine is about to publish.
     * Neither event channel carries an actor — a ControlEvent has no
     * such field and a game event has no room for one — and neither
     * needs one, because a remote client runs no hooks. So the mark is
     * the host's own annotation, and this is what it reads: set across
     * an op handler and across the per-tick roster drain, which is
     * where a bot a script asked for actually lands, a tick after the
     * op that asked for it. The host's two deliver callbacks read it as
     * they queue an event, and a hook that ignores the script's own
     * edits tests what they wrote. */
    void                  *scenario;
    const ScenarioPolicy  *scenarioPolicy;
    uint8_t                inScenarioPolicy;
    bool                   startInProgress;
    void                 (*scenarioTick)(void *ctx);
    void                  *scenarioTickCtx;
    /* The round's own state, booted before the start places anything, so
       the seats already in the round are placed and armed by the round
       being started rather than by the one before it. */
    void                 (*scenarioRoundBoot)(void *ctx);
    void                  *scenarioRoundBootCtx;
    void                 (*scenarioRoundStart)(void *ctx);
    void                  *scenarioRoundStartCtx;
    /* The scripts.json text for this round's recording, which the host
       builds at round boot and logStop writes into the .wbv. NULL with a
       length of zero for a round that ran no script. malloc'd; the setter
       frees the one it replaces and serverSimDestroy frees the last. */
    char                  *scenarioRecordText;
    size_t                 scenarioRecordTextLen;
    /* Asked of each map the lister finds, so an entry can say whether it is
       scripted. NULL means nothing registered and every map reads plain. */
    bool                 (*scenarioMapScripted)(void *ctx, const char *mapPath);
    void                  *scenarioMapScriptedCtx;
    /* Reads the scenarios directory into the list a client is told about.
       NULL means nothing registered and the directory reads empty, which is
       what a build with no scenario library offers. */
    int                  (*scenarioLister)(void *ctx, const char *dir,
                                           ScnDirEntry *out, int max);
    void                  *scenarioListerCtx;
    /* Takes a script a player uploaded (serverSimSetScriptUploadAccept).
       NULL means nothing registered and script uploads are refused. */
    bool                 (*scriptUploadAccept)(void *ctx, const char *dir,
                                               const char *name,
                                               const uint8_t *bytes,
                                               uint32_t len,
                                               ScriptUploadRefusal *why);
    void                  *scriptUploadAcceptCtx;
    /* Reads one directory file's details for serverSimScenarioDetails.
       NULL means nothing registered and only the map's own script has any. */
    int                  (*scenarioDetailsReader)(void *ctx, const char *dir,
                                                  const char *file,
                                                  uint8_t *out, size_t cap);
    void                  *scenarioDetailsReaderCtx;
    /* Reads one directory file's raw bytes for serverSimScriptFileRead.
       NULL means nothing registered and no file is served. */
    ServerScriptReadResult (*scriptFileReader)(void *ctx, const char *dir,
                                               const char *file,
                                               uint8_t **outBytes,
                                               uint32_t *outLen,
                                               uint32_t cap);
    void                  *scriptFileReaderCtx;
    /* Reads one directory file's settings block for
       serverSimScenarioSettingsDecl. NULL means nothing registered and only
       the map's own script declares any. */
    int                  (*scenarioSettingsReader)(void *ctx, const char *dir,
                                                   const char *file,
                                                   uint8_t *out, size_t cap);
    void                  *scenarioSettingsReaderCtx;
    /* What a lobby host's reload request runs. NULL means no scenario is
       attached and a request answers so. */
    bool                 (*scenarioReload)(void *ctx, char *err, size_t errLen);
    void                  *scenarioReloadCtx;
    /* One second at the sim's tick rate: how long a taken reload holds the
       next one off. The read, the parse and the check behind a reload are
       all disk and Lua work on the thread a lobby command arrives on. */
#define SCENARIO_RELOAD_GAP_TICKS   GAME_NUMGAMETICKS_SEC
    /* The tick a reload was last taken on, PLUS ONE, so 0 reads as "none
       yet" — tick 0 is a real tick. A request inside
       SCENARIO_RELOAD_GAP_TICKS of it is refused before the file is read,
       so a host holding the button down, or a datagram carrying several
       commands, costs one read of the script a second. Ticks, not wall
       clock, and the lobby advances them like any other state. */
    uint32_t               scenarioReloadTick;
    /* The same for a pick. Written and read exactly as the reload's is, and
       held to the same gap, because what a pick costs is the same work: it
       reads the scenarios directory to find out whether the name is one the
       server offers, and reading that directory means opening every file in
       it and running the top level of every loose script. Counted apart from
       the reload rather than sharing one tick, so a host who re-reads a script
       and then picks a different one is not told the second is too soon after
       the first — they are different requests and neither makes the other's
       work cheaper. */
    uint32_t               scenarioPickTick;
    void                 (*scenarioMapChanged)(void *ctx, ServerSim *sim,
                                               const char *mapPath);
    void                  *scenarioMapChangedCtx;
    bool                   scenarioSetupWindow;
    bool                   scenarioActing;

    /* The lobby the attached scenario asks for, copied off whoever read it so
     * the sim owns seating and reconciling it and never calls back out.
     * scenarioLobbyValid false means an ordinary lobby. */
    ScnLobbyTemplate       scenarioLobby;
    bool                   scenarioLobbyValid;
    /* What the seats now in the lobby were built from: whether the seating
     * ran on a template at all, and the template itself. The two are written
     * by each seating, so holding the live template above against them says
     * whether the bots in the lobby came from the lobby that is attached now
     * — which is what tells a map change or a pick that kept the scenario's
     * lobby, where the bots stand, from one that brought a new template.
     * Anything that empties the lobby of its bots without seating it again
     * clears scenarioLobbySeated, so the next decision seats it afresh.
     *
     * The template is held in full rather than as a digest because the
     * question asked of it is exact: two lobbies that differ by one seat are
     * different lobbies. */
    bool                   scenarioLobbySeated;
    ScnLobbyTemplate       scenarioLobbySeatedTemplate;
    /* What the attached scenario is called, where it came from, and what it
     * says about itself — the lobby's description of it, which the settings
     * event carries to every client. Held apart from the template above
     * because the template is seating: it reconciles and re-seats at points
     * that have nothing to do with identity, and a scenario the host picks
     * for itself will bring its identity from somewhere the map's template
     * does not. source lobbyScenarioNone means no scenario is attached, and
     * is the one thing every other site tests. */
    struct {
        LobbyScenarioSource source;
        char                name[LOBBY_SCENARIO_NAME_LEN];
        char                fileName[LOBBY_SCENARIO_FILE_LEN];
        char                description[LOBBY_SCENARIO_DESC_LEN];
        bool                extraTeams;
        /* True when the script declared itself a mod, so the round is not
         * its to end. The lobby carries it to every client, which is how a
         * client says what a script may do without opening the file. False
         * while source is lobbyScenarioNone, because there is no script
         * there to say anything about. */
        bool                keepsWinCondition;
        /* True when the script is tied to the one map it was written
         * against. The lobby carries it to every client so a chooser knows
         * whether the running script may be taken off or only replaced by
         * changing the map. False while source is lobbyScenarioNone, for the
         * reason the flag above it is. */
        bool                bound;
        /* True when the composed list said needs_bots: a script in it
         * fields its own bots, so the lobby is moved off aiNone while it is
         * attached and may not be put back on it. Carried to every client
         * so the lobby greys the "no computer tanks" row only then. False
         * while source is lobbyScenarioNone. */
        bool                needsBots;
        /* True when this server runs every script with the full Lua library
         * and no limits (-allow-unsafe-scripts). The lobby carries it to
         * every client so a player can see it before they play. False while
         * source is lobbyScenarioNone, for the reason the flags above it
         * are. */
        bool                unsafe;
    } scenarioIdentity;
    /* What the attached scenario's own work cost per tick, as the tick
     * callback reports it through serverSimSetScenarioTickStats, for the
     * dedicated server's info. The EWMA is seeded from the first tick, as the
     * server loop's own tick average is; the peaks and the trip count hold
     * until the next round start clears the lot. ticks is how many ticks have
     * been recorded since then, and budget is the tick total the instructions
     * are measured against. */
    struct {
        double              lastMs;
        double              ewmaMs;
        double              peakMs;
        uint32_t            lastInstr;
        uint32_t            peakInstr;
        uint32_t            budget;
        uint32_t            trips;
        uint32_t            ticks;
    } scenarioTickStats;
    /* The rules the attached scenario's own manifest sets, as its author
     * wrote them, so the lobby can say what a mod changes without opening
     * the file. Not the table the round is running on: sim.rules is that,
     * and a scenario changing a rule mid-round moves it and leaves this
     * alone. Held beside the identity because it is set and cleared with
     * it — a scenario attaching states its set and one detaching empties
     * it — rather than with the presentation, which the return to lobby
     * drops while the scenario is still attached.
     *
     * A manifest names each rule at most once, so the array holds every
     * rule there is and rows past the count name none. */
    ScnOpSetRule           scenarioRules[CTRL_SCENARIO_RULES_MAX];
    uint8_t                scenarioRulesCount;
    /* What the lobby was set to when a scripted map displaced it: the game
     * type gameScripted took the place of, the ranked flag a scripted round
     * cannot run under, and the AI policy and bot AI type that aiNone was
     * moved off. A commit with no scenario puts them back and empties them
     * again. preScenarioGameType is the one that says whether anything
     * is held: 0 is no game type, which no lobby is ever on, and is what
     * every lobby that has not had a scripted map committed into it reads. */
    gameType               preScenarioGameType;
    bool                   preScenarioRanked;
    uint8_t                preScenarioAiPolicy;
    aiType                 preScenarioAiType;
    /* True once a list that said needs_bots moved the lobby off aiNone.
     * The two above are taken at that raise, and put back as soon as the
     * list stops saying needs_bots (serverSimScenarioApplyLobbyRules). A
     * list that never touched the AI policy leaves it the host's. */
    bool                   preScenarioAiRaised;
    /* The settings a scenario's lobby block fixes (hidden_mines, time_limit,
     * start_delay), as the lobby had them when the fix first took hold. Each
     * Held flag says whether that setting is held now; the values beside it
     * come back when the fix goes (serverSimScenarioApplyLobbyFixes). */
    bool                   preScenarioMinesHeld;
    bool                   preScenarioHiddenMines;
    bool                   preScenarioTimeHeld;
    bool                   preScenarioTimeLimit;
    uint16_t               preScenarioTimeMinutes;
    int32_t                preScenarioGameLength;
    bool                   preScenarioDelayHeld;
    int32_t                preScenarioStartDelay;
    /* The same for the rest of the block: no_bots (the AI policy and the bot
     * AI type, held at none), classic mode, the three view policies, allies
     * in trees, the overview window, line of sight, positional sound and
     * smart pings. */
    bool                   preScenarioNoBotsHeld;
    uint8_t                preNoBotsAiPolicy;
    aiType                 preNoBotsBotAiType;
    bool                   preScenarioClassicHeld;
    bool                   preScenarioClassicMode;
    bool                   preScenarioViewHeld[VIEW_CATEGORY_COUNT];
    ViewPolicy             preScenarioViewPolicy[VIEW_CATEGORY_COUNT];
    bool                   preScenarioTreesHeld;
    bool                   preScenarioAlliesInTrees;
    bool                   preScenarioOverviewHeld;
    uint8_t                preScenarioOverviewWindow;
    bool                   preScenarioSightHeld;
    uint8_t                preScenarioLineOfSight;
    bool                   preScenarioSoundHeld;
    bool                   preScenarioPositionalSound;
    bool                   preScenarioPingsHeld;
    bool                   preScenarioSmartPingsOff;
    /* The brain a seat was seeded with, so a seat held without a bot in it
     * still knows what to run when something fields it. Empty means the
     * server's own. */
    char                   seatBrain[MAX_TANKS][SCN_PATH_MAX];
    /* The init table a seat was seeded with, so a seat held without a bot in
     * it still knows what its bot is built with. The countdown warms the
     * seat's runner with this, and a spawn that names the seat and carries no
     * table of its own is built with it, the way such a spawn takes the
     * seat's brain. No pairs means the same as no table. */
    ScnTable               seatInit[MAX_TANKS];

    /* Seats the warm pass has refused during this countdown, one bit per
     * slot. The answer cannot change while a countdown runs, so the bit
     * keeps the line naming the reason to one rather than one for each of
     * the 250 ticks that would otherwise reach the same seat again.
     * Cleared when a countdown starts. */
    uint16_t               warmSkippedSlots;

    /* What is left of a fill-rect that did not fit in one tick, and how
     * much of this tick's tile budget has been spent on one. The
     * rectangle is walked row by row, so what the next tick needs is the
     * column the rows start at, the two the walk ends on, and the square
     * it stopped at — the top row is behind the cursor by then and is
     * not kept. The op and serverSimScenarioDrainFill share the one
     * budget, so a fill started by a hook and a remainder drained after
     * it cannot together change more squares in a frame than the map
     * event buffer holds. Only fill queues, so there is one of these
     * rather than a list: a fill arriving while another is outstanding
     * is refused rather than replacing it. */
    bool                   scenarioFillPending;
    BYTE                   scenarioFillX0;
    BYTE                   scenarioFillX1, scenarioFillY1;
    BYTE                   scenarioFillTerrain;
    BYTE                   scenarioFillX, scenarioFillY;
    uint16_t               scenarioFillSpent;

    /* The ops a script has sent this tick, and how many of them were
     * messages or sounds: what SCN_OPS_PER_TICK and SCN_MSGS_PER_TICK are
     * held against. Handed back where the tile budget is, so an op sent
     * outside a tick altogether spends the next tick's allowance, as a
     * fill does. The host's own ops never touch them. */
    uint16_t               scenarioOpsSpent;
    uint16_t               scenarioMsgsSpent;

    /* Roster changes a scenario has asked for and the sim has not made
     * yet. Adding a bot builds a Lua VM and a ClientSim and removing one
     * tears them down, which is more than a frame should do on demand, so
     * both queue here and serverSimScenarioDrainRoster makes one of them a
     * tick. Spawns and removals share the one queue so they land in the
     * order they were asked for: a spawn into the seat a removal is about
     * to free must not overtake it. A ring, so a drain costs no shuffle. */
    ScnRosterQueueEntry    scenarioRoster[SCN_ROSTER_QUEUE_MAX];
    uint8_t                scenarioRosterHead;   /* the next one to drain */
    uint8_t                scenarioRosterCount;

    /* The last display list each script sent each panel, per destination,
     * so a subscriber registering mid-round is given what the panels
     * already hold. Every update replaces the whole list, so one list per
     * key is the whole of the state.
     *
     * The key is (panel id, destination, owner). A scenario giving each of
     * sixteen players its own panel is ordinary, and two scripts of the
     * round's list each keep their own panel, so none of them may
     * overwrite another. tick is the sim tick the list was stored at, which
     * is what refuses a second update for the same key in the same tick;
     * valid says a list has been stored at all, so a cleared store admits
     * an update at tick 0. */
    ScnPanelStore          scenarioPanels[SCN_PANEL_IDS][SCN_PANEL_TARGETS]
                                         [SCN_PANEL_OWNERS];

    /* Where the panel arm decodes an arriving list to find out whether it
     * decodes. It lives here to keep 7.7 KB off the funnel's frame, and
     * because a sim's working space belongs to the sim: nothing reads it
     * once the parse has answered, and two sims in one process each have
     * their own. */
    ScnPanelList           scenarioPanelScratch;

    /* A scenario's own score for each player slot and each team, as the
     * score op last set it. serverSimBuildRoundStatsSummary reads them for
     * the round's recap, and the join replay hands every valid row to a
     * subscriber that arrives mid-round. Player rows are keyed by a 0-based
     * slot, team rows by the team number, which runs 1..MAX_TANKS-1, so row
     * 0 of the team array names no team and is never written. */
    ScnScoreRow            scenarioPlayerScores[MAX_TANKS];
    ScnScoreRow            scenarioTeamScores[MAX_TANKS];

    /* Each map marker a scenario has up, by id, as the marker op last placed
     * it: a place or a follow sets the row and a clear empties it. Markers
     * have no expiry, so this is the whole of what the map shows, and the
     * join replay hands every valid row to a subscriber that arrives
     * mid-round. */
    ScnMarkerRow           scenarioMarkers[SCN_MARKERS_MAX];

    /* The status line each destination was last given, keyed the way the
     * panel store is (SCN_PANEL_TARGETS rows: everyone, the teams, the
     * slots), so a joiner is handed the line the round is showing. */
    ScnStatusRow           scenarioStatus[SCN_PANEL_TARGETS];
    /* The last write order handed to a status row. 0 = nothing written. */
    uint32_t               scenarioStatusSeq;

    /* Spectator roster enumerator (registered by the transport layer). Invoked
     * during sync-replay to emit one CTRL_SPECTATOR_SLOT per connected
     * spectator; NULL when no enumerator is registered. */
    SpectatorRosterEnumFn specRosterEnum;
    void                 *specRosterEnumCtx;

    /* Current-session lobby-chat catch-up buffer. Broadcast player chat
     * (CTRL_CHAT, destPlayer 0xFF) and spectator chat (CTRL_SPECTATOR_CHAT)
     * captured while the server is in lobby/countdown, cleared at game start,
     * capped at LOBBY_CHAT_BUFFER_MAX (oldest dropped). Replayed to a spectator
     * on its delayed->live drain-flip so it sees the lobby chat sent while it
     * was still finishing the delayed game; fresh joins get nothing. */
    ControlEvent lobbyChatBuffer[LOBBY_CHAT_BUFFER_MAX];
    int          lobbyChatCount;
};

BOLO_STATIC_ASSERT(offsetof(struct ServerSim, sim) == 0,
                   ServerSim_sim_must_be_first_member);

/* Bracket every call through sim->scenarioPolicy with these. They set and
 * clear inScenarioPolicy, which the op funnel's prelude reads: a policy
 * callback answers a question and must not write back through the funnel
 * while the engine is mid-operation. Declared here rather than on the
 * scenario surface because the call sites are the sim's own, not the
 * scenario's. */
void serverSimScenarioPolicyEnter(ServerSim *sim);
void serverSimScenarioPolicyLeave(ServerSim *sim);

/* Whether the scenario lets player ally with other: player is the one who
 * asked, or the one who joins the team, and other is the seat asked. Put to
 * the policy at a player's alliance request and accept
 * (server_command_dispatch.c) and when a rejoiner goes back to their old
 * team (serverSimRestoreRejoinTeam). Alliances a script makes itself
 * (set_team, spawning a bot onto a team, seating) are not asked. With no
 * policy, a policy with no opinion, or a seat out of range, the answer is
 * yes. Defined in server_sim_scenario.c. */
bool serverSimScenarioAllowsAlliance(ServerSim *sim, BYTE player, BYTE other);

/* Carry a queued fill-rect forward by whatever is left of this tick's
 * tile budget, then hand the budget back for the next tick. serverSimTick
 * calls it once a frame beside the scenario hook, after it, so a fill the
 * hook has just started and the remainder of an older one are paced out of
 * the same budget. Declared here rather than on the scenario surface: the
 * caller is the sim's own tick, not a scenario. */
void serverSimScenarioDrainFill(ServerSim *sim);

/* Forget an outstanding fill and hand its budget back. The rectangle names
 * squares on the map the fill was issued against, so once a different map is
 * installed under it — or the round it belongs to is over — those squares are
 * other ground and finishing the fill would paint terrain nobody asked for.
 * Called at the round boundaries in server_sim_round.c. Here rather than on
 * the scenario surface for the same reason as the drain, and beside it so the
 * one function knows every field the funnel keeps. */
void serverSimScenarioResetFill(ServerSim *sim);

/* Make one queued roster change. serverSimTick calls it once a running
 * frame, beside the fill drain: a spawn builds a Lua VM and a ClientSim
 * and a removal tears them down, so one a tick is the rate a script gets
 * whatever it asks for. The world is re-checked as the change lands — a
 * seat taken or freed since it was queued drops that entry rather than
 * stalling the ones behind it. Declared here rather than on the scenario
 * surface: the caller is the sim's own tick, not a scenario. */
void serverSimScenarioDrainRoster(ServerSim *sim);

/* Build a runner for one seat the lobby is holding, and park it. serverSimTick
 * calls it once a countdown frame: the countdown simulates nothing and runs
 * 250 frames against at most sixteen seats, so each build gets a frame to
 * itself and the round that follows finds every held seat's runner already
 * made — a wave fielding one resumes instead of building. Answers whether it
 * built one, so the pass is testable; a seat whose brain will not resolve is
 * skipped with a line and does not stop the seats after it. Declared here
 * rather than on the scenario surface for the same reason as the drain above:
 * the caller is the sim's own tick. */
bool serverSimWarmOneHeldSeat(ServerSim *sim);

/* Forget every queued roster change. The seats a queue names belong to the
 * round it was filled in, so a round that ends takes its queue with it
 * rather than spawning into the next one. Called at the game starts in
 * server_sim_round.c, beside the fill reset, and from serverSimResetGameWorld
 * at the return to the lobby (server_sim_round.c) and the empty reset
 * (server_lifecycle.c). Every bot's init table goes
 * back to the one it was added with here too, so a game.bot_init from the
 * round that is ending does not reach the next. */
void serverSimScenarioResetRoster(ServerSim *sim);

/* Forget what the scenario's ticks have cost so far. Called at the game starts
 * in server_sim_round.c, beside the server loop's own tick peak reset, so the
 * info a round shows is that round's. Declared here rather than on the
 * scenario surface: the caller is the sim's own round start. */
void serverSimScenarioResetTickStats(ServerSim *sim);

/* Forget every stored panel list, marker and score row. What a scenario was
 * presenting belongs to the round and the scenario that put it up, so both
 * the return to lobby and a detach drop the lot; a joiner arriving after
 * either is given nothing rather than the last round's panels. Called from
 * serverSimResetGameWorld, beside the fill and roster resets, and from the
 * detach arm of serverSimSetScenarioIdentity. */
void serverSimScenarioResetPresentation(ServerSim *sim);

/* Set where a running round's voice goes: true for every player, false for
 * the talker's allies alone. Does nothing when the value is unchanged;
 * otherwise records the change in the replay log and publishes
 * CTRL_VOICE_EVERYONE so every client can tell its player. The one writer of
 * scenarioVoiceEveryone: the game.set_voice_everyone op, the two round starts
 * in server_sim_round.c and the detach arm of serverSimSetScenarioIdentity. */
void serverSimSetScenarioVoiceEveryone(ServerSim *sim, bool on);

/* Hand the stored panel lists to a joining subscriber's callback, as the
 * events that published them: every script's latest list for every panel
 * and destination, each stamped with its script's owner. The recipient filters run on the delivery side
 * for a replayed event exactly as they do for a live one, so with
 * withTargeted this replays every list and lets the filter decide which of
 * them the joiner keeps.
 *
 * withTargeted false replays each script's everyone-addressed list of each
 * panel and nothing else. That is what the delayed spectator ring's control snapshot
 * asks for: a spectator belongs to no team and holds no slot, so the lists
 * held to one of either reach nobody down that path, and leaving them out
 * keeps the keyframe inside LOG_CONTROL_SNAPSHOT_MAX.
 *
 * Called from the sync replay in server_sim_control.c; declared here rather
 * than on the scenario surface because the caller is the sim's own join
 * path, not a scenario. */
void serverSimScenarioReplayPanels(
    ServerSim *sim,
    void (*deliver)(void *, const struct ControlEvent *),
    void *ctx,
    bool withTargeted);

/* Seat slot has moved from oldTeam to the team it is on now during a round.
 * For each panel and script where the old or the new team has a list, send
 * the seat the list a joiner on its new team would keep: the seat's own
 * list, else the new team's, else the everyone list, else an empty list.
 * Each goes as one CTRL_SCN_PANEL addressed to the seat alone. The store is
 * not written and nothing is recorded: the seat's view changes, the lists do
 * not. */
void serverSimScenarioResendPanelsForSeat(ServerSim *sim, BYTE slot,
                                          BYTE oldTeam);

/* Hand the markers up and the score rows set to a joining subscriber's
 * callback, as the events that published them: one CTRL_SCN_MARKER per
 * marker, then one CTRL_SCN_SCORE per player row and per team row. A
 * cleared marker is not replayed, since a joiner's markers start empty.
 *
 * withTargeted false leaves out the markers held to a team or a slot, for
 * the reason serverSimScenarioReplayPanels leaves out those lists. Scores
 * are broadcast and go either way. Called from the sync replay in
 * server_sim_control.c, beside the panel replay. */
void serverSimScenarioReplayMarkersAndScores(
    ServerSim *sim,
    void (*deliver)(void *, const struct ControlEvent *),
    void *ctx,
    bool withTargeted);

/* How many CTRL_SCENARIO_RULES fragments the set the attached scenario's
 * manifest holds needs. Never 0: an empty set is one fragment carrying no
 * rows, because an empty set is an answer and no event is a different one. */
uint8_t serverSimScenarioRulesFragCount(const ServerSim *sim);

/* Fill fragment `seq` of that set. Always fills: an attached scenario that
 * changes no rule states an empty set, which is a different thing from the
 * event not being sent. Whether to send it at all is the caller's question —
 * the publish sites and the sync replay each ask whether a scenario is
 * attached, and each walks seq from 0 to the fragment count. Declared here
 * rather than on the scenario surface because both callers are the sim's
 * own. */
void serverSimFillScenarioRulesEvent(const ServerSim *sim, uint8_t seq,
                                     struct ControlEvent *evt);

/* Fill a CTRL_PAUSE_STATE event with the pause state now: the flags, and the
 * reason and who of the game pause when it is on, else of the bot pause,
 * else SIM_PAUSE_REASON_NONE and SIM_PAUSE_WHO_NONE; the time left and the
 * countdown of a player's pause, the cooldown, the Pauses per player setting
 * and each slot's pauses left. Defined in server_sim_pause.c, which
 * publishes it on each change (see CTRL_PAUSE_STATE in control_event.h);
 * the sync replay in server_sim_control.c delivers it to a joiner while a
 * pause is on or the setting is above 0. */
void serverSimFillPauseStateEvent(const ServerSim *sim,
                                  struct ControlEvent *evt);

/* The lobby's ordered script list: what it holds and what it is told.
 *
 * serverSimSetScriptList replaces the whole list. count is held at
 * LOBBY_SCRIPT_LIST_MAX and a NULL entries pointer clears it. It records
 * only — the caller asks for the decision about what plays again and
 * publishes the result, as the CMD_SET_SCRIPT_LIST case does through
 * lobbyScenarioReselect.
 *
 * serverSimPublishScriptList sends the list as the chunks it needs, in order
 * and back to back, which is what lets the reader do without a fragment
 * number. Always at least one chunk: an empty list is a chunk with no
 * entries and final set, because a host that has cleared its list has
 * something to say.
 *
 * serverSimScriptListChunkCount and serverSimFillScriptListEvent are that
 * publish taken apart for the sync replay, which delivers rather than
 * publishes.
 *
 * What the list holds is read back through serverSimGetScriptCount and
 * serverSimGetScript, which are declared in the scenario header: whoever
 * owns the scenario reads the picks to decide what plays, so the sim is no
 * longer the only caller. The map's own script is read back from there
 * too. */
void serverSimSetScriptList(ServerSim *sim, const ScnDirEntry *entries,
                            int count);
void serverSimPublishScriptList(ServerSim *sim);
uint8_t serverSimScriptListChunkCount(const ServerSim *sim);
void serverSimFillScriptListEvent(const ServerSim *sim, uint8_t chunk,
                                  struct ControlEvent *evt);

BOLO_STATIC_ASSERT(MAX_TANKS <= 16, shadowCulledSlots_holds_one_bit_per_slot);

/* Per-recipient visibility region: the client's tank screen plus a screen for
 * each allied pillbox, base and tank the view policies let through. Shared by
 * the snapshot cull and the best-effort game-event cull. Sized for the worst
 * case — the tank plus every pill, base and other tank at once. */
#define MAX_VIEWPORTS (1 + MAX_PILLS + MAX_BASES + MAX_TANKS)

typedef struct {
    int minMX, maxMX, minMY, maxMY;
} ViewportRect;

/* Fill `out` (capacity maxOut) with clientIdx's tank screen plus one screen
 * per allied pillbox, base and tank that its category's ViewPolicy allows.
 * A client with no tank gets a screen at its last known position instead.
 * While a viewPolicyKey category is granting the item the client reports
 * watching, that item's screen is the only one it gets: key is one view at a
 * time, so the tank screen (and the last-known one behind it) is left out for
 * as long as it lasts. A bot recipient (serverSimIsBot) also gets a screen for
 * every allied pillbox whenever the pill policy is not viewPolicyOff, since a
 * bot never picks a pill view; human recipients never do. Returns the count,
 * which can be 0 (a slot that never had a tank, with every category off). */
int  serverSimBuildViewports(ServerSim *sim, BYTE clientIdx, ViewportRect *out, int maxOut);
bool inAnyViewport(const ViewportRect *vps, int count, int mx, int my);

/* The stepped east-west pan and the banded larger-axis distance a human
 * recipient is sent in place of a sound's map square (see Sound event payloads
 * in input_packet.h). Returns false when the sound is at or past SDIST_NONE on
 * either axis — the range cull both delivery paths apply — and true when it
 * is in range. *pan and *dist are written whatever it returns, so a caller
 * that deliberately skips the range cull (a tank hit on the recipient itself)
 * still has values to send. */
bool soundPanAndDist(int listenerMX, int listenerMY, int mx, int my,
                     int8_t *pan, uint8_t *dist);

/* One recipient's pick of a tick's sound events: the closest instance of
 * each sound id, already shaped for that recipient. The snapshot builder and
 * the UDP drain both fill one of these with soundPickOffer and then send
 * whatever it holds, so every rule about who hears what lives in
 * soundPickOffer alone.
 *
 * SOUND_PICK_TYPES is indexed by sound id; sndEffects has about 24 values. */
#define SOUND_PICK_TYPES 32
typedef struct {
    GameEvent ev[SOUND_PICK_TYPES];    /* the winner, shaped for the recipient */
    int       dist[SOUND_PICK_TYPES];  /* manhattan distance on the real squares */
    bool      has[SOUND_PICK_TYPES];
} SoundPick;

/* True for the three sound event types. */
bool soundEventIsSound(uint8_t type);

void soundPickInit(SoundPick *pick);

/* Offer one sim event to a recipient. Non-sound events, sounds the recipient
 * must not hear, and sounds farther than the one already held for that id are
 * left alone. listenerMX/MY is the recipient's tank square. With keepSquare
 * the held copy carries the real square; without it the middle two bytes are
 * rewritten to the pan and dist measured from the listener. positional is the
 * lobby's positional-sound setting: when false a positioned sound is written
 * with pan 0 and dist SDIST_SOFT (near) or SOUND_DIST_MAX (far). A sound with
 * no square and a keepSquare recipient are the same either way. */
void soundPickOffer(SoundPick *pick, const GameEvent *ev, BYTE recipient,
                    int listenerMX, int listenerMY, bool keepSquare,
                    bool positional);

/* True when an in-process recipient is sent a sound's real map square: only
 * a slot flagged through serverSimSetSoundSquares. A bot-manager bot is sent
 * the pan and dist a human is. */
bool serverSimRecipientKeepsSoundSquares(ServerSim *sim, BYTE playerNum);

/* Per-client copies of the terrain (clientKnownMap above). Seed points a
 * slot's handle at its storage and copies the live map into it; SeedAll does
 * every slot. Called wherever the real map is installed or replaced — sim
 * create, map load, lobby map change, round reset — and for one slot when a
 * player joins, so the copy a client is given always starts as the map the
 * server holds. */
void serverSimShadowSeed(ServerSim *sim, BYTE slot);
void serverSimShadowSeedAll(ServerSim *sim);

/* The same for one slot's record of the pill squares (clientKnownPillX/Y
 * above). Called from serverSimShadowSeed, so every point that seeds a slot's
 * terrain seeds its pill squares in the same breath. */
void serverSimPillShadowSeed(ServerSim *sim, BYTE slot);

/* The round-start copy of the terrain (roundStartMap above). Capture copies the
 * live map into it; it is called from serverSimShadowSeedAll, so every point
 * that installs a map takes a fresh copy and nothing else has to remember to.
 * SeedRoundStart starts one slot's copy from it instead of from the live map —
 * what the UDP join does for a slot joining a running game, so the blob
 * compressed from that copy carries the round-start terrain. With nothing
 * captured yet it falls back to the live-map seed, so a slot can never be
 * handed an empty map. */
void serverSimShadowCaptureRoundStart(ServerSim *sim);
void serverSimShadowSeedRoundStart(ServerSim *sim, BYTE slot);

/* The pill squares the round started on (roundStartPillX/Y above), captured and
 * handed out with the round-start terrain by the two calls above. With nothing
 * captured yet SeedRoundStart falls back to the live-list seed, so a slot can
 * never be handed empty squares. */
void serverSimPillShadowCaptureRoundStart(ServerSim *sim);
void serverSimPillShadowSeedRoundStart(ServerSim *sim, BYTE slot);

/* Write this tick's map changes into the copies the tick owns. Called once per
 * running frame from the tick core, after both half-steps have finished
 * filling mapEvents and before any transport drains them, so in-process
 * clients and bots track the same way UDP clients do. Culled slots are skipped
 * — the UDP drain writes those, one tile per event it actually queues. Apply
 * writes one tile into every slot's copy regardless of culling; it is what the
 * transport's test-only map-event injector calls, which stages a change
 * without a tick to carry it. ApplySlot writes the one slot. */
void serverSimShadowApply(ServerSim *sim, BYTE x, BYTE y, BYTE terrain);
void serverSimShadowApplySlot(ServerSim *sim, BYTE slot, BYTE x, BYTE y,
                              BYTE terrain);
void serverSimShadowTick(ServerSim *sim);

/* Write this tick's pill squares into the records the tick owns. Called from
 * serverSimShadowTick, so the pill squares and the terrain are written at the
 * same point in the frame. */
void serverSimPillShadowTick(ServerSim *sim);

/* Mark a reveal due for every slot on a pill that has been lifted into a tank.
 * The shadow tick does the same for a pill still carried when the frame ends;
 * this is for one lifted and put down again inside a frame, which it never
 * sees carried. Called at the lift itself, and again when the pill comparison
 * finds a record in a tank and tells the clients so. */
void serverSimPillShadowNoteCarried(ServerSim *sim, BYTE pillIdx);

/* Record, for every slot, that a pill a scenario has just put on the map is on
 * the square it was put on, with no reveal due. The add is announced to every
 * client with that square in it, in or out of sight, so it is what each of
 * them now holds. Without this a slot that cannot see the square goes on
 * holding whatever the index had before — the square and the reveal mark of a
 * pill since taken off the map, or nothing at all for an index the list has
 * only just grown to — and the next thing it is sent contradicts the add. */
void serverSimPillShadowNoteAdded(ServerSim *sim, BYTE pillIdx);

/* Which slots the tick skips (shadowCulledSlots above). The UDP transport owns
 * this: it marks a slot on join and unmarks it on disconnect. Nothing else
 * should set it — an unmarked slot is one whose client is handed every map
 * change, which is what every in-process client is. */
void serverSimSetShadowCulled(ServerSim *sim, BYTE slot, bool culled);
bool serverSimIsShadowCulled(const ServerSim *sim, BYTE slot);
uint16_t serverSimGetShadowCulledMask(const ServerSim *sim);

/* Diff a culled slot's copy of the terrain against the live map inside `vps`
 * and describe the difference as up to maxOut synthesized EVENT_MAP_CHANGE
 * events (data[0..2] = mx, my, live terrain). Every emitted tile is written
 * into the slot's copy before returning, so the caller must queue all of them
 * — that write-through is the record of what was sent, and it also means a
 * tile covered by two overlapping rects is only emitted once. Squares outside
 * the rects are left alone however stale they are: that staleness is the
 * standing record of what the client is still owed, and a later sweep with
 * rects over it is what pays it. Returns the number of events written. */
int  serverSimShadowSweep(ServerSim *sim, BYTE slot, const ViewportRect *vps,
                          int numVps, GameEvent *out, int maxOut);

/* Fill `out` with the live pill list, with each pill's square replaced by the
 * one that slot has actually been sent. Everything else — owner, armour,
 * inTank and the rest — is the live record and is public. Returns false, and
 * writes nothing, for a slot with no record yet; the caller then reads the
 * live list. */
bool serverSimGetPillsForSlot(ServerSim *sim, BYTE slot, struct pillsObj *out);

/* Is pill `pillIdx`'s square something this recipient is being shown? True
 * when the pill stands inside one of the rects the caller built for it. An
 * advantage brain is exempt, and so is a slot with no record yet — that slot's
 * checksum and blob read the live list, so its square has to go out real. */
bool serverSimPillPosVisible(ServerSim *sim, BYTE slot, BYTE pillIdx,
                             const ViewportRect *vps, int numVps);

/* Reshape one EVENT_PILL_UPDATE for a recipient. It is the only carrier for a
 * pill's armour, owner and in-tank flag between full syncs, so it is rewritten
 * and never dropped: the real square with the position-current bit set when the
 * recipient can see the pill, otherwise the square it already holds with the
 * bit clear — and the left-this-square bit set when the pill is on the map but
 * no longer on that square. */
void serverSimFogPillUpdateEvent(ServerSim *sim, BYTE slot, GameEvent *ev,
                                 const ViewportRect *vps, int numVps);

/* Does an EVENT_PING from `sender` reach `recipient`? A ping is a team
 * signal: the sender always sees its own, and so does anyone on the sender's
 * lobby team or in an alliance with it. Team 0 is "unassigned", not a team, so
 * a teamless sender pings only for itself. The single source of truth for both
 * copies of the delivery filter — the per-client snapshot build in
 * server_sim_snapshot.c and the UDP drain in transport_udp_server.c. */
bool serverSimPingReachesClient(ServerSim *sim, BYTE recipient, BYTE sender);

/* Buffer any pings accepted since the last drain (recorded in pendingPing) into
 * the per-frame event buffer, then clear their pending flags. Called at the top
 * of a running serverSimTick, right after the event buffer is cleared: the
 * CMD_PING arm runs during packet receive, before that clear, so it records the
 * ping instead of buffering it and this is the single point at which an
 * EVENT_PING enters sim->events. A ping therefore survives to the UDP event
 * drain that runs after the tick, and is delivered exactly once.
 *
 * A ping the frame's event buffer has no room for keeps its pending flag and
 * is buffered by a later tick instead of being dropped: EVENT_PING is a
 * reliable event and its sender was already told CMD_OK. */
void serverSimFlushPendingPings(ServerSim *sim);

/* Return every slot's smart-ping state to what a fresh sim has: the pings
 * accepted but not yet buffered, and the rate limiter that governs them.
 * Called wherever a round starts, because sim->tick restarts at 0 there. A
 * stamp left over from the last round is a tick number on a clock that has
 * since been rewound, so the new round's clock walks back through it: the
 * arm measures "now + 1 - stamp" against a ping sent minutes ago in another
 * round and refuses one the player is entitled to. One call, so the pending
 * record and the limiter that produced it can never be cleared apart. */
void serverSimResetPingState(ServerSim *sim);

/* Take one from bot `slot`'s order status allowance. False when it is used
 * up. */
bool serverSimBotOrderTakeAllowance(ServerSim *sim, BYTE slot);

/* Buffer the order statuses accepted since the last tick, each bot's oldest
 * first. Called right after serverSimFlushPendingPings, for the same reason.
 * One the event buffer has no room for waits for a later tick. */
void serverSimFlushPendingBotOrders(ServerSim *sim);

/* Drop every waiting order status and give every bot its full allowance.
 * Called with serverSimResetPingState where a round starts. */
void serverSimResetBotOrderState(ServerSim *sim);

/* Player `slot` has left: drop the statuses it was sending and the ones
 * waiting for it, so the next player in the slot gets neither. */
void serverSimForgetBotOrders(ServerSim *sim, BYTE slot);

/* serverSimGetCompressedMap over one slot's copy of the terrain and its record
 * of the pill squares, with the live bases and starts. The blob a client
 * downloads on join or resync comes from here, so it carries the terrain and
 * the pill list that client's snapshot checksum is computed over. Returns the
 * compressed length, or 0 if the blob does not fit outputCap bytes — nothing is
 * written past that capacity.
 *
 * It also writes the slot's terrain record. For each pillbox that has left the
 * square the slot holds for it, the record takes what the client's map loader
 * will leave on that square (road for a wall, half-wall, river or deep sea, and
 * no mine), so the catch-up sweep sends the live terrain there once the square
 * is in the slot's view. The record is left as it was when 0 is returned. A
 * caller must send the blob it is given, or the record no longer says what the
 * client holds. */
int  serverSimGetCompressedMapFor(ServerSim *sim, BYTE slot, BYTE *output,
                                  int outputCap);

/* Stamp the proximity clocks the viewPolicyDecay categories read: for every
 * connected player with a live tank, every pill/base/tank within
 * VIEW_DECAY_NEAR_TILES map squares of it. Only categories set to
 * viewPolicyDecay are walked. Called once per running half-step from the tick
 * core in server_sim_tick.c. */
void serverSimUpdateViewDecay(ServerSim *sim);

/* Re-check every connected player's reported view (viewKind/viewTarget) and
 * reset it to VIEW_KIND_TANK when the claimed target no longer earns a view:
 * the category is viewPolicyOff, the target is out of range or no longer
 * qualifies (allied / alive / not carried), or — under viewPolicyDecay — the
 * viewer's proximity clock for it has expired. There is no server→client
 * event: the rect simply stops being built and the client exits the view on
 * its own. Called once per running half-step alongside
 * serverSimUpdateViewDecay. */
void serverSimValidateViewTargets(ServerSim *sim);

/* Pick the ally `clientIdx` should watch, stepping away from `from` (the ally
 * it is watching now, or VIEW_CYCLE_FROM_NONE) in `direction`, a
 * ViewCycleDirection. Only allies that recipient may watch right now are
 * offered — the same rule serverSimValidateViewTargets keeps a view on — so an
 * ally that is dead, not allied, absent, in a switched-off category or, under
 * viewPolicyDecay, past its proximity window can never be chosen. On success
 * writes the ally's player number to *outTarget and its current map square to
 * *outMapX / *outMapY and returns true. Returns false, writing nothing, when
 * there is nothing to watch; that is a normal answer, not an error. Takes
 * clientIdx explicitly because the players.c ally helpers read the watcher
 * from sim->viewPlayer, a single per-GameSim field: driving them per
 * recipient would mean overwriting that field for each one. */
bool serverSimPickAlly(ServerSim *sim, BYTE clientIdx, uint8_t direction,
                       uint8_t from, BYTE *outTarget, BYTE *outMapX,
                       BYTE *outMapY);

/* Fill `out` with base `baseIdx0`'s (0-based) current shells/mines/armour as an
 * EVENT_BASE_STOCK (data[0]=baseIdx0, data[1]=armour, data[2]=shells,
 * data[3]=mines). */
void serverSimBuildBaseStockEvent(ServerSim *sim, BYTE baseIdx0, GameEvent *out);

/* If `closest` (1-based, or BASE_NOT_FOUND) differs from the recipient's last
 * recorded closest base, fill `out` with that base's current stock as an
 * EVENT_BASE_STOCK and return true; always updates the recorded value.
 * Returns false (no event) when unchanged or BASE_NOT_FOUND. */
bool serverSimTakeClosestBaseStock(ServerSim *sim, BYTE recipient, BYTE closest, GameEvent *out);

/* Compute `recipient`'s closest neutral/allied base and, when it has just
 * changed, take its arrival base-stock push via serverSimTakeClosestBaseStock.
 * Returns true and fills `out` when a push should be delivered. The local
 * (in-process) transport calls this after building a snapshot: unlike the UDP
 * path it has no event channel to drain, and the snapshot build no longer
 * emits the push (it shared sim state across clients). Bots are excluded, as
 * in the build — they read base stock via the periodic full sync. */
bool serverSimTakeArrivalBaseStock(ServerSim *sim, BYTE clientIdx, GameEvent *out);

/* World-unit ceiling for selecting `client`'s closest base when gating which
 * base's stock to send. Wider than the client's display range (BASE_STATUS_RANGE)
 * by an RTT-sized margin so the stock is cached before the client's display
 * switches to that base. See the definition for the margin formula. */
WORLD serverSimClosestBaseSendRange(const ServerSim *sim, BYTE client);

/* Server-side handler for PACKET_GAME_VOTE_TOGGLE. T2 because the only
 * legitimate callers are the two transport-layer dispatch sites — the
 * UDP wire handler (src/server/transport_udp_server.c) and the
 * in-process local-transport handler (src/bolo/transport_local.c).
 * GUI code reaches it indirectly via clientSimNetSendGameVoteToggle on
 * the T1 surface. */
void serverSimGameVoteToggle(ServerSim *sim, uint8_t playerNum,
                             uint8_t kind, uint8_t toggleMode);

/* Compute how many posHistory entries to rewind hit-detection for a fired
 * input. When viewTick is known (non-zero, not ahead of simTick), rewind the
 * real view age: (simTick - viewTick) server ticks / 2 = posHistory entries
 * (history records once per game tick = 20ms). Otherwise fall back to the
 * ping-based estimate (pingMs/2 + interp buffer). Result is clamped to
 * LAG_COMP_MAX_TICKS. viewTick is client-supplied, but so is pingMs today, so
 * the trust model is unchanged and the cap bounds any abuse. T2 so the unit
 * test can include and drive it directly. */
uint8_t serverSimComputeLagCompTicks(uint32_t simTick, uint32_t viewTick,
                                     uint16_t pingMs);

/* log_PlayerLag write policy. A slot gets a record about once a second
 * (LAG_LOG_INTERVAL_TICKS server ticks), when its RTT moves by
 * LAG_LOG_RTT_STEP_MS or more, when its rewind moves by LAG_LOG_REWIND_STEP
 * entries or more, and at every anchor (the round's first entry and each
 * entry that carries a snapshot). written is false when the slot has no
 * record since it connected, which makes a record due. T2 so the unit test
 * can drive it directly. */
#define LAG_LOG_INTERVAL_TICKS 100  /* 1 s of 10 ms server ticks */
#define LAG_LOG_RTT_STEP_MS    20
#define LAG_LOG_REWIND_STEP    2
bool serverSimLagLogDue(bool written, uint32_t lastTick, uint16_t lastRttMs,
                        uint8_t lastRewind, uint32_t tick, uint16_t rttMs,
                        uint8_t rewind, bool anchor);

/* The fewest server ticks between two change-driven log_PlayerLag records
 * for one slot: 10 server ticks, which is 5 log entries. A client that
 * flaps its view tick would otherwise get a record in every entry. */
#define LAG_LOG_MIN_GAP_TICKS  10

/* What serverSimLogTick calls for each slot. TRUE when a record is to be
 * written now. The first record, an anchor, the once-a-second record and a
 * tick that went back are written at once, as serverSimLagLogDue says. A
 * change (an RTT or rewind step) is written at once only when
 * LAG_LOG_MIN_GAP_TICKS have passed since the last record. A change inside
 * the gap sets *pending, and the slot's values at the end of the gap are
 * then written, so the log always gets the latest state. The caller clears
 * *pending when it writes a record. */
bool serverSimLagLogStep(bool written, uint32_t lastTick, uint16_t lastRttMs,
                         uint8_t lastRewind, bool *pending, uint32_t tick,
                         uint16_t rttMs, uint8_t rewind, bool anchor);

/* Test/inspection accessor: pointer to slot's round stats, or NULL if
 * slot >= MAX_TANKS. */
const PlayerRoundStats *serverSimGetRoundStats(const ServerSim *sim, BYTE slot);

/* computeAwards / roundStatsApplyRecord — the shared derivation over the
 * public record/stats types — are declared in round_stats_derive.h. */

/* Build the curated end-of-round summary (per-connected-slot scoreboard
 * rows + computed awards) from the finalized accumulator. wbnLogKey is
 * left empty. Reads sim->roundStats / playerConnected; touches no state. */
void serverSimBuildRoundStatsSummary(ServerSim *sim, RoundStatsSummary *out);

#endif /* SERVER_SIM_INTERNAL_H */
