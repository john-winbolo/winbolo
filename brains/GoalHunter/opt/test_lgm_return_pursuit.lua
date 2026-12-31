-- =========================================================================
-- test_lgm_return_pursuit.lua — standalone unit tests for the 2026-12-07
-- kill-LGM changes:
--   A  C.LGM_OWNER_BY_IDNUM: kill_lgm.owner_tank_id (perception's
--      near_tank_idnum) = the LGM object's idnum, his owner's player number
--   B  C.LGM_AIM_RETURN_PURSUIT: kill_lgm.return_pursuit_sim walks a man home
--      toward his moving tank, tick by tick (lgm.c lgmReturn); predict_aim
--      tier "return_pursuit"; lead_for_T with it; the fire check holds when
--      he enters his tank before the burst ("enters_tank")
--   C  C.LGM_PURSUIT_ENTER_MOVING_TICKS: the enters_tank hold only once his
--      tank has moved that many brain ticks in a row (note_owner_pos
--      h.owner_moving); a tank that just set off from rest does not hold
--   E  C.LGM_AIM_PURSUIT_TURN_BLEND: his tank's turn rate (note_owner_pos,
--      frame heading, wrap-safe); a turning tank blends the pursuit point
--      with the straight-line point (predict_aim, lead_for_T)
-- No engine: the terrain is stubbed to open grass.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_lgm_return_pursuit.lua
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

local SAVED = {}
for k, v in pairs(C) do SAVED[k] = v end
local function restore()
  for k in pairs(C) do if SAVED[k] == nil then C[k] = nil end end
  for k, v in pairs(SAVED) do C[k] = v end
end

-- The init.lua fire-check steps for this change, as written there: the
-- enters flag from predict_aim, replaced by lead_for_T's when the shell
-- leaves with another sight; then the status order (gunrange_off first).
local function fire_status(elm, h, target_sl, cur_sl, impact_off, kill_wu)
  local enters = elm.predict_tier == "return_pursuit" and elm.pursuit
                 and elm.pursuit.enters or false
  if C.LGM_AIM_LEAD_AT_LAUNCH_SL and target_sl and cur_sl ~= target_sl
     and elm.predicted_wx then
    local nx, _, en = K.lead_for_T(elm, h, elm.predict_tier, K.flight_ticks(cur_sl))
    if nx and elm.predict_tier == "return_pursuit" then enters = en and true or false end
  end
  if impact_off > kill_wu then return "gunrange_off" end
  if C.LGM_AIM_RETURN_PURSUIT and enters and K.pursuit_entry_holds(elm.pursuit) then
    return "enters_tank"
  end
  return "shooting"
end

local MX, MY = 100 * 256 + 128, 100 * 256 + 128

-- ── defaults ──────────────────────────────────────────────────────────────
print("defaults")
check("LGM_OWNER_BY_IDNUM = true", C.LGM_OWNER_BY_IDNUM == true)
check("LGM_AIM_RETURN_PURSUIT = true", C.LGM_AIM_RETURN_PURSUIT == true)
for _, p in ipairs({ "mast", "keel" }) do
  local t = C.PRESETS[p]
  check(p .. ": LGM_OWNER_BY_IDNUM = false", t.LGM_OWNER_BY_IDNUM == false)
  check(p .. ": LGM_AIM_RETURN_PURSUIT = false", t.LGM_AIM_RETURN_PURSUIT == false)
end
local PR = require("pool_render")
local listed = {}
for _, n in ipairs(PR.C_NAMES) do listed[n] = true end
check("pool_render C_NAMES has both knobs",
      listed.LGM_OWNER_BY_IDNUM and listed.LGM_AIM_RETURN_PURSUIT)

-- ── A: owner by idnum ─────────────────────────────────────────────────────
print("A  LGM_OWNER_BY_IDNUM")
do
  -- Tank 5 stands next to the man; his own tank (player 2) is 3 tiles off.
  local tanks = { { id = 2, wx = MX + 3 * 256, wy = MY },
                  { id = 5, wx = MX + 64,      wy = MY } }
  local ob = { idnum = 2, x = MX, y = MY }
  C.LGM_OWNER_BY_IDNUM = true
  check("on: owner = ob.idnum (2), not the nearer tank 5",
        K.owner_tank_id(ob, nil, tanks) == 2, K.owner_tank_id(ob, nil, tanks))
  check("on: a wrong kept id is replaced", K.owner_tank_id(ob, 5, tanks) == 2)
  check("on: his tank not in view: still ob.idnum", K.owner_tank_id(ob, nil, {}) == 2)
  C.LGM_OWNER_BY_IDNUM = false
  check("off: first sighting = nearest tank (5)", K.owner_tank_id(ob, nil, tanks) == 5,
        K.owner_tank_id(ob, nil, tanks))
  check("off: kept id stays", K.owner_tank_id(ob, 2, tanks) == 2)
  check("off: no tank within 4 tiles = nil",
        K.owner_tank_id(ob, nil, { { id = 7, wx = MX + 5 * 256, wy = MY } }) == nil)
  C.LGM_OWNER_BY_IDNUM = true
end
do
  -- note_owner_pos keeps his tank's velocity: perception's vx/vy, else the
  -- step from last tick's position.
  local h = {}
  local lgm = { near_tank_idnum = 2 }
  K.note_owner_pos(h, lgm, { { id = 2, wx = 1000, wy = 2000, vx = 3, vy = -4 } }, 10)
  check("owner velocity from the tank entry", h.owner_vx == 3 and h.owner_vy == -4
        and h.owner_src == "tank")
  K.note_owner_pos(h, lgm, { { id = 2, wx = 1010, wy = 2005 } }, 11)
  check("no vx on the entry: step from last tick", h.owner_vx == 10 and h.owner_vy == 5,
        tostring(h.owner_vx) .. "," .. tostring(h.owner_vy))
  K.note_owner_pos(h, lgm, {}, 12)
  check("tank not visible: tank_last, no velocity", h.owner_src == "tank_last"
        and h.owner_vx == nil)
end

-- ── B: pursuit sim ────────────────────────────────────────────────────────
print("B  LGM_AIM_RETURN_PURSUIT: sim")
C.KILL_LGM_LEAD_SCALE = 1.0
do
  -- Still tank 10 tiles east: a straight walk at 16 wu a tick on grass.
  local ps = { tx = MX + 10 * 256, ty = MY, tvx = 0, tvy = 0, fb = 16 }
  local ex, ey, en, k = K.return_pursuit_sim(MX, MY, ps, 20)
  check("still tank: 20 ticks = 320 wu straight east", near(ex, MX + 320, 1e-6) and near(ey, MY, 1e-6),
        string.format("%.2f,%.2f", ex, ey))
  check("still tank: does not enter", en == false and k == nil)
end
do
  -- Tank 10 tiles east driving south (+y) at 12 wu a tick: the path bends.
  local T = 30
  local ps = { tx = MX + 10 * 256, ty = MY, tvx = 0, tvy = 12, fb = 16 }
  local ex, ey, en = K.return_pursuit_sim(MX, MY, ps, T)
  -- The straight lead toward the tank's start (no bend).
  local sx, sy = MX + 16 * T, MY
  local gap = math.sqrt((ex - sx) ^ 2 + (ey - sy) ^ 2)
  check("moving tank: he walks south too (> 24 wu)", ey > MY + 24, ey - MY)
  check("moving tank: end differs from the straight lead by > 24 wu", gap > 24, gap)
  check("moving tank: each step is 16 wu (total path <= 16 * T)",
        math.sqrt((ex - MX) ^ 2 + (ey - MY) ^ 2) <= 16 * T + 1e-6)
  check("moving tank: not in yet", en == false)
end
do
  -- Still tank 2 tiles east: 512 wu; he enters once |dx| <= 128: k = 24.
  local ps = { tx = MX + 512, ty = MY, tvx = 0, tvy = 0, fb = 16 }
  local ex, ey, en, k = K.return_pursuit_sim(MX, MY, ps, 30)
  check("enters at tick 24", en == true and k == 24, k)
  check("end point = where he enters (dx 128)", near(ex, MX + 384, 1e-6) and near(ey, MY, 1e-6), ex - MX)
  local _, _, en2 = K.return_pursuit_sim(MX, MY, ps, 23)
  check("23 ticks: not in yet", en2 == false)
end
do
  -- Tile of speed 0 under him (his blessed square): his measured speed.
  painted[100 * 256 + 100] = C.T_PILLBOX
  local ps = { tx = MX + 10 * 256, ty = MY, tvx = 0, tvy = 0, fb = 8 }
  local ex = K.return_pursuit_sim(MX, MY, ps, 1)
  check("speed-0 tile: steps at his measured speed (8)", near(ex, MX + 8, 1e-6), ex - MX)
  painted[100 * 256 + 100] = nil
  -- A river tile east of him blocks the x step.
  painted[100 * 256 + 101] = C.T_RIVER
  local ps2 = { tx = MX + 10 * 256, ty = MY, tvx = 0, tvy = 0, fb = 16 }
  local bx = K.return_pursuit_sim(MX, MY, ps2, 20)
  check("river east: blocked at the tile edge", bx < 101 * 256, bx)
  painted[100 * 256 + 101] = nil
end
do
  -- Lead scale: 0.5 = half the steps.
  C.KILL_LGM_LEAD_SCALE = 0.5
  local ps = { tx = MX + 10 * 256, ty = MY, tvx = 0, tvy = 0, fb = 16 }
  local ex = K.return_pursuit_at(MX, MY, ps, 20)
  check("lead scale 0.5: 10 steps", near(ex, MX + 160, 1e-6), ex - MX)
  C.KILL_LGM_LEAD_SCALE = 1.0
end

-- ── B: predict_aim tier ───────────────────────────────────────────────────
print("B  LGM_AIM_RETURN_PURSUIT: predict_aim")
local function returning(owner_dx, owner_dy, tvx, tvy, src, moving)
  local lgm = { wx = MX, wy = MY, v_ema_x = 16, v_ema_y = 0, idnum = 2,
                near_tank_idnum = 2, dest_why = "returning" }
  local h = { v_ema_x = 16, v_ema_y = 0, owner_id = 2, owner_src = src or "tank",
              owner_wx = MX + owner_dx, owner_wy = MY + owner_dy,
              owner_vx = tvx, owner_vy = tvy,
              owner_moving = moving or C.LGM_PURSUIT_ENTER_MOVING_TICKS }
  return lgm, h
end
C.LGM_DEST_AIM, C.LGM_LEAD_STOP_RETURN, C.LGM_AIM_TERRAIN_SPEED = true, false, false
local GUN_X, GUN_Y = MX, MY - 6 * 256   -- our tank 6 tiles north
do
  local lgm, h = returning(10 * 256, 0, 0, 12)
  local ax, ay, sl, ft, _, tier = K.predict_aim(GUN_X, GUN_Y, lgm, h)
  check("returning + tank seen: tier return_pursuit", tier == "return_pursuit", tier)
  check("h.pursuit written", h.pursuit ~= nil and h.pursuit.T ~= nil)
  check("aim = pursuit end point", h.pursuit and near(ax, h.pursuit.ex) and near(ay, h.pursuit.ey))
  check("aim = return_pursuit_at at the refit T",
        h.pursuit and (function()
          local x, y = K.return_pursuit_at(MX, MY, h.pursuit, h.pursuit.T)
          return near(x, ax) and near(y, ay)
        end)())
  check("flight = flight_ticks(sight)", ft == K.flight_ticks(sl))
  -- The refit: T is the flight to the aim point (converge loop).
  local qd = math.sqrt((GUN_X - ax) ^ 2 + (GUN_Y - ay) ^ 2)
  check("T settled on the flight to the lead point",
        h.pursuit and h.pursuit.T == K.flight_ticks(K.sight_for(qd)), h.pursuit and h.pursuit.T)
  check("bent: aim south of his row", ay > MY + 16, ay - MY)

  -- lead_for_T with the new tier = the same sim for a forced T.
  local T9 = K.flight_ticks(9)
  local x9, y9, en9 = K.lead_for_T(lgm, h, "return_pursuit", T9)
  local rx, ry = K.return_pursuit_at(MX, MY, h.pursuit, T9)
  check("lead_for_T(return_pursuit) = return_pursuit_at", near(x9, rx) and near(y9, ry))
  check("lead_for_T(return_pursuit) gives the enters flag", en9 == false)
  check("lead_for_T(return_pursuit) without h.pursuit = nil",
        K.lead_for_T(lgm, {}, "return_pursuit", T9) == nil)
end
do
  -- Tank not visible this tick: linear, as before.
  local lgm, h = returning(10 * 256, 0, 0, 12, "tank_last")
  local _, _, _, _, _, tier = K.predict_aim(GUN_X, GUN_Y, lgm, h)
  check("tank not seen: linear", tier == "linear", tier)
  check("tank not seen: no h.pursuit", h.pursuit == nil)
  -- Not returning: linear.
  local l2, h2 = returning(10 * 256, 0, 0, 12)
  l2.dest_why = "no_pill"
  local _, _, _, _, _, t2 = K.predict_aim(GUN_X, GUN_Y, l2, h2)
  check("not returning: linear", t2 == "linear", t2)
  -- Review 2026-12-07: a returning man with a dest_lock gets the pursuit
  -- tier (the lock is a fixed point, his tank moves).
  local l3, h3 = returning(10 * 256, 0, 0, 12)
  h3.dest_locked, h3.dest_wx, h3.dest_wy = true, MX + 100 * 256, MY
  local _, _, _, _, _, t3 = K.predict_aim(GUN_X, GUN_Y, l3, h3)
  check("dest_lock + returning: return_pursuit wins", t3 == "return_pursuit", t3)
  -- Not returning: the dest_lock keeps its tier.
  local l4, h4 = returning(10 * 256, 0, 0, 12)
  l4.dest_why = "no_pill"
  h4.dest_locked, h4.dest_wx, h4.dest_wy = true, MX + 100 * 256, MY
  local _, _, _, _, _, t4 = K.predict_aim(GUN_X, GUN_Y, l4, h4)
  check("dest_lock, not returning: dest_lock", t4 == "dest_lock", t4)
  -- Returning but his tank not seen: no pursuit inputs, the dest_lock.
  local l5, h5 = returning(10 * 256, 0, 0, 12, "tank_last")
  h5.dest_locked, h5.dest_wx, h5.dest_wy = true, MX + 100 * 256, MY
  local _, _, _, _, _, t5 = K.predict_aim(GUN_X, GUN_Y, l5, h5)
  check("dest_lock + returning, tank not seen: dest_lock", t5 == "dest_lock", t5)
  -- Knob off: the dest_lock, as before.
  C.LGM_AIM_RETURN_PURSUIT = false
  local l6, h6 = returning(10 * 256, 0, 0, 12)
  h6.dest_locked, h6.dest_wx, h6.dest_wy = true, MX + 100 * 256, MY
  local _, _, _, _, _, t6 = K.predict_aim(GUN_X, GUN_Y, l6, h6)
  check("knob off, dest_lock + returning: dest_lock", t6 == "dest_lock", t6)
  C.LGM_AIM_RETURN_PURSUIT = true
end
do
  -- Knob off: the linear tier exactly as before.
  local lgm, h = returning(10 * 256, 0, 0, 12)
  C.LGM_AIM_RETURN_PURSUIT = false
  local ax, ay, sl, _, _, tier = K.predict_aim(GUN_X, GUN_Y, lgm, h)
  check("off: tier linear", tier == "linear", tier)
  check("off: no h.pursuit", h.pursuit == nil)
  local lx, ly = K.lead_for_T(lgm, h, "linear", K.flight_ticks(sl))
  check("off: aim = linear pos + v * T", near(ax, lx) and near(ay, ly) and near(ay, MY),
        string.format("%.1f,%.1f", ax, ay))
  C.LGM_AIM_RETURN_PURSUIT = true
end

-- ── B: enters his tank before the burst ───────────────────────────────────
print("B  LGM_AIM_RETURN_PURSUIT: enters_tank")
do
  -- His tank 2 tiles east, still: he is in it at tick 24; the flight from
  -- 6 tiles is longer.
  local lgm, h = returning(512, 0, 0, 0)
  local ax, ay, sl, ft, _, tier = K.predict_aim(GUN_X, GUN_Y, lgm, h)
  check("enters: tier return_pursuit", tier == "return_pursuit", tier)
  check("enters: flag set, tick 24", h.pursuit and h.pursuit.enters == true
        and h.pursuit.enter_k == 24, h.pursuit and h.pursuit.enter_k)
  check("enters: flight longer than 24 ticks", ft > 24, ft)
  local elm = { wx = MX, wy = MY, predicted_wx = ax, predicted_wy = ay,
                predict_tier = tier, pursuit = h.pursuit, flight_ticks = ft }
  check("fire check: enters_tank (no shot)", fire_status(elm, h, sl, sl, 10, 140) == "enters_tank")
  check("fire check: far gap still gunrange_off", fire_status(elm, h, sl, sl, 200, 140) == "gunrange_off")
  -- Launch sight much shorter: the lead_for_T answer for that flight wins.
  local short_sl = 2
  check("launch sight 2: flight shorter than 24", K.flight_ticks(short_sl) < 24, K.flight_ticks(short_sl))
  check("fire check, launch sight 2: he is not in yet, shoot",
        fire_status(elm, h, sl, short_sl, 10, 140) == "shooting")
  C.LGM_AIM_RETURN_PURSUIT = false
  check("knob off: no enters hold", fire_status(elm, h, sl, sl, 10, 140) == "shooting")
  C.LGM_AIM_RETURN_PURSUIT = true
end
do
  -- init.lua and perception.lua wiring.
  local f = io.open("init.lua", "r")
  local src = f and f:read("*a") or ""
  if f then f:close() end
  check("init.lua: enters_tank branch wired",
        src:find('elseif C.LGM_AIM_RETURN_PURSUIT and _ev.enters', 1, true) ~= nil
        and src:find('and kill_lgm.pursuit_entry_holds(elm.pursuit) then', 1, true) ~= nil
        and src:find('_ev.status = "enters_tank"', 1, true) ~= nil)
  f = io.open("perception.lua", "r")
  local ps = f and f:read("*a") or ""
  if f then f:close() end
  if HAS_PRINT2 then
    check("perception.lua: owner_tank_id + pursuit log wired",
          ps:find("kill_lgm.owner_tank_id(ob, near_tank_idnum, enemy_tanks)", 1, true) ~= nil
          and ps:find("LGM_PURSUIT t=%d lgm=%s tank=%s T=%d end=(%d,%d) enters=%s moving=%d", 1, true) ~= nil
          and ps:find("C.LGM_DEST_HOLD_FIRE or C.LGM_AIM_RETURN_PURSUIT", 1, true) ~= nil)
  end
end

-- ── C: the enters_tank hold needs a moving streak ─────────────────────────
print("C  LGM_PURSUIT_ENTER_MOVING_TICKS")
check("LGM_PURSUIT_ENTER_MOVING_TICKS = 10", C.LGM_PURSUIT_ENTER_MOVING_TICKS == 10)
check("pool_render C_NAMES has LGM_PURSUIT_ENTER_MOVING_TICKS",
      listed.LGM_PURSUIT_ENTER_MOVING_TICKS == true)
check("moving threshold = 1 wu per brain tick", K.OWNER_MOVING_WU == 1)
do
  -- note_owner_pos counts the ticks in a row his tank moves >= 1 wu a tick.
  local h = {}
  local lgm = { near_tank_idnum = 2 }
  local x = 1000
  K.note_owner_pos(h, lgm, { { id = 2, wx = x, wy = 2000, vx = 0, vy = 0 } }, 1)
  check("at rest: streak 0", h.owner_moving == 0, h.owner_moving)
  for t = 2, 11 do
    x = x + 6
    K.note_owner_pos(h, lgm, { { id = 2, wx = x, wy = 2000, vx = 6, vy = 0 } }, t)
  end
  check("10 moving ticks: streak 10", h.owner_moving == 10, h.owner_moving)
  K.note_owner_pos(h, lgm, { { id = 2, wx = x, wy = 2000, vx = 0.5, vy = 0.5 } }, 12)
  check("speed below 1 wu: streak back to 0", h.owner_moving == 0, h.owner_moving)
  K.note_owner_pos(h, lgm, { { id = 2, wx = x, wy = 2000, vx = 0, vy = 1 } }, 13)
  check("exactly 1 wu a tick counts as moving", h.owner_moving == 1, h.owner_moving)
  K.note_owner_pos(h, lgm, { { id = 2, wx = x, wy = 2000, vx = 4, vy = 0 } }, 15)
  check("a gap (tick 14 not seen): streak restarts at 1", h.owner_moving == 1, h.owner_moving)
  K.note_owner_pos(h, lgm, {}, 16)
  check("not visible: streak 0", h.owner_moving == 0, h.owner_moving)
  -- velocity from the position step (no vx on the entry)
  local h2 = {}
  K.note_owner_pos(h2, lgm, { { id = 2, wx = 500, wy = 500 } }, 1)
  K.note_owner_pos(h2, lgm, { { id = 2, wx = 508, wy = 500 } }, 2)
  check("stepped 8 wu (no vx): streak 1", h2.owner_moving == 1, h2.owner_moving)
  -- a new owner id restarts
  K.note_owner_pos(h2, { near_tank_idnum = 3 }, { { id = 3, wx = 9, wy = 9, vx = 5, vy = 0 } }, 3)
  check("new owner: streak restarts at 1", h2.owner_moving == 1, h2.owner_moving)
end
do
  -- Review 2026-12-07: h.owner_still, the same count for a tank seen still.
  local h = {}
  local lgm = { near_tank_idnum = 2 }
  for t = 1, 10 do
    K.note_owner_pos(h, lgm, { { id = 2, wx = 1000, wy = 2000, vx = 0, vy = 0 } }, t)
  end
  check("10 still ticks: still 10, moving 0", h.owner_still == 10 and h.owner_moving == 0, h.owner_still)
  K.note_owner_pos(h, lgm, { { id = 2, wx = 1004, wy = 2000, vx = 4, vy = 0 } }, 11)
  check("moves: still 0, moving 1", h.owner_still == 0 and h.owner_moving == 1, h.owner_still)
  K.note_owner_pos(h, lgm, { { id = 2, wx = 1004, wy = 2000, vx = 0.5, vy = 0 } }, 12)
  check("below 1 wu: still 1", h.owner_still == 1, h.owner_still)
  K.note_owner_pos(h, lgm, { { id = 2, wx = 1004, wy = 2000, vx = 0, vy = 0 } }, 14)
  check("a gap: still restarts at 1", h.owner_still == 1, h.owner_still)
  K.note_owner_pos(h, lgm, {}, 15)
  check("not visible: still 0", h.owner_still == 0, h.owner_still)
  K.note_owner_pos(h, lgm, { { id = 2, wx = 1004, wy = 2000, vx = 0, vy = 0 } }, 16)
  K.note_owner_pos(h, { near_tank_idnum = 4 }, { { id = 4, wx = 9, wy = 9, vx = 0, vy = 0 } }, 17)
  check("new owner: still restarts at 1", h.owner_still == 1, h.owner_still)
  check("return_pursuit_state carries ps.still",
        K.return_pursuit_state({ dest_why = "returning", near_tank_idnum = 4 },
          { owner_src = "tank", owner_wx = 9, owner_wy = 9, owner_id = 4,
            owner_still = 7 }).still == 7)
  check("holds: still 10", K.pursuit_entry_holds({ moving = 0, still = 10 }) == true)
  check("holds: still 9, moving 9: no", K.pursuit_entry_holds({ moving = 9, still = 9 }) == false)
  check("holds: moving 10", K.pursuit_entry_holds({ moving = 10, still = 0 }) == true)
  check("holds: no ps: no", K.pursuit_entry_holds(nil) == false)
end
do
  -- The try2 case: his tank 2 tiles east has just set off from rest, so
  -- its measured velocity is 0; the sim walks him into it before the burst.
  local lgm, h = returning(512, 0, 0, 0, "tank", 0)
  local ax, ay, sl, ft, _, tier = K.predict_aim(GUN_X, GUN_Y, lgm, h)
  check("from rest: tier return_pursuit, enters predicted",
        tier == "return_pursuit" and h.pursuit and h.pursuit.enters == true)
  check("from rest: ps.moving = 0", h.pursuit and h.pursuit.moving == 0)
  local elm = { wx = MX, wy = MY, predicted_wx = ax, predicted_wy = ay,
                predict_tier = tier, pursuit = h.pursuit, flight_ticks = ft }
  check("from rest: entry ignored, shoot", fire_status(elm, h, sl, sl, 10, 140) == "shooting")
  check("from rest: aim kept at the pursuit point",
        near(ax, h.pursuit.ex) and near(ay, h.pursuit.ey))
  check("from rest: far gap still gunrange_off", fire_status(elm, h, sl, sl, 200, 140) == "gunrange_off")
  -- 9 ticks moving: still ignored; 10: the hold.
  local l9, h9 = returning(512, 0, 0, 0, "tank", 9)
  local a9x, a9y, s9, f9, _, t9 = K.predict_aim(GUN_X, GUN_Y, l9, h9)
  local e9 = { wx = MX, wy = MY, predicted_wx = a9x, predicted_wy = a9y,
               predict_tier = t9, pursuit = h9.pursuit, flight_ticks = f9 }
  check("9 moving ticks: shoot", fire_status(e9, h9, s9, s9, 10, 140) == "shooting")
  local l10, h10 = returning(512, 0, 0, 0, "tank", 10)
  local a10x, a10y, s10, f10, _, t10 = K.predict_aim(GUN_X, GUN_Y, l10, h10)
  local e10 = { wx = MX, wy = MY, predicted_wx = a10x, predicted_wy = a10y,
                predict_tier = t10, pursuit = h10.pursuit, flight_ticks = f10 }
  check("10 moving ticks: enters_tank", fire_status(e10, h10, s10, s10, 10, 140) == "enters_tank")
  -- Review 2026-12-07: his tank seen still (parked) 10 ticks: the entry
  -- is real, hold; 9 ticks: shoot.
  local ls, hs = returning(512, 0, 0, 0, "tank", 0)
  hs.owner_still = 10
  local asx, asy, ss, fs, _, ts = K.predict_aim(GUN_X, GUN_Y, ls, hs)
  local es = { wx = MX, wy = MY, predicted_wx = asx, predicted_wy = asy,
               predict_tier = ts, pursuit = hs.pursuit, flight_ticks = fs }
  check("parked 10 ticks: enters_tank", fire_status(es, hs, ss, ss, 10, 140) == "enters_tank")
  hs.owner_still = 9
  K.predict_aim(GUN_X, GUN_Y, ls, hs)
  es.pursuit = hs.pursuit
  check("parked 9 ticks: shoot", fire_status(es, hs, ss, ss, 10, 140) == "shooting")
  C.LGM_PURSUIT_ENTER_MOVING_TICKS = 0
  check("constant 0: from rest holds again (old behaviour)",
        fire_status(elm, h, sl, sl, 10, 140) == "enters_tank")
  C.LGM_PURSUIT_ENTER_MOVING_TICKS = 10
end
restore()

-- ── D: find_dest_pill, a pill nearer than his tank ───────────────────────
-- Review round 2 (2026-12-08): his tank on the same ray beyond the pill =
-- returning (he walks past the pill); round 1 locked the pill.
print("D  LGM_OWNER_BY_IDNUM: find_dest_pill, tank beyond the pill = returning")
do
  local function q16(v) return math.floor(v / 16) * 16 end
  local function walk_east(n)
    local st, lgm = {}, nil
    for i = 1, n do
      lgm = { wx = q16(MX + 16 * (i - 1)), wy = q16(MY), idnum = 7 }
      K.update_velocity(st, lgm, i)
    end
    return st._enemy_lgm_history[7], lgm, n
  end
  C.LGM_DEST_AIM, C.LGM_DEST_LIVE_PILLS, C.LGM_DEST_PASS_THROUGH = true, true, false
  local h, lgm, now = walk_east(24)   -- ends near x = 101.4 tiles
  lgm.near_tank_idnum = 4
  local pills = { [1] = { mx = 105, my = 100, health = 0, owner = "hostile", in_tank = false } }
  local tank_far  = { { id = 4, wx = 108 * 256, wy = MY } }   -- behind the pill
  local tank_near = { { id = 4, wx = 103 * 256, wy = MY } }   -- before the pill
  C.LGM_OWNER_BY_IDNUM = true
  local dp, _, why = K.find_dest_pill(h, lgm, pills, tank_far, now)
  check("on: pill nearer than his tank (tank on the ray beyond) -> returning",
        dp == nil and why == "returning", why)
  local dp2, _, why2 = K.find_dest_pill(h, lgm, pills, tank_near, now)
  check("on: his tank nearer than the pill -> returning", dp2 == nil and why2 == "returning", why2)
  local dp3, _, why3 = K.find_dest_pill(h, lgm, {}, tank_far, now)
  check("on: no pill -> returning", dp3 == nil and why3 == "returning", why3)
  C.LGM_OWNER_BY_IDNUM = false
  local dp4, _, why4 = K.find_dest_pill(h, lgm, pills, tank_far, now)
  check("off: returning at once (as before)", dp4 == nil and why4 == "returning", why4)
  C.LGM_OWNER_BY_IDNUM = true
end

-- ── E: LGM_AIM_PURSUIT_TURN_BLEND ─────────────────────────────────────────
print("E  LGM_AIM_PURSUIT_TURN_BLEND")
check("default: blend off", C.LGM_AIM_PURSUIT_TURN_BLEND == false)
for _, p in ipairs({ "mast", "keel" }) do
  check(p .. ": LGM_AIM_PURSUIT_TURN_BLEND = false", C.PRESETS[p].LGM_AIM_PURSUIT_TURN_BLEND == false)
end
check("pool_render C_NAMES has the blend knobs",
      listed.LGM_AIM_PURSUIT_TURN_BLEND and listed.LGM_AIM_PURSUIT_TURN_BRADS
      and listed.LGM_AIM_PURSUIT_TURN_WEIGHT)
do
  -- Heading from the tank object's frame (0-15, +16 on a boat, 255 dead).
  check("heading: frame 4 = 64 brads", K.tank_heading_brads({ dir = 4 }) == 64)
  check("heading: obj.direction read", K.tank_heading_brads({ obj = { direction = 8 } }) == 128)
  check("heading: boat frame 20 = 64 brads", K.tank_heading_brads({ dir = 20 }) == 64)
  check("heading: 255 = nil", K.tank_heading_brads({ dir = 255 }) == nil)
  check("wrap: 0 - 240 = +16", K.wrap_brads(0 - 240) == 16)
  check("wrap: 240 - 0 = -16", K.wrap_brads(240 - 0) == -16)
end
do
  C.LGM_AIM_PURSUIT_TURN_BLEND = true
  local lgm = { near_tank_idnum = 2 }
  local h = {}
  local function seen(t, frame)
    K.note_owner_pos(h, lgm, { { id = 2, wx = 1000, wy = 2000, vx = 4, vy = 0, dir = frame } }, t)
  end
  for t = 1, 10 do seen(t, 4) end
  check("straight: turn rate 0", h.owner_turn_rate == 0, h.owner_turn_rate)
  seen(11, 5)
  check("one frame step in 8 ticks: 16/8 = 2 brads/tick", near(h.owner_turn_rate, 2), h.owner_turn_rate)
  for t = 12, 19 do seen(t, 5) end
  check("8 ticks after the step: the window has passed, 0", h.owner_turn_rate == 0, h.owner_turn_rate)
  -- Wrap: frame 15 -> 0 -> 1 is two steps of 16, not 240.
  h = {}
  local h2 = h
  seen(1, 15); seen(2, 0); seen(3, 1)
  check("wrap 15 -> 0 -> 1: 32 / 2 = 16 brads/tick", near(h2.owner_turn_rate, 16), h2.owner_turn_rate)
  -- A gap in sighting starts over.
  K.note_owner_pos(h2, lgm, {}, 4)
  check("not seen: rate 0, history cleared", h2.owner_turn_rate == 0 and h2.owner_turn_hist == nil)
  seen(6, 3)
  check("seen again after a gap: rate 0", h2.owner_turn_rate == 0, h2.owner_turn_rate)
  -- Knob off: no turn fields written.
  C.LGM_AIM_PURSUIT_TURN_BLEND = false
  local h3 = {}
  K.note_owner_pos(h3, lgm, { { id = 2, wx = 1, wy = 1, dir = 3 } }, 1)
  check("off: no turn fields", h3.owner_turn_hist == nil and h3.owner_turn_rate == nil)
end
do
  -- predict_aim: a turning tank blends the pursuit and straight-line points.
  local function aim(blend, rate, locked)
    C.LGM_AIM_PURSUIT_TURN_BLEND = blend
    local lgm, h = returning(10 * 256, 0, 0, 12)
    h.owner_turn_rate = rate
    if locked then h.dest_locked, h.dest_wx, h.dest_wy = true, MX + 100 * 256, MY end
    local ax, ay, sl, ft, _, tier = K.predict_aim(GUN_X, GUN_Y, lgm, h)
    return ax, ay, sl, ft, tier, h, lgm
  end
  local px, py, _, _, ptier, ph = aim(false, 4)
  check("blend off: pure pursuit point", ptier == "return_pursuit"
        and near(px, ph.pursuit.ex) and near(py, ph.pursuit.ey) and ph.pursuit.blend_w == nil)
  local nx, ny, _, _, _, nh = aim(true, 2)   -- at the limit, not above
  check("blend on, rate = limit: not turning, pursuit point",
        near(nx, px) and near(ny, py) and nh.pursuit.turning == false)
  local bx, by, bsl, bft, btier, bh, blgm = aim(true, 4)
  local ps = bh.pursuit
  check("blend on, turning: tier stays return_pursuit", btier == "return_pursuit", btier)
  check("turning flag + weight on ps", ps.turning == true and ps.blend_w == 0.5
        and ps.straight_tier == "linear")
  check("aim = 0.5 pursuit + 0.5 straight",
        near(bx, 0.5 * ps.ex + 0.5 * ps.sx) and near(by, 0.5 * ps.ey + 0.5 * ps.sy),
        string.format("%.1f,%.1f", bx, by))
  -- The straight point = what predict_aim gives with pursuit off.
  C.LGM_AIM_RETURN_PURSUIT = false
  local lx, ly = aim(false, 4)
  C.LGM_AIM_RETURN_PURSUIT = true
  check("straight point = the aim with pursuit off", near(ps.sx, lx) and near(ps.sy, ly))
  check("blend: aim between the two (y)", by > math.min(ps.ey, ps.sy) - 1e-6
        and by < math.max(ps.ey, ps.sy) + 1e-6 and not near(ps.ey, ps.sy))
  check("flight = flight_ticks(sight)", bft == K.flight_ticks(bsl))
  -- Weight 1 = pursuit, weight 0 = straight.
  C.LGM_AIM_PURSUIT_TURN_WEIGHT = 1
  local w1x, w1y = aim(true, 4)
  check("weight 1: pursuit point", near(w1x, px) and near(w1y, py))
  C.LGM_AIM_PURSUIT_TURN_WEIGHT = 0
  local w0x, w0y = aim(true, 4)
  check("weight 0: straight point", near(w0x, lx) and near(w0y, ly))
  C.LGM_AIM_PURSUIT_TURN_WEIGHT = 0.5
  -- dest_lock: the straight point is the dest_lock tier's.
  local _, _, _, _, _, dh = aim(true, 4, true)
  C.LGM_AIM_RETURN_PURSUIT = false
  local slx, sly, _, _, stier = aim(false, 4, true)
  C.LGM_AIM_RETURN_PURSUIT = true
  check("dest_lock: straight tier dest_lock", dh.pursuit.straight_tier == "dest_lock"
        and stier == "dest_lock" and near(dh.pursuit.sx, slx) and near(dh.pursuit.sy, sly))
  -- lead_for_T blends the same way for a forced T.
  local T9 = K.flight_ticks(9)
  local x9, y9, en9 = K.lead_for_T(blgm, bh, "return_pursuit", T9)
  local rx, ry = K.return_pursuit_at(MX, MY, ps, T9)
  local sx, sy = K.lead_for_T(blgm, bh, "linear", T9)
  check("lead_for_T: blended for T", near(x9, 0.5 * rx + 0.5 * sx) and near(y9, 0.5 * ry + 0.5 * sy))
  check("lead_for_T: enters flag still from the pursuit sim", en9 == false)
  C.LGM_AIM_PURSUIT_TURN_BLEND = false
end
restore()

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
