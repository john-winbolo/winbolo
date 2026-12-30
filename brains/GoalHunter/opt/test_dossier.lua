-- =========================================================================
-- test_dossier.lua -- standalone unit tests for C.DOSSIER_SNIPER
-- (dossier.lua, and builder_keepout's use of it). Run from this directory:
--   <luajit> test_dossier.lua
-- =========================================================================
package.path = "./?.lua;" .. package.path
package.loaded["print2"] = function() end
_G.print2 = function() end
_G.OBJECT_TANK, _G.OBJECT_SHOT, _G.OBJECT_HOSTILE = 0, 1, 1

local C   = require("constants")
local BKO = require("builder_keepout")
local D   = require("dossier")
local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name .. "   (got " .. tostring(got) .. ")") end
end
local function near(a, b) return math.abs(a - b) < 1e-9 end

-- 0. the knob: off everywhere, listed for the panel
check("on by default (HELM)", C.DOSSIER_SNIPER == true)
C.DOSSIER_SNIPER = false   -- the first checks are the knob-off ones
check("off in keel and mast", C.PRESETS.keel.DOSSIER_SNIPER == false and C.PRESETS.mast.DOSSIER_SNIPER == false)
local listed = false
for _, n in ipairs(require("pool_render").C_NAMES) do if n == "DOSSIER_SNIPER" then listed = true end end
check("C_NAMES lists the knob", listed)

-- 1. the approved table
for _, r in ipairs{ {1,.80,0,4}, {3,.65,20,5}, {5,.50,40,6}, {7,.35,50,7}, {9,.20,60,8}, {2,.725,10,4.5}, {8,.275,55,7.5} } do
  local l, m, k = D.offsets(r[1])
  check("table step " .. r[1], near(.5 + l, r[2]) and near(40 + m, r[3]) and near(6 + k, r[4]),
        string.format("%g %g %g", .5 + l, 40 + m, 6 + k))
end

check("no drift by default", C.DOSSIER_DECAY_TICKS == 0)
check("momentum -2 by default", C.DOSSIER_MOMENTUM == -2)
C.DOSSIER_DECAY_TICKS, C.DOSSIER_MOMENTUM = 6000, 0   -- sections 2-9: the first rule

-- The rig: our tank at (100,100) tiles, one enemy p1.
local T = 256
local race = BKO._race
race.shot_clear = function() return true end
local st, inf, now
local function reset(seed)
  C.TEST_DOSSIER_SEED = seed or ""
  st = { perc = { enemy_tanks = {} }, world = {} }
  inf = { tankx = 100*T, tanky = 100*T, armour = 40, man_status = 0, objects = {}, player_names = {} }
  now = 1000
end
local function foe(x, y, dir)
  st.perc.enemy_tanks[1] = { id = 1, wx = x*T, wy = y*T, mx = math.floor(x), my = math.floor(y),
                             obj = { direction = dir or 0 } }
end
local function tick(n, f)
  for _ = 1, n or 1 do
    now = now + 1; st.tick = now
    if f then f() end
    D.update(st, inf, now)
  end
end
local function step() return D.step(st, 1) end
-- a shell of class cls from (x,y) flying on ang; returns its mover
local function shell(x, y, ang, life, cls)
  local s = { type = 1, info = cls or 1, owner = 9, angle = ang, x = x*T, y = y*T, life = life }
  inf.objects[#inf.objects + 1] = s
  local a = ang * math.pi / 128
  return function()
    s.x, s.y = s.x + 32*math.sin(a), s.y - 32*math.cos(a); s.life = s.life - 1
  end
end
C.DOSSIER_SNIPER = true

-- 2. he shoots our builder: +2; a pillbox does: nothing; an unseen tank: nothing
local function kill(cls, seen)
  reset()
  if seen then foe(105, 95, 192) end
  inf.man_status, inf.man_x, inf.man_y = 2, 101*T, 95*T
  tick(1)
  local mv = shell(104.5, 95, 192, 28, cls)
  tick(1); tick(25, mv)
  inf.objects = {}; inf.man_status = 1; tick(5)
end
kill(1, true);  check("shot our builder: 5 -> 7", step() == 7, step())
check("a kill counts two pieces", st._dossier.en[1].n == 2, st._dossier.en[1].n)
kill(2, true);  check("a pillbox shot him: no change", step() == 5, step())
kill(1, false); check("shooter not in view: no change", step() == 5, step())

-- 3. our builder comes home with a clear shot in time: -1, once per walk
local function walk(n, x)
  inf.man_status, inf.man_x, inf.man_y = 2, 100*T, 97*T
  foe(x or 104, 97, 192); tick(n); inf.man_status = 0; tick(3)
end
reset(); walk(150);      check("survived walk: 5 -> 4", step() == 4, step())
reset(); walk(10);       check("too short a chance: no change", step() == 5, step())
reset(); walk(150, 110); check("out of gun range: no change", step() == 5, step())
reset(); race.shot_clear = function() return false end
walk(150); race.shot_clear = function() return true end
check("no clear shot: no change", step() == 5, step())

-- 4. a hard hit: 6 tiles, our tank moving across: +1; standing still: nothing
local function hit(vy)
  reset(); foe(106, 100, 192); tick(1)
  local mv = shell(105.5, 100 + 44*vy/T, 192, 60)
  tick(1); tick(43, function() mv(); inf.tanky = inf.tanky + vy end)
  inf.objects = {}; inf.armour = 35; tick(5)
end
hit(8); check("hard hit: 5 -> 6", step() == 6, step())
hit(0); check("hit on a still tank: no change", step() == 5, step())

-- 5. an easy shot missed: 3 tiles, we stand still, one tile wide: -0.5
local function miss(yo, move)
  reset(); foe(103, 100 + yo, 192); tick(1)
  local mv = shell(102.5, 100 + yo, 192, 60)
  tick(1); tick(55, function() mv(); inf.tanky = inf.tanky + (move or 0) end)
  inf.objects = {}; tick(5)
end
miss(1);    check("easy miss: 5 -> 4.5", step() == 4.5, step())
miss(1, 8); check("we moved: no change", step() == 5, step())
miss(2.5);  check("aimed elsewhere: no change", step() == 5, step())

-- 6. drift back to 5, and trust
reset("1:3"); foe(130, 130); tick(1); check("seed", step() == 3, step())
tick(5998); check("no drift before 2 minutes", step() == 3, step())
tick(3); check("one step after 2 minutes", step() == 4, step())
tick(6000); tick(6100); check("stops at 5", step() == 5, step())
reset("1:3:12"); foe(130, 130); tick(1); tick(13000)
check("trusted: no drift", step() == 3, step())
D.move(st, inf, 1, 2, "test", now); check("trusted: a kill moves 0.5", near(step(), 3.5), step())
reset("1:3:6"); foe(130, 130); tick(1); tick(6001)
check("half trusted: drifts half a step", near(step(), 3.5), step())
D.move(st, inf, 1, 2, "test", now); check("half trusted: a kill moves 1.25", near(step(), 4.75), step())
reset(); for _ = 1, 20 do D.move(st, inf, 1, 2, "test", 1) end
check("never past 9", step() == 9, step())

-- 7. a new player in the slot starts at 5
reset("1:9:12"); inf.player_names = { "us", "Ann" }; foe(130, 130); tick(1)
check("Ann at 9", step() == 9, step())
inf.player_names = { "us", "Bob" }; tick(1); check("Bob starts at 5", step() == 5, step())

-- 8. keep-out per enemy; knob off = the plain radius
reset("1:1"); foe(130, 130); tick(1)
check("keep-out at step 1", BKO.radius(inf, 1, st) == 4, BKO.radius(inf, 1, st))
check("another enemy keeps 6", BKO.radius(inf, 2, st) == 6)

-- 9. a short send: a good sniper changes nothing, a poor one still loosens
local function race_at(seed, mx)
  reset(seed); foe(104, 100, 192); tick(1)
  return race.eval(st, st.world, inf, BKO.enemies(st, inf), mx, 100)
end
_G.get_terrain = _G.get_terrain or function() return C.GRASS or 7 end
local near5, near9, near1 = race_at("", 98), race_at("1:9", 98), race_at("1:1", 98)
check("2 tiles, step 9: same limit", near9.lim == near5.lim, near9.lim)
check("2 tiles, step 9: same margin", near9.margin == near5.margin, near9.margin)
check("2 tiles, step 9: same verdict", near9.refuse == near5.refuse and near9.danger == near5.danger)
check("2 tiles, step 1: limit 0.80", near(near1.lim, .8), near1.lim)
check("5 tiles, step 9: limit 0.20", near(race_at("1:9", 95).lim, .2))
reset("1:9"); inf.tankx, inf.tanky = 100.5*T, 100.5*T; foe(107.5, 100.5); tick(1)
check("keep-out 8 on a 4-tile send", BKO.check(st, inf, 100, 104, 100, 100) ~= nil)
check("keep-out 6 on a 2-tile send", BKO.check(st, inf, 100, 102, 100, 100) == nil)
check("placement scan uses 6", not BKO.cand_ctx(st, inf):rej(100, 104))
st._trip_out = { mx = 98, my = 100, short = true, out_seen = true }
inf.tankx = 110*T
check("sent short, tank drove off: still short", BKO._short_send(st, inf, 98, 100) and BKO._short_send(st, inf, -1, -1))

-- 9b. C.DOSSIER_SKIP_PANIC_BUILDS: a panic build's drop is judged at step 5
check("skip panic builds: on by default, off in keel and mast", C.DOSSIER_SKIP_PANIC_BUILDS == true
      and C.PRESETS.keel.DOSSIER_SKIP_PANIC_BUILDS == false and C.PRESETS.mast.DOSSIER_SKIP_PANIC_BUILDS == false)
local function panic_at(seed, mx, mark)
  reset(seed); foe(104, 100, 192); tick(1)
  if mark then BKO.mark_panic_build(st, mx, 100) end
  return race.eval(st, st.world, inf, BKO.enemies(st, inf), mx, 100)
end
for _, sd in ipairs{ "1:1", "1:3", "1:9" } do
  local r = panic_at(sd, 95, true)
  check("panic build, step " .. sd .. ": limit 0.50, plain margin",
        near(r.lim, .5) and r.margin == C.TRIP_RACE_LAND_MARGIN, r.lim)
end
check("other send, step 1: still loosened", near(panic_at("1:1", 95).lim, .8))
C.DOSSIER_SKIP_PANIC_BUILDS = false
check("knob off, step 1: loosened", near(panic_at("1:1", 95, true).lim, .8))
C.DOSSIER_SKIP_PANIC_BUILDS = true
reset("1:1"); foe(100, 105.5); tick(1)
check("keep-out 4 lets a normal send pass", BKO.check(st, inf, 100, 100, 100, 100) == nil)
BKO.mark_panic_build(st, 100, 100)
check("keep-out 6 refuses a panic build", BKO.check(st, inf, 100, 100, 100, 100) ~= nil)
check("the mark is for that square only", not BKO._plain_send(st, 101, 100))
tick(1); check("the mark is for that tick only", not BKO._plain_send(st, 100, 100))
st._trip_out = { mx = 95, my = 100, plain = true, out_seen = true }
check("out on a panic build: still plain", BKO._plain_send(st, 95, 100) and BKO._plain_send(st, -1, -1))

-- 10. momentum: starts at 3, fades with the evidence; no drift
C.DOSSIER_DECAY_TICKS, C.DOSSIER_MOMENTUM = 0, -2
reset(); check("starts at 3 with no record", step() == 3, step())
check("no player number: 5", D.step(st, nil) == 5)
foe(130, 130); tick(1); check("starts at 3 in view", step() == 3, step())
check("keep-out 5 at the start", BKO.radius(inf, 1, st) == 5, BKO.radius(inf, 1, st))
for i, want in ipairs{ 5.2, 7.2, 9 } do
  D.move(st, inf, 1, 2, "test", now)
  check("after builder " .. i, math.abs(step() - want) < 0.06, step())
end
reset(); foe(130, 130); tick(1); D.move(st, inf, 1, 1, "test", now)
check("one hard hit: 4.2", math.abs(step() - 4.17) < 0.01, step())
tick(20000); check("no drift, ever", math.abs(step() - 4.17) < 0.01, step())
reset(); D.move(st, inf, 1, -0.5, "test", 1); check("an easy miss still lowers", step() < 3, step())
reset(); for i = 1, 12 do D.move(st, inf, 1, 0, "test", 1) end
check("12 pieces: momentum gone", near(step(), 5), step())
D.move(st, inf, 1, 0, "test", 1); check("and stays gone", near(step(), 5), step())

-- 11. he shoots at our builder and misses: -1, once per walk
C.DOSSIER_MOMENTUM = 0
local function snipe_miss(yo, setup)
  reset(); inf.tankx = 90*T; foe(110, 97 + yo, 192)      -- out of gun range
  if setup then setup() end
  inf.man_status, inf.man_x, inf.man_y = 2, 100*T, 97*T
  tick(1)
  for _ = 1, 3 do
    inf.objects = {}; local mv = shell(109.5, 97 + yo, 192, 100)
    tick(1); tick(90, mv); inf.objects = {}; tick(5)
  end
  inf.man_status = 0; tick(3)
end
snipe_miss(1); check("three misses on one walk: 5 -> 4", step() == 4, step())
snipe_miss(3); check("3 tiles off: no change", step() == 5, step())
snipe_miss(1, function() inf.tanky = 98*T end)
check("flying at our tank: no change", step() == 5, step())
snipe_miss(1, function() st.world.pills = { { mx = 97, my = 98, health = 10 } } end)
check("flying at a pill: no change", step() == 5, step())

-- 12. a heavy record of misses does not hide a kill
reset("1:1:30"); foe(130, 130); tick(1)
local function real_kill() D.rx(st, 3, 1, "k"); tick(1) end
real_kill(); check("30 misses, one kill: the plain rule", near(step(), 5), step())
real_kill(); check("two kills: 7", near(step(), 7), step())

-- 13. sharing
C.DOSSIER_MOMENTUM = -2
kill(1, true); check("no ally: nothing to send", st._dossier.out == nil)
local r0 = reset; reset = function(s) r0(s); inf.allies = 8 end
kill(1, true)
check("a kill goes to the allies", st._dossier.out and #st._dossier.out == 1 and st._dossier.out[1] == "/info dos 1 k")
local mine = step()
reset(); st.player_number = 0; foe(130, 130)
require("comms").process_message(3, st._dossier and "" or "/info dos 1 k", now, st)
tick(1); check("the ally counts it the same", near(step(), mine), step())
check("and does not send it on", st._dossier.out == nil)
D.rx(st, 0, 1, "k"); tick(1); check("our own message: ignored", near(step(), mine), step())
D.rx(st, 3, 1, "z"); tick(1); check("unknown kind: ignored", near(step(), mine), step())
C.DOSSIER_SHARE = false
D.rx(st, 3, 1, "k"); tick(1); check("knob off: ignored", near(step(), mine), step())
kill(1, true); check("knob off: nothing sent", st._dossier.out == nil)
C.DOSSIER_SHARE = true

-- 14. sharing while our tank is dead
local SEP = require("comms").MSG_SEP
local function dead_rx(msgs) inf.messages = msgs; D.rx_dead(st, inf); inf.messages = nil; tick(1) end
reset(); st.player_number = 0; foe(130, 130)
dead_rx({ { sender = 3, text = "/info dos 1 k" .. SEP .. "/info state carry=0 goal=x low=1" } })
check("dead: a kill in a packed message is counted", near(step(), mine), step())
reset(); st.player_number = 0; foe(130, 130); tick(1); local fresh = step()
dead_rx({ { sender = 1, text = "/info dos 1 k" }, { sender = 3, text = "hello" }, { sender = 3 } })
check("dead: an enemy's message and chat are ignored", near(step(), fresh), step())
C.DOSSIER_SHARE_DEAD = false
dead_rx({ { sender = 3, text = "/info dos 1 k" } })
check("dead, knob off: ignored", near(step(), fresh), step())
C.DOSSIER_SHARE_DEAD = true
dead_rx({ { sender = 3, text = "/info lgmback" .. SEP .. "/info dos 1 k" .. SEP .. "/info dos 1 w" } })
check("dead: two pieces in one message", st._dossier.en[1] and st._dossier.en[1].n and st._dossier.en[1].n >= 2, step())
C.DOSSIER_SNIPER = false
check("knob off: 6", BKO.radius(inf, 1, st) == 6)

print(string.format("test_dossier: %d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
