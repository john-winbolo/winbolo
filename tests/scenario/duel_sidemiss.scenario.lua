-- duel_sidemiss -- two GoalHunter tanks in a close duel: do they keep
-- missing each other to alternate sides?
--
-- The report (JM, live server, Dec 2026, no logs): "two tanks almost right
-- in front of each other shooting just to the left and right of each other
-- over and over again ... one would angle slightly left of the other one,
-- and shoot that way, then the other would shoot the other side of the
-- first one and they'd go back and forth between the two."
--
-- THE ARENA. A grass field in deep sea (the acquire_idle map). Two stock
-- GoalHunter bots, seat 0 on team 1 and seat 1 on team 2, both spawned by
-- the script from the build folder's brains/GoalHunter. Neither tank can
-- die, and the script tops up shells and armour, so the duel never ends on
-- its own. The duel runs in BOUTS: each bout puts the two tanks D squares
-- apart, nose to nose (seat 1 also DY rows off), and lets them fight for
-- BOUT_FRAMES frames.
--
-- For every shell either tank fires (its shell count drops) the script
-- keeps where both tanks were and the gun angle (dir + 0.5). The shell is
-- resolved when it hits the other tank (on_tank_hit) or has had its life:
--   lat  where the shell passed the target, in wu, signed: + = the shell
--        went to the shooter's RIGHT of the target, - = to its left. It is
--        the target's place at the meeting frame k (shell_start_add + k
--        steps of shell_speed out) against the shell's line.
--   err  fired angle - direct bearing to the target at the shot, brads.
-- A MISS is a shell that did not hit. Per shooter the run counts misses
-- left and right and FLIPS: consecutive misses on opposite sides.
--
-- THE DELAY. Both bots run with cfg=TEST_KEY_DELAY_THINKS=4: their keys
-- reach the engine 5 brain ticks after the think that sent them, as on a
-- remote Bot Host with about 100 ms of delay (a Bot Host does not predict
-- its own tank; lgm_kill_lag recorded 3 thinks on the LAN). With no delay
-- the same duel hits 84 % (2026-12-18, 471 shots), so the delay is what the
-- arena is about. lgm_aim measures D = 5 within the first 140 thinks.
--
-- DUEL_TOKENS (global): the init tokens for both bots; the _off twin adds
-- cfg=TANK_COMBAT_AIM_KEY_DELAY=false.
--
-- Measured 2026-12-18 (delay 5): knob off 547 shots, 48 % hits, 171 of 282
-- misses on the other side from the one before (61 %). The gun swung back
-- and forth through the target by the turn keys still in flight, and each
-- shot fired as it crossed landed on the far side.
--
-- THE THRESHOLD. The duel is bad when most shells miss and the misses swap
-- sides: over both tanks, hit rate < 60 % AND misses >= 20 AND the flip
-- rate (flips / (misses - 1), per shooter, summed) >= 40 %.
--
-- GATE: ticks=12000 bots=0 gametype=open ai=yesfull

local P = { 0, 1 }
local BRAIN = "../brains/GoalHunter/init.lua"
local PINS = "cfg=BUILDER_POOL_ENABLED=false;cfg=STRATEGIC_PLACE_ENABLED=false;cfg=TEST_GOAL_SAY=3"
local BOUTS = {
  { d = 3, dy = 0 }, { d = 4, dy = 0 }, { d = 5, dy = 1 }, { d = 3, dy = 1 },
  { d = 6, dy = 0 }, { d = 4, dy = -1 }, { d = 2, dy = 0 },
}
local SETTLE_FRAMES = 120
local BOUT_FRAMES = 750
local HIST = 96

local frame = 0
local A = nil
local R = {}
local spawned = false
local bout = 0
local bout_start = 0
local hist = { [0] = {}, [1] = {} }   -- frame -> {wx, wy}
local prev_shells = {}
local pending = {}
local S = {}                          -- seat -> stats
local done = false
local goals = { [0] = {}, [1] = {} }

local atan2 = math.atan2 or math.atan
local function brad(dx, dy) return (atan2(dx, -dy) * 128 / math.pi) % 256 end
local function adiff(a, b)
  local d = (a - b) % 256
  if d > 128 then d = d - 256 end
  return d
end

local function opt(name, dflt)
  local v = _G[name]
  if v == nil then return dflt end
  return v
end

local function st(p)
  local s = S[p]
  if not s then
    s = { shots = 0, hits = 0, left = 0, right = 0, flips = 0, last_side = nil,
          misses = 0, abslat = 0, seq = {} }
    S[p] = s
  end
  return s
end

function on_choose_start(g, p)
  if p == 0 then return 1 end
  if p == 1 then return 2 end
  return nil
end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" then return false end
  return nil
end

function on_chat(g, p, text, scripted)
  if scripted then return end
  local body = text:match("goalsay (.*)$")
  if not body then return end
  for t, k in body:gmatch("(%d+):([%w_]+):") do
    goals[p][#goals[p] + 1] = k
    game.log(string.format("DUEL goal p%d t=%s %s (bout %d f=%d)", p, t, k, bout, frame))
  end
end

local function place_bout(i)
  bout = i
  bout_start = frame
  local b = BOUTS[i]
  local x0 = A.cx - math.floor(b.d / 2)
  game.teleport(0, x0, A.cy, 64)
  game.teleport(1, x0 + b.d, A.cy + b.dy, 192)
  for _, p in ipairs(P) do
    game.set_stocks(p, { shells = R.full_shells, armour = R.full_armour })
    prev_shells[p] = nil
    hist[p] = {}
  end
  game.log(string.format("DUEL bout %d d=%d dy=%d f=%d", i, b.d, b.dy, frame))
end

local function pos_at(p, f)
  local h = hist[p]
  local best = nil
  for ff = f, f - 8, -1 do
    if h[ff] then best = h[ff]; break end
  end
  return best
end

local function resolve(sh)
  local s = st(sh.p)
  s.shots = s.shots + 1
  -- where the target was when the shell reached its range along the line
  local meet = pos_at(1 - sh.p, sh.f + math.floor(sh.k + 0.5)) or sh.tpos
  local rad = sh.fired * math.pi / 128
  local ux, uy = math.sin(rad), -math.cos(rad)
  local dx, dy = meet.wx - sh.spos.wx, meet.wy - sh.spos.wy
  -- target relative to the line: cross > 0 = target to the line's right,
  -- so the shell passed to the target's LEFT (as the shooter sees it)
  local cross = ux * dy - uy * dx
  local lat = -cross
  local side = (lat >= 0) and "R" or "L"
  if sh.hit then
    s.hits = s.hits + 1
    s.seq[#s.seq + 1] = "H"
  else
    s.misses = s.misses + 1
    s.abslat = s.abslat + math.abs(lat)
    if side == "R" then s.right = s.right + 1 else s.left = s.left + 1 end
    if s.last_side and s.last_side ~= side then s.flips = s.flips + 1 end
    s.last_side = side
    s.seq[#s.seq + 1] = side
  end
  game.log(string.format("DSHOT p%d b%d f=%d d=%.1f sv=%.1f tv=%.1f err=%+.1f lat=%+.0f hit=%d",
    sh.p, sh.bout, sh.f, sh.d / 256, sh.sv, sh.tv, sh.err, lat, sh.hit and 1 or 0))
end

local function speed(p)
  local h = hist[p]
  local a, b = h[frame - 4], h[frame]
  if not a or not b then return 0 end
  return math.sqrt((b.wx - a.wx) ^ 2 + (b.wy - a.wy) ^ 2) / 4
end

local function on_shot(p, n)
  local t, u = game.tank(p), game.tank(1 - p)
  if not t or not u or u.dead then return end
  local fired = (t.dir + 0.5) % 256
  local direct = brad(u.wx - t.wx, u.wy - t.wy)
  local d = math.sqrt((u.wx - t.wx) ^ 2 + (u.wy - t.wy) ^ 2)
  local k = math.max(0, d / R.speed - R.start_add)
  for _ = 1, n do
    pending[#pending + 1] = {
      p = p, f = frame, bout = bout, fired = fired, err = adiff(fired, direct),
      d = d, k = k, spos = { wx = t.wx, wy = t.wy }, tpos = { wx = u.wx, wy = u.wy },
      sv = speed(p), tv = speed(1 - p), hit = false,
    }
  end
end

function on_tank_hit(victim, attacker, cause, amount, pill, scripted)
  if cause ~= "shell" or attacker == victim then return end
  if attacker ~= 0 and attacker ~= 1 then return end
  local best, bi = nil, nil
  for i, sh in ipairs(pending) do
    if sh.p == attacker and not sh.hit then
      local age = frame - sh.f
      if age <= R.life_ticks + 4 then
        local miss = math.abs(age - sh.k)
        if best == nil or miss < best then best, bi = miss, i end
      end
    end
  end
  if bi then pending[bi].hit = true end
end

local function expire(all)
  local keep = {}
  for _, sh in ipairs(pending) do
    if all or sh.hit or frame - sh.f > R.life_ticks + 6 then resolve(sh) else keep[#keep + 1] = sh end
  end
  pending = keep
end

local function finish()
  done = true
  expire(true)
  local shots, hits, misses, flips, pairs_ = 0, 0, 0, 0, 0
  for _, p in ipairs(P) do
    local s = st(p)
    shots = shots + s.shots
    hits = hits + s.hits
    misses = misses + s.misses
    flips = flips + s.flips
    pairs_ = pairs_ + math.max(0, s.misses - 1)
    game.log(string.format("DUEL p%d shots=%d hits=%d misses=%d L=%d R=%d flips=%d mean|lat|=%.0f",
      p, s.shots, s.hits, s.misses, s.left, s.right, s.flips, s.abslat / math.max(1, s.misses)))
    game.log("DUEL p" .. p .. " seq " .. table.concat(s.seq, "", 1, math.min(#s.seq, 100)))
  end
  local rate = hits / math.max(1, shots)
  local fliprate = flips / math.max(1, pairs_)
  local bad = rate < 0.6 and misses >= 20 and fliprate >= 0.4
  local msg = string.format("shots=%d hits=%d rate=%.0f%% misses=%d flips=%d/%d (%.0f%%)",
    shots, hits, 100 * rate, misses, flips, pairs_, 100 * fliprate)
  verdict(not bad, msg)
end

function on_tick(g, tick)
  if done then return end
  frame = frame + 1
  if A == nil then
    local s1 = g.start(1)
    if not s1 then return end
    A = { cx = s1.x, cy = s1.y - 30 }
    R.speed = g.rule("shell_speed")
    R.start_add = g.rule("shell_start_add")
    R.life_ticks = 1 + g.rule("shell_life") * 7 - R.start_add
    R.full_shells = g.rule("tank_full_shells")
    R.full_armour = g.rule("tank_full_armour")
    for n = 0, 15 do
      local b = g.base(n)
      if b then g.set_base_owner(n, game.NEUTRAL, true) end
    end
    g.log(string.format("DUEL setup field=(%d,%d) speed=%d start_add=%d life=%d tokens=%s",
      A.cx, A.cy, R.speed, R.start_add, R.life_ticks, opt("DUEL_TOKENS", "cfg=TEST_KEY_DELAY_THINKS=4")))
  end
  if not spawned and frame >= 2 then
    spawned = true
    local tok = PINS
    local extra = opt("DUEL_TOKENS", "cfg=TEST_KEY_DELAY_THINKS=4")
    if extra ~= "" then tok = tok .. ";" .. extra end
    g.spawn_bot{ slot = 0, name = "Left", brain = BRAIN, team = 1, start = 1,
                 init = g.init_tokens(tok) }
    g.spawn_bot{ slot = 1, name = "Right", brain = BRAIN, team = 2, start = 2,
                 init = g.init_tokens(tok) }
  end
  local t0, t1 = g.tank(0), g.tank(1)
  if not t0 or not t1 then return end
  for _, p in ipairs(P) do
    local t = g.tank(p)
    if not t.dead then
      hist[p][frame] = { wx = t.wx, wy = t.wy }
      hist[p][frame - HIST] = nil
    end
  end

  if bout == 0 then
    if frame >= SETTLE_FRAMES then place_bout(1) end
    return
  end

  for _, p in ipairs(P) do
    local t = g.tank(p)
    if not t.dead then
      if prev_shells[p] and t.shells < prev_shells[p] then on_shot(p, prev_shells[p] - t.shells) end
      prev_shells[p] = t.shells
      if t.shells < R.full_shells - 10 or t.armour < R.full_armour - 15 then
        g.set_stocks(p, { shells = R.full_shells, armour = R.full_armour })
        prev_shells[p] = nil
      end
    else
      prev_shells[p] = nil
    end
  end
  expire(false)

  if frame - bout_start >= BOUT_FRAMES then
    if bout >= #BOUTS then finish() else place_bout(bout + 1) end
  end
end
