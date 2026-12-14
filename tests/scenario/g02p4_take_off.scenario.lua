-- g02p4_take_off -- SEND_STEER_YIELD_ATTACK_TARGET, SEND_STEER_DROP_ON_JOB_END
-- and QUICK_REPAIR_NO_NEGATIVE_SCORE false for p0-1 (the BEFORE run).
-- REFIT video pair g02p4_take_off / g02p4_take_on for the 2026-12-14 fixes:
--   SEND_STEER_YIELD_ATTACK_TARGET: a predicted shot at the sent builder
--     from the pill our attack_pill goal shoots tries no steer spot; the
--     send waits and the take keeps firing.
--   SEND_STEER_DROP_ON_JOB_END: a builder job's end (and QUICK_REPAIR_ABORT)
--     drops the send-steer lock the job's send made.
--   QUICK_REPAIR_NO_NEGATIVE_SCORE: a quick repair with a pool score below
--     0 does not send the builder.
--
-- THE CASE, hvm11 g02 (HELM p0-1 vs MAST p2-3), debug session
-- winbolo-combined/build/debug_sessions/20261214_160405_1_part9of28:
--   brain t=43501: p0 takes enemy pill #4 (116,142); its builder places our
--   pill #2 (115,142) beside it as cover. t=44082 shoot_pill.
--   t=44155: a quick repair top-up of #2 (armour 10, our own shells hit it)
--   sends the builder; #4's predicted shot at him makes a send-steer lock
--   to (107,134). The tank stops firing at #4. t=44179 QUICK_REPAIR_ABORT,
--   but the lock holds; t=44222 SEND_STEER_DROP why=goal, take dropped.
--   t=44904: the same chain for a 1-armour top-up (pool score -44); the
--   take is dropped for good at t=45089 (attack_base).
--
-- THE MAP, maps/g02p4_take_off.map (the _on map is the same file), is g02's
-- whole field at engine tick 87980 (brain t=43990) from the session's
-- brainrec.btr: terrain with the take's walls, roads and cut forest; the 16
-- pills and 16 bases in g02's order; the 4 starts. Made with btr_state.py +
-- g066_map.py (gh_util_tests/tools, not in the tree). Its terrain midpoint
-- is (126,126): no recentre.
--
-- THE STATE, set by this script from the same frame (btr + player jsonl):
-- every pill's owner and armour, the carried pills, every base's owner and
-- stocks, each tank's square, facing and stocks:
--   #4 (116,142) enemy (p2), armour 13; #2 (115,142) ours (p0), armour 15,
--     the blitz blocker p0's builder put beside #4 at g02 t=43651
--   p0 (ours)  (110,136) HELM, a40 s32 m40 t10 (g02: attack_pill #4, in range)
--   p1 (ours)  (116,132) HELM, a40 s29 m0 t6
--   p2 (enemy) (136,129) preset=mast, a40 s31 m0 t4
--   p3 (enemy) (127,118) preset=mast, a40 s30 m11 t10, carries #7
-- Nothing is scripted after the start: no pill anger, health or damage.
--
-- NOT COPIED: what each brain remembers (all start fresh); positions inside
-- a square; tank speeds (all start still); pill anger; p0's builder, out
-- at (111,137) finishing the take's walls in g02 (here it starts in the
-- tank); the game clock (g02 was about 14 min 40 s in).
--
-- STAGED, NOT A REPLAY (Andrew, Dec 14: "contrive a situation to make it
-- happen"): the frame is 9 brain ticks before g02's shoot_pill, after the
-- fast setup began, so the arena starts in the take with #2 already on
-- #4's fire line. Every bot starts fresh; nothing after the start is
-- scripted.
--
-- THE MECHANISM: #2 sits between #4 and p0's standoff, so #4's shells at
-- p0 land on #2 (1 armour a shot). Quick repair predicts #2 dies before #4
-- and sends the builder to top it up; #4 would also hit the builder, so
-- the send picks a steer spot (107,134) and locks the tank there: it
-- turns away and stops firing at #4. QUICK_REPAIR_ABORT does not free the
-- lock; it drops on armour loss or a goal change, and the take is lost.
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min). The arena start (+0) is
-- g02's brain t=43990 (the first send was at g02 t=44155, 165 brain ticks
-- later).
--
-- RESULT (logged, G02P4_RESULT): #4's armour and owner over time, its death,
-- who picked it up, p0's goal is in print2 (FINAL_SCORES cur=). PASS = #4
-- dies (armour 0) before RUN_END.
-- This BEFORE run is meant to drop the take (#4 lives), so it FAILs.
--
-- GATE: ticks=4600 bots=0 ai=yesfull gametype=tournament
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only g02p4_take_off --run-skipped

local TOKENS = "cfg=SEND_STEER_YIELD_ATTACK_TARGET=false;cfg=SEND_STEER_DROP_ON_JOB_END=false;"
            .. "cfg=QUICK_REPAIR_NO_NEGATIVE_SCORE=false"
local RUN_END = 4000                  -- engine ticks after the start (40 s)
local P4 = 5                          -- script n = g02 # + 1
local TAG = "G02P4"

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
local A = { start = nil, died = nil, ours = nil, last = nil }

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
  local s = string.format("p4_died=%s p4_ours_in_tank=%s tokens=%s",
    A.died and ("+" .. A.died) or "no", A.ours and ("+" .. A.ours) or "no", TOKENS)
  g.log(TAG .. "_RESULT " .. s)
  if not A.died then return false, "#4 still alive at +" .. RUN_END .. "; " .. s end
  return true, s
end
