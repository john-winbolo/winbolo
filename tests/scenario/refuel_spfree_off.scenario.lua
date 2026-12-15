-- refuel_spfree_off -- REFUEL_SINGLE_PILL_FREE false for p0 (the BEFORE run).
-- REFIT pair refuel_spfree_off / refuel_spfree_on (2026-12-15):
--   Andrew (Dec 14): one pill at our own base, with a blocker possible, is
--   free. REFUEL_SINGLE_PILL_FREE (goals.lua M.refuel_single_pill_free):
--   when exactly one enemy or neutral pill reaches an own base, and either
--   (a) our builder is in the tank with trees, the pill is calm, and the
--       shield arm has a wall plan for it, or
--   (b) a wall already blocks the pill's line,
--   the refuel price drops that pill's danger, the x REFUEL_DANGER_PENALTY
--   and the danger reject. Case (a) adds the wall trip cost; (b) adds none.
--
-- THE CASE IS STAGED (no game replay). Map:
-- tests/scenario/maps/refuel_spfree_off.map (a copy of bsv2_shield_a_corner.map,
-- the other map of the pair is the same file): open grass 92..160, our base
-- NEAR at (102,131), the spawn pond at (112,134).
-- The script sets:
--   NEAR base (102,131): ours, 90/90/90, put back every 3 s.
--   FAR base  (140,131): ours (added), 90/90/90, no pill near. It is never
--     put back by the script. NEAR is 10 squares from the spawn, FAR 28.
--   Pill (102,125): neutral, armour 15, calm, 6 squares north of NEAR. It
--     reaches NEAR only, not FAR and not the spawn. Its line to NEAR is open.
--   A forest patch at (104..106,133..135), off the pill's line.
--   p0 (HELM): armour 20, 0 shells (under SHELLS_LOW 19, so it refuels), 6
--     trees, 0 mines, builder in the tank. Armour 20 = the
--     REFUEL_TW_SPF_MIN_ARMOUR floor (Andrew, Dec 15 2026: single pill free
--     only for tanks with 20 armour or more); under it the rule is off.
-- Both runs pin REFUEL_SHIELDED_PRICE false and REFUEL_TRAVEL_WEIGHT 1.0, so
-- only the free-pill knob differs. (With REFUEL_SHIELDED_PRICE on, NEAR is
-- already a wall trip: see shieldprice_a_off / _on.)
--
-- Counted: the base where p0's armour or shells first go up ("near" /
-- "far"), and
-- the walls the builder built while p0 was within 3 squares of NEAR.
--
-- PASS (the script verdict):
--   bug (refuel_spfree_off): the first drink is at FAR. p0 drives
--        past the one-pill base to the clean far base.
--   fix (refuel_spfree_on): single_pill_free is logged (the print2 gate),
--        the first drink is at NEAR, and neither p0 nor its builder
--        died. A wall before the drink is NOT required: the shield's
--        first_fire gate waits for the calm pill to fire before it walls,
--        so p0 may drink at NEAR first (Andrew, Dec 15 2026).
-- This BEFORE run shows the bad pick: PASS here = the bug.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=12000 bots=0 ai=yesfull gametype=open
-- GATE: print2_not=single_pill_free\{#
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only refuel_spfree_off --run-skipped

local TOKENS = "cfg=REFUEL_SHIELDED_PRICE=false;cfg=REFUEL_TRAVEL_WEIGHT=1.0;cfg=REFUEL_SINGLE_PILL_FREE=false"
local WANT   = "bug"          -- "bug" or "fix"
local TAG    = "SPFREE"
local p0 = 0
local NEAR = { 102, 131 }
local FAR  = { 140, 131 }
local PILL = { 102, 125 }
local FORESTS = { { 104, 133 }, { 105, 133 }, { 106, 133 }, { 104, 134 }, { 105, 134 }, { 106, 134 }, { 104, 135 }, { 105, 135 } }
local SPAWN = { 112, 134 }
local ARMOUR0, SHELLS0, TREES0 = 20, 0, 6

local A = { stocked = false, filled = false, next_stock = 300, flip = 0,
            near_n = nil, far_n = nil, drank_at = nil, drank_t = nil, last_arm = nil, last_sh = nil,
            walls_near = 0, first_wall_t = nil, lgm_dead = 0, tank_dead = 0,
            came_near = nil }

local function near_sq(t, c, r) return t and math.abs(t.mx - c[1]) <= r and math.abs(t.my - c[2]) <= r end

function on_setup(g)
  for i = 1, g.num_bases() do
    local b = g.base(i)
    if b then
      g.set_base_owner(i, p0)
      g.set_base_stock(i, 90, 90, 90)
      A.near_n = i
    end
  end
  local nb, code = g.add_base(FAR[1], FAR[2], p0, 90, 90, 90)
  if not nb then g.log(TAG .. "_ARENA add_base refused: " .. tostring(code)) end
  A.far_n = nb
  local n, c = g.add_pill(PILL[1], PILL[2], game.NEUTRAL, 15)
  g.log(string.format("%s_ARENA pill=#%s (%d,%d) %s", TAG, tostring(n), PILL[1], PILL[2], tostring(c or "")))
  for _, f in ipairs(FORESTS) do g.set_tile(f[1], f[2], g.TERRAIN.forest) end
  g.spawn_bot({ slot = p0, name = "HELM", team = 0, init = g.init_tokens(TOKENS) })
  g.log(string.format("%s_ARENA %s near#%s=(%d,%d) far#%s=(%d,%d) want=%s tokens=%s",
    TAG, GATE_NAME or "?", tostring(A.near_n), NEAR[1], NEAR[2], tostring(nb), FAR[1], FAR[2], WANT, TOKENS))
end

function on_built(g, p, action, x, y, scripted)
  if p ~= p0 or scripted then return end
  local t = g.tank(p0)
  if action == "building" and near_sq(t, NEAR, 3) then
    A.walls_near = A.walls_near + 1
    if not A.first_wall_t then A.first_wall_t = g.tick() end
  end
  g.log(string.format("%s_BUILT t=%d %s (%d,%d) tank=(%s,%s) arm=%s trees=%s", TAG,
    g.tick(), action, x, y, tostring(t and t.mx), tostring(t and t.my),
    tostring(t and t.armour), tostring(t and t.trees)))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= p0 then return end
  A.lgm_dead = A.lgm_dead + 1
  g.log(string.format("%s_LGM_DIED t=%d at (%d,%d) killer=%s", TAG, g.tick(), mx, my, tostring(killer)))
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim ~= p0 then return end
  A.tank_dead = A.tank_dead + 1
  g.log(string.format("%s_TANK_DIED t=%d cause=%s", TAG, g.tick(), tostring(cause)))
end

function on_tick(g, tick)
  local t = g.tank(p0)
  if not A.stocked and t and not t.dead then
    A.stocked = true
    g.set_stocks(p0, { armour = ARMOUR0, shells = SHELLS0, trees = TREES0, mines = 0 })
    g.log(string.format("%s_ARENA stocked t=%d armour=%d shells=%d trees=%d", TAG, tick, ARMOUR0, SHELLS0, TREES0))
    return
  end
  if not A.filled and t and not t.boat and (t.mx ~= SPAWN[1] or t.my ~= SPAWN[2]) then
    A.filled = true
    g.set_tile(SPAWN[1], SPAWN[2], g.TERRAIN.grass)
  end
  if tick >= A.next_stock and A.near_n then
    A.next_stock = tick + 300
    A.flip = 1 - A.flip
    g.set_base_stock(A.near_n, 90, 90, 90 - A.flip)
  end
  if not (A.stocked and t) or t.dead then return end
  if not A.came_near and near_sq(t, NEAR, 1) then
    A.came_near = tick
    g.log(string.format("%s_ARENA at_near t=%d arm=%d", TAG, tick, t.armour))
  end
  if A.last_arm and (t.armour > A.last_arm or t.shells > A.last_sh) and not A.drank_at then
    if t.mx == FAR[1] and t.my == FAR[2] then A.drank_at = "far"
    elseif t.mx == NEAR[1] and t.my == NEAR[2] then A.drank_at = "near" end
    if A.drank_at then
      A.drank_t = tick
      g.log(string.format("%s_DRANK t=%d at=%s arm=%d->%d sh=%d->%d walls_near=%d", TAG, tick, A.drank_at,
        A.last_arm, t.armour, A.last_sh, t.shells, A.walls_near))
    end
  end
  A.last_arm = t.armour
  A.last_sh = t.shells
  if tick % 500 == 0 then
    local b = g.builder(p0)
    g.log(string.format("%s_STATE t=%d tank=(%d,%d) arm=%d sh=%d trees=%d lgm=%s", TAG,
      tick, t.mx, t.my, t.armour, t.shells, t.trees, tostring(b and b.state)))
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("drank=%s@%s walls_near=%d first_wall=%s at_near=%s lgm_dead=%d tank_dead=%d",
    tostring(A.drank_at), tostring(A.drank_t), A.walls_near, tostring(A.first_wall_t),
    tostring(A.came_near), A.lgm_dead, A.tank_dead)
  g.log(TAG .. "_RESULT " .. s)
  if A.drank_at == nil then return false, "no armour drink at either base; " .. s end
  if WANT == "fix" then
    if A.drank_at ~= "near" then return false, "first drink not at the near base; " .. s end
    if A.lgm_dead > 0 then return false, "builder died; " .. s end
    if A.tank_dead > 0 then return false, "tank died; " .. s end
    return true, s
  end
  if A.drank_at ~= "far" then return false, "first drink not at the far base; " .. s end
  return true, s
end
