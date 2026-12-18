-- ex20_pdt_dodge_off -- C.BUILDER_OUT_DODGE (2026-12-11), knob OFF.
-- Re-sim every 5 ticks over 100 (the HELM tier rows and horizon), the old re-sim: cfg=BUILDER_OUT_DODGE=false, BUILDER_OUT_RESIM_EVERY=5.
-- 2026-12-17: also cfg=PLACE_NUDGE_SIM=false and BUILDER_SEND_GOAL_END_TRACK=false, so the old send
-- check runs here (the death at engine t=18078 of the HELM run before 91b9768f4).
-- The case: copy of panic_drop_tank_shell: an enemy tank's shells push our tank while the builder is out (the knockback case); 0 builder deaths, and it must stay 0.
-- DODGE VERDICT: both arenas: no builder death (a regression guard for the knockback case).
-- DODGE_RESULT logs the builder deaths and the first one's game tick.
-- The arena's own verdict below still runs and is logged; the dodge
-- verdict decides.
--
-- panic_drop_tank_shell -- the builder goes out under an enemy tank's
-- shell that lands on our tank the next tick (hvm1211 g06 bot3, brain tick
-- 4455/4457).
--
-- THE CASE. Our HELM tank (p0) is in a firefight with an enemy tank and
-- carries one pill. The offensive / panic build drops the pill beside the
-- tank (goal._place_forced). The certain-death check tested a tank's shell
-- against the builder r = 1 .. REWIND_MAX ticks before the blast, and had
-- him in the tank on errand tick 0. So a shell one tick from our tank at
-- the send was never tested on him: the send went, the shell landed on our
-- hull beside him and killed him. Fixed by C.BUILDER_CERTAIN_DEATH_OUT_AT_SEND
-- (701cde268) and the pill shot prediction twin (f0328b2a6).
-- At 627e2f187 one hole was left: p2's shell passed 118 wu from our tank's
-- c-sim track (hit radius 112), the real tank drove 11 wu off the track
-- into it, and the blast killed the builder. Fixed by
-- C.BUILDER_SEND_STEER_MARGIN_TANK (the steer margin on our own tank too).
--
-- WHAT IS REAL. The engine, the GoalHunter brain on p0, the builder,
-- shells and damage.
--
-- WHAT IS SCRIPTED. The enemy tank p2 runs tests/brains/ex5_shooter.lua:
-- it stands still 5 to 7 squares from p0 (P2_AT), faces it and fires every 14 game
-- ticks, so a shell of its is nearly always in the air. Only the shells
-- already in the air at the send can kill him: p2 has no shells while
-- p0's builder is out (its stocks are put back when he is home). So no
-- shot fired after the send (the enemy-tank next-shot case) is in this test.
--
-- Map: copy of bsv2_shield_e_angry.map (open grass 92..160).
--   p0 HELM (team 0) at (126,120), 30 armour, 15 shells, 18 trees, 1 pill.
--   p2 shooter (team 1), each trial on the next P2_AT square from p0.
--   p0 armour is put back to 30 when it drops under 15, so the fight lasts.
--   Trials: every TRIAL_T game ticks both tanks go back to their start
--   squares with fresh stocks and the one pill is put back in p0's tank.
--   A pill p0 has put down is moved to (155,155), out of the fight, once
--   the builder is home, so its shells do not join in.
--
-- Log lines: PDT lgm (builder state changes; on a send, the nearest shell
-- to our tank and its distance), PDT_LGM_DIED (killer), PDT_RESULT.
-- PASS: no builder died to p2's shells.
-- Must FAIL at 7f727bdcb and PASS at HEAD (knobs on).
--
-- GATE: ticks=40000 bots=0 ai=yesfull gametype=open

local TOKENS = "cfg=BUILDER_OUT_RESIM_HORIZON=100;cfg=BENCH_ROW_OVERRIDE=p0+1:bo_resim_iv=5;cfg=BUILDER_OUT_DODGE=false;cfg=BUILDER_OUT_RESIM_EVERY=5;cfg=PLACE_NUDGE_SIM=false;cfg=BUILDER_SEND_GOAL_END_TRACK=false"
local P0, P2 = 0, 2
local TANKS = {
  [P0] = { x = 126, y = 120, dir = 192, armour = 30, shells = 15, mines = 0, trees = 18 },
  [P2] = { x = 122, y = 120, dir = 64, armour = 40, shells = 40, mines = 0, trees = 0 },
}
local TEAM = { [P0] = 0, [P2] = 1 }
local frame, phase = 0, "setup"
local spawned = {}
local TRIAL_T = 802   -- 2 game ticks (1 frame) off the 20-tick fire cycle: each trial meets the shots at a new phase
-- The pill goes into p0's tank when a p2 shell flying at it is GIVE_D[k]
-- world units from it (k steps through the list, one per trial), so the
-- drop comes as that shell is about to land. The first GIVE_WAIT game
-- ticks of a trial p2 turns to face p0.
local GIVE_MAX_WU = 1200
-- p2's square, one per trial in turn (dx, dy from p0). The shell's flight
-- to the hull takes a different number of steps from each, so each trial
-- meets the brain's think at a new phase: on some the shell is one step
-- from the hull on a think.
local P2_AT = { { -7, 0 }, { -7, 1 }, { -6, -3 }, { -5, -5 }, { -7, -1 }, { -6, 3 },
                { -7, 2 }, { -6, -4 }, { -7, -2 }, { -5, 5 }, { -6, 4 }, { -4, -6 } }
local GIVE_WAIT = 80
local PILL_N = nil
local A = { give_at = nil, dry = false, trial = 0, next_trial = 0, lgm = nil, dead = 0, dead_p2 = 0, sends = 0, near = false, next_top = 0, gave = 0 }

function on_choose_start(g, p) return 1 end

local function spawn(g, p)
  spawned[p] = true
  local t = { slot = p, name = (p == P0) and "HELM" or "shooter", team = TEAM[p], start = 1 }
  if p == P2 then t.brain = "../tests/brains/ex5_shooter.lua"
  elseif TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  local u, err = g.spawn_bot(t)
  if u == nil then g.log("PDT spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
end

local function place(g, p)
  local s = TANKS[p]
  g.teleport(p, s.x, s.y, s.dir)
  g.set_boat(p, false); g.set_speed(p, 0)
end

local function give(g)
  if not PILL_N then
    local n, code = g.add_pill(140, 100, P0, 15)
    if not n then g.log("PDT add_pill refused: " .. tostring(code)); return end
    PILL_N = n
  end
  g.set_pill_owner(PILL_N, P0); g.set_pill_armour(PILL_N, 15)
  local ok, e = g.give_pill(P0, PILL_N)
  A.gave = A.gave + 1
  g.log(string.format("PDT give pill #%s to p0: %s %s", tostring(PILL_N), tostring(ok), tostring(e)))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= P0 or phase ~= "run" then return end
  A.dead = A.dead + 1
  if killer == P2 then A.dead_p2 = A.dead_p2 + 1 end
  local t = g.tank(P0)
  g.log(string.format("PDT_LGM_DIED t=%d at (%d,%d) killer=%s tank=(%s,%s)", g.tick(), mx, my, tostring(killer),
    tostring(t and t.mx), tostring(t and t.my)))
end

function on_tank_killed(g, victim, killer, cause)
  g.log(string.format("PDT_TANK_DIED t=%d p%d killer=%s cause=%s", g.tick(), victim, tostring(killer), tostring(cause)))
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
      g.log(string.format("PDT start t=%d ", tick))
    end
    return
  end
  local t0, t2 = g.tank(P0), g.tank(P2)
  if tick >= A.next_trial then
    A.next_trial = tick + TRIAL_T
    A.trial = A.trial + 1
    local o = P2_AT[(A.trial - 1) % #P2_AT + 1]
    TANKS[P2].x, TANKS[P2].y = TANKS[P0].x + o[1], TANKS[P0].y + o[2]
    place(g, P0); place(g, P2)
    g.set_stocks(P0, TANKS[P0]); g.set_stocks(P2, TANKS[P2])
    A.dry = false
    A.give_at = tick + GIVE_WAIT
    g.log(string.format("PDT trial %d t=%d", A.trial, tick))
  end
  if A.give_at and tick >= A.give_at and t0 and not t0.dead then
    for _, sh in ipairs(g.shells() or {}) do
      -- A p2 shell flying at p0 (heading within 12 brads of the bearing to
      -- it), not yet landed.
      local dx, dy = t0.wx - sh.wx, t0.wy - sh.wy
      local d = math.sqrt(dx * dx + dy * dy)
      local bear = math.atan2(dx, -dy) * 128 / math.pi
      local off = (sh.angle - bear) % 256
      if off > 128 then off = off - 256 end
      if d > 96 and d <= GIVE_MAX_WU and math.abs(off) < 12 then
        A.give_at = nil
        -- No new p2 shot from here: only the shells in the air now can
        -- reach the builder (the stocks come back at the next trial).
        g.set_stocks(P2, { shells = 0 }); A.dry = true
        g.log(string.format("PDT give t=%d shell %.0f from p0", tick, d))
        give(g)
        break
      end
    end
  end
  if tick >= A.next_top then
    A.next_top = tick + 100
    g.set_stocks(P2, { armour = 40 })
    if t2 and (t2.mx ~= TANKS[P2].x or t2.my ~= TANKS[P2].y) then place(g, P2) end
  end
  if t0 and not t0.dead and t0.armour < 15 then
    g.set_stocks(P0, { armour = 30 })
    g.log(string.format("PDT p0 armour %d -> 30 t=%d", t0.armour, tick))
  end
  local b = g.builder(P0)
  if b then
    local k = string.format("%s (%d,%d)", tostring(b.state), b.mx or -1, b.my or -1)
    if k ~= A.lgm then
      if b.state ~= "in_tank" and (A.lgm or ""):match("^in_tank") then
        A.sends = A.sends + 1
        local nd, na = nil, nil
        for _, sh in ipairs(g.shells() or {}) do
          if t0 then
            local d = math.sqrt((sh.wx - t0.wx) ^ 2 + (sh.wy - t0.wy) ^ 2)
            if not nd or d < nd then nd, na = d, sh.angle end
          end
        end
        g.log(string.format("PDT send t=%d nearest_shell=%s angle=%s", tick,
          nd and string.format("%.0f", nd) or "-", tostring(na)))
      end
      A.lgm = k
      g.log(string.format("PDT lgm t=%d %s job=%s tank=(%s,%s)", tick, k, tostring(b.job),
        tostring(t0 and t0.mx), tostring(t0 and t0.my)))
    end
    local pl = PILL_N and g.pill(PILL_N)
    if b.state == "in_tank" and pl and not pl.in_tank and pl.x ~= 155 then
      g.move_pill(PILL_N, 155, 155)
      g.log(string.format("PDT placed pill was at (%d,%d), moved off t=%d", pl.x, pl.y, tick))
    end
  end
  local near = false
  if t2 then
    for _, sh in ipairs(g.shells() or {}) do
      if math.abs(sh.wx - t2.wx) < 200 and math.abs(sh.wy - t2.wy) < 200 then near = true end
    end
  end
  if near and not A.near then
    g.log(string.format("PDT shot t=%d p0=(%s,%s) lgm=%s", tick, tostring(t0 and t0.mx), tostring(t0 and t0.my),
      tostring(A.lgm)))
  end
  A.near = near
end

VERDICT_CHECK = function(g)
  local s = string.format("lgm_dead=%d (p2 %d) sends=%d trials=%d", A.dead, A.dead_p2, A.sends, A.trial)
  if A.trial < 3 then return false, "too few trials; " .. s end
  g.log("PDT_RESULT " .. s)
  if A.dead_p2 > 0 then return false, "builder died to p2's shell; " .. s end
  return true, s
end

-- C.BUILDER_OUT_DODGE verdict (see the header).
local DODGE = { dead = 0, first = nil }
local dodge_on_lgm_died = on_lgm_died
function on_lgm_died(g, p, killer, mx, my, scripted)
  if p == 0 and not scripted then
    DODGE.dead = DODGE.dead + 1
    DODGE.first = DODGE.first or g.tick()
  end
  if dodge_on_lgm_died then return dodge_on_lgm_died(g, p, killer, mx, my, scripted) end
end
local dodge_verdict = VERDICT_CHECK
VERDICT_CHECK = function(g)
  local ok, why = true, ""
  if dodge_verdict then ok, why = dodge_verdict(g) end
  local s = string.format("DODGE_RESULT %s builder_deaths=%d first=%s arena=%s (%s)",
    GATE_NAME or "?", DODGE.dead, tostring(DODGE.first), tostring(ok), tostring(why))
  g.log(s)
  local want_dead = false
  if want_dead then
    if DODGE.dead == 0 then return false, "builder lived (the old re-sim was meant to lose him); " .. s end
    return true, s
  end
  if DODGE.dead > 0 then return false, "builder died; " .. s end
  return true, s
end
