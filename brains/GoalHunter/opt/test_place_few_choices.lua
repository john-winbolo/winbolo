-- =========================================================================
-- test_place_few_choices.lua -- standalone unit tests (2026-12-13) for
-- C.PLACE_FEW_CHOICES_DRIVE_CLOSER (builder.few_choices_hold, builder.set_mode
-- place_pill_strategic, goals.wsim_place_max_send).
--
-- Recorded case (hvm7 g16, 20261213_123238_1_part3of32, bot1, t=11147): the
-- scan box round the tank (132,123) clipped the PSV2 band, the scan scored 2
-- squares, and the builder was sent 14.4 tiles to (124,135) on the
-- "coverage" trigger (the tank's own square was covered too, so
-- PLACE_COVERAGE_DRIVE_CLOSER did not hold it). An enemy tank killed it.
-- With the knob on, a scan of PLACE_FEW_CHOICES_N (10) squares or fewer
-- sends from PLACE_FEW_CHOICES_MAX_SEND (10, leash distance) or less.
-- Exempt: "vuln" / "imdanger" triggers, _place_forced, focused spike spots.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_place_few_choices.lua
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
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_dijkstra_lookup_by_kind = function() return 20 end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.KIND_NORMAL = 0

local C      = require("constants")
local U      = require("util")
local threat = require("threat")
local danger = require("danger")
local squad  = require("squad")
local B      = require("builder")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat, 1, true) then return s end end
  return nil
end

U.ttype      = function() return 4 end
U.ttype_peek = function() return 4 end
local COVERED = {}
threat.coverage_at = function(x, y) return COVERED[y * 256 + x] or 0 end
threat.at          = function() return 0 end
danger.should_panic_build = function() return false, 0, "test" end
squad.blitz_shot_lines = function() return nil end
C.BLITZ_NO_BUILD_ACTIVE = false

local GX, GY = 124, 135          -- the recorded drop square
local TX, TY = 132, 123          -- the recorded tank square (ldist 14.4)

local function info_at(mx, my)
  return { tankx = mx * 256 + 128, tanky = my * 256 + 128,
           carried_pills = 1, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = 1 }
end
local function goal(n, extra)
  local g = { kind = "place_pill_strategic", mx = GX, my = GY, _place_n_cands = n }
  for k, v in pairs(extra or {}) do g[k] = v end
  return g
end
local function setmode(tmx, tmy, g, vuln, imdanger)
  LOG = {}
  local st = { tick = 11147, builder = {}, vuln = vuln or 100, imdanger = imdanger or 100 }
  B.set_mode(st, { pills = {}, bases = {} }, info_at(tmx, tmy), g)
  return st.builder.mode
end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("PLACE_FEW_CHOICES_DRIVE_CLOSER default true", C.PLACE_FEW_CHOICES_DRIVE_CLOSER == true)
check("PLACE_FEW_CHOICES_MAX_SEND = 10", C.PLACE_FEW_CHOICES_MAX_SEND == 10)
check("PLACE_FEW_CHOICES_N = 10", C.PLACE_FEW_CHOICES_N == 10)
check("keel off", C.PRESETS.keel.PLACE_FEW_CHOICES_DRIVE_CLOSER == false)
check("mast off", C.PRESETS.mast.PLACE_FEW_CHOICES_DRIVE_CLOSER == false)
check("recorded ldist is 14.4", math.abs(U.leash_dist(TX, TY, GX, GY) - 14.42) < 0.01,
      U.leash_dist(TX, TY, GX, GY))
check("PLACE_DISPATCH_MAX_DIST allows it (15)", C.PLACE_DISPATCH_MAX_DIST >= 14.5)

-- ── 1. few_choices_hold ──────────────────────────────────────────────────
print("1. few_choices_hold")
check("2 squares, coverage: hold", B.few_choices_hold(goal(2), "coverage") == true)
check("10 squares (= N): hold", B.few_choices_hold(goal(10), "coverage") == true)
check("11 squares: no hold", B.few_choices_hold(goal(11), "coverage") == false)
check("no count (fallback tile): no hold", B.few_choices_hold(goal(nil), "coverage") == false)
check("vuln trigger: no hold", B.few_choices_hold(goal(2), "vuln") == false)
check("imdanger trigger: no hold", B.few_choices_hold(goal(2), "imdanger") == false)
check("forced placement: no hold", B.few_choices_hold(goal(2, { _place_forced = true }), "coverage") == false)
check("focused spike spot: no hold", B.few_choices_hold(goal(2, { _focus_spike = true }), "coverage") == false)
check("other goal kind: no hold",
      B.few_choices_hold({ kind = "attack_pill", _place_n_cands = 2 }, "coverage") == false)
C.PLACE_FEW_CHOICES_DRIVE_CLOSER = false
check("knob off: no hold", B.few_choices_hold(goal(2), "coverage") == false)
C.PLACE_FEW_CHOICES_DRIVE_CLOSER = true

-- ── 2. set_mode, the recorded case ───────────────────────────────────────
print("2. set_mode: spot covered, tank square covered (DRIVE_CLOSER cannot hold)")
COVERED[GY * 256 + GX] = 1
COVERED[TY * 256 + TX] = 1
check("2 squares at 14.4: no send", setmode(TX, TY, goal(2)) ~= "place_pill")
local h = logged("PLACE_FEW_CHOICES_HOLD")
if HAS_PRINT2 then
  check("PLACE_FEW_CHOICES_HOLD logged", h ~= nil)
  check("  with t, target, ldist, n_cands, trigger",
        h and h:find("t=11147 target=(124,135)", 1, true) and h:find("ldist=14.4", 1, true)
          and h:find("n_cands=2", 1, true) and h:find("trigger=coverage", 1, true), h)
end
local sm = logged("PLACE_PILL_SETMODE")
if HAS_PRINT2 then
  check("PLACE_PILL_SETMODE has few_choices_hold=2 -> no-dispatch",
        sm and sm:find("few_choices_hold=2", 1, true) and sm:find("no%-dispatch$"), sm)
end
-- (130,128): ldist sqrt(36 + 49) = 9.2, covered square
COVERED[128 * 256 + 130] = 1
check("2 squares at 9.2: send", setmode(130, 128, goal(2)) == "place_pill")
check("  no hold line", logged("PLACE_FEW_CHOICES_HOLD") == nil)
check("11 squares at 14.4: send (old rule)", setmode(TX, TY, goal(11)) == "place_pill")
check("vuln 20 at 14.4: long send kept", setmode(TX, TY, goal(2), 20) == "place_pill")
check("imdanger 20 at 14.4: long send kept", setmode(TX, TY, goal(2), 100, 20) == "place_pill")
check("forced at 14.4: send", setmode(TX, TY, goal(2, { _place_forced = true })) == "place_pill")
C.PLACE_FEW_CHOICES_DRIVE_CLOSER = false
check("knob off, 2 squares at 14.4: send (old rule)", setmode(TX, TY, goal(2)) == "place_pill")
check("  no hold line", logged("PLACE_FEW_CHOICES_HOLD") == nil)
C.PLACE_FEW_CHOICES_DRIVE_CLOSER = true

-- ── 3. the world sim send point agrees ───────────────────────────────────
print("3. goals.wsim_place_max_send")
local G = require("goals")
local wsim = require("cworldsim")
check("2 squares, healthy: 10", G.wsim_place_max_send(goal(2), { vuln = 100, imdanger = 100 }) == 10)
check("11 squares: 15", G.wsim_place_max_send(goal(11), { vuln = 100, imdanger = 100 }) == 15)
check("vuln 20: 15", G.wsim_place_max_send(goal(2), { vuln = 20, imdanger = 100 }) == 15)
check("imdanger 20: 15", G.wsim_place_max_send(goal(2), { vuln = 100, imdanger = 20 }) == 15)
check("forced: 15", G.wsim_place_max_send(goal(2, { _place_forced = true }), {}) == 15)
C.PLACE_FEW_CHOICES_DRIVE_CLOSER = false
check("knob off: 15", G.wsim_place_max_send(goal(2), {}) == 15)
C.PLACE_FEW_CHOICES_DRIVE_CLOSER = true
-- The sim path from the tank to the spot, every square covered: it ends on
-- the first square within 10 (the hold), not on the tank square (14.4).
do
  local path = {}
  local x, y = TX, TY
  while x ~= GX or y ~= GY do
    if x > GX then x = x - 1 end
    if y < GY then y = y + 1 end
    path[#path + 1] = x; path[#path + 1] = y
  end
  local function cov() return true end
  local cut, i = wsim.place_send_path(path, TX, TY, GX, GY, cov, U.leash_dist, 5,
    G.wsim_place_max_send(goal(2), {}))
  local n = #cut / 2
  local ex, ey = cut[2 * n - 1], cut[2 * n]
  local d = U.leash_dist(ex, ey, GX, GY)
  local pd = i and i > 1 and U.leash_dist(cut[2 * n - 3], cut[2 * n - 2], GX, GY) or 99
  check("sim send point: the first square within 10, not the tank square",
        i and i > 0 and d <= 10 and pd > 10, string.format("i=%s d=%.1f prev=%.1f", tostring(i), d, pd))
  local _, i0 = wsim.place_send_path(path, TX, TY, GX, GY, cov, U.leash_dist, 5,
    G.wsim_place_max_send(goal(11), {}))
  check("11 squares: the sim sends from the tank square (old)", i0 == 0, i0)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
