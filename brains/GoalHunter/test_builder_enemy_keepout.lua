-- =========================================================================
-- test_builder_enemy_keepout.lua -- standalone unit tests (2026-12-06) for
-- C.BUILDER_ENEMY_TANK_KEEPOUT (builder_keepout.lua, builder.lua
-- send_refused, builder_pool.lua winner gate, goals.lua placement scan).
-- Debug session 20261205_233341_1_shakedown_oil bot0 t=4788: place_pill sent
-- the builder to (113,126) with enemy tank p3 2-3 squares away; he died at
-- 4955 and the pill fell neutral on the spot.
--   0. knobs: on by default, off in KEEL and MAST; radii 6 / 6; C_NAMES.
--   1. bot enemy 5 squares from the target: deny (on=target), logged.
--   2. bot enemy 7 squares from the target: allow.
--   3. enemy beside the walk (not the target): deny on=path.
--   4. human enemy uses BUILDER_ENEMY_HUMAN_KEEPOUT_TILES, bot uses BOT.
--   5. builder.decide's send_refused: deny + bail "enemy_keepout"; a
--      player's pill_place order is exempt; the log is edge-triggered.
--   6. builder pool: pool_deny rejects the row with reason enemy_keepout.
--   7. knob off: no deny, no log (old behaviour).
--   8. carried-pill placement: the scan pick moves out of the radius of an
--      enemy tank that sits by the knob-off pick; reject_cand logged.
-- No engine: influence +20 everywhere, every tile placeable, every path 10.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_builder_enemy_keepout.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
local function cap(...)
  local t = {}
  for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
  LOG[#LOG + 1] = table.concat(t, "")
end
package.loaded["print2"] = cap
_G.print2 = cap
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_dijkstra_lookup_by_kind = function() return 10 end
_G.cpf_dijkstra_trace_path_by_kind = function() return nil end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.cpf_lgm_travel_ticks_map = function() return 10 end
_G.KIND_NORMAL = 0
_G.OBJECT_TANK, _G.OBJECT_SHOT = _G.OBJECT_TANK or 0, _G.OBJECT_SHOT or 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1

local C       = require("constants")
C.DOSSIER_MOMENTUM = 0   -- an enemy with no record = the plain rule here
C.PP_UTIL_PER_PILLS = 0   -- 2026-12-10: this file needs no utility reserve (ceil(total / 8): test_pp_util_per_pills.lua)
local U       = require("util")
local cpf     = require("cpathfinder")
local threat  = require("threat")
local PP      = require("pill_portfolio")
local danger  = require("danger")
local squad   = require("squad")
local builder = require("builder")
local BKO     = require("builder_keepout")
-- 2026-12-07: this file tests the keep-out alone; the trip limit has its
-- own test (test_builder_trip_limit.lua).
C.BUILDER_TRIP_LIMIT = false

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then
    pass = pass + 1
    print(string.format("  ok   %s", name))
  else
    fail = fail + 1
    print(string.format("  FAIL %s   (got %s)", name, tostring(got)))
  end
end
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat) then return s end end
  return nil
end
local function count(pat)
  local n = 0
  for _, s in ipairs(LOG) do if s:find(pat) then n = n + 1 end end
  return n
end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("BUILDER_ENEMY_TANK_KEEPOUT default true", C.BUILDER_ENEMY_TANK_KEEPOUT == true)
check("PRESETS.keel off", C.PRESETS.keel.BUILDER_ENEMY_TANK_KEEPOUT == false)
check("PRESETS.mast off", C.PRESETS.mast.BUILDER_ENEMY_TANK_KEEPOUT == false)
check("BOT radius 6", C.BUILDER_ENEMY_BOT_KEEPOUT_TILES == 6, C.BUILDER_ENEMY_BOT_KEEPOUT_TILES)
check("HUMAN radius 6", C.BUILDER_ENEMY_HUMAN_KEEPOUT_TILES == 6, C.BUILDER_ENEMY_HUMAN_KEEPOUT_TILES)
do
  local PR = require("pool_render")
  local want = { BUILDER_ENEMY_TANK_KEEPOUT = true, BUILDER_ENEMY_BOT_KEEPOUT_TILES = true,
                 BUILDER_ENEMY_HUMAN_KEEPOUT_TILES = true }
  local n = 0
  for _, nm in ipairs(PR.C_NAMES) do if want[nm] then n = n + 1 end end
  check("pool_render C_NAMES has the 3 names", n == 3, n)
end

-- ── Trip fixtures ────────────────────────────────────────────────────────
-- We are p0 (bot). p1 = enemy bot, p2 = enemy human. Tank at (100,128).
local NOW = 4788
local TMX, TMY = 100, 128
local function tinfo()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           carried_pills = 1, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 0,
           allies = 0x1, player_bots = 0x3, objects = {} }
end
local function tstate(enemies, tick)
  local et = {}
  for i, e in ipairs(enemies) do et[i] = { id = e[1], mx = e[2], my = e[3] } end
  return { tick = tick or NOW, perc = { enemy_tanks = et }, builder = { mode = "place_pill" } }
end

-- ── 1. bot enemy at 5: deny ──────────────────────────────────────────────
print("1. bot enemy 5 from the target")
do
  LOG = {}
  local st = tstate({ { 1, 115, 128 } })
  local no = BKO.deny(st, tinfo(), NOW, "place_pill", 110, 128)
  check("deny", no == true, no)
  local s = logged("^BUILDER_KEEPOUT ")
  if HAS_PRINT2 then
    check("log line format",
          s == "BUILDER_KEEPOUT t=4788 job=place_pill target=(110,128) enemy=p1@(115,128) dist=5.0 r=6 bot action=deny on=target",
          s)
  end
end

-- ── 2. bot enemy at 7: allow ─────────────────────────────────────────────
print("2. bot enemy 7 from the target")
do
  LOG = {}
  local st = tstate({ { 1, 117, 128 } })
  check("allow", BKO.deny(st, tinfo(), NOW, "place_pill", 110, 128) == false)
  check("no log", logged("BUILDER_KEEPOUT") == nil, LOG[1])
  -- Exactly 6 (the radius) still denies; Euclidean: (116,128) is 6.
  local st6 = tstate({ { 1, 116, 128 } })
  check("Euclidean 6 denies", BKO.deny(st6, tinfo(), NOW, "farm", 110, 128) == true)
  -- Diagonal (116,134): Chebyshev 6 but Euclidean 8.5: allow (round area).
  local std = tstate({ { 1, 116, 134 } })
  check("diagonal Chebyshev 6 / Euclidean 8.5 allows", BKO.deny(std, tinfo(), NOW, "farm", 110, 128) == false)
  -- (114,132): Euclidean 5.7 denies.
  local st57 = tstate({ { 1, 114, 132 } })
  check("Euclidean 5.7 denies", BKO.deny(st57, tinfo(), NOW, "farm", 110, 128) == true)
end

-- ── 3. walk path ─────────────────────────────────────────────────────────
print("3. enemy beside the walk")
do
  LOG = {}
  -- Target (120,128) is 12 from (108,133); the walk square (108,128) is 5.
  local st = tstate({ { 1, 108, 133 } })
  local no = BKO.deny(st, tinfo(), NOW, "farm", 120, 128)
  check("deny on the path", no == true)
  if HAS_PRINT2 then
    check("log on=path", logged("action=deny on=path") ~= nil, LOG[1])
  end
  -- 7 off the walk: clear.
  local st2 = tstate({ { 1, 108, 135 } })
  check("7 off the walk: allow", BKO.deny(st2, tinfo(), NOW, "farm", 120, 128) == false)
end

-- ── 4. human radius ──────────────────────────────────────────────────────
print("4. human radius")
do
  C.BUILDER_ENEMY_HUMAN_KEEPOUT_TILES = 4
  LOG = {}
  local sth = tstate({ { 2, 115, 128 } })     -- p2: human, 5 away
  check("human at 5, HUMAN r=4: allow", BKO.deny(sth, tinfo(), NOW, "farm", 110, 128) == false)
  local stb = tstate({ { 1, 115, 128 } })     -- p1: bot, 5 away
  check("bot at 5, BOT r=6: deny", BKO.deny(stb, tinfo(), NOW, "farm", 110, 128) == true)
  local sth4 = tstate({ { 2, 114, 128 } })    -- human, 4 away
  LOG = {}
  check("human at 4, HUMAN r=4: deny", BKO.deny(sth4, tinfo(), NOW, "farm", 110, 128) == true)
  if HAS_PRINT2 then
    check("log says human r=4", logged("enemy=p2@%(114,128%) dist=4.0 r=4 human action=deny") ~= nil, LOG[1])
  end
  -- No player number: the human radius.
  check("radius(nil) is the human one", select(2, BKO.radius(tinfo(), nil)) == "human")
  C.BUILDER_ENEMY_HUMAN_KEEPOUT_TILES = 6
  -- info.objects fallback when perception did not run: hostile bit only.
  local inf = tinfo()
  inf.objects = { { type = OBJECT_TANK, x = 115 * 256 + 128, y = 128 * 256 + 128, idnum = 1, info = OBJECT_HOSTILE },
                  { type = OBJECT_TANK, x = 111 * 256 + 128, y = 128 * 256 + 128, idnum = 3, info = 0 } }
  LOG = {}
  local no = BKO.deny({ tick = NOW }, inf, NOW, "farm", 110, 128)
  if HAS_PRINT2 then
    check("objects fallback: hostile p1 denies, ally ignored", no == true and logged("enemy=p1@") ~= nil, LOG[1])
  end
end

-- ── 5. builder.decide send_refused ───────────────────────────────────────
print("5. builder send_refused")
do
  LOG = {}
  local st = tstate({ { 1, 113, 128 } })
  local r = builder._send_refused(st, {}, tinfo(), NOW, "place_pill", 110, 128)
  check("send refused", r == true)
  check("bail why=enemy_keepout", st._builder_no_dispatch and st._builder_no_dispatch.why == "enemy_keepout",
        st._builder_no_dispatch and st._builder_no_dispatch.why)
  -- Same deny on the next tick: no second line.
  st.tick = NOW + 1
  builder._send_refused(st, {}, tinfo(), NOW + 1, "place_pill", 110, 128)
  if HAS_PRINT2 then
    check("edge-triggered: one line over 2 ticks", count("^BUILDER_KEEPOUT") == 1, count("^BUILDER_KEEPOUT"))
  end
  -- After a gap it logs again.
  st.tick = NOW + 10
  builder._send_refused(st, {}, tinfo(), NOW + 10, "place_pill", 110, 128)
  if HAS_PRINT2 then
    check("logs again after a gap", count("^BUILDER_KEEPOUT") == 2, count("^BUILDER_KEEPOUT"))
  end
  -- A player's own place order is exempt.
  local sp = tstate({ { 1, 113, 128 } })
  sp.goal = { kind = "pill_place" }
  check("pill_place order exempt", builder._send_refused(sp, {}, tinfo(), NOW, "place_pill", 110, 128) == false)
  -- The emergency drop beside our tank (offensive_build / panic) is exempt;
  -- the same goal flag on another site is not.
  local sf = tstate({ { 1, 104, 128 } })
  sf.goal = { kind = "place_pill_strategic", _place_forced = true }
  check("forced place_pill exempt", builder._send_refused(sf, {}, tinfo(), NOW, "place_pill", 101, 128) == false)
  check("forced goal: farm still denied", builder._send_refused(sf, {}, tinfo(), NOW, "gather", 101, 128) == true)
  -- Clear: the old answer (no shells = no certain death).
  local sc = tstate({ { 1, 130, 128 } })
  check("clear: not refused", builder._send_refused(sc, {}, tinfo(), NOW, "place_pill", 110, 128) == false)
end

-- ── 6. builder pool row ──────────────────────────────────────────────────
print("6. builder pool row")
do
  LOG = {}
  -- The 4957 case: bot1 sent a rebuild to the dead pill's square with p3 by it.
  local st = tstate({ { 1, 112, 125 } })
  local row = { type = "rebuild", mx = 113, my = 126 }
  check("row denied", BKO.pool_deny(st, tinfo(), NOW, row) == true)
  check("row.reject enemy_keepout", row.reject and row.reject:find("^enemy_keepout%(p1 bot d=1%.4 r=6 on=target%)") ~= nil,
        row.reject)
  check("row.reject_key", row.reject_key == "enemy_keepout:p1", row.reject_key)
  if HAS_PRINT2 then
    check("log job=pool:rebuild", logged("job=pool:rebuild target=%(113,126%)") ~= nil, LOG[1])
  end
  local row2 = { type = "farm", mx = 90, my = 128 }
  check("far row allowed", BKO.pool_deny(st, tinfo(), NOW, row2) == false and row2.reject == nil)
end

-- ── 7. knob off ──────────────────────────────────────────────────────────
print("7. knob off")
do
  C.BUILDER_ENEMY_TANK_KEEPOUT = false
  LOG = {}
  local st = tstate({ { 1, 111, 128 } })
  check("deny false", BKO.deny(st, tinfo(), NOW, "farm", 110, 128) == false)
  check("send_refused false", builder._send_refused(st, {}, tinfo(), NOW, "place_pill", 110, 128) == false)
  check("cand_ctx nil", BKO.cand_ctx(st, tinfo()) == nil)
  check("no log", logged("BUILDER_KEEPOUT") == nil)
  C.BUILDER_ENEMY_TANK_KEEPOUT = true
end

-- ── 8. carried-pill placement scan ───────────────────────────────────────
print("8. placement scan rejects a candidate near an enemy tank")
cpf.influence_at   = function() return 20 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function() return true end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
U.ttype_peek       = function() return 4 end
threat.at          = function() return 0 end
threat.coverage_at = function() return 0 end
threat.pill_at     = function() return 0 end
danger.should_panic_build = function() return false, 0, "test" end
squad.blitz_shot_lines = function() return nil end
builder.place_tile_valid = function() return true end

local G = require("goals")
C.DEFEND_ALARM_MODE        = true
C.BLITZ_NO_BUILD_ACTIVE    = false
C.PLACE_PILL_MAN_PATH_SAFE = false
C.PLACE_PILL_BEHIND_ONLY   = false
C.FOCUS_SPIKE_BASE_RULE    = false
C.FOCUS_SPIKE_PILL_RULE    = false
C.FOCUS_SPIKE_PAIR         = "off"
C.FOCUS_SPIKE_ENABLED      = false
C.PILL_PLACE_TURTLE        = false
C.PLACE_FRONT_FALLBACK     = false
C.PLACE_SCAN_PILL_LINE     = false
C.PLACE_ALARM_SUPPORT      = false
C.STRATEGIC_PLACE_STRICT_NEED = false
C.STRATEGIC_PLACE_MIN_SCORE       = -1e9
C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = -1e9
C.OFF_BUILD_THREAT_RANGE   = -1      -- no offensive drop: the scan itself is tested
PP.set_targets(1, 1, 1, 0, "test")

local eval_pps
do
  local i = 1
  while true do
    local n, v = debug.getupvalue(G.score_place_tile, i)
    if not n then break end
    if n == "eval_place_pill_strategic" then eval_pps = v end
    i = i + 1
  end
end
check("eval_place_pill_strategic reachable", eval_pps ~= nil)

local function pworld()
  return { pills = { [1] = { owner = "friendly", in_tank = true, health = 0, mx = TMX, my = TMY } },
           bases = {}, tanks = {}, pill_at = {}, base_at = {} }
end
local function pstate(enemies, pr)
  local et = {}
  for i, e in ipairs(enemies) do et[i] = { id = e[1], mx = e[2], my = e[3], dist = 30 } end
  return { tick = NOW, phase = "middle", cost_cache = {},
           perc = { enemy_tanks = et, friendly_pills_damaged = 0 },
           _capacity = { place_r = pr or 12 } }
end
local function place(enemies, pr)
  LOG = {}
  local st = pstate(enemies, pr)
  local ok, r = pcall(eval_pps, st, pworld(), tinfo(), TMX, TMY, false, 40)
  if not ok then print("    place error: " .. tostring(r)); r = nil end
  return r and r.goal, st
end
local function eucl(g, x, y) return math.sqrt((g.mx - x) ^ 2 + (g.my - y) ^ 2) end

do
  -- Enemy far away: the pick the scan makes on its own.
  local g0 = place({ { 1, 200, 200 } })
  check("baseline pick", g0 ~= nil, g0)
  if g0 then
    -- Knob off, enemy bot on the baseline pick: the old pick is inside
    -- the radius (the builder would walk up to the enemy tank).
    C.BUILDER_ENEMY_TANK_KEEPOUT = false
    local goff = place({ { 1, g0.mx, g0.my } })
    check("knob off: pick within 6 of the enemy", goff and eucl(goff, g0.mx, g0.my) <= 6,
          goff and (goff.mx .. "," .. goff.my))
    check("knob off: no BUILDER_KEEPOUT", logged("BUILDER_KEEPOUT") == nil)
    C.BUILDER_ENEMY_TANK_KEEPOUT = true
    -- Knob on: the pick is out of the radius of the enemy bot.
    local g1 = place({ { 1, g0.mx, g0.my } })
    check("knob on: pick moved out of the radius (Euclidean > 6)", g1 and eucl(g1, g0.mx, g0.my) > 6,
          g1 and (g1.mx .. "," .. g1.my))
    if HAS_PRINT2 then
      check("reject_cand logged", logged("^BUILDER_KEEPOUT t=4788 job=place_scan .* action=reject_cand on=target n=%d+") ~= nil,
            logged("BUILDER_KEEPOUT"))
    end
    -- place_r 4 (9x9 around the tank): an enemy on the tank square covers
    -- the whole scan, so no pick (keep carrying).
    local g2 = place({ { 1, TMX, TMY } }, 4)
    check("enemy covers the whole scan: no pick", g2 == nil, g2 and (g2.mx .. "," .. g2.my))
  end
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
