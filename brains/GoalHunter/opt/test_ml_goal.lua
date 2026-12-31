-- =========================================================================
-- test_ml_goal.lua -- standalone unit tests for the learned goal-cost
-- multiplier (C.ML_GOAL_MODE): features.lua, ml_model.lua, ml_goal.lua and
-- the hooks in goals.lua / init.lua.
--   * the knobs: "off" by default, no preset or level turns it on
--   * off = ml_goal.lua is not loaded by goals.lua, and every hook sits
--     behind the mode test, in the source and in opt/
--   * features: the vector's length and names, the kind one-hot and its
--     aliases, own and ally read as one side, distances and caps
--   * model: weights checks, a hand-worked network, the multiplier formula,
--     its 1/3..3 clamp, a = 0 and a single row giving 1
--   * replan: rows in pool order without rejected pools; "log" returns no
--     multipliers and "term" one per pool; no weights file = no multipliers;
--     a kind the replays never trained keeps a multiplier of exactly 1, and
--     a weights file may carry its own list of those kinds
--   * the snapshot JSON keeps every number exactly
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit test_ml_goal.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C     = require("constants")
local F     = require("features")
local MODEL = require("ml_model")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function near(a, b) return math.abs(a - b) < 1e-12 end

print("knobs")
check("mode on by default", C.ML_GOAL_MODE == "term", C.ML_GOAL_MODE)
check("lambda default 0.5", C.ML_GOAL_LAMBDA == 0.5, C.ML_GOAL_LAMBDA)
check("term logging off by default", C.ML_GOAL_LOG == false, C.ML_GOAL_LOG)
check("slim log line off by default", C.ML_GOAL_LOG_SLIM == false, C.ML_GOAL_LOG_SLIM)
local off_in = {}
local function scan(name, t, depth)
  if type(t) ~= "table" or depth > 4 then return end
  if t.ML_GOAL_MODE ~= nil then
    off_in[#off_in + 1] = name .. "=" .. tostring(t.ML_GOAL_MODE)
  end
  for k, v in pairs(t) do
    if type(v) == "table" then scan(name .. "." .. tostring(k), v, depth + 1) end
  end
end
scan("PRESETS", C.PRESETS, 0)
scan("MODE_LEVELS", C.MODE_LEVELS, 0)
scan("SIDE_SETTINGS", C.SIDE_SETTINGS, 0)
table.sort(off_in)
local want = "MODE_LEVELS.fixed.easy=off MODE_LEVELS.fixed.hard=off MODE_LEVELS.fixed.medium=off "
  .. "PRESETS.joust=off PRESETS.keel=off PRESETS.keel_focus=off PRESETS.keel_focus_bench=off "
  .. "PRESETS.keel_focus_loose=off PRESETS.keel_focus_raw=off PRESETS.mast=off "
  .. "SIDE_SETTINGS.horde=off SIDE_SETTINGS.survivor=off"
check("only the fixed mode and the released and scenario presets turn it off",
      table.concat(off_in, " ") == want, table.concat(off_in, " "))
for level, bundle in pairs(C.MODE_LEVELS.default) do
  local same = true
  for k, v in pairs(bundle) do same = same and C.MODE_LEVELS.fixed[level][k] == v end
  check("fixed " .. level .. " keeps the default level's values", same)
end
do
  local f = io.open("modes.txt", "r")
  local s = f and f:read("*a") or ""
  if f then f:close() end
  check("the lobby does not offer the fixed mode", s:find("[default]", 1, true) ~= nil
        and s:find("\n[fixed]", 1, true) == nil)
end

print("hooks")
local function slurp(path)
  local f = io.open(path, "r")
  if not f then return nil end
  local s = f:read("*a"); f:close(); return s
end
for _, file in ipairs({ "goals.lua", "init.lua", "opt/goals.lua", "opt/init.lua" }) do
  local src = slurp(file)
  if src == nil then
    check(file .. " readable", false, "missing")
  else
    local n, guarded, prev = 0, 0, ""
    for line in src:gmatch("[^\n]*") do
      if line:find('require("ml_goal")', 1, true) then
        n = n + 1
        if line:find('C.ML_GOAL_MODE ~= "off"', 1, true)
           or prev:find('C.ML_GOAL_MODE ~= "off"', 1, true) then
          guarded = guarded + 1
        end
      end
      if line:find("%S") then prev = line end
    end
    local want = file:find("goals") and 2 or 1
    check(file .. " has " .. want .. " hook(s)", n == want, n)
    check(file .. " hooks all behind the mode test", guarded == n, guarded)
    if file:find("goals") then
      check(file .. " multiplies the row cost",
            src:find("cost = cost * (state._mlg_mult[idx] or 1)", 1, true) ~= nil)
    end
  end
end

print("features")
check("N matches NAMES", F.N == #F.NAMES and F.N == 51, F.N)
check("alias refuel", F.canon_kind("refuel") == "refuel_at_base")
check("alias place_strategic", F.canon_kind("place_strategic") == "place_pill_strategic")
check("unknown kind is other", F.canon_kind("explore") == "other")
check("heat_pill is a kind", F.canon_kind("heat_pill") == "heat_pill")
local function name_idx(n)
  for i = 1, F.N do if F.NAMES[i] == n then return i end end
  error("no feature " .. n)
end
local snap = {
  me = { x = 10, y = 20, armour = 20, shells = 40, mines = 0, trees = 10,
         on_boat = true, builder_out = false, pills_carried = 2, since_spawn_s = 30 },
  game = { time_s = 900, team_size = 2 },
  pills = {
    { idx = 1, x = 13, y = 24, rel = "enemy", armour = 15, alive = true, carried = false },
    { idx = 2, x = 14, y = 24, rel = "enemy", armour = 6, alive = true, carried = false },
    { idx = 3, x = 40, y = 40, rel = "own", armour = 9, alive = true, carried = false },
    { idx = 4, x = 41, y = 40, rel = "neutral", armour = 0, alive = false, carried = false },
  },
  bases = {
    { idx = 0, x = 10, y = 36, rel = "own", armour = 45, shells = 30 },
    { idx = 1, x = 90, y = 90, rel = "enemy" },
  },
  tanks = { { x = 10, y = 28, rel = "enemy" }, { x = 11, y = 20, rel = "ally" } },
  recent = { hits_taken_5s = 4, own_pill_hit_by_enemy_10s = { 3 },
             prev_goal = "attack_pill", prev_target = 1 },
}
local v = F.vector(snap, { kind = "attack_pill", target = 1, x = 13, y = 24 })
check("vector length", #v == F.N, #v)
local all_num = true
for i = 1, F.N do if type(v[i]) ~= "number" or v[i] < 0 or v[i] > 1 then all_num = false end end
check("every feature in 0..1", all_num)
check("armour 20/40", v[name_idx("me_armour")] == 0.5)
check("on boat", v[name_idx("me_on_boat")] == 1)
check("carried 2/4", v[name_idx("me_pills_carried")] == 0.5)
check("game time", v[name_idx("game_time")] == 0.5)
check("bases friendly 1/2", v[name_idx("bases_friendly")] == 0.5)
check("pills enemy 2/4", v[name_idx("pills_enemy")] == 0.5)
check("pills dead 1/4", v[name_idx("pills_dead")] == 0.25)
check("hits 4/8", v[name_idx("hits_taken")] == 0.5)
check("enemy tank 8 squares", v[name_idx("enemy_tank_dist")] == 0.25)
check("friendly base 16 squares", v[name_idx("friendly_base_dist")] == 0.125)
check("kind one-hot", v[name_idx("kind_attack_pill")] == 1 and v[name_idx("kind_refuel_at_base")] == 0)
local ones = 0
for i = 1, #F.KINDS do ones = ones + v[name_idx("kind_" .. F.KINDS[i])] end
check("one-hot has one 1", ones == 1, ones)
check("cand dist 5/128", v[name_idx("cand_dist")] == 5 / 128, v[name_idx("cand_dist")])
check("target armour 15/15", v[name_idx("target_armour")] == 1)
check("target enemy", v[name_idx("target_enemy")] == 1 and v[name_idx("target_friendly")] == 0)
check("one other hostile pill near", v[name_idx("target_hostile_pills_near")] == 0.25)
check("is prev goal", v[name_idx("cand_is_prev_goal")] == 1 and v[name_idx("cand_is_prev_kind")] == 1)
local v2 = F.vector(snap, { kind = "attack_pill", target = 2, x = 14, y = 24 })
check("same kind, other target", v2[name_idx("cand_is_prev_goal")] == 0 and v2[name_idx("cand_is_prev_kind")] == 1)
local v3 = F.vector(snap, { kind = "refuel", target = 0 })
check("base target, square from the base", v3[name_idx("kind_refuel_at_base")] == 1
      and v3[name_idx("cand_dist")] == 0.125 and v3[name_idx("target_armour")] == 0.5
      and v3[name_idx("target_friendly")] == 1)
local v4 = F.vector(snap, { kind = "capture_base", target = 1 })
check("unknown base armour", v4[name_idx("target_known")] == 0 and v4[name_idx("target_armour")] == 0)
local v5 = F.vector(snap, { kind = "repair_pill", target = 3, x = 40, y = 40 })
check("target pill was hit", v5[name_idx("target_own_pill_hit")] == 1)
snap.pills[3].rel = "ally"
local v6 = F.vector(snap, { kind = "repair_pill", target = 3, x = 40, y = 40 })
local same = true
for i = 1, F.N do if v5[i] ~= v6[i] then same = false end end
check("own and ally read the same", same)
snap.pills[3].rel = "own"
local v7 = F.vector({}, { kind = "take_cover" })
check("empty snapshot still gives a full vector", #v7 == F.N and v7[name_idx("cand_has_pos")] == 0)
local reuse = F.vector(snap, { kind = "attack_pill", target = 1, x = 13, y = 24 }, v7)
same = (reuse == v7)
for i = 1, F.N do if reuse[i] ~= v[i] then same = false end end
check("out table is reused and refilled", same)

print("model")
local function zero_weights(n_in)
  local w = { version = 1, feature_version = F.VERSION, n_in = n_in, layers = {} }
  local sizes = { n_in, 3, 1 }
  for li = 1, 2 do
    local L = { w = {}, b = {} }
    for r = 1, sizes[li + 1] do
      L.w[r] = {}
      for c = 1, sizes[li] do L.w[r][c] = 0 end
      L.b[r] = 0
    end
    w.layers[li] = L
  end
  return w
end
local tiny = { version = 1, feature_version = 9, n_in = 2, layers = {
  { w = { { 1, -1 }, { 0.5, 0.5 } }, b = { 0, -1 } },
  { w = { { 2, -3 } }, b = { 0.25 } },
} }
check("tiny weights pass the check", MODEL.check(tiny, 2, 9) == nil, MODEL.check(tiny, 2, 9))
-- h1 = relu(3-1) = 2, h2 = relu(1.5+0.5-1) = 1, out = 4 - 3 + 0.25
check("hand-worked logit", MODEL.logit(tiny, { 3, 1 }) == 1.25, MODEL.logit(tiny, { 3, 1 }))
-- h1 = relu(-2) = 0, h2 = relu(0.5+1.5-1) = 1, out = -3 + 0.25
check("relu clips", MODEL.logit(tiny, { 1, 3 }) == -2.75, MODEL.logit(tiny, { 1, 3 }))
local sc = {}
check("scratch gives the same", MODEL.logit(tiny, { 3, 1 }, sc) == 1.25 and MODEL.logit(tiny, { 1, 3 }, sc) == -2.75)
check("wrong n_in refused", MODEL.check(tiny, 3, 9) ~= nil)
check("wrong feature version refused", MODEL.check(tiny, 2, 8) ~= nil)
tiny.layers[1].w[2][2] = nil
check("short row refused", MODEL.check(tiny, 2, 9) ~= nil)
tiny.layers[1].w[2][2] = 0 / 0
check("NaN refused", MODEL.check(tiny, 2, 9) ~= nil)
tiny.layers[1].w[2][2] = 0.5
tiny.layers[2].w[2] = { 1, 1 }; tiny.layers[2].b[2] = 0
check("two outputs refused", MODEL.check(tiny, 2, 9) ~= nil)
check("mult at the mean is 1", MODEL.multiplier(2, 2, 1) == 1)
check("liked row is cheaper", near(MODEL.multiplier(3, 2, 1), 0.5))
check("disliked row is dearer", near(MODEL.multiplier(1, 2, 1), 2))
check("lambda scales it", near(MODEL.multiplier(3, 2, 0.5), 1 / 1.5) and near(MODEL.multiplier(1, 2, 0.5), 1.5))
check("clamped low", MODEL.multiplier(100, 0, 1) == 1 / 3)
check("clamped high", MODEL.multiplier(-100, 0, 1) == 3)
check("lambda 0 is 1", MODEL.multiplier(100, 0, 0) == 1 and MODEL.multiplier(-100, 0, 0) == 1)
local ms = MODEL.multipliers({ 1, 2, 3 }, 3, 1)
check("multipliers against the mean", near(ms[1], 2) and ms[2] == 1 and near(ms[3], 0.5))
check("single row is 1", MODEL.multipliers({ 7 }, 1, 1)[1] == 1)
ms = MODEL.multipliers({ 4, 4, 4, 4 }, 4, 1)
check("equal scores are all 1", ms[1] == 1 and ms[4] == 1)
-- A skipped row is 1 and out of the mean: the rest are 1, 3 -> mean 2.
ms = MODEL.multipliers({ 1, 50, 3 }, 3, 1, nil, { [2] = true })
check("skipped row is exactly 1 and out of the mean", near(ms[1], 2) and ms[2] == 1 and near(ms[3], 0.5), ms[2])
ms = MODEL.multipliers({ 9, 5 }, 2, 1, nil, { true, true })
check("all rows skipped: all 1", ms[1] == 1 and ms[2] == 1)

print("goals.lua with the mode off")
local G = require("goals")
check("goals.lua loads", type(G) == "table" and type(G.pick_goal) == "function")
check("loading goals.lua does not load ml_goal", package.loaded["ml_goal"] == nil)

print("replan")
_G.OBJECT_TANK = _G.OBJECT_TANK or 0
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 2
_G.OBJECT_BUILDMAN = _G.OBJECT_BUILDMAN or 4
_G.OBJECT_PARACHUTE = _G.OBJECT_PARACHUTE or 5
local ML = require("ml_goal")
local world = {
  pills = {
    [7] = { mx = 13, my = 24, owner = "hostile", health = 15, in_tank = false, attack_tick = 0 },
    [2] = { mx = 40, my = 40, owner = "friendly", owner_player = 1, health = 9, in_tank = false, attack_tick = 990 },
    [5] = { mx = 41, my = 40, owner = "friendly", owner_player = 3, health = 0, in_tank = true },
  },
  bases = {
    [1] = { mx = 10, my = 36, owner = "friendly", obs_armour = 45, obs_shells = 30 },
    [0] = { mx = 90, my = 90, owner = "hostile" },
  },
}
local info = {
  player_number = 1, tankx = 10 * 256 + 77, tanky = 20 * 256 + 3, direction = 4,
  inboat = false, armour = 25, shells = 31, mines = 2, trees = 12, carried_pills = 1,
  man_status = C.LGM_MOVING, allies = 2 + 8,
  objects = {
    { type = _G.OBJECT_TANK, idnum = 5, x = 10 * 256, y = 28 * 256 + 128, info = _G.OBJECT_HOSTILE },
    { type = _G.OBJECT_TANK, idnum = 3, x = 11 * 256, y = 20 * 256, info = 0 },
    { type = _G.OBJECT_BUILDMAN, idnum = 40, x = 12 * 256, y = 22 * 256, info = _G.OBJECT_HOSTILE },
    { type = 99, x = 0, y = 0, info = 0 },
  },
}
local state = { tick = 1000, birth_tick = 0, player_number = 1,
                goal = { kind = "attack_pill", target_id = 7 } }
local pc = {
  [6] = { cost = 40, _pill_id = 7, goal = { kind = "attack_pill", mx = 13, my = 21 } },
  [1] = { cost = 55, goal = { kind = "refuel_at_base", target_id = 1, mx = 10, my = 36 } },
  [3] = { cost = 20, _reject = "x", goal = { kind = "capture_base", target_id = 0, mx = 90, my = 90 } },
  [14] = { cost = 70, goal = { kind = "take_cover", mx = 9, my = 19 } },
  [9] = { cost = 5 },
}
local rows = ML.rows(pc)
check("rows: pool order, no rejected or goal-less pool",
      #rows == 3 and rows[1].pool == 1 and rows[2].pool == 6 and rows[3].pool == 14, #rows)

info.armour = 30; ML.note_tick(state, info)
state.tick = 1001; info.armour = 25; ML.note_tick(state, info)
state.tick = 1002; ML.note_tick(state, info)
local s = ML.snapshot(state, world, info, rows)
check("snapshot me", s.me.x == 10 + 77 / 256 and s.me.y == 20 + 3 / 256 and s.me.armour == 25
      and s.me.builder_out == true and s.me.builder_dead == false and s.me.heading == 4)
check("snapshot hits", s.recent.hits_taken_5s == 1, s.recent.hits_taken_5s)
check("snapshot team size", s.game.team_size == 2, s.game.team_size)
check("snapshot pills sorted", #s.pills == 3 and s.pills[1].idx == 2 and s.pills[2].idx == 5 and s.pills[3].idx == 7)
check("snapshot pill rel", s.pills[1].rel == "own" and s.pills[2].rel == "ally" and s.pills[3].rel == "enemy")
check("snapshot carried dead pill", s.pills[2].carried == true and s.pills[2].alive == false)
check("snapshot own pill hit", #s.recent.own_pill_hit_by_enemy_10s == 1 and s.recent.own_pill_hit_by_enemy_10s[1] == 2)
check("snapshot bases", #s.bases == 2 and s.bases[1].idx == 0 and s.bases[1].rel == "enemy"
      and s.bases[1].armour == nil and s.bases[2].armour == 45)
check("snapshot tanks", #s.tanks == 2 and s.tanks[1].rel == "enemy" and s.tanks[1].y == 28.5
      and s.tanks[1].slot == 5 and s.tanks[2].rel == "ally")
check("snapshot builders", #s.builders == 1 and s.builders[1].rel == "enemy" and s.builders[1].x == 12
      and s.builders[1].slot == nil)
check("snapshot tick is the server's, key in game", s.tick == 2004 and s.game.key == "mlgoal")
check("snapshot pill and base squares are centres", s.pills[3].x == 13.5 and s.bases[2].y == 36.5
      and s.candidates[1].x == 10.5)
local vt = F.vector(s, { kind = "attack_tank", target = 5 })
check("attack_tank finds its tank by slot", vt[name_idx("cand_has_pos")] == 1
      and vt[name_idx("target_enemy")] == 1 and vt[name_idx("target_enemy_tank_dist")] == 0)
local vb = F.vector(s, { kind = "kill_lgm", x = 12, y = 22 })
check("kill_lgm without a slot uses its own square", vb[name_idx("cand_has_pos")] == 1
      and vb[name_idx("target_enemy")] == 0)
check("snapshot prev goal", s.recent.prev_goal == "attack_pill" and s.recent.prev_target == 7)
check("snapshot candidates", #s.candidates == 3 and s.candidates[2].kind == "attack_pill" and s.candidates[2].target == 7)
local vp = F.vector(s, s.candidates[2])
check("attack_pill row: target from the pool row, distance to the pill itself",
      vp[name_idx("target_enemy")] == 1 and vp[name_idx("target_armour")] == 1
      and vp[name_idx("cand_dist")] > 4 / 128)
local js = ML.snapshot_json(s)
check("json keeps the tank x exactly", js:find('"x":10.30078125', 1, true) ~= nil, js:sub(1, 120))
check("json leaves unknown base armour out", js:find('{"idx":0,"x":90.5,"y":90.5,"rel":"enemy"}', 1, true) ~= nil)
check("json game object", js:find('"game":{"key":"mlgoal","time_s":', 1, true) ~= nil)
check("json builders", js:find('"builders":[{"x":12,"y":22,"rel":"enemy"}]', 1, true) ~= nil)
check("json time", js:find('"time_s":20.039999999999999', 1, true) ~= nil)

state.tick = 1300; info.dead = true; ML.note_tick(state, info)
state.tick = 1400; info.dead = nil; ML.note_tick(state, info)
state.tick = 1450
s = ML.snapshot(state, world, info, rows)
check("death restarts the spawn clock and the hits", s.me.since_spawn_s == 1 and s.recent.hits_taken_5s == 0,
      s.me.since_spawn_s)

-- No weights file sits beside this test, so "term" has nothing to apply.
ML.set_weights(nil)
C.ML_GOAL_MODE = "term"
local had_file = (ML.weights() ~= nil)
if had_file then
  print("  note: an ml_weights.lua is present; skipping the no-weights case")
else
  check("term without weights: no multipliers", ML.replan(state, world, info, pc, false) == nil)
end

local w = zero_weights(F.N)
check("zero weights accepted", ML.set_weights(w) == true)
local m = ML.replan(state, world, info, pc, false)
check("term, flat model: every row 1", m and m[1] == 1 and m[6] == 1 and m[14] == 1 and m[3] == nil)
-- Make the model like attack_pill: one hidden unit copies that one-hot.
w.layers[1].w[1][name_idx("kind_attack_pill")] = 1
w.layers[2].w[1][1] = 3
C.ML_GOAL_LAMBDA = 1.0
m = ML.replan(state, world, info, pc, false)
-- Pool 14 is take_cover, a kind no replay trained: it stays at 1 and out of
-- the mean. The others score 0 and 3: mean 1.5, d = -1.5, 1.5.
check("term: liked pool cheaper, the other dearer",
      m and near(m[6], 1 / 2.5) and near(m[1], 2.5), m and m[6])
check("term: untrained kind is exactly 1", m and m[14] == 1, m and m[14])
-- Even when the network would score it far from the rest.
w.layers[1].w[2][name_idx("kind_take_cover")] = 1
w.layers[2].w[1][2] = -40
m = ML.replan(state, world, info, pc, false)
check("term: an untrained kind's score moves nothing",
      m and m[14] == 1 and near(m[6], 1 / 2.5) and near(m[1], 2.5), m and m[14])
w.layers[1].w[2][name_idx("kind_take_cover")] = 0
w.layers[2].w[1][2] = 0
for _, k in ipairs({ "wait_for_lgm", "take_cover", "kill_me_wait", "other",
                     "repair_pill", "place_pill_strategic", "place_strategic", "explore" }) do
  check("untrained: " .. k, F.UNTRAINED_KINDS[F.canon_kind(k)] == true)
end
for _, k in ipairs({ "refuel", "flee_to_base", "attack_pill", "capture_base", "attack_tank",
                     "defend_pill", "kill_lgm", "reposition", "heat_pill" }) do
  check("trained: " .. k, F.UNTRAINED_KINDS[F.canon_kind(k)] == nil)
end
-- A weights file's own list replaces the default one.
check("no list in the file: the default set", MODEL.untrained_kinds(w, F.UNTRAINED_KINDS) == F.UNTRAINED_KINDS)
w.untrained_kinds = { "attack_pill" }
check("a file with a list still passes the check", MODEL.check(w, F.N, F.VERSION) == nil)
local own = MODEL.untrained_kinds(w, F.UNTRAINED_KINDS)
check("the file's list is used", own.attack_pill == true and own.take_cover == nil and own.repair_pill == nil)
m = ML.replan(state, world, info, pc, false)
-- attack_pill (pool 6) is now out; refuel and take_cover both score 0.
check("term: the file's list decides who is scored",
      m and m[6] == 1 and m[1] == 1 and m[14] == 1, m and m[6])
w.untrained_kinds = {}
m = ML.replan(state, world, info, pc, false)
-- Nothing is out: logits 0, 3, 0, mean 1, d = -1, 2, -1.
check("term: an empty list scores every kind",
      m and near(m[6], 1 / 3) and near(m[1], 2) and near(m[14], 2), m and m[14])
w.untrained_kinds = { 7 }
check("a list of non-strings is refused", MODEL.check(w, F.N, F.VERSION) ~= nil)
w.untrained_kinds = "take_cover"
check("a list that is not a table is refused", MODEL.check(w, F.N, F.VERSION) ~= nil)
w.untrained_kinds = nil
-- A place-pill row stands at the tank, as its replay candidate does.
local pc_place = { [8] = { cost = 30, goal = { kind = "place_pill_strategic", mx = 60, my = 70 } },
                   [1] = pc[1] }
local rows_place = ML.rows(pc_place)
local s_place = ML.snapshot(state, world, info, rows_place)
check("place-pill candidate is at the tank",
      s_place.candidates[2].kind == "place_pill_strategic"
      and s_place.candidates[2].x == s_place.me.x and s_place.candidates[2].y == s_place.me.y
      and s_place.candidates[1].x == 10.5, s_place.candidates[2].x)
C.ML_GOAL_LAMBDA = 0.25
m = ML.replan(state, world, info, pc, false)
check("term: lambda from C", m and near(m[6], 1 / 1.375) and near(m[1], 1.375), m and m[6])
C.ML_GOAL_LAMBDA = -5
m = ML.replan(state, world, info, pc, false)
check("term: a negative lambda is 0", m and m[6] == 1 and m[1] == 1)
C.ML_GOAL_LAMBDA = 1.0
m = ML.replan(state, world, info, pc, true)
check("term: a quiet look ahead is priced the same", m and near(m[6], 1 / 2.5))
check("term leaves nothing pending", state._mlg_pending == nil)
check("empty pool cache: nil", ML.replan(state, world, info, {}, false) == nil)

C.ML_GOAL_MODE = "log"
check("log: no multipliers", ML.replan(state, world, info, pc, false) == nil)
local p = state._mlg_pending
check("log: a line is pending with features and scores",
      p ~= nil and #p.rows == 3 and #p.feats[1] == F.N and p.logits[2] == 3 and near(p.mults[2], 1 / 2.5)
      and p.mults[3] == 1)
check("log: a quiet look ahead leaves the pending line alone",
      ML.replan(state, world, info, pc, true) == nil and state._mlg_pending == p)
local direct = F.vector(p.snap, p.snap.candidates[2])
same = true
for i = 1, F.N do if direct[i] ~= p.feats[2][i] then same = false end end
check("log: features are features.lua on the snapshot", same)
state.tick = state.tick + 1
ML.picked(state, { kind = "attack_pill", target_id = 7, mx = 13, my = 24 })
check("log: a stale pending line is dropped, not written", state._mlg_pending == nil)

C.ML_GOAL_LOG_NAME = "unittest"
local log_path = "ml_goal_log/unittest_p1.jsonl"
os.remove(log_path)
ML.replan(state, world, info, pc, false)
ML.picked(state, { kind = "attack_pill", mx = 13, my = 21 })
local line = slurp(log_path)
check("log: one line written", line ~= nil and select(2, line:gsub("\n", "")) == 1)
line = line or ""
check("log: the label is candidate 1 (counted from 0)",
      line:find('"label":{"kind":"attack_pill","cand":1}', 1, true) ~= nil)
check("log: the model's order, best first", line:find('"model_order":[1,0,2]', 1, true) ~= nil)
check("log: snapshot, rows and features are there",
      line:find('"snapshot":{"tick":', 1, true) ~= nil and line:find('"rows":[{"pool":1,', 1, true) ~= nil
      and select(2, line:gsub('"features":%[', "")) == 3 and line:find('"key":"unittest"', 1, true) ~= nil)
ML.replan(state, world, info, pc, false)
ML.picked(state, { kind = "explore", mx = 1, my = 1 })
line = slurp(log_path) or ""
check("log: a second line, and a winner from outside the pools has no row",
      select(2, line:gsub("\n", "")) == 2 and line:find('"label":{"kind":"explore","cand":-1}', 1, true) ~= nil)

print("term with ML_GOAL_LOG")
-- The log file stays open once written, so count its lines rather than
-- remove it between checks.
local function n_lines() return select(2, (slurp(log_path) or ""):gsub("\n", "")) end
local function last_line()
  local last = ""
  for l in (slurp(log_path) or ""):gmatch("[^\n]+") do last = l end
  return last
end
C.ML_GOAL_MODE = "term"
C.ML_GOAL_LOG = false
local n0 = n_lines()
local m_plain = ML.replan(state, world, info, pc, false)
check("term, log off: nothing pending", m_plain ~= nil and state._mlg_pending == nil)
ML.picked(state, { kind = "attack_pill", mx = 13, my = 21 })
check("term, log off: nothing written", n_lines() == n0, n_lines())
C.ML_GOAL_LOG = true
local m_log = ML.replan(state, world, info, pc, false)
check("term, log on: the same multipliers",
      m_log ~= nil and m_log[1] == m_plain[1] and m_log[6] == m_plain[6] and m_log[14] == m_plain[14])
p = state._mlg_pending
check("term, log on: a line is pending", p ~= nil and #p.rows == 3 and near(p.mults[2], 1 / 2.5))
local m_quiet = ML.replan(state, world, info, pc, true)
check("term, log on: a quiet look ahead is priced and leaves the line alone",
      m_quiet ~= nil and m_quiet[6] == m_plain[6] and state._mlg_pending == p)
ML.picked(state, { kind = "attack_pill", mx = 13, my = 21 })
check("term, log on: one line written", n_lines() == n0 + 1, n_lines())
line = last_line()
check("term, log on: cost before the multiplier, and the multiplier",
      line:find('{"pool":6,"kind":"attack_pill","target":7,"cost":40,', 1, true) ~= nil
      and line:find('"mult":0.40000000000000002', 1, true) ~= nil, line:sub(1, 80))
check("term, log on: label and model order",
      line:find('"label":{"kind":"attack_pill","cand":1}', 1, true) ~= nil
      and line:find('"model_order":[1,0,2]', 1, true) ~= nil)
C.ML_GOAL_LOG_SLIM = true
ML.replan(state, world, info, pc, false)
ML.picked(state, { kind = "attack_pill", mx = 13, my = 21 })
check("slim: one more line", n_lines() == n0 + 2, n_lines())
line = last_line()
check("slim: no snapshot, no features",
      line:find('"snapshot"', 1, true) == nil and line:find('"features"', 1, true) == nil, line:sub(1, 80))
check("slim: tick, player, rows with cost and multiplier, label, order",
      line:find('{"v":1,"slim":true,"tick":' .. (state.tick * 2)
                .. ',"player":1,"lambda":1,"rows":[{"pool":1,', 1, true) ~= nil
      and line:find('{"pool":6,"kind":"attack_pill","target":7,"cost":40,"logit":3,"mult":0.40000000000000002}', 1, true) ~= nil
      and line:find('"label":{"kind":"attack_pill","cand":1}', 1, true) ~= nil
      and line:find('"model_order":[1,0,2]', 1, true) ~= nil, line:sub(1, 120))
C.ML_GOAL_LOG_SLIM = false
C.ML_GOAL_MODE = "log"
check("log with ML_GOAL_LOG: still no multipliers",
      ML.replan(state, world, info, pc, false) == nil and state._mlg_pending ~= nil)
check("log with ML_GOAL_LOG: a quiet look ahead is not priced",
      ML.replan(state, world, info, pc, true) == nil)
state._mlg_pending = nil
C.ML_GOAL_MODE = "off"
n0 = n_lines()
check("off with ML_GOAL_LOG: nothing", ML.replan(state, world, info, pc, false) == nil
      and state._mlg_pending == nil)
ML.picked(state, { kind = "attack_pill", mx = 13, my = 21 })
check("off with ML_GOAL_LOG: nothing written", n_lines() == n0, n_lines())
os.remove(log_path)
C.ML_GOAL_LOG = false
C.ML_GOAL_LOG_NAME = "mlgoal"

C.ML_GOAL_MODE = "bogus"
check("unknown mode: nil", ML.replan(state, world, info, pc, false) == nil and state._mlg_pending == nil)
C.ML_GOAL_MODE = "off"

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
