-- GATE: ticks=4000 bots=0 ai=yesfull gametype=open
--
-- refit_repos_scarce_off -- HELM with REPOS_TREE_SCARCE=false: the old
--   rule. p0 has 6 trees (enough to place one pill, so REPOS_NEED_TREES does
--   not block it). It wins a reposition of its own back pill, which stands
--   with no forest within 12 squares, and shoots it down.
-- REFIT pair refit_repos_scarce_off / refit_repos_scarce_on (2026-12-20).
--
-- Andrew, Dec 20 2026, approved REPOS_TREE_SCARCE: radius 12 squares around
-- the pill, scarce = fewer than 2 known forest squares, penalty +150 to the
-- reposition score. No game shows it yet, so this arena is made up to show
-- it every run.
--
-- THE MAP, maps/refit_repos_scarce_off.map (made by
-- gh_util_tests/work/refit_repostrees/mkmap_scarce.py, N=1 E1=1):
-- open grass x 100..152, y 100..152 (centred, so file squares = game squares).
--   Ours (seat 0, solo): 1 back pill (126,138); with 1 pill the back target
--   is 0, so the back surplus is 1 and a single move scores about
--   150 - 50 + travel (about 130). Bases (122,148), (130,148).
--   Enemy (owner seat 3, no bot): one pill at (126,114). No enemy base (with
--   3 enemy pills and a base the attack_pill row gets the x2 hostile-ground
--   scale and loses to any reposition).
--   Trees: one 3x3 forest at (101..103, 101..103), about 30 squares from
--   our pills. No forest within 12 squares of our pill.
-- The script gives the tank 40 armour, 40 shells, 6 trees, no mines. No pill
-- anger, health or damage is scripted. Nothing is held after the start.
--
-- Counted (p0 only, unscripted): hits on our own pills, pickups of our own
-- pills (with p0's trees), p0's pill places.
--
-- PASS, within the GATE ticks (40 s, while the enemy pill still stands and
-- attack_pill (about 72..100) is in the pool):
--   off (WANT bug): p0 shoots our own pill (the reposition, about 130 x0.5 =
--                   65 in the pool, beats attack_pill).
--   on  (WANT fix): p0 never shoots our own pill (+150 gives about 280 x0.5 =
--                   140, which loses to attack_pill). After the enemy pill is
--                   taken, nothing else is in the pool and the move can still
--                   run later (the penalty discourages a move; it does not
--                   forbid it), so the gate stops at 40 s.
-- The pair differs only in TOKENS/WANT: off runs cfg=REPOS_TREE_SCARCE=false,
-- on runs the HELM default (REPOS_TREE_SCARCE = true).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).

-- ML_GOAL_MODE=off: the run was staged on the fixed goal weights.
local TOKENS = "cfg=REPOS_TREE_SCARCE=false;cfg=ML_GOAL_MODE=off"
local WANT   = "bug"          -- "bug", "fix", "urgent" or "forest"
local TAG    = "REPOSSCARCE"
local p0     = 0
local TREES  = 6              -- p0's trees at the start (a pill place costs 4)

local A = { stocked = false, start = nil, arm = {}, own = {}, hits = {}, first_hit = nil, hit_trees = nil,
            picks = {}, places = 0, own_picked = false, placed_after = 0, lgm = nil, pos = nil, tank_dead = 0 }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_setup(g)
  local t = { slot = p0, name = "HELM p0", team = 0 }
  if TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  g.spawn_bot(t)
  g.log(string.format("%s_ARENA %s pills=%d bases=%d want=%s tokens=%s", TAG,
    GATE_NAME or "?", g.num_pills(), g.num_bases(), WANT, TOKENS))
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or p ~= p0 or not A.start then return end
  local t = g.tank(p0)
  local own = A.own[n] == true
  g.log(string.format("%s_PICKUP t=%d (+%s) #%d own=%s trees=%d", TAG, g.tick(), rel(g.tick()), n - 1,
    tostring(own), t and t.trees or -1))
  if own then A.own_picked = true end
  if own then A.picks[#A.picks + 1] = string.format("#%d@%s/tr%d", n - 1, rel(g.tick()), t and t.trees or -1) end
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted or p ~= p0 or not A.start then return end
  local pl = g.pill(n)
  local t = g.tank(p0)
  g.log(string.format("%s_PLACED t=%d (+%s) #%d at (%s,%s) trees_after=%s", TAG, g.tick(), rel(g.tick()),
    n - 1, tostring(pl and pl.x), tostring(pl and pl.y), tostring(t and t.trees)))
  A.places = A.places + 1
  if A.own_picked then A.placed_after = A.placed_after + 1 end
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim ~= p0 then return end
  A.tank_dead = A.tank_dead + 1
  g.log(string.format("%s_TANK_DIED t=%d (+%s) cause=%s", TAG, g.tick(), rel(g.tick()), tostring(cause)))
end

function on_tick(g, tick)
  local t = g.tank(p0)
  if not A.stocked and t and not t.dead then
    A.stocked = true
    g.set_stocks(p0, { armour = 40, shells = 40, trees = TREES, mines = 0 })
    for n = 1, g.num_pills() do
      local pl = g.pill(n)
      if pl then A.arm[n] = pl.armour end
    end
    A.start = tick
    g.log(string.format("%s_START t=%d p0=(%d,%d) trees=%d want=%s tokens=%s", TAG, tick, t.mx, t.my,
      TREES, WANT, TOKENS))
    return
  end
  if not A.start then return end
  for n = 1, g.num_pills() do
    local pl = g.pill(n)
    if pl and not pl.in_tank then
      A.own[n] = (pl.owner == p0)
      -- A hit on one of our own pills by p0 (the reposition shoot).
      if pl.owner == p0 and A.arm[n] and pl.armour < A.arm[n] then
        g.log(string.format("%s_OWN_HIT t=%d (+%s) #%d (%d,%d) armour=%d trees=%s", TAG, tick, rel(tick),
          n - 1, pl.x, pl.y, pl.armour, tostring(t and t.trees)))
        if not A.hits[n] then A.hits[n] = tick end
        if not A.first_hit then A.first_hit, A.hit_trees = tick, t and t.trees end
      end
      A.arm[n] = pl.armour
    end
  end
  if not t or t.dead then return end
  local b = g.builder(p0)
  local bs = b and b.state
  if bs ~= A.lgm then
    g.log(string.format("%s_LGM t=%d (+%s) %s trees=%d", TAG, tick, rel(tick), tostring(bs), t.trees))
    A.lgm = bs
  end
  local key = t.mx * 256 + t.my
  if key ~= A.pos and (tick - A.start) % 50 == 0 then
    A.pos = key
    g.log(string.format("%s_POS +%d p0=(%d,%d) sh=%d tr=%d carry=%d", TAG, tick - A.start, t.mx, t.my,
      t.shells, t.trees, t.pills))
  end
end

VERDICT_CHECK = function(g)
  local t = g.tank(p0)
  local now = g.tick()
  local nh = 0
  for _ in pairs(A.hits) do nh = nh + 1 end
  g.log(string.format("%s_P0_END trees=%s carry=%s at=(%s,%s) places=%d tank_dead=%d", TAG,
    tostring(t and t.trees), tostring(t and t.pills), tostring(t and t.mx), tostring(t and t.my),
    A.places, A.tank_dead))
  g.log(string.format("%s_END t=%d (+%s)", TAG, now, rel(now)))
  local s = string.format("own_hit=%d first_hit=%s hit_trees=%s own_picks=%s places=%d", nh, rel(A.first_hit),
    tostring(A.hit_trees), (#A.picks > 0) and table.concat(A.picks, ",") or "-", A.places)
  g.log(TAG .. "_RESULT " .. s)
  local moved = A.first_hit ~= nil
  if WANT == "bug" then
    return moved, (moved and "p0 repositioned a pill with no forest near it (old rule): "
                         or "no reposition ran: ") .. s
  elseif WANT == "urgent" then
    local ok = moved and A.placed_after > 0
    return ok, (ok and "urgent move ran and the pill was placed: " or "urgent move blocked or not placed: ") .. s
  elseif WANT == "forest" then
    return moved, (moved and "move ran with forest near the pill: " or "no reposition ran: ") .. s
  end
  return not moved, s
end
