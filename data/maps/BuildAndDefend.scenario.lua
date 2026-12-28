-- =========================================================================
-- Build and Defend -- a scripted round on BuildAndDefend.map.
--
-- Up to six defenders build a fort in the middle of a round island. There are
-- two ways to play, picked by the "mode" setting:
--
--   Creative    No attack, no time limit and free supplies. A player can
--               call in one attacker at a time to test the fort.
--   Last Stand  Only what the island has, then waves of bot tanks that
--               grow until the attackers take all eight of the fort's bases.
--
-- THE MAP is one island, all road, with patches of trees that mirror each
-- other. The defenders' part is the disc of radius 14.5 round its middle. A
-- line on the map shows its edge, and a player who drives over it is put
-- back. The attackers start on the land outside it. The only water is four
-- squares inside the border: a crater beside water floods, so a line of mines
-- set off from one of them becomes a moat. The fort's eight bases touch, in one
-- group in the middle, and the attackers have eight of their own, spread out
-- round the land outside the border.
--
-- THE ATTACKERS are ten held seats on team 2, fielded with spawn_bot and
-- handed back with remove_bot, the way Survival does it. Each attacker has
-- one life. A wave larger than the seats there are sends the rest in as
-- seats come free, so waves go on growing past ten. A wave that is not
-- destroyed in time stays, and the next one joins it with no break. Waves
-- count as beaten only when the field is clear, so hiding earns nothing.
-- Every second attacker lands with a pillbox in its tank. Eight can be out at
-- once, beside the defenders' own eight, which start dead by their bases.
--
-- Nothing here is reset between rounds: the host runs this file afresh for
-- every round.
--
-- The API: docs/SCENARIO_API.md.
-- =========================================================================

local DEF, ATT = 1, 2                 -- the two teams

-- One place for the presets, because the script also reads them back to find
-- which difficulty a best belongs to. They must not name "mode": choosing a
-- difficulty would then change the mode as well.
local PRESETS = {
  { name = "Easy",   settings = { build_s = 300, first_wave = 1, add_bots = 1,
      breather_s = 60, wave_s = 240, mines = 30 } },
  { name = "Medium", settings = { build_s = 240, first_wave = 2, add_bots = 1,
      breather_s = 45, wave_s = 240, mines = 20 } },
  { name = "Hard",   settings = { build_s = 150, first_wave = 3, add_bots = 2,
      breather_s = 30, wave_s = 240, mines = 10 } },
}

local STAND    = "setting.mode == \"Last Stand\""
local CREATIVE = "setting.mode == \"Creative\""

local function best_fact(name)
  return { type = "fact", label = "Best, " .. name, when = STAND,
           value = "{save.best_" .. name:lower() .. "|none yet}" }
end

scenario = {
  name = "Build and Defend",
  description = "Build a fort with your friends, then hold it "
    .. "against waves of bot tanks that keep growing. Or take your time and "
    .. "just build.",
  api     = 1,
  author  = "WinBolo",
  updated = "2026-12-28T04:00Z",
  kind    = "scenario",
  game    = "open",
  needs_bots = true,

  lobby = {
    max_players = 6,
    time_limit = 0,
    teams = {
      { id = DEF, bots = 0, max_bots = 6 },
      -- "horde" makes the brain go for the defenders' pillboxes and bases
      -- and "normal" lets them refuel, which "horde" alone turns off. The
      -- table sits here, on the team, because the seats' brains are made ready
      -- with it before the round and a spawn that names no table of its own
      -- starts at once.
      { id = ATT, bots = 10, max_bots = 10, fielded = false,
        brain = "GoalHunter", mode = "default", difficulty = "hard",
        init = { horde = "1", normal = "1", portfolio = "0/25/75", blitz = "2/4" } },
    },
  },

  settings = {
    { id = "mode", label = "Mode", type = "choice",
      choices = { "Creative", "Last Stand" }, default = "Last Stand" },
    { id = "build_s", label = "Build time (seconds, 0 = until ready)",
      type = "int", min = 0, max = 900, step = 10, default = 240 },
    { id = "first_wave", label = "Attackers in the first wave",
      type = "int", min = 1, max = 10, step = 1, default = 2 },
    { id = "add_bots", label = "More attackers each wave",
      type = "int", min = 0, max = 5, step = 1, default = 1 },
    { id = "breather_s", label = "Break between waves (seconds)",
      type = "int", min = 10, max = 180, step = 5, default = 45 },
    { id = "wave_s", label = "Time before the next wave joins (seconds)",
      type = "int", min = 30, max = 600, step = 10, default = 240 },
    { id = "mines", label = "Mines for each player",
      type = "int", min = 0, max = 40, step = 5, default = 20 },
  },

  presets = PRESETS,

  page = {
    { type = "row",
      { type = "fact", label = "Players", value = "1 to 6, one team" },
      { type = "fact", label = "First wave", when = STAND,
        value = "{setting.first_wave}, then +{setting.add_bots} a wave" },
      { type = "fact", label = "Length", when = CREATIVE, value = "No limit" },
      { type = "fact", label = "Attack", when = CREATIVE,
        value = "Only when you ask" } },
    { type = "row",
      { type = "option", setting = "mode", value = "Creative",
        label = "Creative", weight = 1,
        { type = "text",
          text = "Build in peace. Free supplies and no time limit." } },
      { type = "option", setting = "mode", value = "Last Stand",
        label = "Last Stand", weight = 1,
        { type = "text",
          text = "Build with what the island has. Then hold it." } } },
    { type = "column", when = STAND,
      { type = "presets" },
      { type = "setting", setting = "build_s" },
      { type = "setting", setting = "first_wave" },
      { type = "setting", setting = "add_bots" },
      { type = "setting", setting = "breather_s" },
      { type = "setting", setting = "wave_s" },
      { type = "setting", setting = "mines" } },
    { type = "rule", text = "Stay inside the border on the map. If you "
      .. "drive out, you are put back. Your builder cannot work outside it." },
    { type = "rule", text = "Blow up mines next to water and the holes "
      .. "flood. Start at one of the small pools to dig a moat." },
    { type = "rule", when = STAND, text = "Only your first tank brings trees "
      .. "and mines. A new one has none." },
    { type = "rule", text = "Eight dead pillboxes wait in the middle. Pick "
      .. "them up and place them." },
    { type = "rule", when = STAND, text = "Every second attacker brings a "
      .. "pillbox. Destroy it and the pillbox can be yours." },
    { type = "rule", when = STAND, text = "Type \"ready\" in chat to skip "
      .. "the wait. Every player must say it." },
    { type = "rule", when = STAND, text = "Destroy every attacker to beat "
      .. "the wave and get a break to repair. If its time runs out, they stay "
      .. "and the next wave joins them." },
    { type = "rule", when = STAND, text = "The attackers have eight bases of "
      .. "their own outside the border." },
    { type = "rule", when = CREATIVE, text = "Your tank cannot be hurt and "
      .. "never runs out." },
    { type = "rule", when = CREATIVE, text = "Type \"test\" in chat for one "
      .. "attacker. Type \"stop\" to send it away." },
    { type = "goal", when = STAND, text = "Beat as many waves as you can. "
      .. "The fort falls when you lose all eight bases in the middle." },
    { type = "goal", when = CREATIVE,
      text = "There is no winning. Build something good." },
    { type = "row", when = STAND,
      best_fact("Easy"), best_fact("Medium"), best_fact("Hard"),
      best_fact("Custom") },
  },

  callbacks = {
    on_setup = "Finds the island and leaves its eight pillboxes dead.",
    on_start = "Draws the border and starts the build time.",
    on_tick = "Runs the countdowns and the waves, and keeps players inside the border.",
    on_chat = "Reads \"ready\" in Last Stand, and \"test\" and \"stop\" in Creative.",
    on_player_join = "Puts a player who joins during the round on the defenders.",
    on_player_leave = "Forgets whether the player was ready.",
    on_team_changed = "Puts a defender who leaves the team back on it.",
    on_tank_spawned = "Puts a new tank on land at its start, and gives every second attacker a pillbox.",
    on_base_captured = "Tells the defenders how many bases they still hold.",
    on_tank_killed = "Counts an attacker as destroyed.",
    on_choose_start = "Defenders start in the middle, attackers outside the border.",
    spawn_loadout = "Last Stand: a first tank has the round's mines and some trees, later tanks have neither.",
    can_respawn = "Attackers have one life.",
    can_build = "Keeps players' builders inside the border.",
    damage_scale = "Creative: defenders take no damage.",
    allow_base_win = "Holding every base does not win.",
    allow_extra_teams = "There are only defenders and attackers.",
    can_ally = "Players cannot make alliances.",
    announce = "Hides the lines about attackers joining and leaving.",
  },
}

-- ---------------------------------------------------------------------
-- What the host chose.
local creative   = game.setting("mode") == "Creative"
local BUILD_S    = game.setting("build_s")
local FIRST_WAVE = game.setting("first_wave")
local ADD_BOTS   = game.setting("add_bots")
local BREATHER_S = game.setting("breather_s")
local WAVE_S     = game.setting("wave_s")
local MINES      = game.setting("mines")

-- game.tick() counts 100 a second.
local function secs(s) return math.floor(s * 100) end

-- The save a best goes in: the preset whose every number is the one in
-- force, or "custom" when none is.
local difficulty = "Custom"
for _, preset in ipairs(PRESETS) do
  local same = true
  for id, value in pairs(preset.settings) do
    if game.setting(id) ~= value then same = false end
  end
  if same then difficulty = preset.name end
end
local BEST_KEY = "best_" .. difficulty:lower()

-- ---------------------------------------------------------------------
-- The island. A map can be moved a square or two as it is loaded, so the
-- middle is read off the map in on_setup: the bases stand evenly round it.
local CX, CY, HOME_R = 127, 128, 14.5
local FIRST_ATTACK_START, ATTACK_STARTS = 7, 10

local function inside(x, y)
  local dx, dy = x - CX, y - CY
  return dx * dx + dy * dy <= HOME_R * HOME_R
end

local home = {}                       -- every square in the border, nearest first
local fort_bases, outer_bases = {}, {}

local function find_island()
  local x, y, n = 0, 0, game.num_bases()
  for b = 1, n do
    local base = game.base(b)
    x, y = x + base.x, y + base.y
  end
  CX, CY = math.floor(x / n + 0.5), math.floor(y / n + 0.5)
  for b = 1, n do
    local base = game.base(b)
    local list = inside(base.x, base.y) and fort_bases or outer_bases
    list[#list + 1] = b
  end
  for sy = CY - 15, CY + 15 do
    for sx = CX - 15, CX + 15 do
      if inside(sx, sy) then home[#home + 1] = { x = sx, y = sy } end
    end
  end
  table.sort(home, function(a, b)
    local da = (a.x - CX) ^ 2 + (a.y - CY) ^ 2
    local db = (b.x - CX) ^ 2 + (b.y - CY) ^ 2
    if da ~= db then return da < db end
    if a.y ~= b.y then return a.y < b.y end
    return a.x < b.x
  end)
  game.log(string.format("Build and Defend: [map] middle %d,%d, %d squares",
                         CX, CY, #home))
end

local T = game.TERRAIN
local DRY = { [T.swamp] = true, [T.crater] = true, [T.road] = true,
              [T.forest] = true, [T.rubble] = true, [T.grass] = true }

-- ---------------------------------------------------------------------
-- Round state.
local phase     = "build"             -- build, wave, break, creative, over
local phase_end = nil                 -- the tick the phase ends, nil for never
local wave      = 0                   -- the wave now on, or the last one
local beaten    = 0                   -- waves beaten
local best      = 0
local best_told = false
local to_spawn  = 0                   -- attackers of this wave still to come
local next_spawn_at = 0
local spawn_turn = 0                  -- which attack start is next
local landed    = 0                   -- attackers so far, for the pillboxes
local seats     = {}                  -- the attackers' held seats
local seat      = {}                  -- seat -> { state, at }; nil = free
local ready     = {}                  -- seat -> true
local defender_seat = {}
local had_tank  = {}                  -- player name -> true
local fence_told, build_told, refused = {}, {}, {}
local last_status = nil
local untidy    = false               -- attackers have been here since the last tidy

local function team_of(p)
  local s = p ~= nil and p >= 0 and game.lobby_slot(p) or nil
  return s and s.team or nil
end

-- A person rather than a bot. The fence, the builder rule and "ready" are for
-- people only.
local function is_person(p)
  local s = game.lobby_slot(p)
  return s ~= nil and s.connected and not s.bot and s.team == DEF
end

-- The attackers are always bots. A person who joins a running round can be
-- on their team for a moment, before on_player_join moves them.
local function is_attacker(p)
  local s = p ~= nil and p >= 0 and game.lobby_slot(p) or nil
  return s ~= nil and s.bot and s.team == ATT
end

-- The start in the middle for a defender: one each, in seat order.
local function home_start(p)
  local rank = 0
  for q = 0, p - 1 do
    if team_of(q) == DEF then rank = rank + 1 end
  end
  return 1 + rank % 6
end

local function defenders()
  local out = {}
  for p = 0, game.max_tanks() - 1 do
    if team_of(p) == DEF and game.tank(p) ~= nil then out[#out + 1] = p end
  end
  return out
end

-- Asked of the seats, not the tanks: a player waiting for a new tank counts.
local function anybody_home()
  for p = 0, game.max_tanks() - 1 do
    local s = game.lobby_slot(p)
    if s ~= nil and s.team == DEF and s.fielded then return true end
  end
  return false
end

local function count_ready()
  local said, people = 0, 0
  for p = 0, game.max_tanks() - 1 do
    if is_person(p) then
      people = people + 1
      if ready[p] then said = said + 1 end
    end
  end
  return said, people
end

-- ---------------------------------------------------------------------
-- Policies.
function allow_base_win() return false end
function allow_extra_teams() return false end
function can_ally() return false end

function announce(kind, subject)
  if (kind == "joined" or kind == "left") and team_of(subject) == ATT then
    return false
  end
  return nil
end

function on_choose_start(p)
  if is_attacker(p) then return FIRST_ATTACK_START + p % ATTACK_STARTS end
  return home_start(p)
end

-- A new tank in an open game comes full, which would make being destroyed the
-- cheapest way to get mines. So only the first tank carries building supplies.
-- Kept by name, so leaving and coming back does not earn them again.
function spawn_loadout(p)
  local s = game.lobby_slot(p)
  if creative or is_attacker(p) then return "open" end
  local who = s ~= nil and s.name or ("seat " .. p)
  if had_tank[who] then
    return { shells = 20, mines = 0, armour = 40, trees = 0 }
  end
  had_tank[who] = true
  return { shells = 40, mines = MINES, armour = 40, trees = 20 }
end

function can_respawn(p)
  if team_of(p) == ATT then return false end
  return nil
end

-- A policy may not send a message, so a refusal is noted here and on_tick
-- tells the player.
function can_build(p, action, x, y)
  if is_person(p) and not inside(x, y) then
    refused[p] = true
    return false
  end
  return nil
end

function damage_scale(attacker, victim)
  if creative and team_of(victim) == DEF then return 0 end
  return nil
end

-- ---------------------------------------------------------------------
-- The fence.

-- The dry, unmined square inside the border nearest to x, y with nothing on it.
local function safe_square(x, y)
  local taken = {}
  for n = 1, game.num_pills() do
    local pill = game.pill(n)
    if pill ~= nil and not pill.in_tank then
      taken[pill.y * 256 + pill.x] = true
    end
  end
  for n = 1, game.num_bases() do
    local base = game.base(n)
    if base ~= nil then taken[base.y * 256 + base.x] = true end
  end
  for p = 0, game.max_tanks() - 1 do
    local tank = game.tank(p)
    if tank ~= nil and not tank.dead then
      taken[tank.my * 256 + tank.mx] = true
    end
  end
  local land = game.terrain()
  local found, found_d
  for _, sq in ipairs(home) do
    local d = (sq.x - x) ^ 2 + (sq.y - y) ^ 2
    if found_d == nil or d < found_d then
      local key = sq.y * 256 + sq.x
      if not taken[key] and DRY[land:byte(key + 1)] then
        found, found_d = sq, d
      end
    end
  end
  return found
end

-- The game puts a new tank on the deep sea nearest to its start, which here is
-- off the edge of the island. So every tank is moved to the start itself, on
-- the road, as it appears.
local BESIDE = { { 0, 0 }, { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 },
                 { 1, 1 }, { -1, -1 }, { 1, -1 }, { -1, 1 } }

local function land(p, n)
  local at = game.start(n)
  if at == nil then return false end
  if inside(at.x, at.y) then
    local sq = safe_square(at.x, at.y)
    return sq ~= nil and game.teleport(p, sq.x, sq.y, at.dir * 16)
  end
  -- Refused on a wall or a live pillbox, so the squares round it are tried.
  for _, d in ipairs(BESIDE) do
    if game.teleport(p, at.x + d[1], at.y + d[2], at.dir * 16) then
      return true
    end
  end
  return false
end

local function keep_inside(tick)
  for p = 0, game.max_tanks() - 1 do
    if is_person(p) then
      local tank = game.tank(p)
      if tank ~= nil and not tank.dead and not inside(tank.mx, tank.my) then
        local sq = safe_square(tank.mx, tank.my)
        -- teleport changes the place only: armour and load stay as they are.
        if sq ~= nil then
          game.teleport(p, sq.x, sq.y)
          game.log(string.format(
            "Build and Defend: [fence] seat %d at %d,%d put back on %d,%d",
            p, tank.mx, tank.my, sq.x, sq.y))
        else
          game.teleport_to_start(p)
        end
        if tick >= (fence_told[p] or 0) then
          fence_told[p] = tick + secs(4)
          game.announce("Stay inside the border", 2, p)
        end
      end
      if refused[p] and tick >= (build_told[p] or 0) then
        build_told[p] = tick + secs(4)
        game.message("Your builder can only work inside the border.", p)
      end
      refused[p] = nil
    end
  end
end

-- ---------------------------------------------------------------------
-- The attackers.

local function attackers_out()
  local n = 0
  for _, s in pairs(seat) do
    if s.state == "coming" or s.state == "here" then n = n + 1 end
  end
  return n
end

-- A pillbox in an attacker's tank. When the map is at its limit, a dead one
-- outside the border is used again, and with none the attacker goes without.
-- One inside is the defenders' to pick up and is never taken from them.
local function bring_pillbox(p, tank)
  local n = nil
  if game.num_pills() < 16 then
    n = game.add_pill(tank.mx, tank.my, p)
  else
    for i = 1, game.num_pills() do
      local pill = game.pill(i)
      if pill ~= nil and not pill.in_tank and pill.armour == 0
          and not inside(pill.x, pill.y) then
        n = i
        break
      end
    end
  end
  local given = n and game.give_pill(p, n)
  game.log(string.format("Build and Defend: [pillbox] seat %d, attacker %d: %s",
    p, landed, given and ("brings pillbox " .. n) or "none to bring"))
end

local function send_attacker(tick)
  for _, p in ipairs(seats) do
    if seat[p] == nil then
      -- Three starts on each time, so a small wave comes from several sides.
      local start = FIRST_ATTACK_START + spawn_turn % ATTACK_STARTS
      if game.spawn_bot{ slot = p, start = start, loadout = "open" } then
        spawn_turn = spawn_turn + 3
        seat[p] = { state = "coming", at = tick, start = start }
        untidy = true
        return true
      end
    end
  end
  return false
end

local function send_away(p, tick)
  game.remove_bot(p)
  seat[p] = { state = "leaving", at = tick }
end

-- Follow each seat from its spawn to the moment it is free again. A roster
-- call is queued, so a seat is believed only once the roster shows it.
local function watch_seats(tick)
  for _, p in ipairs(seats) do
    local s = seat[p]
    if s ~= nil then
      local slot = game.lobby_slot(p)
      local on_field = slot ~= nil and slot.bot and slot.fielded
      if s.state == "coming" and tick - s.at > secs(10) then
        seat[p] = nil                 -- it never landed; send another
        if phase == "wave" then to_spawn = to_spawn + 1 end
      elseif s.state == "here" and not on_field then
        seat[p] = nil                 -- the host took the bot out
      elseif s.state == "dead" and tick - s.at > secs(1.5) then
        send_away(p, tick)
      elseif s.state == "leaving" then
        if not on_field then
          seat[p] = nil
        elseif tick - s.at > secs(5) then
          send_away(p, tick)
        end
      end
    end
  end
end

-- Shells for the attackers, a few at a time.
-- That is only for when they hold no base of their own: a bot on the
-- defenders' team is not fenced in and can take them all.
local function feed_attackers()
  for _, b in ipairs(outer_bases) do
    if team_of(game.base(b).owner) == ATT then return end
  end
  for p, s in pairs(seat) do
    local tank = s.state == "here" and game.tank(p) or nil
    if tank ~= nil and not tank.dead and tank.shells < 10 then
      game.add_stocks(p, { shells = 1 })
    end
  end
end

-- The outer bases are the attackers'. A base belongs to a seat and goes back
-- to nobody when that seat leaves, so an attacker on the field takes over
-- each one that is nobody's.
local function hold_outer_bases()
  for p, s in pairs(seat) do
    local tank = s.state == "here" and game.tank(p) or nil
    if tank ~= nil and not tank.dead then
      for _, b in ipairs(outer_bases) do
        if team_of(game.base(b).owner) == nil then
          game.set_base_owner(b, p, true)
        end
      end
      return
    end
  end
end

-- Between waves nothing of the attackers' may stay in the fight. A pillbox
-- they took or brought is left dead for the players to pick up, and one that
-- lies outside the border comes inside it, because the players cannot go and
-- fetch it.
-- Answers true while there is more to do.
local function tidy_field()
  for n = 1, game.num_pills() do
    local pill = game.pill(n)
    if pill ~= nil and not pill.in_tank then
      local ours = team_of(pill.owner) == DEF
      local out = not inside(pill.x, pill.y)
      if not ours and pill.armour > 0 then game.set_pill_armour(n, 0) end
      if out then
        local sq = safe_square(CX, CY)
        if sq ~= nil then
          game.set_pill_armour(n, 0)
          game.move_pill(n, sq.x, sq.y)
          game.log(string.format(
            "Build and Defend: [tidy] pillbox %d moved inside the border", n))
          return true                 -- one a call: the next needs a new square
        end
      end
    end
  end
  for _, n in ipairs(fort_bases) do
    local base = game.base(n)
    if base ~= nil and team_of(base.owner) == ATT then
      game.set_base_owner(n, game.NEUTRAL, true)
    end
  end
  return false
end

local function bases_held()
  local n = 0
  for _, b in ipairs(fort_bases) do
    local base = game.base(b)
    if base ~= nil and team_of(base.owner) == DEF then n = n + 1 end
  end
  return n
end

-- The first wave gives the defenders any fort base nobody took, so that a
-- fort with none left always means the attackers took them.
local function deal_bases()
  local who = defenders()
  if #who == 0 then return end
  for i, b in ipairs(fort_bases) do
    local base = game.base(b)
    if base ~= nil and team_of(base.owner) ~= DEF then
      game.set_base_owner(b, who[(i - 1) % #who + 1], true)
    end
  end
end

-- ---------------------------------------------------------------------
-- The phases of Last Stand.

local function start_wave(tick)
  wave = wave + 1
  if wave == 1 then deal_bases() end
  phase, phase_end = "wave", tick + secs(WAVE_S)
  -- Added to, not set: some of the last wave may still be here or to come.
  local left = to_spawn + attackers_out()
  local more = FIRST_WAVE + (wave - 1) * ADD_BOTS
  to_spawn = to_spawn + more
  next_spawn_at = tick
  spawn_turn = wave * 7
  ready = {}
  game.announce(string.format("Wave %d: %d attacker%s%s", wave, more,
                              more == 1 and "" or "s",
                              left > 0 and " more" or ""), 4)
  game.sound("big_explosion_far")
  game.log(string.format("Build and Defend: [wave] %d starts, %d attackers, "
    .. "%d left from before, %d bases held", wave, more, left, bases_held()))
end

local function win_wave(tick)
  beaten = wave
  phase, phase_end = "break", tick + secs(BREATHER_S)
  ready = {}
  game.score({ team = DEF }, beaten, "waves")
  local text = string.format("Wave %d beaten", wave)
  if beaten > best then
    -- Saved now rather than at the end, so it stands if the host leaves.
    local first = best == 0
    best = beaten
    game.save_set(BEST_KEY, best)
    game.log(string.format("Build and Defend: [best] saved %s = %d, reads %s",
      BEST_KEY, best, tostring(game.save_get(BEST_KEY))))
    if not first and not best_told then
      best_told = true
      text = text .. ". New best!"
      game.message(string.format("New best on %s: %d waves.",
                                 difficulty, best))
    end
  end
  game.announce(text, 4)
  game.log(string.format("Build and Defend: [wave] %d beaten", wave))
end

local function lose(tick)
  phase, phase_end = "over", nil
  local text = string.format("The fort fell in wave %d. Waves beaten: %d. "
    .. "Best on %s: %d.", wave, beaten, difficulty, best)
  if best_told or (beaten > 0 and beaten == best) then
    text = text .. " New best!"
  end
  game.log("Build and Defend: [end] " .. text)
  game.end_round(text, ATT)
end

local function run_wave(tick)
  if bases_held() == 0 then return lose(tick) end
  if to_spawn > 0 and tick >= next_spawn_at and send_attacker(tick) then
    to_spawn = to_spawn - 1
    next_spawn_at = tick + secs(1)
  end
  if to_spawn == 0 and attackers_out() == 0 then
    win_wave(tick)
  elseif tick >= phase_end then
    start_wave(tick)                  -- those still here stay
  end
end

-- "Ready" skips the build time and the break. With no person in the game
-- there is nobody to say it, so an open-ended build time ends by itself.
local function run_wait(tick)
  local said, people = count_ready()
  if people > 0 and said == people then
    game.log(string.format("Build and Defend: [ready] all %d ready", people))
    start_wave(tick)
  elseif phase_end ~= nil and tick >= phase_end then
    if anybody_home() then
      start_wave(tick)
    else
      -- A server can run with nobody on it. The wait starts again.
      phase_end = tick + secs(phase == "build" and math.max(BUILD_S, 10)
                              or BREATHER_S)
    end
  elseif phase_end == nil and people == 0 then
    phase_end = tick + secs(10)
  end
end

-- ---------------------------------------------------------------------
-- The status line. It is sent when it changes; the client counts the time
-- down by itself.
local function show_status()
  local text, till = "", phase_end
  if phase == "creative" then
    text = attackers_out() > 0 and "Creative - test attacker on its way in"
      or "Creative - type \"test\" for an attacker"
  elseif phase == "wave" then
    text = string.format("Wave %d - attackers left: %d - best: %d - "
                         .. "more in", wave, to_spawn + attackers_out(), best)
  elseif phase == "build" or phase == "break" then
    local said, people = count_ready()
    text = phase == "build" and "Build your fort"
      or string.format("Wave %d beaten - repair", wave)
    if people > 0 then
      text = text .. string.format(" - ready: %d of %d", said, people)
    end
    if till ~= nil then text = text .. " - next wave in" end
  end
  local key = text .. "|" .. tostring(till)
  if key ~= last_status then
    last_status = key
    game.status(text, till)
    game.log("Build and Defend: [status] " .. text .. (till and string.format(
      " %ds", math.floor((till - game.tick()) / 100)) or ""))
  end
end

-- ---------------------------------------------------------------------
-- Hooks.

function on_setup()
  find_island()
  -- The defenders' eight start dead in both modes, for them to place. The
  -- attackers can then bring eight more, which is all the game can hold.
  for n = 1, game.num_pills() do
    game.set_pill_armour(n, 0)
    game.log(string.format("Build and Defend: [pillbox] %d starts with armour "
      .. "%d", n, game.pill(n).armour))
  end
end

function on_start()
  -- The line keep_inside stops players at. Only drawn.
  game.marker_circle(0, CX, CY, HOME_R, "yellow", { team = DEF })
  for p = 0, game.max_tanks() - 1 do
    local s = game.lobby_slot(p)
    if s ~= nil and s.team == ATT and s.bot and not s.fielded then
      seats[#seats + 1] = p
    elseif s ~= nil and s.connected and s.team == DEF then
      defender_seat[p] = true
    end
  end
  -- A server started without a lobby puts its bots on their team after their
  -- tanks are placed, so some may be outside the border.
  for _, p in ipairs(defenders()) do
    local tank = game.tank(p)
    if not inside(tank.mx, tank.my) then
      land(p, home_start(p))
    end
  end
  best = game.save_get(BEST_KEY, 0)
  if creative then
    phase = "creative"
    game.announce("Build your fort", 4)
  else
    phase = "build"
    if BUILD_S > 0 then phase_end = game.tick() + secs(BUILD_S) end
    game.announce("Build your fort. They are coming.", 4)
    game.message("Type \"ready\" when your fort is done.")
  end
  game.log(string.format("Build and Defend: [start] %s, %s, %d attacker seats, "
    .. "build %ds, best read back %d", creative and "Creative" or "Last Stand",
    difficulty, #seats, BUILD_S, best))
end

function on_player_join(p, scripted)
  local s = game.lobby_slot(p)
  if s == nil then return end
  if not scripted and not s.bot and s.team ~= DEF then
    game.set_team(p, DEF)
  end
  if not s.bot or s.team == DEF then defender_seat[p] = true end
end

function on_player_leave(p)
  defender_seat[p], ready[p] = nil, nil
end

function on_team_changed(p, team, scripted)
  if not scripted and defender_seat[p] and team ~= DEF then
    game.set_team(p, DEF)
  end
end

function on_chat(p, text)
  if not is_person(p) then return end
  local word = text:lower():match("^%W*(%a+)%W*$")
  if creative then
    if word == "test" and attackers_out() == 0 then
      if send_attacker(game.tick()) then
        game.message("One attacker is on its way.")
      else
        game.message("No attacker is free. Try again in a moment.")
      end
    elseif word == "stop" then
      for q, s in pairs(seat) do
        if s.state == "coming" or s.state == "here" then
          send_away(q, game.tick())
        end
      end
    end
  elseif word == "ready" and (phase == "build" or phase == "break") then
    ready[p] = true
  end
end

function on_tank_spawned(p)
  if not is_attacker(p) then
    land(p, home_start(p))
    return
  end
  local s = seat[p]
  if s ~= nil and s.state == "coming" then
    s.state = "here"
    land(p, s.start)
    local tank = game.tank(p)
    game.log(string.format("Build and Defend: [attacker] seat %d landed at %d,%d",
      p, tank and tank.mx or 0, tank and tank.my or 0))
    landed = landed + 1
    if tank ~= nil and landed % 2 == 0 then bring_pillbox(p, tank) end
  end
end

-- The newswire names the base; what the team needs to know is how many are
-- left. Two tanks fighting over one base can take it from each other many
-- times a second, so the line is held to one in three seconds.
local base_told = 0
function on_base_captured(n, old, by)
  if phase ~= "wave" or team_of(by) ~= ATT then return end
  local base = game.base(n)
  if not inside(base.x, base.y) then return end
  if game.tick() < base_told then return end
  base_told = game.tick() + secs(3)
  local left = bases_held()
  game.message(string.format("Base lost. You hold %d.", left))
  game.log(string.format("Build and Defend: [base] seat %d took base %d at tick "
    .. "%d, %d held", by, n, game.tick(), left))
end

function on_tank_killed(victim)
  local s = seat[victim]
  if s ~= nil and (s.state == "here" or s.state == "coming") then
    seat[victim] = { state = "dead", at = game.tick() }
    game.log(string.format("Build and Defend: [attacker] seat %d destroyed",
                           victim))
  end
end

local frame = 0
function on_tick(tick)
  if phase == "over" then return end
  frame = frame + 1
  keep_inside(tick)
  -- The rest does not need fifty looks a second.
  if frame % 5 ~= 0 then return end
  watch_seats(tick)
  if phase == "wave" then
    run_wave(tick)
  elseif phase ~= "creative" then
    run_wait(tick)
  end
  if phase == "over" then return end
  if frame % 25 == 0 then
    if creative then
      for _, p in ipairs(defenders()) do
        local tank = game.tank(p)
        if not tank.dead then
          game.set_stocks(p, { shells = 40, mines = 40, armour = 40,
                               trees = 40 })
        end
      end
    end
    -- Not while an attacker is still being taken off the field: what it
    -- carries is dropped as it goes.
    if untidy and phase ~= "wave" and next(seat) == nil then
      untidy = tidy_field()
    end
    show_status()
  end
  if frame % 50 == 0 then
    hold_outer_bases()
    feed_attackers()
  end
end
