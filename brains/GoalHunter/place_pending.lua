-- GoalHunter/place_pending.lua
-- C.PLACE_ALLY_PENDING_AS_PILL (Andrew, 2026-12-05, shakedown
-- 20261205_184430 oil): an ally's pending strategic pill counts as a live
-- friendly pill in our own strategic placement scan.
--
-- The bug: bot0 picked (126,114) at t=3800 and sent its builder at t=3839.
-- bot1 knew (PENDING_PILLS (126,114)ally_p0 at t=3841), but its placement
-- scan read only world.pills, so at t=3897 it picked (126,113), one tile
-- away, with the full "no pill here" credit (sc2 100, sc13 150, sc11 240).
-- Andrew: "the other bots need to operate like there's already a pill
-- there (for place_pill_strategic; panic build can do as it wants)".
--
-- What counts as an ally claim (this bot's own claims never count):
--   lgm   the ally's lgmd advert ends in "P": its builder is out on a pill
--         build/repair trip to that tile. A 10th char "D" (sent only with
--         this knob on) says the builder died on the way: no claim.
--   goal  the ally's builder is in its tank (lgmd "-" or none) and its
--         broadcast goal is place_pill_strategic with no substate and a
--         mx/my target. Only from an ally with a LOWER player number than
--         ours: two bots placing at once must not both move away from each
--         other's spot and swap back. The lower number keeps its spot, the
--         higher one plans around it. A sent builder (lgm) always counts.
-- Claims expire with the ally's slot (SQUAD_ALLY_MAX_AGE), and with the
-- advert itself (lgmd "-" when the builder is back; a new goal).
-- A claim on a tile that already holds a live pill or a base is dropped: the
-- real pill is counted, never both.
--
-- How: M.inject puts each claim into world.pills (negative id, owner
-- "friendly", full health, not in a tank, _pending = source) and into
-- world.pill_at for the length of ONE strategic scan. Every pill count,
-- spacing, coverage, guardian and portfolio (PP.counts) term of the scan
-- then reads it like a built pill, classified by the role its tile gets
-- (PP.role_of, the same call PP.counts makes). goals.lua runs the scan
-- inside pcall and calls M.clear after it; M.clear also runs at the start
-- of every inject and every W.update, so a scan killed part way cannot
-- leave a pill behind.
--
-- Our own pending pill is not injected. While our builder is out with it,
-- the scan does not run (the builder is not in the tank: no placement), and
-- once he is back the pill is built and in world.pills. The one scan that
-- runs while he is out, the harvest re-score of the trip tile itself, must
-- not see that tile as taken.
--
-- state._place_pend = { tick, list } is the list the last scan injected
-- (with each entry's role), for the pill_portfolio / pill_roles overlays.
local C          = require("constants")
local U          = require("util")
local PP         = require("pill_portfolio")
local ally_state = require("ally_state")
local print2     = require("print2")
local bit        = require("bitcompat")

local M = {}

-- Remove every injected pill from world.pills / world.pill_at.
function M.clear(world)
  local v = world and world._ppv
  if not v then return end
  world._ppv = nil
  for i = 1, #v do
    local e = v[i]
    if world.pills then world.pills[e.id] = nil end
    local l = world.pill_at and world.pill_at[e.k]
    if l then
      for j = #l, 1, -1 do if l[j].id == e.id then table.remove(l, j) end end
      if #l == 0 then world.pill_at[e.k] = nil end
    end
  end
end

-- A live pill or a base already stands on the tile.
local function tile_taken(world, mx, my)
  local k = my * C.MAP_W + mx
  if world.base_at and world.base_at[k] then return true end
  local l = world.pill_at and world.pill_at[k]
  if l then
    for i = 1, #l do
      local p = l[i].pill
      if p and (p.health or 0) > 0 and not p.in_tank then return true end
    end
  end
  return false
end

-- Where ally pn's tank is, from our own game view (info.objects, type 0 =
-- tank, idnum = player number). nil when it is not in view: allies do not
-- broadcast their position.
function M.ally_tank_pos(info, pn)
  local objs = info and info.objects
  if not objs then return nil end
  for i = 1, #objs do
    local ob = objs[i]
    if ob.type == 0 and ob.idnum == pn then
      return bit.rshift(ob.x, 8), bit.rshift(ob.y, 8)
    end
  end
  return nil
end

-- Number of pills an ally broadcast as carried (carry=id,id,...).
local function ally_carry(h)
  local n = 0
  if h and h.carry then
    for _ in tostring(h.carry):gmatch("%d+") do n = n + 1 end
  end
  return n
end

-- C.PLACE_YIELD_TO_CLOSER_ALLY (Andrew, 2026-12-05, same shakedown, part 1:
-- bot1 at (137,109) carrying 2 had (126,113) 27 path away, but was
-- refuelling and claimed nothing; bot0 at (138,124) carrying 1 claimed
-- (126,114) at A* 318. "bad idea to send it so far across the map when the
-- closer ally is going to build it up there").
-- The allies that can take a spot off us: fresh slot (SQUAD_ALLY_MAX_AGE),
-- tank not dead (state.tank_dead_at, as squad.free_ally_count), builder not
-- known dead (lgmd 10th char "D"), carry >= 1, and tank in our view (its
-- position is not broadcast; an ally out of view is not counted).
-- Returns { {mx, my, pn, carry}..., self_pn = n, pen = PLACE_ALLY_CLOSER_PENALTY }
-- or nil (knob off or no such ally). score_cell term 19 gives a tile
-- -pen when one of them is closer to it (Manhattan, tank to tile) than we
-- are; a tie goes to the lower player number.
function M.closer_allies(state, info, now)
  if not C.PLACE_YIELD_TO_CLOSER_ALLY or not info then return nil end
  local self_pn = info.player_number
  local dead = state and state.tank_dead_at
  local out = nil
  for pn, slot in ally_state.iter_active(now, C.SQUAD_ALLY_MAX_AGE or 1750) do
    if pn ~= self_pn then
      local h = slot.info
      local al = h and h.lgmd
      local is_dead = dead and dead[pn] and dead[pn] > (slot.last_tick or 0)
      local lgm_dead = al and string.sub(al, 10, 10) == "D"
      local n = ally_carry(h)
      if not is_dead and not lgm_dead and n >= 1 then
        local ax, ay = M.ally_tank_pos(info, pn)
        if ax then
          out = out or { self_pn = self_pn or 99, pen = C.PLACE_ALLY_CLOSER_PENALTY or 200 }
          out[#out + 1] = { mx = ax, my = ay, pn = pn, carry = n }
        end
      end
    end
  end
  return out
end

-- The ally claims (see the header). Returns a list of
-- { mx, my, pn, src = "lgm" | "goal" }, sorted by player number.
-- C.PLACE_YIELD_TO_CLOSER_ALLY rule 2: when our own place goal (we carry a
-- pill) is within STRATEGIC_PLACE_PILL_SPACING (Manhattan) of an ally's
-- "goal" claim and our tank is closer to that claim than the ally's tank,
-- the claim is not counted: we keep our spot, and the ally (farther) loses
-- its claim through its own term 19. A sent builder ("lgm") always counts.
function M.claims(world, info, now, state)
  local out = {}
  local self_pn = info and info.player_number
  local seen = {}
  local g = state and state.goal
  local keep_x, keep_y, tmx, tmy = nil, nil, nil, nil
  if C.PLACE_YIELD_TO_CLOSER_ALLY and g and g.kind == "place_pill_strategic"
     and g.mx and g.my and not g.substate and not g.follow_through and not g._place_forced
     and (info.carried_pills or 0) >= 1 and info.tankx then
    keep_x, keep_y = g.mx, g.my
    tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  end
  for pn, slot in ally_state.iter_active(now, C.SQUAD_ALLY_MAX_AGE or 1750) do
    if pn ~= self_pn then
      local h = slot.info
      local al = h and h.lgmd
      local x, y, src
      if al and #al >= 9 and string.sub(al, 9, 9) == "P" then
        if string.sub(al, 10, 10) ~= "D" then
          x = tonumber(string.sub(al, 1, 2), 16)
          y = tonumber(string.sub(al, 3, 4), 16)
          src = "lgm"
        end
      elseif h and (al == nil or al == "-")
             and h.goal == "place_pill_strategic"
             and (h.sub == nil or h.sub == "")
             and self_pn and pn < self_pn then
        x, y = tonumber(h.mx), tonumber(h.my)
        src = "goal"
        if x and y and keep_x
           and U.rdist(x, y, keep_x, keep_y) <= (C.STRATEGIC_PLACE_PILL_SPACING or 5) then
          local ax, ay = M.ally_tank_pos(info, pn)
          local our_d = U.rdist(x, y, tmx, tmy)
          local al_d  = ax and U.rdist(x, y, ax, ay) or nil
          -- pn < self_pn here, so a tie keeps the ally's claim.
          if al_d and our_d < al_d then
            if state._claim_keep_log ~= string.format("%d,%d,%d", x, y, pn) then
              state._claim_keep_log = string.format("%d,%d,%d", x, y, pn)
              print2(string.format("PLACE_CLAIM_KEEP t=%d ours=(%d,%d) ally=p%d claim=(%d,%d) our_d=%s ally_d=%s -> we are closer, ally claim not counted",
                now, keep_x, keep_y, pn, x, y, tostring(our_d), tostring(al_d)))
            end
            x, y = nil, nil
          end
        end
      end
      if x and y then
        local k = y * C.MAP_W + x
        if not seen[k] and not tile_taken(world, x, y) then
          seen[k] = true
          out[#out + 1] = { mx = x, my = y, pn = pn, src = src }
        end
      end
    end
  end
  return out
end

-- Put the claims into world for one scan. Knob off: nothing (and
-- state._place_pend is cleared).
function M.inject(state, world, info)
  M.clear(world)
  if not C.PLACE_ALLY_PENDING_AS_PILL or not world or not world.pills then
    if state then state._place_pend = nil end
    return 0
  end
  local now = state.tick or 0
  local list = M.claims(world, info, now, state)
  local n = #list
  if n == 0 then
    state._place_pend = nil
    if state._place_pend_sig then
      state._place_pend_sig = nil
      print2(string.format("PLACE_ALLY_PENDING t=%d none", now))
    end
    return 0
  end
  world.pill_at = world.pill_at or {}
  local virt = {}
  local sig = {}
  for i = 1, n do
    local c = list[i]
    local id = -(c.my * 256 + c.mx) - 1
    local p = { mx = c.mx, my = c.my, owner = "friendly",
                health = C.PILLS_MAX_HEALTH or 15, in_tank = false,
                owner_player = c.pn, _pending = c.src }
    c.cat = PP.role_of(p, now)   -- cached on p: PP.counts gives the same role
    world.pills[id] = p
    local k = c.my * C.MAP_W + c.mx
    local l = world.pill_at[k]
    if not l then l = {}; world.pill_at[k] = l end
    l[#l + 1] = { id = id, pill = p }
    virt[i] = { id = id, k = k }
    sig[i] = string.format("(%d,%d)p%d:%s:%s", c.mx, c.my, c.pn, c.src, c.cat)
  end
  world._ppv = virt
  state._place_pend = { tick = now, list = list }
  local s = table.concat(sig, " ")
  if s ~= state._place_pend_sig then
    state._place_pend_sig = s
    print2(string.format("PLACE_ALLY_PENDING t=%d %s", now, s))
  end
  return n
end

-- C.UTIL_RESERVE_TEAM_VIEW: the team utility the reserve tests compare
-- with the target, counting the pills allies are about to put down as
-- already placed. util = pills in tanks (ours and allies'), total = all
-- team pills, as the caller counted them (PP.counts or a world.pills walk).
-- Per ally (fresh slot, tank not dead): carry n (broadcast carry=), and
-- going = min(n, max(pend, n - 1)): pend = 1 for a pending placement (a
-- builder trip, lgmd "P" without "D"; or a place_pill_strategic goal with no
-- substate from a LOWER player number, the place_pending claim rule, so two
-- bots that commit on the same tick do not both stand down), and n - 1 for
-- the pills past the first, which the 2-carry bypass places anyway.
-- total loses the pending pills injected into world.pills for this scan
-- (world._ppv): each is also still in the ally's tank, counted in util.
-- Returns util - going (not below our own carry, nor above util: our pills
-- are ours, and an ally's carry may be broadcast before world.pills lists
-- it), total - injected, going, injected.
-- Knob off: util, total, 0, 0.
function M.team_util(state, world, info, util, total, now)
  if not C.UTIL_RESERVE_TEAM_VIEW then return util, total, 0, 0 end
  local virt = (world and world._ppv) and #world._ppv or 0
  local self_pn = info and info.player_number
  local dead = state and state.tank_dead_at
  local going = 0
  for pn, slot in ally_state.iter_active(now or 0, C.SQUAD_ALLY_MAX_AGE or 1750) do
    if pn ~= self_pn then
      local h = slot.info
      local n = ally_carry(h)
      local is_dead = dead and dead[pn] and dead[pn] > (slot.last_tick or 0)
      if n >= 1 and not is_dead then
        local al = h and h.lgmd
        local pend = 0
        if al and #al >= 9 and string.sub(al, 9, 9) == "P" then
          if string.sub(al, 10, 10) ~= "D" then pend = 1 end
        elseif (al == nil or al == "-") and h.goal == "place_pill_strategic"
               and (h.sub == nil or h.sub == "") and self_pn and pn < self_pn then
          pend = 1
        end
        local g = math.max(pend, n - 1)
        if g > n then g = n end
        going = going + g
      end
    end
  end
  local u = util - going
  local own = math.min(util, (info and info.carried_pills) or 0)
  if u < own then u = own end
  local t = total - virt
  if t < 0 then t = 0 end
  return u, t, going, virt
end

-- The list the last scan injected, or nil (knob off, none, or older than
-- max_age ticks). For the overlays: they draw exactly what was counted.
function M.last(state, max_age)
  if not C.PLACE_ALLY_PENDING_AS_PILL then return nil end
  local pp = state and state._place_pend
  if not pp then return nil end
  if max_age and (state.tick or 0) - pp.tick > max_age then return nil end
  return pp.list
end

return M
