-- =========================================================================
-- blitz_blocker.lua -- C.BLITZ_BLOCKER_PILL (Andrew, 2026-12-07, HELM).
--
-- In a blitz (squad pill take) a member that carries a pill builds it as a
-- BLOCKER pill on the target pill's fire line to its own standoff. The build
-- is timed to finish when the last member reaches its standoff.
--
--   Square: a slot from attack_shield's return-fire scoring (on the pill's
--     shell line to OUR standoff, off our own outgoing shot for the aim we
--     use; a corner aim is allowed). The slot nearest our tank wins. A slot
--     is rejected when it is on another member's charge line (setup ->
--     standoff) or drive line (live position -> setup), or when it leaves
--     another member without a clear aim within C.SQUAD_BLITZ_AIM_TOL of its
--     current aim (a re-aim to another corner or the centre is allowed).
--     Our own aim with the square in place passes the commander's spot
--     test (margin + shell, own_aim) so the spot is not rejected after the
--     man leaves (waste fix 2026-12-08).
--   Timing: ETA per member = straight distance / speed (measured speed while
--     moving, else C.MAP_SPEED grass, wu per brain tick). Start when
--     ETA_last <= man walk (C.MAN_SPEED by terrain) + C.LGM_BUILD_TIME.
--     ETA_last counts our own ETA too: when we are last ourselves the man
--     leaves while our tank still drives to its setup point (2026-12-08,
--     Andrew, option A), so the blocker is up about when we arrive. The
--     engine lets the man leave a moving tank and walks him back to the
--     tank wherever it is (lgm.c lgmNewPrimaryRequest / lgmReturn), and
--     approach does not wait for him; nor does plan_position's PP_HOLD_LGM
--     after a replan (M.man_on_job, waste fix 2026-12-08). No extra margin: both ETAs are
--     straight lines (they run short), and the GO hold absorbs a late pill.
--   Broadcast: "/info bbk <pill> <mx> <my> <st>", st p = planned, b =
--     building, d = built. Allies re-aim around the square.
--   GO hold: the commander holds GO while a member's blocker is starting
--     or building (or planned, when it can still be built inside the time
--     left), until it is built or C.BLITZ_BLOCKER_TIMEOUT_TICKS have
--     passed from the first GO verdict. Then it charges as today.
--   Built: goal._bbk_cover = true (fires from cover on GO). Its own flag,
--     not goal._blitz_shielded: the shield route's flag skips the GO shell
--     test and the joiner-gone check, and only that route may clear it.
--   GO / commit: a blocker not yet out (plan, start) is cancelled; the
--     build order goes out only before GO, in approach or blitz_wait.
-- Review round 2 (2026-12-08): see the notes at each rule below.
--
-- Every entry point is called only with C.BLITZ_BLOCKER_PILL on (attack.lua,
-- init.lua, comms.lua gate the calls). Knob off = none of this runs.
-- Log: BLITZ_BLOCKER t= pn= sq=(x,y) eta_last= man= build= <action> why=
-- No player reads: only our own view (visible tanks, known pills, team
-- broadcasts).
-- =========================================================================

local bit        = require('bitcompat')
local C          = require("constants")
local U          = require("util")
local ally_state = require("ally_state")
local print2     = require("print2")
local SM         = require("spot_margin")
local PC         = require("pill_cover")

local M = {}

local STOP_SPEED = 4   -- measured speed at or under this = not moving (approach_skip)

local function grass_speed()
  return (C.MAP_SPEED and C.MAP_SPEED[C.T_GRASS]) or 12
end

-- ETA in brain ticks for a straight distance (tiles) at a speed (wu/tick).
-- A speed at or under STOP_SPEED uses the grass speed.
function M.eta(dist_tiles, speed)
  if not dist_tiles or dist_tiles <= 0 then return 0 end
  local v = speed
  if not v or v <= STOP_SPEED then v = grass_speed() end
  return math.ceil(dist_tiles * 256 / v)
end

-- Man walk ticks on the straight line (fx,fy) -> square (mx,my) centre, at
-- C.MAN_SPEED by terrain (wu per tick), in quarter-tile steps. A terrain the
-- man cannot walk (speed 0) counts at the slowest walk speed (4).
function M.man_ticks(fx, fy, mx, my)
  local tx, ty = mx + 0.5, my + 0.5
  local dx, dy = tx - fx, ty - fy
  local d = math.sqrt(dx * dx + dy * dy)
  if d < 1e-6 then return 0 end
  local n = math.max(1, math.ceil(d * 4))
  local step = d / n
  local t = 0
  for i = 1, n do
    local f = (i - 0.5) / n
    local tt = U.ttype(math.floor(fx + dx * f), math.floor(fy + dy * f))
    local v = C.MAN_SPEED and C.MAN_SPEED[tt] or 16
    if not v or v <= 0 then v = 4 end
    t = t + step * 256 / v
  end
  return math.ceil(t)
end

-- Start rule. self_eta = our ticks to our wait point; others = list of the
-- other members' ETAs; man = man walk ticks; build = build ticks.
-- Returns verdict ("start" | "wait"), eta_last, self_last.
function M.start_verdict(self_eta, others, man, build)
  local last_other = 0
  for _, e in ipairs(others or {}) do
    if e > last_other then last_other = e end
  end
  local eta_last = math.max(self_eta or 0, last_other)
  local self_last = (self_eta or 0) > 0 and (self_eta or 0) >= last_other
  -- Option A (2026-12-08, Andrew): the same rule when we are last ourselves.
  -- Before, we waited for our own arrival, and the walk + build then ran
  -- past the GO hold (arena A: 144-167 ticks against 100, why=no_time).
  if eta_last <= (man or 0) + (build or 0) then return "start", eta_last, self_last end
  return "wait", eta_last, self_last
end

-- The setup point for a standoff float point (same formula as
-- blitz_commit_negotiated: the standoff ray at ATTACK_PILL_STANDOFF +
-- ATTACK_APPROACH_OFFSET from the pill centre).
function M.setup_point(pmx, pmy, sfx, sfy)
  local pcx, pcy = pmx + 0.5, pmy + 0.5
  local dx, dy = sfx - pcx, sfy - pcy
  local d = math.sqrt(dx * dx + dy * dy)
  if d < 0.01 then return sfx, sfy end
  local r = (C.ATTACK_PILL_STANDOFF or 7.4) + (C.ATTACK_APPROACH_OFFSET or 2.25)
  return pcx + dx / d * r, pcy + dy / d * r
end

local function on_line(ax, ay, bx, by, mx, my)
  if not (ax and ay and bx and by) then return false end
  return SM.seg_square_dist(ax, ay, bx, by, mx, my) <= 0
end

local function aim_angle(sfx, sfy, afx, afy)
  return U.aim_at_f(sfx, sfy, afx, afy)
end

-- C.BLITZ_SPOT_LOS_MARGIN for a member's line (sfx,sfy) -> aim (ax,ay)
-- with square (mx,my) as a pill: the same line_margin test the GO gate
-- (attack.lua blitz_go_margin) runs. Only the new square is read as a
-- blocker here, so a square never fails a member for what is already on
-- the map (the GO gate handles that as before). true = passes.
local function margin_ok(world, pmx, pmy, sfx, sfy, ax, ay, mx, my)
  local margin = C.BLITZ_SPOT_LOS_MARGIN or 0
  if margin <= 0 then return true end
  local ctx = SM.new_ctx(world, pmx, pmy, function(x, y)
    return (x == mx and y == my) and "pill" or false
  end)
  return (SM.line_margin(ctx, sfx, sfy, ax, ay, margin))
end

-- Our own aim from (sfx,sfy) with square (mx,my) in place, or nil.
-- C.BLITZ_SPOT_LOS_MARGIN > 0: spot_margin.clear_aim_margin, the commander's
-- arbitration test (squad.blitz_spot_shot_blocked): its aim set, the margin
-- against every other blocker and the shell test. The square is a pending
-- pill in the shell walk (wallset ws holds it, plus the walls and ally
-- squares). The margin leaves the square out, as the arbitration and our GO
-- gate do: it sits next to our line by design, and counted there it fails
-- nearly every square. Margin 0: attack's 5-aim shell test, as before.
-- Returns the aim point in float tile coords.
local function own_aim(sfx, sfy, pmx, pmy, ws, world, mx, my)
  local margin = C.BLITZ_SPOT_LOS_MARGIN or 0
  if margin <= 0 then
    return require("attack")._blitz_clear_aim(sfx, sfy, pmx, pmy, ws, world)
  end
  local ctx = SM.new_ctx(world, pmx, pmy)
  ctx.memo[my * 256 + mx] = false
  local idx, awx, awy = SM.clear_aim_margin(math.floor(sfx * 256 + 0.5), math.floor(sfy * 256 + 0.5),
    pmx, pmy, world, margin, { ctx = ctx, wallset = ws, quiet = true })
  if not idx then return nil end
  return awx / 256.0, awy / 256.0
end
M._own_aim = own_aim   -- unit tests

-- The commander's GO gate (attack.lua: shot test on its aim, try_reaim over
-- the other aims, then blitz_go_margin) passes from origin (ofx,ofy) when
-- one aim passes both the shell walk (wallset ws) and the LOS margin. With
-- sqk set, that square is a pill in the margin too (the commander's GO gate
-- exempts only its own square, not a soldier's). With own_k set, that
-- square is left out of the margin, as the GO gate does for our own blocker
-- (attack.lua blitz_go_margin: ctx.memo[own_k] = false); the shell walk
-- (ws) still holds it. Margin 0: the 5-aim shell test. true = the GO gate
-- passes.
local function go_test(ofx, ofy, pmx, pmy, ws, world, sqk, own_k)
  local margin = C.BLITZ_SPOT_LOS_MARGIN or 0
  if margin <= 0 then
    return require("attack")._blitz_clear_aim(ofx, ofy, pmx, pmy, ws, world) ~= nil
  end
  local ctx = SM.new_ctx(world, pmx, pmy)
  if sqk then ctx.memo[sqk] = "pill" end
  if own_k then ctx.memo[own_k] = false end
  return SM.clear_aim_margin(math.floor(ofx * 256 + 0.5), math.floor(ofy * 256 + 0.5),
    pmx, pmy, world, margin, { ctx = ctx, wallset = ws, quiet = true }) ~= nil
end
M._go_test = go_test   -- unit tests

-- Where the commander member m can stand when it runs its GO gate: it
-- tests from its live tank, which waits on the run-up ray from its standoff
-- out to its setup point (its exact approach point is not broadcast: arena
-- A take 1 waited 1.1 tiles out, not 2.25). So: the standoff, the middle
-- of the ray, the setup point, and its live position when stopped.
local function cmdr_go_origins(m)
  local pts = {}
  if m.spot_fx and m.setup_fx then
    for _, t in ipairs({ 0, 0.5, 1 }) do
      pts[#pts + 1] = { m.spot_fx + (m.setup_fx - m.spot_fx) * t,
                        m.spot_fy + (m.setup_fy - m.spot_fy) * t }
    end
  end
  if m.pos_fx and (m.speed or 0) <= STOP_SPEED then pts[#pts + 1] = { m.pos_fx, m.pos_fy } end
  return pts
end

-- C.BLITZ_BLOCKER_SPOT_NO_MOVE (Andrew 2026-12-08, HELM): the commander
-- member m is parked when it is in a ready substate (blitz_wait: it runs its
-- GO gate from there) and we see its tank stopped. Then its GO gate origin
-- is its live position, and it will not move before GO.
local function cmdr_parked(m)
  return m.ready == true and m.pos_fx ~= nil and (m.speed or 0) <= STOP_SPEED
end
M._cmdr_parked = cmdr_parked   -- unit tests

-- C.BLITZ_BLOCKER_READY_UNSEEN_CMDR: a commander in a ready substate whose
-- tank is not in our view. It waits on its run-up ray and will not move
-- before GO, but we cannot see it stop: it counts as settled, and its GO
-- gate is tested from the run-up ray (cmdr_go_origins), not a live spot.
local function cmdr_ready_unseen(m)
  return C.BLITZ_BLOCKER_READY_UNSEEN_CMDR == true and m.ready == true and m.pos_fx == nil
end
M._cmdr_ready_unseen = cmdr_ready_unseen   -- unit tests

local function copy_set(s)
  local t = {}
  if s then for k, v in pairs(s) do t[k] = v end end
  return t
end

-- Candidate squares: attack_shield's potential blockers for each aim, from
-- our standoff (spot) with the man leaving from (omx,omy). Deduplicated,
-- each with the aim index that produced it.
function M.candidates(world, pmx, pmy, spot_fx, spot_fy, omx, omy)
  local AS = require("attack_shield")
  local out, seen = {}, {}
  local offs = require("attack")._BLITZ_AIM_OFFS
  for ai, off in ipairs(offs) do
    local pot = AS.blitz_blocker_slots(world, pmx, pmy, spot_fx, spot_fy, omx, omy, off)
    for _, b in ipairs(pot or {}) do
      local k = b.my * 256 + b.mx
      if not seen[k] then
        seen[k] = true
        out[#out + 1] = { mx = b.mx, my = b.my, ai = ai }
      end
    end
  end
  return out
end

-- C.BLITZ_BLOCKER_STANDING_COVER: pill take v2's standing-cover answer for
-- our current standoff ({ have, need }), or nil. v2 sets goal._pt2.standing
-- when its pick builds nothing and the cover on the A ray meets the need;
-- the standoff must still be that pick's point.
function M.standing_cover(goal)
  local st = goal and goal._pt2 and goal._pt2.standing
  if not (st and goal.standoff_fx and goal.standoff_fy) then return nil end
  if string.format("%.2f,%.2f", st.cx, st.cy)
     ~= string.format("%.2f,%.2f", goal.standoff_fx, goal.standoff_fy) then return nil end
  return st
end

-- Pick the square. ctx:
--   world, pmx, pmy, tank_fx, tank_fy (our tank), spot_fx, spot_fy (our
--   standoff), setup_fx, setup_fy (our setup / drive start), wallset (packed
--   squares that already block shots: bwl walls, other members' blockers),
--   members = { { pn, spot_fx, spot_fy, setup_fx, setup_fy, pos_fx, pos_fy } }
--   cands = candidate list (M.candidates).
-- Returns sq {mx,my,aim_fx,aim_fy,d} or nil, why; plus rejects (for tests/log).
function M.pick_square(ctx)
  local A = require("attack")
  local clear_aim = A._blitz_clear_aim
  local tol = C.SQUAD_BLITZ_AIM_TOL or 8
  local world, pmx, pmy = ctx.world, ctx.pmx, ctx.pmy
  local base = ctx.wallset or {}
  -- Each member's current aim (no new square) once.
  local cur = {}
  for i, m in ipairs(ctx.members or {}) do
    if m.spot_fx then
      local ax, ay = clear_aim(m.spot_fx, m.spot_fy, pmx, pmy, base, world)
      if not ax then ax, ay = pmx + 0.5, pmy + 0.5 end
      cur[i] = aim_angle(m.spot_fx, m.spot_fy, ax, ay)
    end
  end
  local list = {}
  for _, c in ipairs(ctx.cands or {}) do
    local dx, dy = c.mx + 0.5 - ctx.tank_fx, c.my + 0.5 - ctx.tank_fy
    list[#list + 1] = { mx = c.mx, my = c.my, d = math.sqrt(dx * dx + dy * dy) }
  end
  table.sort(list, function(a, b)
    if a.d ~= b.d then return a.d < b.d end
    if a.my ~= b.my then return a.my < b.my end
    return a.mx < b.mx
  end)
  -- Waste fix 2026-12-08 (arena A take 1): a soldier's square must not
  -- block the commander's GO gate. Per commander origin, the GO result
  -- without any new square, once. Only an origin that passes now can be
  -- spoiled by a square.
  local cmdr_go = nil
  -- C.BLITZ_BLOCKER_SPOT_NO_MOVE (Andrew 2026-12-08, arena A take 1): a
  -- soldier picks only with its commander's spot in view. At t=537 our view
  -- of the commander was stale (goal=explore, heard at t=51; we were dead
  -- while it sent its take), so the member list was empty, every member
  -- test was skipped, and (139,125) went up on the commander's GO line.
  -- With the commander parked, its GO gate is tested from its live
  -- position only (where it runs the gate, with no move before GO);
  -- before that from its run-up ray as before, and the pick is marked
  -- unverified (M.update does not start it).
  local no_move = C.BLITZ_BLOCKER_SPOT_NO_MOVE and ctx.arb
  local unverified = nil
  if no_move then
    local cm = nil
    for _, m in ipairs(ctx.members or {}) do
      if m.cmdr and m.spot_fx then cm = m; break end
    end
    if not cm then return nil, "no_cmdr_view", {} end
    if not (cmdr_parked(cm) or cmdr_ready_unseen(cm)) then unverified = true end
  end
  if ctx.arb then
    for _, m in ipairs(ctx.members or {}) do
      if m.cmdr then
        cmdr_go = { m = m, pts = {} }
        local origins
        if no_move and cmdr_parked(m) then
          origins = { { m.pos_fx, m.pos_fy } }
        else
          origins = cmdr_go_origins(m)
        end
        for _, pt in ipairs(origins) do
          if go_test(pt[1], pt[2], pmx, pmy, base, world, nil) then
            cmdr_go.pts[#cmdr_go.pts + 1] = pt
          end
        end
        break
      end
    end
  end
  -- C.BLITZ_BLOCKER_STANDING_COVER (Andrew 2026-12-16, hvm19 g45): the
  -- commander's own square must not spoil its own GO gate. In g45 p1 (the
  -- commander) put #3 on (125,140): the plain 5-aim test passed it, and at
  -- b24285 the GO margin said BLITZ_GO_BLOCKED by own #3 (off 0.048). So
  -- the commander runs go_test (the GO gate's margin test, the square read
  -- as a pill: the gate's own-blocker exemption does not let it through)
  -- from its standoff and its setup point. Only an origin that passes now
  -- can be spoiled by a square.
  local own_go = nil
  if C.BLITZ_BLOCKER_STANDING_COVER and not ctx.arb and ctx.spot_fx then
    own_go = {}
    local origins = { { ctx.spot_fx, ctx.spot_fy } }
    if ctx.setup_fx and (ctx.setup_fx ~= ctx.spot_fx or ctx.setup_fy ~= ctx.spot_fy) then
      origins[#origins + 1] = { ctx.setup_fx, ctx.setup_fy }
    end
    for _, pt in ipairs(origins) do
      if go_test(pt[1], pt[2], pmx, pmy, base, world, nil) then own_go[#own_go + 1] = pt end
    end
  end
  -- C.BLITZ_BLOCKER_OWN_GO_EXEMPT (Andrew 2026-12-17, arena
  -- qr_dead_pill_shell t=2408): an ally line whose spot the commander's
  -- arbitration rejected (ctx.arb_rejects, squad.arb_rejected_spots) is no
  -- line: that ally must repick and never fires from it. Only the spot it
  -- still offers now counts as rejected (squad.spot_rejected).
  local arb_rej = C.BLITZ_BLOCKER_OWN_GO_EXEMPT and ctx.arb_rejects or nil
  local ally_lines = nil
  if ctx.lines then
    for _, ln in ipairs(ctx.lines) do
      if ln.who ~= "self"
         and not (arb_rej and require("squad").spot_rejected(arb_rej, ln.pn, ln.fx, ln.fy)) then
        ally_lines = ally_lines or {}
        ally_lines[#ally_lines + 1] = ln
      end
    end
  end
  local rejects = {}
  for _, c in ipairs(list) do
    local why = nil
    local k = c.my * 256 + c.mx
    if base[k] then why = "taken" end
    -- Not on our own charge line (setup -> standoff).
    if not why and on_line(ctx.setup_fx, ctx.setup_fy, ctx.spot_fx, ctx.spot_fy, c.mx, c.my) then
      why = "own_charge_line"
    end
    if not why then
      for _, m in ipairs(ctx.members or {}) do
        if m.spot_fx then
          if on_line(m.setup_fx, m.setup_fy, m.spot_fx, m.spot_fy, c.mx, c.my) then
            why = "charge_line_p" .. tostring(m.pn); break
          end
          if m.pos_fx and on_line(m.pos_fx, m.pos_fy, m.setup_fx, m.setup_fy, c.mx, c.my) then
            why = "drive_line_p" .. tostring(m.pn); break
          end
        end
      end
    end
    local ws
    if not why then
      ws = copy_set(base); ws[k] = true
      -- Our own clear aim with the square in place (corner aims allowed).
      -- Waste fix 2026-12-08 (arena A take 1, t=332): with the LOS margin
      -- on, the same test the commander's arbitration runs on our spot
      -- (spot_margin.clear_aim_margin: margin + shell test), with the square
      -- read as a pending pill. The plain 5-aim test passed (139,126) and
      -- the commander rejected the spot (shot_blocked) as the man left.
      -- Only for a soldier (ctx.arb): the commander's spot is not
      -- arbitrated, and its fire from cover skips the GO margin (arena A
      -- take 4: this test on the commander lost a 769-tick cover take).
      local ax, ay
      if ctx.arb then
        ax, ay = own_aim(ctx.spot_fx, ctx.spot_fy, pmx, pmy, ws, world, c.mx, c.my)
      else
        ax, ay = clear_aim(ctx.spot_fx, ctx.spot_fy, pmx, pmy, ws, world)
      end
      if not ax then
        why = "own_aim_blocked"
      else
        c.aim_fx, c.aim_fy = ax, ay
      end
    end
    if not why then
      for i, m in ipairs(ctx.members or {}) do
        if m.spot_fx then
          local ax, ay = clear_aim(m.spot_fx, m.spot_fy, pmx, pmy, ws, world)
          if not ax then why = "ally_aim_p" .. tostring(m.pn); break end
          local da = math.abs(U.adiff(aim_angle(m.spot_fx, m.spot_fy, ax, ay), cur[i]))
          if da > tol then why = "ally_aim_tol_p" .. tostring(m.pn); break end
          -- Review round 2: the ally's aim must also keep the LOS margin
          -- from the square, or its GO gate says BLITZ_GO_BLOCKED.
          if not margin_ok(world, pmx, pmy, m.spot_fx, m.spot_fy, ax, ay, c.mx, c.my) then
            why = "ally_margin_p" .. tostring(m.pn); break
          end
        end
      end
    end
    if not why and own_go then
      -- C.BLITZ_BLOCKER_OWN_GO_EXEMPT (Andrew 2026-12-17): the commander's
      -- own square is left out of its own GO margin, the same exemption
      -- the real GO gate gives our own blocker. false = the square counts
      -- as a pill (the 2026-12-16 rule).
      local gsq, gown = k, nil
      if C.BLITZ_BLOCKER_OWN_GO_EXEMPT then gsq, gown = nil, k end
      for _, pt in ipairs(own_go) do
        if not go_test(pt[1], pt[2], pmx, pmy, ws, world, gsq, gown) then
          why = "own_go_line"; break
        end
      end
    end
    if not why and ally_lines then
      local ln = require("squad").tile_on_blitz_line(world, ally_lines, c.mx, c.my, ctx.now or 0)
      if ln then why = "blitz_line_" .. tostring(ln.who) end
    end
    if not why and cmdr_go then
      for _, pt in ipairs(cmdr_go.pts) do
        if not go_test(pt[1], pt[2], pmx, pmy, ws, world, k) then
          why = "cmdr_go_p" .. tostring(cmdr_go.m.pn); break
        end
      end
    end
    if not why then
      if no_move then c.cmdr_unverified = unverified end
      return c, nil, rejects
    end
    rejects[#rejects + 1] = { mx = c.mx, my = c.my, why = why }
  end
  return nil, (#list == 0) and "no_slot" or "all_rejected", rejects
end

-- Receiver: the last "/info bbk" payload per ally (nil clears). Kept here,
-- not in slot.info (arena fix 2026-12-08): set_handshake puts a key on
-- slot.extra, and the ally's next "/info extra" (merge_info) evicts every
-- slot.extra key it does not carry, bbk included, so the commander read
-- h.bbk = nil and never held GO for a soldier's blocker. Same store as
-- pt2_claim's "/info pch".
-- Review round 4 (finding 12): each entry keeps its receive tick. A reader
-- with `now` ignores an entry older than RX_MAX_AGE (or from a later tick:
-- a new round restarts the clock). A live payload is resent every
-- ally_state.HS_HEARTBEAT_TICKS (300, M.tx heartbeat), so the keep is
-- ally_state.HS_HEARTBEAT_KEEP_TICKS (650 = two beats + margin), the same
-- keep as HS_KEEP_TICKS pblk/bwl. rx_clear runs with ally_state.init /
-- ally_state.clear and on an ally's death or leave (world.lua).
local RX_MAX_AGE = ally_state.HS_HEARTBEAT_KEEP_TICKS
local rx = {}
local rx_t = {}
function M.rx(pn, payload, tick)
  if pn == nil then return end
  if payload == "" then payload = nil end
  rx[pn] = payload
  rx_t[pn] = payload and tick or nil
end
local function rx_live(pn, now)
  local p = rx[pn]
  if p == nil or now == nil then return p end
  local t = rx_t[pn]
  if t and (now - t > RX_MAX_AGE or now < t) then return nil end
  return p
end
function M.rx_get(pn, now) return pn ~= nil and rx_live(pn, now) or nil end
-- pn = nil clears every entry.
function M.rx_clear(pn)
  if pn == nil then
    for k in pairs(rx) do rx[k] = nil end
    for k in pairs(rx_t) do rx_t[k] = nil end
  else
    rx[pn], rx_t[pn] = nil, nil
  end
end
M.RX_MAX_AGE = RX_MAX_AGE   -- unit tests

-- The other members of our take, with what our view knows of them.
-- Commander: soldiers answering us. Soldier: our commander plus the other
-- soldiers answering it. Each { pn, spot_fx, spot_fy, setup_fx, setup_fy,
-- pos_fx, pos_fy, speed, ready, bd, bbk }.
function M.members(state, info, now, pid, pmx, pmy)
  local out = {}
  local self_pn = info.player_number or -1
  local cmdr = (state.squad_role == "c") and self_pn or state.squad_cmdr
  if not (pid and cmdr) then return out end
  local pos = {}
  for _, ob in ipairs(info.objects or {}) do
    if ob.type == OBJECT_TANK and bit.band(ob.info or 0, OBJECT_HOSTILE or 0) == 0 and ob.idnum then
      pos[ob.idnum] = { fx = ob.x / 256.0, fy = ob.y / 256.0, speed = ob.speed }
    end
  end
  local squad = require("squad")
  local dead = state.tank_dead_at
  for pn, slot in ally_state.iter_active(now, C.SQUAD_ALLY_MAX_AGE or 1750) do
    if pn ~= self_pn then
      local h = slot.info or {}
      local is_dead = dead and dead[pn] and dead[pn] > (slot.last_tick or 0)
      local on_take = h.goal == "attack_pill" and tonumber(h.target or "") == pid
      local member = (pn == cmdr) or (h.role == "s" and tonumber(h.cmdr or "") == cmdr
                                      and h.sqst ~= "nego")
      if not is_dead and on_take and member then
        local m = { pn = pn, bd = tonumber(h.bd or ""), bbk = rx_live(pn, now), cmdr = (pn == cmdr) or nil }
        local sfx, sfy = squad.parse_bes(h.bes, pmx, pmy)
        if sfx then
          m.spot_fx, m.spot_fy = sfx, sfy
          m.setup_fx, m.setup_fy = M.setup_point(pmx, pmy, sfx, sfy)
        end
        local p = pos[pn]
        if p then m.pos_fx, m.pos_fy, m.speed = p.fx, p.fy, p.speed end
        m.ready = (h.rdy == "1") or (squad.BLITZ_READY_SUBS[h.sub or ""] == true)
        out[#out + 1] = m
      end
    end
  end
  table.sort(out, function(a, b) return a.pn < b.pn end)
  return out
end

-- ETA of another member: 0 when ready / parked, else live distance to its
-- setup point over its measured speed, else its broadcast walk distance
-- (bd tiles) over the grass speed. Nothing known = 0.
function M.member_eta(m)
  if m.ready then return 0 end
  if m.pos_fx and m.setup_fx then
    local dx, dy = m.setup_fx - m.pos_fx, m.setup_fy - m.pos_fy
    return M.eta(math.sqrt(dx * dx + dy * dy), m.speed)
  end
  if m.bd then return M.eta(m.bd, nil) end
  return 0
end

-- Parse a bbk payload "<pill> <mx> <my> <st>".
function M.parse(p)
  if type(p) ~= "string" then return nil end
  local pid, mx, my, st = p:match("^(%d+) (%d+) (%d+) (%a)$")
  if not pid then return nil end
  return tonumber(pid), tonumber(mx), tonumber(my), st
end

local function log(state, bk, now, action, why)
  local key = action .. "|" .. tostring(why)
  if bk and bk.last_log == key then return end
  if bk then bk.last_log = key end
  print2(string.format("BLITZ_BLOCKER t=%d pn=%s sq=(%s,%s) eta_last=%s man=%s build=%d %s why=%s",
    now or 0, tostring((bk and bk.pn) or state._bbk_pn or "?"),
    tostring(bk and bk.mx or "-"), tostring(bk and bk.my or "-"),
    tostring(bk and bk.eta_last or "-"), tostring(bk and bk.man or "-"),
    C.LGM_BUILD_TIME or 20, action, tostring(why)))
end
M._log = log

-- Squares other members broadcast as blockers for this pill (packed set,
-- value = the LOWEST player number on that square; review round 3: the
-- upward member list used to leave the highest). fixed[k] = true when a
-- member on that square is past plan ("b" building, "d" built): it cannot
-- pick again, so we always yield that square.
local function ally_squares(members, pid)
  local set, key, fixed = {}, {}, {}
  for _, m in ipairs(members) do
    local bpid, mx, my, st = M.parse(m.bbk)
    if bpid == pid and st ~= "c" then
      local k = my * 256 + mx
      if set[k] == nil or m.pn < set[k] then set[k] = m.pn end
      if st ~= "p" then fixed[k] = true end
      key[#key + 1] = string.format("%d:%d,%d", m.pn, mx, my)
    end
  end
  return set, table.concat(key, ";"), fixed
end

-- Is (mx,my) taken: a pill, a wall or a half wall on it?
local function occupied(world, mx, my)
  if PC.pill_on_square(world, mx, my) then return true end
  local tt = U.ttype(mx, my)
  return tt == C.T_BUILDING or tt == C.T_HALFBUILD
end

local function bwl_set(state, info)
  local s = {}
  local tiles = nil
  if state.squad_role == "c" then
    tiles = state._shield_wall_tiles and table.concat(state._shield_wall_tiles, ",")
  elseif state.squad_cmdr then
    tiles = ally_state.get_key(state.squad_cmdr, "bwl")
  end
  if tiles and tiles ~= "" then
    for v in string.gmatch(tiles, "%d+") do s[tonumber(v)] = true end
  end
  return s
end

local function set_aim(goal, afx, afy)
  goal.aim_mx, goal.aim_my = afx, afy
  goal.aim_wx = math.floor(afx * 256 + 0.5)
  goal.aim_wy = math.floor(afy * 256 + 0.5)
end

-- Is the pill on (mx,my) ours, standing, and in place?
local function built_on(world, mx, my)
  local p = PC.pill_on_square(world, mx, my)
  return p and p.owner == "friendly" and (p.health or 0) > 0
end

-- Why our blocker can never be built now, or nil: man dead, in a boat, no
-- carried pill, or fewer trees than a pill costs.
function M.cant_build(info)
  if info.man_status == C.LGM_DEAD then return "man_dead" end
  if info.inboat then return "in_boat" end
  if (info.carried_pills or 0) < 1 then return "no_pill" end
  if (info.trees or 0) < (C.PILL_PLACE_TREE_COST or 4) then return "trees" end
  return nil
end

-- Follow a blocker whose man is out (phase "build"): built on pill_up,
-- cancel on man dead or a failed build. Arena fix 2026-12-08: called every
-- tick from M.pre_decide too, so it runs in every substate and after GO
-- (M.update stops outside approach / blitz_wait, and a blocker going up
-- after GO was never logged). The cover flag is set only before GO: it is
-- read at GO (fire_from_cover) and by the GO margin, never after.
-- Returns true while phase was "build" (the caller is done this tick).
function M.follow_build(state, world, info, goal, now)
  local bk = goal and goal._bbk
  if not (bk and bk.phase == "build" and bk.mx) then return false end
  if built_on(world, bk.mx, bk.my) then
    bk.phase = "built"
    if not goal._blitz_committed and not bk.off_spot then goal._bbk_cover = true end
    -- C.BLITZ_BLOCKER_QUICK_REPAIR: our man built it, so its quick repair
    -- is ours (own_built_square). Kept on the goal, not the record, so a
    -- replan (on_replan clears _bbk) does not lose it.
    if C.BLITZ_BLOCKER_QUICK_REPAIR and goal.target_id then
      goal._bbk_marks = goal._bbk_marks or {}
      goal._bbk_marks[bk.my * 256 + bk.mx] = goal.target_id
    end
    log(state, bk, now, "built", "pill_up")
  elseif info.man_status == C.LGM_DEAD then
    bk.phase = "cancel"
    log(state, bk, now, "cancel", "man_dead")
  elseif info.man_status == C.LGM_INTANK and now - (bk.out_tick or now) > 2 then
    bk.phase = "cancel"
    log(state, bk, now, "cancel", "build_failed")
  end
  return true
end

-- Ticks of GO hold left for a build that starts now (arena fix
-- 2026-12-08, bug 3): C.BLITZ_BLOCKER_TIMEOUT_TICKS less what the
-- commander has held so far (0 once its hold is over). A soldier does not
-- know the commander's hold, so it reads the full timeout.
local function hold_left(goal, now)
  if goal._bbk_hold_over then return 0 end
  return (C.BLITZ_BLOCKER_TIMEOUT_TICKS or 100) - (now - (goal._bbk_hold_since or now))
end

-- Per-tick update from attack.lua (substates approach and blitz_wait), with
-- the knob on. Picks the square, times the start, follows the build.
function M.update(state, world, info, goal, pmx, pmy, now)
  if not goal._blitz or goal._blitz_solo or goal._blitz_committed then return end
  local sub = goal.substate
  if sub ~= "approach" and sub ~= "blitz_wait" then return end
  local pid = goal.target_id
  if not (pid and goal.standoff_fx and goal.standoff_fy) then return end
  state._bbk_pn = info.player_number
  local A = require("attack")
  local members = M.members(state, info, now, pid, pmx, pmy)
  local others_set, others_key, others_fixed = ally_squares(members, pid)

  -- Re-aim around the blocker squares of other members (any member, with or
  -- without a pill of its own), when that set changes.
  if others_key ~= (goal._bbk_ally_key or "") then
    goal._bbk_ally_key = others_key
    if others_key ~= "" then
      local ws = bwl_set(state, info)
      for k in pairs(others_set) do ws[k] = true end
      -- Review round 2: our own square too, or the re-aim can pass
      -- through our own blocker.
      local ob = goal._bbk
      if ob and ob.mx and ob.phase ~= "cancel" and ob.phase ~= "none" then
        ws[ob.my * 256 + ob.mx] = true
      end
      local ax, ay = A._blitz_clear_aim(goal.standoff_fx, goal.standoff_fy, pmx, pmy, ws, world)
      if ax and (goal.aim_wx ~= math.floor(ax * 256 + 0.5) or goal.aim_wy ~= math.floor(ay * 256 + 0.5)) then
        set_aim(goal, ax, ay)
        print2(string.format("BLITZ_BLOCKER t=%d pn=%s sq=(-,-) eta_last=- man=- build=%d wait why=reaim_around %s aim=(%.2f,%.2f)",
          now, tostring(info.player_number), C.LGM_BUILD_TIME or 20, others_key, ax, ay))
      end
    end
  end

  local bk = goal._bbk
  if bk and bk.phase == "built" and bk.off_spot then
    -- Review round 4 (finding 11): built for the old standoff (kept over a
    -- replan). Not our cover here; drop it so a fresh blocker can be
    -- planned, the same as on_replan does with a built record.
    log(state, bk, now, "cancel", "off_spot_built")
    goal._bbk = nil
    goal._bbk_cover = nil
    bk = nil
  end
  if bk and (bk.phase == "built" or bk.phase == "cancel") then
    if bk.phase == "built" and not built_on(world, bk.mx, bk.my) then
      bk.phase = "cancel"
      goal._bbk_cover = nil
      log(state, bk, now, "cancel", "square_lost")
    end
    return
  end
  if not bk and (info.carried_pills or 0) < 1 then return end

  local tank_fx, tank_fy = info.tankx / 256.0, info.tanky / 256.0
  local setup_fx = goal.approach_fx or goal.standoff_fx
  local setup_fy = goal.approach_fy or goal.standoff_fy

  -- Build in progress: follow the man.
  if M.follow_build(state, world, info, goal, now) then return end
  if bk and bk.phase == "start" then
    -- Our order went out (M.build_cmd set sent_tick) and the man left.
    if bk.sent_tick and info.man_status ~= C.LGM_INTANK then
      bk.phase = "build"
      bk.out_tick = now
      log(state, bk, now, "wait", "building")
      return
    end
    -- Safety stop: no dispatch in BLITZ_BLOCKER_NO_DISPATCH_TICKS (the
    -- man stayed out on another job) = give the blocker up.
    if now - (bk.start_tick or now) > (C.BLITZ_BLOCKER_NO_DISPATCH_TICKS or 150) then
      bk.phase = "cancel"
      log(state, bk, now, "cancel", "no_dispatch")
      return
    end
  end

  -- Skip the blocker when it can never be built (2026-12-08, Andrew): no
  -- plan, and a plan or start not yet dispatched is cancelled, so it never
  -- holds the commander's GO. A man out on another job is no skip: he may
  -- come back (the no-dispatch stop above covers that).
  -- Review round 3: a plan meeting one of these is only dropped (phase
  -- none, picked again when the reason is gone: a boat trip, trees briefly
  -- low), the same as before a plan; a start is cancelled as before.
  if not (bk and bk.sent_tick) then
    local why = M.cant_build(info)
    if why then
      if bk and bk.phase == "start" then
        bk.phase = "cancel"
        log(state, bk, now, "cancel", why)
      elseif bk and bk.phase == "plan" then
        log(state, bk, now, "skip", why)
        bk.mx, bk.my, bk.phase, bk.key = nil, nil, "none", nil
        goal._bbk_skip = why
      elseif goal._bbk_skip ~= why then
        goal._bbk_skip = why
        log(state, bk, now, "skip", why)
      end
      return
    end
    goal._bbk_skip = nil
  end

  -- C.BLITZ_BLOCKER_STANDING_COVER (Andrew 2026-12-16, hvm19 g45): pill take
  -- v2's plan for this standoff builds nothing, because the standing cover
  -- on the line already meets its need (goal._pt2.standing, set in
  -- pt2_attack.lua with the PT2_REUSE_BLOCKERS numbers). Build no blocker:
  -- a start not yet dispatched is cancelled, a plan is dropped.
  if C.BLITZ_BLOCKER_STANDING_COVER and not (bk and bk.sent_tick) then
    local st = M.standing_cover(goal)
    if st then
      local why = string.format("standing_cover have=%s need=%s", tostring(st.have), tostring(st.need))
      if bk and (bk.phase == "start" or bk.phase == "plan") then
        bk.phase = (bk.phase == "start") and "cancel" or "none"
        if bk.phase == "none" then bk.mx, bk.my, bk.key = nil, nil, nil end
        log(state, bk, now, "cancel", why)
      elseif goal._bbk_stand ~= why then
        log(state, bk, now, "cancel", why)
      end
      goal._bbk_stand = why
      return
    end
    goal._bbk_stand = nil
  end

  -- C.BLITZ_PILL_BLOCKER_ONLY (Andrew 2026-12-19, hvm22 g27): one blocker
  -- pill for the whole blitz. Another member has one building or built, or
  -- planned with a lower player number (the lower number keeps it, as for
  -- two members on one square): build none. A start not yet dispatched is
  -- cancelled, a plan is dropped (picked again if that blocker goes away).
  if C.BLITZ_PILL_BLOCKER_ONLY and not (bk and bk.sent_tick) then
    local self_pn = info.player_number or -1
    local other = nil
    for k, opn in pairs(others_set) do
      if (others_fixed[k] or opn < self_pn) and (other == nil or opn < other) then other = opn end
    end
    if other then
      local why = "one_per_blitz p" .. tostring(other)
      if bk and (bk.phase == "start" or bk.phase == "plan") then
        bk.phase = (bk.phase == "start") and "cancel" or "none"
        if bk.phase == "none" then bk.mx, bk.my, bk.key = nil, nil, nil end
        log(state, bk, now, "cancel", why)
      elseif goal._bbk_one ~= why then
        log(state, bk, now, "cancel", why)
      end
      goal._bbk_one = why
      return
    end
    goal._bbk_one = nil
  end

  -- (Re)pick when our spot, the members' spots, the walls or the ally
  -- blocker set change; at most once per 25 ticks.
  local mkey = {}
  for _, m in ipairs(members) do
    mkey[#mkey + 1] = string.format("%d@%s,%s", m.pn,
      m.spot_fx and string.format("%.2f", m.spot_fx) or "-",
      m.spot_fy and string.format("%.2f", m.spot_fy) or "-")
    -- C.BLITZ_BLOCKER_SPOT_NO_MOVE: the commander parking (or moving off)
    -- re-picks, so its GO gate is tested from where it stands.
    if C.BLITZ_BLOCKER_SPOT_NO_MOVE and m.cmdr then
      mkey[#mkey] = mkey[#mkey] .. (cmdr_parked(m)
        and string.format("P%.2f,%.2f", m.pos_fx, m.pos_fy)
        or (cmdr_ready_unseen(m) and "R" or "M"))
    end
  end
  local bwl = bwl_set(state, info)
  local bwl_keys = {}
  for k in pairs(bwl) do bwl_keys[#bwl_keys + 1] = k end
  table.sort(bwl_keys)
  local key = string.format("%.2f,%.2f|%s|%s|%s", goal.standoff_fx, goal.standoff_fy,
    table.concat(mkey, ";"), others_key, table.concat(bwl_keys, ","))
  -- Review round 3: a planned square taken by anything (our own pills
  -- too) is stale; only "build" / "built" (returned above) own a pill there.
  local stale = bk and bk.mx and bk.phase == "plan" and occupied(world, bk.mx, bk.my)
  -- Re-pick when our tank moved more than 1 tile since the last pick: the
  -- man's walk and our view of the squares changed (2026-12-07, Andrew).
  -- Only before the build goes out (plan/none): a build or a built pill
  -- stays. Plain 1 tile; no existing constant has this meaning.
  local moved = bk and bk.pick_fx and (bk.phase == "plan" or bk.phase == "none")
                and (tank_fx - bk.pick_fx) ^ 2 + (tank_fy - bk.pick_fy) ^ 2 > 1
  if (not bk or bk.key ~= key or stale or moved) and (not bk or bk.phase ~= "start")
     and (not bk or now - (bk.pick_tick or -1000) >= 25 or stale
          -- C.BLITZ_BLOCKER_SPOT_NO_MOVE: an unverified pick re-picks at
          -- once when the commander parks (no 25-tick pause on the start).
          or (bk.cmdr_unverified and bk.key ~= key)) then
    if (info.carried_pills or 0) < 1 then
      if bk then bk.phase = "cancel"; log(state, bk, now, "cancel", "no_pill") end
      return
    end
    local ws = bwl
    -- Review round 2: two members on the same square = the lower player
    -- number keeps it; the higher one reads it as taken and picks again.
    -- Review round 3: only against a member still in plan ("p"); one
    -- building or built cannot pick again, so we always yield to it.
    local own_k = bk and bk.mx and (bk.my * 256 + bk.mx)
    local self_pn = info.player_number or -1
    for k, opn in pairs(others_set) do
      if not (k == own_k and opn > self_pn and not others_fixed[k]) then ws[k] = true end
    end
    local omx, omy = math.floor(tank_fx), math.floor(tank_fy)
    local cands = M.candidates(world, pmx, pmy, goal.standoff_fx, goal.standoff_fy, omx, omy)
    local sq, why, rej = M.pick_square({
      world = world, pmx = pmx, pmy = pmy, tank_fx = tank_fx, tank_fy = tank_fy,
      spot_fx = goal.standoff_fx, spot_fy = goal.standoff_fy,
      setup_fx = setup_fx, setup_fy = setup_fy,
      wallset = ws, members = members, cands = cands,
      arb = state.squad_role ~= "c" and not goal._blitz_cmdr,
      -- C.BLITZ_BLOCKER_STANDING_COVER: the allies' live blitz shot lines
      -- (squad.blitz_shot_lines, PILL_PLACE_AVOID_BLITZ_LINE). Our own line
      -- is tested in pick_square with the GO gate instead.
      lines = C.BLITZ_BLOCKER_STANDING_COVER
              and require("squad").blitz_shot_lines(state, world, now, self_pn) or nil,
      -- C.BLITZ_BLOCKER_OWN_GO_EXEMPT: the ally spots arbitration rejected.
      arb_rejects = C.BLITZ_BLOCKER_STANDING_COVER and C.BLITZ_BLOCKER_OWN_GO_EXEMPT
                    and require("squad").arb_rejected_spots(state, now, self_pn) or nil,
      now = now })
    bk = bk or { pn = info.player_number }
    goal._bbk = bk
    bk.key, bk.pick_tick, bk.pid = key, now, pid
    bk.pick_fx, bk.pick_fy = tank_fx, tank_fy
    if not sq then
      bk.mx, bk.my, bk.phase = nil, nil, "none"
      -- C.BLITZ_BLOCKER_SPOT_NO_MOVE: no commander in view yet is a wait,
      -- not a 25-tick pick pause: pick as soon as its state arrives.
      if why == "no_cmdr_view" then bk.pick_tick = nil end
      -- The first rejects (square:why), so the log shows which rule said no.
      if why == "all_rejected" and rej and #rej > 0 then
        local parts = {}
        for i = 1, math.min(#rej, 4) do
          parts[i] = string.format("(%d,%d):%s", rej[i].mx, rej[i].my, rej[i].why)
        end
        why = why .. " " .. table.concat(parts, ",")
      end
      log(state, bk, now, "cancel", why)
      return
    end
    if bk.mx ~= sq.mx or bk.my ~= sq.my then bk.last_log = nil end
    bk.mx, bk.my, bk.phase = sq.mx, sq.my, "plan"
    bk.cmdr_unverified = sq.cmdr_unverified
    set_aim(goal, sq.aim_fx, sq.aim_fy)
  end
  if not bk or bk.phase ~= "plan" then return end

  -- Timing.
  local self_eta = 0
  if sub ~= "blitz_wait" then
    local dx, dy = setup_fx - tank_fx, setup_fy - tank_fy
    self_eta = M.eta(math.sqrt(dx * dx + dy * dy), info.speed)
  end
  local etas = {}
  for _, m in ipairs(members) do etas[#etas + 1] = M.member_eta(m) end
  bk.man = M.man_ticks(tank_fx, tank_fy, bk.mx, bk.my)
  local verdict, eta_last, self_last = M.start_verdict(self_eta, etas, bk.man, C.LGM_BUILD_TIME or 20)
  bk.eta_last = eta_last
  -- Arena fix 2026-12-08 (bug 3): the build runs past the last arrival by
  -- man + build - eta_last ticks, and the commander holds GO at most the
  -- hold left (the same rule go_hold uses for a plan). A build that cannot
  -- fit is cancelled now (why=no_time) instead of holding GO for nothing:
  -- arena A job 2, start on arrival with man=124 build=20 against a
  -- 100-tick hold. Waiting cannot help: eta_last only shrinks.
  if verdict == "start" then
    local need = bk.man + (C.LGM_BUILD_TIME or 20) - eta_last
    if need > hold_left(goal, now) then
      bk.phase = "cancel"
      log(state, bk, now, "cancel", string.format("no_time need=%d left=%d", need, hold_left(goal, now)))
      return
    end
  end
  -- C.BLITZ_BLOCKER_SPOT_NO_MOVE: a square picked while the commander was
  -- still driving in was tested from its run-up ray only; the order goes
  -- out once it is parked and the square passed its GO gate from there
  -- (the park re-picks, see the key above).
  if verdict == "start" and bk.cmdr_unverified then
    log(state, bk, now, "wait", "cmdr_moving")
    return
  end
  if verdict == "start" then
    bk.phase = "start"
    bk.start_tick = now
    log(state, bk, now, "start", self_eta == 0 and "arrived" or self_last and "en_route" or "eta")
  else
    log(state, bk, now, "wait", self_last and "self_last" or "eta")
  end
end

-- C.BLITZ_COVER_ONLY_AT_STANDOFF (Andrew 2026-12-08 (delegated decision,
-- review)): attack.lua calls this on every blitz_wait tick (knob on only).
-- goal._bbk_wait_from = the first tick of the current blitz_wait stay; a
-- gap of more than WAIT_GAP ticks since the last blitz_wait tick (we left
-- blitz_wait and came back) starts a new stay.
local WAIT_GAP = 3
function M.note_wait(goal, now)
  local last = goal._bbk_wait_last
  if not last or now < last or now - last > WAIT_GAP then
    goal._bbk_wait_from = now
  end
  goal._bbk_wait_last = now
end

-- True when this blitz_wait stay began before tick now (we were parked at
-- our setup point when GO came, not still driving in).
function M.parked_before(goal, now)
  return goal._bbk_wait_last == now and goal._bbk_wait_from ~= nil
     and goal._bbk_wait_from < now
end

-- attack.lua commit_fire, at GO: our own blocker pill is up on its square.
-- Then fire from cover instead of charging: drive onto our standoff behind
-- the blocker and fire the aim picked off the square, through the PPT steps
-- (in_range_position -> in_range_aim_pre -> in_range_aim -> shoot_pill),
-- which read goal.aim_mx/aim_my and need no shield scan. _is_ppt keeps
-- init.lua's near-edge fallback off that aim. goal._blitz_go sends GO at
-- once (a blitz has an ally by definition). True = done; false = no cover,
-- the caller charges as before.
function M.fire_from_cover(goal, world, now)
  local bk = goal._bbk
  if not (bk and bk.phase == "built" and bk.mx and goal.aim_wx and goal.aim_wy) then
    return false
  end
  if not built_on(world, bk.mx, bk.my) then return false end
  -- C.BLITZ_COVER_ONLY_AT_STANDOFF (Andrew 2026-12-08 (delegated decision,
  -- review)): cover only when we were already parked in blitz_wait before
  -- this tick (M.note_wait). A GO on our first blitz_wait tick is an early
  -- GO en route: charge and fire while driving, as without the blocker.
  if C.BLITZ_COVER_ONLY_AT_STANDOFF and not M.parked_before(goal, now) then
    log({ _bbk_pn = bk.pn }, bk, now, "built", string.format("cover_skip_en_route wait_from=%s",
      tostring(goal._bbk_wait_from)))
    return false
  end
  goal._is_ppt = true
  goal.aim_mx, goal.aim_my = goal.aim_wx / 256.0, goal.aim_wy / 256.0
  goal.substate = "in_range_position"
  goal._aim_locked = nil
  goal._charge_braking = nil
  goal._blitz_go = true
  log({ _bbk_pn = bk.pn }, bk, now, "built", "fire_from_cover")
  return true
end

-- init.lua, before builder.decide (review round 2, 2026-12-08): keep the
-- builder counters a PBOX command bumps (goal._pillbox_blockers_used,
-- state._wall_shield_dispatch), so the pill reserve rule in M.build_cmd
-- can put them back when it holds that command back.
-- Arena fix 2026-12-08 (bug 2): also follows a blocker being built, in
-- every substate and after GO (M.follow_build).
function M.pre_decide(state, world, info, now)
  local g = state.goal
  local bk = g and g.kind == "attack_pill" and g._blitz and g._bbk
  -- Waste fix 2026-12-08: a start whose order went out, kept over a replan
  -- (M.on_replan), turns to build here too: M.update does not run in
  -- plan_position.
  if bk and bk.phase == "start" and bk.sent_tick and info
     and info.man_status ~= C.LGM_INTANK and info.man_status ~= C.LGM_DEAD then
    bk.phase = "build"
    bk.out_tick = now
    log(state, bk, now, "wait", "building")
  end
  if bk and bk.phase == "build" and world and info then
    M.follow_build(state, world, info, g, now)
  end
  if bk and bk.phase == "plan" then
    state._bbk_snap = { tick = now, pbu = g._pillbox_blockers_used,
                        wsd = state._wall_shield_dispatch }
  else
    state._bbk_snap = nil
  end
end

-- init.lua, after builder.decide: issue the blocker build when it is due.
-- While a blocker is planned and we carry only that one pill, another pill
-- drop is held back (the pill is reserved for the blocker).
-- Review round 2 (2026-12-08):
--   * Only before GO (not goal._blitz_committed) and only in approach or
--     blitz_wait; else the builder's command passes untouched.
--   * No order on a square that is already taken (cancel, why=occupied).
--   * The order passes the same gates as a builder pill drop: FOCUS_SPIKE
--     (focus_vote.may_place) and the enemy keep-out / trip limit
--     (builder_keepout.deny). Refused = cancel (why=focus_spike|keepout).
--   * The reserve rule puts back the builder counters of the command it
--     holds back (M.pre_decide snapshot).
function M.build_cmd(state, world, info, now, build_cmd)
  local g = state.goal
  local bk = g and g.kind == "attack_pill" and g._blitz and g._bbk
  if not bk or not bk.mx then return build_cmd end
  if g._blitz_committed or (g.substate ~= "approach" and g.substate ~= "blitz_wait") then
    return build_cmd
  end
  if bk.phase == "start" then
    -- Review round 3: a square taken by anything is cancelled, our own
    -- pill too (it used to read as built and sat in start, holding GO,
    -- until the no-dispatch stop).
    if occupied(world, bk.mx, bk.my) then
      bk.phase = "cancel"
      log(state, bk, now, "cancel", "occupied")
      return build_cmd
    end
    if info.man_status == C.LGM_INTANK and not info.inboat
       and (info.carried_pills or 0) >= 1
       and (info.trees or 0) >= (C.PILL_PLACE_TREE_COST or 4) then
      if not require("focus_vote").may_place(state, world, bk.mx, bk.my) then
        bk.phase = "cancel"
        log(state, bk, now, "cancel", "focus_spike")
        return build_cmd
      end
      if C.BUILDER_ENEMY_TANK_KEEPOUT then
        local no, hit = require("builder_keepout").deny(state, info, now, "blitz_blocker", bk.mx, bk.my)
        if no then
          bk.phase = "cancel"
          -- Review round 3: name the trip limit apart from the keep-out
          -- (deny returns the trip verdict, marked .trip).
          log(state, bk, now, "cancel", (type(hit) == "table" and hit.trip) and "trip" or "keepout")
          return build_cmd
        end
      end
      -- Review round 3: the builder's certain-death refusal (builder.lua
      -- send_refused, C.BUILDER_SEND_CERTAIN_DEATH_ONLY): a shell will kill
      -- the man on this errand = no order this tick (wait, no cancel).
      if C.BUILDER_SEND_CERTAIN_DEATH_ONLY then
        local danger = require("danger")
        local hit = danger.lgm_certain_death(world, info, bk.mx, bk.my, "pill")
        if hit then
          danger.log_certain_death(now, "blitz_blocker", bk.mx, bk.my, hit)
          log(state, bk, now, "wait", "certain_death")
          return build_cmd
        end
      end
      -- C.BUILDER_HOLD_UNDER_PILL_FIRE (Andrew 2026-12-11: the blocker is not
      -- exempt): a predicted pill shot that kills the man on this errand =
      -- no order this tick (wait, no cancel); a steer sends him and drives
      -- the tank on the safe path (danger.pill_send_check).
      if C.BUILDER_HOLD_UNDER_PILL_FIRE then
        local res = require("danger").pill_send_check(state, world, info, now,
                                                      "blitz_blocker", "pill", bk.mx, bk.my)
        if res and res.hit then
          log(state, bk, now, "wait", "pill_shot")
          return build_cmd
        end
      end
      bk.sent_tick = now
      g._bbk_job_out = now   -- M.man_on_job; kept over a replan
      return { x = bk.mx, y = bk.my, action = BUILDMODE_PBOX }
    end
    log(state, bk, now, "wait", (info.man_status ~= C.LGM_INTANK) and "man_out"
      or info.inboat and "in_boat"
      or ((info.trees or 0) < (C.PILL_PLACE_TREE_COST or 4)) and "trees"
      or "no_pill")
    return build_cmd
  end
  if bk.phase == "plan" and build_cmd and build_cmd.action == BUILDMODE_PBOX
     and (info.carried_pills or 0) <= 1
     and not (build_cmd.x == bk.mx and build_cmd.y == bk.my)
     and not PC.pill_on_square(world, build_cmd.x or -1, build_cmd.y or -1) then
    local snap = state._bbk_snap
    if snap and snap.tick == now then
      g._pillbox_blockers_used = snap.pbu
      state._wall_shield_dispatch = snap.wsd
    end
    log(state, bk, now, "wait", "reserve_pill")
    return nil
  end
  return build_cmd
end

-- init.lua broadcast payload, or nil (no blocker / cleared).
function M.tx_payload(state)
  local g = state.goal
  local bk = g and g.kind == "attack_pill" and g._blitz and not g._blitz_committed and g._bbk
  -- Review round 5 (finding 6): before GO an off_spot record (kept over a
  -- replan, picked for the old standoff) is not on the air. As "p" / "b"
  -- the commander's shot test left its square out though it is not by our
  -- line by design. After GO (the NO_MOVE path below) a "b" / "d" stays on
  -- the air, so its placer keeps the quick repair (no second man sent).
  if bk and bk.off_spot then bk = nil end
  -- C.BLITZ_BLOCKER_SPOT_NO_MOVE (arena A take 1, t=787): after GO a
  -- blocker being built or built stays on the air. Cleared, the
  -- commander's arbitration lost our own square (ally_square_key), failed
  -- our standoff on it every tick (BLITZ_ARB_REJECT shot_blocked) and we
  -- re-picked a spot instead of firing from cover.
  if C.BLITZ_BLOCKER_SPOT_NO_MOVE and not bk and g and g.kind == "attack_pill" and g._blitz
     and g._blitz_committed and g._bbk
     and (g._bbk.phase == "build" or g._bbk.phase == "built") then
    bk = g._bbk
  end
  if not bk or not bk.mx or not g.target_id then return nil end
  local st = (bk.phase == "plan" or bk.phase == "start") and "p"
             or bk.phase == "build" and "b"
             or bk.phase == "built" and "d"
             or nil
  if not st then return nil end
  return string.format("%d %d %d %s", g.target_id, bk.mx, bk.my, st)
end

-- init.lua, once per tick before the bwl / bbk sends: the player number of
-- a member that joined our blitz take since the last tick, or nil. bbk and
-- bwl go out on change and on a 300-tick heartbeat, so a member that joined
-- after our last send heard nothing until the heartbeat: it acted on no
-- blocker square / no shield walls for up to 300 ticks, past the whole GO
-- hold (bug fix 2026-12-08). The caller resends our current payloads.
-- Members as M.members reads them (soldiers past "nego"). The seen set is
-- per take: a new target pill starts it again. Off a blitz = nil, cleared.
function M.new_member(state, info, now)
  local g = state.goal
  if not (g and g.kind == "attack_pill" and g._blitz and g.target_id and g.mx and g.my) then
    state._bbk_seen = nil
    return nil
  end
  local pid = g.target_id
  local prev = state._bbk_seen
  if prev and prev.pid ~= pid then prev = nil end
  local cur = { pid = pid, pns = {} }
  local joined = nil
  for _, m in ipairs(M.members(state, info, now, pid, g.mx, g.my)) do
    cur.pns[m.pn] = true
    if joined == nil and not (prev and prev.pns[m.pn]) then joined = m.pn end
  end
  state._bbk_seen = cur
  return joined
end

-- init.lua, the bbk send (C.BLITZ_BLOCKER_PILL on): on a change (a new
-- state or the clear), then 3 more times 5 ticks apart (review round 2);
-- on a 300-tick heartbeat; and (bug fix 2026-12-08) when a member joined
-- (joined = its player number, M.new_member) while we hold a payload: it
-- goes out at once (next tick if the chat slot is busy), then 3 more
-- times like a change. try_send(msg, dest) -> true when sent.
-- Returns the message sent, or nil.
function M.tx(state, now, joined, try_send)
  local _bbk = M.tx_payload(state)
  if joined ~= nil and _bbk ~= nil then state._bbk_join_send = joined end
  if _bbk == nil then state._bbk_join_send = nil end
  local join = state._bbk_join_send
  local msg
  if _bbk ~= state._last_bbk_sent then
    msg = _bbk and ("/info bbk " .. _bbk) or (state._last_bbk_sent and "/info bbk")
  elseif join
      or (_bbk and (now - (state._last_bbk_tick or -100000)) >= ally_state.HS_HEARTBEAT_TICKS)
      or ((state._bbk_resend or 0) > 0 and now - (state._last_bbk_tick or 0) >= 5) then
    msg = _bbk and ("/info bbk " .. _bbk) or "/info bbk"
  end
  if msg and try_send(msg, 0) then
    if _bbk ~= state._last_bbk_sent or join then
      state._bbk_resend = 3
    elseif (state._bbk_resend or 0) > 0 then
      state._bbk_resend = state._bbk_resend - 1
    end
    state._bbk_join_send = nil
    state._last_bbk_sent = _bbk
    state._last_bbk_tick = now
    print2(string.format("BLITZ_TX bbk t=%d %s%s", now, msg,
      join and string.format(" (joined p%d)", join) or ""))
    return msg
  end
  return nil
end

-- attack.lua, at every GO commit (commit_fire and the early GO en route):
-- a blocker whose order has not gone out (plan, start) is cancelled.
-- Review round 3: the early GO en route skipped this; one helper for both.
-- Review round 4 (finding 3): a start whose order went out (sent_tick) is
-- a build: the man reads as in the tank for 1-2 ticks after the order, but
-- the pill goes up anyway. It is kept, and pre_decide turns it to build.
function M.on_commit(goal, info, now)
  local bk = goal._bbk
  if bk and bk.phase ~= "build" and bk.phase ~= "built" and bk.phase ~= "cancel"
     and bk.phase ~= "none" and not (bk.phase == "start" and bk.sent_tick) then
    bk.phase = "cancel"
    print2(string.format("BLITZ_BLOCKER t=%d pn=%s sq=(%s,%s) cancel why=go_commit",
      now, tostring(info.player_number), tostring(bk.mx or "-"), tostring(bk.my or "-")))
  end
end

-- attack.lua reset_to_plan_position: a new spot makes the blocker record
-- stale. Andrew, 2026-12-08: several blockers per take are OK. The record
-- from the old spot (plan, start, build, built or cancel) is cleared, so a
-- member that still carries a pill can plan and build a fresh blocker at
-- its new standoff. A pill already built at the old spot stays where it is
-- (it is only no longer our cover). The GO-hold budget stays per take:
-- _bbk_hold_since and _bbk_hold_over are kept, so a second blocker never
-- adds a second C.BLITZ_BLOCKER_TIMEOUT_TICKS hold (hold_left reads the
-- time already held, 0 once the hold is over).
-- Waste fix 2026-12-08 (arena A take 1, t=336): a record whose build order
-- is out (build, or start with sent_tick) is KEPT. The brain cannot recall
-- the man, so the pill goes up anyway; dropped, it went up unknown to us
-- (no bbk broadcast, no cover, our new spot rejected on it). Kept, it is
-- followed to built (pre_decide / follow_build). Since review round 4
-- (finding 11) and round 5 (finding 6) it is off_spot: not our cover, not
-- our own square for the GO margin and not on bbk before GO (after GO a
-- "b" / "d" stays on the air for the quick repair). A start not yet sent
-- (no pill coming) is dropped as before.
function M.on_replan(goal, now)
  local bk = goal._bbk
  if bk and bk.mx and (bk.phase == "build" or (bk.phase == "start" and bk.sent_tick)) then
    -- Review round 4 (finding 11): the square was picked for the OLD
    -- standoff, so it is not our cover at the new one. off_spot: it does
    -- not set goal._bbk_cover when built, does not hold GO, and once built
    -- M.update drops it so a fresh blocker can be planned.
    bk.off_spot = true
    goal._bbk_cover = nil
    log({ _bbk_pn = bk.pn }, bk, now or 0, "wait", "replan keep " .. bk.phase)
    goal._bbk_ally_key = nil
    return
  end
  if bk and bk.mx and (bk.phase == "build" or bk.phase == "built") then
    -- Arena fix 2026-12-08 (bug 2): log it, so a pill that goes up after
    -- the replan is not left unexplained.
    log({ _bbk_pn = bk.pn }, bk, now or 0, "cancel", "replan " .. bk.phase)
  end
  goal._bbk          = nil
  goal._bbk_cover    = nil
  goal._bbk_ally_key = nil
end

-- attack.lua PP_HOLD_LGM (waste fix 2026-12-08, arena A take 1): true while
-- our man is out on this take's blocker job (the build order went out, he
-- has not come back). plan_position then does not wait for him: the tank
-- goes and the engine walks him back to it (see the header). The hold held
-- the tank ~490 ticks after a replan. goal._bbk_job_out (the order tick)
-- lives on the goal, not the record, so a replan does not lose it. It
-- clears once the man is back in the tank (or dead), 2 ticks after the
-- order at the earliest (the man leaves the tick after it).
function M.man_on_job(goal, info, now)
  local t = goal and goal._bbk_job_out
  if not t then return false end
  local ms = info and info.man_status
  if ms == C.LGM_INTANK or ms == C.LGM_DEAD then
    if (now or 0) - t > 2 then goal._bbk_job_out = nil end
    return false
  end
  return true
end

-- attack.lua blitz_go_margin: the packed key of our own blocker square
-- while its pill is ours to place (start, build) or up as our cover
-- (built with goal._bbk_cover, as before), or nil. The square sits next to our line by design (our aim was
-- picked with it in place), so the margin test leaves it out. Arena fix
-- 2026-12-08 (bug 1): a pending square (start / build) counts too, not only
-- a built one; it failed our own GO margin at the hold timeout (A job 2:
-- kind=pill_pending off=0.000 -> plan_position, 318 ticks lost).
function M.own_square_key(goal)
  local bk = goal._bbk
  -- Review round 5 (finding 6): an off_spot record (kept over a replan) was
  -- picked for the old standoff; it is not by our line, so the margin
  -- test counts it like any other square.
  if bk and bk.off_spot then return nil end
  if bk and bk.mx and (bk.phase == "start" or bk.phase == "build"
                       or (bk.phase == "built" and goal._bbk_cover)) then
    return bk.my * 256 + bk.mx
  end
  return nil
end

-- C.BLITZ_BLOCKER_QUICK_REPAIR (quick_repair.lua pick_blocker): true when
-- our own man built a blocker pill on (mx, my) for this take's target.
function M.own_built_square(goal, mx, my)
  local mk = goal and goal._bbk_marks
  return mk ~= nil and goal.target_id ~= nil and mk[my * 256 + mx] == goal.target_id
end

-- C.BLITZ_BLOCKER_QUICK_REPAIR: true when an ally's bbk broadcast names
-- (mx, my) as its blocker on this take's target, being built ("b") or
-- built ("d"). That ally's man built it, so the quick repair is its own.
function M.ally_built_square(goal, info, mx, my, now)
  local tid = goal and goal.target_id
  if not tid then return false end
  local me = info and info.player_number
  for pn in pairs(rx) do
    local pay = rx_live(pn, now)
    if pn ~= me and pay then
      local pid, bmx, bmy, st = M.parse(pay)
      if pid == tid and bmx == mx and bmy == my and (st == "b" or st == "d") then
        return true
      end
    end
  end
  return false
end

-- squad.lua arbitration: the packed key of soldier pn's own blocker square
-- on pill pid from its bbk broadcast ("p", "b" or "d"), or nil. Bug 7
-- (arena smoke4_C t=3064): the commander rejected the soldier's spot every
-- tick for the soldier's own pending blocker, which by design sits on the
-- soldier's centre line (its aim is a corner off the square).
function M.ally_square_key(pn, pid, now)
  local bpid, mx, my, st = M.parse(rx_live(pn, now))
  if bpid and bpid == pid and st ~= "c" then return my * 256 + mx end
  return nil
end

-- Commander, at a GO verdict: true = hold GO this tick. Holds while a
-- member's blocker (ours or an ally's) is starting or building, up to
-- C.BLITZ_BLOCKER_TIMEOUT_TICKS from the first held GO. On timeout the hold
-- ends for this take and our own pending blocker is cancelled.
-- Review round 2 (2026-12-08): a planned blocker holds only when it can be
-- up inside the time left (timeout - held so far):
--   ours (plan):  max(eta_last, man + build) <= left
--   an ally ("p", plan or start; its ETA is not sent): man + build <= left,
--     man = the walk from its tank (when we see it) to the square, else 0.
-- Ours in build, ours in start with the order out, and an ally's "b",
-- hold as before.
-- Arena fix 2026-12-08 (bug 3): ours in start with no order out yet holds
-- only when man + build <= left, the same rule as a plan; else it is
-- cancelled (why=no_time) and does not hold.
function M.go_hold(state, world, info, goal, pmx, pmy, now)
  if goal._bbk_hold_over then return false end
  state._bbk_pn = info.player_number
  local pid = goal.target_id
  local holders = {}
  local bk = goal._bbk
  local build = C.LGM_BUILD_TIME or 20
  local left = hold_left(goal, now)
  if bk and bk.mx and bk.phase == "start" and not bk.sent_tick
     and (bk.man or 0) + build > left then
    bk.phase = "cancel"
    log(state, bk, now, "cancel", string.format("no_time need=%d left=%d", (bk.man or 0) + build, left))
  end
  if bk and bk.mx and (bk.phase == "start" or bk.phase == "build") and not bk.off_spot then
    holders[#holders + 1] = "self"
  elseif bk and bk.mx and bk.phase == "plan" then
    local man = bk.man or (info.tankx and M.man_ticks(info.tankx / 256.0, info.tanky / 256.0, bk.mx, bk.my)) or 0
    if math.max(bk.eta_last or 0, man + build) <= left then holders[#holders + 1] = "self" end
  end
  local ally_built = false
  for _, m in ipairs(M.members(state, info, now, pid, pmx, pmy)) do
    local bpid, mx, my, st = M.parse(m.bbk)
    if bpid == pid and st == "d" then ally_built = true end
    if bpid == pid and st == "b" then
      holders[#holders + 1] = "p" .. m.pn
    elseif bpid == pid and st == "p" then
      local man = m.pos_fx and M.man_ticks(m.pos_fx, m.pos_fy, mx, my) or 0
      if man + build <= left then holders[#holders + 1] = "p" .. m.pn end
    end
  end
  if #holders == 0 then
    if goal._bbk_hold_since then
      goal._bbk_hold_over = true
      -- Review round 3: "built" only when a blocker is up; else the hold
      -- ended because a plan can no longer be up in time, or was cancelled.
      local up = (bk and bk.phase == "built") or ally_built
      log(state, bk, now, up and "built" or "release", string.format("go_release held=%d own=%s",
        now - goal._bbk_hold_since, tostring(bk and bk.phase or "-")))
    end
    return false
  end
  local timeout = C.BLITZ_BLOCKER_TIMEOUT_TICKS or 100
  if not goal._bbk_hold_since then
    goal._bbk_hold_since = now
    log(state, bk, now, "wait", "go_hold " .. table.concat(holders, ","))
  end
  if now - goal._bbk_hold_since >= timeout then
    goal._bbk_hold_over = true
    -- Review round 4 (finding 3): a start with sent_tick is a build (the
    -- order is out), so it is not cancelled.
    if bk and bk.phase ~= "build" and bk.phase ~= "built"
       and not (bk.phase == "start" and bk.sent_tick) then
      bk.phase = "cancel"
    end
    log(state, bk, now, "timeout", string.format("held=%d %s", now - goal._bbk_hold_since,
      table.concat(holders, ",")))
    return false
  end
  return true
end

return M
