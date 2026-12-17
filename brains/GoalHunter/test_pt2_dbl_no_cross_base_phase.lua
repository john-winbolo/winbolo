-- =========================================================================
-- test_pt2_dbl_no_cross_base_phase.lua -- standalone unit tests
-- (2026-12-13) for PT2_DBL_NO_CROSS_BASE_PHASE (pt2_dbl.lua cross_bar).
--
-- Andrew's case (Oil Rig g10 bot0, chain 6-4): live pills 0, so bases stamp
-- influence (state._inf_ub true). Neutral #6 at influence -51 was let in by
-- the PT2_DBL_CROSS_AT_STANDOFF neutral exemption. While bases count, a
-- chain pill in enemy influence is barred with no exemption.
-- Influence here: x < 126 is enemy ground (-51), else ours (+51).
--
--   * base phase + neutral pill inf < 0 -> barred (no stand answer).
--   * base phase + owned pill with our support, inf < 0 -> barred.
--   * base phase + inf >= 0 -> not barred.
--   * build_inp / get / no_blitz: barred on every path; PT2_DBL_SKIP
--     why=cross_influence_base_phase, once per change.
--   * bases off -> the old rules (the neutral exemption, our support).
--   * knob off -> the old rules.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_pt2_dbl_no_cross_base_phase.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local C = require("constants")
local DEFAULT = C.PT2_DBL_NO_CROSS_BASE_PHASE
C.PT2_DBL_NO_CROSS_INFLUENCE = true
C.PT2_DBL_CROSS_AT_STANDOFF = true
C.PT2_DBL_NO_CROSS_BASE_PHASE = true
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
  influence_at = function(x, y) return (x < FRONT_X) and -51 or 51 end,
}
package.loaded["squad"] = { blitz_only = function() return false end }

local D
local runs = 0
package.loaded["pt2_attack"] = {
  build_inp = function(state, goal, info, world, pill, no_builder, npb, radius, now)
    local ids, pills = {}, {}
    for id, p in pairs(world.pills) do ids[p] = id; pills[#pills + 1] = p end
    local inp = { ids = ids, A = pill, pills = pills, chains = C.PT2_CHAINS }
    if C.PT2_DBL_NO_CROSS_INFLUENCE then D.cross_inp(state, world, inp, now) end
    return inp
  end,
}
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
local build = package.loaded["pt2_attack"].build_inp
local function count(pat)
  local n = 0
  for _, l in ipairs(LINES) do if l:find(pat, 1, true) then n = n + 1 end end
  return n
end

-- Andrew's layout: #6 neutral (124,139) enemy side, #4 neutral (128,139) ours
local N6, N4 = pill(124, 139), pill(128, 139)
local world = { pills = { [6] = N6, [4] = N4 } }

-- ── 1. base phase: neutral pill inf < 0 barred, no stand ─────────────────
print("base phase, neutral pill")
do
  local st = { _inf_ub = true }
  local b, inf, sup, stand, bp = D.cross_bar(world, N6, st)
  check("neutral #6 barred", b == true, b)
  check("inf -51, no support, no stand, base-phase flag", inf == -51 and sup == 0 and not stand and bp == true)
  check("#4 (inf >= 0) not barred", D.cross_bar(world, N4, st) == false)
  local b4, inf4, _, _, bp4 = D.cross_bar(world, N4, st)
  check("#4 inf 51, no base-phase flag", b4 == false and inf4 == 51 and not bp4)
  -- no state (a caller without one): the old rules (neutral exemption)
  local bn, _, _, stn = D.cross_bar(world, N6)
  check("no state: neutral exemption", bn == false and stn == true)

  for i = #LINES, 1, -1 do LINES[i] = nil end
  local i4 = build(st, {}, info, world, N4, false, 0, 0, 2400)
  check("target #4: chains on", i4.chains == true)
  check("target #4: #6 in chain_skip", i4.chain_skip and i4.chain_skip[N6] == true)
  check("target #4: no stand wrap (no chain partner left)", i4._stand_ours == nil)
  local i6 = build(st, {}, info, world, N6, false, 0, 0, 2401)
  check("target #6: chains off", i6.chains == false, i6.chains)
  if HAS_PRINT2 then
    check("two SKIP lines why=cross_influence_base_phase", count("why=cross_influence_base_phase") == 2, count("why=cross_influence_base_phase"))
  end
  check("no PT2_DBL_STAND line", count("PT2_DBL_STAND") == 0)
  build(st, {}, info, world, N4, false, 0, 0, 2402)
  build(st, {}, info, world, N6, false, 0, 0, 2403)
  if HAS_PRINT2 then
    check("same answer: no new line", count("PT2_DBL_SKIP") == 2, count("PT2_DBL_SKIP"))
  end

  -- get: no run for #6; #4 runs without #6 (no chain)
  runs = 0
  check("get #6: nil", D.get(st, world, info, 6, N6, 2404) == nil)
  check("get #6: no shadow run", runs == 0, runs)
  local blk = D.cross_block(st, 6)
  check("get #6: row block, base phase", blk and blk.pid == 6 and blk.bp == true)
  local e4 = D.get(st, world, info, 4, N4, 2405)
  check("get #4: no chain", e4 and #e4.ids == 1, e4 and table.concat(e4.ids, "-"))
  check("get #4: does not qualify", e4 and D.qualifies(e4) == false)

  -- a cached chain entry 4-6: dropped by get, no blitz sign
  local ent = { tick = 2405, carried = 0, trees = 10, ids = { 4, 6 }, hp = { 15, 15 },
    owner = { "neutral", "neutral" }, pos = { { 128, 139 }, { 124, 139 } },
    safe = true, kills = 2, have = 10, need = 10, pills = 0, walls = 1, trees_need = 2 }
  st._pt2_dbl.by_id[4] = ent
  check("peek: nil", D.peek(st, world, info, 4, 2406) == nil)
  local g = { kind = "attack_pill", target_id = 4 }
  check("no_blitz: no sign", D.no_blitz(st, g, world, info, 2406) == nil)
  -- control: the same entry with bases off gives the sign
  st._inf_ub = false
  check("control (bases off): peek keeps 4-6", D.peek(st, world, info, 4, 2406) == ent)
  check("control (bases off): no_blitz shadow", D.no_blitz(st, { kind = "attack_pill", target_id = 4 }, world, info, 2406) == "shadow")
  st._inf_ub = true
  runs = 0
  local e = D.get(st, world, info, 4, N4, 2406)
  check("get: cached 4-6 dropped", e == nil or #e.ids == 1, e and table.concat(e.ids, "-"))
end

-- ── 2. base phase: owned pill with our support inf < 0 barred ────────────
print("base phase, our support")
do
  local H6 = pill(124, 139, "hostile")
  local F = pill(120, 139, "friendly")   -- 4 squares: in fire range
  local w = { pills = { [6] = H6, [4] = N4, [9] = F } }
  local b, _, sup, _, bp = D.cross_bar(w, H6, { _inf_ub = true })
  check("hostile #6 with support barred", b == true and sup == 0 and bp == true, b)
  local NS = pill(124, 139)
  local w2 = { pills = { [6] = NS, [4] = N4, [9] = F } }
  check("neutral #6 with support barred", D.cross_bar(w2, NS, { _inf_ub = true }) == true)
  -- bases off: support lets it in again
  local b2, _, sup2 = D.cross_bar(w, H6, { _inf_ub = false })
  check("bases off: support exempts", b2 == false and sup2 == 1)
end

-- ── 3. bases off: old rules (neutral exemption) ──────────────────────────
print("bases off")
do
  local st = { _inf_ub = false }
  local b, inf, _, stand, bp = D.cross_bar(world, N6, st)
  check("neutral #6 not barred, stand", b == false and stand == true and inf == -51 and not bp)
  local H6 = pill(124, 139, "hostile")
  check("hostile #6 still barred (old rule)", D.cross_bar({ pills = { [6] = H6, [4] = N4 } }, H6, st) == true)
  for i = #LINES, 1, -1 do LINES[i] = nil end
  local i4 = build(st, {}, info, world, N4, false, 0, 0, 3000)
  check("target #4: chains on, #6 kept", i4.chains == true and not (i4.chain_skip and i4.chain_skip[N6]))
  check("target #4: stand wrap", i4._stand_ours == true)
  check("no base-phase line", count("cross_influence_base_phase") == 0)
end

-- ── 4. knob off: old rules ───────────────────────────────────────────────
print("knob off")
do
  C.PT2_DBL_NO_CROSS_BASE_PHASE = false
  local st = { _inf_ub = true }
  local b, _, _, stand, bp = D.cross_bar(world, N6, st)
  check("neutral #6 not barred, stand", b == false and stand == true and not bp)
  local F = pill(120, 139, "friendly")
  local H6 = pill(124, 139, "hostile")
  local b2, _, sup2 = D.cross_bar({ pills = { [6] = H6, [9] = F } }, H6, st)
  check("support exempts", b2 == false and sup2 == 1)
  local i4 = build(st, {}, info, world, N4, false, 0, 0, 3100)
  check("target #4: chains on, #6 kept", i4.chains == true and not (i4.chain_skip and i4.chain_skip[N6]))
  C.PT2_DBL_NO_CROSS_BASE_PHASE = true
end

-- ── 5. presets and wiring ────────────────────────────────────────────────
print("presets and wiring")
check("default on", DEFAULT == true, DEFAULT)
check("keel off", C.PRESETS.keel.PT2_DBL_NO_CROSS_BASE_PHASE == false)
check("mast off", C.PRESETS.mast.PT2_DBL_NO_CROSS_BASE_PHASE == false)
do
  local f = io.open("pool_render.lua", "r")
  local src = f and f:read("*a") or ""
  if f then f:close() end
  check("pool_render C_NAMES lists the knob", src:find('"PT2_DBL_NO_CROSS_BASE_PHASE",', 1, true) ~= nil)
  f = io.open("init.lua", "r")
  src = f and f:read("*a") or ""
  if f then f:close() end
  check("init.lua keeps state._inf_ub", src:find("state._inf_ub = _inf_ub", 1, true) ~= nil)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
