-- =========================================================================
-- test_defend_dead_pill.lua -- standalone unit tests (2026-12-14) for
-- C.DEFEND_DEAD_PILL (goals.lua M.defend_dead_check, M.defend_dead_hold,
-- M.defend_dead_swap), C.CAPTURE_OWN_DEAD_NO_INTERCEPT and
-- C.BUILDER_POOL_PLACE_NODISPATCH_IDLE (the knob values and presets).
--
-- Game hvm9 g18: our pill #14 at (126,136) died at t=10105 four tiles from
-- bot1, and enemy p3 picked it up at t=11002 with no answer. No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_defend_dead_pill.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
local function cap(...)
  local t = {}
  for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
  LOG[#LOG + 1] = table.concat(t, "")
end
package.loaded["print2"] = cap
_G.print2 = cap
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_dijkstra_lookup_by_kind = function() return 10 end
_G.cpf_dijkstra_trace_path_by_kind = function() return nil end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.cpf_lgm_travel_ticks_map = function() return 10 end
_G.cpf_influence_at = function() return 0 end
_G.KIND_NORMAL = 0
_G.OBJECT_TANK = _G.OBJECT_TANK or 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 0x100

local C = require("constants")
local G = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then
    pass = pass + 1
    print(string.format("  ok   %s", name))
  else
    fail = fail + 1
    print(string.format("  FAIL %s   (got %s)", name, tostring(got)))
  end
end

-- Knobs and presets.
check("HELM: DEFEND_DEAD_PILL on", C.DEFEND_DEAD_PILL == true)
check("HELM: CAPTURE_OWN_DEAD_NO_INTERCEPT on", C.CAPTURE_OWN_DEAD_NO_INTERCEPT == true)
check("HELM: BUILDER_POOL_PLACE_NODISPATCH_IDLE on", C.BUILDER_POOL_PLACE_NODISPATCH_IDLE == true)
check("values 8/15/1500/15/5/30",
  C.DEFEND_DEAD_PILL_ENEMY_TILES == 8 and C.DEFEND_DEAD_PILL_MAX_TANK_TILES == 15
  and C.DEFEND_DEAD_PILL_RECENT_TICKS == 1500 and C.DEFEND_DEAD_PILL_MIN_ARMOUR == 15
  and C.DEFEND_DEAD_PILL_MIN_SHELLS == 5 and C.DEFEND_DEAD_PILL_BASE_COST == 30)
for _, pn in ipairs({ "mast", "keel" }) do
  local pr = C.PRESETS and C.PRESETS[pn]
  check(pn .. ": all three knobs off", pr and pr.DEFEND_DEAD_PILL == false
    and pr.CAPTURE_OWN_DEAD_NO_INTERCEPT == false
    and pr.BUILDER_POOL_PLACE_NODISPATCH_IDLE == false)
end

-- g18 layout: our dead pill #14 at (126,136).
local PMX, PMY = 126, 136
local function mkpill(o)
  local p = { owner = "friendly", mx = PMX, my = PMY, health = 0, _died_tick = 10105 }
  for k, v in pairs(o or {}) do p[k] = v end
  return p
end
local function mkstate(enemies)
  return { tick = 10200, perc = { enemy_tanks = enemies or { { id = 3, mx = 128, my = 138 } } } }
end
local function mkinfo(o)
  local i = { armour = 40, shells = 30, objects = {} }
  for k, v in pairs(o or {}) do i[k] = v end
  return i
end

local ok, why = G.defend_dead_check(mkstate(), mkinfo(), mkpill(), 10200, 126, 132)
check("check: enemy near, we near, fresh death -> ok", ok, why)
ok, why = G.defend_dead_check(mkstate({ { id = 3, mx = 140, my = 136 } }), mkinfo(), mkpill(), 10200, 126, 132)
check("check: enemy 14 tiles off -> no_enemy", not ok and why == "no_enemy", why)
ok, why = G.defend_dead_check(mkstate(), mkinfo(), mkpill(), 10200, 126, 155)
check("check: tank 19 tiles off -> far", not ok and why == "far", why)
local p_nd = mkpill(); p_nd._died_tick = nil
ok, why = G.defend_dead_check(mkstate(), mkinfo(), p_nd, 10200, 126, 132)
check("check: death not seen -> no_death_tick", not ok and why == "no_death_tick", why)
ok, why = G.defend_dead_check(mkstate(), mkinfo(), mkpill({ _died_tick = 8000 }), 10200, 126, 132)
check("check: died 2200 ticks ago -> stale", not ok and why == "stale", why)
ok, why = G.defend_dead_check(mkstate(), mkinfo({ armour = 10 }), mkpill(), 10200, 126, 124)
check("check: outside radius, armour 10 -> armour", not ok and why == "armour", why)
ok, why = G.defend_dead_check(mkstate(), mkinfo({ shells = 3 }), mkpill(), 10200, 126, 124)
check("check: outside radius, shells 3 -> shells", not ok and why == "shells", why)
ok, why = G.defend_dead_check(mkstate(), mkinfo({ armour = 5, shells = 2 }), mkpill(), 10200, 126, 132)
check("check: inside radius waives armour + shells", ok, why)
local two = { { id = 3, mx = 128, my = 138 }, { id = 4, mx = 124, my = 138 } }
ok, why = G.defend_dead_check(mkstate(two), mkinfo(), mkpill(), 10200, 126, 132)
check("check: 2 foes vs us alone, builder alive -> ok", ok, why)
-- Hopeless: all five (builder dead, no covering pill, no ally, 2+ foes, carrying).
local HI = { man_status = C.LGM_DEAD, carried_pills = 1 }
ok, why = G.defend_dead_check(mkstate(two), mkinfo(HI), mkpill(), 10200, 126, 132, { pills = {} })
check("check: all five -> hopeless", not ok and why == "hopeless", why)
ok, why = G.defend_dead_check(mkstate(two), mkinfo({ man_status = C.LGM_DEAD, carried_pills = 0 }), mkpill(), 10200, 126, 132, { pills = {} })
check("check: not carrying -> ok", ok, why)
ok, why = G.defend_dead_check(mkstate(two), mkinfo(HI), mkpill(), 10200, 126, 132,
  { pills = { [7] = { mx = 130, my = 136, health = 9, owner = "friendly" } } })
check("check: live covering pill -> ok", ok, why)
ok, why = G.defend_dead_check(mkstate(two), mkinfo(HI), mkpill(), 10200, 126, 132,
  { pills = { [7] = { mx = 140, my = 136, health = 9, owner = "friendly" } } })
check("check: live pill out of range -> hopeless", not ok and why == "hopeless", why)
ok, why = G.defend_dead_check(mkstate({ two[1] }), mkinfo(HI), mkpill(), 10200, 126, 132, { pills = {} })
check("check: one foe -> ok", ok, why)
local ally = { type = OBJECT_TANK, info = 0, x = 125 * 256, y = 137 * 256 }
ok, why = G.defend_dead_check(mkstate(two), mkinfo({ objects = { ally } }), mkpill(), 10200, 126, 132)
check("check: 2 foes vs us + ally -> ok", ok, why)

-- Hold.
local hok, hwhy = G.defend_dead_hold(mkstate(), mkpill())
check("hold: dead, ours, enemy near -> hold", hok, hwhy)
hok, hwhy = G.defend_dead_hold(mkstate(), mkpill({ health = 3 }))
check("hold: alive -> end alive", not hok and hwhy == "alive", hwhy)
hok, hwhy = G.defend_dead_hold(mkstate(), mkpill({ owner = "hostile" }))
check("hold: enemy owns it -> end taken", not hok and hwhy == "taken", hwhy)
hok, hwhy = G.defend_dead_hold(mkstate({}), mkpill())
check("hold: no enemy near -> end no_enemy", not hok and hwhy == "no_enemy", hwhy)
hok, hwhy = G.defend_dead_hold(mkstate(), nil)
check("hold: pill gone -> end gone", not hok and hwhy == "gone", hwhy)

-- Swap.
local function drow(cost)
  return { cost = cost, goal = { kind = "defend_pill", dead_pill = true, target_id = 14,
                                 mx = 126, my = 133, pill_mx = PMX, pill_my = PMY } }
end
local function crow(cost, mx)
  return { cost = cost, goal = { kind = "capture_pill", mx = mx or PMX, my = PMY } }
end
local function other(cost) return { cost = cost, goal = { kind = "refuel" } } end
local W = { pills = { [14] = mkpill() } }

local st = mkstate()
local pool = { drow(50), crow(120), other(200) }
G.defend_dead_swap(st, W, pool)
check("swap: capture X #2 -> capture runs", pool[1].goal.kind == "capture_pill", pool[1].goal.kind)
check("swap: latch set", st._dd_swap and st._dd_swap.mx == PMX, st._dd_swap)

pool = { drow(50), other(100), crow(120) }
G.defend_dead_swap(st, W, pool)
check("swap: latched, capture X #3 -> capture still runs", pool[1].goal.kind == "capture_pill", pool[1].goal.kind)

st = mkstate()
pool = { drow(50), other(100), crow(120) }
G.defend_dead_swap(st, W, pool)
check("swap: no latch, capture X #3 -> defend runs", pool[1].goal.kind == "defend_pill", pool[1].goal.kind)
check("swap: no latch set", st._dd_swap == nil, st._dd_swap)

pool = { drow(50), other(100) }
G.defend_dead_swap(st, W, pool)
check("swap: no capture row -> defend runs", pool[1].goal.kind == "defend_pill")

local killed = crow(120); killed.wsim_killed = true
pool = { drow(50), killed }
G.defend_dead_swap(st, W, pool)
check("swap: #2 wsim_killed -> defend runs", pool[1].goal.kind == "defend_pill")

pool = { drow(50), crow(1e30) }
G.defend_dead_swap(st, W, pool)
check("swap: #2 cost 1e30 -> defend runs", pool[1].goal.kind == "defend_pill")

pool = { drow(50), crow(120, 99) }
G.defend_dead_swap(st, W, pool)
check("swap: #2 captures another pill -> defend runs", pool[1].goal.kind == "defend_pill")

pool = { drow(50), crow(120) }
pool._hyst_stick = pool[1]
G.defend_dead_swap(st, W, pool)
check("swap: stick put defend at #1 -> defend runs", pool[1].goal.kind == "defend_pill")

-- Latch clears when the capture row leaves the pool.
st = mkstate()
pool = { drow(50), crow(120) }
G.defend_dead_swap(st, W, pool)
pool = { drow(50), other(100) }
G.defend_dead_swap(st, W, pool)
check("swap: latch clears when capture X leaves", st._dd_swap == nil, st._dd_swap)

-- Latch clears when the pill is alive again.
st = mkstate()
pool = { drow(50), crow(120) }
G.defend_dead_swap(st, W, pool)
local W2 = { pills = { [14] = mkpill({ health = 4 }) } }
G.defend_dead_swap(st, W2, { other(10) })
check("swap: latch clears when the pill is alive", st._dd_swap == nil, st._dd_swap)

local saw_swap = false
for _, l in ipairs(LOG) do if l:find("DEFEND_DEAD_SWAP", 1, true) then saw_swap = true end end
if HAS_PRINT2 then
  check("swap: DEFEND_DEAD_SWAP line printed", saw_swap)
end

-- 2026-12-14 overnight follow-up (g18 pill #14 still lost: the row cost
-- 18.8 raw but paid switch 30 + commit 54.5 and lost to a place at 99.7).
check("HELM: DEFEND_DEAD_SWAP_TO_CAPTURE off", C.DEFEND_DEAD_SWAP_TO_CAPTURE == false)
for _, pn in ipairs({ "mast", "keel" }) do
  local pr = C.PRESETS and C.PRESETS[pn]
  check(pn .. ": DEFEND_DEAD_SWAP_TO_CAPTURE not on", pr and pr.DEFEND_DEAD_SWAP_TO_CAPTURE ~= true)
end
check("HELM: DEFEND_DEAD_PILL_HOLD_TILES = 11", C.DEFEND_DEAD_PILL_HOLD_TILES == 11)

-- Fix 2: hold radius 11 while running; entry still 8.
local e10 = { { id = 3, mx = 126, my = 146 } }   -- enemy 10 tiles from the pill
hok, hwhy = G.defend_dead_hold(mkstate(e10), mkpill())
check("hold: enemy 10 tiles off -> still holds (r=11)", hok, hwhy)
hok, hwhy = G.defend_dead_hold(mkstate({ { id = 3, mx = 126, my = 148 } }), mkpill())
check("hold: enemy 12 tiles off -> end no_enemy", not hok and hwhy == "no_enemy", hwhy)
ok, why = G.defend_dead_check(mkstate(e10), mkinfo(), mkpill(), 10200, 126, 132)
check("check: entry, enemy 10 tiles off -> no_enemy (r=8)", not ok and why == "no_enemy", why)
local st_run = mkstate(e10)
st_run.goal = { kind = "defend_pill", dead_pill = true, target_id = 14, mx = PMX, my = PMY,
                pill_mx = PMX, pill_my = PMY }
local dd
ok, why, dd = G.defend_dead_check(st_run, mkinfo(), mkpill(), 10200, 126, 132)
check("check: running on this pill, enemy 10 tiles off -> ok (r=11)", ok and dd.held, why)
local st_other = mkstate(e10)
st_other.goal = { kind = "defend_pill", dead_pill = true, target_id = 9, mx = 90, my = 90,
                  pill_mx = 90, pill_my = 90 }
ok, why = G.defend_dead_check(st_other, mkinfo(), mkpill(), 10200, 126, 132)
check("check: running on ANOTHER pill -> entry radius 8", not ok and why == "no_enemy", why)

-- Fix 1: the dead-pill row pays no switch / commitment (uncovered path).
do
  local AS = require("ally_state")
  AS.init()
  local Wu = { pills = { [14] = mkpill() }, bases = {}, tanks = {} }
  local iu = { player_number = 0, allies = 0x5, num_players = 4, objects = {},
               tankx = 126 * 256, tanky = 132 * 256, man_x = 126 * 256, man_y = 132 * 256,
               man_status = C.LGM_INTANK, trees = 5, gun_angle = 0, angle = 0, speed = 0,
               shells = 20, mines = 0, armour = 40 }
  local su = mkstate(); su.goal = { kind = "place_pill_strategic", mx = 120, my = 130 }
  local gd = { kind = "defend_pill", dead_pill = true, target_id = 14, mx = PMX, my = PMY,
               pill_mx = PMX, pill_my = PMY, repair = true }
  check("uncovered: dead-pill row, no ally -> true",
        G.defend_uncovered_row(su, Wu, iu, gd) == true)
  local sv = C.DEFEND_ALARM_UNCOVERED_NO_HYST
  C.DEFEND_ALARM_UNCOVERED_NO_HYST = false
  check("uncovered: dead-pill row ignores DEFEND_ALARM_UNCOVERED_NO_HYST",
        G.defend_uncovered_row(su, Wu, iu, gd) == true)
  C.DEFEND_ALARM_UNCOVERED_NO_HYST = sv
  su.goal = gd
  check("uncovered: already defending this pill -> false",
        G.defend_uncovered_row(su, Wu, iu, gd) == false)
  su.goal = { kind = "place_pill_strategic", mx = 120, my = 130 }
  C.DEFEND_DEAD_PILL = false
  check("uncovered: knob off -> false (no alarm on the goal)",
        G.defend_uncovered_row(su, Wu, iu, gd) == false)
  C.DEFEND_DEAD_PILL = true
end

-- Fix 3: builder.lua blocks the on-path farm while a dead-pill defend runs
-- or the swap latch holds (source check: M.decide needs a full engine).
do
  local f = io.open("builder.lua", "r"); local src = f:read("*a"); f:close()
  check("builder: onpath farm guarded by dead-pill defend / latch",
        src:find('and not %(C%.DEFEND_DEAD_PILL and %(state%._dd_swap%s+or %(state%.goal and state%.goal%.kind == "defend_pill" and state%.goal%.dead_pill%)%)%)') ~= nil)
  local f2 = io.open("goals.lua", "r"); local gsrc = f2:read("*a"); f2:close()
  check("goals: swap runs only with DEFEND_DEAD_SWAP_TO_CAPTURE",
        gsrc:find("if C%.DEFEND_DEAD_PILL and C%.DEFEND_DEAD_SWAP_TO_CAPTURE then%s+M%.defend_dead_swap") ~= nil)
end

-- C.DEFEND_DEAD_SUPPORT (2026-12-14, g18p14): knobs, the wins pass, the
-- dead pill as a full alarm, the stay spot and the support repair seed.
check("HELM: DEFEND_DEAD_SUPPORT on, heat shots 4",
  C.DEFEND_DEAD_SUPPORT == true and C.DEFEND_DEAD_SUPPORT_HEAT_SHOTS == 4)
check("HELM: DEFEND_SWEEP_HEAT on, min speed 8",
  C.DEFEND_SWEEP_HEAT == true and C.DEFEND_SWEEP_MIN_SPEED == 8)
for _, pn in ipairs({ "mast", "keel" }) do
  local pr = C.PRESETS[pn]
  check(pn .. ": DEFEND_DEAD_SUPPORT + DEFEND_SWEEP_HEAT off",
    pr.DEFEND_DEAD_SUPPORT == false and pr.DEFEND_SWEEP_HEAT == false)
end
do
  local function row(kind, cost, extra)
    local g = { kind = kind, mx = 130, my = 130 }
    for k, v in pairs(extra or {}) do g[k] = v end
    return { cost = cost, goal = g }
  end
  local st = mkstate()
  local pool = { row("place_pill_strategic", 14.7),
                 row("defend_pill", 19.7, { dead_pill = true, target_id = 14, pill_mx = PMX, pill_my = PMY }),
                 row("capture_pill", 52.9, { mx = PMX, my = PMY }),
                 row("capture_pill", 0.5, { reposition = true, target_id = 3 }),
                 row("attack_tank", 40),
                 row("refuel_at_base", 60) }
  G.defend_dead_wins_pass(st, pool)
  check("wins: place row rejected", pool[1].cost >= 1e29, pool[1].cost)
  check("wins: defend row kept", pool[2].cost == 19.7, pool[2].cost)
  check("wins: capture of the dead pill kept", pool[3].cost == 52.9, pool[3].cost)
  check("wins: REPO capture rejected", pool[4].cost >= 1e29, pool[4].cost)
  check("wins: attack_tank + refuel kept", pool[5].cost == 40 and pool[6].cost == 60)
  local saw = false
  for _, l in ipairs(LOG) do if l:find("DEFEND_DEAD_WINS", 1, true) then saw = true end end
  if HAS_PRINT2 then
    check("wins: DEFEND_DEAD_WINS line", saw)
  end
  local pool2 = { row("place_pill_strategic", 14.7), row("capture_pill", 0.5, { reposition = true }) }
  G.defend_dead_wins_pass(mkstate(), pool2)
  check("wins: no dead-pill row -> nothing rejected", pool2[1].cost == 14.7 and pool2[2].cost == 0.5)
  local pool3 = { row("place_pill_strategic", 14.7),
                  row("defend_pill", 1e30, { dead_pill = true, target_id = 14 }) }
  G.defend_dead_wins_pass(mkstate(), pool3)
  check("wins: rejected dead-pill row -> nothing rejected", pool3[1].cost == 14.7)
  C.DEFEND_DEAD_SUPPORT = false
  local pool4 = { row("place_pill_strategic", 14.7),
                  row("defend_pill", 19.7, { dead_pill = true, target_id = 14 }) }
  G.defend_dead_wins_pass(mkstate(), pool4)
  check("wins: knob off -> nothing rejected", pool4[1].cost == 14.7)
  C.DEFEND_DEAD_SUPPORT = true
end
do
  local AS = require("alarm_support")
  local live3 = { owner = "friendly", mx = 133, my = 124, health = 15 }
  local W3 = { pills = { [14] = mkpill(), [3] = live3 } }
  local st = mkstate()
  st.goal = { kind = "defend_pill", dead_pill = true, target_id = 14, mx = PMX, my = PMY,
              pill_mx = PMX, pill_my = PMY }
  local asp = AS.alarmed(st, W3)
  local a = asp and asp.by_id[14]
  check("support: dead pill is a FULL alarm entry",
    a ~= nil and a.level == "full" and a.dead == true and a.bonus == C.ALARM_SUPPORT_TILE_BONUS_FULL)
  local live2 = { owner = "friendly", mx = 128, my = 136, health = 15 }
  local W4 = { pills = { [14] = mkpill(), [2] = live2 } }
  -- 2026-12-14 (Andrew: "build all the pills in tank there"): a support pill
  -- no longer ends the trigger for the dead-pill defend's pill.
  local a4 = AS.alarmed(st, W4)
  check("support: a live pill within PSV2_SUPPORT_R -> still an entry (every carried pill goes)",
    a4 ~= nil and a4.by_id[14] ~= nil)
  st.goal = { kind = "attack_tank" }
  check("support: no dead-pill defend goal -> nil", AS.alarmed(st, W3) == nil)
  st.goal = { kind = "defend_pill", dead_pill = true, target_id = 14, mx = PMX, my = PMY }
  C.DEFEND_DEAD_SUPPORT = false
  check("support: knob off -> nil", AS.alarmed(st, W3) == nil)
  C.DEFEND_DEAD_SUPPORT = true
  W3.pills[14] = mkpill({ health = 5 })
  check("support: pill alive again -> nil", AS.alarmed(st, W3) == nil)
end
do
  local f = io.open("init.lua", "r"); local src = f:read("*a"); f:close()
  check("init: dead-pill defend hands the dead pill to the stay spot",
    src:find("if _dok and C%.DEFEND_DEAD_SUPPORT then.-p = dp") ~= nil)
  local f2 = io.open("builder_pool.lua", "r"); local bsrc = f2:read("*a"); f2:close()
  check("builder_pool: the heated support pill is repaired first",
    bsrc:find('if rp then px, py, src = rp%.mx, rp%.my, "dead_support_repair" end') ~= nil)
  local f3 = io.open("steering.lua", "r"); local ssrc = f3:read("*a"); f3:close()
  check("steering: the dead-pill defend runs the defend heat",
    ssrc:find("goal%.alarm or %(C%.DEFEND_DEAD_SUPPORT and goal%.dead_pill%)") ~= nil)
end

-- Pillbox Tag (2026-12-17, Andrew: "defend_pill was added later and should
-- be tweaked for pillbox tag"). pilltag_guard_quickly_takes_prize_a_hunter_kills:
-- the guard's dead prize one square off, the hunter 6 tiles off. Outside Pill
-- Tag the dead-pill defend row is still offered there, unchanged. Pill Tag's
-- script sends DEFEND_DEAD_PILL=false to every part (the prize is its only
-- pillbox), and the knob gates the whole row, so the pick-up is capture_pill's.
do
  local pg = { { id = 1, mx = 141, my = 145 } }
  local pr = mkpill({ mx = 141, my = 139, _died_tick = 892 })
  local dok, dwhy = G.defend_dead_check({ tick = 893, perc = { enemy_tanks = pg } },
    mkinfo({ shells = 0 }), pr, 893, 142, 138)
  check("pilltag layout, plain game: dead-pill defend row still offered", dok, dwhy)
  local f = io.open("goals.lua", "r"); local gsrc = f:read("*a"); f:close()
  check("goals: DEFEND_DEAD_PILL off offers no dead-pill defend row",
    gsrc:find("if C%.DEFEND_DEAD_PILL then%s+local dok, dwhy, dd = M%.defend_dead_check") ~= nil)
  -- The script, from this folder or from opt/.
  local sf = io.open("../../data/mods/PillboxTag.scenario.lua", "r")
          or io.open("../../../data/mods/PillboxTag.scenario.lua", "r")
  check("PillboxTag.scenario.lua found", sf ~= nil)
  if sf then
    local ssrc = sf:read("*a"); sf:close()
    local shared = ssrc:match("\nlocal SHARED = (%b{})")
    local defaults = ssrc:match("\nlocal DEFAULTS = (%b{})")
    check("Pill Tag: every part gets DEFEND_DEAD_PILL = false",
      shared ~= nil and shared:find("\n%s*DEFEND_DEAD_PILL%s*=%s*false,") ~= nil)
    check("Pill Tag: DEFAULTS has the brain's DEFEND_DEAD_PILL = true",
      defaults ~= nil and defaults:find("\n%s*DEFEND_DEAD_PILL%s*=%s*true,") ~= nil)
  end
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
