-- roost_startup_hold_off -- ROOST control (fix OFF) for BUILDER_POOL_STARTUP_HOLD (2026-12-22).
--
-- The bug (sweepwall p40, brain t=51): init.lua zeroes every LGM order while
-- the brain's age is STARTUP_HOLD_TICKS (16) or less. The builder pool still
-- opened a job on its first tick (BP_DISPATCH t=51 job=topup). The order
-- never reached the engine, so the man stayed in the tank, and the pool
-- waited 31 ticks for him before it gave up (BP_ABORT why=no_change). Here
-- the first job is a farm, so the same abort says why=no_wood (measured OFF:
-- BP_DISPATCH t=51, BP_ABORT t=82 why=no_wood lgm=home, the man first out at
-- t=82 and home at t=302; ON: home at t=199).
-- The fix: builder.lua keeps a pool winner unsent during the hold and logs
-- BP_SEND_DROPPED why=startup_hold; the pool picks again after the hold
-- (C.BUILDER_POOL_STARTUP_HOLD, HELM on, MAST/KEEL off).
--
-- The set-up, on a copy of the capture_lgm_hunt_H1 map: p0 (the real brain)
-- alone, trees 0, a forest patch FOREST beside it, every pill hidden, every
-- base p0's with full stock. A tree job is ready on the brain's first tick.
--
-- PASS (log checks on p0's print2):
--   * no BP_ABORT why=no_change or no_wood with lgm=home (the lost job);
--   * a BP_SEND_DROPPED why=startup_hold (the hold case happened);
--   * a BP_DONE outcome=ok (the job went after the hold and the man came back).
-- With cfg=BUILDER_POOL_STARTUP_HOLD=false the bug shows (FAIL).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: expect=fail BUILDER_POOL_STARTUP_HOLD off: the first-tick pool job is lost (BP_ABORT no_wood, man home)
-- GATE: ticks=12000 bots=0 ai=yesfull gametype=open
-- GATE: log forbid id=no_lost_job bot=0 /BP_ABORT t=\d+ .*why=(?:no_change|no_wood) .*lgm=home/
-- GATE: log expect id=hold_case bot=0 /BP_SEND_DROPPED t=\d+ .*why=startup_hold/
-- GATE: log expect id=job_done bot=0 /BP_DONE t=\d+ .*outcome=ok/

local TOKENS = "cfg=BUILDER_POOL_STARTUP_HOLD=false"
local TAG    = "STARTHOLD"

local P0      = 0
local P0_AT   = { 128, 134 }
local FOREST  = { 124, 136, 126, 138 }   -- x0, y0, x1, y1
local RUN_END = 1500                     -- engine ticks after the start (15 s)

local frame, phase = 0, "setup"
local A = { start = nil }

function on_choose_start(g, p) return 1 end

function can_die(g, kind, n, killer, cause, pill)
  if phase ~= "run" and (kind == "tank" or kind == "builder") then return false end
  return nil
end

function on_tick(g, tick)
  frame = frame + 1
  if phase == "setup" then
    if frame == 20 then
      for i = 1, g.num_pills() do
        local p = g.pill(i)
        if p and not p.in_tank then g.set_pill_owner(i, g.NEUTRAL); g.hide_pill(i) end
      end
      for i = 1, g.num_bases() do g.set_base_owner(i, P0, true); g.set_base_stock(i, 90, 90, 90) end
      g.fill_rect(FOREST[1], FOREST[2], FOREST[3], FOREST[4], g.TERRAIN.forest)
    end
    if frame == 40 then
      local u, err = g.spawn_bot{ slot = P0, name = "HELM p0", team = 1, start = 1, init = g.init_tokens(TOKENS) }
      if u == nil then g.log(TAG .. " spawn_bot(p0) failed: " .. tostring(err)) end
      phase = "wait"
    end
    return
  end
  if phase == "wait" then
    if not g.tank(P0) then return end
    g.teleport(P0, P0_AT[1], P0_AT[2], 0); g.set_speed(P0, 0); g.set_boat(P0, false)
    g.set_stocks(P0, { armour = 40, shells = 40, mines = 0, trees = 0 })
    A.start = g.tick()
    g.log(string.format("%s_START t=%d p0=(%d,%d) trees=0", TAG, A.start, P0_AT[1], P0_AT[2]))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  local m0 = g.tank(P0)
  if m0 and m0.trees ~= A.trees then
    A.trees = m0.trees
    g.log(string.format("%s_TREES +%d trees=%s", TAG, tick - A.start, tostring(m0.trees)))
  end
  if tick - A.start >= RUN_END then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

-- The log checks above decide the run; the script verdict passes when p0
-- is alive at the end (the brain did not crash).
VERDICT_CHECK = function(g)
  local m0 = g.tank(P0)
  local s = string.format("p0 alive=%s trees=%s", tostring(m0 ~= nil and not m0.dead), tostring(m0 and m0.trees))
  g.log(TAG .. "_RESULT " .. s)
  return m0 ~= nil and not m0.dead, s
end
