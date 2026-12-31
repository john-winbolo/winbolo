-- g31b0_forest_off -- SHELL_PRED_FOREST_CLEAR false for p0-1 (the BEFORE run).
-- REFIT pair g31b0_forest_off / g31b0_forest_on (2026-12-14):
--   Andrew: "bot0 tick 2759 had an LGM die carelessly. it should have done
--   better."
--   SHELL_PRED_FOREST_CLEAR: a shell that hits a forest square turns it to
--     grass (shells.c mapSetPos). The send check (danger.pill_shot_predict,
--     danger.lgm_certain_death) now lets a later shell fly on over a forest
--     an earlier shell cleared. Before, it ended every later shell on that
--     forest too, and called a real kill a near miss.
--
-- THE CASE, hvm12 g31 (HELM p0-1 vs MAST p2-3, Chew Toy 3 Corners, seed
-- 12147131), debug session
-- winbolo-combined/build/debug_sessions/20261214_194648_1_hvm12_g31chew_L_part1of12:
--   brain t=2352: p0 attacks neutral pill #2 (113,130) from (110,137),
--   through the forest west of the pill. t=2735: p0 kills #2. Its last
--   shells are still in the air. t=2741: TREPAIR_JOB road (111,134);
--   BUILDER_PILL_SHOT_PRED close miss_dist=0.52 how=miss: the check ends
--   four shells on forest (110,136). t=2742: the first shell hits
--   (110,136) and turns it to grass. The others fly on and hit forest
--   (109,136) and (109,135) at t=2758. The builder walks home over
--   (109,136) and dies at t=2759.
--
-- THE MAP, maps/g31b0_forest_off.map (the other map is the same file),
-- is g31's whole field at engine tick 4680 (brain t=2340) from the
-- session's brainrec.btr: terrain with its walls, roads and cut forest;
-- the 16 pills and 16 bases in g31's order; the 4 starts. Made with
-- btr_state.py + g066_map.py (gh_util_tests/tools, not in the tree). Its
-- terrain midpoint is (126,126): no recentre.
--
-- THE STATE, set by this script from the same frame (btr + player jsonl):
-- every pill's armour (all neutral), every base's owner and stocks, each
-- tank's square, facing and stocks:
--   #2 (113,130) neutral, armour 15: THE PILL
--   p0 (ours)  (110,139) HELM, a40 s40 m40 t14 (g31: attack_pill #2)
--   p1 (ours)  (112,115) HELM, a40 s40 m5 t18 (g31: attack_pill (111,127))
--   p2 (enemy) (140,138) preset=mast, a40 s31 m0 t10
--   p3 (enemy) (137,114) preset=mast, a30 s14 m0 t14
-- Nothing is scripted after the start: no pill anger, health or damage.
--
-- NOT COPIED: what each brain remembers (all start fresh); positions inside
-- a square; tank speeds (all start still); pill anger; builders out (p1
-- and p2 had one out); the game clock (g31 was about 47 s in).
--
-- Clock: game.tick() counts 100 a second (engine tick, 6,000 = 1 min).
-- Brain t is half the game tick (3,000 = 1 min). The arena start (+0) is
-- g31's brain t=2340.
--
-- RESULT (logged, G31B0_RESULT): p0's builder deaths (with the square),
-- p0's builder trips, #2's owner. The send decisions are print2 lines in
-- the debug session (BUILDER_PILL_SHOT_PRED, BPSP_SHELL, TREPAIR_JOB).
-- This BEFORE run shows the death: PASS here = p0's builder dies (the
-- script verdict) after a send the check called a near miss.
--
-- GATE: ticks=2400 bots=0 ai=yesfull gametype=tournament
-- GATE: print2=BUILDER_PILL_SHOT_PRED\st=\d+\sclose\s
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only g31b0_forest_off --run-skipped

local TOKENS = "cfg=SHELL_PRED_FOREST_CLEAR=false"
local RUN_END = 2000              -- engine ticks after the start
local P2 = 3                          -- script n = g31 # + 1
local TAG = "G31B0"
local WANT_DEAD = true

-- g31 engine tick 4680. Pills and bases in the map's order (script n =
-- g31 # + 1). All pills neutral.
local PILL_ARMOUR = { [0] = 13, 15, 15, 15, 15, 13, 15, 11, 14, 15, 12, 15, 15, 15, 9, 14 }
local BASES = {   -- owner seat, armour, shells, mines
  [0] = { 3, 90, 90, 90 }, { 0, 90, 90, 90 }, { 1, 90, 90, 90 }, { 0, 90, 90, 90 },
  { 0, 90, 54, 54 }, { 0, 90, 90, 90 }, { 3, 90, 63, 90 }, { 3, 90, 90, 90 },
  { 2, 90, 90, 90 }, { 2, 79, 90, 90 }, { 2, 90, 90, 90 }, { 1, 90, 90, 90 },
  { 1, 59, 74, 85 }, { 3, 90, 90, 90 }, { 2, 90, 90, 90 }, { 1, 90, 90, 90 },
}
local TANKS = {
  [0] = { x = 110, y = 139, dir = 42, armour = 40, shells = 40, mines = 40, trees = 14, team = 1, tok = TOKENS },
  [1] = { x = 112, y = 115, dir = 129, armour = 40, shells = 40, mines = 5, trees = 18, team = 1, tok = TOKENS },
  [2] = { x = 140, y = 138, dir = 219, armour = 40, shells = 31, mines = 0, trees = 10, team = 2, tok = "preset=mast" },
  [3] = { x = 137, y = 114, dir = 153, armour = 30, shells = 14, mines = 0, trees = 14, team = 2, tok = "preset=mast" },
}
local NAMES = { [0] = "HELM Jagger", [1] = "HELM Bowie", [2] = "MAST Elvis", [3] = "MAST Prince" }

local frame = 0
local spawned = {}
local phase = "setup"
local A = { start = nil, dead = 0, dead_at = {}, trips = 0, out = false, last = nil }

function on_choose_start(g, p) return (p % 4) + 1 end

local function rel(t) return (A.start and t) and tostring(t - A.start) or "-" end

local function place(g, p)
  local s = TANKS[p]
  g.teleport(p, s.x, s.y, s.dir)
  g.set_boat(p, false); g.set_speed(p, 0)
end

local function set_world(g)
  for i = 0, 15 do g.set_pill_armour(i + 1, PILL_ARMOUR[i]) end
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

function on_lgm_died(g, p, killer, mx, my, scripted)
  if phase ~= "run" or p ~= 0 then return end
  A.dead = A.dead + 1
  A.dead_at[#A.dead_at + 1] = string.format("+%s(%s,%s)", rel(g.tick()), tostring(mx), tostring(my))
  g.log(string.format("%s p0 builder died tick %d (+%s) at (%s,%s) killer=%s",
    TAG, g.tick(), rel(g.tick()), tostring(mx), tostring(my), tostring(killer)))
end

function on_tank_killed(g, p, killer, cause)
  if phase ~= "run" then return end
  g.log(string.format("%s tank killed tick %d (+%s) p%d killer=%s cause=%s",
    TAG, g.tick(), rel(g.tick()), p, tostring(killer), tostring(cause)))
end

local function watch(g, tick)
  local b = g.builder(0)
  local out = b ~= nil and b.state == "going"
  if out and not A.out then
    A.trips = A.trips + 1
    g.log(string.format("%s p0 builder out tick %d (+%d) state=%s job=%s at (%s,%s)",
      TAG, tick, tick - A.start, tostring(b.state), tostring(b.job), tostring(b.mx), tostring(b.my)))
  end
  A.out = out
  local p = g.pill(P2)
  local key = string.format("a%s o%s t%s", tostring(p and p.armour), tostring(p and p.owner),
                            tostring(p and p.in_tank))
  if key ~= A.last then
    A.last = key
    g.log(string.format("%s #2 tick %d (+%d) %s", TAG, tick, tick - A.start, key))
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
      local fp = g.pill(P2)
      g.log(string.format("%s start tick %d frame %d #2=(%d,%d) a%d tokens=%s",
        TAG, A.start, frame, fp.x, fp.y, fp.armour, TOKENS))
      phase = "run"
    end
    return
  end

  local rt = tick - A.start
  watch(g, tick)
  if rt % 100 == 0 then
    local t = g.tank(0)
    if t then
      g.log(string.format("%s state +%d p0 (%s,%s) a%s s%s t%s", TAG, rt, tostring(t.mx), tostring(t.my),
        tostring(t.armour), tostring(t.shells), tostring(t.trees)))
    end
  end
  if rt >= RUN_END then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("p0_builder_dead=%d at=%s trips=%d tokens=%s",
    A.dead, table.concat(A.dead_at, ","), A.trips, TOKENS)
  g.log(TAG .. "_RESULT " .. s)
  if WANT_DEAD then return A.dead >= 1, s end
  return A.dead == 0 and A.trips >= 1, s
end
