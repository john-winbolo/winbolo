-- =========================================================================
-- GoalHunter/order_status.lua -- WHAT IS THIS BOT DOING ABOUT ITS ORDER?
--
-- Builds one small record for the person who gave the order this bot holds:
-- is it still on the job, and how long until it gets there.  It only
-- watches: nothing that plays the game reads anything written here.
--
-- state.orders.status is the newest record:
--   seq     goes up by one for each record worth sending
--   oid, sender, kind, tkind, tid   the order
--   mx, my  the target's square (nil when it is not known)
--   status  on_way | working | chasing | paused | ended
--   reason  paused: refuel | cover | builder (fetching its man) | stuck | other
--           ended:  done | lapsed | died | cancelled | switched | lost |
--                   stuck (gave up, no way there) | other
--   eta     whole seconds from `tick`, or nil when there is no honest answer.
--           on_way: until the end of the route.  paused/refuel: until the bot
--           leaves the base, NOT until the target.  working: only for a
--           go-there hold, the seconds left of it.
--   route   the corners of the way to where eta counts to, a flat {x,y,...}
--           from the tank's square, or nil (on_way and paused/refuel only)
--   tick    the think the record was made on
--
-- state.orders.status_q holds the records nobody has taken yet, oldest first
-- (M.take pops one).  A newer record of the same order replaces the waiting
-- one, so each order has at most one live record in it, or its ended record.
-- An order that replaces another in one think leaves both: the old one's
-- "ended", then the new one's first.  At most STATUS_Q_MAX wait; past that the
-- oldest goes.
--
-- C.ORDER_STATUS = false: nothing here runs.
-- =========================================================================

local C      = require("constants")
local U      = require("util")
local cpf    = require("cpathfinder")
local print2 = require("print2")
local bit    = require('bitcompat')

local M = {}

local TICKS_PER_SEC = 50
local STATUS_Q_MAX  = 8
local ETA_SLIP_SECS = 3    -- an eta this far off the countdown is sent again
local ROUTE_SNAP    = 2    -- squares the tank may be off its route
local ROUTE_MAX     = 2048 -- the longest route the C trace returns
local ROUTE_CORNERS = 24   -- the most the engine sends (BOT_ORDER_ROUTE_MAX)
local ROUTE_BEND    = 0.75 -- squares the sent line may be off the route
local ROUTE_RETRIES = 10   -- thinks a route may be missing before the time goes

-- orders.lua loads this file, so it is fetched when it is needed.
local function orders() return require("orders") end

local function on(h)
  return C.ORDER_STATUS and C.BOT_COMMANDS_ENABLED and h ~= nil
         and h.sender ~= nil and h.sender ~= orders().HINT_SENDER
end

-- -------------------------------------------------------------------------
-- DRIVE TIME
-- -------------------------------------------------------------------------

-- The whole route steering is driving, as a flat {x1,y1,x2,y2,...}, or nil.
-- The tests are builder_pool.live_chain's: the route holds steering's next
-- step.  It also has to end at the destination, because path_chain and the
-- default trace are cut at 64 squares.  Reads only; no trace is kept.
local function live_route(state)
  local pf = state.pf
  if not pf or (pf.status ~= "done" and pf.status ~= "running") then return nil end
  local nx, ny, dx, dy = pf.next_mx, pf.next_my, pf.dest_mx, pf.dest_my
  if not nx or nx < 0 or not dx or dx < 0 then return nil end
  local function usable(r)
    local n = r and #r or 0
    if n < 4 or r[n - 1] ~= dx or r[n] ~= dy then return false end
    for i = 1, n - 1, 2 do
      if r[i] == nx and r[i + 1] == ny then return true end
    end
    return false
  end
  if usable(pf.path_chain) then return pf.path_chain end
  if type(cpf_dijkstra_trace_path_by_kind) ~= "function" then return nil end
  local r = cpf.dijkstra_trace_path_by_kind(cpf.KIND_NORMAL, dx, dy, ROUTE_MAX)
  return usable(r) and r or nil
end

-- The place in the route nearest square (px, py), and how far off squared.
local function nearest(r, px, py)
  local n = math.floor(#r / 2)
  local best_i, best_d = nil, math.huge
  for i = 1, n do
    local dx, dy = r[2 * i - 1] - px, r[2 * i] - py
    local d = dx * dx + dy * dy
    if d < best_d then best_i, best_d = i, d end
  end
  return best_i, best_d
end

-- Brain ticks to drive from the tank to the end of that route, or nil and why.
-- C.MAP_SPEED is world units a brain tick; a square costs its length over the
-- speed of the square being entered.  In a boat every water square runs at boat
-- speed; a boat square puts the tank in one, and land takes it out again.
-- near(x, y), optional: true = this square is close enough, stop counting.
local WATER = { [C.T_RIVER] = true, [C.T_DEEPSEA] = true, [C.T_BOAT] = true }

local function walk_ticks(r, info, near)
  local boat = info.inboat and true or false
  local px, py = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local n = math.floor(#r / 2)
  local best_i, best_d = nearest(r, px, py)
  if best_d > ROUTE_SNAP * ROUTE_SNAP then return nil, "off_route" end
  local ticks = 0
  for i = math.min(best_i + 1, n), n do
    if near and near(px, py) then break end
    local x, y = r[2 * i - 1], r[2 * i]
    local dx, dy = x - px, y - py
    if dx ~= 0 or dy ~= 0 then
      local tt = U.ttype_peek(x, y)
      boat = tt == C.T_BOAT or (boat and WATER[tt] or false)
      local speed = boat and C.MAP_SPEED[C.T_BOAT] or C.MAP_SPEED[tt] or 12
      if speed <= 0 then return nil, "blocked_" .. tt end   -- a wall in the way: no telling
      ticks = ticks + 256 * math.sqrt(dx * dx + dy * dy) / speed
      px, py = x, y
    end
  end
  return ticks
end

function M.route_ticks(state, info)
  local r = live_route(state)
  if not r then return nil, "no_route" end
  return walk_ticks(r, info)
end

-- The corners of the rest of that route, or nil: the tank's square, then the
-- squares a line has to turn at to stay within ROUTE_BEND of the route.  A
-- route with more than ROUTE_CORNERS of them is cut there.
function M.route_corners(state, info)
  local r = live_route(state)
  if not r then return nil end
  local px, py = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local best_i, best_d = nearest(r, px, py)
  if best_d > ROUTE_SNAP * ROUTE_SNAP then return nil end
  local xs, ys = { px }, { py }
  for i = best_i + 1, math.floor(#r / 2) do
    xs[#xs + 1], ys[#ys + 1] = r[2 * i - 1], r[2 * i]
  end
  if #xs < 2 then return nil end
  local out, a = { px, py }, 1
  while a < #xs and #out < 2 * ROUTE_CORNERS do
    -- The furthest square a straight line from corner a reaches with every
    -- square between them close enough to it.
    local b = a + 1
    while b < #xs do
      local dx, dy = xs[b + 1] - xs[a], ys[b + 1] - ys[a]
      local len = math.sqrt(dx * dx + dy * dy)
      local ok = len > 0
      for k = a + 1, b do
        if not ok then break end
        ok = math.abs(dx * (ys[k] - ys[a]) - dy * (xs[k] - xs[a])) <= ROUTE_BEND * len
      end
      if not ok then break end
      b = b + 1
    end
    out[#out + 1], out[#out + 2] = xs[b], ys[b]
    a = b
  end
  return out
end

local function same_route(a, b)
  if a == b then return true end
  if not a or not b or #a ~= #b then return false end
  for i = 1, #a do if a[i] ~= b[i] then return false end end
  return true
end

-- The same for the bot's own search straight to the goal, for when steering
-- has no route to it yet: a take whose standoff is not picked, or a think on
-- which the search is being rebuilt.  A pill take counts to the pill's range,
-- a base attack to the square beside it.  A live pill or a hostile base cannot
-- be entered, so the squares around it are asked too.
function M.direct_ticks(info, g)
  if not g.mx or type(cpf_dijkstra_trace_path_by_kind) ~= "function" then return nil end
  local reach = g.kind == "attack_pill" and C.PILL_FIRE_RANGE or g.kind == "attack_base" and 1.5 or 0
  local function near(x, y) return U.edist(x, y, g.mx, g.my) <= reach end
  local ring = reach > 0 and 1 or 0
  for dy = -ring, ring do
    for dx = -ring, ring do
      local x, y = g.mx + dx, g.my + dy
      local r = cpf.dijkstra_trace_path_by_kind(cpf.KIND_NORMAL, x, y, ROUTE_MAX)
      if r and #r >= 4 and r[#r - 1] == x and r[#r] == y then
        return walk_ticks(r, info, reach > 0 and near or nil)
      end
    end
  end
  return nil
end

-- Is steering's destination the square this goal drives to?  The path state
-- can be left over from another goal, and an attack_pill with no standoff yet
-- drives to the explore square.
local function route_is_for(state, g)
  local pf = state.pf
  local dx, dy = pf and pf.dest_mx, pf and pf.dest_my
  if not (dx and g.mx) then return false end
  if g.kind == "attack_pill" then
    return (dx == g.approach_mx and dy == g.approach_my)
        or (dx == g.standoff_mx and dy == g.standoff_my)
        or (dx == g.prebuild_mx and dy == g.prebuild_my)
  elseif g.kind == "attack_base" then
    -- beside the base, or a square on the way that can already hit it
    return U.edist(dx, dy, g.mx, g.my) <= C.PILL_FIRE_RANGE
  elseif g.kind == "defend_pill" and dx == g._stay_mx and dy == g._stay_my then
    return true
  end
  return dx == g.mx and dy == g.my
end

-- -------------------------------------------------------------------------
-- REFUEL TIME
-- -------------------------------------------------------------------------

-- Called every think of a refuel stop: when did the base last give?  The time
-- to the next give runs from there.  Driving onto the base costs one full
-- armour wait before the first give.
local function note_gives(tr, info, g, now, parked)
  if not parked then tr.fill = nil; return end
  local f = tr.fill
  local arm, sh = info.armour or 0, info.shells or 0
  if not f or f.mx ~= g.mx or f.my ~= g.my then
    tr.fill = { mx = g.mx, my = g.my, arm = arm, sh = sh, t = now, wait = C.BSV2_BASE_GIVE_GT }
    return
  end
  if arm > f.arm then f.t, f.wait = now, C.BSV2_BASE_GIVE_GT
  elseif sh > f.sh then f.t, f.wait = now, C.BSV2_SHELL_GIVE_GT end
  f.arm, f.sh = arm, sh
end

-- The stock this stop ends at: armour, shells, and whether the bot leaves on
-- a goal decision (true) or the moment it is there (false).
--   * An order that has to refuel first (orders.stock_check) stops at
--     ARMOUR_LOW + 1 armour, or at the order's need or SHELLS_LOW shells,
--     whichever is more.  The refuel row is turned down from then on.
--   * Any other stop ends at the refuel goal's own targets.
local function stop_line(state, world, info, h)
  local O, g = orders(), state.goal
  local gpb = nil
  if state._gpb or g._repo_dbl then gpb = require("attack").gpb_refuel_shells(state) end
  if not gpb and O.obeys_now(h)
     and (h.top_arm or h.top_sh or (info.armour or 0) > C.ARMOUR_CRITICAL) then
    return h.top_arm and C.ARMOUR_LOW + 1 or 0,
           h.top_sh and math.max(O.need_shells(world, h), C.SHELLS_LOW) or 0, true
  end
  return state.armour_target or C.TANK_FULL_ARMOUR,
         gpb or state.shell_target or C.TANK_FULL_SHELLS, false
end

-- Brain ticks from arriving at (or, parked, from now) until the bot leaves
-- the base; `drive` = ticks until it is there.  nil when the base is known to
-- hold too little.  A base gives ALL the armour the tank lacks before it
-- gives a shell, so a stop for shells waits for full armour first.
function M.fill_ticks(state, world, info, h, now, drive, f)
  local BS = require("base_shield_v2")
  local arm, sh = info.armour or 0, info.shells or 0
  local arm_goal, sh_goal, on_decision = stop_line(state, world, info, h)
  local arm_give, sh_give = BS.armour_give(info), BS.shells_give(info)
  local n_sh = math.ceil(math.max(0, sh_goal - sh) / sh_give)
  if n_sh > 0 then arm_goal = C.TANK_FULL_ARMOUR end
  local n_arm = math.ceil(math.max(0, arm_goal - arm) / arm_give)
  local b = world.bases and world.bases[state.goal.target_id]
  if b and b.obs_tick and now - b.obs_tick <= C.REFUEL_OBS_STALE then
    local has_arm = math.floor(U.base_usable_armour(b.obs_armour) / arm_give)
    local has_sh  = math.floor(U.base_usable_shells(b.obs_shells) / sh_give)
    if n_sh > has_sh then return nil end
    if n_arm > has_arm then
      if n_sh == 0 then return nil end
      n_arm = has_arm                        -- out of armour: shells come next
    end
  end
  local ticks = 0
  if n_arm + n_sh > 0 then
    local wait_a, wait_s = C.BSV2_BASE_GIVE_GT, C.BSV2_SHELL_GIVE_GT
    local first = f and math.max(0, f.wait - (now - f.t)) or wait_a
    -- the wait after the last give is not part of the stop
    ticks = first + n_arm * wait_a + n_sh * wait_s - (n_sh > 0 and wait_s or wait_a)
  end
  if on_decision and state.replan_offset then
    -- goal selection runs every GOAL_REPLAN_INTERVAL ticks on a base
    ticks = ticks + (-(math.ceil(now + drive + ticks) + state.replan_offset))
                    % C.GOAL_REPLAN_INTERVAL
  end
  return ticks
end

-- -------------------------------------------------------------------------
-- STATUS
-- -------------------------------------------------------------------------

-- attack_pill substates that are still the drive to the pill, those that pick
-- or plan the take, and those that drive straight in without a route.  Every
-- other one is work on the take: trees, blockers, waiting for the builder or
-- the blitz, aiming, shooting.
local PILL_PLAN  = { select_pill = true, plan_position = true }
local PILL_RUSH  = { kill_hardline = true, charge = true, rush = true }

-- The status of a bot whose goal is the ordered job on a pill or a base.
local function job_status(state, info, g, tr)
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local d = g.mx and U.edist(tmx, tmy, g.mx, g.my) or math.huge
  local k, sub = g.kind, g.substate
  local at_work
  if k == "attack_pill" then
    if sub == nil or sub == "approach" then at_work = false
    elseif PILL_PLAN[sub] then at_work = tr.status == "working"
    elseif PILL_RUSH[sub] then at_work = d <= C.PILL_FIRE_RANGE
    else at_work = true end
  elseif k == "defend_pill" then
    -- a little slack once it is there, so the edge does not flicker
    at_work = d <= C.DEFEND_ARRIVE_RADIUS + (tr.status == "working" and 3 or 0)
  elseif k == "attack_base" then
    at_work = d < 2 or (route_is_for(state, g)
                        and tmx == state.pf.dest_mx and tmy == state.pf.dest_my)
  elseif k == "capture_pill" then
    -- the builder is out for it, or a pill at sea is being set up for pickup
    local man = state._lgm_dispatch
    at_work = d < 1 or (man ~= nil and man.x == g.mx and man.y == g.my)
              or (sub ~= nil and sub ~= "collect" and sub ~= "board")
  else
    at_work = d < 1
  end
  if at_work then return "working" end
  return "on_way", nil, not PILL_RUSH[sub] and "route" or nil
end

-- status, reason, and where the time comes from ("route" / "fill" / "hold" /
-- nil).  "keep" = say nothing new this think.
local function classify(state, info, h, tr, now)
  local O = orders()
  local g = state.goal or {}
  local k = g.kind or "none"
  if state.paused then return "paused", "other" end
  if k == "escape_water" or (state.stuck_for or 0) >= C.ORDER_STUCK_BUSY_TICKS then
    return "paused", "stuck"
  end
  if h.kind == "goto_tile" then
    -- Parked on the square the bot may fight from it: still the hold.
    if h.hold and (k == "goto_tile" or O.hold_parked(state, info)) then
      return "working", nil, "hold"
    end
    if k == "goto_tile" and g.mx == h.mx and g.my == h.my then return "on_way", nil, "route" end
  elseif O.goal_is_order(g, h) then
    if k == "attack_tank" then return "chasing" end
    if k == "take_cover" then
      local there = bit.rshift(info.tankx, 8) == g.mx and bit.rshift(info.tanky, 8) == g.my
      if there then return "working" end
      return "on_way", nil, "route"
    end
    return job_status(state, info, g, tr)
  end
  local fetch = state._gpb          -- fetching a blocker pill for the take
  if fetch and fetch.fg == g and fetch.phase ~= "refuel" and fetch.tid == h.tid
     and h.tkind == "pill" then
    return "working"
  end
  if k == "refuel_at_base" then return "paused", "refuel", "fill" end
  if k == "take_cover" or k:sub(1, 4) == "flee" or state._order_retreat then
    return "paused", "cover"
  end
  if k == "rescue_lgm" or k == "wait_for_lgm" then return "paused", "builder" end
  -- The bot is between two goals for a think or two at every change.
  if k == "none" then
    tr.none_since = tr.none_since or now
    if now - tr.none_since < C.ORDER_STATUS_TICKS then
      if tr.rec then return "keep" end
      return "on_way"
    end
  end
  return "paused", "other"
end

-- -------------------------------------------------------------------------
-- RECORDS
-- -------------------------------------------------------------------------

local function emit(o, h, now, mx, my, status, reason, eta, why, route)
  o.status_seq = (o.status_seq or 0) + 1
  local rec = { seq = o.status_seq, oid = h.oid, sender = h.sender, kind = h.kind,
                tkind = h.tkind, tid = h.tid, mx = mx, my = my,
                status = status, reason = reason, eta = eta, tick = now, route = route }
  o.status = rec
  local q = o.status_q or {}
  o.status_q = q
  for i = #q, 1, -1 do
    if q[i].oid == rec.oid and q[i].sender == rec.sender and q[i].status ~= "ended" then
      table.remove(q, i)
    end
  end
  q[#q + 1] = rec
  if #q > STATUS_Q_MAX then table.remove(q, 1) end
  print2(string.format("ORDER_STATUS t=%d oid=%s status=%s reason=%s eta=%s no_eta=%s",
         now, tostring(rec.oid), status, tostring(reason), tostring(eta), tostring(why)))
  return rec
end

-- The oldest record nobody has taken, or nil.
function M.take(state)
  local q = state.orders and state.orders.status_q
  return q and table.remove(q, 1) or nil
end

-- The numbers the engine sends (BOT_ORDER_* in src/bolo/public/input_packet.h).
local STATE_NO  = { on_way = 1, working = 2, chasing = 3, paused = 4, ended = 5 }
local REASON_NO = { refuel = 1, cover = 2, builder = 3, stuck = 4, other = 5, done = 6,
                    lapsed = 7, died = 8, cancelled = 9, switched = 10, lost = 11 }
local KIND_NO   = { goto_tile = 1, attack_pill = 2, attack_base = 3, capture_pill = 4,
                    capture_base = 5, defend_pill = 6, attack_tank = 7, take_cover = 8,
                    kill_lgm = 9 }

-- Put the oldest waiting record into the think's result; the engine sends it
-- to the player who gave the order.  A bot that gave one has nowhere to show
-- it, so its records are dropped here.
function M.out(state, info, out)
  if not C.ORDER_STATUS then return out end
  local r = M.take(state)
  while r and (r.sender == state.player_number
               or bit.band(info.player_bots or 0, bit.lshift(1, r.sender)) ~= 0) do
    r = M.take(state)
  end
  if not r then return out end
  local eta = r.eta
  if eta then
    eta = math.max(0, math.ceil(eta - ((state.tick or r.tick) - r.tick) / TICKS_PER_SEC))
    eta = math.min(eta, 254)
  end
  local id = (r.tkind == "pill" or r.tkind == "base" or r.tkind == "tank") and r.tid or 255
  out.order_status = {
    to = r.sender, state = STATE_NO[r.status], reason = REASON_NO[r.reason] or 0,
    kind = KIND_NO[r.kind] or 0, id = id, mx = r.mx or 0, my = r.my or 0, eta = eta or 255,
    route = r.route,
  }
  return out
end

-- One debug line, the first time the bot gets to the job: the first time it
-- gave against the time it took.
local function arrived(tr, h, now)
  if tr.arrived or not tr.first_t then return end
  tr.arrived = true
  print2(string.format("ORDER_STATUS_ARRIVE t=%d oid=%s predicted=%.1fs actual=%.1fs paused=%.1fs",
         now, tostring(h.oid), tr.first_ticks / TICKS_PER_SEC,
         (now - tr.first_t) / TICKS_PER_SEC, tr.paused / TICKS_PER_SEC))
end

-- An order leaves this bot: its last record.  orders.lua calls this wherever
-- it empties the slot.  Safe to call twice for one order.
function M.ended(state, h, reason)
  if not on(h) or h.status_over then return end
  h.status_over = true
  local o, now = state.orders, state.tick or 0
  local tr = o.status_track
  if tr and tr.h ~= h then tr = nil end
  local mx, my = tr and tr.mx, tr and tr.my
  if not mx and state.world then mx, my = orders().target_tile(state.world, state, h) end
  if not mx then mx, my = h.mx, h.my end
  if tr then
    if reason == "done" then arrived(tr, h, now) end
    o.status_track = nil
  end
  emit(o, h, now, mx, my, "ended", reason or "other", nil)
end

-- Why an order whose clock ran out is over.  A go-there hold that was served,
-- and a defend or a retreat that was in place, are done; the rest never got
-- the job done.
function M.timer_reason(state, h)
  if h.kind == "goto_tile" then return h.arrived and "done" or "lapsed" end
  local tr = state.orders and state.orders.status_track
  if (h.kind == "defend_pill" or h.kind == "take_cover")
     and tr and tr.h == h and tr.status == "working" then return "done" end
  return "lapsed"
end

-- Another bot said the shared order is over (obx).  The wire does not say
-- why: a bot sends it for a finished order and a lapsed one as well as for a
-- cancel, so what this bot sees decides.
function M.remote_reason(state, world, h, now)
  if (h.expiry or math.huge) - now <= TICKS_PER_SEC then return M.timer_reason(state, h) end
  -- tid is the packed square here, not a pill or a base that can go missing
  if h.kind == "goto_tile" then return h.arrived and "done" or "cancelled" end
  local t = (h.tkind == "pill" and world.pills or h.tkind == "base" and world.bases or {})[h.tid]
  if not t then return h.tid and h.tkind ~= "tank" and "lost" or "cancelled" end
  local ours = t.owner == "friendly" and not t.in_tank
  if h.kind == "defend_pill" then
    return (ours and (t.health or 0) > 0) and "cancelled" or "lost"
  end
  return (ours or t.in_tank) and "done" or "cancelled"
end

-- Called once a think, after steering, so it sees the goal and the route of
-- this think.
function M.update(state, world, info, now)
  if not C.ORDER_STATUS then return end
  local o = state.orders
  if not o then return end
  local h, tr = o.held, o.status_track
  if tr and tr.h ~= h then
    if h and h.oid == tr.h.oid and h.sender == tr.h.sender then
      tr.h = h                               -- the same order, taken again
    else
      M.ended(state, tr.h, h and "switched" or "other")
      tr = nil
    end
  end
  if not on(h) then return end
  if not tr then
    tr = { h = h, paused = 0, misses = 0, next = now }
    o.status_track = tr
  end

  local g = state.goal or {}
  local status, reason, src = classify(state, info, h, tr, now)
  if g.kind and g.kind ~= "none" then tr.none_since = nil end
  if status == "keep" then return end
  -- A tank's square moves all the time, so it does not count as a new target.
  local gmx, gmy = g.mx, g.my
  if g.kind == "attack_tank" or g.kind == "kill_lgm" then gmx, gmy = nil, nil end
  local changed = status ~= tr.status or reason ~= tr.reason or g.kind ~= tr.gkind
                  or g.target_id ~= tr.gtid or gmx ~= tr.gmx or gmy ~= tr.gmy
  -- A goal can win for a few thinks and lose again, and a bot can swap between
  -- two bases to refuel at: a new status or target counts once it has lasted
  -- C.ORDER_STATUS_HOLD_TICKS, so the person sees no flicker.  A bot that never
  -- settles is still heard from every C.ORDER_STATUS_REFRESH_TICKS.
  local key = table.concat({ status, tostring(reason), tostring(g.kind),
                             tostring(g.target_id), tostring(gmx), tostring(gmy) }, "/")
  if key ~= tr.key then tr.key, tr.key_since = key, now end
  if tr.rec and changed and now - tr.key_since < C.ORDER_STATUS_HOLD_TICKS
     and now - tr.rec.tick < C.ORDER_STATUS_REFRESH_TICKS then return end
  if tr.first_t and tr.status == "paused" then tr.paused = tr.paused + (now - tr.last_t) end
  tr.last_t = now
  local parked = false
  if src == "fill" then
    parked = bit.rshift(info.tankx, 8) == g.mx and bit.rshift(info.tanky, 8) == g.my
    note_gives(tr, info, g, now, parked)
  else
    tr.fill = nil
  end

  if not changed and now < tr.next then return end
  if changed then tr.misses = 0 end
  if status == "working" then arrived(tr, h, now) end
  tr.status, tr.reason = status, reason
  tr.gkind, tr.gtid, tr.gmx, tr.gmy = g.kind, g.target_id, gmx, gmy
  tr.next = now + C.ORDER_STATUS_TICKS

  local mx, my = orders().target_tile(world, state, h)
  if not mx and h.kind == "take_cover" and g.kind == "take_cover" then mx, my = g.mx, g.my end
  if mx then tr.mx, tr.my = mx, my end

  local rec = tr.rec
  local due_eta = rec and rec.eta and math.max(0, rec.eta - (now - rec.tick) / TICKS_PER_SEC)
  local ticks, why, route = nil, nil, nil
  if src == "hold" then
    ticks = math.max(0, (h.expiry or now) - now)
  elseif src == "route" or (src == "fill" and not parked) then
    if route_is_for(state, g) then
      ticks, why = M.route_ticks(state, info)
      if C.ORDER_STATUS_ROUTE then route = M.route_corners(state, info) end
    else
      why = "not_its_route"
    end
    if not ticks then ticks = M.direct_ticks(info, g) end
    if ticks then tr.misses = 0 else tr.misses = tr.misses + 1 end
  end
  if src == "fill" and (parked or ticks) then
    local fill = M.fill_ticks(state, world, info, h, now, ticks or 0, tr.fill)
    ticks = fill and (ticks or 0) + fill or nil
  end
  if src == "route" and ticks and not tr.first_t then tr.first_t, tr.first_ticks = now, ticks end
  local eta = ticks and math.ceil(ticks / TICKS_PER_SEC) or nil
  if not parked and (src == "route" or src == "fill") and tr.misses > 0
     and tr.misses <= ROUTE_RETRIES then
    -- No route this think (the search is being rebuilt): look again next
    -- think, and let the time already given run on meanwhile.
    tr.next = now + 1
    if rec and rec.status == status and rec.reason == reason then eta = due_eta end
  end

  -- The line stays up while a missing route is looked for again, as the time does.
  if not route and rec and not parked and (src == "route" or src == "fill")
     and rec.status == status and now - (tr.route_t or now) <= C.ORDER_STATUS_TICKS + ROUTE_RETRIES then
    route = rec.route
  elseif route then
    tr.route_t = now
  end

  if rec and rec.status == status and rec.reason == reason and rec.kind == h.kind
     and rec.mx == tr.mx and rec.my == tr.my
     and (eta == nil) == (rec.eta == nil)
     and (eta == nil or math.abs(eta - due_eta) < ETA_SLIP_SECS)
     and now - rec.tick < C.ORDER_STATUS_REFRESH_TICKS then
    if same_route(route, rec.route) then return end
    eta = due_eta                            -- only the line is new: the time runs on
  elseif eta then
    eta = math.ceil(eta)
  end
  tr.rec = emit(o, h, now, tr.mx, tr.my, status, reason, eta, why, route)
end

return M
