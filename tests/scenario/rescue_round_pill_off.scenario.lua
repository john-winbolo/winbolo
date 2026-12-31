-- Scenario script for tests/scenario/maps/rescue_round_pill_off.map
-- (made by tests/generate_rescue_round_pill_map.py).
--
-- WHAT IT TESTS: knob LGM_RESCUE_ROUND_OWN_PILL, OFF (the bug). Our own live pill stands
-- between our builder and our tank, so he cannot walk in: lgm.c
-- lgmReturnStepCore walks him straight at the tank one axis at a time, and
-- a live pill square has man speed 0. The g47 standstill (hvm4 g47, Bobs
-- Country Bunker, p0, 16.8 min, 62 s): builder (141,127), our pill
-- (141,128), tank (141,129), our pill (142,129), forest round them. The
-- rescue path treats pills as an overlay cost, not as solid, so it sent
-- the tank into the corner between the two pills, and the tank pushed
-- there until the pill died. With the knob on the tank drives round the
-- pill to a square the builder can walk to.
--
-- THE GROUND. The 11x11 squares round g47, moved so the builder's square
-- is (126,120): builder (126,120), our pill (126,121), tank (126,122), our
-- pill (127,122). Open grass outside, our base at (130,140).
--
-- THE SET-UP. The tank is put on (126,122) with our pill on (127,122), and
-- the builder is sent to cut the tree on (126,120). The tick he turns for
-- home, our second pill goes down on (126,121), between him and the tank,
-- and the tank is put back on (126,122) and stopped.
--
-- PASS: the builder is back in the tank within HOME_LIMIT ticks of the
-- pill going down.
--
-- GATE: ticks=6000 bots=0 ai=yesfull gametype=open expect=fail knob off: the tank pushes at the pill corner, the builder stays out

local BOT_BRAIN = "../brains/GoalHunter/init.lua"
local TOKENS = "cfg=PILL_REPOSITION_ENABLED=false;cfg=LGM_RESCUE_ROUND_OWN_PILL=false"
local BUILDER_SQ = { 126, 120 }
local PILL_N = { 126, 121 }
local TANK_SQ = { 126, 122 }
local PILL_E = { 127, 122 }
local SETUP_TICK = 120
local HOME_LIMIT = 1500
local TRACE_EVERY = 250
local p0 = 0

local placed = false
local sent = false
local blocked_at = nil
local home_at = nil
local next_trace = 0

function on_setup(g)
  for i = 1, g.num_bases() do
    if g.base(i) then
      g.set_base_owner(i, p0)
      g.set_base_stock(i, 90, 90, 90)
    end
  end
  g.spawn_bot{ slot = p0, name = "Bot", team = 0, brain = BOT_BRAIN,
               init = g.init_tokens(TOKENS) }
end

function on_choose_start(g, p)
  if p == p0 then return 1 end
  return nil
end

function on_tick(g, tick)
  local tk = g.tank(p0)
  if not tk or tk.dead then return end
  local bd = g.builder(p0)
  if not placed then
    if tick < SETUP_TICK or tk.boat or not bd or bd.state ~= "in_tank" then return end
    g.add_pill(PILL_E[1], PILL_E[2], p0, 15)
    g.teleport(p0, TANK_SQ[1], TANK_SQ[2], 64)
    g.set_speed(p0, 0)
    placed = true
    return
  end
  if not sent then
    if bd and bd.state == "in_tank" then
      g.builder_order(p0, "trees", BUILDER_SQ[1], BUILDER_SQ[2])
      sent = true
      g.log(string.format("RESCUE_ROUND builder sent t=%d", tick))
    end
    return
  end
  if not blocked_at then
    if bd and bd.state == "returning" and bd.mx == BUILDER_SQ[1] and bd.my == BUILDER_SQ[2] then
      g.add_pill(PILL_N[1], PILL_N[2], p0, 15)
      g.teleport(p0, TANK_SQ[1], TANK_SQ[2], 64)
      g.set_speed(p0, 0)
      blocked_at = tick
      g.log(string.format("RESCUE_ROUND pill between t=%d builder (%d,%d)", tick, bd.mx, bd.my))
    elseif bd and bd.state == "in_tank" then
      sent = false
    end
    return
  end
  if bd and bd.state == "in_tank" and not home_at then
    home_at = tick
    g.log(string.format("RESCUE_ROUND builder home t=%d (%d ticks)", tick, tick - blocked_at))
  end
  if tick >= next_trace and not home_at then
    next_trace = tick + TRACE_EVERY
    g.log(string.format("RESCUE_ROUND trace t=%d builder=%s (%s,%s) tank (%d,%d)",
                        tick, bd and bd.state or "nil", tostring(bd and bd.mx),
                        tostring(bd and bd.my), tk.mx, tk.my))
  end
end

VERDICT_CHECK = function(g)
  if not blocked_at then
    return false, "the pill never went down between builder and tank"
  end
  if not home_at or home_at - blocked_at > HOME_LIMIT then
    return false, string.format("builder not home within %d ticks of t=%d (home %s)",
                                HOME_LIMIT, blocked_at, tostring(home_at))
  end
  return true, string.format("pill between t=%d, builder home t=%d (%d ticks)",
                             blocked_at, home_at, home_at - blocked_at)
end
