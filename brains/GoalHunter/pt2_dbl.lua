-- =========================================================================
-- GoalHunter/pt2_dbl.lua -- PT2_DOUBLE_TAKE_DISCOUNT: the double-take cache
-- pool 6 (attack_pill) reads to price a pill lower when pill take v2 finds
-- a safe double take on it.
-- =========================================================================
-- One shadow v2 run per pill (pt2_attack.build_inp + V2.evaluate_group, the
-- same calls the real take makes), only when another live hostile or neutral
-- pill is in chain reach of the pill. The answer is cached in
-- state._pt2_dbl.by_id[id] = { safe, kills, ids (chain world ids), have,
-- need, pills, walls, trees_need, tick, hp, owner, carried, trees }. An entry is
-- dropped when a chain pill's health or owner changes, our carried pills or
-- trees change, a wall square changes in pill range of a chain pill
-- (M.on_tile from threat.update), or it is PT2_DBL_CACHE_TICKS old.
-- At most PT2_DBL_EVALS_PER_TICK runs per tick, and only when the last think
-- plus the run's cost fits under the tick target (see may_run for the cost
-- before the first run). PT2_DBL_SPLIT: a run is a job of parts, one v2
-- evaluate each, spread evenly over PT2_DBL_SPREAD_TICKS ticks and dropped
-- after PT2_DBL_SPLIT_MAX_TICKS. The cache ticks, the runs per tick
-- (one-go path), the spread and the cap come from the capacity tier row
-- (tier_val), else the knobs.
-- The module keeps no state of its own: all of it lives in state, so a new
-- game starts empty. goals.lua and threat.lua call it through require() so
-- think() gets no new upvalue.
-- =========================================================================

local C      = require("constants")
local print2 = require("print2")

local M = {}

local floor = math.floor
local clock_us = clock_us or function() return floor(os.clock() * 1e6) end

local function on()
  return C.PT2_DOUBLE_TAKE_DISCOUNT and C.PILLTAKE_V2_EVALUATOR and C.PT2_CHAINS
end
M.on = on

local function store(state)
  local s = state._pt2_dbl
  if not s then
    s = { by_id = {}, runs_tick = -1, runs = 0, est_ms = 0,
          n_runs = 0, run_us_sum = 0, run_us_max = 0,
          -- PT2_DBL_SPLIT: the open job, parts this tick, part stats
          job = nil, est_part_ms = 0,
          n_parts = 0, part_us_sum = 0, part_us_max = 0, n_jobs = 0, n_drop = 0,
          n_drop_cap = 0, n_wait = 0, n_big = 0, big_us_sum = 0, job_ticks = {},
          -- budget kills: the part that was running (part_open), kills in
          -- all, and kills per target pill id
          part_open = nil, n_kill = 0, kills_by_id = {},
          -- cached results dropped as stale (get), and by reason (log only)
          n_stale = 0, stale_why = {},
          -- CPU account (M.charge): every us this feature adds, per tick
          t_first = nil, t_cur = -1, us_cur = 0, us_sum = 0, us_tick_max = 0, t_log = 0 }
    state._pt2_dbl = s
  end
  return s
end

local function live_enemy(p)
  return p and (p.owner == "hostile" or p.owner == "neutral") and (p.health or 0) > 0
    and not p.in_tank
end

-- Cheap filter: another live hostile or neutral pill within chain reach
-- (pill range + PT2_RANGE_MARGIN_WU, as V2.evaluate_group and the v2 ray
-- list use).
function M.has_partner(world, pill)
  local pr = (C.PILLBOX_RANGE_WU or require("shadow").PILL_RANGE) + (C.PT2_RANGE_MARGIN_WU or 128)
  local pr2 = pr * pr
  for _, p in pairs(world.pills or {}) do
    if p ~= pill and live_enemy(p) then
      local dx, dy = (p.mx - pill.mx) * 256, (p.my - pill.my) * 256
      if dx * dx + dy * dy <= pr2 then return true end
    end
  end
  return false
end

-- ── PT2_DBL_NO_CROSS_INFLUENCE: no double take across the front ─────────
-- A chain pill whose square is in enemy influence (cpf.influence_at < 0)
-- is barred from a chain, unless one of our live pills (friendly or
-- allied, health > 0, not carried) is within C.PILL_FIRE_RANGE (Euclidean,
-- squares) of it. Single takes are not touched.
-- The one rule for every path:
--   * pt2_attack.build_inp (the real take and the shadow run): a barred
--     target gets inp.chains = false; a barred other pill goes into
--     inp.chain_skip. The Lua and C evaluators (v2 and old) read both.
--   * M.get: no shadow run for a barred target, and a cached entry with a
--     barred chain pill is dropped (influence moves; the entry may be older).
--   * M.no_blitz: a cached entry with a barred chain pill gives no sign.
-- Returns barred (bool), the influence read, the support count (0/1) and
-- stand (bool, PT2_DBL_CROSS_AT_STANDOFF below).
--
-- PT2_DBL_CROSS_AT_STANDOFF: a NEUTRAL pill holds no ground, so the
-- influence on its own square is only the enemy pills near it. Such a pill
-- is not barred for its square; it answers stand = true instead, and
-- cross_inp then lets the take stand only on a square that passes
-- M.stand_ok (influence >= 0 there, or one of our pills in fire range).
--
-- PT2_DBL_NO_CROSS_BASE_PHASE (2026-12-13, Andrew: "a double take where one
-- or both of the pills are in enemy influence, that double take should be
-- hard REJECTED but only while the bases counts for influence"). While
-- bases stamp influence (state._inf_ub: init.lua keeps the think's
-- cpf.inf_use_bases answer, the flag that built the grid this think reads),
-- a chain pill with influence < 0 is barred with no exemption: not our
-- support, not PT2_DBL_CROSS_AT_STANDOFF. Barred means the same as above on
-- every path. Once bases stop stamping, the rules above apply unchanged.
-- The fifth answer is true for such a bar (log: why=cross_influence_base_phase).
-- state nil (a caller with no state) = the rules above.

-- One of our live pills (friendly or allied, health > 0, not carried)
-- within C.PILL_FIRE_RANGE (Euclidean, squares) of (mx, my).
local function our_support(world, mx, my)
  local R = C.PILL_FIRE_RANGE or 8
  local R2 = R * R
  for _, q in pairs((world and world.pills) or {}) do
    if (q.owner == "friendly" or q.owner == "allied") and (q.health or 0) > 0
       and not (q.in_tank or q.carrier or q._synth_carry) then
      local dx, dy = q.mx - mx, q.my - my
      if dx * dx + dy * dy <= R2 then return true end
    end
  end
  return false
end

local function cross_bar(world, p, state)
  if not C.PT2_DBL_NO_CROSS_INFLUENCE or not p then return false end
  local inf = require("cpathfinder").influence_at(p.mx, p.my) or 0
  if inf >= 0 then return false, inf, 0 end
  if C.PT2_DBL_NO_CROSS_BASE_PHASE and state and state._inf_ub then return true, inf, 0, false, true end
  if our_support(world, p.mx, p.my) then return false, inf, 1 end
  if C.PT2_DBL_CROSS_AT_STANDOFF and p.owner == "neutral" then return false, inf, 0, true end
  return true, inf, 0
end
M.cross_bar = cross_bar

-- PT2_DBL_CROSS_AT_STANDOFF: may a take stand on square (mx, my)? Our side
-- (influence >= 0) or one of our pills in fire range of it.
function M.stand_ok(world, mx, my)
  local inf = require("cpathfinder").influence_at(mx, my) or 0
  if inf >= 0 then return true end
  return our_support(world, mx, my)
end

-- cross_inp: the take's squares are kept to M.stand_ok ones (on top of the
-- old stay_in test). One answer per square per inp. The C evaluators call
-- a Lua stay_in back (no C copy), so they keep the same rule.
local function stand_wrap(state, world, inp, now, aid, nid, ninf)
  local base = inp.stay_in
  local memo = {}
  inp.stay_in = function(mx, my)
    if base and not base(mx, my) then return false end
    local x, y = math.floor(mx), math.floor(my)
    local k = y * 256 + x
    local v = memo[k]
    if v == nil then v = M.stand_ok(world, x, y); memo[k] = v end
    return v
  end
  inp._stand_ours = true
  if BRAIN_DEBUG_MODE and state then
    local L = state._pt2_dbl_slog
    if not L then L = {}; state._pt2_dbl_slog = L end
    local key = tostring(nid)
    if aid ~= nil and L[aid] ~= key then
      L[aid] = key
      print2(string.format("PT2_DBL_STAND t=%d pill#%s neutral=#%s inf=%.1f stand=our_side",
        now or 0, tostring(aid), tostring(nid), ninf or 0))
    end
  end
end

-- PT2_DBL_SKIP line, once per change of the answer for target id (debug
-- builds only; log only). key "" = not barred now (no line).
-- bp true: barred by PT2_DBL_NO_CROSS_BASE_PHASE (why=cross_influence_base_phase).
local function skip_log(state, now, id, chain, xid, inf, bp)
  if not state then return end
  local L = state._pt2_dbl_xlog
  if not L then L = {}; state._pt2_dbl_xlog = L end
  -- the key is the barred pill only, so the callers (get, build_inp) with
  -- their own chain text do not make a line each
  local key = xid and (tostring(xid) .. (bp and "b" or "")) or ""
  if L[id] == key then return end
  L[id] = key
  if key ~= "" and BRAIN_DEBUG_MODE then
    print2(string.format("PT2_DBL_SKIP t=%d pill#%s chain=%s why=%s enemy_side=#%s inf=%.1f support=0",
      now or 0, tostring(id), chain, bp and "cross_influence_base_phase" or "cross_influence",
      tostring(xid), inf or 0))
  end
end

-- The chain-reach partners of pill A (live hostile or neutral), as ids
-- (log only: the chain text of a barred target).
local function partner_ids(world, A)
  local pr = (C.PILLBOX_RANGE_WU or require("shadow").PILL_RANGE) + (C.PT2_RANGE_MARGIN_WU or 128)
  local pr2, out = pr * pr, {}
  for id, p in pairs(world.pills or {}) do
    if p ~= A and live_enemy(p) then
      local dx, dy = (p.mx - A.mx) * 256, (p.my - A.my) * 256
      if dx * dx + dy * dy <= pr2 then out[#out + 1] = id end
    end
  end
  table.sort(out)
  return out
end

-- pt2_attack.build_inp: bar the chains of inp across the front (see above).
-- The target's world id (inp.ids[inp.A]) keys the PT2_DBL_SKIP line.
function M.cross_inp(state, world, inp, now)
  if not C.PT2_DBL_NO_CROSS_INFLUENCE or not inp or not inp.chains or not inp.A then return end
  local A = inp.A
  local ids = inp.ids or {}
  local aid = ids[A]
  local bar, inf, _, stand, bp = cross_bar(world, A, state)
  local st_id, st_inf = stand and aid or nil, stand and inf or nil
  if bar then
    inp.chains = false
    if aid ~= nil then
      local ch = { tostring(aid) }
      for _, pid in ipairs(partner_ids(world, A)) do if pid ~= aid then ch[#ch + 1] = tostring(pid) end end
      skip_log(state, now, aid, table.concat(ch, "-"), aid, inf, bp)
    end
    return
  end
  local pr = (C.PILLBOX_RANGE_WU or require("shadow").PILL_RANGE) + (C.PT2_RANGE_MARGIN_WU or 128)
  local pr2 = pr * pr
  local first_x, first_inf, first_bp
  local n_link = 0
  for _, p in ipairs(inp.pills or {}) do
    if p ~= A and live_enemy(p) then
      local dx, dy = (p.mx - A.mx) * 256, (p.my - A.my) * 256
      if dx * dx + dy * dy <= pr2 then
        local b, pinf, _, pst, pbp = cross_bar(world, p, state)
        if b then
          inp.chain_skip = inp.chain_skip or {}
          if not inp.chain_skip[p] then inp.chain_skip[p] = true end
          if not first_x then first_x, first_inf, first_bp = ids[p] or "?", pinf, pbp end
        elseif not (inp.chain_skip and inp.chain_skip[p]) then
          n_link = n_link + 1
          if pst and not st_id then st_id, st_inf = ids[p] or "?", pinf end
        end
      end
    end
  end
  -- PT2_DBL_CROSS_AT_STANDOFF: a neutral chain pill on enemy-side
  -- influence (target or partner) keeps the take's squares on our side.
  -- Only with a chain to make (a partner left in reach): a lone pill's
  -- single take is not touched.
  if st_id ~= nil and n_link > 0 then stand_wrap(state, world, inp, now, aid, st_id, st_inf) end
  if aid ~= nil then
    skip_log(state, now, aid, first_x and (tostring(aid) .. "-" .. tostring(first_x)) or "", first_x, first_inf, first_bp)
  end
end

-- A cached entry: the first chain pill now barred, as id, influence and
-- the base-phase flag (cross_bar's fifth answer), or nil.
local function entry_cross(world, e, state)
  if not C.PT2_DBL_NO_CROSS_INFLUENCE or not e or #e.ids < 2 then return nil end
  for _, pid in ipairs(e.ids) do
    local p = world.pills and world.pills[pid]
    local b, inf, _, _, bp = cross_bar(world, p, state)
    if b then return pid, inf, bp end
  end
  return nil
end
M.entry_cross = entry_cross

-- Wall squares changed this tick (threat.update's terrain loop): drop the
-- entries with a chain pill in pill range of the square.
local logline
function M.on_tile(state, tx, ty, ntt)
  local s = state and state._pt2_dbl
  if not s then return end
  if ntt ~= C.T_BUILDING and ntt ~= C.T_HALFBUILD and ntt ~= C.T_RUBBLE then return end
  local R = C.PILL_RANGE_MAP or 9
  for id, e in pairs(s.by_id) do
    for _, p in ipairs(e.pos) do
      if math.abs(p[1] - tx) <= R and math.abs(p[2] - ty) <= R then
        s.by_id[id] = nil
        -- cache study (log only)
        if (C.PT2_DBL_STDERR_LOG) then
          logline(string.format("PT2_DBL_STALE p=%s t=%s pill#%s why=wall age=-1 sq=%d,%d",
            tostring(s.pn), tostring(s.t_cur or -1), tostring(id), tx, ty))
        end
        break
      end
    end
  end
  -- PT2_DBL_SPLIT: the open job, near the target or a pill of its group
  local job = s.job
  if job and not job.dead then
    local list = { job.inp.A }
    for _, p in ipairs(job.g.list or {}) do list[#list + 1] = p end
    for _, p in ipairs(list) do
      if math.abs(p.mx - tx) <= R and math.abs(p.my - ty) <= R then job.dead = "wall"; break end
    end
  end
end

-- PT2_DBL_RUN / PT2_DBL_DROP / PT2_DBL_CPU lines: print2 in debug builds;
-- with PT2_DBL_STDERR_LOG a plain print() (a release DS drops it), and with
-- PT2_DBL_EVENT_FILE set to a file name, also a line in
-- <brain dir>/fs_events/<name> (as FOCUS_SPIKE_EVENT_FILE). Log only.
logline = function(line)
  if BRAIN_DEBUG_MODE then print2(line) end
  if not C.PT2_DBL_STDERR_LOG then return end
  print(line)
  local L = C.PT2_DBL_EVENT_FILE
  if type(L) == "string" and L:match("^[%w_%.%-]+$") then
    local dir = (rawget(_G, "BRAIN_DIR") or "."):gsub("[/\\]opt$", "")
    local f = io.open(dir .. "/fs_events/" .. L, "a")
    if f then f:write(line, "\n"); f:close() end
  end
end

-- A double-take value for this capacity tier (C.BRAIN_CAPACITY_LEVELS row
-- field), else the knob. Fields: dbl_cache (PT2_DBL_CACHE_TICKS),
-- dbl_evals (PT2_DBL_EVALS_PER_TICK), dbl_spread (PT2_DBL_SPREAD_TICKS),
-- dbl_split (PT2_DBL_SPLIT_MAX_TICKS).
local function tier_val(state, field, knob, dflt)
  local cap = state and state._capacity
  local v = cap and cap[field]
  if v == nil then v = C[knob] end
  if v == nil then v = dflt end
  return v
end
M._tier_val = tier_val

-- ── PT2_SLICE_BY_TIME: v2 work runs to a deadline in this think ─────────
-- A sliced v2 part stops at its first stop point (a UNIT point of the
-- evaluate) at or after the deadline, and the next think goes on from
-- there. deadline = think start + tick target - (rest_hi[site] + margin),
-- in us:
--   rest_hi[site]  the think's time after the site, the v2 parts taken
--                  off: rest_hi = max(sample, rest_hi x (1 -
--                  PT2_REST_HI_DECAY)). Sites: "dbl" (the shadow pump) and
--                  "split" (pt2_attack.split_step). One sample per site and
--                  think: mark the clock at the site; the think's exit takes
--                  exit - mark - (v2 us after the mark). A killed think
--                  gives no sample.
--   margin         PT2_SLICE_MARGIN_MS at least. A kill in a v2 part adds
--                  max(0.5, killed think ms - target), up to
--                  PT2_SLICE_MARGIN_MAX_MS; each think after a think with
--                  no kill takes PT2_SLICE_MARGIN_DECAY_MS off.
-- A part (or a slice of one) starts only when the deadline is at least
-- PT2_SLICE_MIN_FREE_MS away (M.time_free_ok). No tick target: no deadline.
-- The state lives in state._v2_time.
local function by_time() return C.PT2_SLICE_BY_TIME and true or false end
M.by_time = by_time

local function tstore(state)
  local t = state._v2_time
  if not t then
    t = { margin_ms = C.PT2_SLICE_MARGIN_MS or 0, rest_hi = {}, mark_tick = {}, mark_us = {},
          mark_v2 = {}, v2_us = 0, n_bump = 0, sampled = {}, n_ksample = 0, warned = {}, pos = {},
          ov_hi = 0, ov_n = {}, ov_max = {}, ov_pos = 0, ov_win = {}, ov_wpos = 0 }
    state._v2_time = t
  end
  return t
end
M._tstore = tstore

-- The PT2_KILL_GAP line made by time_think_start, written once print2 is
-- bound to this think (debug builds only; log only).
function M.emit_kill_gap(state)
  local line = state._pt2_kill_gap_line
  if line then state._pt2_kill_gap_line = nil; logline(line) end
  line = state._pt2_gap_sample_line
  if line then state._pt2_gap_sample_line = nil; logline(line) end
end

-- The last think's host C time before its Lua call, in parts (brain.gap_*,
-- log only), and the Lua time from that call to the brain's own t0 (kt0:
-- the last think's state._think_t0_us).
local function gap_fields(br, kt0)
  if not br or br.gap_valid ~= 1 then return " gv=0" end
  local lpre = (kt0 and br.gap_call_us and br.gap_call_us > 0) and (kt0 - br.gap_call_us) / 1000 or -1
  return string.format(" pre_ms=%.3f info_ms=%.3f map_ms=%.3f push_ms=%.3f wall_ms=%.3f cpu_ms=%.3f luapre_ms=%.3f coast=%d gv=1",
    (br.gap_pre_us or 0) / 1000, (br.gap_info_us or 0) / 1000, (br.gap_map_us or 0) / 1000,
    (br.gap_push_us or 0) / 1000, (br.gap_wall_us or 0) / 1000,
    (br.gap_cpu_us or -1000) / 1000, lpre, br.gap_coast or 0)
end

-- Brain.think, at the think's start (after state._think_t0_us).
function M.time_think_start(state)
  local t = tstore(state)
  local br = _G.brain
  state._v2_tgt_us = ((br and br.targetMs) or 0) * 1000
  -- The hidden part of the last think: its full time (brain.lastThinkMs)
  -- less the part this brain saw (state._think_t0_us to the think's exit).
  -- The work before t0 and after the exit (the host's own cost) is not in
  -- the site samples, so it is a high-water mark of its own (rest_hi.hid).
  local vis = t.vis_ms
  t.vis_ms = nil
  if vis and br and not br.wasKilled and (br.lastThinkMs or 0) > 0 then
    local hid = br.lastThinkMs - vis
    if hid < 0 then hid = 0 end
    local hi = (t.rest_hi.hid or 0) * (1 - (C.PT2_REST_HI_DECAY or 0))
    t.rest_hi.hid = hid > hi and hid or hi
  end
  -- PT2_SLICE_REAL_DEADLINE: the host's C time after the last think's
  -- return (brain.last_post_us, measured in C) as a high mark of its own;
  -- and on a kill, the kill time less the brain's own time (log only).
  if C.PT2_SLICE_REAL_DEADLINE and br and br.deadline_us then
    local post = (br.last_post_us or 0) / 1000
    if (br.last_ret_us or 0) > 0 then
      local hi = (t.post_hi or 0) * (1 - (C.PT2_REST_HI_DECAY or 0))
      t.post_hi = post > hi and post or hi
    end
    if br.wasKilled and t.t0_last and (br.last_ret_us or 0) > 0 then
      local own = (br.last_ret_us - t.t0_last) / 1000
      local cms = br.lastThinkMs or 0
      local line = string.format("PT2_KILL_GAP t=%d c_ms=%.3f lua_ms=%.3f gap_ms=%.3f kml_ms=%.3f post_ms=%.3f site=%s",
        state.tick or 0, cms, own, cms - own,
        t.dl_last and (br.last_ret_us - t.dl_last) / 1000 or 0, post, tostring(t.v2_open and "v2" or "other"))
        .. gap_fields(br, t.t0_last)
        .. ((C.PT2_REST_TAIL and t.tail_mark_us) and string.format(" tail_ms=%.3f", (br.last_ret_us - t.tail_mark_us) / 1000) or "")
      -- This runs before the think's print2.set_tick, which clears the line
      -- buffer: in debug builds Brain.think writes it after set_tick
      -- (M.emit_kill_gap).
      if BRAIN_DEBUG_MODE then state._pt2_kill_gap_line = line end
      if not BRAIN_DEBUG_MODE then logline(line) end
    end
    -- PT2_GAP_SAMPLE_EVERY: one think in N logs the last think's gap parts
    -- (log only; written after set_tick like PT2_KILL_GAP)
    local every = C.PT2_GAP_SAMPLE_EVERY or 0
    if every > 0 and (BRAIN_DEBUG_MODE or C.PT2_DBL_STDERR_LOG) then
      t.n_gap = (t.n_gap or 0) + 1
      if t.n_gap >= every and br.gap_valid == 1 and not br.wasKilled and t.t0_last and (br.last_ret_us or 0) > 0 then
        t.n_gap = 0
        local own = (br.last_ret_us - t.t0_last) / 1000
        local cms = br.lastThinkMs or 0
        local line = string.format("PT2_GAP_SAMPLE t=%d c_ms=%.3f lua_ms=%.3f gap_ms=%.3f post_ms=%.3f",
          state.tick or 0, cms, own, cms - own, post) .. gap_fields(br, t.t0_last)
        if BRAIN_DEBUG_MODE then state._pt2_gap_sample_line = line end
        if not BRAIN_DEBUG_MODE then logline(line) end
      end
    end
    -- PT2_REST_TAIL: a think killed after the end pump's exit: its tail was
    -- at least the kill time less the exit
    if C.PT2_REST_TAIL and br.wasKilled and t.tail_mark_us and (br.last_ret_us or 0) > 0 then
      local ms = (br.last_ret_us - t.tail_mark_us) / 1000
      if ms > 0 then
        local hi = (t.rest_hi.tail or 0) * (1 - (C.PT2_REST_HI_DECAY or 0))
        t.rest_hi.tail = ms > hi and ms or hi
        t.n_tail_k = (t.n_tail_k or 0) + 1
      end
    end
    t.dl_last = br.deadline_us
  end
  t.tail_mark_us = nil
  -- A think killed after a site's mark, outside a v2 part: its exit hook
  -- never ran, so the mark is still set. The rest after the mark was at
  -- least the killed think's ms less the time to the mark and the v2 work
  -- done after the mark. A think killed inside v2 work gives no sample.
  local kt0 = t.t0_last
  if br and br.wasKilled and kt0 and not t.v2_open and (br.lastThinkMs or 0) > 0 then
    for _, site in ipairs({ "dbl", "split" }) do
      if t.mark_tick[site] then
        local ms = br.lastThinkMs - (t.mark_us[site] - kt0) / 1000 - (t.v2_us - t.mark_v2[site]) / 1000
        if ms > 0 then
          local hi = (t.rest_hi[site] or 0) * (1 - (C.PT2_REST_HI_DECAY or 0))
          t.rest_hi[site] = ms > hi and ms or hi
          t.sampled[site] = true
          t.n_ksample = t.n_ksample + 1
        end
      end
    end
  end
  for _, site in ipairs({ "dbl", "split" }) do t.mark_tick[site] = nil end
  -- PT2_SLICE_MARGIN_FROM_MISS: the last think's overshoot, when v2 work
  -- ran to a deadline in it (or was killed inside v2 work): its full time
  -- less the end the deadlines planned (target - margin).
  if C.PT2_SLICE_MARGIN_FROM_MISS then
    local site = t.dl_site or (t.v2_open and "kill") or nil
    if site and br and (br.lastThinkMs or 0) > 0 and (t.dl_tgt_ms or 0) > 0 then
      local over = br.lastThinkMs - (t.dl_tgt_ms - t.margin_ms)
      local k = (site == "end") and "dbl" or site
      t.ov_n[k] = (t.ov_n[k] or 0) + 1
      if over > 0 then t.ov_pos = t.ov_pos + 1 end
      if over > (t.ov_max[k] or -1e9) then t.ov_max[k] = over end
      -- the last PT2_SLICE_MISS_WIN samples; the margin takes the
      -- PT2_SLICE_MISS_RANK-th largest, so one stall (a GC step, the host
      -- busy once) does not hold a big margin for long
      local win = C.PT2_SLICE_MISS_WIN or 64
      t.ov_wpos = (t.ov_wpos or 0) % win + 1
      t.ov_win[t.ov_wpos] = over
      local r = C.PT2_SLICE_MISS_RANK or 1
      local top = t.ov_top
      if not top then top = {}; t.ov_top = top end
      for i = #top, 1, -1 do top[i] = nil end
      for i = 1, win do
        local v = t.ov_win[i]
        if v then
          local j = #top
          if j < r or v > top[j] then
            if j == r then top[j] = nil; j = j - 1 end
            while j >= 1 and top[j] < v do top[j + 1] = top[j]; j = j - 1 end
            top[j + 1] = v
          end
        end
      end
      local hi = top[r] or 0
      t.ov_hi = hi > 0 and hi or 0
    end
    local hi = t.ov_hi or 0
    local m = hi + (C.PT2_SLICE_MISS_PAD_MS or 0)
    local lo, top = C.PT2_SLICE_MARGIN_MS or 0, C.PT2_SLICE_MARGIN_MAX_MS or 0
    if m < lo then m = lo end
    if m > top then m = top end
    t.margin_ms = m
  end
  t.dl_site = nil
  t.dl_tgt_ms = (br and br.targetMs) or 0
  t.v2_open = nil
  t.t0_last = state._think_t0_us
  if not (br and br.wasKilled) and not C.PT2_SLICE_MARGIN_FROM_MISS then
    local lo = C.PT2_SLICE_MARGIN_MS or 0
    local m = t.margin_ms - (C.PT2_SLICE_MARGIN_DECAY_MS or 0)
    t.margin_ms = m < lo and lo or m
  end
end

-- PT2_SLICE_MARGIN_FROM_MISS: v2 work ran to the site's deadline in this
-- think (its overshoot is measured on the next think start).
function M.time_dl_used(state, site)
  local t = state and state._v2_time
  if t and not t.dl_site then t.dl_site = site or "?" end
end

-- us of v2 work (parts, part 0) in this think, for the rest samples.
function M.v2_add_us(state, us)
  local t = state and state._v2_time
  if t then t.v2_us = t.v2_us + us end
end

-- A v2 part (or the split's finish) is running: a kill now is a kill in v2
-- work, and gives no rest sample (time_think_start).
function M.v2_open(state, on)
  local t = state and state._v2_time
  if t then t.v2_open = on or nil end
end

-- The site's mark for this think's rest sample.
function M.time_mark(state, site, now)
  local t = tstore(state)
  t.mark_tick[site], t.mark_us[site], t.mark_v2[site] = now, clock_us(), t.v2_us
end

-- Brain.think, at the think's exit: one rest sample per site marked this
-- think.
function M.time_think_end(state, now)
  local t = state and state._v2_time
  if not t then return end
  local keep = 1 - (C.PT2_REST_HI_DECAY or 0)
  local cu = clock_us()
  if state._think_t0_us then t.vis_ms = (cu - state._think_t0_us) / 1000 end
  for _, site in ipairs({ "dbl", "split" }) do
    local tk = t.mark_tick[site]
    if tk == now then
      local ms = (cu - t.mark_us[site] - (t.v2_us - t.mark_v2[site])) / 1000
      if ms < 0 then ms = 0 end
      local hi = (t.rest_hi[site] or 0) * keep
      t.rest_hi[site] = ms > hi and ms or hi
      t.sampled[site] = true
      if ms > 0 then t.pos[site] = true end
      -- log only: a site with a sample > 0 once and no rest now is a bug
      -- (a first sample of 0 is real: nothing ran after the site)
      if t.pos[site] and t.rest_hi[site] <= 0 and not t.warned[site] then
        t.warned[site] = true
        local line = string.format("PT2_REST_WARN t=%d site=%s rest_hi=0 after a sample (ms=%.3f)", now, site, ms)
        local e = io and io.stderr
        if e then e:write(line, "\n") end
      end
    end
    t.mark_tick[site] = nil
  end
end

-- The deadline for v2 work at site, in clock_us units; math.huge with no
-- tick target.
function M.v2_deadline(state, site)
  local t0, tgt = state._think_t0_us, state._v2_tgt_us
  if not t0 or not tgt or tgt <= 0 then return math.huge end
  local t = tstore(state)
  t.last_site = site
  -- PT2_SLICE_REAL_DEADLINE: the host's kill deadline less the host's C
  -- time after the return (post_hi) and the margin; the dbl and split sites
  -- also keep room for the rest of the think after them
  local br = C.PT2_SLICE_REAL_DEADLINE and _G.brain
  local dl = br and br.deadline_us
  if dl then
    local post = t.post_hi or 0
    -- PT2_REST_TAIL: the Lua work after the end pump too
    if site == "end" then return dl - (post + (C.PT2_REST_TAIL and t.rest_hi.tail or 0) + t.margin_ms) * 1000 end
    local rest = t.rest_hi[site] or 0
    if not t.sampled[site] then
      local d, sp = t.rest_hi.dbl or 0, t.rest_hi.split or 0
      local m = d > sp and d or sp
      if m > rest then rest = m end
    end
    return dl - (rest + post + t.margin_ms) * 1000
  end
  -- PT2_DBL_PUMP_AT_END: the pump at the think's end ("end"): nothing of
  -- the think comes after it, only the hidden host time and the margin
  if site == "end" then return t0 + tgt - ((t.rest_hi.hid or 0) + t.margin_ms) * 1000 end
  local rest = t.rest_hi[site] or 0
  -- no sample of its own yet: the largest rest of the sites
  if not t.sampled[site] then
    local d, sp = t.rest_hi.dbl or 0, t.rest_hi.split or 0
    local m = d > sp and d or sp
    if m > rest then rest = m end
  end
  return t0 + tgt - (rest + (t.rest_hi.hid or 0) + t.margin_ms) * 1000
end

-- The start rule: a part or a slice starts only with PT2_SLICE_MIN_FREE_MS
-- left to the deadline.
-- new_part: a new part (a new evaluate) also needs room for the C's begin
-- and push_result (their running means est_begin_ms and est_push_ms). Those
-- two have no stop point in them.
function M.time_free_ok(state, site, new_part)
  local need = C.PT2_SLICE_MIN_FREE_MS or 0
  if new_part then
    local t = tstore(state)
    need = need + (t.est_begin_ms or 0) + (t.est_push_ms or 0)
  end
  return M.v2_deadline(state, site) - clock_us() >= need * 1000
end

-- The free ms to the site's deadline now (math.huge with no target).
function M.time_free_ms(state, site)
  local dl = M.v2_deadline(state, site)
  if dl == math.huge then return math.huge end
  return (dl - clock_us()) / 1000
end

-- A budget kill in a v2 part (seen on the next think): a bigger margin.
function M.time_kill(state)
  local t = tstore(state)
  local br = _G.brain
  t.n_bump = t.n_bump + 1
  -- PT2_SLICE_MARGIN_FROM_MISS: the kill's overshoot is measured at the
  -- think start (time_think_start) like any other
  if C.PT2_SLICE_MARGIN_FROM_MISS then return end
  local over = ((br and br.lastThinkMs) or 0) - ((br and br.targetMs) or 0)
  local m = t.margin_ms + (over > 0.5 and over or 0.5)
  local hi = C.PT2_SLICE_MARGIN_MAX_MS or 0
  t.margin_ms = m > hi and hi or m
end

-- After one slice of a part ran to deadline dl: count a miss (the slice
-- ended past dl + margin, so it used the rest's room) and the slice's
-- longest gap between two stop points. rec: the job or split run.
-- us: this resume's us. Log only: when the part's evaluate is done (the
-- slicer has the C's step_us), the part's glue (its resumes' us less the
-- C's begin, steps and push_result) and those costs go to rec.
function M.time_note(state, rec, dl, sl, us)
  if sl and sl.gap_max and sl.gap_max > (rec.gap_max or 0) then
    rec.gap_max, rec.gap_from, rec.gap_to = sl.gap_max, sl.gap_from, sl.gap_to
  end
  if us then
    rec.part_us = (rec.part_us or 0) + us
    if sl and sl.step_us then
      local b, p = sl.begin_us or 0, sl.push_us or 0
      local g = rec.part_us - sl.step_us - b - p
      rec.part_us = 0
      rec.n_cost = (rec.n_cost or 0) + 1
      rec.begin_sum, rec.push_sum, rec.glue_sum = (rec.begin_sum or 0) + b, (rec.push_sum or 0) + p, (rec.glue_sum or 0) + g
      if b > (rec.begin_max or 0) then rec.begin_max = b end
      if p > (rec.push_max or 0) then rec.push_max = p end
      if g > (rec.glue_max or 0) then rec.glue_max = g end
      -- the start rule's running means (time_free_ok)
      local t = tstore(state)
      local al = C.CAPACITY_EWMA_ALPHA or 0.2
      t.est_begin_ms = t.est_begin_ms and t.est_begin_ms * (1 - al) + b / 1000 * al or b / 1000
      t.est_push_ms = t.est_push_ms and t.est_push_ms * (1 - al) + p / 1000 * al or p / 1000
    end
  end
  if not dl or dl == math.huge then return end
  local t = tstore(state)
  M.time_dl_used(state, t.last_site)
  local over = clock_us() - dl
  if over > (rec.over_max or 0) then rec.over_max = over end
  if over > t.margin_ms * 1000 then rec.misses = (rec.misses or 0) + 1 end
end

-- The log fields of a finished job or split run (time mode).
function M.time_fields(state, rec)
  local t = tstore(state)
  local n = rec.n_cost or 0
  local function avg(v) return n > 0 and (v or 0) / n or 0 end
  return string.format(" p0_us=%d misses=%d over_max_us=%d gap_max_us=%d gap_from=%s gap_to=%s begin_us=%d/%d push_us=%d/%d glue_us=%d/%d margin_ms=%.2f rest_hi_dbl=%.2f rest_hi_split=%.2f rest_hi_hid=%.2f bumps=%d",
    rec.us0 or 0, rec.misses or 0, rec.over_max or 0, rec.gap_max or 0,
    rec.gap_from and string.format("%d", rec.gap_from) or "-", rec.gap_to and string.format("%d", rec.gap_to) or "-",
    avg(rec.begin_sum), rec.begin_max or 0, avg(rec.push_sum), rec.push_max or 0, avg(rec.glue_sum), rec.glue_max or 0,
    t.margin_ms, t.rest_hi.dbl or 0, t.rest_hi.split or 0, t.rest_hi.hid or 0, t.n_bump)
    .. string.format(" est_begin_ms=%.3f est_push_ms=%.3f est_fin_ms=%.3f ksamples=%d fin_waits=%d",
      t.est_begin_ms or 0, t.est_push_ms or 0, t.est_fin_ms or 0, t.n_ksample or 0, t.n_fin_wait or 0)
    .. (C.PT2_REST_TAIL and string.format(" rest_hi_tail=%.2f post_hi=%.2f tail_ksamples=%d",
      t.rest_hi.tail or 0, t.post_hi or 0, t.n_tail_k or 0) or "")
    .. (C.PT2_SLICE_MARGIN_FROM_MISS and string.format(" ov_hi=%.2f ov_n=%d/%d/%d ov_pos=%d ov_max=%.2f/%.2f/%.2f",
      t.ov_hi or 0, t.ov_n.dbl or 0, t.ov_n.split or 0, t.ov_n.kill or 0, t.ov_pos or 0,
      t.ov_max.dbl or 0, t.ov_max.split or 0, t.ov_max.kill or 0) or "")
end

-- Still true to the world? nil = keep, else the reason it is dropped.
local function stale_why(e, world, info, now, state)
  if now - e.tick > tier_val(state, "dbl_cache", "PT2_DBL_CACHE_TICKS", 250) then return "age" end
  if (info.carried_pills or 0) ~= e.carried then return "carried" end
  -- PT2_DBL_MIN_ARMOUR_GATE: the run planned chains (or none) under the
  -- gate's answer then; a change of the answer drops it
  if C.PT2_DBL_MIN_ARMOUR_GATE and e.arm_ok ~= nil and (M.armour_ok(info)) ~= e.arm_ok then return "armour_gate" end
  -- PT2_LOW_ARMOUR_COVER: the run's bars came from our armour then
  -- (e.la, pt2_attack.low_arm_inp); a change of the rule's answer drops it
  if C.PT2_LOW_ARMOUR_COVER and e.la ~= nil and world.pills then
    local p = world.pills[e.ids[1]]
    local lac = require("pt2_attack").low_arm_cover   -- nil in a test stub
    if p and lac and lac(state, nil, info, p, false) ~= e.la then return "armour" end
  end
  -- PT2_V2_CACHE: the trees we carry are no v2 input, so a trees change
  -- keeps the entry; it takes the trees now, and M.qualifies checks them
  if C.PT2_V2_CACHE then e.trees = info.trees or 0
  elseif (info.trees or 0) ~= e.trees then return "trees" end
  for i, id in ipairs(e.ids) do
    local p = world.pills and world.pills[id]
    if not p or (p.health or 0) ~= e.hp[i] or p.owner ~= e.owner[i] then return "pill" end
  end
  return nil
end

-- The entry for a run on pill id: the inputs it saw, and no take yet.
local function new_entry(info, id, pill, now)
  -- PT2_DBL_MIN_ARMOUR_GATE: the gate's answer for this run (nil = knob off)
  local arm_ok = nil
  if C.PT2_DBL_MIN_ARMOUR_GATE then arm_ok = (M.armour_ok(info)) and true or false end
  return { tick = now, carried = info.carried_pills or 0, trees = info.trees or 0,
           ids = { id }, hp = { pill.health or 0 }, owner = { pill.owner },
           pos = { { pill.mx, pill.my } },
           safe = false, kills = 0, have = 0, need = 0, pills = 0, walls = 0, trees_need = 0,
           arm_ok = arm_ok }
end

-- The v2 inputs for a shadow run on pill, or nil.
local function make_inp(state, world, info, pill, now)
  local PA = require("pt2_attack")
  local no_builder = info.man_status == C.LGM_DEAD
  local npb = math.min(info.carried_pills or 0, C.PPT_PILL_BLOCKERS_MAX or 2)
  local inp = PA.build_inp(state, {}, info, world, pill, no_builder, npb, C.PPT_STANDOFF, now)
  -- PT2_CHAINS_ONLY (S10): the entry counts only as a safe chain, so v2
  -- plans no single take here (the old evaluator ignores the field)
  if inp and inp.chains_only_runs then inp.chains_only = true end
  -- PT2_V2_CACHE: this run's slow cache entries are the "dbl" ones
  if inp and C.PT2_V2_CACHE then inp._v2_pc_src = "dbl" end
  -- PT2_RING_SHADOW (log only): the PT2RS line's source
  if inp and (_G._rs_shadow_on or _G._ow_shadow_on) then inp._rs_src = "dbl" end
  -- cache study (log only): the profile lines of this run say src=dbl
  if inp and inp._prof_head then inp._prof_head = inp._prof_head .. " src=dbl" end
  return inp
end

-- PT2_DBL_STANDOFF_CLEAR_SHOT (Andrew 2026-12-20, hvm23 r01_g05_chew,
-- brain t 23511): v2 calls a standoff point good when ANY of its aims
-- reaches the shot pill A from the exact float point. There a narrow aim
-- (6, the top midpoint) went between the partner pill and an enemy base;
-- from the centre of the standoff square that aim fell short and every
-- other aim landed on the partner pill or the base. This check shoots the
-- plan's own aim again from the centre of the standoff square (and, in
-- attack.lua, from the tank's real square when it arrives), with the
-- engine shell walk (attack.standoff_clear_shot). The shell must reach A
-- before any live pill, a base that stops it or a wall.
-- M.plan_aim(inp, idx): the aim point {ax, ay} (world units in A's
-- square) of the evaluator's aim idx, or nil.
function M.plan_aim(inp, idx)
  if not idx then return nil end
  local V2 = require("pt2_eval")
  local t = (inp and inp.aim_points == 9) and V2.AIMS9 or V2.AIMS
  local a = t and t[idx]
  return a and { a[1], a[2] } or nil
end

-- M.so_check(world, A, sqx, sqy, aim, now, src, goal_pill, so_x, so_y,
-- aim_idx, opts): the shot from the centre of square (sqx, sqy) at aim point
-- aim of pill A. Returns true (clear, or the knob is off, or nothing to
-- test), or false, by ("pill", "base", "wall", "short", "lane",
-- "step:<angle>:<what>"), at mx, at my.
-- C.DBL_TAKE_MIN_LANE_BRAD > 0 or C.DBL_TAKE_WHOLE_STEP_AIM (Andrew Dec 21
-- 2026, hvm23 r01_g05_chew): the shot is also tested from the float point
-- (opts.ox, opts.oy, world units; else so_x, so_y): the clear lane around
-- the float aim angle must reach DBL_TAKE_MIN_LANE_BRAD each side, and the
-- shell at each whole gun step (attack.whole_gun_steps) must reach A clear
-- (attack.dbl_shot_check).
-- A block logs one PT2_DBL_SO_BLOCKED line: pill = the goal pill, so = the
-- plan's standoff point, sq = the square shot from, to = A.
function M.so_check(world, A, sqx, sqy, aim, now, src, goal_pill, so_x, so_y, aim_idx, opts)
  if not (C.PT2_DBL_STANDOFF_CLEAR_SHOT and world and A and sqx and sqy and aim) then
    return true
  end
  local AT = require("attack")
  local ox = opts and opts.ox or (so_x and floor(so_x * 256 + 0.5))
  local oy = opts and opts.oy or (so_y and floor(so_y * 256 + 0.5))
  -- the shell from the standoff point the tank fires from (Andrew Dec 21
  -- 2026), not from the centre of its square: on6 the centre shot of
  -- (145,131) hit the plan's wall (144,130) that the shot from
  -- (145.99,131.33) misses. No float point: the square's centre.
  local ok, by, bx, bby = AT.standoff_clear_shot(world, sqx, sqy, A, aim[1], aim[2], ox, oy)
  local extra = ""
  if ok then
    local need = C.DBL_TAKE_MIN_LANE_BRAD or 0
    local steps = C.DBL_TAKE_WHOLE_STEP_AIM and true or false
    if (need > 0 or steps) and ox and oy then
      local l, r, a0
      ok, by, l, r, a0, bx, bby = AT.dbl_shot_check(world, ox, oy, A,
        A.mx * 256 + aim[1], A.my * 256 + aim[2], need, steps)
      if not ok then
        extra = string.format(" ang=%.3f left=%.4f right=%.4f need=%.2f from=(%.2f,%.2f)",
          a0 or -1, l or 0, r or 0, need, ox / 256.0, oy / 256.0)
      end
    end
  end
  if ok then return true end
  if opts and opts.quiet then return false, by, bx, bby end
  local gp = goal_pill or A
  print2(string.format(
    "PT2_DBL_SO_BLOCKED t=%d pill=(%d,%d) so=(%.2f,%.2f) sq=(%d,%d) aim=%s to=(%d,%d) by=%s at=%s src=%s%s",
    now or 0, gp.mx, gp.my, so_x or sqx + 0.5, so_y or sqy + 0.5, sqx, sqy, tostring(aim_idx),
    A.mx, A.my, tostring(by), bx and string.format("(%d,%d)", bx, bby) or "-", tostring(src), extra))
  return false, by, bx, bby
end

-- ── PT2_DBL_SO_POS_BAN: ban one standoff point, not an angle band ───────
-- (Andrew Dec 21 2026, hvm23 r01_g05_chew.) state.dblso_pos_bans[A key] is a
-- list of { x, y, untl, pmx, pmy, pid, powner, bmx, bmy, bowner }: the
-- banned point (squares, float), when the ban ends (brain tick), the
-- partner pill (square, world id, owner) and the base that stopped the
-- shell (square, owner; nil when no base did).

-- The live pill on square (mx, my) (world id pid first), or nil.
local function live_pill_at(world, mx, my, pid)
  local p = pid and world.pills and world.pills[pid]
  if p and p.mx == mx and p.my == my and not p.in_tank and (p.health or 0) > 0 then return p end
  local plist = world.pill_at and world.pill_at[my * 256 + mx]
  for _, e in ipairs(plist or {}) do
    local q = (e.id and world.pills and world.pills[e.id]) or e.pill
    if q and q.mx == mx and q.my == my and not q.in_tank and (q.health or 0) > 0 then return q end
  end
  return nil
end

-- Why ban b has lifted ("time", "partner_dead", "partner_owner",
-- "base_owner"), or nil while it stands.
local function ban_lift_why(world, b, now)
  if now >= b.untl then return "time" end
  if b.pmx then
    local p = live_pill_at(world, b.pmx, b.pmy, b.pid)
    if not p then return "partner_dead" end
    if p.owner ~= b.powner then return "partner_owner" end
  end
  if b.bmx then
    local e = world.base_at and world.base_at[b.bmy * 256 + b.bmx]
    local base = e and e.base
    if not base or base.owner ~= b.bowner then return "base_owner" end
  end
  return nil
end

-- The partner of a double take on A: the goal pill when the tank shoots
-- another pill of its chain, else the live pill the shell hit (bx, bby),
-- else the nearest live hostile or neutral pill to A in chain reach.
-- Returns the pill and its world id (or nil).
function M.so_partner(world, A, goal_pill, by, bx, bby)
  local function id_of(p)
    for id, q in pairs(world.pills or {}) do if q == p then return id end end
    return nil
  end
  if goal_pill and (goal_pill.mx ~= A.mx or goal_pill.my ~= A.my) then
    local p = live_pill_at(world, goal_pill.mx, goal_pill.my) or goal_pill
    return p, id_of(p)
  end
  if bx and type(by) == "string" and by:find("pill") then
    local p = live_pill_at(world, bx, bby)
    if p then return p, id_of(p) end
  end
  local pr = (C.PILLBOX_RANGE_WU or require("shadow").PILL_RANGE) + (C.PT2_RANGE_MARGIN_WU or 128)
  local best, best_id, best_d = nil, nil, pr * pr
  for id, p in pairs(world.pills or {}) do
    if live_enemy(p) and (p.mx ~= A.mx or p.my ~= A.my) then
      local dx, dy = (p.mx - A.mx) * 256, (p.my - A.my) * 256
      local d = dx * dx + dy * dy
      if d <= best_d then best, best_id, best_d = p, id, d end
    end
  end
  return best, best_id
end

-- Ban the standoff point (x, y) for pill A. by, bx, bby: what so_check
-- said stopped the shell (a base there is the blocking base).
function M.so_ban(state, world, A, x, y, now, goal_pill, by, bx, bby)
  if not (state and A and x and y) then return nil end
  local key = A.my * 256 + A.mx
  state.dblso_pos_bans = state.dblso_pos_bans or {}
  local list = state.dblso_pos_bans[key] or {}
  state.dblso_pos_bans[key] = list
  local partner, pid = M.so_partner(world, A, goal_pill, by, bx, bby)
  local b = { x = x, y = y, untl = now + (C.PT2_DBL_SO_POS_BAN_TICKS or 3000) }
  if partner then b.pmx, b.pmy, b.pid, b.powner = partner.mx, partner.my, pid, partner.owner end
  if bx and type(by) == "string" and by:find("base") then
    local e = world.base_at and world.base_at[bby * 256 + bx]
    if e and e.base then b.bmx, b.bmy, b.bowner = bx, bby, e.base.owner end
  end
  list[#list + 1] = b
  print2(string.format("PT2_DBL_SO_BAN t=%d A=(%d,%d) so=(%.2f,%.2f) r=%.2f until=%d partner=%s base=%s",
    now, A.mx, A.my, x, y, C.PT2_DBL_SO_POS_BAN_RADIUS or 0.1, b.untl,
    b.pmx and string.format("(%d,%d)", b.pmx, b.pmy) or "-",
    b.bmx and string.format("(%d,%d)", b.bmx, b.bmy) or "-"))
  return b
end

-- The standing ban on a point within PT2_DBL_SO_POS_BAN_RADIUS squares of
-- (x, y) for pill A, or nil. Lifted bans are dropped here.
function M.so_banned(state, world, A, x, y, now)
  local all = state and state.dblso_pos_bans
  local list = all and A and all[A.my * 256 + A.mx]
  if not list then return nil end
  local r = C.PT2_DBL_SO_POS_BAN_RADIUS or 0.1
  local hit
  for i = #list, 1, -1 do
    local b = list[i]
    local why = ban_lift_why(world, b, now)
    if why then
      table.remove(list, i)
      print2(string.format("PT2_DBL_SO_BAN_LIFT t=%d A=(%d,%d) so=(%.2f,%.2f) why=%s",
        now, A.mx, A.my, b.x, b.y, why))
    elseif not hit and x and y then
      local dx, dy = x - b.x, y - b.y
      if dx * dx + dy * dy <= r * r + 1e-12 then hit = b end
    end
  end
  if #list == 0 then all[A.my * 256 + A.mx] = nil end
  return hit
end

-- A double take failed so_check at (x, y): ban that point
-- (C.PT2_DBL_SO_POS_BAN), or the old angle band (attack.ban_pill_angle,
-- deg on A, A's world id aid) with the knob off.
function M.so_reject(state, world, A, x, y, deg, aid, now, goal_pill, by, bx, bby)
  if C.PT2_DBL_SO_POS_BAN then
    return M.so_ban(state, world, A, x, y, now, goal_pill, by, bx, bby)
  end
  return require("attack").ban_pill_angle(state, A.mx, A.my, deg, aid, now)
end

-- ── PT2_DBL_NUDGE: move a double-take point a little ────────────────────
-- (Andrew Dec 21 2026, HELM; values approved.) A ring point of a double
-- take (res.best: a safe chain, 2+ kills) whose shot fails M.so_check, or
-- that is banned (M.so_banned), or that passes with a fired lane under
-- need brad (need = DBL_TAKE_MIN_LANE_BRAD, else 0.25), tries the 24
-- points round it on a PT2_DBL_NUDGE_STEP grid out to PT2_DBL_NUDGE_MAX
-- squares in x and y, nearest first. Each point gets the full checks:
-- the map square (in map, stay_in, standable), the ban, v2's exact
-- point check with the same plan walls and aim (pilltake_v2 eval_point:
-- A in range, the aim clear, safe, the same chain, 2+ kills), M.so_check
-- (the square-centre shell, the lane and the whole gun steps) and the
-- fired lane. The first point that passes all of them takes the place of
-- the ring point (its rays, its hold point, its approach); the plan walls
-- stay. No point passes: res.best is kept and so_check / the ban run on
-- it as before. Log: PT2_DBL_NUDGE (one line per try that runs a search).
-- Note: a ring point that fails as not safe in the evaluator never reaches
-- this step (the C evaluator gives only its best point).

-- The fired lane at (ox, oy) (world units) on aim point aim of pill A: the
-- smallest clear reach (brad, at most cap) on either side of each whole
-- gun step of the aim angle (attack.whole_gun_steps), with the clear test
-- of attack.aim_lane_wide (spot_margin.angle_line_trees).
function M.fired_lane(world, ox, oy, A, aim, cap)
  local AT = require("attack")
  local AL = require("aim_lane")
  local SM = require("spot_margin")
  local U = require("util")
  local awx, awy = A.mx * 256 + aim[1], A.my * 256 + aim[2]
  local a0 = U.aim_at_f(ox / 256.0, oy / 256.0, awx / 256.0, awy / 256.0) % 256
  local omx, omy = floor(ox / 256), floor(oy / 256)
  local clear = function(b) return SM.angle_line_trees(ox, oy, omx, omy, A.mx, A.my, world, b) ~= nil end
  local w = cap
  for _, a in ipairs(AT.whole_gun_steps(a0)) do
    local _, l, r = AL.wide_enough(clear, a, cap)
    if l < w then w = l end
    if r < w then w = r end
  end
  return w
end

-- The offsets (world units) of the nudge search, nearest first.
local nudge_offs, nudge_key
local function nudge_offsets()
  local step = floor((C.PT2_DBL_NUDGE_STEP or 0.0625) * 256 + 0.5)
  local n = floor((C.PT2_DBL_NUDGE_MAX or 0.125) / (C.PT2_DBL_NUDGE_STEP or 0.0625) + 1e-6)
  local key = step * 1000 + n
  if nudge_key == key then return nudge_offs end
  local t = {}
  for j = -n, n do
    for i = -n, n do
      if i ~= 0 or j ~= 0 then t[#t + 1] = { i * step, j * step, i * i + j * j } end
    end
  end
  table.sort(t, function(a, b)
    if a[3] ~= b[3] then return a[3] < b[3] end
    if a[2] ~= b[2] then return a[2] < b[2] end
    return a[1] < b[1]
  end)
  nudge_offs, nudge_key = t, key
  return t
end
M._nudge_offsets = nudge_offsets

-- PT2_DBL_WALL_FIRED_LANE: the first planned wall of plan that stands on
-- the fired lane from (px, py) at aim ai (pilltake_v2 fired_sqs), or nil.
-- The nudge keeps the plan's walls, which the plan chose for the old point.
local function plan_wall_on_lane(ctx, plan, px, py, ai)
  if not (plan and #plan > 0) then return nil end
  local fl = require("pilltake_v2")._fired_sqs(ctx, { px = px, py = py, chain_mode = true }, ai)
  if not fl then return nil end
  local on = {}
  for _, q in ipairs(fl) do on[q] = true end
  for _, s in ipairs(plan) do
    if s.kind == "wall" and s.mx and s.my and on[s.my * 256 + s.mx] then return s end
  end
  return nil
end

local function same_chain(c1, c2)
  if not (c1 and c2) or #c1 ~= #c2 then return false end
  for i = 1, #c1 do
    if c1[i].mx ~= c2[i].mx or c1[i].my ~= c2[i].my then return false end
  end
  return true
end

-- M.dbl_nudge(state, world, inp, res, now, goal_pill): try the nudge on
-- res.best (see above). Returns true when res.best moved, else false (and
-- why: "off", "not_dbl", "ok", "none").
function M.dbl_nudge(state, world, inp, res, now, goal_pill)
  if not C.PT2_DBL_NUDGE then return false, "off" end
  local b = res and res.best
  if not (b and b.safe and b.chain_mode and (b.kills or 0) >= 2 and b.cx and b.cy and b.aim_idx) then
    return false, "not_dbl"
  end
  local t0 = clock_us()
  local Aw = res.A or goal_pill
  local A
  for _, p in ipairs(inp.pills or {}) do
    if p.mx == Aw.mx and p.my == Aw.my then A = p; break end
  end
  local aim = M.plan_aim(inp, b.aim_idx)
  if not (A and aim) then return false, "not_dbl" end
  local need = C.DBL_TAKE_MIN_LANE_BRAD or 0
  if need <= 0 then need = 0.25 end
  local LOGCAP = 1.0
  local ox = b.px or floor(b.cx * 256 + 0.5)
  local oy = b.py or floor(b.cy * 256 + 0.5)
  -- the trigger
  local V = require("pilltake_v2")
  local ctx = V._new_ctx(inp, A)
  local why
  if C.PT2_DBL_SO_POS_BAN and M.so_banned(state, world, A, b.cx, b.cy, now) then
    why = "banned"
  elseif C.PT2_DBL_WALL_FIRED_LANE and plan_wall_on_lane(ctx, b.plan, ox, oy, b.aim_idx) then
    why = "wall_on_lane"
  else
    local ok, by = M.so_check(world, A, floor(b.cx), floor(b.cy), aim, now, "nudge", goal_pill,
                              b.cx, b.cy, b.aim_idx, { ox = ox, oy = oy, quiet = true })
    if not ok then
      why = "so:" .. tostring(by)
    elseif M.fired_lane(world, ox, oy, A, aim, need) < need - 1e-9 then
      why = "lane"
    end
  end
  if not why then return false, "ok" end
  local lane0 = M.fired_lane(world, ox, oy, A, aim, LOGCAP)
  -- the search
  local OLD = require("pilltake_v2_old")
  local extra = {}
  for _, s in ipairs(b.plan or {}) do extra[s.my * 256 + s.mx] = s.shots end
  local acx, acy = A.mx + 0.5, A.my + 0.5
  local tries, hit, f, fails = 0, nil, nil, {}
  for _, o in ipairs(nudge_offsets()) do
    tries = tries + 1
    local nx, ny = ox + o[1], oy + o[2]
    local mx, my = floor(nx / 256), floor(ny / 256)
    local fx, fy = nx / 256.0, ny / 256.0
    local fail
    if not (inp.in_map(mx, my) and inp.stay_in(mx, my) and inp.standable(mx, my)) then
      fail = "square"
    elseif C.PT2_DBL_SO_POS_BAN and M.so_banned(state, world, A, fx, fy, now) then
      fail = "banned"
    else
      local r = V._eval_point(ctx, nx, ny, extra, b.aim_idx, false, true)
      if not r then
        fail = "aim"
      elseif not (r.covered and r.chain_mode and (r.kills or 0) >= 2 and same_chain(r.chain, b.chain)) then
        fail = "chain"
      elseif not M.so_check(world, A, mx, my, aim, now, "nudge", goal_pill, fx, fy, b.aim_idx,
                            { ox = nx, oy = ny, quiet = true }) then
        fail = "shot"
      elseif M.fired_lane(world, nx, ny, A, aim, need) < need - 1e-9 then
        fail = "lane"
      elseif C.PT2_DBL_WALL_FIRED_LANE and plan_wall_on_lane(ctx, b.plan, nx, ny, b.aim_idx) then
        fail = "wall_on_lane"
      else
        hit, f = o, r
        break
      end
    end
    fails[fail] = (fails[fail] or 0) + 1
  end
  local fs = {}
  for k, v in pairs(fails) do fs[#fs + 1] = k .. "=" .. v end
  table.sort(fs)
  local us = clock_us() - t0
  if not hit then
    print2(string.format(
      "PT2_DBL_NUDGE t=%d A=(%d,%d) from=(%.4f,%.4f) to=none why=%s lane_before=%.4f tries=%d fails=%s us=%d",
      now or 0, A.mx, A.my, ox / 256.0, oy / 256.0, why, lane0, tries, table.concat(fs, ","), us))
    return false, "none"
  end
  local nx, ny = ox + hit[1], oy + hit[2]
  local cx, cy = nx / 256.0, ny / 256.0
  local deg = math.deg(math.atan2(cx - acx, -(cy - acy))) % 360
  local lane1 = M.fired_lane(world, nx, ny, A, aim, LOGCAP)
  local from_x, from_y = b.cx, b.cy
  -- the nudged point: v2's record at it, the plan walls kept
  b.px, b.py, b.cx, b.cy = nx, ny, cx, cy
  b.mx, b.my, b.deg = floor(cx), floor(cy), deg
  b.radius = math.sqrt((cx - acx) ^ 2 + (cy - acy) ^ 2)
  local ao = inp.approach_offset or 0
  b.omx = floor(cx + math.sin(math.rad(deg)) * ao)
  b.omy = floor(cy - math.cos(math.rad(deg)) * ao)
  b.rays, b.T, b.ri, b.in_chain = f.rays, f.T, f.ri, f.in_chain
  b.uncovered, b.need, b.have, b.depth = f.uncovered, f.need, f.have, f.depth
  b.lane, b.lanes = f.lane, f.lanes
  if b.hold then
    local hb = { deg = deg, cx = cx, cy = cy, chain = f.chain, chain_mode = f.chain_mode, in_chain = f.in_chain }
    b.hold = OLD.hold_point(ctx, hb)
  end
  b.dbl_nudge = { from_x = from_x, from_y = from_y, dx = hit[1] / 256.0, dy = hit[2] / 256.0 }
  print2(string.format(
    "PT2_DBL_NUDGE t=%d A=(%d,%d) from=(%.4f,%.4f) to=(%.4f,%.4f) dx=%.4f dy=%.4f why=%s lane_before=%.4f lane_after=%.4f tries=%d fails=%s hold=%s us=%d",
    now or 0, A.mx, A.my, from_x, from_y, cx, cy, hit[1] / 256.0, hit[2] / 256.0, why, lane0, lane1,
    tries, table.concat(fs, ","),
    b.hold and string.format("(%.2f,%.2f)", b.hold.fx, b.hold.fy) or "-", us))
  return true
end

-- Fill entry e from v2's group result.
-- world, now: PT2_DBL_STANDOFF_CLEAR_SHOT (M.so_check); a chain whose
-- planned aim has no clear shot from its standoff square is not safe.
-- state: PT2_DBL_SO_POS_BAN (M.so_banned); a banned point is not safe.
local function fill_entry(e, res, inp, id, world, now, state)
  local b = res and res.best
  if not b then return e end
  e.safe = b.safe and b.chain_mode and true or false
  e.kills = b.kills or 0
  if e.safe and C.PT2_DBL_STANDOFF_CLEAR_SHOT and world and b.cx and b.cy then
    local A = res.A or inp.A
    -- PT2_DBL_SO_POS_BAN: a banned point is not safe either (no new ban
    -- here: the shadow does not drive the take)
    if C.PT2_DBL_SO_POS_BAN and M.so_banned(state, world, A, b.cx, b.cy, now or 0) then
      e.safe = false
      e.so_blocked = true
    elseif not M.so_check(world, A, floor(b.cx), floor(b.cy), M.plan_aim(inp, b.aim_idx), now,
                          "dbl", inp.A, b.cx, b.cy, b.aim_idx) then
      e.safe = false
      e.so_blocked = true
    end
  end
  -- PT2_DBL_CLOSE_PENALTY: the standoff point (squares; integer = the
  -- square's edge, so a pill's centre is mx + 0.5)
  if b.cx and b.cy then e.so = { b.cx, b.cy } end
  e.have, e.need = b.have or 0, b.need or 0
  for _, s in ipairs(b.plan or {}) do
    if s.kind == "wall" then e.walls = e.walls + 1
    elseif s.kind == "pill" then e.pills = e.pills + 1 end
  end
  e.trees_need = e.walls * (C.WALL_SHIELD_BUILD_COST or 2)
  -- PT2_BLOCKER_MARK: the plan's blocker pill squares (packed my*256+mx),
  -- as to_scan_result reads them: an ally pill on a ray that reaches the
  -- tank, and a square where the plan places a pill. attack.take_blocker_tiles
  -- marks them while this plan prices the best pool-6 row.
  local blk, seen = nil, {}
  for _, r in ipairs(b.rays or {}) do
    if r.hit == "tank" then
      for k = 1, r.n_block or 0 do
        local bl = r.block[k]
        if bl.kind == "ally_pill" and not seen[bl.sq] then
          seen[bl.sq] = true
          blk = blk or {}
          blk[#blk + 1] = bl.sq
        end
      end
    end
  end
  for _, s in ipairs(b.plan or {}) do
    local sq = s.kind == "pill" and s.mx and s.my and (s.my * 256 + s.mx)
    if sq and not seen[sq] then
      seen[sq] = true
      blk = blk or {}
      blk[#blk + 1] = sq
    end
  end
  e.blk = blk
  -- the chain's pills, the target first (an unsafe chain too: the entry
  -- goes stale when one of them changes)
  local ids = inp.ids or {}
  for _, p in ipairs(b.chain or {}) do
    local pid = ids[p]
    if pid and pid ~= id then
      e.ids[#e.ids + 1] = pid
      e.hp[#e.hp + 1] = p.health or 0
      e.owner[#e.owner + 1] = p.owner
      e.pos[#e.pos + 1] = { p.mx, p.my }
    end
  end
  return e
end
M._fill_entry = fill_entry

-- PT2_DBL_CLOSE_PENALTY (Andrew 2026-12-12): the closeness penalty for
-- entry e's chain price: K x max(0, (R - d) / R), K = PT2_DBL_CLOSE_K,
-- R = PILL_FIRE_RANGE, d = squares from the standoff point to the
-- nearest live chain pill's centre. Returns pen, d (0, nil when the entry
-- has no standoff point or no live chain pill).
function M.close_pen(world, e)
  local so = e and e.so
  if not so then return 0, nil end
  local best
  for _, pid in ipairs(e.ids or {}) do
    local p = world.pills and world.pills[pid]
    if p and (p.health or 0) > 0 and not p.in_tank and not p.carrier then
      local dx, dy = p.mx + 0.5 - so[1], p.my + 0.5 - so[2]
      local d = math.sqrt(dx * dx + dy * dy)
      if not best or d < best then best = d end
    end
  end
  if not best then return 0, nil end
  local R = C.PILL_FIRE_RANGE or 8
  local f = (R - best) / R
  if f < 0 then f = 0 end
  return (C.PT2_DBL_CLOSE_K or 0) * f, best
end

-- The shadow run in one go. Returns the entry (always, a no-chain answer too).
local function run(state, world, info, id, pill, now)
  local V2 = require("pt2_eval")
  -- debug profile (C.PT2_PROF_LOG, PT2_DBL_PROF line): the parts of one run, in us
  local G = BRAIN_DEBUG_MODE and C.PT2_PROF_LOG and rawget(_G, "gh_pt2_old")
  local prof = G and G.prof_take and {}
  if prof then G.prof(true); G.prof_take() end
  local t0 = prof and clock_us()
  local inp = make_inp(state, world, info, pill, now)
  local PA = package.loaded["pt2_attack"]
  if prof then prof.build_inp = clock_us() - t0; prof.world_inp = PA and PA.prof_world_us or 0 end
  local e = new_entry(info, id, pill, now)
  if not inp then return e end
  e.la = inp.low_arm_cover or false   -- PT2_LOW_ARMOUR_COVER (stale_why)
  local t1 = prof and clock_us()
  local res = V2.evaluate_group(inp)
  if prof then
    prof.group = clock_us() - t1
    prof.c = G.prof_take()
    M.last_prof = prof
  end
  return fill_entry(e, res, inp, id, world, now, state)
end

-- ── PT2_DBL_SPLIT: one shadow run as a job of parts over ticks ──────────
-- Part 1 builds the inputs (a snapshot: the pill list, our tank, armour,
-- anger and banned angles at the start tick) and runs v2 on the target;
-- each later part runs v2 with one more pill of the group as A
-- (pilltake_v2_old.group_step). One part = one whole v2 evaluate. The parts are
-- spread evenly over dbl_spread ticks (PT2_DBL_SPREAD_TICKS): part k of n
-- (k from 0) is due on tick t0 + floor(k * spread / n). A due part also
-- waits while this think so far plus its estimated cost would reach the
-- tick target (the safety net); it runs on a later tick. The job is dropped
-- when a pill of the snapshot changes (health, owner, square, carried),
-- when the entry would be dropped (stale_why: our carried pills or trees),
-- when a wall square changes in pill range of the group (M.on_tile), on a
-- budget kill, or when it is not done in dbl_split ticks
-- (PT2_DBL_SPLIT_MAX_TICKS); a dropped pill gets a new job on a later
-- pool-6 visit. The terrain memory and the Dijkstra travel costs are read
-- live, as the one-go run reads them.
local function snap_pills(inp)
  local sn = {}
  for i, p in ipairs(inp.pills) do
    sn[i] = { p, p.health or 0, p.owner, p.mx, p.my, p.in_tank and true or false }
  end
  return sn
end

local function job_why(job, world, info, now)
  if job.dead then return job.dead end
  local w = stale_why(job.e, world, info, now, job.state)
  if w then return w end
  for _, r in ipairs(job.snap) do
    local p = r[1]
    if (p.health or 0) ~= r[2] or p.owner ~= r[3] or p.mx ~= r[4] or p.my ~= r[5]
       or (p.in_tank and true or false) ~= r[6] then
      return "pill"
    end
  end
  -- PT2_SLICE_BY_TIME: no tick cap; the stale rules alone end a job
  if not by_time() and now - job.t0 >= tier_val(job.state, "dbl_split", "PT2_DBL_SPLIT_MAX_TICKS", 10) then
    return "cap"
  end
  return nil
end

-- Cache study (log only, PT2_DBL_STDERR_LOG): hashes of a job's inputs at
-- its start. The area is the box of the target (and of the group pills
-- when the group list is known; at the start it is not), 10 squares out
-- on each side. sig_t: the terrain types in the area (read
-- with U.ttype_peek, which primes nothing); sig_p: each pill in the area
-- (id, health, owner, carried); sig_a: the anger now of each pill in the
-- area, to 0.001; nban: the banned angles still in force on the group
-- pills. tank: our tank's square.
local function h32(h, v)
  return (h * 31 + v) % 4294967296
end
local function job_sig(state, info, inp, g, now)
  local U = require("util")
  local PA = package.loaded["pt2_attack"]
  local list = { inp.A }
  for _, p in ipairs((g and g.list) or {}) do list[#list + 1] = p end
  local x0, y0, x1, y1 = 255, 255, 0, 0
  for _, p in ipairs(list) do
    if p.mx < x0 then x0 = p.mx end
    if p.my < y0 then y0 = p.my end
    if p.mx > x1 then x1 = p.mx end
    if p.my > y1 then y1 = p.my end
  end
  x0, y0 = math.max(0, x0 - 10), math.max(0, y0 - 10)
  x1, y1 = math.min(255, x1 + 10), math.min(255, y1 + 10)
  local ht = 17
  for y = y0, y1 do
    for x = x0, x1 do ht = h32(ht, U.ttype_peek(x, y) + 1) end
  end
  local hp, ha = 17, 17
  for _, p in ipairs(inp.pills or {}) do
    if p.mx >= x0 and p.mx <= x1 and p.my >= y0 and p.my <= y1 then
      local ow = p.owner == "hostile" and 1 or p.owner == "neutral" and 2 or p.owner == "friendly" and 3 or 4
      hp = h32(hp, (p.my * 256 + p.mx) * 1009 + (p.health or 0) * 101 + ow * 7 + (p.in_tank and 1 or 0))
      local a = PA and PA.anger_now(p, now) or 0
      ha = h32(ha, (p.my * 256 + p.mx) * 1009 + floor(a * 1000 + 0.5))
    end
  end
  local nban = 0
  local bp = state.banned_pill_angles
  if bp then
    for _, p in ipairs(list) do
      local bans = bp[p.my * 256 + p.mx]
      if bans then for _, exp in pairs(bans) do if now < exp then nban = nban + 1 end end end
    end
  end
  return string.format(" sig_t=%08x sig_p=%08x sig_a=%08x nban=%d area=%d,%d,%d,%d tank=%d,%d gpills=%d",
    ht % 4294967296, hp % 4294967296, ha % 4294967296, nban, x0, y0, x1, y1,
    floor((info.tankx or 0) / 256), floor((info.tanky or 0) / 256), #list)
end

-- The cost of the next part in ms: the EWMA of our parts. Before our first
-- part: the last real v2 run of a take (state._pt2_v2_last_us), else 0.
-- PT2_DBL_KILL_SAMPLE: after a killed part the kill's cost (settle_kill)
-- holds until a real take measures v2 again (state._pt2_v2_last_us is
-- new); that measure is then the estimate, as before the first part.
local function est_part_ms(s, state)
  local kv = s.est_kill
  if kv ~= nil then
    local seed = state._pt2_v2_last_us
    if not seed or seed == kv then return s.est_part_ms end
    s.est_kill = nil
    s.est_part_ms = seed / 1000
    return s.est_part_ms
  end
  if s.n_parts > 0 then return s.est_part_ms end
  local seed = state._pt2_v2_last_us
  return seed and seed / 1000 or 0
end
M._est_part_ms = est_part_ms

-- A part whose think was killed never returned (the kill lands at the
-- next Lua line after the part's C work, and it rises again on each line
-- to the think's top): it left s.part_open set. The next think, here,
-- counts the kill, drops the job and its v2 cache and C job (half made:
-- no later part may use them), and with PT2_DBL_KILL_SAMPLE charges the
-- part estimate the kill's cost, max(estimate, target x
-- CAPACITY_KILLED_COST_MULT), as the capacity tiers charge a killed think.
-- So may_part starts no part again until that cost fits.
local function settle_kill(s, state, now)
  local job = s.part_open
  if not job then return end
  s.part_open = nil
  -- only a kill gets past job_part's pcall and its clear of part_open
  local br = _G.brain
  s.n_kill = s.n_kill + 1
  job.kills = (job.kills or 0) + 1
  local kp = (s.kills_by_id[job.id] or 0) + 1
  s.kills_by_id[job.id] = kp
  if s.job == job then
    s.job = nil
    s.n_drop = s.n_drop + 1
  end
  if job.g then require("pt2_eval").group_abort(job.g) end
  -- PT2_SLICE_BY_TIME: the kill grows the margin (the estimate below is
  -- kept for the logs only; it decides no start in time mode)
  if by_time() then M.time_kill(state) end
  local tgt = br and br.targetMs or 0
  if C.PT2_DBL_KILL_SAMPLE and tgt > 0 then
    local est = est_part_ms(s, state)
    local k = tgt * (C.CAPACITY_KILLED_COST_MULT or 1.5)
    if k > est then est = k end
    s.est_part_ms = est
    s.est_kill = state._pt2_v2_last_us or false
  end
  if (BRAIN_DEBUG_MODE or C.PT2_DBL_STDERR_LOG) then
    logline(string.format("PT2_DBL_KILL p=%s t=%d pill#%s kt=%d parts=%d/%d ticks=%d job_kills=%d pill_kills=%d kills=%d tgt_ms=%.2f est_part_ms=%.2f",
      tostring(s.pn), now, tostring(job.id), job.part_tick or -1, job.n, job.total or 0,
      now - job.t0, job.kills, kp, s.n_kill, tgt, s.est_part_ms))
  end
end
M._settle_kill = settle_kill

-- The safety net: this think so far (state._think_t0_us, from Brain.think)
-- plus the part's estimated cost must stay under the tick target. No
-- target published: no limit.
local function may_part(s, state, new_part)
  -- PT2_SLICE_BY_TIME: only the free time to the deadline decides
  if by_time() then return M.time_free_ok(state, s.site or "dbl", new_part) end
  local br = _G.brain
  local tgt = br and br.targetMs or 0
  if tgt <= 0 then return true end
  local t0 = state._think_t0_us
  local so_far = t0 and (clock_us() - t0) / 1000 or 0
  -- PT2_DBL_PART_LEAVE_REST: leave room for the rest of the think too.
  local rest = C.PT2_DBL_PART_LEAVE_REST and s.rest_ms or 0
  return so_far + est_part_ms(s, state) + rest < tgt
end

-- PT2_DBL_PART_LEAVE_REST: the rest-of-think account. mark() at the shadow
-- pump (each tick the pool queue runs), parts add their us, and
-- note_think_end() at the main think exit takes the time since the mark,
-- minus this tick's parts, into the EWMA s.rest_ms. A killed think never
-- reaches the exit and gives no sample.
local function rest_mark(s, now)
  s.rest_mark_tick, s.rest_mark_us, s.rest_part_us = now, clock_us(), 0
end

function M.note_think_end(state, now)
  local s = state and state._pt2_dbl
  if not s or s.rest_mark_tick ~= now then return end
  s.rest_mark_tick = nil
  local ms = (clock_us() - s.rest_mark_us - (s.rest_part_us or 0)) / 1000
  if ms < 0 then ms = 0 end
  local a = C.CAPACITY_EWMA_ALPHA or 0.2
  s.rest_ms = s.rest_ms and (s.rest_ms * (1 - a) + ms * a) or ms
end

-- Is the job's next part due on tick now? Part k of n is due on tick
-- t0 + floor(k * spread / n). Before part 1 has run, n is not known.
local function part_due(job, now)
  if not job.total then return true end
  if job.n >= job.total then return false end
  local spread = tier_val(job.state, "dbl_spread", "PT2_DBL_SPREAD_TICKS", 5)
  return now - job.t0 >= floor(job.n * spread / job.total)
end
M._part_due = part_due

-- PT2_DBL_PART_SLICE_TICKS: is a part of this job sliced? Only an
-- evaluator with a slicer (pilltake_v2) is sliced.
local function slice_ticks(job)
  -- PT2_SLICE_BY_TIME: every part is sliced (by time; 64 = the slice
  -- record's size, not a stop rule)
  local n = by_time() and 64 or (C.PT2_DBL_PART_SLICE_TICKS or 0)
  if n <= 0 or coroutine == nil then return 0 end
  local g = job.g
  if not (g and g.ev and g.ev.slicer) then return 0 end
  return n
end

-- One call of a part. Sliced: the part runs in a coroutine and the
-- slicer (pilltake_v2.slicer, fixed work units, no timers) yields when
-- the part's work for this tick is used; the next call resumes it.
-- Returns ok, done, yielded.
local function part_call(job, V2)
  local n = slice_ticks(job)
  if n <= 0 and not job.co then
    local ok, done = pcall(V2.group_step, job.g)
    return ok, done, false
  end
  if not job.co then
    local g = job.g
    job.co = coroutine.create(function() return V2.group_step(g) end)
    local bt = by_time()
    local sl = g.ev.slicer(job.inp, n, coroutine.yield, bt)
    job.inp.v2_slice = sl.fn
    if bt then job.slicer = sl end
    job.slices = (job.slices or 0)
  end
  -- PT2_SLICE_BY_TIME: the deadline of this resume
  local dl = nil
  if job.slicer then
    local s = job.state._pt2_dbl
    dl = M.v2_deadline(job.state, s and s.site or "dbl")
    job.inp.v2_deadline_us = dl
  end
  local tr = clock_us()
  local ok, done = coroutine.resume(job.co)
  job.slices = job.slices + 1
  if job.slicer then M.time_note(job.state, job, dl, job.slicer, clock_us() - tr) end
  if ok and coroutine.status(job.co) ~= "dead" then return true, false, true end
  job.co, job.inp.v2_slice, job.slicer = nil, nil, nil
  return ok, done, false
end

-- Run one part of the job (PT2_DBL_PART_SLICE_TICKS: one slice of it).
-- Stores the entry when the job is done.
local function job_part(s, state, job, now, world)
  local V2 = require("pt2_eval")
  local t0 = clock_us()
  -- a budget kill leaves this set (settle_kill, next think)
  s.part_open, job.part_tick = job, now
  M.v2_open(state, true)
  local ok, done, yielded = part_call(job, V2)
  M.v2_open(state, false)
  -- returned: no kill (a kill error caught by the pcall keeps it set)
  if ok or not tostring(done):find("tick_budget_exceeded", 1, true) then s.part_open = nil end
  local us = clock_us() - t0
  if s.rest_part_us then s.rest_part_us = s.rest_part_us + us end
  M.v2_add_us(state, us)
  local a = C.CAPACITY_EWMA_ALPHA or 0.2
  s.est_part_ms = (s.n_parts == 0) and us / 1000 or s.est_part_ms * (1 - a) + (us / 1000) * a
  s.n_parts = s.n_parts + 1
  s.part_us_sum = s.part_us_sum + us
  if us > s.part_us_max then s.part_us_max = us end
  if us > 2000 then s.n_big, s.big_us_sum = s.n_big + 1, s.big_us_sum + us end  -- log only
  job.us = job.us + us
  if yielded then job.slice_tick = now; return end   -- the part goes on next tick
  job.n = job.n + 1
  if not ok then
    s.job = nil
    local msg = tostring(done)
    if msg:find("tick_budget_exceeded", 1, true) then error(done, 0) end
    -- PT2_SPLIT_STATE_DROP: the map changed under a lazy point: drop the
    -- job (its C job too); the next get opens it again
    if C.PT2_SPLIT_STATE_DROP and msg:find("gh_pt2_v2: STATE", 1, true) then
      if job.g then V2.group_abort(job.g) end
      s.n_drop = s.n_drop + 1
      s.n_drop_state = (s.n_drop_state or 0) + 1
      logline(string.format("PT2_DBL_DROP p=%s t=%d pill#%s why=state parts=%d/%d ticks=%d us=%d | %s",
        tostring(s.pn), now, tostring(job.id), job.n, job.total or 0, now - job.t0, job.us, msg))
      return
    end
    print("[pt2_dbl] shadow part error: " .. msg)
    return
  end
  if not job.total then job.total = job.n + V2.group_parts_left(job.g) end
  if not done then return end
  s.job = nil
  local e = fill_entry(job.e, job.g.res, job.inp, job.id, world, now, state)
  s.by_id[job.id] = e
  s.n_runs = s.n_runs + 1
  s.run_us_sum = s.run_us_sum + job.us
  if job.us > s.run_us_max then s.run_us_max = job.us end
  local ticks = now - job.t0 + 1
  s.job_ticks[ticks] = (s.job_ticks[ticks] or 0) + 1
  if (BRAIN_DEBUG_MODE or C.PT2_DBL_STDERR_LOG) then
    local br = _G.brain
    local line = string.format("PT2_DBL_RUN p=%s t=%d pill#%s chain=%s safe=%s kills=%d have=%d need=%d pills=%d/%d walls=%d trees=%d/%d us=%d parts=%d ticks=%d last_ms=%.2f tgt_ms=%.2f est_part_ms=%.2f",
      tostring(s.pn), now, tostring(job.id), table.concat(e.ids, "-"), tostring(e.safe), e.kills, e.have, e.need,
      e.pills, e.carried, e.walls, e.trees, e.trees_need, job.us, job.n, ticks,
      br and br.lastThinkMs or 0, br and br.targetMs or 0, s.est_part_ms)
    if job.slices then line = line .. string.format(" slices=%d", job.slices) end
    if job.sig then line = line .. string.format(" t0=%d", job.t0) .. job.sig end
    if by_time() then line = line .. M.time_fields(state, job) end
    logline(line)
  end
end

-- PT2_DBL_SPLIT: run the open job's due parts. goals.lua calls it once per
-- tick before the pool queue.
function M.pump(state, world, info, now)
  if not on() or not C.PT2_DBL_SPLIT then return end
  local s = state and state._pt2_dbl
  if s then settle_kill(s, state, now) end
  if s and C.PT2_DBL_PART_LEAVE_REST then rest_mark(s, now) end
  -- PT2_SLICE_BY_TIME: the "dbl" site's rest mark (PT2_DBL_PUMP_AT_END:
  -- made at the old place, M.mark_site)
  if state and by_time() and not (s and s.site == "end") then M.time_mark(state, "dbl", now) end
  local job = s and s.job
  if not job then return end
  s.pn = info.player_number
  local t0 = clock_us()
  local why = job_why(job, world, info, now)
  if why then
    s.job = nil
    s.n_drop = s.n_drop + 1
    if why == "cap" then s.n_drop_cap = s.n_drop_cap + 1 end
    if (BRAIN_DEBUG_MODE or C.PT2_DBL_STDERR_LOG) then
      local line = string.format("PT2_DBL_DROP p=%s t=%d pill#%s why=%s parts=%d/%d ticks=%d us=%d",
        tostring(s.pn), now, tostring(job.id), why, job.n, job.total or 0, now - job.t0, job.us)
      logline(line)
    end
  else
    -- PT2_DBL_PART_SLICE_TICKS: a part that yielded on an earlier tick
    -- goes on first (it is due: it started); a part that yields ends this
    -- tick's work.
    while s.job == job and (job.co and job.slice_tick ~= now or not job.co and part_due(job, now)) do
      -- PT2_SPLIT_FIRST: a split take run open on this tick
      -- (pt2_attack.split_step) goes first; no new shadow part before it.
      -- The pump at the think's end ("end") runs after the split: it
      -- may start a part in the time left, under the start rule.
      if C.PT2_SPLIT_FIRST and s.site ~= "end" and not job.co and state._pt2_split_open == now then
        s.n_split_first = (s.n_split_first or 0) + 1
        break
      end
      if not may_part(s, state, not job.co) then s.n_wait = s.n_wait + 1; break end
      job_part(s, state, job, now, world)
      if job.co then break end
    end
  end
  M.charge(state, now, clock_us() - t0)
end

-- PT2_DBL_PUMP_AT_END (with PT2_DBL_SPLIT and PT2_SLICE_BY_TIME): is the
-- pump at the think's end?
function M.pump_at_end()
  return C.PT2_DBL_PUMP_AT_END and C.PT2_DBL_SPLIT and by_time() and true or false
end

-- PT2_DBL_PUMP_AT_END: the old pump place (goals.step_eval_queue) keeps
-- the "dbl" rest mark only.
function M.mark_site(state, now)
  if not on() then return end
  if state and by_time() then M.time_mark(state, "dbl", now) end
end

-- PT2_DBL_PUMP_AT_END: the pump at the think's end, with the "end"
-- deadline (no rest after it). A job that ends here is read next think.
function M.pump_end(state, world, info, now)
  local s = state and state._pt2_dbl
  if not s then return end
  s.site = "end"
  local ok, err = pcall(M.pump, state, world, info, now)
  s.site = nil
  if not ok then error(err, 0) end
  -- PT2_REST_TAIL: the tail sample's mark (M.time_tail_end)
  if C.PT2_REST_TAIL and C.PT2_SLICE_REAL_DEADLINE then
    local t = state._v2_time
    if t then t.tail_mark_us, t.tail_mark_tick = clock_us(), now end
  end
end

-- PT2_REST_TAIL: Brain.think's last line before its return: the Lua time
-- since the end pump's exit, into the high mark rest_hi.tail.
function M.time_tail_end(state, now)
  local t = state and state._v2_time
  if not t or not t.tail_mark_us or t.tail_mark_tick ~= now then return end
  local ms = (clock_us() - t.tail_mark_us) / 1000
  t.tail_mark_us = nil
  if ms < 0 then ms = 0 end
  local hi = (t.rest_hi.tail or 0) * (1 - (C.PT2_REST_HI_DECAY or 0))
  t.rest_hi.tail = ms > hi and ms or hi
end

-- PT2_DBL_SPLIT: open a job on pill id and run its first part. Returns the
-- entry when the job is done at once, else nil.
-- PT2_DBL_PUMP_AT_END: the first part waits for the pump at the think's
-- end (only the inputs, part 0, run here).
local function start_job(s, state, world, info, id, pill, now)
  local V2 = require("pt2_eval")
  local t0 = clock_us()
  local inp = make_inp(state, world, info, pill, now)
  local e = new_entry(info, id, pill, now)
  if not inp then s.by_id[id] = e; return e end
  e.la = inp.low_arm_cover or false   -- PT2_LOW_ARMOUR_COVER (stale_why)
  local job = { id = id, state = state, t0 = now, e = e, inp = inp, snap = snap_pills(inp),
                g = V2.group_begin(inp), us = clock_us() - t0, n = 0, total = nil }
  if (C.PT2_DBL_STDERR_LOG) then job.sig = job_sig(state, info, inp, job.g, now) end
  s.job = job
  s.n_jobs = s.n_jobs + 1
  -- PT2_SLICE_BY_TIME: part 0 (the inputs) has its cost logged, and the
  -- first part gets the start rule too (else the pump runs it later)
  if by_time() then
    job.us0 = job.us
    M.v2_add_us(state, job.us)
    if not may_part(s, state, true) then s.n_wait = s.n_wait + 1; return nil end
    if M.pump_at_end() then return nil end
    -- PT2_SPLIT_FIRST: no new shadow part while a split run is open
    if C.PT2_SPLIT_FIRST and state._pt2_split_open == now then
      s.n_split_first = (s.n_split_first or 0) + 1
      return nil
    end
  end
  job_part(s, state, job, now, world)
  if s.by_id[id] == e then return e end
  return nil
end

-- The run cost may_run checks, in ms. After our first run: the EWMA of our
-- runs. Before it: the last real v2 run of a take (pt2_attack writes
-- state._pt2_v2_last_us), else the last think's own ms, so the first run
-- waits for a tick that used under half the target.
local function est_ms(s, state, last)
  if s.n_runs > 0 then return s.est_ms end
  local seed = state._pt2_v2_last_us
  if seed then return seed / 1000 end
  return last
end
M._est_ms = est_ms

-- May a shadow run go this tick? One per PT2_DBL_EVALS_PER_TICK, never on a
-- tick with no measured last think (the first tick of a round), and the last
-- think plus the run cost under the tick target.
local function may_run(s, state, now)
  if s.runs_tick ~= now then s.runs_tick, s.runs = now, 0 end
  if s.runs >= tier_val(state, "dbl_evals", "PT2_DBL_EVALS_PER_TICK", 1) then return false end
  local br = _G.brain
  local last, tgt = br and br.lastThinkMs or 0, br and br.targetMs or 0
  if tgt > 0 then
    if last <= 0 then return false end
    if last + est_ms(s, state, last) >= tgt then return false end
  end
  return true
end

-- The cached answer for pill id, fresh, or nil. Runs v2 when the entry is
-- missing or stale and this tick allows a run.
-- PT2_DBL_SPLIT: a new run is a job of parts (M.pump runs the rest); the
-- answer is there on a later call, once the job is done.
-- PT2_DBL_CAN_WIN_EXCLUDE: the cached entry on pill id when it is fresh,
-- or nil. Starts no run and drops no entry (M.get does that).
function M.peek(state, world, info, id, now)
  local s = state._pt2_dbl
  local e = s and s.by_id[id]
  if not e or stale_why(e, world, info, now, state) then return nil end
  if C.PT2_DBL_NO_CROSS_INFLUENCE and entry_cross(world, e, state) then return nil end
  return e
end

-- PT2_DBL_CAN_WIN_EXCLUDE: the chain ("13-12") of pill id's last finished
-- entry when it qualified, or nil. Set by the pool-6 row (goals.lua).
function M.note_q(state, id, chain)
  local s = store(state)
  s.last_q = s.last_q or {}
  s.last_q[id] = chain
end
function M.last_q(state, id)
  local s = state._pt2_dbl
  return s and s.last_q and s.last_q[id] or nil
end

function M.get(state, world, info, id, pill, now)
  if not on() or not live_enemy(pill) then return nil end
  local s = store(state)
  s.pn = info.player_number
  settle_kill(s, state, now)
  local e = s.by_id[id]
  local why = e and stale_why(e, world, info, now, state)
  if why then
    -- cache study (log only): why the entry went, and its age
    if (C.PT2_DBL_STDERR_LOG) then
      logline(string.format("PT2_DBL_STALE p=%s t=%d pill#%s why=%s age=%d",
        tostring(s.pn), now, tostring(id), why, now - e.tick))
    end
    s.n_stale = s.n_stale + 1
    s.stale_why[why] = (s.stale_why[why] or 0) + 1
    s.by_id[id] = nil
    e = nil
  end
  -- PT2_DBL_NO_CROSS_INFLUENCE: a chain pill across the front now drops
  -- the entry; a barred target gets no shadow run (its chains are off)
  if e then
    local xid, xinf, xbp = entry_cross(world, e, state)
    if xid then
      s.by_id[id] = nil
      skip_log(state, now, id, table.concat(e.ids, "-"), xid, xinf, xbp)
      e = nil
    end
  end
  if e then return e end
  if C.PT2_DBL_NO_CROSS_INFLUENCE then
    local bar, inf, _, _, bp = cross_bar(world, pill, state)
    if bar then
      s.cross = s.cross or {}
      s.cross[id] = { pid = id, inf = inf, bp = bp }
      local ch = { tostring(id) }
      for _, pid in ipairs(partner_ids(world, pill)) do if pid ~= id then ch[#ch + 1] = tostring(pid) end end
      skip_log(state, now, id, table.concat(ch, "-"), id, inf, bp)
      return nil
    end
    -- a partner across the front: the run goes on without it (build_inp's
    -- chain_skip); noted for the row text when no other chain qualifies
    local xid, xinf, xbp
    for _, pid in ipairs(partner_ids(world, pill)) do
      local b, pinf, _, _, pbp = cross_bar(world, world.pills[pid], state)
      if b then xid, xinf, xbp = pid, pinf, pbp; break end
    end
    if xid then
      s.cross = s.cross or {}
      s.cross[id] = { pid = xid, inf = xinf, bp = xbp }
    elseif s.cross then
      s.cross[id] = nil
    end
  end
  if not M.has_partner(world, pill) then return nil end
  if C.PT2_DBL_SPLIT then
    if s.job then return nil end   -- one job at a time
    if not may_part(s, state, true) then return nil end
    return start_job(s, state, world, info, id, pill, now)
  end
  if not may_run(s, state, now) then return nil end
  s.runs = s.runs + 1
  local t0 = clock_us()
  local ok, r = pcall(run, state, world, info, id, pill, now)
  local us = clock_us() - t0
  local a = C.CAPACITY_EWMA_ALPHA or 0.2
  -- the first run is the EWMA's start, not a blend with 0
  s.est_ms = (s.n_runs == 0) and us / 1000 or s.est_ms * (1 - a) + (us / 1000) * a
  s.n_runs = s.n_runs + 1
  s.run_us_sum = s.run_us_sum + us
  if us > s.run_us_max then s.run_us_max = us end
  if not ok then
    local msg = tostring(r)
    if msg:find("tick_budget_exceeded", 1, true) then error(r, 0) end
    print("[pt2_dbl] shadow run error: " .. msg)
    return nil
  end
  s.by_id[id] = r
  local pf = M.last_prof
  M.last_prof = nil
  if BRAIN_DEBUG_MODE and pf then
    -- one line per run: Lua parts, then every C part as name=n/us
    local parts = {}
    for k, v in pairs(pf.c or {}) do parts[#parts + 1] = string.format("%s=%d/%.0f", k, v.n, v.us) end
    table.sort(parts)
    print2(string.format("PT2_DBL_PROF t=%d pill#%s us=%d build_inp=%.0f world_inp=%.0f group=%.0f %s",
      now, tostring(id), us, pf.build_inp or 0, pf.world_inp or 0, pf.group or 0, table.concat(parts, " ")))
  end
  if BRAIN_DEBUG_MODE then
    local br = _G.brain
    print2(string.format("PT2_DBL_RUN p=%s t=%d pill#%s chain=%s safe=%s kills=%d have=%d need=%d pills=%d/%d walls=%d trees=%d/%d us=%d last_ms=%.2f tgt_ms=%.2f est_ms=%.2f",
      tostring(s.pn), now, tostring(id), table.concat(r.ids, "-"), tostring(r.safe), r.kills, r.have, r.need,
      r.pills, r.carried, r.walls, r.trees, r.trees_need, us,
      br and br.lastThinkMs or 0, br and br.targetMs or 0, s.est_ms))
  end
  return r
end

-- CPU account: us this feature added on tick now (shadow runs, the
-- double-take diff sweep). Debug builds (or PT2_DBL_STDERR_LOG, plain
-- print) log PT2_DBL_CPU every 500 ticks:
-- mean us per tick since the first charge, and the dearest tick.
function M.charge(state, now, us)
  local s = store(state)
  if not s.t_first then s.t_first, s.t_log = now, now end
  if s.t_cur ~= now then
    if s.us_cur > s.us_tick_max then s.us_tick_max = s.us_cur end
    s.t_cur, s.us_cur = now, 0
  end
  s.us_cur = s.us_cur + us
  s.us_sum = s.us_sum + us
  if (BRAIN_DEBUG_MODE or C.PT2_DBL_STDERR_LOG) and now - s.t_log >= 500 then
    s.t_log = now
    local ticks = math.max(1, now - s.t_first + 1)
    -- ticks per finished job: mean and p90
    local nj, sj, p90 = 0, 0, 0
    for t, n in pairs(s.job_ticks) do nj, sj = nj + n, sj + t * n end
    if nj > 0 then
      local acc = 0
      for t = 1, 1000 do
        acc = acc + (s.job_ticks[t] or 0)
        if acc >= 0.9 * nj then p90 = t; break end
      end
    end
    local line = string.format("PT2_DBL_CPU p=%s t=%d ticks=%d runs=%d run_mean_us=%.0f run_max_us=%d mean_us_per_tick=%.1f max_tick_us=%d jobs=%d drops=%d parts=%d part_mean_us=%.0f part_max_us=%d",
      tostring(s.pn), now, ticks, s.n_runs, s.n_runs > 0 and s.run_us_sum / s.n_runs or 0, s.run_us_max,
      s.us_sum / ticks, math.max(s.us_tick_max, s.us_cur), s.n_jobs, s.n_drop, s.n_parts,
      s.n_parts > 0 and s.part_us_sum / s.n_parts or 0, s.part_us_max)
      .. string.format(" drops_cap=%d waits=%d big2ms=%d big_mean_us=%.0f job_ticks_mean=%.2f job_ticks_p90=%d est_part_ms=%.2f rest_ms=%.2f kills=%d",
      s.n_drop_cap, s.n_wait, s.n_big, s.n_big > 0 and s.big_us_sum / s.n_big or 0,
      nj > 0 and sj / nj or 0, p90, s.est_part_ms, s.rest_ms or 0, s.n_kill or 0)
      .. string.format(" stale=%d stale_age=%d stale_carried=%d stale_trees=%d stale_pill=%d",
      s.n_stale or 0, (s.stale_why or {}).age or 0, (s.stale_why or {}).carried or 0,
      (s.stale_why or {}).trees or 0, (s.stale_why or {}).pill or 0)
      .. string.format(" split_first=%d", s.n_split_first or 0)
    logline(line)
  end
end

-- The row condition: v2's plan is safe (every ray covered once the plan's
-- blockers stand), kills at least two pills, and we hold what the plan
-- uses now: the carried pills it drops and the trees for its walls.
-- A's standing cover (have/need) is not checked: the plan's blockers are
-- what make the take real. Returns true, or false and the reason.
-- PT2_DBL_NEED_BUILDER: info (optional) is this tick's info. With our
-- builder dead (LGM_DEAD) a plan that builds a blocker (walls > 0, or a
-- carried pill to place: pills > 0) does not qualify: the build cannot
-- happen. A plan on blockers already standing still qualifies.
function M.qualifies(e, info)
  if not e then return false, "none" end
  if not e.safe then return false, "unsafe" end
  if e.kills < 2 or #e.ids < 2 then return false, "kills" end
  if e.pills > e.carried then return false, "pills" end
  if e.trees < e.trees_need then return false, "trees" end
  if C.PT2_DBL_NEED_BUILDER and info and info.man_status == C.LGM_DEAD
     and ((e.walls or 0) > 0 or (e.pills or 0) > 0) then
    return false, "no_builder_build_needed"
  end
  -- PT2_DBL_MIN_ARMOUR_GATE: below the risky armour floor, no double take
  if info and not M.armour_ok(info) then return false, "armour" end
  return true
end

-- PT2_DBL_MIN_ARMOUR_GATE (constants.lua): may we choose a double take at
-- our armour now? True when the knob is off, or armour >= the existing
-- ATTACK_PILL_RISKY_ARMOUR floor (read live: difficulty presets move it).
-- Also returns our armour and the floor, for the log.
function M.armour_ok(info)
  local need = C.ATTACK_PILL_RISKY_ARMOUR
  if not C.PT2_DBL_MIN_ARMOUR_GATE or not need then return true end
  local arm = (info and info.armour) or 0
  return arm >= need, arm, need
end

-- pt2_attack.build_inp: the gate for the real take and the shadow run.
-- With chains on and armour under the floor, the take plans no chain
-- (inp.chains = false; Lua and C evaluators both read it). The real goal
-- (goal.kind set) latches the answer at its first plan (goal._dbl_arm_ok),
-- so a double take chosen at good armour is not dropped when armour falls
-- mid-run, and a gated take stays single. The shadow run (goal {}) asks
-- each time. Log PT2_DBL_ARMOUR_GATE, once per goal or 50 ticks.
function M.armour_inp(state, goal, info, inp, now)
  if not C.PT2_DBL_MIN_ARMOUR_GATE or not inp or not inp.chains then return end
  local real = goal and goal.kind ~= nil
  local ok = nil
  if real then ok = goal._dbl_arm_ok end
  local arm, need
  if ok == nil then
    ok, arm, need = M.armour_ok(info)
    if real then goal._dbl_arm_ok = ok end
  end
  if ok then return end
  inp.chains = false
  if not BRAIN_DEBUG_MODE then return end
  arm = arm or (info and info.armour) or 0
  need = need or C.ATTACK_PILL_RISKY_ARMOUR
  local aid = inp.ids and inp.A and inp.ids[inp.A]
  local s = state and state._pt2_dbl
  local key = (real and "goal" or "shadow") .. ":" .. tostring(aid)
  local lg = s and s.arm_log
  if s and not lg then lg = {}; s.arm_log = lg end
  local last = lg and lg[key]
  if real and goal._dbl_arm_logged then return end
  if not real and last and (now or 0) - last < 50 then return end
  if real then goal._dbl_arm_logged = true end
  if lg then lg[key] = now or 0 end
  print2(string.format("PT2_DBL_ARMOUR_GATE t=%d pill#%s src=%s armour=%d need=%s -> no double take (single take only)",
    now or 0, tostring(aid), real and "goal" or "shadow", arm, tostring(need)))
end

-- BLITZ_NO_DOUBLE_TAKE (2026-11-22): is the attack_pill goal g under a
-- double-take plan? A double take needs the pills to shoot in set
-- directions. Other tanks at the pill pull its fire away and break the
-- plan, so such a take is never a blitz. Two signs, either one is enough:
--   "plan"    the take's own v2 plan kills 2 or more pills (goal._pt2,
--             set by pt2_attack.finish only for a safe plan);
--   "shadow"  this bot's own double-take cache has a fresh entry on the
--             pill that qualifies (M.qualifies: safe, 2+ kills, the pills
--             and trees the plan needs are on hand).
-- The answer latches on the goal (g._blitz_dbl) until the goal ends, so an
-- entry that ages out cannot turn the take back into a blitz.
-- A blitz-only bot (squad.blitz_only) attacks only in a blitz, so the rule
-- does not apply to it. Only this bot's own map memory and pills feed both
-- signs. Returns the reason or nil.
function M.no_blitz(state, g, world, info, now)
  if not C.BLITZ_NO_DOUBLE_TAKE then return nil end
  if not (g and g.kind == "attack_pill" and g.target_id) then return nil end
  if g._blitz_dbl then return g._blitz_dbl end
  if require("squad").blitz_only(state) then return nil end
  local why
  local p2 = g._pt2
  if p2 and (p2.kills or 0) >= 2 then
    why = "plan"
  else
    local s = state and state._pt2_dbl
    local e = s and s.by_id[g.target_id]
    if e and world and info and not stale_why(e, world, info, now or 0, state)
       and M.qualifies(e, info)
       -- PT2_DBL_NO_CROSS_INFLUENCE: a chain pill across the front, no sign
       and not entry_cross(world, e, state)
       -- the pool's PT2_CHAIN_CLAIM rule: a chain pill an ally claims
       -- spoils the double take (no discount, and no sign here)
       and not (C.PT2_CHAIN_CLAIM and require("pt2_claim").chain_ally_claimed(
                  state, e.ids, now or 0, info.player_number or -1)) then
      why = "shadow"
    end
  end
  if why then g._blitz_dbl = why end
  return why
end

-- PT2_DBL_NO_CROSS_INFLUENCE: the barred chain pill M.get saw last for
-- target id ({ pid, inf }), for the pool row text, or nil.
function M.cross_block(state, id)
  local s = state and state._pt2_dbl
  local x = s and s.cross and s.cross[id]
  if not x then return nil end
  return { why = "cross_influence", pid = x.pid, inf = x.inf, bp = x.bp }
end

-- Exclusions for the row: the summed contrib of the target and every other
-- chain pill (threat.pill_contrib), and the other chain pills' coverage
-- disks ({tile_key = n}). Cached in the entry; the contrib sum is built
-- again when a source table changed (threat rebuild).
function M.exclusions(e, threat)
  local pc = threat.pill_contrib or {}
  local src = {}
  for i, p in ipairs(e.pos) do src[i] = pc[p[2] * 256 + p[1]] or false end
  local same = e._src ~= nil
  if same then
    for i = 1, #src do if src[i] ~= e._src[i] then same = false; break end end
  end
  if not same then
    local sum = {}
    for i = 1, #src do
      local t = src[i]
      if t then for k, v in pairs(t) do sum[k] = (sum[k] or 0) + v end end
    end
    e._src, e._contrib, e._other = src, sum, nil
  end
  if not e._other then
    local other = {}
    for i = 2, #src do
      local t = src[i]
      if t then for k, v in pairs(t) do other[k] = (other[k] or 0) + v end end
    end
    e._other = other
  end
  if not e._cov then
    local R = C.PILL_RANGE_MAP or 9
    local R2 = R * R
    local cov = {}
    for i = 2, #e.pos do
      local px, py = e.pos[i][1], e.pos[i][2]
      for dy = -R, R do
        for dx = -R, R do
          local nx, ny = px + dx, py + dy
          if dx * dx + dy * dy <= R2 and nx >= 0 and nx < 256 and ny >= 0 and ny < 256 then
            local k = ny * 256 + nx
            cov[k] = (cov[k] or 0) + 1
          end
        end
      end
    end
    e._cov = cov
  end
  -- contrib: target + others (diff scan B, spot, travel); other: the other
  -- chain pills only; cov_excl: their coverage disks (diff scan A)
  return { contrib = e._contrib, cov_excl = e._cov }, e._other
end

-- Ids of the other chain pills as a set, for the xfire loop.
function M.other_set(e)
  if not e._set then
    local set = {}
    for i = 2, #e.ids do set[e.ids[i]] = true end
    e._set = set
  end
  return e._set
end

-- Run stats for the CPU report: runs, mean us, max us.
function M.stats(state)
  local s = state and state._pt2_dbl
  if not s or s.n_runs == 0 then return 0, 0, 0 end
  return s.n_runs, s.run_us_sum / s.n_runs, s.run_us_max
end

return M
