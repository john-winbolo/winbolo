/*
 * A Bot Host's slots: the player's Max bots of the Bot Host inside a
 * client, what a host offers a server, and the stop of the built-in host
 * on the server's own computer.
 *
 * Max bots is the lobby's "Max bots" box on the player's own Bot Host
 * row, and the Settings dialog's "Bot Host max bots" row, saved in the
 * client config ("BOT HOST", "Max Slots"). 0 runs no Bot Host on this
 * computer at all (botHostMaxRunsHost); 1 to 16 is the most bots;
 * "Dynamic" (BOT_HOST_MAX_AUTO, saved as "Auto") is the bot brain's own
 * answer for this computer. With dynamic slots the server starts the host at a
 * few bots and raises it up to Max while the computer has free CPU.
 *
 * Plain C with no other part of the program, so the unit tests can drive
 * it. The Bot Host program uses the offer rule too.
 */
#ifndef BOTHOST_OPTOUT_H
#define BOTHOST_OPTOUT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>

/* Max bots: the brain's own answer. */
#define BOT_HOST_MAX_AUTO   (-1)
/* The most Max bots (== BOT_HOST_MAX_SLOTS, bot_host_link.h). */
#define BOT_HOST_MAX_TOP    16
/* The client config's place for Max bots. */
#define BOT_HOST_MAX_PREFS_SECTION "BOT HOST"
#define BOT_HOST_MAX_PREFS_KEY     "Max Slots"

/* The lobby's Server max bots, saved in the same section so the next
 * game starts at the player's last pick. Two keys, as the two mean other
 * things: single player's value is a warning only, for this computer's own
 * bots; a hosted game's value splits the bots between the server and the
 * Bot Hosts. Only the computer that runs the server reads or writes them
 * (gamefront.c, the lobby's Server max bots row); a joined player's pick
 * on another server is not saved. A missing key, or "Auto", is no pick:
 * the server stays on its CPU test's answer. */
#define SERVER_BOT_SLOTS_AUTO           (-1)
#define SERVER_BOT_SLOTS_TOP            16   /* == MAX_TANKS */
#define SERVER_BOT_SLOTS_PREFS_KEY      "Server Bot Slots"
#define SERVER_BOT_SLOTS_SP_PREFS_KEY   "Single Player Bot Slots"
/* From its saved text: "0" to "16" (a larger number is 16), else
 * SERVER_BOT_SLOTS_AUTO (NULL, "", "Auto" or any other text). */
int  serverBotSlotsParse(const char *text);
/* Its saved text: "Auto" for a value below 0, else the number (at most
 * 16). */
void serverBotSlotsFormat(int slots, char *out, size_t outSize);

/* Max bots from its saved text: "0" to "16" (a larger number is 16), and
 * BOT_HOST_MAX_AUTO for NULL, "", "Auto" or any other text. */
int  botHostMaxParse(const char *text);
/* Its saved text: "Auto" or the number. */
void botHostMaxFormat(int max, char *out, size_t outSize);
/* Whether the Bot Host inside a client runs at all: false for Max bots
 * 0 ("I host no bots here"). Then it does not start: no thread, no join, no
 * ticket use, no salt answer, no recording and no download. A running one
 * stops, and its bots go back to the server. Dynamic and 1 to 16: true. */
bool botHostMaxRunsHost(int max);
/* The most bots the host runs (its ceiling): max, or capacity (the
 * brain's answer) for BOT_HOST_MAX_AUTO; 0 to BOT_HOST_MAX_TOP. */
int  botHostMaxCeiling(int max, int capacity);
/* The slots a host offers a server: the ceiling to a server that sent the
 * dynamic slots hello (CTRL_BOT_HOST_LIMITS), else at most its start, so
 * an older server never counts the ceiling as the host's slots. */
int  botHostMaxOffer(int ceiling, int start, bool hello);
/* The free slots a host announces (the announce and the bot pool's
 * update): its ceiling, which is what a server that sent the dynamic slots
 * hello is offered (botHostMaxOffer), less the bots the host runs for
 * every server; never below 0. For a host with fixed slots the ceiling is
 * its start. A server invites no host that announces 0 free, so a host
 * whose start is taken by one server still has room for another up to its
 * ceiling. */
int  botHostAnnounceFree(int ceiling, int used);
/* The Bot Host program's ceiling: slotsMax (--slots-max) when given (above
 * 0), else slots with --keel, else the larger of slots and cpus - 1; at
 * most BOT_HOST_MAX_TOP. */
int  botHostSlotsMaxDefault(int slotsMax, int slots, int cpus, bool keel);
/* The --slots a --keel host gets when it gives none: its fixed slots. */
#define BOT_HOST_KEEL_SLOTS_DEFAULT 4
/* The Bot Host program's start (--slots) and ceiling (--slots-max) from
 * its options; 0 for one not given. A start not given is the ceiling, so
 * a server with dynamic slots may place bots up to the ceiling and the CPU
 * reserve from the first one; with --keel it is
 * BOT_HOST_KEEL_SLOTS_DEFAULT. */
void botHostSlotsResolve(int slots, int slotsMax, int cpus, bool keel,
                         int *slotsOut, int *slotsMaxOut);

/* Keep CPU free: the free CPU percent the Bot Host inside a client asks
 * the server to keep on this computer while it adds bots (the lobby's box
 * on the player's own Bot Host row). 5 to 75 in steps of 5, saved in the
 * same config section as Max bots. A server that knows it uses it in place
 * of its -bothost-client-reserve-pct for this computer; an older server
 * keeps its own value, and so does any server while the player has picked
 * none. BOT_HOST_RESERVE_DEFAULT is for a game this client hosts. */
#define BOT_HOST_RESERVE_PREFS_KEY "Keep CPU Free"
#define BOT_HOST_RESERVE_MIN       5
#define BOT_HOST_RESERVE_MAX       75
#define BOT_HOST_RESERVE_STEP      5
#define BOT_HOST_RESERVE_DEFAULT   25
/* pct to the nearest step, then into 5 to 75. */
int  botHostReserveClamp(int pct);
/* Keep CPU free from its saved text: a number is clamped as above, and
 * NULL, "" or any other text is 0: none picked. */
int  botHostReserveParse(const char *text);

/* The built-in Bot Host on the server's own computer. When the server
 * finds that this computer is its own (CTRL_BOT_HOST_SAME_SERVER), the
 * host stops for this join: it takes no brain files (and drops the ones on
 * the way), reads no CPU, offers 0 slots and takes no bot. It stays
 * connected, so the lobby keeps its row. The next join (a new start of the
 * host) clears it, and the server checks again. It does not change Max
 * bots. */
#define BOT_HOST_RUN_SAME_SERVER_KIND 1   /* == BOT_HOST_MACHINE_SERVER */

typedef struct {
    bool sameServer;   /* stopped for this join */
} BotHostRun;

/* A new join: the host runs as normal. */
void botHostRunJoin(BotHostRun *r);
/* The server's CTRL_BOT_HOST_SAME_SERVER with its kind. True when the host
 * stops now (only for the server's computer, and only the first time). */
bool botHostRunSameServer(BotHostRun *r, uint8_t kind);
/* The host is stopped for this join. */
bool botHostRunStopped(const BotHostRun *r);
/* The slots the host offers: 0 while it is stopped. */
int  botHostRunSlots(const BotHostRun *r, int slots);

#ifdef __cplusplus
}
#endif

#endif /* BOTHOST_OPTOUT_H */
