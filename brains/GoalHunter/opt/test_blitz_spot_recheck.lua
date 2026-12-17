-- =========================================================================
-- test_blitz_spot_recheck.lua -- Andrew's Dec 8 2026 blitz standoff orders:
--   C.BLITZ_SPOT_RECHECK (+ _TICKS): re-test the standoff on the way, before
--     GO (commander: re-pick a safe spot or give the blitz up; soldier:
--     re-pick a safe scan spot or leave);
--   C.BLITZ_SOLDIER_SPOT_SAFETY: the soldier pick skips unsafe spots, none
--     safe => the soldier leaves;
--   C.BLITZ_STANDOFF_SAFETY_LOS: part A counts only when the pill's shell
--     reaches the spot (shell sim, pill shot);
--   C.BLITZ_UNSAFE_PENALTY (+ _MULT, _TICKS): pool-6 cost x2 for 1,000
--     ticks (20 s) after an unsafe reject.
-- Reference cases: g06 session 1 bot1 t=4460 (commander spot (135.9,113.5),
-- enemy tank #3 at (143,115)) and g06 session 2 bot1 t=24250 (soldier spot
-- (137.37,134.21), enemy tank #2 at (129,134)).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_blitz_spot_recheck.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.print2 = _G.print2 or function() end
_G.get_terrain = _G.get_terrain or function() return 4 end   -- road everywhere
_G.cpf_estimate_cost = _G.cpf_estimate_cost or function() return 5 end

local C  = require("constants")
local U  = require("util")
U.ttype      = function() return 4 end
U.ttype_peek = function() return 4 end
local A   = require("attack")
local cpf = require("cpathfinder")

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

-- Keep the picks plain.
C.STANDOFF_NO_WATER       = false
C.BLITZ_BLOCKER_PILL      = false
C.BLITZ_NO_DOUBLE_TAKE    = false
C.STANDOFF_DRIVE_PILLS    = false
C.BLITZ_SPOT_LOS_MARGIN   = 0
C.BLITZ_SETUP_16DIR       = false
C.BLITZ_SPOT_WAIT_FOR_SCAN = false

-- East of x=130 is enemy ground.
cpf.influence_at = function(x, y) return (x >= 130) and -1 or 1 end
-- No shell simulation unless a case sets one.
cpf.simulate_shot = function() return nil end

local function tank(id, mx, my)
  return { id = id, mx = mx, my = my, wx = mx * 256 + 128, wy = my * 256 + 128 }
end
local function mk_world(extra)
  local w = { pills = { [2] = { mx = 128, my = 113, health = 15, owner = "neutral" } },
              pill_at = {}, bases = {}, base_at = {}, tanks = {} }
  for id, p in pairs(extra or {}) do w.pills[id] = p end
  for id, p in pairs(w.pills) do
    w.pill_at[p.my * 256 + p.mx] = { { id = id, pill = p } }
  end
  return w
end
local function info_at(mx, my)
  return { player_number = 1, armour = 40, shells = 28, mines = 0, trees = 20,
           tankx = mx * 256 + 128, tanky = my * 256 + 128, objects = {}, allies = 0,
           man_status = C.LGM_INTANK }
end

print("1. knobs")
check("BLITZ_SPOT_RECHECK default true", C.BLITZ_SPOT_RECHECK == true)
check("BLITZ_SPOT_RECHECK_TICKS = 25 (0.5 s)", C.BLITZ_SPOT_RECHECK_TICKS == 25)
check("BLITZ_SOLDIER_SPOT_SAFETY default true", C.BLITZ_SOLDIER_SPOT_SAFETY == true)
check("BLITZ_STANDOFF_SAFETY_LOS default true", C.BLITZ_STANDOFF_SAFETY_LOS == true)
check("BLITZ_UNSAFE_PENALTY default true", C.BLITZ_UNSAFE_PENALTY == true)
check("BLITZ_UNSAFE_PENALTY_MULT = 2", C.BLITZ_UNSAFE_PENALTY_MULT == 2)
check("BLITZ_UNSAFE_PENALTY_TICKS = 1000 (20 s)", C.BLITZ_UNSAFE_PENALTY_TICKS == 1000)
for _, p in ipairs({ "mast", "keel" }) do
  for _, k in ipairs({ "BLITZ_SPOT_RECHECK", "BLITZ_SOLDIER_SPOT_SAFETY",
                       "BLITZ_STANDOFF_SAFETY_LOS", "BLITZ_UNSAFE_PENALTY" }) do
    check("PRESETS." .. p .. "." .. k .. " = false", C.PRESETS[p][k] == false)
  end
end
do
  local names = {}
  for _, n in ipairs(require("pool_render").C_NAMES) do names[n] = true end
  for _, k in ipairs({ "BLITZ_SPOT_RECHECK", "BLITZ_SPOT_RECHECK_TICKS", "BLITZ_SOLDIER_SPOT_SAFETY",
                       "BLITZ_STANDOFF_SAFETY_LOS", "BLITZ_UNSAFE_PENALTY",
                       "BLITZ_UNSAFE_PENALTY_MULT", "BLITZ_UNSAFE_PENALTY_TICKS" }) do
    check(k .. " in C_NAMES", names[k] == true)
  end
end

print("2. reference distances (C = tank within 8 tiles of the spot float)")
do
  local st = { tick = 4460, perc = { enemy_tanks = { tank(3, 143, 115) } } }
  -- g06 s1: spot float (135.9,113.5), tank #3 tile centre (143.5,115.5).
  local bad, why, _, _, eid, ed = A.blitz_spot_unsafe_at(st, mk_world(), 2, 135, 113, 135.9, 113.5)
  check(string.format("g06 s1 commander: tank #3 at %.2f tiles -> unsafe C+B", ed or -1),
        bad == true and why == "C" and eid == 3, tostring(bad) .. "/" .. tostring(why))
  -- g06 s2: spot (137.37,134.21), tank #2 tile centre (129.5,134.5).
  st = { tick = 24250, perc = { enemy_tanks = { tank(2, 129, 134) } } }
  local w = { pills = { [5] = { mx = 137, my = 140, health = 15, owner = "neutral" } } }
  local bad2, why2, _, _, eid2, ed2 = A.blitz_spot_unsafe_at(st, w, 5, 137, 134, 137.37, 134.21)
  check(string.format("g06 s2 soldier: tank #2 at %.2f tiles -> unsafe C+B", ed2 or -1),
        bad2 == true and why2 == "C" and eid2 == 2, tostring(bad2) .. "/" .. tostring(why2))
end

print("3. part A needs a direct shot (BLITZ_STANDOFF_SAFETY_LOS)")
do
  local st = { tick = 100, perc = { enemy_tanks = {} } }
  -- hostile pill #7 at (140,113), spot (135,113): 5 tiles, enemy ground.
  local w = mk_world({ [7] = { mx = 140, my = 113, health = 10, owner = "hostile" } })
  local line = { { mx = 140, my = 113 }, { mx = 139, my = 113 }, { mx = 138, my = 113 },
                 { mx = 137, my = 113 }, { mx = 136, my = 113 }, { mx = 135, my = 113 } }
  local sim_calls = 0
  cpf.simulate_shot = function(ox, oy, tx, ty, kind)
    sim_calls = sim_calls + 1
    check("  sim is a pill shot from the pill tile to the spot tile",
          kind == cpf.SHOT_PILL and ox == 140 * 256 + 128 and tx == 135 * 256 + 128, kind)
    return line
  end
  -- clear line
  local bad = A.blitz_spot_unsafe_at(st, w, 2, 135, 113)
  check("clear pill shot -> unsafe (A+B)", bad == true)
  -- cached for the tick
  local n0 = sim_calls
  A.blitz_spot_unsafe_at(st, w, 2, 135, 113)
  check("second test same tick uses the cache", sim_calls == n0, sim_calls)
  -- a wall on (137,113)
  st.tick = 101
  U.ttype = function(x, y) if x == 137 and y == 113 then return C.T_BUILDING end return 4 end
  _G._PRINT2_ENABLED = true
  local bad2, _, _, _, _, _, _, ptxt = A.blitz_spot_unsafe_at(st, w, 2, 135, 113)
  _G._PRINT2_ENABLED = nil
  check("wall blocks the pill shell -> safe", bad2 == false, bad2)
  check("  log lists the pill as clear=no@(137,113)wall",
        ptxt and ptxt:find("7/5.0/clear=no@(137,113)wall", 1, true) ~= nil, ptxt)
  U.ttype = function() return 4 end
  -- a live pill (ours) on (138,113) also stops it
  st.tick = 102
  local wp = mk_world({ [7] = { mx = 140, my = 113, health = 10, owner = "hostile" },
                        [9] = { mx = 138, my = 113, health = 5, owner = "friendly" } })
  check("live pill in the way -> safe", A.blitz_spot_unsafe_at(st, wp, 2, 135, 113) == false)
  -- a hostile base in the way never stops a pill shell
  st.tick = 103
  local wb = mk_world({ [7] = { mx = 140, my = 113, health = 10, owner = "hostile" } })
  wb.base_at[113 * 256 + 138] = { base = { owner = "hostile", health = 20 } }
  check("base in the way does not stop a pill shell -> unsafe", A.blitz_spot_unsafe_at(st, wb, 2, 135, 113) == true)
  -- knob off: range only, wall or not
  st.tick = 104
  U.ttype = function(x, y) if x == 137 and y == 113 then return C.T_BUILDING end return 4 end
  C.BLITZ_STANDOFF_SAFETY_LOS = false
  local n1 = sim_calls
  check("knob off: range only -> unsafe behind the wall", A.blitz_spot_unsafe_at(st, w, 2, 135, 113) == true)
  check("knob off: no shell sim", sim_calls == n1, sim_calls)
  C.BLITZ_STANDOFF_SAFETY_LOS = true
  U.ttype = function() return 4 end
  cpf.simulate_shot = function() return nil end
end

-- A commander or committed soldier on the way to (135,113) on pill #2.
local function cmdr_goal()
  return { kind = "attack_pill", target_id = 2, mx = 128, my = 113, substate = "approach",
           _blitz = true, _blitz_cmdr = true, _blitz_started = true,
           standoff_mx = 135, standoff_my = 113, standoff_fx = 135.9, standoff_fy = 113.5 }
end

print("4. commander re-check")
do
  local w = mk_world()
  local st = { tick = 4460, perc = { enemy_tanks = {} } }
  local g = cmdr_goal(); st.goal = g
  check("safe spot -> keep", A.blitz_spot_recheck(st, w, info_at(120, 113), g, 4460) == "keep")
  -- interval: next check only 25 ticks (0.5 s) later
  st.perc.enemy_tanks = { tank(3, 143, 115) }
  check("10 ticks later -> not checked", A.blitz_spot_recheck(st, w, info_at(120, 113), g, 4470) == "none")
  check("24 ticks later -> not checked", A.blitz_spot_recheck(st, w, info_at(120, 113), g, 4484) == "none")
  local r = A.blitz_spot_recheck(st, w, info_at(120, 113), g, 4485)
  check("25 ticks later, tank #3 within 8 on enemy ground -> repick", r == "repick", r)
  check("  back to plan_position, safe-only flag set",
        g.substate == "plan_position" and g._bsr_safe_only == true, g.substate)
  -- Round 4 finding 9: a PPT take in blitz_wait (walls built) keeps its spot;
  -- in approach it re-picks; a ping-suicide take never re-picks.
  do
    local gp = cmdr_goal(); gp._is_ppt = true; gp.substate = "blitz_wait"
    local sp = { tick = 4600, perc = { enemy_tanks = { tank(3, 143, 115) } }, goal = gp }
    check("PPT blitz_wait, unsafe -> keep (walls)",
          A.blitz_spot_recheck(sp, w, info_at(120, 113), gp, 4600) == "keep"
          and gp.substate == "blitz_wait" and gp._bsr_safe_only == nil, gp.substate)
    gp = cmdr_goal(); gp._is_ppt = true
    sp = { tick = 4600, perc = { enemy_tanks = { tank(3, 143, 115) } }, goal = gp }
    check("PPT approach, unsafe -> repick",
          A.blitz_spot_recheck(sp, w, info_at(120, 113), gp, 4600) == "repick")
    gp = cmdr_goal(); gp.substate = "blitz_wait"
    sp = { tick = 4600, perc = { enemy_tanks = { tank(3, 143, 115) } }, goal = gp }
    check("non-PPT blitz_wait, unsafe -> repick (as before)",
          A.blitz_spot_recheck(sp, w, info_at(120, 113), gp, 4600) == "repick")
    gp = cmdr_goal(); gp._ping_suicide = true
    sp = { tick = 4600, perc = { enemy_tanks = { tank(3, 143, 115) } }, goal = gp }
    check("ping-suicide take, unsafe -> keep",
          A.blitz_spot_recheck(sp, w, info_at(120, 113), gp, 4600) == "keep")
  end
  -- after GO / knob off / not a blitz: nothing
  local g2 = cmdr_goal(); g2._blitz_committed = true
  st._bsr_tick = nil
  check("after GO -> no re-check", A.blitz_spot_recheck(st, w, info_at(120, 113), g2, 5000) == "none")
  g2 = cmdr_goal(); g2.substate = "charge"
  check("charge substate -> no re-check", A.blitz_spot_recheck(st, w, info_at(120, 113), g2, 5000) == "none")
  g2 = cmdr_goal(); g2._blitz_solo = true
  check("solo fall-back -> no re-check", A.blitz_spot_recheck(st, w, info_at(120, 113), g2, 5000) == "none")
  C.BLITZ_SPOT_RECHECK = false
  g2 = cmdr_goal()
  check("knob off -> no re-check, goal untouched",
        A.blitz_spot_recheck(st, w, info_at(120, 113), g2, 5000) == "none" and g2.substate == "approach")
  C.BLITZ_SPOT_RECHECK = true
end

print("5. commander re-pick in plan_position (safe only / cancel)")
do
  local SPOTS
  A.advance_pill_eval_chunk = function(state, world, info, tmx, tmy, pid, pill)
    state._pill_eval_cache = state._pill_eval_cache or {}
    state._pill_eval_cache[pid] = { tick = state.tick or 0, spots = SPOTS, best_spot = SPOTS[1] }
    return "cached"
  end
  -- Ranks the east spots first (nearer by the stub).
  cpf.dijkstra_lookup_by_kind = function(_, mx, my) return math.abs(mx - 140) + math.abs(my - 113) end
  local function s(mx, my) return { has_los = true, mx = mx, my = my, cx = mx + 0.5, cy = my + 0.5,
                                    total_score = 0, deg = 0, score = 0 } end
  local function run(spots, flag)
    SPOTS = spots
    local g = { kind = "attack_pill", target_id = 2, mx = 128, my = 113, substate = "plan_position",
                _blitz = true, _blitz_cmdr = true, _blitz_started = true, _bsr_safe_only = flag }
    local world = mk_world()
    local st = { tick = 4510, goal = g, squad_role = "c", squad_blitz_target = 2,
                 perc = { enemy_tanks = { tank(3, 142, 113) } } }
    local info = info_at(113, 128)
    local ok, err = pcall(A.update_attack_substate, g, st, world, info)
    return ok, err, g, st
  end
  -- (135,113) unsafe ranks first; (121,113) on own ground is safe (both 7.0
  -- tiles out, so the PPT pull keeps them).
  local ok, err, g, st = run({ s(135, 113), s(121, 113) }, true)
  check("re-pick: no error", ok, err)
  check("  safe spot (121,113) picked, goal kept",
        g.standoff_mx == 121 and g.standoff_my == 113 and st._last_attack_clear == nil,
        tostring(g.standoff_mx) .. "," .. tostring(g.standoff_my))
  check("  flag consumed", g._bsr_safe_only == nil)
  -- Finding 2 (Fable round 4): the FIRST pick keeps only safe spots too.
  local _, _, g0 = run({ s(135, 113), s(121, 113) }, nil)
  check("first pick, knobs on: safe (121,113), no re-plan needed",
        g0.standoff_mx == 121 and g0.standoff_my == 113, tostring(g0.standoff_mx))
  check("  next re-check keeps it", (function()
          local st0 = { tick = 4600, perc = { enemy_tanks = { tank(3, 142, 113) } }, goal = g0 }
          g0.substate = "approach"; g0.standoff_fx = 121.5; g0.standoff_fy = 113.5
          return A.blitz_spot_recheck(st0, mk_world(), info_at(113, 128), g0, 4600) end)() == "keep")
  C.BLITZ_REJECT_NO_SAFE_SPOT = false
  local _, _, g0r = run({ s(135, 113), s(121, 113) }, nil)
  check("first pick, only BLITZ_SPOT_RECHECK on: safe (121,113)", g0r.standoff_mx == 121, tostring(g0r.standoff_mx))
  local _, _, _, st0n = run({ s(135, 113), s(136, 115) }, nil)
  check("first pick, only BLITZ_SPOT_RECHECK on, none safe: given up",
        st0n._last_attack_clear ~= nil and st0n._last_attack_clear.reason:find("no safe standoff") ~= nil,
        st0n._last_attack_clear and st0n._last_attack_clear.reason)
  C.BLITZ_SPOT_RECHECK = false
  local _, _, g0x = run({ s(135, 113), s(121, 113) }, nil)
  check("both knobs off: pick as before (135,113)", g0x.standoff_mx == 135 and g0x.standoff_my == 113,
        tostring(g0x.standoff_mx))
  C.BLITZ_SPOT_RECHECK = true
  C.BLITZ_REJECT_NO_SAFE_SPOT = true
  -- all unsafe: give up, pill held, penalty marked
  C.BLITZ_REJECT_NO_SAFE_SPOT = false   -- the cancel comes from the re-check path itself
  local ok2, err2, g2, st2 = run({ s(135, 113), s(136, 115) }, true)
  C.BLITZ_REJECT_NO_SAFE_SPOT = true
  check("no safe spot: no error", ok2, err2)
  check("  blitz given up (goal cleared)",
        st2._last_attack_clear ~= nil and st2._last_attack_clear.reason:find("spot turned unsafe") ~= nil,
        st2._last_attack_clear and st2._last_attack_clear.reason)
  check("  pill held off the pool", A.pp_blacklisted(st2, 2, 4511) == true)
  check("  unsafe penalty marked to t+1000", st2._blitz_unsafe_pen and st2._blitz_unsafe_pen[2] == 4510 + 1000,
        st2._blitz_unsafe_pen and st2._blitz_unsafe_pen[2])
  -- 56de264ed path marks the penalty too
  local _, _, _, st3 = run({ s(135, 113), s(136, 115) }, nil)
  check("first-pick reject (BLITZ_REJECT_NO_SAFE_SPOT) also marks the penalty",
        st3._blitz_unsafe_pen and st3._blitz_unsafe_pen[2] == 4510 + 1000)
  C.BLITZ_UNSAFE_PENALTY = false
  local _, _, _, st4 = run({ s(135, 113), s(136, 115) }, nil)
  check("penalty knob off: nothing marked", st4._blitz_unsafe_pen == nil)
  C.BLITZ_UNSAFE_PENALTY = true
end

-- Soldier spots for pill #2 from the scan cache.
local function sspot(mx, my) return { has_los = true, mx = mx, my = my, cx = mx + 0.5, cy = my + 0.5,
                                      total_score = 0, deg = 0 } end

print("6. soldier pick (BLITZ_SOLDIER_SPOT_SAFETY)")
do
  local w = mk_world()
  local st = { tick = 24250, perc = { enemy_tanks = { tank(3, 142, 113) } } }
  local spots = { sspot(135, 113), sspot(136, 115) }
  local smx, why = A._blitz_pick_from_scan(spots, st, 120, 113, nil, 128, 113, w, info_at(120, 113), 2)
  check("all unsafe -> no spot, why=unsafe", smx == nil and why == "unsafe", tostring(smx) .. "/" .. tostring(why))
  local smx2 = A._blitz_pick_from_scan({ sspot(135, 113), sspot(121, 110) }, st, 120, 113, nil, 128, 113, w, info_at(120, 113), 2)
  check("one safe -> the safe spot", smx2 == 121, smx2)
  local smx3 = A._blitz_pick_from_scan(spots, st, 120, 113, nil, 128, 113, w, info_at(120, 113), nil)
  check("no safe_pid (knob off) -> pick as before", smx3 == 135 or smx3 == 136, smx3)

  -- blitz_negotiate end to end: all unsafe -> the soldier leaves.
  local function nego_state()
    return { tick = 24250, perc = { enemy_tanks = { tank(3, 142, 113) } },
             squad_negotiate_cmdr = 4, squad_negotiate_pill = 2,
             _pill_eval_cache = { [2] = { spots = spots } } }
  end
  A.advance_pill_eval_chunk = function() return "cached" end
  local ns = nego_state()
  A.blitz_negotiate(ns, w, info_at(120, 113), 24250)
  check("negotiate, all unsafe: leaves (no negotiation, no offer)",
        ns.squad_negotiate_cmdr == nil and ns.squad_blitz_engage_mx == nil, ns.squad_negotiate_cmdr)
  check("  pill held off (pool + call list) and penalty marked",
        A.pp_blacklisted(ns, 2, 24251) and ns._blitz_pill_reject[2] >= 24250 + (C.PP_BLACKLIST_TICKS or 500)
        and ns._blitz_unsafe_pen[2] == 24250 + 1000)
  C.BLITZ_SOLDIER_SPOT_SAFETY = false
  ns = nego_state()
  A.blitz_negotiate(ns, w, info_at(120, 113), 24250)
  check("knob off: offers an unsafe spot as before",
        ns.squad_negotiate_cmdr == 4 and ns.squad_blitz_engage_mx ~= nil, ns.squad_blitz_engage_mx)
  C.BLITZ_SOLDIER_SPOT_SAFETY = true
end

print("7. soldier re-check")
do
  local w = mk_world()
  local function soldier()
    local g = cmdr_goal(); g._blitz_cmdr = nil
    local st = { tick = 24250, perc = { enemy_tanks = {} }, goal = g, squad_role = "s",
                 squad_cmdr = 4, squad_blitz_accepted = 4, squad_blitz_target = 2,
                 squad_blitz_engage_mx = 135, squad_blitz_engage_my = 113 }
    return g, st
  end
  A.advance_pill_eval_chunk = function() return "cached" end
  local g, st = soldier()
  check("safe -> keep", A.blitz_spot_recheck(st, w, info_at(120, 113), g, 24250) == "keep")
  st.perc.enemy_tanks = { tank(3, 142, 113) }
  st._pill_eval_cache = { [2] = { spots = { sspot(135, 113), sspot(136, 115) } } }
  check("tank appears, 20 ticks later -> not yet", A.blitz_spot_recheck(st, w, info_at(120, 113), g, 24270) == "none")
  local r = A.blitz_spot_recheck(st, w, info_at(120, 113), g, 24300)
  check("turns unsafe, no safe scan spot -> leave", r == "leave", r)
  check("  accept dropped, goal cleared, pill held, penalty marked",
        st.squad_blitz_accepted == nil and st._last_attack_clear ~= nil
        and A.pp_blacklisted(st, 2, 24301) and st._blitz_unsafe_pen[2] == 24300 + 1000,
        st._last_attack_clear and st._last_attack_clear.reason)
  -- with a safe scan spot: re-commit there
  g, st = soldier()
  st.perc.enemy_tanks = { tank(3, 142, 113) }
  st._pill_eval_cache = { [2] = { spots = { sspot(135, 113), sspot(121, 110) } } }
  r = A.blitz_spot_recheck(st, w, info_at(120, 113), g, 24300)
  check("turns unsafe, a safe scan spot -> repick", r == "repick", r)
  check("  committed to (121,110), still in the blitz",
        g.standoff_mx == 121 and g.standoff_my == 110 and st.squad_blitz_engage_mx == 121
        and st.squad_blitz_accepted == 4 and g.substate == "approach", tostring(g.standoff_mx))
  -- after GO: no re-check
  g, st = soldier(); g._blitz_committed = true
  st.perc.enemy_tanks = { tank(3, 142, 113) }
  check("after GO -> no re-check", A.blitz_spot_recheck(st, w, info_at(120, 113), g, 24300) == "none")
  -- negotiating (not accepted): no re-check
  g, st = soldier(); st.squad_blitz_accepted = nil
  st.perc.enemy_tanks = { tank(3, 142, 113) }
  check("not committed -> no re-check", A.blitz_spot_recheck(st, w, info_at(120, 113), g, 24300) == "none")

  -- Round 4 finding 16: no scan (quick-spot soldier) -> wait for it; an old
  -- scan (past its TTL) is not used; the scan's result is used once done.
  local SCAN, calls = nil, 0
  A.advance_pill_eval_chunk = function(state, _, _, _, _, pid)
    calls = calls + 1
    if SCAN and calls >= 3 then
      state._pill_eval_cache = state._pill_eval_cache or {}
      state._pill_eval_cache[pid] = { tick = state.tick, spots = SCAN }
      return "done"
    end
    return "in_progress"
  end
  g, st = soldier()
  st.perc.enemy_tanks = { tank(3, 142, 113) }
  SCAN = { sspot(135, 113), sspot(121, 110) }
  st.tick = 24300
  r = A.blitz_spot_recheck(st, w, info_at(120, 113), g, 24300)
  check("no scan -> wait (spot kept)", r == "wait" and st.squad_blitz_accepted == 4
        and g.standoff_mx == 135 and st._last_attack_clear == nil, r)
  st.tick = 24301
  r = A.blitz_spot_recheck(st, w, info_at(120, 113), g, 24301)
  check("next tick tested again, scan running -> wait", r == "wait", r)
  st.tick = 24302
  r = A.blitz_spot_recheck(st, w, info_at(120, 113), g, 24302)
  check("scan done -> repick to its safe spot", r == "repick" and g.standoff_mx == 121, tostring(r) .. " " .. tostring(g.standoff_mx))
  -- old scan: past the TTL, a new one runs (wait), not the old spots
  calls = 0; SCAN = nil
  g, st = soldier()
  st.perc.enemy_tanks = { tank(3, 142, 113) }
  st._pill_eval_cache = { [2] = { tick = 20000, spots = { sspot(121, 110) } } }
  r = A.blitz_spot_recheck(st, w, info_at(120, 113), g, 24300)
  check("scan past its TTL -> not used, wait", r == "wait" and g.standoff_mx == 135, r)
  -- the scan never comes: leave after BLITZ_SPOT_PENDING_MAX_TICKS
  local t = 24300 + (C.BLITZ_SPOT_PENDING_MAX_TICKS or 30)
  r = A.blitz_spot_recheck(st, w, info_at(120, 113), g, t)
  check("scan wait over -> leave", r == "leave" and st._last_attack_clear ~= nil, r)
  -- blacklisted scan: leave at once
  A.advance_pill_eval_chunk = function() return "blacklisted" end
  g, st = soldier()
  st.perc.enemy_tanks = { tank(3, 142, 113) }
  r = A.blitz_spot_recheck(st, w, info_at(120, 113), g, 24300)
  check("scan blacklisted -> leave", r == "leave", r)

  -- Round 5 finding 4: leaving approach / blitz_wait ends the scan wait;
  -- back in approach, still unsafe, the wait starts again (no instant leave).
  A.advance_pill_eval_chunk = function() return "in_progress" end
  g, st = soldier()
  st.perc.enemy_tanks = { tank(3, 142, 113) }
  r = A.blitz_spot_recheck(st, w, info_at(120, 113), g, 24300)
  check("R5-4: unsafe, no scan -> wait, wait clock set", r == "wait" and g._bsr_scan_since == 24300, r)
  g.substate = "plan_position"
  r = A.blitz_spot_recheck(st, w, info_at(120, 113), g, 24310)
  check("R5-4: substate left -> none, wait clock cleared", r == "none" and g._bsr_scan_since == nil,
        tostring(r) .. " " .. tostring(g._bsr_scan_since))
  g.substate = "approach"
  local t2 = 24310 + (C.BLITZ_SPOT_PENDING_MAX_TICKS or 30) + 10
  r = A.blitz_spot_recheck(st, w, info_at(120, 113), g, t2)
  check("R5-4: back in approach, still unsafe -> wait again (no instant leave)",
        r == "wait" and g._bsr_scan_since == t2 and st._last_attack_clear == nil, r)
  g._blitz_committed = true
  r = A.blitz_spot_recheck(st, w, info_at(120, 113), g, t2 + 1)
  check("R5-4: charge started -> none, wait clock cleared", r == "none" and g._bsr_scan_since == nil, r)

  -- Round 5 finding 3: one scan chunk per tick per pill, shared by the
  -- re-check and blitz_spot_reposition (a quick-spot soldier runs both).
  local chunks = 0
  A.advance_pill_eval_chunk = function() chunks = chunks + 1; return "in_progress" end
  g, st = soldier()
  st.perc.enemy_tanks = { tank(3, 142, 113) }
  st._blitz_offer_fallback = { pid = 2, mx = 135, my = 113 }
  st.tick = 24400
  r = A.blitz_spot_recheck(st, w, info_at(120, 113), g, 24400)
  local rp = A.blitz_spot_reposition(st, w, info_at(120, 113), 24400)
  check("R5-3: re-check then reposition, same tick -> 1 chunk",
        r == "wait" and rp == "wait" and chunks == 1, tostring(r) .. " " .. tostring(rp) .. " chunks=" .. chunks)
  st.tick = 24401
  rp = A.blitz_spot_reposition(st, w, info_at(120, 113), 24401)
  r = A.blitz_spot_recheck(st, w, info_at(120, 113), g, 24401)
  check("R5-3: reposition then re-check, next tick -> 1 more chunk",
        r == "wait" and rp == "wait" and chunks == 2, tostring(r) .. " " .. tostring(rp) .. " chunks=" .. chunks)
  check("R5-3: another pill in the same tick gets its own chunk",
        A._blitz_scan_chunk_once(st, w, info_at(120, 113), 120, 113, 5, {}, 24401) == "in_progress" and chunks == 3,
        chunks)
  A.advance_pill_eval_chunk = function() return "cached" end
end

print("8. pool-6 penalty (BLITZ_UNSAFE_PENALTY)")
do
  local G = require("goals")
  local st = { _blitz_unsafe_pen = { [2] = 4510 + 1000 } }
  local m, left = G.blitz_unsafe_pen(st, 2, 4600)
  check("inside the window: x2, ticks left", m == 2 and left == 910, tostring(m) .. "/" .. tostring(left))
  check("other pill: x1", (G.blitz_unsafe_pen(st, 7, 4600)) == 1.0)
  m = G.blitz_unsafe_pen(st, 2, 5510)
  check("after 1,000 ticks (20 s): x1 and dropped", m == 1.0 and st._blitz_unsafe_pen[2] == nil, m)
  C.BLITZ_UNSAFE_PENALTY = false
  st._blitz_unsafe_pen[2] = 9999
  check("knob off: x1", (G.blitz_unsafe_pen(st, 2, 5000)) == 1.0)
  C.BLITZ_UNSAFE_PENALTY = true
  local PR = require("pool_render")
  local row = { _p = 6, cost = 200, raw = 12, _mx = 128, _my = 113, _id = 2, _spot = 40, _spot_mx = 135, _spot_my = 113,
    _travel = 12, _travel_wound = 1, _stale = 0, _diff = 30, _anger = 0, _xfire = 0, _intcpt = 0,
    _hp = 1, _wound = 1, _hpv = 15, _ammo = 0, _sh_now = 40, _ttc = 0, _pa = 0, _age = 0, _fin_mult = 1,
    _fin_wphp = 0, _fin_age = 0, _fin_wpid = -1, _commit_mult = 1, _sh_end = 25,
    _unsafe_rej_mult = 2, _unsafe_rej_left = 1910 }
  local f = PR.get_formula(row) or ""
  check("row text shows * unsafe_rej{x2 1910t left}", f:find("* unsafe_rej{x2 1910t left}", 1, true) ~= nil, f)
  row._unsafe_rej_mult, row._unsafe_rej_left, row.formula = nil, nil, nil
  f = PR.get_formula(row) or ""
  check("no penalty: no term", f:find("unsafe_rej", 1, true) == nil, f)
end

print("9. moved spot is tested too (PPT pull, shield adopt, approach_skip)")
do
  -- Commander PPT take on pill #2 (128,113): sweep spot on the 7.4 circle
  -- (135.9,113.5), the pull moves it to the 7.0 circle (135.5,113.5).  Both
  -- are on enemy ground (x >= 130).  Enemy tank #4 at (127,113), centre
  -- 127.5: 8.4 tiles from the sweep spot (safe), 8.0 from the pulled one
  -- (C: unsafe).
  local function ppt_goal(cmdr)
    local g = cmdr_goal()
    g._is_ppt = true
    if not cmdr then g._blitz_cmdr = nil end
    return g
  end
  local w = mk_world()
  local pill = w.pills[2]
  local lines = {}
  local p2mt = getmetatable(require("print2"))
  local old_call = p2mt.__call
  p2mt.__call = function(_, s) lines[#lines + 1] = s end
  _G._PRINT2_ENABLED = true

  local st = { tick = 5000, perc = { enemy_tanks = { tank(4, 127, 113) } } }
  local g = ppt_goal(true)
  local moved = A.ppt_pull_standoff(st, w, g, pill, 128, 113, 7.0)
  check("commander: pulled spot unsafe -> pull dropped", moved == false, moved)
  check("  original spot kept (135.9,113.5) tile (135,113)",
        math.abs(g.standoff_fx - 135.9) < 1e-9 and g.standoff_fy == 113.5
        and g.standoff_mx == 135 and g.standoff_my == 113, g.standoff_fx)
  local ln = lines[#lines] or ""
  if HAS_PRINT2 then
    check("  log BLITZ_PPT_PULL_UNSAFE with orig, moved and parts",
          ln:find("BLITZ_PPT_PULL_UNSAFE", 1, true) and ln:find("orig=(135.90,113.50)", 1, true)
          and ln:find("moved=(135.50,113.50)", 1, true) and ln:find("C+B infl 5", 1, true)
          and ln:find("tank=4/8.00", 1, true) and ln:find("-> keep orig", 1, true), ln)
  end

  st = { tick = 5001, perc = { enemy_tanks = {} } }
  g = ppt_goal(true)
  local n0 = #lines
  moved = A.ppt_pull_standoff(st, w, g, pill, 128, 113, 7.0)
  check("commander: pulled spot safe -> pull kept (135.5,113.5)",
        moved == true and math.abs(g.standoff_fx - 135.5) < 1e-9 and g.standoff_mx == 135, g.standoff_fx)
  check("  no unsafe log", #lines == n0, #lines)

  -- Round 5 finding 8: one gate with the first-pick filter (either knob).
  C.BLITZ_REJECT_NO_SAFE_SPOT = false
  st = { tick = 5002, perc = { enemy_tanks = { tank(4, 127, 113) } } }
  g = ppt_goal(true)
  moved = A.ppt_pull_standoff(st, w, g, pill, 128, 113, 7.0)
  check("commander, only BLITZ_SPOT_RECHECK on: pulled spot unsafe -> pull dropped",
        moved == false and math.abs(g.standoff_fx - 135.9) < 1e-9, g.standoff_fx)
  C.BLITZ_SPOT_RECHECK = false
  g = ppt_goal(true)
  moved = A.ppt_pull_standoff(st, w, g, pill, 128, 113, 7.0)
  check("commander, both knobs off: pull kept untested",
        moved == true and math.abs(g.standoff_fx - 135.5) < 1e-9, g.standoff_fx)
  C.BLITZ_SPOT_RECHECK = true
  C.BLITZ_REJECT_NO_SAFE_SPOT = true

  -- Not a blitz, or after GO: pull as before.
  g = ppt_goal(true); g._blitz = nil
  check("not a blitz: pull kept", A.ppt_pull_standoff(st, w, g, pill, 128, 113, 7.0) == true)
  g = ppt_goal(true); g._blitz_committed = true
  check("after GO: pull kept", A.ppt_pull_standoff(st, w, g, pill, 128, 113, 7.0) == true)

  -- Soldier: gated by BLITZ_SOLDIER_SPOT_SAFETY.
  g = ppt_goal(false)
  check("soldier: pulled spot unsafe -> pull dropped",
        A.ppt_pull_standoff(st, w, g, pill, 128, 113, 7.0) == false
        and math.abs(g.standoff_fx - 135.9) < 1e-9, g.standoff_fx)
  if HAS_PRINT2 then
    check("  log role=s", (lines[#lines] or ""):find("role=s", 1, true) ~= nil, lines[#lines])
  end
  C.BLITZ_SOLDIER_SPOT_SAFETY = false
  g = ppt_goal(false)
  check("soldier knob off: pull kept untested",
        A.ppt_pull_standoff(st, w, g, pill, 128, 113, 7.0) == true
        and math.abs(g.standoff_fx - 135.5) < 1e-9, g.standoff_fx)
  C.BLITZ_SOLDIER_SPOT_SAFETY = true

  -- The shared test, as the shield adopt and approach_skip call it.
  g = cmdr_goal()
  check("shield_adopt: unsafe winner -> drop",
        A.blitz_moved_spot_unsafe(st, w, g, "BLITZ_MOVED_SPOT_UNSAFE", "shield_adopt",
                                  135.9, 113.5, 135.5, 113.5) == true)
  if HAS_PRINT2 then
    check("  log BLITZ_MOVED_SPOT_UNSAFE src=shield_adopt",
          (lines[#lines] or ""):find("BLITZ_MOVED_SPOT_UNSAFE t=5002 role=c pill=#2 src=shield_adopt", 1, true) ~= nil,
          lines[#lines])
  end
  check("approach_skip: own ground spot -> keep move",
        A.blitz_moved_spot_unsafe(st, w, g, "BLITZ_MOVED_SPOT_UNSAFE", "approach_skip",
                                  135.9, 113.5, 125.5, 113.5) == false)

  _G._PRINT2_ENABLED = nil
  p2mt.__call = old_call
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
