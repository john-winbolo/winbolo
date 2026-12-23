-- =========================================================================
-- test_builder_steer_dest_square.lua -- standalone unit tests (2026-12-11)
-- for C.BUILDER_STEER_NO_DEST_SQUARE (danger.pill_shot_steer).
-- Arena ex9_lag_off (-brain-lag-ms 200) bot0: at t=1175 the send check
-- said "steer" for a shield wall repair at (101,131) (nav-path hit: a pill
-- shell on that wall square, how=wall, miss_dist 0, hit tick 1223), the
-- order went, at t=1176 the same check said "refuse", and the builder died
-- on the wall square at the hit tick. A square hit kills only a builder on
-- that square, and he stands on his job square for the whole job, so no
-- steer is tried for a nav-path square hit on the job square.
--   1. knob: on by default, off in KEEL and MAST.
--   2. a wall hit on the job square: refused, no candidate (knob on).
--   3. the same with the knob off: the candidates run, one misses: steer.
--   4. a wall hit on another square: the candidates run (knob on).
--   5. an open-ground blast on the job square: the candidates run.
--   6. the log line: refuse ... nosteer=dest_square.
-- The arena fixture (death 2, a pill rebuild) is in
-- test_builder_pill_fire_hold.lua section 10.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_builder_steer_dest_square.lua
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
_G.clock_us = function() return os.clock() * 1e6 end
_G.KIND_NORMAL = 0
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end   -- grass everywhere
if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end

local C = require("constants")
local danger = require("danger")

local pass, fail = 0, 0
local function check(name, ok, got)
  if ok then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name .. "   (got " .. tostring(got) .. ")") end
end
local function logged(pat)
  for _, l in ipairs(LOG) do if l:find(pat) then return l end end
  return nil
end

-- The ex9 layout: pad (102,131), pill #0 at (101,132), the job square
-- (shield wall) (101,131) west of the pad.
local PILL = { mx = 101, my = 132, health = 15, owner = "hostile" }
local function tworld()
  return { pills = { [0] = PILL }, pill_at = { [132 * 256 + 101] = { { pill = PILL } } } }
end
local function tinfo()
  return { tankx = 102 * 256 + 128, tanky = 131 * 256 + 128, direction = 160, speed = 0,
           armour = 3, objects = {}, ping_ms = 200, man_status = 0 }
end
local function tstate() return { tick = 1175 } end

-- danger.pill_shot_predict stub: the nav path (cand nil) gets NAV; each
-- candidate gets a miss. Counts the candidate runs.
local NAV, cand_runs
local real_predict = danger.pill_shot_predict
danger.pill_shot_predict = function(state, world, info, now, mx, my, job, cand)
  if not cand then
    return { lag = 10, jit = 5, trip = 42, n = 11, hit = NAV, tank_dmg = 0 }
  end
  cand_runs = cand_runs + 1
  cand.n = 10
  return { lag = 10, jit = 5, trip = 42, n = 11, tank_dmg = cand_runs }
end
-- A square hit at the centre of square (mx, my), 48 ticks out.
local function sq_hit(mx, my, how)
  return { t = 48, f = 48, pill = 0, how = how, solid = true,
           sx = mx * 256 + 128, sy = my * 256 + 128,
           lx = mx * 256 + 128, ly = my * 256 + 128 }
end

local function run(knob, hit, mx, my)
  C.BUILDER_STEER_NO_DEST_SQUARE = knob
  C.BUILDER_SEND_STEER_PATHS, C.BUILDER_SEND_STEER_SECONDS = 2, 5
  NAV, cand_runs, LOG = hit, 0, {}
  local st = tstate()
  local r = danger.pill_send_check(st, tworld(), tinfo(), 1175, "base_shield_sustain", "wall", mx, my)
  return r, st
end

print("1. knob")
do
  local K0 = C.BUILDER_STEER_NO_DEST_SQUARE
  check("on by default", K0 == true, K0)
  check("KEEL off", C.PRESETS.keel.BUILDER_STEER_NO_DEST_SQUARE == false,
        C.PRESETS.keel.BUILDER_STEER_NO_DEST_SQUARE)
  check("MAST off", C.PRESETS.mast.BUILDER_STEER_NO_DEST_SQUARE == false,
        C.PRESETS.mast.BUILDER_STEER_NO_DEST_SQUARE)
end

print("2. wall hit on the job square, knob on: refused")
do
  local r, st = run(true, sq_hit(101, 131, "wall"), 101, 131)
  check("refused", r and r.hit and r.dest_sq == true, r and r.hit)
  check("no candidate run", cand_runs == 0 and r and r.cands == nil, cand_runs)
  check("no steer orders", st._send_steer == nil)
  local p = sq_hit(101, 131, "pill")
  r = run(true, p, 101, 131)
  check("a pill square hit on the job square: refused", r and r.hit and r.dest_sq and cand_runs == 0, cand_runs)
end

print("3. the same, knob off: steer")
do
  local r, st = run(false, sq_hit(101, 131, "wall"), 101, 131)
  check("candidates ran", cand_runs >= 1, cand_runs)
  check("steered, sent", r and not r.hit and r.steer ~= nil and not r.dest_sq, r and r.hit)
  check("steer orders", st._send_steer ~= nil)
  if HAS_PRINT2 then
    check("steer log", logged("^BUILDER_PILL_SHOT_PRED t=1175 steer site=base_shield_sustain job=wall dest=%(101,131%)") ~= nil,
          LOG[1])
  end
end

print("4. wall hit on another square, knob on: steer")
do
  local r = run(true, sq_hit(101, 130, "wall"), 101, 131)
  check("candidates ran", cand_runs >= 1, cand_runs)
  check("steered", r and not r.hit and r.steer ~= nil, r and r.hit)
end

print("5. open-ground blast on the job square, knob on: steer")
do
  local h = sq_hit(101, 131, "range")
  h.solid = false
  local r = run(true, h, 101, 131)
  check("candidates ran", cand_runs >= 1, cand_runs)
  check("steered", r and not r.hit and r.steer ~= nil, r and r.hit)
end

print("6. log")
do
  run(true, sq_hit(101, 131, "wall"), 101, 131)
  if HAS_PRINT2 then
    check("refuse line with nosteer=dest_square",
          logged("^BUILDER_PILL_SHOT_PRED t=1175 refuse site=base_shield_sustain job=wall dest=%(101,131%) pill=#0 shot_tick=1223 hit_tick=1223 miss_dist=0%.00 how=wall lag=10 jit=5 trip=42 shells=11 nosteer=dest_square$") ~= nil,
          LOG[1])
  end
  run(false, sq_hit(101, 131, "wall"), 101, 131)
  check("knob off: no nosteer tag", logged("nosteer=") == nil, LOG[1])
end

danger.pill_shot_predict = real_predict
print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
