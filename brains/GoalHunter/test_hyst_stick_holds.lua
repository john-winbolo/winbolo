-- =========================================================================
-- test_hyst_stick_holds.lua — standalone unit tests (2026-12-05) for
-- C.HYST_STICK_HOLDS and its helper goals.hyst_stick_reapply.
--
-- The case: debug session 20261205_115959_1_shakedown_bcb bot1 t=5347.
-- hysteresis(mult) said "winner take_cover cost=224 > current refuel_at_base
-- cost=301 * 0.7 (210) — sticking with current" and moved refuel to pool[1],
-- but the cost re-sort after wsim put take_cover first again, so pick_goal
-- took take_cover. The helper re-applies the stick after that re-sort.
-- Checks: the t=5347 numbers hold refuel; a leader that beats the ratio
-- after wsim switches; a wsim-killed or unaffordable current goal does not
-- stick; no stick mark -> nothing; the close-interrupt plain compare taken
-- from the new leader; an exempt leader (hysteresis "none:haul_setup",
-- "none:no_lgm" or same target) is not held back; the knob is on by default
-- and off in PRESETS.keel and PRESETS.mast.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_hyst_stick_holds.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C = require("constants")
local G = require("goals")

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

local function entry(kind, cost)
  return { goal = { kind = kind, mx = 1, my = 1 }, cost = cost }
end
-- The pool after the wsim re-sort: pure cost order, stick marked on cur.
-- The leader is a "type" switch unless opts.hyst says otherwise; opts.ci
-- marks it as the forced-hysteresis close defend row.
local function resorted(lead_cost, cur_cost, opts)
  opts = opts or {}
  local lead = entry("take_cover", lead_cost)
  lead.hysteresis = opts.hyst or "type"
  lead._ci_forced_hyst = opts.ci
  local cur = entry("refuel_at_base", cur_cost)
  local other = entry("attack_pill", 1e30)
  cur.wsim_killed = opts.killed
  local pool = { lead, cur, other }
  pool._hyst_stick = cur
  return pool, lead, cur
end

print("1. t=5347: take_cover 224 vs refuel 301 * 0.7 = 210 -> refuel holds")
do
  local pool, lead, cur = resorted(224, 300.5)
  local r = G.hyst_stick_reapply(pool)
  check("result hold", r == "hold", r)
  check("refuel back at pool[1]", pool[1] == cur, pool[1].goal.kind)
  check("take_cover now pool[2]", pool[2] == lead, pool[2].goal.kind)
  check("pool size kept", #pool == 3, #pool)
end

print("2. after wsim the leader beats the ratio -> switch")
do
  local pool, lead = resorted(200, 300.5)
  check("result switch", G.hyst_stick_reapply(pool) == "switch")
  check("leader stays pool[1]", pool[1] == lead, pool[1].goal.kind)
end

print("3. current wsim-killed or unaffordable -> no stick")
do
  local pool, lead = resorted(224, 300.5, { killed = true })
  check("killed: nil", G.hyst_stick_reapply(pool) == nil)
  check("killed: leader stays", pool[1] == lead)
  pool, lead = resorted(224, 1e30)
  check("unaffordable: nil", G.hyst_stick_reapply(pool) == nil)
  check("unaffordable: leader stays", pool[1] == lead)
end

print("4. no stick mark, or current already first -> nothing")
do
  local pool, lead = resorted(224, 300.5)
  pool._hyst_stick = nil
  check("no mark: nil", G.hyst_stick_reapply(pool) == nil)
  check("no mark: order kept", pool[1] == lead)
  local p2, _, cur = resorted(224, 300.5)
  table.remove(p2, 2); table.insert(p2, 1, cur)
  check("already first: nil", G.hyst_stick_reapply(p2) == nil)
end

print("5. close interrupt: plain compare")
do
  local pool, _, cur = resorted(250, 250, { ci = true })
  check("ci tie: hold", G.hyst_stick_reapply(pool) == "hold")
  check("ci tie: current first", pool[1] == cur)
  local p2, lead = resorted(249, 250, { ci = true })
  check("ci cheaper leader: switch", G.hyst_stick_reapply(p2) == "switch")
  check("ci cheaper leader: leader first", p2[1] == lead)
  -- 200 vs 250: a ratio compare (250 * 0.7 = 175) would hold; the ci
  -- leader's plain compare switches.
  local p3, l3 = resorted(200, 250, { ci = true })
  check("ci-forced leader 200 vs 250: plain compare switches",
        G.hyst_stick_reapply(p3) == "switch")
  check("ci-forced leader stays first", p3[1] == l3)
  -- The same numbers with a plain "type" leader hold by the ratio.
  local p4, _, c4 = resorted(200, 250)
  check("type leader 200 vs 250*0.7: hold", G.hyst_stick_reapply(p4) == "hold")
  check("type leader: current first", p4[1] == c4)
end

print("5b. exempt leader: no hold")
do
  for _, h in ipairs({ "none:haul_setup", "none:no_lgm" }) do
    local pool, lead = resorted(224, 300.5, { hyst = h })
    check(h .. ": nil", G.hyst_stick_reapply(pool) == nil)
    check(h .. ": leader stays first", pool[1] == lead)
  end
  -- Same target / escape-no-hyst rows carry no hysteresis tag.
  local pool, lead = resorted(224, 300.5, { hyst = false })
  lead.hysteresis = nil
  check("untagged leader: nil", G.hyst_stick_reapply(pool) == nil)
  check("untagged leader: stays first", pool[1] == lead)
end

print("6. knob and presets")
check("default on", C.HYST_STICK_HOLDS == true, C.HYST_STICK_HOLDS)
check("keel off", C.PRESETS.keel.HYST_STICK_HOLDS == false, C.PRESETS.keel.HYST_STICK_HOLDS)
check("mast off", C.PRESETS.mast.HYST_STICK_HOLDS == false, C.PRESETS.mast.HYST_STICK_HOLDS)

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
