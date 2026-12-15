-- basedrop_off -- PANIC_DROP_BASE_GUARD false for p0 (the BEFORE run).
-- REFIT pair basedrop_off / basedrop_on (2026-12-15).
--
-- Andrew, Dec 15 2026, on hvm15 g04 (p0 at brain t=90441): "why didn't it
-- put a pill to the right of b7? that would have been a good position".
--
-- THE CASE, hvm15 g04 (HELM p0-1 vs MAST p2-3, Chew Toy 3 Corners), run dir
-- pt2_prof_nov25/v2cap/tierbench/hvm15_20261215/games/r01_g04_chew, debug
-- session 20261215_124143_1_part18of19 (engine 178500-188998):
--   p0 stands by our base #7 (140,137) carrying 3 pills (#0, #1, #10).
--   brain 89673-89687 (engine ~179346-179374): enemy p2 at (139,130), 7.8
--     squares away. The offensive guard drop (goals.lua OFF_BUILD ->
--     builder.guard_build_spot: nearest first, +-45 degrees of the line to
--     the enemy) names (144,135)/(144,136); the firefight step
--     (builder.firefight_spot: ~30 degrees off "behind") sends the builder
--     to (144,138). brain 89802: the next drop goes to (146,138).
--   brain 90441 (engine 180882): armour 5, 1 pill left (#1), enemy p3 at
--     (136,142). URGENT_REPLAN "TANK IN PANIC RANGE (carrying pill)",
--     BUILD_TRIGGER offensive guard spot (142,139), firefight send
--     (144,139); #1 built there. This arena stages that moment.
--   No drop ever looked at the squares by base #7: they are ~68 degrees
--     off the line to the enemy, outside guard_build_spot's +-45 degrees.
--
-- THE MAP, maps/basedrop_off.map (the _on map is the same file), is g04's
-- whole field at engine tick 180880 (brain 90440, one brain tick before the
-- drop) from part 18's brainrec.btr: terrain, the 16 pills and 16 bases in
-- g04's order, the 4 starts. Made with btr_state.py + g066_map.py
-- (gh_util_tests/tools, not in the tree). Its terrain midpoint is
-- (126,126): no recentre. Terrain, pills and bases are the same as at
-- engine 180370 (first frame of Andrew's clip hvm15_sf_g04_0.2) except
-- pill #9 armour (15 -> 12) and base #7 armour (8 -> 3).
--
-- THE STATE, set by this script from the same frame (engine 180880):
--   every pill's square, owner and armour; every base's owner and stock.
--   Pills #0 (144,138) and #10 (146,138) are ours, live, east of base #7.
--   #7 (140,137) is ours with 3/8/8. #1 (ours) is in p0's tank; #4, #8,
--   #11 are in p3's tank (g04: p0 carry=1, p3 carry=3).
--   p0 (HELM): armour 5, 8 shells, 22 mines, 23 trees, builder in the tank,
--   as in g04 at brain 90441.
--
-- STAGED, NOT COPIED: every tank starts on its g04 square at brain 90441
-- (engine 180882), stopped, with g04's heading and stocks:
--   p0 (143,139) dir 168; p1 (ours) (138,141) armour 30;
--   p2 (135,133) armour 40, 25 shells; p3 (136,142) armour 5, 23 shells,
--   40 mines, 11 trees (7.6 squares from p0: the enemy of the g04 drop).
-- Not copied: memory (every brain starts fresh); speeds (all start still);
-- shells in the air; p2's and p3's builders (out in g04, in the tank here).
--
-- THE OTHER TANKS p1 (ours), p2 and p3 never fire and never move:
-- cfg=TANK_COMBAT_ENABLED=false (p2, p3 also preset=mast), put back on
-- their square every tick, cannot die, every builder order of theirs
-- refused. Their pills hold the fight: #3 (141,128), #6 (134,143) and #9
-- (139,132) are live.
--
-- p0 also runs cfg=PILL_REPOSITION_ENABLED=false: with no memory and no
-- ally to vote, a fresh brain first moves our back pills to the front.
--
-- Counted from the start, engine ticks:
--   built: every pill p0 builds (square, Chebyshev distance to #7);
--   tank deaths.
-- PASS (the script verdict), on p0's FIRST built pill:
--   bug (basedrop_off): it is more than BY_BASE squares (Chebyshev) from
--     base #7.
--   fix (basedrop_on): it is within BY_BASE squares of base #7, and p0
--     did not die before it.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=9000 bots=0 ai=yesfull gametype=open

local TOKENS = "cfg=PILL_REPOSITION_ENABLED=false;cfg=PANIC_DROP_BASE_GUARD=false"
local WANT   = "bug"          -- "bug" or "fix"
local TAG    = "BASEDROP"

local RUN_END = 6000                  -- engine ticks after the start (60 s)
local AFTER_BUILT = 400               -- watch 4 s more after the first pill
local B7 = { n = 8, x = 140, y = 137 }   -- script n = g04 # + 1
local BY_BASE = 2                        -- PANIC_DROP_BASE_GUARD_RADIUS
local ENEMY = "preset=mast;cfg=TANK_COMBAT_ENABLED=false;noblitz"
local ALLY  = "cfg=TANK_COMBAT_ENABLED=false;noblitz"

-- g04 engine 180880. Script n = g04 # + 1. o = owner seat, 255 = neutral.
-- c = the seat carrying it (given at the start).
local PILLS = {
  [0] = { x = 144, y = 138, o = 0, a = 14 }, { x = 139, y = 141, o = 0, a = 0, c = 0 },
  { x = 120, y = 112, o = 2, a = 15 }, { x = 141, y = 128, o = 3, a = 14 },
  { x = 131, y = 133, o = 3, a = 0, c = 3 }, { x = 122, y = 136, o = 3, a = 15 },
  { x = 134, y = 143, o = 2, a = 12 }, { x = 127, y = 119, o = 3, a = 15 },
  { x = 138, y = 140, o = 3, a = 0, c = 3 }, { x = 139, y = 132, o = 2, a = 12 },
  { x = 146, y = 138, o = 0, a = 15 }, { x = 135, y = 143, o = 3, a = 0, c = 3 },
  { x = 149, y = 123, o = 2, a = 15 }, { x = 133, y = 127, o = 3, a = 15 },
  { x = 142, y = 121, o = 2, a = 15 }, { x = 138, y = 120, o = 3, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 3, 12, 12, 12 }, { 2, 90, 90, 90 }, { 2, 83, 78, 90 }, { 2, 85, 58, 90 },
  { 2, 90, 90, 90 }, { 3, 90, 90, 90 }, { 0, 41, 12, 49 }, { 0, 3, 8, 8 },
  { 3, 90, 90, 90 }, { 2, 90, 51, 90 }, { 2, 71, 36, 76 }, { 2, 90, 90, 90 },
  { 2, 90, 90, 90 }, { 3, 14, 55, 64 }, { 2, 37, 4, 90 }, { 2, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 143, y = 139, dir = 168, armour = 5, shells = 8, mines = 22, trees = 23, team = 1 },
  [1] = { x = 138, y = 141, dir = 119, armour = 30, shells = 0, mines = 0, trees = 0, team = 1 },
  [2] = { x = 135, y = 133, dir = 65, armour = 40, shells = 25, mines = 1, trees = 2, team = 2 },
  [3] = { x = 136, y = 142, dir = 225, armour = 5, shells = 23, mines = 40, trees = 11, team = 2 },
}
local NAMES = { [0] = "HELM Monet", [1] = "HELM Rodin", [2] = "MAST Jet Li", [3] = "MAST Jackie" }

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, first = nil, first_d = nil, built = {}, died = nil, pos = nil }

function on_choose_start(g, p) return (p % 4) + 1 end

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

local function cheb(x, y) return math.max(math.abs(x - B7.x), math.abs(y - B7.y)) end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and (n == 1 or n == 2 or n == 3) then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if p == 1 or p == 2 or p == 3 then return false end
  if phase == "run" and p == 0 then
    g.log(string.format("%s_ORDER t=%d (+%s) %s (%d,%d) d7=%d", TAG, g.tick(), rel(g.tick()),
      tostring(action), x, y, cheb(x, y)))
  end
  return nil
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" or p ~= 0 or A.died then return end
  A.died = g.tick()
  local t = g.tank(0)
  g.log(string.format("%s_TANK_DIED t=%d (+%s) killer=%s cause=%s at=(%s,%s)", TAG,
    g.tick(), rel(g.tick()), tostring(killer), tostring(cause), tostring(t and t.mx), tostring(t and t.my)))
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted or phase ~= "run" or p ~= 0 then return end
  local pl = g.pill(n)
  local x, y = pl and pl.x or -1, pl and pl.y or -1
  local d = cheb(x, y)
  g.log(string.format("%s_BUILT t=%d (+%s) pill #%d at (%d,%d) armour=%d d7=%d", TAG, g.tick(),
    rel(g.tick()), n - 1, x, y, armour, d))
  if armour > 0 then
    A.built[#A.built + 1] = string.format("#%d(%d,%d)d%d", n - 1, x, y, d)
    if not A.first then A.first, A.first_d = g.tick(), d end
  end
end

local function place(g, p)
  local s = TANKS[p]
  g.teleport(p, s.x, s.y, s.dir)
  g.set_boat(p, false); g.set_speed(p, 0)
end

local function hold_enemy(g)
  for _, p in ipairs({ 1, 2, 3 }) do
    local t, s = g.tank(p), TANKS[p]
    if t and not t.dead and (t.mx ~= s.x or t.my ~= s.y) then
      g.teleport(p, s.x, s.y); g.set_speed(p, 0)
    end
  end
end

-- Owners and squares; carried pills go into their tank (only = that seat).
local function set_world(g, only)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    if s.c == nil or s.c == only then
      local cur = g.pill(n)
      if not (cur and cur.in_tank) then
        g.move_pill(n, s.x, s.y)
        local ok, e
        if s.o == 255 then ok, e = g.set_pill_owner(n) else ok, e = g.set_pill_owner(n, s.o) end
        if not ok then g.log(TAG .. " set_pill_owner #" .. i .. " refused: " .. tostring(e)) end
        g.set_pill_armour(n, s.a)
      end
      if s.c ~= nil then
        local ok, e = g.give_pill(s.c, n)
        if not ok then g.log(TAG .. " give_pill #" .. i .. " to p" .. s.c .. " refused: " .. tostring(e)) end
      end
    end
  end
  if only ~= nil then return end
  for i = 0, 15 do
    local b = BASES[i]
    g.set_base_owner(i + 1, b[1], true)
    g.set_base_stock(i + 1, b[2], b[3], b[4])
  end
end

local function spawn(g, p)
  spawned[p] = true
  local u, err = g.spawn_bot({ slot = p, name = NAMES[p], team = TANKS[p].team, start = (p % 4) + 1,
                               init = g.init_tokens(p == 0 and TOKENS or (p == 1 and ALLY or ENEMY)) })
  if u == nil then g.log(TAG .. " spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
end

function on_tick(g, tick)
  frame = frame + 1
  for _, p in ipairs({ 1, 2, 3 }) do
    if not spawned[p] and frame >= 2 * p then spawn(g, p) end
  end
  if frame <= 400 then
    for p, s in pairs(TANKS) do if spawned[p] then g.set_team(p, s.team) end end
  end
  for _, p in ipairs({ 1, 2, 3 }) do if not g.tank(p) then return end end

  if phase == "setup" then
    if frame == 70 or frame == 140 then place(g, 1); place(g, 2); place(g, 3) end
    if frame == 140 then
      for _, p in ipairs({ 1, 2, 3 }) do
        local s = TANKS[p]
        g.set_stocks(p, { armour = s.armour, shells = s.shells, mines = s.mines, trees = s.trees })
      end
      set_world(g)              -- uncarried pills + bases
      set_world(g, 2); set_world(g, 3)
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
    set_world(g, 0)
    local s = TANKS[0]
    g.set_stocks(0, { armour = s.armour, shells = s.shells, mines = s.mines, trees = s.trees })
    place(g, 0)
    A.start = g.tick()
    local b = g.base(B7.n)
    g.log(string.format("%s_START t=%d #7=(%d,%d) o%s p0=(%d,%d) arm=%d carry=%s want=%s",
      TAG, A.start, b.x, b.y, tostring(b.owner), s.x, s.y, s.armour, tostring(m0.pills), WANT))
    phase = "run"
    return
  end

  local rt = tick - A.start
  if not A.died and not m0.dead then
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d (%d,%d) arm=%d sh=%d trees=%d d7=%d", TAG, rt, m0.mx, m0.my,
        m0.armour, m0.shells, m0.trees, cheb(m0.mx, m0.my)))
    end
  end
  local done = A.died or rt >= RUN_END or (A.first and tick - A.first >= AFTER_BUILT)
  if done then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("first=%s d7=%s built=%s died=%s by_base=%d",
    rel(A.first), tostring(A.first_d), table.concat(A.built, ","), rel(A.died), BY_BASE)
  g.log(TAG .. "_RESULT " .. s)
  if not A.first then return false, "p0 built no pill; " .. s end
  if WANT == "fix" then
    if A.died and A.died < A.first then return false, "tank died first; " .. s end
    if A.first_d > BY_BASE then return false, "first pill not by base #7; " .. s end
    return true, s
  end
  if A.first_d <= BY_BASE then return false, "first pill by base #7 (bug not shown); " .. s end
  return true, s
end
