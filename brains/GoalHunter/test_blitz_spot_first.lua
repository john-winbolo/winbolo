-- squad.spot_first (C.BLITZ_SPOT_FIRST): a changed standoff goes out before
-- the verdict the commander repeats every tick.
package.path = "./?.lua;" .. package.path
local C = require("constants")
local squad = require("squad")
local pass, fail = 0, 0
local function ok(c, n) if c then pass = pass + 1 else fail = fail + 1; print("FAIL " .. n) end end
local s = {}
ok(not squad.spot_first(s, nil, nil, 1), "no spot")
ok(not squad.spot_first(s, "1,2", "1,2", 1), "same spot as sent")
ok(squad.spot_first(s, "3,4", "1,2", 10), "changed: first")
ok(not squad.spot_first(s, "3,4", "1,2", 11), "still unsent: the verdict has its turn")
ok(squad.spot_first(s, "3,4", "1,2", 12), "then the spot again")
ok(squad.spot_first({}, "3,4", nil, 5), "never sent: first")
ok(C.BLITZ_SPOT_FIRST == true, "HELM on")
ok(C.PRESETS.mast.BLITZ_SPOT_FIRST == false and C.PRESETS.keel.BLITZ_SPOT_FIRST == false, "off in keel and mast")
print(string.format("test_blitz_spot_first: %d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
