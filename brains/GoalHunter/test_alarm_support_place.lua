-- =========================================================================
-- test_alarm_support_place.lua -- unit tests (2026-12-10) for knob
-- C.ALARM_SUPPORT_PLACE (alarm_support.lua, goals.lua, builder.lua).
--
-- Recorded case (debug session 20261210_051927_4_helm100d_g066, bot1,
-- t=42897): our pill #13 had a full defend alarm and no support pill. bot1
-- sat at the 9-tile defend ring with 2 pills and placed nothing.
--
-- Parts:
--   a. knobs and presets
--   b. alarm_support.alarmed: the trigger (alarm + PSV2 support 0)
--   c. alarm_support.bonus: tile bonus within ALARM_SUPPORT_RADIUS
--   d. alarm_support.skip_hyst: goal pick scope
--   e. alarm_support.chip
--   f. builder.alarm_support_bg: background placement limits
--   g. C.PLACE_EVAL_AS_IF_BUILDER: builder out, bg asks for a drive to meet him
--   h. C.ALARM_SUPPORT_ANY_TYPE: alarm_support.within
--
-- Run from this directory:
--   /d/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_alarm_support_place.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
_G.clock_us = function() return 0 end

local C = require("constants")
local U = require("util")
local AS = require("alarm_support")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

-- ── a. knobs ──────────────────────────────────────────────────────────────
print("a. knobs")
check("ALARM_SUPPORT_PLACE on", C.ALARM_SUPPORT_PLACE == true)
check("TILE_BONUS_FULL 120", C.ALARM_SUPPORT_TILE_BONUS_FULL == 120)
check("TILE_BONUS_LOW 60", C.ALARM_SUPPORT_TILE_BONUS_LOW == 60)
check("RADIUS 6", C.ALARM_SUPPORT_RADIUS == 6)
check("SKIP_HYST_SCOPE defend", C.ALARM_SUPPORT_SKIP_HYST_SCOPE == "defend")
check("BG_PLACE on", C.ALARM_SUPPORT_BG_PLACE == true)
check("BG_LEASH 11", C.ALARM_SUPPORT_BG_LEASH == 11)
check("PRESETS.mast off", C.PRESETS.mast.ALARM_SUPPORT_PLACE == false)
check("PRESETS.keel off", C.PRESETS.keel.ALARM_SUPPORT_PLACE == false)

-- ── b. alarmed ────────────────────────────────────────────────────────────
print("b. alarmed")
local function pill(mx, my, owner, hp) return { mx = mx, my = my, owner = owner or "friendly", health = hp or 15 } end
-- g066: #13 (122,131) alone; #9 (130,131) is 8 away (no support).
local world = { pills = { [13] = pill(122, 131), [9] = pill(130, 131), [10] = pill(121, 132, "hostile") } }
local state = { tick = 100, _alarm_lvl = { tick = 100, [13] = "full" } }
local a = AS.alarmed(state, world)
check("full alarm, no support: #13 listed", a and #a == 1 and a[1].id == 13, a and #a)
check("  bonus 120, level full", a and a[1].bonus == 120 and a[1].level == "full")
check("  by_id", a and a.by_id[13] == a[1])
state._alarm_lvl[13] = "low"
a = AS.alarmed(state, world)
check("low alarm: bonus 60", a and a[1].bonus == 60, a and a[1].bonus)
state._alarm_lvl[13] = "full"
world.pills[14] = pill(125, 133)   -- 3.6 from #13: support
check("support pill within 4.5: not listed", AS.alarmed(state, world) == nil)
world.pills[14] = pill(125, 133, "allied")
check("  allied support counts too", AS.alarmed(state, world) == nil)
world.pills[14] = pill(125, 133, "friendly", 0)
check("  dead support pill: listed again", AS.alarmed(state, world) ~= nil)
world.pills[14] = nil
world.pills[13].health = 0
check("alarmed pill dead: not listed", AS.alarmed(state, world) == nil)
world.pills[13].health = 15
world.pills[13].in_tank = true
check("alarmed pill carried: not listed", AS.alarmed(state, world) == nil)
world.pills[13].in_tank = nil
check("no alarm pass: nil", AS.alarmed({ tick = 1 }, world) == nil)
check("no alarm on our pills: nil", AS.alarmed({ _alarm_lvl = { tick = 1, [9] = nil } }, world) == nil)
C.ALARM_SUPPORT_PLACE = false
check("knob off: nil", AS.alarmed(state, world) == nil)
C.ALARM_SUPPORT_PLACE = true

-- ── c. bonus ──────────────────────────────────────────────────────────────
print("c. bonus")
local ctx = AS.ctx(state, world)
check("ctx r2 = 36", ctx and ctx.r2 == 36, ctx and ctx.r2)
local bb, bid = AS.bonus(ctx, 125, 133)
check("tile 3.6 from #13: +120 pill 13", bb == 120 and bid == 13, bb)
bb, bid = AS.bonus(ctx, 128, 131)
check("tile 6.0 from #13: +120 (edge in)", bb == 120, bb)
bb, bid = AS.bonus(ctx, 128, 132)
check("tile 6.1 from #13: 0", bb == 0 and bid == nil, bb)
-- Two alarmed pills, the larger bonus wins.
world.pills[20] = pill(126, 140)
state._alarm_lvl[20] = "low"
ctx = AS.ctx(state, world)
bb, bid = AS.bonus(ctx, 124, 135)   -- 4.5 from #13 (full), 5.4 from #20 (low)
check("two pills: full +120 wins", bb == 120 and bid == 13, bb)
bb, bid = AS.bonus(ctx, 126, 143)
check("only the low pill: +60", bb == 60 and bid == 20, bb)
world.pills[20] = nil; state._alarm_lvl[20] = nil

-- ── d. skip_hyst ──────────────────────────────────────────────────────────
print("d. skip_hyst")
a = AS.alarmed(state, world)
local row = { kind = "place_pill_strategic", mx = 125, my = 133, _asp_id = 13 }
local defend = { kind = "defend_pill", mx = 122, my = 131 }
local attack = { kind = "attack_pill", mx = 121, my = 132 }
check("scope defend, cur defend_pill: skip", AS.skip_hyst(defend, row, a) == true)
check("scope defend, cur attack_pill: no skip", AS.skip_hyst(attack, row, a) == false)
check("row without _asp_id: no skip", AS.skip_hyst(defend, { kind = "place_pill_strategic" }, a) == false)
check("trigger off (nil): no skip", AS.skip_hyst(defend, row, nil) == false)
check("row pill not triggered: no skip",
  AS.skip_hyst(defend, { kind = "place_pill_strategic", _asp_id = 9 }, a) == false)
C.ALARM_SUPPORT_SKIP_HYST_SCOPE = "any"
check("scope any, cur attack_pill: skip", AS.skip_hyst(attack, row, a) == true)
C.ALARM_SUPPORT_SKIP_HYST_SCOPE = "defend"
C.ALARM_SUPPORT_PLACE = false
check("knob off: no skip", AS.skip_hyst(defend, row, a) == false)
C.ALARM_SUPPORT_PLACE = true

-- ── e. chip ───────────────────────────────────────────────────────────────
print("e. chip")
local t = AS.chip({ desc = "cost{10}", goal = { _asp_id = 13, _asp_bonus = 120, _asp_level = "full" } })
check("chip added", t.desc:find("alarm_support{%+120 pill#13 full r=6}") ~= nil, t.desc)
t = AS.chip({ desc = "cost{10}", goal = {} })
check("no _asp_id: desc unchanged", t.desc == "cost{10}", t.desc)

-- ── f. builder.alarm_support_bg ───────────────────────────────────────────
print("f. alarm_support_bg")
local B = require("builder")
local BK = require("builder_keepout")
local FV = require("focus_vote")
local refused = false
BK.refused = function() return refused end
FV.may_place = function() return true end
U.is_placeable = function() return true end
U.ttype = function() return C.T_GRASS end
local walk = 50
_G.cpf_lgm_travel_ticks_map = function() return walk end
_G.print2_lines = {}

local function mk(tank_mx, tank_my)
  local st = { tick = 200, _alarm_lvl = state._alarm_lvl,
               _asp_pick = { tick = 200, mx = 125, my = 133, id = 13, bonus = 120 } }
  local info = { tankx = tank_mx * 256 + 128, tanky = tank_my * 256 + 128,
                 carried_pills = 2, trees = 10, man_status = C.LGM_INTANK, inboat = false }
  return st, info, { mode = "suppressed" }
end
local function run(goal, st, info, b)
  B.alarm_support_bg(st, world, info, goal, b)
  return b.mode, b.pill_target
end

-- g066: tank at the 9-tile defend ring (117,138), pick (125,133): leash 9.4.
local st, info, b = mk(117, 138)
local m, pt = run(defend, st, info, b)
check("defend_pill, pick 9.4 away: builder places", m == "place_pill" and pt.mx == 125 and pt.my == 133, m)
check("  b.alarm_support set", b.alarm_support == true)
st, info, b = mk(117, 138)
m = run(attack, st, info, b)
check("attack_pill: also places (any goal)", m == "place_pill", m)
st, info, b = mk(113, 140)   -- leash 13.9
m = run(defend, st, info, b)
check("pick 13.9 away: hold (leash > 11)", m == "suppressed", m)
check("  hold logged", b._asp_bg_key and b._asp_bg_key:find("leash") ~= nil, b._asp_bg_key)
st, info, b = mk(117, 138); info.carried_pills = 0
check("no pill: hold", run(defend, st, info, b) == "suppressed")
st, info, b = mk(117, 138); info.man_status = C.LGM_INTANK + 1
check("builder out: hold", run(defend, st, info, b) == "suppressed")
st, info, b = mk(117, 138); info.inboat = true
check("in boat: hold", run(defend, st, info, b) == "suppressed")
st, info, b = mk(117, 138); info.trees = 3
check("trees 3 < 4: hold", run(defend, st, info, b) == "suppressed")
U.ttype = function() return C.T_FOREST end
st, info, b = mk(117, 138); info.trees = 0
check("  forest tile, no trees: places", run(defend, st, info, b) == "place_pill")
U.ttype = function() return C.T_GRASS end
st, info, b = mk(117, 138); refused = true
check("keep-out / trip limit refuses: hold", run(defend, st, info, b) == "suppressed")
check("  hold logged keepout", b._asp_bg_key:find("keepout") ~= nil, b._asp_bg_key)
refused = false
st, info, b = mk(117, 138); walk = -1
check("builder cannot reach: hold", run(defend, st, info, b) == "suppressed")
walk = 50
st, info, b = mk(117, 138); b.mode = "place_pill"; b.pill_target = { mx = 1, my = 1 }
run(defend, st, info, b)
check("another drop already placing: not changed", b.pill_target.mx == 1)
st, info, b = mk(117, 138)
check("goal place_pill_strategic: not touched",
  run({ kind = "place_pill_strategic", mx = 125, my = 133 }, st, info, b) == "suppressed")
st, info, b = mk(117, 138); st._asp_pick = nil
check("no pick: hold", run(defend, st, info, b) == "suppressed")
world.pills[14] = pill(125, 133)   -- support placed: trigger off
st, info, b = mk(117, 138)
check("pill now supported: hold", run(defend, st, info, b) == "suppressed")
check("  hold logged trigger_off", b._asp_bg_key:find("trigger_off") ~= nil, b._asp_bg_key)
world.pills[14] = nil
C.ALARM_SUPPORT_BG_PLACE = false
st, info, b = mk(117, 138)
check("BG_PLACE off: hold", run(defend, st, info, b) == "suppressed")
C.ALARM_SUPPORT_BG_PLACE = true
C.ALARM_SUPPORT_PLACE = false
st, info, b = mk(117, 138)
check("knob off: hold", run(defend, st, info, b) == "suppressed")
C.ALARM_SUPPORT_PLACE = true

-- ── g. PLACE_EVAL_AS_IF_BUILDER (2026-12-13, g18 #14) ─────────────────────
print("g. as-if builder")
check("PLACE_EVAL_AS_IF_BUILDER on", C.PLACE_EVAL_AS_IF_BUILDER == true)
check("PRESETS.mast off", C.PRESETS.mast.PLACE_EVAL_AS_IF_BUILDER == false)
check("PRESETS.keel off", C.PRESETS.keel.PLACE_EVAL_AS_IF_BUILDER == false)
st, info, b = mk(117, 138); info.man_status = C.LGM_MOVING
m = run(defend, st, info, b)
check("builder walking: builder not sent", m == "suppressed", m)
check("  ask set for the pick", st._as_if_bg and st._as_if_bg.mx == 125 and st._as_if_bg.id == 13)
check("  new ask edge", st._as_if_bg_new == true)
st._as_if_bg_new = nil
run(defend, st, info, b)
check("  same ask next tick: no new edge", st._as_if_bg_new == nil and st._as_if_bg ~= nil)
st, info, b = mk(117, 138); info.man_status = C.LGM_DEAD
run(defend, st, info, b)
check("builder dead: no ask", st._as_if_bg == nil)
st, info, b = mk(117, 138); info.man_status = C.LGM_MOVING; st._place_trip = true
run(defend, st, info, b)
check("builder on a place trip: no ask", st._as_if_bg == nil)
st, info, b = mk(113, 140); info.man_status = C.LGM_MOVING
run(defend, st, info, b)
check("leash fails: no ask", st._as_if_bg == nil)
st, info, b = mk(117, 138); info.man_status = C.LGM_MOVING; walk = -1
run(defend, st, info, b)
check("builder cannot reach the tile: no ask", st._as_if_bg == nil)
walk = 50
st, info, b = mk(117, 138); info.man_status = C.LGM_MOVING; st._as_if_bg = { tick = 1 }
C.PLACE_EVAL_AS_IF_BUILDER = false
m = run(defend, st, info, b)
check("knob off: hold, old ask cleared", m == "suppressed" and st._as_if_bg == nil)
C.PLACE_EVAL_AS_IF_BUILDER = true

-- ── h. ALARM_SUPPORT_ANY_TYPE ─────────────────────────────────────────────
print("h. any type")
check("ALARM_SUPPORT_ANY_TYPE on", C.ALARM_SUPPORT_ANY_TYPE == true)
check("PRESETS.mast off", C.PRESETS.mast.ALARM_SUPPORT_ANY_TYPE == false)
local asp = { { id = 13, mx = 122, my = 131 }, r2 = C.ALARM_SUPPORT_RADIUS * C.ALARM_SUPPORT_RADIUS }
check("tile 3.6 away: within #13", AS.within(asp, 125, 133) == 13)
check("tile 6 away: within", AS.within(asp, 128, 131) == 13)
check("tile 7 away: not within", AS.within(asp, 129, 131) == nil)
check("no alarm list: nil", AS.within(nil, 125, 133) == nil)
C.ALARM_SUPPORT_ANY_TYPE = false
check("knob off: nil", AS.within(asp, 125, 133) == nil)
C.ALARM_SUPPORT_ANY_TYPE = true

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
