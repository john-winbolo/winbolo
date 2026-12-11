-- =========================================================================
-- test_standoff_drive_pills.lua — unit tests (2026-12-07) for knob
-- C.STANDOFF_DRIVE_PILLS: a live pill on the drive line from the SETUP point
-- to the standoff blocks that line (attack.lua M.drive_line_blocked,
-- util.lua M.line_walk_tiles).
--
-- Recorded case (20261207_003915_1_shakedown_oil, bot1, t=19683): blitz
-- soldier s1 parked at its setup (142.85,137.53) for pill #3 (137,129).
-- Our live pill #6 on (141,136) sat between it and the standoff
-- (141.38,135.32). The blitz scan pick had no drive check, the terrain map
-- shows no pills, and the 0.5-step sampled walk skips (141,136) (corner clip).
--
-- Run from this directory:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_standoff_drive_pills.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end
package.loaded["print2"] = setmetatable({}, {
  __call  = function() end,
  __index = function() return function() end end,
})
_G.print2 = _G.print2 or function() end

local C = require("constants")
local U = require("util")
local A = require("attack")

local TILES = {}
U.ttype      = function(mx, my) return TILES[my * 256 + mx] or 4 end
U.ttype_peek = U.ttype

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

local function walk(a, b, c, d)
  local t = {}
  U.line_walk_tiles(a, b, c, d, function(x, y) t[#t + 1] = x .. "," .. y end)
  return table.concat(t, " ")
end

-- line_walk_tiles: every touched tile, in order.
check("recorded line visits (141,136)",
  walk(142.85, 137.53, 141.38, 135.32) == "142,137 142,136 141,136 141,135",
  walk(142.85, 137.53, 141.38, 135.32))
check("exact diagonal corner visits both side tiles",
  walk(0.5, 0.5, 2.5, 2.5) == "0,0 1,0 0,1 1,1 2,1 1,2 2,2", walk(0.5, 0.5, 2.5, 2.5))
check("straight west", walk(3.2, 1.5, 0.7, 1.5) == "3,1 2,1 1,1 0,1", walk(3.2, 1.5, 0.7, 1.5))
check("same tile", walk(5.1, 5.1, 5.9, 5.8) == "5,5", walk(5.1, 5.1, 5.9, 5.8))
local old = {}
U.line_walk(142.85, 137.53, 141.5, 135.5, function(x, y) old[#old + 1] = x .. "," .. y end)
check("sampled line_walk to the tile centre skips (141,136) (score_standoff bug)",
  not table.concat(old, " "):find("141,136"), table.concat(old, " "))

-- drive_line_blocked
local function world_with(pills)
  local w = { pill_at = {}, base_at = {} }
  for _, p in ipairs(pills) do
    local k = p.my * 256 + p.mx
    w.pill_at[k] = w.pill_at[k] or {}
    table.insert(w.pill_at[k], { pill = p })
  end
  return w
end
local w6 = world_with({ { id = 6, mx = 141, my = 136, health = 15, owner = "friendly" } })
local bl, bx, by, what = A.drive_line_blocked(w6, 142.85, 137.53, 141.38, 135.32, 141, 135)
check("live own pill #6 blocks", bl and bx == 141 and by == 136 and what == "pill#6", what)
local wd = world_with({ { id = 6, mx = 141, my = 136, health = 0, owner = "friendly" } })
check("dead pill does not block",
  not A.drive_line_blocked(wd, 142.85, 137.53, 141.38, 135.32, 141, 135))
local we = world_with({ { id = 3, mx = 141, my = 135, health = 15, owner = "hostile" } })
check("pill on the skipped standoff square does not count",
  not A.drive_line_blocked(we, 142.85, 137.53, 141.38, 135.32, 141, 135))
TILES[136 * 256 + 142] = C.T_BUILDING
local bw, _, _, ww = A.drive_line_blocked(world_with({}), 142.85, 137.53, 141.38, 135.32, 141, 135)
check("wall blocks", bw and ww == "wall", ww)
TILES[136 * 256 + 142] = nil
check("clear line", not A.drive_line_blocked(world_with({}), 142.85, 137.53, 141.38, 135.32, 141, 135))

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
