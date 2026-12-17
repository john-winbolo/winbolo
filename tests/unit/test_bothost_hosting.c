/*
 * The Bot Host settings of a game hosted from the client
 * (server_bothost_hosting.h): the Hosting tab's address list check, the
 * Official / Custom word, the plan a hosted game applies, and the three
 * [HOSTING] keys in the client config.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "server_bothost_hosting.h"
#include "common/prefs.h"
#include "common/prefs_doc.h"
#include "test_harness.h"

static void settingsSet(ServerBotHostSettings *s, const char *list,
                        const char *key, bool custom) {
    memset(s, 0, sizeof(*s));
    SDL_strlcpy(s->list, list, sizeof(s->list));
    SDL_strlcpy(s->key, key, sizeof(s->key));
    s->custom = custom;
}

/* ================================================================
 * 1. The list check, the brain code word and the plan.
 * ================================================================ */
int run_bothost_hosting_settings(void) {
    char err[256];
    ServerBotHostSettings s;
    ServerBotHostPlan p;

    /* Blank: no Bot Hosts, and no error. */
    UT_ASSERT(serverBotHostListBlank(NULL));
    UT_ASSERT(serverBotHostListBlank(""));
    UT_ASSERT(serverBotHostListBlank(" ,\t, # no hosts"));
    UT_ASSERT(!serverBotHostListBlank("10.0.0.1"));
    strcpy(err, "x");
    UT_ASSERT(serverBotHostListCheck("", err, sizeof(err)));
    UT_ASSERT(err[0] == '\0');
    UT_ASSERT(serverBotHostListCheck("  ", err, sizeof(err)));

    /* The dedicated server's own list format. */
    UT_ASSERT(serverBotHostListCheck(
        "192.168.0.130,192.168.0.58,192.168.0.25", err, sizeof(err)));
    UT_ASSERT(serverBotHostListCheck("192.168.0.130:27510, lan-box",
                                     err, sizeof(err)));
    UT_ASSERT(!serverBotHostListCheck("192.168.0.130:0", err, sizeof(err)));
    UT_ASSERT(err[0] != '\0');
    UT_ASSERT(!serverBotHostListCheck("10.0.0.1:12x", err, sizeof(err)));
    UT_ASSERT(!serverBotHostListCheck("::1", err, sizeof(err)));

    /* Official is the default, as -bothost-code. */
    UT_ASSERT(serverBotHostCodeParse("Custom"));
    UT_ASSERT(serverBotHostCodeParse("custom"));
    UT_ASSERT(!serverBotHostCodeParse("Official"));
    UT_ASSERT(!serverBotHostCodeParse(""));
    UT_ASSERT(!serverBotHostCodeParse(NULL));
    UT_ASSERT(!serverBotHostCodeParse("Customs"));
    UT_ASSERT(strcmp(serverBotHostCodeWord(true), "Custom") == 0);
    UT_ASSERT(strcmp(serverBotHostCodeWord(false), "Official") == 0);
    UT_ASSERT(serverBotHostCodeParse(serverBotHostCodeWord(true)));
    UT_ASSERT(!serverBotHostCodeParse(serverBotHostCodeWord(false)));

    /* Nothing set: no list, no key, Official (a hosted game as before). */
    settingsSet(&s, "", "", false);
    p = serverBotHostSettingsPlan(&s, false);
    UT_ASSERT(!p.useList && !p.useKey && !p.custom);
    p = serverBotHostSettingsPlan(NULL, false);
    UT_ASSERT(!p.useList && !p.useKey && !p.custom);

    /* The bench bats' -bothosts ... -bothost-code custom. */
    settingsSet(&s, "192.168.0.130,192.168.0.58,192.168.0.25", "", true);
    p = serverBotHostSettingsPlan(&s, false);
    UT_ASSERT(p.useList && !p.useKey && p.custom);
    /* An official-only build keeps Official. */
    p = serverBotHostSettingsPlan(&s, true);
    UT_ASSERT(p.useList && !p.useKey && !p.custom);

    /* A bad list is not used; the key and the code still are. */
    settingsSet(&s, "192.168.0.130:99999", "secret", true);
    p = serverBotHostSettingsPlan(&s, false);
    UT_ASSERT(!p.useList && p.useKey && p.custom);
    return 0;
}

/* ================================================================
 * 2. The client config keeps the three keys, and does not send them to
 *    WinBolo.net ([HOSTING] is a device-local section).
 * ================================================================ */
int run_bothost_hosting_prefs(void) {
    char path[1024];
    char buf[64];
    char *body;
    PrefsDoc *up;
    ServerBotHostSettings s;
    ServerBotHostPlan p;

    UT_ASSERT(utScratchPath(path, sizeof(path), "bothost_hosting_prefs.json"));
    remove(path);
    prefsInit(path);
    UT_ASSERT(prefsSetString(SERVER_BOT_HOSTS_PREFS_SECTION,
                             SERVER_BOT_HOSTS_PREFS_KEY,
                             "192.168.0.130,192.168.0.58:27510"));
    UT_ASSERT(prefsSetString(SERVER_BOT_HOSTS_PREFS_SECTION,
                             SERVER_BOT_HOST_KEY_PREFS_KEY, "lan-key"));
    UT_ASSERT(prefsSetString(SERVER_BOT_HOSTS_PREFS_SECTION,
                             SERVER_BOT_HOST_CODE_PREFS_KEY,
                             serverBotHostCodeWord(true)));
    body = prefsSerializeForUpload();
    UT_ASSERT(body != NULL);
    up = prefsDocParseJson(body);
    free(body);
    UT_ASSERT(up != NULL);
    prefsDocGetString(up, SERVER_BOT_HOSTS_PREFS_SECTION,
                      SERVER_BOT_HOST_KEY_PREFS_KEY, "<absent>", buf,
                      sizeof(buf));
    prefsDocFree(up);
    UT_ASSERT_MSG(strcmp(buf, "<absent>") == 0,
                  "the Bot Host key went into the upload body: '%s'", buf);
    prefsShutdown();

    /* Read back as gamefront.c reads them. */
    prefsInit(path);
    memset(&s, 0, sizeof(s));
    prefsGetString(SERVER_BOT_HOSTS_PREFS_SECTION, SERVER_BOT_HOSTS_PREFS_KEY,
                   "", s.list, sizeof(s.list));
    prefsGetString(SERVER_BOT_HOSTS_PREFS_SECTION,
                   SERVER_BOT_HOST_KEY_PREFS_KEY, "", s.key, sizeof(s.key));
    prefsGetString(SERVER_BOT_HOSTS_PREFS_SECTION,
                   SERVER_BOT_HOST_CODE_PREFS_KEY, "Official", buf,
                   sizeof(buf));
    s.custom = serverBotHostCodeParse(buf);
    prefsShutdown();
    remove(path);
    UT_ASSERT(strcmp(s.list, "192.168.0.130,192.168.0.58:27510") == 0);
    UT_ASSERT(strcmp(s.key, "lan-key") == 0);
    UT_ASSERT(s.custom);
    p = serverBotHostSettingsPlan(&s, false);
    UT_ASSERT(p.useList && p.useKey && p.custom);

    /* A config from before the setting: no Bot Hosts, Official. */
    remove(path);
    prefsInit(path);
    memset(&s, 0, sizeof(s));
    prefsGetString(SERVER_BOT_HOSTS_PREFS_SECTION, SERVER_BOT_HOSTS_PREFS_KEY,
                   "", s.list, sizeof(s.list));
    prefsGetString(SERVER_BOT_HOSTS_PREFS_SECTION,
                   SERVER_BOT_HOST_CODE_PREFS_KEY, "Official", buf,
                   sizeof(buf));
    s.custom = serverBotHostCodeParse(buf);
    prefsShutdown();
    remove(path);
    p = serverBotHostSettingsPlan(&s, false);
    UT_ASSERT(!p.useList && !p.useKey && !p.custom);
    printf("  Bot Host list, key and code saved and read back\n");
    return 0;
}
