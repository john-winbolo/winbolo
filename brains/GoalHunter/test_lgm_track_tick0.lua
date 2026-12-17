-- =========================================================================
-- test_lgm_track_tick0.lua — standalone unit test (2026-12-15) for the
-- hvm14 brain crash "danger.lua:1655: bad argument #10 to 'format'
-- (number expected, got nil)" (games g14, g31, g33, g51, g54, g57;
-- traceback test <- fly_shell <- lgm_certain_death <- quick_repair).
--
-- With C.BUILDER_CERTAIN_DEATH_ENGINE_WALK on, fly_shell tests a shell
-- that runs out of life on its last move tick too: test(life, ...). A shell
-- with life 0 ends on errand tick 0. With our tank on a track
-- (C.LGM_SHELL_HULL_TRACK, trk_n > 0) the hull point for that tick was
-- TRACK[2 * 0 - 1] = TRACK[-1] = nil, and the LGM_HULL_TRACK log line's
-- string.format got nil. Errand tick 0 is now: the hull is where the tank
-- stands (danger.lua track_point).
--
-- No engine: the walk sim, the man speed and the c-sim are stubs.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_lgm_track_tick0.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end

_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0

-- Grass everywhere but the forest the builder farms.
local FMX, FMY = 131, 128
_G.get_terrain = function(mx, my)
  return (mx == FMX and my == FMY) and 5 or 7
end
_G.cpf_lgm_man_speed = function(mx, my)
  return (mx == FMX and my == FMY) and 8 or 16
end

-- The walk sim: 16 world units a tick straight east at the target.
_G.cpf_lgm_walk_path_wu = function(x, y, dmx, dmy, bx, by, maxt, stuck, out)
  local tx = dmx * 256 + 128
  local n = 0
  while n < maxt and x < tx - 16 do
    x = x + 16
    n = n + 1
    out[n * 2 - 1], out[n * 2] = x, y
  end
  return n
end
_G.cpf_lgm_walk_path = function(tmx, tmy, dmx, dmy, bx, by, maxt, stuck, out)
  return cpf_lgm_walk_path_wu(tmx * 256 + 128, tmy * 256 + 128, dmx, dmy,
                              bx, by, maxt, stuck, out)
end

-- Our tank on square (128,128), driving north 16 a tick (sim ticks 1..64).
local X, Y = 128 * 256 + 128, 128 * 256 + 128
local MOVING = {}
for t = 1, 64 do MOVING[2 * t - 1], MOVING[2 * t] = X, Y - 16 * t end

_G.wsim_clear = function() end
_G.wsim_add_pill = function() end
_G.wsim_add_tank = function() end
_G.wsim_set_path = function() end
_G.wsim_run = function() return {} end
_G.wsim_our_track = function(max, out)
  out = out or {}
  local n = math.min(max, #MOVING / 2)
  for i = 1, 2 * n do out[i] = MOVING[i] end
  return n, out
end

local C      = require("constants")
local danger = require("danger")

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

C.BUILDER_CERTAIN_DEATH_ENGINE_WALK = true
C.LGM_SHELL_HULL_TRACK = true

-- The nav chain north from the tank's square.
local state = { tick = 5000, pf = { path_chain = { 128, 128, 128, 127, 128, 126,
                                                   128, 125, 128, 124 } } }
local world = { pills = {}, pill_at = {}, base_at = {} }

-- A pill's shell (owner 255) on our tank, with no life left: it runs out
-- now, on errand tick 0, beside the builder at his start place.
local function info_with(life)
  return { tankx = X, tanky = Y, player_number = 0, inboat = false,
           rules = { lgm_build_ticks = 20, man_speed_refuel_base = 16 },
           objects = { { type = OBJECT_SHOT, x = X, y = Y, angle = 64,
                         owner = 255, life = life, idnum = 4351,
                         info = OBJECT_NEUTRAL } } }
end

local function run(life, job)
  danger.reset_track()
  danger.set_track_state(state)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local ok, h = pcall(danger.lgm_certain_death, world, info_with(life),
                      FMX, FMY, job)
  return ok, h
end

print("1. the track is in use (64 points)")
danger.reset_track()
danger.set_track_state(state)
local n = danger.our_track(world, info_with(0))
check("our_track gives 64 points", n == 64, n)

print("2. shell with life 0 on the tank, engine walk, farm send (hvm14 crash)")
local ok, h = run(0, "farm")
check("lgm_certain_death does not crash", ok, h)
check("  the send is refused (certain death)", ok and h ~= nil, h)
check("  at the shell's end of life", ok and h and h.how == "expiry",
      ok and h and h.how)
check("  on errand tick 0", ok and h and h.t == 0, ok and h and h.t)
check("  hull point is where the tank stands now",
      ok and h and h.hull_x == X and h.hull_y == Y,
      ok and h and string.format("(%s,%s)", tostring(h.hull_x), tostring(h.hull_y)))
if HAS_PRINT2 then
  check("  the LGM_HULL_TRACK line is logged",
        ok and LOG[#LOG] and LOG[#LOG]:find("LGM_HULL_TRACK", 1, true) ~= nil,
        LOG[#LOG])
end

print("3. same shell with life 1: the track's tick 1 (unchanged)")
ok, h = run(1, "farm")
check("lgm_certain_death does not crash", ok, h)
check("  refused", ok and h ~= nil, h)
check("  hull point is the track's tick 1 or the tank (tick 0 test)",
      ok and h and h.hull_x == X and (h.hull_y == Y or h.hull_y == Y - 16),
      ok and h and string.format("(%s,%s) t=%s", tostring(h.hull_x),
                                 tostring(h.hull_y), tostring(h.t)))

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
