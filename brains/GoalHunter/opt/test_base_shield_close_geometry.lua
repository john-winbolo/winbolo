-- =========================================================================
-- test_base_shield_close_geometry.lua -- standalone unit tests (2026-12-06)
-- for C.BASE_SHIELD_CLOSE_PILL and C.BASE_SHIELD_CLOSE_PARK: the geometry
-- table, terrain, trees, exits, the certain-death guard, the plan cache,
-- steering's park point, the builder's tree farm near the pad, and the
-- presets of all four 2026-12-06 knobs (BASE_SHIELD_ANY_GOAL,
-- HAUL_FLEE_REFUEL_STICKY, BASE_SHIELD_CLOSE_PILL, BASE_SHIELD_CLOSE_PARK).
--   1. C golden: the test's Lua shell walk against tiles dumped from the
--      real C brainPathfinderSimulateShotWithTanks (engine-exact, classic
--      rules), 72 shots. (A one-off harness linked bolo_static.lib and
--      compared 9000 shots, pills -5..5 around two pads, 0 mismatches.)
--   2. geometry table, pad (102,131), grass: a pill at every offset
--      dx,dy in -4..4 (not 0,0), one row each, no mirroring. Walls, park
--      point, covered count, SKIP open count. The table was made from the
--      C dump with a search written apart from builder.lua.
--      Hand-checked rows: (-1,1) = debug session 20261206_014555_1 bot1
--      (wall (102,132), park (3,3), 9 covered, 7 neighbours, 7/25 open with
--      both corner walls); (-2,0): wall (101,131); (-3,1): two walls.
--   3. the same table on pad (40,200) and at the four map edges.
--   4. base_shield_pick per offset, calm and firing: old rule or close plan.
--   5. the Andrew case: (101,131) alone covers the upper-left triangle,
--      (102,132) alone the lower-right, the x+y=234 band stays open.
--   6. terrain: walls, half walls and forest already there; river, deep
--      sea, swamp, pillbox, base square, pill square, map edge.
--   7. trees: one wall, two walls, park plan.
--   8. base_shield_exit_ok with two walls.
--   9. BUILDER_CERTAIN_DEATH guard on every close plan kind.
--  10. plan cache per pill + pad; SKIP / CLOSE / PARK logs once.
--  11. steering park point.
--  12. trees near the pad (0 or 1 trees): what the builder does.
--  13. presets: the four knobs.
-- Lines starting "  NOTE" are findings, not checks.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_base_shield_close_geometry.lua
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

_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2
_G.BUILDMODE_FARM, _G.BUILDMODE_ROAD, _G.BUILDMODE_BUILD = 1, 2, 3
_G.BUILDMODE_PBOX, _G.BUILDMODE_MINE = 4, 5
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0
_G.cpf_estimate_tank_travel_ticks = function() return 50 end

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

-- Engine pill-shell walk (classic rules: shell_speed 32, shell_start_add 5,
-- shell_life 8, pill_fire_length 8.375, tank_hit_radius 112). The same copy
-- as test_base_shield_close_pill.lua; section 1 checks it against C.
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
local SIM_CALLS = 0
_G.cpf_simulate_shot_with_tanks = function(ox, oy, tx, ty, shooter, sight, tanks, owner)
  SIM_CALLS = SIM_CALLS + 1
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

local C      = require("constants")
-- 2026-12-06: these checks pin the rules before BASE_SHIELD_V2_* (the v2
-- rules have their own tests, test_base_shield_v2*.lua).
C.BASE_SHIELD_V2_PLAN, C.BASE_SHIELD_V2_SCHED, C.BASE_SHIELD_V2_STAY = false, false, false
-- 2026-12-11: and the old fallback wall picks (test_base_shield_pick_order.lua
-- has the BASE_SHIELD_PICK_ORDER checks).
C.BASE_SHIELD_PICK_ORDER = false
local U      = require("util")
local cpf    = require("cpathfinder")
local danger = require("danger")
local B      = require("builder")
local BP     = require("builder_pool")
local S      = require("steering")

local SQ = require("squad")
SQ.blitz_window = function() return nil end
SQ.blitz_shot_lines = function() return nil end
local FV = require("focus_vote")
FV.may_place = function() return true end
FV.note_reserve = function() end
local PILLSQ = {}   -- squares with a pill on them (pill_cover stub)
require("pill_cover").pill_on_square = function(_, mx, my)
  return PILLSQ[my * 256 + mx]
end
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
local function note(s) print("  NOTE " .. s) end
local function count_log(pat)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find(pat) then n = n + 1 end end
  return n
end

local BMX, BMY = 102, 131
local DX8 = { 0, 1, 1, 1, 0, -1, -1, -1 }
local DY8 = { -1, -1, 0, 1, 1, 1, 0, -1 }
local E, STEP = 0.15, 0.175

-- A tank on pad (bmx,bmy) = friendly base #12, one pill at (pmx,pmy).
local function mk(pmx, pmy, opts)
  opts = opts or {}
  local bmx, bmy = opts.bmx or BMX, opts.bmy or BMY
  local info = { tankx = bmx * 256 + 128, tanky = bmy * 256 + 128,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = opts.trees or 8, carried_pills = 0, speed = opts.speed or 0,
                 direction = 0, mines = 0, shells = 25, armour = 10,
                 player_number = 1, objects = {},
                 base = { x = bmx, y = bmy } }
  local goal = { kind = opts.kind or "refuel_at_base", mx = bmx, my = bmy, target_id = 12 }
  local pill = { mx = pmx, my = pmy, anger = opts.anger or 0, owner = "hostile", health = 15 }
  local pdist = math.abs(pmx - bmx) + math.abs(pmy - bmy)
  local state = { tick = 2197, goal = goal,
                  builder = { mode = "opportunistic", need_trees = 0 },
                  pf = { next_mx = -1, next_my = -1, status = "idle" },
                  perc = { threat_at_tank = 0, enemy_tanks = {},
                           pill_threats = { { pill = pill, id = 15,
                             dist = pdist, anger = pill.anger } } } }
  local b12 = { mx = bmx, my = bmy, owner = "friendly" }
  local world = { pills = {}, bases = { [12] = b12 }, pill_at = {},
                  base_at = { [bmy * 256 + bmx] = { id = 12, base = b12 } } }
  return state, world, info, goal, pill
end
local REFUEL_PAD_PARK0 = C.REFUEL_PAD_PARK
local MIN_DIST0 = C.BASE_SHIELD_MIN_DIST
local function reset()
  for k in pairs(TER) do TER[k] = nil end
  for k in pairs(PILLSQ) do PILLSQ[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  C.BASE_SHIELD_ANY_GOAL = true
  C.BASE_SHIELD_CLOSE_PILL = true
  C.BASE_SHIELD_CLOSE_PARK = true
  -- C.BASE_SHIELD_SUSTAIN (cae97118c, after the four features) changes the
  -- short-of-trees path. These tests cover the four features without it.
  C.BASE_SHIELD_SUSTAIN = false
  C.REFUEL_PAD_PARK = REFUEL_PAD_PARK0
  C.BASE_SHIELD_MIN_DIST = MIN_DIST0
end
local function wall_is(b, x, y)
  return b.wall_target and b.wall_target.mx == x and b.wall_target.my == y
end
local function wt(b) return b.wall_target and (b.wall_target.mx .. "," .. b.wall_target.my) or "nil" end
local function fmt(c) return c and string.format("%s@(%d,%d)", c.action, c.x, c.y) or "nil" end
local function wstr(walls)
  if not walls then return "nil" end
  local t = {}
  for _, q in ipairs(walls) do t[#t + 1] = q.mx .. "," .. q.my end
  return table.concat(t, "+")
end
local function decide(st, w, inf)
  local saved = BP.rung
  BP.rung = function() return nil end
  local c = B.decide(st, w, inf, st.tick)
  BP.rung = saved
  return c
end
-- The plan for one pill, fresh state, so no cache.
local function plan(pmx, pmy, opts)
  opts = opts or {}
  local st, w = mk(pmx, pmy, opts)
  local bmx, bmy = opts.bmx or BMX, opts.bmy or BMY
  local walls, pk = B.base_shield_close_plan(st, w, { mx = pmx, my = pmy, anger = opts.anger or 0 },
                                             bmx, bmy, math.abs(pmx - bmx) + math.abs(pmy - bmy))
  return walls, pk, st
end
local function park_str(pk)
  if not pk then return "nil" end
  return string.format("(%d,%d) cov=%d nb=%d", pk.i, pk.j, pk.ncov, pk.nb)
end

-- ── 1. C golden ──────────────────────────────────────────────────────────
-- "ox oy tx ty" -> "mx,my,hit ..." from brainPathfinderSimulateShotWithTanks
-- (SetShotSimExact 1, shooter PILL, tank player 0 at the target, owner 255).
-- Pill (101,132) to the 25 park points of pad (102,131); every pill offset
-- -3..3 to the pad centre point (2,2) = wu (26240,33664).
print("1. C golden: Lua shell walk = C shell walk")
local GOLDEN = {
  { "25472 32896 26240 33664", "99,128,0 100,129,0 101,130,0 102,131,0 102,131,1" },
  { "25728 32896 26240 33664", "100,128,0 100,129,0 101,129,0 101,130,0 102,130,0 102,131,0 102,131,1" },
  { "25984 32896 26240 33664", "101,128,0 101,129,0 102,130,0 102,131,1" },
  { "26240 32896 26240 33664", "102,128,0 102,129,0 102,130,0 102,131,0 102,131,1" },
  { "26496 32896 26240 33664", "103,128,0 103,129,0 102,130,0 102,131,1" },
  { "26752 32896 26240 33664", "104,128,0 104,129,0 103,129,0 103,130,0 102,130,0 102,131,0 102,131,1" },
  { "27008 32896 26240 33664", "105,128,0 104,129,0 103,130,0 102,131,0 102,131,1" },
  { "25472 33152 26240 33664", "99,129,0 100,129,0 100,130,0 101,130,0 101,131,0 102,131,0 102,131,1" },
  { "25728 33152 26240 33664", "100,129,0 101,130,0 102,131,0 102,131,1" },
  { "25984 33152 26240 33664", "101,129,0 101,130,0 102,130,0 102,131,0 102,131,1" },
  { "26240 33152 26240 33664", "102,129,0 102,130,0 102,131,0 102,131,1" },
  { "26496 33152 26240 33664", "103,129,0 103,130,0 102,130,0 102,131,0 102,131,1" },
  { "26752 33152 26240 33664", "104,129,0 103,130,0 102,131,0 102,131,1" },
  { "27008 33152 26240 33664", "105,129,0 104,129,0 104,130,0 103,130,0 103,131,0 102,131,0 102,131,1" },
  { "25472 33408 26240 33664", "99,130,0 100,130,0 101,131,0 102,131,1" },
  { "25728 33408 26240 33664", "100,130,0 101,130,0 101,131,0 102,131,0 102,131,1" },
  { "25984 33408 26240 33664", "101,130,0 102,131,0 102,131,1" },
  { "26240 33408 26240 33664", "102,130,0 102,131,0 102,131,1" },
  { "26496 33408 26240 33664", "103,130,0 102,131,0 102,131,1" },
  { "26752 33408 26240 33664", "104,130,0 103,130,0 103,131,0 102,131,0 102,131,1" },
  { "27008 33408 26240 33664", "105,130,0 104,130,0 103,131,0 102,131,1" },
  { "25472 33664 26240 33664", "99,131,0 100,131,0 101,131,0 102,131,0 102,131,1" },
  { "25728 33664 26240 33664", "100,131,0 101,131,0 102,131,0 102,131,1" },
  { "25984 33664 26240 33664", "101,131,0 102,131,0 102,131,1" },
  { "26496 33664 26240 33664", "103,131,0 102,131,0 102,131,1" },
  { "26752 33664 26240 33664", "104,131,0 103,131,0 102,131,1" },
  { "27008 33664 26240 33664", "105,131,0 104,131,0 103,131,0 102,131,1" },
  { "25472 33920 26240 33664", "99,132,0 100,132,0 101,131,0 102,131,1" },
  { "25728 33920 26240 33664", "100,132,0 101,132,0 101,131,0 102,131,0 102,131,1" },
  { "25984 33920 26150 33574", "101,132,0 101,131,0 101,131,1" },
  { "25984 33920 26195 33574", "101,132,0 101,131,0 102,131,0 102,131,1" },
  { "25984 33920 26240 33574", "101,132,0 101,131,0 102,131,0 102,131,1" },
  { "25984 33920 26285 33574", "101,132,0 101,131,0 102,131,0 102,131,1" },
  { "25984 33920 26330 33574", "101,132,0 102,131,0 102,131,1" },
  { "25984 33920 26150 33619", "101,132,0 101,131,0 101,131,1" },
  { "25984 33920 26195 33619", "101,132,0 101,131,0 102,131,0 102,131,1" },
  { "25984 33920 26240 33619", "101,132,0 101,131,0 102,131,0 102,131,1" },
  { "25984 33920 26285 33619", "101,132,0 102,131,0 102,131,1" },
  { "25984 33920 26330 33619", "101,132,0 102,132,0 102,131,0 102,131,1" },
  { "25984 33920 26150 33664", "101,132,0 101,131,0 101,131,1" },
  { "25984 33920 26195 33664", "101,132,0 101,131,0 102,131,1" },
  { "25984 33920 26240 33664", "101,132,0 102,131,0 102,131,1" },
  { "25984 33920 26285 33664", "101,132,0 102,132,0 102,131,0 102,131,1" },
  { "25984 33920 26330 33664", "101,132,0 102,132,0 102,131,0 102,131,1" },
  { "25984 33920 26150 33709", "101,132,0 101,131,1" },
  { "25984 33920 26195 33709", "101,132,0 102,131,1" },
  { "25984 33920 26240 33709", "101,132,0 102,132,0 102,131,1" },
  { "25984 33920 26285 33709", "101,132,0 102,132,0 102,131,0 102,131,1" },
  { "25984 33920 26330 33709", "101,132,0 102,132,0 102,131,0 102,131,1" },
  { "25984 33920 26150 33754", "101,132,0 102,131,1" },
  { "25984 33920 26195 33754", "101,132,0 102,132,1" },
  { "25984 33920 26240 33754", "101,132,0 102,132,0 102,132,1" },
  { "25984 33920 26285 33754", "101,132,0 102,132,0 102,132,1" },
  { "25984 33920 26330 33754", "101,132,0 102,132,0 102,132,1" },
  { "26240 33920 26240 33664", "102,132,0 102,131,0 102,131,1" },
  { "26496 33920 26240 33664", "103,132,0 102,131,0 102,131,1" },
  { "26752 33920 26240 33664", "104,132,0 103,132,0 103,131,0 102,131,0 102,131,1" },
  { "27008 33920 26240 33664", "105,132,0 104,132,0 103,131,0 102,131,1" },
  { "25472 34176 26240 33664", "99,133,0 100,133,0 100,132,0 101,132,0 101,131,0 102,131,0 102,131,1" },
  { "25728 34176 26240 33664", "100,133,0 101,132,0 102,131,0 102,131,1" },
  { "25984 34176 26240 33664", "101,133,0 101,132,0 102,132,0 102,131,0 102,131,1" },
  { "26240 34176 26240 33664", "102,133,0 102,132,0 102,131,1" },
  { "26496 34176 26240 33664", "103,133,0 103,132,0 102,132,0 102,131,0 102,131,1" },
  { "26752 34176 26240 33664", "104,133,0 103,132,0 102,131,0 102,131,1" },
  { "27008 34176 26240 33664", "105,133,0 104,133,0 104,132,0 103,132,0 103,131,0 102,131,0 102,131,1" },
  { "25472 34432 26240 33664", "99,134,0 100,133,0 101,132,0 102,131,0 102,131,1" },
  { "25728 34432 26240 33664", "100,134,0 100,133,0 101,133,0 101,132,0 102,132,0 102,131,0 102,131,1" },
  { "25984 34432 26240 33664", "101,134,0 101,133,0 102,132,0 102,131,1" },
  { "26240 34432 26240 33664", "102,134,0 102,133,0 102,132,0 102,131,1" },
  { "26496 34432 26240 33664", "103,134,0 103,133,0 102,132,0 102,131,1" },
  { "26752 34432 26240 33664", "104,134,0 104,133,0 103,133,0 103,132,0 102,132,0 102,131,0 102,131,1" },
  { "27008 34432 26240 33664", "105,134,0 104,133,0 103,132,0 102,131,0 102,131,1" },
}
for _, g in ipairs(GOLDEN) do
  local ox, oy, tx, ty = g[1]:match("^(%d+) (%d+) (%d+) (%d+)$")
  ox, oy, tx, ty = tonumber(ox), tonumber(oy), tonumber(tx), tonumber(ty)
  local t = _G.cpf_simulate_shot_with_tanks(ox, oy, tx, ty, 1, 0, { { wx = tx, wy = ty, player_num = 0 } }, 255)
  local s = {}
  for i = 1, #t do s[#s + 1] = string.format("%d,%d,%d", t[i].mx, t[i].my, t[i].hit_type) end
  s = table.concat(s, " ")
  check(string.format("pill (%d,%d) -> (%d,%d) wu", math.floor(ox / 256), math.floor(oy / 256), tx, ty),
        s == g[2], s)
end
-- cpathfinder.lua's wrapper passes engine-exact (arg 9) from the knob, and
-- rounds the points; the plan relies on both.
do
  local seen
  local saved = _G.cpf_simulate_shot_with_tanks
  _G.cpf_simulate_shot_with_tanks = function(...) seen = { ... }; return {} end
  cpf.simulate_shot_with_tanks(100.4, 200.6, 300, 400, cpf.SHOT_PILL, 0, {}, 255)
  _G.cpf_simulate_shot_with_tanks = saved
  check("wrapper: exact flag true with SHOT_SIM_ENGINE_EXACT on, points rounded",
        seen and seen[9] == true and seen[1] == 100 and seen[2] == 201, seen and tostring(seen[9]))
  check("SHOT_SIM_ENGINE_EXACT default true", C.SHOT_SIM_ENGINE_EXACT == true)
  check("SHOT_PILL is the C BRAIN_SHOT_SHOOTER_PILL (1)", cpf.SHOT_PILL == 1, cpf.SHOT_PILL)
  check("SHOT_HIT_TANK is the C BRAIN_SHOT_HIT_TANK (1)", cpf.SHOT_HIT_TANK == 1, cpf.SHOT_HIT_TANK)
end

-- ── 2. geometry table ───────────────────────────────────────────────────
-- { dx, dy, kind, walls (build order), open with no walls, best open (park /
--   skip rows), park i, park j, covered, covered neighbours }
-- kind: full = the walls stop every shell; park = no full plan, walls +
-- park point; skip = no wall next to the pad stops any shell.
print("2. geometry table, pad (102,131), every offset -4..4")
local TABLE = {
  { -4, -4, "full", "101,130", 25, nil, nil, nil, nil, nil },
  { -3, -4, "full", "101,130", 25, nil, nil, nil, nil, nil },
  { -2, -4, "full", "102,130+101,130", 25, nil, nil, nil, nil, nil },
  { -1, -4, "full", "102,130", 25, nil, nil, nil, nil, nil },
  {  0, -4, "full", "102,130", 25, nil, nil, nil, nil, nil },
  {  1, -4, "full", "102,130", 25, nil, nil, nil, nil, nil },
  {  2, -4, "full", "102,130+103,130", 25, nil, nil, nil, nil, nil },
  {  3, -4, "full", "103,130", 25, nil, nil, nil, nil, nil },
  {  4, -4, "full", "103,130", 25, nil, nil, nil, nil, nil },
  { -4, -3, "full", "101,130", 25, nil, nil, nil, nil, nil },
  { -3, -3, "full", "101,130", 25, nil, nil, nil, nil, nil },
  { -2, -3, "full", "101,130", 25, nil, nil, nil, nil, nil },
  { -1, -3, "full", "102,130+101,130", 25, nil, nil, nil, nil, nil },
  {  0, -3, "full", "102,130", 25, nil, nil, nil, nil, nil },
  {  1, -3, "full", "102,130+103,130", 25, nil, nil, nil, nil, nil },
  {  2, -3, "full", "103,130", 25, nil, nil, nil, nil, nil },
  {  3, -3, "full", "103,130", 25, nil, nil, nil, nil, nil },
  {  4, -3, "full", "103,130", 25, nil, nil, nil, nil, nil },
  { -4, -2, "full", "101,131+101,130", 25, nil, nil, nil, nil, nil },
  { -3, -2, "full", "101,130", 25, nil, nil, nil, nil, nil },
  { -2, -2, "full", "101,130", 25, nil, nil, nil, nil, nil },
  { -1, -2, "full", "101,130", 25, nil, nil, nil, nil, nil },
  {  0, -2, "full", "102,130", 25, nil, nil, nil, nil, nil },
  {  1, -2, "full", "103,130", 25, nil, nil, nil, nil, nil },
  {  2, -2, "full", "103,130", 25, nil, nil, nil, nil, nil },
  {  3, -2, "full", "103,130", 25, nil, nil, nil, nil, nil },
  {  4, -2, "full", "103,130+103,131", 25, nil, nil, nil, nil, nil },
  { -4, -1, "full", "101,131", 25, nil, nil, nil, nil, nil },
  { -3, -1, "full", "101,131+101,130", 25, nil, nil, nil, nil, nil },
  { -2, -1, "full", "101,130", 25, nil, nil, nil, nil, nil },
  { -1, -1, "park", "102,130", 25, 7, 3, 1, 9, 7 },
  {  0, -1, "skip", "", 25, 25, nil, nil, nil, nil },
  {  1, -1, "park", "102,130", 25, 7, 1, 1, 9, 7 },
  {  2, -1, "full", "103,130", 25, nil, nil, nil, nil, nil },
  {  3, -1, "full", "103,130+103,131", 25, nil, nil, nil, nil, nil },
  {  4, -1, "full", "103,131", 25, nil, nil, nil, nil, nil },
  { -4,  0, "full", "101,131", 25, nil, nil, nil, nil, nil },
  { -3,  0, "full", "101,131", 25, nil, nil, nil, nil, nil },
  { -2,  0, "full", "101,131", 25, nil, nil, nil, nil, nil },
  { -1,  0, "skip", "", 25, 25, nil, nil, nil, nil },
  {  1,  0, "skip", "", 25, 25, nil, nil, nil, nil },
  {  2,  0, "full", "103,131", 25, nil, nil, nil, nil, nil },
  {  3,  0, "full", "103,131", 25, nil, nil, nil, nil, nil },
  {  4,  0, "full", "103,131", 25, nil, nil, nil, nil, nil },
  { -4,  1, "full", "101,131", 25, nil, nil, nil, nil, nil },
  { -3,  1, "full", "101,132+101,131", 25, nil, nil, nil, nil, nil },
  { -2,  1, "full", "101,132", 25, nil, nil, nil, nil, nil },
  { -1,  1, "park", "102,132", 25, 7, 3, 3, 9, 7 },
  {  0,  1, "skip", "", 25, 25, nil, nil, nil, nil },
  {  1,  1, "park", "103,131", 25, 7, 3, 1, 9, 7 },
  {  2,  1, "full", "103,132", 25, nil, nil, nil, nil, nil },
  {  3,  1, "full", "103,131+103,132", 25, nil, nil, nil, nil, nil },
  {  4,  1, "full", "103,131", 25, nil, nil, nil, nil, nil },
  { -4,  2, "full", "101,132+101,131", 25, nil, nil, nil, nil, nil },
  { -3,  2, "full", "101,132", 25, nil, nil, nil, nil, nil },
  { -2,  2, "full", "101,132", 25, nil, nil, nil, nil, nil },
  { -1,  2, "full", "101,132", 25, nil, nil, nil, nil, nil },
  {  0,  2, "full", "102,132", 25, nil, nil, nil, nil, nil },
  {  1,  2, "full", "103,132", 25, nil, nil, nil, nil, nil },
  {  2,  2, "full", "103,132", 25, nil, nil, nil, nil, nil },
  {  3,  2, "full", "103,132", 25, nil, nil, nil, nil, nil },
  {  4,  2, "full", "103,131+103,132", 25, nil, nil, nil, nil, nil },
  { -4,  3, "full", "101,132", 25, nil, nil, nil, nil, nil },
  { -3,  3, "full", "101,132", 25, nil, nil, nil, nil, nil },
  { -2,  3, "full", "101,132", 25, nil, nil, nil, nil, nil },
  { -1,  3, "full", "102,132+101,132", 25, nil, nil, nil, nil, nil },
  {  0,  3, "full", "102,132", 25, nil, nil, nil, nil, nil },
  {  1,  3, "full", "103,132+102,132", 25, nil, nil, nil, nil, nil },
  {  2,  3, "full", "103,132", 25, nil, nil, nil, nil, nil },
  {  3,  3, "full", "103,132", 25, nil, nil, nil, nil, nil },
  {  4,  3, "full", "103,132", 25, nil, nil, nil, nil, nil },
  { -4,  4, "full", "101,132", 25, nil, nil, nil, nil, nil },
  { -3,  4, "full", "101,132", 25, nil, nil, nil, nil, nil },
  { -2,  4, "full", "102,132+101,132", 25, nil, nil, nil, nil, nil },
  { -1,  4, "full", "102,132", 25, nil, nil, nil, nil, nil },
  {  0,  4, "full", "102,132", 25, nil, nil, nil, nil, nil },
  {  1,  4, "full", "102,132", 25, nil, nil, nil, nil, nil },
  {  2,  4, "full", "103,132+102,132", 25, nil, nil, nil, nil, nil },
  {  3,  4, "full", "103,132", 25, nil, nil, nil, nil, nil },
  {  4,  4, "full", "103,132", 25, nil, nil, nil, nil, nil },
}
local function wmask(walls, bmx, bmy)
  local m = 0
  for _, q in ipairs(walls or {}) do
    for d = 1, 8 do
      if q.mx == bmx + DX8[d] and q.my == bmy + DY8[d] then m = bit.bor(m, bit.lshift(1, d - 1)) end
    end
  end
  return m
end
local function shift_walls(s, ox, oy)
  if s == "" then return "" end
  local t = {}
  for x, y in s:gmatch("(%d+),(%d+)") do t[#t + 1] = (tonumber(x) + ox) .. "," .. (tonumber(y) + oy) end
  return table.concat(t, "+")
end
-- One row through the planner on pad (bmx,bmy). Returns nil when it matches
-- the row, else a reason.
local function row_mismatch(r, bmx, bmy)
  reset()
  local dx, dy, kind, ws = r[1], r[2], r[3], r[4]
  local walls, pk, st = plan(bmx + dx, bmy + dy, { bmx = bmx, bmy = bmy })
  local want = shift_walls(ws, bmx - BMX, bmy - BMY)
  if kind == "skip" then
    if walls ~= nil then return "skip: walls " .. wstr(walls) end
    if count_log(string.format("open=%d/25", r[6])) ~= 1 then return "skip: log " .. tostring(LOG[1]) end
    return nil
  end
  if wstr(walls) ~= want then return "walls " .. wstr(walls) .. " want " .. want end
  if kind == "full" then
    if pk ~= nil then return "full: park set" end
    local all = B.bsc_park_eval(st._bsc_masks, wmask(walls, bmx, bmy))
    if not (all and all.ncov == 25) then return "full: covered " .. tostring(all and all.ncov) end
    local none = B.bsc_park_eval(st._bsc_masks, 0)
    if (none and none.ncov or 0) ~= 25 - r[5] then return "full: open0" end
    return nil
  end
  if not pk then return "park: nil" end
  if pk.i ~= r[7] or pk.j ~= r[8] or pk.ncov ~= r[9] or pk.nb ~= r[10] then
    return "park " .. park_str(pk)
  end
  if pk.bmx ~= bmx or pk.bmy ~= bmy or pk.pmx ~= bmx + dx or pk.pmy ~= bmy + dy then return "park: pad/pill" end
  if pk.wx ~= math.floor((bmx + E + STEP * r[7]) * 256 + 0.5)
     or pk.wy ~= math.floor((bmy + E + STEP * r[8]) * 256 + 0.5) then return "park: wu" end
  return nil
end
for _, r in ipairs(TABLE) do
  local name = string.format("(%2d,%2d) pill (%d,%d): ", r[1], r[2], BMX + r[1], BMY + r[2])
  local why = row_mismatch(r, BMX, BMY)
  if r[3] == "full" then
    check(name .. "full, walls " .. r[4] .. ", covers 25/25", why == nil, why)
  elseif r[3] == "park" then
    check(name .. string.format("park, wall %s, grid (%d,%d) covered %d nbrs %d", r[4], r[7], r[8], r[9], r[10]),
          why == nil, why)
  else
    if HAS_PRINT2 then
      check(name .. "skip, open " .. r[6] .. "/25", why == nil, why)
    end
  end
end
-- The four diagonal neighbours, side by side: no two are mirror images.
do
  local d = {}
  for _, r in ipairs(TABLE) do
    if math.abs(r[1]) == 1 and math.abs(r[2]) == 1 then d[r[1] .. "," .. r[2]] = r end
  end
  check("diagonal neighbours: four plans, each its own (no symmetry)",
        d["-1,-1"][4] == "102,130" and d["1,-1"][4] == "102,130" and d["-1,1"][4] == "102,132" and d["1,1"][4] == "103,131"
        and d["-1,-1"][7] == 3 and d["1,-1"][7] == 1 and d["-1,1"][7] == 3 and d["1,1"][7] == 3
        and d["-1,-1"][8] == 1 and d["1,-1"][8] == 1 and d["-1,1"][8] == 3 and d["1,1"][8] == 1)
end
do
  local n = { full = 0, park = 0, skip = 0, two = 0 }
  for _, r in ipairs(TABLE) do
    n[r[3]] = n[r[3]] + 1
    if r[4]:find("+", 1, true) then n.two = n.two + 1 end
  end
  check("table: 80 rows = 72 full (16 with two walls) + 4 park + 4 skip",
        #TABLE == 80 and n.full == 72 and n.park == 4 and n.skip == 4 and n.two == 16,
        string.format("%d %d %d %d %d", #TABLE, n.full, n.park, n.skip, n.two))
end

-- ── 3. other pads ───────────────────────────────────────────────────────
print("3. the same table on another pad and at the map edges")
local function pad_rows(bmx, bmy, keep)
  local bad, n = {}, 0
  for _, r in ipairs(TABLE) do
    if keep(r[1], r[2]) then
      n = n + 1
      local why = row_mismatch(r, bmx, bmy)
      if why then bad[#bad + 1] = string.format("(%d,%d) %s", r[1], r[2], why) end
    end
  end
  return n, bad
end
for _, p in ipairs({
  { "pad (40,200), all 80 rows", 40, 200, function() return true end, 80 },
  { "west edge pad (0,131), pills east (dx>=0)", 0, 131, function(dx) return dx >= 0 end, 44 },
  { "east edge pad (255,131), pills west (dx<=0)", 255, 131, function(dx) return dx <= 0 end, 44 },
  { "north edge pad (102,0), pills south (dy>=0)", 102, 0, function(_, dy) return dy >= 0 end, 44 },
  { "south edge pad (102,255), pills north (dy<=0)", 102, 255, function(_, dy) return dy <= 0 end, 44 },
}) do
  local n, bad = pad_rows(p[2], p[3], p[4])
  if HAS_PRINT2 then
    check(p[1] .. ": " .. n .. " rows as the table", n == p[5] and #bad == 0, table.concat(bad, "; "))
  end
end
-- At an edge with the in-map squares blocked, no wall goes off the map.
do
  reset()
  for d = 1, 8 do
    local x, y = 0 + DX8[d], 131 + DY8[d]
    if x >= 0 then TER[y * 256 + x] = C.T_DEEPSEA end
  end
  local walls, pk = plan(1, 132, { bmx = 0, bmy = 131 })
  check("west edge, every in-map square deep sea, pill (1,132): no plan (no square x=-1)",
        walls == nil and pk == nil, wstr(walls))
  reset()
  TER[131 * 256 + 1] = C.T_RIVER   -- E of pad (0,131)
  walls, pk = plan(1, 132, { bmx = 0, bmy = 131 })
  local off = false
  for _, q in ipairs(walls or {}) do if q.mx < 0 then off = true end end
  check("west edge, E square river, pill (1,132): walls in the map only", not off, wstr(walls))
  check("  ... and the plan is park wall (0,132) grid (1,3) (as interior (1,1) with E blocked)",
        wstr(walls) == "0,132" and pk and pk.i == 1 and pk.j == 3 and pk.ncov == 9, wstr(walls) .. " " .. park_str(pk))
end

-- ── 4. base_shield_pick: old rule or close plan ─────────────────────────
-- The old rule (goals.lua "Base shield"): calm from BASE_SHIELD_MIN_DIST (3),
-- firing from 4; the wall on the pad side facing the pill. Else the close
-- plan: its first wall, the list, and the park point.
print("4. base_shield_pick per offset, calm (anger 0) and firing (anger 1)")
local function old_wall(dx, dy)
  if math.abs(dx) >= math.abs(dy) then return (BMX + (dx > 0 and 1 or -1)) .. "," .. BMY end
  return BMX .. "," .. (BMY + (dy > 0 and 1 or -1))
end
local old_open = {}
for _, r in ipairs(TABLE) do
  local dx, dy = r[1], r[2]
  local dist = math.abs(dx) + math.abs(dy)
  local bad = {}
  for _, anger in ipairs({ 0, 1.0 }) do
    reset()
    local st, w = mk(BMX + dx, BMY + dy, { anger = anger })
    local pill, pdist, wx, wy, walls, park = B.base_shield_pick(st, BMX, BMY, w)
    local old = (anger == 0 and dist >= 3) or (anger > 0.3 and dist >= 4)
    local got = pill and ((wx and (wx .. "," .. wy) or "nil") .. "|" .. wstr(walls) .. "|" .. (park and "park" or "-")) or "none"
    local want
    if old then want = old_wall(dx, dy) .. "|nil|-"
    elseif r[3] == "skip" then want = "none"
    else
      local first = r[4]:match("^(%d+,%d+)")
      want = first .. "|" .. r[4] .. "|" .. (r[3] == "park" and "park" or "-")
    end
    if got ~= want then bad[#bad + 1] = string.format("anger %g: %s want %s", anger, got, want) end
    if pill and pdist ~= dist then bad[#bad + 1] = "dist " .. tostring(pdist) end
    -- How much of the pad the old rule's one wall covers (a finding).
    if old and anger == 0 then
      reset()
      local _, _, st2 = plan(BMX + dx, BMY + dy)
      local ox, oy = old_wall(dx, dy):match("(%d+),(%d+)")
      local pk = B.bsc_park_eval(st2._bsc_masks, wmask({ { mx = tonumber(ox), my = tonumber(oy) } }, BMX, BMY))
      local open = 25 - (pk and pk.ncov or 0)
      if open > 0 then old_open[#old_open + 1] = string.format("(%d,%d) wall %s open %d/25", dx, dy, old_wall(dx, dy), open) end
    end
  end
  check(string.format("pick (%2d,%2d) dist %d", dx, dy, dist), #bad == 0, table.concat(bad, "; "))
end
if #old_open > 0 then
  note(#old_open .. " pills on the OLD rule (calm 3+, firing 4+) get one facing wall that leaves pad points open:")
  for i = 1, #old_open, 4 do
    note("  " .. table.concat(old_open, "  ", i, math.min(i + 3, #old_open)))
  end
end
-- anger exactly 0.3 at dist 3: neither calm (< 0.3) nor firing (> 0.3).
do
  reset()
  local st, w = mk(99, 131, { anger = 0.3 })
  local pill = B.base_shield_pick(st, BMX, BMY, w)
  if not pill then note("anger exactly 0.30 at dist 3+ gets no shield (calm needs < 0.3, firing > 0.3); old rule, unchanged") end
end
-- Two pills: the nearer one wins, close plan or old rule.
do
  reset()
  local st, w = mk(100, 131, { anger = 1.0 })           -- dist 2, close plan W
  st.perc.pill_threats[2] = { pill = { mx = 102, my = 136, anger = 0, owner = "hostile", health = 15 },
                              id = 3, dist = 5, anger = 0 }
  local pill, pdist, wx, wy = B.base_shield_pick(st, BMX, BMY, w)
  check("two pills: the dist-2 close pill wins over a calm dist-5 pill",
        pill and pill.mx == 100 and pdist == 2 and wx == 101 and wy == 131, pill and pill.mx)
  reset()
  st, w = mk(102, 136, { anger = 0 })                    -- dist 5 calm, listed first
  st.perc.pill_threats[2] = { pill = { mx = 101, my = 131, anger = 1.0, owner = "hostile", health = 15 },
                              id = 3, dist = 1, anger = 1.0 }  -- touching: no plan
  pill, pdist, wx, wy = B.base_shield_pick(st, BMX, BMY, w)
  check("two pills: a touching pill with no plan leaves the dist-5 pill (wall (102,132))",
        pill and pill.my == 136 and wx == 102 and wy == 132, pill and (pill.mx .. "," .. pill.my))
end

-- ── 5. the Andrew case: pad (102,131), pill (101,132) ────────────────────
-- Grid rows j = 0..4 (north to south), points i = 0..4 (west to east),
-- point (i,j) at (102.15 + 0.175 i, 131.15 + 0.175 j); '#' = covered.
print("5. the Andrew case: which wall covers which part of the pad")
do
  reset()
  local _, _, st = plan(101, 132)
  local M = st._bsc_masks
  local function grid(w)
    local pk = B.bsc_park_eval(M, w)
    local rows = {}
    for j = 0, 4 do
      local s = ""
      for i = 0, 4 do s = s .. ((pk and bit.band(pk.cov, bit.lshift(1, j * 5 + i)) ~= 0) and "#" or ".") end
      rows[#rows + 1] = s
    end
    return table.concat(rows, " "), pk
  end
  local W, Sm = bit.lshift(1, 6), bit.lshift(1, 4)
  local g = grid(W)
  check("wall (101,131) alone: upper-left triangle  ####. ###.. ##... ..... .....",
        g == "####. ###.. ##... ..... .....", g)
  g = grid(Sm)
  check("wall (102,132) alone: lower-right triangle ..... ....# ...## ..### ..###",
        g == "..... ....# ...## ..### ..###", g)
  local pk
  g, pk = grid(bit.bor(W, Sm))
  check("both walls: 18 covered, open = the band ####. ###.# ##.## ..### ..###",
        g == "####. ###.# ##.## ..### ..###" and pk.ncov == 18, g)
  local band_open, off_band = true, {}
  for j = 0, 4 do
    for i = 0, 4 do
      local covered = bit.band(pk.cov, bit.lshift(1, j * 5 + i)) ~= 0
      local s = (BMX + E + STEP * i) + (BMY + E + STEP * j)
      if math.abs(s - 234) < 1e-9 and covered then band_open = false end
      if not covered and math.abs(s - 234) > 1e-9 then off_band[#off_band + 1] = string.format("(%d,%d) x+y=%.3f", i, j, s) end
    end
  end
  check("both walls: every point on x+y = 234.000 (5 points) stays open", band_open)
  check("both walls: the 2 other open points are next to the band, (0,3) 233.825 and (1,4) 234.175",
        table.concat(off_band, " ") == "(0,3) x+y=233.825 (1,4) x+y=234.175", table.concat(off_band, " "))
  local none = B.bsc_park_eval(M, 0)
  check("no wall: every shell hits (0 covered)", none == nil)
  local any_other = false
  for d = 1, 8 do
    if d ~= 5 and d ~= 7 and d ~= 6 then
      if B.bsc_park_eval(M, bit.lshift(1, d - 1)) then any_other = true end
    end
  end
  check("no other single square (N, NE, E, SE, NW) covers a point", not any_other)
end

-- ── 6. terrain next to the pad ──────────────────────────────────────────
-- Square names: N (102,130), NE (103,130), E (103,131), SE (103,132),
-- S (102,132), SW (101,132), W (101,131), NW (101,130).
print("6. terrain: cover already there, squares that cannot take a wall")
local DIR = { N = 1, NE = 2, E = 3, SE = 4, S = 5, SW = 6, W = 7, NW = 8 }
local function sq(name) local d = DIR[name]; return BMX + DX8[d], BMY + DY8[d] end
-- put(kind, square): terrain, or a base / pill on the square.
local function put(st, w, kind, name)
  local x, y = sq(name)
  local k = y * 256 + x
  if kind == "base" then
    local bb = { mx = x, my = y, owner = "neutral" }
    w.bases[40] = bb
    w.base_at[k] = { id = 40, base = bb }
  elseif kind == "pill" then
    PILLSQ[k] = { owner = "neutral", health = 15 }
  else
    TER[k] = C["T_" .. kind]
  end
end
-- scenario: pill offset, list of {kind, square}; returns walls, park, st.
local function scen(dx, dy, list, opts)
  reset()
  opts = opts or {}
  local st, w = mk(BMX + dx, BMY + dy, opts)
  for _, it in ipairs(list) do put(st, w, it[1], it[2]) end
  local walls, pk = B.base_shield_close_plan(st, w, { mx = BMX + dx, my = BMY + dy, anger = 1.0 },
                                             BMX, BMY, math.abs(dx) + math.abs(dy))
  return walls, pk, st
end
local function got(walls, pk)
  local s = wstr(walls)
  if pk then s = s .. string.format(" park (%d,%d) cov=%d nb=%d", pk.i, pk.j, pk.ncov, pk.nb) end
  return s
end
local BLOCK = { "RIVER", "DEEPSEA", "SWAMP", "PILLBOX", "base", "pill" }
for _, kind in ipairs(BLOCK) do
  local walls, pk = scen(-2, 0, { { kind, "W" } })
  check("(-2,0) W " .. kind .. ": no plan (skip)", walls == nil and pk == nil, got(walls, pk))
  if HAS_PRINT2 then
    check("  ... SKIP logged once with open=25/25", count_log("open=25/25") == 1, LOG[1])
  end
  walls, pk = scen(-1, 1, { { kind, "S" } })
  check("(-1,1) S " .. kind .. ": park, wall (101,131), grid (1,1) covered 9 nbrs 7",
        wstr(walls) == "101,131" and pk and pk.i == 1 and pk.j == 1 and pk.ncov == 9 and pk.nb == 7, got(walls, pk))
  walls, pk = scen(-1, 1, { { kind, "W" }, { kind, "S" } })
  check("(-1,1) W+S " .. kind .. ": skip", walls == nil and pk == nil, got(walls, pk))
  walls, pk = scen(-3, 1, { { kind, "SW" } })
  check("(-3,1) SW " .. kind .. ": park, wall (101,131), grid (2,2) covered 23 nbrs 8",
        wstr(walls) == "101,131" and pk and pk.i == 2 and pk.j == 2 and pk.ncov == 23 and pk.nb == 8, got(walls, pk))
  walls, pk = scen(-3, 1, { { kind, "W" } })
  check("(-3,1) W " .. kind .. ": park, wall (101,132), grid (3,3) covered 12 nbrs 7",
        wstr(walls) == "101,132" and pk and pk.i == 3 and pk.j == 3 and pk.ncov == 12 and pk.nb == 7, got(walls, pk))
end
for _, c in ipairs({
  { -2, 0, { "W", "NW", "SW" }, "skip" },
  { -1, 1, { "W", "S", "N", "E" }, "skip" },
  { 0, -2, { "N" }, "skip" },
  { 0, 2, { "S" }, "skip" },
  { 2, 0, { "E" }, "skip" },
  { 1, 1, { "E" }, "102,132", 1, 3, 9, 7 },
  { -1, -1, { "N" }, "101,131", 1, 3, 9, 7 },
  { 1, -1, { "N" }, "103,131", 3, 3, 9, 7 },
}) do
  local list = {}
  for _, n in ipairs(c[3]) do list[#list + 1] = { "DEEPSEA", n } end
  local walls, pk = scen(c[1], c[2], list)
  local name = string.format("(%d,%d) deep sea on %s: ", c[1], c[2], table.concat(c[3], "+"))
  if c[4] == "skip" then
    if HAS_PRINT2 then
      check(name .. "skip, open 25/25", walls == nil and pk == nil and count_log("open=25/25") == 1, got(walls, pk))
    end
  else
    check(name .. string.format("park, wall %s, grid (%d,%d) covered %d nbrs %d", c[4], c[5], c[6], c[7], c[8]),
          wstr(walls) == c[4] and pk and pk.i == c[5] and pk.j == c[6] and pk.ncov == c[7] and pk.nb == c[8],
          got(walls, pk))
  end
end
-- Cover already there: wall, half wall or forest counts; no new wall on it.
for _, kind in ipairs({ "BUILDING", "HALFBUILD", "FOREST" }) do
  local walls, pk = scen(-1, 1, { { kind, "S" } })
  check("(-1,1) S " .. kind .. ": park, no new wall, grid (3,3) covered 9 nbrs 7",
        walls and #walls == 0 and pk and pk.i == 3 and pk.j == 3 and pk.ncov == 9 and pk.nb == 7, got(walls, pk))
  walls, pk = scen(-1, 1, { { kind, "W" } })
  check("(-1,1) W " .. kind .. ": park, no new wall, grid (1,1) covered 9 nbrs 7",
        walls and #walls == 0 and pk and pk.i == 1 and pk.j == 1 and pk.ncov == 9, got(walls, pk))
  walls, pk = scen(-1, 1, { { kind, "W" }, { kind, "S" } })
  check("(-1,1) W+S " .. kind .. ": park, no new wall, grid (1,1) covered 18 nbrs 7",
        walls and #walls == 0 and pk and pk.i == 1 and pk.j == 1 and pk.ncov == 18 and pk.nb == 7, got(walls, pk))
  walls, pk = scen(-3, 1, { { kind, "SW" } })
  check("(-3,1) SW " .. kind .. ": one wall left, (101,131)", wstr(walls) == "101,131" and pk == nil, got(walls, pk))
  walls, pk = scen(-3, 1, { { kind, "W" } })
  check("(-3,1) W " .. kind .. ": one wall left, (101,132)", wstr(walls) == "101,132" and pk == nil, got(walls, pk))
  walls, pk = scen(-3, 1, { { kind, "W" }, { kind, "SW" } })
  check("(-3,1) W+SW " .. kind .. ": already shielded (nil, no SKIP)",
        walls == nil and pk == nil and count_log("SKIP") == 0, got(walls, pk))
  walls, pk = scen(-2, 0, { { kind, "W" } })
  check("(-2,0) W " .. kind .. ": already shielded", walls == nil and pk == nil and count_log("SKIP") == 0, got(walls, pk))
  walls, pk = scen(-2, 0, { { kind, "NW" } })
  check("(-2,0) NW " .. kind .. ": still wall (101,131) (NW cover does not help)",
        wstr(walls) == "101,131" and pk == nil, got(walls, pk))
end
-- Squares that do not change the plan for (-1,1): E and N.
for _, kind in ipairs({ "BUILDING", "DEEPSEA" }) do
  for _, n in ipairs({ "E", "N" }) do
    local walls, pk = scen(-1, 1, { { kind, n } })
    check("(-1,1) " .. n .. " " .. kind .. ": same plan, wall (102,132), grid (3,3)",
          wstr(walls) == "102,132" and pk and pk.i == 3 and pk.j == 3 and pk.ncov == 9, got(walls, pk))
  end
end
-- Terrain that takes a wall: road, crater, rubble, grass, boat.
for _, kind in ipairs({ "ROAD", "CRATER", "RUBBLE", "GRASS" }) do
  local walls, pk = scen(-2, 0, { { kind, "W" } })
  check("(-2,0) W " .. kind .. ": wall (101,131)", wstr(walls) == "101,131" and pk == nil, got(walls, pk))
end
do
  local walls = scen(-2, 0, { { "BOAT", "W" } })
  if wstr(walls) == "101,131" then
    note("a boat square (T_BOAT) next to the pad gets a planned wall: BAD_TERRAIN_FOR_WALL has no T_BOAT")
  end
end
-- The pill's own square is never a wall square, even when it is next to the pad.
do
  local walls, pk = scen(-1, 1, {})
  local on_pill = false
  for _, q in ipairs(walls or {}) do if q.mx == 101 and q.my == 132 then on_pill = true end end
  check("(-1,1): no wall on the pill square (101,132)", walls and not on_pill, got(walls, pk))
end
-- A base square next to the pad holds as T_ROAD on the brain map.
do
  local walls, pk = scen(-2, 0, { { "ROAD", "W" }, { "base", "W" } })
  check("(-2,0) W a base on a road square: skip (no wall on a base)", walls == nil and pk == nil, got(walls, pk))
end

-- ── 7. trees ────────────────────────────────────────────────────────────
-- base_shield_any_goal needs BASE_SHIELD_BUILD_COST (2) trees per planned wall.
print("7. trees for one wall, two walls, a park plan")
check("BASE_SHIELD_BUILD_COST is 2", C.BASE_SHIELD_BUILD_COST == 2, C.BASE_SHIELD_BUILD_COST)
-- A two-wall plan needs a pill 4+ away (section 2), and base_shield_pick
-- gives a pill 4+ away to the old one-wall rule. So the two-wall cases
-- below set BASE_SHIELD_MIN_DIST = 99 (opts.two): every pill then goes to
-- the close plan.
local function arm(dx, dy, opts, prep)
  reset()
  opts = opts or {}
  if opts.anger == nil then opts.anger = 1.0 end
  if opts.two then C.BASE_SHIELD_MIN_DIST = 99 end
  local st, w, inf, goal = mk(BMX + dx, BMY + dy, opts)
  if prep then prep(st, w, inf, goal) end
  B.set_mode(st, w, inf, goal)
  return st, w, inf, goal
end
for _, c in ipairs({
  -- dx, dy, trees, armed?, wall, park?
  { -2, 0, 0, false }, { -2, 0, 1, false }, { -2, 0, 2, true, "101,131", false },
  { -3, 1, 2, false, two = true }, { -3, 1, 3, false, two = true },
  { -3, 1, 4, true, "101,132", false, two = true }, { -3, 1, 9, true, "101,132", false, two = true },
  { -3, 1, 9, true, "101,131", false }, -- old rule (MIN_DIST 3): one wall W
  { -1, 1, 0, false }, { -1, 1, 1, false }, { -1, 1, 2, true, "102,132", true },
  { 1, 1, 1, false }, { 1, 1, 2, true, "103,131", true },
  { 1, -1, 2, true, "102,130", true }, { -1, -1, 2, true, "102,130", true },
  { 0, 3, 1, false }, { 0, 3, 2, true, "102,132", false },
}) do
  local st, _, _, goal = arm(c[1], c[2], { trees = c[3], two = c.two })
  local b = st.builder
  local name = string.format("(%d,%d) trees %d%s: ", c[1], c[2], c[3], c.two and " (MIN_DIST 99)" or "")
  if c[4] then
    check(name .. "shield, wall " .. c[5] .. (c[6] and ", park point set" or ""),
          b.mode == "base_shield" and wt(b) == c[5] and (goal._bsc_park ~= nil) == c[6]
          and goal.shield_wall_mx == b.wall_target.mx and goal._bsa == true,
          b.mode .. " " .. wt(b))
  else
    check(name .. "no shield, no park point", b.mode ~= "base_shield" and goal._bsc_park == nil
          and goal.shield_wall_mx == nil, b.mode)
  end
end
-- Two walls: the first is up (half wall), the second needs only 2 trees.
do
  local st, _, _, goal = arm(-3, 1, { trees = 2, two = true }, function() TER[132 * 256 + 101] = C.T_HALFBUILD end)
  check("(-3,1) first wall (101,132) half built, trees 2: shield, wall (101,131)",
        st.builder.mode == "base_shield" and wall_is(st.builder, 101, 131) and goal._bsc_park == nil, wt(st.builder))
  st, _, _, goal = arm(-3, 1, { trees = 1, two = true }, function() TER[132 * 256 + 101] = C.T_HALFBUILD end)
  check("  ... trees 1: no shield", st.builder.mode ~= "base_shield", st.builder.mode)
  st, _, _, goal = arm(-3, 1, { trees = 0, two = true }, function()
    TER[132 * 256 + 101] = C.T_BUILDING; TER[131 * 256 + 101] = C.T_HALFBUILD end)
  check("(-3,1) both walls up, trees 0: no shield, no park (pad covered)",
        st.builder.mode ~= "base_shield" and goal._bsc_park == nil, st.builder.mode)
end
-- Park plan, wall up: the park point needs no trees.
for _, tr in ipairs({ 0, 1, 5 }) do
  local st, _, _, goal = arm(-1, 1, { trees = tr }, function() TER[132 * 256 + 102] = C.T_BUILDING end)
  local P = goal._bsc_park
  check(string.format("(-1,1) wall (102,132) up, trees %d: park point (3,3), no build", tr),
        st.builder.mode ~= "base_shield" and P and P.i == 3 and P.j == 3 and goal._bsa == nil, st.builder.mode)
end
-- PARK knob off: the old early return (trees < 2) and no park point.
do
  local st, _, _, goal = arm(-2, 0, { trees = 1 }, function() C.BASE_SHIELD_CLOSE_PARK = false end)
  check("PARK off, (-2,0) trees 1: no shield", st.builder.mode ~= "base_shield" and goal._bsc_park == nil)
  st, _, _, goal = arm(-2, 0, { trees = 2 }, function() C.BASE_SHIELD_CLOSE_PARK = false end)
  check("PARK off, (-2,0) trees 2: shield (101,131)", wall_is(st.builder, 101, 131))
  st, _, _, goal = arm(-1, 1, { trees = 8 }, function() C.BASE_SHIELD_CLOSE_PARK = false end)
  if HAS_PRINT2 then
    check("PARK off, (-1,1) trees 8: no shield (skip), no park",
          st.builder.mode ~= "base_shield" and goal._bsc_park == nil and count_log("open=7/25") == 1, st.builder.mode)
  end
end

-- ── 8. a way off the pad ────────────────────────────────────────────────
-- base_shield_exit_ok: an E/W/N/S square of the pad, not a planned wall,
-- that a tank can drive on.
print("8. base_shield_exit_ok with one and two walls")
do
  -- (-3,1): walls SW (101,132) then W (101,131). E, N, S deep sea: the only
  -- way off is W, the second wall.
  local st = arm(-3, 1, { trees = 8, two = true }, function()
    TER[131 * 256 + 103] = C.T_DEEPSEA; TER[130 * 256 + 102] = C.T_DEEPSEA; TER[132 * 256 + 102] = C.T_DEEPSEA end)
  check("(-3,1) E+N+S deep sea: no shield (W is the 2nd wall, no way off)", st.builder.mode ~= "base_shield", wt(st.builder))
  st = arm(-3, 1, { trees = 8, two = true }, function()
    TER[131 * 256 + 103] = C.T_DEEPSEA; TER[130 * 256 + 102] = C.T_DEEPSEA end)
  check("(-3,1) E+N deep sea, S grass: shield (101,132)", wall_is(st.builder, 101, 132), wt(st.builder))
  -- (-4,-2) = walls W (101,131) + NW (101,130): NW is not a way off.
  st = arm(-4, -2, { trees = 8, two = true }, function()
    TER[131 * 256 + 103] = C.T_DEEPSEA; TER[130 * 256 + 102] = C.T_DEEPSEA; TER[132 * 256 + 102] = C.T_DEEPSEA end)
  check("(-4,-2) (MIN_DIST 99) E+N+S deep sea: no shield", st.builder.mode ~= "base_shield", wt(st.builder))
  st = arm(-4, -2, { trees = 8, two = true }, function()
    TER[131 * 256 + 103] = C.T_DEEPSEA; TER[130 * 256 + 102] = C.T_DEEPSEA end)
  check("(-4,-2) (MIN_DIST 99) E+N deep sea, S grass: shield (101,131), close plan",
        wall_is(st.builder, 101, 131) and st.builder.close_shield == true, wt(st.builder))
  st = arm(-4, -2, { trees = 8 }, function()
    TER[131 * 256 + 103] = C.T_DEEPSEA; TER[130 * 256 + 102] = C.T_DEEPSEA end)
  check("(-4,-2) old rule (dist 6), E+N deep sea: shield W (101,131), no close plan",
        wall_is(st.builder, 101, 131) and st.builder.close_shield == nil, wt(st.builder))
  local _, w = mk(100, 131)
  reset()
  check("exit_ok: open pad, one wall W: true", B.base_shield_exit_ok(w, BMX, BMY, 101, 131) == true)
  TER[131 * 256 + 103] = C.T_DEEPSEA; TER[130 * 256 + 102] = C.T_DEEPSEA; TER[132 * 256 + 102] = C.T_DEEPSEA
  check("exit_ok: E+N+S deep sea, wall W: false", B.base_shield_exit_ok(w, BMX, BMY, 101, 131) == false)
  check("exit_ok: same, wall SW only: true (W open)", B.base_shield_exit_ok(w, BMX, BMY, 101, 132) == true)
  check("exit_ok: same, walls SW + W: false", B.base_shield_exit_ok(w, BMX, BMY, 101, 132, 101, 131) == false)
  TER[132 * 256 + 102] = C.T_RIVER
  check("exit_ok: S river (a boat can leave): true", B.base_shield_exit_ok(w, BMX, BMY, 101, 131) == true)
  TER[132 * 256 + 102] = C.T_GRASS
  PILLSQ[132 * 256 + 102] = { owner = "hostile", health = 15 }
  check("exit_ok: S grass with a pill on it: false", B.base_shield_exit_ok(w, BMX, BMY, 101, 131) == false)
  PILLSQ[132 * 256 + 102] = nil
  for _, t in ipairs({ "BUILDING", "HALFBUILD", "PILLBOX" }) do
    TER[132 * 256 + 102] = C["T_" .. t]
    check("exit_ok: S " .. t .. ": false", B.base_shield_exit_ok(w, BMX, BMY, 101, 131) == false)
  end
  for _, t in ipairs({ "ROAD", "FOREST", "SWAMP", "CRATER", "RUBBLE", "BOAT", "REFBASE" }) do
    TER[132 * 256 + 102] = C["T_" .. t]
    check("exit_ok: S " .. t .. ": true", B.base_shield_exit_ok(w, BMX, BMY, 101, 131) == true)
  end
  reset()
  TER[130 * 256 + 0] = C.T_DEEPSEA; TER[132 * 256 + 0] = C.T_DEEPSEA
  check("exit_ok: west edge pad (0,131), wall E (1,131), N+S deep sea: false (x=-1 is off the map)",
        B.base_shield_exit_ok(w, 0, 131, 1, 131) == false)
  check("exit_ok: no pad: false", B.base_shield_exit_ok(w, nil, nil, 1, 1) == false)
end

-- ── 9. certain death ────────────────────────────────────────────────────
print("9. the builder's certain-death guard still blocks the close-plan walls")
for _, c in ipairs({
  { -2, 0, 101, 131, "one wall" },
  { -3, 1, 101, 132, "two walls, first", two = true },
  { -1, 1, 102, 132, "park plan" },
  { 1, 1, 103, 131, "park plan (1,1)" },
}) do
  local st, w, inf = arm(c[1], c[2], { trees = 8, two = c.two })
  local cc = decide(st, w, inf)
  check(string.format("(%d,%d) %s: BUILD (%d,%d)", c[1], c[2], c[5], c[3], c[4]),
        cc and cc.action == BUILDMODE_BUILD and cc.x == c[3] and cc.y == c[4], fmt(cc))
  local saved = danger.lgm_certain_death
  local asked = 0
  danger.lgm_certain_death = function() asked = asked + 1; return { why = "shell_will_hit", src = "pill", eta = 3 } end
  cc = decide(st, w, inf)
  danger.lgm_certain_death = saved
  check(string.format("(%d,%d) %s: certain death, no BUILD there", c[1], c[2], c[5]),
        asked > 0 and not (cc and cc.action == BUILDMODE_BUILD and cc.x == c[3] and cc.y == c[4]), fmt(cc))
end
do
  -- Old rule (calm pill dist 3) with forest on the wall square: FARM first.
  local st, w, inf = arm(-3, 0, { trees = 8, anger = 0 }, function() TER[131 * 256 + 101] = C.T_FOREST end)
  local cc = decide(st, w, inf)
  check("old rule (99,131) calm, W forest: FARM (101,131) first",
        cc and cc.action == BUILDMODE_FARM and cc.x == 101 and cc.y == 131, fmt(cc))
  local saved = danger.lgm_certain_death
  danger.lgm_certain_death = function() return { why = "shell_will_hit", src = "pill", eta = 3 } end
  cc = decide(st, w, inf)
  danger.lgm_certain_death = saved
  check("  ... certain death: no FARM", not (cc and cc.action == BUILDMODE_FARM), fmt(cc))
end
do
  -- The builder out of the tank: no new BUILD.
  local st, w, inf = arm(-2, 0, { trees = 8 })
  inf.man_status = C.LGM_MOVING
  inf.man_x, inf.man_y = 101 * 256 + 128, 131 * 256 + 128
  local cc = decide(st, w, inf)
  check("builder out: no BUILD", not (cc and cc.action == BUILDMODE_BUILD), fmt(cc))
end

-- ── 10. plan cache and logs ─────────────────────────────────────────────
print("10. plan cache per pill + pad, logs once")
do
  local st, w, inf, goal = arm(-2, 0, { trees = 8 })
  local n = SIM_CALLS
  for _ = 1, 5 do B.set_mode(st, w, inf, goal) end
  check("same pill + pad, 5 more ticks: 0 new shell walks", SIM_CALLS == n, SIM_CALLS - n)
  if HAS_PRINT2 then
    check("BASE_SHIELD_CLOSE logged once in 6 ticks", count_log("^BASE_SHIELD_CLOSE t=") == 1, count_log("^BASE_SHIELD_CLOSE t="))
    check("BASE_SHIELD_ANY_GOAL logged once in 6 ticks", count_log("^BASE_SHIELD_ANY_GOAL") == 1, count_log("^BASE_SHIELD_ANY_GOAL"))
  end
  local key1 = st._bsc_masks.key
  check("cache key = ((pill y*256 + pill x)*256 + pad y)*256 + pad x",
        key1 == ((131 * 256 + 100) * 256 + 131) * 256 + 102, key1)
  -- Another pill: 25 new walks.
  st.perc.pill_threats[1].pill = { mx = 99, my = 132, anger = 1.0, owner = "hostile", health = 15 }
  st.perc.pill_threats[1].dist = 4
  st.perc.pill_threats[1].dist = 3
  n = SIM_CALLS
  B.base_shield_close_plan(st, w, { mx = 100, my = 132, anger = 1 }, BMX, BMY, 3)
  check("another pill (100,132): 25 new shell walks", SIM_CALLS - n == 25, SIM_CALLS - n)
  n = SIM_CALLS
  B.base_shield_close_plan(st, w, { mx = 100, my = 132, anger = 1 }, BMX, BMY, 3)
  check("  ... again: 0", SIM_CALLS == n, SIM_CALLS - n)
  n = SIM_CALLS
  B.base_shield_close_plan(st, w, { mx = 100, my = 132, anger = 1 }, 40, 200, 3)
  check("same pill, another pad (40,200): 25 new shell walks", SIM_CALLS - n == 25, SIM_CALLS - n)
  n = SIM_CALLS
  B.base_shield_close_plan(st, w, { mx = 100, my = 131, anger = 1 }, BMX, BMY, 2)
  check("back to the first pill + pad: 25 walks again (one cache slot)", SIM_CALLS - n == 25, SIM_CALLS - n)
  -- Terrain changes do not need new walks: the masks hold only the shells.
  n = SIM_CALLS
  TER[131 * 256 + 101] = C.T_HALFBUILD
  local walls = B.base_shield_close_plan(st, w, { mx = 100, my = 131, anger = 1 }, BMX, BMY, 2)
  check("wall goes up on the cached key: 0 new walks, plan now nil (shielded)", SIM_CALLS == n and walls == nil, wstr(walls))
end
do
  -- SKIP: once per key; a second key logs; the first key logs again after it.
  reset()
  local st, w = mk(101, 131)
  for _ = 1, 3 do B.base_shield_close_plan(st, w, { mx = 101, my = 130 + 1, anger = 1 }, BMX, BMY, 1) end
  local W1 = count_log("pill=%(101,131%)")
  if HAS_PRINT2 then
    check("SKIP (-1,0): 3 calls, 1 line", W1 == 1, W1)
  end
  for _ = 1, 3 do B.base_shield_close_plan(st, w, { mx = 103, my = 131, anger = 1 }, BMX, BMY, 1) end
  if HAS_PRINT2 then
    check("SKIP (1,0): its own line", count_log("pill=%(103,131%)") == 1)
  end
  B.base_shield_close_plan(st, w, { mx = 101, my = 131, anger = 1 }, BMX, BMY, 1)
  if HAS_PRINT2 then
    check("SKIP back to (-1,0): logged again (one key slot)", count_log("pill=%(101,131%)") == 2, count_log("pill=%(101,131%)"))
    check("SKIP line text", count_log("^BASE_SHIELD_CLOSE_SKIP t=2197 pad=%(102,131%) pill=%(103,131%) dist=1 anger=1.00 open=25/25 %(no wall next to the pad stops every shell%)$") == 1, LOG[2])
  end
end
do
  -- PARK log: once per pad, pill, walls and park point.
  local st, w, inf, goal = arm(-1, 1, { trees = 8 })
  for _ = 1, 4 do B.set_mode(st, w, inf, goal) end
  if HAS_PRINT2 then
    check("PARK logged once in 5 ticks",
          count_log("^BASE_SHIELD_CLOSE_PARK t=2197 pad=%(102,131%) pill=%(101,132%) walls=%(102,132%) park=%(102%.675,131%.675%) grid=%(3,3%) covered=9/25 nbrs=7$") == 1,
          count_log("BASE_SHIELD_CLOSE_PARK"))
  end
  TER[132 * 256 + 102] = C.T_HALFBUILD
  B.set_mode(st, w, inf, goal)
  if HAS_PRINT2 then
    check("wall up: same walls + point, still one PARK line", count_log("^BASE_SHIELD_CLOSE_PARK") == 1, count_log("^BASE_SHIELD_CLOSE_PARK"))
  end
  TER[131 * 256 + 101] = C.T_BUILDING
  B.set_mode(st, w, inf, goal)
  if HAS_PRINT2 then
    check("W wall added: new walls + point (1,1), a 2nd PARK line",
          count_log("^BASE_SHIELD_CLOSE_PARK") == 2 and count_log("walls=%(102,132%)%+%(101,131%) park=%(102%.325,131%.325%) grid=%(1,1%) covered=18/25") == 1,
          LOG[#LOG])
  end
end

-- ── 11. steering: the park point ────────────────────────────────────────
-- steering.refuel_park_target. The normal pad park (U.refuel_pad_park) is
-- stubbed: a "partial, safe" result with park point NORMAL_WX, NORMAL_WY.
print("11. steering park point")
local NORMAL_WX, NORMAL_WY = 11111, 22222
local saved_rpp, saved_rpc = U.refuel_pad_park, U.refuel_park_clear
U.refuel_pad_park = function(_, mx, my)
  return { cls = "partial", safe = true, wx = NORMAL_WX, wy = NORMAL_WY,
           tx = mx + 0.2, ty = my + 0.2, margin = 0.5, n = 0, pmx = {}, pmy = {} }
end
U.refuel_park_clear = function() return false end
local function pt(i, j, bmx, bmy)
  bmx, bmy = bmx or BMX, bmy or BMY
  return math.floor((bmx + E + STEP * i) * 256 + 0.5), math.floor((bmy + E + STEP * j) * 256 + 0.5)
end
-- Each park row: from the centre the tank drives to the point; there it
-- brakes; then on every grid point it brakes when covered, aims when open.
for _, r in ipairs(TABLE) do
  if r[3] == "park" then
    local st, w, inf, goal = arm(r[1], r[2], { trees = 8 })
    local P = goal._bsc_park
    local name = string.format("(%d,%d) park (%d,%d): ", r[1], r[2], r[7], r[8])
    check(name .. "park point set by set_mode", P and P.i == r[7] and P.j == r[8], P and park_str(P))
    if P then
      inf.tankx, inf.tanky = pt(2, 2)
      goal._bsc_arrived = nil
      local px, py = S.refuel_park_target(st, w, inf, goal)
      local centre_cov = bit.band(P.cov, bit.lshift(1, 12)) ~= 0
      check(name .. "from the centre: drive to the point", px == P.wx and py == P.wy and not centre_cov, px)
      inf.tankx, inf.tanky = pt(r[7], r[8])
      px = S.refuel_park_target(st, w, inf, goal)
      check(name .. "on the point: brake, arrived", px == nil and goal._bsc_arrived == true, px)
      local bad = {}
      for j = 0, 4 do
        for i = 0, 4 do
          goal._bsc_arrived = true
          inf.tankx, inf.tanky = pt(i, j)
          px = S.refuel_park_target(st, w, inf, goal)
          local covered = bit.band(P.cov, bit.lshift(1, j * 5 + i)) ~= 0
          if covered and px ~= nil then bad[#bad + 1] = i .. "," .. j .. " aims" end
          if not covered and (px ~= P.wx or goal._bsc_arrived ~= nil) then bad[#bad + 1] = i .. "," .. j .. " brakes" end
        end
      end
      check(name .. "arrived, coast on each of 25 points: brake on covered, aim on open", #bad == 0, table.concat(bad, " "))
      bad = {}
      for j = 0, 4 do
        for i = 0, 4 do
          goal._bsc_arrived = nil
          inf.tankx, inf.tanky = pt(i, j)
          px = S.refuel_park_target(st, w, inf, goal)
          local at = (i == P.i and j == P.j)
          if at ~= (px == nil) then bad[#bad + 1] = i .. "," .. j end
        end
      end
      check(name .. "not arrived: brake only on the park point itself", #bad == 0, table.concat(bad, " "))
    end
  end
end
do
  -- Nearest point: the point boundaries are half a step (0.0875 tile) away.
  local st, w, inf, goal = arm(-1, 1, { trees = 8 })
  local P = goal._bsc_park
  goal._bsc_arrived = nil
  -- The (3,3)/(4,3) line is x = 102 + 0.15 + 3.5 * 0.175 = 102.7625 (26307.2 wu).
  inf.tanky = select(2, pt(3, 3))
  inf.tankx = 26307
  check("x 26307 wu (102.7617): still (3,3), brake", S.refuel_park_target(st, w, inf, goal) == nil)
  goal._bsc_arrived = nil
  inf.tankx = 26308
  check("x 26308 wu (102.7656): (4,3), drive", S.refuel_park_target(st, w, inf, goal) == P.wx)
  goal._bsc_arrived = nil
  inf.tankx, inf.tanky = (BMX + 3) * 256, (BMY + 3) * 256      -- off the pad, south-east
  check("tank off the grid (clamped to (4,4)): drive", S.refuel_park_target(st, w, inf, goal) == P.wx)
end
do
  -- One-tick lag: steering reads goal._bsc_park that set_mode wrote. Before
  -- the first set_mode on the pad, steering uses the normal park.
  reset()
  local st, w, inf, goal = mk(101, 132, { trees = 8, anger = 1.0 })
  inf.tankx, inf.tanky = pt(2, 2)
  local px = S.refuel_park_target(st, w, inf, goal)
  check("lag: before set_mode, the normal park point", px == NORMAL_WX, px)
  B.set_mode(st, w, inf, goal)
  px = S.refuel_park_target(st, w, inf, goal)
  check("lag: after set_mode, the shield park point", goal._bsc_park and px == goal._bsc_park.wx, px)
  -- Goal pad not the plan pad (the tank sits on another base).
  local P = goal._bsc_park
  goal.mx, goal.my = 110, 120
  px = S.refuel_park_target(st, w, inf, goal)
  check("goal pad (110,120) is not the plan pad: the normal park", px == NORMAL_WX, px)
  goal.mx, goal.my = BMX, BMY
  C.BASE_SHIELD_CLOSE_PARK = false
  goal._park_key = nil
  px = S.refuel_park_target(st, w, inf, goal)
  check("PARK knob off, _bsc_park left on the goal: the normal park", px == NORMAL_WX, px)
  C.BASE_SHIELD_CLOSE_PARK = true
  C.REFUEL_PAD_PARK = false
  px = S.refuel_park_target(st, w, inf, goal)
  check("REFUEL_PAD_PARK off: the shield park point still drives", px == P.wx, px)
  goal._bsc_park = nil
  px = S.refuel_park_target(st, w, inf, goal)
  check("REFUEL_PAD_PARK off, no shield park: nil (centre rule)", px == nil, px)
  C.REFUEL_PAD_PARK = REFUEL_PAD_PARK0
  -- Tank leaves the pad: set_mode drops the park point.
  inf.tankx, inf.tanky = 105 * 256 + 128, 131 * 256 + 128
  B.set_mode(st, w, inf, goal)
  check("tank off the pad: set_mode clears goal._bsc_park and the shield fields",
        goal._bsc_park == nil and goal._bsa == nil and goal.shield_wall_mx == nil)
  -- Goal kind changes: the park point goes.
  inf.tankx, inf.tanky = pt(2, 2)
  B.set_mode(st, w, inf, goal)
  check("back on the pad: park point again", goal._bsc_park ~= nil)
  goal.kind = "explore"
  B.set_mode(st, w, inf, goal)
  check("goal kind explore: park point cleared", goal._bsc_park == nil and goal._bsa == nil)
  goal.kind = "flee_to_base"
  B.set_mode(st, w, inf, goal)
  check("flee_to_base on its own pad: park point set", goal._bsc_park ~= nil and goal._bsc_park.i == 3)
end
for _, c in ipairs({ { -1, 1, "park plan" }, { -2, 0, "one wall" } }) do
  -- base_shield_pick and the park point run only from base_shield_any_goal,
  -- so CLOSE_PILL and CLOSE_PARK do nothing with ANY_GOAL off.
  local st, _, _, goal = arm(c[1], c[2], { trees = 8 }, function() C.BASE_SHIELD_ANY_GOAL = false end)
  check(string.format("ANY_GOAL off, (%d,%d) %s: no shield, no park point", c[1], c[2], c[3]),
        st.builder.mode ~= "base_shield" and goal._bsc_park == nil and goal._bsa == nil, st.builder.mode)
end
do
  -- Arrived on one plan, then the plan changes (a wall goes up): the arrived
  -- mark stays and the new cover decides.
  local st, w, inf, goal = arm(-1, 1, { trees = 8 })
  inf.tankx, inf.tanky = pt(3, 3)
  S.refuel_park_target(st, w, inf, goal)
  check("arrived on (3,3)", goal._bsc_arrived == true)
  TER[131 * 256 + 101] = C.T_BUILDING; TER[132 * 256 + 102] = C.T_BUILDING
  B.set_mode(st, w, inf, goal)
  local P = goal._bsc_park
  check("both corner walls up: new park point (1,1), 18 covered", P and P.i == 1 and P.j == 1 and P.ncov == 18, P and park_str(P))
  local px = S.refuel_park_target(st, w, inf, goal)
  check("still on (3,3), covered by the new plan, arrived: brake (no drive to (1,1))", px == nil, px)
  goal._bsc_arrived = nil
  px = S.refuel_park_target(st, w, inf, goal)
  check("same spot, not arrived: drive to (1,1)", P and px == P.wx, px)
end
U.refuel_pad_park, U.refuel_park_clear = saved_rpp, saved_rpc

-- ── 12. trees near the pad ──────────────────────────────────────────────
-- The tank sits on the pad with 0 or 1 trees, too few for the plan.
-- With BASE_SHIELD_SUSTAIN off (as at 8099a7f29) there is no base-shield
-- harvest: base_shield_any_goal returns
-- before it arms when trees < BASE_SHIELD_BUILD_COST * #walls, b.mode stays
-- "opportunistic", and the only harvest is decide()'s Priority 4
-- opportunistic farm. That farm takes the nearest forest (Manhattan from the
-- tank) in a box of FARM_REFUEL_RADIUS (4) when refuel_at_base sits still on
-- its own pad (send only when the forest is LGM_DEPLOY_DIST_REFUEL (5) or
-- less away), else in a box of FARM_OPPORTUNISTIC_RADIUS (2), send at
-- LGM_DEPLOY_DIST (3) or less.
print("12. trees near the pad (0 or 1 trees)")
check("FARM_REFUEL_RADIUS 4, LGM_DEPLOY_DIST_REFUEL 5", C.FARM_REFUEL_RADIUS == 4 and C.LGM_DEPLOY_DIST_REFUEL == 5)
check("FARM_OPPORTUNISTIC_RADIUS 2, LGM_DEPLOY_DIST 3", C.FARM_OPPORTUNISTIC_RADIUS == 2 and C.LGM_DEPLOY_DIST == 3)
local function farm_case(dx, dy, fdx, fdy, opts)
  opts = opts or {}
  local st, w, inf, goal = arm(dx, dy, { trees = opts.trees or 0, kind = opts.kind, speed = opts.speed, two = opts.two },
    function() TER[(BMY + fdy) * 256 + BMX + fdx] = C.T_FOREST end)
  local cc = decide(st, w, inf)
  return cc, st, w, inf, goal
end
-- Forest at each distance and side, refuel_at_base, speed 0, pill (-2,0).
-- The send distance is U.rdist: Manhattan with C.RANGE_EUCLID off (3rd
-- field), straight line with it on (4th field, nil = same as the 3rd).
-- (4,2) = 4.47 and (3,3) = 4.24 are inside 5 only in straight line.
local _range_euclid0 = C.RANGE_EUCLID
for _, eu in ipairs({ false, true }) do
C.RANGE_EUCLID = eu
local tag = eu and "[RANGE_EUCLID on] " or "[RANGE_EUCLID off] "
for _, f in ipairs({
  -- forest dx, dy, farm? (knob off), farm? (knob on, nil = same)
  { 2, 0, true }, { 0, -3, true }, { 4, 0, true }, { 0, 4, true }, { -4, 1, true }, { 3, 2, true },
  { 1, 4, true }, { -2, -3, true }, { 4, 2, false, true }, { 3, 3, false, true }, { -4, -4, false },
  { 5, 0, false }, { 0, -5, false }, { -6, 0, false },
}) do
  local want = f[3]
  if eu and f[4] ~= nil then want = f[4] end
  for _, tr in ipairs({ 0, 1 }) do
    local cc, st, _, _, goal = farm_case(-2, 0, f[1], f[2], { trees = tr })
    local fx, fy = BMX + f[1], BMY + f[2]
    local name = string.format("%srefuel, still, pill (-2,0), %d tree(s), forest (%d,%d) (%+d,%+d) mdist %d: ",
      tag, tr, fx, fy, f[1], f[2], math.abs(f[1]) + math.abs(f[2]))
    check(name .. "no shield yet", st.builder.mode ~= "base_shield" and goal._bsc_park == nil, st.builder.mode)
    if want then
      check(name .. "FARM there", cc and cc.action == BUILDMODE_FARM and cc.x == fx and cc.y == fy, fmt(cc))
    else
      check(name .. "no FARM (out of reach)", not (cc and cc.action == BUILDMODE_FARM), fmt(cc))
    end
  end
end
-- Moving, or flee_to_base: the small box (2) and send distance 3.
-- (2,2) = 2.83 is inside 3 only in straight line.
for _, f in ipairs({ { 2, 0, true }, { 0, 2, true }, { 2, 1, true }, { -1, -2, true }, { 2, 2, false, true }, { 3, 0, false } }) do
  local want = f[3]
  if eu and f[4] ~= nil then want = f[4] end
  local fx, fy = BMX + f[1], BMY + f[2]
  local cc = farm_case(-2, 0, f[1], f[2], { speed = 3 })
  check(string.format("%srefuel, speed 3, forest (%+d,%+d): %s", tag, f[1], f[2], want and "FARM" or "no FARM"),
        (cc ~= nil and cc.action == BUILDMODE_FARM and cc.x == fx and cc.y == fy) == want, fmt(cc))
  cc = farm_case(-2, 0, f[1], f[2], { kind = "flee_to_base" })
  check(string.format("%sflee_to_base, still, forest (%+d,%+d): %s", tag, f[1], f[2], want and "FARM" or "no FARM"),
        (cc ~= nil and cc.action == BUILDMODE_FARM and cc.x == fx and cc.y == fy) == want, fmt(cc))
end
end
C.RANGE_EUCLID = _range_euclid0
do
  -- Two forests: the nearer one (Manhattan) is cut first.
  local st, w, inf, goal = arm(-2, 0, { trees = 0 }, function()
    TER[(BMY - 3) * 256 + BMX] = C.T_FOREST; TER[BMY * 256 + BMX + 2] = C.T_FOREST end)
  local cc = decide(st, w, inf)
  check("forest (+0,-3) and (+2,+0): FARM the nearer (104,131)", cc and cc.x == 104 and cc.y == 131, fmt(cc))
end
-- The whole loop: farm, builder out, back with trees, BUILD, half wall,
-- park only. Pill (-1,1) (park plan, wall S (102,132)), forest (+3,-1).
do
  local FX, FY = BMX + 3, BMY - 1
  local st, w, inf, goal = arm(-1, 1, { trees = 0 }, function() TER[FY * 256 + FX] = C.T_FOREST end)
  check("loop 1: 0 trees, no shield, no park point", st.builder.mode ~= "base_shield" and goal._bsc_park == nil)
  local cc = decide(st, w, inf)
  check("loop 1: FARM the forest (105,130)", cc and cc.action == BUILDMODE_FARM and cc.x == FX and cc.y == FY, fmt(cc))
  -- builder out
  inf.man_status, inf.man_x, inf.man_y = C.LGM_MOVING, FX * 256 + 128, FY * 256 + 128
  B.set_mode(st, w, inf, goal)
  cc = decide(st, w, inf)
  check("loop 2: builder out: no new order, no park point yet", cc == nil and goal._bsc_park == nil, fmt(cc))
  -- back in the tank with trees, forest gone
  TER[FY * 256 + FX] = C.T_GRASS
  inf.man_status, inf.trees = C.LGM_INTANK, 2
  B.set_mode(st, w, inf, goal)
  check("loop 3: 2 trees: shield armed, wall (102,132), park point (3,3)",
        st.builder.mode == "base_shield" and wall_is(st.builder, 102, 132) and goal._bsc_park
        and goal._bsc_park.i == 3 and goal._bsc_park.j == 3)
  cc = decide(st, w, inf)
  check("loop 3: BUILD (102,132)", cc and cc.action == BUILDMODE_BUILD and cc.x == 102 and cc.y == 132, fmt(cc))
  -- The engine takes the trees when it sends the builder (tank.c).
  inf.trees, inf.man_status, inf.man_x, inf.man_y = 0, C.LGM_MOVING, 102 * 256 + 128, 132 * 256 + 128
  B.set_mode(st, w, inf, goal)
  local kept = goal._bsc_park ~= nil
  check("loop 4: builder out to build, 0 trees: shield not armed", st.builder.mode ~= "base_shield")
  if not kept then
    note("loop 4: while the builder walks out to build, trees are 0, so goal._bsc_park is dropped (builder.lua")
    note("  base_shield_any_goal: trees < BASE_SHIELD_BUILD_COST * #walls returns before it sets _bsc_park).")
    note("  steering goes back to the normal pad park until the half wall shows. The tank does not keep the park point.")
  end
  check("loop 4: (what the code does now) park point dropped", not kept)
  TER[132 * 256 + 102] = C.T_HALFBUILD
  B.set_mode(st, w, inf, goal)
  check("loop 5: half wall up, 0 trees: park point (3,3) again, no build",
        st.builder.mode ~= "base_shield" and goal._bsc_park and goal._bsc_park.i == 3 and goal._bsc_park.j == 3)
  inf.man_status = C.LGM_INTANK
  B.set_mode(st, w, inf, goal)
  cc = decide(st, w, inf)
  check("loop 6: builder back, 0 trees, no forest: no BUILD", not (cc and cc.action == BUILDMODE_BUILD), fmt(cc))
end
-- Forest on a corner square already counts as cover: the plan needs no
-- wall, the park point needs no trees. The farm can still cut that forest.
do
  local st, w, inf, goal = arm(-1, 1, { trees = 0 }, function() TER[132 * 256 + 102] = C.T_FOREST end)
  local P = goal._bsc_park
  check("forest on S (102,132), 0 trees: park point (3,3), no shield build",
        P and P.i == 3 and P.j == 3 and st.builder.mode ~= "base_shield", P and park_str(P))
  local cc = decide(st, w, inf)
  local cuts = cc and cc.action == BUILDMODE_FARM and cc.x == 102 and cc.y == 132
  check("forest on S: (what the code does now) the opportunistic farm cuts it", cuts, fmt(cc))
  if cuts then
    note("the opportunistic farm (builder.lua decide Priority 4) cuts the forest the plan counts as cover:")
    note("  forest S (102,132) is the nearest forest. After the cut the corner is open grass,")
    note("  the plan wants a wall there (2 trees), and the farm has made only the trees for it.")
  end
  -- forest on W (the other corner): same.
  st, w, inf, goal = arm(-1, 1, { trees = 0 }, function() TER[131 * 256 + 101] = C.T_FOREST end)
  P = goal._bsc_park
  check("forest on W (101,131), 0 trees: park point (1,1)", P and P.i == 1 and P.j == 1, P and park_str(P))
  -- forest on a square that is not cover (NE): farmed; the plan still wants S.
  st, w, inf, goal = arm(-1, 1, { trees = 1 }, function() TER[130 * 256 + 103] = C.T_FOREST end)
  local cc2 = decide(st, w, inf)
  check("forest on NE (103,130), 1 tree: no park point, FARM (103,130)",
        goal._bsc_park == nil and cc2 and cc2.action == BUILDMODE_FARM and cc2.x == 103 and cc2.y == 130, fmt(cc2))
  -- one-wall plan (-2,0) with forest W: forest is the wall, nothing to do;
  -- with 0 trees the farm cuts it (it is 1 away).
  st, w, inf, goal = arm(-2, 0, { trees = 0 }, function() TER[131 * 256 + 101] = C.T_FOREST end)
  cc2 = decide(st, w, inf)
  check("pill (-2,0), forest on W (101,131): already shielded (no SKIP, no park)",
        st.builder.mode ~= "base_shield" and goal._bsc_park == nil and count_log("SKIP") == 0)
  check("  ... 0 trees: (what the code does now) FARM (101,131), the cover", cc2 and cc2.action == BUILDMODE_FARM
        and cc2.x == 101 and cc2.y == 131, fmt(cc2))
end
-- Two walls with 1 tree, forest 2 away: farm, but one forest is not enough.
do
  local st, w, inf = arm(-3, 1, { trees = 1, two = true }, function() TER[129 * 256 + 102] = C.T_FOREST end)
  local cc = decide(st, w, inf)
  check("(-3,1) (MIN_DIST 99) 1 tree, forest (102,129): no shield, FARM (102,129)",
        st.builder.mode ~= "base_shield" and cc and cc.action == BUILDMODE_FARM and cc.x == 102 and cc.y == 129, fmt(cc))
  inf.trees = 3
  B.set_mode(st, w, inf, st.goal)
  check("  ... 3 trees: still no shield (needs 4)", st.builder.mode ~= "base_shield")
  inf.trees = 4
  B.set_mode(st, w, inf, st.goal)
  check("  ... 4 trees: shield, wall (101,132)", wall_is(st.builder, 101, 132))
end
-- No forest in reach: nothing gets the trees.
do
  local st, w, inf, goal = arm(-1, 1, { trees = 1 })
  local cc = decide(st, w, inf)
  check("no forest near, 1 tree: no shield, no park point, no FARM",
        st.builder.mode ~= "base_shield" and goal._bsc_park == nil and not (cc and cc.action == BUILDMODE_FARM), fmt(cc))
end
note("at 8099a7f29 (SUSTAIN off) there is no base-shield harvest. Short of trees, base_shield_any_goal (builder.lua)")
note("  returns before it arms, so b.mode stays \"opportunistic\" and no park point is set.")
note("  Trees come only from decide() Priority 4 (opportunistic on-path farm), when a forest is in its box.")

-- ── 13. presets ─────────────────────────────────────────────────────────
print("13. presets: the four 2026-12-06 knobs")
do
  local names = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do names[n] = true end
  for _, k in ipairs({ "BASE_SHIELD_ANY_GOAL", "HAUL_FLEE_REFUEL_STICKY", "BASE_SHIELD_CLOSE_PILL", "BASE_SHIELD_CLOSE_PARK" }) do
    package.loaded["constants"] = nil
    local C0 = require("constants")
    check(k .. " default true", C0[k] == true, C0[k])
    package.loaded["constants"] = C
    check(k .. " false in PRESETS.keel", C.PRESETS.keel[k] == false, C.PRESETS.keel[k])
    check(k .. " false in PRESETS.mast", C.PRESETS.mast[k] == false, C.PRESETS.mast[k])
    check(k .. " in pool_render C_NAMES", names[k] == true)
  end
  check("SHOT_SIM_ENGINE_EXACT false in PRESETS.mast (with CLOSE_PILL false too)",
        C.PRESETS.mast.SHOT_SIM_ENGINE_EXACT == false and C.PRESETS.mast.BASE_SHIELD_CLOSE_PILL == false)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
