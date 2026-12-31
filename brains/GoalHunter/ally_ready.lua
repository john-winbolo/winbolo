-- =========================================================================
-- ally_ready.lua -- C.ALLY_READY_SKIP_WALLS (Andrew, 2026-12-30)
--
-- "bots need to figure out that the ally is also ready to do a double take
-- and not build walls ... if an ally is within ~9 tiles of an enemy pillbox
-- and facing in its general direction".
--
-- An ally that stands near the pill of our take and points at it is ready to
-- attack. Two tanks on one pill need no wall shield, the same as a blitz
-- whose soldier is in position (BLITZ_ABORT_BUILD_ON_READY). In a blitz the
-- bots tell each other they are ready; a human sends no such message, so
-- this file reads it from what the bot sees.
--
-- READY = an allied tank in view, within ALLY_READY_TILES squares of the pill
-- (straight line, centre to centre), whose facing is within ALLY_READY_DEG
-- degrees of the line to the pill, for ALLY_READY_TICKS brain ticks without a
-- break. It ends when that was false for ALLY_READY_TICKS in a row, so a short
-- turn of the ally does not make the bot change its mind. The engine gives an ally's facing in 16 directions (the drawn tank),
-- so the real heading can be up to 11.25 degrees further off. An ally BOT
-- also has to have this pill as its own attack_pill target: a bot that
-- repairs or drives past can point at the pill by chance.
--
-- What attack.lua does with it, on a protected take only:
--   * gather_trees: stop gathering, go to the approach point;
--   * the wall commit at the end of approach: build no walls;
--   * build_walls: drop the rest of the walls.
-- A blocker of the take that stands is still used (fire from cover); with
-- none the take is a plain charge. The armour and ammo checks stay. If the
-- ally is gone before the charge, the take returns to the approach point and
-- its walls (M.lost). A take in a blitz keeps the blitz rules for ally bots
-- (they send their own ready message); a ready human ends the wait, and the
-- commander sends GO.
--
-- Past the walls, three more rules (2026-12-30):
--   * ALLY_READY_FAST_IN: the last stretch at full speed (steering.lua,
--     in_range_position), and M.fire_from_here when a shot already hits;
--   * ALLY_READY_NO_FARM: M.no_farm, read by the builder's tree harvests;
--   * ALLY_READY_HOLD_LGM: M.hold_lgm, read by attack.lua's enemy-builder rule.
--
-- Logs: ALLY_READY_ON, ALLY_READY_OFF, ALLY_READY_GO, ALLY_READY_LOST,
-- ALLY_READY_FIRE_HERE, ALLY_READY_NO_FARM, ALLY_READY_HOLD_LGM.
-- =========================================================================
local C = require("constants")
local U = require("util")
local ally_state = require("ally_state")
local print2 = require("print2")

local M = {}

-- Heading in brads from an engine tank frame (0-15, +16 on a boat), or nil
-- for a dead tank's frame.
function M.frame_brads(frame)
  if not frame or frame < 0 or frame > 31 then return nil end
  return (frame % 16) * 16
end

-- Distance in squares and heading error in degrees of tank object ob to the
-- centre of pill square (mx,my); the error is nil when the frame has none.
function M.measure(ob, mx, my)
  local dx = (mx + 0.5) - ob.x / 256
  local dy = (my + 0.5) - ob.y / 256
  local dist = math.sqrt(dx * dx + dy * dy)
  local face = M.frame_brads(ob.direction)
  if not face then return dist, nil end
  local want = math.atan2(dx, -dy) * 128 / math.pi
  local off = math.abs((face - want + 128) % 256 - 128)
  return dist, off * 360 / 256
end

-- Once per think, before attack.update_attack_substate.
function M.update(state, world, info, now)
  if not C.ALLY_READY_SKIP_WALLS then return end
  local g = state.goal
  local tid = g and g.kind == "attack_pill" and g.target_id
  local p = tid and world and world.pills and world.pills[tid]
  if not (p and p.mx and not p.in_tank and (p.health or 0) > 0) then
    state._ally_ready = nil
    return
  end
  local r = state._ally_ready
  if not r or r.tid ~= tid then
    r = { tid = tid, by = {} }
    state._ally_ready = r
  end
  local allies, bots, me = info.allies or 0, info.player_bots or 0, info.player_number
  local OT, OH = _G.OBJECT_TANK, _G.OBJECT_HOSTILE or 0
  for _, ob in ipairs(info.objects or {}) do
    local pn = ob.idnum or -1
    if ob.type == OT and pn >= 0 and pn ~= me
       and bit.band(ob.info or 0, OH) == 0
       and bit.band(allies, bit.lshift(1, pn)) ~= 0 then
      local dist, off = M.measure(ob, p.mx, p.my)
      local ok = off and dist <= C.ALLY_READY_TILES and off <= C.ALLY_READY_DEG
      local bot = bit.band(bots, bit.lshift(1, pn)) ~= 0
      if ok and bot then
        ok = ally_state.get_key(pn, "goal") == "attack_pill"
             and tonumber(ally_state.get_key(pn, "target") or "") == tid
      end
      if ok then
        local e = r.by[pn]
        if not e then e = { since = now }; r.by[pn] = e end
        e.last, e.bot = now, bot
        if not e.on and now - e.since >= C.ALLY_READY_TICKS then
          e.on = true
          print2(string.format("ALLY_READY_ON t=%d pill=#%s p%d dist=%.1f off=%.0f deg", now, tostring(tid), pn, dist, off))
        end
      end
    end
  end
  for pn, e in pairs(r.by) do
    if e.last ~= now and (not e.on or now - e.last >= C.ALLY_READY_TICKS) then
      if e.on then
        print2(string.format("ALLY_READY_OFF t=%d pill=#%s p%d held=%d", now, tostring(tid), pn, e.last - e.since))
      end
      r.by[pn] = nil
    end
  end
end

-- The player number of an ally ready on pill tid now, or nil. The lowest
-- number when more than one is ready. humans_only: ally bots do not count.
function M.ready(state, tid, humans_only)
  if not C.ALLY_READY_SKIP_WALLS then return nil end
  local r = state._ally_ready
  if not r or r.tid ~= tid then return nil end
  local best
  for pn, e in pairs(r.by) do
    if e.on and not (humans_only and e.bot) and (not best or pn < best) then best = pn end
  end
  return best
end

-- A square that covers a take: a wall, a half wall, or a live pill of ours.
local function covers(world, list)
  for _, q in ipairs(list or {}) do
    local tt = U.ttype(q.mx, q.my)
    if tt == C.T_BUILDING or tt == C.T_HALFBUILD or tt == C.T_PILLBOX
       or require("pill_cover").square_walls(world, q.mx, q.my) > 0 then
      return true
    end
  end
  return false
end

-- Does a blocker of this take stand: one the plan found, or one it built?
function M.have_blocker(goal, world)
  local w = goal._shield_scan and goal._shield_scan.best
  local aim = w and w.best_aim_idx and w.aims and w.aims[w.best_aim_idx]
  return covers(world, aim and aim.blockers)
      or covers(world, aim and aim.potential_blockers)
      or covers(world, goal._wall_build_list)
end

-- Skip the walls and engage: the take goes to aim. where = the log's word.
function M.go(state, goal, world, now, where)
  local pn = M.ready(state, goal.target_id, goal._blitz)
  if not (pn and goal._is_ppt) then return false end
  local cover = M.have_blocker(goal, world)
  goal.wall_shield, goal.wall_mx, goal.wall_my = false, nil, nil
  goal._ally_ready_go = { pn = pn, tick = now, cover = cover }
  if not cover then goal._is_ppt = false end
  if goal._blitz then
    goal._blitz, goal._blitz_solo = false, true
    if state.squad_role == "c" then state.squad_blitz_go = true end
  end
  goal.substate = "aim"
  goal.aim_tick = now
  goal._aim_locked = nil
  print2(string.format("ALLY_READY_GO t=%d pill=#%s p%d at=%s wall=%s/%s -> %s", now, tostring(goal.target_id), pn, where,
    tostring(goal._wall_build_idx or 0), tostring(goal._wall_build_list and #goal._wall_build_list or 0),
    cover and "fire from cover" or "charge"))
  return true
end

-- Still in aim and the ally is gone: back to the approach point and the
-- walls. True when it changed the substate.
function M.lost(state, goal, now)
  local ag = goal._ally_ready_go
  if not ag or M.ready(state, goal.target_id) then return false end
  goal._ally_ready_go = nil
  if ag.cover then return false end   -- the take fires from cover anyway
  goal._is_ppt = true
  goal._wall_build_list = nil         -- built again from the plan; walls that stand are skipped
  goal.substate = "approach"
  goal._aim_locked = nil
  print2(string.format("ALLY_READY_LOST t=%d pill=#%s p%d after=%d -> approach (walls)", now, tostring(goal.target_id), ag.pn, now - ag.tick))
  return true
end

-- The ready ally of the running take, or nil.
local function take_ally(state)
  local g = state.goal
  if not (g and g.kind == "attack_pill") then return nil end
  return M.ready(state, g.target_id)
end

-- C.ALLY_READY_FAST_IN: drive the last stretch at full speed?
function M.fast_in(state)
  return C.ALLY_READY_FAST_IN and take_ally(state) ~= nil
end

-- C.ALLY_READY_FAST_IN: shoot from where the tank stops if it brakes now?
-- clear_aim(ox, oy, pmx, pmy, world, prefer) -> aim index, awx, awy, trees
-- (attack.lua clear_aim_from_world). A tree on the line costs a shell and
-- time, so only a line with none counts. clear_aim does not test the range,
-- so reaches(ox, oy, wx, wy) flies the shell: it must reach the pill from a
-- point FIRE_BACK_WU farther back, as the tank can stop a little short.
-- Returns the index and its point.
local FIRE_BACK_WU = 12
function M.fire_from_here(state, goal, world, info, pmx, pmy, clear_aim, stop, reaches)
  if not M.fast_in(state) then return nil end
  local sx, sy = stop(info)
  local idx, awx, awy, trees = clear_aim(sx, sy, pmx, pmy, world, goal.aim_idx)
  if not idx or (trees or 0) > 0 then return nil end
  local dx, dy = sx - awx, sy - awy
  local d = math.sqrt(dx * dx + dy * dy)
  if d < 1 then return nil end
  local bx = math.floor(sx + dx / d * FIRE_BACK_WU + 0.5)
  local by = math.floor(sy + dy / d * FIRE_BACK_WU + 0.5)
  if reaches(bx, by, awx, awy) then return idx, awx, awy end
  return nil
end

-- C.ALLY_READY_NO_FARM: no tree harvest now? It starts as soon as the ally is
-- ready, on the approach too: a builder sent just before the last stretch is
-- still out when the tanks shoot. Once true it stays true for this take (the
-- goal carries the mark) until the pill is dead.
function M.no_farm(state, world, now)
  if not (C.ALLY_READY_SKIP_WALLS and C.ALLY_READY_NO_FARM) then return false end
  local g = state.goal
  if not (g and g.kind == "attack_pill") then return false end
  if not g._ally_no_farm then
    local pn = take_ally(state)
    if not pn then return false end
    g._ally_no_farm = true
    print2(string.format("ALLY_READY_NO_FARM t=%d pill=#%s p%d sub=%s", now or 0, tostring(g.target_id), pn, tostring(g.substate)))
  end
  local p = world and world.pills and world.pills[g.target_id]
  return not (p and (p.health or 0) <= 0)
end

-- C.ALLY_READY_HOLD_LGM: stay on the pill although an enemy builder is near it?
function M.hold_lgm(state, goal, now, mx, my)
  if not C.ALLY_READY_HOLD_LGM then return false end
  local pn = M.ready(state, goal.target_id)
  if not pn then return false end
  if goal._ally_hold_sub ~= goal.substate then
    goal._ally_hold_sub = goal.substate
    print2(string.format("ALLY_READY_HOLD_LGM t=%d pill=#%s p%d sub=%s lgm@(%d,%d)", now, tostring(goal.target_id), pn,
      tostring(goal.substate), mx or -1, my or -1))
  end
  return true
end

return M
