-- roost_cliff_mask_final_off -- ROOST control (fix OFF) for CLIFF_MASK_FINAL_KEYS (2026-12-22).
--
-- The bug (sweepwall s40, engine +2832): p0 had full armour and its goal was
-- kill_lgm, an enemy builder across deep sea. The deep-sea guard
-- (CLIFF_STOP_MASK_ALL_GOALS) held SLOWER at the shore every tick, but the
-- kill_lgm crosshair search in init.lua runs after steering. It clears the
-- speed keys and sets its own pick. The man was out of gun range, so its pick
-- held FASTER, and p0 drove into deep sea at (141,109) and drowned.
-- The fix: steering.cliff_mask_final strips FASTER again from the final keys
-- on a tick the guard held (C.CLIFF_MASK_FINAL_KEYS, HELM on, MAST/KEEL off).
--
-- The set-up, on a copy of the capture_lgm_hunt_H1 map:
--   * a deep-sea bay, rows SEA_Y0..SEA_Y1 and columns SEA_X0..SEA_X1; land
--     goes round each end, so kill_lgm has a route and a finite cost;
--   * p1 (tests/brains/farm_beside.lua) parks at (128,121) north of the sea
--     and keeps its man on (128,126) and (128,125); it never shoots;
--   * p0 (the real brain) stops on the south shore at P0_AT facing north,
--     8 squares from the man (past its gun range), so the crosshair search
--     wants FASTER across the bay;
--   * every pill is hidden; every base is p0's with full stock.
--
-- PASS = within RUN_END engine ticks, p0 never stands on deep sea and does
-- not drown. With cfg=CLIFF_MASK_FINAL_KEYS=false the bug shows (FAIL):
-- p0 drowns at about +96.
--
-- WHY RUN_END IS 800: with the fix p0 holds at the shore until about +930,
-- then drives round the east end of the bay. Coming up the east shore at
-- speed 48 it brakes too late at the corner (135,130) and drowns at about
-- +1486, with CLIFF_MASK_FINAL firing. That is a second failure (momentum,
-- not the speed keys) which this fix does not cover; this test checks only
-- the stopped-at-the-shore case.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: expect=fail CLIFF_MASK_FINAL_KEYS off: kill_lgm FASTER drives p0 into deep sea
-- GATE: ticks=12000 bots=0 ai=yesfull gametype=open
-- GATE: print2=CLIFF_STOP_MASK
-- GATE: log expect id=kill_lgm_held bot=0 /CLIFF_STOP_MASK t=\d+ goal=kill_lgm /

local TOKENS    = "cfg=CLIFF_MASK_FINAL_KEYS=false;cfg=BUILDER_POOL_ENABLED=false;cfg=STRATEGIC_PLACE_ENABLED=false"
local FOE_BRAIN = "../tests/brains/farm_beside.lua"
local TAG       = "CLIFFMASK"

local P0, P1     = 0, 1
local P0_AT      = { 128, 134 }   -- south shore square, facing north (dir 0)
local P1_AT      = { 128, 121 }   -- farm_beside's park square, facing south
local SEA_Y0, SEA_Y1 = 128, 133   -- deep sea rows
local SEA_X0, SEA_X1 = 121, 135    -- deep sea columns (a bay: land route round each end)
local RUN_END    = 800            -- engine ticks after the start (8 s); see WHY RUN_END IS 800

local frame, phase = 0, "setup"
local A = { start = nil, fill = 0 }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 2) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if phase ~= "run" and (kind == "tank" or kind == "builder") then return false end
  return nil
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" then return end
  g.log(string.format("%s_TANK_DIED t=%d (+%s) p%d killer=%s cause=%s", TAG, g.tick(), rel(g.tick()),
    p, tostring(killer), tostring(cause)))
  if p == P0 then
    A.p0_died = A.p0_died or g.tick()
    if cause == "deep_sea" then A.drown = A.drown or g.tick() end
  end
end

local function hide_pills(g)
  for i = 1, g.num_pills() do
    local p = g.pill(i)
    if p and not p.in_tank then g.set_pill_owner(i, g.NEUTRAL); g.hide_pill(i) end
  end
end

function on_tick(g, tick)
  frame = frame + 1
  if frame <= 400 then
    if g.tank(P0) then g.set_team(P0, 1) end
    if g.tank(P1) then g.set_team(P1, 2) end
  end
  if phase == "setup" then
    if frame == 20 then
      hide_pills(g)
      for i = 1, g.num_bases() do g.set_base_owner(i, P0, true); g.set_base_stock(i, 90, 90, 90) end
    end
    if frame >= 20 and A.fill <= SEA_Y1 - SEA_Y0 then
      -- one row a frame (256 squares, the frame's budget)
      local y = SEA_Y0 + A.fill
      local ok, ferr = g.fill_rect(SEA_X0, y, SEA_X1, y, g.TERRAIN.deep_sea)
      if not ok then g.log(string.format("%s fill_rect y=%d failed: %s", TAG, y, tostring(ferr))) end
      if ok then A.fill = A.fill + 1 end
    end
    if frame == 40 then
      local u, err = g.spawn_bot{ slot = P0, name = "HELM p0", team = 1, start = 1, init = g.init_tokens(TOKENS) }
      if u == nil then g.log(TAG .. " spawn_bot(p0) failed: " .. tostring(err)) end
      local f, ferr = g.spawn_bot{ slot = P1, name = "Builder", brain = FOE_BRAIN, team = 2, start = 2 }
      if f == nil then g.log(TAG .. " spawn_bot(p1) failed: " .. tostring(ferr)) end
      phase = "wait"
    end
    return
  end
  if phase == "wait" then
    if not (g.tank(P0) and g.tank(P1)) or A.fill <= SEA_Y1 - SEA_Y0 then
      if frame % 200 == 0 then g.log(string.format("%s_WAIT frame=%d p0=%s p1=%s fill=%d", TAG, frame, tostring(g.tank(P0) ~= nil), tostring(g.tank(P1) ~= nil), A.fill)) end
      return
    end
    hide_pills(g)
    g.teleport(P0, P0_AT[1], P0_AT[2], 0); g.set_speed(P0, 0); g.set_boat(P0, false)
    g.set_stocks(P0, { armour = 40, shells = 40, mines = 0, trees = 0 })
    g.teleport(P1, P1_AT[1], P1_AT[2], 128); g.set_speed(P1, 0); g.set_boat(P1, false)
    g.set_stocks(P1, { armour = 40, shells = 0, mines = 0, trees = 40 })
    A.start = g.tick()
    g.log(string.format("%s_START t=%d p0=(%d,%d) p1=(%d,%d) sea=%d..%d", TAG, A.start,
      P0_AT[1], P0_AT[2], P1_AT[1], P1_AT[2], SEA_Y0, SEA_Y1))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  -- farm_beside's errand squares: the road square stays grass, the farm
  -- square stays forest, so the man keeps going out.
  g.set_tile(128, 126, g.TERRAIN.grass)
  g.set_tile(128, 125, g.TERRAIN.forest)
  local rt = tick - A.start
  local m0 = g.tank(P0)
  if m0 and not m0.dead then
    if not m0.boat and g.map_tile(m0.mx, m0.my) == g.TERRAIN.deep_sea and not A.deep then
      A.deep = tick
      g.log(string.format("%s_DEEP t=%d (+%d) p0=(%d,%d) spd=%s", TAG, tick, rt, m0.mx, m0.my, tostring(m0.speed)))
    end
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d p0=(%d,%d) dir=%d", TAG, rt, m0.mx, m0.my, m0.dir or -1))
    end
  end
  if rt >= RUN_END or A.p0_died then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local m0 = g.tank(P0)
  local s = string.format("deep=%s drown=%s p0_died=%s end=(%d,%d)", rel(A.deep), rel(A.drown), rel(A.p0_died),
    m0 and m0.mx or -1, m0 and m0.my or -1)
  g.log(TAG .. "_RESULT " .. s)
  local pass = A.deep == nil and A.drown == nil
  return pass, (pass and "p0 kept off deep sea: " or "p0 drove into deep sea: ") .. s
end
