-- g06_free_pill -- a dead pill of our own with no fire on the way should be
-- picked up before a refuel trip. EXPECTED FAIL: the fix (proposed knob
-- CAPTURE_FREE_PILL_WSIM) is not built; its numbers wait for Andrew.
--
-- THE INCIDENT. Debug session 20261211_084947_1_hvm1211_g06_part1of29,
-- bot2 (HELM, brain 7f727bdcb), brain tick 4613. Our pill #0 lay dead at
-- (124,113), 17 squares away, with no pill fire on the route (wsim 0
-- damage). The bot sat on base #14 (137,109) with 0 shells and refuelled:
-- capture_pill #0 cost 23 x inf 0.50 = 11.5 and lost to refuel at 11.0. The
-- pill was picked up only at game tick 10632 (brain 5316), 703 brain ticks
-- later. Causes: the imminent floor reaches only 5 squares, the free-pill
-- bonus is by distance only, and the wsim 0 damage is not priced.
--
-- THE ARENA. Map: data/maps/DH-Oil Rig Corners.map, unchanged (the loader
-- moves it by (-2,-2); every square below is a game square, as the bot's log
-- prints them). One bot, seat 0, the -bots seat, so run_gate --brain picks
-- the brain under test.
--   * Bases as at 4613: ours (115,122), (137,122), (130,115), (122,115),
--     (109,115), (143,115), (137,109), (115,109); the others seat 1's (no
--     tank in seat 1). Base (137,109) is full (90 each; at g06 it filled
--     the tank to armour 40, shells 27).
--   * Our tank on base (137,109), heading 248, armour 20, shells 0, no
--     mines, trees 22, builder in the tank. At frame CARRY_AT one more pill
--     of ours goes into the tank (carry=1).
--   * Pills: #0 ours at (124,113), alive until the bot has begun to refuel
--     (refuel_at_base is its goal), then dead (the arena sets its armour to
--     0); seat 1's pill at (112,125); the neutral pills of 4613 at full
--     armour (none reaches #0 or the road to it).
--
-- THE MEASURE. GRAB: brain ticks from #0's death until #0 is in our tank.
--
-- THE VERDICT: GRAB <= GRAB_LIMIT (400 brain ticks, 8 s; test-only
-- threshold) over WATCH (1500 brain ticks). The drive from the base to #0
-- takes about 250 brain ticks. At 7f727bdcb and at the current head the bot
-- first refuels (armour 20 -> 40, shells 0 -> 12) and grabs #0 at 479, so
-- the arena is marked expect=fail until the fix is approved and built.
--
-- One arena frame is one brain tick (the hook tick steps by 2).
--
-- GATE: ticks=6000 bots=1 ai=yesfull gametype=open
-- GATE: expect=fail free-pill pricing fix (CAPTURE_FREE_PILL_WSIM) awaits Andrew's numbers

local US, THEM = 0, 1
local FREE = { 124, 113 }
local GRAB_LIMIT = 400      -- brain ticks (8 s), test-only
local WATCH = 1500          -- brain ticks after #0 dies
local CARRY_AT = 100        -- frame the carried pill goes in
local OUR_BASES = { { 115, 122 }, { 137, 122 }, { 130, 115 }, { 122, 115 },
                    { 109, 115 }, { 143, 115 }, { 137, 109 }, { 115, 109 } }
local REFUEL_BASE = { 137, 109 }
local NEUTRALS = { { 139, 124 }, { 124, 139 }, { 139, 128 }, { 128, 139 },
                       { 123, 130 }, { 122, 130 }, { 123, 122 }, { 122, 122 },
                       { 129, 122 }, { 130, 122 }, { 129, 130 }, { 130, 130 } }

local frame = 0
local free_n = nil
job = nil
local said = false

local function is_ours(x, y)
  for _, b in ipairs(OUR_BASES) do if b[1] == x and b[2] == y then return true end end
  return false
end

local function place_world(g)
  for n = 1, g.num_pills() do
    if g.pill(n) then g.remove_pill(n) end
  end
  free_n = g.add_pill(FREE[1], FREE[2], US, 15)
  g.add_pill(112, 125, THEM, 15)
  for _, p in ipairs(NEUTRALS) do g.add_pill(p[1], p[2], g.NEUTRAL, 15) end
  for i = 1, g.num_bases() do
    local b = g.base(i)
    if b then
      if is_ours(b.x, b.y) then g.set_base_owner(i, US) else g.set_base_owner(i, THEM) end
      if b.x == REFUEL_BASE[1] and b.y == REFUEL_BASE[2] then g.set_base_stock(i, 90, 90, 90) end
    end
  end
end

function on_tick(g, tick)
  frame = frame + 1
  if frame == 1 then place_world(g) end
  local t = g.tank(US)
  if not t or t.dead then return end
  if not job then
    if frame == 2 then
      g.teleport(US, REFUEL_BASE[1], REFUEL_BASE[2], 248); g.set_boat(US, false); g.set_speed(US, 0)
      g.set_stocks(US, { armour = 20, shells = 0, mines = 0, trees = 22 })
    elseif frame == CARRY_AT then
      -- The carried pill goes in only now: the armour cut above reads as a
      -- hit, and a hauler hit while still is made to move (HAUL_STUCK_FIRE).
      local carried = g.add_pill(126, 126, US, 15)
      if carried then g.give_pill(US, carried) end
      job = { f0 = nil, grab = nil }
      g.log(string.format("FREEPILL set-up f%d free=#%s carry=#%s us=(%d,%d) sh=%d",
        frame, tostring(free_n), tostring(carried), t.mx, t.my, t.shells))
    end
    return
  end
  if not job.f0 then
    -- The bot is refuelling (its first armour is in): #0 dies now, so the
    -- free pill comes up while refuel_at_base is the goal, as at g06.
    if (t.armour > 20 or t.shells > 0) and t.mx == REFUEL_BASE[1] and t.my == REFUEL_BASE[2] then
      g.set_pill_armour(free_n, 0)
      job.f0 = frame
      g.log(string.format("FREEPILL start f%d #0 dead, us=(%d,%d) sh=%d", frame, t.mx, t.my, t.shells))
    elseif frame > 600 then
      if not said then said = true; verdict(false, "set-up: the bot never refuelled") end
    end
    return
  end
  local f = frame - job.f0
  local p = free_n and g.pill(free_n)
  if not job.grab and p and p.in_tank then
    job.grab = f
    g.log(string.format("FREEPILL grabbed f+%d shells=%d armour=%d", f, t.shells, t.armour))
  end
  if f % 100 == 0 then
    g.log(string.format("FREEPILL f+%d us=(%d,%d) sh=%d arm=%d", f, t.mx, t.my, t.shells, t.armour))
  end
  if (job.grab or f > WATCH) and not said then
    said = true
    local grab = job.grab or (WATCH + 1)
    g.log(string.format("FREEPILL result grab=%d limit=%d", grab, GRAB_LIMIT))
    verdict(grab <= GRAB_LIMIT,
      string.format("free pill in tank after %d ticks (limit %d)", grab, GRAB_LIMIT))
  end
end
