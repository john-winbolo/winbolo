-- shieldfirst_on -- SHIELD_WALL_BEFORE_PAD on for p0 (the FIXED run; the
-- knob's default, so no token). The same script as shieldfirst_off.
-- REFIT pair shieldfirst_off / shieldfirst_on (2026-12-15).
--
-- Andrew, Dec 15 2026, watching arena_videos/hvm14_g03_B.mp4: "We definitely
-- need a refit here. we need to teach the bots the proper way is to build
-- the block FIRST while out of range".
--
-- THE CASE, hvm14 g03 (HELM p0-1 vs MAST p2-3, Chew Toy 3 Corners), debug
-- series winbolo-combined/build/debug_sessions/
-- 20261215_025238_1_hvm14_g03chew_L_part8of11 (engine 83232-83374):
--   p0 drives onto our base #5 (115,140) at armour 0. Pill #15 (111,135),
--   an enemy (p2) pill, reaches the pad (6.4 squares). The shield arm
--   plans the wall (115,139) only once the tank is on the pad (builder.lua
--   base_shield_any_goal), and the first_fire gate (base_shield_v2.lua
--   M.gate, "first_fire wait=25") holds the wall until the pill fires. The
--   pill fires on the tank first. Then "no_rebuild_fit iv=25<40", p0 leaves
--   for base #4 and a pill kills it.
--
-- THE MAP, maps/shieldfirst_on.map (the same file as shieldfirst_off.map), is g03's
-- whole field at engine tick 83232 from part 8's brainrec.btr: terrain, the
-- 16 pills and 16 bases in g03's order, the 4 starts. Made with
-- btr_state.py + g066_map.py (gh_util_tests/tools, not in the tree). Its
-- terrain midpoint is (126,126): no recentre.
--
-- THE STATE, set by this script from the same frame:
--   every pill's square, owner and armour (p1's pill #14 goes to p0); pill
--     #15 (111,135) is p2's, armour 15. An enemy had placed it there just
--     before (it was carried at engine 80200), so it is calm at the start,
--     as here (every pill starts calm).
--   every base's owner and stock: #3 (119,133), #4 (110,138) and #5
--     (115,140) are ours. #5 holds 63 armour, 12 shells.
--   p0 (HELM) at (116,146), 12 squares from #15 and out of every enemy
--     pill's reach: armour ARMOUR0, 0 shells (it must refuel), 0 mines, 20
--     trees (as in g03), builder in the tank. In g03 p0 had armour 0-20
--     near these bases; 20 (Andrew, Dec 15) lets REFUEL_TW_SPF_MIN_ARMOUR
--     (20) pass, the real case.
--
-- STAGED, NOT COPIED: p0's start square (g03's p0 was already inside #15's
-- reach, losing armour, before it reached the pad); our p1 (not spawned);
-- memory (every brain starts fresh); speeds (all start still); shells in
-- the air.
--
-- THE ENEMY TANKS p2 and p3 stand on their own far bases (#10 and #14) and
-- never fire: preset=mast with cfg=TANK_COMBAT_ENABLED=false, put back on
-- their square every tick, cannot die, every enemy builder order refused.
-- They are there because they own the pills. Only the pills shoot at p0.
--
-- Counted from the start, engine ticks:
--   reach: the first tick p0 is within the pill's reach of #15 (8 squares +
--     the 0.71 pad offset, goals.lua refuel_single_pill_free's thresh);
--   wall: the first wall our builder builds within 2 squares of #4 or #5;
--   hits: pill hits on p0 (by pill), and those on a base square;
--   drink: the first tick p0's armour or shells go up on #4 or #5;
--   builder and tank deaths.
--   pad_in: the first tick p0 sits on the base it first drinks at;
--   hits15: pill #15's hits on p0 before that first drink;
--   full: the first tick p0's armour is FULL_ARMOUR (refuel complete).
-- PASS (the script verdict; Andrew, Dec 15: armour 20, "one or two shots
-- to get in to position is ok"):
--   bug (shieldfirst_off): p0 entered #15's reach and sat on the base with
--     no wall up yet (or none), and pill #15 hit it.
--   fix (shieldfirst_on): the wall stood before p0 sat on the base it drank
--     at, pill #15 hit p0 at most twice before the drink, p0 did not die,
--     and the refuel completed (armour FULL_ARMOUR).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=9000 bots=0 ai=yesfull gametype=open
-- GATE: print2=SHIELD_WALL_FIRST_START,SHIELD_WALL_FIRST_UP,SHIELD_WALL_FIRST_END.*outcome=refuelled

local TOKENS = ""
local WANT   = "fix"          -- "bug" or "fix"
local TAG    = "SHIELDFIRST"
local ARMOUR0 = 20
local FULL_ARMOUR = 40
local AFTER_FULL = 300

local RUN_END = 8000                  -- engine ticks after the start (80 s)
local AFTER_DRINK = 1000              -- fix: watch 10 s more after the first drink
local P15 = { n = 16, x = 111, y = 135 }   -- script n = g03 # + 1
local REACH = 8 + 0.7071                   -- PILL_FIRE_RANGE + REFUEL_PAD_TANK_OFFSET
local PADS = { [5] = { 110, 138 }, [6] = { 115, 140 } }   -- script n -> square (#4, #5)
local ENEMY = "preset=mast;cfg=TANK_COMBAT_ENABLED=false;noblitz"

-- g03 engine 83232. Script n = g03 # + 1. o = owner seat (p1's are p0's).
local PILLS = {
  [0] = { x = 127, y = 119, o = 2, a = 15 }, { x = 135, y = 113, o = 2, a = 15 },
  { x = 129, y = 130, o = 0, a = 15 }, { x = 133, y = 124, o = 2, a = 0 },
  { x = 124, y = 140, o = 3, a = 14 }, { x = 119, y = 126, o = 3, a = 15 },
  { x = 125, y = 119, o = 3, a = 15 }, { x = 107, y = 129, o = 2, a = 15 },
  { x = 114, y = 115, o = 3, a = 15 }, { x = 115, y = 127, o = 2, a = 15 },
  { x = 117, y = 139, o = 0, a = 14 }, { x = 139, y = 135, o = 2, a = 15 },
  { x = 128, y = 134, o = 2, a = 15 }, { x = 127, y = 140, o = 2, a = 15 },
  { x = 125, y = 131, o = 0, a = 14 }, { x = 111, y = 135, o = 2, a = 15 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 2, 32, 49, 72 }, { 2, 18, 90, 90 }, { 2, 32, 4, 32 }, { 0, 90, 90, 90 },
  { 0, 90, 8, 90 }, { 0, 63, 12, 90 }, { 3, 4, 4, 4 }, { 3, 4, 4, 4 },
  { 2, 54, 36, 90 }, { 2, 71, 90, 90 }, { 2, 90, 90, 90 }, { 3, 68, 32, 37 },
  { 3, 53, 40, 67 }, { 3, 90, 90, 90 }, { 2, 90, 90, 90 }, { 3, 64, 36, 78 },
}
local TANKS = {
  [0] = { x = 116, y = 146, dir = 0, armour = ARMOUR0, shells = 0, mines = 0, trees = 20, team = 1 },
  [2] = { x = 137, y = 112, dir = 64, armour = 40, shells = 40, mines = 0, trees = 0, team = 2 },
  [3] = { x = 133, y = 119, dir = 64, armour = 40, shells = 40, mines = 0, trees = 0, team = 2 },
}
local NAMES = { [0] = "HELM Monet", [2] = "MAST Jet Li", [3] = "MAST Jackie" }

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, reach = nil, wall = nil, wall_sq = nil, hits = 0, pad_hits = 0, by = {},
            drink = nil, drink_at = nil, died = nil, lgm_dead = 0, last_arm = nil, last_sh = nil,
            pos = nil, pad_in = nil, pad_first = {}, hits15 = 0, full = nil }

function on_choose_start(g, p) return (p % 4) + 1 end

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end
local function pad_of(mx, my)
  for n, s in pairs(PADS) do if s[1] == mx and s[2] == my then return n end end
  return nil
end
local function near_pad(x, y)
  for _, s in pairs(PADS) do
    if math.max(math.abs(x - s[1]), math.abs(y - s[2])) <= 2 then return true end
  end
  return false
end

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
  local on_pad = t and pad_of(t.mx, t.my)
  A.hits = A.hits + 1
  if on_pad then A.pad_hits = A.pad_hits + 1 end
  local k = pill and ("#" .. (pill - 1)) or ("seat" .. tostring(attacker))
  A.by[k] = (A.by[k] or 0) + 1
  if pill == P15.n and not A.drink then A.hits15 = A.hits15 + 1 end
  game.log(string.format("%s_HIT t=%d (+%s) %s %s amount=%s at=(%s,%s) on_pad=%s armour=%s wall=%s", TAG,
    game.tick(), rel(game.tick()), k, tostring(cause), tostring(amount), tostring(t and t.mx),
    tostring(t and t.my), tostring(on_pad ~= nil), tostring(t and t.armour), rel(A.wall)))
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" or p ~= 0 or A.died then return end
  A.died = g.tick()
  local t = g.tank(0)
  g.log(string.format("%s_TANK_DIED t=%d (+%s) killer=%s cause=%s at=(%s,%s) wall=%s reach=%s", TAG,
    g.tick(), rel(g.tick()), tostring(killer), tostring(cause), tostring(t and t.mx), tostring(t and t.my),
    rel(A.wall), rel(A.reach)))
end

function on_built(g, p, action, x, y, scripted)
  if p ~= 0 or scripted or phase ~= "run" then return end
  local t = g.tank(0)
  if action == "building" and near_pad(x, y) and not A.wall then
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
    local p = g.pill(P15.n)
    g.log(string.format("%s_START t=%d frame=%d #15=(%d,%d) o%d a%d p0=(%d,%d) arm=%d tokens=%s want=%s", TAG,
      A.start, frame, p.x, p.y, p.owner, p.armour, s.x, s.y, s.armour, TOKENS, WANT))
    A.last_arm, A.last_sh = s.armour, s.shells
    phase = "run"
    return
  end

  local rt = tick - A.start
  if not A.died and not m0.dead then
    local d = math.sqrt((m0.mx - P15.x) ^ 2 + (m0.my - P15.y) ^ 2)
    if not A.reach and d <= REACH then
      A.reach = tick
      g.log(string.format("%s_REACH t=%d (+%d) p0=(%d,%d) dist=%.2f arm=%d wall=%s", TAG, tick, rt,
        m0.mx, m0.my, d, m0.armour, rel(A.wall)))
    end
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      local b = g.builder(0)
      g.log(string.format("%s_POS +%d (%d,%d) arm=%d sh=%d trees=%d d15=%.2f lgm=%s", TAG, rt, m0.mx, m0.my,
        m0.armour, m0.shells, m0.trees, d, tostring(b and b.state)))
    end
    local pn = pad_of(m0.mx, m0.my)
    if pn and not A.pad_first[pn] then A.pad_first[pn] = tick end
    if pn and not A.pad_in then
      A.pad_in = tick
      g.log(string.format("%s_ON_PAD t=%d (+%d) base#%d arm=%d wall=%s", TAG, tick, rt, pn - 1, m0.armour,
        rel(A.wall)))
    end
    local up = m0.armour > (A.last_arm or 99) or m0.shells > (A.last_sh or 99)
    if up and pn and not A.drink then
      A.drink, A.drink_at = tick, pn - 1
      A.drink_pad_in = A.pad_first[pn]
      g.log(string.format("%s_DRANK t=%d (+%d) base#%d arm=%d sh=%d wall=%s", TAG, tick, rt, pn - 1,
        m0.armour, m0.shells, rel(A.wall)))
    end
    if A.drink and not A.full and m0.armour >= FULL_ARMOUR then
      A.full = tick
      g.log(string.format("%s_FULL t=%d (+%d) base=%s arm=%d sh=%d", TAG, tick, rt, tostring(pn and pn - 1),
        m0.armour, m0.shells))
    end
    A.last_arm, A.last_sh = m0.armour, m0.shells
  end
  if rt % 500 == 0 then
    local b = g.builder(0)
    g.log(string.format("%s_STATE +%d p0=(%d,%d) arm=%d sh=%d trees=%d lgm=%s", TAG, rt, m0.mx, m0.my,
      m0.armour, m0.shells, m0.trees, tostring(b and b.state)))
  end
  local done = A.died or rt >= RUN_END or (A.full and tick - A.full >= AFTER_FULL)
    or (WANT == "bug" and A.drink and tick - A.drink >= AFTER_DRINK)
  if done then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local by = {}
  for k, v in pairs(A.by) do by[#by + 1] = k .. "x" .. v end
  table.sort(by)
  local wall_first = A.wall ~= nil and (A.reach == nil or A.wall <= A.reach)
  local pad = A.drink_pad_in or A.pad_in
  local wall_pad = A.wall ~= nil and pad ~= nil and A.wall <= pad
  local s = string.format("reach=%s wall=%s%s wall_first=%s pad_in=%s wall_before_pad=%s hits=%d hits15_pre=%d pad_hits=%d by=%s drink=%s@%s full=%s died=%s lgm_dead=%d tokens=%s",
    rel(A.reach), rel(A.wall), A.wall_sq or "", tostring(wall_first), rel(pad), tostring(wall_pad), A.hits,
    A.hits15, A.pad_hits, #by > 0 and table.concat(by, ",") or "none", rel(A.drink),
    A.drink_at and ("#" .. A.drink_at) or "-", rel(A.full), rel(A.died), A.lgm_dead, TOKENS)
  g.log(TAG .. "_RESULT " .. s)
  if WANT == "fix" then
    if A.died then return false, "tank died; " .. s end
    if not A.drink then return false, "no drink at #4 or #5; " .. s end
    if not wall_pad then return false, "no wall before the tank sat on the base; " .. s end
    if A.hits15 > 2 then return false, "more than 2 hits from #15 before the refuel; " .. s end
    if not A.full then return false, "refuel did not complete; " .. s end
    return true, s
  end
  if not A.reach then return false, "tank never entered the reach (bug not shown); " .. s end
  if not pad or wall_pad then return false, "no base before the wall (bug not shown); " .. s end
  if (A.by["#15"] or 0) == 0 then return false, "no hit from #15 (bug not shown); " .. s end
  return true, s
end
