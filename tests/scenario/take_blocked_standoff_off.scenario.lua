-- take_blocked_standoff_off -- take_blocked_standoff with both knobs off
-- (PT2_FAST_SETUP_BODY_FIT=false, PT2_FAST_SETUP_BLOCKED_REPLAN=false): the
-- stall.
--
-- The twin of take_blocked_standoff (same map, layout and pins). Only the
-- knobs, the WANT and the GATE print2 lines differ.
--
-- THE BUG (problem 1 of Andrew's "fix all 3 problems", 2026-12-10). In game
-- g066 (helm100d) bot1 t=42253 pill take v2 chose the standoff
-- so=(126.06,138.33) for target #10 (121,132): 15 wu east of our own cover
-- pill #2's square (125,138). A live pill is solid to a tank, and the
-- tank's box reaches up to 112 wu from its centre (tank.c
-- tankNudgeBuildingsMac), so the tank cannot get there. The fast setup run
-- stops beside it (err_wu 130), the shot from there misses, and the old
-- path (in_range_position) drives at the standoff for ever and never fires:
--   PT2_FAST_SETUP_STOP ... err_wu=130 rem=7 run_ticks=151 shots=0 -> OLD:miss
-- then the target shot the tank from 40 to 10 armour (take_no_fetch run r1,
-- 2026-12-10, the same layout as this one).
--
-- THE FIX, two knobs (fast_setup.lua, attack.lua):
-- C.PT2_FAST_SETUP_BODY_FIT (28788aac1's follow-up): the plan checks that
-- the tank's body fits at the standoff with the engine's own test (tank.c
-- tankNudgeBuildings: a circle of the tank_hit_radius rule, 112 wu, against
-- each solid square). It does not here, so the angle is banned and the take
-- plans again before the drive (PT2_FAST_SETUP_BODY_FIT_REPLAN).
-- C.PT2_FAST_SETUP_BLOCKED_REPLAN (28788aac1), the backup: a run that stops
-- off its standoff (err_wu > the run's 12 wu stop tolerance) with a shot
-- that misses counts as a blocked line (PT2_FAST_SETUP_BLOCKED).
--
-- THE CASE: take_no_fetch's layout (g066 bot1 t=42247, offsets from the
-- target) with the cover pill at its g066 offset T + (4, 6) instead of
-- T + (0, 6):
--   target T   enemy pill, 8 armour                 g066 #10 (121,132)
--   our tank   T + (-2, 13), 40 armour, 37 shells,  g066 (119,145)
--              11 trees, 1 pill carried
--   cover C    our pill, 15 armour, T + (4, 6)      g066 #2 (125,138)
--   near N     our pill, 15 armour, T + (-5, 7)     g066 #9 (116,139)
--   5 more of our pills (15 armour) behind the tank.
-- The field is grass. The enemy tank (tests/brains/idle.lua) is parked far
-- away and cannot die. Pins in both twins: TANK_COMBAT_ENABLED=false and
-- PILL_REPOSITION_ENABLED=false (as take_no_fetch). GET_PILL_BLOCKERS is
-- HELM's (off). g066's own terrain is not used: on an exact copy of g066's
-- field and units at t=42247 a fresh brain never chose to take #10 (its
-- cost was 232 there against 72 in g066, which had its history).
--
-- PASS (take_blocked_standoff, HELM): T hit and captured by our tank within the
-- round; the plan log shows a body_fit refusal (PT2_FAST_SETUP_PLAN ...
-- -> OLD:body_fit) and PT2_FAST_SETUP_BODY_FIT_REPLAN; no blocked stop: no
-- PT2_FAST_SETUP_BLOCKED t=... line and no PT2_FAST_SETUP_STOP off F by
-- more than the run's 12 wu stop tolerance that went the old way. (A stop
-- past F with the shot clear, "err_wu=27 rem=-24 -> shoot_pill", is a
-- good stop and passes.)
-- PASS (take_body_fit_only, cfg=PT2_FAST_SETUP_BLOCKED_REPLAN=false): the
-- same as this arena: the body check alone fixes it.
-- PASS (take_blocked_standoff_off, both knobs false, this arena):
-- T not captured within the round, the brain printed the stall line
-- PT2_FAST_SETUP_STOP ... -> OLD:miss and no PT2_FAST_SETUP_BLOCKED.
--
-- Clock: game.tick() counts 100 a second (README, "The clock doubled").
--
-- GATE: ticks=12000 bots=0 ai=yesfull gametype=open
-- GATE: print2=PT2_FAST_SETUP_STOP.*OLD:miss
-- GATE: print2_not=PT2_FAST_SETUP_BLOCKED\st=,PT2_FAST_SETUP_BODY_FIT_REPLAN\st=

TBS_WANT = "stall"
TBS_TOKENS = "cfg=PT2_FAST_SETUP_BODY_FIT=false;cfg=PT2_FAST_SETUP_BLOCKED_REPLAN=false"

local FOE_BRAIN = "../tests/brains/idle.lua"
local P0, FOE = 0, 2
local PINS = "cfg=TANK_COMBAT_ENABLED=false;cfg=PILL_REPOSITION_ENABLED=false"
local Tp = { x = 140, y = 125 }            -- the target's square
local TANK = { -2, 13 }
local COVER = { 4, 6 }                     -- g066: #2 (125,138) = T + (4, 6)
local NEAR = { -5, 7 }
local MORE = { { -12, 15 }, { -8, 21 }, { 0, 22 }, { 7, 18 }, { 12, 12 } }
local SETTLE = 300                         -- ticks kept after the capture

local function opt(name, dflt)
  local v = rawget(_G, name)
  if v == nil then return dflt end
  return v
end

local frame = 0
local spawned = {}
local phase = "setup"
local T, K, Cn, Nn = nil, nil, nil, nil
local OURS = {}                            -- placed pill n -> label
local A = { picks = {}, hit = nil, dead = nil, cap = nil, start = nil }

local function tokens()
  local t = PINS
  local extra = opt("TBS_TOKENS", "")
  if extra ~= "" then t = t .. ";" .. extra end
  return t
end

function on_choose_start(g, p) return 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and n == FOE then return false end
  return nil
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted then return end
  local t = g.tank(P0)
  g.log(string.format("TBS pickup tick %d pill %d (%s) by p%d tank=(%s,%s) captured=%s",
    g.tick(), n, OURS[n] or (n == T and "T" or (n == K and "K" or "?")), p,
    tostring(t and t.mx), tostring(t and t.my), tostring(A.cap ~= nil)))
  if OURS[n] and not A.cap then A.picks[#A.picks + 1] = { n = n, tick = g.tick(), what = OURS[n] } end
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim ~= P0 then return end
  g.log(string.format("TBS p0 killed tick %d by %s cause %s", g.tick(), tostring(killer), tostring(cause)))
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted then return end
  g.log(string.format("TBS placed tick %d pill %d by p%d armour %d", g.tick(), n, p, armour))
end

local function add(g, d, label)
  local n, e = g.add_pill(Tp.x + d[1], Tp.y + d[2], P0, 15)
  if not n then g.log("TBS add_pill refused " .. label .. ": " .. tostring(e)); return nil end
  OURS[n] = label
  return n
end

function on_tick(g, tick)
  frame = frame + 1
  if not spawned[P0] and frame >= 2 then
    spawned[P0] = true
    local u, err = g.spawn_bot{ slot = P0, name = "HELM", team = 2, start = 1,
                                init = g.init_tokens(tokens()) }
    if u == nil then g.log("TBS spawn_bot(p0) failed: " .. tostring(err)) end
    g.log("TBS tokens " .. tokens() .. " want=" .. opt("TBS_WANT", "take"))
  end
  if not spawned[FOE] and frame >= 4 then
    spawned[FOE] = true
    local u, err = g.spawn_bot{ slot = FOE, name = "Owner", brain = FOE_BRAIN, team = 1, start = 1 }
    if u == nil then g.log("TBS spawn_bot(foe) failed: " .. tostring(err)) end
  end
  if frame <= 240 then g.set_team(P0, 2); g.set_team(FOE, 1) end
  local t0, tf = g.tank(P0), g.tank(FOE)
  if not t0 or not tf then return end

  if phase == "setup" then
    if frame == 60 then
      local ok = g.fill_rect(Tp.x - 28, Tp.y - 24, Tp.x + 38, Tp.y + 28, g.TERRAIN.grass)
      g.log("TBS field " .. tostring(ok))
    end
    if frame == 70 then
      g.teleport(P0, Tp.x + TANK[1], Tp.y + TANK[2], 64); g.set_boat(P0, false); g.set_speed(P0, 0)
    end
    if frame == 140 then
      -- after the fill has landed (a teleport onto the field at frame 70
      -- was refused: "the square will not take it")
      local ok, e = g.teleport(FOE, Tp.x + 34, Tp.y + 24, 192)
      g.set_boat(FOE, false); g.set_speed(FOE, 0)
      g.log("TBS foe teleport " .. tostring(ok) .. " " .. tostring(e))
    end
    if frame == 150 then
      local e
      T, e = g.add_pill(Tp.x, Tp.y, FOE, 8)
      if not T then g.log("TBS add_pill T refused: " .. tostring(e)) end
      Cn = add(g, COVER, "cover")
      Nn = add(g, NEAR, "near")
      for i, d in ipairs(MORE) do add(g, d, "more" .. i) end
      K, e = g.add_pill(Tp.x - 20, Tp.y + 24, P0, 15)
      if not K then g.log("TBS add_pill K refused: " .. tostring(e)) end
    end
    if frame == 154 then
      local ok, e = g.give_pill(P0, K)
      g.log("TBS give_pill K " .. tostring(ok) .. " " .. tostring(e))
      g.set_stocks(P0, { armour = 40, shells = 37, trees = 11, mines = 0 })
      g.teleport(P0, Tp.x + TANK[1], Tp.y + TANK[2], 64); g.set_speed(P0, 0)
      A.start = g.tick()
      local c, n = g.pill(Cn), g.pill(Nn)
      g.log(string.format("TBS start tick %d T=%s(%d,%d) cover=%s(%d,%d) near=%s(%d,%d) K=%s tank=(%d,%d) pills=%s",
        A.start, tostring(T), Tp.x, Tp.y, tostring(Cn), c and c.x or -1, c and c.y or -1,
        tostring(Nn), n and n.x or -1, n and n.y or -1, tostring(K), t0.mx, t0.my, tostring(g.tank(P0).pills)))
      phase = "run"
    end
    return
  end

  local tp = T and g.pill(T)
  if tp and not A.hit and tp.armour < 8 and not tp.in_tank then
    A.hit = tick
    g.log(string.format("TBS T first hit tick %d armour %d tank=(%d,%d)", tick, tp.armour, t0.mx, t0.my))
  end
  if tp and tp.armour == 0 and not tp.in_tank and not A.dead then
    A.dead = tick
    g.log(string.format("TBS T dead tick %d tank=(%d,%d) shells=%d", tick, t0.mx, t0.my, t0.shells))
  end
  if tp and tp.owner == P0 and not A.cap then
    A.cap = tick
    g.log(string.format("TBS T captured tick %d by p0 tank=(%d,%d) shells=%d armour=%d",
      tick, t0.mx, t0.my, t0.shells, t0.armour))
  end
  if (tick - A.start) % 500 == 0 then
    g.log(string.format("TBS state tick %d tank=(%d,%d) a%d s%d pills=%d T=a%s o%s foe=(%d,%d)",
      tick, t0.mx, t0.my, t0.armour, t0.shells, t0.pills or -1,
      tostring(tp and tp.armour), tostring(tp and tp.owner), tf.mx, tf.my))
  end
  if A.cap and tick >= A.cap + SETTLE then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local want = opt("TBS_WANT", "take")
  local s = string.format("cap=%s dead=%s hit=%s picks=%d",
    A.cap and tostring(A.cap - A.start) or "-", A.dead and tostring(A.dead - A.start) or "-",
    A.hit and tostring(A.hit - A.start) or "-", #A.picks)
  g.log("TBS_RESULT " .. want .. " " .. s)
  if want == "take" then
    if not A.hit then return false, "T never hit (the tank did not fire); " .. s end
    if not A.cap then return false, "T not captured; " .. s end
    return true, s
  else
    if A.cap then return false, "T captured, no stall; " .. s end
    return true, "T never captured (the stall); " .. s
  end
end
