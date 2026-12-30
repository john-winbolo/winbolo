-- =========================================================================
-- Bot Personalities: a mod that brings six bots with a habit of their own.
--
-- The habits are the ones the bosses of the Challenges scenario have. Each is
-- a mode of GoalHunter (modes.txt), and a mode there with
-- mod = BotPersonalities.scenario.lua is one the lobby offers only while this
-- mod is on the round's list. Max has no habit: he is the plain bot. The
-- rules and the physics are the same for every tank, and a bot keeps the
-- difficulty the lobby gave it.
--
-- WHO GETS ONE. The page under the map adds any number of each to the lobby,
-- and a bot's own Mode list changes one afterwards. A bot in any other mode
-- plays as it does without the mod. A bot another script fields (an attacker
-- of Build and Defend, say) is left alone.
--
-- WHAT THIS SCRIPT ADDS TO THE MODE. A mode is a set of numbers in the
-- brain. Three of the six need something that is not one of those: Lance and
-- Carrie where they want their pillboxes, and Shelly her home.
--
-- SHELLY'S HOME. She keeps to one part of the map, which depends on the map:
-- the box round where she starts and the nearest quarter of the bases, with
-- a few squares to spare. Her route finder never crosses the edge of it, so if
-- she comes back from a lost tank outside it, she gets a new home there.
--
-- THE PANEL lists every bot beside its mode, a block for each team. The host
-- can turn it off, with the lines at the start, for a guessing game.
--
-- kind = "mod", bound = false: it leaves the win condition alone and plays on
-- any map.
-- =========================================================================

-- key is the mode's in modes.txt. pills is where the bot wants its pillboxes,
-- in percent: at the back, at the front, past the front, and (when there is a
-- fourth) kept in the tank.
local HABITS = {
  { key = "wally", name = "Wally",
    about = "Takes pillboxes with no wall in front of him." },
  { key = "lance", name = "Lance", pills = "0/0/100",
    about = "Sends his builder far out to put pillboxes beside enemy bases." },
  { key = "basil", name = "Basil",
    about = "Drives at bases that enemy pillboxes are watching." },
  { key = "carrie", name = "Carrie", pills = "10/25/5/60",
    about = "Carries her pillboxes for a long time." },
  { key = "shelly", name = "Shelly", home = true,
    about = "Stays near home and packs her pillboxes round it." },
  { key = "max", name = "Max",
    about = "Has no weak habit." },
}
local HOME_MARGIN = 8         -- squares round Shelly's bases
local TRY_EVERY   = 25        -- ticks between tries at a bot not ready yet
local GIVE_UP     = 3000      -- ticks after which a bot is left as it is

local settings, list = {}, { type = "column" }
for _, h in ipairs(HABITS) do
  local id = "n_" .. h.key
  settings[#settings + 1] = { id = id, label = h.name .. " bots to add",
                              type = "int", min = 1, max = 8, default = 1 }
  list[#list + 1] = {
    type = "row",
    { type = "setting", setting = id, label = h.name, weight = 1 },
    { type = "button", text = "Add", add_bot = h.key,
      count = "{setting." .. id .. "}", team = "{setting.team}" } }
  list[#list + 1] = { type = "text", color = "muted", text = h.about }
end
settings[#settings + 1] = { id = "team", label = "Add them to team (0 = any)",
                            type = "int", min = 0, max = 16, default = 0 }
settings[#settings + 1] = { id = "tell", label = "Show which bot is which",
                            type = "bool", default = true }

scenario = {
  name = "Bot Personalities",
  description = "Adds bots with a habit of their own: Wally, Lance, Basil, "
    .. "Carrie, Shelly and Max. Works on any map.",
  api = 1,
  author = "WinBolo",
  updated = "2026-12-28T09:00Z",
  kind = "mod",
  bound = false,

  settings = settings,

  page = {
    { type = "heading", text = "Add bots" },
    { type = "setting", setting = "team" },
    list,
    { type = "text", color = "muted",
      text = "A bot's Mode in its settings changes it to another." },
    { type = "setting", setting = "tell" },
  },

  callbacks = {
    on_start = "Reads the mode of every bot in the lobby.",
    on_tank_spawned = "Gives Shelly a new home if she comes back far from the old one.",
    on_player_leave = "Forgets a bot that left.",
    on_team_changed = "Puts a bot under its new team on the panel.",
    on_tick = "Gives Lance, Carrie and Shelly the rest of their habit as soon as each is ready.",
  },
}

local waiting = {}            -- seat -> { habit, since }
local chosen  = {}            -- seat -> habit
local given   = {}            -- seat -> the habit it has taken, for the panel
local redraw  = false         -- the panel is out of date
local homes   = {}            -- seat -> Shelly's box, { x1, y1, x2, y2 }

-- The panel is 128 high and a small line takes 8, so a full game of bots
-- leaves out the title and then the team lines.
local ROW, PANEL = 8, 128

local function draw_panel()
  local teams, order, bots = {}, {}, 0
  for p = 0, game.max_tanks() - 1 do
    local slot = given[p] ~= nil and game.lobby_slot(p) or nil
    if slot ~= nil then
      if teams[slot.team] == nil then
        teams[slot.team] = {}
        order[#order + 1] = slot.team
      end
      table.insert(teams[slot.team], p)
      bots = bots + 1
    end
  end
  table.sort(order)
  local list = {}
  local room  = math.floor(PANEL / ROW)
  local heads = bots + #order <= room
  local title = bots > 0 and heads and bots + #order + 2 <= room
  local y = 0
  if title then
    list[1] = { "text", 64, 0, "white", "normal", "centre", "PERSONALITIES" }
    y = 2 * ROW
  end
  for _, team in ipairs(order) do
    if heads then
      list[#list + 1] = { "text", 2, y, "grey", "small", "left",
                          "TEAM " .. team }
      y = y + ROW
    end
    for _, p in ipairs(teams[team]) do
      list[#list + 1] = { "name", 6, y, "white", "small", "left", p }
      list[#list + 1] = { "text", 126, y, "yellow", "small", "right",
                          given[p].name }
      y = y + ROW
    end
  end
  -- The server takes only so many panels a second. One it refuses is sent
  -- again at the next look.
  local ok, code = game.panel(0, list)
  redraw = not ok
  game.log(string.format("Bot Personalities: panel, %d bots, %s", bots,
                         ok and "drawn" or tostring(code)))
end

-- Reads what the lobby made of the bot in seat p. A mode that is not one of
-- the six goes on the panel by its own name and gets nothing.
local function pick(p)
  if chosen[p] ~= nil then return end
  local key = game.bot_mode(p)
  if key == nil then return end
  local habit
  for _, h in ipairs(HABITS) do
    if h.key == key then habit = h end
  end
  habit = habit or { name = key:sub(1, 1):upper() .. key:sub(2), plain = true }
  chosen[p] = habit
  waiting[p] = { habit = habit, since = game.tick() }
end

-- The box round square x, y and the nearest quarter of the bases, as
-- GoalHunter's STAY_AREA wants it.
local function home_area(x, y)
  local near = {}
  for n = 1, game.num_bases() do
    local b = game.base(n)
    if b ~= nil then
      near[#near + 1] = { x = b.x, y = b.y, n = n,
                          d = (b.x - x) ^ 2 + (b.y - y) ^ 2 }
    end
  end
  table.sort(near, function(a, b)
    if a.d ~= b.d then return a.d < b.d end
    return a.n < b.n
  end)
  local x1, y1, x2, y2 = x, y, x, y
  for i = 1, math.ceil(#near / 4) do
    x1, x2 = math.min(x1, near[i].x), math.max(x2, near[i].x)
    y1, y2 = math.min(y1, near[i].y), math.max(y2, near[i].y)
  end
  return { math.max(1, x1 - HOME_MARGIN), math.max(1, y1 - HOME_MARGIN),
           math.min(254, x2 + HOME_MARGIN), math.min(254, y2 + HOME_MARGIN) }
end

-- True when the bot has its habit, or needs nothing done to it.
local function hand_over(p, habit)
  local box, area
  if habit.home then
    local t = game.tank(p)
    -- A tank just back can read square 0, 0 for a moment.
    if t == nil or t.dead or t.mx < 1 or t.my < 1 then return false end
    box = home_area(t.mx, t.my)
    area = table.concat(box, ":")
  end
  if habit.pills ~= nil or area ~= nil then
    local ok, code = game.bot_init(p, {
      portfolio = habit.pills,
      cfg = area and "STAY_AREA=" .. area or nil })
    if not ok then return false, code end
  end
  homes[p] = box
  local slot = game.lobby_slot(p)
  local name = slot ~= nil and slot.name or "Seat " .. p
  game.log(string.format("Bot Personalities: seat %d, %s, is %s%s", p, name,
                         habit.name, area and ", home " .. area or ""))
  if game.setting("tell") and given[p] == nil then
    given[p] = habit
    if not habit.plain then
      game.message(name .. " plays like " .. habit.name .. ".")
    end
    redraw = true
  end
  return true
end

function on_start()
  waiting, chosen, given, homes = {}, {}, {}, {}
  redraw = false
  for p = 0, game.max_tanks() - 1 do
    local slot = game.lobby_slot(p)
    if slot ~= nil and slot.bot and slot.fielded then pick(p) end
  end
end

function on_tank_spawned(p, mx, my, respawn, scripted)
  local h = homes[p]
  if h ~= nil and (mx < h[1] or my < h[2] or mx > h[3] or my > h[4]) then
    waiting[p] = { habit = chosen[p], since = game.tick() }
  end
  if respawn or scripted then return end
  local slot = game.lobby_slot(p)
  if slot ~= nil and slot.bot then pick(p) end
end

function on_player_leave(p)
  waiting[p], chosen[p], homes[p] = nil, nil, nil
  if given[p] ~= nil then
    given[p] = nil
    redraw = true
  end
end

function on_team_changed()
  if next(given) ~= nil then redraw = true end
end

function on_tick(tick)
  if tick % TRY_EVERY ~= 0 then return end
  for p = 0, game.max_tanks() - 1 do
    local w = waiting[p]
    if w ~= nil then
      local done, code = hand_over(p, w.habit)
      if done then
        waiting[p] = nil
      elseif tick - w.since > GIVE_UP then
        waiting[p] = nil
        game.log(string.format("Bot Personalities: seat %d never took %s, %s",
                               p, w.habit.name, tostring(code)))
      end
    end
  end
  if redraw then draw_panel() end
end
