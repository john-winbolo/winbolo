-- =========================================================================
-- test_reposition_cover_gates.lua -- standalone unit tests (2026-12-10) for
-- three reposition knobs (Andrew; debug session
-- 20261209_235434_1_helm100c_g016 bot0 t=18050: pill #13 at (136,116) was
-- the only cover for 4 friendly bases, back 1/1, and the bot moved it):
--   C.REPOSITION_REQUIRE_BACK_SURPLUS  no back pick while back <= target
--   C.REPOSITION_UNIQUE_COVER          base guard counts unique bases only;
--                                      the neighbour discount adds diagonals
--   C.REPOSITION_FRONT_ISOLATED        an isolated, idle front pill may be
--                                      the pick
--   1. knobs and presets
--   2. the g016 case: back 1/1 -> no_back_surplus; knob off -> pill #13
--   3. reposition_pos_terms: unique bases, diagonal neighbours, knob off
--   4. isolated front pill: qualifies; each gate blocks; knob off
-- No engine: path costs and roles are stubs.
--
-- Run from this directory:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_reposition_cover_gates.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local C      = require("constants")
C.REPAIR_BOOST, C.REPAIR_SMALL_TOPUP = false, false
-- The geometry below was written for Manhattan ranges (the mdist notes):
-- pin C.RANGE_EUCLID off. The knob-on cases set it on and back.
C.RANGE_EUCLID = false
local U      = require("util")
local cpf    = require("cpathfinder")
local threat = require("threat")
local PP     = require("pill_portfolio")
local danger = require("danger")
local squad  = require("squad")
local ally_state = require("ally_state")
local G      = require("goals")

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then
    pass = pass + 1
    print(string.format("  ok   %s", name))
  else
    fail = fail + 1
    print(string.format("  FAIL %s   (got %s)", name, tostring(got)))
  end
end

-- ── Engine stand-ins ─────────────────────────────────────────────────────
cpf.influence_at   = function() return 0 end
cpf.smart_cost_dij_only = function() return 10 end
U.is_placeable     = function() return true end
U.los_coverage     = function() return 0 end
U.ttype            = function() return 4 end
U.ttype_peek       = function() return 4 end   -- REPOS_TREE_SCARCE forest count (no forest)
threat.at          = function() return 0 end
threat.coverage_at = function() return 0 end
threat.pill_at     = function() return 0 end
danger.should_panic_build = function() return false, 0, "test" end
danger.tank_fire_age = function() return nil, nil end
squad.blitz_shot_lines = function() return nil end
_G.cpf_dijkstra_lookup_by_kind = function() return 33 end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.KIND_NORMAL = 0
_G.OBJECT_TANK = _G.OBJECT_TANK or 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
ally_state.init()
C.FOCUS_SPIKE_ENABLED = false
PP.role_of = function(p) return p._role or "back" end

-- Portfolio balance stub: the counts / targets the scan reads.
local COUNTS, TARGETS
PP.counts  = function() return COUNTS end
PP.targets = function() return TARGETS end
local function g016_balance()
  COUNTS  = { back = 1, front = 3, aggro = 0, utility = 1 }
  TARGETS = { back = 1, front = 3, aggro = 1, utility = 0 }
end

local LOG = {}
_G.BRAIN_DEBUG_MODE = true
local p2mt = getmetatable(require("print2"))
p2mt.__call = function(_, s) LOG[#LOG + 1] = tostring(s) end
local function count(pat)
  local n = 0
  for _, l in ipairs(LOG) do if l:find(pat) then n = n + 1 end end
  return n
end

local NOW = 18050
local KNOBS = { "REPOSITION_REQUIRE_BACK_SURPLUS", "REPOSITION_UNIQUE_COVER",
                "REPOSITION_FRONT_ISOLATED" }
local function knobs(on)
  for _, k in ipairs(KNOBS) do C[k] = on end
end

local function pill(mx, my, owner, role)
  return { mx = mx, my = my, owner = owner or "friendly", health = 15, in_tank = false,
           _role = role }
end
local function base(mx, my, owner) return { mx = mx, my = my, owner = owner } end

-- The g016 bot0 world at t=18049 (KWDIAG): friendly bases 5 6 7 10 13 14 15;
-- friendly pills 0 2 12 (front) and 13 (back); hostile pills 1 4 7 8 ...
local function g016_world()
  local w = { tick = NOW, pills = {}, bases = {} }
  local B = { [0] = {115,122,"hostile"}, [1] = {115,130,"hostile"}, [2] = {122,137,"hostile"},
              [3] = {130,137,"hostile"}, [4] = {137,130,"hostile"}, [5] = {137,122,"friendly"},
              [6] = {130,115,"friendly"}, [7] = {122,115,"friendly"}, [8] = {109,137,"hostile"},
              [9] = {115,143,"hostile"}, [10] = {109,115,"friendly"}, [11] = {137,143,"hostile"},
              [12] = {143,137,"hostile"}, [13] = {143,115,"friendly"}, [14] = {137,109,"friendly"},
              [15] = {115,109,"friendly"} }
  for id, b in pairs(B) do w.bases[id] = base(b[1], b[2], b[3]) end
  w.pills[0]  = pill(118, 115, "friendly", "front")
  w.pills[2]  = pill(110, 115, "friendly", "front")
  w.pills[12] = pill(109, 116, "friendly", "front")
  w.pills[13] = pill(136, 116, "friendly", "back")
  w.pills[1]  = pill(113, 122, "hostile")
  w.pills[4]  = pill(107, 122, "hostile")
  w.pills[7]  = pill(117, 125, "hostile")
  w.pills[8]  = pill(110, 125, "hostile")
  w.pills[6]  = pill(143, 126, "hostile")
  w.pills[14] = pill(138, 129, "hostile")
  return w
end

-- world.pill_at, as world.lua builds it (my*256+mx -> { {pill=p} }).
local function index(w)
  w.pill_at = {}
  for _, p in pairs(w.pills) do
    local k = p.my * 256 + p.mx
    w.pill_at[k] = w.pill_at[k] or {}
    table.insert(w.pill_at[k], { pill = p })
  end
  return w
end

local function info(o)
  o = o or {}
  return { player_number = 0, man_status = C.LGM_INTANK, inboat = false,
           shells = 26, armour = 40, carried_pills = 0, trees = 8,
           players = {}, tankx = (o.tx or 111) * 256 + 128, tanky = (o.ty or 113) * 256 + 128,
           allies = 0, player_bots = 0, objects = {} }
end

local eval_repo = G._POOL_EVALUATORS[10]
local function repo(w, o)
  o = o or {}
  local st = { tick = NOW, perc = { enemy_tanks = o.enemy_tanks or {} }, phase = "mid",
               _repo_enemy_activity = o.act or {} }
  local inf = info(o)
  return eval_repo(st, index(w), inf, 111, 113, false, inf.shells, false), st
end

-- ── 1. knobs ─────────────────────────────────────────────────────────────
print("1. knobs and presets")
for _, k in ipairs(KNOBS) do
  check(k .. " default true", C[k] == true, C[k])
  check(k .. " PRESETS.mast = false", C.PRESETS.mast[k] == false, C.PRESETS.mast[k])
  check(k .. " PRESETS.keel = false", C.PRESETS.keel[k] == false, C.PRESETS.keel[k])
end

-- ── 2. g016: back 1/1 ────────────────────────────────────────────────────
print("2. g016 bot0 t=18050: back 1/1")
do
  knobs(true); g016_balance()
  LOG = {}
  local r, st = repo(g016_world())
  check("knobs on: reject no_back_surplus", r and r._reject == "no_back_surplus", r and r._reject)
  check("knobs on: no candidate", st._repo_candidate == nil, st._repo_candidate)
  check("knobs on: surplus block flag for the viz", st._repo_surplus_block == true,
        st._repo_surplus_block)
  if HAS_PRINT2 then
    check("knobs on: pills 2 and 12 fail front-iso as not_isolated",
          count("REPO_FRONT_ISO t=%d+ pill#2 @%(110,115%) not_isolated") == 1
          and count("REPO_FRONT_ISO t=%d+ pill#12 @%(109,116%) not_isolated") == 1, #LOG)
  end

  knobs(false); g016_balance()
  r, st = repo(g016_world())
  check("knobs off: BID on pill #13 (old rule)", r and r._reject == nil and r.goal
        and r.goal.target_id == 13, r and (r._reject or (r.goal and r.goal.target_id)))

  -- only the surplus knob on, back over target: the pick is allowed.
  knobs(false); C.REPOSITION_REQUIRE_BACK_SURPLUS = true
  COUNTS  = { back = 2, front = 3, aggro = 0, utility = 1 }
  TARGETS = { back = 1, front = 3, aggro = 1, utility = 0 }
  local w = g016_world(); w.pills[0]._role = "back"
  r, st = repo(w)
  check("surplus knob on, back 2/1: a back BID", r and r._reject == nil and r.goal
        and (r.goal.target_id == 13 or r.goal.target_id == 0),
        r and (r._reject or (r.goal and r.goal.target_id)))
  check("surplus knob on, back 2/1: no block flag", st._repo_surplus_block == false,
        st._repo_surplus_block)
end

-- ── 3. reposition_pos_terms ──────────────────────────────────────────────
print("3. unique base cover + diagonal neighbours")
do
  g016_balance()
  local W = C.PILL_REPOSITION_BASE_PROTECT_W
  local A = C.PILL_REPOSITION_CARDINAL_ADJ_W
  local function terms(w, pid, st)
    st = st or { tick = NOW }
    local p = w.pills[pid]
    local pos, surp, card_disc, base_pen, act, tank, nb_cov, nb_all, card =
      G.reposition_pos_terms(st, w, pid, p, p._role, COUNTS, TARGETS, {}, 13, {})
    return { pos = pos, card_disc = card_disc, base_pen = base_pen,
             nb_cov = nb_cov, nb_all = nb_all, card = card }, st
  end

  knobs(false); C.REPOSITION_UNIQUE_COVER = true
  local w = index(g016_world())
  local t13 = terms(w, 13)
  check("on: pill #13 4 unique bases, basep 4 x W", t13.nb_cov == 4 and t13.base_pen == 4 * W,
        t13.nb_cov .. "/" .. t13.base_pen)
  local t2 = terms(w, 2)
  check("on: pill #2 shares base 10 with #12 -> basep 0",
        t2.nb_all == 1 and t2.nb_cov == 0 and t2.base_pen == 0, t2.nb_all .. "/" .. t2.nb_cov)
  check("on: pill #2 diagonal #12 -> 1 neighbour, -card W", t2.card == 1 and t2.card_disc == A,
        t2.card .. "/" .. t2.card_disc)
  local t12 = terms(w, 12)
  check("on: pill #12 basep 0, 1 diagonal neighbour",
        t12.base_pen == 0 and t12.card == 1, t12.base_pen .. "/" .. t12.card)
  local t0 = terms(w, 0)
  check("on: pill #0 base 7 unique -> 1 x W", t0.nb_cov == 1 and t0.base_pen == W, t0.nb_cov)

  -- a carried pill does not cover a base.
  local w2 = g016_world(); w2.pills[12].in_tank = true; index(w2)
  local t2c = terms(w2, 2)
  check("on: #12 in tank -> base 10 unique to #2", t2c.nb_cov == 1, t2c.nb_cov)

  -- per-tick cache: same tick + world reuses the table.
  local st = { tick = NOW }
  terms(w, 13, st)
  local cache = st._repo_bcov
  terms(w, 2, st)
  check("coverage cached per tick", cache ~= nil and st._repo_bcov == cache, tostring(cache))
  st.tick = NOW + 1
  terms(w, 2, st)
  check("cache rebuilt on a new tick", st._repo_bcov ~= cache, tostring(st._repo_bcov))

  C.REPOSITION_UNIQUE_COVER = false
  t2 = terms(w, 2)
  check("off: pill #2 basep 1 x W (old rule)", t2.base_pen == W and t2.nb_cov == 1, t2.base_pen)
  check("off: pill #2 diagonal not counted", t2.card == 0 and t2.card_disc == 0, t2.card)
  t13 = terms(w, 13)
  check("off: pill #13 basep 4 x W", t13.base_pen == 4 * W, t13.base_pen)
end

-- ── 4. isolated front pill ───────────────────────────────────────────────
print("4. REPOSITION_FRONT_ISOLATED")
do
  -- Front pill #20 at (60,60); back pill #21 far away at (200,200), at target.
  local function iso_world()
    local w = { tick = NOW, pills = {}, bases = {} }
    w.pills[20] = pill(60, 60, "friendly", "front")
    w.pills[21] = pill(200, 200, "friendly", "back")
    w.bases[1]  = base(200, 205, "friendly")
    return w
  end
  local function setbal()
    COUNTS  = { back = 1, front = 1, aggro = 0, utility = 0 }
    TARGETS = { back = 1, front = 1, aggro = 0, utility = 0 }
  end
  knobs(true); setbal()

  LOG = {}
  local r, st = repo(iso_world(), { tx = 62, ty = 60 })
  check("qualifies: BID on front pill #20 with back 1/1", r and r._reject == nil and r.goal
        and r.goal.target_id == 20, r and (r._reject or (r.goal and r.goal.target_id)))
  local c20 = G.repo_pill_cand(st, 20)
  check("cand row front_iso", c20 and c20.front_iso == true, c20 and c20.front_iso)
  check("vote candidate carries front_iso (no pair)", st._repo_candidate
        and st._repo_candidate.front_iso == true, st._repo_candidate and st._repo_candidate.front_iso)
  if HAS_PRINT2 then
    check("log REPO_FRONT_ISO ok", count("REPO_FRONT_ISO t=%d+ pill#20 @%(60,60%) ok") == 1, #LOG)
  end
  check("back pill #21 still blocked (no surplus)",
        G.repo_pill_cand(st, 21) and G.repo_pill_cand(st, 21).front_iso == false, "-")

  -- throttle: the same verdict on a second scan logs nothing new.
  local before = count("REPO_FRONT_ISO")
  st._repo_score = nil
  eval_repo(st, index(iso_world()), info({ tx = 62, ty = 60 }), 62, 60, false, 26, false)
  check("throttled: same verdict, no new line", count("REPO_FRONT_ISO") == before,
        count("REPO_FRONT_ISO"))

  local function why_of(w, o)
    LOG = {}
    local rr = repo(w, o)
    local line = nil
    for _, l in ipairs(LOG) do if l:find("REPO_FRONT_ISO t=%d+ pill#20 ") then line = l end end
    return line and line:match("%) (%S+)$"), rr
  end

  local w = iso_world(); w.pills[22] = pill(64, 64, "friendly", "back")   -- mdist 8
  local why, rr = why_of(w)
  if HAS_PRINT2 then
    check("friendly pill at 8 tiles -> not_isolated", why == "not_isolated", why)
  end
  check("  ... no pick", rr and rr._reject == "no_back_surplus", rr and rr._reject)
  w = iso_world(); w.pills[22] = pill(64, 65, "friendly", "back")         -- mdist 9
  why = why_of(w)
  if HAS_PRINT2 then
    check("friendly pill at 9 tiles -> ok", why == "ok", why)
  end
  -- C.RANGE_EUCLID on: the same pill is 6.40 straight-line tiles away.
  C.RANGE_EUCLID = true
  w = iso_world(); w.pills[22] = pill(64, 65, "friendly", "back")         -- edist 6.40
  why = why_of(w)
  if HAS_PRINT2 then
    check("RANGE_EUCLID on: friendly pill at 6.40 tiles -> not_isolated", why == "not_isolated", why)
  end
  w = iso_world(); w.pills[22] = pill(66, 66, "friendly", "back")         -- edist 8.49, mdist 12
  why = why_of(w)
  if HAS_PRINT2 then
    check("RANGE_EUCLID on: friendly pill at 8.49 tiles -> ok", why == "ok", why)
  end
  C.RANGE_EUCLID = false

  w = iso_world(); w.bases[2] = base(66, 62, "friendly")                   -- mdist 8
  why = why_of(w)
  if HAS_PRINT2 then
    check("friendly base within 8 -> covers_base", why == "covers_base", why)
  end

  why = why_of(iso_world(), { enemy_tanks = { { mx = 70, my = 60 } } })   -- mdist 10 <= 13
  if HAS_PRINT2 then
    check("enemy tank within tank radius -> enemy_near", why == "enemy_near", why)
  end

  why = why_of(iso_world(), { act = { [20] = NOW - 100 } })
  if HAS_PRINT2 then
    check("recent enemy activity -> enemy_near", why == "enemy_near", why)
  end
  why = why_of(iso_world(), { act = { [20] = NOW - 2000 } })
  if HAS_PRINT2 then
    check("decayed enemy activity -> ok", why == "ok", why)
  end

  w = iso_world(); w.pills[30] = pill(66, 68, "hostile")                   -- edist 10
  why = why_of(w)
  if HAS_PRINT2 then
    check("hostile pill within 10 -> enemy_pill", why == "enemy_pill", why)
  end
  w = iso_world(); w.pills[30] = pill(67, 68, "hostile")                   -- edist 10.6
  why = why_of(w)
  if HAS_PRINT2 then
    check("hostile pill at 10.6 -> ok", why == "ok", why)
  end

  knobs(false); C.REPOSITION_REQUIRE_BACK_SURPLUS = true
  LOG = {}
  r = repo(iso_world(), { tx = 62, ty = 60 })
  check("front knob off: no front pick", r and r._reject == "no_back_surplus", r and r._reject)
  check("front knob off: no REPO_FRONT_ISO line", count("REPO_FRONT_ISO") == 0, count("REPO_FRONT_ISO"))
end

knobs(true)
print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
