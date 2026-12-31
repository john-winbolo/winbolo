-- g31b0_flee_off -- HAUL_FLEE_NEAR_BASE false for p0-1 (the BEFORE run).
-- REFIT pair g31b0_flee_off / g31b0_flee_on (2026-12-14):
--   Andrew: "why in the world would bot0 tick 5309 flee to base #12 (which
--   is even straight up occupied!) when 4 and 5 are so much closer???"
--   HAUL_FLEE_NEAR_BASE (haul_avoid.lua M.flee_pick): a pill that already
--     fires on our own square counts on a route square only when that
--     square is nearer to it; on equal route score the lower cost wins (+
--     ALLY_CLAIMED_REFUEL_PENALTY per ally on the pad or claiming it); the
--     current base is kept only within REFUEL_BASE_STICK_MARGIN.
--
-- THE CASE, hvm12 g31 (HELM p0-1 vs MAST p2-3, Chew Toy 3 Corners, seed
-- 12147131), debug session
-- winbolo-combined/build/debug_sessions/20261214_194648_1_hvm12_g31chew_L_part1of12:
--   brain t=4903: p0 at (121,133), armour 15, pills #2 and #3 aboard, its
--   builder dead. HAUL_FLEE_BASE pick=#12@(112,115) route=0 cost=153 over
--   #4@(110,138) route=1 cost=117. The one bad square on the #4 route was
--   (120,133), 8.0 from hostile pill #13 (128,133); p0 stood at 7.0 from
--   it. From t=5050 both routes scored 0 and #12 stayed kept on the tie.
--   p0 passed 1 square from #4 at t=5175 and drove on to #12; ally p1 sat
--   on #12 from about t=5275.
--
-- THE MAP, maps/g31b0_flee_off.map (the other map is the same file), is
-- g31's whole field at engine tick 9800 (brain t=4900) from the session's
-- brainrec.btr. Made with btr_state.py + g066_map.py (gh_util_tests/tools,
-- not in the tree). Its terrain midpoint is (126,126): no recentre.
--
-- THE STATE, set by this script from the same frame: every pill's owner and
-- armour, every base's owner and stocks, each tank's square, facing and
-- stocks:
--   p0 (ours)  (121,133) HELM, a15 s15 m40 t12, pills #2 #3 aboard, builder dead
--   p1 (ours)  (121,119) HELM, a15 s13 m40 t8, pill #15 aboard
--   p2 (enemy) (117,146) preset=mast, a40 s21 m0 t22
--   p3 (enemy) (136,141) preset=mast, a30 s25 m2 t18
--   #13 (128,133) p3 armour 15; #14 (132,139) p3 armour 0.
-- p0's builder is killed at the start and again each time he lands, so p0
-- stays without a builder (as in g31).
--
-- NOT COPIED: what each brain remembers (all start fresh); positions inside
-- a square; tank speeds; pill anger; other builders; the game clock.
-- CHANGED, THE COVER PILL: g31's first wrong pick was a route accident
-- (the #4 route's first square at 8.0 from #13, the tank at 7.0). A fresh
-- brain's path does not repeat it, so the arena makes the same first pick
-- another way: pill #0 (g31: dead, neutral, (111,126)) starts at (114,142),
-- owned by p3 with armour 15, over the #4 and #5 pads and out of reach of
-- p0's square and the #12 route. At +100 the script puts it back as g31
-- had it. From then both routes are clean and #4 is the cheaper base: the
-- g31 state of brain t=5050 to 5750, where #12 stayed kept on the tie.
-- The first half (a pill already on us) is in test_haul_flee_near_base.lua.
-- CHANGED: base #3 (119,133) starts with no stocks. In g31 p0's memory had
-- it blocked (BLOCK set (119,133) until=5785 src=base_shield_angry_skip), so
-- the g31 refuel and flee lists did not hold it.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min). The arena start (+0) is
-- g31's brain t=4900.
--
-- RESULT (logged, G31B0F_RESULT): the first tick p0 stands on #4 / #5 /
-- #12, p0's closest approach to #4 / #5 (squares), p0's armour. The pick lines are print2 in the
-- debug session (HAUL_FLEE_BASE, HAUL_FLEE_NEAR, REFUEL_STICK).
-- This BEFORE run shows the bad pick: PASS here = p0 comes within 2
-- squares of #4 or #5 and does not refuel there (the script verdict).
--
-- GATE: ticks=2400 bots=0 ai=yesfull gametype=tournament
-- GATE: print2=HAUL_FLEE_BASE\st=\d+\spick=#12@
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only g31b0_flee_off --run-skipped

local TOKENS = "cfg=HAUL_FLEE_NEAR_BASE=false"
local RUN_END = 2000              -- engine ticks after the start
local TAG = "G31B0F"
local WANT_NEAR = false

-- g31 engine tick 9800. Pills and bases in the map's order (script n =
-- g31 # + 1). Owner 255 = neutral.
local PILL_ARMOUR = { [0] = 0, 1, 0, 0, 15, 13, 15, 11, 14, 15, 12, 15, 0, 15, 0, 0 }
local PILL_OWNER  = { [0] = 255, 255, 0, 0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 3, 3, 1 }
local CARRY = { [2] = 0, [3] = 0, [15] = 1 }   -- g31 pill # -> carrier seat
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 3, 90, 90, 90 }, { 0, 90, 90, 90 }, { 1, 90, 90, 90 }, { 0, 90, 90, 90 },
  { 0, 90, 62, 62 }, { 0, 84, 88, 90 }, { 3, 90, 71, 90 }, { 3, 74, 39, 88 },
  { 2, 90, 90, 90 }, { 2, 87, 90, 90 }, { 2, 90, 90, 90 }, { 1, 90, 90, 90 },
  { 1, 67, 82, 58 }, { 3, 90, 90, 90 }, { 2, 90, 90, 90 }, { 1, 90, 90, 90 },
}
local COVER, COVER_AT, COVER_HOME, COVER_END = 0, { 114, 142 }, { 111, 126 }, 100
local PADS = { [4] = { 110, 138 }, [5] = { 115, 140 }, [12] = { 112, 115 } }
local TANKS = {
  [0] = { x = 121, y = 133, dir = 71, armour = 15, shells = 15, mines = 40, trees = 12, team = 1, tok = TOKENS },
  [1] = { x = 121, y = 119, dir = 253, armour = 15, shells = 13, mines = 40, trees = 8, team = 1, tok = TOKENS },
  [2] = { x = 117, y = 146, dir = 200, armour = 40, shells = 21, mines = 0, trees = 22, team = 2, tok = "preset=mast" },
  [3] = { x = 136, y = 141, dir = 220, armour = 30, shells = 25, mines = 2, trees = 18, team = 2, tok = "preset=mast" },
}
local NAMES = { [0] = "HELM Jagger", [1] = "HELM Bowie", [2] = "MAST Elvis", [3] = "MAST Prince" }

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, pad_at = {}, close = {}, arm0 = 15, arm_max = 15, arm_on_near = nil, kills = {} }

function on_choose_start(g, p) return (p % 4) + 1 end

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

local function place(g, p)
  local s = TANKS[p]
  g.teleport(p, s.x, s.y, s.dir)
  g.set_boat(p, false); g.set_speed(p, 0)
end

local function set_world(g)
  for i = 0, 15 do
    if CARRY[i] == nil then
      g.set_pill_armour(i + 1, PILL_ARMOUR[i])
      if PILL_OWNER[i] == 255 then g.set_pill_owner(i + 1) else g.set_pill_owner(i + 1, PILL_OWNER[i]) end
    end
  end
  for i, p in pairs(CARRY) do g.give_pill(p, i + 1) end
  -- THE COVER PILL (see the header): pill #0 over the #4 and #5 pads.
  g.move_pill(COVER + 1, COVER_AT[1], COVER_AT[2])
  g.set_pill_owner(COVER + 1, 3)
  g.set_pill_armour(COVER + 1, 15)
  for i = 0, 15 do
    local b = BASES[i]
    g.set_base_owner(i + 1, b[1], true)
    g.set_base_stock(i + 1, b[2], b[3], b[4])
  end
  -- Base #3 (119,133): p0's memory had it blocked (base_shield_angry_skip,
  -- until brain t=5785). A fresh brain has no such memory: empty its stocks
  -- so p0 does not refuel there either.
  g.set_base_stock(3 + 1, 0, 0, 0)
  for p = 0, 3 do
    local s = TANKS[p]
    g.set_stocks(p, { armour = s.armour, shells = s.shells, mines = s.mines, trees = s.trees })
  end
end

local function spawn(g, p)
  spawned[p] = true
  local s = TANKS[p]
  local u, err = g.spawn_bot({ slot = p, name = NAMES[p], team = s.team, start = (p % 4) + 1,
                               init = g.init_tokens(s.tok) })
  if u == nil then g.log(TAG .. " spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
end

local function kill_builder(g)
  local ok, err = g.kill_lgm(0, nil, true)
  g.log(string.format("%s p0 builder kill tick %d (+%s) ok=%s %s", TAG, g.tick(), rel(g.tick()),
    tostring(ok), tostring(err or "")))
end

function on_lgm_landed(g, p, mx, my, scripted)
  if phase ~= "run" or p ~= 0 then return end
  kill_builder(g)
end

function on_tank_killed(g, p, killer, cause)
  if phase ~= "run" then return end
  A.kills[#A.kills + 1] = string.format("p%d+%s", p, rel(g.tick()))
  g.log(string.format("%s tank killed tick %d (+%s) p%d killer=%s cause=%s",
    TAG, g.tick(), rel(g.tick()), p, tostring(killer), tostring(cause)))
end

local function watch(g, tick)
  local t = g.tank(0)
  if not t then return end
  for id, s in pairs(PADS) do
    if t.mx == s[1] and t.my == s[2] and not A.pad_at[id] then
      A.pad_at[id] = tick - A.start
      g.log(string.format("%s p0 on #%d tick %d (+%d) a%s", TAG, id, tick, tick - A.start, tostring(t.armour)))
    end
  end
  for id, s in pairs(PADS) do
    local d = math.max(math.abs(t.mx - s[1]), math.abs(t.my - s[2]))
    if not A.close[id] or d < A.close[id] then A.close[id] = d end
  end
  if (t.armour or 0) > A.arm_max then A.arm_max = t.armour end
  if (A.pad_at[4] or A.pad_at[5]) and (t.armour or 0) > A.arm0 and not A.arm_on_near then
    A.arm_on_near = tick - A.start
    g.log(string.format("%s p0 armour up on a near base tick %d (+%d) a%s", TAG, tick, tick - A.start,
      tostring(t.armour)))
  end
end

function on_tick(g, tick)
  frame = frame + 1
  for p = 0, 3 do
    if not spawned[p] and frame >= 2 * (p + 1) then spawn(g, p) end
  end
  if frame <= 400 then
    for p = 0, 3 do if spawned[p] then g.set_team(p, TANKS[p].team) end end
  end
  for p = 0, 3 do if not g.tank(p) then return end end

  if phase == "setup" then
    if frame == 70 or frame == 140 then for p = 0, 3 do place(g, p) end end
    if frame == 150 then
      for p = 0, 3 do place(g, p) end
      set_world(g)
      A.start = tick
      phase = "run"
      kill_builder(g)
      g.log(string.format("%s start tick %d frame %d tokens=%s", TAG, A.start, frame, TOKENS))
    end
    return
  end

  local rt = tick - A.start
  if rt == COVER_END then
    g.move_pill(COVER + 1, COVER_HOME[1], COVER_HOME[2])
    g.set_pill_owner(COVER + 1)
    g.set_pill_armour(COVER + 1, PILL_ARMOUR[COVER])
    g.log(string.format("%s cover pill #%d back to (%d,%d) neutral a%d tick %d (+%d)", TAG, COVER,
      COVER_HOME[1], COVER_HOME[2], PILL_ARMOUR[COVER], tick, rt))
  end
  watch(g, tick)
  if rt % 100 == 0 then
    local t = g.tank(0)
    if t then
      g.log(string.format("%s state +%d p0 (%s,%s) a%s s%s goal=%s", TAG, rt, tostring(t.mx), tostring(t.my),
        tostring(t.armour), tostring(t.shells), tostring(A.goal)))
    end
  end
  if rt >= RUN_END then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

local function first(id) return A.pad_at[id] and ("+" .. A.pad_at[id]) or "-" end

VERDICT_CHECK = function(g)
  local s = string.format("on#4=%s on#5=%s on#12=%s closest#4=%s closest#5=%s armour_up_near=%s arm_max=%d kills=[%s] tokens=%s",
    first(4), first(5), first(12), tostring(A.close[4]), tostring(A.close[5]),
    A.arm_on_near and ("+" .. A.arm_on_near) or "-", A.arm_max, table.concat(A.kills, ","), TOKENS)
  g.log(TAG .. "_RESULT " .. s)
  if WANT_NEAR then
    -- p0 refuels on #4 / #5, and not after a stop on #12.
    local n = math.min(A.pad_at[4] or 1e9, A.pad_at[5] or 1e9)
    return (A.arm_on_near ~= nil and (not A.pad_at[12] or A.pad_at[12] > n)) and true or false, s
  end
  -- BEFORE: p0 comes within 2 squares of #4 or #5 and does not refuel there.
  local near = math.min(A.close[4] or 99, A.close[5] or 99) <= 2
  return (near and A.arm_on_near == nil) and true or false, s
end
