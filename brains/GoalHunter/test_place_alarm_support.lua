-- =========================================================================
-- test_place_alarm_support.lua -- standalone unit tests (2026-12-05) for
-- C.PLACE_ALARM_SUPPORT (constants.lua), from debug session
-- 20261205_155332_1_shakedown_chew bot1 t=17697/18047/18079: friendly pill
-- #0 had its defend alarm ON, the bot carried 2 pills, and a cost-1 strategic
-- placement 13+ tiles from #0 beat defend_pill every time.
--   * knob on: the alarm pool's DEFEND_ALARM_ON pill pulls the placement scan
--     to the disc of radius 6 around it (even past the tank square), and a
--     tile with the attacker within PILL_FIRE_RANGE gets + ATTACKER_BONUS;
--   * no valid tile in the disc: no placement row (defend wins);
--   * knob off, or no alarm: the old tank-centred pick.
-- No engine: influence +20 everywhere, every tile placeable unless a case
-- says not, every path costs 10.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_place_alarm_support.lua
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
_G.cpf_dijkstra_trace_path_by_kind = function() return nil end   -- defend: "disc" fallback
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.cpf_lgm_travel_ticks_map = function() return 10 end
_G.KIND_NORMAL = 0

local C       = require("constants")
C.PP_UTIL_PER_PILLS = 0   -- 2026-12-10: this file needs no utility reserve (ceil(total / 8): test_pp_util_per_pills.lua)
C.DEFEND_ALARM_V2 = false   -- 2026-12-06: this file tests the old alarm (knob on: test_defend_alarm_v2.lua)
C.PLACE_STRATEGIC_V2 = false   -- 2026-12-06: this file tests the old placement scan (knob on: test_place_strategic_v2.lua)
local U       = require("util")
local cpf     = require("cpathfinder")
local threat  = require("threat")
local PP      = require("pill_portfolio")
local danger  = require("danger")
local squad   = require("squad")
local builder = require("builder")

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

-- ── 0. knobs (before any test changes them) ──────────────────────────────
print("0. knobs")
check("PLACE_ALARM_SUPPORT default true", C.PLACE_ALARM_SUPPORT == true, C.PLACE_ALARM_SUPPORT)
check("PRESETS.keel PLACE_ALARM_SUPPORT = false", C.PRESETS.keel.PLACE_ALARM_SUPPORT == false)
check("PRESETS.mast PLACE_ALARM_SUPPORT = false", C.PRESETS.mast.PLACE_ALARM_SUPPORT == false)
check("PLACE_ALARM_SUPPORT_RADIUS 6", C.PLACE_ALARM_SUPPORT_RADIUS == 6, C.PLACE_ALARM_SUPPORT_RADIUS)
check("PLACE_ALARM_SUPPORT_ATTACKER_BONUS 60", C.PLACE_ALARM_SUPPORT_ATTACKER_BONUS == 60,
      C.PLACE_ALARM_SUPPORT_ATTACKER_BONUS)
do
  local PR = require("pool_render")
  local seen = false
  for _, n in ipairs(PR.C_NAMES) do if n == "PLACE_ALARM_SUPPORT" then seen = true end end
  check("pool_render C_NAMES has PLACE_ALARM_SUPPORT", seen)
  seen = false
  for _, n in ipairs(PR.C_NAMES) do if n == "DEFEND_WD_COUNT_BY_TARGET" then seen = true end end
  check("pool_render C_NAMES has DEFEND_WD_COUNT_BY_TARGET", seen)
end
check("DEFEND_WD_COUNT_BY_TARGET default true", C.DEFEND_WD_COUNT_BY_TARGET == true,
      C.DEFEND_WD_COUNT_BY_TARGET)
check("PRESETS.keel DEFEND_WD_COUNT_BY_TARGET = false", C.PRESETS.keel.DEFEND_WD_COUNT_BY_TARGET == false)
check("PRESETS.mast DEFEND_WD_COUNT_BY_TARGET = false", C.PRESETS.mast.DEFEND_WD_COUNT_BY_TARGET == false)

-- ── Engine stand-ins ─────────────────────────────────────────────────────
local placeable = function() return true end
cpf.influence_at   = function() return 20 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function(x, y, w) return placeable(x, y, w) end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
U.ttype_peek       = function() return 4 end
threat.at          = function() return 0 end
threat.coverage_at = function() return 0 end
threat.pill_at     = function() return 0 end
danger.should_panic_build = function() return false, 0, "test" end
squad.blitz_shot_lines = function() return nil end
builder.place_tile_valid = function() return true end

local G = require("goals")

C.DEFEND_ALARM_MODE        = true
C.BLITZ_NO_BUILD_ACTIVE    = false
C.PLACE_PILL_MAN_PATH_SAFE = false
C.PLACE_PILL_BEHIND_ONLY   = false
C.FOCUS_SPIKE_BASE_RULE    = false
C.FOCUS_SPIKE_PILL_RULE    = false
C.FOCUS_SPIKE_PAIR         = "off"
C.FOCUS_SPIKE_ENABLED      = false
C.PILL_PLACE_TURTLE        = false
C.PLACE_FRONT_FALLBACK     = false
C.PLACE_SCAN_PILL_LINE     = false
C.STRATEGIC_PLACE_STRICT_NEED = false
C.STRATEGIC_PLACE_MIN_SCORE       = -1e9
C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = -1e9
PP.set_targets(1, 1, 1, 0, "test")         -- every role has room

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
check("eval_place_pill_strategic reachable", eval_pps ~= nil)

-- Tank (100,128), 2 pills aboard, place_r 4 (tank square x 96..104).
-- Friendly pill #4 at (120,128), 20 tiles off (alarm condition 3: > 9),
-- hit by hostile tank #9 at (131,128), 11 tiles east of it (ring 11).
-- Tiles of the r 6 disc with #9 within 8: x >= 123. The spacing term
-- (gap 5 from pill #4) costs a tile at x 123/124 more than the bonus, so
-- with the bonus the pick is at x 125/126; without it the tank-distance
-- term pulls the pick west (x 114).
local NOW = 18047
local TMX, TMY = 100, 128
local PMX, PMY = 120, 128
local function info()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           carried_pills = 2, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 0,
           allies = 0x1, player_bots = 0x1 }
end
local function new_state(hit)
  return { tick = NOW, phase = "middle", cost_cache = {},
           perc = { enemy_tanks = { { id = 9, mx = 131, my = PMY, dist = 31 } },
                    friendly_pills_damaged = hit and 1 or 0 },
           _capacity = { place_r = 4 } }
end
local function world(hit)
  return { pills = {
             [1] = { owner = "friendly", in_tank = true, health = 0, mx = TMX, my = TMY },
             [4] = { owner = "friendly", mx = PMX, my = PMY, health = 12, last_seen = NOW,
                     last_hit_tick = hit and NOW - 10 or nil, attack_damage = hit and 3 or 0,
                     _alarm_hits = hit and { { t = NOW - 10, src = "tank" } } or nil },
           },
           bases = {}, tanks = {}, pill_at = {}, base_at = {} }
end
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat) then return s end end
  return nil
end
-- One replan: the defend pool (2), then the placement pool (8), as
-- FINALIZE_POOLS runs them.
local function replan(hit)
  LOG = {}
  local st, w = new_state(hit), world(hit)
  local ok1, d = pcall(G._eval_defend_pill, st, w, info(), TMX, TMY, false, 40)
  if not ok1 then print("    defend error: " .. tostring(d)); d = nil end
  local ok2, r = pcall(eval_pps, st, w, info(), TMX, TMY, false, 40)
  if not ok2 then print("    place error: " .. tostring(r)); r = nil end
  return d, r, st
end
local function in_disc(g, r)
  return g and (g.mx - PMX) ^ 2 + (g.my - PMY) ^ 2 <= (r or 6) ^ 2
end
local function at(g) return g and (g.mx .. "," .. g.my) or "nil" end

-- ── 1. knob off: the old tank-centred pick ───────────────────────────────
print("1. knob off")
local old_goal
do
  C.PLACE_ALARM_SUPPORT = false
  -- REPOSITION_HANDOFF_ON_DEFEND reads the same stash: off here too.
  C.REPOSITION_HANDOFF_ON_DEFEND = false
  local d, r, st = replan(true)
  check("defend alarm ON for pill #4", d and d.goal.target_id == 4, d and d.goal.target_id)
  check("no stash", st._alarm_sup == nil)
  check("placement row in the tank square (x 96..104)",
        r and r.goal.mx >= 96 and r.goal.mx <= 104, at(r and r.goal))
  check("no PLACE_ALARM_SUPPORT log", logged("PLACE_ALARM_SUPPORT") == nil)
  old_goal = r and r.goal
  C.PLACE_ALARM_SUPPORT = true
  C.REPOSITION_HANDOFF_ON_DEFEND = true
end

-- ── 2. knob on, alarm ON: the disc, attacker bonus ───────────────────────
print("2. knob on: disc around the alarmed pill")
do
  _G.BRAIN_DEBUG_MODE = true
  local d, r, st = replan(true)
  check("defend alarm ON for pill #4", d and d.goal.target_id == 4)
  check("stash: pill #4, attacker #9", st._alarm_sup and #st._alarm_sup.list == 1
        and st._alarm_sup.list[1].id == 4 and st._alarm_sup.list[1].e.id == 9)
  check("pick within 6 of pill #4", in_disc(r and r.goal), at(r and r.goal))
  check("pick reaches the attacker (within 8 of (131,128))",
        r and (r.goal.mx - 131) ^ 2 + (r.goal.my - 128) ^ 2 <= 64, at(r and r.goal))
  check("differs from the knob-off pick", old_goal and r
        and (old_goal.mx ~= r.goal.mx or old_goal.my ~= r.goal.my))
  local s = logged("^PLACE_ALARM_SUPPORT t=18047 pill#4@%(120,128%) attacker=#9@11.0t%(131,128%) r=6 n=%d+ pick=")
  if HAS_PRINT2 then
    check("PLACE_ALARM_SUPPORT pick log, reaches_attacker=yes (+60)",
          s and s:find("reaches_attacker=yes %(%+60%)") ~= nil, logged("PLACE_ALARM_SUPPORT"))
  end
  -- Every candidate is in the disc; the formula shows the bonus.
  local all_in, n60, n0 = true, 0, 0
  for _, c in ipairs((r and r.cands) or {}) do
    if (c.mx - PMX) ^ 2 + (c.my - PMY) ^ 2 > 36 then all_in = false end
    if c.formula:find("alarm_sup{%+60") then n60 = n60 + 1 end
    if c.formula:find("alarm_sup{%+0") then n0 = n0 + 1 end
  end
  if HAS_PRINT2 then
    check("every candidate within 6 of the pill", r and #r.cands > 0 and all_in, r and #r.cands)
    check("bonus on reaching tiles, 0 on the rest", n60 > 0 and n0 > 0, n60 .. "/" .. n0)
  end
  -- _spot_score (the harvest resume's reference) leaves the bonus out.
  local sc = s and tonumber(s:match("score=(%-?[%d%.]+)"))
  if HAS_PRINT2 then
    check("_spot_score = score - 60", sc and r and math.abs(r.goal._spot_score - (sc - 60)) < 0.1,
          r and r.goal._spot_score)
  end
  -- Bonus 0: the tank-distance term pulls the pick west, out of reach.
  C.PLACE_ALARM_SUPPORT_ATTACKER_BONUS = 0
  local _, r0 = replan(true)
  check("bonus 0: pick still in the disc", in_disc(r0 and r0.goal), at(r0 and r0.goal))
  check("bonus 0: pick out of the attacker's reach",
        r0 and (r0.goal.mx - 131) ^ 2 + (r0.goal.my - 128) ^ 2 > 64, at(r0 and r0.goal))
  C.PLACE_ALARM_SUPPORT_ATTACKER_BONUS = 60
  -- Heatmap mirror: the disc only.
  local ok, hm = pcall(G.get_strategic_place_heatmap, st, world(true), info())
  local far = ok and type(hm) == "string" and hm:find("\n100\t128\t") ~= nil
  -- (124,128): 7 from attacker #9, outside C.BUILDER_ENEMY_TANK_KEEPOUT's 6.
  local near = ok and type(hm) == "string" and hm:find("\n124\t128\t") ~= nil
  check("heatmap: disc tile (124,128) shown, tank tile (100,128) not", near and not far,
        ok and hm and hm:sub(1, 80))
  _G.BRAIN_DEBUG_MODE = nil
end

-- ── 3. no valid tile in the disc: no placement row ───────────────────────
print("3. no spot -> defend wins")
do
  _G.BRAIN_DEBUG_MODE = true
  placeable = function(x, y) return (x - PMX) ^ 2 + (y - PMY) ^ 2 > 36 end
  local d, r = replan(true)
  check("defend row still there", d and d.goal.target_id == 4)
  check("no placement row", r == nil, r and at(r.goal))
  if HAS_PRINT2 then
    check("PLACE_ALARM_SUPPORT no_spot log",
          logged("^PLACE_ALARM_SUPPORT t=18047 pill#4@%(120,128%) .* n=0 no_spot %-> no place row, defend wins") ~= nil,
          logged("PLACE_ALARM_SUPPORT"))
  end
  placeable = function() return true end
  -- Under the min-score floor: same answer.
  C.STRATEGIC_PLACE_MIN_SCORE, C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = 1e9, 1e9
  local _, r2 = replan(true)
  check("lowscore: no placement row", r2 == nil, r2 and at(r2.goal))
  if HAS_PRINT2 then
    check("lowscore log", logged("^PLACE_ALARM_SUPPORT .* lowscore %-> no place row, defend wins") ~= nil,
          logged("PLACE_ALARM_SUPPORT"))
  end
  C.STRATEGIC_PLACE_MIN_SCORE, C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = -1e9, -1e9
  _G.BRAIN_DEBUG_MODE = nil
end

-- ── 4. alarm OFF (no hit): the old pick ──────────────────────────────────
print("4. no alarm")
do
  local d, r, st = replan(false)
  check("no defend row", d == nil, d and d.goal.target_id)
  check("empty stash", st._alarm_sup and #st._alarm_sup.list == 0)
  check("same pick as knob off", old_goal and r and r.goal.mx == old_goal.mx
        and r.goal.my == old_goal.my, at(r and r.goal))
end

-- ── 5. urgent build: the old scan ────────────────────────────────────────
print("5. place_urgent (armour critical)")
do
  LOG = {}
  local st, w = new_state(true), world(true)
  pcall(G._eval_defend_pill, st, w, info(), TMX, TMY, false, 40)
  local inf = info(); inf.armour = C.ARMOUR_CRITICAL
  local ok, r = pcall(eval_pps, st, w, inf, TMX, TMY, false, 40)
  check("pick not moved to the disc", ok and r and not in_disc(r.goal), ok and r and at(r.goal) or tostring(r))
end

-- ── 6. the 9-tile ring: the disc stays while the place goal holds ────────
-- Peer review PR #664: inside DEFEND_ALARM_MIN_DIST (9) the alarm is off
-- (too_close), so the disc dropped out as the bot drove in and the far
-- tank-square pick could win again. Latch: the place goal carries _als_id;
-- while it is the current goal, a too_close-only pill stays in the stash.
print("6. 9-tile ring latch")
do
  -- The latch is tested at the old 9-tile ring (the live value is 4 since
  -- 2026-12-06); the tank below sits 8 tiles from the pill.
  -- 2026-12-07: the old ring rule (too_close whatever the goal), so
  -- DEFEND_ALARM_CLOSE_BY_STATE is off here (its own test:
  -- test_defend_close_by_state.lua).
  local min_dist0 = C.DEFEND_ALARM_MIN_DIST
  local cbs0 = C.DEFEND_ALARM_CLOSE_BY_STATE
  C.DEFEND_ALARM_CLOSE_BY_STATE = false
  C.DEFEND_ALARM_MIN_DIST = 9
  _G.BRAIN_DEBUG_MODE = true
  local _, r0 = replan(true)
  check("placement goal carries _als_id = 4", r0 and r0.goal._als_id == 4, r0 and r0.goal._als_id)
  -- Tank (112,128): 8 tiles from pill #4, inside the ring.
  local NX = 112
  local function inf8()
    local t = info(); t.tankx = NX * 256 + 128; return t
  end
  local function run8(goal)
    LOG = {}
    local st, w = new_state(true), world(true)
    st.goal = goal
    local ok1, d = pcall(G._eval_defend_pill, st, w, inf8(), NX, TMY, false, 40)
    if not ok1 then print("    defend error: " .. tostring(d)); d = nil end
    local ok2, r = pcall(eval_pps, st, w, inf8(), NX, TMY, false, 40)
    if not ok2 then print("    place error: " .. tostring(r)); r = nil end
    return d, r, st
  end
  -- No latch (no current place goal): too_close drops the pill, old scan.
  local d1, r1, st1 = run8(nil)
  check("no goal: no defend row (too_close)", d1 == nil, d1 and d1.goal.target_id)
  check("no goal: empty stash", st1._alarm_sup and #st1._alarm_sup.list == 0)
  check("no goal: pick not limited to the disc (tank square x 108..116)",
        r1 and r1.goal.mx >= 108 and r1.goal.mx <= 116 and r1.goal._als_id == nil, at(r1 and r1.goal))
  -- Latched: current goal is the placement picked around pill #4.
  local d2, r2, st2 = run8(r0 and r0.goal)
  check("latched: still no defend row", d2 == nil, d2 and d2.goal.target_id)
  check("latched: stash keeps pill #4 with attacker #9",
        st2._alarm_sup and #st2._alarm_sup.list == 1 and st2._alarm_sup.list[1].id == 4
        and st2._alarm_sup.list[1].latched and st2._alarm_sup.list[1].e
        and st2._alarm_sup.list[1].e.id == 9)
  check("latched: pick within 6 of pill #4", in_disc(r2 and r2.goal), at(r2 and r2.goal))
  check("latched: pick reaches the attacker",
        r2 and (r2.goal.mx - 131) ^ 2 + (r2.goal.my - 128) ^ 2 <= 64, at(r2 and r2.goal))
  check("latched: goal keeps _als_id = 4", r2 and r2.goal._als_id == 4)
  if HAS_PRINT2 then
    check("latched: log says latched(too_close)",
          logged("^PLACE_ALARM_SUPPORT t=18047 pill#4@%(120,128%) latched%(too_close%) attacker=#9") ~= nil,
          logged("PLACE_ALARM_SUPPORT"))
  end
  -- Another goal kind with the same id does not latch.
  local _, _, st3 = run8({ kind = "attack_pill", mx = 1, my = 1, _als_id = 4 })
  check("other goal kind: no latch", st3._alarm_sup and #st3._alarm_sup.list == 0)
  -- Alarm truly off (no hit): no latch either.
  LOG = {}
  local st4, w4 = new_state(false), world(false)
  st4.goal = r0 and r0.goal
  pcall(G._eval_defend_pill, st4, w4, inf8(), NX, TMY, false, 40)
  check("no trigger: no latch", st4._alarm_sup and #st4._alarm_sup.list == 0)
  -- Knob off: no stash at all.
  C.PLACE_ALARM_SUPPORT = false
  C.REPOSITION_HANDOFF_ON_DEFEND = false   -- reads the same stash
  local _, _, st5 = run8(r0 and r0.goal)
  check("knob off: no stash", st5._alarm_sup == nil)
  C.PLACE_ALARM_SUPPORT = true
  C.REPOSITION_HANDOFF_ON_DEFEND = true
  C.DEFEND_ALARM_MIN_DIST = min_dist0
  C.DEFEND_ALARM_CLOSE_BY_STATE = cbs0
  _G.BRAIN_DEBUG_MODE = nil
end

-- ── 7. an early return clears state._als_box ─────────────────────────────
print("7. early return clears the disc box")
do
  local st, w = new_state(true), world(true)
  st._als_box = { tick = NOW, mx = PMX, my = PMY, r = 6, r2 = 36 }
  local inf = info(); inf.carried_pills = 0
  w.pills[1] = nil
  local ok = pcall(eval_pps, st, w, inf, TMX, TMY, false, 40)
  check("no pill carried: eval ran", ok)
  check("no pill carried: _als_box cleared", st._als_box == nil, st._als_box)
end

-- ── 8. an ally answering via als counts as a responder ───────────────────
-- Andrew, 2026-12-05: "more than one bot answering". An ally on a placement
-- picked around pill #4 broadcasts als=4; condition 4 (defend_well_defended)
-- counts it, so this bot's alarm for #4 is well_defended and it adds no
-- defend row and no support disc. 2v2 (R = 1), attacker #9 moved to
-- (129,128), 9 tiles from the pill (inside the 10-tile well-defended radius).
print("8. ally als counts as a responder")
do
  local AS = require("ally_state")
  local function upv(fn, name)
    local i = 1
    while true do
      local n, v = debug.getupvalue(fn, i)
      if not n then return nil end
      if n == name then return v end
      i = i + 1
    end
  end
  local evidence = upv(upv(G._eval_defend_pill, "eval_defend_pill_alarm") or function() end,
                       "defend_alarm_evidence")
  check("defend_alarm_evidence reachable", evidence ~= nil)
  local function info2(pn)
    local t = info(); t.player_number = pn or 0; t.allies = 0x7; t.num_players = 6
    return t
  end
  -- allies 0x7 = 3 of 6 -> R = ceil(3/3) = 1.
  local function st8(extra_foe)
    local st = new_state(true)
    st.perc.enemy_tanks[1].mx = 129
    if extra_foe then
      st.perc.enemy_tanks[2] = { id = 10, mx = PMX, my = PMY + 7, dist = 21 }
    end
    return st
  end
  local function ally(pn, als)
    AS.init()
    if pn then
      AS.set_info(pn, NOW, { goal = "place_pill_strategic", als = als, mx = "125", my = "128" })
    end
  end
  local function status(st, w, inf)
    return G.defend_alarm_status(st, w, inf, w.pills[4], NOW, TMX, TMY)
  end

  -- (a) ally p1 als=4, one attacker: held, als counted.
  ally(1, "4")
  local w = world(true)
  local on, why, key, a = status(st8(false), w, info2(0))
  check("als=4: alarm off, well_defended", on == false and key == "well_defended", tostring(on) .. "/" .. tostring(key))
  check("als=4: 1 responder via als", a and a.wd_als == 1 and a.wd_allies == 1 and a.wd_foes == 1,
        a and (tostring(a.wd_als) .. "/" .. tostring(a.wd_allies) .. "/" .. tostring(a.wd_foes)))
  check("als=4: reject text shows als", why == "well_defended(foes 1 <= allies 1 x 1 als 1)", why)
  local chip = evidence and evidence(a) or ""
  check("als=4: al_wd chip shows als1", chip:find("al_wd{1/1x1 als1 HELD}", 1, true) ~= nil, chip)
  -- Through the pools: no defend row, no support disc.
  LOG = {}
  local st = st8(false)
  local okd, d = pcall(G._eval_defend_pill, st, w, info2(0), TMX, TMY, false, 40)
  check("als=4: no defend row", okd and d == nil, okd and d and d.goal.target_id or tostring(d))
  check("als=4: no support stash", st._alarm_sup and #st._alarm_sup.list == 0)
  local okp, r = pcall(eval_pps, st, w, info2(0), TMX, TMY, false, 40)
  check("als=4: placement not pulled to the disc", okp and r and not in_disc(r.goal) and r.goal._als_id == nil,
        okp and r and at(r.goal) or tostring(r))

  -- (b) two attackers, one responder: alarm stays ON (by design).
  local on2, _, _, a2 = status(st8(true), world(true), info2(0))
  check("2 attackers, 1 als responder: alarm ON", on2 == true and a2.wd_als == 1 and a2.wd_foes == 2,
        tostring(on2) .. " foes=" .. tostring(a2 and a2.wd_foes))

  -- (c) knob off: als not counted.
  C.PLACE_ALARM_SUPPORT = false
  local on3, _, _, a3 = status(st8(false), world(true), info2(0))
  check("knob off: als not counted, alarm ON", on3 == true and a3.wd_als == 0 and a3.wd_allies == 0,
        tostring(on3) .. " als=" .. tostring(a3 and a3.wd_als))
  check("knob off: chip unchanged", evidence and evidence(a3):find("al_wd{1/0x1}", 1, true) ~= nil,
        evidence and evidence(a3))
  C.PLACE_ALARM_SUPPORT = true

  -- (d) als for another pill: not counted.
  ally(1, "7")
  local on4, _, _, a4 = status(st8(false), world(true), info2(0))
  check("als=7: not counted, alarm ON", on4 == true and a4.wd_als == 0, tostring(on4))

  -- (e) self excluded: our own player number broadcasting als=4 is skipped.
  ally(0, "4")
  local on5, _, _, a5 = status(st8(false), world(true), info2(0))
  check("own slot not counted", on5 == true and a5.wd_als == 0, tostring(on5))

  -- (f) both answer #4 via als: only the lower player number's als counts,
  -- so exactly one of the two drops it.
  local mine = { kind = "place_pill_strategic", mx = 125, my = 128, _als_id = 4 }
  ally(1, "4")
  local s6 = st8(false); s6.goal = mine
  local on6, _, _, a6 = status(s6, world(true), info2(0))
  check("p0 answering #4, p1 als=4 (higher): not counted, p0 keeps it",
        on6 == true and a6.wd_als == 0, tostring(on6))
  ally(0, "4")
  local s7 = st8(false); s7.goal = mine
  local on7, _, key7, a7 = status(s7, world(true), info2(1))
  check("p1 answering #4, p0 als=4 (lower): counted, p1 drops it",
        on7 == false and key7 == "well_defended" and a7.wd_als == 1, tostring(on7))
  -- Not answering #4 ourselves: a higher player number's als counts.
  ally(2, "4")
  local on8, _, _, a8 = status(st8(false), world(true), info2(0))
  check("p0 not answering, p2 als=4: counted", on8 == false and a8.wd_als == 1, tostring(on8))
  AS.init()
end

-- ── 9. an ally on defend_pill/repair_pill counts by its broadcast target ──
-- C.DEFEND_WD_COUNT_BY_TARGET (Andrew, 2026-12-05): defend_pill and
-- repair_pill carry target_id, so init.lua broadcasts `target` and no mx/my.
-- An ally answering pill #4 that way still counts toward condition 4.
-- Same 2v2 (R = 1) set-up as section 8, PLACE_ALARM_SUPPORT on (no als).
print("9. ally defend/repair target counts as a responder")
do
  local AS = require("ally_state")
  local function upv(fn, name)
    local i = 1
    while true do
      local n, v = debug.getupvalue(fn, i)
      if not n then return nil end
      if n == name then return v end
      i = i + 1
    end
  end
  local evidence = upv(upv(G._eval_defend_pill, "eval_defend_pill_alarm") or function() end,
                       "defend_alarm_evidence")
  local function info2(pn)
    local t = info(); t.player_number = pn or 0; t.allies = 0x7; t.num_players = 6
    return t
  end
  local function st9()
    local st = new_state(true)
    st.perc.enemy_tanks[1].mx = 129
    return st
  end
  local function ally(pn, goal, target)
    AS.init()
    AS.set_info(pn, NOW, { goal = goal, target = target })
  end
  local function status(st, inf)
    local w = world(true)
    return G.defend_alarm_status(st, w, inf, w.pills[4], NOW, TMX, TMY)
  end

  -- (a) p1 defend_pill target=4, one attacker: held, counted by target.
  ally(1, "defend_pill", "4")
  local on, why, key, a = status(st9(), info2(0))
  check("defend target=4: alarm off, well_defended", on == false and key == "well_defended",
        tostring(on) .. "/" .. tostring(key))
  check("defend target=4: 1 responder via target", a and a.wd_tgt == 1 and a.wd_allies == 1
        and a.wd_als == 0, a and (tostring(a.wd_tgt) .. "/" .. tostring(a.wd_allies)))
  check("defend target=4: reject text shows tgt", why == "well_defended(foes 1 <= allies 1 x 1 tgt 1)", why)
  local chip = evidence and evidence(a) or ""
  check("defend target=4: al_wd chip shows tgt1", chip:find("al_wd{1/1x1 tgt1 HELD}", 1, true) ~= nil, chip)

  -- (b) knob off: not counted (mx/my only, and there is none).
  C.DEFEND_WD_COUNT_BY_TARGET = false
  local on2, _, _, a2 = status(st9(), info2(0))
  check("knob off: target not counted, alarm ON", on2 == true and a2.wd_tgt == 0 and a2.wd_allies == 0,
        tostring(on2) .. " tgt=" .. tostring(a2 and a2.wd_tgt))
  check("knob off: chip unchanged", evidence and evidence(a2):find("al_wd{1/0x1}", 1, true) ~= nil,
        evidence and evidence(a2))
  C.DEFEND_WD_COUNT_BY_TARGET = true

  -- (c) target another pill (#1): not counted.
  ally(1, "defend_pill", "1")
  local on3, _, _, a3 = status(st9(), info2(0))
  check("defend target=1: not counted, alarm ON", on3 == true and a3.wd_tgt == 0, tostring(on3))

  -- (d) repair_pill target=4: counted.
  ally(1, "repair_pill", "4")
  local on4, _, key4, a4 = status(st9(), info2(0))
  check("repair target=4: counted, well_defended", on4 == false and key4 == "well_defended"
        and a4.wd_tgt == 1, tostring(on4))

  -- (e) another goal with target=4 (attack_pill): not counted.
  ally(1, "attack_pill", "4")
  local on5, _, _, a5 = status(st9(), info2(0))
  check("attack_pill target=4: not counted", on5 == true and a5.wd_tgt == 0, tostring(on5))

  -- (f) own slot not counted.
  ally(0, "defend_pill", "4")
  local on6, _, _, a6 = status(st9(), info2(0))
  check("own slot not counted", on6 == true and a6.wd_tgt == 0, tostring(on6))

  -- (g) both on defend_pill #4: the target count stays out (0) for either
  -- bot, so the pool-2 ally_claimed reject alone decides who keeps it.
  local mine = { kind = "defend_pill", mx = PMX, my = PMY, target_id = 4, alarm = true,
                 pill_mx = PMX, pill_my = PMY }
  ally(1, "defend_pill", "4")
  local s7 = st9(); s7.goal = mine
  local on7, _, _, a7 = status(s7, info2(0))
  check("p0 on defend #4, p1 target=4 (higher): not counted, p0 keeps it",
        on7 == true and a7.wd_tgt == 0, tostring(on7))
  ally(0, "defend_pill", "4")
  local s8 = st9(); s8.goal = mine
  local on8, _, key8, a8 = status(s8, info2(1))
  check("p1 on defend #4, p0 target=4 (lower): not counted either, claim decides",
        on8 == true and a8.wd_tgt == 0, tostring(on8))
  -- Same while our goal is repair_pill #4.
  ally(2, "defend_pill", "4")
  local s9 = st9(); s9.goal = { kind = "repair_pill", mx = PMX, my = PMY, target_id = 4 }
  local on9, _, _, a9 = status(s9, info2(0))
  check("p0 on repair #4, p2 target=4 (higher): not counted", on9 == true and a9.wd_tgt == 0,
        tostring(on9))
  -- Our goal on ANOTHER pill: a higher player number's claim counts.
  local s10 = st9(); s10.goal = { kind = "defend_pill", mx = TMX, my = TMY, target_id = 1 }
  local on10, _, _, a10 = status(s10, info2(0))
  check("p0 on defend #1, p2 target=4: counted", on10 == false and a10.wd_tgt == 1, tostring(on10))

  -- (h) KEEL clamp: defend_pill_score shares the count, so an en-route ally
  -- raises this bot's cost for #4 to DEFEND_WELL_DEFENDED_COST (+ tb).
  local dps = upv(G._eval_defend_pill, "defend_pill_score")
  check("defend_pill_score reachable", dps ~= nil)
  if dps then
    ally(1, "defend_pill", "4")
    local w = world(true)
    local okk, ck, bdk = pcall(dps, st9(), w, info2(0), w.pills[4], 10, NOW, TMX, TMY)
    check("KEEL: ally target=4 -> welldef clamp to 500",
          okk and bdk and bdk.welldef ~= nil and bdk.welldef.tgt == 1
          and ck >= (C.DEFEND_WELL_DEFENDED_COST or 500),
          okk and (tostring(ck) .. " tgt=" .. tostring(bdk and bdk.welldef and bdk.welldef.tgt)) or tostring(ck))
    C.DEFEND_WD_COUNT_BY_TARGET = false
    local okn, cn, bdn = pcall(dps, st9(), w, info2(0), w.pills[4], 10, NOW, TMX, TMY)
    check("KEEL knob off: no welldef clamp", okn and bdn and bdn.welldef == nil,
          okn and tostring(cn) or tostring(cn))
    C.DEFEND_WD_COUNT_BY_TARGET = true
  end
  AS.init()
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
