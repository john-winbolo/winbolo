-- =========================================================================
-- test_order_status.lua -- standalone unit tests for order_status.lua, the
-- record of what a bot is doing about a person's order (C.ORDER_STATUS).
-- The orders are given, run and ended through the real orders.lua.
--
-- Run from this directory: luajit test_order_status.lua (or lua)
-- =========================================================================

package.path = "./?.lua;" .. package.path

if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end

-- util.lua takes these when it loads
local tiles, default_tile = {}, 7
_G.TERRAIN_MASK = _G.TERRAIN_MASK or 0x0F
_G.get_terrain = function(x, y) return tiles[y * 256 + x] or default_tile end
_G.EVENT_PING = 13
_G.PING_KIND_CAUTION, _G.PING_KIND_ATTACK, _G.PING_KIND_BOT_COMMAND = 1, 3, 5
_G.OBJECT_TANK, _G.OBJECT_HOSTILE = 1, 0x80

local C   = require("constants")
local HOLD = C.ORDER_STATUS_HOLD_TICKS
C.ORDER_STATUS_HOLD_TICKS = 0      -- the wait for a new status has its own test below
local U   = require("util")
local ORD = require("orders")
local OS_ = require("order_status")
local cpf = require("cpathfinder")

cpf.smart_cost_dij_only = function() return nil end
cpf.dijkstra_status  = function() return false, false end
cpf.dijkstra_cost_at = function() return 1e30 end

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
local function near(a, b) return a ~= nil and math.abs(a - b) < 1e-6 end

-- ── a map, a tracer and a bot ────────────────────────────────────────────
local GRASS, ROAD = C.T_GRASS, C.T_ROAD
local function ground(tt) tiles, default_tile = {}, tt end
local function tile(x, y, tt) tiles[y * 256 + x] = tt end

local trace, trace_calls, trace_max = nil, 0, nil
_G.cpf_dijkstra_trace_path_by_kind = function(_, dx, dy, max)
  trace_calls, trace_max = trace_calls + 1, max
  if not trace then return nil end
  local out = {}
  for i = 1, math.min(#trace, 2 * (max or 64)) do out[i] = trace[i] end
  return out
end

-- The straight or diagonal route between two squares, both ends included.
local function line(x1, y1, x2, y2)
  local r, n = {}, math.max(math.abs(x2 - x1), math.abs(y2 - y1))
  for i = 0, n do
    r[#r + 1] = x1 + (n > 0 and (x2 - x1) / n * i or 0)
    r[#r + 1] = y1 + (n > 0 and (y2 - y1) / n * i or 0)
  end
  for i = 1, #r do r[i] = math.floor(r[i] + 0.5) end
  return r
end
-- Steering's path state for a route.
local function pf_of(r, status)
  return { status = status or "done", next_mx = r[3], next_my = r[4],
           dest_mx = r[#r - 1], dest_my = r[#r], path_chain = r }
end

local PERSON, OTHER_PERSON = 0, 9
local function bot(mx, my)
  local b = {}
  b.st = { player_number = 1, tick = 100, goal = { kind = "none", mx = 0, my = 0 }, stuck_for = 0,
           perc = { enemy_tanks = {} } }
  b.w = {
    pills = { [5] = { mx = 40, my = 20, owner = "hostile", health = 10 },
              [7] = { mx = 20, my = 40, owner = "hostile", health = 0 },
              [9] = { mx = 60, my = 20, owner = "friendly", health = 12 } },
    bases = { [3] = { mx = 30, my = 20, owner = "neutral" },
              [4] = { mx = 20, my = 30, owner = "friendly" },
              [6] = { mx = 50, my = 20, owner = "hostile", health = 20 } } }
  b.st.world = b.w
  b.inf = { player_number = 1, allies = 0xFFFF, player_bots = 0x0002,
            player_names = { "Andrew", "Socrates", [8] = "Hannibal", [10] = "John" },
            man_status = 0, shells = 40, armour = 40, objects = {}, events = {} }
  function b:at(x, y) self.inf.tankx, self.inf.tanky = x * 256 + 128, y * 256 + 128 end
  -- one think: orders first, then whatever goal and route it has, then status
  function b:think(t)
    self.st.tick = t
    ORD.update(self.st, self.w, self.inf, t)
    ORD.status_update(self.st, self.w, self.inf, t)
    return self:rec()
  end
  function b:run(from, to) for t = from, to do self:think(t) end return self:rec() end
  function b:rec() return self.st.orders and self.st.orders.status end
  function b:say(text, t, who)
    self.st.tick = t
    return ORD.on_chat(self.st, self.w, self.inf, who or PERSON, text, t, true, false)
  end
  function b:held() return self.st.orders and self.st.orders.held end
  -- a goal and the route to it from (x1, y1)
  function b:drive(g, r) self.st.goal = g; self.st.pf = r and pf_of(r) or nil end
  b:at(mx or 20, my or 20)
  return b
end
-- A bot that holds `text` as an order; the auction has nobody else in it.
local function ordered(text, mx, my)
  local b = bot(mx, my)
  b:say(text, 100)
  for t = 101, 115 do
    b.st.tick = t
    ORD.update(b.st, b.w, b.inf, t)
    if b:held() then b.t0 = t; return b end
  end
  error("no bot took: " .. text)
end
local function drain(b)
  local out = {}
  while true do
    local r = OS_.take(b.st)
    if not r then return out end
    out[#out + 1] = r
  end
end
local function str(r)
  if not r then return "nil" end
  return string.format("seq=%s %s/%s eta=%s oid=%s", tostring(r.seq), tostring(r.status),
                       tostring(r.reason), tostring(r.eta), tostring(r.oid))
end
local function is(r, status, reason) return r ~= nil and r.status == status and r.reason == reason end

local PILL5 = function(sub) return { kind = "attack_pill", target_id = 5, mx = 40, my = 20,
  substate = sub or "approach", approach_mx = 30, approach_my = 20, standoff_mx = 31, standoff_my = 20 } end

-- The line on the map has its own part below; the rest is about the time, and
-- counts records that a moving line would add to.
C.ORDER_STATUS_ROUTE = false

-- ── drive time ───────────────────────────────────────────────────────────
print("drive time")
do
  local function ticks(r, x, y, status)
    local s = { pf = pf_of(r, status) }
    return OS_.route_ticks(s, { tankx = (x or r[1]) * 256 + 128, tanky = (y or r[2]) * 256 + 128 })
  end
  trace = nil
  ground(ROAD)
  check("10 road squares = 10 x 256 / 16 = 160 ticks", near(ticks(line(20, 20, 30, 20)), 160),
        ticks(line(20, 20, 30, 20)))
  ground(GRASS)
  check("12 grass squares = 12 x 256 / 12 = 256 ticks", near(ticks(line(20, 20, 32, 20)), 256),
        ticks(line(20, 20, 32, 20)))
  ground(ROAD)
  check("4 diagonal road squares = 4 x 256 x 1.41421 / 16", near(ticks(line(20, 20, 24, 24)), 64 * math.sqrt(2)),
        ticks(line(20, 20, 24, 24)))
  tile(21, 20, C.T_FOREST); tile(22, 20, C.T_SWAMP); tile(23, 20, GRASS)
  local want = 256 / 6 + 256 / 3 + 256 / 12 + 256 / 16
  check("mixed: forest, swamp, grass, road", near(ticks(line(20, 20, 24, 20)), want), ticks(line(20, 20, 24, 20)))
  ground(ROAD); tile(20, 20, C.T_SWAMP)
  check("the square the tank is on costs nothing", near(ticks(line(20, 20, 24, 20)), 64), ticks(line(20, 20, 24, 20)))
  ground(ROAD)
  check("from the nearest square of the route on", near(ticks(line(20, 20, 30, 20), 25, 20), 80),
        ticks(line(20, 20, 30, 20), 25, 20))
  check("one square off the route still counts", ticks(line(20, 20, 30, 20), 25, 21) ~= nil, "nil")
  check("three squares off it: no time", ticks(line(20, 20, 30, 20), 25, 23) == nil, "a time")
  check("at the end: 0", ticks(line(20, 20, 30, 20), 30, 20) == 0, ticks(line(20, 20, 30, 20), 30, 20))
  check("a running search with a good route counts", near(ticks(line(20, 20, 30, 20), nil, nil, "running"), 160), "?")
  check("a failed search: no time", ticks(line(20, 20, 30, 20), nil, nil, "failed") == nil, "a time")
  tile(25, 20, C.T_BUILDING)
  check("a wall on the route: no time", ticks(line(20, 20, 30, 20)) == nil, "a time")
  ground(C.T_RIVER)
  check("river at its slow speed", near(ticks(line(20, 20, 23, 20)), 256), ticks(line(20, 20, 23, 20)))
  local function sail(r, inboat)
    return OS_.route_ticks({ pf = pf_of(r) }, { tankx = r[1] * 256 + 128, tanky = r[2] * 256 + 128, inboat = inboat })
  end
  check("in a boat: boat speed", near(sail(line(20, 20, 23, 20), true), 48), sail(line(20, 20, 23, 20), true))
  ground(C.T_DEEPSEA)
  check("deep sea in a boat: boat speed", near(sail(line(20, 20, 23, 20), true), 48), "?")
  ground(C.T_RIVER); tile(20, 20, ROAD); tile(21, 20, C.T_BOAT)
  check("a boat on the way is boarded", near(sail(line(20, 20, 24, 20), false), 64), sail(line(20, 20, 24, 20), false))
  ground(C.T_RIVER); tile(22, 20, GRASS)
  want = 256 / 16 + 256 / 12 + 256 / 3
  check("land takes the tank out of it", near(sail(line(20, 20, 23, 20), true), want), sail(line(20, 20, 23, 20), true))
  ground(C.T_RIVER); tile(21, 20, C.T_BUILDING)
  check("a wall still stops a boat", sail(line(20, 20, 23, 20), true) == nil, "a time")

  -- path_chain and the default trace stop at 64 squares
  ground(ROAD)
  local long = line(20, 20, 150, 20)
  local cut = {}
  for i = 1, 128 do cut[i] = long[i] end
  local s = { pf = pf_of(long) }
  s.pf.path_chain = cut
  local at = { tankx = 20 * 256 + 128, tanky = 20 * 256 + 128 }
  trace = long
  check("a 130 square route is timed whole", near(OS_.route_ticks(s, at), 130 * 16), OS_.route_ticks(s, at))
  check("the trace is asked for all of it", trace_max == 2048, trace_max)
  trace = cut
  check("a trace that ends short: no time", OS_.route_ticks(s, at) == nil, "a time")
  trace = nil
  check("no trace: no time", OS_.route_ticks(s, at) == nil, "a time")
  trace = long; s.pf.next_mx, s.pf.next_my = 20, 25
  check("a route without steering's next step is not the route", OS_.route_ticks(s, at) == nil, "a time")
  s.pf.next_mx = -1
  check("no next step: no time", OS_.route_ticks(s, at) == nil, "a time")
  check("no path state: no time", OS_.route_ticks({}, at) == nil, "a time")
  check("nothing kept for builder_pool", s._bp_last_trace == nil and s._bp_route == nil, "?")
  trace = nil
end

-- ── on the way, the countdown, seq ───────────────────────────────────────
print("on the way")
do
  ground(ROAD)
  local b = ordered("attack 5")
  b:drive(PILL5(), line(20, 20, 30, 20))
  local r = b:think(b.t0)
  local h = b:held()
  check("on_way with whole seconds, rounded up", is(r, "on_way") and r.eta == 4, str(r))   -- 160 ticks
  check("the order is in the record", r.oid == h.oid and r.sender == PERSON and r.kind == "attack_pill"
        and r.tkind == "pill" and r.tid == 5 and r.mx == 40 and r.my == 20 and r.tick == b.t0, str(r))
  -- 16 ticks a square, on time
  local seq = r.seq
  for t = b.t0 + 1, b.t0 + 150 do
    b:at(20 + math.floor((t - b.t0) / 16), 20)
    b:think(t)
  end
  check("no new record while the drive is on time", b:rec().seq == seq, str(b:rec()))
  b:at(30, 20); b.st.goal = PILL5("engage")
  r = b:think(b.t0 + 160)
  check("at the job: working, no time", is(r, "working") and r.eta == nil and r.seq == seq + 1, str(r))
  local s2 = r.seq
  b:run(b.t0 + 161, b.t0 + 659)
  check("nothing new for almost 10 s", b:rec().seq == s2, str(b:rec()))
  b:think(b.t0 + 660)
  check("then one repeat", b:rec().seq == s2 + 1, str(b:rec()))

  -- held up: the tank stands still
  b = ordered("attack 5")
  b:drive(PILL5(), line(20, 20, 30, 20))
  seq = b:think(b.t0).seq
  b:run(b.t0 + 1, b.t0 + 149)
  check("2 s late: not sent", b:rec().seq == seq, str(b:rec()))
  b:think(b.t0 + 150)
  check("3 s late: sent", b:rec().seq == seq + 1 and b:rec().eta == 4, str(b:rec()))

  -- the route is worked out once a second
  b = ordered("attack 5")
  b:drive(PILL5(), line(20, 20, 30, 20))
  b.st.pf.path_chain = nil; trace = line(20, 20, 30, 20); trace_calls = 0
  b:run(b.t0, b.t0 + 149)
  check("three routes in three seconds", trace_calls == 3, trace_calls)
  -- a route missing for a think or two while the search is rebuilt
  trace = nil; seq = b:rec().seq
  b:run(b.t0 + 150, b.t0 + 155)
  check("a short gap keeps the time", b:rec().seq == seq and b:rec().eta ~= nil, str(b:rec()))
  b:run(b.t0 + 156, b.t0 + 165)
  check("a lasting one takes it away", b:rec().seq == seq + 1 and is(b:rec(), "on_way") and b:rec().eta == nil,
        str(b:rec()))

  b = ordered("attack 5")
  b:drive(PILL5(), line(20, 20, 35, 35))
  r = b:think(b.t0)
  check("a route to some other place gives no time", is(r, "on_way") and r.eta == nil, str(r))
end

-- ── the pill take ────────────────────────────────────────────────────────
print("status of each kind of order")
do
  local function sub(name, mx, before)
    local b = ordered("attack 5", mx or 20, 20)
    if before then b.st.goal = PILL5(before); b:think(b.t0) end
    b.st.goal = PILL5(name)
    return b:think(b.t0 + 1)
  end
  for _, s in ipairs({ "gather_trees", "build_walls", "blitz_wait", "aim", "engage", "shoot_pill" }) do
    check("pill take, " .. s .. ": working", is(sub(s), "working"), str(sub(s)))
  end
  for _, s in ipairs({ "select_pill", "plan_position", "approach" }) do
    check("pill take, " .. s .. ": on_way", is(sub(s), "on_way"), str(sub(s)))
  end
  check("planning again at the pill is still working", is(sub("plan_position", 31, "engage"), "working"), "?")
  check("the drive in from far is on_way", is(sub("kill_hardline", 20), "on_way"), "?")
  check("next to the pill it is working", is(sub("kill_hardline", 38), "working"), "?")

  local b = ordered("attack 5")
  b.st.goal = { kind = "capture_pill", target_id = 9, mx = 60, my = 20 }
  b.st._gpb = { tid = 5, fg = b.st.goal, phase = "fetch" }
  check("fetching a blocker pill for the take: working", is(b:think(b.t0), "working"), str(b:rec()))
  b.st._gpb = nil

  -- capture: the pill dies, the order carries on as a pickup
  b = ordered("attack 5")
  b.st.goal = PILL5("engage"); b:think(b.t0)
  b.w.pills[5].health = 0
  b:drive({ kind = "capture_pill", target_id = 5, mx = 40, my = 20 }, line(20, 20, 40, 20))
  local r = b:think(b.t0 + 1)
  check("the pickup is on_way with a time", is(r, "on_way") and r.kind == "capture_pill" and r.eta == 7, str(r))
  b.st._lgm_dispatch = { x = 1, y = 1 }
  check("the builder out for something else: still on_way", is(b:think(b.t0 + 2), "on_way"), str(b:rec()))
  b.st._lgm_dispatch = { x = 40, y = 20 }
  check("the builder out for the pill: working", is(b:think(b.t0 + 3), "working"), str(b:rec()))

  b = ordered("defend 9", 20, 20)
  b:drive({ kind = "defend_pill", target_id = 9, mx = 60, my = 20 }, line(20, 20, 60, 20))
  r = b:think(b.t0)
  check("defend: on_way", is(r, "on_way") and r.eta == 13, str(r))
  b:at(55, 20)
  check("defend: working near the pill", is(b:think(b.t0 + 1), "working"), str(b:rec()))
  b:at(49, 20)
  check("defend: one square past the edge does not flicker", is(b:think(b.t0 + 2), "working"), str(b:rec()))

  b = ordered("attack base 6")
  b:drive({ kind = "attack_base", target_id = 6, mx = 50, my = 20 }, line(20, 20, 45, 20))
  r = b:think(b.t0)
  check("base: on_way to the shooting square", is(r, "on_way") and r.eta == 8, str(r))
  b:at(45, 20)
  check("base: working there", is(b:think(b.t0 + 1), "working"), str(b:rec()))

  b = bot()
  b.st.perc.enemy_tanks = { { id = 7, mx = 25, my = 25 } }
  b.inf.objects = { { type = 1, idnum = 7, x = 25 * 256, y = 25 * 256, info = 0x80 } }
  b.inf.allies = 0xFF7F
  b:say("attack hannibal", 100)
  for t = 101, 115 do b.t0 = t; b.st.tick = t; ORD.update(b.st, b.w, b.inf, t); if b:held() then break end end
  b.st.goal = { kind = "attack_tank", target_id = 7, mx = 25, my = 25 }
  r = b:think(b.t0)
  check("tank: chasing, no time", is(r, "chasing") and r.eta == nil and r.mx == 25, str(r))
  for i = 1, 40 do
    b.st.goal.mx = 25 + i; b.st.perc.enemy_tanks[1].mx = 25 + i
    b:think(b.t0 + i)
  end
  check("a moving tank is looked at once a second", b:rec().seq == r.seq, str(b:rec()))

  b = ordered("socrates retreat")
  b:drive({ kind = "take_cover", mx = 25, my = 20 }, line(20, 20, 25, 20))
  r = b:think(b.t0)
  check("retreat: on_way to the cover square", is(r, "on_way") and r.eta == 2 and r.mx == 25, str(r))
  b:at(25, 20)
  check("retreat: working there", is(b:think(b.t0 + 1), "working"), str(b:rec()))
end

-- ── go there ─────────────────────────────────────────────────────────────
local function go_there(mx, my, decoy)
  local save = C.ORDER_GOTO_DECOY
  C.ORDER_GOTO_DECOY = decoy or false
  local b = bot()
  b.st.tick = 100
  b.inf.events = { { type = EVENT_PING, data = { PERSON, 5, mx, 128, my, 128 } } }
  ORD.on_events(b.st, b.w, b.inf, 100)
  b.inf.events = {}
  for t = 101, 115 do b.t0 = t; b.st.tick = t; ORD.update(b.st, b.w, b.inf, t); if b:held() then break end end
  b.restore = function() C.ORDER_GOTO_DECOY = save end
  return b
end
print("go there")
do
  local b = go_there(30, 25)
  check("the ping made a go-there order", b:held() ~= nil and b:held().kind == "goto_tile", b:held() and b:held().kind)
  b.st.pf = pf_of(line(20, 20, 25, 25))          -- 5 diagonal, then 5 straight
  local r1, r2 = line(20, 20, 25, 25), line(26, 25, 30, 25)
  for i = 1, #r2 do r1[#r1 + 1] = r2[i] end
  b.st.pf = pf_of(r1)
  local r = b:think(b.t0)
  check("on_way with the drive time", is(r, "on_way") and r.eta == math.ceil((80 * math.sqrt(2) + 80) / 50)
        and r.mx == 30 and r.my == 25, str(r))
  b:at(30, 25)
  r = b:think(b.t0 + 190)
  check("the hold: working with the seconds left", is(r, "working") and r.eta == 10, str(r))
  local seq = r.seq
  b.st.goal = { kind = "attack_tank", target_id = 7, mx = 33, my = 25 }
  b:run(b.t0 + 191, b.t0 + 400)
  check("fighting from the square is still the hold", b:rec().seq == seq, str(b:rec()))
  b:run(b.t0 + 401, b.t0 + 690)
  check("the hold served: done", is(b:rec(), "ended", "done"), str(b:rec()))
  b.restore()

  b = go_there(34, 20, true)                     -- pill 5 can shoot this square
  b:at(34, 20)
  r = b:think(b.t0 + 1)
  check("a decoy: working with the seconds left", b:held().decoy and is(r, "working") and r.eta == 10, str(r))
  b.w.pills[5].health = 0
  ORD.decoy_lock(b.st, b.w, b.inf, b.t0 + 2)
  check("the pill is down: done", is(b:rec(), "ended", "done"), str(b:rec()))
  b.restore()

  b = go_there(20, 50, true)                     -- no pill near
  b:at(20, 50)
  b:think(b.t0 + 1)
  check("nothing to decoy for: done", is(b:rec(), "ended", "done"), str(b:rec()))
  b.restore()
end

-- ── paused ───────────────────────────────────────────────────────────────
print("paused")
do
  local function pause(goal, prep)
    local b = ordered("attack 5")
    b.st.goal = PILL5(); b:think(b.t0)
    b.st.goal = goal
    if prep then prep(b.st) end
    return b:think(b.t0 + 1), b
  end
  check("take_cover", is(pause({ kind = "take_cover", mx = 1, my = 1 }), "paused", "cover"), "?")
  check("flee_pill", is(pause({ kind = "flee_pill", mx = 1, my = 1 }), "paused", "cover"), "?")
  check("flee_to_base", is(pause({ kind = "flee_to_base", mx = 1, my = 1 }), "paused", "cover"), "?")
  check("backing off from a tank", is(pause({ kind = "none" }, function(s) s._order_retreat = { tick = 1 } end),
        "paused", "cover"), "?")
  check("escape_water", is(pause({ kind = "escape_water", mx = 1, my = 1 }), "paused", "stuck"), "?")
  check("stuck on the way", is(pause(PILL5(), function(s) s.stuck_for = C.ORDER_STUCK_BUSY_TICKS end),
        "paused", "stuck"), "?")
  check("not yet stuck", is(pause(PILL5(), function(s) s.stuck_for = C.ORDER_STUCK_BUSY_TICKS - 1 end), "on_way"), "?")
  check("fetching its man", is(pause({ kind = "rescue_lgm", mx = 1, my = 1 }), "paused", "builder"), "?")
  check("another goal", is(pause({ kind = "kill_lgm", target_id = 5, mx = 1, my = 1 }), "paused", "other"), "?")
  check("the same number, but a base", is(pause({ kind = "attack_base", target_id = 5, mx = 1, my = 1 }),
        "paused", "other"), "?")
  check("the brain is paused", is(pause(PILL5(), function(s) s.paused = true end), "paused", "other"), "?")
  local r, b = pause({ kind = "none" })
  check("a think with no goal changes nothing", is(r, "on_way"), str(r))
  b:run(b.t0 + 2, b.t0 + 1 + C.ORDER_STATUS_TICKS)
  check("a second with no goal does", is(b:rec(), "paused", "other"), str(b:rec()))
end

-- ── refuel ───────────────────────────────────────────────────────────────
print("refuel first")
do
  local GIVE_A, GIVE_S = C.BSV2_BASE_GIVE_GT, C.BSV2_SHELL_GIVE_GT
  check("the give times are the engine's", GIVE_A == 46 and GIVE_S == 7.5, GIVE_A .. " " .. GIVE_S)
  -- stock, order; answers the bot on its way to base 4, ten road squares off
  local function stop(arm, sh)
    ground(ROAD)
    local b = bot()
    b.inf.armour, b.inf.shells = arm, sh
    b:say("attack 5", 100)
    for t = 101, 115 do b.t0 = t; b.st.tick = t; ORD.update(b.st, b.w, b.inf, t); if b:held() then break end end
    b:drive({ kind = "refuel_at_base", target_id = 4, mx = 20, my = 30 }, line(20, 20, 20, 30))
    return b
  end
  local function fill(b, drive) return OS_.fill_ticks(b.st, b.w, b.inf, b:held(), b.t0, drive or 0, nil) end
  local DRIVE = 160

  -- 19 shells is the line (the pill needs 10): 16 shells, armour full
  local b = stop(40, 3); local r = b:think(b.t0)
  check("shells: the order stops for them", b:held().refuel_first == "shells", b:held().refuel_first)
  check("shells: the wait to start, then 15 more gives", near(fill(b), 46 + 15 * 7.5), fill(b))
  check("shells: drive + fill", is(r, "paused", "refuel") and r.eta == math.ceil((DRIVE + 46 + 15 * 7.5) / 50), str(r))
  check("the record still names the target, not the base", r.mx == 40 and r.my == 20, str(r))
  -- all the armour first, although the order only wants shells
  b = stop(20, 3); b:think(b.t0)
  check("shells with armour missing: 4 armour gives come first", near(fill(b), 46 + 4 * 46 + 15 * 7.5), fill(b))
  -- armour at ARMOUR_CRITICAL: up to ARMOUR_LOW + 1 = 16, so 3 gives of 5
  b = stop(5, 40); b:think(b.t0)
  check("armour: the order stops for it", b:held().refuel_first == "armour", b:held().refuel_first)
  check("armour: 3 gives", near(fill(b), 3 * 46), fill(b))
  b = stop(5, 3); b:think(b.t0)
  check("both: full armour (7 gives), then 16 shells", near(fill(b), 46 + 7 * 46 + 15 * 7.5), fill(b))
  -- it leaves at a goal decision
  b = stop(40, 3); b:think(b.t0); b.st.replan_offset = 7
  local leave = b.t0 + fill(b)
  check("the end is the next goal decision", leave >= b.t0 + 46 + 15 * 7.5 and leave < b.t0 + 46 + 15 * 7.5 + 51
        and (math.ceil(b.t0 + 46 + 15 * 7.5) + (fill(b) - 46 - 15 * 7.5) + 7) % C.GOAL_REPLAN_INTERVAL == 0, fill(b))
  -- not a stop the order asked for: the refuel goal's own targets
  C.ORDER_OBEY_NOW = false
  b = stop(30, 30); b.st.armour_target, b.st.shell_target = 40, 32; b:think(b.t0)
  check("any other stop runs to the refuel targets", near(fill(b), 46 + 2 * 46 + 7.5), fill(b))
  C.ORDER_OBEY_NOW = true
  -- what the base holds, when it was seen just now
  b = stop(20, 3); b:think(b.t0)
  local base = b.w.bases[4]
  base.obs_tick, base.obs_armour, base.obs_shells = b.t0, 14, 40
  check("a base with no armour to give goes straight to shells", near(fill(b), 46 + 15 * 7.5), fill(b))
  base.obs_armour, base.obs_shells = 90, 5
  check("a base with too few shells: no time", fill(b) == nil, fill(b))
  -- no route to the base
  b = stop(40, 3); b.st.pf = nil; r = b:think(b.t0)
  check("no route to the base: no time", is(r, "paused", "refuel") and r.eta == nil, str(r))
  b = stop(40, 3); b.st.goal.substate = "wait_for_ally"; b.st.pf = pf_of(line(20, 20, 23, 20)); r = b:think(b.t0)
  check("waiting for an ally on the base: no time", is(r, "paused", "refuel") and r.eta == nil, str(r))

  -- the whole stop, with the base giving when the engine would
  b = stop(30, 3)
  local seq0 = b:think(b.t0).seq
  local t, wait, stopped = b.t0, 0, nil
  local seqs = 0
  while t < b.t0 + 1000 do
    t = t + 1
    if t <= b.t0 + DRIVE then
      b:at(20, 20 + math.floor((t - b.t0) / 16))
      wait = 46
    else
      wait = wait - 1
      if wait <= 0 then
        if b.inf.armour < 40 then b.inf.armour, wait = b.inf.armour + 5, wait + 46
        else b.inf.shells, wait = b.inf.shells + 1, wait + 7.5 end
      end
    end
    local r2 = b:think(t)
    if r2.seq ~= seq0 then seqs, seq0 = seqs + 1, r2.seq end
    if t == b.t0 + DRIVE + 60 then
      local left = OS_.fill_ticks(b.st, b.w, b.inf, b:held(), t, 0, b.st.orders.status_track.fill)
      -- one armour give is in (at 46), 14 ticks ago
      check("parked: the time runs down inside a give", math.abs(left - (46 - 14 + 46 + 15 * 7.5)) <= 1, left)
    end
    if not b:held().refuel_first then stopped = t break end
  end
  local want = DRIVE + 46 + 2 * 46 + 15 * 7.5
  check("the stop ends when it was said to", stopped and math.abs(stopped - b.t0 - want) <= 2, stopped and stopped - b.t0)
  check("and the countdown needed no correction", seqs == 0, seqs)
  b:drive(PILL5(), line(20, 30, 30, 20))
  r = b:think(t + 1)
  check("then the time to the target again", is(r, "on_way") and r.eta == math.ceil(160 * math.sqrt(2) / 50), str(r))
end

-- ── ended ────────────────────────────────────────────────────────────────
print("ended")
do
  ground(ROAD)
  local function working(text)
    local b = ordered(text or "attack 5")
    b.st.goal = PILL5(); b:think(b.t0)
    return b
  end
  local function ends(name, b, reason)
    local r = b:rec()
    check(name, is(r, "ended", reason) and r.eta == nil and b:held() == nil, str(r))
    local n, seq = 0, r.seq
    for _, q in ipairs(drain(b)) do if q.status == "ended" then n = n + 1 end end
    check(name .. ", once", n == 1, n)
    b:run(b.st.tick + 1, b.st.tick + 600)
    check(name .. ", and nothing after it", b:rec().seq == seq, str(b:rec()))
  end

  local b = working()
  b:run(b.t0 + 1, b:held().expiry - 1)
  check("the order is still held one tick before 60 s", b:held() ~= nil and not is(b:rec(), "ended", "lapsed"), str(b:rec()))
  b:think(b.t0 + C.ORDER_FOCUS_TICKS)
  ends("60 s ran out: lapsed", b, "lapsed")

  b = working(); b.w.pills[5].owner = "friendly"; b:think(b.t0 + 1)
  ends("the pill is ours: done", b, "done")
  b = working(); b.w.pills[5] = nil; b:think(b.t0 + 1)
  ends("the pill is gone: lost", b, "lost")
  b = working("defend 9"); b.w.pills[9].owner = "hostile"; b:think(b.t0 + 1)
  ends("the defended pill was taken: lost", b, "lost")
  b = working("attack base 6"); b.w.bases[6].owner = "friendly"; b:think(b.t0 + 1)
  ends("the base is ours: done", b, "done")
  b = working("attack base 6"); b.w.bases[6] = nil; b:think(b.t0 + 1)
  ends("the base is gone: lost", b, "lost")

  -- a dead bot's think returns before ORD.update
  b = working(); b.st.tick = b.t0 + 5
  ORD.on_death(b.st, b.inf); ORD.on_death(b.st, b.inf)
  check("death: the record is there with no other call", is(b:rec(), "ended", "died") and b:rec().tick == b.t0 + 5
        and b:rec().mx == 40, str(b:rec()))
  ends("died", b, "died")
  b = go_there(34, 20, true); b:at(34, 20); b:think(b.t0 + 1)
  ORD.on_death(b.st, b.inf)
  ends("a decoy that died", b, "died")
  b.restore()

  b = working(); b:say("cancel", b.t0 + 1)
  ends("cancel", b, "cancelled")
  b = working(); b:say("cancel all", b.t0 + 1)
  ends("cancel all", b, "cancelled")
  b = working()
  b.inf.events = { { type = EVENT_PING, data = { PERSON, 1, 20, 128, 20, 128 } } }
  b.st.tick = b.t0 + 1; ORD.on_events(b.st, b.w, b.inf, b.t0 + 1); b.inf.events = {}
  if b:held() == nil then ends("a caution ping on the bot", b, "cancelled")
  else check("a caution ping on the bot", false, "still held") end

  local save = C.PILL_PICKUP_OFF
  b = ordered("capture 7"); b:think(b.t0)
  C.PILL_PICKUP_OFF = true
  b:think(b.t0 + 1)
  ends("pickups are off: other", b, "other")
  b = bot(); b:say("capture 7", 100); b:run(101, 115)
  ends("taken and ended in one think: still one record", b, "other")
  C.PILL_PICKUP_OFF = save
  b = working(); ORD.release_held(b.st, b.inf, nil, true)
  ends("let go with no reason: other", b, "other")
  b = working(); ORD.release_held(b.st, b.inf, nil, true, nil, "stuck")   -- init.lua's stuck give-up
  ends("given up: stuck", b, "stuck")

  -- the order goes to another bot
  b = working()
  ORD.rx(2, "/info obc " .. b:held().oid .. " 0", b.t0 + 1, b.st); b:think(b.t0 + 1)
  ends("another bot has it now: switched", b, "switched")
  b = working(); C.ORDER_CLAIM_TIEBREAK = false
  ORD.rx(2, "/info obc " .. b:held().oid .. " 0", b.t0 + 1, b.st); b:think(b.t0 + 1)
  C.ORDER_CLAIM_TIEBREAK = true
  ends("the same without the tiebreak: switched", b, "switched")

  -- another bot says the order is over
  local function over(b_, t) ORD.rx(2, "/info obx " .. b_:held().oid, t, b_.st); b_:think(t) end
  b = working(); over(b, b.t0 + 1)
  ends("over on the wire: cancelled", b, "cancelled")
  b = ordered("!goto 30 20"); b:think(b.t0); over(b, b.t0 + 1)
  ends("a go-there order over on the wire: cancelled", b, "cancelled")
  b = working(); b.w.pills[5].in_tank = true; over(b, b.t0 + 1)
  ends("over on the wire, and the pill is picked up: done", b, "done")
  b = working(); b:run(b.t0 + 1, b:held().expiry - 5); over(b, b:held().expiry - 4)
  ends("over on the wire at the end of the clock: lapsed", b, "lapsed")

  -- a defend that stood its minute
  b = ordered("defend 9", 58, 20)
  b.st.goal = { kind = "defend_pill", target_id = 9, mx = 60, my = 20 }
  b:run(b.t0, b.t0 + C.ORDER_FOCUS_TICKS)
  ends("defended to the end of the clock: done", b, "done")
  b = ordered("defend 9", 20, 20)
  b.st.goal = { kind = "defend_pill", target_id = 9, mx = 60, my = 20 }
  b:run(b.t0, b.t0 + C.ORDER_FOCUS_TICKS)
  ends("never got to the pill: lapsed", b, "lapsed")

  -- a slot emptied by code that says nothing
  b = working(); b.st.orders.held = nil; b.st._order = nil; b:think(b.t0 + 1)
  ends("a slot emptied without a word: other", b, "other")
end

-- ── the record the engine gets ───────────────────────────────────────────
print("the record the engine gets")
do
  ground(ROAD)
  local b = ordered("attack 5")
  b:drive(PILL5(), line(20, 20, 30, 20)); b:think(b.t0)
  local keys = {}
  local out = ORD.status_out(b.st, b.inf, keys)
  local s = out.order_status
  check("the same table comes back", out == keys, "?")
  check("who, what, where, when", s and s.to == PERSON and s.state == 1 and s.reason == 0 and s.kind == 2
        and s.id == 5 and s.mx == 40 and s.my == 20 and s.eta == 4, s and s.eta)
  check("only once", ORD.status_out(b.st, b.inf, {}).order_status == nil, "again")
  b.st.goal = { kind = "take_cover", mx = 1, my = 1 }; b:think(b.t0 + 1)
  s = ORD.status_out(b.st, b.inf, {}).order_status
  check("a pause has its reason and no time", s and s.state == 4 and s.reason == 2 and s.eta == 255, s and s.reason)
  ORD.release_held(b.st, b.inf, nil, true, nil, "died")
  s = ORD.status_out(b.st, b.inf, {}).order_status
  check("the end", s and s.state == 5 and s.reason == 8, s and s.state)
  local whole = true
  for _, v in pairs(s or {}) do whole = whole and v == math.floor(v) and v >= 0 and v <= 255 end
  check("every field is a whole byte", whole, "?")

  b = go_there(45, 25); b:think(b.t0)
  s = ORD.status_out(b.st, b.inf, {}).order_status
  check("a square has no number", s and s.kind == 1 and s.id == 255 and s.mx == 45 and s.my == 25, s and s.id)

  b = ordered("attack 5")
  b:drive(PILL5(), line(20, 20, 30, 20)); b:think(b.t0)
  b.inf.player_bots = 0x0003                 -- the one who gave it is a bot
  check("nothing goes to a bot", ORD.status_out(b.st, b.inf, {}).order_status == nil, "?")
  check("and the queue is empty", OS_.take(b.st) == nil, "?")

  b = ordered("attack 5")
  b:drive(PILL5(), line(20, 20, 60, 20))
  b:think(b.t0); b.st.orders.status_q[1].eta = 400
  check("a long time is cut to a byte", ORD.status_out(b.st, b.inf, {}).order_status.eta == 254, "?")
end

-- ── the line on the person's map ─────────────────────────────────────────
print("the route")
do
  ground(ROAD)
  C.ORDER_STATUS_ROUTE = true
  local function txt(r) return r and table.concat(r, ",") or "nil" end
  local function join(...)
    local out = {}
    for _, l in ipairs({ ... }) do
      for i = 1, #l, 2 do
        if #out < 2 or out[#out - 1] ~= l[i] or out[#out] ~= l[i + 1] then
          out[#out + 1], out[#out + 2] = l[i], l[i + 1]
        end
      end
    end
    return out
  end
  local function corners(r, x, y)
    local b = bot(x or 20, y or 20); b.st.pf = pf_of(r)
    return OS_.route_corners(b.st, b.inf)
  end
  check("a straight road is two corners", txt(corners(line(20, 20, 30, 20))) == "20,20,30,20", txt(corners(line(20, 20, 30, 20))))
  local bend = join(line(20, 20, 30, 20), line(30, 20, 30, 40))
  local c = corners(bend)
  check("a bend is kept", #c == 6 and c[5] == 30 and c[6] == 40 and math.abs(c[3] - 30) <= 1 and math.abs(c[4] - 20) <= 1, txt(c))
  local off, worst = line(20, 20, 47, 33), 0
  c = corners(off)
  check("a slanted run is one line", #c == 4, txt(c))
  local b = bot(26, 20); b.st.pf = pf_of(bend); b.st.pf.next_mx, b.st.pf.next_my = 27, 20
  c = OS_.route_corners(b.st, b.inf)
  check("it starts at the tank", c[1] == 26 and c[2] == 20 and c[#c] == 40, txt(c))
  local zig = {}
  for i = 0, 39 do zig[#zig + 1] = line(20 + 4 * i, i % 2 == 0 and 20 or 28, 24 + 4 * i, i % 2 == 0 and 28 or 20) end
  c = corners(join(unpack(zig)))
  check("no more corners than the engine sends", #c == 48, #c)
  check("no route, no line", OS_.route_corners({}, bot().inf) == nil, "?")

  b = ordered("attack 5")
  b:drive(PILL5(), line(20, 20, 30, 20)); b:think(b.t0)
  local s = ORD.status_out(b.st, b.inf, {}).order_status
  check("it goes with the status", txt(s.route) == "20,20,30,20", txt(s.route))
  b:run(b.t0 + 1, b.t0 + 60)
  check("the same line is not sent again", ORD.status_out(b.st, b.inf, {}).order_status == nil, "sent")
  b = ordered("attack 5")
  local far = PILL5()
  far.approach_mx, far.standoff_mx = 60, 61
  b:drive(far, line(20, 20, 60, 20)); b:think(b.t0); OS_.take(b.st)
  local first = b:rec().eta
  b.st.pf = pf_of(join(line(20, 20, 40, 21), line(40, 21, 60, 20)))
  b:run(b.t0 + 1, b.t0 + 49)
  check("a new line waits for the second", OS_.take(b.st) == nil, "sent")
  local r = b:run(b.t0 + 50, b.t0 + 50)
  check("then it is sent and the time runs on", near(r.eta, first - 1) and #r.route >= 6, str(r))
  b.st.pf = nil; r = b:run(b.t0 + 51, b.t0 + 102)
  check("a short gap keeps the line", r.route ~= nil and #r.route >= 6, txt(r.route))
  r = b:run(b.t0 + 103, b.t0 + 220)
  check("a long one takes it away", r.route == nil, txt(r.route))
  b.st.goal = { kind = "take_cover", mx = 1, my = 1 }
  b:run(b.t0 + 221, b.t0 + 260)
  check("a pause has no line", b:rec().status == "paused" and b:rec().route == nil, str(b:rec()))
  C.ORDER_STATUS_ROUTE = false
  b = ordered("attack 5")
  b:drive(PILL5(), line(20, 20, 30, 20))
  check("off: the time alone", b:think(b.t0).eta ~= nil and b:rec().route == nil, txt(b:rec().route))
end

-- ── the bot's own search when steering has no route ───────────────────────
print("direct time")
do
  local save, live = _G.cpf_dijkstra_trace_path_by_kind, nil
  _G.cpf_dijkstra_trace_path_by_kind = function(_, x, y)
    if live and x == live[1] and y == live[2] then return nil end
    return line(20, 20, x, y)
  end
  local b = bot(20, 20)
  local function direct(g) return OS_.direct_ticks(b.inf, g) end
  local one = OS_.direct_ticks(b.inf, { kind = "capture_base", mx = 21, my = 20 })
  check("one square", one ~= nil and one > 0, one)
  local base = direct({ kind = "capture_base", mx = 40, my = 20 })
  check("to the square itself: 20 squares", base and math.abs(base - 20 * one) < 1, base)
  live = { 40, 20 }
  local pill = direct({ kind = "attack_pill", mx = 40, my = 20 })
  check("a pill take stops at the pill's range",
        pill and pill > (20 - C.PILL_FIRE_RANGE - 1) * one and pill < (20 - C.PILL_FIRE_RANGE + 2) * 1.5 * one, pill)
  check("no route to the square: no time", direct({ kind = "capture_base", mx = 40, my = 20 }) == nil, "?")
  check("a goal with no square: no time", direct({ kind = "none" }) == nil, "?")
  _G.cpf_dijkstra_trace_path_by_kind = save
end

-- ── a new status has to last ─────────────────────────────────────────────
print("no flicker")
do
  C.ORDER_STATUS_HOLD_TICKS = HOLD
  local b = ordered("attack 5")
  b:drive(PILL5(), line(20, 20, 30, 20)); b:think(b.t0)
  local first, t = b:rec(), b.t0
  local cover = { kind = "take_cover", mx = 1, my = 1 }
  check("the first status is not held back", is(first, "on_way"), str(first))
  b.st.goal = cover; b:run(t + 1, t + HOLD)
  check("a short change is not told", b:rec() == first, str(b:rec()))
  b:drive(PILL5(), line(20, 20, 30, 20)); b:think(t + HOLD + 1)
  b.st.goal = cover; b:run(t + HOLD + 2, t + 2 * HOLD + 1)
  check("the wait starts again each time", is(b:rec(), "on_way"), str(b:rec()))
  b:think(t + 2 * HOLD + 2)
  check("a change that lasts is told", is(b:rec(), "paused", "cover"), str(b:rec()))
  ORD.release_held(b.st, b.inf, nil, true, nil, "died")
  check("an end is never held back", is(b:rec(), "ended", "died"), str(b:rec()))

  b = ordered("attack 5"); t = b.t0
  local function base(id, x) b:drive({ kind = "refuel_at_base", target_id = id, mx = x, my = 20 }, line(20, 20, x, 20)) end
  base(3, 30); b:think(t); first = b:rec()
  for i = 1, 60 do base(i % 10 < 5 and 3 or 6, i % 10 < 5 and 30 or 50); b:think(t + i) end
  check("swapping between two bases: one time, not two", b:rec().eta <= first.eta and is(b:rec(), "paused", "refuel"),
        str(b:rec()) .. " after " .. str(first))
  for i = 61, C.ORDER_STATUS_REFRESH_TICKS + 60 do
    base(i % 10 < 5 and 3 or 6, i % 10 < 5 and 30 or 50); b:think(t + i)
  end
  check("a bot that never settles is still heard from", t + C.ORDER_STATUS_REFRESH_TICKS + 60 - b:rec().tick < C.ORDER_STATUS_REFRESH_TICKS + 1
        and b:rec().seq > first.seq, str(b:rec()))
  local s0 = b:rec().seq
  base(6, 50); b:run(t + 600, t + 600 + HOLD + 1)
  check("a base it settles on is told", b:rec().seq > s0 and b:rec().eta > first.eta, str(b:rec()))
  C.ORDER_STATUS_HOLD_TICKS = 0
end

-- ── one order replaces another, and the queue ────────────────────────────
print("the queue")
do
  local b = ordered("socrates attack 5")
  b:drive(PILL5(), line(20, 20, 30, 20)); b:think(b.t0)
  local first = b:rec()
  local q = drain(b)
  check("one record for the first order", #q == 1 and q[1] == first, #q)
  -- a named order switches the bot at once, in one think
  local t = b.t0 + 10
  b:say("socrates capture 7", t, OTHER_PERSON)
  b:drive({ kind = "capture_pill", target_id = 7, mx = 20, my = 40 }, line(20, 20, 20, 40))
  b:think(t)
  q = drain(b)
  check("replaced in one think: two records", #q == 2, #q)
  check("the old one's end first, to its sender", q[1] and is(q[1], "ended", "switched") and q[1].oid == first.oid
        and q[1].sender == PERSON, str(q[1]))
  check("then the new one's start, to its own", q[2] and is(q[2], "on_way") and q[2].oid ~= first.oid
        and q[2].sender == OTHER_PERSON and q[2].eta == 7, str(q[2]))
  check("seq keeps going up", q[1].seq == first.seq + 1 and q[2].seq == first.seq + 2, str(q[2]))
  check("status is the newest", b:rec() == q[2], str(b:rec()))

  -- nobody drains: the newest record of an order takes the older one's place
  for i = 1, 20 do
    b.st.goal = i % 2 == 1 and { kind = "take_cover", mx = 1, my = 1 }
                or { kind = "capture_pill", target_id = 7, mx = 20, my = 40 }
    b:think(t + i)
  end
  check("one waiting record for one order", #b.st.orders.status_q == 1
        and b.st.orders.status_q[1] == b:rec(), #b.st.orders.status_q)
  for i = 1, 30 do
    b:say(i % 2 == 1 and "socrates attack 5" or "socrates capture 7", t + 100 + i)
    b:think(t + 100 + i)
  end
  check("the queue stays short", #b.st.orders.status_q <= 8, #b.st.orders.status_q)
  check("and keeps the newest", b.st.orders.status_q[#b.st.orders.status_q] == b:rec(), "?")
end

-- ── no person, or the knob off ───────────────────────────────────────────
print("nothing to do")
do
  local b = bot()
  b:run(100, 110)
  check("no order: no record", b:rec() == nil and b.st.orders.status_q == nil, "?")
  check("no orders table: no error", ORD.status_update({}, b.w, b.inf, 1) == nil, "?")

  b = ordered("attack 5")
  b:held().sender = ORD.HINT_SENDER
  b.st.goal = PILL5(); b:run(b.t0, b.t0 + 5)
  ORD.release_held(b.st, b.inf, nil, true)
  check("a scenario hint: no record", b:rec() == nil and b.st.orders.status_track == nil, str(b:rec()))

  C.ORDER_STATUS = false
  b = ordered("attack 5")
  b:drive(PILL5(), line(20, 20, 30, 20))
  b.st.pf.path_chain = nil; trace = line(20, 20, 30, 20); trace_calls = 0
  b:run(b.t0, b.t0 + 200)
  ORD.on_death(b.st, b.inf)
  local o = b.st.orders
  check("knob off: nothing worked out, nothing kept", trace_calls == 0 and o.status == nil and o.status_q == nil
        and o.status_seq == nil and o.status_track == nil, trace_calls)
  C.ORDER_STATUS, trace = true, nil
  check("off in presets", C.PRESETS.keel.ORDER_STATUS == false and C.PRESETS.mast.ORDER_STATUS == false, "?")
end

-- ── it only watches ──────────────────────────────────────────────────────
print("it only watches")
do
  local changes = require("changes")
  -- Every value under t as one string; `skip` = the keys this feature owns.
  local OWN = { status = true, status_q = true, status_seq = true, status_track = true }
  local function dump(t, seen)
    if type(t) ~= "table" then return tostring(t) end
    seen = seen or {}
    if seen[t] then return "seen" end
    seen[t] = true
    local ks = {}
    for k in pairs(t) do if not OWN[k] then ks[#ks + 1] = k end end
    table.sort(ks, function(x, y) return tostring(x) < tostring(y) end)
    local out = {}
    for _, k in ipairs(ks) do out[#out + 1] = tostring(k) .. "=" .. dump(t[k], seen) end
    return "{" .. table.concat(out, ",") .. "}"
  end
  ground(GRASS)
  C.ORDER_STATUS_ROUTE = true
  local cases = {
    { "on_way", PILL5() }, { "working", PILL5("engage") },
    { "refuel", { kind = "refuel_at_base", target_id = 4, mx = 20, my = 30 } },
    { "none", { kind = "none", mx = 0, my = 0 } },
  }
  for _, c in ipairs(cases) do
    local b = ordered("attack 5")
    b:drive(c[2], line(20, 20, c[2].approach_mx or 20, c[2].approach_mx and 20 or 30))
    U.terrain_prev[20 * 256 + 25] = ROAD             -- a change waiting to be seen
    local n = #changes.terrain
    local before = dump(b.st) .. dump(b.w) .. dump(b.inf) .. dump(U.terrain_prev)
    for t = b.t0, b.t0 + 120 do ORD.status_update(b.st, b.w, b.inf, t) end
    check(c[1] .. ": game state and terrain memory untouched",
          before == dump(b.st) .. dump(b.w) .. dump(b.inf) .. dump(U.terrain_prev)
          and #changes.terrain == n, #changes.terrain - n)
  end
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
