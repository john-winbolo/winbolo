-- =========================================================================
-- test_pp_default_shares.lua -- standalone unit tests (2026-12-04) for the
-- PP_DEFAULT_* knobs: the normal pill portfolio shares when no "portfolio="
-- token is given. HELM 20/50/30/0 (no utility reserve in tanks); MAST and
-- KEEL 20/45/20/15 (the old shares).
--   1. knobs: 20/50/30/0 by default; MAST and KEEL rows give 20/45/20/15.
--   2. module load: live targets = the knobs, source "default".
--   3. utility share 0: utility target 0 for every total; no lost pill.
--   4. PLACE_HOLD_UTIL: 1 carried, utility 1 -> no hold (HELM).
--   5. utility to aggro adds 0; win shares on and off.
--   6. MAST: refresh_defaults gives 20/45/20/15 exactly; the hold is back.
--   7. a portfolio= share survives refresh_defaults.
--   8. a fresh module load under MAST reads the old shares exactly.
--   9. a take still gets a pill: GET_PILL_BLOCKERS picks and fetches one
--      at utility 0 (HELM) as at MAST.
-- No engine: influence is a stub, every tile is placeable.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_pp_default_shares.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C      = require("constants")
C.PP_UTIL_PER_PILLS = 0   -- 2026-12-10: this file tests the utility share rule (ceil(total / 8): test_pp_util_per_pills.lua)
C.PLACE_STRATEGIC_V2 = false   -- 2026-12-06: this file tests the old placement scan (knob on: test_place_strategic_v2.lua)
C.REPAIR_BOOST, C.REPAIR_SMALL_TOPUP = false, false
local U      = require("util")
local cpf    = require("cpathfinder")
local threat = require("threat")
local PP     = require("pill_portfolio")
local danger = require("danger")
local squad  = require("squad")
local ally_state = require("ally_state")
local G      = require("goals")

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

-- The knob values as the module saw them at load (before any test change).
local LOAD = { PP.TARGET_BACK, PP.TARGET_FRONT, PP.TARGET_AGGRO, PP.TARGET_UTIL,
               PP.targets_source, PP.targets_label() }
local KNOB = { C.PP_DEFAULT_BACK, C.PP_DEFAULT_FRONT, C.PP_DEFAULT_AGGRO, C.PP_DEFAULT_UTIL }

-- ── Engine stand-ins ─────────────────────────────────────────────────────
cpf.influence_at   = function(x, y) return (x < 150) and -30 or 20 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function() return true end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
threat.at          = function() return 0 end
threat.coverage_at = function() return 0 end
threat.pill_at     = function() return 0 end
danger.should_panic_build = function() return false, 0, "test" end
danger.tank_fire_age = function() return nil, nil end
squad.blitz_shot_lines = function() return nil end
_G.cpf_dijkstra_lookup_by_kind = function() return 20 end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.KIND_NORMAL = 0
ally_state.init()

C.BLITZ_NO_BUILD_ACTIVE    = false
C.PLACE_PILL_MAN_PATH_SAFE = false
C.PLACE_PILL_BEHIND_ONLY   = false
C.STRATEGIC_PLACE_MIN_SCORE       = -1e9
C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = -1e9
C.FOCUS_SPIKE_ENABLED = false

local function base(mx, my, owner) return { mx = mx, my = my, owner = owner } end
local function pill(mx, my, owner, hp, in_tank)
  return { mx = mx, my = my, owner = owner, health = hp or 15, in_tank = in_tank or nil }
end
local function info_at(mx, my, carried)
  return { tankx = mx * 256 + 128, tanky = my * 256 + 128,
           carried_pills = carried or 1, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 0 }
end
local function bases(nf, nh)
  local b = {}
  for i = 1, nf do b[#b + 1] = base(200 + i * 2, 20, "friendly") end
  for i = 1, nh do b[#b + 1] = base(10 + i * 2, 240, "hostile") end
  return b
end
local function same4(t, b, f, a, u)
  return t.back == b and t.front == f and t.aggro == a and t.utility == u
end

local eval_pps
do
  local i = 1
  while true do
    local n, v = debug.getupvalue(G.score_place_tile, i)
    if not n then break end
    if n == "eval_place_pill_strategic" then eval_pps = v end
    i = i + 1
  end
end

-- The hold rule with one carried pill in this tank (utility 1), plus
-- `ally_n` allied pills in tanks and `placed` friendly pills deployed on
-- our ground (x >= 150, back role). Answers the PLACE_HOLD_UTIL viz hint.
local function hold_cat(ally_n, placed)
  local ps = { pill(160, 104, "friendly", 15, true) }
  for i = 1, (ally_n or 0) do ps[#ps + 1] = pill(170 + i, 104, "allied", 15, true) end
  for i = 1, (placed or 0) do ps[#ps + 1] = pill(200 + i * 3, 60, "friendly", 15) end
  local hs = { tick = 7000, perc = { enemy_tanks = {} } }
  eval_pps(hs, { pills = ps, bases = bases(4, 1) }, info_at(160, 104, 1),
           160, 104, false, 40, nil)
  return hs._place_need_cat
end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
check("default 20/50/30/0", KNOB[1] == 0.20 and KNOB[2] == 0.50 and KNOB[3] == 0.30
      and KNOB[4] == 0, table.concat(KNOB, "/"))
local M, K = C.PRESETS.mast, C.PRESETS.keel
check("MAST rows 0.45 / 0.20 / 0.15", M.PP_DEFAULT_FRONT == 0.45 and M.PP_DEFAULT_AGGRO == 0.20
      and M.PP_DEFAULT_UTIL == 0.15)
check("KEEL rows 0.45 / 0.20 / 0.15", K.PP_DEFAULT_FRONT == 0.45 and K.PP_DEFAULT_AGGRO == 0.20
      and K.PP_DEFAULT_UTIL == 0.15)
check("BACK unchanged (no row needed)", KNOB[1] == 0.20 and M.PP_DEFAULT_BACK == nil)
check("KEEL focus presets inherit the old shares",
      C.PRESETS.keel_focus.PP_DEFAULT_UTIL == 0.15
      and C.PRESETS.keel_focus_bench.PP_DEFAULT_UTIL == 0.15)

-- ── 2. module load ───────────────────────────────────────────────────────
print("2. module load")
check("live targets = the knobs", LOAD[1] == KNOB[1] and LOAD[2] == KNOB[2]
      and LOAD[3] == KNOB[3] and LOAD[4] == KNOB[4])
check("source default", LOAD[5] == "default", LOAD[5])
check("label tgt 20/50/30/0 (default)", LOAD[6] == "tgt 20/50/30/0 (default)", LOAD[6])
check("normal shares = the knobs", PP.normal.back == 0.20 and PP.normal.front == 0.50
      and PP.normal.aggro == 0.30 and PP.normal.util == 0 and PP.normal.source == "default")

-- ── 3. utility share 0 ───────────────────────────────────────────────────
print("3. utility share 0")
check("targets(1): front 1", same4(PP.targets(1), 0, 1, 0, 0))
check("targets(2): front 2", same4(PP.targets(2), 0, 2, 0, 0))
check("targets(3): 0/2/1/0", same4(PP.targets(3), 0, 2, 1, 0))
check("targets(10): 2/5/3/0", same4(PP.targets(10), 2, 5, 3, 0))
check("targets(0): all 0", same4(PP.targets(0), 0, 0, 0, 0))
check("util 0 and sum = total for every total 1..60", (function()
  for n = 1, 60 do
    local t = PP.targets(n)
    if t.utility ~= 0 or t.back + t.front + t.aggro ~= n then return false end
  end
  return true end)())

-- ── 4. PLACE_HOLD_UTIL ───────────────────────────────────────────────────
print("4. PLACE_HOLD_UTIL")
check("eval reachable", eval_pps ~= nil)
check("1 carried, utility 1: no hold", hold_cat(0, 0) ~= "util_reserve", tostring(hold_cat(0, 0)))
check("1 carried + 1 ally carried, 12 placed: no hold",
      hold_cat(1, 12) ~= "util_reserve", tostring(hold_cat(1, 12)))

-- ── 5. utility to aggro, win shares ──────────────────────────────────────
print("5. utility to aggro, win shares")
PP.set_u2a(true)
check("u2a on: shares unchanged 20/50/30/0", PP.TARGET_BACK == 0.20 and PP.TARGET_FRONT == 0.50
      and PP.TARGET_AGGRO == 0.30 and PP.TARGET_UTIL == 0)
check("u2a on: label", PP.targets_label() == "tgt 20/50/30/0 (default+u2a)", PP.targets_label())
PP.set_u2a(false)
check("u2a off: default", PP.targets_label() == "tgt 20/50/30/0 (default)", PP.targets_label())
PP.set_win(true)
check("win on: the FOCUS_SPIKE_WIN shares", PP.TARGET_BACK == C.FOCUS_SPIKE_WIN_BACK
      and PP.TARGET_UTIL == C.FOCUS_SPIKE_WIN_UTIL and PP.targets_source == "win")
check("win on: normal targets still 20/50/30/0", same4(PP.normal_targets(10), 2, 5, 3, 0))
PP.set_win(false)
check("win off: back to default", PP.targets_label() == "tgt 20/50/30/0 (default)", PP.targets_label())

-- ── 6. MAST ──────────────────────────────────────────────────────────────
print("6. MAST")
local saved = {}
for k, v in pairs(M) do saved[k] = C[k]; C[k] = v end
check("refresh_defaults answers true", PP.refresh_defaults() == true)
check("MAST shares exactly 0.20 / 0.45 / 0.20 / 0.15",
      PP.TARGET_BACK == 0.20 and PP.TARGET_FRONT == 0.45 and PP.TARGET_AGGRO == 0.20
      and PP.TARGET_UTIL == 0.15 and PP.targets_source == "default", PP.targets_label())
check("MAST label tgt 20/45/20/15 (default)", PP.targets_label() == "tgt 20/45/20/15 (default)",
      PP.targets_label())
check("MAST targets(10): 2/4/2/2", same4(PP.targets(10), 2, 4, 2, 2))
check("MAST: 1 carried, utility 1 = reserve 1: hold", hold_cat(0, 0) == "util_reserve",
      tostring(hold_cat(0, 0)))
check("refresh again: no change", PP.refresh_defaults() == false)
-- refresh while a switch is on keeps the switch
PP.set_u2a(true)
for k, v in pairs(saved) do C[k] = v end
PP.refresh_defaults()
check("refresh with u2a on: HELM shares + u2a", PP.targets_label() == "tgt 20/50/30/0 (default+u2a)",
      PP.targets_label())
PP.set_u2a(false)
check("back to HELM default", PP.targets_label() == "tgt 20/50/30/0 (default)", PP.targets_label())

-- ── 7. portfolio= survives refresh_defaults ──────────────────────────────
print("7. portfolio= token")
PP.set_targets(0.30, 0.40, 0.20, 0.10, "init_arg")    -- as init.lua's parser
for k, v in pairs(M) do C[k] = v end
check("refresh_defaults leaves init_arg shares", PP.refresh_defaults() == false
      and PP.targets_label() == "tgt 30/40/20/10 (init_arg)", PP.targets_label())
for k, v in pairs(saved) do C[k] = v end
PP.set_targets(KNOB[1], KNOB[2], KNOB[3], KNOB[4], "default")
check("reset: tgt 20/50/30/0 (default)", PP.targets_label() == "tgt 20/50/30/0 (default)",
      PP.targets_label())

-- ── 8. fresh load under MAST ─────────────────────────────────────────────
print("8. fresh load under MAST")
for k, v in pairs(M) do C[k] = v end
package.loaded["pill_portfolio"] = nil
local PP2 = require("pill_portfolio")
check("fresh load: 0.20 / 0.45 / 0.20 / 0.15 (default)",
      PP2.TARGET_BACK == 0.20 and PP2.TARGET_FRONT == 0.45 and PP2.TARGET_AGGRO == 0.20
      and PP2.TARGET_UTIL == 0.15 and PP2.targets_source == "default", PP2.targets_label())
check("fresh load: MAST targets(7) 1/3/1/2", same4(PP2.targets(7), 1, 3, 1, 2))
for k, v in pairs(saved) do C[k] = v end
package.loaded["pill_portfolio"] = PP

-- ── 9. a take can still get a pill (GET_PILL_BLOCKERS) ───────────────────
-- The fetch for a take is not gated on the utility share: gpb_start's skips
-- are human_ally / blitz / double_take / charge_now / no_ppt / inboat /
-- carrying, and gpb_pick reads the portfolio targets only for the
-- reposition position score (the back/front surplus discount).
print("9. a take still gets a pill")
local A = require("attack")
local function gpb_world()
  local ps = {}
  ps[1] = pill(163, 104, "friendly", 5)      -- back pill 3 tiles east
  ps[2] = pill(140, 104, "hostile", 15)      -- the take's target
  -- GPB_TEAM_CAP (2026-12-05): 4 team pills -> cap floor(4 * 0.25) = 1.
  -- Three far back pills, out of range of the tank and the target.
  ps[3] = pill(200, 200, "friendly", 15)
  ps[4] = pill(205, 200, "friendly", 15)
  ps[5] = pill(210, 200, "friendly", 15)
  return { pills = ps, bases = bases(0, 1) }
end
local function gpb_try()
  local st = { tick = 8000, perc = { enemy_tanks = {} } }
  local w = gpb_world()
  local info = info_at(160, 104, 0)
  local f, why = A.gpb_pick(st, w, info, 2, 8000)
  local goal = { kind = "attack_pill", target_id = 2, mx = 140, my = 104,
                 _is_ppt = true, _shield_scan = {} }
  local saved_gpb = C.GET_PILL_BLOCKERS
  C.GET_PILL_BLOCKERS = true
  local started = A.gpb_start(st, w, info, goal, 8000)
  C.GET_PILL_BLOCKERS = saved_gpb
  return f, why, started, st, goal
end
check("PP util target is 0 here", PP.TARGET_UTIL == 0 and PP.targets(1).utility == 0)
do
  local f, why, started, st, goal = gpb_try()
  check("HELM: gpb_pick picks our back pill", f ~= nil and f.pid == 1 and f.cat == "back",
        f and (tostring(f.pid) .. " " .. tostring(f.cat)) or tostring(why))
  check("HELM: gpb_start fetches it (capture_pill _for_take)",
        started == true and st._gpb ~= nil and goal.kind == "capture_pill"
        and goal._for_take == 2, tostring(started) .. " " .. tostring(goal.kind))
end
for k, v in pairs(M) do C[k] = v end
PP.refresh_defaults()
do
  local f, _, started = gpb_try()
  check("MAST: the same pill and the same start",
        f ~= nil and f.pid == 1 and started == true, f and f.pid)
end
for k, v in pairs(saved) do C[k] = v end
PP.refresh_defaults()

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
