-- alarm_attack_bg -- the background placement while the tank attacks.
-- No pin on our side: p1 picks attack_base first (g066's field, t=177).
-- The builder alone places a carried pill on the alarm support pick near
-- #13 while the tank keeps its attack goal.
--
-- Note: TEST_FORCE_GOAL cannot pin our tank here. A pinned bot returns its
-- order before the goal pool scores the place rows, so no support pick is
-- ever made (run a2, pin attack_pill:126:124: no ALARM_SUPPORT line).
--
-- THE ARENA is g066_defend_13 via place_send_point (the same map and start
-- state; read their headers): enemy p2 and p3 attack our pill #13 (122,131)
-- under the test-only order cfg=TEST_FORCE_GOAL=attack_pill:122:131, and
-- our two HELM bots carry pills. #13 has no support pill (PSV2 support 0).
-- Window 30 s.
--
-- Clock: game.tick() counts 100 a second (README, "The clock doubled").
-- Brain t is half the game tick.
--
-- PASS: p1 puts a support pill down within 6 of #13 in 30 s, and the brain
-- printed ALARM_SUPPORT_BG with an attack goal and "builder places".
--
-- GATE: ticks=3800 bots=0 ai=yesfull gametype=open
-- GATE: print2=ALARM_SUPPORT_BG\st=\d+\sgoal=attack_\S+\s.*builder places

-- Since main #722 (Dec 12) every pill starts the game at the normal speed,
-- whatever the map says. This field needs the map's fast speeds: the
-- neutral pills must shoot p2 early, or p2 never comes for #13.
scenario.rules = { pill_start_from_map = 1 }

ASP_WANT = "support_by_p1"
ASP_TOKENS = { [0] = "", [1] = "" }

local WINDOW = 3000                        -- 30 s from the start
local D13 = { n = 14, x = 122, y = 131 }   -- script n = g066 # + 1
local SUPPORT_R = 6                        -- squares from #13
local FORCE = "cfg=TEST_FORCE_GOAL=attack_pill:122:131;noblitz"
local OUR = { [0] = true, [1] = true }

-- g066 engine tick 85380. Pills and bases in the map's order (script n =
-- g066 # + 1). carry = the slot that holds it.
local PILLS = {
  [0] = { o = 1, a = 0, carry = 1 },  -- (124,139)
  [1] = { o = 2, a = 15 },  -- (126,110)
  [2] = { o = 1, a = 15 },  -- (125,138)
  [3] = { o = 3, a = 15 },  -- (120,119)
  [4] = { o = 2, a = 15 },  -- (126,124)
  [5] = { o = 1, a = 15 },  -- (128,112)
  [6] = { o = 2, a = 0, carry = 2 },  -- (126,138)
  [7] = { o = 3, a = 15 },  -- (116,128)
  [8] = { o = 2, a = 15 },  -- (120,130)
  [9] = { o = 1, a = 0, carry = 1 },  -- (116,139) dead in g066; p1 had it by t=42797
  [10] = { o = 3, a = 8 },  -- (121,132)
  [11] = { o = 2, a = 0, carry = 2 },  -- (128,138)
  [12] = { o = 0, a = 0, carry = 0 },  -- (129,124)
  [13] = { o = 0, a = 15 },  -- (122,131) THE PILL
  [14] = { o = 0, a = 14 },  -- (134,123)
  [15] = { o = 0, a = 14 },  -- (129,116)
}
local BASES = {   -- owner, armour, shells, mines
  [0] = { 3, 49, 69, 88 }, { 3, 90, 90, 90 }, { 3, 44, 44, 44 }, { 0, 89, 54, 90 },
  { 0, 32, 69, 90 }, { 0, 31, 12, 55 }, { 0, 52, 52, 52 }, { 3, 90, 90, 90 },
  { 2, 85, 64, 90 }, { 2, 10, 31, 80 }, { 2, 20, 7, 20 }, { 0, 90, 74, 90 },
  { 0, 90, 83, 90 }, { 1, 90, 78, 90 }, { 1, 88, 72, 86 }, { 3, 71, 44, 90 },
}
local TANKS = {
  [0] = { x = 115, y = 142, dir = 131, armour = 20, shells = 6, mines = 5, trees = 9, team = 2 },
  [1] = { x = 117, y = 138, dir = 59, armour = 40, shells = 18, mines = 38, trees = 23, team = 2 },
  [2] = { x = 117, y = 127, dir = 88, armour = 40, shells = 29, mines = 5, trees = 6, team = 1 },
  [3] = { x = 119, y = 122, dir = 116, armour = 40, shells = 40, mines = 2, trees = 22, team = 1 },
}

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, last_a = nil, last_o = nil, low = nil, died = nil, lost = nil,
            repair = nil, rebuilt = nil, support = nil, near = {}, kills = 0,
            hit = nil, defend = nil, goal = {} }

function on_choose_start(g, p) return (p % 4) + 1 end

local function rel(t) return t and tostring(t - A.start) or "-" end

function on_tank_killed(g, p, killer, cause)
  if phase ~= "run" then return end
  g.log(string.format("D13 tank killed tick %d (+%s) p%d killer=%s cause=%s",
    g.tick(), rel(g.tick()), p, tostring(killer), tostring(cause)))
  if (p == 2 or p == 3) and OUR[killer] then A.kills = A.kills + 1 end
end

-- The bots' squad line "/info state goal=<kind> ... target=<id>" says each
-- goal change. (a) counts a change INTO defend_pill #13 after the first hit.
function on_chat(g, p, text, scripted)
  if scripted or phase ~= "run" or not OUR[p] then return end
  local kind = text:match("^/info state goal=(%S+)")
  if not kind then return end
  local tgt = text:match("target=(%-?%d+)")
  local key = kind .. "#" .. tostring(tgt)
  if A.goal[p] == key then return end
  A.goal[p] = key
  g.log(string.format("D13 goal tick %d (+%s) p%d %s", g.tick(), rel(g.tick()), p, key))
  if key == "defend_pill#13" and A.hit and not A.defend and g.tick() - A.start <= WINDOW then
    A.defend = g.tick()
    g.log(string.format("D13 defend after hit tick %d (+%s) p%d", g.tick(), rel(g.tick()), p))
  end
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or phase ~= "run" then return end
  g.log(string.format("D13 pickup tick %d (+%s) pill %d (g066 #%d) by p%d",
    g.tick(), rel(g.tick()), n, n - 1, p))
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted or phase ~= "run" then return end
  local pl = g.pill(n)
  local d = pl and math.sqrt((pl.x - D13.x) ^ 2 + (pl.y - D13.y) ^ 2) or 99
  g.log(string.format("D13 placed tick %d (+%s) pill %d (g066 #%d) by p%d at (%s,%s) armour %d dist %.1f",
    g.tick(), rel(g.tick()), n, n - 1, p, tostring(pl and pl.x), tostring(pl and pl.y), armour, d))
  if OUR[p] and d <= SUPPORT_R and A.start and g.tick() - A.start <= WINDOW then
    if n == D13.n then
      if not A.rebuilt then A.rebuilt = g.tick() end
    elseif not A.support then
      A.support, A.support_p = g.tick(), p
    end
  end
end

local function place(g, p)
  local s = TANKS[p]
  g.teleport(p, s.x, s.y, s.dir)
  g.set_boat(p, false); g.set_speed(p, 0)
end

local function set_owned_by(g, who)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    if who[s.o] then
      local ok, e = g.set_pill_owner(n, s.o)
      if not ok then g.log("D13 set_pill_owner #" .. i .. " refused: " .. tostring(e)) end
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

-- A side's carried pills and stocks. The enemy gets them before its
-- first look at g066's field: in a run where p2 saw its fresh 40 trees
-- and no pills there, it sent its builder on a 365-tick trip to top up #10,
-- which g066 refused (tree_reserve(8,6,2)), and held its attack for it.
local function stock_side(g, who)
  for i = 0, 15 do
    local s = PILLS[i]
    if s.carry and who[s.carry] then
      local ok, e = g.give_pill(s.carry, i + 1)
      if not ok then g.log("D13 give_pill #" .. i .. " refused: " .. tostring(e)) end
    end
  end
  for p = 0, 3 do
    if who[p] then
      local s = TANKS[p]
      g.set_stocks(p, { armour = s.armour, shells = s.shells, mines = s.mines, trees = s.trees })
    end
  end
end

local function spawn(g, p)
  spawned[p] = true
  local t = { slot = p, name = OUR[p] and ("HELM" .. p) or ("g066p" .. p), team = TANKS[p].team,
              start = (p % 4) + 1 }
  if not OUR[p] then t.init = g.init_tokens(FORCE)
  elseif (ASP_TOKENS[p] or "") ~= "" then t.init = g.init_tokens(ASP_TOKENS[p]) end
  local u, err = g.spawn_bot(t)
  if u == nil then g.log("D13 spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
end

function on_tick(g, tick)
  frame = frame + 1
  -- The enemy first; our two only once the field holds g066's owners, so
  -- their first look is g066's state and not the neutral start.
  for _, p in ipairs({ 2, 3 }) do
    if not spawned[p] and frame >= 2 * p then spawn(g, p) end
  end
  if frame <= 400 then
    for p = 0, 3 do if spawned[p] then g.set_team(p, TANKS[p].team) end end
  end
  for _, p in ipairs({ 2, 3 }) do if not g.tank(p) then return end end

  if phase == "setup" then
    if frame == 70 or frame == 140 then place(g, 2); place(g, 3) end
    if frame == 140 then stock_side(g, { [2] = true, [3] = true }) end
    if frame == 150 then
      set_owned_by(g, { [2] = true, [3] = true })
      spawn(g, 0); spawn(g, 1)
      phase = "wait_ours"
    end
    return
  end
  local m0, m1 = g.tank(0), g.tank(1)
  if not (m0 and m1) then return end
  if phase == "wait_ours" then
    set_owned_by(g, { [0] = true, [1] = true })
    stock_side(g, { [0] = true, [1] = true })
    for p = 0, 3 do place(g, p) end
    if ASP_SETUP then ASP_SETUP(g) end
    local ok, e = g.kill_lgm(0, nil, true)
    g.log("D13 p0 builder killed: " .. tostring(ok) .. " " .. tostring(e))
    ok, e = g.builder_parachute(0, TANKS[0].x, TANKS[0].y, 15)
    g.log("D13 p0 builder parachute: " .. tostring(ok) .. " " .. tostring(e))
    A.start = g.tick()
    local tp = g.pill(D13.n)
    A.last_a, A.last_o = tp.armour, tp.owner
    g.log(string.format("D13 start tick %d frame %d #13=(%d,%d) a%d o%d p2=(%d,%d) p3=(%d,%d)",
      A.start, frame, tp.x, tp.y, tp.armour, tp.owner,
      g.tank(2).mx, g.tank(2).my, g.tank(3).mx, g.tank(3).my))
    phase = "run"
    return
  end

  local rt = tick - A.start
  local tp = g.pill(D13.n)
  if tp then
    local a, o = tp.in_tank and -1 or tp.armour, tp.owner
    if a ~= A.last_a or o ~= A.last_o then
      g.log(string.format("D13 #13 tick %d (+%d) armour %d owner %d in_tank %s at (%d,%d)",
        tick, rt, a, o, tostring(tp.in_tank), tp.x, tp.y))
      if OUR[o] and OUR[A.last_o] and a > A.last_a and A.last_a >= 0 and rt <= WINDOW then
        if A.died then
          if not A.rebuilt then A.rebuilt = tick end
        elseif not A.repair then
          A.repair = tick
        end
      end
      if a == 0 and not A.died then A.died = tick end
      if OUR[o] and a >= 0 and a < A.last_a and not A.hit then A.hit = tick end
      if not OUR[o] and OUR[A.last_o] and not A.lost then A.lost = tick end
      A.last_a, A.last_o = a, o
    end
  end
  for _, p in ipairs({ 0, 1 }) do
    local t = g.tank(p)
    if t and ASP_DIST_WATCH then ASP_DIST_WATCH(g, p, t, rt) end
    if t then
      local d = math.sqrt((t.mx - D13.x) ^ 2 + (t.my - D13.y) ^ 2)
      if not A.near[p] or d < A.near[p] then A.near[p] = d end
    end
  end
  if rt % 500 == 0 then
    local t2, t3 = g.tank(2), g.tank(3)
    g.log(string.format("D13 state +%d p0=(%d,%d) a%d s%d p1=(%d,%d) a%d s%d pills=%d p2=(%d,%d) a%d p3=(%d,%d) a%d #13 a%s o%s",
      rt, m0.mx, m0.my, m0.armour, m0.shells, m1.mx, m1.my, m1.armour, m1.shells, m1.pills or -1,
      t2.mx, t2.my, t2.armour, t3.mx, t3.my, t3.armour,
      tostring(tp and tp.armour), tostring(tp and tp.owner)))
  end
  if rt >= WINDOW then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local before = A.support and (not A.died or A.support <= A.died)
  local s = string.format("support=%s by=p%s hit=%s died=%s lost=%s near0=%.1f near1=%.1f before_death=%s",
    rel(A.support), tostring(A.support_p), rel(A.hit), rel(A.died), rel(A.lost),
    A.near[0] or 99, A.near[1] or 99, tostring(before or false))
  g.log("ASP_RESULT " .. ASP_WANT .. " " .. s)
  if ASP_WANT == "support_before_death" then
    if not before then return false, "no support pill within 6 of #13 before it died; " .. s end
  elseif ASP_WANT == "no_support_before_death" then
    if before then return false, "a support pill went down within 6 of #13 before it died; " .. s end
  elseif ASP_WANT == "support_by_p1" then
    if A.support_p ~= 1 then return false, "p1 put no support pill within 6 of #13; " .. s end
  end
  return true, s
end
