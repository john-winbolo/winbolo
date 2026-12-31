-- =========================================================================
-- test_refuel_usable_stock.lua — standalone unit tests (2026-12-05) for
-- C.REFUEL_BASE_USABLE_STOCK (constants.lua, util.lua base_usable_armour).
--
-- The case: debug session 20261205_115959_4_shakedown_bcb player 1, brain
-- tick 77439. HELM sat on its own base #15 holding 12-13 armour from t=77140,
-- gained nothing, and died at 0 armour. bases.c basesRefueling gives armour
-- only while base armour - base_armour_give (5) >= base_min_armour (10), so
-- 10-14 armour gives none, and 20 gives 10.
-- Checks: the usable-stock numbers; base 13 armour + tank needs armour ->
-- filter_refuel rejects it, the rules call it low_stock, the on-base step
-- reading is 0; base 13 armour + tank needs shells too -> not rejected;
-- base wanted only for shells -> not rejected; base 20 -> usable 10; knob
-- off -> old (raw) numbers and no reject; both presets set the knob false.
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_refuel_usable_stock.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

package.loaded["print2"] = setmetatable({ set_tick = function() end }, {
  __call = function() end })
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_dijkstra_lookup_by_kind = function() return 100 end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.cpf_cost_to = _G.cpf_cost_to or function() return 1e30 end
_G.cpf_set_config = _G.cpf_set_config or function() end
_G.cpf_dijkstra_next_step = _G.cpf_dijkstra_next_step or function() return nil end
_G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = 0x0F, 0x40
_G.get_terrain = function() return 7 end

local C = require("constants")
local U = require("util")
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

local NOW = 77439
local function base(arm, sh)
  return { mx = 116, my = 141, owner = "friendly", obs_tick = NOW - 10,
           obs_armour = arm, obs_shells = sh, last_seen = NOW }
end
-- Targets as the dynamic refuel targets: 40 armour, 25 shells.
local function state() return { tick = NOW, armour_target = 40, shell_target = 25 } end

check("knob default true", C.REFUEL_BASE_USABLE_STOCK == true)
check("keel preset sets it false", C.PRESETS.keel.REFUEL_BASE_USABLE_STOCK == false)
check("mast preset sets it false", C.PRESETS.mast.REFUEL_BASE_USABLE_STOCK == false)

-- ── usable numbers (classic rules: armour min 10 give 5; shells 0 / 1) ──
U.note_base_give_rules({})   -- no rule fields: classic numbers
local cases = { {0, 0}, {9, 0}, {10, 0}, {13, 0}, {14, 0}, {15, 5}, {19, 5},
                {20, 10}, {25, 15}, {90, 80} }
for _, c in ipairs(cases) do
  check(string.format("usable armour of %d is %d", c[1], c[2]),
        U.base_usable_armour(c[1]) == c[2], U.base_usable_armour(c[1]))
end
check("usable shells of 70 is 70", U.base_usable_shells(70) == 70, U.base_usable_shells(70))
check("usable shells of 0 is 0", U.base_usable_shells(0) == 0, U.base_usable_shells(0))
-- info.base.armour steps: 12 raw reads 2 -> 0 usable; 20 reads 4 -> 2 (10 raw).
check("info steps 2 (10-14 raw) usable 0", U.base_info_usable_armour_steps(2) == 0,
      U.base_info_usable_armour_steps(2))
check("info steps 4 (20 raw) usable 2", U.base_info_usable_armour_steps(4) == 2,
      U.base_info_usable_armour_steps(4))
check("info steps 18 (90 raw) usable 16", U.base_info_usable_armour_steps(18) == 16,
      U.base_info_usable_armour_steps(18))
-- Rule values from info.rules, when the engine ever sends them.
U.note_base_give_rules({ rules = { base_min_armour = 0, base_armour_give = 5 } })
check("modified rules: min 0 -> 13 armour gives 10", U.base_usable_armour(13) == 10,
      U.base_usable_armour(13))
U.note_base_give_rules({ rules = {} })
check("back to classic: 13 gives 0", U.base_usable_armour(13) == 0, U.base_usable_armour(13))

-- ── base 13 armour + tank needs armour -> not picked ────────────────────
local F = G._filter_refuel
do
  -- The BCB case: tank 5 armour, 30 shells (above the shell target), base
  -- 13 armour, 70 shells.
  local r = F(base(13, 70), state(), { armour = 5, shells = 30 })
  check("13 armour, need armour only: filter_refuel rejects", r and r.reason == "depleted",
        r and r.reason)
  local why = U.refuel_base_verdict(base(13, 70), true, false, NOW)
  -- Rule 1 (empty) now sees 0 usable armour, so it rejects first.
  check("13 armour, need armour only: verdict rejects (empty)", why == "empty", why)
  check("13 armour, need armour only: rule 2b fires",
        U.refuel_base_no_usable_armour(base(13, 70), true, false, NOW) == true)
  check("13 armour: not usable", U.base_usable_armour(13) == 0)
end
do
  -- Need shells too: the base can give shells, so it stays a candidate.
  local r = F(base(13, 70), state(), { armour = 5, shells = 10 })
  check("13 armour, need armour + shells: not rejected", r == nil, r and r.reason)
  local why = U.refuel_base_verdict(base(13, 70), true, true, NOW)
  check("13 armour, need armour + shells: verdict passes", why == nil, why)
end
do
  -- Wanted only for shells (armour at target): never rejected for armour.
  local r = F(base(13, 70), state(), { armour = 40, shells = 10 })
  check("13 armour, need shells only: not rejected", r == nil, r and r.reason)
end
do
  -- Base 20 armour: usable 10, so it is a pick for armour.
  local r = F(base(20, 70), state(), { armour = 5, shells = 30 })
  check("20 armour, need armour: not rejected", r == nil, r and r.reason)
  check("20 armour: usable 10", U.base_usable_armour(20) == 10, U.base_usable_armour(20))
end
do
  -- A stale observation is not trusted (the base regenerates).
  local b = base(13, 70); b.obs_tick = NOW - C.REFUEL_OBS_STALE - 1
  local r = F(b, state(), { armour = 5, shells = 30 })
  check("stale 13 armour: not rejected by rule 2b", r == nil, r and r.reason)
end

-- ── knob off: old numbers ────────────────────────────────────────────────
do
  local KNOB = C.REFUEL_BASE_USABLE_STOCK
  C.REFUEL_BASE_USABLE_STOCK = false
  check("off: usable armour of 13 is 13", U.base_usable_armour(13) == 13, U.base_usable_armour(13))
  check("off: usable armour of 20 is 20", U.base_usable_armour(20) == 20, U.base_usable_armour(20))
  check("off: info steps 2 stays 2", U.base_info_usable_armour_steps(2) == 2,
        U.base_info_usable_armour_steps(2))
  local r = F(base(13, 70), state(), { armour = 5, shells = 30 })
  check("off: 13 armour, need armour only: not rejected", r == nil, r and r.reason)
  local why = U.refuel_base_verdict(base(13, 70), true, false, NOW)
  -- Old rule 2: armour 13 raw = 2 steps < REFUEL_MIN_STOCK, need armour only.
  check("off: verdict is the old low_stock (steps 2 < MIN_STOCK)", why == "low_stock", why)
  check("off: no_usable_armour never fires",
        U.refuel_base_no_usable_armour(base(13, 70), true, false, NOW) == false)
  C.REFUEL_BASE_USABLE_STOCK = KNOB
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
