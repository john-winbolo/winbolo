/*
 * WinBolo - The Bot Host settings of a game hosted from the client.
 * See server_bothost_hosting.h.
 */

#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h> /* SDL_strcasecmp */

#include "platform_types.h" /* BOLO_STATIC_ASSERT */
#include "bot_host_link.h"  /* BotHostAddrList, botHostAddrListLoad */
#include "transport_udp.h"  /* transportUdpServerSetBotHost*, JOIN_BOT_HOST_KEY_LEN */
#include "server_bothost_hosting.h"
#include "../common/wb_log.h"

BOLO_STATIC_ASSERT(SERVER_BOT_HOST_KEY_MAX == JOIN_BOT_HOST_KEY_LEN,
                   bot_host_key_length_matches_the_join_packet);

bool serverBotHostListBlank(const char *text) {
    const char *p = text;
    if (p == NULL) return true;
    while (*p != '\0') {
        if (*p == '#') {
            while (*p != '\0' && *p != '\n') p++;
            continue;
        }
        if (*p != ',' && *p != ' ' && *p != '\t' && *p != '\r' &&
            *p != '\n') {
            return false;
        }
        p++;
    }
    return true;
}

bool serverBotHostListCheck(const char *text, char *err, size_t errSz) {
    BotHostAddrList list;
    if (err != NULL && errSz > 0) err[0] = '\0';
    if (serverBotHostListBlank(text)) return true;
    return botHostAddrListLoad(text, &list, err, errSz);
}

bool serverBotHostCodeParse(const char *word) {
    return word != NULL && SDL_strcasecmp(word, "Custom") == 0;
}

const char *serverBotHostCodeWord(bool custom) {
    return custom ? "Custom" : "Official";
}

ServerBotHostPlan serverBotHostSettingsPlan(const ServerBotHostSettings *s,
                                            bool officialOnly) {
    ServerBotHostPlan plan;
    memset(&plan, 0, sizeof(plan));
    if (s == NULL) return plan;
    plan.useList = !serverBotHostListBlank(s->list) &&
                   serverBotHostListCheck(s->list, NULL, 0);
    plan.useKey = s->key[0] != '\0';
    plan.custom = s->custom && !officialOnly;
    return plan;
}

void serverBotHostOwnReserveApply(int pct) {
    transportUdpServerSetOwnReserve(pct);
}

bool serverBotHostSettingsApply(ServerSim *sim,
                                const ServerBotHostSettings *s,
                                bool officialOnly) {
    ServerBotHostPlan plan;
    bool ok = true;
    if (sim == NULL || s == NULL) return false;
    plan = serverBotHostSettingsPlan(s, officialOnly);
    /* The players' own Bot Hosts are on, as on a dedicated server with no
     * -noplayerbothosts: each player who joins is sent a ticket, and that
     * player's client offers its computer for this game's bots. The
     * host's own client gets no bots: it is on the server's computer. */
    transportUdpServerSetPlayerBotHosts(sim, true);
    if (plan.useKey && !transportUdpServerSetBotHostKey(sim, s->key)) {
        WB_CONSOLE_WARN(WB_LOG_CAT_SERVER, "Bot Host key not used");
        ok = false;
    }
    if (plan.useList) {
        if (!transportUdpServerSetBotHostList(sim, s->list)) {
            WB_CONSOLE_WARN(WB_LOG_CAT_SERVER, "Bot Host list not used");
            ok = false;
        }
    } else if (!serverBotHostListBlank(s->list)) {
        char err[256];
        serverBotHostListCheck(s->list, err, sizeof(err));
        WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                        "[bothost] Bot Host addresses not used: %s", err);
        ok = false;
    }
    if (s->custom && officialOnly) {
        WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                        "[bothost] this build runs only official brains on "
                        "Bot Hosts; the brain code is official");
    }
    transportUdpServerSetBotHostCode(plan.custom);
    return ok;
}
