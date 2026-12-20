/*
 * The scenario host: a Lua script beside a map, read into the manifest and
 * applied to a round.
 *
 * Each case writes its own fixture script and removes it afterwards. The
 * names are per-case on purpose: CTest runs cases as separate processes in
 * one directory, so a shared fixture name is a race rather than a fixture.
 *
 * The map file itself is never written. The host reads the script beside a
 * map path and nothing else, so a path that names no real map is enough to
 * drive it, and the sims here are built from the built-in map.
 *
 * run_scenario_host_metadata          — name, description, api, game and the
 *                                       lobby block arrive as written
 * run_scenario_host_rules_change_round— a script's rules change how a round
 *                                       plays, observed on a tank
 * run_scenario_host_syntax_error_line — a broken script is refused, naming
 *                                       the file and the line
 * run_scenario_host_unknown_rule_key  — a key that names no rule is refused
 *                                       by name and the rest still applies
 * run_scenario_host_api_too_new       — an api above this server's is
 *                                       refused; equal and below are not
 * run_scenario_host_no_script        — no script is not an error
 * run_scenario_host_trigger_manifest — the triggers a script's table states,
 *                                      filling the struct with what the same
 *                                      two fill from manifest.json
 * run_scenario_host_manifest_roundtrip— tags, regions and several teams
 * run_scenario_host_team_init_read    — a team's init table reaches the
 *                                       manifest and the sim's template, and
 *                                       a pair that will not fit costs that
 *                                       pair and is named on the team
 * run_scenario_host_seed_reproducible — math.random is seeded from the
 *                                       process PRNG state, reproducibly
 * run_scenario_host_edit_after_attach — the script is read once, so an
 *                                       edit does not reach the next round
 * run_scenario_host_reload_picks_up_edit
 *                                     — and reload is what reads it again
 * run_scenario_host_reload_bad_syntax — a reload that does not parse is
 *                                       refused and changes nothing
 * run_scenario_host_reload_bad_api    — a reload written for a newer server
 *                                       is refused and changes nothing
 * run_scenario_host_reload_applies_nothing
 *                                     — the write rows refuse while the
 *                                       edited file is checked, so its top
 *                                       level cannot reach the round
 *
 * and the round's lifecycle:
 *
 * run_scenario_host_fresh_globals_per_round
 *                                     — a global set in on_setup is there
 *                                       for on_start and gone by the next
 *                                       round
 * run_scenario_host_setup_in_window   — on_setup runs, and the rules the
 *                                       script set are in the round's
 *                                       table by the time it does
 * run_scenario_host_start_on_first_running_tick
 *                                     — on_start on the first running tick,
 *                                       once, and not on a lobby tick
 * run_scenario_host_error_limit_boundary
 *                                     — the twentieth error in a row
 *                                       switches the scenario off and says
 *                                       so; the nineteenth and a success
 *                                       does not
 * run_scenario_host_disabled_stops_hooks
 *                                     — a switched-off round runs no hooks
 *                                       and answers classic; the next round
 *                                       runs them again
 * run_scenario_host_vm_lock_same_thread
 *                                     — a policy asked from inside a VM
 *                                       entry on the same thread answers
 *                                       rather than stopping dead
 * run_scenario_host_vm_lock_second_thread
 *                                     — a policy asked from another thread
 *                                       while the first is inside the VM
 *                                       gets through once it leaves
 * run_scenario_host_audit_human_lost  — a round start that loses a human
 *                                       switches the scenario off and tells
 *                                       the players
 * run_scenario_host_failed_start_drops_manifest
 *                                     — a start whose chunk raises leaves the
 *                                       host answering for no scenario at
 *                                       all, not for the round before it
 * run_scenario_host_round_answers_its_own_start
 *                                     — on_choose_start for a seat already in
 *                                       the round is answered by the round's
 *                                       own state, not the one before it
 * run_scenario_host_opening_tank_under_rules
 *                                     — the tanks the start builds are built
 *                                       under the script's own table
 * run_scenario_host_boot_failure_still_starts
 *                                     — a round whose chunk raises still
 *                                       starts, with its tanks and no setup,
 *                                       and on the classic table
 * run_scenario_host_round_after_scenario_is_classic
 *                                     — and so does the round started after
 *                                       the scenario is detached
 * run_scenario_host_rules_table_whole — a rules table whose pair holds only
 *                                       with both values in is applied; one
 *                                       that breaks a pair applies none of
 *                                       itself and says why
 * run_scenario_host_chunk_events_reach_hooks
 *                                     — an event raised by an op the chunk's
 *                                       own top level issued reaches the
 *                                       round's hook at the first drain
 *
 * and what a file that declared itself a mod may not do:
 *
 * run_scenario_host_mod_round_op_raises
 *                                     — a mod calling one of the ops that
 *                                       decide the round raises, naming the
 *                                       op; a scenario calling the same ones
 *                                       does not
 * run_scenario_host_mod_load_refusals — a mod whose trigger action names one
 *                                       of them, and a mod naming a game
 *                                       type, are refused as the file loads
 * run_scenario_host_kind_word         — the four things kind can say: the
 *                                       two words, nothing at all, and a
 *                                       word that is neither
 *
 * and the switch that decides whether a script is loaded at all:
 *
 * run_scenario_host_disabled_refuses_script
 *                                     — scripts off, and a map that has one
 *                                       attaches nothing and says which file
 * run_scenario_host_disabled_plain_map— scripts off, and a map with none
 *                                       says nothing
 * run_scenario_host_enabled_again     — the switch back on, and the attach
 *                                       is as it was
 * run_scenario_host_tag_follows_switch— and the tag a chooser reads follows
 *                                       the switch as well
 *
 * and what a metatable on the script's own tables reaches and does not:
 *
 * run_scenario_host_metatable_raises  — an __index that raises, on _G and on
 *                                       the scenario table: the host says
 *                                       what it found and the process lives
 * run_scenario_host_metatable_not_read— an __index that answers: the parse
 *                                       takes nothing from it
 * run_scenario_host_hook_via_global_metatable
 *                                     — a hook name only a _G metatable
 *                                       answers is not resolved
 *
 * A script has no way to reach the engine yet, so the lifecycle cases read
 * what ran two ways: a hook prints a marked line, caught off the server
 * console the scenario sandbox routes print to, and allow_extra_teams — the
 * one policy the host registers — answers from the globals the hooks left
 * behind.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

/* The three cases at the bottom drive the load primitives straight, with two
 * scripts in one state, because a host loads one script until the list can be
 * selected. */
#include <lua.h>
#include <lauxlib.h>

#include "global.h"
#include "bolo_rand.h"             /* bolo_srand — the seeding case */
#include "server_sim.h"
#include "server_sim_internal.h"   /* sim->sim.rules, tanks[], the policy
                                    * pointer and its depth bracket */
#include "server_sim_lifecycle.h"  /* serverSimSetLobbyEnabled, StartGame */
#include "server_sim_scenario.h"   /* the kill op the rules case uses */
#include "control_event.h"         /* CTRL_SERVER_TEXT — where a client reads
                                    * the line a switched-off round sends */
#include "game_sim.h"
#include "gametype.h"              /* TANK_FULL_SHELLS — the classic load */
#include "starts.h"                /* startsGetNumStarts — where a tank landed */
#include "tank.h"                  /* tankIsDestroyed, TANK_DEATH_WAIT */
#include "everard_map.h"
#include "server/sim/server_sim_shared.h" /* serverSimSetActive, which is
                                           * what the console routes
                                           * through */
#include "scenario_host.h"
#include "scenario_manifest.h"
#include "scenario_manifest_json.h" /* scnManifestParse — the other form of
                                     * the table the trigger case reads */
#include "scenario_validate.h"    /* scenarioHostManifest */
#include "tutorial_scripts.h"     /* TUTORIAL_MAPS_SCRIPT_POPUPS */
#include "test_harness.h"

/* ── Fixtures ─────────────────────────────────────────────────────── */

/* A script sits beside the map: X.map is accompanied by X.scenario.lua. */
static void shScriptFor(const char *mapPath, char *out, size_t outLen) {
    size_t n = strlen(mapPath);
    if (n > 4) {
        n -= 4;                     /* drop ".map" */
    }
    snprintf(out, outLen, "%.*s%s", (int)n, mapPath, SCN_SCRIPT_SUFFIX);
}

static bool shPut(const char *mapPath, const char *lua) {
    char  path[512];
    FILE *f;
    shScriptFor(mapPath, path, sizeof(path));
    f = fopen(path, "wb");
    if (f == NULL) {
        return false;
    }
    fputs(lua, f);
    fclose(f);
    return true;
}

static void shDrop(const char *mapPath) {
    char path[512];
    shScriptFor(mapPath, path, sizeof(path));
    remove(path);
}

/* A sim that has not started, ready to be attached to and then started. */
static ServerSim *shSim(void) {
    BYTE       emap[6000] = E_MAP;
    ServerSim *sim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island",
                                               gameOpen, false, 0, -1);
    if (sim == NULL) {
        return NULL;
    }
    serverSimSetLobbyEnabled(sim, false);
    /* serverSimConsoleMessage writes through the active sim's callback and
       falls back to stdout when there is none, and creating a sim does not
       make it the active one — the round start and the tick do. The cases
       here that watch the console for a line a hook printed need it said
       before the attach, or the line goes to stdout and the watcher sees
       nothing. Without this the file passes only when an earlier case in the
       same run happens to have left a sim active, which is why
       scenario_host_round_answers_its_own_start failed on its own and not in
       a whole-suite run. sbSim in the sandbox cases says the same thing for
       the same reason. */
    serverSimSetActive(sim);
    return sim;
}

static tank *shTank(ServerSim *sim, BYTE slot) {
    return &sim->sim.tanks[slot];
}

/* Kill slot 0 the way a scenario would, so the wait the rules set is the
   wait the tank starts. */
static ScnOpResult shKill(ServerSim *sim, BYTE slot) {
    ScenarioOp op;
    memset(&op, 0, sizeof(op));
    op.type              = SCN_OP_TANK_KILL;
    op.u.tankKill.slot   = slot;
    op.u.tankKill.killer = SCN_NONE;
    op.u.tankKill.cause  = LAST_DEATH_BY_SCRIPT;
    return serverSimApplyScenarioOp(sim, &op, NULL);
}

/* ── What the whole game was told ─────────────────────────────────── */

/* A line a scenario sends the players is a CTRL_SERVER_TEXT on the control
 * bus, and every client's delivery reads it from there: the wire path
 * encodes it onto the reliable control channel and the in-process path
 * applies it to a ClientSim. Catching it at the bus is catching it where a
 * client would. */
typedef struct {
    int  count;
    char last[SCN_TEXT_MAX];
} ShText;

static void shTextCb(void *ctx, const ControlEvent *evt) {
    ShText *c = (ShText *)ctx;
    if (evt->type != CTRL_SERVER_TEXT) {
        return;
    }
    c->count++;
    snprintf(c->last, sizeof(c->last), "%s", evt->u.serverText.text);
}

/* Registration replays the server's current state to the new subscriber, so
   the record is cleared afterwards and counts only what happens next. */
static void shWatchText(ServerSim *sim, ShText *c) {
    memset(c, 0, sizeof(*c));
    (void)serverSimRegisterSubscriber(sim, shTextCb, c);
    memset(c, 0, sizeof(*c));
}

/* ── The one question the sim asks ────────────────────────────────── */

/* allow_extra_teams, asked the way the lobby asks it: through the
   registered vtable with the sim's policy depth held across the call. */
static bool shAskExtraTeams(ServerSim *sim) {
    bool allow;

    if (sim->scenarioPolicy == NULL ||
        sim->scenarioPolicy->allowExtraTeams == NULL) {
        return true;
    }
    serverSimScenarioPolicyEnter(sim);
    allow = sim->scenarioPolicy->allowExtraTeams(sim->scenarioPolicy->ctx);
    serverSimScenarioPolicyLeave(sim);
    return allow;
}

/* ── What a hook left behind ──────────────────────────────────────── */

/* No Lua function reaches the engine yet, so a hook says it ran by printing
 * a marked line. A scenario state has no io, and its print goes to the
 * server console, which the watcher below catches. The mark is what tells a
 * hook's line from the host's own: both arrive on the same console. */
#define SH_NOTE_MARK "note:"

static char   shNote[8192];
static size_t shNoteLen;

static void shNoteReset(void) {
    shNote[0] = '\0';
    shNoteLen = 0;
}

/* One console line, kept if a hook wrote it. A record past the buffer is
   truncated rather than overrunning it. */
static void shNoteLine(const char *msg) {
    size_t mark = strlen(SH_NOTE_MARK);
    size_t room;
    size_t n;

    if (msg == NULL || strncmp(msg, SH_NOTE_MARK, mark) != 0) {
        return;
    }
    n    = strlen(msg + mark);
    room = sizeof(shNote) - 1 - shNoteLen;
    if (n > room) {
        n = room;
    }
    memcpy(shNote + shNoteLen, msg + mark, n);
    shNoteLen += n;
    shNote[shNoteLen] = '\0';
}

static void shScript(char *out, size_t outLen, const char *body) {
    snprintf(out, outLen,
             "local function note(s)\n"
             "  print(\"" SH_NOTE_MARK "\" .. tostring(s))\n"
             "end\n"
             "%s", body);
}

/* The record so far, or "" when no hook has written one. */
static void shRead(char *out, size_t outLen) {
    snprintf(out, outLen, "%s", shNote);
}

/* ── A moment inside the round start ──────────────────────────────── */

/* The host holds its VM lock across the whole round start, so a case that
 * wants to reach the lock from inside one needs a moment of its own while
 * the start is running. A console line the host writes during the start is
 * that moment: it runs on the start's own thread, with the lock held and
 * the round's VM already in place.
 *
 * Two lines are used. "scenario: rule" is written when the round's rules
 * table is refused, which is after the round's VM is installed and before
 * on_setup.
 * "scenario: on_setup raised" is written when on_setup raises, which is
 * after the roster snapshot the audit holds the roster against and before
 * the audit itself.
 *
 * Only consoleMessage is replaced, never the ctx beside it, which the sim's
 * other callbacks read. */
static void (*shConsolePrev)(void *ctx, char *msg) = NULL;
static void (*shConsoleThen)(const char *msg)       = NULL;

static void shConsoleCb(void *ctx, char *msg) {
    if (shConsolePrev != NULL) {
        shConsolePrev(ctx, msg);
    }
    if (shConsoleThen != NULL && msg != NULL) {
        shConsoleThen(msg);
    }
}

static void shWatchConsole(ServerSim *sim, void (*then)(const char *msg)) {
    shConsolePrev = sim->sim.callbacks.consoleMessage;
    shConsoleThen = then;
    sim->sim.callbacks.consoleMessage = shConsoleCb;
}

static void shUnwatchConsole(ServerSim *sim) {
    sim->sim.callbacks.consoleMessage = shConsolePrev;
    shConsolePrev = NULL;
    shConsoleThen = NULL;
}

/* ── 1. Metadata ──────────────────────────────────────────────────── */

int run_scenario_host_metadata(void) {
    static const char *const kMap = "scnhost_meta.map";
    static const char *const kLua =
        "scenario = {\n"
        "  name = \"Survival\",\n"
        "  description = \"Hold the keep\",\n"
        "  api = 1,\n"
        "  game = \"tournament\",\n"
        "  bound = true,\n"
        "  lobby = {\n"
        "    max_players = 6,\n"
        "    extra_teams = false,\n"
        "    teams = { { id = 2, bots = 10, max_bots = 12, fielded = false,\n"
        "                brain = \"package:raider\" } },\n"
        "  },\n"
        "}\n";
    ServerSim              *sim;
    ScenarioHost           *h;
    const ScenarioManifest *m;
    char                    err[512];

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);
    UT_ASSERT_MSG(scenarioHostIsActive(h), "the host reports no scenario");
    UT_ASSERT_MSG(strcmp(scenarioHostName(h), "Survival") == 0,
                  "name read as '%s'", scenarioHostName(h));
    UT_ASSERT_MSG(strcmp(scenarioHostDescription(h), "Hold the keep") == 0,
                  "description read as '%s'", scenarioHostDescription(h));

    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(m->api == 1, "api read as %d", m->api);
    UT_ASSERT_MSG(strcmp(m->game, "tournament") == 0, "game read as '%s'",
                  m->game);
    UT_ASSERT_MSG(m->bound, "bound read as false");
    UT_ASSERT_MSG(m->lobby.maxPlayers == 6, "max_players read as %u",
                  (unsigned)m->lobby.maxPlayers);
    UT_ASSERT_MSG(!m->lobby.extraTeams, "extra_teams read as true");
    UT_ASSERT_MSG(m->lobby.numTeams == 1, "%u teams, expected 1",
                  (unsigned)m->lobby.numTeams);
    UT_ASSERT_MSG(m->lobby.teams[0].id == 2, "team id read as %u",
                  (unsigned)m->lobby.teams[0].id);
    UT_ASSERT_MSG(m->lobby.teams[0].bots == 10, "bots read as %u",
                  (unsigned)m->lobby.teams[0].bots);
    UT_ASSERT_MSG(m->lobby.teams[0].maxBots == 12, "max_bots read as %u",
                  (unsigned)m->lobby.teams[0].maxBots);
    UT_ASSERT_MSG(!m->lobby.teams[0].fielded, "fielded read as true");
    UT_ASSERT_MSG(strcmp(m->lobby.teams[0].brain, "package:raider") == 0,
                  "brain read as '%s'", m->lobby.teams[0].brain);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 2. A script's rules change a round ───────────────────────────── */

/* Well above the classic wait, and inside tank_death_ticks' 0..65535 row. */
#define SH_DEATH_SET       400
#define SH_PAST_CLASSIC    (TANK_DEATH_WAIT + 20)
#define SH_RESPAWN_GIVE_UP (SH_DEATH_SET * 4)

/* The field the script sets is checked by watching a tank rather than by
   reading the table back: reading it back would say only that a write
   happened, not that the round plays differently for it. */
int run_scenario_host_rules_change_round(void) {
    static const char *const kMap = "scnhost_rules.map";
    static const char *const kLua =
        "scenario = {\n"
        "  name = \"Long Death\",\n"
        "  api = 1,\n"
        "  rules = { tank_death_ticks = 400 },\n"
        "}\n";
    ServerSim    *sim;
    ScenarioHost *h;
    tank         *t;
    char          err[512];
    int           frames;
    int           respawnedAt = 0;

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    /* The round start invokes the host, which applies the table. */
    serverSimStartGame(sim);
    serverSimAddPlayer(sim, 0, "Tester", false);
    t = shTank(sim, 0);
    UT_ASSERT_MSG(*t != NULL, "the player has no tank");

    UT_ASSERT_MSG(shKill(sim, 0) == SCN_OP_OK, "the kill was refused");
    UT_ASSERT_MSG(tankIsDestroyed(t), "the kill left the tank alive");
    UT_ASSERT_MSG(tankGetDeathWait(t) == SH_DEATH_SET,
                  "the tank started a wait of %u, expected the script's %d",
                  (unsigned)tankGetDeathWait(t), SH_DEATH_SET);

    for (frames = 0; frames < SH_PAST_CLASSIC; frames++) {
        serverSimTick(sim);
        if (!tankIsDestroyed(t)) {
            respawnedAt = frames + 1;
            break;
        }
    }
    UT_ASSERT_MSG(respawnedAt == 0,
                  "the tank came back on frame %d — under the script's %d it "
                  "should still be down past the classic wait of %d",
                  respawnedAt, SH_DEATH_SET, TANK_DEATH_WAIT);

    for (; frames < SH_RESPAWN_GIVE_UP; frames++) {
        serverSimTick(sim);
        if (!tankIsDestroyed(t)) {
            respawnedAt = frames + 1;
            break;
        }
    }
    UT_ASSERT_MSG(respawnedAt != 0,
                  "the tank was still down after %d frames with the script's "
                  "tank_death_ticks of %d", SH_RESPAWN_GIVE_UP, SH_DEATH_SET);
    UT_ASSERT_MSG(respawnedAt >= SH_DEATH_SET,
                  "the tank came back on frame %d, short of the %d the "
                  "script asked for", respawnedAt, SH_DEATH_SET);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 3. A syntax error, with its line ─────────────────────────────── */

/* The error is on its own line so the line number is not a judgement about
   where a parser decides a bad expression began: line 5 holds a statement
   that cannot be one, and nothing else is wrong with the file. */
int run_scenario_host_syntax_error_line(void) {
    static const char *const kMap = "scnhost_syntax.map";
    static const char *const kLua =
        "-- 1\n"
        "-- 2\n"
        "-- 3\n"
        "-- 4\n"
        "this is not lua\n";
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    err[0] = '\0';
    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h == NULL, "a script that does not parse was accepted");
    UT_ASSERT_MSG(err[0] != '\0', "a broken script produced no operator line");
    UT_ASSERT_MSG(strstr(err, "scnhost_syntax") != NULL,
                  "the line does not name the file: %s", err);
    UT_ASSERT_MSG(strstr(err, ":5:") != NULL,
                  "the line does not carry the line number: %s", err);

    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 4. A key that names no rule ──────────────────────────────────── */

int run_scenario_host_unknown_rule_key(void) {
    static const char *const kMap = "scnhost_badkey.map";
    static const char *const kLua =
        "scenario = {\n"
        "  name = \"Typo\",\n"
        "  api = 1,\n"
        "  rules = { tank_death_tick = 400, tank_reload_ticks = 7 },\n"
        "}\n";
    ServerSim              *sim;
    ScenarioHost           *h;
    const ScenarioManifest *m;
    char                    err[512];

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL,
                  "one bad key cost the whole script: %s", err);
    UT_ASSERT_MSG(strstr(scenarioHostLastError(h), "tank_death_tick") != NULL,
                  "the refusal does not name the key: '%s'",
                  scenarioHostLastError(h));

    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(m->numRules == 1,
                  "%u rules kept, expected the 1 that names a rule",
                  (unsigned)m->numRules);
    UT_ASSERT_MSG(m->rules[0].rule == (uint16_t)SCN_RULE_tank_reload_ticks,
                  "the rule kept is index %u, expected tank_reload_ticks",
                  (unsigned)m->rules[0].rule);

    /* And the key that does name a rule still reaches the round. */
    serverSimStartGame(sim);
    UT_ASSERT_MSG(sim->sim.rules.tank_reload_ticks == 7,
                  "tank_reload_ticks is %ld after the start, expected the 7 "
                  "the script set beside the bad key",
                  (long)sim->sim.rules.tank_reload_ticks);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 5. An api this server does not implement ─────────────────────── */

int run_scenario_host_api_too_new(void) {
    static const char *const kMap = "scnhost_api.map";
    char          lua[256];
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];

    sim = shSim();
    UT_ASSERT(sim != NULL);

    /* Above: refused, and the line says why. */
    snprintf(lua, sizeof(lua),
             "scenario = { name = \"Future\", api = %d }\n",
             SCENARIO_API_VERSION + 1);
    UT_ASSERT(shPut(kMap, lua));
    err[0] = '\0';
    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h == NULL, "a script written for a newer server was run");
    UT_ASSERT_MSG(err[0] != '\0', "the refusal produced no operator line");
    UT_ASSERT_MSG(strstr(err, "api") != NULL,
                  "the line does not mention the api: %s", err);

    /* Equal: accepted. */
    snprintf(lua, sizeof(lua),
             "scenario = { name = \"Current\", api = %d }\n",
             SCENARIO_API_VERSION);
    UT_ASSERT(shPut(kMap, lua));
    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "a script at this server's api was refused: %s",
                  err);
    scenarioHostDetach(h);

    /* Below: accepted too — an older file runs on a newer server. */
    snprintf(lua, sizeof(lua),
             "scenario = { name = \"Older\", api = %d }\n",
             SCENARIO_API_VERSION - 1);
    UT_ASSERT(shPut(kMap, lua));
    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "a script at an older api was refused: %s", err);
    scenarioHostDetach(h);

    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 6. No script at all ──────────────────────────────────────────── */

int run_scenario_host_no_script(void) {
    static const char *const kMap = "scnhost_none.map";
    ServerSim    *sim;
    ScenarioHost *h;
    tank         *t;
    char          err[512];

    /* Nothing written, and anything a previous run left behind removed. */
    shDrop(kMap);

    sim = shSim();
    UT_ASSERT(sim != NULL);

    err[0] = '\0';
    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h == NULL, "a map with no script produced a host");
    UT_ASSERT_MSG(err[0] == '\0',
                  "a map with no script produced an operator line: %s", err);
    UT_ASSERT_MSG(!scenarioHostIsActive(h),
                  "a NULL host reports a scenario as active");

    /* And the round is the classic one. */
    serverSimStartGame(sim);
    serverSimAddPlayer(sim, 0, "Tester", false);
    t = shTank(sim, 0);
    UT_ASSERT_MSG(*t != NULL, "the player has no tank");
    UT_ASSERT_MSG(shKill(sim, 0) == SCN_OP_OK, "the kill was refused");
    UT_ASSERT_MSG(tankGetDeathWait(t) == TANK_DEATH_WAIT,
                  "the tank waits %u with no scenario, expected the classic %d",
                  (unsigned)tankGetDeathWait(t), TANK_DEATH_WAIT);

    serverSimDestroy(sim);
    return 0;
}

/* ── 7. The whole table ───────────────────────────────────────────── */

/* Regions are keyed by name, and the two Lua builds iterate a table in
   different orders, so a reader looks one up by name rather than by
   position. */
static const ScnManifestRegion *shRegion(const ScenarioManifest *m,
                                         const char *name) {
    uint8_t i;
    for (i = 0; i < m->numRegions; i++) {
        if (strcmp(m->regions[i].name, name) == 0) {
            return &m->regions[i];
        }
    }
    return NULL;
}

int run_scenario_host_manifest_roundtrip(void) {
    static const char *const kMap = "scnhost_full.map";
    static const char *const kLua =
        "scenario = {\n"
        "  name = \"Full\", api = 1, bound = true,\n"
        "  lobby = {\n"
        "    max_players = 8, extra_teams = true,\n"
        "    teams = {\n"
        "      { id = 2, bots = 3, max_bots = 5, fielded = false,\n"
        "        brain = \"package:raider\" },\n"
        "      { id = 3, bots = 1, max_bots = 2, fielded = true,\n"
        "        brain = \"brains/idle.lua\" },\n"
        "    },\n"
        "  },\n"
        "  tags = {\n"
        "    pills = { [3] = { \"outer\", \"north\" } },\n"
        "    bases = { [1] = \"keep\" },\n"
        "    starts = {},\n"
        "  },\n"
        "  regions = {\n"
        "    keep = { x = 100, y = 100, w = 12, h = 12 },\n"
        "    moat = { x = 90, y = 90, w = 40, h = 40 },\n"
        "  },\n"
        "  triggers = {},\n"
        "}\n";
    ServerSim               *sim;
    ScenarioHost            *h;
    const ScenarioManifest  *m;
    const ScnManifestRegion *reg;
    char                     err[512];

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);
    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);

    /* The lobby block, both teams. */
    UT_ASSERT_MSG(m->lobby.maxPlayers == 8, "max_players read as %u",
                  (unsigned)m->lobby.maxPlayers);
    UT_ASSERT_MSG(m->lobby.extraTeams, "extra_teams read as false");
    UT_ASSERT_MSG(m->lobby.numTeams == 2, "%u teams, expected 2",
                  (unsigned)m->lobby.numTeams);
    UT_ASSERT_MSG(m->lobby.teams[0].id == 2 && m->lobby.teams[0].bots == 3 &&
                      m->lobby.teams[0].maxBots == 5 &&
                      !m->lobby.teams[0].fielded,
                  "first team read as id %u bots %u max %u fielded %d",
                  (unsigned)m->lobby.teams[0].id,
                  (unsigned)m->lobby.teams[0].bots,
                  (unsigned)m->lobby.teams[0].maxBots,
                  (int)m->lobby.teams[0].fielded);
    UT_ASSERT_MSG(m->lobby.teams[1].id == 3 && m->lobby.teams[1].bots == 1 &&
                      m->lobby.teams[1].maxBots == 2 &&
                      m->lobby.teams[1].fielded,
                  "second team read as id %u bots %u max %u fielded %d",
                  (unsigned)m->lobby.teams[1].id,
                  (unsigned)m->lobby.teams[1].bots,
                  (unsigned)m->lobby.teams[1].maxBots,
                  (int)m->lobby.teams[1].fielded);
    UT_ASSERT_MSG(strcmp(m->lobby.teams[1].brain, "brains/idle.lua") == 0,
                  "second team's brain read as '%s'", m->lobby.teams[1].brain);

    /* Tags: an array of two on pill 3, and a bare string on base 1, which is
       accepted where an array is expected. */
    UT_ASSERT_MSG(m->pillTags[3].count == 2, "pill 3 carries %u tags",
                  (unsigned)m->pillTags[3].count);
    UT_ASSERT_MSG(strcmp(m->pillTags[3].tag[0], "outer") == 0,
                  "pill 3's first tag read as '%s'", m->pillTags[3].tag[0]);
    UT_ASSERT_MSG(strcmp(m->pillTags[3].tag[1], "north") == 0,
                  "pill 3's second tag read as '%s'", m->pillTags[3].tag[1]);
    UT_ASSERT_MSG(m->baseTags[1].count == 1, "base 1 carries %u tags",
                  (unsigned)m->baseTags[1].count);
    UT_ASSERT_MSG(strcmp(m->baseTags[1].tag[0], "keep") == 0,
                  "base 1's tag read as '%s'", m->baseTags[1].tag[0]);

    /* Lua's keys are 1-based and stay 1-based: the tag written at 3 is at 3
       here, and 1 and 2 are untouched. */
    UT_ASSERT_MSG(m->pillTags[1].count == 0 && m->pillTags[2].count == 0,
                  "a tag written at index 3 reached index 1 or 2 — the keys "
                  "were shifted");
    UT_ASSERT_MSG(m->baseTags[2].count == 0, "base 2 gained a tag");
    UT_ASSERT_MSG(m->startTags[1].count == 0, "an empty tag table added one");

    /* Regions. */
    UT_ASSERT_MSG(m->numRegions == 2, "%u regions, expected 2",
                  (unsigned)m->numRegions);
    reg = shRegion(m, "keep");
    UT_ASSERT_MSG(reg != NULL, "no region is named 'keep'");
    UT_ASSERT_MSG(reg->x == 100 && reg->y == 100 && reg->w == 12 &&
                      reg->h == 12,
                  "'keep' read as x %u y %u w %u h %u", (unsigned)reg->x,
                  (unsigned)reg->y, (unsigned)reg->w, (unsigned)reg->h);
    reg = shRegion(m, "moat");
    UT_ASSERT_MSG(reg != NULL, "no region is named 'moat'");
    UT_ASSERT_MSG(reg->x == 90 && reg->y == 90 && reg->w == 40 &&
                      reg->h == 40,
                  "'moat' read as x %u y %u w %u h %u", (unsigned)reg->x,
                  (unsigned)reg->y, (unsigned)reg->w, (unsigned)reg->h);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 7a2. Triggers, in both forms ─────────────────────────────────── */

/* The line an announce carries, past SCN_TRIGGER_NAME_LEN so that it lands
   on the action's own text rather than in the argument slot. */
static const char kShLongLine[] =
    "The ring holds and the wave is turned back short of the keep";

/* The same two triggers written both ways: the scenario table a script
   declares, and the manifest.json a package carries. Between them they hold
   all four value kinds, an in and an eq, and the long line.

   The point of the case is that the two spellings mean one thing, so both
   are stated here rather than one being reached for across files. */
static const char *const kShTriggerLua =
    "scenario = {\n"
    "  name = \"Trigger trial\", api = 1,\n"
    "  triggers = {\n"
    "    { when = \"on_base_captured\",\n"
    "      where = { { \"new_team\", \"eq\", 1 },\n"
    "                { \"tag\", \"in\", \"outer_base\" } },\n"
    "      actions = { { \"announce\",\n"
    "                    \"The ring holds and the wave is turned back short "
    "of the keep\",\n"
    "                    5 },\n"
    "                  { \"set_score\", { field = \"new\" }, 10 } } },\n"
    "    { when = \"on_tick\",\n"
    "      where = { { \"scripted\", \"eq\", false } },\n"
    "      actions = { { \"log\", \"tick\" } } },\n"
    "  },\n"
    "}\n";

static const char kShTriggerJson[] =
    "{\n"
    "  \"manifest\": 1,\n"
    "  \"api\": 1,\n"
    "  \"name\": \"Trigger trial\",\n"
    "  \"triggers\": [\n"
    "    { \"when\": \"on_base_captured\",\n"
    "      \"where\": [ [\"new_team\", \"eq\", 1],\n"
    "                   [\"tag\", \"in\", \"outer_base\"] ],\n"
    "      \"actions\": [ [\"announce\",\n"
    "                      \"The ring holds and the wave is turned back short "
    "of the keep\", 5],\n"
    "                     [\"set_score\", { \"field\": \"new\" }, 10] ] },\n"
    "    { \"when\": \"on_tick\",\n"
    "      \"where\": [ [\"scripted\", \"eq\", false] ],\n"
    "      \"actions\": [ [\"log\", \"tick\"] ] }\n"
    "  ]\n"
    "}\n";

int run_scenario_host_trigger_manifest(void) {
    static const char *const kMap = "scnhost_triggers.map";
    ServerSim               *sim;
    ScenarioHost            *h;
    const ScenarioManifest  *m;
    const ScnTrigger        *t;
    const ScnTrigAct        *a;
    ScnManifestDoc          *doc;
    char                     err[512];

    UT_ASSERT(shPut(kMap, kShTriggerLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);
    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);

    UT_ASSERT_MSG(m->numTriggers == 2, "%u triggers, expected 2",
                  (unsigned)m->numTriggers);

    /* The first: a number against eq, a short string against in. */
    t = &m->triggers[0];
    UT_ASSERT_MSG(strcmp(t->when, "on_base_captured") == 0,
                  "the first trigger runs on '%s'", t->when);
    UT_ASSERT_MSG(t->numWhere == 2, "the first trigger holds %u tests",
                  (unsigned)t->numWhere);
    UT_ASSERT(strcmp(t->where[0].field, "new_team") == 0);
    UT_ASSERT(t->where[0].op == SCN_TRIG_CMP_EQ);
    UT_ASSERT(t->where[0].value.kind == SCN_TRIG_VAL_NUMBER);
    UT_ASSERT_MSG(t->where[0].value.num == 1.0, "new_team read as %g",
                  t->where[0].value.num);
    UT_ASSERT(strcmp(t->where[1].field, "tag") == 0);
    UT_ASSERT_MSG(t->where[1].op == SCN_TRIG_CMP_IN, "tag is tested with %d",
                  (int)t->where[1].op);
    UT_ASSERT(t->where[1].value.kind == SCN_TRIG_VAL_STRING);
    UT_ASSERT(!t->where[1].value.inText);
    UT_ASSERT(strcmp(t->where[1].value.text, "outer_base") == 0);

    /* The long line is on the action and the slot says so rather than
       carrying the bytes, which is the rule manifest.json reads by. */
    UT_ASSERT_MSG(t->numActions == 2, "the first trigger holds %u actions",
                  (unsigned)t->numActions);
    a = &t->actions[0];
    UT_ASSERT(strcmp(a->op, "announce") == 0);
    UT_ASSERT_MSG(a->numArgs == 2, "announce took %u arguments",
                  (unsigned)a->numArgs);
    UT_ASSERT(a->args[0].kind == SCN_TRIG_VAL_STRING);
    UT_ASSERT_MSG(a->args[0].inText,
                  "the long line was not moved to the action's text");
    UT_ASSERT(a->args[0].text[0] == '\0');
    UT_ASSERT_MSG(strcmp(a->text, kShLongLine) == 0,
                  "the action's text is '%s'", a->text);
    UT_ASSERT(a->args[1].kind == SCN_TRIG_VAL_NUMBER);
    UT_ASSERT(a->args[1].num == 5.0);

    /* A field reference: { field = "new" } is the Lua spelling of the
       manifest's {"field": "new"}. */
    a = &t->actions[1];
    UT_ASSERT(strcmp(a->op, "set_score") == 0);
    UT_ASSERT_MSG(a->numArgs == 2, "set_score took %u arguments",
                  (unsigned)a->numArgs);
    UT_ASSERT(a->args[0].kind == SCN_TRIG_VAL_FIELD);
    UT_ASSERT(strcmp(a->args[0].text, "new") == 0);
    UT_ASSERT(a->args[1].kind == SCN_TRIG_VAL_NUMBER);
    UT_ASSERT(a->args[1].num == 10.0);
    UT_ASSERT_MSG(a->text[0] == '\0',
                  "an action with no long string carries '%s'", a->text);

    /* And a boolean. */
    t = &m->triggers[1];
    UT_ASSERT(strcmp(t->when, "on_tick") == 0);
    UT_ASSERT_MSG(t->numWhere == 1, "the second trigger holds %u tests",
                  (unsigned)t->numWhere);
    UT_ASSERT(strcmp(t->where[0].field, "scripted") == 0);
    UT_ASSERT(t->where[0].value.kind == SCN_TRIG_VAL_BOOL);
    UT_ASSERT_MSG(t->where[0].value.num == 0.0, "false read as %g",
                  t->where[0].value.num);
    UT_ASSERT_MSG(t->numActions == 1, "the second trigger holds %u actions",
                  (unsigned)t->numActions);
    UT_ASSERT(strcmp(t->actions[0].op, "log") == 0);
    UT_ASSERT(t->actions[0].args[0].kind == SCN_TRIG_VAL_STRING);
    UT_ASSERT(strcmp(t->actions[0].args[0].text, "tick") == 0);

    /* The whole array against what the same two triggers fill from JSON.
       Both readers clear a trigger before filling it, so the padding
       compares clean and a difference is a difference in the content. */
    doc = scnManifestParse((const uint8_t *)kShTriggerJson,
                           strlen(kShTriggerJson), NULL, err, sizeof(err));
    if (doc == NULL) {
        scenarioHostDetach(h);
        serverSimDestroy(sim);
        shDrop(kMap);
        UT_FAIL("the manifest form was refused: %s", err);
    }
    if (scnManifestValues(doc)->numTriggers != m->numTriggers ||
        memcmp(scnManifestValues(doc)->triggers, m->triggers,
               sizeof(ScnTrigger) * m->numTriggers) != 0) {
        scnManifestFree(doc);
        scenarioHostDetach(h);
        serverSimDestroy(sim);
        shDrop(kMap);
        UT_FAIL("the script's table and manifest.json fill the triggers "
                "differently");
    }
    scnManifestFree(doc);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 7a3. A where the reader cannot take ──────────────────────────── */

/* A trigger holding no tests runs on every occurrence of its hook, so a
 * where that is there and is not an array cannot leave the trigger
 * standing: what the script wrote as a conditional would run
 * unconditionally. The trigger goes with its tests, and the report names
 * the position.
 *
 * Three triggers: a bad one, a sound one, and a bad one. The sound one is
 * what says the drop costs that trigger and no more. The second bad one is
 * what says which number the report carries — with the first already gone
 * it sits in slot 1 and at position 2, so the two possible keys are
 * different numbers and the case can tell them apart. A file whose only
 * bad trigger is the first cannot: both are 0. */
int run_scenario_host_trigger_where_type(void) {
    static const char *const kMap = "scnhost_where_type.map";
    static const char *const kLua =
        "scenario = {\n"
        "  name = \"Bad where\",\n"
        "  api = 1,\n"
        "  triggers = {\n"
        "    { when = \"on_tick\", where = \"x\",\n"
        "      actions = { { \"log\", \"never\" } } },\n"
        "    { when = \"on_player_join\",\n"
        "      actions = { { \"log\", \"kept\" } } },\n"
        "    { when = \"on_tick\", where = \"y\",\n"
        "      actions = { { \"log\", \"nor this\" } } },\n"
        "  },\n"
        "}\n";
    ServerSim              *sim;
    ScenarioHost           *h;
    const ScenarioManifest *m;
    char                    err[512];

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "one bad where cost the whole script: %s", err);

    /* The last of the two drops, which is the third trigger the file wrote.
       By then the first has already gone, so the slot it would have landed
       in is 1 and the position the file wrote it at is 2. Naming it
       triggers[2] is what says the key is the position; naming it
       triggers[1] would say the key had quietly become the slot.

       Only the last line is readable here — the soft report holds one at a
       time — so the drop of the first trigger is asserted in the manifest
       count below rather than in a report of its own. */
    UT_ASSERT_MSG(strstr(scenarioHostLastError(h), "triggers[2]") != NULL,
                  "the report does not name the file position: '%s'",
                  scenarioHostLastError(h));
    UT_ASSERT_MSG(strstr(scenarioHostLastError(h), "triggers[1]") == NULL,
                  "the report is keyed off the slot rather than the "
                  "position: '%s'", scenarioHostLastError(h));

    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(m->numTriggers == 1,
                  "%u triggers kept, expected the 1 whose where reads",
                  (unsigned)m->numTriggers);
    UT_ASSERT_MSG(strcmp(m->triggers[0].when, "on_player_join") == 0,
                  "the trigger kept runs on '%s'", m->triggers[0].when);
    UT_ASSERT_MSG(m->triggers[0].numActions == 1,
                  "the trigger kept holds %u actions",
                  (unsigned)m->triggers[0].numActions);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 7a4. An action that names no op ──────────────────────────────── */

/* The editor makes room for an action before the author has said what it
 * does, and a pack made before they say it writes the empty name out. An
 * empty name is a string, so the reader took it and said nothing, and
 * scnCheckTrigAct leaves an action naming no op to this report — between
 * them a row reached a server unmentioned and did nothing there.
 *
 * Two actions on the one trigger: one naming an op and one naming none. The
 * first is what says the report costs that row and not the trigger, and the
 * key is what says which of the two it is about. */
int run_scenario_host_trigger_action_no_op(void) {
    static const char *const kMap = "scnhost_no_op.map";
    static const char *const kLua =
        "scenario = {\n"
        "  name = \"No op\",\n"
        "  api = 1,\n"
        "  triggers = {\n"
        "    { when = \"on_tick\",\n"
        "      actions = { { \"log\", \"kept\" }, { \"\", \"unsaid\" } } },\n"
        "  },\n"
        "}\n";
    ServerSim              *sim;
    ScenarioHost           *h;
    const ScenarioManifest *m;
    char                    err[512];

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL,
                  "an action naming no op cost the whole script: %s", err);

    UT_ASSERT_MSG(strstr(scenarioHostLastError(h), "names no op") != NULL,
                  "an empty op was taken without a word: '%s'",
                  scenarioHostLastError(h));
    UT_ASSERT_MSG(
        strstr(scenarioHostLastError(h), "triggers[0].actions[1]") != NULL,
        "the report does not name the action: '%s'", scenarioHostLastError(h));

    /* The row is kept, empty name and all. A report is not a refusal: the
       trigger stands and the action beside it still runs. */
    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(m->numTriggers == 1, "%u triggers kept",
                  (unsigned)m->numTriggers);
    UT_ASSERT_MSG(m->triggers[0].numActions == 2, "%u actions kept",
                  (unsigned)m->triggers[0].numActions);
    UT_ASSERT(strcmp(m->triggers[0].actions[0].op, "log") == 0);
    UT_ASSERT_MSG(m->triggers[0].actions[1].op[0] == '\0',
                  "the action came back naming '%s'",
                  m->triggers[0].actions[1].op);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 7a5. A where-row that names no field ─────────────────────────── */

/* The same shape one row over. The editor makes room for a test before the
 * author has said what it looks at, and a pack made before they say it
 * writes the empty name out. An empty name is a string, so the reader took
 * it and said nothing, and scnCheckTrigCond leaves a row naming no field to
 * this report — between them a test reached a server unmentioned and never
 * held.
 *
 * Two rows on the one trigger: one naming a field and one naming none. The
 * first is what says the report costs that row and not the trigger, and the
 * key is what says which of the two it is about. */
int run_scenario_host_trigger_where_no_field(void) {
    static const char *const kMap = "scnhost_no_field.map";
    static const char *const kLua =
        "scenario = {\n"
        "  name = \"No field\",\n"
        "  api = 1,\n"
        "  triggers = {\n"
        "    { when = \"on_tick\",\n"
        "      where = { { \"tick\", \"eq\", 1 }, { \"\", \"eq\", 1 } },\n"
        "      actions = { { \"log\", \"kept\" } } },\n"
        "  },\n"
        "}\n";
    ServerSim              *sim;
    ScenarioHost           *h;
    const ScenarioManifest *m;
    char                    err[512];

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL,
                  "a test naming no field cost the whole script: %s", err);

    UT_ASSERT_MSG(strstr(scenarioHostLastError(h), "names no field") != NULL,
                  "an empty field name was taken without a word: '%s'",
                  scenarioHostLastError(h));
    UT_ASSERT_MSG(
        strstr(scenarioHostLastError(h), "triggers[0].where[1]") != NULL,
        "the report does not name the row: '%s'", scenarioHostLastError(h));

    /* The row is kept, empty name and all. A report is not a refusal: the
       trigger stands and the test beside it still holds. */
    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(m->numTriggers == 1, "%u triggers kept",
                  (unsigned)m->numTriggers);
    UT_ASSERT_MSG(m->triggers[0].numWhere == 2, "%u tests kept",
                  (unsigned)m->triggers[0].numWhere);
    UT_ASSERT(strcmp(m->triggers[0].where[0].field, "tick") == 0);
    UT_ASSERT_MSG(m->triggers[0].where[1].field[0] == '\0',
                  "the row came back naming '%s'",
                  m->triggers[0].where[1].field);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 7a6. A line too long for the action's text ───────────────────── */

/* An argument past the argument slot goes on the action's own text, which is
 * wider but is still a fixed width. A line past that width was cut with
 * nothing said, so a script could reach a server holding a shorter line than
 * its author wrote and no word anywhere about where the rest went.
 *
 * It is the same fault as a name past the argument slot and says the same
 * sentence, with the other number in it. manifest.json's reader is held to
 * that wording under the same key by a case of its own: a package whose two
 * forms were cut differently would not survive scnManifestAgrees.
 *
 * The line is built rather than typed, so the cap it is measured against is
 * the one the build holds. */
int run_scenario_host_trigger_text_cut(void) {
    static const char *const kMap = "scnhost_text_cut.map";
    char                     line[SCN_TRIGGER_TEXT_LEN + 32];
    char                     lua[SCN_TRIGGER_TEXT_LEN + 256];
    ServerSim               *sim;
    ScenarioHost            *h;
    const ScenarioManifest  *m;
    char                     err[512];

    memset(line, 'x', sizeof(line) - 1);
    line[sizeof(line) - 1] = '\0';
    UT_ASSERT(strlen(line) >= SCN_TRIGGER_TEXT_LEN);

    snprintf(lua, sizeof(lua),
             "scenario = {\n"
             "  name = \"Long line\",\n"
             "  api = 1,\n"
             "  triggers = {\n"
             "    { when = \"on_tick\",\n"
             "      actions = { { \"log\", \"%s\" } } },\n"
             "  },\n"
             "}\n", line);

    UT_ASSERT(shPut(kMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "a line past the action's text cost the whole "
                             "script: %s", err);

    UT_ASSERT_MSG(strstr(scenarioHostLastError(h), "is cut to fit") != NULL,
                  "a line past the action's text was cut without a word: "
                  "'%s'", scenarioHostLastError(h));
    UT_ASSERT_MSG(
        strstr(scenarioHostLastError(h), "triggers[0].actions[0][0]") != NULL,
        "the report does not name the argument: '%s'",
        scenarioHostLastError(h));

    /* Cut and kept, not dropped: the action still runs, with as much of the
       line as there is room for. */
    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(m->numTriggers == 1 && m->triggers[0].numActions == 1,
                  "%u triggers and %u actions kept",
                  (unsigned)m->numTriggers,
                  (unsigned)m->triggers[0].numActions);
    UT_ASSERT(m->triggers[0].actions[0].args[0].inText);
    UT_ASSERT_MSG(
        strlen(m->triggers[0].actions[0].text) == SCN_TRIGGER_TEXT_LEN - 1,
        "the action's text holds %d bytes",
        (int)strlen(m->triggers[0].actions[0].text));

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 7a7. An empty slot inside a trigger's arrays ─────────────────── */

/* Every array inside a trigger is read from 1 to the first empty slot, the
 * way the trigger array itself is. lua_rawlen used to say how far to go, and
 * over a table with a hole in it lua_rawlen may answer any of several
 * borders, so the same file could read as two different scenarios on two
 * builds. Stopping at the empty slot is one answer everywhere.
 *
 * All three arrays at once: the tests, the actions, and one action's
 * arguments. Each holds something, then an empty slot, then something more,
 * so what is kept says where the walk stopped and what is missing says it
 * did not carry on past it.
 *
 * What is not asserted is the report. scnReportTrigTail says something only
 * when lua_rawlen answers a border past the stop, which for these tables is
 * the interpreter's business rather than this build's; asserting it would be
 * asserting something the case cannot know. The walk is the part that has to
 * be the same everywhere, and the walk is what is held here. */
int run_scenario_host_trigger_array_hole(void) {
    static const char *const kMap = "scnhost_array_hole.map";
    static const char *const kLua =
        "scenario = {\n"
        "  name = \"Hole\",\n"
        "  api = 1,\n"
        "  triggers = {\n"
        "    { when = \"on_tick\",\n"
        "      where = { { \"tick\", \"eq\", 1 }, nil,\n"
        "                { \"tick\", \"eq\", 2 } },\n"
        "      actions = { { \"log\", \"a\", nil, \"c\" }, nil,\n"
        "                  { \"log\", \"b\" } } },\n"
        "  },\n"
        "}\n";
    ServerSim              *sim;
    ScenarioHost           *h;
    const ScenarioManifest *m;
    char                    err[512];

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "an array with an empty slot cost the whole "
                             "script: %s", err);

    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(m->numTriggers == 1, "%u triggers kept",
                  (unsigned)m->numTriggers);

    /* The tests: the one before the empty slot, and not the one after. */
    UT_ASSERT_MSG(m->triggers[0].numWhere == 1, "%u tests kept",
                  (unsigned)m->triggers[0].numWhere);
    UT_ASSERT_MSG(strcmp(m->triggers[0].where[0].field, "tick") == 0,
                  "the test kept reads '%s'", m->triggers[0].where[0].field);
    UT_ASSERT_MSG(m->triggers[0].where[0].value.num == 1.0,
                  "the test kept is the one past the empty slot");

    /* The actions, the same way. */
    UT_ASSERT_MSG(m->triggers[0].numActions == 1, "%u actions kept",
                  (unsigned)m->triggers[0].numActions);
    UT_ASSERT(strcmp(m->triggers[0].actions[0].op, "log") == 0);

    /* And that action's own arguments, where the empty slot is third. */
    UT_ASSERT_MSG(m->triggers[0].actions[0].numArgs == 1, "%u arguments kept",
                  (unsigned)m->triggers[0].actions[0].numArgs);
    UT_ASSERT_MSG(
        strcmp(m->triggers[0].actions[0].args[0].text, "a") == 0,
        "the argument kept holds '%s'",
        m->triggers[0].actions[0].args[0].text);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 7a8. A trigger that names no hook ────────────────────────────── */

/* A trigger is put on the router by the hook it names, so one naming none is
 * never reached: keeping it spends a slot against the trigger cap and writes
 * a dead entry into every pack made from the table afterwards. The trigger
 * goes, and the report names the position.
 *
 * Both spellings of naming none: a trigger with no when at all, and one whose
 * when is a string with nothing in it. The editor writes neither — it only
 * ever gives a trigger a hook the catalogue carries — so both arrive from a
 * script written by hand.
 *
 * Three triggers: a bad one, a sound one, and a bad one. The sound one is
 * what says the drop costs that trigger and no more. The second bad one is
 * what says which number the report carries — with the first already gone it
 * sits in slot 1 and at position 2, so the two possible keys are different
 * numbers and the case can tell them apart. */
int run_scenario_host_trigger_no_when(void) {
    static const char *const kMap = "scnhost_no_when.map";
    static const char *const kLua =
        "scenario = {\n"
        "  name = \"No when\",\n"
        "  api = 1,\n"
        "  triggers = {\n"
        "    { actions = { { \"log\", \"never\" } } },\n"
        "    { when = \"on_player_join\",\n"
        "      actions = { { \"log\", \"kept\" } } },\n"
        "    { when = \"\", actions = { { \"log\", \"nor this\" } } },\n"
        "  },\n"
        "}\n";
    ServerSim              *sim;
    ScenarioHost           *h;
    const ScenarioManifest *m;
    char                    err[512];

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "a trigger naming no hook cost the whole script: "
                             "%s", err);

    /* The last of the two drops, which is the third trigger the file wrote.
       By then the first has already gone, so the slot it would have landed
       in is 1 and the position the file wrote it at is 2. Naming it
       triggers[2] is what says the key is the position.

       Only the last line is readable here — the soft report holds one at a
       time — so the drop of the first trigger is asserted in the manifest
       count below rather than in a report of its own. */
    UT_ASSERT_MSG(strstr(scenarioHostLastError(h), "names no hook") != NULL,
                  "the drop does not say what was wrong: '%s'",
                  scenarioHostLastError(h));
    UT_ASSERT_MSG(strstr(scenarioHostLastError(h), "triggers[2]") != NULL,
                  "the report does not name the file position: '%s'",
                  scenarioHostLastError(h));
    UT_ASSERT_MSG(strstr(scenarioHostLastError(h), "triggers[1]") == NULL,
                  "the report is keyed off the slot rather than the "
                  "position: '%s'", scenarioHostLastError(h));

    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(m->numTriggers == 1,
                  "%u triggers kept, expected the 1 that names a hook",
                  (unsigned)m->numTriggers);
    UT_ASSERT_MSG(strcmp(m->triggers[0].when, "on_player_join") == 0,
                  "the trigger kept runs on '%s'", m->triggers[0].when);
    UT_ASSERT_MSG(m->triggers[0].numActions == 1,
                  "the trigger kept holds %u actions",
                  (unsigned)m->triggers[0].numActions);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 7b. A team's init table ──────────────────────────────────────── */

/* The team block's `init` is the table this team's bots are built with, and
 * it is read through the one reader spawn_bot's own `init` goes through.
 *
 * Three teams: one whose table is taken whole, one asking for a seventeenth
 * pair, and one whose only value is longer than a value may be. The last two
 * are what says a bad pair costs that pair and no more — the pairs read
 * before it stay and the team still has its init, the way a rules table
 * survives a key that names no rule.
 *
 * Both arrays walked here are 0-based: team 1 in the file is lobby.teams[0]
 * in the manifest and teams[0] in the sim's template. The pairs inside a
 * table are looked up by name rather than by position, because the order a
 * Lua table walks in is the table's business and not the script's; which pair
 * a seventeen-pair table stops on is the same question, so the case asks that
 * the key it stopped on is one the table does not hold rather than naming
 * it. */
int run_scenario_host_team_init_read(void) {
    static const char *const kMap = "scnhost_team_init.map";
    char                    lua[2048];
    char                    pairs[512];
    char                    longValue[SCN_TABLE_VALUE_LEN + 8];
    ServerSim              *sim;
    ScenarioHost           *h;
    const ScenarioManifest *m;
    const ScnTable         *tbl;
    const char             *v;
    char                    err[512];
    size_t                  at = 0;
    int                     i;

    /* One pair more than a table holds, named k01 up. */
    pairs[0] = '\0';
    for (i = 1; i <= SCN_TABLE_MAX + 1; i++) {
        at += (size_t)snprintf(pairs + at, sizeof(pairs) - at,
                               "k%02d = \"v\", ", i);
    }
    /* A value six bytes longer than the longest one that fits. */
    memset(longValue, 'x', SCN_TABLE_VALUE_LEN + 6);
    longValue[SCN_TABLE_VALUE_LEN + 6] = '\0';

    snprintf(lua, sizeof(lua),
             "scenario = {\n"
             "  name = \"Init\", api = 1,\n"
             "  lobby = {\n"
             "    teams = {\n"
             "      { id = 1, bots = 1, fielded = false,\n"
             "        init = { role = \"guard\", tier = 3 } },\n"
             "      { id = 2, bots = 1, fielded = false,\n"
             "        init = { %s } },\n"
             "      { id = 3, bots = 1, fielded = false,\n"
             "        init = { toolong = \"%s\" } },\n"
             "    },\n"
             "  },\n"
             "}\n", pairs, longValue);

    UT_ASSERT(shPut(kMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);
    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(m->lobby.numTeams == 3, "%u teams read, expected 3",
                  (unsigned)m->lobby.numTeams);

    /* The first team, whole. A number is written out as the text of itself,
       because that is what a brain reads, so tier is the string "3". */
    tbl = &m->lobby.teams[0].init;
    UT_ASSERT_MSG(tbl->count == 2,
                  "the first team's init holds %u pairs, expected 2",
                  (unsigned)tbl->count);
    v = scnTableGet(tbl, "role");
    UT_ASSERT_MSG(v != NULL && strcmp(v, "guard") == 0,
                  "the first team's init has role '%s', expected 'guard'",
                  (v != NULL) ? v : "(absent)");
    v = scnTableGet(tbl, "tier");
    UT_ASSERT_MSG(v != NULL && strcmp(v, "3") == 0,
                  "the first team's init has tier '%s', expected the text "
                  "'3'", (v != NULL) ? v : "(absent)");
    UT_ASSERT_MSG(m->lobby.teams[0].initBadKey[0] == '\0',
                  "a table that fits named '%s' as a pair that did not",
                  m->lobby.teams[0].initBadKey);

    /* And the same table on the sim, which is what the seating reads. */
    UT_ASSERT_MSG(sim->scenarioLobbyValid,
                  "the attach left the sim no lobby template");
    UT_ASSERT_MSG(sim->scenarioLobby.numTeams == 3,
                  "the sim's template holds %u teams, expected 3",
                  (unsigned)sim->scenarioLobby.numTeams);
    tbl = &sim->scenarioLobby.teams[0].init;
    UT_ASSERT_MSG(tbl->count == 2,
                  "the sim's first team holds %u init pairs, expected 2",
                  (unsigned)tbl->count);
    v = scnTableGet(tbl, "role");
    UT_ASSERT_MSG(v != NULL && strcmp(v, "guard") == 0,
                  "the sim's first team has role '%s', expected 'guard'",
                  (v != NULL) ? v : "(absent)");
    v = scnTableGet(tbl, "tier");
    UT_ASSERT_MSG(v != NULL && strcmp(v, "3") == 0,
                  "the sim's first team has tier '%s', expected the text '3'",
                  (v != NULL) ? v : "(absent)");

    /* The second team asked for one pair too many: the table holds as many as
       it can and the pair that was left out is named. */
    tbl = &m->lobby.teams[1].init;
    UT_ASSERT_MSG(tbl->count == SCN_TABLE_MAX,
                  "a table of %d pairs left %u of them, expected the %d a "
                  "table holds", SCN_TABLE_MAX + 1, (unsigned)tbl->count,
                  SCN_TABLE_MAX);
    UT_ASSERT_MSG(m->lobby.teams[1].initBadKey[0] != '\0',
                  "a table of %d pairs named none of them as the one that "
                  "did not fit", SCN_TABLE_MAX + 1);
    UT_ASSERT_MSG(scnTableGet(tbl, m->lobby.teams[1].initBadKey) == NULL,
                  "'%s' is named as the pair that did not fit and is in the "
                  "table all the same", m->lobby.teams[1].initBadKey);

    /* The third asked for a value longer than a value may be, and it was its
       only pair, so it is left with none. */
    tbl = &m->lobby.teams[2].init;
    UT_ASSERT_MSG(tbl->count == 0,
                  "a %d-byte value was stored: the team holds %u pairs, "
                  "expected 0", (int)strlen(longValue), (unsigned)tbl->count);
    UT_ASSERT_MSG(strcmp(m->lobby.teams[2].initBadKey, "toolong") == 0,
                  "the pair that did not fit is named '%s', expected "
                  "'toolong'", m->lobby.teams[2].initBadKey);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 8. The seed math.random is given ─────────────────────────────── */

/* The host seeds math.random from the process PRNG's state as it stands at
 * the boot, read rather than drawn. Two things follow, and the case pins
 * both: under a fixed process seed two boots see the same draw, and under a
 * different process seed they do not — which is what separates a real seed
 * from the fixed sequence a VM with no randomseed call would hand out.
 *
 * The draw is carried out through the name, because that is a value the
 * host already exposes and the chunk can compute. */
int run_scenario_host_seed_reproducible(void) {
    static const char *const kMap = "scnhost_seed.map";
    static const char *const kLua =
        "scenario = { name = tostring(math.random(1, 1000000000)), api = 1 }\n";
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];
    char          first[SCN_SCENARIO_NAME_LEN];
    char          again[SCN_SCENARIO_NAME_LEN];
    char          other[SCN_SCENARIO_NAME_LEN];

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    /* Seeded immediately before each attach, so the PRNG state the host
       reads is identical on both and nothing in between can move it. */
    bolo_srand(0xA11CEULL);
    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);
    snprintf(first, sizeof(first), "%s", scenarioHostName(h));
    scenarioHostDetach(h);
    UT_ASSERT_MSG(first[0] != '\0', "the chunk produced no draw");

    bolo_srand(0xA11CEULL);
    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused on the second boot: %s",
                  err);
    snprintf(again, sizeof(again), "%s", scenarioHostName(h));
    scenarioHostDetach(h);
    UT_ASSERT_MSG(strcmp(first, again) == 0,
                  "two boots under one process seed drew '%s' then '%s' — the "
                  "round does not replay", first, again);

    bolo_srand(0xB0BULL);
    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused on the third boot: %s",
                  err);
    snprintf(other, sizeof(other), "%s", scenarioHostName(h));
    scenarioHostDetach(h);
    UT_ASSERT_MSG(strcmp(first, other) != 0,
                  "a different process seed drew '%s' as well — math.random is "
                  "running on a constant, not on the seed the host gives it",
                  other);

    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 9. The script is read once ───────────────────────────────────── */

/* Two values apart, both inside tank_death_ticks' row: what the file held
   when the host read it, and what it was edited to afterwards. */
#define SH_EDIT_CACHED   400
#define SH_EDIT_ON_DISK  300

/* The host reads the file at attach and keeps the bytes, so a round start
 * runs what it read and touches no disk. An edit made while the server is
 * up therefore changes nothing on its own — it takes something asking the
 * host to read the file again, and nothing does yet. This case is what
 * holds that until something does. */
int run_scenario_host_edit_after_attach(void) {
    static const char *const kMap = "scnhost_edit.map";
    static const char *const kFirst =
        "scenario = { name = \"Cached\", api = 1,\n"
        "             rules = { tank_death_ticks = 400 } }\n";
    static const char *const kSecond =
        "scenario = { name = \"Edited\", api = 1,\n"
        "             rules = { tank_death_ticks = 300 } }\n";
    ServerSim    *sim;
    ScenarioHost *h;
    tank         *t;
    char          err[512];

    UT_ASSERT(shPut(kMap, kFirst));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);
    UT_ASSERT_MSG(strcmp(scenarioHostName(h), "Cached") == 0,
                  "name read as '%s' before the edit", scenarioHostName(h));

    /* Edited on disk, after the host has read it. */
    UT_ASSERT(shPut(kMap, kSecond));

    serverSimStartGame(sim);
    serverSimAddPlayer(sim, 0, "Tester", false);
    t = shTank(sim, 0);
    UT_ASSERT_MSG(*t != NULL, "the player has no tank");
    UT_ASSERT_MSG(shKill(sim, 0) == SCN_OP_OK, "the kill was refused");

    UT_ASSERT_MSG(tankGetDeathWait(t) == SH_EDIT_CACHED,
                  "the tank waits %u: %d is what the file held when the host "
                  "read it and %d what it was edited to, so the round went "
                  "back to the file", (unsigned)tankGetDeathWait(t),
                  SH_EDIT_CACHED, SH_EDIT_ON_DISK);
    UT_ASSERT_MSG(strcmp(scenarioHostName(h), "Cached") == 0,
                  "the name read as '%s' after the round started, so the "
                  "edited file was read", scenarioHostName(h));

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 10. Reload reads the file again ──────────────────────────────── */

/* The value a round starts on, and the value reload is expected to put in
   its place. Both inside tank_death_ticks' row and far enough apart that a
   pump loop tells them apart at a glance. */
#define SH_RELOAD_BEFORE 400
#define SH_RELOAD_AFTER  520

/* Start a round on `sim` and hand back slot 0's tank, killed, so the caller
   can read the wait the rules gave it. Returns NULL when the round did not
   produce a tank. */
static tank *shKilledTankAfterStart(ServerSim *sim) {
    tank *t;
    serverSimStartGame(sim);
    serverSimAddPlayer(sim, 0, "Tester", false);
    t = shTank(sim, 0);
    if (*t == NULL) {
        return NULL;
    }
    if (shKill(sim, 0) != SCN_OP_OK) {
        return NULL;
    }
    return t;
}

/* The inverse of scenario_host_edit_after_attach: the same edit, with a
 * reload in between, does reach the next round. The two cases together are
 * what say reload is the thing that re-reads the file, rather than the
 * round start doing it anyway. */
int run_scenario_host_reload_picks_up_edit(void) {
    static const char *const kMap = "scnhost_reload_edit.map";
    static const char *const kFirst =
        "scenario = { name = \"Before\", api = 1,\n"
        "             rules = { tank_death_ticks = 400 } }\n";
    static const char *const kSecond =
        "scenario = { name = \"After\", api = 1,\n"
        "             rules = { tank_death_ticks = 520 } }\n";
    ServerSim    *sim;
    ScenarioHost *h;
    tank         *t;
    char          err[512];

    UT_ASSERT(shPut(kMap, kFirst));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    UT_ASSERT(shPut(kMap, kSecond));
    err[0] = '\0';
    UT_ASSERT_MSG(scenarioHostReload(h, err, sizeof(err)),
                  "the reload was refused: %s", err);

    /* The round that has not started yet is the one that changes. */
    t = shKilledTankAfterStart(sim);
    UT_ASSERT_MSG(t != NULL, "the round produced no tank to kill");
    UT_ASSERT_MSG(tankGetDeathWait(t) == SH_RELOAD_AFTER,
                  "the tank waits %u: %d is the edited value the reload read "
                  "and %d the one it replaced",
                  (unsigned)tankGetDeathWait(t), SH_RELOAD_AFTER,
                  SH_RELOAD_BEFORE);
    UT_ASSERT_MSG(strcmp(scenarioHostName(h), "After") == 0,
                  "the name reads '%s' after the round started, so the "
                  "reloaded table did not reach the manifest",
                  scenarioHostName(h));

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* A reload of a file that does not parse is refused with the line Lua
 * reports, and the scenario carries on exactly as it was — the round after
 * it still runs the table the host was holding. */
int run_scenario_host_reload_bad_syntax(void) {
    static const char *const kMap = "scnhost_reload_syntax.map";
    static const char *const kGood =
        "scenario = { name = \"Before\", api = 1,\n"
        "             rules = { tank_death_ticks = 400 } }\n";
    static const char *const kBroken =
        "-- 1\n"
        "-- 2\n"
        "this is not lua\n";
    ServerSim    *sim;
    ScenarioHost *h;
    tank         *t;
    char          err[512];

    UT_ASSERT(shPut(kMap, kGood));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    UT_ASSERT(shPut(kMap, kBroken));
    err[0] = '\0';
    UT_ASSERT_MSG(!scenarioHostReload(h, err, sizeof(err)),
                  "a script that does not parse was reloaded");
    UT_ASSERT_MSG(err[0] != '\0', "the refusal produced no operator line");
    UT_ASSERT_MSG(strstr(err, "scnhost_reload_syntax") != NULL,
                  "the line does not name the file: %s", err);
    UT_ASSERT_MSG(strstr(err, ":3:") != NULL,
                  "the line does not carry the line number: %s", err);
    UT_ASSERT_MSG(strcmp(scenarioHostName(h), "Before") == 0,
                  "the refused reload changed the name to '%s'",
                  scenarioHostName(h));

    t = shKilledTankAfterStart(sim);
    UT_ASSERT_MSG(t != NULL, "the round produced no tank to kill");
    UT_ASSERT_MSG(tankGetDeathWait(t) == SH_RELOAD_BEFORE,
                  "the tank waits %u after a refused reload, expected the %d "
                  "the scenario was already running on",
                  (unsigned)tankGetDeathWait(t), SH_RELOAD_BEFORE);
    UT_ASSERT_MSG(strcmp(scenarioHostName(h), "Before") == 0,
                  "the round read '%s', so the broken file reached it anyway",
                  scenarioHostName(h));

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* And the same for a file this server is too old to run: refused, with the
 * running scenario left alone. */
int run_scenario_host_reload_bad_api(void) {
    static const char *const kMap = "scnhost_reload_api.map";
    static const char *const kGood =
        "scenario = { name = \"Before\", api = 1,\n"
        "             rules = { tank_death_ticks = 400 } }\n";
    char          tooNew[256];
    ServerSim    *sim;
    ScenarioHost *h;
    tank         *t;
    char          err[512];

    UT_ASSERT(shPut(kMap, kGood));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    snprintf(tooNew, sizeof(tooNew),
             "scenario = { name = \"After\", api = %d,\n"
             "             rules = { tank_death_ticks = 520 } }\n",
             SCENARIO_API_VERSION + 1);
    UT_ASSERT(shPut(kMap, tooNew));
    err[0] = '\0';
    UT_ASSERT_MSG(!scenarioHostReload(h, err, sizeof(err)),
                  "a script written for a newer server was reloaded");
    UT_ASSERT_MSG(err[0] != '\0', "the refusal produced no operator line");
    UT_ASSERT_MSG(strstr(err, "api") != NULL,
                  "the line does not mention the api: %s", err);
    UT_ASSERT_MSG(strcmp(scenarioHostName(h), "Before") == 0,
                  "the refused reload changed the name to '%s'",
                  scenarioHostName(h));

    t = shKilledTankAfterStart(sim);
    UT_ASSERT_MSG(t != NULL, "the round produced no tank to kill");
    UT_ASSERT_MSG(tankGetDeathWait(t) == SH_RELOAD_BEFORE,
                  "the tank waits %u after a refused reload, expected the %d "
                  "the scenario was already running on",
                  (unsigned)tankGetDeathWait(t), SH_RELOAD_BEFORE);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 13. A fresh set of globals every round ───────────────────────── */

/* on_setup writes whether the global it is about to set was already there,
 * and on_start writes whether it is still there. Within one round the
 * second reads what the first wrote; across rounds the VM is new, so the
 * first finds nothing.
 *
 * "a" is absent at setup and "p" present; "c" is carried as far as the
 * start and "x" lost. Two rounds therefore read "acac", and a "p" in the
 * third place is the first round's global reaching the second. */
int run_scenario_host_fresh_globals_per_round(void) {
    static const char *const kMap  = "scnhost_fresh.map";
    static const char *const kBody =
        "scenario = { name = \"Fresh\", api = 1 }\n"
        "function on_setup()\n"
        "  note(marker == nil and \"a\" or \"p\")\n"
        "  marker = true\n"
        "end\n"
        "function on_start()\n"
        "  note(marker == true and \"c\" or \"x\")\n"
        "end\n";
    char          lua[1024];
    char          got[64];
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];

    shNoteReset();
    shScript(lua, sizeof(lua), kBody);
    UT_ASSERT(shPut(kMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    /* Before the attach: a script that prints at its top level prints while
       the attach is still running. */
    shWatchConsole(sim, shNoteLine);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    serverSimStartGame(sim);
    serverSimTick(sim);
    shRead(got, sizeof(got));
    UT_ASSERT_MSG(strcmp(got, "ac") == 0,
                  "the first round recorded '%s', expected 'ac': the setup "
                  "found no global and the start found the one it set", got);

    serverSimStartGame(sim);
    serverSimTick(sim);
    shRead(got, sizeof(got));
    UT_ASSERT_MSG(strcmp(got, "acac") == 0,
                  "two rounds recorded '%s', expected 'acac': a 'p' in the "
                  "third place is the first round's global still there in "
                  "the second", got);

    shUnwatchConsole(sim);
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    shNoteReset();
    return 0;
}

/* ── 14. on_setup inside the window, after the rules ──────────────── */

/* The wait the scripts below set, well above the classic one. */
#define SH_WINDOW_DEATH 400

/* Two halves. The first: on_setup runs, and the rule its own script set is
 * in the round's table. The rule is what says the call sits inside the
 * setup window — the funnel refuses every op while a start is in progress
 * and the window is the one thing that lets a SCN_OP_SET_RULE through, so a
 * classic wait here would mean the window was shut.
 *
 * The second: the same script with a setup that raises. The rule is in the
 * table all the same, so the table is not something the setup produces —
 * it is there before the setup is called, which is the point of calling the
 * setup after it. */
int run_scenario_host_setup_in_window(void) {
    static const char *const kMap  = "scnhost_window.map";
    static const char *const kBody =
        "scenario = { name = \"Window\", api = 1,\n"
        "             rules = { tank_death_ticks = 400 } }\n"
        "function on_setup() note(\"s\") end\n";
    static const char *const kRaiser =
        "scenario = { name = \"Raiser\", api = 1,\n"
        "             rules = { tank_death_ticks = 400 } }\n"
        "function on_setup() error(\"no\") end\n";
    static const char *const kRaiserMap = "scnhost_window_raise.map";
    char          lua[1024];
    char          got[64];
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];

    shNoteReset();
    shScript(lua, sizeof(lua), kBody);
    UT_ASSERT(shPut(kMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    /* Before the attach: a script that prints at its top level prints while
       the attach is still running. */
    shWatchConsole(sim, shNoteLine);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    serverSimStartGame(sim);
    shRead(got, sizeof(got));
    UT_ASSERT_MSG(strcmp(got, "s") == 0,
                  "the round recorded '%s', expected 's': on_setup did not "
                  "run from the round start", got);
    UT_ASSERT_MSG(sim->sim.rules.tank_death_ticks == SH_WINDOW_DEATH,
                  "the round's tank_death_ticks is %d, expected the "
                  "script's %d: the rule op was refused, so the setup "
                  "window was shut across the call",
                  (int)sim->sim.rules.tank_death_ticks, SH_WINDOW_DEATH);

    shUnwatchConsole(sim);
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    shNoteReset();

    /* The second half, on its own sim and its own script. */
    UT_ASSERT(shPut(kRaiserMap, kRaiser));
    sim = shSim();
    UT_ASSERT(sim != NULL);
    h = scenarioHostAttach(sim, kRaiserMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    serverSimStartGame(sim);
    UT_ASSERT_MSG(sim->sim.rules.tank_death_ticks == SH_WINDOW_DEATH,
                  "a setup that raised left tank_death_ticks at %d, expected "
                  "the script's %d: the table is applied before the setup "
                  "is called, so a setup that fails cannot take it away",
                  (int)sim->sim.rules.tank_death_ticks, SH_WINDOW_DEATH);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kRaiserMap);
    return 0;
}

/* ── 15. on_start on the first running tick ───────────────────────── */

/* A freshly created sim sits in the lobby state, so the ticks before the
 * start take the non-running branch of serverSimTick — which calls the
 * host's per-tick callback just as the running branch does. on_start
 * belongs to neither those nor the start itself: it belongs to the first
 * tick after the round is running, and to that one alone. */
int run_scenario_host_start_on_first_running_tick(void) {
    static const char *const kMap  = "scnhost_first_tick.map";
    static const char *const kBody =
        "scenario = { name = \"First\", api = 1 }\n"
        "function on_start() note(\"s\") end\n";
    char          lua[1024];
    char          got[64];
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];
    int           i;

    shNoteReset();
    shScript(lua, sizeof(lua), kBody);
    UT_ASSERT(shPut(kMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    /* Before the attach: a script that prints at its top level prints while
       the attach is still running. */
    shWatchConsole(sim, shNoteLine);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);
    UT_ASSERT_MSG(serverSimGetState(sim) == serverStateLobby,
                  "the sim is in state %d, expected the lobby",
                  (int)serverSimGetState(sim));

    for (i = 0; i < 5; i++) {
        serverSimTick(sim);
    }
    shRead(got, sizeof(got));
    UT_ASSERT_MSG(got[0] == '\0',
                  "five lobby ticks recorded '%s': on_start ran before the "
                  "round did", got);

    serverSimStartGame(sim);
    shRead(got, sizeof(got));
    UT_ASSERT_MSG(got[0] == '\0',
                  "the round start recorded '%s': on_start belongs to the "
                  "first running tick, not to the start", got);

    serverSimTick(sim);
    shRead(got, sizeof(got));
    UT_ASSERT_MSG(strcmp(got, "s") == 0,
                  "the first running tick recorded '%s', expected 's'", got);

    for (i = 0; i < 10; i++) {
        serverSimTick(sim);
    }
    shRead(got, sizeof(got));
    UT_ASSERT_MSG(strcmp(got, "s") == 0,
                  "eleven running ticks recorded '%s', expected the one 's': "
                  "on_start ran more than once", got);

    shUnwatchConsole(sim);
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    shNoteReset();
    return 0;
}

/* ── 16. The error limit, on both sides of it ─────────────────────── */

/* Both halves count in SCN_ERROR_LIMIT rather than in twenty, so the
 * constant and the boundary cannot drift apart.
 *
 * The line a switched-off round sends is read off the control bus, which is
 * where every client's delivery reads it: the wire path encodes it onto the
 * reliable control channel from there and the in-process path applies it to
 * a ClientSim from there. Counting the publish is counting the arrival. */
int run_scenario_host_error_limit_boundary(void) {
    static const char *const kHitMap  = "scnhost_limit_hit.map";
    static const char *const kBackMap = "scnhost_limit_back.map";
    char          lua[1024];
    char          needle[32];
    ServerSim    *sim;
    ScenarioHost *h;
    ShText        text;
    char          err[512];
    int           i;

    /* The first half: the script raises on every call up to the limit and
       would answer false after it. */
    snprintf(lua, sizeof(lua),
             "scenario = { name = \"Boom\", api = 1 }\n"
             "n = 0\n"
             "function allow_extra_teams()\n"
             "  n = n + 1\n"
             "  if n <= %d then error(\"boom\") end\n"
             "  return false\n"
             "end\n", SCN_ERROR_LIMIT);
    UT_ASSERT(shPut(kHitMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);
    h = scenarioHostAttach(sim, kHitMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    serverSimStartGame(sim);
    shWatchText(sim, &text);

    for (i = 1; i < SCN_ERROR_LIMIT; i++) {
        UT_ASSERT_MSG(shAskExtraTeams(sim),
                      "error %d of %d answered anything but the classic yes",
                      i, SCN_ERROR_LIMIT);
    }
    serverSimTick(sim);
    UT_ASSERT_MSG(text.count == 0,
                  "%d errors in a row sent %d lines to the game; the limit "
                  "is %d", SCN_ERROR_LIMIT - 1, text.count, SCN_ERROR_LIMIT);

    UT_ASSERT_MSG(shAskExtraTeams(sim), "the error at the limit answered "
                                        "anything but the classic yes");
    serverSimTick(sim);
    UT_ASSERT_MSG(text.count == 1,
                  "the %dth error sent %d lines to the game, expected one",
                  SCN_ERROR_LIMIT, text.count);
    UT_ASSERT_MSG(strstr(text.last, "Boom") != NULL,
                  "the line does not name the scenario: %s", text.last);
    snprintf(needle, sizeof(needle), "%d", SCN_ERROR_LIMIT);
    UT_ASSERT_MSG(strstr(text.last, needle) != NULL,
                  "the line does not say how many errors it took: %s",
                  text.last);

    /* The script answers false from here on; a switched-off round runs none
       of it and answers the classic yes. */
    UT_ASSERT_MSG(shAskExtraTeams(sim),
                  "the switched-off round ran the script's answer");
    serverSimTick(sim);
    UT_ASSERT_MSG(text.count == 1, "the line was sent %d times, expected once",
                  text.count);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kHitMap);

    /* The second half: one call short of the limit, then a call that
       returns, then the same run of errors again. The success in the middle
       is what makes the second run start from nothing. */
    snprintf(lua, sizeof(lua),
             "scenario = { name = \"Recovers\", api = 1 }\n"
             "n = 0\n"
             "function allow_extra_teams()\n"
             "  n = n + 1\n"
             "  if n == %d or n == %d then return false end\n"
             "  error(\"boom\")\n"
             "end\n", SCN_ERROR_LIMIT, SCN_ERROR_LIMIT * 2);
    UT_ASSERT(shPut(kBackMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);
    h = scenarioHostAttach(sim, kBackMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    serverSimStartGame(sim);
    shWatchText(sim, &text);

    for (i = 1; i < SCN_ERROR_LIMIT; i++) {
        UT_ASSERT(shAskExtraTeams(sim));
    }
    UT_ASSERT_MSG(!shAskExtraTeams(sim),
                  "call %d returns false in the script and the host answered "
                  "the classic yes, so %d errors were enough to switch the "
                  "scenario off", SCN_ERROR_LIMIT, SCN_ERROR_LIMIT - 1);

    for (i = 1; i < SCN_ERROR_LIMIT; i++) {
        UT_ASSERT(shAskExtraTeams(sim));
    }
    UT_ASSERT_MSG(!shAskExtraTeams(sim),
                  "a second run of %d errors switched the scenario off, so "
                  "the call that returned in between did not put the count "
                  "back to zero", SCN_ERROR_LIMIT - 1);

    serverSimTick(sim);
    UT_ASSERT_MSG(text.count == 0,
                  "%d lines reached the game, expected none: nothing here "
                  "ever reached %d errors in a row",
                  text.count, SCN_ERROR_LIMIT);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kBackMap);
    return 0;
}

/* ── 17. A switched-off round, and the next one ───────────────────── */

/* Switched off is switched off for the round: no hook runs, the policy
 * answers classic, and the round plays on. It is not switched off for the
 * attachment, so the round after it boots a fresh VM and runs the hooks
 * again — which is also what says the first round's silence was the scenario
 * being off rather than the hook never working. */
int run_scenario_host_disabled_stops_hooks(void) {
    static const char *const kMap  = "scnhost_off.map";
    static const char *const kBody =
        "scenario = { name = \"Off\", api = 1 }\n"
        "function allow_extra_teams() error(\"boom\") end\n"
        "function on_start() note(\"s\") end\n";
    char          lua[1024];
    char          got[64];
    ServerSim    *sim;
    ScenarioHost *h;
    ShText        text;
    char          err[512];
    int           i;

    shNoteReset();
    shScript(lua, sizeof(lua), kBody);
    UT_ASSERT(shPut(kMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    /* Before the attach: a script that prints at its top level prints while
       the attach is still running. */
    shWatchConsole(sim, shNoteLine);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    serverSimStartGame(sim);
    shWatchText(sim, &text);

    /* Off before the first running tick, so on_start is the hook that has
       not run yet when the scenario stops. */
    for (i = 0; i < SCN_ERROR_LIMIT; i++) {
        (void)shAskExtraTeams(sim);
    }
    for (i = 0; i < 10; i++) {
        serverSimTick(sim);
    }

    shRead(got, sizeof(got));
    UT_ASSERT_MSG(got[0] == '\0',
                  "ten running ticks recorded '%s': a switched-off round ran "
                  "on_start", got);
    UT_ASSERT_MSG(text.count == 1,
                  "the round sent %d lines to the game, expected the one that "
                  "says the scenario is off", text.count);
    UT_ASSERT_MSG(serverSimGetState(sim) == serverStateRunning,
                  "the round is in state %d, expected it to still be running",
                  (int)serverSimGetState(sim));
    UT_ASSERT_MSG(shAskExtraTeams(sim),
                  "the switched-off round still ran the script's policy");

    /* The next round: a fresh VM, the count at zero, the hooks running. */
    serverSimStartGame(sim);
    serverSimTick(sim);
    shRead(got, sizeof(got));
    UT_ASSERT_MSG(strcmp(got, "s") == 0,
                  "the round after recorded '%s', expected 's': being off is "
                  "the round's, not the attachment's", got);
    UT_ASSERT_MSG(text.count == 1,
                  "%d lines reached the game, expected the one from the first "
                  "round", text.count);

    shUnwatchConsole(sim);
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    shNoteReset();
    return 0;
}

/* ── 18. The same thread, arriving at the lock twice ──────────────── */

/* The scripts for the two lock cases set one rule far outside any row's
 * range. The sim refuses the table and the host writes a console line
 * saying so — on the round start's own thread, with the VM lock held and the
 * round's VM already in place. That line is the moment each case needs. */
#define SH_LOCK_BODY                                                   \
    "scenario = { name = \"%s\", api = 1,\n"                            \
    "             rules = { tank_death_ticks = 1e12 } }\n"              \
    "function allow_extra_teams() return false end\n"

static ServerSim *shReentrySim    = NULL;
static int        shReentrySeen   = 0;
static int        shReentryAnswer = -1;

static void shReentryOnLine(const char *msg) {
    if (shReentrySeen != 0 || strstr(msg, "scenario: rule") == NULL) {
        return;
    }
    shReentrySeen   = 1;
    shReentryAnswer = shAskExtraTeams(shReentrySim) ? 1 : 0;
}

/* A policy asked from inside a VM entry the same thread is already in. A
 * plain mutex would stop dead here, which is why the lock counts depth
 * against an owning thread instead. A lock that got this wrong hangs rather
 * than fails, and CTest's per-case timeout is what catches it. */
int run_scenario_host_vm_lock_same_thread(void) {
    static const char *const kMap = "scnhost_lock_same.map";
    char          lua[1024];
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];

    snprintf(lua, sizeof(lua), SH_LOCK_BODY, "Reenter");
    UT_ASSERT(shPut(kMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    shReentrySim    = sim;
    shReentrySeen   = 0;
    shReentryAnswer = -1;
    shWatchConsole(sim, shReentryOnLine);
    serverSimStartGame(sim);
    shUnwatchConsole(sim);
    shReentrySim = NULL;

    UT_ASSERT_MSG(shReentrySeen == 1,
                  "the refused rule wrote no console line, so the case never "
                  "reached the lock from inside the round start");
    UT_ASSERT_MSG(shReentryAnswer == 0,
                  "the policy asked from inside the start answered %d; the "
                  "script answers false, so anything else means the second "
                  "arrival did not reach the VM", shReentryAnswer);
    UT_ASSERT_MSG(strcmp(scenarioHostName(h), "Reenter") == 0,
                  "the round start did not finish: the name reads '%s'",
                  scenarioHostName(h));

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 19. A second thread waiting for the lock ─────────────────────── */

typedef struct {
    ServerSim     *sim;
    SDL_Semaphore *entered;   /* posted once the thread is about to ask */
    SDL_AtomicInt  arrived;   /* the ask returned */
    SDL_AtomicInt  answer;    /* and what it said */
} ShAsker;

static ShAsker     shAsker;
static SDL_Thread *shAskerThread  = NULL;
static int         shAskerStarted = 0;

static int SDLCALL shAskerFn(void *data) {
    ShAsker *a = (ShAsker *)data;
    bool     allow;

    /* Says it is about to ask, then asks. The sim's own policy depth is not
       held across this one: that counter is the sim's and is written from
       one thread, and what this case is about is the host's lock. */
    SDL_SignalSemaphore(a->entered);
    allow = a->sim->scenarioPolicy->allowExtraTeams(a->sim->scenarioPolicy->ctx);
    SDL_SetAtomicInt(&a->answer, allow ? 1 : 0);
    SDL_SetAtomicInt(&a->arrived, 1);
    return 0;
}

static void shAskerOnLine(const char *msg) {
    if (shAskerStarted != 0 || strstr(msg, "scenario: rule") == NULL) {
        return;
    }
    shAskerStarted = 1;
    shAskerThread  = SDL_CreateThread(shAskerFn, "scn-policy-asker", &shAsker);
    if (shAskerThread != NULL) {
        /* Wait for the thread to say it is about to ask rather than for a
           stretch of time: the case is about what arrives, and a case that
           waited on the clock would fail on a loaded machine. */
        SDL_WaitSemaphore(shAsker.entered);
    }
}

/* A second thread asks the policy while the first is inside the VM. What is
 * asserted is the arrival, once the first thread has left: the thread
 * records that its ask returned and what it returned, and the record is read
 * after SDL_WaitThread, which is the only synchronisation the case needs. */
int run_scenario_host_vm_lock_second_thread(void) {
    static const char *const kMap = "scnhost_lock_second.map";
    char          lua[1024];
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];

    snprintf(lua, sizeof(lua), SH_LOCK_BODY, "Waiter");
    UT_ASSERT(shPut(kMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    shAsker.sim     = sim;
    shAsker.entered = SDL_CreateSemaphore(0);
    UT_ASSERT(shAsker.entered != NULL);
    SDL_SetAtomicInt(&shAsker.arrived, 0);
    SDL_SetAtomicInt(&shAsker.answer, -1);
    shAskerThread  = NULL;
    shAskerStarted = 0;

    shWatchConsole(sim, shAskerOnLine);
    serverSimStartGame(sim);
    shUnwatchConsole(sim);

    UT_ASSERT_MSG(shAskerStarted == 1,
                  "the refused rule wrote no console line, so no second "
                  "thread ever asked");
    UT_ASSERT_MSG(shAskerThread != NULL, "the second thread did not start");

    /* The round start has returned, so the lock is free. */
    SDL_WaitThread(shAskerThread, NULL);
    shAskerThread = NULL;
    UT_ASSERT_MSG(SDL_GetAtomicInt(&shAsker.arrived) == 1,
                  "the second thread never recorded getting through");
    UT_ASSERT_MSG(SDL_GetAtomicInt(&shAsker.answer) == 0,
                  "the second thread read %d; the script answers false, so "
                  "anything else means it did not reach the VM",
                  SDL_GetAtomicInt(&shAsker.answer));

    SDL_DestroySemaphore(shAsker.entered);
    shAsker.entered = NULL;
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 20. The audit, on a round that lost a human ──────────────────── */

static ServerSim *shLossSim       = NULL;
static int        shLossTaken     = 0;
static int        shLossGivenBack = 0;

/* A human gone between the roster the round start noted and the audit that
 * follows the setup call. The ops refuse to remove a human, so the loss is
 * made here rather than asked for: the seat is marked empty, which is the
 * shape a connection that has gone leaves behind.
 *
 * Two console lines drive it, both written on the round start's own thread.
 * The first is the one the host writes when on_setup raises, which comes
 * after the roster was noted and before the audit reads it again. The second
 * is the audit's own line, by which point the audit has seen what it needed
 * to see — so the seat is given back, and the rest of the round runs on a
 * roster that is whole. */
static void shLossOnLine(const char *msg) {
    if (shLossSim == NULL) {
        return;
    }
    if (shLossTaken == 0 && strstr(msg, "on_setup raised") != NULL) {
        shLossTaken = 1;
        shLossSim->playerConnected[0] = false;
        return;
    }
    if (shLossTaken == 1 && shLossGivenBack == 0 &&
        strstr(msg, "is off for the rest of the round") != NULL) {
        shLossGivenBack = 1;
        shLossSim->playerConnected[0] = true;
    }
}

int run_scenario_host_audit_human_lost(void) {
    static const char *const kMap = "scnhost_audit.map";
    static const char *const kLua =
        "scenario = { name = \"Loser\", api = 1 }\n"
        "function on_setup() error(\"no\") end\n";
    ServerSim    *sim;
    ScenarioHost *h;
    ShText        text;
    char          err[512];

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    /* A human in the round before it starts, which is the roster the audit
       holds the one after the setup call against. */
    serverSimAddPlayer(sim, 0, "Tester", false);
    UT_ASSERT_MSG(serverSimIsPlayerConnected(sim, 0),
                  "the case seated nobody to lose");

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    shLossSim       = sim;
    shLossTaken     = 0;
    shLossGivenBack = 0;
    shWatchConsole(sim, shLossOnLine);
    serverSimStartGame(sim);
    shUnwatchConsole(sim);
    shLossSim = NULL;

    UT_ASSERT_MSG(shLossTaken == 1,
                  "the setup that raised wrote no console line, so the case "
                  "never took the player out");
    UT_ASSERT_MSG(shLossGivenBack == 1,
                  "the audit wrote no line, so it did not notice the player "
                  "was gone");
    UT_ASSERT_MSG(serverSimIsPlayerConnected(sim, 0),
                  "the case left the seat empty");

    /* And the line reaches the bus every client's delivery reads from. */
    shWatchText(sim, &text);
    serverSimTick(sim);
    UT_ASSERT_MSG(text.count == 1,
                  "the audit sent %d lines to the game, expected one",
                  text.count);
    UT_ASSERT_MSG(strstr(text.last, "Loser") != NULL,
                  "the line does not name the scenario: %s", text.last);
    UT_ASSERT_MSG(strstr(text.last, "dropped player 0") != NULL,
                  "the line does not say which seat was lost: %s", text.last);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 21. A metatable that raises ──────────────────────────────────── */

/* Two files, both of which ended the process before the reads below went
 * raw: a __index that raises runs with no lua_pcall between it and the VM,
 * and Lua's answer to that is to end the process.
 *
 * The first puts it on _G, which is what the host's global reads went
 * through. The second puts it on the scenario table, which is what the
 * field reads and the hook fallback went through. Neither file is anything
 * but an ordinary script with a metatable on it. */
int run_scenario_host_metatable_raises(void) {
    static const char *const kGlobalMap = "scnhost_mt_globals.map";
    static const char *const kGlobalLua =
        "setmetatable(_G, { __index = function(t, k)\n"
        "  error(\"_G.\" .. tostring(k) .. \" ran a metamethod\")\n"
        "end })\n";
    static const char *const kTableMap = "scnhost_mt_table.map";
    static const char *const kTableLua =
        "scenario = setmetatable({}, { __index = function(t, k)\n"
        "  error(\"scenario.\" .. tostring(k) .. \" ran a metamethod\")\n"
        "end })\n";
    ServerSim              *sim;
    ScenarioHost           *h;
    const ScenarioManifest *m;
    char                    err[512];
    int                     i;

    /* One: the scenario global is only reachable through the metatable, so
       the raw read finds nothing and the attach is refused in words. */
    UT_ASSERT(shPut(kGlobalMap, kGlobalLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    err[0] = '\0';
    h = scenarioHostAttach(sim, kGlobalMap, err, sizeof(err));
    UT_ASSERT_MSG(h == NULL,
                  "a file whose scenario table is only behind a _G metatable "
                  "was accepted");
    UT_ASSERT_MSG(err[0] != '\0', "the refusal produced no operator line");
    UT_ASSERT_MSG(strstr(err, "scnhost_mt_globals") != NULL,
                  "the line does not name the file: %s", err);

    serverSimDestroy(sim);
    shDrop(kGlobalMap);

    /* Two: the table is there and every field read of it would have run the
       metamethod. The attach comes back, and what the metamethod would have
       handed over is not in the manifest. */
    UT_ASSERT(shPut(kTableMap, kTableLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    err[0] = '\0';
    h = scenarioHostAttach(sim, kTableMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(m->name[0] == '\0', "name read as '%s'", m->name);

    /* And again through the round start, which re-runs the chunk and is
       where the hook fallback reads the same table. */
    serverSimStartGame(sim);
    for (i = 0; i < 5; i++) {
        serverSimTick(sim);
    }
    UT_ASSERT_MSG(scenarioHostIsActive(h),
                  "the round start left the host with no scenario");

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kTableMap);
    return 0;
}

/* ── 22. A metatable that answers ─────────────────────────────────── */

/* The other half of the same change. This __index raises nothing and hands
 * back a value for every key the table does not carry; a raw read never
 * asks it, so the manifest holds what the file wrote and nothing else. */
int run_scenario_host_metatable_not_read(void) {
    static const char *const kMap = "scnhost_mt_answers.map";
    static const char *const kLua =
        "local ghost = { max_players = 9, teams = { { id = 3 } } }\n"
        "scenario = setmetatable({ name = \"Declared\", api = 1 }, {\n"
        "  __index = function(t, k)\n"
        "    if k == \"lobby\" then return ghost end\n"
        "    return \"ghost\"\n"
        "  end,\n"
        "})\n";
    ServerSim              *sim;
    ScenarioHost           *h;
    const ScenarioManifest *m;
    char                    err[512];

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(strcmp(m->name, "Declared") == 0,
                  "name read as '%s': a key the file carries is still read",
                  m->name);
    UT_ASSERT_MSG(m->description[0] == '\0',
                  "description read as '%s', which the file does not carry",
                  m->description);
    UT_ASSERT_MSG(m->game[0] == '\0',
                  "game read as '%s', which the file does not carry", m->game);
    UT_ASSERT_MSG(m->lobby.maxPlayers == 0,
                  "max_players read as %u from a lobby the file does not "
                  "carry", (unsigned)m->lobby.maxPlayers);
    UT_ASSERT_MSG(m->lobby.numTeams == 0, "%u teams, expected none",
                  (unsigned)m->lobby.numTeams);
    UT_ASSERT_MSG(m->numRules == 0, "%u rules, expected none",
                  (unsigned)m->numRules);
    UT_ASSERT_MSG(m->numRegions == 0, "%u regions, expected none",
                  (unsigned)m->numRegions);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 23. A hook behind a _G metatable ─────────────────────────────── */

/* A hook name the script never wrote as a global, answered by a metatable
 * on _G. The resolution reads the globals table itself, so the name is not
 * there and the hook is not called. on_start is written as a global in the
 * same file and still runs, which is what says the round got as far as the
 * hooks at all. */
int run_scenario_host_hook_via_global_metatable(void) {
    static const char *const kMap  = "scnhost_mt_hook.map";
    static const char *const kBody =
        "scenario = { name = \"Hooked\", api = 1 }\n"
        "function on_start() note(\"T\") end\n"
        "setmetatable(_G, { __index = function(t, k)\n"
        "  if k == \"on_setup\" then return function() note(\"S\") end end\n"
        "  return nil\n"
        "end })\n";
    char          lua[2048];
    char          got[64];
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];

    shNoteReset();
    shScript(lua, sizeof(lua), kBody);
    UT_ASSERT(shPut(kMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    /* Before the attach: a script that prints at its top level prints while
       the attach is still running. */
    shWatchConsole(sim, shNoteLine);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    serverSimStartGame(sim);
    shRead(got, sizeof(got));
    UT_ASSERT_MSG(got[0] == '\0',
                  "the round start recorded '%s': on_setup was taken from the "
                  "_G metatable", got);

    serverSimTick(sim);
    shRead(got, sizeof(got));
    UT_ASSERT_MSG(strcmp(got, "T") == 0,
                  "the first running tick recorded '%s', expected the one 'T' "
                  "from the hook the file writes as a global", got);

    shUnwatchConsole(sim);
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    shNoteReset();
    return 0;
}

/* ── 24. Scripts off, with a script beside the map ────────────────── */

/* The switch is file-scope state on the library and CTest runs cases as
 * separate processes, but a case is not the only thing in its process: the
 * three cases below put it back to enabled before their first assert, so a
 * failure leaves it where the rest of the run expects it rather than off. */
int run_scenario_host_disabled_refuses_script(void) {
    static const char *const kMap = "scnhost_off_script.map";
    static const char *const kLua =
        "scenario = { name = \"Refused\", api = 1 }\n";
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    err[0] = '\0';
    scenarioHostSetEnabled(false);
    h = scenarioHostAttach(sim, kMap, err, sizeof(err));

    /* Everything the case has to put back, ahead of the first assert. */
    scenarioHostSetEnabled(true);
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);

    UT_ASSERT_MSG(h == NULL,
                  "a script was attached with scripts off");
    UT_ASSERT_MSG(err[0] != '\0',
                  "the refusal produced no operator line");
    UT_ASSERT_MSG(strstr(err, "scnhost_off_script") != NULL,
                  "the line does not name the map's script: %s", err);
    UT_ASSERT_MSG(strstr(err, SCN_SCRIPT_SUFFIX) != NULL,
                  "the line does not name the file: %s", err);
    return 0;
}

/* ── 25. Scripts off, with nothing beside the map ─────────────────── */

/* The ordinary map, which must stay as quiet as it was: an operator
 * rotating through a directory of plain maps should see nothing at all. */
int run_scenario_host_disabled_plain_map(void) {
    static const char *const kMap = "scnhost_off_plain.map";
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];

    shDrop(kMap);                /* whatever an earlier run left beside it */
    sim = shSim();
    UT_ASSERT(sim != NULL);

    err[0] = '\0';
    scenarioHostSetEnabled(false);
    h = scenarioHostAttach(sim, kMap, err, sizeof(err));

    scenarioHostSetEnabled(true);
    scenarioHostDetach(h);
    serverSimDestroy(sim);

    UT_ASSERT_MSG(h == NULL, "a map with no script beside it attached one");
    UT_ASSERT_MSG(err[0] == '\0',
                  "a map with no script beside it said '%s'", err);
    return 0;
}

/* ── 26. And the switch back on ───────────────────────────────────── */

int run_scenario_host_enabled_again(void) {
    static const char *const kMap = "scnhost_off_then_on.map";
    static const char *const kLua =
        "scenario = { name = \"Back\", api = 1 }\n";
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];
    char          name[SCN_SCENARIO_NAME_LEN];
    bool          refusedWhileOff;
    bool          attachedWhenOn;

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    err[0] = '\0';
    scenarioHostSetEnabled(false);
    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    refusedWhileOff = (h == NULL);
    scenarioHostDetach(h);

    err[0] = '\0';
    scenarioHostSetEnabled(true);
    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    attachedWhenOn = (h != NULL);
    snprintf(name, sizeof(name), "%s", scenarioHostName(h));

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);

    UT_ASSERT_MSG(refusedWhileOff, "a script was attached with scripts off");
    UT_ASSERT_MSG(attachedWhenOn,
                  "the script was refused with scripts on: %s", err);
    UT_ASSERT_MSG(strcmp(name, "Back") == 0, "name read as '%s'", name);
    return 0;
}

/* ── 27. A round start that fails drops the round before it ───────── */

/* A script that loaded at the attach and raises from its own top level at a
 * later round start. That round plays classic, which the host has always
 * done; what it must not do is go on answering for a scenario that is not
 * running — the name and the description the lobby shows, and the regions
 * every tick would walk for a round with no script to tell about them.
 *
 * The seated player is what makes the same bytes load twice and raise the
 * second time. The host reads the file at the attach and runs those bytes at
 * every start, so the difference between the two rounds has to be something
 * the chunk itself can see: the attach and the first start run with nobody
 * on the field, and slot 0 is seated between the rounds. */
int run_scenario_host_failed_start_drops_manifest(void) {
    static const char *const kMap = "scnhost_failed_start.map";
    static const char *const kLua =
        "if game.num_players() > 0 then error(\"not this round\") end\n"
        "scenario = { name = \"Standing\", api = 1,\n"
        "             description = \"Hold the keep\",\n"
        "             regions = { keep = { x = 100, y = 100,\n"
        "                                  w = 12, h = 12 } } }\n"
        "function allow_extra_teams() return false end\n";
    ServerSim              *sim;
    ScenarioHost           *h;
    const ScenarioManifest *m;
    char                    err[512];

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    /* The round the script does run, so the next one has something to
       forget. */
    serverSimStartGame(sim);
    serverSimTick(sim);
    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(strcmp(scenarioHostName(h), "Standing") == 0,
                  "the first round's name read as '%s'", scenarioHostName(h));
    UT_ASSERT_MSG(m->numRegions == 1,
                  "the first round holds %u regions, expected the one the "
                  "file declares", (unsigned)m->numRegions);
    UT_ASSERT_MSG(!shAskExtraTeams(sim),
                  "the first round answered the classic yes, so its script "
                  "never ran at all");

    /* Seated between the rounds, so the next start is the one that raises.
       A seat taken this way is taken on the field, which is what the chunk
       counts. */
    serverSimAddPlayer(sim, 0, "Tester", false);
    UT_ASSERT_MSG(serverSimIsSeatFielded(sim, 0),
                  "the case seated nobody, so both rounds look the same to "
                  "the chunk");

    serverSimStartGame(sim);
    serverSimTick(sim);

    UT_ASSERT_MSG(scenarioHostName(h)[0] == '\0',
                  "the failed start left the name as '%s': the lobby would "
                  "still be showing the round before it", scenarioHostName(h));
    UT_ASSERT_MSG(scenarioHostDescription(h)[0] == '\0',
                  "the failed start left the description as '%s'",
                  scenarioHostDescription(h));
    UT_ASSERT_MSG(m->numRegions == 0,
                  "the failed start left %u regions for every tick of a round "
                  "with no script to walk", (unsigned)m->numRegions);
    UT_ASSERT_MSG(shAskExtraTeams(sim),
                  "the round without a scenario still ran the script's "
                  "policy");

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── 28. A reload checks the file and applies nothing ─────────────── */

/* The edited file is loaded in a state of its own to find out whether it can
 * be used, and loading it runs its top level. That state reads the live sim,
 * because a file that reads the sim as it loads has to be able to — but
 * every row that writes refuses while it does, or a file whose top level
 * ends a round or seats a bot would do it to the round that is playing, from
 * a console command that says it changed nothing until the next round.
 *
 * What the two rows answered is recorded from inside the chunk, since the
 * state they ran in is closed before the reload returns. The lobby row would
 * have been refused by the round's state in any case, so the sentence it
 * carries is what says which refusal it was. */
int run_scenario_host_reload_applies_nothing(void) {
    static const char *const kMap   = "scnhost_reload_writes.map";
    static const char *const kFirst =
        "scenario = { name = \"Quiet\", api = 1 }\n";
    static const char *const kBody =
        "local a, msg = game.message(\"x\")\n"
        "note(\"msg=\" .. tostring(msg) .. \";\")\n"
        "local b, bot, detail = game.lobby_add_bot({ team = 2,"
        " name = \"Ghost\" })\n"
        "note(\"bot=\" .. tostring(bot) .. \";\")\n"
        "note(\"detail=\" .. tostring(detail) .. \";\")\n"
        "scenario = { name = \"Loud\", api = 1 }\n";
    char          lua[1024];
    char          got[256];
    ServerSim    *sim;
    ScenarioHost *h;
    ShText        text;
    char          err[512];
    BYTE          before;

    shNoteReset();
    UT_ASSERT(shPut(kMap, kFirst));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    /* The edited file's top level runs inside the reload, and what it writes
       down arrives as a console line from the check's own state. */
    shWatchConsole(sim, shNoteLine);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    serverSimStartGame(sim);
    serverSimTick(sim);
    shWatchText(sim, &text);
    before = serverSimGetNumPlayers(sim);

    shScript(lua, sizeof(lua), kBody);
    UT_ASSERT(shPut(kMap, lua));
    err[0] = '\0';
    UT_ASSERT_MSG(scenarioHostReload(h, err, sizeof(err)),
                  "the reload was refused: %s", err);

    shRead(got, sizeof(got));
    UT_ASSERT_MSG(strstr(got, "msg=SCN_OP_WRONG_STATE") != NULL,
                  "the top level's line to the players answered '%s', and a "
                  "reload sends none", got);
    UT_ASSERT_MSG(strstr(got, "bot=SCN_OP_WRONG_STATE") != NULL,
                  "the top level's lobby seat answered '%s'", got);
    UT_ASSERT_MSG(strstr(got, "applies nothing") != NULL,
                  "the refusal does not say it was the reload's: '%s'", got);

    UT_ASSERT_MSG(text.count == 0,
                  "%d lines reached the game from a file that was only being "
                  "checked", text.count);
    UT_ASSERT_MSG(serverSimGetNumPlayers(sim) == before,
                  "the roster went from %u to %u over a reload",
                  (unsigned)before, (unsigned)serverSimGetNumPlayers(sim));

    /* And the file is the one the host now holds, so the check really did
       run the edited bytes rather than stopping short of them. */
    serverSimStartGame(sim);
    UT_ASSERT_MSG(strcmp(scenarioHostName(h), "Loud") == 0,
                  "the round after the reload reads '%s'", scenarioHostName(h));

    shUnwatchConsole(sim);
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    shNoteReset();
    return 0;
}

/* ── The round's own state answers its own start ──────────────────── */

/* Which start a tank ended up at, as the nearest one to where it stands.
   startsGetStart nudges a tank off an occupied square, so the square itself
   is not the answer; the start it is nearest to is. Starts are 0-based here
   and 1-based in a script, which is why the script's answer below is one
   more than the index asserted. */
static int shNearestStart(GameSim *gs, int mx, int my) {
    BYTE n    = startsGetNumStarts(&gs->ss);
    int  best = -1;
    int  bestDist = 0;
    BYTE i;

    for (i = 0; i < n; i++) {
        int dx   = (int)(*gs->ss).item[i].x - mx;
        int dy   = (int)(*gs->ss).item[i].y - my;
        int dist = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
        if (best < 0 || dist < bestDist) {
            best     = (int)i;
            bestDist = dist;
        }
    }
    return best;
}

static int shTankStart(GameSim *gs, BYTE slot) {
    WORLD wx, wy;
    if (gs->tanks[slot] == NULL) {
        return -1;
    }
    tankGetWorld(&gs->tanks[slot], &wx, &wy);
    return shNearestStart(gs, (int)(wx >> M_W_SHIFT_SIZE),
                          (int)(wy >> M_W_SHIFT_SIZE));
}

/* A seat taken before the round starts, so its tank is one the start itself
   builds rather than one the join path builds afterwards. In the lobby state
   serverSimAddPlayer seats the player fielded and leaves the tank to the
   start, which is the arrangement every real round begins from. */
static void shSeat(ServerSim *sim, BYTE slot, const char *name) {
    serverSimAddPlayer(sim, slot, name, false);
}

/* The chunk tells its two runs apart by the roster, so the state the policy
 * is asked on says which run it belongs to: the attach's chunk finds nobody
 * on the field and picks start 1, the round's chunk finds the seat taken
 * below and picks the last start on the map. The seat is taken before the
 * start, so the tank the start builds is placed by whichever of the two
 * states the host was holding when it asked — and only the round's own gives
 * the last start.
 *
 * This is the case that fails if the boot moves back behind the tanks: it
 * would be the attach's state answering, and slot 0 would open the round on
 * start 1. */
int run_scenario_host_round_answers_its_own_start(void) {
    static const char *const kMap  = "scnhost_own_start.map";
    static const char *const kBody =
        "scenario = { name = \"Own Start\", api = 1 }\n"
        "note(\"run\")\n"
        "local pick = (game.num_players() == 0) and 1 or game.num_starts()\n"
        "function on_choose_start(p) return pick end\n";
    char          lua[2048];
    char          got[256];
    ServerSim    *sim;
    ScenarioHost *h;
    GameSim      *gs;
    char          err[512];
    BYTE          numStarts;
    int           landed;

    shNoteReset();
    shScript(lua, sizeof(lua), kBody);
    UT_ASSERT(shPut(kMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);
    gs = &sim->sim;

    numStarts = startsGetNumStarts(&gs->ss);
    UT_ASSERT_MSG(numStarts >= 3,
                  "setup: the map must carry at least three starts, has %u",
                  (unsigned)numStarts);

    /* Before the attach: the chunk's top level writes its line as it runs. */
    shWatchConsole(sim, shNoteLine);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);
    shRead(got, sizeof(got));
    UT_ASSERT_MSG(strcmp(got, "run") == 0,
                  "the attach recorded '%s', expected one run of the chunk",
                  got);

    shSeat(sim, 0, "Tester");
    UT_ASSERT_MSG(gs->tanks[0] == NULL,
                  "setup: the seat has a tank before the round started");

    serverSimStartGame(sim);
    shRead(got, sizeof(got));
    UT_ASSERT_MSG(strcmp(got, "runrun") == 0,
                  "the round recorded '%s', expected the chunk run twice — "
                  "once at the attach and once for the round", got);

    UT_ASSERT_MSG(gs->tanks[0] != NULL, "the start built no tank for seat 0");
    landed = shTankStart(gs, 0);
    UT_ASSERT_MSG(landed == (int)(numStarts - 1),
                  "seat 0 opened the round nearest start %d, expected the %u "
                  "its own round's chunk named — start 1 is the answer the "
                  "state from before the round would have given",
                  landed, (unsigned)(numStarts - 1));

    shUnwatchConsole(sim);
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    shNoteReset();
    return 0;
}

/* ── The opening tanks are built under the round's rules ──────────── */

/* Well below the classic load, and inside tank_full_shells' 0..255 row. */
#define SH_SHELLS_SET 5

/* The seat is taken before the round starts, so the tank the assertion reads
 * is one the start built. A table applied after that build would leave it
 * carrying the classic load, which is what this case names. */
int run_scenario_host_opening_tank_under_rules(void) {
    static const char *const kMap = "scnhost_open_tank.map";
    static const char *const kLua =
        "scenario = {\n"
        "  name = \"Short Load\",\n"
        "  api = 1,\n"
        "  rules = { tank_full_shells = 5 },\n"
        "}\n";
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];

    UT_ASSERT_MSG(TANK_FULL_SHELLS != SH_SHELLS_SET,
                  "setup: the script's load is the classic one, so the "
                  "assertion below would pass either way");
    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    shSeat(sim, 0, "Tester");
    UT_ASSERT_MSG(sim->sim.tanks[0] == NULL,
                  "setup: the seat has a tank before the round started");

    serverSimStartGame(sim);
    UT_ASSERT_MSG(sim->sim.tanks[0] != NULL,
                  "the start built no tank for seat 0");
    UT_ASSERT_MSG(sim->sim.rules.tank_full_shells == SH_SHELLS_SET,
                  "the round's tank_full_shells is %d, expected the script's "
                  "%d", (int)sim->sim.rules.tank_full_shells, SH_SHELLS_SET);
    UT_ASSERT_MSG(tankGetShells(&sim->sim.tanks[0]) == SH_SHELLS_SET,
                  "the opening tank carries %u shells, expected the script's "
                  "%d — it was built before the table was applied",
                  (unsigned)tankGetShells(&sim->sim.tanks[0]), SH_SHELLS_SET);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── A boot that fails leaves a round to play ─────────────────────── */

/* The chunk raises as soon as a second seat is taken, and the second seat is
 * taken between two rounds — so the first round boots and plays by the
 * script, and the second round's boot does not. The boot now runs before
 * anything is placed, so what a failed one leaves behind has to be a round
 * that still starts: the state flips to running, the seat gets its tank, and
 * the scenario is simply not part of the round.
 *
 * And the table that round plays by is the classic one. The first round's
 * script set a short shell load; the second round has no script to set one,
 * so a tank still carrying the short load would be the round before it
 * lending this one its rules. */
int run_scenario_host_boot_failure_still_starts(void) {
    static const char *const kMap = "scnhost_boot_fail.map";
    char          lua[2048];
    char          body[1024];
    char          got[256];
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];

    shNoteReset();
    snprintf(body, sizeof(body),
             "scenario = { name = \"Breaks\", api = 1,\n"
             "             rules = { tank_full_shells = %d } }\n"
             "if game.num_players() > 1 then\n"
             "  error(\"this round is not loading\")\n"
             "end\n"
             "function on_setup() note(\"s\") end\n", SH_SHELLS_SET);
    shScript(lua, sizeof(lua), body);
    UT_ASSERT(shPut(kMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    shWatchConsole(sim, shNoteLine);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    shSeat(sim, 0, "Tester");

    /* The round the script does boot for, so the table the failed round is
       measured against is one a script really set. */
    serverSimStartGame(sim);
    shRead(got, sizeof(got));
    UT_ASSERT_MSG(strcmp(got, "s") == 0,
                  "the first round recorded '%s', expected 's': the round the "
                  "script boots for did not run its setup", got);
    UT_ASSERT_MSG(sim->sim.rules.tank_full_shells == SH_SHELLS_SET,
                  "the first round's tank_full_shells is %d, expected the "
                  "script's %d",
                  (int)sim->sim.rules.tank_full_shells, SH_SHELLS_SET);

    shNoteReset();
    /* The second seat is what the next boot trips on. */
    shSeat(sim, 1, "Other");

    serverSimStartGame(sim);

    UT_ASSERT_MSG(serverSimGetState(sim) == serverStateRunning,
                  "the sim is in state %d, expected running: a boot that "
                  "failed took the round with it",
                  (int)serverSimGetState(sim));
    UT_ASSERT_MSG(sim->sim.tanks[0] != NULL,
                  "the start built no tank for seat 0 after the boot failed");
    shRead(got, sizeof(got));
    UT_ASSERT_MSG(got[0] == '\0',
                  "the round recorded '%s': a scenario whose boot failed ran "
                  "its setup anyway", got);
    UT_ASSERT_MSG(scenarioHostLastError(h)[0] != '\0',
                  "the host reports no error, so the round above could be a "
                  "scenario round that simply wrote nothing");
    UT_ASSERT_MSG(sim->sim.rules.tank_full_shells == TANK_FULL_SHELLS,
                  "the failed round's tank_full_shells is %d, expected the "
                  "classic %d: it is still on the table the round before set",
                  (int)sim->sim.rules.tank_full_shells, TANK_FULL_SHELLS);
    UT_ASSERT_MSG(tankGetShells(&sim->sim.tanks[0]) == TANK_FULL_SHELLS,
                  "the failed round's tank carries %u shells, expected the "
                  "classic %d",
                  (unsigned)tankGetShells(&sim->sim.tanks[0]),
                  TANK_FULL_SHELLS);

    shUnwatchConsole(sim);
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    shNoteReset();
    return 0;
}

/* ── The round after the scenario goes ────────────────────────────── */

/* A scripted round, then the scenario detached and another round started:
 * the second round is an ordinary one and has to play by the classic table.
 * Detaching is what a plain map committed over a scripted one leaves behind
 * — the host follows the map and drops the scenario — and the round started
 * after it has no script to set a table of its own, so anything but the
 * classic numbers is the previous round's script still deciding how this one
 * plays. */
int run_scenario_host_round_after_scenario_is_classic(void) {
    static const char *const kMap = "scnhost_after_scn.map";
    static const char *const kLua =
        "scenario = {\n"
        "  name = \"Short Load\",\n"
        "  api = 1,\n"
        "  rules = { tank_full_shells = 5 },\n"
        "}\n";
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];

    UT_ASSERT_MSG(TANK_FULL_SHELLS != SH_SHELLS_SET,
                  "setup: the script's load is the classic one, so the "
                  "assertion below would pass either way");
    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    shSeat(sim, 0, "Tester");
    serverSimStartGame(sim);
    UT_ASSERT_MSG(sim->sim.rules.tank_full_shells == SH_SHELLS_SET,
                  "the scripted round's tank_full_shells is %d, expected the "
                  "script's %d",
                  (int)sim->sim.rules.tank_full_shells, SH_SHELLS_SET);

    scenarioHostDetach(h);
    h = NULL;

    serverSimStartGame(sim);
    UT_ASSERT_MSG(sim->sim.rules.tank_full_shells == TANK_FULL_SHELLS,
                  "the plain round's tank_full_shells is %d, expected the "
                  "classic %d: it inherited the scenario's table",
                  (int)sim->sim.rules.tank_full_shells, TANK_FULL_SHELLS);
    UT_ASSERT_MSG(sim->sim.tanks[0] != NULL,
                  "the plain round built no tank for seat 0");
    UT_ASSERT_MSG(tankGetShells(&sim->sim.tanks[0]) == TANK_FULL_SHELLS,
                  "the plain round's tank carries %u shells, expected the "
                  "classic %d",
                  (unsigned)tankGetShells(&sim->sim.tanks[0]),
                  TANK_FULL_SHELLS);

    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── The chooser's tag, and the switch ────────────────────────────── */

/* What the tag means is that picking this map here runs its script, so it
 * follows the switch: on, a map with a file beside it is scripted; off, no
 * map is, because the attach would refuse the file and the round would play
 * plain. A map with nothing beside it is never scripted either way. */
int run_scenario_host_tag_follows_switch(void) {
    static const char *const kMap   = "scnhost_tag.map";
    static const char *const kPlain = "scnhost_tag_plain.map";
    static const char *const kLua =
        "scenario = { name = \"Tagged\", api = 1 }\n";
    bool onScripted, onPlain, offScripted, offPlain;

    UT_ASSERT(shPut(kMap, kLua));
    shDrop(kPlain);              /* whatever an earlier run left beside it */

    onScripted  = scenarioHostMapHasScript(kMap);
    onPlain     = scenarioHostMapHasScript(kPlain);

    scenarioHostSetEnabled(false);
    offScripted = scenarioHostMapHasScript(kMap);
    offPlain    = scenarioHostMapHasScript(kPlain);

    /* Back before the first assert, so a failure leaves the switch where the
       rest of the process expects it. */
    scenarioHostSetEnabled(true);
    shDrop(kMap);

    UT_ASSERT_MSG(onScripted,
                  "a map with a script beside it read as plain with scripts "
                  "on");
    UT_ASSERT_MSG(!onPlain,
                  "a map with nothing beside it read as scripted");
    UT_ASSERT_MSG(!offScripted,
                  "a map read as scripted with scripts off, so the chooser "
                  "would tag a map this process will not run a script for");
    UT_ASSERT_MSG(!offPlain,
                  "a map with nothing beside it read as scripted with "
                  "scripts off");
    return 0;
}

/* ── 29. An op from the chunk's top level reaches the round ────────── */

/* The subscriber is registered at the attach and stays registered across a
 * round boundary, so an op the chunk's top level issues raises its event
 * into the host's queue straight away — before the round's hooks have even
 * been resolved. That event is the round's own: emptying the queue behind
 * the chunk would take it away before the first drain and the hook would
 * never be called for something the script itself did. */
int run_scenario_host_chunk_events_reach_hooks(void) {
    static const char *const kMap  = "scnhost_chunk_event.map";
    static const char *const kBody =
        "scenario = { name = \"Chunk\", api = 1 }\n"
        "game.set_base_owner(1, 0)\n"
        "function on_base_captured(n, o, w, s) note(\"c\") end\n";
    char              lua[1024];
    char              got[64];
    ServerSim        *sim;
    ScenarioHost     *h;
    ServerSimBaseInfo info;
    char              err[512];

    shNoteReset();
    shScript(lua, sizeof(lua), kBody);
    UT_ASSERT(shPut(kMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    shWatchConsole(sim, shNoteLine);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    serverSimStartGame(sim);

    /* The deal itself, so a hook that never runs below is read as the event
       being lost rather than as the op having been refused. */
    UT_ASSERT_MSG(serverSimGetBaseInfo(sim, 1, &info),
                  "the map has no base 1 for the chunk to deal");
    UT_ASSERT_MSG(info.owner == 0,
                  "base 1 reads owner %u after the start, expected seat 0: "
                  "the op the chunk's top level issued was refused",
                  (unsigned)info.owner);

    shRead(got, sizeof(got));
    UT_ASSERT_MSG(got[0] == '\0',
                  "the round start recorded '%s': a hook belongs to the "
                  "first drain, not to the start", got);

    serverSimTick(sim);
    shRead(got, sizeof(got));
    UT_ASSERT_MSG(strcmp(got, "c") == 0,
                  "the first tick recorded '%s', expected the one 'c': the "
                  "event the chunk's own op raised never reached the round's "
                  "hook", got);

    shUnwatchConsole(sim);
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    shNoteReset();
    return 0;
}

/* ── 30. A mod calling a row that decides the round ───────────────── */

/* The refusal is a raise and not an answer, so the script sees it the way it
 * sees a misspelled rule name: as an error with a line number on it. That is
 * what pcall here is for. It catches the raise and hands back the sentence,
 * which is both how the case reads the wording and the proof that the
 * wording arrives as an error at all: a row that answered nil would leave
 * pcall saying the call went fine.
 *
 * The second half is the same four calls from a file that said nothing about
 * its kind. Those calls may well fail for reasons of their own, on a seat
 * that is not playing or a clock the round does not keep, so what is asserted
 * there is the narrow thing: whatever they say, none of them says this. */
int run_scenario_host_mod_round_op_raises(void) {
    static const char *const kModMap = "scnhost_mod_ops.map";
    static const char *const kScnMap = "scnhost_scn_ops.map";
    /* One body, with the kind line written in by the case. Four calls, one
       per row the runtime holds a mod back from, each caught and recorded as
       the row's name, how it went, and what came of it. */
    static const char *const kBodyFmt =
        "scenario = { name = \"Row test\", api = 1%s }\n"
        "local function try(what, f)\n"
        "  local ok, e = pcall(f)\n"
        "  note(what .. \"=\" .. tostring(ok) .. \" [\" .. tostring(e)\n"
        "       .. \"] \")\n"
        "end\n"
        "function on_start()\n"
        "  try(\"end_round\", function() game.end_round() end)\n"
        "  try(\"set_game_time\", function() game.set_game_time(600) end)\n"
        "  try(\"add_game_time\", function() game.add_game_time(60) end)\n"
        "  try(\"score\", function() game.score(0, 1) end)\n"
        "end\n";
    static const char *const kOps[] = { "end_round", "set_game_time",
                                        "add_game_time", "score" };
    char          body[2048];
    char          lua[2048];
    char          got[4096];
    char          needle[128];
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];
    size_t        i;

    /* The mod: every one of the four raises, and says which row it was. */
    shNoteReset();
    snprintf(body, sizeof(body), kBodyFmt, ", kind = \"mod\"");
    shScript(lua, sizeof(lua), body);
    UT_ASSERT(shPut(kModMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);
    shWatchConsole(sim, shNoteLine);
    h = scenarioHostAttach(sim, kModMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the mod was refused: %s", err);

    serverSimStartGame(sim);
    serverSimTick(sim);
    shRead(got, sizeof(got));

    for (i = 0; i < sizeof(kOps) / sizeof(kOps[0]); i++) {
        /* The row's name and then false, which is the shape the record takes
           when pcall caught something. */
        snprintf(needle, sizeof(needle), "%s=false", kOps[i]);
        UT_ASSERT_MSG(strstr(got, needle) != NULL,
                      "game.%s did not raise for a mod; the round recorded "
                      "'%s'", kOps[i], got);
        snprintf(needle, sizeof(needle), "game.%s decides the round", kOps[i]);
        UT_ASSERT_MSG(strstr(got, needle) != NULL,
                      "the raise does not name game.%s as the row that "
                      "decides the round: '%s'", kOps[i], got);
    }
    UT_ASSERT_MSG(strstr(got, "this file is a mod") != NULL,
                  "the raise does not say what a mod is: '%s'", got);
    UT_ASSERT_MSG(strstr(got, "scenario.kind = \"scenario\"") != NULL,
                  "the raise does not give the one line to write to change "
                  "it: '%s'", got);

    shUnwatchConsole(sim);
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kModMap);

    /* And the same four from a file that did not say it is a mod. */
    shNoteReset();
    snprintf(body, sizeof(body), kBodyFmt, "");
    shScript(lua, sizeof(lua), body);
    UT_ASSERT(shPut(kScnMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);
    shWatchConsole(sim, shNoteLine);
    h = scenarioHostAttach(sim, kScnMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the scenario was refused: %s", err);

    serverSimStartGame(sim);
    serverSimTick(sim);
    shRead(got, sizeof(got));

    UT_ASSERT_MSG(strstr(got, "decides the round") == NULL,
                  "a file that said nothing about its kind was held back "
                  "from a row a scenario may call: '%s'", got);
    UT_ASSERT_MSG(strstr(got, "end_round=true") != NULL,
                  "game.end_round did not go through for a scenario: '%s'",
                  got);

    shUnwatchConsole(sim);
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kScnMap);
    shNoteReset();
    return 0;
}

/* ── 31. A mod that wrote down what only a scenario may ───────────── */

/* Both of these are on the page before anything runs, so both are refused as
 * the file loads rather than at the tick that would have reached them. A
 * trigger states the row it calls as text, and the game type is the one
 * choice between open, tournament and strict, which is the win condition
 * under another name.
 *
 * Refused and not quietly dropped: the author wrote the line meaning the
 * round to go a particular way, and a file that loaded with the line taken
 * out would play as neither what they wrote nor what they would have
 * written.
 *
 * The third part is the same trigger in a file that did not say it is a mod,
 * which loads, so what the refusal turns on is the kind and not the
 * trigger. */
int run_scenario_host_mod_load_refusals(void) {
    static const char *const kTrigMap = "scnhost_mod_trigger.map";
    static const char *const kGameMap = "scnhost_mod_game.map";
    static const char *const kOkMap   = "scnhost_scn_trigger.map";
    static const char *const kTrigFmt =
        "scenario = {\n"
        "  name = \"Timer\",\n"
        "  api = 1,%s\n"
        "  triggers = {\n"
        "    { when = \"on_tick\",\n"
        "      actions = { { \"log\", \"tick\" },\n"
        "                  { \"end_round\", \"over\" } } },\n"
        "  },\n"
        "}\n";
    static const char *const kGameLua =
        "scenario = { name = \"Typed\", api = 1, kind = \"mod\",\n"
        "             game = \"tournament\" }\n";
    char          lua[1024];
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];

    /* A mod whose declared action calls a row that ends the round. */
    snprintf(lua, sizeof(lua), kTrigFmt, " kind = \"mod\",");
    UT_ASSERT(shPut(kTrigMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);
    err[0] = '\0';
    h      = scenarioHostAttach(sim, kTrigMap, err, sizeof(err));
    UT_ASSERT_MSG(h == NULL,
                  "a mod declaring a round-ending action loaded anyway");
    UT_ASSERT_MSG(strstr(err, "triggers[0].actions[1]") != NULL,
                  "the refusal does not name the action: %s", err);
    UT_ASSERT_MSG(strstr(err, "end_round") != NULL,
                  "the refusal does not name the row: %s", err);
    UT_ASSERT_MSG(strstr(err, "scenario.kind = \"scenario\"") != NULL,
                  "the refusal does not give the one line to write to change "
                  "it: %s", err);
    serverSimDestroy(sim);
    shDrop(kTrigMap);

    /* A mod that names the game type. */
    UT_ASSERT(shPut(kGameMap, kGameLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);
    err[0] = '\0';
    h      = scenarioHostAttach(sim, kGameMap, err, sizeof(err));
    UT_ASSERT_MSG(h == NULL, "a mod naming the game type loaded anyway");
    UT_ASSERT_MSG(strstr(err, "tournament") != NULL,
                  "the refusal does not quote the type that was written: %s",
                  err);
    UT_ASSERT_MSG(strstr(err, "game type") != NULL,
                  "the refusal does not say what the line was: %s", err);
    serverSimDestroy(sim);
    shDrop(kGameMap);

    /* And the same trigger in a file that said nothing about its kind. */
    snprintf(lua, sizeof(lua), kTrigFmt, "");
    UT_ASSERT(shPut(kOkMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);
    h = scenarioHostAttach(sim, kOkMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL,
                  "a scenario was refused a round-ending action: %s", err);
    UT_ASSERT(scenarioHostManifest(h) != NULL);
    UT_ASSERT_MSG(scenarioHostManifest(h)->numTriggers == 1,
                  "%u triggers kept",
                  (unsigned)scenarioHostManifest(h)->numTriggers);
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kOkMap);
    return 0;
}

/* ── 32. The four things kind can say ─────────────────────────────── */

/* Two words, nothing at all, and something that is neither.
 *
 * Nothing at all is the case that matters most: every scenario written
 * before the key existed says nothing, and all of them have to go on loading
 * as what they have always been. A word that is neither is reported and read
 * as a scenario rather than refused, for the same reason. A file whose kind
 * the server cannot read is a file whose author meant something by it, and
 * reading it as the stricter of the two would stop a round that has been
 * running for a year. */
int run_scenario_host_kind_word(void) {
    static const char *const kQuietMap = "scnhost_kind_quiet.map";
    static const char *const kModMap   = "scnhost_kind_mod.map";
    static const char *const kOddMap   = "scnhost_kind_odd.map";
    static const char *const kNumMap   = "scnhost_kind_number.map";
    ServerSim              *sim;
    ScenarioHost           *h;
    const ScenarioManifest *m;
    char                    err[512];

    /* Nothing at all. */
    UT_ASSERT(shPut(kQuietMap, "scenario = { name = \"Quiet\", api = 1 }\n"));
    sim = shSim();
    UT_ASSERT(sim != NULL);
    h = scenarioHostAttach(sim, kQuietMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);
    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(m->kind == scnKindScenario,
                  "a file that said nothing read as kind %d, expected the "
                  "scenario it has always been", (int)m->kind);
    UT_ASSERT_MSG(!scnManifestKeepsWinCondition(m),
                  "a file that said nothing was held back from the win "
                  "condition");
    UT_ASSERT_MSG(strstr(scenarioHostLastError(h), "kind") == NULL,
                  "saying nothing was reported: '%s'",
                  scenarioHostLastError(h));
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kQuietMap);

    /* The other word. */
    UT_ASSERT(shPut(kModMap, "scenario = { name = \"Quiet\", api = 1, "
                             "kind = \"mod\" }\n"));
    sim = shSim();
    UT_ASSERT(sim != NULL);
    h = scenarioHostAttach(sim, kModMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the mod was refused: %s", err);
    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(m->kind == scnKindKeepsWinCondition,
                  "a mod read as kind %d", (int)m->kind);
    UT_ASSERT(scnManifestKeepsWinCondition(m));
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kModMap);

    /* A word that is neither: reported, and read as a scenario. */
    UT_ASSERT(shPut(kOddMap, "scenario = { name = \"Odd\", api = 1, "
                             "kind = \"banana\" }\n"));
    sim = shSim();
    UT_ASSERT(sim != NULL);
    h = scenarioHostAttach(sim, kOddMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "an unreadable kind cost the whole script: %s",
                  err);
    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(m->kind == scnKindScenario,
                  "a kind of 'banana' read as %d, expected a scenario",
                  (int)m->kind);
    UT_ASSERT_MSG(strstr(scenarioHostLastError(h), "banana") != NULL,
                  "the report does not quote what was written: '%s'",
                  scenarioHostLastError(h));
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kOddMap);

    /* And a kind that is not a word at all. */
    UT_ASSERT(shPut(kNumMap, "scenario = { name = \"Number\", api = 1, "
                             "kind = 7 }\n"));
    sim = shSim();
    UT_ASSERT(sim != NULL);
    h = scenarioHostAttach(sim, kNumMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL,
                  "a kind that is not a word cost the whole script: %s", err);
    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(m->kind == scnKindScenario,
                  "a kind of 7 read as %d, expected a scenario",
                  (int)m->kind);
    UT_ASSERT_MSG(strstr(scenarioHostLastError(h), "not a word") != NULL,
                  "the report does not say what was wrong with it: '%s'",
                  scenarioHostLastError(h));
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kNumMap);
    return 0;
}

/* ── 28. One script's globals are its own ─────────────────────────── */

/* The host gives each script on its list a table of its own to run in, so
 * two scripts in one state cannot meet each other's globals and neither of
 * them writes into the state's real globals.
 *
 * Driven straight at the load primitives rather than through an attach,
 * because a host loads one script until the list can be selected and this
 * has to be shown with two. A round's own load is the same calls in the same
 * order on the same kind of table, so what holds here holds there: scnEnvNew
 * for the table, scnRunChunk to run a chunk in it, and a read of that table
 * afterwards.
 *
 * With a longer list the case becomes the host's to make, and this one stays
 * as the statement of what the tables have to do. */
int run_scenario_host_script_env_is_its_own(void) {
    static const char *const kA =
        "scenario = { name = \"A\", api = 1 }\n"
        "mine = \"from A\"\n"
        "function on_start() end\n";
    static const char *const kB =
        "scenario = { name = \"B\", api = 1 }\n"
        "assert(mine == nil, \"B read the other script's global\")\n"
        "assert(rawget(_G, \"on_start\") == nil,\n"
        "       \"B read the other script's hook\")\n"
        "mine = \"from B\"\n";
    lua_State *L;
    char       err[512];
    int        a;
    int        b;

    L = scnNewVm();
    UT_ASSERT(L != NULL);

    a = scnEnvNew(L);
    b = scnEnvNew(L);
    UT_ASSERT_MSG(a != LUA_NOREF && b != LUA_NOREF, "no table for a script");
    UT_ASSERT_MSG(a != b, "both scripts were handed the same table");

    err[0] = '\0';
    UT_ASSERT_MSG(scnRunChunk(L, a, kA, strlen(kA), "@a.lua", err,
                              sizeof(err)),
                  "the first script would not load: %s", err);
    err[0] = '\0';
    UT_ASSERT_MSG(scnRunChunk(L, b, kB, strlen(kB), "@b.lua", err,
                              sizeof(err)),
                  "the second script would not load: %s", err);

    /* Each one's global is in its own table and says what that script
       wrote. */
    lua_rawgeti(L, LUA_REGISTRYINDEX, a);
    lua_getfield(L, -1, "mine");
    UT_ASSERT_MSG(lua_isstring(L, -1) &&
                      strcmp(lua_tostring(L, -1), "from A") == 0,
                  "the first script's own table does not hold its global");
    lua_pop(L, 2);

    lua_rawgeti(L, LUA_REGISTRYINDEX, b);
    lua_getfield(L, -1, "mine");
    UT_ASSERT_MSG(lua_isstring(L, -1) &&
                      strcmp(lua_tostring(L, -1), "from B") == 0,
                  "the second script's own table does not hold its global");
    lua_pop(L, 2);

    /* And the state's real globals hold none of it. */
    lua_getglobal(L, "mine");
    UT_ASSERT_MSG(lua_isnil(L, -1),
                  "a script's global reached the state's real globals");
    lua_pop(L, 1);
    lua_getglobal(L, "on_start");
    UT_ASSERT_MSG(lua_isnil(L, -1),
                  "a script's hook reached the state's real globals");
    lua_pop(L, 1);
    lua_getglobal(L, "scenario");
    UT_ASSERT_MSG(lua_isnil(L, -1),
                  "a script's table reached the state's real globals");
    lua_pop(L, 1);

    /* The sandbox is still reachable by name from inside each of them,
       which is what makes the table a set of globals rather than a box. */
    lua_rawgeti(L, LUA_REGISTRYINDEX, a);
    lua_getfield(L, -1, "tostring");
    UT_ASSERT_MSG(lua_isfunction(L, -1),
                  "the sandbox is not reachable from a script's own table");
    lua_pop(L, 2);

    luaL_unref(L, LUA_REGISTRYINDEX, a);
    luaL_unref(L, LUA_REGISTRYINDEX, b);
    scnCloseVm(L);
    return 0;
}

/* ── 29. The table read back is the one that chunk declared ───────── */

/* Two scripts in one state, each declaring a scenario table of its own. The
 * read of either has to answer what that chunk wrote and not what the chunk
 * after it wrote, which is why the read takes the script's own table rather
 * than the state's globals.
 *
 * The host's package check is what this protects. It holds the table a chunk
 * left behind against the container's, and a read that answered the last
 * chunk's table would hold the wrong one against it. */
int run_scenario_host_manifest_read_from_its_own_env(void) {
    static const char *const kA =
        "scenario = { name = \"First\", api = 1 }\n";
    static const char *const kB =
        "scenario = { name = \"Second\", api = 1 }\n";
    lua_State        *L;
    ScenarioManifest *ma;
    ScenarioManifest *mb;
    ScnParseReport    rep;
    char              err[512];
    int               a;
    int               b;

    ma = (ScenarioManifest *)calloc(1, sizeof(*ma));
    mb = (ScenarioManifest *)calloc(1, sizeof(*mb));
    UT_ASSERT(ma != NULL && mb != NULL);

    L = scnNewVm();
    UT_ASSERT(L != NULL);
    a = scnEnvNew(L);
    b = scnEnvNew(L);
    UT_ASSERT(a != LUA_NOREF && b != LUA_NOREF);

    rep.soft    = NULL;
    rep.softLen = 0;
    rep.sink    = NULL;

    err[0] = '\0';
    UT_ASSERT_MSG(scnRunChunk(L, a, kA, strlen(kA), "@a.lua", err,
                              sizeof(err)),
                  "the first script would not load: %s", err);
    err[0] = '\0';
    UT_ASSERT_MSG(scnRunChunk(L, b, kB, strlen(kB), "@b.lua", err,
                              sizeof(err)),
                  "the second script would not load: %s", err);

    /* Read in the other order, so a read answering whatever ran last would
       answer the wrong table for both of them. */
    err[0] = '\0';
    UT_ASSERT_MSG(scnReadManifest(L, b, mb, "b.lua", err, sizeof(err), &rep),
                  "the second script's table would not read: %s", err);
    err[0] = '\0';
    UT_ASSERT_MSG(scnReadManifest(L, a, ma, "a.lua", err, sizeof(err), &rep),
                  "the first script's table would not read: %s", err);

    UT_ASSERT_MSG(strcmp(ma->name, "First") == 0,
                  "the first script's table read back as '%s'", ma->name);
    UT_ASSERT_MSG(strcmp(mb->name, "Second") == 0,
                  "the second script's table read back as '%s'", mb->name);

    luaL_unref(L, LUA_REGISTRYINDEX, a);
    luaL_unref(L, LUA_REGISTRYINDEX, b);
    scnCloseVm(L);
    free(ma);
    free(mb);
    return 0;
}

/* ── 29a. The Workshop item a script's table names ────────────────── */

/* workshop_id and workshop_author read out of a script's own table as digit
 * strings, past 2^53 without losing a digit, the way the JSON reader reads
 * them out of manifest.json. A Lua number there is reported and read as 0,
 * since it is a double by the time the read sees it. And a package's ids
 * pushed as the scenario global come back out of a script that assigns no
 * table of its own. */
int run_scenario_host_manifest_reads_workshop(void) {
    static const char *const kStrings =
        "scenario = { name = \"Published\", api = 1,\n"
        "  workshop_id = \"76561198000000001\",\n"
        "  workshop_author = \"76561198000000123\" }\n";
    static const char *const kNumber =
        "scenario = { name = \"Published\", api = 1,\n"
        "  workshop_id = 76561198000000001 }\n";
    static const char *const kNothing = "local unused = 1\n";
    lua_State        *L;
    ScenarioManifest *m;
    ScenarioManifest *pushed;
    ScnParseReport    rep;
    char              err[512];
    char              soft[512];
    int               a;
    int               b;
    int               c;

    m      = (ScenarioManifest *)calloc(1, sizeof(*m));
    pushed = (ScenarioManifest *)calloc(1, sizeof(*pushed));
    UT_ASSERT(m != NULL && pushed != NULL);

    L = scnNewVm();
    UT_ASSERT(L != NULL);
    a = scnEnvNew(L);
    b = scnEnvNew(L);
    c = scnEnvNew(L);
    UT_ASSERT(a != LUA_NOREF && b != LUA_NOREF && c != LUA_NOREF);

    soft[0]     = '\0';
    rep.soft    = soft;
    rep.softLen = sizeof(soft);
    rep.sink    = NULL;

    err[0] = '\0';
    UT_ASSERT_MSG(scnRunChunk(L, a, kStrings, strlen(kStrings), "@a.lua", err,
                              sizeof(err)),
                  "the script would not load: %s", err);
    UT_ASSERT_MSG(scnReadManifest(L, a, m, "a.lua", err, sizeof(err), &rep),
                  "the table would not read: %s", err);
    UT_ASSERT_MSG(m->workshopId == 76561198000000001ULL,
                  "workshop_id read as %llu",
                  (unsigned long long)m->workshopId);
    UT_ASSERT_MSG(m->workshopAuthor == 76561198000000123ULL,
                  "workshop_author read as %llu",
                  (unsigned long long)m->workshopAuthor);
    UT_ASSERT_MSG(soft[0] == '\0', "the strings were reported: %s", soft);

    err[0] = '\0';
    UT_ASSERT_MSG(scnRunChunk(L, b, kNumber, strlen(kNumber), "@b.lua", err,
                              sizeof(err)),
                  "the script would not load: %s", err);
    UT_ASSERT_MSG(scnReadManifest(L, b, m, "b.lua", err, sizeof(err), &rep),
                  "the table would not read: %s", err);
    UT_ASSERT_MSG(m->workshopId == 0, "a Lua number read as %llu",
                  (unsigned long long)m->workshopId);
    UT_ASSERT_MSG(strstr(soft, "workshop_id") != NULL,
                  "a Lua number was not reported: '%s'", soft);

    pushed->api            = 1;
    pushed->bound          = true;
    pushed->workshopId     = 76561198000000001ULL;
    pushed->workshopAuthor = 76561198000000123ULL;
    snprintf(pushed->name, sizeof(pushed->name), "Published");
    scnPushManifestGlobal(L, c, pushed);
    err[0] = '\0';
    UT_ASSERT_MSG(scnRunChunk(L, c, kNothing, strlen(kNothing), "@c.lua", err,
                              sizeof(err)),
                  "the script would not load: %s", err);
    UT_ASSERT_MSG(scnReadManifest(L, c, m, "c.lua", err, sizeof(err), &rep),
                  "the pushed table would not read: %s", err);
    UT_ASSERT_MSG(m->workshopId == pushed->workshopId &&
                      m->workshopAuthor == pushed->workshopAuthor,
                  "the pushed ids came back as %llu / %llu",
                  (unsigned long long)m->workshopId,
                  (unsigned long long)m->workshopAuthor);

    luaL_unref(L, LUA_REGISTRYINDEX, a);
    luaL_unref(L, LUA_REGISTRYINDEX, b);
    luaL_unref(L, LUA_REGISTRYINDEX, c);
    scnCloseVm(L);
    free(m);
    free(pushed);
    return 0;
}

/* ── 30. The error count belongs to the script ────────────────────── */

/* Errors in a row are counted against the script that raised them rather
 * than against the round, so one script's successes cannot put another's
 * failures back to zero and a script failing every call it makes cannot sit
 * below the limit for ever.
 *
 * With a list of one there is one count to read and the case walks the list
 * to read it. A longer list adds a second script that raises while this one
 * returns, and the walk is already written for it. What the case pins today
 * is that the count is on the script and not on the host: every entry a
 * round loads opens with a count of its own at zero, the count rises with
 * that script's own errors and is cleared by that script's own success. */
int run_scenario_host_errors_counted_per_script(void) {
    static const char *const kMap = "scnhost_per_script_errors.map";
    static const char *const kLua =
        "scenario = { name = \"Counts\", api = 1 }\n"
        "fail = true\n"
        "function allow_extra_teams()\n"
        "  if fail then error(\"boom\") end\n"
        "  return true\n"
        "end\n"
        "function on_start() fail = false end\n";
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];
    int           i;
    int           n;

    UT_ASSERT(shPut(kMap, kLua));
    sim = shSim();
    UT_ASSERT(sim != NULL);
    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    n = scenarioHostScriptCount(h);
    UT_ASSERT_MSG(n == 1, "the attach loaded %d scripts, expected one", n);

    serverSimStartGame(sim);
    n = scenarioHostScriptCount(h);
    UT_ASSERT_MSG(n >= 1, "the round loaded no script");
    for (i = 0; i < n; i++) {
        unsigned errors   = 1;
        bool     disabled = true;
        UT_ASSERT_MSG(scenarioHostScriptErrors(h, i, &errors, &disabled),
                      "script %d of %d has no count of its own", i, n);
        UT_ASSERT_MSG(errors == 0,
                      "script %d opened the round on %u errors", i, errors);
        UT_ASSERT_MSG(!disabled, "script %d opened the round switched off", i);
    }

    /* A slot past the end of the list has no count to read, which is what
       keeps a walk of it honest. */
    UT_ASSERT_MSG(!scenarioHostScriptErrors(h, n, NULL, NULL),
                  "a slot past the end of the list answered a count");

    /* Three raises from the one script the round is playing, counted
       against that script. */
    for (i = 0; i < 3; i++) {
        UT_ASSERT_MSG(shAskExtraTeams(sim),
                      "a raising policy did not fall back to the classic "
                      "answer");
    }
    {
        unsigned errors   = 0;
        bool     disabled = true;
        UT_ASSERT(scenarioHostScriptErrors(h, 0, &errors, &disabled));
        UT_ASSERT_MSG(errors == 3,
                      "three raises left the script on %u errors", errors);
        UT_ASSERT_MSG(!disabled,
                      "three raises switched the script off, and the limit "
                      "is %d", SCN_ERROR_LIMIT);
    }

    /* And that script's own success is what clears that script's own count.
       The first running tick calls on_start, which stops the raising. */
    serverSimTick(sim);
    UT_ASSERT(shAskExtraTeams(sim));
    {
        unsigned errors = 1;
        UT_ASSERT(scenarioHostScriptErrors(h, 0, &errors, NULL));
        UT_ASSERT_MSG(errors == 0,
                      "the script answered and was left on %u errors",
                      errors);
    }

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── A rules table longer than one tick's allowance ───────────────── */

/* The host applies a script's rules table itself, at the round start, in a
 * call of its own rather than through the script's ops: a table of more rules
 * than a script may send in a tick still applies in full.
 *
 * Seventy rules, each at its classic value — the classic table stands, so no
 * value here can break a pair — except tank_death_ticks, which is moved so
 * that reading it back says the table was applied at all. The table's order
 * is Lua's hash order, so which rules come last is not something the case can
 * arrange; a refusal of the table is a console line, and there must be
 * none. */
#define SH_MANY_RULES 70

static int shRefusedLines;

static void shCountRefused(const char *msg) {
    if (strstr(msg, "refused") != NULL ||
        strstr(msg, "not applied") != NULL) {
        shRefusedLines++;
    }
}

int run_scenario_host_many_rules_all_applied(void) {
    static const char *const kMap = "scnhost_manyrules.map";
    static char              lua[8192];
    ServerSim              *sim;
    ScenarioHost           *h;
    const ScenarioManifest *m;
    char                    err[512];
    int                     death = simRulesRuleIndex("tank_death_ticks");
    size_t                  used;
    int                     i;

    UT_ASSERT_MSG(simRulesRuleCount() >= SH_MANY_RULES,
                  "only %d rules exist, fewer than the %d this case declares",
                  simRulesRuleCount(), SH_MANY_RULES);
    UT_ASSERT_MSG(death >= 0, "no rule is named tank_death_ticks");

    used = (size_t)snprintf(lua, sizeof(lua),
                            "scenario = {\n"
                            "  name = \"Many Rules\",\n"
                            "  api = 1,\n"
                            "  rules = {\n");
    for (i = 0; i < SH_MANY_RULES; i++) {
        double value = (i == death) ? (double)SH_DEATH_SET
                                    : simRulesClassicValue(i);
        used += (size_t)snprintf(lua + used, sizeof(lua) - used,
                                 "    %s = %.17g,\n", simRulesRuleName(i),
                                 value);
        UT_ASSERT_MSG(used < sizeof(lua), "the script outgrew its buffer");
    }
    if (death >= SH_MANY_RULES) {
        used += (size_t)snprintf(lua + used, sizeof(lua) - used,
                                 "    tank_death_ticks = %d,\n", SH_DEATH_SET);
    }
    used += (size_t)snprintf(lua + used, sizeof(lua) - used, "  },\n}\n");
    UT_ASSERT_MSG(used < sizeof(lua), "the script outgrew its buffer");

    UT_ASSERT(shPut(kMap, lua));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMap, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);
    m = scenarioHostManifest(h);
    UT_ASSERT(m != NULL);
    UT_ASSERT_MSG(m->numRules >= SH_MANY_RULES,
                  "the table read %u rules, expected at least %d",
                  (unsigned)m->numRules, SH_MANY_RULES);

    shRefusedLines = 0;
    shWatchConsole(sim, shCountRefused);
    serverSimStartGame(sim);
    shUnwatchConsole(sim);

    UT_ASSERT_MSG(shRefusedLines == 0,
                  "%d console lines said a rule was refused at the round "
                  "start; every one of the %u should have applied",
                  shRefusedLines, (unsigned)m->numRules);
    UT_ASSERT_MSG(sim->sim.rules.tank_death_ticks == SH_DEATH_SET,
                  "tank_death_ticks reads %ld after the start, expected the "
                  "table's %d — the table was not applied",
                  (long)sim->sim.rules.tank_death_ticks, SH_DEATH_SET);

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMap);
    return 0;
}

/* ── A rules table is applied whole or not at all ─────────────────── */

/* Two scripts, each starting a round of its own.
 *
 * The first raises pill_max_armour to 30 and pill_repair_amount to 20.
 * Against the classic table each of those breaks a pair alone — 20 is above
 * the classic cap of 15, and a cap of 30 is more than the classic load of 4
 * times a repair amount of 4 can mend — so whichever order Lua hands the
 * table over in, one rule at a time sets neither. Together they stand, and
 * the round plays with both.
 *
 * The second sets a cap of 10, which stands alone, beside a repair amount of
 * 20, which breaks the pair with it. The table fails, so the round plays the
 * classic cap as well as the classic repair amount, and the host's last
 * error says the table was not applied and names the pair. */
int run_scenario_host_rules_table_whole(void) {
    static const char *const kMapRaise = "scnhost_rules_whole.map";
    static const char *const kMapBreak = "scnhost_rules_broken.map";
    static const char *const kLuaRaise =
        "scenario = {\n"
        "  name = \"Hard Pills\",\n"
        "  api = 1,\n"
        "  rules = { pill_repair_amount = 20, pill_max_armour = 30 },\n"
        "}\n";
    static const char *const kLuaBreak =
        "scenario = {\n"
        "  name = \"Broken Pair\",\n"
        "  api = 1,\n"
        "  rules = { pill_max_armour = 10, pill_repair_amount = 20 },\n"
        "}\n";
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];
    int           cap    = simRulesRuleIndex("pill_max_armour");
    int           repair = simRulesRuleIndex("pill_repair_amount");
    double        classicCap;
    double        classicRepair;

    UT_ASSERT_MSG(cap >= 0, "no rule is named pill_max_armour");
    UT_ASSERT_MSG(repair >= 0, "no rule is named pill_repair_amount");
    classicCap    = simRulesClassicValue(cap);
    classicRepair = simRulesClassicValue(repair);
    UT_ASSERT_MSG(classicCap < 20.0,
                  "setup: the classic pill_max_armour is %g, so a repair "
                  "amount of 20 would not break the pair on its own",
                  classicCap);

    /* ── a table that stands only as a whole ── */
    UT_ASSERT(shPut(kMapRaise, kLuaRaise));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMapRaise, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    serverSimStartGame(sim);
    UT_ASSERT_MSG(sim->sim.rules.pill_max_armour == 30,
                  "pill_max_armour is %ld after the start, expected the "
                  "table's 30: %s", (long)sim->sim.rules.pill_max_armour,
                  scenarioHostLastError(h));
    UT_ASSERT_MSG(sim->sim.rules.pill_repair_amount == 20,
                  "pill_repair_amount is %ld after the start, expected the "
                  "table's 20: %s", (long)sim->sim.rules.pill_repair_amount,
                  scenarioHostLastError(h));
    UT_ASSERT_MSG(strstr(scenarioHostLastError(h), "not applied") == NULL,
                  "a table that stands was reported as not applied: %s",
                  scenarioHostLastError(h));

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMapRaise);

    /* ── a table that breaks a pair ── */
    UT_ASSERT(shPut(kMapBreak, kLuaBreak));
    sim = shSim();
    UT_ASSERT(sim != NULL);

    h = scenarioHostAttach(sim, kMapBreak, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);

    serverSimStartGame(sim);
    UT_ASSERT_MSG((double)sim->sim.rules.pill_max_armour == classicCap,
                  "pill_max_armour is %ld after the start, expected the "
                  "classic %g: half of a refused table landed",
                  (long)sim->sim.rules.pill_max_armour, classicCap);
    UT_ASSERT_MSG((double)sim->sim.rules.pill_repair_amount == classicRepair,
                  "pill_repair_amount is %ld after the start, expected the "
                  "classic %g", (long)sim->sim.rules.pill_repair_amount,
                  classicRepair);
    UT_ASSERT_MSG(strstr(scenarioHostLastError(h), "rules not applied") !=
                      NULL,
                  "the host's last error does not say the table was refused: "
                  "'%s'", scenarioHostLastError(h));
    UT_ASSERT_MSG(strstr(scenarioHostLastError(h), "pill_repair_amount") !=
                      NULL,
                  "the host's last error does not name the pair it broke: "
                  "'%s'", scenarioHostLastError(h));

    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shDrop(kMapBreak);
    return 0;
}

/* ── game.popup: only for the shipped tutorials ───────────────────── */

/* The script the popup cases run. It writes what type game.popup has at
 * its top level and in on_setup, and in on_setup whether a call to it is
 * the Lua error a nil value gives. */
static const char kShPopupBody[] =
    "scenario = { name = \"Popup\", api = 1 }\n"
    "note(\"top=\" .. type(game.popup) .. \";\")\n"
    "function on_setup()\n"
    "  note(\"setup=\" .. type(game.popup) .. \";\")\n"
    "  if game.popup == nil then\n"
    "    local ok, why = pcall(function() game.popup(\"hi\") end)\n"
    "    local isNil = not ok and\n"
    "                  string.find(tostring(why), \"nil value\", 1, true)\n"
    "    note(isNil and \"call=nil;\" or \"call=other;\")\n"
    "  end\n"
    "end\n";

/* One host on a fresh sim, attached by attach (a map or a mod), through
   one round start. What the script wrote is left in got. */
static int shPopupRun(ScenarioHost *(*attach)(ServerSim *sim, char *err,
                                              size_t errLen),
                      char *got, size_t gotLen) {
    ServerSim    *sim;
    ScenarioHost *h;
    char          err[512];

    shNoteReset();
    sim = shSim();
    UT_ASSERT(sim != NULL);
    shWatchConsole(sim, shNoteLine);
    h = attach(sim, err, sizeof(err));
    UT_ASSERT_MSG(h != NULL, "the script was refused: %s", err);
    serverSimStartGame(sim);
    serverSimTick(sim);
    shRead(got, gotLen);
    shUnwatchConsole(sim);
    scenarioHostDetach(h);
    serverSimDestroy(sim);
    shNoteReset();
    return 0;
}

#define SH_POPUP_MOD_FILE "popupmod.lua"

/* The paths the popup cases write to, all in the running test's own scratch
 * folder (utScratchPath), so two of these tests that run at once, or two
 * runs of one, do not write or remove each other's files. shPopupPaths
 * fills them at the start of each test:
 *   s_popTutRoot  the test's own data folder
 *   s_popTutDir   its maps/tutorials folder
 *   s_popTutMap   a map in that folder
 *   s_popMap      a map outside any tutorials folder
 *   s_popOtherRoot, s_popOtherDir  a second folder with a maps/tutorials
 *                 folder, outside the data folder */
#define SH_POPUP_TUT_LEAF   "popup_tut"
#define SH_POPUP_OTHER_LEAF "popup_other"
static char s_popTutRoot[700];
static char s_popTutDir[760];
static char s_popTutMap[800];
static char s_popMap[760];
static char s_popOtherRoot[700];
static char s_popOtherDir[760];

static bool shPopupPaths(void) {
    if (!utScratchPath(s_popTutRoot, sizeof(s_popTutRoot),
                       SH_POPUP_TUT_LEAF) ||
        !utScratchPath(s_popOtherRoot, sizeof(s_popOtherRoot),
                       SH_POPUP_OTHER_LEAF) ||
        !utScratchPath(s_popMap, sizeof(s_popMap), "scnhost_popup.map")) {
        return false;
    }
    snprintf(s_popTutDir, sizeof(s_popTutDir), "%s/maps/tutorials",
             s_popTutRoot);
    snprintf(s_popTutMap, sizeof(s_popTutMap), "%s/Popup.map", s_popTutDir);
    snprintf(s_popOtherDir, sizeof(s_popOtherDir), "%s/maps/tutorials",
             s_popOtherRoot);
    return true;
}

/* Remove a root's maps/tutorials folder, its maps folder and the root. */
static void shPopupRootDrop(const char *root) {
    char p[800];
    snprintf(p, sizeof(p), "%s/maps/tutorials", root);
    (void)SDL_RemovePath(p);
    snprintf(p, sizeof(p), "%s/maps", root);
    (void)SDL_RemovePath(p);
    (void)SDL_RemovePath(root);
}

static ScenarioHost *shPopupAttachMap(ServerSim *sim, char *err,
                                      size_t errLen) {
    return scenarioHostAttach(sim, s_popMap, err, errLen);
}

static ScenarioHost *shPopupAttachTutorial(ServerSim *sim, char *err,
                                           size_t errLen) {
    return scenarioHostAttach(sim, s_popTutMap, err, errLen);
}

/* A mod whose file sits in a maps/tutorials folder: a mod is never a
   tutorial, wherever it is. */
static ScenarioHost *shPopupAttachMod(ServerSim *sim, char *err,
                                      size_t errLen) {
    return scenarioHostAttachMod(sim, s_popTutDir, SH_POPUP_MOD_FILE,
                                 err, errLen);
}

/* The folders the tutorial cases write into, made and taken away. */
static bool shPopupDirsMake(void) {
    shPopupRootDrop(s_popTutRoot);
    return SDL_CreateDirectory(s_popTutDir);
}

static void shPopupDirsDrop(void) {
    shPopupRootDrop(s_popTutRoot);
}

/* A map's script outside the shipped tutorials folder, a map's script in a
 * maps/tutorials folder that is not under the data folder, and a mod, with
 * TUTORIAL_MAPS_SCRIPT_POPUPS 0: game.popup is nil at the top level and in a
 * hook, and a call is the Lua error for a nil value. */
int run_scenario_host_popup_nil_outside_tutorials(void) {
    char lua[2048];
    char got[512];
    char path[512];
    int  rc;

    UT_ASSERT(TUTORIAL_MAPS_SCRIPT_POPUPS == 0);
    UT_ASSERT(shPopupPaths());
    shScript(lua, sizeof(lua), kShPopupBody);

    /* Another map's own script. */
    UT_ASSERT(shPut(s_popMap, lua));
    rc = shPopupRun(shPopupAttachMap, got, sizeof(got));
    shDrop(s_popMap);
    if (rc != 0) return rc;
    UT_ASSERT_MSG(strstr(got, "top=nil;") != NULL &&
                      strstr(got, "setup=nil;") != NULL &&
                      strstr(got, "call=nil;") != NULL &&
                      strstr(got, "function") == NULL,
                  "a map script outside the tutorials wrote '%s', expected "
                  "game.popup to be nil", got);

    /* A map's script in a maps/tutorials folder of its own, with the data
     * folder left at the default: the folder's names are not enough. */
    UT_ASSERT(shPopupDirsMake());
    UT_ASSERT(shPut(s_popTutMap, lua));
    scenarioHostSetDataRoot(NULL);
    rc = shPopupRun(shPopupAttachTutorial, got, sizeof(got));
    shDrop(s_popTutMap);
    shPopupDirsDrop();
    if (rc != 0) return rc;
    UT_ASSERT_MSG(strstr(got, "top=nil;") != NULL &&
                      strstr(got, "setup=nil;") != NULL &&
                      strstr(got, "call=nil;") != NULL &&
                      strstr(got, "function") == NULL,
                  "a map script in a maps/tutorials folder outside the data "
                  "folder wrote '%s', expected game.popup to be nil", got);

    /* A mod, at a path that passes for a tutorial's: the data folder is the
     * test's own folder. Only a mod with
     * bound = false can be played over another map, so the mod's first line
     * says so. The rest of the script is the same. */
    {
        char body[1024];
        snprintf(body, sizeof(body),
                 "scenario = { name = \"Popup\", api = 1, bound = false }\n%s",
                 strchr(kShPopupBody, '\n') + 1);
        shScript(lua, sizeof(lua), body);
    }
    UT_ASSERT(shPopupDirsMake());
    snprintf(path, sizeof(path), "%s/%s", s_popTutDir, SH_POPUP_MOD_FILE);
    {
        FILE *f = fopen(path, "wb");
        UT_ASSERT(f != NULL);
        fputs(lua, f);
        fclose(f);
    }
    scenarioHostSetDataRoot(s_popTutRoot);
    rc = shPopupRun(shPopupAttachMod, got, sizeof(got));
    scenarioHostSetDataRoot(NULL);
    remove(path);
    shPopupDirsDrop();
    if (rc != 0) return rc;
    UT_ASSERT_MSG(strstr(got, "top=nil;") != NULL &&
                      strstr(got, "setup=nil;") != NULL &&
                      strstr(got, "call=nil;") != NULL &&
                      strstr(got, "function") == NULL,
                  "a mod wrote '%s', expected game.popup to be nil", got);
    return 0;
}

/* A map's own script directly in <data folder>/maps/tutorials, as a shipped
 * tutorial is: game.popup is there at the top level and in a hook. The data
 * folder is the test's own folder here (scenarioHostSetDataRoot). */
int run_scenario_host_popup_in_tutorial(void) {
    char lua[2048];
    char got[512];
    int  rc;

    UT_ASSERT(shPopupPaths());
    shScript(lua, sizeof(lua), kShPopupBody);
    UT_ASSERT(shPopupDirsMake());
    UT_ASSERT(shPut(s_popTutMap, lua));
    scenarioHostSetDataRoot(s_popTutRoot);
    rc = shPopupRun(shPopupAttachTutorial, got, sizeof(got));
    scenarioHostSetDataRoot(NULL);
    shDrop(s_popTutMap);
    shPopupDirsDrop();
    if (rc != 0) return rc;
    UT_ASSERT_MSG(strstr(got, "top=function;") != NULL &&
                      strstr(got, "setup=function;") != NULL &&
                      strstr(got, "nil") == NULL,
                  "a tutorial's script wrote '%s', expected game.popup to be "
                  "a function", got);
    return 0;
}

/* -validate reads the same rule: the stub game table has no popup outside
 * the shipped tutorials folder, and a popup trigger action there is an
 * issue. In a tutorial's script both are fine. The data folder is "data" in
 * the working directory here, so the test does not depend on where the
 * program is; a maps/tutorials folder under another folder is outside. */
int run_scenario_validate_popup_tutorial_only(void) {
    static const char kOther[] =
        "scenario = { api = 1, triggers = {\n"
        "  { when = \"on_start\", actions = { { \"popup\", \"hi\" } } },\n"
        "} }\n"
        "if game.popup ~= nil then error(\"popup is here\") end\n";
    static const char kTut[] =
        "scenario = { api = 1, triggers = {\n"
        "  { when = \"on_start\", actions = { { \"popup\", \"hi\" } } },\n"
        "} }\n"
        "if game.popup == nil then error(\"popup is not here\") end\n";
    ScnValidateResult *r;
    uint16_t           i;
    bool               found = false;

    static const char *const kOutside[] = {
        "data/maps/Other.scenario.lua",
        "packs/data/maps/tutorials/Tut.scenario.lua",
        "data/maps/tutorials/sub/Tut.scenario.lua",
    };
    size_t k;

    r = (ScnValidateResult *)calloc(1, sizeof(*r));
    UT_ASSERT(r != NULL);
    scenarioHostSetDataRoot("data");

    for (k = 0; k < sizeof(kOutside) / sizeof(kOutside[0]); k++) {
        bool ran;

        found = false;
        (void)scenarioValidateSource(NULL, kOther, strlen(kOther),
                                     kOutside[k], NULL, r);
        ran = r->haveManifest;
        for (i = 0; i < r->count; i++) {
            if (strcmp(r->issues[i].key, "triggers[0].actions[0]") == 0 &&
                strstr(r->issues[i].message, "built-in tutorial") != NULL) {
                found = true;
            }
        }
        if (!ran || !found) {
            scenarioHostSetDataRoot(NULL);
            free(r);
        }
        UT_ASSERT_MSG(ran, "%s did not run: game.popup was on the stub "
                      "table", kOutside[k]);
        UT_ASSERT_MSG(found, "the popup action in %s was not reported",
                      kOutside[k]);
    }

    (void)scenarioValidateSource(NULL, kTut, strlen(kTut),
                                 "data/maps/tutorials/Tut.scenario.lua", NULL,
                                 r);
    scenarioHostSetDataRoot(NULL);
    UT_ASSERT_MSG(r->haveManifest, "the tutorial script did not run: "
                  "game.popup was missing from the stub table");
    for (i = 0; i < r->count; i++) {
        UT_ASSERT_MSG(strcmp(r->issues[i].key, "triggers[0].actions[0]") != 0,
                      "the tutorial's popup action was reported: %s",
                      r->issues[i].message);
    }
    free(r);
    return 0;
}

/* The disk half of the shipped-tutorial test,
 * scenarioHostScriptIsShippedTutorial: a script directly in
 * <data folder>/maps/tutorials, with both paths made full and canonical, so
 * "." and "..", either slash and (where the file system ignores it) the case
 * make no difference, and the same folder names anywhere else do not pass. */
int run_scenario_host_shipped_tutorial_rooted(void) {
    char              kIn[900], p[1000], upper[1000], rootSlash[720];
    char              longRoot[1100];
    bool              ok  = true;
    const char       *why = "";
    char             *cwd;
    size_t            n;

    UT_ASSERT(shPopupPaths());
    snprintf(kIn, sizeof(kIn), "%s/Popup.scenario.lua", s_popTutDir);
    UT_ASSERT(shPopupDirsMake());
    shPopupRootDrop(s_popOtherRoot);
    if (!SDL_CreateDirectory(s_popOtherDir)) {
        shPopupDirsDrop();
        UT_ASSERT_MSG(false, "could not make %s", s_popOtherDir);
    }
    scenarioHostSetDataRoot(s_popTutRoot);

#define SH_ROOTED(cond, text) \
    do { if (ok && !(cond)) { ok = false; why = (text); } } while (0)
    /* In the folder, whether or not the file is there yet. */
    SH_ROOTED(scenarioHostScriptIsShippedTutorial(kIn), "the plain path");
    snprintf(p, sizeof(p), "%s/maps/../maps/./tutorials/x.lua", s_popTutRoot);
    SH_ROOTED(scenarioHostScriptIsShippedTutorial(p),
              "the path with . and ..");
    snprintf(p, sizeof(p), "%s\\maps\\tutorials\\x.lua", s_popTutRoot);
    SH_ROOTED(scenarioHostScriptIsShippedTutorial(p),
              "the path with back slashes");
    /* The same folder named from the working directory, when the scratch
     * folder is below it (it is when ctest runs the test). */
    cwd = SDL_GetCurrentDirectory();
    n = cwd != NULL ? strlen(cwd) : 0;
    while (n > 0 && (cwd[n - 1] == '/' || cwd[n - 1] == '\\')) n--;
    if (n > 0 && strncmp(s_popTutRoot, cwd, n) == 0 &&
        s_popTutRoot[n] == '/') {
        snprintf(p, sizeof(p), "./%s/maps/tutorials/x.lua",
                 s_popTutRoot + n + 1);
        SH_ROOTED(scenarioHostScriptIsShippedTutorial(p),
                  "the path from the working directory");
    }
    SDL_free(cwd);
#if defined(_WIN32) || defined(__APPLE__)
    /* The test's folder and the two below it in another case. */
    snprintf(upper, sizeof(upper), "%s/MAPS/Tutorials/x.lua", s_popTutRoot);
    {
        char *leaf = strstr(upper, SH_POPUP_TUT_LEAF "/MAPS/");
        size_t k;
        for (k = 0; leaf != NULL && k < sizeof(SH_POPUP_TUT_LEAF) - 1; k++) {
            leaf[k] = (char)SDL_toupper((unsigned char)leaf[k]);
        }
    }
    SH_ROOTED(scenarioHostScriptIsShippedTutorial(upper),
              "the path in another case");
#endif
    /* Not in the folder. */
    SH_ROOTED(!scenarioHostScriptIsShippedTutorial(NULL), "NULL");
    SH_ROOTED(!scenarioHostScriptIsShippedTutorial(""), "an empty path");
    snprintf(p, sizeof(p), "%s/x.lua", s_popOtherDir);
    SH_ROOTED(!scenarioHostScriptIsShippedTutorial(p),
              "a maps/tutorials folder outside the data folder");
    snprintf(p, sizeof(p), "%s/../" SH_POPUP_OTHER_LEAF
             "/maps/tutorials/x.lua", s_popTutRoot);
    SH_ROOTED(!scenarioHostScriptIsShippedTutorial(p),
              "a .. out of the data folder");
    snprintf(p, sizeof(p), "%s/sub/x.lua", s_popTutDir);
    SH_ROOTED(!scenarioHostScriptIsShippedTutorial(p),
              "a folder below the tutorials folder");
    snprintf(p, sizeof(p), "%s/maps/x.lua", s_popTutRoot);
    SH_ROOTED(!scenarioHostScriptIsShippedTutorial(p),
              "the maps folder itself");
    SH_ROOTED(!scenarioHostScriptIsShippedTutorial("maps/tutorials/x.lua"),
              "a bare maps/tutorials path");

    /* A trailing slash on the data folder makes no difference. */
    snprintf(rootSlash, sizeof(rootSlash), "%s/", s_popTutRoot);
    scenarioHostSetDataRoot(rootSlash);
    SH_ROOTED(scenarioHostScriptIsShippedTutorial(kIn),
              "the data folder with a trailing slash");

    /* The default data folder is beside the program, not this folder. */
    scenarioHostSetDataRoot(NULL);
    SH_ROOTED(!scenarioHostScriptIsShippedTutorial(kIn),
              "the test's folder with the default data folder");

    /* A data folder too long to keep matches nothing. */
    memset(longRoot, 'a', sizeof(longRoot) - 1);
    longRoot[sizeof(longRoot) - 1] = '\0';
    scenarioHostSetDataRoot(longRoot);
    SH_ROOTED(!scenarioHostScriptIsShippedTutorial(kIn),
              "a data folder too long to keep");
#undef SH_ROOTED

    scenarioHostSetDataRoot(NULL);
    shPopupRootDrop(s_popOtherRoot);
    shPopupDirsDrop();
    UT_ASSERT_MSG(ok, "the shipped-tutorial test was wrong for %s", why);
    return 0;
}

/* The script the unsafe case runs. Under -allow-unsafe-scripts it has the
 * whole standard library, and tries every route to the call it has: its own
 * game table, the real globals through package.loaded._G, a chunk from
 * load() (which runs in the real globals), and every table in the registry
 * (each script's own globals among them), at the top level and in a hook. */
static const char kShPopupUnsafeBody[] =
    "scenario = { name = \"Popup\", api = 1 }\n"
    "local function routes(where)\n"
    "  local reg = \"none\"\n"
    "  for _, v in pairs(debug.getregistry()) do\n"
    "    if type(v) == \"table\" then\n"
    "      local g = rawget(v, \"game\")\n"
    "      if type(g) == \"table\" and rawget(g, \"popup\") ~= nil then\n"
    "        reg = \"found\"\n"
    "      end\n"
    "      if rawget(v, \"popup\") ~= nil then reg = \"found\" end\n"
    "    end\n"
    "  end\n"
    "  note(where .. \":env=\" .. type(game.popup) ..\n"
    "       \",pkg=\" .. type(package.loaded._G.game.popup) ..\n"
    "       \",load=\" .. type(load(\"return game.popup\")()) ..\n"
    "       \",reg=\" .. reg .. \";\")\n"
    "end\n"
    "routes(\"top\")\n"
    "function on_setup() routes(\"setup\") end\n";

/* Under -allow-unsafe-scripts, a map's script outside the shipped tutorials
 * finds game.popup nil on every route: the server takes the field off the
 * state's one real game table, not off a copy. A shipped tutorial on its own
 * keeps the call there. */
int run_scenario_host_popup_unsafe_unreachable(void) {
    char lua[4096];
    char got[512];
    int  rc;
    bool good;

    UT_ASSERT(shPopupPaths());
    shScript(lua, sizeof(lua), kShPopupUnsafeBody);
    scenarioHostSetUnsafeScripts(true);

    /* Another map's own script. */
    if (!shPut(s_popMap, lua)) {
        scenarioHostSetUnsafeScripts(false);
        UT_ASSERT_MSG(false, "could not write %s's script", s_popMap);
    }
    rc = shPopupRun(shPopupAttachMap, got, sizeof(got));
    shDrop(s_popMap);
    if (rc != 0) {
        scenarioHostSetUnsafeScripts(false);
        return rc;
    }
    good = strstr(got, "top:env=nil,pkg=nil,load=nil,reg=none;") != NULL &&
           strstr(got, "setup:env=nil,pkg=nil,load=nil,reg=none;") != NULL;
    if (!good) {
        scenarioHostSetUnsafeScripts(false);
    }
    UT_ASSERT_MSG(good, "a map script outside the tutorials under "
                  "-allow-unsafe-scripts wrote '%s', expected game.popup to "
                  "be nil on every route", got);

    /* A shipped tutorial's own script, on its own. */
    if (!shPopupDirsMake() || !shPut(s_popTutMap, lua)) {
        shPopupDirsDrop();
        scenarioHostSetUnsafeScripts(false);
        UT_ASSERT_MSG(false, "could not write the tutorial's script");
    }
    scenarioHostSetDataRoot(s_popTutRoot);
    rc = shPopupRun(shPopupAttachTutorial, got, sizeof(got));
    scenarioHostSetDataRoot(NULL);
    scenarioHostSetUnsafeScripts(false);
    shDrop(s_popTutMap);
    shPopupDirsDrop();
    if (rc != 0) return rc;
    UT_ASSERT_MSG(strstr(got, "top:env=function,pkg=function,"
                              "load=function") != NULL &&
                      strstr(got, "setup:env=function") != NULL,
                  "a tutorial's script under -allow-unsafe-scripts wrote "
                  "'%s', expected game.popup to be a function", got);
    return 0;
}
