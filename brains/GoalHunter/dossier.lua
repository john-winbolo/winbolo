-- =========================================================================
-- dossier.lua -- C.DOSSIER_SNIPER (Andrew, 2026-12-28): how good is each
-- enemy at shooting our builder?
--
-- Each enemy player has a step from 1 (poor) to 9 (very good). It starts at
-- 5, and 5 is exactly the rule without the dossier. The step sets three
-- values of builder_keepout.lua for THAT enemy only (M.adj):
--
--   step                              1     3     5     7     9
--   BUILDER_TRIP_RACE_MAX_DANGER    0.80  0.65  0.50  0.35  0.20
--   TRIP_RACE_LAND_MARGIN (ticks)     0    20    40    50    60
--   keep-out radius (tiles)           4     5     6     7     8
--
-- (steps between are on the straight line; the step-5 column is the knobs'
-- own values, the others are offsets from them.) Any one enemy can still
-- refuse a send. The dossier never turns the builder's protection off.
--
-- A send within C.DOSSIER_SHORT_SEND_TILES of the tank never gets stricter: a
-- step above 5 counts as 5 there (builder_keepout.lua short_send).
--
-- What moves a step (M.update, once per think, after perception):
--   +2    he shot our builder
--   +1    he landed a hard shot on our tank: fired from HARD_TILES or
--         farther, while our tank moved a tile or more across the shot
--   -1    our builder came home from a walk on which he had a clear shot
--         for long enough to turn, fire and land it (once per walk)
--   -0.5  he missed an easy shot at our tank: fired from EASY_TILES or
--         nearer, while our tank stood still
--   DECAY_TICKS with no new evidence: one step back toward 5.
--
-- Trust (Andrew, 2026-12-28: after enough data, resist changing the values
-- and stop going back to the baseline). Each piece of evidence counts one, up
-- to C.DOSSIER_TRUST_EVIDENCE. trust = count / that, 0 .. 1. A move is scaled
-- by 1 - trust * (1 - C.DOSSIER_TRUST_MOVE), the drift toward 5 by 1 - trust:
-- a trusted step does not drift at all.
--
-- Only what the bot sees counts. The shooter of a shell is the visible enemy
-- tank the shell came out of (within MUZZLE_WU behind it when it is first
-- seen); the engine's owner field on the shell is NOT read, because a person
-- cannot see it. A shell with no such tank is nobody's.
--
-- The dossier belongs to a player number and name: a new name in the slot
-- starts again at 5. Allies do not share dossiers.
--
-- Log (debug): DOSSIER t= enemy=pN step a -> b why=...
-- TEST_DOSSIER_SEED (test only) = "pn:step[:count][+...]" sets start steps
-- (and evidence counts).
-- No C mirror: the trip race and the keep-out are Lua only.
-- =========================================================================

local C      = require("constants")
local print2 = require("print2")

local M = {}

local MID, LO, HI = 5, 1, 9
local MUZZLE_WU   = 384     -- a new shell is this near its shooter
local NEAR_WU     = 256     -- a shell this near a target at its end hit it
local GRACE       = 3       -- ticks to wait for the armour drop / the death
local SHELL_WU    = 32      -- a shell's drive per brain tick
local GONE_TICKS  = 5       -- a longer hole between thinks drops the tracks

-- TRIP_RACE_LAND_MARGIN offsets from step 5, by step.
local MARGIN_OFF = { -40, -30, -20, -10, 0, 5, 10, 15, 20 }

-- The three values for a step: limit offset, margin offset, radius offset.
function M.offsets(step)
  local lo = math.floor(step)
  local hi = math.min(lo + 1, HI)
  local f = step - lo
  local m = MARGIN_OFF[lo] + (MARGIN_OFF[hi] - MARGIN_OFF[lo]) * f
  return 0.075 * (MID - step), m, 0.5 * (step - MID)
end

local function name_of(info, pn)
  local n = info and info.player_names
  return n and n[pn + 1] or ""
end

-- The enemy's record; a new one (step 5) when the slot is new or has a new
-- player's name.
local function rec(state, info, pn, now)
  local d = state._dossier
  if not d then d = { en = {}, sh = {} }; state._dossier = d end
  local r = d.en[pn]
  local nm = name_of(info, pn)
  if not r or (nm ~= "" and r.name ~= "" and nm ~= r.name) then
    r = { step = MID, last = now, name = nm, n = 0 }
    d.en[pn] = r
  elseif r.name == "" then
    r.name = nm
  end
  return r
end

-- The enemy's step; 5 with the knob off, no number or no record.
function M.step(state, pn)
  if not C.DOSSIER_SNIPER or pn == nil then return MID end
  local d = state and state._dossier
  local r = d and d.en[pn]
  return r and r.step or MID
end

-- builder_keepout's hook: step, limit offset, margin offset, radius offset
-- for enemy pn, or nil at step 5 (the plain rule).
function M.adj(state, pn)
  local s = M.step(state, pn)
  if s == MID then return nil end
  return s, M.offsets(s)
end

-- 0 .. 1: how much of the evidence we want on him we have.
local function trust(r)
  local want = C.DOSSIER_TRUST_EVIDENCE or 12
  if want <= 0 then return 0 end
  return math.min(1, r.n / want)
end

-- One piece of evidence: move his step by `by`, less the more we know.
local function move(state, info, pn, by, why, now)
  local r = rec(state, info, pn, now)
  local old = r.step
  local new = old + by * (1 - trust(r) * (1 - (C.DOSSIER_TRUST_MOVE or 0.25)))
  new = math.max(LO, math.min(HI, new))
  r.step, r.last, r.n = new, now, r.n + 1
  print2(string.format("DOSSIER t=%d enemy=p%d step %.2f -> %.2f n=%d why=%s", now, pn, old, new, r.n, why))
end
M.move = move

-- Squared distance from (px, py) to the segment (x, y) + s * (ux, uy),
-- s in 0..len.
local function seg_d2(px, py, x, y, ux, uy, len)
  local s = (px - x) * ux + (py - y) * uy
  if s < 0 then s = 0 elseif s > len then s = len end
  local dx, dy = x + ux * s - px, y + uy * s - py
  return dx * dx + dy * dy
end

-- The visible enemy tank a new shell came out of, or nil.
local function shooter(et, x, y, ux, uy)
  local best, bd2
  for i = 1, #et do
    local e = et[i]
    if e.id ~= nil and e.wx and e.wy then
      local dx, dy = x - e.wx, y - e.wy
      local d2 = dx * dx + dy * dy
      if d2 <= MUZZLE_WU * MUZZLE_WU and dx * ux + dy * uy >= -64
         and (not bd2 or d2 < bd2) then
        best, bd2 = e, d2
      end
    end
  end
  return best
end

-- Follow every shell that is not ours. A shell has no id: it is matched to
-- the track with its angle whose next place is where it is now.
local function track_shells(d, info, et, now, man_out)
  local sh = d.sh
  for i = 1, #sh do sh[i].hit_now = false end
  local OS = _G.OBJECT_SHOT or 1
  local obs = info.objects or {}
  for i = 1, #obs do
    local ob = obs[i]
    if ob.type == OS and ob.info ~= 0 and ob.x and ob.y then
      local ang = ob.angle or (ob.direction or 0)
      local found
      for k = 1, #sh do
        local s = sh[k]
        if not s.hit_now and not s.ended and s.ang == ang then
          local step = SHELL_WU * (now - s.tick)
          local dx, dy = s.x + s.ux * step - ob.x, s.y + s.uy * step - ob.y
          if dx * dx + dy * dy <= 48 * 48 then found = s; break end
        end
      end
      if not found then
        local a = ang * math.pi / 128
        local ux, uy = math.sin(a), -math.cos(a)
        found = { ang = ang, ux = ux, uy = uy, x0 = ob.x, y0 = ob.y,
                  tx = info.tankx, ty = info.tanky, man_out = man_out }
        -- ob.info 1 = a hostile tank's shell; 2 = a pillbox's (nobody's).
        local e = ob.info == 1 and shooter(et, ob.x, ob.y, ux, uy) or nil
        if e then
          found.pn = e.id
          local dx, dy = info.tankx - e.wx, info.tanky - e.wy
          found.dist = math.sqrt(dx * dx + dy * dy) / 256
          found.reach = (ob.life or 0) * SHELL_WU
        end
        sh[#sh + 1] = found
      end
      found.x, found.y, found.tick, found.hit_now = ob.x, ob.y, now, true
    end
  end
  for i = 1, #sh do
    local s = sh[i]
    if not s.hit_now and not s.ended then s.ended = now end
  end
end

-- The shell that hit (px, py): the nearest one now ending, or already gone
-- for up to GRACE ticks. A pillbox's shell can be the answer (pn = nil).
local function hitter(d, px, py)
  local best, bd2
  for i = 1, #d.sh do
    local s = d.sh[i]
    if s.ended and not s.used then
      local d2 = seg_d2(px, py, s.x, s.y, s.ux, s.uy, 2 * SHELL_WU)
      if d2 <= NEAR_WU * NEAR_WU and (not bd2 or d2 < bd2) then best, bd2 = s, d2 end
    end
  end
  return best
end

-- Was the shell s, just gone with no hit, an easy shot at our tank?
local function easy_miss(state, info, s)
  if not s.pn or s.used or s.man_out then return false end
  if s.dist > (C.DOSSIER_EASY_TILES or 4) then return false end
  local mx, my = info.tankx - s.tx, info.tanky - s.ty
  if mx * mx + my * my > 64 * 64 then return false end          -- we moved
  local len = s.reach or 0
  -- It had to fly far enough, and close past us: farther out it was aimed
  -- at something else; through us and no hit = something stopped it.
  local along = (s.tx - s.x0) * s.ux + (s.ty - s.y0) * s.uy
  if along < 0 or len < along then return false end
  local d2 = seg_d2(s.tx, s.ty, s.x0, s.y0, s.ux, s.uy, len)
  if d2 > 384 * 384 or d2 < 144 * 144 then return false end
  local flown = (s.x - s.x0) * s.ux + (s.y - s.y0) * s.uy
  return flown + 2 * SHELL_WU >= along
end

local function tank_shots(state, info, d, now)
  local arm = info.armour or 0
  if d.arm and arm < d.arm then
    local s = hitter(d, info.tankx, info.tanky)
    if s then
      s.used = true
      if s.pn and s.dist >= (C.DOSSIER_HARD_TILES or 5) then
        local across = math.abs((info.tankx - s.tx) * s.uy - (info.tanky - s.ty) * s.ux)
        if across >= 256 then
          move(state, info, s.pn, C.DOSSIER_HARD_HIT or 1, string.format("hard_hit d=%.1f", s.dist), now)
        end
      end
    end
  end
  d.arm = arm
end

local CLEAR_GAP = 5   -- brain ticks: a shorter break in the clear shot does not end it

-- While he is out: does a visible enemy have a clear shot at him for long
-- enough to turn, fire and land it (the trip race's own land time)?
local function watch_walk(state, info, d, et, now)
  local w = d.walk
  if (now - w.t0) % 5 ~= 0 then return end
  local race = require("builder_keepout")._race
  local gun = (C.BUILDER_TRIP_GUN_TILES or 7) * 256
  local mx, my = info.man_x, info.man_y
  for i = 1, #et do
    local e = et[i]
    local pn = e.id
    if pn ~= nil and e.wx and e.wy and not w.had[pn] then
      local dx, dy = mx - e.wx, my - e.wy
      if dx * dx + dy * dy <= gun * gun
         and race.shot_clear(state.world or {}, e.wx, e.wy, mx, my) then
        local c = w.clear[pn]
        if not c then
          c = { t = now, need = race.land_tick(0, bit.rshift(e.wx, 8), bit.rshift(e.wy, 8),
                                               bit.rshift(mx, 8), bit.rshift(my, 8),
                                               e.obj and e.obj.direction) }
          w.clear[pn] = c
        end
        c.ok = now
        if now - c.t >= c.need then w.had[pn] = true end
      elseif w.clear[pn] and now - w.clear[pn].ok > CLEAR_GAP then
        -- One blocked look (he walks past the corner of a pill) is no cover.
        w.clear[pn] = nil
      end
    end
  end
end

local function builder(state, info, d, et, now)
  local ms = info.man_status
  if ms == C.LGM_MOVING and info.man_x and info.man_y then
    if not d.walk then d.walk = { t0 = now, clear = {}, had = {} } end
    d.walk.x, d.walk.y = info.man_x, info.man_y
    watch_walk(state, info, d, et, now)
    return
  end
  local w = d.walk
  if not w then return end
  if ms == C.LGM_DEAD then
    -- The shell can end a tick or two after the status changes.
    w.dead = w.dead or now
    local s = hitter(d, w.x, w.y)
    if s then
      s.used = true
      d.walk = nil
      if s.pn then move(state, info, s.pn, C.DOSSIER_KILL_BUILDER or 2, "shot_builder", now) end
    elseif now - w.dead >= GRACE then
      d.walk = nil
    end
    return
  end
  d.walk = nil
  if w.dead then return end
  for pn = 0, 15 do
    if w.had[pn] then move(state, info, pn, -(C.DOSSIER_WALK_SURVIVED or 1), "walk_survived", now) end
  end
end

local function seed(state, info, d, now)
  local s = C.TEST_DOSSIER_SEED
  if s == nil or s == "" or d.seeded == s then return end
  d.seeded = s
  for pn, st, n in s:gmatch("(%d+):([%d%.]+):?(%d*)") do
    local r = rec(state, info, tonumber(pn), now)
    r.n = tonumber(n) or 0
    r.step = math.max(LO, math.min(HI, tonumber(st)))
    r.last = now
    print2(string.format("DOSSIER t=%d enemy=p%s step %g why=test_seed", now, pn, r.step))
  end
end

-- init.lua, once per think, after perception and before the trip record's
-- update. Off = never called.
function M.update(state, info, now)
  local d = state._dossier
  if not d then d = { en = {}, sh = {} }; state._dossier = d end
  if d.tick and (now - d.tick > GONE_TICKS or now < d.tick) then
    d.sh, d.walk, d.arm = {}, nil, nil
  end
  d.tick = now
  seed(state, info, d, now)
  if not (info.tankx and info.tanky) then return end
  local et = state.perc and state.perc.enemy_tanks or {}
  for i = 1, #et do
    if et[i].id ~= nil then rec(state, info, et[i].id, now) end
  end
  track_shells(d, info, et, now, info.man_status == C.LGM_MOVING)
  builder(state, info, d, et, now)
  tank_shots(state, info, d, now)
  -- Judge and drop the shells gone for GRACE ticks.
  local keep = {}
  for i = 1, #d.sh do
    local s = d.sh[i]
    if s.ended and now - s.ended >= GRACE then
      if easy_miss(state, info, s) then
        move(state, info, s.pn, -(C.DOSSIER_EASY_MISS or 0.5), string.format("easy_miss d=%.1f", s.dist), now)
      end
    else
      keep[#keep + 1] = s
    end
  end
  d.sh = keep
  local decay = C.DOSSIER_DECAY_TICKS or 6000
  for pn = 0, 15 do
    local r = d.en[pn]
    if r and r.step ~= MID and now - r.last >= decay then
      local most = 1 - trust(r)
      local by = math.max(-most, math.min(most, MID - r.step))
      r.last = now
      if by ~= 0 then
        print2(string.format("DOSSIER t=%d enemy=p%d step %.2f -> %.2f n=%d why=no_evidence",
                             now, pn, r.step, r.step + by, r.n))
        r.step = r.step + by
      end
    end
  end
end

return M
