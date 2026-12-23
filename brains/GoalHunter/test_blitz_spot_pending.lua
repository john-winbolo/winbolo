-- =========================================================================
-- test_blitz_spot_pending.lua -- C.BLITZ_SPOT_WAIT_FOR_SCAN and
-- C.BLITZ_SPOT_SCAN_REPOSITION (Andrew Dec 8 2026, g06 case: bot0 t=4055
-- joined p1's blitz on pill #2 before its full spot scan was ready, offered
-- the quick pick_standoff spot and lost 10 armour there).
--   1. knob defaults: HELM on, mast and keel off; C_NAMES lists them;
--   2. scan not ready: no offer while pending, quick spot after the wait;
--   3. scan ready: offer straight from the scan, no quick-spot marker;
--   4. committed on the quick spot: move to the scan spot when it lands,
--      but not once the charge has started.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_blitz_spot_pending.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.print2 = _G.print2 or function() end
_G.get_terrain = _G.get_terrain or function() return 4 end   -- road everywhere
_G.cpf_estimate_cost = _G.cpf_estimate_cost or function() return 5 end

local C  = require("constants")
local U  = require("util")
U.ttype      = function() return 4 end
U.ttype_peek = function() return 4 end
local A  = require("attack")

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

print("1. knobs")
check("BLITZ_SPOT_WAIT_FOR_SCAN default true (HELM)", C.BLITZ_SPOT_WAIT_FOR_SCAN == true)
check("BLITZ_SPOT_SCAN_REPOSITION default true (HELM)", C.BLITZ_SPOT_SCAN_REPOSITION == true)
check("BLITZ_SPOT_PENDING_MAX_TICKS = 30", C.BLITZ_SPOT_PENDING_MAX_TICKS == 30)
for _, p in ipairs({ "mast", "keel" }) do
  check("PRESETS." .. p .. " wait off", C.PRESETS[p].BLITZ_SPOT_WAIT_FOR_SCAN == false)
  check("PRESETS." .. p .. " reposition off", C.PRESETS[p].BLITZ_SPOT_SCAN_REPOSITION == false)
end
do
  local names = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do names[n] = true end
  for _, k in ipairs({ "BLITZ_SPOT_WAIT_FOR_SCAN", "BLITZ_SPOT_PENDING_MAX_TICKS", "BLITZ_SPOT_SCAN_REPOSITION" }) do
    check(k .. " in C_NAMES", names[k] == true)
  end
end

-- Keep the spot pick plain: no LOS margin, no drive-line or water checks.
C.BLITZ_SPOT_LOS_MARGIN = 0
C.STANDOFF_DRIVE_PILLS  = false
C.STANDOFF_NO_WATER     = false
C.BLITZ_BLOCKER_PILL    = false
C.BLITZ_SETUP_16DIR     = false   -- needs the C threat map

-- Stubs: the scan driver fills the cache only when `scan_done` is set; the
-- quick pick always returns the g06 spot (122,117).
local scan_done = false
local SCAN_SPOT = { has_los = true, mx = 134, my = 116, cx = 134.5, cy = 116.5,
                    deg = 20, total_score = 10, score = 10 }
A.advance_pill_eval_chunk = function(state, world, info, tmx, tmy, pid, pill)
  if scan_done then
    state._pill_eval_cache = state._pill_eval_cache or {}
    state._pill_eval_cache[pid] = { tick = state.tick or 0, spots = { SCAN_SPOT }, best_spot = SCAN_SPOT }
    return "done"
  end
  return "in_progress"
end
A.pick_standoff = function() return 122, 117 end

local function mk()
  local world = { pills = { [2] = { mx = 128, my = 113, health = 15, owner = "neutral" } } }
  local info = { tankx = 120 * 256, tanky = 118 * 256, player_number = 0 }
  local state = { tick = 4055, squad_negotiate_cmdr = 1, squad_negotiate_pill = 2 }
  return state, world, info
end

print("2. scan not ready: wait, then the quick spot")
do
  scan_done = false
  local state, world, info = mk()
  A.blitz_negotiate(state, world, info, 4055)
  check("t=4055 no offer (pending)", state.squad_blitz_engage_mx == nil, state.squad_blitz_engage_mx)
  check("t=4055 no bd", state.squad_blitz_bd == nil, state.squad_blitz_bd)
  check("pending recorded", state._blitz_spot_pending and state._blitz_spot_pending.since == 4055)
  A.blitz_negotiate(state, world, info, 4084)
  check("t=4084 (29 ticks) still no offer", state.squad_blitz_engage_mx == nil)
  A.blitz_negotiate(state, world, info, 4085)
  check("t=4085 (30 ticks) quick spot offered", state.squad_blitz_engage_mx == 122 and state.squad_blitz_engage_my == 117,
        tostring(state.squad_blitz_engage_mx) .. "," .. tostring(state.squad_blitz_engage_my))
  check("quick-spot marker set", state._blitz_offer_fallback and state._blitz_offer_fallback.mx == 122)
end

do
  scan_done = false
  C.BLITZ_SPOT_WAIT_FOR_SCAN = false
  local state, world, info = mk()
  A.blitz_negotiate(state, world, info, 4055)
  check("knob off: quick spot at once (old)", state.squad_blitz_engage_mx == 122)
  C.BLITZ_SPOT_WAIT_FOR_SCAN = true
end

print("3. scan ready: offer from the scan")
do
  scan_done = false
  local state, world, info = mk()
  A.blitz_negotiate(state, world, info, 4055)
  scan_done = true
  A.blitz_negotiate(state, world, info, 4061)
  check("scan spot offered", state.squad_blitz_engage_mx == 134 and state.squad_blitz_engage_my == 116,
        tostring(state.squad_blitz_engage_mx) .. "," .. tostring(state.squad_blitz_engage_my))
  check("no quick-spot marker", state._blitz_offer_fallback == nil)
  check("pending cleared", state._blitz_spot_pending == nil)
end

print("4. committed on the quick spot: move when the scan lands")
local function committed(sub, charge)
  scan_done = false
  C.BLITZ_SPOT_WAIT_FOR_SCAN = false            -- old path: quick spot at once
  local state, world, info = mk()
  A.blitz_negotiate(state, world, info, 4055)
  C.BLITZ_SPOT_WAIT_FOR_SCAN = true
  state.squad_blitz_accepted = 1
  state.goal = { kind = "attack_pill", target_id = 2, mx = 128, my = 113,
                 _blitz = true, _blitz_started = true, substate = sub,
                 _blitz_committed = charge or nil }
  A._blitz_commit_negotiated(state.goal, state, world, info, 128, 113)
  state.goal.substate = sub
  return state, world, info
end
do
  local state, world, info = committed("approach")
  check("committed on the quick spot", state.goal.standoff_mx == 122 and state._blitz_offer_fallback ~= nil)
  A.blitz_negotiate(state, world, info, 4060)
  check("scan not ready: stays", state.goal.standoff_mx == 122 and state._blitz_offer_fallback ~= nil)
  scan_done = true
  A.blitz_negotiate(state, world, info, 4062)
  check("scan ready: standoff moved to the scan spot", state.goal.standoff_mx == 134 and state.goal.standoff_my == 116,
        tostring(state.goal.standoff_mx) .. "," .. tostring(state.goal.standoff_my))
  check("engage (bes source) moved too", state.squad_blitz_engage_mx == 134)
  check("marker cleared", state._blitz_offer_fallback == nil)
  check("substate approach", state.goal.substate == "approach")
end
do
  local state, world, info = committed("blitz_wait")
  state.squad_blitz_in_position = true
  scan_done = true
  A.blitz_negotiate(state, world, info, 4062)
  check("from blitz_wait: moved", state.goal.standoff_mx == 134 and state.goal.substate == "approach")
  check("from blitz_wait: in-position cleared", state.squad_blitz_in_position == nil)
end
do
  local state, world, info = committed("charge", true)
  scan_done = true
  A.blitz_negotiate(state, world, info, 4062)
  check("charge started: keeps the quick spot", state.goal.standoff_mx == 122)
  check("charge started: marker dropped", state._blitz_offer_fallback == nil)
end
do
  C.BLITZ_SPOT_SCAN_REPOSITION = false
  local state, world, info = committed("approach")
  scan_done = true
  A.blitz_negotiate(state, world, info, 4062)
  check("knob off: keeps the quick spot (old)", state.goal.standoff_mx == 122)
  C.BLITZ_SPOT_SCAN_REPOSITION = true
end

print("reset_blitz_state clears the pending / fallback / arbitration fields (round 4 finding 19)")
do
  local SQ = require("squad")
  local st = { _blitz_offer_fallback = { pid = 2 }, _blitz_spot_pending = { pid = 2, cmdr = 4, since = 100 },
               _blitz_arb_pending = { [3] = 100 }, _bsr_tick = 100 }
  SQ.reset_blitz_state(st)
  check("_blitz_offer_fallback cleared", st._blitz_offer_fallback == nil)
  check("_blitz_spot_pending cleared", st._blitz_spot_pending == nil)
  check("_blitz_arb_pending cleared", st._blitz_arb_pending == nil)
  check("_bsr_tick cleared", st._bsr_tick == nil)
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
