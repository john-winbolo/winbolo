-- =========================================================================
-- test_dead_support.lua -- standalone unit tests (2026-12-14) for
-- dead_support.lua: C.DEFEND_DEAD_SUPPORT support heat (4 shots, then the
-- repair ask) and C.DEFEND_SWEEP_HEAT (a fast enemy run at our dead pill ->
-- heat the live pill that covers it best). Also the dead-pill defend running
-- attack.defend_heat_steer (neighbour heat).
-- g18 layout: our dead pill #14 at (126,136). No engine: LOS is a stub.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_dead_support.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end

local LOG = {}
_G.print2 = nil   -- the game has no global print2: modules must require it
-- Modules call require("print2") (a callable table): capture it too.
package.loaded["print2"] = setmetatable({}, { __call = function(_, s) LOG[#LOG + 1] = s end })
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end

_G.KEY_TURNLEFT, _G.KEY_TURNRIGHT, _G.KEY_FASTER, _G.KEY_SLOWER, _G.KEY_SHOOT =
  _G.KEY_TURNLEFT or 0x04, _G.KEY_TURNRIGHT or 0x08, _G.KEY_FASTER or 0x10,
  _G.KEY_SLOWER or 0x20, _G.KEY_SHOOT or 0x01
_G.KEY_MORERANGE = _G.KEY_MORERANGE or 0x40
_G.KEY_LESSRANGE = _G.KEY_LESSRANGE or 0x80

local C  = require("constants")
local U  = require("util")
local A  = require("attack")
local DS = require("dead_support")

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
local function logged(pat)
  for _, l in ipairs(LOG) do if l:find(pat, 1, true) then return l end end
  return nil
end

local function los_clear() return true end
local PMX, PMY = 126, 136

local function mk_info(tmx, tmy)
  return { tankx = U.m2w(tmx or 127), tanky = U.m2w(tmy or 134), gunrange = 14,
           shells = 40, armour = 40, speed = 0, direction = 0, inboat = false,
           man_status = C.LGM_INTANK, trees = 10 }
end
local function live(mx, my, hp, anger)
  return { mx = mx, my = my, owner = "friendly", health = hp or 15, anger = anger or 0 }
end
local function dead()
  return { mx = PMX, my = PMY, owner = "friendly", health = 0, _died_tick = 700 }
end
local function pill_at(pills)
  local t = {}
  for id, p in pairs(pills) do
    local k = p.my * 256 + p.mx
    t[k] = t[k] or {}
    t[k][#t[k] + 1] = { id = id, pill = p }
  end
  return t
end
-- Enemy tank at world position (wx, wy) moving (vx, vy) wu per brain tick,
-- with the 3-tick-old position perception keeps.
local function enemy(id, wx, wy, vx, vy)
  return { id = id, mx = bit.rshift(wx, 8), my = bit.rshift(wy, 8), wx = wx, wy = wy,
           vx = vx, vy = vy, p3x = wx - 3 * vx, p3y = wy - 3 * vy }
end

-- ── Sweep detection ────────────────────────────────────────────────────
print("== sweep detect ==")
do
  local W = { pills = { [14] = dead(), [3] = live(130, 136) } }
  local px, py = U.m2w(PMX), U.m2w(PMY)
  -- 6 tiles east of #14, driving west at 12 wu/tick, straight at it.
  local st = { perc = { enemy_tanks = { enemy(3, px + 6 * 256, py, -12, 0) } } }
  local sw = DS.sweep_detect(st, W)
  check("fast, heading at the dead pill, 6 tiles -> sweep", sw and sw.dead_id == 14, sw)
  st.perc.enemy_tanks = { enemy(3, px + 6 * 256, py, -6, 0) }
  check("slow creep (6 < 8) -> none", DS.sweep_detect(st, W) == nil)
  st.perc.enemy_tanks = { enemy(3, px + 6 * 256, py, 12, 0) }
  check("driving away -> none", DS.sweep_detect(st, W) == nil)
  st.perc.enemy_tanks = { enemy(3, px + 6 * 256, py, -12, 6) }
  check("heading 27 deg off -> none", DS.sweep_detect(st, W) == nil)
  st.perc.enemy_tanks = { enemy(3, px + 10 * 256, py, -12, 0) }
  check("10 tiles out (> DEFEND_DEAD_PILL_ENEMY_TILES 8) -> none", DS.sweep_detect(st, W) == nil)
  local W2 = { pills = { [14] = live(PMX, PMY) } }
  st.perc.enemy_tanks = { enemy(3, px + 6 * 256, py, -12, 0) }
  check("live pill never triggers", DS.sweep_detect(st, W2) == nil)
  local W3 = { pills = { [14] = dead() } }
  W3.pills[14].owner = "hostile"
  check("enemy dead pill never triggers", DS.sweep_detect(st, W3) == nil)
  C.DEFEND_SWEEP_HEAT = false
  check("knob off -> none", DS.sweep_detect({ perc = { enemy_tanks = { enemy(3, px + 6 * 256, py, -12, 0) } } }, W) == nil)
  C.DEFEND_SWEEP_HEAT = true
end

-- ── Sweep pick ─────────────────────────────────────────────────────────
print("== sweep pick ==")
do
  local px, py = U.m2w(PMX), U.m2w(PMY)
  local E = enemy(3, px + 6 * 256, py, -12, 0)   -- run in along y=136 from x=132
  local pills = {
    [14] = dead(),
    [3]  = live(129, 139),          -- covers the whole run-in
    [5]  = live(123, 136, 15),      -- covers 6 of the 7 path points
    [6]  = live(150, 150),          -- covers nothing
    [7]  = live(129, 133, 15, 0.8), -- covers it but already hot
  }
  local W = { pills = pills }
  local st = { perc = { enemy_tanks = { E } } }
  local sw = DS.sweep_detect(st, W)
  local ok, rej = DS.sweep_pick(st, W, mk_info(), sw, 1000, los_clear)
  check("best = most of the path covered (#3)", ok[1] and ok[1].id == 3, ok[1] and ok[1].id)
  check("#3 covers all 7 points", ok[1] and ok[1].cov == 7 and ok[1].npts == 7, ok[1] and ok[1].cov)
  check("#5 second (covers less)", ok[2] and ok[2].id == 5 and ok[2].cov < 7, ok[2] and ok[2].id)
  check("#6 rejected no_cover", rej[6] == "no_cover", rej[6])
  check("#7 rejected already_hot", rej[7] == "already_hot", rej[7])
  check("no near-enemy cap: #3 4 shots", ok[1] and ok[1].shots == 4, ok[1] and ok[1].shots)
  -- Tie on cover -> less anger, then more hp.
  pills[5] = live(129, 139, 15, 0.34)   -- same square cover as #3, angrier
  ok = DS.sweep_pick(st, W, mk_info(), sw, 1000, los_clear)
  check("same cover: less anger wins (#3)", ok[1] and ok[1].id == 3, ok[1] and ok[1].id)
  pills[5] = live(129, 139, 10, 0)
  pills[3] = live(129, 139, 13, 0)
  ok = DS.sweep_pick(st, W, mk_info(), sw, 1000, los_clear)
  check("same cover + anger: more hp wins (#3 13 > #5 10)", ok[1] and ok[1].id == 3, ok[1] and ok[1].id)
  local ok2, rej2 = DS.sweep_pick(st, W, mk_info(), sw, 1000, los_clear, { [3] = true })
  check("skip list: #3 done this sweep", rej2[3] == "done_this_sweep" and ok2[1] and ok2[1].id == 5)
  pills[3] = live(129, 139, 5)
  local _, rej3 = DS.sweep_pick(st, W, mk_info(), sw, 1000, los_clear)
  check("hp 5 -> rejected hp", rej3[3] == "hp", rej3[3])
  local _, rej4 = DS.sweep_pick(st, W, mk_info(), sw, 1000, function() return false end)
  check("no LOS -> rejected no_los", rej4[5] == "no_los", rej4[5])
  local _, rej5 = DS.sweep_pick(st, W, mk_info(100, 100), sw, 1000, los_clear)
  check("tank far -> rejected out_of_gun_range", rej5[5] == "out_of_gun_range", rej5[5])
end

-- ── Sweep steer: SWEEP_HEAT line, volley starts, none logged ──────────
print("== sweep steer ==")
do
  local px, py = U.m2w(PMX), U.m2w(PMY)
  local pills = { [14] = dead(), [3] = live(129, 139) }
  local W = { pills = pills }
  W.pill_at = pill_at(pills)
  local st = { tick = 1000, perc = { enemy_tanks = { enemy(3, px + 6 * 256, py, -12, 0) } } }
  local goal = { kind = "explore" }
  local k = DS.steer(st, W, mk_info(), goal, 1000, los_clear)
  check("sweep: volley keys returned", k ~= nil, k)
  check("sweep: SWEEP_HEAT line names dead, enemy, pill", logged("SWEEP_HEAT t=1000 dead=pill#14@(126,136) enemy=#3") ~= nil
    and logged("-> heat pill#3{cov=") ~= nil)
  check("sweep: volley on the container, not the goal", st._ds_g and st._ds_g._heat_pid == 3 and goal._heat_pid == nil)
  check("sweep: _heat_active marked ds", st._heat_active and st._heat_active.ds == true)
  -- The reaper leaves it alone.
  A.heat_pill_reap(st, W, mk_info(), goal, 1001)
  check("reaper: keeps the dead_support volley", st._heat_active ~= nil and st._ds_g._heat_pid == 3)
  -- A take_cover goal aborts it.
  DS.steer(st, W, mk_info(), { kind = "take_cover" }, 1002, los_clear)
  check("take_cover aborts the volley", st._ds_g._heat_pid == nil and st._heat_active == nil)
  -- No pill qualifies -> none logged.
  local pills2 = { [14] = dead(), [6] = live(150, 150) }
  local W2 = { pills = pills2, pill_at = pill_at(pills2) }
  local st2 = { tick = 1000, perc = { enemy_tanks = { enemy(3, px + 6 * 256, py, -12, 0) } } }
  LOG = {}
  local k2 = DS.steer(st2, W2, mk_info(), goal, 1000, los_clear)
  check("none: no keys", k2 == nil)
  check("none: SWEEP_HEAT ... none (#6:no_cover)", logged("-> none (#6:no_cover)") ~= nil, LOG[1])
  C.DEFEND_SWEEP_HEAT, C.DEFEND_DEAD_SUPPORT = false, false
  check("both knobs off: nothing", DS.steer({ perc = st.perc }, W, mk_info(), goal, 1000, los_clear) == nil)
  C.DEFEND_SWEEP_HEAT, C.DEFEND_DEAD_SUPPORT = true, true
end

-- ── Support heat: placed -> 4 shots -> repair ask ─────────────────────
print("== support heat ==")
do
  local pills = { [14] = dead() }
  local W = { pills = pills, pill_at = pill_at(pills) }
  -- Enemy parked 5 tiles off (not a sweep: speed 0).
  local E = { id = 3, mx = 131, my = 136, wx = U.m2w(131), wy = U.m2w(136), vx = 0, vy = 0 }
  local st = { tick = 1000, perc = { enemy_tanks = { E } } }
  st.goal = { kind = "defend_pill", dead_pill = true, target_id = 14, mx = PMX, my = PMY,
              pill_mx = PMX, pill_my = PMY }
  DS.note_send(st, 124, 133, { id = 14, dead = true })
  check("note_send: pending", st._ds_pending and st._ds_pending.mx == 124)
  DS.note_send(st, 1, 1, { id = 9 })
  check("note_send: not a dead entry -> ignored", st._ds_pending.mx == 124)
  -- Builder still out: placed pill noticed, heat waits.
  pills[20] = live(124, 133, 15, 0)
  W.pill_at = pill_at(pills)
  local info = mk_info(); info.man_status = 1
  LOG = {}
  local k = DS.steer(st, W, info, st.goal, 1000, los_clear)
  check("placed: DEFEND_DEAD_SUPPORT placed line", logged("DEFEND_DEAD_SUPPORT t=1000 placed pill#20@(124,133) for dead pill#14") ~= nil)
  check("builder out: no heat yet", k == nil and logged("wait (builder_out)") ~= nil)
  -- Builder back: 4 shots.
  info.man_status = C.LGM_INTANK
  k = DS.steer(st, W, info, st.goal, 1001, los_clear)
  check("builder in: volley starts", k ~= nil and st._ds_g._heat_pid == 20)
  check("4 shots", st._ds_g._heat_shots == 4, st._ds_g._heat_shots)
  -- 4 hits land: hp 15 -> 11.
  pills[20].health = 11
  info.shells = 36
  local k2 = DS.steer(st, W, info, st.goal, 1010, los_clear)
  check("hits landed: volley ends", k2 == nil and st._ds_g._heat_pid == nil)
  check("repair asked for pill #20", st._ds_repair and st._ds_repair.pid == 20)
  check("support entry heated", st._ds_sup[20].heated == 1010)
  -- Not heated twice.
  check("no second support volley", DS.steer(st, W, info, st.goal, 1200, los_clear) == nil)
  -- Repaired -> ask ends.
  pills[20].health = 15
  DS.steer(st, W, info, st.goal, 1300, los_clear)
  check("full again: repair ask cleared", st._ds_repair == nil)
  -- Cap: a pill at hp 10 gets the hp cap (2), and min(4, ...) holds.
  local st2 = { tick = 1000, perc = { enemy_tanks = { E } }, goal = st.goal,
                _ds_sup = { [21] = { mx = 124, my = 139, dead_id = 14, placed = 900 } } }
  pills[21] = live(124, 139, 10, 0)
  W.pill_at = pill_at(pills)
  local cand = DS.support_cand(st2, W, mk_info(), 1000, los_clear)
  check("hp 10 -> hp cap 2 shots", cand and cand.shots == 2, cand and cand.shots)
  -- Engaged support pill (enemy hit it now) is never heated.
  pills[21]._alarm_hits = { { t = 990 } }
  local c2, why = DS.support_cand(st2, W, mk_info(), 1000, los_clear)
  check("engaged support pill -> engaged_never_D", c2 == nil and why == "engaged_never_D", why)
end

-- ── The dead-pill defend runs the defend (neighbour) heat ─────────────
print("== dead-pill defend heat ==")
do
  local pills = { [14] = dead(), [3] = live(129, 139) }
  local W = { pills = pills }
  local E = { id = 3, mx = 131, my = 138 }
  local st = { tick = 1000, perc = { enemy_tanks = { E } } }
  local goal = { kind = "defend_pill", dead_pill = true, target_id = 14, mx = PMX, my = PMY }
  local k = A.defend_heat_steer(st, W, mk_info(), goal, 1000, los_clear)
  check("dead D: neighbour #3 heated", k ~= nil and goal._heat_pid == 3 and goal._heat_role == "N",
        goal._heat_pid)
  C.DEFEND_DEAD_SUPPORT = false
  local g2 = { kind = "defend_pill", dead_pill = true, target_id = 14, mx = PMX, my = PMY }
  st._heat_active = nil; st._heat_pill_retry = nil
  check("knob off: no heat on a dead-pill defend", A.defend_heat_steer(st, W, mk_info(), g2, 1000, los_clear) == nil)
  C.DEFEND_DEAD_SUPPORT = true
end

-- ── Support spot pick: defence of the dead pill only ──────────────────
print("== place pick ==")
do
  local B  = require("builder")
  local KO = require("builder_keepout")
  local o_ptc, o_ref, o_pl = B.place_tile_check, KO.refused, U.is_placeable
  local bad_ptc, bad_ko = {}, {}
  B.place_tile_check = function(_, _, _, mx, my) return bad_ptc[my * 256 + mx] end
  KO.refused = function(_, _, mx, my) return bad_ko[my * 256 + mx] or false end
  U.is_placeable = function(mx, my) return not (mx == 127 and my == 136) end
  local pills = { [14] = dead() }
  local W = { pills = pills, pill_at = pill_at(pills) }
  local px, py = U.m2w(PMX), U.m2w(PMY)
  -- Enemy parked 7 tiles east (a run-in along y=136).
  local st = { tick = 1000, perc = { enemy_tanks = { enemy(3, px + 7 * 256, py, 0, 0) } } }
  st.goal = { kind = "defend_pill", dead_pill = true, target_id = 14, mx = PMX, my = PMY,
              pill_mx = PMX, pill_my = PMY }
  local info = mk_info(126, 131); info.carried_pills = 1
  LOG = {}
  local pk = DS.place_pick(st, W, info, 1000)
  check("pick made", pk ~= nil and pk.dead == true and pk.id == 14)
  check("pick covers every run-in point", pk and pk.cov == pk.npts, pk and pk.cov)
  check("pick never the dead pill square", pk and not (pk.mx == PMX and pk.my == PMY))
  check("pick within ALARM_SUPPORT_RADIUS of the dead pill",
    pk and (pk.mx - PMX) ^ 2 + (pk.my - PMY) ^ 2 <= C.ALARM_SUPPORT_RADIUS ^ 2)
  check("PLACE_DEAD_SUPPORT line", logged("PLACE_DEAD_SUPPORT t=1000 dead=pill#14@(126,136) tile=") ~= nil)
  -- A refused tile (keep-out / trip_race) is skipped: the next best wins.
  local first = pk
  bad_ko[first.my * 256 + first.mx] = true
  st._ds_pick = nil
  local pk2 = DS.place_pick(st, W, info, 1001)
  check("keepout tile skipped", pk2 and not (pk2.mx == first.mx and pk2.my == first.my))
  -- The 9 best tiles refused: the pick still goes on down the list.
  local first2 = pk2
  local all = {}
  st._ds_pick = nil
  for i = 1, 9 do
    local p = DS.place_pick(st, W, info, 1001 + i)
    if not p then break end
    all[#all + 1] = p
    bad_ko[p.my * 256 + p.mx] = true
    st._ds_pick = nil
  end
  check("no cap: a pick after 9 refused tiles", #all == 9 and DS.place_pick(st, W, info, 1020) ~= nil, #all)
  bad_ko = {}
  -- Path danger on every tile -> none with the reason count.
  B.place_tile_check = function() return "man_path" end
  st._ds_pick = nil; LOG = {}
  check("all man_path -> none", DS.place_pick(st, W, info, 1002) == nil)
  check("none line counts man_path", logged("rejected{man_path=") ~= nil, LOG[1])
  B.place_tile_check = function(_, _, _, mx, my) return bad_ptc[my * 256 + mx] end
  -- No carried pill: no pick (never fetch one).
  info.carried_pills = 0; st._ds_pick = nil
  check("no carried pill -> nil", DS.place_pick(st, W, info, 1003) == nil)
  info.carried_pills = 1
  -- Not a dead-pill defend -> nil.
  st.goal = { kind = "attack_tank" }; st._ds_pick = nil
  check("no dead-pill defend -> nil", DS.place_pick(st, W, info, 1004) == nil)
  B.place_tile_check, KO.refused, U.is_placeable = o_ptc, o_ref, o_pl
end

-- ── REPO never moves a support pill during the dead-pill defend ───────
print("== repo guard ==")
do
  local G = require("goals")
  local st = { tick = 1000, _ds_sup = { [20] = { mx = 124, my = 133, dead_id = 14 } } }
  st.goal = { kind = "defend_pill", dead_pill = true, target_id = 14, pill_mx = PMX, pill_my = PMY }
  local pool = { { cost = 3, goal = { kind = "capture_pill", reposition = true, target_id = 20, mx = 124, my = 133 } },
                 { cost = 4, goal = { kind = "capture_pill", reposition = true, target_id = 3, mx = 133, my = 124 } },
                 { cost = 5, goal = { kind = "place_pill_strategic", mx = 1, my = 1 } } }
  G.defend_dead_wins_pass(st, pool)
  check("REPO of support pill #20 rejected (no dead row in pool)", pool[1].cost >= 1e29, pool[1].cost)
  check("REPO of another pill kept (no dead row)", pool[2].cost == 4, pool[2].cost)
  check("place kept (no dead row)", pool[3].cost == 5, pool[3].cost)
  st.goal = { kind = "explore" }
  pool[1].cost = 3
  G.defend_dead_wins_pass(st, pool)
  check("defend over: REPO of #20 allowed", pool[1].cost == 3, pool[1].cost)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
