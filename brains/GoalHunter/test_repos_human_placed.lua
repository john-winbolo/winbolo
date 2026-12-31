-- =========================================================================
-- test_repos_human_placed.lua -- standalone unit tests (2026-12-28) for
-- C.REPOS_HUMAN_PLACED_HOLD_TICKS (util.repos_human_hold): with a human on
-- the team the bots reposition pills, but not one a human placed in the last
-- 60 s. Run from this directory with the LuaJIT built beside the game.
-- =========================================================================
package.path = "./?.lua;" .. package.path
local C = require("constants")
local U = require("util")

local pass, fail = 0, 0
local function check(name, cond)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name) end
end

-- We are bot p1. p0 is a human ally, p2 a bot ally, p3 a human enemy.
local info = { player_number = 1, allies = 0x7, player_bots = 0x6 }
local function pill(by, t) return { placed_by = by, placed_tick = t } end
local H = C.REPOS_HUMAN_PLACED_HOLD_TICKS

check("repositioning is on with a human on the team",
      C.REPOSITION_DISABLE_WITH_HUMAN_ALLIES == false)
check("the hold is 60 s at 50 ticks/s", H == 3000)
check("human pill, just placed: held", U.repos_human_hold(info, pill(0, 1000), 1001) == true)
check("human pill, one tick short: held", U.repos_human_hold(info, pill(0, 1000), 999 + H) == true)
check("human pill, 60 s old: free", U.repos_human_hold(info, pill(0, 1000), 1000 + H) == false)
check("bot ally's pill: free", U.repos_human_hold(info, pill(2, 1000), 1001) == false)
check("our own pill: free", U.repos_human_hold(info, pill(1, 1000), 1001) == false)
check("enemy human's pill: free", U.repos_human_hold(info, pill(3, 1000), 1001) == false)
check("neutral owner number: free", U.repos_human_hold(info, pill(255, 1000), 1001) == false)
check("never seen placed: free", U.repos_human_hold(info, {}, 1001) == false)
check("no pill record: free", U.repos_human_hold(info, nil, 1001) == false)
C.REPOS_HUMAN_PLACED_HOLD_TICKS = 0
check("0 = no rule", U.repos_human_hold(info, pill(0, 1000), 1001) == false)
C.REPOS_HUMAN_PLACED_HOLD_TICKS = H
for _, n in ipairs({ "mast", "keel" }) do
  check(n .. ": no repositioning with a human, no hold",
        C.PRESETS[n].REPOSITION_DISABLE_WITH_HUMAN_ALLIES == true
        and C.PRESETS[n].REPOS_HUMAN_PLACED_HOLD_TICKS == 0)
end

print(string.format("%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
