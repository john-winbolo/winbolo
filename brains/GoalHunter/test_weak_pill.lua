-- weak_pill.lua: when a weak pill is taken straight.
package.path = "./?.lua;" .. package.path
local C = require("constants")
local W = require("weak_pill")
local pass, fail = 0, 0
local function ok(c, n) if c then pass = pass + 1 else fail = fail + 1; print("FAIL " .. n) end end
local function x(t)
  local d = { health = 2, dist = 6, reach = 7, shells = 19, armour = 40, interval = 20,
    inboat = false, line_clear = function() return true end, other_pill = function() return false end }
  for k, v in pairs(t or {}) do d[k] = v end
  return d
end
local function why(t) local a, b = W.check(x(t)); return a, b end
ok(why(), "the game's case goes")
for _, c in ipairs({ { "health", { health = 5 } }, { "health", { health = 0 } }, { "boat", { inboat = true } },
  { "dist", { dist = 11 } }, { "shells", { shells = 2 } }, { "armour", { armour = 10 } },
  { "armour", { interval = 6 } }, { "other_pill", { other_pill = function() return true end } },
  { "line", { line_clear = function() return false end } } }) do
  local a, b = why(c[2]); ok(not a and b == c[1], "refused for " .. c[1] .. " got " .. tostring(b))
end
ok(W.interval(0, {}) == 200, "calm pill: 2 s")
ok(math.abs(W.interval(0.6666, {}) - 50) < 0.5, "two fresh hits: reload 25 = 50 engine ticks")
ok(W.interval(1, {}) == 12, "full heat: the minimum")
ok(W.interval(0.74, {}) > 50 and W.interval(0.74, {}) < 80, "cooled since")
ok(W.kill_ticks(9, 7, 2) > W.kill_ticks(7, 7, 2), "farther costs more")
ok(W.move(1, 100) == "plow" and W.move(1, 200) == "plow", "1 health, cool: plow")
ok(W.move(1, 50) == "swerve", "1 health, warm: swerve")
ok(W.move(2, 200) == "swerve" and W.move(4, 200) == "swerve", "more health: swerve")
local g0 = { target_id = 1, _weak_run = 10, _weak_move = "swerve", _on_target_in_flight = 1 }
local w0 = { pills = { [1] = { health = 2, owner = "hostile" } } }
ok(W.update(g0, {}, w0, { shells = 5 }, 20) == "run", "1 shell of 2 in the air: stay")
g0._on_target_in_flight = 2
ok(W.update(g0, {}, w0, { shells = 5 }, 20) == "swerve", "enough in the air: turn away")
ok(C.WEAK_PILL_STRAIGHT == true, "HELM on")
local g = { target_id = 1, substate = "aim", _weak_run = 10 }
local world = { pills = { [1] = { health = 0, owner = "hostile" } } }
ok(W.update(g, {}, world, { shells = 5 }, 20) == "dead" and not g._weak_run, "dead pill ends it")
g._weak_run, world.pills[1].health = 10, 2
ok(W.update(g, {}, world, { shells = 5 }, 20) == "run", "carries on")
ok(W.update(g, {}, world, { shells = 5 }, 999) == "replan" and g._weak_done, "time limit")
ok(W.update(g, {}, world, { shells = 5 }, 1000) == nil, "not again on this goal")
print(string.format("test_weak_pill: %d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
