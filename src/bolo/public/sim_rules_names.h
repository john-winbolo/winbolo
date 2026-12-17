/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Simulation Rule Names
 *Filename:      sim_rules_names.h
 *Author:        John Morrison
 *Purpose:
 *  The one list of the rules a simulation runs on: each
 *  field's name, whether it holds a whole number or a rate,
 *  and the unit it is read in. The index enum is generated
 *  from the list, and that index is what the wire, the
 *  scenario surface and a recording all name a rule by.
 *
 *  Here rather than beside the table itself because a
 *  frontend has to be able to name a rule and say what a
 *  value does to it: the editor's rules form, the lobby's
 *  popup and the viewer's rules display see public/ and
 *  none of them sees internal/sim_rules.h or
 *  scenario_api/. Names, units and the calls that answer
 *  a rule's value and its range — never the numbers
 *  themselves. Those stay in sim_rules.c: simRulesClassic
 *  holds the defaults, and one bound table feeds both the
 *  range checks and the simRulesRuleRange declared below,
 *  so a bound is still written down in one place.
 *
 *  Row order is the field order of SimRules, and that order
 *  is the rule index, so a row and a field cannot be read
 *  apart. The static assertion in sim_rules.c holds the two
 *  together: a field added to the struct without a row here
 *  does not compile.
 *********************************************************/

#ifndef SIM_RULES_NAMES_H
#define SIM_RULES_NAMES_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What a row's field holds: SimRules is int32_t or float per field, and a
 * caller reading a value out of the table has to know which. */
typedef enum {
    SIM_RULE_VALUE_INT,
    SIM_RULE_VALUE_FLOAT
} SimRuleValueKind;

/* How a row is read, which is what decides the words a change is described
 * in. The tag says which direction is "better" and whether a ratio means
 * anything at all for the row:
 *
 *   TICKS_LOWER_IS_FASTER  an interval — a reload, a regeneration, a build,
 *                          a cooldown, a respawn. A smaller number is faster.
 *   COUNT                  a stock, a cap, a damage, a range, a threshold.
 *                          More is more.
 *   SPEED_HIGHER_IS_FASTER a speed, a turn rate or an acceleration. A bigger
 *                          number is faster.
 *   PERCENT                a row whose value is a percentage.
 *   FLAG                   a row that is only on or off.
 *   CONSTANT_BY_DESIGN     a row where a ratio and a difference both say
 *                          nothing true — the tree weights are twelve
 *                          entries in a weighted draw, six of them negative
 *                          and one zero — so the raw number is the answer.
 *
 * PERCENT names no row today. It is here because the describe arm that
 * reads it is here: the first rule that wants one takes the tag rather than
 * inventing a seventh. */
typedef enum {
    SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER,
    SIM_RULE_UNIT_COUNT,
    SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER,
    SIM_RULE_UNIT_PERCENT,
    SIM_RULE_UNIT_FLAG,
    SIM_RULE_UNIT_CONSTANT_BY_DESIGN
} SimRuleUnit;

/* The three ground-height rules, as rows of SIM_RULE_LIST below: what
 * ground height does to movement (the speed a slope costs, and the step that
 * is too tall to cross) and whether the ground hides what is behind it. A
 * build without WINBOLO_HEIGHTS has no such rules and the list is empty.
 * They are the last rows of SIM_RULE_LIST, so every other rule has the same
 * index in both builds. */
#ifdef WINBOLO_HEIGHTS
#define SIM_RULE_HEIGHT_LIST(X)                                              \
    X(height_slope_speed, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_PERCENT)         \
    X(height_step_block, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)            \
    X(height_sight, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_FLAG)
#else
#define SIM_RULE_HEIGHT_LIST(X)
#endif

#define SIM_RULE_LIST(X)                                                     \
    /* Tank */                                                               \
    X(tank_reload_ticks, SIM_RULE_VALUE_INT,                                 \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(tank_full_shells, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)             \
    X(tank_full_mines, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)              \
    X(tank_full_trees, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)              \
    X(tank_full_armour, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)             \
    X(tank_death_ticks, SIM_RULE_VALUE_INT,                                  \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(tank_water_ticks, SIM_RULE_VALUE_INT,                                  \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(shell_damage, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)                 \
    X(mine_damage, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)                  \
    X(mine_damage_range, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)            \
    X(mine_fatal_divisor, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)           \
    X(water_loss_shells, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)            \
    X(water_loss_mines, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)             \
    X(just_fired_ticks, SIM_RULE_VALUE_INT,                                  \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(tree_hide_distance, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)           \
    X(gunsight_min, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)                 \
    X(gunsight_max, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)                 \
    X(tank_accel_rate, SIM_RULE_VALUE_FLOAT,                                 \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(tank_decel_rate, SIM_RULE_VALUE_FLOAT,                                 \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(tank_brake_rate, SIM_RULE_VALUE_FLOAT,                                 \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(tank_autoslow_rate, SIM_RULE_VALUE_FLOAT,                              \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(tank_min_move, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)                \
    /* Tank collision geometry */                                           \
    X(tank_hit_radius, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)              \
    X(tank_collision_distance, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)      \
    X(tank_nudge_threshold, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)         \
    X(tank_nudge_amount, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)            \
    X(tank_nudge_iterations, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)        \
    X(tank_bump_decay_shift, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)        \
    X(tank_pill_pickup_inset, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)       \
    X(tank_boat_exit_inset, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)         \
    X(tank_slide_step, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)              \
    X(tank_wall_glide, SIM_RULE_VALUE_FLOAT, SIM_RULE_UNIT_COUNT)            \
    /* Terrain: the cap a tank's speed clamps to */                          \
    X(speed_road, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)  \
    X(speed_grass, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER) \
    X(speed_forest, SIM_RULE_VALUE_INT,                                      \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(speed_river, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER) \
    X(speed_swamp, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER) \
    X(speed_crater, SIM_RULE_VALUE_INT,                                      \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(speed_rubble, SIM_RULE_VALUE_INT,                                      \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(speed_boat, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)  \
    X(speed_deep_sea, SIM_RULE_VALUE_INT,                                    \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(speed_refuel_base, SIM_RULE_VALUE_INT,                                 \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    /* Terrain: bradians turned per tick */                                  \
    X(turn_road, SIM_RULE_VALUE_FLOAT, SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER) \
    X(turn_grass, SIM_RULE_VALUE_FLOAT,                                      \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(turn_forest, SIM_RULE_VALUE_FLOAT,                                     \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(turn_river, SIM_RULE_VALUE_FLOAT,                                      \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(turn_swamp, SIM_RULE_VALUE_FLOAT,                                      \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(turn_crater, SIM_RULE_VALUE_FLOAT,                                     \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(turn_rubble, SIM_RULE_VALUE_FLOAT,                                     \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(turn_boat, SIM_RULE_VALUE_FLOAT, SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER) \
    X(turn_deep_sea, SIM_RULE_VALUE_FLOAT,                                   \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(turn_refuel_base, SIM_RULE_VALUE_FLOAT,                                \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    /* Terrain: the cap the builder's walk clamps to */                      \
    X(man_speed_road, SIM_RULE_VALUE_INT,                                \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                              \
    X(man_speed_grass, SIM_RULE_VALUE_INT,                               \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                              \
    X(man_speed_forest, SIM_RULE_VALUE_INT,                              \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                              \
    X(man_speed_river, SIM_RULE_VALUE_INT,                               \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                              \
    X(man_speed_swamp, SIM_RULE_VALUE_INT,                               \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                              \
    X(man_speed_crater, SIM_RULE_VALUE_INT,                              \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                              \
    X(man_speed_rubble, SIM_RULE_VALUE_INT,                              \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                              \
    X(man_speed_boat, SIM_RULE_VALUE_INT,                                \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                              \
    X(man_speed_deep_sea, SIM_RULE_VALUE_INT,                            \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                              \
    X(man_speed_refuel_base, SIM_RULE_VALUE_INT,                         \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                              \
    /* Shells */                                                             \
    X(shell_life, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)                   \
    X(shell_speed, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER) \
    X(shell_start_add, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)              \
    /* Builder */                                                            \
    X(lgm_build_ticks, SIM_RULE_VALUE_INT,                                   \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(lgm_cost_road, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)                \
    X(lgm_cost_building, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)            \
    X(lgm_cost_repair_building, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)     \
    X(lgm_cost_pill_repair, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)         \
    X(lgm_cost_boat, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)                \
    X(lgm_cost_pill_new, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)            \
    X(lgm_cost_mine, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)                \
    X(lgm_pill_repair_load, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)         \
    X(lgm_gather_trees, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)             \
    X(lgm_helicopter_speed, SIM_RULE_VALUE_FLOAT,                            \
      SIM_RULE_UNIT_SPEED_HIGHER_IS_FASTER)                                  \
    X(lgm_arrive_tolerance, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)         \
    X(lgm_return_tolerance, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)         \
    /* Read by nothing: see LGM_PILL_DROP_SEARCH. Kept rather than removed,  \
       as a row's index names the rule on the wire and in a recording, and   \
       game.rule raises on a name that is gone. */                           \
    X(lgm_pill_drop_search, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)         \
    X(lgm_boat_leave_offset, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)        \
    X(lgm_boat_return_offset, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)       \
    /* Pillbox */                                                            \
    X(pill_max_armour, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)              \
    X(pill_attack_ticks, SIM_RULE_VALUE_INT,                                 \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(pill_attack_min_ticks, SIM_RULE_VALUE_INT,                             \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(pill_cooldown_ticks, SIM_RULE_VALUE_INT,                               \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(pill_repair_amount, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)           \
    X(pill_range, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)                   \
    X(pill_shell_damage, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)            \
    X(pill_angry_divisor, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)           \
    X(pill_fire_length, SIM_RULE_VALUE_FLOAT, SIM_RULE_UNIT_COUNT)           \
    X(pill_base_defend_range, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)       \
    X(pill_aim_iterations, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)          \
    X(pill_massage_range, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)           \
    X(pill_massage_cosine, SIM_RULE_VALUE_FLOAT, SIM_RULE_UNIT_COUNT)        \
    /* Base */                                                               \
    X(base_full_armour, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)             \
    X(base_full_shells, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)             \
    X(base_full_mines, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)              \
    X(base_capture_armour, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)          \
    X(base_hit_armour, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)              \
    X(base_min_armour, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)              \
    X(base_min_shells, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)              \
    X(base_min_mines, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)               \
    X(base_armour_give, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)             \
    X(base_shells_give, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)             \
    X(base_mines_give, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)              \
    X(base_refuel_armour_ticks, SIM_RULE_VALUE_INT,                          \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(base_refuel_shells_ticks, SIM_RULE_VALUE_FLOAT,                        \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(base_refuel_mines_ticks, SIM_RULE_VALUE_FLOAT,                         \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(base_regen_ticks, SIM_RULE_VALUE_INT,                                  \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(base_status_range, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)            \
    X(base_reveal_range, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)            \
    /* Terrain destruction and explosions */                                 \
    X(building_life, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)                \
    X(rubble_life, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)                  \
    X(grass_life, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)                   \
    X(swamp_life, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)                   \
    X(mine_fuse_ticks, SIM_RULE_VALUE_INT,                                   \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(big_explosion_threshold, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)      \
    X(tank_explosion_damage, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)        \
    X(tank_explosion_length, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)        \
    X(tank_explosion_move, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)          \
    X(tank_explosion_update_ticks, SIM_RULE_VALUE_INT,                       \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(tank_explosion_width, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)         \
    X(tank_explosion_height, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)        \
    /* Spawning */                                                           \
    X(start_tank_range, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)             \
    X(start_pill_range, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)             \
    X(start_base_range, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)             \
    X(start_spawn_separation, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)       \
    X(start_scatter_max, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)            \
    X(start_neutral_threshold_pct, SIM_RULE_VALUE_INT,                       \
      SIM_RULE_UNIT_PERCENT)                                                 \
    /* Hearing */                                                            \
    X(sound_soft_range, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)             \
    X(sound_none_range, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)             \
    /* Terrain flooding */                                                   \
    X(flood_fill_ticks, SIM_RULE_VALUE_INT,                                  \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    /* Tree growth */                                                        \
    X(tree_grow_ticks, SIM_RULE_VALUE_INT,                                   \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(tree_grow_initial_ticks, SIM_RULE_VALUE_INT,                           \
      SIM_RULE_UNIT_TICKS_LOWER_IS_FASTER)                                   \
    X(tree_grow_initial_score, SIM_RULE_VALUE_INT,                           \
      SIM_RULE_UNIT_CONSTANT_BY_DESIGN)                                      \
    X(tree_weight_forest, SIM_RULE_VALUE_INT,                                \
      SIM_RULE_UNIT_CONSTANT_BY_DESIGN)                                      \
    X(tree_weight_grass, SIM_RULE_VALUE_INT,                                 \
      SIM_RULE_UNIT_CONSTANT_BY_DESIGN)                                      \
    X(tree_weight_river, SIM_RULE_VALUE_INT,                                 \
      SIM_RULE_UNIT_CONSTANT_BY_DESIGN)                                      \
    X(tree_weight_boat, SIM_RULE_VALUE_INT,                                  \
      SIM_RULE_UNIT_CONSTANT_BY_DESIGN)                                      \
    X(tree_weight_deep_sea, SIM_RULE_VALUE_INT,                              \
      SIM_RULE_UNIT_CONSTANT_BY_DESIGN)                                      \
    X(tree_weight_swamp, SIM_RULE_VALUE_INT,                                 \
      SIM_RULE_UNIT_CONSTANT_BY_DESIGN)                                      \
    X(tree_weight_rubble, SIM_RULE_VALUE_INT,                                \
      SIM_RULE_UNIT_CONSTANT_BY_DESIGN)                                      \
    X(tree_weight_building, SIM_RULE_VALUE_INT,                              \
      SIM_RULE_UNIT_CONSTANT_BY_DESIGN)                                      \
    X(tree_weight_half_building, SIM_RULE_VALUE_INT,                         \
      SIM_RULE_UNIT_CONSTANT_BY_DESIGN)                                      \
    X(tree_weight_crater, SIM_RULE_VALUE_INT,                                \
      SIM_RULE_UNIT_CONSTANT_BY_DESIGN)                                      \
    X(tree_weight_road, SIM_RULE_VALUE_INT,                                  \
      SIM_RULE_UNIT_CONSTANT_BY_DESIGN)                                      \
    X(tree_weight_mine, SIM_RULE_VALUE_INT,                                  \
      SIM_RULE_UNIT_CONSTANT_BY_DESIGN)                                      \
    /* Pillbox shell cap. Down here rather than with the other pill rules:   \
       the index is what the wire and a recording name a rule by, so a rule  \
       added among the others would move every rule after it. */             \
    X(pill_shell_cap, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_FLAG)                \
    X(pill_max_shells_at_tank, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)      \
    /* How pill_base_defend_range is measured. Down here for the same        \
       reason. */                                                            \
    X(pill_base_defend_shape, SIM_RULE_VALUE_INT,                            \
      SIM_RULE_UNIT_CONSTANT_BY_DESIGN)                                      \
    /* The Mac Bolo shell push and its armour bonus. Down here for the same  \
       reason. */                                                            \
    X(tank_slide_mac, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_FLAG)                \
    X(tank_slide_armour_bonus, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_COUNT)      \
    X(pill_aim_mac, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_FLAG)                   \
    X(tank_collision_mac, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_FLAG)            \
    /* Whether deep sea drowns a tank with no boat. Down here for the same   \
       reason. */                                                            \
    X(tank_deep_sea_safe, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_FLAG)            \
    /* Whether a shell that hits a tank sets off a mine on its square. Down  \
       here for the same reason. */                                          \
    X(tank_hit_sets_off_mines, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_FLAG)      \
    /* Whether a builder on a dead pillbox's square walks at the speed of    \
       the terrain under it. Down here for the same reason. */               \
    X(man_dead_pill_terrain_speed, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_FLAG)    \
    /* The shape of open ground an explosion catches a builder in: 0 the     \
       half-square circle, 1 the Mac Bolo box, 2 the Mac Bolo equivalent     \
       area circle. Down here for the same reason. */                        \
    X(lgm_blast_shape, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_CONSTANT_BY_DESIGN) \
    /* Whether pillboxes start the game at the speed the map file holds.     \
       Down here for the same reason. */                                     \
    X(pill_start_from_map, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_FLAG)           \
    /* Whether a tank drives along the exact way it faces. After every rule  \
       but the height rules, so its index is the same in a build without     \
       them. */                                                              \
    X(tank_free_steering, SIM_RULE_VALUE_INT, SIM_RULE_UNIT_FLAG)            \
    SIM_RULE_HEIGHT_LIST(X)

/* One member per rule, in the struct's own field order. SIM_RULE_COUNT is
 * one past the last, and an index at or above it names no rule. A rule's
 * name is the name a scenario, a manifest and an operator line all spell it
 * with, so the enumerator carries that name verbatim rather than an
 * upper-case respelling of it: one spelling, and no second column to get
 * wrong. */
typedef enum {
#define SIM_RULE_ENUM_MEMBER(name, kind, unit) SIM_RULE_##name,
    SIM_RULE_LIST(SIM_RULE_ENUM_MEMBER)
#undef SIM_RULE_ENUM_MEMBER
    SIM_RULE_COUNT
} SimRuleIndex;

/* How a value differs from the rule's classic default. The number means
 * something different per kind, and nothing at all for three of them, so a
 * caller reads it only for the kinds that carry one. */
typedef enum {
    SIM_RULE_CHANGE_UNCHANGED,  /* number unused */
    SIM_RULE_CHANGE_FASTER,     /* number = the multiple, >= 1 */
    SIM_RULE_CHANGE_SLOWER,     /* number = the multiple, >= 1 */
    SIM_RULE_CHANGE_MORE,       /* number = the multiple, >= 1 */
    SIM_RULE_CHANGE_FEWER,      /* number = the multiple, >= 1 */
    SIM_RULE_CHANGE_DELTA,      /* number = value - classic, signed */
    SIM_RULE_CHANGE_ON,         /* number unused */
    SIM_RULE_CHANGE_OFF,        /* number unused */
    SIM_RULE_CHANGE_RAW         /* number = the value itself */
} SimRuleChangeKind;

typedef struct {
    SimRuleChangeKind kind;
    double            number;
} SimRuleChange;

/* How many rules there are, for a caller walking them without seeing the
 * enum's last member as a loop bound. */
int simRulesRuleCount(void);

/* What a rule is called, and the rule a name spells. "" for an index that
 * names no rule; -1 for a name that spells none. */
const char *simRulesRuleName(int rule);
int         simRulesRuleIndex(const char *name);

/* A row's unit tag and the type its field holds. An index that names no rule
 * answers SIM_RULE_UNIT_COUNT and SIM_RULE_VALUE_INT — the neutral pair, so
 * a caller that has not bounded its index describes nothing rather than
 * reading off the end of the table. */
SimRuleUnit      simRulesRuleUnit(int rule);
SimRuleValueKind simRulesRuleValueKind(int rule);

/* The value the classic game plays this rule at, as a double whatever the
 * field's own type is. 0 for an index that names no rule. Read out of a
 * table simRulesClassic has just filled, so it follows those defaults
 * wherever they are written down and there is no second list of them. */
double simRulesClassicValue(int rule);

/* The first version whose classic lgm_blast_shape is 2, the circle of 144.
 * Releases before it played 0, the old WinBolo circle of 128, as classic. */
#define SIM_RULES_LGM_BLAST_144_MAJOR    2
#define SIM_RULES_LGM_BLAST_144_MINOR    2
#define SIM_RULES_LGM_BLAST_144_REVISION 2

/* The lgm_blast_shape a game made by this version played when nothing set
 * the rule: 0 (the circle of 128) for a version older than
 * SIM_RULES_LGM_BLAST_144_*, else 2 (the circle of 144). A recording holds
 * only the rules a script set or changed, and its header holds the version
 * that wrote it, so this gives the shape of a recording with no
 * lgm_blast_shape in it. */
int simRulesLgmBlastShapeForVersion(unsigned major, unsigned minor,
                                    unsigned revision);

/* The range a value for this rule is accepted in. lo is always stated. hi
 * is the fixed ceiling and is read only when hasHi; a row with a floor and
 * no fixed ceiling leaves it false. cappedBy names a rule whose own value
 * is also a ceiling for this one, or -1 when no single rule is. The two are
 * independent: a row can have both. */
typedef struct {
    double lo;
    double hi;
    bool   hasHi;
    int    cappedBy;
} SimRuleRange;

/* Fills out with the rule's range. False either way it can fail, and the two
 * leave different things behind: an index that names no rule leaves out
 * neutral (0, 0, false, -1), and a NULL out is answered before anything is
 * written, so nothing is left anywhere. */
bool simRulesRuleRange(int rule, SimRuleRange *out);

/* What a value does to a rule, against that rule's classic default: the same
 * question the editor's rules form, the lobby's popup and the viewer's rules
 * display all ask.
 *
 * The answer is a kind and a number rather than a string, and the tag and
 * the default are read here rather than passed in, so the caller needs
 * neither the rules table nor a language: a gui file turns the pair into
 * words with simRulesPhrase (src/gui/sim_rules_phrase.h), and this side of
 * the line stays free of the lang table.
 *
 * An index that names no rule answers UNCHANGED — there is no rule for a
 * value to have changed.
 *
 * simRulesDescribeValue is the same answer for a unit and a default handed
 * in, which is what lets the arms for a unit no rule carries yet be asked
 * directly. */
SimRuleChange simRulesDescribeValue(SimRuleUnit unit, double classic,
                                    double value);
SimRuleChange simRulesDescribeChange(int rule, double value);

#ifdef __cplusplus
}  /* extern "C" */
#endif

#endif /* SIM_RULES_NAMES_H */
