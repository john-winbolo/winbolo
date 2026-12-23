-- =============================================================================
-- ally_state.lua — pre-allocated per-bot shared-state slate
-- =============================================================================
-- Each GoalHunter brain tracks what every player slot (allies + self) is
-- currently doing, so the local bot can coordinate (don't double-team the
-- same pill, yield to a higher-cost ally, target the same enemy together,
-- etc.).
--
-- Data shape per slot:
--   info      : open-ended hash of string keys → string values.  The set of
--                keys is whatever the most recent /info state message
--                carried.  Common keys: goal, sub, target, cost, mx, my,
--                help, plus per-goal extras (ppt, pill_id, ...).  Receiver
--                clears every key not in the incoming message, so stale
--                keys self-evict.
--   last_tick : tick number of the most recent update for staleness checks.
--   active    : true once at least one update has landed for this slot.
--
-- GC discipline:
--   * Slot tables (and their .info hashes) are allocated ONCE at init.
--     Subsequent updates set/clear keys in place — Lua's hash part keeps
--     its allocated buckets even after entries are nilled, so a steady-
--     state key set produces zero allocations.
--   * Short repeated state names ("attack_pill", "build_walls") are
--     interned, so re-assigning the same string is free.
-- =============================================================================

local M = {}

local C = require("constants")

local MAX_TANKS = 16

-- C.INFO_EXTRA_KEEP_HANDSHAKE (Andrew 2026-12-08): how long, in brain ticks
-- (50 = 1 s), a key set by set_handshake survives an ally's /info extra
-- that does not carry it, counted from the key's last set. Sized from each
-- sender's resend: brj/bac go out every tick while pending and have no
-- clear message (a stopped reject/accept leaves only by this age-out);
-- pblk/bwl have a clear message and a HS_HEARTBEAT_TICKS heartbeat (two
-- beats + slack). A key not listed here evicts as before.
-- Andrew approved 2026-12-08
-- The /info handshake heartbeat (review round 5, finding 7): a live pblk,
-- bwl, bbk or pch payload is resent every HS_HEARTBEAT_TICKS (init.lua,
-- blitz_blocker.tx, pt2_claim.tx). A receiver keeps it for two beats + 50
-- ticks of slack (HS_HEARTBEAT_KEEP_TICKS = 650): here for pblk/bwl, and
-- blitz_blocker's bbk store (RX_MAX_AGE). One place, so a new heartbeat
-- moves the keep with it.
local HS_HEARTBEAT_TICKS = 300
local HS_HEARTBEAT_KEEP_TICKS = 2 * HS_HEARTBEAT_TICKS + 50
M.HS_HEARTBEAT_TICKS = HS_HEARTBEAT_TICKS
M.HS_HEARTBEAT_KEEP_TICKS = HS_HEARTBEAT_KEEP_TICKS
local HS_KEEP_TICKS = { brj = 25, bac = 25,
                        pblk = HS_HEARTBEAT_KEEP_TICKS, bwl = HS_HEARTBEAT_KEEP_TICKS }
M.HS_KEEP_TICKS = HS_KEEP_TICKS   -- unit tests
M.MAX_TANKS = MAX_TANKS

M.slots = {}

-- Count of slots currently flagged .active == true. Maintained at every
-- .active flip below: set_info / merge_info / set_handshake increment on a
-- false→true edge, clear decrements on a true→false edge. init() needs no
-- maintenance — it only ever sets slots inactive, and runs once before any
-- activation, so the counter stays 0. Lets iter_active skip the 16-slot
-- scan when nothing is active.
local n_active = 0

-- Shared no-op iterator returned by iter_active when n_active == 0, so the
-- empty case yields nothing and runs no scan.
local function iter_none() return nil end

-- Review round 4 (finding 12): the blitz blocker's "/info bbk" store lives
-- outside the slots; clear it with them (only when that module is loaded).
local function bbk_rx_clear(pn)
  local BB = package.loaded["blitz_blocker"]
  if type(BB) == "table" and BB.rx_clear then BB.rx_clear(pn) end
end

-- Stateless iterators for iter_active: the generic `for` passes back the
-- invariant value and the last player number, so no call allocates.
-- iter_any_age yields every active slot after player number pn.
local function iter_any_age(_, pn)
  local slots = M.slots
  while pn < MAX_TANKS - 1 do
    pn = pn + 1
    local slot = slots[pn]
    if slot ~= nil and slot.active then return pn, slot end
  end
  return nil
end

-- iter_fresh yields every active slot after pn last heard from at tick
-- min_tick or later.
local function iter_fresh(min_tick, pn)
  local slots = M.slots
  while pn < MAX_TANKS - 1 do
    pn = pn + 1
    local slot = slots[pn]
    if slot ~= nil and slot.active and slot.last_tick >= min_tick then
      return pn, slot
    end
  end
  return nil
end

-- Initialization
-- Allocates the 16 slots up-front.  Idempotent: a second call resets every
-- slot to empty without re-allocating the slot or info table.
function M.init()
  bbk_rx_clear(nil)
  for pn = 0, MAX_TANKS - 1 do
    local slot = M.slots[pn]
    if not slot then
      M.slots[pn] = {
        info      = {},
        last_tick = 0,
        state_tick = 0,
        active    = false,
      }
    else
      for k in pairs(slot.info) do slot.info[k] = nil end
      if slot.extra then for k in pairs(slot.extra) do slot.extra[k] = nil end end
      if slot.hs then for k in pairs(slot.hs) do slot.hs[k] = nil end end
      slot.last_tick = 0
      slot.state_tick = 0
      slot.active    = false
    end
  end
end

-- Read accessors
function M.get(player_num)
  return M.slots[player_num]
end

function M.is_fresh(player_num, now, max_age)
  local slot = M.slots[player_num]
  if slot == nil or not slot.active then return false end
  if max_age == nil then return true end
  return (now - slot.last_tick) <= max_age
end

-- Read a single key from a bot's info hash.  Returns "" if absent so the
-- caller doesn't have to handle nil.  For number-typed keys (cost, help)
-- the caller wraps with tonumber() — wire format is all strings.
function M.get_key(player_num, key)
  local slot = M.slots[player_num]
  if slot == nil then return "" end
  return slot.info[key] or ""
end

-- Replace a slot's info hash with new_hash.  Every key not present in
-- new_hash is cleared (set to nil) so stale fields evict.  Updates
-- last_tick + activates the slot.  new_hash MUST contain only string
-- values; callers feeding numbers should tostring() them first.
function M.set_info(player_num, now, new_hash)
  local slot = M.slots[player_num]
  if slot == nil then return end
  local info = slot.info
  -- Clear every existing key so anything absent from new_hash evicts —
  -- EXCEPT keys that arrived via /info extra (tracked on slot.extra),
  -- which represent supplementary fields the sender ships on idle
  -- ticks.  Without this protection a /info state arriving after a
  -- /info extra would wipe attack_pill's "p=..." until the sender's
  -- next idle tick, leaving receivers blind in between.
  local extra = slot.extra
  for k in pairs(info) do
    if not (extra and extra[k]) then info[k] = nil end
  end
  -- Apply new keys.
  for k, v in pairs(new_hash) do info[k] = v end
  slot.last_tick  = now
  -- state_tick tracks when the GOAL/TARGET/SUB fields themselves were last
  -- refreshed (full /info state only). merge_info (/info extra) bumps
  -- last_tick for staleness but does NOT carry goal/target, so consumers that
  -- need to know "is this goal current?" must compare against state_tick, not
  -- last_tick — otherwise a stream of /info extra heartbeats makes a stale goal
  -- look fresh (saw a live blitz call wrongly pruned this way).
  slot.state_tick = now
  if not slot.active then n_active = n_active + 1 end
  slot.active     = true
end

-- Merge new_hash into the slot WITHOUT clearing existing keys.
-- Used by /info extra so a sender can ship supplementary fields on a
-- separate tick without wiping the keys an earlier /info state set.
-- Updates last_tick so heartbeat-style staleness checks still see the
-- slot as fresh.
function M.merge_info(player_num, now, new_hash)
  local slot = M.slots[player_num]
  if slot == nil then return end
  local info = slot.info
  -- Track every key we receive via /info extra on slot.extra so the
  -- next /info state doesn't wipe them.  Lazy-init the set so the
  -- common-case "this bot never sends extras" stays allocation-free.
  local extra = slot.extra
  if extra == nil then extra = {}; slot.extra = extra end
  -- /info extra carries the sender's COMPLETE current extra set (the
  -- sender rebuilds it from scratch each send), so any extra key absent
  -- from new_hash has been dropped and must evict.  Without this a stale
  -- "p=" (an ally's old attack_pill standoff) would linger forever,
  -- because set_info deliberately protects extra keys from its own
  -- eviction sweep.  /info state keys (never tracked on slot.extra) are
  -- left untouched.
  -- C.INFO_EXTRA_KEEP_HANDSHAKE (Andrew 2026-12-08): a key that came on
  -- its own verb (set_handshake: brj, bac, pblk, bwl) is not part of the
  -- /info extra set, so it stays while its sender keeps it fresh (see
  -- HS_KEEP_TICKS). Off = every absent key evicts, as before.
  local hs = slot.hs
  local keep = hs ~= nil and C.INFO_EXTRA_KEEP_HANDSHAKE
  for k in pairs(extra) do
    if new_hash[k] == nil then
      local t = keep and hs[k]
      if not (t and HS_KEEP_TICKS[k] and now - t <= HS_KEEP_TICKS[k]) then
        info[k]  = nil
        extra[k] = nil
        if hs then hs[k] = nil end
      end
    end
  end
  for k, v in pairs(new_hash) do
    info[k]  = v
    extra[k] = true
    if hs then hs[k] = nil end
  end
  slot.last_tick = now
  if not slot.active then n_active = n_active + 1 end
  slot.active    = true
end

-- Set ONE commander->soldier handshake key (brj / bac) that arrives on its own
-- short /info verb instead of being bundled into the big /info state slate (which
-- blows past the 128-byte chat cap and gets dropped on the wire — the reject/accept
-- then never reaches the soldier). Tracked on slot.extra so a later /info state's
-- set_info won't wipe it. value == nil/"" clears the key (commander stopped
-- rejecting/accepting). Bumps last_tick only — handshake carries no goal/sub.
function M.set_handshake(player_num, now, key, value)
  local slot = M.slots[player_num]
  if slot == nil then return end
  local extra = slot.extra
  if extra == nil then extra = {}; slot.extra = extra end
  -- slot.hs[key] = tick of the last set (merge_info keep window). Pure
  -- bookkeeping: read only with C.INFO_EXTRA_KEEP_HANDSHAKE on.
  local hs = slot.hs
  if hs == nil then hs = {}; slot.hs = hs end
  if value == nil or value == "" then
    slot.info[key] = nil
    extra[key]     = nil
    hs[key]        = nil
  else
    slot.info[key] = value
    extra[key]     = true
    hs[key]        = now
  end
  slot.last_tick = now
  if not slot.active then n_active = n_active + 1 end
  slot.active    = true
end

function M.clear(player_num)
  bbk_rx_clear(player_num)
  local slot = M.slots[player_num]
  if slot == nil then return end
  for k in pairs(slot.info) do slot.info[k] = nil end
  if slot.extra then for k in pairs(slot.extra) do slot.extra[k] = nil end end
  if slot.hs then for k in pairs(slot.hs) do slot.hs[k] = nil end end
  slot.last_tick = 0
  if slot.active then n_active = n_active - 1 end
  slot.active    = false
end

-- Iteration helper.  Yields (player_num, slot) for active+fresh slots.
function M.iter_active(now, max_age)
  -- Fast path: with no slot active the scan would walk all 16 slots and
  -- yield nothing, so hand back the shared no-op iterator instead — no
  -- closure allocated, no scan run.
  if n_active == 0 then return iter_none end
  -- No closure: the generic `for` carries the two values the scan needs. The
  -- age test (now - last_tick) <= max_age is last_tick >= now - max_age, so
  -- one number stands for both now and max_age.
  if max_age == nil then return iter_any_age, nil, -1 end
  return iter_fresh, now - max_age, -1
end

-- =============================================================================
-- Overlay
-- =============================================================================
-- Right-middle HUD table: one row per active slot.  Columns are
-- (#, goal, sub, target, cost, data) where the first five are PROMOTED
-- well-known keys and `data` is the remaining k=v pairs from .info.
--
-- Caller passes:
--   viz             — the viz module
--   now             — current tick
--   self_player_num — local bot's slot, highlighted cyan
--   max_age         — ticks; slots older than this render gray
--
-- Pixel layout: anchored to top-right.  Header at y=200, rows +14 px each.

local _HEADER_FMT = "%-3s %-13s %-13s %-10s %-5s %-6s"
local _ROW_FMT    = "%-3d %-13s %-13s %-10s %-5s %-6d"

-- Keys we promote to dedicated columns.  Everything else falls into `data`.
local _PROMOTED = { goal = true, sub = true, target = true, cost = true }

-- Scratch buffer reused across draws so the per-tick k=v render doesn't
-- create a fresh array.
local _kv_buf = {}

local function _build_data_string(info)
  local n = 0
  for k, v in pairs(info) do
    if not _PROMOTED[k] then
      n = n + 1
      _kv_buf[n] = k .. "=" .. v
    end
  end
  for i = n + 1, #_kv_buf do _kv_buf[i] = nil end
  if n == 0 then return "" end
  return table.concat(_kv_buf, " ")
end

function M.draw(viz, now, self_player_num, max_age)
  if viz == nil or not viz.is_on or not viz.is_on("ally_state_overlay") then
    return
  end
  if not viz.hud_text then return end

  local x      = 480
  local y0     = 200
  local row_dy = 14

  viz.hud_text("ally_state_overlay", x, y0,
               string.format(_HEADER_FMT, "#", "goal", "sub", "target", "cost", "stale"),
               "topright", 200, 200, 200, 220)

  local y = y0 + row_dy
  for pn = 0, MAX_TANKS - 1 do
    local slot = M.slots[pn]
    if slot ~= nil and slot.active then
      local stale = max_age ~= nil and (now - slot.last_tick) > max_age
      local is_self = (self_player_num ~= nil and pn == self_player_num)
      local r, g, b, a
      if stale then
        r, g, b, a = 120, 120, 120, 180
      elseif is_self then
        r, g, b, a = 120, 220, 255, 255
      else
        r, g, b, a = 160, 255, 160, 240
      end
      local info = slot.info
      viz.hud_text("ally_state_overlay", x, y,
                   string.format(_ROW_FMT,
                                 pn,
                                 info.goal   or "",
                                 info.sub    or "",
                                 info.target or "",
                                 info.cost   or "",
                                 now - slot.last_tick),
                   "topright", r, g, b, a)
      y = y + row_dy
    end
  end

  -- Free-form k=v data rendered as a SEPARATE block, left-anchored, below
  -- the columnar table.  It is kept OUT of the table above because the
  -- HUD is right-anchored: a variable-length data string lengthens the
  -- whole row, which slides every column left and breaks alignment.
  -- Left-anchoring (topleft) pins the left edge so the "p<pn>" prefixes
  -- line up while the ragged k=v payload extends rightward.
  local dx = 140
  y = y + row_dy
  viz.hud_text("ally_state_overlay", dx, y, "data", "topleft", 200, 200, 200, 220)
  y = y + row_dy
  for pn = 0, MAX_TANKS - 1 do
    local slot = M.slots[pn]
    if slot ~= nil and slot.active then
      local data = _build_data_string(slot.info)
      if data ~= "" then
        local stale = max_age ~= nil and (now - slot.last_tick) > max_age
        local is_self = (self_player_num ~= nil and pn == self_player_num)
        local r, g, b, a
        if stale then
          r, g, b, a = 120, 120, 120, 180
        elseif is_self then
          r, g, b, a = 120, 220, 255, 255
        else
          r, g, b, a = 160, 255, 160, 240
        end
        viz.hud_text("ally_state_overlay", dx, y,
                     string.format("p%-2d %s", pn, data),
                     "topleft", r, g, b, a)
        y = y + row_dy
      end
    end
  end
end

-- =============================================================================
-- Chat log
-- =============================================================================
-- Ring buffer of the most recent chat messages this brain saw or sent.
-- Used by the "chat_log_overlay" HUD so a human watching BrainTest can
-- follow the /info traffic in real time.  Allocated once, slots reused —
-- entry tables are not freed/recreated, only their fields are overwritten.

local CHAT_LOG_CAP = 20

local _cl_entries = {}
local _cl_head    = 1   -- next write slot (1..CHAT_LOG_CAP)
local _cl_count   = 0   -- 0..CHAT_LOG_CAP

for i = 1, CHAT_LOG_CAP do
  _cl_entries[i] = { dir = "", sender = 0, text = "", tick = 0 }
end

-- Record a chat line.  dir is "in" or "out".  sender is the player_num
-- of the originator (self for outbound, the actual sender for inbound).
function M.chat_log_add(dir, sender, text, tick)
  if text == nil or text == "" then return end
  local e = _cl_entries[_cl_head]
  e.dir    = dir
  e.sender = sender or 0
  e.text   = text
  e.tick   = tick or 0
  _cl_head = (_cl_head % CHAT_LOG_CAP) + 1
  if _cl_count < CHAT_LOG_CAP then _cl_count = _cl_count + 1 end
end

-- Draw the chat log under the ally state table.  Shows ONLY entries
-- from the current tick — older messages drop off as the tick advances.
-- Newest-on-top within that tick.
function M.draw_chat_log(viz, now, self_player_num)
  if viz == nil or not viz.is_on or not viz.is_on("chat_log_overlay") then
    return
  end
  if not viz.hud_text then return end

  local x      = 480
  local y0     = 460
  local row_dy = 14

  viz.hud_text("chat_log_overlay", x, y0,
               string.format("chat log (tick %d)", now), "topright",
               200, 200, 200, 220)

  local y = y0 + row_dy
  for i = 0, _cl_count - 1 do
    local idx = _cl_head - 1 - i
    while idx < 1 do idx = idx + CHAT_LOG_CAP end
    local e = _cl_entries[idx]
    if e.tick == now then
      local r, g, b, a
      if e.dir == "out" then
        r, g, b, a = 120, 220, 255, 255
      else
        r, g, b, a = 160, 255, 160, 240
      end
      local arrow = (e.dir == "out") and ">" or "<"
      local line = string.format("%s p%-2d %s", arrow, e.sender, e.text)
      viz.hud_text("chat_log_overlay", x, y, line, "topright", r, g, b, a)
      y = y + row_dy
    end
  end
end

return M
