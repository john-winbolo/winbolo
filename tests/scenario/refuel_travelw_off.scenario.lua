-- refuel_travelw_off -- REFUEL_TRAVEL_WEIGHT 1.0 for p0 (the BEFORE run).
-- REFIT pair refuel_travelw_off / refuel_travelw_on (2026-12-15):
--   REFUEL_TRAVEL_WEIGHT (goals.lua M.refuel_tw): the refuel base ranking
--   weights the travel part of each base's cost by this factor. The winner
--   keeps its unweighted cost, so refuel meets the other goals at today's
--   price. Knob 1.0: rank = cost, the old pick.
--
-- THE CASE IS STAGED (no game replay). Two clean own bases, no pills, no
-- enemies. The nearer base costs a little more to use for a reason that is
-- not travel: it holds only 11 shells, so the depletion penalty
-- (REFUEL_DEPLETION_PENALTY 80 x (1 - 11/19) = 33.7) applies. That small
-- non-travel cost is more than the extra travel to the far base (15 more
-- squares of grass = 30), so the unweighted pick is the FAR base. With the
-- travel part x1.2 (Andrew, Dec 15 2026: 1.5 -> 1.2) the extra travel costs
-- 36, so the NEAR base ranks first.
--   cost (unweighted):  NEAR 8 + 45 + 33.7 = 86.7   FAR 38 + 45 = 83.0
--   rank (x1.2 travel): NEAR 86.7 + 1.6 = 88.3      FAR 83.0 + 7.6 = 90.6
-- The margins are about 3.7 and 2.3 (1 to 2 squares of grass). When p0
-- drives toward the base it picked, that base's lead grows.
-- p0 has 40 armour, over the REFUEL_TW_SPF_MIN_ARMOUR floor (20).
--
-- Map: tests/scenario/maps/refuel_travelw_off.map (a copy of
-- bsv2_shield_a_corner.map, the other map of the pair is the same file):
-- open grass 92..160, one base at (102,131), the spawn pond at (112,134).
-- The script sets:
--   FAR base  (102,131) (the map's base): ours, 90/90/90.
--   NEAR base (125,131) (added): ours, armour 90, 11 shells, 0 mines.
--     11 shells is put back every 3 s until p0 first drinks anywhere.
--   p0 (HELM) is put on (121,131), facing north, with 40 armour, 0 shells,
--     0 trees, 0 mines. NEAR is 4 squares east, FAR 19 squares west. NEAR is
--     inside the base status range (7 squares), so p0 sees its 10 shells at
--     once. The spawn pond becomes grass.
-- Both runs pin REFUEL_SINGLE_PILL_FREE false (no pills here anyway), so
-- only the travel weight differs.
--
-- Counted: the base where p0's shells first go up ("near" / "far").
--
-- PASS (the script verdict):
--   bug (refuel_travelw_off): the first shell drink is at FAR. p0 drives 19
--        squares past the base 4 squares away.
--   fix (refuel_travelw_on): the first shell drink is at NEAR.
-- This BEFORE run shows the bad pick: PASS here = the bug.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=6000 bots=0 ai=yesfull gametype=open
-- GATE: print2_not=tw\{x
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only refuel_travelw_off --run-skipped

local TOKENS = "cfg=REFUEL_SINGLE_PILL_FREE=false;cfg=REFUEL_TRAVEL_WEIGHT=1.0"
local WANT   = "bug"          -- "bug" or "fix"
local TAG    = "TRAVELW"
local p0 = 0
local START = { 121, 131 }
local NEAR  = { 125, 131 }
local FAR   = { 102, 131 }
local NEAR_SHELLS = 11
local SPAWN = { 112, 134 }
local ARMOUR0, SHELLS0 = 40, 0

local A = { placed = false, stocked = false, next_stock = 300,
            near_n = nil, far_n = nil, drank_at = nil, drank_t = nil, last_sh = nil,
            tank_dead = 0, close_near = 99, close_far = 99 }

function on_setup(g)
  for i = 1, g.num_bases() do
    local b = g.base(i)
    if b then
      g.set_base_owner(i, p0)
      g.set_base_stock(i, 90, 90, 90)
      A.far_n = i
    end
  end
  local nb, code = g.add_base(NEAR[1], NEAR[2], p0, 90, NEAR_SHELLS, 0)
  if not nb then g.log(TAG .. "_ARENA add_base refused: " .. tostring(code)) end
  A.near_n = nb
  g.spawn_bot({ slot = p0, name = "HELM", team = 0, init = g.init_tokens(TOKENS) })
  g.log(string.format("%s_ARENA %s near#%s=(%d,%d) far#%s=(%d,%d) want=%s tokens=%s",
    TAG, GATE_NAME or "?", tostring(nb), NEAR[1], NEAR[2], tostring(A.far_n), FAR[1], FAR[2], WANT, TOKENS))
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim ~= p0 then return end
  A.tank_dead = A.tank_dead + 1
  g.log(string.format("%s_TANK_DIED t=%d cause=%s", TAG, g.tick(), tostring(cause)))
end

function on_tick(g, tick)
  local t = g.tank(p0)
  if not A.placed and t and not t.dead then
    A.placed = true
    g.teleport(p0, START[1], START[2], 0)
    g.set_boat(p0, false); g.set_speed(p0, 0)
    g.set_tile(SPAWN[1], SPAWN[2], g.TERRAIN.grass)
    g.set_stocks(p0, { armour = ARMOUR0, shells = SHELLS0, trees = 0, mines = 0 })
    g.log(string.format("%s_ARENA placed t=%d at (%d,%d) armour=%d shells=%d", TAG, tick,
      START[1], START[2], ARMOUR0, SHELLS0))
    return
  end
  if not (A.placed and t) or t.dead then return end
  if not A.stocked then
    A.stocked = true
    A.last_sh = t.shells
  end
  if not A.drank_at and tick >= A.next_stock and A.near_n then
    A.next_stock = tick + 300
    g.set_base_stock(A.near_n, 90, NEAR_SHELLS, 0)
  end
  local dn = math.max(math.abs(t.mx - NEAR[1]), math.abs(t.my - NEAR[2]))
  local df = math.max(math.abs(t.mx - FAR[1]), math.abs(t.my - FAR[2]))
  if dn < A.close_near then A.close_near = dn end
  if df < A.close_far then A.close_far = df end
  if A.last_sh and t.shells > A.last_sh and not A.drank_at then
    if t.mx == FAR[1] and t.my == FAR[2] then A.drank_at = "far"
    elseif t.mx == NEAR[1] and t.my == NEAR[2] then A.drank_at = "near" end
    if A.drank_at then
      A.drank_t = tick
      g.log(string.format("%s_DRANK t=%d at=%s sh=%d->%d", TAG, tick, A.drank_at, A.last_sh, t.shells))
    end
  end
  A.last_sh = t.shells
  if tick % 200 == 0 then
    g.log(string.format("%s_STATE t=%d tank=(%d,%d) arm=%d sh=%d", TAG, tick, t.mx, t.my, t.armour, t.shells))
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("drank=%s@%s closest_near=%d closest_far=%d tank_dead=%d tokens=%s",
    tostring(A.drank_at), tostring(A.drank_t), A.close_near, A.close_far, A.tank_dead, TOKENS)
  g.log(TAG .. "_RESULT " .. s)
  if A.drank_at == nil then return false, "no shell drink at either base; " .. s end
  if WANT == "fix" then
    if A.drank_at ~= "near" then return false, "first drink not at the near base; " .. s end
    return true, s
  end
  if A.drank_at ~= "far" then return false, "first drink not at the far base; " .. s end
  return true, s
end
