-- g06_pp_hold_sitting -- the attack_pill plan_position hold for a builder
-- out of the tank must not leave the tank standing in the target pill's fire
-- (C.ATTACK_PP_HOLD_SAFE_SPOT, f1160dabe).
--
-- THE INCIDENT. Debug session 20261211_084947_1_hvm1211_g06_part3of29,
-- bot2 (HELM, brain 7f727bdcb), brain tick 11323. At 11215 a new builder
-- came down after his death and walked home. At 11219 the bot picked
-- attack_pill #3 (neutral, (139,124)) in plan_position, and PP_HOLD_LGM
-- (attack.lua) held it there until the man was back. The steering for
-- plan_position brakes, so the tank stood on (136,122), 3.6 squares from #3,
-- from about 11294 to 11660. #3 hit it at 11293, 11397, 11501 and 11604
-- (armour 40 -> 20).
--
-- THE ARENA. Map: data/maps/DH-Oil Rig Corners.map, unchanged (the loader
-- moves it by (-2,-2); every square below is a game square, as the bot's log
-- prints them). One bot, seat 0, the -bots seat, so run_gate --brain picks
-- the brain under test.
--   * Pills: only #3 neutral at (139,124), armour 15, and our pills of
--     11216 (#0 (124,114), #2 (125,112), #5 (139,129), #13 (136,126)). No
--     other target, so the bot's errand is attack_pill #3.
--   * Bases: all ours, so no base errand.
--   * The builder is killed on the tank (kill_lgm force) and dropped at
--     MAN_AT, MAN_FROM squares short of it. The tank waits at PARK, out of
--     #3's range, while he is in the air. When he lands and walks home
--     (man_status 1 -> 2, as at g06 11215) the tank is put at (134,121),
--     heading 72, armour 40, shells 26, trees 2, no mines (g06 11216).
-- The tank cannot die, so the run measures the whole hold.
--
-- THE MEASURE. Hits on our tank (armour down) in the first WATCH brain
-- ticks after the builder lands: the hold time, when only #3 can hit it.
-- STILL_MAX, the longest run of brain ticks the tank stood on one world spot
-- in #3's range (FIRE_R 8.0) with its builder out, is logged as well.
--
-- THE VERDICT: hits <= HIT_LIMIT (1 in WATCH = 600 brain ticks, 12 s;
-- test-only thresholds). The gate also wants the hold itself (print2
-- PP_HOLD_LGM for #3), so a run where the bot never held proves nothing.
-- At 7f727bdcb the hold brakes on (134,121) and #3 hits it about every 104
-- ticks, 40 -> 20, as in g06. At f1160dabe (knob on) the tank waits on a
-- safe square out of #3's range.
--
-- One arena frame is one brain tick (the hook tick steps by 2).
--
-- GATE: ticks=12000 bots=1 ai=yesfull gametype=open
-- GATE: print2=PP_HOLD_LGM\st=\d+\spill=\(139.124\)

local US = 0
local P3 = { 139, 124 }
local FIRE_R = 8.0
local HIT_LIMIT = 1         -- test-only
local WATCH = 600           -- brain ticks after the builder lands, test-only
local MAN_AT, MAN_FROM = { 124, 116 }, 4
local PARK = { 130, 128 }    -- 9.9 squares from #3, out of its range

local OURS = { { 124, 114 }, { 125, 112 }, { 139, 129 }, { 136, 126 } }

local frame = 0
local placed = false
local p3n = nil
job = nil
local said = false

function can_die(g, kind, n) if kind == "tank" and n == US then return false end return nil end

local function place_world(g)
  for n = 1, g.num_pills() do
    if g.pill(n) then g.remove_pill(n) end
  end
  local e
  p3n, e = g.add_pill(P3[1], P3[2], g.NEUTRAL, 15)
  if not p3n then g.log("PPH add_pill #3 failed: " .. tostring(e)) end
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
  if not placed then placed = true; place_world(g) end
  local t = g.tank(US)
  if not t or t.dead then return end
  if frame <= 200 then
    local p = p3n and g.pill(p3n)
    if p and p.owner ~= g.NEUTRAL and not p.in_tank then g.set_pill_owner(p3n, g.NEUTRAL) end
  end
  if not job then
    if frame == 20 then
      -- The builder dies now and comes down near the tank; the tank waits
      -- out of #3's range (PARK) while he is in the air.
      g.teleport(US, PARK[1], PARK[2], 72); g.set_boat(US, false); g.set_speed(US, 0)
      local okl, el = g.kill_lgm(US, nil, true)
      local okp, ep = g.builder_parachute(US, MAN_AT[1], MAN_AT[2], MAN_FROM)
      g.log(string.format("PPH kill f%d kill_lgm=%s %s parachute=%s %s", frame,
        tostring(okl), tostring(el or ""), tostring(okp), tostring(ep or "")))
    elseif frame > 20 then
      local b = g.builder(US)
      if b and (b.state == "going" or b.state == "returning") then
        -- He is down and walking home (man_status 1 -> 2): the g06 moment.
        g.teleport(US, 134, 121, 72); g.set_speed(US, 0)
        g.set_stocks(US, { armour = 40, shells = 26, mines = 0, trees = 2 })
        job = { f0 = frame, run = 0, max = 0, max_at = nil, lx = nil, ly = nil,
                arm = 40, hits = 0, out_f = 0 }
        g.log(string.format("PPH start f%d builder=%s at (%d,%d)", frame, b.state, b.mx, b.my))
      end
    end
    return
  end
  local f = frame - job.f0
  if f > WATCH then
    if not said then
      said = true
      g.log(string.format("PPH result hits=%d limit=%d still_max=%d at f+%s builder_out=%d",
        job.hits, HIT_LIMIT, job.max, tostring(job.max_at), job.out_f))
      verdict(job.hits <= HIT_LIMIT,
        string.format("hits %d in %d ticks (limit %d), still in range max %d",
          job.hits, WATCH, HIT_LIMIT, job.max))
    end
    return
  end
  local b = g.builder(US)
  local out = b and b.state ~= "in_tank"
  if out then job.out_f = job.out_f + 1 end
  local still = (t.wx == job.lx and t.wy == job.ly)
  if out and still and d3(t) <= FIRE_R then
    job.run = job.run + 1
    if job.run > job.max then job.max = job.run; job.max_at = f end
  else
    job.run = 0
  end
  job.lx, job.ly = t.wx, t.wy
  if t.armour ~= job.arm then
    if t.armour < job.arm then job.hits = job.hits + 1 end
    g.log(string.format("PPH armour %d -> %d f+%d at (%d,%d) d3=%.1f still_run=%d builder=%s",
      job.arm, t.armour, f, t.mx, t.my, d3(t), job.run, b and b.state or "?"))
    job.arm = t.armour
  end
  if f % 100 == 0 then
    g.log(string.format("PPH f+%d us=(%d,%d) d3=%.1f arm=%d builder=%s run=%d max=%d",
      f, t.mx, t.my, d3(t), t.armour, b and b.state or "?", job.run, job.max))
  end
end
