-- g31p1_steal_on -- STEAL_KEEP_NEAR_DEAD and REFUEL_BEFORE_NEW_TAKE true
-- for p0-1 (the FIXED run). Same map, state and staging as _off.
-- REFIT video pair g31p1_steal_off / g31p1_steal_on for the 2026-12-14 fixes:
--   STEAL_KEEP_NEAR_DEAD: a holder whose pill is nearly dead (pill HP <=
--     TANK_FINISH_MAX_HP, our shells cover it, tank inside
--     ATTACK_PILL_RANGE) says no to an ally's steal request.
--   REFUEL_BEFORE_NEW_TAKE: a NEW attack_pill take (a pool-6 pick or a
--     blitz join) on a pill that is not near dead (HP >
--     FINISH_RUN_MAX_ARMOUR) waits while our armour is below ARMOUR_COMBAT
--     and a safe base of ours is no farther than the pill. The brain logs
--     REFUEL_FIRST_LEAK when a take starts anyway; the _on gate forbids it.
--   HARDLINE_AIM_NEAR_DEAD: kill_hardline on a pill with 1..
--     FINISH_RUN_MAX_ARMOUR health aims like the finish run: it faces the
--     pill and fires only when the shell line passes within
--     SUICIDE_AIM_HIT_HALF_TILES (0.4) of its centre.
--
-- THE CASE, hvm12 g31 (HELM p0-1 vs MAST p2-3, Chew Toy 3 Corners, seed
-- 12147131), debug session winbolo-combined/build/debug_sessions/
-- 20261214_194648_1_hvm12_g31chew_L_part1of12:
--   brain t=3322: p1's shells bring neutral pill #1 (111,127) to 1 HP. p1
--   is about 9 tiles away (112,118), armour 20, shells 27.
--   t=3350: p0 (blitz charge on #3, armour 40) sends a steal request for
--   #1 (est cost 65). t=3351: p1 accepts on cost only (65 < our 168) and
--   drops #1 with 1 HP left. p0 never goes for #1 (yield released t=3411,
--   p0 stays on #3).
--   t=3397: p1 starts a new take on #15 (119,120), HP 14, at armour 20,
--   with its own base #12 (112,115) 3 tiles away.
--   #1 stays at 1 HP until t=5760.
--
-- THE MAP, maps/g31p1_steal_off.map (the _on map is the same file), is
-- g31's whole field at engine tick 6660 (brain t=3330) from the session's
-- brainrec.btr: terrain, the 16 pills and 16 bases in g31's order, the 4
-- starts. Made with btr_state.py + g066_map.py (gh_util_tests/tools, not in
-- the tree). Its terrain midpoint is (126,126): no recentre.
--
-- THE STATE, set by this script from the same frame (btr + player jsonl):
--   #1 (111,127) neutral, armour 1; #0 (111,126) neutral, armour 0 (dead)
--   #15 (119,120) neutral, armour 14; #3 (120,133) neutral, armour 15
--   base #12 (112,115) ours (p1)
--   p0 (ours)  (115,140) HELM, a40 s30 m40 t12, carries #2 (g31: blitz on #3)
--   p1 (ours)  (112,118) HELM, a20 s27 m40 t14 (g31: attack_pill #1)
--   p2 (enemy) (134,134) preset=mast, a35 s14 m0 t6
--   p3 (enemy) (133,133) preset=mast, a30 s4 m0 t14, carries #13 and #14
-- STAGED: at +20 engine ticks p0 is moved to (108,129), 2-3 tiles from #1.
-- In g31 p0 asked for #1 from about 12 tiles away with a low cost guess;
-- fresh brains price #1 higher from there and do not ask. Near #1, p0's
-- cost is low, so it sends the same request and p1 accepts it (brain
-- t=177-179). Nothing else is scripted after the start: no pill anger,
-- health or damage.
--
-- NOT COPIED: what each brain remembers (all start fresh); positions inside
-- a square; tank speeds (all start still); pill anger; builders (all start
-- in the tank); the game clock (g31 was about 1 min 7 s in).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- RESULT (logged, G31P1_RESULT): #1 and #15 armour and owner over time,
-- and each tank's state every 100 ticks. The brain checks are the GATE
-- print2 lines of the _on arena. This FIXED run must keep #1 (STEAL_REPLY
-- ... str [near_dead_keep], no accept) and reject a new take at armour
-- below 30 with a safe base nearer (REFUEL_FIRST). Every p1 shot at #1
-- passes within 0.4 tile (HARDLINE_AIM_FIRE, no HARDLINE_OFFAXIS_FIRE), and
-- the script verdict needs #1 killed by p1's FIRST shell (dead within
-- SHELL_ONE_LIFE engine ticks of that shot).
--
-- GATE: ticks=5600 bots=0 ai=yesfull gametype=tournament
-- GATE: print2=STEAL_REPLY.*pill=#1\s.*str\s\[near_dead_keep\],REFUEL_FIRST,HARDLINE_AIM_FIRE.*pill=\(111.127\)
-- GATE: print2_not=steal:\saccepted\sp0's\srequest\sfor\spill\s#1\s,HARDLINE_OFFAXIS_FIRE.*pill=\(111.127\),REFUEL_FIRST_LEAK

local TOKENS = "cfg=STEAL_KEEP_NEAR_DEAD=true;cfg=REFUEL_BEFORE_NEW_TAKE=true;cfg=HARDLINE_AIM_NEAR_DEAD=true"
local RUN_END = 5000                  -- engine ticks after the start (50 s)
local P1N, P15N = 2, 16               -- script n = g31 # + 1
local TAG = "G31P1"
-- A shell's whole flight, engine ticks: life byte about 51 at the shot, -1
-- every 2 engine ticks (brainrec.btr shell records, runs f1/f2).
local SHELL_ONE_LIFE = 104
local STAGE_P0_AT = 20                -- engine ticks after the start (brain t +10)
local STAGE_P0 = { x = 108, y = 129, dir = 32 }

-- g31 engine tick 6660. Pills and bases in the map's order (script n =
-- g31 # + 1). o = owner seat (nil = neutral), carry = the seat that holds it.
local PILLS = {
  [0] = { a = 0 },   -- (111,126) neutral
  [1] = { a = 1 },   -- (111,127) neutral
  [2] = { o = 0, a = 0, carry = 0 },   -- carried
  [3] = { a = 15 },   -- (120,133) neutral
  [4] = { a = 15 },   -- (141,126) neutral
  [5] = { a = 13 },   -- (141,125) neutral
  [6] = { a = 15 },   -- (139,122) neutral
  [7] = { a = 11 },   -- (126,111) neutral
  [8] = { a = 14 },   -- (125,111) neutral
  [9] = { a = 15 },   -- (122,113) neutral
  [10] = { a = 12 },   -- (126,141) neutral
  [11] = { a = 15 },   -- (127,141) neutral
  [12] = { a = 15 },   -- (130,139) neutral
  [13] = { o = 3, a = 0, carry = 3 },   -- carried
  [14] = { o = 3, a = 0, carry = 3 },   -- carried
  [15] = { a = 14 },   -- (119,120) neutral
}
local BASES = {   -- owner, armour, shells, mines
  [0] = { 3, 90, 90, 90 }, { 0, 90, 90, 90 }, { 1, 90, 90, 90 }, { 0, 90, 90, 90 }, { 0, 90, 58, 58 }, { 0, 80, 84, 90 }, { 3, 90, 67, 90 }, { 3, 90, 90, 90 }, { 2, 90, 90, 90 }, { 2, 83, 90, 90 }, { 2, 90, 90, 90 }, { 1, 90, 90, 90 }, { 1, 63, 78, 54 }, { 3, 90, 90, 90 }, { 2, 90, 90, 90 }, { 1, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 115, y = 140, dir = 25, armour = 40, shells = 30, mines = 40, trees = 12, team = 1, tok = TOKENS },
  [1] = { x = 112, y = 118, dir = 206, armour = 20, shells = 27, mines = 40, trees = 14, team = 1, tok = TOKENS },
  [2] = { x = 134, y = 134, dir = 245, armour = 35, shells = 14, mines = 0, trees = 6, team = 2, tok = "preset=mast" },
  [3] = { x = 133, y = 133, dir = 134, armour = 30, shells = 4, mines = 0, trees = 14, team = 2, tok = "preset=mast" },
}
local NAMES = { [0] = "HELM Monet", [1] = "HELM Warhol", [2] = "MAST Jet Li", [3] = "MAST Jackie" }

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, died = nil, died15 = nil, last = {}, p1sh = nil, p1shots = 0, shot_ticks = {} }

function on_choose_start(g, p) return (p % 4) + 1 end

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

local function place(g, p)
  local s = TANKS[p]
  g.teleport(p, s.x, s.y, s.dir)
  g.set_boat(p, false); g.set_speed(p, 0)
end

local function set_world(g)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    if s.carry then
      local ok, e = g.give_pill(s.carry, n)
      if not ok then g.log(TAG .. " give_pill #" .. i .. " refused: " .. tostring(e)) end
    elseif s.o then
      local ok, e = g.set_pill_owner(n, s.o)
      if not ok then g.log(TAG .. " set_pill_owner #" .. i .. " refused: " .. tostring(e)) end
      g.set_pill_armour(n, s.a)
    else
      g.set_pill_armour(n, s.a)
    end
  end
  for i = 0, 15 do
    local b = BASES[i]
    g.set_base_owner(i + 1, b[1], true)
    g.set_base_stock(i + 1, b[2], b[3], b[4])
  end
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

function on_pill_placed(g, n, p, armour, scripted)
  if scripted or phase ~= "run" then return end
  local pl = g.pill(n)
  g.log(string.format("%s placed tick %d (+%s) pill %d (g31 #%d) by p%d at (%s,%s) armour %d",
    TAG, g.tick(), rel(g.tick()), n, n - 1, p, tostring(pl and pl.x), tostring(pl and pl.y), armour))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if scripted or phase ~= "run" then return end
  g.log(string.format("%s builder died tick %d (+%s) p%d at (%d,%d) killer=%s",
    TAG, g.tick(), rel(g.tick()), p, mx, my, tostring(killer)))
end

function on_tank_killed(g, p, killer, cause)
  if phase ~= "run" then return end
  g.log(string.format("%s tank killed tick %d (+%s) p%d killer=%s cause=%s",
    TAG, g.tick(), rel(g.tick()), p, tostring(killer), tostring(cause)))
end

local function watch_pill(g, tick, n)
  local p = g.pill(n)
  local a = p and p.armour or -1
  local o = p and p.owner
  local key = string.format("a%d o%s t%s", a, tostring(o), tostring(p and p.in_tank))
  if key ~= A.last[n] then
    A.last[n] = key
    g.log(string.format("%s #%d tick %d (+%d) armour=%d owner=%s in_tank=%s at=(%s,%s)",
      TAG, n - 1, tick, tick - A.start, a, tostring(o), tostring(p and p.in_tank),
      tostring(p and p.x), tostring(p and p.y)))
  end
  if p and not p.in_tank and a == 0 then
    if n == P1N and not A.died then A.died = tick - A.start end
    if n == P15N and not A.died15 then A.died15 = tick - A.start end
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
      local fp = g.pill(P1N)
      g.log(string.format("%s start tick %d frame %d #1=(%d,%d) a%d o%s",
        TAG, A.start, frame, fp.x, fp.y, fp.armour, tostring(fp.owner)))
      phase = "run"
    end
    return
  end

  local rt = tick - A.start
  if rt == STAGE_P0_AT then
    -- STAGED: p0 joins once p1 holds #1 (see STAGED in the header).
    g.teleport(0, STAGE_P0.x, STAGE_P0.y, STAGE_P0.dir)
    g.set_speed(0, 0)
    g.log(string.format("%s staged p0 tick %d (+%d) at (%d,%d)", TAG, tick, rt, STAGE_P0.x, STAGE_P0.y))
  end
  -- p1's shots while #1 stands (a shell count drop = one shot).
  local t1 = g.tank(1)
  if t1 and not A.died then
    if A.p1sh and t1.shells < A.p1sh then
      A.p1shots = A.p1shots + (A.p1sh - t1.shells)
      A.shot_ticks[#A.shot_ticks + 1] = "+" .. rt
      g.log(string.format("%s p1 shot tick %d (+%d) shells %d -> %d", TAG, tick, rt, A.p1sh, t1.shells))
    end
    A.p1sh = t1.shells
  end
  watch_pill(g, tick, P1N)
  watch_pill(g, tick, P15N)
  if rt % 100 == 0 then
    for p = 0, 3 do
      local t, b = g.tank(p), g.builder(p)
      if t then
        g.log(string.format("%s state +%d p%d (%s,%s) a%s s%s b=%s", TAG, rt, p, tostring(t.mx), tostring(t.my),
          tostring(t.armour), tostring(t.shells), tostring(b and b.state)))
      end
    end
  end
  if rt >= RUN_END then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("p1_died=%s p15_died=%s p1_shots_before_p1_died=%d at=%s tokens=%s",
    A.died and ("+" .. A.died) or "no", A.died15 and ("+" .. A.died15) or "no",
    A.p1shots, table.concat(A.shot_ticks, ","), TOKENS)
  g.log(TAG .. "_RESULT " .. s)
  if not A.died then return false, "#1 still alive; " .. s end
  -- The first shell must kill #1. A shell lives at most SHELL_ONE_LIFE
  -- engine ticks, so a death later than that after p1's first shot came
  -- from a later shell (the first one missed). Later shells fired while
  -- the first is still in the air do not count against the check.
  local first = A.shot_ticks[1] and tonumber(string.sub(A.shot_ticks[1], 2))
  if not first then return false, "p1 never shot at #1; " .. s end
  if A.died - first > SHELL_ONE_LIFE then
    return false, string.format("#1 died %d ticks after p1's first shot (> %d: the first shell missed); %s",
      A.died - first, SHELL_ONE_LIFE, s)
  end
  return true, s
end
