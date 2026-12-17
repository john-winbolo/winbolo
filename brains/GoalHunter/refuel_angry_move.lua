-- refuel_angry_move.lua -- C.REFUEL_ANGRY_PILL_MOVE (2026-12-11, Andrew).
--
-- The tank refuels on a pad under base-shield cover (the sustain loop,
-- builder.lua base_shield_sustain): the builder repairs the wall between
-- pill landings, 1 tree a repair. An angry pill (interval under the calm
-- one) lands more often, so the repairs burn trees fast. Andrew: when the
-- shielding pill is angry, look for a safer base; leave only when one
-- exists, else stay and keep repairing, as before.
--
-- Angry: the shield pill's interval (base_shield_v2 M.interval: measured
-- from its last two fires, else the anger model) is under the calm one,
-- x.pill_attack_ticks (100). Speed halves on a hit, +1 per 32 gt.
--
-- A safer base, the REFUEL_CARRY_SAFE_BASE reach rules (goals.lua
-- refuel_carry_choose), with the same numbers:
--   A. builder out: within BUILDER_POOL_LEASH (U.leash_dist) of his job
--      spot (goals.refuel_carry_job_spot);
--   B. builder in (or dead): within REFUEL_CARRY_SAFE_MAX_EXTRA straight-
--      line tiles (U.edist) of the tank.
-- and it must be ours (friendly), not blocked, padsafe (no pill reaches the
-- pad, goals.refuel_pad_safe), with stock for us (U.refuel_base_verdict),
-- claimed by no ally (an ally's refuel_at_base broadcast on it, the pool-1
-- ally claim data) and with a finite tank path. The cheapest path wins.
--
-- Leaving: the builder gets back in first (no new shield sends while he is
-- out); then the pad is blocked for refuel and the refuel pick is pinned to
-- the safer base (M.pin, read by both goals.lua refuel paths) for the trip
-- plus BSV2_LEAVE_HOLD_GT. The shield loop sends no more work on that pad.
local C   = require("constants")
local U   = require("util")
local bit = require("bit")
local cpf = require("cpathfinder")
local ally_state = require("ally_state")
local print2 = require("print2")

local M = {}

-- true, I, calm when the shield pill of S is angry now.
function M.angry(state, S, x, now)
  local I = require("base_shield_v2").interval(state, S, x, now)
  local calm = (x and x.pill_attack_ticks) or 100
  return I < calm, I, calm
end

-- The ally player number that claims base (id, b) for refuel now, or nil.
-- The pool-1 ally claim data (goals.lua refuel scoring): an ally, not dead
-- since its last slate, broadcasting refuel_at_base on this base.
function M.ally_claim(state, info, id, b, now)
  for pn, slot in ally_state.iter_active(now, 1750) do
    if pn ~= info.player_number
       and not (state.tank_dead_at and state.tank_dead_at[pn]
                and state.tank_dead_at[pn] > (slot.last_tick or 0)) then
      local h = slot.info
      if h and h.goal == "refuel_at_base" then
        local aid = tonumber(h.target)
        if aid and id ~= nil then
          if aid == id then return pn end
        else
          local amx, amy = tonumber(h.mx), tonumber(h.my)
          if amx == b.mx and amy == b.my then return pn end
        end
      end
    end
  end
  return nil
end

-- The safer base for the tank on pad (S.bmx, S.bmy). Returns entry
-- { id, b, travel, dist } or nil, then the why (no_safe_base, ally_claimed,
-- low_stock) and a count chip. tank_reach: use rule B even while the
-- builder is out (the STAY log only; the decision always uses the rule of
-- the builder's state).
function M.find(state, world, info, S, now, tank_reach)
  local G = require("goals")
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local extra = C.REFUEL_CARRY_SAFE_MAX_EXTRA or 15
  local leash = C.BUILDER_POOL_LEASH or 8
  local jx, jy
  if not tank_reach then jx, jy = G.refuel_carry_job_spot(state, info) end
  local need_a = (info.armour or 0) < (state.armour_target or 0)
  local need_s = (info.shells or 0) < (state.shell_target or 0)
  local n = { padhit = 0, far = 0, blocked = 0, low = 0, ally = 0, nopath = 0 }
  local best
  for id, b in pairs(world.bases or {}) do
    if b.owner == "friendly" and not (b.mx == S.bmx and b.my == S.bmy) then
      local d = U.edist(tmx, tmy, b.mx, b.my)
      local reach
      if jx then reach = U.leash_dist(jx, jy, b.mx, b.my) <= leash
      else reach = d <= extra end
      if not reach then
        n.far = n.far + 1
      elseif G.refuel_pad_blocked(state, b.mx, b.my) then
        n.blocked = n.blocked + 1
      elseif not G.refuel_pad_safe(world, b.mx, b.my) then
        n.padhit = n.padhit + 1
      elseif b.obs_tick and U.refuel_base_verdict(b, need_a, need_s, now) ~= nil then
        n.low = n.low + 1
      elseif M.ally_claim(state, info, id, b, now) then
        n.ally = n.ally + 1
      else
        local t = cpf.smart_cost(cpf.KIND_NORMAL, tmx, tmy, b.mx, b.my, info.inboat and 1 or 0,
                                 info.shells or 32, info.trees or 0, info.mines or 0, info.armour or 40)
        if type(t) ~= "number" or t >= 1e29 then
          n.nopath = n.nopath + 1
        elseif not best or t < best.travel or (t == best.travel and tostring(id) < tostring(best.id)) then
          best = { id = id, b = b, travel = t, dist = d }
        end
      end
    end
  end
  local chip = string.format(" n{padhit=%d far=%d blocked=%d low=%d ally=%d nopath=%d}%s",
    n.padhit, n.far, n.blocked, n.low, n.ally, n.nopath,
    jx and string.format(" job=(%d,%d)", jx, jy) or "")
  if best then return best, nil, chip end
  local why = (n.ally > 0 and "ally_claimed") or (n.low > 0 and "low_stock") or "no_safe_base"
  return nil, why, chip
end

-- true once per change of key (the log-on-change gate).
local function changed(S, key)
  if S.angry_log == key then return false end
  S.angry_log = key
  return true
end
-- The STAY log key: the outcome and the set of our other bases. The why
-- is left out on purpose: find uses one reach rule while the builder is out
-- (leash of his job spot) and another while he is in (straight line from
-- the tank), so for one unchanged situation the why flipped between
-- ally_claimed and no_safe_base on each builder trip (ex10_ally_on: 21
-- STAY lines in one game). The decision rule is unchanged; only the log.
local function stay_key(world, S)
  local ids = {}
  for id, b in pairs(world.bases or {}) do
    if b.owner == "friendly" and not (b.mx == S.bmx and b.my == S.bmy) then
      ids[#ids + 1] = tostring(id)
    end
  end
  table.sort(ids)
  return "stay|" .. table.concat(ids, ",")
end
local function head(now, S, I, calm)
  return string.format("t=%d pad=(%d,%d) pill=(%d,%d) iv=%d<%d",
    now, S.bmx, S.bmy, S.pill.mx, S.pill.my, I, calm)
end

-- Per tick from the sustain loop (builder.lua base_shield_sustain). S =
-- state._bss. Returns true when the loop must hold (no new builder sends)
-- this tick: waiting for the builder before leaving, or left.
function M.step(state, world, info, S, now, x)
  if not C.REFUEL_ANGRY_PILL_MOVE or not S or not S.pill or not info.tankx then return false end
  if S.angry_left then
    if now < S.angry_left then return true end
    S.angry_left = nil   -- the block ran out and we are still here: shield again
  end
  local angry, I, calm = M.angry(state, S, x, now)
  if not angry then
    S.angry_ck, S.angry_pick, S.angry_why, S.angry_log, S.angry_lwhy = nil, nil, nil, nil, nil
    if C.PAD_LEAVE_SURVIVE_TURN then require("base_shield_v2").leave_hold_reset(state, "angry_move") end
    return false
  end
  -- Re-check on each pill fire and each builder status change: anger and
  -- the reach rule change only then (and an ally claim moves slowly).
  local v = S.v2 or {}
  local ck = tostring(v.f1) .. "|" .. tostring(info.man_status)
  if ck ~= S.angry_ck then
    S.angry_ck = ck
    S.angry_pick, S.angry_why, S.angry_chip = M.find(state, world, info, S, now)
    -- The STAY log names one reason for both reach rules: while the builder
    -- is out (rule A) the rule B why is found too, and the more specific
    -- of the two is logged (ally_claimed, then low_stock, then
    -- no_safe_base, the order find uses). Log only; debug builds only.
    S.angry_lwhy = S.angry_why
    -- One-line debug condition: lua_strip drops a BRAIN_DEBUG_MODE `if`
    -- line by line, so a condition split over two lines broke opt/.
    -- BRAIN_DEBUG_NO_FEEDBACK: no such find (its A* fallback is charged work).
    if BRAIN_DEBUG_MODE and not C.BRAIN_DEBUG_NO_FEEDBACK and not S.angry_pick and require("goals").refuel_carry_job_spot(state, info) then
      local _, wb = M.find(state, world, info, S, now, true)
      local rank = { ally_claimed = 3, low_stock = 2, no_safe_base = 1 }
      if wb and (rank[wb] or 0) > (rank[S.angry_why] or 0) then S.angry_lwhy = wb .. "(tank_reach)" end
    end
  end
  local e = S.angry_pick
  if not e then
    if BRAIN_DEBUG_MODE and changed(S, stay_key(world, S)) then
      print2(string.format("REFUEL_ANGRY_STAY %s why=%s%s", head(now, S, I, calm),
        tostring(S.angry_lwhy or S.angry_why), S.angry_chip or ""))
    end
    return false
  end
  -- C.PAD_LEAVE_SURVIVE_TURN: stay on the pad (the sustain loop keeps
  -- refuelling and repairing) while the hits of the exit toward the safer
  -- base take more than the armour and staying still gains armour.
  if C.PAD_LEAVE_SURVIVE_TURN then
    local BSV2 = require("base_shield_v2")
    if BSV2.leave_hold(state, info, S, BSV2.base_armour(info), now, x, "angry_move", "angry", e.b) then
      return false
    end
  end
  if info.man_status == C.LGM_MOVING then
    if changed(S, e.id) and BRAIN_DEBUG_MODE then
      print2(string.format("REFUEL_ANGRY_MOVE %s -> base#%s @(%d,%d) dist=%.1f wait=builder_out%s",
        head(now, S, I, calm), tostring(e.id), e.b.mx, e.b.my, e.dist, S.angry_chip or ""))
    end
    return true
  end
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local trip = cpf.estimate_tank_travel_ticks(tmx, tmy, e.b.mx, e.b.my, info.inboat and 1 or 0)
  if type(trip) ~= "number" or trip < 0 then trip = 0 end
  local until_t = now + trip + C.BSV2_LEAVE_HOLD_GT
  U.set_blocked(state, U.mkey(S.bmx, S.bmy), until_t, "refuel_angry_move")
  -- C.BSV2_LEAVE_DROP_GOAL: drop the committed refuel goal on this pad on
  -- the next think (init.lua), as the shield leave does. Without it the tank
  -- sat on the pad ~100 thinks until a refuel pass marked the pad blocked
  -- (ex10_safe_on, 2026-12-11: move t=569, REFUEL_GOAL_REJECT t=672).
  if C.BSV2_LEAVE_DROP_GOAL then
    state._bsv2_leave = { mx = S.bmx, my = S.bmy, t = now, why = "angry_move" }
  end
  state._refuel_angry = { id = e.id, mx = e.b.mx, my = e.b.my, until_t = until_t }
  S.angry_left = until_t
  S.angry_log = nil
  print2(string.format("REFUEL_ANGRY_MOVE %s -> base#%s @(%d,%d) dist=%.1f travel=%.1f trees=%d until=%d leave%s",
    head(now, S, I, calm), tostring(e.id), e.b.mx, e.b.my, e.dist, e.travel, info.trees or 0, until_t,
    S.angry_chip or ""))
  return true
end

-- true while the move trip runs (the pin is live): the builder stays in the
-- tank. builder.lua M._decide_inner asks this; logs once per move.
-- ex10_safe_on (2026-12-11): after the move a terrain-repair job sent the
-- builder to the rubble of the shield wall, next to the angry pill; the tank
-- slowed for him in the pill's range and died.
function M.hold_builder(state, now, tmx, tmy)
  if M.pin(state, now, tmx, tmy) == nil then return false end
  local ra = state._refuel_angry
  if BRAIN_DEBUG_MODE and not ra.hold_logged then
    ra.hold_logged = true
    print2(string.format("REFUEL_ANGRY_HOLD_BUILDER t=%d -> base#%s @(%d,%d) until=%d",
      now, tostring(ra.id), ra.mx, ra.my, ra.until_t))
  end
  return true
end

-- The base id the refuel pick is pinned to, or nil. Ends on arrival (the
-- tank on that base) or at until_t.
function M.pin(state, now, tmx, tmy)
  local p = state and state._refuel_angry
  if not p then return nil end
  if now >= p.until_t or (tmx == p.mx and tmy == p.my) then
    state._refuel_angry = nil
    return nil
  end
  return p.id
end

return M
