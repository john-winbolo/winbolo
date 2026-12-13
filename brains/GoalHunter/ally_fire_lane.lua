-- =========================================================================
-- ally_fire_lane.lua -- C.BUILD_OFF_ALLY_FIRE_LINE (Andrew, 2026-12-12)
--
-- Test game with Elvis: he did a double take from one standoff, with his own
-- blocker pill beside him. Our bot put a pill right on his lane: in the path
-- of his shots to the pill and of the pill's shells back at him. That blocks
-- his take, and the builder walks into the pill's fire on that lane.
--
-- The rule: while a HUMAN team-mate attacks a hostile pill, no build of ours
-- (pill, wall, road, trees, boat, mine, repair) goes on his fire lanes.
--
-- Detection, from this bot's own view only (no-cheat rule):
--   * a shell in info.objects whose owner (ob.owner, the firing player) is a
--     human team-mate (an ally that is not a bot and not us; the test seam
--     C.HUMAN_DECOY_TEST_HUMANS seats count as human) and that flies at a
--     hostile pill: within ORDER_HUMAN_SHOT_NEAR_TILES of the pill centre,
--     or its line (exact angle, ahead of it, within its flight left) passes
--     within ORDER_HUMAN_SHOT_LINE_TILES of the centre. The same test as
--     orders.note_human_shooting, but for any hostile pill, not only the
--     pill of our own attack goal;
--   * that human "attacks" while such a shell was seen within the last
--     ORDER_HUMAN_SHOOTING_WINDOW_TICKS and his tank is in view now.
-- Pill armour is not read (our own hits would be credited to him).
--
-- Lanes of an attacking human: EVERY hostile live pill his shell can reach
-- from where his tank stands now, not only the one he shoots. A double take
-- turns to the second pill next, so its lane is kept clear before he fires
-- on it. Per pill, the lane is the union of
--   * his shot: the engine shell walk from his tank centre at the aim angle
--     to the pill centre (shadow.shell_points, tank fire length
--     GUNSIGHT_MAX / 2), every square up to the pill square; a pill the walk
--     does not reach gives no lane;
--   * the pill's shot back: the walk from the pill centre at utilCalcAngle
--     to his tank (pill fire length), every square up to his tank square.
-- The pill's square and his tank's square are not lane squares.
--
-- Human only (Andrew: "a human ally"). Bot team-mates plan their own takes
-- (pt2 lane rules) and the bench games have no humans, so a bot-only game
-- does not change.
--
-- Where it applies (each with the exemption of a player's own place order,
-- goal pill_place, as for the enemy keep-out):
--   * the placement scan (goals.lua score_cell, place fallback): a lane
--     square is not a candidate;
--   * every builder send (builder.lua send_refused): a target on a lane is
--     refused (why ally_fire_lane);
--   * the builder pool: a row whose target is on a lane is rejected and the
--     next row is asked;
--   * the background support place (builder.alarm_support_bg): hold.
--
-- Log: ALLY_FIRE_LANE t= ally=pN at=(x,y) pills=#a,#b squares=N  (on change)
--      ALLY_FIRE_LANE_REJECT t= site= at=(x,y) lane=pN>#id  (once per site
--      and square while it holds)
-- Knob off: M.update does nothing and every query answers nil.
-- No C port: the C brain files have no placement scan or builder code.
-- =========================================================================
local bit    = require("bitcompat")
local C      = require("constants")
local U      = require("util")
local SH     = require("shadow")
local print2 = require("print2")

local M = {}


-- Human team-mates as a bit mask (allies & ~bots, our own bit cleared), plus
-- the test seam seats that are allies.
local function human_mask(info)
  local allies = info.allies or 0
  local me = info.player_number
  if me then allies = bit.band(allies, bit.bnot(bit.lshift(1, me))) end
  local bots = bit.band(info.player_bots or 0, bit.bnot(C.HUMAN_DECOY_TEST_HUMANS or 0))
  return bit.band(allies, bit.bnot(bots))
end
M._human_mask = human_mask

local function hostile_live(p)
  return p and p.mx and not p.in_tank and not p.carrier and not p._synth_carry
         and p.owner ~= "friendly" and p.owner ~= "allied"
         and (p.health or 0) > 0
end

-- Is shell s flying at the pill centre (pwx, pwy)? The note_human_shooting
-- test.
local function shell_at_pill(s, pwx, pwy, near_w, line_w, reach_w)
  local sx, sy = s.x or 0, s.y or 0
  local dx, dy = pwx - sx, pwy - sy
  if dx * dx + dy * dy <= near_w * near_w then return true end
  local vx, vy = U.bsin_f(s.angle or 0), -U.bcos_f(s.angle or 0)
  local fwd  = dx * vx + dy * vy
  local side = math.abs(dx * vy - dy * vx)
  local left = ((s.life or 0) > 0) and (s.life * (C.SHELL_SPEED or 32)) or reach_w
  return fwd > 0 and fwd <= left + line_w and side <= line_w
end

-- Add the squares of a shell walk from (ox, oy) at angle a to set, up to
-- (not including) square stop_sq. Returns true when the walk reached it.
local PTS = {}
local function walk(set, label, ox, oy, a, len, stop_sq, skip_sq)
  local pts, n = SH.shell_points(ox, oy, a, len, PTS)
  for i = 1, n do
    local mx, my = bit.rshift(pts[2 * i - 1], 8), bit.rshift(pts[2 * i], 8)
    local sq = my * 256 + mx
    if sq == stop_sq then return true end
    if sq ~= skip_sq and not set[sq] then set[sq] = label end
  end
  return false
end

-- The lanes of a human tank at world (tx, ty) into set; returns the pill ids.
local function lanes_of(world, pn, tx, ty, set)
  local ids = {}
  for id in pairs(world.pills or {}) do ids[#ids + 1] = id end
  table.sort(ids, function(a, b) return tostring(a) < tostring(b) end)
  local tank_len = (C.GUNSIGHT_MAX or 13.875) / 2.0
  local tsq = bit.rshift(ty, 8) * 256 + bit.rshift(tx, 8)
  local got = {}
  for _, id in ipairs(ids) do
    local p = world.pills[id]
    if hostile_live(p) then
      local pcx, pcy = p.mx * 256 + 128, p.my * 256 + 128
      local psq = p.my * 256 + p.mx
      local tmp = {}
      local label = string.format("p%d>#%s", pn, tostring(id))
      if walk(tmp, label, tx, ty, SH.tank_angle(tx, ty, pcx, pcy), tank_len, psq, tsq) then
        walk(tmp, label, pcx, pcy, SH.calc_angle(pcx, pcy, tx, ty), SH.PILL_FIRE_LEN, tsq, psq)
        for sq, l in pairs(tmp) do
          if sq ~= psq and sq ~= tsq and not set[sq] then set[sq] = l end
        end
        got[#got + 1] = id
      end
    end
  end
  return got
end

-- Once per think (init.lua): note the humans' shots and rebuild the lanes.
function M.update(state, world, info, now)
  if not C.BUILD_OFF_ALLY_FIRE_LINE then state._afl = nil; return end
  if not (info and world) then return end
  local mask = human_mask(info)
  local r = state._afl
  if not r then r = { by = {}, set = {}, key = nil, rej = {} }; state._afl = r end
  r.t = now
  if mask == 0 then
    if next(r.set) then r.set = {}; r.key = nil end
    return
  end
  local OS, OT = _G.OBJECT_SHOT, _G.OBJECT_TANK
  local near_w = (C.ORDER_HUMAN_SHOT_NEAR_TILES or 1.5) * 256.0
  local line_w = (C.ORDER_HUMAN_SHOT_LINE_TILES or 1.0) * 256.0
  local reach_w = ((C.GUNSIGHT_MAX or 13.875) / 2.0) * 256.0
  local tanks = {}
  for _, ob in ipairs(info.objects or {}) do
    local pn = ob.type == OS and ob.owner or nil
    if pn and pn >= 0 and pn < 32 and bit.band(mask, bit.lshift(1, pn)) ~= 0 then
      for _, p in pairs(world.pills or {}) do
        if hostile_live(p) and shell_at_pill(ob, p.mx * 256 + 128, p.my * 256 + 128,
                                             near_w, line_w, reach_w) then
          r.by[pn] = now
          break
        end
      end
    elseif ob.type == OT and ob.idnum and ob.x and ob.y then
      tanks[ob.idnum] = ob
    end
  end
  local win = C.ORDER_HUMAN_SHOOTING_WINDOW_TICKS or 150
  local set, parts, pns = {}, {}, {}
  for pn in pairs(r.by) do pns[#pns + 1] = pn end
  table.sort(pns)
  for _, pn in ipairs(pns) do
    local tk = tanks[pn]
    if now - r.by[pn] > win then
      r.by[pn] = nil
    elseif tk and bit.band(mask, bit.lshift(1, pn)) ~= 0 then
      local got = lanes_of(world, pn, tk.x, tk.y, set)
      if #got > 0 then
        local ids = {}
        for i, id in ipairs(got) do ids[i] = "#" .. tostring(id) end
        parts[#parts + 1] = string.format("p%d@(%d,%d):%s", pn,
          bit.rshift(tk.x, 8), bit.rshift(tk.y, 8), table.concat(ids, ","))
      end
    end
  end
  r.set = set
  local key = table.concat(parts, " ")
  if key ~= r.key then
    local n = 0
    for _ in pairs(set) do n = n + 1 end
    print2(string.format("ALLY_FIRE_LANE t=%d %s squares=%d", now,
      key ~= "" and key or "none", n))
    r.key = key
    r.rej = {}
  end
end

-- A player's own place order is exempt (as for the enemy keep-out).
function M.exempt(state)
  local g = state and state.goal
  return g ~= nil and g.kind == "pill_place"
end

-- The lane set for the placement scan ({[sq] = label}), or nil for none.
function M.ctx(state)
  if not C.BUILD_OFF_ALLY_FIRE_LINE or M.exempt(state) then return nil end
  local r = state and state._afl
  if not (r and next(r.set)) then return nil end
  return r.set
end

-- The lane label when (mx, my) is on a lane and the rule applies, else nil.
-- site (optional) logs one ALLY_FIRE_LANE_REJECT line per site and square.
function M.on_lane(state, mx, my, site)
  local set = M.ctx(state)
  if not set or not mx or not my then return nil end
  local l = set[my * 256 + mx]
  if l and site then
    local r = state._afl
    local k = site .. ":" .. (my * 256 + mx)
    if not r.rej[k] then
      r.rej[k] = true
      print2(string.format("ALLY_FIRE_LANE_REJECT t=%d site=%s at=(%d,%d) lane=%s",
        state.tick or 0, site, mx, my, l))
    end
  end
  return l
end

return M
