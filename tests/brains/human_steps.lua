-- human_steps.lua -- the stand-in for a human team-mate in the human arenas
-- (humangrab, humanhold). It plays a fixed list of steps, one after another,
-- as a person would drive: it presses keys only, nothing is teleported.
--
-- The steps come in the init table as s1, s2, ... s14 (text, 63 bytes each;
-- several steps in one text are separated by a space):
--   go:X.Y        drive to square (X,Y)
--   fire:X.Y:N    stop, turn to square (X,Y) and shoot N shells at it
--   kill:X.Y      the same, until the pillbox there is dead
--   wait:N        press nothing for N brain ticks (50 = 1 s)
--   build:X.Y     send the builder to build a wall on (X,Y)
--   dead:X.Y      press nothing until the pillbox there is dead
-- It waits until the table also has go = "1" (the arena sends that with
-- game.bot_init at the start of the run). After the last step it presses nothing. The arena makes GoalHunter bots
-- read the seat as human with cfg=HUMAN_TEST_SEATS=<bit mask>.

local brain = {}
local steps, at, since, fired, last_sh = nil, 1, nil, 0, nil
local last_x, last_y

local function read_steps()
  steps = {}
  local t = BRAIN_INIT
  if type(t) ~= "table" then return end
  for i = 1, 14 do
    for word in string.gmatch(tostring(t["s" .. i] or ""), "%S+") do
      local op, a, b, n = word:match("^(%a+):(%d+)%.(%d+):?(%d*)$")
      if op then
        steps[#steps + 1] = { op = op, x = tonumber(a), y = tonumber(b), n = tonumber(n) }
      else
        local w = word:match("^wait:(%d+)$")
        if w then steps[#steps + 1] = { op = "wait", n = tonumber(w) } end
      end
    end
  end
end

-- Signed heading error (brads) to world point (wx,wy).
local function heading_err(info, wx, wy)
  local a = math.atan2(wx - info.tankx, info.tanky - wy) * 128 / math.pi
  local d = (a - info.direction) % 256
  if d > 128 then d = d - 256 end
  return d
end

local function turn_keys(d, tol)
  if d > tol then return KEY_TURNRIGHT elseif d < -tol then return KEY_TURNLEFT end
  return 0
end

-- Health of the pillbox on (x,y), or nil when none is seen there.
local function pill_hp(info, x, y)
  for _, ob in ipairs(info.objects or {}) do
    if ob.type == OBJECT_PILLBOX and math.floor(ob.x / 256) == x
       and math.floor(ob.y / 256) == y then
      return ob.direction
    end
  end
  return nil
end

local function next_step()
  at, since, fired, last_sh = at + 1, nil, 0, nil
end

function brain.think(info)
  local out = { holdkeys = 0, tapkeys = 0 }
  if not steps then
    if type(BRAIN_INIT) ~= "table" or tostring(BRAIN_INIT.go) ~= "1" then return out end
    read_steps()
  end
  if info.dead then return out end
  local s = steps[at]
  if not s then
    if info.speed > 0 then out.holdkeys = KEY_SLOWER end
    return out
  end
  since = since or 0
  since = since + 1
  if s.op == "wait" then
    if info.speed > 0 then out.holdkeys = KEY_SLOWER end
    if since >= s.n then next_step() end
  elseif s.op == "build" then
    out.build = { x = s.x, y = s.y, action = BUILDMODE_BUILD }
    next_step()
  elseif s.op == "dead" then
    if pill_hp(info, s.x, s.y) == 0 then next_step() end
  elseif s.op == "go" then
    local wx, wy = s.x * 256 + 128, s.y * 256 + 128
    local dist = math.sqrt((wx - info.tankx) ^ 2 + (wy - info.tanky) ^ 2)
    if dist < 110 then next_step(); return out end
    local d = heading_err(info, wx, wy)
    out.holdkeys = turn_keys(d, 3)
    if math.abs(d) < 20 then
      out.holdkeys = out.holdkeys + KEY_FASTER
    elseif info.speed > 8 then
      out.holdkeys = out.holdkeys + KEY_SLOWER
    end
  else                                   -- fire / kill
    if s.op == "kill" and pill_hp(info, s.x, s.y) == 0 then next_step(); return out end
    if last_sh and info.shells < last_sh then fired = fired + (last_sh - info.shells) end
    last_sh = info.shells
    if s.op == "fire" and fired >= (s.n or 1) then next_step(); return out end
    local d = heading_err(info, s.x * 256 + 128, s.y * 256 + 128)
    out.holdkeys = turn_keys(d, 2)
    -- A tank that pushes against a pillbox keeps a small speed and does not
    -- move, so a tank on the same spot as last tick counts as stopped.
    local still = last_x == info.tankx and last_y == info.tanky
    last_x, last_y = info.tankx, info.tanky
    if info.speed > 0 and not still then
      out.holdkeys = out.holdkeys + KEY_SLOWER
    elseif math.abs(d) <= 3 then
      out.holdkeys = out.holdkeys + KEY_SHOOT
    end
  end
  return out
end

return brain
