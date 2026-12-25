-- ml_model.lua -- the arithmetic of the learned goal-cost multiplier: a small
-- fully connected network scored once per candidate, and the turn from a
-- set of scores into per-candidate cost multipliers.
--
-- PURE, like features.lua: no require, no globals, no GoalHunter state, so
-- the trainer can run it under any Lua to check its own numbers against the
-- game's. No math.exp anywhere: only +, * and comparisons.
--
-- WEIGHTS TABLE (what ml_weights.lua returns):
--   {
--     version         = 1,
--     feature_version = <features.lua M.VERSION it was trained on>,
--     n_in            = <features.lua M.N>,
--     layers = {
--       { w = { {n_in numbers}, ... one row per unit ... }, b = { ... } },
--       ...                                   -- ReLU after every layer
--       { w = { {numbers} }, b = { number } }, -- but the last: one linear unit
--     },
--     untrained_kinds = { "take_cover", ... },  -- optional, see M.untrained_kinds
--   }

local M = {}

M.VERSION = 1

-- nil when `w` is a usable weights table for `n_in` inputs on feature version
-- `feature_version`, else a string saying what is wrong with it.
function M.check(w, n_in, feature_version)
  if type(w) ~= "table" then return "not a table" end
  if w.version ~= M.VERSION then
    return "version " .. tostring(w.version) .. ", want " .. M.VERSION
  end
  if w.feature_version ~= feature_version then
    return "feature_version " .. tostring(w.feature_version) .. ", want " .. tostring(feature_version)
  end
  if w.n_in ~= n_in then
    return "n_in " .. tostring(w.n_in) .. ", want " .. tostring(n_in)
  end
  if type(w.layers) ~= "table" or #w.layers < 1 then return "no layers" end
  local width = n_in
  for li = 1, #w.layers do
    local L = w.layers[li]
    if type(L) ~= "table" or type(L.w) ~= "table" or type(L.b) ~= "table" then
      return "layer " .. li .. " has no w/b"
    end
    if #L.w < 1 or #L.w ~= #L.b then
      return "layer " .. li .. " has " .. #L.w .. " rows and " .. #L.b .. " biases"
    end
    for r = 1, #L.w do
      local row = L.w[r]
      if type(row) ~= "table" or #row ~= width then
        return "layer " .. li .. " row " .. r .. " is not " .. width .. " wide"
      end
      for c = 1, width do
        if type(row[c]) ~= "number" or row[c] ~= row[c] then
          return "layer " .. li .. " row " .. r .. " col " .. c .. " is not a number"
        end
      end
      if type(L.b[r]) ~= "number" or L.b[r] ~= L.b[r] then
        return "layer " .. li .. " bias " .. r .. " is not a number"
      end
    end
    width = #L.w
  end
  if width ~= 1 then return "last layer has " .. width .. " units, want 1" end
  if w.untrained_kinds ~= nil then
    if type(w.untrained_kinds) ~= "table" then return "untrained_kinds is not a list" end
    for i = 1, #w.untrained_kinds do
      if type(w.untrained_kinds[i]) ~= "string" then
        return "untrained_kinds entry " .. i .. " is not a string"
      end
    end
  end
  return nil
end

-- The kinds this weights file was not trained on, as a set { kind = true }.
-- A file that lists its own (untrained_kinds, an array of kind names, which
-- may be empty) is believed; one that does not gets `default`. Rows of these
-- kinds keep a multiplier of exactly 1 and stay out of the mean.
function M.untrained_kinds(w, default)
  local list = type(w) == "table" and w.untrained_kinds or nil
  if type(list) ~= "table" then return default or {} end
  -- Built once per list and kept on the table.
  if w._untrained_from ~= list then
    local set = {}
    for i = 1, #list do set[list[i]] = true end
    w._untrained_set, w._untrained_from = set, list
  end
  return w._untrained_set
end

-- The network's score for one feature vector. `scratch` (optional) is a
-- table of two reusable arrays, so a replan allocates nothing.
function M.logit(w, x, scratch)
  local a = x
  local layers = w.layers
  local nl = #layers
  for li = 1, nl do
    local L = layers[li]
    local W, B = L.w, L.b
    local out
    if scratch then
      out = scratch[li]
      if out == nil then out = {}; scratch[li] = out end
    else
      out = {}
    end
    local n_in = #W[1]
    local last = (li == nl)
    for r = 1, #W do
      local row = W[r]
      local s = B[r]
      for c = 1, n_in do s = s + row[c] * a[c] end
      if not last and s < 0 then s = 0 end
      out[r] = s
    end
    a = out
  end
  return a[1]
end

M.MULT_MIN = 1 / 3
M.MULT_MAX = 3

-- One score against the mean of all of them -> a cost multiplier. A score
-- above the mean (the model likes this candidate) makes it cheaper:
--   d = logit - mean;  mult = (1 + a*max(-d,0)) / (1 + a*max(d,0))
-- held to MULT_MIN..MULT_MAX. a = 0 gives 1 for every candidate.
function M.multiplier(logit, mean, a)
  local d = logit - mean
  local m
  if d > 0 then m = 1 / (1 + a * d)
  elseif d < 0 then m = 1 + a * (-d)
  else m = 1 end
  if m ~= m then return 1 end
  if m < M.MULT_MIN then m = M.MULT_MIN end
  if m > M.MULT_MAX then m = M.MULT_MAX end
  return m
end

-- logits[1..n] -> mults[1..n] (filled into `mults` or a new table). Rows
-- with skip[i] set (optional) get exactly 1 and stay out of the mean.
function M.multipliers(logits, n, a, mults, skip)
  mults = mults or {}
  if n <= 0 then return mults end
  local sum, cnt = 0, 0
  for i = 1, n do
    if not (skip and skip[i]) then
      sum = sum + logits[i]
      cnt = cnt + 1
    end
  end
  local mean = cnt > 0 and sum / cnt or 0
  for i = 1, n do
    if skip and skip[i] then mults[i] = 1
    else mults[i] = M.multiplier(logits[i], mean, a) end
  end
  return mults
end

return M
