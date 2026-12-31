-- =========================================================================
-- test_place_pick_hold.lua -- standalone unit test (2026-12-12) for
-- C.PLACE_PICK_HOLD (goals.lua M.place_pick_hold). The held place tile
-- stays the pick unless the best tile beats it by PLACE_PICK_HOLD_MARGIN
-- on every scan for PLACE_PICK_HOLD_TICKS brain ticks.
-- Scores: the placeflip_a_off arena (game pf13, brain ticks 700-1050):
--   A  (131,126) about 400 on every scan
--   B  (129,134) 363-383 while pill #3 is enemy
--   B2 (128,133) 495-540 while pill #3 is ours, 202 while it is enemy
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_place_pick_hold.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C   = require("constants")
_G.TERRAIN_MASK = 0x0F
_G.TERRAIN_MINE_FLAG = 0x40
_G.get_terrain = function() return C.T_GRASS end

local G   = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name .. (got ~= nil and ("  got=" .. tostring(got)) or "")) end
end

print("defaults and presets")
check("PLACE_PICK_HOLD default true", C.PLACE_PICK_HOLD == true)
check("PLACE_PICK_HOLD_MARGIN 0.15", C.PLACE_PICK_HOLD_MARGIN == 0.15)
check("PLACE_PICK_HOLD_TICKS 100", C.PLACE_PICK_HOLD_TICKS == 100)
for _, pn in ipairs({ "keel", "mast" }) do
  check(pn .. ": PLACE_PICK_HOLD false", C.PRESETS[pn].PLACE_PICK_HOLD == false)
end

local function row(mx, my, score) return { mx = mx, my = my, score = score } end
-- One scan: the candidate rows and the plain best (what the scan picked).
local function scan(st, t, rows)
  local best = rows[1]
  for i = 2, #rows do if rows[i].score > best.score then best = rows[i] end end
  return G.place_pick_hold(st, rows, best, t)
end
local function at(r, mx, my) return r.mx == mx and r.my == my end

print("first scan takes the best tile")
local st = {}
local r = scan(st, 700, { row(129, 134, 362.1), row(128, 133, 201.7), row(131, 126, 340) })
check("t=700 pick B", at(r, 129, 134), r.mx .. "," .. r.my)

print("g13 swing: no flip on a short swing")
-- #3 ours: B2 495 beats held B 380 by 30 % (over the margin), for 50 ticks only.
r = scan(st, 750, { row(129, 134, 380), row(128, 133, 495.4), row(131, 126, 399) })
check("t=750 B2 beats by margin: hold B (run 0/100)", at(r, 129, 134))
r = scan(st, 800, { row(129, 134, 380), row(128, 133, 520), row(131, 126, 399) })
check("t=800 hold B (run 50/100)", at(r, 129, 134))
-- #3 enemy again: A 400 vs B 382 = 4.7 %: under the margin, run resets.
r = scan(st, 850, { row(129, 134, 382.5), row(131, 126, 399.5), row(128, 133, 202) })
check("t=850 A wins by 4.7 %: hold B", at(r, 129, 134))
check("t=850 run reset", st._pph.since == nil)
r = scan(st, 900, { row(129, 134, 383), row(128, 133, 537.5), row(131, 126, 400.7) })
check("t=900 hold B (run restarts)", at(r, 129, 134))
check("t=900 run starts at 900", st._pph.since == 900, st._pph.since)

print("a lasting gap switches after PLACE_PICK_HOLD_TICKS")
r = scan(st, 950, { row(129, 134, 383), row(128, 133, 537), row(131, 126, 400) })
check("t=950 hold B (run 50)", at(r, 129, 134))
r = scan(st, 1000, { row(129, 134, 383), row(128, 133, 537), row(131, 126, 400) })
check("t=1000 run 100: switch to B2", at(r, 128, 133))
r = scan(st, 1050, { row(129, 134, 383), row(128, 133, 520), row(131, 126, 400) })
check("t=1050 held B2 stays", at(r, 128, 133))

print("exactly at the margin counts; just under does not")
st = { _pph = { mx = 131, my = 126 } }
r = scan(st, 10, { row(131, 126, 400), row(129, 134, 459.9) })
check("459.9 < 460: no run", st._pph.since == nil and at(r, 131, 126))
r = scan(st, 60, { row(131, 126, 400), row(129, 134, 460) })
check("460 = 400 x 1.15: run starts", st._pph.since == 60 and at(r, 131, 126))

print("held tile gone from the candidates")
st = { _pph = { mx = 131, my = 126, since = 5 } }
r = scan(st, 70, { row(129, 134, 363), row(128, 133, 202) })
check("held A not a candidate: take best B now", at(r, 129, 134))
check("hold moves to B, no run", st._pph.mx == 129 and st._pph.my == 134 and st._pph.since == nil)

print("best is the held tile")
st = { _pph = { mx = 131, my = 126, since = 40 } }
r = scan(st, 80, { row(131, 126, 400), row(129, 134, 363) })
check("held is best: keep, run cleared", at(r, 131, 126) and st._pph.since == nil)

print("negative held score: the margin uses |score|")
st = { _pph = { mx = 131, my = 126 } }
r = scan(st, 10, { row(131, 126, -100), row(129, 134, -90) })
check("-90 < -85: no run", st._pph.since == nil)
r = scan(st, 20, { row(131, 126, -100), row(129, 134, -85) })
check("-85 = -100 + 15: run starts", st._pph.since == 20)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
