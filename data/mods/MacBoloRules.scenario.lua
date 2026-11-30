-- =========================================================================
-- Mac Bolo Rules — a mod that plays the Mac Bolo rules WinBolo has as
-- settings, all at once.
--
-- Shell pushback. A tank a shell hits and survives slides along the
-- shell's direction of travel. WinBolo slides every tank the same
-- distance, whatever its armour. Mac Bolo pushes a weakened tank harder:
-- about 7 pixels at full armour, rising to about 14 on the last hit a tank
-- survives. tank_slide_mac turns the Mac Bolo push on. tank_slide_step is
-- then the push at full armour and tank_slide_armour_bonus the extra push
-- at zero armour, scaled by the armour missing before the hit. Both, and
-- tank_bump_decay_shift, are read per 40 ms, so a push travels
-- step * 2^shift in all, in a slide that moves every tick.
--
-- Pillbox shell cap. No more than pill_max_shells_at_tank pillbox shells
-- are in the air at any one tank. A pillbox whose nearest target already
-- has that many coming loses its shot and reloads. This part sets the
-- limit to twelve.
--
-- Tank clearance. Use the original direction-dependent tank boxes and
-- pixel nudges against solid tiles, allowing close passes beside pills.
--
-- Pillbox aiming and massage. Use Mac Bolo's integer distance and lead
-- calculation. Below one square (as its pixel distance measures it), the
-- unsigned lead wraps and the pill aims roughly 32 squares along a moving
-- tank's heading. Passing closely beside a pill can therefore evade its
-- shots. There is no heading restriction; stopping or being obstructed
-- removes the lead. Beyond that distance the same formula leads normally.
-- This overrides the older pill_massage_range/cosine approximation.
--
-- Angry pillbox fire rate. A pillbox that is hit, or whose base is shot,
-- halves the ticks between its shots. Mac Bolo floors that at 4 and fires
-- one tick after the count runs out, so an angry pillbox's fastest is a
-- shot every 5 ticks. WinBolo fires as the count runs out, and floors it
-- at pill_attack_min_ticks, 6 by default. This part sets it to 5.
--
-- Starting pillbox fire rate. A map gives each pillbox its own ticks
-- between shots, and many maps start theirs at 50 where calm is
-- pill_attack_ticks, 100. A pillbox faster than calm cools one tick every
-- pill_cooldown_ticks, so a 50 takes about the first half minute of a
-- round to get there. Mac Bolo had no lobby: the game was really running
-- while the players arrived, so the pillboxes had calmed down by
-- themselves before the real start, when the alliances were formed and
-- someone said "go". A WinBolo round starts with everyone already in it,
-- so its players meet the map's number. This part sets every pillbox the
-- map started faster than calm to one tick short of calm before the
-- round's first tick, and it cools the last tick within a second. It is
-- set one short, not to calm itself, because the cooldown the map's
-- number started is still counting and would carry a pillbox set to calm
-- one tick past it.
--
-- Base defence. When a base is shot, every allied pillbox near it gets
-- angry and fires faster. WinBolo has always counted "near" as a square:
-- up to 9 map squares away on each axis, edge included, which reaches a
-- pillbox 9 across and 9 down, about 12.7 squares off. Mac Bolo counts it
-- as a circle of radius 7 with the edge left out, so a pillbox exactly 7
-- away, or at 5 across and 5 down, stays calm.
--
-- Superbooms. A tank that dies carrying enough shells and mines goes up in
-- a big explosion, which craters a 2 x 2 block and hurts any pillbox in
-- it. WinBolo needs more than 20 shells and mines together; Mac Bolo needs
-- more than 60, three quarters of the 80 a full tank holds. This part sets
-- big_explosion_threshold to 60.
--
-- Parachute speed. A builder who dies parachutes back in, flying straight
-- at his tank. In Mac Bolo his speed depends on his heading: 1.41 to 2.5
-- world units a tick, 1.92 on average. WinBolo moves him
-- lgm_helicopter_speed a tick on every heading, 3 by default. This part
-- sets 2, which may be marginally fast: a little above Mac Bolo's average.
--
-- Builder blast. A shell or mine that goes off on open ground kills a
-- builder near it. WinBolo counts "near" as a circle of radius 144 world
-- units, edge included (it was 128, half a square, before 2.2.2).
-- Mac Bolo counts it as a box: under
-- 128 from the explosion on each axis, so it reaches further on a
-- diagonal, about 180 at the corners. This part sets lgm_blast_shape to 1,
-- the box. An explosion on a building, a half building, a pillbox or a
-- base still kills only a builder on that square, as before.
--
-- Starts. The engine tells on_choose_start which start the lobby put the
-- seat on: the start its player picked by hand, else one on the team's
-- side, else the engine's own spread of the field. That start is the
-- seat's for its first tank of the round only, so a later spawn is told
-- nothing. By default the mod hands the lobby's start straight back, so
-- the round's opening tanks go where the lobby put them, and every spawn
-- the lobby has no start for is Mac Bolo's. Turn first_start_lobby off
-- to give the opening tanks the Mac Bolo pick too.
--
-- The Mac Bolo pick looks only at starts on deep sea with no mine, going
-- round them from a random one. It takes the first with nothing near it at
-- all: no tank and no pillbox, whoever owns them. If every start has
-- something near it, it takes one with no enemy tank and no enemy pillbox
-- near it. If none is free of enemies, it takes the first usable start it
-- looked at, or the map's first start if none is usable. The engine then
-- moves the tank off the start to the nearest clear square, like Mac Bolo.
--
-- "Near" is Mac Bolo's own distance: under 16 squares for a tank and under
-- 9 for a pillbox, measured as a circle. A dead tank does not count. A dead
-- pillbox does; one being carried does not.
--
-- "Enemy" is the game's own alliances, including those made and broken in
-- play. A neutral pillbox counts as an enemy one.
--
-- Settings. The host turns each part on or off in the lobby's details
-- dialog (scenario.settings below). Every part is on by default, and plays
-- at the numbers above, which the host cannot change. Every setting is a
-- switch, which keeps the mod well under the 16 settings a script may
-- have.
--
--   pushback            Mac Bolo shell pushback (tank_slide_mac, with
--                       tank_slide_step 28, tank_slide_armour_bonus 32
--                       and tank_bump_decay_shift 2).
--   shell_cap           pillbox shell cap (pill_shell_cap, with
--                       pill_max_shells_at_tank 12).
--   tank_boxes          tank clearance (tank_collision_mac).
--   pill_aim            pillbox aiming and massage (pill_aim_mac).
--   pill_anger          angry pillbox fire rate
--                       (pill_attack_min_ticks, 5).
--   pill_calm_start     starting pillbox fire rate: every pillbox starts
--                       calm, whatever the map says.
--   base_defence        base defence circle (pill_base_defend_shape, with
--                       pill_base_defend_range 7).
--   superboom           superboom threshold
--                       (big_explosion_threshold, 60).
--   parachute           parachute speed (lgm_helicopter_speed, 2).
--   builder_blast       builder blast box (lgm_blast_shape, 1).
--   spawn_starts        the Mac Bolo start pick for spawns.
--   first_start_lobby   "Override first start to what was chosen in lobby".
--                       On (the default): a tank the lobby has a start
--                       for takes it, as above. Off: the Mac Bolo pick
--                       places the opening tanks too. Has no effect
--                       while spawn_starts is off.
--
-- A part that is off sets none of its rules: the round plays the classic
-- table there, or the value another script on the list sets. With
-- spawn_starts off, on_choose_start names no start and the engine picks
-- every start as it always does. With pill_calm_start off, on_setup
-- changes no pillbox and each starts at the map's number.
--
-- The rules table is built from the settings when the file runs, so the
-- rules are in force before the opening tanks are built and keep the list's
-- order of precedence, as a written-out table does. The lobby's script list
-- reads the file with no settings to hand, so its details dialog shows the
-- rules every part plays with on its defaults.
--
-- kind = "mod", so it leaves the win condition alone and can be added to
-- any round, beside a scenario or on its own. bound = false, so it runs
-- over whatever map is loaded.
-- =========================================================================

scenario = {
  name = "Mac Bolo Rules",
  description = "Plays the Mac Bolo shell pushback, pillbox shell cap, " ..
                "tank clearance, pillbox massage, angry pillbox fire " ..
                "rate, calm pillboxes at the start, base defence circle, " ..
                "superboom threshold, parachute speed, builder blast box " ..
                "and spawn starts. " ..
                "Each part can be turned off in the lobby.",
  api = 1,
  author = "WinBolo",
  updated = "2026-11-28T12:46Z",
  kind = "mod",
  bound = false,

  -- What the host sets in the lobby's details dialog, in the order of the
  -- parts above. The rules table below is built from these.
  settings = {
    -- Shell pushback: the Mac Bolo push, harder on a weakened tank.
    { id = "pushback", label = "Mac Bolo shell pushback", type = "bool",
      default = true },

    -- Pillbox shell cap: a pill loses its shot when its nearest target already
    -- has twelve pillbox shells coming.
    { id = "shell_cap", label = "Pillbox shell cap", type = "bool",
      default = true },

    -- Tank clearance: the Mac Bolo tank boxes against solid squares.
    { id = "tank_boxes", label = "Mac Bolo tank collision boxes",
      type = "bool", default = true },

    -- Pillbox aiming: Mac Bolo's lead, with the massage bug up close.
    { id = "pill_aim", label = "Mac Bolo pillbox aiming and massage",
      type = "bool", default = true },

    -- Angry pillbox fire rate: Mac Bolo's fastest, a shot every 5 ticks.
    { id = "pill_anger", label = "Mac Bolo angry pillbox fire rate",
      type = "bool", default = true },

    -- Starting pillbox fire rate: every pillbox starts calm, as one had
    -- become by the time a Mac Bolo game really started.
    { id = "pill_calm_start", label = "Pillboxes start calm", type = "bool",
      default = true },

    -- Base defence: a circle of radius 7 round a shot base instead of a
    -- square.
    { id = "base_defence", label = "Mac Bolo base defence circle",
      type = "bool", default = true },

    -- Superbooms: Mac Bolo's threshold, more than 60 shells and mines.
    { id = "superboom", label = "Mac Bolo superboom threshold",
      type = "bool", default = true },

    -- Parachute speed: the nearest whole number to Mac Bolo's.
    { id = "parachute", label = "Mac Bolo parachute speed",
      type = "bool", default = true },

    -- Builder blast: the Mac Bolo box round an explosion on open ground.
    { id = "builder_blast", label = "Mac Bolo builder blast box",
      type = "bool", default = true },

    -- Starts: the two-pass Mac Bolo pick for spawns.
    { id = "spawn_starts", label = "Mac Bolo spawn starts", type = "bool",
      default = true },
    -- On: a tank the lobby has a start for takes it. Off: the Mac Bolo pick
    -- places the opening tanks too. Has no effect while spawn_starts is off.
    { id = "first_start_lobby",
      label = "Override first start to what was chosen in lobby",
      type = "bool", default = true },
  },

  callbacks = {
    on_setup = "Sets each pillbox the map starts faster than calm to one tick short of calm; it is calm within a second. Pillboxes start calm off: none is changed.",
    on_choose_start = "Keeps the lobby's start for an opening tank; else Mac Bolo's pick: a start with no tank or pill near, else none of the enemy's. Spawn starts off: engine picks.",
  },
}

-- ---- Settings ------------------------------------------------------------

-- game.setting gives the host's choice for one of the settings above, or
-- its declared default. With no host behind it (the lobby's script list and
-- -validate) it gives the default, so the rules the details dialog shows
-- are the ones the defaults play.

-- Read once, when the file runs: the values are fixed for the round, and
-- the rules below have to be known before the round boots.
local PUSHBACK          = game.setting("pushback")
local SHELL_CAP         = game.setting("shell_cap")
local TANK_BOXES        = game.setting("tank_boxes")
local PILL_AIM          = game.setting("pill_aim")
local PILL_ANGER        = game.setting("pill_anger")
local PILL_CALM_START   = game.setting("pill_calm_start")
local BASE_DEFENCE      = game.setting("base_defence")
local SUPERBOOM         = game.setting("superboom")
local PARACHUTE         = game.setting("parachute")
local BUILDER_BLAST     = game.setting("builder_blast")
local SPAWN_STARTS      = game.setting("spawn_starts")
local FIRST_START_LOBBY = game.setting("first_start_lobby")

-- The round's rules, one block per part that is on. A part that is off
-- writes nothing, so the rule stays at the classic table's value or at the
-- value another script sets.
local rules = {}

if PUSHBACK then
  -- Turn the Mac Bolo push on; the classic table plays with it off.
  rules.tank_slide_mac = 1
  -- The push at full armour, in world units per 40 ms.
  rules.tank_slide_step = 28
  -- The rules' own defaults, written here so the mod says what it plays
  -- with rather than relying on them.
  rules.tank_slide_armour_bonus = 32
  rules.tank_bump_decay_shift = 2
end

if SHELL_CAP then
  -- Turn the cap on; the classic table plays with it off. Twelve is the
  -- rule's own default, written here for the same reason.
  rules.pill_shell_cap = 1
  rules.pill_max_shells_at_tank = 12
end

if TANK_BOXES then
  -- Original sprite boxes let a tank hug a pill inside its bad-lead range.
  rules.tank_collision_mac = 1
end

if PILL_AIM then
  -- Original Mac Bolo aiming, including the unsigned pill-massage bug.
  rules.pill_aim_mac = 1
end

if PILL_ANGER then
  -- Mac Bolo's fastest angry pillbox: a shot every 5 ticks.
  rules.pill_attack_min_ticks = 5
end

if BASE_DEFENCE then
  -- 1 is a circle, 0 the classic square.
  rules.pill_base_defend_shape = 1
  -- A radius, with the edge left out.
  rules.pill_base_defend_range = 7
end

if SUPERBOOM then
  -- A dying tank superbooms with more than 60 shells and mines, not 20.
  rules.big_explosion_threshold = 60
end

if PARACHUTE then
  -- A parachuting builder flies 2 world units a tick, not 3.
  rules.lgm_helicopter_speed = 2
end

if BUILDER_BLAST then
  -- 1 is the Mac Bolo box, 2 the classic circle of radius 144 and 0 the
  -- old WinBolo circle of radius 128.
  rules.lgm_blast_shape = 1
end

scenario.rules = rules

-- ---- Starting pillbox fire rate ------------------------------------------

-- Once, after the round's rules are applied and before the round's first
-- tick. Calm is read from the round's own rules, so a script that changes
-- pill_attack_ticks is followed. A pillbox the map started faster than calm
-- is set to one tick short of it, and the cooldown that write arms walks it
-- the last tick. One already calm is left alone.
function on_setup()
  -- With the part off, every pillbox starts at the map's number.
  if not PILL_CALM_START then
    return
  end

  local calm = game.rule("pill_attack_ticks")
  for n = 1, game.num_pills() do
    local pill = game.pill(n)
    if pill ~= nil and pill.speed < calm then
      game.set_pill_speed(n, calm - 1)
    end
  end
end

-- ---- Starts --------------------------------------------------------------

-- Mac Bolo's ranges, in map squares: a tank under 16 squares from a
-- start, or a pillbox under 9, is near it.
local TANK_NEAR = 16
local PILL_NEAR = 9

-- Whether a point dx, dy world units away is under squares map squares
-- off, as a circle.
local function within(dx, dy, squares)
  local r = squares * 256
  return dx * dx + dy * dy < r * r
end

-- A map square's middle in world units, where a tank put on it stands.
local function square_middle(m)
  return m * 256 + 128
end

-- Whether seat q is on seat p's side, by the game's own alliances.
local function is_friend(p, q)
  return q == p or game.allied(p, q) == true
end

-- What is near start s for seat p: whether any tank or pill is, and whether
-- an enemy tank or enemy pill is.
local function survey(p, s)
  local sx, sy = square_middle(s.x), square_middle(s.y)
  local any, enemy = false, false

  for q = 0, game.max_tanks() - 1 do
    if q ~= p then
      local t = game.tank(q)
      if t and not t.dead and within(t.wx - sx, t.wy - sy, TANK_NEAR) then
        any = true
        if not is_friend(p, q) then
          enemy = true
        end
      end
    end
  end

  -- A pillbox being carried is not on the map. A dead one still counts.
  for n = 1, game.num_pills() do
    local pill = game.pill(n)
    if pill and not pill.in_tank and
        within(square_middle(pill.x) - sx, square_middle(pill.y) - sy, PILL_NEAR) then
      any = true
      if pill.owner == game.NEUTRAL or not is_friend(p, pill.owner) then
        enemy = true
      end
    end
  end

  return any, enemy
end

-- A start a tank can be put on: deep sea with no mine.
local function usable(s)
  return game.map_tile(s.x, s.y) == game.TERRAIN.deep_sea and
         not game.is_mine(s.x, s.y)
end

-- lobby is the start the lobby chose for this tank, counted as game.start
-- counts, or nil when it chose none. The lobby chooses for each seat's
-- first tank of the round and for no spawn after it.
function on_choose_start(p, lobby)
  -- With the part off, every start is the engine's.
  if not SPAWN_STARTS then
    return nil
  end

  -- By default the opening placement is the lobby's: each player's start,
  -- picked by hand or by the team's side, is the one handed back. A spawn
  -- the lobby chose nothing for is Mac Bolo's. With first_start_lobby off,
  -- the Mac Bolo pick places the opening tanks too.
  if FIRST_START_LOBBY and lobby ~= nil then
    return lobby
  end

  local count = game.num_starts()
  if count == 0 then
    return nil
  end

  local offset = math.random(count) - 1
  local no_enemy = nil
  local first_usable = nil

  for i = 0, count - 1 do
    local n = (offset + i) % count + 1
    local s = game.start(n)
    if s and usable(s) then
      local any, enemy = survey(p, s)
      if not any then
        return n                 -- nothing near at all
      end
      if not enemy then
        no_enemy = n             -- no enemy near: Mac Bolo keeps the last
      end
      if first_usable == nil then
        first_usable = n
      end
    end
  end

  -- With none free of enemies, the first usable start looked at, else the
  -- map's first start. The engine moves the tank to the nearest clear
  -- square.
  return no_enemy or first_usable or 1
end
