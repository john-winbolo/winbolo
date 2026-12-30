-- Open Season
--
-- Practice at killing builders. The player sits in a walled field and
-- builders run in through twelve gates. Each one puts up a wall somewhere on
-- the field and runs out of another gate. The run lasts a fixed time and the
-- score is one number: builders killed.
--
-- Where the builders come from. A builder belongs to a seat, so every runner
-- is the builder of a bot seat this script holds (scenario.lobby, team 2).
-- The bot's tank sits in a clump of trees behind a gate, out of the player's
-- way. It has no shells and no mines, it crawls at one percent speed, it is
-- put back when it moves, and no shell can hit it. can_build turns down
-- every order its brain gives, so the only orders its builder takes are the
-- ones launch() writes down in wanted. While he is out on the field the tank
-- is moved to another gate: a builder always walks home to where his tank is
-- now, and that is what makes him cross the field and leave on the far side.
--
-- What a miss costs. A builder who gets out leaves his wall behind, and it
-- stands in the way until somebody shoots it down. He also ends the streak.
--
-- The ramp. The run is cut in three. A third of the builders come over open
-- ground, then two thirds with half of the trees and walls, then all of them
-- with the rest, and in the last third some change their mind on the way out.
--
-- Everybody who is not one of the held seats is a shooter. They share one
-- run and one score, and shells pass through every tank. A run with more
-- than one shooter does not count for a best, because the bests are for one.
--
-- The map is written by a script and centred on square 126, 126, so the game
-- does not shift it when it loads. The numbers below match it.

local CX, CY       = 126, 126
local HALF         = 8        -- the field runs this far from its middle
local PARK         = 12       -- a parked tank stands this far out
local BOX          = 13       -- the trees round it end here
local GATE_OFFSETS = { -5, 0, 5 }

local RUNNER_TEAM  = 2
local SHOOTER_TEAM = 1
local MAX_RUNNERS  = 8

-- game.tick() counts 100 to the second, and so do all of these.
local READY_TICKS   = 300
local AGAIN_ARM     = 150     -- shots this soon after a run are left over
local AGAIN_TICKS   = 1500    -- how long "fire to go again" waits
local STUCK_TICKS   = 100
local LOST_TICKS    = 2500    -- a builder out this long is brought home
local LAUNCH_GAP    = { 120, 80, 45 }  -- between two builders, per third

local FULL_SHELLS   = 40
local TOP_UP_AT     = 20      -- unlimited shells are topped up from here
local LIMITED_START = 30
local LIMITED_KILL  = 3       -- shells a kill gives back
local TRICKLE_TICKS = 150     -- one shell this often for an empty tank
local STREAK_CALL   = 5       -- call out a streak at each multiple of this
local TILES_A_TICK  = 100     -- well inside the 256 a tick allows
local SCAN_A_TICK   = 40

-- Trees and walls that come up on the field, for each word of the setting.
local COVER = {
  None = { trees = 0,  walls = 0 },
  Some = { trees = 10, walls = 6 },
  Lots = { trees = 24, walls = 14 },
}

-- A best is kept for each preset, so the script has to know which one the
-- settings spell. The same table fills scenario.presets.
local PRESETS = {
  { name = "Easy", key = "best_easy",
    settings = { seconds = 60, builders = 3, cover = "None",
                 shells = "Unlimited" } },
  { name = "Medium", key = "best_medium",
    settings = { seconds = 60, builders = 5, cover = "Some",
                 shells = "Unlimited" } },
  { name = "Hard", key = "best_hard",
    settings = { seconds = 60, builders = 8, cover = "Lots",
                 shells = "Limited" } },
}

-- For a test with a bot in the player's seat: true lets a bot save a best
-- and start the next run, which only a person does in play.
local BOTS_COUNT = false

local T = game.TERRAIN

local opt       = {}          -- the settings, read at on_start
local best_key  = nil         -- where this difficulty's best is saved
local gates     = {}          -- { x, y } of each parking square
local plan      = {}          -- the squares that must stay as the map has them
local scan_at   = 1

local runners   = {}          -- seat -> what its builder is doing
local wanted    = {}          -- seat -> the one order can_build lets through
local to_field  = {}          -- held seats still to be put on the field
local spares    = 0           -- bots asked for with no held seat to use
local shooters  = {}          -- seat -> { shells, kills }

local state     = "wait"      -- wait, ready, run, results, over
local state_at  = 0
local run_no    = 0
local run_end   = 0
local third     = 0
local next_go   = 0
local kills, escaped, shots, streak, top_streak = 0, 0, 0, 0, 0
local shared    = false       -- more than one shooter was in this run
local now       = 0
local dirty     = false       -- the panel has something new to show

local function rnd(a, b)
  return math.random(a, b)
end

local function on_field(x, y)
  return math.abs(x - CX) <= HALF and math.abs(y - CY) <= HALF
end

-- The squares between a point and the nearest shooter; large with nobody on.
local function shooter_gap(x, y)
  local gap = 999
  for p in pairs(shooters) do
    local t = game.tank(p)
    if t ~= nil and not t.dead then
      gap = math.min(gap, math.max(math.abs(t.mx - x), math.abs(t.my - y)))
    end
  end
  return gap
end

local function builder_near(x, y)
  for p in pairs(runners) do
    local b = game.builder(p)
    if b ~= nil and b.state ~= "in_tank" and
       math.max(math.abs(b.mx - x), math.abs(b.my - y)) <= 1 then
      return true
    end
  end
  return false
end

local function shooter_count()
  local n = 0
  for _ in pairs(shooters) do n = n + 1 end
  return n
end

-- ---------------------------------------------------------------------
-- The map

local function read_map()
  for _, side in ipairs({ { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 } }) do
    for _, off in ipairs(GATE_OFFSETS) do
      local along_x = side[1] == 0
      gates[#gates + 1] = {
        x = CX + side[1] * PARK + (along_x and off or 0),
        y = CY + side[2] * PARK + (along_x and 0 or off),
      }
    end
  end
  for y = CY - BOX, CY + BOX do
    for x = CX - BOX, CX + BOX do
      plan[#plan + 1] = { x = x, y = y, t = game.map_tile(x, y),
                          field = on_field(x, y) }
    end
  end
end

-- A few squares a tick, all of them about three times a second. The wall and
-- the trees behind it are put back as the map has them. On the field, the
-- rubble and water that shot walls leave turn back to grass, so a wall that
-- is shot down is out of the way.
local function mend()
  for _ = 1, SCAN_A_TICK do
    local s = plan[scan_at]
    scan_at = scan_at % #plan + 1
    local t = game.map_tile(s.x, s.y)
    if not s.field then
      if t ~= s.t then game.set_tile(s.x, s.y, s.t) end
    elseif t ~= T.grass and t ~= T.forest and t ~= T.building and
           t ~= T.half_building then
      game.set_tile(s.x, s.y, T.grass)
    end
  end
end

-- The whole field back to grass; false while some of it waits for the next
-- tick.
local function clear_field()
  local budget = TILES_A_TICK
  for _, s in ipairs(plan) do
    if s.field and game.map_tile(s.x, s.y) ~= T.grass then
      if budget == 0 then return false end
      budget = budget - 1
      game.set_tile(s.x, s.y, T.grass)
    end
  end
  return true
end

-- Cover never comes up beside a tank or on a builder, and never at the edge,
-- where it would shut a gate.
local function grow_cover(count, tile)
  local tries = count * 12
  while count > 0 and tries > 0 do
    tries = tries - 1
    local x = CX + rnd(-HALF + 2, HALF - 2)
    local y = CY + rnd(-HALF + 2, HALF - 2)
    if game.map_tile(x, y) == T.grass and shooter_gap(x, y) >= 2 and
       not builder_near(x, y) and game.set_tile(x, y, tile) then
      count = count - 1
    end
  end
end

-- ---------------------------------------------------------------------
-- What the player sees

local function draw_panel()
  local list = {
    { "text", 64, 2, "grey", "small", "centre", "BUILDERS KILLED" },
    { "text", 64, 14, "white", "large", "centre", tostring(kills) },
    { "text", 6, 40, streak >= STREAK_CALL and "yellow" or "white", "normal",
      "left", "Streak" },
    { "text", 122, 40, streak >= STREAK_CALL and "yellow" or "white",
      "normal", "right", tostring(streak) },
    { "text", 6, 56, "white", "normal", "left", "Got away" },
    { "text", 122, 56, "white", "normal", "right", tostring(escaped) },
  }
  if best_key ~= nil then
    local best = game.save_get(best_key)
    list[#list + 1] = { "text", 6, 72, "green", "normal", "left", "Best" }
    list[#list + 1] = { "text", 122, 72, "green", "normal", "right",
                        best and tostring(best) or "-" }
  end
  game.panel(0, list)
end

local function post_score(p)
  game.score(p, shooters[p].kills, "KILLS")
end

-- ---------------------------------------------------------------------
-- The builders

-- A gate no other parked tank is behind. keep_off asks for one that is not
-- under a shooter's nose, and gives way when there is none.
local function free_gate(p, keep_off)
  local near, far = {}, {}
  for i, g in ipairs(gates) do
    local taken = false
    for q, r in pairs(runners) do
      if r.gate == i then taken = true end
    end
    if not taken then
      near[#near + 1] = i
      if shooter_gap(g.x, g.y) >= keep_off then far[#far + 1] = i end
    end
  end
  local from = #far > 0 and far or near
  return from[rnd(1, #from)]
end

-- Takes down the walls on the field that touch a square.
local function open_walls(x, y)
  for _, d in ipairs({ { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 } }) do
    local wx, wy = x + d[1], y + d[2]
    local t = game.map_tile(wx, wy)
    if on_field(wx, wy) and (t == T.building or t == T.half_building) then
      game.set_tile(wx, wy, T.grass)
    end
  end
end

local function park(p, gate)
  local g = gates[gate]
  local ok, code, why = game.teleport(p, g.x, g.y)
  if ok then
    runners[p].gate = gate
    return true
  end
  game.log(string.format("Open Season: seat %d not parked, %s %s", p,
                         tostring(code), tostring(why)))
  return false
end

-- The gate whose passage or trees hold a square.
local function gate_at(x, y)
  for i, g in ipairs(gates) do
    if math.max(math.abs(g.x - x), math.abs(g.y - y)) <= 3 and
       (math.abs(g.x - x) <= 1 or math.abs(g.y - y) <= 1) then
      return i
    end
  end
  return nil
end

-- Where a builder coming in at a gate puts his wall: straight ahead of the
-- gate, so he walks through it and not into the wall beside it.
local function pick_target(gate)
  local g = gates[gate]
  for _ = 1, 12 do
    local x, y = g.x, g.y
    local deep = rnd(3, HALF * 2 - 3)
    if g.x < CX - HALF then x = CX - HALF + deep
    elseif g.x > CX + HALF then x = CX + HALF - deep
    elseif g.y < CY - HALF then y = CY - HALF + deep
    else y = CY + HALF - deep end
    if game.map_tile(x, y) == T.grass and shooter_gap(x, y) >= 2 then
      return x, y
    end
  end
  return nil
end

local function launch(p)
  local gate = free_gate(p, 6)
  if gate == nil then return false end
  local x, y = pick_target(gate)
  if x == nil or not park(p, gate) then return false end
  wanted[p] = { x = x, y = y }
  local ok, code, why = game.builder_order(p, "building", x, y)
  if not ok then
    wanted[p] = nil
    game.log(string.format("Open Season: order refused, %s %s",
                           tostring(code), tostring(why)))
    return false
  end
  local r = runners[p]
  r.out, r.since, r.moved, r.turned = true, now, now, false
  r.in_play, r.x, r.y, r.homed = false, nil, nil, false
  return true
end

local function out_count()
  local n = 0
  for _, r in pairs(runners) do
    if r.out then n = n + 1 end
  end
  return n
end

-- One look at one runner: bring a dead builder back, send his tank to the
-- way out, and notice when he has got away.
local function watch_runner(p, r)
  local t = game.tank(p)
  local b = game.builder(p)
  if t == nil or b == nil or t.dead then return end
  if r.gate == nil then
    -- Not parked yet: he arrived this tick, or the last try was refused.
    local gate = free_gate(p, 0)
    if gate ~= nil then park(p, gate) end
    return
  end
  local g = gates[r.gate]
  if t.mx ~= g.x or t.my ~= g.y then
    game.teleport(p, g.x, g.y)
  end
  if t.shells > 0 or t.mines > 0 then
    game.set_stocks(p, { shells = 0, mines = 0 })
  end

  if b.state == "dead" or b.state == "parachuting" then
    -- His flight home would start at the edge of the map and take most of a
    -- minute, so it is cut to one square, ending on his own tank.
    if not r.dropped then
      r.dropped = game.builder_parachute(p, g.x, g.y, 1) and true or false
    end
    r.out = false
    return
  end
  r.dropped = false

  if b.state == "in_tank" then
    if r.out and (r.in_play or now - r.since > 100) then
      r.out = false
      wanted[p] = nil
      if r.in_play and state == "run" then
        escaped = escaped + 1
        if streak >= STREAK_CALL then
          game.announce("Streak lost at " .. streak .. ". One got away.", 2,
                        nil, "top")
        end
        streak = 0
        dirty = true
      end
    end
    return
  end

  if on_field(b.mx, b.my) then r.in_play = true end
  if r.in_play and not r.homed then
    local gate = free_gate(p, 0)
    if gate ~= nil then r.homed = park(p, gate) end
  end
  -- In the last third every third builder or so turns for another gate
  -- while he runs home.
  if third == 3 and b.state == "returning" and r.homed and not r.turned and
     on_field(b.mx, b.my) then
    r.turned = true
    if rnd(1, 3) == 1 then
      local gate = free_gate(p, 0)
      if gate ~= nil then park(p, gate) end
    end
  end

  -- He slides along the wall to reach his gate, and may slip out of another
  -- one on the way. His tank comes to him then. When a tank is there
  -- already, the two change places.
  if b.state == "returning" and not on_field(b.mx, b.my) then
    local here = gate_at(b.mx, b.my)
    if here ~= nil and here ~= r.gate then
      local mine = r.gate
      for q, other in pairs(runners) do
        if other.gate == here then park(q, mine) end
      end
      park(p, here)
    end
  end

  if b.wx ~= r.x or b.wy ~= r.y then
    r.x, r.y, r.moved, r.stuck = b.wx, b.wy, now, 0
  elseif now - r.moved > STUCK_TICKS then
    -- He walks straight at his tank, so a wall between them stops him.
    -- Another gate gives him another line. When that does not free him he
    -- is walled in, and the walls beside him go.
    r.moved = now
    r.stuck = (r.stuck or 0) + 1
    if r.stuck > 1 then open_walls(b.mx, b.my) end
    local gate = free_gate(p, 0)
    if gate ~= nil then park(p, gate) end
  end
  if r.out and now - r.since > LOST_TICKS then
    local ok, code = game.kill_lgm(p)
    game.log(string.format("Open Season: lost builder %d, %s at %d,%d, " ..
                           "tank %d,%d, %s", p, b.state, b.mx, b.my, t.mx,
                           t.my, ok and "brought home" or tostring(code)))
    r.out = false
  end
end

local function call_home()
  for p, r in pairs(runners) do
    local b = game.builder(p)
    if b ~= nil and (b.state == "going" or b.state == "returning") then
      game.kill_lgm(p)
    end
    r.out = false
    wanted[p] = nil
  end
end

-- ---------------------------------------------------------------------
-- The run

local function set_state(s)
  state, state_at = s, now
end

local function full_shells()
  return opt.limited and LIMITED_START or FULL_SHELLS
end

local function load_shooter(p)
  if game.set_stocks(p, { shells = full_shells(), mines = 0 }) then
    shooters[p].shells = full_shells()
  end
end

local function get_ready()
  run_no = run_no + 1
  kills, escaped, shots, streak, top_streak, third = 0, 0, 0, 0, 0, 0
  shared = shooter_count() > 1
  for p, s in pairs(shooters) do
    s.kills = 0
    post_score(p)
    load_shooter(p)
  end
  set_state("ready")
  dirty = true
  game.status("Get ready", now + READY_TICKS)
end

local function start_run()
  set_state("run")
  run_end = now + opt.seconds * 100
  next_go = now
  game.status("Shoot the builders", run_end)
  game.announce("Go!", 1, nil, "top")
  game.log(string.format("Open Season: run %d starts, %d s, %d builders, %s",
                         run_no, opt.seconds, opt.builders,
                         best_key or "custom"))
end

local function human_shooter()
  for p in pairs(shooters) do
    local t = game.tank(p)
    if t ~= nil and (BOTS_COUNT or not t.bot) then return true end
  end
  return false
end

local function finish_run()
  set_state("results")
  call_home()
  local aim = 0
  if shots > 0 then
    -- One shell can catch two builders.
    aim = math.min(100, math.floor(100 * kills / shots + 0.5))
  end
  local line = string.format("%d killed, %d got away. Accuracy %d%%. " ..
                             "Best streak %d.", kills, escaped, aim,
                             top_streak)
  local head = "Time!"
  if best_key ~= nil and not shared and human_shooter() then
    local best = game.save_get(best_key)
    if kills > 0 and (best == nil or kills > best) then
      game.save_set(best_key, kills)
      head = best and ("New best! It was " .. best .. ".") or "First best!"
      game.log(string.format("Open Season: %s was %s, saved %d, reads %s",
                             best_key, tostring(best), kills,
                             tostring(game.save_get(best_key))))
    elseif best ~= nil then
      head = "Time! Your best is " .. best .. "."
    end
  end
  game.announce(head .. " " .. line, 8, nil, "top")
  game.message(line)
  game.log(string.format("Open Season: run %d ends, shots %d. %s", run_no,
                         shots, line))
  game.status("Fire to go again", now + AGAIN_TICKS)
  for p in pairs(shooters) do load_shooter(p) end
  dirty = true
end

local function next_third()
  third = third + 1
  local c = COVER[opt.cover] or COVER.None
  if third > 1 then
    grow_cover(math.floor(c.trees / 2), T.forest)
    grow_cover(math.floor(c.walls / 2), T.building)
  end
  if third == 2 then
    game.announce("More builders!", 2, nil, "top")
  elseif third == 3 then
    game.announce("Here they all come!", 2, nil, "top")
  end
  game.log(string.format("Open Season: part %d, killed %d so far", third,
                         kills))
end

local function run_tick()
  if now >= run_end then
    finish_run()
    return
  end
  local part = opt.seconds * 100 / 3
  if now - state_at >= third * part and third < 3 then
    next_third()
  end
  local crowd = math.max(1, math.ceil(opt.builders * third / 3))
  if now >= next_go and out_count() < crowd then
    local idle = {}
    for p, r in pairs(runners) do
      local b = game.builder(p)
      if not r.out and b ~= nil and b.state == "in_tank" then
        idle[#idle + 1] = p
      end
    end
    if #idle > 0 then
      table.sort(idle)
      if launch(idle[rnd(1, #idle)]) then
        next_go = now + LAUNCH_GAP[third]
      end
    end
  end
end

-- Counts what each shooter fired, by its shells going down, and hands out
-- more. Answers true when somebody who may start a run has fired.
local function watch_shooters()
  local fired = false
  for p, s in pairs(shooters) do
    local t = game.tank(p)
    if t ~= nil and not t.dead then
      if t.shells < s.shells then
        if state == "run" then shots = shots + s.shells - t.shells end
        if BOTS_COUNT or not t.bot then fired = true end
        s.empty_at = now
      end
      s.shells = t.shells
      if not (opt.limited and state == "run") then
        if t.shells <= TOP_UP_AT then load_shooter(p) end
      elseif t.shells == 0 and now - (s.empty_at or now) >= TRICKLE_TICKS then
        s.empty_at = now
        if game.set_stocks(p, { shells = 1 }) then s.shells = 1 end
      end
      -- The gates are for the builders.
      if not on_field(t.mx, t.my) then
        game.teleport(p,
          math.max(CX - HALF, math.min(CX + HALF, t.mx)),
          math.max(CY - HALF, math.min(CY + HALF, t.my)))
      end
    end
  end
  return fired
end

local function field_runner()
  if #to_field > 0 then
    local p = table.remove(to_field, 1)
    local ok, code, why = game.spawn_bot({ slot = p })
    if not ok then
      game.log(string.format("Open Season: seat %d not fielded, %s %s", p,
                             tostring(code), tostring(why)))
    end
  elseif spares > 0 then
    -- A server with no lobby has no held seats, so these take free ones.
    spares = spares - 1
    game.spawn_bot({ team = RUNNER_TEAM, brain = "GoalHunter",
                     name = "Builder " .. (spares + 1) })
  end
end

function on_tick(tick)
  now = tick
  if state == "over" then return end
  field_runner()
  for p, r in pairs(runners) do watch_runner(p, r) end
  local fired = watch_shooters()

  if state ~= "wait" and shooter_count() == 0 then
    call_home()
    game.status("")
    set_state("wait")
  end
  if state == "wait" then
    if shooter_count() > 0 and next(runners) ~= nil and #to_field == 0 and
       spares == 0 and now - state_at >= 100 and clear_field() then
      get_ready()
    end
  elseif state == "ready" then
    -- Again, because a wall may have gone up as the last run ended.
    clear_field()
    if now - state_at >= READY_TICKS then start_run() end
  elseif state == "run" then
    run_tick()
  elseif state == "results" then
    if now - state_at < AGAIN_ARM then
      fired = false
    end
    if fired then
      get_ready()
    elseif now - state_at >= AGAIN_TICKS then
      set_state("over")
      game.end_round("Open Season is over. Last run: " .. kills ..
                     " builders.")
      return
    end
  end
  mend()
  if dirty then
    dirty = false
    draw_panel()
  end
end

-- ---------------------------------------------------------------------
-- Seats

function on_setup()
  read_map()
end

local function add_shooter(p)
  if shooters[p] == nil then
    shooters[p] = { shells = 0, kills = 0 }
    if state == "run" or state == "ready" then
      shared = shared or shooter_count() > 1
    end
  end
  local slot = game.lobby_slot(p)
  if slot ~= nil and slot.team ~= SHOOTER_TEAM then
    game.set_team(p, SHOOTER_TEAM)
  end
end

function on_start()
  now = game.tick()
  opt.seconds  = game.setting("seconds")
  opt.builders = game.setting("builders")
  opt.cover    = game.setting("cover")
  opt.limited  = game.setting("shells") == "Limited"
  for _, preset in ipairs(PRESETS) do
    local same = true
    for id, v in pairs(preset.settings) do
      if game.setting(id) ~= v then same = false end
    end
    if same then best_key = preset.key end
  end

  for p = 0, game.max_tanks() - 1 do
    local slot = game.lobby_slot(p)
    if slot ~= nil and slot.bot and slot.team == RUNNER_TEAM and
       not slot.fielded and #to_field < opt.builders then
      to_field[#to_field + 1] = p
    end
  end
  spares = opt.builders - #to_field
  game.log(string.format("Open Season: %d held seats, %d more to add, " ..
                         "saved best %s", #to_field, spares,
                         best_key and tostring(game.save_get(best_key))
                         or "not kept"))
  game.message("Builders come in at the gates. Shoot them before they " ..
               "get out again.")
  for p in pairs(shooters) do add_shooter(p) end
end

local asked = 0               -- runners that have arrived

function on_tank_spawned(p, mx, my, respawn)
  local slot = game.lobby_slot(p)
  if runners[p] == nil and shooters[p] == nil and slot ~= nil and slot.bot and
     slot.team == RUNNER_TEAM and asked < (opt.builders or 0) then
    asked = asked + 1
    runners[p] = { out = false }
  end
  if runners[p] ~= nil then
    game.set_modifiers(p, { speed = 1, accel = 1, turn = 1 })
    park(p, runners[p].gate or free_gate(p, 0))
    return
  end
  add_shooter(p)
  game.teleport(p, CX, CY)
  load_shooter(p)
  post_score(p)
  dirty = true
end

function on_player_leave(p)
  shooters[p] = nil
  runners[p] = nil
  wanted[p] = nil
end

function on_lgm_died(p, killer, mx, my, scripted)
  local r = runners[p]
  if r == nil then return end
  r.out = false
  wanted[p] = nil
  if scripted or state ~= "run" or shooters[killer] == nil then return end
  local s = shooters[killer]
  s.kills = s.kills + 1
  kills = kills + 1
  streak = streak + 1
  top_streak = math.max(top_streak, streak)
  post_score(killer)
  if streak % STREAK_CALL == 0 then
    game.announce(streak .. " in a row!", 2, nil, "top")
    game.log(string.format("Open Season: streak %d, killed %d", streak,
                           kills))
  end
  if opt.limited then
    local t = game.tank(killer)
    if t ~= nil then
      local give = math.min(LIMITED_KILL, FULL_SHELLS - t.shells)
      -- What was fired this tick is still to be counted, so the gift goes on
      -- the count as well as in the tank.
      if give > 0 and game.add_stocks(killer, { shells = give }) then
        s.shells = s.shells + give
      end
    end
  end
  dirty = true
end

function on_end()
  if state == "run" then
    game.log(string.format("Open Season: stopped with %d killed", kills))
  end
  state = "over"
end

-- ---------------------------------------------------------------------
-- Policies

function can_build(p, action, x, y)
  local w = wanted[p]
  return w ~= nil and action == "building" and x == w.x and y == w.y
end

function can_hit(attacker, kind)
  if kind == "tank" then return false end
  return nil
end

function can_die(kind)
  if kind == "tank" then return false end
  return nil
end

function spawn_loadout(p)
  return { shells = 0, mines = 0, armour = 40, trees = 0 }
end

function allow_base_win()
  return false
end

function can_ally()
  return false
end

function announce(kind)
  if kind == "builder_lost" or kind == "alliance" then return false end
  return nil
end

scenario = {
  name        = "Open Season",
  description = "Builder shooting practice. Builders run in from every " ..
                "side of a walled field, put up a wall and run out again. " ..
                "Kill as many as you can before the time is up.",
  api         = 1,
  author      = "WinBolo",
  updated     = "2026-12-27T21:00Z",
  game        = "open",
  bound       = true,
  needs_bots  = true,

  lobby = {
    teams = {
      { id = SHOOTER_TEAM },
      { id = RUNNER_TEAM, bots = MAX_RUNNERS, max_bots = MAX_RUNNERS,
        fielded = false, brain = "GoalHunter" },
    },
  },

  settings = {
    { id = "seconds", label = "Run length (seconds)", type = "int",
      min = 30, max = 180, step = 15, default = 60 },
    { id = "builders", label = "Builders at once", type = "int",
      min = 2, max = MAX_RUNNERS, step = 1, default = 5 },
    { id = "cover", label = "Trees and walls", type = "choice",
      choices = { "None", "Some", "Lots" }, default = "Some" },
    { id = "shells", label = "Shells", type = "choice",
      choices = { "Unlimited", "Limited" }, default = "Unlimited" },
  },

  presets = {},

  rules = {
    -- The builders wade the gates at full speed. The river there is what
    -- lets shells and builders through and not much else.
    man_speed_river    = 16,
    water_loss_shells  = 0,
    water_loss_mines   = 0,

    lgm_cost_building    = 0,
    lgm_helicopter_speed = 255,

    -- The field stays a field: no new trees, and missed shells do not turn
    -- it to swamp.
    tree_grow_ticks         = 2000000000,
    tree_grow_initial_ticks = 2000000000,
    grass_life              = 255,
  },

  page = {
    { type = "fact", label = "Players", value = "1, or more together" },
    { type = "fact", label = "Length", value = "{setting.seconds} seconds" },
    { type = "fact", label = "Builders",
      value = "Up to {setting.builders} at once" },
    { type = "presets" },
    { type = "setting", setting = "seconds" },
    { type = "setting", setting = "builders" },
    { type = "setting", setting = "cover" },
    { type = "setting", setting = "shells" },
    { type = "rule",
      text = "Builders run in at the gates, put up a wall and run out of " ..
        "another gate." },
    { type = "rule",
      text = "It starts slow on open ground. More builders, trees and " ..
        "walls come as the clock runs down." },
    { type = "rule",
      text = "A builder who gets away ends your streak, and his wall stays " ..
        "until you shoot it down." },
    { type = "rule", when = "setting.shells == 'Limited'",
      text = "You start with 30 shells. Each kill gives you 3 more." },
    { type = "rule", text = "Nobody shoots back. Fire to go again." },
    { type = "goal",
      text = "Kill as many builders as you can in {setting.seconds} " ..
        "seconds." },
    { type = "heading", text = "Your best" },
    { type = "row",
      { type = "fact", label = "Easy", value = "{save.best_easy|none yet}" },
      { type = "fact", label = "Medium",
        value = "{save.best_medium|none yet}" },
      { type = "fact", label = "Hard", value = "{save.best_hard|none yet}" },
    },
  },

  callbacks = {
    on_setup = "Works out the gates and notes the map's walls and trees, so they can be put back when they are shot.",
    on_start = "Reads the settings, finds which preset they are, and lines up the held seats whose builders will run.",
    on_tick = "Sends builders in, moves their tanks to the way out, counts shots, mends the map and runs the clock.",
    on_tank_spawned = "Parks a runner's tank behind a gate; puts a player in the middle of the field with full shells.",
    on_player_leave = "Forgets a seat that has left.",
    on_lgm_died = "Counts a kill, adds to the streak, and gives shells back when they are limited.",
    on_end = "Notes the score when the round is stopped during a run.",
    can_build = "Lets through only the orders this script gives; players and bot brains build nothing.",
    can_hit = "Shells pass through every tank.",
    can_die = "No tank dies here.",
    spawn_loadout = "Tanks arrive empty; the script hands shells to the players.",
    allow_base_win = "The map has no bases to win.",
    can_ally = "Nobody can ally with the builders.",
    announce = "Keeps builder deaths out of the newswire, where they would fill it.",
  },
}

for i, preset in ipairs(PRESETS) do
  scenario.presets[i] = { name = preset.name, settings = preset.settings }
end
