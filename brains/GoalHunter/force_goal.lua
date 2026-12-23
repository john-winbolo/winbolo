-- TEST_FORCE_GOAL: a test-only order that pins one bot to one goal.
--
-- A scenario sets it per bot with the init token
--   cfg=TEST_FORCE_GOAL=attack_pill:<mx>,<my>
-- (or attack_pill:<mx>:<my> -- the init-token parser splits tokens on ',' and
-- ';', so a scenario's token string must use the ':' form) and the bot then
-- attacks that pill and nothing else. It exists so a
-- scenario can replay a real game's attack (g066 #13, Dec 10) without the
-- attacker's own goal scoring wandering off: the test is about how the
-- OTHER side reacts, so the attacker must keep coming.
--
-- Two entry points, both inert while C.TEST_FORCE_GOAL is "" (the default;
-- a string, not nil, so the cfg token parser accepts a string for it):
--   M.pick(state, world, info, quiet)  goals._pick_goal_inner asks it first;
--                                      a goal here wins every replan.
--   M.lock(state, world, info, now)    init.lua calls it every think, just
--                                      before the attack substate update, so
--                                      a flee, refuel, stuck escape or
--                                      clear_attack_goal that replaced the
--                                      goal since the last think is undone.
--
-- What the order means, by the pill's state (the pill is found by its square
-- on the first think and followed by id after that, so a move after capture
-- does not lose it):
--   hostile or neutral, alive  -> attack_pill on it
--   dead (health 0, on map)    -> capture_pill on it (the capture is part of
--                                 the attack; Lead, Dec 10)
--   ours, or in a tank         -> no forced goal: the normal brain runs (it
--                                 places the pill). If the pill turns hostile
--                                 again the attack resumes.
-- C.TEST_FORCE_GOAL_RELEASE (test only, default false): the order lets go
-- for good the first time the pinned take is seen in its aim or shoot_pill
-- substate (the walls are up, the take has started). It sets
-- state._test_pins_released, which also frees TEST_FORCE_PT2_DEG
-- (pt2_attack bind()), and logs TEST_FORCE_GOAL ... released.
-- No C mirror: goal selection is Lua only (c/ has no pick_goal).
local bit = require("bitcompat")
local C = require("constants")
local U = require("util")
local print2 = require("print2")

local M = {}

-- Answers kind, mx, my or nil for a spec string. attack_pill and
-- capture_pill are taken and mean the same order (the pill's state picks the
-- goal, below); capture_pill:<mx>:<my> reads better for a dead pill (g066
-- capture #11 arena, Dec 10).
function M.parse(spec)
  if type(spec) ~= "string" then return nil end
  local kind, mx, my = spec:match("^(%a+_pill):(%d+)[,:](%d+)$")
  if kind ~= "attack_pill" and kind ~= "capture_pill" then return nil end
  return kind, tonumber(mx), tonumber(my)
end

local function S(state)
  local s = state._tfg
  if not s or s.spec ~= C.TEST_FORCE_GOAL then
    local kind, mx, my = M.parse(C.TEST_FORCE_GOAL)
    s = { spec = C.TEST_FORCE_GOAL, kind = kind, mx = mx, my = my }
    state._tfg = s
    if not kind then
      print2(string.format("TEST_FORCE_GOAL bad spec '%s' -- want attack_pill:<mx>:<my> or capture_pill:<mx>:<my>; IGNORED",
             tostring(C.TEST_FORCE_GOAL)))
    end
  end
  return s
end

-- The pill the order names: by id once known, else by square.
local function find_pill(s, world)
  local pills = world and world.pills
  if not pills then return nil end
  if s.tid and pills[s.tid] then return pills[s.tid], s.tid end
  for id, p in pairs(pills) do
    if p.mx == s.mx and p.my == s.my then
      s.tid = id
      return p, id
    end
  end
  return nil
end

local in_chain

-- TEST_FORCE_GOAL_RELEASE: true once the pinned take reached aim or
-- shoot_pill (this think or before). The goal counts as the pinned take
-- when it is attack_pill on the ordered pill or on a chain that holds it.
local function released(state, s, p, id)
  if s.released then return true end
  if not C.TEST_FORCE_GOAL_RELEASE then return false end
  local g = state.goal
  if not (g and g.kind == "attack_pill") then return false end
  local sub = g.substate
  if sub ~= "aim" and sub ~= "shoot_pill" then return false end
  if not ((g.mx == p.mx and g.my == p.my) or in_chain(g, id)) then return false end
  s.released = true
  state._test_pins_released = true
  print2(string.format("TEST_FORCE_GOAL t=%d released pill=%s (%d,%d) goal=attack_pill (%d,%d) sub=%s -- goal and PT2 angle pins off for good",
         state.tick or -1, tostring(id), p.mx, p.my, g.mx or -1, g.my or -1, sub))
  return true
end

-- TEST_FORCE_CAPTURE_YIELDS_LOW (2026-12-21, Andrew on refit_dblso on10):
-- the attack is the order; the capture after it is not. With the pill dead
-- and the tank low (shells under SHELLS_LOW or armour under ARMOUR_LOW), the
-- pin lets go and the brain picks (refuel, cover, ...). In on10 the pin held
-- capture_pill on the dead partner for 450 brain ticks with 7 shells and an
-- angry pill beside it; refuel was never scored and p3 killed p0.
local function low(info)
  if not (C.TEST_FORCE_CAPTURE_YIELDS_LOW and info) then return false end
  return (info.shells or 99) < (C.SHELLS_LOW or 19)
      or (info.armour or 99) < (C.ARMOUR_LOW or 15)
end

-- The goal the order wants this think, or nil (no order, the pill is ours,
-- the order was released, or a capture the tank is too low for).
function M.want(state, world, info)
  if (C.TEST_FORCE_GOAL or "") == "" then return nil end
  local s = S(state)
  if not s.kind then return nil end
  if s.released then return nil end
  local p, id = find_pill(s, world)
  if not p then return nil end
  if released(state, s, p, id) then return nil end
  local own = p.owner
  if own ~= "hostile" and own ~= "neutral" then return nil end
  local kind = (p.health or 0) > 0 and "attack_pill" or "capture_pill"
  if kind == "capture_pill" and low(info) then
    if not s.yield_logged then
      s.yield_logged = true
      print2(string.format("TEST_FORCE_GOAL t=%d yield capture pill=%s (%d,%d) low sh=%s arm=%s -> brain picks",
             state.tick or 0, tostring(id), p.mx, p.my, tostring(info.shells), tostring(info.armour)))
    end
    return nil
  end
  s.yield_logged = nil
  return { kind = kind, mx = p.mx, my = p.my, wx = U.m2w(p.mx), wy = U.m2w(p.my),
           target_id = id, _test_forced = true }
end

-- A pill take whose planned chain holds the ordered pill also obeys the
-- order: a double take may aim at its chain partner first, and moves to the
-- next chain pill when one dies (refit_dbl_no_blocker, Dec 18).
function in_chain(g, id)
  local ch = g._pt2
  if not (id and ch and ch.ids) then return false end
  for _, cid in ipairs(ch.ids) do if cid == id then return true end end
  return false
end

local function same(g, w)
  if not (g and w and g.kind == w.kind) then return false end
  if g.mx == w.mx and g.my == w.my then return true end
  return g.kind == "attack_pill" and in_chain(g, w.target_id)
end

function M.pick(state, world, info, quiet)
  local w = M.want(state, world, info)
  if not w then return nil end
  if same(state.goal, w) then return state.goal end
  if not quiet then
    print2(string.format("TEST_FORCE_GOAL t=%d pick %s pill=%s (%d,%d)",
           state.tick or 0, w.kind, tostring(w.target_id), w.mx, w.my))
  end
  return w
end

function M.lock(state, world, info, now)
  local w = M.want(state, world, info)
  if not w or same(state.goal, w) then return false end
  local was = state.goal and state.goal.kind or "nil"
  w.substate = w.kind == "attack_pill" and "plan_position" or nil
  state.goal = w
  state.goal_set_tick = now
  if state.pf then state.pf.status = "idle" end
  print2(string.format("TEST_FORCE_GOAL t=%d lock %s pill=%s (%d,%d) replaced=%s",
         now or -1, w.kind, tostring(w.target_id), w.mx, w.my, was))
  return true
end

-- C.TEST_GOAL_SAY (test only, default false): tell the arena each goal
-- change in chat, so a scenario can order a goal against its own events
-- (a scenario cannot read a bot's goal). Each change of kind or target is
-- queued as "<tick>:<kind>:<target>"; the queue goes out in one line,
--   "goalsay <item> <item> ...",
-- to the players in the C.TEST_GOAL_SAY mask less our own (a line to our
-- own player only is a local echo and never reaches the server), when the
-- think has no message of its own.
-- It only reports: it never changes a goal. Returns send_msg, msg_dest.
local GOAL_SAY_MAX_LEN = 120
function M.say_goal(state, now, send_msg, msg_dest)
  local mask = bit.band(C.TEST_GOAL_SAY or 0, bit.bnot(bit.lshift(1, state.player_number or 0)))
  if mask == 0 then return send_msg, msg_dest end
  local s = state._tgs
  if not s then s = { q = {} }; state._tgs = s end
  local g = state.goal
  local key = g and string.format("%s:%s", g.kind or "none", tostring(g.target_id or -1))
              or "none:-1"
  if key ~= s.last then
    s.last = key
    s.q[#s.q + 1] = string.format("%d:%s", now or 0, key)
  end
  if send_msg or #s.q == 0 then return send_msg, msg_dest end
  local parts, len = {}, 8
  while #s.q > 0 and len + #s.q[1] + 1 <= GOAL_SAY_MAX_LEN do
    len = len + #s.q[1] + 1
    parts[#parts + 1] = table.remove(s.q, 1)
  end
  if #parts == 0 then table.remove(s.q, 1); return send_msg, msg_dest end
  return "goalsay " .. table.concat(parts, " "), mask
end

return M
