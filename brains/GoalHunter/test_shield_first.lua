-- =========================================================================
-- test_shield_first.lua -- standalone unit tests (2026-12-15) for
-- C.SHIELD_WALL_BEFORE_PAD (shield_first.lua). REFIT shieldfirst_off/_on,
-- hvm14 g03 case B: refuel_at_base to own base #5 (115,140), enemy pill #15
-- (111,135) reaches it (6.4 squares), the shield wall (115,139). The tank
-- comes from (116,146), 12 squares from the pill.
--   1. knobs: default true, KEEL and MAST false.
--   2. START: off the base, out of range: the rule is on, the next wall
--      square is the plan's, START and WAIT logged with one id.
--   3. set_mode / decide: b.mode base_shield, wall_target the plan wall,
--      decide() BUILD there (the base_shield wall dispatch).
--   4. hold: out of range and still: drive; in range: brake; the stop
--      point in range: brake.
--   5. the wall solid: UP logged, the rule off; on the base the armour
--      rises; the goal ends: END outcome=refuelled, hits counted only in
--      the pill's range.
--   6. SKIP (today's behaviour): builder dead, trees short, tank already in
--      range, river wall, plan for another pill, no plan; 2 pills or none:
--      off with no line; knob off: off; once per trip.
--   7. gave up: builder in the tank, not sent, BSV2_NO_REACH_WAIT_GT ticks.
--   8. builder dies during the wait: END outcome=builder_died.
--   9. tank dies: END outcome=tank_died.
--  10. the goal changes before the base: END outcome=left_unrefuelled.
--  11. the pill too angry (BASE_SHIELD_ANGRY_SKIP): SKIP why=angry, no
--      send, the base blocked and the refuel goal dropped; angry during
--      the wait with the builder in: END gave_up:angry; builder out: goes on.
--  12. the wall-first wall takes 2 hits before the pad: the count is 2
--      (base_shield_v2.track from the wall up), not -1 (unknown); the pad
--      loop takes the fire history over (no double count).
-- No engine: terrain, the plan and the walks are stubs.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_shield_first.lua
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
local cpf    = require("cpathfinder")
local danger = require("danger")
local B      = require("builder")
local BP     = require("builder_pool")
local G      = require("goals")
local SF     = require("shield_first")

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

-- The plan stub: goals.refuel_wall_trip -> pill, gt, cost, walls.
local PLAN
G.refuel_wall_trip = function(state, world, mx, my)
  if not PLAN then return nil, 0, 0, {} end
  return PLAN.pill, 65, 4.1, PLAN.walls
end
-- The stop-point stub: nil = where the tank is.
local STOP
cpf.predict_stop = function(x, y) if STOP then return STOP[1], STOP[2] end return x, y end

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
local function last_log(pat)
  for i = #LOG, 1, -1 do if LOG[i]:find(pat) then return LOG[i] end end
  return nil
end

local BMX, BMY = 115, 140
local P15 = { mx = 111, my = 135, owner = "hostile", health = 15, anger = 0 }
local function mk(opts)
  opts = opts or {}
  local tx, ty = opts.tx or 116, opts.ty or 146
  local info = { tankx = math.floor(tx * 256 + 128), tanky = math.floor(ty * 256 + 128),
                 man_status = opts.man or C.LGM_INTANK, inboat = false,
                 trees = opts.trees or 20, carried_pills = 0, speed = opts.speed or 0,
                 direction = 0, mines = 0, shells = 0, armour = opts.armour or 20,
                 player_number = 0, objects = {} }
  local goal = { kind = opts.kind or "refuel_at_base", mx = BMX, my = BMY, target_id = 6 }
  local pill = { mx = P15.mx, my = P15.my, owner = "hostile", health = 15, anger = 0 }
  local pills = { [16] = pill }
  if opts.pill2 then pills[17] = opts.pill2 end
  local state = { tick = opts.tick or 200, goal = goal,
                  builder = { mode = "opportunistic", need_trees = 0 },
                  pf = { next_mx = -1, next_my = -1, status = "idle" },
                  perc = { threat_at_tank = 0, enemy_tanks = {}, pill_threats = {} } }
  local b5 = { mx = BMX, my = BMY, owner = "friendly" }
  local world = { pills = pills, bases = { [6] = b5 }, pill_at = {},
                  base_at = { [BMY * 256 + BMX] = { id = 6, base = b5 } } }
  PLAN = nil
  if not opts.noplan then
    PLAN = { pill = opts.plan_pill or pill, walls = opts.walls or { { mx = 115, my = 139 } } }
  end
  return state, world, info, goal
end
local function reset()
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  C.SHIELD_WALL_BEFORE_PAD = true
  STOP = nil
end
local function tick(st, n) st.tick = st.tick + (n or 1) end

-- 1. knobs
print("1. knobs")
check("SHIELD_WALL_BEFORE_PAD default true", C.SHIELD_WALL_BEFORE_PAD == true)
check("PRESETS.keel false", C.PRESETS.keel and C.PRESETS.keel.SHIELD_WALL_BEFORE_PAD == false)
check("PRESETS.mast false", C.PRESETS.mast and C.PRESETS.mast.SHIELD_WALL_BEFORE_PAD == false)

-- 2. START
print("2. START")
do
  reset()
  local st, w, inf, goal = mk()
  local P = SF.active(st, w, inf, goal)
  check("rule on", P ~= nil)
  check("todo = plan wall (115,139)", P and P.todo.mx == 115 and P.todo.my == 139)
  if HAS_PRINT2 then
    check("START logged once with id 0.1",
          count_log("^SHIELD_WALL_FIRST_START t=200 id=0%.1 tank=%(116%.50,146%.50%) base=%(115,140%) pill=%(111,135%) walls=%(115,139%) armour=20 shells=0 trees=20 builder=in_tank dist=12%.08 standoff=ring r=8 from pill$") == 1,
          last_log("START"))
    check("WAIT logged with the same id", count_log("^SHIELD_WALL_FIRST_WAIT t=200 id=0%.1 waited=0 hold=no ") == 1,
          last_log("WAIT"))
    check("same tick: cached, no new lines", SF.active(st, w, inf, goal) == P and count_log("SHIELD_WALL_FIRST") == 2)
  end
  tick(st)
  SF.active(st, w, inf, goal)
  if HAS_PRINT2 then
    check("no change: no new WAIT", count_log("SHIELD_WALL_FIRST_WAIT") == 1)
  end
  inf.man_status = 2
  tick(st)
  SF.active(st, w, inf, goal)
  if HAS_PRINT2 then
    check("builder out: WAIT builder=out2", count_log("SHIELD_WALL_FIRST_WAIT t=202 id=0%.1 waited=2 .*builder=out2") == 1,
          last_log("WAIT"))
  end
end

-- 3. set_mode / decide
print("3. set_mode and decide")
do
  reset()
  local st, w, inf, goal = mk()
  B.set_mode(st, w, inf, goal)
  local b = st.builder
  check("b.mode base_shield", b.mode == "base_shield", b.mode)
  check("wall_target (115,139)", b.wall_target and b.wall_target.mx == 115 and b.wall_target.my == 139)
  local saved = BP.rung
  BP.rung = function() return nil end
  local c = B.decide(st, w, inf, st.tick)
  BP.rung = saved
  check("decide: BUILD on (115,139)", c and c.action == BUILDMODE_BUILD and c.x == 115 and c.y == 139,
        c and (c.action .. "@" .. c.x .. "," .. c.y))
  reset()
  C.SHIELD_WALL_BEFORE_PAD = false
  st, w, inf, goal = mk()
  B.set_mode(st, w, inf, goal)
  check("knob off: not base_shield", st.builder.mode ~= "base_shield", st.builder.mode)
  check("knob off: no line", count_log("SHIELD_WALL_FIRST") == 0)
end

-- 4. hold
print("4. hold")
do
  reset()
  local st, w, inf, goal = mk()
  local P = SF.active(st, w, inf, goal)
  check("12 away, still: drive", SF.hold(st, inf, P) == false)
  inf.tankx, inf.tanky = 114 * 256 + 128, 142 * 256 + 128   -- 7.6 from the pill centre
  check("in range: brake", SF.hold(st, inf, P) == true)
  inf.tankx, inf.tanky = 116 * 256 + 128, 143 * 256 + 128   -- 9.4 away
  inf.speed = 32
  STOP = { 114 * 256 + 128, 142 * 256 + 128 }               -- 7.6 away: in range
  check("stop point in range: brake", SF.hold(st, inf, P) == true)
  STOP = { 116 * 256 + 128, 144 * 256 + 128 }               -- 10.3 away
  check("stop point out of range: drive", SF.hold(st, inf, P) == false)
  tick(st)
  STOP = { 114 * 256 + 128, 142 * 256 + 128 }
  SF.hold(st, inf, P)
  tick(st)
  SF.active(st, w, inf, goal)
  if HAS_PRINT2 then
    check("WAIT hold=<tank point> after a brake", count_log("SHIELD_WALL_FIRST_WAIT t=202 id=0%.1 waited=2 hold=%(116%.50,143%.50%)") == 1,
          last_log("WAIT"))
  end
end

-- 5. UP, refuel, END refuelled
print("5. UP and END refuelled")
do
  reset()
  local st, w, inf, goal = mk()
  SF.active(st, w, inf, goal)
  SF.track(st, w, inf, goal)
  -- out of range: an armour drop is not counted
  inf.armour = 15
  tick(st); SF.track(st, w, inf, goal)
  TER[139 * 256 + 115] = C.T_BUILDING
  tick(st, 105)
  inf.tankx, inf.tanky = 115 * 256 + 128, 143 * 256 + 168
  local P = SF.active(st, w, inf, goal)
  check("walls up: rule off", P == nil)
  if HAS_PRINT2 then
    check("UP logged: wait 106", count_log("^SHIELD_WALL_FIRST_UP t=306 id=0%.1 base=%(115,140%) pill=%(111,135%) walls=%(115,139%) wait=106 ") == 1,
          last_log("UP"))
  end
  -- in range: an armour drop counts
  inf.tankx, inf.tanky = 115 * 256 + 128, 141 * 256 + 128
  inf.armour = 10
  tick(st); SF.track(st, w, inf, goal)
  check("hit in range counted", st._swf_use and st._swf_use.hits == 1, st._swf_use and st._swf_use.hits)
  inf.tankx, inf.tanky = 115 * 256 + 128, 140 * 256 + 128
  tick(st); SF.track(st, w, inf, goal)
  inf.armour = 15
  tick(st); SF.track(st, w, inf, goal)
  check("on the base, armour up: use still open", st._swf_use ~= nil and count_log("SHIELD_WALL_FIRST_END") == 0)
  goal.kind = "none"
  tick(st); SF.track(st, w, inf, goal)
  if HAS_PRINT2 then
    check("END outcome=refuelled hits=1 armour=15 armour_start=20",
          count_log("^SHIELD_WALL_FIRST_END t=%d+ id=0%.1 base=%(115,140%) pill=%(111,135%) outcome=refuelled hits=1 armour=15 armour_start=20 up=106 ") == 1,
          last_log("END"))
  end
  check("use closed", st._swf_use == nil)
end

-- 6. SKIP
print("6. SKIP")
local function skip_case(name, opts, why, prep)
  reset()
  local st, w, inf, goal = mk(opts)
  if prep then prep(st, w, inf, goal) end
  local P = SF.active(st, w, inf, goal)
  check(name .. ": rule off", P == nil)
  if HAS_PRINT2 then
    check(name .. ": SKIP why=" .. why, count_log("^SHIELD_WALL_FIRST_SKIP t=200 base=%(115,140%) pill=%(111,135%) .* why=" .. why) == 1,
          last_log("SKIP"))
  end
  check(name .. ": no START", count_log("SHIELD_WALL_FIRST_START") == 0)
  tick(st)
  SF.active(st, w, inf, goal)
  if HAS_PRINT2 then
    check(name .. ": once per trip", count_log("SHIELD_WALL_FIRST_SKIP") == 1)
  end
end
skip_case("builder dead", { man = C.LGM_DEAD }, "no_builder")
skip_case("1 tree", { trees = 1 }, "no_trees")
skip_case("tank in range", { tx = 114, ty = 142 }, "in_range")
skip_case("river wall", {}, "river_wall", function() TER[139 * 256 + 115] = C.T_RIVER end)
skip_case("plan for another pill", { plan_pill = { mx = 120, my = 140 } }, "plan_other_pill")
skip_case("no plan", { noplan = true }, "no_plan")
skip_case("walls standing", {}, "walls_standing", function() TER[139 * 256 + 115] = C.T_BUILDING end)
do
  reset()
  local st, w, inf, goal = mk({ pill2 = { mx = 118, my = 134, owner = "hostile", health = 15, anger = 0 } })
  check("2 pills reach the base: off", SF.active(st, w, inf, goal) == nil)
  check("2 pills: no line", count_log("SHIELD_WALL_FIRST") == 0)
  reset()
  st, w, inf, goal = mk()
  w.pills = {}
  check("no pill: off, no line", SF.active(st, w, inf, goal) == nil and count_log("SHIELD_WALL_FIRST") == 0)
  reset()
  st, w, inf, goal = mk({ kind = "flee_to_base" })
  check("flee_to_base: off", SF.active(st, w, inf, goal) == nil)
end

-- 7. gave up: no dispatch
print("7. gave up: no dispatch")
do
  reset()
  local st, w, inf, goal = mk()
  SF.active(st, w, inf, goal)
  tick(st, C.BSV2_NO_REACH_WAIT_GT - 1)
  check("waiting below the limit: on", SF.active(st, w, inf, goal) ~= nil)
  tick(st)
  check("at the limit: off", SF.active(st, w, inf, goal) == nil)
  if HAS_PRINT2 then
    check("END outcome=gave_up:no_dispatch", count_log("^SHIELD_WALL_FIRST_END .* outcome=gave_up:no_dispatch ") == 1,
          last_log("END"))
  end
  tick(st)
  check("stays off this trip", SF.active(st, w, inf, goal) == nil)
end

-- 8. builder dies during the wait
print("8. builder died")
do
  reset()
  local st, w, inf, goal = mk()
  SF.active(st, w, inf, goal)
  inf.man_status = C.LGM_DEAD
  tick(st)
  check("off", SF.active(st, w, inf, goal) == nil)
  if HAS_PRINT2 then
    check("END outcome=builder_died", count_log("^SHIELD_WALL_FIRST_END .* outcome=builder_died ") == 1, last_log("END"))
  end
end

-- 9. tank dies
print("9. tank died")
do
  reset()
  local st, w, inf, goal = mk()
  SF.active(st, w, inf, goal)
  inf.armour = 0
  SF.on_death(st, inf)
  if HAS_PRINT2 then
    check("END outcome=tank_died armour=0", count_log("^SHIELD_WALL_FIRST_END .* outcome=tank_died hits=0 armour=0 ") == 1,
          last_log("END"))
  end
  SF.on_death(st, inf)
  if HAS_PRINT2 then
    check("one END only", count_log("SHIELD_WALL_FIRST_END") == 1)
  end
end

-- 10. the goal changes before the base
print("10. left before the base")
do
  reset()
  local st, w, inf, goal = mk()
  SF.active(st, w, inf, goal)
  goal.mx = 110; goal.my = 138
  tick(st); SF.track(st, w, inf, goal)
  if HAS_PRINT2 then
    check("END outcome=left_unrefuelled", count_log("^SHIELD_WALL_FIRST_END .* outcome=left_unrefuelled ") == 1,
          last_log("END"))
  end
end

-- 11. the pill is too angry (base_shield_v2.pill_angry_skip, the
-- BASE_SHIELD_ANGRY_SKIP start gate): no wall-first send, no drive-in
-- (bsv2_shield_e_angry: the builder died twice on the wall square)
print("11. angry pill: no send")
do
  local BSV2 = require("base_shield_v2")
  local real = BSV2.pill_angry_skip
  BSV2.pill_angry_skip = function() return true, 6, "model", 6, "model", 50 end
  reset()
  local st, w, inf, goal = mk()
  local P = SF.active(st, w, inf, goal)
  check("angry: rule off", P == nil)
  check("angry: no START", count_log("SHIELD_WALL_FIRST_START") == 0)
  if HAS_PRINT2 then
    check("angry: SKIP why=angry", count_log("^SHIELD_WALL_FIRST_SKIP t=200 base=%(115,140%) pill=%(111,135%) .* why=angry$") == 1,
          last_log("SKIP"))
    check("angry: BASE_SHIELD_ANGRY_SKIP logged", count_log("^BASE_SHIELD_ANGRY_SKIP t=200 base=%(115,140%) pill=%(111,135%)") == 1,
          last_log("ANGRY"))
  end
  check("angry: base blocked for refuel", G.refuel_pad_blocked(st, BMX, BMY))
  check("angry: refuel goal drop marked", st._bsv2_leave and st._bsv2_leave.mx == BMX and st._bsv2_leave.why == "angry")
  check("angry: goal dropped next think", BSV2.leave_drops_goal(st, goal, st.tick) ~= nil)
  tick(st)
  B.set_mode(st, w, inf, goal)
  check("angry: builder not sent (no base_shield mode)", st.builder.mode ~= "base_shield", st.builder.mode)
  check("angry: no START later in the trip", count_log("SHIELD_WALL_FIRST_START") == 0)
  -- calm: today's wall-first send
  BSV2.pill_angry_skip = function() return false, 100, "model" end
  reset()
  st, w, inf, goal = mk()
  check("calm: rule on", SF.active(st, w, inf, goal) ~= nil)
  check("calm: base not blocked", not G.refuel_pad_blocked(st, BMX, BMY))
  -- the pill turns angry during the wait, builder still in the tank: END
  tick(st)
  BSV2.pill_angry_skip = function() return true, 6, "engine", 6, "engine", 50 end
  check("angry in the wait, builder in: rule off", SF.active(st, w, inf, goal) == nil)
  if HAS_PRINT2 then
    check("END outcome=gave_up:angry", count_log("^SHIELD_WALL_FIRST_END .* outcome=gave_up:angry ") == 1,
          last_log("END"))
  end
  check("angry in the wait: base blocked", G.refuel_pad_blocked(st, BMX, BMY))
  -- builder already sent when the pill turns angry: no recall, the use goes on
  BSV2.pill_angry_skip = function() return false, 100, "model" end
  reset()
  st, w, inf, goal = mk()
  SF.active(st, w, inf, goal)
  inf.man_status = 2
  tick(st)
  BSV2.pill_angry_skip = function() return true, 6, "engine", 6, "engine", 50 end
  check("angry, builder out: use goes on", SF.active(st, w, inf, goal) ~= nil)
  check("angry, builder out: no END", count_log("SHIELD_WALL_FIRST_END") == 0)
  BSV2.pill_angry_skip = real
end

-- 12. the wall-first wall's hits on the drive in (base_shield_v2.track
-- from the wall up until the pad loop): the loop meets a known count.
print("12. hits on the wall-first wall before the pad")
do
  local V2 = require("base_shield_v2")
  local QR = require("quick_repair")
  local FIRE
  local real_pnf, real_land, real_exact = QR.pill_next_fire, V2.land_square, V2.exact_sim
  QR.pill_next_fire = function(p, info, now, x) return (FIRE or now) + 100, 100, FIRE end
  local WK = 139 * 256 + 115
  V2.land_square = function() return WK, 8 end
  V2.exact_sim = function() return true end
  local function run(sched, bss)
    reset()
    C.BASE_SHIELD_V2_SCHED = sched
    local st, w, inf, goal = mk()
    st._bsv2_hits = nil
    st.perc.pill_threats = { { pill = w.pills[16], id = 16, dist = 7 } }
    SF.active(st, w, inf, goal)
    TER[WK] = C.T_BUILDING
    tick(st)
    SF.active(st, w, inf, goal)            -- the wall stands: UP
    local use = st._swf_use
    if bss then st._bss = {} end
    FIRE = nil
    tick(st); SF.track(st, w, inf, goal)   -- full wall seen: 0
    TER[WK] = C.T_HALFBUILD
    tick(st); SF.track(st, w, inf, goal)   -- first hit: half wall, 1
    FIRE = st.tick + 1
    tick(st); SF.track(st, w, inf, goal)   -- a fire: lands on the wall, 2
    return st, use, w, inf
  end
  local st, use, w, inf = run(true)
  check("UP: use.walls set", use and use.walls and use.walls[1].mx == 115)
  check("2 hits before the pad: count 2, not -1", V2.hits_tab(st)[WK] == 2, V2.hits_tab(st)[WK])
  check("hits left: wall life - 2", V2.hits_left(st, 115, 139) == C.BSV2_WALL_LIFE - 2, V2.hits_left(st, 115, 139))
  -- the pad loop takes over: the same fire is not counted again
  local X = require("live_physics").context(inf, {})
  local L = { bmx = BMX, bmy = BMY, walls = { { mx = 115, my = 139 } }, pill = { mx = P15.mx, my = P15.my } }
  st._bss = L
  tick(st); V2.track(st, w, inf, L, st.tick, X)
  check("loop start, same fire: still 2", V2.hits_tab(st)[WK] == 2, V2.hits_tab(st)[WK])
  check("loop start: fire history handed over", L.v2 and L.v2.f1 == FIRE, L.v2 and L.v2.f1)
  tick(st, 50); FIRE = st.tick
  V2.track(st, w, inf, L, st.tick, X)
  check("loop: the next fire is hit 3", V2.hits_tab(st)[WK] == 3, V2.hits_tab(st)[WK])
  local st2 = run(false)
  check("BASE_SHIELD_V2_SCHED off: no count (old: unknown)", not (st2._bsv2_hits and st2._bsv2_hits[WK]))
  local st3 = run(true, true)
  check("pad loop open (state._bss): the loop counts, not shield_first",
        not (st3._bsv2_hits and st3._bsv2_hits[WK]))
  C.BASE_SHIELD_V2_SCHED = true
  QR.pill_next_fire, V2.land_square, V2.exact_sim = real_pnf, real_land, real_exact
end

C.SHIELD_WALL_BEFORE_PAD = true
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
