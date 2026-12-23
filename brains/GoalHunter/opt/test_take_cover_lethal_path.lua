-- =========================================================================
-- test_take_cover_lethal_path.lua -- standalone unit tests (2026-12-10)
-- for C.TAKE_COVER_LETHAL_PATH and C.TAKE_COVER_PRETEND_HAUL_MARGIN.
-- Lenovo bench HELM vs MAST, DH-Oil Rig Corners (brain ticks):
--   A  20261209_235434_2_helm100c_g016 bot1 t=29210: tank (137,110),
--      armour 20, beside angry enemy pill #14 (137,109), here_pill_at 171;
--      pick (128,110), travel 1079, path_danger 1058; dead at t=29261.
--   B  20261209_235434_3_helm100c_g016 bot1 t=44697: tank (108,114),
--      armour 25, beside enemy pill #10 (109,115), here_pill_at 89-383;
--      pick (108,123), travel 1197, path_danger 1142; dead at t=44941.
--   C  20261209_223606_4_helm100c_g010 bot0 t=71563: armour 30,
--      attack_pill #10 plan_position; HAUL_SHELL no_blocker pill#11
--      pretend=true; take_cover haul floor 10 for (125,123), here 16.3,
--      best 17.0, danger margin 0.7; beat the take (184.2).
-- The logs do not print the pill anger proxy. Test values: 0.85 (A, B)
-- = 3 hits on the proxy = the minimum reload 6 (an angry stamp of 171
-- needs about that), and 0 (calm, reload 100) as the contrast. Terrain:
-- grass (speed 12, 256/12 = 21.33 ticks a tile).
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_take_cover_lethal_path.lua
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
_G.cpf_influence_at = function() return 0 end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end   -- grass everywhere
_G.cpf_dijkstra_trace_path = function() return nil end
_G.OBJECT_TANK, _G.OBJECT_SHOT = _G.OBJECT_TANK or 0, _G.OBJECT_SHOT or 1

-- Path search stubs: per destination a Dijkstra total, its danger part and
-- the traced path (flat x,y list).
local DIJ = {}
local function key(x, y) return y * 256 + x end
_G.cpf_dijkstra_lookup_by_kind = function(_, x, y)
  local e = DIJ[key(x, y)]
  return e and e[1] or 1e30
end
_G.cpf_dijkstra_trace_path_by_kind = function(_, x, y)
  local e = DIJ[key(x, y)]
  return e and e[3] or nil
end
_G.cpf_danger_at = function() return 100 end
_G.cpf_dijkstra_lookup_subtract_by_kind = function(_, x, y)
  local e = DIJ[key(x, y)]
  return e[1] - e[2]
end
_G.cpf_cost_to = function() return 1e30 end
_G.cpf_trace_last_search = function() return {} end

local C      = require("constants")
local G      = require("goals")
local danger = require("danger")
local threat = require("threat")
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
local function near(a, b) return a and math.abs(a - b) < 1e-6 end

-- A straight path (start tile included, as the slate trace gives it).
local function line(x0, y0, x1, y1)
  local p = {}
  local n = math.max(math.abs(x1 - x0), math.abs(y1 - y0))
  for i = 0, n do
    p[#p + 1] = x0 + (x1 - x0) * i / n
    p[#p + 1] = y0 + (y1 - y0) * i / n
  end
  return p
end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("TAKE_COVER_LETHAL_PATH default true", C.TAKE_COVER_LETHAL_PATH == true)
check("TAKE_COVER_PRETEND_HAUL_MARGIN default true", C.TAKE_COVER_PRETEND_HAUL_MARGIN == true)
check("keel: LETHAL_PATH false", C.PRESETS.keel.TAKE_COVER_LETHAL_PATH == false)
check("mast: LETHAL_PATH false", C.PRESETS.mast.TAKE_COVER_LETHAL_PATH == false)
check("keel: PRETEND_HAUL_MARGIN false", C.PRESETS.keel.TAKE_COVER_PRETEND_HAUL_MARGIN == false)
check("mast: PRETEND_HAUL_MARGIN false", C.PRESETS.mast.TAKE_COVER_PRETEND_HAUL_MARGIN == false)
do
  local bad = {}
  for pn, t in pairs(C.PRESETS) do
    for k, v in pairs(t) do
      if k ~= "by_difficulty" and C[k] ~= nil and type(C[k]) ~= type(v) then
        bad[#bad + 1] = pn .. "." .. k
      end
    end
  end
  check("no preset value with the wrong type", #bad == 0, table.concat(bad, " "))
  local seen = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do seen[n] = true end
  check("C_NAMES has TAKE_COVER_LETHAL_PATH", seen.TAKE_COVER_LETHAL_PATH)
  check("C_NAMES has TAKE_COVER_PRETEND_HAUL_MARGIN", seen.TAKE_COVER_PRETEND_HAUL_MARGIN)
end

-- ── 1. expected damage on the path ───────────────────────────────────────
print("1. tc_path_damage, case A path (137,110) -> (128,110)")
local PATH_A = line(137, 110, 128, 110)
local function world_a(anger)
  return { pills = {
    [14] = { mx = 137, my = 109, owner = "hostile", health = 15, anger = anger, anger_tick = 29210 },
    [5]  = { mx = 137, my = 122, owner = "friendly", health = 15 },
  }, bases = {} }
end
local function info_a(arm)
  return { player_number = 1, objects = {}, inboat = false, tankx = 137 * 256 + 128,
           tanky = 110 * 256 + 128, shells = 16, trees = 16, mines = 3, armour = arm or 20 }
end
do
  -- In range of #14 (8 squares): (136..130,110) = 7 tiles; (129,110) is
  -- 8.06 away. 7 x 21.333 = 149.33 ticks.
  local st = { tick = 29210 }
  local d, pid, shots = G.tc_path_damage(st, world_a(0.85), info_a(20), 137, 110, PATH_A)
  check("angry: 24 shots (149.33 / 6)", shots == 24, shots)
  check("angry: damage 120 >= armour 20", d == 120, d)
  check("angry: worst pill #14", pid == 14, pid)
  d, pid, shots = G.tc_path_damage(st, world_a(0), info_a(20), 137, 110, PATH_A)
  check("calm: 1 shot (149.33 / 100)", shots == 1, shots)
  check("calm: damage 5 < armour 20", d == 5, d)
  local w = world_a(0.85); w.pills[14].owner = "friendly"
  check("own pill: no damage", G.tc_path_damage(st, w, info_a(20), 137, 110, PATH_A) == 0)
  w = world_a(0.85); w.pills[14].health = 0
  check("dead pill: no damage", G.tc_path_damage(st, w, info_a(20), 137, 110, PATH_A) == 0)
end

-- ── 2. path danger weight scales with armour ─────────────────────────────
print("2. tc_travel_cost, case A travel 1079, path_danger 1058")
do
  local i20, i40 = info_a(20), info_a(40)
  local c20 = G.tc_travel_cost(1079, 1058, i20)
  local c40 = G.tc_travel_cost(1079, 1058, i40)
  check("armour 20: 0.6*21 + 0.10*1058 = 118.4", near(c20, 118.4), c20)
  check("armour 40: 0.6*21 + 0.05*1058 = 65.5", near(c40, 65.5), c40)
  check("no info: flat 0.05", near(G.tc_travel_cost(1079, 1058), 65.5))
  C.TAKE_COVER_LETHAL_PATH = false
  check("knob off: flat 0.05 at armour 20", near(G.tc_travel_cost(1079, 1058, i20), 65.5))
  C.TAKE_COVER_LETHAL_PATH = true
end

-- ── 3. the scan, case A ──────────────────────────────────────────────────
print("3. find_cover_tile, case A")
danger.cover_weight = function() return 0 end
threat.pill_at = function(x, y)
  local dx, dy = x - 137, y - 109
  return (dx * dx + dy * dy <= 81) and 171 or 0
end
DIJ[key(128, 110)] = { 1079, 1058, PATH_A }
local function scan(world, info, tick)
  local state = { tick = tick or 29210, perc = { enemy_tanks = {} } }
  local here, best, _, cands, rej = G.find_cover_tile(state, world, info, 137, 110)
  return here, best, cands, rej, state
end
do
  local _, best, cands, rej, st = scan(world_a(0.85), info_a(20))
  local row
  for _, c in ipairs(cands) do if c.mx == 128 and c.my == 110 then row = c end end
  check("angry: (128,110) rejected lethal_path", row and row.reject == "lethal_path",
        row and row.reject)
  check("angry: row path_dmg 120", row and row.path_dmg == 120, row and row.path_dmg)
  check("angry: no pick", best == nil, best and (best.mx .. "," .. best.my))
  check("angry: scan reject lethal_path", rej == "lethal_path", rej)
  check("angry: n_lethal 1", st._cover_scan.n_lethal == 1, st._cover_scan.n_lethal)

  _, best, _, rej = scan(world_a(0), info_a(20))
  check("calm: (128,110) kept (5 < 20)", best and best.mx == 128 and best.my == 110, rej)
  check("calm: path_dmg 5 on the pick", best and best.path_dmg == 5, best and best.path_dmg)
  check("calm: adj uses 0.10 (armour 20)", best and near(best.adj, best.safety - 118.4),
        best and best.adj)

  C.TAKE_COVER_LETHAL_PATH = false
  _, best, _, rej, st = scan(world_a(0.85), info_a(20))
  check("knob off: the old pick (128,110)", best and best.mx == 128 and best.my == 110, rej)
  check("knob off: no path_dmg", best and best.path_dmg == nil)
  check("knob off: flat 0.05 adj", best and near(best.adj, best.safety - 65.5), best and best.adj)
  check("knob off: no n_lethal", st._cover_scan.n_lethal == nil, st._cover_scan.n_lethal)
  C.TAKE_COVER_LETHAL_PATH = true
end

-- ── 4. the eval row, case A: lethal_path reject ──────────────────────────
print("4. eval_take_cover, case A")
danger.panic_scores = function() return false, 20.0, "test" end
danger.should_panic_build = function() return false, nil, "lgm_out" end
do
  _G.BRAIN_DEBUG_MODE = true
  LOG = {}
  local st = { tick = 29211, vuln = 75, imdanger = 10, perc = { enemy_tanks = {} } }
  local r = G._eval_take_cover(st, world_a(0.85), info_a(20), 137, 110, false, 16)
  check("row rejected", r.cost >= C.TAKE_COVER_REJECT_COST, r.cost)
  check("reason lethal_path", r._reject == "lethal_path", r._reject)
  local line_ok = false
  for _, l in ipairs(LOG) do
    if l:find("TAKE_COVER_REJECT t=29211 reason=lethal_path", 1, true)
       and l:find("armour=20 lethal=1", 1, true)
       and l:find("least_dmg=120 most_dmg=120 (pill #14 24 shots)", 1, true) then
      line_ok = true
    end
  end
  if HAS_PRINT2 then
    check("print2 TAKE_COVER_REJECT lethal_path line", line_ok, LOG[#LOG])
  end
  _G.BRAIN_DEBUG_MODE = nil
end

-- ── 5. case B ────────────────────────────────────────────────────────────
print("5. case B (108,114) -> (108,123), pill #10 (109,115), armour 25")
do
  local PATH_B = line(108, 114, 108, 123)
  DIJ[key(108, 123)] = { 1197, 1142, PATH_B }
  local w = { pills = {
    [10] = { mx = 109, my = 115, owner = "hostile", health = 11, anger = 0.85, anger_tick = 44697 },
  }, bases = {} }
  local info = { player_number = 1, objects = {}, inboat = false, tankx = 108 * 256 + 128,
                 tanky = 114 * 256 + 128, shells = 20, trees = 0, mines = 0, armour = 25 }
  -- In range: (108,115..122) = 8 tiles x 21.333 = 170.67 ticks; 28 shots.
  local d, _, shots = G.tc_path_damage({ tick = 44697 }, w, info, 108, 114, PATH_B)
  check("28 shots, damage 140", shots == 28 and d == 140, d)
  threat.pill_at = function(x, y)
    local dx, dy = x - 109, y - 115
    return (dx * dx + dy * dy <= 81) and 89 or 0
  end
  local state = { tick = 44697, perc = { enemy_tanks = {} } }
  local _, best, _, _, rej = G.find_cover_tile(state, w, info, 108, 114)
  check("pick (108,123) rejected: scan reject lethal_path", best == nil and rej == "lethal_path", rej)
  C.TAKE_COVER_LETHAL_PATH = false
  state = { tick = 44697, perc = { enemy_tanks = {} } }
  _, best = G.find_cover_tile(state, w, info, 108, 114)
  check("knob off: the old pick (108,123)", best and best.mx == 108 and best.my == 123)
  C.TAKE_COVER_LETHAL_PATH = true
end

-- ── 6. case C: pretend carry haul floor ──────────────────────────────────
print("6. case C pretend haul, danger margin 0.66")
do
  local real_scan, real_core = G.find_cover_tile, G.haul_flee_core
  local function terms(mx, my, expo)
    local t = { mx = mx, my = my, cover = 1.75, cover_n = 2, cover_hot = 0,
                expo = expo, enemy = 0, n_enemy = 0, enemy_far = 0, n_enemy_far = 0,
                ally = 0.75, n_ally = 1, closer = false }
    t.safety = C.TAKE_COVER_W_COVER * 1.75 - C.TAKE_COVER_W_EXPO * expo
             + C.TAKE_COVER_W_ALLY * 0.75
    return t
  end
  local HERE = terms(125, 126, 4.4)
  local function run(best_expo, pretend)
    G.find_cover_tile = function()
      local b = terms(125, 123, best_expo)
      b.travel, b.pick = 12, true
      return HERE, b, 12, { b }, nil
    end
    G.haul_flee_core = function()
      return { level = 0.25, carry = pretend and 0 or 1, man = 2, pill_at = 0,
               pretend = pretend or nil, triggered = true, split_shell = "no_blocker",
               shell_src = "pill#11" }
    end
    local st = { tick = 71563, vuln = 87.5, imdanger = 59.1, perc = { enemy_tanks = {} } }
    local info = { player_number = 1, objects = {}, inboat = false,
                   tankx = 125 * 256 + 128, tanky = 126 * 256 + 128, man_status = 2,
                   shells = 24, trees = 0, mines = 1, armour = 30, carried_pills = 0 }
    return G._eval_take_cover(st, { pills = {}, bases = {}, tanks = {} }, info, 125, 126, false, 24)
  end
  check("here 16.3", near(HERE.safety, 14 + 3 - 0.66), HERE.safety)
  local r = run(0, true)
  check("knob on: no haul floor (rejected)", r.cost >= C.TAKE_COVER_REJECT_COST, r.cost)
  check("knob on: trigger not haul", r.goal._tc_trigger ~= "haul", r.goal._tc_trigger)
  C.TAKE_COVER_PRETEND_HAUL_MARGIN = false
  r = run(0, true)
  check("knob off: haul floor 10", r.cost == C.TAKE_COVER_HAUL_FLOOR, r.cost)
  check("knob off: trigger haul", r.goal._tc_trigger == "haul", r.goal._tc_trigger)
  C.TAKE_COVER_PRETEND_HAUL_MARGIN = true
  -- A pick that clears the margin keeps the floor: here expo 60 (danger
  -- margin 0.15 * 60 = 9 >= 8).
  HERE = terms(125, 126, 60)
  r = run(0, true)
  check("margin 9 >= 8: haul floor 10 kept", r.cost == C.TAKE_COVER_HAUL_FLOOR, r.cost)
  -- A real carry (not pretend) keeps the floor at a small margin.
  HERE = terms(125, 126, 4.4)
  r = run(0, false)
  check("real carry: haul floor 10 kept", r.cost == C.TAKE_COVER_HAUL_FLOOR, r.cost)
  G.find_cover_tile, G.haul_flee_core = real_scan, real_core
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
