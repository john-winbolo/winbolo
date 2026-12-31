-- =========================================================================
-- test_shield_slot_base.lua -- standalone unit tests (2026-12-05) for
-- C.SHIELD_SLOT_FIXES (Andrew, 2026-12-05). Debug session
-- 20261205_025622_1_helm_vs_mast_bcb bot1 t=12164..12415: the take's shield
-- slot (102,131) was our own base. The brain map holds a base as T_ROAD,
-- so every buildable test passed it; the engine refused the build, and the
-- builder was sent there every tick for 250 ticks.
--   1. knobs: default true, KEEL and MAST false.
--   2. attack_shield.lua Lua scan: a base square is no potential slot (knob
--      off: it is, as before); the C scan call gets the base squares as arg
--      31 (knob off: nil).
--   3. pilltake_v2_old.world_inp: inp.buildable refuses a base square; the
--      C copy gets c_std.bld_base + c_std.base_keys and no c_std.buildable
--      (gh_pt2_old.c has no base test). Knob off: as before.
--   4. builder.lua wall dispatch: a base square is not sent (log
--      BUILDER_WALL_SKIP why=base, once per square); knob off: BUILD.
--   5. builder.lua pillbox blocker: our own blitz line ("self") does not
--      stop a carried pill on the take's own wall_shield slot; an ally line
--      still does. Knob off: the self line stops it, as before.
--   6. attack.lua build_walls queue passes over a base square (source).
-- No engine: terrain and the walks are stubs.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_shield_slot_base.lua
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
local U      = require("util")
local cpf    = require("cpathfinder")
local danger = require("danger")
local B      = require("builder")
local BP     = require("builder_pool")

local SQ = require("squad")
SQ.blitz_window = function() return nil end
local FV = require("focus_vote")
FV.may_place = function() return true end
FV.note_reserve = function() end
require("pill_cover").pill_on_square = function() return nil end
cpf.influence_at = function() return 1 end
BP.rung = function() return nil end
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

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
check("SHIELD_SLOT_FIXES default true", C.SHIELD_SLOT_FIXES == true)
check("PRESETS.keel false", C.PRESETS.keel and C.PRESETS.keel.SHIELD_SLOT_FIXES == false)
check("PRESETS.mast false", C.PRESETS.mast and C.PRESETS.mast.SHIELD_SLOT_FIXES == false)

-- ── 2. attack_shield.lua Lua scan ────────────────────────────────────────
-- Target pill (100,100); spot east of it at (106,100). The pill's return
-- fire runs along row 100; our own shell along row 99 (test_pill_cover_planner
-- stand-ins). A base on (102,100), a square of the return fire.
print("2. attack_shield.lua shield scan")
do
  local saved_tt, saved_peek, saved_bs = U.ttype, U.ttype_peek, U.base_tile_stops_tank_shell
  local saved_sim, saved_lgm = cpf.simulate_shot, cpf.lgm_travel_ticks_map
  U.ttype      = function() return C.T_ROAD end
  U.ttype_peek = U.ttype
  U.base_tile_stops_tank_shell = function() return false end
  cpf.SHOT_TANK = cpf.SHOT_TANK or 0
  cpf.SHOT_PILL = cpf.SHOT_PILL or 1
  cpf.lgm_travel_ticks_map = function() return 10 end
  local PMX, PMY = 100, 100
  local function line(ox, oy, tx, ty, row_shift)
    local out, seen = {}, {}
    local ax, ay, bx, by = ox / 256, oy / 256, tx / 256, ty / 256
    for i = 0, 64 do
      local f = i / 64
      local mx = math.floor(ax + (bx - ax) * f)
      local my = math.floor(ay + (by - ay) * f) + row_shift
      local k = my * 256 + mx
      if not seen[k] then seen[k] = true; out[#out + 1] = { mx = mx, my = my } end
    end
    return out
  end
  cpf.simulate_shot = function(ox, oy, tx, ty, kind)
    if kind == cpf.SHOT_PILL then return line(ox, oy, tx, ty, 0) end
    local t = line(ox, oy, tx, ty, -1)
    for i = #t, 1, -1 do if t[i].mx == PMX then table.remove(t, i) end end
    t[#t + 1] = { mx = PMX, my = PMY }
    return t
  end
  local function make_world()
    local target = { id = 1, mx = PMX, my = PMY, owner = "hostile", health = 15 }
    return {
      pills = { [1] = target },
      pill_at = { [PMY * 256 + PMX] = { { id = 1, pill = target } } },
      bases = {},
      base_at = { [100 * 256 + 102] = { base = { owner = "friendly", health = 9 } } },
    }, target
  end
  _G.gh_shield = nil
  package.loaded["attack_shield"] = nil
  local S = require("attack_shield")
  local function cls_of(knob, mx, my)
    C.SHIELD_SLOT_FIXES = knob
    local world, target = make_world()
    local r = S.scan(target, world, 106, 100, 0, 106.5, 100.5, 6, false, 40, 1, 0.5, 0)
    local cand = r.candidates and r.candidates[1]
    local cls = "none"
    for _, a in pairs((cand and cand.aims) or {}) do
      for _, b in ipairs(a.potential_blockers or {}) do
        if b.mx == mx and b.my == my then cls = "potential" end
      end
    end
    return cls
  end
  check("knob on: base square (102,100) is no slot", cls_of(true, 102, 100) == "none", cls_of(true, 102, 100))
  check("knob on: road square (103,100) still a slot", cls_of(true, 103, 100) == "potential", cls_of(true, 103, 100))
  check("knob off: base square is a slot (old rule)", cls_of(false, 102, 100) == "potential", cls_of(false, 102, 100))

  -- The C scan call: arg 31 = the base squares near the pill (knob on).
  local seen = {}
  _G.gh_shield = {
    load = function() return true end,
    pill_hit = {},
    scan_c = function(...)
      seen.n = select("#", ...)
      seen.a31 = select(31, ...)
      return { 0 }
    end,
  }
  package.loaded["attack_shield"] = nil
  local SC = require("attack_shield")
  SC.load_stamp_bin("x")
  _G.gh_shield = nil
  local function run(knob)
    for k in pairs(seen) do seen[k] = nil end
    C.SHIELD_SLOT_FIXES = knob
    local world, target = make_world()
    world.base_at[100 * 256 + 120] = { base = { owner = "hostile", health = 5 } }  -- out of the box
    SC.scan(target, world, 106, 100, 0, 106.5, 100.5, 6, false, 40, 1, 0.5, 0)
  end
  run(true)
  check("C call, knob on: scan_c called", seen.n ~= nil)
  check("C call, knob on: arg 31 = {102,100} only (far base left out)",
        type(seen.a31) == "table" and #seen.a31 == 2 and seen.a31[1] == 102 and seen.a31[2] == 100,
        type(seen.a31) == "table" and table.concat(seen.a31, ",") or tostring(seen.a31))
  run(false)
  check("C call, knob off: arg 31 nil", seen.n ~= nil and seen.a31 == nil, tostring(seen.a31))
  U.ttype, U.ttype_peek, U.base_tile_stops_tank_shell = saved_tt, saved_peek, saved_bs
  cpf.simulate_shot, cpf.lgm_travel_ticks_map = saved_sim, saved_lgm
  package.loaded["attack_shield"] = nil
  C.SHIELD_SLOT_FIXES = true
end

-- ── 3. pill take v2 env buildable ────────────────────────────────────────
print("3. pilltake_v2_old.world_inp buildable")
do
  local V2 = require("pilltake_v2_old")
  local PC = require("pill_cover")
  local saved_tt = U.ttype
  U.ttype = function() return C.T_ROAD end
  local function mkw()
    return { pills = {}, pill_at = {}, bases = {},
             base_at = { [131 * 256 + 102] = { base = { owner = "friendly", health = 9 } },
                         [140 * 256 + 90]  = { base = { owner = "hostile", health = 3 } } } }
  end
  C.SHIELD_SLOT_FIXES = true
  local inp = V2.world_inp(mkw(), C, U, PC, cpf, V2.knob_inp(C, {}), false)
  check("knob on: base (102,131) not buildable", inp.buildable(102, 131) == false)
  check("knob on: base (90,140) not buildable", inp.buildable(90, 140) == false)
  check("knob on: road (103,131) buildable", inp.buildable(103, 131) == true)
  local std = inp.c_std
  if std then
    check("knob on: c_std.buildable nil (gh_pt2_old.c calls Lua)", std.buildable == nil)
    check("knob on: c_std.bld_base is inp.buildable", rawequal(std.bld_base, inp.buildable))
    local bk = std.base_keys
    check("knob on: c_std.base_keys sorted list of 2",
          bk and bk.n == 2 and bk[1] == 131 * 256 + 102 and bk[2] == 140 * 256 + 90,
          bk and (tostring(bk.n) .. ":" .. tostring(bk[1]) .. "," .. tostring(bk[2])))
  end
  local inp_nb = V2.world_inp(mkw(), C, U, PC, cpf, V2.knob_inp(C, {}), true)
  check("knob on, no builder: nothing buildable", inp_nb.buildable(103, 131) == false)
  C.SHIELD_SLOT_FIXES = false
  local inp0 = V2.world_inp(mkw(), C, U, PC, cpf, V2.knob_inp(C, {}), false)
  check("knob off: base (102,131) buildable (old rule)", inp0.buildable(102, 131) == true)
  if inp0.c_std then
    check("knob off: c_std.buildable is inp.buildable", rawequal(inp0.c_std.buildable, inp0.buildable))
    check("knob off: no bld_base / base_keys", inp0.c_std.bld_base == nil and inp0.c_std.base_keys == nil)
  end
  U.ttype = saved_tt
  C.SHIELD_SLOT_FIXES = true
end

-- ── 4/5. builder.lua wall dispatch ───────────────────────────────────────
local TX, TY = 100, 100
local function mk(mode, trees)
  local info = { tankx = TX * 256 + 128, tanky = TY * 256 + 128,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = trees or 15, carried_pills = 0, speed = 0,
                 direction = 0, mines = 0, shells = 40, armour = 40,
                 player_number = 0, objects = {} }
  local state = { tick = 1000, goal = { kind = "attack_pill", mx = 104, my = 100 },
                  builder = { mode = mode or "infrastructure", need_trees = 0 },
                  pf = { next_mx = -1, next_my = -1, status = "idle" },
                  perc = { threat_at_tank = 0, pill_threats = {},
                           enemy_tanks = {} } }
  local world = { pills = {}, bases = {}, pill_at = {}, base_at = {} }
  return state, world, info
end
local function reset()
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
end

print("4. builder wall dispatch on a base square")
do
  local function run(knob, mode)
    reset(); C.SHIELD_SLOT_FIXES = knob
    local st, w, inf = mk(mode, 8)
    st.builder.wall_target = { mx = 102, my = 100 }
    st.builder.target_pill = { mx = 104, my = 100 }
    w.base_at[100 * 256 + 102] = { base = { owner = "friendly", health = 9 } }
    local c1 = B.decide(st, w, inf, st.tick)
    local c2 = B.decide(st, w, inf, st.tick + 1)
    return c1, c2
  end
  SQ.blitz_shot_lines = function() return nil end
  local c1, c2 = run(true, "wall_shield")
  check("knob on: no send to the base square", c1 == nil, c1 and string.format("%s@(%d,%d)", c1.action, c1.x, c1.y))
  check("knob on: no send next tick either", c2 == nil, c2 and c2.action)
  if HAS_PRINT2 then
    check("knob on: BUILDER_WALL_SKIP why=base logged once",
          count_log("^BUILDER_WALL_SKIP t=1000 mode=wall_shield wall=%(102,100%) why=base$") == 1
          and count_log("why=base") == 1, count_log("why=base"))
  end
  check("knob on: no BUILDER_WALL_DISPATCH", count_log("BUILDER_WALL_DISPATCH") == 0)
  c1 = run(true, "base_shield")
  check("knob on, base_shield: no BUILD on the base square",
        not (c1 and c1.action == BUILDMODE_BUILD and c1.x == 102 and c1.y == 100),
        c1 and string.format("%s@(%d,%d)", c1.action, c1.x, c1.y))
  c1 = run(false, "wall_shield")
  check("knob off: BUILD on the base square (old rule)",
        c1 and c1.action == BUILDMODE_BUILD and c1.x == 102 and c1.y == 100,
        c1 and string.format("%s@(%d,%d)", c1.action, c1.x, c1.y))
  check("knob off: no why=base line", count_log("why=base") == 0)
  -- a plain square still builds with the knob on
  reset(); C.SHIELD_SLOT_FIXES = true
  local st, w, inf = mk("wall_shield", 8)
  st.builder.wall_target = { mx = 102, my = 101 }
  w.base_at[100 * 256 + 102] = { base = { owner = "friendly", health = 9 } }
  local c = B.decide(st, w, inf, st.tick)
  check("knob on: plain square next to the base -> BUILD",
        c and c.action == BUILDMODE_BUILD and c.x == 102 and c.y == 101,
        c and string.format("%s@(%d,%d)", c.action, c.x, c.y))
end

print("5. pillbox blocker vs our own blitz line")
do
  -- tile_on_blitz_line stand-in: the first line given blocks the square.
  local saved_tol = SQ.tile_on_blitz_line
  SQ.tile_on_blitz_line = function(world, lines, tx, ty, now) return lines and lines[1] or nil end
  local LINES
  SQ.blitz_shot_lines = function() return LINES end
  local self_ln = { fx = 104.74, fy = 125.85, pmx = 101, pmy = 132, who = "self" }
  local ally_ln = { fx = 95.5, fy = 128.5, pmx = 101, pmy = 132, who = "p2" }
  local function run(knob, lines)
    reset(); C.SHIELD_SLOT_FIXES = knob
    LINES = lines
    local st, w, inf = mk("wall_shield", 10)
    st.builder.wall_target = { mx = 102, my = 100 }
    st.builder.target_pill = { mx = 104, my = 100 }
    inf.carried_pills = 1
    return B.decide(st, w, inf, st.tick)
  end
  local function s(c) return c and string.format("%s@(%d,%d)", c.action, c.x, c.y) or "nil" end
  local c = run(true, { self_ln })
  check("knob on, self line only: pillbox blocker placed", c and c.action == BUILDMODE_PBOX, s(c))
  check("knob on, self line only: no PLACE_BLITZ_LINE", count_log("PLACE_BLITZ_LINE") == 0)
  c = run(true, { self_ln, ally_ln })
  check("knob on, ally line: wall instead", c and c.action == BUILDMODE_BUILD, s(c))
  if HAS_PRINT2 then
    check("knob on, ally line: PLACE_BLITZ_LINE names p2",
          count_log("^PLACE_BLITZ_LINE t=1000 site=pillbox_blocker tile=%(102,100%) on p2 line") == 1)
  end
  c = run(true, { ally_ln })
  check("knob on, ally line only: wall instead", c and c.action == BUILDMODE_BUILD, s(c))
  c = run(false, { self_ln })
  check("knob off, self line: wall instead (old rule)", c and c.action == BUILDMODE_BUILD, s(c))
  if HAS_PRINT2 then
    check("knob off, self line: PLACE_BLITZ_LINE names self",
          count_log("^PLACE_BLITZ_LINE t=1000 site=pillbox_blocker tile=%(102,100%) on self line") == 1)
  end
  c = run(true, nil)
  check("knob on, no lines: pillbox blocker placed", c and c.action == BUILDMODE_PBOX, s(c))
  SQ.tile_on_blitz_line = saved_tol
  SQ.blitz_shot_lines = function() return nil end
end

-- ── 6. attack.lua build_walls queue (source) ─────────────────────────────
print("6. attack.lua build_walls queue")
do
  local f = io.open("attack.lua", "r")
  local src = f and f:read("*a") or ""
  if f then f:close() end
  src = src:gsub("\r\n", "\n")
  check("queue passes over a base square behind the knob",
        src:find('elseif C.SHIELD_SLOT_FIXES and world.base_at\n             and world.base_at[target.my * C.MAP_W + target.mx] then', 1, true) ~= nil)
  if HAS_PRINT2 then
    check("queue logs BUILD_WALLS_BASE_SLOT", src:find('"BUILD_WALLS_BASE_SLOT t=%d', 1, true) ~= nil)
  end
end

C.SHIELD_SLOT_FIXES = true
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
