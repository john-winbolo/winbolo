-- =========================================================================
-- test_refuel_carry_safe_base.lua — standalone unit tests (Dec 11 2026) for
-- C.REFUEL_CARRY_SAFE_BASE and C.REFUEL_CARRY_SAFE_MAX_EXTRA (constants.lua).
--
-- While our tank carries 1+ pills, after today's pick:
--   A. builder out: a padsafe base within BUILDER_POOL_LEASH of his job
--      spot wins, no distance limit; none that close = today's pick.
--   B. builder in: a padsafe base wins if it is within 15 straight-line
--      tiles (U.edist) of the tank and has a path; the cheapest one wins.
--   C. no usable base within 15 straight-line tiles: own bases only,
--      padsafe first, then cost.
-- Not carrying / knob off = the old pick. Checked in all three picks:
-- pool 1 (finalize_pools), nearest_resupply_base (fill_pool_cache) and
-- haul_avoid.lua M.flee_pick.
-- Layout: tank (146,121); base #6 at (B6X,121); base #14 at (B14X,121);
-- each has a fixed path cost (COST; 1e30 = no path). Hostile pill #1 at
-- (B6X,126) reaches #6's pad (5 tiles). Pill #2 at (B14X,126), when
-- present, reaches #14's pad too. No pill is beside a pad.
--
-- Run from this directory with the LuaJIT built beside the game:
--   D:/Development/winbolo-combined/build/_deps/luajit_src-src/src/luajit.exe test_refuel_carry_safe_base.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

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
    [1] = { mx = B6X, my = 126, owner = "hostile", health = 15, armour = 15 },
  }
  if two_pills then
    pills[2] = { mx = B14X, my = 126, owner = "hostile", health = 15, armour = 15 }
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

-- x6, x14: base columns (the tank is at x 146, so |x - 146| = straight-line
-- distance); c6, c14: path costs; o6, o14: owners; job: builder job spot.
local function setup(x6, x14, c6, c14, o6, o14, job)
  B6X, B14X = x6, x14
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

local KNOB = C.REFUEL_CARRY_SAFE_BASE
for _, path in ipairs({ { "pool1", run_finalize, "^REFUEL_FINALIZE" },
                        { "eval_refuel", run_eval, "^REFUEL_WINNER" } }) do
  local pname, run, line = path[1], path[2], path[3]
  print(pname)
  C.REFUEL_CARRY_SAFE_BASE = KNOB
  local st, err, l

  -- B. Builder in. #6 at 6 tiles, padhit, cheap; #14 padsafe.
  setup(140, 160, 20, 48)    -- #14 at 14 tiles
  st, err = run(1, false, nil)
  check(pname .. " B 14 tiles: runs", st ~= nil, err)
  check(pname .. " B 14 tiles: padsafe #14", pick(st) == 14, pick(st))
  l = log_has(line)
  if HAS_PRINT2 then
    check(pname .. " B 14 tiles: chip", l and l:find("carrysafe{carry=1 near pick #14 padsafe dist=14.0 over #6 padhit dist=6.0}", 1, true), l)
  end
  setup(140, 162, 20, 48)    -- #14 at 16 tiles
  st = run(1, false, nil)
  check(pname .. " B 16 tiles: today's #6", pick(st) == 6, pick(st))
  check(pname .. " B 16 tiles: no carrysafe", not log_has("carrysafe"), log_has("carrysafe"))
  setup(140, 160, 20, 600)   -- 14 tiles, long path (cost 600): still counts
  st = run(1, false, nil)
  check(pname .. " B 14 tiles, long path: padsafe #14", pick(st) == 14, pick(st))
  setup(140, 160, 20, 1e30)  -- 14 tiles, no path: not taken
  st = run(1, false, nil)
  check(pname .. " B 14 tiles, no path: today's #6", pick(st) == 6, pick(st))
  setup(140, 160, 20, 48)
  st = run(2, false, nil)    -- 2 pills: pool_cache drops refuel (other rule); read the line
  l = log_has(line)
  if HAS_PRINT2 then
    check(pname .. " B carry 2: chip #14", l and l:find("carrysafe{carry=2 near pick #14", 1, true), l)
  end
  st = run(1, false, 6)
  check(pname .. " B current #6: #14 over the stick", pick(st) == 14, pick(st))

  -- A. Builder out. #14 at 30 tiles, near the job: no distance limit.
  setup(140, 176, 20, 300, nil, nil, { 174, 121 })   -- job 2 tiles from #14
  st, err = run(1, false, nil)
  check(pname .. " A near job: runs", st ~= nil, err)
  check(pname .. " A near job: padsafe #14 at 30 tiles", pick(st) == 14, pick(st))
  l = log_has(line)
  if HAS_PRINT2 then
    check(pname .. " A near job: chip", l and l:find("carrysafe{carry=1 builder pick #14", 1, true)
          and l:find("job=(174,121)", 1, true), l)
  end
  setup(140, 160, 20, 48, nil, nil, { 130, 121 })    -- job 30 tiles from #14
  st = run(1, false, nil)
  check(pname .. " A far from job: today's #6 (B would take #14)", pick(st) == 6, pick(st))
  check(pname .. " A far from job: no carrysafe", not log_has("carrysafe"), log_has("carrysafe"))

  -- C. No base within 15 straight-line tiles (#6 at 20, #14 at 30).
  setup(126, 176, 40, 60, "neutral", "friendly")
  st, err = run(1, false, nil)
  check(pname .. " C: runs", st ~= nil, err)
  check(pname .. " C: far own padsafe #14 over neutral #6", pick(st) == 14, pick(st))
  l = log_has(line)
  if HAS_PRINT2 then
    check(pname .. " C: chip far", l and l:find("carrysafe{carry=1 far pick #14 padsafe dist=30.0", 1, true), l)
  end
  st = run(1, true, nil)     -- no padsafe base: own #14 still beats neutral #6
  check(pname .. " C no padsafe: own #14", pick(st) == 14, pick(st))
  setup(126, 176, 40, 60, "friendly", "neutral")
  st = run(1, false, nil)    -- the padsafe base is neutral: not taken
  check(pname .. " C: neutral padsafe #14 not taken, own #6", pick(st) == 6, pick(st))
  check(pname .. " C: neutral, no carrysafe", not log_has("carrysafe"), log_has("carrysafe"))
  setup(140, 176, 20, 60)    -- #6 within 15: not C; #14 at 30: B says no
  st = run(1, false, nil)
  check(pname .. " not C (#6 near), B too far: #6", pick(st) == 6, pick(st))
  -- Straight line, not path: neutral #6 at 6 tiles with a long path (cost
  -- 100) is "near", so C does not run and own #14 (30 tiles) is not taken.
  setup(140, 176, 100, 200, "neutral", "friendly")
  st = run(1, false, nil)
  check(pname .. " C uses straight line: near #6 (long path) keeps today's pick", pick(st) == 6, pick(st))
  check(pname .. " C uses straight line: no carrysafe", not log_has("carrysafe"), log_has("carrysafe"))

  -- Old pick: carry 0, no padsafe base, knob off.
  setup(140, 160, 20, 48)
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
  setup(126, 176, 40, 60, "neutral", "friendly")
  st = run(1, false, nil)
  check(pname .. " knob off, C layout: old pick #6", pick(st) == 6, pick(st))
  C.REFUEL_CARRY_SAFE_BASE = KNOB
end

-- haul_avoid.lua M.flee_pick (the base given: nearest_resupply_base's #6).
print("flee_pick")
local function flee(carry, two_pills, x14)
  for i = #LOG, 1, -1 do LOG[i] = nil end
  setup(140, x14, 20, 48)
  local world = mkworld(two_pills)
  local cands = { { id = 6, score = 40, travel = 20 }, { id = 14, score = 96, travel = 48 } }
  local ok, b, id = pcall(HA.flee_pick, mkstate(nil), world, mkinfo(carry), TMX, TMY, false,
                          world.bases[6], 6, 40, cands, nil, nil)
  if not ok then return nil, b end
  return id
end
local function flee_off(carry, two_pills, x14)
  C.REFUEL_CARRY_SAFE_BASE = false
  local r = flee(carry, two_pills, x14)
  C.REFUEL_CARRY_SAFE_BASE = KNOB
  return r
end
local old160, ferr = flee_off(1, false, 160)
check("flee knob off: runs", old160 ~= nil, ferr)
check("flee B 14 tiles: #14", flee(1, false, 160) == 14, flee(1, false, 160))
check("flee B 16 tiles: old pick", flee(1, false, 162) == flee_off(1, false, 162), flee(1, false, 162))
check("flee carry 0: old pick", flee(0, false, 160) == old160, flee(0, false, 160))
check("flee no padsafe base: old pick", flee(1, true, 160) == flee_off(1, true, 160), flee(1, true, 160))

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
