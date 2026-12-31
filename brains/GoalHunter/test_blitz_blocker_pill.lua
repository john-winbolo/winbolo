-- =========================================================================
-- test_blitz_blocker_pill.lua -- unit tests for C.BLITZ_BLOCKER_PILL
-- (Andrew, 2026-12-07; blitz_blocker.lua): in a blitz, a member that
-- carries a pill builds it as a blocker pill, timed to the last member.
--   1. the square is on the pill's return-fire line and off our own shot
--      (a corner aim);
--   2. a square on an ally's charge line / drive line is rejected;
--   3. an ally re-aim within SQUAD_BLITZ_AIM_TOL is allowed, beyond it the
--      square is rejected;
--   4. the closer square wins;
--   5. timing: start when ETA_last <= man + build (our own ETA too);
--   5b. option A: the man leaves while we drive in; not too early; no_time;
--   6. GO hold, then built;
--   6g. no plan / cancel when the blocker can never be built (man dead,
--      in a boat, no pill, trees below cost); man out on a job = plan stays;
--   7. GO hold timeout at BLITZ_BLOCKER_TIMEOUT_TICKS -> GO;
--   8. knob off (MAST, KEEL) -> no hold, no build, no message;
--   11. a member that joins late gets our bbk at once.
-- No engine: terrain is all road, shells walk straight lines, allies are fed
-- straight into ally_state.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_blitz_blocker_pill.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local C   = require("constants")
local AS  = require("ally_state")
local U   = require("util")
local cpf = require("cpathfinder")

-- ── Engine stand-ins ─────────────────────────────────────────────────────
U.ttype      = function() return C.T_ROAD end
U.ttype_peek = function() return C.T_ROAD end
-- No pill danger anywhere (the PP_HOLD_LGM wait spot, C.ATTACK_PP_HOLD_SAFE_SPOT,
-- reads it): the hold stays where it is, as before.
require("threat").at = function() return 0 end
cpf.SHOT_TANK = cpf.SHOT_TANK or 0
_G.cpf_lgm_travel_ticks_map = function() return 10 end
_G.print2 = _G.print2 or function() end
_G.BUILDMODE_PBOX = _G.BUILDMODE_PBOX or 3
_G.OBJECT_TANK = _G.OBJECT_TANK or 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
cpf.simulate_shot = function(ox, oy, awx, awy)
  local x0, y0, x1, y1 = ox / 256, oy / 256, awx / 256, awy / 256
  local n = math.ceil(math.max(math.abs(x1 - x0), math.abs(y1 - y0)) * 16) + 1
  local out, last = {}, nil
  for i = 0, n do
    local t = i / n
    local mx, my = math.floor(x0 + (x1 - x0) * t), math.floor(y0 + (y1 - y0) * t)
    local k = my * 256 + mx
    if k ~= last then out[#out + 1] = { mx = mx, my = my }; last = k end
  end
  return out
end

local A  = require("attack")
local BB = require("blitz_blocker")
local comms = require("comms")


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

local PMX, PMY = 100, 100
local function new_world() return { pills = {}, pill_at = {}, base_at = {} } end

local function shot_tiles(sfx, sfy, afx, afy)
  local set = {}
  for _, t in ipairs(cpf.simulate_shot(math.floor(sfx * 256 + 0.5), math.floor(sfy * 256 + 0.5),
                                       math.floor(afx * 256 + 0.5), math.floor(afy * 256 + 0.5))) do
    if t.mx == PMX and t.my == PMY then break end
    set[t.my * 256 + t.mx] = true
  end
  return set
end

-- ── 0. Knobs ─────────────────────────────────────────────────────────────
print("knobs")
check("BLITZ_BLOCKER_PILL default true (HELM)", C.BLITZ_BLOCKER_PILL == true)
check("BLITZ_BLOCKER_TIMEOUT_TICKS = 175 (3.5 s)", C.BLITZ_BLOCKER_TIMEOUT_TICKS == 175)
-- The GO-hold cases below were written for a 100-tick hold; pin it so
-- their tick numbers stay exact (section 7 also checks 175).
C.BLITZ_BLOCKER_TIMEOUT_TICKS = 100
check("BLITZ_BLOCKER_NO_DISPATCH_TICKS = 150", C.BLITZ_BLOCKER_NO_DISPATCH_TICKS == 150)
check("PRESETS.mast BLITZ_BLOCKER_PILL = false", C.PRESETS.mast.BLITZ_BLOCKER_PILL == false)
check("PRESETS.keel BLITZ_BLOCKER_PILL = false", C.PRESETS.keel.BLITZ_BLOCKER_PILL == false)

-- ── 1. Square on the return-fire line, off our own shot (corner aim) ─────
print("1. return-fire line, own shot clear")
local SFX, SFY = 105.5, 105.9          -- our standoff, south-east of the pill
do
  local world = new_world()
  local cands = BB.candidates(world, PMX, PMY, SFX, SFY, math.floor(SFX), math.floor(SFY))
  check("candidates found", #cands > 0, #cands)
  local sq = BB.pick_square({ world = world, pmx = PMX, pmy = PMY,
    tank_fx = SFX, tank_fy = SFY, spot_fx = SFX, spot_fy = SFY,
    setup_fx = SFX, setup_fy = SFY, wallset = {}, members = {}, cands = cands })
  check("a square is picked", sq ~= nil)
  if sq then
    local ret = shot_tiles(PMX + 0.5, PMY + 0.5, SFX, SFY)   -- pill -> standoff
    -- the pill's own shell path (start at the pill, walk to the standoff)
    local on_ret = false
    for _, t in ipairs(cpf.simulate_shot(PMX * 256 + 128, PMY * 256 + 128,
                       math.floor(SFX * 256 + 0.5), math.floor(SFY * 256 + 0.5))) do
      if t.mx == sq.mx and t.my == sq.my then on_ret = true end
    end
    check("square on the pill's return-fire line", on_ret, string.format("(%d,%d)", sq.mx, sq.my))
    local own = shot_tiles(SFX, SFY, sq.aim_fx, sq.aim_fy)
    check("square off our own shot for the aim we use", not own[sq.my * 256 + sq.mx])
    local corner = math.abs(sq.aim_fx - (PMX + 0.5)) > 0.1 or math.abs(sq.aim_fy - (PMY + 0.5)) > 0.1
    check("aim is a corner (centre blocked by the square)", corner,
          string.format("(%.3f,%.3f)", sq.aim_fx, sq.aim_fy))
    local centre = shot_tiles(SFX, SFY, PMX + 0.5, PMY + 0.5)
    check("square is on the centre line (why the corner)", centre[sq.my * 256 + sq.mx] == true)
  end
end

-- ── 2. Ally charge line / drive line ─────────────────────────────────────
print("2. ally lines")
local ASX, ASY = 95.5, 105.9           -- ally standoff, south-west
local ASETX, ASETY = BB.setup_point(PMX, PMY, ASX, ASY)
do
  local world = new_world()
  -- A square half way along the ally's charge line (setup -> standoff),
  -- nearer our tank, and a farther free square.
  local cmx = math.floor((ASX + ASETX) / 2)
  local cmy = math.floor((ASY + ASETY) / 2)
  local far = { mx = 103, my = 104 }
  local ally = { pn = 1, spot_fx = ASX, spot_fy = ASY, setup_fx = ASETX, setup_fy = ASETY }
  local sq, why, rej = BB.pick_square({ world = world, pmx = PMX, pmy = PMY,
    tank_fx = cmx + 0.5, tank_fy = cmy + 0.5, spot_fx = SFX, spot_fy = SFY,
    setup_fx = SFX, setup_fy = SFY, wallset = {}, members = { ally },
    cands = { { mx = cmx, my = cmy }, far } })
  check("charge-line square rejected", rej and rej[1] and rej[1].why == "charge_line_p1",
        rej and rej[1] and rej[1].why)
  check("the other square is picked", sq and sq.mx == far.mx and sq.my == far.my)
  -- Drive line: the ally drives from (90,115) to its setup.
  ally.pos_fx, ally.pos_fy = 90.5, 116.5
  local dmx = math.floor((ally.pos_fx + ASETX) / 2)
  local dmy = math.floor((ally.pos_fy + ASETY) / 2)
  sq, why, rej = BB.pick_square({ world = world, pmx = PMX, pmy = PMY,
    tank_fx = dmx + 0.5, tank_fy = dmy + 0.5, spot_fx = SFX, spot_fy = SFY,
    setup_fx = SFX, setup_fy = SFY, wallset = {}, members = { ally },
    cands = { { mx = dmx, my = dmy }, far } })
  check("drive-line square rejected", rej and rej[1] and rej[1].why == "drive_line_p1",
        rej and rej[1] and rej[1].why)
end

-- ── 3. Ally re-aim within / beyond tolerance ─────────────────────────────
print("3. ally aim tolerance")
do
  local world = new_world()
  -- Ally close to the pill (3 tiles south-west) so a corner is a few brads
  -- off its centre aim.
  local ax, ay = 97.3, 103.9
  local ally = { pn = 2, spot_fx = ax, spot_fy = ay,
                 setup_fx = ax - 0.01, setup_fy = ay + 0.01 }  -- no line through the test square
  -- The second tile on the ally's centre line (from the ally end).
  local line = {}
  for _, t in ipairs(cpf.simulate_shot(math.floor(ax * 256 + 0.5), math.floor(ay * 256 + 0.5),
                                       PMX * 256 + 128, PMY * 256 + 128)) do
    if t.mx == PMX and t.my == PMY then break end
    line[#line + 1] = t
  end
  -- The first tile on that line that blocks the centre but leaves a corner.
  local sqt, cx, cy, da = nil, nil, nil, -1
  local centre_a = U.aim_at_f(ax, ay, PMX + 0.5, PMY + 0.5)
  for _, t in ipairs(line) do
    if not (t.mx == math.floor(ax) and t.my == math.floor(ay)) then
      local x, y = A._blitz_clear_aim(ax, ay, PMX, PMY, { [t.my * 256 + t.mx] = true }, world)
      if x then
        sqt, cx, cy = t, x, y
        da = math.abs(U.adiff(U.aim_at_f(ax, ay, x, y), centre_a))
        break
      end
    end
  end
  check("ally keeps a corner aim with the square", sqt ~= nil)
  check("that corner is off the centre by some brads", da > 2, da)
  local tol0 = C.SQUAD_BLITZ_AIM_TOL
  local ctx = { world = world, pmx = PMX, pmy = PMY, tank_fx = sqt.mx + 0.5, tank_fy = sqt.my + 0.5,
    spot_fx = SFX, spot_fy = SFY, setup_fx = SFX, setup_fy = SFY, wallset = {},
    members = { ally }, cands = { { mx = sqt.mx, my = sqt.my } } }
  C.SQUAD_BLITZ_AIM_TOL = math.ceil(da) + 1
  local m0 = C.BLITZ_SPOT_LOS_MARGIN
  C.BLITZ_SPOT_LOS_MARGIN = 0
  local sq = BB.pick_square(ctx)
  check("re-aim within tolerance (margin 0): square allowed", sq ~= nil)
  -- Review round 2: the ally's re-aim must also keep BLITZ_SPOT_LOS_MARGIN
  -- from the square (its GO gate test). The square sits on the ally's
  -- centre line, so the corner aim passes close to it.
  C.BLITZ_SPOT_LOS_MARGIN = 0.5
  local sq1, why1, rej1 = BB.pick_square(ctx)
  check("re-aim within tolerance, margin 0.5: square rejected (ally_margin_p2)",
        sq1 == nil and rej1[1] and rej1[1].why == "ally_margin_p2", rej1[1] and rej1[1].why)
  C.BLITZ_SPOT_LOS_MARGIN = m0
  C.SQUAD_BLITZ_AIM_TOL = math.floor(da) - 1
  local sq2, why2, rej2 = BB.pick_square(ctx)
  check("re-aim beyond tolerance: square rejected", sq2 == nil and rej2[1] and rej2[1].why == "ally_aim_tol_p2",
        rej2[1] and rej2[1].why)
  C.SQUAD_BLITZ_AIM_TOL = tol0
end

-- ── 4. Closer square wins ────────────────────────────────────────────────
print("4. nearest square")
do
  local world = new_world()
  local cands = BB.candidates(world, PMX, PMY, SFX, SFY, math.floor(SFX), math.floor(SFY))
  -- Tank near the pill end of the line: the square nearest the pill wins.
  local near_pill = BB.pick_square({ world = world, pmx = PMX, pmy = PMY,
    tank_fx = 101.5, tank_fy = 101.5, spot_fx = SFX, spot_fy = SFY,
    setup_fx = SFX, setup_fy = SFY, wallset = {}, members = {}, cands = cands })
  local near_spot = BB.pick_square({ world = world, pmx = PMX, pmy = PMY,
    tank_fx = SFX, tank_fy = SFY, spot_fx = SFX, spot_fy = SFY,
    setup_fx = SFX, setup_fy = SFY, wallset = {}, members = {}, cands = cands })
  check("tank at the standoff: (103,104)", near_spot and near_spot.mx == 103 and near_spot.my == 104,
        near_spot and string.format("(%d,%d)", near_spot.mx, near_spot.my))
  check("tank near the pill: (101,102)", near_pill and near_pill.mx == 101 and near_pill.my == 102,
        near_pill and string.format("(%d,%d)", near_pill.mx, near_pill.my))
end

-- ── 5. Timing ────────────────────────────────────────────────────────────
print("5. timing")
do
  check("eta 3 tiles at grass 12 = 64", BB.eta(3, 0) == 64, BB.eta(3, 0))
  check("eta uses measured speed 16 = 48", BB.eta(3, 16) == 48, BB.eta(3, 16))
  check("man walk 2 tiles of road at 16 = 32", BB.man_ticks(100.5, 100.5, 102, 100) == 32,
        BB.man_ticks(100.5, 100.5, 102, 100))
  local v, last = BB.start_verdict(0, { 80 }, 32, 20)
  check("ETA_last 80 > 52: wait", v == "wait" and last == 80, v)
  v, last = BB.start_verdict(0, { 52 }, 32, 20)
  check("ETA_last 52 <= 52: start", v == "start", v)
  v, last = BB.start_verdict(10, { 0, 30 }, 32, 20)
  check("ETA_last 30 <= 52, we are not last: start", v == "start", v)
  local self_last
  v, last, self_last = BB.start_verdict(60, { 0, 5 }, 32, 20)
  check("we are last, too far: wait", v == "wait" and self_last == true, v)
  v, last, self_last = BB.start_verdict(0, { 0, 0 }, 32, 20)
  check("we arrived last: start", v == "start" and self_last == false, v)
end

-- ── 6/7. GO hold ─────────────────────────────────────────────────────────
local PID = 5
local function setup_take()
  AS.init()
  BB.rx(1, nil)
  AS.set_info(1, 1000, { goal = "attack_pill", target = tostring(PID), role = "s",
                         cmdr = "0", sqst = "y", sub = "blitz_wait", rdy = "1",
                         bes = string.format("%.4f,%.4f", ASX, ASY) })
  local state = { squad_role = "c", tank_dead_at = {}, tick = 1000 }
  local goal = { kind = "attack_pill", target_id = PID, mx = PMX, my = PMY,
                 _blitz = true, substate = "blitz_wait",
                 standoff_fx = SFX, standoff_fy = SFY }
  state.goal = goal
  local info = { player_number = 0, objects = {}, tankx = math.floor(SFX * 256),
                 tanky = math.floor(SFY * 256), speed = 0, man_status = C.LGM_INTANK,
                 carried_pills = 0, trees = 10 }
  return state, goal, info
end

print("6. GO hold, then built (ally blocker)")
do
  local state, goal, info = setup_take()
  local world = new_world()
  comms.process_message(1, "/info bbk 5 96 103 b", 1000, state)
  check("bbk stored from the message", BB.rx_get(1) == "5 96 103 b", BB.rx_get(1))
  -- Arena fix 2026-12-08: the ally's next /info extra must not evict it.
  comms.process_message(1, "/info extra bpj=- cost=30 lgmd=-", 1000, state)
  check("bbk kept after the ally's /info extra", BB.rx_get(1) == "5 96 103 b", BB.rx_get(1))
  check("GO held while ally builds", BB.go_hold(state, world, info, goal, PMX, PMY, 1000) == true)
  check("still held at +50", BB.go_hold(state, world, info, goal, PMX, PMY, 1050) == true)
  comms.process_message(1, "/info bbk 5 96 103 d", 1060, state)
  check("built: GO released", BB.go_hold(state, world, info, goal, PMX, PMY, 1060) == false)
  check("no hold again this take", BB.go_hold(state, world, info, goal, PMX, PMY, 1061) == false)
end

print("6b. own blocker: build -> built -> fire from cover")
do
  local state, goal, info = setup_take()
  local world = new_world()
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "build", sent_tick = 990, out_tick = 991, pid = PID }
  info.man_status = C.LGM_MOVING
  check("GO held while our man builds", BB.go_hold(state, world, info, goal, PMX, PMY, 1000) == true)
  check("bbk payload 'b'", BB.tx_payload(state) == "5 103 104 b", BB.tx_payload(state))
  -- the pill goes up
  local p = { id = 9, mx = 103, my = 104, owner = "friendly", health = 15 }
  world.pills[9] = p
  world.pill_at[104 * 256 + 103] = { { id = 9, pill = p } }
  BB.update(state, world, info, goal, PMX, PMY, 1010)
  check("phase built", goal._bbk.phase == "built", goal._bbk.phase)
  check("_bbk_cover set", goal._bbk_cover == true)
  -- C.BLITZ_BLOCKER_QUICK_REPAIR: the built square is ours to quick-repair.
  check("own built square marked", BB.own_built_square(goal, 103, 104) == true)
  check("other square not marked", BB.own_built_square(goal, 104, 104) == false)
  check("_blitz_shielded not touched", goal._blitz_shielded == nil)
  check("bbk payload 'd'", BB.tx_payload(state) == "5 103 104 d", BB.tx_payload(state))
  check("GO released", BB.go_hold(state, world, info, goal, PMX, PMY, 1011) == false)
end

print("6c. own blocker: start -> build order -> man out")
do
  local state, goal, info = setup_take()
  local world = new_world()
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 1000, pid = PID }
  info.carried_pills = 1
  local cmd = BB.build_cmd(state, world, info, 1000, nil)
  check("PBOX order on the square", cmd and cmd.action == BUILDMODE_PBOX and cmd.x == 103 and cmd.y == 104)
  info.man_status = C.LGM_MOVING
  BB.update(state, world, info, goal, PMX, PMY, 1001)
  check("phase build once the man is out", goal._bbk.phase == "build", goal._bbk.phase)
  info.man_status = C.LGM_DEAD
  BB.update(state, world, info, goal, PMX, PMY, 1005)
  check("man dead: cancel", goal._bbk.phase == "cancel", goal._bbk.phase)
  check("cancelled blocker sends no payload", BB.tx_payload(state) == nil)
  -- a planned blocker keeps its one pill: another drop is held back
  goal._bbk.phase = "plan"
  info.carried_pills = 1
  local other = BB.build_cmd(state, world, info, 1006, { x = 90, y = 90, action = BUILDMODE_PBOX })
  check("other pill drop held while the blocker is planned", other == nil)
  local wall = BB.build_cmd(state, world, info, 1006, { x = 90, y = 90, action = 2 })
  check("other builds pass", wall and wall.action == 2)
end

print("6d. update: pick, then start when all are parked")
do
  local state, goal, info = setup_take()
  local world = new_world()
  info.carried_pills = 1
  BB.update(state, world, info, goal, PMX, PMY, 1000)
  local bk = goal._bbk
  check("square picked", bk and bk.mx ~= nil, bk and bk.phase)
  check("all parked, ETA_last 0: start", bk and bk.phase == "start", bk and bk.phase)
  check("payload 'p' while due", BB.tx_payload(state) ~= nil and BB.tx_payload(state):sub(-1) == "p",
        BB.tx_payload(state))
  check("our aim moved off the square",
        bk and goal.aim_wx ~= nil and not shot_tiles(SFX, SFY, goal.aim_wx / 256, goal.aim_wy / 256)[bk.my * 256 + bk.mx])
  -- the ally is still 6 tiles out: wait
  local s2, g2, i2 = setup_take()
  i2.carried_pills = 1
  AS.set_info(1, 1000, { goal = "attack_pill", target = tostring(PID), role = "s",
                         cmdr = "0", sqst = "y", sub = "approach", bd = "6",
                         bes = string.format("%.4f,%.4f", ASX, ASY) })
  BB.update(s2, world, i2, g2, PMX, PMY, 1000)
  check("ally 6 tiles out (128 ticks): wait", g2._bbk and g2._bbk.phase == "plan", g2._bbk and g2._bbk.phase)
end

print("6e. GO with our blocker built: fire from cover, no charge")
do
  -- One blitz_wait tick with CHARGE NOW: commit_fire runs at once.
  A.advance_pill_eval_chunk = A.advance_pill_eval_chunk or function() return "in_progress" end
  -- enroute: GO on our first blitz_wait tick (early GO en route); else we
  -- were parked since tick 990. cover_knob: C.BLITZ_COVER_ONLY_AT_STANDOFF
  -- (nil = the default).
  local function go_tick(knob, built, phase, enroute, cover_knob)
    local k0, kc0 = C.BLITZ_BLOCKER_PILL, C.BLITZ_COVER_ONLY_AT_STANDOFF
    C.BLITZ_BLOCKER_PILL = knob
    if cover_knob ~= nil then C.BLITZ_COVER_ONLY_AT_STANDOFF = cover_knob end
    local state, goal, info = setup_take()
    local world = new_world()
    local tgt = { id = PID, mx = PMX, my = PMY, owner = "hostile", health = 15, anger = 0 }
    world.pills[PID] = tgt
    world.pill_at[PMY * 256 + PMX] = { { id = PID, pill = tgt } }
    if built then
      local p = { id = 9, mx = 103, my = 104, owner = "friendly", health = 15 }
      world.pills[9] = p
      world.pill_at[104 * 256 + 103] = { { id = 9, pill = p } }
      goal._bbk = { pn = 0, mx = 103, my = 104, phase = "built", pid = PID }
      goal._bbk_cover = true
      goal.aim_wx, goal.aim_wy = math.floor(100.94 * 256), math.floor(100.06 * 256)
    end
    if phase then goal._bbk = { pn = 0, mx = 103, my = 104, phase = phase, pid = PID } end
    if not enroute then goal._bbk_wait_from, goal._bbk_wait_last = 990, 999 end
    goal.standoff_mx, goal.standoff_my = math.floor(SFX), math.floor(SFY)
    goal._blitz_committed = true   -- update hook idle; GO path only
    goal._charge_now = true
    info.armour, info.shells, info.mines = 40, 40, 40
    state._pill_eval_cache, state._pill_eval_progress = {}, {}
    info.direction, info.gunrange = 64, 7
    local ok, err = xpcall(function() return A.update_attack_substate(goal, state, world, info) end, debug.traceback)
    C.BLITZ_BLOCKER_PILL, C.BLITZ_COVER_ONLY_AT_STANDOFF = k0, kc0
    return goal, ok, err, state, world, info
  end
  local g, ok, err = go_tick(true, true)
  check("update runs", ok, err)
  check("no charge: PPT creep to the standoff", g.substate == "in_range_position", g.substate)
  check("_is_ppt on (aim kept, PPT fire steps)", g._is_ppt == true)
  check("standoff not pulled in (no charge_pull)",
        g.standoff_fx == SFX and g.standoff_fy == SFY, tostring(g.standoff_fx) .. "," .. tostring(g.standoff_fy))
  check("aim = the aim picked off the square",
        math.abs(g.aim_mx - g.aim_wx / 256) < 1e-9 and math.abs(g.aim_my - g.aim_wy / 256) < 1e-9)
  check("GO sent", g._blitz_go == true)
  check("no _shield_scan needed", g._shield_scan == nil)
  -- Parked on the standoff, stopped: the PPT steps run on to the aim/fire
  -- substates; never a charge.
  do
    local g5, _, _, s5, w5, i5 = go_tick(true, true)
    _G.cpf_simulate_shot_angle = _G.cpf_simulate_shot_angle or function() return nil end
    local seen, err5 = {}, nil
    for t = 1, 20 do
      s5.tick = 1000 + t
      local ok5, e = pcall(A.update_attack_substate, g5, s5, w5, i5)
      if not ok5 then err5 = e; break end
      seen[g5.substate] = true
    end
    check("standoff ticks run", err5 == nil, err5)
    check("moves on to in_range_aim_pre (fires from the standoff)",
          seen.in_range_aim_pre or seen.in_range_aim or seen.in_range_aim_finetune or seen.shoot_pill,
          g5.substate)
    check("never a charge", not seen.charge, g5.substate)
  end
  local g2, ok2, err2 = go_tick(false, false)
  check("knob off: update runs", ok2, err2)
  check("knob off: charges as before", g2.substate == "charge", g2.substate)
  check("knob off: _is_ppt false", g2._is_ppt == false)
  -- Knob off with a stray built _bbk: the old GO path (no fire from cover).
  local g2b = go_tick(false, true)
  check("knob off, _bbk built: no fire from cover",
        g2b.substate ~= "in_range_position" and g2b._is_ppt ~= true, g2b.substate)
  local g3 = go_tick(true, false)
  check("knob on, no blocker: charges as before", g3.substate == "charge", g3.substate)
  -- Review round 2: GO cancels a blocker whose order has not gone out.
  local gp = go_tick(true, false, "plan")
  check("GO: planned blocker cancelled", gp._bbk.phase == "cancel", gp._bbk.phase)
  check("GO: planned blocker, charge", gp.substate == "charge", gp.substate)
  local gs = go_tick(true, false, "start")
  check("GO: started (not sent) blocker cancelled", gs._bbk.phase == "cancel", gs._bbk.phase)
  local gb = go_tick(true, false, "build")
  check("GO: blocker being built stays", gb._bbk.phase == "build", gb._bbk.phase)
  local gk = go_tick(false, false, "plan")
  check("knob off: stray planned _bbk untouched at GO", gk._bbk.phase == "plan", gk._bbk.phase)
  -- C.BLITZ_COVER_ONLY_AT_STANDOFF (Andrew 2026-12-08 (delegated decision,
  -- review)): an early GO en route (our first blitz_wait tick) charges.
  check("cover knob is HELM true", C.BLITZ_COVER_ONLY_AT_STANDOFF == true)
  local ge, oke, erre = go_tick(true, true, nil, true)
  check("early GO en route: update runs", oke, erre)
  check("early GO en route: charge, no cover", ge.substate == "charge", ge.substate)
  check("early GO en route: _is_ppt false", ge._is_ppt == false)
  check("early GO en route: GO sent", ge._blitz_go == true)
  check("early GO en route: stay starts now", ge._bbk_wait_from == 1000, ge._bbk_wait_from)
  local gw = go_tick(true, true, nil, false)
  check("GO while parked at the setup point: cover",
        gw.substate == "in_range_position" and gw._is_ppt == true, gw.substate)
  check("parked: stay kept from tick 990", gw._bbk_wait_from == 990, gw._bbk_wait_from)
  local go_ = go_tick(true, true, nil, true, false)
  check("cover knob off, early GO: cover as before",
        go_.substate == "in_range_position" and go_._is_ppt == true, go_.substate)
  check("cover knob off: no wait fields", go_._bbk_wait_from == nil and go_._bbk_wait_last == nil)
  -- A gap of more than 3 ticks since the last blitz_wait tick starts a
  -- new stay (we left blitz_wait and came back).
  do
    local g = {}
    BB.note_wait(g, 100)
    check("note_wait: first tick, not parked before", not BB.parked_before(g, 100))
    BB.note_wait(g, 101)
    check("note_wait: second tick, parked before", BB.parked_before(g, 101))
    BB.note_wait(g, 105)
    check("note_wait: gap 4, new stay", g._bbk_wait_from == 105 and not BB.parked_before(g, 105))
    BB.note_wait(g, 108)
    check("note_wait: gap 3, same stay", g._bbk_wait_from == 105 and BB.parked_before(g, 108))
    check("parked_before: stale (no note this tick) = false", not BB.parked_before(g, 109))
  end
  -- Blocker phase built, but the pill is gone: no cover, charge.
  local s4, g4 = setup_take()
  g4._bbk = { pn = 0, mx = 103, my = 104, phase = "built", pid = PID }
  g4.aim_wx, g4.aim_wy = 25840, 25728
  check("built but no pill on the square: no cover", BB.fire_from_cover(g4, new_world(), 1000) == false)
end

print("6f. re-pick when our tank moves more than 1 tile")
do
  local state, goal, info = setup_take()
  local world = new_world()
  info.carried_pills = 1
  -- The ally is 6 tiles out, so the blocker stays in phase plan.
  AS.set_info(1, 1000, { goal = "attack_pill", target = tostring(PID), role = "s",
                         cmdr = "0", sqst = "y", sub = "approach", bd = "6",
                         bes = string.format("%.4f,%.4f", ASX, ASY) })
  goal.substate = "approach"
  info.tankx, info.tanky = 108 * 256, 108 * 256   -- near our setup point
  BB.update(state, world, info, goal, PMX, PMY, 1000)
  local bk = goal._bbk
  check("picked, plan", bk and bk.phase == "plan" and bk.pick_tick == 1000, bk and bk.phase)
  info.tankx = info.tankx - 200            -- 0.78 tile
  BB.update(state, world, info, goal, PMX, PMY, 1030)
  check("moved 0.78 tile: no re-pick", bk.pick_tick == 1000, bk.pick_tick)
  info.tankx = info.tankx - 100            -- 1.17 tiles from the pick
  BB.update(state, world, info, goal, PMX, PMY, 1031)
  check("moved 1.17 tiles: re-pick", bk.pick_tick == 1031, bk.pick_tick)
  check("pick point stored", math.abs(bk.pick_fx - info.tankx / 256) < 1e-9)
  info.tankx = info.tankx - 300
  BB.update(state, world, info, goal, PMX, PMY, 1040)
  check("re-pick still waits 25 ticks", bk.pick_tick == 1031, bk.pick_tick)
  bk.phase = "build"
  BB.update(state, world, info, goal, PMX, PMY, 1100)
  check("phase build: a move does not re-pick", bk.pick_tick == 1031, bk.pick_tick)
end

print("6g. skip the blocker when it can never be built")
do
  -- One case: set up a take with a pill, apply a change, run update.
  local function skip_case(change)
    local state, goal, info = setup_take()
    local world = new_world()
    info.carried_pills = 1
    change(info)
    BB.update(state, world, info, goal, PMX, PMY, 1000)
    return state, goal, info, world
  end
  local cases = {
    { "man dead", function(i) i.man_status = C.LGM_DEAD end, "man_dead" },
    { "trees below cost", function(i) i.trees = (C.PILL_PLACE_TREE_COST or 4) - 1 end, "trees" },
    { "in a boat", function(i) i.inboat = true end, "in_boat" },
    { "no carried pill", function(i) i.carried_pills = 0 end, "no_pill" },
  }
  for _, c in ipairs(cases) do
    local state, goal, info, world = skip_case(c[2])
    check(c[1] .. ": cant_build = " .. c[3], BB.cant_build(info) == c[3], BB.cant_build(info))
    check(c[1] .. ": no plan", not (goal._bbk and goal._bbk.mx), goal._bbk and goal._bbk.phase)
    check(c[1] .. ": no payload", BB.tx_payload(state) == nil, BB.tx_payload(state))
    check(c[1] .. ": no GO hold", BB.go_hold(state, world, info, goal, PMX, PMY, 1001) == false)
  end
  -- A started blocker is cancelled when it can no longer be built; a
  -- planned one is dropped (review round 3: picked again later).
  for _, ph in ipairs({ "plan", "start" }) do
    local state, goal, info = setup_take()
    local world = new_world()
    info.carried_pills = 1
    goal._bbk = { pn = 0, mx = 103, my = 104, phase = ph, start_tick = 1000, pid = PID,
                  pick_tick = 1000, pick_fx = SFX, pick_fy = SFY }
    info.trees = 0
    BB.update(state, world, info, goal, PMX, PMY, 1001)
    if ph == "start" then
      check(ph .. " + no trees: cancel", goal._bbk.phase == "cancel", goal._bbk.phase)
    else
      check(ph .. " + no trees: dropped, not cancelled",
        goal._bbk.phase == "none" and goal._bbk.mx == nil, goal._bbk.phase)
      info.trees = 40
      BB.update(state, world, info, goal, PMX, PMY, 1030)  -- past the 25-tick re-pick limit
      check(ph .. " + trees back: picked again", goal._bbk.mx ~= nil and (goal._bbk.phase == "plan" or goal._bbk.phase == "start"),
        goal._bbk.phase)
      info.trees = 0
      BB.update(state, world, info, goal, PMX, PMY, 1031)
    end
    check(ph .. " + no trees: no payload", BB.tx_payload(state) == nil, BB.tx_payload(state))
    check(ph .. " + no trees: no GO hold", BB.go_hold(state, world, info, goal, PMX, PMY, 1002) == false)
  end
  -- Order sent (start + sent_tick): today's handling, no skip cancel.
  do
    local state, goal, info = setup_take()
    local world = new_world()
    goal._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 1000,
                  sent_tick = 1000, pid = PID }
    info.carried_pills, info.trees = 0, 0     -- the pill and trees went with the man
    BB.update(state, world, info, goal, PMX, PMY, 1001)
    check("order sent: no skip cancel", goal._bbk.phase == "start", goal._bbk.phase)
  end
  -- Man out on another job: not a skip, the plan stays.
  do
    local state, goal, info = setup_take()
    local world = new_world()
    info.carried_pills = 1
    info.man_status = C.LGM_MOVING
    AS.set_info(1, 1000, { goal = "attack_pill", target = tostring(PID), role = "s",
                           cmdr = "0", sqst = "y", sub = "approach", bd = "6",
                           bes = string.format("%.4f,%.4f", ASX, ASY) })
    BB.update(state, world, info, goal, PMX, PMY, 1000)
    local bk = goal._bbk
    check("man out: plan stays", bk and bk.mx and bk.phase == "plan", bk and bk.phase)
    check("man out: cant_build nil", BB.cant_build(info) == nil, BB.cant_build(info))
  end
  -- No-dispatch stop uses the named constant.
  do
    local state, goal, info = setup_take()
    local world = new_world()
    info.carried_pills = 1
    info.man_status = C.LGM_MOVING
    local n = C.BLITZ_BLOCKER_NO_DISPATCH_TICKS
    goal._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 1000, pid = PID }
    BB.update(state, world, info, goal, PMX, PMY, 1000 + n)
    check("start, man out, +N: still start", goal._bbk.phase == "start", goal._bbk.phase)
    BB.update(state, world, info, goal, PMX, PMY, 1001 + n)
    check("start, man out, +N+1: no_dispatch cancel", goal._bbk.phase == "cancel", goal._bbk.phase)
  end
end

print("7. GO hold timeout")
do
  local state, goal, info = setup_take()
  local world = new_world()
  comms.process_message(1, "/info bbk 5 96 103 b", 1000, state)
  check("held at first GO", BB.go_hold(state, world, info, goal, PMX, PMY, 1000) == true)
  check("held at +99", BB.go_hold(state, world, info, goal, PMX, PMY, 1099) == true)
  check("released at +100 (timeout -> charge)", BB.go_hold(state, world, info, goal, PMX, PMY, 1100) == false)
  check("no hold after the timeout", BB.go_hold(state, world, info, goal, PMX, PMY, 1101) == false)
  -- ally gone (dead) = no hold
  local s2, g2, i2 = setup_take()
  comms.process_message(1, "/info bbk 5 96 103 b", 1000, s2)
  s2.tank_dead_at[1] = 1001
  check("dead ally's blocker does not hold", BB.go_hold(s2, world, i2, g2, PMX, PMY, 1002) == false)
  -- The default (175, Andrew 2026-12-08: 3.5 s).
  local t0 = C.BLITZ_BLOCKER_TIMEOUT_TICKS
  C.BLITZ_BLOCKER_TIMEOUT_TICKS = 175
  local s3, g3, i3 = setup_take()
  comms.process_message(1, "/info bbk 5 96 103 b", 1000, s3)
  check("175: held at first GO", BB.go_hold(s3, world, i3, g3, PMX, PMY, 1000) == true)
  check("175: held at +174", BB.go_hold(s3, world, i3, g3, PMX, PMY, 1174) == true)
  check("175: released at +175", BB.go_hold(s3, world, i3, g3, PMX, PMY, 1175) == false)
  C.BLITZ_BLOCKER_TIMEOUT_TICKS = t0
end

-- ── 8. Knob off ──────────────────────────────────────────────────────────
print("8. knob off")
do
  local k0 = C.BLITZ_BLOCKER_PILL
  C.BLITZ_BLOCKER_PILL = false
  local state, goal, info = setup_take()
  comms.process_message(1, "/info bbk 5 96 103 b", 1000, state)
  check("knob off: bbk not stored", AS.get_key(1, "bbk") == "" and BB.rx_get(1) == nil, BB.rx_get(1))
  C.BLITZ_BLOCKER_PILL = k0
  -- Every call into blitz_blocker sits behind the knob.
  local function gated(path)
    local f = io.open(path, "rb"); local s = f:read("*a"); f:close()
    local lines = {}
    for l in (s .. "\n"):gmatch("([^\n]*)\n") do lines[#lines + 1] = l end
    local n, bad = 0, 0
    for i, l in ipairs(lines) do
      if l:find('require%("blitz_blocker"%)') then
        n = n + 1
        local ok = false
        for j = math.max(1, i - 3), i do
          if lines[j]:find("C%.BLITZ_BLOCKER_PILL") then ok = true end
        end
        if not ok then bad = bad + 1 end
      end
    end
    return n, bad
  end
  local n, bad = gated("attack.lua")
  check("attack.lua: 14 calls, all gated", n == 14 and bad == 0, n .. "/" .. bad)
  n, bad = gated("init.lua")
  check("init.lua: 4 calls, all gated", n == 4 and bad == 0, n .. "/" .. bad)
end

-- ── 9. Review round 2 (2026-12-08) ──────────────────────────────────────
print("9a. build order only before GO, in approach / blitz_wait")
do
  local state, goal, info = setup_take()
  local world = new_world()
  info.carried_pills = 1
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 1000, pid = PID }
  goal._blitz_committed = true
  check("committed: builder command passes, no order",
        BB.build_cmd(state, world, info, 1000, nil) == nil and goal._bbk.sent_tick == nil)
  goal._blitz_committed = nil
  goal.substate = "aim"
  check("substate aim: no order", BB.build_cmd(state, world, info, 1000, nil) == nil)
  goal.substate = "approach"
  local cmd = BB.build_cmd(state, world, info, 1000, nil)
  check("approach: order goes out", cmd and cmd.x == 103 and cmd.y == 104)
end

print("9b. no order on a taken square")
do
  local state, goal, info = setup_take()
  local world = new_world()
  info.carried_pills = 1
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 1000, pid = PID }
  local p = { id = 9, mx = 103, my = 104, owner = "hostile", health = 15 }
  world.pills[9] = p
  world.pill_at[104 * 256 + 103] = { { id = 9, pill = p } }
  check("pill on the square: no order", BB.build_cmd(state, world, info, 1000, nil) == nil)
  check("pill on the square: cancel", goal._bbk.phase == "cancel", goal._bbk.phase)
  local s2, g2, i2 = setup_take()
  i2.carried_pills = 1
  g2._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 1000, pid = PID }
  local tt0 = U.ttype
  U.ttype = function(x, y) if x == 103 and y == 104 then return C.T_HALFBUILD end return C.T_ROAD end
  check("half wall on the square: no order", BB.build_cmd(s2, new_world(), i2, 1000, nil) == nil)
  check("half wall on the square: cancel", g2._bbk.phase == "cancel", g2._bbk.phase)
  U.ttype = tt0
end

print("9c. FOCUS_SPIKE and keep-out gates on the order")
do
  local FV, BK = require("focus_vote"), require("builder_keepout")
  local mp0, dn0, ko0 = FV.may_place, BK.deny, C.BUILDER_ENEMY_TANK_KEEPOUT
  local deny_calls = 0
  FV.may_place = function() return false end
  local state, goal, info = setup_take()
  info.carried_pills = 1
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 1000, pid = PID }
  check("focus_spike refuses: no order", BB.build_cmd(state, new_world(), info, 1000, nil) == nil)
  check("focus_spike refuses: cancel", goal._bbk.phase == "cancel", goal._bbk.phase)
  FV.may_place = function() return true end
  BK.deny = function(_, _, _, job) deny_calls = deny_calls + 1; return job == "blitz_blocker" end
  C.BUILDER_ENEMY_TANK_KEEPOUT = true
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 1000, pid = PID }
  check("keep-out refuses: no order", BB.build_cmd(state, new_world(), info, 1000, nil) == nil)
  check("keep-out refuses: cancel", goal._bbk.phase == "cancel" and deny_calls == 1, goal._bbk.phase)
  C.BUILDER_ENEMY_TANK_KEEPOUT = false
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 1000, pid = PID }
  local cmd = BB.build_cmd(state, new_world(), info, 1000, nil)
  check("keep-out knob off: not asked, order goes out", cmd ~= nil and deny_calls == 1)
  FV.may_place, BK.deny, C.BUILDER_ENEMY_TANK_KEEPOUT = mp0, dn0, ko0
end

print("9d. pill reserve puts the builder counters back")
do
  local state, goal, info = setup_take()
  local world = new_world()
  info.carried_pills = 1
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "plan", pid = PID }
  goal._pillbox_blockers_used = 1
  local wsd0 = { tick = 900 }
  state._wall_shield_dispatch = wsd0
  BB.pre_decide(state, world, info, 1000)
  -- builder.decide counts a wall_shield PBOX:
  goal._pillbox_blockers_used = 2
  state._wall_shield_dispatch = { tick = 1000, wx = 90, wy = 90, action = "PBOX" }
  local out = BB.build_cmd(state, world, info, 1000, { x = 90, y = 90, action = BUILDMODE_PBOX })
  check("drop held back", out == nil)
  check("_pillbox_blockers_used put back", goal._pillbox_blockers_used == 1, goal._pillbox_blockers_used)
  check("_wall_shield_dispatch put back", state._wall_shield_dispatch == wsd0)
  -- Outside approach / blitz_wait the reserve does not apply.
  goal.substate = "in_range_position"
  local cmd = { x = 90, y = 90, action = BUILDMODE_PBOX }
  check("other substate: the drop passes", BB.build_cmd(state, world, info, 1001, cmd) == cmd)
end

print("9e. reset_to_plan_position drops the blocker plan")
do
  local state, goal = setup_take()
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "plan", pid = PID }
  goal._bbk_ally_key = "x"
  A._reset_to_plan_position(state, goal)
  check("planned blocker dropped", goal._bbk == nil and goal._bbk_ally_key == nil)
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "built", pid = PID }
  goal._bbk_cover = true
  A._reset_to_plan_position(state, goal)
  check("built blocker: record cleared, cover off", goal._bbk == nil and goal._bbk_cover == nil)
  local k0 = C.BLITZ_BLOCKER_PILL
  C.BLITZ_BLOCKER_PILL = false
  goal._bbk = { phase = "plan" }
  A._reset_to_plan_position(state, goal)
  check("knob off: untouched", goal._bbk and goal._bbk.phase == "plan")
  C.BLITZ_BLOCKER_PILL = k0
end

print("9f. GO margin skips only our own blocker square")
do
  local m0 = C.BLITZ_SPOT_LOS_MARGIN
  C.BLITZ_SPOT_LOS_MARGIN = 0.5
  local function margin_run(cover, extra)
    local state, goal = setup_take()
    local world = new_world()
    local p = { id = 9, mx = 103, my = 104, owner = "friendly", health = 15 }
    world.pills[9] = p
    world.pill_at[104 * 256 + 103] = { { id = 9, pill = p } }
    if extra then
      local q = { id = 8, mx = extra[1], my = extra[2], owner = "friendly", health = 15 }
      world.pills[8] = q
      world.pill_at[extra[2] * 256 + extra[1]] = { { id = 8, pill = q } }
    end
    goal._bbk = { pn = 0, mx = 103, my = 104, phase = "built", pid = PID }
    goal._bbk_cover = cover
    goal.aim_wx, goal.aim_wy = PMX * 256 + 128, PMY * 256 + 128   -- centre: through (103,104)
    local why = A._blitz_go_margin(state, goal, world, math.floor(SFX * 256), math.floor(SFY * 256), PMX, PMY, 1000)
    return why, goal
  end
  local why, g = margin_run(true)
  check("own blocker on the line: passes, aim kept", why == nil and g.aim_wx == PMX * 256 + 128, why)
  local why2, g2 = margin_run(nil)
  check("same pill not ours as cover: margin applies (re-aim or blocked)",
        why2 ~= nil or g2.aim_wx ~= PMX * 256 + 128 or g2.aim_wy ~= PMY * 256 + 128, why2)
  local why3, g3 = margin_run(true, { 102, 102 })
  check("another pill on the line still counts",
        why3 ~= nil or g3.aim_wx ~= PMX * 256 + 128 or g3.aim_wy ~= PMY * 256 + 128, why3)
  C.BLITZ_SPOT_LOS_MARGIN = m0
end

print("9f2. commander's shield spot asks the GO margin (BLITZ_CMDR_SPOT_MARGIN)")
do
  local m0, k0 = C.BLITZ_SPOT_LOS_MARGIN, C.BLITZ_CMDR_SPOT_MARGIN
  C.BLITZ_SPOT_LOS_MARGIN = 0.5
  local function blocked(on, role, block, own, cover)
    C.BLITZ_CMDR_SPOT_MARGIN = on
    local state, goal = setup_take()
    state.squad_role, state.squad_cmdr = role, role == "s" and 3 or nil
    goal._blitz = true
    local world = new_world()
    local function add(id, x, y)
      local p = { id = id, mx = x, my = y, owner = "friendly", health = 15 }
      world.pills[id] = p
      world.pill_at[y * 256 + x] = { { id = id, pill = p } }
    end
    if type(block) == "table" then for i, q in ipairs(block) do add(40 + i, q.mx, q.my) end
    elseif block then for i = -1, 1 do add(20 + i, 102, 104 + i); add(30 + i, 103 + i, 103) end end
    if own then add(9, 103, 104); goal._bbk = { pn = 0, mx = 103, my = 104, phase = "built", pid = PID }; goal._bbk_cover = true end
    return A.blitz_cmdr_spot_blocked(state, goal, world, { cx = SFX, cy = SFY, best_aim_idx = 1,
      aims = { { blockers = cover or {} } } }, PMX, PMY, 1000)
  end
  local cover = {}
  for i = -1, 1 do cover[#cover + 1] = { mx = 102, my = 104 + i }; cover[#cover + 1] = { mx = 103 + i, my = 103 } end
  check("cover standing in the shot itself: still refused", blocked(true, "c", true, false, cover) == true)
  -- Two pills beside the line: too close for the margin, shells still pass.
  local pair
  for ax = 101, 105 do for ay = 101, 105 do for bx = 101, 105 do for by = 101, 105 do
    local q = { { mx = ax, my = ay }, { mx = bx, my = by } }
    if not pair and blocked(true, "c", q) and not blocked(true, "c", q, false, q) then pair = q end
  end end end end
  check("found cover beside the line: refused as a stranger, taken as the scan's cover", pair ~= nil)
  if pair then
    check("only half of it is the scan's cover: refused", blocked(true, "c", pair, false, { pair[1] }) == true)
  end
  check("clear line: taken", blocked(true, "c", false) == false)
  check("every aim blocked: refused", blocked(true, "c", true) == true)
  check("own blocker only: taken", blocked(true, "c", false, true) == false)
  check("a soldier is not asked here", blocked(true, "s", true) == false)
  check("knob off: taken as before", blocked(false, "c", true) == false)
  C.BLITZ_SPOT_LOS_MARGIN, C.BLITZ_CMDR_SPOT_MARGIN = m0, k0
  check("on by default, off in keel and mast", C.BLITZ_CMDR_SPOT_MARGIN == true
        and C.PRESETS.keel.BLITZ_CMDR_SPOT_MARGIN == false and C.PRESETS.mast.BLITZ_CMDR_SPOT_MARGIN == false)
end

print("9g. re-aim around ally squares keeps off our own square")
do
  -- Our man is still building (no pill on the square yet), so only the
  -- wall set keeps the re-aim off it.
  local state, goal, info = setup_take()
  local world = new_world()
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "build", pid = PID, sent_tick = 999 }
  info.man_status = C.LGM_MOVING
  comms.process_message(1, "/info bbk 5 96 103 p", 1000, state)
  BB.update(state, world, info, goal, PMX, PMY, 1000)
  check("re-aimed", goal.aim_wx ~= nil)
  check("our aim misses our own square",
        goal.aim_wx and not shot_tiles(SFX, SFY, goal.aim_wx / 256, goal.aim_wy / 256)[104 * 256 + 103])
end

print("9h. two members on one square: lower player number keeps it")
do
  local function run(self_pn)
    local state, goal, info = setup_take()
    local world = new_world()
    info.player_number = self_pn
    info.carried_pills = 1
    AS.set_info(1, 1000, { goal = "attack_pill", target = tostring(PID), role = "s",
                           cmdr = tostring(self_pn), sqst = "y", sub = "approach", bd = "6",
                           bes = string.format("%.4f,%.4f", ASX, ASY) })
    BB.update(state, world, info, goal, PMX, PMY, 1000)
    local bk = goal._bbk
    local mx, my = bk.mx, bk.my
    comms.process_message(1, string.format("/info bbk 5 %d %d p", mx, my), 1001, state)
    bk.pick_tick = -1000
    BB.update(state, world, info, goal, PMX, PMY, 1030)
    return mx, my, goal._bbk
  end
  local mx, my, bk = run(0)
  check("pn 0 vs ally pn 1: keeps the square", bk.mx == mx and bk.my == my,
        string.format("(%d,%d)->(%s,%s)", mx, my, tostring(bk.mx), tostring(bk.my)))
  -- One blocker pill for the whole blitz (2026-12-19): the higher number builds none.
  mx, my, bk = run(2)
  check("pn 2 vs ally pn 1: builds none (one per blitz)", bk.mx == nil and bk.phase == "none", bk.phase)
  local one = C.BLITZ_PILL_BLOCKER_ONLY
  C.BLITZ_PILL_BLOCKER_ONLY = false
  mx, my, bk = run(2)
  C.BLITZ_PILL_BLOCKER_ONLY = one
  check("one-per-blitz off: pn 2 picks another square", bk.mx ~= nil and not (bk.mx == mx and bk.my == my),
        string.format("(%d,%d)->(%s,%s)", mx, my, tostring(bk.mx), tostring(bk.my)))
end

print("9i. GO hold: a plan holds only while it can still be built in time")
do
  -- Ally "p", no tank in view: man 0 + build 20 <= time left.
  local state, goal, info = setup_take()
  local world = new_world()
  comms.process_message(1, "/info bbk 5 96 103 p", 1000, state)
  check("ally plan: held at first GO", BB.go_hold(state, world, info, goal, PMX, PMY, 1000) == true)
  check("ally plan: held at +80 (20 left)", BB.go_hold(state, world, info, goal, PMX, PMY, 1080) == true)
  check("ally plan: released at +81 (19 left)", BB.go_hold(state, world, info, goal, PMX, PMY, 1081) == false)
  -- Our own plan: max(eta_last 50, man 10 + build 20) = 50 <= time left.
  local s2, g2, i2 = setup_take()
  g2._bbk = { pn = 0, mx = 103, my = 104, phase = "plan", pid = PID, eta_last = 50, man = 10 }
  check("own plan: held at first GO", BB.go_hold(s2, world, i2, g2, PMX, PMY, 1000) == true)
  check("own plan: held at +50 (50 left)", BB.go_hold(s2, world, i2, g2, PMX, PMY, 1050) == true)
  check("own plan: released at +51 (49 left)", BB.go_hold(s2, world, i2, g2, PMX, PMY, 1051) == false)
  -- Our own start with the order out: holds to the timeout.
  local s3, g3, i3 = setup_take()
  g3._bbk = { pn = 0, mx = 103, my = 104, phase = "start", pid = PID, eta_last = 500, man = 10,
              sent_tick = 999 }
  check("own start, order out: held at first GO", BB.go_hold(s3, world, i3, g3, PMX, PMY, 1000) == true)
  check("own start, order out: held at +99", BB.go_hold(s3, world, i3, g3, PMX, PMY, 1099) == true)
  -- Arena fix (bug 3): our own start, no order out: man 10 + build 20 <= left.
  local s4, g4, i4 = setup_take()
  g4._bbk = { pn = 0, mx = 103, my = 104, phase = "start", pid = PID, eta_last = 500, man = 10 }
  check("own start: held at first GO", BB.go_hold(s4, world, i4, g4, PMX, PMY, 1000) == true)
  check("own start: held at +70 (30 left)", BB.go_hold(s4, world, i4, g4, PMX, PMY, 1070) == true)
  check("own start: released at +71 (29 left)", BB.go_hold(s4, world, i4, g4, PMX, PMY, 1071) == false)
  check("own start: cancelled no_time", g4._bbk.phase == "cancel", g4._bbk.phase)
  -- A start on arrival with man 124 cannot fit a 100-tick hold at all.
  local s5, g5, i5 = setup_take()
  g5._bbk = { pn = 0, mx = 103, my = 104, phase = "start", pid = PID, eta_last = 0, man = 124 }
  check("start man 124: no hold", BB.go_hold(s5, world, i5, g5, PMX, PMY, 1000) == false)
  check("start man 124: cancelled", g5._bbk.phase == "cancel", g5._bbk.phase)
end

print("10. arena fixes and review round 3 (2026-12-08)")
do
  -- Bug 2: a blocker going up is followed in any substate, after GO too.
  local function up_world()
    local w = new_world()
    local p = { id = 9, mx = 103, my = 104, owner = "friendly", health = 15 }
    w.pills[9] = p
    w.pill_at[104 * 256 + 103] = { { id = 9, pill = p } }
    return w
  end
  local state, goal, info = setup_take()
  goal.substate = "in_range_position"
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "build", pid = PID, sent_tick = 990, out_tick = 991 }
  info.man_status = C.LGM_MOVING
  BB.pre_decide(state, up_world(), info, 1000)
  check("bug 2: built logged in another substate", goal._bbk.phase == "built"
        and goal._bbk.last_log == "built|pill_up", goal._bbk.last_log)
  check("bug 2: cover set before GO", goal._bbk_cover == true)
  local s2, g2, i2 = setup_take()
  g2._blitz_committed = true
  g2._bbk = { pn = 0, mx = 103, my = 104, phase = "build", pid = PID, sent_tick = 990, out_tick = 991 }
  i2.man_status = C.LGM_MOVING
  BB.pre_decide(s2, up_world(), i2, 1000)
  check("bug 2: built after GO, no cover", g2._bbk.phase == "built" and g2._bbk_cover == nil)
  local s3, g3, i3 = setup_take()
  g3._bbk = { pn = 0, mx = 103, my = 104, phase = "build", pid = PID, sent_tick = 990, out_tick = 991 }
  i3.man_status = C.LGM_DEAD
  BB.pre_decide(s3, new_world(), i3, 1000)
  check("bug 2: man dead = cancel", g3._bbk.phase == "cancel")

  -- Bug 1: own square key for start / build, built only as cover.
  local g = { _bbk = { mx = 103, my = 104, phase = "start" } }
  check("bug 1: start square left out", BB.own_square_key(g) == 104 * 256 + 103)
  g._bbk.phase = "build"
  check("bug 1: build square left out", BB.own_square_key(g) == 104 * 256 + 103)
  g._bbk.phase = "built"
  check("bug 1: built, no cover: counts", BB.own_square_key(g) == nil)
  g._bbk_cover = true
  check("bug 1: built cover left out", BB.own_square_key(g) == 104 * 256 + 103)
  g._bbk.phase = "plan"
  check("bug 1: plan counts", BB.own_square_key(g) == nil)

  -- Bug 7: a soldier's own square from its bbk.
  BB.rx(1, "5 96 103 b")
  check("bug 7: soldier square", BB.ally_square_key(1, 5) == 103 * 256 + 96)
  check("bug 7: other pill: none", BB.ally_square_key(1, 6) == nil)
  BB.rx(1, "5 96 103 c")
  check("bug 7: cancelled: none", BB.ally_square_key(1, 5) == nil)
  BB.rx(1, nil)

  -- R1 (Andrew 2026-12-08): several blockers per take; the old record is
  -- cleared on replan, the GO-hold budget is kept.
  local s4, g4 = setup_take()
  g4._bbk = { pn = 0, mx = 103, my = 104, phase = "built", pid = PID, sent_tick = 990 }
  g4._bbk_cover = true
  g4._bbk_hold_since, g4._bbk_hold_over = 900, true
  A._reset_to_plan_position(s4, g4)
  check("R1: built record cleared, cover off", g4._bbk == nil and g4._bbk_cover == nil)
  check("R1: hold budget kept", g4._bbk_hold_since == 900 and g4._bbk_hold_over == true)
  g4._bbk = { pn = 0, mx = 103, my = 104, phase = "cancel", pid = PID, sent_tick = 990 }
  A._reset_to_plan_position(s4, g4)
  check("R1: cancel record cleared", g4._bbk == nil)
  -- A fresh blocker after the hold is over: no hold, and a start that
  -- needs hold time is cancelled (left = 0).
  local w4, i4 = new_world(), select(3, setup_take())
  g4._bbk = { pn = 0, mx = 103, my = 104, phase = "start", pid = PID, man = 10 }
  check("R1: second blocker adds no hold", BB.go_hold(s4, w4, i4, g4, PMX, PMY, 1100) == false)
  -- Hold still running at the replan (since set, not over): the new plan
  -- reads the time already held (budget per take).
  local s5r, g5r, i5r = setup_take()
  g5r._bbk_hold_since = 1000
  g5r._bbk = { pn = 0, mx = 103, my = 104, phase = "plan", pid = PID, eta_last = 50, man = 10 }
  check("R1: running hold: plan inside budget holds", BB.go_hold(s5r, w4, i5r, g5r, PMX, PMY, 1040) == true)
  check("R1: running hold: ends at budget", BB.go_hold(s5r, w4, i5r, g5r, PMX, PMY, 1051) == false)

  -- R2: our own pill on the square in start = cancel.
  local s5, g5, i5 = setup_take()
  i5.carried_pills = 1
  g5._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 1000, pid = PID }
  check("R2: own pill on start square: no order", BB.build_cmd(s5, up_world(), i5, 1000, nil) == nil)
  check("R2: own pill on start square: cancel", g5._bbk.phase == "cancel", g5._bbk.phase)

  -- R3: yield to a member past plan even with a higher pn.
  local function run(st)
    local st0, gl, inf = setup_take()
    local w = new_world()
    inf.player_number = 0
    inf.carried_pills = 1
    AS.set_info(1, 1000, { goal = "attack_pill", target = tostring(PID), role = "s",
                           cmdr = "0", sqst = "y", sub = "approach", bd = "6",
                           bes = string.format("%.4f,%.4f", ASX, ASY) })
    BB.update(st0, w, inf, gl, PMX, PMY, 1000)
    local bk = gl._bbk
    local mx, my = bk.mx, bk.my
    comms.process_message(1, string.format("/info bbk 5 %d %d %s", mx, my, st), 1001, st0)
    bk.pick_tick = -1000
    bk.phase = "plan"
    BB.update(st0, w, inf, gl, PMX, PMY, 1030)
    return mx, my, gl._bbk
  end
  local mx, my, bk = run("b")
  check("R3: pn 0 vs ally pn 1 building: picks another square",
        bk.mx == nil or not (bk.mx == mx and bk.my == my),
        string.format("(%d,%d)->(%s,%s)", mx, my, tostring(bk.mx), tostring(bk.my)))

  -- R5 and the trip name.
  local DG, BK, FV = require("danger"), require("builder_keepout"), require("focus_vote")
  local cd0, lcd0, sd0, dn0, ko0, mp0 = DG.lgm_certain_death, DG.log_certain_death,
    C.BUILDER_SEND_CERTAIN_DEATH_ONLY, BK.deny, C.BUILDER_ENEMY_TANK_KEEPOUT, FV.may_place
  FV.may_place = function() return true end
  C.BUILDER_ENEMY_TANK_KEEPOUT = false
  C.BUILDER_SEND_CERTAIN_DEATH_ONLY = true
  DG.lgm_certain_death = function() return { shooter = 1 } end
  DG.log_certain_death = function() end
  local s6, g6, i6 = setup_take()
  i6.carried_pills = 1
  g6._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 1000, pid = PID }
  check("R5: certain death: no order", BB.build_cmd(s6, new_world(), i6, 1000, nil) == nil)
  check("R5: certain death: wait, no cancel", g6._bbk.phase == "start" and g6._bbk.sent_tick == nil
        and g6._bbk.last_log == "wait|certain_death", g6._bbk.last_log)
  DG.lgm_certain_death = function() return nil end
  check("R5: safe: order goes out", BB.build_cmd(s6, new_world(), i6, 1001, nil) ~= nil)
  C.BUILDER_SEND_CERTAIN_DEATH_ONLY = false
  C.BUILDER_ENEMY_TANK_KEEPOUT = true
  BK.deny = function() return true, { trip = true, refuse = true } end
  local s7, g7, i7 = setup_take()
  i7.carried_pills = 1
  g7._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 1000, pid = PID }
  BB.build_cmd(s7, new_world(), i7, 1000, nil)
  check("nit: trip limit logged why=trip", g7._bbk.last_log == "cancel|trip", g7._bbk.last_log)
  BK.deny = function() return true, { mx = 1 } end
  g7._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 1000, pid = PID }
  BB.build_cmd(s7, new_world(), i7, 1000, nil)
  check("nit: keep-out logged why=keepout", g7._bbk.last_log == "cancel|keepout", g7._bbk.last_log)
  DG.lgm_certain_death, DG.log_certain_death, C.BUILDER_SEND_CERTAIN_DEATH_ONLY = cd0, lcd0, sd0
  BK.deny, C.BUILDER_ENEMY_TANK_KEEPOUT, FV.may_place = dn0, ko0, mp0

  -- Nit: the GO release names its reason.
  local s8, g8, i8 = setup_take()
  local w8 = new_world()
  comms.process_message(1, "/info bbk 5 96 103 p", 1000, s8)
  g8._bbk = { pn = 0, phase = "none" }
  BB.go_hold(s8, w8, i8, g8, PMX, PMY, 1000)
  BB.go_hold(s8, w8, i8, g8, PMX, PMY, 1081)
  check("nit: release not logged as built", g8._bbk.last_log:find("^release|") ~= nil, g8._bbk.last_log)

  -- Nit: on_commit cancels plan / start only.
  local g9 = { _bbk = { phase = "plan" } }
  BB.on_commit(g9, { player_number = 0 }, 1000)
  check("on_commit: plan cancelled", g9._bbk.phase == "cancel")
  g9._bbk.phase = "build"
  BB.on_commit(g9, { player_number = 0 }, 1000)
  check("on_commit: build kept", g9._bbk.phase == "build")
  -- Round 4 finding 3: a start whose order is out is a build, not cancelled.
  g9._bbk = { phase = "start" }
  BB.on_commit(g9, { player_number = 0 }, 1000)
  check("on_commit: start not sent -> cancelled", g9._bbk.phase == "cancel")
  local s10, g10, i10 = setup_take()
  g10._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 998, sent_tick = 999, pid = PID }
  BB.on_commit(g10, i10, 1000)
  check("on_commit: start with sent_tick kept", g10._bbk.phase == "start", g10._bbk.phase)
  g10._blitz_committed = true
  i10.man_status = C.LGM_MOVING
  BB.pre_decide(s10, new_world(), i10, 1001)
  check("  pre_decide after GO turns it to build", g10._bbk.phase == "build", g10._bbk.phase)
end

print("7b. GO hold timeout keeps a start whose order is out (round 4 finding 3)")
do
  local t0 = C.BLITZ_BLOCKER_TIMEOUT_TICKS
  C.BLITZ_BLOCKER_TIMEOUT_TICKS = 100
  local state, goal, info = setup_take()
  local world = new_world()
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 999, sent_tick = 1099, pid = PID }
  check("held at first GO (own start)", BB.go_hold(state, world, info, goal, PMX, PMY, 1000) == true)
  check("timeout at +100 releases GO", BB.go_hold(state, world, info, goal, PMX, PMY, 1100) == false)
  check("  sent start not cancelled", goal._bbk.phase == "start", goal._bbk.phase)
  local s2, g2, i2 = setup_take()
  g2._bbk = { pn = 0, mx = 103, my = 104, phase = "start", start_tick = 999, pid = PID, man = 1 }
  BB.go_hold(s2, world, i2, g2, PMX, PMY, 1000)
  BB.go_hold(s2, world, i2, g2, PMX, PMY, 1100)
  check("  unsent start at timeout: cancelled", g2._bbk.phase == "cancel", g2._bbk.phase)
  C.BLITZ_BLOCKER_TIMEOUT_TICKS = t0
end

print("5b. option A: the man leaves while our tank still drives in")
do
  -- We are last (the ally is parked, rdy=1). Our tank drives along the
  -- standoff ray to the setup point; grass speed (speed 0 = 12), man on
  -- road at 16.
  local SETX, SETY = BB.setup_point(PMX, PMY, SFX, SFY)
  local ux, uy = SETX - (PMX + 0.5), SETY - (PMY + 0.5)
  local ul = math.sqrt(ux * ux + uy * uy)
  ux, uy = ux / ul, uy / ul
  local function at(d)
    local state, goal, info = setup_take()
    goal.substate = "approach"
    goal.approach_fx, goal.approach_fy = SETX, SETY
    info.carried_pills = 1
    info.tankx = math.floor((SETX + ux * d) * 256)
    info.tanky = math.floor((SETY + uy * d) * 256)
    return state, goal, info
  end
  -- 2 tiles out: our ETA <= man + build: start now, en route.
  local state, goal, info = at(2)
  local world = new_world()
  BB.update(state, world, info, goal, PMX, PMY, 1000)
  local bk = goal._bbk
  check("2 tiles out: square picked", bk and bk.mx ~= nil, bk and bk.phase)
  check("2 tiles out: start en route", bk and bk.phase == "start" and bk.last_log == "start|en_route",
        bk and bk.last_log)
  check("2 tiles out: eta_last <= man + build", bk and bk.eta_last <= bk.man + C.LGM_BUILD_TIME,
        bk and string.format("eta=%s man=%s", tostring(bk.eta_last), tostring(bk.man)))
  local cmd = BB.build_cmd(state, world, info, 1000, nil)
  check("2 tiles out: PBOX order goes out while driving",
        cmd and cmd.action == BUILDMODE_PBOX and cmd.x == bk.mx and cmd.y == bk.my)
  -- 30 tiles out: too early, wait (self_last).
  local s2, g2, i2 = at(30)
  BB.update(s2, world, i2, g2, PMX, PMY, 1000)
  local b2 = g2._bbk
  check("30 tiles out: plan, not started", b2 and b2.phase == "plan", b2 and b2.phase)
  check("30 tiles out: logged wait self_last", b2 and b2.last_log == "wait|self_last", b2 and b2.last_log)
  check("30 tiles out: eta_last > man + build", b2 and b2.eta_last > b2.man + C.LGM_BUILD_TIME,
        b2 and string.format("eta=%s man=%s", tostring(b2.eta_last), tostring(b2.man)))
  -- Drive in tile by tile: the first start comes with eta_last <= man + build
  -- and our tank still short of the setup point.
  local started_d
  for d = 29, 0, -1 do
    local tx, ty = SETX + ux * d, SETY + uy * d
    i2.tankx, i2.tanky = math.floor(tx * 256), math.floor(ty * 256)
    b2.pick_tick = -1000
    BB.update(s2, world, i2, g2, PMX, PMY, 2000 + (29 - d) * 30)
    if b2.phase == "start" then started_d = d; break end
  end
  check("driving in: starts before arrival", started_d ~= nil and started_d > 0, started_d)
  check("driving in: not too early (eta_last <= man + build)",
        b2.phase == "start" and b2.eta_last <= b2.man + C.LGM_BUILD_TIME,
        string.format("eta=%s man=%s", tostring(b2.eta_last), tostring(b2.man)))
  -- One tile further out it was still a wait.
  local s4, g4, i4 = at((started_d or 0) + 1)
  BB.update(s4, world, i4, g4, PMX, PMY, 1000)
  check("one tile further out: still wait", g4._bbk and g4._bbk.phase == "plan", g4._bbk and g4._bbk.phase)
  -- no_time still works: hold over (0 left), start on arrival = cancel.
  local s3, g3, i3 = setup_take()
  i3.carried_pills = 1
  g3._bbk_hold_over = true
  BB.update(s3, world, i3, g3, PMX, PMY, 1000)
  check("no hold left: cancelled why=no_time", g3._bbk and g3._bbk.phase == "cancel"
        and (g3._bbk.last_log or ""):find("^cancel|no_time") ~= nil, g3._bbk and g3._bbk.last_log)
  -- start_verdict: last ourselves, close enough = start (was wait).
  local v, _, self_last = BB.start_verdict(50, { 0, 5 }, 32, 20)
  check("last ourselves, 50 <= 52: start en route", v == "start" and self_last == true, v)
end

print("11. a member that joins late gets our bbk at once (bug fix 2026-12-08)")
do
  local state, goal, info = setup_take()
  -- Commander p0 with ally p1 already in the take; our blocker is building.
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "build", sent_tick = 990, out_tick = 991, pid = PID }
  local sent = {}
  local function try_send(msg) sent[#sent + 1] = msg; return true end
  check("first tick: p1 is new", BB.new_member(state, info, 1000) == 1)
  BB.tx(state, 1000, BB.new_member(state, info, 1000), try_send)
  check("change: bbk sent", sent[#sent] == "/info bbk 5 103 104 b", sent[#sent])
  -- Drain the change resends (3, 5 ticks apart), then nothing until heartbeat.
  for t = 1001, 1040 do BB.tx(state, t, BB.new_member(state, info, t), try_send) end
  check("3 change resends, then quiet", #sent == 4, #sent)
  check("same set: no join", BB.new_member(state, info, 1041) == nil)
  BB.tx(state, 1041, nil, try_send)
  check("no send at 1041 (heartbeat at 1300)", #sent == 4, #sent)
  -- p2 joins as a soldier of ours at 1050.
  AS.set_info(2, 1050, { goal = "attack_pill", target = tostring(PID), role = "s",
                         cmdr = "0", sqst = "y", sub = "approach",
                         bes = string.format("%.4f,%.4f", ASX, ASY + 3) })
  local j = BB.new_member(state, info, 1050)
  check("p2 detected as joined", j == 2, j)
  BB.tx(state, 1050, j, try_send)
  check("join: bbk resent at once", #sent == 5 and sent[5] == "/info bbk 5 103 104 b", sent[#sent])
  check("next tick: p2 no longer new", BB.new_member(state, info, 1051) == nil)
  for t = 1051, 1080 do BB.tx(state, t, nil, try_send) end
  check("join: 3 more resends", #sent == 8, #sent)
  -- Chat slot busy on the join tick: the resend goes out on the next tick.
  AS.set_info(3, 1100, { goal = "attack_pill", target = tostring(PID), role = "s",
                         cmdr = "0", sqst = "y", sub = "approach",
                         bes = string.format("%.4f,%.4f", ASX - 1, ASY + 3) })
  local j3 = BB.new_member(state, info, 1100)
  check("p3 joined", j3 == 3, j3)
  BB.tx(state, 1100, j3, function() return false end)
  BB.tx(state, 1101, BB.new_member(state, info, 1101), try_send)
  check("busy slot: resent next tick", #sent == 9, #sent)
  -- A soldier still negotiating (sqst nego) is not a member yet.
  AS.set_info(4, 1200, { goal = "attack_pill", target = tostring(PID), role = "s",
                         cmdr = "0", sqst = "nego", sub = "approach" })
  check("nego soldier: no join", BB.new_member(state, info, 1200) == nil)
  -- No payload of ours: a join sends nothing.
  local s2, g2, i2 = setup_take()
  local sent2 = {}
  BB.tx(s2, 1000, BB.new_member(s2, i2, 1000), function(m) sent2[#sent2 + 1] = m; return true end)
  check("no payload: nothing sent on join", #sent2 == 0, #sent2)
  -- Off a blitz: no join, seen set cleared.
  g2._blitz = nil
  check("off a blitz: nil", BB.new_member(s2, i2, 1001) == nil and s2._bbk_seen == nil)
end

-- ── 12. Waste fixes (2026-12-08, arena A take 1) ─────────────────────────
print("12a. pick_square tests our aim as the commander's arbitration does")
do
  check("LOS margin on (HELM)", (C.BLITZ_SPOT_LOS_MARGIN or 0) > 0, C.BLITZ_SPOT_LOS_MARGIN)
  local world0 = new_world()
  local cands = BB.candidates(world0, PMX, PMY, SFX, SFY, math.floor(SFX), math.floor(SFY))
  local base = BB.pick_square({ world = world0, pmx = PMX, pmy = PMY,
    tank_fx = SFX, tank_fy = SFY, spot_fx = SFX, spot_fy = SFY,
    setup_fx = SFX, setup_fy = SFY, wallset = {}, members = {}, cands = cands })
  check("empty map: a square is picked", base ~= nil)
  -- Find a live pill tile that the old plain 5-aim shell test lets through
  -- for this square (no tile on the shell path) but the LOS margin fails
  -- for every aim: the case the commander rejected after the man left.
  local hit = nil
  if base then
    local k0 = base.my * 256 + base.mx
    for by = PMY - 1, PMY + 8 do
      for bx = PMX - 1, PMX + 8 do
        local k = by * 256 + bx
        if not hit and k ~= k0 and not (bx == PMX and by == PMY)
           and not (bx == math.floor(SFX) and by == math.floor(SFY)) then
          local w = new_world()
          w.pills[77] = { mx = bx, my = by, health = 8, owner = "friendly" }
          w.pill_at[k] = { { id = 77 } }
          local ws = { [k0] = true }
          local old = A._blitz_clear_aim(SFX, SFY, PMX, PMY, ws, w)
          local new = BB._own_aim(SFX, SFY, PMX, PMY, ws, w, base.mx, base.my)
          if old and not new then hit = { bx = bx, by = by, w = w } end
        end
      end
    end
  end
  check("a pill the old test missed and the margin catches", hit ~= nil)
  if hit then
    -- No commander member here: the pre-SPOT_NO_MOVE pick (knob off).
    local k_nm = C.BLITZ_BLOCKER_SPOT_NO_MOVE
    C.BLITZ_BLOCKER_SPOT_NO_MOVE = false
    local sq, _, rej = BB.pick_square({ world = hit.w, pmx = PMX, pmy = PMY,
      tank_fx = SFX, tank_fy = SFY, spot_fx = SFX, spot_fy = SFY,
      setup_fx = SFX, setup_fy = SFY, wallset = {}, members = {}, cands = cands, arb = true })
    C.BLITZ_BLOCKER_SPOT_NO_MOVE = k_nm
    local r = nil
    for _, e in ipairs(rej or {}) do if e.mx == base.mx and e.my == base.my then r = e.why end end
    check("that square is rejected: own_aim_blocked", r == "own_aim_blocked", r)
    -- Whatever square is picked now, the commander's arbitration (square
    -- pending, our bbk square as own_k) accepts our spot. Same for the old
    -- square: rejected, as in the arena (shot_blocked).
    local SQ = require("squad")
    if sq then
      local k = sq.my * 256 + sq.mx
      hit.w.pending_pill_at = { [k] = true }
      check("picked square: commander's shot test passes",
            SQ._blitz_spot_shot_blocked(hit.w, SFX, SFY, PMX, PMY, 1, 1, true, k) == false)
    end
    local k0 = base.my * 256 + base.mx
    hit.w.pending_pill_at = { [k0] = true }
    check("old square: commander rejects it",
          SQ._blitz_spot_shot_blocked(hit.w, SFX, SFY, PMX, PMY, 1, 1, true, k0) == true)
    hit.w.pending_pill_at = nil
  end
  -- Margin 0 (KEEL-like): the old 5-aim test, unchanged.
  local saved = C.BLITZ_SPOT_LOS_MARGIN
  C.BLITZ_SPOT_LOS_MARGIN = 0
  if hit and base then
    local ws = { [base.my * 256 + base.mx] = true }
    local ax = BB._own_aim(SFX, SFY, PMX, PMY, ws, hit.w, base.mx, base.my)
    check("margin 0: old test (aim found)", ax ~= nil)
  end
  C.BLITZ_SPOT_LOS_MARGIN = saved
end

print("12e. a soldier's square must not block the commander's GO gate")
do
  local world0 = new_world()
  local cands = BB.candidates(world0, PMX, PMY, SFX, SFY, math.floor(SFX), math.floor(SFY))
  local pcx, pcy = PMX + 0.5, PMY + 0.5
  -- Walk the commander's standoff around the pill (radius 7.4, 2 degree
  -- steps) until a soldier pick rejects a square only for the commander's
  -- GO gate from its run-up ray (cmdr_go_p0).
  local found = nil
  for deg = 0, 358, 2 do
    local r = math.rad(deg)
    local cfx, cfy = pcx + math.cos(r) * 7.4, pcy + math.sin(r) * 7.4
    local stfx, stfy = BB.setup_point(PMX, PMY, cfx, cfy)
    local m = { pn = 0, cmdr = true, spot_fx = cfx, spot_fy = cfy, setup_fx = stfx, setup_fy = stfy }
    local sq, _, rej = BB.pick_square({ world = world0, pmx = PMX, pmy = PMY,
      tank_fx = SFX, tank_fy = SFY, spot_fx = SFX, spot_fy = SFY,
      setup_fx = SFX, setup_fy = SFY, wallset = {}, members = { m }, cands = cands, arb = true })
    for _, e in ipairs(rej or {}) do
      if not found and e.why == "cmdr_go_p0" then found = { m = m, sq = sq, e = e, deg = deg } end
    end
    if found then break end
  end
  check("a commander bearing where a square is rejected: cmdr_go_p0", found ~= nil,
        found and ("deg=" .. found.deg))
  if found then
    local m, e = found.m, found.e
    -- The rejected square: the GO gate passes from some origin on the
    -- commander's run-up ray without it and fails with it.
    local spoiled = false
    for _, t in ipairs({ 0, 0.5, 1 }) do
      local ofx = m.spot_fx + (m.setup_fx - m.spot_fx) * t
      local ofy = m.spot_fy + (m.setup_fy - m.spot_fy) * t
      local k = e.my * 256 + e.mx
      if BB._go_test(ofx, ofy, PMX, PMY, {}, world0, nil)
         and not BB._go_test(ofx, ofy, PMX, PMY, { [k] = true }, world0, k) then spoiled = true end
    end
    check("rejected square spoils the commander's GO gate", spoiled)
    if found.sq then
      local k = found.sq.my * 256 + found.sq.mx
      local ok = true
      for _, t in ipairs({ 0, 0.5, 1 }) do
        local ofx = m.spot_fx + (m.setup_fx - m.spot_fx) * t
        local ofy = m.spot_fy + (m.setup_fy - m.spot_fy) * t
        if BB._go_test(ofx, ofy, PMX, PMY, {}, world0, nil)
           and not BB._go_test(ofx, ofy, PMX, PMY, { [k] = true }, world0, k) then ok = false end
      end
      check("picked square keeps the commander's GO gate open", ok)
    end
    -- The commander's own pick (arb nil) does not run this test.
    local _, _, rej2 = BB.pick_square({ world = world0, pmx = PMX, pmy = PMY,
      tank_fx = SFX, tank_fy = SFY, spot_fx = SFX, spot_fy = SFY,
      setup_fx = SFX, setup_fy = SFY, wallset = {}, members = { m }, cands = cands })
    local cmdr_rej = false
    for _, x in ipairs(rej2 or {}) do if x.why == "cmdr_go_p0" then cmdr_rej = true end end
    check("commander's own pick: no cmdr_go reject", not cmdr_rej)
  end
end

print("12b. arbitration: own square left out of the margin AND the shell walk")
do
  local SQ = require("squad")
  -- Soldier spot due east of the pill; its pending blocker (103,100) sits
  -- on all 5 shell lines (the arena t=334-336 case: margin skipped it,
  -- the shell walk did not, every aim failed, no reject line).
  local K = 100 * 256 + 103
  local w = new_world()
  w.pending_pill_at = { [K] = true }
  check("own_k: spot accepted",
        SQ._blitz_spot_shot_blocked(w, 108.0, 100.5, PMX, PMY, 334, 1, true, K) == false)
  check("no own_k: rejected (as before)",
        SQ._blitz_spot_shot_blocked(w, 108.0, 100.5, PMX, PMY, 334, 1, true, nil) == true)
  -- Another member's pending square on the line still blocks.
  w.pending_pill_at[100 * 256 + 105] = true
  check("own_k: another pending square still rejects",
        SQ._blitz_spot_shot_blocked(w, 108.0, 100.5, PMX, PMY, 334, 1, true, K) == true)
end

print("12c. PP_HOLD_LGM does not hold a member whose man is out on its blocker")
do
  -- man_on_job: set by the build order, kept over a replan, cleared once
  -- the man is back.
  local state, goal, info = setup_take()
  goal.substate = "approach"
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "start", pid = PID, start_tick = 999 }
  info.carried_pills, info.trees = 1, 10
  local cmd = BB.build_cmd(state, new_world(), info, 1000, nil)
  check("order out: PBOX", cmd and cmd.action == BUILDMODE_PBOX)
  check("order out: job flag set", goal._bbk_job_out == 1000, goal._bbk_job_out)
  check("same tick, man in tank: not on job", BB.man_on_job(goal, info, 1000) == false)
  check("flag kept (man leaves next tick)", goal._bbk_job_out == 1000)
  info.man_status = C.LGM_MOVING
  check("man out: on job", BB.man_on_job(goal, info, 1001) == true)
  BB.on_replan(goal, 1002)
  check("replan: still on job", BB.man_on_job(goal, info, 1003) == true)
  info.man_status = C.LGM_INTANK
  check("man back: not on job, flag cleared", BB.man_on_job(goal, info, 1100) == false
        and goal._bbk_job_out == nil)
  check("no flag: not on job", BB.man_on_job({}, info, 1100) == false)

  -- attack.update_attack_substate in plan_position, man out walking.
  A.advance_pill_eval_chunk = A.advance_pill_eval_chunk or function() return "in_progress" end
  local function run(job, knob)
    local K0 = C.BLITZ_BLOCKER_PILL
    C.BLITZ_BLOCKER_PILL = knob
    local DBG = _G.BRAIN_DEBUG_MODE
    _G.BRAIN_DEBUG_MODE = true
    AS.init()
    BB.rx(0, nil)
    AS.set_info(0, 1200, { goal = "attack_pill", target = tostring(PID), role = "c",
                           sqst = "blitz", sub = "approach" })
    local w = { pills = { [PID] = { mx = PMX, my = PMY, health = 15, owner = "hostile" } },
                pill_at = {}, bases = {}, tanks = {}, base_at = {} }
    local g = { kind = "attack_pill", target_id = PID, mx = PMX, my = PMY,
                substate = "plan_position", _blitz = true, _bbk_job_out = job }
    local st = { tick = 1200, phase = "mid", goal = g, squad_role = "s",
                 squad_cmdr = 0, squad_blitz_target = PID, squad_blitz_accepted = 0,
                 _pill_eval_cache = {}, _pill_eval_progress = {} }
    local inf = { player_number = 1, armour = 40, shells = 40, carried_pills = 0,
                  mines = 0, trees = 0, tankx = 108 * 256, tanky = 108 * 256,
                  man_status = C.LGM_MOVING, objects = {}, gameinfo = {},
                  direction = 0, tank_angle = 0, speed = 0 }
    local ok, err = xpcall(function() return A.update_attack_substate(g, st, w, inf) end, debug.traceback)
    _G.BRAIN_DEBUG_MODE = DBG
    C.BLITZ_BLOCKER_PILL = K0
    return g, ok, err
  end
  local g1, ok1, e1 = run(1100, true)
  check("blocker job: no error", ok1, e1)
  check("blocker job: no PP hold", g1._pp_hold_since == nil and g1._pp_hold_bbk_logged == true,
        tostring(g1._pp_hold_since))
  local g2, ok2, e2 = run(nil, true)
  check("other job: no error", ok2, e2)
  if HAS_PRINT2 then
    check("other job: PP hold (as before)", g2._pp_hold_since ~= nil)
  end
  local g3, ok3, e3 = run(1100, false)
  check("knob off: no error", ok3, e3)
  if HAS_PRINT2 then
    check("knob off: PP hold (as before)", g3._pp_hold_since ~= nil)
  end
end

print("12d. a replan keeps a blocker whose build order is out")
do
  local K = 104 * 256 + 103
  -- build: kept, followed to built in plan_position, cover + own square.
  local state, goal, info = setup_take()
  local world = new_world()
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "build", sent_tick = 990, out_tick = 991, pid = PID }
  goal._bbk_ally_key = "1:96,103"
  info.man_status = C.LGM_MOVING
  BB.on_replan(goal, 1000)
  check("build: record kept", goal._bbk and goal._bbk.phase == "build")
  check("build: ally re-aim key reset", goal._bbk_ally_key == nil)
  -- Round 5 finding 6: off_spot is not our square and not on the air.
  check("build off_spot: not broadcast before GO (R5-6)", BB.tx_payload(state) == nil, BB.tx_payload(state))
  check("build off_spot: not our own square (R5-6)", BB.own_square_key(goal) == nil, BB.own_square_key(goal))
  do
    local k_nm = C.BLITZ_BLOCKER_SPOT_NO_MOVE
    C.BLITZ_BLOCKER_SPOT_NO_MOVE = true
    goal._blitz_committed = true
    check("build off_spot after GO: still 'b' (placer keeps quick repair)",
          BB.tx_payload(state) == "5 103 104 b", BB.tx_payload(state))
    goal._blitz_committed = nil
    C.BLITZ_BLOCKER_SPOT_NO_MOVE = k_nm
  end
  goal.substate = "plan_position"
  local p = { id = 9, mx = 103, my = 104, owner = "friendly", health = 15 }
  world.pills[9] = p
  world.pill_at[K] = { { id = 9, pill = p } }
  check("build: marked off_spot (round 4 finding 11)", goal._bbk.off_spot == true)
  check("build: off_spot does not hold GO", BB.go_hold(state, world, info, goal, PMX, PMY, 1001) == false)
  BB.pre_decide(state, world, info, 1010)
  check("build: built in plan_position", goal._bbk.phase == "built", goal._bbk.phase)
  check("build: NOT our cover at the new standoff", goal._bbk_cover == nil)
  check("built off_spot: not our own square", BB.own_square_key(goal) == nil)
  check("built off_spot: quick repair still ours", BB.own_built_square(goal, 103, 104) == true)
  goal.substate = "approach"
  goal._blitz_committed = nil
  BB.update(state, world, info, goal, PMX, PMY, 1011)
  check("built off_spot: M.update drops it (fresh plan possible)",
        goal._bbk == nil or goal._bbk.mx ~= 103 or goal._bbk.my ~= 104,
        goal._bbk and goal._bbk.phase)
  -- start with the order out: kept, turns to build once the man is out.
  local s2, g2, i2 = setup_take()
  g2._bbk = { pn = 0, mx = 103, my = 104, phase = "start", sent_tick = 999, pid = PID }
  BB.on_replan(g2, 1000)
  check("start, order out: kept", g2._bbk and g2._bbk.phase == "start")
  check("start off_spot: not our own square (R5-6)", BB.own_square_key(g2) == nil)
  check("start off_spot: not broadcast (R5-6)", BB.tx_payload(s2) == nil, BB.tx_payload(s2))
  g2.substate = "plan_position"
  i2.man_status = C.LGM_MOVING
  BB.pre_decide(s2, new_world(), i2, 1001)
  check("start, man out: build in plan_position", g2._bbk.phase == "build", g2._bbk.phase)
  -- start not yet sent, plan, built: dropped as before.
  for _, ph in ipairs({ "start", "plan", "built", "cancel" }) do
    local g = { _bbk = { pn = 0, mx = 103, my = 104, phase = ph, pid = PID }, _bbk_cover = (ph == "built") or nil }
    BB.on_replan(g, 1000)
    check(ph .. " (no order out): dropped", g._bbk == nil and g._bbk_cover == nil)
  end
end

-- ── 13. C.BLITZ_BLOCKER_SPOT_NO_MOVE (Andrew 2026-12-08, arena A take 1) ──
-- Arena A take 1 (coverG) moved by (-40,-25): pill (140,125) -> (100,100).
-- Soldier p1 standoff (134.44,129.74), tank (131.71,129.32); commander p0
-- standoff (133.13,124.86), parked at (132.02,124.66). The soldier built
-- (139,125) -> (99,100): its view of p0 was stale (goal=explore), so the
-- member list was empty and no commander test ran.
print("13. blocker spot works for both tanks with no move (SPOT_NO_MOVE)")
do
  check("knob HELM true", C.BLITZ_BLOCKER_SPOT_NO_MOVE == true)
  check("PRESETS.mast false", C.PRESETS.mast.BLITZ_BLOCKER_SPOT_NO_MOVE == false)
  check("PRESETS.keel false", C.PRESETS.keel.BLITZ_BLOCKER_SPOT_NO_MOVE == false)
  local SP = { 94.4383, 104.7445 }
  local TK = { 91.71, 104.32 }
  local CS = { 93.1282, 99.8550 }
  local LIVE = { 92.02, 99.66 }
  local K99 = 100 * 256 + 99
  local sstx, ssty = BB.setup_point(PMX, PMY, SP[1], SP[2])
  local cstx, csty = BB.setup_point(PMX, PMY, CS[1], CS[2])
  local world0 = new_world()
  local cands = BB.candidates(world0, PMX, PMY, SP[1], SP[2], math.floor(TK[1]), math.floor(TK[2]))
  local function pick(members, knob)
    local k0 = C.BLITZ_BLOCKER_SPOT_NO_MOVE
    C.BLITZ_BLOCKER_SPOT_NO_MOVE = knob
    local sq, why, rej = BB.pick_square({ world = world0, pmx = PMX, pmy = PMY,
      tank_fx = TK[1], tank_fy = TK[2], spot_fx = SP[1], spot_fy = SP[2],
      setup_fx = sstx, setup_fy = ssty, wallset = {}, members = members, cands = cands, arb = true })
    C.BLITZ_BLOCKER_SPOT_NO_MOVE = k0
    return sq, why, rej
  end
  local function cmdr(parked)
    return { pn = 0, cmdr = true, spot_fx = CS[1], spot_fy = CS[2], setup_fx = cstx, setup_fy = csty,
             pos_fx = parked and LIVE[1] or 91.5, pos_fy = parked and LIVE[2] or 99.6,
             speed = parked and 0 or 12, ready = parked or false }
  end
  -- The arena square spoils the commander's GO gate from where it stood.
  check("A1: GO gate from the live spot passes with no square",
        BB._go_test(LIVE[1], LIVE[2], PMX, PMY, {}, world0, nil) == true)
  check("A1: (99,100) fails it",
        BB._go_test(LIVE[1], LIVE[2], PMX, PMY, { [K99] = true }, world0, K99) == false)
  check("A1: (99,100) is a candidate", (function()
    for _, c in ipairs(cands) do if c.mx == 99 and c.my == 100 then return true end end
    return false end)())
  -- a) stale view (no member): knob off picks with no commander test (old).
  local sq0 = pick({}, false)
  check("knob off, no commander in view: a square is picked (old)", sq0 ~= nil)
  local sq1, why1 = pick({}, true)
  check("knob on, no commander in view: no pick, why=no_cmdr_view",
        sq1 == nil and why1 == "no_cmdr_view", why1)
  -- b) commander parked: its GO gate from the live spot.
  -- Only (99,100) on offer: the arena's one surviving square.
  local all = cands
  local c99 = {}
  for _, c in ipairs(all) do if c.mx == 99 and c.my == 100 then c99[1] = c end end
  cands = c99
  local sq0b = pick({}, false)
  check("knob off, no commander in view: (99,100) picked (arena A1)",
        sq0b and sq0b.mx == 99 and sq0b.my == 100, sq0b and string.format("(%d,%d)", sq0b.mx, sq0b.my))
  local sq2, why2, rej2 = pick({ cmdr(true) }, true)
  local r99 = nil
  for _, e in ipairs(rej2 or {}) do if e.mx == 99 and e.my == 100 then r99 = e.why end end
  -- Rejected by a commander test (its standoff margin is tried first).
  check("knob on, parked: (99,100) rejected for p0", r99 ~= nil and r99:match("_p0$") ~= nil, r99)
  check("knob on, parked, only (99,100): no square for both = skip", sq2 == nil and why2 == "all_rejected", why2)
  cands = all
  sq2, why2 = pick({ cmdr(true) }, true)
  if sq2 then
    local k = sq2.my * 256 + sq2.mx
    check("knob on, parked: picked square keeps the live GO gate open",
          BB._go_test(LIVE[1], LIVE[2], PMX, PMY, { [k] = true }, world0, k))
    check("knob on, parked: pick verified", sq2.cmdr_unverified == nil)
  else
    check("knob on, parked: no square works for both -> skip", why2 == "all_rejected", why2)
  end
  -- c) commander still driving in: a ray pick, marked unverified.
  local sq3 = pick({ cmdr(false) }, true)
  check("knob on, moving: pick marked unverified", sq3 == nil or sq3.cmdr_unverified == true)
  local sq4 = pick({ cmdr(false) }, false)
  check("knob off, moving: no unverified mark (old)", sq4 == nil or sq4.cmdr_unverified == nil)
  check("parked test: ready + stopped + seen", BB._cmdr_parked(cmdr(true)) == true
        and BB._cmdr_parked(cmdr(false)) == false
        and BB._cmdr_parked({ ready = true, speed = 0 }) == false)
end

print("13b. update: no build order while the commander drives in")
do
  local SP = { 94.4383, 104.7445 }
  local CS = { 93.1282, 99.8550 }
  local function run(knob, parked, now, unseen, ru)
    local k0, t0 = C.BLITZ_BLOCKER_SPOT_NO_MOVE, C.BLITZ_BLOCKER_TIMEOUT_TICKS
    local r0 = C.BLITZ_BLOCKER_READY_UNSEEN_CMDR
    C.BLITZ_BLOCKER_SPOT_NO_MOVE = knob
    if ru ~= nil then C.BLITZ_BLOCKER_READY_UNSEEN_CMDR = ru end
    C.BLITZ_BLOCKER_TIMEOUT_TICKS = 175
    AS.init()
    BB.rx(0, nil)
    AS.set_info(0, now, { goal = "attack_pill", target = tostring(PID), role = "c", sqst = "blitz",
                          sub = parked and "blitz_wait" or "approach",
                          bes = string.format("%.4f,%.4f", CS[1], CS[2]) })
    local state = { squad_role = "s", squad_cmdr = 0, tank_dead_at = {}, tick = now }
    local goal = { kind = "attack_pill", target_id = PID, mx = PMX, my = PMY, _blitz = true,
                   substate = "blitz_wait", standoff_fx = SP[1], standoff_fy = SP[2] }
    state.goal = goal
    local cx, cy = parked and 92.02 or 91.5, parked and 99.66 or 99.6
    local info = { player_number = 1, tankx = math.floor(SP[1] * 256), tanky = math.floor(SP[2] * 256),
                   speed = 0, man_status = C.LGM_INTANK, carried_pills = 1, trees = 10,
                   objects = { { type = OBJECT_TANK, info = 0, idnum = 0, x = math.floor(cx * 256),
                                 y = math.floor(cy * 256), speed = parked and 0 or 12 } } }
    if unseen then info.objects = {} end
    BB.update(state, new_world(), info, goal, PMX, PMY, now)
    C.BLITZ_BLOCKER_SPOT_NO_MOVE, C.BLITZ_BLOCKER_TIMEOUT_TICKS = k0, t0
    C.BLITZ_BLOCKER_READY_UNSEEN_CMDR = r0
    return goal, state, info
  end
  local g1 = run(true, false, 2000)
  local b1 = g1._bbk
  check("knob on, commander driving: no start", not (b1 and b1.phase == "start"), b1 and b1.phase)
  check("knob on, commander driving: why=cmdr_moving or no square",
        b1 and (b1.last_log == "wait|cmdr_moving" or b1.phase == "none"), b1 and b1.last_log)
  local g0 = run(false, false, 2000)
  check("knob off, commander driving: start as before (all ETAs 0)",
        g0._bbk and g0._bbk.phase == "start", g0._bbk and g0._bbk.phase)
  local g2 = run(true, true, 2000)
  local b2 = g2._bbk
  if b2 and b2.phase == "start" then
    local k = b2.my * 256 + b2.mx
    check("knob on, commander parked: start on a square its live GO gate passes",
          BB._go_test(92.02, 99.66, PMX, PMY, { [k] = true }, new_world(), k))
  else
    check("knob on, commander parked: no square for both = no build", b2 and b2.phase == "none", b2 and b2.phase)
  end
  -- BLITZ_BLOCKER_READY_UNSEEN_CMDR (arena A job 3, tie): the commander
  -- broadcasts blitz_wait but its tank is out of our view
  local gu = run(true, true, 2000, true, true)
  local bu = gu._bbk
  check("ready unseen, knob on: no cmdr_moving wait",
        bu and bu.last_log ~= "wait|cmdr_moving" and (bu.phase == "start" or bu.phase == "none"),
        bu and (bu.phase .. " " .. tostring(bu.last_log)))
  check("ready unseen, knob on: a pick is verified", not (bu and bu.mx) or bu.cmdr_unverified == nil)
  local gx = run(true, true, 2000, true, false)
  local bx = gx._bbk
  check("ready unseen, knob off: waits (cmdr_moving) as before",
        bx and (bx.last_log == "wait|cmdr_moving" or bx.phase == "none"), bx and bx.last_log)
  local gm = run(true, false, 2000, true, true)
  check("not ready, unseen, knob on: no start",
        not (gm._bbk and gm._bbk.phase == "start"), gm._bbk and gm._bbk.phase)
  check("ready_unseen test", BB._cmdr_ready_unseen({ ready = true }) == (C.BLITZ_BLOCKER_READY_UNSEEN_CMDR == true)
        and BB._cmdr_ready_unseen({ ready = false }) == false
        and BB._cmdr_ready_unseen({ ready = true, pos_fx = 1, pos_fy = 1, speed = 9 }) == false)
end

print("13c. after GO a built blocker stays in our bbk broadcast")
do
  for _, knob in ipairs({ true, false }) do
    local k0 = C.BLITZ_BLOCKER_SPOT_NO_MOVE
    C.BLITZ_BLOCKER_SPOT_NO_MOVE = knob
    for _, ph in ipairs({ "built", "build", "plan" }) do
      local state, goal = setup_take()
      goal._bbk = { pn = 0, mx = 103, my = 104, phase = ph, pid = PID }
      goal._blitz_committed = true
      local p = BB.tx_payload(state)
      local want = (knob and ph == "built" and "5 103 104 d") or (knob and ph == "build" and "5 103 104 b") or nil
      check(string.format("knob %s, committed, %s: payload %s", tostring(knob), ph, tostring(want)), p == want, p)
    end
    C.BLITZ_BLOCKER_SPOT_NO_MOVE = k0
  end
end

print("20. bbk rx: receive tick, age limit, cleared on init / clear / death / leave (round 4 finding 12)")
do
  local W = require("world")
  _G.EVENT_TANK_KILLED = _G.EVENT_TANK_KILLED or 6
  _G.EVENT_PLAYER_LEAVE = _G.EVENT_PLAYER_LEAVE or 8
  local state, goal, info = setup_take()
  comms.process_message(1, "/info bbk 5 96 103 b", 1000, state)
  check("fresh: read", BB.rx_get(1, 1000) == "5 96 103 b")
  check("no now: read (old callers)", BB.rx_get(1) == "5 96 103 b")
  check("at the age limit: read", BB.rx_get(1, 1000 + BB.RX_MAX_AGE) == "5 96 103 b")
  check("older than two heartbeats: ignored", BB.rx_get(1, 1001 + BB.RX_MAX_AGE) == nil)
  check("from a later tick (new round): ignored", BB.rx_get(1, 10) == nil)
  check("ally_square_key: fresh", BB.ally_square_key(1, PID, 1100) == 103 * 256 + 96)
  check("ally_square_key: old", BB.ally_square_key(1, PID, 2000) == nil)
  check("ally_built_square: fresh", BB.ally_built_square(goal, info, 96, 103, 1100) == true)
  check("ally_built_square: old", BB.ally_built_square(goal, info, 96, 103, 2000) == false)
  check("go_hold: old entry does not hold", BB.go_hold(state, new_world(), info, goal, PMX, PMY, 2000) == false)
  AS.clear(1)
  check("ally_state.clear clears it", BB.rx_get(1) == nil)
  comms.process_message(1, "/info bbk 5 96 103 b", 1000, state)
  AS.init()
  check("ally_state.init clears it", BB.rx_get(1) == nil)
  comms.process_message(1, "/info bbk 5 96 103 b", 1000, state)
  comms.process_message(2, "/info bbk 5 97 103 p", 1000, state)
  state.tick = 1001
  local ok, err = pcall(W.process_events, new_world(),
    { events = { { type = EVENT_TANK_KILLED, data = { 255, 1, 0, 0 } } } }, state)
  check("death event: no error", ok, err)
  check("ally death clears its entry", BB.rx_get(1) == nil)
  check("  other ally kept", BB.rx_get(2) == "5 97 103 p")
  ok, err = pcall(W.process_events, new_world(),
    { events = { { type = EVENT_PLAYER_LEAVE, data = { 2 } } } }, state)
  check("leave event: no error", ok, err)
  check("ally leave clears its entry", BB.rx_get(2) == nil)
  BB.rx_clear()
end

print("21. one handshake heartbeat (round 5 finding 7)")
do
  check("heartbeat 300 ticks", AS.HS_HEARTBEAT_TICKS == 300, AS.HS_HEARTBEAT_TICKS)
  check("keep = 2 beats + 50 = 650", AS.HS_HEARTBEAT_KEEP_TICKS == 2 * AS.HS_HEARTBEAT_TICKS + 50
        and AS.HS_HEARTBEAT_KEEP_TICKS == 650, AS.HS_HEARTBEAT_KEEP_TICKS)
  check("bbk RX_MAX_AGE = the keep", BB.RX_MAX_AGE == AS.HS_HEARTBEAT_KEEP_TICKS, BB.RX_MAX_AGE)
  check("pblk / bwl keep = the keep", AS.HS_KEEP_TICKS.pblk == AS.HS_HEARTBEAT_KEEP_TICKS
        and AS.HS_KEEP_TICKS.bwl == AS.HS_HEARTBEAT_KEEP_TICKS)
  -- bbk heartbeat: quiet at beat - 1, resent at the beat.
  local state, goal = setup_take()
  goal._bbk = { pn = 0, mx = 103, my = 104, phase = "build", sent_tick = 990, out_tick = 991, pid = PID }
  local sent = {}
  local function try_send(msg) sent[#sent + 1] = msg; return true end
  BB.tx(state, 2000, nil, try_send)
  for t = 2001, 2020 do BB.tx(state, t, nil, try_send) end
  local n = #sent
  local last = state._last_bbk_tick
  BB.tx(state, last + AS.HS_HEARTBEAT_TICKS - 1, nil, try_send)
  check("bbk: no send one tick before the beat", #sent == n, #sent)
  BB.tx(state, last + AS.HS_HEARTBEAT_TICKS, nil, try_send)
  check("bbk: resent at the beat", #sent == n + 1 and sent[#sent] == "/info bbk 5 103 104 b", sent[#sent])
end

print("14. own GO line: our own square is exempt (BLITZ_BLOCKER_OWN_GO_EXEMPT, 2026-12-17)")
do
  -- Arena qr_dead_pill_shell t=2408: pill T (140,125), the commander's
  -- standoff (134.67,120.94), its working blocker square (139,125).
  local TX, TY = 140, 125
  local OX, OY = 134.67, 120.94
  local MX, MY = 139, 125
  local K = MY * 256 + MX
  local w = new_world()
  -- A wall on (140,124) blocks the one corner aim (3) the square leaves
  -- open, as the map did there (BBKGODIAG: a1 shell=blocked). Aims 1, 2, 4
  -- and 5 then fail only on the square's gap (a1 need 0.043, a2 0.006).
  local WK = 124 * 256 + 140
  check("BLITZ_BLOCKER_OWN_GO_EXEMPT default true (HELM)", C.BLITZ_BLOCKER_OWN_GO_EXEMPT == true)
  check("PRESETS.mast BLITZ_BLOCKER_OWN_GO_EXEMPT = false", C.PRESETS.mast.BLITZ_BLOCKER_OWN_GO_EXEMPT == false)
  check("PRESETS.keel BLITZ_BLOCKER_OWN_GO_EXEMPT = false", C.PRESETS.keel.BLITZ_BLOCKER_OWN_GO_EXEMPT == false)
  check("GO test passes with no square", BB._go_test(OX, OY, TX, TY, { [WK] = true }, w, nil) == true)
  check("square read as a pill: GO test fails (the old rule)",
        BB._go_test(OX, OY, TX, TY, { [WK] = true, [K] = true }, w, K) == false)
  check("own square left out of the margin: GO test passes",
        BB._go_test(OX, OY, TX, TY, { [WK] = true, [K] = true }, w, nil, K) == true)
  local stx, sty = BB.setup_point(TX, TY, OX, OY)
  local function pick(knob)
    local k0, s0 = C.BLITZ_BLOCKER_OWN_GO_EXEMPT, C.BLITZ_BLOCKER_STANDING_COVER
    C.BLITZ_BLOCKER_OWN_GO_EXEMPT, C.BLITZ_BLOCKER_STANDING_COVER = knob, true
    local sq, why, rej = BB.pick_square({ world = w, pmx = TX, pmy = TY,
      tank_fx = OX, tank_fy = OY, spot_fx = OX, spot_fy = OY, setup_fx = stx, setup_fy = sty,
      wallset = { [WK] = true }, members = {}, cands = { { mx = MX, my = MY } } })
    C.BLITZ_BLOCKER_OWN_GO_EXEMPT, C.BLITZ_BLOCKER_STANDING_COVER = k0, s0
    return sq, why, rej
  end
  local sq0, why0, rej0 = pick(false)
  check("knob off: (139,125) rejected why=own_go_line (2026-12-16 rule)",
        sq0 == nil and rej0 and rej0[1] and rej0[1].why == "own_go_line",
        rej0 and rej0[1] and rej0[1].why or why0)
  local sq1, why1, rej1 = pick(true)
  check("knob on: (139,125) picked",
        sq1 ~= nil and sq1.mx == MX and sq1.my == MY,
        sq1 and string.format("(%d,%d)", sq1.mx, sq1.my) or (rej1 and rej1[1] and rej1[1].why or why1))
end

print("15. ally line: a spot the arbitration rejected is no line (BLITZ_BLOCKER_OWN_GO_EXEMPT, 2026-12-17)")
do
  -- Arena qr_dead_pill_shell t=2408: pill T (140,125), the commander p0's
  -- standoff (134.67,120.94), its square (139,125). p1 offered
  -- (134.83,120.74), 0.26 from p0: BLITZ_ARB_REJECT reason=clash, so p1
  -- repicks and never fires from there. p1's line still refused the square
  -- (why=blitz_line_p1), and the late re-pick cancelled why=no_time.
  local SQ = require("squad")
  local TX, TY = 140, 125
  local OX, OY = 134.67, 120.94
  -- p1's spot here is due west of T, so the shell walk stand-in runs
  -- through (139,125) (the arena's (134.83,120.74) needed the map's walls
  -- and the LOS margin).
  local P1X, P1Y = 133.50, 125.50
  local MX, MY = 139, 125
  local w = new_world()
  local stx, sty = BB.setup_point(TX, TY, OX, OY)
  local line = { fx = P1X, fy = P1Y, pmx = TX, pmy = TY, who = "p1", pn = 1 }
  local function pick(knob, rej)
    local k0, s0 = C.BLITZ_BLOCKER_OWN_GO_EXEMPT, C.BLITZ_BLOCKER_STANDING_COVER
    C.BLITZ_BLOCKER_OWN_GO_EXEMPT, C.BLITZ_BLOCKER_STANDING_COVER = knob, true
    local sq, why, rj = BB.pick_square({ world = w, pmx = TX, pmy = TY,
      tank_fx = OX, tank_fy = OY, spot_fx = OX, spot_fy = OY, setup_fx = stx, setup_fy = sty,
      wallset = {}, members = {}, cands = { { mx = MX, my = MY } },
      lines = { line }, arb_rejects = rej, now = 2408 })
    C.BLITZ_BLOCKER_OWN_GO_EXEMPT, C.BLITZ_BLOCKER_STANDING_COVER = k0, s0
    local got = sq and string.format("(%d,%d)", sq.mx, sq.my) or (rj and rj[1] and rj[1].why or why)
    return sq, got
  end
  -- Arbitration side: the rejected spot is kept with its tick.
  local st = { _blitz_arb_rej = { t = 2408, spots = { [1] = { fx = P1X, fy = P1Y } } } }
  local rej = SQ.arb_rejected_spots(st, 2408, 0)
  check("arb_rejected_spots: p1's spot, same tick", rej and rej[1] and rej[1].fx == P1X)
  check("arb_rejected_spots: next tick still fresh", SQ.arb_rejected_spots(st, 2409, 0) ~= nil)
  check("arb_rejected_spots: two ticks old = none", SQ.arb_rejected_spots(st, 2410, 0) == nil)
  check("spot_rejected: same spot (4dp round trip)", SQ.spot_rejected(rej, 1, 133.5000, 125.5000) == true)
  check("spot_rejected: p1 now offers a new spot = not rejected", SQ.spot_rejected(rej, 1, 133.50, 119.50) == false)
  check("spot_rejected: another ally = not rejected", SQ.spot_rejected(rej, 2, P1X, P1Y) == false)
  -- Soldier side: the commander's brj broadcast.
  AS.set_handshake(0, 2400, "brj", "1:[133.5000,125.5000]")
  local srej = SQ.arb_rejected_spots({ squad_cmdr = 0 }, 2408, 3)
  check("arb_rejected_spots: a soldier reads the commander's brj",
        srej and srej[1] and math.abs(srej[1].fx - P1X) < 1e-9 and math.abs(srej[1].fy - P1Y) < 1e-9)
  AS.set_handshake(0, 2400, "brj", nil)

  local sq_a, got_a = pick(true, nil)
  check("no reject: p1's line refuses (139,125) why=blitz_line_p1",
        sq_a == nil and got_a == "blitz_line_p1", got_a)
  local sq_b, got_b = pick(true, rej)
  check("knob on, p1's spot rejected: (139,125) picked",
        sq_b ~= nil and sq_b.mx == MX and sq_b.my == MY, got_b)
  local sq_c, got_c = pick(false, rej)
  check("knob off, p1's spot rejected: still refused why=blitz_line_p1", sq_c == nil and got_c == "blitz_line_p1", got_c)
  local sq_d, got_d = pick(true, { [1] = { fx = 133.50, fy = 119.50 } })
  check("knob on, an old reject for another p1 spot: still refused why=blitz_line_p1",
        sq_d == nil and got_d == "blitz_line_p1", got_d)
  local sq_e, got_e = pick(true, { [2] = { fx = P1X, fy = P1Y } })
  check("knob on, p2 rejected (not p1): p1's line still refuses why=blitz_line_p1",
        sq_e == nil and got_e == "blitz_line_p1", got_e)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
