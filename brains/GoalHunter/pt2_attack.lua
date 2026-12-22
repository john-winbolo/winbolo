-- =========================================================================
-- pt2_attack.lua -- pill take v2 inside attack.lua's plan (2026-11-16)
--
-- One call, after_scan(), from the deferred shield scan in plan_position
-- (attack.lua), on the tick v1's shield.scan has its answer:
--
--   * master PILLTAKE_V2_EVALUATOR off, debug run, PT2_SIDE_BY_SIDE_LOG on:
--     v2 runs on the same inputs and logs one PT2_CMP line. v1's result is
--     handed back unchanged; nothing in goal, state or world is written
--     (except goal._pt2_viz while a pt2_* BrainTest layer is on, which only
--     the drawing reads).
--   * master on, the take is a protected one (goal._is_ppt) and v2 found a
--     SAFE point: v2's result replaces v1's, in the shield.scan shape, so the
--     standoff adoption, build_walls and the charge read it as they read
--     v1's. goal._pt2 keeps the chain. v2 found nothing safe: v1 stays.
--
-- Its own module so attack.lua gains no new local or upvalue.
-- =========================================================================

local C      = require("constants")
local U      = require("util")
local cpf    = require("cpathfinder")
local PC     = require("pill_cover")
local V2     = require("pt2_eval")   -- PT2_EVALUATOR: v2 or old
local shield = require("attack_shield")
local print2 = require("print2")
local PV     = require("pt2_viz")

local M = {}

-- Headless debug recordings keep the pt2_* BrainTest layers (default off,
-- so a winbolods -brain-debug run had none of them to replay).
if BRAIN_DEBUG_MODE then
  if C.PT2_RECORD_LAYERS then
    local viz = require("viz")
    for _, id in ipairs(PV.LAYERS) do viz.RECORD_ON[id] = true end
  end
end

local floor, abs, sqrt = math.floor, math.abs, math.sqrt
local clock_us = clock_us or function() return floor(os.clock() * 1e6) end

-- v1's green set (plan_position steps 2 and 3): clear-shot spots with an
-- adjusted score under 10, or else the best clear-shot spot and all within
-- 25% of it.
local function green_set(spots)
  local greens, los = {}, {}
  for _, s in ipairs(spots or {}) do
    if s.has_los then
      los[#los + 1] = s
      if s._adj_score and s._adj_score < 10 then greens[s] = true end
    end
  end
  if next(greens) == nil and #los > 0 then
    table.sort(los, function(a, b) return (a._adj_score or math.huge) < (b._adj_score or math.huge) end)
    local th = (los[1]._adj_score or math.huge) * 1.25
    for _, s in ipairs(los) do
      if (s._adj_score or math.huge) <= th then greens[s] = true else break end
    end
  end
  return greens
end

-- The nearest spot of v1's ring by angle.
local function nearest_spot(spots, deg)
  local best, bd = nil, nil
  for _, s in ipairs(spots or {}) do
    if s.deg then
      local d = abs(((s.deg - deg) + 540) % 360 - 180)
      if not bd or d < bd then best, bd = s, d end
    end
  end
  return best
end

-- A pill's anger now: world.lua keeps the anger of the tick it last saw
-- the pill (anger_tick) and it falls 1 / PILL_ANGER_DECAY per tick since.
function M.anger_now(p, now)
  local a = p and p.anger or 0
  if a <= 0 then return 0 end
  local dt = (now or 0) - (p.anger_tick or now or 0)
  if dt > 0 then a = a - dt / (C.PILL_ANGER_DECAY or 3000) end
  return a > 0 and a or 0
end

-- inp for v2 from the bot's own view. The score is v1's: a point next to a
-- green spot costs its Dijkstra travel (plus the human-decoy cost, as v1),
-- any other point 10000 + the spot's adjusted score (so greens always win),
-- except on a finish: then every point costs its travel only.
-- The builder's own trip ticks (pt2_start.trip_ticks): -1 when he cannot
-- get there (E4-4: no start), nil when there is no answer. v2 (inp.lgm_ticks, E4-5)
-- and the hold check (start_now_check) use the same walk.
local function lgm_ticks(ox, oy, mx, my, bmx, bmy)
  local t = cpf.lgm_travel_ticks_map(ox, oy, mx, my, bmx or mx, bmy or my,
    C.WALL_SHIELD_LGM_MAX_TICKS, C.WALL_SHIELD_LGM_STUCK_TICKS)
  if not t then return nil end
  if t < 0 then return -1 end
  return t
end

-- ── PT2_LOW_ARMOUR_COVER (Andrew, 2026-12-07) ────────────────────────────
-- Our armour at or under PT2_LOW_ARMOUR_COVER_ARM (20) and the goal pill at
-- ATTACK_PILL_UNSAFE_HP_THRESHOLD (13) health or more: each pill of the
-- take needs PT2_LOW_ARMOUR_COVER_SHOTS (15, three walls) of cover. The
-- single bar (PPT_COVER_TARGET_SHOTS) and the chain bar
-- (PT2_CHAIN_BLOCKER_MIN_SHOTS) rise to it in inp (build_inp); the C
-- copies (gh_pt2_v2.c, gh_pt2_old.c) read the same inp.bar_single and
-- inp.bar_chain, so they need no change. The bystander bar (bar_other) and
-- a finish (bar 0 on A) do not change. The rule applies only before the
-- fight (M.LAC_PRE substates): a replan in aim / charge / finish keeps the
-- old bars. No plan that reaches the bar: attack.lua drops the take
-- (M.low_arm_fail) and pool 6 rejects the pill (M.low_arm_pool) until we
-- refuel or the pill changes, so the bot refuels instead.
-- Not applied (the same as armour_unsafe_for_pill_take and the pool-6
-- armour_too_low reject): a blitz of 2+ tanks, CHARGE NOW, a forced
-- order, a pill suicider, an ammoless helper.
M.LAC_PRE = { plan_position = true, select_pill = true, gather_trees = true,
              approach = true, build_walls = true, blitz_wait = true }

-- Does the rule apply to a take of pill now? goal nil or {} (the pt2_dbl
-- shadow run): only the armour, the pill and the state.
function M.low_arm_cover(state, goal, info, pill, blitz2)
  if not C.PT2_LOW_ARMOUR_COVER or not pill then return false end
  if blitz2 then return false end
  if (pill.health or 0) < (C.ATTACK_PILL_UNSAFE_HP_THRESHOLD or 13) then return false end
  if ((info and info.armour) or 0) > (C.PT2_LOW_ARMOUR_COVER_ARM or 20) then return false end
  if state and (state.is_pill_suicider or state.ammo_deprived) then return false end
  if info and info.shells == 0 then return false end
  if goal then
    if goal._order_forced then return false end
    if goal._charge_now and C.CHARGE_NOW_IGNORE_SAFETY then return false end
    if goal.substate ~= nil and not M.LAC_PRE[goal.substate] then return false end
  end
  return true
end

-- Is this take a blitz of 2+ tanks? attack.lua's blitz_2plus (the notion
-- low_arm_begin gets as blitz2), kept on the goal as _pt2_blitz2 each tick
-- (update_attack_substate_body). goal._blitz too: a take that fell back to
-- solo (_blitz_solo, goal._blitz false) is no blitz. goal nil or {} (the
-- pt2_dbl shadow run): no blitz.
function M.is_blitz2(goal)
  return (goal and goal._blitz and goal._pt2_blitz2) and true or false
end

-- attack.lua plan_position, before each v2 run on the take: the rule for
-- this plan (with the blitz count only attack.lua knows), and no result yet.
function M.low_arm_begin(state, goal, info, pill, blitz2)
  goal._pt2_lac = M.low_arm_cover(state, goal, info, pill, blitz2)
  goal._pt2_lac_res = nil
  return goal._pt2_lac
end

-- build_inp: raise the bars when the rule applies. A goal that went
-- through low_arm_begin keeps its answer (false: a 2+ tank blitz), asked
-- again for the armour and substate now.
function M.low_arm_inp(state, goal, info, inp)
  if goal and goal._pt2_lac == false then return inp end
  if not M.low_arm_cover(state, goal, info, inp.A, false) then return inp end
  local s = C.PT2_LOW_ARMOUR_COVER_SHOTS or 15
  inp.low_arm_cover = true
  if (inp.bar_single or 0) < s then inp.bar_single = s end
  if (inp.bar_chain or 0) < s then inp.bar_chain = s end
  return inp
end

-- attack.lua: the take cannot be made at low armour. Stamps the pill for
-- pool 6 (state._pt2_lac_rej[id]) and returns the clear reason.
-- why: "no_plan" (v2 found no point that reaches the bar, or no answer),
-- "trees" (the walls need trees we cannot gather).
function M.low_arm_fail(state, goal, info, pill, now, why)
  local arm = (info and info.armour) or 0
  local hp = (pill and pill.health) or 0
  local r = goal and goal._pt2_lac_res
  local id = goal and goal.target_id
  local trees = (info and info.trees) or 0
  if id then
    state._pt2_lac_rej = state._pt2_lac_rej or {}
    state._pt2_lac_rej[id] = { arm = arm, hp = hp, carried = (info and info.carried_pills) or 0,
                               trees = trees, tick = now or 0, why = why,
                               have = r and r.have, need = r and r.need, kills = r and r.kills }
  end
  local detail
  if why == "trees" then
    detail = string.format("walls need %d trees, have %d, gather failed",
      goal and goal._trees_for_walls or 0, trees)
  elseif r and r.need then
    detail = string.format("best point have=%s need=%s kills=%s", tostring(r.have), tostring(r.need), tostring(r.kills))
  else
    detail = r and r.what or "no v2 answer"
  end
  local s = string.format("pt2_low_armour_cover: arm=%d (<= %d) vs pillHP=%d (>= %d), no take plan reaches %d blocker shots per pill (%s)",
    arm, C.PT2_LOW_ARMOUR_COVER_ARM or 20, hp, C.ATTACK_PILL_UNSAFE_HP_THRESHOLD or 13,
    C.PT2_LOW_ARMOUR_COVER_SHOTS or 15, detail)
  print2(string.format("PT2_LOW_ARMOUR_REJECT t=%d pill#%s why=%s %s", now or 0, tostring(id), tostring(why), s))
  return s
end

-- goals.lua pool 6: the stamp of M.low_arm_fail on this pill holds the
-- reject "pt2_low_armour_cover" until our armour rises (a refuel), the
-- pill's health changes, our carried pills change, or (a "trees" stamp)
-- we carry more trees. exempt: an ammoless helper or a pill suicider (the
-- stamp stays). A forced order on the pill drops the stamp. Returns true
-- while the pill is rejected.
function M.low_arm_pool(state, e, info, arm, exempt)
  local t = state._pt2_lac_rej
  local r = t and e._id and t[e._id]
  if r then
    local o = state._order
    local forced = o and o.force and o.kind == "attack_pill" and o.tid == e._id
    if not C.PT2_LOW_ARMOUR_COVER or forced or (arm or 0) > r.arm or (e._hpv or 0) ~= r.hp
       or ((info and info.carried_pills) or 0) ~= r.carried
       or (r.why == "trees" and ((info and info.trees) or 0) > r.trees) then
      t[e._id] = nil
      r = nil
    end
  end
  if r and not exempt then
    if e._reject ~= "pt2_low_armour_cover" then
      e._reject = "pt2_low_armour_cover"
      e._reject_remaining = 0
      e.formula = nil  -- re-render with REJECT text
    end
    e._lac = r
    e._armour_at_reject = arm or 0
    return true
  end
  if e._reject == "pt2_low_armour_cover" then
    e._reject = nil
    e._reject_remaining = 0
    e._lac = nil
    e._armour_at_reject = nil
    e.formula = nil
  end
  return false
end

local build_inp_body
function M.build_inp(state, goal, info, world, pill, no_builder, npb, radius, now)
  -- PT2_C_PROF (C.PT2_PROF_LOG, log only): build_inp's time goes into
  -- the plan and game sums of pilltake_v2 as the Lua row build_inp. Also
  -- with no -brain-debug: then only the plain stderr lines (PT2EVAL,
  -- PT2PLAN) are written, for a timing bench.
  if not C.PT2_PROF_LOG then
    return build_inp_body(state, goal, info, world, pill, no_builder, npb, radius, now)
  end
  local tb = clock_us()
  local inp = build_inp_body(state, goal, info, world, pill, no_builder, npb, radius, now)
  local us = clock_us() - tb
  local NV = package.loaded["pilltake_v2"]
  if NV and NV.cprof_plan then
    for _, acc in ipairs({ NV.cprof_plan, NV.cprof_game }) do
      for k, v in pairs({ lua_build_inp = us, lua_world_inp = M.prof_world_us or 0 }) do
        local a = acc.lua and acc.lua[k]
        if not acc.lua then acc.lua = {} end
        a = acc.lua[k] or { n = 0, us = 0 }
        a.n = a.n + 1; a.us = a.us + v
        acc.lua[k] = a
      end
    end
  end
  if inp then
    inp.v2_prof = true
    -- PT2_PROF_ZONES false: the evaluate is timed with the C sections off
    if C.PT2_PROF_ZONES == false then inp.v2_nozones = true end
    -- PT2_CPROF_LOG: each evaluate's section table on stderr (PT2ZONES)
    if C.PT2_CPROF_LOG then inp.v2_zone_log = true end
    inp._prof_head = string.format("p=%s t=%s", tostring(info and info.player_number), tostring(now))
  end
  return inp
end

build_inp_body = function(state, goal, info, world, pill, no_builder, npb, radius, now)
  -- P2: the tier row's evaluator (pt2_eval.use), kept in the inp
  V2.use(state)
  local inp = V2.knob_inp(C, {})
  inp._pt2_ev = V2.pick()
  -- PT2_TIER_STRIDE: the capacity tier's angle step (tier 9 and lower:
  -- every second standoff point), else PT2_ANGLE_STEP_DEG (knob_inp)
  if C.PT2_TIER_STRIDE then
    local cap = state and state._capacity
    local st = cap and cap.pt2_angle_step
    if st then inp.angle_step = st end
  end
  -- profile (C.PT2_PROF_LOG, log only): the world_inp part of build_inp
  local tw = C.PT2_PROF_LOG and clock_us()
  V2.world_inp(world, C, U, PC, cpf, inp, no_builder)
  if tw then M.prof_world_us = clock_us() - tw end
  inp.A = nil
  for _, p in ipairs(inp.pills) do
    if p == pill or (p.mx == pill.mx and p.my == pill.my and not p.in_tank) then inp.A = p; break end
  end
  if not inp.A then return nil end
  inp.radius = radius
  inp.num_pill_blockers = npb
  -- PT2_FAVOR_BLOCKER_PLACE: the pills we carry pick the blocker pill tiers
  inp.carried_pills = info.carried_pills or 0
  -- PT2_FINISH_NO_COVER_MAX_ANGER: our armour and each pill's anger now
  inp.armour = info.armour or 0
  -- PT2_MIRROR_SAFE_TIE: the tank's place for S0 (nearer the tank wins)
  inp.tank_wx, inp.tank_wy = info.tankx, info.tanky
  -- PT2_STANDOFF_FIRST_BLOCKER is for blitz takes only (Andrew 2026-12-08:
  -- "I had actually meant ONLY for blitz"): a take of 2+ tanks (attack.lua
  -- blitz_2plus, set on the goal as _pt2_blitz2 each tick). sfb_prep reads
  -- inp.blitz2. PT2_TIE_TANK_ANGLE applies to every take (Andrew
  -- 2026-12-08: "bigger radius is not more important than position").
  inp.blitz2 = M.is_blitz2(goal) or nil
  -- and the point of the last plan: a replan in the same tie keeps it
  local lp = goal and goal._pt2 and goal._pt2.pt
  if lp then inp.prev_px, inp.prev_py = lp.px, lp.py end
  -- PT2_LIVE_SHELL: the shadow's shells walk the live rules
  if C.PT2_LIVE_SHELL then V2.live_shell(inp.env, info.rules) end
  -- PT2_TANKSHOT_BLOCKERS: boats and the tanks we see stop our own shell
  if C.PT2_TANKSHOT_BLOCKERS then V2.tank_blockers(inp.env, info) end
  inp.anger_of = function(p) return M.anger_now(p, now) end
  -- PT2_START_WHILE_BUILDING: the pill reload ladder on the live rules
  if inp.start_while_building then
    local x = require("live_physics").context(info, {})
    inp.pill_attack_ticks, inp.pill_attack_min_ticks = x.pill_attack_ticks, x.pill_attack_min_ticks
    -- PT2_START_ANGER_RISE: the rest of the reload rules, our reload
    inp.pill_angry_divisor, inp.pill_cooldown_ticks = x.pill_angry_divisor, x.pill_cooldown_ticks
    inp.tank_reload = x.reload
    -- the live build ticks and the armour one pill shell takes off us
    inp.lgm_build_ticks, inp.shell_armour = x.lgm_build_ticks, x.hit_taken
    -- E4-5: the builder's own trips, as the hold check counts them
    inp.lgm_ticks = lgm_ticks
  end
  local goalA = inp.A
  -- the callbacks (banned, set_A, score_fn) and their state; the
  -- degraded search shadow (pt2_dgshadow) binds a fresh set on its copy
  local function bind(inp)
    local curA = goalA
    inp.banned = function(deg)
      -- C.TEST_FORCE_PT2_DEG (test only, default ""): "mx:my:deg" pins the
      -- plan: only start pill (mx,my), only ring points within 2.5 deg of
      -- deg. refit_dbl_no_blocker uses it to replay hvm20 g29's plan.
      -- Once the brain bans an angle of A (a dropped plan), the pin lets
      -- go and the brain plans by itself.
      local pin = C.TEST_FORCE_PT2_DEG
      local any_ban = state.banned_pill_angles and next(state.banned_pill_angles) ~= nil
      -- TEST_FORCE_GOAL_RELEASE (force_goal.lua): the pin also lets go once
      -- the pinned take reached aim or shoot_pill.
      if pin and pin ~= "" and not any_ban and not state._test_pins_released then
        local px, py, pd = pin:match("^(%d+):(%d+):([%d%.]+)$")
        if px then
          if curA.mx ~= tonumber(px) or curA.my ~= tonumber(py) then return true end
          local d = math.abs(((deg - tonumber(pd)) + 180) % 360 - 180)
          if d > 2.5 then return true end
        end
      end
      local bans = state.banned_pill_angles and state.banned_pill_angles[curA.my * 256 + curA.mx]
      if not bans then return false end
      local exp = bans[floor((deg % 360) / 5) * 5]
      return exp ~= nil and now < exp
    end
    -- evaluate_group: another pill of the group as A. The goal's scan spots
    -- are angles around the target, so they count only for the target.
    inp.set_A = function(p) curA = p end
    local spots = goal.scan_spots
    local greens = green_set(spots)
    local boat = info.inboat and 1 or 0
    local tmx = floor((info.tankx or 0) / 256)
    local tmy = floor((info.tanky or 0) / 256)
    -- A finish (PT2_FINISH_NO_COVER_MAX_ANGER: A's ray needs no cover) is
    -- a charge with a swerve: v1's green filter is a blocker-era ranking, so
    -- it must not push the finish to a far spot. A finish point costs its
    -- travel only. pen_n / pen_skip_n count the points for the log.
    -- The travel of a finish point also leaves out A's own danger: the
    -- Dijkstra cost along the same path less A's stamped danger on it
    -- (threat.pill_contrib[A], the C subtract lookup goals.lua uses for a
    -- pill it will kill on the way). The danger of every other hostile pill
    -- stays in. noA_n counts the points priced so, for the log.
    inp.pen_n, inp.pen_skip_n, inp.noA_n = 0, 0, 0
    local th = package.loaded["threat"]
    local contrib_A, contrib_of = nil, nil
    -- nearest_spot per angle (the scan spots do not change) and finish_ok
    -- once per A: asked again when A changes, so a later group part (a
    -- later tick) reads the pill's health and anger again
    local spot_of, fin_A, fin_v = {}, nil, false
    inp.score_fn = function(deg, mx, my, cx, cy)
      -- C.SETUP_NO_WATER (setup_water.lua): this point's setup leg. A boat /
      -- deep sea square or too much river prices the point out; a river leg
      -- costs SETUP_RIVER_PENALTY on top of the price below.
      local swp = 0
      if C.SETUP_NO_WATER then
        local r = math.rad(deg)
        swp = require("setup_water").spot_cost(cx, cy, math.sin(r), -math.cos(r))
        if not swp then return 1e9 end
      end
      local s = nil
      if curA == goalA then
        s = spot_of[deg]
        if s == nil then s = nearest_spot(spots, deg) or false; spot_of[deg] = s end
        s = s or nil
      end
      if fin_A ~= curA then fin_A, fin_v = curA, V2.finish_ok(inp, curA) or false end
      local fin = fin_v
      if s and not greens[s] then
        if fin then
          inp.pen_skip_n = inp.pen_skip_n + 1
        else
          inp.pen_n = inp.pen_n + 1
          return 10000 + (s._adj_score or 1000) + swp
        end
      end
      local dij
      if fin then
        if contrib_of ~= curA then
          contrib_of = curA
          contrib_A = th and th.pill_contrib and th.pill_contrib[curA.my * 256 + curA.mx] or nil
        end
        if contrib_A then
          dij = cpf.dijkstra_lookup_subtract_by_kind(cpf.KIND_NORMAL, mx, my, boat, contrib_A)
          inp.noA_n = inp.noA_n + 1
        end
      end
      if not dij then dij = cpf.dijkstra_lookup_by_kind(cpf.KIND_NORMAL, mx, my, boat) end
      if dij >= 1e29 then dij = cpf.estimate_cost(tmx, tmy, mx, my, boat) end
      return dij + ((s and s._hd_cost) or 0) + swp
    end
    -- PT2_RANK_DUMP (log only, pt2_rankdump): score_fn's parts for one
    -- point, read the same way but with no count. green: the nearest scan
    -- spot is green (nil: no spot); pen: the 10000+ non-green price;
    -- dij: the Dijkstra cost from the tank to (mx, my) (noA: less A's own
    -- danger); est: the estimate used when the square is off the map; hd:
    -- the spot's _hd_cost; sw: the C.SETUP_NO_WATER leg price (1e9 = priced
    -- out; nil without cx, cy). dij_at: the plain Dijkstra cost to a square.
    if _G._rk_dump_on then
      inp.score_parts = function(deg, mx, my, cx, cy)
        local s = nil
        if curA == goalA then
          s = spot_of[deg]
          if s == nil then s = nearest_spot(spots, deg) or false; spot_of[deg] = s end
          s = s or nil
        end
        if fin_A ~= curA then fin_A, fin_v = curA, V2.finish_ok(inp, curA) or false end
        local p = { green = s and (greens[s] and true or false) or nil, fin = fin_v and true or false,
                    hd = (s and s._hd_cost) or 0 }
        if C.SETUP_NO_WATER and cx and cy then
          local r = math.rad(deg)
          p.sw = require("setup_water").spot_cost(cx, cy, math.sin(r), -math.cos(r)) or 1e9
        end
        if s and not greens[s] and not fin_v then p.pen = 10000 + (s._adj_score or 1000) end
        local dij
        if fin_v then
          local cA = th and th.pill_contrib and th.pill_contrib[curA.my * 256 + curA.mx] or nil
          if cA then dij = cpf.dijkstra_lookup_subtract_by_kind(cpf.KIND_NORMAL, mx, my, boat, cA); p.noA = true end
        end
        if not dij then dij = cpf.dijkstra_lookup_by_kind(cpf.KIND_NORMAL, mx, my, boat) end
        p.dij = dij
        if dij >= 1e29 then p.est = cpf.estimate_cost(tmx, tmy, mx, my, boat) end
        return p
      end
      inp.dij_at = function(mx, my) return cpf.dijkstra_lookup_by_kind(cpf.KIND_NORMAL, mx, my, boat) end
      inp._rk_tank = { tmx, tmy, boat }
    end
  end
  bind(inp)
  if _G._dg_shadow_on or _G._rs_shadow_on or _G._ow_shadow_on or _G._rk_dump_on then inp._dg_rebind = bind end
  -- PT2_RING_SHADOW, PT2_ONE_RING_WALK_SHADOW, PT2_RANK_DUMP (log only): the line's tick and player
  if _G._rs_shadow_on or _G._ow_shadow_on or _G._rk_dump_on then inp._rs_now, inp._rs_pn = now, info and info.player_number end
  -- PT2_CHAIN_CLAIM: chain pills an ally holds against us (pt2_claim.keep)
  if C.PT2_CHAIN_CLAIM then
    inp.chain_skip = require("pt2_claim").chain_skip(state, inp, now, (info and info.player_number) or -1)
  end
  -- PT2_DBL_NO_CROSS_INFLUENCE: no chain with a pill across the front
  -- (enemy influence, none of our pills in fire range of it): a barred
  -- target gets no chains, a barred other pill joins chain_skip. The real
  -- take and the double-take shadow run both come through here.
  if C.PT2_DBL_NO_CROSS_INFLUENCE then require("pt2_dbl").cross_inp(state, world, inp, now) end
  -- PT2_DBL_MIN_ARMOUR_GATE: no chain below ATTACK_PILL_RISKY_ARMOUR (the
  -- choice only; latched on the goal at its first plan)
  if C.PT2_DBL_MIN_ARMOUR_GATE then require("pt2_dbl").armour_inp(state, goal, info, inp, now) end
  -- PT2_LOW_ARMOUR_COVER: low armour and a healthy goal pill raise the bars
  if C.PT2_LOW_ARMOUR_COVER then M.low_arm_inp(state, goal, info, inp) end
  -- PT2_V2_CACHE: the tick (the store's age) and the log head of the check
  if C.PT2_V2_CACHE then
    inp._v2_pc_now = now
    inp._v2_pc_pn = info and info.player_number
    inp._v2_pc_head = string.format("p=%s t=%s", tostring(info and info.player_number), tostring(now))
  end
  return inp
end

-- v1's winner: point, aim, blockers and the cover they give.
-- approach_skip.shield_check reads the take's plan with it too: a v2 plan
-- (to_scan_result) marks each planned square pt2_kind "pill" or "wall".
local function v1_view(world, sscan, npb)
  local b = sscan and sscan.best
  if not b or (b.score or 0) <= 0 then return nil end
  local aim = b.best_aim_idx and b.aims and b.aims[b.best_aim_idx]
  local act, pot, extra, cover = {}, {}, {}, 0
  if aim then
    for _, bl in ipairs(aim.blockers or {}) do
      act[#act + 1] = bl
      if bl.kind == "friendly_pill" then
        cover = cover + PC.pill_walls(PC.pill_on_square(world, bl.mx, bl.my)) * (C.SHIELD_WALL_COVER_SHOTS or 5)
      else
        cover = cover + (C.SHIELD_WALL_COVER_SHOTS or 5)
      end
    end
    local left = npb
    for _, bl in ipairs(aim.potential_blockers or {}) do
      pot[#pot + 1] = bl
      local sh = (left > 0) and 15 or (C.SHIELD_WALL_COVER_SHOTS or 5)
      if bl.pt2_kind then sh = (bl.pt2_kind == "pill") and 15 or (C.SHIELD_WALL_COVER_SHOTS or 5) end
      if left > 0 then left = left - 1 end
      extra[bl.my * 256 + bl.mx] = sh
      cover = cover + sh
    end
  end
  return { cx = b.cx, cy = b.cy, deg = b.deg, aim = b.best_aim_idx, act = act, pot = pot,
           extra = extra, cover = cover }
end

M.v1_view = v1_view

local function sq_list(list)
  local p = {}
  for _, s in ipairs(list or {}) do p[#p + 1] = string.format("(%d,%d)", s.mx, s.my) end
  return #p > 0 and table.concat(p, " ") or "-"
end

-- Agreement test for the log (tolerance: proposal, awaiting Andrew's value).
M.CMP_TOL_WU = 64

-- The mode for the logs: SINGLE or HOLD (a chain), "+FINISH" (or FINISH
-- alone for a single take) when A's ray had no cover need.
local function mode_of(b)
  if not b then return "-" end
  if b.finish then return b.chain_mode and "HOLD+FINISH" or "FINISH" end
  return b.chain_mode and "HOLD" or "SINGLE"
end

local function cmp_line(now, pill, inp, res, v1, cost_us, drive, do_print)
  local b = res and res.best
  local v2ok = b and b.safe
  local diff, d_wu = "same", nil
  if v1 and v2ok then
    local dx, dy = (v1.cx - b.cx) * 256, (v1.cy - b.cy) * 256
    d_wu = sqrt(dx * dx + dy * dy)
    if b.kills >= 2 then diff = "chain"
    elseif d_wu > M.CMP_TOL_WU then diff = "so" end
  elseif v1 and not v2ok then diff = "none_v2"
  elseif v2ok and not v1 then diff = "none_v1"
  elseif not v1 and not v2ok then diff = "none_both" end
  local why = "-"
  -- v1's point priced by v2's score (log only; read the counts first, the
  -- call adds to them)
  local pen_n, pen_skip_n, noA_n = inp.pen_n or 0, inp.pen_skip_n or 0, inp.noA_n or 0
  local v1_score = v1 and v1.deg and inp.score_fn
    and inp.score_fn(v1.deg, floor(v1.cx), floor(v1.cy), v1.cx, v1.cy) or nil
  if v1 then
    why = V2.judge(inp, floor(v1.cx * 256), floor(v1.cy * 256), v1.extra, v1.aim) or "-"
  end
  local chain, plan = "-", "-"
  if b then
    local c = {}
    for _, p in ipairs(b.chain) do c[#c + 1] = V2.pill_name(inp, p) end
    chain = table.concat(c, "-")
    local pl = {}
    for _, s in ipairs(b.plan or {}) do pl[#pl + 1] = string.format("(%d,%d)%s", s.mx, s.my, s.kind == "pill" and "P" or "W") end
    if #pl > 0 then plan = table.concat(pl, " ") end
  end
  local line = string.format(
    "PT2_CMP t=%d pill=(%d,%d) hp=%d | v1: so=%s deg=%s aim=%s act=%s pot=%s cover=%s"
    .. " | v2: so=%s deg=%s R=%s aim=%s aimnb=%s bpt=%s wfar=%s carried=%d chain=%s mode=%s kills=%s need=%s have=%s safe=%s lee=%s plan=%s"
    .. " | diff=%s d_wu=%s why=%s drive=%s cost_us=%d evals=%d green_pen=%d green_pen_skip=%d travel_noA=%d noA_pts=%d v1_score=%s v2_score=%s",
    now, pill.mx, pill.my, pill.health or 0,
    v1 and string.format("(%.2f,%.2f)", v1.cx, v1.cy) or "-",
    v1 and string.format("%.1f", v1.deg or 0) or "-",
    v1 and tostring(v1.aim) or "-",
    v1 and sq_list(v1.act) or "-", v1 and sq_list(v1.pot) or "-",
    v1 and tostring(v1.cover) or "-",
    b and string.format("(%.2f,%.2f)", b.cx, b.cy) or "-",
    b and string.format("%.1f", b.deg) or "-",
    b and string.format("%.2f", b.radius or 0) or "-",
    b and tostring(b.aim_idx) or "-",
    b and b.aimnb ~= nil and (b.aimnb and "1" or "0") or "-",
    b and b.bp_tier ~= nil and tostring(b.bp_tier) or "-",
    b and b.wall_far ~= nil and tostring(b.wall_far) or "-", inp.carried_pills or 0,
    chain, mode_of(b),
    b and tostring(b.kills) or "-", b and tostring(b.need) or "-", b and tostring(b.have) or "-",
    tostring(v2ok and true or false), b and tostring(b.leeway) or "-", plan,
    diff, d_wu and string.format("%.0f", d_wu) or "-", why,
    drive and "v2" or "v1", cost_us, res and res.n_eval or 0, pen_n, pen_skip_n,
    noA_n > 0 and 1 or 0, noA_n,
    v1_score and string.format("%.1f", v1_score) or "-", b and string.format("%.1f", b.score or 0) or "-")
  if do_print then print2(line) end
  return line
end

-- PT2_EXIST_LANE (log only, with PT2_CMP): for each standing friendly pill
-- near the target, the best lane whose cover on A's ray comes from that
-- pill with no blocker built or dropped (judge with no extra squares).
-- The sweep is the planner's rings at twice the planner's angle step
-- (every other planner bearing: half the judge calls, peer review PR #664),
-- every aim the evaluator uses (inp.aim_points, 5 or 9 on v2; 5 on the old
-- evaluator), over the bearings near the pill's bearing from A, only the
-- points whose line to A passes near the pill. n_pass counts points (first
-- passing aim).
-- score is the score_fn price of the point (>= 10000: the nearest v1 spot
-- is not green). With no passing lane, each point's first reject reason
-- and their counts.
local EXIST_LANE_SPAN_DEG = 30
local function exist_lane_lines(now, inp, res)
  local A = inp and inp.A
  local env = inp and inp.env
  if not (A and env and env.is_ally and inp.score_fn and V2.judge) then return end
  local rings = {}
  if inp.farthest_ring and inp.ring_radii and #inp.ring_radii > 0 then
    for i, r in ipairs(inp.ring_radii) do rings[i] = r end
  elseif inp.radius then
    for i, roff in ipairs(inp.radii_offsets or { 0 }) do rings[i] = inp.radius + roff end
  end
  if #rings == 0 then return end
  local rmax = 0
  for _, r in ipairs(rings) do if r > rmax then rmax = r end end
  local step = 2 * (inp.angle_step or 1)
  -- The evaluator's own aim count: #V2.FIRE_AIMS is 9 on v2 even with
  -- PT2_AIM_POINTS 5, and judge(aim 6) then indexes a nil aim.
  local naims = inp.aim_points or 5
  local pcx, pcy = A.mx + 0.5, A.my + 0.5
  local b = res and res.best
  -- the score_fn counts belong to the planner's run (PT2_DRIVE prints them)
  local pen_n, pen_skip_n, noA_n = inp.pen_n, inp.pen_skip_n, inp.noA_n
  for _, p in ipairs(inp.pills or {}) do
    if p ~= A and not p.in_tank and (p.health or 0) > 0 and env.is_ally(p) then
      local dx, dy = p.mx - A.mx, p.my - A.my
      local dist = sqrt(dx * dx + dy * dy)
      if dist <= rmax + 1 then
        local brg = math.deg(math.atan2(dx, -dy)) % 360
        local sq = p.mx + p.my * 256
        local best, n_pass, rej = nil, 0, {}
        local s0 = floor((brg - EXIST_LANE_SPAN_DEG) / step + 0.5)
        local s1 = floor((brg + EXIST_LANE_SPAN_DEG) / step + 0.5)
        for _, R in ipairs(rings) do
          for s = s0, s1 do
            local deg = (s * step) % 360
            local cx = pcx + math.sin(math.rad(deg)) * R
            local cy = pcy - math.cos(math.rad(deg)) * R
            local mx, my = floor(cx), floor(cy)
            -- only points whose line to A passes near the pill: the
            -- pill's centre within 1 square of the segment, between them
            local ux, uy = pcx - cx, pcy - cy
            local qx, qy = p.mx + 0.5 - cx, p.my + 0.5 - cy
            local t = (qx * ux + qy * uy) / (ux * ux + uy * uy)
            local ex, ey = qx - t * ux, qy - t * uy
            local near = t > 0 and t < 1 and ex * ex + ey * ey <= 1
            if near and inp.in_map(mx, my) and inp.stay_in(mx, my) and inp.standable(mx, my) then
              local px, py = floor(cx * 256), floor(cy * 256)
              local first_why = nil
              -- the score does not depend on the aim: the first aim that
              -- passes is the point's lane
              for ai = 1, naims do
                local why, rec = V2.judge(inp, px, py, nil, ai)
                local uses = false
                if why == "-" and rec and rec.rays and rec.ri then
                  local r = rec.rays[rec.ri[A]]
                  for k = 1, (r and r.n_block or 0) do
                    local e = r.block[k]
                    if e.kind == "ally_pill" and e.sq == sq then uses = true end
                  end
                end
                if uses then
                  n_pass = n_pass + 1
                  first_why = nil
                  local sc = inp.score_fn(deg, mx, my, cx, cy) or 0
                  if not best or sc < best.score or (sc == best.score and R > best.R) then
                    best = { deg = deg, R = R, aim = ai, cx = cx, cy = cy, score = sc,
                             have = rec.have, need = rec.need }
                  end
                  break
                end
                first_why = first_why or ((why == "-") and "OTHER_COVER" or tostring(why):match("^[^ ]+"))
              end
              if first_why then rej[first_why] = (rej[first_why] or 0) + 1 end
            end
          end
        end
        local id = inp.ids and inp.ids[p]
        local head = string.format("PT2_EXIST_LANE t=%d A=(%d,%d) pill=#%s (%d,%d) hp=%d brg=%.1f dist=%.2f",
          now, A.mx, A.my, tostring(id or "?"), p.mx, p.my, p.health or 0, brg, dist)
        local v2 = b and string.format(" | v2 deg=%.1f R=%.2f score=%.1f", b.deg, b.radius or 0, b.score or 0) or " | v2 -"
        if best then
          print2(string.format("%s | best deg=%.1f R=%.2f aim=%d so=(%.2f,%.2f) blockers=0 have=%s need=%s score=%.1f green=%s n_pass=%d%s",
            head, best.deg, best.R, best.aim, best.cx, best.cy, tostring(best.have), tostring(best.need),
            best.score, best.score < 10000 and "1" or "0", n_pass, v2))
        else
          local r = {}
          for k, n in pairs(rej) do r[#r + 1] = { k, n } end
          table.sort(r, function(x, y) if x[2] ~= y[2] then return x[2] > y[2] end return x[1] < y[1] end)
          local t = {}
          for i = 1, math.min(#r, 4) do t[i] = r[i][1] .. ":" .. r[i][2] end
          print2(string.format("%s | none rej=%s%s", head, #t > 0 and table.concat(t, ",") or "no_points", v2))
        end
      end
    end
  end
  inp.pen_n, inp.pen_skip_n, inp.noA_n = pen_n, pen_skip_n, noA_n
end
M._exist_lane_lines = exist_lane_lines

-- Called with v1's sscan; returns the sscan to use. See the file header.
-- a = { state, goal, info, world, pill, sscan, no_builder, npb, radius, now }
-- Does v2 run for this take? false: after_scan hands v1's sscan back as is.
local function v2_wanted(goal)
  local master = C.PILLTAKE_V2_EVALUATOR
  -- BRAIN_DEBUG_NO_FEEDBACK: no side-by-side run (it changed play)
  local log = BRAIN_DEBUG_MODE and C.PT2_SIDE_BY_SIDE_LOG and not C.BRAIN_DEBUG_NO_FEEDBACK and _G._PRINT2_ENABLED
  if not master and not log then return false end
  if master and not goal._is_ppt and not log then return false end
  return true
end

-- PT2_V2_FIRST: does v2 run before v1's shield.scan on this take? Only
-- when v2 can drive (master on, a protected take) and nothing needs v1's
-- answer next to v2's (the PT2_CMP log, a pt2_* BrainTest layer). Then
-- attack.lua runs the scan only when v2 hands back no plan of its own
-- (M.v1_needed).
function M.v2_first(goal)
  if not (C.PT2_V2_FIRST and C.PILLTAKE_V2_EVALUATOR and goal._is_ppt) then return false end
  -- BRAIN_DEBUG_NO_FEEDBACK: a debug run keeps production's order
  if BRAIN_DEBUG_MODE and not C.BRAIN_DEBUG_NO_FEEDBACK and ((C.PT2_SIDE_BY_SIDE_LOG and _G._PRINT2_ENABLED) or PV.any_on()) then return false end
  return true
end

-- PT2_V2_FIRST: v2's answer is not a plan of its own (no safe point, an
-- error, a give-up, no input): v1's shield.scan must run.
function M.v1_needed(sscan)
  return not (sscan and sscan.pt2)
end

-- PT2_STANDOFF_FIRST_BLOCKER (Andrew 2026-12-08), blitz takes only: the
-- take's evaluate picks the standoff with no carried pill (no pill drop in
-- its plans, no PT2_FAVOR_BLOCKER_PLACE keys); finish() then looks for the
-- blocker pill at that point and up to 2 degrees each side
-- (pilltake_v2.sfb). The pill take's two after_scan paths only (not
-- pt2_dbl, not approach_skip), and only when inp.blitz2 (build_inp: a take
-- of 2+ tanks). A solo take runs as with the knob off: no sfb_prep, so no
-- sfb_run, no no_safe fallback and no PT2_SFB lines.
local function sfb_prep(inp, a)
  if not inp or not C.PT2_STANDOFF_FIRST_BLOCKER or not inp.blitz2 then return end
  local ev = inp._pt2_ev
  if not (ev and ev.sfb) then return end
  if (inp.num_pill_blockers or 0) <= 0 then return end
  inp.sfb_npb, inp.sfb_carried = inp.num_pill_blockers, inp.carried_pills or 0
  inp.num_pill_blockers, inp.carried_pills = 0, 0
  inp.favor_blocker_place = false
end
-- Review round 4 (finding 10), Andrew 2026-12-08 "Yes it should do it
-- without the blocker": when no point is safe with no carried pill, the
-- blocker search has nothing to start from (sfb why=no_safe). That means
-- no blocker search, not no take: the take's evaluate runs again as with
-- the knob off (the carried pills in, no sfb_prep).
local function sfb_no_safe(inp, res)
  if not (inp and inp.sfb_npb) then return false end
  local b = res and res.best
  return not (b and b.safe)
end
local function sfb_fallback_log(a, inp)
  if not _G._PRINT2_ENABLED then return end
  print2(string.format("PT2_SFB t=%s p=%s A=(%d,%d) carried=%d why=no_safe fallback=knob_off",
    tostring(a.now), tostring(a.info and a.info.player_number), inp.A.mx, inp.A.my, inp.sfb_carried or 0))
end
-- the search and its PT2_SFB line; src: the first square of the travel
-- path to the first point (cpf slate trace, log only) and the tank square.
-- tag (BLITZ_COMMANDER_JOIN_BLOCKER): the line says why=<tag> res=<the
-- search's why>. Returns the res (or the new one) and the log facts L.
local function sfb_run(a, inp, res, tag)
  local ev = inp._pt2_ev
  local r2, L = ev.sfb(inp, res, a.now)
  -- Review round 4 (finding 4): the line and its path trace only when
  -- print2 writes (a path trace per finish() cost CPU for nothing).
  if _G._PRINT2_ENABLED then
    local function f2(v) return v and string.format("%.0f", v) or "-" end
    local src = "-"
    if L.std_cx then
      local okp, path = pcall(cpf.dijkstra_trace_path_by_kind, cpf.KIND_NORMAL, math.floor(L.std_cx),
                              math.floor(L.std_cy), 2048)
      if okp and type(path) == "table" and path[1] then
        src = string.format("(%d,%d)->(%d,%d)n=%d", path[1], path[2], path[#path - 1], path[#path], #path / 2)
      end
    end
    print2(string.format(
      "PT2_SFB t=%s p=%s A=(%d,%d) std=(%s,so=(%.2f,%.2f)) tb=%s tank_sq=(%d,%d) carried=%d"
      .. " tried=[%s] pick=%s blocker=%s why=%s src=%s",
      tostring(a.now), tostring(a.info and a.info.player_number), inp.A.mx, inp.A.my, f2(L.std_deg),
      L.std_cx or -1, L.std_cy or -1, f2(L.tb), math.floor((inp.tank_wx or 0) / 256),
      math.floor((inp.tank_wy or 0) / 256), inp.sfb_carried or 0, table.concat(L.tried, " "),
      f2(L.pick), L.blk and string.format("(%d,%d)", L.blk.mx, L.blk.my) or "none",
      tag and (tag .. " res=" .. tostring(L.why)) or tostring(L.why), src))
  end
  -- Review round 4 (finding 10, log nit): the carried counts back in, so
  -- the PT2_CMP and PT2_DRIVE lines print what the tank carries (after
  -- sfb_run nothing reads them but the logs)
  inp.num_pill_blockers, inp.carried_pills = inp.sfb_npb, inp.sfb_carried
  -- PT2_SFB_PATH (log only, with PT2_RANK_DUMP on): the Dijkstra path from
  -- the tank to the standoff square and to the same ring's square at the
  -- tank's bearing, each square as x,y:cumulative cost:A's danger there
  -- (threat.pill_contrib[A], the stamp the path's cost carries):tm<the
-- threat terrain multiplier there>, T when the square counts as in trees.
  if _G._rk_dump_on and L.std_cx and L.tb then
    local A = inp.A
    local acx, acy = A.mx + 0.5, A.my + 0.5
    local R = math.sqrt((L.std_cx - acx) ^ 2 + (L.std_cy - acy) ^ 2)
    local th = package.loaded["threat"]
    local cA = th and th.pill_contrib and th.pill_contrib[A.my * 256 + A.mx] or nil
    local function dump(tag, deg, cx, cy)
      local gx, gy = math.floor(cx), math.floor(cy)
      local okp, path = pcall(cpf.dijkstra_trace_path_by_kind, cpf.KIND_NORMAL, gx, gy, 2048)
      local parts, dsum = {}, 0
      if okp and type(path) == "table" then
        for i = 1, #path - 1, 2 do
          local x, y = path[i], path[i + 1]
          local c = cpf.dijkstra_lookup_by_kind(cpf.KIND_NORMAL, x, y, 0)
          local d = cA and cA[y * 256 + x] or 0
          dsum = dsum + d
          local gt = rawget(_G, "gh_threat")
          local okt, tm, intr = false, nil, nil
          if gt and gt.terrain_factor_at then okt, tm, intr = pcall(gt.terrain_factor_at, x, y) end
          parts[#parts + 1] = string.format("%d,%d:%.1f:%.1f:tm%s%s", x, y, c, d,
            okt and string.format("%.2f", tm) or "-", (okt and intr) and "T" or "")
        end
      end
      print2(string.format("PT2_SFB_PATH t=%s %s deg=%.0f goal=(%d,%d) cost=%.1f n=%d dangerA_sum=%.1f path=%s",
        tostring(a.now), tag, deg, gx, gy, cpf.dijkstra_lookup_by_kind(cpf.KIND_NORMAL, gx, gy, 0),
        #parts, dsum, table.concat(parts, " ")))
    end
    dump("std", L.std_deg, L.std_cx, L.std_cy)
    local rd = math.rad(L.tb)
    dump("tankside", L.tb, acx + math.sin(rd) * R, acy - math.cos(rd) * R)
  end
  return r2, L
end

-- The part of after_scan after the evaluate: inp/res from build_inp and
-- evaluate_group, cost their time in us. The split run (PT2_AFTER_SCAN_SPLIT)
-- ends here too, so both give the same answer for the same inp and res.
local function finish(a, inp, res, cost)
  local master = C.PILLTAKE_V2_EVALUATOR
  local log = BRAIN_DEBUG_MODE and C.PT2_SIDE_BY_SIDE_LOG and not C.BRAIN_DEBUG_NO_FEEDBACK and _G._PRINT2_ENABLED
  local goal, pill = a.goal, a.pill
  local viz_on = BRAIN_DEBUG_MODE and PV.any_on()
  if not inp or not res then return a.sscan end
  if inp.sfb_npb then res = sfb_run(a, inp, res) end
  -- PT2_DOUBLE_TAKE_DISCOUNT: pt2_dbl's first shadow run uses this as its cost
  if C.PT2_DOUBLE_TAKE_DISCOUNT and a.state then a.state._pt2_v2_last_us = cost end
  -- before cmp_line: its v1 price adds to the counts
  local noA_n = inp.noA_n or 0
  local drive = master and goal._is_ppt and res.best and res.best.safe
  -- PT2_DBL_STANDOFF_CLEAR_SHOT (pt2_dbl.so_check): a double take (a safe
  -- chain, 2+ kills) whose planned aim has no clear shot at A (from the
  -- centre of the standoff square; with DBL_TAKE_MIN_LANE_BRAD /
  -- DBL_TAKE_WHOLE_STEP_AIM also its lane and whole gun steps from the
  -- float point) is not driven; this plan falls back to v1, as with no
  -- safe v2 point. PT2_DBL_SO_POS_BAN (Andrew Dec 21 2026): just that
  -- standoff point is banned for A (pt2_dbl.so_reject), and a point already
  -- banned is not driven; knob off: the angle on A is banned
  -- (attack.ban_pill_angle, as SANITY_BAN).
  local dblso_aim
  if drive and C.PT2_DBL_STANDOFF_CLEAR_SHOT and res.best.chain_mode
     and (res.best.kills or 0) >= 2 and res.best.cx and res.best.cy then
    local b0 = res.best
    local A0 = res.A or pill
    local PD = require("pt2_dbl")
    -- PT2_DBL_NUDGE (Andrew Dec 21 2026): a point that fails the checks
    -- below, or whose fired lane is too narrow, may move up to
    -- PT2_DBL_NUDGE_MAX squares first (pt2_dbl.dbl_nudge). It changes
    -- res.best in place: the checks below, the drive and the hold point
    -- use the nudged point.
    if C.PT2_DBL_NUDGE then PD.dbl_nudge(a.state, a.world, inp, res, a.now, pill) end
    dblso_aim = PD.plan_aim(inp, b0.aim_idx)
    if C.PT2_DBL_SO_POS_BAN and PD.so_banned(a.state, a.world, A0, b0.cx, b0.cy, a.now) then
      print2(string.format("PT2_DBL_SO_BANNED t=%d A=(%d,%d) so=(%.2f,%.2f) src=drive",
        a.now, A0.mx, A0.my, b0.cx, b0.cy))
      drive = false
    else
      local ok, by, bx, bby = PD.so_check(a.world, A0, floor(b0.cx), floor(b0.cy), dblso_aim, a.now,
                                          "drive", pill, b0.cx, b0.cy, b0.aim_idx)
      if not ok then
        local aid = inp.ids and inp.ids[A0]
        PD.so_reject(a.state, a.world, A0, b0.cx, b0.cy, b0.deg, aid, a.now, pill, by, bx, bby)
        drive = false
      end
    end
  end
  local v1 = (log or viz_on) and v1_view(a.world, a.sscan, a.npb) or nil
  local line = (log or viz_on) and cmp_line(a.now, pill, inp, res, v1, cost, drive, log) or nil
  if log then exist_lane_lines(a.now, inp, res) end
  -- BrainTest layers: goal._pt2_viz is read only by pt2_viz.draw.
  -- PT2_SPLIT_FULL_VIZ: with time slices, no shadow cells (a ray per
  -- cell) unless asked: the finish must fit in one tick
  if viz_on then
    PV.capture(goal, inp, res, v1, line, a.now, C.PT2_SLICE_BY_TIME and not C.PT2_SPLIT_FULL_VIZ)
  end
  if not drive then
    if master then goal._pt2 = nil end
    -- PT2_LOW_ARMOUR_COVER: what v2 found, for attack.lua's reject text
    if inp.low_arm_cover then
      local bb = res.best
      goal._pt2_lac_res = bb and { have = bb.have, need = bb.need, kills = bb.kills }
        or { what = "no point" }
    end
    return a.sscan
  end
  local b = res.best
  local standoff = (a.sscan and a.sscan.standoff)
    or { cx = goal.standoff_fx, cy = goal.standoff_fy, mx = goal.standoff_mx, my = goal.standoff_my }
  -- the pill the tank shoots: the target, or another pill of its group
  -- whose chain kills the target (evaluate_group)
  local A = res.A or pill
  local out = V2.to_scan_result(res, A, standoff, function(mx, my)
    return shield.adjacent_friendly_pill(a.world, mx, my)
  end)
  out.num_pill_blockers = a.npb
  out.pill_wall_equiv = C.PPT_PILL_WALL_EQUIV or 3.0
  goal._pt2 = out.chain
  goal._pt2.tick = a.now
  -- PT2_DBL_STANDOFF_CLEAR_SHOT: attack.lua shoots this aim again from the
  -- tank's real square when it reaches the standoff (dblso_arrive_check)
  if dblso_aim then
    goal._pt2.dblso = { aim = dblso_aim, aim_idx = b.aim_idx, deg = b.deg,
                        so_x = b.cx, so_y = b.cy, A = { mx = A.mx, my = A.my },
                        goal_pill = { mx = pill.mx, my = pill.my } }
  end
  -- PT2_MIRROR_SAFE_TIE: this plan's point, kept by the next replan's tie
  goal._pt2.pt = b and b.px and { px = b.px, py = b.py } or nil
  -- BLITZ_COMMANDER_JOIN_BLOCKER: what the blocker search needs later (this
  -- plan's point on its ring), and whether this plan was a 2+ tank take
  -- (then it had its blocker search already)
  goal._pt2.sfb_src = b and {
    radius = a.radius, blitz2 = inp.blitz2 and true or false,
    best = { safe = b.safe, deg = b.deg, radius = b.radius, cx = b.cx, cy = b.cy,
             kills = b.kills, chain_mode = b.chain_mode, finish = b.finish } } or nil
  -- id: blocked_line_replan gives a retargeted take back its goal pill
  goal._pt2.goal_target = { mx = pill.mx, my = pill.my, id = goal.target_id }
  if A ~= pill then
    -- retarget: attack.lua takes sscan.pill as the pill for this take
    local id = inp.ids and inp.ids[A]
    if id then goal.target_id = id end
    goal.mx, goal.my = A.mx, A.my
    out.pt2_retarget = true
  end
  -- PT2_START_WHILE_BUILDING: v2's answer for this point (start_check);
  -- the hold point asks again with the live builder (M.start_now_check).
  -- The background walls (M.bg_wall) start empty on each new plan, but
  -- E5-12: a plan made after the hold (old bg.go) keeps the old missing
  -- walls (below).
  local old_bg = goal._pt2_bg
  goal._pt2_bg = nil
  if b.start_now ~= nil then
    goal._pt2.start = { ok = b.start_now, why = b.start_why, pills = b.start_pills,
                        exposure = b.exposure, shells = b.shells_through, chain = b.start_chain,
                        cx = b.cx, cy = b.cy }
  end
  -- PT2_EXTRA_COVER_WALLS: v2's extra walls for a safe point (after the
  -- rank). The builder builds them while the take goes on, only when he
  -- is free (builder.set_mode, M.bg_wall); the tank never waits for them.
  if b.extra_cover and #b.extra_cover > 0 then
    local walls = {}
    for i, w in ipairs(b.extra_cover) do walls[i] = { mx = w.mx, my = w.my } end
    local plan = {}
    for i, q in ipairs(b.plan or {}) do plan[i] = { mx = q.mx, my = q.my } end
    goal._pt2_bg = { walls = walls, plan = plan }
    goal._pt2.extra_cover = walls
    print2(string.format("PT2_EXTRA_COVER t=%d walls=%s", a.now, sq_list(walls)))
  end
  -- E5-12: a new plan during a take (the old hold was over: bg.go) keeps
  -- the old background walls that do not stand yet. The new plan's own
  -- squares are left out: its hold builds them. PT2_FINISH_IN_TAKE counts
  -- how often this happens.
  if old_bg and old_bg.go then
    goal._pt2_finish_in_take = (goal._pt2_finish_in_take or 0) + 1
    local on_plan = {}
    for _, q in ipairs(b.plan or {}) do on_plan[q.my * 256 + q.mx] = true end
    local bg = goal._pt2_bg
    local have = {}
    for _, w in ipairs(bg and bg.walls or {}) do have[w.my * 256 + w.mx] = true end
    local kept = {}
    for _, w in ipairs(old_bg.walls or {}) do
      local k = w.my * 256 + w.mx
      if not on_plan[k] and not have[k]
         and PC.slot_cover_shots(a.world, w.mx, w.my, U.ttype(w.mx, w.my)) <= 0 then
        kept[#kept + 1] = { mx = w.mx, my = w.my }
        have[k] = true
      end
    end
    if #kept > 0 then
      if not bg then
        local plan = {}
        for i, q in ipairs(b.plan or {}) do plan[i] = { mx = q.mx, my = q.my } end
        bg = { walls = {}, plan = plan }
        goal._pt2_bg = bg
      end
      for _, w in ipairs(kept) do bg.walls[#bg.walls + 1] = w end
    end
    print2(string.format("PT2_FINISH_IN_TAKE t=%d n=%d sub=%s kept=%s", a.now,
      goal._pt2_finish_in_take, tostring(goal.substate), sq_list(kept)))
  end
  -- C.BLOCKER_BUILD_CLOSEST_FIRST: the background walls go up closest to
  -- the pill first (the take's pill: goal.mx/my, after a retarget)
  if C.BLOCKER_BUILD_CLOSEST_FIRST and goal._pt2_bg and goal.mx then
    local bgw = goal._pt2_bg.walls
    local sorted, changed = PC.order_closest_first(bgw, goal.mx, goal.my)
    if changed then PC.log_blocker_order(a.now, goal.mx, goal.my, "bg_walls", bgw, sorted) end
    goal._pt2_bg.walls = sorted
  end
  -- BLITZ_BLOCKER_STANDING_COVER (2026-12-16): the pick builds nothing and
  -- the standing cover on its A ray meets the need. The blitz blocker reads
  -- this (blitz_blocker.lua) and builds nothing at this standoff.
  if #(b.plan or {}) == 0 and b.have and b.need and b.have >= b.need then
    goal._pt2.standing = { cx = b.cx, cy = b.cy, have = b.have, need = b.need }
  end
  -- PT2_REUSE_EXISTING_BLOCKERS (2026-12-06): the pick builds nothing, so
  -- its cover stands now and every plan that builds ranked below it
  if inp.reuse_blockers and #(b.plan or {}) == 0 and _G._PRINT2_ENABLED then
    print2(string.format("PT2_REUSE_BLOCKERS t=%d A=(%d,%d) so=(%.2f,%.2f) deg=%.1f kills=%d have=%s need=%s score=%.0f -> no new blocker, standing cover wins over plans that build",
      a.now, A.mx, A.my, b.cx, b.cy, b.deg, b.kills or 0, tostring(b.have), tostring(b.need), b.score or 0))
  end
  -- hold point: the tank waits here until every planned wall stands
  local h = b.hold
  if h then
    out.hold = { fx = h.fx, fy = h.fy, safe = h.safe }
    goal._pt2.hold = out.hold
  end
  -- INF_STANDOFF_GRID: the picked point on the standoff and main grids
  if inp.so_inf_on and b.px then
    local sx, sy = math.floor(b.px / 256), math.floor(b.py / 256)
    print2(string.format("INF_STANDOFF t=%d where=rank pill=(%d,%d) so=(%d,%d) inf_main=%d inf_so=%d at=%d kills=%d safe=%s",
      a.now, pill.mx, pill.my, sx, sy, cpf_influence_at(sx, sy), cpf_standoff_influence_at(sx, sy),
      inp.so_inf_at, b.kills or 0, tostring(b.safe)))
  end
  print2(string.format("PT2_DRIVE t=%d A=(%d,%d) goal_target=(%d,%d) so=(%.2f,%.2f) deg=%.1f R=%s aim=%d aimnb=%s bpt=%s wfar=%s carried=%d nudge=%d mode=%s A_hp=%d anger=%.3f armour=%d kills=%d build=%d have=%d need=%d depth=%s score=%.0f travel=%.0ft quick=%st band=%d hold=%s green_pen=%d green_pen_skip=%d travel_noA=%d noA_pts=%d",
    a.now, A.mx, A.my, pill.mx, pill.my, b.cx, b.cy, b.deg,
    string.format("%.2f", b.radius or 0), b.aim_idx,
    b.aimnb ~= nil and (b.aimnb and "1" or "0") or "-",
    b.bp_tier ~= nil and tostring(b.bp_tier) or "-", b.wall_far ~= nil and tostring(b.wall_far) or "-",
    inp.carried_pills or 0, b.nudge_wu or 0,
    mode_of(b), A.health or 0, M.anger_now(A, a.now), inp.armour or 0, b.kills, #b.plan, b.have, b.need,
    tostring(b.depth), b.score or 0, (b.score or 0) * inp.ticks_per_score,
    b.tier_min and string.format("%.0f", b.tier_min * inp.ticks_per_score) or "-", inp.travel_band_ticks,
    h and string.format("(%.2f,%.2f)%s", h.fx, h.fy, h.safe and "" or ":UNSAFE:" .. tostring(h.why)) or "-",
    inp.pen_n or 0, inp.pen_skip_n or 0, noA_n > 0 and 1 or 0, noA_n))
  return out
end

-- ── BLITZ_COMMANDER_JOIN_BLOCKER (Andrew 2026-12-08) ─────────────────────
-- A blitz commander plans its standoff as a solo take (no 2+ tank take
-- yet, so no blocker search). When the first soldier joins, the commander
-- does not plan its standoff again, "but it can nudge the same amount as
-- soldiers do to get a better blocker if it wants". So: only the blocker
-- search (pilltake_v2.sfb), at the commander's standoff now and up to 2
-- degrees each side on the same ring, with its carried pills. attack.lua
-- (M.blitz_cmdr_join_blocker) owns the gate, the once-only mark and the
-- moved-spot test.
-- Returns a job for M.cmdr_join_commit when the search found a blocker
-- point, else nil and why (the plan stays as it is). One PT2_SFB line
-- (print2) with why=commander_join res=<the search's why>.
function M.cmdr_join_search(state, goal, info, world, pill, now)
  local src = goal and goal._pt2 and goal._pt2.sfb_src
  if not (src and src.best) then return nil, "no_plan" end
  if src.blitz2 then return nil, "planned_blitz2" end
  local b0 = src.best
  if not (b0.safe and b0.deg and b0.radius) then return nil, "no_safe" end
  local npb = math.min(info.carried_pills or 0, C.PPT_PILL_BLOCKERS_MAX or 2)
  if npb <= 0 then return nil, "no_pills" end
  local no_builder = (info.man_status == C.LGM_DEAD)
  local a = { state = state, goal = goal, info = info, world = world, pill = pill, sscan = nil,
              no_builder = no_builder, npb = npb, radius = src.radius, now = now }
  local t0 = clock_us()
  local inp = M.build_inp(state, goal, info, world, pill, no_builder, npb, src.radius, now)
  if not inp then return nil, "no_inp" end
  sfb_prep(inp, a)
  if not inp.sfb_npb then return nil, "off" end
  -- the standoff now: the plan's point on its ring, or (moved since the
  -- plan) its own bearing and distance round A
  local best = {}
  for k, v in pairs(b0) do best[k] = v end
  local sx, sy = goal.standoff_fx, goal.standoff_fy
  if sx and sy and (math.abs(sx - (b0.cx or sx)) > 0.01 or math.abs(sy - (b0.cy or sy)) > 0.01) then
    local dx, dy = sx - (inp.A.mx + 0.5), sy - (inp.A.my + 0.5)
    local d = sqrt(dx * dx + dy * dy)
    if d < 0.5 then return nil, "on_pill" end
    best.deg, best.radius, best.cx, best.cy = math.deg(math.atan2(dx, -dy)) % 360, d, sx, sy
  end
  local res = { best = best, A = inp.A, inp = inp }
  local r2, L = sfb_run(a, inp, res, "commander_join")
  if r2 == res or not (r2 and r2.best and r2.best.safe) then return nil, (L and L.why) or "none" end
  -- finish() must not search again
  inp.sfb_npb = nil
  return { a = a, inp = inp, res = r2, fin = r2.best, L = L, cost = clock_us() - t0 }
end

-- The job's plan becomes the take's plan (goal._pt2 and the rest, as a
-- plan's finish() does). Returns the scan result for goal._shield_scan.
function M.cmdr_join_commit(job)
  return finish(job.a, job.inp, job.res, job.cost)
end

-- ── PT2_START_WHILE_BUILDING (E4): the hold point check ─────────────────
-- attack.lua's v2 wall hold calls this while planned walls are missing.
-- v2 said the point may start (goal._pt2.start.ok); this asks again with
-- what the bot sees now: the builder's place (on the ground, else the
-- tank), the missing walls in the hold's build order, the builder's own
-- trip ticks (cpathfinder.lgm_travel_ticks_map, as LAST_WALL_EARLY), each
-- start pill's anger now and the cover on its ray that stands now (v2's
-- cover_now plus the planned walls of that ray already up). On a yes the
-- missing walls go to goal._pt2_bg: the builder builds them while the take
-- goes on (M.bg_wall). Asked at most every START_CHECK_TICKS.
M.START_CHECK_TICKS = 10
local PS = require("pt2_start")


local function wall_up(world, mx, my)
  return PC.slot_cover_shots(world, mx, my, U.ttype(mx, my)) > 0
end

-- PT2_START_ANGER_RISE at the hold point: v2's chain (start_check) with
-- the live pills, anger and walls. A planned wall that stands now covers
-- from tick 0; a missing one from its finish tick (the order of `walls`,
-- each later trip from the tank). A dead chain pill neither fires nor is
-- hit.
function M.rise_now(chain, world, info, now, walls, ox, oy, exp, x)
  local ts = PS.wall_ticks(ox, oy, walls, lgm_ticks, x and x.lgm_build_ticks,
    bit.rshift(info.tankx or 0, 8), bit.rshift(info.tanky or 0, 8)) or {}
  local wt = {}
  for i, w in ipairs(walls) do wt[w.my * 256 + w.mx] = ts[i] end
  local entries = {}
  for k, c in ipairs(chain) do
    local p = PC.pill_on_square(world, c.mx, c.my)
    local e = { to = c.to, cover_now = c.cover_now, planned = c.planned, count = c.count }
    if p and (p.health or 0) > 0 then
      e.speed = PS.pill_interval(M.anger_now(p, now), C.PILL_ANGER_BUMP,
        x.pill_attack_ticks, x.pill_attack_min_ticks, x.pill_angry_divisor)
    else
      e.speed, e.off = x.pill_attack_ticks or 100, true
    end
    entries[k] = e
  end
  local A = chain[1]
  local o = { attack_ticks = x.pill_attack_ticks, min_ticks = x.pill_attack_min_ticks,
              divisor = x.pill_angry_divisor, cooldown = x.pill_cooldown_ticks,
              tank_reload = x.reload,
              flight = A and PS.flight_ticks(info.tankx or 0, info.tanky or 0, A.mx, A.my, x.shell_speed) or 0 }
  return (PS.rise_chain(entries, exp, function(mx, my)
    local t = wt[my * 256 + mx]
    if t then return t end
    if wall_up(world, mx, my) then return 0 end
    return nil
  end, o))
end

-- The trees the planned squares of a take need: a v2 plan square marked
-- pt2_kind "pill" (to_scan_result) is a carried pill drop, which costs
-- PILL_PLACE_TREE_COST (the engine's LGM_COST_PILLNEW), not a wall.
-- A v1 square (no pt2_kind) counts as a wall, as before.
function M.plan_trees(pots)
  local n = 0
  for _, p in ipairs(pots or {}) do
    if p.pt2_kind == "pill" then n = n + (C.PILL_PLACE_TREE_COST or 4)
    else n = n + (C.WALL_SHIELD_BUILD_COST or 2) end
  end
  return n
end

-- PT2_START_BUILDER_SAFE: does a predicted pill shell kill the builder on
-- his remaining wall trips (out, build, home; pt2_start.trip_timeline, the
-- same trips as exposure_ticks) if the take starts now? The shell model is
-- quick_repair's (Rule 2): every live non-friendly pill whose range reaches
-- the tank's point (the start record's cx, cy, else the tank now) fires at
-- it, the first shell at its next fire tick (quick_repair.pill_next_fire),
-- then one per reload at its anger now (pt2_start.pill_interval). Each shell
-- explodes where the engine ends it (quick_repair.shell_end): on the first
-- square that stops it, a planned wall included from the tick the builder
-- reaches it (lgmDoWork puts the wall up on arrival), else on the tank or at
-- the end of its range. It kills him if he is there then
-- (quick_repair.blast_catches_man: on that square for a square hit, else
-- in the blast area). Returns nil (safe) or
-- { id, t (ticks from now), sq_mx, sq_my, ex, ey, lx, ly }.
-- opts (all optional):
--   legs, home: the builder's timeline (pt2_start.trip_timeline's form)
--     in place of the trips to `walls` from (ox, oy);
--   tx, ty: the tank's point (tiles) in place of the start record's;
--   fire = true: the tank shoots the target pill (goal.mx, goal.my) from
--     the next tick. Each tank shell lands after its flight
--     (pt2_start.flight_ticks) and one tank reload (x.reload) after the
--     one before; each landed shell is one more hit on that pill, so its
--     reload is pt2_start.pill_interval at its anger now plus one
--     PILL_ANGER_BUMP per landed hit (the same ladder as rise_shells).
--     The pill fires when the ticks since its last shot reach the reload
--     of that tick.
-- PT2_START_BUILDER_SAFE: does a hostile pill shell already in flight
-- (info.objects, owner 255) kill the builder on his trip (legs, home: ticks
-- from now)? run_c4: the hold said "safe -> go" on the tick the pill fired,
-- because only the pill's NEXT shots were looked at; the shell it had just
-- fired killed him 12 to 22 ticks later. Each shell flies SHELL_SPEED a tick
-- along its angle for the rest of its life (shells_on_blocker's flight).
-- It stops on a square that stops shells (danger.shell_stops_on, or a trip
-- wall up by then: up_at) or on our tank (TANK_HIT_RADIUS_WU), else it
-- bursts at the end of its life. Returns builder_trip_hit's hit or nil.
function M.inflight_hit(world, info, legs, home, up_at)
  local QR = require("quick_repair")
  local danger = require("danger")
  local N = C.LGM_SHELL_PREDICT_TICKS or 63
  local spd = (C.SHELL_SPEED or 32) / 256
  local tx, ty = (info.tankx or 0) / 256, (info.tanky or 0) / 256
  local tr = (C.TANK_HIT_RADIUS_WU or 112) / 256
  for _, ob in ipairs(info.objects or {}) do
    if ob.type == (OBJECT_SHOT or 1) and (ob.owner or 255) == 255 and (ob.info or 0) ~= 0
       and ob.x and ob.y then
      local life = ob.life
      local moves = (type(life) == "number" and life >= 0 and life <= N) and life or N
      local vx = U.bsin_f(ob.angle or 0) * spd
      local vy = -U.bcos_f(ob.angle or 0) * spd
      local sx, sy = ob.x / 256, ob.y / 256
      local smx0, smy0 = floor(sx), floor(sy)
      local e
      for k = 1, moves do
        if k > home then break end
        sx, sy = sx + vx, sy + vy
        local mx, my = floor(sx), floor(sy)
        local t = up_at[my * 256 + mx]
        -- The square the shell is in now is skipped for what stops shells
        -- now (it is flying out of it), but not for a trip wall that goes
        -- up later (run_c6 diag_s: the wall went up 3 ticks after the
        -- check with the shell still in its square, and killed him).
        local start = mx == smx0 and my == smy0
        if (not start and danger.shell_stops_on(world, mx, my))
           or (t ~= nil and k >= t and (not start or t >= 1)) then
          e = { t = k, ex = mx + 0.5, ey = my + 0.5, sq_mx = mx, sq_my = my, how = "square" }
          break
        end
        local dx, dy = sx - tx, sy - ty
        if dx * dx + dy * dy <= tr * tr then
          e = { t = k, ex = sx, ey = sy, how = "tank" }
          break
        end
        if k == moves then e = { t = k, ex = sx, ey = sy, how = "range" } end
      end
      if e and e.t <= home then
        local lx, ly = PS.man_at(legs, e.t)
        if lx and QR.blast_catches_man(e, lx, ly) then
          return { id = "shell", t = e.t, sq_mx = e.sq_mx, sq_my = e.sq_my,
                   ex = e.ex, ey = e.ey, lx = lx, ly = ly, how = e.how }
        end
      end
    end
  end
  return nil
end

-- run_c7: the tick pill p first sees our tank on its straight drive from
-- where it is now to (tx, ty) (tiles), or nil: the tank is in range now
-- (the pill could see it at any tick, for example out of trees), it never
-- comes in range on that line, or the drive cannot be made. range in tiles.
function M.sight_tick(p, info, tx, ty, range, now)
  local ax, ay = (info.tankx or 0) / 256.0, (info.tanky or 0) / 256.0
  local px, py = p.mx + 0.5, p.my + 0.5
  local dx, dy = tx - ax, ty - ay
  local fx, fy = ax - px, ay - py
  local a = dx * dx + dy * dy
  local b = 2 * (fx * dx + fy * dy)
  local c = fx * fx + fy * fy - range * range
  local s
  if c <= 0 then return nil
  elseif a > 0 then
    local disc = b * b - 4 * a * c
    if disc < 0 then return nil end
    s = (-b - math.sqrt(disc)) / (2 * a)
    if s < 0 or s > 1 then return nil end
  else
    return nil
  end
  local emx, emy = floor(ax + dx * s), floor(ay + dy * s)
  local amx, amy = floor(ax), floor(ay)
  local d = 1
  if emx ~= amx or emy ~= amy then
    d = cpf.estimate_tank_travel_ticks(amx, amy, emx, emy, info.inboat and 1 or 0)
    if not d or d < 0 then return nil end
    if d < 1 then d = 1 end
  end
  return now + d
end

function M.builder_trip_hit(goal, world, info, now, walls, ox, oy, x, opts)
  opts = opts or {}
  local QR = require("quick_repair")
  local tmx, tmy = bit.rshift(info.tankx or 0, 8), bit.rshift(info.tanky or 0, 8)
  local legs, home = opts.legs, opts.home
  if not legs then
    legs, home = PS.trip_timeline(ox, oy, walls, lgm_ticks, x and x.lgm_build_ticks, tmx, tmy)
  end
  if not legs or not home or home <= 0 then return nil end
  local st = goal._pt2 and goal._pt2.start
  local tx, ty = (info.tankx or 0) / 256.0, (info.tanky or 0) / 256.0
  if opts.tx and opts.ty then tx, ty = opts.tx, opts.ty
  elseif st and st.cx and st.cy then tx, ty = st.cx, st.cy end
  local range = (x.pill_range or 2048) / 256
  local bump = C.PILL_ANGER_BUMP
  -- the tank's shells on the target pill (opts.fire)
  local hit_flight, hit_reload
  if opts.fire and goal.mx and goal.my then
    hit_flight = PS.flight_ticks(info.tankx or 0, info.tanky or 0, goal.mx, goal.my,
                                 x.shell_speed) or 0
    hit_reload = x.reload or 13
    if hit_reload < 1 then hit_reload = 1 end
  end
  -- the tick each missing wall goes up (arrival)
  local up_at = {}
  for _, L in ipairs(legs) do
    if L.kind == "build" then
      up_at[floor(L.y0) * 256 + floor(L.x0)] = L.t0
    end
  end
  local fl = M.inflight_hit(world, info, legs, home, up_at)
  if fl then return fl end
  local guns = QR.guns_at(world, tx, ty, range)
  -- The fire ticks of gun g in the trip (absolute, f - now <= home).
  -- extra: the predicted hits on g by the other guns' shells
  -- (QR.cross_pill_hits), or nil.
  local function gun_fires(g, extra)
    local nxt, _, last = QR.pill_next_fire(g.p, info, now, x)
    local a0 = M.anger_now(g.p, now)
    local shot_at = hit_flight and g.p.mx == goal.mx and g.p.my == goal.my
    -- run_c7: with the pill's hits seen (world.lua _eng_hits), its reload
    -- is the engine's ladder (pt2_start.engine_reload) from those hits plus
    -- the tank's shells that land in the trip, not the brain's anger.
    -- run_c12 gap_n: and plus the other pills' shells that hit it (a double
    -- take: the take target's shells at the tank hit the other pill). With
    -- such hits and none seen, the ladder starts calm.
    local eh = g.p._eng_hits
    if not eh and extra and #extra > 0 then eh = {} end
    local more
    if eh and (shot_at or extra) then
      more = {}
      if shot_at then
        local h = now + 1 + hit_flight
        while h <= now + home do more[#more + 1] = h; h = h + hit_reload end
      end
      for i = 1, #(extra or {}) do more[#more + 1] = extra[i] end
    end
    -- this pill's reload at tick t (ticks from now)
    -- opts.iv[pill key] (C.BASE_SHIELD_V2_SCHED, 2026-12-06): the interval
    -- measured from the pill's last two fires; it overrides the anger model
    -- (only with the tank not firing at this pill).
    local miv = opts.iv and not shot_at and opts.iv[g.p.my * 256 + g.p.mx]
    local function iv_at(t)
      if miv then return miv end
      if eh then return PS.engine_reload(eh, now + t, x, more) end
      local a = a0
      if shot_at and t >= 1 + hit_flight then
        a = a + bump * (floor((t - 1 - hit_flight) / hit_reload) + 1)
      end
      local iv = PS.pill_interval(a, bump, x.pill_attack_ticks,
        x.pill_attack_min_ticks, x.pill_angry_divisor)
      if not iv or iv < 1 then iv = 1 end
      return iv
    end
    -- its first fire tick at or after `from` (absolute), its last at `prev`
    local function next_fire(from, prev)
      if not prev then return from end
      local t = from
      while t - now <= home and t - prev < iv_at(t - now) do t = t + 1 end
      return t
    end
    -- run_c6 (pillbox.c justSeen): when no shell of this pill was seen
    -- since it first saw our tank, its reload started from 0 on that tick
    -- and it fires once a reload from then. Its last fire is the latest
    -- such tick at or before now (the sight tick itself before the first).
    local since = g.p._tank_seen_since
    -- run_c7: the pill does not see the tank yet and no shell of it was
    -- seen. The tank drives from where it is now to its point (tx, ty); the
    -- pill sees it from the first square of that straight drive inside its
    -- range, at the tank's drive time there (cpathfinder's straight-line
    -- estimate). Its first shell is one reload after that.
    if not since and not last then
      local s0 = M.sight_tick(g.p, info, tx, ty, range, now)
      if s0 then last, nxt = s0, nil end
    end
    if since and since <= now and (not last or since > last) then
      local iv0 = iv_at(0)
      last = since + floor((now - since) / iv0) * iv0
      nxt = nil
    end
    local f = next_fire(now + 1, last)
    if nxt and nxt < f then f = nxt end
    local out = {}
    while f - now <= home do
      out[#out + 1] = f
      f = next_fire(f + 1, f)
    end
    return out
  end
  local fires0 = {}
  for gi = 1, #guns do fires0[gi] = gun_fires(guns[gi], nil) end
  for gi = 1, #guns do
    local g = guns[gi]
    local fires = fires0[gi]
    local extra = QR.cross_pill_hits(world, info, guns, fires0, gi, tx, ty, range, now, home)
    if #extra > 0 then fires = gun_fires(g, extra) end
    for fi = 1, #fires do
      local f = fires[fi]
      local f0 = f - now
      local e = QR.shell_end(world, g, tx, ty, range, function(mx, my, k)
        local t = up_at[my * 256 + mx]
        return t ~= nil and f0 + k >= t
      end)
      local at = f0 + e.t
      if at <= home then
        local lx, ly = PS.man_at(legs, at)
        if lx and QR.blast_catches_man(e, lx, ly) then
          return { id = g.id, t = at, sq_mx = e.sq_mx, sq_my = e.sq_my,
                   ex = e.ex, ey = e.ey, lx = lx, ly = ly, how = e.how,
                   cross = (#extra > 0) and #extra or nil }
        end
      end
    end
  end
  return nil
end

-- PT2_START_BUILDER_SAFE once the hold is over (run_c3_beside_e): the
-- builder's current take trip. When he is out (LGM_MOVING) on a take wall
-- (state._wall_shield_dispatch: a background wall, a wall_shield wall or a
-- planned wall), the rest of his trip from where he is now: out to the
-- wall, build, home (the wall is not up yet); build, home (he is on it);
-- or home (the wall stands and he is off it). A build under way counts as
-- a whole LGM_BUILD_TIME. Returns legs, home (pt2_start.trip_timeline's
-- form) or nil.
function M.current_trip(state, goal, world, info, now)
  if info.man_status ~= C.LGM_MOVING then return nil end
  local d = state and state._wall_shield_dispatch
  if not d or not d.wx or goal.kind ~= "attack_pill" then return nil end
  -- run_c9 (all five diag runs): a builder pool job sent after that wall
  -- order (a quick repair of a blocker) is his trip now, not the wall. The
  -- old wall order stays on state, so without this test his repair trip was
  -- judged as a take wall trip and the take held its fire for about 50 ticks
  -- one shell short of the kill. The quick repair judged that trip itself.
  local job = state._bp_job
  if job and job.dispatch_tick and job.dispatch_tick >= (d.tick or 0) then
    return nil
  end
  local mx, my = bit.rshift(info.man_x or 0, 8), bit.rshift(info.man_y or 0, 8)
  local tmx, tmy = bit.rshift(info.tankx or 0, 8), bit.rshift(info.tanky or 0, 8)
  local up = wall_up(world, d.wx, d.wy)
  local on = mx == d.wx and my == d.wy
  -- The estimate below counts a whole LGM_BUILD_TIME from now while he is
  -- on the wall, and walks him home in a straight line at the lgm_ticks
  -- pace. run_c4 beside_n: the walk home from the wall (122,116) to the
  -- tank at (120,113) runs into our own new pill at (121,115), so the
  -- engine walk is not that line. So when the brain tracks him
  -- (danger.own_builder_timeline: his real arrival, the rest of his stay,
  -- the engine's own walk home) that is his trip, up to
  -- BUILDER_POOL_LGM_STUCK_TICKS ahead. The wall goes up the first tick he
  -- is inside the engine's goal box (LGM_MIN_GOAL .. LGM_MAX_GOAL, 16 WU
  -- on each axis from the square centre) while it is not up yet; entering
  -- the square is not enough (run_c6 diag_s).
  if now then
    local cap = C.BUILDER_POOL_LGM_STUCK_TICKS or 150
    local tl = require("danger").own_builder_timeline(state, info, now, cap)
    if tl then
      local legs, home, built = {}, cap, up
      for t = 0, cap - 1 do
        local a, b = tl[t], tl[t + 1]
        if not a then home = t; break end
        if not built and math.abs(a[1] - (d.wx + 0.5)) * 256 <= 16
           and math.abs(a[2] - (d.wy + 0.5)) * 256 <= 16 then
          built = true
          legs[#legs + 1] = { t0 = t, t1 = t, x0 = d.wx + 0.5, y0 = d.wy + 0.5,
                              x1 = d.wx + 0.5, y1 = d.wy + 0.5, kind = "build", i = 1 }
        end
        b = b or a
        legs[#legs + 1] = { t0 = t, t1 = t + 1, x0 = a[1], y0 = a[2],
                            x1 = b[1], y1 = b[2], kind = "back", i = 1 }
        if not tl[t + 1] then home = t + 1; break end
      end
      return legs, home
    end
  end
  local build = PS.build_ticks(info.rules)
  if not up and not on then
    return PS.trip_timeline(mx, my, { { mx = d.wx, my = d.wy } }, lgm_ticks, build, tmx, tmy)
  end
  local lx, ly = (info.man_x or 0) / 256.0, (info.man_y or 0) / 256.0
  local legs, t = {}, 0
  if on then
    legs[1] = { t0 = 0, t1 = build, x0 = d.wx + 0.5, y0 = d.wy + 0.5,
                x1 = d.wx + 0.5, y1 = d.wy + 0.5, kind = "build", i = 1 }
    t = build
    lx, ly = d.wx + 0.5, d.wy + 0.5
  end
  local back = PS.trip_ticks(mx, my, tmx, tmy, lgm_ticks, mx, my)
  if not back then return nil end
  legs[#legs + 1] = { t0 = t, t1 = t + back, x0 = lx, y0 = ly,
                      x1 = tmx + 0.5, y1 = tmy + 0.5, kind = "back", i = 1 }
  return legs, t + back
end

-- Log a builder-safety answer once per change. what: "fire" (the fire
-- hold), "bg_wall=(x,y)" (a background wall trip) or "shield_wall=(x,y)"
-- (a take wall trip). act: the unsafe answer's action ("wait" if nil).
local function bsafe_log(goal, now, what, hit, act)
  local key = ""
  if hit then
    key = string.format("%s:%s:%s", tostring(hit.id), tostring(hit.sq_mx or floor(hit.ex)),
                        tostring(hit.sq_my or floor(hit.ey)))
  end
  local tag = what .. "|" .. key
  local field = what == "fire" and "_pt2_bsafe_fire"
    or what == "fs_fire" and "_pt2_bsafe_fs"   -- PT2_FAST_SETUP_BUILDER_SAFE
    or (what:sub(1, 12) == "shield_wall=" and "_pt2_bsafe_shield" or "_pt2_bsafe_bg")
  local was = goal[field]
  if was == tag then return end
  goal[field] = tag
  if hit then
    print2(string.format("PT2_START t=%d %s builder unsafe (pill #%s shell at %+dt hits (%d,%d)"
      .. " builder at (%d,%d)) -> %s",
      now, what, tostring(hit.id), hit.t, hit.sq_mx or floor(hit.ex), hit.sq_my or floor(hit.ey),
      floor(hit.lx), floor(hit.ly), act or "wait"))
  elseif was and was:sub(-1) ~= "|" then
    print2(string.format("PT2_START t=%d %s builder safe -> go", now, what))
  end
end

-- PT2_START_BUILDER_SAFE: hold the take's fire? True when the builder is
-- out on a take wall (M.current_trip) and a pill shell kills him on the rest
-- of his trip with the tank firing at the target pill (builder_trip_hit,
-- fire = true). The caller stays in its pre-fire substate and asks again
-- next tick. what: the log name ("fire" if nil; fast setup's run fire
-- passes "fs_fire", PT2_FAST_SETUP_BUILDER_SAFE).
function M.builder_fire_hold(state, goal, world, info, now, what)
  if not C.PT2_START_BUILDER_SAFE then return false end
  local legs, home = M.current_trip(state, goal, world, info, now)
  local hit
  if legs then
    local x = require("live_physics").context(info, {})
    hit = M.builder_trip_hit(goal, world, info, now, {}, 0, 0, x,
      { legs = legs, home = home, fire = true,
        tx = (info.tankx or 0) / 256.0, ty = (info.tanky or 0) / 256.0 })
  end
  bsafe_log(goal, now, what or "fire", hit)
  return hit ~= nil
end

-- PT2_START_BUILDER_SAFE: may the builder go out to background wall w
-- (M.bg_wall) now? The take fires during his trip, or soon, so the trip
-- (tank square to w, build, home) is judged with the tank firing at the
-- target pill. False = keep him in this tick. The tank never waits for a
-- background wall, so the take goes on without it.
function M.bg_trip_ok(state, goal, world, info, now, w)
  if not C.PT2_START_BUILDER_SAFE then return true end
  local x = require("live_physics").context(info, {})
  local tmx, tmy = bit.rshift(info.tankx or 0, 8), bit.rshift(info.tanky or 0, 8)
  -- The guns fire at the tank where it is now (as the fire hold and
  -- shield_wall_ok judge it), not at the start record's point (dt_demo d1
  -- beside_sw, Nov 24: judged from (119,124) "safe" at t=329, the tank at
  -- (120,122); the fire hold at t=330 saw pill #0's shell hit him at +65t).
  local hit = M.builder_trip_hit(goal, world, info, now, { w }, tmx, tmy, x,
    { fire = true, tx = (info.tankx or 0) / 256.0, ty = (info.tanky or 0) / 256.0 })
  bsafe_log(goal, now, string.format("bg_wall=(%d,%d)", w.mx, w.my), hit)
  return hit == nil
end

-- PT2_START_BUILDER_SAFE (Nov 24, Andrew's option a): may the builder go
-- out from the tank to the take's own wall w (a v2 take's wall_shield wall)
-- now? His trip (tank square to w, build, home) is judged as a background
-- wall's: pill shells in flight, and every pill in range of the tank firing
-- at it by itself (no tank fire needed); the tank's own fire counts only
-- when the take may start while he builds (the start check passed). Unsafe:
-- he stays in and w is dropped from the take's wall list (not waited for);
-- the take goes on with its other blockers. A dropped wall stays dropped
-- for that wall list; a new plan (a new list) checks it again.
function M.shield_wall_ok(state, goal, world, info, now, w)
  if not C.PT2_START_BUILDER_SAFE then return true end
  if M.shield_wall_skipped(goal, w.mx, w.my) then return false end
  local x = require("live_physics").context(info, {})
  local tmx, tmy = bit.rshift(info.tankx or 0, 8), bit.rshift(info.tanky or 0, 8)
  local st = goal._pt2 and goal._pt2.start
  local hit = M.builder_trip_hit(goal, world, info, now, { { mx = w.mx, my = w.my } }, tmx, tmy, x,
    { fire = (st and st.ok) and true or false,
      tx = (info.tankx or 0) / 256.0, ty = (info.tanky or 0) / 256.0 })
  if not hit then return true end
  local sk = goal._pt2_shield_skip
  if not sk or sk.list ~= goal._wall_build_list then
    sk = { list = goal._wall_build_list, sq = {} }
    goal._pt2_shield_skip = sk
  end
  sk.sq[w.my * 256 + w.mx] = true
  bsafe_log(goal, now, string.format("shield_wall=(%d,%d)", w.mx, w.my), hit, "skip")
  return false
end

-- Was the take wall (mx, my) dropped from this wall list (shield_wall_ok)?
function M.shield_wall_skipped(goal, mx, my)
  local sk = goal._pt2_shield_skip
  return (sk and sk.list == goal._wall_build_list and sk.sq[my * 256 + mx]) and true or false
end

-- ── PT2_DBL_NEED_BLOCKER (Andrew 2026-12-18) ─────────────────────────────
-- "A double take needs a blocker. If there's no blocker built, or no blocker
-- used from a wall or ally pill already placed, it should abort."
-- Per pill (Andrew 2026-12-18, the g29 case: pill #7 off the chain also
-- reached the firing spot): at fire time each pill that can hit the firing
-- spot needs its own blocker. That is each chain pill still alive and each
-- other pill in range. The test is v2's own (judge, on the map as it is now,
-- with no planned squares): its rays from each pill in range to the spot.
-- A pill's ray is blocked when:
--   * its shot dies before the spot (hit "reach"), or
--   * it is a chain pill whose next chain pill takes its shells (v2's link
--     cover: the plan kills it first, it cannot fire past its link), or
--   * a wall, half wall or ally pill stands on it (cover > 0), or
--   * v2 says it is covered (ok).
-- One pill with no blocker: abort.
-- When v2 cannot judge the spot (no aim, A out of range), the plain rule
-- below: one planned square up, or one existing wall / ally pill the plan
-- uses still up. The scan's existing blocker kinds (to_scan_result KIND_V1)
-- that count: a wall, a half wall, an ally pill. A boat or a forest is no
-- blocker in the plain rule.
local DBL_BLOCKER_KIND = { wall_full = true, wall_half = true, friendly_pill = true }

-- The take's planned squares (the build queue, else the scan's plan) and
-- the existing blockers the plan uses (the scan's blockers on a pill's ray
-- to the tank), from goal._shield_scan.
local function dbl_squares(goal)
  local sc = goal._shield_scan
  local w = sc and sc.best
  local aim = w and w.best_aim_idx and w.aims and w.aims[w.best_aim_idx]
  local planned = goal._wall_build_list or (aim and aim.potential_blockers) or {}
  return planned, (aim and aim.blockers) or {}, w and w.best_aim_idx
end

-- v2's rays at the take's firing spot, on the map as it is now (no planned
-- squares). The spot: this plan's point (goal._pt2.pt), else the standoff.
-- Returns the judge's record and the inp, or nil and why. Tests replace it.
function M.dbl_judge(state, goal, info, world, now)
  local pt = goal._pt2 and goal._pt2.pt
  local px, py
  if pt and pt.px then
    px, py = floor(pt.px), floor(pt.py)
  elseif goal.standoff_fx and goal.standoff_fy then
    px, py = floor(goal.standoff_fx * 256 + 0.5), floor(goal.standoff_fy * 256 + 0.5)
  end
  if not px then return nil, "no_spot" end
  if not (world and info) then return nil, "no_world" end
  local pill = (goal.target_id and world.pills and world.pills[goal.target_id])
               or { mx = goal.mx, my = goal.my }
  local inp = M.build_inp(state or {}, goal, info, world, pill,
                          info.man_status == C.LGM_DEAD, 0, nil, now)
  if not inp then return nil, "no_target" end
  local ev = inp._pt2_ev or V2
  local _, _, aim = dbl_squares(goal)
  local why, rec = ev.judge(inp, px, py, nil, aim)
  if not rec and aim then why, rec = ev.judge(inp, px, py, nil, nil) end
  if not rec then return nil, tostring(why) end
  return rec, inp
end

-- One ray of v2's record: blocked (see above)? The link cover is the
-- judge's own, or the plan's: the ray's link is the next pill of the plan's
-- chain (goal._pt2.ids), in case the judge's chain is shorter now (a knob
-- that cuts chains in build_inp). Returns the reason, or nil.
local function dbl_ray_blocked(r, inp, at)
  if r.hit == "reach" then return "reach" end
  if r.link_cover then return "link" end
  local ids = inp and inp.ids
  local i = ids and r.X and at[ids[r.X]]
  local j = ids and r.link and at[ids[r.link]]
  if i and j and j == i + 1 then return "link" end
  if (r.cover or 0) > 0 then return string.format("cover=%d", r.cover) end
  if r.ok then return "ok" end
  return nil
end

-- Is this a v2 double take about to fire with a pill left unblocked?
-- Returns nil when the take may go on (knob off, not a v2 double take, a
-- blitz or CHARGE NOW, or each pill in range is blocked), else a table
-- { unblocked, blocked, chain, mode } and one PT2_DBL_NO_BLOCKER line
-- (print2) with `act` (what the caller does). state and info may be nil
-- (then the plain rule).
function M.dbl_no_blocker(goal, world, now, where, act, state, info)
  if not C.PT2_DBL_NEED_BLOCKER then return nil end
  local ch = goal and goal._pt2
  if not ch or (ch.kills or 0) < 2 then return nil end
  -- a chain past its first pill shoots on from its spot (chain_next)
  if (ch.step or 1) > 1 then return nil end
  if goal._blitz or goal._charge_now then return nil end
  local chain = table.concat(ch.pills or {}, "-")
  local rec, inp
  if info then rec, inp = M.dbl_judge(state, goal, info, world, now) end
  if rec then
    local OLD = require("pilltake_v2_old")   -- pill_name (v2 uses it too)
    local at = {}
    for i, id in ipairs(ch.ids or {}) do at[id] = i end
    local un, ok = {}, {}
    for _, r in ipairs(rec.rays or {}) do
      local name = "#" .. OLD.pill_name(inp, r.X or {})
      local why = dbl_ray_blocked(r, inp, at)
      if why then
        ok[#ok + 1] = name .. "(" .. why .. ")"
      else
        un[#un + 1] = name
      end
    end
    if #un == 0 then return nil end
    if BRAIN_DEBUG_MODE then
      print2(string.format("PT2_DBL_NO_BLOCKER t=%d chain=%s kills=%d unblocked=%s blocked=%s where=%s -> %s",
        now, chain, ch.kills or 0, table.concat(un, ","), #ok > 0 and table.concat(ok, ",") or "-",
        tostring(where), tostring(act)))
    end
    return { unblocked = un, blocked = ok, chain = chain, mode = "per_pill" }
  end
  -- the plain rule: v2 could not judge the spot (inp = why)
  local planned, existing = dbl_squares(goal)
  local built = 0
  for _, p in ipairs(planned) do
    if wall_up(world, p.mx, p.my) then built = built + 1 end
  end
  local ex = 0
  for _, b in ipairs(existing) do
    if DBL_BLOCKER_KIND[b.kind] and wall_up(world, b.mx, b.my) then ex = ex + 1 end
  end
  if built > 0 or ex > 0 then return nil end
  if BRAIN_DEBUG_MODE then
    print2(string.format("PT2_DBL_NO_BLOCKER t=%d chain=%s kills=%d plain(%s) built=%d/%d existing=0/%d where=%s -> %s",
      now, chain, ch.kills or 0, tostring(inp or "no_info"), built, #planned, #existing,
      tostring(where), tostring(act)))
  end
  return { built = built, n = #planned, existing = ex, chain = chain, mode = "plain" }
end

function M.start_now_check(goal, world, info, now, list, state)
  if C.PT2_START_WHILE_BUILDING == false then return false end
  local st = goal._pt2 and goal._pt2.start
  if not st or not st.ok then return false end
  if goal._pt2_start_tick and now - goal._pt2_start_tick < M.START_CHECK_TICKS then return false end
  goal._pt2_start_tick = now
  -- PT2_DBL_NEED_BLOCKER: a double take starts only once a blocker stands;
  -- until then the builder keeps building (no early start)
  if M.dbl_no_blocker(goal, world, now, "start_while_building", "wait (no early start)", state, info) then
    return false
  end
  local walls = {}
  for _, p in ipairs(list) do
    if not wall_up(world, p.mx, p.my) then
      -- A planned pill drop is placed by the hold only: a background
      -- wall never places a carried pill (E5-10), so the take waits for it.
      if p.pt2_kind == "pill" then
        print2(string.format("PT2_START t=%d pill drop (%d,%d) not down -> wait", now, p.mx, p.my))
        return false
      end
      walls[#walls + 1] = { mx = p.mx, my = p.my }
    end
  end
  if #walls == 0 then return false end
  -- E4-6: a dead builder builds no wall: no start
  if info.man_status == C.LGM_DEAD then
    print2(string.format("PT2_START t=%d missing=%d builder dead -> wait", now, #walls))
    return false
  end
  local ox, oy
  if info.man_status ~= C.LGM_INTANK and info.man_x and info.man_y then
    ox, oy = bit.rshift(info.man_x, 8), bit.rshift(info.man_y, 8)
  else
    ox, oy = bit.rshift(info.tankx or 0, 8), bit.rshift(info.tanky or 0, 8)
  end
  -- E4-1: each later wall's order starts at the tank
  local x = require("live_physics").context(info, {})
  local exp = PS.exposure_ticks(ox, oy, walls, lgm_ticks, x.lgm_build_ticks,
    bit.rshift(info.tankx or 0, 8), bit.rshift(info.tanky or 0, 8))
  if not exp then
    print2(string.format("PT2_START t=%d missing=%d from=(%d,%d) a trip cannot be made -> wait", now, #walls, ox, oy))
    return false
  end
  local shells = 0
  if st.chain and PS.rise_on() then
    shells = M.rise_now(st.chain, world, info, now, walls, ox, oy, exp, x)
  else
  for _, sp in ipairs(st.pills or {}) do
    local p = PC.pill_on_square(world, sp.mx, sp.my)
    if p and (p.health or 0) > 0 then
      local cover = sp.cover_now or 0
      for _, q in ipairs(sp.planned or {}) do
        if wall_up(world, q.mx, q.my) then cover = cover + (q.shots or 0) end
      end
      local iv = PS.pill_interval(M.anger_now(p, now), C.PILL_ANGER_BUMP,
                                  x.pill_attack_ticks, x.pill_attack_min_ticks)
      shells = shells + PS.shells_through(exp, iv, cover)
    end
  end
  end
  local armour = info.armour or 0
  local ok = PS.can_start(armour, shells, C.ATTACK_RUSH_MIN_ARMOUR or 5, x.hit_taken)
  -- PT2_START_BUILDER_SAFE: the armour holds, but would a pill shell kill
  -- the builder on his remaining wall trips?
  if ok and C.PT2_START_BUILDER_SAFE then
    local hit = M.builder_trip_hit(goal, world, info, now, walls, ox, oy, x)
    if hit then
      local hx = hit.sq_mx or floor(hit.ex)
      local hy = hit.sq_my or floor(hit.ey)
      print2(string.format("PT2_START t=%d missing=%d builder unsafe (pill #%s shell at %+dt hits (%d,%d)"
        .. " builder at (%d,%d)) -> wait",
        now, #walls, tostring(hit.id), hit.t, hx, hy, floor(hit.lx), floor(hit.ly)))
      return false
    end
  end
  print2(string.format("PT2_START t=%d missing=%d from=(%d,%d) exposure=%.0ft shells=%d armour=%d min=%d -> %s",
    now, #walls, ox, oy, exp, shells, armour, C.ATTACK_RUSH_MIN_ARMOUR or 5, ok and "start" or "wait"))
  if not ok then return false end
  local bg = goal._pt2_bg or { walls = {} }
  local have = {}
  for _, w in ipairs(bg.walls) do have[w.my * 256 + w.mx] = true end
  local merged = {}
  for _, w in ipairs(walls) do merged[#merged + 1] = w end
  for _, w in ipairs(bg.walls) do
    local seen = false
    for _, m in ipairs(walls) do if m.mx == w.mx and m.my == w.my then seen = true end end
    if not seen then merged[#merged + 1] = w end
  end
  -- C.BLOCKER_BUILD_CLOSEST_FIRST: the walls left go up closest to the pill first
  if C.BLOCKER_BUILD_CLOSEST_FIRST and goal.mx then
    local sorted, changed = PC.order_closest_first(merged, goal.mx, goal.my)
    if changed then PC.log_blocker_order(now, goal.mx, goal.my, "start_while_building", merged, sorted) end
    merged = sorted
  end
  bg.walls = merged
  bg.go = true
  goal._pt2_bg = bg
  return true
end

-- The next background wall for the builder (builder.set_mode), or nil.
-- Walls that stand leave the list. E5-9: nothing until the hold is over
-- (bg.go: start_now_check said yes, or every planned wall, bg.plan,
-- stands), and only in the take substates after the hold (an allow
-- list), so the hold's own wall queue keeps the builder.
local BG_TAKE = { aim = true, blitz_wait = true, in_range_position = true,
                  charge = true, engage = true, post_engage = true,
                  kill_hardline = true }
M.BG_TAKE = BG_TAKE
function M.bg_wall(goal, world)
  local bg = goal and goal._pt2_bg
  if not bg or not BG_TAKE[goal.substate or ""] then return nil end
  if not bg.go then
    for _, q in ipairs(bg.plan or {}) do
      if not wall_up(world, q.mx, q.my) then return nil end
    end
    bg.go = true
  end
  while bg.walls[1] do
    local w = bg.walls[1]
    if not wall_up(world, w.mx, w.my) then return w end
    table.remove(bg.walls, 1)
  end
  return nil
end

-- PT2_C_PROF: the end of one take plan's v2 run
local function cprof_plan_end(now, pill)
  if not C.PT2_PROF_LOG then return end
  local NV = package.loaded["pilltake_v2"]
  if not (NV and NV.cprof_plan_end) then return end
  NV.cprof_plan_end(string.format("t=%s pill=(%s,%s) ", tostring(now),
    tostring(pill and pill.mx), tostring(pill and pill.my)))
end

function M.after_scan(a)
  if not v2_wanted(a.goal) then return a.sscan end
  local t0 = clock_us()
  -- A v2 bug must never cost the take: v1's result stands. A budget kill
  -- is passed on, as attack.lua does for shield.scan.
  -- keep_all (every point in the result) turns off v2's lazy single takes:
  -- more C work. BRAIN_DEBUG_NO_FEEDBACK: the layers draw what v2 kept.
  local viz_on = BRAIN_DEBUG_MODE and not C.BRAIN_DEBUG_NO_FEEDBACK and PV.any_on()
  local ok, inp, res = pcall(function()
    local i = M.build_inp(a.state, a.goal, a.info, a.world, a.pill, a.no_builder, a.npb, a.radius, a.now)
    if not i then return nil, nil end
    sfb_prep(i, a)
    if viz_on then i.keep_all = true end
    local r = V2.evaluate_group(i)
    if sfb_no_safe(i, r) then
      sfb_fallback_log(a, i)
      i = M.build_inp(a.state, a.goal, a.info, a.world, a.pill, a.no_builder, a.npb, a.radius, a.now)
      if not i then return nil, nil end
      if viz_on then i.keep_all = true end
      r = V2.evaluate_group(i)
    end
    return i, r
  end)
  if not ok then
    local msg = tostring(inp)
    if msg:find("tick_budget_exceeded", 1, true) then error(inp, 0) end
    print("[pt2] evaluator error, v1 kept: " .. msg)
    return a.sscan
  end
  if not inp or not res then return a.sscan end
  local out = finish(a, inp, res, clock_us() - t0)
  cprof_plan_end(a.now, a.pill)
  return out
end

-- ── SHIELD_SCAN_PENDING_SURVIVES_V2: v2 in one go, across a budget kill ──
-- With PT2_AFTER_SCAN_SPLIT off, attack.lua runs v2 in one go on the plan
-- tick, after v1's shield.scan. Before, attack.lua cleared
-- goal._shield_scan_pending before that run and set goal._shield_scan only
-- after it, so a budget kill inside v2 left neither: the next tick drove in
-- with no plan (20261121_002624, bot1 t=9247 and t=9685: a safe double take
-- found, no walls built). With the knob on:
--   * attack.lua keeps the flag until goal._shield_scan is set
--     (M.keeps_pending), as the split run does;
--   * the next tick takes v1's answer from v1's own cache (same scan key,
--     SHIELD_SCAN_CACHE_TICKS) and runs v2 again with a fresh budget;
--   * a marker written before the run counts the kills on this scan key;
--     after SHIELD_SCAN_BLACKLIST_TRIES kills v2 is given up for the key
--     and v1's answer stands (as an evaluator error does). The marker goes
--     when a run ends, when the key changes, or after
--     SHIELD_SCAN_BLACKLIST_TICKS.
-- Off: after_scan as before.
function M.keeps_pending(split_pa)
  return (split_pa or C.SHIELD_SCAN_PENDING_SURVIVES_V2) and true or false
end

function M.one_go(a, key)
  if not C.SHIELD_SCAN_PENDING_SURVIVES_V2 then return M.after_scan(a) end
  if not v2_wanted(a.goal) then return a.sscan end
  local st = a.state or {}
  local now = a.now or 0
  local att = st._pt2_v2_attempt
  if att and (att.key ~= key or now - (att.tick or 0) > (C.SHIELD_SCAN_BLACKLIST_TICKS or 250)) then
    att = nil
    st._pt2_v2_attempt = nil
  end
  if att and (att.count or 0) >= (C.SHIELD_SCAN_BLACKLIST_TRIES or 2) then
    if C.PILLTAKE_V2_EVALUATOR then a.goal._pt2 = nil end
    M.last_run = { parts = 1, work = 0, kills = att.count, ticks = 0, giveup = "kills" }
    print2(string.format("PT2_ONEGO_GIVEUP t=%d pill=(%d,%d) kills=%d -- v1 shield.scan kept",
      now, a.pill.mx, a.pill.my, att.count))
    return a.sscan
  end
  if att then
    att.count, att.tick = (att.count or 0) + 1, now
    print2(string.format("PT2_ONEGO_RETRY t=%d pill=(%d,%d) try=%d", now, a.pill.mx, a.pill.my, att.count))
  else
    st._pt2_v2_attempt = { key = key, count = 1, tick = now }
  end
  -- a budget kill unwinds from here with the marker set
  local out = M.after_scan(a)
  st._pt2_v2_attempt = nil
  return out
end

-- ── PT2_AFTER_SCAN_SPLIT: v2 after the shield scan, in parts over ticks ──
-- The plan tick (attack.lua's deferred shield scan) runs only v1's
-- shield.scan. v2 runs on the next brain ticks, in parts: part 0 is
-- build_inp, part 1 is v2 on the target, each later part is v2 with one
-- more pill of the group as A (pilltake_v2_old.group_step). The parts are
-- spread over at most PT2_AFTER_SCAN_MAX_TICKS work ticks: each work tick
-- runs its share of the parts left, and more while this think so far plus
-- one part's estimate stays under the tick target (pt2_dbl's safety net).
-- The last work tick runs all parts left. finish() then makes the same
-- answer as after_scan in one go.
-- PT2_SPLIT_ONE_PART_PER_TICK: each work tick runs one heavy part (part 1
-- and on) at most, part 0 with part 1; no work-tick maximum then.
--
-- Budget kills, as attack.lua does for v1's shield.scan:
--   * attack.lua keeps goal._shield_scan_pending until goal._shield_scan is
--     set, so the take stays in its plan, as before v1's answer.
--   * goal._pt2_split keeps the v1 result and the parts done. A part marks
--     itself (sp.in_part) before it starts and clears the mark when it
--     ends; a kill leaves the mark, and the next tick puts the part's
--     inputs back and runs that part again. The parts done stay done.
--   * the same part killed SHIELD_SCAN_BLACKLIST_TRIES times: give up v2 for
--     this plan, keep v1's sscan (PT2_SPLIT_GIVEUP), as an evaluator error
--     does today. So does a run dropped SHIELD_SCAN_BLACKLIST_TRIES times
--     in a row.
--   * finish() (the step after the last part) is marked the same way.
-- A killed tick is not a work tick. Each part and finish() can be killed
-- once and run again (the second kill gives up), so a run that ends with
-- v2's answer takes at most MAX_TICKS + parts + 1 ticks after the plan tick
-- (parts = 2 + the group pills in pill range; 5 + 2 + n). A run that gives
-- up ends on the tick after the second kill.
--
-- The run is dropped (and starts again from v1's scan) when it goes stale:
-- the v1 scan key changes (target square or health, standoff, angle, scan
-- radius, LGM dead or alive, our armour, carried pills), the target id
-- changes, the target's owner changes, a pill of v2's input list changes
-- (health, owner, square, carried), or it is older than
-- SHIELD_SCAN_CACHE_TICKS (v1's result would be old in v1's own cache).

-- PT2_SPLIT_HEALTH_REFRESH: v2 reads a pill's health only as its class:
-- alive (health > 0), health 1 (the finish rule, finish_ok and the C's
-- A->health == 1) and an allied pill's cover (env.cover_of_pill, 5 shots
-- per floor(health / 5)). finish() reads the health it outputs (to_scan_result
-- pill_hp) from the live pill, so it is always the health now.
local function hp_class(p, env)
  local hp = p.health or 0
  local cov = 0
  if env and env.is_ally and env.cover_of_pill and env.is_ally(p) then cov = env.cover_of_pill(p) or 0 end
  return string.format("%s,%s,%s", tostring(hp > 0), tostring(hp == 1), tostring(cov))
end
M._hp_class = hp_class

local function snap_pills(inp)
  local sn = {}
  local env = C.PT2_SPLIT_HEALTH_REFRESH and inp.env or nil
  for i, p in ipairs(inp.pills) do
    sn[i] = { p, p.health or 0, p.owner, p.mx, p.my, p.in_tank and true or false,
              env and hp_class(p, env) or nil }
  end
  sn.env = env
  return sn
end

-- The pill that changed, or nil. PT2_SPLIT_HEALTH_REFRESH: a health change
-- inside the same class (hp_class) keeps the run (sn.n_hp counts them).
local function snap_changed(sn)
  for _, r in ipairs(sn) do
    local p = r[1]
    if p.owner ~= r[3] or p.mx ~= r[4] or p.my ~= r[5]
       or (p.in_tank and true or false) ~= r[6] then
      return true
    end
    if (p.health or 0) ~= r[2] then
      if not r[7] or hp_class(p, sn.env) ~= r[7] then return true end
      r[2] = p.health or 0
      sn.n_hp = (sn.n_hp or 0) + 1
    end
  end
  return false
end
M._snap_pills, M._snap_changed = snap_pills, snap_changed

-- The last run's outcome, for the tests (the log lines are debug only):
-- { parts, work, kills, ticks, giveup = why or nil }, and the last drop's why.
M.last_run, M.last_drop = nil, nil

-- The open run for this plan, or nil (none, or dropped as stale).
function M.split_get(goal, pill, key, now)
  local sp = goal._pt2_split
  if not sp then return nil end
  local why
  if sp.key ~= key then why = "key"
  elseif goal.target_id ~= sp.target_id then why = "target"
  elseif pill.owner ~= sp.owner then why = "owner"
  elseif now - sp.t0 > (C.SHIELD_SCAN_CACHE_TICKS or 25) then why = "age"
  elseif sp.snap and snap_changed(sp.snap) then why = "pill"
  end
  if not why then return sp end
  goal._pt2_split = nil
  goal._pt2_split_drops = (goal._pt2_split_drops or 0) + 1
  M.last_drop = why
  print2(string.format("PT2_SPLIT_DROP t=%d pill=(%d,%d) why=%s parts=%d ticks=%d drops=%d",
    now, pill.mx, pill.my, why, sp.n, now - sp.t0, goal._pt2_split_drops))
  -- PT2_SPLIT_FREEZE_FIX: the parts were done and the finish waited for
  -- free time (or was killed): the next run starts with a fresh finish
  -- estimate (split_step), and this drop counts to the give-up.
  if C.PT2_SPLIT_FREEZE_FIX and sp.done and not sp.out
     and ((sp.fin_waits or 0) > 0 or sp.in_part == "fin") then
    goal._pt2_split_fin_drops = (goal._pt2_split_fin_drops or 0) + 1
    goal._pt2_split_fin_reset = true
    print2(string.format("PT2_SPLIT_FIN_DROP t=%d pill=(%d,%d) why=%s fin_wait=%d fin_drops=%d",
      now, pill.mx, pill.my, why, sp.fin_waits or 0, goal._pt2_split_fin_drops))
  end
  return nil
end

-- An evaluator error's text: print (as before), print2 and stderr, so a
-- release DS and a Bot Host log keep it too.
function M.err_log(sp, msg, co)
  -- what the part ran with (a wrong inp.A after a kill, step 3) and where
  local inp, g = sp and sp.inp, sp and sp.g
  local why = string.format(" | A=%s goalA=%s i=%s list=%s kills=%s last_kill=%s save=%s keep_all=%s",
    type(inp and inp.A), type(g and g.goalA), tostring(g and g.i), tostring(g and g.list and #g.list),
    tostring(sp and sp.n_kill), tostring(sp and sp.last_kill), tostring(sp and sp.save and sp.save[1]),
    tostring(inp and inp.keep_all))
  local tb = co and debug and debug.traceback and debug.traceback(co, "", 0) or ""
  tb = tb:gsub("%s*\n%s*", " < ")
  local line = string.format("[pt2] evaluator error, v1 kept: part=%s %s%s%s", tostring(sp and sp.n), msg, why,
    tb ~= "" and (" | tb" .. tb) or "")
  print(line)
  print2(line)
  local e = io and io.stderr
  if e then e:write(line, "\n") end
end

-- PT2_SPLIT_STATE_DROP: the evaluator found the map changed under a lazy
-- point (gh_pt2_v2 "STATE" error). Not an evaluator error: the run drops.
function M.is_state_err(msg)
  return C.PT2_SPLIT_STATE_DROP and type(msg) == "string" and msg:find("gh_pt2_v2: STATE", 1, true) ~= nil or false
end

-- PT2_SPLIT_STATE_DROP: drop the run (its C job too); the caller starts it
-- again. No give-up, and not a drop that counts to SHIELD_SCAN_BLACKLIST_TRIES.
local function state_drop(goal, a, sp, now, err)
  if sp.g then V2.group_abort(sp.g) end
  goal._pt2_split = nil
  M.last_drop = "state"
  M.n_state_drops = (M.n_state_drops or 0) + 1
  print2(string.format("PT2_SPLIT_DROP t=%d pill=(%d,%d) why=state parts=%d ticks=%d drops=%d | %s",
    now, a.pill.mx, a.pill.my, sp.n, now - sp.t0, goal._pt2_split_drops or 0, tostring(err)))
end

-- Give up v2 for this plan: v1's sscan, as after_scan's evaluator error.
local function giveup(goal, pill, sscan, now, why, sp)
  goal._pt2_split = nil
  goal._pt2_split_drops = nil
  goal._pt2_split_fin_drops, goal._pt2_split_fin_reset = nil, nil
  if C.PILLTAKE_V2_EVALUATOR then goal._pt2 = nil end
  M.last_run = { parts = sp and sp.n or 0, work = sp and sp.work or 0, kills = sp and sp.n_kill or 0,
                 ticks = sp and now - sp.t0 or 0, giveup = why }
  local line = string.format("PT2_SPLIT_GIVEUP t=%d pill=(%d,%d) why=%s part=%s kills=%d parts_done=%d -- v1 shield.scan kept",
    now, pill.mx, pill.my, why, sp and tostring(sp.last_kill) or "-", sp and sp.n_kill or 0, sp and sp.n or 0)
  print2(line)
  if why == "error" then
    local e = io and io.stderr
    if e then e:write(line, "\n") end
  end
  return sscan
end

-- PT2_SLICE_BY_TIME: pt2_dbl keeps the deadline state (state._v2_time)
local function PD() return package.loaded["pt2_dbl"] or require("pt2_dbl") end

local function may_part(state, est_ms, new_part)
  -- PT2_SLICE_BY_TIME: only the free time to the "split" deadline decides
  -- (new_part: a new evaluate, which needs room for the C's begin and push)
  if C.PT2_SLICE_BY_TIME then return PD().time_free_ok(state or {}, "split", new_part) end
  local br = _G.brain
  local tgt = br and br.targetMs or 0
  if tgt <= 0 then return true end
  local t0 = state and state._think_t0_us
  if not t0 then return false end
  local s = state._pt2_dbl
  local rest = (C.PT2_DBL_PART_LEAVE_REST and s and s.rest_ms) or 0
  return (clock_us() - t0) / 1000 + est_ms + rest < tgt
end

-- PT2_V2_SPLIT (P1): a heavy part (one v2 evaluate, group_step) runs in a
-- coroutine over up to PT2_V2_SPLIT_TICKS work ticks: pilltake_v2.slicer
-- yields when the tick's budget of points is used, and the next work tick
-- resumes it. The answer is the same as the part in one call. A budget
-- kill inside a slice kills the coroutine: the part's mark stays, and the
-- next tick puts its inputs back and runs it again from its start
-- (restore), as before. The drop rules (split_get) are the same.
-- Only a job of an evaluator with a slicer (pilltake_v2; the old one has
-- none) is sliced.
local function v2_split_on(g)
  return (C.PT2_V2_SPLIT or C.PT2_SLICE_BY_TIME) and coroutine ~= nil and g and g.ev and g.ev.slicer and true or false
end

-- Run part sp.n. Returns true when the run is done; (false, nil, true)
-- when a sliced part yielded (it goes on next tick). A budget kill is
-- passed on with sp.in_part still set.
local function run_part(sp, a)
  local k = sp.n
  local ok, r
  sp.in_part = k
  local t0 = clock_us()
  if k >= 1 and (sp.co or v2_split_on(sp.g)) then
    local inp, g = sp.inp, sp.g
    local bt = C.PT2_SLICE_BY_TIME and true or false
    if not sp.co then
      sp.save = { g.i, inp.pen_n, inp.pen_skip_n, inp.noA_n }
      sp.co = coroutine.create(function() return V2.group_step(g) end)
      -- PT2_SLICE_BY_TIME: the slicer stops by the deadline (64 = the
      -- slice record's size, not a stop rule)
      local sl = g.ev.slicer(inp, bt and 64 or (C.PT2_V2_SPLIT_TICKS or 5), coroutine.yield, bt)
      sp.slicer = sl
      inp.v2_slice = sl.fn
    end
    local dl = nil
    local st0 = a and a.state
    if bt and st0 then
      dl = PD().v2_deadline(st0, "split")
      inp.v2_deadline_us = dl
    end
    ok, r = coroutine.resume(sp.co)
    local us = clock_us() - t0
    sp.us = sp.us + us
    if bt and st0 then
      PD().v2_add_us(st0, us)
      sp.slices = (sp.slices or 0) + 1
      PD().time_note(st0, sp, dl, sp.slicer, us)
    end
    if BRAIN_DEBUG_MODE then sp.ms[#sp.ms + 1] = us / 1000 end
    -- the cost estimate is the cost of one tick's slice
    local st = a and a.state
    if ok and st then
      local al = C.CAPACITY_EWMA_ALPHA or 0.2
      st._pt2_split_est_ms = st._pt2_split_est_ms and (st._pt2_split_est_ms * (1 - al) + (us / 1000) * al) or us / 1000
    end
    if ok and coroutine.status(sp.co) ~= "dead" then
      sp.in_part = nil
      return false, nil, true
    end
    local co = sp.co
    sp.co, sp.slicer, inp.v2_slice = nil, nil, nil
    if not ok then
      local msg = tostring(r)
      if msg:find("tick_budget_exceeded", 1, true) then error(r, 0) end
      sp.in_part = nil
      if not M.is_state_err(msg) then M.err_log(sp, msg, co) end
      return nil, msg
    end
    sp.in_part = nil
    sp.n = k + 1
    return r
  end
  if k == 0 then
    ok, r = pcall(function()
      local i = M.build_inp(a.state, a.goal, a.info, a.world, a.pill, a.no_builder, a.npb, a.radius, a.now)
      -- PT2_SPLIT_FULL_VIZ: with time slices, the overlay's every point
      -- only on ask (it makes the run much slower than with no recording)
      -- (BRAIN_DEBUG_NO_FEEDBACK: never, keep_all adds C work)
      if i and BRAIN_DEBUG_MODE and not C.BRAIN_DEBUG_NO_FEEDBACK and PV.any_on() and (C.PT2_SPLIT_FULL_VIZ or not C.PT2_SLICE_BY_TIME) then
        i.keep_all = true
      end
      if not sp.sfb_off then sfb_prep(i, a) end
      if i then sp.g, sp.snap = V2.group_begin(i), snap_pills(i) end
      sp.inp, sp.a = i or false, a
      return not i
    end)
  else
    local inp, g = sp.inp, sp.g
    sp.save = { g.i, inp.pen_n, inp.pen_skip_n, inp.noA_n }
    ok, r = pcall(V2.group_step, g)
  end
  local us = clock_us() - t0
  if not ok then
    local msg = tostring(r)
    if msg:find("tick_budget_exceeded", 1, true) then error(r, 0) end
    sp.in_part = nil
    if not M.is_state_err(msg) then M.err_log(sp, msg) end
    return nil, msg
  end
  sp.in_part = nil
  sp.n = k + 1
  if BRAIN_DEBUG_MODE then sp.ms[#sp.ms + 1] = us / 1000 end
  sp.us = sp.us + us
  -- PT2_SLICE_BY_TIME: part 0's cost (log), and the v2 time of this think
  if C.PT2_SLICE_BY_TIME and a.state then
    if k == 0 then sp.us0 = us end
    PD().v2_add_us(a.state, us)
  end
  local st = a.state
  if st then
    local al = C.CAPACITY_EWMA_ALPHA or 0.2
    st._pt2_split_est_ms = st._pt2_split_est_ms and (st._pt2_split_est_ms * (1 - al) + (us / 1000) * al) or us / 1000
  end
  return r
end

-- A part that started and did not end (a budget kill): put back what the
-- part changed before its evaluate came back.
local function restore(sp)
  local inp, g, sv = sp.inp, sp.g, sp.save
  -- PT2_V2_SPLIT: the killed coroutine is not resumed; the part runs again
  sp.co, sp.slicer = nil, nil
  if inp then inp.v2_slice = nil end
  -- PT2_SLICE_BY_TIME: the kill can come inside a C callback, with the
  -- job's C job busy and its store half made. Drop them (as pt2_dbl does
  -- for its killed jobs): the later parts run with no job cache, which
  -- gives the same answer.
  if C.PT2_SLICE_BY_TIME and g then V2.group_abort(g) end
  if not (inp and g and sv) then return end
  g.i, inp.pen_n, inp.pen_skip_n, inp.noA_n = sv[1], sv[2], sv[3], sv[4]
  inp.A = g.goalA
  if inp.set_A then inp.set_A(g.goalA) end
end

-- One tick of the split run. sp: M.split_get's answer. a: after_scan's
-- arguments, a.sscan v1's result. Returns (sscan, true) when the plan is
-- ready, (nil, false) while the run goes on (the take waits in its plan).
function M.split_step(sp, a, key)
  local goal, now = a.goal, a.now
  if not sp then
    if not v2_wanted(goal) then return a.sscan, true end
    local tries = C.SHIELD_SCAN_BLACKLIST_TRIES or 2
    -- PT2_SPLIT_DROP_NO_GIVEUP (time mode): a dropped run starts again,
    -- drops never give v2 up
    local no_gu = C.PT2_SPLIT_DROP_NO_GIVEUP and C.PT2_SLICE_BY_TIME
    if not no_gu and (goal._pt2_split_drops or 0) >= tries then
      return giveup(goal, a.pill, a.sscan, now, "drops", nil), true
    end
    -- PT2_SPLIT_FREEZE_FIX: runs dropped while the finish waited count to
    -- the give-up with PT2_SPLIT_DROP_NO_GIVEUP too (v1's plan, the take
    -- moves); a run after such a drop gets a fresh bot's finish estimate.
    if C.PT2_SPLIT_FREEZE_FIX then
      if (goal._pt2_split_fin_drops or 0) >= tries then
        return giveup(goal, a.pill, a.sscan, now, "fin_wait", nil), true
      end
      if goal._pt2_split_fin_reset then
        goal._pt2_split_fin_reset = nil
        local t = a.state and a.state._v2_time
        if t then t.est_fin_ms, t.fin_last_ms = nil, nil end
      end
    end
    -- the plan tick: v1 only (with PT2_V2_FIRST, nothing: v1_later, v1's
    -- scan runs only if v2 has no plan of its own)
    goal._pt2_split = { key = key, t0 = now, target_id = goal.target_id, owner = a.pill.owner,
                        sscan = a.sscan, v1_later = a.v1_later or nil, n = 0, ms = {}, us = 0, kills = {}, n_kill = 0, work = 0,
                        -- finding 10: a run that fell back to the knob-off evaluate
                        -- stays so over its drops (cleared with a new plan)
                        sfb_off = (goal._pt2_sfb_off ~= nil and goal._pt2_sfb_off == goal.target_id) or nil }
    return nil, false
  end
  local tries = C.SHIELD_SCAN_BLACKLIST_TRIES or 2
  if sp.in_part then
    local k = sp.in_part
    sp.in_part = nil
    sp.kills[k] = (sp.kills[k] or 0) + 1
    sp.n_kill, sp.last_kill = sp.n_kill + 1, k
    if k ~= "fin" then restore(sp) end
    -- PT2_SLICE_BY_TIME: a kill in a part grows the margin
    if C.PT2_SLICE_BY_TIME and k ~= "fin" and a.state then PD().time_kill(a.state) end
    -- PT2_SLICE_BY_TIME: a killed finish counts as target x
    -- CAPACITY_KILLED_COST_MULT in the finish estimate
    if C.PT2_SLICE_BY_TIME and k == "fin" and a.state then
      local t = PD()._tstore(a.state)
      local br = _G.brain
      local smp = ((br and br.targetMs) or 0) * (C.CAPACITY_KILLED_COST_MULT or 1.5)
      local al = C.CAPACITY_EWMA_ALPHA or 0.2
      t.est_fin_ms = t.est_fin_ms and t.est_fin_ms * (1 - al) + smp * al or smp
    end
    print2(string.format("PT2_SPLIT_KILL t=%d pill=(%d,%d) part=%s kills=%d/%d",
      now, a.pill.mx, a.pill.my, tostring(k), sp.kills[k], tries))
    if C.PT2_SLICE_BY_TIME then
      -- no give-up on kills: the part runs again. PT2_KILL_STRIDE2: from
      -- its 2nd kill on, a part runs at the tier 9 angle stride (2).
      if C.PT2_KILL_STRIDE2 and k ~= "fin" and k >= 1 and sp.kills[k] >= 2 and sp.inp and not sp.stride2 then
        sp.stride2 = { k = k, old = sp.inp.angle_step }
        sp.inp.angle_step = 2
        sp.n_stride2 = (sp.n_stride2 or 0) + 1
        print2(string.format("PT2_SPLIT_STRIDE2 t=%d pill=(%d,%d) part=%d kills=%d angle_step=2",
          now, a.pill.mx, a.pill.my, k, sp.kills[k]))
      end
    elseif sp.kills[k] >= tries then
      return giveup(goal, a.pill, sp.sscan, now, "kills", sp), true
    end
  end
  -- the answer is made: a kill after it (in attack.lua, before the plan is
  -- set) gets the same answer again
  if sp.out then return sp.out, true end
  -- PT2_SPLIT_FIRST: the shadow pump starts no new part on this tick
  if C.PT2_SPLIT_FIRST and a.state then a.state._pt2_split_open = now end
  if not sp.done and C.PT2_SLICE_BY_TIME then
    -- PT2_SLICE_BY_TIME: each part and each slice (part 0 too) starts when
    -- the "split" deadline is PT2_SLICE_MIN_FREE_MS away or more; a slice
    -- stops at the deadline. No share of parts per tick, no work-tick
    -- limit: the stale rules (split_get) alone end a run.
    local st = a.state
    if st then PD().time_mark(st, "split", now) end
    local done, err = false, nil
    repeat
      if not may_part(st, 0, sp.n >= 1 and not sp.co) then break end
      local yielded
      if st then PD().v2_open(st, true) end
      done, err, yielded = run_part(sp, (sp.n == 0) and a or sp.a)
      if st then PD().v2_open(st, false) end
      -- PT2_KILL_STRIDE2: the part with the tier 9 stride is done
      local s2 = sp.stride2
      if s2 and sp.n > s2.k then
        if sp.inp then sp.inp.angle_step = s2.old end
        sp.stride2 = nil
      end
      if err and M.is_state_err(err) then
        state_drop(goal, a, sp, now, err)
        return M.split_step(nil, a, key)
      end
      if err then return giveup(goal, a.pill, sp.sscan, now, "error", sp), true end
      if yielded then break end
    until done
    sp.work = sp.work + 1
    if not done then return nil, false end
    sp.done = true
  end
  if not sp.done then
    local maxt = C.PT2_AFTER_SCAN_MAX_TICKS or 5
    local left = maxt - sp.work
    local need = 1
    if left <= 1 then
      need = math.huge
    elseif sp.g and sp.g.list then
      need = math.ceil(V2.group_parts_left(sp.g) / left)
    end
    local st = a.state
    local one = C.PT2_SPLIT_ONE_PART_PER_TICK
    local ran, heavy, done, err = 0, 0, false, nil
    repeat
      if one then
        if heavy >= 1 then break end
      elseif ran >= need and not may_part(st, (st and st._pt2_split_est_ms) or 0) then
        break
      end
      if sp.n >= 1 then heavy = heavy + 1 end
      local yielded
      done, err, yielded = run_part(sp, (sp.n == 0) and a or sp.a)
      if err and M.is_state_err(err) then
        state_drop(goal, a, sp, now, err)
        return M.split_step(nil, a, key)
      end
      if err then return giveup(goal, a.pill, sp.sscan, now, "error", sp), true end
      ran = ran + 1
      -- PT2_V2_SPLIT: a sliced part used this tick's budget
      if yielded then break end
    until done
    sp.work = sp.work + 1
    if not done then return nil, false end
    sp.done = true
  end
  -- Review round 4 (finding 10): no safe point with no carried pill: the
  -- run starts again as with the knob off (sfb_no_safe). It goes on from
  -- part 0 next tick; its time and drop rules are those of any run.
  if not sp.sfb_off and sfb_no_safe(sp.inp, sp.g and sp.g.res) then
    sfb_fallback_log(sp.a, sp.inp)
    if sp.g then V2.group_abort(sp.g) end
    goal._pt2_sfb_off = goal.target_id
    sp.sfb_off = true
    sp.n, sp.done, sp.g, sp.inp, sp.snap, sp.save, sp.work = 0, nil, nil, nil, nil, nil, 0
    return nil, false
  end
  -- PT2_SLICE_BY_TIME: finish is a part of its own. It runs only with its
  -- estimate (est_fin_ms, the running mean of its real us) plus
  -- PT2_SLICE_MIN_FREE_MS free to the "split" deadline; else the run
  -- waits for the next tick. Each wait moves the estimate a step toward the
  -- last real finish, so a high estimate (after a killed finish) cannot
  -- keep it waiting for good.
  -- Note: a slow last finish (above the tick's free time) does freeze it;
  -- PT2_SPLIT_FREEZE_FIX (split_get, the new-run branch above) ends that.
  local fst = C.PT2_SLICE_BY_TIME and a.state or nil
  local ft
  if fst then
    local P = PD()
    local t = P._tstore(fst)
    if t.mark_tick.split ~= now then P.time_mark(fst, "split", now) end
    local need = (t.est_fin_ms or 0) + (C.PT2_SLICE_MIN_FREE_MS or 0)
    if P.time_free_ms(fst, "split") < need then
      t.n_fin_wait = (t.n_fin_wait or 0) + 1
      sp.fin_waits = (sp.fin_waits or 0) + 1
      local al = C.CAPACITY_EWMA_ALPHA or 0.2
      t.est_fin_ms = (t.est_fin_ms or 0) * (1 - al) + (t.fin_last_ms or 0) * al
      return nil, false
    end
    P.v2_open(fst, true)
    P.time_dl_used(fst, "split")
    ft = clock_us()
  end
  -- finish is marked as a part too ("fin"): killed TRIES times, v1 stays
  sp.in_part = "fin"
  local out = finish(sp.a, sp.inp or nil, sp.g and sp.g.res, sp.us)
  sp.in_part = nil
  sp.out = out
  if fst then
    local P = PD()
    local us = clock_us() - ft
    P.v2_open(fst, false)
    P.v2_add_us(fst, us)
    local t = P._tstore(fst)
    local al = C.CAPACITY_EWMA_ALPHA or 0.2
    t.fin_last_ms = us / 1000
    t.est_fin_ms = t.est_fin_ms and t.est_fin_ms * (1 - al) + us / 1000 * al or us / 1000
    sp.fin_us = us
  end
  M.last_run = { parts = sp.n, work = sp.work, kills = sp.n_kill, ticks = now - sp.t0 }
  if BRAIN_DEBUG_MODE then
    local ms = {}
    for i, v in ipairs(sp.ms) do ms[i] = string.format("%.2f", v) end
    print2(string.format("PT2_SPLIT t=%d pill=(%d,%d) parts=%d ms=%s total_ms=%.2f ticks=%d work_ticks=%d kills=%d start=%d",
      now, a.pill.mx, a.pill.my, sp.n, table.concat(ms, ","), sp.us / 1000, now - sp.t0, sp.work, sp.n_kill, sp.t0)
      .. (C.PT2_SLICE_BY_TIME and a.state and (string.format(" slices=%d fin_us=%d fin_wait=%d stride2=%d hp_keep=%d", sp.slices or 0,
          sp.fin_us or 0, sp.fin_waits or 0, sp.n_stride2 or 0, sp.snap and sp.snap.n_hp or 0)
          .. PD().time_fields(a.state, sp)) or ""))
  end
  goal._pt2_split_drops = nil
  goal._pt2_split_fin_drops, goal._pt2_split_fin_reset = nil, nil
  cprof_plan_end(now, a.pill)
  return out, true
end

-- attack.lua: the plan is set (goal._shield_scan), the run is over.
function M.split_done(goal)
  goal._pt2_split = nil
  goal._pt2_sfb_off = nil
end

-- ── HOLD chains ──────────────────────────────────────────────────────────
-- The next live pill of the chain after the current target, or nil.
local function next_pill(goal, world)
  local ch = goal._pt2
  if not ch or ch.mode ~= "HOLD" or not ch.ids then return nil end
  local cur = ch.step or 1
  if ch.ids[cur] ~= goal.target_id then return nil end
  for k = cur + 1, #ch.ids do
    local id = ch.ids[k]
    local p = id and world.pills and world.pills[id]
    if p and (p.health or 0) > 0 and not p.in_tank and not p.pos_unknown then return p, id, k end
  end
  return nil
end

function M.has_next(goal, world)
  return next_pill(goal, world) ~= nil
end

-- The current chain pill is dead: aim at the next one from this same spot
-- and go back to the PPT aim path (in_range_aim -> finetune -> shoot_pill).
-- Returns true when the goal now targets the next pill.
function M.chain_next(state, goal, world, info, now)
  local B, bid, k = next_pill(goal, world)
  if not B then return false end
  local AT = require("attack")
  local idx, awx, awy = AT._clear_aim_from_world(info.tankx, info.tanky, B.mx, B.my, world, nil)
  if not idx then
    print2(string.format("PT2_CHAIN_STOP t=%d dead=(%d,%d) next=(%d,%d) id=%s: no clear aim from here",
      now, goal.mx, goal.my, B.mx, B.my, tostring(bid)))
    return false
  end
  print2(string.format("PT2_CHAIN_NEXT t=%d dead=(%d,%d) next=(%d,%d) id=%s step=%d/%d aim=%d",
    now, goal.mx, goal.my, B.mx, B.my, tostring(bid), k, #goal._pt2.ids, idx))
  goal._pt2.step = k
  -- the finish rule was for the pill just killed, not for the next one
  goal._pt2.finish = nil
  goal.target_id = bid
  goal.mx, goal.my = B.mx, B.my
  AT._set_goal_aim(goal, B.mx, B.my, idx, awx, awy)
  local sc = goal._shield_scan
  if sc then sc.pill = B; sc.pill_hp = B.health end
  goal.substate             = "in_range_aim"
  goal.aim_tick             = now
  goal._aim_locked          = nil
  goal._pre_aim_locked      = nil
  goal._finetune_taps       = 0
  goal._finetune_start      = nil
  goal._finetune_reached_tap = nil
  goal._finetune_path       = nil
  goal._finetune_on_pill    = nil
  goal._shoot_reach_checked = nil
  goal._shoot_first_steer   = nil
  -- a new pill: new shot accounting and a new no-progress clock
  goal._attack_start_tick   = nil
  goal._charge_start_hp     = nil
  goal._bullets_needed      = nil
  goal._kill_attempt        = nil
  goal._shoot_progress_hp   = nil
  goal._shoot_progress_tick = nil
  goal._on_target_in_flight = nil
  return true
end

-- ── Finish re-plan (PT2_FINISH_NO_COVER_MAX_ANGER) ───────────────────────
-- Called each think in the pre-shoot substates. The plan was made when the
-- pill did (or did not) qualify for the finish rule; anger falls with time
-- and armour or health can change, so when the answer now differs from
-- the plan's, the take plans again, once per change of the answer
-- (goal._pt2_fin_q keeps the last answer). Only with v2 driving (master on,
-- a protected take) and the knob at 0 or more. Returns true: re-plan now.
local PRE_SHOOT = { approach = true, aim = true, in_range_position = true,
                    in_range_aim_pre = true, in_range_aim = true, in_range_aim_finetune = true }
function M.finish_recheck(goal, info, pill, now, sub)
  if not C.PILLTAKE_V2_EVALUATOR or not goal._is_ppt or not PRE_SHOOT[sub] then return false end
  local m = C.PT2_FINISH_NO_COVER_MAX_ANGER or -1
  if m < 0 or not pill or (pill.health or 0) <= 0 then return false end
  -- a chain past its first pill shoots on from its spot
  if goal._pt2 and (goal._pt2.step or 1) > 1 then return false end
  local anger = M.anger_now(pill, now)
  local q = (pill.health or 0) == 1 and (info.armour or 0) >= (C.ATTACK_RUSH_MIN_ARMOUR or 5)
            and anger <= m
  local planned = (goal._pt2 and goal._pt2.finish) and true or false
  local prev = goal._pt2_fin_q
  goal._pt2_fin_q = q
  if q == planned or prev == q then return false end
  print2(string.format("PT2_FINISH_REPLAN t=%d pill=#%s (%d,%d) hp=%d anger=%.3f max=%.2f armour=%d qualifies=%s plan_finish=%s v2_plan=%s sub=%s",
    now, tostring(goal.target_id), pill.mx, pill.my, pill.health or 0, anger, m, info.armour or 0,
    tostring(q), tostring(planned), tostring(goal._pt2 ~= nil), tostring(sub)))
  return true
end

return M
