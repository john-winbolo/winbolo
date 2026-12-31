-- =========================================================================
-- test_builder_trip_race_memory.lua -- standalone unit tests (Andrew,
-- 2026-12-13) for C.BUILDER_TRIP_RACE_MEMORY (builder_keepout.lua:
-- M.remember, race_list, M.trip, M.trip_log, M.pool_deny).
--   0. knobs: on by default, 100 ticks, off in KEEL and MAST; C_NAMES.
--   1. a tank seen at t, gone at t+50: the race still counts it, at its
--      last-seen square (mem = true, seen_t = t).
--   2. gone at t+100: still counts; gone at t+101: no limit (nil).
--   3. a tank in view uses its current square, one entry (no double count).
--   4. one tank in view + one remembered: both, in view first.
--   5. perception's M.remember alone feeds the memory (no race call at t).
--   6. the log line and the pool reject name the remembered tank.
--   7. knob off: a tank gone from view gives no limit (old behaviour).
--
-- race.eval (the race itself) is stubbed: these tests check the enemy list
-- the race is given, not the race (test_builder_trip_race.lua does that).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_builder_trip_race_memory.lua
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
_G.OBJECT_TANK = _G.OBJECT_TANK or 0
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1

local C   = require("constants")
C.DOSSIER_MOMENTUM = 0   -- an enemy with no record = the plain rule here
local BKO = require("builder_keepout")
local R   = BKO._race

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
local function find_log(pat)
  for _, s in ipairs(LOG) do if s:find(pat) then return s end end
  return nil
end

-- The race stub: keep the list it was given; the last entry is the worst
-- enemy, refused.
local LAST_LIST
R.eval = function(state, world, info, list, mx, my)
  LAST_LIST = list
  return { danger = 1, nd = 1, nt = 1, e = list[#list], refuse = true, push = 0, shells = 0 }
end

-- We are p0 at (100, 128). Target (110, 128).
local TMX, TMY, DX, DY = 100, 128, 110, 128
local function tinfo()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           player_number = 0, allies = 0x1, player_bots = 0xF, objects = {},
           rules = { lgm_build_ticks = 20 } }
end
-- enemies { {pn, mx, my}, ... } in view at tick t.
local function see(st, t, enemies)
  local et = {}
  for i, e in ipairs(enemies or {}) do
    et[i] = { id = e[1], mx = e[2], my = e[3], wx = e[2] * 256 + 128, wy = e[3] * 256 + 128 }
  end
  st.tick = t
  st.perc = { enemy_tanks = et }
  return st
end
local function new_state() return { world = { pills = {} }, builder = { mode = "farm" } } end
local function trip(st)
  LAST_LIST = nil
  return BKO.trip(st, tinfo(), DX, DY)
end

C.BUILDER_ENEMY_TANK_KEEPOUT = true
C.BUILDER_TRIP_LIMIT = true
C.BUILDER_TRIP_RACE = true
-- The race is stubbed (no map): no nav projection (it walks the map;
-- test_builder_trip_race.lua section 18).
C.TRIP_RACE_PROJECT_NAV = false
local T0 = 5000

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("BUILDER_TRIP_RACE_MEMORY default true", C.BUILDER_TRIP_RACE_MEMORY == true)
check("BUILDER_TRIP_RACE_MEMORY_TICKS = 100", C.BUILDER_TRIP_RACE_MEMORY_TICKS == 100,
      C.BUILDER_TRIP_RACE_MEMORY_TICKS)
check("PRESETS.keel off", C.PRESETS.keel.BUILDER_TRIP_RACE_MEMORY == false)
check("PRESETS.mast off", C.PRESETS.mast.BUILDER_TRIP_RACE_MEMORY == false)
do
  local have = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do have[n] = true end
  check("pool_render C_NAMES has both names",
        have.BUILDER_TRIP_RACE_MEMORY and have.BUILDER_TRIP_RACE_MEMORY_TICKS)
end

-- ── 1. seen at t, gone at t+50 ───────────────────────────────────────────
print("1. seen at t, gone at t+50")
do
  local st = new_state()
  local th = trip(see(st, T0, { { 2, 105, 130 } }))
  check("t: limited", th ~= nil and th.race)
  check("t: one in-view entry", LAST_LIST and #LAST_LIST == 1 and not LAST_LIST[1].mem)
  th = trip(see(st, T0 + 50, {}))
  check("t+50: still limited", th ~= nil and th.race and th.refuse)
  local e = LAST_LIST and LAST_LIST[1]
  check("t+50: one entry", LAST_LIST and #LAST_LIST == 1, LAST_LIST and #LAST_LIST)
  check("t+50: remembered p2", e and e.mem == true and e.pn == 2)
  check("t+50: at the last-seen square", e and e.mx == 105 and e.my == 130)
  check("t+50: world position kept", e and e.wx == 105.5 and e.wy == 130.5)
  check("t+50: seen_t = t", e and e.seen_t == T0, e and e.seen_t)
  check("t+50: radius and kind", e and e.r == (C.BUILDER_ENEMY_BOT_KEEPOUT_TILES or 6) and e.kind == "bot")
end

-- ── 2. the window edge ───────────────────────────────────────────────────
print("2. the window edge")
do
  local st = new_state()
  trip(see(st, T0, { { 2, 105, 130 } }))
  check("t+100: still limited", trip(see(st, T0 + 100, {})) ~= nil)
  check("t+101: no limit", trip(see(st, T0 + 101, {})) == nil)
  check("t+101: entry dropped", st._btr_seen and st._btr_seen[2] == nil)
  local st2 = new_state()
  trip(see(st2, T0, { { 2, 105, 130 } }))
  check("t+101 (no call between): no limit", trip(see(st2, T0 + 101, {})) == nil)
end

-- ── 3. in view = current square, no double count ─────────────────────────
print("3. in view uses the current square")
do
  local st = new_state()
  trip(see(st, T0, { { 2, 105, 130 } }))
  local th = trip(see(st, T0 + 30, { { 2, 108, 126 } }))
  check("limited", th ~= nil)
  check("one entry", LAST_LIST and #LAST_LIST == 1, LAST_LIST and #LAST_LIST)
  local e = LAST_LIST and LAST_LIST[1]
  check("current square (108,126)", e and e.mx == 108 and e.my == 126)
  check("not from memory", e and not e.mem)
  check("memory moved to the new square and tick",
        st._btr_seen[2].mx == 108 and st._btr_seen[2].tick == T0 + 30)
  -- Gone again: remembered at the NEW square, window from T0 + 30.
  trip(see(st, T0 + 120, {}))
  e = LAST_LIST and LAST_LIST[1]
  check("t+120: remembered at (108,126)", e and e.mem and e.mx == 108 and e.my == 126)
  check("t+131: no limit", trip(see(st, T0 + 131, {})) == nil)
end

-- ── 4. one in view + one remembered ──────────────────────────────────────
print("4. in view + remembered")
do
  local st = new_state()
  trip(see(st, T0, { { 3, 104, 125 }, { 2, 105, 130 } }))
  trip(see(st, T0 + 20, { { 3, 103, 124 } }))
  check("two entries", LAST_LIST and #LAST_LIST == 2, LAST_LIST and #LAST_LIST)
  local a, b = LAST_LIST[1], LAST_LIST[2]
  check("in view first: p3 at (103,124)", a and a.pn == 3 and not a.mem and a.mx == 103)
  check("then p2 from memory at (105,130)", b and b.pn == 2 and b.mem and b.mx == 105)
  check("the in-view list is not changed", #st._bko_memo.list == 1)
  -- Several remembered: sorted by player number.
  local st2 = new_state()
  trip(see(st2, T0, { { 5, 104, 125 }, { 1, 105, 130 }, { 3, 106, 131 } }))
  trip(see(st2, T0 + 10, {}))
  check("remembered sorted 1,3,5", LAST_LIST and LAST_LIST[1].pn == 1
        and LAST_LIST[2].pn == 3 and LAST_LIST[3].pn == 5)
end

-- ── 5. perception feeds the memory ───────────────────────────────────────
print("5. M.remember (perception)")
do
  local st = new_state()
  see(st, T0, { { 2, 105, 130 } })
  BKO.remember(st, T0, st.perc.enemy_tanks)        -- no race at t
  local th = trip(see(st, T0 + 40, {}))
  check("t+40: limited", th ~= nil)
  local e = LAST_LIST and LAST_LIST[1]
  check("t+40: p2 from memory, seen_t = t", e and e.mem and e.pn == 2 and e.seen_t == T0)
  check("a tank with no number is not kept", (function()
    local s2 = new_state()
    BKO.remember(s2, T0, { { mx = 105, my = 130 } })
    return next(s2._btr_seen) == nil
  end)())
  BKO.remember(st, T0 + 200, {})
  check("an old entry is pruned", st._btr_seen[2] == nil)
end

-- ── 6. log line and pool reject ──────────────────────────────────────────
print("6. log and pool reject")
do
  local st = new_state()
  trip(see(st, T0, { { 2, 105, 130 } }))
  see(st, T0 + 50, {})
  LOG = {}
  local no = BKO.deny(st, tinfo(), T0 + 50, "place_pill", DX, DY)
  check("deny: refused", no == true)
  local l = find_log("^BUILDER_TRIP_RACE ")
  if HAS_PRINT2 then
    check("BUILDER_TRIP_RACE line", l ~= nil, l)
    check("line has t, enemy and memory", l and l:find("t=5050", 1, true)
          and l:find("enemy=p2 mem_seen_t=5000 mem_at=(105,130)", 1, true), l)
  end
  local row = { type = "topup", mx = DX, my = DY }
  BKO.pool_deny(st, tinfo(), T0 + 50, row)
  check("pool reject names the memory", row.reject and row.reject:find("trip_race(p2 mem@t=5000 ", 1, true),
        row.reject)
  -- In view: no memory fields.
  local st2 = new_state()
  see(st2, T0, { { 2, 120, 140 } })         -- outside the keep-out
  LOG = {}
  BKO.deny(st2, tinfo(), T0, "place_pill", DX, DY)
  l = find_log("^BUILDER_TRIP_RACE ")
  if HAS_PRINT2 then
    check("in view: no mem fields", l and not l:find("mem_", 1, true), l)
  end
end

-- ── 7. knob off ──────────────────────────────────────────────────────────
print("7. knob off")
do
  C.BUILDER_TRIP_RACE_MEMORY = false
  local st = new_state()
  local th = trip(see(st, T0, { { 2, 105, 130 } }))
  check("t: limited (in view)", th ~= nil)
  check("t+50: no limit", trip(see(st, T0 + 50, {})) == nil)
  check("no memory kept", st._btr_seen == nil)
  C.BUILDER_TRIP_RACE_MEMORY = true
end

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
