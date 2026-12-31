-- =========================================================================
-- test_attack_tank_pill_lethal.lua -- standalone unit tests (2026-12-12)
-- for C.ATTACK_TANK_PILL_LETHAL and C.ATTACK_TANK_PILL_LETHAL_SEEN_RATE
-- (goals.lua M.attack_tank_pill_lethal).
-- Case: debug session 20261212_113145_1_g13_oil_helmloss_part9of21 bot 1
-- (Sonny), brain ticks 41,447-41,548: armour 30 then 10, inside MAST
-- pill #2's range, LOS fast-engage on an enemy tank 5 squares away; dead
-- to the pill (shell_pill). The log does not print the pill anger proxy.
-- Test values: anger 0 (calm, reload 100), 0.3333 (reload 50), 0.6666
-- (reload 25, about the 21-tick hit rate the case shows).
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_attack_tank_pill_lethal.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local function cap() end
package.loaded["print2"] = cap
_G.print2 = cap
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_influence_at = function() return 0 end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end   -- grass everywhere
_G.cpf_dijkstra_trace_path = function() return nil end
_G.OBJECT_TANK, _G.OBJECT_SHOT = _G.OBJECT_TANK or 0, _G.OBJECT_SHOT or 1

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
local function near(a, b, eps) return a and math.abs(a - b) < (eps or 1e-6) end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("ATTACK_TANK_PILL_LETHAL default true", C.ATTACK_TANK_PILL_LETHAL == true)
check("keel: false", C.PRESETS.keel.ATTACK_TANK_PILL_LETHAL == false)
check("mast: false", C.PRESETS.mast.ATTACK_TANK_PILL_LETHAL == false)
check("SEEN_RATE default true", C.ATTACK_TANK_PILL_LETHAL_SEEN_RATE == true)
check("keel: SEEN_RATE false", C.PRESETS.keel.ATTACK_TANK_PILL_LETHAL_SEEN_RATE == false)
check("mast: SEEN_RATE false", C.PRESETS.mast.ATTACK_TANK_PILL_LETHAL_SEEN_RATE == false)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has ATTACK_TANK_PILL_LETHAL", seen.ATTACK_TANK_PILL_LETHAL)
  check("C_NAMES has ATTACK_TANK_PILL_LETHAL_SEEN_RATE", seen.ATTACK_TANK_PILL_LETHAL_SEEN_RATE)
end

-- ── 1. the case: tank (127,110), pill #2 beside it, enemy 5 squares ──────
local function world_of(anger, extra)
  local w = { pills = {
    [2] = { mx = 127, my = 109, owner = "hostile", health = 15, anger = anger, anger_tick = 41497 },
    [7] = { mx = 140, my = 110, owner = "hostile", health = 15 },     -- 13 squares: out of range
    [9] = { mx = 128, my = 111, owner = "friendly", health = 15 },    -- ours: never counted
  }, bases = {} }
  for k, v in pairs(extra or {}) do w.pills[k] = v end
  return w
end
local function info_of(arm)
  return { player_number = 1, objects = {}, inboat = false,
           tankx = 127 * 256 + 128, tanky = 110 * 256 + 128,
           shells = 20, trees = 0, mines = 0, armour = arm }
end
local ET5 = { id = 3, mx = 122, my = 110, wx = 122 * 256 + 128, wy = 110 * 256 + 128 }
local st = { tick = 41497 }

print("1. one pill, enemy 5 squares (no travel): fight = 8 x 13 = 104")
do
  local pl = G.attack_tank_pill_lethal(st, world_of(0), info_of(30), 127, 110, ET5)
  check("one pill counted", pl and pl.n == 1, pl and pl.n)
  check("fight 104", pl and near(pl.fight, 104), pl and pl.fight)
  check("calm, armour 30: ttl 600", pl and near(pl.ttl, 600), pl and pl.ttl)
  check("calm, armour 30: not lethal", pl and not pl.lethal)
  pl = G.attack_tank_pill_lethal(st, world_of(0.6666), info_of(30), 127, 110, ET5)
  check("anger 2 bumps, armour 30: ttl 150", pl and near(pl.ttl, 150), pl and pl.ttl)
  check("anger 2 bumps, armour 30: not lethal", pl and not pl.lethal)
  pl = G.attack_tank_pill_lethal(st, world_of(0.6666), info_of(10), 127, 110, ET5)
  check("anger 2 bumps, armour 10: ttl 50", pl and near(pl.ttl, 50), pl and pl.ttl)
  check("anger 2 bumps, armour 10: lethal", pl and pl.lethal)
  pl = G.attack_tank_pill_lethal(st, world_of(0.3333), info_of(10), 127, 110, ET5)
  check("anger 1 bump, armour 10: ttl 100 < 104 lethal", pl and near(pl.ttl, 100, 0.1) and pl.lethal, pl and pl.ttl)
  pl = G.attack_tank_pill_lethal(st, world_of(0.9999), info_of(30), 127, 110, ET5)
  check("angry (reload 6), armour 30: ttl 36 lethal", pl and near(pl.ttl, 36) and pl.lethal, pl and pl.ttl)
end

print("2. anger decays with time (PILL_ANGER_DECAY)")
do
  local later = { tick = 41497 + (C.PILL_ANGER_DECAY or 3000) }
  local pl = G.attack_tank_pill_lethal(later, world_of(0.6666), info_of(10), 127, 110, ET5)
  check("anger gone: ttl 200, not lethal", pl and near(pl.ttl, 200) and not pl.lethal, pl and pl.ttl)
end

print("3. two pills add their rates")
do
  local w = world_of(0, { [4] = { mx = 130, my = 112, owner = "neutral", health = 8 } })
  local pl = G.attack_tank_pill_lethal(st, w, info_of(20), 127, 110, ET5)
  check("two pills counted", pl and pl.n == 2, pl and pl.n)
  check("rate 0.1", pl and near(pl.rate, 0.1), pl and pl.rate)
  check("ttl 200", pl and near(pl.ttl, 200), pl and pl.ttl)
  local w2 = world_of(0, { [4] = { mx = 130, my = 112, owner = "hostile", health = 0 } })
  pl = G.attack_tank_pill_lethal(st, w2, info_of(20), 127, 110, ET5)
  check("dead pill not counted", pl and pl.n == 1, pl and pl.n)
  local w3 = world_of(0, { [4] = { mx = 130, my = 112, owner = "hostile", health = 15, in_tank = true } })
  pl = G.attack_tank_pill_lethal(st, w3, info_of(20), 127, 110, ET5)
  check("carried pill not counted", pl and pl.n == 1, pl and pl.n)
end

print("4. no enemy pill in range: nil")
do
  local w = { pills = { [7] = { mx = 140, my = 110, owner = "hostile", health = 15 } } }
  check("nil", G.attack_tank_pill_lethal(st, w, info_of(10), 127, 110, ET5) == nil)
end

print("5. enemy beyond firing range adds travel at grass speed")
do
  local et = { id = 3, mx = 117, my = 110, wx = 117 * 256 + 128, wy = 110 * 256 + 128 }
  local pl = G.attack_tank_pill_lethal(st, world_of(0), info_of(30), 127, 110, et)
  local spd = C.TERRAIN_SPEED[7]
  check("travel (10 - 7) x 256 / grass", pl and near(pl.travel, 3 * 256 / spd), pl and pl.travel)
  check("fight 104 + travel", pl and near(pl.fight, 104 + 3 * 256 / spd), pl and pl.fight)
end

print("6. seen rate: the case (proxy calm, hits every 11 brain ticks)")
do
  -- Case g13: armour 30 -> 10 in four hits ~11 brain ticks apart.
  local s6 = { tick = 41497, _hit_log = {
    { t = 41463, lost = 5 }, { t = 41474, lost = 5 }, { t = 41485, lost = 5 }, { t = 41496, lost = 5 } } }
  local pl = G.attack_tank_pill_lethal(s6, world_of(0), info_of(10), 127, 110, ET5)
  check("seen 15 / 66 per engine tick", pl and near(pl.seen, 15 / 66), pl and pl.seen)
  check("rate = seen (above the calm 0.05)", pl and near(pl.rate, 15 / 66), pl and pl.rate)
  check("ttl 44 < 104: lethal", pl and near(pl.ttl, 44) and pl.lethal, pl and pl.ttl)
  pl = G.attack_tank_pill_lethal(s6, world_of(0), info_of(30), 127, 110, ET5)
  check("armour 30: ttl 132, not lethal", pl and near(pl.ttl, 132) and not pl.lethal, pl and pl.ttl)
  local old = { tick = 41497 + 60, _hit_log = s6._hit_log }
  pl = G.attack_tank_pill_lethal(old, world_of(0), info_of(10), 127, 110, ET5)
  check("last hit older than one calm reload: seen 0", pl and pl.seen == 0 and not pl.lethal, pl and pl.seen)
  local gap = { tick = 41497, _hit_log = {
    { t = 41300, lost = 5 }, { t = 41485, lost = 5 }, { t = 41496, lost = 5 } } }
  pl = G.attack_tank_pill_lethal(gap, world_of(0), info_of(10), 127, 110, ET5)
  check("chain stops at a gap over one reload", pl and near(pl.seen, 5 / 22), pl and pl.seen)
  C.ATTACK_TANK_PILL_LETHAL_SEEN_RATE = false
  pl = G.attack_tank_pill_lethal(s6, world_of(0), info_of(10), 127, 110, ET5)
  check("knob off: seen 0, ttl 200", pl and pl.seen == 0 and near(pl.ttl, 200), pl and pl.ttl)
  C.ATTACK_TANK_PILL_LETHAL_SEEN_RATE = true
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
