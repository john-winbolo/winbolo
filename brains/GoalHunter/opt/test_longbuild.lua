-- =========================================================================
-- test_longbuild.lua -- standalone unit tests (2026-12-04) for longbuild.lua
-- (C.LONG_BUILD_TERMS: enm / fcov / sea on regular long pill builds):
--   * outer-sea flood fill: border-seeded sea is outer, a small inner lake is
--     not, an inner component of >= LONG_BUILD_SEA_MIN_COMPONENT tiles is
--   * the sliced scan + fill gives the same mask as the plain fill, keeps the
--     mask while the deep-sea count does not move, and rescans only after
--     LONG_BUILD_SEA_RESCAN_TICKS
--   * share and sea penalty math, base waiver
--   * enemy memory: distance and age decay, drop on age and on death, cap
--   * fcov count cap and the combined enm + sea cap
-- No engine.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-xc/_deps/luajit_src-src/src/luajit.exe test_longbuild.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C  = require("constants")
local LB = require("longbuild")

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
local function near(a, b) return math.abs(a - b) < 1e-6 end
local function K(mx, my) return my * 256 + mx end

-- Fixed knob values for the math checks (the approved defaults).
C.LONG_BUILD_TERMS = true
C.LONG_BUILD_ENEMY_MEMORY_TICKS = 1500
C.LONG_BUILD_ENEMY_RADIUS = 8
C.LONG_BUILD_ENEMY_W = 60
C.LONG_BUILD_ENEMY_CAP = 100
C.LONG_BUILD_COVER_W = 50
C.LONG_BUILD_COVER_MAX = 2
C.LONG_BUILD_SEA_W = 60
C.LONG_BUILD_SEA_FREE = 0.25
C.LONG_BUILD_SEA_MIN_COMPONENT = 400
C.LONG_BUILD_SEA_RESCAN_TICKS = 500
C.LONG_BUILD_PENALTY_CAP = 120
C.PILL_FIRE_RANGE = 8

-- ── test map ───────────────────────────────────────────────────────────
-- * border sea: every tile with mx < 20 (touches col 0) -> outer
-- * small lake: 3x3 at (100..102, 100..102) -> not outer
-- * big inner sea: 25x20 = 500 tiles at (150..174, 150..169) -> outer
-- * mid inner sea: 20x15 = 300 tiles at (60..79, 200..214) -> not outer
-- * unknown tiles at (120..129, 0..9): not sea, so (130..139, 0..9) sea
--   touching row 0 is still outer through its own border tiles
local terrain = {}
local function set_rect(x0, y0, x1, y1, tt)
  for y = y0, y1 do for x = x0, x1 do terrain[K(x, y)] = tt end end
end
set_rect(0, 0, 19, 255, C.T_DEEPSEA)
set_rect(100, 100, 102, 102, C.T_DEEPSEA)
set_rect(150, 150, 174, 169, C.T_DEEPSEA)
set_rect(60, 200, 79, 214, C.T_DEEPSEA)
set_rect(120, 0, 129, 9, C.T_UNKNOWN)
set_rect(130, 0, 139, 9, C.T_DEEPSEA)
local function peek(mx, my) return terrain[K(mx, my)] or C.T_GRASS end
local deep = {}
for k, tt in pairs(terrain) do if tt == C.T_DEEPSEA then deep[k] = true end end

print("1. flood fill")
do
  local outer = LB.outer_mask(deep, 400)
  check("border sea is outer", outer[K(0, 0)] and outer[K(19, 128)] and outer[K(5, 255)], outer[K(19, 128)])
  check("small inner lake is not outer", not outer[K(101, 101)], outer[K(101, 101)])
  check("500-tile inner sea is outer", outer[K(150, 150)] and outer[K(174, 169)], outer[K(160, 160)])
  check("300-tile inner sea is not outer", not outer[K(70, 207)], outer[K(70, 207)])
  check("unknown tiles are not sea", not outer[K(125, 5)], outer[K(125, 5)])
  check("sea on row 0 behind unknown tiles is outer", outer[K(135, 5)], outer[K(135, 5)])
  local n = 0
  for _ in pairs(outer) do n = n + 1 end
  check("outer count = 20*256 + 500 + 100", n == 20 * 256 + 500 + 100, n)
  -- small budget per step (many slices) gives the same mask
  local job = { deep = deep, min_comp = 400, k = 0, outer = {}, seen = {} }
  local steps = 0
  while not LB._fill_step(job, 97) do steps = steps + 1 end
  local same = true
  for k in pairs(outer) do if not job.outer[k] then same = false end end
  for k in pairs(job.outer) do if not outer[k] then same = false end end
  check("sliced fill (97 per step) = plain fill", same and steps > 100, steps)
end

print("2. sliced scan + fill driver")
do
  LB.reset()
  local t = 1000
  check("no mask before the first slice", LB.sea.outer == nil, LB.sea.outer)
  check("sea term 0 while no mask", LB.sea_share(10, 10) == nil, LB.sea_share(10, 10))
  local ticks = 0
  while not LB.sea.outer and ticks < 1000 do LB.sea_step(t, peek); t = t + 1; ticks = ticks + 1 end
  check("mask ready after the sliced job", LB.sea.outer ~= nil, ticks)
  check("job took more than 32 ticks (32 scan + fill)", ticks > 32, ticks)
  check("sliced mask: lake not outer, big sea outer",
        not LB.sea.outer[K(101, 101)] and LB.sea.outer[K(160, 160)], ticks)
  local m1 = LB.sea.outer
  -- nothing happens before the rescan tick
  for _ = 1, 400 do LB.sea_step(t, peek); t = t + 1 end
  check("no rescan inside 500 ticks", LB.sea.job == nil, LB.sea.job)
  -- rescan with the same count: mask kept
  for _ = 1, 200 do LB.sea_step(t, peek); t = t + 1 end
  check("same deep-sea count: same mask table", LB.sea.outer == m1, LB.sea.outer)
  -- grow the mid inner sea to 20x25 = 500 tiles: next rebuild makes it outer
  set_rect(60, 200, 79, 224, C.T_DEEPSEA)
  local guard = 0
  while LB.sea.outer == m1 and guard < 2000 do LB.sea_step(t, peek); t = t + 1; guard = guard + 1 end
  check("count changed: mask rebuilt", LB.sea.outer ~= m1, guard)
  check("grown inner sea is now outer", LB.sea.outer[K(70, 207)], LB.sea.outer[K(70, 207)])
  set_rect(60, 215, 79, 224, C.T_GRASS)
end

print("3. share and sea penalty")
do
  check("share 0.25 -> 0", LB.sea_pen_from_share(0.25) == 0, LB.sea_pen_from_share(0.25))
  check("share 0.10 -> 0", LB.sea_pen_from_share(0.10) == 0, LB.sea_pen_from_share(0.10))
  check("share 1.0 -> 60", near(LB.sea_pen_from_share(1.0), 60), LB.sea_pen_from_share(1.0))
  check("share 0.625 -> 30", near(LB.sea_pen_from_share(0.625), 30), LB.sea_pen_from_share(0.625))
  check("share nil -> 0", LB.sea_pen_from_share(nil) == 0, 0)
  check("disc inside the border sea: share 1", near(LB.sea_share(9, 128), 1), LB.sea_share(9, 128))
  check("corner disc (clipped to the map): share 1", near(LB.sea_share(0, 0), 1), LB.sea_share(0, 0))
  check("far inland: share 0", LB.sea_share(220, 60) == 0, LB.sea_share(220, 60))
  check("small lake gives no share", LB.sea_share(101, 101) == 0, LB.sea_share(101, 101))
  -- (27,128): disc columns 19..35 -> sea columns 19 only (dx = -8: 1 tile)
  local s = LB.sea_share(27, 128)
  check("edge-of-sea share = 1/197", near(s, 1 / 197), s)
  check("memo: same value again", LB.sea_share(27, 128) == s, LB.sea_share(27, 128))
  -- cell(): sea only, no tanks, no pills, no bases
  local ctx = { now = 0, dead = nil, px = {}, py = {}, bx = {}, by = {} }
  local e, f, sp, sum = LB.cell(ctx, 9, 128)
  check("cell in the sea: sea -60, sum -60", near(sp, -60) and near(sum, -60) and e == 0 and f == 0, sp)
  ctx.bx[1], ctx.by[1] = 12, 133   -- d = sqrt(9 + 25) < 8
  e, f, sp, sum = LB.cell(ctx, 9, 128)
  check("friendly base within 8: sea waived", sp == 0 and sum == 0, sp)
  ctx.bx[1], ctx.by[1] = 9, 137    -- d = 9
  e, f, sp, sum = LB.cell(ctx, 9, 128)
  check("friendly base at 9: no waiver", near(sp, -60), sp)
end

print("4. enemy memory")
do
  LB.reset()
  local dead = {}
  LB.observe({ { id = 3, mx = 100, my = 100 } }, dead, 0)
  check("age 0, d 0: 60", near(LB.enemy_pen(100, 100, 0, dead), 60), LB.enemy_pen(100, 100, 0, dead))
  local p = LB.enemy_pen(104, 100, 750, dead)
  check("d 4, age 750: 60 x 5/9 x 1/2", near(p, 60 * (5 / 9) * 0.5), p)
  check("d 9 (> radius 8): 0", LB.enemy_pen(109, 100, 0, dead) == 0, LB.enemy_pen(109, 100, 0, dead))
  local p8 = LB.enemy_pen(100, 108, 0, dead)
  check("d 8: 60 x 1/9", near(p8, 60 / 9), p8)
  LB.observe({}, dead, 1499)
  check("kept at age 1499", LB.enm[3] ~= nil, LB.enm[3])
  LB.observe({}, dead, 1500)
  check("dropped at age 1500", LB.enm[3] == nil, LB.enm[3])
  -- seen again, moved: last seen spot follows
  LB.observe({ { id = 3, mx = 50, my = 50 } }, dead, 2000)
  LB.observe({ { id = 3, mx = 52, my = 50 } }, dead, 2001)
  check("last seen spot updated", LB.enm[3].mx == 52 and LB.enm[3].t == 2001, LB.enm[3].mx)
  -- death after the sighting drops it
  dead[3] = 2005
  LB.observe({}, dead, 2006)
  check("dropped on tank_dead_at after the sighting", LB.enm[3] == nil, LB.enm[3])
  -- an old death does not drop a new sighting
  LB.observe({ { id = 3, mx = 60, my = 60 } }, dead, 2100)
  LB.observe({}, dead, 2101)
  check("death before the sighting keeps it", LB.enm[3] ~= nil, LB.enm[3])
  -- no id: ignored
  LB.observe({ { mx = 1, my = 1 } }, dead, 2102)
  local n = 0 for _ in pairs(LB.enm) do n = n + 1 end
  check("tank with no id not remembered", n == 1, n)
  -- cap: three tanks on one tile = 180 -> 100
  LB.reset()
  LB.observe({ { id = 1, mx = 30, my = 30 }, { id = 2, mx = 30, my = 30 },
               { id = 4, mx = 30, my = 30 } }, {}, 0)
  check("enm capped at 100", LB.enemy_pen(30, 30, 0, {}) == 100, LB.enemy_pen(30, 30, 0, {}))
end

print("5. fcov and the combined cap")
do
  -- sea mask still from part 2 (reset above cleared it): rebuild directly
  LB.sea.outer = LB.outer_mask(deep, 400)
  LB.sea.share = {}
  local ctx = { now = 0, dead = {}, px = { 30, 33, 28, 60 }, py = { 34, 30, 30, 60 }, bx = {}, by = {} }
  local e, f = LB.cell(ctx, 30, 30)
  check("3 pills in range, cap 2: fcov +100", f == 100, f)
  ctx.px, ctx.py = { 30 }, { 38 }
  e, f = LB.cell(ctx, 30, 30)
  check("pill at exactly 8: counted", f == 50, f)
  ctx.px, ctx.py = { 36 }, { 36 }   -- d = 8.49
  e, f = LB.cell(ctx, 30, 30)
  check("pill at 8.49: not counted", f == 0, f)
  -- enm 100 (capped) + sea 60 -> cap 120: sea becomes 20
  LB.observe({ { id = 1, mx = 9, my = 128 }, { id = 2, mx = 9, my = 128 } }, {}, 0)
  ctx.px, ctx.py = {}, {}
  local enm, fc, sp, sum = LB.cell(ctx, 9, 128)
  check("combined cap: enm -100, sea -20, sum -120",
        enm == -100 and near(sp, -20) and near(sum, -120), string.format("%s %s %s", enm, sp, sum))
end

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
