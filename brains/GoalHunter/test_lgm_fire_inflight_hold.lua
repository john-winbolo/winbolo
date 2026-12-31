-- =========================================================================
-- test_lgm_fire_inflight_hold.lua -- standalone unit tests (2026-12-16) for
-- C.LGM_FIRE_INFLIGHT_HOLD, kill_lgm.inflight_hold.
--
-- g45 p1 brain 54939: an enemy builder inside a live hostile pill, two dead
-- pills beside it. Our first shell kills him; the shells fired while it was
-- still in the air only hit the pill, which then killed our tank.
--
-- The hold needs all four, cheapest first:
--   1. a live hostile pill on the builder's square;
--   2. a dead pill within LGM_FIRE_INFLIGHT_DEAD_PILL_RADIUS of his square;
--   3. a shell in the air (on our screen, or ours in shot_tracker);
--   4. that shell reaches his square with nothing on the way, before he
--      walks off it.
-- The shells here are seen ones (info.objects); shot_tracker is empty, so
-- the own-shell sim (cpathfinder, a C binding) is not run.
--
-- Run from this directory (or from opt/) with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_lgm_fire_inflight_hold.lua
-- =========================================================================
package.path = "./?.lua;" .. package.path

local C = require("constants")

TERRAIN_MASK = 0xFF
local painted = {}
function get_terrain(mx, my)
  return painted[my * 256 + mx] or C.T_GRASS
end
_G.OBJECT_TANK, _G.OBJECT_SHOT = 0, 1
_G.OBJECT_HOSTILE, _G.OBJECT_NEUTRAL = 1, 2

local K = require("kill_lgm")
local U = require("util")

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

-- g45: builder in pill #12 on (153,143); dead #5 (152,141), #9 (152,142).
local MX, MY = 153, 143
local function world_g45(opts)
  opts = opts or {}
  local w = { pills = {}, pill_at = {} }
  local function add(id, mx, my, health, owner)
    local p = { mx = mx, my = my, health = health, owner = owner, in_tank = false }
    w.pills[id] = p
    local k = my * 256 + mx
    w.pill_at[k] = w.pill_at[k] or {}
    table.insert(w.pill_at[k], { id = id, pill = p })
  end
  add(12, MX, MY, opts.health or 15, opts.owner or "hostile")
  if not opts.no_dead then
    add(5, opts.dead_mx or 152, opts.dead_my or 141, 0, "hostile")
    add(9, opts.dead_mx or 152, (opts.dead_my or 141) + 1, 0, "hostile")
  end
  return w
end

-- A shell seen at square (sx, sy) centre, flying at brad angle a.
local function shell(sx, sy, a, owner, life)
  return { type = OBJECT_SHOT, x = sx * 256 + 128, y = sy * 256 + 128, angle = a,
           owner = owner or 1, life = life or 60 }
end
-- East is brad 64 (bsin 1, bcos 0).
local function info_with(objs)
  return { player_number = 1, tankx = 140 * 256 + 128, tanky = 143 * 256 + 128, objects = objs }
end
local man = { mx = MX, my = MY, wx = MX * 256 + 128, wy = MY * 256 + 128, vx = 0, vy = 0, idnum = 3 }

C.LGM_FIRE_INFLIGHT_DEAD_PILL_RADIUS = 5.0

print("kill_lgm.lua -- LGM_FIRE_INFLIGHT_HOLD inflight_hold")

-- 1. The g45 case: a shell 6 squares west, flying east, lands on him.
do
  local src, k, d = K.inflight_hold(world_g45(), info_with({ shell(147, MY, 64) }), man)
  check("g45: seen shell flying east into his pill square holds", src == "seen", src)
  check("g45: moves to land is about 6 squares of 32 wu steps", k and k >= 40 and k <= 52, k)
  check("g45: nearest dead pill is 1.4 squares", d and math.abs(d - math.sqrt(2)) < 0.01, d)
end

-- 2. Precondition 1: only a live HOSTILE pill on his square.
do
  local info = info_with({ shell(147, MY, 64) })
  check("own (friendly) pill on his square: no hold",
        K.inflight_hold(world_g45({ owner = "friendly" }), info, man) == nil)
  check("neutral pill on his square: no hold",
        K.inflight_hold(world_g45({ owner = "neutral" }), info, man) == nil)
  check("dead pill on his square: no hold",
        K.inflight_hold(world_g45({ health = 0 }), info, man) == nil)
  local open = { mx = MX + 2, my = MY, wx = (MX + 2) * 256 + 128, wy = MY * 256 + 128, vx = 0, vy = 0 }
  check("builder on open ground: no hold", K.inflight_hold(world_g45(), info, open) == nil)
end

-- 3. Precondition 2: a dead pill within the radius of the BUILDER's square.
do
  local info = info_with({ shell(147, MY, 64) })
  check("no dead pill: no hold", K.inflight_hold(world_g45({ no_dead = true }), info, man) == nil)
  check("dead pills 5 squares off (on the radius): hold",
        K.inflight_hold(world_g45({ dead_mx = MX, dead_my = MY - 5 }), info, man) ~= nil)
  check("dead pills 6 squares off: no hold",
        K.inflight_hold(world_g45({ dead_mx = MX, dead_my = MY + 6 }), info, man) == nil)
end

-- 3b. C.LGM_FIRE_INFLIGHT_LOW_ARMOUR: low armour lets the hold in with no
-- dead pill near; the shot itself (no shell in the air) is never held.
do
  local w = world_g45({ no_dead = true })
  local info = info_with({ shell(147, MY, 64) })
  check("low armour knob is on by default", C.LGM_FIRE_INFLIGHT_LOW_ARMOUR == 15)
  info.armour = 16
  check("no dead pill, armour 16: no hold", K.inflight_hold(w, info, man) == nil)
  info.armour = 15
  local src, _, d = K.inflight_hold(w, info, man)
  check("no dead pill, armour 15: hold", src == "seen" and d == -1, tostring(src) .. " " .. tostring(d))
  local none = info_with({}); none.armour = 5
  check("armour 5, no shell in the air: fire", K.inflight_hold(w, none, man) == nil)
  C.LGM_FIRE_INFLIGHT_LOW_ARMOUR = 0
  check("knob 0: no hold", K.inflight_hold(w, info, man) == nil)
  C.LGM_FIRE_INFLIGHT_LOW_ARMOUR = 15
end

-- 4. Precondition 3: no shell in the air.
check("no shell in the air: no hold", K.inflight_hold(world_g45(), info_with({}), man) == nil)

-- 5. Check 4: the shell's line and what stops it.
do
  check("shell flying away from him: no hold",
        K.inflight_hold(world_g45(), info_with({ shell(147, MY, 192) }), man) == nil)
  check("shell too short (life 10): no hold",
        K.inflight_hold(world_g45(), info_with({ shell(147, MY, 64, 1, 10) }), man) == nil)
  check("an enemy's shell counts too",
        K.inflight_hold(world_g45(), info_with({ shell(147, MY, 64, 2) }), man) == "seen")
  painted[MY * 256 + 150] = C.T_BUILDING
  check("wall on the way: no hold",
        K.inflight_hold(world_g45(), info_with({ shell(147, MY, 64) }), man) == nil)
  painted[MY * 256 + 150] = C.T_FOREST
  check("forest on the way: no hold",
        K.inflight_hold(world_g45(), info_with({ shell(147, MY, 64) }), man) == nil)
  painted[MY * 256 + 150] = nil
  local w = world_g45()
  w.pills[20] = { mx = 150, my = MY, health = 10, owner = "friendly", in_tank = false }
  w.pill_at[MY * 256 + 150] = { { id = 20, pill = w.pills[20] } }
  check("another live pill on the way: no hold",
        K.inflight_hold(w, info_with({ shell(147, MY, 64) }), man) == nil)
  local inf = info_with({ shell(147, MY, 64), { type = OBJECT_TANK, x = 150 * 256 + 128, y = MY * 256 + 128, idnum = 2 } })
  check("a tank on the way: no hold", K.inflight_hold(world_g45(), inf, man) == nil)
  local inf2 = info_with({ shell(147, MY, 64, 2), { type = OBJECT_TANK, x = 147 * 256 + 68, y = MY * 256 + 128, idnum = 2 } })
  check("a shell just out of a tank is not stopped by it", K.inflight_hold(world_g45(), inf2, man) == "seen")
  local inf3 = info_with({ shell(147, MY, 64, 2), { type = OBJECT_TANK, x = 150 * 256 + 128, y = MY * 256 + 128, idnum = 2 } })
  check("the shell's owner field changes nothing", K.inflight_hold(world_g45(), inf3, man) == nil)
end

-- 6. Check 4: he walks off before it lands.
do
  local info = info_with({ shell(147, MY, 64) })
  local walking = { mx = MX, my = MY, wx = MX * 256 + 128, wy = MY * 256 + 128, vx = 16, vy = 0 }
  check("builder walking off in 8 ticks, shell lands in ~45: no hold",
        K.inflight_hold(world_g45(), info, walking) == nil)
  local near = info_with({ shell(152, MY, 64) })
  check("shell half a square off lands before he walks off: hold",
        K.inflight_hold(world_g45(), near, walking) == "seen")
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
