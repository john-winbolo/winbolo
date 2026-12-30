local bit = require('bitcompat')
-- =========================================================================
-- GoalHunter/world.lua — base/pill tracking, anger model, spatial index
--
-- Invariant: pill and base IDs are stable for the entire game session (Bolo
-- allocates them at map load and never frees them). That lets us mutate the
-- existing record in place on each tick instead of reallocating, and keep
-- the pill_at / base_at spatial indexes incrementally maintained instead of
-- rebuilding both from scratch every tick.
-- =========================================================================

local C       = require("constants")
local U       = require("util")
local log     = require("logger")
local metrics = require("metrics")
local print2  = require("print2")
local TAG     = "[" .. C.BRAIN_NAME .. "]"

-- clock_us is registered as a global by braincore.c; fall back to 0 so the
-- replay harness (which doesn't inject a real clock_us) doesn't crash.
local clock_us = clock_us or function() return 0 end

local M = {}

local function owner_string(obj_info)
  local hostile = (bit.band(obj_info, OBJECT_HOSTILE)) ~= 0
  local neutral = (bit.band(obj_info, OBJECT_NEUTRAL)) ~= 0
  if neutral then return "neutral" end
  if hostile then return "hostile" end
  return "friendly"
end

-- Classify a pill by its raw owner PLAYER NUMBER + carried state.
--
-- WinBolo pillboxes are SHARED team property: a DEPLOYED (built, on-map) pill
-- is treated identically whether I or a teammate placed it — so an ally's
-- deployed pill resolves to "friendly", and every existing my-pill consumer
-- (reposition, repair, coverage, defend, no-friendly-fire) just works.
-- The ONLY pill that is distinctly a teammate's is one carried IN HIS TANK,
-- which we tag "allied" so it (a) counts toward team totals and (b) is never
-- treated as a target/threat or repositioned (it's inside his tank).
--
-- Only the event path carries the real player number; the object scan only
-- has alliance bits, so we cache owner_player on the pill and reuse it there.
-- (Map objects are always deployed, so the scan passes in_tank=false.)
local function classify_owner(owner_val, info, in_tank)
  if owner_val == NEUTRAL_PLAYER then return "neutral" end
  if owner_val == (info and info.player_number) then return "friendly" end
  local allies = (info and info.allies) or 0
  if (bit.band(allies, (bit.lshift(1, owner_val)))) ~= 0 then
    return in_tank and "allied" or "friendly"
  end
  return "hostile"
end

local function mkey(mx, my) return my * 256 + mx end

-- Hostile-pill setup tell: a hostile pill NEWLY APPEARING at (or moving
-- to) a tile within DEFEND_LGM_NEAR_RADIUS of a deployed team pill is an
-- offensive plant — the same attack-setup signature as seeing the enemy
-- LGM building. Stamp the nearby team pills' _lgm_near_tick so defend's
-- setup tier fires. (First-sighting false positives are rare: team pill
-- view keeps our pills' surroundings continuously observed, so a hostile
-- pill near one genuinely IS new.)
local function stamp_hostile_plant_tell(world, mx, my, owner_str, tick)
  if owner_str ~= "hostile" then return end
  local r = C.DEFEND_LGM_NEAR_RADIUS or 6
  for _, tp in pairs(world.pills) do
    if tp.owner == "friendly" and (tp.health or 0) > 0
       and not (tp.in_tank or tp.carrier or tp._synth_carry)
       and math.abs(tp.mx - mx) <= r and math.abs(tp.my - my) <= r then
      tp._lgm_near_tick = tick
    end
  end
end

-- Incremental pill_at maintenance. Multiple pills can share a tile (pickup /
-- replace transients), so pill_at[k] is a list. Invariant: a pill is indexed at
-- EXACTLY its current (mx,my) iff DEPLOYED (not in_tank) — a carried pill holds
-- no tile. We track each pill's current index key in world._pill_ikey[id] and
-- remove BY ID from where it ACTUALLY sits, so an entry is never stranded when a
-- pill is captured (→in_tank), moves, is replaced by a fresh table, or deleted.
-- (A stranded entry is exactly what let a captured pill phantom-block shots and
-- linger as a fake capturable.) Call pill_reindex after any state change.
local function pill_unindex(world, id)
  local ik = world._pill_ikey and world._pill_ikey[id]
  if ik == nil then return end
  local list = world.pill_at[ik]
  if list then
    for i = #list, 1, -1 do if list[i].id == id then table.remove(list, i) end end
    if #list == 0 then world.pill_at[ik] = nil end
  end
  world._pill_ikey[id] = nil
end

-- Re-index pill `id` to match its current state: pull any prior entry (wherever
-- it sat), then re-add at its current tile UNLESS carried (in_tank → no tile).
-- Idempotent — safe to call on every update.
local function pill_reindex(world, id, p)
  pill_unindex(world, id)
  if not p or p.in_tank then return end
  local k = mkey(p.mx, p.my)
  local list = world.pill_at[k]
  if not list then list = {}; world.pill_at[k] = list end
  list[#list + 1] = { id = id, pill = p }
  world._pill_ikey = world._pill_ikey or {}
  world._pill_ikey[id] = k
end

-- PILLS WHOSE SQUARE WE DO NOT KNOW.  The server does not tell a player where
-- a pill is unless that player can see it.  A pill update for a pill out of
-- view carries the last square this player was given, with bit 0x20 of the
-- flags byte (PILL_POS_CURRENT, pillbox.h) clear.  Owner, armour and the
-- in-tank bit are still real.  When such an update says a pill we held as
-- carried is now out of the tank, the pill was put down somewhere we were not
-- told about, and the square we hold is where it was picked up.
--
-- Such a record moves out of world.pills into world.pills_unk.  Every reader
-- of world.pills uses the square (tile index, influence, targets, counts by
-- role, overlays), so a record that is not there cannot be read as a pill
-- standing on a square.  It is not relayed to allies either.  It comes back
-- into world.pills when we are told the square: an update with 0x20 set, an
-- update that says it is in a tank, the object scan seeing it, or an ally's
-- known-world record at or after the tick we lost it (sync_ally_world).
-- pos_unknown_tick is that tick; 0 means we never had a square for it.
local function pill_mark_unknown(world, id, p, tick)
  pill_unindex(world, id)
  world.pills[id] = nil
  if world._ally_carry_ids then world._ally_carry_ids[id] = nil end
  p.pos_unknown      = true
  p.pos_unknown_tick = tick
  p.in_tank          = false
  p.carrier          = nil
  p._synth_carry     = nil
  p._kw_ally         = nil
  world.pills_unk = world.pills_unk or {}
  world.pills_unk[id] = p
end

-- Move a record from world.pills_unk back into world.pills, or return nil if
-- there is none.  The caller sets the square and calls pill_reindex.
local function pill_take_back(world, id)
  local t = world.pills_unk
  local p = t and t[id]
  if p == nil then return nil end
  t[id] = nil
  p.pos_unknown      = nil
  p.pos_unknown_tick = nil
  world.pills[id] = p
  return p
end

-- Safety net only — nothing calls this in the hot path now that update and
-- process_events maintain pill_at / base_at incrementally. Kept around for
-- debugging / replay re-seeding if a snapshot ever arrives without indexes.
local function rebuild_index(world)
  local pill_at = {}
  local ikey = {}
  for id, p in pairs(world.pills) do
    if not p.in_tank then   -- carried pills hold no tile
      local k = mkey(p.mx, p.my)
      pill_at[k] = pill_at[k] or {}
      pill_at[k][#pill_at[k] + 1] = { id = id, pill = p }
      ikey[id] = k
    end
  end
  world.pill_at = pill_at
  world._pill_ikey = ikey

  local base_at = {}
  for id, b in pairs(world.bases) do
    local k = mkey(b.mx, b.my)
    base_at[k] = { id = id, base = b }
  end
  world.base_at = base_at
end

-- REMOVED ITEMS.  A scenario can take a pill or a base off the map for good
-- (game.remove_pill / game.remove_base).  The slot stays, so the ids above it
-- do not move, but the item never shows in the object scan again -- and from
-- the object scan alone that looks exactly like an item that went out of
-- sight.  The engine says which ids are still on the map in
-- info.pills_on_map / info.bases_on_map (bit n = id n).  Both are nil from an
-- engine that predates them, and then every id counts as on the map.
local function id_on_map(mask, id)
  if mask == nil or type(id) ~= "number" or id < 0 or id > 31 then return true end
  return bit.band(mask, bit.lshift(1, id)) ~= 0
end

-- Take the masks from this think's info.  Called by both per-tick entry
-- points (process_events runs first) so every path below reads the same
-- masks.
local function note_on_map(world, info)
  world._pills_on_map = info.pills_on_map
  world._bases_on_map = info.bases_on_map
end

-- Drop every record of a pill or base that is no longer on the map, with its
-- tile index entry.  Every goal and order that names the id then finds no
-- record and lets go, the way it does for any target that is gone.
local function purge_removed(world)
  local pm, bm = world._pills_on_map, world._bases_on_map
  if pm ~= nil then
    for id in pairs(world.pills) do
      if not id_on_map(pm, id) then
        pill_unindex(world, id)
        world.pills[id] = nil
        if world._ally_carry_ids then world._ally_carry_ids[id] = nil end
        print2(string.format("WORLD_REMOVED t=%d pill#%d is off the map", world.tick or 0, id))
      end
    end
    if world.pills_unk then
      for id in pairs(world.pills_unk) do
        if not id_on_map(pm, id) then world.pills_unk[id] = nil end
      end
    end
  end
  if bm ~= nil then
    for id, b in pairs(world.bases) do
      if not id_on_map(bm, id) then
        local k = mkey(b.mx, b.my)
        local e = world.base_at[k]
        if e and e.id == id then world.base_at[k] = nil end
        world.bases[id] = nil
        print2(string.format("WORLD_REMOVED t=%d base#%d is off the map", world.tick or 0, id))
      end
    end
  end
end

-- MOVED PILLS.  A pill can be picked up and put down again where this bot
-- cannot see it.  The record here then still holds the square it was lifted
-- from, and every goal goes on planning around a pill that is not there.  The
-- bot is not told where the pill went, so the record is dropped: the pill is
-- then one the bot has not seen, which is what every goal already copes with
-- at the start of a game, and it gets a record again when the bot or an ally
-- next sees it.
--
-- The square the pill left and the tick are kept, so an ally's older report
-- of that same square is not taken up again (sync_ally_world).  A report of
-- any other square is news and is taken whatever its tick.
local function forget_pill(world, id, tick, mx, my, why)
  pill_unindex(world, id)
  world.pills[id] = nil
  -- A record held without a square (pill_mark_unknown) goes too, so an
  -- ally's report of the old square cannot bring it back (sync_ally_world).
  if world.pills_unk then world.pills_unk[id] = nil end
  world._pill_left = world._pill_left or {}
  world._pill_left[id] = { tick = tick, mx = mx, my = my }
  print2(string.format("WORLD_FORGOT t=%d pill#%d %s", tick or 0, id, why))
end

-- Drop every pill record whose square the bot can see this think and which
-- the engine did not list.  The engine lists every pill whose square, as the
-- bot's own game state holds it, is inside the view (pillsGetBrainPillsInRect).
-- A record made from the bot's own sightings and events holds that same
-- square, so one missing from a square in view is not on that square.  This
-- catches a pill lifted while the bot was looking elsewhere, for which no
-- event ever reached it.
--
-- A record whose square came from an ally's report (_kw_ally) can be ahead of
-- the bot's own game state: the ally has seen the pill on its new square and
-- the bot's game state still holds the old one until the server next sends it
-- the pills in its view.  Such a record is dropped only after its square has
-- been in view and unlisted for C.PILL_ALLY_VIEW_GRACE thinks running, which
-- is longer than the wait for that send.
--
-- Only the tank's own view is used, and one column and one row less than the
-- engine scans, so this can only ever claim to see less than the engine does:
-- a pill on the edge is kept, never dropped by mistake.  The views round the
-- team's pills are left out for the same reason.  A carried pill holds no
-- square and is left alone.  With no view in the info (an older engine, a
-- test) nothing is dropped.
local function forget_pills_missing_from_view(world, info, tick)
  if info.dead then return end
  local l, t = info.view_left, info.view_top
  local w, h = info.view_width, info.view_height
  if not (l and t and w and h) or w < 1 or h < 1 then return end
  local r, b = l + w - 1, t + h - 1
  if l < 0 or t < 0 or r > 255 or b > 255 then return end
  local grace = C.PILL_ALLY_VIEW_GRACE or 150
  for id, p in pairs(world.pills) do
    if p._obj_tick ~= tick
       and not (p.in_tank or p.carrier or p._synth_carry) then
      if not (p.mx >= l and p.mx <= r and p.my >= t and p.my <= b) then
        p._view_miss_tick = nil
      elseif p._kw_ally then
        p._view_miss_tick = p._view_miss_tick or tick
        if tick - p._view_miss_tick >= grace then
          forget_pill(world, id, tick, p.mx, p.my, string.format(
            "not on (%d,%d), an ally's square in view for %d thinks",
            p.mx, p.my, grace))
        end
      else
        forget_pill(world, id, tick, p.mx, p.my, string.format(
          "not on (%d,%d), which is in view", p.mx, p.my))
      end
    end
  end
end

-- Fold allies' advertised carried-pill ids (comms `carry=` field) into the
-- pill table as allied/in-tank entries. In-tank pills are dropped by the C
-- per-tick pill scan (pillsGetBrainPillsInRect requires inTank==FALSE) and the
-- EVENT_PILL_UPDATE that flips in_tank is view-rect gated in non-advantage AI
-- mode — so a bot out of view never learns the team is holding a pill. The
-- carrier knows its own carried ids first-hand (it stood on the pill at
-- pickup) and advertises them; we synthesize a minimal allied/in-tank entry
-- here so the portfolio counts + de-confliction stay consistent team-wide.
--   ally_carry: { [pill_id] = carrier_player_num }   (self excluded by caller)
function M.sync_ally_carried(world, ally_carry, now)
  local prev = world._ally_carry_ids
  local cur = nil
  for id, pn in pairs(ally_carry) do
    local p = world.pills[id]
    -- An ally's advert can name a pill that has since been removed from the
    -- map; never bring its record back.
    if not id_on_map(world._pills_on_map, id) then goto continue_carry end
    -- The engine has told us this pill is out of the tank and on the map at a
    -- square we do not know (see pill_mark_unknown).  An advert has no tick,
    -- so it can be older than that update; it must not put the pill back into
    -- the tank.
    if world.pills_unk and world.pills_unk[id] then goto continue_carry end
    -- Never clobber first-hand knowledge refreshed THIS tick by a real event
    -- (last_seen == now) — the in-view truth always wins over the advert.
    if not (p and (p.last_seen or 0) >= now) then
      if p == nil then
        p = { mx = 0, my = 0, health = 0, anger = 0, anger_tick = 0,
              last_hit_tick = 0, under_attack = false, attack_tick = 0,
              attack_damage = 0 }
        world.pills[id] = p
      end
      p.owner        = "allied"
      p.owner_player = pn
      p.in_tank      = true
      p.carrier      = pn
      p.last_seen    = now
      p._synth_carry = pn
      pill_reindex(world, id, p)   -- now carried → pull it off the tile index
    end
    cur = cur or {}; cur[id] = true
    ::continue_carry::
  end
  -- Evict phantom carries no longer advertised (carrier deployed / left view /
  -- died): a purely-synthesized in-tank ghost would otherwise linger forever.
  -- Only drop entries WE synthesized that no real event has refreshed this
  -- tick — a far bot honestly doesn't know where the pill landed until it sees
  -- it, which is no worse than the pre-fix "team doesn't have that pill" state.
  if prev then
    for id in pairs(prev) do
      if not (cur and cur[id]) then
        local p = world.pills[id]
        if p and p._synth_carry and p.in_tank and (p.last_seen or 0) < now then
          pill_unindex(world, id)
          world.pills[id] = nil
        end
      end
    end
  end
  world._ally_carry_ids = cur
end

-- PT2_START_BUILDER_SAFE (run_c7): the hit ticks for the engine's reload
-- ladder (pt2_start.engine_reload). The list starts over once the pill has
-- had time to come back to its calm reload from any level
-- (pill_attack_ticks steps of pill_cooldown_ticks). Every hit counts,
-- whoever fired the shell: our own, an ally's, an enemy's, or another
-- pill's (run_c12 gap_n: in a double take the take target's shells hit the
-- other pill, and each one halves its speed). lost: the armour lost this
-- tick; one hit per pill_shell_damage of it (pillbox.c takes that much a
-- shell), at least one.
local function note_eng_hit(p, info, tick, lost)
  if not C.PT2_START_BUILDER_SAFE then return end
  local r = info and info.rules
  local A = r and type(r.pill_attack_ticks) == "number" and r.pill_attack_ticks or 100
  local cd = r and type(r.pill_cooldown_ticks) == "number" and r.pill_cooldown_ticks or 32
  local dmg = r and type(r.pill_shell_damage) == "number" and r.pill_shell_damage or 1
  if dmg < 1 then dmg = 1 end
  local n = math.max(1, math.floor((lost or 1) / dmg))
  local h = p._eng_hits
  if not h or (h[#h] and tick - h[#h] > A * cd) then h = {} end
  for _ = 1, n do h[#h + 1] = tick end
  p._eng_hits = h
end
M.note_eng_hit = note_eng_hit   -- unit tests

-- The map's live player start squares: info.gameinfo.starts = { x1, y1,
-- x2, y2, ... } (braincore.c; map squares, the same space as the bases').
-- world.starts = { { mx =, my = }, ... }, rebuilt only when the list
-- changes. nil from an engine that predates it. (Andrew, 2026-12-06: the
-- placement sea term exempts squares near a start.)
local function note_starts(world, info)
  local g = info.gameinfo
  local s = g and g.starts
  if s == nil then world.starts = nil; return end
  local cur = world.starts
  local n = math.floor(#s / 2)
  local same = cur ~= nil and #cur == n
  if same then
    for i = 1, n do
      local e = cur[i]
      if e.mx ~= s[2 * i - 1] or e.my ~= s[2 * i] then same = false; break end
    end
  end
  if not same then
    local list = {}
    for i = 1, n do list[i] = { mx = s[2 * i - 1], my = s[2 * i] } end
    world.starts = list
  end
end
M._note_starts = note_starts   -- unit tests

function M.update(world, info, tick)
  world.tick = tick  -- store for staleness reporting
  note_starts(world, info)
  -- C.PLACE_ALLY_PENDING_AS_PILL: a placement scan killed part way (budget)
  -- can leave its pending pills in world.pills; take them out here.
  if world._ppv then require("place_pending").clear(world) end
  note_on_map(world, info)

  local obj_count = 0
  local t0 = clock_us()
  for _, obj in ipairs(info.objects) do
    obj_count = obj_count + 1
    if obj.type == OBJECT_REFBASE then
      local new_mx     = bit.rshift(obj.x, 8)
      local new_my     = bit.rshift(obj.y, 8)
      local new_health = obj.direction
      local new_owner  = owner_string(obj.info)
      local b = world.bases[obj.idnum]
      if b == nil then
        b = {
          mx          = new_mx,
          my          = new_my,
          health      = new_health,
          owner       = new_owner,
          last_seen   = tick,
          last_health = new_health,
        }
        world.bases[obj.idnum] = b
        world.base_at[mkey(new_mx, new_my)] = { id = obj.idnum, base = b }
      else
        -- Capture last_health BEFORE overwriting health — change detection
        -- downstream (siege, capture alerts) compares health vs last_health.
        b.last_health = b.health
        if b.mx ~= new_mx or b.my ~= new_my then
          world.base_at[mkey(b.mx, b.my)] = nil
          b.mx = new_mx
          b.my = new_my
          world.base_at[mkey(new_mx, new_my)] = { id = obj.idnum, base = b }
        end
        b.health    = new_health
        b.owner     = new_owner
        b.last_seen = tick
        -- Seen first-hand → engine truth wins: drop the ally-sourced flags so it
        -- stops reading as ally-only and our fresh observation gets re-shared.
        b._ally_only = nil
        b._kw_ally   = nil
      end
    elseif obj.type == OBJECT_PILLBOX then
      local new_mx     = bit.rshift(obj.x, 8)
      local new_my     = bit.rshift(obj.y, 8)
      local new_health = obj.direction
      local p = world.pills[obj.idnum]
      -- Seen on the map: a record we held without a square takes this one.
      if p == nil then p = pill_take_back(world, obj.idnum) end
      -- The object scan only carries alliance BITS. A visible pillbox object is
      -- always DEPLOYED (carried pills aren't map objects), so reclassify from
      -- the cached real owner_player with in_tank=false — an ally's deployed
      -- pill correctly resolves to shared "friendly".
      -- Hostility comes from the FRESH object bits: the engine computes them
      -- alliance-aware per viewer every tick (pillbox.c → NEUTRAL / FRIENDLY via
      -- isAllie / HOSTILE), so they're authoritative even when a pill-owner-change
      -- EVENT was missed and the cached owner_player went stale. (Carried pills
      -- never appear in the object scan — the inTank==FALSE gate — so the in_tank
      -- "allied" nuance that needs owner_player can't arise here.) This is what
      -- fixes a captured/ally pill lingering as "hostile" in pool 6 after a
      -- missed EVENT_PILL_UPDATE, even on a fresh sighting.
      local owner_str = owner_string(obj.info)
      -- Self-heal a stale cache: if the cached owner_player disagrees with the
      -- live bits on hostility, a pill-owner event was missed — drop it so the
      -- event path re-sources the real player number.
      if p and p.owner_player ~= nil then
        local cached = classify_owner(p.owner_player, info, false)
        if ((cached == "hostile" or cached == "neutral")) ~= ((owner_str == "hostile" or owner_str == "neutral")) then
          p.owner_player = nil
        end
      end
      if p == nil then
        p = {
          mx            = new_mx,
          my            = new_my,
          health        = new_health,
          owner         = owner_str,
          anger         = 0,
          anger_tick    = 0,
          last_hit_tick = 0,
          last_seen     = tick,
          info_tick     = tick,
          in_tank       = false,  -- a visible map object is always DEPLOYED
          under_attack  = false,
          attack_tick   = 0,
          attack_damage = 0,
        }
        world.pills[obj.idnum] = p
        stamp_hostile_plant_tell(world, new_mx, new_my, owner_str, tick)
      else
        -- Read old state BEFORE writing new — damage detection, anger bump,
        -- the index move and the placement stamp all need the previous tick's
        -- values.
        local old_health  = p.health
        local old_mx      = p.mx
        local old_my      = p.my
        local old_in_tank = p.in_tank

        -- Anger: each fresh damage hit adds C.PILL_ANGER_BUMP, capped at
        -- 1.0. Three hits saturate. Otherwise decays linearly from the
        -- last bump's tick. Resetting anger_tick on every bump keeps the
        -- decay consistent — the next decay step measures from "now",
        -- not from the first hit hours ago.
        -- REPAIR TELL.  A pill's armour going UP means a man is standing on
        -- it right now, and that is visible even when he is not: perception
        -- drops a tree-hidden LGM more than 3 tiles out.  capture_pill's LGM
        -- hunt (C.CAPTURE_LGM_HUNT_ARMOUR_TRIGGER) reads this stamp, and it
        -- has to live HERE rather than in the hunt itself, because the goal
        -- drops capture_pill on the very tick the corpse comes back to life
        -- -- so a watcher that only samples while the goal is capture_pill
        -- would never see the rise it exists to catch. Nothing else reads it,
        -- so a bot with the hunt off behaves exactly as before.
        if new_health > old_health then p._repair_tick = tick end
        -- C.DEFEND_DEAD_PILL: the tick we saw this pill go to 0 (a pill first
        -- known dead has none). Cleared when it is alive again.
        if new_health == 0 and old_health > 0 then
          p._died_tick = tick
        elseif new_health > 0 then
          p._died_tick = nil
        end
        if new_health < old_health and new_health > 0 then
          p.anger      = math.min(1.0, (p.anger or 0) + C.PILL_ANGER_BUMP)
          p.anger_tick = tick
          p.last_hit_tick = tick   -- only on REAL damage (never on decay)
          note_eng_hit(p, info, tick, old_health - new_health)
          -- Short hit history (last 8 hit ticks): defend_pill measures the
          -- live damage rate from it (hits inside DEFEND_ACTIVE_WINDOW).
          p.hit_log = p.hit_log or {}
          p.hit_log[#p.hit_log + 1] = tick
          if #p.hit_log > 8 then table.remove(p.hit_log, 1) end
        elseif p.anger > 0 and tick > p.anger_tick then
          local elapsed = tick - p.anger_tick
          p.anger = math.max(0, p.anger - elapsed / C.PILL_ANGER_DECAY)
          p.anger_tick = tick
        end

        -- Under-attack tracking for friendly AND allied pills (defend_pill
        -- lists the whole team's built pills, so allied rows need real
        -- damage info too). Suppressed within HEAT_SELF_STAMP_TICKS of our
        -- own heat shots (defend_pill_steer stamps _heat_shot_tick while
        -- firing) — deliberately tickling our own pill must not read as an
        -- enemy siege. last_hit_tick/anger still stamp above, which is what
        -- blocks immediate re-heat (taking_damage / already_hot gates).
        local _hs_win = C.HEAT_SELF_STAMP_TICKS or 150
        local _hs_self = p._heat_shot_tick and (tick - p._heat_shot_tick) < _hs_win
        local _hs_ally = p._ally_heat_tick and (tick - p._ally_heat_tick) < _hs_win
        if (owner_str == "friendly" or owner_str == "allied")
           and new_health < old_health and new_health > 0
           and (_hs_self or _hs_ally) then
          print2(string.format(
            "HEAT_SUPPRESS t=%d pill#%d@(%d,%d) dmg=%d under_attack stamp suppressed (self=%s ally=%s)",
            tick, obj.idnum, new_mx, new_my, old_health - new_health,
            tostring(_hs_self or false), tostring(_hs_ally or false)))
        end
        if (owner_str == "friendly" or owner_str == "allied")
           and new_health < old_health and new_health > 0
           and not _hs_self and not _hs_ally then
          local damage = old_health - new_health
          p.attack_damage = p.attack_damage + damage
          p.under_attack  = true
          p.attack_tick   = tick
          log.event("pill_under_attack", string.format("pill#%d@(%d,%d) dmg=%d hp=%d",
                    obj.idnum, new_mx, new_my, p.attack_damage, new_health))
        elseif p.under_attack and p.attack_tick > 0
               and (tick - p.attack_tick) > C.PILL_ATTACK_COOLDOWN then
          p.under_attack  = false
          p.attack_damage = 0
        end

        local _moved = (old_mx ~= new_mx or old_my ~= new_my)
        if _moved then
          p.mx = new_mx
          p.my = new_my
          stamp_hostile_plant_tell(world, new_mx, new_my, owner_str, tick)
        end
        -- Placement stamp (read by PILL_JUST_BUILT_TICKS consumers — the
        -- reposition vote's just_built gate and eval_reposition_pill's
        -- candidate filter). This is the tick the pill became a NEWLY placed
        -- deployed pill, and only two things here qualify:
        --   * it was CARRIED and is now on the map — an LGM just dropped it
        --   * it is alive on a tile it wasn't on before — built/rebuilt
        --     somewhere new (covers the case where we never saw the carry)
        -- A dead pill repaired back to life ON THE SAME TILE is deliberately
        -- NOT a placement: nothing was sited, it was just healed. Neither is a
        -- plain re-sighting of an unmoved pill (no transition, no move).
        -- Also deliberately not stamped when the record is first created
        -- (p == nil above): first contact with a pill is DISCOVERY, not
        -- construction — stamping there would freeze every pill on the map for
        -- the first minute of the game.
        if new_health > 0 and (old_in_tank or _moved) then
          p.placed_tick = tick
          p.placed_by   = p.owner_player   -- the carrier (nil = not known)
        end
        p.health    = new_health
        p.owner     = owner_str
        p.last_seen = tick
        p.info_tick = tick
        -- Clear any stale in_tank flag: a pill visible in the object scan is
        -- DEPLOYED on the map (carried pills aren't map objects — see the
        -- inTank==FALSE gate note above). in_tank is otherwise only set true
        -- (self/ally carry) and only cleared by EVENT_PILL_UPDATE; if that
        -- drop event is missed (e.g. it fires while we're dead and the brain
        -- isn't ticking), the flag would linger true forever even as the
        -- dropped pill reappears on the map — making the brain think it's
        -- still carried and skip it for capture/pickup. Seeing it deployed is
        -- authoritative.
        p.in_tank   = false
      end
      -- Seen first-hand → engine truth wins over anything an ally relayed: drop
      -- the ally-sourced flags so it's no longer ally-only and our observation is
      -- re-shared (collect_kw_changes only broadcasts when _kw_ally ~= now).
      -- Each is cleared only when set: in the game, storing nil into a field
      -- the pill table does not hold allocates (measured: these five stores
      -- were 4.5 KB per think).
      if p._ally_only ~= nil then p._ally_only = nil end
      if p._kw_ally ~= nil then p._kw_ally = nil end
      if p._synth_carry ~= nil then p._synth_carry = nil end   -- seen deployed first-hand → no longer a relayed carry
      if p.carrier ~= nil then p.carrier = nil end   -- ...nor in any ally's tank — seeing it on the ground is proof it dropped (e.g. its carrier died). Without this a dead-carrier pill stays "in_tank" in filter_capture_pill and never becomes a ground take.
      -- One reindex covers new / move / redeploy-after-capture: a visible pillbox
      -- is always deployed here, so it lands at its current tile and any stale
      -- (e.g. just-uncarried) entry elsewhere is pulled.
      pill_reindex(world, obj.idnum, p)
      -- Listed by the engine this think; see forget_pills_missing_from_view.
      p._obj_tick = tick
      if p._view_miss_tick ~= nil then p._view_miss_tick = nil end
    end
  end
  forget_pills_missing_from_view(world, info, tick)

  -- Fold the engine's per-tick nearby-base STOCK into the RIGHT base record.
  -- info.base is the single closest neutral/allied base within BASE_STATUS_RANGE,
  -- and it tells us its id + live armour/shells/mines. Store it as the observed
  -- stock (obs_*) so the refuel eval scores it on fresh first-hand data instead of
  -- stale memory. (The object scan carries base HEALTH but not refuel stock.)
  -- info.base.armour is raw armour / 5; obs_armour holds RAW armour (see
  -- util.lua base_armour_steps), so it is converted back here.
  if info.base and info.base.idnum then
    local b = world.bases[info.base.idnum]
    if b then
      b.obs_armour = U.base_armour_raw_from_info(info.base.armour, b.obs_armour)
      b.obs_shells = info.base.shells
      b.obs_mines  = info.base.mines
      b.obs_tick   = tick
      b.last_seen  = tick
      b._ally_only = nil   -- first-hand engine data → engine truth wins over KW
      b._kw_ally   = nil
    end
  end
  -- Last, so nothing above can bring a removed item's record back.
  purge_removed(world)
  if C.PT2_START_BUILDER_SAFE or C.WSIM_CAPTURE_SIGHT_RELOAD then M.track_tank_sight(world, info, tick) end
  local t1 = clock_us()

  metrics.set("us_world_update_objects", t1 - t0)
  metrics.set("world_update_obj_count", obj_count)
  -- Index is maintained incrementally now; kept for report continuity.
  metrics.set("us_world_update_reindex", 0)
end

-- ---------------------------------------------------------------------------
-- What a human player hears of a sound: the server's soundPanAndDist
-- (src/server/sim/server_sim_snapshot.c, input_packet.h "Sound event
-- payloads"). From listener square (lx, ly) to sound square (mx, my): pan =
-- the east-west offset clamped to +-8 and cut towards zero to a multiple of
-- 2; band = the top of the 5-wide band of the larger axis distance (5, 10 ..
-- 35, 39). nil when the sound is out of hearing range (40 squares on an axis).
-- ---------------------------------------------------------------------------
function M.sound_pan_dist(lx, ly, mx, my)
  local dx, dy = mx - lx, my - ly
  local ax, ay = math.abs(dx), math.abs(dy)
  if ax >= 40 or ay >= 40 then return nil end
  local c = dx
  if c > 8 then c = 8 elseif c < -8 then c = -8 end
  local q = c / 2
  if q >= 0 then q = math.floor(q) else q = math.ceil(q) end
  local d = ax > ay and ax or ay
  local band = 5
  if d > 5 then
    band = (math.floor((d - 1) / 5) + 1) * 5
    if band > 39 then band = 39 end
  end
  return q * 2, band
end

-- The lobby's positional sound option (info.gameinfo.positional_sound, from
-- the client's CTRL_LOBBY_SETTINGS; braincore.c). Off, or not given: a human
-- hears only near or far, centred (soundPickOffer).
function M.positional_sound(info)
  local g = info.gameinfo
  return g ~= nil and g.positional_sound == true
end

-- What a human at our tank's square hears of a sound on square (mx, my):
-- the pan and band of M.sound_pan_dist, or with positional sound off pan 0
-- and band 15 (near) or 39 (far), as soundPickOffer sends them. nil when we
-- have no tank place (a human with no tank hears nothing) or the square is
-- out of hearing range. The heard sound itself comes as a pan and band
-- (M.heard_pan_dist); this gives the same numbers for each candidate pill
-- or wall, so the two can be compared.
function M.heard_square(info, mx, my)
  if info.dead or not (info.tankx and info.tanky) then return nil end
  if not (mx and my) then return nil end
  local pan, band = M.sound_pan_dist(bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8), mx, my)
  if pan and not M.positional_sound(info) then
    return 0, (band <= 15) and 15 or 39
  end
  return pan, band
end

-- The pan and band of a sound event d, as every player gets them: d[2] is
-- the pan, a signed byte (128 and above is negative), d[3] the band top
-- (input_packet.h, "Sound event payloads"). The server measures them from
-- our tank's square and applies the lobby's positional sound
-- (soundPickOffer), for an in-server bot, a Bot Host bot and a human
-- alike; no brain is sent the square. nil when we have no tank place (the
-- candidates cannot be measured; the server sends a tankless player no
-- sound) or the bytes are missing.
function M.heard_pan_dist(info, d)
  if info.dead or not (info.tankx and info.tanky) then return nil end
  local pan, band = d[2], d[3]
  if not (pan and band) then return nil end
  if pan >= 128 then pan = pan - 256 end
  return pan, band
end

-- ---------------------------------------------------------------------------
-- M.process_events(world, info, state)
-- Process game events received from the C brain interface.
-- Events provide instant updates before the normal object-scan in M.update().
-- ---------------------------------------------------------------------------
function M.process_events(world, info, state)
  note_on_map(world, info)
  local events = info.events
  if not events or #events == 0 then return end
  local tick = state.tick

  for _, ev in ipairs(events) do
    local d = ev.data
    if ev.type == EVENT_PILL_CAPTURED and d then
      -- data: [newOwner, prevOwner]
      -- We don't know which pill index this is from the event alone,
      -- but EVENT_PILL_UPDATE follows with full state; this is informational.

    elseif ev.type == EVENT_BASE_CAPTURED and d then
      -- Informational; EVENT_BASE_UPDATE follows with full state.

    elseif ev.type == EVENT_PILL_UPDATE and d then
      -- data: [pillIndex, x, y, owner, pillFlags, armour] — six fields (see
      -- input_packet.h). d[5] is the flags byte (pillbox.h): inTank is bit
      -- 0x10, and bit 0x20 says the square in d[2]/d[3] is where the pill is
      -- now rather than the last one we were given. Bit 0x40 says the pill is
      -- on the map and has left that square, with where it went withheld.
      -- d[6] is the armour, in a byte of its own.
      local idx = d[1]
      -- A pill that is off the map gets no record here; M.update drops any
      -- record it still has.
      if idx and not id_on_map(world._pills_on_map, idx) then idx = nil end
      -- A pill that has left the square sent with it gets no record either:
      -- the square is the only one this event carries, and taking it as a
      -- sighting would put the pill back where it no longer is. A record on
      -- that square, or one that still has the pill carried, is dropped (see
      -- forget_pill). A record on any other square is one an ally reported
      -- after the pill moved; the event says nothing about that square, so the
      -- record is left as it is.
      if idx and bit.band(d[5] or 0, 0x40) ~= 0 then
        local held = world.pills[idx]
        if held == nil or held.in_tank
           or (held.mx == d[2] and held.my == d[3]) then
          forget_pill(world, idx, tick, d[2], d[3],
                      "reported as having left its square")
        end
        idx = nil
      end
      if idx then
        local flags      = d[5] or 0
        local new_health = d[6] or 0
        local owner_val  = d[4] or 0xFF
        local in_tank    = (bit.band(flags, 0x10)) ~= 0
        -- Alliance-aware: the event carries the real owner player number AND
        -- the in_tank flag, so an ally's deployed pill becomes shared "friendly"
        -- while an ally's carried pill becomes "allied". owner_player is cached
        -- below so the bits-only object scan can stay consistent.
        local owner_str = classify_owner(owner_val, info, in_tank)

        -- Bit 0x20 clear: the server did not tell us where the pill is, and
        -- d[2]/d[3] is only the last square it gave us (see pill_mark_unknown).
        -- The server clears it for EVERY update of a pill we cannot see, also
        -- one that has not moved, so a clear bit alone does not mean the pill
        -- moved.  A pill in a tank holds no square, so its update is taken as
        -- before.  This is the same rule the game client uses
        -- (pillsUpdatePosState in pillbox.c).
        local take_square = in_tank or (bit.band(flags, 0x20)) ~= 0

        local p = world.pills[idx]
        if p == nil and take_square then p = pill_take_back(world, idx) end
        if not take_square and (p == nil or p.in_tank) then
          -- No square, and none we can keep: either a pill we have no record
          -- of, or one we held as carried that is now out of the tank (put
          -- down out of view).  Keep owner and armour, which are public, and
          -- hold the record without a square.  A new record gets tick 0, so
          -- any ally sighting can give it a square.
          local u = p or (world.pills_unk and world.pills_unk[idx])
          if u == nil then
            u = { mx = d[2] or 0, my = d[3] or 0, anger = 0, anger_tick = 0,
                  last_hit_tick = 0, last_seen = tick, under_attack = false,
                  attack_tick = 0, attack_damage = 0 }
            pill_mark_unknown(world, idx, u, 0)
          elseif u == p then
            pill_mark_unknown(world, idx, u, tick)
          end
          u.health       = new_health
          u.owner        = owner_str
          u.owner_player = owner_val
          u.info_tick    = tick
          print2(string.format("PILL_POS_UNKNOWN t=%d pill#%d owner=%s hp=%d since=%d (sent square %d,%d is not current)",
                 tick, idx, owner_str, new_health, u.pos_unknown_tick or -1, d[2] or -1, d[3] or -1))
        elseif p == nil then
          p = {
            mx            = d[2] or 0,
            my            = d[3] or 0,
            health        = new_health,
            owner         = owner_str,
            owner_player  = owner_val,   -- real player number (event-sourced); lets the object scan stay alliance-aware
            anger         = 0,
            anger_tick    = 0,
            last_hit_tick = 0,
            last_seen     = tick,
            info_tick     = tick,
            in_tank       = in_tank,
            under_attack  = false,
            attack_tick   = 0,
            attack_damage = 0,
          }
          world.pills[idx] = p
          if not in_tank then
            stamp_hostile_plant_tell(world, p.mx, p.my, owner_str, tick)
          end
        else
          -- Read old state BEFORE writing new — index move, damage detection
          -- and the placement stamp all need the previous tick's values.
          local old_health  = p.health
          local old_mx      = p.mx
          local old_my      = p.my
          local old_in_tank = p.in_tank
          -- Without 0x20 the sent square is not news: keep the one we hold
          -- (it can be newer, from an ally's record).
          local new_mx      = take_square and d[2] or old_mx
          local new_my      = take_square and d[3] or old_my

          -- REPAIR TELL -- see the note on the other update path above.
          if new_health > old_health then p._repair_tick = tick end
          -- C.DEFEND_DEAD_PILL: the tick we saw this pill go to 0 (a pill first
          -- known dead has none). Cleared when it is alive again.
          if new_health == 0 and old_health > 0 then
            p._died_tick = tick
          elseif new_health > 0 then
            p._died_tick = nil
          end
          if new_health < old_health and new_health > 0 then
            p.anger      = math.min(1.0, (p.anger or 0) + C.PILL_ANGER_BUMP)
            p.anger_tick = tick
            p.last_hit_tick = tick   -- only on REAL damage (never on decay)
            note_eng_hit(p, info, tick, old_health - new_health)
            p.hit_log = p.hit_log or {}
            p.hit_log[#p.hit_log + 1] = tick
            if #p.hit_log > 8 then table.remove(p.hit_log, 1) end
          end

          local _hs_win = C.HEAT_SELF_STAMP_TICKS or 150
          local _hs_self = p._heat_shot_tick and (tick - p._heat_shot_tick) < _hs_win
          local _hs_ally = p._ally_heat_tick and (tick - p._ally_heat_tick) < _hs_win
          if (owner_str == "friendly" or owner_str == "allied")
             and new_health < old_health and new_health > 0
             and (_hs_self or _hs_ally) then
            print2(string.format(
              "HEAT_SUPPRESS t=%d pill#%d@(%d,%d) dmg=%d under_attack stamp suppressed (self=%s ally=%s)",
              tick, idx, new_mx, new_my, old_health - new_health,
              tostring(_hs_self or false), tostring(_hs_ally or false)))
          end
          if (owner_str == "friendly" or owner_str == "allied")
             and new_health < old_health and new_health > 0
             and not _hs_self and not _hs_ally then
            local damage = old_health - new_health
            p.attack_damage = p.attack_damage + damage
            p.under_attack  = true
            p.attack_tick   = tick
            log.event("pill_under_attack", string.format("pill#%d@(%d,%d) dmg=%d hp=%d",
                      idx, new_mx, new_my, p.attack_damage, new_health))
          elseif p.under_attack and p.attack_tick > 0
                 and (tick - p.attack_tick) > C.PILL_ATTACK_COOLDOWN then
            p.under_attack  = false
            p.attack_damage = 0
          end

          local _moved = (old_mx ~= new_mx or old_my ~= new_my)
          if _moved then
            p.mx = new_mx
            p.my = new_my
            if not in_tank then
              stamp_hostile_plant_tell(world, new_mx, new_my, owner_str, tick)
            end
          end
          -- Placement stamp — same rule as the object-scan path above (see the
          -- long note there), but this is the AUTHORITATIVE one: an LGM drop
          -- fires EVENT_PILL_UPDATE with in_tank flipping true -> false, which
          -- is exactly "a pill was just built here". Must be DEPLOYED and alive
          -- now, and either freshly un-carried or standing on a new tile.
          if not in_tank and new_health > 0 and (old_in_tank or _moved) then
            p.placed_tick = tick
            p.placed_by   = owner_val
          end
          p.health       = new_health
          p.owner        = owner_str
          p.owner_player = owner_val
          -- Owner and armour are public: every update gives them, seen or
          -- not, so they have their own tick (read by sync_ally_world).
          p.info_tick    = tick
          -- last_seen is the tick we last knew the square, so an update
          -- without one does not move it.
          if take_square then p.last_seen = tick end
          p.in_tank      = in_tank
        end
        -- First-hand engine event → drop ally-sourced flags (engine truth wins).
        -- Only when it gave us the square: otherwise the square we hold is
        -- still the ally's.
        local _ep = world.pills[idx]
        if _ep and take_square then _ep._ally_only = nil; _ep._kw_ally = nil; _ep._synth_carry = nil end
        -- Reindex to match the event's deployed/carried state (a capture sets
        -- in_tank → pulls it off the tile; a redeploy adds it back).  A record
        -- held without a square is not in world.pills, so this only pulls
        -- any old entry.
        pill_reindex(world, idx, _ep)
      end

    elseif ev.type == EVENT_BASE_UPDATE and d then
      -- data: [baseIndex, owner] (input_packet.h; gameEventDataSize is 2).
      -- The stock left this event for EVENT_BASE_STOCK, so d[3], d[4] and
      -- d[5] are nil here, and this handler must not write obs_armour,
      -- obs_shells, obs_mines or obs_tick. It wrote 0 / nil / nil with a
      -- fresh obs_tick, which made a base read as "empty" for the refuel
      -- rules and as zero shells from capturable for attack_base.
      local idx = d[1]
      if idx and not id_on_map(world._bases_on_map, idx) then idx = nil end
      if idx then
        local owner_val = d[2] or 0xFF
        local new_health = d[3] or 0
        -- Alliance aware (2026-11-01 fix): an ally's base is "friendly", the
        -- same answer the object scan gives (owner_string reads the alliance
        -- bits). The old test (owner == me or "hostile") made an ally's base
        -- "hostile" from this event until the next object scan saw it.
        local owner_str = classify_owner(owner_val, info, false)

        -- Exactly what the engine sent us about this base's stock this tick.
        print2(string.format("ENGINE_BASE_UPDATE t=%d base#%s owner=%s(pn%s) armour=%s shells=%s mines=%s",
               tick, tostring(idx), owner_str, tostring(owner_val),
               tostring(d[3]), tostring(d[4]), tostring(d[5])))

        local b = world.bases[idx]
        if b == nil then
          -- EVENT_BASE_UPDATE doesn't carry position; seed at (0,0) and let
          -- the next M.update object-scan move the base_at entry to the
          -- correct key.
          b = {
            mx          = 0,
            my          = 0,
            health      = new_health,
            owner       = owner_str,
            owner_player = owner_val,   -- real player number; lets the LGM-block stamp do an alliance check
            last_seen   = tick,
            last_health = new_health,
          }
          world.bases[idx] = b
          world.base_at[mkey(0, 0)] = { id = idx, base = b }
        else
          -- Capture last_health BEFORE overwriting health — change detection
          -- downstream relies on this ordering.
          b.last_health = b.health
          b.health      = new_health
          b.owner       = owner_str
          b.owner_player = owner_val
          b.last_seen   = tick
          b._ally_only  = nil   -- first-hand engine event → engine truth wins
          b._kw_ally    = nil
        end
      end

    elseif ev.type == EVENT_BASE_STOCK and d then
      -- Dedicated best-effort base-stock event (engine: [baseIndex, armour,
      -- shells, mines], culled to our CLOSEST base). Fold it into that base's
      -- observed stock (same data info.base carries; this is the event form).
      -- d[2] is RAW base armour (server_sim_tick.c / server_sim_snapshot.c
      -- copy item.armour as it is), the unit obs_armour holds.
      print2(string.format("ENGINE_BASE_STOCK t=%d base#%s armour=%s shells=%s mines=%s",
             tick, tostring(d[1]), tostring(d[2]), tostring(d[3]), tostring(d[4])))
      local idx = d[1]
      if idx then
        local b = world.bases[idx]
        if b then
          b.obs_armour = d[2]
          b.obs_shells = d[3]
          b.obs_mines  = d[4]
          b.obs_tick   = tick
          b.last_seen  = tick
          b._ally_only = nil
          b._kw_ally   = nil
        end
      end

    elseif ev.type == EVENT_TANK_KILLED and d then
      -- data: [killer, killed, deathCause, carriedPills] (input_packet.h;
      -- serverSimCbTankKill writes data[0] = killer, data[1] = killed, so in
      -- Lua d[1] is the killer and d[2] is the tank that died). A pillbox
      -- kill names NEUTRAL (255) as the killer; a drowning or a tank's own
      -- mine names the dead tank as its own killer.
      -- Stamp the tick against the DEAD tank, so coordination logic (e.g.
      -- capture_pill ally-priority in goals.lua sync) can end windows early
      -- that depend on a now-dead ally finishing what it started.
      local pn = d[2]
      if pn ~= nil then
        state.tank_dead_at = state.tank_dead_at or {}
        state.tank_dead_at[pn] = tick or 0
        -- Review round 4 (finding 12): the dead tank's blitz blocker
        -- broadcast ("/info bbk") is gone with its take.
        local BBK = package.loaded["blitz_blocker"]
        if type(BBK) == "table" and BBK.rx_clear then BBK.rx_clear(pn) end
        if BRAIN_DEBUG_MODE then print2(string.format("TANK_KILLED_EVENT t=%d killed_pn=%d killer=%s", tick or 0, pn, tostring(d[1]))) end
      end

    elseif EVENT_MINE_VISIBLE and ev.type == EVENT_MINE_VISIBLE and d then
      -- data: [mx, my, layer]. Kept so that kill_mine leaves our mines alone.
      require("demine").note_mine_laid(state, d[1], d[2], d[3])

    elseif ev.type == EVENT_PLAYER_LEAVE and d then
      -- data: [playerNum]
      -- Player left; downstream systems will notice missing objects.
      -- Review round 4 (finding 12): drop its blitz blocker broadcast.
      local BBK = package.loaded["blitz_blocker"]
      if type(BBK) == "table" and BBK.rx_clear and d[1] ~= nil then BBK.rx_clear(d[1]) end

    elseif ev.type == (EVENT_SOUND_SHOOT or 16) and d and d[4] == 255 then
      -- data: [soundId, pan, band, firingPlayer]. A shot with firing player
      -- 255 is a pill's. The tick its reload starts from
      -- (quick_repair.pill_next_fire). run_c15 beside_n t=785: the take
      -- target's last shell hit a pill at once, so none was in the air,
      -- and the shot heard at 782 was the only trace of its reload phase.
      -- The bot uses only what a human player hears: the pan and the
      -- distance band of the sound from its own tank, or only near or far
      -- with the lobby's positional sound off (M.heard_pan_dist, the same
      -- numbers the server sends a human). The pill is known only when
      -- exactly one live pill the bot knows gives that pan and band; with
      -- two or more it cannot tell them apart. A live pill whose square
      -- the bot does not know (world.pills_unk: put down out of view) can
      -- be anywhere, so it could be the one that fired: then no pill is
      -- marked (the unknown-phase rule of quick_repair.pill_next_fire).
      local pan, band = M.heard_pan_dist(info, d)
      local unk = false
      if pan and world.pills_unk then
        for _, pu in pairs(world.pills_unk) do
          if (pu.health or 0) > 0 then unk = true; break end
        end
      end
      if pan and not unk then
        local hit, n = nil, 0
        for _, pm in pairs(world.pills) do
          if (pm.health or 0) > 0 and not pm.in_tank and pm.mx and pm.my then
            local ppan, pband = M.heard_square(info, pm.mx, pm.my)
            if ppan == pan and pband == band then
              n = n + 1
              hit = pm
            end
          end
        end
        if n == 1 then
          hit._heard_fire = tick
          print2(string.format("HEARD_PILL_FIRE t=%d pill=(%d,%d) pan=%d band=%d",
                 tick or -1, hit.mx, hit.my, pan, band))
        end
      end

    elseif ev.type == EVENT_LGM_LOST and d then
      -- data: [victim_pn, killer_pn] — a player's builder was killed.
      -- Stamp the death + respawn ETA on the lgm_registry so
      -- attack_pill cost shaping, ally coordination, etc. can react.
      local _lgmreg = package.loaded["lgm_registry"]
      if _lgmreg then
        _lgmreg.note_death(d[1] or 0, d[2] or 0, tick or 0)
      end

    elseif EVENT_LGM_LANDED and ev.type == EVENT_LGM_LANDED and d then
      -- data: [player_pn, mx, my] — a teammate's builder is back.
      local _lgmreg = package.loaded["lgm_registry"]
      if _lgmreg then _lgmreg.note_back(d[1] or 0, tick or 0) end
    end
  end
end

-- Reset spatial index (call from Brain.open after clearing bases/pills)
function M.reset(world)
  world.pill_at = {}
  world.base_at = {}
  world._pill_ikey = {}
  world.pills_unk = {}
  world._pill_left = nil
end

-- Lookup: return the pill entry at (mx, my) with health > 0, or nil.
-- When multiple pills share a tile (rare), returns the first live one.
function M.pill_at(world, mx, my)
  local entries = world.pill_at[mkey(mx, my)]
  if not entries then return nil end
  for _, e in ipairs(entries) do
    if e.pill.health > 0 then return e.pill end
  end
  return nil
end

-- The engine's utilIsTankInTrees for our tank at world (wx, wy): its own
-- square and the square beside it on each axis (the side of the square
-- centre it is on) are forest with no pill or base on them.
local function tree_square(world, x, y)
  return U.ttype(x, y) == C.T_FOREST
     and not M.pill_at(world, x, y) and not M.base_at(world, x, y)
end
local function tank_in_trees(world, wx, wy)
  local mx, my = bit.rshift(wx, 8), bit.rshift(wy, 8)
  local nx = (wx % 256) >= 128 and mx + 1 or mx - 1
  local ny = (wy % 256) >= 128 and my + 1 or my - 1
  return tree_square(world, mx, my) and tree_square(world, nx, my)
     and tree_square(world, mx, ny)
end

-- PT2_START_BUILDER_SAFE (run_c6): the tick each pill first saw our tank
-- in the sight run going on now (p._tank_seen_since; nil when it does not
-- see us). The engine (pillbox.c) sets justSeen and reload = 0 on that
-- tick and fires one reload later, so this tick stands in for a last fire
-- when no shell of the pill has been seen since. It sees us while we are
-- alive, within pill_range of its centre (utilIsItemInRange) and not hidden
-- in trees beyond tree_hide_distance on either axis. Other tanks the pill
-- may see are not counted.
function M.track_tank_sight(world, info, tick)
  local r = info.rules
  local R = r and type(r.pill_range) == "number" and r.pill_range or 2048
  local H = r and type(r.tree_hide_distance) == "number" and r.tree_hide_distance or 768
  local tx, ty = info.tankx, info.tanky
  local ok = tx and ty and not info.dead
  local trees = ok and tank_in_trees(world, tx, ty)
  for _, p in pairs(world.pills) do
    local sees = false
    if ok and not p.in_tank and (p.health or 0) > 0 then
      local dx = math.abs(tx - (p.mx * 256 + 128))
      local dy = math.abs(ty - (p.my * 256 + 128))
      sees = dx * dx + dy * dy <= R * R and not (trees and (dx >= H or dy >= H))
    end
    if not sees then
      p._tank_seen_since = nil
    elseif not p._tank_seen_since then
      p._tank_seen_since = tick
    end
  end
end

-- Lookup: return the base entry at (mx, my), or nil.
function M.base_at(world, mx, my)
  local entry = world.base_at[mkey(mx, my)]
  return entry and entry.base or nil
end

-- True if the tank is currently parked on a friendly or neutral base tile.
-- Note: info.base in BrainInfo is set whenever a base is within ~7 tiles
-- (BASE_STATUS_RANGE), so it cannot be used for "actually on the base".
function M.tank_on_friendly_base(world, info)
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  local b = M.base_at(world, tmx, tmy)
  if not b then return false end
  return b.owner == "friendly" or b.owner == "neutral"
end

function M.print_report(world)
  local base_ids = {}
  for id in pairs(world.bases) do base_ids[#base_ids + 1] = id end
  table.sort(base_ids)
  print(string.format(TAG .. " === Bases (%d) ===", #base_ids))
  for _, id in ipairs(base_ids) do
    local b = world.bases[id]
    local age = b.last_seen and (world.tick and (world.tick - b.last_seen) or 0) or -1
    print(string.format(TAG .. "   Base #%d  (%d, %d)  hp=%d  %s  seen=%dt ago",
          id, b.mx, b.my, b.health or 0, b.owner, age))
  end

  local pill_ids = {}
  for id in pairs(world.pills) do pill_ids[#pill_ids + 1] = id end
  table.sort(pill_ids)
  print(string.format(TAG .. " === Pillboxes (%d) ===", #pill_ids))
  for _, id in ipairs(pill_ids) do
    local p = world.pills[id]
    local age = p.last_seen and (world.tick and (world.tick - p.last_seen) or 0) or -1
    print(string.format(TAG .. "   Pill #%d  (%d, %d)  health=%d  %s  seen=%dt ago",
          id, p.mx, p.my, p.health, p.owner, age))
  end
end

-- =========================================================================
-- Known-world sharing (comms verb /info kw)
--
-- Allies relay FIRST-HAND base/pill allegiance + location changes to each
-- other, so out-of-view objects stay current team-wide. Essential in
-- no-advantage games where every bot is view-rect limited (and a useful
-- fallback otherwise). Newest observed-tick wins on the receiver; only
-- first-hand changes are broadcast (received data is NEVER relayed) so there
-- are no echo loops. Wire class chars: f=friendly h=hostile n=neutral.
--
-- Shared: deployed bases, deployed pills, and ENEMY-carried pills. Friendly/
-- allied carried pills are observer-relative ("friendly" to the carrier,
-- "allied" to everyone else), so they keep riding the separate
-- sync_ally_carried path instead.
-- =========================================================================

local KW_CLS_CHAR   = { friendly = "f", hostile = "h", neutral = "n" }
local KW_CHAR_OWNER = { f = "friendly", h = "hostile", n = "neutral" }

-- Shareable class signature for an object, or nil to skip. Pills append an
-- in_tank flag; only enemy-carried pills (hostile + in_tank) are shared.
local function kw_sig(obj, is_pill)
  local c = KW_CLS_CHAR[obj.owner]
  if not c then return nil end                       -- "allied"/unknown: skip
  if is_pill then
    if obj.in_tank then
      if obj.owner ~= "hostile" then return nil end  -- only enemy-carried
      return c .. "1"
    end
    return c .. "0"
  end
  return c
end

-- Diff this tick's first-hand sightings against the last-broadcast snapshot;
-- queue changed objects into world._kw_dirty for the comms layer to drain.
-- First-hand = last_seen==now AND not adopted-from-ally this tick (_kw_ally).
function M.collect_kw_changes(world, now)
  world._kw_shared = world._kw_shared or {}
  world._kw_dirty  = world._kw_dirty  or {}
  local shared, dirty = world._kw_shared, world._kw_dirty
  for id, b in pairs(world.bases) do
    if b.last_seen == now and b._kw_ally ~= now and not b._ally_only then
      local sig, key = kw_sig(b, false), "b" .. id
      if sig and shared[key] ~= sig then
        local old = shared[key]
        shared[key] = sig
        dirty[key]  = { kind = "b", id = id, mx = b.mx, my = b.my, cls = sig, hp = b.health or 0, tick = now }
        print2(string.format("KW_CHANGE t=%d b%d %s->%s @(%d,%d) queued (first-hand)", now, id, tostring(old), sig, b.mx, b.my))
      end
    end
  end
  for id, p in pairs(world.pills) do
    -- Only share FIRST-HAND sightings: never relay a pill we know only second-
    -- hand — a synth carry (_synth_carry, fabricated from an ally's carry= advert)
    -- or a KW-adopted entry (_ally_only). Relaying a synth carry as a fresh "n0"
    -- neutral is exactly what made an ally un-carry its own held pill.
    if p.last_seen == now and p._kw_ally ~= now
       and not p._synth_carry and not p._ally_only and not p.pos_unknown then
      -- ci = shared class+intank ("h0"/"n0"/"h1"…) or nil to skip. Dead pills
      -- (health<=0) share as neutral so allies holding a stale hostile/friendly
      -- view stop stamping them.
      local ci = ((p.health or 0) <= 0) and "n0" or kw_sig(p, true)
      if ci then
        -- Change-detect signature: DEPLOYED pills (intank 0) are POSITION-
        -- sensitive, so a relocation (picked up + redeployed elsewhere) re-
        -- broadcasts its new tile — otherwise allies stamp influence at the
        -- old spot forever. In-tank pills (intank 1) stay position-INsensitive:
        -- they don't stamp influence and we won't spam every tile they cross.
        local sig = (ci:sub(2, 2) == "0") and (ci .. "@" .. p.mx .. "," .. p.my) or ci
        local key = "p" .. id
        if shared[key] ~= sig then
          local old = shared[key]
          shared[key] = sig
          dirty[key]  = { kind = "p", id = id, mx = p.mx, my = p.my,
                          cls = ci:sub(1, 1), intank = ci:sub(2, 2),
                          hp = math.max(0, p.health or 0), tick = now }
          print2(string.format("KW_CHANGE t=%d p%d %s->%s @(%d,%d) queued (first-hand)", now, id, tostring(old), sig, p.mx, p.my))
        end
      end
    end
  end
end

-- Re-queue EVERYTHING we currently know first-hand for (re)broadcast — the
-- response to an ally's /info kwq resync query. Drains over idle ticks. Uses
-- each object's own last_seen tick so newest-wins stays correct on receivers.
function M.kw_queue_all(world)
  world._kw_shared = world._kw_shared or {}
  world._kw_dirty  = world._kw_dirty  or {}
  for id, b in pairs(world.bases) do
    local sig = kw_sig(b, false)
    if sig and b.last_seen and not b._ally_only then   -- resync only our FIRST-HAND knowledge
      world._kw_shared["b" .. id] = sig
      world._kw_dirty["b" .. id]  = { kind = "b", id = id, mx = b.mx, my = b.my, cls = sig, hp = b.health or 0, tick = b.last_seen }
    end
  end
  for id, p in pairs(world.pills) do
    -- Dead pills share as neutral too (see collect_kw_changes), so a resync
    -- corrects a respawned ally's stale hostile view of a since-killed pill.
    local ci = ((p.health or 0) <= 0) and "n0" or kw_sig(p, true)
    if ci and p.last_seen and not p._synth_carry and not p._ally_only
       and not p.pos_unknown then   -- first-hand only, and only with a square
      -- Mirror collect_kw_changes' position-aware detect sig for deployed pills.
      local sig = (ci:sub(2, 2) == "0") and (ci .. "@" .. p.mx .. "," .. p.my) or ci
      world._kw_shared["p" .. id] = sig
      world._kw_dirty["p" .. id]  = { kind = "p", id = id, mx = p.mx, my = p.my,
                                      cls = ci:sub(1, 1), intank = ci:sub(2, 2),
                                      hp = math.max(0, p.health or 0), tick = p.last_seen }
    end
  end
end

-- base: b<id>:<mx>:<my>:<cls>:<hp>:<tick>
-- pill: p<id>:<mx>:<my>:<cls>:<intank>:<hp>:<tick>
local function kw_rec_token(r)
  if r.kind == "b" then
    return string.format("b%d:%d:%d:%s:%d:%d", r.id, r.mx, r.my, r.cls, r.hp or 0, r.tick)
  end
  return string.format("p%d:%d:%d:%s:%s:%d:%d", r.id, r.mx, r.my, r.cls, r.intank, r.hp or 0, r.tick)
end

-- Drain world._kw_dirty into ONE "/info kw ..." message under the wire cap
-- (PACKET_MAX_CHAT_MESSAGE = 128). Removes the entries it packs. Returns the
-- message string, or nil when there's nothing to send.
function M.build_kw_message(world)
  local dirty = world._kw_dirty
  if not dirty then return nil end
  local PREFIX, BUDGET = "/info kw ", 120
  local toks, len, drained = {}, #PREFIX, {}
  -- Walk the dirty set in sorted key order, not pairs() order. pairs() order is
  -- a per-process thing (LuaJIT hashes strings with a process seed and tables by
  -- memory address), and this walk stops early on the byte budget -- so the raw
  -- order decided WHICH knowledge shipped this tick. Two same-seed games queued
  -- the same entries and shipped different subsets, allies learned different
  -- things, and the games forked. Sorting first makes replays exact; the dirty
  -- set is at most dozens of entries, so it costs microseconds.
  local keys = {}
  for key in pairs(dirty) do keys[#keys + 1] = key end
  table.sort(keys)
  for _, key in ipairs(keys) do
    local r   = dirty[key]
    local tok = kw_rec_token(r)
    local add = #tok + (#toks > 0 and 1 or 0)   -- +1 for the joining comma
    if len + add > BUDGET then break end
    toks[#toks + 1]    = tok
    drained[#drained + 1] = key
    len = len + add
  end
  if #toks == 0 then return nil end
  for _, key in ipairs(drained) do dirty[key] = nil end
  return PREFIX .. table.concat(toks, ",")
end

-- Merge ally-shared known-world records into world.bases/world.pills.
-- Newest observed-tick wins; never overrides a first-hand update made THIS
-- tick (its last_seen==now already beats any tick<=now). Adopted objects are
-- marked _kw_ally=now so collect_kw_changes won't relay them. Never-seen
-- objects get a minimal entry (health defaulted — influence needs only
-- owner+location; targeting evaluators re-confirm health on first real sight).
-- True when an ally's pill record is older than the last engine update that
-- gave us this pill's owner and armour (p.info_tick).  Those two are public:
-- the engine sends them also for a pill we cannot see, and such an update
-- does not move last_seen, because it has no square.  So a record can be newer
-- than last_seen and still older than our owner and armour.  It may then give
-- the square, but not the owner or the armour.
local function kw_info_older(r, p)
  return p.info_tick ~= nil and r.tick < p.info_tick
end

function M.sync_ally_world(world, recs, now, my_pn)
  for _, r in ipairs(recs) do
    local owner = r.cls and KW_CHAR_OWNER[r.cls]
    local from  = r.from or "?"
    -- An ally's record can name an item that has since been removed from
    -- the map; never bring its record back.
    if owner and r.id and r.kind == "b" and not id_on_map(world._bases_on_map, r.id) then
      owner = nil
    elseif owner and r.id and r.kind == "p" and not id_on_map(world._pills_on_map, r.id) then
      owner = nil
    end
    if owner and r.id and r.tick and r.mx and r.my then
      if r.kind == "b" then
        local b = world.bases[r.id]
        if b == nil then
          b = { mx = r.mx, my = r.my, health = r.hp or ((owner == "neutral") and 0 or 1),
                owner = owner, last_seen = r.tick, last_health = 0,
                _kw_ally = now, _ally_only = true }
          world.bases[r.id] = b
          world.base_at[mkey(r.mx, r.my)] = { id = r.id, base = b }
          print2(string.format("KW_MERGE t=%d b%d NEW %s@%d from p%s", now, r.id, r.cls, r.tick, tostring(from)))
        elseif r.tick > (b.last_seen or -1) then
          local oc = KW_CLS_CHAR[b.owner] or "?"
          if b.mx ~= r.mx or b.my ~= r.my then
            world.base_at[mkey(b.mx, b.my)] = nil
            b.mx, b.my = r.mx, r.my
            world.base_at[mkey(r.mx, r.my)] = { id = r.id, base = b }
          end
          print2(string.format("KW_MERGE t=%d b%d ADOPT %s@%d->%s@%d from p%s", now, r.id, oc, b.last_seen or -1, r.cls, r.tick, tostring(from)))
          b.owner, b.last_seen, b._kw_ally = owner, r.tick, now
          if r.hp ~= nil then b.health = r.hp end
        else
          print2(string.format("KW_MERGE t=%d b%d SKIP in@%d <= local@%d(%s) from p%s", now, r.id, r.tick, b.last_seen or -1, KW_CLS_CHAR[b.owner] or "?", tostring(from)))
        end
      elseif r.kind == "p" then
        local intank = (r.intank == 1 or r.intank == "1")
        local p = world.pills[r.id]
        local u = (p == nil) and world.pills_unk and world.pills_unk[r.id] or nil
        local left = world._pill_left and world._pill_left[r.id]
        if u then
          -- We hold this pill without a square (see pill_mark_unknown).  An
          -- ally's record taken at or after the tick we lost the square is
          -- better than none, so it wins also on an equal tick.  One taken
          -- before that tick shows where the pill was before it was put down,
          -- the same wrong square we would not use ourselves.
          if r.tick >= (u.pos_unknown_tick or 0) then
            p = pill_take_back(world, r.id)
            p.mx, p.my = r.mx, r.my
            p.in_tank, p.last_seen, p._kw_ally = intank, r.tick, now
            if not kw_info_older(r, p) then
              p.owner = owner
              if r.hp ~= nil then p.health = r.hp end
            end
            print2(string.format("KW_MERGE t=%d p%d FILL square (%d,%d) %s%s@%d from p%s", now, r.id, r.mx, r.my, r.cls, intank and "T" or "", r.tick, tostring(from)))
          else
            print2(string.format("KW_MERGE t=%d p%d SKIP in@%d < square-lost@%d from p%s", now, r.id, r.tick, u.pos_unknown_tick or -1, tostring(from)))
          end
        elseif p and p.in_tank and my_pn and p.owner_player == my_pn then
          -- We are PERSONALLY carrying this pill (first-hand, engine-confirmed via
          -- info.carried_pills). An ally's relayed KW can't know our own tank's
          -- contents better than we do, and a carried pill is invisible to our
          -- object scan so nothing first-hand re-asserts it each tick. Without this
          -- guard a newer KW tick ("neutral/deployed") silently UN-carried our own
          -- pill, so our carry= broadcast dropped it and the whole team lost track
          -- of a pill we were still holding. Never let KW override own-carried.
          print2(string.format("KW_MERGE t=%d p%d SKIP own-carried (in_tank owner=self) from p%s", now, r.id, tostring(from)))
        elseif not intank and left and r.tick <= left.tick
               and r.mx == left.mx and r.my == left.my then
          -- We dropped this pill's record because it was no longer on this
          -- square (forget_pill). A report of it there from that tick or
          -- before is the ally's memory of the same old square. A report of
          -- another square falls through and is taken.
          print2(string.format("KW_MERGE t=%d p%d SKIP in@%d <= forgotten@%d on (%d,%d) from p%s", now, r.id, r.tick, left.tick, left.mx, left.my, tostring(from)))
        elseif p == nil then
          -- Use the ally's shared health (KW now carries it). Fallback to a
          -- class guess only if an older record somehow lacks it.
          local kw_hp = r.hp or ((owner == "neutral") and 0 or (C.PILLS_MAX_HEALTH or 15))
          p = { mx = r.mx, my = r.my, health = kw_hp,
                owner = owner, anger = 0, anger_tick = 0, last_hit_tick = 0,
                last_seen = r.tick, in_tank = intank,
                under_attack = false, attack_tick = 0, attack_damage = 0,
                _kw_ally = now, _ally_only = true }
          world.pills[r.id] = p
          print2(string.format("KW_MERGE t=%d p%d NEW %s%s@%d from p%s", now, r.id, r.cls, intank and "T" or "", r.tick, tostring(from)))
        elseif r.tick > (p.last_seen or -1) then
          local oc = KW_CLS_CHAR[p.owner] or "?"
          if p.mx ~= r.mx or p.my ~= r.my then
            p.mx, p.my = r.mx, r.my
            p._view_miss_tick = nil   -- a new square starts its own wait (forget_pills_missing_from_view)
          end
          print2(string.format("KW_MERGE t=%d p%d ADOPT %s@%d->%s%s@%d from p%s", now, r.id, oc, p.last_seen or -1, r.cls, intank and "T" or "", r.tick, tostring(from)))
          p.in_tank, p.last_seen, p._kw_ally = intank, r.tick, now
          -- Owner and armour only from a record no older than the last
          -- engine update that gave them (see kw_info_older).
          local _info_older = kw_info_older(r, p)
          if not _info_older then p.owner = owner end
          -- Adopt the ally's shared health too (it's the freshest first-hand
          -- value team-wide for this out-of-view pill); fall back to keeping ours
          -- only if the record somehow lacks hp.
          if r.hp ~= nil and not _info_older then p.health = r.hp end
        else
          print2(string.format("KW_MERGE t=%d p%d SKIP in@%d <= local@%d(%s) from p%s", now, r.id, r.tick, p.last_seen or -1, KW_CLS_CHAR[p.owner] or "?", tostring(from)))
        end
        -- Keep pill_at consistent with the merged state (deployed → tile, carried
        -- → none, moved → new tile, replaced table → no stale entry left behind).
        pill_reindex(world, r.id, p)
      end
    end
  end
end

return M
