local function __idiv(a,b) return math.floor(a/b) end
-- GoalHunter/pill_portfolio.lua
-- Shared friendly-pill positioning model: classify a pill/tile into
-- back / front / aggressive (+ in-use), and the target portfolio (back/front/
-- aggro/util; default C.PP_DEFAULT_* = 20/50/30/0, MAST and KEEL 20/45/20/15;
-- per-bot overridable via the "portfolio=" init arg).
-- Single source of truth for both the pill-table visualizer (pill_table.lua)
-- and strategic placement (goals.lua eval_place_pill_strategic).
--
-- Roles (M.classify):
--   front  - within FRONT_NEAR_RADIUS of the front line (near_front).
--   aggro  - own tile in enemy influence (< 0), OR surrounded by it (>=
--            AGGRO_NEG_NEIGHBORS of the 8 adjacent tiles negative).
--   back   - positive influence AND outside the front range (and not surrounded).
--   utility- a pill in a tank or reserved as an in-use blocker.
-- See PILL_REPOSITION_PLAN.md.
local cpf = require("cpathfinder")
local C   = require("constants")

local M = {}

-- "front" = within FRONT_NEAR_RADIUS tiles (euclidean) of a front "3" tile.
-- Narrowed to 2 (2026-06-16): only pills hugging the contested line count as
-- front. History: flat 3-tile chebyshev box -> pill SHOOT RANGE (8, so any pill
-- that could fire at the line) -> 2, since shoot-range-wide pulled in pills well
-- behind the line and inflated the "front" bucket.
local FRONT_NEAR_RADIUS = C.FRONT_NEAR_RADIUS or 2

-- Portfolio targets (share of friendly pills). util = blockers + carried pills
-- (R1): a reserve held in tanks (0 by default since HELM; 15% in MAST and
-- KEEL). back rolls forward into front as the line advances; front and aggro
-- are never repositioned.
-- The DEFAULTS are the C.PP_DEFAULT_* knobs (M.refresh_defaults below, which
-- init.lua calls again after a runtime preset=/cfg=). A per-bot
-- "portfolio=B/F/A[/U]" BRAIN_INIT_ARG token overwrites them through
-- M.set_targets (each bot has its own lua_State, so a module-level value is
-- per bot). Every reader/display must read the live M.TARGET_* fields.
local function default_shares()
  return C.PP_DEFAULT_BACK or 0.20, C.PP_DEFAULT_FRONT or 0.50,
         C.PP_DEFAULT_AGGRO or 0.30, C.PP_DEFAULT_UTIL or 0
end
M.TARGET_BACK, M.TARGET_FRONT, M.TARGET_AGGRO, M.TARGET_UTIL = default_shares()

-- Where the live targets came from: "default" or "init_arg". Shown alongside
-- every displayed target so a panel/log line says which numbers are in force.
M.targets_source = "default"

-- Overwrite the portfolio targets for THIS bot. Shares are fractions (0..1) and
-- are expected to sum to 1; the caller (init.lua's BRAIN_INIT_ARG parser) does
-- the validation/normalisation and passes clean numbers. source defaults to
-- "init_arg". M.targets() reads the fields live, so this takes effect on the
-- very next call — no cached target counts anywhere.
function M.set_targets(back, front, aggro, util, source)
  M.TARGET_BACK  = back
  M.TARGET_FRONT = front
  M.TARGET_AGGRO = aggro
  M.TARGET_UTIL  = util
  M.targets_source = source or "init_arg"
  -- Any setter other than the win switch below sets the NORMAL shares too
  -- (and ends a win share or utility-to-aggro period: the new shares are in
  -- force now).
  if M.targets_source ~= "win" then
    M.normal = { back = back, front = front, aggro = aggro, util = util,
                 source = M.targets_source }
    M.win_on = false
    M.u2a_on = false
  end
end

-- The normal shares: the defaults, or the "portfolio=" token's shares. The
-- live M.TARGET_* fields equal these except while the win shares are on.
M.normal = { back = M.TARGET_BACK, front = M.TARGET_FRONT, aggro = M.TARGET_AGGRO,
             util = M.TARGET_UTIL, source = M.targets_source }
M.win_on = false
M.u2a_on = false

-- Put the live M.TARGET_* fields together from the two focused spike switches:
--   win shares (M.win_on): the FOCUS_SPIKE_WIN_* shares, else the normal ones;
--   utility to aggro (M.u2a_on): the utility share moves into aggro, utility 0.
-- Source label: "win", the normal source, or either one + "+u2a".
local function apply_live()
  local b, f, a, u, src
  if M.win_on then
    b, f = C.FOCUS_SPIKE_WIN_BACK, C.FOCUS_SPIKE_WIN_FRONT
    a, u = C.FOCUS_SPIKE_WIN_AGGRO, C.FOCUS_SPIKE_WIN_UTIL
    src = "win"
  else
    local n = M.normal
    b, f, a, u, src = n.back, n.front, n.aggro, n.util, n.source
  end
  if M.u2a_on then
    -- Rounded to 1e-6 so 0.35 + 0.15 is exactly the double 0.5 (a sum one
    -- bit short of an integer share would lose a pill in math.floor).
    a = math.floor((a + u) * 1e6 + 0.5) / 1e6
    u = 0
    src = src .. "+u2a"
  end
  M.TARGET_BACK, M.TARGET_FRONT, M.TARGET_AGGRO, M.TARGET_UTIL = b, f, a, u
  M.targets_source = src
end

-- Read the C.PP_DEFAULT_* knobs again. The chunk-load preset=/cfg= tokens are
-- written before this module loads, but a runtime preset=/cfg= (game.bot_init
-- -> Brain.on_init) comes later, so init.lua calls this after it. Only the
-- default shares change: shares from a "portfolio=" token (source not
-- "default") stay. The win and utility-to-aggro switches stay as they are.
-- Answers true when the normal shares changed.
function M.refresh_defaults()
  local n = M.normal
  if n.source ~= "default" then return false end
  local b, f, a, u = default_shares()
  if n.back == b and n.front == f and n.aggro == a and n.util == u then
    return false
  end
  M.normal = { back = b, front = f, aggro = a, util = u, source = "default" }
  apply_live()
  return true
end

-- Win shares (spike.lua, C.FOCUS_SPIKE_WIN_SHARES): while the focused spike base
-- lead and pill rules pass, the live targets are FOCUS_SPIKE_WIN_BACK /
-- _FRONT / _AGGRO / _UTIL (source "win"). on = false puts the normal shares
-- back. Answers true when the live shares changed.
function M.set_win(on)
  on = on and true or false
  if on == M.win_on then return false end
  M.win_on = on
  apply_live()
  return true
end

-- Utility to aggro (spike.lua, C.FOCUS_SPIKE_UTIL_TO_AGGRO): while the deep
-- spike rules pass, the utility share is 0 and its share goes to aggro, on
-- top of the win shares or the normal shares. on = false puts the utility
-- share back. Answers true when the live shares changed.
function M.set_u2a(on)
  on = on and true or false
  if on == M.u2a_on then return false end
  M.u2a_on = on
  apply_live()
  return true
end

-- One canonical "tgt b/f/a/u (source)" string for EVERY place that displays the
-- targets (BrainTest panels, print2 lines, pool-grid term breakdowns, the
-- portfolio viz). Percent integers, so "tgt 0/25/75/0 (init_arg)".
-- C.PP_UTIL_PER_PILLS on (and utility to aggro off): the utility share is
-- not the target, so the 4th field is the real one. With total (the team
-- pill count): "u=N", N = PP.targets(total).utility; without:
-- "u=n/8" (ceil of the team pill count / PP_UTIL_PER_PILLS). Knob off: the
-- share, as before.
function M.targets_label(total)
  local u = string.format("%d", math.floor(M.TARGET_UTIL * 100 + 0.5))
  local per_n = M.util_per_n()
  if per_n then
    if total then
      u = string.format("u=%d", M.targets(total).utility)
    else
      u = string.format("u=n/%g", per_n)
    end
  end
  return string.format("tgt %d/%d/%d/%s (%s)",
    math.floor(M.TARGET_BACK  * 100 + 0.5),
    math.floor(M.TARGET_FRONT * 100 + 0.5),
    math.floor(M.TARGET_AGGRO * 100 + 0.5),
    u, M.targets_source)
end

-- PP_FRONT_C: the C copies of on_front_line, near_front and the
-- after_front neighbour count (braincore.c cpf_on_front_line,
-- cpf_near_front, cpf_neg_neighbours). They read the same grid as
-- cpf.influence_at, so the C is used only while cpf.influence_at is the
-- module's own function (a test may put its own in its place) and the
-- exe has the C copies.
local c_on_front = rawget(_G, "cpf_on_front_line")
local c_near_front = rawget(_G, "cpf_near_front")
local c_neg_nb = rawget(_G, "cpf_neg_neighbours")
local own_influence_at = cpf.influence_at
-- f itself, or the function inside it when f is a REPLAN_PROF timer
local function unwrapped(f)
  local rp = package.loaded["replan_prof"]
  local o = type(rp) == "table" and rp.orig and rp.orig[f]
  return o or f
end
local function front_c()
  return C.PP_FRONT_C ~= false and c_near_front ~= nil
    and rawequal(unwrapped(cpf.influence_at), own_influence_at)
end

-- A tile is on the front line if it has influence AND an orthogonal neighbor
-- of opposite sign (mirrors brainPathfinderFindFrontLine / the "3" overlay).
function M.on_front_line(tx, ty)
  if front_c() then return c_on_front(tx, ty) end
  if tx < 1 or tx > 254 or ty < 1 or ty > 254 then return false end
  local v = cpf.influence_at(tx, ty)
  if v == 0 then return false end
  local n = cpf.influence_at(tx, ty - 1)
  local s = cpf.influence_at(tx, ty + 1)
  local w = cpf.influence_at(tx - 1, ty)
  local e = cpf.influence_at(tx + 1, ty)
  if v > 0 then return n < 0 or s < 0 or w < 0 or e < 0 end
  return n > 0 or s > 0 or w > 0 or e > 0
end

local own_on_front_line = M.on_front_line

function M.near_front(mx, my, r)
  r = r or FRONT_NEAR_RADIUS
  if front_c() and rawequal(unwrapped(M.on_front_line), own_on_front_line) then
    return c_near_front(mx, my, r)
  end
  local r2 = r * r
  for dy = -r, r do
    for dx = -r, r do
      if dx * dx + dy * dy <= r2 and M.on_front_line(mx + dx, my + dy) then
        return true
      end
    end
  end
  return false
end

-- The front test for a placement CANDIDATE tile. C.PLACE_FRONT_NEAR_CHEB on:
-- a front-band tile within C.PLACE_FRONT_NEAR_CHEB_R, Chebyshev (a diagonal
-- counts as 1: r = 1 is the 3x3 round the tile). Each tile is asked with
-- M.on_front_line, which is the C copy (cpf_on_front_line) under PP_FRONT_C,
-- so the Lua and C answers are the same. Off: near_front with
-- C.FRONT_NEAR_RADIUS_PLACE (Euclidean), the old test.
function M.near_front_place(mx, my)
  if not C.PLACE_FRONT_NEAR_CHEB then
    return M.near_front(mx, my, C.FRONT_NEAR_RADIUS_PLACE or 0)
  end
  local r = C.PLACE_FRONT_NEAR_CHEB_R or 1
  for dy = -r, r do
    for dx = -r, r do
      if M.on_front_line(mx + dx, my + dy) then return true end
    end
  end
  return false
end

-- The classify() steps after the front test: "aggro" (own tile in enemy
-- influence, OR surrounded by it: >= AGGRO_NEG_NEIGHBORS of the 8 adjacent
-- tiles negative, which catches a positive tile boxed in by enemy), "back"
-- (positive influence, not surrounded), or nil (influence 0: unclaimed).
local function after_front(mx, my, inf)
  if inf < 0 then return "aggro" end
  local neg = 0
  if front_c() then
    neg = c_neg_nb(mx, my)
  else
  for dy = -1, 1 do
    for dx = -1, 1 do
      if not (dx == 0 and dy == 0)
         and (cpf.influence_at(mx + dx, my + dy) or 0) < 0 then
        neg = neg + 1
      end
    end
  end
  end
  if neg >= (C.AGGRO_NEG_NEIGHBORS or 5) then return "aggro" end
  if inf > 0 then return "back" end
  return nil
end

-- Precise classification of a pill/tile (front-line aware). Returns
-- (category, influence). `in_use` flags a pill reserved for a pill take.
-- `placing` = classifying a CANDIDATE TILE for a new placement (strategic
-- scan / heatmap / trail-drop / building-intent): uses the strict
-- FRONT_NEAR_RADIUS_PLACE (0 = must stand ON the front band) so a new pill
-- only counts as filling "front" when it's genuinely on the line. Existing
-- pills (identify) keep the looser FRONT_NEAR_RADIUS halo.
function M.classify(mx, my, in_use, placing)
  local inf = cpf.influence_at(mx, my)
  if in_use then return "utility", inf end
  -- front: on/near the front line (radius by purpose — see above).
  -- C.PLACE_FRONT_NEAR_CHEB: the placing test is near_front_place.
  if placing then
    if M.near_front_place(mx, my) then return "front", inf end
  elseif M.near_front(mx, my, FRONT_NEAR_RADIUS) then return "front", inf end
  local cat = after_front(mx, my, inf)
  if cat then return cat, inf end
  -- inf == 0, away from the line, not surrounded: unclaimed ground.
  -- FRONT_ZERO_IS_FRONT (constants.lua): true = treat as front (fillable);
  -- false = "beyond" -- not a portfolio role, so the placement scan's
  -- STRICT_NEED gate skips it and its sc3 term pays the beyond-front penalty.
  if C.FRONT_ZERO_IS_FRONT ~= false then return "front", inf end
  return "beyond", inf
end

-- Front needs a target (C.PLACE_FRONT_NEED_TARGET, 2026-11-04). A placement
-- spot counts as "front" only when at least one known enemy base, enemy pill
-- or neutral pill is within C.PLACE_FRONT_TARGET_RANGE tiles (Euclidean, tile
-- centre to tile centre, inclusive). Before this, a spot on the front band
-- (or on unclaimed ground) was "front" even with nothing in range, so the
-- bot put front pills where they could shoot nothing.
--
-- M.front_targets(world): the target list, built ONCE per placement scan
-- from this bot's own world model: world.pills with owner "hostile" or
-- "neutral", world.bases with owner "hostile", each with a known position
-- (mx, my) and, for pills, not in a tank. Entries are { mx, my, kind, id }.
-- Returns nil when the knob is off: M.place_classify is then classify().
function M.front_targets(world)
  if not C.PLACE_FRONT_NEED_TARGET then return nil end
  local t = {}
  if world and world.pills then
    for id, p in pairs(world.pills) do
      if (p.owner == "hostile" or p.owner == "neutral")
         and not p.in_tank and p.mx and p.my then
        t[#t + 1] = { p.mx, p.my, "pill", id }
      end
    end
  end
  if world and world.bases then
    for id, b in pairs(world.bases) do
      if b.owner == "hostile" and b.mx and b.my then
        t[#t + 1] = { b.mx, b.my, "base", id }
      end
    end
  end
  return t
end

-- Classify a placement CANDIDATE tile (classify(mx, my, false, true)) with
-- the target test above. tgts = M.front_targets(world); nil = the knob is
-- off, and the answer is exactly classify()'s. A "front" tile with no target
-- in range loses front credit and gets the class the classify() steps after
-- the front test give it: "aggro" (enemy influence or surrounded), "back"
-- (positive influence), or "beyond" (influence 0: the class classify() gives
-- unclaimed ground when FRONT_ZERO_IS_FRONT is false, so it fills no role).
-- Returns (category, influence, lost, nearest, dist): lost = true when the
-- tile lost front credit; nearest = the nearest target entry (nil when the
-- list is empty) and dist its distance in tiles. The last three are for the
-- PLACE_FRONT_NOTARGET log.
function M.place_classify(mx, my, tgts)
  local cat, inf = M.classify(mx, my, false, true)
  if cat ~= "front" or not tgts then return cat, inf end
  local r  = C.PLACE_FRONT_TARGET_RANGE or C.PILL_FIRE_RANGE or 8
  local r2 = r * r
  local best_d2, best = math.huge, nil
  for i = 1, #tgts do
    local e = tgts[i]
    local dx, dy = e[1] - mx, e[2] - my
    local d2 = dx * dx + dy * dy
    if d2 <= r2 then return cat, inf end
    if d2 < best_d2 then best_d2 = d2; best = e end
  end
  local nc = after_front(mx, my, inf) or "beyond"
  return nc, inf, true, best, best and math.sqrt(best_d2) or nil
end

-- Cached role for an EXISTING pill, re-evaluated every PILL_ROLE_REEVAL_TICKS
-- (~60s). Influence shifts over time — an aggressive pill can become a front
-- pill as the line moves — but classifying live every tick both costs the
-- near_front scan and makes categories flicker. Cache on the pill; refresh on
-- a stagger. `tick` drives the refresh; pass the current sim tick.
-- force_fresh: ignore the 60s cache and reclassify NOW. Used before committing
-- an irreversible decision off a pill's role (e.g. repositioning a "back" pill)
-- so a stale cache — or a front line that has since advanced over the pill —
-- can't trigger a move the rest of the team (who reclassified more recently)
-- disagrees with. Roles are per-bot and never shared, so the only defence
-- against acting on a stale role is to refresh it at the decision point.
-- peek: give the role this call would give, but do not write the cache.
-- A caller that only reads (spike.update_win, every tick) must not move
-- the re-evaluation times the placement code sees.
function M.role_of(pill, tick, force_fresh, peek)
  if not pill then return "front" end
  -- A pill carried IN A TANK is always utility (a mobile reserve).
  if pill.in_tank then return "utility" end
  -- A pill currently serving as a blocker in an active pill take is "utility"
  -- (overrides its back/front/aggro role) until the take ends. Driven live by
  -- the team blocker broadcast (pill._in_use), so it reverts automatically.
  if pill._in_use then return "utility" end
  tick = tick or 0
  local stale = force_fresh or (not pill.role) or (not pill.role_tick)
    or (tick - pill.role_tick) >= (C.PILL_ROLE_REEVAL_TICKS or 3000)
  if stale then
    if peek then return (M.classify(pill.mx, pill.my, false)) end
    pill.role      = (M.classify(pill.mx, pill.my, false))
    pill.role_tick = tick
  end
  return pill.role
end

-- Current friendly-pill counts per category, using the cached 60s role.
-- In-tank pills (own = "friendly", ally = "allied") always count as utility;
-- deployed friendly pills count by their cached role. peek: see role_of.
-- C.GPB_TEAM_CAP (Andrew, 2026-12-05): a pill in use as a take blocker (a
-- placed _in_use pill, or a carried pill held for a take: _blk_held, set by
-- init.lua from attack.gpb_team) is not counted in any role: it is not
-- utility (the utility target stays 0) and not part of the balance.
function M.counts(world, tick, peek)
  local c = { back = 0, front = 0, aggro = 0, utility = 0 }
  local skip_blk = C.GPB_TEAM_CAP
  if world and world.pills then
    for _, p in pairs(world.pills) do
      if skip_blk and (p._in_use or p._blk_held) then
        -- in use as a take blocker: left out (GPB_TEAM_CAP)
      elseif p.in_tank then
        if p.owner == "friendly" or p.owner == "allied" then
          c.utility = c.utility + 1
        end
      elseif p.owner == "friendly" and (p.health or 0) > 0 then
        local cat = M.role_of(p, tick, false, peek)
        c[cat] = (c[cat] or 0) + 1
      end
    end
  end
  return c
end

-- Priority order for filling the portfolio when pills are scarce: util first,
-- then front, then aggro, then back. The first pill a team gets should be a
-- carried utility blocker, not a back defender; back is the LAST role to fill.
M.FILL_PRIORITY = { "utility", "front", "aggro", "back" }

-- Target counts for a given total. Each category gets the FLOOR of its share
-- (default util 0 / front 50 / aggro 30 / back 20 — read LIVE from
-- M.TARGET_*, which "portfolio=" may have replaced), then the leftover rounding
-- slots are handed out in M.FILL_PRIORITY order — so for small totals util/
-- front/aggro fill before any back pill. (No forced >=1 back anymore: back is
-- the lowest priority; the base-guardian bonus handles must-cover bases.)
-- A role whose share is exactly 0 gets no leftover slot (utility-to-aggro sets
-- utility to 0: no pill is held back for it). Shares above 0 are unchanged.
--
-- per_n (C.PP_UTIL_PER_PILLS, Andrew, 2026-12-10): a number > 0 makes the
-- utility target ceil(total / per_n), capped at total, in place of the
-- utility share. The rest (total - utility) splits over front / aggro / back:
-- the floor of rest * share / (front + aggro + back) each, then the leftover
-- slots in M.FILL_PRIORITY order, utility getting none (a 0-share role gets
-- none either, unless all three shares are 0: then the rest is utility).
-- nil or 0 = the share rule below, unchanged.
local function targets_per_n(total, back, front, aggro, per_n)
  local u = math.ceil(total / per_n)
  if u > total then u = total end
  local rest = total - u
  local sum = back + front + aggro
  if sum <= 0 then return { back = 0, front = 0, aggro = 0, utility = total } end
  local t = {
    front = math.floor(rest * front / sum),
    aggro = math.floor(rest * aggro / sum),
    back  = math.floor(rest * back / sum),
  }
  local share = { utility = 0, front = front, aggro = aggro, back = back }
  local assigned = t.front + t.aggro + t.back
  local i = 0
  while assigned < rest do
    local cat = M.FILL_PRIORITY[(i % #M.FILL_PRIORITY) + 1]
    if cat ~= "utility" and share[cat] > 0 then
      t[cat] = t[cat] + 1
      assigned = assigned + 1
    end
    i = i + 1
  end
  return { back = t.back, front = t.front, aggro = t.aggro, utility = u }
end

local function targets_for(total, back, front, aggro, util, per_n)
  if total <= 0 then return { back = 0, front = 0, aggro = 0, utility = 0 } end
  if per_n then return targets_per_n(total, back, front, aggro, per_n) end
  local t = {
    utility = math.floor(total * util),
    front   = math.floor(total * front),
    aggro   = math.floor(total * aggro),
    back    = math.floor(total * back),
  }
  local assigned = t.utility + t.front + t.aggro + t.back
  local share = { utility = util, front = front, aggro = aggro, back = back }
  local skip_zero = (util > 0 or front > 0 or aggro > 0 or back > 0)
  local i = 0
  while assigned < total do
    local cat = M.FILL_PRIORITY[(i % #M.FILL_PRIORITY) + 1]
    if not (skip_zero and share[cat] == 0) then
      t[cat] = t[cat] + 1
      assigned = assigned + 1
    end
    i = i + 1
  end
  return { back = t.back, front = t.front, aggro = t.aggro, utility = t.utility }
end

-- The C.PP_UTIL_PER_PILLS divisor, or nil when the knob is off (nil, 0, not
-- a number) or utility to aggro is on (M.u2a_on: the deep spike utility is 0,
-- as it was before the knob). Read live, so a runtime preset=/cfg= counts.
local function util_per_n(u2a)
  local n = C.PP_UTIL_PER_PILLS
  if u2a or type(n) ~= "number" or n <= 0 then return nil end
  return n
end

-- The live divisor (util_per_n with the live utility to aggro), for
-- targets_label.
function M.util_per_n() return util_per_n(M.u2a_on) end

function M.targets(total)
  return targets_for(total, M.TARGET_BACK, M.TARGET_FRONT, M.TARGET_AGGRO, M.TARGET_UTIL,
                     util_per_n(M.u2a_on))
end

-- Target counts from the NORMAL shares (M.normal), whatever is live. The deep
-- spike pill rule reads these, so the win shares cannot switch themselves off.
-- Utility to aggro is never part of the normal shares, so PP_UTIL_PER_PILLS
-- applies here whenever the knob is on.
function M.normal_targets(total)
  local n = M.normal
  return targets_for(total, n.back, n.front, n.aggro, n.util, util_per_n(false))
end

-- ── Visualizers (R1 / brainstorm batch) ───────────────────────────────────
local _ROLE_COL = {
  back    = { 120, 160, 255 },
  front   = { 120, 255, 160 },
  aggro   = { 255, 140, 120 },
  utility = { 230, 210, 120 },
}

-- pill_roles: tint every friendly pill by its cached role + a letter (b/f/a/u).
function M.draw_roles(viz, world, tick)
  if not viz.is_on("pill_roles") or not viz.rect or not world or not world.pills then return end
  for _, p in pairs(world.pills) do
    if p.owner == "friendly" and (p.health or 0) > 0 then
      -- C.BRAIN_DEBUG_NO_FEEDBACK: peek, so the viz does not move the role cache.
      local role = M.role_of(p, tick, false, C.BRAIN_DEBUG_NO_FEEDBACK == true)
      local c = _ROLE_COL[role] or { 200, 200, 200 }
      viz.rect("pill_roles", p.mx, p.my, p.mx + 1, p.my + 1, c[1], c[2], c[3], 110)
      if viz.text then
        viz.text("pill_roles", p.mx + 0.5, p.my + 0.5, role:sub(1, 1):upper(),
                 "center", c[1], c[2], c[3], 240)
      end
    end
  end
end

-- front_band: the front "3" tiles (bright dots) plus the ~9-tile euclidean band
-- that defines the "front" category (faint rings, sparse to limit overdraw).
function M.draw_front_band(viz)
  if not viz.is_on("front_band") or not viz.circle then return end
  local fpts = cpf.find_front_line()
  local np = fpts and (__idiv(#fpts, 2)) or 0
  for i = 1, np do
    local mx, my = fpts[2 * i - 1], fpts[2 * i]
    viz.circle("front_band", mx + 0.5, my + 0.5, 0.4, 255, 255, 80, 200)
    if (i % 5) == 0 then
      viz.circle("front_band", mx + 0.5, my + 0.5, FRONT_NEAR_RADIUS, 255, 255, 80, 16)
    end
  end
end

return M
