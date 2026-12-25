-- features.lua -- (snapshot, candidate) -> feature vector for the learned
-- goal-cost multiplier (ml_goal.lua, C.ML_GOAL_MODE).
--
-- PURE: no require, no globals, no GoalHunter state, nothing but the two
-- tables it is handed and the math library. The same file is run two ways:
--   * in the game, by ml_goal.lua, on a snapshot it builds from world/info;
--   * offline, by tools/ml_goal_features.lua, on snapshot JSON lines written
--     from replays (or by the bot's own log mode), under LuaJIT or Lua 5.4.
-- Both must give the same numbers bit for bit, so only +, -, *, / and
-- math.sqrt are used on the way to a feature (all exact under IEEE 754), and
-- nothing here may depend on pairs() order.
--
-- SNAPSHOT (what M.vector reads; every field may be missing). The full row
-- format, with the fields this file ignores (name, group, split, label,
-- game.key, tanks[].slot apart from target lookup), is the replay dataset's
-- SCHEMA.md:
--   me     = { x, y (squares, float), armour, shells, mines, trees,
--              on_boat, builder_out, builder_dead, pills_carried,
--              since_spawn_s }
--   game   = { time_s, team_size }
--   pills  = { { idx, x, y (square centre, .5), rel = "own|ally|enemy|neutral",
--                armour (0..15), alive, carried }, ... }
--   bases  = { { idx, x, y, rel, armour (0..90 or nil), shells (or nil) }, ... }
--   tanks    = { { slot, x, y, rel = "ally|enemy" }, ... }     -- visible only
--   builders = { { slot, x, y, rel = "ally|enemy" }, ... }     -- visible only
--   recent = { hits_taken_5s, own_pill_hit_by_enemy_10s = { idx, ... },
--              prev_goal, prev_target }
-- CANDIDATE: { kind, target (pill idx, base idx or tank slot, or nil), x, y }
--   x, y are only used when `target` names nothing in the snapshot.
--
-- NOT READ: pills[].interval (the pill's true fire interval). The replay rows
-- carry it, but the brain is not told it -- it only keeps its own estimate
-- from the hits it has seen -- so a model trained on it would be fed a
-- different number in the game. me.builder_dead is the other way round: the
-- bot writes it, replay rows do not, and a missing value reads as 0.
--
-- "own" and "ally" are read as one side ("friendly") everywhere below: the
-- bot cannot always tell its own deployed pill from a team mate's.
--
-- Changing the list, the order or the scaling of the features changes what a
-- trained weights file means: bump M.VERSION when you do, and ml_goal.lua
-- will refuse a weights file trained on another version.

local M = {}

M.VERSION = 1

-- Candidate kinds, in one-hot order. GoalHunter goal.kind names, plus
-- heat_pill (shooting your own pill so it fires faster when the enemy
-- arrives), which human players do and GoalHunter has no pool for. Any other
-- kind lands in "other".
M.KINDS = {
  "refuel_at_base", "defend_pill", "capture_base", "capture_pill",
  "repair_pill", "attack_pill", "attack_base", "place_pill_strategic",
  "attack_tank", "reposition", "wait_for_lgm", "kill_lgm", "take_cover",
  "kill_me_wait", "heat_pill", "other",
}

-- Kinds whose one-hot input no replay row ever trained: goals human players'
-- replays do not show (waiting, taking cover), and the builder jobs, which
-- the replays label in a separate stream that never competes with the tank's
-- goals. The network's score for such a row is whatever its starting weights
-- happened to be, so it is not used: the row's multiplier is exactly 1 and
-- its score is left out of the mean the other rows are measured against.
-- tools/ml_goal_train.py leaves the same kinds out of training. This is the
-- default: a weights file trained on more (or fewer) kinds carries its own
-- untrained_kinds list, which is used instead (ml_model.untrained_kinds).
M.UNTRAINED_KINDS = {
  wait_for_lgm = true, take_cover = true, kill_me_wait = true, other = true,
  repair_pill = true, place_pill_strategic = true,
}

-- Pool names that differ from the goal.kind they produce.
M.KIND_ALIAS = {
  refuel          = "refuel_at_base",
  flee_to_base    = "refuel_at_base",
  place_strategic = "place_pill_strategic",
  place_pill      = "place_pill_strategic",
}

local KIND_INDEX = {}
for i = 1, #M.KINDS do KIND_INDEX[M.KINDS[i]] = i end
local KIND_OTHER = KIND_INDEX.other

-- Which table a candidate's `target` indexes.
local TARGET_IS_BASE = { refuel_at_base = true, capture_base = true, attack_base = true }
local TARGET_IS_PILL = { defend_pill = true, capture_pill = true, repair_pill = true,
                         attack_pill = true, heat_pill = true, reposition = true }
-- attack_tank names a tank slot, kill_lgm the slot of the builder's tank.

function M.canon_kind(kind)
  if kind == nil then return "other" end
  kind = M.KIND_ALIAS[kind] or kind
  if KIND_INDEX[kind] then return kind end
  return "other"
end

M.NAMES = {
  "me_armour", "me_shells", "me_mines", "me_trees", "me_on_boat",
  "me_builder_out", "me_builder_dead", "me_pills_carried", "me_since_spawn",
  "game_time", "team_size",
  "bases_friendly", "bases_enemy", "bases_neutral",
  "pills_friendly", "pills_enemy", "pills_neutral", "pills_dead",
  "hits_taken", "own_pill_hit", "enemy_tank_seen", "enemy_tank_dist",
  "friendly_base_dist",
}
local N_STATE = #M.NAMES
for i = 1, #M.KINDS do M.NAMES[#M.NAMES + 1] = "kind_" .. M.KINDS[i] end
local N_KIND0 = N_STATE          -- kind one-hot occupies N_KIND0+1 .. N_KIND0+#KINDS
do
  local tail = {
    "cand_has_pos", "cand_dist", "target_known", "target_armour",
    "target_friendly", "target_enemy", "target_neutral",
    "target_hostile_pills_near", "target_enemy_tank_dist",
    "target_own_pill_hit", "cand_is_prev_goal", "cand_is_prev_kind",
  }
  for i = 1, #tail do M.NAMES[#M.NAMES + 1] = tail[i] end
end
M.N = #M.NAMES

-- ---- helpers ------------------------------------------------------------

local sqrt = math.sqrt

local function num(v, default)
  if type(v) == "number" then return v end
  return default
end

local function flag(v)
  if v == true then return 1 end
  if type(v) == "number" and v ~= 0 then return 1 end
  return 0
end

-- v / cap, held to 0..1.
local function scaled(v, cap)
  if v <= 0 then return 0 end
  if v >= cap then return 1 end
  return v / cap
end

local function dist(ax, ay, bx, by)
  local dx, dy = ax - bx, ay - by
  return sqrt(dx * dx + dy * dy)
end

local function side(rel)
  if rel == "own" or rel == "ally" then return "friendly" end
  if rel == "enemy" then return "enemy" end
  return "neutral"
end

local function find_by(list, key, id)
  if list == nil or id == nil then return nil end
  for i = 1, #list do
    if list[i][key] == id then return list[i] end
  end
  return nil
end

-- Distance from (x, y) to the nearest visible enemy tank, or nil.
local function enemy_tank_dist(tanks, x, y)
  local best = nil
  if tanks then
    for i = 1, #tanks do
      local t = tanks[i]
      if t.rel == "enemy" and type(t.x) == "number" and type(t.y) == "number" then
        local d = dist(x, y, t.x, t.y)
        if best == nil or d < best then best = d end
      end
    end
  end
  return best
end

M.DIST_CAP        = 128   -- squares: candidate and base distances
M.TANK_DIST_CAP   = 32    -- squares: enemy tank distances
M.NEAR_PILL_RANGE = 8     -- squares: "hostile live pills near the target"

-- ---- the vector ---------------------------------------------------------

-- Fill `out` (or a new table) with M.N numbers for one candidate.
function M.vector(snap, cand, out)
  out = out or {}
  local me     = snap.me or {}
  local game   = snap.game or {}
  local pills  = snap.pills or {}
  local bases  = snap.bases or {}
  local tanks  = snap.tanks or {}
  local recent = snap.recent or {}
  local mx, my = num(me.x, 0), num(me.y, 0)

  out[1] = scaled(num(me.armour, 0), 40)
  out[2] = scaled(num(me.shells, 0), 40)
  out[3] = scaled(num(me.mines, 0), 40)
  out[4] = scaled(num(me.trees, 0), 40)
  out[5] = flag(me.on_boat)
  out[6] = flag(me.builder_out)
  out[7] = flag(me.builder_dead)
  out[8] = scaled(num(me.pills_carried, 0), 4)
  out[9] = scaled(num(me.since_spawn_s, 0), 60)
  out[10] = scaled(num(game.time_s, 0), 1800)
  out[11] = scaled(num(game.team_size, 1), 4)

  -- Shares of the bases and of the pills.
  local bf, be, bn, bfd = 0, 0, 0, nil
  for i = 1, #bases do
    local b = bases[i]
    local s = side(b.rel)
    if s == "friendly" then
      bf = bf + 1
      if type(b.x) == "number" and type(b.y) == "number" then
        local d = dist(mx, my, b.x, b.y)
        if bfd == nil or d < bfd then bfd = d end
      end
    elseif s == "enemy" then be = be + 1
    else bn = bn + 1 end
  end
  local nb = #bases
  out[12] = nb > 0 and bf / nb or 0
  out[13] = nb > 0 and be / nb or 0
  out[14] = nb > 0 and bn / nb or 0

  local pf, pe, pn, pd = 0, 0, 0, 0
  for i = 1, #pills do
    local p = pills[i]
    if not p.alive and not p.carried then
      pd = pd + 1
    else
      local s = side(p.rel)
      if s == "friendly" then pf = pf + 1
      elseif s == "enemy" then pe = pe + 1
      else pn = pn + 1 end
    end
  end
  local np = #pills
  out[15] = np > 0 and pf / np or 0
  out[16] = np > 0 and pe / np or 0
  out[17] = np > 0 and pn / np or 0
  out[18] = np > 0 and pd / np or 0

  out[19] = scaled(num(recent.hits_taken_5s, 0), 8)
  local hit_list = recent.own_pill_hit_by_enemy_10s
  out[20] = (type(hit_list) == "table" and #hit_list > 0) and 1 or 0
  local etd = enemy_tank_dist(tanks, mx, my)
  out[21] = etd and 1 or 0
  out[22] = etd and scaled(etd, M.TANK_DIST_CAP) or 1
  out[23] = bfd and scaled(bfd, M.DIST_CAP) or 1

  -- Candidate kind.
  local kind = M.canon_kind(cand.kind)
  local ki = KIND_INDEX[kind] or KIND_OTHER
  for i = 1, #M.KINDS do out[N_KIND0 + i] = (i == ki) and 1 or 0 end
  local o = N_KIND0 + #M.KINDS

  -- The target: the pill or base the candidate names, else just its square.
  local tgt = nil
  local tgt_cap = 15
  if TARGET_IS_BASE[kind] then
    tgt = find_by(bases, "idx", cand.target); tgt_cap = 90
  elseif TARGET_IS_PILL[kind] then
    tgt = find_by(pills, "idx", cand.target)
  elseif kind == "attack_tank" then
    tgt = find_by(tanks, "slot", cand.target)
  elseif kind == "kill_lgm" then
    tgt = find_by(snap.builders, "slot", cand.target)
  end
  -- Where it is: the named pill or base when the snapshot has it (the bot's
  -- own x, y can be the square it means to drive to, a few squares short),
  -- else the candidate's x, y.
  local cx, cy = cand.x, cand.y
  if tgt and type(tgt.x) == "number" and type(tgt.y) == "number" then
    cx, cy = tgt.x, tgt.y
  elseif type(cx) ~= "number" or type(cy) ~= "number" then
    cx, cy = nil, nil
  end

  out[o + 1] = cx and 1 or 0
  out[o + 2] = cx and scaled(dist(mx, my, cx, cy), M.DIST_CAP) or 0
  local tarm = tgt and num(tgt.armour, nil) or nil
  out[o + 3] = tarm and 1 or 0
  out[o + 4] = tarm and scaled(tarm, tgt_cap) or 0
  local ts = tgt and side(tgt.rel) or nil
  out[o + 5] = (ts == "friendly") and 1 or 0
  out[o + 6] = (ts == "enemy") and 1 or 0
  out[o + 7] = (ts == "neutral") and 1 or 0

  local near = 0
  if cx then
    for i = 1, #pills do
      local p = pills[i]
      if p.alive and not p.carried and side(p.rel) ~= "friendly"
         and p ~= tgt and type(p.x) == "number" and type(p.y) == "number"
         and dist(cx, cy, p.x, p.y) <= M.NEAR_PILL_RANGE then
        near = near + 1
      end
    end
  end
  out[o + 8] = scaled(near, 4)
  local ttd = cx and enemy_tank_dist(tanks, cx, cy) or nil
  out[o + 9] = ttd and scaled(ttd, M.TANK_DIST_CAP) or 1

  local thit = 0
  if TARGET_IS_PILL[kind] and cand.target ~= nil and type(hit_list) == "table" then
    for i = 1, #hit_list do
      if hit_list[i] == cand.target then thit = 1 end
    end
  end
  out[o + 10] = thit

  local prev_kind = recent.prev_goal and M.canon_kind(recent.prev_goal) or nil
  local same_kind = (prev_kind ~= nil and prev_kind == kind)
  out[o + 11] = (same_kind and recent.prev_target == cand.target) and 1 or 0
  out[o + 12] = same_kind and 1 or 0

  for i = o + 13, #out do out[i] = nil end
  return out
end

return M
