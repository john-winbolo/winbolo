-- g066_capture_11_off -- g066_capture_11 with CAPTURE_ROUTE_LONG_PRICE off: the same forced drive, the old "NOT PROBED" price.
--
-- THIS VARIANT. p0 is forced as in g066_capture_11, with
-- cfg=CAPTURE_ROUTE_LONG_PRICE=false: the drive is the same, and its print2
-- log shows the price the old rule gives on the way (NOT PROBED until the
-- pill is within CAPTURE_ROUTE_MAX_TILES).
--
-- The body below is g066_capture_11's; CAP_MODE and CAP_TOKENS pick the variant.
CAP_MODE = "forced"
CAP_TOKENS = "cfg=CAPTURE_ROUTE_LONG_PRICE=false"
--
--
-- THE GAME. In the d13final run of g066_defend_13 (debug session
--   gh_util_tests/build/debug_sessions/20261210_142834_1_d13final_g066_defend_13)
-- our HELM p0 at (129,115), armour 40, picked capture_pill #11 at brain
-- t=4100 (engine 8200). #11 lay dead at (118,131), 23 squares away (Manhattan
-- 27). Its price was 303.5 against repair_pill #14 at 310.1. The capture
-- route probe (A* + wsim) never ran: the pill was past CAPTURE_ROUTE_MAX_TILES
-- (10), so the log said "NOT PROBED". The straight line passes five live
-- enemy pills: #8 (120,130) 1.1 squares off it, #4 (126,124) 2.6, #10
-- (121,132) 3.0, #7 (116,128) 3.3 and #3 (120,119) 5.2. p0 dropped the goal
-- 50 ticks later, so the game never showed what the drive costs.
--
-- THE MAP, maps/g066_capture_11.map, is maps/g066_defend_13.map (g066's whole
-- field). The 22 squares that differ at engine 8200 of d13final are written
-- at the setup (TERRAIN_8200).
--
-- THE STATE, from the d13final brainrec.btr frame at engine 8200 and p0's
-- ENGINE_DUMP at brain t=4100: every pill's square, owner and armour, every
-- base's owner and stock, p0 at (129,115) dir 159 a40 s31 m5 t18 with #12
-- aboard. Enemy p2 (113,130) and p3 (119,123) are on their d13final squares.
-- p2 carries #6, as in d13final.
--
-- NOT COPIED: our p1. Its pills (#0 #2 #5 #9) go to p0, and #1, which p1
-- carried dead, stays on its map square (126,110) as p0's at 15. Memory
-- (every brain starts fresh), speeds (all start still), shells in the air,
-- pill reload timers.
--
-- THE ENEMY TANKS stand still and never fire: they run preset=mast with
-- cfg=TANK_COMBAT_ENABLED=false, are put back on their square every tick,
-- cannot die, and every enemy builder order is refused (no pill placed, no
-- pill topped up). They are there because the capture price reads them (the
-- intercept term). Only the enemy pills shoot at p0.
--
-- THIS ARENA (CAP_MODE "forced"). p0 runs HELM with the test-only order
-- cfg=TEST_FORCE_GOAL=capture_pill:118:131: it drives to #11 whatever the
-- price says, so the arena shows what the route costs.
--
-- VERDICT line CAP11_RESULT: hits on the route, armour lost, armour on
-- arrival, died, the pills that hit p0 (g066 numbers, hits each). PASS when
-- p0 got to #11 (picked it up) or died on the way, within 60 s: the drive
-- happened. The line is the result; the gate only checks the drive ran.
--
-- Clock: game.tick() counts 100 a second.
--
-- GATE: ticks=9000 bots=0 ai=yesfull gametype=open
-- GATE: print2=ENGINE_DUMP\st=

CAP_MODE = rawget(_G, "CAP_MODE") or "forced"
CAP_TOKENS = rawget(_G, "CAP_TOKENS") or ""

local WINDOW = 6000                        -- 60 s from the start
local PICK_WINDOW = 1500                   -- free mode: the pick within 15 s
local P11 = { n = 12, x = 118, y = 131 }   -- script n = g066 # + 1
local FORCE = "cfg=TEST_FORCE_GOAL=capture_pill:118:131"
local SAY = "cfg=TEST_GOAL_SAY=4"          -- p0's goal changes, said to p2
local ENEMY = "preset=mast;cfg=TANK_COMBAT_ENABLED=false;noblitz"

-- d13final engine 8200. Script n = g066 # + 1. o = owner seat (p1's pills
-- are p0's here), a = armour, carry = the seat that holds it.
local PILLS = {
  [0] = { x = 123, y = 133, o = 0, a = 15 },
  [1] = { x = 126, y = 110, o = 0, a = 15 },   -- p1 carried it dead; see above
  [2] = { x = 125, y = 138, o = 0, a = 15 },
  [3] = { x = 120, y = 119, o = 3, a = 15 },
  [4] = { x = 126, y = 124, o = 2, a = 15 },
  [5] = { x = 128, y = 112, o = 0, a = 15 },
  [6] = { o = 2, a = 15, carry = 2 },
  [7] = { x = 116, y = 128, o = 3, a = 15 },
  [8] = { x = 120, y = 130, o = 2, a = 14 },
  [9] = { x = 124, y = 132, o = 0, a = 15 },
  [10] = { x = 121, y = 132, o = 3, a = 12 },
  [11] = { x = 118, y = 131, o = 2, a = 0 },   -- THE PILL, dead
  [12] = { o = 0, a = 15, carry = 0 },
  [13] = { x = 122, y = 131, o = 0, a = 13 },
  [14] = { x = 134, y = 123, o = 0, a = 14 },
  [15] = { x = 129, y = 116, o = 0, a = 15 },
}
local BASES = {   -- owner, armour, shells, mines
  [0] = { 3, 63, 83, 90 }, { 3, 90, 73, 90 }, { 3, 58, 58, 58 }, { 0, 82, 49, 90 },
  { 0, 46, 83, 90 }, { 0, 45, 26, 69 }, { 0, 66, 65, 66 }, { 3, 90, 90, 90 },
  { 0, 8, 8, 8 }, { 0, 10, 10, 10 }, { 0, 4, 4, 4 }, { 0, 90, 62, 90 },
  { 0, 90, 90, 90 }, { 0, 90, 90, 90 }, { 0, 90, 86, 90 }, { 0, 2, 2, 2 },
}
-- Base owners 1 (p1) are p0's here; the enemy's are 3.
local TANKS = {
  [0] = { x = 129, y = 115, dir = 159, armour = 40, shells = 31, mines = 5, trees = 18, team = 2 },
  [2] = { x = 113, y = 130, dir = 64, armour = 40, shells = 40, mines = 5, trees = 20, team = 1 },
  [3] = { x = 119, y = 123, dir = 64, armour = 40, shells = 40, mines = 5, trees = 20, team = 1 },
}
-- The squares whose terrain differs between the map and engine 8200.
local TERRAIN_8200 = {
  { 134, 107, "forest" }, { 139, 107, "grass" }, { 117, 108, "grass" }, { 134, 108, "grass" },
  { 139, 108, "grass" }, { 126, 117, "forest" }, { 132, 120, "half_building" },
  { 126, 121, "forest" }, { 138, 124, "road" }, { 142, 124, "grass" }, { 142, 125, "grass" },
  { 110, 127, "grass" }, { 137, 128, "crater" }, { 138, 128, "crater" }, { 143, 128, "forest" },
  { 137, 129, "crater" }, { 138, 129, "crater" }, { 139, 129, "road" }, { 144, 130, "forest" },
  { 126, 131, "forest" }, { 145, 135, "forest" }, { 132, 137, "road" },
}

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, hits = 0, lost = 0, by = {}, tank_hits = 0, arrive = nil, arrive_a = nil,
            died = nil, pos = nil, goals = {}, first = nil, cap11 = nil, sq_min = 99 }

function on_choose_start(g, p) return (p % 4) + 1 end

local function rel(t) return t and tostring(t - A.start) or "-" end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and (n == 2 or n == 3) then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if p == 2 or p == 3 then return false end
  return nil
end

-- Hooks get the game table first in these arenas; take the arguments from
-- the end so either calling form reads right.
function on_tank_hit(...)
  local a = { ... }
  if type(a[1]) == "table" then table.remove(a, 1) end
  local victim, attacker, cause, amount, pill = a[1], a[2], a[3], a[4], a[5]
  if phase ~= "run" or victim ~= 0 or A.died or A.arrive then return end
  local t = game.tank(0)
  if pill then
    A.hits = A.hits + 1
    A.lost = A.lost + (amount or 0)
    local k = "#" .. (pill - 1)
    A.by[k] = (A.by[k] or 0) + 1
  else
    A.tank_hits = A.tank_hits + 1
    A.lost = A.lost + (amount or 0)
  end
  game.log(string.format("CAP11 hit tick %d (+%s) %s %s amount %s at (%s,%s) armour %s",
    game.tick(), rel(game.tick()), pill and ("pill #" .. (pill - 1)) or ("seat " .. tostring(attacker)),
    tostring(cause), tostring(amount), tostring(t and t.mx), tostring(t and t.my), tostring(t and t.armour)))
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" or p ~= 0 or A.died then return end
  A.died = g.tick()
  local t = g.tank(0)
  g.log(string.format("CAP11 p0 killed tick %d (+%s) killer=%s cause=%s",
    g.tick(), rel(g.tick()), tostring(killer), tostring(cause)))
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or phase ~= "run" then return end
  g.log(string.format("CAP11 pickup tick %d (+%s) pill #%d by p%d", g.tick(), rel(g.tick()), n - 1, p))
  if n == P11.n and p == 0 and not A.arrive and not A.died then
    A.arrive = g.tick()
    local t = g.tank(0)
    A.arrive_a = t and t.armour
  end
end

-- p0 runs cfg=TEST_GOAL_SAY=4: each goal change comes as "goalsay <brain
-- tick>:<kind>:<target> ..." (said to p2, which ignores it).
function on_chat(g, p, text, scripted)
  if scripted or phase ~= "run" or p ~= 0 then return end
  if text:sub(1, 8) ~= "goalsay " then return end
  for bt, kind, tgt in text:gmatch("(%d+):([%w_]+):(%-?%d+)") do
    local key = kind .. "#" .. tgt
    g.log(string.format("CAP11 goal tick %d (+%s) brain t=%s %s", g.tick(), rel(g.tick()), bt, key))
    if g.tick() - A.start <= PICK_WINDOW then
      A.goals[#A.goals + 1] = key
      if not A.first and kind ~= "none" and kind ~= "explore" then A.first = key end
    end
    if key == "capture_pill#11" and not A.cap11 then A.cap11 = g.tick() end
  end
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

local function set_pills(g, who)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    if who[s.o] then
      if s.carry then
        local ok, e = g.give_pill(s.carry, n)
        if not ok then g.log("CAP11 give_pill #" .. i .. " refused: " .. tostring(e)) end
      else
        g.move_pill(n, s.x, s.y)
      end
      local ok, e = g.set_pill_owner(n, s.o)
      if not ok then g.log("CAP11 set_pill_owner #" .. i .. " refused: " .. tostring(e)) end
      if not s.carry then g.set_pill_armour(n, s.a) end
    end
  end
  for i = 0, 15 do
    local b = BASES[i]
    if who[b[1]] then
      g.set_base_owner(i + 1, b[1], true)
      g.set_base_stock(i + 1, b[2], b[3], b[4])
    end
  end
end

local function spawn(g, p)
  spawned[p] = true
  local init
  if p == 0 then
    init = SAY
    if CAP_MODE == "forced" then init = init .. ";" .. FORCE end
    if CAP_TOKENS ~= "" then init = init .. ";" .. CAP_TOKENS end
  else
    init = ENEMY
  end
  local u, err = g.spawn_bot{ slot = p, name = p == 0 and "HELM0" or ("g066p" .. p), team = TANKS[p].team,
                              start = (p % 4) + 1, init = g.init_tokens(init) }
  if u == nil then g.log("CAP11 spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
  g.log("CAP11 spawn p" .. p .. " tokens " .. init)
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
    if frame == 60 then
      local bad = 0
      for _, q in ipairs(TERRAIN_8200) do
        if not g.set_tile(q[1], q[2], g.TERRAIN[q[3]]) then bad = bad + 1 end
      end
      g.log("CAP11 terrain squares " .. #TERRAIN_8200 .. " refused " .. bad)
    end
    if frame == 70 or frame == 140 then place(g, 2); place(g, 3) end
    if frame == 140 then
      for _, p in ipairs({ 2, 3 }) do
        local s = TANKS[p]
        g.set_stocks(p, { armour = s.armour, shells = s.shells, mines = s.mines, trees = s.trees })
      end
      set_pills(g, { [2] = true, [3] = true })
    end
    if frame >= 140 then hold_enemy(g) end
    if frame == 150 then spawn(g, 0); phase = "wait_p0" end
    return
  end
  hold_enemy(g)
  local m0 = g.tank(0)
  if not m0 then return end
  if phase == "wait_p0" then
    set_pills(g, { [0] = true })
    local s = TANKS[0]
    g.set_stocks(0, { armour = s.armour, shells = s.shells, mines = s.mines, trees = s.trees })
    place(g, 0)
    A.start = g.tick()
    local p = g.pill(P11.n)
    g.log(string.format("CAP11 start tick %d frame %d mode %s #11=(%d,%d) a%d o%d p0=(%d,%d) p2=(%d,%d) p3=(%d,%d)",
      A.start, frame, CAP_MODE, p.x, p.y, p.armour, p.owner, TANKS[0].x, TANKS[0].y,
      g.tank(2).mx, g.tank(2).my, g.tank(3).mx, g.tank(3).my))
    for i = 0, 15 do
      local q = g.pill(i + 1)
      g.log(string.format("CAP11 pill #%d (%d,%d) o%d a%d in_tank %s", i, q.x, q.y, q.owner, q.armour,
        tostring(q.in_tank)))
    end
    phase = "run"
    return
  end

  local rt = tick - A.start
  if not A.died and not A.arrive then
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("CAP11 pos +%d (%d,%d) armour %d", rt, m0.mx, m0.my, m0.armour))
    end
    local d = math.sqrt((m0.mx - P11.x) ^ 2 + (m0.my - P11.y) ^ 2)
    if d < A.sq_min then A.sq_min = d end
  end
  local done
  if CAP_MODE == "forced" then
    done = A.died or (A.arrive and tick - A.arrive >= 100) or rt >= WINDOW
  else
    done = rt >= WINDOW
  end
  if done then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

-- g.log keeps about 120 characters of a line, so the result is in parts.
VERDICT_CHECK = function(g)
  local by = {}
  for k, v in pairs(A.by) do by[#by + 1] = k .. "x" .. v end
  table.sort(by)
  local shot = #by > 0 and table.concat(by, ",") or "none"
  g.log(string.format("CAP11_RESULT mode=%s hits=%d tank_hits=%d lost=%d arrive=%s arrive_armour=%s died=%s",
    CAP_MODE, A.hits, A.tank_hits, A.lost, rel(A.arrive), tostring(A.arrive_a), rel(A.died)))
  g.log(string.format("CAP11_RESULT shot_by=%s nearest=%.1f", shot, A.sq_min))
  local s = string.format("hits=%d lost=%d arr=%s arr_a=%s died=%s by=%s", A.hits, A.lost,
    rel(A.arrive), tostring(A.arrive_a), rel(A.died), shot)
  if CAP_MODE ~= "forced" then
    g.log(string.format("CAP11_RESULT first_goal=%s capture11=%s", tostring(A.first), rel(A.cap11)))
    g.log("CAP11_RESULT goals15s=" .. table.concat(A.goals, ","))
    s = string.format("first=%s cap11=%s ", tostring(A.first), rel(A.cap11)) .. s
  end
  if CAP_MODE == "forced" then
    if not (A.arrive or A.died) then return false, "no arrival, no death; " .. s end
    return true, s
  end
  if not A.first then return false, "no goal said in 15 s; " .. s end
  return true, s
end
