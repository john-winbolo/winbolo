-- =========================================================================
-- test_kill_me_sticky.lua -- standalone unit tests (2026-12-06) for the bug
-- fix C.KILL_ME_WAIT_STICKY, debug session 20261205_233341_1_shakedown_chew
-- bot1 t=8647. bot1 (armour 5, 3 pills, builder dead) held kill_me_wait at
-- (128,146). Ally bot0 had claimed it and was shooting it. At the replan the
-- cover pick moved the wait tile to (129,144) and the pool priced it as a
-- new target:
--   [2] kill_me_wait@129,144 total=222.5 base=15.0 pen=207.5 inf=0.50
--       hyst=target sw=15.0 cmt=50.0 histT=0 histK=10 claim=p0
--   [1] refuel_at_base@126,143 total=69.4 base=-10.6 pen=80.0 hyst=type
--       sw=30 cmt=50
-- 222.5 = 15 x0.5 + sw 15 + cmt 50 + history 150 (cap; ten own wait tiles).
-- refuel won, the token dropped and bot0 left.
--
-- Knob on: a kill_me_wait row is the kill_me_wait goal we hold, on any tile
-- (no switch, no commitment, no history), and while claimed the row keeps
-- the tile we hold. Knob off: the old rule. Off in PRESETS.keel and .mast.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_kill_me_sticky.lua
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
_G.cpf_dijkstra_lookup_by_kind = function() return 100 end
_G.cpf_influence_at = function() return 0 end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end
_G.cpf_dijkstra_trace_path = function() return nil end

local C  = require("constants")
local G  = require("goals")
local AS = require("ally_state")
G.warm_ready = function() return true end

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

local NOW = 8647
local CUR_MX, CUR_MY = 128, 146     -- the wait tile bot1 held
local NEW_MX, NEW_MY = 129, 144     -- the tile the cover pick moved it to
local RMX, RMY = 126, 143           -- refuel base #1

-- The kill_me_wait tiles sat in the enemy half (inf 0.50 in the log); the
-- refuel row had inf 1.00 (refuel_at_base is not scaled).
local real_inf = G.influence_mult_at
G.influence_mult_at = function(mx, my)
  if (mx == CUR_MX and my == CUR_MY) or (mx == NEW_MX and my == NEW_MY) then
    return 0.5, 0
  end
  return 1.0, 0
end

local function info()
  return { player_number = 1, allies = 0x3, num_players = 4, objects = {},
           tankx = CUR_MX * 256, tanky = CUR_MY * 256, man_x = 0, man_y = 0,
           man_status = C.LGM_DEAD, trees = 0, gun_angle = 0, angle = 0, speed = 0,
           shells = 26, mines = 0, armour = 5, carried_pills = 3 }
end
local function cur_goal()
  return { kind = "kill_me_wait", mx = CUR_MX, my = CUR_MY, target_id = -1,
           wx = CUR_MX * 256 + 128, wy = CUR_MY * 256 + 128, km_claimed_by = 0 }
end
local function moved_goal()
  return { kind = "kill_me_wait", mx = NEW_MX, my = NEW_MY, target_id = -1,
           wx = NEW_MX * 256 + 128, wy = NEW_MY * 256 + 128, km_claimed_by = 0 }
end
local function refuel_goal()
  return { kind = "refuel_at_base", mx = RMX, my = RMY, target_id = 1 }
end
-- bot1's last ten picks, all kill_me_wait on wandering tiles (FINAL_SCORES
-- rows t=7947..8547); none on (129,144), so histT=0 and histK=10.
local HIST_TILES = { {126,143}, {131,150}, {128,149}, {127,148}, {127,150},
                     {128,146}, {126,143}, {127,146}, {130,148}, {132,148} }
local function history()
  local h = {}
  for i, t in ipairs(HIST_TILES) do
    h[i] = { kind = "kill_me_wait", mx = t[1], my = t[2], tick = 7900 + i * 50 }
  end
  return h
end

-- ── 0. knob ──────────────────────────────────────────────────────────────
print("0. knob")
check("KILL_ME_WAIT_STICKY default true", C.KILL_ME_WAIT_STICKY == true)
check("keel KILL_ME_WAIT_STICKY = false", C.PRESETS.keel.KILL_ME_WAIT_STICKY == false)
check("mast KILL_ME_WAIT_STICKY = false", C.PRESETS.mast.KILL_ME_WAIT_STICKY == false)
do
  local PR = require("pool_render")
  local seen, sorted, prev = {}, true, nil
  for _, n in ipairs(PR.C_NAMES) do
    seen[n] = true
    if prev and n < prev then sorted = false end
    prev = n
  end
  check("C_NAMES has KILL_ME_WAIT_STICKY", seen.KILL_ME_WAIT_STICKY)
  check("C_NAMES still sorted", sorted)
end

-- ── 1. km_same_wait ──────────────────────────────────────────────────────
print("1. km_same_wait")
do
  check("moved kill_me_wait = same goal", G.km_same_wait(moved_goal(), cur_goal()) == true)
  check("same tile = same goal", G.km_same_wait(cur_goal(), cur_goal()) == true)
  check("refuel vs kill_me_wait: no", G.km_same_wait(refuel_goal(), cur_goal()) == false)
  check("kill_me_wait vs refuel cur: no", G.km_same_wait(moved_goal(), refuel_goal()) == false)
  check("nil cur: no", G.km_same_wait(moved_goal(), nil) == false)
  local saved = C.KILL_ME_WAIT_STICKY
  C.KILL_ME_WAIT_STICKY = false
  check("knob off: no", G.km_same_wait(moved_goal(), cur_goal()) == false)
  C.KILL_ME_WAIT_STICKY = saved
end

-- ── 2. goal_selection at t=8647 ──────────────────────────────────────────
-- refuel's pool row is a stand-in priced so the row lands on the log's
-- base -10.6 after the refuel shaping (see REFUEL_RAW below).
print("2. goal_selection, t=8647")
C.WSIM_ENABLED = false
local REFUEL_RAW = 6.1
local function run(knob, prep)
  local saved = C.KILL_ME_WAIT_STICKY
  C.KILL_ME_WAIT_STICKY = knob
  AS.init()
  AS.set_info(0, NOW, { goal = "attack_tank", kmc = "010014" })
  local st = { tick = NOW, goal = cur_goal(), goal_set_tick = NOW - 100,
               perc = { enemy_tanks = {} }, loaded_no_lgm = true,
               km = { claimed_by = 0, executing = true } }
  st.phase = "middle"
  st.goal_history = history()
  st.cost_cache, st.builder, st.blocked, st.history = {}, {}, {}, {}
  st.perc.friendly_pills_damaged, st.perc.attackable_pill_count = 0, 0
  st.perc.neutral_base_count, st.perc.hostile_base_count = 0, 0
  st.perc.friendly_base_count, st.perc.dead_neutral_pill_count = 1, 0
  st.perc.threat_at_tank = 0
  st.armour_target, st.shell_target = 40, 20
  st.pool_cache = {
    [1]  = { cost = REFUEL_RAW, goal = refuel_goal(), desc = "refuel#1@(126,143)" },
    [15] = { cost = C.KILL_ME_WAIT_COST, goal = moved_goal(),
             desc = "kill_me_wait@(129,144) cost=15 [cover] claim=p0" },
  }
  if prep then prep(st) end
  LOG = {}
  _G.BRAIN_DEBUG_MODE = true
  local ok, res = pcall(G.pick_goal, st, { pills = {}, bases = {}, tanks = {} }, info(), false)
  _G.BRAIN_DEBUG_MODE = nil
  C.KILL_ME_WAIT_STICKY = saved
  return ok, ok and res or {}, ok and "" or res
end
local function row(kind)
  for _, l in ipairs(LOG) do
    if l:find("] " .. kind .. "@", 1, true) and l:find("total=", 1, true) then return l end
  end
  return nil
end
local function log_has(s)
  for _, l in ipairs(LOG) do if l:find(s, 1, true) then return l end end
  return nil
end
local function total(l)
  return tonumber(l and l:match("total=([%-%d%.]+)") or "")
end
do
  -- Old rule: the logged numbers, refuel wins.
  local ok, pick, err = run(false)
  check("old: pick_goal ran", ok, err)
  local k = row("kill_me_wait") or ""
  if HAS_PRINT2 then
    check("old: kill_me_wait hyst target sw 15 cmt 50",
          k:find("hyst=target sw=15.0 cmt=50.0", 1, true) ~= nil, k)
    check("old: histT=0 histK=10", k:find("histT=0 histK=10", 1, true) ~= nil, k)
    check("old: kill_me_wait total 222.5", k:find("total=222.5", 1, true) ~= nil, k)
  end
  local r = row("refuel_at_base") or ""
  if HAS_PRINT2 then
    check("old: refuel hyst type sw 30 cmt 50", r:find("hyst=type sw=30.0 cmt=50.0", 1, true) ~= nil, r)
  end
  local rt = total(r)
  if HAS_PRINT2 then
    check("old: refuel total below 222.5", rt and rt < 222.5, rt)
  end
  print(string.format("       refuel row: total=%s (log 69.4)", tostring(rt)))
  check("old: refuel_at_base wins", pick.kind == "refuel_at_base", pick.kind)
  check("old: no KILL_ME_STICKY line", log_has("KILL_ME_STICKY") == nil)

  -- New rule: moved tile = same goal.
  ok, pick, err = run(true)
  check("new: pick_goal ran", ok, err)
  k = row("kill_me_wait") or ""
  if HAS_PRINT2 then
    check("new: hyst none:km_sticky sw 0 cmt 0",
          k:find("hyst=none:km_sticky sw=0.0 cmt=0.0", 1, true) ~= nil, k)
    check("new: no history (histT=0 histK=0)", k:find("histT=0 histK=0", 1, true) ~= nil, k)
    check("new: kill_me_wait total 7.5", k:find("total=7.5", 1, true) ~= nil, k)
  end
  check("new: kill_me_wait wins", pick.kind == "kill_me_wait", pick.kind)
  local l = log_has("KILL_ME_STICKY t=8647 tile_was=128,146 tile_now=129,144 sw_was=15.0 cmt_was=50.0 hist_was=150.0 (histT=0 histK=10) claim=p0")
  if HAS_PRINT2 then
    check("new: KILL_ME_STICKY logged", l ~= nil, l)
    check("new: desc carries km_sticky", k:find("km_sticky{", 1, true) ~= nil, k)
  end

  -- Same tile: nothing to waive, no log line.
  ok, pick, err = run(true, function(st)
    st.pool_cache[15].goal = cur_goal()
  end)
  k = row("kill_me_wait") or ""
  if HAS_PRINT2 then
    check("same tile: hyst - and total 7.5",
          k:find("hyst=- sw=0.0 cmt=0.0", 1, true) ~= nil and k:find("total=7.5", 1, true) ~= nil, k)
  end
  check("same tile: no KILL_ME_STICKY", log_has("KILL_ME_STICKY") == nil)

  -- A different current goal: a kill_me_wait row pays as before.
  ok, pick, err = run(true, function(st)
    st.goal = refuel_goal()
    st.goal_history = {}
  end)
  k = row("kill_me_wait") or ""
  if HAS_PRINT2 then
    check("cur refuel: kill_me_wait pays hyst type", k:find("hyst=type sw=30.0", 1, true) ~= nil, k)
  end
  check("cur refuel: no KILL_ME_STICKY", log_has("KILL_ME_STICKY") == nil)
end

-- ── 3. eval_wait keeps the claimed tile ──────────────────────────────────
print("3. eval_wait tile while claimed")
do
  local real_fc = G.find_cover_tile
  G.find_cover_tile = function() return nil, { mx = NEW_MX, my = NEW_MY } end
  -- armour: the row's own floor (ARMOUR_CRITICAL) is waived only while
  -- executing, so the unclaimed case uses bot1's armour at t=8300 (20).
  local function ev(knob, claimed, goal, armour)
    local saved = C.KILL_ME_WAIT_STICKY
    C.KILL_ME_WAIT_STICKY = knob
    AS.init()
    AS.set_info(0, NOW, { goal = "attack_tank" })
    local st = { tick = NOW, goal = goal, loaded_no_lgm = true,
                 perc = { enemy_tanks = {} },
                 km = { claimed_by = claimed, executing = claimed ~= nil } }
    local inf = info()
    if armour then inf.armour = armour end
    local ok, r = pcall(G.km_eval_wait, st, { pills = {}, bases = {}, tanks = {} },
                        inf, CUR_MX, CUR_MY)
    C.KILL_ME_WAIT_STICKY = saved
    return ok, r
  end
  local ok, r = ev(true, 0, cur_goal())
  check("claimed: eval ran", ok and r ~= nil, ok and r or "")
  local g = ok and r and r.goal or {}
  check("claimed: tile held at 128,146", g.mx == CUR_MX and g.my == CUR_MY,
        tostring(g.mx) .. "," .. tostring(g.my))
  ok, r = ev(true, nil, cur_goal(), 20)
  g = ok and r and r.goal or {}
  check("not claimed: cover pick 129,144", g.mx == NEW_MX and g.my == NEW_MY,
        tostring(g.mx) .. "," .. tostring(g.my))
  ok, r = ev(false, 0, cur_goal())
  g = ok and r and r.goal or {}
  check("knob off: cover pick 129,144", g.mx == NEW_MX and g.my == NEW_MY,
        tostring(g.mx) .. "," .. tostring(g.my))
  ok, r = ev(true, 0, refuel_goal())
  g = ok and r and r.goal or {}
  check("claimed, cur not kill_me_wait: cover pick", g.mx == NEW_MX and g.my == NEW_MY,
        tostring(g.mx) .. "," .. tostring(g.my))
  G.find_cover_tile = real_fc
end
G.influence_mult_at = real_inf

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
