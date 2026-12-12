/*
 * Tests for the info.rules table that brainCorePushInfo in
 * src/bolo/braincore.c writes for each think (issue #469).
 *
 * The rules change only when a scenario changes them, so the push writes
 * info.rules again only when the rules differ from the copy it wrote last.
 * info.mods and info.reload_ticks are still written on every push.
 *
 *   brain_push_rules_written_on_change:
 *     pushes the same rules twice, then changed rules. A value that a
 *     test puts in info.rules between the first two pushes stays, which
 *     shows the second push did not write the table. The third push
 *     writes the changed value. mods and reload_ticks follow every push.
 *
 *   brain_push_rules_new_fields_reach_brain:
 *     changed rules copied by brainDataRulesFromSim reach info.rules.
 */

#include <string.h>

#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>

#include "global.h"
#include "test_harness.h"
#include "brain.h"
#include "braincore.h"
#include "brain_data.h"
#include "sim_rules.h"

/* Push info and read info.<table>.<field> as an integer. Leaves the
 * stack as it was. */
static lua_Integer push_and_read(lua_State *L, const BrainInfo *info,
                                 const char *table, const char *field) {
    lua_Integer v;
    brainCorePushInfo(L, info);
    if (table != NULL) {
        lua_getfield(L, -1, table);
        lua_getfield(L, -1, field);
        v = lua_tointeger(L, -1);
        lua_pop(L, 3);
    } else {
        lua_getfield(L, -1, field);
        v = lua_tointeger(L, -1);
        lua_pop(L, 2);
    }
    return v;
}

/* Set info.rules.<field> = value, as a brain could. */
static void poke_rule(lua_State *L, const BrainInfo *info,
                      const char *field, lua_Integer value) {
    brainCorePushInfo(L, info);
    lua_getfield(L, -1, "rules");
    lua_pushinteger(L, value);
    lua_setfield(L, -2, field);
    lua_pop(L, 2);
}

int run_brain_push_rules_written_on_change(void) {
    static BrainInfo info;
    lua_State *L = luaL_newstate();
    UT_ASSERT_MSG(L != NULL, "luaL_newstate failed");
    luaL_openlibs(L);

    memset(&info, 0, sizeof(info));
    info.rules.tank_full_shells = 40;
    info.rules.pill_range       = 2048;
    info.mods.speed   = 100;
    info.reload_ticks = 13;

    /* First push writes the rules. */
    UT_ASSERT_MSG(push_and_read(L, &info, "rules", "tank_full_shells") == 40,
                  "first push did not write tank_full_shells");
    UT_ASSERT_MSG(push_and_read(L, &info, "rules", "pill_range") == 2048,
                  "first push did not write pill_range");

    /* Same rules: the push leaves info.rules as it is. */
    poke_rule(L, &info, "tank_full_shells", 999);
    UT_ASSERT_MSG(push_and_read(L, &info, "rules", "tank_full_shells") == 999,
                  "push with the same rules wrote info.rules again");

    /* mods and reload_ticks follow every push. */
    info.mods.speed   = 150;
    info.reload_ticks = 9;
    UT_ASSERT_MSG(push_and_read(L, &info, "mods", "speed") == 150,
                  "mods.speed did not follow the push");
    UT_ASSERT_MSG(push_and_read(L, &info, NULL, "reload_ticks") == 9,
                  "reload_ticks did not follow the push");

    /* Changed rules: the push writes the whole table again. */
    info.rules.pill_range = 1024;
    UT_ASSERT_MSG(push_and_read(L, &info, "rules", "pill_range") == 1024,
                  "changed pill_range was not written");
    UT_ASSERT_MSG(push_and_read(L, &info, "rules", "tank_full_shells") == 40,
                  "rewrite did not put back tank_full_shells");

    UT_ASSERT_MSG(lua_gettop(L) == 0, "stack not balanced: %d", lua_gettop(L));
    lua_close(L);
    return 0;
}

/* ---- brain_push_rules_new_fields_reach_brain ----------------------------
 *
 * Each rule brainDataRulesFromSim newly sends (the builder's arrive
 * tolerance and wall repair cost, the base refuel, mine range, shortest
 * gunsight, base defend range, tank shove distance), plus the mod_a push
 * rules of test_wsim_dodge.c, set off its classic value in a SimRules,
 * copied to BrainRules and pushed: info.rules.<name> is the changed value. */


int run_brain_push_rules_new_fields_reach_brain(void) {
    static BrainInfo info;
    SimRules sr, classic;
    lua_State *L = luaL_newstate();
    int i;
    UT_ASSERT_MSG(L != NULL, "luaL_newstate failed");
    luaL_openlibs(L);

    simRulesClassic(&classic);
    sr = classic;
    /* mod_a (test_wsim_dodge.c wd_rules_mod_a) push and hit rules. */
    sr.tank_slide_step = 48;
    sr.tank_bump_decay_shift = 3;
    sr.tank_hit_radius = 96;
    sr.lgm_return_tolerance = 24;
    /* The newly sent rules. */
    sr.lgm_arrive_tolerance = 24;
    sr.lgm_cost_repair_building = 3;
    sr.base_min_armour = 15;
    sr.base_min_shells = 2;
    sr.base_min_mines = 3;
    sr.base_armour_give = 8;
    sr.base_shells_give = 2;
    sr.base_mines_give = 4;
    sr.base_refuel_armour_ticks = 30;
    sr.base_refuel_shells_ticks = 5.5f;
    sr.base_refuel_mines_ticks = 9.5f;
    sr.mine_damage_range = 200;
    sr.gunsight_min = 3;
    sr.pill_base_defend_range = 6;
    sr.tank_collision_distance = 300;

    memset(&info, 0, sizeof(info));
    brainDataRulesFromSim(&sr, &info.rules);
    brainCorePushInfo(L, &info);
    lua_getfield(L, -1, "rules");
    {
        static const struct { const char *name; int want; int classic; } ints[] = {
            { "tank_slide_step", 48, 0 },
            { "tank_bump_decay_shift", 3, 0 },
            { "tank_hit_radius", 96, 0 },
            { "lgm_return_tolerance", 24, 0 },
            { "lgm_arrive_tolerance", 24, 0 },
            { "lgm_cost_repair_building", 3, 0 },
            { "base_min_armour", 15, 0 },
            { "base_min_shells", 2, 0 },
            { "base_min_mines", 3, 0 },
            { "base_armour_give", 8, 0 },
            { "base_shells_give", 2, 0 },
            { "base_mines_give", 4, 0 },
            { "base_refuel_armour_ticks", 30, 0 },
            { "mine_damage_range", 200, 0 },
            { "gunsight_min", 3, 0 },
            { "pill_base_defend_range", 6, 0 },
            { "tank_collision_distance", 300, 0 },
        };
        for (i = 0; i < (int) (sizeof(ints) / sizeof(ints[0])); i++) {
            lua_Integer v;
            lua_getfield(L, -1, ints[i].name);
            UT_ASSERT_MSG(lua_isnumber(L, -1), "info.rules.%s missing", ints[i].name);
            v = lua_tointeger(L, -1);
            lua_pop(L, 1);
            UT_ASSERT_MSG(v == ints[i].want, "info.rules.%s = %d, want %d",
                          ints[i].name, (int) v, ints[i].want);
        }
    }
    {
        double v;
        lua_getfield(L, -1, "base_refuel_shells_ticks");
        v = lua_tonumber(L, -1);
        lua_pop(L, 1);
        UT_ASSERT_MSG(v == 5.5, "info.rules.base_refuel_shells_ticks = %g, want 5.5", v);
        lua_getfield(L, -1, "base_refuel_mines_ticks");
        v = lua_tonumber(L, -1);
        lua_pop(L, 1);
        UT_ASSERT_MSG(v == 9.5, "info.rules.base_refuel_mines_ticks = %g, want 9.5", v);
    }
    lua_pop(L, 2);

    /* Each changed value really differs from classic (the test checks a
     * change, not a classic value that happens to match). */
    UT_ASSERT(classic.lgm_arrive_tolerance != 24 && classic.lgm_cost_repair_building != 3);
    UT_ASSERT(classic.base_min_armour != 15 && classic.base_armour_give != 8);
    UT_ASSERT(classic.base_refuel_armour_ticks != 30 && classic.base_refuel_shells_ticks != 5.5f);
    UT_ASSERT(classic.base_refuel_mines_ticks != 9.5f && classic.gunsight_min != 3);
    UT_ASSERT(classic.mine_damage_range != 200 && classic.tank_collision_distance != 300);
    UT_ASSERT(classic.pill_base_defend_range != 6 && classic.base_mines_give != 4);
    UT_ASSERT(classic.base_min_shells != 2 && classic.base_min_mines != 3 && classic.base_shells_give != 2);

    UT_ASSERT_MSG(lua_gettop(L) == 0, "stack not balanced: %d", lua_gettop(L));
    lua_close(L);
    return 0;
}
