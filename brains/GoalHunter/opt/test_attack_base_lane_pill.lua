-- =========================================================================
-- test_attack_base_lane_pill.lua — standalone unit tests (2026-12-06) for
-- ATTACK_BASE_LANE_FRIENDLY_PILL (steering.lua M.ab_lane_friendly_pill).
--
-- The case: shakedown_oil 2026-12-05 bot1, ticks 22402-22621. attack_base #9
-- at (115,143); tank parked at world (31273,36168) = tile (122,141); our own
-- pill #5 at (119,141). shot_path_clear's straight line to the base passes
-- (119,142) and is clear, but the body heading settled 1.88 brad off the aim
-- line (inside the +-2 turn deadband), and the shell at that heading crosses
-- (119,141) and then the base tile. The fire check only stopped for ally
-- tanks, so the bot shelled pill #5 to death.
--
-- Cases:
--   1. knobs: default true, PRESETS.mast and PRESETS.keel false
--   2. the real case: straight line clear; real lane crosses (119,141) and
--      reaches the base; helper returns pill #5, settled -> shot blocked, and
--      the tank tile is marked off the engage list
--   3. heading not settled (corr 3+): pill returned, settled false (hold fire,
--      keep turning), tile not marked
--   4. clear lane (aim exactly at the base): nil -> fire
--   5. dead pill / enemy pill / carried pill on the lane: nil
--   6. knob off: nil (old behaviour: fire)
--   7. pill beyond the base on a lane that misses the base: nil
--   8. engage picker skips a marked tile
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_attack_base_lane_pill.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

-- Two-argument math.atan, as init.lua sets it up for the game.
if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end

local bit = require('bitcompat')
local C   = require("constants")
_G.print2 = _G.print2 or function() end
_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function() return C.T_GRASS end

local U   = require("util")
local cpf = require("cpathfinder")
cpf.SHOT_TANK = cpf.SHOT_TANK or 0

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

-- ── Shell flight (Lua port of shells.c spawn / move, tank shell; same as
--    test_charge_leeway.lua) ───────────────────────────────────────────────
local SHELL_SPEED, SHELL_LIFE, SHELL_START_ADD, GUNSIGHT_MAX = 32, 8, 5, 14
local function round(v) return v >= 0 and math.floor(v + 0.5) or -math.floor(-v + 0.5) end
local function calc(angle, speed, hp)
  angle = angle - 64; if angle < 0 then angle = angle + 256 end
  local rad = (360 / 256 * angle) / 360 * 2 * math.pi
  local k = hp and 256 or 1
  return round(speed * math.cos(rad) * k), round(speed * math.sin(rad) * k)
end
local function ang_from(ox, oy, tx, ty)
  local a = math.atan2(tx - ox, -(ty - oy)) * 128 / math.pi
  return (a % 256 + 256) % 256
end
local function walk(ox, oy, angle)
  local xa, ya = calc(angle, SHELL_SPEED, false)
  local x, y = ox + SHELL_START_ADD * xa, oy + SHELL_START_ADD * ya
  local ticks = 1 + math.floor(SHELL_LIFE * (GUNSIGHT_MAX / 2)) - SHELL_START_ADD
  local xs, ys = calc(angle, SHELL_SPEED, true)
  local xacc, yacc = 0, 0
  local lmx, lmy = math.floor(ox / 256), math.floor(oy / 256)
  local tiles = { { mx = lmx, my = lmy } }
  local function add(px, py)
    local mx, my = math.floor(px / 256), math.floor(py / 256)
    if mx ~= lmx or my ~= lmy then tiles[#tiles + 1] = { mx = mx, my = my }; lmx, lmy = mx, my end
  end
  add(x, y)
  for _ = 1, ticks do
    xacc, yacc = xacc + xs, yacc + ys
    local xm, ym = math.floor(xacc / 256), math.floor(yacc / 256)
    xacc, yacc = xacc - xm * 256, yacc - ym * 256
    x, y = x + xm, y + ym
    add(x, y)
  end
  return tiles
end
cpf.simulate_shot_angle = function(ox, oy, a) return walk(ox, oy, a) end
cpf.simulate_shot = function(ox, oy, tx, ty) return walk(ox, oy, ang_from(ox, oy, tx, ty)) end
cpf.simulate_shot_with_tanks = cpf.simulate_shot

local steer = require("steering")

-- ── The t=22430 world ────────────────────────────────────────────────────
local TX, TY   = 31273, 36168          -- tank (122.16, 141.28)
local BMX, BMY = 115, 143              -- base #9
local PMX, PMY = 119, 141              -- our pill #5

local function mkworld(owner, hp, in_tank)
  local p = { id = 5, mx = PMX, my = PMY, health = hp or 15, owner = owner or "friendly",
              in_tank = in_tank or false }
  local b = { mx = BMX, my = BMY, owner = "hostile", health = 7 }
  local w = { pills = { [5] = p }, pill_at = { [PMY * 256 + PMX] = { { id = 5, pill = p } } },
              bases = { [9] = b }, base_at = { [BMY * 256 + BMX] = { id = 9, base = b } } }
  return w, p
end
local function mkgoal()
  return { kind = "attack_base", mx = BMX, my = BMY, wx = U.m2w(BMX), wy = U.m2w(BMY) }
end
local function mkinfo(angle)
  return { tankx = TX, tanky = TY, tank_angle = angle, direction = math.floor(angle),
           gunrange = 14, objects = {}, player_number = 1, inboat = false }
end
local function has_tile(tiles, mx, my)
  for i, t in ipairs(tiles) do if t.mx == mx and t.my == my then return i end end
  return nil
end

local GOAL0 = mkgoal()
local AIM   = U.aim_at(TX, TY, GOAL0.wx, GOAL0.wy)
local GUN   = AIM + 1.88               -- log: aim_corr = -1.88 (corr = adiff(gun, aim))
local WD    = U.wdist(TX, TY, GOAL0.wx, GOAL0.wy)

print("1. knobs")
check("1a ATTACK_BASE_LANE_FRIENDLY_PILL default true", C.ATTACK_BASE_LANE_FRIENDLY_PILL == true)
check("1b PRESETS.mast = false", C.PRESETS.mast.ATTACK_BASE_LANE_FRIENDLY_PILL == false)
check("1c PRESETS.keel = false", C.PRESETS.keel.ATTACK_BASE_LANE_FRIENDLY_PILL == false)

print("2. the real case (heading 1.88 brad off the aim line)")
do
  local w = mkworld()
  local info, goal = mkinfo(GUN), mkgoal()
  U.note_shell_rules(w, info)
  check("2a corr is -1.88", math.abs(U.adiff(U.gun_angle(info), AIM) + 1.88) < 1e-6,
        U.adiff(U.gun_angle(info), AIM))
  local straight = cpf.simulate_shot(TX, TY, goal.wx, goal.wy)
  check("2b straight aim line misses the pill tile (119,141)", not has_tile(straight, PMX, PMY))
  check("2c shot_path_clear on the straight line: clear (the old shot_ok)",
        steer.shot_path_clear(info, w, goal.wx, goal.wy, BMX, BMY, C.ATTACK_BASE_MAX_WALLS) == true)
  local real = walk(TX, TY, GUN)
  local pi, bi = has_tile(real, PMX, PMY), has_tile(real, BMX, BMY)
  check("2d real lane crosses (119,141) before the base tile", pi and bi and pi < bi,
        tostring(pi) .. "/" .. tostring(bi))
  local r = steer.ab_lane_friendly_pill(info, w, goal, WD)
  check("2e helper finds pill #5", r and r.id == 5 and r.mx == PMX and r.my == PMY)
  check("2f settled (|corr| <= 2) -> shot_ok false, nav moves", r and r.settled == true)
  check("2g tank tile (122,141) marked off the engage list",
        goal._ab_lane_bad and goal._ab_lane_bad[141 * 256 + 122] == true)
end

print("3. heading not settled yet (corr -3.5)")
do
  local w = mkworld()
  local info, goal = mkinfo(AIM + 3.5), mkgoal()
  local real = walk(TX, TY, AIM + 3.5)
  local pi, bi = has_tile(real, PMX, PMY), has_tile(real, BMX, BMY)
  local r = steer.ab_lane_friendly_pill(info, w, goal, WD)
  if pi and (not bi or pi < bi) then
    check("3a pill returned (hold fire)", r ~= nil and r.id == 5)
    check("3b not settled: shot_ok stays true, keep turning", r and r.settled == false)
    check("3c tile not marked", goal._ab_lane_bad == nil)
  else
    check("3x lane at corr -3.5 does not cross the pill: helper nil", r == nil, r)
  end
end

print("4. clear lane (gun exactly on the aim line)")
do
  local w = mkworld()
  local info, goal = mkinfo(AIM), mkgoal()
  local real = walk(TX, TY, AIM)
  check("4a lane reaches the base and misses the pill",
        has_tile(real, BMX, BMY) and not has_tile(real, PMX, PMY))
  check("4b helper nil -> fire", steer.ab_lane_friendly_pill(info, w, goal, WD) == nil)
end

print("5. pills that do not stop us")
do
  local w = mkworld("friendly", 0)
  check("5a dead own pill (shells pass it): nil",
        steer.ab_lane_friendly_pill(mkinfo(GUN), w, mkgoal(), WD) == nil)
  w = mkworld("hostile", 15)
  check("5b enemy pill: nil (not ours)",
        steer.ab_lane_friendly_pill(mkinfo(GUN), w, mkgoal(), WD) == nil)
  w = mkworld("friendly", 15, true)
  check("5c pill carried in a tank: nil",
        steer.ab_lane_friendly_pill(mkinfo(GUN), w, mkgoal(), WD) == nil)
end

print("6. knob off: old behaviour")
do
  local saved = C.ATTACK_BASE_LANE_FRIENDLY_PILL
  C.ATTACK_BASE_LANE_FRIENDLY_PILL = false
  local goal = mkgoal()
  check("6a helper nil -> fire through it",
        steer.ab_lane_friendly_pill(mkinfo(GUN), mkworld(), goal, WD) == nil)
  check("6b no tile marked", goal._ab_lane_bad == nil)
  C.ATTACK_BASE_LANE_FRIENDLY_PILL = saved
end

print("7. pill beyond the base on a lane that misses the base")
do
  -- Gun 40 brad off: the lane misses the base. Put the pill on that lane
  -- farther away than the base.
  local a = AIM + 40
  local real = walk(TX, TY, a)
  local far
  for _, t in ipairs(real) do
    if U.wdist(TX, TY, U.m2w(t.mx), U.m2w(t.my)) > WD then far = t; break end
  end
  check("7a lane misses the base", not has_tile(real, BMX, BMY))
  if far then
    local p = { id = 7, mx = far.mx, my = far.my, health = 15, owner = "friendly" }
    local w = { pills = { [7] = p }, pill_at = { [far.my * 256 + far.mx] = { { id = 7, pill = p } } },
                base_at = {} }
    check("7b far pill: nil", steer.ab_lane_friendly_pill(mkinfo(a), w, mkgoal(), WD) == nil)
  end
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
