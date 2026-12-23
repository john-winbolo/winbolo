-- =========================================================================
-- test_pill_war_by_need.lua -- standalone unit tests (2026-12-06) for
-- C.PILL_WAR_BY_NEED (goals.lua detect_pill_war_zone). Case: debug session
-- 20261205_233341_1_shakedown_chew bot0 t=12800: the first pair in table
-- order, #3/#14, gave the war zone (120,140). Our #13 (131,132) stood next to
-- enemy #15 (130,133) with no friendly pill within PILL_FIRE_RANGE. With the
-- knob on, the pair whose friendly pill has the fewest friendly pills in
-- range wins: #13/#15, midpoint floor(130.5+0.5), floor(132.5+0.5) = (131,133).
-- 2026-12-06: C.PILL_WAR_NEAR_TANK (tank to midpoint distance after
-- support), sections 6-7.
--
-- Run from this directory:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_pill_war_by_need.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local logs = {}
local function cap(s) logs[#logs + 1] = s end
package.loaded["print2"] = cap
_G.print2 = cap

local C = require("constants")
local G = require("goals")
-- Sections 1-7 were written for the old support radius (PILL_FIRE_RANGE 8);
-- section 8 tests C.PILL_WAR_SUPPORT_RADIUS = 4 (Andrew 2026-12-06).
local SR_DEFAULT = C.PILL_WAR_SUPPORT_RADIUS
C.PILL_WAR_SUPPORT_RADIUS = 8
-- The sections below were written for Manhattan pair distances: pin
-- C.RANGE_EUCLID off. The section after 1 re-runs it with the knob on.
local RANGE_EUCLID_DEFAULT = C.RANGE_EUCLID
C.RANGE_EUCLID = false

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

local function pill(owner, x, y, hp, hit)
  return { owner = owner, mx = x, my = y, health = hp or 15,
           in_tank = false, last_hit_tick = hit or 0 }
end

local NOW = 12800
-- The t=12800 world (KWDIAG line). Pills 0,1,7,8 neutral, never seen shot.
-- The neutral places are not in the KWDIAG line; they sit far away so they
-- cannot pair under either PILL_WAR_REAL rule.
local function world_t12800()
  local p = {}
  p[0]  = pill("neutral", 20, 20)
  p[1]  = pill("neutral", 20, 40)
  p[2]  = pill("hostile", 142, 122)
  p[3]  = pill("friendly", 119, 144)
  p[6]  = pill("hostile", 134, 124)
  p[7]  = pill("neutral", 40, 20)
  p[8]  = pill("neutral", 40, 40)
  p[10] = pill("friendly", 123, 139)
  p[11] = pill("friendly", 143, 130)
  p[12] = pill("friendly", 122, 143)
  p[13] = pill("friendly", 131, 132)
  p[14] = pill("hostile", 121, 135)
  p[15] = pill("hostile", 130, 133)
  return { tick = NOW, pills = p }
end

local function idx(w, p)
  for k, v in pairs(w.pills) do if v == p then return k end end
end

local function run(w, tx, ty)
  local x, y, fp, hp = G._detect_pill_war_zone(w, tx, ty)
  local s = x and string.format("(%d,%d) #%s/#%s", x, y, idx(w, fp), idx(w, hp)) or "nil"
  return x, y, idx(w, fp), idx(w, hp), s
end

print("0. knobs")
check("PILL_WAR_BY_NEED default true", C.PILL_WAR_BY_NEED == true, C.PILL_WAR_BY_NEED)
check("PRESETS.keel PILL_WAR_BY_NEED = false", C.PRESETS.keel.PILL_WAR_BY_NEED == false, C.PRESETS.keel.PILL_WAR_BY_NEED)
check("PRESETS.mast PILL_WAR_BY_NEED = false", C.PRESETS.mast.PILL_WAR_BY_NEED == false, C.PRESETS.mast.PILL_WAR_BY_NEED)
do
  local found = false
  for _, n in ipairs(require("pool_render").C_NAMES) do
    if n == "PILL_WAR_BY_NEED" then found = true end
  end
  check("C_NAMES has PILL_WAR_BY_NEED", found)
end
check("PILL_WAR_NEAR_TANK default true", C.PILL_WAR_NEAR_TANK == true, C.PILL_WAR_NEAR_TANK)
check("PRESETS.keel PILL_WAR_NEAR_TANK = false", C.PRESETS.keel.PILL_WAR_NEAR_TANK == false, C.PRESETS.keel.PILL_WAR_NEAR_TANK)
check("PRESETS.mast PILL_WAR_NEAR_TANK = false", C.PRESETS.mast.PILL_WAR_NEAR_TANK == false, C.PRESETS.mast.PILL_WAR_NEAR_TANK)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has PILL_WAR_NEAR_TANK", seen.PILL_WAR_NEAR_TANK)
end

print("1. t=12800, knob on")
C.PILL_WAR_BY_NEED = true
C.PILL_WAR_REAL = true
do
  local w = world_t12800()
  logs = {}
  local x, y, f, h, s = run(w)
  check("pair #13/#15, mid (131,133)", f == 13 and h == 15 and x == 131 and y == 133, s)
  if HAS_PRINT2 then
    check("one PILL_WAR_PICK log", #logs == 1 and logs[1]:find("PILL_WAR_PICK t=12800 pair=#13/15 mid=(131,133) support=0 dist=2 tank_dist=- was=#-", 1, true) ~= nil, logs[1])
  end
  run(w)
  if HAS_PRINT2 then
    check("same pick again: no new log", #logs == 1, #logs)
  end
  -- #13 dies: #11 (support 0) pairs #2 (dist 9) over #6 (15) and #15 (16)
  w.pills[13].health = 0
  local _, _, f2, h2, s2 = run(w)
  check("#13 dead: #11/#2", f2 == 11 and h2 == 2, s2)
  if HAS_PRINT2 then
    check("change logged with was=#13/15", #logs == 2 and logs[2]:find("pair=#11/2", 1, true) and logs[2]:find("was=#13/15", 1, true), logs[2])
  end
end

print("1b. t=12800, knob on, C.RANGE_EUCLID on (straight line)")
do
  C.RANGE_EUCLID = true
  local w = world_t12800()
  logs = {}
  local x, y, f, h, s = run(w)
  check("on: same pair #13/#15, mid (131,133)", f == 13 and h == 15 and x == 131 and y == 133, s)
  -- The pair is one diagonal step apart: 1.41, logged with %d as 1.
  if HAS_PRINT2 then
    check("on: PILL_WAR_PICK log says dist=1", #logs == 1 and logs[1]:find("pair=#13/15 mid=(131,133) support=0 dist=1 ", 1, true) ~= nil, logs[1])
  end
  C.RANGE_EUCLID = false
end

print("2. t=12800, knob off (old first-pair rule)")
C.PILL_WAR_BY_NEED = false
do
  local w = world_t12800()
  -- pairs() order is the old rule. Find the first qualifying pair the same
  -- way, so the test does not hard-code LuaJIT's table walk.
  local ef, eh
  for fi, fp in pairs(w.pills) do
    if fp.owner == "friendly" and fp.health > 0 and not ef then
      for hi, hp in pairs(w.pills) do
        if hp.owner == "hostile" and hp.health > 0
           and math.abs(fp.mx - hp.mx) + math.abs(fp.my - hp.my) <= C.PILL_FIRE_RANGE * 2 then
          ef, eh = fi, hi; break
        end
      end
    end
  end
  logs = {}
  local _, _, f, h, s = run(w)
  check("knob off: first pair in pairs() order (#" .. tostring(ef) .. "/#" .. tostring(eh) .. ")", f == ef and h == eh, s)
  check("knob off: no log", #logs == 0, #logs)
  check("knob off: no pick stored", w._pwz_pick == nil, w._pwz_pick)
end
C.PILL_WAR_BY_NEED = true

print("3. tie on support -> smaller pair distance")
do
  local p = {}
  p[1] = pill("friendly", 100, 100)
  p[2] = pill("hostile", 110, 100)   -- dist 10 from #1
  p[3] = pill("friendly", 150, 100)
  p[4] = pill("hostile", 153, 100)   -- dist 3 from #3
  local w = { tick = 1, pills = p }
  local x, y, f, h, s = run(w)
  check("both support 0: #3/#4 (dist 3), mid (152,100)", f == 3 and h == 4 and x == 152 and y == 100, s)
  -- support beats distance: give #3 a friend in range
  p[5] = pill("friendly", 150, 106)  -- 6 tiles from #3
  local _, _, f2, h2, s2 = run(w)
  check("#3 supported (1): #1/#2 wins", f2 == 1 and h2 == 2, s2)
  -- a dead friend does not count as support
  p[5].health = 0
  local _, _, f3, _, s3 = run(w)
  check("dead friend ignored: #3 again", f3 == 3, s3)
  -- straight line: (6,6) = 8.49 > 8 is out of range
  p[5] = pill("friendly", 156, 106)
  local _, _, f4, _, s4 = run(w)
  check("friend at (6,6) out of range: #3 again", f4 == 3, s4)
end

print("4. full tie -> lower friendly id, then lower hostile id")
do
  local p = {}
  p[9] = pill("friendly", 100, 100)
  p[8] = pill("hostile", 104, 100)
  p[4] = pill("friendly", 150, 100)
  p[7] = pill("hostile", 154, 100)
  p[6] = pill("hostile", 146, 100)
  local w = { tick = 1, pills = p }
  local _, _, f, h, s = run(w)
  check("friendly #4 over #9, hostile #6 over #7", f == 4 and h == 6, s)
  -- reversed insertion order gives the same answer
  local q = {}
  for _, k in ipairs({ 6, 7, 4, 8, 9 }) do q[k] = p[k] end
  local _, _, f2, h2, s2 = run({ tick = 1, pills = q })
  check("other insert order: same #4/#6", f2 == 4 and h2 == 6, s2)
end

print("5. PILL_WAR_REAL neutral rule still applies")
do
  local function wn(hit)
    local p = {}
    p[1] = pill("friendly", 100, 100)
    p[2] = pill("neutral", 103, 100, 15, hit)
    p[3] = pill("friendly", 150, 100)
    p[4] = pill("friendly", 152, 100)   -- #3 has support 1
    p[5] = pill("hostile", 160, 100)
    return { tick = 20000, pills = p }
  end
  C.PILL_WAR_REAL = true
  local _, _, f, h, s = run(wn(0))
  check("neutral never shot: only #3/#5 or #4/#5", (f == 3 or f == 4) and h == 5, s)
  local _, _, f2, h2, s2 = run(wn(19000))
  check("neutral shot 1000 ago: #1/#2 (support 0)", f2 == 1 and h2 == 2, s2)
  local _, _, f3, h3, s3 = run(wn(20000 - 9001))
  check("neutral shot 9001 ago: not #2", h3 == 5, s3)
  C.PILL_WAR_REAL = false
  local _, _, f4, h4, s4 = run(wn(0))
  check("PILL_WAR_REAL off: neutral counts, #1/#2", f4 == 1 and h4 == 2, s4)
  C.PILL_WAR_REAL = true
  local w = { tick = 1, pills = { [1] = pill("friendly", 1, 1), [2] = pill("hostile", 100, 100) } }
  w._pwz_pick = "1/2"
  local x = run(w)
  check("no pair: nil, stored pick cleared", x == nil and w._pwz_pick == nil, x)
end

print("6. PILL_WAR_NEAR_TANK: equal support, near pair beats a closer pair")
do
  local p = {}
  p[1] = pill("friendly", 20, 100)
  p[2] = pill("hostile", 22, 100)    -- far pair, dist 2, mid (21,100)
  p[3] = pill("friendly", 150, 100)
  p[4] = pill("hostile", 160, 100)   -- near pair, dist 10, mid (155,100)
  local w = { tick = 1, pills = p }
  C.PILL_WAR_NEAR_TANK = true
  logs = {}
  local _, _, f, h, s = run(w, 150, 110)
  check("knob on: near pair #3/#4", f == 3 and h == 4, s)
  if HAS_PRINT2 then
    check("log has tank_dist=11.2", logs[1] and logs[1]:find("tank_dist=11.2 ", 1, true) ~= nil, logs[1])
  end
  local _, _, f2, h2, s2 = run(w)
  check("knob on, no tank: old order, #1/#2", f2 == 1 and h2 == 2, s2)
  C.PILL_WAR_NEAR_TANK = false
  local _, _, f3, h3, s3 = run(w, 150, 110)
  check("knob off: closer pair #1/#2", f3 == 1 and h3 == 2, s3)
  C.PILL_WAR_NEAR_TANK = true
  -- support still comes first
  p[5] = pill("friendly", 156, 100)
  local _, _, f4, _, s4 = run(w, 150, 110)
  check("near pair supported: far #1/#2", f4 == 1, s4)
end

print("7. game case: tank (134,116)")
do
  -- #0 (111,126) / neutral #1 (111,127) d=1; #5 (135,113) / hostile #8
  -- (125,110) d=13; #10 (130,112) / #8 d=7. Support (Euclidean <= 8): #5 and
  -- #10 support each other ((5,1): 26 <= 64), #0 has none. Support comes
  -- first, so #0/#1 wins with the knob on or off.
  local function wg()
    local p = {}
    p[0]  = pill("friendly", 111, 126)
    p[1]  = pill("neutral", 111, 127)
    p[5]  = pill("friendly", 135, 113)
    p[8]  = pill("hostile", 125, 110)
    p[10] = pill("friendly", 130, 112)
    return { tick = 1, pills = p }
  end
  C.PILL_WAR_REAL = false   -- the neutral #1 counts
  C.PILL_WAR_NEAR_TANK = true
  local _, _, f, h, s = run(wg(), 134, 116)
  check("knob on: #0/#1 (support 0 beats support 1)", f == 0 and h == 1, s)
  -- With #10 gone, #5 has support 0 too: the near pair #5/#8, mid (130,112)
  -- (tank dist sqrt 32), beats #0/#1 (mid (111,127), sqrt 650).
  local w = wg(); w.pills[10] = nil
  local x, y, f2, h2, s2 = run(w, 134, 116)
  check("#10 gone, knob on: #5/#8 mid (130,112)", f2 == 5 and h2 == 8 and x == 130 and y == 112, s2)
  C.PILL_WAR_NEAR_TANK = false
  w = wg(); w.pills[10] = nil
  local _, _, f3, h3, s3 = run(w, 134, 116)
  check("#10 gone, knob off: #0/#1 (dist 1)", f3 == 0 and h3 == 1, s3)
  C.PILL_WAR_NEAR_TANK = true
  C.PILL_WAR_REAL = true
end

print("8. PILL_WAR_SUPPORT_RADIUS: support within 4 (Euclidean)")
do
  check("default 4", SR_DEFAULT == 4, SR_DEFAULT)
  check("PRESETS.mast 8", C.PRESETS.mast.PILL_WAR_SUPPORT_RADIUS == 8)
  check("PRESETS.keel 8", C.PRESETS.keel.PILL_WAR_SUPPORT_RADIUS == 8)
  local names = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do names[n] = true end
  check("C_NAMES lists it", names.PILL_WAR_SUPPORT_RADIUS == true)
  C.PILL_WAR_SUPPORT_RADIUS = 4
  local p = {}
  p[1] = pill("friendly", 100, 100)
  p[2] = pill("hostile", 110, 100)   -- dist 10 from #1
  p[3] = pill("friendly", 150, 100)
  p[4] = pill("hostile", 153, 100)   -- dist 3 from #3
  p[5] = pill("friendly", 150, 106)  -- 6 from #3: support at 8, not at 4
  local w = { tick = 1, pills = p }
  local _, _, f, h, s = run(w)
  check("friend at 6: no support at r 4, #3/#4 wins", f == 3 and h == 4, s)
  p[5] = pill("friendly", 150, 104)  -- exactly 4: counts
  local _, _, f2, h2, s2 = run(w)
  check("friend at 4: support 1, #1/#2 wins", f2 == 1 and h2 == 2, s2)
  p[5] = pill("friendly", 153, 103)  -- (3,3) = 4.24 > 4: out
  local _, _, f3, _, s3 = run(w)
  check("friend at (3,3) = 4.24: out, #3 again", f3 == 3, s3)
  C.PILL_WAR_SUPPORT_RADIUS = nil    -- nil = PILL_FIRE_RANGE (8)
  p[5] = pill("friendly", 150, 106)
  local _, _, f4, _, s4 = run(w)
  check("nil radius = 8: friend at 6 supports, #1 wins", f4 == 1, s4)
  C.PILL_WAR_SUPPORT_RADIUS = SR_DEFAULT
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
