/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The page a script describes for itself, and what a script saves between
 * games.
 *
 *   scenario_page_blob     — a page and its presets packed and read back, an
 *       element of a type this build does not know kept with its children,
 *       and every cut length of the bytes refused.
 *   scenario_page_eval     — conditions, and values in braces.
 *   scenario_page_presets  — which preset a set of values is, a setting one
 *       preset leaves out standing at its default there, and Custom.
 *   scenario_page_shipped  — the four shipped scripts with a page read with
 *       no server running, Survival's three presets, and Medium being the
 *       round it plays with nothing chosen.
 *   scenario_page_dropped  — a page with a bad element: the bad one is
 *       dropped and the rest is kept.
 *   scenario_page_function — a page a function makes, from the values and the
 *       saves it is asked for with, and one whose function fails.
 *   scenario_store_files   — values written, forgotten and read back from
 *       their file, and a file that does not read not written over.
 *   scenario_store_lua     — game.save_set in one round is read by
 *       game.save_get in the next.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "global.h"
#include "everard_map.h"
#include "game_sim.h"
#include "server_sim.h"
#include "server_sim_internal.h"
#include "server_sim_lifecycle.h"
#include "server_sim_scenario.h"
#include "server/sim/server_sim_shared.h" /* serverSimSetActive */
#include "scenario_host.h"
#include "scenario_page.h"
#include "scenario_page_eval.h"
#include "scenario_store.h"
#include "test_harness.h"

#ifndef WB_DATA_MAPS_DIR
#define WB_DATA_MAPS_DIR "data/maps"
#endif

static char pgDir[256];

static void pgRemoveDir(void) {
    int    count = 0;
    char **names = SDL_GlobDirectory(pgDir, "*", 0, &count);
    int    i;

    for (i = 0; names != NULL && i < count; i++) {
        char child[512];

        snprintf(child, sizeof(child), "%s/%s", pgDir, names[i]);
        remove(child);
    }
    SDL_free(names);
    SDL_RemovePath(pgDir);
}

/* A per-case name: ctest runs the cases as separate processes in one
 * directory. */
static bool pgMakeDir(const char *tag) {
    snprintf(pgDir, sizeof(pgDir), "wbtest_scenario_page_%s", tag);
    pgRemoveDir();
    return SDL_CreateDirectory(pgDir);
}

static bool pgWrite(const char *name, const char *text) {
    char path[512];

    snprintf(path, sizeof(path), "%s/%s", pgDir, name);
    return SDL_SaveFile(path, text, strlen(text));
}

static ScnSetting pgInt(const char *id, int32_t min, int32_t max,
                        int32_t def) {
    ScnSetting s;

    memset(&s, 0, sizeof(s));
    SDL_strlcpy(s.id, id, sizeof(s.id));
    s.type = SCN_SETTING_TYPE_INT;
    s.min  = min;
    s.max  = max;
    s.step = 1;
    s.def  = def;
    return s;
}

static void pgPreset(ScnPreset *p, const char *name, int32_t a, bool hasB,
                     int32_t b) {
    memset(p, 0, sizeof(*p));
    SDL_strlcpy(p->name, name, sizeof(p->name));
    SDL_strlcpy(p->id[0], "a", sizeof(p->id[0]));
    p->value[0]  = a;
    p->numValues = 1;
    if (hasB) {
        SDL_strlcpy(p->id[1], "b", sizeof(p->id[1]));
        p->value[1]  = b;
        p->numValues = 2;
    }
}

/* ── The blob ─────────────────────────────────────────────────────── */

int run_scenario_page_blob(void) {
    static ScnPage p;
    static ScnPage q;
    static uint8_t blob[SCN_PAGE_BLOB_MAX];
    static uint8_t again[SCN_PAGE_BLOB_MAX];
    size_t         len;
    size_t         i;
    int            row;
    int            check;

    scnPageInit(&p);
    UT_ASSERT(scnPageBlobWrite(&p, blob, sizeof(blob)) == 0);
    UT_ASSERT(scnPageBlobRead(blob, 0, &q) && q.first == -1);

    UT_ASSERT(scnPageAdd(&p, -1, SCN_PAGE_PRESETS) == 0);
    row = scnPageAdd(&p, -1, SCN_PAGE_ROW);
    check = scnPageAdd(&p, row, SCN_PAGE_CHECK);
    UT_ASSERT(scnPageSet(&p, check, SCN_PAGE_A_ON, "save.won", 8));
    UT_ASSERT(scnPageAdd(&p, row, SCN_PAGE_TEXT) == 3);
    UT_ASSERT(scnPageSet(&p, 3, SCN_PAGE_A_TEXT, "Joshua", 6));
    pgPreset(&p.presets[0], "Easy", 1, true, -7);
    p.numPresets = 1;

    len = scnPageBlobWrite(&p, blob, sizeof(blob));
    UT_ASSERT(len > 0);
    UT_ASSERT(scnPageBlobRead(blob, len, &q));
    UT_ASSERT(q.numNodes == 4 && q.numPresets == 1);
    UT_ASSERT(q.presets[0].value[1] == -7);
    UT_ASSERT(q.nodes[q.nodes[0].next].type == SCN_PAGE_ROW);
    UT_ASSERT(strcmp(scnPageAttr(&q, 2, SCN_PAGE_A_ON), "save.won") == 0);
    UT_ASSERT(strcmp(scnPageAttr(&q, 3, SCN_PAGE_A_TEXT), "Joshua") == 0);
    UT_ASSERT(scnPageBlobWrite(&q, again, sizeof(again)) == len &&
              memcmp(blob, again, len) == 0);

    for (i = 1; i < len; i++) {
        UT_ASSERT_MSG(!scnPageBlobRead(blob, i, &q),
                      "%u of %u bytes read as a page", (unsigned)i,
                      (unsigned)len);
    }

    /* The row made a type of a later build: its children are still there. */
    p.nodes[row].type = 200;
    len = scnPageBlobWrite(&p, blob, sizeof(blob));
    UT_ASSERT(scnPageBlobRead(blob, len, &q));
    UT_ASSERT(q.nodes[row].type == SCN_PAGE_UNKNOWN &&
              q.nodes[row].child == check);
    return 0;
}

/* ── Conditions and braces ────────────────────────────────────────── */

static bool pgLookup(void *ud, const char *name, char *out, size_t outLen) {
    static const char *const vals[][2] = {
        { "save.won", "true" },     { "save.lost", "false" },
        { "save.best", "245" },     { "setting.rounds", "5" },
        { "setting.boss", "Joshua" }
    };
    size_t i;

    (void)ud;
    for (i = 0; i < sizeof(vals) / sizeof(vals[0]); i++) {
        if (strcmp(vals[i][0], name) != 0) continue;
        SDL_strlcpy(out, vals[i][1], outLen);
        return true;
    }
    return false;
}

int run_scenario_page_eval(void) {
    static const struct {
        const char *cond;
        bool        holds;
    } conds[] = {
        { "save.won", true },
        { "save.lost", false },
        { "save.never", false },
        { "not save.never", true },
        { "setting.rounds > 3 and setting.boss == \"Joshua\"", true },
        { "setting.rounds >= 6 or save.won", true },
        { "save.never or save.won and save.lost", false },
        { "setting.rounds ~= 5", false },
        { "setting.rounds < 10", true },
    };
    static const struct {
        const char *text;
        const char *want;
    } texts[] = {
        { "Best {save.best:time}", "Best 4:05" },
        { "{save.never:time|none yet}", "none yet" },
        { "{save.never}", "-" },
        { "{{{setting.rounds} waves", "{5 waves" },
        { "plain", "plain" },
    };
    char   out[128];
    size_t i;

    for (i = 0; i < sizeof(conds) / sizeof(conds[0]); i++) {
        UT_ASSERT_MSG(scnPageCondProblem(conds[i].cond) == NULL,
                      "%s: %s", conds[i].cond,
                      scnPageCondProblem(conds[i].cond));
        UT_ASSERT_MSG(scnPageCondHolds(conds[i].cond, pgLookup, NULL) ==
                          conds[i].holds,
                      "%s is not %d", conds[i].cond, (int)conds[i].holds);
    }
    UT_ASSERT(scnPageCondProblem("save.won and") != NULL);
    UT_ASSERT(scnPageCondProblem("won") != NULL);
    UT_ASSERT(scnPageCondProblem("save.won save.lost") != NULL);

    for (i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        scnPageFormat(texts[i].text, pgLookup, NULL, out, sizeof(out));
        UT_ASSERT_MSG(strcmp(out, texts[i].want) == 0,
                      "'%s' reads '%s', wanted '%s'", texts[i].text, out,
                      texts[i].want);
    }
    return 0;
}

/* ── Presets ──────────────────────────────────────────────────────── */

int run_scenario_page_presets(void) {
    static ScnPage p;
    ScnSetting     rows[3];
    int32_t        v[3] = { 3, 4, 9 };

    rows[0] = pgInt("a", 0, 10, 3);
    rows[1] = pgInt("b", 0, 10, 4);
    rows[2] = pgInt("other", 0, 10, 5);
    scnPageInit(&p);
    pgPreset(&p.presets[0], "Easy", 1, true, 2);
    pgPreset(&p.presets[1], "Hard", 8, false, 0);
    p.numPresets = 2;

    UT_ASSERT(scnPresetsCover(&p, "b") && !scnPresetsCover(&p, "other"));
    UT_ASSERT(scnPresetMatch(&p, rows, v, 3) == -1);
    v[0] = 1;
    v[1] = 2;
    UT_ASSERT(scnPresetMatch(&p, rows, v, 3) == 0);
    /* Hard says nothing of b, so b is at its default there. */
    v[0] = 8;
    UT_ASSERT(scnPresetMatch(&p, rows, v, 3) == -1);
    v[1] = 4;
    UT_ASSERT(scnPresetMatch(&p, rows, v, 3) == 1);
    return 0;
}

/* ── The shipped scripts ──────────────────────────────────────────── */

static bool pgRead(const char *map, const char *file, const char *dir,
                   char *leaf, ScnSetting *rows, int *n, ScnPage *p) {
    static uint8_t blob[SCN_PAGE_BLOB_MAX];
    size_t         len = 0;

    return scenarioHostReadPage(map, file, dir, NULL, leaf, 128, rows, n, blob,
                                &len) &&
           len > 0 && scnPageBlobRead(blob, len, p);
}

int run_scenario_page_shipped(void) {
    static const char *const bosses[] = { "Wally",  "Lance",  "Basil",
                                          "Carrie", "Shelly", "Max" };
    static ScnPage p;
    ScnSetting     rows[SCN_SETTINGS_MAX];
    int32_t        v[SCN_SETTINGS_MAX];
    char           leaf[128];
    int            n = 0;
    int            i;
    int            found = 0;

    UT_ASSERT(pgRead(WB_DATA_MAPS_DIR "/Survival.map", NULL, NULL, leaf, rows,
                     &n, &p));
    UT_ASSERT_MSG(strcmp(leaf, "Survival.scenario.lua") == 0, "leaf is %s",
                  leaf);
    UT_ASSERT(p.numPresets == 3 && n == 5);
    for (i = 0; i < n; i++) {
        UT_ASSERT_MSG(scnPresetsCover(&p, rows[i].id),
                      "no preset sets %s", rows[i].id);
        v[i] = rows[i].def;
    }
    UT_ASSERT(strcmp(p.presets[1].name, "Medium") == 0);
    UT_ASSERT_MSG(scnPresetMatch(&p, rows, v, n) == 1,
                  "Survival with nothing chosen is preset %d, wanted Medium",
                  scnPresetMatch(&p, rows, v, n));

    UT_ASSERT(pgRead(WB_DATA_MAPS_DIR "/Joust.map", NULL, NULL, leaf, rows,
                     &n, &p));
    UT_ASSERT(p.numNodes > 0);
    UT_ASSERT(pgRead(WB_DATA_MAPS_DIR "/OpenSeason.map", NULL, NULL, leaf,
                     rows, &n, &p));
    UT_ASSERT(p.numNodes > 0 && p.numPresets == 3);
    UT_ASSERT(pgRead(WB_DATA_MAPS_DIR "/BuildAndDefend.map", NULL, NULL, leaf,
                     rows, &n, &p));
    UT_ASSERT(p.numNodes > 0 && p.numPresets == 3);
    UT_ASSERT(pgRead(WB_DATA_MAPS_DIR "/BuildAndDefendEast.map", NULL, NULL,
                     leaf, rows, &n, &p));
    UT_ASSERT(p.numNodes > 0 && p.numPresets == 3);
    UT_ASSERT(pgRead(WB_DATA_MAPS_DIR "/Challenges.map", NULL, NULL, leaf,
                     rows, &n, &p));
    for (i = 0; i < p.numNodes; i++) {
        const ScnPageNode *e = &p.nodes[i];

        if (e->type != SCN_PAGE_OPTION) continue;
        UT_ASSERT(found < 6);
        UT_ASSERT(strcmp(p.text + e->attr[SCN_PAGE_A_SETTING], "boss") == 0);
        UT_ASSERT_MSG(strcmp(p.text + e->attr[SCN_PAGE_A_VALUE],
                             bosses[found]) == 0,
                      "boss %d is %s, wanted %s", found + 1,
                      p.text + e->attr[SCN_PAGE_A_VALUE], bosses[found]);
        found++;
    }
    UT_ASSERT_MSG(found == 6, "%d bosses on the page, wanted 6", found);
    UT_ASSERT(pgRead(NULL, "Virus.scenario.lua", WB_DATA_MAPS_DIR "/../mods",
                     leaf, rows, &n, &p));
    UT_ASSERT(p.numNodes > 0);
    UT_ASSERT(pgRead(NULL, "PillboxTag.scenario.lua",
                     WB_DATA_MAPS_DIR "/../mods", leaf, rows, &n, &p));
    UT_ASSERT(p.numNodes > 0);

    UT_ASSERT(!pgRead(NULL, "../mods/Virus.scenario.lua", WB_DATA_MAPS_DIR,
                      leaf, rows, &n, &p));
    UT_ASSERT(!pgRead(WB_DATA_MAPS_DIR "/NoSuchMap.map", NULL, NULL, leaf,
                      rows, &n, &p));
    return 0;
}

int run_scenario_page_dropped(void) {
    static ScnPage p;
    ScnSetting     rows[SCN_SETTINGS_MAX];
    char           leaf[128];
    int            n = 0;

    UT_ASSERT(pgMakeDir("dropped"));
    UT_ASSERT(pgWrite("bad.lua",
        "scenario = { name = \"Bad\", api = 1, bound = false,\n"
        "  settings = { { id = \"a\", label = \"A\", min = 1, max = 5,\n"
        "                 default = 2 } },\n"
        "  page = {\n"
        "    { type = \"heading\", text = \"Kept\" },\n"
        "    { type = \"setting\", setting = \"nosuch\" },\n"
        "    { type = \"text\", text = \"Kept too\", when = \"setting.a > 1\" },\n"
        "  },\n"
        "}\n"));
    UT_ASSERT(pgRead(NULL, "bad.lua", pgDir, leaf, rows, &n, &p));
    UT_ASSERT_MSG(p.numNodes == 2, "%d elements kept, wanted 2", p.numNodes);
    UT_ASSERT(p.nodes[1].type == SCN_PAGE_TEXT);
    pgRemoveDir();
    return 0;
}

/* The page dir/file makes with level at the value given. */
static bool pgAsk(const char *file, int32_t level, ScnPage *p) {
    static uint8_t blob[SCN_PAGE_BLOB_MAX];
    ScnSetting     rows[SCN_SETTINGS_MAX];
    ScnSetting     chosen = pgInt("level", 1, 5, 2);
    ScnPageAsk     ask    = { &chosen, &level, 1, NULL };
    char           leaf[128];
    size_t         len = 0;
    int            n   = 0;

    return scenarioHostReadPage(NULL, file, pgDir, &ask, leaf, sizeof(leaf),
                                rows, &n, blob, &len) &&
           scnPageBlobRead(blob, len, p);
}

/* A button that adds bots: the three attributes as written, and no refusal
 * for having neither set nor click. */
int run_scenario_page_add_bot(void) {
    static ScnPage p;

    UT_ASSERT(pgMakeDir("add_bot"));
    scenarioStoreSetBackend(NULL);
    UT_ASSERT(pgWrite("add.lua",
        "scenario = { name = \"Add\", api = 1, bound = false,\n"
        "  settings = { { id = \"level\", label = \"Level\", min = 1,\n"
        "                 max = 5, default = 2 } },\n"
        "  page = { { type = \"button\", text = \"Add\", add_bot = \"wally\",\n"
        "             count = \"{setting.level}\", team = 2 } },\n"
        "}\n"));
    UT_ASSERT(pgAsk("add.lua", 2, &p));
    UT_ASSERT_MSG(p.numNodes == 1, "%d elements, wanted 1", p.numNodes);
    UT_ASSERT(strcmp(scnPageAttr(&p, 0, SCN_PAGE_A_ADD_BOT), "wally") == 0);
    UT_ASSERT(strcmp(scnPageAttr(&p, 0, SCN_PAGE_A_BOTS),
                     "{setting.level}") == 0);
    UT_ASSERT(strcmp(scnPageAttr(&p, 0, SCN_PAGE_A_TEAM), "2") == 0);
    UT_ASSERT(!scnPageHas(&p, 0, SCN_PAGE_A_SET));
    return 0;
}

int run_scenario_page_function(void) {
    static ScnPage p;
    ScnSaveValue   v;
    const char    *set;

    UT_ASSERT(pgMakeDir("function"));
    scenarioStoreSetBackend(NULL);
    UT_ASSERT(pgWrite("live.lua",
        "scenario = { name = \"Live\", api = 1, bound = false,\n"
        "  settings = { { id = \"level\", label = \"Level\", min = 1,\n"
        "                 max = 5, default = 2 } },\n"
        "  page = function(ui)\n"
        "    local level = ui.setting(\"level\")\n"
        "    local list = {\n"
        "      { type = \"heading\", text = \"Level \" .. level },\n"
        "      { type = \"button\", text = \"Up\", click = function()\n"
        "          ui.set(\"level\", math.min(level + 1, 5))\n"
        "        end },\n"
        "      { type = \"text\", text = \"Won \" .. ui.save(\"won\", 0) },\n"
        "    }\n"
        "    if level == 5 then\n"
        "      list[#list + 1] = { type = \"text\", text = \"Top\" }\n"
        "    end\n"
        "    return list\n"
        "  end,\n"
        "}\n"));
    UT_ASSERT(pgAsk("live.lua", 2, &p));
    UT_ASSERT(p.live);
    UT_ASSERT_MSG(p.numNodes == 3, "%d elements, wanted 3", p.numNodes);
    UT_ASSERT(strcmp(scnPageAttr(&p, 0, SCN_PAGE_A_TEXT), "Level 2") == 0);
    UT_ASSERT(p.nodes[1].type == SCN_PAGE_BUTTON);
    set = scnPageAttr(&p, 1, SCN_PAGE_A_SET);
    UT_ASSERT_MSG(strcmp(set, "level=3") == 0, "the button sets '%s'", set);
    UT_ASSERT(strcmp(scnPageAttr(&p, 2, SCN_PAGE_A_TEXT), "Won 0") == 0);

    UT_ASSERT(pgAsk("live.lua", 5, &p));
    UT_ASSERT_MSG(p.numNodes == 4, "%d elements at level 5", p.numNodes);
    UT_ASSERT(strcmp(scnPageAttr(&p, 1, SCN_PAGE_A_SET), "level=5") == 0);

    /* The same values once something is saved: not the page kept before. */
    memset(&v, 0, sizeof(v));
    v.kind   = SCN_SAVE_NUMBER;
    v.number = 7;
    UT_ASSERT(scenarioStoreSet("live.lua", "won", &v) == NULL);
    UT_ASSERT(pgAsk("live.lua", 5, &p));
    UT_ASSERT_MSG(strcmp(scnPageAttr(&p, 2, SCN_PAGE_A_TEXT), "Won 7") == 0,
                  "the save reads '%s'", scnPageAttr(&p, 2, SCN_PAGE_A_TEXT));

    /* A function that fails leaves a page with nothing on it. ui.set outside
       a click is one way to. */
    UT_ASSERT(pgWrite("fails.lua",
        "scenario = { name = \"Fails\", api = 1, bound = false,\n"
        "  settings = { { id = \"level\", label = \"Level\", min = 1,\n"
        "                 max = 5, default = 2 } },\n"
        "  page = function(ui)\n"
        "    ui.set(\"level\", 3)\n"
        "    return { { type = \"text\", text = \"Never\" } }\n"
        "  end,\n"
        "}\n"));
    UT_ASSERT(pgAsk("fails.lua", 2, &p));
    UT_ASSERT(p.live && p.numNodes == 0);

    /* One that never ends is stopped. */
    UT_ASSERT(pgWrite("spins.lua",
        "scenario = { name = \"Spins\", api = 1, bound = false,\n"
        "  page = function(ui) while true do end end }\n"));
    UT_ASSERT(pgAsk("spins.lua", 2, &p));
    UT_ASSERT(p.live && p.numNodes == 0);
    pgRemoveDir();
    return 0;
}

/* ── Saves ────────────────────────────────────────────────────────── */

int run_scenario_store_files(void) {
    static const char  tail[] = "a \"quoted\"\nline\\";
    char               path[512];
    ScnSaveValue       v;
    char               text[SCN_SAVE_VALUE_LEN];
    void              *raw;
    size_t             len = 0;

    UT_ASSERT(pgMakeDir("store"));
    scenarioStoreUseFiles(pgDir);
    UT_ASSERT(!scenarioStoreGet("Boss Fight.lua", "won", &v));
    memset(&v, 0, sizeof(v));
    v.kind   = SCN_SAVE_NUMBER;
    v.number = 245.5;
    UT_ASSERT(scenarioStoreSet("Boss Fight.lua", "best", &v) == NULL);
    v.kind = SCN_SAVE_TEXT;
    SDL_strlcpy(v.text, tail, sizeof(v.text));
    UT_ASSERT(scenarioStoreSet("Boss Fight.lua", "note", &v) == NULL);
    UT_ASSERT(scenarioStoreSet("Boss Fight.lua", "bad key", &v) != NULL);

    /* Setting the backend again writes what waits and forgets it all. */
    scenarioStoreUseFiles(pgDir);
    UT_ASSERT(scenarioStoreText("Boss Fight.scenario.lua", "best", text,
                                sizeof(text)));
    UT_ASSERT_MSG(strcmp(text, "245.5") == 0, "best reads %s", text);
    UT_ASSERT(scenarioStoreGet("Boss Fight.map", "note", &v));
    UT_ASSERT_MSG(strcmp(v.text, tail) == 0, "note reads %s", v.text);
    UT_ASSERT(!scenarioStoreGet("Other.lua", "best", &v));

    v.kind = SCN_SAVE_NONE;
    UT_ASSERT(scenarioStoreSet("Boss Fight.lua", "note", &v) == NULL);
    scenarioStoreUseFiles(pgDir);
    UT_ASSERT(!scenarioStoreGet("Boss Fight.lua", "note", &v));
    UT_ASSERT(scenarioStoreGet("Boss Fight.lua", "best", &v));

    /* A file that is not a save is left as it is. */
    scenarioStoreUseFiles(NULL);
    UT_ASSERT(pgWrite("other.save", "not a save\n"));
    scenarioStoreUseFiles(pgDir);
    v.kind   = SCN_SAVE_BOOL;
    v.number = 1;
    (void)scenarioStoreSet("Other.lua", "won", &v);
    scenarioStoreFlush(true);
    snprintf(path, sizeof(path), "%s/other.save", pgDir);
    raw = SDL_LoadFile(path, &len);
    UT_ASSERT(raw != NULL && strcmp((char *)raw, "not a save\n") == 0);
    SDL_free(raw);

    scenarioStoreSetBackend(NULL);
    pgRemoveDir();
    return 0;
}

static int pgShellsAfterRound(int32_t *shells) {
    BYTE          emap[6000] = E_MAP;
    char          err[512]   = "";
    ScenarioHost *h;
    ServerSim    *sim = serverSimCreateCompressed(
        emap, E_MAP_LEN, "Everard Island", gameOpen, false, 0, -1);

    UT_ASSERT(sim != NULL);
    serverSimSetLobbyEnabled(sim, false);
    serverSimSetActive(sim);
    h = scenarioHostAttachMod(sim, pgDir, "wins.lua", err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the mod was refused: %s", err);
    serverSimStartGame(sim);
    UT_ASSERT_MSG(scenarioHostLastError(h)[0] == '\0',
                  "the round complained: %s", scenarioHostLastError(h));
    *shells = serverSimGetGameSim(sim)->rules.tank_full_shells;
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    return 0;
}

int run_scenario_store_lua(void) {
    int32_t shells = 0;

    UT_ASSERT(pgMakeDir("lua"));
    scenarioStoreSetBackend(NULL);
    UT_ASSERT(pgWrite("wins.lua",
        "scenario = { name = \"Wins\", api = 1, bound = false }\n"
        "function on_setup()\n"
        "  local n = game.save_get(\"wins\", 10) + 1\n"
        "  game.save_set(\"wins\", n)\n"
        "  game.set_rule(\"tank_full_shells\", n)\n"
        "end\n"));
    UT_ASSERT(pgShellsAfterRound(&shells) == 0);
    UT_ASSERT_MSG(shells == 11, "first round: %d, wanted 11", (int)shells);
    UT_ASSERT(pgShellsAfterRound(&shells) == 0);
    UT_ASSERT_MSG(shells == 12, "second round: %d, wanted 12", (int)shells);
    pgRemoveDir();
    return 0;
}
