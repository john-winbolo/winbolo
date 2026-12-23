-- =========================================================================
-- test_blitz_cancel_clears_accept.lua -- C.BLITZ_CANCEL_CLEARS_ACCEPT
-- (bug found in blitz_safety_S2 Dec 8 2026, HELM). Commander p1 sent bcc
-- at t=483 and went to explore; soldier p0 stayed committed (stale bac)
-- and drove to its spot until t=1207.
--   1. knob defaults: HELM true, mast and keel false, in pool_render C_NAMES;
--   2. (a) bcc clears the sender's bac; the soldier uncommits next tick;
--   3. (b) a bac older than HS_KEEP_TICKS.bac (no new info) is not counted;
--   4. (c) commander goal changed during plan_position / approach: the
--      soldier drops the take; an open call on our pill keeps it; so does
--      a fresh bac that names us (review round 6: stale goal, call closed);
--   knob off = old behaviour (stays committed) in 2, 3 and 4.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_blitz_cancel_clears_accept.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
_G.cpf_influence_at = _G.cpf_influence_at or function() return 0 end
_G.print2 = _G.print2 or function() end
_G.get_terrain = _G.get_terrain or function() return 4 end

local C     = require("constants")
local AS    = require("ally_state")
local SQ    = require("squad")
local U     = require("util")
U.ttype      = function() return 4 end   -- road everywhere
U.ttype_peek = function() return 4 end
local A     = require("attack")
local comms = require("comms")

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

local KNOB0 = C.BLITZ_CANCEL_CLEARS_ACCEPT
local ME, CMDR, PID = 0, 1, 0
SQ.set_blitz_size(2, 4, "init_arg")

local function new_world()
  return { pills = { [PID] = { mx = 140, my = 126, health = 15, owner = "hostile" },
                     [2]   = { mx = 109, my = 140, health = 15, owner = "hostile" } },
           pill_at = {}, bases = {}, tanks = {} }
end
local INFO = { player_number = ME, armour = 40, shells = 40, carried_pills = 0,
               mines = 40, trees = 40, tankx = 120 * 256, tanky = 125 * 256,
               man_status = C.LGM_INTANK, objects = {}, gameinfo = {},
               direction = 0, tank_angle = 0, speed = 0 }
local function take_goal(sub)
  return { kind = "attack_pill", target_id = PID, substate = sub, mx = 140, my = 126,
           _blitz = true }
end
local function soldier(now, goal)
  return { tick = now, phase = "mid", goal = goal, squad_role = "s",
           squad_cmdr = CMDR, squad_blitz_accepted = CMDR, squad_blitz_target = PID,
           _blitz_commit_tick = now - 100, blitz_calls = {},
           _pill_eval_cache = {}, _pill_eval_progress = {} }
end
local function desc(st)
  return string.format("acc=%s tgt=%s goal=%s/%s", tostring(st.squad_blitz_accepted),
    tostring(st.squad_blitz_target), tostring(st.goal and st.goal.kind),
    tostring(st.goal and st.goal.substate))
end

print("1. knobs")
check("default true (HELM)", KNOB0 == true, KNOB0)
check("PRESETS.mast = false", C.PRESETS.mast.BLITZ_CANCEL_CLEARS_ACCEPT == false)
check("PRESETS.keel = false", C.PRESETS.keel.BLITZ_CANCEL_CLEARS_ACCEPT == false)
do
  local f = io.open("pool_render.lua", "rb"); local s = f:read("*a"); f:close()
  check("in pool_render C_NAMES", s:find('"BLITZ_CANCEL_CLEARS_ACCEPT"', 1, true) ~= nil)
end

-- ── 2. (a) bcc clears the accept ────────────────────────────────────────
print("2. bcc clears the accept, soldier uncommits next tick")
A.advance_pill_eval_chunk = function() return "in_progress" end
local function run_bcc(knob)
  C.BLITZ_CANCEL_CLEARS_ACCEPT = knob
  AS.init()
  local st = soldier(484, take_goal("approach"))
  comms.process_message(CMDR, "/info state goal=attack_pill target=0 role=c sqst=blitz sub=plan_position", 470, st)
  comms.process_message(CMDR, "/info bco 0", 470, st)
  comms.process_message(CMDR, "/info bac 0", 477, st)
  -- t=483: bcc + a state that no longer says attack_pill (S2: "role=c")
  comms.process_message(CMDR, "/info bcc", 484, st)
  comms.process_message(CMDR, "/info state role=c", 484, st)
  local bac = AS.get_key(CMDR, "bac")
  local ok, err = pcall(SQ.update, st, INFO, 485, new_world())
  return st, bac, ok, err
end
do
  local st, bac, ok, err = run_bcc(true)
  check("on: bac cleared by bcc", bac == "", bac)
  check("on: squad.update runs", ok, err)
  check("on: soldier uncommits at t=485", st.squad_blitz_accepted == nil, desc(st))
  local ok2, err2 = pcall(A.update_attack_substate, st.goal, st, new_world(), INFO)
  check("on: attack update runs", ok2, err2)
  check("on: take dropped", st.goal.kind == "none", desc(st))
  local st0, bac0, ok0, err0 = run_bcc(false)
  check("off: bac kept (as before)", bac0 == "0", bac0)
  check("off: squad.update runs", ok0, err0)
  check("off: soldier stays committed (as before)", st0.squad_blitz_accepted == CMDR, desc(st0))
end

-- ── 3. (b) stale accept ─────────────────────────────────────────────────
print("3. accept older than HS_KEEP_TICKS.bac is not counted")
local function run_stale(knob, age)
  C.BLITZ_CANCEL_CLEARS_ACCEPT = knob
  AS.init()
  local now = 1000
  AS.set_info(CMDR, now - 200, { goal = "explore", role = "c" })
  AS.set_handshake(CMDR, now - age, "bac", tostring(ME))
  local st = soldier(now, take_goal("approach"))
  local ok, err = pcall(SQ.update, st, INFO, now, new_world())
  return st, ok, err
end
do
  local K = AS.HS_KEEP_TICKS.bac
  local st, ok, err = run_stale(true, K + 1)
  check("on: runs", ok, err)
  check("on: bac " .. (K + 1) .. " ticks old -> uncommit", st.squad_blitz_accepted == nil, desc(st))
  local st1 = run_stale(true, K)
  check("on: bac " .. K .. " ticks old -> still committed", st1.squad_blitz_accepted == CMDR, desc(st1))
  local st0 = run_stale(false, K + 100)
  check("off: old bac still counted (as before)", st0.squad_blitz_accepted == CMDR, desc(st0))
end

-- ── 4. (c) commander off the take during plan_position / approach ───────
print("4. commander changed goal during the approach")
-- bac_age: ticks since the commander's bac named us (nil: no bac at all).
local function run_off(knob, sub, cinfo, call, bac_age)
  C.BLITZ_CANCEL_CLEARS_ACCEPT = knob
  AS.init()
  local now = 2000
  AS.set_info(CMDR, now - 1, cinfo)
  if bac_age then AS.set_handshake(CMDR, now - bac_age, "bac", tostring(ME)) end
  local st = soldier(now, take_goal(sub))
  st.blitz_calls = call and { [CMDR] = call } or {}
  local ok, err = pcall(A.update_attack_substate, st.goal, st, new_world(), INFO)
  return st, ok, err
end
do
  local other = { goal = "attack_pill", target = "2", role = "c", sqst = "blitz" }
  local same  = { goal = "attack_pill", target = "0", role = "c", sqst = "blitz" }
  local stale = { goal = "refuel", role = "c" }
  for _, sub in ipairs({ "approach", "plan_position" }) do
    local st, ok, err = run_off(true, sub, other, { pill = 2, tick = 1990 }, 1)
    check("on/" .. sub .. ": runs", ok, err)
    check("on/" .. sub .. ": commander on pill 2 -> drop", st.goal.kind == "none", desc(st))
    local K = AS.HS_KEEP_TICKS.bac
    local st2 = run_off(true, sub, { goal = "explore", role = "c" }, nil, K + 1)
    check("on/" .. sub .. ": commander exploring, no call, stale bac -> drop", st2.goal.kind == "none", desc(st2))
    local st2b = run_off(true, sub, { goal = "explore", role = "c" }, nil, nil)
    check("on/" .. sub .. ": commander exploring, no call, no bac -> drop", st2b.goal.kind == "none", desc(st2b))
    -- Review round 6 finding 2: stale goal, call closed, fresh bac naming us.
    local st5 = run_off(true, sub, stale, nil, 1)
    check("on/" .. sub .. ": stale goal, no call, fresh bac names us -> keep",
          st5.goal.kind == "attack_pill", desc(st5))
    local st5k = run_off(true, sub, stale, nil, K)
    check("on/" .. sub .. ": stale goal, no call, bac " .. K .. " ticks old -> keep",
          st5k.goal.kind == "attack_pill", desc(st5k))
    local st6 = run_off(true, sub, other, nil, 1)
    check("on/" .. sub .. ": fresh bac but commander on pill 2 -> drop",
          st6.goal.kind == "none", desc(st6))
    local st3 = run_off(true, sub, same, { pill = 0, tick = 1990 }, 1)
    check("on/" .. sub .. ": commander on our pill -> keep", st3.goal.kind == "attack_pill", desc(st3))
    local st4 = run_off(true, sub, stale, { pill = 0, tick = 1990 }, 1)
    check("on/" .. sub .. ": stale goal but open call on our pill -> keep",
          st4.goal.kind == "attack_pill", desc(st4))
    local st0 = run_off(false, sub, other, { pill = 2, tick = 1990 }, 1)
    check("off/" .. sub .. ": stays on the take (as before)", st0.goal.kind == "attack_pill", desc(st0))
  end
  -- the commander's own take is never dropped by this check
  C.BLITZ_CANCEL_CLEARS_ACCEPT = true
  AS.init()
  local g = take_goal("approach"); g._blitz_cmdr = true
  local st = { tick = 2000, phase = "mid", goal = g, squad_role = "c", squad_blitz_target = PID,
               blitz_calls = {}, _pill_eval_cache = {}, _pill_eval_progress = {} }
  pcall(A.update_attack_substate, g, st, new_world(), INFO)
  check("commander's own take kept", g.kind == "attack_pill", desc(st))
end

-- ── 5. blitz_cmdr_on_take (the shared blitz_wait test) ──────────────────
print("5. blitz_cmdr_on_take")
do
  AS.init()
  AS.set_info(CMDR, 10, { goal = "attack_pill", target = "0", role = "c" })
  check("on our pill: true", A.blitz_cmdr_on_take({ squad_cmdr = CMDR }, 0) == true)
  check("other pill: false", A.blitz_cmdr_on_take({ squad_cmdr = CMDR }, 2) == false)
  check("no commander: false", A.blitz_cmdr_on_take({}, 0) == false)
  check("commander dead since last message: false",
        A.blitz_cmdr_on_take({ squad_cmdr = CMDR, tank_dead_at = { [CMDR] = 11 } }, 0) == false)
end

C.BLITZ_CANCEL_CLEARS_ACCEPT = KNOB0
print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
