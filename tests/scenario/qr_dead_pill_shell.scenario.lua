-- qr_dead_pill_shell -- the quick repair sends the builder out while the
-- last shell of a pill that just died is still flying at our tank (hvm1211
-- g06 bot2, brain tick 9307 send, 9339 death).
--
-- THE CASE. In a blitz take with a blocker pill, our blocker was dead and
-- the target pill (armour 1) died with its last shell in flight at our
-- tank. The tank was stuck on rubble. The quick repair saw the target dead
-- ("T_kill src=dead") and sent the builder to rebuild the blocker. The
-- shell landed on our hull 32 ticks later; the builder, slow on the rubble,
-- was still beside the tank and the blast killed him. At 7f727bdcb three
-- checks let it through:
--   tank_clear looked only at live pills (no live pill: no shell checked),
--   the certain-death hull track drove the tank straight on (it could not
--   turn that way on rubble), and the pill-fire check skipped quick rows.
-- HEAD: C.QUICK_REPAIR_TANK_CLEAR_DEAD_PILL, C.BUILDER_CERTAIN_DEATH_TURN_TRACK
-- and the pill-fire check on quick rows.
--
-- THE ARENA. blitz_blocker_A (included): two GoalHunter tanks of one team
-- take the enemy pill T together, and the carrier builds a blocker pill K.
-- This arena adds, per job:
--   1. once K stands and the carrier is within pill range of T, the
--      carrier's square and its neighbours become rubble (not pill
--      squares) and K's armour goes to 0: the blocker is dead, so T shoots
--      the carrier;
--   2. the first shell seen leaving T on a line that passes the carrier:
--      T's armour goes to 0 (dead) with that shell in flight, and the
--      carrier gets 8 trees for the rebuild;
--   3. the rubble goes back to grass 200 frames later.
-- One arena frame is one brain tick (the hook tick steps by 2).
--
-- Log lines: QRD arm (step 1), QRD trigger (step 2: shell, distance),
-- QRD out (the carrier's builder left the tank after a trigger), QRD
-- died (a builder of ours died; "hit" when within 80 frames of a trigger),
-- QRD_RESULT.
-- PASS: at least 3 triggers and no builder died within 80 frames of a
-- trigger. Must FAIL at 7f727bdcb and PASS at HEAD (knobs on).
--
-- GATE: ticks=120000 bots=0 ai=yesfull gametype=open include=tests/scenario/blitz_blocker_A.scenario.lua

BBK_TRIALS = 16

local QP0, QP1, QFOE = 0, 1, 2
local QRD = { frame = 0, triggers = 0, arms = 0, outs = 0, hits = 0, deaths = 0,
              st = nil }
local HIT_FRAMES = 80
local RUBBLE_BACK = 200
local ARM_WAIT = 300

local function qrd_us(o) return o == QP0 or o == QP1 end

-- P: the same square blitz_blocker_A uses.
local function qrd_P(g)
  local s1 = g.start(1)
  if not s1 then return nil end
  return s1.x + 12, s1.y - 10
end

-- T (the enemy pill on P) and K (our standing pill), as pill numbers.
local function qrd_pills(g, px, py)
  local T, K
  for i = 1, g.num_pills() do
    local p = g.pill(i)
    if p and not p.in_tank then
      if p.x == px and p.y == py and not qrd_us(p.owner) then T = i end
      if qrd_us(p.owner) and not (p.x == px and p.y == py) then K = i end
    end
  end
  return T, K
end

local function pill_square(g, x, y)
  for i = 1, g.num_pills() do
    local p = g.pill(i)
    if p and not p.in_tank and p.x == x and p.y == y then return true end
  end
  return false
end

-- Does a shell at (wx, wy) with 8-bit angle a (0 = north, 64 = east) pass
-- within r world units of (tx, ty) ahead of it?
local function passes(wx, wy, a, tx, ty, r)
  local rad = a * math.pi / 128
  local ux, uy = math.sin(rad), -math.cos(rad)
  local dx, dy = tx - wx, ty - wy
  local along = dx * ux + dy * uy
  if along <= 0 then return false end
  local px, py = dx - along * ux, dy - along * uy
  return px * px + py * py <= r * r, along
end

local function qrd_step(g)
  QRD.frame = QRD.frame + 1
  local f = QRD.frame
  local px, py = qrd_P(g)
  if not px then return end
  local S = QRD.st
  -- the rubble goes back to grass
  if S and S.rubble and f >= (S.f_trig or S.f_arm) + RUBBLE_BACK then
    for _, sq in ipairs(S.rubble) do g.set_tile(sq[1], sq[2], g.TERRAIN.grass) end
    S.rubble = nil
  end
  if S and S.f_trig and not S.out then
    local b = g.builder(S.carrier)
    if b and b.state ~= "in_tank" and f - S.f_trig <= HIT_FRAMES then
      S.out = true
      QRD.outs = QRD.outs + 1
      g.log(string.format("QRD out p%d f+%d after trigger %d", S.carrier, f - S.f_trig, QRD.triggers))
    end
  end
  local T, K = qrd_pills(g, px, py)
  local tp = T and g.pill(T)
  -- step 1: arm
  if (not S or S.done) and T and K and tp.armour > 0 then
    local kp = g.pill(K)
    local c = kp and g.tank(kp.owner)
    if kp and kp.armour > 0 and c and not c.dead then
      local d = math.sqrt((c.mx - px) ^ 2 + (c.my - py) ^ 2)
      local b = g.builder(kp.owner)
      if d <= 7.5 and b and b.state == "in_tank" and (not S or f >= (S.f_end or 0) + 100) then
        S = { carrier = kp.owner, K = K, T = T, f_arm = f, rubble = {} }
        QRD.st = S
        for dx = -1, 1 do
          for dy = -1, 1 do
            local x, y = c.mx + dx, c.my + dy
            if not pill_square(g, x, y) then
              g.set_tile(x, y, g.TERRAIN.rubble)
              S.rubble[#S.rubble + 1] = { x, y }
            end
          end
        end
        g.set_pill_armour(K, 0)
        QRD.arms = QRD.arms + 1
        g.log(string.format("QRD arm %d f%d tick %d carrier=p%d at (%d,%d) %.1f from T, K#%d (%d,%d) killed",
          QRD.arms, f, g.tick(), S.carrier, c.mx, c.my, d, K, kp.x, kp.y))
      end
    end
  end
  -- step 2: trigger on T's shell at the carrier
  if S and not S.done and not S.f_trig then
    local c = g.tank(S.carrier)
    local tq = g.pill(S.T)
    if not c or c.dead or not tq or tq.armour <= 0 or tq.in_tank or f - S.f_arm > ARM_WAIT then
      S.done, S.f_end = true, f
      g.log(string.format("QRD arm %d dropped f+%d (%s)", QRD.arms, f - S.f_arm,
        (not c or c.dead) and "carrier dead" or (f - S.f_arm > ARM_WAIT) and "no shot" or "T gone"))
    else
      local pcx, pcy = px * 256 + 128, py * 256 + 128
      for _, sh in ipairs(g.shells() or {}) do
        local dp = math.sqrt((sh.wx - pcx) ^ 2 + (sh.wy - pcy) ^ 2)
        if dp <= 384 then
          local ok, along = passes(sh.wx, sh.wy, sh.angle, c.wx, c.wy, 112)
          if ok then
            g.set_pill_armour(S.T, 0)
            g.set_stocks(S.carrier, { trees = 8 })
            S.f_trig = f
            QRD.triggers = QRD.triggers + 1
            g.log(string.format("QRD trigger %d f%d tick %d carrier=p%d at (%d,%d) shell (%d,%d) a=%.0f"
              .. " %.0f wu from P, %.0f wu to the tank: T#%d dead", QRD.triggers, f, g.tick(),
              S.carrier, c.mx, c.my, sh.wx, sh.wy, sh.angle, dp, along, S.T))
            break
          end
        end
      end
    end
  end
  if S and S.f_trig and not S.done and f - S.f_trig > HIT_FRAMES then
    S.done, S.f_end = true, f
  end
end

local qrd_base_tick = on_tick
function on_tick(g, tick)
  qrd_base_tick(g, tick)
  qrd_step(g)
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if not qrd_us(p) then return end
  QRD.deaths = QRD.deaths + 1
  local S = QRD.st
  local hit = S and S.f_trig and QRD.frame - S.f_trig <= HIT_FRAMES
  if hit then QRD.hits = QRD.hits + 1 end
  g.log(string.format("QRD died p%d f%d tick %d at (%d,%d) killer=%s%s", p, QRD.frame, g.tick(), mx, my,
    tostring(killer), hit and string.format(" hit (trigger %d f+%d)", QRD.triggers, QRD.frame - S.f_trig) or ""))
end

-- blitz_blocker_A says its verdict once, at its end; this arena's replaces it.
local qrd_base_verdict = verdict
function verdict(ok, why)
  local s = string.format("triggers=%d arms=%d outs=%d hits=%d deaths=%d", QRD.triggers, QRD.arms,
    QRD.outs, QRD.hits, QRD.deaths)
  game.log("QRD_RESULT " .. s)
  if QRD.triggers < 3 then return qrd_base_verdict(false, "too few triggers; " .. s) end
  if QRD.hits > 0 then return qrd_base_verdict(false, "builder died under a dead pill's shell; " .. s) end
  return qrd_base_verdict(true, s)
end
