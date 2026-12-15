-- sfbox_on -- the FIXED run of the REFIT pair sfbox_off / sfbox_on
-- (2026-12-15). STUCK_COLLAPSE_L_STEP on (HELM default): the stuck collapse
-- aims at the open corner (144,126), and the tank gets onto base 0.
--
-- THE CASE, hvm15 g04 (HELM p0-1 vs MAST p2-3, Chew Toy 3 Corners), run
-- dir pt2_prof_nov25/v2cap/tierbench/hvm15_20261215, debug series
-- games/r01_g04_chew/debug_sessions/20261215_124143_1_part14of19,
-- print2_bot1 (p1, HELM). Brain t 68997-69396, engine 137992-138790.
--   p1 (armour 40, 10 shells) goes to refuel at our base 0 (143,126). One
--   enemy pill, #15 (138,120), reaches the base, so SHIELD_WALL_BEFORE_PAD
--   (use 1.6) has the builder put the wall (143,125) up first. The wall is
--   up at t=69263. The tank comes up column 144 from the south. Its last
--   path step is the diagonal (144,127) -> (143,126). Our own pill #0 sits
--   on (143,127), one of the two corner squares of that diagonal. The other
--   corner, (144,126), is open road.
--   The tank slides north along the pill's east face. Its x is held by the
--   pill, so the stuck tracker (steering.lua stuck_recovery, Chebyshev
--   distance to the next square) sees no progress for 30 brain ticks. The
--   STUCK lookahead collapse then aims the tank at its own square (the
--   diagonal counts as blocked: one corner square is a live pill), and the
--   tank turns round, south, just as it reaches the corner. STUCK_RECOVERY
--   (t=69346) sends it back; the collapse turns it round again; STUCK_BLOCK
--   (t=69396) marks the base refuel_base_unreachable and attack_base #6
--   takes over. The base was never boxed in: (144,126) and (142,126) are
--   open road.
--
-- THE MAP, maps/sfbox_on.map (a copy of maps/sfbox_off.map), is g04's
-- whole field at engine tick 135600 (about 30 s before the stall) from part
-- 13's brainrec.btr: terrain, the 16 pills and 16 bases in g04's order, the
-- 4 starts. Made with btr_state.py + g066_map.py (gh_util_tests/tools, not
-- in the tree). Its terrain midpoint is (126,126): no recentre. The wall
-- square (143,125) is road on this map.
--
-- THE STATE, set by this script from the same frame:
--   every pill's square, owner and armour (g04 p0's and p1's pills go to
--     seat 0, our tank here); pill #0 (143,127) is ours, #15 (138,120) is
--     p3's, armour 14;
--   every base's owner and stock (g04 p0's and p1's bases are ours).
--   Our tank (g04 p1, seat 0 here, HELM) at (144,137), where use 1.6
--     started, facing north: armour 40, 10 shells, 9 mines, 10 trees, as in
--     g04 at the start of the use; builder in the tank (alive).
--
-- STAGED, NOT COPIED: the tank's start (g04 p1 came to (144,137) from an
-- attack on pill #1); g04 p0 (our ally, not spawned); memory (the brain
-- starts fresh and picks the refuel itself, as in g04); speeds.
--
-- THE ENEMY TANKS p2 and p3 stand still where they were in g04 at engine
-- 138700, (119,120) and (115,119), far from the base, and never fire:
-- preset=mast with cfg=TANK_COMBAT_ENABLED=false, put back on their square
-- every tick, cannot die, every enemy builder order refused. They are there
-- because they own the pills.
--
-- Counted from the start, engine ticks:
--   wall: the first wall our builder builds within 2 squares of base 0;
--   near: the first tick after the wall our tank is next to base 0;
--   pad_in: the first tick our tank sits on base 0;
--   drink: the first tick its armour or shells go up on base 0;
--   hits, builder and tank deaths.
-- PASS (the script verdict):
--   bug (sfbox_off): the wall went up, the tank came next to base 0 after
--     it, and it was not on base 0 AFTER_WALL ticks after the wall went up.
--   fix (sfbox_on): the wall went up before the tank sat on base 0, the
--     tank drank there, and it did not die.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=9000 bots=0 ai=yesfull gametype=open
-- GATE: print2=SHIELD_WALL_FIRST_UP

local TOKENS = ""
local WANT   = "fix"          -- "bug" or "fix"
local TAG    = "SFBOX"

local RUN_END = 8000          -- engine ticks after the start (80 s)
local AFTER_WALL = 1200       -- bug: not on the base 12 s after the wall
local AFTER_DRINK = 1500      -- fix: watch 15 s more after the first drink
local BASE0 = { n = 1, x = 143, y = 126 }   -- script n = g04 # + 1
local ENEMY = "preset=mast;cfg=TANK_COMBAT_ENABLED=false;noblitz"

-- g04 engine 135600. Script n = g04 # + 1. o = owner seat.
local PILLS = {
  [0] = { x = 143, y = 127, o = 0, a = 15 },
  [1] = { x = 135, y = 136, o = 3, a = 14 },
  [2] = { x = 120, y = 112, o = 2, a = 15 },
  [3] = { x = 124, y = 111, o = 2, a = 15 },
  [4] = { x = 141, y = 132, o = 0, a = 0 },
  [5] = { x = 129, y = 115, o = 3, a = 15 },
  [6] = { x = 134, y = 143, o = 2, a = 15 },
  [7] = { x = 127, y = 119, o = 3, a = 15 },
  [8] = { x = 142, y = 144, o = 0, a = 5 },
  [9] = { x = 117, y = 123, o = 2, a = 15 },
  [10] = { x = 117, y = 116, o = 3, a = 15 },
  [11] = { x = 138, y = 135, o = 0, a = 12 },
  [12] = { x = 126, y = 129, o = 3, a = 15 },
  [13] = { x = 133, y = 127, o = 3, a = 15 },
  [14] = { x = 133, y = 111, o = 0, a = 15 },
  [15] = { x = 138, y = 120, o = 3, a = 14 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 0, 36, 6, 90 },
  [1] = { 2, 35, 20, 77 },
  [2] = { 2, 52, 54, 90 },
  [3] = { 2, 66, 28, 90 },
  [4] = { 2, 90, 90, 90 },
  [5] = { 3, 90, 90, 90 },
  [6] = { 2, 15, 80, 80 },
  [7] = { 0, 59, 48, 63 },
  [8] = { 3, 69, 84, 84 },
  [9] = { 0, 51, 18, 90 },
  [10] = { 0, 59, 5, 90 },
  [11] = { 2, 72, 72, 90 },
  [12] = { 2, 90, 75, 90 },
  [13] = { 3, 23, 48, 48 },
  [14] = { 2, 0, 0, 0 },
  [15] = { 2, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 144, y = 137, dir = 0, armour = 40, shells = 10, mines = 9, trees = 10, team = 1 },
  [2] = { x = 119, y = 120, dir = 64, armour = 40, shells = 40, mines = 0, trees = 0, team = 2 },
  [3] = { x = 115, y = 119, dir = 64, armour = 40, shells = 40, mines = 0, trees = 0, team = 2 },
}
local NAMES = { [0] = "HELM Elvis", [2] = "MAST Jet Li", [3] = "MAST Jackie" }

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, wall = nil, wall_sq = nil, near = nil, pad_in = nil, drink = nil,
            hits = 0, by = {}, died = nil, lgm_dead = 0, last_arm = nil, last_sh = nil, pos = nil }

function on_choose_start(g, p) return (p % 4) + 1 end

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end
local function on_base0(mx, my) return mx == BASE0.x and my == BASE0.y end
local function cheb(x, y) return math.max(math.abs(x - BASE0.x), math.abs(y - BASE0.y)) end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and (n == 2 or n == 3) then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if p == 2 or p == 3 then return false end
  return nil
end

function on_tank_hit(...)
  local a = { ... }
  if type(a[1]) == "table" then table.remove(a, 1) end
  local victim, attacker, cause, amount, pill = a[1], a[2], a[3], a[4], a[5]
  if phase ~= "run" or victim ~= 0 or A.died then return end
  local t = game.tank(0)
  A.hits = A.hits + 1
  local k = pill and ("#" .. (pill - 1)) or ("seat" .. tostring(attacker))
  A.by[k] = (A.by[k] or 0) + 1
  game.log(string.format("%s_HIT t=%d (+%s) %s %s amount=%s at=(%s,%s) armour=%s wall=%s", TAG,
    game.tick(), rel(game.tick()), k, tostring(cause), tostring(amount), tostring(t and t.mx),
    tostring(t and t.my), tostring(t and t.armour), rel(A.wall)))
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" or p ~= 0 or A.died then return end
  A.died = g.tick()
  local t = g.tank(0)
  g.log(string.format("%s_TANK_DIED t=%d (+%s) killer=%s cause=%s at=(%s,%s) wall=%s", TAG,
    g.tick(), rel(g.tick()), tostring(killer), tostring(cause), tostring(t and t.mx), tostring(t and t.my),
    rel(A.wall)))
end

function on_built(g, p, action, x, y, scripted)
  if p ~= 0 or scripted or phase ~= "run" then return end
  local t = g.tank(0)
  if action == "building" and cheb(x, y) <= 2 and not A.wall then
    A.wall, A.wall_sq = g.tick(), string.format("(%d,%d)", x, y)
  end
  g.log(string.format("%s_BUILT t=%d (+%s) %s (%d,%d) tank=(%s,%s) arm=%s trees=%s", TAG,
    g.tick(), rel(g.tick()), action, x, y, tostring(t and t.mx), tostring(t and t.my),
    tostring(t and t.armour), tostring(t and t.trees)))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= 0 or phase ~= "run" then return end
  A.lgm_dead = A.lgm_dead + 1
  g.log(string.format("%s_LGM_DIED t=%d (+%s) at (%d,%d) killer=%s", TAG, g.tick(), rel(g.tick()), mx, my,
    tostring(killer)))
end

local function place(g, p)
  local s = TANKS[p]
  g.teleport(p, s.x, s.y, s.dir)
  g.set_boat(p, false); g.set_speed(p, 0)
end

local function hold_enemy(g)
  for _, p in ipairs({ 2, 3 }) do
    local t, s = g.tank(p), TANKS[p]
    if t and not t.dead and (t.mx ~= s.x or t.my ~= s.y) then
      g.teleport(p, s.x, s.y); g.set_speed(p, 0)
    end
  end
end

local function set_world(g)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    g.move_pill(n, s.x, s.y)
    local ok, e = g.set_pill_owner(n, s.o)
    if not ok then g.log(TAG .. " set_pill_owner #" .. i .. " refused: " .. tostring(e)) end
    g.set_pill_armour(n, s.a)
  end
  for i = 0, 15 do
    local b = BASES[i]
    g.set_base_owner(i + 1, b[1], true)
    g.set_base_stock(i + 1, b[2], b[3], b[4])
  end
end

local function spawn(g, p)
  spawned[p] = true
  local u, err = g.spawn_bot({ slot = p, name = NAMES[p], team = TANKS[p].team, start = (p % 4) + 1,
                               init = g.init_tokens(p == 0 and TOKENS or ENEMY) })
  if u == nil then g.log(TAG .. " spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
end

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs({ 2, 3 }) do
    if not spawned[p] and frame >= 2 * p then spawn(g, p) end
  end
  if frame <= 400 then
    for p, s in pairs(TANKS) do if spawned[p] then g.set_team(p, s.team) end end
  end
  for _, p in ipairs({ 2, 3 }) do if not g.tank(p) then return end end

  if phase == "setup" then
    if frame == 70 or frame == 140 then place(g, 2); place(g, 3) end
    if frame == 140 then
      for _, p in ipairs({ 2, 3 }) do
        local s = TANKS[p]
        g.set_stocks(p, { armour = s.armour, shells = s.shells, mines = s.mines, trees = s.trees })
      end
      set_world(g)
    end
    if frame >= 140 then hold_enemy(g) end
    if frame == 150 then spawn(g, 0); phase = "wait_p0" end
    return
  end
  hold_enemy(g)
  local m0 = g.tank(0)
  if not m0 then return end
  if phase == "wait_p0" then
    set_world(g)
    local s = TANKS[0]
    g.set_stocks(0, { armour = s.armour, shells = s.shells, mines = s.mines, trees = s.trees })
    place(g, 0)
    A.start = g.tick()
    local p = g.pill(16)
    local p0 = g.pill(1)
    g.log(string.format("%s_START t=%d frame=%d #15=(%d,%d) o%d a%d #0=(%d,%d) o%d tank=(%d,%d) arm=%d sh=%d trees=%d",
      TAG, A.start, frame, p.x, p.y, p.owner, p.armour, p0.x, p0.y, p0.owner, s.x, s.y, s.armour, s.shells,
      s.trees))
    -- g.log drops a long line: the tokens go on a line of their own.
    g.log(string.format("%s_TOKENS tokens=%s want=%s", TAG, TOKENS, WANT))
    A.last_arm, A.last_sh = s.armour, s.shells
    phase = "run"
    return
  end

  local rt = tick - A.start
  if not A.died and not m0.dead then
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      local b = g.builder(0)
      g.log(string.format("%s_POS +%d (%d,%d) arm=%d sh=%d trees=%d lgm=%s wall=%s", TAG, rt, m0.mx, m0.my,
        m0.armour, m0.shells, m0.trees, tostring(b and b.state), rel(A.wall)))
    end
    if A.wall and not A.near and cheb(m0.mx, m0.my) == 1 then
      A.near = tick
      g.log(string.format("%s_NEAR t=%d (+%d) tank=(%d,%d) wall=%s", TAG, tick, rt, m0.mx, m0.my, rel(A.wall)))
    end
    local on = on_base0(m0.mx, m0.my)
    if on and not A.pad_in then
      A.pad_in = tick
      g.log(string.format("%s_ON_BASE t=%d (+%d) base#0 arm=%d sh=%d wall=%s", TAG, tick, rt, m0.armour,
        m0.shells, rel(A.wall)))
    end
    local up = m0.armour > (A.last_arm or 99) or m0.shells > (A.last_sh or 99)
    if up and on and not A.drink then
      A.drink = tick
      g.log(string.format("%s_DRANK t=%d (+%d) base#0 arm=%d sh=%d wall=%s", TAG, tick, rt, m0.armour,
        m0.shells, rel(A.wall)))
    end
    A.last_arm, A.last_sh = m0.armour, m0.shells
  end
  if rt % 500 == 0 then
    local b = g.builder(0)
    g.log(string.format("%s_STATE +%d tank=(%d,%d) arm=%d sh=%d trees=%d lgm=%s", TAG, rt, m0.mx, m0.my,
      m0.armour, m0.shells, m0.trees, tostring(b and b.state)))
  end
  local done = A.died or rt >= RUN_END
    or (WANT == "bug" and A.wall and not A.pad_in and tick - A.wall >= AFTER_WALL)
    or (WANT == "bug" and A.pad_in)
    or (A.drink and tick - A.drink >= AFTER_DRINK)
  if done then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local by = {}
  for k, v in pairs(A.by) do by[#by + 1] = k .. "x" .. v end
  table.sort(by)
  local wall_first = A.wall ~= nil and (A.pad_in == nil or A.wall <= A.pad_in)
  local s = string.format("wall=%s%s near=%s on_base=%s wall_first=%s drink=%s hits=%d by=%s died=%s lgm_dead=%d",
    rel(A.wall), A.wall_sq or "", rel(A.near), rel(A.pad_in), tostring(wall_first), rel(A.drink), A.hits,
    #by > 0 and table.concat(by, ",") or "none", rel(A.died), A.lgm_dead)
  g.log(TAG .. "_RESULT " .. s)
  if WANT == "fix" then
    if A.died then return false, "tank died; " .. s end
    if not A.wall then return false, "no wall by base 0; " .. s end
    if not A.pad_in then return false, "never on base 0; " .. s end
    if not wall_first then return false, "on base 0 before the wall; " .. s end
    if not A.drink then return false, "no drink on base 0; " .. s end
    return true, s
  end
  if not A.wall then return false, "no wall by base 0 (bug not shown); " .. s end
  if not A.near then return false, "tank never next to base 0 after the wall (bug not shown); " .. s end
  if A.pad_in and A.pad_in - A.wall < AFTER_WALL then
    return false, "tank got onto base 0 (bug not shown); " .. s
  end
  return true, s
end
