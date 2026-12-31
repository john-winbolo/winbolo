-- refit_rescue_pill_edge_off -- LGM_RESCUE_PILL_EDGE off (the old rule): expected to fail;
--   p1 shoots its own pill and sits with its builder out.
-- REFIT pair refit_rescue_pill_edge_off / refit_rescue_pill_edge (2026-12-19).
--
-- Andrew, Dec 19 2026, on hvm22 r01_g56_bcb p1 (HELM): REFIT approved.
-- p1 stood still for 428 s from game minute 26.53 with its builder out.
--
-- THE CASE, g56 p1 (HELM), Bobs Country Bunker. At brain ~78800 p1 sends
-- its builder to top up our pill #9 on (125,136). He comes home east along
-- the road row y=136, stops at the building (127,136), then walks north
-- and stops at the top edge of the road square (126,136): true world y
-- 34816. North of him is our own live pill #6 on (126,135); a builder
-- cannot walk onto a live pill square. The engine sends the builder's
-- place to clients as x-1 / y-2, cut to a 16-WU step (lgm.c lgmGetMX/MY/
-- PX/PY), so the brain sees him at (32496,34800): the pill square.
-- lgm_bless.real_place keeps a reported pill square (the on-pill rule owns
-- it), so goals.lgm_walled_kind says "on_pill" and p1 shoots pill #6 to
-- kill him. The shells hit the pill, but a blast on a solid square only
-- catches a builder on that same square (lgm.c lgmBlastCatches), so he
-- lives. p1 shoots all its shells, then Override 0c (trip meet) forces
-- rescue_lgm every think, at a square the tank cannot drive onto. Refuel
-- never wins. The tank sits.
--
-- THE MAP, maps/refit_rescue_pill_edge_off.map (the pair's maps are the same file), is g56's
-- whole field at engine 157500 (brain 78750, about 28 s before the
-- builder stops) from the brain recording (local replay of g56, debug
-- series 20261219_151635_1 part 16, seed 12149156, HELM p0-1 vs MAST p2-3).
-- Its terrain midpoint is (126,126), so the squares here are the game's.
--
-- THE STATE (engine 157500): every pill's square, owner and armour; every
-- base's owner and stock; carried pills in their carrier's tank. No pill
-- anger or health is set by the script after the start.
--
-- THE STAGING (each one is needed and named here):
--   * p1 (HELM GoalHunter, fresh brain) starts on (128,127), its g56
--     square when the builder left, with its g56 stocks (armour 25,
--     shells 23, mines 35, trees 12).
--   * At the start the script orders p1's builder to top up pill #9 on
--     (125,136), the job p1 gave at brain ~78800 (builder_order "pill").
--   * HOLD, two steps, the tank squares of g56 while he walked home (btr):
--     1. from the moment the builder turns for home, p1's tank is put back
--        on (129,136) every tick (g56 engine 158138-158326). He walks east
--        along row 136 and stops at the building (127,136).
--     2. then the tank is put back on (129,135) (g56 engine 158342-158456).
--        He walks north and stops at true y 34816, below pill #6. Of the
--        squares tried, (129,135) gives 34816 (the others 34818-34821).
--     Each step ends when the builder has not moved for STILL_TICKS engine
--     ticks, or after HOLD_MAX.
--   * During the hold p1 has no shells (g56 shot only once he stood).
--   * STAGE, at the end of step 2 (stage_freeze): p1's tank is put on
--     (128,134), its g56 square at brain 79250 (from (129,135) its shots
--     would break the building (127,135), a way g56 never had); p1 gets
--     its g56 shells at that moment (14); the brain's route memory is cleared; the
--     builder trip record on the meet plan is handed over (g56 trip_update
--     set meet=no_progress at brain 79134). A script builder_order makes no
--     trip record, so the arena hands it over. From here the brain is free;
--     the clock of the test starts.
--   * p0 (our ally), p2 and p3 run the idle brain, never fire, are put back
--     on their g56 squares at engine 157500 every tick and cannot die.
--   * off only: cfg LGM_RESCUE_PILL_EDGE=false (the knob of the fix).
--
-- PASS (script verdict), within RUN_END engine ticks of the stuck moment:
-- the builder is back in p1's tank, and the tank then moves off its square.
--   refit_rescue_pill_edge_off (knob off, the old rule) is expected to
--   fail: the tank sits and the builder stays out for 2+ min of game time.
--   refit_rescue_pill_edge (HELM defaults) must pass.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=23000 bots=0 ai=yesfull gametype=open seed=12149156
-- GATE: expect=fail LGM_RESCUE_PILL_EDGE=false (the old rule): p1 sits, builder stays out 2+ min

local TOKENS = "cfg=LGM_RESCUE_PILL_EDGE=false"
local TAG    = "RPE"

local ME          = 1
local RUN_END     = 15000     -- engine ticks after the stuck moment
local STILL_TICKS = 300           -- engine ticks the builder must not move
local HOLD_MAX    = 3000          -- engine ticks of hold at most
local ORDER_WAIT  = 2             -- engine ticks after the start before the order
local SEND_SQ     = { 125, 136 }  -- g56 builder job (top up pill #9)
local SCRIPT_ORDER = true
local NO_HOLD = false
local NOHOLD_STILL = 1200
local STANDS      = { { x = 129, y = 136, dir = 64 }, { x = 129, y = 135, dir = 196 } }

-- g56 engine 157500. Index = g56 pill #. o = owner seat, 255 = neutral.
-- c = the seat carrying it.
local PILLS = {
  [0] = { x = 135, y = 129, o = 1, a = 15 },
  [1] = { x = 100, y = 139, o = 0, a = 15 },
  [2] = { x = 128, y = 147, o = 255, a = 0 },
  [3] = { x = 117, y = 114, o = 1, a = 15 },
  [4] = { x = 119, y = 137, o = 3, a = 15 },
  [5] = { x = 108, y = 118, o = 3, a = 15 },
  [6] = { x = 126, y = 135, o = 1, a = 14 },
  [7] = { x = 147, y = 145, o = 0, a = 15 },
  [8] = { x = 107, y = 115, o = 3, a = 15 },
  [9] = { x = 125, y = 136, o = 1, a = 11 },
  [10] = { x = 109, y = 131, o = 2, a = 0, c = 2 },
  [11] = { x = 109, y = 110, o = 0, a = 15 },
  [12] = { x = 117, y = 121, o = 1, a = 15 },
  [13] = { x = 114, y = 124, o = 0, a = 15 },
  [14] = { x = 126, y = 143, o = 1, a = 0 },
  [15] = { x = 113, y = 109, o = 1, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 90, 90, 90 },
  [1] = { 1, 90, 90, 90 },
  [2] = { 1, 65, 90, 90 },
  [3] = { 0, 90, 90, 90 },
  [4] = { 0, 90, 90, 90 },
  [5] = { 0, 24, 52, 90 },
  [6] = { 0, 90, 35, 90 },
  [7] = { 0, 36, 56, 56 },
  [8] = { 0, 21, 29, 21 },
  [9] = { 0, 39, 84, 84 },
  [10] = { 0, 84, 84, 84 },
  [11] = { 2, 17, 17, 90 },
  [12] = { 2, 18, 0, 62 },
  [13] = { 3, 28, 20, 28 },
  [14] = { 1, 90, 59, 90 },
  [15] = { 1, 29, 31, 43 },
}
local TANKS = {
  [0] = { x = 116, y = 141, dir = 0, team = 1 },
  [1] = { x = 128, y = 127, dir = 132, team = 1 },
  [2] = { x = 111, y = 139, dir = 0, team = 2 },
  [3] = { x = 101, y = 131, dir = 0, team = 2 },
}
local STOCKS1 = { armour = 25, shells = 23, mines = 35, trees = 12 }
local STOCKS_FREEZE = { shells = 14 }

local frame, phase, spawned = 0, "setup", {}
local A = { start = nil, sent = nil, home_turn = nil, stuck = nil, picked = nil, moved = nil,
            died = nil, pos = nil, bstate = nil, bw = nil, bstill = 0, orders = 0,
            maxout = 0, out_since = nil, step = 1 }

local function rel(t) return (A.stuck and t) and tostring(t - A.stuck) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and n ~= ME then return false end
  if phase ~= "run" and (kind == "tank" or kind == "builder") then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if p == ME then return nil end
  return false
end

function on_tank_killed(g, p, killer, cause, scripted)
  g.log(string.format("%s_TANK_DIED t=%d (+%s) p%d killer=%s cause=%s", TAG, g.tick(), rel(g.tick()),
    p, tostring(killer), tostring(cause)))
  if p == ME and phase == "run" and not A.died then A.died = g.tick() end
end

local function set_world(g)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    local cur = g.pill(n)
    if not (cur and cur.in_tank) then
      g.move_pill(n, s.x, s.y)
      local ok, e
      if s.o == 255 then ok, e = g.set_pill_owner(n) else ok, e = g.set_pill_owner(n, s.o) end
      if not ok then g.log(TAG .. " set_pill_owner #" .. i .. " refused: " .. tostring(e)) end
      g.set_pill_armour(n, s.a)
      if s.c ~= nil and g.tank(s.c) then
        local ok2, e2 = g.give_pill(s.c, n)
        if not ok2 then g.log(TAG .. " give_pill #" .. i .. " refused: " .. tostring(e2)) end
      end
    end
  end
  for i = 0, 15 do
    local b = BASES[i]
    g.set_base_owner(i + 1, b[1], true)
    g.set_base_stock(i + 1, b[2], b[3], b[4])
  end
end

-- The g56 state at the freeze, put in place at the stuck moment (STAGE):
--   * the brain's route memory cleared (TEST_CLEAR_PATH): the script moved
--     the tank by teleport, so it still held the old square's route;
--   * the builder trip record on the meet plan (TEST_TRIP_MEET), dest
--     (125,136), reason no_progress: what g56's trip_update set at brain
--     79134 and Override 0c held for 428 s.
local STAGE_TOKENS = "cfg=TEST_CLEAR_PATH=rpe1,cfg=TEST_TRIP_MEET=125:136:no_progress"
local function stage_freeze(g, tick)
  g.teleport(ME, 128, 134, 196); g.set_speed(ME, 0)   -- g56 tank square at brain 79250 (btr)
  local toks = (TOKENS ~= "" and (TOKENS .. ",") or "") .. STAGE_TOKENS
  local ok, e = g.bot_init(ME, g.init_tokens(toks))
  g.log(string.format("%s_STAGE t=%d shells=%d clear_path trip_meet=125:136:no_progress ok=%s %s",
    TAG, tick, STOCKS_FREEZE.shells, tostring(ok), tostring(e or "")))
end

local function hold(g, p, s)
  local t = g.tank(p)
  if t and not t.dead and (t.mx ~= s.x or t.my ~= s.y) then
    g.teleport(p, s.x, s.y, s.dir); g.set_speed(p, 0)
  end
end

local HELD = { 0, 2, 3 }

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs(HELD) do
    if not spawned[p] and frame >= 2 * (p + 1) then
      spawned[p] = true
      g.spawn_bot{ slot = p, name = "held p" .. p, brain = "idle", team = TANKS[p].team, start = (p % 4) + 1 }
    end
  end
  if frame <= 400 then
    for p = 0, 3 do if spawned[p] or (p == ME and g.tank(ME)) then g.set_team(p, TANKS[p].team) end end
  end
  for _, p in ipairs(HELD) do if not g.tank(p) then return end end
  if phase == "setup" then
    if frame >= 20 then for _, p in ipairs(HELD) do hold(g, p, TANKS[p]) end end
    if frame == 30 then set_world(g) end
    if frame == 40 then
      local u, err = g.spawn_bot{ slot = ME, name = "HELM p1", team = 1, start = 2,
                                  init = g.init_tokens(TOKENS) }
      if u == nil then g.log(TAG .. " spawn_bot(p1) failed: " .. tostring(err)) end
      phase = "wait"
    end
    return
  end
  for _, p in ipairs(HELD) do hold(g, p, TANKS[p]) end
  local m = g.tank(ME)
  if not m then return end
  local b = g.builder(ME)
  local bs = b and b.state or "nil"
  if bs ~= A.bstate then
    g.log(string.format("%s_LGM t=%d (+%s) builder %s at=(%s,%s) w=(%s,%s) tank=(%d,%d)", TAG, tick, rel(tick), bs,
      tostring(b and b.mx), tostring(b and b.my), tostring(b and b.wx), tostring(b and b.wy), m.mx, m.my))
    A.bstate = bs
  end
  if phase == "wait" then
    set_world(g)
    local s = TANKS[ME]
    g.teleport(ME, s.x, s.y, s.dir); g.set_speed(ME, 0)
    g.set_stocks(ME, STOCKS1)
    for _, p in ipairs(HELD) do g.set_stocks(p, { shells = 0 }) end
    A.start = tick
    g.log(string.format("%s_START t=%d p1=(%d,%d) arm=%d sh=%d tr=%d allied01=%s allied12=%s tokens=%s", TAG,
      tick, s.x, s.y, STOCKS1.armour, STOCKS1.shells, STOCKS1.trees, tostring(g.allied(0, 1)),
      tostring(g.allied(1, 2)), TOKENS))
    for i = 0, 15 do
      local q = g.pill(i + 1)
      g.log(string.format("%s_PILL0 #%d %s", TAG, i, q and string.format("(%s,%s) owner=%s armour=%s in_tank=%s",
        tostring(q.x), tostring(q.y), tostring(q.owner), tostring(q.armour), tostring(q.in_tank)) or "nil"))
    end
    phase = "send"
    return
  end
  if phase == "send" then
    if SCRIPT_ORDER and bs == "in_tank" and A.orders < 20 and tick - A.start >= ORDER_WAIT then
      A.orders = A.orders + 1
      local ok, e = g.builder_order(ME, "pill", SEND_SQ[1], SEND_SQ[2])
      g.log(string.format("%s_ORDER t=%d pill (%d,%d) ok=%s %s", TAG, tick, SEND_SQ[1], SEND_SQ[2],
        tostring(ok), tostring(e or "")))
    elseif bs ~= "in_tank" then
      A.sent = A.sent or tick
      if bs == "returning" then
        A.home_turn = tick
        phase = "hold"
        g.set_stocks(ME, { shells = 0 })   -- STAGE: no shots during the hold (g56 shot at the pill only once he stood)
        g.log(string.format("%s_HOLD_START t=%d builder (%s,%s)", TAG, tick, tostring(b.mx), tostring(b.my)))
      end
    end
    if tick - A.start > 3000 then phase = "done"; verdict(false, "staging: builder never turned home") end
    return
  end
  if phase == "hold" and NO_HOLD then
    if bs == "in_tank" then
      phase = "done"; verdict(false, "staging: builder reached the tank (no stuck)")
      return
    end
    local key = b and (b.wx * 65536 + b.wy) or -1
    if key == A.bw then A.bstill = A.bstill + 1 else A.bstill = 0; A.bw = key end
    if A.bstill >= NOHOLD_STILL then
      A.stuck = tick
      g.log(string.format("%s_STUCK t=%d builder %s (%s,%s) w=(%s,%s) still=%d tank=(%d,%d) nohold", TAG, tick, bs,
        tostring(b and b.mx), tostring(b and b.my), tostring(b and b.wx), tostring(b and b.wy), A.bstill,
        m.mx, m.my))
      A.pos = m.mx * 256 + m.my
      A.out_since = tick
      phase = "run"
    elseif tick - A.home_turn > 20000 then
      phase = "done"; verdict(false, "staging: builder never stood still")
    end
    return
  end
  if phase == "hold" then
    hold(g, ME, STANDS[A.step])
    if bs == "in_tank" then
      phase = "done"; verdict(false, "staging: builder reached the tank during the hold (no stuck)")
      return
    end
    local key = b and (b.wx * 65536 + b.wy) or -1
    if key ~= A.bw then
      g.log(string.format("%s_HOLD_W t=%d step=%d builder w=(%s,%s) tank=(%d,%d)", TAG, tick, A.step,
        tostring(b and b.wx), tostring(b and b.wy), m.mx, m.my))
    end
    if key == A.bw then A.bstill = A.bstill + 1 else A.bstill = 0; A.bw = key end
    if (A.bstill >= STILL_TICKS or tick - A.home_turn >= HOLD_MAX) and A.step == 1 then
      g.log(string.format("%s_HOLD_STEP t=%d builder (%s,%s) w=(%s,%s) still=%d", TAG, tick,
        tostring(b and b.mx), tostring(b and b.my), tostring(b and b.wx), tostring(b and b.wy), A.bstill))
      A.step = 2; A.bstill = 0; A.home_turn = tick
      return
    end
    if A.bstill >= STILL_TICKS or tick - A.home_turn >= HOLD_MAX then
      A.stuck = tick
      g.set_stocks(ME, STOCKS_FREEZE)
      stage_freeze(g, tick)
      g.log(string.format("%s_STUCK t=%d builder %s (%s,%s) w=(%s,%s) still=%d tank=(%d,%d) hold=%d", TAG, tick, bs,
        tostring(b and b.mx), tostring(b and b.my), tostring(b and b.wx), tostring(b and b.wy), A.bstill,
        m.mx, m.my, tick - A.home_turn))
      A.pos = m.mx * 256 + m.my
      A.out_since = tick
      phase = "run"
    end
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.stuck
  if not m.dead then
    local key = m.mx * 256 + m.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d p1=(%d,%d) arm=%d sh=%d builder=%s", TAG, rt, m.mx, m.my, m.armour, m.shells, bs))
      if A.picked and not A.moved then A.moved = tick end
    end
  end
  if bs == "in_tank" then
    if not A.picked then
      A.picked = tick
      g.log(string.format("%s_PICKED t=%d (+%d) tank=(%d,%d)", TAG, tick, rt, m.mx, m.my))
    end
    if A.out_since then A.maxout = math.max(A.maxout, tick - A.out_since); A.out_since = nil end
  elseif not A.out_since then
    A.out_since = tick
  end
  if A.out_since then A.maxout = math.max(A.maxout, tick - A.out_since) end
  if rt % 1000 == 0 then
    g.log(string.format("%s_TRACE +%d tank=(%d,%d) spd=%s builder=%s (%s,%s) out=%d", TAG, rt, m.mx, m.my,
      tostring(m.speed), bs, tostring(b and b.mx), tostring(b and b.my), A.maxout))
  end
  local done = rt >= RUN_END or (A.died and tick - A.died >= 200) or (A.moved and tick - A.moved >= 300)
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("stuck=%s picked=%s moved=%s died=%s max_out=%d engine ticks (%.1f min)",
    tostring(A.stuck), rel(A.picked), rel(A.moved), rel(A.died), A.maxout, A.maxout / 6000)
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  if not A.stuck then return false, "no stuck moment; " .. s end
  if not A.picked then return false, "builder never picked up; " .. s end
  if not A.moved then return false, "tank did not move after the pickup; " .. s end
  return true, s
end
