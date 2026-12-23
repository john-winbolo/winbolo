-- refit_infstand_off -- HELM with INF_STANDOFF_GRID=false: expected to show the bug;
--   p0 (HELM) takes the pill pair (141,125) + (141,126) from a standoff
--   point deep in MAST ground, between MAST's bases (143,126), (140,137),
--   (133,133) and (138,142). The main influence grid has no base stamps
--   (13 live pills > INF_BASES_MAX_LIVE_PILLS 4), so the take reads as
--   neutral ground at the pill square and wins the goal pick.
-- REFIT pair refit_infstand_off / refit_infstand_on (2026-12-21).
--
-- Andrew, Dec 21 2026, on hvm23 r01_g05_chew (seed 12149105, HELM p0-1 vs
-- MAST p2-3, Chew Toy 3 Corners): "do a refit related to that bot driving
-- in to enemy territory". Fix: INF_STANDOFF_GRID, a second influence grid
-- (pills and bases always stamped) read only at the standoff point: the
-- take's goal cost x INF_STANDOFF_MULT when the point reads at or below
-- INF_STANDOFF_AT, and such a point ranks after the points above it.
--
-- THE CASE, g05 p0 (HELM), brain t 23505..25515 (engine 47010..51030):
--   t=23505 goal attack_pill #4 (141,126) total=224.7 (inf=1.00) over
--   attack_base (140,137) 270.7. t=23511 PT2_DRIVE A=(141,125)
--   so=(146.06,131.33) deg=142 kills=2 build=2. p0 sat at (146-147,131-132)
--   from t=24822, dropped the take at t=25055 with no pill taken, shot 15
--   shells at base (140,137), and went home with 0 shells at t=25515.
--
-- THE START, THE MAP, THE STATE: the same as refit_dblso (made from g05
-- engine 46000 by gh_util_tests/work/refit_dblso/mkmap.py; file squares =
-- game squares). Copied from wt-ff664f refit_dblso_off under new names.
--
-- STAGING (REFIT rule 7: hard-coded similar goals are OK):
--  - p0: cfg=TEST_FORCE_GOAL=attack_pill:141:126 (g05's goal pill). With
--    no pin a fresh p0 does not pick g05's take (run r1, Dec 21: it shot
--    from the north and took other pills). The pin holds the goal, so the
--    standoff point rank (the plan's own pick) is what the pair shows; the
--    goal cost rule shows only in the INF_STANDOFF log lines.
--  - p1 (HELM), p2 and p3 (MAST, preset=mast) run the real brain, fresh,
--    from their g05 squares. Nothing is held after the start.
--
-- THE CHECK (script verdict), within RUN_END engine ticks of the start:
-- p0 is "deep" while its square is within DEEP_R squares of g05's standoff
-- square (146,131). DEEP_TICKS or more engine ticks deep = the drive into
-- enemy ground.
--   off (WANT bug): p0 drives deep (cfg=INF_STANDOFF_GRID=false).
--   on  (WANT fix): p0 does not (the HELM default).
-- The pair differs only in KNOB/WANT.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=7000 bots=0 ai=yesfull gametype=tournament seed=12149105
-- GATE: print2=PT2_DRIVE

local KNOB   = "cfg=INF_STANDOFF_GRID=false"
local PIN    = "cfg=TEST_FORCE_GOAL=attack_pill:141:126"
local ENEMY  = "preset=mast"
local WANT   = "bug"          -- "bug" or "fix"
local TAG    = "INFSO"

local RUN_END      = 6000     -- engine ticks after the start (60 s)
local AFTER        = 300      -- engine ticks to run on after the first stray
local STRAY_WINDOW = 40       -- engine ticks from a p0 shot to the armour drop
local NEAR         = 9        -- squares from p0 to the hit pill or base
local DEEP_X, DEEP_Y = 146, 131   -- g05's standoff square
local DEEP_R       = 3        -- squares (euclidean, square to square)
local DEEP_TICKS   = 300      -- engine ticks deep = the drive (3 s)

local function join(a, b)
  if a == "" then return b end
  if b == "" then return a end
  return a .. ";" .. b
end
local TOKENS0 = join(KNOB, PIN)
local TOKENS1 = KNOB

-- g05 engine 46000. Index = brain pill # (Log Viewer # - 1). o = owner seat,
-- 255 = neutral. c = the seat carrying it.
local PILLS = {
  [0] = { x = 125, y = 128, o = 2, a = 0, c = 2 },
  [1] = { x = 117, y = 134, o = 2, a = 0, c = 2 },
  [2] = { x = 120, y = 128, o = 0, a = 13 },
  [3] = { x = 111, y = 135, o = 1, a = 15 },
  [4] = { x = 141, y = 126, o = 255, a = 13 },
  [5] = { x = 141, y = 125, o = 255, a = 15 },
  [6] = { x = 139, y = 122, o = 255, a = 14 },
  [7] = { x = 143, y = 122, o = 0, a = 15 },
  [8] = { x = 130, y = 114, o = 2, a = 15 },
  [9] = { x = 128, y = 139, o = 3, a = 14 },
  [10] = { x = 133, y = 125, o = 2, a = 15 },
  [11] = { x = 138, y = 123, o = 3, a = 15 },
  [12] = { x = 131, y = 117, o = 3, a = 15 },
  [13] = { x = 119, y = 136, o = 3, a = 15 },
  [14] = { x = 140, y = 119, o = 0, a = 14 },
  [15] = { x = 119, y = 128, o = 0, a = 13 },
}
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 3, 90, 90, 90 },
  [1] = { 2, 21, 48, 90 },
  [2] = { 0, 88, 47, 90 },
  [3] = { 2, 4, 90, 90 },
  [4] = { 1, 20, 20, 20 },
  [5] = { 2, 90, 90, 90 },
  [6] = { 3, 90, 7, 90 },
  [7] = { 3, 53, 88, 90 },
  [8] = { 2, 44, 44, 44 },
  [9] = { 1, 90, 64, 90 },
  [10] = { 1, 90, 90, 90 },
  [11] = { 0, 90, 62, 90 },
  [12] = { 0, 88, 57, 90 },
  [13] = { 3, 28, 77, 90 },
  [14] = { 1, 90, 90, 90 },
  [15] = { 0, 63, 88, 90 },
}
local TANKS = {
  [0] = { x = 142, y = 116, dir = 141, team = 1, boat = false },
  [1] = { x = 140, y = 102, dir = 220, team = 1, boat = true },
  [2] = { x = 130, y = 130, dir = 23, team = 2, boat = false },
  [3] = { x = 136, y = 139, dir = 226, team = 2, boat = false },
}
local STOCKS = {
  [0] = { armour = 40, shells = 27, mines = 0, trees = 20 },
  [1] = { armour = 40, shells = 0, mines = 0, trees = 0 },
  [2] = { armour = 40, shells = 31, mines = 4, trees = 16 },
  [3] = { armour = 40, shells = 29, mines = 0, trees = 8 },
}

local PARTNER = 5             -- Log Viewer # of (141,126)
local TARGET  = 6             -- Log Viewer # of (141,125)
local BASE1   = 1             -- Log Viewer # of base (143,126)

local ALL = { 0, 1, 2, 3 }

local frame, phase = 0, "setup"
local A = { start = nil, pos = nil, shells = nil, shot_t = nil, shots = 0, arm = {}, base_arm = nil,
            target_hit = nil, strays = {}, first_stray = nil, near_so = nil }

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

function on_choose_start(g, p) return (p % 4) + 1 end

function can_die(g, kind, n, killer, cause, pill)
  if phase ~= "run" and (kind == "tank" or kind == "builder") then return false end
  return nil
end

function can_build(g, p, action, x, y, n)
  if phase ~= "run" then return false end
  return nil
end

function on_built(g, p, action, x, y, scripted)
  if phase ~= "run" or p ~= 0 then return end
  g.log(string.format("%s_BUILT t=%d (+%s) p0 %s (%d,%d)", TAG, g.tick(), rel(g.tick()), tostring(action), x, y))
end

function on_tank_killed(g, p, killer, cause, scripted)
  if phase ~= "run" then return end
  g.log(string.format("%s_TANK_DIED t=%d (+%s) p%d killer=%s cause=%s", TAG, g.tick(), rel(g.tick()),
    p, tostring(killer), tostring(cause)))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if phase ~= "run" or p ~= 0 then return end
  g.log(string.format("%s_P0_BUILDER_DIED t=%d (+%s) killer=%s at=(%s,%s)", TAG, g.tick(), rel(g.tick()),
    tostring(killer), tostring(mx), tostring(my)))
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted or phase ~= "run" then return end
  g.log(string.format("%s_PICKUP t=%d (+%s) #%d by p%d", TAG, g.tick(), rel(g.tick()), n - 1, p))
end

local function set_world(g)
  for i = 0, 15 do
    local s, n = PILLS[i], i + 1
    local cur = g.pill(n)
    if not (cur and cur.in_tank) then
      g.move_pill(n, s.x, s.y)
      local ok, e
      if s.o == 255 then ok, e = g.set_pill_owner(n) else ok, e = g.set_pill_owner(n, s.o) end
      if not ok then g.log(TAG .. " set_pill_owner #" .. i .. " refused: " .. tostring(e)) end
      g.set_pill_armour(n, s.a)
      if s.c ~= nil then
        local ok2, e2 = g.give_pill(s.c, n)
        if not ok2 then g.log(TAG .. " give_pill #" .. i .. " refused: " .. tostring(e2)) end
      end
    end
  end
  for i = 0, 15 do
    local b = BASES[i]
    g.set_base_owner(i + 1, b[1], true)
    g.set_base_stock(i + 1, b[2], b[3], b[4])
  end
end

local function dist(t, x, y)
  local dx, dy = t.mx - x, t.my - y
  return math.sqrt(dx * dx + dy * dy)
end

local atan2 = math.atan2 or math.atan
-- Which of TARGET, PARTNER and BASE1 p0's gun points at: the smallest gap
-- between the gun direction (0 = north, 64 = east, 256 a turn) and the
-- bearing from p0 to the object's square centre.
local function aimed_at(g, m0)
  local best, bgap = "-", 999
  local function try(name, o)
    if not o then return end
    local dx = o.x * 256 + 128 - m0.wx
    local dy = o.y * 256 + 128 - m0.wy
    local b = (atan2(dx, -dy) * 128 / math.pi) % 256
    local d = math.abs(b - m0.dir) % 256
    if d > 128 then d = 256 - d end
    if d < bgap then best, bgap = name, d end
  end
  try("target", g.pill(TARGET))
  try("partner", g.pill(PARTNER))
  try("base", g.base(BASE1))
  return best, bgap
end

local INTENT = { [4] = "partner", [5] = "target" }   -- brain id -> name
local chat_logged = 0
function on_chat(g, p, text, scripted)
  if p ~= 0 or phase ~= "run" or type(text) ~= "string" then return end
  local id = tonumber(text:match("target=(%d+)"))
  if id == nil and not text:find("/info", 1, true) then return end
  local was = A.intent
  A.intent = id and (INTENT[id] or ("pill#" .. id)) or "none"
  if chat_logged < 3 or A.intent ~= was then
    chat_logged = chat_logged + 1
    g.log(string.format("%s_P0_INTENT t=%d (+%s) target=%s sqst=%s", TAG, g.tick(), rel(g.tick()), A.intent,
      tostring(text:match("sqst=(%w+)"))))
  end
end

local function stray(g, tick, what, x, y, arm)
  local m0 = g.tank(0)
  local s = string.format("%s(%d,%d)@+%s from (%d,%d)", what, x, y, rel(tick), m0 and m0.mx or -1, m0 and m0.my or -1)
  A.strays[#A.strays + 1] = s
  if not A.first_stray then A.first_stray = tick end
  g.log(string.format("%s_STRAY t=%d (+%s) p0 shell landed on %s (%d,%d) armour=%d p0=(%d,%d) shot=+%s aim=%s",
    TAG, tick, rel(tick), what, x, y, arm, m0 and m0.mx or -1, m0 and m0.my or -1, rel(A.shot_t), tostring(A.aim)))
end

function on_tick(g, tick)
  frame = frame + 1
  -- g05's sides: p0, p1 allied (team 1), p2, p3 allied (team 2). A spawned
  -- bot starts on a team of its own, so the teams are set every frame.
  if frame <= 400 then
    for _, p in ipairs(ALL) do if g.tank(p) then g.set_team(p, TANKS[p].team) end end
  end
  if phase == "setup" then
    if frame == 30 then set_world(g) end
    if frame == 40 then
      for _, p in ipairs(ALL) do
        local mast = p >= 2
        local tok = mast and ENEMY or (p == 0 and TOKENS0 or TOKENS1)
        local u, err = g.spawn_bot{ slot = p, name = (mast and "MAST p" or "HELM p") .. p, team = TANKS[p].team,
                                    start = (p % 4) + 1, init = g.init_tokens(tok) }
        if u == nil then g.log(TAG .. " spawn_bot(p" .. p .. ") failed: " .. tostring(err)) end
      end
      phase = "wait"
    end
    return
  end
  if phase == "wait" then
    for _, p in ipairs(ALL) do if not g.tank(p) then return end end
    set_world(g)
    for _, p in ipairs(ALL) do
      local s = TANKS[p]
      g.teleport(p, s.x, s.y, s.dir); g.set_speed(p, 0); g.set_boat(p, s.boat)
      g.set_stocks(p, STOCKS[p])
    end
    A.start = g.tick()
    for _, n in ipairs({ PARTNER, TARGET }) do
      local pl = g.pill(n); A.arm[n] = pl and pl.armour
    end
    local b1 = g.base(BASE1); A.base_arm = b1 and b1.armour
    g.log(string.format("%s_START t=%d p0=(%d,%d) want=%s tokens=%s", TAG, A.start,
      TANKS[0].x, TANKS[0].y, WANT, TOKENS0))
    phase = "run"
    return
  end
  if phase ~= "run" then return end
  local rt = tick - A.start
  local m0 = g.tank(0)
  if m0 then
    local dd = dist(m0, DEEP_X, DEEP_Y)
    if dd <= DEEP_R then
      A.deep = (A.deep or 0) + 1
      if not A.deep_first then
        A.deep_first = tick
        g.log(string.format("%s_DEEP t=%d (+%d) p0=(%d,%d) d=%.1f arm=%d sh=%d", TAG, tick, rt,
          m0.mx, m0.my, dd, m0.armour, m0.shells))
      end
    end
    if not A.min_d or dd < A.min_d then A.min_d = dd end
    local key = m0.mx * 256 + m0.my
    if key ~= A.pos then
      A.pos = key
      g.log(string.format("%s_POS +%d p0=(%d,%d) arm=%d sh=%d tr=%d", TAG, rt,
        m0.mx, m0.my, m0.armour, m0.shells, m0.trees))
    end
    if A.shells and m0.shells < A.shells then
      A.shot_t = tick
      A.shots = A.shots + 1
      local gap
      local gun
      gun, gap = aimed_at(g, m0)
      A.aim = A.intent or gun
      g.log(string.format("%s_P0_SHOT t=%d (+%d) p0=(%d,%d) shells=%d dir=%d gun=%s gap=%.1f intent=%s aim=%s", TAG,
        tick, rt, m0.mx, m0.my, m0.shells, m0.dir, gun, gap, tostring(A.intent), A.aim))
    end
    A.shells = m0.shells
  end
  local recent = m0 and A.shot_t and (tick - A.shot_t) <= STRAY_WINDOW
  for _, n in ipairs({ PARTNER, TARGET }) do
    local pl = g.pill(n)
    local a = pl and not pl.in_tank and pl.armour
    if a and A.arm[n] and a < A.arm[n] then
      g.log(string.format("%s_PILL_HIT t=%d (+%d) #%d (%d,%d) armour=%d p0_shot=%s", TAG, tick, rt, n - 1,
        pl.x, pl.y, a, recent and "yes" or "no"))
      if recent and dist(m0, pl.x, pl.y) <= NEAR then
        if n == TARGET and not A.target_hit then A.target_hit = tick end
        if n == PARTNER and not A.target_hit and A.aim ~= "partner" then stray(g, tick, "partner_pill", pl.x, pl.y, a) end
      end
    end
    A.arm[n] = a or A.arm[n]
  end
  local b1 = g.base(BASE1)
  if b1 and A.base_arm and b1.armour < A.base_arm then
    g.log(string.format("%s_BASE_HIT t=%d (+%d) base#%d (%d,%d) armour=%d p0_shot=%s", TAG, tick, rt, BASE1 - 1,
      b1.x, b1.y, b1.armour, recent and "yes" or "no"))
    if recent and A.aim ~= "base" and dist(m0, b1.x, b1.y) <= NEAR then stray(g, tick, "base", b1.x, b1.y, b1.armour) end
  end
  if b1 then A.base_arm = b1.armour end
  local done = rt >= RUN_END
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local m0 = g.tank(0)
  local s = string.format("deep_ticks=%d first_deep=%s min_d=%.1f p0_shots=%d target_hit=%s strays=%d end=(%d,%d) sh=%d",
    A.deep or 0, rel(A.deep_first), A.min_d or -1, A.shots, rel(A.target_hit), #A.strays,
    m0 and m0.mx or -1, m0 and m0.my or -1, m0 and m0.shells or -1)
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  local bug = (A.deep or 0) >= DEEP_TICKS
  if WANT == "bug" then
    return bug, (bug and "p0 drove deep into MAST ground (the bug shows): " or "p0 stayed out: ") .. s
  end
  return not bug, (bug and "p0 still drove deep: " or "p0 stayed out of the deep standoff: ") .. s
end
