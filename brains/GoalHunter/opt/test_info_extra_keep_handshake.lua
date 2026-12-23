-- =========================================================================
-- test_info_extra_keep_handshake.lua -- unit tests for
-- C.INFO_EXTRA_KEEP_HANDSHAKE (Andrew 2026-12-08; ally_state.merge_info).
--   * knob on: pblk / bwl / brj / bac set on their own verbs stay after the
--     sender's next "/info extra" (same batch too);
--   * knob on: each key still leaves on its own clear message;
--   * knob on: a key older than its keep window leaves at the next extra
--     (brj/bac have no clear message);
--   * knob on: /info extra keys still evict when absent;
--   * knob off (MAST, KEEL): the old eviction, every handshake key drops.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_info_extra_keep_handshake.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C = require("constants")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print(string.format("  FAIL %s   (got %s)", name, tostring(got))) end
end

local k0 = C.INFO_EXTRA_KEEP_HANDSHAKE
local AS = require("ally_state")
local comms = require("comms")
local st = { tick = 0 }
local PN = 1

local function send_all(t)
  comms.process_message(PN, "/info state goal=attack_pill target=5 sub=blitz_wait", t, st)
  comms.process_message(PN, "/info pblk 1234,5678", t, st)
  comms.process_message(PN, "/info bwl 2000,2001", t, st)
  comms.process_message(PN, "/info brj 2:[10.5000,11.5000]", t, st)
  comms.process_message(PN, "/info bac 3", t, st)
  comms.process_message(PN, "/info extra cost=30 p=1,2", t, st)
end

print("knob on")
C.INFO_EXTRA_KEEP_HANDSHAKE = true
AS.init()
send_all(500)
check("pblk kept after extra in the same batch", AS.get_key(PN, "pblk") == "1234,5678", AS.get_key(PN, "pblk"))
check("bwl kept", AS.get_key(PN, "bwl") == "2000,2001", AS.get_key(PN, "bwl"))
check("brj kept", AS.get_key(PN, "brj") == "2:[10.5000,11.5000]", AS.get_key(PN, "brj"))
check("bac kept", AS.get_key(PN, "bac") == "3", AS.get_key(PN, "bac"))
check("extra key stored", AS.get_key(PN, "cost") == "30")
comms.process_message(PN, "/info extra cost=31", 503, st)
check("pblk kept after a later extra", AS.get_key(PN, "pblk") == "1234,5678")
check("brj kept after a later extra", AS.get_key(PN, "brj") ~= "")
check("absent extra key p still evicts", AS.get_key(PN, "p") == "", AS.get_key(PN, "p"))
comms.process_message(PN, "/info state goal=attack_pill target=5 sub=blitz_go", 504, st)
check("pblk kept after /info state", AS.get_key(PN, "pblk") == "1234,5678")
-- Own clear messages.
comms.process_message(PN, "/info pblk", 505, st)
check("pblk cleared by its own empty message", AS.get_key(PN, "pblk") == "", AS.get_key(PN, "pblk"))
comms.process_message(PN, "/info bwl", 505, st)
check("bwl cleared by its own empty message", AS.get_key(PN, "bwl") == "")
-- Age-out: brj/bac (resent every tick while pending, no clear message).
comms.process_message(PN, "/info extra cost=32", 500 + AS.HS_KEEP_TICKS.brj, st)
check("brj kept at its keep window", AS.get_key(PN, "brj") ~= "")
comms.process_message(PN, "/info extra cost=32", 501 + AS.HS_KEEP_TICKS.brj, st)
check("brj evicted past its keep window", AS.get_key(PN, "brj") == "", AS.get_key(PN, "brj"))
check("bac evicted past its keep window", AS.get_key(PN, "bac") == "", AS.get_key(PN, "bac"))
-- A refreshed key restarts its window.
comms.process_message(PN, "/info bac 3", 600, st)
comms.process_message(PN, "/info extra cost=32", 620, st)
check("refreshed bac kept", AS.get_key(PN, "bac") == "3")
-- pblk/bwl age out too when a clear is lost.
comms.process_message(PN, "/info pblk 99", 700, st)
comms.process_message(PN, "/info extra cost=33", 700 + AS.HS_KEEP_TICKS.pblk, st)
check("pblk kept at its keep window", AS.get_key(PN, "pblk") == "99")
comms.process_message(PN, "/info extra cost=33", 701 + AS.HS_KEEP_TICKS.pblk, st)
check("pblk evicted past its keep window", AS.get_key(PN, "pblk") == "")
-- An unlisted key set through set_handshake evicts as before.
AS.set_handshake(PN, 900, "zzz", "1")
comms.process_message(PN, "/info extra cost=34", 900, st)
check("unlisted handshake key evicts as before", AS.get_key(PN, "zzz") == "")

print("knob off (MAST, KEEL)")
C.INFO_EXTRA_KEEP_HANDSHAKE = false
AS.init()
send_all(500)
check("knob off: pblk evicted", AS.get_key(PN, "pblk") == "", AS.get_key(PN, "pblk"))
check("knob off: bwl evicted", AS.get_key(PN, "bwl") == "")
check("knob off: brj evicted", AS.get_key(PN, "brj") == "")
check("knob off: bac evicted", AS.get_key(PN, "bac") == "")
check("knob off: extra key stored", AS.get_key(PN, "cost") == "30")
comms.process_message(PN, "/info pblk 1234", 510, st)
check("knob off: pblk stored until the next extra", AS.get_key(PN, "pblk") == "1234")
comms.process_message(PN, "/info extra cost=30", 511, st)
check("knob off: pblk evicted at the next extra", AS.get_key(PN, "pblk") == "")
check("MAST preset off", C.PRESETS.mast.INFO_EXTRA_KEEP_HANDSHAKE == false)
check("KEEL preset off", C.PRESETS.keel.INFO_EXTRA_KEEP_HANDSHAKE == false)

C.INFO_EXTRA_KEEP_HANDSHAKE = k0
print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
