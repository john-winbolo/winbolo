-- =========================================================================
-- test_defend_alarm_ally_shell.lua -- standalone unit tests (2026-12-11)
-- for C.DEFEND_ALARM_ALLY_SHELL_EXEMPT: an ally's shell that hits a team
-- pill is not an enemy hit for the defend alarm, also when pill strays are
-- near the pill at the time.
-- Case: 20261211_084947_1_hvm1211_g06 bot3 t=22487 (brain tick):
--   our pill #14 (131,131) hp 15; hostile pill #4 (140,136) shoots at
--   ally bot2, its strays (NEUTRAL label, info 2) pass near #14; bot2's
--   HAUL_SHELL (friendly, info 0) hits #14 at t=22487 (hp 15 -> 14).
--   The ally stamp (_ally_heat_tick) was live: HEAT_SUPPRESS ... ally=true.
--   Old: PILL_HIT_SRC src=tank via=shell -> the hit went into the alarm
--   ring -> DEFEND_ALARM_ON t=22591 level=FULL.
-- The log has tiles only, so the stray's exact back-ray is not known. The
-- test stray flies heading 240 from (134,132): its back-ray misses pill #4
-- by about 4 tiles, as the real one missed (it read as "tank").
--   1. knobs and presets.
--   2. shell_source_class: a NEUTRAL shell never reads "tank" (knob on);
--      a HOSTILE (tank) shell still does.
--   3. perception.update on the t=22487 case: with the knob on, no alarm
--      hit; with it off (the old rule), one "tank" hit.
--   4. a real enemy tank shell near the pill with the ally stamp live:
--      still an alarm hit (knob on and off).
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_defend_alarm_ally_shell.lua
-- Against older sources (to show the test fails there):
--   <luajit> test_defend_alarm_ally_shell.lua src=<dir with the old .lua files>
-- =========================================================================

local SRC
for _, a in ipairs(arg or {}) do
  local v = a:match("^src=(.+)$")
  if v then SRC = v end
end
package.path = (SRC and (SRC .. "/?.lua;") or "") .. "./?.lua;" .. package.path

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end },
  { __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })
_G.print2 = function(s) LOG[#LOG + 1] = tostring(s) end

if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end

_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.BUILDMODE_FARM, _G.BUILDMODE_PBOX = 1, 3
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end   -- grass everywhere
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
-- Every engine pathfinder call (cpf_*) is a no-op that answers nil.
setmetatable(_G, { __index = function(_, k)
  if type(k) == "string" and k:match("^cpf_") then
    return function() return nil end
  end
end })

local C      = require("constants")
local U      = require("util")
local danger = require("danger")
local threat = require("threat")
local PP     = require("pill_portfolio")
local AS     = require("ally_state")
local PERC   = require("perception")

U.ttype = function() return C.T_GRASS end
danger.update_fire_clock      = function() end
danger.tank_fire_age          = function() return nil end
danger.lgm_shell_gate         = function() return nil end
danger.lgm_certain_death      = function() return nil end
danger.log_certain_death      = function() end
danger.lgm_path_safe_enhanced = function() return true end
danger.danger_at              = function() return 0 end
threat.at          = function() return 0 end
PP.on_front_line   = function() return false end
AS.init()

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

-- A shell at tile (mx, my) centre. info: 0 friendly, 1 hostile, 2 neutral.
local function shell(mx, my, dir, info)
  return { type = OBJECT_SHOT, x = mx * 256 + 128, y = my * 256 + 128,
           direction = dir, angle = dir, life = 30, info = info }
end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs")
check("DEFEND_ALARM_ALLY_SHELL_EXEMPT default true",
      C.DEFEND_ALARM_ALLY_SHELL_EXEMPT == true, C.DEFEND_ALARM_ALLY_SHELL_EXEMPT)
check("keel off", C.PRESETS.keel.DEFEND_ALARM_ALLY_SHELL_EXEMPT == false,
      C.PRESETS.keel.DEFEND_ALARM_ALLY_SHELL_EXEMPT)
check("mast off", C.PRESETS.mast.DEFEND_ALARM_ALLY_SHELL_EXEMPT == false,
      C.PRESETS.mast.DEFEND_ALARM_ALLY_SHELL_EXEMPT)
do
  local ok, PR = pcall(require, "pool_render")
  local seen = {}
  if ok and PR.C_NAMES then
    for _, n in ipairs(PR.C_NAMES) do seen[n] = true end
  end
  check("C_NAMES has DEFEND_ALARM_ALLY_SHELL_EXEMPT", seen.DEFEND_ALARM_ALLY_SHELL_EXEMPT)
end
local KNOB0 = C.DEFEND_ALARM_ALLY_SHELL_EXEMPT

-- ── Fixture: g06 bot3 t=22487 ────────────────────────────────────────────
local function mk_world()
  local pills = {
    [14] = { mx = 131, my = 131, health = 15, owner = "friendly", anger = 0 },
    [4]  = { mx = 140, my = 136, health = 11, owner = "hostile",  anger = 0 },
    [5]  = { mx = 142, my = 136, health = 14, owner = "hostile",  anger = 0 },
    [15] = { mx = 134, my = 131, health = 0,  owner = "friendly", anger = 0 },
  }
  local world = { pills = pills, pill_at = {}, bases = {}, base_at = {} }
  for id, p in pairs(pills) do
    world.pill_at[p.my * 256 + p.mx] = { { pill = p, id = id } }
  end
  return world
end
local function mk_state(now)
  return { player_number = 3, tick = now, builder = { mode = "suppressed" },
           goal = { kind = "attack_base", mx = 130, my = 137 } }
end
local function mk_info(objects)
  return { tankx = 131 * 256 + 128, tanky = 135 * 256 + 128,
           trees = 4, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, carried_pills = 0, player_number = 3, shells = 27,
           reload = false, reload_ticks = 13, objects = objects or {} }
end

-- ── 2. shell_source_class ────────────────────────────────────────────────
print("2. shell_source_class")
do
  local w = mk_world()
  local stray = shell(134, 132, 240, 2)       -- back-ray misses pill #4
  local hostile = shell(134, 132, 240, 1)
  C.DEFEND_ALARM_ALLY_SHELL_EXEMPT = false
  local c0 = PERC.shell_source_class(w, stray)
  check("knob off: neutral stray, back-ray miss -> tank (old rule)", c0 == "tank", c0)
  C.DEFEND_ALARM_ALLY_SHELL_EXEMPT = true
  local c1, b1 = PERC.shell_source_class(w, stray)
  check("knob on: neutral stray -> epill (nearest hostile pill in range)",
        c1 == "epill" and b1 == 4, tostring(c1) .. " " .. tostring(b1))
  local c2 = PERC.shell_source_class(w, hostile)
  check("knob on: hostile-labelled shell, back-ray miss -> tank", c2 == "tank", c2)
  local far = shell(100, 100, 240, 2)
  local c3 = PERC.shell_source_class(w, far)
  check("knob on: neutral shell with no pill in range -> npill", c3 == "npill", c3)
  C.DEFEND_ALARM_ALLY_SHELL_EXEMPT = KNOB0
end

-- ── 3/4. perception.update over the hit ──────────────────────────────────
-- t=22479: the stray (and a second one) near #14 -> the source log.
-- t=22487: #14 hp 15 -> 14 (world.lua's stamp: last_hit_tick), the ally
-- shell is gone (it hit). _ally_heat_tick 22400 (live, < 150 ago).
local function run(knob, stray_info)
  C.DEFEND_ALARM_ALLY_SHELL_EXEMPT = knob
  C.DEFEND_ALARM_HEAT = true
  C.DEFEND_ALARM_MODE = true
  LOG = {}
  local w = mk_world()
  local p = w.pills[14]
  p._ally_heat_tick = 22400
  local objs = { shell(134, 132, 240, stray_info),
                 shell(133, 132, 208, 0) }        -- the ally shell, inbound
  local ok, err = pcall(PERC.update, mk_state(22479), w, mk_info(objs))
  if not ok then return nil, err end
  p.health = 14
  p.last_hit_tick = 22487
  ok, err = pcall(PERC.update, mk_state(22487), w, mk_info({}))
  if not ok then return nil, err end
  local n = p._alarm_hits and #p._alarm_hits or 0
  return n, p.last_hit_src, p.last_hit_src_how
end

print("3. t=22487: ally shell hit, neutral pill strays near")
do
  local n, src, how = run(true, 2)
  check("knob on: no alarm hit", n == 0,
        tostring(n) .. " " .. tostring(src) .. " " .. tostring(how))
  check("knob on: source is not tank", src ~= "tank", src)
  -- The print2 lines exist only in the debug sources (opt/ strips them).
  local seen, printed = false, false
  for _, l in ipairs(LOG) do
    if l:find("PILL_HIT_SRC", 1, true) then printed = true end
    if l:find("DEFEND_HEAT_SELF t=22487 pill@(131,131)", 1, true) then seen = true end
  end
  if printed then
    check("knob on: DEFEND_HEAT_SELF printed for the hit", seen)
  end
  local n0, src0 = run(false, 2)
  check("knob off: one tank alarm hit (the old rule)", n0 == 1 and src0 == "tank",
        tostring(n0) .. " " .. tostring(src0))
end

print("4. a real enemy tank shell near the pill, ally stamp live")
do
  local n, src = run(true, 1)
  check("knob on: still an alarm hit", n == 1 and src == "tank",
        tostring(n) .. " " .. tostring(src))
  local n0 = run(false, 1)
  check("knob off: an alarm hit", n0 == 1, n0)
end
C.DEFEND_ALARM_ALLY_SHELL_EXEMPT = KNOB0

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
