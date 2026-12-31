-- =========================================================================
-- test_capture_keep_builder.lua -- standalone unit tests (2026-12-13) for
-- C.CAPTURE_KEEP_BUILDER (capture_keep_builder.lua, gated in builder.decide
-- and in builder_pool.gate_row for farm rows).
--
-- Andrew 2026-12-13 (later): dead enemy and neutral pills always; a team
-- pill (reposition, owner friendly / allied) only while an enemy tank we see
-- is within TANK_COMBAT_ENGAGE_RANGE tiles.
--
-- Andrew 2026-12-13: on capture_pill within CAPTURE_KEEP_BUILDER_R = 2.5
-- Euclidean tiles of the dead pill (the square's centre), refuse every tree
-- harvest (unless trees < 4, one new pill) and every road that is not on the
-- tank's square or the nav's next square, so the builder stays in the tank
-- for a panic build. Walls, pills, mines and panic builds are left alone.
--
-- builder.decide runs with its inner decision stubbed to return the command
-- under test, so the gate is checked at the real dispatch point.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_capture_keep_builder.lua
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

-- brain.h values.
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2
_G.BUILDMODE_FARM, _G.BUILDMODE_ROAD, _G.BUILDMODE_BUILD = 1, 2, 3
_G.BUILDMODE_PBOX, _G.BUILDMODE_MINE = 4, 5
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0
_G.get_terrain = function() return 7 end

local C = require("constants")
C.BASE_SHIELD_V2_PLAN = false
local B   = require("builder")
local BP  = require("builder_pool")
local CKB = require("capture_keep_builder")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function count_log(pat)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find(pat) then n = n + 1 end end
  return n
end

-- Dead pill on square (100,100), centre (100.5,100.5). The tank stands at
-- (tx, ty) in tile units; its square is (floor tx, floor ty).
local function mk(tx, ty, trees, kind)
  local info = { tankx = math.floor(tx * 256), tanky = math.floor(ty * 256),
                 man_status = C.LGM_INTANK, trees = trees or 20, inboat = false }
  local state = { tick = 1000, goal = { kind = kind or "capture_pill", mx = 100, my = 100 },
                  builder = { mode = "opportunistic" },
                  pf = { next_mx = math.floor(tx) + 1, next_my = math.floor(ty) } }
  return state, info
end
local CMD
B._decide_inner = function() return CMD end
local function decide(state, info, cmd, now)
  CMD = cmd
  return B.decide(state, {}, info, now or state.tick)
end

-- ── Knobs ─────────────────────────────────────────────────────────────────
print("knobs")
check("CAPTURE_KEEP_BUILDER on (HELM)", C.CAPTURE_KEEP_BUILDER == true)
check("CAPTURE_KEEP_BUILDER_R = 2.5", C.CAPTURE_KEEP_BUILDER_R == 2.5, C.CAPTURE_KEEP_BUILDER_R)
for _, p in ipairs({ "keel", "mast" }) do
  check(p .. ": CAPTURE_KEEP_BUILDER off", C.PRESETS[p].CAPTURE_KEEP_BUILDER == false)
end
local names = {}
for _, n in ipairs(require("pool_render").C_NAMES or {}) do names[n] = true end
check("in pool_render C_NAMES", names.CAPTURE_KEEP_BUILDER and names.CAPTURE_KEEP_BUILDER_R)

-- ── In radius ─────────────────────────────────────────────────────────────
print("in radius (tank (102.5,100.5): 2.0 tiles)")
local st, inf = mk(102.5, 100.5, 20)
local farm = { x = 105, y = 103, action = BUILDMODE_FARM }
check("harvest rejected", decide(st, inf, farm) == nil)
check("no-dispatch reason names it",
      st._builder_no_dispatch and st._builder_no_dispatch.why == "capture_keep_builder harvest",
      st._builder_no_dispatch and st._builder_no_dispatch.why)
if HAS_PRINT2 then
  check("on line logged once", count_log("^CAPTURE_KEEP_BUILDER on t=1000 pill=%(100,100%) dist=2.00") == 1,
        LOG[1])
  check("on line has trees", LOG[1] and LOG[1]:find("trees=20") ~= nil, LOG[1])
  check("harvest reject line", count_log("^CAPTURE_KEEP_BUILDER reject t=1000 kind=harvest") == 1)
end
st.tick = 1001
decide(st, inf, farm, 1001)
if HAS_PRINT2 then
  check("harvest reject line not repeated", count_log("kind=harvest") == 1, count_log("kind=harvest"))
  check("on line not repeated", count_log("^CAPTURE_KEEP_BUILDER on") == 1)
end

local st2, inf2 = mk(102.5, 100.5, 3)
check("trees 3 < 4: harvest allowed", decide(st2, inf2, farm) == farm)
local st2b, inf2b = mk(102.5, 100.5, 4)
check("trees 4: harvest rejected", decide(st2b, inf2b, farm) == nil)

local road_cur = { x = 102, y = 100, action = BUILDMODE_ROAD, site = "slow_build" }
check("road on current square allowed", decide(st, inf, road_cur, 1002) == road_cur)
local road_next = { x = 103, y = 100, action = BUILDMODE_ROAD, site = "road_ahead" }
check("road on nav next square allowed", decide(st, inf, road_next, 1003) == road_next)
local road_other = { x = 104, y = 101, action = BUILDMODE_ROAD, site = "trepair" }
check("other road rejected", decide(st, inf, road_other, 1004) == nil)
check("road reject reason",
      st._builder_no_dispatch and st._builder_no_dispatch.why == "capture_keep_builder road_cleanup",
      st._builder_no_dispatch and st._builder_no_dispatch.why)
if HAS_PRINT2 then
  check("road_cleanup line once", count_log("kind=road_cleanup dist=2.00 target=%(104,101%) site=trepair") == 1)
end
local road_wall = { x = 104, y = 101, action = BUILDMODE_ROAD, site = "wall_river_road", wall_step = true }
check("river road of a wall allowed", decide(st, inf, road_wall, 1005) == road_wall)

local wall = { x = 104, y = 101, action = BUILDMODE_BUILD }
check("wall in radius allowed", decide(st, inf, wall, 1006) == wall)
local panic = { x = 103, y = 101, action = BUILDMODE_PBOX }
st.goal._place_forced = "panic"
check("panic pill in radius allowed", decide(st, inf, panic, 1007) == panic)
st.goal._place_forced = nil
local mine = { x = 103, y = 101, action = BUILDMODE_MINE }
check("mine in radius allowed", decide(st, inf, mine, 1008) == mine)

-- Pool farm row (builder_pool.gate_row's check).
local row = { type = "farm", mx = 105, my = 103 }
check("pool farm row rejected", CKB.pool_reject(st, inf, 1009, row) ~= nil)
check("pool repair row untouched", CKB.pool_reject(st, inf, 1009, { type = "rebuild", mx = 1, my = 1 }) == nil)
check("pool farm row with trees 3 allowed", CKB.pool_reject(st2, inf2, 1009, row) == nil)

-- ── Out of radius ─────────────────────────────────────────────────────────
print("out of radius (tank (103.1,100.5): 2.6 tiles)")
local n_off = count_log("^CAPTURE_KEEP_BUILDER off")
inf.tankx = math.floor(103.1 * 256)
check("harvest allowed at 2.6", decide(st, inf, farm, 1010) == farm)
if HAS_PRINT2 then
  check("off line logged", count_log("^CAPTURE_KEEP_BUILDER off t=1010") == 1 and count_log("^CAPTURE_KEEP_BUILDER off") == n_off + 1)
end
check("road off path allowed at 2.6", decide(st, inf, road_other, 1011) == road_other)
if HAS_PRINT2 then
  check("off line not repeated", count_log("^CAPTURE_KEEP_BUILDER off") == n_off + 1)
end
local st3, inf3 = mk(103.1, 100.5, 20)
check("pool farm row allowed at 2.6", CKB.pool_reject(st3, inf3, 1012, row) == nil)
-- Back in: the reject line comes again for the new spell.
inf.tankx = math.floor(102.5 * 256)
local nh = count_log("kind=harvest")
decide(st, inf, farm, 1013)
if HAS_PRINT2 then
  check("new spell logs the harvest reject again", count_log("kind=harvest") == nh + 1)
end

-- ── Pill owner (Andrew 2026-12-13: "yes for neutral and enemy, no for ally
-- unless any enemy tank is within shooting range") ─────────────────────────
print("pill owner")
local function mk_owned(owner, reposition, enemies)
  local s_, i_ = mk(102.5, 100.5, 20)
  s_.goal.target_id = 7
  s_.goal.reposition = reposition or nil
  s_.perc = { enemy_tanks = enemies or {} }
  local w_ = { pills = { [7] = { mx = 100, my = 100, owner = owner, health = 0, in_tank = false } } }
  return s_, i_, w_
end
local function decide_w(s_, i_, w_, cmd)
  CMD = cmd
  return B.decide(s_, w_, i_, s_.tick)
end
local function et_at(tx, ty) return { wx = math.floor(tx * 256), wy = math.floor(ty * 256) } end
local R = C.TANK_COMBAT_ENGAGE_RANGE
check("TANK_COMBAT_ENGAGE_RANGE = 7", R == 7, R)

local se, ie, we = mk_owned("hostile")
check("dead enemy pill: active", CKB.eval(se, ie, we) == true)
check("dead enemy pill: harvest rejected", decide_w(se, ie, we, farm) == nil)

local sn, iN, wn = mk_owned("neutral")
check("dead neutral pill: active", CKB.eval(sn, iN, wn) == true)
check("dead neutral pill: harvest rejected", decide_w(sn, iN, wn, farm) == nil)

local sa, ia, wa = mk_owned("friendly", true)
check("ally reposition, no enemy tank: not active", CKB.eval(sa, ia, wa) == false)
check("ally reposition, no enemy tank: harvest allowed", decide_w(sa, ia, wa, farm) == farm)
check("ally reposition, no enemy tank: pool farm row allowed",
      CKB.pool_reject(sa, ia, sa.tick, row, wa) == nil)

-- Our tank at (102.5,100.5). An enemy 7.0 tiles east is in range.
local sr, ir, wr = mk_owned("friendly", true, { et_at(102.5 + R, 100.5) })
check("ally reposition, enemy tank in range: active", CKB.eval(sr, ir, wr) == true)
check("ally reposition, enemy tank in range: harvest rejected", decide_w(sr, ir, wr, farm) == nil)
check("ally reposition, enemy tank in range: pool farm row rejected",
      CKB.pool_reject(sr, ir, sr.tick + 1, row, wr) ~= nil)

-- 7.1 tiles: just outside.
local so, io_, wo = mk_owned("friendly", true, { et_at(102.5 + R + 0.1, 100.5) })
check("ally reposition, enemy tank just outside range: not active", CKB.eval(so, io_, wo) == false)
check("ally reposition, enemy tank just outside range: harvest allowed",
      decide_w(so, io_, wo, farm) == farm)

-- A dead team pill without the reposition flag is a team pill too.
local sf, if_, wf = mk_owned("friendly", false)
check("dead own pill (no reposition flag), no enemy: not active", CKB.eval(sf, if_, wf) == false)
local sal, ial, wal = mk_owned("allied", false)
check("allied pill, no enemy: not active", CKB.eval(sal, ial, wal) == false)
-- Lookup by square when target_id is stale.
local sx, ix, wx = mk_owned("friendly", false)
sx.goal.target_id = 99
check("team pill found by square when target_id is stale", CKB.eval(sx, ix, wx) == false)
-- Out of radius stays off even for an enemy pill.
local sfar, ifar, wfar = mk_owned("hostile")
ifar.tankx = math.floor(103.1 * 256)
check("dead enemy pill at 2.6 tiles: not active", CKB.eval(sfar, ifar, wfar) == false)

-- ── Goal not capture_pill ─────────────────────────────────────────────────
print("other goal")
local st4, inf4 = mk(102.5, 100.5, 20, "attack_pill")
check("harvest allowed on attack_pill", decide(st4, inf4, farm) == farm)
check("road allowed on attack_pill", decide(st4, inf4, road_other) == road_other)

-- ── Knob off ──────────────────────────────────────────────────────────────
print("knob off")
C.CAPTURE_KEEP_BUILDER = false
local st5, inf5 = mk(102.5, 100.5, 20)
local n0 = #LOG
check("off: harvest allowed", decide(st5, inf5, farm) == farm)
check("off: road allowed", decide(st5, inf5, road_other) == road_other)
check("off: pool farm row allowed", CKB.pool_reject(st5, inf5, 1000, row) == nil)
check("off: no line", #LOG == n0, #LOG - n0)
C.CAPTURE_KEEP_BUILDER = true

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
