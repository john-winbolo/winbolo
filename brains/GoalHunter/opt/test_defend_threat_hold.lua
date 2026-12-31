-- =========================================================================
-- test_defend_threat_hold.lua -- standalone unit tests (2026-12-10) for
-- C.DEFEND_ALARM_THREAT_TILES (goals.lua M.defend_threat_hold, called from
-- the M.defend_alarm_status wrapper after DEFEND_ALARM_MIN_HOLD).
--
-- Game g08 2026-12-10, defend_pill t=60390-60422:
--   DEFEND_ALARM_OFF ... REJECT alarm_off:arrive_hold ... enemy=#2@9.9t
--   trigger=(dmg 0 in 250t, build (138,128) wall 31t lgm=2t) dist=8.5 (min 9)
-- The bot arrived and arrive_hold turned the alarm off with an enemy tank
-- 9.9 tiles from the pill and an enemy builder about to wall beside it.
-- Rule (Andrew approved 10 tiles): after the 5 s minimum hold, an arrived
-- off reason keeps the alarm on while an enemy tank or builder is within 10
-- euclidean tiles of the pill.  Never when allies cover the pill (wd_held)
-- or when the current goal already defends it (kill_lgm, attack_tank).
-- The alarm only keeps defend_pill in the pool at its normal price:
-- kill_lgm on the builder, attack_tank on the tank and refuel at low
-- armour still win on cost.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_defend_threat_hold.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
local function cap(...)
  local t = {}
  for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
  LOG[#LOG + 1] = table.concat(t, "")
end
package.loaded["print2"] = cap
_G.print2 = cap
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_dijkstra_lookup_by_kind = function() return 10 end
_G.cpf_dijkstra_trace_path_by_kind = function() return nil end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.cpf_lgm_travel_ticks_map = function() return 10 end
_G.cpf_influence_at = function() return 0 end
_G.KIND_NORMAL = 0
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end
_G.cpf_cost_to = function() return 1e30 end
_G.cpf_dijkstra_next_step = function() return nil end
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1

local C   = require("constants")
local cpf = require("cpathfinder")
cpf.influence_at        = function() return 0 end
cpf.smart_cost_dij_only = function() return 10 end
local G   = require("goals")
local AS  = require("ally_state")
C.DEFEND_ALARM_MODE = true
C.DEFEND_ALARM_V2   = false   -- the plain ring-11 condition 1
AS.init()

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then
    pass = pass + 1
    print(string.format("  ok   %s", name))
  else
    fail = fail + 1
    print(string.format("  FAIL %s   (got %s)", name, tostring(got)))
  end
end
local function has(s, sub) return s ~= nil and s:find(sub, 1, true) ~= nil end
local function log_find(sub)
  local n, last = 0, nil
  for _, l in ipairs(LOG) do if has(l, sub) then n, last = n + 1, l end end
  return n, last
end

-- Fixture: our pill #7 at (100,100), hit 10 ticks before NOW.  The alarm
-- turned on at NOW with our tank 20 tiles off; at T1 (after the 250-tick
-- minimum hold) the plain defend_pill has arrived, 8 tiles south (100,108).
local NOW = 40000
local T1 = NOW + 300
local PID, PMX, PMY = 7, 100, 100
local function world()
  return { pills = { [PID] = { owner = "friendly", mx = PMX, my = PMY, health = 10,
                               last_seen = NOW,
                               _alarm_hits = { { t = NOW - 10, src = "tank" } } } },
           bases = {}, tanks = {}, pill_at = {}, base_at = {} }
end
local function info(tmx, tmy, arm)
  return { tankx = tmx * 256 + 128, tanky = tmy * 256 + 128, player_number = 0,
           allies = 0x1, num_players = 2, objects = {}, carried_pills = 0,
           man_status = C.LGM_INTANK, inboat = false, armour = arm or 40, shells = 40,
           trees = 10, mines = 0, direction = 0, speed = 0 }
end
local function defend_goal()
  return { kind = "defend_pill", mx = PMX, my = PMY, target_id = PID, alarm = true,
           pill_mx = PMX, pill_my = PMY }
end
-- tank = { mx, my } of enemy tank #2 (nil = none); lgm = { mx, my } of an
-- enemy builder seen this tick (nil = none).
local function state(now, goal, tank, lgm)
  local perc = { enemy_tanks = {}, enemy_lgms = {},
                 friendly_pills_damaged = 0, attackable_pill_count = 0,
                 neutral_base_count = 0, hostile_base_count = 0,
                 friendly_base_count = 0, dead_neutral_pill_count = 0,
                 threat_at_tank = 0 }
  if tank then
    perc.enemy_tanks[1] = { id = 2, mx = tank[1], my = tank[2],
                            dist = math.sqrt((tank[1] - PMX) ^ 2 + (tank[2] - PMY) ^ 2) }
  end
  if lgm then
    perc.enemy_lgms[1] = { mx = lgm[1], my = lgm[2], wx = lgm[1] * 256 + 128,
                           wy = lgm[2] * 256 + 128, idnum = 5, dist = 6 }
  end
  return { tick = now, goal = goal, phase = "middle", cost_cache = {},
           armour_target = 40, shell_target = 40, perc = perc }
end
local TANK99 = { 107, 107 }    -- 9.9 tiles from the pill (the g08 tank)
local TANK104 = { 110, 103 }   -- 10.4 tiles: inside the ring 11, outside 10
-- Turn the alarm on at NOW (tank far), then ask at `now` with the arrived
-- defend_pill at (100,108).
local function arrived(w, now, tank, lgm, goal)
  local p = w.pills[PID]
  G.defend_alarm_status(state(NOW, defend_goal(), TANK99), w, info(80, 100), p, NOW, 80, 100)
  local hits = p._alarm_hits
  hits[#hits + 1] = { t = now - 10, src = "tank" }   -- keep the trigger alive
  return G.defend_alarm_status(state(now, goal or defend_goal(), tank, lgm), w,
                               info(100, 108), p, now, 100, 108)
end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("DEFEND_ALARM_THREAT_TILES default 10", C.DEFEND_ALARM_THREAT_TILES == 10)
check("mast = 0", C.PRESETS.mast.DEFEND_ALARM_THREAT_TILES == 0)
check("keel = 0", C.PRESETS.keel.DEFEND_ALARM_THREAT_TILES == 0)
check("DEFEND_ALARM_MIN_HOLD still 250", C.DEFEND_ALARM_MIN_HOLD == 250)
do
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has DEFEND_ALARM_THREAT_TILES", seen.DEFEND_ALARM_THREAT_TILES)
end

-- ── a. g08: tank 9.9 tiles, arrived after the minimum hold ───────────────
print("a. g08: enemy tank 9.9 tiles from the pill")
do
  local w = world()
  LOG = {}
  local on, why, key, a = arrived(w, T1, TANK99)
  check("arrived at T1: alarm ON", on == true, why)
  check("  threat_hold tank#2@9.9t", a and a.threat_hold == "tank#2@9.9t", a and a.threat_hold)
  check("  raw reason too_close arrived", a and has(a.threat_hold_why, "arrived"), a and a.threat_hold_why)
  check("  not the minimum hold", a and a.min_hold == nil)
  local n, l = log_find("DEFEND_ALARM_THREAT_HOLD")
  if HAS_PRINT2 then
    check("  one DEFEND_ALARM_THREAT_HOLD line", n == 1, n)
    check("  line text", has(l, "DEFEND_ALARM_THREAT_HOLD t=40300 pill=(100,100) threat=tank#2@9.9t raw=alarm_off:too_close (DEFEND_ALARM_THREAT_TILES 10)"), l)
  end
  -- Next tick: arrive_hold is stamped, the threat keeps it on, no new line.
  local p = w.pills[PID]
  local on2, why2, _, a2 = G.defend_alarm_status(state(T1 + 1, defend_goal(), TANK99), w,
                                                 info(100, 108), p, T1 + 1, 100, 108)
  check("T1+1 arrive_hold: alarm ON", on2 == true, why2)
  check("  raw reason arrive_hold", a2 and has(a2.threat_hold_why, "arrive_hold"), a2 and a2.threat_hold_why)
  if HAS_PRINT2 then
    check("  throttled: still one line", (log_find("DEFEND_ALARM_THREAT_HOLD")) == 1)
  end
  G.defend_alarm_status(state(T1 + 50, defend_goal(), TANK99), w, info(100, 108), p, T1 + 50, 100, 108)
  if HAS_PRINT2 then
    check("  50 ticks later: a second line", (log_find("DEFEND_ALARM_THREAT_HOLD")) == 2)
  end
  -- The tank leaves: arrive_hold turns the alarm off.
  local on3, why3 = G.defend_alarm_status(state(T1 + 51, defend_goal(), TANK104), w,
                                          info(100, 108), p, T1 + 51, 100, 108)
  check("tank moves to 10.4 tiles: OFF arrive_hold", on3 == false and has(why3, "arrive_hold"), why3)
end

-- ── b. the minimum hold still runs first ─────────────────────────────────
print("b. inside the minimum hold")
do
  local w = world()
  local on, _, _, a = arrived(w, NOW + 30, TANK99)
  check("NOW+30: ON on min_hold", on == true and a.min_hold == 220, a and a.min_hold)
  check("  no threat_hold", a.threat_hold == nil)
end

-- ── c. no clear threat: off ──────────────────────────────────────────────
print("c. tank at 10.4 tiles, no builder")
do
  local on, why = arrived(world(), T1, TANK104)
  check("OFF too_close arrived", on == false and has(why, "arrived"), why)
end

-- ── d. enemy builder near the pill ───────────────────────────────────────
print("d. enemy builder")
do
  local on, _, _, a = arrived(world(), T1, TANK104, { 103, 100 })
  check("builder 3 tiles from the pill seen this tick: ON", on == true and a and a.threat_hold == "lgm@3.0t",
        a and a.threat_hold)
  local w = world()
  local p = w.pills[PID]
  p._alarm_build = { mx = 101, my = 101, t = T1 - 31, what = "wall" }
  p._alarm_lgm_tick = T1 - 2
  local on2, _, _, a2 = arrived(w, T1, TANK104)
  check("build (101,101) 31t ago, builder seen 2t ago: ON", on2 == true and a2
        and a2.threat_hold == "build(101,101)@1.4t lgm=2t", a2 and a2.threat_hold)
  w = world(); p = w.pills[PID]
  p._alarm_build = { mx = 101, my = 101, t = T1 - 31, what = "wall" }
  p._alarm_lgm_tick = T1 - 400
  check("build but builder not seen inside the window: OFF", (arrived(w, T1, TANK104)) == false)
end

-- ── e. allies cover the pill: off ────────────────────────────────────────
print("e. well defended")
do
  local w = world()
  local p = w.pills[PID]
  G.defend_alarm_status(state(NOW, defend_goal(), TANK99), w, info(80, 100), p, NOW, 80, 100)
  local real = G._defend_alarm_status_raw
  G._defend_alarm_status_raw = function()
    return false, "arrive_hold(40 left)", "arrive_hold", { wd_held = true }
  end
  local on, _, key, a = G.defend_alarm_status(state(T1, defend_goal(), TANK99), w,
                                              info(100, 108), p, T1, 100, 108)
  G._defend_alarm_status_raw = real
  check("arrive_hold + wd_held, tank 9.9: OFF", on == false and key == "arrive_hold", key)
  check("  no threat_hold", a and a.threat_hold == nil)
end

-- ── f. the current goal already defends the pill: off ────────────────────
print("f. kill_lgm / attack_tank count as defending")
do
  local w = world()
  arrived(w, T1, TANK99)           -- stamps the arrive hold
  local p = w.pills[PID]
  local kl = { kind = "kill_lgm", target_id = 5, mx = 103, my = 100,
               _lgm_track = { mx = 103, my = 100 } }
  local on, why = G.defend_alarm_status(state(T1 + 1, kl, TANK99, { 103, 100 }), w,
                                        info(100, 108), p, T1 + 1, 100, 108)
  check("kill_lgm on the builder near the pill: OFF", on == false and has(why, "arrive_hold"), why)
  local at = { kind = "attack_tank", target_id = 2, mx = 107, my = 107 }
  on, why = G.defend_alarm_status(state(T1 + 2, at, TANK99), w, info(100, 108), p, T1 + 2, 100, 108)
  check("attack_tank on #2: OFF", on == false and has(why, "arrive_hold"), why)
end

-- ── g. the pool: normal price, other goals still win ─────────────────────
print("g. pool")
do
  -- Normal price: the threat-held row costs what the min-hold row costs.
  local function row(now)
    local w = world()
    arrived(w, now, TANK99)
    w.pills[PID]._alarm_hits = { { t = now - 10, src = "tank" } }   -- same 1 hit
    LOG = {}
    local st = state(now, defend_goal(), TANK99)
    local ok, d = pcall(G._eval_defend_pill, st, w, info(100, 108), 100, 108, false, 40)
    if not ok then print("    defend error: " .. tostring(d)); d = nil end
    return d
  end
  local held = row(NOW + 30)
  local threat = row(T1)
  check("threat-held defend row exists", threat and threat.goal and threat.goal.target_id == PID)
  check("  same cost as the min-hold row (no discount)", held and threat and held.cost == threat.cost,
        tostring(held and held.cost) .. " vs " .. tostring(threat and threat.cost))
  local _, l = log_find("DEFEND_ALARM_ON")
  if HAS_PRINT2 then
    check("  DEFEND_ALARM_ON says threat_hold(tank#2@9.9t)", has(l, "threat_hold(tank#2@9.9t) raw=alarm_off:"), l)
  end

  -- kill_lgm on the builder beside the pill beats the held defend row.
  local w = world()
  arrived(w, T1, TANK99)
  local st = state(T1 + 1, defend_goal(), TANK99, { 101, 102 })
  local inf = info(100, 108)
  local ok, err = pcall(G.fill_pool_cache, st, w, inf)
  check("fill_pool_cache runs", ok, err)
  ok, err = pcall(G.refresh_kill_lgm, st, inf, w)
  check("refresh_kill_lgm runs", ok, err)
  local pc = st.pool_cache or {}
  local d, k, at = pc[2], pc[13], pc[9]
  check("defend row held in the pool", d and d.goal and d.goal.kind == "defend_pill")
  check("kill_lgm row for the builder", k and k.goal and k.goal.kind == "kill_lgm")
  check("kill_lgm beats the held defend row", d and k and k.cost < d.cost,
        tostring(k and k.cost) .. " vs " .. tostring(d and d.cost))
  check("attack_tank on #2 beats the held defend row", d and at and at.cost < d.cost,
        tostring(at and at.cost) .. " vs " .. tostring(d and d.cost))

  -- Refuel at armour 5 beats the held defend row.
  w = world()
  arrived(w, T1, TANK99)
  w.bases = { [3] = { mx = 92, my = 108, owner = "friendly", health = 90, armour = 90,
                      shells = 40, last_seen = T1 } }
  st = state(T1 + 1, defend_goal(), TANK99)
  st.perc.friendly_base_count = 1
  ok, err = pcall(G.fill_pool_cache, st, w, info(100, 108, 5))
  check("fill_pool_cache (armour 5) runs", ok, err)
  pc = st.pool_cache or {}
  check("defend row held (armour 5)", pc[2] and pc[2].goal and pc[2].goal.kind == "defend_pill")
  check("refuel at armour 5 beats the held defend row",
        pc[1] and pc[2] and pc[1].cost < pc[2].cost,
        tostring(pc[1] and pc[1].cost) .. " vs " .. tostring(pc[2] and pc[2].cost))
end

-- ── h. knob 0 = old behaviour ────────────────────────────────────────────
print("h. knob 0")
do
  local old = C.DEFEND_ALARM_THREAT_TILES
  C.DEFEND_ALARM_THREAT_TILES = 0
  LOG = {}
  local on, why, _, a = arrived(world(), T1, TANK99)
  check("tank 9.9, arrived at T1: OFF (old)", on == false and has(why, "arrived"), why)
  check("  no threat_hold", a and a.threat_hold == nil)
  check("  no DEFEND_ALARM_THREAT_HOLD line", (log_find("DEFEND_ALARM_THREAT_HOLD")) == 0)
  -- MAST / KEEL: both holds off.
  local mh = C.DEFEND_ALARM_MIN_HOLD
  C.DEFEND_ALARM_MIN_HOLD = 0
  on = arrived(world(), T1, TANK99)
  check("both knobs 0: OFF", on == false)
  C.DEFEND_ALARM_THREAT_TILES = old
  on = arrived(world(), T1, TANK99)
  check("MIN_HOLD 0, THREAT 10: ON", on == true)
  C.DEFEND_ALARM_MIN_HOLD = mh
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
