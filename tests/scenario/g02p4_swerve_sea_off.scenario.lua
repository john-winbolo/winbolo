-- g02p4_swerve_sea_off -- SWERVE_DEEP_WATER_SIDE false for p0-1 (the BEFORE run).
-- REFIT video pair g02p4_swerve_sea_off / g02p4_swerve_sea_on, 2026-12-14.
-- Andrew, on the g02p4_take_on video: "wouldn't a swerve away from a bunch
-- of deep water have made more sense?"
--
-- THE CASE, arena g02p4_take_on (FIXED run, debug session
-- winbolo-combined/build/debug_sessions/20261214_172025_1_g02p4_fixed_part1of1,
-- print2_bot0.log): brain t=595, p0 at (110,137) shoots enemy pill #4 at
-- (116,142). SWERVE_REPAIR_SIDE left=dirty right=dirty chosen=L
-- why=cover:both_dirty. LEFT is south-west: deep sea at x <= 106 and, by
-- the road, y >= 140. RIGHT (north-east) is open road. p0 swerved to
-- (107,139), beside the water, and sat there about 3 s.
--
-- THE MECHANISM: with both repair sides dirty the swerve takes the cover
-- pick. That pick was cached at aim lock, from another square, and its
-- deep-water check sampled past the pill (the tank->pill direction), so it
-- never saw the water beside the tank. SWERVE_DEEP_WATER_SIDE walks the
-- tank's own swerve path for deep water and picks again at swerve start.
--
-- THE MAP AND STATE: the same as g02p4_take_on (g02 at engine tick 87980,
-- the whole Oil Rig Corners field; every pill, base and tank as there; p0
-- HELM in the take of #4 with our #2 beside it). p0-1 HELM, p2-3
-- preset=mast. Nothing is scripted after the start. HELM's other knobs are
-- their defaults (the g02p4 send-steer fixes on).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- RESULT (logged, G02P4SEA_RESULT): #4's death, the pickup, and the first
-- tick p0 stands on a square beside deep sea (any of its 8 neighbours is
-- deep sea), from the start until p0 holds #4. The swerve is in print2
-- (SWERVE_SIDE_SCORES, SWERVE_REPAIR_SIDE). PASS = #4 dies before RUN_END
-- and p0 is never beside deep sea before it holds #4.
-- This BEFORE run swerves to the water (p0 beside deep sea), so it FAILs.
--
-- GATE: ticks=3600 bots=0 ai=yesfull gametype=tournament
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only g02p4_swerve_sea_off --run-skipped

local TOKENS = "cfg=SWERVE_DEEP_WATER_SIDE=false"
local RUN_END = 3000                  -- engine ticks after the start (30 s)
-- map_tile codes that are deep sea: DEEP_SEA (10), and 255, the byte of a
-- square the map file leaves empty (mapGetPos returns it as is; the game
-- plays it as deep sea).
local DEEP = { [10] = true, [255] = true }
local P4 = 5                          -- script n = g02 # + 1
local TAG = "G02P4SEA"

-- g02 engine tick 87980. Pills and bases in the map's order (script n =
-- g02 # + 1). o = owner seat (nil = neutral), carry = the seat that holds it.
local PILLS = {
  [0] = { o = 3, a = 15 },   -- (127,125)
  [1] = { o = 2, a = 15 },   -- (138,123)
  [2] = { o = 0, a = 15 },   -- (115,142)
  [3] = { o = 2, a = 15 },   -- (123,122)
  [4] = { o = 2, a = 13 },   -- (116,142)
  [5] = { o = 0, a = 15 },   -- (129,135)
  [6] = { o = 0, a = 14 },   -- (127,131)
  [7] = { o = 3, a = 0, carry = 3 },   -- carried
  [8] = { o = 3, a = 12 },   -- (115,114)
  [9] = { o = 3, a = 15 },   -- (115,116)
  [10] = { o = 0, a = 15 },   -- (114,133)
  [11] = { o = 1, a = 14 },   -- (122,111)
  [12] = { o = 1, a = 14 },   -- (122,135)
  [13] = { o = 0, a = 14 },   -- (122,136)
  [14] = { o = 3, a = 14 },   -- (127,127)
  [15] = { o = 3, a = 15 },   -- (130,119)
}
local BASES = {   -- owner, armour, shells, mines
  [0] = { 3, 8, 8, 8 }, { 0, 64, 51, 90 }, { 0, 56, 55, 90 }, { 0, 8, 8, 8 }, { 3, 29, 2, 90 }, { 2, 90, 62, 90 }, { 0, 90, 90, 90 }, { 1, 86, 40, 90 }, { 0, 28, 63, 90 }, { 2, 12, 57, 90 }, { 1, 79, 58, 90 }, { 3, 90, 48, 90 }, { 2, 4, 4, 4 }, { 2, 36, 20, 33 }, { 2, 36, 17, 36 }, { 1, 69, 83, 90 },
}
local TANKS = {
  [0] = { x = 110, y = 136, dir = 141, armour = 40, shells = 32, mines = 40, trees = 10, team = 1, tok = TOKENS },
  [1] = { x = 116, y = 132, dir = 105, armour = 40, shells = 29, mines = 0, trees = 6, team = 1, tok = TOKENS },
  [2] = { x = 136, y = 129, dir = 242, armour = 40, shells = 31, mines = 0, trees = 4, team = 2, tok = "preset=mast" },
  [3] = { x = 127, y = 118, dir = 220, armour = 40, shells = 30, mines = 11, trees = 10, team = 2, tok = "preset=mast" },
}
local NAMES = { [0] = "HELM Monet", [1] = "HELM Warhol", [2] = "MAST Jet Li", [3] = "MAST Jackie" }

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, died = nil, ours = nil, last = nil, shore = nil, shore_at = nil, shore_n = 0 }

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
  g.log(string.format("%s placed tick %d (+%s) pill %d (g02 #%d) by p%d at (%s,%s) armour %d",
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

-- p0 on a square that is deep sea or touches deep sea (8 neighbours).
local function beside_deep(g, x, y)
  for dy = -1, 1 do
    for dx = -1, 1 do
      if DEEP[g.map_tile(x + dx, y + dy) or 255] then return true end
    end
  end
  return false
end

-- From the start until p0 holds #4 (or the end): every tick p0 stands
-- beside deep sea is counted; the first one is logged with its square.
local function watch_shore(g, tick)
  if A.ours then return end
  local t = g.tank(0)
  if not (t and t.mx and t.my) then return end
  if beside_deep(g, t.mx, t.my) then
    A.shore_n = A.shore_n + 1
    if not A.shore then
      A.shore, A.shore_at = tick - A.start, string.format("(%d,%d)", t.mx, t.my)
      g.log(string.format("%s p0 beside deep sea tick %d (+%d) at %s",
        TAG, tick, tick - A.start, A.shore_at))
    end
  end
end

local function watch_p4(g, tick)
  local p = g.pill(P4)
  local a = p and p.armour or -1
  local o = p and p.owner
  local key = string.format("a%d o%s t%s", a, tostring(o), tostring(p and p.in_tank))
  if key ~= A.last then
    A.last = key
    g.log(string.format("%s #4 tick %d (+%d) armour=%d owner=%s in_tank=%s at=(%s,%s)",
      TAG, tick, tick - A.start, a, tostring(o), tostring(p and p.in_tank),
      tostring(p and p.x), tostring(p and p.y)))
  end
  if not A.died and p and not p.in_tank and a == 0 then A.died = tick - A.start end
  if A.died and not A.ours and p and p.in_tank and (o == 0 or o == 1) then A.ours = tick - A.start end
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
      local fp = g.pill(P4)
      g.log(string.format("%s start tick %d frame %d #4=(%d,%d) a%d o%s",
        TAG, A.start, frame, fp.x, fp.y, fp.armour, tostring(fp.owner)))
      phase = "run"
    end
    return
  end

  local rt = tick - A.start
  watch_p4(g, tick)
  watch_shore(g, tick)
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
  local s = string.format("p4_died=%s p4_ours_in_tank=%s p0_beside_deep=%s ticks=%d tokens=%s",
    A.died and ("+" .. A.died) or "no", A.ours and ("+" .. A.ours) or "no",
    A.shore and ("+" .. A.shore .. "@" .. A.shore_at) or "no", A.shore_n, TOKENS)
  g.log(TAG .. "_RESULT " .. s)
  if not A.died then return false, "#4 still alive at +" .. RUN_END .. "; " .. s end
  if A.shore then return false, "p0 swerved beside deep sea; " .. s end
  return true, s
end
