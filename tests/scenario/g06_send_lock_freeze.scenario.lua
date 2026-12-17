-- g06_send_lock_freeze -- a builder send must not lock the tank on a stale
-- route while a pill shoots it (C.BUILDER_SEND_NAV_LOCK_GUARD, afd32d5b0).
--
-- THE INCIDENT. Debug session 20261211_084947_1_hvm1211_g06_part2of29,
-- bot2 (HELM, brain 7f727bdcb), brain tick 7278. The bot killed pill #12
-- at (129,122) and the kill handoff made the goal capture_pill #12 in the
-- same tick. The new goal made a road repair job (TREPAIR_JOB) on the rubble
-- at (134,119) and the builder was sent. The capture_pill route was not yet
-- traced, so the send check used the old attack_pill route, which ended on
-- the tank's own square. The tank was locked there (BPSP_NAV lock until
-- 7515, 237 ticks) and pill #3 at (139,124) hit it.
--
-- THE ARENA. Map: data/maps/DH-Oil Rig Corners.map, unchanged (the loader
-- moves it by (-2,-2); every square below is a game square, as the bot's log
-- prints them). One bot, seat 0, the -bots seat, so run_gate --brain picks
-- the brain under test.
--   * Pills: #12 neutral at (129,122), armour 15; our pills (124,114),
--     (125,112), (139,129). Bases: all ours.
--   * Our tank at (137,118), heading 92, speed 56, armour 40, shells 40,
--     trees 14, no mines, builder in the tank. The bot attacks #12.
--   * When #12 first loses armour (the bot is on it), #3 goes in neutral,
--     armour 15, at the tank + P3_OFF (+2,+6, as at g06 7278), so the bot
--     knows it at the kill.
--   * When #12 dies, rubble goes on the line from the tank to #12, RUB_D (3)
--     squares out, as (134,119) was at g06. The kill handoff makes the goal
--     capture_pill, the goal change makes the road repair job on the rubble,
--     and the builder is sent with a send-steer lock (BPSP_NAV) in #3's fire.
-- The tank cannot die, so the run measures the whole lock.
--
-- NOTE. This arena makes the lock and the #3 hit while it holds, but not the
-- stale route: with one bot the capture_pill search ends in the handoff
-- tick, so the route is fresh and the tank is not held on its own square.
-- It tests the other end of the guard: the lock ends when our armour falls
-- (SEND_STEER_DROP why=armour).
--
-- THE MEASURE. LEFT: brain ticks from the kill until our tank is first out
-- of #3's range (FIRE_R 8.0 squares from its centre).
--
-- THE VERDICT: LEFT <= LEAVE_LIMIT (200 brain ticks, 4 s; test-only
-- threshold). The gate also wants the repair job made by the capture goal
-- (print2 TREPAIR_JOB ... during capture_pill) and a send-steer lock
-- (print2 BPSP_NAV lock=(x,y)), so a run without the send proves nothing.
-- At 7f727bdcb the lock holds after the hit and the tank leaves at about
-- 228 ticks. At afd32d5b0 and later (knob on) the hit ends the lock and the
-- tank leaves at about 171 ticks.
--
-- One arena frame is one brain tick (the hook tick steps by 2).
--
-- GATE: ticks=12000 bots=1 ai=yesfull gametype=open
-- GATE: print2=TREPAIR_JOB\st=\d+\stile@\S+\stt=6\scost=\d+\sduring\scapture_pill,BPSP_NAV\st=\d+\slock=\(\d+

local US = 0
local P3, P12 = { 139, 124 }, { 129, 122 }
local P12_ARM = 15
local ARM0, SH0 = 40, 40
local RUB_D = 3              -- squares from the tank toward #12 (g06: 3)
local P3_OFF = { 2, 6 }      -- #3 from the tank at the kill (g06: (+2,+6))
local FIRE_R, STILL_R = 8.0, 0.5   -- STILL_R: logged still runs only
local LEAVE_LIMIT = 200     -- brain ticks (4 s), test-only
local WATCH = 400           -- brain ticks after the kill
local OURS = { { 124, 114 }, { 125, 112 }, { 139, 129 } }

local frame = 0
local p12n, p3n = nil, nil
local p12a = nil
local job = nil
local said = false

function can_die(g, kind, n) if kind == "tank" and n == US then return false end return nil end

local function place_world(g)
  for n = 1, g.num_pills() do
    if g.pill(n) then g.remove_pill(n) end
  end
  p12n = g.add_pill(P12[1], P12[2], g.NEUTRAL, P12_ARM)
  for _, p in ipairs(OURS) do g.add_pill(p[1], p[2], US, 15) end
  for i = 1, g.num_bases() do
    if g.base(i) then g.set_base_owner(i, US) end
  end
end

local function d3(t)
  return math.sqrt((t.wx / 256 - (P3[1] + 0.5)) ^ 2 + (t.wy / 256 - (P3[2] + 0.5)) ^ 2)
end

function on_tick(g, tick)
  frame = frame + 1
  if frame == 1 then place_world(g) end
  local t = g.tank(US)
  if not t or t.dead then return end
  if not job then
    if frame >= 20 then
      g.teleport(US, 137, 118, 92); g.set_boat(US, false); g.set_speed(US, 56)
      g.set_stocks(US, { armour = ARM0, shells = SH0, mines = 0, trees = 14 })
      job = { f0 = frame, run = 0, max = 0, max_at = nil, ax = nil, ay = nil,
              arm = ARM0, hits = 0 }
      g.log(string.format("SLF start f%d tick %d", frame, g.tick()))
    end
    return
  end
  local q = p12n and g.pill(p12n)
  if q and q.armour ~= p12a then
    g.log(string.format("SLF p12 armour %s -> %d f%d us=(%d,%d)", tostring(p12a), q.armour, frame, t.mx, t.my))
    p12a = q.armour
  end
  if not job.k0 then
    -- The bot has started on #12: #3 goes in beside the tank now, so the
    -- bot knows it at the kill, as at g06.
    if not p3n and q and q.armour < P12_ARM then
      P3 = { t.mx + P3_OFF[1], t.my + P3_OFF[2] }
      p3n = g.add_pill(P3[1], P3[2], g.NEUTRAL, 15)
      g.log(string.format("SLF add #3 f%d us=(%d,%d) #3=(%d,%d)", frame, t.mx, t.my, P3[1], P3[2]))
    end
    if q and q.armour == 0 then
      -- #12 is dead: the kill handoff makes the goal capture_pill on the
      -- next brain tick. Put the rubble on the line from the tank to #12
      -- and #3 beside the tank, as they were at g06 7278.
      job.k0 = frame
      local dx, dy = P12[1] - t.mx, P12[2] - t.my
      local l = math.max(1, math.sqrt(dx * dx + dy * dy))
      local rx = t.mx + math.floor(dx / l * RUB_D + 0.5)
      local ry = t.my + math.floor(dy / l * RUB_D + 0.5)
      g.set_tile(rx, ry, g.TERRAIN.rubble)
      g.log(string.format("SLF kill f%d us=(%d,%d) rubble=(%d,%d)", frame, t.mx, t.my, rx, ry))
    end
    return
  end
  local f = frame - job.k0
  if f > WATCH then
    if not said then
      said = true
      local left = job.left or (WATCH + 1)
      g.log(string.format("SLF result left=%d limit=%d hits=%d still_max=%d",
        left, LEAVE_LIMIT, job.hits, job.max))
      verdict(left <= LEAVE_LIMIT,
        string.format("left #3 range after %d ticks (limit %d), hits %d",
          left, LEAVE_LIMIT, job.hits))
    end
    return
  end
  local b = g.builder(US)
  local out = b and b.state ~= "in_tank"
  local x, y = t.wx / 256, t.wy / 256
  local near = job.ax and math.abs(x - job.ax) <= STILL_R and math.abs(y - job.ay) <= STILL_R
  if not job.left and d3(t) > FIRE_R then
    job.left = f
    g.log(string.format("SLF left #3 range f+%d us=(%d,%d)", f, t.mx, t.my))
  end
  if out and d3(t) <= FIRE_R then
    if near then
      job.run = job.run + 1
    else
      job.run, job.ax, job.ay = 1, x, y
    end
    if job.run > job.max then job.max = job.run; job.max_at = f end
  else
    job.run, job.ax, job.ay = 0, nil, nil
  end
  if t.armour ~= job.arm then
    if t.armour < job.arm then job.hits = job.hits + 1 end
    g.log(string.format("SLF armour %d -> %d f+%d at (%d,%d) d3=%.1f still_run=%d builder=%s",
      job.arm, t.armour, f, t.mx, t.my, d3(t), job.run, b and b.state or "?"))
    job.arm = t.armour
  end
  if f % 50 == 0 then
    g.log(string.format("SLF f+%d us=(%d,%d) d3=%.1f arm=%d builder=%s run=%d max=%d",
      f, t.mx, t.my, d3(t), t.armour, b and b.state or "?", job.run, job.max))
  end
end
