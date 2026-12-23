-- =========================================================================
-- test_place_ally_pending.lua: standalone unit tests (2026-12-05) for
-- C.PLACE_ALLY_PENDING_AS_PILL and C.PLACE_YIELD_TO_CLOSER_ALLY
-- (place_pending.lua; shakedown 20261205_184430 oil).
--   * an ally's pending strategic pill at (126,114) counts as a live pill:
--     the tile next to it, (126,113), loses its sc2 / sc13 credit, and the
--     scan picks a spot away from it; knob off = the old pick;
--   * a pending front pill makes the front count +1 (PP.counts), so the
--     sc11 front deficit drops;
--   * a real pill on the claimed tile is counted once, not twice;
--   * a dead builder ("D") claim, and a goal claim from a higher player
--     number, do not count; a goal claim from a lower number does;
--   * the panic build is the same with the knob on and off;
--   * term 19: in the t=3800 layout bot0's pick moves off (126,114) to a
--     tile it is closer to than bot1; knob off = the old pick;
--   * rule 2: our own place goal near an ally's goal claim, and our tank is
--     closer: the ally claim is not counted (PLACE_CLAIM_KEEP).
-- No engine: influence is a stub, terrain is road.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_place_ally_pending.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
package.loaded["print2"] = setmetatable({ set_tick = function() end },
  { __call = function(_, s) LOG[#LOG + 1] = tostring(s) end })

local C      = require("constants")
C.PP_UTIL_PER_PILLS = 0   -- 2026-12-10: this file needs no utility reserve (ceil(total / 8): test_pp_util_per_pills.lua)
local U      = require("util")
local cpf    = require("cpathfinder")
local threat = require("threat")
local PP     = require("pill_portfolio")
local danger = require("danger")
local squad  = require("squad")
local AS     = require("ally_state")
local G      = require("goals")
local PPD    = require("place_pending")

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

-- ── Engine stand-ins ─────────────────────────────────────────────────────
-- Influence: x < 100 is enemy ground, x >= 100 is ours.
cpf.influence_at   = function(x, y) return (x < 100) and -10 or 10 end
cpf.smart_cost_dij_only = function() return 10 end
-- Placeable: no pill and no base on the tile (as U.is_placeable reads it).
U.is_placeable     = function(x, y, world)
  local k = y * C.MAP_W + x
  if world.base_at and world.base_at[k] then return false end
  local l = world.pill_at and world.pill_at[k]
  return not (l and #l > 0)
end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
U.ttype_peek       = function() return 4 end
threat.at          = function() return 0 end
threat.coverage_at = function() return 0 end
threat.pill_at     = function() return 0 end
local panic = false
danger.should_panic_build = function() return panic, panic and 3 or 0, "test" end
squad.blitz_shot_lines = function() return nil end
_G.cpf_dijkstra_lookup_by_kind = function() return 20 end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.KIND_NORMAL = 0
_G.cpf_lgm_travel_ticks_map = function() return nil end

C.BLITZ_NO_BUILD_ACTIVE    = false
C.PLACE_PILL_MAN_PATH_SAFE = false
C.PLACE_PILL_BEHIND_ONLY   = false
C.STRATEGIC_PLACE_MIN_SCORE       = -1e9
C.STRATEGIC_PLACE_MIN_SCORE_FLOOR = -1e9
C.FOCUS_SPIKE_ENABLED   = false
C.FRONT_NEAR_RADIUS_PLACE = 0
C.PLACE_FRONT_NEED_TARGET = false
C.PLACE_FRONT_FALLBACK    = false

local NOW = 1000
local function pill(mx, my, owner)
  return { mx = mx, my = my, owner = owner, health = 15, in_tank = false }
end
-- A world with one friendly base at (126,117) and the given pills.
local function world_with(pills)
  local W = { pills = {}, pill_at = {}, bases = {}, base_at = {}, tick = NOW }
  local b = { mx = 126, my = 117, owner = "friendly", armour = 90 }
  W.bases[1] = b
  W.base_at[117 * C.MAP_W + 126] = b
  for id, p in pairs(pills or {}) do
    W.pills[id] = p
    local k = p.my * C.MAP_W + p.mx
    W.pill_at[k] = W.pill_at[k] or {}
    table.insert(W.pill_at[k], { id = id, pill = p })
  end
  -- The pill in our tank (utility 1 > reserve 0, so PLACE_HOLD_UTIL lets
  -- the carried pill go).
  W.pills[99] = { mx = 0, my = 0, owner = "friendly", health = 15, in_tank = true }
  return W
end
local function info_at(mx, my, pn, carried, objs)
  return { tankx = mx * 256 + 128, tanky = my * 256 + 128,
           carried_pills = carried or 1, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 40, mines = 0, player_number = pn,
           objects = objs or {} }
end
local function tank_obj(pn, mx, my)
  return { type = 0, idnum = pn, x = mx * 256 + 128, y = my * 256 + 128, info = 0 }
end
local function fresh_state() return { tick = NOW, perc = { enemy_tanks = {} } } end
local function reset_allies()
  AS.init()
end
local function log_has(pat)
  for _, l in ipairs(LOG) do if l:find(pat, 1, true) then return l end end
  return nil
end

local eval_pps
do
  local i = 1
  while true do
    local n, v = debug.getupvalue(G.score_place_tile, i)
    if not n then break end
    if n == "eval_place_pill_strategic" then eval_pps = v end
    i = i + 1
  end
end
check("eval_place_pill_strategic reachable", eval_pps ~= nil)

local function run(W, info, knob, yield, st)
  C.PLACE_ALLY_PENDING_AS_PILL = knob
  C.PLACE_YIELD_TO_CLOSER_ALLY = yield or false
  for k in pairs(LOG) do LOG[k] = nil end
  local s = st or fresh_state()
  local tmx, tmy = math.floor(info.tankx / 256), math.floor(info.tanky / 256)
  local ok, res = pcall(eval_pps, s, W, info, tmx, tmy, false, 40, nil)
  C.PLACE_ALLY_PENDING_AS_PILL = true
  C.PLACE_YIELD_TO_CLOSER_ALLY = true
  if not ok then print("    error: " .. tostring(res)) end
  return ok and res or nil, s
end
local function pick(res)
  return res and res.goal and res.goal.mx and string.format("(%d,%d)", res.goal.mx, res.goal.my) or "none"
end
local function mdist(res, x, y)
  if not res or not res.goal or not res.goal.mx then return nil end
  return math.abs(res.goal.mx - x) + math.abs(res.goal.my - y)
end
-- Heatmap score of one tile (the eval terms, mirrored).
local function heat(W, info, st, x, y)
  local s = G.get_strategic_place_heatmap(st, W, info)
  if not s then return nil end
  for line in s:gmatch("[^\n]+") do
    local cx, cy, sc = line:match("^(%d+)\t(%d+)\t([%-%d%.]+)$")
    if tonumber(cx) == x and tonumber(cy) == y then return tonumber(sc) end
  end
  return nil
end

-- ── 0. defaults and presets ──────────────────────────────────────────────
print("constants")
check("default PLACE_ALLY_PENDING_AS_PILL = true", C.PLACE_ALLY_PENDING_AS_PILL == true)
check("default PLACE_YIELD_TO_CLOSER_ALLY = true", C.PLACE_YIELD_TO_CLOSER_ALLY == true)
check("PLACE_ALLY_CLOSER_PENALTY = 200", C.PLACE_ALLY_CLOSER_PENALTY == 200)
check("KEEL: both off", C.PRESETS.keel.PLACE_ALLY_PENDING_AS_PILL == false
      and C.PRESETS.keel.PLACE_YIELD_TO_CLOSER_ALLY == false)
check("MAST: both off", C.PRESETS.mast.PLACE_ALLY_PENDING_AS_PILL == false
      and C.PRESETS.mast.PLACE_YIELD_TO_CLOSER_ALLY == false)

PP.set_targets(1, 0, 0, 0, "test")   -- every pill is wanted as back

-- ── 1. claims ────────────────────────────────────────────────────────────
print("place_pending.claims")
do
  reset_allies()
  AS.set_info(0, NOW, { lgmd = "7E720000P", goal = "place_pill_strategic" })
  local W = world_with()
  local l = PPD.claims(W, info_at(130, 110, 1), NOW)
  check("lgm P claim from p0", #l == 1 and l[1].mx == 126 and l[1].my == 114 and l[1].src == "lgm",
        #l)
  AS.set_info(0, NOW, { lgmd = "7E720000PD" })
  check("dead builder (D) claim ignored", #PPD.claims(W, info_at(130, 110, 1), NOW) == 0)
  AS.set_info(0, NOW, { lgmd = "-", goal = "place_pill_strategic", mx = "126", my = "114" })
  check("goal claim from lower pn counts", #PPD.claims(W, info_at(130, 110, 1), NOW) == 1)
  reset_allies()
  AS.set_info(2, NOW, { lgmd = "-", goal = "place_pill_strategic", mx = "126", my = "114" })
  check("goal claim from higher pn ignored", #PPD.claims(W, info_at(130, 110, 1), NOW) == 0)
  reset_allies()
  AS.set_info(0, NOW - 5000, { lgmd = "7E720000P" })
  check("stale claim ignored", #PPD.claims(W, info_at(130, 110, 1), NOW) == 0)
  reset_allies()
  AS.set_info(0, NOW, { lgmd = "7E720000P" })
  local WR = world_with({ [5] = pill(126, 114, "friendly") })
  check("real pill on the tile: claim dropped", #PPD.claims(WR, info_at(130, 110, 1), NOW) == 0)
  local st = fresh_state()
  st.tank_dead_at = {}
  PPD.inject(st, WR, info_at(130, 110, 1))
  local n = 0
  for _, p in pairs(WR.pills) do if not p.in_tank then n = n + 1 end end
  check("real pill: one pill counted, not two", n == 1, n)
  PPD.clear(WR)
end

-- ── 2. the scan: (126,113) loses its credit, the pick moves ──────────────
print("eval scan, ally pending at (126,114)")
if eval_pps then
  reset_allies()
  AS.set_info(0, NOW, { lgmd = "7E720000P", goal = "place_pill_strategic" })
  local inf = info_at(127, 112, 1, 1)
  local W = world_with()
  local r_off = run(W, inf, false)
  local r_on  = run(W, inf, true)
  if not r_on then for _, l in ipairs(LOG) do print("    | " .. l) end end
  print("    knob off pick " .. pick(r_off) .. ", knob on pick " .. pick(r_on))
  check("knob off: the old pick is next to (126,114)", (mdist(r_off, 126, 114) or 99) <= 2, pick(r_off))
  check("knob on: the pick moves away from (126,114)", (mdist(r_on, 126, 114) or 0) > (mdist(r_off, 126, 114) or 0),
        pick(r_on))
  if HAS_PRINT2 then
    check("knob on: PLACE_ALLY_PENDING logged", log_has("PLACE_ALLY_PENDING t=1000 (126,114)p0:lgm") ~= nil,
          LOG[1])
  end
  check("after the scan: no virtual pill left", W.pills[-(114 * 256 + 126) - 1] == nil and W._ppv == nil)
  -- (126,113) score: the base is guarded (sc13) and has a pill near (sc2).
  C.PLACE_ALLY_PENDING_AS_PILL = false
  local h_off = heat(W, inf, fresh_state(), 126, 113)
  C.PLACE_ALLY_PENDING_AS_PILL = true
  local h_on = heat(W, inf, fresh_state(), 126, 113)
  print(string.format("    heatmap (126,113): off %.1f on %s", h_off or -1, tostring(h_on)))
  check("heatmap (126,113) loses at least the guardian bonus",
        h_off and h_on and (h_off - h_on) >= C.STRATEGIC_PLACE_GUARDIAN_BONUS,
        h_off and h_on and (h_off - h_on))
  check("heatmap: no virtual pill left", W.pills[-(114 * 256 + 126) - 1] == nil and W._ppv == nil)

  -- ── 3. portfolio: pending front pill, front +1 ─────────────────────────
  print("portfolio")
  local saved = cpf.influence_at
  cpf.influence_at = function(x, y) return (x < 126) and -10 or 10 end  -- (126,114) is front
  local WF = world_with()
  local st = fresh_state()
  local before = PP.counts(WF, NOW)
  PPD.inject(st, WF, info_at(130, 110, 1))
  local after = PP.counts(WF, NOW)
  local cat = st._place_pend and st._place_pend.list[1].cat
  check("pending pill classed front", cat == "front", cat)
  check("front count +1", after.front == before.front + 1, after.front)
  local tg = PP.targets(after.back + after.front + after.aggro)
  local tg0 = PP.targets(before.back + before.front + before.aggro + 1)
  check("sc11 front deficit drops by 1",
        (tg.front - after.front) == (tg0.front - before.front) - 1,
        string.format("%d vs %d", tg.front - after.front, tg0.front - before.front))
  check("pill_table list = the scan's list", PPD.last(st, 50) == st._place_pend.list)
  PPD.clear(WF)
  cpf.influence_at = saved

  -- ── 4. panic build: same with the knob on and off ──────────────────────
  print("panic build")
  panic = true
  local p_off = run(W, inf, false)
  local p_on  = run(W, inf, true)
  panic = false
  print("    panic pick off " .. pick(p_off) .. " on " .. pick(p_on))
  check("panic: same pick with the knob on and off", pick(p_off) == pick(p_on),
        pick(p_off) .. " vs " .. pick(p_on))
  check("panic: no PLACE_ALLY_PENDING", log_has("PLACE_ALLY_PENDING") == nil)
end

-- ── 5. term 19: the t=3800 layout ────────────────────────────────────────
-- bot0 (us) at (138,124) carrying 1; bot1 at (137,109) carrying 2, in view.
print("closer ally (t=3800 layout)")
if eval_pps then
  reset_allies()
  AS.set_info(1, NOW, { carry = "4,9", goal = "refuel_at_base", lgmd = "-" })
  local W = world_with()
  -- The base the pick guards is at (126,112): bot1 is 11+3 = 14 from it,
  -- bot0 12+12 = 24 (in the game, (126,114): bot1 16, bot0 22).
  local b = W.bases[1]
  W.base_at[b.my * C.MAP_W + b.mx] = nil
  b.mx, b.my = 126, 112
  W.base_at[b.my * C.MAP_W + b.mx] = b
  local objs = { tank_obj(0, 138, 124), tank_obj(1, 137, 109) }
  local inf = info_at(138, 124, 0, 1, objs)
  local st0 = fresh_state()
  st0.tank_dead_at = {}
  local cal = PPD.closer_allies(st0, inf, NOW)
  check("closer_allies: p1 with carry 2", cal and #cal == 1 and cal[1].pn == 1 and cal[1].carry == 2,
        cal and #cal)
  local r_off = run(W, inf, false, false)
  local r_on  = run(W, inf, false, true)
  print("    knob off pick " .. pick(r_off) .. ", knob on pick " .. pick(r_on))
  local function ours(res)
    if not res or not res.goal or not res.goal.mx then return nil end
    local x, y = res.goal.mx, res.goal.my
    return (math.abs(x - 138) + math.abs(y - 124)) <= (math.abs(x - 137) + math.abs(y - 109))
  end
  check("knob off: old pick is on bot1's side", ours(r_off) == false, pick(r_off))
  check("knob on: pick is a tile bot0 is closer to, or no row", r_on == nil or ours(r_on) == true, pick(r_on))
  -- Dead ally tank: no penalty.
  st0.tank_dead_at = { [1] = NOW + 1 }
  check("dead ally tank: not counted", PPD.closer_allies(st0, inf, NOW) == nil)
  -- Ally out of view: not counted.
  check("ally not in view: not counted", PPD.closer_allies(fresh_state(), info_at(138, 124, 0, 1, {}), NOW) == nil)
  -- No pill in the ally tank: not counted.
  AS.set_info(1, NOW, { carry = "", goal = "refuel_at_base" })
  check("ally carries no pill: not counted", PPD.closer_allies(fresh_state(), inf, NOW) == nil)
end

-- ── 6. rule 2: both claim the same area, the closer one keeps ────────────
print("claim keep (rule 2)")
do
  reset_allies()
  AS.set_info(0, NOW, { lgmd = "-", goal = "place_pill_strategic", mx = "126", my = "114", carry = "3" })
  local W = world_with()
  local st = fresh_state()
  st.goal = { kind = "place_pill_strategic", mx = 126, my = 113 }
  -- We (p1) are at (127,111), the ally p0 at (138,124).
  local inf = info_at(127, 111, 1, 1, { tank_obj(0, 138, 124), tank_obj(1, 127, 111) })
  for k in pairs(LOG) do LOG[k] = nil end
  check("we are closer: ally claim not counted", #PPD.claims(W, inf, NOW, st) == 0)
  if HAS_PRINT2 then
    check("PLACE_CLAIM_KEEP logged", log_has("PLACE_CLAIM_KEEP") ~= nil)
  end
  local inf2 = info_at(140, 126, 1, 1, { tank_obj(0, 127, 111), tank_obj(1, 140, 126) })
  check("ally is closer: its claim counts", #PPD.claims(W, inf2, NOW, st) == 1)
  C.PLACE_YIELD_TO_CLOSER_ALLY = false
  check("knob off: claim counts", #PPD.claims(W, inf, NOW, st) == 1)
  C.PLACE_YIELD_TO_CLOSER_ALLY = true
end

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
