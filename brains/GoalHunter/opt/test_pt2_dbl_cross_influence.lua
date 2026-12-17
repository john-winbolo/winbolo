-- =========================================================================
-- test_pt2_dbl_cross_influence.lua -- standalone unit tests (2026-12-05)
-- for PT2_DBL_NO_CROSS_INFLUENCE (pt2_dbl.lua cross_bar / cross_inp /
-- get / no_blitz).
--
-- The layout of Andrew's bug (Oil Rig Corners shakedown, bot1): pill #0
-- (124,113) on the enemy side, pill #2 (128,113) on our side, no pill of
-- ours near. Influence here: x < 126 is enemy ground (-60), else ours (+40).
--
--   * #0 alone is barred; #2 is not.
--   * build_inp (cross_inp): target #0 -> chains off; target #2 -> #0 in
--     chain_skip. The v2 stub plans a chain only when the inputs allow it.
--   * a friendly pill within PILL_FIRE_RANGE of #0 -> allowed; one just
--     out of range, dead, or carried -> still barred; allied counts.
--   * both pills on our side -> allowed.
--   * get: no shadow run for a barred target; a cached chain entry with a
--     barred pill is dropped; no_blitz gives no "shadow" sign for it.
--   * PT2_DBL_SKIP: one line per change.
--   * knob off: the old behaviour (no change to the inputs, chain priced).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_pt2_dbl_cross_influence.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local C = require("constants")
local DEFAULT = C.PT2_DBL_NO_CROSS_INFLUENCE
local DEFAULT_STAND = C.PT2_DBL_CROSS_AT_STANDOFF
-- sections 1-5: the Dec 5 rule (the test pills are neutral; section 6 has
-- PT2_DBL_CROSS_AT_STANDOFF on)
C.PT2_DBL_CROSS_AT_STANDOFF = false
C.PT2_SLICE_BY_TIME = false
C.PT2_DBL_PUMP_AT_END = false
C.PT2_EVALUATOR = "old"
C.PT2_DBL_SPLIT = false
C.PT2_DOUBLE_TAKE_DISCOUNT = true
C.PILLTAKE_V2_EVALUATOR = true
C.PT2_CHAINS = true
C.PT2_CHAIN_CLAIM = false
C.BLITZ_NO_DOUBLE_TAKE = true

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

-- ── Stubs ─────────────────────────────────────────────────────────────────
local LINES = {}
_G.BRAIN_DEBUG_MODE = true
package.loaded["print2"] = function(s) LINES[#LINES + 1] = s end
local FRONT_X = 126
package.loaded["cpathfinder"] = {
  influence_at = function(x, y) return (x < FRONT_X) and -60 or 40 end,
}
package.loaded["squad"] = { blitz_only = function() return false end }

local D   -- pt2_dbl, after the stubs
local runs = 0
local last_inp = nil
-- build_inp as pt2_attack builds it: the pills, ids, chains from the knob,
-- then the cross rule (the same call pt2_attack.build_inp_body makes)
package.loaded["pt2_attack"] = {
  build_inp = function(state, goal, info, world, pill, no_builder, npb, radius, now)
    local ids, pills = {}, {}
    for id, p in pairs(world.pills) do ids[p] = id; pills[#pills + 1] = p end
    local inp = { ids = ids, A = pill, pills = pills, chains = C.PT2_CHAINS }
    if C.PT2_DBL_NO_CROSS_INFLUENCE then D.cross_inp(state, world, inp, now) end
    last_inp = inp
    return inp
  end,
}
-- v2 stub: a safe chain A + the first other live enemy pill in the list,
-- only when the inputs allow it (chains on, partner not in chain_skip)
package.loaded["pilltake_v2_old"] = {
  evaluate_group = function(inp)
    runs = runs + 1
    if not inp.chains then return { best = { safe = true, chain_mode = false, kills = 1, chain = { inp.A }, plan = {} } } end
    for _, p in ipairs(inp.pills) do
      if p ~= inp.A and (p.owner == "hostile" or p.owner == "neutral") and (p.health or 0) > 0
         and not (inp.chain_skip and inp.chain_skip[p]) then
        return { best = { safe = true, chain_mode = true, kills = 2, have = 10, need = 10,
                          chain = { inp.A, p }, plan = { { kind = "wall" } } } }
      end
    end
    return { best = { safe = true, chain_mode = false, kills = 1, chain = { inp.A }, plan = {} } }
  end,
}
_G.brain = nil

D = require("pt2_dbl")

local function pill(mx, my, owner, hp) return { mx = mx, my = my, owner = owner or "neutral", health = hp or 15 } end
local info = { carried_pills = 0, trees = 10, man_status = 0, armour = 40 }

-- ── 1. the bug layout: #0 enemy side, #2 our side, no pill of ours ───────
print("bug layout")
C.PT2_DBL_NO_CROSS_INFLUENCE = true
local P0, P2 = pill(124, 113), pill(128, 113)
local world = { pills = { [0] = P0, [2] = P2 } }
local b0, inf0, sup0 = D.cross_bar(world, P0)
check("#0 barred", b0 == true, b0)
check("#0 inf -60, support 0", inf0 == -60 and sup0 == 0, tostring(inf0) .. "/" .. tostring(sup0))
check("#2 not barred", D.cross_bar(world, P2) == false)

local state = { tick = 0 }
local inp = package.loaded["pt2_attack"].build_inp(state, {}, info, world, P0, false, 0, 0, 100)
check("target #0: chains off", inp.chains == false, inp.chains)
inp = package.loaded["pt2_attack"].build_inp(state, {}, info, world, P2, false, 0, 0, 100)
check("target #2: chains on", inp.chains == true, inp.chains)
check("target #2: #0 in chain_skip", inp.chain_skip and inp.chain_skip[P0] == true)
check("target #2: #2 not in chain_skip", not (inp.chain_skip and inp.chain_skip[P2]))

-- get: no run for #0; #2 runs without #0 (single take: no chain, no row)
runs = 0
check("get #0: nil", D.get(state, world, info, 0, P0, 100) == nil)
check("get #0: no shadow run", runs == 0, runs)
local blk = D.cross_block(state, 0)
check("get #0: row block names #0", blk and blk.pid == 0 and blk.why == "cross_influence")
local e2 = D.get(state, world, info, 2, P2, 101)
check("get #2: ran once", runs == 1, runs)
check("get #2: no chain", e2 and #e2.ids == 1, e2 and table.concat(e2.ids, "-"))
check("get #2: does not qualify", e2 and D.qualifies(e2) == false)
local blk2 = D.cross_block(state, 2)
check("get #2: row block names partner #0", blk2 and blk2.pid == 0)

-- a cached chain entry 2-0 (made before the front moved) is dropped
state._pt2_dbl.by_id[2] = { tick = 101, carried = 0, trees = 10, ids = { 2, 0 }, hp = { 15, 15 },
  owner = { "neutral", "neutral" }, pos = { { 128, 113 }, { 124, 113 } },
  safe = true, kills = 2, have = 10, need = 10, pills = 0, walls = 1, trees_need = 2 }
local g = { kind = "attack_pill", target_id = 2 }
check("no_blitz: no shadow sign for a barred chain", D.no_blitz(state, g, world, info, 102) == nil)
runs = 0
local e3 = D.get(state, world, info, 2, P2, 102)
check("cached 2-0 dropped, run again without #0", runs == 1 and e3 and #e3.ids == 1, e3 and table.concat(e3.ids, "-"))

-- PT2_DBL_SKIP: one line per change
print("log")
for i = #LINES, 1, -1 do LINES[i] = nil end
local s2 = { tick = 0 }
package.loaded["pt2_attack"].build_inp(s2, {}, info, world, P0, false, 0, 0, 200)
package.loaded["pt2_attack"].build_inp(s2, {}, info, world, P0, false, 0, 0, 201)
if HAS_PRINT2 then
  check("one SKIP line for two builds", #LINES == 1, #LINES)
  check("SKIP line text", LINES[1] and LINES[1]:find("PT2_DBL_SKIP t=200 pill#0 chain=0-2 why=cross_influence enemy_side=#0 inf=-60.0 support=0", 1, true) ~= nil, LINES[1])
end
world.pills[5] = pill(126, 113, "friendly")    -- support: answer changes, no line
package.loaded["pt2_attack"].build_inp(s2, {}, info, world, P0, false, 0, 0, 202)
if HAS_PRINT2 then
  check("support: no line", #LINES == 1, #LINES)
end
world.pills[5] = nil
package.loaded["pt2_attack"].build_inp(s2, {}, info, world, P0, false, 0, 0, 203)
if HAS_PRINT2 then
  check("barred again: a new line", #LINES == 2, #LINES)
end

-- ── 2. a pill of ours within fire range of #0 → allowed ─────────────────
print("support")
local function allowed_with(F)
  local w = { pills = { [0] = P0, [2] = P2, [7] = F } }
  local st = { tick = 0 }
  local i0 = package.loaded["pt2_attack"].build_inp(st, {}, info, w, P0, false, 0, 0, 300)
  local i2 = package.loaded["pt2_attack"].build_inp(st, {}, info, w, P2, false, 0, 0, 300)
  return i0.chains == true and not (i2.chain_skip and i2.chain_skip[P0]), w, st
end
local R = C.PILL_FIRE_RANGE
check("friendly at fire range (exact) supports", allowed_with(pill(124 - R, 113, "friendly")))
check("friendly diagonal inside range supports", allowed_with(pill(124 - 5, 113 + 6, "friendly")))   -- 25+36 <= 64
check("allied supports", allowed_with(pill(120, 113, "allied")))
check("friendly just out of range: barred", not allowed_with(pill(124 - R - 1, 113, "friendly")))
check("friendly diagonal out of range: barred", not allowed_with(pill(124 - 6, 113 + 6, "friendly")))  -- 72 > 64
check("dead friendly: barred", not allowed_with(pill(122, 113, "friendly", 0)))
local carried = pill(122, 113, "friendly"); carried.in_tank = true
check("carried friendly: barred", not allowed_with(carried))
check("hostile pill near: barred", not allowed_with(pill(122, 113, "hostile")))
-- the double take is cached and priced with support
do
  local ok, w, st = allowed_with(pill(120, 113, "friendly"))
  runs = 0
  local e = D.get(st, w, info, 0, P0, 300)
  check("support: get #0 runs, chain 0-2", runs == 1 and e and table.concat(e.ids, "-") == "0-2", e and table.concat(e.ids, "-"))
  check("support: qualifies", e and D.qualifies(e) == true)
  check("support: no row block", D.cross_block(st, 0) == nil)
end

-- ── 3. both pills on our side → allowed ───────────────────────────────────
print("both our side")
FRONT_X = 100
do
  local st = { tick = 0 }
  local i0 = package.loaded["pt2_attack"].build_inp(st, {}, info, world, P0, false, 0, 0, 400)
  check("our side: chains on", i0.chains == true)
  check("our side: no chain_skip", i0.chain_skip == nil)
  runs = 0
  local e = D.get(st, world, info, 0, P0, 400)
  check("our side: chain 0-2 cached", e and table.concat(e.ids, "-") == "0-2" and D.qualifies(e) == true)
end
FRONT_X = 126

-- ── 4. knob off → the old behaviour ───────────────────────────────────────
print("knob off")
C.PT2_DBL_NO_CROSS_INFLUENCE = false
do
  local st = { tick = 0 }
  for i = #LINES, 1, -1 do LINES[i] = nil end
  check("off: cross_bar false", D.cross_bar(world, P0) == false)
  local i0 = package.loaded["pt2_attack"].build_inp(st, {}, info, world, P0, false, 0, 0, 500)
  check("off: chains on", i0.chains == true)
  check("off: no chain_skip", i0.chain_skip == nil)
  runs = 0
  local e = D.get(st, world, info, 0, P0, 500)
  check("off: chain 0-2 priced (old)", runs == 1 and e and table.concat(e.ids, "-") == "0-2" and D.qualifies(e) == true)
  check("off: no_blitz shadow sign (old)", D.no_blitz(st, { kind = "attack_pill", target_id = 0 }, world, info, 501) == "shadow")
  local nskip = 0
  for _, l in ipairs(LINES) do if l:find("PT2_DBL_SKIP", 1, true) then nskip = nskip + 1 end end
  check("off: no SKIP line", nskip == 0, nskip)
  check("off: no row block", D.cross_block(st, 0) == nil)
end
C.PT2_DBL_NO_CROSS_INFLUENCE = true

-- ── 5. the presets and the call in pt2_attack.build_inp ──────────────────
print("presets and wiring")
check("default on", DEFAULT == true, DEFAULT)
check("keel off", C.PRESETS.keel.PT2_DBL_NO_CROSS_INFLUENCE == false)
check("mast off", C.PRESETS.mast.PT2_DBL_NO_CROSS_INFLUENCE == false)
do
  local f = io.open("pt2_attack.lua", "r")
  local src = f and f:read("*a") or ""
  if f then f:close() end
  check("build_inp calls cross_inp", src:find('require("pt2_dbl").cross_inp(state, world, inp, now)', 1, true) ~= nil)
  f = io.open("pool_render.lua", "r")
  src = f and f:read("*a") or ""
  if f then f:close() end
  check("pool_render C_NAMES lists the knob", src:find('"PT2_DBL_NO_CROSS_INFLUENCE",', 1, true) ~= nil)
end

-- ── 6. PT2_DBL_CROSS_AT_STANDOFF: a neutral pill is judged at the stand ──
print("cross at standoff")
C.PT2_DBL_CROSS_AT_STANDOFF = true
C.PT2_DBL_NO_CROSS_INFLUENCE = true
do
  local N0, N2 = pill(124, 113), pill(128, 113)
  local w = { pills = { [0] = N0, [2] = N2 } }
  local b, inf, sup, stand = D.cross_bar(w, N0)
  check("stand: neutral #0 not barred", b == false, b)
  check("stand: neutral #0 answers stand", stand == true and inf == -60 and sup == 0)
  local H0 = pill(124, 113, "hostile")
  check("stand: a hostile pill there is still barred", D.cross_bar({ pills = { [0] = H0, [2] = N2 } }, H0) == true)
  local st = { tick = 0 }
  for i = #LINES, 1, -1 do LINES[i] = nil end
  local i2 = package.loaded["pt2_attack"].build_inp(st, {}, info, w, N2, false, 0, 0, 600)
  check("stand: target #2 chains on", i2.chains == true)
  check("stand: #0 not in chain_skip", not (i2.chain_skip and i2.chain_skip[N0]))
  check("stand: squares kept to our side", i2._stand_ours == true and type(i2.stay_in) == "function")
  check("stand: our-side square ok", i2.stay_in(130, 113) == true)
  check("stand: enemy-side square refused", i2.stay_in(120, 113) == false)
  check("stand: a fractional square reads its floor", i2.stay_in(125.9, 113.2) == false)
  local i0 = package.loaded["pt2_attack"].build_inp(st, {}, info, w, N0, false, 0, 0, 601)
  check("stand: target #0 (neutral, enemy side) chains on", i0.chains == true)
  check("stand: target #0 squares kept to our side", i0._stand_ours == true and i0.stay_in(120, 113) == false)
  local ns = 0
  for _, l in ipairs(LINES) do if l:find("PT2_DBL_STAND", 1, true) then ns = ns + 1 end end
  if HAS_PRINT2 then
    check("stand: one PT2_DBL_STAND line per target", ns == 2, ns)
  end
  package.loaded["pt2_attack"].build_inp(st, {}, info, w, N2, false, 0, 0, 602)
  ns = 0
  for _, l in ipairs(LINES) do if l:find("PT2_DBL_STAND", 1, true) then ns = ns + 1 end end
  if HAS_PRINT2 then
    check("stand: no new line on the same answer", ns == 2, ns)
  end
  -- our pill in fire range of an enemy-side square: that square is ok
  local F = pill(113, 113, "friendly")   -- 11 squares from #0: no support there
  local wf = { pills = { [0] = N0, [2] = N2, [5] = F } }
  local i3 = package.loaded["pt2_attack"].build_inp({ tick = 0 }, {}, info, wf, N2, false, 0, 0, 603)
  check("stand: support makes an enemy-side square ok", i3.stay_in(120, 113) == true)
  check("stand: unsupported enemy-side square still refused", i3.stay_in(103, 113) == false)
  -- an old stay_in false stays false
  local base_inp = { ids = { [N0] = 0, [N2] = 2 }, A = N2, pills = { N0, N2 }, chains = true,
                     stay_in = function(mx) return mx < 129 end }
  D.cross_inp({ tick = 0 }, w, base_inp, 604)
  check("stand: the old stay_in still refuses", base_inp.stay_in(130, 113) == false and base_inp.stay_in(127, 113) == true)
  -- a lone neutral pill (no partner in reach): single take untouched
  local wl = { pills = { [0] = N0 } }
  local il = package.loaded["pt2_attack"].build_inp({ tick = 0 }, {}, info, wl, N0, false, 0, 0, 605)
  check("stand: lone pill, squares untouched", il._stand_ours == nil and il.stay_in == nil)
  -- get / qualifies: the chain 2-0 is priced again
  runs = 0
  local e = D.get({ tick = 0 }, w, info, 2, N2, 606)
  check("stand: get #2 chain 2-0 qualifies", runs == 1 and e and table.concat(e.ids, "-") == "2-0" and D.qualifies(e) == true,
    e and table.concat(e.ids, "-"))
  check("stand: default on, keel off, mast off", DEFAULT_STAND == true
    and C.PRESETS.keel.PT2_DBL_CROSS_AT_STANDOFF == false and C.PRESETS.mast.PT2_DBL_CROSS_AT_STANDOFF == false)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
