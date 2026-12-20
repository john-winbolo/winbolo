/*
 * Tests for the pure cJSON parser in wbn_serverlist.c:
 * wbnServerListParse (GET /api/v1/games 200 body), and for
 * wbnServerListPickAddress, which chooses a row's address.
 *
 * No network. The module references
 * wbn_api_get_public_cancellable (in http.c) only from
 * wbnFetchServerList, which is stubbed in
 * test_stubs.c so the binary links without curl; the stub keeps
 * the path it was handed, so the request path is checked here
 * and the fetch itself is validated live.
 */

#include <string.h>
#include <stdlib.h>

#include "bolo_addr.h"   /* bolo_net_init, bolo_net_cleanup */
#include "test_harness.h"
#include "wbn_serverlist.h"

/* -------------------------------------------------------------------- */

static int parse_full_entry(void) {
    const char *body =
        "{"
        "\"tversion\":2,"
        "\"motd\":[\"line one\",\"line two\"],"
        "\"servers\":[{"
        "\"address\":\"play.example.net\","
        "\"port\":50000,"
        "\"server_key\":\"abc123\","
        "\"map\":\"Everard Island\","
        "\"map_md5\":\"0123456789abcdef0123456789abcdef\","
        "\"version\":\"1.0\","
        "\"country\":\"US\","
        "\"game_type\":2,"
        "\"ai\":1,"
        "\"mines\":true,"
        "\"password\":false,"
        "\"random_map\":true,"
        "\"ranked\":true,"
        "\"in_lobby\":true,"
        "\"has_lobby\":true,"
        "\"allow_new_players\":true,"
        "\"auto_lock\":false,"
        "\"allow_guests\":true,"
        "\"time_limit\":true,"
        "\"time_minutes\":30,"
        "\"free_bases\":4,"
        "\"free_pills\":8,"
        "\"num_bases\":16,"
        "\"num_pills\":12,"
        "\"num_players\":5,"
        "\"num_humans\":3,"
        "\"num_bots\":2,"
        "\"pillview\":1,"
        "\"baseview\":2,"
        "\"allyview\":3,"
        "\"alliesintrees\":true,"
        "\"overviewwindow\":1,"
        "\"lineofsight\":1,"
        "\"positionalsound\":true,"
        "\"smartpingsoff\":true,"
        "\"pillviewdecay\":45,"
        "\"baseviewdecay\":90,"
        "\"allyviewdecay\":15,"
        "\"players\":[\"alice\",\"bob\",\"carol\"]"
        "}]"
        "}";
    WbnServerList list;
    UT_ASSERT(wbnServerListParse(body, &list));
    UT_ASSERT_MSG(list.tversion == 2, "tversion=%d", list.tversion);
    UT_ASSERT_MSG(list.numMotd == 2, "numMotd=%d", list.numMotd);
    UT_ASSERT_MSG(strcmp(list.motd[0], "line one") == 0, "motd0=\"%s\"", list.motd[0]);
    UT_ASSERT_MSG(list.count == 1, "count=%d", list.count);

    const WbnServerListEntry *s = &list.servers[0];
    UT_ASSERT_MSG(strcmp(s->address, "play.example.net") == 0, "address=\"%s\"", s->address);
    UT_ASSERT_MSG(s->port == 50000, "port=%d", s->port);
    UT_ASSERT_MSG(strcmp(s->serverKey, "abc123") == 0, "serverKey=\"%s\"", s->serverKey);
    UT_ASSERT_MSG(strcmp(s->map, "Everard Island") == 0, "map=\"%s\"", s->map);
    UT_ASSERT_MSG(strcmp(s->country, "US") == 0, "country=\"%s\"", s->country);
    UT_ASSERT_MSG(s->gameType == 2, "gameType=%d", s->gameType);
    UT_ASSERT_MSG(s->ai == 1, "ai=%d", s->ai);
    UT_ASSERT_MSG(s->mines, "mines should be true");
    UT_ASSERT_MSG(!s->password, "password should be false");
    UT_ASSERT_MSG(s->randomMap && s->ranked && s->inLobby && s->hasLobby,
                  "flags should be true");
    UT_ASSERT_MSG(s->allowNewPlayers && !s->autoLock, "new-players/auto-lock");
    UT_ASSERT_MSG(s->allowGuests, "allowGuests should be true");
    UT_ASSERT_MSG(s->timeLimit && s->timeMinutes == 30, "time limit/minutes");
    UT_ASSERT_MSG(s->freeBases == 4 && s->freePills == 8, "free bases/pills");
    UT_ASSERT_MSG(s->numBases == 16 && s->numPills == 12, "total bases/pills");
    UT_ASSERT_MSG(s->numPlayers == 5 && s->numHumans == 3 && s->numBots == 2,
                  "player counts");
    UT_ASSERT_MSG(s->numPlayerNames == 3, "numPlayerNames=%d", s->numPlayerNames);
    UT_ASSERT_MSG(strcmp(s->players[1], "bob") == 0, "players1=\"%s\"", s->players[1]);
    UT_ASSERT_MSG(s->pillView == 1 && s->baseView == 2 && s->allyView == 3,
                  "view policies=%d/%d/%d", s->pillView, s->baseView, s->allyView);
    UT_ASSERT_MSG(s->alliesInTrees, "alliesInTrees should be true");
    /* 1 is the narrow overview window, and 1 is sight blocked by
     * buildings and trees. Both are 0 by default. */
    UT_ASSERT_MSG(s->overviewWindow == 1 && s->lineOfSight == 1,
                  "overview window/line of sight=%d/%d, want 1/1",
                  s->overviewWindow, s->lineOfSight);
    UT_ASSERT_MSG(s->positionalSound, "positionalSound should be true");
    UT_ASSERT_MSG(s->pillViewDecay == 45 && s->baseViewDecay == 90 &&
                      s->allyViewDecay == 15,
                  "decay secs=%d/%d/%d", s->pillViewDecay, s->baseViewDecay,
                  s->allyViewDecay);
    /* Negative sense: true means the host banned smart pings. */
    UT_ASSERT_MSG(s->smartPingsOff, "smartpingsoff should be true");

    wbnServerListFree(&list);
    return 0;
}

static int parse_forward_compat_version(void) {
    /* A higher tversion still parses the known fields. */
    const char *body =
        "{\"tversion\":99,\"unknown_top\":42,"
        "\"servers\":[{\"address\":\"h\",\"port\":1,\"extra_field\":7}]}";
    WbnServerList list;
    UT_ASSERT(wbnServerListParse(body, &list));
    UT_ASSERT_MSG(list.tversion == 99, "tversion=%d", list.tversion);
    UT_ASSERT_MSG(list.count == 1, "count=%d", list.count);
    UT_ASSERT_MSG(strcmp(list.servers[0].address, "h") == 0,
                  "address=\"%s\"", list.servers[0].address);
    UT_ASSERT_MSG(list.servers[0].port == 1, "port=%d", list.servers[0].port);
    wbnServerListFree(&list);
    return 0;
}

static int parse_defaults(void) {
    /* A server object omitting most fields -> false/0/"". */
    const char *body = "{\"servers\":[{\"address\":\"only\"}]}";
    WbnServerList list;
    UT_ASSERT(wbnServerListParse(body, &list));
    UT_ASSERT_MSG(list.tversion == 0, "tversion default=%d", list.tversion);
    UT_ASSERT_MSG(list.numMotd == 0, "numMotd default=%d", list.numMotd);
    UT_ASSERT_MSG(list.count == 1, "count=%d", list.count);

    const WbnServerListEntry *s = &list.servers[0];
    UT_ASSERT_MSG(!s->hasLobby && !s->ranked && !s->allowSpectators,
                  "missing bools default false");
    /* Absent "allow_guests" is false: a server or tracker that predates the
     * key never offered guest play. */
    UT_ASSERT_MSG(!s->allowGuests, "absent allow_guests should be false");
    UT_ASSERT_MSG(s->country[0] == '\0', "country default empty, got \"%s\"", s->country);
    UT_ASSERT_MSG(s->map[0] == '\0', "map default empty");
    UT_ASSERT_MSG(s->port == 0 && s->numPlayers == 0 && s->spectatorCount == 0,
                  "missing ints default 0");
    UT_ASSERT_MSG(s->numPlayerNames == 0, "numPlayerNames default 0");
    /* The view policies do NOT all default to 0 — an absent "baseview"
     * means bases are off (3), not always-visible. */
    UT_ASSERT_MSG(s->pillView == 0 && s->baseView == 3 && s->allyView == 0,
                  "absent view policies=%d/%d/%d, want 0/3/0",
                  s->pillView, s->baseView, s->allyView);
    UT_ASSERT_MSG(!s->alliesInTrees, "absent alliesintrees should be false");
    /* Absent "positionalsound" is off, which is what every server that
     * predates the key runs. */
    UT_ASSERT_MSG(!s->positionalSound, "absent positionalsound should be false");
    /* Absent "smartpingsoff" is false, which means smart pings are ALLOWED —
     * what every server and tracker that predates the field reports. */
    UT_ASSERT_MSG(!s->smartPingsOff,
                  "absent smartpingsoff should be false, meaning pings "
                  "are allowed");
    /* Absent overview window and line of sight are the expanded window
     * with nothing blocking sight, which is what the server ran before
     * the fields existed. */
    UT_ASSERT_MSG(s->overviewWindow == 0 && s->lineOfSight == 0,
                  "absent overview window/line of sight=%d/%d, want 0/0",
                  s->overviewWindow, s->lineOfSight);
    /* Absent decay seconds are VIEW_DECAY_DEFAULT_SECS, not 0 — a
     * tracker that has not learned the fields must not report 0s. */
    UT_ASSERT_MSG(s->pillViewDecay == 30 && s->baseViewDecay == 30 &&
                      s->allyViewDecay == 30,
                  "absent decay secs=%d/%d/%d, want 30/30/30",
                  s->pillViewDecay, s->baseViewDecay, s->allyViewDecay);
    wbnServerListFree(&list);

    /* Empty servers array -> success, count 0, nothing to free. */
    UT_ASSERT(wbnServerListParse("{\"servers\":[]}", &list));
    UT_ASSERT_MSG(list.count == 0, "empty count=%d", list.count);
    UT_ASSERT_MSG(list.servers == NULL, "empty servers should be NULL");
    wbnServerListFree(&list);
    return 0;
}

static int parse_view_out_of_range(void) {
    /* A number neither enum names — a newer tracker, or a bad row — must
     * not reach the browser as a mode with no name. Each clamps back to
     * its default. */
    const char *body =
        "{\"servers\":[{\"address\":\"h\",\"overviewwindow\":7,"
        "\"lineofsight\":-3}]}";
    WbnServerList list;
    UT_ASSERT(wbnServerListParse(body, &list));
    UT_ASSERT_MSG(list.count == 1, "count=%d", list.count);

    const WbnServerListEntry *s = &list.servers[0];
    UT_ASSERT_MSG(s->overviewWindow == 0,
                  "out-of-range overview window=%d, want 0", s->overviewWindow);
    UT_ASSERT_MSG(s->lineOfSight == 0,
                  "out-of-range line of sight=%d, want 0", s->lineOfSight);
    wbnServerListFree(&list);
    return 0;
}

static int parse_allow_guests(void) {
    /* An explicit false and a string read as no guests; a true reads as
     * guests allowed. */
    const char *body =
        "{\"servers\":[{\"address\":\"a\",\"allow_guests\":false},"
        "{\"address\":\"b\",\"allow_guests\":\"yes\"},"
        "{\"address\":\"c\",\"allow_guests\":true}]}";
    WbnServerList list;
    UT_ASSERT(wbnServerListParse(body, &list));
    UT_ASSERT_MSG(list.count == 3, "count=%d", list.count);
    UT_ASSERT_MSG(!list.servers[0].allowGuests, "false allow_guests read true");
    UT_ASSERT_MSG(!list.servers[1].allowGuests, "string allow_guests read true");
    UT_ASSERT_MSG(list.servers[2].allowGuests, "true allow_guests read false");
    wbnServerListFree(&list);
    return 0;
}

int run_wbn_serverlist_parse(void) {
    int rc;
    rc = parse_full_entry();            if (rc) return rc;
    rc = parse_forward_compat_version(); if (rc) return rc;
    rc = parse_defaults();              if (rc) return rc;
    rc = parse_view_out_of_range();     if (rc) return rc;
    rc = parse_allow_guests();          if (rc) return rc;
    return 0;
}

/* -------------------------------------------------------------------- */

static int players_skip_blanks(void) {
    /* Empty and all-whitespace usernames are skipped; count is real names. */
    const char *body =
        "{\"servers\":[{\"players\":[\"alice\",\"\",\"   \",\"bob\"]}]}";
    WbnServerList list;
    UT_ASSERT(wbnServerListParse(body, &list));
    const WbnServerListEntry *s = &list.servers[0];
    UT_ASSERT_MSG(s->numPlayerNames == 2, "numPlayerNames=%d", s->numPlayerNames);
    UT_ASSERT_MSG(strcmp(s->players[0], "alice") == 0, "players0=\"%s\"", s->players[0]);
    UT_ASSERT_MSG(strcmp(s->players[1], "bob") == 0, "players1=\"%s\"", s->players[1]);
    wbnServerListFree(&list);
    return 0;
}

static int players_clamp_to_max(void) {
    /* MAX_TANKS+4 real names -> clamped to MAX_TANKS, no overflow. */
    char body[2048];
    int n = snprintf(body, sizeof(body), "{\"servers\":[{\"players\":[");
    for (int i = 0; i < MAX_TANKS + 4; i++) {
        n += snprintf(body + n, sizeof(body) - n, "%s\"p%d\"",
                      i == 0 ? "" : ",", i);
    }
    snprintf(body + n, sizeof(body) - n, "]}]}");

    WbnServerList list;
    UT_ASSERT(wbnServerListParse(body, &list));
    UT_ASSERT_MSG(list.servers[0].numPlayerNames == MAX_TANKS,
                  "numPlayerNames=%d expected %d",
                  list.servers[0].numPlayerNames, MAX_TANKS);
    wbnServerListFree(&list);
    return 0;
}

int run_wbn_serverlist_players(void) {
    int rc;
    rc = players_skip_blanks();   if (rc) return rc;
    rc = players_clamp_to_max();  if (rc) return rc;
    return 0;
}

/* -------------------------------------------------------------------- */

static int motd_cap_and_truncate(void) {
    /* More than WBN_MOTD_LINES lines -> dropped to the cap. */
    char body[1024];
    int n = snprintf(body, sizeof(body), "{\"servers\":[],\"motd\":[");
    for (int i = 0; i < WBN_MOTD_LINES + 3; i++) {
        n += snprintf(body + n, sizeof(body) - n, "%s\"m%d\"",
                      i == 0 ? "" : ",", i);
    }
    snprintf(body + n, sizeof(body) - n, "]}");

    WbnServerList list;
    UT_ASSERT(wbnServerListParse(body, &list));
    UT_ASSERT_MSG(list.numMotd == WBN_MOTD_LINES, "numMotd=%d expected %d",
                  list.numMotd, WBN_MOTD_LINES);
    wbnServerListFree(&list);

    /* An over-long line is truncated to WBN_MOTD_LINE_LEN-1, no overflow. */
    char longbody[512];
    char longline[WBN_MOTD_LINE_LEN + 64];
    memset(longline, 'x', sizeof(longline) - 1);
    longline[sizeof(longline) - 1] = '\0';
    snprintf(longbody, sizeof(longbody),
             "{\"servers\":[],\"motd\":[\"%s\"]}", longline);
    UT_ASSERT(wbnServerListParse(longbody, &list));
    UT_ASSERT_MSG(list.numMotd == 1, "numMotd=%d", list.numMotd);
    UT_ASSERT_MSG(strlen(list.motd[0]) == WBN_MOTD_LINE_LEN - 1,
                  "motd len=%zu expected %d", strlen(list.motd[0]),
                  WBN_MOTD_LINE_LEN - 1);
    wbnServerListFree(&list);
    return 0;
}

int run_wbn_serverlist_motd(void) {
    return motd_cap_and_truncate();
}

/* -------------------------------------------------------------------- */

static int malformed_rejected(void) {
    WbnServerList list;

    /* Not JSON at all. */
    UT_ASSERT(!wbnServerListParse("Not Found", &list));
    UT_ASSERT_MSG(list.servers == NULL, "servers should be NULL on failure");
    UT_ASSERT_MSG(list.count == 0, "count should be 0 on failure");
    wbnServerListFree(&list);  /* no-op, must not crash */

    /* Valid JSON object but no servers array. */
    UT_ASSERT(!wbnServerListParse("{\"tversion\":2}", &list));
    UT_ASSERT_MSG(list.servers == NULL, "servers should be NULL on failure");
    wbnServerListFree(&list);

    /* servers present but not an array. */
    UT_ASSERT(!wbnServerListParse("{\"servers\":42}", &list));
    UT_ASSERT_MSG(list.servers == NULL, "servers should be NULL on failure");
    wbnServerListFree(&list);

    /* NULL input. */
    UT_ASSERT(!wbnServerListParse(NULL, &list));
    wbnServerListFree(&list);
    return 0;
}

int run_wbn_serverlist_malformed(void) {
    return malformed_rejected();
}

/* -------------------------------------------------------------------- */

/* The scenario, its cap and the mods a row names. */
static int scripts_parse(void) {
    WbnServerList list;
    const WbnServerListEntry *s;

    /* Keys absent: everything zero. */
    UT_ASSERT(wbnServerListParse("{\"servers\":[{\"address\":\"h\"}]}", &list));
    s = &list.servers[0];
    UT_ASSERT_MSG(s->scenarioName[0] == '\0', "absent scenario=\"%s\"",
                  s->scenarioName);
    UT_ASSERT_MSG(s->scenarioMaxPlayers == 0, "absent cap=%d",
                  s->scenarioMaxPlayers);
    UT_ASSERT_MSG(s->modCount == 0, "absent mods count=%d", s->modCount);
    wbnServerListFree(&list);

    /* An empty mods array. */
    UT_ASSERT(wbnServerListParse("{\"servers\":[{\"mods\":[]}]}", &list));
    UT_ASSERT_MSG(list.servers[0].modCount == 0, "empty mods count=%d",
                  list.servers[0].modCount);
    wbnServerListFree(&list);

    /* A scenario, its cap and two mods. */
    UT_ASSERT(wbnServerListParse(
        "{\"servers\":[{\"scenario\":\"Survival\",\"scenario_max_players\":6,"
        "\"mods\":[\"Infection\",\"Pill Tag\"]}]}", &list));
    s = &list.servers[0];
    UT_ASSERT_MSG(strcmp(s->scenarioName, "Survival") == 0, "scenario=\"%s\"",
                  s->scenarioName);
    UT_ASSERT_MSG(s->scenarioMaxPlayers == 6, "cap=%d", s->scenarioMaxPlayers);
    UT_ASSERT_MSG(s->modCount == 2, "mods count=%d", s->modCount);
    UT_ASSERT_MSG(strcmp(s->modNames[0], "Infection") == 0, "mod0=\"%s\"",
                  s->modNames[0]);
    UT_ASSERT_MSG(strcmp(s->modNames[1], "Pill Tag") == 0, "mod1=\"%s\"",
                  s->modNames[1]);
    wbnServerListFree(&list);

    /* Ten names: the first nine are kept and the tenth dropped. */
    UT_ASSERT(wbnServerListParse(
        "{\"servers\":[{\"mods\":[\"m0\",\"m1\",\"m2\",\"m3\",\"m4\","
        "\"m5\",\"m6\",\"m7\",\"m8\",\"m9\"]}]}", &list));
    s = &list.servers[0];
    UT_ASSERT_MSG(s->modCount == WBN_SERVERLIST_MODS_MAX,
                  "ten mods kept %d, expected %d", s->modCount,
                  WBN_SERVERLIST_MODS_MAX);
    UT_ASSERT_MSG(strcmp(s->modNames[8], "m8") == 0, "mod8=\"%s\"",
                  s->modNames[8]);
    wbnServerListFree(&list);

    /* A non-string and an empty entry are skipped without taking a slot. */
    UT_ASSERT(wbnServerListParse(
        "{\"servers\":[{\"mods\":[\"A\",12,null,\"\",\"B\"]}]}", &list));
    s = &list.servers[0];
    UT_ASSERT_MSG(s->modCount == 2, "mixed mods count=%d, expected 2",
                  s->modCount);
    UT_ASSERT_MSG(strcmp(s->modNames[0], "A") == 0, "mod0=\"%s\"",
                  s->modNames[0]);
    UT_ASSERT_MSG(strcmp(s->modNames[1], "B") == 0, "mod1=\"%s\"",
                  s->modNames[1]);
    wbnServerListFree(&list);

    /* A 70-byte name: 62 ASCII bytes, an é at 62..63, then six more. The
       cut at 63 would split the é, so it goes whole and 62 bytes are kept.
       Both the scenario and a mod are cut the same way. */
    {
        char name[71];
        char body[256];
        memset(name, 'x', 62);
        name[62] = (char)0xC3;
        name[63] = (char)0xA9;
        memset(name + 64, 'y', 6);
        name[70] = '\0';
        snprintf(body, sizeof(body),
                 "{\"servers\":[{\"scenario\":\"%s\",\"mods\":[\"%s\"]}]}",
                 name, name);
        UT_ASSERT(wbnServerListParse(body, &list));
        s = &list.servers[0];
        UT_ASSERT_MSG(strlen(s->scenarioName) == 62,
                      "long scenario kept %zu bytes, expected 62",
                      strlen(s->scenarioName));
        UT_ASSERT_MSG(memcmp(s->scenarioName, name, 62) == 0,
                      "long scenario's kept bytes differ");
        UT_ASSERT_MSG(s->modCount == 1, "long mod count=%d", s->modCount);
        UT_ASSERT_MSG(strlen(s->modNames[0]) == 62,
                      "long mod kept %zu bytes, expected 62",
                      strlen(s->modNames[0]));
        wbnServerListFree(&list);
    }

    /* The cap is clamped to a byte. */
    UT_ASSERT(wbnServerListParse(
        "{\"servers\":[{\"scenario_max_players\":300},"
        "{\"scenario_max_players\":-4}]}", &list));
    UT_ASSERT_MSG(list.servers[0].scenarioMaxPlayers == 255,
                  "cap 300 read as %d, expected 255",
                  list.servers[0].scenarioMaxPlayers);
    UT_ASSERT_MSG(list.servers[1].scenarioMaxPlayers == 0,
                  "cap -4 read as %d, expected 0",
                  list.servers[1].scenarioMaxPlayers);
    wbnServerListFree(&list);

    /* A scenario that is not a string reads as none. */
    UT_ASSERT(wbnServerListParse(
        "{\"servers\":[{\"scenario\":42}]}", &list));
    UT_ASSERT_MSG(list.servers[0].scenarioName[0] == '\0',
                  "a numeric scenario read as \"%s\"",
                  list.servers[0].scenarioName);
    wbnServerListFree(&list);
    return 0;
}

int run_wbn_serverlist_scripts(void) {
    return scripts_parse();
}

/* -------------------------------------------------------------------- */

/* The host's server name and description a row carries. */
static int server_text_parse(void) {
    WbnServerList list;
    const WbnServerListEntry *s;

    /* Absent, null and not a string all read as none. */
    UT_ASSERT(wbnServerListParse(
        "{\"servers\":[{\"address\":\"h\"},"
        "{\"server_name\":null,\"server_description\":null},"
        "{\"server_name\":7,\"server_description\":[\"x\"]}]}", &list));
    UT_ASSERT_MSG(list.count == 3, "count=%d", list.count);
    for (int i = 0; i < list.count; i++) {
        s = &list.servers[i];
        UT_ASSERT_MSG(s->serverName[0] == '\0', "row %d name=\"%s\"", i,
                      s->serverName);
        UT_ASSERT_MSG(s->serverDescription[0] == '\0', "row %d desc=\"%s\"",
                      i, s->serverDescription);
    }
    wbnServerListFree(&list);

    /* Both set, with UTF-8 kept. */
    UT_ASSERT(wbnServerListParse(
        "{\"servers\":[{\"server_name\":\"Andy's Den\","
        "\"server_description\":\"Friday night games, all welcome. D\xc3\xa9j\xc3\xa0\"}]}",
        &list));
    s = &list.servers[0];
    UT_ASSERT_MSG(strcmp(s->serverName, "Andy's Den") == 0, "name=\"%s\"",
                  s->serverName);
    UT_ASSERT_MSG(strcmp(s->serverDescription,
                         "Friday night games, all welcome. D\xc3\xa9j\xc3\xa0") == 0,
                  "desc=\"%s\"", s->serverDescription);
    wbnServerListFree(&list);

    /* Cleaned on read: a tab and newlines fold to one space, an RTL
       override (U+202E) is dropped. */
    UT_ASSERT(wbnServerListParse(
        "{\"servers\":[{\"server_name\":\" a\\tb\\n\\nc \","
        "\"server_description\":\"x\xe2\x80\xaey\"}]}", &list));
    s = &list.servers[0];
    UT_ASSERT_MSG(strcmp(s->serverName, "a b c") == 0, "name=\"%s\"",
                  s->serverName);
    UT_ASSERT_MSG(strcmp(s->serverDescription, "xy") == 0, "desc=\"%s\"",
                  s->serverDescription);
    wbnServerListFree(&list);

    /* Over the caps: 40 bytes of name keep 32, and 210 bytes of
       description keep 200, the whole of what the tracker may hold. */
    {
        char name[41];
        char desc[211];
        char body[400];
        memset(name, 'n', 40);
        name[40] = '\0';
        memset(desc, 'd', 210);
        desc[210] = '\0';
        snprintf(body, sizeof(body),
                 "{\"servers\":[{\"server_name\":\"%s\","
                 "\"server_description\":\"%s\"}]}", name, desc);
        UT_ASSERT(wbnServerListParse(body, &list));
        s = &list.servers[0];
        UT_ASSERT_MSG(strlen(s->serverName) == SERVER_NAME_MAX,
                      "long name kept %zu bytes, expected %d",
                      strlen(s->serverName), SERVER_NAME_MAX);
        UT_ASSERT_MSG(strlen(s->serverDescription) == SERVER_DESC_MAX,
                      "long desc kept %zu bytes, expected %d",
                      strlen(s->serverDescription), SERVER_DESC_MAX);
        wbnServerListFree(&list);
    }

    /* A name of 17 three-byte characters (51 bytes) is cut on a character
       boundary: ten characters, 30 bytes. */
    {
        char name[52];
        char body[128];
        for (int i = 0; i < 17; i++) {
            name[i * 3]     = (char)0xE6;   /* U+65E5 */
            name[i * 3 + 1] = (char)0x97;
            name[i * 3 + 2] = (char)0xA5;
        }
        name[51] = '\0';
        snprintf(body, sizeof(body),
                 "{\"servers\":[{\"server_name\":\"%s\"}]}", name);
        UT_ASSERT(wbnServerListParse(body, &list));
        s = &list.servers[0];
        UT_ASSERT_MSG(strlen(s->serverName) == 30,
                      "wide name kept %zu bytes, expected 30",
                      strlen(s->serverName));
        UT_ASSERT_MSG(memcmp(s->serverName, name, 30) == 0,
                      "wide name's kept bytes differ");
        wbnServerListFree(&list);
    }
    return 0;
}

int run_wbn_serverlist_server_text(void) {
    return server_text_parse();
}

/* -------------------------------------------------------------------- */

/* "address6" beside "address". getaddrinfo reads the IPv6 text and needs
 * Winsock started on Windows, so the cases run between bolo_net_init and
 * bolo_net_cleanup. */
static int address6_parse(void) {
    WbnServerList list;
    const WbnServerListEntry *s;

    /* Both set: each kept in its own field. A long-form IPv6 address is
       kept in its short printed form. */
    UT_ASSERT(wbnServerListParse(
        "{\"servers\":[{\"address\":\"203.0.113.5\",\"address6\":\"2001:db8::1\"},"
        "{\"address\":\"203.0.113.6\","
        "\"address6\":\"2001:0db8:0000:0000:0000:0000:0000:0002\"}]}", &list));
    UT_ASSERT_MSG(list.count == 2, "count=%d", list.count);
    s = &list.servers[0];
    UT_ASSERT_MSG(strcmp(s->address, "203.0.113.5") == 0, "address=\"%s\"",
                  s->address);
    UT_ASSERT_MSG(strcmp(s->address6, "2001:db8::1") == 0, "address6=\"%s\"",
                  s->address6);
    UT_ASSERT_MSG(strcmp(list.servers[1].address6, "2001:db8::2") == 0,
                  "long-form address6=\"%s\"", list.servers[1].address6);
    wbnServerListFree(&list);

    /* No "address6" key: today's shape, address6 empty. */
    UT_ASSERT(wbnServerListParse(
        "{\"servers\":[{\"address\":\"play.example.net\",\"port\":27500}]}",
        &list));
    s = &list.servers[0];
    UT_ASSERT_MSG(strcmp(s->address, "play.example.net") == 0,
                  "address=\"%s\"", s->address);
    UT_ASSERT_MSG(s->address6[0] == '\0', "absent address6=\"%s\"",
                  s->address6);
    wbnServerListFree(&list);

    /* A host listed by its IPv6 address only: address empty. */
    UT_ASSERT(wbnServerListParse(
        "{\"servers\":[{\"address\":\"\",\"address6\":\"2001:db8::7\"}]}",
        &list));
    s = &list.servers[0];
    UT_ASSERT_MSG(s->address[0] == '\0', "address=\"%s\"", s->address);
    UT_ASSERT_MSG(strcmp(s->address6, "2001:db8::7") == 0, "address6=\"%s\"",
                  s->address6);
    wbnServerListFree(&list);

    /* Each of these is stored as empty: not an address, an IPv4 address, a
       bracketed address with a port, an IPv4-mapped address, link-local,
       loopback, unspecified, an empty string, a number, null. */
    {
        static const char *const refused[] = {
            "\"not an address\"",
            "\"203.0.113.5\"",
            "\"[2001:db8::1]:27500\"",
            "\"::ffff:203.0.113.5\"",
            "\"fe80::1\"",
            "\"::1\"",
            "\"::\"",
            "\"\"",
            "42",
            "null",
        };
        for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
            char body[160];
            snprintf(body, sizeof(body),
                     "{\"servers\":[{\"address\":\"203.0.113.5\","
                     "\"address6\":%s}]}", refused[i]);
            UT_ASSERT_MSG(wbnServerListParse(body, &list), "parse %s",
                          refused[i]);
            s = &list.servers[0];
            UT_ASSERT_MSG(s->address6[0] == '\0', "address6 %s kept as \"%s\"",
                          refused[i], s->address6);
            UT_ASSERT_MSG(strcmp(s->address, "203.0.113.5") == 0,
                          "address beside %s=\"%s\"", refused[i], s->address);
            wbnServerListFree(&list);
        }
    }
    return 0;
}

int run_wbn_serverlist_address6(void) {
    int rc;
    bolo_net_init();
    rc = address6_parse();
    bolo_net_cleanup();
    return rc;
}

/* -------------------------------------------------------------------- */

/* Fills a row with the two address fields and nothing else. */
static void pickRow(WbnServerListEntry *e, const char *address,
                    const char *address6) {
    memset(e, 0, sizeof(*e));
    snprintf(e->address, sizeof(e->address), "%s", address);
    snprintf(e->address6, sizeof(e->address6), "%s", address6);
}

/* Asserts wbnServerListPickAddress gives want (NULL: returns false). */
static int expectPick(const char *address, const char *address6, bool v4,
                      bool v6, const char *want) {
    WbnServerListEntry e;
    char out[64];
    bool ok;
    pickRow(&e, address, address6);
    out[0] = 'x';
    out[1] = '\0';
    ok = wbnServerListPickAddress(&e, v4, v6, out, sizeof(out));
    if (want == NULL) {
        UT_ASSERT_MSG(!ok, "\"%s\"/\"%s\" v4=%d v6=%d picked \"%s\", want none",
                      address, address6, (int)v4, (int)v6, out);
        UT_ASSERT_MSG(out[0] == '\0', "out not cleared: \"%s\"", out);
    } else {
        UT_ASSERT_MSG(ok, "\"%s\"/\"%s\" v4=%d v6=%d picked none, want \"%s\"",
                      address, address6, (int)v4, (int)v6, want);
        UT_ASSERT_MSG(strcmp(out, want) == 0,
                      "\"%s\"/\"%s\" v4=%d v6=%d picked \"%s\", want \"%s\"",
                      address, address6, (int)v4, (int)v6, out, want);
    }
    return 0;
}

static int pick_address_rules(void) {
    const char *v4 = "203.0.113.5";
    const char *v6 = "2001:db8::1";

    /* An IPv4 address and an IPv4 route: the IPv4 address, whatever else. */
    if (expectPick(v4, v6, true, true, v4)) return 1;
    if (expectPick(v4, v6, true, false, v4)) return 1;
    if (expectPick(v4, "", true, false, v4)) return 1;
    /* No IPv4 route, an IPv6 address and an IPv6 route: the IPv6 address. */
    if (expectPick(v4, v6, false, true, v6)) return 1;
    if (expectPick("", v6, false, true, v6)) return 1;
    if (expectPick("", v6, true, true, v6)) return 1;
    /* No route that fits, but an IPv4 address or name: that, for NAT64. */
    if (expectPick(v4, v6, false, false, v4)) return 1;
    if (expectPick(v4, "", false, false, v4)) return 1;
    if (expectPick(v4, "", false, true, v4)) return 1;
    if (expectPick("play.example.net", "", false, false, "play.example.net"))
        return 1;
    /* Only an IPv6 address and no IPv6 route: nothing. */
    if (expectPick("", v6, true, false, NULL)) return 1;
    if (expectPick("", v6, false, false, NULL)) return 1;
    /* Both empty: nothing, whatever the routes. */
    if (expectPick("", "", true, true, NULL)) return 1;
    if (expectPick("", "", false, false, NULL)) return 1;

    /* NULL row or no room: false. */
    {
        char out[8];
        WbnServerListEntry e;
        pickRow(&e, v4, "");
        UT_ASSERT(!wbnServerListPickAddress(NULL, true, true, out, sizeof(out)));
        UT_ASSERT(!wbnServerListPickAddress(&e, true, true, out, 0));
        UT_ASSERT(!wbnServerListPickAddress(&e, true, true, NULL, sizeof(out)));
    }
    return 0;
}

/* A list in the shape the site sends today, with no "address6" anywhere,
 * picks every row's own "address" for every pair of route flags. */
static int pick_address_old_list(void) {
    const char *body =
        "{\"servers\":["
        "{\"address\":\"203.0.113.5\",\"port\":27500},"
        "{\"address\":\"play.example.net\",\"port\":27501},"
        "{\"address\":\"198.51.100.9\",\"port\":50000}]}";
    WbnServerList list;
    UT_ASSERT(wbnServerListParse(body, &list));
    UT_ASSERT_MSG(list.count == 3, "count=%d", list.count);
    for (int flags = 0; flags < 4; flags++) {
        bool v4 = (flags & 1) != 0;
        bool v6 = (flags & 2) != 0;
        for (int i = 0; i < list.count; i++) {
            char out[64];
            UT_ASSERT_MSG(wbnServerListPickAddress(&list.servers[i], v4, v6,
                                                   out, sizeof(out)),
                          "row %d v4=%d v6=%d picked none", i, (int)v4,
                          (int)v6);
            UT_ASSERT_MSG(strcmp(out, list.servers[i].address) == 0,
                          "row %d v4=%d v6=%d picked \"%s\", want \"%s\"", i,
                          (int)v4, (int)v6, out, list.servers[i].address);
        }
    }
    wbnServerListFree(&list);
    return 0;
}

int run_wbn_serverlist_pick_address(void) {
    int rc;
    rc = pick_address_rules();     if (rc) return rc;
    rc = pick_address_old_list();  if (rc) return rc;
    return 0;
}

/* -------------------------------------------------------------------- */

/* wbnFetchServerList asks for the list with v6=1. The
 * wbn_api_get_public_cancellable stub in test_stubs.c refuses every request
 * and keeps the path it was handed. */
int run_wbn_serverlist_fetch_path(void) {
    WbnServerList list;
    volatile int cancel = 0;
    UT_ASSERT(!wbnFetchServerList(&list, NULL));
    UT_ASSERT_MSG(list.count == 0 && list.servers == NULL,
                  "a refused fetch left count=%d", list.count);
    UT_ASSERT_MSG(strcmp(ut_wbn_get_public_last_path(), "games?v6=1") == 0,
                  "path=\"%s\"", ut_wbn_get_public_last_path());
    UT_ASSERT(ut_wbn_get_public_last_cancel_flag() == NULL);

    /* The caller's flag reaches the request: without it a finder that is
     * left mid-search waits the request out. */
    UT_ASSERT(!wbnFetchServerList(&list, &cancel));
    UT_ASSERT(ut_wbn_get_public_last_cancel_flag() == &cancel);

    /* A fetch the caller gave up on is a failed fetch with an empty list,
     * the same as a refused one. */
    cancel = 1;
    list.count = 7;
    UT_ASSERT(!wbnFetchServerList(&list, &cancel));
    UT_ASSERT(ut_wbn_get_public_last_cancel_flag() == &cancel);
    UT_ASSERT_MSG(list.count == 0 && list.servers == NULL,
                  "a cancelled fetch left count=%d", list.count);
    return 0;
}
