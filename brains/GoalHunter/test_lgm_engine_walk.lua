-- =========================================================================
-- test_lgm_engine_walk.lua — standalone unit test (2026-12-10) for
-- C.BUILDER_CERTAIN_DEATH_ENGINE_WALK: danger.lgm_certain_death walks the
-- builder as lgm.c does (forest at its own speed, the rules' stand, the walk
-- home at the moving tank, in the tank only within 128 of it).
--
-- The case is helm100c_g016 bot0, brain tick 3253 (debug session
-- 20261209_235434_1_helm100c_g016, player0 jsonl): tank at (36244, 30802)
-- fleeing north, builder sent to farm the forest (142,120), pill shell #3583
-- at (35894, 32351), angle 13 (idnum 3583 = 13 << 8 | 255), life 50. The shell ran out at (36402, 30834)
-- and the server's builder check (log_BuilderCheck, frame 3330) tested him
-- at (36423, 30692): 143.5 from the blast, inside the 144 circle. The old
-- model had him back in the tank from tick +46 and let him go.
--
-- No engine: the walk sim, the man speed and the c-sim are stubs. The walk
-- sim stub walks like lgmMoveAway; the c-sim track is the recorded tank.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_lgm_engine_walk.lua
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

-- Grass everywhere but the forest the builder farms. TERR (sections 8+)
-- sets other squares: key my * 256 + mx -> { terrain, man speed }.
local FMX, FMY = 142, 120
local TERR = {}
_G.get_terrain = function(mx, my)
  local e = TERR[my * 256 + mx]
  if e then return e[1] end
  return (mx == FMX and my == FMY) and 5 or 7
end
_G.cpf_lgm_man_speed = function(mx, my)
  local e = TERR[my * 256 + mx]
  if e then return e[2] end
  return (mx == FMX and my == FMY) and 8 or 16
end

-- util.c utilCalcAngle / utilCalcDistance, for the walk sim stub.
local function calc_angle(x1, y1, x2, y2)
  local gx, gy = math.abs(x2 - x1), math.abs(y2 - y1)
  local a = math.atan(gx / gy)
  a = (a / (2.0 * 3.14159)) * 360.0
  a = (256.0 / 360.0) * a
  if x2 - x1 <= 0 and y2 - y1 <= 0 then a = 256.0 - a
  elseif x2 - x1 > 0 and y2 - y1 >= 0 then a = 128.0 - a
  elseif x2 - x1 <= 0 and y2 - y1 >= 0 then a = a + 128.0 end
  return a
end
local function rnd(v) return v >= 0 and math.floor(v + 0.5) or -math.floor(-v + 0.5) end
local function calc_dist(a, speed)
  a = a - 64
  if a < 0 then a = a + 256.0 end
  local r = (((360.0 / 256.0) * a) / 360.0) * (2.0 * 3.14159)
  return rnd(speed * math.cos(r)), rnd(speed * math.sin(r))
end

-- The walk sim (lgmTravelTicksCore): straight at the target centre, at the
-- square's man speed, and 16 (man_speed_blessed) on the blessed square
-- whatever it is. In within 16 on each axis.
local BLESS_ASKED
_G.cpf_lgm_walk_path_wu = function(x, y, dmx, dmy, bx, by, maxt, stuck, out)
  BLESS_ASKED = { bx, by }
  local tx, ty = dmx * 256 + 128, dmy * 256 + 128
  local n = 0
  while n < maxt do
    local mx, my = math.floor(x / 256), math.floor(y / 256)
    local sp = (mx == bx and my == by) and 16 or cpf_lgm_man_speed(mx, my)
    local ax, ay = calc_dist(calc_angle(x, y, tx, ty), sp)
    x, y = x + ax, y + ay
    n = n + 1
    out[n * 2 - 1], out[n * 2] = x, y
    if math.abs(x - tx) <= 16 and math.abs(y - ty) <= 16 then break end
  end
  return n
end

-- Our tank, recorded at brain ticks 3254..3317 (sim ticks 1..64).
local TANK_X, TANK_Y = 36244, 30802
local MOVING = {
  36244, 30786, 36244, 30770, 36244, 30754, 36244, 30738, 36244, 30722,
  36244, 30706, 36244, 30690, 36244, 30674, 36244, 30658, 36244, 30642,
  36244, 30626, 36244, 30610, 36244, 30594, 36244, 30578, 36244, 30562,
  36244, 30546, 36244, 30530, 36244, 30514, 36244, 30498, 36244, 30482,
  36244, 30466, 36244, 30450, 36244, 30434, 36244, 30418, 36244, 30402,
  36244, 30386, 36244, 30370, 36244, 30354, 36244, 30338, 36244, 30322,
  36244, 30306, 36244, 30290, 36244, 30274, 36244, 30258, 36244, 30242,
  36244, 30226, 36244, 30210, 36244, 30194, 36244, 30179, 36244, 30164,
  36244, 30149, 36244, 30134, 36244, 30120, 36244, 30106, 36244, 30092,
  36244, 30078, 36249, 30066, 36254, 30054, 36259, 30042, 36264, 30030,
  36269, 30019, 36274, 30008, 36279, 29997, 36284, 29986, 36293, 29977,
  36302, 29968, 36310, 29960, 36319, 29951, 36327, 29943, 36335, 29935,
  36343, 29927, 36351, 29919, 36359, 29911, 36367, 29903,
}

-- The old gate's walk sim call: from the tank square's centre.
_G.cpf_lgm_walk_path = function(tmx, tmy, dmx, dmy, bx, by, maxt, stuck, out)
  return cpf_lgm_walk_path_wu(tmx * 256 + 128, tmy * 256 + 128, dmx, dmy,
                              bx, by, maxt, stuck, out)
end

local FAKE = MOVING
_G.wsim_clear = function() end
_G.wsim_add_pill = function() end
_G.wsim_add_tank = function() end
_G.wsim_set_path = function() end
_G.wsim_set_real_speed = function() end
_G.wsim_run = function() return {} end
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

-- The nav chain north from the tank's square (141,120).
local state = { tick = 3253, pf = { path_chain = { 141, 120, 141, 119, 141, 118,
                                                   141, 117, 141, 116, 141, 115 } } }
local world = { pills = {}, pill_at = {}, base_at = {} }
local info = { tankx = TANK_X, tanky = TANK_Y, player_number = 0, inboat = false,
               rules = { lgm_build_ticks = 20, man_speed_refuel_base = 16 },
               objects = { { type = OBJECT_SHOT, x = 35894, y = 32351, angle = 13,
                             owner = 255, life = 50, idnum = 3583,
                             info = OBJECT_NEUTRAL } } }

local function run(knob, chain, job)
  C.BUILDER_CERTAIN_DEATH_ENGINE_WALK = knob
  state.pf.path_chain = chain
  danger.reset_track()
  danger.set_track_state(state)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  return danger.lgm_certain_death(world, info, FMX, FMY, job)
end

-- The same send through lgm_shell_gate.
local function run_gate(knob, chain, job)
  C.BUILDER_CERTAIN_DEATH_ENGINE_WALK = knob
  C.BUILDER_POOL_SHELL_GATE = true
  state.pf.path_chain = chain
  danger.reset_track()
  danger.set_track_state(state)
  return danger.lgm_shell_gate(world, info, FMX, FMY, job)
end

print("1. knob values")
check("BUILDER_CERTAIN_DEATH_ENGINE_WALK is on", C.BUILDER_CERTAIN_DEATH_ENGINE_WALK == true)
check("PRESETS.mast turns it off", C.PRESETS.mast.BUILDER_CERTAIN_DEATH_ENGINE_WALK == false)
check("PRESETS.keel turns it off", C.PRESETS.keel.BUILDER_CERTAIN_DEATH_ENGINE_WALK == false)

local CHAIN = state.pf.path_chain

print("2. helm100c_g016 tick 3253, knob on, tank on its nav path")
local h = run(true, CHAIN)
check("farm on (142,120) refused (certain death)", h ~= nil)
check("  the forest is not blessed (walks it at 8)",
      BLESS_ASKED and BLESS_ASKED[1] == 0 and BLESS_ASKED[2] == 0,
      BLESS_ASKED and (BLESS_ASKED[1] .. "," .. BLESS_ASKED[2]))
check("  the shell's end of life", h and h.how == "expiry", h and h.how)
-- +50 is the shell's last move: the server tested him there (143.5 from
-- the blast). On +51 the model has him 158 away, outside the circle.
check("  on tick +50 (the last move tick)", h and h.t == 50, h and h.t)
check("  walk out 20 ticks (the real one: 20)", h and h.walk_n == 20, h and h.walk_n)
check("  walk home at the tank's track", h and h.home == "track", h and h.home)
local d = h and math.sqrt((h.lx - 36423) ^ 2 + (h.ly - 30692) ^ 2)
check("  builder within 24 of the server's tested place (36423, 30692)",
      d and d < 24, d)
danger.log_certain_death(3253, "on_path_farm", FMX, FMY, h or {})
if HAS_PRINT2 then
  check("  log line names walk_home=track",
        LOG[#LOG] and LOG[#LOG]:find("walk_home=track", 1, true) ~= nil, LOG[#LOG])
end

print("3. same send, knob off (the old walk)")
h = run(false, CHAIN)
check("not refused (the old miss)", h == nil, h and h.how)
check("  the walk sim blessed the forest", BLESS_ASKED and BLESS_ASKED[1] == FMX,
      BLESS_ASKED and BLESS_ASKED[1])

print("4. knob on, no nav path: the tank stands still")
h = run(true, {})
-- Walking home to a still tank he is in within 128 by about +46: no kill.
check("not refused (he reaches the still tank first)", h == nil, h and h.how)

-- -------------------------------------------------------------------------
-- Sections 5+ (2026-12-10, later): the job kind, the job's change to the
-- target square from his arrival tick (lgm.c lgmMoveAway calls lgmDoWork on
-- arrival, before the stand; lgmCheckNewRequest makes a road, wall or pill
-- order on a forest a farm), the one stand time for every job
-- (rules.lgm_build_ticks), and lgm_shell_gate with the same walk.
-- -------------------------------------------------------------------------
local G016_OBJ = info.objects
local KEY = FMY * 256 + FMX
local CX, CY = FMX * 256 + 128, FMY * 256 + 128

-- A pill shell flying south down the target column that is inside the
-- target square first on tick T, and runs out `life` ticks from now (far
-- past the square: 193 or more south of its middle, outside the circle).
local function shell_south(T, life)
  info.objects = { { type = OBJECT_SHOT, x = CX, y = CY - 128 + 1 - T * 32,
                     angle = 128, owner = 255, life = life, idnum = 9,
                     info = OBJECT_NEUTRAL } }
end

local function hit_str(hh)
  if not hh then return "nil" end
  return string.format("%s +%d job=%s", tostring(hh.how), hh.t or -1, tostring(hh.job))
end

print("5. helm100c_g016 tick 3253, knob on, the job named")
info.objects = G016_OBJ
h = run(true, CHAIN, "farm")
check("farm: refused as with no job named (expiry, +50)",
      h and h.how == "expiry" and h.t == 50 and h.job == "farm", hit_str(h))
danger.log_certain_death(3253, "pool:farm", FMX, FMY, h or {})
if HAS_PRINT2 then
  check("  log line names job=farm",
        LOG[#LOG] and LOG[#LOG]:find("job=farm", 1, true) ~= nil, LOG[#LOG])
end
h = run(true, CHAIN, "wall")
check("wall on a forest is a farm (lgmCheckNewRequest): same refusal",
      h and h.how == "expiry" and h.t == 50 and h.job == "farm", hit_str(h))
h = run(true, CHAIN, "road")
check("road on a forest is a farm too", h and h.job == "farm", hit_str(h))

print("6. forest target, a shell crosses it on tick 26 (he arrives on 20, stands to 40)")
shell_south(26, 36)
h = run(true, {}, "farm")
check("farm: the forest is grass from his arrival, the shell flies over",
      h == nil, hit_str(h))
h = run(true, {}, "wall")
check("wall (a farm on a forest): flies over", h == nil, hit_str(h))
h = run(true, {}, "mine")
check("mine: the tree stays and stops the shell on his square",
      h and h.how == "terrain" and h.t == 26 and h.job == "mine", hit_str(h))
h = run(true, {}, nil)
check("no job named: the old engine walk (forest until the stand ends)",
      h and h.how == "terrain" and h.t == 26, hit_str(h))
h = run(false, {}, "farm")
check("knob off: the old walk, the forest stops it", h and h.how == "terrain", hit_str(h))

print("7. the farm's tree goes on his arrival tick, not before")
shell_south(19, 29)
h = run(true, {}, "farm")
check("shell in the square on +19 (before arrival): the tree stops it",
      h and h.how == "terrain" and h.t == 19, hit_str(h))
shell_south(20, 30)
h = run(true, {}, "farm")
check("shell in the square on +20 (the arrival tick): flies over", h == nil, hit_str(h))

print("8. grass target: a wall is a building from his arrival")
TERR[KEY] = { 7, 16 }
shell_south(20, 30)
h = run(true, {}, "wall")
check("wall: the new building stops the shell on his square",
      h and h.how == "wall" and h.job == "wall", hit_str(h))
h = run(true, {}, "farm")
check("farm on grass: nothing to farm, the shell flies over", h == nil, hit_str(h))
h = run(true, {}, nil)
check("no job named: grass, flies over", h == nil, hit_str(h))

print("9. a dead pill on grass: a repair makes it live from his arrival")
world.pill_at[KEY] = { { pill = { health = 0, mx = FMX, my = FMY } } }
h = run(true, {}, "repair")
check("repair: the live pill stops the shell on his square",
      h and h.how == "pill" and h.job == "repair", hit_str(h))
h = run(true, {}, "rebuild")
check("rebuild (the pool's name) is a repair", h and h.job == "repair", hit_str(h))
h = run(true, {}, "pill")
check("pill on a pill is a repair", h and h.job == "repair", hit_str(h))
h = run(true, {}, nil)
check("no job named: the dead pill stops nothing", h == nil, hit_str(h))
world.pill_at[KEY] = nil

print("10. one stand time for every job: rules.lgm_build_ticks")
-- Mine on the forest: he arrives on 20. The shell is in the square on +60.
TERR[KEY] = nil
shell_south(60, 63)
info.rules.lgm_build_ticks = 20
h = run(true, {}, "mine")
check("mine, stand 20: he left the square before +60", h == nil, hit_str(h))
info.rules.lgm_build_ticks = 45
h = run(true, {}, "mine")
check("mine, stand 45: he stands on it at +60", h and h.how == "terrain" and h.t == 60, hit_str(h))
-- A repair on a dead pill on grass: he arrives sooner (grass).
TERR[KEY] = { 7, 16 }
world.pill_at[KEY] = { { pill = { health = 0, mx = FMX, my = FMY } } }
shell_south(45, 48)
info.rules.lgm_build_ticks = 20
h = run(true, {}, "repair")
check("repair, stand 20: he left the square before +45", h == nil, hit_str(h))
info.rules.lgm_build_ticks = 45
h = run(true, {}, "repair")
check("repair, stand 45: he stands on it at +45", h and h.how == "pill" and h.t == 45, hit_str(h))
world.pill_at[KEY] = nil
TERR[KEY] = nil
info.rules.lgm_build_ticks = 20

print("11. lgm_shell_gate agrees (knob on), and keeps its old answer (knob off)")
info.objects = G016_OBJ
local cd = run(true, CHAIN, "farm")
local gh = run_gate(true, CHAIN, "farm")
check("g016 farm: the gate refuses too", gh ~= nil, hit_str(gh))
check("  on the same tick, the same ending",
      gh and cd and gh.t == cd.t and gh.how == cd.how,
      gh and string.format("%s +%d", gh.how, gh.t))
check("  with him in the same place",
      gh and cd and gh.lx == cd.lx and gh.ly == cd.ly,
      gh and string.format("(%s,%s)", tostring(gh.lx), tostring(gh.ly)))
check("  walk home at the tank's track", gh and gh.home == "track", gh and gh.home)
gh = run_gate(false, CHAIN, "farm")
check("g016 knob off: the old gate lets him go", gh == nil, hit_str(gh))
shell_south(26, 36)
for _, job in ipairs({ "farm", "mine" }) do
  local a = run(true, {}, job)
  local b = run_gate(true, {}, job)
  check(string.format("forest crossed on +26, %s: gate and certain death agree", job),
        (a == nil) == (b == nil), hit_str(a) .. " / " .. hit_str(b))
end
gh = run_gate(false, {}, "farm")
check("knob off: the old gate refuses (tree, walk sim's stand)", gh and gh.how == "wall", hit_str(gh))
info.objects = G016_OBJ

C.BUILDER_CERTAIN_DEATH_ENGINE_WALK = true
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
