-- =========================================================================
-- test_base_shield_any_goal.lua -- standalone unit tests (2026-12-06) for
-- C.BASE_SHIELD_ANY_GOAL. builder.set_mode arms the base shield each tick
-- when the tank sits on a friendly base pad under flee_to_base (the pad is
-- that goal's base) or refuel_at_base (any friendly pad). Debug session
-- 20261206_014555_1_shakedown_bcb bot0: tank on base #15 (116,141), pill #1
-- (117,135) firing, dist 6, 16-22 trees, goal flee_to_base #15 or
-- refuel_at_base #14 (118,114); no wall until 19181.
--   1. knobs: default true, KEEL and MAST false.
--   2. flee_to_base on its base, firing pill 6 away: base_shield, wall
--      (116,140), decide() BUILD there, BASE_SHIELD_ANY_GOAL logged once.
--   3. refuel_at_base #14 with the tank on friendly pad #15: base_shield.
--   4. knob off: neither goal takes base_shield.
--   5. tank one square off the pad: no shield; goal wall fields cleared.
--   6. flee_to_base to another base while on a friendly pad: no shield.
--   7. hostile pad: no shield.
--   8. pill rules: firing pill 3 away no; calm pill 3 away yes; pill 2 away no.
--   9. too few trees: no shield.
--  10. other goal kinds (capture_pill) on the pad: no shield.
--  11-20 (test pass 2): refuel on its own pad; more goal kinds; neutral
--      pad, no base, each off-pad square, another friendly pad; trees at
--      the cost; pill rules with the close plan; knob off per kind; fields
--      cleared; log keys; old-rule wall terrain and exits; took-damage pick.
-- No engine: terrain and the walks are stubs.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_base_shield_any_goal.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })
_G.print2 = function(s) LOG[#LOG + 1] = tostring(s) end

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
if math.atan2 then
  local _a1, _a2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _a1(y) else return _a2(y, x) end end
end

-- brain.h values.
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2
_G.BUILDMODE_FARM, _G.BUILDMODE_ROAD, _G.BUILDMODE_BUILD = 1, 2, 3
_G.BUILDMODE_PBOX, _G.BUILDMODE_MINE = 4, 5
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0
_G.cpf_estimate_tank_travel_ticks = function() return 50 end

-- Terrain: grass everywhere, plus what a test sets.
local GRASS = 7
local TER = {}
_G.get_terrain = function(mx, my) return TER[my * 256 + mx] or GRASS end
_G.cpf_lgm_walk_path = function(sx, sy, dx, dy, bx, by, maxt, stuck, out)
  local x, y = sx * 256 + 128, sy * 256 + 128
  local tx, ty = dx * 256 + 128, dy * 256 + 128
  local n = 0
  while (x ~= tx or y ~= ty) and n < maxt do
    if x ~= tx then x = x + (tx > x and 16 or -16)
    else y = y + (ty > y and 16 or -16) end
    n = n + 1
    out[n * 2 - 1], out[n * 2] = x, y
  end
  return n
end
_G.cpf_lgm_travel_ticks_map = function(sx, sy, dx, dy)
  return (math.abs(sx - dx) + math.abs(sy - dy)) * 16
end

local C      = require("constants")
-- 2026-12-06: these checks pin the rules before BASE_SHIELD_V2_* (the v2
-- rules have their own tests, test_base_shield_v2*.lua).
C.BASE_SHIELD_V2_PLAN, C.BASE_SHIELD_V2_SCHED, C.BASE_SHIELD_V2_STAY = false, false, false
-- 2026-12-11: and the old fallback wall picks (test_base_shield_pick_order.lua
-- has the BASE_SHIELD_PICK_ORDER checks).
C.BASE_SHIELD_PICK_ORDER = false
local cpf    = require("cpathfinder")
local danger = require("danger")
local B      = require("builder")
local BP     = require("builder_pool")

local SQ = require("squad")
SQ.blitz_window = function() return nil end
SQ.blitz_shot_lines = function() return nil end
local FV = require("focus_vote")
FV.may_place = function() return true end
FV.note_reserve = function() end
require("pill_cover").pill_on_square = function() return nil end
cpf.influence_at = function() return 1 end
danger.tank_fire_age = function() return nil, nil end
danger.lgm_path_safe_enhanced = function() return true end
danger.lgm_certain_death = function() return nil end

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
local function count_log(pat)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find(pat) then n = n + 1 end end
  return n
end

-- Case map: base #15 (friendly) at (116,141) = the tank square; base #14
-- (friendly) at (118,114); firing pill #1 at (117,135), dist 6.
local TX, TY = 116, 141
local function mk(kind, gmx, gmy, opts)
  opts = opts or {}
  local tx, ty = opts.tx or TX, opts.ty or TY
  local info = { tankx = tx * 256 + 128, tanky = ty * 256 + 128,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = opts.trees or 16, carried_pills = 1, speed = 8,
                 direction = 0, mines = 0, shells = 11, armour = 10,
                 player_number = 0, objects = {} }
  local goal = { kind = kind, mx = gmx, my = gmy, target_id = opts.tid or 15 }
  local pill = { mx = opts.pmx or 117, my = opts.pmy or 135,
                 anger = opts.anger or 1.0, owner = "hostile", health = 15 }
  local state = { tick = 18451, goal = goal,
                  builder = { mode = "opportunistic", need_trees = 0 },
                  pf = { next_mx = -1, next_my = -1, status = "idle" },
                  perc = { threat_at_tank = 0, enemy_tanks = {},
                           pill_threats = { { pill = pill, id = 1,
                             dist = opts.pdist or 6, anger = pill.anger } } } }
  local b15 = { mx = 116, my = 141, owner = opts.owner or "friendly" }
  local b14 = { mx = 118, my = 114, owner = "friendly" }
  local world = { pills = {}, bases = { [15] = b15, [14] = b14 }, pill_at = {},
                  base_at = { [141 * 256 + 116] = { id = 15, base = b15 },
                              [114 * 256 + 118] = { id = 14, base = b14 } } }
  return state, world, info, goal
end
local function reset(knob)
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  C.BASE_SHIELD_ANY_GOAL = knob
end
local function fmt(c) return c and string.format("%s@(%d,%d)", c.action, c.x, c.y) end
local function wall_is(b, x, y)
  return b.wall_target and b.wall_target.mx == x and b.wall_target.my == y
end

-- 1. knobs
print("1. knobs")
check("BASE_SHIELD_ANY_GOAL default true", C.BASE_SHIELD_ANY_GOAL == true)
check("PRESETS.keel false", C.PRESETS.keel and C.PRESETS.keel.BASE_SHIELD_ANY_GOAL == false)
check("PRESETS.mast false", C.PRESETS.mast and C.PRESETS.mast.BASE_SHIELD_ANY_GOAL == false)
check("pool_render C_NAMES lists it", (function()
  for _, n in ipairs(require("pool_render").C_NAMES) do
    if n == "BASE_SHIELD_ANY_GOAL" then return true end
  end
  return false
end)())

-- 2. flee_to_base on its base
print("2. flee_to_base on its base")
do
  reset(true)
  local st, w, inf, goal = mk("flee_to_base", 116, 141)
  B.set_mode(st, w, inf, goal)
  local b = st.builder
  check("b.mode == base_shield", b.mode == "base_shield", b.mode)
  check("wall target (116,140)", wall_is(b, 116, 140),
        b.wall_target and (b.wall_target.mx .. "," .. b.wall_target.my))
  check("goal wall fields set", goal.shield_wall_mx == 116 and goal.shield_wall_my == 140)
  check("goal.base_shield not set (old path untouched)", goal.base_shield == nil)
  local saved_rung = BP.rung
  BP.rung = function() return nil end
  local c = B.decide(st, w, inf, st.tick)
  BP.rung = saved_rung
  check("decide: BUILD on (116,140)", c and c.action == BUILDMODE_BUILD and c.x == 116 and c.y == 140, fmt(c))
  B.set_mode(st, w, inf, goal)
  if HAS_PRINT2 then
    check("BASE_SHIELD_ANY_GOAL logged once",
          count_log("^BASE_SHIELD_ANY_GOAL t=18451 goal=flee_to_base#15 goal_base=%(116,141%) pad=%(116,141%) base#15 wall=%(116,140%) pill=%(117,135%) dist=6.0 anger=1.00 trees=16$") == 1
          and count_log("BASE_SHIELD_ANY_GOAL") == 1, count_log("BASE_SHIELD_ANY_GOAL"))
  end
end

-- 3. refuel_at_base #14 with the tank on pad #15
print("3. refuel_at_base for another base, tank on a friendly pad")
do
  reset(true)
  local st, w, inf, goal = mk("refuel_at_base", 118, 114, { tid = 14 })
  B.set_mode(st, w, inf, goal)
  check("b.mode == base_shield", st.builder.mode == "base_shield", st.builder.mode)
  check("wall target (116,140)", wall_is(st.builder, 116, 140))
  if HAS_PRINT2 then
    check("log names pad and goal base",
          count_log("goal=refuel_at_base#14 goal_base=%(118,114%) pad=%(116,141%) base#15") == 1)
  end
end

-- 4. knob off
print("4. knob off")
for _, g in ipairs({ { "flee_to_base", 116, 141 }, { "refuel_at_base", 118, 114 } }) do
  reset(false)
  local st, w, inf, goal = mk(g[1], g[2], g[3])
  B.set_mode(st, w, inf, goal)
  check(g[1] .. ": not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
  check(g[1] .. ": no log", count_log("BASE_SHIELD_ANY_GOAL") == 0)
end

-- 5. off the pad
print("5. tank off the pad")
do
  reset(true)
  local st, w, inf, goal = mk("flee_to_base", 116, 141)
  B.set_mode(st, w, inf, goal)
  check("on pad first: base_shield", st.builder.mode == "base_shield", st.builder.mode)
  inf.tanky = 142 * 256 + 128
  B.set_mode(st, w, inf, goal)
  check("one square south: not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
  check("goal wall fields cleared", goal.shield_wall_mx == nil and goal._bsa == nil)
end

-- 6. flee_to_base to another base
print("6. flee_to_base to another base, tank on a pad")
do
  reset(true)
  local st, w, inf, goal = mk("flee_to_base", 118, 114, { tid = 14 })
  B.set_mode(st, w, inf, goal)
  check("not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
end

-- 7. hostile pad
print("7. hostile pad")
do
  reset(true)
  local st, w, inf, goal = mk("refuel_at_base", 118, 114, { owner = "hostile" })
  B.set_mode(st, w, inf, goal)
  check("not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
end

-- 8. pill rules (same as goals.lua)
print("8. pill rules")
-- The old rules: BASE_SHIELD_CLOSE_PILL off (test_base_shield_close_pill.lua).
C.BASE_SHIELD_CLOSE_PILL = false
do
  reset(true)
  local st, w, inf, goal = mk("flee_to_base", 116, 141, { pdist = 3, pmy = 138 })
  B.set_mode(st, w, inf, goal)
  check("firing pill 3 away: no shield", st.builder.mode ~= "base_shield", st.builder.mode)
  reset(true)
  st, w, inf, goal = mk("flee_to_base", 116, 141, { pdist = 3, pmy = 138, anger = 0 })
  B.set_mode(st, w, inf, goal)
  check("calm pill 3 away: base_shield", st.builder.mode == "base_shield", st.builder.mode)
  reset(true)
  st, w, inf, goal = mk("flee_to_base", 116, 141, { pdist = 2, pmy = 139, anger = 0 })
  B.set_mode(st, w, inf, goal)
  check("pill 2 away: no shield", st.builder.mode ~= "base_shield", st.builder.mode)
  reset(true)
  TER[140 * 256 + 116] = C.T_BUILDING
  st, w, inf, goal = mk("flee_to_base", 116, 141)
  B.set_mode(st, w, inf, goal)
  check("wall square already a wall: no shield", st.builder.mode ~= "base_shield", st.builder.mode)
end
C.BASE_SHIELD_CLOSE_PILL = true

-- 9. too few trees
print("9. too few trees")
do
  reset(true)
  local st, w, inf, goal = mk("flee_to_base", 116, 141, { trees = C.BASE_SHIELD_BUILD_COST - 1 })
  B.set_mode(st, w, inf, goal)
  check("not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
end

-- 10. other goal kinds
print("10. other goal kinds on the pad")
do
  reset(true)
  local st, w, inf, goal = mk("capture_base", 116, 141)
  B.set_mode(st, w, inf, goal)
  check("capture_base: not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
end


-- ── 11-22: more cases (2026-12-06, test pass 2) ─────────────────────────
-- C.BASE_SHIELD_SUSTAIN (cae97118c, after ANY_GOAL) changes the
-- short-of-trees path. These sections cover ANY_GOAL without it.
local SUSTAIN0 = C.BASE_SHIELD_SUSTAIN
C.BASE_SHIELD_SUSTAIN = false
local function arm(kind, gmx, gmy, opts, prep)
  reset(true)
  local st, w, inf, goal = mk(kind, gmx, gmy, opts)
  if prep then prep(st, w, inf, goal) end
  B.set_mode(st, w, inf, goal)
  return st, w, inf, goal
end
local function decide(st, w, inf)
  local saved = BP.rung
  BP.rung = function() return nil end
  local c = B.decide(st, w, inf, st.tick)
  BP.rung = saved
  return c
end

print("11. refuel_at_base on its own pad")
do
  local st, w, inf, goal = arm("refuel_at_base", 116, 141)
  check("refuel #15 on pad #15: base_shield, wall (116,140)",
        st.builder.mode == "base_shield" and wall_is(st.builder, 116, 140), st.builder.mode)
  check("  ... goal._bsa set, old-rule wall (no close plan)", goal._bsa == true and st.builder.close_shield == nil)
  if HAS_PRINT2 then
    check("  ... log goal=refuel_at_base#15 goal_base=(116,141) pad=(116,141)",
          count_log("goal=refuel_at_base#15 goal_base=%(116,141%) pad=%(116,141%) base#15 wall=%(116,140%)") == 1)
  end
  local c = decide(st, w, inf)
  check("  ... decide: BUILD (116,140)", c and c.action == BUILDMODE_BUILD and c.x == 116 and c.y == 140, fmt(c))
  C.BASE_SHIELD_ANY_GOAL = false
  st.builder.mode = "opportunistic"
  B.set_mode(st, w, inf, goal)
  check("  ... knob off: no shield from ANY_GOAL (goal.shield_wall_mx not from goals.lua)",
        st.builder.mode ~= "base_shield", st.builder.mode)
  C.BASE_SHIELD_ANY_GOAL = true
end

print("12. other goal kinds on the pad")
for _, k in ipairs({ "capture_pill", "attack_pill", "explore", "none", "goto_tile", "defend_pill", "capture_base" }) do
  local st, _, _, goal = arm(k, 116, 141)
  check(k .. ": no shield, no goal wall fields",
        st.builder.mode ~= "base_shield" and goal._bsa == nil and goal._bsc_park == nil, st.builder.mode)
end

print("13. the pad")
do
  local st = arm("refuel_at_base", 118, 114, { owner = "neutral" })
  check("neutral pad, refuel elsewhere: no shield", st.builder.mode ~= "base_shield", st.builder.mode)
  st = arm("flee_to_base", 116, 141, { owner = "neutral" })
  check("neutral pad, flee to it: no shield", st.builder.mode ~= "base_shield", st.builder.mode)
  st = arm("refuel_at_base", 118, 114, { tx = 120, ty = 141 })
  check("no base under the tank (120,141): no shield", st.builder.mode ~= "base_shield", st.builder.mode)
  for _, d in ipairs({ { 1, 1 }, { -1, 1 }, { 1, -1 }, { -1, -1 }, { 0, -1 }, { 1, 0 } }) do
    for _, k in ipairs({ "flee_to_base", "refuel_at_base" }) do
      st = arm(k, 116, 141, { tx = 116 + d[1], ty = 141 + d[2] })
      check(string.format("%s, tank one off (%+d,%+d): no shield", k, d[1], d[2]),
            st.builder.mode ~= "base_shield", st.builder.mode)
    end
  end
  -- refuel_at_base for a far base, tank on pad #14 (the other friendly pad)
  st = arm("refuel_at_base", 116, 141, { tx = 118, ty = 114, pmx = 118, pmy = 108, pdist = 6 })
  check("refuel #15, tank on friendly pad #14, pill 6 north: shield wall (118,113)",
        st.builder.mode == "base_shield" and wall_is(st.builder, 118, 113), st.builder.mode)
  if HAS_PRINT2 then
    check("  ... log names base#14 and goal #15",
          count_log("goal=refuel_at_base#15 goal_base=%(116,141%) pad=%(118,114%) base#14 wall=%(118,113%)") == 1)
  end
  st = arm("flee_to_base", 116, 141, { tx = 118, ty = 114, pmx = 118, pmy = 108, pdist = 6 })
  check("flee to #15, tank on pad #14: no shield (flee needs its own base)", st.builder.mode ~= "base_shield")
end

print("14. trees")
for _, c in ipairs({ { 0, false }, { 1, false }, { 2, true }, { 3, true } }) do
  for _, k in ipairs({ "flee_to_base", "refuel_at_base" }) do
    local st = arm(k, 116, 141, { trees = c[1] })
    check(string.format("%s, %d trees: %s", k, c[1], c[2] and "shield" or "no shield"),
          (st.builder.mode == "base_shield") == c[2], st.builder.mode)
  end
end

print("15. pill rules with the close plan on")
-- The close plan needs the engine pill-shell walk (classic rules). The same
-- copy as test_base_shield_close_geometry.lua, which checks it against C.
do
  local R2PI = 2.0 * 3.14159
  local function rnd(v) if v >= 0 then return math.floor(v + 0.5) else return -math.floor(-v + 0.5) end end
  local function calc_angle(x1, y1, x2, y2)
    local gx, gy = math.abs(x2 - x1), math.abs(y2 - y1)
    local a = (gy ~= 0) and math.atan(gx / gy) or math.pi / 2
    local r = (256.0 / 360.0) * ((a / R2PI) * 360.0)
    if x2 - x1 <= 0 and y2 - y1 <= 0 then r = 256.0 - r
    elseif x2 - x1 > 0 and y2 - y1 >= 0 then r = 128.0 - r
    elseif x2 - x1 <= 0 and y2 - y1 >= 0 then r = r + 128.0 end
    return r
  end
  _G.cpf_simulate_shot_with_tanks = function(ox, oy, tx, ty, shooter, sight, tanks, owner)
    local ang = calc_angle(ox, oy, tx, ty) - 64
    if ang < 0 then ang = ang + 256.0 end
    local d = ((360.0 / 256.0) * ang / 360.0) * R2PI
    local x = ox + 5 * rnd(32 * math.cos(d))
    local y = oy + 5 * rnd(32 * math.sin(d))
    local xs, ys = rnd(32 * math.cos(d) * 256.0), rnd(32 * math.sin(d) * 256.0)
    local xa, ya = 0, 0
    local out = { { mx = math.floor(ox / 256), my = math.floor(oy / 256), hit_type = 0, hit_id = 0 } }
    local lx, ly = out[1].mx, out[1].my
    local mx, my = math.floor(x / 256), math.floor(y / 256)
    if mx ~= lx or my ~= ly then
      out[#out + 1] = { mx = mx, my = my, hit_type = 0, hit_id = 0 }; lx, ly = mx, my
    end
    for _ = 1, 1 + math.floor(8 * 8.375) - 5 do
      xa, ya = xa + xs, ya + ys
      local xm, ym = math.floor(xa / 256), math.floor(ya / 256)
      xa, ya = xa - xm * 256, ya - ym * 256
      x, y = x + xm, y + ym
      for i = 1, #tanks do
        local t = tanks[i]
        if t.player_num ~= owner then
          local dx, dy = t.wx - x, t.wy - y
          if math.abs(dx) < 112 and math.abs(dy) < 112 and dx * dx + dy * dy < 112 * 112 then
            out[#out + 1] = { mx = math.floor(x / 256), my = math.floor(y / 256), hit_type = 1, hit_id = t.player_num }
            return out
          end
        end
      end
      mx, my = math.floor(x / 256), math.floor(y / 256)
      if mx ~= lx or my ~= ly then
        out[#out + 1] = { mx = mx, my = my, hit_type = 0, hit_id = 0 }; lx, ly = mx, my
      end
    end
    return out
  end
end
for _, c in ipairs({
  -- pill (mx,my), dist, anger, shield?, wall, close plan?
  { 116, 135, 6, 0, true, "116,140", false },
  { 116, 135, 6, 1.0, true, "116,140", false },
  { 116, 137, 4, 1.0, true, "116,140", false },
  { 116, 137, 4, 0, true, "116,140", false },
  { 116, 138, 3, 0, true, "116,140", false },
  { 116, 138, 3, 1.0, true, "116,140", true },     -- (0,-3) firing: close plan
  { 116, 139, 2, 1.0, true, "116,140", true },     -- (0,-2): close plan
  { 114, 141, 2, 0, true, "115,141", true },       -- (-2,0)
  { 115, 142, 2, 1.0, false },                     -- (-1,1): park plan, see below
  { 117, 141, 1, 1.0, false },                     -- touching: skip
  { 120, 141, 4, 0.3, false },                     -- anger exactly 0.3, 4 away: no rule
}) do
  local st, _, _, goal = arm("flee_to_base", 116, 141, { pmx = c[1], pmy = c[2], pdist = c[3], anger = c[4] })
  local b = st.builder
  local name = string.format("pill (%d,%d) dist %d anger %.1f: ", c[1], c[2], c[3], c[4])
  if c[5] then
    check(name .. "shield " .. c[6] .. (c[7] and " (close plan)" or " (old rule)"),
          b.mode == "base_shield" and b.wall_target and (b.wall_target.mx .. "," .. b.wall_target.my) == c[6]
          and (b.close_shield == true) == c[7], b.mode)
  elseif c[1] == 115 then
    check(name .. "park plan: shield wall (116,142), park point set",
          b.mode == "base_shield" and wall_is(b, 116, 142) and goal._bsc_park ~= nil, b.mode)
  else
    check(name .. "no shield", b.mode ~= "base_shield" and goal._bsc_park == nil, b.mode)
  end
end

print("16. knob off per kind and pill")
for _, k in ipairs({ "flee_to_base", "refuel_at_base" }) do
  for _, p in ipairs({ { 116, 135, 6 }, { 116, 139, 2 }, { 115, 142, 2 } }) do
    local st, _, _, goal = arm(k, k == "flee_to_base" and 116 or 118, k == "flee_to_base" and 141 or 114,
      { pmx = p[1], pmy = p[2], pdist = p[3] }, function() C.BASE_SHIELD_ANY_GOAL = false end)
    check(string.format("knob off, %s, pill (%d,%d): no shield, no park", k, p[1], p[2]),
          st.builder.mode ~= "base_shield" and goal._bsc_park == nil and goal._bsa == nil, st.builder.mode)
  end
end

print("17. fields cleared when the goal changes")
do
  local st, w, inf, goal = arm("flee_to_base", 116, 141)
  check("armed", goal._bsa == true and goal.shield_wall_mx == 116)
  goal.kind = "explore"
  B.set_mode(st, w, inf, goal)
  check("kind explore: not base_shield, fields cleared",
        st.builder.mode ~= "base_shield" and goal._bsa == nil and goal.shield_wall_mx == nil, st.builder.mode)
  goal.kind = "flee_to_base"
  B.set_mode(st, w, inf, goal)
  check("back to flee: armed again", st.builder.mode == "base_shield" and goal._bsa == true)
  st.perc.pill_threats = {}
  B.set_mode(st, w, inf, goal)
  check("pill gone: not base_shield, fields cleared", st.builder.mode ~= "base_shield" and goal._bsa == nil)
  -- goals.lua's own shield fields (no _bsa) are left alone.
  goal.shield_wall_mx, goal.shield_wall_my = 117, 141
  B.set_mode(st, w, inf, goal)
  check("goals.lua wall fields (no _bsa) kept", goal.shield_wall_mx == 117 and goal.shield_wall_my == 141)
end

print("18. log once, again on a new key")
do
  local st, w, inf, goal = arm("flee_to_base", 116, 141)
  for _ = 1, 4 do B.set_mode(st, w, inf, goal) end
  if HAS_PRINT2 then
    check("5 ticks: 1 line", count_log("^BASE_SHIELD_ANY_GOAL") == 1, count_log("^BASE_SHIELD_ANY_GOAL"))
  end
  goal.kind = "refuel_at_base"
  B.set_mode(st, w, inf, goal)
  if HAS_PRINT2 then
    check("kind refuel: a 2nd line", count_log("^BASE_SHIELD_ANY_GOAL") == 2)
  end
  goal.kind = "flee_to_base"
  B.set_mode(st, w, inf, goal)
  if HAS_PRINT2 then
    check("back to flee: a 3rd line (one key slot)", count_log("^BASE_SHIELD_ANY_GOAL") == 3)
  end
  st.perc.pill_threats[1].pill.mx, st.perc.pill_threats[1].pill.my = 122, 141
  st.perc.pill_threats[1].dist = 6
  B.set_mode(st, w, inf, goal)
  if HAS_PRINT2 then
    check("pill moves east: wall (117,141), a 4th line",
          wall_is(st.builder, 117, 141) and count_log("^BASE_SHIELD_ANY_GOAL") == 4, count_log("^BASE_SHIELD_ANY_GOAL"))
  end
end

print("19. old-rule wall square")
for _, c in ipairs({ { "RIVER", false }, { "DEEPSEA", false }, { "HALFBUILD", false }, { "BUILDING", false },
                     { "FOREST", true }, { "ROAD", true }, { "SWAMP", true }, { "CRATER", true } }) do
  local st = arm("flee_to_base", 116, 141, nil, function() TER[140 * 256 + 116] = C["T_" .. c[1]] end)
  check(string.format("wall square (116,140) %s: %s", c[1], c[2] and "shield" or "no shield"),
        (st.builder.mode == "base_shield") == c[2], st.builder.mode)
end
do
  local st, w, inf = arm("flee_to_base", 116, 141, nil, function() TER[140 * 256 + 116] = C.T_FOREST end)
  local c = decide(st, w, inf)
  check("forest on the wall square: decide FARM (116,140) first",
        c and c.action == BUILDMODE_FARM and c.x == 116 and c.y == 140, fmt(c))
end
do
  local blk = function()
    TER[141 * 256 + 117] = C.T_DEEPSEA; TER[141 * 256 + 115] = C.T_DEEPSEA; TER[142 * 256 + 116] = C.T_DEEPSEA
  end
  local st = arm("flee_to_base", 116, 141, nil, blk)
  check("E, W, S deep sea, wall N: no way off, no shield", st.builder.mode ~= "base_shield", st.builder.mode)
  st = arm("flee_to_base", 116, 141, nil, function() blk(); TER[142 * 256 + 116] = C.T_RIVER end)
  check("E, W deep sea, S river: shield", st.builder.mode == "base_shield", st.builder.mode)
end

print("20. took damage: decide's own base shield (Priority 0.5)")
-- A firing pill 3 north with CLOSE_PILL off: set_mode's old rule turns it
-- down, so only decide's took-damage pick can build. ANY_GOAL lets
-- flee_to_base use it.
for _, c in ipairs({
  { "flee_to_base", true, true }, { "flee_to_base", false, false },
  { "refuel_at_base", true, true }, { "refuel_at_base", false, true },
}) do
  local st, w, inf = arm(c[1], 116, 141, { pmx = 116, pmy = 138, pdist = 3 }, function(st0, _, inf0)
    C.BASE_SHIELD_CLOSE_PILL = false
    C.BASE_SHIELD_ANY_GOAL = c[2]
    st0.took_damage_this_tick = true
    inf0.base = { x = 116, y = 141 }
  end)
  check(string.format("%s, ANY_GOAL %s: set_mode leaves it (firing 3 away)", c[1], tostring(c[2])),
        st.builder.mode ~= "base_shield", st.builder.mode)
  local cc = decide(st, w, inf)
  local built = cc and cc.action == BUILDMODE_BUILD and cc.x == 116 and cc.y == 140
  check(string.format("%s, ANY_GOAL %s, took damage: %s", c[1], tostring(c[2]), c[3] and "BUILD (116,140)" or "no BUILD"),
        (built and true or false) == c[3], fmt(cc))
  C.BASE_SHIELD_CLOSE_PILL = true
end
do
  -- No damage this tick: nothing.
  local st, w, inf = arm("flee_to_base", 116, 141, { pmx = 116, pmy = 138, pdist = 3 }, function(_, _, inf0)
    C.BASE_SHIELD_CLOSE_PILL = false
    inf0.base = { x = 116, y = 141 }
  end)
  local cc = decide(st, w, inf)
  check("flee_to_base, no damage this tick: no BUILD", not (cc and cc.action == BUILDMODE_BUILD), fmt(cc))
  C.BASE_SHIELD_CLOSE_PILL = true
  -- Close plan armed: decide keeps it (b.close_shield), the angle pick does not run.
  st, w, inf = arm("flee_to_base", 116, 141, { pmx = 114, pmy = 140, pdist = 3 }, function(st0, _, inf0)
    st0.took_damage_this_tick = true
    inf0.base = { x = 116, y = 141 }
  end)
  local want = st.builder.wall_target and (st.builder.wall_target.mx .. "," .. st.builder.wall_target.my)
  cc = decide(st, w, inf)
  check("close plan armed (pill (114,140) firing 3 away), took damage: BUILD the plan wall " .. tostring(want),
        st.builder.close_shield == true and cc and cc.action == BUILDMODE_BUILD
        and (cc.x .. "," .. cc.y) == want, fmt(cc))
end

C.BASE_SHIELD_SUSTAIN = SUSTAIN0

C.BASE_SHIELD_ANY_GOAL = true
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
