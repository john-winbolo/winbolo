/*
 * WinBolo - The Bot Host settings of a game hosted from the client.
 *
 * The dedicated server takes its Bot Hosts from the command line:
 * -bothosts <ip[:port],...>, -bothostkey <key> and -bothost-code
 * official|custom (servermain.c). A game hosted from the client's game
 * finder has no command line, so the Settings dialog's Hosting tab keeps
 * the same three values in the client config ([HOSTING] "Bot Hosts",
 * "Bot Host Key", "Bot Host Code"), and gamefront.c hands them to the
 * server here when it starts the hosted game. The checks and setters are
 * the dedicated server's own (botHostAddrListLoad,
 * transportUdpServerSetBotHostList / Key / Code).
 */

#ifndef WINBOLO_SERVER_BOTHOST_HOSTING_H
#define WINBOLO_SERVER_BOTHOST_HOSTING_H

#include <stdbool.h>
#include <stddef.h>

#include "server_sim.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The Bot Host address text: 16 entries (BOT_HOST_LINK_MAX_ADDRS) of a
 * host name and a port fit with room. */
#define SERVER_BOT_HOSTS_TEXT_LEN 1024
/* The longest key (== JOIN_BOT_HOST_KEY_LEN, checked in the .c file). */
#define SERVER_BOT_HOST_KEY_MAX   64

/* The client config's places. [HOSTING] is never sent to WinBolo.net
 * (prefs.c kDeviceLocalSections), so the key stays on this computer. */
#define SERVER_BOT_HOSTS_PREFS_SECTION  "HOSTING"
#define SERVER_BOT_HOSTS_PREFS_KEY      "Bot Hosts"
#define SERVER_BOT_HOST_KEY_PREFS_KEY   "Bot Host Key"
#define SERVER_BOT_HOST_CODE_PREFS_KEY  "Bot Host Code"

typedef struct {
    char list[SERVER_BOT_HOSTS_TEXT_LEN];  /* -bothosts; blank: none */
    char key[SERVER_BOT_HOST_KEY_MAX + 1]; /* -bothostkey; "": none */
    bool custom;                           /* -bothost-code custom */
} ServerBotHostSettings;

/* What the start of a hosted game does with the settings. */
typedef struct {
    bool useList; /* the address list is set (-bothosts) */
    bool useKey;  /* the key is set (-bothostkey) */
    bool custom;  /* the brain code is custom (-bothost-code custom) */
} ServerBotHostPlan;

/* True when text holds no entry: NULL, empty, or only spaces, commas and
 * '#' comments. That is no Bot Hosts, as with no -bothosts. */
bool serverBotHostListBlank(const char *text);

/* The -bothosts check without the name lookup: true for a blank text or a
 * list the dedicated server takes (botHostAddrListLoad). False, with the
 * parser's reason in err, for anything else. */
bool serverBotHostListCheck(const char *text, char *err, size_t errSz);

/* The saved word of the brain code: "Custom" (any case) is custom; any
 * other text, NULL included, is Official, the dedicated server's default. */
bool serverBotHostCodeParse(const char *word);
const char *serverBotHostCodeWord(bool custom);

/* The plan for these settings. officialOnly: this client was built with
 * WINBOLO_BOTHOST_OFFICIAL_ONLY, so the brain code is always Official. A
 * list that fails serverBotHostListCheck is not used. */
ServerBotHostPlan serverBotHostSettingsPlan(const ServerBotHostSettings *s,
                                            bool officialOnly);

/* The free CPU percent a hosted server keeps for its own bots: the host's
 * Keep CPU free box (transportUdpServerSetOwnReserve). Call with the
 * server mutex held. */
void serverBotHostOwnReserveApply(int pct);

/* Apply the settings to a hosted server, after serverInstanceStartup, as
 * servermain.c applies -bothostkey, -bothosts and -bothost-code. The
 * players' own Bot Hosts stay off (as -noplayerbothosts), as a hosted game
 * had them before. Call with the server mutex held: the host timer is
 * already ticking the sim. False when the list or the key was not taken
 * (the reason goes to stderr); the brain code is set either way. */
bool serverBotHostSettingsApply(ServerSim *sim,
                                const ServerBotHostSettings *s,
                                bool officialOnly);

#ifdef __cplusplus
}
#endif

#endif /* WINBOLO_SERVER_BOTHOST_HOSTING_H */
