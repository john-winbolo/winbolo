-- =========================================================================
-- test_lgm_hull_track.lua — standalone unit tests (2026-12-05) for
-- C.LGM_SHELL_HULL_TRACK: danger.lgm_certain_death tests our hull where the
-- c-sim drives the tank on its nav path (danger.our_track), not where it
-- stands now.
--
-- The case is shakedown BCB bot0, brain tick 801 (debug session
-- 20261205_115959_1_shakedown_bcb, player0 jsonl): tank at (29837, 36815)
-- driving south, builder sent to farm (117,144), pill shell #33791 at
-- (29922, 36441), angle 131, life 13. The tank and builder positions below
-- are the ones the jsonl records for ticks 802..814. The shell hit the hull
-- at tick 814 (+13) and the blast killed the builder.
--
-- No engine: the c-sim is stubbed (wsim_*), and its track is the recorded
-- one (or a frozen one). The builder's walk is the recorded walk.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_lgm_hull_track.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end

-- brain.h values.
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0

-- Grass everywhere.
_G.get_terrain = function() return 7 end

-- The builder's recorded walk to (117,144): ticks 802..809, then he works
-- on that square (LGM_BUILD_TIME), so the walk is these 8 steps.
local BWALK = {
  29856, 36832, 29872, 36848, 29888, 36848, 29888, 36864,
  29904, 36864, 29920, 36880, 29936, 36880, 29952, 36896,
}
_G.cpf_lgm_walk_path_wu = function(sx, sy, dx, dy, bx, by, maxt, stuck, out)
  local n = #BWALK / 2
  for i = 1, #BWALK do out[i] = BWALK[i] end
  return n
end

-- Our tank, recorded at ticks 802..815 (sim ticks 1..14).
local TANK_X, TANK_Y = 29837, 36815
local MOVING = {
  29837, 36823, 29837, 36831, 29837, 36839, 29837, 36848, 29837, 36857,
  29837, 36866, 29837, 36875, 29837, 36885, 29837, 36895, 29837, 36905,
  29837, 36915, 29837, 36926, 29837, 36937, 29838, 36979,
}
local FROZEN = {}
for t = 1, 14 do FROZEN[2 * t - 1], FROZEN[2 * t] = TANK_X, TANK_Y end

-- c-sim stubs: count the runs, keep the path, give FAKE as the track.
local FAKE = MOVING
local RUNS, PATH = 0, nil
_G.wsim_clear = function() end
_G.wsim_add_pill = function() end
_G.wsim_add_tank = function() end
_G.wsim_set_path = function(p) PATH = p end
_G.wsim_run = function() RUNS = RUNS + 1; return {} end
_G.wsim_our_track = function(max, out)
  out = out or {}
  local n = math.min(max, #FAKE / 2)
  for i = 1, 2 * n do out[i] = FAKE[i] end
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

-- The tick 801 world. The nav chain is the PF_PATH of tick 800.
local CHAIN = { 116, 143, 116, 144, 117, 145, 118, 145, 119, 144, 120, 143,
                121, 143, 122, 143, 123, 143, 124, 142, 124, 141, 124, 140,
                125, 139 }
local state = { tick = 801, pf = { path_chain = CHAIN } }
local world = { pills = {}, pill_at = {}, base_at = {} }
local function shell(x, y, owner, life)
  return { type = OBJECT_SHOT, x = x, y = y, angle = 131, owner = owner,
           life = life, idnum = 131 * 256 + owner, info = OBJECT_NEUTRAL }
end
local info = { tankx = TANK_X, tanky = TANK_Y, player_number = 0,
               inboat = false, objects = { shell(29922, 36441, 255, 13) } }

local function fresh(tick, fake)
  state.tick = tick
  FAKE = fake
  RUNS, PATH = 0, nil
  for i = #LOG, 1, -1 do LOG[i] = nil end
  danger.reset_track()
  danger.set_track_state(state)
end

C.BUILDER_CERTAIN_DEATH_REWIND_MAX = 13

print("1. knob values")
check("LGM_SHELL_HULL_TRACK is on", C.LGM_SHELL_HULL_TRACK == true)
check("PRESETS.mast turns it off", C.PRESETS.mast.LGM_SHELL_HULL_TRACK == false)
check("PRESETS.keel turns it off", C.PRESETS.keel.LGM_SHELL_HULL_TRACK == false)
check("near test is 3 squares", C.LGM_SHELL_HULL_TRACK_NEAR_WU == 768)

print("2. tick 801, knob off: the tank stands still (the old answer)")
C.LGM_SHELL_HULL_TRACK = false
fresh(801, MOVING)
local h = danger.lgm_certain_death(world, info, 117, 144)
check("no kill: hull hit at +9 far from the builder", h == nil, h and h.how)
check("  no c-sim run", RUNS == 0, RUNS)

print("3. tick 801, knob on, frozen track: no kill")
C.LGM_SHELL_HULL_TRACK = true
fresh(801, FROZEN)
h = danger.lgm_certain_death(world, info, 117, 144)
check("no kill with a frozen track", h == nil, h and h.how)
check("  one c-sim run", RUNS == 1, RUNS)

print("4. tick 801, knob on, moving track: the send is held")
fresh(801, MOVING)
h = danger.lgm_certain_death(world, info, 117, 144)
check("certain death", h ~= nil)
check("  ends on our hull", h and h.how == "tank", h and h.how)
check("  at +13 (tick 814, as in the game)", h and h.t == 13, h and h.t)
check("  tracked", h and h.tracked == true)
check("  shell id 33791", h and h.shell_id == 33791, h and h.shell_id)
check("  hull point (29837,36937)", h and h.hull_x == 29837 and h.hull_y == 36937,
      h and string.format("(%s,%s)", tostring(h.hull_x), tostring(h.hull_y)))
check("  builder on (117,144) at (29952,36896)", h and h.lx == 29952 and h.ly == 36896,
      h and string.format("(%s,%s)", tostring(h.lx), tostring(h.ly)))
check("  one c-sim run", RUNS == 1, RUNS)
local line = LOG[#LOG] or ""
check("  LGM_HULL_TRACK log line", line:find("LGM_HULL_TRACK t=801", 1, true) ~= nil, line)
check("  names the shell, end tick, hull and builder",
      line:find("shell=#33791", 1, true) and line:find("end=+13t tank", 1, true)
      and line:find("hull=(29837,36937)", 1, true)
      and line:find("builder=(29952,36896)", 1, true), line)
print("    " .. line)
-- The sim drives from the square after the tank's own.
check("  sim path starts at (116,144)", PATH and PATH[1] == 116 and PATH[2] == 144,
      PATH and string.format("(%s,%s)", tostring(PATH[1]), tostring(PATH[2])))
check("  sim path keeps the chain order", PATH and PATH[3] == 117 and PATH[4] == 145)

print("5. one run per tick")
h = danger.lgm_certain_death(world, info, 117, 144)
check("second call, same tick: still held", h ~= nil and h.how == "tank")
check("  no second run", RUNS == 1, RUNS)
state.tick = 802
danger.lgm_certain_death(world, info, 117, 144)
check("next tick runs again", RUNS == 2, RUNS)

print("6. the shell ends far from the builder: the send goes ahead")
-- Life 5: it expires on tick 6 at about (29910, 36632); the tank is not
-- reached and the builder is at (29920, 36880), 248 away.
fresh(801, MOVING)
info.objects = { shell(29922, 36441, 255, 5) }
h = danger.lgm_certain_death(world, info, 117, 144)
check("no kill", h == nil, h and h.how)
check("  the track ran (shell near)", RUNS == 1, RUNS)

print("7. no c-sim run when it is not needed")
-- A shell 12 squares east, flying south: its path never comes near.
fresh(801, MOVING)
info.objects = { shell(29922 + 3072, 36441, 255, 13) }
h = danger.lgm_certain_death(world, info, 117, 144)
check("far shell: no kill", h == nil)
check("  no c-sim run", RUNS == 0, RUNS)
-- Our own shell near the tank does not hit our hull.
fresh(801, MOVING)
info.objects = { shell(29922, 36441, 0, 13) }
danger.lgm_certain_death(world, info, 117, 144)
check("our own shell: no c-sim run", RUNS == 0, RUNS)
-- No nav chain: the tank stands still.
fresh(801, MOVING)
state.pf.path_chain = nil
info.objects = { shell(29922, 36441, 255, 13) }
h = danger.lgm_certain_death(world, info, 117, 144)
check("no chain: no run, frozen answer (no kill)", h == nil and RUNS == 0, RUNS)
state.pf.path_chain = CHAIN
-- A chain the tank has left (more than 2 squares away): frozen.
fresh(801, MOVING)
state.pf.path_chain = { 130, 130, 131, 130 }
h = danger.lgm_certain_death(world, info, 117, 144)
check("stale chain: no run, frozen answer (no kill)", h == nil and RUNS == 0, RUNS)
state.pf.path_chain = CHAIN

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
