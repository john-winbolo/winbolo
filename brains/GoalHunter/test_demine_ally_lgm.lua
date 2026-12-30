-- =========================================================================
-- test_demine_ally_lgm.lua: kill_mine leaves a mine alone while a teammate's
-- builder is close to it (C.DEMINE_ALLY_LGM_TILES, demine.lua).
--   * ally_lgm_near on its own: edge distance, knob 0 = no check;
--   * M.update pops an active kill_mine when a builder comes close, gives the
--     old goal back and looks again after 50 ticks (1 s); a far builder or
--     knob 0 leaves the goal in place.
--   * a mine this bot or a teammate laid is left alone
--     (C.DEMINE_SKIP_TEAM_MINES): the layer comes with EVENT_MINE_VISIBLE and
--     is forgotten when the mine is gone.
-- No engine. Run from this directory with the LuaJIT built beside the game:
--   ../../build-xc/_deps/luajit_src-src/src/luajit.exe test_demine_ally_lgm.lua
-- =========================================================================
package.path = "./?.lua;" .. package.path

_G.print2 = _G.print2 or function() end
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x80
_G.BRAIN_DEBUG_MODE = false
local MINED = true
_G.get_terrain = function() return MINED and 0x87 or 0x07 end

local C = require("constants")
local D = require("demine")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

local MX, MY = 110, 126
local function near(ax, ay)
  return D._ally_lgm_near({ perc = { allied_lgm_positions = { { mx = ax, my = ay } } } }, MX, MY)
end

print("ally_lgm_near")
check("knob default is 2", C.DEMINE_ALLY_LGM_TILES == 2, C.DEMINE_ALLY_LGM_TILES)
check("builder one square away (the Lee case)", near(109, 125) == true)
check("builder two squares away", near(112, 124) == true)
check("builder three squares away", near(113, 126) == false)
check("no perception yet", D._ally_lgm_near({}, MX, MY) == false)

local function update(ax, ay, age)
  local saved = { kind = "capture_base", mx = 90, my = 90 }
  local st = { tick = 1000, pf = {}, _demine_saved = saved,
               perc = { allied_lgm_positions = { { mx = ax, my = ay } } },
               goal = { kind = "kill_mine", mx = MX, my = MY, _push_tick = 1000 - (age or 10) } }
  D.update(st, {}, { shells = 20, tankx = 108 * 256, tanky = 128 * 256 })
  return st, saved, (st._demine_cooldown or {})[MY * 256 + MX]
end

print("active kill_mine")
local st, saved, cd = update(109, 125)
check("builder close: old goal is back", st.goal == saved, st.goal.kind)
check("builder close: look again in 50 ticks", cd == 1050, cd)
st = update(120, 126)
check("builder far: keeps kill_mine", st.goal.kind == "kill_mine", st.goal.kind)
st, saved, cd = update(120, 126, 151)
check("timeout still waits 500 ticks", st.goal == saved and cd == 1500, cd)
MINED = false
st, saved, cd = update(109, 125)
check("mine gone: old goal back, no cooldown", st.goal == saved and cd == nil, cd)
MINED = true
C.DEMINE_ALLY_LGM_TILES = 0
st = update(109, 125)
check("knob 0: old rule, keeps kill_mine", st.goal.kind == "kill_mine", st.goal.kind)

C.DEMINE_ALLY_LGM_TILES = 2

print("team mines")
_G.EVENT_MINE_VISIBLE = 17
local W = require("world")
local K = MY * 256 + MX
local me = { player_number = 13, allies = 0x2038 }   -- 3, 4, 5 and 13, as Lee's
local function laid(layer)
  local s = { tick = 1000 }
  W.process_events({ pills = {}, bases = {} },
                   { events = { { type = 17, data = { MX, MY, layer } } } }, s)
  return s
end
check("knob default is true", C.DEMINE_SKIP_TEAM_MINES == true)
check("teammate's builder laid it", D._team_mine(laid(3), me, K) == true)
check("teammate's tank laid it (bit 7)", D._team_mine(laid(0x84), me, K) == true)
check("this bot laid it", D._team_mine(laid(13), me, K) == true)
check("an enemy tank laid it", D._team_mine(laid(0x81), me, K) == false)
check("layer not known (0x7F)", D._team_mine(laid(0xFF), me, K) == false)
check("mine we were not told of", D._team_mine({}, me, K) == false)
local s = laid(3)
MINED = false
D._prune_mine_layers(s, 1050)
check("new note is kept before the map shows it", D._team_mine(s, me, K) == true)
D._prune_mine_layers(s, 1101)
check("gone mine is forgotten", D._team_mine(s, me, K) == false)
MINED = true
s = laid(3)
D._prune_mine_layers(s, 5000)
check("live mine is remembered", D._team_mine(s, me, K) == true)
C.DEMINE_SKIP_TEAM_MINES = false
check("knob off: old rule", D._team_mine(laid(3), me, K) == false)

print(string.format("%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
