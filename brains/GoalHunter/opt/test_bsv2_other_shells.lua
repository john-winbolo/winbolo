-- =========================================================================
-- test_bsv2_other_shells.lua -- standalone unit tests (2026-12-11) for
-- C.BSV2_OTHER_SHELLS (base_shield_v2.lua M.other_shell_end,
-- M.watch_other_shells, M.other_iv, M.track, M.verdict, M.unshielded,
-- M.leave_hold). Arenas ex13_harvest_off / _helm: an ally charging the
-- shield pill fired down the pad's column; its shells took the half wall 3
-- hits between two pill fires and hit the tank (HELM: killed it on the pad).
--   1. knob: on by default, off in KEEL, every keel_* preset and MAST.
--   2. other_shell_end: ring wall, our tank, our own shell, other walls.
--   3. wall hits counted from visible shells (half wall only; a shell gone
--      early is not counted; knob off: not counted).
--   4. tank hits: interval; verdict leaves at iv <= BSV2_BASE_GIVE_GT; the
--      armour drop is hit_other, not the pill's landing; one ally landing
--      explains one drop only (a pill hit 2 thinks later is the pill's).
--   5. the wall interval with ally hits in the front branch.
--   6. PAD_LEAVE_SURVIVE_TURN: no hold when the ally hits outpace the base.
-- Run from this directory with the LuaJIT built beside the game:
--   D:/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_bsv2_other_shells.lua
-- The stub setup is a copy of test_bsv2_repair_one_left.lua's.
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

local GRASS = 7
local TER = {}
_G.get_terrain = function(mx, my) return TER[my * 256 + mx] or GRASS end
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

-- Engine pill-shell walk (classic rules: shell_speed 32, shell_start_add 5,
-- shell_life 8, pill_fire_length 8.375, tank_hit_radius 112). utilCalcAngle
-- aim, utilCalcDistance start offset, 24.8 step, tank circle before the
-- square on each step (brain_pathfinder.c simulate_shot_walk_tanks).
local R2PI = 2.0 * 3.14159
local function rnd(v) if v >= 0 then return math.floor(v + 0.5) else return -math.floor(-v + 0.5) end end
local function calc_angle(x1, y1, x2, y2)
  local gx, gy = math.abs(x2 - x1), math.abs(y2 - y1)
  local a = (gy ~= 0) and math.atan(gx / gy) or math.pi / 2
  local r = (256.0 / 360.0) * ((a / R2PI) * 360.0)
  if x2 - x1 <= 0 and y2 - y1 <= 0 then r = 256.0 - r
  elseif x2 - x1 > 0 and y2 - y1 >= 0 then r = 128.0 - r
  elseif x2 - x1 <= 0 and y2 - y1 >= 0 then r = r + 128.0 end
  return r
end
local SIM_CALLS = 0
_G.cpf_simulate_shot_with_tanks = function(ox, oy, tx, ty, shooter, sight, tanks, owner)
  SIM_CALLS = SIM_CALLS + 1
  local ang = calc_angle(ox, oy, tx, ty) - 64
  if ang < 0 then ang = ang + 256.0 end
  local d = ((360.0 / 256.0) * ang / 360.0) * R2PI
  local x = ox + 5 * rnd(32 * math.cos(d))
  local y = oy + 5 * rnd(32 * math.sin(d))
  local xs, ys = rnd(32 * math.cos(d) * 256.0), rnd(32 * math.sin(d) * 256.0)
  local xa, ya = 0, 0
  local out = { { mx = math.floor(ox / 256), my = math.floor(oy / 256), hit_type = 0, hit_id = 0 } }
  local lx, ly = out[1].mx, out[1].my
  local mx, my = math.floor(x / 256), math.floor(y / 256)
  if mx ~= lx or my ~= ly then
    out[#out + 1] = { mx = mx, my = my, hit_type = 0, hit_id = 0 }; lx, ly = mx, my
  end
  for _ = 1, 1 + math.floor(8 * 8.375) - 5 do
    xa, ya = xa + xs, ya + ys
    local xm, ym = math.floor(xa / 256), math.floor(ya / 256)
    xa, ya = xa - xm * 256, ya - ym * 256
    x, y = x + xm, y + ym
    for i = 1, #tanks do
      local t = tanks[i]
      if t.player_num ~= owner then
        local dx, dy = t.wx - x, t.wy - y
        if math.abs(dx) < 112 and math.abs(dy) < 112 and dx * dx + dy * dy < 112 * 112 then
          out[#out + 1] = { mx = math.floor(x / 256), my = math.floor(y / 256), hit_type = 1, hit_id = t.player_num }
          return out
        end
      end
    end
    mx, my = math.floor(x / 256), math.floor(y / 256)
    if mx ~= lx or my ~= ly then
      out[#out + 1] = { mx = mx, my = my, hit_type = 0, hit_id = 0 }; lx, ly = mx, my
    end
  end
  return out
end


local C      = require("constants")
local cpf    = require("cpathfinder")
local danger = require("danger")
local B      = require("builder")
local V2     = require("base_shield_v2")
local U      = require("util")
local QR     = require("quick_repair")
local PS     = require("pt2_start")
local KLK    = require("pt2_kill_lock")
require("pill_cover").pill_on_square = function() return nil end
cpf.influence_at = function() return 1 end
danger.tank_fire_age = function() return nil, nil end

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print(string.format("  ok   %s", name))
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end
local function log_has(pat)
  for i = #LOG, 1, -1 do if LOG[i]:find(pat, 1, true) then return LOG[i] end end
  return nil
end
local X = { pill_range = 2048, pill_attack_ticks = 100, pill_attack_min_ticks = 6,
            pill_angry_divisor = 2, pill_cooldown_ticks = 32, lgm_build_ticks = 20,
            shell_damage = 5, tank_full_armour = 40, tank_full_shells = 40 }
-- Arena ex13 / ex12 layout: pad (102,131), shield pill (101,132) south-west,
-- the plan's wall (101,131) west of the pad, park point (102.32,131.32).
local TX, TY = 102, 131
local PMX, PMY = 101, 132
local NOW = 2716
local function reset()
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  C.SHOT_SIM_ENGINE_EXACT = true
  C.BASE_SHIELD_V2_PLAN, C.BASE_SHIELD_V2_SCHED, C.BASE_SHIELD_V2_STAY = true, true, true
end
-- one loop record: pad, pill, the plan's wall, the park point; the tank on
-- the park point, the pill firing every `iv` with its last fire `ago` ago.
local function mk(opts)
  opts = opts or {}
  local pill = { mx = PMX, my = PMY, anger = 0, anger_tick = 1000, owner = "hostile", health = 15 }
  local state = { tick = NOW, perc = { enemy_tanks = {}, pill_threats = { { pill = pill, id = 15, dist = 1 } } },
                  builder = { mode = "opportunistic" } }
  local world = { pills = { [15] = pill }, bases = {}, pill_at = {}, base_at = {} }
  local walls, pk = V2.plan(state, world, pill, TX, TY)
  local info = { tankx = pk.wx, tanky = pk.wy, man_status = C.LGM_INTANK, trees = opts.trees or 9,
                 armour = opts.armour or 31, shells = opts.shells or 40, objects = {},
                 base = { x = TX, y = TY }, player_number = 0 }
  local S = { bmx = TX, bmy = TY, pill = pill, park = pk, walls = {}, set = {}, built = {} }
  for _, w in ipairs(pk.wsq) do
    S.walls[#S.walls + 1] = { mx = w.mx, my = w.my }
    S.set[w.my * 256 + w.mx] = true
  end
  local iv, ago = opts.iv or 47, opts.ago or 25
  S.v2 = { land = {}, farm_trips = 0, iv = iv, f0 = NOW - ago - iv, f1 = NOW - ago, t0 = NOW - 500 }
  state._bss = S
  return state, world, info, S, pk, walls
end
local WX, WY = 101, 131
local WK = WY * 256 + WX
-- The shoved place of ex13_harvest_off (brainrec engine 5452): an ally's
-- shell pushed the tank 0.45 squares south off the park point.
local SHOVE_X, SHOVE_Y = math.floor(102.44 * 256), math.floor(131.89 * 256)

local K0 = C.BSV2_OTHER_SHELLS
print("1. knob")
check("default on", C.BSV2_OTHER_SHELLS == true)
check("KEEL off", C.PRESETS.keel.BSV2_OTHER_SHELLS == false)
check("MAST off", C.PRESETS.mast.BSV2_OTHER_SHELLS == false)
for name, p in pairs(C.PRESETS) do
  if type(p) == "table" and name:match("^keel") then
    check("preset " .. name .. " off", p.BSV2_OTHER_SHELLS == false, p.BSV2_OTHER_SHELLS)
  end
end

-- A shell flying south (angle 128) from (x, y) squares, SHELL_SPEED a think.
local function shell(x, y, owner, life)
  return { type = OBJECT_SHOT, x = math.floor(x * 256), y = math.floor(y * 256), angle = 128,
           owner = owner, life = life or 40, info = 0 }
end
-- Fly the shells in info.objects one think; a shell whose next step ends
-- (stop(ob) true) is taken off the screen.
local function step_shells(info, stop)
  local keep = {}
  for _, ob in ipairs(info.objects) do
    ob.y = ob.y + C.SHELL_SPEED
    ob.life = ob.life - 1
    if not stop(ob) then keep[#keep + 1] = ob end
  end
  info.objects = keep
end
local function in_wall(ob) return math.floor(ob.x / 256) == WX and math.floor(ob.y / 256) == WY end

print("2. other_shell_end")
do
  reset()
  local st, world, info, S = mk()
  TER[WK] = C.T_HALFBUILD
  local k, key, t = V2.other_shell_end(world, info, S, shell(101.5, 128, 1))
  check("ally shell down column 101: ends on the ring wall", k == "wall" and key == WK, tostring(k) .. " " .. tostring(t))
  local k2, _, t2 = V2.other_shell_end(world, info, S, shell(102.32, 127.5, 1))
  check("ally shell down column 102: ends on our tank", k2 == "tank" and t2 and t2 > 0, k2)
  local k3 = V2.other_shell_end(world, info, S, shell(102.32, 127.5, 0))
  check("our own shell passes our tank", k3 ~= "tank", k3)
  TER[WK] = C.T_GRASS
  local k4 = V2.other_shell_end(world, info, S, shell(101.5, 128, 1, 40))
  check("no wall: no end to count", k4 == nil, k4)
  TER[(130) * 256 + 101] = C.T_BUILDING
  TER[WK] = C.T_HALFBUILD
  local k5 = V2.other_shell_end(world, info, S, shell(101.5, 128, 1))
  check("a wall that is not the plan's stops it first: not counted", k5 == nil, k5)
end

-- Run the loop's track (V2.track) over `n` thinks from NOW with the shells
-- in info.objects; stop(ob) ends a shell. Returns the last now.
local function run(st, world, info, S, n, stop, each)
  local now = NOW
  for i = 0, n do
    now = NOW + i
    st.tick = now
    if each then each(now) end
    V2.track(st, world, info, S, now, X)
    step_shells(info, stop)
  end
  return now
end

print("3. ally hits on the half wall are counted (ex13: 3 between two pill fires)")
do
  reset()
  C.BSV2_OTHER_SHELLS = true
  local st, world, info, S = mk()
  TER[WK] = C.T_HALFBUILD
  V2.hits_tab(st)[WK] = 2
  info.objects = { shell(101.5, 128, 1), shell(101.5, 126, 1) }
  run(st, world, info, S, 60, in_wall)
  check("on: two landings -> hits 2 -> 4", V2.hits_tab(st)[WK] == 4, V2.hits_tab(st)[WK])
  if HAS_PRINT2 then
    check("on: other_wall logged", log_has("other_wall pad=(102,131) from=p1 wall=(101,131)") ~= nil, LOG[#LOG])
  end
  check("on: the wall now needs its repair", V2.needs_repair(st, WX, WY, 47))
  check("on: the wall interval measured (16 thinks)", S.v2.ow_iv == 16, S.v2.ow_iv)
  -- knob off: not counted
  reset()
  C.BSV2_OTHER_SHELLS = false
  local st2, world2, info2, S2 = mk()
  TER[WK] = C.T_HALFBUILD
  V2.hits_tab(st2)[WK] = 2
  info2.objects = { shell(101.5, 128, 1) }
  run(st2, world2, info2, S2, 40, in_wall)
  check("off: not counted (old)", V2.hits_tab(st2)[WK] == 2, V2.hits_tab(st2)[WK])
  C.BSV2_OTHER_SHELLS = true
  -- a full wall's first hit is the half wall seen, not this count
  reset()
  local st3, world3, info3, S3 = mk()
  TER[WK] = C.T_BUILDING
  info3.objects = { shell(101.5, 128, 1) }
  run(st3, world3, info3, S3, 40, in_wall)
  check("full wall: no count (terrain does it)", V2.hits_tab(st3)[WK] == 0, V2.hits_tab(st3)[WK])
  -- a shell gone long before its end (it hit something else) is not counted
  reset()
  local st4, world4, info4, S4 = mk()
  TER[WK] = C.T_HALFBUILD
  V2.hits_tab(st4)[WK] = 2
  info4.objects = { shell(101.5, 128, 1) }
  run(st4, world4, info4, S4, 40, function(ob) return ob.y > math.floor(129 * 256) end)
  check("gone early: not counted", V2.hits_tab(st4)[WK] == 2, V2.hits_tab(st4)[WK])
end

-- the ally's shells on the tank: one every `gap` thinks, `n` of them
local function tank_hits(st, world, info, S, gap, n)
  local ty = info.tanky
  local function at_tank(ob)
    local dx, dy = ob.x - info.tankx, ob.y - info.tanky
    return dx * dx + dy * dy <= 112 * 112
  end
  local fired = 0
  return run(st, world, info, S, gap * n + 30, at_tank, function(now)
    if (now - NOW) % gap == 0 and fired < n then
      fired = fired + 1
      info.objects[#info.objects + 1] = shell(info.tankx / 256, ty / 256 - 4, 1)
    end
  end)
end

print("4. ally hits on the tank: interval, verdict, armour drop")
do
  reset()
  C.BSV2_OTHER_SHELLS = true
  local st, world, info, S = mk({ iv = 47, ago = 5 })
  TER[WK] = C.T_HALFBUILD
  V2.hits_tab(st)[WK] = 1
  local now = tank_hits(st, world, info, S, 30, 2)
  check("on: tank interval 30", S.v2.ot_iv == 30, S.v2.ot_iv)
  if HAS_PRINT2 then
    check("on: other_tank logged", log_has("other_tank pad=(102,131) from=p1") ~= nil)
  end
  local t1 = S.v2.ot1
  S.v2.f1 = t1 - 5                         -- the pill still fires
  local why = V2.verdict(st, world, info, S, nil, t1 + 1, X)
  check("on: iv 30 <= base give 46: leave other_shells", why == "other_shells iv=30<=46", why)
  check("on: other_iv gone after 3 intervals", V2.other_iv(S, "tank", t1 + 91) == nil)
  C.BSV2_OTHER_SHELLS = false
  local why2 = V2.verdict(st, world, info, S, nil, t1 + 1, X)
  check("off: stay (old)", why2 == nil, why2)
  C.BSV2_OTHER_SHELLS = true
  -- slower than the base gives: stay
  reset()
  local stb, worldb, infob, Sb = mk({ iv = 47, ago = 5 })
  TER[WK] = C.T_HALFBUILD
  V2.hits_tab(stb)[WK] = 1
  tank_hits(stb, worldb, infob, Sb, 60, 2)
  Sb.v2.f1 = Sb.v2.ot1 - 5
  check("on: iv 60 > 46: stay", V2.verdict(stb, worldb, infob, Sb, nil, Sb.v2.ot1 + 1, X) == nil)
  -- the armour drop of an ally hit is not the pill's landing
  reset()
  local stc, worldc, infoc, Sc = mk({ iv = 47, ago = 5 })
  TER[WK] = C.T_HALFBUILD
  V2.hits_tab(stc)[WK] = 1
  local landed
  local function at_tank(ob)
    local dx, dy = ob.x - infoc.tankx, ob.y - infoc.tanky
    local hit = dx * dx + dy * dy <= 112 * 112
    if hit and not landed then landed = true end
    return hit
  end
  infoc.objects = { shell(infoc.tankx / 256, infoc.tanky / 256 - 4, 1) }
  local dropped = false
  run(stc, worldc, infoc, Sc, 40, at_tank, function()
    if landed and not dropped then dropped = true; infoc.armour = infoc.armour - 5 end
  end)
  if HAS_PRINT2 then
    check("on: armour drop logged hit_other", log_has("hit_other pad=(102,131) armour=31->26") ~= nil, LOG[#LOG])
  end
  check("on: not a pill landing (v.hit_tank nil)", Sc.v2.hit_tank == nil, Sc.v2.hit_tank)
  -- ex14_harvs_on t=3065/3068: the pill's shell lands 3 thinks after the
  -- ally's; one ally landing explains one drop only.
  local tl = Sc.v2.otl and Sc.v2.otl.T
  check("on: the ally landing is used", Sc.v2.otl and Sc.v2.otl.used == true, Sc.v2.otl and Sc.v2.otl.used)
  local n0 = #LOG
  Sc.v2.f1 = tl - 5
  stc.tick = tl + 2
  infoc.armour = infoc.armour - 5
  V2.track(stc, worldc, infoc, Sc, tl + 2, X)
  local again = false
  for i = n0 + 1, #LOG do if LOG[i]:find("hit_other", 1, true) then again = true end end
  check("on: a second drop 2 thinks later is not hit_other", not again, LOG[#LOG])
  check("on: it is the pill's landing (v.hit_tank set)", Sc.v2.hit_tank == tl + 2, Sc.v2.hit_tank)
end

print("5. the wall interval with ally hits: verdict front branch")
do
  reset()
  C.BSV2_OTHER_SHELLS = true
  local st, world, info, S = mk({ iv = 47, ago = 5, armour = 31 })
  TER[WK] = C.T_HALFBUILD
  V2.hits_tab(st)[WK] = 4                  -- 1 hit left
  S.v2.ow_iv, S.v2.ow1 = 60, NOW - 10
  local why = V2.verdict(st, world, info, S, nil, NOW, X)
  check("on: pill 47 + ally 60 -> wall iv 26 < 40, 1 left: last_hit iv=26", why and why:find("^last_hit iv=26"), why)
  C.BSV2_OTHER_SHELLS = false
  local why2 = V2.verdict(st, world, info, S, nil, NOW, X)
  check("off: pill 47 >= 40: stay (old)", why2 == nil, why2)
  C.BSV2_OTHER_SHELLS = true
end

print("6. PAD_LEAVE_SURVIVE_TURN does not hold when ally hits outpace the base")
do
  reset()
  local PS0 = C.PAD_LEAVE_SURVIVE_TURN
  C.PAD_LEAVE_SURVIVE_TURN = true
  local st, world, info, S = mk({ iv = 20, ago = 1, armour = 4 })
  TER[WK] = C.T_HALFBUILD
  V2.hits_tab(st)[WK] = 4
  info.tank_angle, info.direction = 191, 191
  C.BSV2_OTHER_SHELLS = false
  local hold_off = V2.leave_hold(st, info, S, nil, NOW, X, "bsv2", "last_hit", nil)
  check("off: armour short, the wall stands: hold (stay to gain)", hold_off == true, hold_off)
  C.BSV2_OTHER_SHELLS = true
  S.v2.ot_iv, S.v2.ot1 = 30, NOW - 3
  local hold_on = V2.leave_hold(st, info, S, nil, NOW, X, "bsv2", "other_shells", nil)
  check("on: ally iv 30 <= 46: no gain, go", hold_on == false, hold_on)
  if HAS_PRINT2 then
    check("on: PAD_LEAVE_GO go=no_gain", (log_has("PAD_LEAVE_GO") or ""):find("go=no_gain", 1, true) ~= nil, log_has("PAD_LEAVE_GO"))
  end
  C.PAD_LEAVE_SURVIVE_TURN = PS0
end

C.BSV2_OTHER_SHELLS = K0
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
