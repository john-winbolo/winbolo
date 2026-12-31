-- farm_en_route_on -- a pill take short of trees farms only the patch ahead on its path, and never waits.
--
-- THE FEATURE. C.FARM_EN_ROUTE_ONLY (HELM, Andrew 2026-12-17,
-- farm_en_route.lua): a pill take short of trees for its shield walls does
-- not stop in gather_trees for wood. The tank drives to its standoff at
-- once. On the way the builder farms only a tree within
-- LGM_DEPLOY_DIST_REFUEL (5) of the nav path, ahead of the tank, whose trip
-- meets the moving tank before it reaches the standoff, on a safe walk.
--
-- WHAT IS REAL. The engine (WinBoloDS), one GoalHunter brain (p0), the
-- enemy pill, the builder.
--
-- WHAT IS SCRIPTED. The enemy tank: tests/brains/idle.lua, parked far out
-- of view (it only owns the pill; it cannot die). Pins on p0:
-- TANK_COMBAT_ENABLED=false, STRATEGIC_PLACE_ENABLED=false.
--
-- THE ARENA. A grass field. The enemy pill T (full armour 15: a shielded
-- take that wants trees for walls) stands at P. Our tank starts 20 squares
-- west of P with 0 trees. Two forest patches (3 x 2 squares each), both
-- made at the job start (no farming before it):
--   AHEAD   x = P.x-16..P.x-14, y = P.y+2..P.y+3: 4..6 squares east of the
--           tank, 2..3 off the straight drive to P.
--   BEHIND  x = P.x-24..P.x-22, y = P.y+2..P.y+3: 2..4 squares west of the
--           tank (the old gather's nearest wood).
--
-- WHAT IS MEASURED (scenario side): the tank's first move (frames from the
-- job start), its arrival (still for DRIVE_STOP_FRAMES frames within pill
-- range + 1 of P), each builder trip (out, its farthest square, home or
-- dead), and which patch each trip went to.
-- One arena frame is one brain tick (the hook tick steps by 2).
--
-- THE VERDICT (FER_WANT):
--   "on"  PASS when the builder never goes to BEHIND, is never dead, is in
--         the tank when the tank arrives, and the tank moves off at once
--         (first move within WAIT_MAX frames: no gather_trees wait).
--   "off" (farm_en_route_off: cfg=FARM_EN_ROUTE_ONLY=false) PASS when the
--         old behaviour shows: the builder farms BEHIND (the nearest wood)
--         while the tank waits. The twin is the before picture.
--
-- GATE: ticks=12000 bots=0 ai=yesfull gametype=open
-- GATE: print2=FARM_EN_ROUTE\s

local OUR_BRAIN = "../brains/GoalHunter/init.lua"
local FOE_BRAIN = "../tests/brains/idle.lua"
local P0, FOE = 0, 2
local PINS = "cfg=TANK_COMBAT_ENABLED=false;cfg=STRATEGIC_PLACE_ENABLED=false"
local JOB_FRAMES = 3000          -- 60 s
local SETUP_FRAMES = 150
local DRIVE_STOP_FRAMES = 3
local WAIT_MAX = 100             -- 2 s: the take's planning, not a wait for wood
local AFTER_ARRIVE = 250         -- 5 s more watch after the arrival
local PLANT_AT = 20              -- the trees appear once the take has begun
                                 -- (an explore goal's farm is not this rule)

local function opt(name, dflt)
  local v = _G[name]
  if v == nil then return dflt end
  return v
end
-- Read on the first tick: a wrapper (farm_en_route_off) sets FER_WANT after
-- this file is loaded.
local WANT = "on"

local function tokens()
  local t = PINS
  local extra = opt("FER_TOKENS", "")
  if extra ~= "" then t = t .. ";" .. extra end
  return t
end

local frame = 0
local Pp = nil
local spawned = {}
local T = nil
local phase = "setup"
local J = nil
local AHEAD, BEHIND

function on_choose_start(g, p)
  if p == P0 then return 1 end
  if p == FOE then return 1 end
  return nil
end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" then return false end
  return nil
end

local function in_box(B, x, y) return x >= B.x0 and x <= B.x1 and y >= B.y0 and y <= B.y1 end
local function near_box(B, x, y)
  return x >= B.x0 - 1 and x <= B.x1 + 1 and y >= B.y0 - 1 and y <= B.y1 + 1
end

local function start_job(g)
  local sx, sy = Pp.x - 20, Pp.y
  g.teleport(P0, sx, sy, 64); g.set_boat(P0, false); g.set_speed(P0, 0)
  g.set_stocks(P0, { shells = g.rule("tank_full_shells"), armour = g.rule("tank_full_armour"),
                     mines = 0, trees = 0 })
  J = { f0 = frame, tick0 = g.tick(), sx = sx, sy = sy, still = 0, trips = {}, bstate = "in_tank" }
  g.log(string.format("FER job start f%d tick %d want=%s P=(%d,%d) tank=(%d,%d) ahead=(%d-%d,%d-%d) behind=(%d-%d,%d-%d)",
    frame, J.tick0, WANT, Pp.x, Pp.y, sx, sy, AHEAD.x0, AHEAD.x1, AHEAD.y0, AHEAD.y1,
    BEHIND.x0, BEHIND.x1, BEHIND.y0, BEHIND.y1))
end

local function watch(g)
  local f = frame - J.f0
  local t = g.tank(P0)
  if not t then return end
  -- the tank: first move and arrival
  if J.lx and (J.lx ~= t.wx or J.ly ~= t.wy) and not J.moved then
    J.moved = f
    g.log(string.format("FER tank first move f+%d tick %d at (%d,%d)", f, g.tick(), t.mx, t.my))
  end
  if not J.arrived then
    local reach = (g.rule("pill_range") or 2048) + 256
    local dx, dy = t.wx - (Pp.x * 256 + 128), t.wy - (Pp.y * 256 + 128)
    if dx * dx + dy * dy <= reach * reach and J.lx == t.wx and J.ly == t.wy then
      J.still = J.still + 1
    else
      J.still = 0
    end
    if J.still >= DRIVE_STOP_FRAMES then
      local b = g.builder(P0)
      J.arrived = f
      J.b_at_arrive = b and b.state or "none"
      g.log(string.format("FER tank arrived f+%d tick %d at (%d,%d) trees=%d builder=%s", f, g.tick(),
        t.mx, t.my, t.trees or -1, J.b_at_arrive))
    end
  end
  J.lx, J.ly = t.wx, t.wy
  -- the builder's trips
  local b = g.builder(P0)
  local bs = b and b.state or "none"
  if bs ~= J.bstate then
    g.log(string.format("FER builder f+%d tick %d %s -> %s at (%s,%s) tank (%d,%d) trees=%d", f, g.tick(),
      J.bstate, bs, tostring(b and b.mx), tostring(b and b.my), t.mx, t.my, t.trees or -1))
    if J.bstate == "in_tank" and bs ~= "in_tank" then
      J.trips[#J.trips + 1] = { out = f, ahead = false, behind = false }
    end
    if bs == "in_tank" and J.trips[#J.trips] then J.trips[#J.trips].home = f end
    if bs == "dead" then
      J.dead = f
      if J.trips[#J.trips] then J.trips[#J.trips].dead = f end
    end
    J.bstate = bs
  end
  local tr = J.trips[#J.trips]
  if tr and bs ~= "in_tank" and b and b.mx then
    if near_box(AHEAD, b.mx, b.my) then tr.ahead = true end
    if near_box(BEHIND, b.mx, b.my) then tr.behind = true end
  end
  if f % 250 == 0 then
    g.log(string.format("FER f+%d tank=(%d,%d) trees=%d builder=%s pill a%d", f, t.mx, t.my,
      t.trees or -1, bs, (g.pill(T) or {}).armour or -1))
  end
end

local function finish(g, why)
  local nb, na = 0, 0
  local parts = {}
  for i, tr in ipairs(J.trips) do
    if tr.behind then nb = nb + 1 end
    if tr.ahead then na = na + 1 end
    parts[#parts + 1] = string.format("#%d out f+%d %s%s%s", i, tr.out,
      tr.ahead and "ahead" or (tr.behind and "behind" or "other"),
      tr.home and string.format(" home f+%d", tr.home) or "",
      tr.dead and string.format(" dead f+%d", tr.dead) or "")
  end
  local s = string.format("%s: first move %s, arrived %s (builder %s), trips %d (ahead %d, behind %d)%s [%s]",
    why, J.moved and ("f+" .. J.moved) or "never", J.arrived and ("f+" .. J.arrived) or "never",
    tostring(J.b_at_arrive), #J.trips, na, nb, J.dead and (", builder dead f+" .. J.dead) or "",
    table.concat(parts, "; "))
  g.log("FER_RESULT " .. WANT .. " " .. s)
  if WANT == "off" then
    verdict(nb > 0, (nb > 0 and "old behaviour (farmed behind): " or "no farm behind: ") .. s)
  else
    local ok = nb == 0 and not J.dead and J.b_at_arrive == "in_tank"
               and J.moved ~= nil and J.moved <= WAIT_MAX
    verdict(ok, s)
  end
end

function on_tick(g, tick)
  frame = frame + 1
  if Pp == nil then
    WANT = opt("FER_WANT", "on")
    local s1 = g.start(1)
    if not s1 then return end
    Pp = { x = s1.x + 12, y = s1.y - 10 }
    AHEAD  = { x0 = Pp.x - 16, x1 = Pp.x - 14, y0 = Pp.y + 2, y1 = Pp.y + 3 }
    BEHIND = { x0 = Pp.x - 24, x1 = Pp.x - 22, y0 = Pp.y + 2, y1 = Pp.y + 3 }
  end
  if not spawned[P0] and frame >= 2 then
    spawned[P0] = true
    local u, err = g.spawn_bot{ slot = P0, name = "Alpha", brain = OUR_BRAIN, team = 2,
                                start = 1, init = g.init_tokens(tokens()) }
    if u == nil then g.log("FER spawn_bot(p0) failed: " .. tostring(err)) end
    g.log("FER tokens " .. tokens())
  end
  if not spawned[FOE] and frame >= 6 then
    spawned[FOE] = true
    local f, err = g.spawn_bot{ slot = FOE, name = "Owner", brain = FOE_BRAIN, team = 1, start = 1 }
    if f == nil then g.log("FER spawn_bot(foe) failed: " .. tostring(err)) end
  end
  if frame <= 240 then g.set_team(P0, 2); g.set_team(FOE, 1) end
  local t0, tf = g.tank(P0), g.tank(FOE)
  if not t0 or not tf then return end

  if phase == "setup" then
    if frame == 60 then
      g.teleport(P0, Pp.x - 20, Pp.y, 64); g.set_boat(P0, false)
    end
    if frame == 62 then
      local x0, y0 = math.max(21, Pp.x - 28), math.max(21, Pp.y - 24)
      local x1, y1 = math.min(235, Pp.x + 38), math.min(235, Pp.y + 24)
      g.fill_rect(x0, y0, x1, y1, g.TERRAIN.grass)
      g.log(string.format("FER field (%d,%d)-(%d,%d) P=(%d,%d)", x0, y0, x1, y1, Pp.x, Pp.y))
    end
    if frame == 136 then
      local e
      T, e = g.add_pill(Pp.x, Pp.y, FOE, 15)
      g.log(string.format("FER pill T=%s %s", tostring(T), tostring(e)))
    end
    if frame == 142 then
      local ok, e = g.teleport(FOE, Pp.x + 34, Pp.y + 18, 192)
      g.set_boat(FOE, false); g.set_speed(FOE, 0)
      g.log("FER foe teleport " .. tostring(ok) .. " " .. tostring(e))
    end
    if frame >= SETUP_FRAMES then
      local b = g.builder(P0)
      if (not b or b.state == "in_tank") and #g.shells() == 0 then
        start_job(g)
        phase = "run"
      elseif frame % 100 == 0 then
        g.builder_recall(P0)
      end
    end
    return
  end

  if phase == "run" then
    local f = frame - J.f0
    if not J.planted and f >= PLANT_AT then
      J.planted = true
      g.fill_rect(AHEAD.x0, AHEAD.y0, AHEAD.x1, AHEAD.y1, g.TERRAIN.forest)
      g.fill_rect(BEHIND.x0, BEHIND.y0, BEHIND.x1, BEHIND.y1, g.TERRAIN.forest)
      g.log(string.format("FER trees planted f+%d tick %d", f, g.tick()))
    end
    watch(g)
    if J.dead then
      finish(g, "builder dead"); phase = "done"
    elseif J.arrived and f >= J.arrived + AFTER_ARRIVE then
      finish(g, "arrived"); phase = "done"
    elseif f >= JOB_FRAMES then
      finish(g, "time"); phase = "done"
    end
  end
  if tick >= GATE_TICKS - 300 and phase ~= "done" then
    verdict(false, "out of time")
  end
end
