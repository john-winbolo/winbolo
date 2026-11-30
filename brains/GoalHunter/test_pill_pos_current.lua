-- =========================================================================
-- test_pill_pos_current.lua -- standalone tests for bit 0x20 of the pill
-- update flags byte (PILL_POS_CURRENT, pillbox.h).
--
-- The server tells a player the square of a pill only while that player can
-- see it. An update for a pill out of view carries the last square the player
-- was given, with 0x20 clear. Owner, armour and the in-tank bit (0x10) are
-- real. When such an update says a pill we held as carried is out of the tank,
-- the pill was put down somewhere we were not told about.
--
-- The case: player 3 put pill 12 down at (101,127) on tick 9288. Player 2 was
-- out of view and got ev10[12,130,139,3,0,15]: the old square, 0x20 clear.
-- It used to record a friendly pill at (130,139), relay it to allies as
-- first-hand, and refuse player 3's true record on the equal tick.
--
-- Checks:
--   * 0x20 clear on a carried pill: no square, off the tile index, not
--     relayed, a stale carry advert does not put it back in the tank;
--   * an ally's record with the true square fills it on an equal tick, and
--     an ally's record from before the drop does not;
--   * 0x20 set, the object scan, or an in-tank update give the square back;
--   * 0x20 set and in-tank updates behave as before;
--   * a normal update for an unmoved pill out of view keeps its square.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_pill_pos_current.lua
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
EVENT_SOUND_SHOOT = 16

local W = require("world")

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

local IN_TANK, POS_CURRENT = 0x10, 0x20
local ME, ALLY = 2, 3

local function new_world()
  local world = { pills = {}, bases = {} }
  W.reset(world)
  return world
end

local function info_with(objects, events)
  return { objects = objects or {}, events = events or {},
           player_number = ME, allies = 0 }
end

-- Player 2 is allied with player 3 (bit n = player n).
local function ally_info(objects, events)
  local i = info_with(objects, events)
  i.allies = 2 ^ ALLY
  return i
end

-- One pill update event: [pillIndex, x, y, owner, pillFlags, armour].
local function pill_ev(id, mx, my, owner, flags, armour)
  return { type = EVENT_PILL_UPDATE, data = { id, mx, my, owner, flags, armour } }
end

local function events(world, tick, ...)
  W.process_events(world, ally_info(nil, { ... }), { tick = tick })
end

local function obj(id, mx, my, health)
  return { type = OBJECT_PILLBOX, idnum = id, x = mx * 256 + 128, y = my * 256 + 128,
           direction = health, info = 0 }
end

-- Player 2's view before the drop: pill 12 in player 3's tank, known only
-- from player 3's carry advert.
local function carried_by_ally(tick)
  local world = new_world()
  W.sync_ally_carried(world, { [12] = ALLY }, tick)
  return world
end

local function relayed(world, now)
  world._kw_dirty = nil
  W.collect_kw_changes(world, now)
  return world._kw_dirty and world._kw_dirty["p12"]
end

print("pill 12: put down out of view (0x20 clear)")
do
  local world = carried_by_ally(9280)
  check("before: carried by the ally", world.pills[12] and world.pills[12].in_tank)
  events(world, 9288, pill_ev(12, 130, 139, ALLY, 0, 15))
  local u = world.pills_unk and world.pills_unk[12]
  check("not in world.pills", world.pills[12] == nil, world.pills[12])
  check("held without a square", u and u.pos_unknown == true)
  check("square lost on tick 9288", u and u.pos_unknown_tick == 9288, u and u.pos_unknown_tick)
  check("owner and armour kept", u and u.owner == "friendly" and u.health == 15 and u.owner_player == ALLY)
  check("out of the tank", u and u.in_tank == false and not u._synth_carry)
  check("not on the tile index at the old square", W.pill_at(world, 130, 139) == nil)
  check("not relayed first-hand", relayed(world, 9288) == nil)
  world._kw_dirty = nil
  W.kw_queue_all(world)
  check("not in a resync dump", world._kw_dirty["p12"] == nil)

  -- Player 3's carry advert has no tick and can still name pill 12.
  W.sync_ally_carried(world, { [12] = ALLY }, 9288)
  check("stale carry advert does not put it back in the tank",
        world.pills[12] == nil and world.pills_unk[12] ~= nil)
  W.sync_ally_carried(world, {}, 9289)
  check("advert ending does not drop the record", world.pills_unk[12] ~= nil)

  -- A second update without the square changes nothing about the square.
  events(world, 9290, pill_ev(12, 130, 139, ALLY, 0, 14))
  check("later 0x20-clear update: still no square, armour updated",
        world.pills[12] == nil and world.pills_unk[12].health == 14)

  -- Player 3's own record, same tick as the drop.
  W.sync_ally_world(world, {
    { kind = "p", id = 12, cls = "f", tick = 9288, mx = 101, my = 127, hp = 15, intank = 0, from = ALLY },
  }, 9296, ME)
  local p = world.pills[12]
  check("ally record on an equal tick fills the square", p and p.mx == 101 and p.my == 127)
  check("no longer held without a square", world.pills_unk[12] == nil and p and not p.pos_unknown)
  check("on the tile index at the true square", W.pill_at(world, 101, 127) == p)
  check("deployed and friendly", p and p.in_tank == false and p.owner == "friendly")
  check("not relayed again (ally data)", relayed(world, 9296) == nil)
end

print("ally record from before the drop does not fill the square")
do
  local world = carried_by_ally(9280)
  events(world, 9288, pill_ev(12, 130, 139, ALLY, 0, 15))
  W.sync_ally_world(world, {
    { kind = "p", id = 12, cls = "f", tick = 9287, mx = 130, my = 139, hp = 15, intank = 0, from = 1 },
  }, 9290, ME)
  check("older record skipped", world.pills[12] == nil and world.pills_unk[12] ~= nil)
  check("still not on the tile index", W.pill_at(world, 130, 139) == nil)
end

print("0x20 set: behaves as before")
do
  local world = carried_by_ally(9280)
  events(world, 9288, pill_ev(12, 101, 127, ALLY, POS_CURRENT, 15))
  local p = world.pills[12]
  check("square taken", p and p.mx == 101 and p.my == 127)
  check("last_seen moved", p and p.last_seen == 9288)
  check("placement stamped", p and p.placed_tick == 9288)
  check("on the tile index", W.pill_at(world, 101, 127) == p)
  check("synth carry cleared", p and not p._synth_carry and not p.in_tank)
  check("no record without a square", world.pills_unk[12] == nil)
  local r = relayed(world, 9288)
  check("relayed first-hand with the true square", r and r.mx == 101 and r.my == 127)
end

print("0x20 set after the square was lost gives it back")
do
  local world = carried_by_ally(9280)
  events(world, 9288, pill_ev(12, 130, 139, ALLY, 0, 15))
  events(world, 9300, pill_ev(12, 101, 127, ALLY, POS_CURRENT, 15))
  local p = world.pills[12]
  check("back in world.pills at the sent square", p and p.mx == 101 and p.my == 127)
  check("no longer held without a square", world.pills_unk[12] == nil and not p.pos_unknown)
  check("on the tile index", W.pill_at(world, 101, 127) == p)
  check("last_seen moved", p and p.last_seen == 9300)
end

print("object scan seeing it gives the square back")
do
  local world = carried_by_ally(9280)
  events(world, 9288, pill_ev(12, 130, 139, ALLY, 0, 15))
  W.update(world, ally_info({ obj(12, 101, 127, 15) }), 9301)
  local p = world.pills[12]
  check("back in world.pills at the seen square", p and p.mx == 101 and p.my == 127)
  check("no longer held without a square", world.pills_unk[12] == nil and not p.pos_unknown)
  check("on the tile index", W.pill_at(world, 101, 127) == p)
end

print("in-tank update: behaves as before")
do
  -- A deployed pill we can see, then picked up out of view by player 3.
  local world = new_world()
  W.update(world, ally_info({ obj(12, 130, 139, 15) }), 100)
  check("seen deployed", world.pills[12] and W.pill_at(world, 130, 139) == world.pills[12])
  events(world, 200, pill_ev(12, 130, 139, ALLY, IN_TANK, 15))
  local p = world.pills[12]
  check("in the tank", p and p.in_tank == true and p.owner == "allied")
  check("last_seen moved", p and p.last_seen == 200)
  check("off the tile index", W.pill_at(world, 130, 139) == nil)
  check("not held without a square", world.pills_unk[12] == nil)

  -- Re-picked after the square was lost: back in world.pills, in the tank.
  events(world, 300, pill_ev(12, 130, 139, ALLY, 0, 15))
  check("put down out of view: no square", world.pills[12] == nil and world.pills_unk[12] ~= nil)
  events(world, 400, pill_ev(12, 130, 139, ALLY, IN_TANK, 15))
  p = world.pills[12]
  check("picked up again: back in world.pills in the tank", p and p.in_tank == true and world.pills_unk[12] == nil)
  check("still off the tile index", W.pill_at(world, 130, 139) == nil)
end

print("unmoved pill out of view keeps its square (0x20 clear, never carried)")
do
  local world = new_world()
  W.update(world, ally_info({ obj(5, 40, 40, 15) }), 100)
  -- Out of view; an enemy shoots it. Same square as we hold, 0x20 clear.
  events(world, 150, pill_ev(5, 40, 40, 7, 0, 12))
  local p = world.pills[5]
  check("still in world.pills", p ~= nil and world.pills_unk[5] == nil)
  check("square kept", p and p.mx == 40 and p.my == 40)
  check("still on the tile index", W.pill_at(world, 40, 40) == p)
  check("armour and owner updated", p and p.health == 12 and p.owner == "hostile")
  check("last_seen not moved (no sighting)", p and p.last_seen == 100, p and p.last_seen)
  -- A different square in the update is not news either: keep ours.
  events(world, 160, pill_ev(5, 44, 44, 7, 0, 11))
  check("sent square ignored without 0x20", p.mx == 40 and p.my == 40 and W.pill_at(world, 40, 40) == p)
end

print("new pill first heard of without a square")
do
  local world = new_world()
  events(world, 500, pill_ev(9, 60, 60, 7, 0, 15))
  local u = world.pills_unk[9]
  check("held without a square", world.pills[9] == nil and u and u.pos_unknown)
  check("never located (tick 0)", u and u.pos_unknown_tick == 0)
  check("not on the tile index", W.pill_at(world, 60, 60) == nil)
  check("owner kept", u and u.owner == "hostile")
  -- Any ally sighting can fill a pill we never had a square for.
  W.sync_ally_world(world, {
    { kind = "p", id = 9, cls = "h", tick = 450, mx = 61, my = 62, hp = 15, intank = 0, from = ALLY },
  }, 510, ME)
  check("older ally sighting fills it", world.pills[9] and world.pills[9].mx == 61
        and W.pill_at(world, 61, 62) == world.pills[9])
end

print("older ally record does not change owner or armour from an unseen update")
do
  -- Our pill, seen at tick 100. Out of view, an enemy (player 7) takes it
  -- over at tick 200: owner changes, 0x20 clear, square unchanged.
  local world = new_world()
  W.update(world, ally_info({ obj(5, 40, 40, 15) }), 100)
  events(world, 200, pill_ev(5, 40, 40, 7, 0, 9))
  local p = world.pills[5]
  check("owner change taken", p and p.owner == "hostile" and p.health == 9)
  check("info_tick moved, last_seen not", p and p.info_tick == 200 and p.last_seen == 100)
  -- An ally saw it at tick 150, before the change: still ours, full armour.
  W.sync_ally_world(world, {
    { kind = "p", id = 5, cls = "f", tick = 150, mx = 40, my = 40, hp = 15, intank = 0, from = ALLY },
  }, 210, ME)
  check("older ally record keeps the new owner", p.owner == "hostile", p.owner)
  check("older ally record keeps the new armour", p.health == 9, p.health)
  check("older ally record still gives last_seen", p.last_seen == 150, p.last_seen)
  -- An ally saw it at tick 250, after the change.
  W.sync_ally_world(world, {
    { kind = "p", id = 5, cls = "n", tick = 250, mx = 40, my = 40, hp = 0, intank = 0, from = ALLY },
  }, 260, ME)
  check("newer ally record updates owner", p.owner == "neutral", p.owner)
  check("newer ally record updates armour", p.health == 0, p.health)
end

print("older ally record moves the square but not owner or armour (only armour changed)")
do
  local world = new_world()
  W.update(world, ally_info({ obj(5, 40, 40, 15) }), 100)
  events(world, 200, pill_ev(5, 40, 40, ME, 0, 6))
  local p = world.pills[5]
  W.sync_ally_world(world, {
    { kind = "p", id = 5, cls = "f", tick = 150, mx = 41, my = 40, hp = 15, intank = 0, from = ALLY },
  }, 210, ME)
  check("square from the ally record", p.mx == 41 and W.pill_at(world, 41, 40) == p)
  check("armour kept", p.health == 6, p.health)
end

print("held without a square: older ally record fills the square, not owner or armour")
do
  local world = carried_by_ally(9280)
  events(world, 9288, pill_ev(12, 130, 139, ALLY, 0, 15))
  -- Later unseen update: player 7 now owns it, armour 4.
  events(world, 9300, pill_ev(12, 130, 139, 7, 0, 4))
  W.sync_ally_world(world, {
    { kind = "p", id = 12, cls = "f", tick = 9290, mx = 101, my = 127, hp = 15, intank = 0, from = ALLY },
  }, 9305, ME)
  local p = world.pills[12]
  check("square filled", p and p.mx == 101 and p.my == 127)
  check("owner kept", p and p.owner == "hostile", p and p.owner)
  check("armour kept", p and p.health == 4, p and p.health)
end

-- run_c15 beside_n: a pill's shot heard (EVENT_SOUND_SHOOT, firing player
-- 255) stamps p._heard_fire, the tick quick_repair.pill_next_fire starts
-- its reload from. The bot uses only what a human hears: the pan and the
-- distance band from its tank. The pill is known only when one live pill
-- gives that pan and band.
print("heard pill fire")
do
  -- pos: the lobby's positional sound option (info.gameinfo); on unless
  -- false is given. ev is written with the sound's square; it is sent in
  -- the server's form, as to every player: the pan (a signed byte) and
  -- the band from the tank (W.heard_square gives the numbers soundPickOffer
  -- does), and no event at all out of range or with no tank.
  local function heard(world, tick, ev, tank, pos)
    local i = ally_info(nil, {})
    if tank then i.tankx, i.tanky = tank[1] * 256 + 128, tank[2] * 256 + 128 end
    i.gameinfo = { positional_sound = pos ~= false }
    local pan, band = W.heard_square(i, ev.data[2], ev.data[3])
    if pan then
      i.events = { { type = ev.type, data = { ev.data[1], pan % 256, band, ev.data[4] } } }
    end
    W.process_events(world, i, { tick = tick })
  end
  local TANK = { 120, 118 }
  check("pan/band 6 squares east", select(1, W.sound_pan_dist(120, 118, 126, 118)) == 6
        and select(2, W.sound_pan_dist(120, 118, 126, 118)) == 10)
  check("pan cut towards zero west", W.sound_pan_dist(120, 118, 117, 118) == -2)
  check("pan clamps at 8, band 39 far", W.sound_pan_dist(100, 100, 138, 100) == 8
        and select(2, W.sound_pan_dist(100, 100, 138, 100)) == 39)
  check("out of range at 40", W.sound_pan_dist(100, 100, 140, 100) == nil)
  -- The event form every player gets: d[2] the pan as a signed byte, d[3]
  -- the band.
  local ti = { tankx = 120 * 256, tanky = 118 * 256 }
  check("heard_pan_dist: byte 250 is pan -6", select(1, W.heard_pan_dist(ti, { 1, 250, 10, 255 })) == -6
        and select(2, W.heard_pan_dist(ti, { 1, 250, 10, 255 })) == 10)
  check("heard_pan_dist: byte 6 is pan 6", W.heard_pan_dist(ti, { 1, 6, 5, 255 }) == 6)
  check("heard_pan_dist: no tank, nothing", W.heard_pan_dist({ dead = true }, { 1, 6, 5, 255 }) == nil)
  local world = new_world()
  events(world, 700, pill_ev(1, 126, 118, 0xFF, POS_CURRENT, 6))
  local p = world.pills[1]
  check("pill on its square", p and p.mx == 126 and p.my == 118)
  heard(world, 782, { type = EVENT_SOUND_SHOOT, data = { 1, 126, 118, 255 } }, TANK)
  check("shot heard at 782", p and p._heard_fire == 782, p and p._heard_fire)
  heard(world, 783, { type = EVENT_SOUND_SHOOT, data = { 1, 126, 118, 2 } }, TANK)
  check("a tank's shot is not the pill's", p and p._heard_fire == 782,
        p and p._heard_fire)
  heard(world, 784, { type = EVENT_SOUND_SHOOT, data = { 1, 125, 118, 255 } }, TANK)
  check("a shot with another pan is not this pill's", p and p._heard_fire == 782,
        p and p._heard_fire)
  heard(world, 785, { type = EVENT_SOUND_SHOOT, data = { 1, 126, 118, 255 } }, nil)
  check("no tank place: nothing heard", p and p._heard_fire == 782, p and p._heard_fire)
  -- A second pill one square further east has the same pan and band: a
  -- human cannot tell which one fired, so neither is marked.
  events(world, 786, pill_ev(2, 127, 118, 0xFF, POS_CURRENT, 6))
  local p2 = world.pills[2]
  heard(world, 790, { type = EVENT_SOUND_SHOOT, data = { 1, 126, 118, 255 } }, TANK)
  check("two pills, same pan and band: first not marked", p and p._heard_fire == 782,
        p and p._heard_fire)
  check("two pills, same pan and band: second not marked", p2 and p2._heard_fire == nil,
        p2 and p2._heard_fire)

  -- Positional sound off: a human hears only near (15 squares or less on
  -- the larger axis) or far, centred. Pill 1 at 6 east and pill 3 at 9
  -- west, 4 north are both near: no pill is marked. Alone, pill 1 is.
  check("heard_square, off: near is pan 0 band 15",
        select(1, W.heard_square({ tankx = 120 * 256, tanky = 118 * 256, gameinfo = {} }, 126, 118)) == 0
        and select(2, W.heard_square({ tankx = 120 * 256, tanky = 118 * 256, gameinfo = {} }, 126, 118)) == 15)
  check("heard_square, off: far is band 39",
        select(2, W.heard_square({ tankx = 120 * 256, tanky = 118 * 256 }, 140, 118)) == 39)
  local w2 = new_world()
  events(w2, 700, pill_ev(1, 126, 118, 0xFF, POS_CURRENT, 6))
  events(w2, 700, pill_ev(3, 111, 114, 0xFF, POS_CURRENT, 6))
  local q1, q3 = w2.pills[1], w2.pills[3]
  heard(w2, 800, { type = EVENT_SOUND_SHOOT, data = { 1, 126, 118, 255 } }, TANK, false)
  check("off: two near pills, neither marked", q1 and q1._heard_fire == nil and q3 and q3._heard_fire == nil,
        tostring(q1 and q1._heard_fire) .. " " .. tostring(q3 and q3._heard_fire))
  heard(w2, 801, { type = EVENT_SOUND_SHOOT, data = { 1, 126, 118, 255 } }, TANK, true)
  check("on: the same shot has pan 6, band 10: pill 1 only", q1 and q1._heard_fire == 801
        and q3._heard_fire == nil, tostring(q1 and q1._heard_fire))
  local w3 = new_world()
  events(w3, 700, pill_ev(1, 126, 118, 0xFF, POS_CURRENT, 6))
  local r1 = w3.pills[1]
  heard(w3, 802, { type = EVENT_SOUND_SHOOT, data = { 1, 126, 118, 255 } }, TANK, false)
  check("off: one near pill, marked", r1 and r1._heard_fire == 802, r1 and r1._heard_fire)
  heard(w3, 803, { type = EVENT_SOUND_SHOOT, data = { 1, 150, 118, 255 } }, TANK, false)
  check("off: a far shot is not the near pill's", r1 and r1._heard_fire == 802, r1 and r1._heard_fire)

  -- A live pill whose square the bot does not know (world.pills_unk) can
  -- be the one that fired: no pill is marked. A dead one cannot fire.
  w3.pills_unk = { [9] = { health = 0, pos_unknown = true } }
  heard(w3, 804, { type = EVENT_SOUND_SHOOT, data = { 1, 126, 118, 255 } }, TANK)
  check("a dead pill out of view does not stop the mark", r1 and r1._heard_fire == 804, r1 and r1._heard_fire)
  w3.pills_unk[9].health = 5
  heard(w3, 805, { type = EVENT_SOUND_SHOOT, data = { 1, 126, 118, 255 } }, TANK)
  check("a live pill with no known square: not marked", r1 and r1._heard_fire == 804, r1 and r1._heard_fire)
end

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
