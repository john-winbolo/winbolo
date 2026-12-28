-- Virus
--
-- Everybody starts on the same side. Ten seconds in one of them turns, and
-- from there every tank that dies comes back infected: which side you are on
-- is decided by who has killed you rather than by what the lobby put you on.
-- The round ends when the last survivor turns, or when the clock runs out (ten
-- minutes unless the host sets another length in the lobby) with one still
-- standing. A last survivor shot dead is watched go up first: the round ends
-- when their tank's explosion has played out, not the moment they die.
--
-- The two sides are the same tank. The one exception is the first to turn,
-- who at first is half again as quick, turns and accelerates harder, and is
-- harder to kill than anybody: a full tank of armour that gives way in ten
-- hits rather than eight, and a gun as good as anybody's. The edge shrinks as
-- the horde grows: each infected seat halves what they have over a small edge
-- that stays (ZERO_BOOST), and it grows back if infected leave. They keep it
-- all round long and on every life, and nobody else is given it while they
-- are in the horde, not even if they leave. The one time it moves is when the whole horde has left:
-- the virus starts again, and the new first one to turn is given it. Every
-- other infected tank is the classic tank with a full tank of armour, and
-- the last survivor is the classic tank too. The infected come back three
-- seconds after they die, which is what makes the horde a horde: a survivor
-- who wins a fight has bought a few seconds, not a kill.
--
-- The map belongs to the survivors. Only they capture a base or a pillbox,
-- and only they carry mines. The infected have the ground and nothing on it,
-- and a trickle of shells so that an empty gun is not the end of them. They
-- come back with no trees, but they build like anyone else: their builder
-- farms trees and builds walls, roads and boats. The horde needs that to
-- storm the survivors' base and to get past a carpet of mines.
--
-- What a survivor owns does not change sides with them when they turn: their
-- pillboxes, standing or carried, and their bases go to the nearest survivor
-- still alive, so a fort stays with the survivors rather than being turned
-- around on them.
--
-- Nobody can hurt their own side. Friendly fire would otherwise be the quickest
-- way to end the round, and a survivor shot by a survivor would join the horde
-- for it. A survivor killed by an infected tank's shell turns. A survivor who
-- dies within the bite time (1 second by default) after an infected shell hit
-- them also turns, whatever killed them. Any other death (drowning, a mine, a
-- pillbox) only kills them, and they come back a survivor. The help below and
-- deep sea turn a survivor without a death.
--
-- The host can change that in the lobby with two settings. "Drowning infects"
-- is off by default and "Bite time" is 1 second by default; a bite time of 0
-- leaves an infected shell kill as the only death that turns a survivor.
-- "Drowning infects" turns a survivor who drowns. The turn is credited to the
-- infected tank whose shell last hit them, if that was in the last few seconds,
-- and to nobody otherwise. "Bite time" makes every infected shell a bite: a
-- survivor it hits is bitten for that many seconds, and each new hit starts the
-- count again. A survivor who dies while bitten turns, whatever killed them,
-- and the infected tank that bit them is credited. That holds for drowning too,
-- so a bitten survivor who drowns turns even with "Drowning infects" off. Their
-- screen counts the bite down. A survivor who outlasts it has recovered and is
-- told so, and the next hit is a new bite.
--
-- Until the horde has made its first kill it is helped. Every minute that goes
-- by without one, another survivor picked at random turns where they stand, and
-- everybody is told why. The first kill by an infected shell ends the help for
-- the rest of the round, and so does the first bite or drowning that turns a
-- survivor with an infected tank credited. The last survivor is never taken this way: the round
-- ends in a fight or on the clock, not on a draw.
--
-- A bot plays the round the way it plays any game, with one thing taken away:
-- on the infected side it never picks a base to refuel at, because no base
-- refuels the horde. Nothing else about how a bot plays is changed, on either
-- side.
--
-- For the last ninety seconds every infected player's panel is a compass that
-- points at the nearest survivor, which is the last survivor once only one is
-- left. A round that has come down to one player sitting in a wood has stopped
-- being played, so the clock takes the hiding place away rather than the
-- scenario waiting it out. The host can change the ninety in the lobby.
--
-- Deep sea is no hiding place either. Once the first one has turned, a
-- survivor who stays on deep sea for ten seconds turns where they are, the same
-- as any other turn, even the last survivor. Their screen counts the seconds
-- down, and leaving the deep sea starts the count again. The host can change
-- the ten in the lobby. Every start is on deep sea, so a survivor who has just
-- respawned is not counted until they first reach land, or until twenty
-- seconds have gone by, whichever comes first: a death that did not turn
-- them must not lead to a deep sea turn straight after the respawn.
--
-- Nothing here names a square, a pillbox or a base, so it plays over whatever
-- map the host has committed.

local SURVIVORS = 1
local INFECTED  = 2

local ROUND_SECONDS   = 600   -- the whole round; a lobby setting, in minutes
local HEAD_START      = 10    -- before the first one turns
local WARNING_SECONDS = 3     -- what the first one is told, and nobody else
local HELP_EVERY      = 60    -- seconds with no infected kill before another turns
local FEED_EVERY      = 2     -- seconds between points of armour for the infected
local SHELL_EVERY     = 0.25  -- seconds between shells for the infected
local REFRESH_SECONDS = 0.2   -- how often the deep sea clock and compass run
local SPAWN_GRACE     = 20    -- seconds a respawned survivor has to reach land
                              -- before the deep sea clock counts them
local TICKS_PER_SEC   = 100   -- game.tick() counts a hundred to the second
local BOOM_SECONDS    = 3     -- from the last survivor's death to the end of
                              -- the round, so their explosion plays out

-- The defaults of five more lobby settings (scenario.settings at the bottom
-- of the file declares them from these values). on_start puts the host's
-- choice over them.
local COMPASS_SECONDS    = 90   -- the tail of the round the horde has a compass
                                -- in; 0 is no compass
local DEEP_WATER_SECONDS = 10   -- how long a survivor can stay on deep sea
local ZERO_HUMAN         = "No" -- who turns first, the lobby's choice:
                                -- "Yes" a person when one is playing; "No"
                                -- a bot when one is playing; "Random" any
                                -- seat, person or bot.
local DROWN_INFECTS      = false -- a survivor who drowns turns
local BITE_SECONDS       = 1    -- how long an infected shell's bite lasts;
                                -- 0 is no bite. A bitten survivor who dies
                                -- turns, drowning included, even with
                                -- DROWN_INFECTS off: the bite wins.

local DROWN_CREDIT_SECONDS = 5  -- how recent an infected shell has to be for
                                -- its tank to be credited with a drowning

-- What a survivor whose bite runs out is told, on their own screen.
local RECOVERED_TEXT = "Recovered! The bite wore off."

-- What an infected tank comes back with, and the most the trickle feeds it
-- to: a full tank of shells.
local function infected_shells()
  return game.rule("tank_full_shells")
end

-- What the first one to turn is handed, and nobody else. Percentages of the
-- classic tank. Reload and dealt are 100, a gun as good as anybody's; taken
-- prices every blow they take, and a full tank's armour gives way in eight
-- hits, so 80 is ten. The whole set is replaced rather than merged, so every
-- field is written out, and an empty table is the classic tank.
--
-- The edge shrinks as the horde grows. With n infected seats, the first one
-- included, each field is floor + (full - floor) x half^(n - 1), rounded to
-- a whole percent: the full set alone, half way to the floor at two, and
-- close to the floor by five or six. The floor is still a small edge. Speed
-- goes 145, 128, 119, 114, 112, ... towards 110.
local ZERO_BOOST = {
  full  = { speed = 145, accel = 150, turn = 125,
            reload = 100, dealt = 100, taken = 80 },
  floor = { speed = 110, accel = 110, turn = 105,
            reload = 100, dealt = 100, taken = 95 },
  half  = 0.5,     -- what is left of the edge over the floor per infected
}

local SCORE_ALIVE  = "ALIVE"
local SCORE_INFECTED = "INFECTED"

-- The panel square is 128 units on a side, origin top left.
local TITLE_H     = 14
local CLOCK_Y     = 17
local HEAD_Y      = 31        -- the two column headings, under the clock
local ROSTER_Y    = 42
local ROSTER_STEP = 9         -- small text is eight units tall
local ROSTER_ROWS = 9         -- as many rows as fit under ROSTER_Y
local COL_W       = 64        -- two columns, each half the square
local COL_PAD     = 3         -- from a column's edge to its text
local SMALL_EM    = 8         -- small text height in units, which is its em

-- The compass, which takes the roster's place on an infected player's panel.
-- The title and the clock stay where they are, and the rose sits under them.
local CX, CY, RADIUS = 64, 66, 24
local STATUS_Y    = 96        -- who the needle points at, and how far off
local COUNT_Y     = 108       -- how many survivors are left

local side    = {}            -- seat -> SURVIVORS or INFECTED
local turned  = {}            -- seat -> how many it has turned
local lived   = {}            -- seat -> seconds it lasted
local handed  = {}            -- seat -> the word a bot's brain was last handed
local wet     = {}            -- seat -> the tick a survivor went onto deep sea
local warned  = {}            -- seat -> the deep sea warning is on its screen
local fresh   = {}            -- seat -> the tick a respawned survivor's deep sea
                              -- clock starts, if they have not reached land
local drawn   = {}            -- seat -> what its panel was last sent, as a key
local heir_of = {}            -- seat -> who got its pillboxes when it turned
local shot_by = {}            -- seat -> the infected seat whose shell last hit
                              -- this survivor
local shot_at = {}            -- seat -> the tick of that hit
local bite    = {}            -- seat -> the tick a survivor's bite runs out
local bite_on = {}            -- seat -> the bite count is on its screen
local roster  = nil           -- the roster panel, while it is sent seat by seat
local roster_n = 0            -- counts roster panels, to tell a seat is behind
local elapsed = 0
local running = false
local over    = false
local ending  = false         -- the round is decided and waits on an explosion
local compass_on = false      -- the horde has a compass on the survivors
local loose   = false         -- the first one has turned
local first_kill = false      -- an infected tank has turned somebody by a kill
local helper  = nil           -- the help's waiting timer, while there is one
local ends_at = 0             -- the tick the round ends on, for the panel clock
local zero    = nil           -- the first to turn, once one has been picked
local alone   = nil           -- the last survivor, once there is one
local boosted = nil           -- the seat that holds the first one's numbers
local boosted_mods = nil      -- the set boosted was last handed
local crushed = {}            -- pill -> true, run over by the horde, to go
local razed   = {}            -- base -> true, run over by the horde, to go

-- A seat that is in the round: on the roster, and on the field rather than
-- held. A seat held for a bot is on the roster and has no tank.
local function in_round(p)
  local slot = game.lobby_slot(p)
  return slot ~= nil and slot.connected and slot.fielded
end

local function name_of(p)
  local t = game.tank(p)
  if t ~= nil and t.name ~= "" then
    return t.name
  end
  local slot = game.lobby_slot(p)
  if slot ~= nil and slot.name ~= "" then
    return slot.name
  end
  return "Somebody"
end

-- Everybody on one side, in seat order. The script's own table is what says
-- which side a seat is on: game.set_team has told the server, but this is the
-- answer the hooks and the policies are written against and it is never behind.
local function roll(s)
  local out = {}
  for p = 0, game.max_tanks() - 1 do
    if side[p] == s and in_round(p) then
      out[#out + 1] = p
    end
  end
  return out
end

-- A survivor's score is the seconds they have lasted; an infected one's is how
-- many they have turned. The label changes with the side, so the scoreboard says
-- which one a player is on without being told.
local function post_score(p)
  if side[p] == INFECTED then
    game.score(p, turned[p] or 0, SCORE_INFECTED)
  elseif side[p] == SURVIVORS then
    game.score(p, lived[p] or 0, SCORE_ALIVE)
  end
end

-- The first one's numbers for the horde as it is now (ZERO_BOOST): every
-- field, worked out from the number of infected seats in the round.
local function zero_mods()
  local n = math.max(1, #roll(INFECTED))
  local keep = ZERO_BOOST.half ^ (n - 1)
  local out = {}
  for k, full in pairs(ZERO_BOOST.full) do
    local floor = ZERO_BOOST.floor[k]
    out[k] = math.floor(floor + (full - floor) * keep + 0.5)
  end
  return out
end

local function same_mods(a, b)
  if a == nil or b == nil then
    return false
  end
  for k, v in pairs(ZERO_BOOST.full) do
    if a[k] ~= b[k] then
      return false
    end
  end
  return true
end

-- Hands the first one to turn their numbers once they are infected, and takes them
-- off any seat that held them and is not the first one any more, which is the
-- old first one when the virus starts again. The engine keeps a tank's
-- modifiers across a respawn and only clears them when the tank is made new,
-- on a join or a new round, so this is called when zero changes, on a turn
-- and whenever the number of infected changes (the numbers shrink as the
-- horde grows), and does nothing when nothing has changed. Only this function
-- and the net in on_tank_spawned ever set modifiers, and the net only hands
-- the current set back to boosted, so every seat but boosted is the classic
-- tank.
local function crown_zero()
  if boosted ~= nil and boosted ~= zero then
    game.set_modifiers(boosted, {})
    boosted = nil
    boosted_mods = nil
  end
  if zero ~= nil and side[zero] == INFECTED then
    local mods = zero_mods()
    if boosted ~= zero or not same_mods(mods, boosted_mods) then
      game.set_modifiers(zero, mods)
      boosted = zero
      boosted_mods = mods
    end
  end
end

local function whole(n)
  return math.floor(n + 0.5)
end

-- A place in squares as the world units a needle_to points at, held to the
-- map.
local function world(squares)
  return math.max(0, math.min(65535, whole(squares * 256)))
end

-- Takes a survivor's deep sea count off: the clock starts again the next time
-- they go onto deep sea, and the warning comes off their screen.
local function dry_off(p)
  wet[p] = nil
  if warned[p] then
    warned[p] = nil
    game.announce("", 0, p)
  end
end

-- Takes a survivor's bite off, and its count off their screen. The last
-- infected hit stays on record unless all is set, for a drowning soon after.
local function forget_bite(p, all)
  bite[p] = nil
  if bite_on[p] then
    bite_on[p] = nil
    game.announce("", 0, p)
  end
  if all then
    shot_by[p] = nil
    shot_at[p] = nil
  end
end

-- How wide a string draws in small text, in panel units. The panel has no clip
-- of its own and the font is the player's, so this is an estimate from Inter's
-- advance widths, the default font, rounded up. A monospace font is narrower
-- than this, so a name cut to fit here fits there too.
local function glyph_em(c)
  if c:find("^[ijlI%.,:;'!|]$") then return 0.30 end
  if c:find("^[frt1 %(%)%[%]%-]$") then return 0.42 end
  if c:find("^[mwMW@]$") then return 1.00 end
  if c:find("^%u$") then return 0.76 end
  return 0.64
end

-- The character at byte i of s: an ASCII byte, a UTF-8 lead byte with up to
-- three continuation bytes, or, when the byte starts no sequence, that one
-- byte on its own. Every byte of s is covered, so a name that is not UTF-8
-- is measured no shorter than it is: a stray byte is a glyph of its own, and
-- a run of continuation bytes past a sequence's three is more of them.
local function char_at(s, i)
  return s:match("^[%z\1-\127]", i)
      or s:match("^[\194-\244][\128-\191]?[\128-\191]?[\128-\191]?", i)
      or s:sub(i, i)
end

-- A control byte is one the panel refuses to draw, so it is shown as "?".
local function drawable(ch)
  if #ch == 1 then
    local b = ch:byte()
    if b < 0x20 or b == 0x7F then
      return "?"
    end
  end
  return ch
end

local function text_width(s)
  local w, i = 0, 1
  while i <= #s do
    local ch = char_at(s, i)
    i = i + #ch
    w = w + ((#ch > 1) and 1.00 or glyph_em(drawable(ch))) * SMALL_EM
  end
  return w
end

-- The most bytes a name is sent as. A text primitive is refused past
-- SCN_PANEL_TEXT_MAX (48) bytes, and a refused primitive takes the whole
-- roster with it, for everybody. The width cut below normally stops a name
-- well short of this; this is the cap for a name of nothing but bytes the
-- width estimate rates narrow.
local NAME_BYTES = 40

-- s with its control bytes shown as "?", cut at a whole character and ended
-- with ".." when it runs past width or past NAME_BYTES, so a long name on
-- the left never reaches the right column and no name is refused.
local function fit(s, width)
  local whole, i = "", 1
  while i <= #s do
    local ch = char_at(s, i)
    i = i + #ch
    whole = whole .. drawable(ch)
  end
  if text_width(whole) <= width and #whole <= NAME_BYTES then
    return whole
  end
  local out, w, bytes = "", text_width(".."), NAME_BYTES - 2
  i = 1
  while i <= #whole do
    local ch = char_at(whole, i)
    i = i + #ch
    local cw = text_width(ch)
    if w + cw > width or #out + #ch > bytes then
      break
    end
    out, w = out .. ch, w + cw
  end
  return out .. ".."
end

-- The title bar and the round's clock, which every panel starts with.
local function panel_head()
  return {
    { "rect",  0, 0, 128, TITLE_H, "grey_dark", true },
    { "text",  64, 3, "white", "normal", "centre", "VIRUS" },
    { "timer", 64, CLOCK_Y, "yellow", "normal", "centre", "down", ends_at },
  }
end

local function roster_list()
  local left  = roll(SURVIVORS)
  local horde = roll(INFECTED)
  local list  = panel_head()
  -- Each heading is black on a band of its side's colour, so it reads as a
  -- heading and not as one more name. The band ends two units above the
  -- first name, and a unit is left clear between the two bands.
  local function heading(x0, colour, label)
    list[#list + 1] = { "rect", x0 + 1, HEAD_Y - 1, COL_W - 2, SMALL_EM + 2,
                        colour, true }
    list[#list + 1] = { "text", x0 + COL_PAD, HEAD_Y, "black", "small", "left",
                        label }
  end
  heading(0, "cyan", "UNINFECTED")
  heading(COL_W, "red", "INFECTED")
  local n = #list

  -- One column: a name on the left of it and its number on the right, cut so
  -- the two never meet. When the side is longer than the column, the last row
  -- says how many more there are.
  local function column(seats, x0, colour, value_of)
    local right = x0 + COL_W - COL_PAD
    for row, p in ipairs(seats) do
      local y = ROSTER_Y + (row - 1) * ROSTER_STEP
      if row == ROSTER_ROWS and #seats > ROSTER_ROWS then
        n = n + 1
        list[n] = { "text", x0 + COL_PAD, y, colour, "small", "left",
                    string.format("+%d more", #seats - ROSTER_ROWS + 1) }
        return
      end
      local value = string.format("%d", value_of(p))
      local room  = right - (x0 + COL_PAD) - text_width(value) - COL_PAD
      n = n + 1
      list[n] = { "text", x0 + COL_PAD, y, colour, "small", "left",
                  fit(name_of(p), room) }
      n = n + 1
      list[n] = { "text", right, y, colour, "small", "right", value }
    end
  end

  column(left, 0, "cyan", function(p) return lived[p] or 0 end)
  column(horde, COL_W, "red", function(p) return turned[p] or 0 end)

  return list
end

-- There is one panel, and a player is shown the last list that was sent to
-- them, whether it went to everybody or to them alone. So until the compass
-- comes on the roster goes to everybody at once. After that the infected are
-- sent a compass each, and the roster is kept here for refresh to send to
-- everybody else one seat at a time: a list sent to everybody would replace
-- the compasses for a moment every second.
local function panel()
  local list = roster_list()
  if compass_on then
    roster   = list
    roster_n = roster_n + 1
  else
    game.panel(0, list)
  end
end

-- The survivor nearest to seat p's tank, by where the two tanks are, for p's
-- compass. A survivor waiting to respawn is left out: their tank is not
-- anywhere to point at. nil when no survivor has a tank on the field.
local function nearest_survivor(me)
  local best, best_d, bx, by = nil, nil, nil, nil
  for _, q in ipairs(roll(SURVIVORS)) do
    local t = game.tank(q)
    if t ~= nil and not t.dead then
      local x, y = t.wx / 256, t.wy / 256
      local dx, dy = x - me.wx / 256, y - me.wy / 256
      local d = dx * dx + dy * dy
      if best_d == nil or d < best_d then
        best, best_d, bx, by = q, d, x, y
      end
    end
  end
  return best, bx, by
end

-- One infected player's compass. The needle is a needle_to on the nearest
-- survivor's tank: the player's game points it from their own tank each frame
-- and turns it with their view, and draws none when the two are on top of
-- each other. The panel is only sent when the survivor's square or the lines
-- under it differ from what this seat was last sent.
local function draw_compass(p, me, left)
  local q, tx, ty = nearest_survivor(me)
  local status, colour = "NOBODY TO FIND", "grey"
  if q ~= nil then
    local dx, dy = tx - me.wx / 256, ty - me.wy / 256
    local len = math.sqrt(dx * dx + dy * dy)
    colour = "cyan"
    status = string.format("%s %d", (left == 1) and "LAST ONE" or "NEAREST",
                           whole(len))
  end
  local count = string.format("%d uninfected left", left)

  local key = string.format("c %s %s %s %s", q and math.floor(tx) or "-",
                            q and math.floor(ty) or "-", status, count)
  if drawn[p] == key then
    return
  end
  drawn[p] = key

  local list = panel_head()
  local n = #list
  n = n + 1
  list[n] = { "rose", CX, CY, RADIUS, "grey_dark", "grey" }
  if q ~= nil then
    n = n + 1
    list[n] = { "needle_to", CX, CY, RADIUS, colour, world(tx), world(ty) }
  end
  n = n + 1
  list[n] = { "text", CX, STATUS_Y, colour, "small", "centre", status }
  n = n + 1
  list[n] = { "text", CX, COUNT_Y, "grey", "small", "centre", count }
  game.panel(0, list, p)
end

-- Every seat's panel while the compass is on: a compass for the infected and
-- the roster for everybody else. Each seat is sent at most one list here, and
-- nothing else sends the panel while the compass is on, so the engine's one
-- update per seat per tick is never met.
local function draw_everybody()
  local left = #roll(SURVIVORS)
  local key  = "r " .. roster_n
  for p = 0, game.max_tanks() - 1 do
    local t = game.tank(p)
    if t ~= nil and in_round(p) then
      if side[p] == INFECTED then
        draw_compass(p, t, left)
      elseif roster ~= nil and drawn[p] ~= key then
        drawn[p] = key
        game.panel(0, roster, p)
      end
    end
  end
end

local finish

-- Ends the round, now or after wait seconds. While it waits the round is
-- decided: nothing else can end it, and the clock running out does not hand
-- the survivors a round they have already lost.
finish = function(line, winner, wait)
  if over or ending then
    return
  end
  -- A refused timer (the set is full) ends the round now instead of never.
  if wait ~= nil and game.timer(wait, function()
                       ending = false
                       finish(line, winner)
                     end) then
    ending = true
    return
  end
  over = true
  game.message(line)
  game.end_round(line, winner)
end

-- Called every time the roll could have changed. The round ends here or on the
-- clock, and nowhere else: owning every base is taken out of the round below.
-- Before the first one turns there is no horde, so nothing here can end the
-- round and nobody is the last survivor yet.
--
-- shot is true when the last one turned with a death that named who did it:
-- an infected shell kill, a death while bitten, or a credited drowning. Their
-- tank is going up, and the round waits for that: a fireball runs 40 steps of 4 ticks
-- (tank_explosion_length, tank_explosion_update_ticks, on the sim's 50 a
-- second), then bursts for 8 frames of 6 ticks, about 2.1 s in all, the same
-- big or small. BOOM_SECONDS is that and some room for the client to draw it.
-- After a drowning there is no explosion, and the wait does no harm. Any
-- other turn (deep sea, the help, a leave) has no explosion to wait for.
local function check_the_end(shot)
  if over or not running or not loose then
    return
  end
  local left = roll(SURVIVORS)
  if #left == 0 then
    finish("The virus took everyone.", INFECTED,
           shot and BOOM_SECONDS or nil)
    return
  end
  -- The last survivor is told, and is handed nothing: they play the round
  -- out on the classic tank. In the tail of the round the horde's compass
  -- points at them.
  if #left == 1 and alone ~= left[1] then
    alone = left[1]
    game.announce(name_of(alone) .. " is the last one left", 4, nil, "center")
  end
end

-- Who a survivor's pillboxes go to when they turn: the survivor whose tank is
-- nearest theirs, not counting one waiting to respawn; when every survivor is
-- waiting, the first survivor in seat order; when no survivor is left, nobody.
-- The same survivor is used for a pillbox of theirs that reaches the map
-- later (on_pill_placed), unless they have turned or gone by then.
local function heir_for(p)
  local h = heir_of[p]
  if h ~= nil and side[h] == SURVIVORS and in_round(h) then
    return h
  end
  local t = game.tank(p)
  local best, best_d, any = nil, nil, nil
  for _, q in ipairs(roll(SURVIVORS)) do
    if q ~= p then
      any = any or q
      local s = game.tank(q)
      if t ~= nil and s ~= nil and not s.dead then
        local dx, dy = s.mx - t.mx, s.my - t.my
        local d = dx * dx + dy * dy
        if best_d == nil or d < best_d then
          best, best_d = q, d
        end
      end
    end
  end
  heir_of[p] = best or any
  return heir_of[p]
end

-- A pillbox seat p is carrying, handed on. The engine only puts a pillbox
-- into a tank from the ground and only changes the owner of one on the
-- ground, so it is put down first. It is put down under the heir's tank and
-- then put in it, which leaves the square as it was for the next one. When
-- that square will not take it (a base, another pillbox) or the heir is
-- waiting to respawn, it is put down under p's tank and given to the heir
-- where it lies, dead, for them to pick up. When p cannot put it down at
-- all it stays in their tank.
local function pass_carried(p, heir, n)
  local h = game.tank(heir)
  if h ~= nil and not h.dead and game.drop_pill(p, n, h.mx, h.my) then
    if not game.give_pill(heir, n) then
      game.set_pill_owner(n, heir)
    end
    return
  end
  if game.drop_pill(p, n) then
    game.set_pill_owner(n, heir)
  end
end

-- What a survivor owned does not go to the horde. A pillbox and a base answer
-- to a seat, not to a side, so without this a fort would change hands the
-- moment the player holding it did, and the survivors would be shot by their
-- own guns for the rest of the round. Pillboxes, on the ground or carried,
-- and bases go to another survivor (heir_for says which). A base keeps what
-- it holds, so the survivors do not lose its stock. When no survivor is left
-- the pillboxes are left as they are and the bases go neutral: the round is
-- over by then.
local function let_go_of(p)
  local heir = heir_for(p)
  if heir ~= nil then
    for n = 1, game.num_pills() do
      local pb = game.pill(n)
      if pb ~= nil and pb.owner == p then
        if pb.in_tank then
          pass_carried(p, heir, n)
        else
          game.set_pill_owner(n, heir)
        end
      end
    end
  end
  for n = 1, game.num_bases() do
    local b = game.base(n)
    if b ~= nil and b.owner == p then
      game.set_base_owner(n, heir or game.NEUTRAL, true)
    end
  end
end

-- What a bot is handed, and it is one word: its side. An infected bot is
-- handed "horde" and a survivor bot "survivor". GoalHunter reads the word as
-- the side the bot is on, and each word also sets what the bot does on it.
--
-- "horde": the bot never picks a base to refuel at. A base refuels nobody on
-- the horde, and a brain that was not told so would drive to one and sit on
-- it. The horde is not out of shells: Virus feeds each infected tank a
-- shell every SHELL_EVERY seconds up to a full tank, and a point of armour
-- every FEED_EVERY seconds up to a full tank. The word also turns off the two
-- survivor settings below, and turns on the brain's attack settings that send
-- the whole horde at the survivors' pillboxes and bases (any number of bots on
-- one target, lower shell lines, no tree gathering for a wall shield).
--
-- "survivor": the bot refuels at its bases as normal, and two GoalHunter
-- settings go on. ATTACK_TANK_PILL_HEAT_ONLY: the bot never fights a tank
-- itself, and only shoots its own pillbox to anger it at a tank that comes
-- near. PILL_PLACE_TURTLE: the bot builds its pillboxes as one cluster by its
-- bases and its first pillboxes, instead of spreading them out. The list of
-- what each side turns on and off is in the brain (SIDE_SETTINGS in
-- constants.lua), so this script only names the side.
--
-- A survivor is handed its word too. At each round start the server puts
-- every bot back on the table it was added with, so no word carries over
-- from the last round. Each side's settings are then stated by this script,
-- not inherited. A seat never goes from the horde back to the survivors
-- inside a round, so this is the only thing a survivor is ever handed.
--
-- Each table also names the blitz party size (blitz = "MIN/MAX", tanks with
-- the commander). The horde blitzes in parties of up to eight. A survivor
-- gets "default", the size the bot's own level gives it. The brain does not
-- reset a party size on a new table, so each side states its own.
local BLITZ_FOR = { horde = "2/8", survivor = "default" }

local function word_for(p)
  if side[p] == INFECTED then
    return "horde"
  end
  return "survivor"
end

-- Hands a bot the word for its side, unless it already has it: every table a
-- brain takes it says a line about to its own side, so the same one twice is
-- noise. A refusal is left for the next second to try again: a bot that has
-- only just joined may not have a brain to take it yet.
local function hand_word(p)
  local slot = game.lobby_slot(p)
  if slot == nil or not slot.bot or side[p] == nil then
    return
  end
  local word = word_for(p)
  if handed[p] == word then
    return
  end
  if game.bot_init(p, { [word] = "1", blitz = BLITZ_FOR[word] }) then
    handed[p] = word
  end
end

local function hand_everybody()
  for p = 0, game.max_tanks() - 1 do
    if side[p] ~= nil and in_round(p) then
      hand_word(p)
    end
  end
end

local function infect(p, by)
  if over or side[p] == INFECTED then
    return
  end
  side[p] = INFECTED
  turned[p] = turned[p] or 0
  game.set_team(p, INFECTED)
  -- The first one to turn is handed their numbers here; anybody else stays
  -- the classic tank they already are. One more infected also shrinks the
  -- first one's numbers, which this hands them too.
  crown_zero()
  post_score(p)
  -- Everybody but the first turns by dying, and comes back on the loadout the
  -- policy below hands the horde. The first turns where they stand, with a
  -- survivor's kit still in the tank, so it is set to the horde's here (a
  -- full tank of shells, no mines, no trees) rather than at their first
  -- death, and their armour is filled, so one turned mid-fight starts their
  -- new life whole. So is one the help or deep sea turns where they stand.
  local t = game.tank(p)
  if t ~= nil and not t.dead then
    game.set_stocks(p, { shells = infected_shells(), mines = 0, trees = 0,
                         armour = game.rule("tank_full_armour") })
  end
  if by ~= nil and by ~= p and side[by] == INFECTED then
    turned[by] = (turned[by] or 0) + 1
    post_score(by)
  end
  dry_off(p)
  forget_bite(p, true)
  fresh[p] = nil
  heir_of[p] = nil
  let_go_of(p)
  -- A destroyed tank puts its cargo down as it goes, which can land after this
  -- handler has run, and a builder out with a pillbox finishes it whenever he
  -- does. Both reach on_pill_placed, which hands such a pillbox on then.
  game.announce(name_of(p) .. " is infected", 2, nil, "top")
  -- And the player it happened to is told in their own words, after the line
  -- that goes to everybody so that theirs replaces it on their own screen.
  -- Turning is the one thing in the round that happens to a player rather than
  -- being done by them, and reading your own name in the third person is not
  -- being told.
  game.announce("You are infected", 3, p, "center")
  game.message("You are infected. Everyone you kill joins you.", p)
  game.sound("man_dying_near")
  -- A bot is handed the horde's word straight away rather than on the next
  -- pass, so it comes back from its three seconds dead not looking for a base.
  hand_word(p)
  -- by is set only for a death that named who did it (see check_the_end).
  check_the_end(by ~= nil)
end

-- Who turns first: the host's lobby choice (ZERO_HUMAN). "Yes" is one of the
-- people, and any seat when there are no people. "No" is one of the bots, and
-- any seat when there are no bots: never a person while a bot is in the round.
-- "Random" is a plain draw over every seat in the round, people and bots
-- alike. Two in the round at least, whichever it is, or there is nobody to
-- hunt at all.
local function pick_zero()
  local pool, humans, bots = {}, {}, {}
  for _, p in ipairs(roll(SURVIVORS)) do
    pool[#pool + 1] = p
    local slot = game.lobby_slot(p)
    if slot ~= nil and slot.bot then
      bots[#bots + 1] = p
    else
      humans[#humans + 1] = p
    end
  end
  if #pool < 2 then
    return nil
  end
  local from = pool
  if ZERO_HUMAN == "Yes" and #humans > 0 then
    from = humans
  elseif ZERO_HUMAN == "No" and #bots > 0 then
    from = bots
  end
  return from[math.random(#from)]
end

-- The help. A survivor at random turns where they stand, as the first one did,
-- and the clock goes round again, until an infected tank has made a kill
-- (first_kill: a shell kill, or a bite or drowning credited to the tank). It
-- stops for good at one survivor: a joiner after the first turn is infected, so
-- the count never goes back up.
local function help_the_horde()
  helper = nil
  if over or not running or first_kill then
    return
  end
  local pool = roll(SURVIVORS)
  if #pool < 2 then
    return
  end
  local p = pool[math.random(#pool)]
  game.message("No kills for a minute. The virus takes " ..
               name_of(p) .. ".")
  infect(p, nil)
  helper = game.timer(HELP_EVERY, help_the_horde)
end

local function turn_zero()
  if over or ending or not running then
    return
  end
  local p = zero
  if p == nil or side[p] ~= SURVIVORS or not in_round(p) then
    p = pick_zero()
  end
  if p == nil then
    game.message("Virus: nobody to infect yet. It starts when somebody joins.")
    return
  end
  zero = p
  loose = true
  game.announce("The virus is loose", 3, nil, "center")
  infect(p, nil)
  -- A restart after the whole horde has walked out is a fresh horde, and it is
  -- helped the same way, so the clock is started over rather than doubled.
  first_kill = false
  if helper ~= nil then
    game.cancel_timer(helper)
  end
  helper = game.timer(HELP_EVERY, help_the_horde)
end

-- The warning is private, and it is the only advantage the warning gives:
-- three seconds to be standing somewhere useful when it happens. It says what
-- is about to happen rather than hinting at it, because a player reading it has
-- no way of knowing they are the one it is about.
local function warn_zero()
  if over or not running then
    return
  end
  zero = pick_zero()
  if zero == nil then
    game.message("Virus needs two players. Nobody is infected.")
    return
  end
  game.announce("You are infected in three seconds", WARNING_SECONDS, zero, "center")
  game.message("You are the first infected. Get among them.", zero)
end

-- The infected are not resupplied by anything on the map, so they are fed here:
-- a point of armour every two seconds, to a full tank of armour. It is slow
-- enough that a fight costs them something and fast enough that one that
-- lives keeps hunting.
local function feed_the_horde()
  local armour_cap = game.rule("tank_full_armour")
  for _, p in ipairs(roll(INFECTED)) do
    local t = game.tank(p)
    if t ~= nil and not t.dead and t.armour < armour_cap then
      game.add_stocks(p, { armour = 1 })
    end
  end
end

-- And a shell every quarter second, to a full tank of shells. On its own
-- timer rather than the second's, which is too slow for it.
local function feed_shells()
  if over then
    return
  end
  local cap = infected_shells()
  for _, p in ipairs(roll(INFECTED)) do
    local t = game.tank(p)
    if t ~= nil and not t.dead and t.shells < cap then
      game.add_stocks(p, { shells = 1 })
    end
  end
  game.timer(SHELL_EVERY, feed_shells)
end

-- From here to the end of the round the infected are sent a compass each
-- rather than the roster. refresh draws them; each_second only builds the
-- roster for everybody else.
local function start_compass()
  compass_on = true
  game.announce("The horde has a compass on you", 3, { team = SURVIVORS }, "top")
  game.announce("Your compass points at the survivors", 3, { team = INFECTED }, "top")
end

-- The deep sea clock. It only runs once the first one has turned: before that
-- there is nobody to hide from, and a turn would start the virus before
-- its time. It only counts survivors, and only while their tank is alive and
-- on a deep sea square. A survivor who has just respawned on a start is not
-- counted until they first reach land or SPAWN_GRACE runs out. Their screen
-- shows the seconds left, to a tenth, and is written again on every pass, so
-- the count goes down as they watch. When it runs out they turn where they
-- are, through infect like every other turn, so their pillboxes are handed on
-- the same way.
local function watch_the_water(now)
  local sea = game.TERRAIN.deep_sea
  for p = 0, game.max_tanks() - 1 do
    local t = nil
    if loose and side[p] == SURVIVORS and in_round(p) then
      t = game.tank(p)
    end
    local alive  = t ~= nil and not t.dead
    local afloat = alive and game.map_tile(t.mx, t.my) == sea
    if fresh[p] ~= nil and ((alive and not afloat) or now >= fresh[p]) then
      fresh[p] = nil
    end
    if afloat and fresh[p] == nil then
      wet[p] = wet[p] or now
      local left = DEEP_WATER_SECONDS - (now - wet[p]) / TICKS_PER_SEC
      if left <= 0 then
        dry_off(p)
        game.message(name_of(p) .. " stayed in deep water too long.")
        infect(p, nil)
        if over then
          return
        end
      else
        warned[p] = true
        game.announce(string.format("Deep water! Infected in %.1f s", left),
                      1, p, "top")
      end
    elseif wet[p] ~= nil or warned[p] then
      dry_off(p)
    end
  end
end

-- The bite clock. A bitten survivor's screen counts the whole seconds left,
-- written again on every pass. The deep sea warning goes first when both are
-- running, so the bite count waits until they are off the deep sea. A bite
-- that runs out with the survivor alive leaves them recovered, and they are
-- told so. A death while bitten is on_tank_killed's, and turns them.
local function watch_the_bites(now)
  for p, ends in pairs(bite) do
    local t = nil
    if side[p] == SURVIVORS and in_round(p) then
      t = game.tank(p)
    end
    if t == nil then
      forget_bite(p, true)
    elseif t.dead then
      -- Dead between hooks: on_tank_killed has it, or the round is over.
    elseif now >= ends then
      forget_bite(p)
      if warned[p] then
        game.message(RECOVERED_TEXT, p)
      else
        game.announce(RECOVERED_TEXT, 2, p, "top")
      end
    elseif warned[p] then
      bite_on[p] = nil
    else
      bite_on[p] = true
      game.announce(string.format("Bitten! %d s",
                                  math.ceil((ends - now) / TICKS_PER_SEC)),
                    1, p, "top")
    end
  end
end

-- Five times a second: the deep sea clock, the bite clock, and while it is
-- on, the compass.
local function refresh()
  if over then
    return
  end
  watch_the_water(game.tick())
  if over then
    return
  end
  watch_the_bites(game.tick())
  if compass_on then
    draw_everybody()
  end
  game.timer(REFRESH_SECONDS, refresh)
end

local function each_second()
  if over then
    return
  end
  elapsed = elapsed + 1

  -- A survivor can leave the field without a leave event, so the roll is
  -- checked every second as well as on every join, leave and death.
  check_the_end()
  if over then
    return
  end

  for _, p in ipairs(roll(SURVIVORS)) do
    lived[p] = (lived[p] or 0) + 1
    post_score(p)
  end

  if elapsed % FEED_EVERY == 0 then
    feed_the_horde()
  end
  -- Every second, because a bot that has only just joined may not take its
  -- word on the first try. It says nothing when there is nothing new to say.
  -- The first pass is a second in rather than in on_start: a brain built for
  -- this round reads the table it was built from on its first think, so a
  -- survivor's word that landed before then would be overruled by the
  -- "horde" the last round left in it.
  hand_everybody()
  -- The virus was to start at HEAD_START, and could not while the round held
  -- one player: a joiner since makes two, so it starts now. The roll here is
  -- the one pick_zero reads, so this only asks when it will find somebody.
  if not loose and elapsed > HEAD_START and #roll(SURVIVORS) >= 2 then
    turn_zero()
  end
  -- Not before the virus is loose: a compass setting longer than the round
  -- less the head start would otherwise tell the survivors about a horde
  -- that does not exist yet.
  if not compass_on and loose and COMPASS_SECONDS > 0 and
     elapsed >= ROUND_SECONDS - COMPASS_SECONDS then
    start_compass()
  end

  panel()

  if elapsed >= ROUND_SECONDS then
    local left = roll(SURVIVORS)
    if #left == 1 then
      finish(name_of(left[1]) .. " was the only one left alive.", SURVIVORS)
    else
      finish(string.format("%d survivors held out.", #left), SURVIVORS)
    end
  else
    game.timer(1, each_second)
  end
end

function on_start()
  -- The host's lobby choices, over the defaults at the top of the file.
  -- game.setting answers from inside a hook, where the host has read the
  -- scenario table at the bottom of the file, not at the top level of it.
  ROUND_SECONDS      = game.setting("round_minutes") * 60
  COMPASS_SECONDS    = game.setting("compass_seconds")
  DEEP_WATER_SECONDS = game.setting("deep_water_seconds")
  ZERO_HUMAN         = game.setting("zero_human")
  if ZERO_HUMAN ~= "Yes" and ZERO_HUMAN ~= "Random" then
    ZERO_HUMAN = "No"
  end
  DROWN_INFECTS      = game.setting("drown_infects") == true
  BITE_SECONDS       = game.setting("bite_seconds")
  -- No bite or hit from a round before outlives it.
  shot_by = {}
  shot_at = {}
  bite    = {}
  bite_on = {}
  running = true
  elapsed = 0
  ends_at = game.tick() + ROUND_SECONDS * 100
  -- The engine's own time limit would end the round with a line of its own and
  -- no winner, so it is set a few seconds long and the script gets there first.
  game.set_game_time((ROUND_SECONDS + 5) * 100)

  -- Whatever the lobby put people on, they start together. Roster writes are
  -- refused during the setup that opens a round, which is why this is here and
  -- not in on_setup.
  for p = 0, game.max_tanks() - 1 do
    if in_round(p) then
      side[p]   = SURVIVORS
      lived[p]  = 0
      turned[p] = 0
      game.set_team(p, SURVIVORS)
      post_score(p)
    end
  end

  -- Several lines, because a player who has not read the scenario has to be able
  -- to play it from what the newswire tells them in the first ten seconds.
  game.message("Virus: one of you is infected in ten seconds. " ..
               "Everyone they kill is infected too.")
  game.message(string.format("Survivors: the bases, the pillboxes and the " ..
                             "mines are yours. Hold out for %d minutes.",
                             math.floor(ROUND_SECONDS / 60)))
  game.message("Infected: back three seconds after you die, and the first " ..
               "of you is quicker and tougher. Kill them all.")
  game.message(string.format("Survivors: stay in deep water for %d seconds " ..
                             "and you are infected.", DEEP_WATER_SECONDS))
  if DROWN_INFECTS then
    game.message("Survivors: drown and you are infected.")
  end
  if BITE_SECONDS > 0 then
    game.message(string.format("Survivors: an infected shell bites for %d " ..
                               "%s. Die bitten and you are infected.",
                               BITE_SECONDS,
                               BITE_SECONDS == 1 and "second" or "seconds"))
  end
  game.timer(HEAD_START - WARNING_SECONDS, warn_zero)
  game.timer(HEAD_START, turn_zero)
  game.timer(1, each_second)
  game.timer(SHELL_EVERY, feed_shells)
  game.timer(REFRESH_SECONDS, refresh)
  panel()
end

-- An infected tank's shell kill turns you. So does any death while you are
-- bitten (the bite time is 1 second by default, and 0 turns it off), and a
-- drowning when the host has turned on "Drowning infects". Every other death
-- is a hazard, not a recruiter: dying to one costs a survivor their position
-- and their pills and nothing else, and the horde does not get to count a
-- kill its gun did not make.
--
-- That covers drowning and your own mine (the dying tank is named as its own
-- killer), a pillbox (the sim fires every pillbox shell with no owner on it, so
-- the killer is game.NEUTRAL), and any mine, even one an infected tank is named
-- for, because it was laid before that player turned.
--
-- With a bite time set, a survivor who dies while bitten turns whatever the
-- cause, drowning included, and the tank that bit them is credited. With
-- "Drowning infects" on, a drowning turns too (cause "deep_sea", the victim
-- named as their own killer), credited to the infected tank whose shell last
-- hit them if that was inside DROWN_CREDIT_SECONDS, and to nobody otherwise.
-- A turn credited to an infected tank is a kill, and ends the help.
function on_tank_killed(victim, killer, cause, scripted)
  if over or not running then
    return
  end
  if side[victim] == INFECTED then
    return
  end
  local now = game.tick()
  local by = nil
  if cause == "shell" and side[killer] == INFECTED then
    by = killer
  elseif bite[victim] ~= nil and now < bite[victim] then
    by = shot_by[victim]
  elseif cause == "deep_sea" and DROWN_INFECTS then
    if shot_at[victim] ~= nil and
       now - shot_at[victim] <= DROWN_CREDIT_SECONDS * TICKS_PER_SEC then
      by = shot_by[victim]
    end
  else
    -- An ordinary death: the bite, if it had run out, and the last hit go
    -- with it.
    forget_bite(victim, true)
    return
  end
  if by ~= nil and side[by] ~= INFECTED then
    by = nil
  end
  if by ~= nil then
    first_kill = true
  end
  infect(victim, by)
end

-- Every hit an infected tank's shell lands on a survivor is written down: who
-- fired it and when, for the credit on a drowning, and with a bite time set,
-- a bite that runs from now. A new hit starts the bite again. The hit is
-- priced by damage_scale before this, and nothing here changes it.
function on_tank_hit(victim, attacker, cause, amount, pill, scripted)
  if over or not running then
    return
  end
  if cause ~= "shell" or side[victim] ~= SURVIVORS or
     side[attacker] ~= INFECTED then
    return
  end
  local now = game.tick()
  shot_by[victim] = attacker
  shot_at[victim] = now
  if BITE_SECONDS > 0 then
    bite[victim] = now + BITE_SECONDS * TICKS_PER_SEC
  end
end

-- The modifiers are kept across a respawn, so this is a net under the moment of
-- turning rather than the thing that does it: the first one's numbers, as
-- they are for the horde now, are only handed to them again if their tank
-- has come back without them. A modifier of 0 is the classic tank, the same
-- as 100.
local function same_pct(a, b)
  if a == nil or a == 0 then a = 100 end
  if b == nil or b == 0 then b = 100 end
  return a == b
end

-- A survivor comes back on a start, and every start is on deep sea, so the
-- deep sea clock leaves them alone until they reach land or SPAWN_GRACE runs
-- out. The first one's numbers are checked here too.
-- A pillbox reaching the map in an infected seat's name is one a survivor
-- was still carrying when they turned. There are three ways: their builder
-- was out with it and finishes the job whenever he does; their tank's cargo
-- was put down as it went, which can land after infect has run; or
-- pass_carried could not put it down at all, so it stayed in their tank and
-- their builder, who can build now that they are infected, places it later.
-- Each way it goes to the same survivor their other pillboxes went to. The
-- drop in pass_carried comes through here too, and names the same heir, so
-- it costs nothing.
function on_pill_placed(n, p, armour, scripted)
  if over or not running or side[p] ~= INFECTED then
    return
  end
  local heir = heir_for(p)
  if heir ~= nil then
    game.set_pill_owner(n, heir)
  end
end

function on_tank_spawned(p, mx, my, respawn, scripted)
  if over then
    return
  end
  if side[p] == SURVIVORS then
    dry_off(p)
    fresh[p] = game.tick() + SPAWN_GRACE * TICKS_PER_SEC
  end
  if p ~= boosted then
    return
  end
  local t = game.tank(p)
  if t == nil then
    return
  end
  local mods = zero_mods()
  for k, v in pairs(mods) do
    if not same_pct(t.mods[k], v) then
      game.set_modifiers(p, mods)
      boosted_mods = mods
      return
    end
  end
end

-- Anybody who walks in after the first one has turned walks in infected.
-- Joining the side that is winning is the only seat there is: the survivors
-- are a closed set from then on, and letting a latecomer join them would hand
-- them a life. Before that there is no horde to join, so a joiner is one more
-- survivor, and may be the one who turns.
function on_player_join(p, scripted)
  if not running or over then
    return
  end
  -- A new player in a seat starts from nothing, not from the last one's count.
  turned[p] = 0
  lived[p]  = 0
  wet[p]    = nil
  warned[p] = nil
  drawn[p]  = nil
  heir_of[p] = nil
  bite[p]    = nil
  bite_on[p] = nil
  shot_by[p] = nil
  shot_at[p] = nil
  if loose then
    side[p] = INFECTED
    game.set_team(p, INFECTED)
    game.message("You have arrived infected. Hunt them down.", p)
    -- One more infected: the first one's numbers shrink.
    crown_zero()
  else
    side[p] = SURVIVORS
    game.set_team(p, SURVIVORS)
    game.message("You are a survivor. One of you is infected soon.", p)
  end
  hand_word(p)
  -- A joiner is given the panels the round is holding, but not the scores, so
  -- everybody's is written again for them.
  for q = 0, game.max_tanks() - 1 do
    if side[q] ~= nil and in_round(q) then
      post_score(q)
    end
  end
  check_the_end()
end

function on_player_leave(p, scripted)
  local was = side[p]
  side[p]    = nil
  -- Nothing is sent to an empty seat: the deep sea count, the bite and the
  -- panel it was last sent are only forgotten, so a joiner in the seat starts
  -- from nothing.
  wet[p]     = nil
  warned[p]  = nil
  fresh[p]   = nil
  drawn[p]   = nil
  handed[p]  = nil
  bite[p]    = nil
  bite_on[p] = nil
  shot_by[p] = nil
  shot_at[p] = nil
  -- A bite or a hit the seat made is credited to nobody once it has gone.
  for q, b in pairs(shot_by) do
    if b == p then
      shot_by[q] = nil
    end
  end
  if alone == p then
    alone = nil
  end
  -- The first one's numbers leave with them and nobody inherits them. Their
  -- tank goes with the seat, and a joiner in it is handed a new one, so there
  -- is nothing to clear.
  if zero == p then
    zero = nil
  end
  if boosted == p then
    boosted = nil
    boosted_mods = nil
  end
  -- Nothing is written once the round is over (a modifier write is refused
  -- then) or decided (ending: the numbers no longer matter).
  if not running or over or ending then
    return
  end
  if was == SURVIVORS then
    check_the_end()
  elseif was == INFECTED and #roll(INFECTED) == 0 then
    -- The horde walked out. Rather than running the clock down with nothing
    -- hunting, the virus starts again, and the old first one, if they are
    -- still on a seat, goes back to the classic tank before a new one is
    -- picked and given the first one's numbers.
    zero = nil
    crown_zero()
    turn_zero()
  elseif was == INFECTED then
    -- One fewer infected: the first one's numbers grow back a step.
    crown_zero()
  end
end

-- Which side you are on is what the round is playing for, so it is not a lobby
-- setting any more.
function on_team_changed(p, team, scripted)
  if scripted or not running or over then
    return
  end
  if side[p] ~= nil and team ~= side[p] then
    game.set_team(p, side[p])
    game.message("Which side you are on is not yours to choose.", p)
  end
end

function on_end()
  over = true
  game.log(string.format("Virus ended after %d seconds, %d still alive",
                         elapsed, #roll(SURVIVORS)))
end

-- Owning every base is somebody else's way to win a round. This one ends when a
-- side is empty or when the clock runs out, and the script says which.
function allow_base_win()
  return false
end

-- Two sides, and a host cannot open a third for somebody to sit the round out
-- on.
function allow_extra_teams()
  return false
end

-- And no alliances across them. A survivor allied with an infected player
-- would be spared by the other side's pillboxes and bases while the script
-- still counted them a survivor.
function can_ally(p, q)
  return false
end

-- A survivor comes back with everything; an infected one with a full tank
-- of shells, no trees or mines, and a full tank of armour. The horde's builder
-- farms the trees it builds with. Asked on every respawn, and by then the
-- seat has changed sides, so a survivor's last death is what fuels their
-- first life on the other side.
function spawn_loadout(p)
  if side[p] == INFECTED then
    return { shells = infected_shells(), mines = 0,
             armour = game.rule("tank_full_armour"), trees = 0 }
  end
  return { shells = game.rule("tank_full_shells"),
           mines  = game.rule("tank_full_mines"),
           armour = game.rule("tank_full_armour"),
           trees  = game.rule("tank_full_trees") }
end

-- The horde takes nothing: the map's supplies are the survivors' to hold rather
-- than a prize for killing them. What the horde would have taken it destroys
-- instead. A base it could capture and a dead pillbox it drives over come
-- off the map for the rest of the round, so the survivors cannot have them
-- back either. A policy may not change the game, so each one is only noted
-- here and on_tick takes it off.
function can_capture(kind, n, p)
  if side[p] == INFECTED then
    if n ~= nil then
      if kind == "pill" then
        crushed[n] = true
      elseif kind == "base" then
        razed[n] = true
      end
    end
    return false
  end
  return nil
end

-- The pillboxes and bases the horde ran over, taken off the map. A pillbox is
-- looked at again first: one a survivor picked up or rebuilt in the same tick
-- stays.
function on_tick()
  if next(crushed) == nil and next(razed) == nil then
    return
  end
  for n in pairs(crushed) do
    local pb = game.pill(n)
    if pb ~= nil and not pb.in_tank and pb.armour == 0 then
      game.remove_pill(n)
    end
  end
  for n in pairs(razed) do
    if game.base(n) ~= nil then
      game.remove_base(n)
    end
  end
  crushed = {}
  razed   = {}
end

-- No friendly fire, either way. A survivor shot by a survivor would join the
-- horde for it, which is a round anybody can end on their own, and a charge
-- that shoots itself apart is not a charge. A shell from a neutral pillbox has
-- no side, reads as nil here, and is priced as it always was.
function damage_scale(attacker, victim, cause)
  if attacker ~= victim and side[attacker] ~= nil and
     side[attacker] == side[victim] then
    return 0
  end
  return nil
end

scenario = {
  name        = "Virus",
  description = "One of you is infected, and everyone they kill is infected " ..
                "too. The survivors hold the map; the horde is back in " ..
                "three seconds, and the first infected is quicker and " ..
                "tougher.",
  api         = 1,
  author      = "WinBolo",
  updated     = "2026-12-27T19:30Z",
  kind        = "scenario",
  game        = "open",

  -- Nothing here names a square, a pill number or a base number, so this one
  -- plays over whatever map the host has committed.
  bound       = false,

  -- What the host sets in the lobby's details dialog; on_start reads them
  -- with game.setting. The defaults are the numbers at the top of the file.
  settings = {
    { id = "round_minutes", label = "Round length (minutes)", type = "int",
      min = 3, max = 15, step = 1, default = math.floor(ROUND_SECONDS / 60) },
    { id = "deep_water_seconds", label = "Deep water time before infection (s)",
      type = "int", min = 3, max = 60, step = 1,
      default = DEEP_WATER_SECONDS },
    { id = "compass_seconds", label = "Compass on survivors, last (s, 0 off)",
      type = "int", min = 0, max = 300, step = 15,
      default = COMPASS_SECONDS },
    { id = "zero_human", label = "First infected is a person",
      type = "choice", choices = { "No", "Yes", "Random" },
      default = ZERO_HUMAN },
    -- Off: a drowning turns a survivor only when they drown while bitten.
    { id = "drown_infects", label = "Drowning infects", type = "bool",
      default = DROWN_INFECTS },
    -- 0 is no bite. A survivor who dies while bitten turns, drowning
    -- included, so with a bite time set a bitten survivor who drowns turns
    -- even with "Drowning infects" off: the bite wins.
    { id = "bite_seconds", label = "Bite time (s)", type = "int",
      min = 0, max = 60, step = 1, default = BITE_SECONDS },
  },

  -- What the Single Player screen and the lobby show for this script
  -- (docs/SCENARIO_API.md, scenario.page). {setting.<id>} is what the host
  -- has chosen.
  page = {
    { type = "fact", label = "Players", value = "You + bots" },
    { type = "fact", label = "Length", value = "{setting.round_minutes} min" },
    { type = "fact", label = "Map", value = "Any map" },
    { type = "setting", setting = "round_minutes" },
    { type = "setting", setting = "zero_human" },
    { type = "setting", setting = "bite_seconds" },
    { type = "rule",
      text = "Everyone starts on the same side. After ten seconds, one " ..
        "tank is infected." },
    { type = "rule",
      text = "A survivor killed by an infected tank comes back " ..
        "infected. The infected come back three seconds after " ..
        "they die, so their numbers only grow." },
    { type = "rule",
      text = "Only survivors can take bases and pillboxes, and only " ..
        "they carry mines. The infected get shells slowly, and " ..
        "their builders still build. No one can hurt their own " ..
        "side." },
    { type = "goal",
      text = "The infected win when the last survivor is infected. The " ..
        "survivors win if one of them is still alive when the " ..
        "clock runs out." },
  },

  -- What each callback below does, in a line a player reads: the lobby's
  -- details dialog lists these under "What this scenario implements:".
  callbacks = {
    on_start = "All start as survivors; one is infected after 10 s. Runs the " ..
               "deep water and bite clocks and the compass.",
    on_end = "Logs how long the round ran.",
    on_player_join = "A late joiner arrives infected, or starts the " ..
                     "virus when nobody could.",
    on_pill_placed = "A pillbox a newly infected player was still carrying " ..
                     "goes to a survivor.",
    on_player_leave = "Ends the round with no survivors; restarts it " ..
                      "with no horde.",
    on_team_changed = "Players cannot change side.",
    on_tank_spawned = "Keeps the first infected strong; survivors get " ..
                      "20 s to reach land.",
    on_tank_killed = "A survivor the infected kill is infected; so is " ..
                     "one who dies bitten (drowning too) or drowns with " ..
                     "drowning on. Pillboxes go to a survivor.",
    on_tank_hit = "An infected shell bites a survivor for the bite time " ..
                  "and is credited with a drowning soon after.",
    allow_extra_teams = "Only the two sides.",
    can_ally = "Players cannot ally.",
    allow_base_win = "Holding every base does not win.",
    can_capture = "The infected cannot take bases or pillboxes.",
    on_tick = "Removes bases and dead pillboxes the infected drive over.",
    spawn_loadout = "Infected respawn with full shells and full armour.",
    damage_scale = "No friendly fire.",
  },

  -- Both sides are named so the lobby has them, but nobody picks one: every
  -- seat is put on the survivors at the first tick and the sides are decided by
  -- who dies after that.
  lobby = {
    teams = {
      { id = SURVIVORS, bots = 0 },
      { id = INFECTED,  bots = 0 },
    },
  },

  rules = {
    -- Three seconds rather than five. Mostly the horde's number: a survivor
    -- only respawns as one after a death that did not turn them. It
    -- is what decides how much a fight bought the player who won it.
    tank_death_ticks = 150,

    -- A base is the survivors' only resupply and they are usually standing on
    -- it under fire, so it hands out armour and shells faster and builds its
    -- own stock back four times as fast as the classic table. Mines are left
    -- at the classic rate.
    base_refuel_armour_ticks = 23,
    base_refuel_shells_ticks = 4,
    base_regen_ticks         = 250,
  },
}
