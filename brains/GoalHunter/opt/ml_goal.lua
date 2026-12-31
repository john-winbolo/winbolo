-- ml_goal.lua -- learned goal-cost multiplier for the cross-pool goal
-- competition (goals.lua, beside the phase weight). C.ML_GOAL_MODE:
--
--   "off"   nothing here runs; goals.lua and init.lua never require this file.
--   "log"   every replan, write one JSON line (the snapshot, each competing
--           row's features, the model's scores if a weights file is there,
--           and the goal that won as "label") to
--             <brain dir>/ml_goal_log/<C.ML_GOAL_LOG_NAME>_p<player>.jsonl
--           The decision is not touched.
--   "term"  every replan, score each competing row with the network in
--           ml_weights.lua and hand goals.lua a multiplier per pool, which
--           it applies to the row's cost right after the phase weight.
--           Nothing is written, unless C.ML_GOAL_LOG is true: then every
--           played replan writes the same line as "log" mode, with the
--           multipliers that were applied.
--
-- A row is one pool's best candidate (state.pool_cache[idx], at most one per
-- goal kind). The multiplier for a row comes from its score against the mean
-- score of the rows this replan (ml_model.multiplier), with
-- a = C.ML_GOAL_LAMBDA, held to 1/3..3. Rows of a kind the model was never
-- trained on (the weights file's untrained_kinds, else features.lua
-- UNTRAINED_KINDS) keep a multiplier of exactly 1 and stay out
-- of that mean.
--
-- The snapshot is built here from world/info and handed to features.lua,
-- which knows nothing of GoalHunter: tools/ml_goal_features.lua runs the same
-- features.lua on the logged snapshot and must get the same numbers.
--
-- None of this may sit inside `if BRAIN_DEBUG_MODE`, and nothing here may
-- write to state the rest of the brain reads: the production brain (opt/)
-- and the recorded brain must still play the same game in every mode.

local bit   = require("bitcompat")
local C     = require("constants")
local F     = require("features")
local MODEL = require("ml_model")

local M = {}

M.LOG_VERSION = 1
local TICKS_PER_S = 50
local HIT_WINDOW  = 5 * TICKS_PER_S     -- recent.hits_taken_5s
local PILL_WINDOW = 10 * TICKS_PER_S    -- recent.own_pill_hit_by_enemy_10s

-- ---- weights ------------------------------------------------------------

local weights        = nil     -- the checked table, or false when unusable
local weights_reason = nil

-- The weights table, or nil (and why) when there is none or it does not fit
-- this features.lua. Loaded on first use, once per brain.
function M.weights()
  if weights == nil then
    local ok, w = pcall(require, "ml_weights")
    if not ok then
      weights, weights_reason = false, "ml_weights.lua not found"
    else
      local why = MODEL.check(w, F.N, F.VERSION)
      if why then
        weights, weights_reason = false, "ml_weights.lua: " .. why
      else
        weights = w
      end
    end
    if weights == false then
      print("[ml_goal] no model: " .. tostring(weights_reason)
            .. " -- every multiplier is 1")
    end
  end
  return weights or nil, weights_reason
end

-- Unit tests hand a table in directly (nil = forget, load again on next use).
function M.set_weights(w)
  if w == nil then weights, weights_reason = nil, nil; return true end
  local why = MODEL.check(w, F.N, F.VERSION)
  if why then weights, weights_reason = false, why; return false, why end
  weights, weights_reason = w, nil
  return true
end

-- ---- per-tick bookkeeping ------------------------------------------------

local function own_state(state)
  local st = state._mlg
  if st == nil then
    st = { spawn_tick = state.birth_tick or state.tick or 0, hits = {}, n_hits = 0 }
    state._mlg = st
  end
  return st
end

-- Once per think (init.lua): remember when this tank last spawned and when it
-- was last hit, for me.since_spawn_s and recent.hits_taken_5s.
function M.note_tick(state, info)
  local st = own_state(state)
  local now = state.tick or 0
  if info.dead then
    st.dead = true
    st.last_armour = nil
    return
  end
  if st.dead or info.newtank then
    st.dead = false
    st.spawn_tick = now
    st.n_hits = 0
    st.last_armour = nil
  end
  local arm = info.armour
  if type(arm) == "number" then
    if st.last_armour and arm < st.last_armour then
      -- Drop what has aged out, then add this one.
      local hits, n, keep = st.hits, st.n_hits, 0
      for i = 1, n do
        if now - hits[i] <= HIT_WINDOW then
          keep = keep + 1
          hits[keep] = hits[i]
        end
      end
      keep = keep + 1
      hits[keep] = now
      st.n_hits = keep
    end
    st.last_armour = arm
  end
end

-- ---- snapshot -------------------------------------------------------------

local function sorted_ids(t)
  local ids = {}
  for id in pairs(t) do
    if type(id) == "number" then ids[#ids + 1] = id end
  end
  table.sort(ids)
  return ids
end

-- A map square -> its centre in float squares (replay rows use centres).
local function centre(m)
  if type(m) == "number" then return m + 0.5 end
  return nil
end

local PILL_REL = { friendly = "own", allied = "ally", hostile = "enemy", neutral = "neutral" }

local function popcount(v)
  local n = 0
  for i = 0, 31 do
    if bit.band(v, bit.lshift(1, i)) ~= 0 then n = n + 1 end
  end
  return n
end

-- The rows that compete this replan: one per populated, unrejected pool, in
-- pool order. Each is { pool = idx, kind, target, goal_target, x, y, cost }.
function M.rows(pc)
  local rows = {}
  for _, idx in ipairs(sorted_ids(pc)) do
    local e = pc[idx]
    if e and not e._reject and e.goal then
      local g = e.goal
      -- An attack_pill goal carries no target_id; its pool row names the pill.
      rows[#rows + 1] = {
        pool = idx, kind = g.kind, target = g.target_id or e._pill_id,
        goal_target = g.target_id, x = g.mx, y = g.my, cost = e.cost,
      }
    end
  end
  return rows
end

function M.snapshot(state, world, info, rows)
  local st  = own_state(state)
  local now = state.tick or 0
  local me_pn = info.player_number

  local hits = 0
  for i = 1, st.n_hits do
    if now - st.hits[i] <= HIT_WINDOW then hits = hits + 1 end
  end

  local allies = info.allies
  local team = 1
  if type(allies) == "number" then
    team = popcount(allies)
    if type(me_pn) == "number" and bit.band(allies, bit.lshift(1, me_pn)) == 0 then
      team = team + 1
    end
    if team < 1 then team = 1 end
  end

  local snap = {
    -- tick is the server's (10 ms), two to a brain tick, as in replay rows.
    tick = now * 2, player = me_pn,
    me = {
      x = (info.tankx or 0) / 256, y = (info.tanky or 0) / 256,
      heading = info.direction,
      on_boat = info.inboat and true or false,
      armour = info.armour, shells = info.shells,
      mines = info.mines, trees = info.trees,
      pills_carried = info.carried_pills or 0,
      builder_out  = (info.man_status == C.LGM_MOVING),
      builder_dead = (info.man_status == C.LGM_DEAD),
      since_spawn_s = (now - st.spawn_tick) / TICKS_PER_S,
    },
    game = { key = M.log_name(), time_s = now / TICKS_PER_S, team_size = team },
    pills = {}, bases = {}, tanks = {}, builders = {},
    recent = {
      hits_taken_5s = hits, own_pill_hit_by_enemy_10s = {},
      prev_goal = state.goal and state.goal.kind or nil,
      prev_target = state.goal and state.goal.target_id or nil,
    },
    candidates = {},
  }

  local pills = world.pills or {}
  for _, id in ipairs(sorted_ids(pills)) do
    local p = pills[id]
    local rel = PILL_REL[p.owner] or "neutral"
    if rel == "own" and p.owner_player ~= nil and p.owner_player ~= me_pn then
      rel = "ally"
    end
    local health = p.health or 0
    snap.pills[#snap.pills + 1] = {
      idx = id, x = centre(p.mx), y = centre(p.my), rel = rel, armour = health,
      alive = health > 0, carried = p.in_tank and true or false,
    }
    if p.owner == "friendly" and (p.attack_tick or 0) > 0
       and now - p.attack_tick <= PILL_WINDOW then
      local l = snap.recent.own_pill_hit_by_enemy_10s
      l[#l + 1] = id
    end
  end

  local bases = world.bases or {}
  for _, id in ipairs(sorted_ids(bases)) do
    local b = bases[id]
    snap.bases[#snap.bases + 1] = {
      idx = id, x = centre(b.mx), y = centre(b.my), rel = PILL_REL[b.owner] or "neutral",
      armour = b.obs_armour, shells = b.obs_shells,
    }
  end

  -- Tanks and builders in view. A tank's slot is its object id, the same
  -- number an attack_tank goal carries as target_id. A builder's object id
  -- is not stable from one think to the next, so it is left out.
  local OT, OH = rawget(_G, "OBJECT_TANK"), rawget(_G, "OBJECT_HOSTILE")
  local OB, OP = rawget(_G, "OBJECT_BUILDMAN"), rawget(_G, "OBJECT_PARACHUTE")
  if OT and OH and info.objects then
    for _, ob in ipairs(info.objects) do
      local rel = (bit.band(ob.info or 0, OH) ~= 0) and "enemy" or "ally"
      if ob.type == OT then
        snap.tanks[#snap.tanks + 1] = {
          slot = ob.idnum, x = ob.x / 256, y = ob.y / 256, rel = rel,
        }
      elseif ob.type == OB or ob.type == OP then
        snap.builders[#snap.builders + 1] = { x = ob.x / 256, y = ob.y / 256, rel = rel }
      end
    end
  end

  for i = 1, #rows do
    local r = rows[i]
    local c = { kind = r.kind, target = r.target, x = centre(r.x), y = centre(r.y) }
    -- "Place a carried pill" names no target, and a replay row cannot say
    -- where the player would have put one: its candidate stands at the tank.
    -- Do the same here, so the row means in the game what it meant in
    -- training.
    if F.canon_kind(r.kind) == "place_pill_strategic" then
      c.x, c.y = snap.me.x, snap.me.y
    end
    snap.candidates[i] = c
  end
  return snap
end

-- ---- JSON out -------------------------------------------------------------
-- Written by hand, with a fixed key order and numbers that read back as the
-- same double, so the offline runner sees exactly what the bot saw.

local fmt = string.format

local function jnum(v)
  if v ~= v or v == math.huge or v == -math.huge then return "null" end
  if v == math.floor(v) and v > -9007199254740992 and v < 9007199254740992 then
    return fmt("%d", v)
  end
  return fmt("%.17g", v)
end

local function jstr(s)
  return '"' .. tostring(s):gsub('[%c"\\]', function(ch)
    if ch == '"' then return '\\"' end
    if ch == "\\" then return "\\\\" end
    return fmt("\\u%04x", ch:byte())
  end) .. '"'
end

local function jval(v)
  local t = type(v)
  if t == "number" then return jnum(v) end
  if t == "boolean" then return v and "true" or "false" end
  if t == "string" then return jstr(v) end
  return "null"
end

-- {"k":v,...} for the named keys, in that order; a nil value is left out.
local function jobj(t, keys)
  local parts = {}
  for i = 1, #keys do
    local k = keys[i]
    local v = t[k]
    if v ~= nil then parts[#parts + 1] = '"' .. k .. '":' .. jval(v) end
  end
  return "{" .. table.concat(parts, ",") .. "}"
end

local function jlist(list, keys)
  local parts = {}
  for i = 1, #list do parts[i] = jobj(list[i], keys) end
  return "[" .. table.concat(parts, ",") .. "]"
end

local function jnums(list, n)
  local parts = {}
  for i = 1, n or #list do parts[i] = jnum(list[i]) end
  return "[" .. table.concat(parts, ",") .. "]"
end

local ME_KEYS   = { "x", "y", "heading", "on_boat", "armour", "shells", "mines",
                    "trees", "pills_carried", "builder_out", "builder_dead",
                    "since_spawn_s" }
local GAME_KEYS = { "key", "time_s", "team_size" }
local PILL_KEYS = { "idx", "x", "y", "rel", "armour", "alive", "carried" }
local BASE_KEYS = { "idx", "x", "y", "rel", "armour", "shells" }
local TANK_KEYS = { "slot", "x", "y", "rel" }
local CAND_KEYS = { "kind", "target", "x", "y" }

function M.snapshot_json(snap)
  local r = snap.recent
  return table.concat({
    '{"tick":', jval(snap.tick), ',"player":', jval(snap.player),
    ',"me":', jobj(snap.me, ME_KEYS),
    ',"game":', jobj(snap.game, GAME_KEYS),
    ',"pills":', jlist(snap.pills, PILL_KEYS),
    ',"bases":', jlist(snap.bases, BASE_KEYS),
    ',"tanks":', jlist(snap.tanks, TANK_KEYS),
    ',"builders":', jlist(snap.builders, TANK_KEYS),
    ',"recent":{"hits_taken_5s":', jval(r.hits_taken_5s),
    ',"own_pill_hit_by_enemy_10s":', jnums(r.own_pill_hit_by_enemy_10s),
    r.prev_goal ~= nil and (',"prev_goal":' .. jval(r.prev_goal)) or "",
    r.prev_target ~= nil and (',"prev_target":' .. jval(r.prev_target)) or "",
    '},"candidates":', jlist(snap.candidates, CAND_KEYS), "}",
  })
end

-- ---- log file -------------------------------------------------------------

function M.log_name()
  local name = C.ML_GOAL_LOG_NAME
  if type(name) == "string" and name:match("^[%w_%.%-]+$") then return name end
  return "mlgoal"
end

local log_file, log_failed = nil, false

local function log_line(state, s)
  if log_failed then return end
  if log_file == nil then
    if not (rawget(_G, "io") and io.open) then log_failed = true; return end
    local dir = (rawget(_G, "BRAIN_DIR") or "."):gsub("[/\\]opt$", "")
    local path = dir .. "/ml_goal_log/" .. M.log_name() .. "_p"
                 .. tostring(state.player_number or 0) .. ".jsonl"
    log_file = io.open(path, "a")
    if not log_file then
      log_failed = true
      print("[ml_goal] cannot write " .. path
            .. " (the ml_goal_log folder must exist) -- nothing is logged")
      return
    end
  end
  log_file:write(s, "\n")
  log_file:flush()
end

-- ---- the replan ------------------------------------------------------------

local scratch = {}

-- Score every row. Returns feats (array of vectors), and logits/mults (nil
-- with no usable weights file).
local function score(snap, rows, lambda)
  local w = M.weights()
  local feats, logits, mults = {}, nil, nil
  if w then logits = {} end
  for i = 1, #rows do
    feats[i] = F.vector(snap, snap.candidates[i])
    if w then logits[i] = MODEL.logit(w, feats[i], scratch) end
  end
  if w then
    local untrained = MODEL.untrained_kinds(w, F.UNTRAINED_KINDS)
    local skip = nil
    for i = 1, #rows do
      if untrained[F.canon_kind(rows[i].kind)] then
        skip = skip or {}
        skip[i] = true
      end
    end
    mults = MODEL.multipliers(logits, #rows, lambda, nil, skip)
  end
  return feats, logits, mults
end
M._score = score

local function lambda_now()
  local a = C.ML_GOAL_LAMBDA
  if type(a) ~= "number" or a ~= a or a < 0 then return 0 end
  return a
end

-- Called by goals.lua at the top of the cost competition, mode not "off".
-- `pc` is state.pool_cache. Returns { [pool idx] = multiplier } in "term"
-- mode with a usable model, else nil. `quiet` is goals.pick_goal's own flag
-- (a look ahead that is not the played replan): it is priced the same way
-- but never logged.
function M.replan(state, world, info, pc, quiet)
  local mode = C.ML_GOAL_MODE
  if not quiet then state._mlg_pending = nil end
  if mode ~= "log" and mode ~= "term" then return nil end
  if mode == "log" and quiet then return nil end
  if mode == "term" and not M.weights() then return nil end

  local rows = M.rows(pc)
  if #rows == 0 then return nil end
  local snap = M.snapshot(state, world, info, rows)
  local feats, logits, mults = score(snap, rows, lambda_now())

  if mode == "log" then
    state._mlg_pending = { tick = state.tick or 0, snap = snap, rows = rows,
                           feats = feats, logits = logits, mults = mults }
    return nil
  end
  -- "term" with C.ML_GOAL_LOG: the same line as "log" mode, for the played
  -- replan only. Its rows carry the multipliers applied above.
  if C.ML_GOAL_LOG == true and not quiet then
    state._mlg_pending = { tick = state.tick or 0, snap = snap, rows = rows,
                           feats = feats, logits = logits, mults = mults }
  end
  local by_pool = {}
  for i = 1, #rows do by_pool[rows[i].pool] = mults[i] end
  return by_pool
end

-- Called by goals.pick_goal with the goal it is about to return ("log" mode,
-- or "term" with C.ML_GOAL_LOG):
-- finish the line replan() started and write it.
function M.picked(state, goal)
  local p = state._mlg_pending
  state._mlg_pending = nil
  if p == nil or p.tick ~= (state.tick or 0) then return end
  local rows, n = p.rows, #p.rows

  local win = nil
  if goal then
    for i = 1, n do
      local r = rows[i]
      if r.kind == goal.kind and r.goal_target == goal.target_id
         and r.x == goal.mx and r.y == goal.my then
        win = i
        break
      end
    end
  end

  local order = nil
  if p.logits then
    order = {}
    for i = 1, n do order[i] = i end
    local lg = p.logits
    table.sort(order, function(a, b)
      if lg[a] ~= lg[b] then return lg[a] > lg[b] end
      return a < b
    end)
    for i = 1, n do order[i] = order[i] - 1 end
  end

  -- C.ML_GOAL_LOG_SLIM: no snapshot and no features, only the tick, the
  -- player, the rows' costs and scores and the label.
  local slim = (C.ML_GOAL_LOG_SLIM == true)
  local parts = {}
  for i = 1, n do
    local r = rows[i]
    parts[i] = table.concat({
      '{"pool":', jval(r.pool), ',"kind":', jval(r.kind),
      r.target ~= nil and (',"target":' .. jval(r.target)) or "",
      ',"cost":', jval(r.cost),
      slim and "" or (',"features":' .. jnums(p.feats[i], F.N)),
      p.logits and (',"logit":' .. jnum(p.logits[i])) or "",
      p.mults and (',"mult":' .. jnum(p.mults[i])) or "",
      "}",
    })
  end

  local head
  if slim then
    head = table.concat({
      '{"v":', jval(M.LOG_VERSION), ',"slim":true',
      ',"tick":', jval(p.snap.tick), ',"player":', jval(p.snap.player),
      ',"lambda":', jnum(lambda_now()),
    })
  else
    head = table.concat({
      '{"v":', jval(M.LOG_VERSION), ',"feature_version":', jval(F.VERSION),
      ',"n_features":', jval(F.N), ',"lambda":', jnum(lambda_now()),
      ',"snapshot":', M.snapshot_json(p.snap),
    })
  end
  log_line(state, table.concat({
    head,
    ',"rows":[', table.concat(parts, ","), "]",
    -- As a replay row's label: the goal that won, and its place in
    -- snapshot.candidates (from 0), -1 when it came from outside the pools.
    ',"label":{"kind":', jval(goal and goal.kind or "none"),
    (goal and goal.target_id ~= nil) and (',"target":' .. jval(goal.target_id)) or "",
    ',"cand":', jval(win and (win - 1) or -1), "}",
    order and (',"model_order":' .. jnums(order)) or "",
    "}",
  }))
end

return M
