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
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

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
  if HAS_PRINT2 then
    check("sweep: SWEEP_HEAT line names dead, enemy, pill", logged("SWEEP_HEAT t=1000 dead=pill#14@(126,136) enemy=#3") ~= nil
      and logged("-> heat pill#3{cov=") ~= nil)
  end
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
  if HAS_PRINT2 then
    check("none: SWEEP_HEAT ... none (#6:no_cover)", logged("-> none (#6:no_cover)") ~= nil, LOG[1])
  end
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
  if HAS_PRINT2 then
    check("placed: DEFEND_DEAD_SUPPORT placed line", logged("DEFEND_DEAD_SUPPORT t=1000 placed pill#20@(124,133) for dead pill#14") ~= nil)
    check("builder out: no heat yet", k == nil and logged("wait (builder_out)") ~= nil)
  end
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
-- No engine terrain here: every tile grass unless a check says otherwise.
U.ttype = function() return C.T_GRASS end
print("== place pick ==")
do
  local o_kp = C.DEFEND_DEAD_SUPPORT_KEEPOUT
  C.DEFEND_DEAD_SUPPORT_KEEPOUT = true   -- the keep-out cases below
  local B  = require("builder")
  local KO = require("builder_keepout")
  local o_ptc, o_chk, o_trip, o_pl = B.place_tile_check, KO.check, KO.trip, U.is_placeable
  local bad_ptc, bad_ko = {}, {}
  B.place_tile_check = function(_, _, _, mx, my) return bad_ptc[my * 256 + mx] end
  KO.check = function() return nil end
  KO.trip = function(_, _, mx, my) return bad_ko[my * 256 + mx] and { refuse = true } or nil end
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
  check("pick within DEFEND_DEAD_SUPPORT_MAX_DIST of the dead pill",
    pk and (pk.mx - PMX) ^ 2 + (pk.my - PMY) ^ 2 <= C.DEFEND_DEAD_SUPPORT_MAX_DIST ^ 2)
  if HAS_PRINT2 then
    check("PLACE_DEAD_SUPPORT line", logged("PLACE_DEAD_SUPPORT t=1000 dead=pill#14@(126,136) tile=") ~= nil)
  end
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
  if HAS_PRINT2 then
    check("none line counts man_path", logged("rejected{man_path=") ~= nil, LOG[1])
  end
  B.place_tile_check = function(_, _, _, mx, my) return bad_ptc[my * 256 + mx] end
  -- No carried pill: no pick (never fetch one).
  info.carried_pills = 0; st._ds_pick = nil
  check("no carried pill -> nil", DS.place_pick(st, W, info, 1003) == nil)
  info.carried_pills = 1
  -- Not a dead-pill defend -> nil.
  st.goal = { kind = "attack_tank" }; st._ds_pick = nil
  check("no dead-pill defend -> nil", DS.place_pick(st, W, info, 1004) == nil)
  B.place_tile_check, KO.check, KO.trip, U.is_placeable = o_ptc, o_chk, o_trip, o_pl
  C.DEFEND_DEAD_SUPPORT_KEEPOUT = o_kp
end

-- ── Close zone, ranking, approach, every carried pill (2026-12-14) ────
-- Andrew: "WEAK distance is way too far. build it closer to the spot in
-- green, and if it's too far have the defend_pill travel closer to where
-- the support will be built. and for goodness sake build all the pills in
-- tank there". g18p14 s4: the pick was (130,132), d_dead 5.7.
print("== close zone ==")
do
  check("HELM default: MAX_DIST 4, KEEPOUT true (Andrew 2026-12-14)",
    C.DEFEND_DEAD_SUPPORT_MAX_DIST == 4 and C.DEFEND_DEAD_SUPPORT_KEEPOUT == true)
  check("MAST preset: no KEEPOUT row (default true)", C.PRESETS.mast.DEFEND_DEAD_SUPPORT_KEEPOUT == nil)
  local o_kp = C.DEFEND_DEAD_SUPPORT_KEEPOUT
  C.DEFEND_DEAD_SUPPORT_KEEPOUT = true   -- the keep-out cases below
  local B  = require("builder")
  local KO = require("builder_keepout")
  local o_ptc, o_chk, o_trip, o_pl = B.place_tile_check, KO.check, KO.trip, U.is_placeable
  local bad_tgt, bad_trip = {}, {}
  B.place_tile_check = function() return nil end
  KO.check = function(_, _, mx, my)
    return bad_tgt[my * 256 + mx] and { on = "target" } or nil
  end
  KO.trip = function(_, _, mx, my) return bad_trip[my * 256 + mx] and { refuse = true } or nil end
  U.is_placeable = function() return true end
  local pills = { [14] = dead() }
  local W = { pills = pills, pill_at = pill_at(pills) }
  local px, py = U.m2w(PMX), U.m2w(PMY)
  -- g18p14 s4 t=845: p3 at (136,139) south-east, tank at (132,130).
  local st = { tick = 1000, perc = { enemy_tanks = { enemy(3, U.m2w(136), U.m2w(139), 0, 0) } } }
  st.goal = { kind = "defend_pill", dead_pill = true, target_id = 14, mx = PMX, my = PMY,
              pill_mx = PMX, pill_my = PMY }
  local info = mk_info(132, 130); info.carried_pills = 2
  LOG = {}
  local pk = DS.place_pick(st, W, info, 1000)
  local d = pk and math.sqrt((pk.mx - PMX) ^ 2 + (pk.my - PMY) ^ 2)
  check("close: pick made", pk ~= nil)
  check("close: d_dead <= MAX_DIST 4 (s4 pick was 5.7)", d and d <= 4, d)
  -- Fire range 8 > zone 4: every close tile covers the whole run-in here,
  -- so the next rule (nearest the dead pill) decides: a d=1 neighbour.
  check("close: full cover ties -> nearest the dead pill (d 1)", d and d == 1, d)
  if HAS_PRINT2 then
    check("close: log names max_dist and carry", logged("max_dist=4 carry=2") ~= nil, LOG[#LOG])
  end
  -- Ranking: same cover -> nearer the dead pill first.
  C.DEFEND_DEAD_SUPPORT_MAX_DIST = 1
  st._ds_pick = nil
  local pk1 = DS.place_pick(st, W, info, 1001)
  check("MAX_DIST 1: only the 4 neighbours", pk1 and math.abs(pk1.mx - PMX) + math.abs(pk1.my - PMY) == 1,
        pk1 and (pk1.mx .. "," .. pk1.my))
  C.DEFEND_DEAD_SUPPORT_MAX_DIST = 4
  -- Tile ranking by hand: no enemy (cov 0 everywhere) -> nearest the dead pill.
  local st0 = { tick = 1000, perc = { enemy_tanks = {} }, goal = st.goal }
  local pk0 = DS.place_pick(st0, W, info, 1002)
  check("no enemy: nearest the dead pill (d 1)", pk0 and math.abs(pk0.mx - PMX) + math.abs(pk0.my - PMY) == 1,
        pk0 and (pk0.mx .. "," .. pk0.my))
  -- Leash no longer drops a close tile: the tank far away -> approach.
  local far = mk_info(126, 156); far.carried_pills = 2   -- 20 tiles south: every tile > leash 11
  st._ds_pick = nil; st._ds_approach = nil; LOG = {}
  local pkf = DS.place_pick(st, W, far, 1003)
  check("far tank: nothing placeable now", pkf == nil)
  check("far tank: approach asked for the best close tile", st._ds_approach ~= nil
        and st._ds_approach.why == "leash" and st._ds_approach.d_dead <= 4,
        st._ds_approach and st._ds_approach.why)
  check("far tank: approach tile is a d 1 neighbour (rank, not the leash)", st._ds_approach
        and st._ds_approach.d_dead == 1, st._ds_approach and (st._ds_approach.mx .. "," .. st._ds_approach.my))
  if HAS_PRINT2 then
    check("far tank: log says approach", logged("approach=(") ~= nil, LOG[#LOG])
  end
  -- Trip refused on the best tile: the next one is placed now, the approach
  -- names the best.
  bad_trip[pk.my * 256 + pk.mx] = true
  st._ds_pick = nil; st._ds_approach = nil; LOG = {}
  local pkt = DS.place_pick(st, W, info, 1004)
  check("trip refused: another tile placed now", pkt and not (pkt.mx == pk.mx and pkt.my == pk.my))
  check("trip refused: approach to the best (ko_trip)", st._ds_approach and st._ds_approach.why == "ko_trip"
        and st._ds_approach.mx == pk.mx, st._ds_approach and st._ds_approach.why)
  if HAS_PRINT2 then
    check("trip refused: log counts ko_trip", logged("ko_trip=1") ~= nil, LOG[#LOG])
  end
  bad_trip = {}
  -- Enemy inside the keep-out radius of the tile: refused, no approach.
  bad_tgt[pk.my * 256 + pk.mx] = true
  st._ds_pick = nil; st._ds_approach = nil; LOG = {}
  local pkr = DS.place_pick(st, W, info, 1005)
  check("ko_target: tile refused", pkr and not (pkr.mx == pk.mx and pkr.my == pk.my))
  check("ko_target: never an approach target", st._ds_approach == nil)
  if HAS_PRINT2 then
    check("ko_target: log counts it", logged("ko_target=1") ~= nil, LOG[#LOG])
  end
  -- Knob DEFEND_DEAD_SUPPORT_KEEPOUT false: the keep-out is skipped.
  C.DEFEND_DEAD_SUPPORT_KEEPOUT = false
  st._ds_pick = nil
  local pkk = DS.place_pick(st, W, info, 1006)
  check("KEEPOUT false: the best tile again", pkk and pkk.mx == pk.mx and pkk.my == pk.my)
  C.DEFEND_DEAD_SUPPORT_KEEPOUT = true
  bad_tgt = {}
  -- Second pill: the sent (pending) tile is skipped, the cache dropped.
  st._ds_pick = nil
  local p1 = DS.place_pick(st, W, info, 1007)
  DS.note_send(st, p1.mx, p1.my, { id = 14, dead = true })
  check("note_send drops the pick cache", st._ds_pick == nil)
  info.carried_pills = 1
  local p2 = DS.place_pick(st, W, info, 1008)
  check("second pill: another close tile", p2 and not (p2.mx == p1.mx and p2.my == p1.my)
        and (p2.mx - PMX) ^ 2 + (p2.my - PMY) ^ 2 <= 16, p2 and (p2.mx .. "," .. p2.my))
  if HAS_PRINT2 then
    check("second pill: log counts pending", logged("pending=1") ~= nil, LOG[#LOG])
  end
  -- Forest: a harvest trip first, never a support tile (g18p14 s6).
  local o_tt = U.ttype
  U.ttype = function(mx, my)
    if mx == p2.mx and my == p2.my then return C.T_FOREST end
    return C.T_GRASS
  end
  st._ds_pick = nil; LOG = {}
  local p3 = DS.place_pick(st, W, info, 1009)
  check("forest tile skipped", p3 and not (p3.mx == p2.mx and p3.my == p2.my), p3 and (p3.mx .. "," .. p3.my))
  if HAS_PRINT2 then
    check("log counts forest", logged("forest=1") ~= nil, LOG[#LOG])
  end
  U.ttype = o_tt
  B.place_tile_check, KO.check, KO.trip, U.is_placeable = o_ptc, o_chk, o_trip, o_pl
  C.DEFEND_DEAD_SUPPORT_KEEPOUT = o_kp
end

-- ── Alarm trigger: the dead pill stays triggered with a support pill ──
print("== trigger with support ==")
do
  local AS = require("alarm_support")
  local pills = { [14] = dead(), [5] = live(129, 136) }   -- 3 tiles: support (4.5)
  local W = { pills = pills }
  local st = { goal = { kind = "defend_pill", dead_pill = true, target_id = 14,
                        mx = PMX, my = PMY, pill_mx = PMX, pill_my = PMY } }
  local a = AS.alarmed(st, W)
  check("dead pill with support: still triggered", a and a.by_id[14] and a.by_id[14].dead == true)
  local st2 = { _alarm_lvl = { [5] = "full" } }
  local pills2 = { [5] = live(129, 136), [6] = live(130, 136) }
  check("live pill with support: not triggered (as before)", AS.alarmed(st2, { pills = pills2 }) == nil)
end

-- ── Approach: the defend stay spot moves next to the support tile ─────
print("== approach stay spot ==")
do
  local G = require("goals")
  local o_trav, o_rng = G.tc_travel, G.tc_in_pill_range
  G.tc_travel = function() return 10 end
  G.tc_in_pill_range = function() return false end
  local o_tt = U.ttype
  U.ttype = function() return C.T_GRASS end
  local p = dead()
  local W = { pills = { [14] = p } }
  local goal = { kind = "defend_pill", dead_pill = true, target_id = 14, mx = PMX, my = PMY,
                 pill_mx = PMX, pill_my = PMY }
  local st = { tick = 1000, perc = {} }
  st._ds_approach = { mx = 129, my = 137, dead_id = 14, tick = 1000, why = "ko_trip",
                      trip = 7.6, d_dead = 3.2, cov = 9 }
  local info = mk_info(132, 130)
  LOG = {}
  local sx, sy, why = G.defend_stay_spot(st, W, info, goal, p, 1000)
  check("approach: why support_approach", why == "support_approach", why)
  check("approach: spot next to the tile", sx and math.max(math.abs(sx - 129), math.abs(sy - 137)) <= 1,
        sx and (sx .. "," .. sy))
  check("approach: never the dead pill square or the tile", sx and not (sx == PMX and sy == PMY)
        and not (sx == 129 and sy == 137))
  if HAS_PRINT2 then
    check("approach: DEAD_SUPPORT_APPROACH line", logged("DEAD_SUPPORT_APPROACH t=1000 dead=pill#14@(126,136) tile=(129,137) why=ko_trip") ~= nil, LOG[#LOG])
  end
  -- Held next tick (same tile), no new line.
  LOG = {}
  local sx2, sy2 = G.defend_stay_spot(st, W, info, goal, p, 1001)
  check("approach: held", sx2 == sx and sy2 == sy and #LOG == 0, #LOG)
  -- Approach over (stale): back to the normal stay rules (here_safe).
  st._ds_approach = nil
  -- (132,130) is 8.5 tiles out, past DEFEND_DEAD_GUARD_TILES: knob off.
  C.DEFEND_DEAD_GUARD_CLOSE = false
  local sx3, sy3, why3 = G.defend_stay_spot(st, W, info, goal, p, 1002)
  C.DEFEND_DEAD_GUARD_CLOSE = true
  check("approach over: here_safe again", why3 == "here_safe" and sx3 == 132 and sy3 == 130, why3)
  -- Knob off: ignored.
  st._ds_approach = { mx = 129, my = 137, dead_id = 14, tick = 1003, why = "leash" }
  C.DEFEND_DEAD_SUPPORT = false
  local _, _, why4 = G.defend_stay_spot(st, W, info, goal, p, 1003)
  check("knob off: no approach", why4 ~= "support_approach", why4)
  C.DEFEND_DEAD_SUPPORT = true
  G.tc_travel, G.tc_in_pill_range, U.ttype = o_trav, o_rng, o_tt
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
