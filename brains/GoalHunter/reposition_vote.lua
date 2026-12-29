-- =============================================================================
-- reposition_vote.lua — team-consensus gate for pill repositioning
-- =============================================================================
-- A back pill is only relocated after a TEAM VOTE passes. Each bot scores its
-- own best reposition candidate every replan (goals.lua eval_reposition_pill,
-- exported on state._repo_candidate). When a bot is eligible it OPENS a vote
-- (broadcasts /info rvo); allies cast YES/NO (/info rvy|rvn); after a short
-- window the initiator resolves: silence = abstain = YES, ANY no blocks. On a
-- PASS the initiator is approved to carry the move out via the normal
-- capture_pill + reposition_shoot mechanic (goals gates the actionable goal on
-- state._repo_approved_pid).
--
-- Allies vote NO when (any of):
--   * a HUMAN player is on our team and
--     REPOSITION_DISABLE_WITH_HUMAN_ALLIES is on (human_allies) — the whole
--     mechanic is off in mixed teams; also blocks the OPEN gate and
--     eval_reposition_pill's candidate
--   * the pill is in use as a take blocker (_in_use)
--   * they remember a reposition EXECUTING within the last ~30s (one move
--     per RECENT_MEMORY window; urgent negative-score proposals exempt);
--     any FAILED vote additionally holds all proposals ~30s (FAIL_COOLDOWN)
--   * the pill was PLACED less than PILL_JUST_BUILT_TICKS ago (just_built) —
--     a pill built a minute ago doesn't get moved again
--   * a HUMAN team-mate placed the pill less than REPOS_HUMAN_PLACED_HOLD_TICKS
--     ago (human_placed)
--   * ANY enemy tank is within 15 tiles AND nothing else covers the pill
--   * the pill IS covered by >=1 pill but ANY enemy tank is within 10 tiles
--   * they have a strictly better (lower-cost) reposition candidate of their own
--
-- Both proximity gates trip on a single enemy tank, but LOCAL STRENGTH relaxes
-- them on a ladder. Count allied and enemy tanks within the gate's BASE range
-- of the pill, with the voter counting ITSELF when its own tank is in there:
--   * allies >  enemies      → gate range shrinks x REPOSITION_STALE_RANGE_SCALE
--   * allies >= 2 * enemies  → the distance gates are SKIPPED entirely
-- Equal numbers buys nothing. Only the two distance gates are affected — a
-- skip never bypasses blocker / just_built / recent_repo / better_candidate.
--
-- STALENESS independently shrinks the range by the same 0.8: when the team's
-- last actual reposition is older than REPOSITION_STALE_TICKS (or never
-- happened at all), a frozen back line should get braver about approving a
-- move. Staleness and strength do NOT stack — the scale floors at a single 0.8
-- application, so stale AND allies together is still 0.8, never 0.64.
--
-- All wire traffic rides init.lua's comms batcher (state._repo_outbox drained
-- there). Inbound verbs are parsed in comms.lua onto state._repo_rx_*.
-- =============================================================================

local C          = require("constants")
local viz        = require("viz")
local print2     = require("print2")
local ally_state = require("ally_state")
local bit        = require("bitcompat")
local U          = require("util")

local M = {}

-- Human allies on our team, as a COUNT, but 0 whenever the policy flag is off.
-- One place decides "is repositioning human-blocked right now", and it returns
-- a number so the ballot line can say how many were seen. See
-- util.human_ally_count for why the detection needs no join-lag grace.
-- `state` is optional: the chat command `reposition on` / `reposition off`
-- (bot commands, stage 2) sets a team-wide flag on state._repo_override that
-- overrides the constant for this game. nil there = no override.
local function human_ally_block(info, state)
  local ov = state and state._repo_override
  if ov ~= nil then
    if ov then return 0 end              -- "reposition on": never blocked
    return U.human_ally_count(info)      -- "reposition off": blocked as usual
  end
  if not C.REPOSITION_DISABLE_WITH_HUMAN_ALLIES then return 0 end
  return U.human_ally_count(info)
end

local function tdist(ax, ay, bx, by)
  local dx, dy = ax - bx, ay - by
  return math.sqrt(dx * dx + dy * dy)
end

-- C.REPOS_NEED_TREES (bug fix, Andrew, 2026-12-20): trees the mover needs
-- to place what a reposition picks up: PILL_PLACE_TREE_COST, x2 while a
-- REPOSITION_DOUBLE pair runs (`pair` true, or state._repo_dbl set).
-- Returns short (true = not enough), have, need. Knob off: never short.
function M.trees_need(state, info, pair)
  local have = info.trees or 0
  local need = C.PILL_PLACE_TREE_COST or 4
  if pair or (C.REPOSITION_DOUBLE == true and state._repo_dbl) then need = 2 * need end
  if not C.REPOS_NEED_TREES then return false, have, need end
  return have < need, have, need
end

-- Can THIS bot actually carry a reposition out RIGHT NOW? Mirrors the carry
-- rejects in goals.eval_reposition_pill, but evaluated fresh every tick (the
-- position scan that built the candidate only runs ~every 50t on a quiet tick).
local function can_carry_now(state, info)
  -- C.REPOSITION_DOUBLE: pill 2 of a passed pair (phase "p2", pill 1 in
  -- hand) needs only shells for pill 2's health, and the per-bot cooldown
  -- (stamped when the pill 1 goal ended) does not hold it.
  local dbl = C.REPOSITION_DOUBLE == true and state._repo_dbl
  local p2  = dbl and dbl.phase == "p2"
  -- One carried pill (the PLACE_HOLD_UTIL utility reserve) must NOT lock the
  -- bot out of repositioning: the engine multi-carries fine and the swap
  -- returns to one carried after the re-drop. Requiring 0 made any bot
  -- holding a reserve permanently unable to propose OR execute — with the
  -- whole team holding reserves the system went silent while negative-score
  -- pills sat unmoved (20260703_233224 t~73257). Two+ carried = hands full.
  if (info.carried_pills or 0) >= 2 then return false end
  if info.man_status ~= C.LGM_INTANK then return false end
  if info.inboat then return false end
  if p2 then
    if (info.shells or 0) < (dbl.p2hp or C.PILL_REPOSITION_MIN_SHELLS or 15) then return false end
  elseif (info.shells or 0) < (C.PILL_REPOSITION_MIN_SHELLS or 15) then return false end
  if state.phase == "opening" and not C.PILL_REPOSITION_IN_OPENING then return false end
  -- C.REPOS_NEED_TREES: no trees to place the pill = cannot carry it out.
  if M.trees_need(state, info) then return false end
  if not p2 and state._reposition_cooldown_tick
     and (state.tick or 0) - state._reposition_cooldown_tick < (C.PILL_REPOSITION_COOLDOWN_TICKS or 0) then
    return false
  end
  return true
end

-- C.REPOS_DEAD_PILL_PICKUP (bug fix, Andrew, 2026-12-05; debug session
-- 20261205_213607_3_shakedown_bcb bot1 t=52618): the committed reposition
-- pill (the approval: a single move, or REPOSITION_DOUBLE pill 2 after
-- dbl_go_p2) needs no shells to finish. Returns pid, pill, why, in_flight
-- when the pill is on the ground and either dead ("dead") or alive with
-- our in-flight shells >= its health at 0 shells ("kill_shell_in_flight").
-- nil otherwise. The approval, not state.goal, names the target, so the
-- answer holds on the tick the goal is cleared. init.lua keeps the capture
-- goal valid with it; goals.lua's reposition pool lifts its shell gates.
-- Logs REPOS_DEAD_PICKUP once per pill and why.
function M.dead_pickup(state, world, info)
  if not C.REPOS_DEAD_PILL_PICKUP then return nil end
  local pid = state._repo_approved_pid
  if not pid then
    state._repos_dpu_key = nil
    return nil
  end
  local p = world and world.pills and world.pills[pid]
  if not p or p.in_tank or p.owner == "hostile" then return nil end
  local hp = p.health or 0
  local why, n = nil, 0
  if hp <= 0 then
    why = "dead"
  elseif p.owner == "friendly" and (info.shells or 0) <= 0 then
    n = require("shot_tracker").in_flight_count()
    if n >= hp then why = "kill_shell_in_flight" end
  end
  if not why then return nil end
  local key = pid .. ":" .. why
  if state._repos_dpu_key ~= key then
    state._repos_dpu_key = key
    print2(string.format("REPOS_DEAD_PICKUP t=%d pill#%d@(%d,%d) why=%s hp=%d shells=%d in_flight=%d goal=%s",
           state.tick or 0, pid, p.mx or -1, p.my or -1, why, hp, info.shells or 0, n,
           tostring(state.goal and state.goal.kind)))
  end
  return pid, p, why, n
end

-- ── C.REPOSITION_DOUBLE (Andrew, 2026-12-05) ─────────────────────────────
-- state._repo_dbl = the passed pair we carry out (nil = none):
--   p1, p2 (pill ids), p2mx/p2my, p2hp, carried0 (carried at the vote),
--   phase: "p1"     approval = p1; shoot it down (the normal single move)
--          "pickup" p1 consumed (rvx sent); wait until it is in our tank
--          "refuel" shells < p2 health: the refuel step at a usable base
--                   (attack.gpb_base), state.goal = d.fg (_repo_dbl = true)
--          "p2"     approval = p2; shoot it down; consumed -> pair done
--   t (phase start tick), base_id, fg (the refuel step goal).
-- Placement holds while phase is pickup / refuel / p2 (goals.lua), so both
-- pills are placed after pill 2 is in the tank.
local DBL_CORE = { kind = true, mx = true, my = true, wx = true, wy = true, target_id = true }

local function dbl_log(now, d, what)
  print2(string.format("REPO_DOUBLE t=%d pill#%s+#%s %s", now, tostring(d.p1), tostring(d.p2), what))
end

-- Ends the pair early: pill 2's approval (if held) and its guard go; a
-- refuel step still running becomes a plain refuel. Pill 1 (if it is in our
-- tank) is placed by the normal strategic placement.
local function dbl_release(state, world, now, why)
  local d = state._repo_dbl
  if not d then return end
  dbl_log(now, d, string.format("release why=%s phase=%s", why, tostring(d.phase)))
  if state._repo_approved_pid ~= nil and state._repo_approved_pid == d.p2 then
    state._repo_approved_pid  = nil
    state._repo_approved_used = nil
    local p = world and world.pills and world.pills[d.p2]
    if p and p.mx and state._repos_guard then state._repos_guard[p.my * 256 + p.mx] = nil end
  end
  local g = state.goal
  if g and g._repo_dbl then g._repo_dbl = nil; g._repo_dbl_sh = nil end
  state._repo_dbl = nil
end

-- Pill 2's turn: the vote's approval moves to pill 2 (fresh TTL); goals.lua
-- forces pill 2 as the reposition pill and bids it at the lock cost.
local function dbl_go_p2(state, now)
  local d = state._repo_dbl
  d.phase, d.t = "p2", now
  state._repo_approved_pid  = d.p2
  state._repo_approved_tick = now
  state._repo_approved_used = 0
  state._force_replan_reason = "repo_double"
  dbl_log(now, d, "step=p2")
end

-- The refuel step: state.goal becomes refuel_at_base at base b (in place
-- when the goal is pill 1's capture or "none", as GET_PILL_BLOCKERS does).
-- init.lua's refuel block fills to g._repo_dbl_sh (attack.gpb_refuel_shells)
-- and ends the step through attack.gpb_end; attack.gpb_hold keeps it.
local function dbl_refuel_go(state, info, now, bid, b, why)
  local d = state._repo_dbl
  local g = state.goal
  if g and (g.kind == "none" or (g.kind == "capture_pill" and g.target_id == d.p1)) then
    for k in pairs(g) do
      if not DBL_CORE[k] then g[k] = nil end
    end
  else
    g = {}
    state.goal = g
  end
  g.kind      = "refuel_at_base"
  g.mx, g.my  = b.mx, b.my
  g.wx, g.wy  = U.m2w(b.mx), U.m2w(b.my)
  g.target_id = bid
  g._repo_dbl    = true
  g._repo_dbl_sh = C.TANK_FULL_SHELLS or 40
  state.goal_set_tick = now
  d.phase, d.t, d.fg, d.base_id = "refuel", now, g, bid
  dbl_log(now, d, string.format("step=refuel base=#%s why=%s shells=%d p2hp=%d",
          tostring(bid), why, info.shells or 0, d.p2hp or 0))
end

-- Each tick (M.update, after the approval watch): moves the pair along.
local function dbl_tick(state, world, info, now)
  local d = state._repo_dbl
  if not d then return end
  if C.REPOSITION_DOUBLE ~= true then dbl_release(state, world, now, "knob_off"); return end
  -- C.REPOS_NEED_TREES: too few trees for both places (the builder spent
  -- some): end the pair, so pill 1 is placed alone (pill 2 is not taken).
  if M.trees_need(state, info, true) then dbl_release(state, world, now, "no_trees"); return end
  local carried = info.carried_pills or 0
  if d.phase == "p1" then
    if state._repo_approved_pid ~= d.p1 then dbl_release(state, world, now, "p1_lost") end
    return
  end
  local p2 = world.pills and world.pills[d.p2]
  if d.phase == "p2" then
    if state._repo_approved_pid ~= d.p2 then dbl_release(state, world, now, "p2_lost"); return end
    if carried <= d.carried0 then dbl_release(state, world, now, "pill1_not_carried"); return end
    if not (p2 and p2.owner == "friendly") then dbl_release(state, world, now, "p2_gone"); return end
    d.p2hp = p2.health or 0
    return
  end
  if not (p2 and p2.owner == "friendly" and (p2.health or 0) > 0 and not p2.in_tank
          and not p2._in_use and not p2._take_pend) then
    dbl_release(state, world, now, "p2_gone")
    return
  end
  d.p2hp = p2.health or 0
  local shells = info.shells or 0
  if d.phase == "pickup" then
    if carried > d.carried0 then
      if shells >= d.p2hp then
        dbl_go_p2(state, now)
        return
      end
      local tmx, tmy = bit.rshift(info.tankx or 0, 8), bit.rshift(info.tanky or 0, 8)
      local bid, b = require("attack").gpb_base(state, world, info, now, tmx, tmy,
                                                p2.mx, p2.my, d.p2hp - shells)
      if bid then
        dbl_refuel_go(state, info, now, bid, b, "shells")
      else
        dbl_release(state, world, now, "shells/" .. tostring(b))
      end
    elseif now - d.t > (C.PILL_REPOSITION_LOCK_TICKS or 750) then
      dbl_release(state, world, now, "pickup_timeout")
    end
    return
  end
  if d.phase == "refuel" then
    if carried <= d.carried0 then dbl_release(state, world, now, "pill1_not_carried"); return end
    local g = state.goal
    local step_on = g ~= nil and g == d.fg and g._repo_dbl and g.kind == "refuel_at_base"
    if step_on and shells >= (g._repo_dbl_sh or 40) then
      -- full: the step ends here (init.lua's refuel release may end it first,
      -- through attack.gpb_end)
      for k in pairs(g) do
        if not DBL_CORE[k] then g[k] = nil end
      end
      g.kind, g.mx, g.my, g.wx, g.wy, g.target_id = "none", 0, 0, 0, 0, nil
      step_on = false
    end
    if not step_on and shells >= d.p2hp then
      dbl_go_p2(state, now)
    elseif now - d.t > (C.GPB_REFUEL_TIMEOUT_TICKS or 3000) then
      if shells >= d.p2hp then dbl_go_p2(state, now)
      else dbl_release(state, world, now, "refuel_timeout") end
    end
  end
end

-- C.REPOSITION_DOUBLE: the 2nd pill for a vote on cand (our won bid), own
-- view only. Checks in order: pair-wide back surplus >= 2 ("low_surplus"),
-- front missing not exactly 1 ("front": >= 2 fills two front slots, <= 0
-- is the single's rule, which has no front test, applied for 2), 0 carried
-- ("carry"); then each other candidate of the cached scan (eligible as the
-- 1st is: back, not just built, not ally-claimed, alive, not in use), best
-- score first: not vetoed on a recent pair vote ("vote"), not guard-marked
-- ("guard"), within REPOSITION_DOUBLE_RANGE of pill 1 ("range"), shells for
-- both pills or a usable base (attack.gpb_base) with trip pill 1 -> base ->
-- pill 2 <= GPB_TWO_REFUEL_TRIP_TILES ("shells/<why>").
-- Returns pick (pid2, mx2, my2, hp2, d, plan, base_id, trip) or nil, then
-- why ("ok" or the reason) and r (log fields; r.rej = rejected candidates).
function M.double_pick(state, world, info, now, cand)
  local sc = state._repo_score
  local r = { rej = {} }
  local counts  = (sc and sc.counts) or {}
  local targets = (sc and sc.targets) or {}
  r.back_s  = (counts.back or 0) - (targets.back or 0)
  r.front_m = (targets.front or 0) - (counts.front or 0)
  r.carried = info.carried_pills or 0
  r.shells  = info.shells or 0
  local veto = state._repo_dbl_veto
  if veto and now - veto.tick >= (C.REPOSITION_VOTE_FAIL_COOLDOWN or 1500) then
    state._repo_dbl_veto = nil
    veto = nil
  end
  if not sc then return nil, "no_scan", r end
  if veto and veto.p1 == cand.pid then return nil, "vote", r end
  if r.back_s < 2 then return nil, "low_surplus", r end
  -- C.REPOSITION_FRONT_ISOLATED: a pair is two BACK pills; an isolated front
  -- pick goes alone.
  if cand.front_iso then return nil, "front_iso", r end
  if r.front_m == 1 then return nil, "front", r end
  if r.carried ~= 0 then return nil, "carry", r end
  -- C.REPOS_NEED_TREES: wood for both places, else the move goes alone.
  local tshort, thave = M.trees_need(state, info, true)
  r.trees = thave
  if tshort then return nil, "trees", r end
  local p1 = world.pills[cand.pid]
  if not p1 then return nil, "pill1", r end
  local p1hp  = p1.health or 0
  local range = C.REPOSITION_DOUBLE_RANGE or 10
  local guard = state._repos_guard
  local why   = "none"
  for _, c in ipairs(sc.cands or {}) do
    local lp = world.pills[c.pid]
    if c.pid ~= cand.pid and c.eligible and not c.front_iso and lp and (lp.health or 0) > 0 and not lp.in_tank
       and not lp._in_use and not lp._take_pend then
      local cwhy, pick
      local d = tdist(p1.mx, p1.my, lp.mx, lp.my)
      if veto and veto.p2 == c.pid then
        cwhy = "vote"
      elseif guard and (guard[lp.my * 256 + lp.mx] or 0) > now then
        cwhy = "guard"
      elseif d > range then
        cwhy = string.format("range(%.1f)", d)
      else
        local hp2 = lp.health or 0
        if r.shells >= p1hp + hp2 then
          pick = { pid2 = c.pid, mx2 = lp.mx, my2 = lp.my, hp2 = hp2, d = d, plan = "straight" }
        else
          local bid, b, trip = require("attack").gpb_base(state, world, info, now,
                                 p1.mx, p1.my, lp.mx, lp.my, hp2 - math.max(0, r.shells - p1hp))
          if not bid then
            cwhy = "shells/" .. tostring(b)
          elseif trip > (C.GPB_TWO_REFUEL_TRIP_TILES or 40) then
            cwhy = string.format("shells/trip(%.1f)", trip)
          else
            pick = { pid2 = c.pid, mx2 = lp.mx, my2 = lp.my, hp2 = hp2, d = d, plan = "refuel",
                     base_id = bid, trip = trip }
          end
        end
      end
      if pick then pick.hp1 = p1hp; return pick, "ok", r end
      -- why: the first reject inside the range; "range" only when every
      -- candidate is out of range.
      local cw = cwhy:match("^[%a_]+") or cwhy
      if why == "none" or (why == "range" and cw ~= "range") then why = cw end
      r.rej[#r.rej + 1] = "#" .. tostring(c.pid) .. ":" .. cwhy
    end
  end
  return nil, why, r
end

-- REPO_DOUBLE: one line per pair decision at an OPEN.
local function dbl_pick_log(now, cand, pk, why, r)
  local rej = (#r.rej > 0) and table.concat(r.rej, ",") or "-"
  if pk then
    print2(string.format(
      "REPO_DOUBLE t=%d pill#%d+#%d pick d=%.1f plan=%s base=#%s trip=%s back_surplus=%d front_missing=%d carried=%d shells=%d need=%d rej=%s",
      now, cand.pid, pk.pid2, pk.d, pk.plan, tostring(pk.base_id or "-"),
      pk.trip and string.format("%.1f", pk.trip) or "-", r.back_s, r.front_m, r.carried, r.shells,
      pk.hp1 + pk.hp2, rej))
  else
    print2(string.format(
      "REPO_DOUBLE t=%d pill#%d single why=%s back_surplus=%s front_missing=%s carried=%d shells=%d rej=%s",
      now, cand.pid, tostring(why), tostring(r.back_s), tostring(r.front_m), r.carried, r.shells, rej))
  end
end

-- Friendly DEPLOYED pills (health>0) within fire range of (mx,my), excluding pid.
local function covering_pills(world, pid, mx, my)
  local n = 0
  local R = C.PILL_FIRE_RANGE or 7
  for id, p in pairs(world.pills) do
    if id ~= pid and p.owner == "friendly" and (p.health or 0) > 0
       and not p.in_tank and tdist(mx, my, p.mx, p.my) <= R then
      n = n + 1
    end
  end
  return n
end

-- Tank census within R tiles of (mx,my): how many ENEMY tanks and how many
-- ALLIED tanks (us excluded) are sitting on the pill right now.
--
-- Enemies come from perc.enemy_tanks (real sightings only — ghosts live in a
-- separate list). Allies come straight from info.objects' tank entries with the
-- hostility bit clear, the same signal defend_pill's well-defended gate uses:
-- there is no perception list of allied tank POSITIONS, and ally_state's
-- broadcast mx/my is the ally's GOAL TARGET, not where its tank is. The engine
-- never puts our own tank in info.objects (players.c playersGetBrainTanksInRect
-- skips count == my player number), and the idnum test below is a belt-and-
-- braces second exclusion in case that ever changes.
local function tanks_near(state, info, mx, my, R)
  local n_enemy, n_ally = 0, 0
  local ets = state.perc and state.perc.enemy_tanks
  if ets then
    for _, et in ipairs(ets) do
      if et.mx and et.my and tdist(mx, my, et.mx, et.my) <= R then
        n_enemy = n_enemy + 1
      end
    end
  end
  local self_pn = info and info.player_number
  for _, ob in ipairs((info and info.objects) or {}) do
    if ob.type == OBJECT_TANK
       and bit.band(ob.info, OBJECT_HOSTILE) == 0
       and ob.idnum ~= self_pn then
      local amx = bit.rshift(ob.x, 8)
      local amy = bit.rshift(ob.y, 8)
      if tdist(mx, my, amx, amy) <= R then n_ally = n_ally + 1 end
    end
  end
  return n_enemy, n_ally
end

-- Range table for a proximity gate whose BASE range is `base` tiles: the
-- effective range plus every factor that produced it (for the ballot log).
--
-- Local strength around the pill relaxes the gates on a LADDER, measured at the
-- BASE range with the voter counted on its own side:
--   * allies >  enemies        → ranges x REPOSITION_STALE_RANGE_SCALE (0.8)
--   * allies >= 2 * enemies    → the distance gates are SKIPPED outright
-- (and >=2x implies >, so the skip tier always carries the scale flag too).
-- Equal numbers is not "more": 1v1 buys nothing. Holding the ground around the
-- pill is what earns the shorter leash, and holding it 2:1 means enemy presence
-- is no reason to veto at all — the team can cover the pill's downtime.
--
-- Staleness is a separate, independent reason to shrink the range, worth the
-- SAME scale, and the two do NOT compound — the floor is one application, so
-- stale+allies is 0.8 rather than 0.64:
--   * stale  — no team reposition within REPOSITION_STALE_TICKS (or ever)
--
-- Self-counting is the exact inverse of tanks_near's exclusion: the engine
-- never puts our own tank in info.objects (players.c skips our player number),
-- so tanks_near can't see us and we add ourselves here from info.tankx/tanky.
-- Both halves are needed — tanks_near must keep excluding us so a duplicate
-- object entry can never double-count the voter.
--
-- Both censuses are taken at the BASE range on purpose: the discount is earned
-- by the balance of force in the gate's natural reach, not inside the shrunken
-- circle the discount itself produces (which would be circular).
local function gate_range(state, info, mx, my, base, now)
  local last  = state._repo_last_seen_tick
  local stale = (not last) or (now - last) >= (C.REPOSITION_STALE_TICKS or 3000)
  local n_enemy_base, n_ally = tanks_near(state, info, mx, my, base)
  local self_in = false
  if info and info.tankx and info.tanky then
    local smx = bit.rshift(info.tankx, 8)
    local smy = bit.rshift(info.tanky, 8)
    if tdist(mx, my, smx, smy) <= base then
      self_in = true
      n_ally  = n_ally + 1
    end
  end
  local allies = n_ally > n_enemy_base
  -- 2:1 or better = skip the distance gates entirely. n_ally >= 1 keeps the
  -- degenerate 0 vs 0 case (nobody anywhere near the pill) off the skip path —
  -- it can't trip a gate anyway, and leaving it on the normal path keeps the
  -- ballot line reporting a real range instead of a meaningless "skip".
  local skip   = n_ally >= 1 and n_ally >= 2 * n_enemy_base
  local scale  = (stale or allies) and (C.REPOSITION_STALE_RANGE_SCALE or 0.8) or 1.0
  return { R = base * scale, base = base, scale = scale,
           stale = stale, allies = allies, skip = skip,
           na = n_ally, self_in = self_in, neb = n_enemy_base }
end

-- Per-tick: stamp state._repo_enemy_activity[pid] = now whenever a hostile pill
-- is within PILL_RANGE, or a hostile LGM within LGM_RANGE, of a friendly pill.
-- goals.eval_reposition_pill reads this as a DECAYING penalty — repositioning
-- kills the pill temporarily, so it's dangerous while enemies are (or recently
-- were) near. The stamp must run every tick (LGM sightings are transient); the
-- decay window means the penalty lingers ~30s after the enemy leaves.
local function stamp_enemy_activity(state, world, now)
  if not world or not world.pills then return end
  local act = state._repo_enemy_activity or {}
  local PR  = C.PILL_REPOSITION_ENEMY_ACTIVITY_PILL_RANGE or 10
  local LR  = C.PILL_REPOSITION_ENEMY_ACTIVITY_LGM_RANGE or 6
  local elgms = (state.perc and state.perc.enemy_lgms) or {}
  for pid, p in pairs(world.pills) do
    if (p.owner == "friendly" or p.owner == "allied")
       and (p.health or 0) > 0 and not p.in_tank then
      local hot = false
      for _, op in pairs(world.pills) do
        if op.owner == "hostile" and (op.health or 0) > 0
           and tdist(p.mx, p.my, op.mx, op.my) <= PR then hot = true; break end
      end
      if not hot then
        for _, lg in ipairs(elgms) do
          if lg.mx and tdist(p.mx, p.my, lg.mx, lg.my) <= LR then hot = true; break end
        end
      end
      if hot then act[pid] = now end
    end
  end
  -- Prune stale entries (pill went quiet / died) once its penalty has decayed.
  if (now % 250) == 0 then
    local decay = C.PILL_REPOSITION_ENEMY_ACTIVITY_DECAY_TICKS or 1500
    for pid, t in pairs(act) do
      if now - t > decay then act[pid] = nil end
    end
  end
  state._repo_enemy_activity = act
end

-- Is a reposition actually IN FLIGHT for this bot right now?
--
-- In win-then-vote the goal becomes capture_pill+reposition at BID time, before
-- any vote exists — that bid must NOT count as a reposition. It used to: the
-- ally-state broadcast advertised repos=1 for any capture_pill+reposition goal,
-- so the proposal (/info rvo) and the proposer's own repos=1 flag rode the SAME
-- packet; every voter stamped _repo_last_seen_tick from the flag and then vetoed
-- the proposal as recent_repo (now-now = 0) — a guaranteed self-veto.
--
-- In flight means: the team approved THIS pill for us, we're demolishing it, or
-- we're past the shoot-down and carrying/replacing it (goals.lua's
-- "finishing_swap" — the approval is cleared on consumption but the move is very
-- much still happening, and the recent-memory window should time from its END).
-- Per-bot reposition cooldown start (init.lua, every tick). self_repos =
-- M.is_reposition_active for THIS bot. When it goes true -> false our
-- reposition ended: stamp state._reposition_cooldown_tick (goals.lua's
-- "cooldown" reject reads it). C.REPOS_APPROVAL_RESUME: a goal interrupt
-- while the vote approval is still held is a pause, not an end; the
-- stamp waits (state._repo_cd_deferred) until the approval is gone
-- (consumed, expired, switched) without the move resuming.
function M.cooldown_edge(state, self_repos, now)
  if state._self_was_repositioning and not self_repos then
    if C.REPOS_APPROVAL_RESUME and state._repo_approved_pid then
      state._repo_cd_deferred = true
    else
      state._reposition_cooldown_tick = now
    end
  end
  if self_repos then
    state._repo_cd_deferred = nil
  elseif state._repo_cd_deferred and not state._repo_approved_pid then
    state._repo_cd_deferred = nil
    state._reposition_cooldown_tick = now
  end
  state._self_was_repositioning = self_repos
end

-- C.INF_GHOST_STAMP: ghost influence stamps for pills our team picked up.
-- state._inf_ghosts = { [pid] = { mx, my, t0 } } (nil = none live)
-- state._inf_gh_prev = { [pid] = mkey } -- last square of each of our pills
--   seen on the map (any health), so a pickup knows the tile it left.
-- A pill on the map that is ours ("friendly": our own or an ally's
-- deployed pill) and is next seen in a tank as "friendly" (we carry it) or
-- "allied" (an ally carries it) starts a ghost at the tile it left. In a
-- tank as "hostile" (the enemy took it): no ghost, and a live one ends.
-- A ghost ends when that pill is back on the map (placed) or when
-- INF_GHOST_FADE_TICKS have passed. Own-team knowledge only: the pill's
-- owner and in-tank flag, which every player sees.
-- C.INF_GHOST_YIELD (Andrew, 2026-12-12: "the ghost is invalidated if an
-- enemy places a pill inside it"): a hostile pill that appears live on the
-- map (placed, repaired, or first seen) inside the ghost's stamp area
-- (PILL_INFLUENCE_RADIUS round the old tile, as ghost_stamp) after our pill
-- died ends the ghost; if it appears between the death and the pickup, no
-- ghost starts. Hostile pills that stood there while our pill was alive do
-- not count. Log line GHOST_YIELD.
--   state._inf_gh_dead  = { [pid] = tick } -- first think our pill is seen dead
--   state._inf_gh_hseen = { [pid] = { k = mkey, t = tick } } -- think each
--     hostile pill was first seen live on the map at its tile
-- Returns true while any ghost is live, and on the think a ghost ends
-- (init.lua then builds the influence grid again: the ghost's strength
-- changes each think, and an ended ghost must leave the grid).

-- The first hostile pill (lowest id) live on the map inside the stamp area
-- of (mx, my) that was first seen after tick since; nil if none.
local function ghost_yield_pill(state, world, mx, my, since)
  local seen = state._inf_gh_hseen
  if not seen then return nil end
  local r = C.PILL_INFLUENCE_RADIUS
  local best
  for hid, hp in pairs(world.pills) do
    local hs = seen[hid]
    if hs and hs.t > since and (best == nil or hid < best) then
      local dx, dy = hp.mx - mx, hp.my - my
      if dx * dx + dy * dy <= r * r then best = hid end
    end
  end
  return best
end
M._ghost_yield_pill = ghost_yield_pill

function M.ghost_update(state, world, now)
  if not C.INF_GHOST_STAMP then
    state._inf_ghosts, state._inf_gh_prev = nil, nil
    state._inf_gh_dead, state._inf_gh_hseen = nil, nil
    return false
  end
  local prev = state._inf_gh_prev
  if not prev then prev = {}; state._inf_gh_prev = prev end
  local gh = state._inf_ghosts
  local fade = C.INF_GHOST_FADE_TICKS or 1500
  local ended = false
  local yield = C.INF_GHOST_YIELD
  local dead, hseen
  if yield then
    dead = state._inf_gh_dead
    if not dead then dead = {}; state._inf_gh_dead = dead end
    hseen = state._inf_gh_hseen
    if not hseen then hseen = {}; state._inf_gh_hseen = hseen end
    for pid, p in pairs(world.pills) do
      local on_map = not p.in_tank and not p.pos_unknown and p.mx and p.my
      if on_map and p.owner == "hostile" and (p.health or 0) > 0 then
        local k = p.my * 256 + p.mx
        local hs = hseen[pid]
        if not hs or hs.k ~= k then hseen[pid] = { k = k, t = now } end
      else
        hseen[pid] = nil
      end
      if on_map and p.owner == "friendly" and (p.health or 0) <= 0 then
        dead[pid] = dead[pid] or now
      elseif not p.in_tank then
        dead[pid] = nil
      end
    end
  else
    state._inf_gh_dead, state._inf_gh_hseen = nil, nil
  end
  for pid, p in pairs(world.pills) do
    if p.in_tank then
      local g = gh and gh[pid]
      if p.owner == "hostile" then
        if g then
          gh[pid] = nil
          ended = true
          print2(string.format("INF_GHOST t=%d end pill#%d@(%d,%d) why=enemy_took", now, pid, g.mx, g.my))
        end
      elseif not g and prev[pid] then
        local k = prev[pid]
        local mx = k % 256
        local my = (k - mx) / 256
        local since = (dead and dead[pid]) or now
        local hid = yield and ghost_yield_pill(state, world, mx, my, since)
        if hid then
          local hp = world.pills[hid]
          print2(string.format("GHOST_YIELD t=%d pill#%d@(%d,%d) enemy pill#%d@(%d,%d) when=before_start dead_t=%d",
            now, pid, mx, my, hid, hp.mx, hp.my, since))
        else
          g = { mx = mx, my = my, t0 = now, since = since }
          gh = gh or {}
          gh[pid] = g
          state._inf_ghosts = gh
          print2(string.format("INF_GHOST t=%d start pill#%d@(%d,%d) carrier=%s fade=%d",
            now, pid, g.mx, g.my, tostring(p.owner), fade))
        end
      end
      prev[pid] = nil
      if dead then dead[pid] = nil end
    else
      local g = gh and gh[pid]
      if g then
        gh[pid] = nil
        ended = true
        print2(string.format("INF_GHOST t=%d end pill#%d@(%d,%d) why=placed at (%d,%d) age=%d",
          now, pid, g.mx, g.my, p.mx or -1, p.my or -1, now - g.t0))
      end
      if p.owner == "friendly" and not p.pos_unknown and p.mx and p.my then
        prev[pid] = p.my * 256 + p.mx
      else
        prev[pid] = nil
      end
    end
  end
  if gh then
    for pid, g in pairs(gh) do
      local hid = yield and ghost_yield_pill(state, world, g.mx, g.my, g.since or g.t0)
      if hid then
        local hp = world.pills[hid]
        gh[pid] = nil
        ended = true
        print2(string.format("GHOST_YIELD t=%d pill#%d@(%d,%d) enemy pill#%d@(%d,%d) when=live age=%d",
          now, pid, g.mx, g.my, hid, hp.mx, hp.my, now - g.t0))
        print2(string.format("INF_GHOST t=%d end pill#%d@(%d,%d) why=enemy_pill", now, pid, g.mx, g.my))
      elseif now - g.t0 >= fade then
        gh[pid] = nil
        ended = true
        print2(string.format("INF_GHOST t=%d end pill#%d@(%d,%d) why=faded", now, pid, g.mx, g.my))
      end
    end
    if next(gh) == nil then state._inf_ghosts = nil end
  end
  return state._inf_ghosts ~= nil or ended
end

-- Stamps the live ghosts (after the real stamps; the grid adds them up).
-- Strength = PILL_INFLUENCE_STRENGTH x (1 - age / INF_GHOST_FADE_TICKS),
-- rounded. stamp = cpf.stamp_influence, or nil to stamp nothing. Returns a
-- signature term for the influence tail: it changes only when a ghost
-- starts or ends; the tail's EXPAND_REFRESH_TICKS backstop follows the fade.
function M.ghost_stamp(state, now, stamp)
  local gh = state._inf_ghosts
  if not gh then return 0 end
  local fade = C.INF_GHOST_FADE_TICKS or 1500
  local sig = 0
  for pid, g in pairs(gh) do
    local s = math.floor(C.PILL_INFLUENCE_STRENGTH * (1 - (now - g.t0) / fade) + 0.5)
    if s > 0 and stamp then stamp(g.mx, g.my, C.PILL_INFLUENCE_RADIUS, s) end
    sig = sig + (pid * 7919 + 5 + g.mx * 7 + g.my * 13)
  end
  return sig
end

-- C.REPOS_PLACE_FROM_VOTE (the alternative to INF_GHOST_STAMP; HELM off):
-- remember where a moved pill stood and the pill balance at the start of
-- the move, and place it with that balance, never on its old tile or the 8
-- squares around it, nor on a square that was behind the front at the
-- start of the move (within PILL_INFLUENCE_RADIUS of the old tile).
-- state._repo_pv = { [pid] = { ox, oy, t, counts, src, carried, behind } }
--   src "vote": our swap approval (the vote-time balance: PP.counts while
--               the pill still stands, before it is shot down).
--   src "dead": one of our own pills lies dead on the map (a builder pickup
--               of a dead own pill moves it too); its balance counts the
--               pill in its last role.
-- carried: the pill is in our tank. The entry ends when the pill is back on
-- the map (placed), when the enemy or an ally holds it, when a swap's
-- approval goes without the pickup, or when a dead pill is alive again.
-- Own-team knowledge only (owner, health, in-tank flag, our approval).
function M.place_vote_update(state, world, now)
  if not C.REPOS_PLACE_FROM_VOTE then
    state._repo_pv = nil
    return
  end
  local pv = state._repo_pv
  local apid = state._repo_approved_pid
  local d = state._repo_dbl
  for pid, p in pairs(world.pills) do
    local e = pv and pv[pid]
    if p.in_tank then
      if e and p.owner == "friendly" then
        if not e.carried then
          e.carried = true
          print2(string.format("REPOS_PLACE_VOTE t=%d carried pill#%d origin=(%d,%d) src=%s back=%d front=%d aggro=%d",
            now, pid, e.ox, e.oy, e.src, e.counts.back or 0, e.counts.front or 0, e.counts.aggro or 0))
        end
      elseif e then
        pv[pid] = nil
        print2(string.format("REPOS_PLACE_VOTE t=%d end pill#%d origin=(%d,%d) why=other_carrier", now, pid, e.ox, e.oy))
      end
    elseif p.owner == "friendly" and p.mx and p.my and not p.pos_unknown then
      local alive = (p.health or 0) > 0
      local voted = alive and (pid == apid or (d and pid == d.p2 and d.phase == "p2"))
      if e and e.carried then
        pv[pid] = nil
        print2(string.format("REPOS_PLACE_VOTE t=%d end pill#%d origin=(%d,%d) why=placed at (%d,%d)",
          now, pid, e.ox, e.oy, p.mx, p.my))
        e = nil
      elseif e and ((e.src == "vote" and alive and not voted) or (e.src == "dead" and alive)) then
        pv[pid] = nil
        print2(string.format("REPOS_PLACE_VOTE t=%d end pill#%d origin=(%d,%d) why=%s",
          now, pid, e.ox, e.oy, e.src == "vote" and "approval_gone" or "alive_again"))
        e = nil
      end
      if not e and (voted or not alive) then
        local PP = require("pill_portfolio")
        local c = PP.counts(world, now, true)
        local counts = { back = c.back, front = c.front, aggro = c.aggro, utility = c.utility }
        local src = voted and "vote" or "dead"
        if not alive then
          local r = p.role or "back"
          counts[r] = (counts[r] or 0) + 1
        end
        -- The vote-time front near the old tile: squares within
        -- PILL_INFLUENCE_RADIUS (the hole the pickup makes) that were our
        -- ground and not on the front band. The grid here is the last
        -- think's (built before this pill left it). Placing this pill
        -- refuses them (near_repos_origin), so it does not go behind the
        -- front it stood at.
        local behind, cpf = {}, require("cpathfinder")
        local R = C.PILL_INFLUENCE_RADIUS
        for y = p.my - R, p.my + R do
          for x = p.mx - R, p.mx + R do
            if x >= 1 and x <= 254 and y >= 1 and y <= 254
               and (cpf.influence_at(x, y) or 0) > 0 and not PP.on_front_line(x, y) then
              behind[y * 256 + x] = true
            end
          end
        end
        pv = pv or {}
        pv[pid] = { ox = p.mx, oy = p.my, t = now, counts = counts, src = src, behind = behind }
        state._repo_pv = pv
        print2(string.format("REPOS_PLACE_VOTE t=%d start pill#%d origin=(%d,%d) src=%s back=%d front=%d aggro=%d",
          now, pid, p.mx, p.my, src, counts.back or 0, counts.front or 0, counts.aggro or 0))
      elseif e and not e.carried then
        e.ox, e.oy = p.mx, p.my
      end
    elseif e then
      pv[pid] = nil
      print2(string.format("REPOS_PLACE_VOTE t=%d end pill#%d origin=(%d,%d) why=lost", now, pid, e.ox, e.oy))
    end
  end
  if pv and next(pv) == nil then state._repo_pv = nil end
end

-- The move to place now: the carried entry that started first (nil = none).
function M.place_vote_ctx(state)
  local pv = state._repo_pv
  if not pv then return nil end
  local best
  for _, e in pairs(pv) do
    if e.carried and (not best or e.t < best.t) then best = e end
  end
  return best
end

function M.is_reposition_active(state, world)
  local g = state.goal
  if not (g and g.kind == "capture_pill" and g.reposition) then return false end
  if g.target_id and state._repo_approved_pid == g.target_id then return true end
  if g.substate == "reposition_shoot" then return true end
  local tp = g.target_id and world and world.pills and world.pills[g.target_id]
  if tp and tp.owner == "friendly" and ((tp.health or 0) <= 0 or tp.in_tank) then
    return true
  end
  return false
end

-- Decide THIS bot's vote on a proposed reposition. prop = {pid,mx,my,score}.
-- Returns is_no(bool), reason(string).
local function evaluate_vote(state, world, info, now, prop)
  local p  = world.pills[prop.pid]
  local mx = (p and p.mx) or prop.mx
  local my = (p and p.my) or prop.my

  -- Policy NO, ahead of everything else: a human is on our team and
  -- repositioning is turned off for that case ("reposition off" in chat, or
  -- REPOSITION_DISABLE_WITH_HUMAN_ALLIES; default false). Every bot runs
  -- this check independently, so even if the proposer somehow opened a vote —
  -- stale info, a slot flagged late, the flag toggled mid-game — the ballots
  -- kill it. Belt-and-braces with the OPEN gate and eval_reposition_pill.
  local humans = human_ally_block(info, state)
  if humans > 0 then
    return true, "human_allies", { humans = humans }
  end

  if p and (p._in_use or p._take_pend) then return true, "blocker" end

  -- C.REPOSITION_DOUBLE: a pill of the pair WE are moving is ours to move.
  local dbl = C.REPOSITION_DOUBLE == true and state._repo_dbl
  if dbl and (prop.pid == dbl.p1 or prop.pid == dbl.p2) then
    return true, "double_held"
  end

  -- Freshly placed pills are OFF LIMITS for a minute. A pill that just went
  -- down is the product of a decision someone made seconds ago (a strategic
  -- placement, a rebuild, or the tail of a reposition that just landed);
  -- yanking it straight back up churns the back line and wastes the LGM trip
  -- that put it there. placed_tick is stamped by the world model on a real
  -- placement only (carry->deployed, or alive at a NEW tile) — never on a
  -- plain re-sighting — and is nil for pills we've only ever seen standing
  -- where they started, which are correctly not "just built".
  if p and p.placed_tick then
    local age = now - p.placed_tick
    local lim = C.PILL_JUST_BUILT_TICKS or 1500
    if age < lim then
      return true, "just_built", { age = age, limit = lim }
    end
  end

  -- A pill a human team-mate just placed stays where they put it.
  local hh, hage = U.repos_human_hold(info, p, now)
  if hh then
    return true, "human_placed", { age = hage, limit = C.REPOS_HUMAN_PLACED_HOLD_TICKS }
  end

  -- Pacing NO — but never against an URGENT proposal: a negative score means
  -- the pill's position is actively harmful (deep surplus / redundancy /
  -- orphaned). The recent-memory pacing exists to stop marginal churn, not
  -- to ration urgent corrections — one move per 2 minutes team-wide is far
  -- too slow to fix a badly lopsided back line.
  if (prop.score or 0) >= (C.REPOSITION_URGENT_SCORE or 0)
     and state._repo_last_seen_tick
     and (now - state._repo_last_seen_tick) < (C.REPOSITION_VOTE_RECENT_MEMORY_TICKS or 1500) then
    return true, "recent_repo"
  end

  -- Proximity gates. ANY enemy tank inside the range vetoes: repositioning
  -- kills the pill for the duration of the move, and one tank is enough to
  -- punish that. What allies buy is not immunity but a SHORTER leash — see
  -- gate_range: their presence (or a stale team clock) shrinks the range by
  -- 0.8, so the same enemy has to be closer before it counts.
  local cover = covering_pills(world, prop.pid, mx, my)
  local base  = (cover == 0) and (C.REPOSITION_VOTE_ENEMY_NEAR_TILES or 15)
                             or (C.REPOSITION_VOTE_TANK_COVER_TILES or 10)
  -- gate holds every input of the decision, and is handed back for the log.
  local gate  = gate_range(state, info, mx, my, base, now)
  if gate.skip then
    -- 2:1 local superiority: neither distance gate may trip. Report the
    -- base-range enemy count so the line still shows what we're ignoring.
    gate.ne = gate.neb
  else
    -- Enemies counted at the EFFECTIVE range; the censuses that set that range
    -- were taken at the base range.
    gate.ne = tanks_near(state, info, mx, my, gate.R)
    if gate.ne >= 1 then
      if cover == 0 then
        return true, "enemy_uncovered", gate
      end
      return true, "tank_near_covered", gate
    end
  end

  -- prop.other: the pair's other pill (C.REPOSITION_DOUBLE); our own best
  -- candidate being that pill is no better candidate.
  local mine = state._repo_candidate
  if mine and mine.pid ~= prop.pid and mine.pid ~= prop.other and mine.can_carry
     and (mine.score or math.huge) < (prop.score or math.huge) then
    return true, "better_candidate", gate
  end

  return false, "ok", gate
end

-- -------------------------------------------------------------------------
-- M.check_bid_timeout(state, world, now) -> true on the tick the bid expires
--
-- A capture_pill+reposition goal that WINS the pool is only a BID: steering
-- refuses to fire until state._repo_approved_pid names the pill, so an
-- unapproved bid parks in `approach` beside a pill it may never touch — for the
-- rest of the game if the approval never lands (proposal dropped by the batcher,
-- an ally NO with the result packet lost, or the OPEN gate never let the vote
-- start). Bound it: the vote gets its full WINDOW plus BID_TIMEOUT_MARGIN, then
-- the bid is declared dead and the caller drops the goal.
--
-- The expiry reuses the existing FAIL_COOLDOWN pacing (_repo_fail_tick) rather
-- than a parallel cooldown: a bid that never earned approval is a failed one, so
-- reposition_vote's OPEN gate and goals.eval_reposition_pill's "vote_cooldown"
-- reject both hold the pool off it for the same window.
-- -------------------------------------------------------------------------
function M.check_bid_timeout(state, world, now)
  local g = state.goal
  local is_bid = g and g.kind == "capture_pill" and g.reposition and g.target_id
                 and not M.is_reposition_active(state, world)
  if not is_bid then
    state._repo_bid_tick, state._repo_bid_pid = nil, nil
    state._repo_bid_opened, state._repo_bid_selfblock = nil, nil
    return false
  end
  -- C.REPO_APPROVAL_SWITCH: the opened / self-blocked marks (M.update, OPEN
  -- gate) belong to one bid pill; a mark for another pill is stale.
  if state._repo_bid_opened ~= nil and state._repo_bid_opened ~= g.target_id then
    state._repo_bid_opened = nil
  end
  if state._repo_bid_selfblock ~= nil and state._repo_bid_selfblock ~= g.target_id then
    state._repo_bid_selfblock = nil
  end
  if state._repo_bid_tick == nil or state._repo_bid_pid ~= g.target_id then
    state._repo_bid_tick, state._repo_bid_pid = now, g.target_id
    return false
  end
  local limit = (C.REPOSITION_VOTE_WINDOW_TICKS or 25)
              + (C.REPOSITION_VOTE_BID_TIMEOUT_MARGIN or 15)
  -- Our own ballot may open a replan AFTER the bid was adopted, so give an
  -- in-flight vote the same budget measured from ITS open tick.
  local mv = state._repo_my_vote
  if mv and mv.pid == g.target_id and (now - mv.open_tick) < limit then return false end
  if (now - state._repo_bid_tick) < limit then return false end
  -- C.REPO_APPROVAL_SWITCH (bug fix, Andrew, 2026-12-05): a bid whose vote we
  -- never opened, because our own state blocked the OPEN gate (an approval
  -- held, our vote pending, a vote active), did not fail a vote: no fail
  -- cooldown. A timeout after a vote we opened keeps the cooldown.
  local selfblock = C.REPO_APPROVAL_SWITCH == true
                    and state._repo_bid_opened ~= g.target_id
                    and state._repo_bid_selfblock == g.target_id
  if selfblock then
    print2(string.format(
      "REPO_VOTE t=%d BID TIMEOUT pill#%d — no approval in %dt, dropping the goal (no vote opened: own block, no fail cooldown)",
      now, g.target_id, now - state._repo_bid_tick))
    print2(string.format("REPO_VOTE_TBL t=%d ev=bid_timeout pid=%d age=%d cooldown=0",
           now, g.target_id, now - state._repo_bid_tick))
  else
    print2(string.format(
      "REPO_VOTE t=%d BID TIMEOUT pill#%d — no approval in %dt, dropping the goal (fail cooldown %dt)",
      now, g.target_id, now - state._repo_bid_tick,
      C.REPOSITION_VOTE_FAIL_COOLDOWN or 1500))
    print2(string.format("REPO_VOTE_TBL t=%d ev=bid_timeout pid=%d age=%d",
           now, g.target_id, now - state._repo_bid_tick))
    state._repo_fail_tick = now
  end
  state._repo_bid_opened, state._repo_bid_selfblock = nil, nil
  state._repo_bid_tick, state._repo_bid_pid = nil, nil
  state._repo_my_vote = nil
  return true
end

-- -------------------------------------------------------------------------
-- C.REPOSITION_HANDOFF_ON_DEFEND (bug fix, Andrew, 2026-12-06; debug session
-- 20261205_233341_2_shakedown_oil bot1 t=33447): the holder of an approved
-- reposition has a defend alarm ON for another friendly pill. It offers the
-- approval to the nearest FREE ally that is nearer the reposition pill than
-- the holder (/info rvh <pid> <to_pn>); the ally takes it or not
-- (/info rva <pid> <1|0>). On a 1 the holder drops its approval and the
-- ally's goals.lua reposition pool locks on the handed pill. On a 0, or no
-- answer within REPOSITION_VOTE_WINDOW_TICKS + 30 (the rule for a silent
-- proposer), the holder keeps the approval and that ally is not asked again
-- for this pill. Ally positions: our own view (info.objects, the allied
-- tanks, as tanks_near reads them). "Free": its /info state slate.
-- -------------------------------------------------------------------------
local HO_BUSY = { defend_pill = true, flee_to_base = true, refuel_at_base = true,
                  rescue_lgm = true, capture_pill = true, kill_lgm = true,
                  attack_tank = true, take_cover = true }

-- One rule for the ally's slate (holder side) and our own goal (receiver
-- side): not low on armour / shells, not repositioning, not in a blitz, not
-- on a busy goal, and an attack_pill only in a set-up step (no shell at the
-- pill yet, goals.ATTACK_PILL_SETUP_SUBS). Returns ok, why.
local function ho_free(kind, sub, low, repos, sqst)
  if low then return false, "low" end
  if repos then return false, "repos" end
  if sqst == "blitz" or sqst == "join" then return false, "blitz" end
  if kind and HO_BUSY[kind] then return false, "goal:" .. kind end
  if kind == "attack_pill" and not (sub and require("goals").ATTACK_PILL_SETUP_SUBS[sub]) then
    return false, "attack_pill:" .. tostring(sub)
  end
  return true, nil
end

-- Nearest free ally nearer the pill than us. Returns pn, d_from, d_to or nil.
function M.handoff_pick(state, info, pill, refused)
  local now = state.tick or 0
  local self_pn = info.player_number
  local d_from = tdist(bit.rshift(info.tankx or 0, 8), bit.rshift(info.tanky or 0, 8),
                       pill.mx, pill.my)
  local best, best_d = nil, nil
  for _, ob in ipairs(info.objects or {}) do
    local pn = ob.idnum
    if ob.type == OBJECT_TANK and bit.band(ob.info, OBJECT_HOSTILE) == 0
       and pn ~= self_pn and not (refused and refused[pn])
       and ally_state.is_fresh(pn, now, 1750) then
      local d = tdist(bit.rshift(ob.x, 8), bit.rshift(ob.y, 8), pill.mx, pill.my)
      local ai = ally_state.get(pn).info or {}
      if d < d_from and (not best_d or d < best_d)
         and ho_free(ai.goal, ai.sub, ai.low == "1", ai.repos == "1", ai.sqst) then
        best, best_d = pn, d
      end
    end
  end
  if best then return best, d_from, best_d end
  return nil
end

-- Holder side, called by goals.lua's reposition pool on a replan with the
-- alarm on. Returns the ally pn the offer is out to (pending), or nil when
-- no ally can take it (the holder keeps the approval).
function M.handoff_offer(state, world, info, pid, pill, dpid)
  local now = state.tick or 0
  local ho = state._repo_ho
  if not ho or ho.pid ~= pid then
    ho = { pid = pid, refused = {} }
    state._repo_ho = ho
  end
  if ho.to and (now - ho.tick) > ((C.REPOSITION_VOTE_WINDOW_TICKS or 10) + 30) then
    print2(string.format("REPO_HANDOFF t=%d pid=%d from=p%s to=p%s why=defend#%s st=no_answer",
           now, pid, tostring(info.player_number), tostring(ho.to), tostring(ho.dpid)))
    ho.refused[ho.to] = true
    ho.to = nil
  end
  if ho.to then return ho.to end
  local to, d_from, d_to = M.handoff_pick(state, info, pill, ho.refused)
  if not to then return nil end
  ho.to, ho.tick, ho.dpid = to, now, dpid
  state._repo_outbox = state._repo_outbox or {}
  state._repo_outbox[#state._repo_outbox + 1] = string.format("/info rvh %d %d", pid, to)
  print2(string.format("REPO_HANDOFF t=%d pid=%d from=p%s to=p%s why=defend#%s dist_from=%.1f dist_to=%.1f st=offer",
         now, pid, tostring(info.player_number), tostring(to), tostring(dpid), d_from, d_to))
  return to
end

-- Both sides of the handshake, every tick from M.update. tx = its queue.
local function handoff_rx(state, world, info, now, tx)
  local self_pn = info.player_number
  -- Receiver: an offer addressed to us.
  local offers = state._repo_rx_ho
  if offers then
    for _, o in ipairs(offers) do
      if o.to == self_pn then
        local ok, why = C.REPOSITION_HANDOFF_ON_DEFEND == true, "knob_off"
        local p = world.pills and world.pills[o.pid]
        if ok and not (p and p.owner == "friendly" and (p.health or 0) > 0
                       and not p.in_tank and not p.carrier) then
          ok, why = false, "pill_gone"
        elseif ok and (state._repo_approved_pid or state._repo_my_vote or state._repo_dbl) then
          ok, why = false, "own_vote"
        elseif ok and not can_carry_now(state, info) then
          ok, why = false, "cannot_carry"
        elseif ok then
          -- Our own goal, by the same rule; "low" = the /info state low=1
          -- lines. An attack_pill counts as set-up only with no shell at
          -- the pill yet (goals.attack_pill_in_setup, its shot marks too).
          local g = state.goal
          local low = (info.armour or 0) < (C.ARMOUR_COMBAT or 30)
                      or (info.shells or 0) < (C.SHELLS_COMBAT or 30)
          if g and g.kind == "attack_pill" then
            ok, why = ho_free(nil, nil, low, false, state.squad_status)
            if ok and not require("goals").attack_pill_in_setup(g) then
              ok, why = false, "attack_pill:" .. tostring(g.substate)
            end
          else
            ok, why = ho_free(g and g.kind, g and g.substate, low, false, state.squad_status)
          end
        end
        if ok then
          state._repo_approved_pid  = o.pid
          state._repo_approved_tick = now
          state._repo_approved_used = 0
          state._repo_handoff_in    = o.pid
          print2(string.format("REPO_VOTE_TBL t=%d ev=handoff pid=%d by=p%s from=p%s",
                 now, o.pid, tostring(self_pn), tostring(o.from)))
        end
        tx(string.format("/info rva %d %d", o.pid, ok and 1 or 0))
        print2(string.format("REPO_HANDOFF t=%d pid=%d from=p%s to=p%s st=%s%s",
               now, o.pid, tostring(o.from), tostring(self_pn),
               ok and "accept" or "refuse", ok and "" or (" why=" .. tostring(why))))
      end
    end
    state._repo_rx_ho = nil
  end
  -- Holder: the answer to our offer.
  local answers = state._repo_rx_hoa
  if answers then
    local ho = state._repo_ho
    for _, a in ipairs(answers) do
      if ho and ho.to and a.from == ho.to and a.pid == ho.pid then
        if a.ok and state._repo_approved_pid == ho.pid then
          state._repo_approved_pid  = nil
          state._repo_approved_used = nil
          state._reposition_lock_tick = nil
          print2(string.format("REPO_HANDOFF t=%d pid=%d from=p%s to=p%s why=defend#%s st=accepted",
                 now, ho.pid, tostring(self_pn), tostring(ho.to), tostring(ho.dpid)))
          ho.to = nil
        else
          print2(string.format("REPO_HANDOFF t=%d pid=%d from=p%s to=p%s why=defend#%s st=refused",
                 now, ho.pid, tostring(self_pn), tostring(ho.to), tostring(ho.dpid)))
          ho.refused[ho.to] = true
          ho.to = nil
        end
      end
    end
    state._repo_rx_hoa = nil
  end
end

-- -------------------------------------------------------------------------
-- M.update(state, world, info, now)
-- Drive the vote state machine for one tick. Queues outbound verbs on
-- state._repo_outbox (init.lua's send section drains them via try_send).
-- -------------------------------------------------------------------------
function M.update(state, world, info, now)
  -- Enemy-activity decay feeds the reposition score every replan, so stamp it
  -- each tick regardless of whether voting itself is enabled.
  stamp_enemy_activity(state, world, now)
  if C.REPOSITION_VOTE_ENABLED == false then return end
  -- _repo_outbox PERSISTS across ticks: the send section removes only the
  -- messages that fit the batch this tick, so an overflowed ballot/result is
  -- retried next tick (a dropped NO must never let a bad reposition pass).
  local function tx(msg)
    state._repo_outbox = state._repo_outbox or {}
    state._repo_outbox[#state._repo_outbox + 1] = msg
  end

  local WINDOW  = C.REPOSITION_VOTE_WINDOW_TICKS or 10
  local self_pn = info.player_number

  -- C.REPOSITION_HANDOFF_ON_DEFEND: offers to us and answers to our offer.
  if state._repo_rx_ho or state._repo_rx_hoa then handoff_rx(state, world, info, now, tx) end

  -- Refresh carry-eligibility on the cached candidate (+ top-N for the viz)
  -- every tick — the position scan that built them runs only periodically.
  local carry = can_carry_now(state, info)
  if state._repo_candidate then state._repo_candidate.can_carry = carry end
  if state._repo_topN then
    for i = 1, #state._repo_topN do state._repo_topN[i].can_carry = carry end
  end

  -- 1. Inbound RESULT from another initiator.
  -- NOTE: a PASS no longer sets _repo_last_seen_tick — the memory (which
  -- suppresses proposals AND drives the recent_repo NO-vote) must track
  -- repositions that actually HAPPEN, not votes that merely passed. An
  -- approval that expires unconsumed used to blackout the whole team for
  -- ~2 min for nothing (seen in 20260703_202213: both initiators too busy,
  -- approval wasted, team silent until the session ended). Execution is
  -- observed via the ally repos-goal broadcast below / our own consumption.
  local res = state._repo_rx_result
  if res then
    -- Guard the pill immediately on a PASSED vote: the initiator will shoot
    -- it down shortly, and its repos=1 goal broadcast takes a heartbeat to
    -- arrive — without this an ally could dispatch a repair onto the pill in
    -- that window (topping it up as the initiator starts demolishing it).
    -- Refreshed by the repos-goal observation below once the move runs.
    if res.pass and world.pills and world.pills[res.pid] then
      local ap = world.pills[res.pid]
      state._repos_guard = state._repos_guard or {}
      state._repos_guard[ap.my * 256 + ap.mx] = now + (C.REPOS_GUARD_TTL or 300)
    end
    -- 30/30 pacing: a FAILED vote (anyone's) holds ALL proposals for
    -- FAIL_COOLDOWN — retrying a just-vetoed move via a different proposer
    -- is spam; the NO reasons haven't changed.
    if not res.pass then state._repo_fail_tick = now end
    print2(string.format("REPO_VOTE_TBL t=%d ev=result pid=%d from=p%s pass=%s",
           now, res.pid, tostring(res.from), tostring(res.pass)))
    state._repo_active = nil
    state._repo_vote_panel = { pid = res.pid, from = res.from, pass = res.pass,
                               until_tick = now + (C.REPOSITION_VOTE_RESULT_LATCH_TICKS or 120) }
    state._repo_rx_result = nil
  end

  -- 1a. Observed ally reposition EXECUTION (rvx): a one-shot, batcher-reliable
  -- stamp fired the moment an ally consumes its approval (the move actually
  -- happened). This is the authoritative shared "last reposition" clock. The
  -- repos=1 heartbeat below still refreshes during a move, but an initiator can
  -- miss it between broadcasts and then open a vote the executing ally vetoes as
  -- recent_repo; rvx closes that gap so mem_ok self-gating matches the voters.
  -- Take the max (exec_tick is server-synced) so a retried/out-of-order packet
  -- never rewinds the memory.
  local rx_exec = state._repo_rx_exec
  if rx_exec then
    local et = rx_exec.exec_tick or now
    if not state._repo_last_seen_tick or et > state._repo_last_seen_tick then
      state._repo_last_seen_tick = et
      state._repo_last_seen_src  = rx_exec.from   -- who executed (NO-vote logging)
    end
    if not state.last_team_reposition_tick or et > state.last_team_reposition_tick then
      state.last_team_reposition_tick = et
    end
    state._repo_rx_exec = nil
  end

  -- 1b. Observe EXECUTING ally repositions: an ally broadcasting an active
  -- reposition goal (capture_pill + repos=1 in ally_state) IS a reposition
  -- happening — that's what the recent-memory should time from. Refreshes
  -- every tick the move runs, so the ~2 min window starts at its END.
  --
  -- Same pass maintains state._repos_guard: a tile-keyed TTL map of pills
  -- that are mid-reposition (ally targets here; our own goal/approval below).
  -- goals.filter_repair_pill refuses to repair/rebuild guarded tiles — the
  -- repair pool once resurrected a reposition corpse during the one-tick
  -- handoff between shoot-down and pickup (20260703_210207 t=6997).
  local guard = state._repos_guard
  local guard_ttl = C.REPOS_GUARD_TTL or 300
  local function guard_mark(gmx, gmy)
    if not gmx then return end
    guard = guard or {}
    guard[gmy * 256 + gmx] = now + guard_ttl
  end
  --
  -- Belt-and-braces on the stamp: never let a proposer's own repos flag veto its
  -- OWN proposal. The winning bid and the /info rvo ride the same packet, so if
  -- a proposer ever advertises repos=1 while its vote is open (the old emit gate
  -- did exactly that — see M.is_reposition_active), we'd stamp the memory a tick
  -- before balloting and then NO it as recent_repo. Skip the proposer of every
  -- proposal we're about to evaluate; every other ally still stamps normally,
  -- and the guard-mark below is unaffected (guarding the pill is always right).
  local proposers = nil
  local _opq_pre = state._repo_rx_open
  if _opq_pre then
    for i = 1, #_opq_pre do
      local f = _opq_pre[i].from
      if f and f ~= self_pn then proposers = proposers or {}; proposers[f] = true end
    end
  end
  local _act_from = state._repo_active and state._repo_active.from
  if _act_from and _act_from ~= self_pn then
    proposers = proposers or {}; proposers[_act_from] = true
  end
  if ally_state.iter_active then
    for apn, slot in ally_state.iter_active(now, 1750) do
      if apn ~= self_pn and slot.info and slot.info.repos == "1" then
        if not (proposers and proposers[apn]) then
          state._repo_last_seen_tick = now
          state._repo_last_seen_src  = apn   -- who stamped it (NO-vote logging)
        end
        guard_mark(tonumber(slot.info.mx), tonumber(slot.info.my))
      end
    end
  end
  -- Our own reposition target: guard it ONLY once the move is APPROVED / in-flight
  -- (or being carried below), NOT for a pre-approval BID. In win-then-vote the goal
  -- becomes a reposition at BID time BEFORE the vote opens; guarding it then would
  -- self-block the OPEN gate below (which refuses guarded pills), so the vote could
  -- never open for the very pill the goal just committed to — reposition stalled
  -- forever (0 votes, 0 reposition_shoot). Guard only from approval onward; the
  -- REPOS_GUARD_TTL tail then covers the shoot-down -> pickup handoff.
  if state.goal and state.goal.kind == "capture_pill" and state.goal.reposition
     and state._repo_approved_pid == state.goal.target_id then
    guard_mark(state.goal.mx, state.goal.my)
  end
  if state._repo_approved_pid and world.pills then
    local ap = world.pills[state._repo_approved_pid]
    if ap then guard_mark(ap.mx, ap.my) end
  end
  -- Lazy prune so the table can't grow unbounded across a long game.
  if guard and (now % 250) == 0 then
    for k, untl in pairs(guard) do
      if untl <= now then guard[k] = nil end
    end
  end
  state._repos_guard = guard

  -- 2. Inbound PROPOSALS: record the active vote, cast our ballot once each.
  --    The queue may hold several proposals opened in the same tick — handle
  --    every one so no ally's vote is silently dropped.
  local opq = state._repo_rx_open
  if opq then
    for i = 1, #opq do
      local op = opq[i]
      state._repo_active = { pid = op.pid, from = op.from, tick = op.tick }
      if op.from ~= self_pn then
        -- Double-open tiebreak: if WE also have an open vote for this SAME
        -- pill (both bots proposed it in the same tick — seen in
        -- 20260703_202213 where p0 and p1 both passed and both held an
        -- approval), the LOWER player number keeps its proposal; the higher
        -- one cancels its own and just ballots on the survivor. Prevents two
        -- simultaneous approvals for one pill.
        if state._repo_my_vote and state._repo_my_vote.pid == op.pid
           and (op.from or 99) < (self_pn or 0) then
          print2(string.format("REPO_VOTE t=%d cancel own open on pill#%d — p%s opened same pill and wins tiebreak",
                 now, op.pid, tostring(op.from)))
          state._repo_my_vote = nil
        end
        local is_no, reason, gate
        local only2 = false
        if C.REPOSITION_DOUBLE == true and op.pid2 then
          -- Pair vote: the same NO rules on each pill; pill 2 only when
          -- pill 1 passes. A NO on pill 2 only says so (rvn <pid> <pid2>),
          -- so the proposer may fall back to a single vote on pill 1.
          is_no, reason, gate = evaluate_vote(state, world, info, now,
            { pid = op.pid, mx = op.mx, my = op.my, score = op.score, other = op.pid2 })
          if not is_no then
            local r2, g2
            is_no, r2, g2 = evaluate_vote(state, world, info, now,
              { pid = op.pid2, mx = op.mx2, my = op.my2, score = op.score, other = op.pid })
            if is_no then
              only2, reason, gate = true, "pill2:" .. tostring(r2), g2
            end
          end
        else
          -- Knob off (or a single vote): pill 1 only, the old ballot.
          is_no, reason, gate = evaluate_vote(state, world, info, now, op)
        end
        if is_no and only2 then
          tx(string.format("/info rvn %d %d", op.pid, op.pid2))
        else
          tx(is_no and ("/info rvn " .. op.pid) or ("/info rvy " .. op.pid))
        end
        -- Remember our own ballot + WHY (we never receive our own vote back, so the
        -- votes visualizer reads our reason from here).
        state._repo_my_ballot = { pid = op.pid, no = is_no, reason = reason, tick = now }
        -- Score + urgent flag on every ballot; for the pacing NO also WHOSE flag
        -- set the recent-memory and how stale it is — that's the pair you need to
        -- tell a real team-wide pacing veto from a self-inflicted one.
        local _why = ""
        -- "pill2:<reason>" (C.REPOSITION_DOUBLE): the detail of the pill 2 rule.
        local _rb = (string.gsub(reason, "^pill2:", ""))
        if _rb == "recent_repo" then
          _why = string.format(" src=p%s age=%d",
                               tostring(state._repo_last_seen_src),
                               now - (state._repo_last_seen_tick or now))
        elseif _rb == "human_allies" and gate then
          _why = string.format(" humans=%d", gate.humans)
        elseif (_rb == "just_built" or _rb == "human_placed") and gate then
          _why = string.format(" placed_age=%d limit=%d", gate.age, gate.limit)
        elseif gate then
          -- The proximity gates ran: show the census that decided them AND
          -- what it bought (0.8 range, or a full skip), so a veto and a
          -- strength-relaxed pass are both readable off one line.
          local _en = tostring(gate.ne)
          if gate.neb ~= gate.ne then
            _en = string.format("%d(base %d)", gate.ne, gate.neb)
          end
          local _al = string.format("%d%s", gate.na, gate.self_in and "(+self)" or "")
          local _rng
          if gate.skip then
            _rng = "skip(2:1)"
          elseif gate.scale ~= 1 then
            local _f = (gate.stale and gate.allies) and "stale+allies"
                       or (gate.stale and "stale" or "allies")
            _rng = string.format("%.4g(%s x%.4g)", gate.R, _f, gate.scale)
          else
            _rng = string.format("%.4g", gate.R)
          end
          _why = string.format(" enemies=%s allies=%s R=%s", _en, _al, _rng)
        end
        print2(string.format("REPO_VOTE t=%d cast %s on pill#%d%s (from p%s) reason=%s score=%d urgent=%s%s",
               now, is_no and "NO" or "YES", op.pid,
               (C.REPOSITION_DOUBLE == true and op.pid2) and ("+#" .. op.pid2) or "",
               tostring(op.from), reason,
               math.floor(op.score or 0),
               tostring((op.score or 0) < (C.REPOSITION_URGENT_SCORE or 0)), _why))
        print2(string.format("REPO_VOTE_TBL t=%d ev=ballot pid=%d from=p%s by=p%s vote=%s reason=%s",
               now, op.pid, tostring(op.from), tostring(self_pn),
               is_no and "NO" or "YES", reason))
      end
    end
    state._repo_rx_open = nil
  end
  if state._repo_active and (now - state._repo_active.tick) > (WINDOW + 30) then
    state._repo_active = nil   -- proposer went silent; release the lock
  end

  -- 3. Our OWN open vote: tally NOs, resolve after the window.
  local mv = state._repo_my_vote
  if mv then
    local votes = state._repo_rx_votes
    if votes then
      for pn, v in pairs(votes) do
        if v.pid == mv.pid and v.tick >= mv.open_tick then
          if v.no then
            mv.no_set = mv.no_set or {}; mv.no_set[pn] = true
            -- C.REPOSITION_DOUBLE: a NO not about pill 2 only is a NO on pill 1.
            if not (mv.pid2 and v.no2 == mv.pid2) then mv.no_p1 = true end
          else
            mv.yes_set = mv.yes_set or {}; mv.yes_set[pn] = true
          end
        end
      end
    end
    local no_n = 0
    if mv.no_set then for _ in pairs(mv.no_set) do no_n = no_n + 1 end end
    mv.no = no_n
    -- Resolve as soon as EVERY currently-active ally has cast a ballot — no need
    -- to sit out the whole window once the responses are all in. WINDOW is just a
    -- hard timeout cap (~1s) so a silent ally can't stall the vote.
    local n_allies, n_resp, seen_resp = 0, 0, {}
    if ally_state.iter_active then
      for apn in ally_state.iter_active(now, 1750) do
        if apn ~= self_pn then n_allies = n_allies + 1 end
      end
    end
    if mv.yes_set then for pn in pairs(mv.yes_set) do seen_resp[pn] = true end end
    if mv.no_set  then for pn in pairs(mv.no_set)  do seen_resp[pn] = true end end
    for _ in pairs(seen_resp) do n_resp = n_resp + 1 end
    local all_in = (n_resp >= n_allies)
    if all_in or (now - mv.open_tick) >= WINDOW then
      local pass = (no_n == 0)   -- silence = abstain = yes; any NO blocks
      tx(string.format("/info rvr %d %d", mv.pid, pass and 1 or 0))
      if pass then
        state._repo_approved_pid    = mv.pid
        state._repo_approved_tick   = now
        state._repo_approved_used   = 0   -- TTL burned only while we can act (see watch below)
        -- _repo_last_seen_tick / last_team_reposition_tick are NOT set here
        -- any more — they now mark CONSUMPTION (the pill actually taken),
        -- so an unusable approval doesn't blackout the team's proposals.
        -- C.REPOSITION_DOUBLE: the pair passed; pill 1 first (dbl_tick).
        if mv.pid2 then
          state._repo_dbl = { p1 = mv.pid, p2 = mv.pid2, p2mx = mv.mx2, p2my = mv.my2,
                              p2hp = mv.hp2, phase = "p1", t = now,
                              carried0 = info.carried_pills or 0, plan = mv.plan }
          dbl_log(now, state._repo_dbl, string.format("passed step=p1 plan=%s", tostring(mv.plan)))
        end
      elseif mv.pid2 and not mv.no_p1 then
        -- C.REPOSITION_DOUBLE: every NO was about pill 2 only. No fail
        -- cooldown: the pair (pill 1, pill 2) is vetoed for FAIL_COOLDOWN
        -- (M.double_pick), so the OPEN gate below may open a single vote on
        -- pill 1 in this same pass.
        state._repo_dbl_veto = { p1 = mv.pid, p2 = mv.pid2, tick = now }
        print2(string.format("REPO_DOUBLE t=%d pill#%d+#%d vote failed on pill 2 only (no=%d) — single vote on pill#%d may open now",
               now, mv.pid, mv.pid2, no_n, mv.pid))
      else
        -- 30/30 pacing: our own fail also starts the team-wide hold (the
        -- receivers start theirs from the rvr result broadcast).
        state._repo_fail_tick = now
        if mv.pid2 then
          print2(string.format("REPO_DOUBLE t=%d pill#%d+#%d vote failed on pill 1 (no=%d)",
                 now, mv.pid, mv.pid2, no_n))
        end
      end
      print2(string.format("REPO_VOTE_TBL t=%d ev=resolve pid=%d from=p%s pass=%s no=%d score=%.0f",
             now, mv.pid, tostring(self_pn), tostring(pass), no_n, mv.score or 0))
      state._repo_vote_panel = { pid = mv.pid, from = self_pn, pass = pass,
                                 yes = mv.yes_set, no = mv.no_set,
                                 until_tick = now + (C.REPOSITION_VOTE_RESULT_LATCH_TICKS or 120) }
      print2(string.format("REPO_VOTE t=%d RESOLVE pill#%d pass=%s no=%d",
             now, mv.pid, tostring(pass), no_n))
      state._repo_my_vote = nil
      state._repo_active  = nil
    end
  end

  -- Clear the approval only when its window runs out. It deliberately survives
  -- the first commit (and brief preemption by refuel/survival) so the
  -- initiator's reposition keeps its fixed cost-80 priority for the WHOLE ~30s
  -- window — long enough to travel to, pick up, move and re-drop the pill.
  -- goals.lua's APPROVED branch reads state._repo_approved_pid every tick.
  --
  -- The TTL burns only on ticks the bot could actually act (can_carry_now:
  -- LGM in tank, hands free, shells, no cooldown) — a busy stretch (LGM out
  -- farming, mid-refuel) PAUSES the countdown instead of silently eating the
  -- window (the 20260703_202213 failure mode). A wall-clock cap at 3× TTL
  -- still bounds a permanently-blocked approval.
  if state._repo_approved_pid then
    local ap = world.pills and world.pills[state._repo_approved_pid]
    local consumed = (not ap) or (ap.health or 0) <= 0 or ap.in_tank
    if consumed then
      -- The pill was actually taken (shot to 0 / picked up / re-dropped) — the
      -- move is underway and held by the reposition lock from here. Drop the
      -- approval so we don't re-target this same pill again inside the window
      -- (e.g. reposition it a second time right after it was just re-built).
      -- THIS is when the recent-reposition memory starts: a move happened.
      print2(string.format("REPO_VOTE t=%d approval pill#%d consumed (taken/built) — cleared, recent-memory starts", now, state._repo_approved_pid))
      print2(string.format("REPO_VOTE_TBL t=%d ev=consumed pid=%d by=p%s", now, state._repo_approved_pid, tostring(info.player_number)))
      state._repo_last_seen_tick      = now
      state._repo_last_seen_src       = info.player_number   -- us (NO-vote logging)
      state.last_team_reposition_tick = now   -- feed the existing team time-discount
      -- Broadcast the completion so every ally stamps the SAME recent-memory tick
      -- (rvx: reposition executed). Reliable via the retrying batcher — closes the
      -- window where an ally that missed our repos=1 heartbeats opens a doomed
      -- vote we then veto with recent_repo. Sent before we clear the pid below.
      tx(string.format("/info rvx %d %d", state._repo_approved_pid, now))
      -- C.REPOSITION_DOUBLE: one rvx per pill. The pair is ONE vote and one
      -- move for the pacing, and the shared clock is a max, so pill 2's rvx
      -- restarts the window at the pair's last shoot-down.
      local d = state._repo_dbl
      if d and d.phase == "p1" and d.p1 == state._repo_approved_pid then
        d.phase, d.t = "pickup", now
        dbl_log(now, d, "pill 1 consumed step=pickup")
      elseif d and d.phase == "p2" and d.p2 == state._repo_approved_pid then
        dbl_log(now, d, "pill 2 consumed — pair done, place both")
        state._repo_dbl = nil
      end
      state._repo_approved_pid  = nil
      state._repo_approved_used = nil
    else
      if carry then
        state._repo_approved_used = (state._repo_approved_used or 0) + 1
      end
      local ttl  = C.REPOSITION_VOTE_APPROVAL_TTL or 1500
      local wall = now - (state._repo_approved_tick or now)
      if (state._repo_approved_used or 0) > ttl or wall > 3 * ttl then
        local committed = state.goal and state.goal.kind == "capture_pill"
                          and state.goal.reposition and state.goal.target_id == state._repo_approved_pid
        if not committed then
          print2(string.format("REPO_VOTE t=%d approval pill#%d expired unconsumed (used=%d wall=%d)",
                 now, state._repo_approved_pid, state._repo_approved_used or 0, wall))
          print2(string.format("REPO_VOTE_TBL t=%d ev=expired pid=%d by=p%s used=%d wall=%d",
                 now, state._repo_approved_pid, tostring(info.player_number),
                 state._repo_approved_used or 0, wall))
        end
        state._repo_approved_pid  = nil
        state._repo_approved_used = nil
      end
    end
  end

  -- 3b. C.REPOSITION_DOUBLE: move a passed pair along (dbl_tick).
  if state._repo_dbl then dbl_tick(state, world, info, now) end

  -- 4. Maybe OPEN a new vote. 30/30 pacing:
  --   * one MOVE per RECENT_MEMORY (~30s), timed from consumption/observed
  --     execution — URGENT (negative-score) candidates bypass this;
  --   * any FAILED vote (ours or observed) holds ALL proposals for
  --     FAIL_COOLDOWN (~30s) — no bypass; the NO reasons haven't changed.
  --   * never propose a pill that's guard-marked (someone's move in flight).
  --
  -- C.REPO_APPROVAL_SWITCH (bug fix, Andrew, 2026-12-05; debug session
  -- 20261205_145101_4_shakedown_bcb bot0 t=87402-91903): the reposition bid
  -- WON the pool for a pill other than the one our held approval names. The
  -- old approval is dropped (it never executed: no recent-memory, no rvx), so
  -- the vote for the new pill can open below in this same pass. Without it the
  -- held approval blocked the OPEN gate and the bid timed out.
  local sw_g = state.goal
  if C.REPO_APPROVAL_SWITCH == true and state._repo_approved_pid
     and sw_g and sw_g.kind == "capture_pill" and sw_g.reposition and sw_g.target_id
     and sw_g.target_id ~= state._repo_approved_pid
     -- C.REPOSITION_DOUBLE: pill 1's goal (its pickup) while pill 2 holds
     -- the approval is our own pair, not a new bid.
     and not (state._repo_dbl and sw_g.target_id == state._repo_dbl.p1) then
    local old = state._repo_approved_pid
    print2(string.format("REPO_VOTE t=%d approval pill#%d dropped for pill#%d (bid won the pool)",
           now, old, sw_g.target_id))
    print2(string.format("REPO_VOTE_TBL t=%d ev=dropped pid=%d by=p%s for=%d",
           now, old, tostring(self_pn), sw_g.target_id))
    local op = world.pills and world.pills[old]
    if op and state._repos_guard and op.mx and op.my then
      state._repos_guard[op.my * 256 + op.mx] = nil
    end
    state._repo_approved_pid  = nil
    state._repo_approved_used = nil
  end
  -- C.REPO_APPROVAL_SWITCH: mark the bid pill when our own state holds the
  -- OPEN gate shut while the bid holds the pool (check_bid_timeout reads it).
  if C.REPO_APPROVAL_SWITCH == true and sw_g and sw_g.kind == "capture_pill"
     and sw_g.reposition and sw_g.target_id
     and state._repo_approved_pid ~= sw_g.target_id
     and (state._repo_my_vote or state._repo_active or state._repo_approved_pid) then
    state._repo_bid_selfblock = sw_g.target_id
  end
  -- C.REPOSITION_DOUBLE: no new vote while our pair runs.
  if not state._repo_my_vote and not state._repo_active and not state._repo_approved_pid
     and not state._repo_dbl then
    local cand    = state._repo_candidate
    local fail_ok = not state._repo_fail_tick
                    or (now - state._repo_fail_tick) >= (C.REPOSITION_VOTE_FAIL_COOLDOWN or 1500)
    local mem_ok  = not state._repo_last_seen_tick
                    or (now - state._repo_last_seen_tick) >= (C.REPOSITION_VOTE_RECENT_MEMORY_TICKS or 1500)
    local urgent  = cand and (cand.score or 0) < (C.REPOSITION_URGENT_SCORE or 0)
    local guarded = cand and state._repos_guard
                    and (state._repos_guard[cand.my * 256 + cand.mx] or 0) > now
    -- Win-then-vote: only open a vote once reposition has actually WON the pool
    -- (its honest BID beat every other goal, so it's state.goal for this pill).
    -- Before that the bid just competes; nothing is proposed. This replaces the
    -- old "open whenever a candidate exists" trigger.
    local won_pool = cand and state.goal and state.goal.kind == "capture_pill"
                     and state.goal.reposition and state.goal.target_id == cand.pid
    -- Human teammate on the roster: never open a vote at all
    -- (REPOSITION_DISABLE_WITH_HUMAN_ALLIES). eval_reposition_pill already
    -- refuses to build a candidate, so this is the second of three belts.
    local humans_ok = human_ally_block(info, state) == 0
    if cand and won_pool and cand.can_carry and fail_ok and (mem_ok or urgent)
       and not guarded and humans_ok then
      -- C.REPOSITION_DOUBLE: a 2nd pill rides the same vote (M.double_pick).
      local pk
      if C.REPOSITION_DOUBLE == true then
        local why, r
        pk, why, r = M.double_pick(state, world, info, now, cand)
        dbl_pick_log(now, cand, pk, why, r)
      end
      if pk then
        tx(string.format("/info rvo %d %d %d %d %d %d %d", cand.pid, cand.mx, cand.my,
                         math.floor(cand.score or 0), pk.pid2, pk.mx2, pk.my2))
      else
        tx(string.format("/info rvo %d %d %d %d", cand.pid, cand.mx, cand.my, math.floor(cand.score or 0)))
      end
      state._repo_my_vote = { pid = cand.pid, mx = cand.mx, my = cand.my, score = cand.score,
                              open_tick = now, no = 0,
                              pid2 = pk and pk.pid2, mx2 = pk and pk.mx2, my2 = pk and pk.my2,
                              hp2 = pk and pk.hp2, plan = pk and pk.plan }
      state._repo_bid_opened = cand.pid   -- C.REPO_APPROVAL_SWITCH (check_bid_timeout)
      print2(string.format("REPO_VOTE t=%d OPEN pill#%d%s @(%d,%d) score=%d",
             now, cand.pid, pk and ("+#" .. pk.pid2) or "", cand.mx, cand.my, math.floor(cand.score or 0)))
      print2(string.format("REPO_VOTE_TBL t=%d ev=open pid=%d from=p%s mx=%d my=%d score=%d urgent=%s%s",
             now, cand.pid, tostring(self_pn), cand.mx, cand.my,
             math.floor(cand.score or 0), tostring(urgent or false),
             pk and (" pid2=" .. pk.pid2) or ""))
    end
  end

  -- Age out the per-sender ballot cache so a past vote can't bleed into the next.
  local votes = state._repo_rx_votes
  if votes then
    for pn, v in pairs(votes) do
      if (now - v.tick) > (WINDOW + 60) then votes[pn] = nil end
    end
  end
end

-- -------------------------------------------------------------------------
-- M.draw(state, world, info, now) — the two visualizers.
-- -------------------------------------------------------------------------
local function count_set(s)
  if not s then return 0 end
  local n = 0
  for _ in pairs(s) do n = n + 1 end
  return n
end

local function set_keys(s)
  if not s then return "-" end
  local parts = {}
  for pn in pairs(s) do parts[#parts + 1] = "p" .. pn end
  return #parts > 0 and table.concat(parts, ",") or "-"
end

function M.draw(state, world, info, now)
  -- (a) reposition_scores: the local bot's top-N scored reposition candidates.
  if viz.is_on and viz.is_on("reposition_scores") and state._repo_topN then
    local twx, twy = info.tankx / 256.0, info.tanky / 256.0
    -- EVERY friendly pill is shown with its "initiate-a-vote-to-reposition"
    -- score. Only BACK-role pills are eligible to win; the first eligible one
    -- (lowest total) is the current BID (gold + line to us). Ineligible pills
    -- (front/aggro/util) are dimmed gray and tagged with their category.
    local shown_winner = false
    for _, c in ipairs(state._repo_topN) do
      local px, py = c.mx + 0.5, c.my + 0.5
      local is_winner = c.eligible and not shown_winner
                          and not (state._repo_surplus_block and not c.front_iso)  -- C.REPOSITION_REQUIRE_BACK_SURPLUS
      if is_winner then shown_winner = true end
      local r, g, b
      if not c.eligible   then r, g, b = 110, 110, 120
      elseif is_winner    then r, g, b = 255, 200, 60
      else                     r, g, b = 150, 170, 120 end
      if is_winner then viz.line("reposition_scores", twx, twy, px, py, r, g, b, 180) end
      viz.circle("reposition_scores", px, py, 0.45, r, g, b, 210)
      -- %.0f, NOT %d: ineligible pills carry a large (or inf) sentinel score,
      -- and "%d" throws "no integer representation" on any float outside integer
      -- range. %.0f renders every finite/inf score without crashing the board.
      viz.text("reposition_scores", px, py - 0.7,
               string.format("pill%s s=%.0f%s%s", tostring(c.pid), c.score or 0,
                             c.eligible and "" or (" " .. tostring(c.cat)),
                             (c.eligible and not c.can_carry) and " (x)" or ""),
               "center", r, g, b, 235, 0.35)
    end
  end

  -- (a2) last "move-pill" position-scan tick (when the heavy scan last ran). A
  -- short flash on the compute tick itself so it's catchable live; otherwise the
  -- tick number + age so you can see the quiet-tick scheduler's cadence.
  if viz.is_on and viz.is_on("reposition_scores") and viz.hud_text then
    local sc = state._repo_score
    local tk = sc and sc.tick
    if tk then
      local age  = now - tk
      local just = age <= 3
      local r, g, b = just and 255 or 150, just and 240 or 200, just and 120 or 120
      viz.hud_text("reposition_scores", 150, 286,
        string.format("move-pill scan: tick %d, %d ticks ago, %.1fs ago%s",
                      tk, age, age / 50.0, just and "  <- COMPUTED" or ""),
        "topleft", r, g, b, 255)
    end
  end

  -- (b) reposition_vote: live vote + latched result panel (HUD, top-left block).
  if viz.is_on and viz.is_on("reposition_vote") and viz.hud_text then
    local x, y, dy = 150, 300, 14
    local mv = state._repo_my_vote
    if mv then
      local left = math.max(0, (mv.open_tick + (C.REPOSITION_VOTE_WINDOW_TICKS or 10)) - now)
      viz.hud_text("reposition_vote", x, y,
        string.format("VOTE(me) pill#%d  %dt left  NO=%d YES=%d", mv.pid, left,
                      count_set(mv.no_set), count_set(mv.yes_set)),
        "topleft", 120, 220, 255, 255)
      y = y + dy
    elseif state._repo_active then
      viz.hud_text("reposition_vote", x, y,
        string.format("VOTE(p%s) pill#%d  casting ballot...",
                      tostring(state._repo_active.from), state._repo_active.pid),
        "topleft", 200, 220, 160, 255)
      y = y + dy
    end
    local panel = state._repo_vote_panel
    if panel and now <= panel.until_tick then
      local r, g, b = panel.pass and 120 or 255, panel.pass and 240 or 110, panel.pass and 120 or 110
      viz.hud_text("reposition_vote", x, y,
        string.format("RESULT pill#%d by p%s: %s", panel.pid, tostring(panel.from),
                      panel.pass and "PASS" or "FAIL"),
        "topleft", r, g, b, 255)
      y = y + dy
      if panel.yes or panel.no then
        viz.hud_text("reposition_vote", x, y,
          string.format("  yes=%s  no=%s", set_keys(panel.yes), set_keys(panel.no)),
          "topleft", r, g, b, 230)
      end
    end
  end

  -- (c) reposition_scores_hud: the same candidates as (a) but a top-5 TABLE.
  if viz.is_on and viz.is_on("reposition_scores_hud") and viz.hud_text then
    local x, y, dy = 470, 300, 14
    viz.hud_text("reposition_scores_hud", x, y, "reposition-vote scores (EVERY friendly pill)", "topleft", 200, 200, 200, 225)
    y = y + dy
    viz.hud_text("reposition_scores_hud", x, y,
      string.format("%-5s %-7s %-10s %-5s %-3s", "pill", "score", "tile", "cat", "go"),
      "topleft", 175, 175, 175, 215)
    local tn = state._repo_topN
    if tn and #tn > 0 then
      local shown_winner = false
      for i = 1, #tn do
        local c = tn[i]
        y = y + dy
        local is_winner = c.eligible and not shown_winner
                          and not (state._repo_surplus_block and not c.front_iso)  -- C.REPOSITION_REQUIRE_BACK_SURPLUS
        if is_winner then shown_winner = true end
        local r, g, b
        if not c.eligible then r, g, b = 140, 140, 150
        elseif is_winner  then r, g, b = 255, 220, 120
        else                   r, g, b = 190, 210, 180 end
        viz.hud_text("reposition_scores_hud", x, y,
          string.format("p%-4s %-7.0f (%d,%d) %-5s %-3s", tostring(c.pid),
                        c.score or 0, c.mx, c.my, tostring(c.cat),
                        c.eligible and (c.can_carry and "yes" or "-") or "n/a"),
          "topleft", r, g, b, 235)
      end
    else
      y = y + dy
      viz.hud_text("reposition_scores_hud", x, y, "(none — no friendly pills)",
        "topleft", 150, 150, 150, 200)
    end
  end

  -- (d) reposition_votes: per-ally vote table. One colored square per ally
  -- (yellow = vote ongoing, green = passed, red = failed) + a notes column
  -- (initiating / voted YES|NO; for THIS bot, the reason it voted that way).
  if viz.is_on and viz.is_on("reposition_votes") and viz.hud_text then
    local x, y, dy = 470, 470, 14
    local my, act, panel = state._repo_my_vote, state._repo_active, state._repo_vote_panel
    local status, vpid, initiator, yes_set, no_set
    if my then
      status, vpid, initiator, yes_set, no_set = "ongoing", my.pid, info.player_number, my.yes_set, my.no_set
    elseif act then
      status, vpid, initiator = "ongoing", act.pid, act.from
    elseif panel and now <= panel.until_tick then
      status, vpid, initiator, yes_set, no_set = (panel.pass and "pass" or "fail"), panel.pid, panel.from, panel.yes, panel.no
    else
      status = "idle"
    end
    -- Vote-lifecycle color: yellow ongoing -> green pass / red fail; gray idle.
    local sr, sg, sb = 130, 130, 130
    if     status == "ongoing" then sr, sg, sb = 235, 215, 80
    elseif status == "pass"    then sr, sg, sb = 100, 230, 120
    elseif status == "fail"    then sr, sg, sb = 235, 90, 90 end

    viz.hud_text("reposition_votes", x, y,
      vpid and string.format("REPOSITION VOTE pill#%d  [%s]", vpid, string.upper(status))
            or "REPOSITION VOTE  (idle)",
      "topleft", sr, sg, sb, 245)
    y = y + dy

    -- Participant set: self + every fresh ally, sorted.
    local self_pn = info.player_number
    local pns, seen = {}, {}
    if self_pn then pns[#pns + 1] = self_pn; seen[self_pn] = true end
    if ally_state.iter_active then
      for pn in ally_state.iter_active(now, 1750) do
        if not seen[pn] then pns[#pns + 1] = pn; seen[pn] = true end
      end
    end
    table.sort(pns)
    local rx = state._repo_rx_votes
    for _, pn in ipairs(pns) do
      local voted_yes, voted_no, reason
      if yes_set and yes_set[pn] then voted_yes = true end
      if no_set  and no_set[pn]  then voted_no  = true end
      if not voted_yes and not voted_no and rx and rx[pn] and rx[pn].pid == vpid then
        if rx[pn].no then voted_no = true else voted_yes = true end
      end
      if pn == self_pn and pn ~= initiator and state._repo_my_ballot
         and state._repo_my_ballot.pid == vpid then
        voted_yes = not state._repo_my_ballot.no
        voted_no  = state._repo_my_ballot.no
        reason    = state._repo_my_ballot.reason
      end
      local note
      if pn == initiator and vpid then
        note = "INITIATING vote"
        if pn == self_pn and my then note = note .. string.format("  (NO=%d YES=%d)", count_set(my.no_set), count_set(my.yes_set)) end
      elseif voted_no then
        note = "voted NO" .. (reason and ("  (" .. reason .. ")") or "")
      elseif voted_yes then
        note = "voted YES" .. (reason and ("  (" .. reason .. ")") or "")
      elseif status == "ongoing" then
        note = "(awaiting)"
      else
        note = "-"
      end
      -- col 1: the status-colored square; col 2: label + notes (neutral).
      viz.hud_text("reposition_votes", x, y, "[#]", "topleft", sr, sg, sb, 245)
      viz.hud_text("reposition_votes", x + 28, y,
        string.format("%-3s %s", (pn == self_pn) and "me" or ("p" .. pn), note),
        "topleft", 215, 215, 215, 235)
      y = y + dy
    end
  end
end

return M
