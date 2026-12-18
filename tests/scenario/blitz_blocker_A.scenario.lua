-- blitz_blocker_A -- does a GoalHunter blitz build its blocker pill?
--
-- THE FEATURE. C.BLITZ_BLOCKER_PILL (HELM, 2026-12-07, blitz_blocker.lua):
-- in a blitz (2+ allied bot tanks taking one enemy pill together) a member
-- that carries a pill builds it as a BLOCKER on the target pill's fire line
-- to its own standoff. The commander holds GO until the pill is built (at
-- most BLITZ_BLOCKER_TIMEOUT_TICKS = 175 brain ticks), then the member fires
-- from cover and the others go as normal.
--
-- WHAT IS REAL. The engine (WinBoloDS), two GoalHunter brains on one team
-- (they elect a commander and a soldier themselves), the enemy pill, the
-- builders, shells and damage.
--
-- WHAT IS SCRIPTED. The enemy tank: tests/brains/idle.lua, parked far out of
-- view (it only owns the pill; it cannot die). The arena puts our two tanks
-- on their places, full shells and armour, and gives the CARRIER one pill
-- and BBK_TREES trees (the other tank 0 trees). No forest on the field (a
-- tree the engine grows on it is cleared at each job start), so
-- nobody farms. Pins: TANK_COMBAT_ENABLED=false (the bots saw the owner's
-- tank while it spawned and went attack_tank after it, 50 squares away, and
-- attack_tank's place_pill mode dropped the carried pill: smoke run 1) and
-- STRATEGIC_PLACE_ENABLED=false (the carrier keeps its pill for the take).
--
-- THE ARENA. A grass field. The enemy pill T (full armour 15, hard take)
-- stands at P. Each job:
--   place   wait for both builders home and no shells in the air, then put
--           T back on P (enemy's, armour 15), our tanks on the layout's
--           places, stocks full, and the carrier's pill in its tank.
--   run     until T is ours (picked up) + SETTLE frames, or JOB_FRAMES.
-- One arena frame is one brain tick (the hook tick steps by 2).
--
-- SCENES (globals set by the twins):
--   BBK_TREES  carrier trees (A 8; B 2, below PILL_PLACE_TREE_COST 4)
--   BBK_BUSY   C: each time the carrier is within BUSY_R squares of P with its
--              man in the tank, the man is sent on a road job BUSY_D squares
--              behind it (at most BUSY_MAX errands 40 frames apart, none after the blocker is
--              up or T is dead), so he is out when the blocker is due (no
--              dispatch -> GO hold timeout)
--   BBK_TOKENS extra brain tokens (_old twins: cfg=BLITZ_BLOCKER_PILL=false)
--
-- WHAT IS MEASURED, per job (one "BBK job" line): which tank carried, when T
-- died (armour 0) and was captured (frames from the job start), when a
-- pill of ours first stood on the map (the blocker, from world state) and
-- where, distance from P, our damage (armour lost), deaths and shells fired
-- per tank. The brain's own BLITZ_* print2 lines (debug session) give the
-- plan/start/built/GO ticks; the runner joins them by game tick (BBK job
-- lines carry the game tick of the job start).
--
-- THE DRIVE CHECK (Andrew 2026-12-08): per job and per tank of ours, the
-- drive from the job start to the arrival at its standoff, against a
-- straight drive. Arrival (scenario side; the brain's BLITZ_INPOS print2 is
-- not seen here): the first frame the tank stands still (same world x, y
-- for DRIVE_STOP_FRAMES frames in a row) within pill_range + 1 square of P.
-- ratio = the path the tank drove (the sum of its moves frame by frame,
-- so waits do not count) / the straight-line distance from its position at
-- the job start to its arrival position. arc = the angle round P from the
-- start's bearing to the arrival's. Log: "BBK job N drive pX=<frames>
-- path=<squares> straight=<squares> ratio=<r> arc=<deg>". A tank that never
-- arrives (dead, or the take ended first) is logged and not judged.
--
-- THE VERDICT. PASS when every job ends (captured or not) and no tank of
-- any job drove round the pill (ratio > DRIVE_RATIO_MAX or arc >
-- DRIVE_ARC_MAX: the job's "drive=FAIL"). "BBK_RESULT" sums it up.
--
-- Twins: blitz_blocker_A_old, _B, _B_old, _C, _C_old.
--
-- GATE: ticks=32000 bots=0 ai=yesfull gametype=open

local OUR_BRAIN = "../brains/GoalHunter/init.lua"
local FOE_BRAIN = "../tests/brains/idle.lua"
local P0, P1, FOE = 0, 1, 2
local US = { P0, P1 }
local PINS = "cfg=TANK_COMBAT_ENABLED=false;cfg=STRATEGIC_PLACE_ENABLED=false"
local JOB_FRAMES = 3000          -- 60 s
local SETTLE = 60
local SETUP_FRAMES = 150
local BUSY_R, BUSY_D, BUSY_MAX = 14, 28, 6
-- the drive check (THE DRIVE CHECK above)
local DRIVE_RATIO_MAX = 1.5      -- Andrew's yes, Dec 8
local DRIVE_ARC_MAX = 90         -- degrees, Andrew's yes, Dec 8
local DRIVE_STOP_FRAMES = 3

-- Our places from P (dx, dy) and which one carries the pill.
local LAYOUT = {
  { a = { -16, -3 }, b = { -16, 3 },  carrier = P1 },
  { a = { -14, -8 }, b = { -16, 6 },  carrier = P0 },
  { a = { 2, -16 },  b = { -15, 0 },  carrier = P1 },
  { a = { -18, 0 },  b = { -12, -10 }, carrier = P0 },
}

local frame = 0
local Pp = nil                   -- P = (Pp.x, Pp.y)
local FIELD = nil                -- {x0, y0, x1, y1}, the grass field
local spawned = {}
local T, K = nil, nil            -- target pill, carried pill (slot numbers)
local trial = 0
local phase = "setup"
local phase_at = 0
local J = nil
local res = {}
local caps, built_n = 0, 0
local drive_fails = {}
local ntracks = 0

local function opt(name, dflt)
  local v = _G[name]
  if v == nil then return dflt end
  return v
end

local function tokens()
  local t = PINS
  local extra = opt("BBK_TOKENS", "")
  if extra ~= "" then t = t .. ";" .. extra end
  return t
end

local function layout_of(n) return LAYOUT[(n - 1) % #LAYOUT + 1] end

function on_choose_start(g, p)
  if p == P0 then return 1 end
  if p == P1 then return 2 end
  if p == FOE then return 1 end
  return nil
end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and n == FOE then return false end
  return nil
end

function on_chat(g, p, text, scripted)
  if scripted then return end
  if text:find("bbk", 1, true) or text:find("bgo", 1, true) then
    g.log(string.sub(string.format("BBK chat f%d p%d %s", frame, p, text), 1, 120))
  end
end

local function is_us(o) return o == P0 or o == P1 end

-- Trees grow on the grass during the game (engine tree growth). Fix
-- 2026-12-18 (allbot1217): a tree grown at (124,120) by job 2 let B's
-- 2-tree carrier farm up to 6 and build, so the field is kept clear.
local function clear_grown_trees(g)
  if not FIELD then return end
  local F = g.TERRAIN.forest
  for x = FIELD[1], FIELD[3] do
    for y = FIELD[2], FIELD[4] do
      if g.map_tile(x, y) == F then g.set_tile(x, y, g.TERRAIN.grass) end
    end
  end
end

local function place(g)
  trial = trial + 1
  clear_grown_trees(g)
  local L = layout_of(trial)
  -- the target back on P, the enemy's, full armour
  local tp = g.pill(T)
  if tp and tp.in_tank and is_us(tp.owner) then
    g.drop_pill(tp.owner, T, Pp.x, Pp.y)
  else
    g.move_pill(T, Pp.x, Pp.y)
  end
  g.set_pill_owner(T, FOE)
  g.set_pill_armour(T, 15)
  -- our tanks
  for i, p in ipairs(US) do
    local d = (i == 1) and L.a or L.b
    g.teleport(p, Pp.x + d[1], Pp.y + d[2], 64)
    g.set_boat(p, false)
    g.set_speed(p, 0)
    g.set_stocks(p, { shells = g.rule("tank_full_shells"), armour = g.rule("tank_full_armour"),
                      mines = 0, trees = (p == L.carrier) and opt("BBK_TREES", 8) or 0 })
  end
  -- K out of the other tank first (give_pill does not move a carried pill)
  local kp = g.pill(K)
  if kp and kp.in_tank and kp.owner ~= L.carrier then
    g.drop_pill(kp.owner, K, Pp.x - 24, Pp.y + 20)
    kp = g.pill(K)
  end
  if not (kp and kp.in_tank and kp.owner == L.carrier) then
    g.give_pill(L.carrier, K)
  end
  J = { trial = trial, carrier = L.carrier, f0 = frame, tick0 = g.tick(), dmg = { 0, 0 },
        deaths = { 0, 0 }, shells = { 0, 0 }, drv = {} }
  for i in ipairs(US) do
    local d = (i == 1) and L.a or L.b
    J.drv[i] = { sx = Pp.x + d[1], sy = Pp.y + d[2], still = 0 }
  end
  for i, p in ipairs(US) do
    local t = g.tank(p)
    J["arm" .. i] = t and t.armour or 0
    J["sh" .. i] = t and t.shells or 0
    J["dead" .. i] = t and t.dead or false
  end
  g.log(string.format("BBK job %d start f%d tick %d carrier=p%d trees=%d P=(%d,%d) a=(%d,%d) b=(%d,%d)",
    trial, frame, J.tick0, L.carrier, opt("BBK_TREES", 8), Pp.x, Pp.y,
    Pp.x + L.a[1], Pp.y + L.a[2], Pp.x + L.b[1], Pp.y + L.b[2]))
end

-- the drive check: per frame, each tank of ours until it arrives
local function bearing_deg(dx, dy)
  return math.deg(math.atan2 and math.atan2(dx, -dy) or math.atan(dx, -dy)) % 360
end
local function drive_watch(g, f)
  local reach = (g.rule("pill_range") or 2048) + 256
  local pcx, pcy = Pp.x * 256 + 128, Pp.y * 256 + 128
  for i, p in ipairs(US) do
    local D = J.drv[i]
    local t = g.tank(p)
    if not D.done and t then
      if t.dead then
        D.done, D.why = true, "dead"
      else
        local inside = (t.wx - pcx) ^ 2 + (t.wy - pcy) ^ 2 <= reach * reach
        if inside and D.lx == t.wx and D.ly == t.wy then
          D.still = D.still + 1
          if D.still == 1 then D.f_stop = f - 1 end
        else
          D.still = 0
        end
        if D.lx then
          local step = math.sqrt((t.wx - D.lx) ^ 2 + (t.wy - D.ly) ^ 2)
          if step < 128 then D.path = (D.path or 0) + step end  -- no teleports
        else
          D.x0, D.y0 = t.wx, t.wy
        end
        D.lx, D.ly = t.wx, t.wy
        if D.still >= DRIVE_STOP_FRAMES then
          D.done = true
          D.f, D.mx, D.my = D.f_stop, t.mx, t.my
          local dist = math.sqrt((t.wx - D.x0) ^ 2 + (t.wy - D.y0) ^ 2)
          D.path = D.path or 0
          D.straight = dist
          D.ratio = dist > 0 and D.path / dist or 0
          local b0 = bearing_deg(D.sx - Pp.x, D.sy - Pp.y)
          local b1 = bearing_deg(D.mx - Pp.x, D.my - Pp.y)
          D.arc = math.abs((b1 - b0 + 180) % 360 - 180)
          D.fail = D.ratio > DRIVE_RATIO_MAX or D.arc > DRIVE_ARC_MAX
          g.log(string.format("BBK job %d drive p%d=%d path=%.1f straight=%.1f ratio=%.2f arc=%.0f"
            .. " from=(%d,%d) at=(%d,%d) tick %d %s", trial, p, D.f, D.path / 256, D.straight / 256,
            D.ratio, D.arc,
            D.sx, D.sy, D.mx, D.my, g.tick(), D.fail and "FAIL" or "ok"))
        end
      end
    end
  end
end

-- per frame: damage, deaths, shells fired (no base on the field: no refills)
local function watch(g)
  for i, p in ipairs(US) do
    local t = g.tank(p)
    if t then
      if t.dead and not J["dead" .. i] then J.deaths[i] = J.deaths[i] + 1 end
      if not t.dead and not J["dead" .. i] then
        if t.armour < J["arm" .. i] then J.dmg[i] = J.dmg[i] + (J["arm" .. i] - t.armour) end
        if t.shells < J["sh" .. i] then J.shells[i] = J.shells[i] + (J["sh" .. i] - t.shells) end
      end
      J["dead" .. i] = t.dead
      J["arm" .. i], J["sh" .. i] = t.armour, t.shells
    end
  end
  local f = frame - J.f0
  drive_watch(g, f)
  if f == 5 then
    local a, b = g.tank(P0), g.tank(P1)
    g.log(string.format("BBK job %d pills p0=%d p1=%d trees p0=%d p1=%d", trial,
      a.pills or -1, b.pills or -1, a.trees or -1, b.trees or -1))
  end
  -- the blocker: our pill standing on the map
  local kp = g.pill(K)
  if kp and not kp.in_tank and kp.armour > 0 and is_us(kp.owner) and not J.built then
    J.built = { f = f, tick = g.tick(), x = kp.x, y = kp.y,
                d = math.sqrt((kp.x - Pp.x) ^ 2 + (kp.y - Pp.y) ^ 2) }
    g.log(string.format("BBK job %d blocker up f+%d tick %d at (%d,%d) %.1f from P", trial, f,
      J.built.tick, kp.x, kp.y, J.built.d))
  end
  local tp = g.pill(T)
  if tp and tp.armour == 0 and not J.dead_at and not tp.in_tank then
    J.dead_at = f
    g.log(string.format("BBK job %d pill dead f+%d tick %d", trial, f, g.tick()))
  end
  if tp and is_us(tp.owner) and not J.cap then
    J.cap = { f = f, tick = g.tick(), by = tp.owner }
    g.log(string.format("BBK job %d captured f+%d tick %d by p%d", trial, f, J.cap.tick, tp.owner))
  end
  -- scene C: send the carrier's man away once it nears P
  if opt("BBK_BUSY", false) and not J.built and not J.dead_at
     and (J.busy_n or 0) < BUSY_MAX and f - (J.busy_last or -1000) >= 40 then
    local c = g.tank(J.carrier)
    local b = g.builder(J.carrier)
    if c and not c.dead and b and b.state == "in_tank" then
      local dx, dy = c.mx - Pp.x, c.my - Pp.y
      local d = math.sqrt(dx * dx + dy * dy)
      if d <= BUSY_R then
        local bx = math.floor(c.mx + dx / d * BUSY_D + 0.5)
        local by = math.floor(c.my + dy / d * BUSY_D + 0.5)
        J.busy = J.busy or f
        J.busy_n = (J.busy_n or 0) + 1
        J.busy_last = f
        g.builder_order(J.carrier, "road", bx, by)
        g.log(string.format("BBK job %d busy#%d f+%d tick %d carrier at %.1f: man to road (%d,%d)",
          trial, J.busy_n, f, g.tick(), d, bx, by))
      end
    end
  end
  if f % 250 == 0 then
    local a, b = g.tank(P0), g.tank(P1)
    g.log(string.format("BBK  f+%d p0=(%d,%d) a%d s%d p1=(%d,%d) a%d s%d pill a%d o%d",
      f, a.mx, a.my, a.armour, a.shells, b.mx, b.my, b.armour, b.shells,
      tp and tp.armour or -1, tp and tp.owner or -1))
  end
end

local function finish(g, why)
  local f = frame - J.f0
  if J.cap then caps = caps + 1 end
  if J.built then built_n = built_n + 1 end
  res[#res + 1] = J.cap and tostring(J.cap.f) or "-"
  local dfail = false
  for i, p in ipairs(US) do
    local D = J.drv[i]
    if D.fail then dfail = true end
    if not D.f then
      g.log(string.format("BBK job %d drive p%d=- why=%s", J.trial, p, D.why or "no_stop"))
    end
  end
  if dfail then drive_fails[#drive_fails + 1] = J.trial end
  g.log(string.format("BBK job %d end %s f+%d: carrier=p%d built=%s cap=%s dead=%s busy=%s drive=%s",
    J.trial, why, f, J.carrier,
    J.built and string.format("f+%d(%d,%d)d%.1f", J.built.f, J.built.x, J.built.y, J.built.d) or "-",
    J.cap and string.format("f+%d/p%d", J.cap.f, J.cap.by) or "-",
    J.dead_at and ("f+" .. J.dead_at) or "-", J.busy and ("f+" .. J.busy) or "-",
    dfail and "FAIL" or "ok"))
  g.log(string.format("BBK job %d stats dmg p0=%d p1=%d deaths p0=%d p1=%d shells p0=%d p1=%d tick0=%d",
    J.trial, J.dmg[1], J.dmg[2], J.deaths[1], J.deaths[2], J.shells[1], J.shells[2], J.tick0))
end

function on_tick(g, tick)
  frame = frame + 1
  if Pp == nil then
    local s1 = g.start(1)
    if not s1 then return end
    Pp = { x = s1.x + 12, y = s1.y - 10 }
  end
  if not spawned[P0] and frame >= 2 then
    spawned[P0] = true
    local u, err = g.spawn_bot{ slot = P0, name = "Alpha", brain = OUR_BRAIN, team = 2,
                                start = 1, init = g.init_tokens(tokens()) }
    if u == nil then g.log("BBK spawn_bot(p0) failed: " .. tostring(err)) end
    g.log("BBK tokens " .. tokens())
  end
  if not spawned[P1] and frame >= 4 then
    spawned[P1] = true
    local u, err = g.spawn_bot{ slot = P1, name = "Bravo", brain = OUR_BRAIN, team = 2,
                                start = 2, init = g.init_tokens(tokens()) }
    if u == nil then g.log("BBK spawn_bot(p1) failed: " .. tostring(err)) end
  end
  if not spawned[FOE] and frame >= 6 then
    spawned[FOE] = true
    local f, err = g.spawn_bot{ slot = FOE, name = "Owner", brain = FOE_BRAIN, team = 1, start = 1 }
    if f == nil then g.log("BBK spawn_bot(foe) failed: " .. tostring(err)) end
  end
  if frame <= 240 then
    g.set_team(P0, 2); g.set_team(P1, 2); g.set_team(FOE, 1)
  end
  local t0, t1, tf = g.tank(P0), g.tank(P1), g.tank(FOE)
  if not t0 or not t1 or not tf then return end

  if phase == "setup" then
    if frame == 60 then
      g.teleport(P0, Pp.x - 16, Pp.y - 3, 64); g.set_boat(P0, false)
      g.teleport(P1, Pp.x - 16, Pp.y + 3, 64); g.set_boat(P1, false)
    end
    if frame == 62 then
      local x0, y0 = math.max(21, Pp.x - 28), math.max(21, Pp.y - 24)
      local x1, y1 = math.min(235, Pp.x + 38), math.min(235, Pp.y + 24)
      g.fill_rect(x0, y0, x1, y1, g.TERRAIN.grass)
      FIELD = { x0, y0, x1, y1 }
      g.log(string.format("BBK field (%d,%d)-(%d,%d) P=(%d,%d) start1=(%d,%d)",
        x0, y0, x1, y1, Pp.x, Pp.y, g.start(1).x, g.start(1).y))
    end
    if frame == 136 then
      local e
      T, e = g.add_pill(Pp.x, Pp.y, FOE, 15)
      g.log(string.format("BBK pill T=%s %s", tostring(T), tostring(e)))
    end
    if frame == 140 then
      local e
      K, e = g.add_pill(Pp.x - 24, Pp.y + 20, P1, 15)
      g.log(string.format("BBK pill K=%s %s", tostring(K), tostring(e)))
    end
    -- The owner's tank goes far away only once the field is grass (a teleport
    -- onto open sea at frame 60 left it on start 1, beside our tanks).
    if frame == 142 then
      local ok, e = g.teleport(FOE, Pp.x + 34, Pp.y + 18, 192)
      g.set_boat(FOE, false); g.set_speed(FOE, 0)
      g.log("BBK foe teleport " .. tostring(ok) .. " " .. tostring(e))
    end
    if frame == 146 then
      g.log(string.format("BBK tanks p0=(%d,%d) p1=(%d,%d) foe=(%d,%d)", t0.mx, t0.my, t1.mx, t1.my,
        tf.mx, tf.my))
    end
    if frame >= SETUP_FRAMES then phase, phase_at = "place", frame end
    return
  end

  if phase == "place" then
    local b0, b1 = g.builder(P0), g.builder(P1)
    local home = (not b0 or b0.state == "in_tank") and (not b1 or b1.state == "in_tank")
    if home and #g.shells() == 0 and not t0.dead and not t1.dead then
      place(g)
      phase, phase_at = "run", frame
    elseif frame >= phase_at + 400 then
      g.builder_recall(P0); g.builder_recall(P1)
      phase_at = frame
    end
  elseif phase == "run" then
    watch(g)
    if J.cap and frame >= J.f0 + J.cap.f + SETTLE then
      finish(g, "captured"); phase, phase_at = "after", frame
    elseif frame >= J.f0 + JOB_FRAMES then
      finish(g, "time"); phase, phase_at = "after", frame
    end
  elseif phase == "after" then
    if trial >= opt("BBK_TRIALS", #LAYOUT) then
      local dr = #drive_fails > 0 and ("FAIL(jobs " .. table.concat(drive_fails, ",") .. ")") or "ok"
      g.log(string.format("BBK_RESULT trees=%d busy=%s tokens=%s caps=%d/%d built=%d [%s] drive=%s",
        opt("BBK_TREES", 8), tostring(opt("BBK_BUSY", false)), opt("BBK_TOKENS", "-"),
        caps, trial, built_n, table.concat(res, " "), dr))
      verdict(#drive_fails == 0, string.format("caps %d/%d built %d [%s] drive %s", caps, trial, built_n,
        table.concat(res, " "), dr))
      return
    end
    g.builder_recall(P0); g.builder_recall(P1)
    phase, phase_at = "place", frame
  end
  if tick >= GATE_TICKS - 300 then
    verdict(false, string.format("out of time after %d jobs: caps %d [%s]",
      trial, caps, table.concat(res, " ")))
  end
end
