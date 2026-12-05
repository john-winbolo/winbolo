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
--   * soft trigger: a point beside a pill moves only after STALL_TICKS
--   * MAX_NUDGES per approach entry
-- No engine: terrain is a table, threat is stubbed.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_approach_nudge.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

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
  check("recorded: APPROACH_NUDGE logged", LOG[1] and LOG[1]:find("APPROACH_NUDGE", 1, true)
        and LOG[1]:find("why=pill#8_friendly", 1, true) and LOG[1]:find("trig=tile", 1, true), LOG[1])
  check("recorded: stall timer reset", g._approach_last_progress == 11375 and g._approach_last_dist == nil, "x")
  print("recorded new point: " .. string.format("(%.2f,%.2f)", g.approach_fx, g.approach_fy) .. "  " .. tostring(LOG[1]))
  -- A second tick does nothing.
  local again = AN.check(g, INFO, W, 11376, 119, 120)
  check("recorded: second tick no move", again == false, again)
end

-- Soft trigger: the point is on grass, 0.2 tile from the pill square.
do
  local g = { approach_fx = 125.5, approach_fy = 112.8, approach_mx = 125, approach_my = 112,
              standoff_fx = 124.2566, standoff_fy = 114.8313, _approach_last_progress = 1000 }
  -- Drive line from (125.5,112.8) to the standoff crosses the pill, but the
  -- soft trigger is the only way in: the point's own square is open.
  check("soft: not before STALL_TICKS", AN.check(g, INFO, W, 1000 + AN.STALL_TICKS - 1, 119, 120) == false
        and g.approach_fy == 112.8, g.approach_fy)
  check("soft: after STALL_TICKS", AN.check(g, INFO, W, 1000 + AN.STALL_TICKS, 119, 120) == true, g.approach_fy)
  check("soft: tank can centre there", AN.foot_blocked(W, INFO, g.approach_fx, g.approach_fy) == nil, "x")
end

-- MAX_NUDGES: nothing passes anywhere (all deep sea round a land point).
do
  for y = 100, 130 do for x = 110, 140 do TERRAIN[y * 256 + x] = C.T_DEEPSEA end end
  TERRAIN[113 * 256 + 125] = C.T_GRASS
  local g = recorded_goal()
  for t = 1, AN.MAX_NUDGES + 2 do AN.check(g, INFO, W, 11375 + t, 119, 120) end
  check("max nudges: counter capped", g._approach_nudges == AN.MAX_NUDGES, g._approach_nudges)
  check("max nudges: point kept", g.approach_fx == 125.88, g.approach_fx)
  TERRAIN = {}
end

print(string.format("test_approach_nudge: %d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
