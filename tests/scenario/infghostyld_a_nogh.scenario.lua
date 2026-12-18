-- GATE: ticks=8000 bots=0 ai=yesfull gametype=open
--
-- infghostyld_a_nogh -- INF_GHOST_YIELD: an enemy pill placed on the old tile ends the ghost (reference: HELM with INF_GHOST_STAMP off).
--
-- Problem (Andrew, 2026-12-12): INF_GHOST_STAMP keeps a fading ghost stamp
-- of our picked-up pill at the tile it left. "A pill gets placed where the
-- local dead pill was and the bot has to respect it and not just build
-- behind it." With the ghost still stamping, the enemy pill's ground reads
-- as ours, the front line stays where the ghost holds it, and the place
-- scan can put our carried pill inside the enemy pill's fire range.
--
-- Map: tests/scenario/maps/infghostyld_a_nogh.map (a copy of infghost_a_on.map): open
-- grass. Ours (seat 0, solo): front row pills, back pair, bases with no
-- shells. Enemy (seat 3, no bot): a pill row 8 squares north and a base.
-- The script gives the tank 40 armour, 40 trees, no shells, no mines (no
-- shells, so it does not go to attack before the pickup); from the pickup
-- until the killed pill is put down it keeps armour and shells full (40),
-- so no refuel trip comes first. With full shells HELM would go to take
-- the new enemy pill, and that take plan puts our pill beside it; so the
-- arena turns pill takes off (noblitz, and CARRY_APPROACH_MIN_ARMOUR_ONE /
-- _MANY = 99: the live attack_pill pool rejects every take while we carry
-- a pill), so only the place scan puts the pill down. (Until 2026-12-18
-- this was ATTACK_PILL_BASE_COST = 1e30, which the live pool-6 cost never
-- reads; in allbot1217 the bot took the enemy pill and dropped our pill
-- 2.2 tiles from it as the take's weapon.) The script also puts a spare
-- own pill into the tank, and at engine tick 600 kills our middle front
-- pill (armour 0). The bot picks it up (builder pickup of a dead own
-- pill). In the pickup callback itself (same tick) the script adds an ENEMY pill
-- (seat 3, armour 15) on the exact tile our pill left.
--
-- Counted: where the killed pill is put down, its Euclidean distance to the
-- new enemy pill, and whether that is inside the enemy pill's fire range
-- (PILL_FIRE_RANGE 8 tiles, PILLBOX_RANGE 2048 / 256; inclusive).
--
-- PASS:
--   bug: the killed pill is put down inside the new enemy pill's fire range.
--   fix: the killed pill is put down 4 or more squares from the new enemy
--        pill (Andrew, 2026-12-18: 4 squares inside its range is OK), or the bot keeps
--        carrying it to the end.
-- The ghost's stamp area (PILL_INFLUENCE_RADIUS 8 round the old tile) is
-- the same disc, so the old ghost line behind the enemy pill is inside that
-- range too.
--
-- Clock: game.tick() counts 100 a second (engine ticks). Brain ticks are
-- half of that.

local TOKENS = "noblitz;cfg=CARRY_APPROACH_MIN_ARMOUR_ONE=99;cfg=CARRY_APPROACH_MIN_ARMOUR_MANY=99;cfg=INF_GHOST_STAMP=false"
local WANT   = "fix"          -- "bug" or "fix"
local p0 = 0
local KILL_N, KILL_T = 2, 600
local BACK_R = 2
local SPARE_N = 9
local ENEMY = 3
local FIRE_R = 8      -- PILL_FIRE_RANGE (tiles), inclusive

local A = { stocked = false, killed = false, own = {}, sq = {}, left = {}, moves = {},
            kill_place = nil, kill_pick_t = nil, enemy_due = false, enemy_n = nil, enemy_sq = nil, lgm_dead = 0, tank_dead = 0 }

function on_setup(g)
  local t = { slot = p0, name = "HELM", team = 0 }
  if TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  g.spawn_bot(t)
  g.log(string.format("INFGHOSTYLD_ARENA %s pills=%d bases=%d want=%s tokens=%s",
    GATE_NAME or "?", g.num_pills(), g.num_bases(), WANT, TOKENS))
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or p ~= p0 then return end
  local own, sq = A.own[n] == true, A.sq[n]
  g.log(string.format("INFGHOSTYLD_PICKUP t=%d pill#%d own=%s from=(%s,%s)", g.tick(), n,
    tostring(own), tostring(sq and sq[1]), tostring(sq and sq[2])))
  if own and sq then A.left[n] = { sq[1], sq[2], g.tick() } end
  if n == KILL_N and not A.kill_pick_t then
    A.kill_pick_t = g.tick()
    -- Andrew 2026-12-18: the enemy pill appears the moment ours is picked
    -- up (same tick, before the bot picks where to put it).
    if sq then
      local en, code = g.add_pill(sq[1], sq[2], ENEMY, 15)
      A.enemy_n, A.enemy_sq = en, { sq[1], sq[2] }
      g.log(string.format("INFGHOSTYLD_ENEMY_PILL t=%d pill#%s at (%d,%d) owner=%d armour=15 %s",
        g.tick(), tostring(en), sq[1], sq[2], ENEMY, tostring(code or "")))
    end
  end
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted or p ~= p0 then return end
  local pl, lf = g.pill(n), A.left[n]
  if not (pl and lf) then return end
  local back = math.abs(pl.x - lf[1]) <= BACK_R and math.abs(pl.y - lf[2]) <= BACK_R
  local m = { n = n, fx = lf[1], fy = lf[2], x = pl.x, y = pl.y, back = back, t = g.tick() }
  A.moves[#A.moves + 1] = m
  A.left[n] = nil
  if A.enemy_sq then
    local dx, dy = pl.x - A.enemy_sq[1], pl.y - A.enemy_sq[2]
    m.d = math.sqrt(dx * dx + dy * dy)
    m.in_range = m.d <= FIRE_R
  end
  g.log(string.format("INFGHOSTYLD_PLACED t=%d pill#%d from=(%d,%d) to=(%d,%d) back=%s carried=%d enemy_d=%s in_range=%s",
    g.tick(), n, lf[1], lf[2], pl.x, pl.y, tostring(back), g.tick() - lf[3],
    m.d and string.format("%.1f", m.d) or "nil", tostring(m.in_range)))
  if n == KILL_N and not A.kill_place then A.kill_place = m end
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= p0 then return end
  A.lgm_dead = A.lgm_dead + 1
  g.log(string.format("INFGHOSTYLD_LGM_DIED t=%d at (%d,%d)", g.tick(), mx, my))
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim ~= p0 then return end
  A.tank_dead = A.tank_dead + 1
  g.log(string.format("INFGHOSTYLD_TANK_DIED t=%d cause=%s", g.tick(), tostring(cause)))
end

function on_tick(g, tick)
  local t = g.tank(p0)
  for n = 1, g.num_pills() do
    local pl = g.pill(n)
    if pl and not pl.in_tank then
      A.own[n] = (pl.owner == p0)
      A.sq[n] = { pl.x, pl.y }
    end
  end
  if not A.stocked and t and not t.dead then
    A.stocked = true
    g.set_stocks(p0, { armour = 40, shells = 0, trees = 40, mines = 0 })
    local ok, err = g.give_pill(p0, SPARE_N)
    g.log(string.format("INFGHOSTYLD_ARENA spare pill#%d into the tank ok=%s %s", SPARE_N, tostring(ok), tostring(err or "")))
    g.log(string.format("INFGHOSTYLD_ARENA stocked t=%d", tick))
    return
  end
  if A.enemy_due and not A.enemy_n then
    local e = A.enemy_due
    A.enemy_due = false
    local en, code = g.add_pill(e[1], e[2], ENEMY, 15)
    A.enemy_n, A.enemy_sq = en, { e[1], e[2] }
    g.log(string.format("INFGHOSTYLD_ENEMY_PILL t=%d pill#%s at (%d,%d) owner=%d armour=15 %s",
      tick, tostring(en), e[1], e[2], ENEMY, tostring(code or "")))
  end
  -- From the pickup to the place, keep the tank full (armour and shells),
  -- so no low stock sends it to refuel before it puts the pill down.
  if A.kill_pick_t and not A.kill_place and t and not t.dead and (t.armour < 40 or t.shells < 40) then
    g.set_stocks(p0, { armour = 40, shells = 40 })
  end
  if A.stocked and not A.killed and tick >= KILL_T then
    A.killed = true
    local pl = g.pill(KILL_N)
    local ok, err = g.set_pill_armour(KILL_N, 0)
    g.log(string.format("INFGHOSTYLD_KILL t=%d pill#%d at (%s,%s) ok=%s %s", tick, KILL_N,
      tostring(pl and pl.x), tostring(pl and pl.y), tostring(ok), tostring(err or "")))
  end
  if t and not t.dead and tick % 500 == 0 then
    local b = g.builder(p0)
    g.log(string.format("INFGHOSTYLD_STATE t=%d tank=(%d,%d) arm=%d sh=%d pills=%d lgm=%s",
      tick, t.mx, t.my, t.armour, t.shells, t.pills, tostring(b and b.state)))
  end
end

VERDICT_CHECK = function(g)
  local k = A.kill_place
  local parts = {}
  for _, m in ipairs(A.moves) do
    parts[#parts + 1] = string.format("#%d(%d,%d)->(%d,%d)%s", m.n, m.fx, m.fy, m.x, m.y, m.back and "B" or "")
  end
  local s = string.format("kill_pick=%s enemy=%s kill_place=%s moves=%s lgm_dead=%d tank_dead=%d",
    tostring(A.kill_pick_t), A.enemy_sq and string.format("#%s(%d,%d)", tostring(A.enemy_n), A.enemy_sq[1], A.enemy_sq[2]) or "nil",
    k and string.format("(%d,%d)@%d d=%.1f in_range=%s", k.x, k.y, k.t, k.d or -1, tostring(k.in_range)) or "carrying",
    table.concat(parts, ","), A.lgm_dead, A.tank_dead)
  g.log("INFGHOSTYLD_RESULT " .. s)
  if not A.kill_pick_t then return false, "the killed pill was never picked up; " .. s end
  if not A.enemy_n then return false, "the enemy pill was not added; " .. s end
  local bad = k ~= nil and k.in_range == true and (k.d or 0) < 4   -- Andrew 2026-12-18: 4+ squares from the live enemy pill is OK
  if WANT == "fix" then
    if bad then return false, "the killed pill was put down inside the enemy pill's fire range; " .. s end
    return true, s
  end
  if not bad then return false, "the killed pill was not put down inside the enemy pill's fire range; " .. s end
  return true, s
end
