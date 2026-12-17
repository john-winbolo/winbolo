-- =========================================================================
-- test_refuel_angry_pill_move.lua -- standalone unit tests (2026-12-11) for
-- C.REFUEL_ANGRY_PILL_MOVE (refuel_angry_move.lua, the builder.lua sustain
-- hook and the pin in both goals.lua refuel paths).
--
-- The tank refuels on pad P under base-shield cover from pill #1. When the
-- shield pill is angry (interval under the calm 100), the bot leaves for a
-- safer base when one exists: ours, padsafe, stock for us, no ally claim,
-- in reach (builder in: 15 straight-line tiles with a path; builder out:
-- BUILDER_POOL_LEASH of his job spot). The builder gets back in first.
-- Else it stays (REFUEL_ANGRY_STAY why=...).
--
-- Layout: pad P (#1) at (100,100), the tank on it; pill #1 at (101,103)
-- reaches P. Base Q (#2) at (QX,100); padsafe for QX >= 110 (9.5 tiles
-- from the pill > 8.71). Path costs: COST[1], COST[2] (1e30 = no path).
--
-- Run from this directory with the LuaJIT built beside the game:
--   D:/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_refuel_angry_pill_move.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, ...)
    local t = {}
    for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
    LOG[#LOG + 1] = table.concat(t)
  end })

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.BRAIN_DEBUG_MODE = true
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
local PX, PY = 100, 100
local QX, QY = 110, 100
local COST = { [1] = 0, [2] = 60 }
_G.cpf_dijkstra_lookup_by_kind = function(kind, x, y)
  if x == PX and y == PY then return COST[1] end
  if x == QX and y == QY then return COST[2] end
  return 1e30
end
_G.cpf_estimate_tank_travel_ticks = function() return 40 end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.cpf_cost_to = _G.cpf_cost_to or function() return 1e30 end
_G.cpf_set_config = _G.cpf_set_config or function() end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.cpf_dijkstra_trace_path_by_kind = _G.cpf_dijkstra_trace_path_by_kind or function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end  -- grass everywhere
setmetatable(_G, { __index = function(_, k)
  if k == "wsim_run" then return function() return {} end end
  if type(k) == "string" and k:match("^wsim_") then return function() return nil end end
end })

local C   = require("constants")
local U   = require("util")
local G   = require("goals")
local RAM = require("refuel_angry_move")
local AS  = require("ally_state")
AS.init()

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
local function log_has(pat)
  for i = 1, #LOG do if LOG[i]:find(pat, 1, true) then return LOG[i] end end
  return nil
end
local function log_count(pat)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find(pat, 1, true) then n = n + 1 end end
  return n
end
local function clear_log() for i = #LOG, 1, -1 do LOG[i] = nil end end

local X = { pill_attack_ticks = 100 }
local NOW = 5000
local QOWN, QOBS = "friendly", nil
local function mkworld()
  local q = { mx = QX, my = QY, owner = QOWN, health = 90, armour = 90, shells = 40, last_seen = NOW }
  if QOBS then
    q.obs_tick, q.obs_shells, q.obs_armour = NOW - 10, QOBS, QOBS
  end
  return { tanks = {}, pills = {
      [1] = { mx = 101, my = 103, owner = "hostile", health = 15, armour = 15 } },
    bases = {
      [1] = { mx = PX, my = PY, owner = "friendly", health = 90, armour = 90, shells = 40, last_seen = NOW },
      [2] = q } }
end
local JOB = nil       -- builder job spot {x, y}; nil = builder in the tank
local DEAD = false
local function mkstate()
  return { tick = NOW, cost_cache = {}, armour_target = 40, shell_target = 40,
    goal = { kind = "refuel_at_base", mx = PX, my = PY, target_id = 1 },
    _lgm_dispatch = JOB and { x = JOB[1], y = JOB[2], tick = NOW - 20 } or nil,
    perc = { friendly_pills_damaged = 0, attackable_pill_count = 0,
             neutral_base_count = 0, hostile_base_count = 0,
             friendly_base_count = 2, enemy_tanks = {}, pill_threats = {},
             dead_neutral_pill_count = 0, threat_at_tank = 0 } }
end
local function mkinfo()
  return { tankx = PX * 256 + 128, tanky = PY * 256 + 128,
    man_status = DEAD and C.LGM_DEAD or (JOB and C.LGM_MOVING or C.LGM_INTANK),
    man_x = JOB and (JOB[1] * 256 + 128) or nil, man_y = JOB and (JOB[2] * 256 + 128) or nil,
    trees = 6, shells = 14, mines = 0, armour = 10, player_number = 1 }
end
-- S: the sustain loop's state (state._bss) with a measured interval iv.
local function mkS(iv)
  return { bmx = PX, bmy = PY, walls = {}, set = {}, built = {},
           pill = { mx = 101, my = 103 }, v2 = { land = {}, iv = iv, f1 = NOW - 5 } }
end
local function setup(qx, c2, own, obs, job, dead)
  QX, COST[2], QOWN, QOBS, JOB, DEAD = qx, c2, own or "friendly", obs, job, dead or false
  AS.init()
end
-- One step; returns held, state, S.
local function step(iv, state, S)
  state = state or mkstate()
  S = S or mkS(iv)
  state._bss = S
  local held = RAM.step(state, mkworld(), mkinfo(), S, state.tick, X)
  return held, state, S
end
local function blocked(state, mx, my)
  return G.refuel_pad_blocked(state, mx, my)
end

print("knobs")
check("REFUEL_ANGRY_PILL_MOVE default true", C.REFUEL_ANGRY_PILL_MOVE == true, C.REFUEL_ANGRY_PILL_MOVE)
check("mast preset false", C.PRESETS.mast.REFUEL_ANGRY_PILL_MOVE == false, C.PRESETS.mast.REFUEL_ANGRY_PILL_MOVE)
check("keel preset false", C.PRESETS.keel.REFUEL_ANGRY_PILL_MOVE == false, C.PRESETS.keel.REFUEL_ANGRY_PILL_MOVE)
check("pad P padhit", G.refuel_pad_safe(mkworld(), PX, PY) == false)
check("Q at 10 tiles padsafe", G.refuel_pad_safe(mkworld(), 110, 100) == true)

print("angry")
check("iv 100 calm", RAM.angry(mkstate(), mkS(100), X, NOW) == false)
check("iv 99 angry", RAM.angry(mkstate(), mkS(99), X, NOW) == true)
check("iv 50 angry", RAM.angry(mkstate(), mkS(50), X, NOW) == true)

print("knob off")
local KNOB = C.REFUEL_ANGRY_PILL_MOVE
C.REFUEL_ANGRY_PILL_MOVE = false
setup(110, 60); clear_log()
local held, st, S = step(50)
check("off: no hold", held == false, held)
check("off: pad not blocked", not blocked(st, PX, PY))
check("off: no pin", st._refuel_angry == nil)
check("off: no log", #LOG == 0, LOG[1])
C.REFUEL_ANGRY_PILL_MOVE = KNOB

print("calm")
setup(110, 60); clear_log()
held, st = step(100)
check("calm: no hold", held == false, held)
check("calm: no block", not blocked(st, PX, PY))
check("calm: no log", #LOG == 0, LOG[1])

print("angry, safe base 10 tiles, builder in")
setup(110, 60); clear_log()
held, st, S = step(50)
check("move: hold", held == true, held)
check("move: pad blocked", blocked(st, PX, PY))
check("move: pin #2", st._refuel_angry and st._refuel_angry.id == 2, st._refuel_angry and st._refuel_angry.id)
check("move: pin until now + trip 40 + hold", st._refuel_angry and st._refuel_angry.until_t == NOW + 40 + C.BSV2_LEAVE_HOLD_GT,
      st._refuel_angry and st._refuel_angry.until_t)
local l = log_has("REFUEL_ANGRY_MOVE")
if HAS_PRINT2 then
  check("move: log", l and l:find("pad=(100,100) pill=(101,103) iv=50<100 -> base#2 @(110,100) dist=10.0", 1, true)
        and l:find(" leave", 1, true), l)
end
check("move: marks the pad for the goal drop (BSV2_LEAVE_DROP_GOAL)",
      st._bsv2_leave and st._bsv2_leave.mx == PX and st._bsv2_leave.my == PY
      and st._bsv2_leave.why == "angry_move", st._bsv2_leave and st._bsv2_leave.why)
do
  local BSV2 = require("base_shield_v2")
  local lv = BSV2.leave_drops_goal(st, { kind = "refuel_at_base", mx = PX, my = PY }, NOW + 1)
  check("move: init.lua goal check drops the refuel goal on the pad", lv ~= nil and lv.why == "angry_move")
  st._bsv2_leave = { mx = PX, my = PY, t = NOW, why = "angry_move" }
end
st.tick = NOW + 1; clear_log()
held = RAM.step(st, mkworld(), mkinfo(), S, NOW + 1, X)
check("move: still holds next tick (no repairs)", held == true, held)
check("move: no second log", #LOG == 0, LOG[1])
local old_until = S.angry_left
held = RAM.step(st, mkworld(), mkinfo(), S, old_until, X)
check("move: block ran out, still on pad: checks again (leaves again)",
      held == true and S.angry_left and S.angry_left > old_until, S.angry_left)

print("angry, iv 99 (just under calm)")
setup(110, 60); clear_log()
held, st = step(99)
check("iv 99: moves", held == true and st._refuel_angry ~= nil, held)

print("angry, no other base")
setup(110, 60, "hostile"); clear_log()
held, st, S = step(50)
check("not ours: stay", held == false, held)
check("not ours: no block", not blocked(st, PX, PY))
l = log_has("REFUEL_ANGRY_STAY")
if HAS_PRINT2 then
  check("not ours: why=no_safe_base", l and l:find("why=no_safe_base", 1, true), l)
end
S.v2.f1 = NOW + 50   -- a new fire: re-check, same answer
RAM.step(st, mkworld(), mkinfo(), S, NOW + 51, X)
if HAS_PRINT2 then
  check("not ours: logged once (on change)", log_count("REFUEL_ANGRY_STAY") == 1, log_count("REFUEL_ANGRY_STAY"))
end

print("angry, Q too far / padhit / no path")
setup(116, 60); clear_log()   -- 16 tiles
held, st = step(50)
check("16 tiles: stay", held == false and not blocked(st, PX, PY), held)
l = log_has("REFUEL_ANGRY_STAY")
if HAS_PRINT2 then
  check("16 tiles: why=no_safe_base far=1", l and l:find("why=no_safe_base", 1, true) and l:find("far=1", 1, true), l)
end
setup(115, 60); clear_log()   -- 15 tiles: counts
held, st = step(50)
check("15 tiles: moves", held == true and st._refuel_angry and st._refuel_angry.id == 2, held)
setup(108, 60); clear_log()   -- 8.6 tiles from the pill: padhit
held, st = step(50)
l = log_has("REFUEL_ANGRY_STAY")
if HAS_PRINT2 then
  check("padhit Q: stay", held == false and l and l:find("padhit=1", 1, true), l)
end
setup(110, 1e30); clear_log()
held, st = step(50)
l = log_has("REFUEL_ANGRY_STAY")
if HAS_PRINT2 then
  check("no path: stay", held == false and l and l:find("nopath=1", 1, true), l)
end

print("angry, Q ally-claimed")
setup(110, 60); clear_log()
AS.set_info(3, NOW, { goal = "refuel_at_base", target = "2" })
held, st = step(50)
check("ally: stay", held == false and not blocked(st, PX, PY), held)
l = log_has("REFUEL_ANGRY_STAY")
if HAS_PRINT2 then
  check("ally: why=ally_claimed", l and l:find("why=ally_claimed", 1, true), l)
end
AS.init()
AS.set_info(3, NOW, { goal = "refuel_at_base", target = "1" })   -- ally on our pad, not Q
held, st = step(50)
check("ally on another base: moves", held == true, held)
AS.init()

print("angry, Q low stock")
setup(110, 60, nil, 0); clear_log()
held, st = step(50)
check("low stock: stay", held == false and not blocked(st, PX, PY), held)
l = log_has("REFUEL_ANGRY_STAY")
if HAS_PRINT2 then
  check("low stock: why=low_stock", l and l:find("why=low_stock", 1, true), l)
end
setup(110, 60, nil, 40); clear_log()
held, st = step(50)
check("good stock seen: moves", held == true, held)

print("builder out")
setup(110, 60, nil, nil, { 102, 100 }); clear_log()   -- job 8 tiles from Q
held, st, S = step(50)
check("out near: hold (wait for him)", held == true, held)
check("out near: pad not blocked yet", not blocked(st, PX, PY))
check("out near: no pin yet", st._refuel_angry == nil)
l = log_has("REFUEL_ANGRY_MOVE")
if HAS_PRINT2 then
  check("out near: wait log", l and l:find("wait=builder_out", 1, true) and l:find("job=(102,100)", 1, true), l)
end
JOB = nil; clear_log()   -- he is back in
held = RAM.step(st, mkworld(), mkinfo(), S, NOW + 2, X)
check("back in: leave", held == true and blocked(st, PX, PY) and st._refuel_angry and st._refuel_angry.id == 2, held)
if HAS_PRINT2 then
  check("back in: leave log", log_has(" leave"), LOG[1])
end
setup(110, 60, nil, nil, { 96, 100 }); clear_log()    -- job 14 tiles from Q (rule B would take it)
held, st = step(50)
check("out far from job: stay", held == false and not blocked(st, PX, PY), held)
l = log_has("REFUEL_ANGRY_STAY")
if HAS_PRINT2 then
  check("out far: far=1", l and l:find("far=1", 1, true), l)
end

print("builder hold during the trip")
setup(110, 60); clear_log()
held, st, S = step(50)
clear_log()
check("trip: hold the builder", RAM.hold_builder(st, NOW + 1, 103, 100) == true)
if HAS_PRINT2 then
  check("trip: hold logged once", log_count("REFUEL_ANGRY_HOLD_BUILDER") == 1, log_count("REFUEL_ANGRY_HOLD_BUILDER"))
end
RAM.hold_builder(st, NOW + 2, 104, 100)
if HAS_PRINT2 then
  check("trip: no second hold log", log_count("REFUEL_ANGRY_HOLD_BUILDER") == 1, log_count("REFUEL_ANGRY_HOLD_BUILDER"))
end
check("trip: arrival frees the builder", RAM.hold_builder(st, NOW + 3, 110, 100) == false and st._refuel_angry == nil)
check("trip: no move, no hold", RAM.hold_builder(mkstate(), NOW, 100, 100) == false)
C.BSV2_LEAVE_DROP_GOAL = false
setup(110, 60); clear_log()
held, st = step(50)
check("drop-goal knob off: no pad mark", held == true and st._bsv2_leave == nil, st._bsv2_leave)
C.BSV2_LEAVE_DROP_GOAL = true

print("builder dead")
setup(110, 60, nil, nil, nil, true); clear_log()
held, st = step(50)
check("dead: leaves (no one to strand)", held == true and blocked(st, PX, PY), held)

print("pin")
local ps = { _refuel_angry = { id = 2, mx = 110, my = 100, until_t = NOW + 100 } }
check("pin: id", RAM.pin(ps, NOW, 100, 100) == 2)
check("pin: arrival clears", RAM.pin(ps, NOW, 110, 100) == nil and ps._refuel_angry == nil)
ps = { _refuel_angry = { id = 2, mx = 110, my = 100, until_t = NOW + 100 } }
check("pin: expiry clears", RAM.pin(ps, NOW + 100, 100, 100) == nil and ps._refuel_angry == nil)

-- Both goals.lua refuel paths: tank on P's neighbour (99,100), P cheap.
-- No pin: P. Pin #2: Q.
print("pin in the refuel picks")
local function pick(state)
  local pc1 = state and state.pool_cache and state.pool_cache[1]
  return pc1 and pc1.goal and pc1.goal.target_id or nil
end
local function run_finalize(pin)
  clear_log()
  local state, info, world = mkstate(), mkinfo(), mkworld()
  state.goal = { kind = "none" }
  info.tankx = 99 * 256 + 128
  state._refuel_angry = pin
  local ok, err = pcall(G.build_eval_queue, state, world, info)
  if ok then
    for _ = 1, 400 do
      ok, err = pcall(G.step_eval_queue, state, world, info)
      if not ok then break end
    end
  end
  if ok then ok, err = pcall(G.finalize_pools, state, world, info) end
  if not ok then return nil, err end
  return state
end
local function run_eval(pin)
  clear_log()
  local state, info, world = mkstate(), mkinfo(), mkworld()
  state.goal = { kind = "none" }
  info.tankx = 99 * 256 + 128
  state._refuel_angry = pin
  local ok, err = pcall(G.fill_pool_cache, state, world, info)
  if not ok then return nil, err end
  return state
end
_G.cpf_dijkstra_lookup_by_kind = function(kind, x, y)
  if x == 99 and y == 100 then return 0 end
  if x == PX and y == PY then return 5 end
  if x == QX and y == QY then return 60 end
  return 1e30
end
for _, path in ipairs({ { "pool1", run_finalize }, { "eval_refuel", run_eval } }) do
  local pname, run = path[1], path[2]
  setup(110, 60)
  local s1, err = run(nil)
  check(pname .. " no pin: runs", s1 ~= nil, err)
  check(pname .. " no pin: P", pick(s1) == 1, pick(s1))
  local s2 = run({ id = 2, mx = 110, my = 100, until_t = NOW + 300 })
  check(pname .. " pin: Q", pick(s2) == 2, pick(s2))
  if pname == "pool1" then
    if HAS_PRINT2 then
      check(pname .. " pin: log", log_has("REFUEL_ANGRY_PIN"), LOG[#LOG])
    end
  else
    if HAS_PRINT2 then
      check(pname .. " pin: chip", log_has("angrymove{pin #2}"), LOG[#LOG])
    end
  end
  C.REFUEL_ANGRY_PILL_MOVE = false
  local s3 = run({ id = 2, mx = 110, my = 100, until_t = NOW + 300 })
  check(pname .. " knob off: pin ignored", pick(s3) == 1, pick(s3))
  C.REFUEL_ANGRY_PILL_MOVE = KNOB
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
