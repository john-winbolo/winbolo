-- Challenges
--
-- One player against one boss, on a small map. The host picks the boss. Every
-- boss is the same bot, GoalHunter, and what sets one apart from the next is a
-- habit: a named preset of the brain's own settings (constants.lua, PRESETS).
-- The rules and the physics are the same for both tanks.
--
-- Nothing the player sees before a win says that a boss has a habit of its
-- own, so the page and the messages must never give one away. After a win one
-- line hints at it.
--
-- The win: destroy the boss's tank LIVES times before you lose yours LIVES
-- times, or hold every base. Every lost tank counts, whatever destroyed it.
-- The script ends the round itself in both cases, so that a win by bases is
-- saved too.
--
-- The map is written by a script and centred on square 126, 126, so the game
-- does not shift it when it loads. Its starts come in turn: 1, 3 and 5 are on
-- the west side, 2, 4 and 6 on the east.

local PLAYER_TEAM = 1
local BOSS_TEAM   = 2
local LIVES       = 3
local END_TICKS   = 600       -- game.tick() counts 100 to the second

-- The squares Shelly keeps to: the boss's own side of the map.
local HOME_AREA   = "130:105:150:147"

-- Easiest first; the page lists them in this order. preset is the habit and
-- level is how well the bot shoots and drives. pills is where it wants its
-- pillboxes, in percent: at the back, at the front, past the front, and (when
-- there is a fourth) kept in the tank.
local BOSSES = {
  { name = "Wally",  preset = "wally",  level = "easy",
    hint = "Wally always did like an open view." },
  { name = "Lance",  preset = "lance",  level = "medium", pills = "0/0/100",
    hint = "Lance never could keep that builder at home." },
  { name = "Basil",  preset = "basil",  level = "hard",
    hint = "Basil never could say no to a base." },
  { name = "Carrie", preset = "carrie", level = "hard", pills = "10/25/5/60",
    hint = "Carrie never travels light. You were the patient one." },
  { name = "Shelly", preset = "shelly", level = "hard", area = HOME_AREA,
    hint = "Shelly never did get out much." },
  { name = "Max",    level = "hard",
    hint = "Max has no bad habits. That was all you." },
}

-- For a test with a bot in the player's seat: true lets a bot save a win,
-- which only a person does in play.
local BOTS_COUNT = false

local boss                    -- the entry of BOSSES the host picked
local key                     -- what its saved values are named after
local seat                    -- the boss's seat, once it is on the field
local held                    -- a held seat still to be put on the field
local spare      = false      -- no held seat: ask for a free one
local player                  -- the player's seat
local lost       = { player = 0, boss = 0 }
local started                 -- the tick the fight began
local ending                  -- the tick the round ends, once it is decided
local end_text, end_team

local function clock(ticks)
  local s = math.floor(ticks / 100)
  return string.format("%d:%02d", math.floor(s / 60), s % 60)
end

local function show_score()
  if player ~= nil then game.score(player, lost.boss, "KILLS") end
  if seat ~= nil then game.score(seat, lost.player, "KILLS") end
  if ending ~= nil then return end
  game.status(string.format("You %d   %s %d   First to %d", lost.boss,
                            boss.name, lost.player, LIVES))
end

local function init_table()
  if boss.preset == nil then return nil end
  return { preset = boss.preset, portfolio = boss.pills,
           cfg = boss.area and "STAY_AREA=" .. boss.area or nil }
end

local function field_boss()
  local ask = { mode = "default", difficulty = boss.level, name = boss.name,
                init = init_table() }
  if held ~= nil then
    ask.slot = held
  else
    -- A server with no lobby has no held seat, so the boss takes a free one.
    ask.team, ask.brain = BOSS_TEAM, "GoalHunter"
  end
  held, spare = nil, false
  local ok, code, why = game.spawn_bot(ask)
  if not ok then
    game.log(string.format("%s not fielded, %s %s", boss.name,
                           tostring(code), tostring(why)))
  end
end

local function finish(won, how)
  if ending ~= nil then return end
  local now = game.tick()
  local took = now - (started or now)
  ending = now + END_TICKS
  end_team = won and PLAYER_TEAM or BOSS_TEAM
  local t = player ~= nil and game.tank(player) or nil
  if won then
    local head = "You beat " .. boss.name .. " in " .. clock(took) .. "."
    if t ~= nil and (BOTS_COUNT or not t.bot) then
      local secs = math.max(1, math.floor(took / 100))
      local best = game.save_get("best_" .. key)
      game.save_set("beat_" .. key, true)
      if best == nil or secs < best then
        game.save_set("best_" .. key, secs)
        if best ~= nil then head = head .. " New best!" end
      end
      game.log(string.format("best_%s was %s, reads %s", key,
                             tostring(best),
                             tostring(game.save_get("best_" .. key))))
    end
    game.announce(head, 6, nil, "top")
    game.message(boss.hint)
    end_text = head .. " " .. boss.hint
  else
    game.announce(boss.name .. " wins this one.", 6, nil, "top")
    end_text = boss.name .. " won " .. how .. ". Press Start to try again."
  end
  game.status(won and "You win" or boss.name .. " wins")
  game.log(string.format("%s %s after %s %s, %d to %d", boss.name,
                         won and "lost" or "won", clock(took), how, lost.boss,
                         lost.player))
end

-- ---------------------------------------------------------------------
-- Hooks

function on_setup()
  boss = BOSSES[1]
  for _, b in ipairs(BOSSES) do
    if b.name == game.setting("boss") then boss = b end
  end
  key = boss.name:lower()
end

function on_start()
  local there = false         -- a round started again can find the boss there
  for p = 0, game.max_tanks() - 1 do
    local slot = game.lobby_slot(p)
    if slot ~= nil and slot.bot and slot.team == BOSS_TEAM then
      if slot.fielded then there = true else held = held or p end
    end
  end
  spare = held == nil and not there
  game.log(string.format("%s, saved best %s", boss.name,
                         tostring(game.save_get("best_" .. key))))
  show_score()
end

function on_tick(tick)
  if ending ~= nil then
    if tick >= ending then game.end_round(end_text, end_team) end
    return
  end
  if held ~= nil or spare then field_boss() end
end

function on_tank_spawned(p, mx, my, respawn)
  if respawn then return end
  local slot = game.lobby_slot(p)
  if slot ~= nil and slot.bot and seat == nil and p ~= player and
     slot.name:sub(1, #boss.name) == boss.name then
    seat = p
    started = game.tick()
    game.announce(boss.name .. ". First to " .. LIVES .. ".", 4, nil, "top")
  elseif player == nil then
    player = p
    if slot ~= nil and slot.team ~= PLAYER_TEAM then
      game.set_team(p, PLAYER_TEAM)
    end
  end
  show_score()
end

function on_tank_killed(victim)
  if ending ~= nil or started == nil then return end
  -- A round started again over a running one takes the old tanks off first.
  if game.tick() - started < 200 then return end
  if victim == seat then
    lost.boss = lost.boss + 1
  elseif victim == player then
    lost.player = lost.player + 1
  else
    return
  end
  show_score()
  if lost.boss >= LIVES then
    finish(true, "on tanks")
  elseif lost.player >= LIVES then
    finish(false, "on tanks")
  end
end

function on_base_captured(n, old, new)
  if ending ~= nil or (new ~= player and new ~= seat) then return end
  for b = 1, game.num_bases() do
    local base = game.base(b)
    if b ~= n and base ~= nil and base.owner ~= new then return end
  end
  finish(new == player, "by taking every base")
end

function on_player_leave(p)
  if p == player then player = nil end
end

-- ---------------------------------------------------------------------
-- Policies

function on_choose_start(p)
  local side = p == seat and 2 or 1
  if seat == nil and player ~= nil and p ~= player then side = 2 end
  return side + 2 * math.random(0, 2)
end

-- on_base_captured ends the round, so that the win is saved.
function allow_base_win()
  return false
end

function can_ally()
  return false
end

function allow_extra_teams()
  return false
end

-- ---------------------------------------------------------------------

local list, names = { type = "column" }, {}
for i, b in ipairs(BOSSES) do
  local k = b.name:lower()
  names[i] = b.name
  list[i] = {
    type = "option", setting = "boss", value = b.name,
    { type = "row",
      { type = "check", on = "save.beat_" .. k },
      { type = "text", text = b.name, weight = 1 },
      { type = "text", color = "muted",
        text = "Best {save.best_" .. k .. ":time|none yet}" } },
  }
end

scenario = {
  name = "Challenges",
  description = "You against one boss at a time, from Wally up to Max. "
    .. "Each one plays its own way. Work out how to beat it.",
  api     = 1,
  author  = "WinBolo",
  updated = "2026-12-28T02:00Z",
  kind    = "scenario",
  game    = "open",
  needs_bots = true,

  lobby = {
    max_players = 1,
    time_limit = 0,
    teams = {
      { id = PLAYER_TEAM, bots = 0, max_bots = 0 },
      { id = BOSS_TEAM, bots = 1, max_bots = 1, fielded = false,
        brain = "GoalHunter", mode = "default", difficulty = "hard" },
    },
  },

  settings = {
    { id = "boss", label = "Boss", type = "choice", choices = names,
      default = names[1] },
  },

  page = {
    { type = "row",
      { type = "fact", label = "Players", value = "You against one boss" },
      { type = "fact", label = "Length", value = "About 10 minutes" } },
    { type = "heading", text = "Pick a boss" },
    list,
    { type = "rule", text = "The easiest is at the top and the hardest is at "
      .. "the bottom. You can try them in any order." },
    { type = "rule", text = "Each boss plays its own way. Watch what it does "
      .. "and use it." },
    { type = "rule", text = "Every tank you lose counts, even one that "
      .. "sinks." },
    { type = "goal", text = "Destroy the boss's tank " .. LIVES .. " times "
      .. "before you lose yours " .. LIVES .. " times, or take every base." },
  },

  callbacks = {
    on_setup = "Finds the boss the host picked.",
    on_start = "Finds the seat the boss will take.",
    on_tick = "Puts the boss on the field, and ends the round once it is decided.",
    on_tank_spawned = "Notes which tank is the player and which is the boss.",
    on_tank_killed = "Counts the lost tanks and decides the fight.",
    on_base_captured = "Decides the fight when one tank has every base.",
    on_player_leave = "Forgets a player who left.",
    on_choose_start = "The player starts in the west and the boss in the east.",
    allow_base_win = "The script ends the round itself, so that the win is saved.",
    allow_extra_teams = "There are only the player and the boss.",
    can_ally = "The player and the boss cannot be allies.",
  },
}
