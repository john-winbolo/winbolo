-- =========================================================================
-- test_pt2_reuse_blockers.lua -- standalone unit tests (2026-12-06) for
-- PT2_REUSE_EXISTING_BLOCKERS (pill take v2, pilltake_v2.lua):
--   1. the knob: on by default, false in PRESETS.keel and PRESETS.mast,
--      listed in pool_render.C_NAMES;
--   2. M.better: of the same safe and kills, a plan that builds nothing
--      beats a plan that builds, also outside the travel band (knob on);
--      with the knob off the travel band decides, as before;
--   3. evaluate() (the Lua copy) on the squares around pill #8 of the BCB
--      shakedown game (20261206_014555_1_shakedown_bcb, player 0, tick
--      10645): our three walls (108,108), (109,109), (110,110) stand. The
--      travel score is 287 at the covered side (125..150 deg) and 138 at
--      the rest, as the game's Dijkstra gave. Knob off: v2 plans new walls
--      (the bug). Knob on: v2 takes the covered point and builds nothing.
-- No engine: a hand-made map, the shadow.lua rays.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_pt2_reuse_blockers.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end

if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end

local C   = require("constants")
local U   = require("util")
local cpf = require("cpathfinder")
local PC  = require("pill_cover")
_G.print2 = _G.print2 or function() end
local V2  = require("pilltake_v2")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

-- ── 1. knob ──────────────────────────────────────────────────────────────
print("knob")
check("PT2_REUSE_EXISTING_BLOCKERS default true", C.PT2_REUSE_EXISTING_BLOCKERS == true)
check("PRESETS.keel = false", C.PRESETS.keel.PT2_REUSE_EXISTING_BLOCKERS == false)
check("PRESETS.mast = false", C.PRESETS.mast.PT2_REUSE_EXISTING_BLOCKERS == false)
check("knob_inp reuse_blockers on", V2.knob_inp(C, {}).reuse_blockers == true)
do
  local PR = require("pool_render")
  local found = false
  for _, n in ipairs(PR.C_NAMES or {}) do if n == "PT2_REUSE_EXISTING_BLOCKERS" then found = true end end
  check("pool_render.C_NAMES lists it", found)
end

-- ── 2. M.better ──────────────────────────────────────────────────────────
print("M.better")
do
  -- the game's two points: 136 deg (no new wall, travel 287) and 118 deg
  -- (3 new walls, travel 138 + 3 x 10 = 168); band 100 ticks = 6.25
  local band = 6.25
  local reuse = { safe = true, kills = 1, n_built = 0, score = 287, deg = 136, radius = 7.4, px = 0, py = 0 }
  local build = { safe = true, kills = 1, n_built = 3, score = 168, deg = 118, radius = 7.4, px = 0, py = 0 }
  local on  = { reuse_blockers = true,  quick_side_first = true }
  local off = { reuse_blockers = false, quick_side_first = true }
  check("on: no new blocker beats 3 new walls", V2.better(reuse, build, 8, band, true, false, false, false, on) == true)
  check("on: and not the other way", V2.better(build, reuse, 8, band, true, false, false, false, on) == false)
  check("off: the band picks the 3-wall plan", V2.better(build, reuse, 8, band, true, false, false, false, off) == true)
  check("off: no new blocker loses", V2.better(reuse, build, 8, band, true, false, false, false, off) == false)
  -- safe and kills still rank first
  local unsafe0 = { safe = false, kills = 1, n_built = 0, score = 10, deg = 10, radius = 7.4 }
  check("on: an unsafe plan with no new wall loses to a safe one that builds",
        V2.better(build, unsafe0, 8, band, true, false, false, false, on) == true)
  local chain = { safe = true, kills = 2, n_built = 2, score = 400, deg = 20, radius = 7.4 }
  check("on: a two-kill chain that builds beats a single with no new wall",
        V2.better(chain, reuse, 8, band, true, false, false, false, on) == true)
  -- an unscored record (no n_built) counts as one that builds
  local unscored = { safe = true, kills = 1, score = 1, deg = 5, radius = 7.4 }
  check("on: an unscored record does not count as no new blocker",
        V2.better(reuse, unscored, 8, band, true, false, false, false, on) == true)
  -- two plans with no new wall: the old rank (score) decides
  local reuse2 = { safe = true, kills = 1, n_built = 0, score = 150, deg = 140, radius = 7.4 }
  check("on: of two plans with no new wall the quicker wins",
        V2.better(reuse2, reuse, 8, band, true, false, false, false, on) == true)
end

-- ── 3. evaluate() on the BCB squares ─────────────────────────────────────
print("evaluate (BCB pill #8, tick 10645)")
do
  -- terrain rows 104..116, columns 104..120, from the game's recording
  -- (0 building, 4 road, 5 forest, 7 grass, 8 half wall); road elsewhere
  local rows = {
    [104] = { 5,4,5,4,4,4,0,7,7,5,5,5,7,7,7,5,5 },
    [105] = { 0,4,4,4,4,4,0,7,7,5,5,5,7,7,7,5,5 },
    [106] = { 0,4,4,4,4,4,0,7,5,5,5,5,7,5,7,7,5 },
    [107] = { 0,4,4,4,4,4,4,7,7,5,5,5,5,5,7,7,5 },
    [108] = { 0,4,4,4,0,7,4,7,7,5,5,7,7,7,7,7,5 },
    [109] = { 0,0,0,0,7,0,4,4,4,4,4,4,4,4,4,7,7 },
    [110] = { 5,7,7,7,7,5,0,7,7,7,7,7,7,7,4,7,5 },
    [111] = { 5,5,5,7,7,5,5,7,7,7,7,7,7,7,4,7,7 },
    [112] = { 5,5,5,0,0,5,7,5,5,7,7,0,0,8,4,0,0 },
    [113] = { 7,5,5,7,7,5,5,7,5,5,5,0,0,4,4,4,0 },
    [114] = { 7,5,5,5,7,5,5,5,5,5,7,7,7,4,4,4,5 },
    [115] = { 7,5,5,5,5,0,0,7,7,5,7,0,0,4,4,4,0 },
    [116] = { 7,5,5,5,5,5,7,7,5,7,7,0,0,0,4,0,0 },
  }
  local function tt(mx, my)
    local r = rows[my]
    local v = r and r[mx - 103]
    return v or C.T_ROAD
  end
  check("map: our walls stand", tt(108, 108) == 0 and tt(109, 109) == 0 and tt(110, 110) == 0)
  local save_tt, save_peek, save_bt, save_lgm = U.ttype, U.ttype_peek, U.base_tile_stops_tank_shell, cpf.lgm_travel_ticks_map
  local save_fr = PC.is_friendly_owner
  U.ttype, U.ttype_peek = tt, tt
  U.base_tile_stops_tank_shell = function() return false end
  cpf.lgm_travel_ticks_map = function() return 10 end
  PC.is_friendly_owner = function(o) return o == 0 end

  local A = { mx = 107, my = 106, owner = "hostile", health = 13 }
  local function run(on)
    local w = { pills = { [9] = A }, pill_at = { [106 * 256 + 107] = { { id = 9, pill = A } } }, bases = {}, base_at = {} }
    local inp = V2.knob_inp(C, {})
    inp.v2_c = false
    inp = V2.world_inp(w, C, U, PC, cpf, inp, false)
    inp.A = A; inp.radius = 7.4; inp.num_pill_blockers = 0; inp.armour = 40
    inp.tank_wx, inp.tank_wy = math.floor(118.08 * 256), math.floor(114.56 * 256)
    inp.reuse_blockers = on
    inp.score_fn = function(deg)
      if deg >= 125 and deg <= 150 then return 287 end
      return 138
    end
    return V2.evaluate(inp)
  end
  local off = run(false).best
  local on = run(true).best
  check("off: a safe plan", off and off.safe == true, off and off.safe)
  check("off: it builds new walls (the bug)", off and (off.n_built or 0) > 0, off and off.n_built)
  check("on: a safe plan", on and on.safe == true, on and on.safe)
  check("on: no new blocker", on and on.n_built == 0 and #(on.plan or {}) == 0, on and on.n_built)
  check("on: the covered side (125..150 deg)", on and on.deg >= 125 and on.deg <= 150, on and on.deg)
  check("on: one kill, the same as off", on and off and on.kills == off.kills, on and on.kills)

  U.ttype, U.ttype_peek, U.base_tile_stops_tank_shell, cpf.lgm_travel_ticks_map = save_tt, save_peek, save_bt, save_lgm
  PC.is_friendly_owner = save_fr
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
