-- =========================================================================
-- bench_row.lua -- BENCH_ROW_OVERRIDE (constants.lua). TEST ONLY.
--
-- Lets a bench change single fields of the capacity tier row
-- (C.BRAIN_CAPACITY_LEVELS) for chosen players only, so one tier lever can
-- be measured on its own while the tier stays pinned (-brain-tier-player).
--
-- Format (no ',' ';' or spaces: the init arg splits on those):
--   p<N>[+<N>...]:<field>=<value>[:<field>=<value>...]
--   e.g.  p2+3:pp_spread=50:eval_iv=5      p2+3:capture_route=off
-- <N> is the 0-based player number (as -brain-tier-player and the server
-- logs use it). Fields are the row fields; values:
--   a number for the number fields;
--   wsim: a number, "nil" (sim all; tier 10) or "false" (skip);
--   pt2_eval: "old" or "v2";
--   capture_route=off: the capture route probe (goals.lua) treats this bot
--   as below CAPTURE_ROUTE_MIN_TIER, whatever its tier.
-- The bot's row is a COPY of its tier row with those fields replaced; the
-- shared table is never written. Bad syntax: the whole value is ignored and
-- a warning says why.
-- =========================================================================

local M = {}

-- Field -> kind of value it takes.
local FIELDS = {
  dij_short = "num", dij_long = "num", scan_step = "num", pp_spread = "num",
  ttl_mult = "num", eval_iv = "num", wsim = "wsim", place_r = "num",
  tank_step = "num", sb_positions = "num", sb_step = "num",
  dbl_cache = "num", dbl_evals = "num", dbl_spread = "num", dbl_split = "num",
  pt2_eval = "eval", pt2_angle_step = "num", capture_route = "route",
  bo_resim_iv = "num",
}
M.FIELDS = FIELDS

-- Stands for "set this field to nil" in the parsed list.
local NIL = {}
M.NIL = NIL

local function bad(s, why)
  return nil, string.format("[bench_row] BENCH_ROW_OVERRIDE '%s': %s; IGNORED.", s, why)
end

local function value_of(kind, raw)
  if kind == "num" then
    return tonumber(raw)
  elseif kind == "wsim" then
    if raw == "nil" then return NIL end
    if raw == "false" then return false end
    return tonumber(raw)
  elseif kind == "eval" then
    if raw == "old" or raw == "v2" then return raw end
  elseif kind == "route" then
    if raw == "off" then return raw end
  end
  return nil
end

-- Parse the knob. Answers nil for "" (off); nil, warning for bad syntax;
-- else { players = {[n]=true}, list = {{name, value}, ...}, desc = text }.
function M.parse(s)
  if type(s) ~= "string" or s == "" then return nil end
  local plist, rest = s:match("^p([%d%+]+)(:.+)$")
  if not plist then
    return bad(s, "want p<N>[+<N>...]:<field>=<value>[:<field>=<value>...]")
  end
  if plist:sub(1, 1) == "+" or plist:sub(-1) == "+" or plist:find("++", 1, true) then
    return bad(s, "bad player list '" .. plist .. "'")
  end
  local players, plist_n = {}, {}
  for n in plist:gmatch("%d+") do
    local pn = tonumber(n)
    if pn > 15 then return bad(s, "player " .. n .. " is not 0..15") end
    if not players[pn] then plist_n[#plist_n + 1] = pn end
    players[pn] = true
  end
  if rest:sub(-1) == ":" then return bad(s, "empty field after ':'") end
  local list, seen = {}, {}
  for pair in rest:gmatch(":([^:]*)") do
    local name, raw = pair:match("^([%a_][%w_]*)=(.+)$")
    if not name then return bad(s, "want <field>=<value>, got '" .. pair .. "'") end
    local kind = FIELDS[name]
    if not kind then return bad(s, "unknown field '" .. name .. "'") end
    if seen[name] then return bad(s, "field '" .. name .. "' given twice") end
    seen[name] = true
    local v = value_of(kind, raw)
    if v == nil then return bad(s, "bad value '" .. raw .. "' for " .. name) end
    list[#list + 1] = { name, v }
  end
  if #list == 0 then return bad(s, "no fields") end
  local d = {}
  for _, kv in ipairs(list) do
    local v = kv[2]
    d[#d + 1] = kv[1] .. "=" .. ((v == NIL) and "nil" or tostring(v))
  end
  return { players = players, list = list,
           desc = "players " .. table.concat(plist_n, "+") .. ": " .. table.concat(d, " ") }
end

function M.matches(spec, pn)
  return spec ~= nil and pn ~= nil and spec.players[pn] == true
end

-- A copy of `base` with the spec's fields replaced. `base` is not written.
function M.apply(spec, base)
  if type(base) ~= "table" then return base end
  local r = {}
  for k, v in pairs(base) do r[k] = v end
  for _, kv in ipairs(spec.list) do
    local v = kv[2]
    if v == NIL then r[kv[1]] = nil else r[kv[1]] = v end
  end
  return r
end

-- The per-bot object init.lua keeps in state._bench_row: row(tier) answers
-- the overridden copy of levels[tier], made once per tier and row table.
function M.make(spec, levels)
  local cache, cache_base = {}, {}
  local o = { desc = spec.desc, spec = spec, sets = {} }
  -- sets[field] = true for each field the spec replaces (goals.lua: a set
  -- place_r wins over PLACE_R_OLD_ROWS when PLACE_R_FLAT is off).
  for _, kv in ipairs(spec.list) do o.sets[kv[1]] = true end
  function o.row(tier)
    local base = levels[tier]
    if cache_base[tier] ~= base or cache[tier] == nil then
      cache_base[tier] = base
      cache[tier] = M.apply(spec, base)
    end
    return cache[tier]
  end
  return o
end

-- Set state._bench_row for this bot from the knob value. Answers
-- state._bench_row (nil when off or not this player), a log line for an
-- affected bot, and a warning for bad syntax.
function M.setup(state, C, pn)
  state._bench_row = nil
  local s = C.BENCH_ROW_OVERRIDE
  if type(s) ~= "string" or s == "" then return nil end
  local spec, warn = M.parse(s)
  if not spec then return nil, nil, warn end
  if not M.matches(spec, pn) then return nil end
  state._bench_row = M.make(spec, C.BRAIN_CAPACITY_LEVELS)
  return state._bench_row,
         string.format("[bench_row] player %s: tier row override (TEST ONLY) %s",
                       tostring(pn), spec.desc)
end

return M
