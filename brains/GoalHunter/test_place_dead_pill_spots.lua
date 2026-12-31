-- =========================================================================
-- test_place_dead_pill_spots.lua -- standalone unit tests (2026-12-13) for
-- C.PLACE_DEAD_PILL_SPOTS (constants.lua, place_dead_pill.lua, goals.lua
-- strategic scan), from hvm7 g16 bot0 t=6604: the scan never looked at the
-- squares by dead neutral pill #5, so a far square won.
-- Covers: the knob values, which pills count as dead, the allied-pill
-- skip, the R = 4 Euclidean disc, no stacking for two dead pills, the scan
-- (squares outside the scan square and in a category PSV2 drops become
-- candidates with +100, the log terms) and off = the old scan.
-- Fixture: the test_place_strategic_v2.lua one (tank (134,116), our weak
-- pill #10 is the PSV2 focus, front need) plus dead pills far east.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_place_dead_pill_spots.lua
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
_G.KIND_NORMAL = 0
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 4 end

local C       = require("constants")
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

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("PLACE_DEAD_PILL_SPOTS default true", C.PLACE_DEAD_PILL_SPOTS == true)
check("keel PLACE_DEAD_PILL_SPOTS = false", C.PRESETS.keel.PLACE_DEAD_PILL_SPOTS == false)
check("mast PLACE_DEAD_PILL_SPOTS = false", C.PRESETS.mast.PLACE_DEAD_PILL_SPOTS == false)
check("PLACE_DEAD_PILL_R = 4", C.PLACE_DEAD_PILL_R == 4)
check("PLACE_DEAD_PILL_BONUS = 100", C.PLACE_DEAD_PILL_BONUS == 100)

-- ── 1. dead-pill selection, ally skip, disc ──────────────────────────────
local DP = require("place_dead_pill")
local function dw(pills) return { pills = pills } end
print("1. which pills, the ally skip, the disc")
do
  local d = DP.ctx(dw({ [5] = { owner = "neutral", health = 0, mx = 139, my = 128 } }))
  check("dead neutral: kept", d and #d.foci == 1 and d.foci[1].id == 5)
  local n = 0
  for _ in pairs(d.set) do n = n + 1 end
  check("R 4 Euclidean disc = 49 squares", n == 49 and #d.list == 49, n)
  check("  (143,128) d=4 in", d.set[128 * 256 + 143] == true)
  check("  (142,131) d=4.24 out", d.set[131 * 256 + 142] == nil)
  check("  (141,131) d=3.6 in", d.set[131 * 256 + 141] == true)
  check("  (137,129) (the g16 square) in", d.set[129 * 256 + 137] == true)
  check("bonus 100 in the ctx", d.bonus == 100)
  check("text", DP.text(d) == "#5@(139,128)", DP.text(d))
  check("dead hostile: kept", DP.ctx(dw({ [7] = { owner = "hostile", health = 0, mx = 50, my = 50 } })) ~= nil)
  check("live neutral: none", DP.ctx(dw({ [7] = { owner = "neutral", health = 3, mx = 50, my = 50 } })) == nil)
  check("dead friendly: none", DP.ctx(dw({ [7] = { owner = "friendly", health = 0, mx = 50, my = 50 } })) == nil)
  check("health unknown: none", DP.ctx(dw({ [7] = { owner = "neutral", mx = 50, my = 50 } })) == nil)
  check("in a tank: none", DP.ctx(dw({ [7] = { owner = "hostile", health = 0, in_tank = true, mx = 50, my = 50 } })) == nil)
  check("carried (_synth_carry): none", DP.ctx(dw({ [7] = { owner = "neutral", health = 0, _synth_carry = true, mx = 50, my = 50 } })) == nil)
  check("no position: none", DP.ctx(dw({ [7] = { owner = "neutral", health = 0 } })) == nil)
  -- ally skip
  local function with(ally)
    return DP.ctx(dw({ [5] = { owner = "neutral", health = 0, mx = 139, my = 128 }, [9] = ally }))
  end
  check("our pill 4.0 away: skipped", with({ owner = "friendly", health = 10, mx = 139, my = 132 }) == nil)
  check("our dead pill 3 away: skipped (on the map)", with({ owner = "friendly", health = 0, mx = 142, my = 128 }) == nil)
  check("teammate pill (friendly) 2 away: skipped", with({ owner = "friendly", health = 4, mx = 141, my = 128, owner_player = 2 }) == nil)
  check("our pill 4.12 away: kept", with({ owner = "friendly", health = 10, mx = 140, my = 132 }) ~= nil)
  check("allied pill in a tank: kept", with({ owner = "allied", health = 0, in_tank = true, mx = 139, my = 128 }) ~= nil)
  check("hostile live pill 1 away: kept", with({ owner = "hostile", health = 9, mx = 140, my = 128 }) ~= nil)
  local s = DP.ctx(dw({ [5] = { owner = "neutral", health = 0, mx = 139, my = 128 },
                        [6] = { owner = "neutral", health = 0, mx = 60, my = 60 },
                        [9] = { owner = "friendly", health = 9, mx = 139, my = 130 } }))
  check("one skipped, one kept: text names both", s and DP.text(s) == "#6@(60,60) skip=#5", s and DP.text(s))
  -- two overlapping discs: each square once
  local t = DP.ctx(dw({ [5] = { owner = "neutral", health = 0, mx = 139, my = 128 },
                        [6] = { owner = "hostile", health = 0, mx = 141, my = 128 } }))
  local seen, dup = {}, false
  for _, k in ipairs(t.list) do if seen[k] then dup = true end; seen[k] = true end
  check("two dead pills 2 apart: no square twice", not dup and #t.list < 98, #t.list)
  local saved = C.PLACE_DEAD_PILL_SPOTS
  C.PLACE_DEAD_PILL_SPOTS = false
  check("knob off: no ctx", DP.ctx(dw({ [5] = { owner = "neutral", health = 0, mx = 139, my = 128 } })) == nil)
  C.PLACE_DEAD_PILL_SPOTS = saved
end

-- ── Engine stand-ins (as test_place_strategic_v2.lua) ────────────────────
-- Influence 0 = "front" everywhere, except x >= 146: high own influence
-- ("back"; the need is front, so PSV2 / surplus / STRICT_NEED drop them).
local INF = function(x) if x >= 146 then return 200 end return 0 end
cpf.influence_at   = function(x, y) return INF(x, y) end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function() return true end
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
C.PLACE_DEEP_SEA_REJECT    = false
C.PLACE_DEEP_SEA_PENALTY   = false
C.PLACE_FRONT_NEED_TARGET  = false
C.STRATEGIC_PLACE_MIN_SCORE       = -1e9
C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = -1e9
PP.set_targets(0, 1, 0, 0, "test")           -- front 100%: the need is front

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

local NOW = 6604
local TMX, TMY = 134, 116
local DPX, DPY = 152, 116     -- dead pill #5: 18 east, outside the scan square
local function edist(ax, ay, bx, by) return math.sqrt((ax - bx) ^ 2 + (ay - by) ^ 2) end
local function world(mod)
  local w = { pills = {
                [1]  = { owner = "friendly", in_tank = true, health = 0, mx = TMX, my = TMY },
                [10] = { owner = "friendly", mx = 130, my = 112, health = 12 },
                [8]  = { owner = "friendly", mx = 135, my = 114, health = 12 },
                [9]  = { owner = "friendly", mx = 138, my = 116, health = 12 },
                [5]  = { owner = "neutral", mx = DPX, my = DPY, health = 0 },
              },
              bases = {}, tanks = {}, pill_at = {}, base_at = {} }
  if mod then mod(w) end
  return w
end
local function info()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           carried_pills = 2, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 0,
           allies = 0x1, player_bots = 0x1 }
end
local function new_state()
  return { tick = NOW, phase = "middle", cost_cache = {},
           perc = { enemy_tanks = {}, friendly_pills_damaged = 0 },
           _capacity = { place_r = 12 } }
end
local function run(mod)
  LOG = {}
  local st, w = new_state(), world(mod)
  _G.BRAIN_POOL_VIZ, _G.BRAIN_DEBUG_MODE = true, true
  local ok, r = pcall(eval_pps, st, w, info(), TMX, TMY, false, 40)
  _G.BRAIN_POOL_VIZ, _G.BRAIN_DEBUG_MODE = nil, nil
  if not ok then print("    place error: " .. tostring(r)); r = nil end
  return r, st
end
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat, 1, true) then return s end end
  return nil
end
local function any_logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat, 1, true) then return true end end
  return false
end
local function at(g) return g and (g.mx .. "," .. g.my) or "nil" end
-- The candidate rows by the dead pill, and the rest.
local function split(r)
  local near, far = {}, {}
  for _, c in ipairs((r and r.cands) or {}) do
    if edist(c.mx, c.my, DPX, DPY) <= 4 then near[#near + 1] = c else far[#far + 1] = c end
  end
  return near, far
end

print("2. the dead-pill squares are back (the need is front)")
check("(152,112) classifies back", PP.place_classify(152, 112) == "back", PP.place_classify(152, 112))
check("(130,115) classifies front", PP.place_classify(130, 115) == "front", PP.place_classify(130, 115))

-- ── 3. scan, knob on ─────────────────────────────────────────────────────
print("3. scan, knob on")
local on_pick
do
  local r = run()
  check("place row", r and r.goal and r.goal.kind == "place_pill_strategic")
  local near, far = split(r)
  if HAS_PRINT2 then
    check("every disc square is a candidate (49; the stub says all placeable)", #near == 49, #near)
  end
  -- C.PLACE_FEW_CHOICES_DRIVE_CLOSER: the goal carries the scored count.
  if HAS_PRINT2 then
    check("goal._place_n_cands = the scored squares", r and r.goal._place_n_cands == #r.cands,
          r and (tostring(r.goal._place_n_cands) .. " vs " .. #r.cands))
  end
  local all100, once = true, true
  for _, c in ipairs(near) do
    if not (c.formula and c.formula:find("dpill{+100:", 1, true)) then all100 = false end
    if c.formula and c.formula:find("dpill{+200", 1, true) then once = false end
  end
  check("each has dpill{+100} in its breakdown", all100)
  local nb = 0
  for _, c in ipairs(far) do
    if c.formula and c.formula:find("dpill{", 1, true) then nb = nb + 1 end
  end
  check("no other row has dpill{}", nb == 0, nb)
  if HAS_PRINT2 then
    check("PSV2 still focuses #10 (its win is the old one)",
          logged("PSV2 t=6604 focus=zero_sup pill#10@(130,112)") ~= nil)
    check("PSV2 line names the dead pill", any_logged("dpill=[#5@(152,116)]"))
    check("PLACE_CAND_TOP lines carry dpill=", any_logged(" dpill="))
  end
  on_pick = r and r.goal
  local pick_near = on_pick and edist(on_pick.mx, on_pick.my, DPX, DPY) <= 4
  local top = logged("PLACE_CAND_TOP t=6604 pick=(" .. at(on_pick) .. ") n=") or ""
  if HAS_PRINT2 then
    check("PLACE_CAND_TOP #1 dpill matches the pick", top:find(pick_near and "dpill=100" or "dpill=0", 1, true) ~= nil, top)
  end
end

print("3b. the bonus decides: same square scores 100 more than without it")
do
  local saved = C.PLACE_DEAD_PILL_BONUS
  C.PLACE_DEAD_PILL_BONUS = 0
  local r0 = run()
  C.PLACE_DEAD_PILL_BONUS = saved
  local r1 = run()
  local function cost_at(r, x, y)
    for _, c in ipairs((r and r.cands) or {}) do if c.mx == x and c.my == y then return c.cost end end
  end
  local function best_near(r)
    local b
    for _, c in ipairs((r and r.cands) or {}) do
      if edist(c.mx, c.my, DPX, DPY) <= 4 and (not b or c.cost < b.cost) then b = c end
    end
    return b
  end
  local b0, b1 = best_near(r0), best_near(r1)
  if HAS_PRINT2 then
    check("best disc square found both ways", b0 and b1)
  end
  -- cand cost = win cost + (best score - row score): 100 more score = 100 less
  -- cost, relative to the far rows (whose cost is the same both ways).
  local fx, fy = 132, 112
  local d0 = b0 and cost_at(r0, b0.mx, b0.my) - (cost_at(r0, fx, fy) or 0)
  local d1 = b0 and cost_at(r1, b0.mx, b0.my) - (cost_at(r1, fx, fy) or 0)
  if HAS_PRINT2 then
    check("disc square vs (132,112): 100 better with the bonus (once, not stacked)",
          d0 and d1 and math.abs((d0 - d1) - 100) < 0.01, d0 and d1 and (d0 - d1))
  end
end

print("3c. two overlapping dead pills: +100 once")
do
  local r = run(function(w) w.pills[6] = { owner = "hostile", mx = DPX + 2, my = DPY, health = 0 } end)
  local twice = false
  for _, c in ipairs((r and r.cands) or {}) do
    if c.formula and c.formula:find("dpill{+200", 1, true) then twice = true end
  end
  check("no square gets +200", not twice)
  if HAS_PRINT2 then
    check("PSV2 line names both", any_logged("dpill=[#5@(152,116) #6@(154,116)]"))
  end
end

print("3d. allied pill near the dead pill: skipped")
do
  local r = run(function(w) w.pills[11] = { owner = "friendly", mx = DPX, my = DPY + 3, health = 8 } end)
  local near = split(r)
  check("no disc candidates", #near == 0, #near)
  check("every dead pill skipped: no dpill context, no dpill=[ in PSV2", not any_logged("dpill=["))
end

print("3e. heatmap mirrors the scan (disc squares in, +100)")
do
  local function hm()
    local ok, s = pcall(G.get_strategic_place_heatmap, new_state(), world(), info())
    if not ok then print("    heatmap error: " .. tostring(s)) end
    local rows = {}
    for x, y, v in tostring(ok and s or ""):gmatch("(%d+)\t(%d+)\t(%-?[%d%.]+)") do
      rows[y * 256 + x] = tonumber(v)
    end
    return rows
  end
  local on = hm()
  local n = 0
  for k in pairs(on) do
    local x = k % 256
    if edist(x, (k - x) / 256, DPX, DPY) <= 4 then n = n + 1 end
  end
  check("heatmap has the 49 disc squares", n == 49, n)
  local saved = C.PLACE_DEAD_PILL_BONUS
  C.PLACE_DEAD_PILL_BONUS = 0
  local zero = hm()
  C.PLACE_DEAD_PILL_BONUS = saved
  local k = DPY * 256 + DPX - 2
  check("heatmap disc square: +100 with the bonus", on[k] and zero[k]
        and math.abs(on[k] - zero[k] - 100) < 0.05, on[k] and zero[k] and (on[k] - zero[k]))
  C.PLACE_DEAD_PILL_SPOTS = false
  local off = hm()
  C.PLACE_DEAD_PILL_SPOTS = true
  check("heatmap off: no disc square", off[k] == nil)
end

-- ── 4. knob off = the old scan ───────────────────────────────────────────
print("4. knob off")
do
  C.PLACE_DEAD_PILL_SPOTS = false
  local r = run()
  local near = split(r)
  check("no disc candidates", #near == 0, #near)
  check("no dpill in any log line", not any_logged("dpill"))
  local g = r and r.goal
  check("pick in #10's band (the old PSV2 pick)", g and edist(g.mx, g.my, 130, 112) >= 2
        and edist(g.mx, g.my, 130, 112) <= 4.5, at(g))
  -- same as a world with no dead pill at all
  local r2 = run(function(w) w.pills[5] = nil end)
  check("same pick as with no dead pill", at(r2 and r2.goal) == at(g), at(r2 and r2.goal))
  check("same candidate count", #((r and r.cands) or {}) == #((r2 and r2.cands) or {}))
  C.PLACE_DEAD_PILL_SPOTS = true
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
