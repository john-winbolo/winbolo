-- shield_first.lua -- C.SHIELD_WALL_BEFORE_PAD (2026-12-15, Andrew).
--
-- Andrew (REFIT, hvm14 g03 case B): "we need to teach the bots the proper
-- way is to build the block FIRST while out of range". Before this rule the
-- base shield armed only with the tank on the base (builder.lua
-- base_shield_any_goal), so the tank drove into the pill's fire, sat on the
-- base, and the wall came after the pill's first shot (base_shield_v2 gate
-- first_fire).
--
-- On: refuel_at_base to an own base that exactly one live, deployed
-- hostile/neutral pill reaches (PILL_FIRE_RANGE + REFUEL_PAD_TANK_OFFSET
-- from the base square, the goals.lua refuel_single_pill_free rule), with a
-- wall plan for that pill (goals.lua refuel_wall_trip = builder.bsv2_pick,
-- the shield arm's own pick, from the base):
--   * builder.lua set_mode sends the builder to the first planned wall
--     square that is not solid (b.mode = "base_shield", b.wall_target: the
--     base_shield wall dispatch, with its trees, reach, path-danger and
--     keep-out gates; a forest square is harvested first);
--   * steering.lua holds the tank outside the pill's fire range
--     (PILL_FIRE_RANGE squares from the pill centre): it brakes when the
--     stop point if it brakes now (cpathfinder.predict_stop) is in range;
--   * once every planned wall square is solid (a wall or a damaged wall),
--     the tank drives onto the base; the on-base shield then finds the wall
--     up and keeps it (repair / rebuild).
-- The pill does not fire while the tank is out of its range, so the
-- base_shield_v2 first_fire wait never applies to this wall: the build is
-- sent by the base_shield wall dispatch, not by the sustain loop's gate.
--
-- No wall-first and no drive-in when the pill is too angry for the shield
-- by our arrival (base_shield_v2.start_skip, BASE_SHIELD_ANGRY_SKIP): the
-- base is blocked for refuel until the predicted calm time and the refuel
-- goal is dropped (SKIP why=angry).
-- Today's behaviour (drive in, shield on the base) when: the knob is off;
-- the builder is dead; the trees are short (BASE_SHIELD_BUILD_COST) with
-- the builder in; no plan, or the plan is for another pill; a planned wall
-- square is river (it needs a road first); no way off the base with the
-- walls up (builder.base_shield_exit_ok); the tank is already in the pill's
-- range at the start; or the builder stays in the tank, not sent, for
-- BSV2_NO_REACH_WAIT_GT brain ticks. No new numbers.
--
-- Log lines (print2, debug brains only), one shared id "<player>.<n>" per
-- use, for the hvm analysis (Andrew, Dec 15):
--   SHIELD_WALL_FIRST_SKIP  one per trip: the rule could apply (one pill
--                           reaches the base) but falls back; why=...
--   SHIELD_WALL_FIRST_START the use starts (tank, base, pill, walls,
--                           armour, the standoff ring)
--   SHIELD_WALL_FIRST_WAIT  on each change of hold / builder state / wall
--                           square while waiting (hold= the tank's point)
--   SHIELD_WALL_FIRST_UP    every planned wall square is solid
--   SHIELD_WALL_FIRST_END   outcome= refuelled | left_unrefuelled |
--                           tank_died | builder_died | gave_up:<why>;
--                           hits = armour drops while in the pill's range
local C   = require("constants")
local U   = require("util")
local bit = require("bit")
local cpf = require("cpathfinder")
local print2 = require("print2")

local M = {}

local function solid(mx, my)
  local t = U.ttype(mx, my)
  return t == C.T_BUILDING or t == C.T_HALFBUILD
end

local function pill_live(world, q)
  for _, p in pairs(world and world.pills or {}) do
    if p.mx == q.mx and p.my == q.my then
      return (p.health or 0) > 0 and not p.in_tank
             and (p.owner == "hostile" or p.owner == "neutral")
    end
  end
  return false
end

-- The one pill that reaches base (mx,my) (goals.lua refuel_single_pill_free's
-- filter and distance), or nil and the count.
local function reaching_pill(world, mx, my)
  local thresh = C.PILL_FIRE_RANGE + C.REFUEL_PAD_TANK_OFFSET
  local p, n = nil, 0
  for _, q in pairs(world and world.pills or {}) do
    if (q.owner == "hostile" or q.owner == "neutral") and (q.health or 0) > 0
       and not q.in_tank and not q.carrier and not q._synth_carry
       and q.mx and q.my and U.edist(q.mx, q.my, mx, my) <= thresh then
      n = n + 1
      p = q
    end
  end
  if n == 1 then return p, 1 end
  return nil, n
end

-- The pill's fire range from its centre, world units.
local function range_wu()
  return C.PILL_FIRE_RANGE * 256
end

local function walls_str(walls)
  local wl = {}
  for _, w in ipairs(walls or {}) do wl[#wl + 1] = string.format("(%d,%d)", w.mx, w.my) end
  return #wl > 0 and table.concat(wl, "+") or "-"
end

local function man_str(info)
  local s = info.man_status
  if s == C.LGM_INTANK then return "in_tank" end
  if s == C.LGM_DEAD then return "dead" end
  return "out" .. tostring(s)
end

local function tank_str(info)
  return string.format("(%.2f,%.2f)", info.tankx / 256, info.tanky / 256)
end

local function pdist(info, pill)
  return U.wdist(info.tankx, info.tanky, U.m2w(pill.mx), U.m2w(pill.my)) / 256
end

-- SKIP: once per trip (P) for one reason.
local function skip(state, P, info, why, extra)
  P.done = why
  if P.pill then
    print2(string.format("SHIELD_WALL_FIRST_SKIP t=%d base=(%d,%d) pill=(%d,%d) tank=%s armour=%d trees=%d builder=%s why=%s%s",
      state.tick or 0, P.bmx, P.bmy, P.pill.mx, P.pill.my, tank_str(info), info.armour or 0,
      info.trees or 0, man_str(info), why, extra and (" " .. extra) or ""))
  end
  return nil
end

-- END the open use (state._swf_use).
local function finish(state, info, outcome)
  local S = state._swf_use
  if not S then return end
  state._swf_use = nil
  local now = state.tick or 0
  print2(string.format("SHIELD_WALL_FIRST_END t=%d id=%s base=(%d,%d) pill=(%d,%d) outcome=%s hits=%d armour=%s armour_start=%d up=%s dur=%d",
    now, S.id, S.bmx, S.bmy, S.pill.mx, S.pill.my, outcome, S.hits,
    info and tostring(info.armour) or "-", S.arm0, S.t_up and tostring(S.t_up - S.t0) or "-", now - S.t0))
end

-- Each tick (builder.lua set_mode, knob on): the open use's hit count, the
-- base arrival, and its END when the refuel goal for its base ends.
function M.track(state, world, info, goal)
  local S = state._swf_use
  if not S or not info or not info.tankx then return end
  local arm = info.armour or 0
  if S.last_arm and arm < S.last_arm and pdist(info, S.pill) <= C.PILL_FIRE_RANGE then
    S.hits = S.hits + 1
  end
  S.last_arm = arm
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  if tmx == S.bmx and tmy == S.bmy then
    if not S.on_arm then S.on_arm, S.on_sh = arm, info.shells or 0 end
    if arm > S.on_arm or (info.shells or 0) > S.on_sh then S.drank = true end
  end
  -- C.BASE_SHIELD_V2_SCHED: from the tick the walls stand (S.t_up) until
  -- the loop on the pad (state._bss) takes over, count the pill's hits on
  -- them with the loop's own tracker (base_shield_v2.track: the full wall
  -- seen, then each pill fire that lands on it). The walls stop the shells
  -- at the tank on the drive in; without this the loop met a half wall it
  -- never saw full (hits -1, unknown: 1 left, the worst case) and repaired
  -- it at its first gap (arena bsv2_shield_a_corner, 2026-12-17: 2 hits).
  if C.BASE_SHIELD_V2_SCHED and S.t_up and S.walls and not state._bss then
    require("base_shield_v2").track(state, world, info, S, state.tick or 0,
      require("live_physics").context(info, {}))
  end
  if not goal or goal.kind ~= "refuel_at_base" or goal.mx ~= S.bmx or goal.my ~= S.bmy then
    finish(state, info, S.drank and "refuelled" or "left_unrefuelled")
  end
end

-- init.lua's dead-tick block: the tank died with a use open.
function M.on_death(state, info)
  if state._swf_use then finish(state, info, "tank_died") end
end

-- A use ends early: the rule gives up and today's behaviour takes over.
local function give_up(state, P, info, outcome)
  P.done = outcome
  finish(state, info, outcome)
  return nil
end

-- P (state._swbp) while the rule holds the tank for goal's base; nil
-- otherwise. P.todo is the next wall square to build. Once a trip's rule
-- ends (P.done), it stays off until the goal base changes.
function M.active(state, world, info, goal)
  if not C.SHIELD_WALL_BEFORE_PAD then return nil end
  local now = state.tick or 0
  local P = state._swbp
  if P and P.tick == now then return P.on and P or nil end
  if not goal or goal.kind ~= "refuel_at_base" or not goal.mx or not goal.my
     or not (info and info.tankx and info.tanky) then
    state._swbp = nil
    return nil
  end
  local key = goal.my * 256 + goal.mx
  if not P or P.key ~= key then
    P = { key = key, bmx = goal.mx, bmy = goal.my }
    state._swbp = P
  end
  P.tick, P.on = now, false
  if P.done then return nil end
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  local be = world and world.base_at and world.base_at[goal.my * C.MAP_W + goal.mx]
  if not (be and be.base and be.base.owner == "friendly") then P.done = "not_ours"; return nil end
  if not P.pill then
    local rp = reaching_pill(world, goal.mx, goal.my)
    if not rp then P.done = "pills"; return nil end
    P.pill = { mx = rp.mx, my = rp.my }
  end
  local use = state._swf_use
  if use and use.key ~= key then use = nil end
  if tmx == goal.mx and tmy == goal.my then
    -- On the base: the on-base shield takes over (the use, if any, stays
    -- open until the refuel goal ends: M.track).
    if not use then return skip(state, P, info, "on_base") end
    P.done = "on_base"
    return nil
  end
  if use and not pill_live(world, P.pill) then return give_up(state, P, info, "gave_up:pill_gone") end
  -- The angry-pill start gate (base_shield_v2.start_skip, the
  -- BASE_SHIELD_ANGRY_SKIP test the refuel pick uses; Andrew, Dec 17: "if
  -- we know it's that angry don't even try"): a pill too angry for the
  -- shield by our arrival gets no wall-first send and no drive-in. The base
  -- is blocked for refuel until the predicted calm time (start_skip), and
  -- the committed refuel goal is dropped on the next think (the
  -- BSV2_LEAVE_DROP_GOAL mark, base_shield_v2.leave_drops_goal). The test
  -- runs before START and again each tick of an open use while the builder
  -- is still in the tank (the pill's anger is seen as its hits come in; a
  -- builder already sent is not recalled).
  if (not use or info.man_status == C.LGM_INTANK) and C.BASE_SHIELD_V2_STAY and C.BASE_SHIELD_V2_PLAN
     and require("base_shield_v2").start_skip(state, world, info, { mx = goal.mx, my = goal.my },
                                              tmx, tmy, now) then
    if C.BSV2_LEAVE_DROP_GOAL then
      state._bsv2_leave = { mx = goal.mx, my = goal.my, t = now, why = "angry" }
    end
    if use then return give_up(state, P, info, "gave_up:angry") end
    return skip(state, P, info, "angry")
  end
  if not P.walls then
    local sp, _, _, walls = require("goals").refuel_wall_trip(state, world, goal.mx, goal.my)
    if not sp or not walls or #walls == 0 then return skip(state, P, info, "no_plan") end
    if sp.mx ~= P.pill.mx or sp.my ~= P.pill.my then
      return skip(state, P, info, "plan_other_pill", string.format("plan_pill=(%d,%d)", sp.mx, sp.my))
    end
    local ws = {}
    for _, w in ipairs(walls) do
      if U.ttype(w.mx, w.my) == C.T_RIVER then
        return skip(state, P, info, "river_wall", "walls=" .. walls_str(walls))
      end
      ws[#ws + 1] = { mx = w.mx, my = w.my }
    end
    local w1, w2 = ws[1], ws[2]
    if not require("builder").base_shield_exit_ok(world, goal.mx, goal.my, w1.mx, w1.my,
                                                  w2 and w2.mx, w2 and w2.my) then
      return skip(state, P, info, "no_exit", "walls=" .. walls_str(ws))
    end
    P.walls = ws
  end
  local todo
  for _, w in ipairs(P.walls) do
    if not solid(w.mx, w.my) then todo = w; break end
  end
  if not todo then
    if use then
      if not use.t_up then
        use.t_up = now
        use.walls = P.walls   -- M.track: the hit count from here
        print2(string.format("SHIELD_WALL_FIRST_UP t=%d id=%s base=(%d,%d) pill=(%d,%d) walls=%s wait=%d tank=%s dist=%.2f armour=%d hits=%d",
          now, use.id, use.bmx, use.bmy, use.pill.mx, use.pill.my, walls_str(P.walls), now - use.t0,
          tank_str(info), pdist(info, P.pill), info.armour or 0, use.hits))
      end
      P.done = "walls_up"
      return nil
    end
    return skip(state, P, info, "walls_standing", "walls=" .. walls_str(P.walls))
  end
  if info.man_status == C.LGM_DEAD then
    if use then return give_up(state, P, info, "builder_died") end
    return skip(state, P, info, "no_builder")
  end
  local man_in = info.man_status == C.LGM_INTANK
  if man_in and (info.trees or 0) < C.BASE_SHIELD_BUILD_COST then
    if use then return give_up(state, P, info, "gave_up:trees") end
    return skip(state, P, info, "no_trees", string.format("need=%d", C.BASE_SHIELD_BUILD_COST))
  end
  if not use then
    local d = pdist(info, P.pill)
    if d <= C.PILL_FIRE_RANGE then
      return skip(state, P, info, "in_range", string.format("dist=%.2f", d))
    end
    state._swf_n = (state._swf_n or 0) + 1
    use = { id = string.format("%s.%d", tostring(info.player_number or "?"), state._swf_n),
            key = key, bmx = goal.mx, bmy = goal.my, pill = P.pill, t0 = now,
            arm0 = info.armour or 0, hits = 0, last_arm = info.armour or 0 }
    state._swf_use = use
    print2(string.format("SHIELD_WALL_FIRST_START t=%d id=%s tank=%s base=(%d,%d) pill=(%d,%d) walls=%s armour=%d shells=%d trees=%d builder=%s dist=%.2f standoff=ring r=%d from pill",
      now, use.id, tank_str(info), goal.mx, goal.my, P.pill.mx, P.pill.my, walls_str(P.walls),
      info.armour or 0, info.shells or 0, info.trees or 0, man_str(info), d, C.PILL_FIRE_RANGE))
  end
  -- The builder stays in, not sent, too long: today's behaviour.
  if man_in then
    P.wait0 = P.wait0 or now
    if now - P.wait0 >= C.BSV2_NO_REACH_WAIT_GT then
      return give_up(state, P, info, "gave_up:no_dispatch")
    end
  else
    P.wait0 = nil
  end
  P.todo, P.on = todo, true
  local ws = man_str(info) .. "|" .. todo.mx .. "," .. todo.my .. "|" .. tostring(P.held == true)
  if ws ~= use.wait_key then
    use.wait_key = ws
    print2(string.format("SHIELD_WALL_FIRST_WAIT t=%d id=%s waited=%d hold=%s tank=%s dist=%.2f speed=%d builder=%s wall=(%d,%d) armour=%d trees=%d",
      now, use.id, now - use.t0, P.held and tank_str(info) or "no", tank_str(info), pdist(info, P.pill),
      info.speed or 0, man_str(info), todo.mx, todo.my, info.armour or 0, info.trees or 0))
  end
  return P
end

-- true while the tank must brake: in the pill's fire range now, or the
-- stop point if it brakes now is.
function M.hold(state, info, P)
  local pwx, pwy = U.m2w(P.pill.mx), U.m2w(P.pill.my)
  local R = range_wu()
  local h = U.wdist(info.tankx, info.tanky, pwx, pwy) <= R
  if not h and (info.speed or 0) > 0 then
    local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
    local tcap = (C.TERRAIN_SPEED and C.TERRAIN_SPEED[U.ttype(tmx, tmy)]) or 16
    local psx, psy = cpf.predict_stop(info.tankx, info.tanky, info.tank_angle or info.direction or 0,
                                      (info.speed or 0) / 4, tcap)
    h = psx ~= nil and U.wdist(psx, psy, pwx, pwy) <= R
  end
  P.held = h
  return h
end

return M
