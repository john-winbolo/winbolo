-- =========================================================================
-- test_pp_util_per_pills.lua -- standalone unit tests (2026-12-10) for
-- C.PP_UTIL_PER_PILLS (Andrew, 2026-12-10, HELM): the utility target is
-- ceil(total / N) pills in place of the utility share; the rest splits over
-- front / aggro / back by their shares (pill_portfolio.lua targets_for).
--   1. knob: 8 in HELM, 0 in PRESETS.mast and PRESETS.keel.
--   2. totals 1, 7, 8, 9, 16, 17 -> utility 1, 1, 1, 2, 2, 3.
--   3. the roles always sum to the total; utility never above the total.
--   4. knob 0 / nil = the old share-rule numbers, for several shares.
--   5. utility to aggro on -> utility 0 (the old numbers); off -> back.
--   6. normal_targets uses the knob, also while utility to aggro is on.
--   7. HELM GET_PILL_BLOCKERS is off by default.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   <luajit> test_pp_util_per_pills.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C  = require("constants")
local PP = require("pill_portfolio")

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

local function fmt(t)
  return string.format("b%d f%d a%d u%d", t.back, t.front, t.aggro, t.utility)
end
local function sum(t) return t.back + t.front + t.aggro + t.utility end

-- The old share rule, copied from pill_portfolio.lua targets_for before
-- 2026-12-10, so knob-off results can be compared with it.
local FILL = { "utility", "front", "aggro", "back" }
local function old_targets(total, back, front, aggro, util)
  if total <= 0 then return { back = 0, front = 0, aggro = 0, utility = 0 } end
  local t = {
    utility = math.floor(total * util),
    front   = math.floor(total * front),
    aggro   = math.floor(total * aggro),
    back    = math.floor(total * back),
  }
  local assigned = t.utility + t.front + t.aggro + t.back
  local share = { utility = util, front = front, aggro = aggro, back = back }
  local skip_zero = (util > 0 or front > 0 or aggro > 0 or back > 0)
  local i = 0
  while assigned < total do
    local cat = FILL[(i % #FILL) + 1]
    if not (skip_zero and share[cat] == 0) then
      t[cat] = t[cat] + 1
      assigned = assigned + 1
    end
    i = i + 1
  end
  return t
end
local function same(a, b)
  return a.back == b.back and a.front == b.front and a.aggro == b.aggro
     and a.utility == b.utility
end

local SAVED_N = C.PP_UTIL_PER_PILLS
local HELM_SHARES = { 0.20, 0.50, 0.30, 0 }
local MAST_SHARES = { 0.20, 0.45, 0.20, 0.15 }
local function use(shares, src)
  PP.set_targets(shares[1], shares[2], shares[3], shares[4], src or "test")
end

-- ── 1. knob values ────────────────────────────────────────────────────────
print("1. knob")
check("HELM PP_UTIL_PER_PILLS = 8", SAVED_N == 8, SAVED_N)
check("PRESETS.mast PP_UTIL_PER_PILLS = 0",
      C.PRESETS and C.PRESETS.mast and C.PRESETS.mast.PP_UTIL_PER_PILLS == 0,
      C.PRESETS and C.PRESETS.mast and C.PRESETS.mast.PP_UTIL_PER_PILLS)
check("PRESETS.keel PP_UTIL_PER_PILLS = 0",
      C.PRESETS and C.PRESETS.keel and C.PRESETS.keel.PP_UTIL_PER_PILLS == 0,
      C.PRESETS and C.PRESETS.keel and C.PRESETS.keel.PP_UTIL_PER_PILLS)

-- ── 2. utility = ceil(total / 8) ──────────────────────────────────────────
print("2. utility = ceil(total / 8)")
C.PP_UTIL_PER_PILLS = 8
for _, sh in ipairs({ HELM_SHARES, MAST_SHARES }) do
  use(sh)
  local want = { [1] = 1, [7] = 1, [8] = 1, [9] = 2, [16] = 2, [17] = 3 }
  for _, n in ipairs({ 1, 7, 8, 9, 16, 17 }) do
    local t = PP.targets(n)
    check(string.format("shares %s total %d -> utility %d", PP.targets_label(), n, want[n]),
          t.utility == want[n], fmt(t))
  end
end
use(HELM_SHARES)
check("HELM total 8 -> b1 f4 a2 u1", fmt(PP.targets(8)) == "b1 f4 a2 u1", fmt(PP.targets(8)))
check("HELM total 9 -> b1 f4 a2 u2", fmt(PP.targets(9)) == "b1 f4 a2 u2", fmt(PP.targets(9)))
check("HELM total 1 -> u1 only", fmt(PP.targets(1)) == "b0 f0 a0 u1", fmt(PP.targets(1)))
check("HELM total 2 -> f1 u1", fmt(PP.targets(2)) == "b0 f1 a0 u1", fmt(PP.targets(2)))
check("total 0 -> all 0", fmt(PP.targets(0)) == "b0 f0 a0 u0", fmt(PP.targets(0)))
C.PP_UTIL_PER_PILLS = 1
check("N = 1: utility capped at total", fmt(PP.targets(5)) == "b0 f0 a0 u5", fmt(PP.targets(5)))
C.PP_UTIL_PER_PILLS = 8

-- ── 3. sums ───────────────────────────────────────────────────────────────
print("3. roles sum to the total")
do
  local bad = {}
  local share_sets = { HELM_SHARES, MAST_SHARES, { 0.10, 0.40, 0.35, 0.15 },
                       { 0, 0.25, 0.75, 0 }, { 0, 0, 0, 1 }, { 1, 0, 0, 0 } }
  for _, n in ipairs({ 3, 8 }) do
    C.PP_UTIL_PER_PILLS = n
    for _, sh in ipairs(share_sets) do
      use(sh)
      for total = 0, 40 do
        local t = PP.targets(total)
        -- shares 0/0/0/x: no role takes the rest, so it is all utility.
        local want_u = (sh[1] + sh[2] + sh[3] <= 0) and total
          or (total > 0 and math.min(total, math.ceil(total / n)) or 0)
        if sum(t) ~= total or t.utility > total or t.utility ~= want_u then
          bad[#bad + 1] = string.format("N%d %s %d:%s", n, PP.targets_label(), total, fmt(t))
        end
      end
    end
  end
  check("every total 0..40, 6 share sets, N 3 and 8", #bad == 0, table.concat(bad, " "))
  C.PP_UTIL_PER_PILLS = 8
end

-- ── 4. knob off = old numbers ─────────────────────────────────────────────
print("4. knob off = the share rule")
for _, off in ipairs({ 0, false }) do
  C.PP_UTIL_PER_PILLS = off or nil
  local bad = {}
  for _, sh in ipairs({ HELM_SHARES, MAST_SHARES, { 0.10, 0.40, 0.35, 0.15 },
                        { 0, 0.25, 0.75, 0 }, { 0.25, 0.25, 0.25, 0.25 } }) do
    use(sh)
    for total = 0, 40 do
      local got, want = PP.targets(total), old_targets(total, sh[1], sh[2], sh[3], sh[4])
      if not same(got, want) then
        bad[#bad + 1] = string.format("%s %d: %s want %s", PP.targets_label(), total, fmt(got), fmt(want))
      end
      local ng = PP.normal_targets(total)
      if not same(ng, want) then
        bad[#bad + 1] = string.format("normal %s %d: %s want %s", PP.targets_label(), total, fmt(ng), fmt(want))
      end
    end
  end
  check(string.format("knob %s: targets and normal_targets = old for 5 share sets",
        tostring(off == 0 and 0 or nil)), #bad == 0, table.concat(bad, " "))
end
use(MAST_SHARES)
C.PP_UTIL_PER_PILLS = 0
check("MAST knob 0 total 8 -> utility 2 (share + leftover)", PP.targets(8).utility == 2, fmt(PP.targets(8)))
check("MAST knob 0 total 7 -> utility 2 (share + leftover)", PP.targets(7).utility == 2, fmt(PP.targets(7)))
use(HELM_SHARES)
check("HELM shares knob 0 total 9 -> utility 0", PP.targets(9).utility == 0, fmt(PP.targets(9)))
C.PP_UTIL_PER_PILLS = 8

-- ── 5. utility to aggro ───────────────────────────────────────────────────
print("5. utility to aggro")
for _, sh in ipairs({ HELM_SHARES, MAST_SHARES }) do
  use(sh, "default")
  PP.set_u2a(true)
  check("u2a on: source has +u2a", PP.targets_source:find("+u2a", 1, true) ~= nil, PP.targets_source)
  local bad = {}
  for total = 0, 40 do
    local t = PP.targets(total)
    local want = old_targets(total, PP.TARGET_BACK, PP.TARGET_FRONT, PP.TARGET_AGGRO, PP.TARGET_UTIL)
    if t.utility ~= 0 or not same(t, want) or sum(t) ~= total then
      bad[#bad + 1] = string.format("%d:%s", total, fmt(t))
    end
  end
  check(string.format("u2a on (%s): utility 0, old numbers, 0..40", PP.targets_label()),
        #bad == 0, table.concat(bad, " "))
  -- 6. the normal targets never carry utility to aggro.
  check("u2a on: normal_targets(9).utility = 2", PP.normal_targets(9).utility == 2,
        fmt(PP.normal_targets(9)))
  PP.set_u2a(false)
  check("u2a off: targets(9).utility = 2 again", PP.targets(9).utility == 2, fmt(PP.targets(9)))
end
-- win shares + utility to aggro: utility 0 as before.
PP.set_win(true)
PP.set_u2a(true)
check("win + u2a: utility 0 at 17", PP.targets(17).utility == 0, fmt(PP.targets(17)))
check("win + u2a: sum 17", sum(PP.targets(17)) == 17, fmt(PP.targets(17)))
PP.set_u2a(false)
check("win, no u2a: utility ceil(17/8) = 3", PP.targets(17).utility == 3, fmt(PP.targets(17)))
check("win, no u2a: sum 17", sum(PP.targets(17)) == 17, fmt(PP.targets(17)))
PP.set_win(false)

-- ── 7. GET_PILL_BLOCKERS off in HELM ─────────────────────────────────────
print("7. GET_PILL_BLOCKERS")
check("HELM GET_PILL_BLOCKERS = false", C.GET_PILL_BLOCKERS == false, C.GET_PILL_BLOCKERS)

C.PP_UTIL_PER_PILLS = SAVED_N
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
