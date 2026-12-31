-- g06_send_lock_freeze -- after a kill the road repair must not send the
-- builder to rubble off the tank's route while a pill shoots it
-- (C.TREPAIR_ON_ROUTE, 2026-12-17). First written for the send-steer lock
-- (C.BUILDER_SEND_NAV_LOCK_GUARD, afd32d5b0); that lock does not form here.
--
-- THE INCIDENT. Debug session 20261211_084947_1_hvm1211_g06_part2of29,
-- bot2 (HELM, brain 7f727bdcb), brain tick 7278. The bot killed pill #12
-- at (129,122) and the kill handoff made the goal capture_pill #12 in the
-- same tick. The new goal made a road repair job (TREPAIR_JOB) on the rubble
-- at (134,119) and the builder was sent. The capture_pill route was not yet
-- traced, so the send check used the old attack_pill route, which ended on
-- the tank's own square. The tank was locked there (BPSP_NAV lock until
-- 7515, 237 ticks) and pill #3 at (139,124) hit it. The root: the rubble
-- was within TREPAIR_RADIUS (3) of the tank but not on its route, so the
-- trip was for nothing. C.CAPTURE_KEEP_BUILDER (8065afc7b) refuses such
-- roads only within 2.5 squares of the dead pill, so it did not stop it.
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
--     capture_pill, and the goal change looks for a road repair. Without
--     the fix it picks the rubble and sends the builder in #3's fire.
-- The tank cannot die, so the run measures the whole capture leg.
--
-- KNOB VARIANT. SLF_CFG (set by a wrapper such as g06_send_lock_freeze_off)
-- goes to seat 0 through game.bot_init at frame 3; SLF_WANT picks the
-- verdict ("fix" here, "old" in the _off wrapper). Both are read on the
-- first tick: the wrapper's text comes after this file.
--
-- NOTE. This arena makes the road repair and the #3 hit, but not the stale
-- route: with one bot the capture_pill search ends in the handoff tick, so
-- the route is fresh and the tank is not held on its own square. At
-- 8e96877db no send-steer lock forms here at all (the old gate wanted one
-- and failed): the repair builder goes out on the rubble at (134,121) while
-- the tank drives north and west and never crosses it.
--
-- THE FIX UNDER TEST: C.TREPAIR_ON_ROUTE (2026-12-17, Andrew approved; HELM
-- on, MAST / KEEL off). The road repair paves only the tank's own square or
-- the next 1 to 3 squares of the route steering drives (demine.lua
-- find_repair_target). The rubble here is off that route, so the repair is
-- refused (print2 TREPAIR_OFF_ROUTE) and the builder stays in the tank.
--
-- THE MEASURES (from the kill to WATCH brain ticks after it).
--   LEFT: brain ticks until our tank is first out of #3's range (FIRE_R 8.0
--     squares from its centre).
--   OFF: builder road trips off the tank's route. A road trip is the builder
--     out on job "road"; its square is where he is when he turns back (or
--     dies). The trip is off the route when the tank is never on that square
--     between the kill and WATCH. Every trip and every road built is logged
--     (SLF trip / SLF built).
--   The send-steer lock (print2 BPSP_NAV lock=) is info only: look for it in
--   the debug session; the gate no longer needs it.
--
-- THE VERDICT (knob on, this file): PASS when OFF = 0 and LEFT <=
-- LEAVE_LIMIT (200 brain ticks, 4 s; test-only threshold). The gate also
-- wants the refusal (print2 TREPAIR_OFF_ROUTE ... during capture_pill), so a
-- run where the repair never came up proves nothing.
-- g06_send_lock_freeze_off (the knob off, SLF_WANT "old"): PASS when OFF >=
-- 1, the old off-route repair job (print2 TREPAIR_JOB ... during
-- capture_pill) shows the bug.
--
-- One arena frame is one brain tick (the hook tick steps by 2).
--
-- GATE: ticks=12000 bots=1 ai=yesfull gametype=open
-- GATE: print2=TREPAIR_OFF_ROUTE\st=\d+\stile@\S+.*during\scapture_pill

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
local CFG, WANT = nil, "fix"   -- read on frame 1 (SLF_CFG / SLF_WANT)
local cfg_sent = false
local TV = {}        -- tank squares from the kill to WATCH, [my*256+mx] = true
local trips = {}     -- builder road trips after the kill: { x, y, f, how }
local btrip = nil    -- the builder trip in progress: { job, x, y, f }
local built = {}     -- roads our builder built after the kill: { x, y, f }

local function opt(name, dflt)
  local v = _G[name]
  if v == nil then return dflt end
  return v
end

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
  if frame == 1 then
    CFG, WANT = opt("SLF_CFG", nil), opt("SLF_WANT", "fix")
    place_world(g)
  end
  if CFG and not cfg_sent and frame >= 3 then
    cfg_sent = true
    local ok, code = g.bot_init(US, { cfg = CFG })
    g.log("SLF KNOB cfg=" .. CFG .. " bot_init " .. tostring(ok) .. " " .. tostring(code))
  end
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
      -- A trip still out at WATCH counts with the square he is on.
      if btrip and btrip.job == "road" then
        trips[#trips + 1] = { x = btrip.x, y = btrip.y, f = btrip.f, how = "still out" }
      end
      local off = 0
      for _, r in ipairs(trips) do
        local on = TV[r.y * 256 + r.x] and true or false
        if not on then off = off + 1 end
        g.log(string.format("SLF trip road (%d,%d) from f+%d %s tank_over=%s -> %s",
          r.x, r.y, r.f, r.how, tostring(on), on and "on route" or "OFF ROUTE"))
      end
      g.log(string.format("SLF result want=%s left=%d limit=%d hits=%d still_max=%d road_trips=%d off_route=%d built=%d",
        WANT, left, LEAVE_LIMIT, job.hits, job.max, #trips, off, #built))
      if WANT == "old" then
        verdict(off >= 1,
          string.format("knob off: %d road trip(s) off the tank route (want >= 1); left #3 range after %d ticks",
            off, left))
      else
        verdict(off == 0 and left <= LEAVE_LIMIT,
          string.format("%d road trip(s) off the tank route (want 0); left #3 range after %d ticks (limit %d), hits %d",
            off, left, LEAVE_LIMIT, job.hits))
      end
    end
    return
  end
  TV[t.my * 256 + t.mx] = true
  local b = g.builder(US)
  -- Builder road trips: the square where he turns back (or dies) is the
  -- square he went to pave.
  if b and b.state == "going" then
    btrip = btrip or { f = f }
    btrip.job = b.job or btrip.job
    btrip.x, btrip.y = b.mx, b.my
  elseif btrip then
    if btrip.job == "road" then
      trips[#trips + 1] = { x = btrip.x, y = btrip.y, f = btrip.f, how = b and b.state or "?" }
      g.log(string.format("SLF trip road (%d,%d) f+%d..f+%d then %s", btrip.x, btrip.y,
        btrip.f, f, b and b.state or "?"))
    end
    btrip = nil
  end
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

-- Every road our builder builds after the kill (log; the trips decide).
function on_built(g, p, action, x, y, scripted)
  if p ~= US or scripted or not (job and job.k0) then return end
  local f = frame - job.k0
  if f > WATCH or action ~= "road" then return end
  built[#built + 1] = { x = x, y = y, f = f }
  local t = g.tank(US)
  g.log(string.format("SLF built road (%d,%d) f+%d tank=(%s,%s)", x, y, f,
    tostring(t and t.mx), tostring(t and t.my)))
end
