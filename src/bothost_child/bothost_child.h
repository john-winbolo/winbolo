/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The built-in Bot Host as a child process.
 *
 * The game's own Bot Host (bothost_embed.h) can run in the game's process,
 * on a thread, or in a child process: WinBoloBotHost started with
 * --embed-child. The child runs the same code the thread runs (the ticket
 * join, official-only brains, the consent question, the player's Max bots,
 * the capacity answer, the recording rules) and connects to the server the
 * normal way. A brain crash or a stuck brain then stops only the child, and
 * the operating system limits the child's memory and CPU:
 *
 *   Windows: a job object with KILL_ON_JOB_CLOSE, one process only (no
 *            grandchildren), a memory limit and a CPU rate hard cap; the
 *            child starts at BELOW_NORMAL priority with no console window.
 *   Linux:   RLIMIT_AS, nice +10, PR_SET_PDEATHSIG = SIGKILL.
 *   macOS:   RLIMIT_AS (macOS does not apply it well), nice +10.
 *   All:     the child ends when its stdin pipe from the game closes
 *            (--exit-on-stdin-close), so it never runs on without the game.
 *
 * The file sandbox (on by default; BotHostChildSandbox). Two layers: the
 * Lua sandbox inside the OS sandbox. The Lua sandbox is always on in the
 * child. A brain that got out of it can still read only the program's
 * folder (with the install's brains) and the system's libraries, and
 * write only the Bot Host's cache folder (the received brains, the
 * recordings and the print2 logs). It has no network at all: the game
 * sends the child's datagrams for it (the relay below), to the game's
 * server only.
 *   Windows: an AppContainer with no capabilities, inside the job object.
 *            The container's SID is granted read or write on the folders
 *            with ACLs. One container profile per install, used again.
 *   Linux:   Landlock (read on the needed folders, read and write on the
 *            cache folder), PR_SET_NO_NEW_PRIVS and a seccomp filter that
 *            refuses socket(), io_uring, ptrace and signals to other
 *            programs, all set between the fork and the exec.
 *   macOS:   sandbox_init_with_parameters with a profile of the same
 *            folders and no network, at the start of the child's main.
 * When the sandbox cannot be set up, the game runs no bots for that game:
 * no brain runs in a child without its sandbox. The same holds for every
 * other failure of a sandboxed child (no WinBoloBotHost, a failed start
 * at any step, a hello that does not match, no hello in time, the restart
 * limit): this computer then takes no bots, and the host never runs in
 * the game's own process in its place (botHostChildFailRule). Only the
 * user's switches (the config's "Run As Child Process" = No or "Child
 * File Sandbox" = No, --bothost-inproc, --bothost-no-sandbox) and the
 * builds with no child (Web, Android) run brains with no OS sandbox.
 *
 * The game and the child talk in lines of text:
 *   game to child (stdin):  "ticket <hex>", "max <n>" (Max bots: -1 for
 *                           the brain's answer, 0 to 16), "reserve <n>"
 *                           (Keep CPU free, 5 to 75; 0: none picked),
 *                           "consent 0|1",
 *                           "quit"; in the sandbox also "cpu <idle>
 *                           <total>" once a second, and "saltanswer
 *                           <salt hex> <hash hex>|none" for each
 *                           "saltask"
 *   child to game (stdout): "hello <protocol> official=0|1 fullmap=0|1
 *                           table=0|1",
 *                           then "status <running> <connected> <refused>
 *                           <slots> <bots> <sameServer> <consentAsking>"
 *                           on each change and once a second; in the
 *                           sandbox also "saltask <salt hex>" for each
 *                           same-computer salt a server sends: the
 *                           game holds the machine id and gives the
 *                           answer; the child never has the id.
 * The child's stderr goes to a log file (bothost-child.log in the WinBolo
 * per-user folder, or WINBOLO_BOTHOST_CHILD_LOG; the three runs before it
 * are .1, .2 and .3).
 *
 * The relay (in the sandbox): two more pipes carry binary frames,
 *   [type u8][socket u8][body length u16, low byte first][body]
 * OPEN and CLOSE have no body; SEND (child to game) and RECV (game to
 * child) have the address (IPv4 4 bytes and port 2 bytes, both in network
 * order) and then the datagram. The game opens one real UDP socket for
 * each of the child's sockets, so the server sees one address for each,
 * as before. It sends only to the server it knows and passes on only what
 * comes from that server.
 *
 * Files:
 *   bothost_child.c         arguments, the line and relay codecs, the
 *                           restart counter
 *   bothost_child_win.c     the process, the job object and the
 *                           AppContainer (Windows)
 *   bothost_child_posix.c   the process, Landlock and seccomp (Linux and
 *                           macOS)
 *   bothost_child_relay.c   the game's side of the relay
 *   bothost_child_client.c  the game's side: start, poll, stop
 *   bothost_child_main.c    the child's side (in WinBoloBotHost), with its
 *                           side of the relay and the macOS sandbox
 *
 * Desktop only (Windows, Linux, macOS). Web and Android have no built-in
 * Bot Host (bothost_embed_stub.c) and compile none of this.
 */
#ifndef BOTHOST_CHILD_H
#define BOTHOST_CHILD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>   /* FILE, for botHostChildGetLine */

#ifdef __cplusplus
extern "C" {
#endif

/* The line protocol's version, in the child's hello. 2: fullmap= in the
 * hello, the sandbox lines and the relay. 3: the dedicated server's child
 * (--ds-child, --lockstep and the brain options). 4: "max <n>" (Max
 * bots) in place of "withhold 0|1". 5 also gained "reserve <pct>" (Keep
 * CPU free) without a new number. 6: "frame <us>" (the client's frame
 * time) and "brain <name>" (the server's bots' brain changed). */
#define BOT_HOST_CHILD_PROTOCOL 6
/* The largest protocol number a hello may give; a larger one is not read. */
#define BOT_HOST_CHILD_PROTOCOL_MAX 65535

/* The limits' defaults. 0 turns a limit off. Values to confirm. */
#define BOT_HOST_CHILD_DEFAULT_MEM_MB   4096
#define BOT_HOST_CHILD_DEFAULT_CPU_PCT  75   /* Windows only */

/* A child that ends by itself during a game is started again at most this
 * many times for that game, each after this wait. */
#define BOT_HOST_CHILD_MAX_RESTARTS     3
#define BOT_HOST_CHILD_RESTART_WAIT_MS  2000u

/* The child's exit codes. */
#define BOT_HOST_CHILD_EXIT_OK       0  /* it was told to stop */
#define BOT_HOST_CHILD_EXIT_ARGS     1  /* bad arguments */
#define BOT_HOST_CHILD_EXIT_START    2  /* the host did not start */
#define BOT_HOST_CHILD_EXIT_REFUSED  3  /* the server refused the host */
#define BOT_HOST_CHILD_EXIT_NO_MEM   4  /* --test-alloc-mb: memory refused */
#define BOT_HOST_CHILD_EXIT_SANDBOX  5  /* it is not in its sandbox */
#define BOT_HOST_CHILD_EXIT_DENIED   6  /* a --test-* access was refused */
#define BOT_HOST_CHILD_EXIT_STALLED  7  /* its bot loop stopped (a crash) */

#define BOT_HOST_CHILD_MAX_ARGS 64

/* A child that has not said hello this long after its start is ended
 * (in the sandbox: no bots for this game). The child waits the same time
 * for its ticket: its clock starts after the game's, so the game always
 * gives up first and says why. The game's clock starts after the spawn
 * (botHostChildClientStart), so the prepare thread's copy of the program
 * is not in it. */
#define BOT_HOST_CHILD_HELLO_WAIT_MS 15000u
/* After its hello the child writes a status line at least once a second.
 * One that sends none this long runs but does nothing (it hangs): it is
 * ended and counts as a crash. Ten times the child's interval, so a slow
 * computer or a busy game is not taken for a hang. */
#define BOT_HOST_CHILD_STATUS_WAIT_MS 10000u
/* True when the last hello or status line, at lastMs, is
 * BOT_HOST_CHILD_STATUS_WAIT_MS or more before nowMs (the 32-bit time
 * wraps). */
bool botHostChildStatusLate(uint32_t lastMs, uint32_t nowMs);

/* The child's watch on its own bot loop. The status lines come from the
 * child's main thread, which runs on while the host's thread is stuck (a
 * brain think that never returns), so the game cannot see that. The main
 * thread reads the host's progress count (botHostInprocProgress) each pass:
 * when it has not changed for BOT_HOST_CHILD_STALL_MS of the main thread's
 * own running time, the child writes one log line and ends with
 * BOT_HOST_CHILD_EXIT_STALLED, which the game counts as a crash. Each pass
 * counts at most BOT_HOST_CHILD_STALL_PASS_MS, so a computer that slept
 * (one long pass) does not end it. */
#define BOT_HOST_CHILD_STALL_MS       20000u
#define BOT_HOST_CHILD_STALL_PASS_MS  100u

typedef struct {
    bool     have;      /* progress holds a reading */
    uint32_t progress;  /* the last count read */
    uint32_t stillMs;   /* running time since it last changed */
} BotHostChildStall;

void botHostChildStallInit(BotHostChildStall *s);
/* One pass of the main thread, passMs after the last: true when the loop
 * has stalled. */
bool botHostChildStallStep(BotHostChildStall *s, uint32_t progress,
                           uint32_t passMs);
/* How long a kill waits for the child to end. A child that has not ended
 * by then is reaped later (botHostChildClientPoll), so no caller waits
 * longer than this for a kill. */
#define BOT_HOST_CHILD_KILL_WAIT_MS 100u
/* The longest botHostChildKillWait waits for a killed child to end, so a
 * child the system holds cannot freeze the dedicated server. */
#define BOT_HOST_CHILD_KILL_WAIT_MAX_MS 5000u
/* The "saltask" lines the game answers for one child; more get "none".
 * As many as a host answers for one connection
 * (BOT_HOST_SALT_MAX_PER_CONN): a child cannot get more hashes of this
 * computer's id than a server can. */
#define BOT_HOST_CHILD_MAX_SALT_LINES 32
/* The longest a child waits for the game's "saltanswer". */
#define BOT_HOST_CHILD_SALT_WAIT_MS 1000u

/* The longest line either way, with its newline. */
#define BOT_HOST_CHILD_LINE_MAX 200

/* One line from in into out (outSize bytes, its end included), with no
 * newline (and no carriage return). Returns 1 for a line, 0 for a line too
 * long for out (it is read to its newline and dropped, so it does not come
 * back as two lines), -1 at the end of in. */
int botHostChildGetLine(FILE *in, char *out, size_t outSize);

/* ---- Arguments ------------------------------------------------------- */

/* What the game's host would use in-process; the child gets the same. */
typedef struct {
    const char *serverHost;
    uint16_t    serverPort;
    uint8_t     player;
    const char *brain;
    const char *name;
    const char *cacheDir;
    int         slots;            /* > 0: a fixed slot count; 0: capacity */
    bool        record;           /* -bothost-record */
    double      recordMinFreeGb;  /* 0: the default */
    bool        officialOnly;     /* the game's WINBOLO_BOTHOST_OFFICIAL_ONLY */
    bool        shippedTable;     /* the game has the shipped-brain table */
    const char *cpuSpeedFile;     /* the stored CPU speed result; NULL: none */
    /* The dedicated server's own child (ds_bot_child.h); all off for a
     * player's child. */
    bool        dsChild;          /* --ds-child: join with the server's
                                   * secret (JOIN_BOT_HOST_DS_CHILD_MARK) */
    bool        lockstep;         /* --lockstep: think once per snapshot */
    int         threads;          /* --threads N; 0: the default */
    bool        haveLuaSeed;      /* --brain-lua-seed luaSeed */
    long        luaSeed;
    bool        noBudgetKill;     /* --brain-no-budget-kill */
    int         brainTier;        /* --brain-tier N; 0: none */
    /* Where the child's stderr goes; NULL: botHostChildLogPath. */
    const char *logPath;
} BotHostChildParams;

/* Builds the child's argv (argv[0] = exe, NULL at the end) with its strings
 * in buf. Returns argc, or -1 when buf or argv is too small. The ticket is
 * not an argument: it goes on stdin, so other programs do not see it. */
int botHostChildBuildArgs(const BotHostChildParams *p, const char *exe,
                          char *buf, size_t bufSize,
                          const char **argv, int maxArgv);

/* One argument quoted for a Windows command line, the way
 * CommandLineToArgvW and the C runtime read it back. Appended to out at
 * *len. False when out is too small. */
bool botHostChildQuoteWinArg(const char *arg, char *out, size_t outSize,
                             size_t *len);

/* ---- The line codec -------------------------------------------------- */

typedef struct {
    bool running;
    bool connected;
    bool refused;
    int  slots;
    int  bots;
    bool sameServer;
    bool consentAsking;
} BotHostChildStatus;

/* "status ..." without the newline. */
void botHostChildFormatStatus(const BotHostChildStatus *st, char *out,
                              size_t outSize);
bool botHostChildParseStatus(const char *line, BotHostChildStatus *out);
/* "hello <protocol> official=0|1 fullmap=0|1 table=0|1". table: the
 * child has the shipped-brain table compiled in. A hello with no table=
 * reads as table 0. shippedTable may be NULL. */
void botHostChildFormatHello(int protocol, bool officialOnly, bool fullMap,
                             bool shippedTable, char *out, size_t outSize);
bool botHostChildParseHello(const char *line, int *protocol,
                            bool *officialOnly, bool *fullMap,
                            bool *shippedTable);
/* True when the child's hello matches the game: the same protocol, the
 * same official-only rule, this program's fullmap; and, when the game is
 * official-only and has the shipped-brain table itself, the child has it
 * too (else the child could run install files the table would refuse). */
bool botHostChildHelloMatches(int protocol, bool officialOnly, bool fullMap,
                              bool shippedTable, bool wantOfficial,
                              bool wantTable);
/* This program's WINBOLO_BOTHOST_ALLOW_FULL_MAP. */
bool botHostChildBuildFullMap(void);

/* 2 * len hex digits. */
void botHostChildTicketHex(const uint8_t *ticket, size_t len, char *out,
                           size_t outSize);
bool botHostChildTicketParse(const char *hex, uint8_t *ticket, size_t len);

/* The game's first two lines to a child:
 * "ticket <hex>" and "max <n>" (Max bots, BOT_HOST_MAX_AUTO for the
 * brain's answer). */
void botHostChildFormatFirstLines(const uint8_t *ticket, size_t ticketLen,
                                  int max, char *ticketLine,
                                  size_t ticketLineSize, char *maxLine,
                                  size_t maxLineSize);

/* The client's frame time to its child: "frame <us>", the client's
 * averaged main-thread game and drawing time of one frame, in
 * microseconds, 0 to BOT_HOST_CHILD_FRAME_US_MAX. The child sets it as it
 * comes (it is averaged already). The dedicated server's child is never
 * sent one. botHostChildParseFrameLine: false for any other line, or a
 * number out of range. */
#define BOT_HOST_CHILD_FRAME_US_MAX       1000000
#define BOT_HOST_CHILD_FRAME_GAP_MS       1000u
#define BOT_HOST_CHILD_FRAME_MIN_STEP_US  250
bool botHostChildParseFrameLine(const char *line, int *us);
/* Whether the game sends frame time us to its child at nowMs: the first
 * one at once (sentAny false), then at most one each
 * BOT_HOST_CHILD_FRAME_GAP_MS, and only when it moved from sentUs by at
 * least BOT_HOST_CHILD_FRAME_MIN_STEP_US and a tenth of sentUs. */
bool botHostChildFrameSendDue(bool sentAny, int sentUs, uint32_t sentMs,
                              int us, uint32_t nowMs);

/* A new brain for the server's bots, from the game to its child:
 * "brain <name>" ("brain " with no name for none). The name is shorter
 * than BOT_HOST_BRAIN_NAME_LEN and printable ASCII, so it cannot split
 * the line; the child's host checks it again as a brain folder name
 * (brainSyncNameSafe). Format: false, and nothing written, for a name
 * that does not fit. Parse: false for any other line, or a bad name. */
bool botHostChildFormatBrainLine(const char *name, char *out, size_t outSize);
bool botHostChildParseBrainLine(const char *line, char *name,
                                size_t nameSize);

/* The game's answer to a child's "saltask <salt hex>" line: "saltanswer
 * <salt hex> <hash hex>", or "saltanswer <salt hex> none" when allowed is
 * false, there is no machine id, or this program answered the salt
 * before. The salt goes in the salt file. False (no reply) when the line
 * is not a saltask line with a whole salt. */
bool botHostChildSaltReply(const char *askLine, bool allowed, char *out,
                           size_t outSize);
/* The child's side: the hash from a "saltanswer" line for salt. False
 * when the line is for another salt, says none, or is damaged. */
bool botHostChildSaltAnswerParse(const char *line, const uint8_t *salt,
                                 uint8_t *hash);

/* ---- The relay codec ------------------------------------------------- */

#define BOT_HOST_RELAY_OPEN   1
#define BOT_HOST_RELAY_CLOSE  2
#define BOT_HOST_RELAY_SEND   3   /* child to game */
#define BOT_HOST_RELAY_RECV   4   /* game to child */
#define BOT_HOST_RELAY_HDR    4
#define BOT_HOST_RELAY_ADDR   6
/* The child's sockets: one control socket and one for each bot. */
#define BOT_HOST_RELAY_MAX_SOCKS 64
#define BOT_HOST_RELAY_MAX_DATAGRAM 8192
#define BOT_HOST_RELAY_MAX_FRAME \
    (BOT_HOST_RELAY_HDR + BOT_HOST_RELAY_ADDR + BOT_HOST_RELAY_MAX_DATAGRAM)

/* One frame into out. ip and port are in network order. Returns its size,
 * or 0 when the values are not valid or out is too small. */
size_t botHostRelayEncode(uint8_t type, uint8_t sock, uint32_t ipNet,
                          uint16_t portNet, const uint8_t *data, size_t len,
                          uint8_t *out, size_t outSize);
/* A frame's header: false when the type, the socket or the length is not
 * valid for that type. */
bool botHostRelayParseHeader(const uint8_t *hdr, uint8_t *type,
                             uint8_t *sock, uint16_t *bodyLen);
/* A SEND or RECV body: the address and the datagram in it. */
bool botHostRelayParseBody(const uint8_t *body, uint16_t bodyLen,
                           uint32_t *ipNet, uint16_t *portNet,
                           const uint8_t **data, size_t *len);

/* The most bytes a second the relay sends to the server for one child;
 * what is over it is dropped and counted. A bot sends one input datagram
 * at most once a game tick (GAME_TICK_LENGTH 10 ms: 100 a second), and a
 * datagram is at most UDP_MAX_SEND (1232) bytes: 16 bots send at most
 * 16 * 100 * 1232 = about 1.9 MiB a second, and far less in a real game
 * (an input datagram is mostly well under 200 bytes). The child also
 * uploads its recordings through the relay, as fast as the bulk channel
 * takes them (its window is 2048 frames of 640 bytes, 1.25 MiB in flight,
 * sent again each millisecond on a fast link), and a limit near the bots'
 * rate dropped most of that with the child's acks. 64 MiB a second is
 * above what an upload sends and still bounds a child that sends without
 * pause. */
#define BOT_HOST_RELAY_MAX_BYTES_PER_SEC (64u * 1024u * 1024u)
/* The datagrams the poller takes from one socket on each pass, so a flood
 * on one socket does not keep it from the others or from its stop. */
#define BOT_HOST_RELAY_RECV_PER_PASS 64

/* A count of the bytes sent in the current second. */
typedef struct {
    bool     started;
    uint32_t windowStartMs;
    uint32_t windowBytes;
} BotHostRelayRate;
void botHostRelayRateInit(BotHostRelayRate *r);
/* True, and bytes counted, when bytes more at nowMs stay within maxPerSec
 * for the second that started at the first count of it; false (nothing
 * counted) when they would go over. */
bool botHostRelayRateTake(BotHostRelayRate *r, uint32_t nowMs, size_t bytes,
                          uint32_t maxPerSec);

/* True for a dotted IPv4 address ("192.0.2.1"), the only server address
 * the relay can use; false for an IPv6 address or a name. */
bool botHostChildHostIsIpv4(const char *host);

/* ---- The child's datagram queue -------------------------------------- *
 *
 * The datagrams the game relays to one of the child's virtual sockets wait
 * here until the host reads them: a fixed ring of slots over a fixed byte
 * buffer, so no datagram takes a heap call. A datagram that does not fit
 * (all slots used, or not enough free bytes) is dropped, as a full system
 * receive buffer would drop it. The caller locks. */
#define BOT_HOST_DGRAM_RING_SLOTS 512
/* Bytes for the datagrams of one socket, about a system receive buffer. */
#define BOT_HOST_DGRAM_RING_BYTES (256u * 1024u)

typedef struct {
    uint32_t ipNet;
    uint16_t portNet;
    uint16_t len;
    uint32_t off;   /* where its bytes start in the buffer */
} BotHostDgramSlot;

typedef struct {
    BotHostDgramSlot slot[BOT_HOST_DGRAM_RING_SLOTS];
    uint8_t *bytes;   /* size bytes, the caller's */
    uint32_t size;
    int      head;    /* the oldest datagram's slot */
    int      count;
    uint32_t end;     /* where the newest datagram's bytes end */
} BotHostDgramRing;

/* An empty ring over bytes (size bytes). */
void botHostDgramRingInit(BotHostDgramRing *r, uint8_t *bytes,
                          uint32_t size);
/* Empties the ring. */
void botHostDgramRingClear(BotHostDgramRing *r);
/* Puts one datagram at the end. False (and nothing changes) when it does
 * not fit. */
bool botHostDgramRingPush(BotHostDgramRing *r, uint32_t ipNet,
                          uint16_t portNet, const uint8_t *data,
                          size_t len);
/* Takes the oldest datagram into buf; one longer than maxLen is cut, as
 * recvfrom cuts it. Returns its length (after the cut), or -1 when the
 * ring is empty. */
int botHostDgramRingPop(BotHostDgramRing *r, uint8_t *buf, int maxLen,
                        uint32_t *ipNet, uint16_t *portNet);

/* ---- The restart counter --------------------------------------------- */

typedef struct {
    int      restarts;    /* restarts this game */
    bool     waiting;     /* a restart waits for waitUntilMs */
    uint32_t waitUntilMs;
} BotHostChildRestart;

/* A new game. */
void botHostChildRestartInit(BotHostChildRestart *r);
/* The child ended by itself at nowMs: true when it may start again (after
 * the wait), false when the game used all its restarts. */
bool botHostChildRestartAfterExit(BotHostChildRestart *r, uint32_t nowMs);
/* True once, when the wait is over: start the child again now. */
bool botHostChildRestartDue(BotHostChildRestart *r, uint32_t nowMs);

/* ---- The process (bothost_child_win.c / bothost_child_posix.c) -------- */

typedef struct {
    int memMb;   /* 0: no memory limit */
    int cpuPct;  /* 0: no CPU cap; Windows only */
} BotHostChildLimits;

typedef struct BotHostChildProc BotHostChildProc;

#define BOT_HOST_SANDBOX_MAX_PATHS 8

/* The file sandbox (see the top). Full paths. */
typedef struct {
    bool        on;
    const char *readDirs[BOT_HOST_SANDBOX_MAX_PATHS];
    int         readDirCount;
    const char *readFiles[BOT_HOST_SANDBOX_MAX_PATHS];
    int         readFileCount;
    const char *writeDirs[BOT_HOST_SANDBOX_MAX_PATHS];
    int         writeDirCount;
} BotHostChildSandbox;

/* Adds a path to a list of sb; false when the list is full. */
bool botHostChildSandboxAdd(const char **list, int *count, const char *path);

/* macOS: when exeDir is the MacOS folder of an application bundle
 * (".../Name.app/Contents/MacOS"), writes the bundle's Contents folder to
 * out and returns true: the child must read Frameworks and Resources beside
 * MacOS. For any other folder it returns false and the child is given
 * nothing above the program's folder. A bare WinBoloDS in a folder of the
 * user's (Downloads, the home folder) must not give the child the folder
 * above it. Trailing slashes are ignored; the letters' case is not
 * compared. No system calls. */
bool botHostChildBundleContents(const char *exeDir, char *out, size_t outSize);

/* Rewrites path in place as the system's own form of it, with no ".." and
 * no link in it, when the path exists and the result fits in size bytes;
 * otherwise path is left as it was. botHostChildFindExe needs it: in a Mac
 * application bundle the program's path is built as
 * ".../Contents/Resources/../MacOS/WinBoloBotHost", and
 * botHostChildBundleContents takes only a folder that ends in
 * ".app/Contents/MacOS". On Windows the path is left as it was. */
void botHostChildCleanPath(char *path, size_t size);

/* True when this computer can run the child in its sandbox; else why not
 * in why. */
bool botHostChildSandboxAvailable(char *why, size_t whySize);
/* The Landlock ABI of this kernel (Linux): 0 when there is none, -1 on
 * other systems. */
int botHostChildLandlockAbi(void);
/* Unit tests only: on Linux with no Landlock, a sandbox request gets the
 * seccomp filter alone (no file sandbox), so a kernel before 5.13 can test
 * the filter. The game never calls it. Elsewhere it does nothing. */
void botHostChildTestSeccompOnly(bool on);

/* Windows: makes the container profile and grants its SID read on each
 * readDir and readFile and full access on each writeDir. A readDir whose
 * ACL cannot change is reported in *readFailed (bit i for readDirs[i]);
 * the caller can copy what it needs elsewhere and grant that. Elsewhere
 * it does nothing and returns true. False (with why) when the container
 * or a write folder failed. */
bool botHostChildSandboxPrepare(const BotHostChildSandbox *sb,
                                unsigned *readFailed, char *why,
                                size_t whySize);
/* Windows: the container profile's name for this install. */
void botHostChildContainerName(char *out, size_t outSize);
/* Copies the files of src into dst, into folders too when recurse. A copy
 * is kept only when its size and modify time equal the source's (each
 * copy takes the source's time); an entry of dst that src does not have
 * is removed. Each file goes through a temporary file of this process and
 * a rename, so two games can copy at once. False when src is not a folder
 * or a file could not be copied. */
bool botHostChildCopyTree(const char *src, const char *dst, bool recurse);
/* The same for the top folder of the program only: exeName and the DLLs
 * (botHostChildCopyWanted), no other file and no folder, and nothing is
 * removed (the run folder also holds the brains copy). */
bool botHostChildCopyProgramFiles(const char *src, const char *dst,
                                  const char *exeName);
/* True for a file of the program's folder that the child needs: exeName
 * itself or a .dll (any case). */
bool botHostChildCopyWanted(const char *name, const char *exeName);

/* True for an environment entry ("NAME=value") that a sandboxed child
 * keeps: the system's own names (SystemRoot, windir, the processor's),
 * the locale (LANG, LC_*, TZ) and WINBOLO_*. Every other name is left
 * out, so no token in the game's environment reaches the child. PATH,
 * TEMP, TMP and TMPDIR are not kept: the spawn sets its own. */
bool botHostChildEnvKeep(const char *entry);

/* Starts exe with argv in the limits, stdin and stdout as pipes to this
 * program, stderr into logPath (NULL: discarded). With sb->on also in the
 * file sandbox and with the relay pipes; the child gets --sandbox, the
 * paths and --relay as more arguments. NULL on failure, with a reason in
 * err; *sandboxFailed (may be NULL) is true when the sandbox was the
 * reason. */
BotHostChildProc *botHostChildSpawn(const char *exe, const char *const *argv,
                                    const BotHostChildLimits *lim,
                                    const BotHostChildSandbox *sb,
                                    const char *logPath, char *err,
                                    size_t errSize, bool *sandboxFailed);

/* botHostChildSpawn that does not wait for a sandboxed child to start its
 * program. botHostChildSpawn waits for that, up to 10 s when a child hangs
 * before its exec, and then up to 5 s more to end it; the game calls its
 * spawn on the thread that draws the window. Here the caller asks
 * botHostChildStartStatus until the answer is known. NULL only for a
 * failure before the fork. On Windows the two spawns are the same. */
BotHostChildProc *botHostChildSpawnNoWait(const char *exe,
                                          const char *const *argv,
                                          const BotHostChildLimits *lim,
                                          const BotHostChildSandbox *sb,
                                          const char *logPath, char *err,
                                          size_t errSize);

/* The most time a caller of botHostChildSpawnNoWait gives the child to
 * start its program. */
#define BOT_HOST_CHILD_START_WAIT_MS 10000u

/* For a child of botHostChildSpawnNoWait; never waits. 0: not known yet.
 * 1: the child started its program in its sandbox (also for a child with
 * no sandbox, one of botHostChildSpawn, and on Windows). -1: it did not;
 * *step (may be NULL) is the step that failed, below 10 for a sandbox
 * step, and 0 when the answer could not be read. The caller ends the
 * child. After 1 or -1 each later call gives 1. */
int botHostChildStartStatus(BotHostChildProc *p, unsigned char *step);
/* Writes one line (a newline is added). It never waits: the pipe does
 * not block. False when the pipe is closed, or full (a child that does not
 * read its stdin), or the line does not fit at once. */
bool botHostChildWriteLine(BotHostChildProc *p, const char *line);
/* Closes the child's stdin: the child stops (--exit-on-stdin-close). */
void botHostChildCloseStdin(BotHostChildProc *p);
/* Reads what the child wrote without waiting. Returns the bytes read, 0
 * for none now, -1 at the end (the pipe closed). */
int botHostChildRead(BotHostChildProc *p, char *buf, size_t size);
/* True while the child runs; when it ended, *exitCode is its code (-1:
 * it was killed or crashed). */
bool botHostChildAlive(BotHostChildProc *p, int *exitCode);
/* Waits up to waitMs for the child to end. True when it ended. */
bool botHostChildWait(BotHostChildProc *p, uint32_t waitMs, int *exitCode);
/* Ends the child at once (the job, or SIGKILL to this child only), and
 * waits at most BOT_HOST_CHILD_KILL_WAIT_MS for it to end. True when it
 * ended; false when it still runs (botHostChildAlive then sees the end,
 * and on POSIX reaps it). */
bool botHostChildKill(BotHostChildProc *p);
/* Kills the child as botHostChildKill does, then waits at most
 * BOT_HOST_CHILD_KILL_WAIT_MAX_MS for its end (on POSIX it is reaped).
 * Only for a caller that may wait: a killed child ends at once, unless the
 * system holds it. True when it ended, and botHostChildFree may follow;
 * false when it still runs: do not free it then (botHostChildAlive sees
 * its end later, and on POSIX reaps it). */
bool botHostChildKillWait(BotHostChildProc *p);
/* Frees p; kills the child first if it still runs. Call it once the child
 * ended: on POSIX a child that still runs is not reaped. */
void botHostChildFree(BotHostChildProc *p);
/* The child's process id. */
unsigned long botHostChildPid(const BotHostChildProc *p);
#ifndef _WIN32
/* bothost_child_posix.c only. The child's memory in use now, in bytes
 * (macOS: its physical footprint). False when this system cannot tell
 * (Linux for now) or the child has ended. */
bool botHostChildMemoryBytes(const BotHostChildProc *p, uint64_t *bytes);
/* True when the child uses more memory than its limit (lim->memMb at the
 * spawn) on a system that does not apply the limit itself: macOS, where
 * RLIMIT_AS does not hold. Always false on Linux (RLIMIT_AS holds there)
 * and with no limit. The caller then kills the child and says why. */
bool botHostChildOverMemory(const BotHostChildProc *p);
#endif
/* The relay pipes (the game's ends), for bothost_child_relay.c. Both
 * wait; false at the end of the pipe or on an error. */
bool botHostChildHasRelay(const BotHostChildProc *p);
bool botHostChildRelayRead(BotHostChildProc *p, void *buf, size_t n);
bool botHostChildRelayWrite(BotHostChildProc *p, const void *buf, size_t n);

/* For the tests: close the job only, as the game's exit would (Windows;
 * elsewhere it does nothing and returns false). */
bool botHostChildCloseJobForTest(BotHostChildProc *p);
/* For the tests: the job's limits as Windows reports them. False when
 * there is no job (or not Windows). */
bool botHostChildQueryJobForTest(BotHostChildProc *p, int *memMb,
                                 int *cpuPct, int *activeProcesses,
                                 bool *killOnClose);

/* ---- The game's side of the relay (bothost_child_relay.c) ------------ */

typedef struct BotHostRelay BotHostRelay;
/* Starts the relay threads for the child p, to the server at
 * serverHost:serverPort (dotted IPv4) only. NULL when p has no relay, the
 * address is not IPv4 or the relay could not be made. When one of its
 * threads did not start, the relay is returned all the same and
 * botHostRelayRunning says false: the caller kills the child and stops the
 * relay only once the child ended (its reader may wait on the child's pipe
 * until then), as for any stopped child. */
BotHostRelay *botHostRelayStart(BotHostChildProc *p, const char *serverHost,
                                uint16_t serverPort);
/* False when a thread of r did not start. */
bool botHostRelayRunning(const BotHostRelay *r);
/* Once the child ended (or was killed and ended): waits for the threads
 * and closes the sockets. Before botHostChildFree. It has no time limit:
 * never call it while the child may still run. */
void botHostRelayStop(BotHostRelay *r);
/* Datagrams passed each way, and the ones refused (to or from another
 * address). */
void botHostRelayCounts(BotHostRelay *r, unsigned long *toServer,
                        unsigned long *fromServer, unsigned long *refused);
/* The child's datagrams dropped because they were over
 * BOT_HOST_RELAY_MAX_BYTES_PER_SEC. */
unsigned long botHostRelayOverLimit(BotHostRelay *r);

/* ---- The game's side (bothost_child_client.c) ------------------------ */

/* The WinBoloBotHost program next to this one. False when there is none. */
bool botHostChildFindExe(char *out, size_t outSize);
/* Where the child's stderr goes. */
void botHostChildLogPath(char *out, size_t outSize);

typedef enum {
    BOT_HOST_CHILD_STARTED = 0,
    /* With no sandbox (the user's switch) only: no program, or the spawn
     * failed: the caller runs the host here. */
    BOT_HOST_CHILD_START_INPROC,
    /* In the sandbox, any failure: no bots on this computer for this
     * game. */
    BOT_HOST_CHILD_START_NO_BOTS,
    /* The sandbox's folders are still made ready (the grants, and on
     * Windows the copy of the program) on a thread: ask again later. */
    BOT_HOST_CHILD_START_WAIT
} BotHostChildStart;

/* The ways a child can fail. */
typedef enum {
    BOT_HOST_CHILD_FAIL_NO_EXE = 0,   /* no WinBoloBotHost next to the game */
    BOT_HOST_CHILD_FAIL_ARGS,         /* the arguments did not fit */
    BOT_HOST_CHILD_FAIL_SANDBOX,      /* the sandbox could not be set up */
    BOT_HOST_CHILD_FAIL_SPAWN,        /* the start failed, at any step */
    BOT_HOST_CHILD_FAIL_RELAY,        /* the relay did not start */
    BOT_HOST_CHILD_FAIL_NO_HELLO,     /* no hello in time, or it ended first */
    BOT_HOST_CHILD_FAIL_MISMATCH,     /* its hello does not match the game */
    BOT_HOST_CHILD_FAIL_RESTART_LIMIT /* it ended by itself too many times */
} BotHostChildFail;

/* What the game does after a failure of its child, in the sandbox or not:
 * in the sandbox always BOT_HOST_CHILD_START_NO_BOTS; with no sandbox
 * BOT_HOST_CHILD_START_INPROC, but NO_BOTS after the restart limit. */
BotHostChildStart botHostChildFailRule(BotHostChildFail f, bool sandbox);

/* ---- The dedicated server's choice (ds_bot_child.c) ------------------
 *
 * WinBoloDS runs its own bots in a sandboxed child too, by default. It
 * differs from a player's game in one rule: when the child cannot run,
 * the server runs its bots in its own process (as before this child
 * existed), because the server's operator chose the brains. A player's
 * game runs no bots then (botHostChildFailRule). */
typedef enum {
    BOT_HOST_DS_CHILD = 0, /* start (or keep) the child */
    BOT_HOST_DS_WAIT,      /* the sandbox's folders are made ready: later */
    BOT_HOST_DS_INPROC     /* the bots run in the server's process */
} BotHostDsWhere;

typedef struct {
    bool              inProcessAsked; /* -bots-in-process */
    bool              brainDebug;     /* -brain-debug (records the brains) */
    /* -seed, -brain-lua-seed and -brain-no-budget-kill, all three: a
     * repeatable game. A game with the child is not repeatable (the bots
     * move to it at a tick that changes from run to run). */
    bool              repeatable;
    bool              allowUnsafe;    /* -allow-unsafe-brains */
    bool              tried;          /* start is the last start's answer */
    BotHostChildStart start;
} BotHostDsChildIn;

/* Where the server's bots run; *why (never NULL for INPROC) says why
 * they run in the server's process. */
BotHostDsWhere botHostDsChildWhere(const BotHostDsChildIn *in,
                                   const char **why);
/* The Max bots the server gives its own child: BOT_HOST_MAX_AUTO, the
 * brain's answer. The server's -botcapacity reaches the child as its
 * slots argument. Max 0 would offer the server 0 slots, and the server
 * would keep every bot in its own process. */
int botHostDsChildMax(void);

/* The server's own child joined, and the server then dropped its link (it
 * sent nothing for 5 s: a slow or suspended child, or a suspended server).
 * Its bots are held with no brain meanwhile. A child that still runs joins
 * again by itself after its own 5 s of silence and a 5 s wait, so it is
 * given BOT_HOST_DS_CHILD_UNLINKED_MS to do so; after that the server ends
 * it, and that counts as a crash (the restart rule applies). */
#define BOT_HOST_DS_CHILD_UNLINKED_MS 30000u

typedef struct {
    bool     unlinked;  /* the link was seen down */
    uint32_t sinceMs;   /* when it was first seen down */
} BotHostDsUnlinked;

/* One look at the link at nowMs: true when it has been down for
 * BOT_HOST_DS_CHILD_UNLINKED_MS or more (the 32-bit time wraps). A link
 * that is up starts the count again. */
bool botHostDsChildUnlinkedStep(BotHostDsUnlinked *u, bool linked,
                                uint32_t nowMs);

/* Starts the child for one join; sandbox: in the file sandbox. On POSIX
 * the spawn sets SIGPIPE to SIG_IGN for the whole program, once, when it
 * was SIG_DFL: a write to a child that ended then fails with EPIPE in
 * place of ending the game. It is not set back. */
BotHostChildStart botHostChildClientStart(const BotHostChildParams *p,
                                          const uint8_t *ticket,
                                          size_t ticketLen,
                                          const BotHostChildLimits *lim,
                                          int max, bool sandbox);
/* Once a frame: reads the child's lines, sees whether it still runs, and
 * frees each stopped child that has ended since its kill (the reap).
 * Call it also when no child runs while botHostChildClientReaping. */
void botHostChildClientPoll(void);
/* tellServer: "quit" and stdin closed, and no wait: the child is kept,
 * with its relay, and botHostChildClientPoll kills it if it still runs
 * 2 s later (it tells the server it leaves in that time); false: the kill
 * at once (the server times the host out). A killed child that has not
 * ended in BOT_HOST_CHILD_KILL_WAIT_MS is kept the same way until
 * botHostChildClientPoll sees its end. So the child may still run when
 * this returns: keep calling botHostChildClientPoll while
 * botHostChildClientReaping. At the program's exit (atexit) every kept
 * child is killed, after the rest of its 2 s when it was told to quit. */
void botHostChildClientStop(bool tellServer);
/* A stopped child has not ended yet: botHostChildClientPoll reaps it. */
bool botHostChildClientReaping(void);
/* Ends now each child told to quit that still runs, without the rest of
 * its 2 s: for a caller that will not call botHostChildClientPoll again
 * for a time (the player went back to the menus). */
void botHostChildClientKillKept(void);
/* For the tests: keep p as a stopped child (no relay) until it ends, as
 * botHostChildClientStop does. False when the list is full. */
bool botHostChildClientReapForTest(BotHostChildProc *p);
/* For the tests: take p as the running child, as if it said hello, with
 * its last status line at statusMs (no relay, no sandbox). */
void botHostChildClientAdoptForTest(BotHostChildProc *p, uint32_t statusMs);
/* For the tests: keep p as a lost child, as a stop does when the list
 * above is full and p has not ended BOT_HOST_CHILD_KILL_WAIT_MAX_MS after
 * its kill. botHostChildClientPoll frees it once it ended. */
void botHostChildClientLoseForTest(BotHostChildProc *p);
/* A child was started and not stopped (it may have ended by itself). */
bool botHostChildClientActive(void);
/* The last status the child sent; running is false once it ended. */
void botHostChildClientStatus(BotHostChildStatus *out);
void botHostChildClientSetMax(int max);
/* The player's Keep CPU free (0: none): sent to a running child as a
 * "reserve N" line, and kept for a child that starts later, which gets it
 * after its first lines. */
void botHostChildClientSetReserve(int pct);
/* The client's averaged frame time, in us: sent to a running child as a
 * "frame N" line when botHostChildFrameSendDue says so, and kept for a
 * child that starts later, which gets it after its first lines. */
void botHostChildClientSetFrameUs(int us);
/* The server's bots' brain changed for the same ticket: sent to a running
 * child as a "brain <name>" line. A child started later gets the brain
 * on its command line. False for a name the line cannot carry. */
bool botHostChildClientSetBrain(const char *name);
void botHostChildClientConsent(bool yes);

/* How the child ended (valid when botHostChildClientActive and the status
 * says it does not run). */
typedef enum {
    BOT_HOST_CHILD_RUNS = 0,
    BOT_HOST_CHILD_ENDED_REFUSED,   /* the server refused it */
    BOT_HOST_CHILD_ENDED_EARLY,     /* it ended before its hello: a start
                                     * failure (old program, bad args) */
    BOT_HOST_CHILD_ENDED_MISMATCH,  /* its official-only rule differs */
    BOT_HOST_CHILD_ENDED_CRASH,     /* it ended by itself after its hello */
    BOT_HOST_CHILD_ENDED_SANDBOX    /* a sandboxed child ended before its
                                     * hello, or could not enter its
                                     * sandbox: no bots for this game */
} BotHostChildEnd;
BotHostChildEnd botHostChildClientEnd(void);
/* For the server's own child (dsChild): why the last start failed, or ""
 * when it did not fail. The server prints it in its one line. */
const char *botHostChildClientFailWhy(void);
/* The running child said its hello. */
bool botHostChildClientHello(void);
/* The last child started was in the file sandbox. */
bool botHostChildClientSandboxed(void);

/* ---- The child's side (bothost_child_main.c, in WinBoloBotHost) ------ */

/* True when argv asks for a child mode (--embed-child, or a --test-* mode). */
bool botHostChildWanted(int argc, char **argv);
int botHostChildMain(int argc, char **argv);

#ifdef __cplusplus
}
#endif

#endif /* BOTHOST_CHILD_H */
