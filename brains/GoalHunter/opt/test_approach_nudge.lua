-- =========================================================================
-- test_approach_nudge.lua -- standalone unit tests (2026-12-05) for
-- approach_nudge.lua (C.APPROACH_AVOID_BLOCKED_TILE):
--   * the knob is on by default and off in PRESETS.keel and PRESETS.mast
--   * blocked_reason: live pill (any owner), dead pill, building, deep sea
--     (boat / no boat), hostile base with armour, own base
--   * check, recorded case 20261205_155332_1_shakedown_chew bot1 t=11375:
--     the setup (125.88,113.26) on friendly pill #8 (125,113) moves to a
--     square a tank can centre on, with a clear drive line to the standoff
--   * knob off: nothing moves
--   * soft trigger: a point beside a pill moves only after STALL_TICKS and
--     only with the tank within NEAR_TILES of the point (a far tank that
--     stalls near a wall does not nudge; peer review PR #664)
--   * MAX_NUDGES per approach entry counts moves only; a failed pick does
--     not burn the count and is retried no sooner than RETRY_TICKS later
-- No engine: terrain is a table, threat is stubbed.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_approach_nudge.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local C = require("constants")
local TERRAIN = {}
_G.get_terrain = function(mx, my) return TERRAIN[my * 256 + mx] or C.T_GRASS end
_G.TERRAIN_MASK = _G.TERRAIN_MASK or 0x0F
_G.BRAIN_DEBUG_MODE = true
local LOG = {}
package.loaded["print2"] = function(s) LOG[#LOG + 1] = s end

local AN = require("approach_nudge")
AN.deps.ttype = function(mx, my) return TERRAIN[my * 256 + mx] or C.T_GRASS end
AN.deps.threat_at = function() return 0 end

local pass, fail = 0, 0
local function check(name, ok, got)
  if ok then pass = pass + 1 else fail = fail + 1; print("FAIL " .. name .. " got=" .. tostring(got)) end
end

local function mkworld(pills, bases)
  local w = { pill_at = {}, base_at = {}, pills = {} }
  for _, p in ipairs(pills or {}) do
    local k = p.my * 256 + p.mx
    w.pill_at[k] = w.pill_at[k] or {}
    w.pill_at[k][#w.pill_at[k] + 1] = { id = p.id, pill = p }
    w.pills[p.id] = p
  end
  for _, b in ipairs(bases or {}) do w.base_at[b.my * 256 + b.mx] = { base = b } end
  return w
end
local INFO = { player_number = 1, allies = 0x3, inboat = false }

-- Presets.
check("default on", C.APPROACH_AVOID_BLOCKED_TILE == true, C.APPROACH_AVOID_BLOCKED_TILE)
check("keel off", C.PRESETS.keel.APPROACH_AVOID_BLOCKED_TILE == false, C.PRESETS.keel.APPROACH_AVOID_BLOCKED_TILE)
check("mast off", C.PRESETS.mast.APPROACH_AVOID_BLOCKED_TILE == false, C.PRESETS.mast.APPROACH_AVOID_BLOCKED_TILE)
local found = false
for _, n in ipairs(require("pool_render").C_NAMES) do if n == "APPROACH_AVOID_BLOCKED_TILE" then found = true end end
check("pool_render C_NAMES lists the knob", found, found)

-- blocked_reason.
do
  local w = mkworld({ { id = 8, mx = 10, my = 10, owner = "friendly", health = 15 },
                      { id = 9, mx = 11, my = 10, owner = "hostile", health = 0 } },
                    { { mx = 12, my = 10, owner_player = 4, health = 5 },
                      { mx = 13, my = 10, owner_player = 0, health = 5 } })
  TERRAIN[20 * 256 + 20] = C.T_BUILDING
  TERRAIN[20 * 256 + 21] = C.T_DEEPSEA
  check("live friendly pill blocks", (AN.blocked_reason(w, INFO, 10, 10) or ""):find("pill#8") ~= nil,
        AN.blocked_reason(w, INFO, 10, 10))
  check("dead pill does not block", AN.blocked_reason(w, INFO, 11, 10) == nil, AN.blocked_reason(w, INFO, 11, 10))
  check("hostile armoured base blocks", AN.blocked_reason(w, INFO, 12, 10) == "hostile_base", AN.blocked_reason(w, INFO, 12, 10))
  check("allied base does not block", AN.blocked_reason(w, INFO, 13, 10) == nil, AN.blocked_reason(w, INFO, 13, 10))
  check("building blocks", AN.blocked_reason(w, INFO, 20, 20) == "building", AN.blocked_reason(w, INFO, 20, 20))
  check("deep sea blocks on land", AN.blocked_reason(w, INFO, 21, 20) == "deepsea", AN.blocked_reason(w, INFO, 21, 20))
  check("deep sea ok in a boat", AN.blocked_reason(w, { inboat = true }, 21, 20) == nil, "x")
  check("grass ok", AN.blocked_reason(w, INFO, 30, 30) == nil, "x")
  TERRAIN = {}
end

-- The recorded case.
local function recorded_goal()
  return { approach_fx = 125.88, approach_fy = 113.26, approach_mx = 125, approach_my = 113,
           standoff_fx = 124.2566, standoff_fy = 114.8313, standoff_mx = 124, standoff_my = 114,
           _approach_last_progress = 11375 }
end
local W = mkworld({ { id = 8, mx = 125, my = 113, owner = "friendly", health = 15 },
                    { id = 15, mx = 119, my = 120, owner = "hostile", health = 15 } })

do
  C.APPROACH_AVOID_BLOCKED_TILE = false
  local g = recorded_goal()
  check("knob off: no move", AN.check(g, INFO, W, 11375, 119, 120) == false
        and g.approach_fx == 125.88 and g.approach_mx == 125, g.approach_fx)
  C.APPROACH_AVOID_BLOCKED_TILE = true
end

do
  LOG = {}
  local g = recorded_goal()
  local moved = AN.check(g, INFO, W, 11375, 119, 120)
  check("recorded: moved", moved, moved)
  check("recorded: off the pill square", not (g.approach_mx == 125 and g.approach_my == 113),
        string.format("(%d,%d)", g.approach_mx, g.approach_my))
  check("recorded: tank can centre there", AN.foot_blocked(W, INFO, g.approach_fx, g.approach_fy) == nil,
        string.format("(%.2f,%.2f)", g.approach_fx, g.approach_fy))
  check("recorded: drive line clear", AN.line_blocked(W, INFO, g.approach_fx, g.approach_fy,
        g.standoff_fx, g.standoff_fy) == nil, "x")
  local dp = math.sqrt((g.approach_fx - 119.5) ^ 2 + (g.approach_fy - 120.5) ^ 2)
  check("recorded: still out of pill range", dp > C.PILL_FIRE_RANGE + 0.5, dp)
  local moved_by = math.sqrt((g.approach_fx - 125.88) ^ 2 + (g.approach_fy - 113.26) ^ 2)
  check("recorded: moved at most 2 tiles", moved_by <= 2.0, moved_by)
  if HAS_PRINT2 then
    check("recorded: APPROACH_NUDGE logged", LOG[1] and LOG[1]:find("APPROACH_NUDGE", 1, true)
          and LOG[1]:find("why=pill#8_friendly", 1, true) and LOG[1]:find("trig=tile", 1, true), LOG[1])
  end
  check("recorded: stall timer reset", g._approach_last_progress == 11375 and g._approach_last_dist == nil, "x")
  print("recorded new point: " .. string.format("(%.2f,%.2f)", g.approach_fx, g.approach_fy) .. "  " .. tostring(LOG[1]))
  -- A second tick does nothing.
  local again = AN.check(g, INFO, W, 11376, 119, 120)
  check("recorded: second tick no move", again == false, again)
end

-- Soft trigger: the point is on grass, 0.2 tile from the pill square.
local function tank_at(fx, fy)
  return { player_number = 1, allies = 0x3, inboat = false,
           tankx = math.floor(fx * 256), tanky = math.floor(fy * 256) }
end
local function soft_goal()
  return { approach_fx = 125.5, approach_fy = 112.8, approach_mx = 125, approach_my = 112,
           standoff_fx = 124.2566, standoff_fy = 114.8313, _approach_last_progress = 1000 }
end
do
  check("NEAR_TILES 1.5", AN.NEAR_TILES == 1.5, AN.NEAR_TILES)
  check("RETRY_TICKS 50", AN.RETRY_TICKS == 50, AN.RETRY_TICKS)
  local g = soft_goal()
  local near = tank_at(125.5, 112.0)   -- 0.8 tile from the point
  -- Drive line from (125.5,112.8) to the standoff crosses the pill, but the
  -- soft trigger is the only way in: the point's own square is open.
  check("soft: not before STALL_TICKS", AN.check(g, near, W, 1000 + AN.STALL_TICKS - 1, 119, 120) == false
        and g.approach_fy == 112.8, g.approach_fy)
  check("soft: after STALL_TICKS", AN.check(g, near, W, 1000 + AN.STALL_TICKS, 119, 120) == true, g.approach_fy)
  check("soft: tank can centre there", AN.foot_blocked(W, INFO, g.approach_fx, g.approach_fy) == nil, "x")
  check("soft: one move counted", g._approach_nudges == 1, g._approach_nudges)
end

-- Far tank stalled near a wall: no nudge (it never tried to stand there).
do
  LOG = {}
  local g = soft_goal()
  TERRAIN[106 * 256 + 125] = C.T_BUILDING   -- the wall the far tank sits by
  local far = tank_at(125.5, 107.0)          -- 5.8 tiles from the point
  check("far: no nudge after STALL_TICKS", AN.check(g, far, W, 1000 + AN.STALL_TICKS + 10, 119, 120) == false
        and g.approach_fx == 125.5 and g.approach_fy == 112.8, g.approach_fy)
  check("far: nothing counted", g._approach_nudges == nil, g._approach_nudges)
  check("far: nothing logged", #LOG == 0, LOG[1])
  local edge = tank_at(125.5, 112.8 - 1.6)   -- just past NEAR_TILES
  check("far: 1.6 tiles still no nudge", AN.check(g, edge, W, 1000 + AN.STALL_TICKS + 11, 119, 120) == false, "x")
  local inside = tank_at(125.5, 112.8 - 1.4)
  check("near: 1.4 tiles nudges", AN.check(g, inside, W, 1000 + AN.STALL_TICKS + 12, 119, 120) == true, "x")
  TERRAIN = {}
  -- No tank position: the soft trigger cannot judge, so it does not fire.
  local g2 = soft_goal()
  check("soft: no tank position, no nudge", AN.check(g2, INFO, W, 1000 + AN.STALL_TICKS, 119, 120) == false, "x")
end

-- Failed pick: nothing passes anywhere (all deep sea round a land point).
do
  for y = 100, 130 do for x = 110, 140 do TERRAIN[y * 256 + x] = C.T_DEEPSEA end end
  TERRAIN[113 * 256 + 125] = C.T_GRASS
  LOG = {}
  local g = recorded_goal()
  check("fail: no move", AN.check(g, INFO, W, 20000, 119, 120) == false and g.approach_fx == 125.88, g.approach_fx)
  check("fail: count not burned", g._approach_nudges == nil, g._approach_nudges)
  if HAS_PRINT2 then
    check("fail: one pick logged (new=none)", #LOG == 1 and LOG[1]:find("new=none", 1, true) ~= nil, LOG[1])
  end
  for t = 1, AN.RETRY_TICKS - 1 do AN.check(g, INFO, W, 20000 + t, 119, 120) end
  if HAS_PRINT2 then
    check("fail: no retry inside RETRY_TICKS", #LOG == 1, #LOG)
  end
  AN.check(g, INFO, W, 20000 + AN.RETRY_TICKS, 119, 120)
  if HAS_PRINT2 then
    check("fail: retry at RETRY_TICKS", #LOG == 2, #LOG)
  end
  check("fail: still not counted", g._approach_nudges == nil, g._approach_nudges)
  check("fail: point kept", g.approach_fx == 125.88, g.approach_fx)
  TERRAIN = {}
  -- Once the map opens up, the next retry moves the point and counts it.
  AN.check(g, INFO, W, 20000 + 2 * AN.RETRY_TICKS, 119, 120)
  check("fail then open: moved and counted 1", g._approach_nudges == 1 and g.approach_fx ~= 125.88,
        g._approach_nudges)
  check("fail then open: fail stamp cleared", g._approach_nudge_fail_tick == nil, g._approach_nudge_fail_tick)
end

-- MAX_NUDGES: each successful move counts; the point is put back on the
-- pill square each tick, and after MAX_NUDGES moves it stays.
do
  local g = recorded_goal()
  local moves = 0
  for t = 1, AN.MAX_NUDGES + 2 do
    g.approach_fx, g.approach_fy, g.approach_mx, g.approach_my = 125.88, 113.26, 125, 113
    if AN.check(g, INFO, W, 30000 + t, 119, 120) then moves = moves + 1 end
  end
  check("max nudges: moves capped", moves == AN.MAX_NUDGES, moves)
  check("max nudges: counter capped", g._approach_nudges == AN.MAX_NUDGES, g._approach_nudges)
  check("max nudges: point kept after the cap", g.approach_fx == 125.88, g.approach_fx)
end

print(string.format("test_approach_nudge: %d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
