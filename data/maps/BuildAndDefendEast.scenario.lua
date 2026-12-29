-- =========================================================================
-- Build and Defend -- the east map, BuildAndDefendEast.map.
--
-- The same game as BuildAndDefend.scenario.lua on another map. A change to the
-- rules in one belongs in the other as well.
--
-- Up to six defenders build a fort at the west end of a walled field. There are
-- two ways to play, picked by the "mode" setting:
--
--   Creative    No attack, no time limit and free supplies. A player can
--               call in one attacker at a time to test the fort.
--   Last Stand  Only what the island has, then waves of bot tanks that
--               keep adding more until they take all eight of the fort's bases.
--
-- THE MAP is one field, all road with patches of trees, and every square
-- outside it is a wall, out to the edge of the map. The defenders' part is the
-- round west end, with the wall right behind it, as far east as a straight line
-- from the north wall to the south one. The map shows the line, and a defender,
-- person or bot, who drives over it is put back. The attackers start at the east end, so east is the only side they
-- can come from. The walls of the field cannot be broken: the script puts back
-- each square that is hit. Walls the players build are ordinary ones. The only
-- water is four squares inside the border: a crater beside water floods, so a
-- line of mines set off from one of them becomes a moat. The fort's eight bases
-- touch, in one group in the middle of that part, and the attackers have eight
-- of their own, spread out over the field.
--
-- THE ATTACKERS are ten held seats on team 2, fielded with spawn_bot the way
-- Survival does it, and then every seat no defender has: four defenders face
-- up to twelve. They come to stay: a destroyed attacker gets a new tank, and
-- each wave adds more until all sixteen tanks are in the game. A wave is beaten when its time
-- runs out with a fort base still held, and the next one starts at once. The
-- wave numbers are the same on every difficulty; the "skill" setting says how well
-- the attackers play. Every second attacker lands with a pillbox in its tank.
-- Eight can be out at once, beside the defenders' own eight, which start dead
-- by their bases.
--
-- A DEFENDER'S LOST BUILDER is back after the same time wherever he died: 10
-- seconds on Easy, 20 on Medium and 30 on Hard. He flies at the game's own
-- speed; the script picks how far off he starts.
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
  { name = "Easy",   settings = { skill = "Easy", build_s = 300,
      first_wave = 2, add_bots = 1, wave_s = 60, mines = 30,
      lgm_s = 10 } },
  { name = "Medium", settings = { skill = "Medium", build_s = 300,
      first_wave = 2, add_bots = 1, wave_s = 60, mines = 20,
      lgm_s = 20 } },
  { name = "Hard",   settings = { skill = "Hard", build_s = 300,
      first_wave = 2, add_bots = 1, wave_s = 60, mines = 10,
      lgm_s = 30 } },
}

-- What a held seat's brain is made ready with. "horde" makes the brain go for
-- the defenders' pillboxes and bases and "normal" lets them refuel, which
-- "horde" alone turns off.
local ORDERS = { horde = "1", normal = "1", portfolio = "0/25/75",
                 blitz = "2/4" }

local STAND    = "setting.mode == \"Last Stand\""
local CREATIVE = "setting.mode == \"Creative\""

local function best_fact(name)
  return { type = "fact", label = "Best, " .. name, when = STAND,
           value = "{save.best_" .. name:lower() .. "|none yet}" }
end

scenario = {
  name = "Build and Defend East",
  description = "Build a fort with your friends at the west end of a "
    .. "walled field, then hold it against waves of bot tanks that all come "
    .. "from the east. Or take your time and just build.",
  api     = 1,
  author  = "WinBolo",
  updated = "2026-12-28T08:00Z",
  kind    = "scenario",
  game    = "open",
  needs_bots = true,

  lobby = {
    max_players = 6,
    time_limit = 0,
    teams = {
      { id = DEF, bots = 0, max_bots = 6 },
      -- The orders sit here, on the team, because the seats' brains are made
      -- ready with them before the round, and a spawn that names no table of
      -- its own starts at once.
      { id = ATT, bots = 10, max_bots = 10, fielded = false,
        brain = "GoalHunter", mode = "default", difficulty = "hard",
        init = ORDERS },
    },
  },

  settings = {
    { id = "mode", label = "Mode", type = "choice",
      choices = { "Creative", "Last Stand" }, default = "Last Stand" },
    { id = "skill", label = "Attackers' skill", type = "choice",
      choices = { "Easy", "Medium", "Hard" }, default = "Medium" },
    { id = "build_s", label = "Build time (seconds, 0 = until ready)",
      type = "int", min = 0, max = 900, step = 10, default = 300 },
    { id = "first_wave", label = "Attackers in the first wave",
      type = "int", min = 1, max = 15, step = 1, default = 2 },
    { id = "add_bots", label = "More attackers each wave",
      type = "int", min = 0, max = 5, step = 1, default = 1 },
    { id = "wave_s", label = "Time between waves (seconds)",
      type = "int", min = 30, max = 600, step = 10, default = 60 },
    { id = "mines", label = "Mines for each player",
      type = "int", min = 0, max = 40, step = 5, default = 20 },
    { id = "lgm_s", label = "Time a lost builder is away (seconds)",
      type = "int", min = 5, max = 30, step = 5, default = 20 },
  },

  presets = PRESETS,

  page = {
    { type = "row",
      { type = "fact", label = "Players", value = "1 to 6, one team" },
      { type = "fact", label = "First wave", when = STAND,
        value = "{setting.first_wave}, then +{setting.add_bots} a wave" },
      { type = "fact", label = "Attackers", when = STAND,
        value = "{setting.skill}" },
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
      { type = "setting", setting = "skill" },
      { type = "setting", setting = "build_s" },
      { type = "setting", setting = "first_wave" },
      { type = "setting", setting = "add_bots" },
      { type = "setting", setting = "wave_s" },
      { type = "setting", setting = "mines" },
      { type = "setting", setting = "lgm_s" } },
    { type = "rule", text = "Stay inside the border on the map, all "
      .. "round long. If you drive out, you are put back. Your builder cannot "
      .. "work outside it. The same goes for bot teammates." },
    { type = "rule", text = "The attackers can only come from the east. "
      .. "The walls round the field cannot be broken. Yours can." },
    { type = "rule", text = "Blow up mines next to water and the holes "
      .. "flood. Start at one of the small pools to dig a moat." },
    { type = "rule", when = STAND, text = "Only your first tank brings trees "
      .. "and mines. A new one has none." },
    { type = "rule", text = "A builder you lose parachutes back in "
      .. "{setting.lgm_s} seconds." },
    { type = "rule", text = "Eight dead pillboxes wait in the middle. Pick "
      .. "them up and place them." },
    { type = "rule", when = STAND, text = "Every second attacker brings a "
      .. "pillbox. Destroy it and the pillbox can be yours." },
    { type = "rule", when = STAND, text = "Any player can type \"ready\" "
      .. "in chat to skip the build time. You are asked if you are sure, and "
      .. "a second \"ready\" starts the attack." },
    { type = "rule", when = STAND, text = "The attackers never leave. "
      .. "A destroyed one comes back in a new tank, and each wave adds more, "
      .. "until all 16 tanks are in the game." },
    { type = "rule", when = STAND, text = "The attackers have eight bases of "
      .. "their own outside the border." },
    { type = "rule", when = CREATIVE, text = "Your tank cannot be hurt and "
      .. "never runs out." },
    { type = "rule", when = CREATIVE, text = "Type \"test\" in chat for one "
      .. "attacker. Type \"stop\" to send it away." },
    { type = "goal", when = STAND, text = "Outlast as many waves as you can. "
      .. "The fort falls when you lose all eight bases in the middle." },
    { type = "goal", when = CREATIVE,
      text = "There is no winning. Build something good." },
    { type = "row", when = STAND,
      best_fact("Easy"), best_fact("Medium"), best_fact("Hard"),
      best_fact("Custom") },
  },

  callbacks = {
    on_setup = "Finds the fort and the walls round the field, and leaves its eight pillboxes dead.",
    on_start = "Draws the border and starts the build time.",
    on_tick = "Runs the countdowns and the waves, keeps the defenders inside the border, and mends the walls round the field.",
    on_chat = "Reads \"ready\" in Last Stand, and \"test\" and \"stop\" in Creative.",
    on_player_join = "Puts a player who joins during the round on the defenders.",
    on_player_leave = "Forgets that the player was a defender.",
    on_team_changed = "Puts a defender who leaves the team back on it.",
    on_tank_spawned = "Puts a new tank on land at its start, and gives every second attacker a pillbox.",
    on_base_captured = "Tells the defenders how many bases they still hold.",
    on_tank_killed = "Notes that an attacker was destroyed.",
    on_lgm_died = "Brings a defender's lost builder back after a set time.",
    on_lgm_landed = "Notes that the builder is back.",
    on_choose_start = "Defenders start in the middle, attackers outside the border.",
    spawn_loadout = "Last Stand: a first tank has the round's mines and some trees, later tanks have no mines and two trees.",
    can_capture = "Bot teammates take no pillbox while people build the fort.",
    can_respawn = "Creative: a test attacker has one life.",
    can_build = "Keeps the defenders' builders inside the border, and bot teammates off the pillboxes while people build the fort.",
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
local SKILL      = game.setting("skill"):lower()
local ADD_BOTS   = game.setting("add_bots")
local WAVE_S     = game.setting("wave_s")
local MINES      = game.setting("mines")
local LGM_S      = game.setting("lgm_s")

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
-- The field. A map can be moved a square or two as it is loaded, so the
-- middle of the fort is read off the map in on_setup: its eight bases come first
-- on the map and stand evenly round it.
-- EDGE is the last column of the defenders' part.
local CX, CY, EDGE = 96, 126, 110
local FIRST_ATTACK_START, ATTACK_STARTS = 7, 10

local function inside(x, y)
  return x >= CX - 15 and x <= EDGE and math.abs(y - CY) <= 15
end

local home = {}                       -- every square in the border, nearest first
local fort_bases, outer_bases = {}, {}

local function find_fort()
  local x, y, n = 0, 0, game.num_bases()
  for b = 1, 8 do
    local base = game.base(b)
    x, y = x + base.x, y + base.y
  end
  CX, CY = math.floor(x / 8 + 0.5), math.floor(y / 8 + 0.5)
  EDGE = CX + 14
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
  game.log(string.format("Build and Defend East: [map] middle %d,%d, %d squares",
                         CX, CY, #home))
end

local T = game.TERRAIN
local DRY = { [T.swamp] = true, [T.crater] = true, [T.road] = true,
              [T.forest] = true, [T.rubble] = true, [T.grass] = true }

-- The walls of the field: every wall square at most three from open ground
-- beside a wall.
-- A few of them are looked at each frame, all of them about four times a
-- second, and one that is no longer a whole wall is put back.
local walls, wall_at, mended = {}, 0, 0

-- The search walks outward over the open ground from the middle of the fort.
-- A look at every square of the map is too long for one call.
local function find_walls()
  local land, WALL = game.terrain(), T.building
  local open, known, kept = { CY * 256 + CX }, { [CY * 256 + CX] = true }, {}
  local i = 1
  while open[i] ~= nil do
    local key, edge = open[i], false
    i = i + 1
    for _, step in ipairs({ -1, 1, -256, 256 }) do
      local next_key = key + step
      if land:byte(next_key + 1) == WALL then
        edge = true
      elseif not known[next_key] then
        known[next_key] = true
        open[#open + 1] = next_key
      end
    end
    if edge then
      for dy = -768, 768, 256 do
        for dx = -3, 3 do
          local w = key + dy + dx
          if not kept[w] and land:byte(w + 1) == WALL then
            kept[w] = true
            walls[#walls + 1] = { x = w % 256, y = math.floor(w / 256) }
          end
        end
      end
    end
  end
  game.log(string.format("Build and Defend East: [walls] %d open squares, %d wall "
    .. "squares kept whole", #open, #walls))
end

local function mend_walls()
  for _ = 1, math.min(#walls, 60) do
    wall_at = wall_at % #walls + 1
    local w = walls[wall_at]
    if game.map_tile(w.x, w.y) ~= T.building
        and game.set_tile(w.x, w.y, T.building) then
      mended = mended + 1
      if mended == 1 or mended % 100 == 0 then
        game.log(string.format("Build and Defend East: [walls] mended %d, last "
          .. "%d,%d", mended, w.x, w.y))
      end
    end
  end
end

-- ---------------------------------------------------------------------
-- Round state.
local phase     = "build"             -- build, wave, creative, over
local phase_end = nil                 -- the tick the phase ends, nil for never
local wave      = 0                   -- the wave now on, or the last one
local beaten    = 0                   -- waves beaten
local best      = 0
local best_told = false
local wanted    = 0                   -- attackers there should be by now
local next_spawn_at = 0
local spawn_turn = 0                  -- which attack start is next
local landed    = 0                   -- attackers so far, for the pillboxes
local extra     = {}                  -- seat -> true: ours, but not a held one
local seat      = {}                  -- seat -> { state, at }; nil = free
local ready     = 0                   -- times "ready" was said, up to two
local defender_seat = {}
local had_tank  = {}                  -- player name -> true
local fence_told, build_told, refused = {}, {}, {}
local last_status = nil
local untidy    = false               -- attackers have been here since the last tidy

local function team_of(p)
  local s = p ~= nil and p >= 0 and game.lobby_slot(p) or nil
  return s and s.team or nil
end

-- A person rather than a bot, for "ready" and the messages.
local function is_person(p)
  local s = game.lobby_slot(p)
  return s ~= nil and s.connected and not s.bot and s.team == DEF
end

-- A defending bot, one a player added as a teammate.
local function is_mate(p)
  local s = game.lobby_slot(p)
  return s ~= nil and s.connected and s.bot and s.fielded and s.team == DEF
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

local function people()
  local n = 0
  for p = 0, game.max_tanks() - 1 do
    if is_person(p) then n = n + 1 end
  end
  return n
end

-- While people build the fort, its pillboxes are theirs to place: a bot
-- teammate does not take, move or repair one until the attack starts. With no person on the
-- team the bots may take them at once.
local function pills_kept()
  return phase == "build" and people() > 0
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
    return { shells = 20, mines = 0, armour = 40, trees = 2 }
  end
  had_tank[who] = true
  return { shells = 40, mines = MINES, armour = 40, trees = 20 }
end

-- The brain is told as well, in tell_mates. This stops a bot that drives over
-- a pillbox on its way somewhere else.
function can_capture(kind, n, p)
  if kind == "pill" and pills_kept() and is_mate(p) then return false end
  return nil
end

function can_respawn(p)
  if creative and team_of(p) == ATT then return false end
  return nil
end

-- A policy may not send a message, so a refusal is noted here and on_tick
-- tells the player.
function can_build(p, action, x, y)
  if action == "pill" and pills_kept() and is_mate(p) then return false end
  if team_of(p) == DEF and not inside(x, y) then
    refused[p] = is_person(p) or nil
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
-- outside the walls. So every tank is moved to the start itself, on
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

-- A bot teammate is told where the border is, so that it does not plan to go
-- out.
local knows_area = {}
local knows_kept = {}                 -- what it was last told of the pillboxes
local function tell_mates()
  local kept = pills_kept()
  for p = 0, game.max_tanks() - 1 do
    if not is_mate(p) then
      knows_area[p] = nil
    elseif not knows_area[p] or knows_kept[p] ~= kept then
      local area = string.format("%d:%d:%d:%d", CX - 14, CY - 15, EDGE - 1,
                                 CY + 15)
      -- Two calls, as one value has no room for both. A setting stays where
      -- it was put when a later table leaves it out.
      if game.bot_init(p, { cfg = "PILL_PICKUP_OFF=" .. tostring(kept)
          .. ";cfg=PILL_REPAIR_OFF=" .. tostring(kept) })
          and game.bot_init(p, { cfg = "STAY_AREA=" .. area }) then
        knows_area[p] = true
        knows_kept[p] = kept
        game.log(string.format("Build and Defend East: [fence] bot %d keeps to %s, "
          .. "pillboxes %s", p, area,
          kept and "left to the players" or "free to take"))
      end
    end
  end
end

local function keep_inside(tick)
  for p = 0, game.max_tanks() - 1 do
    if is_person(p) or is_mate(p) then
      local tank = game.tank(p)
      if tank ~= nil and not tank.dead and not inside(tank.mx, tank.my) then
        local sq = safe_square(tank.mx, tank.my)
        -- teleport changes the place only: armour and load stay as they are.
        if sq ~= nil then
          game.teleport(p, sq.x, sq.y)
          game.log(string.format(
            "Build and Defend East: [fence] seat %d at %d,%d put back on %d,%d",
            p, tank.mx, tank.my, sq.x, sq.y))
        else
          game.teleport_to_start(p)
        end
        if is_person(p) and tick >= (fence_told[p] or 0) then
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

-- A destroyed attacker still counts in Last Stand: it is waiting for its new
-- tank.
local function attackers_out()
  local n = 0
  for _, s in pairs(seat) do
    if s.state == "coming" or s.state == "here"
        or s.state == "dead" and not creative then
      n = n + 1
    end
  end
  return n
end

-- The orders a spawn carries. The seats were made ready at Hard. A seat's
-- brain is used again when the spawn's table is the one it was made with, and
-- its level is not looked at, so any other level has to be in the table for
-- the seat to get a brain that plays at it.
local spawn_orders = nil
if SKILL ~= "hard" then
  spawn_orders = { difficulty = SKILL }
  for k, v in pairs(ORDERS) do spawn_orders[k] = v end
end

-- Three starts on each time, so a small wave comes spread out.
local function next_start()
  local start = FIRST_ATTACK_START + spawn_turn % ATTACK_STARTS
  spawn_turn = spawn_turn + 3
  return start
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
  game.log(string.format("Build and Defend East: [pillbox] seat %d, attacker %d: %s",
    p, landed, given and ("brings pillbox " .. n) or "none to bring"))
end

-- The seat the next attacker takes: a held one while there is one, then one
-- nobody is in. The second answer is true for the latter.
local function open_seat()
  local empty = nil
  for p = 0, game.max_tanks() - 1 do
    if seat[p] == nil then
      local s = game.lobby_slot(p)
      if s == nil or not s.connected then
        empty = empty or p
      elseif s.team == ATT and s.bot and not s.fielded then
        return p, false
      end
    end
  end
  return empty, true
end

-- How many attackers there can be: every seat without a defender.
local function room()
  local n = game.max_tanks()
  for p = 0, game.max_tanks() - 1 do
    local s = game.lobby_slot(p)
    if s ~= nil and s.team ~= ATT then n = n - 1 end
  end
  return n
end

local function send_attacker(tick)
  local p, free = open_seat()
  if p == nil then return false end
  local start = next_start()
  local ask = { slot = p, start = start, loadout = "open", mode = "default",
                difficulty = SKILL, init = spawn_orders }
  if free then
    ask.team, ask.brain, ask.init = ATT, "GoalHunter", spawn_orders or ORDERS
  end
  if not game.spawn_bot(ask) then return false end
  extra[p] = free or nil
  seat[p] = { state = "coming", at = tick, start = start }
  untidy = true
  return true
end

local function send_away(p, tick)
  game.remove_bot(p)
  seat[p] = { state = "leaving", at = tick }
end

-- Follow each seat from its spawn to the moment it is free again. A roster
-- call is queued, so a seat is believed only once the roster shows it.
local function watch_seats(tick)
  for p = 0, game.max_tanks() - 1 do
    local s = seat[p]
    if s ~= nil then
      local slot = game.lobby_slot(p)
      local on_field = slot ~= nil and slot.bot and slot.fielded
      if s.state == "coming" and tick - s.at > secs(10) then
        seat[p] = nil                 -- it never landed; send another
      elseif s.state == "here" and not on_field then
        seat[p] = nil                 -- the host took the bot out
      elseif s.state == "dead" and not on_field then
        seat[p] = nil
      elseif s.state == "dead"
          and tick - s.at > secs(creative and 1.5 or 60) then
        send_away(p, tick)            -- in Last Stand, only if no tank came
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

-- After a test attack nothing of the attacker's may stay in the way. A pillbox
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
            "Build and Defend East: [tidy] pillbox %d moved inside the border", n))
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
  local before = wanted
  wanted = math.min(FIRST_WAVE + (wave - 1) * ADD_BOTS, room())
  local more = wanted - before
  next_spawn_at = tick
  local text = string.format("Wave %d: %d attacker%s", wave, wanted,
                             wanted == 1 and "" or "s")
  if wave > 1 and more > 0 then
    text = string.format("Wave %d: %d more attacker%s", wave, more,
                         more == 1 and "" or "s")
  end
  game.announce(text, 4)
  game.sound("big_explosion_far")
  game.log(string.format("Build and Defend East: [wave] %d starts, %d more, "
    .. "%d attackers in all, %d bases held", wave, more, wanted, bases_held()))
end

local function win_wave()
  beaten = wave
  game.score({ team = DEF }, beaten, "waves")
  game.log(string.format("Build and Defend East: [wave] %d beaten", wave))
  if beaten <= best then return end
  -- Saved now rather than at the end, so it stands if the host leaves.
  local first = best == 0
  best = beaten
  game.save_set(BEST_KEY, best)
  game.log(string.format("Build and Defend East: [best] saved %s = %d, reads %s",
    BEST_KEY, best, tostring(game.save_get(BEST_KEY))))
  if not first and not best_told then
    best_told = true
    game.message(string.format("New best on %s: %d waves.", difficulty, best))
  end
end

local function lose(tick)
  phase, phase_end = "over", nil
  local text = string.format("The fort fell in wave %d. Waves beaten: %d. "
    .. "Best on %s: %d.", wave, beaten, difficulty, best)
  if best_told or (beaten > 0 and beaten == best) then
    text = text .. " New best!"
  end
  game.log("Build and Defend East: [end] " .. text)
  -- A bot in a seat the lobby did not hold would play on in the next round.
  for p in pairs(extra) do game.remove_bot(p) end
  game.end_round(text, ATT)
end

local function run_wave(tick)
  if bases_held() == 0 then return lose(tick) end
  if attackers_out() < wanted and tick >= next_spawn_at
      and send_attacker(tick) then
    next_spawn_at = tick + secs(1)
  end
  if tick >= phase_end then
    win_wave()
    start_wave(tick)
  end
end

-- "Ready", said twice, skips the build time. With no person in the game
-- there is nobody to say it, so an open-ended build time ends by itself.
local function run_wait(tick)
  if ready >= 2 then
    start_wave(tick)
  elseif phase_end ~= nil and tick >= phase_end then
    if anybody_home() then
      start_wave(tick)
    else
      -- A server can run with nobody on it. The wait starts again.
      phase_end = tick + secs(math.max(BUILD_S, 10))
    end
  elseif phase_end == nil and people() == 0 then
    phase_end = tick + secs(10)
  end
end

-- ---------------------------------------------------------------------
-- What the players see. Last Stand has the panel: the wave, the time to the
-- next one, the attackers, the bases held, the best and how long the game has
-- run, in hours, minutes and seconds. Creative has only that last clock, and a status
-- line. Each is sent when it changes; the client runs both clocks by itself.
local started = 0                     -- the tick the round began at

-- The game time as h:mm:ss, or m:ss in the first hour. The client's timer does
-- not count hours, so from the first hour on the hours are a text that ends
-- where a timer of the minutes and seconds in this hour begins. That text has
-- the 0 a minute below ten needs. x is where the two meet.
local function clock_items(list, x, y, colour, size)
  local hours = math.floor((game.tick() - started) / secs(3600))
  local from = started + hours * secs(3600)
  if hours > 0 then
    local zero = game.tick() - from < secs(600) and "0" or ""
    list[#list + 1] = { "text", x, y, colour, size, "right",
                        hours .. ":" .. zero }
  end
  list[#list + 1] = { "timer", x, y, colour, size, "left", "up", from }
end

local function draw_panel()
  local list = {}
  local function put(y, colour, size, text)
    list[#list + 1] = { "text", 64, y, colour, size, "centre", text }
  end
  if creative then
    put(30, "white", "large", "CREATIVE")
    put(60, "grey", "small", "GAME TIME")
    local first_hour = game.tick() - started < secs(3600)
    clock_items(list, first_hour and 44 or 56, 72, "yellow", "large")
    return list
  end
  if phase == "wave" then
    put(5, "white", "large", "WAVE " .. wave)
    put(33, "grey", "small", "NEXT WAVE IN")
  else
    put(5, "white", "large", "BUILD!")
    put(33, "grey", "small", phase_end and "FIRST WAVE IN"
                             or "TAKE YOUR TIME")
  end
  if phase_end ~= nil then
    list[#list + 1] = { "timer", 64, 45, "yellow", "large", "centre", "down",
                        phase_end }
  end
  if phase == "wave" then
    put(68, "red", "normal", "ATTACKERS " .. wanted)
    put(83, "green", "normal", string.format("BASES %d OF %d", bases_held(),
                                             #fort_bases))
  else
    if ready == 1 then
      put(68, "red", "normal", "ARE YOU SURE?")
      put(83, "grey", "small", "TYPE \"READY\" AGAIN")
    elseif people() > 0 then
      put(68, "green", "normal", "ALL DONE?")
      put(83, "grey", "small", "TYPE \"READY\" TO START")
    end
  end
  if best > 0 then put(99, "grey", "small", "BEST WAVE " .. best) end
  list[#list + 1] = { "text", 64, 112, "white", "small", "right", "GAME TIME" }
  local first_hour = game.tick() - started < secs(3600)
  clock_items(list, first_hour and 68 or 82, 112, "white", "small")
  return list
end

local last_line = nil                 -- Creative's status line
local function show_status()
  if creative then
    local text = attackers_out() > 0 and "Creative - test attacker on its way in"
      or "Creative - type \"test\" for an attacker"
    if text ~= last_line then
      last_line = text
      game.status(text)
    end
  end
  local list, key = draw_panel(), {}
  for i, item in ipairs(list) do key[i] = tostring(item[#item]) end
  key = table.concat(key, " | ")
  if key ~= last_status then
    last_status = key
    game.panel(0, list)
    game.log("Build and Defend East: [panel] " .. key)
  end
end

-- ---------------------------------------------------------------------
-- Hooks.

function on_setup()
  find_fort()
  find_walls()
  -- The defenders' eight start dead in both modes, for them to place. The
  -- attackers can then bring eight more, which is all the game can hold.
  for n = 1, game.num_pills() do
    game.set_pill_armour(n, 0)
    game.log(string.format("Build and Defend East: [pillbox] %d starts with armour "
      .. "%d", n, game.pill(n).armour))
  end
end

function on_start()
  local held = 0
  started = game.tick()
  -- The line keep_inside stops players at. Only drawn.
  game.marker_line(0, EDGE, CY - 15, 31, "yellow", { team = DEF })
  for p = 0, game.max_tanks() - 1 do
    local s = game.lobby_slot(p)
    if s ~= nil and s.team == ATT and s.bot then
      -- One on the field already is left from a round the host stopped.
      if s.fielded then
        game.remove_bot(p)
      else
        held = held + 1
      end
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
  game.log(string.format("Build and Defend East: [start] %s, %s, %d held seats, "
    .. "build %ds, best read back %d", creative and "Creative" or "Last Stand",
    difficulty, held, BUILD_S, best))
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
  defender_seat[p] = nil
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
  elseif word == "ready" and phase == "build" then
    -- Any player may say it, and any player may say it the second time.
    ready = ready + 1
    game.log(string.format("Build and Defend East: [ready] %d, seat %d", ready, p))
    if ready == 1 then
      game.announce("ARE YOU SURE?", 4)
      game.message("ARE YOU SURE? Say ready one more time and the attack "
        .. "will commence.")
    end
  end
end

function on_tank_spawned(p)
  if not is_attacker(p) then
    land(p, home_start(p))
    return
  end
  local s = seat[p]
  if s ~= nil and (s.state == "coming" or s.state == "dead") then
    if s.state == "dead" then s.start = next_start() end
    s.state = "here"
    land(p, s.start)
    local tank = game.tank(p)
    game.log(string.format("Build and Defend East: [attacker] seat %d landed at %d,%d",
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
  game.log(string.format("Build and Defend East: [base] seat %d took base %d at tick "
    .. "%d, %d held", by, n, game.tick(), left))
end

-- He starts whole squares away, 32 at the most, so what is left of the time
-- is waited out before the script moves his start.
local chute = {}                      -- seat -> the tick to move it

local function chute_plan()
  -- World units a tick at fifty ticks a second, which is half game.tick().
  local square = 256 / game.rule("lgm_helicopter_speed") * 2
  local from = math.min(32, math.floor(secs(LGM_S) / square))
  return from, math.floor(secs(LGM_S) - from * square)
end

function on_lgm_died(p)
  if team_of(p) ~= DEF then return end
  local _, wait = chute_plan()
  chute[p] = game.tick() + wait
  game.log(string.format("Build and Defend East: [builder] seat %d lost at %d", p,
                         game.tick()))
end

local function send_builders(tick)
  for p, at in pairs(chute) do
    if tick >= at then
      -- Refused while the player's own tank is dead: asked again until it is
      -- taken, or until the builder has landed without it.
      if team_of(p) ~= DEF
          or game.builder_parachute(p, nil, nil, (chute_plan())) then
        chute[p] = nil
      else
        chute[p] = tick + secs(0.5)
      end
    end
  end
end

function on_lgm_landed(p)
  chute[p] = nil
  if team_of(p) == DEF then
    game.log(string.format("Build and Defend East: [builder] seat %d landed at %d",
                           p, game.tick()))
  end
end

function on_tank_killed(victim)
  local s = seat[victim]
  if s ~= nil and (s.state == "here" or s.state == "coming") then
    s.state, s.at = "dead", game.tick()
    game.log(string.format("Build and Defend East: [attacker] seat %d destroyed",
                           victim))
  end
end

local frame = 0
function on_tick(tick)
  mend_walls()
  if phase == "over" then return end
  frame = frame + 1
  keep_inside(tick)
  send_builders(tick)
  -- The rest does not need fifty looks a second.
  if frame % 5 ~= 0 then return end
  tell_mates()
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
