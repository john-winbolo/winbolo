-- GATE: ticks=14000 bots=0 ai=yesfull gametype=open
--
-- reposresume_a_off -- REPOS_APPROVAL_RESUME: a goal interrupt during a held swap approval (HELM with REPOS_APPROVAL_RESUME off).
--
-- Case: debug session 20261212_113145_1_g13_oil_helmloss_part9of21, bot 1
-- (HELM), brain ticks 40,052-40,147. The vote for pills #11 + #1 passed at
-- 40,054. At 40,097 the builder was out, the swap row got REJECT{lgm_busy}
-- and take_cover won. That interrupt started PILL_REPOSITION_COOLDOWN_TICKS
-- (1500 brain ticks), so from 40,147 the approved row got REJECT{cooldown}
-- and the swap never happened.
--
-- Map: tests/scenario/maps/reposresume_a_off.map (made for this arena):
-- open grass 100..156 x 100..158, a road on row 128.
--   Ours (seat 0, solo): 9 pills in a dense back cluster, rows 146 and 150
--   (x 120..136), so the swap scan finds surplus back pills. Bases (124,156)
--   and (132,156). Start (128,154).
--   Enemy (owner seat 3, no bot): pills (120,128), (128,128), (136,128) and a
--   base at (128,122). They make the front line.
-- The script gives the tank 40 armour, 40 shells, 40 trees, no mines.
--
-- The interrupt: when the tank first shoots one of our own pills (the swap
-- started), the script sends the builder to lay one road square 3 squares
-- from the tank. The swap row gets REJECT{lgm_busy}, another goal wins, and
-- the builder comes back within a few seconds.
--
-- Counted: engine tick of the first own-pill hit, of the builder order, of
-- the builder back in the tank, and of the first pickup of one of our own pills
-- (by the tank, not scripted; enemy pills it captures do not count).
--
-- PASS:
--   bug: no own pill picked up within 2,000 engine ticks (20 s) after the
--        builder is back (the swap waits out the 30 s cooldown).
--   fix: an own pill picked up within 2,000 engine ticks after the builder
--        is back (the approved row comes back at once).
--
-- Clock: game.tick() counts 100 a second (engine ticks). Brain ticks are
-- half of that.

local TOKENS = "cfg=REPOS_APPROVAL_RESUME=false"
local WANT   = "bug"          -- "bug" or "fix"
local p0 = 0
local RESUME_WINDOW = 2000    -- engine ticks after the builder is back

local A = { stocked = false, hit_t = nil, hit_n = nil, order_t = nil, order_sq = nil,
            back_t = nil, pick_t = nil, pick_n = nil, place_t = nil, place_sq = nil,
            arm = {}, own = {}, lgm_dead = 0, tank_dead = 0, last_state = nil }

function on_setup(g)
  local t = { slot = p0, name = "HELM", team = 0 }
  if TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  g.spawn_bot(t)
  g.log(string.format("REPOSRESUME_ARENA %s pills=%d bases=%d want=%s tokens=%s",
    GATE_NAME or "?", g.num_pills(), g.num_bases(), WANT, TOKENS))
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or p ~= p0 then return end
  local own = A.own[n] == true
  g.log(string.format("REPOSRESUME_PICKUP t=%d pill#%d own=%s", g.tick(), n, tostring(own)))
  if own and not A.pick_t and A.back_t then A.pick_t, A.pick_n = g.tick(), n end
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted or p ~= p0 then return end
  local pl = g.pill(n)
  g.log(string.format("REPOSRESUME_PLACED t=%d pill#%d at (%s,%s) armour=%d", g.tick(), n,
    tostring(pl and pl.x), tostring(pl and pl.y), armour))
  if A.pick_t and not A.place_t then A.place_t, A.place_sq = g.tick(), pl and (pl.x .. "," .. pl.y) end
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= p0 then return end
  A.lgm_dead = A.lgm_dead + 1
  g.log(string.format("REPOSRESUME_LGM_DIED t=%d at (%d,%d)", g.tick(), mx, my))
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim ~= p0 then return end
  A.tank_dead = A.tank_dead + 1
  g.log(string.format("REPOSRESUME_TANK_DIED t=%d cause=%s", g.tick(), tostring(cause)))
end

-- A grass square 3 from the tank, away from the pills, inside the arena.
local function road_square(t)
  local dx = (t.mx < 128) and 3 or -3
  local x, y = t.mx + dx, t.my
  if y >= 144 and y <= 152 then y = 140 end
  return x, y
end

function on_tick(g, tick)
  local t = g.tank(p0)
  if not A.stocked and t and not t.dead then
    A.stocked = true
    g.set_stocks(p0, { armour = 40, shells = 40, trees = 40, mines = 0 })
    for n = 1, g.num_pills() do
      local pl = g.pill(n)
      if pl then A.arm[n] = pl.armour end
    end
    g.log(string.format("REPOSRESUME_ARENA stocked t=%d", tick))
    return
  end
  -- Which pills are ours on the map (a pickup counts only for one of them).
  for n = 1, g.num_pills() do
    local pl = g.pill(n)
    if pl and not pl.in_tank then A.own[n] = (pl.owner == p0) end
  end
  if not (A.stocked and t) or t.dead then return end
  -- The first hit on one of our own pills = the swap started.
  if not A.hit_t then
    for n = 1, g.num_pills() do
      local pl = g.pill(n)
      if pl and pl.owner == p0 and not pl.in_tank and A.arm[n] and pl.armour < A.arm[n] then
        A.hit_t, A.hit_n = tick, n
        g.log(string.format("REPOSRESUME_HIT t=%d pill#%d (%d,%d) armour=%d tank=(%d,%d)",
          tick, n, pl.x, pl.y, pl.armour, t.mx, t.my))
        break
      end
    end
  end
  if A.hit_t and not A.order_t then
    local b = g.builder(p0)
    if b and b.state == "in_tank" then
      local x, y = road_square(t)
      local ok, err = g.builder_order(p0, "road", x, y)
      A.order_t, A.order_sq = tick, x .. "," .. y
      g.log(string.format("REPOSRESUME_ORDER t=%d road (%d,%d) ok=%s %s", tick, x, y,
        tostring(ok), tostring(err or "")))
    end
  end
  local b = g.builder(p0)
  local bs = b and b.state
  if A.order_t and not A.back_t and tick > A.order_t + 20 and bs == "in_tank" then
    A.back_t = tick
    g.log(string.format("REPOSRESUME_BACK t=%d (+%d after the order)", tick, tick - A.order_t))
  end
  if bs ~= A.last_state then
    g.log(string.format("REPOSRESUME_LGM t=%d %s", tick, tostring(bs)))
    A.last_state = bs
  end
  if tick % 500 == 0 then
    g.log(string.format("REPOSRESUME_STATE t=%d tank=(%d,%d) arm=%d sh=%d pills=%d lgm=%s",
      tick, t.mx, t.my, t.armour, t.shells, t.pills, tostring(bs)))
  end
end

VERDICT_CHECK = function(g)
  local gap = (A.pick_t and A.back_t) and (A.pick_t - A.back_t) or nil
  local s = string.format("hit=%s@%s order=%s@%s back=%s pick=%s@%s gap=%s place=%s@%s lgm_dead=%d tank_dead=%d",
    tostring(A.hit_n), tostring(A.hit_t), tostring(A.order_sq), tostring(A.order_t),
    tostring(A.back_t), tostring(A.pick_n), tostring(A.pick_t), tostring(gap),
    tostring(A.place_sq), tostring(A.place_t), A.lgm_dead, A.tank_dead)
  g.log("REPOSRESUME_RESULT " .. s)
  if not A.hit_t then return false, "the swap never started (no own pill hit); " .. s end
  if not A.back_t then return false, "the builder never came back; " .. s end
  local quick = gap ~= nil and gap <= RESUME_WINDOW
  if WANT == "fix" then
    if not quick then return false, "no own pill picked up within the window; " .. s end
    return true, s
  end
  if quick then return false, "an own pill was picked up within the window; " .. s end
  return true, s
end
