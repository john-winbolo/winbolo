-- GATE: ticks=24000 bots=0 ai=yesfull gametype=open
--
-- infghost_a_vote -- INF_GHOST_STAMP: a picked-up own pill goes back to the tile it left (HELM with INF_GHOST_STAMP off and REPOS_PLACE_FROM_VOTE on: the alternative fix, HELM default off).
--
-- Problem (Andrew, long-standing; seen again in debug session
-- 20261212_113145_1_g13_oil_helmloss): influence is built again from the
-- pills on the map on every rebuild (init.lua, cpf.clear_influence and the
-- stamps). A pill our team picks up stops stamping at once, so the front
-- line falls back into the hole, and the place scan puts the pill down at
-- or near the tile it left, as "front".
--
-- Map: tests/scenario/maps/infghost_a_vote.map (made for this arena): open
-- grass 100..156 x 100..158.
--   Ours (seat 0, solo): a front row of 3 pills on row 126 (x 112, 128,
--   144; 16 apart, so their influence does not overlap), a back pair
--   (124,150) and (132,150), bases (124,156) and (132,156) with no shells.
--   Start (128,154). A spare own pill (101,157) goes into the tank at the
--   start (give_pill), so the bot carries 2 pills after the pickup: with
--   one, PLACE_HOLD_UTIL keeps it as the utility reserve.
--   Enemy (owner seat 3, no bot): pills (112,118), (128,118), (144,118), 8
--   squares north of our front row, and a base (128,112).
--   (The server moves the map so its middle is at (126,126); the squares in
--   the log lines are the moved ones.)
-- The script gives the tank 40 armour, 40 trees, no shells, no mines (no
-- shells and no shells at our bases: the bot cannot attack the enemy pills,
-- so no pill take places a blocker, and it cannot swap; the only move is the
-- killed pill, placed by the normal place scan), and
-- at engine tick 600 kills our middle front pill (128,126) (armour 0). The
-- bot picks it up (builder pickup of a dead own pill) and places it again.
--
-- Counted: for every own pill the tank picks up, the tile it left and the
-- tile where it is put down. "back" = put down within 2 squares (both
-- axes) of the tile it left.
--
-- PASS:
--   bug: the killed pill (128,138) is put down "back".
--   fix: the killed pill is put down, not "back", and north of the row
--        it left (towards the enemy).
--
-- Clock: game.tick() counts 100 a second (engine ticks). Brain ticks are
-- half of that.

local TOKENS = "cfg=INF_GHOST_STAMP=false;cfg=REPOS_PLACE_FROM_VOTE=true"
local WANT   = "fix"          -- "bug" or "fix"
local p0 = 0
local KILL_N, KILL_T = 2, 600
local BACK_R = 2
local SPARE_N = 9

local A = { stocked = false, killed = false, own = {}, sq = {}, left = {}, moves = {},
            kill_place = nil, kill_pick_t = nil, lgm_dead = 0, tank_dead = 0 }

function on_setup(g)
  local t = { slot = p0, name = "HELM", team = 0 }
  if TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  g.spawn_bot(t)
  g.log(string.format("INFGHOST_ARENA %s pills=%d bases=%d want=%s tokens=%s",
    GATE_NAME or "?", g.num_pills(), g.num_bases(), WANT, TOKENS))
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or p ~= p0 then return end
  local own, sq = A.own[n] == true, A.sq[n]
  g.log(string.format("INFGHOST_PICKUP t=%d pill#%d own=%s from=(%s,%s)", g.tick(), n,
    tostring(own), tostring(sq and sq[1]), tostring(sq and sq[2])))
  if own and sq then A.left[n] = { sq[1], sq[2], g.tick() } end
  if n == KILL_N and not A.kill_pick_t then A.kill_pick_t = g.tick() end
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted or p ~= p0 then return end
  local pl, lf = g.pill(n), A.left[n]
  if not (pl and lf) then return end
  local back = math.abs(pl.x - lf[1]) <= BACK_R and math.abs(pl.y - lf[2]) <= BACK_R
  local m = { n = n, fx = lf[1], fy = lf[2], x = pl.x, y = pl.y, back = back, t = g.tick() }
  A.moves[#A.moves + 1] = m
  A.left[n] = nil
  g.log(string.format("INFGHOST_PLACED t=%d pill#%d from=(%d,%d) to=(%d,%d) back=%s carried=%d",
    g.tick(), n, lf[1], lf[2], pl.x, pl.y, tostring(back), g.tick() - lf[3]))
  if n == KILL_N and not A.kill_place then A.kill_place = m end
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= p0 then return end
  A.lgm_dead = A.lgm_dead + 1
  g.log(string.format("INFGHOST_LGM_DIED t=%d at (%d,%d)", g.tick(), mx, my))
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim ~= p0 then return end
  A.tank_dead = A.tank_dead + 1
  g.log(string.format("INFGHOST_TANK_DIED t=%d cause=%s", g.tick(), tostring(cause)))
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
    g.log(string.format("INFGHOST_ARENA spare pill#%d into the tank ok=%s %s", SPARE_N, tostring(ok), tostring(err or "")))
    g.log(string.format("INFGHOST_ARENA stocked t=%d", tick))
    return
  end
  if A.stocked and not A.killed and tick >= KILL_T then
    A.killed = true
    local pl = g.pill(KILL_N)
    local ok, err = g.set_pill_armour(KILL_N, 0)
    g.log(string.format("INFGHOST_KILL t=%d pill#%d at (%s,%s) ok=%s %s", tick, KILL_N,
      tostring(pl and pl.x), tostring(pl and pl.y), tostring(ok), tostring(err or "")))
  end
  if t and not t.dead and tick % 500 == 0 then
    local b = g.builder(p0)
    g.log(string.format("INFGHOST_STATE t=%d tank=(%d,%d) arm=%d sh=%d pills=%d lgm=%s",
      tick, t.mx, t.my, t.armour, t.shells, t.pills, tostring(b and b.state)))
  end
end

VERDICT_CHECK = function(g)
  local k = A.kill_place
  local parts = {}
  for _, m in ipairs(A.moves) do
    parts[#parts + 1] = string.format("#%d(%d,%d)->(%d,%d)%s", m.n, m.fx, m.fy, m.x, m.y, m.back and "B" or "")
  end
  local s = string.format("kill_pick=%s kill_place=%s moves=%s lgm_dead=%d tank_dead=%d",
    tostring(A.kill_pick_t), k and string.format("(%d,%d)@%d back=%s", k.x, k.y, k.t, tostring(k.back)) or "nil",
    table.concat(parts, ","), A.lgm_dead, A.tank_dead)
  g.log("INFGHOST_RESULT " .. s)
  if not A.kill_pick_t then return false, "the killed pill was never picked up; " .. s end
  if not k then return false, "the killed pill was never put down; " .. s end
  if WANT == "fix" then
    if k.back then return false, "the killed pill went back to its tile; " .. s end
    if k.y >= k.fy then return false, "the killed pill was not put down north of the row it left; " .. s end
    return true, s
  end
  if not k.back then return false, "the killed pill did not go back to its tile; " .. s end
  return true, s
end
