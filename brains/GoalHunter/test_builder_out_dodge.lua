-- =========================================================================
-- test_builder_out_dodge.lua -- standalone unit tests (2026-12-11) for
-- C.BUILDER_OUT_DODGE: while our builder is out, each re-sim tests the
-- tank's plan, and when it kills him, 4 inputs held from the tank's
-- heading now (straight, left, right, brake). danger.builder_out_dodge,
-- danger._bod_pick, danger.bo_dodge_keys, danger.builder_move_veto.
-- The prediction is stubbed (danger._bod_eval_hook): each candidate's
-- result is set by the test.
--   1. knobs and values.
--   2. the pick: plan clean, first clean input, least damage on a tie,
--      none clean (the latest kill).
--   3. the log line.
--   4. the veto: runs every bo_resim_iv ticks, holds the picked keys until
--      the next run, drops them when the plan is clean or he is home.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_builder_out_dodge.lua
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
_G.clock_us = function() return os.clock() * 1e6 end
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.KEY_SHOOT, _G.KEY_TURNLEFT, _G.KEY_TURNRIGHT = 0x01, 0x04, 0x08
_G.KEY_FASTER, _G.KEY_SLOWER = 0x10, 0x20
_G.get_terrain = function() return 7 end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.OBJECT_HOSTILE = 1
if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end

local C = require("constants")
local danger = require("danger")

local pass, fail = 0, 0
local function check(name, ok, got)
  if ok then
    pass = pass + 1
    print("  ok   " .. name)
  else
    fail = fail + 1
    print("  FAIL " .. name .. (got ~= nil and ("  (got " .. tostring(got) .. ")") or ""))
  end
end
local function last(pat)
  for i = #LOG, 1, -1 do
    if LOG[i]:match(pat) then return LOG[i] end
  end
  return nil
end
local function count(pat)
  local n = 0
  for _, l in ipairs(LOG) do if l:match(pat) then n = n + 1 end end
  return n
end

-- The stub: R[name] = { t = kill tick or nil, dmg = tank damage }.
local R = {}
local CALLS = {}
danger._bod_eval_hook = function(cand)
  CALLS[#CALLS + 1] = cand.name
  local r = R[cand.name] or {}
  return r.t and { t = r.t, how = "expiry" } or nil, r.dmg or 0
end
local function info_out()
  return { man_status = C.LGM_MOVING, man_x = 1000, man_y = 1000,
           tankx = 26000, tanky = 34000, objects = {} }
end
local function dodge(res)
  for k in pairs(R) do R[k] = nil end
  for k, v in pairs(res) do R[k] = v end
  for i = #CALLS, 1, -1 do CALLS[i] = nil end
  LOG = {}
  local st = {}
  local cand, h = danger.builder_out_dodge(st, {}, info_out(), 500)
  return cand, h
end

print("1. knobs")
do
  check("BUILDER_OUT_DODGE on", C.BUILDER_OUT_DODGE == true)
  check("PRESETS.mast off", C.PRESETS.mast.BUILDER_OUT_DODGE == false)
  check("PRESETS.keel off", C.PRESETS.keel.BUILDER_OUT_DODGE == false)
  check("horizon 100", C.BUILDER_OUT_RESIM_HORIZON == 100)
  local ok = true
  for lv = 1, 10 do
    if C.BRAIN_CAPACITY_LEVELS[lv].bo_resim_iv ~= 5 then ok = false end
  end
  check("every tier row: bo_resim_iv 5", ok)
end

print("2. the pick")
do
  local cand, h = dodge({})
  check("plan clean: no input (normal driving)", cand == nil and h == nil)
  check("plan clean: only the plan is tested", #CALLS == 1 and CALLS[1] == "plan", table.concat(CALLS, ","))

  cand, h = dodge({ plan = { t = 40 }, straight = { t = 30 }, left = {}, right = {}, brake = {} })
  check("plan hits: all 4 inputs tested, in order",
        table.concat(CALLS, ",") == "plan,straight,left,right,brake", table.concat(CALLS, ","))
  check("first clean input: left", cand and cand.name == "left" and cand.turn == -1 and cand.accel == 1,
        cand and cand.name)
  check("the plan's hit comes back", h and h.t == 40)

  cand = dodge({ plan = { t = 40 }, straight = { t = 30 }, left = { dmg = 3 }, right = { dmg = 1 }, brake = { dmg = 1 } })
  check("clean inputs: least tank damage (right)", cand and cand.name == "right", cand and cand.name)
  cand = dodge({ plan = { t = 40 }, straight = { dmg = 2 }, left = { dmg = 2 }, right = { t = 9 }, brake = { dmg = 2 } })
  check("equal damage: the first clean one (straight)", cand and cand.name == "straight", cand and cand.name)

  cand = dodge({ plan = { t = 40 }, straight = { t = 30 }, left = { t = 55 }, right = { t = 70 }, brake = { t = 12 } })
  check("none clean: the latest kill (right)", cand and cand.name == "right", cand and cand.name)
  if HAS_PRINT2 then
    check("none clean: rule=latest logged", last("rule=latest") ~= nil, LOG[#LOG])
  end
  cand = dodge({ plan = { t = 40 }, straight = { t = 70 }, left = { t = 70 }, right = {t = 20 }, brake = { t = 12 } })
  check("none clean, a tie: the first (straight)", cand and cand.name == "straight", cand and cand.name)
  cand = dodge({ plan = { t = 40 }, straight = { t = 30 }, left = { t = 55 }, right = { t = 20 }, brake = { t = 60, dmg = 0 } })
  check("brake: no turn, brake key", cand and cand.name == "brake" and cand.turn == 0 and cand.accel == -1,
        cand and cand.name)

  -- The pick alone.
  local i, rule = danger._bod_pick({ { name = "plan" } })
  check("_bod_pick: plan clean", i == nil and rule == "plan")
  i, rule = danger._bod_pick({ { name = "plan", hit = { t = 5 } }, { name = "a", dmg = 0 },
                               { name = "b", hit = { t = 9 }, dmg = 0 } })
  check("_bod_pick: clean", i == 2 and rule == "clean")

  -- BUILDER_OUT_DODGE_PLAN_FALLBACK: none clean, the plan's kill is the mark.
  local none_later = { { name = "plan", hit = { t = 40 } }, { name = "a", hit = { t = 30 } },
                       { name = "b", hit = { t = 40 } } }
  local one_later = { { name = "plan", hit = { t = 40 } }, { name = "a", hit = { t = 30 } },
                      { name = "b", hit = { t = 41 } }, { name = "c", hit = { t = 41 } } }
  local saved = C.BUILDER_OUT_DODGE_PLAN_FALLBACK
  C.BUILDER_OUT_DODGE_PLAN_FALLBACK = true
  i, rule = danger._bod_pick(none_later)
  check("fallback on: none later than the plan: keep it", i == nil and rule == "keep", tostring(i) .. " " .. rule)
  i, rule = danger._bod_pick(one_later)
  check("fallback on: strictly later, the first (b)", i == 3 and rule == "latest", tostring(i) .. " " .. rule)
  C.BUILDER_OUT_DODGE_PLAN_FALLBACK = false
  i, rule = danger._bod_pick(none_later)
  check("fallback off: the latest of the inputs (b)", i == 3 and rule == "latest", tostring(i) .. " " .. rule)
  i, rule = danger._bod_pick({ { name = "plan", hit = { t = 40 } }, { name = "a", hit = { t = 10 } } })
  check("fallback off: an earlier kill is still picked (a)", i == 2 and rule == "latest", tostring(i) .. " " .. rule)
  C.BUILDER_OUT_DODGE_PLAN_FALLBACK = saved
  check("HELM BUILDER_OUT_DODGE_PLAN_FALLBACK = true", C.BUILDER_OUT_DODGE_PLAN_FALLBACK == true)
  check("mast/keel BUILDER_OUT_DODGE_PLAN_FALLBACK = false",
        C.PRESETS.mast.BUILDER_OUT_DODGE_PLAN_FALLBACK == false
        and C.PRESETS.keel.BUILDER_OUT_DODGE_PLAN_FALLBACK == false)
end

print("3. the log")
do
  dodge({ plan = { t = 59 }, straight = { t = 30 }, left = {}, right = { t = 44 }, brake = {} })
  local l = last("^BUILDER_OUT_DODGE")
  if HAS_PRINT2 then
    check("one line", count("^BUILDER_OUT_DODGE") == 1)
    check("line shape", l and l:match("^BUILDER_OUT_DODGE t=500 cands=plan:hit@%+59,straight:hit@%+30,left:ok,right:hit@%+44,brake:ok pick=left rule=clean kept=%d+ dropped=%d+ us=%-?%d+$") ~= nil, l)
  end
  dodge({})
  l = last("^BUILDER_OUT_DODGE")
  if HAS_PRINT2 then
    check("plan clean line", l and l:match("^BUILDER_OUT_DODGE t=500 cands=plan:ok pick=plan rule=plan kept=0 dropped=0 us=") ~= nil, l)
  end
end

print("4. the veto and the held keys")
do
  local st = { _capacity = { bo_resim_iv = 5 }, _lgm_dispatch = { tick = 400, x = 100, y = 100 } }
  local W = {}
  local goal = { kind = "defend", target_id = 1 }
  for k in pairs(R) do R[k] = nil end
  R.plan, R.straight, R.left, R.right, R.brake = { t = 40 }, { t = 20 }, { t = 30 }, {}, {}
  LOG = {}
  danger.builder_move_veto(st, W, info_out(), goal, 500, nil)
  check("first tick out: no run", count("^BUILDER_RESIM") == 0 and st._bo_keys == nil)
  danger.builder_move_veto(st, W, info_out(), goal, 504, nil)
  check("not due at +4", count("^BUILDER_RESIM") == 0)
  danger.builder_move_veto(st, W, info_out(), goal, 505, nil)
  if HAS_PRINT2 then
    check("due at +5: one run, both lines", count("^BUILDER_RESIM") == 1 and count("^BUILDER_OUT_DODGE") == 1)
  end
  local bk = st._bo_keys
  check("right held until the next run", bk and bk.name == "right" and bk.until_t == 510,
        bk and (bk.name .. "@" .. bk.until_t))
  check("no lock made", st._send_steer == nil)
  -- steering: the held keys replace the turn and speed keys; fire stays.
  local keys, taps = danger.bo_dodge_keys(st, info_out(), bit.bor(KEY_TURNLEFT, KEY_SLOWER, KEY_SHOOT), KEY_TURNLEFT, 507)
  check("keys: right + faster + shoot", keys == bit.bor(KEY_TURNRIGHT, KEY_FASTER, KEY_SHOOT), keys)
  check("taps: turn taps dropped", taps == 0, taps)
  -- The next run: the plan is clean, the keys drop.
  R.plan = {}
  danger.builder_move_veto(st, W, info_out(), goal, 510, nil)
  check("plan clean: keys dropped", st._bo_keys == nil)
  keys = danger.bo_dodge_keys(st, info_out(), KEY_TURNLEFT, 0, 511)
  check("normal driving after", keys == KEY_TURNLEFT)
  -- Held keys run out after their until tick.
  st._bo_keys = { name = "brake", turn = 0, accel = -1, until_t = 520 }
  keys = danger.bo_dodge_keys(st, info_out(), KEY_FASTER, 0, 521)
  check("past until_t: keys dropped", keys == KEY_FASTER and st._bo_keys == nil)
  -- Home: keys drop.
  st._bo_keys = { name = "brake", turn = 0, accel = -1, until_t = 600 }
  local home = info_out()
  home.man_status = C.LGM_INTANK
  keys = danger.bo_dodge_keys(st, home, KEY_FASTER, 0, 530)
  check("home: keys dropped", keys == KEY_FASTER and st._bo_keys == nil)
  -- The knob off: the old re-sim (no dodge line). The same scene as the
  -- knob on would dodge (the plan kills him, straight is clean): no input
  -- is run or held.
  C.BUILDER_OUT_DODGE = false
  st._bo_plan, st._bo_keys = nil, nil
  for k in pairs(R) do R[k] = nil end
  R.plan, R.straight = { t = 40 }, {}
  for i = #CALLS, 1, -1 do CALLS[i] = nil end
  LOG = {}
  danger.builder_move_veto(st, W, info_out(), goal, 700, nil)
  danger.builder_move_veto(st, W, info_out(), goal, 705, nil)
  check("knob off: the tier row is not used (no run at +5)", count("^BUILDER_RESIM") == 0)
  danger.builder_move_veto(st, W, info_out(), goal, 750, nil)
  if HAS_PRINT2 then
    check("knob off: run at +50, no dodge line", count("^BUILDER_RESIM") == 1 and count("^BUILDER_OUT_DODGE") == 0)
  end
  check("knob off: no input run", #CALLS == 0, table.concat(CALLS, ","))
  check("knob off: no keys held", st._bo_keys == nil)
  keys = danger.bo_dodge_keys(st, info_out(), KEY_TURNLEFT, 0, 751)
  check("knob off: normal driving", keys == KEY_TURNLEFT, keys)
  C.BUILDER_OUT_DODGE = true
end

print("5. the blast point on our tank (engine values)")
do
  -- tests/unit/test_tank_blast_at_tank.c: a shell fired east from a tank
  -- starts 160 wu out (shell_start_add 5 steps of 32) and moves 32 a tick.
  -- The target tank stands 768 east of the shooter. The engine hits it on
  -- game tick 16 (TBT_HIT_TICK) and the shell explodes at its own place,
  -- 96 wu short of the target's centre (TBT_SHELL_STOP_SHORT): 672 east of
  -- the shooter. fly_shell (the dodge's hit and builder test) must end
  -- there, not on the tank's centre.
  local SX, SY = 100 * 256 + 128, 120 * 256 + 128
  local info = { tankx = SX + 768, tanky = SY, player_number = 0, objects = {} }
  local ob = { type = OBJECT_SHOT, x = SX + 160, y = SY, angle = 64, life = 40,
               owner = 3, idnum = 9 }
  local x, y, t = danger._bod_blast({ pills = {}, pill_at = {} }, info, ob, 0, nil)
  -- The shell in our view is one tick on from its fire tick (the engine's
  -- tick 1 is its first move): the engine's tick 16 is flight tick 16.
  check("blast tick: 16", t == 16, t)
  check("blast x: 672 east of the shooter (96 short of the centre)",
        x and math.floor(x + 0.5) == SX + 672, x and (x - SX))
  check("blast y: on the lane", y and math.floor(y + 0.5) == SY, y)
  -- The same shell at a tank on a track: the blast is on the shell's path
  -- where it first enters the hit circle of the track point on that tick.
  local trk = {}
  for k = 1, 30 do trk[2 * k - 1], trk[2 * k] = SX + 768 - 8 * k, SY end
  x, y, t = danger._bod_blast({ pills = {}, pill_at = {} }, info, ob, 30, trk)
  -- Tick k: the shell at 160 + 32k, the tank at 768 - 8k: 608 - 40k < 112
  -- first at k = 13 (88): the shell at 576.
  check("moving tank: tick 13", t == 13, t)
  check("moving tank: blast at 576", x and math.floor(x + 0.5) == SX + 576, x and (x - SX))
end

danger._bod_eval_hook = nil
print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
