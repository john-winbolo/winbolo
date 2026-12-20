/*
 * The guards on the Bot Host inside a client (bot_host_guard.c, the noCode
 * manifest flag and install check of brain_sync.c, and the limited capacity
 * question of brain_capacity_lua.c).
 *
 *   1. bot_host_official_no_files: a manifest with noCode keeps the flag
 *      through the wire, and an unknown flag bit is refused; a pack request
 *      that asks for no file and takes every file from the install puts the
 *      brain in place, and one that asks for any file does not; a host's
 *      install with a different brain does not match, so it offers 0 slots.
 *   2. bot_host_token_allow_list: cfg= and other tokens off the list are
 *      refused; the stock difficulty, mode and preset tokens pass, in an
 *      init arg and in an init table.
 *   3. bot_host_unculled_not_player: a bot that sees the whole map goes to
 *      a player's host only when that host said yes (BRAIN_PACK_CAP_
 *      FULL_MAP); a host that said no, or an older host, never gets one;
 *      it may go to a standalone host; an official-only host that sent no
 *      brain note needs the brain in place.
 *   4. bot_host_rec_upload_asked: a recording upload is taken only for a
 *      block the server asked that host for.
 *   5. bot_host_salt_limit: a connection gets few same-computer salts, and
 *      not two inside the gap.
 *   6. brain_capacity_throwing_index: a brain whose "brain" table throws
 *      from __index, or whose capacity() loops, gives the default and leaves
 *      the stack and the caller's hook as they were.
 *   7. bot_host_refused_takes_no_file: with the official-only option on,
 *      after a refused (debug-mode) list, an unasked chunk and pack piece
 *      are not taken: nothing reaches the stage or cache folder.
 *   8. brain_capacity_memory_limit: the capacity VM's memory limit stops a
 *      very large string.rep at once, only while armed, and gives the VM
 *      its own allocator back.
 *   9. bot_host_reset_limit: only the first few download resets of one
 *      list clear the requests taken; a new list starts the count again.
 *  10. bot_host_brain_name_opt: the server names a bot's brain by the folder
 *      that holds its init.lua, and the production copy in opt/ by its
 *      parent, so a bot that runs brains/GoalHunter/opt/init.lua is a
 *      GoalHunter bot to the Bot Hosts, not an "opt" one.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>

#include "bot_host_guard.h"
#include "control_event.h" /* BOT_HOST_BRAIN_NOTE_* */
#include "brain_capacity.h"
#include "brain_pack.h"
#include "brain_sync.h"
#include "scenario_table.h"
#include "transport_udp_server_internal.h" /* serverBotHostBrainName */
#include "test_harness.h"

static bool sec_write(const char *dir, const char *rel, const char *text) {
    char path[1024];
    SDL_snprintf(path, sizeof(path), "%s/%s", dir, rel);
    return brainSyncWriteFile(path, text, strlen(text));
}

static bool sec_fill_brain(const char *dir, const char *initText) {
    return sec_write(dir, "init.lua", initText) &&
           sec_write(dir, "lib/util.lua", "return { n = 1 }\n");
}

/* ================================================================
 * 1. Official mode: no files, and the install must match
 * ================================================================ */
int run_bot_host_official_no_files(void) {
    BrainSyncManifest m, d;
    char root[1024], serverDir[1024], installDir[1024];
    uint8_t bits[BRAIN_PACK_BITMAP_BYTES];
    uint8_t *blob;
    size_t len = 0;

    UT_ASSERT(utScratchPath(root, sizeof(root), "secinstall"));
    SDL_snprintf(installDir, sizeof(installDir), "%s/TestBrain", root);
    UT_ASSERT(utScratchPath(serverDir, sizeof(serverDir), "secserver"));
    UT_ASSERT(sec_fill_brain(serverDir, "print('server')\n"));
    UT_ASSERT(sec_fill_brain(installDir, "print('server')\n"));

    memset(&m, 0, sizeof(m));
    m.haveSha = true;
    m.noCode = true;
    UT_ASSERT(brainSyncCollectBrain(&m.brains[0], "TestBrain", serverDir,
                                    false, NULL));
    m.brainCount = 1;
    brainSyncComputeVersions(&m);

    /* The flag keeps through the wire, and is not part of the version. */
    blob = brainSyncManifestEncodeV2(&m, &len);
    UT_ASSERT(blob != NULL && len > 4);
    UT_ASSERT(brainSyncManifestDecode(blob, len, &d));
    UT_ASSERT(d.noCode);
    UT_ASSERT(!d.debugMode);
    UT_ASSERT(d.version == m.version);
    brainSyncFree(&d);
    /* An unknown flag bit is refused. */
    blob[3] |= 0x04u;
    UT_ASSERT(!brainSyncManifestDecode(blob, len, &d));
    free(blob);

    /* The same brain in the install: in place, nothing to send. */
    UT_ASSERT(brainSyncInstallMatches(root, &m.brains[0]));
    memset(bits, 0, sizeof(bits));
    UT_ASSERT(botHostPackReqAllInstall(bits, sizeof(bits),
                                       (uint16_t)m.brains[0].fileCount,
                                       (uint16_t)m.brains[0].fileCount));
    /* A request for any file, or a file from somewhere else, is not. */
    UT_ASSERT(!botHostPackReqAllInstall(bits, sizeof(bits),
                                        (uint16_t)m.brains[0].fileCount,
                                        (uint16_t)(m.brains[0].fileCount - 1)));
    brainPackBitSet(bits, 0);
    UT_ASSERT(!botHostPackReqAllInstall(bits, sizeof(bits),
                                        (uint16_t)m.brains[0].fileCount,
                                        (uint16_t)m.brains[0].fileCount));
    UT_ASSERT(!botHostPackReqAllInstall(NULL, 0, 0, 0));

    /* A different brain on the server: the install does not match. The
     * host then takes no file and offers 0 slots (bothost_main.c
     * syncInstallOnlyManifest and syncOffersNone). */
    UT_ASSERT(sec_write(serverDir, "init.lua", "print('changed')\n"));
    brainSyncFree(&m);
    memset(&m, 0, sizeof(m));
    m.haveSha = true;
    m.noCode = true;
    UT_ASSERT(brainSyncCollectBrain(&m.brains[0], "TestBrain", serverDir,
                                    false, NULL));
    m.brainCount = 1;
    brainSyncComputeVersions(&m);
    UT_ASSERT(!brainSyncInstallMatches(root, &m.brains[0]));
    /* No install folder at all: no match. */
    UT_ASSERT(!brainSyncInstallMatches(NULL, &m.brains[0]));
    brainSyncFree(&m);
    return 0;
}

/* ================================================================
 * 2. Init token allow-list
 * ================================================================ */
int run_bot_host_token_allow_list(void) {
    ScnTable t;

    /* Off the list. */
    UT_ASSERT(!botHostInitTokenAllowed("cfg=EXPAND_WATER_STEP=-5"));
    UT_ASSERT(!botHostInitTokenAllowed("cfg=FOCUS_SPIKE_STDERR_LOG=1"));
    UT_ASSERT(!botHostInitArgAllowed("difficulty=hard;cfg=X=1"));
    UT_ASSERT(!botHostInitArgAllowed("difficulty=hard,cfg=X=1"));
    UT_ASSERT(!botHostInitTokenAllowed("difficulty=../../x"));
    UT_ASSERT(!botHostInitTokenAllowed("difficulty=a_name_that_is_far_too_long_for_it"));
    UT_ASSERT(!botHostInitTokenAllowed("portfolio=1/2"));
    UT_ASSERT(!botHostInitTokenAllowed("portfolio=1/2/3/101"));
    UT_ASSERT(!botHostInitTokenAllowed("blitz=17"));
    UT_ASSERT(!botHostInitTokenAllowed("refuel=-1"));
    UT_ASSERT(!botHostInitTokenAllowed("refuel=11"));
    UT_ASSERT(!botHostInitTokenAllowed("peace=16"));
    UT_ASSERT(!botHostInitTokenAllowed("unknownword"));
    UT_ASSERT(!botHostInitTokenAllowed("script=evil"));

    /* On the list. */
    UT_ASSERT(botHostInitTokenAllowed(""));
    UT_ASSERT(botHostInitTokenAllowed("difficulty=hard"));
    UT_ASSERT(botHostInitTokenAllowed(" mode=turtle "));
    UT_ASSERT(botHostInitTokenAllowed("preset=keel"));
    UT_ASSERT(botHostInitTokenAllowed("portfolio=40/30/20/10"));
    UT_ASSERT(botHostInitTokenAllowed("blitz=default"));
    UT_ASSERT(botHostInitTokenAllowed("blitz=2/4"));
    UT_ASSERT(botHostInitTokenAllowed("blitzsuiciders=3"));
    UT_ASSERT(botHostInitTokenAllowed("refuel=2.5"));
    UT_ASSERT(botHostInitTokenAllowed("peace=1/3/7"));
    UT_ASSERT(botHostInitTokenAllowed("survivor"));
    UT_ASSERT(botHostInitTokenAllowed("noblitz"));
    UT_ASSERT(botHostInitArgAllowed(NULL));
    UT_ASSERT(botHostInitArgAllowed("difficulty=hard;mode=turtle,noblitz"));

    /* The same list for an init table. */
    scnTableClear(&t);
    UT_ASSERT(scnTableSet(&t, "difficulty", "medium"));
    UT_ASSERT(scnTableSet(&t, "survivor", "true"));
    UT_ASSERT(scnTableSet(&t, "horde", "false"));
    UT_ASSERT(botHostInitTableAllowed(&t));
    UT_ASSERT(botHostInitTableAllowed(NULL));
    UT_ASSERT(scnTableSet(&t, "cfg", "EXPAND_WATER_STEP=-5"));
    UT_ASSERT(!botHostInitTableAllowed(&t));
    scnTableClear(&t);
    UT_ASSERT(scnTableSet(&t, "survivor", "x"));
    UT_ASSERT(!botHostInitTableAllowed(&t));
    scnTableClear(&t);
    UT_ASSERT(scnTableSet(&t, "difficulty", "hard;cfg=X=1"));
    UT_ASSERT(!botHostInitTableAllowed(&t));

    /* A key that is not a plain name never passes, even with the value
     * "false". The brain would build cfg=SOME_CONSTANT=false from the
     * first, and cfg=SOME_CONSTANT=999 from the second. */
    scnTableClear(&t);
    UT_ASSERT(scnTableSet(&t, "cfg=SOME_CONSTANT", "false"));
    UT_ASSERT(!botHostInitTableAllowed(&t));
    scnTableClear(&t);
    UT_ASSERT(scnTableSet(&t, "cfg=SOME_CONSTANT=999;", "false"));
    UT_ASSERT(!botHostInitTableAllowed(&t));
    scnTableClear(&t);
    UT_ASSERT(scnTableSet(&t, "mode ", "turtle"));
    UT_ASSERT(!botHostInitTableAllowed(&t));
    /* A flag word written false is nothing, so it passes. Any other key
     * written false is checked as key=false: it passes only when that
     * token is on the list. The brain drops it either way. */
    scnTableClear(&t);
    UT_ASSERT(scnTableSet(&t, "horde", "false"));
    UT_ASSERT(scnTableSet(&t, "noblitz", "0"));
    UT_ASSERT(botHostInitTableAllowed(&t));
    scnTableClear(&t);
    UT_ASSERT(scnTableSet(&t, "difficulty", "false"));
    UT_ASSERT(botHostInitTableAllowed(&t));
    scnTableClear(&t);
    UT_ASSERT(scnTableSet(&t, "cfg", "false"));
    UT_ASSERT(!botHostInitTableAllowed(&t));
    scnTableClear(&t);
    UT_ASSERT(scnTableSet(&t, "blitz", "false"));
    UT_ASSERT(!botHostInitTableAllowed(&t));
    scnTableClear(&t);
    UT_ASSERT(scnTableSet(&t, "SOME_CONSTANT", "false"));
    UT_ASSERT(!botHostInitTableAllowed(&t));
    return 0;
}

/* ================================================================
 * 3. Unculled bots never on a player's host
 * ================================================================ */
int run_bot_host_unculled_not_player(void) {
    BotHostSeatFit f;

    memset(&f, 0, sizeof(f));
    f.brainInPlace = true;
    f.tokensAllowed = true;

    /* A player's host that did not say it takes full-map bots (it said
     * no, or it is an older host that sends no such bit): never. */
    f.playerHost = true;
    f.culled = false;
    f.officialOnly = false;
    f.fullMapOk = false;
    UT_ASSERT(!botHostSeatMayRunOn(&f));
    f.officialOnly = true;
    UT_ASSERT(!botHostSeatMayRunOn(&f));
    f.culled = true;
    UT_ASSERT(botHostSeatMayRunOn(&f));

    /* A player's host that said yes (BRAIN_PACK_CAP_FULL_MAP): it may
     * take a full-map bot, with the official-only rules still in place. */
    f.fullMapOk = true;
    f.culled = false;
    f.officialOnly = false;
    UT_ASSERT(botHostSeatMayRunOn(&f));
    f.officialOnly = true;
    UT_ASSERT(botHostSeatMayRunOn(&f));
    f.brainInPlace = false;
    UT_ASSERT(!botHostSeatMayRunOn(&f));
    f.brainInPlace = true;
    f.tokensAllowed = false;
    UT_ASSERT(!botHostSeatMayRunOn(&f));
    f.tokensAllowed = true;
    f.culled = true;
    UT_ASSERT(botHostSeatMayRunOn(&f));
    f.fullMapOk = false;
    /* Official only: the brain must be in place, the tokens on the list. */
    f.brainInPlace = false;
    UT_ASSERT(!botHostSeatMayRunOn(&f));
    f.brainInPlace = true;
    f.tokensAllowed = false;
    UT_ASSERT(!botHostSeatMayRunOn(&f));
    /* Custom code (the player said yes): the tokens are not checked. */
    f.officialOnly = false;
    UT_ASSERT(botHostSeatMayRunOn(&f));

    /* A standalone host may run an unculled bot and any token. */
    f.playerHost = false;
    f.culled = false;
    f.tokensAllowed = false;
    f.officialOnly = false;
    f.brainInPlace = false;
    UT_ASSERT(botHostSeatMayRunOn(&f));
    /* In official mode it still needs the brain in place. */
    f.officialOnly = true;
    UT_ASSERT(!botHostSeatMayRunOn(&f));
    f.brainInPlace = true;
    UT_ASSERT(botHostSeatMayRunOn(&f));
    UT_ASSERT(!botHostSeatMayRunOn(NULL));
    return 0;
}

/* ================================================================
 * 4. Uploads only for an asked block
 * ================================================================ */
int run_bot_host_rec_upload_asked(void) {
    static BotHostRecAsked a;
    char block[32];
    int i;

    botHostRecAskedInit(&a);
    UT_ASSERT(!botHostRecAskedHas(&a, "blk001", "hostA", "10.0.0.1", true));
    botHostRecAskedNote(&a, "blk001", "hostA", "10.0.0.1", true);
    UT_ASSERT(botHostRecAskedHas(&a, "blk001", "hostA", "10.0.0.1", true));
    /* Another block, another host, another address, or the other kind of
     * host: refused. */
    UT_ASSERT(!botHostRecAskedHas(&a, "blk002", "hostA", "10.0.0.1", true));
    UT_ASSERT(!botHostRecAskedHas(&a, "blk001", "hostB", "10.0.0.1", true));
    UT_ASSERT(!botHostRecAskedHas(&a, "blk001", "hostA", "10.0.0.2", true));
    UT_ASSERT(!botHostRecAskedHas(&a, "blk001", "hostA", "10.0.0.1", false));
    UT_ASSERT(!botHostRecAskedHas(&a, NULL, "hostA", "10.0.0.1", true));
    UT_ASSERT(!botHostRecAskedHas(&a, "blk001", "hostA", NULL, true));

    /* A host of another address that takes the name may not send the block,
     * and is told so as "not asked". */
    UT_ASSERT(botHostRecAskedUpload(&a, "blk001", "hostA", "10.0.0.2", true) ==
              BOT_HOST_REC_UPLOAD_NOT_ASKED);
    UT_ASSERT(botHostRecAskedUpload(&a, "blk001", "hostA", "10.0.0.1", true) ==
              BOT_HOST_REC_UPLOAD_OK);

    /* Merges are counted for an address and kind, whatever name the host
     * gives: after BOT_HOST_REC_MERGES_MAX of them the block is refused to
     * every name at that address. Another address has its own count. */
    botHostRecAskedNote(&a, "blk001", "hostB", "10.0.0.3", false);
    botHostRecAskedNote(&a, "blk001", "hostA2", "10.0.0.1", true);
    for (i = 0; i < BOT_HOST_REC_MERGES_MAX; i++) {
        UT_ASSERT(botHostRecAskedUpload(&a, "blk001", "hostA", "10.0.0.1",
                                        true) == BOT_HOST_REC_UPLOAD_OK);
        botHostRecAskedMergeStarted(&a, "blk001",
                                    (i % 2) == 0 ? "hostA" : "hostA2",
                                    "10.0.0.1", true);
    }
    UT_ASSERT(botHostRecAskedUpload(&a, "blk001", "hostA", "10.0.0.1", true) ==
              BOT_HOST_REC_UPLOAD_TOO_MANY);
    UT_ASSERT(botHostRecAskedUpload(&a, "blk001", "hostA2", "10.0.0.1", true) ==
              BOT_HOST_REC_UPLOAD_TOO_MANY);
    UT_ASSERT(botHostRecAskedUpload(&a, "blk001", "hostB", "10.0.0.3", false) ==
              BOT_HOST_REC_UPLOAD_OK);

    /* A host's files are merged only for the bots the server put on it
     * while the block was open. */
    UT_ASSERT(!botHostRecAskedPlaced(&a, "blk001", "hostB", "10.0.0.3", false,
                                     3, 7));
    UT_ASSERT(botHostRecAskedPlace(&a, "blk001", "hostB", "10.0.0.3", false,
                                   3, 7));
    UT_ASSERT(botHostRecAskedPlaced(&a, "blk001", "hostB", "10.0.0.3", false,
                                    3, 7));
    UT_ASSERT(!botHostRecAskedPlaced(&a, "blk001", "hostB", "10.0.0.3", false,
                                     3, 8));
    UT_ASSERT(!botHostRecAskedPlaced(&a, "blk001", "hostB", "10.0.0.3", false,
                                     4, 7));
    UT_ASSERT(!botHostRecAskedPlaced(&a, "blk001", "hostA", "10.0.0.1", true,
                                     3, 7));
    UT_ASSERT(!botHostRecAskedPlace(&a, "blk009", "hostB", "10.0.0.3", false,
                                    3, 7));

    /* One address may hold BOT_HOST_REC_NAMES_MAX names for one block:
     * more names do not push other hosts' entries out. */
    for (i = 0; i < BOT_HOST_REC_NAMES_MAX + 4; i++) {
        SDL_snprintf(block, sizeof(block), "name%02d", i);
        botHostRecAskedNote(&a, "blk002", block, "10.0.0.9", false);
    }
    UT_ASSERT(botHostRecAskedHas(&a, "blk002", "name00", "10.0.0.9", false));
    SDL_snprintf(block, sizeof(block), "name%02d", BOT_HOST_REC_NAMES_MAX);
    UT_ASSERT(!botHostRecAskedHas(&a, "blk002", block, "10.0.0.9", false));

    /* Old entries make room for new ones; the newest are kept. */
    for (i = 0; i < BOT_HOST_REC_ASKED_MAX + 10; i++) {
        SDL_snprintf(block, sizeof(block), "b%04d", i);
        botHostRecAskedNote(&a, block, "hostC", "10.0.0.4", false);
    }
    UT_ASSERT(botHostRecAskedHas(&a, block, "hostC", "10.0.0.4", false));
    UT_ASSERT(!botHostRecAskedHas(&a, "b0000", "hostC", "10.0.0.4", false));
    UT_ASSERT(!botHostRecAskedHas(&a, "blk001", "hostA", "10.0.0.1", true));
    return 0;
}

/* ================================================================
 * 5. Same-computer salt limit
 * ================================================================ */
int run_bot_host_salt_limit(void) {
    BotHostSaltLimit l;
    uint32_t t = 5000;
    int i, took = 0;

    botHostSaltLimitInit(&l);
    UT_ASSERT(botHostSaltLimitTake(&l, t));
    /* Too soon after the last. */
    UT_ASSERT(!botHostSaltLimitTake(&l, t + 10));
    UT_ASSERT(!botHostSaltLimitTake(&l, t + BOT_HOST_SALT_MIN_GAP_MS - 1));
    took = 1;
    for (i = 0; i < BOT_HOST_SALT_MAX_PER_CONN * 2; i++) {
        t += BOT_HOST_SALT_MIN_GAP_MS;
        if (botHostSaltLimitTake(&l, t)) took++;
    }
    UT_ASSERT_MSG(took == BOT_HOST_SALT_MAX_PER_CONN,
                  "took %d salts", took);
    /* A new connection starts again. */
    botHostSaltLimitInit(&l);
    UT_ASSERT(botHostSaltLimitTake(&l, t));
    UT_ASSERT(!botHostSaltLimitTake(NULL, t));
    return 0;
}

/* ================================================================
 * 9. bot_host_reset_limit
 * ================================================================ */

int run_bot_host_reset_limit(void) {
    BotHostResetLimit l;
    int i, cleared = 0;

    botHostResetLimitInit(&l);
    for (i = 0; i < BOT_HOST_RESET_MAX_PER_LIST * 3; i++) {
        bool clear = botHostResetLimitTake(&l);
        /* The first resets clear; every reset after them does not. */
        UT_ASSERT_MSG(clear == (i < BOT_HOST_RESET_MAX_PER_LIST),
                      "reset %d: clear %d", i, (int)clear);
        if (clear) cleared++;
    }
    UT_ASSERT_MSG(cleared == BOT_HOST_RESET_MAX_PER_LIST,
                  "cleared %d", cleared);
    UT_ASSERT(BOT_HOST_RESET_MAX_PER_LIST == 4);
    /* A new list starts the count again. */
    botHostResetLimitInit(&l);
    UT_ASSERT(botHostResetLimitTake(&l));
    UT_ASSERT(!botHostResetLimitTake(NULL));
    return 0;
}

/* ================================================================
 * 6. capacity() in a protected call with a time limit
 * ================================================================ */
static int s_otherHookRuns;
static void sec_other_hook(lua_State *L, lua_Debug *ar) {
    (void)L; (void)ar;
    s_otherHookRuns++;
}

/* Runs src, keeps its table as "brain", and asks for the answer. */
static int sec_capacity(const char *src, const char *name, unsigned budgetMs,
                        SDL_AtomicInt *abortFlag, bool *hookKept) {
    lua_State *L = luaL_newstate();
    int value = -100;

    if (L == NULL) return value;
    luaL_openlibs(L);
#ifdef WINBOLO_LUAJIT
    (void)luaL_dostring(L, "if jit and jit.off then jit.off() end\n");
#endif
    if (luaL_dostring(L, src) == 0) {
        lua_setglobal(L, "brain");
        lua_sethook(L, sec_other_hook, LUA_MASKCOUNT, 100000);
        value = brainCapacityResolveLuaEx(L, NULL, name, budgetMs, abortFlag);
        if (lua_gettop(L) != 0) value = -200;
        if (hookKept != NULL) {
            *hookKept = lua_gethook(L) == sec_other_hook &&
                        lua_gethookmask(L) == LUA_MASKCOUNT &&
                        lua_gethookcount(L) == 100000;
        }
    }
    lua_close(L);
    return value;
}

int run_brain_capacity_throwing_index(void) {
    BrainMachineInfo m;
    SDL_AtomicInt stop;
    int def;
    bool kept = false;
    Uint64 t0;

    brainCapacityClear();
    brainCapacitySetMachineFromTest("Ut CPU", 6, 6, 30000.0, 150000.0);
    brainCapacityGetMachine(&m);
    def = brainCapacityDefault(&m);

    /* An __index that throws: no crash, nothing kept, the stack as it was. */
    UT_ASSERT(sec_capacity(
        "return setmetatable({}, { __index = function() error('boom') end })",
        "secthrow", 500, NULL, &kept) == BRAIN_CAPACITY_UNKNOWN);
    UT_ASSERT(kept);

    /* An __index that never returns: stopped by the time limit. */
    t0 = SDL_GetTicks();
    UT_ASSERT(sec_capacity(
        "return setmetatable({}, { __index = function() while true do end end })",
        "secloopidx", 300, NULL, &kept) == BRAIN_CAPACITY_UNKNOWN);
    UT_ASSERT(kept);
    UT_ASSERT_MSG(SDL_GetTicks() - t0 < 5000, "took %u ms",
                  (unsigned)(SDL_GetTicks() - t0));

    /* A capacity() that never returns: stopped; the default. */
    t0 = SDL_GetTicks();
    UT_ASSERT(sec_capacity(
        "return { version = '1', capacity = function() while true do end end }",
        "secloopcap", 300, NULL, &kept) == def);
    UT_ASSERT(kept);
    UT_ASSERT(SDL_GetTicks() - t0 < 5000);

    /* The abort flag stops it at once, with no time limit. */
    SDL_SetAtomicInt(&stop, 1);
    t0 = SDL_GetTicks();
    UT_ASSERT(sec_capacity(
        "return { version = '1', capacity = function() while true do end end }",
        "secabort", 0, &stop, &kept) == def);
    UT_ASSERT(kept);
    UT_ASSERT(SDL_GetTicks() - t0 < 5000);

    /* A good brain still answers. */
    UT_ASSERT(sec_capacity(
        "return { version = 2, capacity = function(m) return 3 end }",
        "secgood", 500, NULL, &kept) == 3);
    UT_ASSERT(kept);
    brainCapacityClear();
    return 0;
}

/* ================================================================
 * 7. A refused list takes no brain file from the server
 * ================================================================ */

/* What the host does with one file a server sends (bothost_main.c
 * syncOnChunk and syncPackFile): take it only when botHostSyncTakesData
 * says so, check it against the list, and write it into the stage folder;
 * then move the stage into the cache (syncFinishIfDone). */
static void sec_host_takes(const BotHostSyncTake *t, int kind, uint32_t gen,
                           const char *cacheRoot, const BrainSyncBrain *br,
                           const char *data, size_t len) {
    char stage[1100], path[1400];
    if (!botHostSyncTakesData(t, kind, gen)) return;
    if (!brainSyncDataIs(&br->files[0], data, len)) return;
    if (!brainSyncStageDir(stage, sizeof(stage), cacheRoot, br->name,
                           br->version, 0)) {
        return;
    }
    SDL_snprintf(path, sizeof(path), "%s/%s", stage, br->files[0].path);
    if (!brainSyncWriteFile(path, data, len)) return;
    (void)brainSyncCommitStage(cacheRoot, br, 0, true, NULL);
}

static bool sec_dir_exists(const char *path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info) &&
           info.type == SDL_PATHTYPE_DIRECTORY;
}

int run_bot_host_refused_takes_no_file(void) {
    BrainSyncManifest m;
    BotHostSyncTake t;
    char serverDir[1024], cacheRoot[1024], brainDir[1200];
    const char *initText = "return { version = 'refused' }\n";
    const uint32_t gen = 7;

    UT_ASSERT(utScratchPath(serverDir, sizeof(serverDir), "refserver"));
    UT_ASSERT(utScratchPath(cacheRoot, sizeof(cacheRoot), "refcache"));
    UT_ASSERT(sec_write(serverDir, "init.lua", initText));

    /* A debug-mode v2 list: an official-only host refuses it. */
    memset(&m, 0, sizeof(m));
    m.haveSha = true;
    m.debugMode = true;
    UT_ASSERT(brainSyncCollectBrain(&m.brains[0], "RefBrain", serverDir,
                                    true, NULL));
    m.brainCount = 1;
    brainSyncComputeVersions(&m);
    UT_ASSERT(m.brains[0].fileCount == 1);
    UT_ASSERT(brainSyncDataIs(&m.brains[0].files[0], initText,
                              strlen(initText)));
    SDL_snprintf(brainDir, sizeof(brainDir), "%s/RefBrain", cacheRoot);

    /* The state syncInstallOnlyManifest leaves after the refused list,
     * with the option on. */
    memset(&t, 0, sizeof(t));
    t.officialOnly = true;
    t.installOnly = true;
    t.refused = true;
    t.haveManifest = true;
    t.ready = false;
    t.packMode = false;
    t.gen = gen;

    /* An unasked chunk and an unasked pack piece of that generation, with
     * bytes that pass the list's own check: nothing is written. */
    sec_host_takes(&t, BOT_HOST_SYNC_DATA_CHUNK, gen, cacheRoot,
                   &m.brains[0], initText, strlen(initText));
    sec_host_takes(&t, BOT_HOST_SYNC_DATA_PACK, gen, cacheRoot,
                   &m.brains[0], initText, strlen(initText));
    UT_ASSERT(!botHostSyncTakesData(&t, BOT_HOST_SYNC_DATA_CHUNK, gen));
    UT_ASSERT(!botHostSyncTakesData(&t, BOT_HOST_SYNC_DATA_PACK, gen));
    UT_ASSERT_MSG(!sec_dir_exists(brainDir),
                  "a file was written under %s", brainDir);

    /* Each part alone also says no. */
    t.refused = false;
    UT_ASSERT(!botHostSyncTakesData(&t, BOT_HOST_SYNC_DATA_CHUNK, gen));
    t.installOnly = false;   /* the option on: before any list */
    UT_ASSERT(!botHostSyncTakesData(&t, BOT_HOST_SYNC_DATA_CHUNK, gen));
    UT_ASSERT(!botHostSyncTakesData(&t, BOT_HOST_SYNC_DATA_PACK, gen));
    t.officialOnly = false;
    t.installOnly = true;    /* a noCode list (-bothost-code official) */
    UT_ASSERT(!botHostSyncTakesData(&t, BOT_HOST_SYNC_DATA_CHUNK, gen));
    t.installOnly = false;
    t.refused = true;
    UT_ASSERT(!botHostSyncTakesData(&t, BOT_HOST_SYNC_DATA_PACK, gen));
    sec_host_takes(&t, BOT_HOST_SYNC_DATA_CHUNK, gen, cacheRoot,
                   &m.brains[0], initText, strlen(initText));
    UT_ASSERT(!sec_dir_exists(brainDir));
    UT_ASSERT(!botHostSyncTakesData(NULL, BOT_HOST_SYNC_DATA_CHUNK, gen));

    /* The custom download it is there for: the option off, a list being
     * downloaded. Only its own generation, only until it is ready. */
    memset(&t, 0, sizeof(t));
    t.haveManifest = true;
    t.packMode = true;
    t.gen = gen;
    UT_ASSERT(botHostSyncTakesData(&t, BOT_HOST_SYNC_DATA_CHUNK, gen));
    UT_ASSERT(botHostSyncTakesData(&t, BOT_HOST_SYNC_DATA_PACK, gen));
    UT_ASSERT(!botHostSyncTakesData(&t, BOT_HOST_SYNC_DATA_CHUNK, gen + 1));
    UT_ASSERT(!botHostSyncTakesData(&t, 99, gen));
    t.packMode = false;
    UT_ASSERT(!botHostSyncTakesData(&t, BOT_HOST_SYNC_DATA_PACK, gen));
    t.ready = true;
    UT_ASSERT(!botHostSyncTakesData(&t, BOT_HOST_SYNC_DATA_CHUNK, gen));
    t.ready = false;
    /* And then the file does reach the cache, so the folder check above
     * looks at the right place. */
    sec_host_takes(&t, BOT_HOST_SYNC_DATA_CHUNK, gen, cacheRoot,
                   &m.brains[0], initText, strlen(initText));
    UT_ASSERT(sec_dir_exists(brainDir));
    brainSyncFree(&m);
    return 0;
}

/* ================================================================
 * 8. A memory limit on the capacity VM
 * ================================================================ */
int run_brain_capacity_memory_limit(void) {
    BrainCapacityMem mem;
    BrainMachineInfo mi;
    lua_State *L;
    lua_Alloc f0, f1;
    void *ud0 = NULL, *ud1 = NULL;
    int err, def;
    Uint64 t0;

    brainCapacityClear();
    brainCapacitySetMachineFromTest("Ut CPU", 6, 6, 30000.0, 150000.0);
    brainCapacityGetMachine(&mi);
    def = brainCapacityDefault(&mi);

    L = luaL_newstate();
    UT_ASSERT(L != NULL);
    luaL_openlibs(L);
    f0 = lua_getallocf(L, &ud0);
    brainCapacityMemLimitSet(L, &mem, (size_t)8 * 1024 * 1024);
    /* Not armed yet: the VM's own allocator. */
    f1 = lua_getallocf(L, &ud1);
    UT_ASSERT(f1 == f0 && ud1 == ud0);

    /* Armed: a small string is fine, a 64 MiB one fails at once. */
    brainCapacityMemArm(L, true);
    UT_ASSERT(luaL_loadstring(L, "local s = string.rep('x', 1000) "
                                 "return #s") == 0);
    err = lua_pcall(L, 0, 1, 0);
    UT_ASSERT(err == 0 && lua_tointeger(L, -1) == 1000);
    lua_pop(L, 1);
    UT_ASSERT(luaL_loadstring(L, "local s = string.rep('x', 64 * 1024 * "
                                 "1024) return #s") == 0);
    t0 = SDL_GetTicks();
    err = lua_pcall(L, 0, 1, 0);
    UT_ASSERT_MSG(err == LUA_ERRMEM, "pcall gave %d", err);
    UT_ASSERT(SDL_GetTicks() - t0 < 2000);
    lua_pop(L, 1);
    UT_ASSERT(mem.peak <= mem.limit);
    brainCapacityMemArm(L, false);
    /* Disarmed: the VM's own allocator again, and no limit. */
    f1 = lua_getallocf(L, &ud1);
    UT_ASSERT(f1 == f0 && ud1 == ud0);
    UT_ASSERT(luaL_dostring(L, "local s = string.rep('x', 16 * 1024 * 1024) "
                               "assert(#s == 16 * 1024 * 1024)") == 0);

    /* The capacity question arms it: a capacity() that asks for a very
     * large string gives the default, at once, and the stack is kept. */
    UT_ASSERT(luaL_dostring(L, "brain = { version = 'mem', capacity = "
                               "function() local s = string.rep('x', "
                               "1024 * 1024 * 1024) return #s end }") == 0);
    t0 = SDL_GetTicks();
    UT_ASSERT(brainCapacityResolveLuaEx(L, NULL, "secmem", 5000, NULL) == def);
    UT_ASSERT(SDL_GetTicks() - t0 < 4000);
    UT_ASSERT(lua_gettop(L) == 0);
    f1 = lua_getallocf(L, &ud1);
    UT_ASSERT(f1 == f0 && ud1 == ud0);
    lua_close(L);
    brainCapacityClear();
    return 0;
}

/* ================================================================
 * 10. The brain name of an opt/ path
 * ================================================================ */
int run_bot_host_brain_name_opt(void) {
    char n[64];

    serverBotHostBrainName("brains/GoalHunter/opt/init.lua", n, sizeof(n));
    UT_ASSERT_MSG(strcmp(n, "GoalHunter") == 0, "gave \"%s\"", n);
    serverBotHostBrainName("C:\\Games\\Brains\\GoalHunter\\opt\\init.lua", n,
                           sizeof(n));
    UT_ASSERT_MSG(strcmp(n, "GoalHunter") == 0, "gave \"%s\"", n);
    serverBotHostBrainName("Brains/GoalHunter/init.lua", n, sizeof(n));
    UT_ASSERT_MSG(strcmp(n, "GoalHunter") == 0, "gave \"%s\"", n);
    serverBotHostBrainName("idle.lua", n, sizeof(n));
    UT_ASSERT_MSG(strcmp(n, "idle") == 0, "gave \"%s\"", n);
    /* A brain folder that is itself called opt, with no parent, keeps it. */
    serverBotHostBrainName("opt/init.lua", n, sizeof(n));
    UT_ASSERT_MSG(strcmp(n, "opt") == 0, "gave \"%s\"", n);
    serverBotHostBrainName(NULL, n, sizeof(n));
    UT_ASSERT(n[0] == '\0');
    /* The same name the capacity cache keys answers under. */
    {
        char c[64];
        brainCapacityNameFromPath("brains/GoalHunter/opt/init.lua", c,
                                  sizeof(c));
        serverBotHostBrainName("brains/GoalHunter/opt/init.lua", n, sizeof(n));
        UT_ASSERT(strcmp(n, c) == 0);
    }
    return 0;
}

/* The address a bot connection may come from (serverBotSlotAddrAllowed).
 * With a -bothosts list set, the server's own child is not on the list:
 * its bot connections come from this computer and must still be taken, or
 * its seats wait for ever. A player's host is the same. Any other host's
 * bot connection must come from a listed address. */
int run_bot_host_child_bind_with_list(void) {
    static BotHostConn saved0, saved1, saved2;
    int savedCount = udpServer.botHostAllowCount;
    BotHostAllow savedFirst = udpServer.botHostAllow[0];
    BoloAddr loop, loopBot, lanPlayer, lanPlayerBot, listed, other;
    bool childOk, childOther, playerOk, playerOther, listedOk, otherOk;
    bool noSeatListed, noSeatOther, noListOther;

    (void)boloAddrParse("127.0.0.1", 40000, &loop);
    (void)boloAddrParse("127.0.0.1", 40001, &loopBot);
    (void)boloAddrParse("192.168.0.20", 41000, &lanPlayer);
    (void)boloAddrParse("192.168.0.20", 41001, &lanPlayerBot);
    (void)boloAddrParse("192.168.0.130", 42001, &listed);
    (void)boloAddrParse("192.168.0.99", 43001, &other);

    saved0 = udpServer.botHosts[0];
    saved1 = udpServer.botHosts[1];
    saved2 = udpServer.botHosts[2];
    memset(&udpServer.botHosts[0], 0, sizeof(udpServer.botHosts[0]));
    memset(&udpServer.botHosts[1], 0, sizeof(udpServer.botHosts[1]));
    memset(&udpServer.botHosts[2], 0, sizeof(udpServer.botHosts[2]));
    udpServer.botHosts[0].connected = true;       /* the server's child */
    udpServer.botHosts[0].localChild = true;
    udpServer.botHosts[0].addr = loop;
    udpServer.botHosts[1].connected = true;       /* a player's host */
    udpServer.botHosts[1].playerHost = true;
    udpServer.botHosts[1].addr = lanPlayer;
    udpServer.botHosts[2].connected = true;       /* a listed host */
    udpServer.botHosts[2].addr = listed;
    (void)inet_pton(AF_INET, "192.168.0.130", &udpServer.botHostAllow[0].ip);
    udpServer.botHostAllow[0].port = 0;
    udpServer.botHostAllowCount = 1;

    childOk = serverBotSlotAddrAllowed(0, &loopBot);
    childOther = serverBotSlotAddrAllowed(0, &other);
    playerOk = serverBotSlotAddrAllowed(1, &lanPlayerBot);
    playerOther = serverBotSlotAddrAllowed(1, &listed);
    listedOk = serverBotSlotAddrAllowed(2, &listed);
    otherOk = serverBotSlotAddrAllowed(2, &other);
    noSeatListed = serverBotSlotAddrAllowed(-1, &listed);
    noSeatOther = serverBotSlotAddrAllowed(-1, &loopBot);
    udpServer.botHostAllowCount = 0;
    noListOther = serverBotSlotAddrAllowed(2, &other);

    udpServer.botHosts[0] = saved0;
    udpServer.botHosts[1] = saved1;
    udpServer.botHosts[2] = saved2;
    udpServer.botHostAllow[0] = savedFirst;
    udpServer.botHostAllowCount = savedCount;

    UT_ASSERT_MSG(childOk, "the child's bot connection from this computer "
                           "was refused with a -bothosts list set");
    UT_ASSERT_MSG(!childOther, "a bot connection for the child's seat came "
                               "from another computer and was taken");
    UT_ASSERT(playerOk);
    UT_ASSERT_MSG(!playerOther, "a listed address may not take a player "
                                "host's seat");
    UT_ASSERT(listedOk);
    UT_ASSERT(!otherOk);
    UT_ASSERT(noSeatListed);
    UT_ASSERT(!noSeatOther);
    UT_ASSERT_MSG(noListOther, "with no list, any address may bind");
    return 0;
}

/* A host works on at most one brain file list in each
 * BOT_HOST_MANIFEST_GAP_MS for a connection; the first is taken at once. */
int run_bot_host_manifest_wait(void) {
    UT_ASSERT(!botHostManifestMustWait(false, 0, 0));
    UT_ASSERT(!botHostManifestMustWait(false, 5000, 5001));
    UT_ASSERT(botHostManifestMustWait(true, 5000, 5000));
    UT_ASSERT(botHostManifestMustWait(true, 5000, 5001));
    UT_ASSERT(botHostManifestMustWait(true, 5000,
                                      5000 + BOT_HOST_MANIFEST_GAP_MS - 1));
    UT_ASSERT(!botHostManifestMustWait(true, 5000,
                                       5000 + BOT_HOST_MANIFEST_GAP_MS));
    /* The 32-bit time wraps. */
    UT_ASSERT(botHostManifestMustWait(true, 0xFFFFFF00u, 0x00000010u));
    UT_ASSERT(!botHostManifestMustWait(true, 0xFFFFFF00u,
                                       0xFFFFFF00u + BOT_HOST_MANIFEST_GAP_MS));
    return 0;
}

/* Release mode (-bothost-code official): a host whose install differs from
 * the server's brain still runs bots, with its own installed brain. */
int run_bot_host_release_brain_pick(void) {
    static const char *const both[] = { "Aindy", "GoalHunter" };
    static const char *const other[] = { "Zed", "Aindy" };
    static const char *const lower[] = { "goalhunter" };
    char run[BOT_HOST_BRAIN_NAME_LEN];

    /* The install holds the server's brain the same: it runs as it is. */
    UT_ASSERT(botHostReleaseBrainPick("GoalHunter", true, both, 2, run,
                                      sizeof(run)) ==
              (int)BOT_HOST_BRAIN_NOTE_SAME);
    UT_ASSERT(strcmp(run, "GoalHunter") == 0);

    /* A different version installed: its own copy runs. */
    UT_ASSERT(botHostReleaseBrainPick("GoalHunter", false, both, 2, run,
                                      sizeof(run)) ==
              (int)BOT_HOST_BRAIN_NOTE_DIFFERS);
    UT_ASSERT(strcmp(run, "GoalHunter") == 0);
    /* Any case matches, and the install's spelling runs. */
    UT_ASSERT(botHostReleaseBrainPick("GOALHUNTER", false, lower, 1, run,
                                      sizeof(run)) ==
              (int)BOT_HOST_BRAIN_NOTE_DIFFERS);
    UT_ASSERT(strcmp(run, "goalhunter") == 0);

    /* The server's brain is not installed: the default brain runs,
     * GoalHunter when installed, else the first installed brain. */
    UT_ASSERT(botHostReleaseBrainPick("NewBrain", false, both, 2, run,
                                      sizeof(run)) ==
              (int)BOT_HOST_BRAIN_NOTE_MISSING);
    UT_ASSERT(strcmp(run, "GoalHunter") == 0);
    UT_ASSERT(botHostReleaseBrainPick("NewBrain", false, other, 2, run,
                                      sizeof(run)) ==
              (int)BOT_HOST_BRAIN_NOTE_MISSING);
    UT_ASSERT(strcmp(run, "Zed") == 0);
    /* "same" for a brain with no name is not the same. */
    UT_ASSERT(botHostReleaseBrainPick("", true, both, 2, run, sizeof(run)) ==
              (int)BOT_HOST_BRAIN_NOTE_MISSING);

    /* Nothing installed: no brain runs. */
    UT_ASSERT(botHostReleaseBrainPick("GoalHunter", false, NULL, 0, run,
                                      sizeof(run)) ==
              (int)BOT_HOST_BRAIN_NOTE_NONE);
    UT_ASSERT(run[0] == '\0');

    /* The offer: a match, a different version and a missing brain all
     * offer the slots, the same; only no brain at all offers none. */
    UT_ASSERT(botHostReleaseOffersSlots(BOT_HOST_BRAIN_NOTE_SAME));
    UT_ASSERT(botHostReleaseOffersSlots(BOT_HOST_BRAIN_NOTE_DIFFERS));
    UT_ASSERT(botHostReleaseOffersSlots(BOT_HOST_BRAIN_NOTE_MISSING));
    UT_ASSERT(!botHostReleaseOffersSlots(BOT_HOST_BRAIN_NOTE_NONE));
    return 0;
}

/* Official brains only, on a server that sends its code: a host offers
 * slots for a named brain only when that brain is in place; before any
 * bot named a brain (a lobby with no bot yet) it offers when any brain of
 * the server's list is in place. */
int run_bot_host_install_only_offer(void) {
    const bool none[3] = { false, false, false };
    const bool second[3] = { false, true, false };
    UT_ASSERT(botHostInstallOnlyOffersSlots(1, second, 3));
    UT_ASSERT(!botHostInstallOnlyOffersSlots(0, second, 3));
    UT_ASSERT(!botHostInstallOnlyOffersSlots(3, second, 3));
    UT_ASSERT_MSG(botHostInstallOnlyOffersSlots(-1, second, 3),
                  "no brain named yet and one brain in place: no slots "
                  "offered");
    UT_ASSERT(!botHostInstallOnlyOffersSlots(-1, none, 3));
    UT_ASSERT(!botHostInstallOnlyOffersSlots(-1, second, 0));
    UT_ASSERT(!botHostInstallOnlyOffersSlots(-1, NULL, 3));
    return 0;
}

/* Release mode placement: a host that said it runs its installed brain
 * takes a bot whose brain is not in place there, the same as a host whose
 * install matches, when that brain is the server's default one. With no
 * note (an older host), or for a bot of another brain, only a matching
 * brain does. */
int run_bot_host_release_placement(void) {
    BotHostSeatFit f;
    bool match, mismatch;

    memset(&f, 0, sizeof(f));
    f.officialOnly = true;
    f.culled = true;
    f.tokensAllowed = true;

    /* An older host, no note: only a matching brain. */
    f.brainInPlace = false;
    f.runsInstalled = false;
    f.defaultBrain = true;
    UT_ASSERT(!botHostSeatMayRunOn(&f));

    /* A bot of another brain than the server's default one: the host's own
     * brain never stands in for it, and a matching brain runs it. */
    f.runsInstalled = true;
    f.defaultBrain = false;
    UT_ASSERT(!botHostSeatMayRunOn(&f));
    f.brainInPlace = true;
    UT_ASSERT(botHostSeatMayRunOn(&f));

    /* A host that runs its own brain: no preference between the two. */
    f.defaultBrain = true;
    f.brainInPlace = true;
    match = botHostSeatMayRunOn(&f);
    f.brainInPlace = false;
    mismatch = botHostSeatMayRunOn(&f);
    UT_ASSERT(match && mismatch);

    /* The other rules stay: a player's host still takes only the listed
     * init tokens, and no full-map bot unless it said so. */
    f.playerHost = true;
    f.tokensAllowed = false;
    UT_ASSERT(!botHostSeatMayRunOn(&f));
    f.tokensAllowed = true;
    f.culled = false;
    UT_ASSERT(!botHostSeatMayRunOn(&f));
    return 0;
}
