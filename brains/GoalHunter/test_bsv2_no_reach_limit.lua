-- =========================================================================
-- test_bsv2_no_reach_limit.lua -- standalone unit tests (2026-12-11) for
-- C.BSV2_NO_REACH_LIMIT (builder.lua M.bsv2_no_reach_limit,
-- base_shield_sustain, base_shield_sustain_decide's no_reach hold).
-- Arena ex16_riverNW (before 5d380b92a): the base shield wall job was held
-- why=no_reach (no walk path for the builder) and nothing ended the wait;
-- the tank sat on the base while the pill hit it (armour 25 -> 3).
--   1. knob: on by default, off in KEEL, every keel_* preset and MAST;
--      BSV2_NO_REACH_WAIT_GT = 100 (2 s).
--   2. M.bsv2_no_reach_limit: nil under 100 ticks; the ticks since the
--      first hold at 100; the wall square built resets the count.
--   3. decide(): a no_reach hold records the hold (knob on); a reachable
--      wall clears it; knob off records nothing.
--   4. the sustain loop, a think a tick: the tank stays while the hold is
--      under 100 ticks; at 100: BASE_SHIELD_SUSTAIN leave why=no_reach_limit
--      waited=100, the base blocked REFUEL_UNUSABLE_BLOCK_TICKS (30 s), the
--      leave mark set (BSV2_LEAVE_DROP_GOAL); one leave only.
--   5. reset: the wall becomes reachable for one think in the middle: the
--      count starts again.
--   6. knob off: no leave after 300 ticks (the old wait).
--   7. gate holds (arena ex21_noreach_on: the v2 schedule holds the job
--      why=gate, decide() sees it one tick each pill interval): the count
--      keeps; leave 100 ticks after the first no_reach hold.
-- Run from this directory with the LuaJIT built beside the game:
--   D:/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_bsv2_no_reach_limit.lua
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
-- REACH: false = the builder has no walk path to any square.
local REACH = false
_G.cpf_lgm_travel_ticks_map = function(sx, sy, dx, dy)
  if not REACH then return -1 end
  return (math.abs(sx - dx) + math.abs(sy - dy)) * 16
end
_G.cpf_lgm_travel_ticks = nil

local C    = require("constants")
local U    = require("util")
local B    = require("builder")
local BSV2 = require("base_shield_v2")
require("pill_cover").pill_on_square = function() return nil end

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print(string.format("  ok   %s", name))
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function count_log(pat)
  local n = 0
  for _, l in ipairs(LOG) do if l:find(pat) then n = n + 1 end end
  return n
end

-- Base (102,131); the wall square (101,133) two squares off (no adjacent
-- free pass in lgm_can_reach).
local TX, TY = 102, 131
local WX, WY = 101, 133
local K0 = C.BSV2_NO_REACH_LIMIT
local function refuse() return false end

-- The loop record and the world: tank on the base, no shield pill record
-- (the pill checks are not under test), one planned wall seen standing once.
local function mk()
  local state = { tick = 1000, perc = { enemy_tanks = {}, pill_threats = {} },
                  builder = { mode = "base_shield" } }
  local world = { pills = {}, bases = {}, pill_at = {}, base_at = {} }
  world.base_at[TY * C.MAP_W + TX] = { base = { owner = "friendly" } }
  local info = { tankx = TX * 256 + 128, tanky = TY * 256 + 128, man_status = C.LGM_INTANK,
                 trees = 9, armour = 20, shells = 40, objects = {}, player_number = 0 }
  local S = { bmx = TX, bmy = TY, walls = { { mx = WX, my = WY } },
              set = { [WY * 256 + WX] = true }, built = { [WY * 256 + WX] = true } }
  state._bss = S
  return state, world, info, S
end

-- Stubs: the v2 schedule hands decide() a build job on the wall every think;
-- no track or verdict leave; no angry move.
local stub_sustain, stub_track, stub_verdict = B.bsv2_sustain, BSV2.track, BSV2.verdict
-- ACT: "build" (the gate open: decide() checks the job) or "hold" (why=gate).
local ACT = "build"
B.bsv2_sustain = function(state, world, info, b, S)
  b.mode = "base_shield"
  if ACT == "hold" then
    b.wall_target = nil
    b.bss = { act = "hold", why = "gate", need = 3 }
    return
  end
  b.wall_target = { mx = WX, my = WY }
  b.bss = { act = "build", kind = "rebuild", cost = C.BASE_SHIELD_BUILD_COST, need = 3, v2 = true }
end
BSV2.track = function() end
BSV2.verdict = function() return nil end
local ANGRY0 = C.REFUEL_ANGRY_PILL_MOVE
C.REFUEL_ANGRY_PILL_MOVE = false

local GOAL = { kind = "refuel_at_base", mx = TX, my = TY, target_id = 4 }
-- One think: set_mode's sustain loop, then decide().
local function think(state, world, info, t)
  state.tick = t
  B.base_shield_sustain(state, world, info, GOAL, state.builder)
  if state._bss and state.builder.bss then
    return B.base_shield_sustain_decide(state, world, info, t, refuse)
  end
end

print("1. knob")
do
  check("on by default", K0 == true, K0)
  check("wait 100 brain ticks", C.BSV2_NO_REACH_WAIT_GT == 100, C.BSV2_NO_REACH_WAIT_GT)
  check("KEEL off", C.PRESETS.keel.BSV2_NO_REACH_LIMIT == false, C.PRESETS.keel.BSV2_NO_REACH_LIMIT)
  check("MAST off", C.PRESETS.mast.BSV2_NO_REACH_LIMIT == false, C.PRESETS.mast.BSV2_NO_REACH_LIMIT)
  for name, p in pairs(C.PRESETS) do
    if type(p) == "table" and name:match("^keel") then
      check("preset " .. name .. " off", p.BSV2_NO_REACH_LIMIT == false, p.BSV2_NO_REACH_LIMIT)
    end
  end
end

print("2. M.bsv2_no_reach_limit")
do
  local S = {}
  check("no hold: nil", B.bsv2_no_reach_limit(S, 1000) == nil)
  S.nr_since, S.nr_wall = 1000, WY * 256 + WX
  check("held 1 tick: nil", B.bsv2_no_reach_limit(S, 1001) == nil)
  check("held 99 ticks: nil", B.bsv2_no_reach_limit(S, 1099) == nil)
  check("held 100 ticks: 100", B.bsv2_no_reach_limit(S, 1100) == 100)
  check("count kept", S.nr_since == 1000, S.nr_since)
  TER[WY * 256 + WX] = C.T_BUILDING
  check("the wall stands: reset", B.bsv2_no_reach_limit(S, 1101) == nil and S.nr_since == nil, S.nr_since)
  TER[WY * 256 + WX] = nil
end

print("3. decide() records the no_reach hold")
do
  C.BSV2_NO_REACH_LIMIT = true
  REACH = false
  local st, w, info, S = mk()
  think(st, w, info, 1000)
  if HAS_PRINT2 then
    check("no_reach hold logged", count_log("why=no_reach$") >= 1, LOG[#LOG])
  end
  check("hold recorded", S.nr_since == 1000 and S.nr_wall == WY * 256 + WX, S.nr_since)
  REACH = true
  local cmd = think(st, w, info, 1001)
  check("reachable: the wall order goes", cmd and cmd.x == WX and cmd.y == WY, cmd)
  check("reachable: the hold cleared", S.nr_since == nil, S.nr_since)
  REACH = false
  C.BSV2_NO_REACH_LIMIT = false
  st, w, info, S = mk()
  think(st, w, info, 1000)
  check("knob off: nothing recorded", S.nr_since == nil, S.nr_since)
  C.BSV2_NO_REACH_LIMIT = true
end

print("4. the loop: stay under 100 ticks, leave at 100")
do
  C.BSV2_NO_REACH_LIMIT = true
  REACH = false
  LOG = {}
  local st, w, info, S = mk()
  local key = U.mkey(TX, TY)
  for t = 1000, 1099 do think(st, w, info, t) end
  check("t=1099 (99 ticks held): no leave", count_log("why=no_reach_limit") == 0, count_log("why=no_reach_limit"))
  check("t=1099: base not blocked", not (st.blocked and st.blocked[key]), st.blocked and st.blocked[key])
  think(st, w, info, 1100)
  if HAS_PRINT2 then
    check("t=1100: leave line", count_log("^BASE_SHIELD_SUSTAIN t=1100 leave pad=%(102,131%) why=no_reach_limit waited=100$") == 1,
          LOG[#LOG])
  end
  check("t=1100: base blocked REFUEL_UNUSABLE_BLOCK_TICKS (30 s)",
        st.blocked and st.blocked[key] == 1100 + C.REFUEL_UNUSABLE_BLOCK_TICKS
        and C.REFUEL_UNUSABLE_BLOCK_TICKS == 1500, st.blocked and st.blocked[key])
  check("t=1100: leave mark (BSV2_LEAVE_DROP_GOAL)",
        st._bsv2_leave and st._bsv2_leave.why == "no_reach_limit" and st._bsv2_leave.t == 1100,
        st._bsv2_leave and st._bsv2_leave.why)
  check("goal dropped on the next think",
        BSV2.leave_drops_goal(st, GOAL, 1101) ~= nil)
  for t = 1101, 1200 do think(st, w, info, t) end
  if HAS_PRINT2 then
    check("one leave only", count_log("why=no_reach_limit") == 1, count_log("why=no_reach_limit"))
  end
  check("block not shortened", st.blocked[key] == 1100 + C.REFUEL_UNUSABLE_BLOCK_TICKS, st.blocked[key])
  -- the tank off the base: the loop ends, the count goes with it
  info.tankx = (TX + 3) * 256 + 128
  think(st, w, info, 1201)
  check("off the base: loop ended", st._bss == nil)
end

print("5. reset when the job is reachable for a think")
do
  C.BSV2_NO_REACH_LIMIT = true
  REACH = false
  LOG = {}
  local st, w, info, S = mk()
  for t = 1000, 1059 do think(st, w, info, t) end
  REACH = true
  think(st, w, info, 1060)      -- the wall order goes this think
  REACH = false
  for t = 1061, 1160 do think(st, w, info, t) end
  check("t=1160 (99 ticks since the restart): no leave", count_log("why=no_reach_limit") == 0,
        count_log("why=no_reach_limit"))
  check("count restarted at 1061", S.nr_since == 1061, S.nr_since)
  think(st, w, info, 1161)
  if HAS_PRINT2 then
    check("t=1161: leave waited=100", count_log("why=no_reach_limit waited=100$") == 1, LOG[#LOG])
  end
end

print("6. knob off: the old wait")
do
  C.BSV2_NO_REACH_LIMIT = false
  REACH = false
  LOG = {}
  local st, w, info = mk()
  for t = 1000, 1300 do think(st, w, info, t) end
  check("no leave in 300 ticks", count_log("why=no_reach_limit") == 0, count_log("why=no_reach_limit"))
  check("base not blocked", not (st.blocked and st.blocked[U.mkey(TX, TY)]))
  check("still on the loop", st._bss ~= nil)
  C.BSV2_NO_REACH_LIMIT = true
end

print("7. gate holds keep the count")
do
  C.BSV2_NO_REACH_LIMIT = true
  REACH = false
  LOG = {}
  local st, w, info, S = mk()
  -- the gate opens one tick in 50: decide() sees no_reach at 1000, 1050, ...
  for t = 1000, 1099 do
    ACT = (t % 50 == 0) and "build" or "hold"
    think(st, w, info, t)
  end
  check("t=1099: no leave", count_log("why=no_reach_limit") == 0, count_log("why=no_reach_limit"))
  check("count from the first hold", S.nr_since == 1000, S.nr_since)
  ACT = "hold"
  think(st, w, info, 1100)
  if HAS_PRINT2 then
    check("t=1100 (a gate hold): leave waited=100", count_log("why=no_reach_limit waited=100$") == 1, LOG[#LOG])
  end
  check("t=1100: base blocked 30 s", st.blocked and st.blocked[U.mkey(TX, TY)] == 1100 + 1500)
  ACT = "build"
end

B.bsv2_sustain, BSV2.track, BSV2.verdict = stub_sustain, stub_track, stub_verdict
C.REFUEL_ANGRY_PILL_MOVE = ANGRY0
C.BSV2_NO_REACH_LIMIT = K0
print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
