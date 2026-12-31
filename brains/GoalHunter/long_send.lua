-- =========================================================================
-- long_send.lua -- C.LONG_SEND (Andrew, 2026-12-28; on in HELM): "the
-- more bots there are the more they long send the lgm, as if they don't trust
-- the enemy will be able to kill the lgm ... so many bots it's fine if a few
-- lose builder; some will have builder".
--
-- level = allies part * pills part, each 0 .. 1 on a straight line. The log
-- shows caution = 1 - level: 100% is the plain rule.
--
-- Allies part: 0 at LONG_SEND_FREE_ALLIES or fewer allied bots with a live
-- builder, 1 at LONG_SEND_FULL_ALLIES or more.
-- An allied bot counts when it was heard within SQUAD_ALLY_MAX_AGE, its tank
-- is alive, and it does not say that its builder is dead ("nol=1" in its
-- /info state, sent only with the knob on). So when builders die the level
-- drops, and the bots that still have one get careful again. Human team-mates
-- do not count.
--
-- Pills part (Andrew, 2026-12-28: "with more pills, we can afford to be more
-- reckless"): 0 at a pill share of LONG_SEND_PILL_FREE or less, 1 at
-- LONG_SEND_PILL_FULL or more. Share = our team's pills / (ours + enemy's),
-- carried ones too. Neutral and dead pills do not count; a pill on the map
-- the bot knows nothing about counts as the enemy's.
--
-- What the level changes (all of it at level 1, none at level 0):
--   * the trip race's danger limit: + LONG_SEND_DANGER (at most 1 = the race
--     refuses nothing);
--   * the race's land margin: down to 0;
--   * the enemy tank keep-out radius: - LONG_SEND_KEEPOUT tiles;
--   * a pill placement on safe ground: the builder goes from up to
--     LONG_SEND_PLACE_DIST tiles, not only from beside the spot;
--   * a placement on a square a hostile pill covers: the send distance grows
--     from PLACE_COVERAGE_SEND_DIST to LONG_SEND_COVER_DIST.
-- With C.DOSSIER_SNIPER the enemy's step is applied first, this on top.
--
-- Knob off: every function gives the old value.
-- Log: LONG_SEND, one line when the ally count or the pill share changes.
-- No line while the caution stays at 100%.
-- =========================================================================

local bit        = require("bitcompat")
local C          = require("constants")
local ally_state = require("ally_state")
local print2     = require("print2")

local M = {}

-- Allied bots with a live tank and, as far as we know, a live builder.
function M.count(state, now)
  local dead = state.tank_dead_at
  local n = 0
  for pn, slot in ally_state.iter_active(now, C.SQUAD_ALLY_MAX_AGE or 1750) do
    if pn ~= state.player_number then
      local gone = dead and dead[pn] and dead[pn] > (slot.last_tick or 0)
      if not gone and not (slot.info and slot.info.nol) then n = n + 1 end
    end
  end
  return n
end

-- Our team's pills and the enemy's, as the bot knows them.
function M.pills(state)
  local w = state.world
  local ours, own, theirs = 0, 0, 0
  local pills = w and w.pills or {}
  for _, p in pairs(pills) do
    if p.in_tank or (p.health or 0) > 0 then
      if p.owner == "hostile" then theirs = theirs + 1
      elseif p.owner == "friendly" and p.in_tank then own = own + 1
      elseif p.owner == "friendly" or p.owner == "allied" then ours = ours + 1 end
    end
  end
  local mask = w and w._pills_on_map
  if type(mask) == "number" then
    for id = 0, 31 do
      if bit.band(mask, bit.lshift(1, id)) ~= 0 and not pills[id] then theirs = theirs + 1 end
    end
  end
  return ours + math.max(own, state.prev_carried_pills or 0), theirs
end

local function part(v, lo, hi)
  return math.max(0, math.min(1, (v - lo) / math.max(0.001, hi - lo)))
end

-- 0 .. 1. One count a tick.
function M.level(state)
  if not C.LONG_SEND or not state then return 0 end
  local now = state.tick or 0
  local m = state._long_send
  if m and m.tick == now then return m.level end
  local n = M.count(state, now)
  local ours, theirs = M.pills(state)
  local share = ours + theirs > 0 and ours / (ours + theirs) or 0
  local f = part(n, C.LONG_SEND_FREE_ALLIES or 2, C.LONG_SEND_FULL_ALLIES or 8)
            * part(share, C.LONG_SEND_PILL_FREE or 0.4, C.LONG_SEND_PILL_FULL or 0.8)
  if (f > 0 or (m and m.level > 0))
     and (not m or m.n ~= n or m.ours ~= ours or m.theirs ~= theirs) then
    print2(string.format("LONG_SEND t=%d allies_with_builder=%d pills=%d/%d caution=%.0f%%",
                         now, n, ours, ours + theirs, 100 * (1 - f)))
  end
  if not m then m = {}; state._long_send = m end
  m.tick, m.n, m.level, m.ours, m.theirs = now, n, f, ours, theirs
  return f
end

-- builder_keepout's hooks.
function M.race(state, lim, margin)
  local f = M.level(state)
  if f <= 0 then return lim, margin end
  return math.max(lim, math.min(1, lim + f * (C.LONG_SEND_DANGER or 0.5))), margin * (1 - f)
end

function M.keepout(state, r)
  return math.max(0, r - M.level(state) * (C.LONG_SEND_KEEPOUT or 3))
end

-- Leash tiles from which a placement on safe ground is sent; 0 = only from
-- beside the spot, the old rule.
function M.place_dist(state)
  return M.level(state) * (C.LONG_SEND_PLACE_DIST or 8)
end

-- The same for a square a hostile pill covers.
function M.cover_dist(state)
  local d = C.PLACE_COVERAGE_SEND_DIST or 5
  return d + M.level(state) * math.max(0, (C.LONG_SEND_COVER_DIST or 10) - d)
end

return M
