-- =========================================================================
-- long_send.lua -- C.LONG_SEND (Andrew, 2026-12-28; off by default): "the
-- more bots there are the more they long send the lgm, as if they don't trust
-- the enemy will be able to kill the lgm ... so many bots it's fine if a few
-- lose builder; some will have builder".
--
-- The level goes from 0 (LONG_SEND_FREE_ALLIES or fewer allied bots with a
-- live builder) to 1 (LONG_SEND_FULL_ALLIES or more), straight line between.
-- An allied bot counts when it was heard within SQUAD_ALLY_MAX_AGE, its tank
-- is alive, and it does not say that its builder is dead ("nol=1" in its
-- /info state, sent only with the knob on). So when builders die the level
-- drops, and the bots that still have one get careful again. Human team-mates
-- do not count.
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
-- Log: LONG_SEND, one line when the ally count changes.
-- =========================================================================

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

-- 0 .. 1. One count a tick.
function M.level(state)
  if not C.LONG_SEND or not state then return 0 end
  local now = state.tick or 0
  local m = state._long_send
  if m and m.tick == now then return m.level end
  local n = M.count(state, now)
  local lo, hi = C.LONG_SEND_FREE_ALLIES or 2, C.LONG_SEND_FULL_ALLIES or 8
  local f = math.max(0, math.min(1, (n - lo) / math.max(1, hi - lo)))
  if not m or m.n ~= n then
    print2(string.format("LONG_SEND t=%d allies_with_builder=%d level=%.2f", now, n, f))
  end
  if not m then m = {}; state._long_send = m end
  m.tick, m.n, m.level = now, n, f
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
