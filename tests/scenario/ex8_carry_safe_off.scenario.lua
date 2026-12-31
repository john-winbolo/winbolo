-- ex8_carry_safe_off -- video arena.
--
-- GATE: ticks=7000 bots=0 ai=yesfull gametype=open
-- GATE: skip=video arena (knob on/off pair), not a gate test; run alone with --only ex8_carry_safe_off --run-skipped
-- Carrying 1 pill at 10 armour, builder in the tank, the tank starts ON
-- base NEAR's pad (131,118). NEAR is padhit for the brain: neutral pills
-- (132,126) and (130,110) are each 8.06 tiles from the pad, inside the
-- 8.71 reach test, and on opposite sides, so no park point is safe. The
-- engine (PILLBOX_RANGE 2048 = 8.0 tiles) cannot shoot a tank on the pad
-- centre, so the danger cost stays low and today's pick (with the +500
-- hop cost of leaving a pad) keeps NEAR. Both ON and OFF run with
-- cfg=PILL_DANGER_MULT=0.05: at the normal 1.0 the padhit pad costs about
-- 1250 and today's pick leaves NEAR anyway, so the rule has nothing to
-- change. Base SAFE (117,118), 14 tiles W,
-- is padsafe. ON: rule B of REFUEL_CARRY_SAFE_BASE picks SAFE
-- (carrysafe chip). OFF: today's pick, NEAR.
--
-- Knob REFUEL_CARRY_SAFE_BASE OFF.

local TOKENS = "cfg=PILL_DANGER_MULT=0.05;cfg=REFUEL_CARRY_SAFE_BASE=false"
WANT = "off"
local TANK = { x = 131, y = 118, dir = 0 }
TANK0 = { x = 124, y = 118, dir = 0 }
BASES = { { name = "NEAR", x = 131, y = 118 }, { name = "SAFE", x = 117, y = 118 } }
PILLS = { { 132, 126, 15, at = "start" }, { 130, 110, 15, at = "start" } }
STOCKS = { armour = 10, shells = 20, trees = 5, mines = 0 }
CARRY = 1
KILL_LGM = false

-- Map: copy of bsv2_shield_a_corner.map (open grass 92..160, no forest).
-- The map's own base is taken off; the script adds the bases below
-- (owner p0, kept full), the pills, and the tank's stocks. The tank is
-- teleported to TANK at the start (after the spawn settles).
--
-- Pills: each PILLS row { x, y, armour, at } is a neutral pill. at = "start"
-- puts it down at the start; at = "on_pad" puts it down when the tank has
-- stood 1 s on base NEAR's pad (a pill that wakes up on the pad: the refuel
-- pick at the start sees no pill there).
-- CARRY = 1: one pill of ours is put in the tank at the start.
-- KILL_LGM = true: the builder is killed when the pill wakes up.
--
-- Log lines: EX8 start / EX8 on_base <name> / EX8 left_base <name> /
-- EX8 pill_up / EX8 lgm / EX8_BUILT / EX8_TANK_DIED / EX8_RESULT.

local P0 = 0
TANK0 = TANK0 or TANK   -- where the tank waits first (it sees the bases from there)
local frame, phase = 0, "setup"
local spawned = false
local A = { bases = {}, pills = {}, first = nil, on = nil, on_since = nil, visits = {},
            hits = 0, hits_pad = 0, pad_ticks = {}, walls = 0, lgm = nil, dead = 0,
            pill_up = false, min_arm = 99, carry_n = nil }

function on_choose_start(g, p) return 1 end

local function add_pill(g, r)
  local n, code = g.add_pill(r[1], r[2], game.NEUTRAL, r[3])
  if not n then g.log("EX8 add_pill refused: " .. tostring(code)); return end
  A.pills[#A.pills + 1] = n
  g.log(string.format("EX8 pill_up t=%d #%d (%d,%d) armour=%d", g.tick(), n, r[1], r[2], r[3]))
end

function on_setup(g)
  g.set_rule("base_armour_give", 1)
  for i = 1, g.num_bases() do if g.base(i) then g.remove_base(i) end end
  for _, b in ipairs(BASES) do
    local n, code = g.add_base(b.x, b.y, P0, 90, 90, 90)
    if not n then g.log("EX8 add_base refused: " .. tostring(code)) end
    A.bases[#A.bases + 1] = { n = n, x = b.x, y = b.y, name = b.name }
  end
  for _, r in ipairs(PILLS) do if r.at == "start" then add_pill(g, r) end end
  for _, f in ipairs(FORESTS or {}) do g.set_tile(f[1], f[2], g.TERRAIN.forest) end
  g.log(string.format("EX8 setup %s want=%s", GATE_NAME or "?", WANT))
end

local function base_at(x, y)
  for _, b in ipairs(A.bases) do if b.x == x and b.y == y then return b end end
  return nil
end

function on_built(g, p, action, x, y, scripted)
  if p ~= P0 or scripted then return end
  if action == "building" then A.walls = A.walls + 1 end
  local t = g.tank(P0)
  g.log(string.format("EX8_BUILT t=%d %s (%d,%d) tank=(%s,%s) trees=%s", g.tick(), action, x, y,
    tostring(t and t.mx), tostring(t and t.my), tostring(t and t.trees)))
end

function on_lgm_died(g, p, killer, mx, my, scripted)
  if p ~= P0 then return end
  A.dead = A.dead + 1
  g.log(string.format("EX8_LGM_DIED t=%d at (%d,%d) killer=%s scripted=%s", g.tick(), mx, my, tostring(killer), tostring(scripted)))
end

function on_tank_killed(g, victim, killer, cause, scripted)
  if victim == P0 then g.log(string.format("EX8_TANK_DIED t=%d cause=%s", g.tick(), tostring(cause))) end
end

function on_tank_hit(victim, attacker, cause, amount, pill, scripted)
  if victim ~= P0 or pill == nil then return end
  A.hits = A.hits + 1
  local t = game.tank(P0)
  if t and A.on then A.hits_pad = A.hits_pad + 1 end
end

function on_tick(g, tick)
  frame = frame + 1
  if not spawned and frame >= 8 then
    spawned = true
    local t = { slot = P0, name = "HELM", team = 0, start = 1 }
    if TOKENS ~= "" then t.init = g.init_tokens(TOKENS) end
    local u, err = g.spawn_bot(t)
    if u == nil then g.log("EX8 spawn_bot failed: " .. tostring(err)) end
  end
  local t = g.tank(P0)
  if not t then return end
  if phase == "setup" then
    if frame == 70 or frame == 140 then
      local T = (frame == 70 and TANK0) or TANK
      g.teleport(P0, T.x, T.y, T.dir); g.set_boat(P0, false); g.set_speed(P0, 0)
    end
    -- stocks at the first teleport: the scripted armour drop reads as
    -- damage, and HAUL_STUCK_UNDER_FIRE (STUCK_UNDER_FIRE_TICKS 40) must
    -- not see it once the tank is on the pad (70 brain ticks later)
    if frame == 70 then g.set_stocks(P0, STOCKS) end
    if frame == 140 then
      if CARRY > 0 then
        local n, code = g.add_pill(150, 150, P0, 15)
        if n then
          A.carry_n = n
          local ok, e = g.give_pill(P0, n)
          g.log(string.format("EX8 give pill #%d to p0: %s %s", n, tostring(ok), tostring(e)))
        else
          g.log("EX8 add carry pill refused: " .. tostring(code))
        end
      end
      phase = "run"
      g.log(string.format("EX8 start t=%d tank=(%d,%d) armour=%d trees=%d carry=%d", tick, TANK.x, TANK.y,
        STOCKS.armour, STOCKS.trees, CARRY))
    end
    return
  end
  -- keep the bases full
  if tick % 300 == 0 then
    for _, b in ipairs(A.bases) do if b.n then g.set_base_stock(b.n, 90, 90, 90 - (tick / 300) % 2) end end
  end
  if t.dead then return end
  if t.armour < A.min_arm then A.min_arm = t.armour end
  local b = base_at(t.mx, t.my)
  local name = b and b.name or nil
  if name ~= A.on then
    if A.on then
      g.log(string.format("EX8 left_base %s t=%d armour=%d", A.on, tick, t.armour))
    end
    if name then
      g.log(string.format("EX8 on_base %s t=%d armour=%d", name, tick, t.armour))
      if not A.first then A.first = name end
      A.visits[name] = (A.visits[name] or 0) + 1
    end
    A.on, A.on_since = name, tick
  end
  if name then A.pad_ticks[name] = (A.pad_ticks[name] or 0) + 2 end
  if not A.pill_up and name == "NEAR" and tick - A.on_since >= 100 then
    A.pill_up = true
    for _, r in ipairs(PILLS) do if r.at == "on_pad" then add_pill(g, r) end end
    if KILL_LGM then
      local ok, e = g.kill_lgm(P0, nil, true)
      g.log(string.format("EX8 kill_lgm t=%d: %s %s", tick, tostring(ok), tostring(e)))
    end
  end
  local bl = g.builder(P0)
  if bl then
    local k = string.format("%s (%d,%d)", tostring(bl.state), bl.mx or -1, bl.my or -1)
    if k ~= A.lgm then
      A.lgm = k
      g.log(string.format("EX8 lgm t=%d %s", tick, k))
    end
  end
  if tick % 500 == 0 then
    g.log(string.format("EX8_STATE t=%d tank=(%d,%d) arm=%d sh=%d trees=%d on=%s", tick, t.mx, t.my,
      t.armour, t.shells, t.trees, tostring(A.on)))
  end
end

VERDICT_CHECK = function(g)
  local t = g.tank(P0)
  local pads = {}
  for k, v in pairs(A.pad_ticks) do pads[#pads + 1] = string.format("%s=%d", k, v) end
  table.sort(pads)
  local s = string.format("first=%s pad_ticks{%s} hits=%d on_pad_hits=%d walls=%d lgm_dead=%d min_arm=%d arm=%s",
    tostring(A.first), table.concat(pads, " "), A.hits, A.hits_pad, A.walls, A.dead, A.min_arm,
    tostring(t and t.armour))
  g.log("EX8_RESULT " .. s)
  return true, s
end

-- == Gate verdict (2026-12-11) ==
-- knob off (old rule): PASS = the old bug shows:
-- carrying a pill, the tank stays on the padhit base NEAR and takes pill hits there.
-- The arena's own check above still runs and logs its RESULT lines; only
-- its pass/fail is replaced here.
local result_lines = VERDICT_CHECK
VERDICT_CHECK = function(g, tick)
  local ok, s = result_lines(g, tick)
  if not ok then s = (string.gsub(s, "^[^;]*; ", "", 1)) end
  if A.hits_pad >= 1 then return true, s end
  return false, "bug did not show: no pill hit on the pad; " .. s
end
