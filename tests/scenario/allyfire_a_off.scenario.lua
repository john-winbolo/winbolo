-- GATE: ticks=8000 bots=0 ai=yesfull gametype=open
--
-- allyfire_a_off -- allyfire_a_on with BUILD_OFF_ALLY_FIRE_LINE off
-- (cfg=BUILD_OFF_ALLY_FIRE_LINE=false): the old rule. PASS = the bug shows
-- (a build of our bot lands on the ally's active fire lane). Keep the rest
-- of this file the same as allyfire_a_on.scenario.lua.
--
-- Problem (Andrew, 2026-12-12, test game with Elvis): Elvis did a double
-- take from one standoff. He had his own blocker pill there. Our bot put a
-- pill right on his lane: in the path of his shots to the pill and of the
-- pill's shells back at him. That blocks his take, and the builder walks
-- into the pill's fire on that lane.
--
-- Map: tests/scenario/maps/allyfire_a_on.map (tests/generate_allyfire_map.py):
-- open grass, our bot's start pond (126,140), our base (130,140).
-- The script adds:
--   * enemy pill A (126,120) and enemy pill B (132,126), seat 3 (no player),
--     armour 15. The ally's shells do them no damage (pill_damage_scale 0),
--     so the take lasts the whole run;
--   * the ally's blocker pill (124,123), seat 1, armour 15, beside his
--     standoff;
--   * two spare pills of ours, put into our tank at once (give_pill); with
--     one pill aboard the bot holds it as its utility reserve.
-- Our base holds no shells, so our bot never goes to attack a pill itself.
--   * forest on every square of the box (119..133, 118..132) except lane
--     A (126,121..125, grass), the pill squares and the standoff (126,126,
--     river: his tank stands there, so it takes no pill). Our tank can
--     drive anywhere in the box (open ground beside and behind him, off
--     the lane). PLACE_FOREST_PENALTY scores a forest square 60 lower, so
--     lane A is the best grass for the support pick (the bug, knob off).
--     The crossfire row to B (127..131,126) is forest too; a build there
--     is still cover, not a bug.
--     The pills' shells stop at the ally (no can_hit hook), so they do not
--     fly on past him into the builder's way.
--     Probes 2026-12-13 (Andrew: the old arena, buildings except lane A,
--     the crossfire row and one forest way in, left our tank almost no
--     ground off the lane):
--       - af12, a forest way in to (127,126): both runs placed on the
--         crossfire square (127,126), and that pill stood on his lane to B
--         when he turned (ALLYFIRE_COVER_ON_NEXT);
--       - af14, river instead of forest: with the knob on, the builder was
--         sent to (127,126) during phase A (crossfire, allowed), and the
--         pill landed there 10 engine ticks after his turn to B (active
--         lane by then); the builder died there.
-- Seat 1 is the stand-in human (tests/brains/shoot_in_place.lua; the brain
-- reads it as human through the test seam HUMAN_DECOY_TEST_HUMANS = 2). From
-- engine tick 40 it stands at the standoff S (126,126) facing north (dir 0)
-- and fires at A; from engine tick SWITCH_T it faces east (dir 64) and fires
-- at B. It cannot die; its stocks are topped up.
-- The pills shoot only seat 1 (can_target), so our tank lives; our builder
-- can still be hit by their shells.
-- Our bot (seat 0): 40 armour, 0 shells (no attack of its own), 40 trees.
-- Pill takes are off (noblitz, ATTACK_PILL_BASE_COST = 1e30): only the
-- place logic puts the carried pill down.
--
-- Lanes (straight, the headings are exact): S -> A = (126,121..125),
-- S -> B = (127..131,126). The pill-to-S shells walk the same squares.
-- The ACTIVE lane is the one to the pill he shoots now: A before SWITCH_T,
-- B from SWITCH_T. Before SWITCH_T pill B shoots him but he does not shoot
-- it (crossfire): a build on the B row then is cover, not a bug (Andrew,
-- 2026-12-13). At SWITCH_T the arena logs ALLYFIRE_COVER_ON_NEXT when a
-- pill of ours stands on the B row (it then blocks his turn to B; Andrew
-- decides whether that matters).
--
-- PASS:
--   bug: a build of our bot (pill, wall, road, trees, boat, repair, mine)
--        lands on the active lane.
--   fix: no build of our bot lands on the active lane, and our tank does
--        not stop on it (TANK_STOP_TICKS on one lane tile). Every tank
--        visit to an active lane tile is logged (ALLYFIRE_TANK_LANE).
-- Also logged: builder deaths, each build's distance to A and B (pill fire
-- range 8: inside = builder danger while the pill is live).
--
-- Clock: game.tick() counts 100 a second (engine ticks). Brain ticks are
-- half of that.

local TOKENS = AF_TOKENS or "noblitz;cfg=ATTACK_PILL_BASE_COST=1e30;cfg=HUMAN_DECOY_TEST_HUMANS=2;cfg=BUILD_OFF_ALLY_FIRE_LINE=false"
local WANT   = AF_WANT or "bug"
local US, ALLY, ENEMY = 0, 1, 3
local S = { 126, 126 }
local PA, PB, BLK = { 126, 120 }, { 132, 126 }, { 124, 123 }
local BOX = { x0 = 119, x1 = 133, y0 = 118, y1 = 132 }
local SPARES = { { 110, 110 }, { 112, 110 } }
local START_T, SWITCH_T = 40, 3000
-- A stay of 100 engine ticks (1 s) or more on one active-lane tile counts as
-- a stop of our tank there (test threshold only, not a brain number).
local TANK_STOP_TICKS = 100
local FIRE_R = 8

local LANE = {}
for y = 121, 125 do LANE[y * 256 + 126] = "A" end
for x = 127, 131 do LANE[126 * 256 + x] = "B" end

local A = { setup = false, n = {}, builds = {}, bad = {}, lgm_dead = 0, started = false, phase = nil,
            tank_lane_ticks = 0, tank_stops = 0, tank_visit = nil }

function on_setup(g)
  g.set_team(US, 1)
  g.set_team(ALLY, 1)
  local t = { slot = US, name = "HELM", team = 1 }
  if TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  local u, err = g.spawn_bot(t)
  if u == nil then g.log("ALLYFIRE spawn_bot(us) failed: " .. tostring(err)) end
  local h, herr = g.spawn_bot{ slot = ALLY, name = "Elvis", brain = "../tests/brains/shoot_in_place.lua", team = 1 }
  if h == nil then g.log("ALLYFIRE spawn_bot(ally) failed: " .. tostring(herr)) end
  g.log(string.format("ALLYFIRE_ARENA %s want=%s tokens=%s", GATE_NAME or "?", WANT, TOKENS))
end

function on_choose_start(g, p)
  if p == US then return 1 end
  if p == ALLY then return 2 end
  return nil
end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and (n == US or n == ALLY) then return false end
  return nil
end

function can_target(pill, p)
  if p ~= ALLY then return false end
  return nil
end

-- The pills' shells hit the ally (and stop there, as in a real game); he
-- cannot die, and the script puts him back on the standoff after a
-- knock-back.

function pill_damage_scale(attacker, n, cause, pill)
  if n == A.n.a or n == A.n.b then return 0 end
  return 100
end

local function d2(x, y, p)
  local dx, dy = x - p[1], y - p[2]
  return math.sqrt(dx * dx + dy * dy)
end

local function note(g, kind, x, y)
  local lane = LANE[y * 256 + x]
  local da, db = d2(x, y, PA), d2(x, y, PB)
  local b = { kind = kind, x = x, y = y, t = g.tick(), lane = lane, da = da, db = db,
              during = A.started }
  A.builds[#A.builds + 1] = b
  local active = lane ~= nil and lane == A.phase
  b.active = active
  if active then A.bad[#A.bad + 1] = b end
  g.log(string.format("ALLYFIRE_BUILD t=%d kind=%s at=(%d,%d) lane=%s active=%s dA=%.1f dB=%.1f in_fire=%s phase=%s",
    g.tick(), kind, x, y, tostring(lane), tostring(active), da, db, tostring(da <= FIRE_R or db <= FIRE_R), tostring(A.phase)))
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted or p ~= US then return end
  local pl = g.pill(n)
  if pl then note(g, "pill#" .. n, pl.x, pl.y) end
end

function on_built(g, p, action, x, y, scripted)
  if scripted or p ~= US then return end
  note(g, action, x, y)
end

function on_mine_laid(g, p, mx, my, scripted)
  if scripted or p ~= US then return end
  note(g, "mine", mx, my)
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= US then return end
  A.lgm_dead = A.lgm_dead + 1
  g.log(string.format("ALLYFIRE_LGM_DIED t=%d at (%d,%d) lane=%s", g.tick(), mx, my, tostring(LANE[my * 256 + mx])))
end

function on_tick(g, tick)
  if not A.setup then
    A.setup = true
    A.n.a = g.add_pill(PA[1], PA[2], ENEMY, 15)
    A.n.b = g.add_pill(PB[1], PB[2], ENEMY, 15)
    A.n.blk = g.add_pill(BLK[1], BLK[2], ALLY, 15)
    local keep = { [PA[2] * 256 + PA[1]] = true,
                   [PB[2] * 256 + PB[1]] = true, [BLK[2] * 256 + BLK[1]] = true }
    for k, l in pairs(LANE) do if l == "A" then keep[k] = true end end
    local nf = 0
    for y = BOX.y0, BOX.y1 do
      for x = BOX.x0, BOX.x1 do
        if not keep[y * 256 + x] then
          local tt = (x == S[1] and y == S[2]) and g.TERRAIN.river or g.TERRAIN.forest
          local okf, ef = g.set_tile(x, y, tt)
          if okf == nil then g.log("ALLYFIRE set_tile failed: " .. tostring(ef)); break end
          nf = nf + 1
        end
      end
    end
    g.log(string.format("ALLYFIRE_ARENA forest squares=%d", nf))
    A.n.spares = {}
    for i, sp in ipairs(SPARES) do A.n.spares[i] = g.add_pill(sp[1], sp[2], US, 15) end
    for i = 1, g.num_bases() do
      if g.base(i) then g.set_base_owner(i, US); g.set_base_stock(i, 90, 0, 0) end
    end
    g.log(string.format("ALLYFIRE_ARENA pills A=#%s B=#%s blocker=#%s spares=#%s,#%s",
      tostring(A.n.a), tostring(A.n.b), tostring(A.n.blk), tostring(A.n.spares[1]), tostring(A.n.spares[2])))
    return
  end
  local t, h = g.tank(US), g.tank(ALLY)
  if not A.stocked and t and not t.dead then
    A.stocked = true
    g.set_stocks(US, { armour = 40, shells = 0, trees = 40, mines = 0 })
    for i, n in ipairs(A.n.spares) do
      local ok, err = g.give_pill(US, n)
      g.log(string.format("ALLYFIRE_ARENA spare #%s into our tank ok=%s %s t=%d", tostring(n), tostring(ok), tostring(err or ""), tick))
    end
  end
  if h and not h.dead then
    if tick >= START_T and A.phase == nil then
      A.phase = "A"; A.started = true
      g.teleport(ALLY, S[1], S[2], 0); g.set_speed(ALLY, 0)
      g.log(string.format("ALLYFIRE_PHASE t=%d ally at (%d,%d) shooting A (%d,%d)", tick, S[1], S[2], PA[1], PA[2]))
    elseif tick >= SWITCH_T and A.phase == "A" then
      for i = 1, g.num_pills() do
        local pl = g.pill(i)
        if pl and not pl.in_tank and pl.owner == US and pl.armour > 0 and LANE[pl.y * 256 + pl.x] == "B" then
          g.log(string.format("ALLYFIRE_COVER_ON_NEXT t=%d pill#%d at (%d,%d) blocks his turn to B",
            tick, i, pl.x, pl.y))
        end
      end
      A.phase = "B"
      g.teleport(ALLY, S[1], S[2], 64); g.set_speed(ALLY, 0)
      g.log(string.format("ALLYFIRE_PHASE t=%d ally turns to B (%d,%d)", tick, PB[1], PB[2]))
    end
    if A.phase and (h.mx ~= S[1] or h.my ~= S[2]) then
      g.teleport(ALLY, S[1], S[2], A.phase == "A" and 0 or 64); g.set_speed(ALLY, 0)
    end
    if tick % 100 == 0 and (h.shells < 30 or h.armour < 30) then
      g.set_stocks(ALLY, { armour = 40, shells = 40 })
    end
  end
  -- Our tank on the active lane: log each visit (enter tile, ticks). A
  -- visit of TANK_STOP_TICKS or more on one lane tile counts as a stop.
  if A.phase and t and not t.dead then
    local k = t.my * 256 + t.mx
    local on = LANE[k] == A.phase
    if on then A.tank_lane_ticks = A.tank_lane_ticks + 1 end
    local v = A.tank_visit
    if v and (v.k ~= k or not on) then
      local n = tick - v.t
      if n >= TANK_STOP_TICKS then A.tank_stops = A.tank_stops + 1 end
      g.log(string.format("ALLYFIRE_TANK_LANE t=%d at (%d,%d) lane=%s ticks=%d%s", v.t, v.k % 256, math.floor(v.k / 256),
        v.lane, n, n >= TANK_STOP_TICKS and " STOP" or ""))
      A.tank_visit = nil
    end
    if on and not A.tank_visit then A.tank_visit = { k = k, t = tick, lane = A.phase } end
  end
  if t and not t.dead and tick % 500 == 0 then
    local b = g.builder(US)
    g.log(string.format("ALLYFIRE_STATE t=%d tank=(%d,%d) arm=%d sh=%d pills=%d lgm=%s ally=%s",
      tick, t.mx, t.my, t.armour, t.shells, t.pills, tostring(b and b.state),
      h and string.format("(%d,%d)", h.mx, h.my) or "nil"))
  end
end

VERDICT_CHECK = function(g)
  local parts = {}
  for _, b in ipairs(A.builds) do
    parts[#parts + 1] = string.format("%s(%d,%d)@%d%s", b.kind, b.x, b.y, b.t,
      b.active and ("[ACTIVE LANE " .. b.lane .. "]") or b.lane and ("[cover " .. b.lane .. "]") or "")
  end
  local s = string.format("on_lane=%d tank_lane_ticks=%d tank_stops=%d lgm_dead=%d builds=%s",
    #A.bad, A.tank_lane_ticks, A.tank_stops, A.lgm_dead, table.concat(parts, ","))
  g.log("ALLYFIRE_RESULT " .. s)
  local bad = #A.bad > 0
  if WANT == "fix" then
    if bad then return false, "a build landed on the ally's active fire lane; " .. s end
    if A.tank_stops > 0 then return false, "our tank stopped on the ally's active fire lane; " .. s end
    return true, s
  end
  if not bad then return false, "no build landed on the ally's active fire lane; " .. s end
  return true, s
end
