-- =========================================================================
-- test_place_drive_up_attack_build.lua -- standalone unit tests (2026-12-05)
-- for two placement fixes from debug session 20261205_131558_1_shakedown_bcb
-- bot1 (2 pills aboard, 13-14 trees, armour 40, no pill placed for 1100+
-- ticks):
--   A. C.PLACE_UNREACH_DRIVE_UP (t=19847): tank on its base at (137,121),
--      east of a river. Covered drop spot (129,126) 13 tiles west; the man's
--      walk sim cannot cross the river, so builder.decide gave up
--      "unreachable" on the first tick though the tank could drive there.
--      Knob on: no give-up while the tank gets closer; "refused" after
--      PLACE_REFUSE_GIVEUP_TICKS with no progress; a "vuln" trigger still
--      gives up at once; the man goes when he can reach.
--   B. C.STRATEGIC_PLACE_DURING_ATTACK_PILL (t=20945): goal attack_pill #3
--      (131,130), a neutral pill, tank 16+ tiles away. The regular strategic
--      eval returned nil (attack_pill early return, blitz window). Knob on:
--      a row is offered; the blitz window still refuses while the tank is
--      inside the pill's fire range; builder.place_tile_check likewise.
--   Knob off (PRESETS.mast / keel): the old behaviour.
-- No engine: terrain is grass/road, the walk sim and coverage are stubs.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_place_drive_up_attack_build.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
local function cap(s) LOG[#LOG + 1] = tostring(s) end
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) cap(s) end })
_G.print2 = cap

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
if math.atan2 then
  local _a1, _a2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _a1(y) else return _a2(y, x) end end
end
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2
_G.BUILDMODE_FARM, _G.BUILDMODE_ROAD, _G.BUILDMODE_BUILD = 1, 2, 3
_G.BUILDMODE_PBOX, _G.BUILDMODE_MINE = 4, 5
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.cpf_dijkstra_lookup_by_kind = function() return 20 end
_G.get_terrain = function() return 7 end      -- grass

-- The man's walk: the river is the x = 130..134 band; he cannot cross it.
local function west(x) return x < 132 end
_G.cpf_lgm_travel_ticks_map = function(sx, sy, dx, dy)
  if west(sx) ~= west(dx) then return -1 end
  return (math.abs(sx - dx) + math.abs(sy - dy)) * 16
end

local C       = require("constants")
local U       = require("util")
local cpf     = require("cpathfinder")
local threat  = require("threat")
local PP      = require("pill_portfolio")
local danger  = require("danger")
local squad   = require("squad")
local B       = require("builder")
local BP      = require("builder_pool")
local G       = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print(string.format("  ok   %s", name))
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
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

-- ── Engine stand-ins ─────────────────────────────────────────────────────
local COV = 1                                  -- hostile pills covering a tile
threat.coverage_at = function() return COV end
threat.at          = function() return 0 end
threat.pill_at     = function() return 0 end
cpf.influence_at   = function() return 1 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function() return true end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
danger.lgm_certain_death = function() return nil end
danger.lgm_path_safe_enhanced = function() return true end
danger.tank_fire_age = function() return nil, nil end
danger.should_panic_build = function() return false, 0, "test" end
squad.blitz_shot_lines = function() return nil end
local WIN = nil
squad.blitz_window = function() return WIN end
B.place_tile_valid = function() return true end
B.guard_build_spot = function() return nil end
require("pill_cover").pill_on_square = function() return nil end
local FV = require("focus_vote")
FV.may_place = function() return true end
FV.note_reserve = function() end
BP.rung = function() return nil end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("PLACE_UNREACH_DRIVE_UP default true", C.PLACE_UNREACH_DRIVE_UP == true)
check("STRATEGIC_PLACE_DURING_ATTACK_PILL default true", C.STRATEGIC_PLACE_DURING_ATTACK_PILL == true)
for _, k in ipairs({ "PLACE_UNREACH_DRIVE_UP", "STRATEGIC_PLACE_DURING_ATTACK_PILL" }) do
  check("PRESETS.keel " .. k .. " = false", C.PRESETS.keel[k] == false, C.PRESETS.keel[k])
  check("PRESETS.mast " .. k .. " = false", C.PRESETS.mast[k] == false, C.PRESETS.mast[k])
end

-- ── A. the unreachable drive-up ──────────────────────────────────────────
local SX, SY = 129, 126                        -- the drop spot (west bank)
local function mkA(tmx, tmy, vuln)
  local goal = { kind = "place_pill_strategic", mx = SX, my = SY }
  local st = { tick = 19847, goal = goal, vuln = vuln or 66.7, imdanger = 80,
               builder = { mode = "place_pill", pill_target = { mx = SX, my = SY } },
               pf = { next_mx = -1, next_my = -1, status = "idle" },
               perc = { threat_at_tank = 0, pill_threats = {}, enemy_tanks = {} } }
  local w = { pills = {}, bases = {}, pill_at = {}, base_at = {} }
  local inf = { tankx = tmx * 256 + 128, tanky = tmy * 256 + 128,
                man_status = C.LGM_INTANK, inboat = false, trees = 14,
                carried_pills = 2, speed = 0, direction = 0, mines = 0,
                shells = 24, armour = 40, player_number = 1, objects = {} }
  return st, w, inf
end
local function step(st, w, inf, tmx, tmy)
  if tmx then inf.tankx, inf.tanky = tmx * 256 + 128, tmy * 256 + 128 end
  st.builder.mode = "place_pill"
  st.builder.pill_target = { mx = SX, my = SY }
  local cmd = B.decide(st, w, inf, st.tick)
  st.tick = st.tick + 1
  return cmd
end
local function gave_up() return logged("^PLACE_GIVEUP") end

print("A1. knob off: gives up at once (the recorded bug)")
do
  C.PLACE_UNREACH_DRIVE_UP = false
  LOG = {}
  local st, w, inf = mkA(137, 121)
  step(st, w, inf)
  if HAS_PRINT2 then
    check("PLACE_GIVEUP reason=unreachable on the first tick",
          logged("^PLACE_GIVEUP t=19847 tile=%(129,126%) reason=unreachable") ~= nil, gave_up())
  end
  check("goal cleared", st.goal == nil or st.goal.kind ~= "place_pill_strategic", st.goal and st.goal.kind)
  check("no PLACE_DRIVE_UP log", logged("PLACE_DRIVE_UP") == nil)
  C.PLACE_UNREACH_DRIVE_UP = true
end

print("A2. knob on: no give-up while the tank drives closer")
do
  LOG = {}
  local st, w, inf = mkA(137, 121)
  local cmd = step(st, w, inf)
  check("t=19847: no PLACE_GIVEUP", gave_up() == nil, gave_up())
  check("t=19847: goal kept", st.goal and st.goal.kind == "place_pill_strategic")
  check("t=19847: no command (man cannot reach yet)", cmd == nil, cmd and cmd.action)
  -- (137,121) -> (129,126) is (8,5): 13 in Manhattan (C.RANGE_EUCLID off),
  -- 9.43 in straight line (on; the log's %d prints 9).
  local _pd = C.RANGE_EUCLID and 9 or 13
  if HAS_PRINT2 then
    check("PLACE_DRIVE_UP logged at pdist " .. _pd,
          logged("^PLACE_DRIVE_UP t=19847 target=%(129,126%) tank=%(137,121%) pdist=" .. _pd .. " ") ~= nil, LOG[#LOG])
  end
  do
    -- Both knob values, from a fresh state each.
    local _range_euclid0 = C.RANGE_EUCLID
    local _log0 = LOG
    for _, eu in ipairs({ false, true }) do
      C.RANGE_EUCLID = eu
      LOG = {}
      local st2, w2, inf2 = mkA(137, 121)
      step(st2, w2, inf2)
      local want = eu and 9 or 13
      if HAS_PRINT2 then
        check(string.format("[RANGE_EUCLID %s] PLACE_DRIVE_UP logged at pdist %d", eu and "on" or "off", want),
              logged("^PLACE_DRIVE_UP t=19847 target=%(129,126%) tank=%(137,121%) pdist=" .. want .. " ") ~= nil, LOG[#LOG])
      end
    end
    C.RANGE_EUCLID = _range_euclid0
    LOG = _log0
  end
  -- Tank crosses the river one tile every 60 ticks (slow, < 100 per tile).
  local path = { {136,121}, {135,122}, {134,122}, {133,123}, {132,123} }
  local x, y = 137, 121
  for _, p in ipairs(path) do
    for _ = 1, 59 do step(st, w, inf, x, y) end
    x, y = p[1], p[2]
    step(st, w, inf, x, y)
  end
  check("300 ticks of slow progress: no PLACE_GIVEUP", gave_up() == nil, gave_up())
  check("refused count restarted by progress",
        (st.builder.place_gate_fails or 0) < (C.PLACE_REFUSE_GIVEUP_TICKS or 100),
        st.builder.place_gate_fails)
  -- Over the river (131,124): the man can walk to (129,126) now.
  cmd = step(st, w, inf, 131, 124)
  check("west bank: PBOX sent to (129,126)",
        cmd and cmd.action == BUILDMODE_PBOX and cmd.x == SX and cmd.y == SY,
        cmd and (cmd.action .. "@" .. cmd.x .. "," .. cmd.y))
  check("still no PLACE_GIVEUP", gave_up() == nil, gave_up())
end

print("A3. knob on: parked with no progress -> refused after PLACE_REFUSE_GIVEUP_TICKS")
do
  LOG = {}
  local st, w, inf = mkA(137, 121)
  local n = 0
  while not gave_up() and n < 300 do step(st, w, inf); n = n + 1 end
  if HAS_PRINT2 then
    check("PLACE_GIVEUP reason=refused", logged("^PLACE_GIVEUP .* reason=refused") ~= nil, gave_up())
    check("after about PLACE_REFUSE_GIVEUP_TICKS ticks",
          n >= (C.PLACE_REFUSE_GIVEUP_TICKS or 100) and n <= (C.PLACE_REFUSE_GIVEUP_TICKS or 100) + 2, n)
  end
  check("tile blocked", st.blocked and st.blocked[U.mkey(SX, SY)] ~= nil)
end

print("A4. knob on: a vuln trigger still gives up at once")
do
  LOG = {}
  local st, w, inf = mkA(137, 121, 20)
  step(st, w, inf)
  if HAS_PRINT2 then
    check("PLACE_GIVEUP reason=unreachable", logged("^PLACE_GIVEUP .* reason=unreachable") ~= nil, gave_up())
  end
end

print("A5. place_drive_up on its own")
do
  local st, w, inf = mkA(137, 121)
  check("coverage, far, unreachable -> true", B.place_drive_up(st, w, inf, SX, SY, false) == true)
  check("reachable -> false", B.place_drive_up(st, w, inf, SX, SY, true) == false)
  COV = 0
  check("no trigger -> false", B.place_drive_up(st, w, inf, SX, SY, false) == false)
  COV = 1
  local st2, w2, inf2 = mkA(SX + 1, SY)
  check("on the spot (pdist 1) -> false", B.place_drive_up(st2, w2, inf2, SX, SY, false) == false)
  C.PLACE_UNREACH_DRIVE_UP = false
  check("knob off -> false", B.place_drive_up(st, w, inf, SX, SY, false) == false)
  C.PLACE_UNREACH_DRIVE_UP = true
  local b = {}
  check("progress: first -> true", B.place_drive_progress(b, 7, 13) == true)
  check("progress: same -> false", B.place_drive_progress(b, 7, 13) == false)
  check("progress: further -> false", B.place_drive_progress(b, 7, 14) == false)
  check("progress: closer -> true", B.place_drive_progress(b, 7, 12) == true)
  check("progress: new key -> true", B.place_drive_progress(b, 8, 20) == true)
end

-- ── B. strategic build during attack_pill ────────────────────────────────
COV = 0
C.PLACE_PILL_MAN_PATH_SAFE = false
C.PLACE_PILL_BEHIND_ONLY   = false
C.FOCUS_SPIKE_BASE_RULE = false
C.FOCUS_SPIKE_PILL_RULE = false
C.FOCUS_SPIKE_PAIR      = "off"
C.FOCUS_SPIKE_ENABLED   = false
C.PILL_PLACE_TURTLE     = false
C.PLACE_FRONT_FALLBACK  = false
C.STRATEGIC_PLACE_MIN_SCORE       = -1e9
C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = -1e9
PP.set_targets(0, 0, 1, 0, "test")             -- every pill is wanted as aggro
-- Front line between x = 127 (enemy, -30) and x = 128 (ours, +20).
cpf.influence_at = function(x) return (x < 128) and -30 or 20 end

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

local PILL = 3
local function worldB()
  local p = { id = PILL, mx = 131, my = 130, owner = "neutral", health = 15, in_tank = false }
  return { pills = { [PILL] = p }, bases = {}, pill_at = {}, base_at = {} }
end
local function infoB(tmx, tmy, carry)
  return { tankx = tmx * 256 + 128, tanky = tmy * 256 + 128,
           carried_pills = carry or 2, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 26, trees = 13, mines = 0, player_number = 1 }
end
local function evB(tmx, tmy, o)
  o = o or {}
  local st = { tick = 20945, perc = { enemy_tanks = {} },
               goal = { kind = o.kind or "attack_pill", target_id = PILL, mx = 131, my = 130,
                        substate = "approach", _blitz = true } }
  local ok, r = pcall(eval_pps, st, worldB(), infoB(tmx, tmy, o.carry), tmx, tmy, false, 26, nil)
  if not ok then print("    eval error: " .. tostring(r)); return nil end
  return r
end
local LIVE = { pill = PILL, cmdr = 1, live = true, open = true }

print("B1. attack_pill, no blitz window")
do
  WIN = nil
  C.STRATEGIC_PLACE_DURING_ATTACK_PILL = false
  check("knob off: nil (old early return)", evB(132, 114) == nil)
  C.STRATEGIC_PLACE_DURING_ATTACK_PILL = true
  local r = evB(132, 114)
  check("knob on: place_pill_strategic row", r and r.goal and r.goal.kind == "place_pill_strategic",
        r and r.goal and r.goal.kind)
  check("knob on, carrying 0: nil", evB(132, 114, { carry = 0 }) == nil)
end

print("B2. attack_pill in a live blitz window on #3 (recorded t=20945)")
do
  WIN = LIVE
  C.BLITZ_NO_BUILD_ACTIVE = true
  C.STRATEGIC_PLACE_DURING_ATTACK_PILL = false
  LOG = {}
  check("knob off: nil", evB(132, 114) == nil)
  C.STRATEGIC_PLACE_DURING_ATTACK_PILL = true
  LOG = {}
  local r = evB(132, 114)                       -- 16.5 tiles from the pill
  check("knob on, tank 16 tiles out: row", r and r.goal and r.goal.kind == "place_pill_strategic",
        r and r.goal and r.goal.kind)
  check("  no PLACE_BLOCKED strategic_scan", logged("PLACE_BLOCKED t=%d+ site=strategic_scan") == nil,
        logged("PLACE_BLOCKED"))
  LOG = {}
  check("knob on, tank in fire range (131,124): nil", evB(131, 124) == nil)
  if HAS_PRINT2 then
    check("  PLACE_BLOCKED strategic_scan logged", logged("site=strategic_scan reason=blitz_active") ~= nil)
  end
end

print("B3. builder.place_tile_check (the set_mode net)")
do
  WIN = LIVE
  local st = { tick = 20945 }
  local w = worldB()
  C.STRATEGIC_PLACE_DURING_ATTACK_PILL = false
  check("knob off, far: blitz_active", B.place_tile_check(st, w, infoB(132, 114), 134, 112, 20945) == "blitz_active")
  C.STRATEGIC_PLACE_DURING_ATTACK_PILL = true
  check("knob on, far: nil", B.place_tile_check(st, w, infoB(132, 114), 134, 112, 20945) == nil)
  check("knob on, in range: blitz_active", B.place_tile_check(st, w, infoB(131, 124), 134, 112, 20945) == "blitz_active")
  check("knob on, far, no pill aboard: blitz_active",
        B.place_tile_check(st, w, infoB(132, 114, 0), 134, 112, 20945) == "blitz_active")
  check("exempt edge: exactly 8.0 tiles is in range",
        B.blitz_build_exempt(st, w, { tankx = (131 * 256 + 128), tanky = (122 * 256 + 128), carried_pills = 1 }, WIN) == false)
  check("exempt: 8.5 tiles out", B.blitz_build_exempt(st, w,
        { tankx = (131 * 256 + 128), tanky = (121 * 256 + 128) + 128, carried_pills = 1 }, WIN) == true)
  WIN = nil
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
