-- =========================================================================
-- test_lgm_aim_launch_sl.lua — standalone unit tests for the 2026-12-07
-- kill-LGM aim fixes (session 20261207_180326_4_oil50b_g05 bot 1,
-- t=69264-69290):
--   A  C.LGM_AIM_LEAD_AT_LAUNCH_SL: kill_lgm.lead_for_T leads the man for the
--      flight of the sight the shell leaves with (init.lua fire check)
--   B  C.LGM_AIM_TERRAIN_SPEED: kill_lgm.terrain_speed_v keeps the measured
--      heading at the engine terrain man speed
--   C  C.LGM_KILL_FIRE_WU 140 (HELM); 144 under PRESETS.mast, 64 under keel
-- No engine: the terrain is stubbed to open grass.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_lgm_aim_launch_sl.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local C = require("constants")

-- Terrain stub: open grass everywhere unless a test paints a tile.
TERRAIN_MASK = 0xFF
local painted = {}
function get_terrain(mx, my)
  return painted[my * 256 + mx] or C.T_GRASS
end

local K = require("kill_lgm")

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
local function near(a, b, eps) return math.abs(a - b) <= (eps or 1e-6) end

-- Every top-level constant, so restore() also undoes a whole preset.
local SAVED = {}
for k, v in pairs(C) do SAVED[k] = v end
local function restore()
  for k in pairs(C) do if SAVED[k] == nil then C[k] = nil end end
  for k, v in pairs(SAVED) do C[k] = v end
end

-- The init.lua fire-check step, as written there: shift the (deflected) aim
-- by the lead's move from the lead sight's flight to the launch sight's.
local function fire_check_aim(elm, h, aim_wx, aim_wy, target_sl, cur_sl)
  local T = elm.flight_ticks or 0
  if C.LGM_AIM_LEAD_AT_LAUNCH_SL and target_sl and cur_sl ~= target_sl
     and elm.predicted_wx then
    local nT = K.flight_ticks(cur_sl)
    local nx, ny = K.lead_for_T(elm, h, elm.predict_tier, nT)
    if nx then
      aim_wx = aim_wx + (nx - elm.predicted_wx)
      aim_wy = aim_wy + (ny - elm.predicted_wy)
      T = nT
    end
  end
  return aim_wx, aim_wy, T
end

-- A man on grass at (100,100) walking +y at 16 wu a tick; tank 8 tiles north.
local MX, MY = 100 * 256 + 128, 100 * 256 + 128
local function man(vx, vy)
  return { wx = MX, wy = MY, v_ema_x = vx, v_ema_y = vy, idnum = 3 }
end

-- ── defaults ──────────────────────────────────────────────────────────────
print("defaults")
check("LGM_AIM_LEAD_AT_LAUNCH_SL = true", C.LGM_AIM_LEAD_AT_LAUNCH_SL == true)
check("LGM_AIM_TERRAIN_SPEED = true", C.LGM_AIM_TERRAIN_SPEED == true)
for _, p in ipairs({ "mast", "keel" }) do
  local t = C.PRESETS[p]
  check(p .. ": LGM_AIM_LEAD_AT_LAUNCH_SL = false", t.LGM_AIM_LEAD_AT_LAUNCH_SL == false)
  check(p .. ": LGM_AIM_TERRAIN_SPEED = false", t.LGM_AIM_TERRAIN_SPEED == false)
end
local PR = require("pool_render")
local listed = {}
for _, n in ipairs(PR.C_NAMES) do listed[n] = true end
check("pool_render C_NAMES has both knobs",
      listed.LGM_AIM_LEAD_AT_LAUNCH_SL and listed.LGM_AIM_TERRAIN_SPEED)

-- ── A: lead at the launch sight ───────────────────────────────────────────
print("A  LGM_AIM_LEAD_AT_LAUNCH_SL")
C.LGM_AIM_TERRAIN_SPEED = false
C.KILL_LGM_LEAD_SCALE = 1.0
local T8, T9 = K.flight_ticks(8), K.flight_ticks(9)
check("flight 9 > flight 8", T9 > T8, T8 .. "/" .. T9)
do
  local m = man(0, 16)
  local x8, y8 = K.lead_for_T(m, nil, "linear", T8)
  local x9, y9 = K.lead_for_T(m, nil, "linear", T9)
  check("linear lead_for_T(T8) = pos + v*T8", near(x8, MX) and near(y8, MY + 16 * T8), y8)
  check("lead moves by v * (T9 - T8)", near(x9 - x8, 0) and near(y9 - y8, 16 * (T9 - T8)), y9 - y8)

  -- Fire check: lead made for sight 8, shell leaves at sight 9.
  C.LGM_AIM_LEAD_AT_LAUNCH_SL = true
  local elm = { wx = MX, wy = MY, v_ema_x = 0, v_ema_y = 16, idnum = 3,
                predicted_wx = x8, predicted_wy = y8, predict_tier = "linear",
                flight_ticks = T8, target_sightLen = 8 }
  -- A deflected aim (aim error / miss) 10 wu off the lead keeps its offset.
  local ax, ay, T = fire_check_aim(elm, nil, x8 + 10, y8, 8, 9)
  check("on: aim moved to the sight-9 lead (+ the deflection)",
        near(ax, x9 + 10) and near(ay, y9), string.format("%.1f,%.1f", ax, ay))
  check("on: T = flight_ticks(9)", T == T9, T)
  local bx, by, bT = fire_check_aim(elm, nil, x8, y8, 8, 8)
  check("on: same sight = no change", near(bx, x8) and near(by, y8) and bT == T8)

  -- kill_lgm.launch_burst (the init.lua fire check's code) gives the same
  -- shifted aim (LGM_AIM_LAUNCH_POSE off: the burst at info.gunrange).
  local saved_lp = C.LGM_AIM_LAUNCH_POSE
  C.LGM_AIM_LAUNCH_POSE = false
  local ev = {}
  local binfo = { tankx = MX, tanky = MY - 8 * 256, gunrange = 9, gun_angle = 128 }
  local csl, bxx, byy, lx, ly = K.launch_burst({}, binfo, 1, 0, 0, elm, 8, x8 + 10, y8, ev, nil)
  check("launch_burst: aim shifted as the fire check", near(lx, x9 + 10) and near(ly, y9),
        string.format("%.1f,%.1f", lx, ly))
  check("launch_burst: cur_sl 9, ev.lead_T = T9", csl == 9 and ev.lead_T == T9, ev.lead_T)
  check("launch_burst: burst straight south at shell_travel(9)",
        near(bxx, MX, 1e-6) and near(byy, MY - 8 * 256 + K.shell_travel(9), 1e-6), byy)
  C.LGM_AIM_LEAD_AT_LAUNCH_SL = false
  local _, _, _, ux, uy = K.launch_burst({}, binfo, 1, 0, 0, elm, 8, x8, y8, {}, nil)
  check("launch_burst, knob off: aim kept", near(ux, x8) and near(uy, y8))
  C.LGM_AIM_LEAD_AT_LAUNCH_SL = true
  C.LGM_AIM_LAUNCH_POSE = saved_lp
  -- Review 2026-12-07 fix 12: in init.lua the knob-on call comes before the
  -- off_aim gate and the LOS raycast, so both use the shifted aim.
  do
    local f = io.open("init.lua", "r")
    local src = f and f:read("*a") or ""
    if f then f:close() end
    local CALL = "cur_sl, explode_wx, explode_wy, aim_wx, aim_wy = kill_lgm.launch_burst("
    local a1 = src:find(CALL, 1, true)
    local g = src:find('_ev.status = "off_aim"', 1, true)
    local los = src:find("cpf.simulate_shot(info.tankx, info.tanky,", 1, true)
    local a2 = a1 and src:find(CALL, a1 + 1, true)
    check("init.lua: knob-on launch_burst before off_aim and LOS",
          a1 and g and los and a1 < g and a1 < los, tostring(a1) .. "/" .. tostring(g))
    check("init.lua: knob-off launch_burst after the LOS test", a2 and los and a2 > los, a2)
  end

  C.LGM_AIM_LEAD_AT_LAUNCH_SL = false
  local ox, oy, oT = fire_check_aim(elm, nil, x8, y8, 8, 9)
  check("off: old lead point kept", near(ox, x8) and near(oy, y8) and oT == T8,
        string.format("%.1f,%.1f T=%d", ox, oy, oT))
  C.LGM_AIM_LEAD_AT_LAUNCH_SL = true
end
do
  -- dest_lock: the sim toward the locked edge point, T steps of 16 on grass.
  local m = man(0, 16)
  local h = { dest_wx = MX, dest_wy = 250 * 256, v_ema_x = 0, v_ema_y = 16 }
  local x8, y8 = K.lead_for_T(m, h, "dest_lock", T8)
  local x9, y9 = K.lead_for_T(m, h, "dest_lock", T9)
  check("dest_lock: lead moves (T9 - T8) sim steps of 16", near(y9 - y8, 16 * (T9 - T8), 1e-3), y9 - y8)
  check("dest_lock: no data = nil", K.lead_for_T(m, {}, "dest_lock", T9) == nil)
end
do
  -- Pill-centre tiers do not depend on T.
  local m = man(0, 16)
  check("dest_pill: nil (aim stays the pill centre)", K.lead_for_T(m, {}, "dest_pill", T9) == nil)
  check("dest_pill_hold: nil", K.lead_for_T(m, {}, "dest_pill_hold", T9) == nil)
end
do
  -- The real predictor, end to end: predict_aim's linear lead equals
  -- lead_for_T at the flight it settled on.
  C.LGM_DEST_AIM, C.LGM_LEAD_STOP_RETURN = false, false
  local m = man(16, 0)
  local tx, ty = MX, MY - 8 * 256
  local ax, ay, sl, ft, _, tier = K.predict_aim(tx, ty, m, nil)
  local lx, ly = K.lead_for_T(m, nil, tier, ft)
  check("predict_aim tier linear", tier == "linear", tier)
  check("lead_for_T(tier, ft) = predict_aim's point", near(lx, ax, 1e-6) and near(ly, ay, 1e-6),
        string.format("%.1f,%.1f vs %.1f,%.1f sl=%d", lx, ly, ax, ay, sl))
  restore()
end

-- ── B: terrain speed ──────────────────────────────────────────────────────
print("B  LGM_AIM_TERRAIN_SPEED")
do
  local vx, vy = K.terrain_speed_v(MX, MY, 0, 12.8)
  check("grass: |v| 12.8 -> 16", near(math.sqrt(vx * vx + vy * vy), 16), vy)
  check("grass: heading kept (+y)", near(vx, 0) and vy > 0)
  local dx, dy = K.terrain_speed_v(MX, MY, 9, 9)
  check("diagonal: |v| = 16, heading 45 deg kept",
        near(math.sqrt(dx * dx + dy * dy), 16) and near(dx, dy), dx .. "," .. dy)
  local sx, sy = K.terrain_speed_v(MX, MY, 0, 0)
  check("stopped man keeps 0", sx == 0 and sy == 0)
  local lx, ly = K.terrain_speed_v(MX, MY, 0, 2)
  check("below LGM_DEST_MIN_SPEED: measured kept", lx == 0 and ly == 2, ly)
  painted[100 * 256 + 100] = C.T_FOREST
  local fx, fy = K.terrain_speed_v(MX, MY, 0, 12.8)
  check("forest: |v| -> 8", near(math.sqrt(fx * fx + fy * fy), 8), fy)
  painted[100 * 256 + 100] = C.T_RIVER
  local rx, ry = K.terrain_speed_v(MX, MY, 0, 12.8)
  check("river (speed 0): measured kept", rx == 0 and ry == 12.8, ry)
  painted[100 * 256 + 100] = nil
  -- Review 2026-12-07: LGM_AIM_TERRAIN_SPEED_MIN_FRAC 0.75. On grass (16)
  -- the tile speed replaces the measured one from 12 wu up; below, the
  -- measured velocity stays.
  check("LGM_AIM_TERRAIN_SPEED_MIN_FRAC = 0.75", C.LGM_AIM_TERRAIN_SPEED_MIN_FRAC == 0.75)
  check("C_NAMES has LGM_AIM_TERRAIN_SPEED_MIN_FRAC", listed.LGM_AIM_TERRAIN_SPEED_MIN_FRAC == true)
  local ax12, ay12 = K.terrain_speed_v(MX, MY, 0, 12)
  check("grass: 12 = 0.75 x 16 -> 16", ax12 == 0 and near(ay12, 16), ay12)
  local ax11, ay11 = K.terrain_speed_v(MX, MY, 0, 11.9)
  check("grass: 11.9 < 0.75 x 16 -> measured kept", ax11 == 0 and ay11 == 11.9, ay11)
  local dx5, dy5 = K.terrain_speed_v(MX, MY, 5, 5)
  check("grass: diagonal 7.07 -> measured kept", dx5 == 5 and dy5 == 5, dx5)
  painted[100 * 256 + 100] = C.T_FOREST
  local fx6, fy6 = K.terrain_speed_v(MX, MY, 0, 6)
  check("forest (8): 6 = 0.75 x 8 -> 8", near(fy6, 8) and fx6 == 0, fy6)
  local fx5, fy5 = K.terrain_speed_v(MX, MY, 0, 5)
  check("forest (8): 5 -> measured kept", fy5 == 5 and fx5 == 0, fy5)
  painted[100 * 256 + 100] = nil
  local sv = C.LGM_AIM_TERRAIN_SPEED_MIN_FRAC
  C.LGM_AIM_TERRAIN_SPEED_MIN_FRAC = 0
  local zx11, zy11 = K.terrain_speed_v(MX, MY, 0, 11.9)
  check("MIN_FRAC 0: any speed -> 16 (the old rule)", zx11 == 0 and near(zy11, 16), zy11)
  C.LGM_AIM_TERRAIN_SPEED_MIN_FRAC = sv

  -- Through predict_aim's linear tier.
  C.LGM_DEST_AIM, C.LGM_LEAD_STOP_RETURN = false, false
  local tx, ty = MX - 8 * 256, MY
  local m = man(0, 12.8)
  C.LGM_AIM_TERRAIN_SPEED = true
  local ax, ay, _, ft = K.predict_aim(tx, ty, m, nil)
  check("on: predict_aim leads at 16 wu/tick", near(ay - MY, 16 * ft * C.KILL_LGM_LEAD_SCALE, 1e-6),
        string.format("dy=%.1f ft=%d", ay - MY, ft))
  check("on: no sideways lead", near(ax, MX), ax)
  C.LGM_AIM_TERRAIN_SPEED = false
  local bx, by, _, bft = K.predict_aim(tx, ty, m, nil)
  check("off: predict_aim leads at the measured 12.8", near(by - MY, 12.8 * bft * C.KILL_LGM_LEAD_SCALE, 1e-6),
        string.format("dy=%.1f ft=%d", by - MY, bft))
  C.LGM_AIM_TERRAIN_SPEED = true
  local z = man(0, 0)
  local zx, zy = K.predict_aim(tx, ty, z, nil)
  check("on: stopped man is led where he stands", near(zx, MX) and near(zy, MY))
  -- lead_for_T uses the same velocity.
  C.LGM_AIM_LEAD_AT_LAUNCH_SL = true
  local qx, qy = K.lead_for_T(m, nil, "linear", 20)
  check("lead_for_T with B on: 16 wu/tick", near(qy - MY, 16 * 20 * C.KILL_LGM_LEAD_SCALE), qy - MY)
  restore()
end

-- ── C: fire WU ────────────────────────────────────────────────────────────
print("C  LGM_KILL_FIRE_WU")
local function tuning_with(tbl)
  restore()
  for k, v in pairs(tbl or {}) do C[k] = v end
  K.reset_tuning()
  return K.tuning()
end
check("default LGM_KILL_FIRE_WU = 140", C.LGM_KILL_FIRE_WU == 140, C.LGM_KILL_FIRE_WU)
check("default tuning().fire_wu = 140", tuning_with({}).fire_wu == 140, tuning_with({}).fire_wu)
check("PRESETS.mast LGM_KILL_FIRE_WU = 144", C.PRESETS.mast.LGM_KILL_FIRE_WU == 144,
      C.PRESETS.mast.LGM_KILL_FIRE_WU)
check("PRESETS.keel LGM_KILL_FIRE_WU = 64 (unchanged)", C.PRESETS.keel.LGM_KILL_FIRE_WU == 64,
      C.PRESETS.keel.LGM_KILL_FIRE_WU)
-- Both presets turn the package master off, so tuning().fire_wu is
-- KILL_LGM_FIRE_WU there (unchanged by this commit); with the master turned
-- back on, mast reads its own 144.
local mt = tuning_with(C.PRESETS.mast)
check("mast tuning().fire_wu = its KILL_LGM_FIRE_WU (master off)",
      mt.on == false and mt.fire_wu == (C.PRESETS.mast.KILL_LGM_FIRE_WU or SAVED.KILL_LGM_FIRE_WU), mt.fire_wu)
local mo = {}
for k, v in pairs(C.PRESETS.mast) do mo[k] = v end
mo.LGM_KILL_IMPROVED = true
check("mast + LGM_KILL_IMPROVED=true: fire_wu = 144", tuning_with(mo).fire_wu == 144, tuning_with(mo).fire_wu)
local kt = tuning_with(C.PRESETS.keel)
check("keel tuning().fire_wu = 64", kt.fire_wu == 64, kt.fire_wu)
restore()
K.reset_tuning()

-- ── D: hold on a returning man while the gap closes ───────────────────────
print("D  LGM_FIRE_RETURN_HOLD")
check("default LGM_FIRE_RETURN_HOLD = true", C.LGM_FIRE_RETURN_HOLD == true)
check("LGM_FIRE_RETURN_HOLD_WU = 100", C.LGM_FIRE_RETURN_HOLD_WU == 100)
check("LGM_FIRE_RETURN_HOLD_MAX_TICKS = 3", C.LGM_FIRE_RETURN_HOLD_MAX_TICKS == 3)
check("mast: LGM_FIRE_RETURN_HOLD = false", C.PRESETS.mast.LGM_FIRE_RETURN_HOLD == false)
check("keel: LGM_FIRE_RETURN_HOLD = false", C.PRESETS.keel.LGM_FIRE_RETURN_HOLD == false)
check("pool_render C_NAMES has the hold knobs", listed.LGM_FIRE_RETURN_HOLD
      and listed.LGM_FIRE_RETURN_HOLD_WU and listed.LGM_FIRE_RETURN_HOLD_MAX_TICKS)
-- The init.lua fire-check order: gap above fire_wu = no shot; then the hold
-- (knob on only); else fire.
local FW = 140
-- enters = a status above the hold wins this tick (enters_tank); only a
-- reported hold is counted (K.return_hold_taken, review 2026-12-07).
local function decide(h, why, off, now, enters)
  local hold = false
  if C.LGM_FIRE_RETURN_HOLD then hold = K.return_hold(h, why, off, now, FW) end
  if off > FW then return "gunrange_off" end
  if enters then return "enters_tank" end
  if hold then K.return_hold_taken(h); return "hold" end
  return "fire"
end
do
  local h = {}
  check("off 150 > fire_wu: no shot (gap noted)",decide(h, "returning", 150, 1) == "gunrange_off")
  check("returning, shrinking, off 128: hold", decide(h, "returning", 128, 2) == "hold")
  check("hold 2", decide(h, "returning", 124, 3) == "hold")
  check("hold 3", decide(h, "returning", 120, 4) == "hold")
  check("hold count reached 3: fire", decide(h, "returning", 116, 5) == "fire")
end
do
  -- Review 2026-12-07: ticks where enters_tank wins do not count.
  local h = {}
  decide(h, "returning", 136, 1)
  check("enters wins t2 (hold would apply)", decide(h, "returning", 132, 2, true) == "enters_tank")
  check("enters wins t3", decide(h, "returning", 130, 3, true) == "enters_tank")
  check("count still 0 after 2 enters ticks", h.ret_hold.held == 0, h.ret_hold.held)
  check("t4: hold 1", decide(h, "returning", 128, 4) == "hold")
  check("t5: hold 2", decide(h, "returning", 124, 5) == "hold")
  check("t6: hold 3", decide(h, "returning", 120, 6) == "hold")
  check("t7: count 3 reached: fire", decide(h, "returning", 116, 7) == "fire")
  check("return_hold_taken(nil) = 0", K.return_hold_taken(nil) == 0)
end
do
  local h = {}
  decide(h, "returning", 130, 1)
  check("returning, off 98: fire at once", decide(h, "returning", 98, 2) == "fire")
  local g = {}
  decide(g, "returning", 120, 1)
  check("returning, gap growing: fire", decide(g, "returning", 125, 2) == "fire")
  local s = {}
  decide(s, "returning", 130, 1)
  check("returning, last gap 2 ticks old: fire", decide(s, "returning", 128, 3) == "fire")
  local n = {}
  decide(n, "no_pill", 130, 1)
  check("not returning: fire", decide(n, "no_pill", 128, 2) == "fire")
  check("no history entry: fire", decide(nil, "returning", 128, 2) == "fire")
  C.LGM_FIRE_RETURN_HOLD = false
  local o = {}
  decide(o, "returning", 130, 1)
  check("knob off: fire", decide(o, "returning", 128, 2) == "fire")
  check("knob off: no state written", o.ret_hold == nil)
  C.LGM_FIRE_RETURN_HOLD = true
end
do
  -- The fire check in init.lua calls return_hold and holds on _ev.ret_hold.
  local f = io.open("init.lua", "r")
  local src = f and f:read("*a") or ""
  if f then f:close() end
  if HAS_PRINT2 then
    check("init.lua: hold branch wired", src:find("elseif _ev.ret_hold then", 1, true) ~= nil
          and src:find("kill_lgm.return_hold(", 1, true) ~= nil
          and src:find("kill_lgm.return_hold_taken(", 1, true) ~= nil
          and src:find("LGM_FIRE_HOLD t=%d lgm=%s off=%d prev=%d held=%d why=returning", 1, true) ~= nil)
  end
end
restore()

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
