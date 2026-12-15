-- =========================================================================
-- refuel_fire_fallback.lua -- C.REFUEL_FIRE_FALLBACK (Andrew, 2026-12-11)
--
-- Two refuel cases from the games studied on 2026-12-11:
--   (a) the tank sat on a refuel pad while a pill shot it, and the refuel
--       had no way to give up the pad;
--   (b) the refuel drove through pill fire on the way to the base.
--
-- ON THE PAD (the refuel_at_base goal square). Checked only on an event:
--   * a pill hit: we lost armour this tick and perception names an angry
--     pill in range as the fire source (perc.fire_source_mx/my), or (with
--     C.REFUEL_FIRE_PAD_TIE) a live hostile/neutral pill reaches the pad, or
--   * arrival: the first tick on the pad, when a live hostile/neutral pill
--     reaches the pad (the goals.lua refuel_pad_pill_reach test).
-- The base shield (builder.lua base_shield_pick, base_shield_v2) already
-- runs for refuel pads. When it can shield the pad, the refuel WAITS: the
-- goal holds against timer replans (init.lua refuel_hold) while the builder
-- builds. The refuel is ABORTED (the pad is blocked, the goal cleared so
-- the pool picks again) only when no shield is possible:
--   builder_dead  info.man_status == LGM_DEAD and a wall is still needed
--   no_wood       fewer trees than BASE_SHIELD_BUILD_COST per planned wall
--                 and no forest the builder may harvest (builder.bss_forests)
--   no_wall_spot  a pill hit us and base_shield_pick has no wall to build
--                 and no standing wall to keep
-- An arrival with no plan is left alone: base_shield_pick also gives no
-- plan when no shell reaches the pad, so only a real hit decides that.
--
-- ON THE WAY. Checked on a pill hit (once per pill per goal) and when the
-- goal's base changes (once; again on later ticks only while the Dijkstra
-- slate has no route to the base yet). The route is the slate trace
-- (haul_avoid.route); a pill "covers" a route square with the haul_avoid
-- fire test (PILL_FIRE_RANGE, clear shell line). When the route ahead is
-- covered, the other friendly/neutral bases that are not blocked are
-- scored the same way; if one has fewer covering pills, this base is
-- blocked and the goal cleared, so the refuel picks again. No such base:
-- keep the route (the slate already prices pill danger).
--
-- Block length: 200 ticks, the block the other refuel give-ups use
-- (refuel_base_depleted, refuel_ally_camping, refuel_base_useless).
-- Logs (BRAIN_DEBUG_MODE): REFUEL_FIRE_SHIELD_WAIT, REFUEL_FIRE_ABORT,
-- REFUEL_FIRE_REROUTE, REFUEL_FIRE_KEEP.
-- Own module: init.lua think() is at its upvalue cap; reached through
-- goals.RFF.
-- =========================================================================
local C      = require("constants")
local U      = require("util")
local print2 = require("print2")

local M = {}

M.BLOCK_TICKS = 200

-- Block on an unusable-pad abort: REFUEL_UNUSABLE_BLOCK_TICKS with
-- REFUEL_REJECT_UNSHIELDABLE on, else the old BLOCK_TICKS.
function M.abort_block_ticks()
  if C.REFUEL_REJECT_UNSHIELDABLE then return C.REFUEL_UNUSABLE_BLOCK_TICKS end
  return M.BLOCK_TICKS
end

-- Lazy requires: builder, attack and haul_avoid load after goals.lua.
local function B()  return require("builder") end
local function HA() return require("haul_avoid") end

-- The pill that hit us this tick, as a perc.pill_threats row, or nil.
function M.pill_hit(state)
  if not state.took_damage_this_tick then return nil end
  local perc = state.perc
  local fx, fy = perc and perc.fire_source_mx, perc and perc.fire_source_my
  if not fx then return nil end
  for _, pt in ipairs(perc.pill_threats or {}) do
    if pt.pill.mx == fx and pt.pill.my == fy then return pt end
  end
  return nil
end

-- C.REFUEL_FIRE_PAD_TIE: the pill that hit us on the pad when perception
-- names no fire source. perc.fire_source_mx/my is set only for a pill with
-- anger over 0.3, and the anger model rises only when that pill itself takes
-- damage, so a calm pill that nobody has shot can hit the tank on the pad
-- again and again with no hit tied to it (the tank sat until it died). A
-- hostile or neutral pill that reaches the pad (M.pad_reach, the same test
-- as the arrival check) fires on any tank there, so the hit is tied to it
-- (the nearest one when more than one reaches). Only what the player sees:
-- the pills in world.pills. Returns a pill_threats-like row, or nil.
function M.pad_hit(state, world, tmx, tmy)
  if not C.REFUEL_FIRE_PAD_TIE or not state.took_damage_this_tick then return nil end
  local reach, id, d = M.pad_reach(world, tmx, tmy)
  if not reach then return nil end
  local p = world.pills[id]
  for _, pt in ipairs(state.perc and state.perc.pill_threats or {}) do
    if pt.pill.mx == p.mx and pt.pill.my == p.my then return pt end
  end
  return { pill = p, id = id, dist = d, anger = p.anger or 0 }
end

-- Does a live hostile/neutral pill reach the pad? The goals.lua
-- refuel_pad_pill_reach test (PILL_FIRE_RANGE + REFUEL_PAD_TANK_OFFSET,
-- ties to the lower id), with the C.REFUEL_PAD_PARK safe park point taken
-- as "no reach", as the refuel scoring does. Returns reach, id, dist.
function M.pad_reach(world, mx, my)
  local thresh = (C.PILL_FIRE_RANGE or 8) + (C.REFUEL_PAD_TANK_OFFSET or 0.7071)
  local best_id, best_d = nil, math.huge
  for id, p in pairs(world and world.pills or {}) do
    if (p.owner == "hostile" or p.owner == "neutral")
       and (p.health or 0) > 0
       and not p.in_tank and not p.carrier and not p._synth_carry then
      local d = U.edist(p.mx, p.my, mx, my)
      if d < best_d or (d == best_d and best_id ~= nil and id < best_id) then
        best_d, best_id = d, id
      end
    end
  end
  if best_id == nil or best_d > thresh then return false, best_id, best_d end
  if C.REFUEL_PAD_PARK then
    local R = U.refuel_pad_park(world, mx, my)
    if R and R.cls == "partial" and R.safe then return false, best_id, best_d end
  end
  return true, best_id, best_d
end

-- Can the base shield cover this pad? Returns ok, why, detail.
--   ok true  = shield (or a standing wall, or a build in progress): wait
--   ok false = no shield possible: abort (why = builder_dead / no_wood /
--              no_wall_spot)
--   ok nil   = no plan and no hit: leave it to the next hit
function M.shield_verdict(state, world, info, tmx, tmy, hit)
  local dead = info.man_status == C.LGM_DEAD
  local b = state.builder
  if not dead and b and b.mode == "base_shield" then
    return true, "building", string.format("wall=(%s,%s)",
      tostring(b.wall_target and b.wall_target.mx), tostring(b.wall_target and b.wall_target.my))
  end
  local pill, pdist, wx, wy, walls, park, up = B().base_shield_pick(state, tmx, tmy, world)
  if not pill and not up then
    if not hit then return nil, "no_plan", "" end
    if dead then return false, "builder_dead", "" end
    return false, "no_wall_spot", ""
  end
  if not pill then
    -- The one-wall shield stands (C.BASE_SHIELD_SUSTAIN keeps it).
    local det = string.format("wall=(%d,%d) standing", up.mx, up.my)
    if dead and hit then return false, "builder_dead", det end
    return true, "wall_standing", det
  end
  if dead then return false, "builder_dead", string.format("pill=(%d,%d)", pill.mx, pill.my) end
  -- New walls to build: the list (V2 and close plans), else the one side
  -- square. Standing walls: the V2 plan lists every wall square of its
  -- cover in park.wsq, the new one included; the rest stand already. Only
  -- new walls cost trees here (a standing wall needs none to keep the plan).
  local nw = walls and #walls or 1
  local ns = 0
  if park and park.wsq then
    local new = {}
    for _, w in ipairs(walls or {}) do new[w.my * 256 + w.mx] = true end
    for _, w in ipairs(park.wsq) do
      if not new[w.my * 256 + w.mx] then ns = ns + 1 end
    end
  end
  local need = C.BASE_SHIELD_BUILD_COST * nw
  -- C.BSV2_WATER_WALL: a river wall square needs its road first.
  for _, w in ipairs(walls or {}) do
    if U.ttype(w.mx, w.my) == C.T_RIVER then need = need + C.ROAD_BUILD_TERRAIN[C.T_RIVER] end
  end
  local trees = info.trees or 0
  local det = string.format("pill=(%d,%d) dist=%.1f wall=(%s,%s) walls=%d new=%d standing=%d park=%s trees=%d need=%d",
    pill.mx, pill.my, pdist or 0, tostring(wx), tostring(wy), nw + ns, nw, ns,
    park and string.format("(%.2f,%.2f)", park.tx or 0, park.ty or 0) or "-", trees, need)
  if trees < need and #B().bss_forests(tmx, tmy) == 0 then
    return false, "no_wood", det .. " forests=0"
  end
  return true, "shield", det
end

-- Block the goal base and clear the goal so the pool picks again.
local function drop(state, g, now, src, reason, ticks)
  U.set_blocked(state, U.mkey(g.mx, g.my), now + (ticks or M.BLOCK_TICKS), src)
  require("attack").clear_attack_goal(state, reason)
  state._rff = nil
end

local function on_pad(state, world, info, now, R, g, tmx, tmy)
  local key = U.mkey(tmx, tmy)
  local arrive = R.pad_key ~= key
  R.pad_key = key
  local hit, tie = M.pill_hit(state), ""
  if not hit then
    hit = M.pad_hit(state, world, tmx, tmy)
    if hit then tie = "(pad)" end
  end
  local trig
  -- C.REFUEL_REJECT_UNSHIELDABLE: with the builder dead the refuel pick
  -- rejects a pad a pill can shoot, unless a standing wall blocks the
  -- shell line (goals.lua refuel_unshieldable). Arrival on a pad that
  -- rule lets through is left alone; only a real hit decides. A hit marks
  -- the pad (state._rexnb_hit) so the rule rejects it until the builder is
  -- back: the line test said it was safe, the hit says it is not.
  local rexnb = C.REFUEL_REJECT_UNSHIELDABLE and info.man_status == C.LGM_DEAD
  if hit then
    trig = "hit#" .. tostring(hit.id) .. tie
    if rexnb then
      state._rexnb_hit = state._rexnb_hit or {}
      state._rexnb_hit[key] = hit.id
    end
  elseif arrive then
    local reach, id, d = M.pad_reach(world, tmx, tmy)
    if not reach then return end
    if rexnb and not require("goals").refuel_unshieldable(state, world, info, tmx, tmy) then
      if BRAIN_DEBUG_MODE then
        print2(string.format("REFUEL_FIRE_NOBUILDER_OK t=%d base#%s pad=(%d,%d) reach#%s@%.1f -> a wall blocks every shell line, refuel",
          now, tostring(g.target_id), tmx, tmy, tostring(id), d))
      end
      return
    end
    trig = string.format("reach#%s@%.1f", tostring(id), d)
  else
    return
  end
  local ok, why, det = M.shield_verdict(state, world, info, tmx, tmy, hit ~= nil)
  if ok == false then
    -- Every shield_verdict false reason (builder_dead, no_wall_spot,
    -- no_wood) says the pad is unusable: with REFUEL_REJECT_UNSHIELDABLE
    -- block it REFUEL_UNUSABLE_BLOCK_TICKS (30 s, Andrew 2026-12-11).
    local ticks = M.abort_block_ticks()
    if BRAIN_DEBUG_MODE then
      print2(string.format("REFUEL_FIRE_ABORT t=%d base#%s pad=(%d,%d) trig=%s why=%s %s arm=%d -> block %d, replan",
        now, tostring(g.target_id), tmx, tmy, trig, why, det, info.armour or 0, ticks))
    end
    drop(state, g, now, "refuel_fire_abort", "refuel: pill fire on the pad, no shield (" .. why .. ")", ticks)
    return
  end
  if ok then R.wait = key end
  if BRAIN_DEBUG_MODE and R.wait_why ~= why then
    R.wait_why = why
    print2(string.format("REFUEL_FIRE_SHIELD_WAIT t=%d base#%s pad=(%d,%d) trig=%s why=%s %s arm=%d",
      now, tostring(g.target_id), tmx, tmy, trig, why, det, info.armour or 0))
  end
end

-- Covering pills of a route (flat x,y list): count and the first id.
local function covering(pills, r)
  local fires_on = HA().fires_on
  local fr = C.PILL_FIRE_RANGE or 8
  local fr2 = fr * fr
  local seen, n, first = {}, 0, nil
  for i = 1, #r, 2 do
    for j = 1, #pills do
      local p = pills[j]
      if not seen[p.id] and fires_on(p, r[i], r[i + 1], fr2) then
        seen[p.id] = true
        n = n + 1
        first = first or p.id
      end
    end
  end
  return n, first
end

-- C.REFUEL_SHIELDED_PRICE: the pill the refuel price swapped for a wall
-- trip at the goal base, or nil (knob off, no such base, or no price).
-- C.REFUEL_SINGLE_PILL_FREE (2026-12-14): the same for the one pill the
-- free price left out at the goal base (goals.refuel_single_pill_free).
function M.shield_priced_pill(state, world, info, g, tmx, tmy, now)
  if not C.REFUEL_SHIELDED_PRICE and not C.REFUEL_SINGLE_PILL_FREE then return nil end
  local obj = world.bases and g.target_id and world.bases[g.target_id]
  if not (obj and obj.mx == g.mx and obj.my == g.my) then
    obj = nil
    for _, b in pairs(world.bases or {}) do
      if b.mx == g.mx and b.my == g.my then obj = b; break end
    end
  end
  if not obj then return nil end
  local G = require("goals")
  -- Same order as the pool-1 price: the free price first, then the
  -- shielded price.
  local ok, r = G.refuel_single_pill_free(state, world, info, obj, tmx, tmy, now)
  if ok ~= true and C.REFUEL_SHIELDED_PRICE then
    ok, r = G.refuel_shield_price(state, world, info, obj, tmx, tmy, now)
  end
  if ok ~= true then return nil end
  if BRAIN_DEBUG_MODE then
    print2(string.format("REFUEL_FIRE_SHIELDPRICE t=%d base#%s @(%d,%d) pill=(%d,%d) -> not counted on the route%s",
      now, tostring(g.target_id), g.mx, g.my, r.pill.mx, r.pill.my, r.chip))
  end
  return r.pill
end

local function en_route(state, world, info, now, R, g, tmx, tmy)
  local hit = M.pill_hit(state)
  if hit and R.hit_seen[hit.id] then hit = nil end
  local route_check = R.route_done ~= true
  if not hit and not route_check then return end
  local H = HA()
  local r, how = H.route(tmx, tmy, g.mx, g.my)
  if not hit and how ~= "path" then return end   -- no slate route yet: next tick
  R.route_done = true
  if hit then R.hit_seen[hit.id] = true end
  local trig = hit and ("hit#" .. tostring(hit.id)) or "route"
  local pills = H.fire_pills(world)
  if #pills == 0 then return end
  -- C.REFUEL_SHIELDED_PRICE: the refuel price already paid for a wall
  -- against this base's one open-line pill (goals.refuel_shield_price),
  -- so that pill does not count against the route here. Same function as
  -- the price, so the price and this check never disagree.
  local sp_pill = M.shield_priced_pill(state, world, info, g, tmx, tmy, now)
  if sp_pill then
    local kept = {}
    for j = 1, #pills do
      local p = pills[j]
      if not (p.mx == sp_pill.mx and p.my == sp_pill.my) then kept[#kept + 1] = p end
    end
    pills = kept
  end
  local n, first = covering(pills, r)
  if n == 0 then return end
  local best_id, best_n = nil, n
  for id, b in pairs(world.bases or {}) do
    if (b.owner == "friendly" or b.owner == "neutral")
       and not (b.mx == g.mx and b.my == g.my) then
      local u = state.blocked and state.blocked[U.mkey(b.mx, b.my)]
      if not (u and now < u) then
        local rb, hb = H.route(tmx, tmy, b.mx, b.my)
        if hb == "path" then
          local nb = covering(pills, rb)
          -- Strictly fewer than this route (best_n starts at n); ties
          -- between bases go to the lower id.
          if nb < best_n or (nb == best_n and best_id ~= nil and id < best_id) then
            best_id, best_n = id, nb
          end
        end
      end
    end
  end
  if best_id == nil then
    if BRAIN_DEBUG_MODE then
      print2(string.format("REFUEL_FIRE_KEEP t=%d base#%s @(%d,%d) trig=%s pill#%s route_pills=%d -> keep route (no base with fewer pills on its route)",
        now, tostring(g.target_id), g.mx, g.my, trig, tostring(hit and hit.id or first), n))
    end
    return
  end
  if BRAIN_DEBUG_MODE then
    print2(string.format("REFUEL_FIRE_REROUTE t=%d base#%s @(%d,%d) trig=%s pill#%s route_pills=%d -> repick base (base#%s route_pills=%d), block %d",
      now, tostring(g.target_id), g.mx, g.my, trig, tostring(hit and hit.id or first), n,
      tostring(best_id), best_n, M.BLOCK_TICKS))
  end
  drop(state, g, now, "refuel_fire_route", "refuel: route under pill fire, repick base")
end

-- Every think (init.lua, after goals.HA.tick). Knob off: returns at once.
function M.tick(state, world, info, now)
  if not C.REFUEL_FIRE_FALLBACK then return end
  local g = state.goal
  if not g or g.kind ~= "refuel_at_base" or not g.mx or not g.my
     or not info.tankx or not info.tanky then
    state._rff = nil
    return
  end
  local gkey = U.mkey(g.mx, g.my)
  local R = state._rff
  if not R or R.gkey ~= gkey then
    R = { gkey = gkey, hit_seen = {} }
    state._rff = R
  end
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  if tmx == g.mx and tmy == g.my then
    return on_pad(state, world, info, now, R, g, tmx, tmy)
  end
  R.pad_key, R.wait, R.wait_why = nil, nil, nil
  return en_route(state, world, info, now, R, g, tmx, tmy)
end

-- init.lua refuel block: true while the refuel waits for the shield on
-- this pad (holds the goal against timer replans).
function M.holding(state, info)
  if not C.REFUEL_FIRE_FALLBACK then return false end
  local R = state._rff
  if not (R and R.wait and info.tankx and info.tanky) then return false end
  return R.wait == U.mkey(bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8))
end

return M
