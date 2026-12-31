-- neutralpair_g13n_swerve_off -- SEND_STEER_YIELD_SWERVE and SEND_STEER_FOLLOW_AHEAD false (MAST rule), other knobs HELM: the g13 neutral pair moment; np9 died at brain 1,814 without a dodge, a builder send-steer lock held the tank still in pill #12's shell line (Andrew's bug report, 2026-12-12).
-- Same ground as neutralpair_g13n_drive_on (copy, map copy). REFIT video pair for SEND_STEER_YIELD_SWERVE / SEND_STEER_FOLLOW_AHEAD.
-- REFIT phase 3 video test (2026-12-12). Copy of the g13 Oil Rig moment
-- (debug session 20261212_113145_1_g13_oil_helmloss_part9of21, bot 1 Sonny
-- Chiba, HELM, brain tick 40,084 = engine 80,168). Terrain, pill squares,
-- owners and armour, and base owners and stocks are the real ones at that
-- frame (read from its brainrec.btr). Map: real map slots, terrain at 40,084
-- (generator D:/Development/gh_util_tests/work/np3/gen_map_g13.py).
-- GATE: ticks=24000 bots=0 ai=yesfull gametype=open
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only neutralpair_g13n_swerve_off --run-skipped
--
-- THE GROUND (game squares):
--   NEUTRAL pills: brain #12 (129,122) armour 13, brain #13 (130,122) armour 15.
--   our pills: #1 (135,116), #11 (135,114), #10 (131,130), #14 (128,133), #4, #6, #9 (south).
--   enemy pills: #0 (126,127), #2 (127,116), #5 (123,141), #7 (115,136), #8 (125,132).
--   brain #3 and #15 rode in enemy tanks at 40,084: removed here.
--   The front line runs north-south at about x 131-132 by the pair; the
--   standoff point Andrew named (136,119) is east of it, on our side.
--   Our tank (p0, HELM, alone; no enemy tanks) starts at Sonny's brain-40,798 square
--   (140,121), east of the standoff point, with 40 armour, 40 shells, 39 mines, 16 trees, builder in tank.
-- CHECKS (logged NPG13_* lines; the verdict only says if both were taken):
--   (a) the first pair pill shot, and when; (b) both kills in one trip, or a
--   retreat between them (tank goals in print2); (c) armour lost, time to
--   take both.

local TOKENS = "cfg=SEND_STEER_YIELD_SWERVE=false;cfg=SEND_STEER_FOLLOW_AHEAD=false"
local p0, ENEMY = 0, 1
local START = { 140, 121 }
local PERIOD = 300
-- brain id -> { x, y, owner ("our" / "enemy" / "neutral"), armour }
local PILLS = {
  [0] = { 126, 127, "enemy", 15 }, [1] = { 135, 116, "our", 15 }, [2] = { 127, 116, "enemy", 14 },
  [3] = false, [4] = { 127, 142, "our", 15 }, [5] = { 123, 141, "enemy", 15 },
  [6] = { 124, 138, "our", 15 }, [7] = { 115, 136, "enemy", 15 }, [8] = { 125, 132, "enemy", 15 },
  [9] = { 123, 142, "our", 3 }, [10] = { 131, 130, "our", 15 }, [11] = { 135, 114, "our", 15 },
  [12] = { 129, 122, "neutral", 13 }, [13] = { 130, 122, "neutral", 15 },
  [14] = { 128, 133, "our", 15 }, [15] = false,
}
-- game base number -> { owner, armour, shells, mines } (engine 80,168)
local BASES = {
  { "our", 4, 4, 4 }, { "enemy", 42, 19, 67 }, { "enemy", 72, 72, 72 }, { "our", 90, 88, 90 },
  { "our", 37, 12, 32 }, { "our", 36, 36, 36 }, { "enemy", 90, 90, 90 }, { "our", 4, 4, 4 },
  { "enemy", 56, 24, 40 }, { "enemy", 38, 40, 22 }, { "enemy", 90, 16, 90 }, { "our", 61, 8, 79 },
  { "our", 84, 19, 90 }, { "our", 28, 16, 44 }, { "our", 12, 12, 12 }, { "enemy", 90, 76, 90 },
}
local PAIR = { 12, 13 } -- brain ids; game pill = id + 1

local A = { placed = false, flip = 0, next_stock = PERIOD, next_trace = 0, tank_dead = 0,
            hit = {}, down = {}, ours = {}, arm_min = 40, arm0 = nil, t0 = nil, done = nil,
            last_arm = nil, eb_arm = {} }

local function seat(o) if o == "our" then return p0 elseif o == "enemy" then return ENEMY end return nil end

function on_setup(g)
  for id = 0, 15 do
    local n, q = id + 1, PILLS[id]
    if q == false then
      g.remove_pill(n)
    elseif q then
      local ok, code = g.move_pill(n, q[1], q[2])
      if not ok then g.log(string.format("NPG13 move pill %d refused: %s", n, tostring(code))) end
      if q[3] == "neutral" then g.set_pill_owner(n, g.NEUTRAL) else g.set_pill_owner(n, seat(q[3])) end
      g.set_pill_armour(n, q[4])
    end
  end
  for i = 1, math.min(#BASES, g.num_bases()) do
    local b = BASES[i]
    g.set_base_owner(i, seat(b[1]))
    g.set_base_stock(i, b[2], b[3], b[4])
    if b[1] == "enemy" then A.eb_arm[i] = b[2] end
  end
  local t = { slot = p0, name = "HELM", team = 0 }
  if TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
  g.spawn_bot(t)
  local s = {}
  for id = 0, 15 do
    local p = g.pill(id + 1)
    if p then s[#s + 1] = string.format("#%d(%d,%d)o%s a%s", id, p.x or -1, p.y or -1, tostring(p.owner), tostring(p.armour)) end
  end
  g.log(string.format("NPG13_ARENA %s tokens=%s pills: %s", GATE_NAME or "?", TOKENS, table.concat(s, " ")))
end

function on_choose_start(g, p)
  if p == p0 then return 2 end
  return nil
end

-- A bot reads a hostile base's armour only from EVENT_BASE_STOCK (sent on a
-- change): flip the mines by one every PERIOD ticks so the reading stays
-- fresh. Armour is never healed.
local function assert_stock(g)
  A.flip = 1 - A.flip
  for i, arm0 in pairs(A.eb_arm) do
    local b = g.base(i)
    if b and b.owner == ENEMY then
      local arm = b.armour
      if arm > arm0 then arm = arm0 end
      A.eb_arm[i] = arm
      g.set_base_stock(i, arm, nil, math.max(0, (b.mines or 0) - A.flip + (1 - A.flip)))
    end
  end
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim == p0 then
    A.tank_dead = A.tank_dead + 1
    g.log(string.format("NPG13_TANK died t=%d cause=%s", g.tick(), tostring(cause)))
  end
end

local function pair_str(g)
  local s = {}
  for _, id in ipairs(PAIR) do
    local p = g.pill(id + 1)
    s[#s + 1] = string.format("#%d o%s a%s", id, tostring(p and p.owner), tostring(p and p.armour))
  end
  return table.concat(s, " ")
end

function on_tick(g, tick)
  local t = g.tank(p0)
  if not A.placed and t and not t.dead then
    A.placed = true
    g.teleport(p0, START[1], START[2])
    g.set_stocks(p0, { armour = 40, shells = 40, trees = 16, mines = 39 })
    A.t0 = tick
    A.arm0 = 40
    g.log(string.format("NPG13 placed t=%d at (%d,%d)", tick, START[1], START[2]))
    return
  end
  if tick >= A.next_stock then
    A.next_stock = tick + PERIOD
    assert_stock(g)
  end
  if not A.t0 or not t then return end
  if not t.dead and t.armour < A.arm_min then A.arm_min = t.armour end
  if A.last_arm and not t.dead and t.armour < A.last_arm then
    g.log(string.format("NPG13 armour hit t=%d %d -> %d at (%d,%d)", tick, A.last_arm, t.armour, t.mx, t.my))
  end
  A.last_arm = (not t.dead) and t.armour or nil
  for k, id in ipairs(PAIR) do
    local p = g.pill(id + 1)
    local a0 = PILLS[id][4]
    if p then
      if not A.hit[k] and p.owner ~= p0 and (p.armour or 0) < a0 then
        A.hit[k] = tick
        g.log(string.format("NPG13 pair pill #%d first hit t=%d armour %d", id, tick, p.armour))
      end
      if not A.down[k] and (p.armour or 1) <= 0 then
        A.down[k] = tick
        g.log(string.format("NPG13 pair pill #%d down t=%d tank (%d,%d) arm %d", id, tick, t.mx, t.my, t.armour))
      end
      if not A.ours[k] and p.owner == p0 then
        A.ours[k] = tick
        g.log(string.format("NPG13 pair pill #%d OURS t=%d (%s,%s)", id, tick, tostring(p.x), tostring(p.y)))
      end
    end
  end
  if not A.done and A.ours[1] and A.ours[2] then
    A.done = tick
    g.log(string.format("NPG13_RESULT both pair pills ours t=%d (%.1f s after start) armour min %d deaths %d",
      tick, (tick - A.t0) / 100.0, A.arm_min, A.tank_dead))
  end
  if tick >= A.next_trace then
    A.next_trace = tick + 250
    g.log(string.format("NPG13 trace t=%d tank (%d,%d) dead=%s arm=%s sh=%s tr=%s pills=%s | %s",
      tick, t.mx, t.my, tostring(t.dead), tostring(t.armour), tostring(t.shells), tostring(t.trees),
      tostring(t.pills), pair_str(g)))
  end
end

VERDICT_CHECK = function(g)
  local s = string.format("hit %s/%s down %s/%s ours %s/%s armour min %d deaths %d",
    tostring(A.hit[1]), tostring(A.hit[2]), tostring(A.down[1]), tostring(A.down[2]),
    tostring(A.ours[1]), tostring(A.ours[2]), A.arm_min, A.tank_dead)
  return A.done ~= nil, s
end
