-- =========================================================================
-- test_pill_left_square.lua -- standalone tests for a pill that is no longer
-- on the square the bot remembers it on.
--
-- A pill can be picked up and put down again where the bot cannot see it.
-- The bot is not told where it went. Two things tell it the pill has left:
--   * the square is in the bot's view and the engine does not list a pill
--     on it (info.objects holds every pill on the map inside the view);
--   * a pill update event carries the square with bit 0x40 of the flags
--     byte set, which means the pill is on the map and has left that square.
-- Either way world.lua drops the record, so the pill is one the bot has not
-- seen, and it gets a record again at the next sighting.
--
-- Checks:
--   * a pill missing from a square in view is dropped, with its tile index;
--   * one outside the view, on the view's last column, carried, or checked
--     with no view in the info or while the tank is dead, is kept;
--   * an event with bit 0x40 drops the record and never creates one;
--   * an ally's report from before the record was dropped does not bring the
--     old square back, and a later one is taken;
--   * an ally's report of a different square is taken whatever its tick;
--   * an event with bit 0x40 leaves alone a record an ally has since put on
--     another square;
--   * a record on a square an ally reported is kept while that square is in
--     view and unlisted, until C.PILL_ALLY_VIEW_GRACE thinks have passed;
--   * the pill is seen again on its new square.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_pill_left_square.lua
-- or with any lua on PATH.
-- =========================================================================

package.path = "./?.lua;" .. package.path

-- The engine constants world.lua reads as globals (braincore.c sets them).
OBJECT_TANK, OBJECT_SHOT, OBJECT_PILLBOX, OBJECT_REFBASE = 0, 1, 2, 3
OBJECT_HOSTILE, OBJECT_NEUTRAL = 1, 2
NEUTRAL_PLAYER = 0xFF
EVENT_PILL_CAPTURED, EVENT_BASE_CAPTURED, EVENT_TANK_KILLED = 1, 2, 3
EVENT_PILL_UPDATE, EVENT_BASE_UPDATE, EVENT_BASE_STOCK = 5, 6, 7
EVENT_PLAYER_LEAVE, EVENT_LGM_LOST = 8, 10

local W = require("world")

-- The flags byte of a pill update event (src/bolo/internal/pillbox.h).
local PILL_IN_TANK, PILL_POS_CURRENT, PILL_POS_LEFT = 0x10, 0x20, 0x40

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

local function new_world()
  local world = { pills = {}, bases = {} }
  W.reset(world)
  return world
end

-- One map object as the engine hands it over: world units, 256 to a square.
local function obj(kind, id, mx, my, health, info_bits)
  return { type = kind, idnum = id, x = mx * 256 + 128, y = my * 256 + 128,
           direction = health, info = info_bits or OBJECT_NEUTRAL }
end

-- An info with the tank's 29 by 29 view starting at (left, top). The engine
-- lists the pills on squares left..left+29 across and top..top+29 down.
local function info_view(objects, left, top)
  return { objects = objects, events = {}, player_number = 0, allies = 0,
           pills_on_map = 3, bases_on_map = 0,
           view_left = left, view_top = top, view_width = 29, view_height = 29 }
end

local function info_no_view(objects)
  return { objects = objects, events = {}, player_number = 0, allies = 0,
           pills_on_map = 3, bases_on_map = 0 }
end

local function pill_event(world, tick, idx, mx, my, flags, armour)
  local info = info_no_view({})
  info.events = {
    { type = EVENT_PILL_UPDATE,
      data = { idx, mx, my, NEUTRAL_PLAYER, flags, armour or 15 } },
  }
  W.process_events(world, info, { tick = tick })
end

-- Pill 0 on (40,40) and pill 1 on (90,90), both seen on tick 1.
local function seeded()
  local world = new_world()
  W.update(world, info_no_view({
    obj(OBJECT_PILLBOX, 0, 40, 40, 15), obj(OBJECT_PILLBOX, 1, 90, 90, 15),
  }), 1)
  return world
end

print("a pill missing from a square in view is dropped")
do
  local world = seeded()
  check("both pills known", world.pills[0] and world.pills[1])
  -- Tick 2: the view covers (40,40) and the engine lists no pill there.
  W.update(world, info_view({}, 30, 30), 2)
  check("pill 0 dropped", world.pills[0] == nil, world.pills[0])
  check("pill 0 tile index dropped", W.pill_at(world, 40, 40) == nil)
  check("pill 1 (out of view) kept", world.pills[1] ~= nil)
  check("pill 1 tile index kept", W.pill_at(world, 90, 90) ~= nil)
end

print("a pill the engine lists is kept")
do
  local world = seeded()
  W.update(world, info_view({ obj(OBJECT_PILLBOX, 0, 40, 40, 12) }, 30, 30), 2)
  check("pill 0 kept", world.pills[0] ~= nil)
  check("pill 0 armour taken from the sighting", world.pills[0] and world.pills[0].health == 12)
  -- And dropped on the first think it is missing.
  W.update(world, info_view({}, 30, 30), 3)
  check("pill 0 dropped the think after", world.pills[0] == nil, world.pills[0])
end

print("nothing is dropped without a view, or while dead")
do
  local world = seeded()
  W.update(world, info_no_view({}), 2)
  check("pill 0 kept with no view in the info", world.pills[0] ~= nil)
  local dead = info_view({}, 30, 30)
  dead.dead = true
  W.update(world, dead, 3)
  check("pill 0 kept while the tank is dead", world.pills[0] ~= nil)
end

print("the view's edges")
do
  -- View 30..58 across. The engine also lists column 59; this check stops at
  -- 58, so a pill on 59 is never dropped by it.
  local world = new_world()
  W.update(world, info_no_view({
    obj(OBJECT_PILLBOX, 0, 58, 40, 15), obj(OBJECT_PILLBOX, 1, 59, 40, 15),
  }), 1)
  W.update(world, info_view({}, 30, 30), 2)
  check("pill on the last column checked (58) dropped", world.pills[0] == nil, world.pills[0])
  check("pill one column past it (59) kept", world.pills[1] ~= nil)

  world = new_world()
  W.update(world, info_no_view({
    obj(OBJECT_PILLBOX, 0, 30, 30, 15), obj(OBJECT_PILLBOX, 1, 29, 30, 15),
  }), 1)
  W.update(world, info_view({}, 30, 30), 2)
  check("pill on the first column (30) dropped", world.pills[0] == nil, world.pills[0])
  check("pill one column before it (29) kept", world.pills[1] ~= nil)
end

print("a carried pill is left alone")
do
  local world = seeded()
  pill_event(world, 2, 0, 40, 40, PILL_IN_TANK, 0)
  check("pill 0 recorded as carried", world.pills[0] and world.pills[0].in_tank == true)
  W.update(world, info_view({}, 30, 30), 2)
  check("carried pill 0 kept", world.pills[0] ~= nil)
end

print("an event saying the pill has left its square")
do
  local world = seeded()
  pill_event(world, 2, 0, 40, 40, PILL_POS_LEFT, 15)
  check("pill 0 dropped", world.pills[0] == nil, world.pills[0])
  check("pill 0 tile index dropped", W.pill_at(world, 40, 40) == nil)
  -- A second one, with no record to drop, must not make one.
  pill_event(world, 3, 0, 40, 40, PILL_POS_LEFT, 12)
  check("a second such event makes no record", world.pills[0] == nil, world.pills[0])
  -- An event for the same pill on the map with its square current is a
  -- sighting, and makes the record again.
  pill_event(world, 4, 0, 44, 44, PILL_POS_CURRENT, 15)
  check("an event with the current square makes the record",
        world.pills[0] and world.pills[0].mx == 44 and world.pills[0].my == 44)
end

print("an ally's older report does not bring the old square back")
do
  local world = seeded()
  W.update(world, info_view({}, 30, 30), 5)
  check("pill 0 dropped on tick 5", world.pills[0] == nil)
  W.sync_ally_world(world, {
    { kind = "p", id = 0, cls = "n", tick = 3, mx = 40, my = 40, hp = 15, intank = 0, from = 2 },
  }, 6, 0)
  check("report from tick 3 ignored", world.pills[0] == nil, world.pills[0])
  W.sync_ally_world(world, {
    { kind = "p", id = 0, cls = "n", tick = 5, mx = 40, my = 40, hp = 15, intank = 0, from = 2 },
  }, 6, 0)
  check("report from tick 5 ignored", world.pills[0] == nil, world.pills[0])
  W.sync_ally_world(world, {
    { kind = "p", id = 0, cls = "h", tick = 7, mx = 70, my = 70, hp = 15, intank = 0, from = 2 },
  }, 8, 0)
  check("report from tick 7 taken, on the new square",
        world.pills[0] and world.pills[0].mx == 70 and world.pills[0].my == 70)
  check("tile index on the new square", W.pill_at(world, 70, 70) ~= nil)
  check("no tile index on the old square", W.pill_at(world, 40, 40) == nil)
end

print("an ally's report of a different square is taken whatever its tick")
do
  local world = seeded()
  W.update(world, info_view({}, 30, 30), 200)
  check("pill 0 dropped on tick 200", world.pills[0] == nil)
  W.sync_ally_world(world, {
    { kind = "p", id = 0, cls = "h", tick = 150, mx = 90, my = 95, hp = 15, intank = 0, from = 2 },
  }, 201, 0)
  check("report from tick 150 of another square taken",
        world.pills[0] and world.pills[0].mx == 90 and world.pills[0].my == 95)
  check("tile index on the reported square", W.pill_at(world, 90, 95) ~= nil)
end

print("an event about the old square leaves an ally's newer square alone")
do
  local world = seeded()
  W.sync_ally_world(world, {
    { kind = "p", id = 0, cls = "h", tick = 50, mx = 70, my = 70, hp = 15, intank = 0, from = 2 },
  }, 51, 0)
  check("record moved to the ally's square",
        world.pills[0] and world.pills[0].mx == 70 and world.pills[0].my == 70)
  -- The pill is hit out of view: the server sends the square this bot was
  -- last given, (40,40), with the bit that says the pill has left it.
  pill_event(world, 60, 0, 40, 40, PILL_POS_LEFT, 14)
  check("record still on the ally's square",
        world.pills[0] and world.pills[0].mx == 70 and world.pills[0].my == 70)
  check("tile index still on the ally's square", W.pill_at(world, 70, 70) ~= nil)
  check("no tile index on the old square", W.pill_at(world, 40, 40) == nil)
  -- The same event about the square the record is on drops it.
  pill_event(world, 61, 0, 70, 70, PILL_POS_LEFT, 14)
  check("an event about the record's own square drops it", world.pills[0] == nil, world.pills[0])
end

print("a square an ally reported is given time to be listed")
do
  local grace = require("constants").PILL_ALLY_VIEW_GRACE
  local world = new_world()
  W.update(world, info_no_view({}), 9)
  W.sync_ally_world(world, {
    { kind = "p", id = 0, cls = "h", tick = 10, mx = 40, my = 40, hp = 15, intank = 0, from = 2 },
  }, 11, 0)
  -- In view from tick 12 and not listed: the bot's own game state has not
  -- been sent the square yet.
  W.update(world, info_view({}, 30, 30), 12)
  check("kept on the first think in view", world.pills[0] ~= nil)
  W.update(world, info_view({}, 30, 30), 12 + grace - 1)
  check("kept one think short of the wait", world.pills[0] ~= nil)
  W.update(world, info_view({}, 30, 30), 12 + grace)
  check("dropped when the wait is over", world.pills[0] == nil, world.pills[0])

  -- The wait starts again when the square leaves the view.
  world = new_world()
  W.sync_ally_world(world, {
    { kind = "p", id = 0, cls = "h", tick = 10, mx = 40, my = 40, hp = 15, intank = 0, from = 2 },
  }, 11, 0)
  W.update(world, info_view({}, 30, 30), 12)
  W.update(world, info_view({}, 100, 100), 20)
  W.update(world, info_view({}, 30, 30), 12 + grace)
  check("kept when the square left the view in between", world.pills[0] ~= nil)

  -- Listed inside the wait: the record becomes a first-hand one, and is
  -- dropped on the first think it is missing after that.
  world = new_world()
  W.sync_ally_world(world, {
    { kind = "p", id = 0, cls = "h", tick = 10, mx = 40, my = 40, hp = 15, intank = 0, from = 2 },
  }, 11, 0)
  W.update(world, info_view({}, 30, 30), 12)
  W.update(world, info_view({ obj(OBJECT_PILLBOX, 0, 40, 40, 15) }, 30, 30), 13)
  check("kept once listed", world.pills[0] ~= nil)
  W.update(world, info_view({}, 30, 30), 14)
  check("dropped the think after it stops being listed", world.pills[0] == nil, world.pills[0])
end

print("the pill is seen again on its new square")
do
  local world = seeded()
  W.update(world, info_view({}, 30, 30), 2)
  check("pill 0 dropped", world.pills[0] == nil)
  W.update(world, info_view({ obj(OBJECT_PILLBOX, 0, 50, 50, 15) }, 30, 30), 3)
  check("pill 0 back on (50,50)", world.pills[0] and world.pills[0].mx == 50)
  check("tile index on (50,50)", W.pill_at(world, 50, 50) ~= nil)
end

print("a new game forgets what was dropped")
do
  local world = seeded()
  W.update(world, info_view({}, 30, 30), 500)
  W.reset(world)
  world.pills = {}
  W.sync_ally_world(world, {
    { kind = "p", id = 0, cls = "n", tick = 3, mx = 40, my = 40, hp = 15, intank = 0, from = 2 },
  }, 4, 0)
  check("an early report in the next game is taken", world.pills[0] ~= nil)
end

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
