-- =========================================================================
-- test_builder_certain_death.lua — standalone unit tests (2026-11-04) for
-- three knobs (constants.lua, "Builder sends: refuse only certain death"):
--   * C.BUILDER_SEND_CERTAIN_DEATH_ONLY: danger.lgm_certain_death against a
--     real shell list (a shell that ends on the builder; one that ends on
--     another tank, on a base, far away, or flies past him), the rewind
--     range C.BUILDER_CERTAIN_DEATH_REWIND_MAX (a tank's shell is a kill
--     when any r = 1 .. MAX kills; a pill's shell is r = 0), and every
--     builder.decide send site refuses on certain death, sends under fire
--     without it, and keeps the old fire checks with the knob off; the
--     walk starts where the engine puts the builder down (section 2c,
--     danger.lgm_start_pos, with the s206 t=1909 case); he is out at his
--     start place on the send tick (section 2d,
--     C.BUILDER_CERTAIN_DEATH_OUT_AT_SEND, the hvm1211 g06 t4455 case);
--     the hull track turns (section 2e, C.BUILDER_CERTAIN_DEATH_TURN_TRACK,
--     the hvm1211 g06 bot2 t9307 case);
--   * C.BUILDER_NO_IDLE_FARM_UNDER_FIRE: the on-path farm and the pool's
--     farm rows wait while under fire with trees at or above the minimum;
--     a needed harvest and a building job still go;
--   * C.BUILDER_FREE_COMBAT_GOALS: attack_tank, attack_base and a sea
--     capture_pill between its builder jobs free the builder.
-- No engine: terrain, the walk sim, the fire clock, the danger sample and
-- the builder pool's rung are stubs.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_builder_certain_death.lua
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
_G.BUILDMODE_FARM, _G.BUILDMODE_ROAD, _G.BUILDMODE_BUILD = 1, 2, 3
_G.BUILDMODE_PBOX, _G.BUILDMODE_MINE = 4, 5
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.KIND_NORMAL = 0
_G.cpf_estimate_tank_travel_ticks = function() return 50 end

-- Terrain: grass everywhere, plus what a test sets.
local GRASS = 7
local TER = {}
_G.get_terrain = function(mx, my) return TER[my * 256 + mx] or GRASS end

-- Walk sim: 16 world units a tick from the tank square's centre, along x
-- then y, written as the flat (x1, y1, x2, y2, ...) list the C sim gives.
_G.cpf_lgm_walk_path = function(sx, sy, dx, dy, bx, by, maxt, stuck, out)
  local x, y = sx * 256 + 128, sy * 256 + 128
  local tx, ty = dx * 256 + 128, dy * 256 + 128
  local n = 0
  while (x ~= tx or y ~= ty) and n < maxt do
    if x ~= tx then x = x + (tx > x and 16 or -16)
    else y = y + (ty > y and 16 or -16) end
    n = n + 1
    out[n * 2 - 1], out[n * 2] = x, y
  end
  return n
end
_G.cpf_lgm_travel_ticks_map = function(sx, sy, dx, dy)
  return (math.abs(sx - dx) + math.abs(sy - dy)) * 16
end

local C      = require("constants")
local U      = require("util")
local danger = require("danger")
local B      = require("builder")
local BP     = require("builder_pool")
local DM     = require("demine")

-- No blitz window, no blitz shot lines, no spike vote, no pill on a square.
local SQ = require("squad")
SQ.blitz_window = function() return nil end
SQ.blitz_shot_lines = function() return nil end
local FV = require("focus_vote")
FV.may_place = function() return true end
FV.note_reserve = function() end
require("pill_cover").pill_on_square = function() return nil end
require("cpathfinder").influence_at = function() return 1 end
-- The pool picks nothing: the decide() sites under test are below its rung.
BP.rung = function() return nil end

-- Fire clock and danger sample, set per test.
local FIRE_AGE, SAFE = nil, true
danger.tank_fire_age = function() return FIRE_AGE, FIRE_AGE and "hit" or nil end
danger.lgm_path_safe_enhanced = function() return SAFE end

-- The certain-death answer for the decide() tests: DEATH(mx, my) true means
-- a shell will kill the builder on that errand. The real model is tested in
-- section 2 through REAL.
local REAL = danger.lgm_certain_death
local DEATH = function() return false end
danger.lgm_certain_death = function(world, info, mx, my)
  if DEATH(mx, my) then
    return { t = 7, sx = 0, sy = 0, lx = 0, ly = 0, src = "p3", how = "tank",
             solid = false, walk_n = 3 }
  end
  return nil
end

local function has_logs()
  local f = io.open("danger.lua", "r")
  if not f then return false end
  local src = f:read("*a"); f:close()
  return src:find('"BUILDER_CERTAIN_DEATH t=', 1, true) ~= nil
end
local HAS_LOGS = has_logs()
local function log_has(pat)
  for i = 1, #LOG do if LOG[i]:find(pat) then return LOG[i] end end
  return nil
end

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

local function set_knobs(cd, farm, free)
  C.BUILDER_SEND_CERTAIN_DEATH_ONLY = cd
  C.BUILDER_NO_IDLE_FARM_UNDER_FIRE = farm
  C.BUILDER_FREE_COMBAT_GOALS = free
end

-- Tank at (100,100). A fresh state, world and info per test.
local TX, TY = 100, 100
local function mk(mode, trees)
  local info = { tankx = TX * 256 + 128, tanky = TY * 256 + 128,
                 man_status = C.LGM_INTANK, inboat = false,
                 trees = trees or 15, carried_pills = 0, speed = 0,
                 direction = 0, mines = 0, shells = 40, armour = 40,
                 player_number = 0, objects = {} }
  local state = { tick = 1000, goal = { kind = "none", mx = 0, my = 0 },
                  builder = { mode = mode or "infrastructure", need_trees = 0 },
                  pf = { next_mx = -1, next_my = -1, status = "idle" },
                  perc = { threat_at_tank = 0, pill_threats = {},
                           enemy_tanks = {} } }
  local world = { pills = {}, bases = {}, pill_at = {}, base_at = {} }
  return state, world, info
end
local function reset()
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  FIRE_AGE, SAFE = nil, true
  DEATH = function() return false end
end
local function death_at(x, y) return function(mx, my) return mx == x and my == y end end
local function always() return true end

-- A send site, run three ways: knob on with certain death (refused), knob on
-- under fire with no certain death (sent), knob off with the old fire check
-- failing (refused by the old check) and with certain death but a safe
-- sample (sent: the knob-off path does not ask the prediction).
local function site(name, setup, want_x, want_y, want_action, old_check)
  print(name)
  -- (a) knob on, certain death.
  reset(); set_knobs(true, true, true)
  local st, w, inf = mk()
  setup(st, w, inf)
  DEATH = always
  local cmd = B.decide(st, w, inf, st.tick)
  local nd = st._builder_no_dispatch
  check(name .. ": certain death -> no send", cmd == nil,
        cmd and string.format("%s@(%d,%d)", cmd.action, cmd.x, cmd.y))
  check(name .. ": bail shell_will_hit, site " .. name,
        nd and nd.why == "shell_will_hit" and nd.site == name,
        nd and (tostring(nd.why) .. "/" .. tostring(nd.site)))
  if HAS_LOGS then
    check(name .. ": one BUILDER_CERTAIN_DEATH line",
          log_has("^BUILDER_CERTAIN_DEATH t=1000 site=" .. name:gsub("_", "%%_") .. " dest=") ~= nil,
          LOG[1])
  end
  -- (b) knob on, heavy fire, no certain death: he goes.
  reset(); set_knobs(true, true, true)
  st, w, inf = mk()
  setup(st, w, inf)
  FIRE_AGE, SAFE = 5, false
  st.perc.threat_at_tank = 99
  cmd = B.decide(st, w, inf, st.tick)
  check(name .. ": under fire, no certain death -> sends",
        cmd and cmd.x == want_x and cmd.y == want_y and cmd.action == want_action,
        cmd and string.format("%s@(%d,%d)", cmd.action, cmd.x, cmd.y))
  -- (c) knob off: the old fire check refuses, the prediction is not asked.
  if old_check then
    reset(); set_knobs(false, false, false)
    st, w, inf = mk()
    setup(st, w, inf)
    SAFE = false
    cmd = B.decide(st, w, inf, st.tick)
    check(name .. ": knob off, unsafe sample -> no send (old check)", cmd == nil,
          cmd and string.format("%s@(%d,%d)", cmd.action, cmd.x, cmd.y))
  end
  reset(); set_knobs(false, false, false)
  st, w, inf = mk()
  setup(st, w, inf)
  DEATH = always
  cmd = B.decide(st, w, inf, st.tick)
  check(name .. ": knob off, certain death not asked -> sends",
        cmd and cmd.x == want_x and cmd.y == want_y and cmd.action == want_action,
        cmd and string.format("%s@(%d,%d)", cmd.action, cmd.x, cmd.y))
  set_knobs(true, true, true)
end

-- ── 1. knob values ───────────────────────────────────────────────────────
print("1. knobs")
check("BUILDER_SEND_CERTAIN_DEATH_ONLY default true", C.BUILDER_SEND_CERTAIN_DEATH_ONLY == true)
check("BUILDER_NO_IDLE_FARM_UNDER_FIRE default true", C.BUILDER_NO_IDLE_FARM_UNDER_FIRE == true)
check("BUILDER_FREE_COMBAT_GOALS default true", C.BUILDER_FREE_COMBAT_GOALS == true)
check("BUILDER_NO_IDLE_FARM_MIN_TREES = FARM_ENEMY_MIN_TREES",
      C.BUILDER_NO_IDLE_FARM_MIN_TREES == C.FARM_ENEMY_MIN_TREES, C.BUILDER_NO_IDLE_FARM_MIN_TREES)
local K = C.PRESETS.keel
check("KEEL: certain-death knob false", K.BUILDER_SEND_CERTAIN_DEATH_ONLY == false)
check("KEEL: idle-farm knob false", K.BUILDER_NO_IDLE_FARM_UNDER_FIRE == false)
check("KEEL: free-combat knob false", K.BUILDER_FREE_COMBAT_GOALS == false)
check("BUILDER_CERTAIN_DEATH_REWIND_MAX default 13", C.BUILDER_CERTAIN_DEATH_REWIND_MAX == 13,
      C.BUILDER_CERTAIN_DEATH_REWIND_MAX)
check("KEEL: rewind max 1", K.BUILDER_CERTAIN_DEATH_REWIND_MAX == 1,
      K.BUILDER_CERTAIN_DEATH_REWIND_MAX)
local REWIND_MAX_DEFAULT = C.BUILDER_CERTAIN_DEATH_REWIND_MAX

-- ── 2. the prediction (danger.lgm_certain_death, real) ───────────────────
-- Sections 2 and 2b run with no cpf_lgm_walk_path_wu, so the walk starts on
-- the tank square's centre (the older game's form); the start the engine
-- uses is section 2c.
-- Tank at (100,100) = world (25728, 25728); destination (103,100), so the
-- walk is 48 steps east at 16 a tick. A shell from square (104,100)'s centre
-- (26752) flying west (angle 192) at 32 a tick.
-- This section is the rewind-1 model (REWIND_MAX 1, KEEL's value); the
-- rewind range is section 2b.
print("2. prediction")
C.BUILDER_CERTAIN_DEATH_REWIND_MAX = 1
local WX = TX * 256 + 128
local function shot(x, y, angle, owner, life, hostile)
  return { type = OBJECT_SHOT, x = x, y = y, angle = angle, owner = owner,
           life = life, info = hostile and OBJECT_HOSTILE or 0 }
end
do
  reset()
  local st, w, inf = mk()
  check("no shells -> nil", REAL(w, inf, 103, 100) == nil)

  -- A pill's shell, life 20: it expires on tick 21 at x 26112. The builder
  -- is at 25728 + 16*21 = 26064 then (48 away; a pill shell has no rewind).
  inf.objects = { shot(26752, WX, 192, 255, 20) }
  local h = REAL(w, inf, 103, 100)
  check("pill shell expires on him -> certain death", h ~= nil)
  check("  ending expiry", h and h.how == "expiry", h and h.how)
  check("  at tick life + 1 (21)", h and h.t == 21, h and h.t)
  check("  from the pill", h and h.src == "pill", h and h.src)

  -- Life 5: it expires on tick 6 at 26592, he is at 25824 (768 away).
  inf.objects = { shot(26752, WX, 192, 255, 5) }
  check("shell expires far away -> nil", REAL(w, inf, 103, 100) == nil)

  -- Life unknown: no expiry ending; the shell flies on and ends on our tank
  -- (tick 29, x 25824) while he is at 26192.
  inf.objects = { shot(26752, WX, 192, 255, nil) }
  check("life unknown, ends on our tank far from him -> nil", REAL(w, inf, 103, 100) == nil)

  -- Flies through him: south along x 26368, on him at tick 40 (both at
  -- (26368, 25728)); no blast there. Expires on tick 61 at y 26368 while he
  -- stands on the target (26496, 25728).
  inf.objects = { shot(26368, WX - 1280, 128, 255, 60) }
  check("shell passes through him -> nil", REAL(w, inf, 103, 100) == nil)

  -- An enemy's shell (player 3), life 20: a tank's shell tests him one tick
  -- earlier (26048 at tick 20 vs the blast at 26112).
  inf.objects = { shot(26752, WX, 192, 3, 20, true) }
  h = REAL(w, inf, 103, 100)
  check("enemy shell expires on him -> certain death", h ~= nil and h.how == "expiry",
        h and h.how)
  check("  from p3", h and h.src == "p3", h and h.src)

  -- The same shell, with player 2's tank at (26560, 25728): it ends on that
  -- tank on tick 5 (x 26592), 800 from where he was on tick 4.
  inf.objects = { shot(26752, WX, 192, 3, 20, true),
                  { type = OBJECT_TANK, x = 26560, y = WX, idnum = 2, info = OBJECT_HOSTILE } }
  check("shell ends on another tank -> nil", REAL(w, inf, 103, 100) == nil)
  -- The shooter's own tank does not stop its shell.
  inf.objects = { shot(26752, WX, 192, 3, 20, true),
                  { type = OBJECT_TANK, x = 26560, y = WX, idnum = 3, info = OBJECT_HOSTILE } }
  h = REAL(w, inf, 103, 100)
  check("shooter's own tank does not stop it -> certain death", h ~= nil and h.how == "expiry",
        h and h.how)
  -- The other tank stops it beside him: player 2 at x 26000. The shell is
  -- inside its radius on tick 21 (x 26080); he was at 26048 on tick 20.
  inf.objects = { shot(26752, WX, 192, 3, 30, true),
                  { type = OBJECT_TANK, x = 26000, y = WX, idnum = 2, info = OBJECT_HOSTILE } }
  h = REAL(w, inf, 103, 100)
  check("shell ends on another tank beside him -> certain death",
        h ~= nil and h.how == "tank_p2", h and h.how)

  -- A base of ours on square (103,100): the enemy shell enters it on tick 5
  -- (26592). Armour seen 2 (x5 = 10 > base_hit_armour 4): it stops there,
  -- and a base square kills only a builder on it (he is on square 100).
  local function base(owner, health, ally_only)
    w.base_at = { [100 * 256 + 103] = { base = { owner = owner, health = health,
                                                  _ally_only = ally_only } } }
  end
  inf.objects = { shot(26752, WX, 192, 3, 20, true) }
  base("friendly", 2)
  check("our base stops the enemy shell -> nil", REAL(w, inf, 103, 100) == nil)
  base("friendly", 0)
  h = REAL(w, inf, 103, 100)
  check("our base at armour 0 lets it on -> certain death", h ~= nil and h.how == "expiry",
        h and h.how)
  base("friendly", 2, true)
  h = REAL(w, inf, 103, 100)
  check("a base known only from an ally's report is not used -> certain death",
        h ~= nil, h and h.how)
  -- A pill's shell never stops at a base.
  inf.objects = { shot(26752, WX, 192, 255, 20) }
  base("friendly", 2)
  h = REAL(w, inf, 103, 100)
  check("a pill's shell flies over a base -> certain death", h ~= nil, h and h.how)
  w.base_at = {}

  -- A wall on (103,100) where he works: a blast on a wall kills only a
  -- builder on that square. A pill's shell from (106,100) flying west hits
  -- the wall on tick 16 (x 26592); he is still walking (square 101).
  TER[100 * 256 + 103] = C.T_BUILDING
  inf.objects = { shot(106 * 256 + 128, WX, 192, 255, 40) }
  check("shell ends on a wall he is not on -> nil", REAL(w, inf, 103, 100) == nil)
  TER[100 * 256 + 103] = nil

  -- A forest or a boat stops every shell, and with
  -- C.BLAST_TERRAIN_SQUARE_HIT that hit is the square rule. On (102,100), a
  -- pill's shell with life 19 enters it on tick 13 (x 26336) while he is at
  -- 25936 on square 101: he lives. Without the knob it flies on and expires
  -- on tick 20 at 26112, 64 from him: certain death.
  local old_tsh = C.BLAST_TERRAIN_SQUARE_HIT
  for _, tt in ipairs({ { C.T_FOREST, "forest" }, { C.T_BOAT, "boat" } }) do
    TER[100 * 256 + 102] = tt[1]
    inf.objects = { shot(26752, WX, 192, 255, 19) }
    C.BLAST_TERRAIN_SQUARE_HIT = true
    check("shell ends on a " .. tt[2] .. " he is not on -> nil",
          REAL(w, inf, 103, 100) == nil)
    C.BLAST_TERRAIN_SQUARE_HIT = nil
    h = REAL(w, inf, 103, 100)
    check("knob unset: it flies over the " .. tt[2] .. " -> certain death",
          h ~= nil and h.how == "expiry", h and h.how)
    TER[100 * 256 + 102] = nil
  end
  -- A forest on (101,100), his square: a pill's shell with life 30 enters it
  -- on tick 21 (x 26080) while he is at 26064 on it: the square rule kills
  -- him. Without the knob it flies on and ends on our tank on tick 29, 368
  -- from him.
  TER[100 * 256 + 101] = C.T_FOREST
  inf.objects = { shot(26752, WX, 192, 255, 30) }
  C.BLAST_TERRAIN_SQUARE_HIT = true
  h = REAL(w, inf, 103, 100)
  check("shell ends on the forest he is on -> certain death",
        h ~= nil and h.how == "terrain" and h.solid, h and h.how)
  C.BLAST_TERRAIN_SQUARE_HIT = nil
  check("knob unset: it flies over his forest -> nil", REAL(w, inf, 103, 100) == nil)
  TER[100 * 256 + 101] = nil
  C.BLAST_TERRAIN_SQUARE_HIT = old_tsh

  -- C.SHELL_PRED_FOREST_CLEAR (REFIT g31 bot0 t=2759): a shell that hits a
  -- forest turns it to grass, so a later shell on the same line flies on.
  -- Forest on (102,100). Shell A (x 26752, life 19) hits it on tick 13.
  -- Shell B (x 26816, life 21) comes to it on tick 15 and, over the grass,
  -- expires on tick 22 at x 26112, 32 from him: certain death. With the
  -- knob off it stops on the forest on tick 15 and he lives. Alone, B stops
  -- on the forest with the knob on too.
  local old_fc = C.SHELL_PRED_FOREST_CLEAR
  C.BLAST_TERRAIN_SQUARE_HIT = true
  TER[100 * 256 + 102] = C.T_FOREST
  local sa_ = shot(26752, WX, 192, 255, 19)
  local sb_ = shot(26816, WX, 192, 255, 21)
  for _, ord in ipairs({ { sa_, sb_, "A first" }, { sb_, sa_, "B first" } }) do
    inf.objects = { ord[1], ord[2] }
    C.SHELL_PRED_FOREST_CLEAR = true
    h = REAL(w, inf, 103, 100)
    check("forest clear: B flies over the forest A cleared -> certain death (" .. ord[3] .. ")",
          h ~= nil and h.how == "expiry", h and h.how)
    C.SHELL_PRED_FOREST_CLEAR = false
    check("  knob off: B stops on the forest -> nil (" .. ord[3] .. ")",
          REAL(w, inf, 103, 100) == nil)
  end
  C.SHELL_PRED_FOREST_CLEAR = true
  inf.objects = { sb_ }
  check("  B alone stops on the forest -> nil", REAL(w, inf, 103, 100) == nil)
  -- Two shells on the forest on the same tick: the second still stops.
  inf.objects = { sa_, shot(26752, WX, 192, 255, 19) }
  check("  two shells on the same tick both stop -> nil", REAL(w, inf, 103, 100) == nil)
  -- A boat clears to river the same way.
  TER[100 * 256 + 102] = C.T_BOAT
  inf.objects = { sa_, sb_ }
  h = REAL(w, inf, 103, 100)
  check("  boat clear: B flies over the river -> certain death",
        h ~= nil and h.how == "expiry", h and h.how)
  TER[100 * 256 + 102] = nil
  C.SHELL_PRED_FOREST_CLEAR = old_fc
  C.BLAST_TERRAIN_SQUARE_HIT = old_tsh

  -- A dead pill on (102,100): a pill's shell with life 19 flies over it and
  -- expires on tick 20 at x 26112, the west edge of that square. He is at
  -- 25728 + 16*20 = 26048 then, on square 101, 64 away. With
  -- C.BLAST_DEAD_PILL_OPEN the dead pill's square is open ground and the
  -- blast kills him; without it the square is solid and he lives. A live
  -- pill there stops the shell at the square's centre: he lives either way.
  local function pill_on(health)
    w.pill_at = { [100 * 256 + 102] = { { id = 1, pill = { health = health,
                                                           in_tank = false } } } }
  end
  inf.objects = { shot(26752, WX, 192, 255, 19) }
  pill_on(0)
  C.BLAST_DEAD_PILL_OPEN = true
  h = REAL(w, inf, 103, 100)
  check("blast on a dead pill's edge, he is across it -> certain death",
        h ~= nil and h.how == "expiry", h and h.how)
  C.BLAST_DEAD_PILL_OPEN = false
  check("  knob off: the dead pill's square is solid -> nil",
        REAL(w, inf, 103, 100) == nil)
  C.BLAST_DEAD_PILL_OPEN = true
  pill_on(5)
  check("  a live pill there stops the shell -> nil", REAL(w, inf, 103, 100) == nil)

  -- The shot that kills a pill: health 1 on (102,100). A pill's shell from
  -- x 27620 going west enters that square on tick 40 (27620 - 32*40 =
  -- 26340) and hits the pill; the blast is at the square's centre, 26240.
  -- He is at 25728 + 16*40 = 26368 then: the first world unit of square
  -- 103, 128 from the centre, inside the open-ground circle. A hit on a pill
  -- is a hit on its square, the killing shot too, so he lives. With the
  -- shell 10 ticks closer the hit is on tick 30 and he is at 26208, on the
  -- pill's square: certain death, on the square rule.
  pill_on(1)
  inf.objects = { shot(27620, WX, 192, 255, 50) }
  check("  the shot that kills a pill: he is just off its square -> nil",
        REAL(w, inf, 103, 100) == nil)
  inf.objects = { shot(27300, WX, 192, 255, 50) }
  h = REAL(w, inf, 103, 100)
  check("  the shot that kills a pill: he is on its square -> certain death",
        h ~= nil and h.how == "pill" and h.solid == true and h.t == 30,
        h and (h.how .. " t=" .. tostring(h.t)))
  C.BLAST_DEAD_PILL_OPEN = nil
  w.pill_at = {}

  -- Our own builder back in the tank: a shell that lands on the tank square
  -- late (life 63 from far east, he is home by tick 2*48+20 = 116 > 63, so
  -- use a short errand: (101,100), 16 steps, home after tick 52).
  inf.objects = { shot(26752, WX, 192, 255, 60) }
  check("blast after he is home -> nil", REAL(w, inf, 101, 100) == nil)
end

-- ── 2b. the rewind range (BUILDER_CERTAIN_DEATH_REWIND_MAX) ─────────────
-- Same walk: east from 25728 at 16 a tick (square 101 = x 25856..26111 on
-- ticks 8..23). A tank's shell is a kill when ANY r = 1 .. MAX kills him; a
-- pill's shell is r = 0 only. A wall on (101,100): a blast on a wall kills
-- only a builder on that square. p3's shell flies south along x 25984 (the
-- square's centre) and hits the wall on the tick it enters y square 100.
print("2b. rewind range")
do
  reset()
  local st, w, inf = mk()
  local function with_max(m, objs)
    C.BUILDER_CERTAIN_DEATH_REWIND_MAX = m
    inf.objects = objs
    return REAL(w, inf, 103, 100)
  end
  local function south(y0, life) return { shot(25984, y0, 128, 3, life, true) } end
  TER[100 * 256 + 101] = C.T_BUILDING

  -- Wall hit on tick 9 (y 25320 + 9*32 = 25608). r = 1 (tick 8, x 25856)
  -- is on square 101; r = 2..13 (ticks 7..-4) are on square 100 or in the
  -- tank: only r = 1 kills.
  local s9 = south(25320, 40)
  local h = with_max(13, s9)
  check("kills at r=1 only: certain with MAX 13", h ~= nil and h.how == "wall" and h.t == 9,
        h and (tostring(h.how) .. "@" .. tostring(h.t)))
  check("  rewind '1 of 1..13'", h and h.rewind == "1 of 1..13", h and h.rewind)
  check("  lx is his place at r=1 (25856)", h and h.lx == 25856, h and h.lx)
  h = with_max(1, s9)
  check("kills at r=1 only: certain with MAX 1, rewind '1'", h ~= nil and h.rewind == "1",
        h and h.rewind)

  -- Wall hit on tick 32 (y 24580 + 32*32 = 25604). r = 1..8 (ticks 31..24)
  -- are on square 102; r = 9..13 (ticks 23..19) are on square 101. The
  -- first r that kills is 9.
  local s32 = south(24580, 40)
  h = with_max(13, s32)
  check("kills only from r=9: certain with MAX 13", h ~= nil and h.how == "wall" and h.t == 32,
        h and (tostring(h.how) .. "@" .. tostring(h.t)))
  check("  rewind '9 of 1..13'", h and h.rewind == "9 of 1..13", h and h.rewind)
  check("  lx is his place at r=9 (26096)", h and h.lx == 26096, h and h.lx)
  check("kills only from r=9: certain with MAX 9", with_max(9, s32) ~= nil)
  check("kills only from r=9: not certain with MAX 8", with_max(8, s32) == nil)
  check("kills only from r=9: not certain with MAX 5", with_max(5, s32) == nil)
  check("kills only from r=9: not certain with MAX 1", with_max(1, s32) == nil)
  TER[100 * 256 + 101] = nil

  -- Kills at no r: p3's shell, life 5, expires on tick 6 at 26592; he is
  -- 25808 or nearer the tank at every r.
  check("kills at no r: not certain with MAX 13",
        with_max(13, { shot(26752, WX, 192, 3, 5, true) }) == nil)

  -- A wall on (100,99), north of the tank: p3's shell from y 25250 flying
  -- south hits it on tick 3 (y 25346). He is never on that square: r = 1, 2
  -- (ticks 2, 1) do not kill, r = 3..13 he is still in the tank.
  TER[99 * 256 + 100] = C.T_BUILDING
  local s3 = { shot(25728, 25250, 128, 3, 40, true) }
  check("still in the tank at large r, no kill at the others: not certain with MAX 13",
        with_max(13, s3) == nil)
  check("  and not with MAX 1", with_max(1, s3) == nil)
  TER[99 * 256 + 100] = nil

  -- p3's shell from 25968 west, life 5: it ends on our tank on tick 5 at
  -- 25808. r = 1 (tick 4, 25792) kills; r = 5..13 he was in the tank.
  h = with_max(13, { shot(25968, WX, 192, 3, 5, true) })
  check("early blast on our tank: certain with MAX 13 at r=1",
        h ~= nil and h.how == "tank" and h.rewind == "1 of 1..13", h and h.rewind)

  -- A pill's shell, life 20: r = 0 only, whatever MAX says.
  local p20 = { shot(26752, WX, 192, 255, 20) }
  h = with_max(13, p20)
  check("pill shell: certain with MAX 13", h ~= nil and h.how == "expiry" and h.t == 21,
        h and h.how)
  check("  rewind '0'", h and h.rewind == "0", h and h.rewind)
  h = with_max(1, p20)
  check("pill shell: certain with MAX 1", h ~= nil and h.rewind == "0", h and h.rewind)
  check("pill shell far away: nil with MAX 13",
        with_max(13, { shot(26752, WX, 192, 255, 5) }) == nil)

  if HAS_LOGS then
    TER[100 * 256 + 101] = C.T_BUILDING
    for i = #LOG, 1, -1 do LOG[i] = nil end
    danger.log_certain_death(1000, "test", 103, 100, with_max(13, s32))
    check("BUILDER_CERTAIN_DEATH line shows rewind=9 of 1..13",
          log_has("^BUILDER_CERTAIN_DEATH t=1000 site=test .* rewind=9 of 1%.%.13%)") ~= nil,
          LOG[1])
    TER[100 * 256 + 101] = nil
  end
  C.BUILDER_CERTAIN_DEATH_REWIND_MAX = REWIND_MAX_DEFAULT
end

-- ── 2c. where the walk starts (lgm.c lgmApplyStartOffset) ───────────────
-- The engine puts the builder on the tank's own world position moved 16
-- towards the target square's centre, not on the tank square's centre.
-- The walk stub here steps the way the engine's lgmMoveAway does: angle
-- by utilCalcAngle, step by utilCalcDistance at 16 a tick, from a start in
-- world units, until within 16 of the target on both axes.
print("2c. walk start")
do
  local function calc_angle(x1, y1, x2, y2)
    local gx, gy = math.abs(x2 - x1), math.abs(y2 - y1)
    local a = (256.0 / 360.0) * ((math.atan(gx / gy) / (2.0 * 3.14159)) * 360.0)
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
  local SPEED0 = {}            -- squares the builder cannot walk on
  local ASKED = {}
  _G.cpf_lgm_walk_path_wu = function(x, y, dmx, dmy, bx, by, maxt, stuck, out)
    ASKED[#ASKED + 1] = { x = x, y = y }
    local tx, ty = dmx * 256 + 128, dmy * 256 + 128
    local n = 0
    while n < maxt do
      local ax, ay = calc_dist(calc_angle(x, y, tx, ty), 16)
      x, y = x + ax, y + ay
      n = n + 1
      out[n * 2 - 1], out[n * 2] = x, y
      if math.abs(x - tx) <= 16 and math.abs(y - ty) <= 16 then break end
    end
    return n
  end
  _G.cpf_lgm_man_speed = function(mx, my)
    return SPEED0[my * 256 + mx] and 0 or 16
  end

  reset()
  local st, w, inf = mk()
  -- Tank on (100,100)'s centre (25728, 25728).
  local x, y = danger.lgm_start_pos(inf, 103, 100)
  check("start: east target -> tank + 16 east", x == 25744 and y == 25728,
        string.format("%d,%d", x, y))
  x, y = danger.lgm_start_pos(inf, 97, 100)
  check("start: west target -> tank - 16", x == 25712 and y == 25728,
        string.format("%d,%d", x, y))
  x, y = danger.lgm_start_pos(inf, 100, 100)
  check("start: target on the tank's own centre -> the tank", x == 25728 and y == 25728,
        string.format("%d,%d", x, y))
  -- dist exactly 16: no offset (only dist > 16 moves him).
  inf.tankx = 25728 - 16
  x, y = danger.lgm_start_pos(inf, 100, 100)
  check("start: target 16 away -> the tank", x == 25712 and y == 25728,
        string.format("%d,%d", x, y))
  -- s206: tank (37008, 32524), target (141,130) = (36224, 33408).
  -- dx -784, dy 884, dist = isqrt(1396112) = 1181;
  -- -784*16/1181 = -10.6 -> -10, 884*16/1181 = 11.97 -> 11 (towards 0).
  inf.tankx, inf.tanky = 37008, 32524
  x, y = danger.lgm_start_pos(inf, 141, 130)
  check("start: s206 -> (36998, 32535), C division towards 0",
        x == 36998 and y == 32535, string.format("%d,%d", x, y))
  -- A square he cannot walk on: the step's y part enters it -> no offset.
  -- Tank 8 from the bottom edge of (100,100), target south.
  inf.tankx, inf.tanky = 25728, 100 * 256 + 248
  SPEED0[101 * 256 + 100] = true
  x, y = danger.lgm_start_pos(inf, 100, 104)
  check("start: step into a square he cannot walk on -> the tank",
        x == 25728 and y == 100 * 256 + 248, string.format("%d,%d", x, y))
  inf.inboat = true
  x, y = danger.lgm_start_pos(inf, 100, 104)
  check("start: same, tank on a boat -> offset given",
        x == 25728 and y == 100 * 256 + 264, string.format("%d,%d", x, y))
  inf.inboat = false
  SPEED0[101 * 256 + 100] = nil
  -- Not walkable under the tank itself -> no offset.
  inf.tankx, inf.tanky = 25728, 25728
  SPEED0[100 * 256 + 100] = true
  x, y = danger.lgm_start_pos(inf, 103, 100)
  check("start: tank square not walkable -> the tank", x == 25728 and y == 25728,
        string.format("%d,%d", x, y))
  SPEED0[100 * 256 + 100] = nil

  -- s206, player 2, t=1909: the pill's shell (owner 255, angle 87) at
  -- (36656, 32401) ends on our tank on tick 10 (94.8 from it, inside 112),
  -- the blast at (36926, 32572). The builder walking from the engine's start
  -- is about 90 away then: inside 128, so he dies (he died at t=1920). From the square's centre (144,127) the model had him at
  -- (36882, 32750), 183 away, and let him go.
  reset()
  st, w, inf = mk()
  inf.tankx, inf.tanky, inf.player_number = 37008, 32524, 2
  inf.objects = { shot(36656, 32401, 87, 255, 40) }
  for i = #ASKED, 1, -1 do ASKED[i] = nil end
  local h = REAL(w, inf, 141, 130)
  check("s206 t=1909: send to (141,130) refused (certain death)", h ~= nil,
        h and h.how)
  check("  walk started at the engine's start (36998, 32535)",
        ASKED[1] and ASKED[1].x == 36998 and ASKED[1].y == 32535,
        ASKED[1] and string.format("%d,%d", ASKED[1].x, ASKED[1].y))
  check("  ends on our tank", h and h.how == "tank", h and h.how)
  check("  on tick 10", h and h.t == 10, h and h.t)
  check("  from the pill, r = 0", h and h.src == "pill" and h.rewind == "0",
        h and (tostring(h.src) .. "/" .. tostring(h.rewind)))
  local d = h and math.sqrt((h.lx - h.sx) ^ 2 + (h.ly - h.sy) ^ 2)
  check("  builder about 90 from the blast then (inside 128)",
        d and d > 80 and d < 100, d)
  -- The same case with the older game's walk (square-centre start) is the
  -- bug: no refusal.
  local wu, map_walk = _G.cpf_lgm_walk_path_wu, _G.cpf_lgm_walk_path
  _G.cpf_lgm_walk_path_wu = nil
  _G.cpf_lgm_walk_path = function(sx, sy, dmx, dmy, bx, by, maxt, stuck, out)
    return wu(sx * 256 + 128, sy * 256 + 128, dmx, dmy, bx, by, maxt, stuck, out)
  end
  check("s206 with the square-centre start: not refused (the old bug)",
        REAL(w, inf, 141, 130) == nil)
  _G.cpf_lgm_walk_path = map_walk

  -- ── 2d. out at the send (C.BUILDER_CERTAIN_DEATH_OUT_AT_SEND) ──────────
  -- hvm1211 g06 bot3 (player 3), brain tick 4455: the forced drop sent him
  -- to (122,112) from our tank at (31680, 29050). Player 0's shell (angle
  -- 68, about east) at (31542, 29052) ends on our tank on tick 1, about 106
  -- from the hull. The engine puts him down on the send tick, about 15 from
  -- the tank: inside 128 of that blast, and he died. A tank's shell is
  -- tested at r = 1 .. 13 ticks before the blast: r = 1 is errand tick 0.
  print("2d. out at the send")
  local OUT_DEFAULT = C.BUILDER_CERTAIN_DEATH_OUT_AT_SEND
  check("BUILDER_CERTAIN_DEATH_OUT_AT_SEND default on", OUT_DEFAULT == true, OUT_DEFAULT)
  check("  PRESETS.mast off", C.PRESETS.mast.BUILDER_CERTAIN_DEATH_OUT_AT_SEND == false)
  check("  PRESETS.keel off", C.PRESETS.keel.BUILDER_CERTAIN_DEATH_OUT_AT_SEND == false)
  local function g06(out)
    reset()
    st, w, inf = mk()
    inf.tankx, inf.tanky, inf.player_number = 31680, 29050, 3
    inf.objects = { shot(31542, 29052, 68, 0, 27, true),
                    { type = OBJECT_TANK, x = 30569, y = 28931, idnum = 0,
                      info = OBJECT_HOSTILE } }
    C.BUILDER_CERTAIN_DEATH_OUT_AT_SEND = out
    local r = REAL(w, inf, 122, 112, "pill")
    C.BUILDER_CERTAIN_DEATH_OUT_AT_SEND = OUT_DEFAULT
    return r
  end
  h = g06(true)
  check("g06 t4455: send to (122,112) refused (certain death)", h ~= nil, h and h.how)
  check("  ends on our tank on tick 1", h and h.how == "tank" and h.t == 1,
        h and (tostring(h.how) .. "@" .. tostring(h.t)))
  check("  from p0, r = 1 (errand tick 0)", h and h.src == "p0" and h.rewind == "1 of 1..13",
        h and (tostring(h.src) .. "/" .. tostring(h.rewind)))
  d = h and math.sqrt((h.lx - h.sx) ^ 2 + (h.ly - h.sy) ^ 2)
  check("  he stands at his start place, inside 128 of the blast",
        h and math.abs(h.lx - 31680) <= 16 and math.abs(h.ly - 29050) <= 16
        and d and d < 128, h and string.format("%d,%d d=%.0f", h.lx, h.ly, d or -1))
  check("g06 t4455 knob off: not refused (the old bug)", g06(false) == nil)

  -- ── 2e. the hull track turns (C.BUILDER_CERTAIN_DEATH_TURN_TRACK) ──────
  -- hvm1211 g06 bot2 (player 2), brain tick 9307: a quick repair sent the
  -- builder to (114,117) from our tank at (30390, 29039), stuck on the
  -- rubble square (118,113) facing south, its path north-east to
  -- (119,111). A pill shell (angle 39, life 52) at (29473, 29787) flies at
  -- the tank. The real tank stayed put; the shell ended on it beside the
  -- builder (still on the rubble, 4 wu a tick) and killed him. The hull
  -- track with no turn drove the tank straight up the path, the shell
  -- missed that hull, and the check let him go. The c-sim is a stub here:
  -- with real turn on the tank creeps south at 3 wu a tick (what the game
  -- did); with it off it drives north-east up the path.
  print("2e. the hull track turns")
  local TURN_DEFAULT = C.BUILDER_CERTAIN_DEATH_TURN_TRACK
  check("BUILDER_CERTAIN_DEATH_TURN_TRACK default on", TURN_DEFAULT == true, TURN_DEFAULT)
  check("  PRESETS.mast off", C.PRESETS.mast.BUILDER_CERTAIN_DEATH_TURN_TRACK == false)
  check("  PRESETS.keel off", C.PRESETS.keel.BUILDER_CERTAIN_DEATH_TURN_TRACK == false)
  local RUBBLE = { [113 * 256 + 118] = true, [113 * 256 + 119] = true }
  local function man_speed(mx, my) return RUBBLE[my * 256 + mx] and 4 or 16 end
  _G.cpf_lgm_man_speed = man_speed
  _G.cpf_lgm_walk_path_wu = function(x, y, dmx, dmy, bx, by, maxt, stuck, out)
    local tx, ty = dmx * 256 + 128, dmy * 256 + 128
    local n = 0
    while n < maxt do
      local sp = man_speed(bit.rshift(x, 8), bit.rshift(y, 8))
      local ax, ay = calc_dist(calc_angle(x, y, tx, ty), sp)
      x, y = x + ax, y + ay
      n = n + 1
      out[n * 2 - 1], out[n * 2] = x, y
      if math.abs(x - tx) <= 16 and math.abs(y - ty) <= 16 then break end
    end
    return n
  end
  local ws = require("cworldsim")
  local saved = { snapshot = ws.snapshot, set_real_speed = ws.set_real_speed,
                  set_real_turn = ws.set_real_turn, run = ws.run,
                  our_track = ws.our_track }
  local had_track = rawget(_G, "wsim_our_track")
  -- run() keeps whether real turn was on for the run; our_track reads it
  -- after the caller has turned it off again.
  local turned, turn_on, ran_turn = false, false, false
  ws.snapshot = function() turn_on = false end
  ws.set_real_speed = function() return true end
  ws.set_real_turn = function(on) turn_on = on and true or false
    if on then turned = true end
    return true end
  ws.run = function() ran_turn = turn_on; return {} end
  ws.our_track = function(n, out)
    local x, y = 30390, 29039
    for t = 1, n do
      if ran_turn then
        y = y + 3
      else
        local v = math.min(16, 3 + t * 0.25)
        x, y = x + v * 0.38, y - v * 0.92
      end
      out[2 * t - 1], out[2 * t] = math.floor(x), math.floor(y)
    end
    return n
  end
  _G.wsim_our_track = function() return 0 end
  local function g06b2(on)
    reset()
    st, w, inf = mk()
    inf.tankx, inf.tanky, inf.player_number = 30390, 29039, 2
    inf.objects = { shot(29473, 29787, 39, 255, 52),
                    { type = OBJECT_TANK, x = 28766, y = 33068, idnum = 1,
                      info = OBJECT_HOSTILE } }
    st.tick = 9307
    st.pf.path_chain = { 118, 113, 119, 112, 119, 111, 120, 111 }
    danger.set_track_state(st)
    danger.reset_track()
    turned = false
    C.BUILDER_CERTAIN_DEATH_TURN_TRACK = on
    local r = REAL(w, inf, 114, 117, "rebuild")
    C.BUILDER_CERTAIN_DEATH_TURN_TRACK = TURN_DEFAULT
    return r, turned
  end
  local tr
  h, tr = g06b2(true)
  check("g06 t9307: send to (114,117) refused (certain death)", h ~= nil, h and h.how)
  check("  the track ran with real turn", tr == true, tr)
  -- The game: the shell ended on the hull 32 ticks after the send.
  check("  ends on our tank on tick 26 .. 32, from the pill",
        h and h.how == "tank" and h.t >= 26 and h.t <= 32 and h.src == "pill",
        h and (tostring(h.how) .. "@" .. tostring(h.t) .. "/" .. tostring(h.src)))
  d = h and math.sqrt((h.lx - h.sx) ^ 2 + (h.ly - h.sy) ^ 2)
  check("  builder inside 128 of the blast", d and d < 128, d)
  h, tr = g06b2(false)
  check("g06 t9307 knob off: no real turn", tr == false, tr)
  check("g06 t9307 knob off: not refused (the old bug)", h == nil, h and h.how)
  for k, f in pairs(saved) do ws[k] = f end
  _G.wsim_our_track = had_track
  danger.set_track_state(nil)
  danger.reset_track()

  -- Leave the next sections as they were: no world-unit walk, no speed.
  _G.cpf_lgm_walk_path_wu, _G.cpf_lgm_man_speed = nil, nil
end

-- ── 3. every decide() send site ──────────────────────────────────────────
print("3. send sites")
site("water_build", function(st) st.water_build = { x = 100, y = 100 } end,
     100, 100, BUILDMODE_ROAD, true)
site("slow_build", function(st) st.slow_build = { x = 100, y = 100 } end,
     100, 100, BUILDMODE_ROAD, true)
site("sea_mine", function(st, w, inf)
  st.builder.mode = "sea_mine"
  st.builder.sea_target = { mx = 103, my = 100 }
  st.goal = { kind = "capture_pill", mx = 105, my = 100, sea = { S = { 103, 100 } } }
  inf.mines, inf.trees = 1, 21
end, 103, 100, BUILDMODE_MINE, false)
site("sea_boat", function(st, w, inf)
  st.builder.mode = "sea_boat"
  st.builder.sea_target = { mx = 101, my = 100 }
  st.goal = { kind = "capture_pill", mx = 105, my = 100, sea = { S = { 101, 100 } } }
  TER[100 * 256 + 101] = C.T_RIVER
  inf.trees = 20
end, 101, 100, BUILDMODE_BUILD, false)
do
  -- Trail drop: knob is off by default; heading north, so the spot is south.
  local was = C.TRAIL_DROP_ENABLED
  C.TRAIL_DROP_ENABLED = true
  local by = 100 + (C.TRAIL_DROP_BEHIND_DIST or 2)
  site("trail_drop", function(st, w, inf)
    inf.carried_pills, inf.speed, inf.direction = C.TRAIL_DROP_MIN_PILLS, C.TRAIL_DROP_MIN_SPEED, 0
    inf.trees = 15
  end, 100, by, BUILDMODE_PBOX, false)
  C.TRAIL_DROP_ENABLED = was
end
site("place_pill", function(st, w, inf)
  st.builder.mode = "place_pill"
  st.builder.pill_target = { mx = 102, my = 100 }
  inf.carried_pills, inf.trees = 1, 8
end, 102, 100, BUILDMODE_PBOX, false)
site("wall_shield", function(st, w, inf)
  st.builder.mode = "wall_shield"
  st.builder.wall_target = { mx = 102, my = 100 }
  inf.trees = 8
end, 102, 100, BUILDMODE_BUILD, false)
site("base_shield", function(st, w, inf)
  st.builder.mode = "base_shield"
  st.builder.wall_target = { mx = 102, my = 100 }
  inf.trees = 8
end, 102, 100, BUILDMODE_BUILD, true)
site("gather", function(st, w, inf)
  st.builder.mode = "gather"
  st.builder.need_trees = 10
  inf.trees = 2
  TER[100 * 256 + 101] = C.T_FOREST
end, 101, 100, BUILDMODE_FARM, true)
site("trepair", function(st, w, inf)
  st._trepair_job = { mx = 101, my = 100 }
  TER[100 * 256 + 101] = C.T_CRATER
  inf.trees = 15
end, 101, 100, BUILDMODE_ROAD, true)
site("onpath_farm", function(st, w, inf)
  st.builder.mode = "opportunistic"
  inf.trees = 2
  TER[100 * 256 + 101] = C.T_FOREST
end, 101, 100, BUILDMODE_FARM, true)
site("road_ahead", function(st, w, inf)
  st.pf.next_mx, st.pf.next_my = 101, 100
  TER[100 * 256 + 101] = C.T_SWAMP
  inf.trees = 15
end, 101, 100, BUILDMODE_ROAD, true)

print("3b. gather tries the next forest")
do
  reset(); set_knobs(true, true, true)
  local st, w, inf = mk("gather", 2)
  st.builder.need_trees = 10
  TER[100 * 256 + 101] = C.T_FOREST
  TER[103 * 256 + 100] = C.T_FOREST
  DEATH = death_at(101, 100)
  local cmd = B.decide(st, w, inf, st.tick)
  check("certain death on the nearest forest -> the next one",
        cmd and cmd.x == 100 and cmd.y == 103 and cmd.action == BUILDMODE_FARM,
        cmd and string.format("%s@(%d,%d)", cmd.action, cmd.x, cmd.y))
end

print("3c. pool winner and the other pool checks")
do
  local function src(p)
    local f = io.open(p, "r"); local s = f:read("*a"); f:close(); return s
  end
  local s = src("builder_pool.lua")
  check("pool winner asks lgm_certain_death with the knob on",
        s:find("hit = danger.lgm_certain_death(world, info, row.mx, row.my, row.type)", 1, true) ~= nil)
  check("pool winner keeps lgm_shell_gate with the knob off",
        s:find("hit = danger.lgm_shell_gate(world, info, row.mx, row.my, row.type)", 1, true) ~= nil)

  -- eligibility: a fire-class substate and the under-fire clock.
  reset(); set_knobs(true, true, true)
  local st, w, inf = mk("suppressed")
  st.goal = { kind = "attack_pill", mx = 105, my = 100, substate = "engage" }
  local ok, why, d = BP.eligibility(st, w, inf, st.tick)
  check("fire_exchange substate is not a refusal (knob on)",
        not (why and why:find("fire_exchange", 1, true)), why)
  check("  recorded as fire_exchange_waived", d and d.fire_exchange_waived == "engage")
  set_knobs(false, true, true)
  ok, why = BP.eligibility(st, w, inf, st.tick)
  check("fire_exchange substate refuses (knob off)", ok == false and why == "fire_exchange:engage", why)

  st, w, inf = mk("opportunistic")
  FIRE_AGE = 10
  set_knobs(true, true, true)
  ok, why, d = BP.eligibility(st, w, inf, st.tick)
  check("under fire is not a refusal (knob on)", ok == true, why)
  check("  recorded as under_fire_waived", d and d.under_fire_waived == 10)
  set_knobs(false, true, true)
  ok, why = BP.eligibility(st, w, inf, st.tick)
  check("under fire refuses (knob off)", ok == false and why == "under_fire(10t)", why)
  set_knobs(true, true, true)

  -- gate_row: the danger sample is off with the knob on.
  local function row(t)
    return { type = t or "topup", trip = 40, mx = 102, my = 100, dist = 2,
             score = 100, trees_need = 1, linear = false }
  end
  local ctx = { ok = true, reserve = 0 }
  st, w, inf = mk("opportunistic", 15)
  SAFE = false
  local r = BP.gate_row(st, w, inf, st.tick, row(), ctx)
  check("gate_row: unsafe sample is not a refusal (knob on)", r.reject == nil, r.reject)
  set_knobs(false, false, false)
  r = BP.gate_row(st, w, inf, st.tick, row(), ctx)
  check("gate_row: unsafe sample refuses (knob off)", r.reject == "path_unsafe", r.reject)
  set_knobs(true, true, true)
end

-- ── 4. no idle farm under fire ───────────────────────────────────────────
print("4. idle farm under fire")
do
  local MIN = C.BUILDER_NO_IDLE_FARM_MIN_TREES
  local function onpath(trees, age, knob)
    reset(); set_knobs(true, knob, true)
    local st, w, inf = mk("opportunistic", trees)
    TER[100 * 256 + 101] = C.T_FOREST
    FIRE_AGE = age
    return B.decide(st, w, inf, st.tick)
  end
  local cmd = onpath(MIN, 10, true)
  check("on-path farm: under fire, trees = min -> no harvest", cmd == nil,
        cmd and cmd.action)
  if HAS_LOGS then
    check("  IDLE_FARM_UNDER_FIRE line", log_has("^IDLE_FARM_UNDER_FIRE t=1000 site=onpath_farm fire_age=10") ~= nil, LOG[1])
  end
  cmd = onpath(MIN - 1, 10, true)
  check("on-path farm: under fire, trees below min -> harvests",
        cmd and cmd.action == BUILDMODE_FARM, cmd and cmd.action)
  cmd = onpath(MIN, C.BUILDER_POOL_UNDER_FIRE_TICKS, true)
  check("on-path farm: fire age at the quiet limit -> harvests",
        cmd and cmd.action == BUILDMODE_FARM, cmd and cmd.action)
  cmd = onpath(MIN, nil, true)
  check("on-path farm: never hit -> harvests", cmd and cmd.action == BUILDMODE_FARM,
        cmd and cmd.action)
  cmd = onpath(MIN, 10, false)
  check("on-path farm: knob off -> harvests under fire", cmd and cmd.action == BUILDMODE_FARM,
        cmd and cmd.action)

  -- The road ahead still goes while the farm waits.
  reset(); set_knobs(true, true, true)
  local st, w, inf = mk("opportunistic", 15)
  TER[100 * 256 + 101] = C.T_FOREST
  TER[100 * 256 + 99] = C.T_SWAMP
  st.pf.next_mx, st.pf.next_my = 99, 100
  FIRE_AGE = 10
  cmd = B.decide(st, w, inf, st.tick)
  check("on-path farm waits, the road ahead goes",
        cmd and cmd.action == BUILDMODE_ROAD and cmd.x == 99, cmd and cmd.action)

  -- A needed harvest still goes: gather under need_trees.
  reset(); set_knobs(true, true, true)
  st, w, inf = mk("gather", MIN + 1)
  st.builder.need_trees = 20
  TER[100 * 256 + 101] = C.T_FOREST
  FIRE_AGE = 10
  cmd = B.decide(st, w, inf, st.tick)
  check("gather for a build under fire -> harvests", cmd and cmd.action == BUILDMODE_FARM,
        cmd and cmd.action)
  -- A building job still goes.
  reset(); set_knobs(true, true, true)
  st, w, inf = mk("wall_shield", 8)
  st.builder.wall_target = { mx = 102, my = 100 }
  FIRE_AGE = 10
  cmd = B.decide(st, w, inf, st.tick)
  check("wall build under fire -> builds", cmd and cmd.action == BUILDMODE_BUILD,
        cmd and cmd.action)
  reset(); set_knobs(true, true, true)
  st, w, inf = mk("place_pill", 8)
  st.builder.pill_target = { mx = 102, my = 100 }
  inf.carried_pills = 1
  FIRE_AGE = 10
  cmd = B.decide(st, w, inf, st.tick)
  check("pill placement under fire -> places", cmd and cmd.action == BUILDMODE_PBOX,
        cmd and cmd.action)

  -- Pool farm rows.
  local function farm_row(trees, age, knob, ctx)
    reset(); set_knobs(true, knob, true)
    local s2, w2, i2 = mk("opportunistic", trees)
    FIRE_AGE = age
    local r = { type = "farm", trip = 40, mx = 101, my = 100, dist = 1,
                score = 100, trees_need = 0, linear = false }
    return BP.gate_row(s2, w2, i2, s2.tick, r, ctx or { ok = true, reserve = 0 })
  end
  local r = farm_row(MIN, 10, true)
  check("pool farm row: under fire, trees = min -> idle_farm_under_fire",
        r.reject and r.reject:find("^idle_farm_under_fire%(10t, trees 4 >= 4%)") ~= nil
        and r.reject_key == "idle_farm_under_fire", r.reject)
  r = farm_row(MIN - 1, 10, true)
  check("pool farm row: trees below min -> no block", r.reject == nil, r.reject)
  r = farm_row(MIN, 10, false)
  check("pool farm row: knob off -> no block", r.reject == nil, r.reject)
  r = farm_row(MIN, nil, true)
  check("pool farm row: never hit -> no block", r.reject == nil, r.reject)
  r = farm_row(MIN, 10, true, { ok = true, reserve = 0, not_idle = true, waive_min = true })
  check("pool farm row: ping-forced harvest -> no block", r.reject == nil, r.reject)
  -- A repair row is not a farm row.
  reset(); set_knobs(true, true, true)
  local s3, w3, i3 = mk("opportunistic", 15)
  FIRE_AGE = 10
  r = BP.gate_row(s3, w3, i3, s3.tick, { type = "topup", trip = 40, mx = 102, my = 100,
        dist = 2, score = 100, trees_need = 1, linear = false }, { ok = true, reserve = 0 })
  check("pool repair row under fire -> no block", r.reject == nil, r.reject)
end

-- ── 5. free combat goals ─────────────────────────────────────────────────
print("5. free combat goals")
do
  local function mode_for(goal, knob)
    reset(); set_knobs(true, true, knob)
    local st, w, inf = mk()
    st.goal = goal
    B.set_mode(st, w, inf, goal)
    local ok, why = BP.eligibility(st, w, inf, st.tick)
    return st.builder.mode, ok, why
  end
  local m, ok, why = mode_for({ kind = "attack_tank", mx = 105, my = 100 }, true)
  check("attack_tank -> opportunistic (knob on)", m == "opportunistic", m)
  check("  pool eligible", ok == true, why)
  m, ok, why = mode_for({ kind = "attack_tank", mx = 105, my = 100 }, false)
  check("attack_tank -> suppressed (knob off)", m == "suppressed", m)
  check("  pool refuses", ok == false, why)
  m = mode_for({ kind = "attack_base", mx = 105, my = 100 }, true)
  check("attack_base -> opportunistic (knob on)", m == "opportunistic", m)
  m = mode_for({ kind = "attack_base", mx = 105, my = 100 }, false)
  check("attack_base -> suppressed (knob off)", m == "suppressed", m)
  local function sea(sub)
    return { kind = "capture_pill", mx = 105, my = 100, substate = sub,
             sea = { trees_need = 21, S = { 103, 100 }, F = { 102, 100 } } }
  end
  m = mode_for(sea("board"), true)
  check("sea capture_pill between jobs -> opportunistic (knob on)", m == "opportunistic", m)
  m = mode_for(sea("board"), false)
  check("sea capture_pill between jobs -> suppressed (knob off)", m == "suppressed", m)
  m = mode_for(sea("lay_mine"), true)
  check("sea lay_mine keeps sea_mine (knob on)", m == "sea_mine", m)
  m = mode_for(sea("build_boat"), true)
  check("sea build_boat keeps sea_boat (knob on)", m == "sea_boat", m)
  m = mode_for(sea("seek_trees"), true)
  check("sea seek_trees keeps gather (knob on)", m == "gather", m)

  -- decide() sends during attack_tank with the knob on (on-path farm).
  reset(); set_knobs(true, true, true)
  local st, w, inf = mk(nil, 2)
  st.goal = { kind = "attack_tank", mx = 105, my = 100 }
  B.set_mode(st, w, inf, st.goal)
  TER[100 * 256 + 101] = C.T_FOREST
  local cmd = B.decide(st, w, inf, st.tick)
  check("attack_tank: decide sends (knob on)", cmd and cmd.action == BUILDMODE_FARM,
        cmd and cmd.action)
  set_knobs(true, true, false)
  st, w, inf = mk(nil, 2)
  st.goal = { kind = "attack_tank", mx = 105, my = 100 }
  B.set_mode(st, w, inf, st.goal)
  cmd = B.decide(st, w, inf, st.tick)
  check("attack_tank: decide stays in (knob off)", cmd == nil, cmd and cmd.action)

  -- A terrain-repair job may start during attack_tank.
  -- The crater is not on a tank route (no route here): the route rule
  -- (C.TREPAIR_ON_ROUTE, test_trepair_on_route.lua) is off for this check.
  local function trepair(knob)
    reset(); set_knobs(true, true, knob)
    local saved_route = C.TREPAIR_ON_ROUTE
    C.TREPAIR_ON_ROUTE = false
    local s2, w2, i2 = mk("opportunistic", 15)
    s2.goal = { kind = "attack_tank", mx = 105, my = 100 }
    TER[100 * 256 + 102] = C.T_CRATER
    DM.update(s2, w2, i2)
    C.TREPAIR_ON_ROUTE = saved_route
    return s2._trepair_job
  end
  local j = trepair(true)
  check("attack_tank: terrain-repair job starts (knob on)", j and j.mx == 102 and j.my == 100)
  check("attack_tank: no terrain-repair job (knob off)", trepair(false) == nil)
end

print("E5-10/E5-11. pill take v2 background walls")
do
  -- E5-10: with the old fire checks (knob off), an unsafe path stops a
  -- background wall; the hold's own wall is forced and goes.
  reset(); set_knobs(false, true, true)
  local st, w, inf = mk("wall_shield", 8)
  st.builder.wall_target = { mx = 102, my = 100 }
  SAFE = false
  local cmd = B.decide(st, w, inf, st.tick)
  check("hold wall, unsafe path -> builds (forced)", cmd and cmd.action == BUILDMODE_BUILD, cmd and cmd.action)
  reset(); set_knobs(false, true, true)
  st, w, inf = mk("wall_shield", 8)
  st.builder.wall_target = { mx = 102, my = 100 }
  st.builder.bg_wall = true
  SAFE = false
  cmd = B.decide(st, w, inf, st.tick)
  check("background wall, unsafe path -> no send", cmd == nil, cmd and cmd.action)
  reset(); set_knobs(false, true, true)
  st, w, inf = mk("wall_shield", 8)
  st.builder.wall_target = { mx = 102, my = 100 }
  st.builder.bg_wall = true
  st.perc.pill_threats = { { pill = { mx = 104, my = 100 }, anger = 0.9 } }
  cmd = B.decide(st, w, inf, st.tick)
  check("background wall, angry pill near -> no send", cmd == nil, cmd and cmd.action)
  reset(); set_knobs(false, true, true)
  st, w, inf = mk("wall_shield", 8)
  st.builder.wall_target = { mx = 102, my = 100 }
  st.builder.bg_wall = true
  inf.carried_pills = 2
  cmd = B.decide(st, w, inf, st.tick)
  check("background wall with a carried pill -> a wall, not a pill",
        cmd and cmd.action == BUILDMODE_BUILD, cmd and cmd.action)
  -- the checks stay with BUILDER_SEND_CERTAIN_DEATH_ONLY on too
  reset(); set_knobs(true, true, true)
  st, w, inf = mk("wall_shield", 8)
  st.builder.wall_target = { mx = 102, my = 100 }
  st.builder.bg_wall = true
  SAFE = false
  cmd = B.decide(st, w, inf, st.tick)
  check("certain-death knob on: background wall, unsafe path -> no send", cmd == nil, cmd and cmd.action)
  reset(); set_knobs(true, true, true)
  st, w, inf = mk("wall_shield", 8)
  st.builder.wall_target = { mx = 102, my = 100 }
  st.builder.bg_wall = true
  cmd = B.decide(st, w, inf, st.tick)
  check("certain-death knob on: background wall, safe -> builds", cmd and cmd.action == BUILDMODE_BUILD,
        cmd and cmd.action)
  -- E5-11: set_mode asks bg_wall only when the builder is free.
  local PA = require("pt2_attack")
  local saved = PA.bg_wall
  PA.bg_wall = function() return { mx = 102, my = 100 } end
  reset(); set_knobs(true, true, true)
  st, w, inf = mk()
  st.goal = { kind = "attack_pill", substate = "aim", mx = 110, my = 100, _pt2_bg = { walls = {} } }
  B.set_mode(st, w, inf, st.goal)
  check("free builder -> background wall", st.builder.mode == "wall_shield" and st.builder.bg_wall == true,
        st.builder.mode)
  st.goal.substate = "gather_trees"
  B.set_mode(st, w, inf, st.goal)
  check("gathering builder -> no background wall", st.builder.mode == "gather" and not st.builder.bg_wall,
        st.builder.mode)
  st.goal.substate = "aim"
  inf.man_status = C.LGM_MOVING
  B.set_mode(st, w, inf, st.goal)
  check("builder out of the tank -> no background wall", st.builder.mode ~= "wall_shield", st.builder.mode)
  inf.man_status = C.LGM_INTANK
  st._place_trip = { mx = 1, my = 1 }
  B.set_mode(st, w, inf, st.goal)
  check("builder on a place trip -> no background wall", st.builder.mode ~= "wall_shield", st.builder.mode)
  PA.bg_wall = saved
end

-- Nov 24 (run_n1_pillfix, trees 0): a pillbox blocker needs
-- PILL_PLACE_TREE_COST trees. With fewer, the engine refused the order
-- (ASSIST_MSG_INSUFFICIENT_TREES) and each try used up a pbox_used slot.
print("6. pillbox blocker needs a pill's trees")
do
  local function pbox(trees)
    reset(); set_knobs(true, true, true)
    local st, w, inf = mk("wall_shield", trees)
    st.builder.wall_target = { mx = 102, my = 100 }
    st.goal = st.goal or { kind = "attack_pill", mx = 110, my = 100 }
    inf.carried_pills = 1
    local cmd = B.decide(st, w, inf, st.tick)
    return cmd, st.goal._pillbox_blockers_used
  end
  local cmd, used = pbox(C.PILL_PLACE_TREE_COST)
  check("wall_shield, 1 pill, trees = pill cost -> PBOX",
        cmd and cmd.action == BUILDMODE_PBOX and used == 1, cmd and cmd.action)
  cmd, used = pbox(0)
  check("wall_shield, 1 pill, 0 trees -> no PBOX", not (cmd and cmd.action == BUILDMODE_PBOX),
        cmd and cmd.action)
  check("  no pbox_used slot spent", used == nil, used)
  cmd, used = pbox(C.PILL_PLACE_TREE_COST - 1)
  check("wall_shield, 1 pill, trees below pill cost -> wall, not PBOX",
        cmd and cmd.action == BUILDMODE_BUILD and used == nil, cmd and cmd.action)
end

set_knobs(true, true, true)
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
