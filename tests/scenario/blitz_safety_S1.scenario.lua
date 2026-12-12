-- blitz_safety_S1 -- a blitz commander with no safe standoff gives the blitz up.
--
-- THE FEATURES (HELM, Andrew Dec 8 2026, attack.lua):
--   C.BLITZ_REJECT_NO_SAFE_SPOT   a commander whose every standoff candidate
--     is UNSAFE gives the blitz up (BLITZ_SPOT_UNSAFE per spot, then
--     BLITZ_REJECT_NO_SAFE_SPOT). Unsafe = (A or C) and B:
--       A  another live pill that is not ours has the spot in fire range
--          (PILL_FIRE_RANGE 8) and, with C.BLITZ_STANDOFF_SAFETY_LOS, its
--          shell reaches the spot (no wall or pill in between);
--       B  the spot is enemy ground (influence term > 0);
--       C  an enemy tank we see is within BLITZ_REJECT_ENEMY_TANK_RANGE (8).
--   C.BLITZ_UNSAFE_PENALTY        after the give-up the pill's pool-6 cost is
--     x2 for 1000 brain ticks (20 s) (the "unsafe_rej{x2 ...}" term).
--   C.BLITZ_SPOT_RECHECK          commander and committed soldier test the
--     spot again every BLITZ_SPOT_RECHECK_TICKS (25 = 0.5 s) on the way and while
--     waiting, before GO (BLITZ_SPOT_RECHECK ... -> repick / cancel / leave).
--   C.BLITZ_SOLDIER_SPOT_SAFETY   the soldier's scan pick skips unsafe spots
--     (BLITZ_PICK_SAFETY); none safe = it leaves (BLITZ_SOLDIER_LEAVE_UNSAFE).
--
-- WHAT IS REAL. The engine, two GoalHunter brains on team 2 (they elect a
-- commander and a soldier themselves), the pills, shells and damage.
-- WHAT IS SCRIPTED. The enemy tank (tests/brains/idle.lua, team 1): it owns
-- the pills and cannot die. It sits in its boat on its own pad far east,
-- except where a scene moves it. Pins for our bots, as blitz_blocker_A:
-- TANK_COMBAT_ENABLED=false (no chase of the enemy tank) and
-- STRATEGIC_PLACE_ENABLED=false.
--
-- THE MAPS: tests/generate_blitz_safety_maps.py (a start pad in the west, a
-- 3-wide bridge east to a grass island of radius 7 round the target pill T,
-- deep sea round it; map pill 1 is T). One script, four scenes, chosen by the
-- arena's name (GATE_NAME); S2, S3 and S4 include this file.
--
--   S1  T plus cover pills Q1 (0,-2) and Q2 (+2,0), all the enemy's, armour
--       15 (hard takes: a commander is elected). Every island square a tank
--       could shoot from is in range of another pill with a clear shot, so
--       whichever pill the commander picks, it gives the blitz up.
--       Expect BLITZ_SPOT_UNSAFE + BLITZ_REJECT_NO_SAFE_SPOT, no GO.
--   S2  T alone. When the first of our tanks is trig_r (13) squares from T
--       (the blitz started, the tanks on the bridge), the enemy tank is put
--       on the island at foe_off (-4,-5) from T: within 8 of the west
--       standoffs the commander drives to, more than 8 from the east ones.
--       Expect BLITZ_SPOT_RECHECK ... unsafe -> repick (then "repick ->
--       (x,y) safe=" or "no safe spot ... cancel").
--   S3  the S4 layout. The commander's west standoff for T is behind the
--       wall (safe); the clash rule keeps the soldier off the squares beside
--       it and every other square is in Q1's or Q2's fire, so the soldier
--       leaves. Expect BLITZ_SOLDIER_LEAVE_UNSAFE.
--   S4  S1 plus a 2x2 wall WNW of T that stops Q1's and Q2's shells to the
--       squares just west of T. Expect a GO on T, a BLITZ_SPOT_UNSAFE with a
--       "clear=no" shell (the wall), and no BLITZ_REJECT_NO_SAFE_SPOT for T
--       (the cover pills themselves still have no safe spot). The verdict
--       also wants T ours at the end.
--
-- THE VERDICT. The scenario cannot see the brain think; its verdict says the
-- set-up ran (tanks spawned, pills the enemy's) and logs what the world did:
-- each tank's closest distance to T, damage, deaths, and the pills' owners
-- and armour at the end. The brain's decision is checked by the gate's
-- print2= / print2_not= items (run_gate.py, THE BRAIN'S OWN LINES).
-- One arena frame is one brain tick (the hook tick steps by 2).
--
-- GATE: ticks=7000 bots=0 ai=yesfull gametype=open
-- GATE: print2=BLITZ_SPOT_UNSAFE,BLITZ_REJECT_NO_SAFE_SPOT
-- GATE: brainrec=_unsafe_rej_mult
-- GATE: print2_not=BLITZ_GO\s

local OUR_BRAIN = "../brains/GoalHunter/init.lua"
local FOE_BRAIN = "../tests/brains/idle.lua"
local P0, P1, FOE = 0, 1, 2
local US = { P0, P1 }
local PINS = "cfg=TANK_COMBAT_ENABLED=false;cfg=STRATEGIC_PLACE_ENABLED=false"

-- Per scene. foe_off: where the enemy tank is put, from T (nil = stays on
-- its pad); trig_r: our first tank this close to T (squares) puts it there;
-- t_ours: the verdict wants T ours at the end (the blitz went on).
local SCENES = {
  S1 = { },
  S2 = { foe_off = { -4, -5 }, trig_r = 13 },
  S3 = { },
  S4 = { t_ours = true },
}

local function scene_name()
  local n = tostring(GATE_NAME or "blitz_safety_S1")
  return n:match("_(S%d)$") or "S1"
end
local SC = scene_name()
local CFG = SCENES[SC] or {}
-- A twin may override any field (BSAFE_FOE_OFF, BSAFE_TRIG_R, BSAFE_TOKENS).
local function cfg(k, field)
  local v = _G[k]
  if v ~= nil then return v end
  return CFG[field]
end

local frame = 0
local spawned = {}
local Tp = nil                 -- T's square
local npills = 0
local started = false
local job = nil
local foe_moved = false
local foe_ok = false
local said_end = false

local function tokens()
  local t = PINS
  local extra = cfg("BSAFE_TOKENS", "tokens") or ""
  if extra ~= "" then t = t .. ";" .. extra end
  return t
end

function on_choose_start(g, p)
  if p == P0 then return 1 end
  if p == P1 then return 2 end
  if p == FOE then return 3 end
  return nil
end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and n == FOE then return false end
  return nil
end

local function own_pills(g)
  npills = g.num_pills()
  for i = 1, npills do
    local p = g.pill(i)
    if p and not p.in_tank then
      if p.owner ~= FOE then g.set_pill_owner(i, FOE) end
      if p.armour < 15 then g.set_pill_armour(i, 15) end
    end
  end
end

local function dist_T(t)
  return math.sqrt((t.wx / 256 - (Tp.x + 0.5)) ^ 2 + (t.wy / 256 - (Tp.y + 0.5)) ^ 2)
end

local function pills_txt(g)
  local s = {}
  for i = 1, npills do
    local p = g.pill(i)
    if p then
      s[#s + 1] = string.format("#%d(%d,%d)o%d a%d", i, p.x, p.y, p.owner, p.armour)
    else
      s[#s + 1] = string.format("#%d gone", i)
    end
  end
  return table.concat(s, " ")
end

local function watch(g)
  local f = frame - job.f0
  -- a pill that turns ours (T or a cover pill) is logged once
  job.ours = job.ours or {}
  for n = 1, npills do
    local p = g.pill(n)
    if p and not job.ours[n] and (p.owner == P0 or p.owner == P1) then
      job.ours[n] = true
      g.log(string.format("BSAFE job 1 captured f+%d tick %d map pill %d by p%d", f, g.tick(), n, p.owner))
    end
  end
  for i, p in ipairs(US) do
    local t = g.tank(p)
    if t then
      if t.dead and not job.dead[i] then job.deaths[i] = job.deaths[i] + 1 end
      if not t.dead then
        if not job.dead[i] and t.armour < job.arm[i] then
          job.dmg[i] = job.dmg[i] + (job.arm[i] - t.armour)
        end
        local d = dist_T(t)
        if d < job.dmin[i] then job.dmin[i] = d; job.dmin_f[i] = f end
      end
      job.dead[i] = t.dead
      job.arm[i] = t.armour
    end
  end
  -- S2 / S3: the enemy tank comes in once our first tank is near.
  local off, trig = cfg("BSAFE_FOE_OFF", "foe_off"), cfg("BSAFE_TRIG_R", "trig_r")
  if off and not foe_moved then
    local near = false
    for i, p in ipairs(US) do
      local t = g.tank(p)
      if t and not t.dead and dist_T(t) <= trig then near = true end
    end
    if near then
      foe_moved = true
      local x, y = Tp.x + off[1], Tp.y + off[2]
      g.set_boat(FOE, false)
      local ok, e = g.teleport(FOE, x, y, 64)
      g.set_speed(FOE, 0)
      foe_ok = (ok == true)
      g.log(string.format("BSAFE job 1 foe in f+%d tick %d at (%d,%d) off=(%d,%d) %s %s", f, g.tick(),
        x, y, off[1], off[2], tostring(ok), tostring(e or "")))
    end
  end
  if f % 250 == 0 then
    local a, b, c = g.tank(P0), g.tank(P1), g.tank(FOE)
    g.log(string.format("BSAFE f+%d p0=(%d,%d)a%d p1=(%d,%d)a%d foe=(%d,%d) %s", f,
      a.mx, a.my, a.armour, b.mx, b.my, b.armour, c.mx, c.my, pills_txt(g)))
  end
end

function on_tick(g, tick)
  frame = frame + 1
  if Tp == nil then
    local p = g.pill(1)
    if not p then return end
    Tp = { x = p.x, y = p.y }
  end
  if not spawned[P0] and frame >= 2 then
    spawned[P0] = true
    local u, err = g.spawn_bot{ slot = P0, name = "Alpha", brain = OUR_BRAIN, team = 2,
                                start = 1, init = g.init_tokens(tokens()) }
    if u == nil then g.log("BSAFE spawn_bot(p0) failed: " .. tostring(err)) end
    g.log("BSAFE scene " .. SC .. " tokens " .. tokens())
  end
  if not spawned[P1] and frame >= 4 then
    spawned[P1] = true
    local u, err = g.spawn_bot{ slot = P1, name = "Bravo", brain = OUR_BRAIN, team = 2,
                                start = 2, init = g.init_tokens(tokens()) }
    if u == nil then g.log("BSAFE spawn_bot(p1) failed: " .. tostring(err)) end
  end
  if not spawned[FOE] and frame >= 6 then
    spawned[FOE] = true
    local u, err = g.spawn_bot{ slot = FOE, name = "Owner", brain = FOE_BRAIN, team = 1, start = 3 }
    if u == nil then g.log("BSAFE spawn_bot(foe) failed: " .. tostring(err)) end
  end
  if frame <= 240 then
    g.set_team(P0, 2); g.set_team(P1, 2); g.set_team(FOE, 1)
    own_pills(g)
  end
  local t0, t1, tf = g.tank(P0), g.tank(P1), g.tank(FOE)
  if not t0 or not t1 or not tf then return end

  if not started then
    -- Our tanks onto the pad's grass, facing east; the ponds filled.
    if frame >= 60 and not t0.dead and not t1.dead then
      g.teleport(P0, 110, Tp.y - 2, 64); g.set_boat(P0, false); g.set_speed(P0, 0)
      g.teleport(P1, 110, Tp.y + 2, 64); g.set_boat(P1, false); g.set_speed(P1, 0)
      g.set_tile(106, Tp.y - 3, g.TERRAIN.grass)
      g.set_tile(106, Tp.y + 3, g.TERRAIN.grass)
      started = true
      job = { f0 = frame, tick0 = g.tick(), dmg = { 0, 0 }, deaths = { 0, 0 }, dead = { false, false },
              arm = { t0.armour, t1.armour }, dmin = { 1e9, 1e9 }, dmin_f = { -1, -1 } }
      g.log(string.format("BSAFE job 1 start f%d tick %d carrier=p0 scene=%s T=(%d,%d) pills=%d",
        frame, job.tick0, SC, Tp.x, Tp.y, npills))
      g.log("BSAFE pills " .. pills_txt(g))
    end
    return
  end

  watch(g)
  if tick >= GATE_TICKS - 300 and not said_end then
    said_end = true
    local f = frame - job.f0
    g.log(string.format("BSAFE job 1 end time f+%d tick %d", f, g.tick()))
    g.log(string.format("BSAFE result %s closest p0=%.1f@f+%d p1=%.1f@f+%d dmg p0=%d p1=%d deaths p0=%d p1=%d foe_moved=%s",
      SC, job.dmin[1], job.dmin_f[1], job.dmin[2], job.dmin_f[2], job.dmg[1], job.dmg[2],
      job.deaths[1], job.deaths[2], tostring(foe_moved)))
    g.log("BSAFE pills end " .. pills_txt(g))
    local off = cfg("BSAFE_FOE_OFF", "foe_off")
    local tp = g.pill(1)
    local t_ours = tp ~= nil and (tp.owner == P0 or tp.owner == P1)
    local ok = npills >= 1 and (off == nil or foe_ok)
      and (not cfg("BSAFE_T_OURS", "t_ours") or t_ours)
    verdict(ok, string.format("%s ran: closest %.1f/%.1f foe_in=%s T_ours=%s (brain lines: gate print2)",
      SC, job.dmin[1], job.dmin[2], tostring(foe_ok), tostring(t_ours)))
  end
end
