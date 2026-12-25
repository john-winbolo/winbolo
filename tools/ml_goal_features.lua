-- ml_goal_features.lua -- offline runner for the learned goal-cost
-- multiplier's features (brains/GoalHunter/features.lua, ml_model.lua).
--
-- Reads JSON lines, one replan per line, and runs the SAME features.lua the
-- bot runs. A line is either a bare snapshot with a "candidates" list (a
-- replay dataset row; the schema is at the top of features.lua) or a line
-- from the bot's own log mode ({"snapshot":{...},"rows":[...]}, written by
-- ml_goal.lua).
--
--   luajit tools/ml_goal_features.lua [options] < snapshots.jsonl > rows.jsonl
--   lua5.4 tools/ml_goal_features.lua [options] in.jsonl > rows.jsonl
--
-- Options:
--   --brain DIR      folder holding features.lua / ml_model.lua
--                    (default: brains/GoalHunter beside this tools folder)
--   --weights FILE   a weights file (the ml_weights.lua format); adds each
--                    row's "logit" and "mult" to the output
--   --lambda A       the a of the multiplier formula (default 1, or the
--                    line's own "lambda" when it has one)
--   --names          print the feature names, one per line, and stop
--   --check          the input is the bot's log: recompute every row's
--                    features (and, with --weights, logit and mult) and
--                    compare with what the bot wrote. Prints a summary;
--                    exit 1 on any difference.
--
-- Output, one line per input line:
--   {"tick":..,"player":..,"game_key":..,"rows":[
--      {"kind":..,"target":..,"features":[..],"logit":..,"mult":..}, ...]}
-- Numbers are written so they read back as the same double.

local script_dir = (arg and arg[0] or ""):match("^(.*)[/\\][^/\\]*$") or "."
local brain_dir = script_dir .. "/../brains/GoalHunter"
local weights_path, lambda_opt, check, names_only, in_path = nil, nil, false, false, nil

do
  local i = 1
  while arg and arg[i] do
    local a = arg[i]
    if a == "--brain" then brain_dir = arg[i + 1]; i = i + 1
    elseif a == "--weights" then weights_path = arg[i + 1]; i = i + 1
    elseif a == "--lambda" then lambda_opt = tonumber(arg[i + 1]); i = i + 1
    elseif a == "--check" then check = true
    elseif a == "--names" then names_only = true
    elseif a:sub(1, 2) == "--" then
      io.stderr:write("unknown option " .. a .. "\n"); os.exit(2)
    else in_path = a end
    i = i + 1
  end
end

package.path = brain_dir .. "/?.lua;" .. package.path
local F     = require("features")
local MODEL = require("ml_model")

if names_only then
  for i = 1, F.N do print(F.NAMES[i]) end
  os.exit(0)
end

local weights = nil
if weights_path then
  local chunk, err = loadfile(weights_path)
  if not chunk then io.stderr:write("cannot load " .. weights_path .. ": " .. tostring(err) .. "\n"); os.exit(2) end
  weights = chunk()
  local why = MODEL.check(weights, F.N, F.VERSION)
  if why then io.stderr:write(weights_path .. ": " .. why .. "\n"); os.exit(2) end
end

-- ---- JSON in ----------------------------------------------------------------

local function decode(s)
  local pos = 1
  local value
  local function ws() pos = s:find("[^ \t\r\n]", pos) or (#s + 1) end
  local function fail(what) error("JSON: " .. what .. " at byte " .. pos, 0) end
  local function str()
    local out = {}
    pos = pos + 1
    while true do
      local a, b = s:find('^[^"\\]*', pos)
      out[#out + 1] = s:sub(a, b)
      pos = b + 1
      local ch = s:sub(pos, pos)
      if ch == '"' then pos = pos + 1; break end
      if ch ~= "\\" then fail("open string") end
      local e = s:sub(pos + 1, pos + 1)
      if e == "u" then
        local code = tonumber(s:sub(pos + 2, pos + 5), 16) or fail("bad \\u")
        out[#out + 1] = code < 128 and string.char(code) or "?"
        pos = pos + 6
      else
        local map = { n = "\n", r = "\r", t = "\t", b = "\b", f = "\f" }
        out[#out + 1] = map[e] or e
        pos = pos + 2
      end
    end
    return table.concat(out)
  end
  function value()
    ws()
    local ch = s:sub(pos, pos)
    if ch == "{" then
      local t = {}
      pos = pos + 1; ws()
      if s:sub(pos, pos) == "}" then pos = pos + 1; return t end
      while true do
        ws()
        if s:sub(pos, pos) ~= '"' then fail("want a key") end
        local k = str()
        ws()
        if s:sub(pos, pos) ~= ":" then fail("want ':'") end
        pos = pos + 1
        t[k] = value()
        ws()
        local c = s:sub(pos, pos)
        pos = pos + 1
        if c == "}" then return t end
        if c ~= "," then fail("want ',' or '}'") end
      end
    elseif ch == "[" then
      local t, n = {}, 0
      pos = pos + 1; ws()
      if s:sub(pos, pos) == "]" then pos = pos + 1; return t end
      while true do
        n = n + 1
        t[n] = value()
        ws()
        local c = s:sub(pos, pos)
        pos = pos + 1
        if c == "]" then return t end
        if c ~= "," then fail("want ',' or ']'") end
      end
    elseif ch == '"' then
      return str()
    elseif s:sub(pos, pos + 3) == "true" then pos = pos + 4; return true
    elseif s:sub(pos, pos + 4) == "false" then pos = pos + 5; return false
    elseif s:sub(pos, pos + 3) == "null" then pos = pos + 4; return nil
    else
      local a, b = s:find("^-?%d+%.?%d*[eE]?[-+]?%d*", pos)
      if not a then fail("unexpected '" .. ch .. "'") end
      pos = b + 1
      return tonumber(s:sub(a, b)) or fail("bad number")
    end
  end
  local v = value()
  ws()
  if pos <= #s then fail("trailing text") end
  return v
end

-- ---- JSON out ---------------------------------------------------------------

local fmt = string.format
local function jnum(v)
  if v ~= v or v == math.huge or v == -math.huge then return "null" end
  if v == math.floor(v) and v > -9007199254740992 and v < 9007199254740992 then
    return fmt("%d", v)
  end
  return fmt("%.17g", v)
end
local function jval(v)
  local t = type(v)
  if t == "number" then return jnum(v) end
  if t == "boolean" then return v and "true" or "false" end
  if t == "string" then return '"' .. v:gsub('[\\"]', "\\%0") .. '"' end
  return "null"
end
local function jnums(list, n)
  local parts = {}
  for i = 1, n do parts[i] = jnum(list[i]) end
  return "[" .. table.concat(parts, ",") .. "]"
end

-- ---- run ----------------------------------------------------------------------

local input = io.stdin
if in_path then
  local err
  input, err = io.open(in_path, "r")
  if not input then io.stderr:write(tostring(err) .. "\n"); os.exit(2) end
end

local n_lines, n_rows, n_bad = 0, 0, 0
local function differ(lineno, row, what, got, want)
  n_bad = n_bad + 1
  if n_bad <= 20 then
    io.stderr:write(fmt("line %d row %d: %s: runner %s, bot %s\n",
                        lineno, row, what, tostring(got), tostring(want)))
  end
end

for line in input:lines() do
  if line:find("%S") then
    n_lines = n_lines + 1
    local rec = decode(line)
    local snap = rec.snapshot or rec
    local cands = snap.candidates or {}
    local lambda = lambda_opt or rec.lambda or 1
    local feats, logits, mults = {}, nil, nil
    for i = 1, #cands do feats[i] = F.vector(snap, cands[i]) end
    if weights then
      logits = {}
      for i = 1, #cands do logits[i] = MODEL.logit(weights, feats[i]) end
      local untrained = MODEL.untrained_kinds(weights, F.UNTRAINED_KINDS)
      local skip = nil
      for i = 1, #cands do
        if untrained[F.canon_kind(cands[i].kind)] then
          skip = skip or {}
          skip[i] = true
        end
      end
      mults = MODEL.multipliers(logits, #cands, lambda, nil, skip)
    end
    n_rows = n_rows + #cands

    if check then
      local rows = rec.rows or {}
      if #rows ~= #cands then
        differ(n_lines, 0, "row count", #cands, #rows)
      end
      for i = 1, math.min(#rows, #cands) do
        local bf = rows[i].features or {}
        if #bf ~= F.N then differ(n_lines, i, "feature count", F.N, #bf) end
        for k = 1, F.N do
          if bf[k] ~= feats[i][k] then
            differ(n_lines, i, "feature " .. k .. " (" .. F.NAMES[k] .. ")",
                   jnum(feats[i][k]), bf[k] and jnum(bf[k]) or "nil")
          end
        end
        if weights then
          if rows[i].logit ~= logits[i] then
            differ(n_lines, i, "logit", jnum(logits[i]), tostring(rows[i].logit))
          end
          if rows[i].mult ~= mults[i] then
            differ(n_lines, i, "mult", jnum(mults[i]), tostring(rows[i].mult))
          end
        end
      end
    else
      local parts = {}
      for i = 1, #cands do
        local c = cands[i]
        parts[i] = '{"kind":' .. jval(c.kind)
          .. (c.target ~= nil and (',"target":' .. jval(c.target)) or "")
          .. ',"features":' .. jnums(feats[i], F.N)
          .. (logits and (',"logit":' .. jnum(logits[i]) .. ',"mult":' .. jnum(mults[i])) or "")
          .. "}"
      end
      io.write('{"tick":', jval(snap.tick), ',"player":', jval(snap.player),
               ',"game_key":', jval(type(snap.game) == "table" and snap.game.key or nil),
               ',"rows":[', table.concat(parts, ","), "]}\n")
    end
  end
end

if check then
  print(fmt("ml_goal_features --check: %d lines, %d rows, %d differences%s",
            n_lines, n_rows, n_bad, weights and " (features, logit, mult)" or " (features)"))
  os.exit(n_bad == 0 and 0 or 1)
end
