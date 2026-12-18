/*
 * The Bot Host inside a WinBolo client.
 *
 * Each player's client (the game and WinBoloHeadless) runs a Bot Host of
 * its own while it is in a game on a dedicated server, so the server can
 * move its bots' brains onto the players' computers. The host is the
 * WinBoloBotHost program's code (bothost_main.c, built a second time by
 * bothost_embed.c), run on a thread of its own inside the client. It serves
 * the one server the player is on, opens no listen port, and joins with the
 * ticket the server sent the player (CTRL_BOT_HOST_TICKET) in place of a key.
 * The server takes it only while the player is connected and drops it, with
 * every bot on it going back to the server, when the player leaves.
 *
 * botHostEmbedService (bothost_embed_service.c) is what the clients call
 * once a frame: it starts the host when a ticket comes and stops it when
 * the player leaves.
 */
#ifndef BOTHOST_EMBED_H
#define BOTHOST_EMBED_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ClientSim;

typedef struct {
    const char    *serverHost;   /* the server's address, as the player joined */
    uint16_t       serverPort;
    uint8_t        player;       /* the player's number */
    const uint8_t *ticket;       /* BOT_HOST_TICKET_LEN bytes */
    const char    *brain;        /* the server's bot brain, for its capacity */
    const char    *name;         /* the host's name: the player's name */
    const char    *cacheDir;     /* where the server's brain files are kept */
    int            slots;        /* > 0: offer this many; 0: the capacity */
    double         recordMinFreeGb; /* 0: the default (50) */
} BotHostEmbedConfig;

typedef struct {
    bool running;    /* the host's thread runs */
    bool connected;  /* the server took the host */
    bool refused;    /* the server refused it */
    int  slots;      /* the bots it offers to run */
    int  bots;       /* the bots it runs now */
    bool sameServer; /* the server is on this computer: the host is
                      * stopped for this join (CTRL_BOT_HOST_SAME_SERVER) */
    bool consentAsking; /* the server wants to send its own bot code and
                         * waits for the player's answer
                         * (botHostEmbedConsentAnswer) */
} BotHostEmbedStatus;

/* The player's answer, for one join, to a server that wants to send its
 * own bot code (brain files that differ from the install). Asked only by a
 * client built without WINBOLO_BOTHOST_OFFICIAL_ONLY. Until the player
 * says yes, nothing is downloaded, no brain code runs and the host offers
 * 0 slots. */
#define BOT_HOST_EMBED_CONSENT_NONE   0
#define BOT_HOST_EMBED_CONSENT_ASKING 1
#define BOT_HOST_EMBED_CONSENT_YES    2
#define BOT_HOST_EMBED_CONSENT_NO     3

/* Start the host (a running one stops first). Main thread only. */
bool botHostEmbedStart(const BotHostEmbedConfig *cfg);
/* Stop the host and wait for its thread. tellServer: each bot connection
 * and the host itself send their quit, so the server takes the bots back at
 * once; false only for a program that ends next (a crash test). */
void botHostEmbedStop(bool tellServer);
bool botHostEmbedRunning(void);
/* Remove the brain session folders under cacheDir that an earlier run left
 * (marked, and no running client holds their lock). */
void botHostEmbedSweepSessions(const char *cacheDir);
void botHostEmbedGetStatus(BotHostEmbedStatus *out);
/* The player's Max bots (bothost_optout.h): 0 to 16, or
 * BOT_HOST_MAX_AUTO for the brain's answer. It is this computer's ceiling:
 * a server with dynamic slots may raise its bots up to it (an older server
 * gets at most the brain's answer). 0: no host at all (botHostMaxRunsHost):
 * botHostEmbedService does not start it, and stops a running one, so the
 * server takes its bots back. Lowered below the bots it runs: the server
 * moves them, else
 * holds them. It holds across a start and a stop; the client reads it from
 * its config at start and the lobby's Max bots box sets it. Main thread
 * only. */
void botHostEmbedSetMax(int max);
int  botHostEmbedGetMax(void);
/* The player's Keep CPU free (bothost_optout.h): the free CPU percent,
 * 5 to 75, this computer's host asks the server to keep while it adds
 * bots; 0 for none, so the server keeps its -bothost-client-reserve-pct.
 * It holds across a start and a stop, and a change goes to the server at
 * once, so its next raise or step down uses it. The client reads it from
 * its config at start and the lobby's Keep CPU free box sets it. Main
 * thread only. */
void botHostEmbedSetReserve(int pct);
int  botHostEmbedGetReserve(void);
/* The client's main-thread game tick and drawing time of one frame, in ms
 * (not the wait for the frame rate). Once a frame on the main thread. The
 * host keeps its moving average (the weight of its own tick average) and
 * leaves that much of each tick for the client in the bots' budget. */
void botHostEmbedSetClientFrameMs(double ms);
/* The player's answer while BotHostEmbedStatus.consentAsking: yes, the
 * host takes the server's code for this join; no, it offers 0 slots for
 * this join. Main thread. */
void botHostEmbedConsentAnswer(bool yes);
/* on (-bothost-record): the host may record its bots' brains for a
 * -brain-debug server. Off by default. Read when the host starts. */
void botHostEmbedSetRecord(bool on);
/* True when this client was built with WINBOLO_BOTHOST_OFFICIAL_ONLY: its
 * host runs only the brains of its own install. */
bool botHostEmbedOfficialOnly(void);
/* True when this program has the shipped-brain table compiled in
 * (WINBOLO_BRAIN_SHIPPED_TABLE: an official-only build). */
bool botHostEmbedShippedTable(void);
/* The slots offered before the brain's own answer is known. */
int botHostEmbedDefaultSlots(void);

/* ---- The host on a thread of this program (bothost_main.c) ------------
 *
 * The functions above that start, stop, read or tell the host choose
 * between a child process (WinBoloBotHost --embed-child, see
 * src/bothost_child/bothost_child.h) and the host on a thread of this
 * program. These are the thread's. The child runs them too, in its own
 * process. */
bool botHostInprocStart(const BotHostEmbedConfig *cfg);
void botHostInprocStop(bool tellServer);
bool botHostInprocRunning(void);
/* The host thread's progress count: it changes on each pass of the host's
 * loop and around each long step. One that stops changing while the thread
 * runs means a stuck bot loop (botHostChildStallStep). */
uint32_t botHostInprocProgress(void);
void botHostInprocGetStatus(BotHostEmbedStatus *out);
void botHostInprocSetMax(int max);
void botHostInprocSetReserve(int pct);
/* One frame time of the client, in ms (botHostEmbedSetClientFrameMs): it
 * goes into the moving average, which is set for the host here and
 * returned, in us, 0 to 1 s. Main thread only. */
int  botHostInprocAddClientFrameMs(double ms);
/* The client's frame time, in us, already averaged: a child's "frame"
 * line. */
void botHostInprocSetClientFrameUs(int us);
/* The server's bots now run brain name ("" for none), for the same ticket:
 * the host's thread takes it and works out its offer, its capacity answer
 * and, in release mode, the brain it runs for them again. False, and no
 * change, for a name that is not a safe brain folder name. Any thread. */
bool botHostInprocSetBrain(const char *name);
void botHostInprocConsentAnswer(bool yes);
void botHostInprocSetRecord(bool on);
/* on: run only the install's brains, as a client built with
 * WINBOLO_BOTHOST_OFFICIAL_ONLY does (the child's --official-only). It can
 * only add the rule. Before the host starts. */
void botHostInprocSetOfficialOnly(bool on);
/* on (--ds-child): the dedicated server's own child. It joins with the
 * server's secret (JOIN_BOT_HOST_DS_CHILD_MARK; the ticket bytes), takes
 * the server's brain code with no question, and has no player's limits
 * (the init token list, the full-map rule). Before the host starts. */
void botHostInprocSetDsChild(bool on);
/* on (--lockstep): the brains think once for each new snapshot from the
 * server, so the server can wait for their moves each tick. Off: a think
 * every 20 ms by the clock. Before the host starts. */
void botHostInprocSetLockstep(bool on);
/* The server's own brain options, passed on to its child: the brain
 * threads (0: the default), the Lua seed, no budget kill (the 1000 ms
 * budget) and the tier pin (0: none). Before the brain threads start. */
void botHostInprocSetBrainOptions(int threads, bool haveLuaSeed, long luaSeed,
                                  bool noBudgetKill, int brainTier);

/* ---- The clients' side (bothost_embed_service.c) ---------------------- */

typedef struct {
    bool        disabled;    /* never host (a test option) */
    int         slots;       /* > 0: a fixed slot count (a test option) */
    const char *cacheDir;    /* NULL: the default under the prefs folder */
    /* Run the host on a thread of this program, not as a child process
     * (WinBoloBotHost --embed-child). Off by default: the child runs, and
     * the thread is used only when the child cannot start. */
    bool        inProcess;
    /* The child's limits (bothost_child.h): < 0 the default, 0 off. */
    int         childMemMb;
    int         childCpuPct; /* Windows only */
    /* Run the child with no file sandbox and with its own network (the
     * config's "Child File Sandbox" = No, --bothost-no-sandbox). Off by
     * default: in the sandbox, and with no sandbox no bots. */
    bool        childNoSandbox;
} BotHostEmbedSettings;

/* Settings with every default: hosting on, as a child, default limits. */
void botHostEmbedSettingsDefaults(BotHostEmbedSettings *settings);
void botHostEmbedSetSettings(const BotHostEmbedSettings *settings);
/* The game's config file keys (section "BOT HOST"):
 *   "Run As Child Process"     Yes (default) / No
 *   "Child Memory Limit MiB"   4096 (default); 0 off
 *   "Child CPU Limit Percent"  75 (default), a part of the whole machine,
 *                              Windows only; 0 or 100 off
 *   "Child File Sandbox"       Yes (default) / No: the child's OS file
 *                              sandbox and no network (bothost_child.h)
 * Read once, after the prefs file is open. */
void botHostEmbedLoadPrefs(void);

/* Once a frame on the main thread, with the player's ClientSim of a
 * network game, or NULL when there is none (the menu, a local game). It
 * starts the host when the server's ticket comes and stops it when the
 * player leaves the game, or when a new ticket replaces the old one. */
void botHostEmbedService(struct ClientSim *cs);

/* Stop at once: the player quits the game. */
void botHostEmbedLeave(const char *why);

#ifdef __cplusplus
}
#endif

#endif /* BOTHOST_EMBED_H */
