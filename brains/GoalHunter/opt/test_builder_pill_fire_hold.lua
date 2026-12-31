-- =========================================================================
-- test_builder_pill_fire_hold.lua -- standalone unit tests (2026-12-10) for
-- C.BUILDER_HOLD_UNDER_PILL_FIRE: predict where the hostile pills' shells
-- land over the builder's trip (out, build, back) and refuse the send only
-- when a predicted shell kills him. danger.pill_shot_predict,
-- builder.lua send_refused, builder_pool.pill_fire_reject.
-- Arena p1_builder_out_under_pill_fire: with only the certain-death check
-- the bot sent its builder to a tree (game 1218) and a pill rebuild (game
-- 4574) while pill #0 shot the tank; both builders died.
--   0. knobs: on by default, off in KEEL and MAST.
--   1. a predicted hit refuses: the builder walks into the pill's fire line.
--   2. the same layout with the trip off the fire line sends (close log).
--   3. a shell already in the air on his trip refuses.
--   4. the tank out of the pill's range: no shot, send.
--   5. the two arena deaths (recorded tank track, shells, builder walk):
--      the prediction catches the shell that killed him.
--   6. lag: ping_ms shifts the trip and widens each fire tick.
--   7. exempt sends, the builder pool row, the quick repair row.
--   8. knob off: no prediction, no log.
--   9. the pill's reload as we see it (danger.note_pill_fire): a calm
--      pill seen firing every 6 ticks is predicted at 6, not 100.
--  10. steer (C.BUILDER_SEND_STEER_PATHS): death 1 is sent with the tank
--      on a candidate path; death 2 is refused (no candidate helps).
--  11. the steer margin on our tank (C.BUILDER_SEND_STEER_MARGIN_TANK):
--      the panic-drop arena death, an enemy shell 118 wu off the track.
--  12. a pill shot ends on the square it stands on after its fire tick
--      (C.PILL_SHOT_PRED_FIRE_SQUARE): arena ex2_bss_on t=775, the
--      half wall between the pill and the tank stops the shell.
--  13. the send margins as the engine kills (C.BUILDER_SEND_MARGIN_EXACT):
--      the ex2 wall send, a front hit with a back exit and a front exit.
--  14. knockback in the send sim (C.BUILDER_SIM_TANK_MOVE): a hit pushes
--      our tank's track; a later shell misses it and kills him.
--  15. our own move while he is out (C.BUILDER_SIM_TANK_MOVE): a goal
--      change whose plan kills him keeps the old path; runs on a goal
--      change and every BUILDER_OUT_RESIM_EVERY ticks only.
--  16. the kill radius from the rules (C.BUILDER_SEND_KILL_FROM_RULES): a
--      blast 268 wu from him is outside 128 + 128 and inside 144 + 128.
--  17. a forest an earlier shell cleared (C.SHELL_PRED_FOREST_CLEAR).
--  18. our tank pushed out of the new pill (C.PLACE_NUDGE_SIM): a shell
--      that ends on the still tank misses the pushed one and hits the
--      pill he builds; knob off: sent as today.
--  19. the send ends the tank's build goal (C.BUILDER_SEND_GOAL_END_TRACK):
--      the dead-reckoned track; pushed and driving, a shell misses the
--      tank and hits the pill: refused.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_builder_pill_fire_hold.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
local function cap(...)
  local t = {}
  for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
  LOG[#LOG + 1] = table.concat(t, "")
end
package.loaded["print2"] = cap
_G.print2 = cap
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = function() return os.clock() * 1e6 end
_G.cpf_dijkstra_lookup_by_kind = function() return 10 end
_G.cpf_dijkstra_trace_path_by_kind = function() return nil end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.cpf_lgm_travel_ticks_map = function() return 10 end
_G.KIND_NORMAL = 0
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE = 1
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
if not math.atan2 then math.atan2 = function(y, x) return math.atan(y, x) end end

-- Grass everywhere, and the forest beside the arena fight (recording
-- keyframe): x 104..105 on y 127, x 104..106 on y 128..129.
local FOREST = {}
for _, xy in ipairs({ { 104, 127 }, { 105, 127 }, { 104, 128 }, { 105, 128 }, { 106, 128 },
                      { 104, 129 }, { 105, 129 }, { 106, 129 } }) do
  FOREST[xy[2] * 256 + xy[1]] = true
end
-- TT[key]: a terrain code that overrides the grass and forest (section 12).
local TT = {}
_G.get_terrain = function(mx, my)
  return TT[my * 256 + mx] or (FOREST[my * 256 + mx] and 5 or 7)
end
_G.cpf_lgm_man_speed = function(mx, my) return FOREST[my * 256 + mx] and 8 or 16 end

-- util.c utilCalcAngle / utilCalcDistance, for the straight walk stub.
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

-- The c-sim, for the steer candidates (section 10): brain_worldsim.c with
-- real speed and real turn. Our tank starts on its heading and speed,
-- turns toward each waypoint centre (grass 1, forest 0.5 bradians a tick,
-- an eighth for the first 6 ticks), speeds up 0.25 a tick to the square's
-- top speed (grass 12, forest 6), moves its residual (6 or more) on the
-- 16-way heading, and reaches a waypoint when it enters its square. After
-- the path it stands.
local WS = { path = nil, x = 0, y = 0, dir = 0, spd = 0, trk = {}, n = 0 }
_G.wsim_clear = function() WS.path, WS.cap = nil, nil end
-- The C real turn (brainWorldSimSetRealTurn): pct scales the turn rates.
_G.wsim_set_real_turn = function(on, pct) WS.tpct = on and (pct or 100) or 100 end
-- The C turn speed cap (brainWorldSimSetTurnCap); a clear turns it off.
_G.wsim_set_turn_cap = function(base, start, floor)
  WS.cap = (base or 0) > 0 and { base, start or 10, floor or 0 } or nil
end
_G.wsim_add_pill = function() end
_G.wsim_set_attack_target = function() end
_G.wsim_add_tank = function(wx, wy, dir, speed, ours)
  if ours then WS.x, WS.y, WS.dir, WS.spd = wx, wy, dir or 0, speed or 0 end
end
_G.wsim_set_path = function(p) WS.path = p end
local function dir16(a)
  if a <= 8 then return 0 end
  return (math.ceil((a - 8) / 16) * 16) % 256
end
_G.wsim_run = function(max)
  local x, y, wi, P = WS.x, WS.y, 1, WS.path or {}
  local ang, spd, resid, side, first = WS.dir, WS.spd / 4, 0, 0, 0
  for t = 1, max do
    if wi <= #P / 2 then
      local tx, ty = P[2 * wi - 1] * 256 + 128, P[2 * wi] * 256 + 128
      local forest = FOREST[bit.rshift(y, 8) * 256 + bit.rshift(x, 8)]
      local top, rate = forest and 6 or 12, (forest and 0.5 or 1) * (WS.tpct or 100) / 100
      local diff = calc_angle(x, y, tx, ty) - ang
      while diff > 128 do diff = diff - 256 end
      while diff <= -128 do diff = diff + 256 end
      if diff ~= 0 then
        local sd = diff < 0 and -1 or 1
        if sd ~= side then side, first = sd, 0 end
        if first < 6 then first = first + 1; rate = rate / 8 end
        if math.abs(diff) <= rate then ang = ang + diff else ang = ang + sd * rate end
        ang = ang % 256
      else
        side = 0
      end
      local brake_at = top
      if WS.cap and math.abs(diff) > WS.cap[2] then
        local cap = math.max(WS.cap[3], WS.cap[1] * (1 - math.min((math.abs(diff) - WS.cap[2]) / 70, 1)))
        if cap < top then top, brake_at = cap, cap + 1 end
      end
      if spd > brake_at then spd = math.max(0, spd - 0.25)
      elseif spd < top then spd = math.min(top, spd + 0.25) end
      resid = resid + math.floor(spd)
      if resid >= 6 then
        local ax, ay = calc_dist(dir16(ang), resid)
        x, y, resid = x + ax, y + ay, 0
      end
      if bit.rshift(x, 8) == P[2 * wi - 1] and bit.rshift(y, 8) == P[2 * wi] then wi = wi + 1 end
    end
    WS.trk[2 * t - 1], WS.trk[2 * t] = x, y
    WS.n = t
  end
  return { damage = 0 }
end
_G.wsim_our_track_long = function(max, out)
  local n = math.min(max, WS.n)
  for i = 1, 2 * n do out[i] = WS.trk[i] end
  return n, out
end

-- The walk sim: a recorded walk (WALK_FIX) when set, else straight at the
-- target centre at the square's man speed (lgmTravelTicksCore).
local WALK_FIX
_G.cpf_lgm_walk_path_wu = function(x, y, dmx, dmy, bx, by, maxt, stuck, out)
  if WALK_FIX then
    local n = #WALK_FIX / 2
    for i = 1, 2 * n do out[i] = WALK_FIX[i] end
    return n
  end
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
_G.cpf_lgm_walk_path = function(tmx, tmy, dmx, dmy, bx, by, maxt, stuck, out)
  return cpf_lgm_walk_path_wu(tmx * 256 + 128, tmy * 256 + 128, dmx, dmy,
                              bx, by, maxt, stuck, out)
end

local C       = require("constants")
-- These tests set the fixed BUILDER_SEND_STEER_MARGIN_WU. The lag-scaled
-- margin (64 at ping 0) has its own tests: test_steer_margin_lag.lua.
C.BUILDER_SEND_STEER_MARGIN_LAG = false
local danger  = require("danger")
local builder = require("builder")
local BP      = require("builder_pool")
C.BUILDER_ENEMY_TANK_KEEPOUT = false        -- the keep-out has its own test
C.BUILDER_SEND_STEER_PATHS = 0             -- sections 1-9: the prediction alone
danger.lgm_certain_death = function() return nil end   -- its own test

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
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat) then return s end end
  return nil
end
local function count(pat)
  local n = 0
  for _, s in ipairs(LOG) do if s:find(pat) then n = n + 1 end end
  return n
end

-- ── Recorded fixtures (arena session 20261210_214646_1_p1fix_p1_builder,
-- brainrec.btr): our tank and the shells in view on the send tick, our
-- tank on each of the next 64 brain ticks (track), and the builder's walk
-- out (one point per brain tick, to the stop on the target). Shells:
-- { x, y, angle, owner, life }.
local FIX1 = {
  tankx = 27385, tanky = 33924, tank_angle = 205.7500, speed = 36,
  shells = {
    { 25821, 33727, 71, 255, 57 },
  },
  track = {
    27377, 33921, 27369, 33918, 27361, 33915, 27354, 33912, 27347, 33909,
    27341, 33903, 27335, 33897, 27330, 33892, 27325, 33887, 27320, 33882,
    27315, 33877, 27311, 33873, 27307, 33869, 27305, 33863, 27303, 33857,
    27303, 33857, 27299, 33848, 27299, 33848, 27295, 33839, 27295, 33839,
    27292, 33832, 27292, 33832, 27292, 33824, 27292, 33824, 27292, 33818,
    27292, 33818, 27292, 33812, 27292, 33812, 27292, 33806, 27292, 33806,
    27295, 33799, 27295, 33799, 27298, 33792, 27298, 33792, 27302, 33783,
    27302, 33783, 27306, 33774, 27310, 33770, 27314, 33766, 27318, 33762,
    27322, 33758, 27327, 33753, 27332, 33748, 27337, 33743, 27342, 33738,
    27348, 33732, 27354, 33726, 27360, 33720, 27366, 33714, 27372, 33708,
    27378, 33702, 27386, 33699, 27394, 33696, 27402, 33693, 27410, 33690,
    27419, 33686, 27428, 33682, 27437, 33678, 27446, 33674, 27456, 33674,
    27498, 33674, 27532, 33674, 27560, 33674, 27584, 33674, 27605, 33674,
    27623, 33674, 27639, 33674, 27653, 33678, 27665, 33682, 27676, 33686,
    27686, 33690, 27696, 33694, 27706, 33698, 27715, 33702, 27756, 33707,
    27786, 33714, 27809, 33720, 27828, 33726, 27844, 33732, 27857, 33738,
    27868, 33744, 27878, 33750, 27887, 33756, 27892, 33763, 27896, 33769,
    27900, 33775, 27904, 33781, 27907, 33787, 27909, 33793, 27911, 33799,
    27913, 33805, 27913, 33811, 27913, 33811, 27913, 33821, 27913, 33821,
    27913, 33831, 27913, 33831, 27913, 33841, 27913, 33841, 27909, 33851,
    27909, 33851, 27905, 33861, 27905, 33861, 27901, 33871, 27899, 33877,
    27897, 33883, 27895, 33889, 27890, 33894, 27885, 33899, 27880, 33904,
    27875, 33909, 27869, 33915, 27863, 33921, 27857, 33927, 27851, 33933,
    27843, 33936, 27835, 33939, 27827, 33942, 27819, 33945, 27810, 33949,
    27801, 33953, 27792, 33957, 27783, 33961, 27772, 33961, 27761, 33961,
    27750, 33961, 27739, 33961, 27727, 33961, 27715, 33961, 27703, 33961,
  },
  walk = {
    27360, 33888, 27360, 33872, 27360, 33856, 27360, 33840, 27360, 33824,
    27360, 33808, 27360, 33792, 27344, 33776, 27344, 33760, 27344, 33744,
    27344, 33728, 27344, 33712, 27344, 33696, 27344, 33680, 27344, 33664,
    27328, 33648, 27328, 33632, 27328, 33616, 27328, 33600, 27328, 33584,
    27328, 33568, 27312, 33552, 27312, 33536, 27312, 33520, 27312, 33504,
    27312, 33488, 27312, 33472, 27296, 33456, 27296, 33440, 27296, 33424,
    27296, 33408, 27296, 33392, 27296, 33376, 27296, 33360, 27280, 33344,
    27280, 33328, 27280, 33312, 27280, 33296, 27280, 33280, 27280, 33264,
    27280, 33248, 27264, 33248, 27264, 33232, 27264, 33232, 27264, 33216,
    27264, 33216, 27264, 33200, 27264, 33200, 27264, 33184, 27264, 33184,
    27264, 33168, 27264, 33168, 27264, 33152,
  },
}
local FIX2 = {
  tankx = 27199, tanky = 34590, tank_angle = 213.0000, speed = 8,
  shells = {
    { 25781, 33829, 84, 255, 57 },
    { 25950, 33920, 84, 255, 51 },
    { 26120, 34010, 83, 255, 45 },
    { 26289, 34100, 83, 255, 39 },
    { 26460, 34188, 83, 255, 33 },
  },
  track = {
    27199, 34590, 27199, 34590, 27193, 34588, 27193, 34588, 27193, 34588,
    27187, 34586, 27187, 34586, 27187, 34586, 27181, 34584, 27181, 34584,
    27181, 34584, 27177, 34580, 27177, 34580, 27177, 34580, 27173, 34576,
    27173, 34576, 27173, 34576, 27169, 34572, 27169, 34572, 27169, 34572,
    27169, 34572, 27164, 34567, 27192, 34582, 27212, 34593, 27223, 34597,
    27234, 34603, 27242, 34607, 27244, 34606, 27248, 34608, 27251, 34609,
    27247, 34608, 27275, 34623, 27295, 34634, 27304, 34640, 27315, 34646,
    27323, 34650, 27323, 34651, 27327, 34653, 27330, 34654, 27326, 34653,
    27354, 34668, 27374, 34679, 27383, 34685, 27394, 34691, 27402, 34695,
    27401, 34695, 27405, 34697, 27402, 34696, 27430, 34711, 27443, 34719,
    27458, 34727, 27462, 34730, 27470, 34734, 27467, 34733, 27471, 34735,
    27465, 34732, 27461, 34731, 27483, 34744, 27497, 34753, 27506, 34759,
    27511, 34762, 27513, 34763, 27513, 34763, 27511, 34762,
  },
  walk = {
    27168, 34560, 27152, 34544, 27136, 34544, 27136, 34528, 27120, 34512,
    27104, 34512, 27088, 34496, 27088, 34480, 27072, 34464, 27056, 34464,
    27040, 34448, 27040, 34432, 27024, 34432, 27008, 34416, 26992, 34400,
    26992, 34400, 26976, 34384, 26960, 34368, 26944, 34368, 26944, 34352,
    26928, 34336, 26912, 34336, 26896, 34320, 26896, 34304, 26880, 34288,
    26864, 34288, 26848, 34272, 26848, 34256, 26832, 34256, 26816, 34240,
    26816, 34224, 26800, 34224, 26784, 34208, 26768, 34192,
  },
}

local NOW = 609
local function shells_of(list)
  local objs = {}
  for i, s in ipairs(list or {}) do
    objs[#objs + 1] = { type = OBJECT_SHOT, x = s[1], y = s[2], angle = s[3],
                        owner = s[4], life = s[5], info = OBJECT_HOSTILE, idnum = 100 + i }
  end
  return objs
end
local function tinfo(tx, ty, shells, ping)
  return { tankx = tx, tanky = ty, man_status = C.LGM_INTANK, inboat = false,
           trees = 10, player_number = 0, objects = shells_of(shells), ping_ms = ping }
end
-- Hostile pill #0 at (99,131), our pill #1 at (104,133) (dead when `dead1`).
local function tworld(hostile_at, dead1)
  local h = hostile_at or { 99, 131 }
  local p1 = { owner = "friendly", health = dead1 and 0 or 6, mx = 104, my = 133 }
  return { pills = {
    -- Angry: it fires every pill_attack_min_ticks (6), as in the arena.
    [0] = { owner = "neutral", health = 15, mx = h[1], my = h[2], anger = 10, anger_tick = NOW },
    [1] = p1,
  }, pill_at = { [133 * 256 + 104] = { { pill = p1 } } } }
end
local function tstate(goal, tick)
  return { tick = tick or NOW, perc = { threat_at_tank = 0, enemy_tanks = {} },
           goal = goal, builder = { mode = "opportunistic" }, pf = { path_chain = {} } }
end
-- Our tank's planned track: none (still) or the n points pts.
local function track(st, pts)
  danger._test_track(st, pts and #pts / 2 or 0, pts or {})
end
local function predict(st, w, info, mx, my, job, now)
  track(st, st._pts)
  return danger.pill_shot_predict(st, w, info, now or NOW, mx, my, job)
end
local function refused(st, w, info, site, mx, my, job, now)
  track(st, st._pts)
  return builder._send_refused(st, w, info, now or NOW, site, mx, my, job)
end
local function desc(r)
  if not r then return "nil" end
  if r.hit then
    return string.format("hit pill=%s f=%s t=%s", tostring(r.hit.pill), tostring(r.hit.f), tostring(r.hit.t))
  end
  return string.format("send miss=%s n=%d", r.miss and string.format("%.0f@%s", r.miss.d, tostring(r.miss.e)) or "-", r.n)
end

-- The still tank at (106,132), 7.1 squares from pill #0 (range 8).
local TX, TY = 106 * 256 + 128, 132 * 256 + 128

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("BUILDER_HOLD_UNDER_PILL_FIRE default true", C.BUILDER_HOLD_UNDER_PILL_FIRE == true)
check("PRESETS.keel off", C.PRESETS.keel.BUILDER_HOLD_UNDER_PILL_FIRE == false)
check("PRESETS.mast off", C.PRESETS.mast.BUILDER_HOLD_UNDER_PILL_FIRE == false)

-- ── 1. predicted hit refuses ─────────────────────────────────────────────
print("1. trip across the fire line: refused")
do
  LOG = {}
  local st = tstate()
  local r = predict(st, tworld(), tinfo(TX, TY), 103, 132, "wall")
  check("wall at (103,132) on the fire line: predicted hit by pill #0", r and r.hit and r.hit.pill == 0, desc(r))
  check("the shot is a future one", r and r.hit and type(r.hit.f) == "number" and r.hit.f >= 1, desc(r))
  check("send_refused", refused(st, tworld(), tinfo(TX, TY), "trepair", 103, 132, "wall") == true)
  check("bail why=pill_shot", st._builder_no_dispatch and st._builder_no_dispatch.why == "pill_shot",
        st._builder_no_dispatch and st._builder_no_dispatch.why)
  local s = logged("^BUILDER_PILL_SHOT_PRED ")
  if HAS_PRINT2 then
    check("refuse log line",
          s and s:find("^BUILDER_PILL_SHOT_PRED t=609 refuse site=trepair job=wall dest=%(103,132%) pill=#0 shot_tick=%d+ hit_tick=%d+ miss_dist=%d+%.%d%d") ~= nil, s)
  end
  refused(st, tworld(), tinfo(TX, TY), "trepair", 103, 132, "wall", NOW + 1)
  if HAS_PRINT2 then
    check("same refusal next tick: one line", count("^BUILDER_PILL_SHOT_PRED") == 1, count("^BUILDER_PILL_SHOT_PRED"))
  end
end

-- ── 2. same layout, the fire stops before he is near it: send ───────────
print("2. trip off the fire line: sent")
do
  LOG = {}
  -- Our planned path: east at 8 WU a tick, out of pill #0's range (8
  -- squares) after about 32 ticks; its last shells land on the tank long
  -- before he walks home.
  local st = tstate()
  local pts = {}
  for e = 1, 64 do pts[2 * e - 1], pts[2 * e] = TX + 8 * e, TY end
  st._pts = pts
  local r = predict(st, tworld(), tinfo(TX, TY), 103, 129, "wall")
  check("wall at (103,129), off the fire line: no hit", r and not r.hit and r.n > 0, desc(r))
  check("send_refused false", refused(st, tworld(), tinfo(TX, TY), "trepair", 103, 129, "wall") == false)
  if HAS_PRINT2 then
    check("close log", logged("^BUILDER_PILL_SHOT_PRED t=609 close site=trepair job=wall dest=%(103,129%) pill=#0 ") ~= nil, LOG[1])
  end
  check("no refuse log", logged("refuse") == nil, LOG[1])
  -- The same trip with the tank still under fire: a shell that hits the
  -- tank blasts him as he walks back in (shellsBlastTestBuilder on every
  -- tank hit, shells.c:464).
  LOG = {}
  local st2 = tstate()
  local r2 = predict(st2, tworld(), tinfo(TX, TY), 103, 129, "wall")
  check("still tank: the tank hit blasts him on the way back",
        r2 and r2.hit and r2.hit.how == "tank" and r2.hit.t >= r2.trip - 10, desc(r2))
end

-- ── 3. a shell already in the air ────────────────────────────────────────
print("3. shell in the air")
do
  LOG = {}
  local st = tstate()
  -- Pill out of range (tank 11 squares off); one shell flying south down
  -- x = 110 at y 126, the builder walks east along y = 132 to (112,132).
  local tx, ty = 110 * 256 + 128, 132 * 256 + 128
  local w = tworld({ 99, 120 })
  local r = predict(st, w, tinfo(tx, ty, { { 112 * 256 + 128, 126 * 256 + 128, 128, 255, 46 } }), 112, 132, "road")
  check("in-air shell hits him", r and r.hit and r.hit.f == nil, desc(r))
  check("refused", refused(st, w, tinfo(tx, ty, { { 112 * 256 + 128, 126 * 256 + 128, 128, 255, 46 } }),
                           "trepair", 112, 132, "road") == true)
  if HAS_PRINT2 then
    check("log shot_tick=air", logged("shot_tick=air") ~= nil, LOG[1])
  end
  local r2 = predict(st, w, tinfo(tx, ty, { { 116 * 256 + 128, 126 * 256 + 128, 128, 255, 46 } }), 112, 132, "road")
  check("a shell down x = 116 misses: send", r2 and not r2.hit, desc(r2))
end

-- ── 3b. out at the send (C.BUILDER_CERTAIN_DEATH_OUT_AT_SEND) ───────────
-- The engine puts him down on the send tick. A tank's shell is tested
-- against where he was r = 1 .. 13 ticks before its blast, so a blast on his
-- errand tick 1 (r = 1) tests his start place on tick 0. The old model had
-- him in the tank on tick 0 and missed it (hvm1211 g06 bot3 t4455). With
-- ping lag his clock starts `lag` ticks late: the same case is a blast on
-- tick lag + 1.
print("3b. out at the send")
do
  LOG = {}
  local st = tstate()
  local tx, ty = 110 * 256 + 128, 132 * 256 + 128
  local w = tworld({ 99, 120 })             -- the pill is out of range
  local OUT = C.BUILDER_CERTAIN_DEATH_OUT_AT_SEND
  -- Player 3's shell flies east at our tank along y = ty. From x0 it ends on
  -- our hull (inside 112) on tick k: tx - 108 = x0 + 32 k. He walks west to
  -- (108,132) from 16 west of the tank, about 92 from the blast.
  local function run(out, k, ping)
    C.BUILDER_CERTAIN_DEATH_OUT_AT_SEND = out
    local inf = tinfo(tx, ty, { { tx - 108 - 32 * k, ty, 64, 3, 40 } }, ping)
    local r = predict(st, w, inf, 108, 132, "road")
    C.BUILDER_CERTAIN_DEATH_OUT_AT_SEND = OUT
    return r
  end
  check("knob default on", OUT == true, OUT)
  local r = run(true, 1, 0)
  check("blast on tick 1, knob on: hit", r and r.hit and r.hit.f == nil, desc(r))
  r = run(false, 1, 0)
  check("blast on tick 1, knob off: send (the old bug)", r and not r.hit, desc(r))
  -- ping 250: lag 13, so his tick 0 is errand tick 13 and r = 1 is tick 14.
  r = run(true, 14, 250)
  check("ping 250, blast on tick 14, knob on: hit", r and r.hit and r.hit.f == nil, desc(r))
  r = run(false, 14, 250)
  check("ping 250, blast on tick 14, knob off: send", r and not r.hit, desc(r))
end

-- ── 4. tank out of range: no shot ────────────────────────────────────────
print("4. tank out of the pill's range")
do
  LOG = {}
  local st = tstate()
  local w = tworld({ 99, 120 })                 -- 13 squares off
  local r = predict(st, w, tinfo(TX, TY), 102, 132, "road")
  check("no predicted shot", r and not r.hit and r.n == 0, desc(r))
  check("sent", refused(st, w, tinfo(TX, TY), "trepair", 102, 132, "road") == false)
end

-- ── 5. the arena deaths ──────────────────────────────────────────────────
print("5. arena deaths")
do
  LOG = {}
  -- Death 1: brain 609 (it saw game frame 1216), trees at (106,129); the
  -- killing shell left pill #0 at game 1290, 37 ticks after the send, and
  -- landed at game 1414 beside him on his walk home.
  local st = tstate(nil, 609)
  st._pts = FIX1.track                      -- the tank's real path, whole trip
  WALK_FIX = FIX1.walk
  local r = predict(st, tworld(), tinfo(FIX1.tankx, FIX1.tanky, FIX1.shells), 106, 129, "farm", 609)
  check("death 1: refused", r and r.hit and r.hit.pill == 0, desc(r))
  check("death 1: the shell fired 37 ticks after the send", r and r.hit and r.hit.f == 37, desc(r))
  check("death 1: it lands 99 ticks after the send (game 1414)", r and r.hit and r.hit.t == 99, desc(r))
  -- Known gap: the c-sim track stops at 64 ticks (WSIM_TRACK_MAX); past it
  -- the tank holds still, so he walks home to the wrong spot and the
  -- predicted blast misses him by 152 WU (kill radius 128).
  local p64 = {}
  for i = 1, 128 do p64[i] = FIX1.track[i] end
  st = tstate(nil, 609)
  st._pts = p64
  r = predict(st, tworld(), tinfo(FIX1.tankx, FIX1.tanky, FIX1.shells), 106, 129, "farm", 609)
  check("death 1, 64-tick track: missed by 152 WU (known gap)",
        r and not r.hit and r.miss and math.floor(r.miss.d + 0.5) == 152 and r.miss.f == 37,
        desc(r))
  -- Death 2: brain 2287 (it saw game frame 4572), rebuild of our pill
  -- (104,133); the killing shell left pill #0 at game 4574, 1 tick after
  -- the send, and hit the rebuilt pill beside him.
  st = tstate(nil, 2287)
  st._pts = FIX2.track
  WALK_FIX = FIX2.walk
  r = predict(st, tworld(nil, true), tinfo(FIX2.tankx, FIX2.tanky, FIX2.shells), 104, 133, "rebuild", 2287)
  check("death 2: refused", r and r.hit and r.hit.pill == 0 and r.hit.solid, desc(r))
  check("death 2: the shell fired 1 tick after the send", r and r.hit and r.hit.f == 1, desc(r))
  WALK_FIX = nil
end

-- ── 6. lag ───────────────────────────────────────────────────────────────
print("6. lag (info.ping_ms)")
do
  LOG = {}
  -- 250 ms: (250 + 10) / 20 = 13 ticks (bot_manager.c botLagSplitFrames),
  -- down 6.
  local st = tstate()
  local r0 = predict(st, tworld(), tinfo(TX, TY), 103, 132, "wall")
  local r = predict(st, tworld(), tinfo(TX, TY, nil, 250), 103, 132, "wall")
  check("ping 250: lag 13, jitter 6", r and r.lag == 13 and r.jit == 6, r and (r.lag .. "/" .. r.jit))
  check("ping 0: no lag", r0 and r0.lag == 0 and r0.jit == 0, r0 and (r0.lag .. "/" .. r0.jit))
  -- A shell in the air lands on (112,132) 62 ticks out. Without lag he has
  -- left the square by then; 13 ticks late he still stands on it.
  local tx, ty = 110 * 256 + 128, 132 * 256 + 128
  local w = tworld({ 99, 120 })
  local sh = { { 112 * 256 + 128, 124 * 256 + 128, 128, 255, 62 } }
  local a = predict(st, w, tinfo(tx, ty, sh), 112, 132, "road")
  local b = predict(st, w, tinfo(tx, ty, sh, 250), 112, 132, "road")
  check("ping 0: the late shell misses him", a and not a.hit, desc(a))
  check("ping 250: the same shell hits him", b and b.hit and b.hit.f == nil, desc(b))
  refused(st, w, tinfo(tx, ty, sh, 250), "trepair", 112, 132, "road")
  if HAS_PRINT2 then
    check("log lag=13 jit=6", logged("lag=13 jit=6") ~= nil, LOG[#LOG])
  end
  -- The jitter window tries each fire tick f - 6 .. f + 6.
  local st2 = tstate()
  local pts = {}
  for e = 1, 64 do pts[2 * e - 1], pts[2 * e] = TX + 8 * e, TY end
  st2._pts = pts
  local c0 = predict(st2, tworld(), tinfo(TX, TY), 103, 129, "wall")
  local c1 = predict(st2, tworld(), tinfo(TX, TY, nil, 250), 103, 129, "wall")
  check("ping 250 tries more shots", c0 and c1 and c1.n > c0.n, c0 and c1 and (c0.n .. " -> " .. c1.n))
end

-- ── 7. exempt sends, builder pool ────────────────────────────────────────
print("7. exempt sends, builder pool")
do
  LOG = {}
  local function hits(st, site)
    return refused(st, tworld(), tinfo(TX, TY), site, 103, 132, "wall")
  end
  check("goal pill_place", hits(tstate({ kind = "pill_place" }), "place_pill") == false)
  -- hvm1211 g06 bot3 t4455: the forced drop beside the tank is checked too.
  check("forced place beside the tank refused", hits(tstate({ kind = "attack_tank", _place_forced = true }), "place_pill") == true)
  check("forced goal, other site refused", hits(tstate({ kind = "attack_tank", _place_forced = true }), "trepair") == true)
  LOG = {}
  for _, site in ipairs({ "sea_mine", "sea_boat" }) do
    check(site .. " sends", hits(tstate(), site) == false)
  end
  check("no log for exempt sends", logged("BUILDER_PILL_SHOT_PRED") == nil, LOG[1])
  -- Andrew 2026-12-11: the tactic sends are checked too.
  for _, site in ipairs({ "base_shield_sustain", "base_shield_sustain_farm" }) do
    check(site .. " refused", hits(tstate(), site) == true)
  end
  local st = tstate()
  st.builder.mode = "wall_shield"
  check("forced wall_shield slot refused", hits(st, "wall_shield") == true)
  st.builder.bg_wall = true
  check("background wall_shield wall refused", hits(st, "wall_shield") == true)

  LOG = {}
  local row = { type = "wall", mx = 103, my = 132 }
  track(tstate())
  check("pool row rejected", BP.pill_fire_reject(tstate(), tworld(), tinfo(TX, TY), NOW, row) == true)
  check("reason pill_shot(...)",
        row.reject and row.reject:find("^pill_shot%(pill #0 fired %+%d+t ends %+%d+t %a+%)$") ~= nil, row.reject)
  check("reject_key", row.reject_key == "pill_shot:0", row.reject_key)
  if HAS_PRINT2 then
    check("pool log line", logged("^BUILDER_PILL_SHOT_PRED t=609 refuse site=pool:wall job=wall dest=%(103,132%) pill=#0") ~= nil,
          LOG[1])
  end
  local q = { type = "wall", mx = 103, my = 132, quick = true }
  check("quick repair row rejected", BP.pill_fire_reject(tstate(), tworld(), tinfo(TX, TY), NOW, q) == true and q.reject ~= nil)
  local far = { type = "wall", mx = 103, my = 132 }
  check("tank out of range: row kept",
        BP.pill_fire_reject(tstate(), tworld({ 99, 120 }), tinfo(TX, TY), NOW, far) == false and far.reject == nil)
end

-- ── 8. knob off ──────────────────────────────────────────────────────────
print("8. knob off")
do
  C.BUILDER_HOLD_UNDER_PILL_FIRE = false
  LOG = {}
  local called = 0
  local real = danger.pill_shot_predict
  danger.pill_shot_predict = function(...) called = called + 1; return real(...) end
  for _, site in ipairs({ "road_ahead", "trepair", "onpath_farm", "gather", "place_pill", "slow_build" }) do
    check(site .. " sends", refused(tstate(), tworld(), tinfo(TX, TY), site, 103, 132, "wall") == false)
  end
  local row = { type = "wall", mx = 103, my = 132 }
  check("pool row kept", BP.pill_fire_reject(tstate(), tworld(), tinfo(TX, TY), NOW, row) == false and row.reject == nil)
  check("no prediction run", called == 0, called)
  check("no log", logged("BUILDER_PILL_SHOT_PRED") == nil, LOG[1])
  danger.pill_shot_predict = real
  C.BUILDER_HOLD_UNDER_PILL_FIRE = true
end


-- ── 9. the pill's reload as we see it ────────────────────────────────────
print("9. seen reload (note_pill_fire)")
do
  LOG = {}
  -- A calm pill (no anger): the anger model says pill_attack_ticks (100).
  -- Its shots seen 6 ticks apart give the real reload.
  local function calm()
    local w = tworld()
    w.pills[0].anger, w.pills[0].anger_tick = nil, nil
    return w
  end
  local new_shell = { { 99 * 256 + 128 + 6 * 32, 131 * 256 + 128, 64, 255, 56 } }
  local old_shell = { { 99 * 256 + 128 + 7 * 32, 131 * 256 + 128, 64, 255, 55 } }
  local w = calm()
  danger.note_pill_fire(w, tinfo(TX, TY, old_shell), NOW - 12)
  check("a shell 7 steps out is not a new shot", w.pills[0]._pf_last == nil, w.pills[0]._pf_last)
  danger.note_pill_fire(w, tinfo(TX, TY, new_shell), NOW - 12)
  check("a shell 6 steps out is a shot this tick", w.pills[0]._pf_last == NOW - 12, w.pills[0]._pf_last)
  danger.note_pill_fire(w, tinfo(TX, TY, new_shell), NOW - 6)
  check("two shots: gap 6", w.pills[0]._pf_gap == 6 and w.pills[0]._pf_last == NOW - 6, w.pills[0]._pf_gap)
  local w2 = calm()
  danger.note_pill_fire(w2, tinfo(TX, TY, new_shell), NOW - 400)
  danger.note_pill_fire(w2, tinfo(TX, TY, new_shell), NOW - 394)
  danger.note_pill_fire(w2, tinfo(TX, TY, new_shell), NOW - 6)
  check("a gap over pill_attack_ticks (idle) keeps the old gap",
        w2.pills[0]._pf_gap == 6 and w2.pills[0]._pf_last == NOW - 6, w2.pills[0]._pf_gap)
  local st = tstate()
  local a = predict(st, calm(), tinfo(TX, TY), 103, 132, "wall")
  local b = predict(st, w, tinfo(TX, TY), 103, 132, "wall")
  check("calm pill, nothing seen: few shots", a and a.n <= 3, desc(a))
  check("seen reload 6: refused", b and b.hit and b.hit.pill == 0 and b.n > a.n, desc(b))
end

-- ── 10. steer the tank so the send can go ────────────────────────────────
print("10. steer (BUILDER_SEND_STEER_PATHS)")
do
  LOG = {}
  C.BUILDER_SEND_STEER_PATHS, C.BUILDER_SEND_STEER_SECONDS = 2, 5
  -- The kill radius only first (the shots exactly); the margin after.
  local margin = C.BUILDER_SEND_STEER_MARGIN_WU
  C.BUILDER_SEND_STEER_MARGIN_WU = 0
  -- Death 1: on its nav path the shot fired 37 ticks after the send kills
  -- him; a candidate path moves the tank, the pill aims there, and the
  -- shot misses: sent, and the tank steers.
  local st = tstate(nil, 609)
  st._pts = FIX1.track
  WALK_FIX = FIX1.walk
  track(st, st._pts)
  local i1 = tinfo(FIX1.tankx, FIX1.tanky, FIX1.shells)
  i1.direction, i1.speed = FIX1.tank_angle, FIX1.speed
  local r = danger.pill_send_check(st, tworld(), i1, 609, "onpath_farm", "farm", 106, 129)
  for i, c in ipairs(r and r.cands or {}) do
    print(string.format("     cand %d off=%d to=(%d,%d) n=%s %s", i, c.off, c.mx, c.my, tostring(c.n),
                        c.res and (c.res.hit and ("hit f=" .. tostring(c.res.hit.f) .. " t=" .. tostring(c.res.hit.t)) or "miss") or "?"))
  end
  check("death 1: candidates tried", r and r.cands and #r.cands >= 1, r and r.cands and #r.cands)
  check("death 1: steered, sent", r and not r.hit and r.steer ~= nil, desc(r))
  check("death 1: the nav path hit was the f=37 shot", r and r.nav_hit and r.nav_hit.f == 37,
        r and r.nav_hit and r.nav_hit.f)
  local ss = st._send_steer
  check("death 1: the tank's steer orders", ss and ss.goal and ss.goal.kind == "goto_tile"
        and ss.goal.wx == ss.mx * 256 + 128 and ss.goal.target_id == -1
        and r.steer and ss.mx == r.steer.mx and ss.until_t == 609 + math.min(250, r.trip + r.lag),
        ss and ss.until_t)
  if HAS_PRINT2 then
    check("death 1: steer log line", logged("^BUILDER_PILL_SHOT_PRED t=609 steer site=onpath_farm") ~= nil,
          LOG[1])
    check("death 1: candidate lines", logged("^BUILDER_PILL_SHOT_CAND t=609 cand=1") ~= nil
          and logged(" chosen$") ~= nil, LOG[2])
  end
  -- Death 2: the shot fired 1 tick after the send hits the pill he
  -- rebuilds beside him; no tank path changes that: refused.
  -- C.BUILDER_STEER_NO_DEST_SQUARE off here: the candidates are tried
  -- (test_builder_steer_dest_square.lua has the knob on).
  local nods0 = C.BUILDER_STEER_NO_DEST_SQUARE
  C.BUILDER_STEER_NO_DEST_SQUARE = false
  LOG = {}
  st = tstate(nil, 2287)
  st._pts = FIX2.track
  WALK_FIX = FIX2.walk
  track(st, st._pts)
  local i2 = tinfo(FIX2.tankx, FIX2.tanky, FIX2.shells)
  i2.direction, i2.speed = FIX2.tank_angle, FIX2.speed
  r = danger.pill_send_check(st, tworld(nil, true), i2, 2287, "trepair", "rebuild", 104, 133)
  for i, c in ipairs(r and r.cands or {}) do
    print(string.format("     cand %d off=%d to=(%d,%d) %s", i, c.off, c.mx, c.my,
                        c.res and (c.res.hit and ("hit f=" .. tostring(c.res.hit.f)) or "miss") or "?"))
  end
  check("death 2: candidates tried", r and r.cands and #r.cands >= 1, r and r.cands and #r.cands)
  check("death 2: every candidate hits: refused", r and r.hit and r.hit.f == 1 and not r.steer, desc(r))
  check("death 2: no steer orders", st._send_steer == nil)
  -- Knob on: the hit is a pill square hit on his job square (104,133):
  -- refused without a candidate.
  C.BUILDER_STEER_NO_DEST_SQUARE = true
  LOG = {}
  st = tstate(nil, 2287)
  st._pts = FIX2.track
  WALK_FIX = FIX2.walk
  track(st, st._pts)
  r = danger.pill_send_check(st, tworld(nil, true), i2, 2287, "trepair", "rebuild", 104, 133)
  check("death 2, dest square knob: refused, no candidate", r and r.hit and r.dest_sq
        and not r.cands and not r.steer and st._send_steer == nil, desc(r))
  if HAS_PRINT2 then
    check("death 2, dest square knob: log", logged("^BUILDER_PILL_SHOT_PRED t=2287 refuse site=trepair job=rebuild dest=%(104,133%) .* nosteer=dest_square$") ~= nil,
          LOG[1])
  end
  C.BUILDER_STEER_NO_DEST_SQUARE = false
  -- The margin (BUILDER_SEND_STEER_MARGIN_WU 128): a near miss is a hit.
  -- Death 1 is hit sooner on the nav path and still steered; death 2 is
  -- still refused.
  C.BUILDER_SEND_STEER_MARGIN_WU = 128
  st = tstate(nil, 609)
  st._pts = FIX1.track
  WALK_FIX = FIX1.walk
  track(st, st._pts)
  r = danger.pill_send_check(st, tworld(), i1, 609, "onpath_farm", "farm", 106, 129)
  check("margin: death 1 steered, sent", r and not r.hit and r.steer ~= nil
        and r.nav_hit and r.nav_hit.f <= 37, r and r.nav_hit and r.nav_hit.f)
  st = tstate(nil, 2287)
  st._pts = FIX2.track
  WALK_FIX = FIX2.walk
  track(st, st._pts)
  r = danger.pill_send_check(st, tworld(nil, true), i2, 2287, "trepair", "rebuild", 104, 133)
  check("margin: death 2 refused", r and r.hit and not r.steer and st._send_steer == nil, desc(r))
  C.BUILDER_SEND_STEER_MARGIN_WU = margin
  C.BUILDER_STEER_NO_DEST_SQUARE = nods0
  -- Paths 0: the prediction alone (no candidate).
  C.BUILDER_SEND_STEER_PATHS = 0
  st = tstate(nil, 609)
  st._pts = FIX1.track
  WALK_FIX = FIX1.walk
  track(st, st._pts)
  r = danger.pill_send_check(st, tworld(), tinfo(FIX1.tankx, FIX1.tanky, FIX1.shells), 609,
                             "onpath_farm", "farm", 106, 129)
  check("paths 0: refused, no candidate", r and r.hit and not r.cands, desc(r))
  WALK_FIX = nil
end

-- ── 11. the steer margin on our tank (C.BUILDER_SEND_STEER_MARGIN_TANK) ──
-- Arena panic_drop_tank_shell (brain t=10621): enemy tank p2's shell in
-- the air passed 118 wu from our tank's c-sim track (hit radius 112). The
-- real tank drove 11 wu off that track, the shell hit it 12 ticks later
-- and the blast killed him on his way to put a pill on (125,119).
-- Fixture: our tank and p2's two shells on the send tick, the c-sim track
-- (logged every 4th tick, filled in between) and his predicted walk.
print("11. steer margin on our tank (BUILDER_SEND_STEER_MARGIN_TANK)")
do
  check("BUILDER_SEND_STEER_MARGIN_TANK default on", C.BUILDER_SEND_STEER_MARGIN_TANK == true)
  check("  PRESETS.mast off", C.PRESETS.mast.BUILDER_SEND_STEER_MARGIN_TANK == false)
  check("  PRESETS.keel off", C.PRESETS.keel.BUILDER_SEND_STEER_MARGIN_TANK == false)
  local TRK = {
    32084, 30831, 32080, 30830, 32075, 30828, 32070, 30826, 32066, 30825,
    32062, 30823, 32057, 30821, 32052, 30819, 32048, 30817, 32045, 30814,
    32042, 30811, 32039, 30808, 32036, 30805, 32034, 30803, 32032, 30801,
    32030, 30799, 32028, 30797, 32028, 30796, 32027, 30794, 32026, 30792,
    32026, 30791, 32026, 30788, 32025, 30785, 32024, 30782, 32024, 30779,
    32024, 30778, 32024, 30776, 32024, 30774, 32024, 30773, 32024, 30772,
    32024, 30770, 32024, 30768, 32024, 30767, 32025, 30764, 32026, 30761,
    32027, 30758, 32028, 30755, 32029, 30752, 32030, 30748, 32032, 30745,
    32033, 30742, 32036, 30739, 32040, 30736, 32043, 30732, 32046, 30729,
    32051, 30725, 32056, 30720, 32062, 30716, 32067, 30712, 32073, 30709,
    32079, 30706, 32085, 30704, 32091, 30701, 32098, 30699, 32105, 30696,
    32112, 30694, 32119, 30692, 32128, 30692, 32136, 30692, 32145, 30692,
    32154, 30692, 32164, 30693, 32173, 30694, 32182, 30695, 32192, 30696,
    32202, 30700, 32211, 30704, 32220, 30708, 32230, 30712,
  }
  local WALK = {
    32095, 30802, 32098, 30786, 32100, 30770, 32102, 30754, 32105, 30738,
    32108, 30722, 32110, 30706, 32112, 30690, 32115, 30674, 32118, 30658,
    32120, 30642, 32122, 30626, 32125, 30610, 32128, 30594,
  }
  local paths, margin, mt = C.BUILDER_SEND_STEER_PATHS, C.BUILDER_SEND_STEER_MARGIN_WU,
                            C.BUILDER_SEND_STEER_MARGIN_TANK
  C.BUILDER_SEND_STEER_PATHS, C.BUILDER_SEND_STEER_MARGIN_WU = 2, 128
  local function run(on)
    LOG = {}
    C.BUILDER_SEND_STEER_MARGIN_TANK = on
    local st = tstate(nil, 10621)
    st._pts = TRK
    WALK_FIX = WALK
    local info = tinfo(32090, 30833, { { 31736, 30524, 83, 2, 26 }, { 32136, 30725, 83, 2, 12 } })
    info.direction, info.speed = 210, 28
    return predict(st, { pills = {}, pill_at = {} }, info, 125, 119, "pill", 10621)
  end
  local r = run(false)
  check("knob off: the shell passes the track, send (the arena death)", r and not r.hit, desc(r))
  r = run(true)
  check("knob on: a blast near our tank's track kills him: refused",
        r and r.hit and r.hit.how == "tank_near" and r.hit.f == nil and r.hit.t <= 12, desc(r))
  C.BUILDER_SEND_STEER_PATHS = 0
  r = run(true)
  check("steer paths 0: no margin, send", r and not r.hit, desc(r))
  C.BUILDER_SEND_STEER_PATHS, C.BUILDER_SEND_STEER_MARGIN_WU = paths, margin
  C.BUILDER_SEND_STEER_MARGIN_TANK = mt
  WALK_FIX = nil
end

-- ── 12. the shell ends on the square it stands on after its fire tick ──
-- Arena ex2_bss_on (debug session 20261211_021848_1_ex1, brain t=775):
-- pill #0 at (101,132) fires at our still tank on the base pad (102,131);
-- the builder goes out to repair the half wall (101,131) between them. The
-- shell stands on the wall square after its fire tick, and its first move
-- takes it onto the pad square. The engine ends it on the wall (the tank's
-- armour did not drop); the old prediction flew it on to the tank, and that
-- blast caught the builder 0.42 squares off: 9 refusals, the wall fell.
print("12. shell ends on its fire-tick square (PILL_SHOT_PRED_FIRE_SQUARE)")
do
  check("PILL_SHOT_PRED_FIRE_SQUARE default true", C.PILL_SHOT_PRED_FIRE_SQUARE == true)
  check("PRESETS.keel off", C.PRESETS.keel.PILL_SHOT_PRED_FIRE_SQUARE == false)
  check("PRESETS.mast off", C.PRESETS.mast.PILL_SHOT_PRED_FIRE_SQUARE == false)
  local on0 = C.PILL_SHOT_PRED_FIRE_SQUARE
  local tx, ty = 26224, 33621            -- the tank on the pad, as recorded
  local WALL = 131 * 256 + 101
  -- A calm pill that fired 94 ticks ago, reload 100: its next shot is on
  -- errand tick 6, as in the arena (shot_tick 781 at t=775).
  local function w12()
    local p = { owner = "neutral", health = 15, mx = 101, my = 132,
                _pf_last = NOW - 94, _pf_gap = 100 }
    return { pills = { [0] = p }, pill_at = { [132 * 256 + 101] = { { pill = p } } } }
  end
  local function run(on, tt)
    LOG = {}
    C.PILL_SHOT_PRED_FIRE_SQUARE = on
    TT[WALL] = tt
    local st = tstate()
    local r = predict(st, w12(), tinfo(tx, ty), 101, 131, "wall")
    TT[WALL] = nil
    return r
  end
  local r = run(false, C.T_HALFBUILD)
  check("knob off: the shell flies through the wall to the tank, the blast catches him: refused",
        r and r.hit and r.hit.pill == 0 and r.hit.how == "tank", desc(r))
  r = run(true, C.T_HALFBUILD)
  check("knob on: the shell ends on the half wall, he is not on it yet: sent",
        r and not r.hit and r.n >= 1, desc(r))
  r = run(true, C.T_BUILDING)
  check("knob on, a full wall: sent", r and not r.hit and r.n >= 1, desc(r))
  -- No wall on the square (a new wall to build there): nothing stops the
  -- shell before the tank; it hits the tank and the blast catches him.
  r = run(true, nil)
  check("knob on, no wall: the shell reaches the tank, the blast catches him: refused",
        r and r.hit and r.hit.pill == 0 and r.hit.how == "tank", desc(r))
  C.PILL_SHOT_PRED_FIRE_SQUARE = on0
end

-- ── 13. the send margins as the engine kills (BUILDER_SEND_MARGIN_EXACT) ──
-- With the steer on, BUILDER_SEND_STEER_MARGIN_WU (128) widened every blast.
-- With the knob on: no margin round a blast on a solid square (only a
-- builder on it dies), and round a hit on our tank only for a builder level
-- with or in front of the tank's centre along the shell's flight.
print("13. send margins as the engine kills (BUILDER_SEND_MARGIN_EXACT)")
do
  check("BUILDER_SEND_MARGIN_EXACT default true", C.BUILDER_SEND_MARGIN_EXACT == true)
  check("PRESETS.keel off", C.PRESETS.keel.BUILDER_SEND_MARGIN_EXACT == false)
  check("PRESETS.mast off", C.PRESETS.mast.BUILDER_SEND_MARGIN_EXACT == false)
  local ex0, paths, mwu, mt = C.BUILDER_SEND_MARGIN_EXACT, C.BUILDER_SEND_STEER_PATHS,
                              C.BUILDER_SEND_STEER_MARGIN_WU, C.BUILDER_SEND_STEER_MARGIN_TANK
  C.BUILDER_SEND_STEER_PATHS, C.BUILDER_SEND_STEER_MARGIN_WU = 2, 128
  C.BUILDER_SEND_STEER_MARGIN_TANK = true
  -- ex2 wall layout (section 12), the margins on.
  local WALL = 131 * 256 + 101
  local function ex2(on)
    LOG = {}
    C.BUILDER_SEND_MARGIN_EXACT = on
    TT[WALL] = C.T_HALFBUILD
    local p = { owner = "neutral", health = 15, mx = 101, my = 132,
                _pf_last = NOW - 94, _pf_gap = 100 }
    local w = { pills = { [0] = p }, pill_at = { [132 * 256 + 101] = { { pill = p } } } }
    local r = predict(tstate(), w, tinfo(26224, 33621), 101, 131, "wall")
    TT[WALL] = nil
    return r
  end
  local r = ex2(false)
  check("ex2 wall, knob off: the margin round the wall blast refuses", r and r.hit and r.hit.pill == 0, desc(r))
  r = ex2(true)
  check("ex2 wall, knob on: he is not on the wall square: sent", r and not r.hit and r.n >= 1, desc(r))
  -- A pill shell in the air flying east at our still tank (106,132); it
  -- lands on the tank's west edge `k` moves from now. No pill in range.
  local function front(on, k, dmx, dmy)
    LOG = {}
    C.BUILDER_SEND_MARGIN_EXACT = on
    local sh = { { TX - 96 - 32 * k, TY, 64, 255, 40 } }
    return predict(tstate(), { pills = {}, pill_at = {} }, tinfo(TX, TY, sh), dmx, dmy, "road")
  end
  -- Back exit: he walks east, away from the hit; on the hit tick he is
  -- outside the blast area but inside the margin.
  r = front(false, 4, 109, 132)
  check("back exit, knob off: the margin refuses", r and r.hit and r.hit.f == nil, desc(r))
  r = front(true, 4, 109, 132)
  check("back exit, knob on: sent", r and not r.hit, desc(r))
  -- Back exit, but the shell lands as he walks back into the tank
  -- (panic_drop_tank_shell): the margin still counts.
  local back_ok
  for k = 30, 60 do
    local r_on = front(true, k, 107, 132)
    if r_on and r_on.hit and r_on.hit.lx then
      local h = r_on.hit
      local d2 = (h.lx - h.sx) ^ 2 + (h.ly - h.sy) ^ 2
      if h.lx > TX and d2 > 144 * 144 then back_ok = r_on break end
    end
  end
  check("back exit, walking home into the hit, knob on: refused", back_ok ~= nil, desc(back_ok))
  -- Front exit: he walks west, toward the shell, in front of the tank.
  r = front(true, 4, 103, 132)
  check("front exit, knob on: refused", r and r.hit and r.hit.f == nil, desc(r))
  r = front(false, 4, 103, 132)
  check("front exit, knob off: refused", r and r.hit and r.hit.f == nil, desc(r))
  -- Front exit into the blast area: refused with no margin at all.
  C.BUILDER_SEND_STEER_PATHS = 0
  r = front(true, 4, 103, 132)
  check("front exit into the blast, no margins: refused", r and r.hit and r.hit.how == "tank", desc(r))
  C.BUILDER_SEND_MARGIN_EXACT, C.BUILDER_SEND_STEER_PATHS = ex0, paths
  C.BUILDER_SEND_STEER_MARGIN_WU, C.BUILDER_SEND_STEER_MARGIN_TANK = mwu, mt
end

-- ── 14. knockback in the send sim (BUILDER_SIM_TANK_MOVE, part 1) ────────
-- Arena panic_drop_tank_shell (no walk-home rule, deaths 1-3): an enemy
-- shell hit our tank after the send and pushed it off its track; the next
-- shell then missed the tank and ended on the builder's way home.
print("14. knockback in the send sim (BUILDER_SIM_TANK_MOVE)")
-- tank.c tankBumpStep / tankBumpDecay with the classic rules (step 32,
-- shift 2): the whole push one hit gives.
local function push_total()
  local b, tot = 32 * 512, 0
  while b > 0 do
    tot = tot + bit.rshift(b, 9)
    b = b - (bit.rshift(b, 2) + 1)
    if b < 0 then b = 0 end
  end
  return tot
end
-- Sections 14 and 15: grass all round (no forest square stops a shell).
local FOREST0 = {}
for k, v in pairs(FOREST) do FOREST0[k] = v; FOREST[k] = nil end
do
  check("BUILDER_SIM_TANK_MOVE default true", C.BUILDER_SIM_TANK_MOVE == true)
  check("PRESETS.keel off", C.PRESETS.keel.BUILDER_SIM_TANK_MOVE == false)
  check("PRESETS.mast off", C.PRESETS.mast.BUILDER_SIM_TANK_MOVE == false)
  check("BUILDER_OUT_RESIM_HORIZON 100", C.BUILDER_OUT_RESIM_HORIZON == 100)
  check("BUILDER_OUT_RESIM_EVERY 50", C.BUILDER_OUT_RESIM_EVERY == 50)
  check("PRESETS.keel horizon 250", C.PRESETS.keel.BUILDER_OUT_RESIM_HORIZON == 250)
  check("PRESETS.mast horizon 250", C.PRESETS.mast.BUILDER_OUT_RESIM_HORIZON == 250)
  check("BUILDER_OUT_DODGE default true", C.BUILDER_OUT_DODGE == true)
  check("PRESETS.keel dodge off", C.PRESETS.keel.BUILDER_OUT_DODGE == false)
  check("PRESETS.mast dodge off", C.PRESETS.mast.BUILDER_OUT_DODGE == false)
  local all5 = true
  for lv = 1, 10 do
    if C.BRAIN_CAPACITY_LEVELS[lv].bo_resim_iv ~= 5 then all5 = false end
  end
  check("every tier row: bo_resim_iv 5", all5)
  local W = { pills = {}, pill_at = {} }
  -- One shell of p2 flying west (192) hits the still tank's east edge on
  -- tick 20; the push moves it west from tick 21.
  local A = { TX + 96 + 32 * 20, TY, 192, 2, 50 }
  local out = {}
  local n, trk, nh = danger._knock_test(W, tinfo(TX, TY, { A }), 0, {}, 20, out)
  check("one hit", nh == 1, nh)
  check("still on the hit tick", trk[2 * 20 - 1] == TX and trk[2 * 20] == TY, trk[2 * 20 - 1])
  check("tick 21 moves 32 wu west", trk[2 * 21 - 1] == TX - 32 and trk[2 * 21] == TY, trk[2 * 21 - 1])
  check("the whole push is the engine's (" .. push_total() .. " wu)",
        trk[2 * n - 1] == TX - push_total() and trk[2 * n] == TY, trk[2 * n - 1])
  -- A second shell flying south 60 wu east of the tank's centre: it hits
  -- the still tank, but misses the pushed one.
  -- It reaches the tank on tick 35 and ends (life 54) on his target.
  local B = { TX + 60, TY - 80 - 32 * 35, 128, 2, 54 }
  n, trk, nh = danger._knock_test(W, tinfo(TX, TY, { B }), 0, {}, 20, out)
  check("shell B alone hits the still tank", nh == 1, nh)
  n, trk, nh = danger._knock_test(W, tinfo(TX, TY, { A, B }), 0, {}, 20, out)
  check("A then B: A's push takes the tank out of B's way", nh == 1, nh)
  n, trk, nh = danger._knock_test(W, tinfo(TX, TY, {}), 0, {}, 20, out)
  check("no shell: no hit, the track unchanged", nh == 0 and n == 0, nh)
  -- The send: he goes to (106,134) south of the tank. Shell B ends at its
  -- end of life on his target square (106,134) while he stands there.
  -- Without the push B ends on our tank, far from him: sent. With it, B
  -- misses the pushed tank and kills him: refused.
  local on0 = C.BUILDER_SIM_TANK_MOVE
  local function run(on)
    LOG = {}
    C.BUILDER_SIM_TANK_MOVE = on
    return predict(tstate(), W, tinfo(TX, TY, { A, B }), 106, 134, "road")
  end
  local r = run(false)
  check("knob off: B ends on the tank: sent", r and not r.hit, desc(r))
  r = run(true)
  check("knob on: B misses the pushed tank and kills him: refused",
        r and r.hit and r.hit.how == "expiry", desc(r) .. " how=" .. tostring(r and r.hit and r.hit.how))
  C.BUILDER_SIM_TANK_MOVE = on0
end

-- ── 15. our own move while he is out (BUILDER_SIM_TANK_MOVE, part 2) ──────
-- Our builder walks home from (106,134) to the tank; p2's shell C flies
-- south 20 wu east of the tank. The tank standing still (the shield): C
-- ends on the tank, far from him. The new plan (flee west): C misses the
-- tank and ends on him. The sim runs on a goal change and every
-- BUILDER_OUT_RESIM_EVERY ticks (the tier row's bo_resim_iv), not every tick.
print("15. own move while he is out (BUILDER_SIM_TANK_MOVE)")
do
  -- The old re-sim (the lock on the old path): BUILDER_OUT_DODGE off.
  local dodge0 = C.BUILDER_OUT_DODGE
  C.BUILDER_OUT_DODGE = false
  local W = { pills = {}, pill_at = {} }
  local CS = { TX + 20, TY - 112 - 32 * 10, 128, 2, 20 }
  local WEST = {}
  for t = 1, 250 do WEST[2 * t - 1], WEST[2 * t] = TX - 10 * t, TY end
  local function out_info()
    local info = tinfo(TX, TY, { CS })
    info.man_status, info.man_x, info.man_y = C.LGM_MOVING, TX, TY + 512
    return info
  end
  local st = tstate({ kind = "defend", target_id = 3 }, 1000)
  st._lgm_dispatch = { tick = 900, x = 106, y = 134 }
  track(st, nil)
  local h = danger.builder_out_plan_hit(st, W, out_info(), 1000)
  check("the shield (still tank): C ends on the tank: safe", h == nil,
        h and (h.how .. " +" .. h.t))
  track(st, WEST)
  h = danger.builder_out_plan_hit(st, W, out_info(), 1000)
  check("the tank drives west: C misses it and kills him", h ~= nil and h.how == "expiry",
        h and (h.how .. " +" .. h.t))
  -- The veto, as steering calls it.
  LOG = {}
  track(st, nil)
  local kept = danger.builder_move_veto(st, W, out_info(), st.goal, 1000, nil)
  check("first tick out: the plan is noted, no run", not kept and st._bo_plan
        and count("^BUILDER_RESIM") == 0 and st._send_steer == nil)
  danger.builder_move_veto(st, W, out_info(), st.goal, 1001, nil)
  check("same goal, not due: no run", count("^BUILDER_RESIM") == 0)
  st.tick = 1002
  st.goal = { kind = "flee_to_base", target_id = 1 }
  track(st, WEST)
  danger.builder_move_veto(st, W, out_info(), st.goal, 1002, nil)
  if HAS_PRINT2 then
    check("goal change: one run", count("^BUILDER_RESIM") == 1, count("^BUILDER_RESIM"))
    check("the new plan kills him: veto logged", logged("^BUILDER_MOVE_VETO t=1002 why=plan goal=flee_to_base") ~= nil,
          LOG[#LOG])
  end
  local ss = st._send_steer
  check("the tank keeps the old path (its own square) until the next run",
        ss and ss.veto and ss.mx == 106 and ss.my == 132 and ss.until_t == 1002 + 50,
        ss and string.format("(%s,%s)@%s", ss.mx, ss.my, ss.until_t))
  -- The lock holds: no run on the next ticks.
  danger.builder_move_veto(st, W, out_info(), st.goal, 1003, nil)
  if HAS_PRINT2 then
    check("the lock holds: no run", count("^BUILDER_RESIM") == 1, count("^BUILDER_RESIM"))
  end
  -- A send-steer lock ending on a goal change: kept when the new plan kills him.
  st._send_steer = { mx = 106, my = 132, until_t = 1010, path = { 106, 132, 106, 132 },
                     goal = { kind = "goto_tile", mx = 106, my = 132 } }
  st.tick = 1004
  st.goal = { kind = "attack_pill", target_id = 5 }
  track(st, WEST)
  kept = danger.builder_move_veto(st, W, out_info(), st.goal, 1004, "goal")
  check("lock ending on a goal change, the new plan kills him: kept",
        kept == true and st._send_steer.until_t == 1004 + 50, st._send_steer and st._send_steer.until_t)
  -- Ending on a goal change with a safe plan: not kept.
  st.tick = 1005
  st.goal = { kind = "defend", target_id = 3 }
  track(st, nil)
  kept = danger.builder_move_veto(st, W, out_info(), st.goal, 1005, "goal")
  check("lock ending on a goal change, the new plan is safe: dropped", kept == false)
  -- Every BUILDER_OUT_RESIM_EVERY ticks with no lock.
  st._send_steer = nil
  local n0 = count("^BUILDER_RESIM")
  danger.builder_move_veto(st, W, out_info(), st.goal, 1030, nil)
  check("not due yet: no run", count("^BUILDER_RESIM") == n0)
  danger.builder_move_veto(st, W, out_info(), st.goal, 1005 + 50, nil)
  if HAS_PRINT2 then
    check("due: one run", count("^BUILDER_RESIM") == n0 + 1)
  end
  -- BUILDER_OUT_DODGE off: the capacity tier row's bo_resim_iv is not
  -- used; BUILDER_OUT_RESIM_EVERY (50) runs.
  st._capacity = { bo_resim_iv = 100 }
  danger.builder_move_veto(st, W, out_info(), st.goal, 1105, nil)
  if HAS_PRINT2 then
    check("dodge off, tier row 100: due at +50", count("^BUILDER_RESIM") == n0 + 2)
  end
  danger.builder_move_veto(st, W, out_info(), st.goal, 1155, nil)
  if HAS_PRINT2 then
    check("dodge off, tier row 100: due at +50 again", count("^BUILDER_RESIM") == n0 + 3)
  end
  -- BUILDER_OUT_DODGE on: the tier row's bo_resim_iv wins; the run at +50
  -- sets the next one +100 on.
  C.BUILDER_OUT_DODGE = true
  danger.builder_move_veto(st, W, out_info(), st.goal, 1205, nil)
  if HAS_PRINT2 then
    check("dodge on, tier row 100: due at the old +50", count("^BUILDER_RESIM") == n0 + 4)
  end
  danger.builder_move_veto(st, W, out_info(), st.goal, 1255, nil)
  if HAS_PRINT2 then
    check("dodge on, tier row 100: not due at +50", count("^BUILDER_RESIM") == n0 + 4)
  end
  danger.builder_move_veto(st, W, out_info(), st.goal, 1305, nil)
  if HAS_PRINT2 then
    check("dodge on, tier row 100: due at +100", count("^BUILDER_RESIM") == n0 + 5)
  end
  C.BUILDER_OUT_DODGE = false
  st._capacity = nil
  -- Builder home: the plan record clears.
  local info = out_info()
  info.man_status = C.LGM_INTANK
  danger.builder_move_veto(st, W, info, st.goal, 1400, nil)
  check("home: plan record cleared", st._bo_plan == nil)
  C.BUILDER_OUT_DODGE = dodge0
end
for k, v in pairs(FOREST0) do FOREST[k] = v end


-- ── 16. the kill radius from the rules (BUILDER_SEND_KILL_FROM_RULES) ───
-- The steer zone round a blast is the kill radius plus
-- BUILDER_SEND_STEER_MARGIN_WU (128). Knob off: the fixed 128, zone 256.
-- Knob on: the live blast reach (U.lgm_open_blast_reach; shape 2, 144),
-- zone 272. A pill shell in the air lands 268 wu from him (dest (108,132)).
print("16. kill radius from the rules (BUILDER_SEND_KILL_FROM_RULES)")
do
  local U = require("util")
  check("BUILDER_SEND_KILL_FROM_RULES default true", C.BUILDER_SEND_KILL_FROM_RULES == true)
  check("  PRESETS.mast off", C.PRESETS.mast.BUILDER_SEND_KILL_FROM_RULES == false)
  check("  PRESETS.keel off", C.PRESETS.keel.BUILDER_SEND_KILL_FROM_RULES == false)
  local k0, paths, mwu, shape0 = C.BUILDER_SEND_KILL_FROM_RULES, C.BUILDER_SEND_STEER_PATHS,
                                 C.BUILDER_SEND_STEER_MARGIN_WU, C.LGM_BLAST_SHAPE
  C.BUILDER_SEND_STEER_PATHS, C.BUILDER_SEND_STEER_MARGIN_WU = 2, 128
  local function run(on)
    LOG = {}
    C.BUILDER_SEND_KILL_FROM_RULES = on
    local sh = { { TX - 64, TY - 264, 64, 255, 2 } }
    return predict(tstate(), { pills = {}, pill_at = {} }, tinfo(TX, TY, sh), 108, 132, "road")
  end
  check("classic blast reach 144", U.lgm_open_blast_reach() == 144, U.lgm_open_blast_reach())
  local r = run(false)
  check("knob off (KILL 128, zone 256): the 268 wu blast misses: sent",
        r and not r.hit and r.miss and math.floor(r.miss.d + 0.5) == 268, desc(r))
  r = run(true)
  check("knob on (KILL 144, zone 272): the 268 wu blast is a hit: refused",
        r and r.hit and r.hit.how == "expiry", desc(r))
  -- The 128 circle rule (shape 0): the reach is 128 again, zone 256.
  C.LGM_BLAST_SHAPE = 0
  check("shape 0: blast reach 128", U.lgm_open_blast_reach() == 128, U.lgm_open_blast_reach())
  r = run(true)
  check("knob on, shape 0 (KILL 128): sent", r and not r.hit, desc(r))
  C.LGM_BLAST_SHAPE = shape0
  C.BUILDER_SEND_KILL_FROM_RULES, C.BUILDER_SEND_STEER_PATHS = k0, paths
  C.BUILDER_SEND_STEER_MARGIN_WU = mwu
end

-- ── 17. a forest an earlier shell cleared (SHELL_PRED_FOREST_CLEAR) ────
-- REFIT g31 bot0 t=2759: a shell that hits a forest turns it to grass, so
-- a later shell on the same line flies on (shells.c mapSetPos). The
-- section 3 layout: the builder walks east along y = 132 to (112,132).
-- Forest on (112,129). Shell B flies south down x = 112 from y 126 and
-- stops on the forest. Shell A, 8 ticks ahead of it on the same line,
-- hits the forest first and clears it: B flies on and hits him.
print("17. forest cleared by an earlier shell")
do
  local f0, t0 = C.SHELL_PRED_FOREST_CLEAR, C.BLAST_TERRAIN_SQUARE_HIT
  check("  HELM default on", C.SHELL_PRED_FOREST_CLEAR == true)
  check("  PRESETS.mast off", C.PRESETS.mast.SHELL_PRED_FOREST_CLEAR == false)
  check("  PRESETS.keel off", C.PRESETS.keel.SHELL_PRED_FOREST_CLEAR == false)
  C.BLAST_TERRAIN_SQUARE_HIT = true
  TT[129 * 256 + 112] = 5
  local tx, ty = 110 * 256 + 128, 132 * 256 + 128
  local w = tworld({ 99, 120 })
  local SB = { 112 * 256 + 128, 126 * 256 + 128, 128, 255, 46 }
  local SA = { 112 * 256 + 128, 127 * 256 + 128, 128, 255, 46 }
  C.SHELL_PRED_FOREST_CLEAR = true
  local r = predict(tstate(), w, tinfo(tx, ty, { SB }), 112, 132, "road")
  check("B alone stops on the forest: send", r and not r.hit, desc(r))
  r = predict(tstate(), w, tinfo(tx, ty, { SB, SA }), 112, 132, "road")
  check("knob on: A clears the forest, B hits him: refused",
        r and r.hit and r.hit.f == nil, desc(r))
  r = predict(tstate(), w, tinfo(tx, ty, { SA, SB }), 112, 132, "road")
  check("knob on, A listed first: refused", r and r.hit, desc(r))
  C.SHELL_PRED_FOREST_CLEAR = false
  r = predict(tstate(), w, tinfo(tx, ty, { SB, SA }), 112, 132, "road")
  check("knob off: B stops on the forest: send (the g31 miss)", r and not r.hit, desc(r))
  TT[129 * 256 + 112] = nil
  C.SHELL_PRED_FOREST_CLEAR, C.BLAST_TERRAIN_SQUARE_HIT = f0, t0
end

-- ── 18. our tank pushed out of the new pill (PLACE_NUDGE_SIM) ──────────
-- Arena ex20_pdt_dodge (engine t=18010, brain 9005): the builder put a pill
-- on (126,120) with our tank's circle over that square. The engine pushed
-- the tank 89 wu west out of it (tank.c tankNudgeCircleCore); p2's shell,
-- predicted to end on the tank, flew on, hit the new pill and the blast
-- killed him. Here: the tank stands at x = 27391 (1 wu west of square
-- 107), y = 33920 (row 132); he puts a pill on (107,132). The push takes
-- the tank to x = 27280 once the pill stands (his errand tick nw).
print("18. tank pushed out of the new pill (PLACE_NUDGE_SIM)")
do
  local n0 = C.PLACE_NUDGE_SIM
  check("PLACE_NUDGE_SIM default true", C.PLACE_NUDGE_SIM == true)
  check("  PRESETS.keel off", C.PRESETS.keel.PLACE_NUDGE_SIM == false)
  check("  PRESETS.mast off", C.PRESETS.mast.PLACE_NUDGE_SIM == false)
  local W = { pills = {}, pill_at = {} }
  local PX, PY = 107 * 256 - 1, 132 * 256 + 128
  local function run(on, shells)
    LOG = {}
    C.PLACE_NUDGE_SIM = on
    return predict(tstate(), W, tinfo(PX, PY, shells), 107, 132, "pill")
  end
  local function how(r) return r and r.hit and (tostring(r.hit.how) .. (r.hit.nudge and "+nudge" or "")) or "-" end
  -- He walks east 8 ticks to (107,132); the pill stands from errand tick 8,
  -- and he stands on its square until tick 28 (the build, 20 ticks).
  local r = run(true, {})
  check("no shell: send", r and not r.hit, desc(r))
  -- Shell A flies east along y = 34020, 100 wu south of the tank's centre,
  -- and reaches square 107 on tick 20 (x 27392). Still tank: it ends on
  -- the tank on tick 19 (x 27360: 105 wu from the centre), out of his
  -- blast reach: sent. Pushed tank (x 27280): it ends on it on tick 15
  -- (x 27232: 111 wu from the centre), further from him: sent too. The pushed tank
  -- stops shells as the planned one does.
  local SA = { 26752, 34020, 64, 2, 40 }
  r = run(false, { SA })
  check("A, knob off: ends on the still tank: sent (today)", r and not r.hit, desc(r))
  r = run(true, { SA })
  check("A, knob on: ends on the pushed tank: sent", r and not r.hit, desc(r) .. " how=" .. how(r))
  -- Shell B flies north-east (angle 32); its line passes 49 wu from the
  -- still tank's centre (it ends there on tick 18) and 127 wu from the
  -- pushed one (a miss). It enters (107,132) on tick 20: the arena case.
  local SB = { 26950, 34430, 32, 2, 40 }
  r = run(false, { SB })
  check("B, knob off: ends on the still tank: sent (today)", r and not r.hit, desc(r))
  r = run(true, { SB })
  check("B, knob on: misses the pushed tank and hits the pill: refused",
        r and r.hit and r.hit.nudge == true and r.hit.how == "pill" and r.hit.t == 20,
        desc(r) .. " how=" .. how(r))
  -- The tank clear of the pill's square (x 27250, 142 wu west): no push,
  -- no second pass; A still ends on the tank.
  LOG = {}
  C.PLACE_NUDGE_SIM = true
  r = predict(tstate(), W, tinfo(27250, PY, { { 26611, 34020, 64, 2, 40 } }), 107, 132, "pill")
  check("tank clear of the square: no push: sent", r and not r.hit, desc(r))
  -- Another job (a road on that square): no pill, no push.
  r = predict(tstate(), W, tinfo(PX, PY, { SA }), 107, 132, "road")
  check("road job: no pill, no push: no nudge hit", not (r and r.hit and r.hit.nudge), desc(r))
  C.PLACE_NUDGE_SIM = n0
end

-- 19. C.BUILDER_SEND_GOAL_END_TRACK (Andrew 2026-12-17, ex20_pdt_dodge
-- brain t=9005): the send hands over the last pill the tank carries for
-- place_pill_strategic, so the tank drops that goal and drives on; the
-- send check's track is then the dead reckoning (M.our_track_hold: hold
-- no keys from the real speed and heading), not the goal's nav chain.
-- Here the chain's track is the still tank of section 18, and the dead
-- reckoning drives it west at 4 wu a tick (the arena tank's speed 16 / 4).
print("19. the send ends the build goal: dead-reckoned track (BUILDER_SEND_GOAL_END_TRACK)")
do
  local n0, h0 = C.PLACE_NUDGE_SIM, C.BUILDER_SEND_GOAL_END_TRACK
  check("BUILDER_SEND_GOAL_END_TRACK default true", C.BUILDER_SEND_GOAL_END_TRACK == true)
  check("  PRESETS.keel off", C.PRESETS.keel.BUILDER_SEND_GOAL_END_TRACK == false)
  check("  PRESETS.mast off", C.PRESETS.mast.BUILDER_SEND_GOAL_END_TRACK == false)
  local ends = danger._send_ends_goal
  local G = { kind = "place_pill_strategic" }
  check("place_pill_strategic, 1 pill, pill job: ends", ends({ goal = G }, { carried_pills = 1 }, "pill"))
  check("pill_place, 1 pill: ends", ends({ goal = { kind = "pill_place" } }, { carried_pills = 1 }, "pill"))
  check("2 pills carried: the goal goes on", not ends({ goal = G }, { carried_pills = 2 }, "pill"))
  check("a road job: no", not ends({ goal = G }, { carried_pills = 1 }, "road"))
  check("attack_tank goal: no", not ends({ goal = { kind = "attack_tank" } }, { carried_pills = 1 }, "pill"))
  local W = { pills = {}, pill_at = {} }
  local PX, PY = 107 * 256 - 1, 132 * 256 + 128
  local HOLD = {}
  for e = 1, 288 do HOLD[2 * e - 1], HOLD[2 * e] = PX - 4 * e, PY end
  local function run(nudge, hold, shells, goal, carried)
    C.PLACE_NUDGE_SIM, C.BUILDER_SEND_GOAL_END_TRACK = nudge, hold
    local st = tstate(goal or G)
    danger._test_hold_track(st, 288, HOLD)
    local inf = tinfo(PX, PY, shells)
    inf.carried_pills = carried or 1
    LOG = {}
    return predict(st, W, inf, 107, 132, "pill")
  end
  local function how(r) return r and r.hit and (tostring(r.hit.how) .. (r.hit.nudge and "+nudge" or "")) or "-" end
  -- The track used.
  local r = run(true, true, {})
  check("knob on: the dead-reckoned track", r and r.hold == true and r.trk_n == 288
        and r.trk[1] == PX - 4 and r.trk[2 * 20 - 1] == PX - 80, desc(r))
  r = run(true, false, {})
  check("knob off: the chain's track (still)", r and not r.hold, desc(r))
  r = run(true, true, {}, { kind = "attack_tank" })
  check("another goal: the chain's track", r and not r.hold, desc(r))
  r = run(true, true, {}, nil, 2)
  check("2 pills carried: the chain's track", r and not r.hold, desc(r))
  -- The arena case. Shell C flies north-north-east (angle 16) and enters
  -- the pill square (107,132) on tick 22.
  --   Still tank (x 27391): it ends on the tank: sent (today).
  --   Pushed still tank (x 27280 from tick 8): it passes 99 wu from it
  --     on tick 18 and ends there: sent (PLACE_NUDGE_SIM alone).
  --   Dead reckoned, not pushed (x 27391 - 4 e): 75 wu on tick 18: it
  --     ends on the tank: sent.
  --   Dead reckoned and pushed (x 27280 - 4 (e - 8)): 130 wu or more on
  --     every tick (a miss); it flies on and hits the new pill on tick 22
  --     while he builds there: refused, how=pill+nudge.
  local SC = { 27130, 34522, 16, 2, 40 }
  r = run(false, false, { SC })
  check("C, both knobs off: ends on the tank: sent (today)", r and not r.hit, desc(r))
  r = run(true, false, { SC })
  check("C, push only: ends on the pushed still tank: sent", r and not r.hit, desc(r))
  r = run(false, true, { SC })
  check("C, dead reckoning only: ends on the driving tank: sent", r and not r.hit, desc(r))
  r = run(true, true, { SC })
  check("C, pushed and driving: misses the tank and hits the pill: refused",
        r and r.hit and r.hit.nudge == true and r.hit.how == "pill" and r.hit.t == 22,
        desc(r) .. " how=" .. how(r))
  C.PLACE_NUDGE_SIM, C.BUILDER_SEND_GOAL_END_TRACK = n0, h0
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
