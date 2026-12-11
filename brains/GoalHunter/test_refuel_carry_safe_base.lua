-- =========================================================================
-- test_refuel_carry_safe_base.lua — standalone unit tests (Dec 11 2026) for
-- C.REFUEL_CARRY_SAFE_BASE and C.REFUEL_CARRY_SAFE_MAX_EXTRA (constants.lua).
--
-- While our tank carries 1+ pills, after today's pick:
--   A. builder out: a padsafe base within BUILDER_POOL_LEASH of his job
--      spot wins, no drive limit; none that close = today's pick.
--   B. builder in: a padsafe base wins if its drive is at most 15 tiles
--      longer than today's pick's drive (drive tiles = path cost / 2).
--   C. no usable base within 15 drive tiles: own (friendly) bases only,
--      padsafe first, then cost.
-- Not carrying / knob off = the old pick. Checked in all three picks:
-- pool 1 (finalize_pools), nearest_resupply_base (fill_pool_cache) and
-- haul_avoid.lua M.flee_pick.
-- Layout: tank (146,121); base #6 at (140,121); base #14 at (152,121); each
-- has a fixed path cost (COST). Hostile pill #1 at (140,126) reaches #6's
-- pad (5 tiles), not #14's (13). Pill #2 at (152,126), when present,
-- reaches #14's pad too. No pill is beside a pad (no padadj reject).
--
-- Run from this directory with the LuaJIT built beside the game:
--   D:/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_refuel_carry_safe_base.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function(_, ...)
    local t = {}
    for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
    LOG[#LOG + 1] = table.concat(t)
  end })

_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.BRAIN_DEBUG_MODE = true  -- the REFUEL_FINALIZE / REFUEL_CARRY lines
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
local TMX, TMY = 146, 121
local B6X, B14X, BY = 140, 152, 121
local COST = { [6] = 100, [14] = 300 }
_G.cpf_dijkstra_lookup_by_kind = function(kind, x, y)
  if x == TMX and y == TMY then return 0 end
  local d6 = math.abs(x - B6X) + math.abs(y - BY)
  local d14 = math.abs(x - B14X) + math.abs(y - BY)
  return (d6 <= d14) and COST[6] or COST[14]
end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.cpf_cost_to = _G.cpf_cost_to or function() return 1e30 end
_G.cpf_set_config = _G.cpf_set_config or function() end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.cpf_dijkstra_trace_path_by_kind = _G.cpf_dijkstra_trace_path_by_kind or function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end  -- grass everywhere
-- The builder-out runs reach the C world sim; no engine here, so every
-- wsim_* global is a no-op.
setmetatable(_G, { __index = function(_, k)
  if k == "wsim_run" then return function() return {} end end
  if type(k) == "string" and k:match("^wsim_") then return function() return nil end end
end })

local C = require("constants")
local G = require("goals")
local HA = require("haul_avoid")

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
local function log_has(pat)
  for i = 1, #LOG do if LOG[i]:find(pat) then return LOG[i] end end
  return nil
end

-- two_pills: pill #2 reaches #14's pad too (no padsafe base at all).
local OWN = { [6] = "friendly", [14] = "friendly" }
local function mkworld(two_pills)
  local pills = {
    [1] = { mx = 140, my = 126, owner = "hostile", health = 15, armour = 15 },
  }
  if two_pills then
    pills[2] = { mx = 152, my = 126, owner = "hostile", health = 15, armour = 15 }
  end
  return { tanks = {}, pills = pills, bases = {
    [6]  = { mx = B6X, my = BY, owner = OWN[6], health = 90,
             armour = 90, shells = 40, last_seen = 50150 },
    [14] = { mx = B14X, my = BY, owner = OWN[14], health = 90,
             armour = 90, shells = 40, last_seen = 50150 },
  } }
end
local JOB = nil   -- builder job spot {x, y}; nil = builder in the tank
local function mkstate(cur)
  local goal = { kind = "none" }
  if cur then
    local x = (cur == 6) and B6X or B14X
    goal = { kind = "refuel_at_base", mx = x, my = BY, target_id = cur }
  end
  return { tick = 50153, cost_cache = {}, armour_target = 40, shell_target = 40,
    goal = goal, _lgm_dispatch = JOB and { x = JOB[1], y = JOB[2], tick = 50100 } or nil,
    perc = { friendly_pills_damaged = 0, attackable_pill_count = 0,
             neutral_base_count = 0, hostile_base_count = 0,
             friendly_base_count = 2, enemy_tanks = {},
             dead_neutral_pill_count = 0, threat_at_tank = 0 } }
end
local function mkinfo(carry)
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
    man_status = JOB and C.LGM_MOVING or C.LGM_INTANK,
    man_x = JOB and (JOB[1] * 256 + 128) or nil, man_y = JOB and (JOB[2] * 256 + 128) or nil,
    trees = 5, shells = 14, mines = 0, armour = 10, player_number = 1,
    carried_pills = carry }
end

local function run_finalize(carry, two_pills, cur)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local state, info, world = mkstate(cur), mkinfo(carry), mkworld(two_pills)
  local ok, err = pcall(G.build_eval_queue, state, world, info)
  if ok then
    for _ = 1, 400 do
      ok, err = pcall(G.step_eval_queue, state, world, info)
      if not ok then break end
    end
  end
  if ok then ok, err = pcall(G.finalize_pools, state, world, info) end
  if not ok then return nil, err end
  return state
end
local function run_eval(carry, two_pills, cur)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local state, info, world = mkstate(cur), mkinfo(carry), mkworld(two_pills)
  local ok, err = pcall(G.fill_pool_cache, state, world, info)
  if not ok then return nil, err end
  return state
end
local function pick(state)
  local pc1 = state and state.pool_cache and state.pool_cache[1]
  return pc1 and pc1.goal and pc1.goal.target_id or nil
end

local function setup(c6, c14, o6, o14, job)
  COST[6], COST[14] = c6, c14
  OWN[6], OWN[14] = o6 or "friendly", o14 or "friendly"
  JOB = job
end

print("knobs")
check("REFUEL_CARRY_SAFE_BASE default true", C.REFUEL_CARRY_SAFE_BASE == true,
      C.REFUEL_CARRY_SAFE_BASE)
check("REFUEL_CARRY_SAFE_MAX_EXTRA 15", C.REFUEL_CARRY_SAFE_MAX_EXTRA == 15,
      C.REFUEL_CARRY_SAFE_MAX_EXTRA)
check("mast preset sets REFUEL_CARRY_SAFE_BASE false",
      C.PRESETS.mast.REFUEL_CARRY_SAFE_BASE == false, C.PRESETS.mast.REFUEL_CARRY_SAFE_BASE)
check("keel preset sets REFUEL_CARRY_SAFE_BASE false",
      C.PRESETS.keel.REFUEL_CARRY_SAFE_BASE == false, C.PRESETS.keel.REFUEL_CARRY_SAFE_BASE)

print("helpers")
check("#6 padhit (pill #1 at 5 tiles)", G.refuel_pad_safe(mkworld(false), B6X, BY) == false)
check("#14 padsafe (pill #1 at 13 tiles)", G.refuel_pad_safe(mkworld(false), B14X, BY) == true)
check("#14 padhit with pill #2", G.refuel_pad_safe(mkworld(true), B14X, BY) == false)
check("rule on: knob on, carry 1", G.refuel_carry_safe_on(mkinfo(1)) == true)
check("rule off: carry 0", G.refuel_carry_safe_on(mkinfo(0)) == false)
check("rule off: carry nil", G.refuel_carry_safe_on(mkinfo(nil)) == false)
check("drive tiles = cost / grass cost 2", G.refuel_drive_tiles(30) == 15, G.refuel_drive_tiles(30))

local KNOB = C.REFUEL_CARRY_SAFE_BASE
for _, path in ipairs({ { "pool1", run_finalize, "^REFUEL_FINALIZE" },
                        { "eval_refuel", run_eval, "^REFUEL_WINNER" } }) do
  local pname, run, line = path[1], path[2], path[3]
  print(pname)
  C.REFUEL_CARRY_SAFE_BASE = KNOB
  local st, err, l

  -- B. Builder in. #6 drive 10 (cost 20), padhit; #14 padsafe.
  setup(20, 48)              -- #14 drive 24 = 14 more
  st, err = run(1, false, nil)
  check(pname .. " B extra 14: runs", st ~= nil, err)
  check(pname .. " B extra 14: padsafe #14", pick(st) == 14, pick(st))
  l = log_has(line)
  check(pname .. " B extra 14: chip", l and l:find("carrysafe{carry=1 extra pick #14 padsafe drive=24.0 over #6 padhit drive=10.0}", 1, true), l)
  setup(20, 52)              -- #14 drive 26 = 16 more
  st = run(1, false, nil)
  check(pname .. " B extra 16: today's #6", pick(st) == 6, pick(st))
  check(pname .. " B extra 16: no carrysafe", not log_has("carrysafe"), log_has("carrysafe"))
  setup(20, 48)
  st = run(2, false, nil)    -- 2 pills: pool_cache drops refuel (other rule); read the line
  l = log_has(line)
  check(pname .. " B carry 2: chip #14", l and l:find("carrysafe{carry=2 extra pick #14", 1, true), l)
  st = run(1, false, 6)
  check(pname .. " B current #6: #14 over the stick", pick(st) == 14, pick(st))

  -- A. Builder out. #14 far by drive (cost 300 = 150 tiles) but near the job.
  setup(20, 300, nil, nil, { 150, 121 })     -- job 2 tiles from #14
  st, err = run(1, false, nil)
  check(pname .. " A near job: runs", st ~= nil, err)
  check(pname .. " A near job: padsafe #14, no drive limit", pick(st) == 14, pick(st))
  l = log_has(line)
  check(pname .. " A near job: chip", l and l:find("carrysafe{carry=1 builder pick #14", 1, true)
        and l:find("job=(150,121)", 1, true), l)
  setup(20, 48, nil, nil, { 130, 121 })      -- job 22 tiles from #14
  st = run(1, false, nil)
  check(pname .. " A far from job: today's #6", pick(st) == 6, pick(st))
  check(pname .. " A far from job: no carrysafe", not log_has("carrysafe"), log_has("carrysafe"))

  -- C. No base within 15 drive tiles (#6 50, #14 150).
  setup(100, 300, "neutral", "friendly")
  st, err = run(1, false, nil)
  check(pname .. " C: runs", st ~= nil, err)
  check(pname .. " C: far own padsafe #14 over neutral #6", pick(st) == 14, pick(st))
  l = log_has(line)
  check(pname .. " C: chip far", l and l:find("carrysafe{carry=1 far pick #14 padsafe", 1, true), l)
  setup(100, 300, "neutral", "friendly")
  st = run(1, true, nil)     -- no padsafe base: own #14 still beats neutral #6
  check(pname .. " C no padsafe: own #14", pick(st) == 14, pick(st))
  setup(100, 300, "friendly", "neutral")
  st = run(1, false, nil)    -- the padsafe base is neutral: not taken
  check(pname .. " C: neutral padsafe #14 not taken, own #6", pick(st) == 6, pick(st))
  check(pname .. " C: neutral, no carrysafe", not log_has("carrysafe"), log_has("carrysafe"))
  setup(20, 300, "friendly", "friendly")
  st = run(1, false, nil)    -- #6 within 15: not C; #14 is 140 more: B says no
  check(pname .. " not C (#6 near), B too far: #6", pick(st) == 6, pick(st))

  -- Old pick: carry 0, no padsafe base, knob off.
  setup(20, 48)
  st, err = run(0, false, nil)
  check(pname .. " carry 0: runs", st ~= nil, err)
  check(pname .. " carry 0: old pick #6", pick(st) == 6, pick(st))
  check(pname .. " carry 0: no carrysafe", not log_has("carrysafe"), log_has("carrysafe"))
  st = run(1, true, nil)
  check(pname .. " no padsafe base: old pick #6", pick(st) == 6, pick(st))
  check(pname .. " no padsafe base: no carrysafe", not log_has("carrysafe"), log_has("carrysafe"))
  C.REFUEL_CARRY_SAFE_BASE = false
  st = run(1, false, nil)
  check(pname .. " knob off: old pick #6", pick(st) == 6, pick(st))
  check(pname .. " knob off: no carrysafe", not log_has("carrysafe"), log_has("carrysafe"))
  setup(100, 300, "neutral", "friendly")
  st = run(1, false, nil)
  check(pname .. " knob off, C layout: old pick #6", pick(st) == 6, pick(st))
  C.REFUEL_CARRY_SAFE_BASE = KNOB
end

-- haul_avoid.lua M.flee_pick (the base given: nearest_resupply_base's #6).
print("flee_pick")
local function flee(carry, two_pills, t14)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  local world = mkworld(two_pills)
  local cands = { { id = 6, score = 40, travel = 20 }, { id = 14, score = 2 * t14, travel = t14 } }
  local ok, b, id = pcall(HA.flee_pick, mkstate(nil), world, mkinfo(carry), TMX, TMY, false,
                          world.bases[6], 6, 40, cands, nil, nil)
  if not ok then return nil, b end
  return id
end
setup(20, 48)
C.REFUEL_CARRY_SAFE_BASE = false
local old48, ferr = flee(1, false, 48)
local old52 = flee(1, false, 52)
check("flee knob off: runs", old48 ~= nil, ferr)
C.REFUEL_CARRY_SAFE_BASE = KNOB
check("flee B extra 14: #14", flee(1, false, 48) == 14, flee(1, false, 48))
check("flee B extra 16: old pick", flee(1, false, 52) == old52, flee(1, false, 52))
check("flee carry 0: old pick", flee(0, false, 48) == old48, flee(0, false, 48))
check("flee no padsafe base: old pick", flee(1, true, 48) == (function()
  C.REFUEL_CARRY_SAFE_BASE = false; local r = flee(1, true, 48); C.REFUEL_CARRY_SAFE_BASE = KNOB; return r end)())

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
