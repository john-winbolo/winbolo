-- ex5_firefight_build_demo -- the g06 bot3 brain t4457 death, enemy-tank
-- next-shot form (expected fail). Our HELM tank (p0) is in a firefight with an
-- enemy tank and carries one pill. The offensive / panic build drops the
-- pill beside the tank (goal._place_forced, exempt from the pill-fire
-- check). Certain death refuses the send while an enemy shell is in the
-- air, then lets it go on the tick before that shell lands on our tank, and
-- the blast kills the builder.
--
-- Map: copy of bsv2_shield_e_angry.map (open grass 92..160).
--   p0 HELM (team 0) at (126,120), 30 armour, 15 shells, 18 trees, 1 pill.
--   p2 enemy (team 1) at (122,120), 4 squares W, runs
--     tests/brains/ex5_shooter.lua: stands still, faces the
--     nearest enemy tank and fires every 10 frames (20 game ticks, the g06
--     p0 rate). Armour and shells topped every second.
--   p0 armour is put back to 30 when it drops under 15, so the fight lasts.
--   Trials: every TRIAL_T game ticks both tanks go back to their start
--   squares with fresh stocks and the one pill is put back in p0's tank.
--   A pill p0 has put down is moved to (155,155), out of the fight, once
--   the builder is home, so its shells do not join in.
--
-- Log lines: EX5 lgm (builder state changes), EX5_LGM_DIED (killer),
-- EX5 shot (new p2 shell), EX5_RESULT.
-- PASS (WANT "hold"): no builder died to p2's shells.
--
-- GATE: ticks=24000 bots=0 ai=yesfull gametype=open expect=fail the enemy tank fires again after the send (its next shot); no check models a shot not yet fired, and the tank-fire numbers await approval
-- GATE: print2=ENGINE_DUMP\st=

local WANT = EX5_WANT or "hold"
local TOKENS = EX5_TOKENS or ""
local P0, P2 = 0, 2
local TANKS = {
  [P0] = { x = 126, y = 120, dir = 192, armour = 30, shells = 15, mines = 0, trees = 18 },
  [P2] = { x = 122, y = 120, dir = 64, armour = 40, shells = 40, mines = 0, trees = 0 },
}
local TEAM = { [P0] = 0, [P2] = 1 }
local frame, phase = 0, "setup"
local spawned = {}
local TRIAL_T = 802   -- 2 game ticks (1 frame) off the 20-tick fire cycle: each trial meets the shots at a new phase
local PILL_N = nil
local A = { trial = 0, next_trial = 0, lgm = nil, dead = 0, dead_p2 = 0, sends = 0, near = false, next_top = 0, gave = 0 }

function on_choose_start(g, p) return 1 end

local function spawn(g, p)
  spawned[p] = true
  local t = { slot = p, name = (p == P0) and "HELM" or "shooter", team = TEAM[p], start = 1 }
  if p == P2 then t.brain = "../tests/brains/ex5_shooter.lua"
  elseif TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  local u, err = g.spawn_bot(t)
  if u == nil then g.log("EX5 spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
end

local function place(g, p)
  local s = TANKS[p]
  g.teleport(p, s.x, s.y, s.dir)
  g.set_boat(p, false); g.set_speed(p, 0)
end

local function give(g)
  if not PILL_N then
    local n, code = g.add_pill(140, 100, P0, 15)
    if not n then g.log("EX5 add_pill refused: " .. tostring(code)); return end
    PILL_N = n
  end
  g.set_pill_owner(PILL_N, P0); g.set_pill_armour(PILL_N, 15)
  local ok, e = g.give_pill(P0, PILL_N)
  A.gave = A.gave + 1
  g.log(string.format("EX5 give pill #%s to p0: %s %s", tostring(PILL_N), tostring(ok), tostring(e)))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= P0 or phase ~= "run" then return end
  A.dead = A.dead + 1
  if killer == P2 then A.dead_p2 = A.dead_p2 + 1 end
  local t = g.tank(P0)
  g.log(string.format("EX5_LGM_DIED t=%d at (%d,%d) killer=%s tank=(%s,%s)", g.tick(), mx, my, tostring(killer),
    tostring(t and t.mx), tostring(t and t.my)))
end

function on_tank_killed(g, victim, killer, cause)
  g.log(string.format("EX5_TANK_DIED t=%d p%d killer=%s cause=%s", g.tick(), victim, tostring(killer), tostring(cause)))
end

function on_tick(g, tick)
  frame = frame + 1
  if not spawned[P2] and frame >= 4 then spawn(g, P2) end
  if not spawned[P0] and frame >= 8 then spawn(g, P0) end
  if frame <= 400 then
    for p, _ in pairs(TEAM) do if spawned[p] and g.tank(p) then g.set_team(p, TEAM[p]) end end
  end
  if not (g.tank(P0) and g.tank(P2)) then return end
  if phase == "setup" then
    if frame == 70 or frame == 140 then place(g, P0); place(g, P2) end
    if frame == 140 then
      g.set_stocks(P0, TANKS[P0]); g.set_stocks(P2, TANKS[P2])
      for i = 1, g.num_bases() do if g.base(i) then g.set_base_owner(i, P0) end end
      phase = "run"
      A.next_trial = tick
      g.log(string.format("EX5 start t=%d want=%s", tick, WANT))
    end
    return
  end
  local t0, t2 = g.tank(P0), g.tank(P2)
  if tick >= A.next_trial then
    A.next_trial = tick + TRIAL_T
    A.trial = A.trial + 1
    place(g, P0); place(g, P2)
    g.set_stocks(P0, TANKS[P0]); g.set_stocks(P2, TANKS[P2])
    give(g)
    g.log(string.format("EX5 trial %d t=%d", A.trial, tick))
  end
  if tick >= A.next_top then
    A.next_top = tick + 100
    g.set_stocks(P2, { armour = 40, shells = 40 })
    if t2 and (t2.mx ~= TANKS[P2].x or t2.my ~= TANKS[P2].y) then place(g, P2) end
  end
  if t0 and not t0.dead and t0.armour < 15 then
    g.set_stocks(P0, { armour = 30 })
    g.log(string.format("EX5 p0 armour %d -> 30 t=%d", t0.armour, tick))
  end
  local b = g.builder(P0)
  if b then
    local k = string.format("%s (%d,%d)", tostring(b.state), b.mx or -1, b.my or -1)
    if k ~= A.lgm then
      if b.state ~= "in_tank" and (A.lgm or ""):match("^in_tank") then A.sends = A.sends + 1 end
      A.lgm = k
      g.log(string.format("EX5 lgm t=%d %s job=%s tank=(%s,%s)", tick, k, tostring(b.job),
        tostring(t0 and t0.mx), tostring(t0 and t0.my)))
    end
    local pl = PILL_N and g.pill(PILL_N)
    if b.state == "in_tank" and pl and not pl.in_tank and pl.x ~= 155 then
      g.move_pill(PILL_N, 155, 155)
      g.log(string.format("EX5 placed pill was at (%d,%d), moved off t=%d", pl.x, pl.y, tick))
    end
  end
  local near = false
  if t2 then
    for _, sh in ipairs(g.shells() or {}) do
      if math.abs(sh.wx - t2.wx) < 200 and math.abs(sh.wy - t2.wy) < 200 then near = true end
    end
  end
  if near and not A.near then
    g.log(string.format("EX5 shot t=%d p0=(%s,%s) lgm=%s", tick, tostring(t0 and t0.mx), tostring(t0 and t0.my),
      tostring(A.lgm)))
  end
  A.near = near
end

VERDICT_CHECK = function(g)
  local s = string.format("lgm_dead=%d (p2 %d) sends=%d trials=%d", A.dead, A.dead_p2, A.sends, A.trial)
  g.log("EX5_RESULT " .. s)
  if WANT == "hold" and A.dead_p2 > 0 then return false, "builder died to p2's shell; " .. s end
  return true, s
end
