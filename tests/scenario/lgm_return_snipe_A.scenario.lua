-- lgm_return_snipe_A -- does GoalHunter shoot an enemy builder who is walking
-- home to a tank that drives away from him?
--
-- The recorded case (game 20261207_180326_4_oil50b_g05, bot 1, ticks
-- 69264-69290): our tank parked on grass about 5 squares west of the enemy
-- man. The man was 1-3 squares north of his own tank and walking home to it,
-- while his tank drove south and sideways at a normal speed, so his path
-- bent. Our tank had shells, nothing else to do and a clear line of sight,
-- and went kill_lgm.
--
-- WHAT IS REAL. The engine (WinBoloDS), the GoalHunter brain on its
-- kill_lgm goal, the enemy builder (an engine builder on a builder_order road
-- job: he walks out at 16 wu a brain tick, works lgm_build_ticks, and walks
-- home to his tank wherever it is now, lgm.c lgmReturn), the shells and the
-- builder kill.
--
-- WHAT IS SCRIPTED. The enemy tank: tests/brains/lgm_return_driver.lua, told
-- its plan by game.bot_init. It never shoots and never sends its builder.
--
-- THE ARENA. A grass field. Each job the enemy tank stands at E, facing
-- south, and its man is sent to a road job 2 squares west and 3 north of it
-- (W). While he walks out and works, our tank (team 2) waits FAR_DX squares
-- further west with full shells, out of the brain's 14-square view, so it
-- cannot shoot him on the way out and does not hide (with no shells and an
-- enemy tank in view it picks take_cover and stays on it). On the first
-- brain tick he walks home (state "returning", after a tick standing still on
-- W, then moving), the arena
--   * puts our tank on its place about 5 squares west of him, still, its nose
--     LRS_NOSE_OFF brads off the line to the man, with full shells, and
-- His tank was told its plan (LRS_PLAN) when he reached W, and set going at
-- grass speed then, so it is already moving when he walks home:
--       south  drive south at grass speed (A: the man's path bends behind it)
--       dodge  south for 25 brain ticks (about 5 after he sets off home),
--              then turn east (B)
--       park   stand still (C: a straight walk home; the control). C puts W
--              3 squares west and 5 north (LRS_WORK), so the walk home is
--              about 80 brain ticks: from 2 west 3 north it is 47, and he is
--              in his tank before a shell fired then can reach him.
-- A job ends when the man dies, is back in his tank, or JOB_FRAMES pass.
-- One arena frame is one brain tick (the hook tick steps by 2).
--
-- WHAT IS MEASURED, per job: did he die, and to our shell; which of our
-- shells killed him (the shell whose burst frame is nearest his death);
-- brain ticks from our first shell to his death; shells used; how far his
-- heading turned on the walk home (the bend). One "LRS job" line per job, one
-- "LRS shell" line per shell, and one "LRS_RESULT" line per arena.
--
-- KNOBS. "new" = HELM defaults (every LGM_* knob on). The _old twins set
-- LGM_AIM_LEAD_AT_LAUNCH_SL, LGM_AIM_TERRAIN_SPEED, LGM_FIRE_RETURN_HOLD,
-- LGM_OWNER_BY_IDNUM and LGM_AIM_RETURN_PURSUIT false and LGM_KILL_FIRE_WU
-- 144 through LRS_TOKENS.
--
-- THE LAYOUTS (2026-12-07). Eight places for our tank, from W, one per job
-- (LAYOUT below). Layout 3 (-6,-1) is OUT OF REACH: the man walks away
-- from it (about 13 wu a brain tick along the line from us), as fast as our
-- tank closes on grass (12 wu a brain tick at speed 48), and the shell
-- flies 51 brain ticks at sight 14, so his lead point stays 2165-2600 wu
-- away against a 1824 wu longest burst (debug session p2b_A, t=850-1080).
-- No aim can kill him there; it stays as a control (no shells wasted).
--
-- THE VERDICT. PASS when at least LRS_NEED_KILLS of the LRS_TRIALS jobs end
-- with the man killed by our shell. LRS_NEED_KILLS defaults to the number of
-- jobs whose layout is in reach.
--
-- Twins: lgm_return_snipe_B (dodge), _C (park), _A_old / _B_old / _C_old, and
-- _A_nopursuit / _B_nopursuit / _C_nopursuit (LGM_AIM_RETURN_PURSUIT false),
-- and _A_blend / _B_blend / _C_blend (LGM_AIM_PURSUIT_TURN_BLEND true).
--
-- GATE: ticks=24000 bots=0 ai=yesfull gametype=open

local OUR_BRAIN = "../brains/GoalHunter/init.lua"
local FOE_BRAIN = "../tests/brains/lgm_return_driver.lua"
local US, FOE   = 0, 1
local PINS = "cfg=TANK_COMBAT_ENABLED=false;cfg=BUILDER_POOL_ENABLED=false;"
          .. "cfg=STRATEGIC_PLACE_ENABLED=false;cfg=TEST_SHOT_SOURCE_SAY=true"
local JOB_FRAMES = 400            -- brain ticks after the walk home starts
local SETTLE_FRAMES = 150
local FAR_DX = 17                 -- squares further west while he is out

-- Our tank's place, from the work square W: (dx, dy) squares. far = out of
-- reach (see THE LAYOUTS above): logged, not needed for the verdict.
local LAYOUT = {
  { -5, 0 }, { -5, 1 }, { -6, -1, far = true }, { -4, 0 },
  { -3, 3 },                      -- 4.2 squares south-west: he walks across us
  { -1, 6 },                      -- 6.1 squares south: he walks toward us
  { -6, 4 },                      -- 7.2 squares, just out of gun range, closing
  { -4, -2 },                     -- 4.5 squares north-west: he walks away
}

local frame = 0
local A = nil                     -- E = (A.cx, A.cy)
local spawned_us, spawned_foe = false, false
local trial = 0
local phase = "settle"            -- settle, place, order, out, after
local phase_at = 0
local J = nil                     -- this job's record
local tracks = {}                 -- shells in the air
local results = {}
local kills, first_kills, total_shells = 0, 0, 0
local src_by_tick = {}

local function opt(name, dflt)
  local v = _G[name]
  if v == nil then return dflt end
  return v
end

local function bearing(dx, dy)    -- bolo brads: 0 north, 64 east
  return math.floor(((math.atan2 or math.atan)(dx, -dy) * 128 / math.pi) % 256 + 0.5) % 256
end

local function tokens()
  local t = PINS
  local extra = opt("LRS_TOKENS", "")
  if extra ~= "" then t = t .. ";" .. extra end
  return t
end

function on_choose_start(g, p)
  if p == US then return 1 end
  if p == FOE then return 2 end
  return nil
end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" then return false end
  return nil
end

-- The brain's shot source line: "shotsrc <tick>[-<tick>]:<code> ...".
function on_chat(g, p, text, scripted)
  if p ~= US or scripted then return end
  local body = text:match("shotsrc (.*)$")
  if not body then return end
  for a, b, c in body:gmatch("(%d+)%-?(%d*):(%a)") do
    a = tonumber(a); b = tonumber(b) or a
    for t = a, b do src_by_tick[t] = c end
  end
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p == FOE and phase == "out" and J and not J.died then
    J.died = { killer = killer, frame = frame }
  end
  -- Stop his tank and drop a new man in beside it within a few seconds,
  -- rather than from a random start most of a minute away.
  if p == FOE then
    g.bot_init(FOE, { drive = "stop", job = tostring(trial) .. "d" })
    g.set_speed(FOE, 0)
    local f = g.tank(FOE)
    if f then g.builder_parachute(FOE, f.mx, f.my, 2) end
  end
end

local function work_square()
  local w = opt("LRS_WORK", { -2, -3 })
  return A.cx + w[1], A.cy + w[2]
end

local function layout_of(n) return LAYOUT[(n - 1) % #LAYOUT + 1] end

local function our_place()
  local L = layout_of(trial)
  local wx, wy = work_square()
  return wx + L[1], wy + L[2]
end

local function put_us(g, shells, man, far)
  local ux, uy = our_place()
  if far then ux = ux - FAR_DX end
  local mx, my
  if man then mx, my = man[1] / 256, man[2] / 256
  else local wx, wy = work_square(); mx, my = wx + 0.5, wy + 0.5 end
  local nose = (bearing((mx - ux - 0.5) * 256, (my - uy - 0.5) * 256)
                + opt("LRS_NOSE_OFF", 12)) % 256
  g.teleport(US, ux, uy, nose)
  g.set_boat(US, false)
  g.set_stocks(US, { shells = shells, armour = g.rule("tank_full_armour"), trees = 0, mines = 0 })
  g.set_speed(US, 0)
end

local function place(g)
  trial = trial + 1
  local wx, wy = work_square()
  g.set_tile(wx, wy, g.TERRAIN.grass)          -- last job's road
  g.teleport(FOE, A.cx, A.cy, 128)
  g.set_boat(FOE, false)
  g.set_speed(FOE, 0)
  g.set_stocks(FOE, { trees = 40, armour = g.rule("tank_full_armour"), shells = 0 })
  g.bot_init(FOE, { drive = "stop", job = tostring(trial) })
  put_us(g, g.rule("tank_full_shells"), nil, true)
  J = { trial = trial, shots = {}, path = {} }
end

-- Track the shells: a shell this frame is the track whose last place is
-- within 48 wu of it; else it is new. A track that is gone burst on the
-- frame after it was last seen.
local function track_shells(g)
  local live = g.shells()
  local seen = {}
  for _, sh in ipairs(live) do
    local best, bd = nil, 48
    for i, tr in ipairs(tracks) do
      if not seen[i] then
        local d = math.sqrt((sh.wx - tr.x) ^ 2 + (sh.wy - tr.y) ^ 2)
        if d <= bd then best, bd = i, d end
      end
    end
    if best then
      local tr = tracks[best]
      tr.x, tr.y, tr.last = sh.wx, sh.wy, frame
      seen[best] = true
    else
      local s = { frame = frame, gx = sh.wx, gy = sh.wy }
      if phase == "out" and J and J.ret_at then J.shots[#J.shots + 1] = s end
      tracks[#tracks + 1] = { x = sh.wx, y = sh.wy, last = frame, shot = s }
      seen[#tracks] = true
    end
  end
  for i = #tracks, 1, -1 do
    if not seen[i] then
      local tr = table.remove(tracks, i)
      tr.shot.rx, tr.shot.ry, tr.shot.burst = tr.x, tr.y, tr.last + 1
    end
  end
end

local function src_of(s)
  return src_by_tick[s.frame] or src_by_tick[s.frame - 1] or "?"
end

local function finish(g, why)
  local t = g.tank(US)
  J.used = J.shells0 and t and (J.shells0 - t.shells) or 0
  total_shells = total_shells + J.used
  -- the shell that killed him: burst frame nearest his death
  local k, kd = nil, math.huge
  if J.died and J.died.killer == US then
    for i, s in ipairs(J.shots) do
      if s.burst then
        local d = math.abs(s.burst - J.died.frame)
        if d < kd then k, kd = i, d end
      end
    end
  end
  -- the bend: his heading over the first 8 steps of the walk home against
  -- his heading over the last 8
  local bend = nil
  local P = J.path
  if #P >= 20 then
    local h0 = bearing(P[9][1] - P[1][1], P[9][2] - P[1][2])
    local h1 = bearing(P[#P][1] - P[#P - 8][1], P[#P][2] - P[#P - 8][2])
    bend = ((h1 - h0 + 128) % 256) - 128
  end
  local killed = J.died and J.died.killer == US
  if killed then kills = kills + 1 end
  if killed and k == 1 then first_kills = first_kills + 1 end
  local first = J.shots[1]
  results[#results + 1] = killed and tostring(k or "?") or "-"
  g.log(string.format("LRS job %d plan=%s us=(%d,%d)%s: %s shots=%d used=%d first_shot=r+%s ticks_to_kill=%s walk=%d bend=%s",
    J.trial, opt("LRS_PLAN", "south"), J.ux, J.uy, layout_of(J.trial).far and " far" or "",
    killed and string.format("KILLED r+%d by shot %s", J.died.frame - J.ret_at, tostring(k))
           or ("no kill (" .. why .. ")"),
    #J.shots, J.used, first and tostring(first.frame - J.ret_at) or "-",
    (killed and first) and tostring(J.died.frame - first.frame) or "-",
    #P, bend and tostring(bend) or "-"))
  for i, s in ipairs(J.shots) do
    local m = s.burst and J.at[s.burst - 1]
    local md = (m and s.rx) and math.sqrt((s.rx - m[1]) ^ 2 + (s.ry - m[2]) ^ 2)
    g.log(string.format("LRS  shell %d src=%s fired r+%d burst r+%s man %s%s",
      i, src_of(s), s.frame - J.ret_at, s.burst and tostring(s.burst - J.ret_at) or "-",
      md and string.format("%.0f", md) or "-",
      md and string.format(" (%+.0f,%+.0f)", s.rx - m[1], s.ry - m[2]) or ""))
  end
end

function on_tick(g, tick)
  frame = frame + 1
  if A == nil then
    local s1 = g.start(1)
    if not s1 then return end
    A = { cx = s1.x + 2, cy = s1.y - 10 }
  end
  if not spawned_us and frame >= 2 then
    spawned_us = true
    local u, err = g.spawn_bot{ slot = US, name = "Hunter", brain = OUR_BRAIN, team = 2,
                                start = 1, init = g.init_tokens(tokens()) }
    if u == nil then g.log("LRS spawn_bot(us) failed: " .. tostring(err)) end
    g.log("LRS tokens " .. tokens())
  end
  if not spawned_foe and frame >= 4 then
    spawned_foe = true
    local f, err = g.spawn_bot{ slot = FOE, name = "Walker", brain = FOE_BRAIN, team = 1,
                                start = 2 }
    if f == nil then g.log("LRS spawn_bot(foe) failed: " .. tostring(err)) end
  end
  if frame <= 240 then
    g.set_team(US, 2)
    g.set_team(FOE, 1)
  end
  local t, f = g.tank(US), g.tank(FOE)
  if not t or not f then return end

  if phase == "settle" then
    if frame == 60 then
      local ux, uy = A.cx - 7, A.cy - 3
      g.teleport(US, ux, uy, 64); g.set_boat(US, false)
      g.teleport(FOE, A.cx, A.cy, 128); g.set_boat(FOE, false)
    end
    if frame == 62 then
      local x0, y0 = math.max(21, A.cx - 30), math.max(21, A.cy - 10)
      local x1, y1 = math.min(235, A.cx + 24), math.min(235, A.cy + 26)
      g.fill_rect(x0, y0, x1, y1, g.TERRAIN.grass)
      g.log(string.format("LRS field (%d,%d)-(%d,%d) E=(%d,%d) start1=(%d,%d)",
        x0, y0, x1, y1, A.cx, A.cy, g.start(1).x, g.start(1).y))
    end
    if frame >= SETTLE_FRAMES then phase, phase_at = "place", frame end
    return
  end

  track_shells(g)

  local b = g.builder(FOE)
  local bstate = b and b.state or "?"
  local out = b and bstate ~= "in_tank" and bstate ~= "dead"

  if phase == "place" then
    if bstate == "in_tank" and #tracks == 0 then
      place(g)
      phase, phase_at = "order", frame
    end
  elseif phase == "order" then
    if frame >= phase_at + 2 then
      local wx, wy = work_square()
      g.builder_order(FOE, "road", wx, wy)
      phase, phase_at = "out", frame
      J.at = {}
    end
  elseif phase == "out" then
    if out and not J.died then
      J.at[frame] = { b.wx, b.wy }
      local still = J.prev and J.prev[1] == b.wx and J.prev[2] == b.wy
      if bstate == "returning" and still and not J.arrived then
        -- He is on W and works lgm_build_ticks. His tank sets off now, at
        -- grass speed at once, so it is at speed when he walks home (as in
        -- the recorded game) and the brain has measured its velocity.
        J.arrived = frame
        local plan = opt("LRS_PLAN", "south")
        g.bot_init(FOE, { drive = plan, job = tostring(trial) })
        if plan ~= "park" then g.set_speed(FOE, g.rule("speed_grass")) end
      end
      if J.arrived and bstate == "returning" and not still and not J.ret_at then
        -- the first step home
        J.ret_at = frame
        J.ret_tick = g.tick()
        put_us(g, g.rule("tank_full_shells"), { b.wx, b.wy })
        J.ux, J.uy = our_place()
        J.shells0 = g.rule("tank_full_shells")
        g.log(string.format("LRS job %d walk home starts: frame %d game tick %d man=(%d,%d) his tank=(%d,%d) (drive since r-%d)",
          trial, frame, J.ret_tick, b.wx, b.wy, f.wx, f.wy, frame - J.arrived))
      end
      if J.ret_at then J.path[#J.path + 1] = { b.wx, b.wy } end
      J.prev = { b.wx, b.wy }
    end
    if J.ret_at and (frame - J.ret_at) % 25 == 0 and out and not J.died then
      g.log(string.format("LRS  r+%d man=(%d,%d) his tank=(%d,%d) our shells=%d",
        frame - J.ret_at, b.wx, b.wy, f.wx, f.wy, t.shells))
    end
    if J.died then
      if frame >= J.died.frame + 30 then finish(g, "died"); phase, phase_at = "after", frame end
    elseif J.ret_at and bstate == "in_tank" then
      finish(g, "home"); phase, phase_at = "after", frame  -- short: g.log drops lines over 128 chars
    elseif J.ret_at and frame >= J.ret_at + JOB_FRAMES then
      finish(g, "time"); g.builder_recall(FOE); phase, phase_at = "after", frame
    elseif not J.ret_at and frame >= phase_at + 400 then
      finish(g, "never walked home"); g.builder_recall(FOE); phase, phase_at = "after", frame
    end
  elseif phase == "after" then
    if frame == phase_at + 1 then
      g.bot_init(FOE, { drive = "stop", job = tostring(trial) .. "x" })
    end
    if trial >= opt("LRS_TRIALS", #LAYOUT) and #tracks == 0 then
      local in_reach = 0
      for n = 1, trial do if not layout_of(n).far then in_reach = in_reach + 1 end end
      local need = opt("LRS_NEED_KILLS", in_reach)
      g.log(string.format("LRS_RESULT plan=%s kills=%d/%d first_shell=%d shells=%d [%s]",
        opt("LRS_PLAN", "south"), kills, trial, first_kills, total_shells, table.concat(results, " ")))
      verdict(kills >= need, string.format("kills %d/%d (need %d) first %d shells %d [%s]",
        kills, trial, need, first_kills, total_shells, table.concat(results, " ")))
      return
    end
    if bstate == "in_tank" and frame >= phase_at + 20 and trial < opt("LRS_TRIALS", #LAYOUT) then
      phase, phase_at = "place", frame
    end
  end
  if tick >= GATE_TICKS - 300 then
    verdict(false, string.format("out of time after %d jobs: kills %d [%s]",
      trial, kills, table.concat(results, " ")))
  end
end
