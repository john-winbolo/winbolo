-- refit_dblso_on -- HELM default (PT2_DBL_STANDOFF_CLEAR_SHOT=true): expected fixed.
--   Old rule (_off): p0 drives a double take on the neutral pill pair
--   (141,125) + (141,126) to a standoff point whose planned aim is clear
--   only from the exact float point, and its shells land on the partner
--   pill (141,126) or on MAST's base (143,126). New rule: the plan's aim is
--   shot again from the centre of the standoff square (and from the tank's
--   square when it arrives); the plan is dropped. Dec 21 rework (Andrew): a
--   double take also needs a 0.25 brad lane each side
--   (DBL_TAKE_MIN_LANE_BRAD) and a clear shell at the whole gun steps
--   around the aim (DBL_TAKE_WHOLE_STEP_AIM: 230.402 -> 230 and 231); a
--   failed point is banned alone, 0.1 square, 3000 brain ticks
--   (PT2_DBL_SO_POS_BAN), not a +/-5 degree angle band.
-- REFIT pair refit_dblso_off / refit_dblso_on (2026-12-20).
--
-- Andrew, Dec 20 2026, on hvm23 r01_g05_chew (seed 12149105, HELM p0-1 vs
-- MAST p2-3, Chew Toy 3 Corners): from that angle the shell "either hits
-- pill 5 or base 1, both of which should have disqualified that standoff
-- pt". Fix: option B (re-check the plan's aim from the centre of the
-- standoff square, and from the tank's real square when it arrives).
--
-- THE CASE, g05 p0 (HELM), brain t 23511 (engine 47022):
--   PT2_DRIVE A=(141,125) goal_target=(141,126) so=(146.06,131.33)
--   deg=142.0 aim=6 kills=2 build=2 (chain 5-4).
-- Brain pill #5 = Log Viewer #6 (141,125), the pill the tank shoots;
-- brain #4 = Log Viewer #5 (141,126), the chain partner; base #1 (143,126)
-- is MAST's. From the exact point only aims 5, 6 and 7 reach (141,125).
-- From the centre of square (146,131) aim 6 falls short, aims 3 and 7 land
-- on base #1, the rest land on (141,126). From (147,132), where the tank
-- sat, aim 6 lands on base #1.
--
-- THE START, engine 46000 (brain 23000), about 10 s before the plan.
--
-- THE MAP, maps/refit_dblso_on.map (the pair's maps are the same file),
-- is g05's whole field at engine 46000 from the series' brainrec.btr
-- (debug series 20261220_191007_1, part 5), made by
-- gh_util_tests/work/refit_dblso/mkmap.py. It is p0's view of the terrain:
-- enemy mines it could not see are not in it. Its bbox midpoint is
-- (126,126), so file squares = game squares.
--
-- THE STATE (engine 46000, from the .wbv via Log Viewer -dump): every
-- pill's square, owner and armour; the pills in tanks (p2: #0, #1); every
-- base's owner and stock; all 4 tanks' squares, headings (brainrec) and
-- stocks. No pill anger, health or damage is scripted.
--
-- STAGING (REFIT rule 7: hard-coded similar goals are OK):
--  - p0: cfg=TEST_FORCE_GOAL=attack_pill:141:126 (g05's goal pill) and
--    cfg=TEST_FORCE_PT2_DEG=141:125:142 (start pill (141,125), ring points
--    within 2.5 deg of 142 deg: g05's plan). The pin lets go once the brain
--    bans an angle; then p0 plans by itself.
--  - p1 (HELM), p2 and p3 (MAST, preset=mast) run the real brain, fresh,
--    from their g05 squares. Nothing is held after the start.
--
-- THE CHECK (script verdict), within RUN_END engine ticks of the start.
-- A stray is one of p0's shells landing on the partner pill (141,126)
-- before p0 has hit (141,125), or on base #1 (143,126), when p0's gun did
-- not point at that pill or base: the armour of that pill or base goes down
-- within STRAY_WINDOW engine ticks of a p0 shot (p0's shell count goes
-- down) while p0 is within 9 squares of it. At each shot the script takes
-- the one of (141,125), (141,126) and base #1 whose bearing from p0 is
-- closest to p0's gun direction. A shot that points at (141,126) and lands
-- there is a plain attack on the goal pill, not a stray (2026-12-20: the
-- first _on run fell back to a v1 attack on (141,126) and the old check
-- counted those hits).
-- The gun direction alone cannot split two pills side by side, so when p0's
-- ally /info messages reach on_chat, the script uses the pill p0 says it
-- attacks ("target=N", brain id, 0-based: 4 = (141,126), 5 = (141,125))
-- and keeps the gun direction only as the fallback.
--   off (WANT bug): a stray shows (the bad standoff point).
--   on  (WANT fix): no stray; the gate also wants one PT2_DBL_SO_BLOCKED
--                   line (the plan is dropped and its angle banned).
-- The pair differs only in TOKENS/WANT: off runs
-- cfg=PT2_DBL_STANDOFF_CLEAR_SHOT=false, on runs the HELM default (true).
--
-- THE JUDGE (2026-12-21): gh_util_tests/work/refit_dblso/intent_check.py
-- <gate.log> <session dir> decides the pair, not this script's verdict.
-- It takes p0's intent from its own print2 MSG_TX target=N lines, which
-- on_chat never sees, so this script falls back to the gun direction and
-- cannot split the two pills side by side. Read this script's PASS / FAIL
-- as a hint; INTENT_CHECK strays=0 is the pass for _on, strays>0 for _off.
--
-- THE GATE (2026-12-21, Andrew after on9: "the stray is fine"): the run
-- does not end on the first stray. It runs until both pills (141,125) and
-- (141,126) are dead (armour 0, or in a tank), or RUN_END (90 s). PASS =
-- both pills dead, p0 not killed, and at most MAX_STRAYS stray shells.
-- The stray count is logged (DBLSO_RESULT strays=N).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min).
--
-- GATE: ticks=9600 bots=0 ai=yesfull gametype=tournament seed=12149105
-- (no print2 line wanted: since Dec 21 the plan is kept, not dropped)

local KNOB   = ""
local PIN    = "cfg=TEST_FORCE_GOAL=attack_pill:141:126;cfg=TEST_FORCE_PT2_DEG=141:125:142"
local ENEMY  = "preset=mast"
local WANT   = "fix"          -- "bug" or "fix"
local TAG    = "DBLSO"

local RUN_END      = 9000     -- engine ticks after the start (90 s)
local MAX_STRAYS   = 1        -- stray shells a pass may have
local STRAY_WINDOW = 40       -- engine ticks from a p0 shot to the armour drop
local NEAR         = 9        -- squares from p0 to the hit pill or base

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
            target_hit = nil, strays = {}, first_stray = nil, dead = {}, p0_died = nil, near_so = nil }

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
  if p == 0 then A.p0_died = g.tick() end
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
    if not A.dead[n] and (not pl or pl.in_tank or (pl.armour or 0) <= 0) then
      A.dead[n] = tick
      g.log(string.format("%s_PILL_DEAD t=%d (+%d) #%d", TAG, tick, rt, n - 1))
    end
  end
  local b1 = g.base(BASE1)
  if b1 and A.base_arm and b1.armour < A.base_arm then
    g.log(string.format("%s_BASE_HIT t=%d (+%d) base#%d (%d,%d) armour=%d p0_shot=%s", TAG, tick, rt, BASE1 - 1,
      b1.x, b1.y, b1.armour, recent and "yes" or "no"))
    if recent and A.aim ~= "base" and dist(m0, b1.x, b1.y) <= NEAR then stray(g, tick, "base", b1.x, b1.y, b1.armour) end
  end
  if b1 then A.base_arm = b1.armour end
  local done = rt >= RUN_END or (A.dead[PARTNER] and A.dead[TARGET])
  if done then
    phase = "done"
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("strays=%d first=%s target_hit=%s p0_shots=%d target_dead=%s partner_dead=%s p0_died=%s list=%s",
    #A.strays, rel(A.first_stray), rel(A.target_hit), A.shots, rel(A.dead[TARGET]), rel(A.dead[PARTNER]),
    rel(A.p0_died), (#A.strays > 0) and table.concat(A.strays, ",") or "-")
  g.log(string.format("%s_END t=%d (+%s)", TAG, g.tick(), rel(g.tick())))
  g.log(TAG .. "_RESULT " .. s)
  local bug = #A.strays > 0
  if WANT == "bug" then
    return bug, (bug and "p0's shells landed on the partner pill or base #1 (the bug shows): "
                     or "no stray shell: ") .. s
  end
  local both = A.dead[TARGET] and A.dead[PARTNER]
  local ok = both and not A.p0_died and #A.strays <= MAX_STRAYS
  local why = (not both and "both pills not dead in 90 s: ")
           or (A.p0_died and "p0 was killed: ")
           or (#A.strays > MAX_STRAYS and "more than " .. MAX_STRAYS .. " stray shell: ")
           or "both pills dead, p0 alive, strays within limit: "
  return ok, why .. s
end
