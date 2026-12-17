-- =========================================================================
-- test_builder_trip_limit.lua -- standalone unit tests (Andrew, 2026-12-07)
-- for C.BUILDER_TRIP_LIMIT (builder_keepout.lua: M.trip, M.deny,
-- M.pool_deny, the placement scan ctx; builder.lua send_refused exemptions).
--   0. knobs: on by default, off in KEEL and MAST; values; C_NAMES.
--   1. no enemy: allow.            2. enemy far (d_eff >= 23): allow.
--   3. d_min 8: L_max 2; 3-tile walk refused, 2-tile allowed; log line.
--   4. d_min 15: L_max 5.52.
--   5. the enemy closest to the MIDDLE of a long walk counts.
--   6. cover: 18 deg counts, 39 deg not, behind the enemy not, dead not,
--      enemy-owned not, 3 covering pills capped at 2.
--   7. knob off: allow, no log.
--   8. send_refused: refused + bail; pill_place / _place_forced exempt.
--   9. pool row reject trip_limit(...).
--  10. placement scan ctx: no trip limit (review round 2, 2026-12-08);
--      the real send still tests the walk. 10b. log edge per job + dest.
--  11. ok lines only under BRAIN_DEBUG_MODE; keep-out still wins first.
--  12. BUILDER_TRIP_ALL_ENEMIES (2026-12-08): the strictest L_max of all
--      enemies counts; off = the nearest enemy only.
--  13. BUILDER_TRIP_REPAIR_BONUS_TILES (2026-12-08): a pool topup (pill
--      repair) gets L_max + 3; farm and rebuild do not.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_builder_trip_limit.lua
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
local builder = require("builder")
local BKO     = require("builder_keepout")
-- These cases are the d_min / d_eff formula: BUILDER_TRIP_RACE (2026-12-10,
-- test_builder_trip_race.lua) replaces it when on.
C.BUILDER_TRIP_RACE = false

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
local function near(a, b) return a and math.abs(a - b) < 1e-6 end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("BUILDER_TRIP_LIMIT default true", C.BUILDER_TRIP_LIMIT == true)
check("PRESETS.keel off", C.PRESETS.keel.BUILDER_TRIP_LIMIT == false)
check("PRESETS.mast off", C.PRESETS.mast.BUILDER_TRIP_LIMIT == false)
check("values 2 / 0.67 / 7 / 0.16 / 23 / 3 / 2 / 30",
      C.BUILDER_TRIP_MIN_TILES == 2 and C.BUILDER_TRIP_SLOPE == 0.67
      and C.BUILDER_TRIP_GUN_TILES == 7 and C.BUILDER_TRIP_OFFSET == 0.16
      and C.BUILDER_TRIP_FREE_TILES == 23 and C.BUILDER_TRIP_COVER_TILES == 3
      and C.BUILDER_TRIP_COVER_MAX == 2 and C.BUILDER_TRIP_COVER_DEG == 30)
do
  local PR = require("pool_render")
  local want = { "BUILDER_TRIP_LIMIT", "BUILDER_TRIP_MIN_TILES", "BUILDER_TRIP_SLOPE",
                 "BUILDER_TRIP_GUN_TILES", "BUILDER_TRIP_OFFSET", "BUILDER_TRIP_FREE_TILES",
                 "BUILDER_TRIP_COVER_TILES", "BUILDER_TRIP_COVER_MAX", "BUILDER_TRIP_COVER_DEG" }
  local have = {}
  for _, nm in ipairs(PR.C_NAMES) do have[nm] = true end
  local n = 0
  for _, nm in ipairs(want) do if have[nm] then n = n + 1 end end
  check("pool_render C_NAMES has the 9 names", n == 9, n)
end

-- ── fixtures ─────────────────────────────────────────────────────────────
-- We are p0. p1 = enemy bot. Tank centre (100.5, 128.5). The walk to
-- (mx, 128) has length mx - 100.
local NOW = 5000
local TMX, TMY = 100, 128
local function tinfo()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           carried_pills = 1, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 0,
           allies = 0x1, player_bots = 0x3, objects = {} }
end
-- pills: { {dx, dy, owner, health}, ... } relative to the square of P.
local function tstate(enemies, pills, px, py)
  local et = {}
  for i, e in ipairs(enemies) do et[i] = { id = e[1], mx = e[2], my = e[3] } end
  local wp = {}
  for i, p in ipairs(pills or {}) do
    wp[i] = { mx = px + p[1], my = py + p[2], owner = p[3] or "friendly", health = p[4] or 8 }
  end
  return { tick = NOW, perc = { enemy_tanks = et }, builder = { mode = "farm" },
           world = { pills = wp } }
end

-- ── 1. no enemy ──────────────────────────────────────────────────────────
print("1. no enemy")
do
  LOG = {}
  local st = tstate({})
  check("trip nil", BKO.trip(st, tinfo(), 120, 128) == nil)
  check("deny false", BKO.deny(st, tinfo(), NOW, "farm", 120, 128) == false)
  check("no log", #LOG == 0, LOG[1])
end

-- ── 2. enemy far ─────────────────────────────────────────────────────────
print("2. enemy far (d_eff >= 23)")
do
  LOG = {}
  local st = tstate({ { 1, 110, 160 } })   -- 32 below a 20-tile walk
  local r = BKO.trip(st, tinfo(), 120, 128)
  check("no limit", r and r.L_max == math.huge and r.refuse == false, r and r.L_max)
  check("deny false", BKO.deny(st, tinfo(), NOW, "farm", 120, 128) == false)
  -- Exactly 23: still no limit.
  local st23 = tstate({ { 1, 110, 151 } })
  local r23 = BKO.trip(st23, tinfo(), 120, 128)
  check("d_min 23: no limit", r23 and near(r23.d_min, 23) and r23.L_max == math.huge, r23 and r23.d_min)
end

-- ── 3. d_min 8 ───────────────────────────────────────────────────────────
print("3. d_min 8: L_max = max(2, 0.67*1 + 0.16) = 2")
do
  LOG = {}
  local st = tstate({ { 1, 101, 136 } })   -- 8 below (101.5, 128.5)
  local r = BKO.trip(st, tinfo(), 103, 128)
  check("d_min 8", r and near(r.d_min, 8), r and r.d_min)
  check("L_max 2", r and near(r.L_max, 2), r and r.L_max)
  check("3-tile walk refused", BKO.deny(st, tinfo(), NOW, "farm", 103, 128) == true)
  if HAS_PRINT2 then
    check("log line",
          logged("^BUILDER_TRIP_LIMIT") ==
          "BUILDER_TRIP_LIMIT t=5000 job=farm dest=(103,128) L=3.0 d_min=8.0 n=0 d_eff=8.0 L_max=2.0 enemy=p1 -> refuse",
          logged("^BUILDER_TRIP_LIMIT"))
  end
  check("2-tile walk allowed", BKO.deny(st, tinfo(), NOW, "farm", 102, 128) == false)
end

-- ── 4. d_min 15 ──────────────────────────────────────────────────────────
print("4. d_min 15: L_max = 0.67*8 + 0.16 = 5.52")
do
  local st = tstate({ { 1, 101, 143 } })
  local r = BKO.trip(st, tinfo(), 105, 128)
  check("L_max 5.52", r and near(r.L_max, 5.52), r and r.L_max)
  check("5-tile walk allowed", BKO.deny(st, tinfo(), NOW, "farm", 105, 128) == false)
  check("6-tile walk refused", BKO.deny(st, tinfo(), NOW, "farm", 106, 128) == true)
end

-- ── 5. the middle of a long walk ─────────────────────────────────────────
print("5. enemy closest to the middle of a long walk")
do
  LOG = {}
  -- Walk (100.5,128.5) -> (120.5,128.5); enemy 8 below its middle, 12.8
  -- from the destination.
  local st = tstate({ { 1, 110, 136 } })
  local r = BKO.trip(st, tinfo(), 120, 128)
  check("d_min = 8 (to the middle, not 12.8 to the dest)", r and near(r.d_min, 8), r and r.d_min)
  check("refused (L 20 > 2)", r and r.refuse == true)
  -- The closest of two enemies counts.
  local st2 = tstate({ { 2, 110, 145 }, { 1, 110, 136 } })
  local r2 = BKO.trip(st2, tinfo(), 120, 128)
  check("closest enemy counts", r2 and r2.e.pn == 1 and near(r2.d_min, 8), r2 and r2.e.pn)
end

-- ── 6. cover ─────────────────────────────────────────────────────────────
-- E at (101.5,136.5), P = (101.5,128.5), P->E straight down (+y), 8 long.
print("6. cover pills")
do
  local E = { { 1, 101, 136 } }
  local function n_for(pills)
    local r = BKO.trip(tstate(E, pills, 101, 128), tinfo(), 104, 128)
    return r and r.n
  end
  check("no pill: n 0", n_for({}) == 0)
  check("pill at 18 deg (1,3) counts", n_for({ { 1, 3 } }) == 1, n_for({ { 1, 3 } }))
  check("pill at 39 deg (4,5) does not", n_for({ { 4, 5 } }) == 0, n_for({ { 4, 5 } }))
  check("pill behind the enemy (0,10) does not", n_for({ { 0, 10 } }) == 0)
  check("dead pill does not", n_for({ { 0, 3, "friendly", 0 } }) == 0)
  check("enemy-owned pill does not", n_for({ { 0, 3, "hostile" } }) == 0)
  check("neutral pill does not", n_for({ { 0, 3, "neutral" } }) == 0)
  check("pill on the far side of the walk (0,-3) does not", n_for({ { 0, -3 } }) == 0)
  -- One cover: d_eff 11, L_max 0.67*4 + 0.16 = 2.84: a 4-tile walk still
  -- refused. Two: d_eff 14, L_max 4.85: allowed.
  local r1 = BKO.trip(tstate(E, { { 1, 3 } }, 101, 128), tinfo(), 104, 128)
  check("1 cover: d_eff 11, L_max 2.84, refused",
        r1 and near(r1.d_eff, 11) and near(r1.L_max, 2.84) and r1.refuse, r1 and r1.L_max)
  local r2 = BKO.trip(tstate(E, { { 1, 3 }, { 0, 2 } }, 101, 128), tinfo(), 104, 128)
  check("2 covers: d_eff 14, L_max 4.85, allowed",
        r2 and near(r2.d_eff, 14) and near(r2.L_max, 4.85) and not r2.refuse, r2 and r2.L_max)
  local r3 = BKO.trip(tstate(E, { { 1, 3 }, { 0, 2 }, { 0, 4 } }, 101, 128), tinfo(), 104, 128)
  check("3 covers: n 3, capped at 2 (d_eff 14)", r3 and r3.n == 3 and near(r3.d_eff, 14), r3 and r3.d_eff)
  -- Our carried pill (in our tank) is not cover.
  local stc = tstate(E, { { 0, 3 } }, 101, 128)
  stc.world.pills[1].in_tank = true
  local rc = BKO.trip(stc, tinfo(), 104, 128)
  check("carried pill does not", rc and rc.n == 0, rc and rc.n)
end

-- ── 7. knob off ──────────────────────────────────────────────────────────
print("7. knob off")
do
  C.BUILDER_TRIP_LIMIT = false
  LOG = {}
  local st = tstate({ { 1, 101, 136 } })
  check("trip nil", BKO.trip(st, tinfo(), 103, 128) == nil)
  check("deny false (as before)", BKO.deny(st, tinfo(), NOW, "farm", 120, 128) == false)
  check("send_refused false", builder._send_refused(st, {}, tinfo(), NOW, "place_pill", 120, 128) == false)
  local ctx = BKO.cand_ctx(st, tinfo())
  check("scan ctx allows", ctx and ctx:rej(120, 128) == false)
  check("no log", logged("BUILDER_TRIP_LIMIT") == nil, LOG[1])
  C.BUILDER_TRIP_LIMIT = true
end

-- ── 8. send_refused and the exemptions ───────────────────────────────────
print("8. send_refused")
do
  LOG = {}
  local st = tstate({ { 1, 110, 136 } })
  check("refused", builder._send_refused(st, {}, tinfo(), NOW, "gather", 120, 128) == true)
  check("bail recorded", st._builder_no_dispatch and st._builder_no_dispatch.site == "gather")
  if HAS_PRINT2 then
    check("logged job=gather", logged("^BUILDER_TRIP_LIMIT .*job=gather .*%-> refuse") ~= nil, LOG[1])
  end
  local sp = tstate({ { 1, 110, 136 } })
  sp.goal = { kind = "pill_place" }
  check("pill_place order exempt", builder._send_refused(sp, {}, tinfo(), NOW, "place_pill", 120, 128) == false)
  local sf = tstate({ { 1, 110, 136 } })
  sf.goal = { kind = "place_pill_strategic", _place_forced = true }
  check("_place_forced place_pill exempt", builder._send_refused(sf, {}, tinfo(), NOW, "place_pill", 120, 128) == false)
  check("_place_forced goal: gather still refused", builder._send_refused(sf, {}, tinfo(), NOW, "gather", 120, 128) == true)
end

-- ── 9. pool row ──────────────────────────────────────────────────────────
print("9. builder pool row")
do
  LOG = {}
  local st = tstate({ { 1, 110, 136 } })
  local row = { type = "repair", mx = 120, my = 128 }
  check("row denied", BKO.pool_deny(st, tinfo(), NOW, row) == true)
  check("row.reject trip_limit",
        row.reject == "trip_limit(p1 L=20.0 L_max=2.0 d_min=8.0 n=0)", row.reject)
  check("row.reject_key", row.reject_key == "trip_limit:p1", row.reject_key)
  if HAS_PRINT2 then
    check("log job=pool:repair", logged("job=pool:repair dest=%(120,128%)") ~= nil, LOG[1])
  end
  local row2 = { type = "farm", mx = 102, my = 128 }
  check("2-tile row allowed", BKO.pool_deny(st, tinfo(), NOW, row2) == false and row2.reject == nil)
end

-- ── 10. placement scan ctx ───────────────────────────────────────────────
-- Review round 2 (2026-12-08, Andrew): the scan's 1-tile walk could never
-- pass L_max (never under MIN_TILES 2), so the scan has no trip limit now.
-- Even at MIN_TILES 0 no scan square is refused by it; the keep-out target
-- test still runs, and the real send (M.deny) still tests the walk.
print("10. placement scan")
do
  LOG = {}
  local st = tstate({ { 1, 101, 136 } })
  local ctx = BKO.cand_ctx(st, tinfo())
  check("MIN 2: 3-tile square kept", ctx:rej(103, 128) == false)
  check("MIN 2: 20-tile square kept", ctx:rej(120, 128) == false)
  check("MIN 2: no rejects", ctx.n == 0, ctx.n)
  local saved_min = C.BUILDER_TRIP_MIN_TILES
  C.BUILDER_TRIP_MIN_TILES = 0
  local c2 = BKO.cand_ctx(st, tinfo())
  check("MIN 0: square 8.06 from the enemy kept (no scan trip limit)", c2:rej(103, 128) == false)
  check("MIN 0: no trip fields on the ctx", c2.tn == nil and c2.tfirst == nil)
  check("MIN 0: no rejects", c2.n == 0, c2.n)
  BKO.log_cands(st, c2, NOW)
  check("no place_scan line", logged("place_scan") == nil, logged("place_scan"))
  C.BUILDER_TRIP_MIN_TILES = saved_min
  check("keep-out target test still rejects", c2:rej(101, 134) == true and c2.n == 1, c2.n)
  -- The real send (M.deny) still tests the walk from our tank.
  check("send to (120,128) still refused", BKO.deny(st, tinfo(), NOW, "place_pill", 120, 128) == true)
end

-- ── 10b. log edge per job + destination ──────────────────────────────────
-- Review 2026-12-07: two refused pool rows of one type on the same tick
-- each log once, not every tick by turns.
print("10b. log edge per destination")
do
  LOG = {}
  local st = tstate({ { 1, 110, 136 } })
  for t = 0, 3 do
    BKO.pool_deny(st, tinfo(), NOW + t, { type = "repair", mx = 120, my = 128 })
    BKO.pool_deny(st, tinfo(), NOW + t, { type = "repair", mx = 121, my = 128 })
  end
  local n = 0
  for _, l in ipairs(LOG) do if l:find("^BUILDER_TRIP_LIMIT") then n = n + 1 end end
  if HAS_PRINT2 then
    check("two rows, 4 ticks: 2 lines", n == 2, n)
    check("row (120,128) logged", logged("job=pool:repair dest=%(120,128%)") ~= nil)
    check("row (121,128) logged", logged("job=pool:repair dest=%(121,128%)") ~= nil)
  end
  -- Keep-out lines too (enemy within the radius of both rows).
  LOG = {}
  local sk = tstate({ { 1, 120, 131 } })
  for t = 10, 13 do
    BKO.pool_deny(sk, tinfo(), NOW + t, { type = "farm", mx = 120, my = 128 })
    BKO.pool_deny(sk, tinfo(), NOW + t, { type = "farm", mx = 121, my = 128 })
  end
  local k = 0
  for _, l in ipairs(LOG) do if l:find("^BUILDER_KEEPOUT") then k = k + 1 end end
  if HAS_PRINT2 then
    check("keep-out: two rows, 4 ticks: 2 lines", k == 2, k)
  end
  -- A gap of 2 ticks logs again.
  LOG = {}
  BKO.pool_deny(sk, tinfo(), NOW + 16, { type = "farm", mx = 120, my = 128 })
  if HAS_PRINT2 then
    check("after a gap: logs again", logged("^BUILDER_KEEPOUT") ~= nil)
  end
end

-- ── 11. ok lines, keep-out first ─────────────────────────────────────────
print("11. ok lines and the keep-out")
do
  LOG = {}
  local st = tstate({ { 1, 101, 143 } })
  BRAIN_DEBUG_MODE = nil
  BKO.deny(st, tinfo(), NOW, "farm", 105, 128)
  check("no ok line without debug", logged("BUILDER_TRIP_LIMIT") == nil, LOG[1])
  BRAIN_DEBUG_MODE = true
  BKO.deny(st, tinfo(), NOW, "farm", 105, 128)
  if HAS_PRINT2 then
    check("ok line in debug", logged("^BUILDER_TRIP_LIMIT .*job=farm dest=%(105,128%) .*%-> ok$") ~= nil, LOG[1])
  end
  BRAIN_DEBUG_MODE = nil
  -- No enemy, debug on: no ok line.
  LOG = {}
  BRAIN_DEBUG_MODE = true
  BKO.deny(tstate({}), tinfo(), NOW, "farm", 105, 128)
  check("no ok line with no enemy", #LOG == 0, LOG[1])
  BRAIN_DEBUG_MODE = nil
  -- An enemy inside the keep-out radius: BUILDER_KEEPOUT, not a trip line.
  LOG = {}
  local sk = tstate({ { 1, 110, 131 } })
  check("keep-out denies", BKO.deny(sk, tinfo(), NOW, "farm", 120, 128) == true)
  if HAS_PRINT2 then
    check("keep-out line, no trip line",
          logged("^BUILDER_KEEPOUT") ~= nil and logged("BUILDER_TRIP_LIMIT") == nil, LOG[1])
  end
end

-- ── 12. BUILDER_TRIP_ALL_ENEMIES (Andrew, 2026-12-08) ────────────────────
-- Walk (100.5,128.5) -> (104.5,128.5), L 4. p1 at (101.5,136.5): d 8, two
-- covering pills -> d_eff 14, L_max 4.85. p2 at (103.5,119.5): d 9, no
-- cover (the pills are on the far side) -> L_max max(2, 0.67*2 + 0.16) = 2.
print("12. all enemies: the strictest L_max")
do
  check("ALL_ENEMIES default true", C.BUILDER_TRIP_ALL_ENEMIES == true)
  check("PRESETS.keel ALL_ENEMIES off", C.PRESETS.keel.BUILDER_TRIP_ALL_ENEMIES == false)
  check("PRESETS.mast ALL_ENEMIES off", C.PRESETS.mast.BUILDER_TRIP_ALL_ENEMIES == false)
  local have = false
  for _, nm in ipairs(require("pool_render").C_NAMES) do
    if nm == "BUILDER_TRIP_ALL_ENEMIES" then have = true end
  end
  check("pool_render C_NAMES has BUILDER_TRIP_ALL_ENEMIES", have)
  local PILLS = { { 1, 3 }, { 0, 2 } }
  local function two() return tstate({ { 1, 101, 136 }, { 2, 103, 119 } }, PILLS, 101, 128) end
  LOG = {}
  local r = BKO.trip(two(), tinfo(), 104, 128)
  check("on: strictest is p2", r and r.e.pn == 2, r and r.e.pn)
  check("on: d_min 9, n 0, d_eff 9, L_max 2",
        r and near(r.d_min, 9) and r.n == 0 and near(r.d_eff, 9) and near(r.L_max, 2),
        r and r.L_max)
  check("on: 4-tile walk refused", BKO.deny(two(), tinfo(), NOW, "farm", 104, 128) == true)
  if HAS_PRINT2 then
    check("on: log names p2",
          logged("^BUILDER_TRIP_LIMIT") ==
          "BUILDER_TRIP_LIMIT t=5000 job=farm dest=(104,128) L=4.0 d_min=9.0 n=0 d_eff=9.0 L_max=2.0 enemy=p2 -> refuse",
          logged("^BUILDER_TRIP_LIMIT"))
  end
  C.BUILDER_TRIP_ALL_ENEMIES = false
  LOG = {}
  local r0 = BKO.trip(two(), tinfo(), 104, 128)
  check("off: nearest p1 counts (d 8, n 2, L_max 4.85)",
        r0 and r0.e.pn == 1 and near(r0.d_min, 8) and r0.n == 2 and near(r0.L_max, 4.85),
        r0 and r0.e.pn)
  check("off: 4-tile walk allowed", BKO.deny(two(), tinfo(), NOW, "farm", 104, 128) == false)
  check("off: no log", logged("BUILDER_TRIP_LIMIT") == nil, LOG[1])
  -- One enemy: the same answer either way.
  local function one() return tstate({ { 1, 101, 136 } }, PILLS, 101, 128) end
  local a = BKO.trip(one(), tinfo(), 104, 128)
  C.BUILDER_TRIP_ALL_ENEMIES = true
  local b = BKO.trip(one(), tinfo(), 104, 128)
  check("single enemy: on == off",
        a and b and a.e.pn == b.e.pn and a.refuse == b.refuse and a.n == b.n
        and near(a.d_min, b.d_min) and near(a.d_eff, b.d_eff) and near(a.L_max, b.L_max),
        b and b.L_max)
end

-- ── 13. repair bonus ─────────────────────────────────────────────────────
-- Walk (100.5,128.5) -> (104.5,128.5), L 4. p1 at (102.5,136.5): d_min 8,
-- no cover -> L_max max(2, 0.67*1 + 0.16) = 2. A repair (pool topup) gets
-- 2 + 3 = 5 >= 4: allowed. The same walk as farm or rebuild: refused.
print("13. repair bonus")
do
  check("REPAIR_BONUS 3", C.BUILDER_TRIP_REPAIR_BONUS_TILES == 3)
  local have = false
  for _, nm in ipairs(require("pool_render").C_NAMES) do
    if nm == "BUILDER_TRIP_REPAIR_BONUS_TILES" then have = true end
  end
  check("pool_render C_NAMES has BUILDER_TRIP_REPAIR_BONUS_TILES", have)
  local function st() return tstate({ { 1, 102, 136 } }) end
  check("job_bonus topup 3, rebuild/farm/place 0",
        BKO.job_bonus("pool:topup") == 3 and BKO.job_bonus("pool:rebuild") == 0
        and BKO.job_bonus("pool:farm") == 0 and BKO.job_bonus("place_pill") == 0)
  LOG = {}
  local rr = { type = "topup", mx = 104, my = 128 }
  check("repair 4-tile walk allowed (L_max 2 -> 5)",
        BKO.pool_deny(st(), tinfo(), NOW, rr) == false and rr.reject == nil, rr.reject)
  local th = BKO.trip(st(), tinfo(), 104, 128, BKO.job_bonus("pool:topup"))
  check("repair L_max 5, bonus 3", th and near(th.L_max, 5) and th.bonus == 3 and th.refuse == false,
        th and th.L_max)
  local rf = { type = "farm", mx = 104, my = 128 }
  check("farm same walk refused", BKO.pool_deny(st(), tinfo(), NOW, rf) == true, rf.reject)
  check("farm reject has no bonus", rf.reject == "trip_limit(p1 L=4.0 L_max=2.0 d_min=8.0 n=0)", rf.reject)
  local rb = { type = "rebuild", mx = 104, my = 128 }
  check("rebuild same walk refused", BKO.pool_deny(st(), tinfo(), NOW, rb) == true, rb.reject)
  -- A longer repair walk is refused, and the line shows bonus=3.
  LOG = {}
  local r6 = { type = "topup", mx = 106, my = 128 }
  check("repair 6-tile walk refused (L_max 5)", BKO.pool_deny(st(), tinfo(), NOW, r6) == true, r6.reject)
  check("repair reject shows bonus", r6.reject and r6.reject:find("L_max=5.0 .*bonus=3%)$") ~= nil, r6.reject)
  if HAS_PRINT2 then
    check("log line shows bonus=3",
          logged("^BUILDER_TRIP_LIMIT t=5000 job=pool:topup dest=%(106,128%) .*L_max=5.0 bonus=3 enemy=p1 %-> refuse$") ~= nil,
          logged("BUILDER_TRIP_LIMIT"))
  end
  -- No limit (d_eff >= 23) stays no limit.
  local far = BKO.trip(tstate({ { 1, 102, 160 } }), tinfo(), 104, 128, 3)
  check("unlimited stays unlimited", far and far.L_max == math.huge and far.refuse == false, far and far.L_max)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
