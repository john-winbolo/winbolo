-- =========================================================================
-- test_base_shield_v2_sched.lua -- standalone unit tests (2026-12-06) for
-- C.BASE_SHIELD_V2_SCHED (G2), C.BASE_SHIELD_V2_STAY (G3), the angry-pill
-- start gate (BASE_SHIELD_ANGRY_SKIP) and C.WSIM_PILL_COOLDOWN_STEP (G4).
--   1. hits per square: full wall 5, half wall life - n, unknown 1, forest 1;
--      repair after hit 4 (iv >= 50; else 3) or at an unknown half wall.
--   2. track: fire gaps make the measured interval; a landing on the wall
--      adds one hit; the measured interval beats the anger model.
--   3. gate: repair only with interval >= 45, stepping on 1-2 gt after a
--      landing on the wall; build when exposed 1-2 gt after a tank landing.
--   4. farm_ok: one harvest trip per gap, only when it ends before the
--      next repair walk (repair_due); 4b. sustain harvests under the target.
--   5. bsv2_sustain: hold when knocked off the park point; builder dead.
--   6. verdict rows; hold_fire.
--   7. start gate: calm pill starts; angry pill skips (logged, base
--      blocked); angry pill that calms before arrival starts; pill angered
--      mid-loop: leave at the right hit count.
--   8. anger to interval mapping: the proxy and the engine ladder.
--   9. G4: push_fixes sends pill_cooldown_step; opts.iv in builder_trip_hit.
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_base_shield_v2_sched.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })
_G.print2 = function(s) LOG[#LOG + 1] = tostring(s) end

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
local function count_log(pat)
  local n = 0
  for i = 1, #LOG do if LOG[i]:find(pat) then n = n + 1 end end
  return n
end
local X = { pill_range = 2048, pill_attack_ticks = 100, pill_attack_min_ticks = 6,
            pill_angry_divisor = 2, pill_cooldown_ticks = 32, lgm_build_ticks = 20,
            shell_damage = 5, tank_full_armour = 40, tank_full_shells = 40 }
local TX, TY = 102, 131
local PMX, PMY = 99, 131          -- pill 3 W of the pad
local function reset()
  for k in pairs(TER) do TER[k] = nil end
  for i = #LOG, 1, -1 do LOG[i] = nil end
  C.SHOT_SIM_ENGINE_EXACT = true
  C.BASE_SHIELD_V2_PLAN, C.BASE_SHIELD_V2_SCHED, C.BASE_SHIELD_V2_STAY = true, true, true
end
-- one loop record: pad, pill, the wall the plan gives, the park point
local function mk(opts)
  opts = opts or {}
  local pill = { mx = PMX, my = PMY, anger = opts.anger or 0, anger_tick = opts.anger_tick or 1000,
                 owner = "hostile", health = 15 }
  local state = { tick = 1000, perc = { enemy_tanks = {}, pill_threats = { { pill = pill, id = 15, dist = 3 } } },
                  builder = { mode = "opportunistic" } }
  local world = { pills = { [15] = pill }, bases = {}, pill_at = {}, base_at = {} }
  local walls, pk = V2.plan(state, world, pill, TX, TY)
  local info = { tankx = pk.wx, tanky = pk.wy, man_status = C.LGM_INTANK, trees = opts.trees or 8,
                 armour = opts.armour or 10, shells = opts.shells or 40, objects = {}, base = { x = TX, y = TY } }
  local S = { bmx = TX, bmy = TY, pill = pill, park = pk, walls = {}, built = {} }
  for _, w in ipairs(pk.wsq) do S.walls[#S.walls + 1] = { mx = w.mx, my = w.my } end
  state._bss = S
  return state, world, info, S, pk, walls
end

reset()
local st0, _, _, S0, pk0, w0 = mk()
local W = S0.walls[1]
local WK = W.my * 256 + W.mx
print(string.format("setup: pad (%d,%d) pill (%d,%d) wall (%d,%d) park (%d,%d) margin %d",
  TX, TY, PMX, PMY, W.mx, W.my, pk0.i, pk0.j, pk0.margin))
check("setup: one new wall", #w0 == 1)

print("1. hits per square, repair rule")
reset()
do
  local st = {}
  check("no wall: 0 hits left", V2.hits_left(st, W.mx, W.my) == 0)
  TER[WK] = C.T_BUILDING
  check("full wall: 5", V2.hits_left(st, W.mx, W.my) == 5)
  check("full wall: no repair", not V2.needs_repair(st, W.mx, W.my))
  TER[WK] = C.T_HALFBUILD
  check("half wall, count unknown: 1 left", V2.hits_left(st, W.mx, W.my) == 1)
  check("half wall, count unknown: repair", V2.needs_repair(st, W.mx, W.my))
  V2.hits_tab(st)[WK] = 1
  check("half wall hit 1: 4 left", V2.hits_left(st, W.mx, W.my) == 4)
  check("hit 1: no repair", not V2.needs_repair(st, W.mx, W.my))
  V2.hits_tab(st)[WK] = 2
  check("hit 2: no repair", not V2.needs_repair(st, W.mx, W.my))
  V2.hits_tab(st)[WK] = 3
  -- C.BSV2_REPAIR_ONE_LEFT off: the old hit-3 rule (test_bsv2_repair_one_left.lua has the new one)
  local ONE_LEFT0, AT_ONCE0 = C.BSV2_REPAIR_ONE_LEFT, C.BSV2_REPAIR_AT_ONCE
  C.BSV2_REPAIR_ONE_LEFT = false
  C.BSV2_REPAIR_AT_ONCE = false   -- test_bsv2_repair_at_once.lua has the send-early rule
  check("hit 3, no interval (short rule): 2 left, repair",
        V2.hits_left(st, W.mx, W.my) == 2 and V2.needs_repair(st, W.mx, W.my))
  check("hit 3, iv 100: no repair (wait for 1 hit left)", not V2.needs_repair(st, W.mx, W.my, 100))
  check("hit 3, iv 49 (< BSV2_REPAIR_LATE_MIN_IV 50): repair", V2.needs_repair(st, W.mx, W.my, 49))
  check("repair_at_hits: iv 50 -> 4, iv 49 -> 3, nil -> 3",
        V2.repair_at_hits(50) == 4 and V2.repair_at_hits(49) == 3 and V2.repair_at_hits(nil) == 3)
  C.BSV2_REPAIR_ONE_LEFT, C.BSV2_REPAIR_AT_ONCE = ONE_LEFT0, AT_ONCE0
  V2.hits_tab(st)[WK] = 4
  check("hit 4, iv 100: 1 left, repair", V2.hits_left(st, W.mx, W.my) == 1
        and V2.needs_repair(st, W.mx, W.my, 100))
  TER[WK] = C.T_FOREST
  check("forest: 1 left", V2.hits_left(st, W.mx, W.my) == 1)
end

-- fire stub: the pill's last fire tick
local FIRE = nil
local real_pnf = QR.pill_next_fire
QR.pill_next_fire = function(p, info, now, x) return (FIRE or now) + 100, 100, FIRE end

print("2. track")
reset()
do
  local st, w, info, S = mk({ anger = 1 })
  TER[WK] = C.T_BUILDING
  FIRE = 1000; V2.track(st, w, info, S, 1000, X)
  check("first fire: no interval yet", S.v2.iv == nil)
  check("full wall, fire in flight: not counted yet (0)", V2.hits_tab(st)[WK] == 0, V2.hits_tab(st)[WK])
  V2.track(st, w, info, S, 1001, X)
  check("full wall next tick: still 0", V2.hits_tab(st)[WK] == 0, V2.hits_tab(st)[WK])
  TER[WK] = C.T_HALFBUILD   -- the engine: the first hit leaves a half wall
  V2.track(st, w, info, S, 1016, X)
  check("full wall seen, now half: count 1 (not unknown)", V2.hits_tab(st)[WK] == 1, V2.hits_tab(st)[WK])
  local I0, meas0 = V2.interval(st, S, X, 1000)
  check("no measure: the anger model (anger 1 = 3 hits: 6)", I0 == 6 and not meas0, I0)
  FIRE = 1050; V2.track(st, w, info, S, 1050, X)
  check("second fire 50 later: measured 50", S.v2.iv == 50, S.v2.iv)
  local I1, meas1 = V2.interval(st, S, X, 1050)
  check("measured interval beats the model", I1 == 50 and meas1, I1)
  check("landing on the wall: count 2 (two fires)", V2.hits_tab(st)[WK] == 2, V2.hits_tab(st)[WK])
  check("landing tick recorded", S.v2.land[WK] and S.v2.land[WK] > 1050, S.v2.land[WK])
  FIRE = 1051; V2.track(st, w, info, S, 1051, X)
  check("a fire 1 gt later is the same fire (no count)", V2.hits_tab(st)[WK] == 2)
  FIRE = 1400; V2.track(st, w, info, S, 1400, X)
  check("gap 350 > 100: no new interval (a missed fire)", S.v2.iv == 50, S.v2.iv)
  if HAS_PRINT2 then
    check("land logged", count_log("BASE_SHIELD_V2 t=%d+ land") >= 1 or count_log(" land pad=") >= 1, LOG[#LOG])
  end
end

print("3. gate")
reset()
do
  local st, w, info, S = mk()
  TER[WK] = C.T_HALFBUILD
  S.v2 = { land = {}, f1 = 1000, iv = 50 }
  local walk = V2.walk_gt(info.tankx / 256, info.tanky / 256, W.mx, W.my)
  S.v2.land[WK] = 1000 + 3
  local okn, sent = 0, {}
  for now = 1000, 1060 do
    local ok = V2.gate(st, w, info, S, W, "repair", now, X)
    if ok then okn = okn + 1; sent[#sent + 1] = (now + walk - 1003) % 50 end
  end
  check("repair, iv 50: sent only on arrival 1-2 gt after a landing", okn == 2 and sent[1] == 1 and sent[2] == 2,
        okn .. " " .. table.concat(sent, ","))
  S.v2.iv = 40
  local ONE_LEFT1 = C.BSV2_REPAIR_ONE_LEFT
  C.BSV2_REPAIR_ONE_LEFT = false   -- the old fixed gate 45
  local any = false
  for now = 1000, 1060 do if V2.gate(st, w, info, S, W, "repair", now, X) then any = true end end
  check("repair, iv 40 < 45 (BSV2_REPAIR_ONE_LEFT off): never", not any)
  C.BSV2_REPAIR_ONE_LEFT = ONE_LEFT1
  S.v2.iv = 50; S.v2.land[WK] = nil
  local ok, why = V2.gate(st, w, info, S, W, "repair", 1010, X)
  check("repair with no landing seen: wait", not ok and why == "no_landing_seen", why)
  -- not firing (no fire for > 3 intervals): go now
  S.v2.f1 = 500
  check("pill quiet: repair goes now", V2.gate(st, w, info, S, W, "repair", 1010, X))
  -- build when exposed: 1-2 gt after a tank landing
  TER[WK] = nil
  S.v2 = { land = {}, f1 = 1000, iv = 100, land_tank = 1004 }
  local bt = {}
  for now = 1000, 1010 do if V2.gate(st, w, info, S, W, "build", now, X) then bt[#bt + 1] = now - 1004 end end
  check("build, iv 100: sent 1-2 gt after the tank landing", #bt == 2 and bt[1] == 1 and bt[2] == 2, table.concat(bt, ","))
  S.v2.iv = 30
  local any2 = false
  for now = 1000, 1010 do if V2.gate(st, w, info, S, W, "build", now, X) then any2 = true end end
  check(string.format("build, iv 30: walk %d + 35 > left: never", walk), not any2)
  -- no wall yet: the shells land on the tank. A seen tank hit (armour drop,
  -- track) opens the window even when the predicted landing is later.
  S.v2 = { land = {}, f1 = 1000, iv = 100, land_tank = 1025, hit_tank = 1012 }
  local ht = {}
  for now = 1005, 1024 do if V2.gate(st, w, info, S, W, "build", now, X) then ht[#ht + 1] = now - 1012 end end
  check("no wall, seen tank hit at 1012 (predicted 1025): sent 1-2 gt after the hit",
        #ht == 2 and ht[1] == 1 and ht[2] == 2, table.concat(ht, ","))
  -- a landing on the work square from the pill opens it too
  S.v2 = { land = { [WK] = 1012 }, f1 = 1000, iv = 100 }
  local ws = {}
  for now = 1005, 1024 do if V2.gate(st, w, info, S, W, "build", now, X) then ws[#ws + 1] = now - 1012 end end
  check("no wall, landing on the wall square: sent 1-2 gt after", #ws == 2 and ws[1] == 1, table.concat(ws, ","))
  -- quiet: no landing for a whole interval (missed fires): go now
  S.v2 = { land = {}, f1 = 1150, iv = 100, land_tank = 1000 }
  check("no landing for > one interval: build goes now", V2.gate(st, w, info, S, W, "build", 1150, X))
  S.v2.iv = 30
  local okq, whyq = V2.gate(st, w, info, S, W, "build", 1150, X)
  check("quiet but walk + 35 > iv 30: wait", not okq and (whyq or ""):find("quiet") ~= nil, whyq)
  -- no fire seen yet, tank exposed: a build waits up to one interval from
  -- the loop start (t0) for the first fire (c_far Dec 6: man shot on the
  -- wall square by the pill's first shell)
  S.v2 = { land = {}, iv = 100, t0 = 1000 }
  local okf, whyf = V2.gate(st, w, info, S, W, "build", 1050, X)
  check("no fire yet, 50 gt into the loop: wait for the first fire",
        not okf and (whyf or ""):find("^first_fire") ~= nil, whyf)
  check("no fire yet, one interval passed: build goes", V2.gate(st, w, info, S, W, "build", 1100, X))
  check("no fire yet: a repair is not held", V2.gate(st, w, info, S, W, "repair", 1050, X))
  S.v2.t0 = nil
  check("no loop start known: build goes", V2.gate(st, w, info, S, W, "build", 1050, X))
end

print("3b. track: a seen tank hit")
reset()
do
  local st, w, info, S = mk()
  FIRE = 1000
  info.armour = 20; V2.track(st, w, info, S, 1000, X)
  check("first tick: no hit", S.v2.hit_tank == nil)
  info.armour = 15; V2.track(st, w, info, S, 1010, X)
  check("armour 20 -> 15 while the pill fires: hit at 1010", S.v2.hit_tank == 1010, S.v2.hit_tank)
  info.armour = 20; V2.track(st, w, info, S, 1011, X)
  check("a refill is no hit", S.v2.hit_tank == 1010, S.v2.hit_tank)
end

print("5b. base_shield_sustain: a shove off the pad keeps the loop")
reset()
do
  local st, w, info, S = mk()
  local b = st.builder
  local b12 = { mx = TX, my = TY, owner = "friendly" }
  w.base_at[TY * C.MAP_W + TX] = { id = 12, base = b12 }
  local goal = { kind = "refuel_at_base", mx = TX, my = TY }
  info.tankx, info.tanky = (TX + 1) * 256 + 20, TY * 256 + 128   -- one square E, off the pad tile
  B.base_shield_sustain(st, w, info, goal, b)
  check("shoved one square off the pad: loop kept", st._bss == S, tostring(st._bss))
  check("no end logged", count_log("SUSTAIN t=%d+ end") == 0, LOG[#LOG])
  info.tankx = (TX + 2) * 256 + 20                                   -- two squares E
  B.base_shield_sustain(st, w, info, goal, b)
  if HAS_PRINT2 then
    check("two squares off: loop ends (off_pad)", st._bss == nil and count_log("why=off_pad") == 1, LOG[#LOG])
  end
  st._bss = S
  info.tankx = (TX + 1) * 256 + 20
  goal = { kind = "explore" }
  B.base_shield_sustain(st, w, info, goal, b)
  if HAS_PRINT2 then
    check("goal change: loop ends", st._bss == nil and count_log("why=goal=explore") == 1, LOG[#LOG])
  end
end

print("4. farm_ok: a harvest trip in the gap before the next repair")
reset()
do
  local st, w, info, S = mk()
  TER[WK] = C.T_BUILDING
  local fc = { mx = TX + 3, my = TY }
  local tx, ty = info.tankx / 256, info.tanky / 256
  local T = 2 * V2.walk_gt(tx, ty, fc.mx, fc.my) + C.BSV2_HARVEST_GT + 20
  local WR = V2.walk_gt(tx, ty, W.mx, W.my)
  local function gap_of(due, now) return due + C.BSV2_STEP_ON_LO - WR - now - C.BSV2_FARM_SPARE_GT end
  print(string.format("  trip %d gt (walk out+back, harvest %d, build 20), repair walk %d gt, spare %d",
    T, C.BSV2_HARVEST_GT, WR, C.BSV2_FARM_SPARE_GT))
  -- just repaired: full wall, last landing 990 (hit 4, before the repair)
  S.v2 = { land = { [WK] = 990 }, iv = 100, f1 = 974, gap_farms = 0 }
  local due, R, n = V2.repair_due(st, S, info, 1000, X)
  check("full wall, landing done: due = 990 + 4 x 100 = 1390 (hit 4 of 4, n 0)",
        due == 1390 and R == 4 and n == 0, tostring(due) .. " " .. tostring(n))
  local ok, why, trip, gap = V2.farm_ok(st, S, info, fc, 1000, X)
  check(string.format("gap %d >= trip %d: go", gap_of(1390, 1000), T), ok and trip == T
        and gap == gap_of(1390, 1000), why)
  -- shell in flight at the full wall: it is hit 1
  S.v2.land[WK] = 1010
  due = V2.repair_due(st, S, info, 1000, X)
  check("full wall, shell in flight (lands 1010): due = 1010 + 3 x 100 = 1310", due == 1310, due)
  -- one trip per gap
  S.v2.land[WK] = 990; S.v2.gap_farms = 1
  ok, why = V2.farm_ok(st, S, info, fc, 1000, X)
  check("second trip in the same gap: no", not ok and why == "gap_trips", why)
  S.v2.gap_farms = 0
  -- half wall after hit 3 (landed 1300): repair due at hit 4 = 1400
  TER[WK] = C.T_HALFBUILD; V2.hits_tab(st)[WK] = 3
  S.v2.land[WK] = 1300; S.v2.f1 = 1284
  due = V2.repair_due(st, S, info, 1310, X)
  check("hit 3 landed 1300: due 1400", due == 1400, due)
  ok, why, trip, gap = V2.farm_ok(st, S, info, fc, 1310, X)
  check(string.format("gap %d < trip %d: no trip (the repair goes first)", gap_of(1400, 1310), T),
        not ok and why:find("^gap") and gap == gap_of(1400, 1310), why)
  -- the boundary: the last tick the trip fits
  local last = 1400 + C.BSV2_STEP_ON_LO - WR - C.BSV2_FARM_SPARE_GT - T
  V2.hits_tab(st)[WK] = 2; S.v2.land[WK] = 1300   -- due 1300 + 2 x 100 = 1500
  local lastb = last + 100
  ok = V2.farm_ok(st, S, info, fc, lastb, X)
  check(string.format("hit 2, due 1500: go at %d (gap = trip)", lastb), ok)
  ok = V2.farm_ok(st, S, info, fc, lastb + 1, X)
  check(string.format("hit 2, due 1500: no at %d (1 gt late)", lastb + 1), not ok)
  -- hit 4: due now
  V2.hits_tab(st)[WK] = 4
  ok, why = V2.farm_ok(st, S, info, fc, 1310, X)
  check("hit 4 (1 left): no trip", not ok, why)
  -- short interval: repair after hit 3; hit 2 landed 1000, iv 49 -> due 1049
  -- (C.BSV2_REPAIR_ONE_LEFT off: the old rule)
  local ONE_LEFT2 = C.BSV2_REPAIR_ONE_LEFT
  C.BSV2_REPAIR_ONE_LEFT = false
  V2.hits_tab(st)[WK] = 2; S.v2.land[WK] = 1000; S.v2.iv = 49; S.v2.f1 = 990
  due, R = V2.repair_due(st, S, info, 1000, X)
  check("iv 49: repair at hit 3, due 1049", due == 1049 and R == 3, tostring(due) .. " R" .. tostring(R))
  ok = V2.farm_ok(st, S, info, fc, 1000, X)
  check("iv 49: no trip", not ok)
  -- on: repair at hit 4 (1 left), due one interval later
  C.BSV2_REPAIR_ONE_LEFT = true
  due, R = V2.repair_due(st, S, info, 1000, X)
  check("iv 49, BSV2_REPAIR_ONE_LEFT: repair at hit 4, due 1098", due == 1098 and R == 4,
        tostring(due) .. " R" .. tostring(R))
  C.BSV2_REPAIR_ONE_LEFT = ONE_LEFT2
  -- unknown count: due now
  V2.hits_tab(st)[WK] = -1; S.v2.iv = 100
  ok = V2.farm_ok(st, S, info, fc, 1000, X)
  check("unknown count: no trip", not ok)
  -- pill quiet (no fire in 3 intervals): no timing
  V2.hits_tab(st)[WK] = 3; S.v2.f1 = 600
  ok = V2.farm_ok(st, S, info, fc, 1000, X)
  check("pill quiet: go", ok)
end

print("4b. bsv2_sustain: harvest under BSV2_TREE_TARGET")
reset()
do
  local st, w, info, S = mk({ trees = 6 })
  TER[WK] = C.T_BUILDING
  TER[TY * 256 + TX + 3] = C.T_FOREST
  local b = st.builder
  S.v2 = { land = { [WK] = 990 }, iv = 100, f1 = 974 }
  B.bsv2_sustain(st, w, info, b, S, 1000, X)
  check("wall full, trees 6 (>= reserve 3, < target 12): farm", b.bss and b.bss.act == "farm",
        b.bss and b.bss.act)
  b.bss = nil; info.trees = C.BSV2_TREE_TARGET
  B.bsv2_sustain(st, w, info, b, S, 1000, X)
  check("trees at target: no order", b.bss == nil, b.bss and b.bss.act)
  b.bss = nil; info.trees = 6
  TER[WK] = C.T_HALFBUILD; V2.hits_tab(st)[WK] = 4; S.v2.land[WK] = 990
  B.bsv2_sustain(st, w, info, b, S, 1000, X)
  check("hit 4 and trees 6: the repair, not the harvest",
        b.bss and (b.bss.act == "build" or b.bss.act == "hold") and b.bss.act ~= "farm",
        b.bss and b.bss.act)
  b.bss = nil
  st._bss.v2.out_kind = "repair"
  B.bsv2_sustain(st, w, info, b, S, 1001, X)
  check("back from a repair: a new gap (gap_farms 0)", S.v2.gap_farms == 0, S.v2.gap_farms)
end

print("5. bsv2_sustain")
reset()
do
  local st, w, info, S = mk()
  local b = st.builder
  info.tankx = info.tankx + 300
  B.bsv2_sustain(st, w, info, b, S, 1000, X)
  check("knocked 300 wu off the park point, wall to build: hold", b.bss and b.bss.act == "hold", b.bss and b.bss.act)
  info.tankx = info.tankx - 300
  -- a shell hit shoves the tank about 120 wu: the loop goes on (no off_park)
  info.tankx = info.tankx + 120
  b.bss = nil
  B.bsv2_sustain(st, w, info, b, S, 1000, X)
  check("shoved 120 wu: no off_park hold, the build goes", b.bss and b.bss.act == "build"
        and not (b.bss.why or ""):find("off_park"), b.bss and (b.bss.act .. " " .. tostring(b.bss.why)))
  info.tankx = info.tankx - 120
  info.man_status = C.LGM_DEAD
  b.bss = nil
  B.bsv2_sustain(st, w, info, b, S, 1000, X)
  check("builder dead: no order", b.bss == nil)
  if HAS_PRINT2 then
    check("give_up logged", count_log("give_up") >= 1)
  end
  info.man_status = C.LGM_INTANK
  S.v2 = { land = {} }
  B.bsv2_sustain(st, w, info, b, S, 1000, X)
  check("pill quiet: build the wall", b.bss and b.bss.act == "build" and b.wall_target
        and b.wall_target.mx == W.mx and b.wall_target.my == W.my, b.bss and b.bss.act)
  check("tree reserve 3", (b.need_trees or 0) >= 3)
end

print("6. verdict, hold_fire")
reset()
do
  local st, w, info, S = mk()
  TER[WK] = C.T_BUILDING
  S.v2 = { land = {}, f1 = 1000, iv = 50 }
  check("wall up, iv 50: stay", V2.verdict(st, w, info, S, 100, 1010, X) == nil)
  st.perc.enemy_tanks = { { wx = info.tankx + 3 * 256, wy = info.tanky } }
  check("enemy tank 3 away, clear line: leave", V2.verdict(st, w, info, S, 100, 1010, X) == "enemy_tank")
  st.perc.enemy_tanks = {}
  local r = V2.verdict(st, w, info, S, 10, 1010, X)
  check("base armour 10 < 15, tank not full: leave", r and r:find("base_armour=10<15"), r)
  info.armour = 40
  check("base armour 10, tank full: stay", V2.verdict(st, w, info, S, 10, 1010, X) == nil)
  -- hold_fire
  _G.KEY_SHOOT = 0x10
  st.tick = 1010
  local a = U.aim_at(info.tankx, info.tanky, PMX * 256 + 128, PMY * 256 + 128)
  info.tank_angle = a
  local k = V2.hold_fire(st, info, 0x10 + 1, nil)
  check("gun on the pill: shoot cleared", k == 1, k)
  info.tank_angle = (a + 64) % 256
  k = V2.hold_fire(st, info, 0x10 + 1, nil)
  check("gun 90 deg off: shoot kept", k == 0x11, k)
end

print("7. start gate")
local real_guns = QR.guns_at
local function gate_case(anger, anger_tick, arrive, now, armour)
  reset()
  local st, w, info = mk({ anger = anger, anger_tick = anger_tick, armour = armour or 10 })
  st._bss = nil
  local p = w.pills[15]
  QR.guns_at = function() return { { id = 15, p = p } } end
  _G.cpf_estimate_tank_travel_ticks = function() return arrive end
  local b = { mx = TX, my = TY, owner = "friendly" }
  local skip = V2.start_skip(st, w, info, b, TX + 20, TY, now)
  return skip, st
end
do
  local need = V2.refuel_need_gt({}, { armour = 10, shells = 40 }, X)
  -- armour 10 -> 40: 30 / 5 = 6 gives x 46 + 46 entry = 322 gt
  check("refuel need: armour 10 -> 40, shells full: 46 + 6x46 = 322", need == 322, need)
  check("refuel need: shells 30 -> 40 adds 10 x 7.5", V2.refuel_need_gt({}, { armour = 40, shells = 30 }, X) == 46 + 75)
  check("sustainable: iv 45", V2.sustainable(45, 10000))
  check("sustainable: iv 25, 5x25 = 125 < 322: no", not V2.sustainable(25, 322))
  check("sustainable: iv 25, need 121: yes", V2.sustainable(25, 121))
  local skip = gate_case(0, 1000, 50, 1000)
  check("calm pill: start", skip == false)
  local st
  skip, st = gate_case(1.0, 1000, 50, 1000)
  check("angry pill (anger 1.0): skip", skip == true)
  if HAS_PRINT2 then
    check("ANGRY_SKIP logged with pill, anger, iv, source, need",
          count_log("^BASE_SHIELD_ANGRY_SKIP t=1000 base=%(102,131%) pill=%(99,131%) anger=1.00 iv_now=6%(model%) iv_arrive=6%(model%) arrive=%+50 need=322") == 1,
          LOG[#LOG])
  end
  local bk = U.mkey(TX, TY)
  check("base blocked for refuel", st.blocked and st.blocked[bk] and st.blocked[bk] > 1000, st.blocked and st.blocked[bk])
  -- anger 0.5 at t=0 (2 hits proxy: 25); arrival 2000 gt later the decay
  -- (1/3000 a gt) leaves 0.5 - 0.667 < 0: calm, 100.
  skip = gate_case(0.5, 0, 2000, 0)
  check("angry now (iv 25), calm at arrival: start", skip == false)
  check("no skip log", count_log("ANGRY_SKIP") == 0)
  skip = gate_case(0.5, 0, 50, 0)
  check("same pill, arrival 50 gt: skip", skip == true)
  -- engine ladder from seen hits: 2 hits at t=0: 100 -> 50 -> 25; +1 per
  -- 32 gt of calm: back to 45 after 20 x 32 = 640 gt.
  reset()
  do
    local _, w = mk()
    local p = w.pills[15]
    p._eng_hits = { 0, 0 }
    local I, src = V2.est_interval({}, p, 0, X)
    check("engine: 2 hits = 25", I == 25 and src == "engine", I)
    I = V2.est_interval({}, p, 640, X)
    check("engine: 640 gt later = 45", I == 45, I)
  end
  QR.guns_at = real_guns
end
do
  -- pill angered mid-loop: measured iv 25, no repair; armour 10 -> 40
  -- rest = 322 - 46 = 276 gt. Stay while left x 25 >= 276 cannot hold
  -- (5 x 25 = 125), so stay until the last hit, then leave.
  reset()
  local st, w, info, S = mk()
  TER[WK] = C.T_BUILDING
  S.v2 = { land = {}, f1 = 1000, iv = 25 }
  local left_at = nil
  for n = 0, 4 do
    if n == 0 then TER[WK] = C.T_BUILDING else TER[WK] = C.T_HALFBUILD; V2.hits_tab(st)[WK] = n end
    local r = V2.verdict(st, w, info, S, 100, 1010, X)
    if r and not left_at then left_at = n end
  end
  check("angered mid-loop (iv 25): leave after hit 4 (1 hit left)", left_at == 4, left_at)
  -- the same, nearly full: rest = 46 x 1 = 46 <= 2 x 25: stays to the end
  info.armour = 35
  TER[WK] = C.T_HALFBUILD; V2.hits_tab(st)[WK] = 3
  check("iv 25, 2 hits left, rest 46 gt: stay", V2.verdict(st, w, info, S, 100, 1010, X) == nil)
  info.armour = 10
  S.v2.iv = 6
  TER[WK] = C.T_BUILDING
  local r = V2.verdict(st, w, info, S, 100, 1010, X)
  check("iv 6 < 12: leave at once (5 x 6 = 30 < 276)", r and r:find("^iv=6<12"), r)
end

print("8. anger to interval")
do
  local rows = {}
  for _, a in ipairs({ 0, 0.1, 0.3333, 0.34, 0.6666, 0.7, 1.0 }) do
    rows[#rows + 1] = string.format("%.4f->%d", a, KLK.pill_reload(a, X))
  end
  print("     proxy: " .. table.concat(rows, " "))
  check("proxy 0 = 100", KLK.pill_reload(0, X) == 100)
  check("proxy one bump = 50", KLK.pill_reload(0.3333, X) == 50)
  check("proxy two bumps = 25", KLK.pill_reload(0.6666, X) == 25)
  check("proxy 3 bumps = 6 (engine 12: pessimistic)", KLK.pill_reload(1.0, X) == 6
        and PS.engine_reload({ 0, 0, 0 }, 0, X) == 12)
  local lad = {}
  for h = 0, 5 do
    local hs = {}
    for i = 1, h do hs[i] = 0 end
    lad[#lad + 1] = PS.engine_reload(hs, 0, X)
  end
  print("     engine ladder hits 0..5: " .. table.concat(lad, ","))
  check("engine ladder 100,50,25,12,6,6", table.concat(lad, ",") == "100,50,25,12,6,6")
  check("engine calm: 6 + 1 per 32 gt (192 gt: 12)", PS.engine_reload({ 0, 0, 0, 0 }, 192, X) == 12)
end

print("9. G4 push field; opts.iv")
do
  local CW = require("cworldsim")
  local got
  _G.wsim_set_fixes = function(t) got = t end
  CW.reset_fixes()
  C.WSIM_PILL_COOLDOWN_STEP = true
  CW.push_fixes()
  check("push_fixes sends pill_cooldown_step = true", got and got.pill_cooldown_step == true)
  got = nil
  CW.push_fixes()
  check("unchanged: not sent again", got == nil)
  C.WSIM_PILL_COOLDOWN_STEP = false
  CW.push_fixes()
  check("knob off: sent false", got and got.pill_cooldown_step == false)
  _G.wsim_set_fixes = nil
  CW.reset_fixes()
  C.WSIM_PILL_COOLDOWN_STEP = true
  -- bsv2_iv: the measured interval keyed by pill square
  reset()
  local st, _, _, S = mk()
  S.v2 = { iv = 37 }
  local t = B.bsv2_iv(st)
  check("bsv2_iv: measured interval by pill key", t and t[PMY * 256 + PMX] == 37)
  C.BASE_SHIELD_V2_SCHED = false
  check("bsv2_iv: SCHED off: nil", B.bsv2_iv(st) == nil)
end
QR.pill_next_fire = real_pnf

print(string.format("%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
