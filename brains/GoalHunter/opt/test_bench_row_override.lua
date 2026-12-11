-- =========================================================================
-- test_bench_row_override.lua -- standalone unit tests (2026-12-01) for
-- BENCH_ROW_OVERRIDE (constants.lua, bench_row.lua), TEST ONLY knob:
--   1. parse: good and bad syntax, player match;
--   2. the row is a copy: C.BRAIN_CAPACITY_LEVELS is never written;
--   3. every reader sees the override: init.lua's tier line (real code cut
--      out of init.lua), pt2_dbl tier_val, pt2_eval choice, the pt2_attack
--      angle step, and the capture route probe (capture_route=off);
--   4. "" = off: nothing set, the shared row is used;
--   5. the init string reaches C.BENCH_ROW_OVERRIDE through init.lua's real
--      chunk-load parse (BRAIN_INIT_ARG and the -bot-init BRAIN_INIT table).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-xc/_deps/luajit_src-src/src/luajit.exe test_bench_row_override.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end
_G.print2 = _G.print2 or function() end
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.KIND_NORMAL = 0

local C   = require("constants")
local BR  = require("bench_row")
local L   = C.BRAIN_CAPACITY_LEVELS

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

-- A snapshot of every row, to prove nothing writes the shared table.
local function snap()
  local s = {}
  for t = 1, 10 do
    local r = {}
    for k, v in pairs(L[t]) do r[k] = v end
    s[t] = r
  end
  return s
end
local function same_as(s)
  for t = 1, 10 do
    for k, v in pairs(s[t]) do if L[t][k] ~= v then return false, t .. "." .. k end end
    for k, v in pairs(L[t]) do if s[t][k] ~= v then return false, t .. "." .. k end end
  end
  return true
end
local SNAP = snap()

-- ── 0. knob ─────────────────────────────────────────────────────────────
print("knob")
check("BENCH_ROW_OVERRIDE default is \"\" (off)", C.BENCH_ROW_OVERRIDE == "")
check("BENCH_ROW_OVERRIDE is not in PRESETS.mast",
      C.PRESETS.mast.BENCH_ROW_OVERRIDE == nil)

-- ── 1. parse ────────────────────────────────────────────────────────────
print("parse")
do
  local s = BR.parse("p2+3:pp_spread=50:eval_iv=5")
  check("two players, two fields", s and s.players[2] and s.players[3] and #s.list == 2)
  check("field order kept", s and s.list[1][1] == "pp_spread" and s.list[1][2] == 50
        and s.list[2][1] == "eval_iv" and s.list[2][2] == 5)
  check("desc", s and s.desc == "players 2+3: pp_spread=50 eval_iv=5", s and s.desc)
  check("matches 2 and 3", BR.matches(s, 2) and BR.matches(s, 3))
  check("not 0, 1, 4, nil", not BR.matches(s, 0) and not BR.matches(s, 1)
        and not BR.matches(s, 4) and not BR.matches(s, nil))
  s = BR.parse("p0:capture_route=off")
  check("capture_route=off", s and s.list[1][1] == "capture_route" and s.list[1][2] == "off")
  check("player 0", s and BR.matches(s, 0))
  s = BR.parse("p7:wsim=nil")
  check("wsim=nil is the NIL marker", s and s.list[1][2] == BR.NIL)
  s = BR.parse("p7:wsim=false")
  check("wsim=false", s and s.list[1][2] == false)
  s = BR.parse("p7:wsim=3")
  check("wsim=3", s and s.list[1][2] == 3)
  s = BR.parse("p1:pt2_eval=old:ttl_mult=1.5:sb_step=0.25")
  check("pt2_eval=old, floats", s and s.list[1][2] == "old" and s.list[2][2] == 1.5
        and s.list[3][2] == 0.25)
  check("\"\" = off, no warning", BR.parse("") == nil and select(2, BR.parse("")) == nil)
  check("nil = off", BR.parse(nil) == nil)
  for _, b in ipairs({
    "pp_spread=50", "p:pp_spread=50", "p2", "p2:", "p2:pp_spread", "p2:pp_spread=",
    "p+2:pp_spread=1", "p2+:pp_spread=1", "p2++3:pp_spread=1", "p16:pp_spread=1",
    "p2:nosuch=1", "p2:pp_spread=abc", "p2:pt2_eval=new", "p2:capture_route=on",
    "p2:wsim=all", "p2:pp_spread=1:pp_spread=2", "p2:pp_spread=1:", "x2:pp_spread=1",
    "p2:pp_spread=1::eval_iv=2",
  }) do
    local r, w = BR.parse(b)
    check("bad '" .. b .. "' ignored with a warning",
          r == nil and type(w) == "string" and w:find("IGNORED", 1, true) ~= nil, w)
  end
end

-- ── 2. copy, not mutate ─────────────────────────────────────────────────
print("copy")
do
  local o = BR.make(BR.parse("p2:pp_spread=50:eval_iv=5:wsim=false"), L)
  local r10 = o.row(10)
  check("copy is a new table", r10 ~= L[10])
  check("pp_spread overridden", r10.pp_spread == 50, r10.pp_spread)
  check("eval_iv overridden", r10.eval_iv == 5, r10.eval_iv)
  check("wsim false", r10.wsim == false)
  check("other fields kept", r10.dij_short == L[10].dij_short and r10.pt2_eval == "v2"
        and r10.dbl_spread == L[10].dbl_spread and r10.pt2_angle_step == 1)
  check("same table on the next call (cached)", o.row(10) == r10)
  local r6 = o.row(6)
  check("other tier: its own row with the fields", r6.pp_spread == 50 and r6.dij_long == L[6].dij_long)
  local o2 = BR.make(BR.parse("p2:wsim=nil"), L)
  local r8 = o2.row(8)
  check("wsim=nil on tier 8 -> nil (sim all)", r8.wsim == nil and L[8].wsim == 5)
  check("shared rows untouched", same_as(SNAP), select(2, same_as(SNAP)))
end

-- ── 3. readers ──────────────────────────────────────────────────────────
-- init.lua's tier line, cut out of init.lua (real code): from
-- "state._capacity_tier = cur" to the bench_row line.
local f = assert(io.open("init.lua", "rb"))
local src = f:read("*a"):gsub("\r\n", "\n")   -- opt/ copies are CRLF
f:close()
local a = src:find("    state._capacity_tier = cur\n", 1, true)
local b0 = src:find("if state._bench_row then state._capacity = state._bench_row.row(cur) end", a or 1, true)
local b = b0 and src:find("\n", b0, true)
check("init.lua: tier line found", a and b and b > a)
local tier_line = assert((loadstring or load)(
  "return function(state, C, cur)\n" .. src:sub(a, b) .. "end", "init_tier_line"))()
check("init.lua: Brain.open calls bench_row.setup with the player number",
      src:find('require("bench_row").setup(state, C, info.player_number)', 1, true) ~= nil)

print("readers")
do
  -- player 2 listed, player 1 not
  local saved = C.BENCH_ROW_OVERRIDE
  C.BENCH_ROW_OVERRIDE = "p2+3:dbl_spread=17:dbl_split=33:pt2_eval=old:pt2_angle_step=3:pp_spread=50"
  local st2, st1 = {}, {}
  local o2, line2, w2 = BR.setup(st2, C, 2)
  local o1, line1, w1 = BR.setup(st1, C, 1)
  check("setup: player 2 affected", o2 ~= nil and st2._bench_row == o2 and w2 == nil)
  check("setup: log line names the player and fields",
        line2 == "[bench_row] player 2: tier row override (TEST ONLY) players 2+3: dbl_spread=17 dbl_split=33 pt2_eval=old pt2_angle_step=3 pp_spread=50",
        line2)
  check("setup: player 1 untouched", o1 == nil and st1._bench_row == nil and line1 == nil and w1 == nil)
  tier_line(st2, C, 10)
  tier_line(st1, C, 10)
  check("init tier line: player 2 gets the copy", st2._capacity ~= L[10] and st2._capacity.pp_spread == 50)
  check("init tier line: player 1 gets the shared row", st1._capacity == L[10])
  check("init tier line: tier kept", st2._capacity_tier == 10)

  local D = require("pt2_dbl")
  check("pt2_dbl dbl_spread: override 17", D._tier_val(st2, "dbl_spread", "PT2_DBL_SPREAD_TICKS", 5) == 17)
  check("pt2_dbl dbl_split: override 33", D._tier_val(st2, "dbl_split", "PT2_DBL_SPLIT_MAX_TICKS", 10) == 33)
  check("pt2_dbl dbl_spread: player 1 tier 10 = 5", D._tier_val(st1, "dbl_spread", "PT2_DBL_SPREAD_TICKS", 5) == L[10].dbl_spread)

  local E = require("pt2_eval")
  local save_bt = C.PT2_EVAL_BY_TIER
  C.PT2_EVAL_BY_TIER = true
  E.use(st2)
  check("pt2_eval: player 2 'old' at tier 10", E.choice() == "old", E.choice())
  E.use(st1)
  check("pt2_eval: player 1 'v2' at tier 10", E.choice() == "v2", E.choice())
  C.PT2_EVAL_BY_TIER = save_bt

  -- pt2_attack.build_inp: the angle step from the row (PT2_TIER_STRIDE)
  local U   = require("util")
  local cpf = require("cpathfinder")
  U.ttype = function() return C.T_GRASS end
  U.ttype_peek = U.ttype
  U.base_tile_stops_tank_shell = function() return false end
  cpf.lgm_travel_ticks_map = function() return 10 end
  cpf.KIND_NORMAL = cpf.KIND_NORMAL or 0
  cpf.dijkstra_lookup_by_kind = function() return 42 end
  package.loaded["print2"] = package.loaded["print2"] or setmetatable({}, { __call = function() end })
  local PA = require("pt2_attack")
  local A = { mx = 128, my = 120, owner = "hostile", health = 15, anger = 0, anger_tick = 100 }
  local w = { pills = { A }, pill_at = { [120 * 256 + 128] = { { id = 1, pill = A } } }, bases = {}, base_at = {} }
  local function step_for(st)
    local goal = { scan_spots = { { deg = 0, has_los = true, _adj_score = 1 } } }
    local inp = PA.build_inp(st, goal, { armour = 10, tankx = 128 * 256, tanky = 134 * 256 },
                             w, A, false, 0, 7.0, 100)
    return inp and inp.angle_step
  end
  local save_ts = C.PT2_TIER_STRIDE
  C.PT2_TIER_STRIDE = true
  local s2, s1 = step_for(st2), step_for(st1)
  check("pt2_attack angle step: player 2 = 3", s2 == 3, s2)
  check("pt2_attack angle step: player 1 tier 10 = 1", s1 == 1, s1)
  C.PT2_TIER_STRIDE = save_ts

  -- capture route probe: a pill 20 tiles off with a stale verdict. A probe
  -- that runs past the tier check drops the verdict (range gate); one that
  -- stops at the tier check keeps it.
  local cpf2 = require("cpathfinder")
  cpf2.smart_cost = cpf2.smart_cost or function() return 20 end
  cpf2.set_config = cpf2.set_config or function() end
  local G = require("goals")
  local save_dir = C.CAPTURE_ROUTE_DIRECT
  C.CAPTURE_ROUTE_DIRECT = true
  -- The range gate is what drops the verdict here; CAPTURE_ROUTE_LONG_PRICE
  -- would probe the far pill instead (test_capture_route_long.lua).
  local save_long = C.CAPTURE_ROUTE_LONG_PRICE
  C.CAPTURE_ROUTE_LONG_PRICE = false
  local pill = { mx = 140, my = 100 }
  local key = pill.my * 256 + pill.mx
  local function probe(st)
    st.tick = 100
    st.capture_route = { [key] = { marker = true } }
    G._capture_route_probe(st, {}, {}, pill, 1, 120, 100)
    return st.capture_route[key] ~= nil
  end
  check("probe tier 10, no override: runs (verdict dropped)", probe(st1) == false)
  C.BENCH_ROW_OVERRIDE = "p2:capture_route=off"
  local st3 = {}
  BR.setup(st3, C, 2)
  tier_line(st3, C, 10)
  check("capture_route=off: tier stays 10", st3._capacity_tier == 10 and st3._capacity.pp_spread == L[10].pp_spread)
  check("capture_route=off: probe stops (verdict kept)", probe(st3) == true)
  local st4 = { _capacity_tier = 5, _capacity = L[5] }
  check("tier 5, no override: probe stops (the old rule)", probe(st4) == true)
  C.CAPTURE_ROUTE_DIRECT = save_dir
  C.CAPTURE_ROUTE_LONG_PRICE = save_long

  -- ── 4. "" = off ──────────────────────────────────────────────────────
  C.BENCH_ROW_OVERRIDE = ""
  local st5 = { _bench_row = "stale" }
  local o5, l5, w5 = BR.setup(st5, C, 2)
  check("\"\": nothing set, no line, no warning", o5 == nil and st5._bench_row == nil and l5 == nil and w5 == nil)
  tier_line(st5, C, 7)
  check("\"\": shared row", st5._capacity == L[7])
  C.BENCH_ROW_OVERRIDE = "p2:pp_spread=abc"
  local st6 = {}
  local o6, l6, w6 = BR.setup(st6, C, 2)
  check("bad syntax: off, with a warning", o6 == nil and st6._bench_row == nil and l6 == nil
        and type(w6) == "string", w6)
  C.BENCH_ROW_OVERRIDE = saved
  check("shared rows untouched after the readers", same_as(SNAP), select(2, same_as(SNAP)))
end

-- ── 5. the init string through init.lua's real chunk-load parse ─────────
print("init string")
do
  local saved_init, saved_arg = rawget(_G, "BRAIN_INIT"), rawget(_G, "BRAIN_INIT_ARG")
  local STOP = {}
  local function new_brain(arg, init)
    local freshC = dofile("constants.lua")
    rawset(_G, "BRAIN_INIT", init)
    rawset(_G, "BRAIN_INIT_ARG", arg)
    local chunk = assert(loadfile("init.lua"))
    local env = setmetatable({
      require = function(m)
        if m == "constants" then return freshC end
        if m == "bitcompat" then return require(m) end
        error(STOP)
      end,
    }, { __index = _G, __newindex = _G })
    setfenv(chunk, env)
    local ok, err = pcall(chunk)
    rawset(_G, "BRAIN_INIT", saved_init)
    rawset(_G, "BRAIN_INIT_ARG", saved_arg)
    return freshC, (not ok and err == STOP)
  end
  local V = "p2+3:pp_spread=50:eval_iv=5"
  local fc, reached = new_brain("cfg=BENCH_ROW_OVERRIDE=" .. V .. ";mode=default;difficulty=hard", nil)
  check("BRAIN_INIT_ARG: the parse ran", reached)
  check("BRAIN_INIT_ARG: knob set", fc.BENCH_ROW_OVERRIDE == V, fc.BENCH_ROW_OVERRIDE)
  local spec = BR.parse(fc.BENCH_ROW_OVERRIDE)
  check("BRAIN_INIT_ARG: value parses", spec and BR.matches(spec, 3) and spec.list[2][2] == 5)
  -- -bot-init "0-7=<path>[cfg=BENCH_ROW_OVERRIDE=...;cfg=PT2_EVAL_BY_TIER=true]":
  -- the DS hands the [..] as the BRAIN_INIT table (repeated cfg joined with
  -- ';') and BRAIN_INIT_ARG holds the mode/difficulty tokens.
  fc, reached = new_brain("mode=default;difficulty=hard",
    { cfg = "BENCH_ROW_OVERRIDE=p2+3:capture_route=off;cfg=PT2_EVAL_BY_TIER=true" })
  check("BRAIN_INIT table: the parse ran", reached)
  check("BRAIN_INIT table: knob set", fc.BENCH_ROW_OVERRIDE == "p2+3:capture_route=off", fc.BENCH_ROW_OVERRIDE)
  check("BRAIN_INIT table: second cfg kept", fc.PT2_EVAL_BY_TIER == true)
  fc = new_brain("cfg=BENCH_ROW_OVERRIDE=p2:wsim=nil", nil)
  check("wsim=nil passes as a string", fc.BENCH_ROW_OVERRIDE == "p2:wsim=nil", fc.BENCH_ROW_OVERRIDE)
  fc = new_brain("cfg=BENCH_ROW_OVERRIDE=p2:wsim=false", nil)
  check("wsim=false passes as a string", fc.BENCH_ROW_OVERRIDE == "p2:wsim=false", fc.BENCH_ROW_OVERRIDE)
  fc = new_brain("mode=default;difficulty=hard", nil)
  check("no cfg: knob stays \"\"", fc.BENCH_ROW_OVERRIDE == "")
  -- the DS init table holds 63 characters per value: "BENCH_ROW_OVERRIDE="
  -- leaves 44 for the override
  check("example fits the DS init table (value < 64)", #("BENCH_ROW_OVERRIDE=" .. V) < 64, #("BENCH_ROW_OVERRIDE=" .. V))
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
