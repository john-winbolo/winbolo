/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Bot Host pool
 *Filename:      bot_host_pool.h
 *Purpose:
 *  The bot pool: Bot Hosts and servers that find each
 *  other through the tracker. Each one registers with the
 *  tracker under one pool key, and the tracker sends each
 *  host the servers of the pool. From there a host and a
 *  server use ANNOUNCE, QUERY and INVITE and the join of
 *  bot_host_link.h; the tracker carries no bot traffic.
 *
 *  Packets, all UDP to the tracker's port, big-endian,
 *  never over BOT_POOL_MAX_PACKET bytes. Each opens with
 *  'W', 'B', the packet number and the pool protocol
 *  version (BOT_POOL_PROTO), so none of them is built with
 *  packHeader.
 *
 *    HELLO       client -> tracker   start a registration
 *    CHALLENGE   tracker -> client   a value to answer
 *    REGISTER    client -> tracker   the answer, the
 *                                    client's details, a
 *                                    MAC with the pool key
 *    REGISTERED  tracker -> client   the session
 *    UPDATE      client -> tracker   keepalive and numbers
 *    UPDATE_ACK  tracker -> client   answer to each UPDATE
 *    SERVERS     tracker -> host     the server list
 *    BYE         client -> tracker   the client is leaving
 *    ERROR       tracker -> client   a refusal with a code
 *
 *  A client here is a Bot Host or a server, never a
 *  player's game. MAC means the first 16 bytes of
 *  HMAC-SHA256.
 *
 *  This file has no sockets: the codecs, the key, the join
 *  proof, the registration client (BotPoolClient) both
 *  programs run, and the Bot Host's set of servers
 *  (BotPoolServerSet), so the unit tests can check them.
 *********************************************************/

#ifndef BOT_HOST_POOL_H
#define BOT_HOST_POOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BOT_POOL_PROTO            1
#define BOT_POOL_DEFAULT_PORT     50000
#define BOT_POOL_MAX_PACKET       1200
#define BOT_POOL_HEADER_LEN       4
#define BOT_POOL_MAC_LEN          16
#define BOT_POOL_HASH_LEN         32
#define BOT_POOL_KEY_MIN          16
#define BOT_POOL_KEY_MAX          64
#define BOT_POOL_NONCE_LEN        8    /* the client's */
#define BOT_POOL_TRACKER_NONCE_LEN 16
#define BOT_POOL_ID_LEN           8    /* instance id, server start id */
#define BOT_POOL_REGION_LEN       8
#define BOT_POOL_NAME_LEN         32
#define BOT_POOL_BRAIN_LEN        64
#define BOT_POOL_MAX_HOST_BRAINS  12
#define BOT_POOL_MAX_SERVER_BRAINS 4
#define BOT_POOL_MAX_ROWS         16
#define BOT_POOL_MAX_SERVERS      16
#define BOT_POOL_FAMILY_V4        4

#define BOT_POOL_ROLE_HOST        1
#define BOT_POOL_ROLE_SERVER      2

/* The fixed sizes on the wire. */
#define BOT_POOL_HELLO_LEN        32
#define BOT_POOL_CHALLENGE_LEN    28
#define BOT_POOL_REGISTER_FIXED   48   /* plus the body */
#define BOT_POOL_REGISTERED_LEN   47
#define BOT_POOL_SESSION_FIXED    34   /* plus the body */
#define BOT_POOL_ERROR_LEN        14
/* The largest body a REGISTER or a session packet carries. */
#define BOT_POOL_MAX_BODY         (BOT_POOL_MAX_PACKET - BOT_POOL_REGISTER_FIXED)

/* ERROR codes. */
#define BOT_POOL_ERR_VERSION      1    /* protocol version not known */
#define BOT_POOL_ERR_KEY_ID       2    /* key id not known */
#define BOT_POOL_ERR_SESSION      3    /* session not known */
#define BOT_POOL_ERR_FULL         4    /* pool full */
#define BOT_POOL_ERR_REFUSED      5
#define BOT_POOL_ERR_NO_POOL      6    /* the tracker has no pool */

/* Host details flags. */
#define BOT_POOL_HOST_OFFICIAL    0x01u /* runs official brains only */
#define BOT_POOL_HOST_TAKES_FILES 0x02u /* takes brain files from a server */
#define BOT_POOL_HOST_FULL_MAP    0x04u /* may run full-map bots */
/* Host brain flags. */
#define BOT_POOL_BRAIN_TABLE_SAME 0x01u /* the files match the shipped table */
#define BOT_POOL_BRAIN_INSTALL    0x02u /* in the install folder (clear: the
                                         * download cache) */
#define BOT_POOL_BRAIN_HAS_TABLE  0x04u /* this build has a shipped table */
/* Server details flags. */
#define BOT_POOL_SERVER_CUSTOM    0x01u /* -bothost-code custom */
#define BOT_POOL_SERVER_LOBBY     0x02u
#define BOT_POOL_SERVER_PASSWORD  0x04u
/* Server list entry flags. */
#define BOT_POOL_ENTRY_WANTS      0x01u /* wants hosts now */
#define BOT_POOL_ENTRY_CUSTOM     0x02u
/* A host's row for one server (UPDATE). */
#define BOT_POOL_ROW_KNOWN        0
#define BOT_POOL_ROW_ANNOUNCING   1
#define BOT_POOL_ROW_CONNECTED    2
#define BOT_POOL_PING_UNKNOWN     0xFFFFu
#define BOT_POOL_CPU_UNKNOWN      255
/* A server's state (UPDATE). */
#define BOT_POOL_STATE_LOBBY      0
#define BOT_POOL_STATE_COUNTDOWN  1
#define BOT_POOL_STATE_RUNNING    2
#define BOT_POOL_STATE_GAME_OVER  3

/* ---- HMAC-SHA256 and the key ----------------------------------------- */

/* HMAC-SHA256 (RFC 2104) of msg under key, over machineSha256. */
void botPoolHmac(const uint8_t *key, size_t keyLen, const uint8_t *msg,
                 size_t msgLen, uint8_t out[BOT_POOL_HASH_LEN]);
/* The same over two pieces, one after the other. */
void botPoolHmac2(const uint8_t *key, size_t keyLen, const uint8_t *a,
                  size_t aLen, const uint8_t *b, size_t bLen,
                  uint8_t out[BOT_POOL_HASH_LEN]);
/* Compare two byte strings in a time that does not depend on where they
 * first differ. */
bool botPoolBytesEqual(const uint8_t *a, const uint8_t *b, size_t n);

/* The pool key: the key text as raw bytes, 16 to 64 of them, with no white
 * space. */
typedef struct BotPoolKey {
    uint8_t bytes[BOT_POOL_KEY_MAX];
    size_t  len;
} BotPoolKey;

/* The key from its text. False, with a reason in err that never holds the
 * key, when it is too short, too long or has white space or a control
 * byte in it. */
bool botPoolKeyFromText(const char *text, size_t len, BotPoolKey *out,
                        char *err, size_t errSz);
/* The key from a command line value: "@path" reads that file and drops the
 * CR, LF, spaces and tabs at its end; anything else is the key itself. */
bool botPoolKeyLoad(const char *arg, BotPoolKey *out, char *err, size_t errSz);
/* "host[:port]" from a command line value. port is defPort when none is
 * given. False for an empty host, a host that does not fit or a bad port. */
bool botPoolParseHostPort(const char *arg, uint16_t defPort, char *host,
                          size_t hostSz, uint16_t *port);
/* A region name: up to BOT_POOL_REGION_LEN printable ASCII characters with
 * no space. Empty is allowed. */
bool botPoolRegionOk(const char *text);

/* A key id from a command line value: a whole number from 1 to 255. */
bool botPoolParseKeyId(const char *text, uint8_t *out);

/* The dedicated server's pool options, checked. */
typedef struct {
    bool       on;
    char       host[256];
    uint16_t   port;
    BotPoolKey key;
    uint8_t    keyId;
    char       region[BOT_POOL_REGION_LEN + 1];
} BotPoolServerOpts;

/* The values of -botpool, -botpoolkey, -botpoolkeyid and -botpoolregion
 * (NULL: not given). With a key and no -botpool the pool is at the game
 * list tracker (trackerHost, trackerPort), when the server reports to one
 * (trackerUse); -notracker with no -botpool leaves no address, which is an
 * error. With none of the four the pool is off. False, with the reason in
 * err (never the key), for values the server must not start with. */
bool botPoolServerOptsCheck(const char *poolArg, const char *keyArg,
                            const char *keyIdArg, const char *regionArg,
                            bool trackerUse, const char *trackerHost,
                            uint16_t trackerPort, BotPoolServerOpts *out,
                            char *err, size_t errSz);

/* A name or region for a REGISTER: text copied into out (max + 1 bytes)
 * without the bytes the tracker refuses a REGISTER for (below 0x20, 0x7F,
 * anything that is not valid UTF-8), and cut to at most max bytes between
 * two UTF-8 characters, never inside one. */
void botPoolCleanText(const char *text, char *out, size_t max);

/* ---- The packets -------------------------------------------------------- */

/* True when buf opens with 'W', 'B', a pool packet number and this
 * protocol version. *op gets the number. */
bool botPoolIsPacket(const uint8_t *buf, size_t len, uint8_t *op);

typedef struct {
    uint8_t role;
    uint8_t keyId;
    uint8_t clientNonce[BOT_POOL_NONCE_LEN];
} BotPoolHello;

typedef struct {
    uint8_t clientNonce[BOT_POOL_NONCE_LEN];
    uint8_t trackerNonce[BOT_POOL_TRACKER_NONCE_LEN];
} BotPoolChallenge;

typedef struct {
    uint8_t  role;
    uint8_t  keyId;
    uint8_t  clientNonce[BOT_POOL_NONCE_LEN];
    uint8_t  trackerNonce[BOT_POOL_TRACKER_NONCE_LEN];
    uint16_t bodyLen;
    uint8_t  body[BOT_POOL_MAX_BODY];
} BotPoolRegister;

typedef struct {
    char     name[BOT_POOL_BRAIN_LEN + 1];
    uint64_t version;
    uint8_t  flags;      /* BOT_POOL_BRAIN_*; not sent in a server's UPDATE */
} BotPoolBrain;

/* The body of a Bot Host's REGISTER. */
typedef struct {
    uint8_t  instanceId[BOT_POOL_ID_LEN];
    uint8_t  build[3];   /* major, minor, revision */
    uint8_t  linkProto;  /* BOT_HOST_LINK_PROTO */
    uint16_t listenPort;
    uint8_t  slots;
    uint8_t  slotsMax;
    uint8_t  cpuReserve;
    uint8_t  flags;      /* BOT_POOL_HOST_* */
    char     region[BOT_POOL_REGION_LEN + 1];
    char     name[BOT_POOL_NAME_LEN + 1];
    uint8_t  brainCount;
    BotPoolBrain brains[BOT_POOL_MAX_HOST_BRAINS];
} BotPoolHostDetails;

/* The body of a server's REGISTER. */
typedef struct {
    uint8_t  instanceId[BOT_POOL_ID_LEN];
    uint8_t  build[3];
    uint8_t  linkProto;
    uint16_t gamePort;
    uint8_t  advFamily;  /* 0: the source address of the packet; 4: IPv4 */
    uint8_t  advAddr[4];
    uint8_t  startId[BOT_POOL_ID_LEN];
    uint8_t  flags;      /* BOT_POOL_SERVER_* */
    char     region[BOT_POOL_REGION_LEN + 1];
    char     name[BOT_POOL_NAME_LEN + 1];
} BotPoolServerDetails;

typedef struct {
    uint8_t  clientNonce[BOT_POOL_NONCE_LEN];
    uint64_t sessionId;      /* never 0 */
    uint16_t updateSecs;     /* seconds between UPDATEs */
    uint16_t timeoutSecs;    /* a silent session ends after this */
    uint8_t  family;
    uint8_t  addr[4];        /* the client's address as the tracker sees it */
    uint16_t port;
} BotPoolRegistered;

/* UPDATE, UPDATE_ACK, SERVERS and BYE. */
typedef struct {
    uint8_t  op;
    uint64_t sessionId;
    uint32_t seq;
    uint16_t bodyLen;
    const uint8_t *body;     /* into the decoded buffer */
} BotPoolSession;

typedef struct {
    uint8_t  family;
    uint8_t  addr[4];
    uint16_t port;
    uint8_t  state;          /* BOT_POOL_ROW_* */
    uint8_t  seats;
    uint16_t pingMs;         /* BOT_POOL_PING_UNKNOWN: not known */
} BotPoolHostRow;

/* The body of a Bot Host's UPDATE. */
typedef struct {
    uint8_t  freeSlots;
    uint8_t  slotsInUse;
    uint8_t  freeCpu;        /* percent; BOT_POOL_CPU_UNKNOWN: not known */
    uint32_t listVersion;    /* the list version held, 0 for none */
    uint8_t  rowCount;
    BotPoolHostRow rows[BOT_POOL_MAX_ROWS];
} BotPoolHostUpdate;

/* The body of a server's UPDATE. */
typedef struct BotPoolServerUpdate {
    uint8_t  state;          /* BOT_POOL_STATE_* */
    uint8_t  humans;
    uint8_t  bots;
    uint8_t  botsServer;     /* run by the server itself */
    uint8_t  botsPool;       /* run by Bot Hosts on other machines */
    uint8_t  botsPlayers;    /* run by players' computers */
    uint8_t  botsHeld;
    uint8_t  ownSlots;
    bool     wantsHosts;
    uint8_t  brainCount;
    BotPoolBrain brains[BOT_POOL_MAX_SERVER_BRAINS];
} BotPoolServerUpdate;

typedef struct {
    uint32_t listVersion;
    uint8_t  hosts;
    uint8_t  servers;
    uint16_t freeSlots;
} BotPoolUpdateAck;

typedef struct {
    uint8_t  family;
    uint8_t  addr[4];
    uint16_t port;
    uint8_t  startId[BOT_POOL_ID_LEN];
    uint8_t  flags;          /* BOT_POOL_ENTRY_* */
    char     region[BOT_POOL_REGION_LEN + 1];
} BotPoolServerEntry;

typedef struct {
    uint32_t version;
    uint8_t  count;
    BotPoolServerEntry e[BOT_POOL_MAX_SERVERS];
} BotPoolServerList;

typedef struct {
    uint8_t id[8];           /* the client nonce or the session id */
    uint8_t code;            /* BOT_POOL_ERR_* */
    uint8_t highest;         /* the highest version the tracker knows */
} BotPoolError;

/* Every encoder returns the bytes written, or -1 when the packet does not
 * fit in cap or a field is over its limit. Every decoder returns false for
 * a short, long or damaged packet, and never reads past len. A decoder
 * that takes a key also checks the MAC. */
int  botPoolHelloEncode(const BotPoolHello *h, uint8_t *buf, size_t cap);
bool botPoolHelloDecode(const uint8_t *buf, size_t len, BotPoolHello *out);
int  botPoolChallengeEncode(const BotPoolChallenge *c, uint8_t *buf,
                            size_t cap);
bool botPoolChallengeDecode(const uint8_t *buf, size_t len,
                            BotPoolChallenge *out);
int  botPoolRegisterEncode(const BotPoolRegister *r, const BotPoolKey *key,
                           uint8_t *buf, size_t cap);
bool botPoolRegisterDecode(const uint8_t *buf, size_t len,
                           const BotPoolKey *key, BotPoolRegister *out);
int  botPoolHostDetailsEncode(const BotPoolHostDetails *d, uint8_t *buf,
                              size_t cap);
bool botPoolHostDetailsDecode(const uint8_t *buf, size_t len,
                              BotPoolHostDetails *out);
int  botPoolServerDetailsEncode(const BotPoolServerDetails *d, uint8_t *buf,
                                size_t cap);
bool botPoolServerDetailsDecode(const uint8_t *buf, size_t len,
                                BotPoolServerDetails *out);
/* The MAC covers bytes 0 to 30 and then the tracker nonce. */
int  botPoolRegisteredEncode(const BotPoolRegistered *r, const BotPoolKey *key,
                             const uint8_t trackerNonce[BOT_POOL_TRACKER_NONCE_LEN],
                             uint8_t *buf, size_t cap);
bool botPoolRegisteredDecode(const uint8_t *buf, size_t len,
                             const BotPoolKey *key,
                             const uint8_t trackerNonce[BOT_POOL_TRACKER_NONCE_LEN],
                             BotPoolRegistered *out);
/* The session key: all 32 bytes of HMAC-SHA256(pool key, "WBPS", the client
 * nonce, the tracker nonce). */
void botPoolSessionKey(const BotPoolKey *key,
                       const uint8_t clientNonce[BOT_POOL_NONCE_LEN],
                       const uint8_t trackerNonce[BOT_POOL_TRACKER_NONCE_LEN],
                       uint8_t out[BOT_POOL_HASH_LEN]);
int  botPoolSessionEncode(uint8_t op, uint64_t sessionId, uint32_t seq,
                          const uint8_t *body, size_t bodyLen,
                          const uint8_t sessionKey[BOT_POOL_HASH_LEN],
                          uint8_t *buf, size_t cap);
/* The fields of a session packet, without its MAC check: a receiver looks
 * at the session id first, to find the key. */
bool botPoolSessionDecode(const uint8_t *buf, size_t len, BotPoolSession *out);
bool botPoolSessionMacOk(const uint8_t *buf, size_t len,
                         const uint8_t sessionKey[BOT_POOL_HASH_LEN]);
int  botPoolHostUpdateEncode(const BotPoolHostUpdate *u, uint8_t *buf,
                             size_t cap);
bool botPoolHostUpdateDecode(const uint8_t *buf, size_t len,
                             BotPoolHostUpdate *out);
int  botPoolServerUpdateEncode(const BotPoolServerUpdate *u, uint8_t *buf,
                               size_t cap);
bool botPoolServerUpdateDecode(const uint8_t *buf, size_t len,
                               BotPoolServerUpdate *out);
int  botPoolUpdateAckEncode(const BotPoolUpdateAck *a, uint8_t *buf,
                            size_t cap);
bool botPoolUpdateAckDecode(const uint8_t *buf, size_t len,
                            BotPoolUpdateAck *out);
int  botPoolServerListEncode(const BotPoolServerList *l, uint8_t *buf,
                             size_t cap);
bool botPoolServerListDecode(const uint8_t *buf, size_t len,
                             BotPoolServerList *out);
int  botPoolErrorEncode(const BotPoolError *e, uint8_t *buf, size_t cap);
bool botPoolErrorDecode(const uint8_t *buf, size_t len, BotPoolError *out);

/* ---- The join proof ----------------------------------------------------- */

/* The bytes of a Bot Host join after its key field that the proof covers:
 * slots 1, the host name 32 as on the wire, the listen port 2. */
#define BOT_POOL_JOIN_TAIL_LEN  35
#define BOT_POOL_JOIN_PROOF_LEN 64   /* = JOIN_BOT_HOST_KEY_LEN */
#define BOT_POOL_JOIN_COOKIE_LEN 16  /* = JOIN_COOKIE_LEN */

/* How a pool host proves the pool key to a server without sending it:
 * HMAC-SHA256(pool key, "WBPJ", the server's join cookie as echoed in the
 * join, the 35 bytes after the key field), written as 64 lower-case hex
 * characters into the join's key field. The cookie is bound to the host's
 * address and port and to a short time, so the proof is good only from
 * there and only for that long. */
void botPoolJoinProof(const BotPoolKey *key,
                      const uint8_t cookie[BOT_POOL_JOIN_COOKIE_LEN],
                      const uint8_t tail[BOT_POOL_JOIN_TAIL_LEN],
                      uint8_t out[BOT_POOL_JOIN_PROOF_LEN]);

/* What a server does with a Bot Host join that is not a player's host or
 * its own child. */
typedef enum {
    BOT_POOL_JOIN_POOL = 0,     /* taken: the pool proof is right */
    BOT_POOL_JOIN_PLAIN,        /* taken by -bothostkey and -bothosts */
    BOT_POOL_JOIN_NO_HOSTS,     /* refused: this server takes no Bot Host */
    BOT_POOL_JOIN_UNLISTED,     /* ignored: not on the -bothosts list */
    BOT_POOL_JOIN_WRONG_KEY     /* refused: wrong key */
} BotPoolJoinVerdict;

typedef struct {
    bool enabled;               /* Bot Host connections are on */
    const BotPoolKey *poolKey;  /* NULL: this server is in no pool */
    bool haveKey;               /* -bothostkey is set */
    uint8_t key[BOT_POOL_JOIN_PROOF_LEN]; /* that key, zero filled */
    bool haveList;              /* -bothosts is set */
    bool listed;                /* the join's address is on that list */
} BotPoolJoinRule;

/* The verdict for a join whose key field is keyField and whose 35 bytes
 * after it are tail (NULL when the join is too short to hold them), with
 * the cookie the join echoed (NULL: none). The pool proof is tried first;
 * a join that fails it is judged by the key and the list exactly as a
 * server with no pool judges it. A server with a pool and neither a key
 * nor a list takes only the proof. */
BotPoolJoinVerdict botPoolJoinVerdict(const BotPoolJoinRule *rule,
                                      const uint8_t *cookie,
                                      const uint8_t keyField[BOT_POOL_JOIN_PROOF_LEN],
                                      const uint8_t *tail);

/* ---- Announces from any address ---------------------------------------- */

/* A server in a pool, or with a key and no list, hears announces from any
 * address. Each address is answered at most once in each
 * BOT_POOL_ANNOUNCE_GAP_TICKS. The table of addresses is bounded, and it
 * has two parts so a sender of many false source addresses cannot keep the
 * real hosts out: an address whose host passed a join before (proven) has
 * a place of its own among BOT_POOL_ANNOUNCE_PROVEN, the oldest of which
 * goes when a new one comes; every other address takes one of
 * BOT_POOL_ANNOUNCE_OTHERS places for one gap, and is not answered while
 * all of them are taken. An address here is the address and the port a
 * host listens on, so two hosts behind one address each have their own. */
#define BOT_POOL_ANNOUNCE_GAP_TICKS 25   /* half a second */
#define BOT_POOL_ANNOUNCE_PROVEN    16
#define BOT_POOL_ANNOUNCE_OTHERS    64
#define BOT_POOL_ADDR_KEY_LEN       19   /* family 1, address 16, port 2 */

typedef struct {
    uint8_t  key[BOT_POOL_ADDR_KEY_LEN];
    uint32_t tick;      /* the last announce answered */
    uint32_t provenSeq; /* proven table: when it was last proven */
    bool     used;
    bool     answered;  /* proven table: tick is set */
} BotPoolAnnounceSlot;

typedef struct {
    BotPoolAnnounceSlot proven[BOT_POOL_ANNOUNCE_PROVEN];
    BotPoolAnnounceSlot others[BOT_POOL_ANNOUNCE_OTHERS];
    uint32_t provenSeq;
} BotPoolAnnounceLimit;

void botPoolAnnounceLimitInit(BotPoolAnnounceLimit *l);
/* The host at this address passed a join. */
void botPoolAnnounceLimitProven(BotPoolAnnounceLimit *l,
                                const uint8_t key[BOT_POOL_ADDR_KEY_LEN]);
/* True when the address has a place among the proven. */
bool botPoolAnnounceLimitIsProven(const BotPoolAnnounceLimit *l,
                                  const uint8_t key[BOT_POOL_ADDR_KEY_LEN]);
/* True when an announce from this address is answered at tick now. */
bool botPoolAnnounceLimitTake(BotPoolAnnounceLimit *l,
                              const uint8_t key[BOT_POOL_ADDR_KEY_LEN],
                              uint32_t now);

/* ---- The registration client ------------------------------------------- */

/* Times, in milliseconds. */
#define BOT_POOL_REGISTER_GIVE_UP_MS 15000u  /* no REGISTERED after CHALLENGE */
#define BOT_POOL_ACK_TIMEOUT_MS      45000u  /* no UPDATE_ACK: a new HELLO */
#define BOT_POOL_UPDATE_MIN_GAP_MS   1000u   /* at most one UPDATE a second */
#define BOT_POOL_FULL_RETRY_MS       60000u  /* after "pool full" */
#define BOT_POOL_ERROR_RETRY_MS      600000u /* after the other errors */
#define BOT_POOL_DETAILS_GAP_MS      5000u   /* between two registrations
                                              * for changed details */
#define BOT_POOL_UPDATE_SECS_DEFAULT 15

/* What botPoolClientOnPacket did with a packet (bits). */
#define BOT_POOL_EV_REGISTERED  0x01u /* a session is open */
#define BOT_POOL_EV_SERVERS     0x02u /* a new server list is held */
#define BOT_POOL_EV_ACK         0x04u
#define BOT_POOL_EV_ERROR       0x08u /* lastError is set */
#define BOT_POOL_EV_CHALLENGE   0x10u
#define BOT_POOL_EV_ADDR_CHANGED 0x20u /* with REGISTERED: the tracker sees
                                        * this client at another address
                                        * than at the last registration */

typedef void (*BotPoolRandomFn)(void *ctx, uint8_t *out, size_t n);

typedef enum {
    BOT_POOL_REG_NONE = 0,   /* no registration under way */
    BOT_POOL_REG_WAIT,       /* a HELLO goes out at waitUntilMs */
    BOT_POOL_REG_HELLO,      /* HELLO sent, no CHALLENGE yet */
    BOT_POOL_REG_REGISTER    /* REGISTER sent, no REGISTERED yet */
} BotPoolRegState;

/* One client's registration with the tracker. The owner gives it the time
 * and the random bytes, sends the packets botPoolClientTick hands out, and
 * passes it each pool packet that came from the tracker's address. */
typedef struct {
    uint8_t         role;
    uint8_t         keyId;
    BotPoolKey      key;
    BotPoolRandomFn random;
    void           *randomCtx;

    /* The REGISTER body now, and the one the open session was made with. */
    uint8_t  details[BOT_POOL_MAX_BODY];
    uint16_t detailsLen;
    bool     detailsDirty;   /* details differ from the registered ones */
    uint64_t lastDetailsHelloMs;
    bool     detailsHelloAny;

    /* The registration under way. */
    BotPoolRegState reg;
    uint64_t waitUntilMs;
    uint8_t  clientNonce[BOT_POOL_NONCE_LEN];
    uint8_t  trackerNonce[BOT_POOL_TRACKER_NONCE_LEN];
    int      helloSends;     /* HELLOs sent with this nonce */
    uint64_t nextSendMs;     /* the next HELLO or REGISTER */
    uint64_t challengeMs;
    int      registerSends;
    uint8_t  registerPkt[BOT_POOL_MAX_PACKET];
    int      registerLen;
    bool     sendNow;        /* a HELLO or REGISTER is owed at once */

    /* The session. */
    bool     haveSession;
    uint64_t sessionId;
    uint8_t  sessionKey[BOT_POOL_HASH_LEN];
    uint32_t outSeq;         /* the last number sent */
    uint32_t inSeq;          /* the highest number taken */
    uint32_t updateMs;       /* between UPDATEs */
    uint64_t lastUpdateMs;
    bool     updateSent;     /* one went out in this session */
    uint64_t lastAckMs;
    uint8_t  update[BOT_POOL_MAX_BODY];
    uint16_t updateLen;
    bool     updateDue;
    bool     byeSent;

    /* What the tracker told this client. */
    uint32_t listVersion;    /* the list version held; 0 after REGISTERED */
    bool     haveList;       /* list holds a list (kept while the tracker is
                              * silent) */
    BotPoolServerList list;
    BotPoolUpdateAck  lastAck;
    bool     haveAck;
    bool     haveSeen;
    uint8_t  seenAddr[4];
    uint16_t seenPort;
    uint8_t  lastError;      /* the last ERROR code taken */

    /* BOT_POOL_SILENT_* bits: what the tracker left unanswered since the
     * last REGISTERED, and what botPoolClientSilent gave out of that. */
    uint8_t  silent;
    uint8_t  silentTold;
} BotPoolClient;

/* No answer to a HELLO: the tracker is not there, or no packet gets
 * through. */
#define BOT_POOL_SILENT_HELLO    0x01u
/* A CHALLENGE came, and no REGISTERED after it: the tracker gives no answer
 * to a REGISTER made with another key. */
#define BOT_POOL_SILENT_REGISTER 0x02u

/* A client with no session; its first HELLO goes out at the first tick. */
void botPoolClientInit(BotPoolClient *c, uint8_t role, uint8_t keyId,
                       const BotPoolKey *key, BotPoolRandomFn random,
                       void *randomCtx);
/* The REGISTER body. A change while a session is open starts a new
 * registration with the same instance id (the old session stays until the
 * new one is open), at most one each BOT_POOL_DETAILS_GAP_MS. */
void botPoolClientSetDetails(BotPoolClient *c, const uint8_t *body,
                             size_t len);
/* The UPDATE body now. A change sends an UPDATE at once, at most one a
 * second. */
void botPoolClientSetUpdate(BotPoolClient *c, const uint8_t *body,
                            size_t len);
/* The next packet to send at now, or 0 when there is none. Call it until
 * it gives 0. */
int  botPoolClientTick(BotPoolClient *c, uint64_t nowMs, uint8_t *out,
                       size_t cap);
/* A pool packet from the tracker's address. Returns BOT_POOL_EV_* bits; 0
 * for a packet that was dropped (not for this client, a wrong MAC, an old
 * sequence number, damaged). */
unsigned botPoolClientOnPacket(BotPoolClient *c, const uint8_t *buf,
                               size_t len, uint64_t nowMs);
/* The tracker's address changed (its name gives another address now): the
 * registration under way is dropped and a new HELLO goes out at once. An
 * open session stays until the new REGISTERED. */
void botPoolClientTrackerMoved(BotPoolClient *c, uint64_t nowMs);
/* The BYE for a normal exit: its length, or 0 with no session. The session
 * is closed. */
int  botPoolClientBye(BotPoolClient *c, uint8_t *out, size_t cap);
/* What the tracker left unanswered, for the log: one BOT_POOL_SILENT_*, or
 * 0 for nothing new. Each is given once, and again only after a REGISTERED
 * or a new tracker address. */
uint8_t botPoolClientSilent(BotPoolClient *c);
/* Its text for the log, after "the tracker at <address> ". */
const char *botPoolSilentText(uint8_t silent);
/* True while a session is open and the tracker answered an UPDATE within
 * BOT_POOL_ACK_TIMEOUT_MS. */
bool botPoolClientLive(const BotPoolClient *c, uint64_t nowMs);
/* Text for an ERROR code, for the log. */
const char *botPoolErrorText(uint8_t code);

/* ---- A Bot Host's servers ---------------------------------------------- */

/* A Bot Host has BOT_POOL_MAX_SERVERS places for servers. A place is taken
 * by a --servers entry for the life of the program, or by a server of the
 * tracker's list. A pool server that leaves the list gives its place back
 * when the host has no connection to it; while the host is connected or
 * joining, the place stays until the owner says the connection is over
 * (botPoolSetIdle). Only the server ends a host's seats.
 *
 * A place given back may go to another server later. gen counts that, so
 * the owner can see that everything it keeps by place number must start
 * again.
 *
 * A pool server that refuses a join is not tried for
 * BOT_POOL_REFUSED_WAIT_MS. The wait ends early when the server's start id
 * changes (the server was restarted) or the server leaves the list and
 * comes back. A --servers entry keeps the Bot Host's own rule (refused for
 * good), which the owner holds. */
#define BOT_POOL_REFUSED_WAIT_MS 300000u

typedef struct {
    bool     used;
    bool     fromList;   /* a --servers entry */
    bool     inPool;     /* in the tracker's last list */
    bool     busy;       /* the owner is joining or connected */
    uint8_t  addr[4];
    uint16_t port;
    uint8_t  startId[BOT_POOL_ID_LEN];
    uint8_t  flags;      /* BOT_POOL_ENTRY_* from the list */
    bool     refused;
    uint64_t refusedUntilMs;
    uint32_t gen;
} BotPoolSetEntry;

typedef struct {
    BotPoolSetEntry e[BOT_POOL_MAX_SERVERS];
    uint32_t nextGen;
} BotPoolServerSet;

/* What botPoolSetApplyList changed, by place number. */
typedef struct {
    bool added[BOT_POOL_MAX_SERVERS];     /* a new server took the place */
    bool freed[BOT_POOL_MAX_SERVERS];     /* the place is empty now */
    bool announce[BOT_POOL_MAX_SERVERS];  /* announce to it at once: it is
                                           * new in the list, restarted, or
                                           * wants hosts now */
    bool leaving[BOT_POOL_MAX_SERVERS];   /* off the list, kept while busy */
    int  noRoom;                          /* list entries with no place */
} BotPoolSetChange;

void botPoolSetInit(BotPoolServerSet *s);
/* Take a place for a --servers entry. Returns the place, or -1. */
int  botPoolSetAddListed(BotPoolServerSet *s, const uint8_t addr[4],
                         uint16_t port);
/* The place of the server at addr:port, or -1. */
int  botPoolSetFind(const BotPoolServerSet *s, const uint8_t addr[4],
                    uint16_t port);
/* A new list from the tracker. An entry whose family is not IPv4 is
 * passed by, and of two entries with one address and port the first
 * stays. */
void botPoolSetApplyList(BotPoolServerSet *s, const BotPoolServerList *list,
                         BotPoolSetChange *out);
/* The owner is joining or connected to place i, or no longer is. When a
 * pool server that left the list goes idle its place is given back: true
 * then, and the owner clears what it keeps for the place. */
void botPoolSetBusy(BotPoolServerSet *s, int i);
bool botPoolSetIdle(BotPoolServerSet *s, int i);
/* The server at place i refused a join at now. */
void botPoolSetRefuse(BotPoolServerSet *s, int i, uint64_t nowMs);
/* True while place i is not to be tried. */
bool botPoolSetRefused(BotPoolServerSet *s, int i, uint64_t nowMs);

#endif /* BOT_HOST_POOL_H */
