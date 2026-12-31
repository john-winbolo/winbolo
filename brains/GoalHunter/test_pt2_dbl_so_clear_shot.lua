-- =========================================================================
-- test_pt2_dbl_so_clear_shot.lua — standalone unit tests (2026-12-20) for
-- PT2_DBL_STANDOFF_CLEAR_SHOT (pt2_dbl.so_check, pt2_dbl.plan_aim,
-- attack.standoff_clear_shot with an aim point, attack.ban_pill_angle).
--
-- The case: hvm23 r01_g05_chew, HELM p0, brain t 23511 (engine ~47022).
--   PT2_DRIVE A=(141,125) goal_target=(141,126) so=(146.06,131.33)
--   deg=142.0 aim=6 kills=2 (chain 5-4).
--   Pill 6 (141,125) = A, the pill the tank shoots. Pill 5 (141,126) = the
--   chain partner. Enemy base #1 (143,126), owned by MAST.
-- From the exact float point aim 6 (the top midpoint) went between pill 5
-- and base #1. From the centre of the standoff square (146,131) aim 6 falls
-- short, aims 3 and 7 land on base #1, the rest land on pill 5. From
-- (147,132), where the tank sat, aim 6 lands on base #1.
--
-- Cases:
--   0. knob: default true, PRESETS.keel and PRESETS.mast false
--   1. plan_aim: aim 6 of the 9-aim table is (128, 24)
--   2. standoff_clear_shot from (146,131): every aim but 5 is blocked
--      (pill 5, base #1 or short); the centre aim lands on pill 5
--   3. so_check from (146,131), aim 6: blocked, one PT2_DBL_SO_BLOCKED line
--   4. so_check from the tank's square (147,132), aim 6: by=base at (143,126)
--   5. clear case: pill 5 from (146,131), centre aim: clear, no log
--   6. knob off: true, no log
--   7. pt2_dbl fill_entry: the safe chain is made unsafe (no discount)
--   8. ban_pill_angle(deg 142): buckets 135, 140, 145 on A; caches dropped
--
-- Dec 21 2026 (Andrew; hvm23 r01_g05_chew, arena refit_dblso_off, p0 HELM,
-- t=57 plan / t=2067 shot): SHIELD_LANE angle=230.402 left=0.1250
-- right=0.1250 need=0.12 -> ok; the tank fired at 231 from (146.09,131.36)
-- and the shell clipped the partner pill (141,126).
--   9. knobs: BLOCKER_MIN_LANE_BRAD 0.14, DBL_TAKE_MIN_LANE_BRAD 0.25,
--      DBL_TAKE_WHOLE_STEP_AIM, PT2_DBL_SO_POS_BAN (r 0.1, 3000 ticks);
--      MAST / KEEL old values
--  10. lane: a 0.125 lane passes at 0.12, fails at 0.25 (and at 0.14)
--  11. whole gun steps: 230.402 -> 230 and 231
--  12. dbl_shot_check / so_check: the shell at 231 hits the partner pill,
--      so the plan fails "step:231:pill"; steps off = the old answer
--  13. position ban: 0.05 away banned, 0.3 away not; lifts when the
--      partner pill dies, changes owner, the base changes owner, or after
--      3000 ticks; knob off = the old angle band
--  14. pt2_dbl fill_entry: a banned point is not safe
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_local/luajit_src/src/luajit.exe test_pt2_dbl_so_clear_shot.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end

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
_G.cpf_dijkstra_lookup_by_kind = function() return 100 end
_G.cpf_influence_at = function() return 0 end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.cpf_dijkstra_trace_path = function() return nil end
_G.cpf_dijkstra_trace_path_by_kind = function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.OBJECT_TANK, _G.OBJECT_SHOT = _G.OBJECT_TANK or 0, _G.OBJECT_SHOT or 1

local C = require("constants")
_G.get_terrain = function() return C.T_GRASS end

local cpf = require("cpathfinder")
cpf.SHOT_TANK = cpf.SHOT_TANK or 0

-- ── Shell flight (Lua port of shells.c spawn / move, tank shell; same as
--    test_attack_base_lane_pill.lua) ──────────────────────────────────────
local SHELL_SPEED, SHELL_LIFE, SHELL_START_ADD, GUNSIGHT_MAX = 32, 8, 5, 14
local function round(v) return v >= 0 and math.floor(v + 0.5) or -math.floor(-v + 0.5) end
local function calc(angle, speed, hp)
  angle = angle - 64; if angle < 0 then angle = angle + 256 end
  local rad = (360 / 256 * angle) / 360 * 2 * math.pi
  local k = hp and 256 or 1
  return round(speed * math.cos(rad) * k), round(speed * math.sin(rad) * k)
end
local function ang_from(ox, oy, tx, ty)
  local a = math.atan2(tx - ox, -(ty - oy)) * 128 / math.pi
  return (a % 256 + 256) % 256
end
local function walk(ox, oy, angle)
  local xa, ya = calc(angle, SHELL_SPEED, false)
  local x, y = ox + SHELL_START_ADD * xa, oy + SHELL_START_ADD * ya
  local ticks = 1 + math.floor(SHELL_LIFE * (GUNSIGHT_MAX / 2)) - SHELL_START_ADD
  local xs, ys = calc(angle, SHELL_SPEED, true)
  local xacc, yacc = 0, 0
  local lmx, lmy = math.floor(ox / 256), math.floor(oy / 256)
  local tiles = { { mx = lmx, my = lmy } }
  local function add(px, py)
    local mx, my = math.floor(px / 256), math.floor(py / 256)
    if mx ~= lmx or my ~= lmy then tiles[#tiles + 1] = { mx = mx, my = my }; lmx, lmy = mx, my end
  end
  add(x, y)
  for _ = 1, ticks do
    xacc, yacc = xacc + xs, yacc + ys
    local xm, ym = math.floor(xacc / 256), math.floor(yacc / 256)
    xacc, yacc = xacc - xm * 256, yacc - ym * 256
    x, y = x + xm, y + ym
    add(x, y)
  end
  return tiles
end
cpf.simulate_shot_angle = function(ox, oy, a) return walk(ox, oy, a) end
cpf.simulate_shot = function(ox, oy, tx, ty) return walk(ox, oy, ang_from(ox, oy, tx, ty)) end
cpf.simulate_shot_with_tanks = cpf.simulate_shot

local AT = require("attack")
local PD = require("pt2_dbl")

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
  for _, l in ipairs(LOG) do if l:find(pat) then return l end end
  return nil
end

-- ── The brain t 23511 world (brain ids are 0-based: #5 = Log Viewer 6) ──
local NOW = 23511
local P6 = { id = 5, mx = 141, my = 125, health = 15, owner = "neutral", in_tank = false }  -- A
local P5 = { id = 4, mx = 141, my = 126, health = 13, owner = "neutral", in_tank = false }  -- partner
local B1 = { mx = 143, my = 126, owner = "hostile", health = 90 }                            -- MAST base
local function mkworld()
  local w = { pills = { [4] = P5, [5] = P6 }, pill_at = {}, base_at = {}, bases = { B1 } }
  for id, p in pairs(w.pills) do w.pill_at[p.my * 256 + p.mx] = { { id = id } } end
  w.base_at[B1.my * 256 + B1.mx] = { base = B1 }
  return w
end
local W = mkworld()
local INP = { aim_points = 9, A = P5, ids = { [P5] = 4, [P6] = 5 } }

print("0. knob")
check("PT2_DBL_STANDOFF_CLEAR_SHOT default true", C.PT2_DBL_STANDOFF_CLEAR_SHOT == true)
check("PRESETS.keel = false", C.PRESETS.keel.PT2_DBL_STANDOFF_CLEAR_SHOT == false)
check("PRESETS.mast = false", C.PRESETS.mast.PT2_DBL_STANDOFF_CLEAR_SHOT == false)

print("1. plan_aim")
local a6 = PD.plan_aim(INP, 6)
check("aim 6 = (128, 24)", a6 and a6[1] == 128 and a6[2] == 24, a6 and (a6[1] .. "," .. a6[2]))
check("no aim index -> nil", PD.plan_aim(INP, nil) == nil)

print("2. every aim from the standoff square (146,131) at pill 6")
local clear_aims = {}
for i = 1, 9 do
  local a = PD.plan_aim(INP, i)
  local ok, by, bx, by2 = AT.standoff_clear_shot(W, 146, 131, P6, a[1], a[2])
  print(string.format("       aim %d (%3d,%3d): %s %s", i, a[1], a[2], ok and "clear" or tostring(by),
    bx and string.format("(%d,%d)", bx, by2) or ""))
  if ok then clear_aims[#clear_aims + 1] = i end
end
check("only aim 5 is clear", #clear_aims == 1 and clear_aims[1] == 5, table.concat(clear_aims, ","))
do
  local ok, by, bx, by2 = AT.standoff_clear_shot(W, 146, 131, P6)
  check("centre aim lands on pill 5 (141,126)", ok == false and by == "pill" and bx == 141 and by2 == 126,
    tostring(by) .. " " .. tostring(bx) .. "," .. tostring(by2))
end

print("3. so_check: the plan's aim 6 from (146,131)")
-- Dec 21 2026 (Andrew: the test uses the standoff point the tank fires
-- from): with a float point the first shell starts there; with none, at
-- the square's centre, where aim 6 falls short.
LOG = {}
do
  local ok, by = PD.so_check(W, P6, 146, 131, a6, NOW, "drive", P5, nil, nil, 6)
  check("blocked", ok == false, ok)
  check("aim 6 falls short from the centre", by == "short", by)
  if HAS_PRINT2 then
    check("one PT2_DBL_SO_BLOCKED line", #LOG == 1 and logged(
      "^PT2_DBL_SO_BLOCKED t=23511 pill=%(141,126%) so=%(146.50,131.50%) sq=%(146,131%) aim=6 to=%(141,125%) by=short at=%- src=drive$") ~= nil,
      LOG[1])
  end
  local lane0, step0 = C.DBL_TAKE_MIN_LANE_BRAD, C.DBL_TAKE_WHOLE_STEP_AIM
  C.DBL_TAKE_MIN_LANE_BRAD, C.DBL_TAKE_WHOLE_STEP_AIM = 0, false
  check("from the standoff point (146.06,131.33): reaches A",
    PD.so_check(W, P6, 146, 131, a6, NOW, "drive", P5, 146.06, 131.33, 6) == true)
  C.DBL_TAKE_MIN_LANE_BRAD, C.DBL_TAKE_WHOLE_STEP_AIM = lane0, step0
end

print("4. so_check: aim 6 from the centre of (147,132)")
-- (attack.lua's arrive check no longer passes the tank's square: Dec 21
-- 2026 it shoots from the standoff point. This is the shot it made.)
LOG = {}
do
  local ok, by, bx, by2 = PD.so_check(W, P6, 147, 132, a6, NOW + 900, "arrive", P6, nil, nil, 6)
  check("blocked by base #1 at (143,126)", ok == false and by == "base" and bx == 143 and by2 == 126,
    tostring(by) .. " " .. tostring(bx) .. "," .. tostring(by2))
  if HAS_PRINT2 then
    check("log by=base at=(143,126) src=arrive",
      logged("by=base at=%(143,126%) src=arrive$") ~= nil, LOG[1])
  end
end

print("5. clear case: pill 5 from (146,131), centre aim")
LOG = {}
do
  local ok = PD.so_check(W, P5, 146, 131, { 128, 128 }, NOW, "drive", P5, 146.06, 131.33, 1)
  check("clear", ok == true, ok)
  check("no log", #LOG == 0, LOG[1])
end

print("6. knob off")
LOG = {}
C.PT2_DBL_STANDOFF_CLEAR_SHOT = false
do
  local ok = PD.so_check(W, P6, 146, 131, a6, NOW, "drive", P5, 146.06, 131.33, 6)
  check("true (old rule)", ok == true, ok)
  check("no log", #LOG == 0, LOG[1])
end
C.PT2_DBL_STANDOFF_CLEAR_SHOT = true

print("7. pt2_dbl fill_entry")
local function mkres()
  return { A = P6, best = { safe = true, chain_mode = true, kills = 2, cx = 146.06, cy = 131.33,
                            aim_idx = 6, deg = 142.0, have = 0, need = 10, plan = {},
                            chain = { P6, P5 } } }
end
local function mkentry()
  return { ids = {}, hp = {}, owner = {}, pos = {}, walls = 0, pills = 0, kills = 0 }
end
LOG = {}
do
  -- the point at the centre of (146,131): aim 6 falls short from there
  local rc = mkres(); rc.best.cx, rc.best.cy = 146.5, 131.5
  local e = PD._fill_entry(mkentry(), rc, INP, 4, W, NOW)
  check("chain made unsafe", e.safe == false, e.safe)
  check("so_blocked set", e.so_blocked == true, e.so_blocked)
  check("kills kept", e.kills == 2, e.kills)
  if HAS_PRINT2 then check("log src=dbl", logged("src=dbl$") ~= nil, LOG[1]) end
  C.PT2_DBL_STANDOFF_CLEAR_SHOT = false
  local rc2 = mkres(); rc2.best.cx, rc2.best.cy = 146.5, 131.5
  local e2 = PD._fill_entry(mkentry(), rc2, INP, 4, W, NOW)
  check("knob off: chain stays safe", e2.safe == true, e2.safe)
  C.PT2_DBL_STANDOFF_CLEAR_SHOT = true
  local r = mkres(); r.best.aim_idx = 5   -- the one aim clear from the centre
  -- the Dec 20 rule only (centre square): the Dec 21 lane / whole step
  -- tests are off here, section 12 tests them on this plan
  local lane0, step0 = C.DBL_TAKE_MIN_LANE_BRAD, C.DBL_TAKE_WHOLE_STEP_AIM
  C.DBL_TAKE_MIN_LANE_BRAD, C.DBL_TAKE_WHOLE_STEP_AIM = 0, false
  local e3 = PD._fill_entry(mkentry(), r, INP, 4, W, NOW)
  check("aim 5 plan, Dec 21 tests off: chain stays safe", e3.safe == true, e3.safe)
  C.DBL_TAKE_MIN_LANE_BRAD, C.DBL_TAKE_WHOLE_STEP_AIM = lane0, step0
  LOG = {}
  local r4 = mkres(); r4.best.aim_idx = 5
  local e4 = PD._fill_entry(mkentry(), r4, INP, 4, W, NOW)
  check("aim 5 plan, Dec 21 tests on: unsafe (lane 0.125 left < 0.25)", e4.safe == false, e4.safe)
  if HAS_PRINT2 then
    check("log by=lane left=0.1250 need=0.25 src=dbl",
      logged("by=lane at=%- src=dbl ang=229%.367 left=0%.1250 right=0%.2500 need=0%.25 from=%(146%.06,131%.33%)$") ~= nil,
      LOG[1])
  end
end

print("8. ban_pill_angle")
do
  local st = { _pill_eval_cache = { [5] = 1 }, _pill_eval_progress = { [5] = 1 },
               _shield_scan_cache = {} }
  local bucket = AT.ban_pill_angle(st, 141, 125, 142.0, 5, NOW)
  local bans = st.banned_pill_angles and st.banned_pill_angles[125 * 256 + 141]
  check("bucket 140", bucket == 140, bucket)
  check("135, 140, 145 banned to now + 9000",
    bans and bans[135] == NOW + 9000 and bans[140] == NOW + 9000 and bans[145] == NOW + 9000)
  check("caches dropped", st._pill_eval_cache[5] == nil and st._pill_eval_progress[5] == nil
    and st._shield_scan_cache == nil)
end

print("9. Dec 21 knobs")
check("BLOCKER_MIN_LANE_BRAD = 0.125", C.BLOCKER_MIN_LANE_BRAD == 0.125, C.BLOCKER_MIN_LANE_BRAD)
check("DBL_TAKE_MIN_LANE_BRAD = 0.25", C.DBL_TAKE_MIN_LANE_BRAD == 0.25, C.DBL_TAKE_MIN_LANE_BRAD)
check("DBL_TAKE_WHOLE_STEP_AIM = true", C.DBL_TAKE_WHOLE_STEP_AIM == true)
check("PT2_DBL_SO_POS_BAN = true, r 0.1, 3000 ticks", C.PT2_DBL_SO_POS_BAN == true
  and C.PT2_DBL_SO_POS_BAN_RADIUS == 0.1 and C.PT2_DBL_SO_POS_BAN_TICKS == 3000)
for _, name in ipairs({ "keel", "mast" }) do
  local P = C.PRESETS[name]
  check(name .. ": BLOCKER_MIN_LANE_BRAD 0, DBL lane 0, steps false, pos ban false",
    P.BLOCKER_MIN_LANE_BRAD == 0 and P.DBL_TAKE_MIN_LANE_BRAD == 0
    and P.DBL_TAKE_WHOLE_STEP_AIM == false and P.PT2_DBL_SO_POS_BAN == false)
end

print("10. lane width: the t=57 lane of 0.125 brad each side")
local AL = require("aim_lane")
do
  local A0 = 230.402
  -- clear from A0 - 0.13 to A0 + 0.13: the samples reach 0.125 each side
  local function band(a) local d = AL.adiff(A0, a); return d >= -0.13 and d <= 0.13 end
  local ok, l, r = AL.wide_enough(band, A0, 0.12)
  check("passes at need 0.12 (left 0.125, right 0.125)", ok and l == 0.125 and r == 0.125,
    tostring(ok) .. " " .. l .. "/" .. r)
  ok = AL.wide_enough(band, A0, 0.25)
  check("fails at need 0.25 (double take)", ok == false, ok)
  ok = AL.wide_enough(band, A0, C.BLOCKER_MIN_LANE_BRAD)
  check("passes at need 0.125 (normal shots)", ok == true, ok)
end

print("11. whole gun steps")
do
  local s1 = AT.whole_gun_steps(230.402)
  check("230.402 -> 230, 231", #s1 == 2 and s1[1] == 230 and s1[2] == 231, table.concat(s1, ","))
  local s2 = AT.whole_gun_steps(231.0)
  check("231.0 -> 231 only", #s2 == 1 and s2[1] == 231, table.concat(s2, ","))
  local s3 = AT.whole_gun_steps(255.5)
  check("255.5 -> 255, 0", #s3 == 2 and s3[1] == 255 and s3[2] == 0, table.concat(s3, ","))
end

print("12. the shot at the whole step 231 hits the partner pill")
do
  -- Stand-in shells from the plan point: every angle near the float aim
  -- reaches A (141,125) past the partner, but 231 lands on pill 5 (141,126).
  local real_sa, real_s = cpf.simulate_shot_angle, cpf.simulate_shot
  local OX, OY = math.floor(146.06 * 256 + 0.5), math.floor(131.33 * 256 + 0.5)
  local AWX, AWY = 141 * 256 + a6[1], 125 * 256 + a6[2]
  local clean = { { mx = 146, my = 131 }, { mx = 144, my = 128 }, { mx = 142, my = 126 }, { mx = 141, my = 125 } }
  local clip  = { { mx = 146, my = 131 }, { mx = 144, my = 128 }, { mx = 141, my = 126 }, { mx = 141, my = 125 } }
  local tested = {}
  cpf.simulate_shot_angle = function(_, _, a)
    tested[#tested + 1] = a
    if a == 231 then return clip end
    return clean
  end
  cpf.simulate_shot = function() return clean end
  local ok, why, l, r, a0, bx, by = AT.dbl_shot_check(W, OX, OY, P6, AWX, AWY, 0.25, true)
  print(string.format("       a0=%.3f ok=%s why=%s at=(%s,%s)", a0, tostring(ok), tostring(why), tostring(bx), tostring(by)))
  check("float aim 230.x, lane 0.25 ok", math.floor(a0) == 230 and l == 0.25 and r == 0.25, tostring(l) .. "/" .. tostring(r))
  check("fails at step 231 on pill 5 (141,126)", ok == false and why == "step:231:pill" and bx == 141 and by == 126, why)
  local saw231 = false
  for _, a in ipairs(tested) do if a == 231 then saw231 = true end end
  check("the shell was shot at 231 (not the float)", saw231)
  ok = AT.dbl_shot_check(W, OX, OY, P6, AWX, AWY, 0.25, false)
  check("whole steps off: ok (float lane only)", ok == true, ok)
  LOG = {}
  local ok2, by2, bx2, bby2 = PD.so_check(W, P6, 146, 131, a6, NOW, "drive", P5, 146.06, 131.33, 6)
  check("so_check: by=step:231:pill at (141,126)", ok2 == false and by2 == "step:231:pill"
    and bx2 == 141 and bby2 == 126, by2)
  if HAS_PRINT2 then
    check("log by=step:231:pill src=drive ang=230", logged("by=step:231:pill at=%(141,126%) src=drive ang=230%.") ~= nil, LOG[1])
  end
  -- arrival: from the tank's real point (146.09,131.36)
  LOG = {}
  local ok3, by3 = PD.so_check(W, P6, 146, 131, a6, NOW + 2010, "arrive", P6, 146.06, 131.33, 6,
    { ox = math.floor(146.09 * 256 + 0.5), oy = math.floor(131.36 * 256 + 0.5) })
  check("arrive from (146.09,131.36): by=step:231:pill", ok3 == false and by3 == "step:231:pill", by3)
  if HAS_PRINT2 then check("arrive log from=(146.09,131.36)", logged("from=%(146%.09,131%.36%)$") ~= nil, LOG[1]) end
  -- knobs off: the Dec 20 rule (centre square only)
  LOG = {}
  local lane0, step0 = C.DBL_TAKE_MIN_LANE_BRAD, C.DBL_TAKE_WHOLE_STEP_AIM
  C.DBL_TAKE_MIN_LANE_BRAD, C.DBL_TAKE_WHOLE_STEP_AIM = 0, false
  check("lane 0, steps off: clear (old answer)", PD.so_check(W, P6, 146, 131, a6, NOW, "drive", P5, 146.06, 131.33, 6) == true)
  check("no log", #LOG == 0, LOG[1])
  C.DBL_TAKE_MIN_LANE_BRAD, C.DBL_TAKE_WHOLE_STEP_AIM = lane0, step0
  cpf.simulate_shot_angle, cpf.simulate_shot = real_sa, real_s
end

print("13. position ban")
do
  local st = {}
  LOG = {}
  local b = PD.so_reject(st, W, P6, 146.06, 131.33, 142.0, 5, NOW, P5, "step:231:pill", 141, 126)
  check("ban made, partner = pill 5 (141,126)", b and b.pmx == 141 and b.pmy == 126 and b.pid == 4
    and b.powner == "neutral" and b.untl == NOW + 3000)
  check("no angle band", st.banned_pill_angles == nil)
  if HAS_PRINT2 then check("PT2_DBL_SO_BAN log", logged("^PT2_DBL_SO_BAN t=23511 A=%(141,125%) so=%(146%.06,131%.33%) r=0%.10 until=26511 partner=%(141,126%) base=%-$") ~= nil, LOG[1]) end
  check("0.05 away: banned", PD.so_banned(st, W, P6, 146.11, 131.33, NOW + 10) ~= nil)
  check("0.3 away: not banned", PD.so_banned(st, W, P6, 146.36, 131.33, NOW + 10) == nil)
  check("another pill: not banned", PD.so_banned(st, W, P5, 146.06, 131.33, NOW + 10) == nil)
  -- the partner dies
  LOG = {}
  P5.health = 0
  check("partner dead: lifted", PD.so_banned(st, W, P6, 146.06, 131.33, NOW + 20) == nil)
  check("ban list dropped", st.dblso_pos_bans[125 * 256 + 141] == nil)
  if HAS_PRINT2 then check("lift log why=partner_dead", logged("^PT2_DBL_SO_BAN_LIFT .* why=partner_dead$") ~= nil, LOG[1]) end
  P5.health = 13
  -- the partner changes owner
  PD.so_reject(st, W, P6, 146.06, 131.33, 142.0, 5, NOW, P5, "lane")
  P5.owner = "hostile"
  LOG = {}
  check("partner owner change: lifted", PD.so_banned(st, W, P6, 146.06, 131.33, NOW + 20) == nil)
  if HAS_PRINT2 then check("lift why=partner_owner", logged("why=partner_owner$") ~= nil, LOG[1]) end
  P5.owner = "neutral"
  -- the blocking base changes owner
  local bb = PD.so_reject(st, W, P6, 146.06, 131.33, 142.0, 5, NOW, P5, "base", 143, 126)
  check("base recorded (143,126) hostile", bb.bmx == 143 and bb.bmy == 126 and bb.bowner == "hostile")
  check("base held: still banned", PD.so_banned(st, W, P6, 146.06, 131.33, NOW + 20) ~= nil)
  B1.owner = "friendly"
  LOG = {}
  check("base owner change: lifted", PD.so_banned(st, W, P6, 146.06, 131.33, NOW + 20) == nil)
  if HAS_PRINT2 then check("lift why=base_owner", logged("why=base_owner$") ~= nil, LOG[1]) end
  B1.owner = "hostile"
  -- time
  PD.so_reject(st, W, P6, 146.06, 131.33, 142.0, 5, NOW, P5, "lane")
  check("t + 2999: banned", PD.so_banned(st, W, P6, 146.06, 131.33, NOW + 2999) ~= nil)
  check("t + 3000: lifted", PD.so_banned(st, W, P6, 146.06, 131.33, NOW + 3000) == nil)
  -- knob off: the Dec 20 angle band
  C.PT2_DBL_SO_POS_BAN = false
  local st2 = {}
  local bucket = PD.so_reject(st2, W, P6, 146.06, 131.33, 142.0, 5, NOW, P5, "lane")
  check("knob off: angle band 140 (135..145)", bucket == 140 and st2.banned_pill_angles
    and st2.banned_pill_angles[125 * 256 + 141][135] == NOW + 9000 and st2.dblso_pos_bans == nil)
  C.PT2_DBL_SO_POS_BAN = true
end

print("14. pt2_dbl fill_entry: a banned point is not safe")
do
  local st = {}
  PD.so_ban(st, W, P6, 146.06, 131.33, NOW, P5, "lane")
  local r = mkres(); r.best.aim_idx = 5
  local lane0, step0 = C.DBL_TAKE_MIN_LANE_BRAD, C.DBL_TAKE_WHOLE_STEP_AIM
  C.DBL_TAKE_MIN_LANE_BRAD, C.DBL_TAKE_WHOLE_STEP_AIM = 0, false   -- so only the ban decides
  local e = PD._fill_entry(mkentry(), r, INP, 4, W, NOW + 5, st)
  check("banned: unsafe", e.safe == false and e.so_blocked == true, e.safe)
  local e2 = PD._fill_entry(mkentry(), r, INP, 4, W, NOW + 5, {})
  check("no ban: safe", e2.safe == true, e2.safe)
  C.DBL_TAKE_MIN_LANE_BRAD, C.DBL_TAKE_WHOLE_STEP_AIM = lane0, step0
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
