-- GATE: ticks=12000 bots=0 ai=yesfull gametype=open
--
-- shieldprice_a_off -- REFUEL_SHIELDED_PRICE: a full base under ONE calm pill(s) (HELM with REFUEL_SHIELDED_PRICE off).
--
-- Case: debug session 20261212_113145_1_g13_oil_helmloss_part7, bot 0 (HELM),
-- brain ticks ~29,850-30,000. Base #3 had 48 shells, but one calm enemy pill
-- 7.1 squares away covered the whole base. Its REFUEL_P1 price was ~9,300-10,500
-- (danger 7368), so the tank never used it, though a wall could stop the pill.
--
-- Map: tests/scenario/maps/shieldprice_a_off.map (a copy of bsv2_shield_a_corner.map):
-- open grass 92..160, our FULL base at (102,131), spawn pond (112,134).
-- The script adds a SAFE base at (140,131), far east, with 20 shells, the pill(s),
-- a forest patch off the pill lines, and the tank's stocks: 40 armour,
-- 2 shells, 6 trees, 0 mines, builder in the tank.
--   FULL base (102,131): 90/90/90, re-asserted every 3 s.
--   SAFE base (140,131): armour 90, shells 20, no pill near, never refilled
--   by the script. FULL is 10 squares from the spawn, SAFE 28.
--   Pill 1 (102,125): neutral, 15 armour, calm, 6 squares north of FULL.
--   Pill 2 (96,131) (arena b only): neutral, calm, 6 squares west of FULL.
-- Neither pill reaches the SAFE base or the spawn.
--
-- Counted: which base the tank first drank shells at ("safe" / "full"),
-- and walls the builder built while the tank was within 3 squares of FULL.
--
-- PASS (bug):
--   bug: the first drink is at SAFE: the tank drives past the full base
--        (priced as unwalled) to the far one.
--   fix: the first drink is at FULL and a wall went up near FULL first.
--   old: the first drink is at SAFE and no wall went up near FULL
--        (2 open pills: the old price, no wall trip).
--
-- Clock: game.tick() counts 100 a second (engine ticks).

-- REFUEL_SINGLE_PILL_FREE (cc4afc55f, 2026-12-15) also prices this one-pill
-- base low, so it is off here too (2026-12-18): with it on, the tank drank at
-- FULL with REFUEL_SHIELDED_PRICE off and the control no longer showed the bug.
local TOKENS = "cfg=REFUEL_SHIELDED_PRICE=false;cfg=REFUEL_SINGLE_PILL_FREE=false"
local WANT   = "bug"          -- "bug", "fix" or "old"
local p0 = 0
local FULL = { 102, 131 }
local NEAR = { 140, 131 }   -- the SAFE base
local PILLS = { { 102, 125 } }
local FORESTS = { { 104, 133 }, { 105, 133 }, { 106, 133 }, { 104, 134 }, { 105, 134 }, { 106, 134 }, { 104, 135 }, { 105, 135 } }
local SPAWN = { 112, 134 }
local ARMOUR0, SHELLS0, TREES0 = 40, 2, 6

local A = { stocked = false, filled = false, next_stock = 300, flip = 0,
            near_n = nil, full_n = nil, drank_at = nil, drank_t = nil, last_sh = nil,
            walls_full = 0, first_wall_t = nil, lgm_dead = 0, tank_dead = 0,
            came_full = nil }

local function near_sq(t, c, r) return t and math.abs(t.mx - c[1]) <= r and math.abs(t.my - c[2]) <= r end

function on_setup(g)
  for i = 1, g.num_bases() do
    local b = g.base(i)
    if b then
      g.set_base_owner(i, p0)
      g.set_base_stock(i, 90, 90, 90)
      A.full_n = i
    end
  end
  local nb, code = g.add_base(NEAR[1], NEAR[2], p0, 90, 20, 0)
  if not nb then g.log("SHIELDPRICE_ARENA add_base refused: " .. tostring(code)) end
  A.near_n = nb
  for i, p in ipairs(PILLS) do
    local n, c = g.add_pill(p[1], p[2], game.NEUTRAL, 15)
    g.log(string.format("SHIELDPRICE_ARENA pill%d=#%s (%d,%d) %s", i, tostring(n), p[1], p[2], tostring(c or "")))
  end
  for _, f in ipairs(FORESTS) do g.set_tile(f[1], f[2], g.TERRAIN.forest) end
  local t = { slot = p0, name = "HELM", team = 0 }
  if TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  g.spawn_bot(t)
  g.log(string.format("SHIELDPRICE_ARENA %s full#%s=(%d,%d) safe#%s=(%d,%d) pills=%d want=%s tokens=%s",
    GATE_NAME or "?", tostring(A.full_n), FULL[1], FULL[2], tostring(nb), NEAR[1], NEAR[2], #PILLS, WANT, TOKENS))
end

function on_built(g, p, action, x, y, scripted)
  if p ~= p0 or scripted then return end
  local t = g.tank(p0)
  if action == "building" and near_sq(t, FULL, 3) then
    A.walls_full = A.walls_full + 1
    if not A.first_wall_t then A.first_wall_t = g.tick() end
  end
  g.log(string.format("SHIELDPRICE_BUILT t=%d %s (%d,%d) tank=(%s,%s) sh=%s trees=%s",
    g.tick(), action, x, y, tostring(t and t.mx), tostring(t and t.my),
    tostring(t and t.shells), tostring(t and t.trees)))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= p0 then return end
  A.lgm_dead = A.lgm_dead + 1
  g.log(string.format("SHIELDPRICE_LGM_DIED t=%d at (%d,%d) killer=%s", g.tick(), mx, my, tostring(killer)))
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim ~= p0 then return end
  A.tank_dead = A.tank_dead + 1
  g.log(string.format("SHIELDPRICE_TANK_DIED t=%d cause=%s", g.tick(), tostring(cause)))
end

function on_tick(g, tick)
  local t = g.tank(p0)
  if not A.stocked and t and not t.dead then
    A.stocked = true
    g.set_stocks(p0, { armour = ARMOUR0, shells = SHELLS0, trees = TREES0, mines = 0 })
    g.log(string.format("SHIELDPRICE_ARENA stocked t=%d armour=%d shells=%d trees=%d", tick, ARMOUR0, SHELLS0, TREES0))
    return
  end
  if not A.filled and t and not t.boat and (t.mx ~= SPAWN[1] or t.my ~= SPAWN[2]) then
    A.filled = true
    g.set_tile(SPAWN[1], SPAWN[2], g.TERRAIN.grass)
  end
  if tick >= A.next_stock and A.full_n then
    A.next_stock = tick + 300
    A.flip = 1 - A.flip
    g.set_base_stock(A.full_n, 90, 90, 90 - A.flip)
  end
  if not (A.stocked and t) or t.dead then return end
  if not A.came_full and near_sq(t, FULL, 1) then
    A.came_full = tick
    g.log(string.format("SHIELDPRICE_ARENA at_full t=%d sh=%d", tick, t.shells))
  end
  if A.last_sh and t.shells > A.last_sh and not A.drank_at then
    if t.mx == NEAR[1] and t.my == NEAR[2] then A.drank_at = "safe"
    elseif t.mx == FULL[1] and t.my == FULL[2] then A.drank_at = "full" end
    if A.drank_at then
      A.drank_t = tick
      g.log(string.format("SHIELDPRICE_DRANK t=%d at=%s sh=%d->%d walls_full=%d", tick, A.drank_at, A.last_sh, t.shells, A.walls_full))
    end
  end
  A.last_sh = t.shells
  if tick % 500 == 0 then
    local b = g.builder(p0)
    g.log(string.format("SHIELDPRICE_STATE t=%d tank=(%d,%d) arm=%d sh=%d trees=%d lgm=%s",
      tick, t.mx, t.my, t.armour, t.shells, t.trees, tostring(b and b.state)))
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("drank=%s@%s walls_full=%d first_wall=%s at_full=%s lgm_dead=%d tank_dead=%d",
    tostring(A.drank_at), tostring(A.drank_t), A.walls_full, tostring(A.first_wall_t),
    tostring(A.came_full), A.lgm_dead, A.tank_dead)
  g.log("SHIELDPRICE_RESULT " .. s)
  if A.drank_at == nil then return false, "the tank drank at neither base; " .. s end
  if WANT == "fix" then
    if A.drank_at ~= "full" then return false, "first drink not at the full base; " .. s end
    if A.walls_full < 1 then return false, "no wall built near the full base; " .. s end
    if A.lgm_dead > 0 then return false, "builder died; " .. s end
    return true, s
  end
  if A.drank_at ~= "safe" then return false, "first drink not at the safe base; " .. s end
  if WANT == "old" and A.first_wall_t and A.first_wall_t < A.drank_t then
    return false, "a wall went up near the full base before the drink; " .. s end
  return true, s
end
