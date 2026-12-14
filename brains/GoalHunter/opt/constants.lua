-- =========================================================================
-- GoalHunter/constants.lua ??? terrain costs, tuning parameters
-- =========================================================================

local M = {}

M.BRAIN_NAME = "GoalHunter"
M.LOG_STANDOFF_CANDIDATES = false  -- print every standoff candidate (very verbose)

-- Which mode this bot is asked to run in, and how hard it is asked to play.
-- Both are the host's per-bot lobby choice and arrive as "mode=<key>" and
-- "difficulty=<key>" tokens in BRAIN_INIT_ARG (see the init-arg block in
-- init.lua); both are also settable directly with cfg=MODE=<key> /
-- cfg=DIFFICULTY=easy for a bench.
--
-- The MANIFEST that decides which keys exist is modes.txt beside this file:
-- it lists this brain's modes and, per mode, that mode's difficulty levels.
-- The lobby reads it to fill its two dropdowns, so adding a mode or a level
-- needs no C code: modes.txt, plus the mode's bundles in M.MODE_LEVELS.
--
-- The pair picks a knob bundle out of M.MODE_LEVELS (at the end of this
-- file), which init.lua applies before any preset= or cfg=. A new mode also
-- needs its bundles there; a mode with no bundle runs these constants.
-- Modes today: default (hard = these constants, medium/easy = handicaps)
-- and turtle (default's levels plus PILL_PLACE_TURTLE). They are also
-- echoed in the init-arg log and stored on state.mode / state.difficulty.
M.MODE = "default"
M.DIFFICULTY = "hard"

-- How many GoalHunter bots this machine can run at full strength, the
-- answer Brain.capacity gives the engine (capacity.lua):
--   floor(physical_cores * (speed_1t / CAPACITY_REF_1T) * CAPACITY_K)
-- clamped to 1..16. CAPACITY_REF_1T is the 1-thread CPU speed test score of
-- the reference machine (a 4-core i5-6600, about 25,000); CAPACITY_K scales
-- the whole answer. Advice only: the lobby stops Add Bot at this count on
-- the machine the bots run on; it changes nothing in a game. 1.5 (was
-- 1.0): a 6-core Ryzen 5 5600 (speed_1t about 33,500) answers 12.
M.CAPACITY_K = 1.5
M.CAPACITY_REF_1T = 25000

-- The "less capacity" band of the lobby's bot slots boxes: with x the raw
-- answer before it is rounded down (x = physical_cores * (speed_1t /
-- CAPACITY_REF_1T) * CAPACITY_K, or the CAPACITY_V2 value), a count n is
--   full capacity     n <= floor(x)
--   less capacity     floor(x) < n <= floor(x * CAPACITY_LESS_MULT)
--   limited capacity  n > floor(x * CAPACITY_LESS_MULT)
-- In the less band the bots play at tiers 7-9 (pill take v2 kept); past it
-- they fall to tier 6 and lower (the old pill evaluator). Measured Dec 1:
-- the desktop ran 16 bots (x 10.91) with 0.083% overruns on its worst bot,
-- the Lenovo 11 bots (x 8.48) with 0.240%, and the tiers stayed 9-10. 1.28
-- fits the Lenovo, the tighter machine. Advice only (capacity_bands): it
-- changes nothing in a game.
M.CAPACITY_LESS_MULT = 1.28

-- CAPACITY_V2 (default false; MAST false): the answer from one core's
-- speed and the per-bot budget, fitted to the model clock sweep of Nov 29
-- (D:/Development/pt2_prof_nov25/modelclock/capacity). A think runs on one
-- core, so one-core speed decides whether a bot fits its budget:
--   s       = CAPACITY_V2_REF_1T / speed_1t   (1.0 = the Ryzen 5 5600)
--   runners = worker_threads + 1 (logical_cores when no pool)
--   B       = 20 - CAPACITY_V2_SERIAL_MS * s - CAPACITY_V2_RESERVE_MS
--             - CAPACITY_V2_SAFETY_MS          (the server's brain budget)
--   T(N)    = min(B, B * runners / N)          (the per-bot target)
-- The answer is the largest N in 1..16 with T(N) / s >= CAPACITY_V2_BOT_MS
-- (1 when none). CAPACITY_V2_BOT_MS = 3.6 desktop ms is the "playable"
-- cut (worst bot tier mean >= 7, overrun <= 5%): the sweep passes at 3.76
-- and 3.42 (tier 7.1) and fails at 3.42 (tier 6.6) and 3.13. 11 gives
-- "full strength" (tier 9.5, overrun 1%, pill take v2 alive). Advice only.
M.CAPACITY_V2 = false
M.CAPACITY_V2_REF_1T = 30314
M.CAPACITY_V2_BOT_MS = 3.6
M.CAPACITY_V2_SERIAL_MS = 0.05
M.CAPACITY_V2_RESERVE_MS = 6.0
M.CAPACITY_V2_SAFETY_MS = 2.0
M.CAPACITY_V2_TICK_MS = 20.0

M.TWO_PI = 2 * math.pi
M.MAP_W  = 256
M.WU     = 256   -- world-units per map square; centre = +0x80

-- Incremental A* budget: node expansions per game tick
M.ASTAR_BUDGET   = 1500

-- Recompute the path after this many ticks even if the goal hasn't changed
M.PATH_MAX_AGE   = 120  -- ~2.4 s

-- 8-connected neighbor offsets (N, E, S, W, NE, SE, SW, NW)
-- Cardinal dirs have cost multiplier 1.0, diagonals ~1.41
M.DIRS8 = {
  {0,-1, 1.0}, {1,0, 1.0}, {0,1, 1.0}, {-1,0, 1.0},       -- N, E, S, W
  {1,-1, 1.41}, {1,1, 1.41}, {-1,1, 1.41}, {-1,-1, 1.41},  -- NE, SE, SW, NW
}

-- Terrain type aliases (match engine constants)
M.T_BUILDING  = 0
M.T_RIVER     = 1
M.T_SWAMP     = 2
M.T_CRATER    = 3
M.T_ROAD      = 4
M.T_FOREST    = 5
M.T_RUBBLE    = 6
M.T_GRASS     = 7
M.T_HALFBUILD = 8
M.T_BOAT      = 9
M.T_DEEPSEA   = 10
M.T_REFBASE   = 11
M.T_PILLBOX   = 12

-- Unexplored tile terrain type (get_terrain() returns 13 for unseen tiles)
M.T_UNKNOWN = 13

-- Land-mode terrain costs (lower = faster)
-- Derived from engine mapGetSpeed() in bolo_map.h ??? cost ??? 16 / max_speed.
-- Road=16, Grass=12, Forest=6, Swamp/Crater/Rubble=3, Building=0.
-- Swamp/crater/rubble are 5.3?? slower than road on paper, but the low
-- max-speed (3) means ~85 ticks per tile vs ~16 on road, and the tank is
-- vulnerable to pill fire the entire time.  We add extra weight (??1.5) to
-- discourage routing through slow terrain near threats.
M.TERRAIN_COST_LAND = {
  [M.T_ROAD]      = 1,     -- speed 16
  [M.T_REFBASE]   = 1,     -- speed 16
  [M.T_GRASS]     = 2,     -- speed 12 ??? 16/12 ??? 1.3, rounded up
  [M.T_BOAT]      = 2,     -- speed 16 (embarkation point)
  [M.T_FOREST]    = 3,     -- speed 6  ??? 16/6 ??? 2.7
  [M.T_RUBBLE]    = 8,     -- speed 3  ??? 16/3 ??? 5.3 ?? 1.5 vulnerability weight
  [M.T_SWAMP]     = 8,     -- speed 3  ??? 16/3 ??? 5.3 ?? 1.5 vulnerability weight
  [M.T_CRATER]    = 8,     -- speed 3  ??? 16/3 ??? 5.3 ?? 1.5 vulnerability weight
  [M.T_PILLBOX]   = 2,     -- only passable if dead; cost approximates terrain underneath (grass)
  [M.T_RIVER]     = -1,    -- dynamic: cost depends on ammo (see sq_cost)
  [M.T_DEEPSEA]   = 9999,  -- instant death without a boat
  [M.T_BUILDING]  = 9999,  -- speed 0 (wall)
  [M.T_HALFBUILD] = 9999,  -- speed 0 (wall)
  [M.T_UNKNOWN]   = 3,     -- unexplored: assume passable, cost like forest
}

-- Per-terrain tank MAX SPEED (WU/tick), mirrored from the engine's
-- MAP_SPEED_T* table (bolo_map.h). Used by the tank-combat lead calc to
-- forward-simulate a target's terrain-limited path over the shell's flight
-- (a shell can outlast a road->swamp transition, so a constant-velocity
-- extrapolation misses). Unknown/unseen tiles assume grass.
M.MAP_SPEED = {
  [M.T_BUILDING]  = 0,
  [M.T_RIVER]     = 3,
  [M.T_SWAMP]     = 3,
  [M.T_CRATER]    = 3,
  [M.T_ROAD]      = 16,
  [M.T_FOREST]    = 6,
  [M.T_RUBBLE]    = 3,
  [M.T_GRASS]     = 12,
  [M.T_HALFBUILD] = 0,
  [M.T_BOAT]      = 16,
  [M.T_DEEPSEA]   = 3,
  [M.T_REFBASE]   = 16,
  [M.T_PILLBOX]   = 0,
  [M.T_UNKNOWN]   = 12,   -- assume grass for unseen tiles
}

-- Boat-mode terrain costs.
-- Land tiles are expensive because touching land destroys the boat permanently.
-- A* should strongly prefer staying in water and only disembark near the goal.
M.TERRAIN_COST_BOAT = {
  [M.T_RIVER]     = 2.5,   -- afloat: between grass (2) and forest (3)
  [M.T_DEEPSEA]   = 2.5,   -- afloat: between grass (2) and forest (3)
  [M.T_BOAT]      = 2.5,   -- transition point (matches afloat cost)
  [M.T_ROAD]      = 20,    -- disembark: lose boat
  [M.T_REFBASE]   = 20,    -- disembark: lose boat
  [M.T_GRASS]     = 20,    -- disembark: lose boat
  [M.T_FOREST]    = 25,    -- disembark into slow terrain, lose boat
  [M.T_RUBBLE]    = 30,    -- disembark into slow terrain, lose boat
  [M.T_SWAMP]     = 30,    -- disembark into slow terrain, lose boat
  [M.T_CRATER]    = 30,    -- disembark into slow terrain, lose boat
  [M.T_PILLBOX]   = 20,    -- disembark: lose boat
  [M.T_BUILDING]  = 9999,
  [M.T_HALFBUILD] = 9999,
  [M.T_UNKNOWN]   = 20,    -- unexplored: assume land, lose boat
}

-- Tank max speed per terrain (from bolo_map.h MAP_SPEED_T* defines).
-- Used to scale pill danger by exposure time: slow terrain = more damage taken.
M.TERRAIN_SPEED = {
  [M.T_ROAD]      = 16,
  [M.T_REFBASE]   = 16,
  [M.T_BOAT]      = 16,
  [M.T_GRASS]     = 12,
  [M.T_FOREST]    = 6,
  [M.T_RUBBLE]    = 3,
  [M.T_SWAMP]     = 3,
  [M.T_CRATER]    = 3,
  [M.T_RIVER]     = 3,
  [M.T_DEEPSEA]   = 3,
  [M.T_PILLBOX]   = 16,  -- dead pill = grass-like
  [M.T_BUILDING]  = 0,
  [M.T_HALFBUILD] = 0,
}

-- Pill danger zone tuning
M.PILL_DANGER_BASE  = 8    -- cost penalty from a calm hostile pill at point-blank
M.PILL_DANGER_ANGER = 200  -- additional penalty when fully angry (anger=1.0, quadratic)
-- PILL DANGER MULTIPLIER (2026-10-15): every pill's danger stamp (the
-- pill grid the pathfinder, the goal costs and the attack spot safety read)
-- is multiplied by this, and so is the crossfire term attack.lua prices an
-- attack spot with.  A script sets it with cfg=PILL_DANGER_MULT=<n>; a
-- change on a running brain rebuilds the pill grid on the next think.
-- Pillbox Tag sets 0.01 on every bot, so pills count almost nothing.
-- 1.0 = no change (an ordinary game).
M.PILL_DANGER_MULT  = 1.0  -- keel 1.0
-- PILL_DANGER_LIVE_TERRAIN (2026-12-08, bug fix, HELM): the pill danger
-- stamp reads each tile's terrain factor (16 / speed, hazard neighbour,
-- tree hide) from the live map when it stamps (gh_threat.stamp_pill). Off
-- (MAST, KEEL) = the factor cache built on the first think and refreshed
-- only for tiles the brain saw change. A tile changed out of its sight kept
-- its old factor: arena A's field, painted grass after the brain started,
-- still priced as deep sea (x5.3), so every grass standoff cost about 4x the
-- road band's and Alpha drove east round the pill in job 3 (tie5).
M.PILL_DANGER_LIVE_TERRAIN = true  -- 2026-12-08
-- CHARGE_SHOT_PILL_STOP (2026-12-08, bug fix, HELM): the charge (steering
-- attack_pill_steer) fires, and picks its aim point, only on a shell line
-- with no live pill before the target. Its shell test is a plain tile walk
-- that stops at nothing, so a line through our own blocker pill passed:
-- arena A job 2 (tie6), 13 shots into our blocker (136,123) until it died.
-- Off (MAST, KEEL): the target on the walk is enough, as before.
M.CHARGE_SHOT_PILL_STOP = true  -- 2026-12-08
-- QUICK_REPAIR_LIVE_ENTRY (2026-12-08, bug fix, HELM): a quick repair of a
-- LIVE blocker (top-up) counts the builder as in danger from the tick he
-- steps onto the blocker square (the engine's walk, cpf_lgm_walk_path_wu),
-- not from his arrival at its centre. A shell that hits the live pill
-- explodes on that square, so it kills him there before he reaches the
-- centre. The early rule (T_safe + margin) and the fire check's stay window
-- start at that entry tick. Before: tie7 A take 2, send at t=1641 walk=39
-- (centre 1681); he stepped onto (136,123) at 1674 and the target's last
-- shot (fired 1643, landed 1675) killed him. Off (MAST, KEEL) = centre.
M.QUICK_REPAIR_LIVE_ENTRY = true  -- 2026-12-08
-- QUICK_REPAIR_SHELL_TILE_EXIT (2026-12-08, bug fix, HELM): the quick
-- repair of a DEAD blocker waits for every hostile shell on its tile to
-- LEAVE the tile (or end its life there), not only to enter it. A dead pill
-- does not stop a shell; it flies on over the square for about 8 ticks, and
-- the pill rebuilt in that time stops it at once: the blast kills the
-- builder on the square. Before: lenovo_watch_oil 20261208_222708 bot0, send
-- at t=4458 with T_safe=4472 (a neutral shell entered (134,133) at 4472);
-- he rebuilt the pill at 4479 while that shell was still over the tile, and
-- died. Off (MAST, KEEL) = the entry tick, as before.
M.QUICK_REPAIR_SHELL_TILE_EXIT = true  -- 2026-12-08
-- TAKE_COVER_NEED_SAFER_PICK (2026-12-09, bug fix, HELM): take_cover bids
-- only when its pick is safer than where the tank stands (margin > 0). The
-- haul / panic_no_build floor (cost 10) and the bad_ground bid (60 - margin)
-- did not look at the margin, so they sent the tank to a WORSE tile.
-- Before: lenovo_watch_oil 20261208_222708 bot1 t=89847 (brain tick, 29:57):
-- at (126,125) beside enemy pill #9 (125,125), panic_no_build bid 10 for the
-- sticky pick (125,124): safety -8.4 vs here -8.1 (margin -0.4), also
-- beside #9. It beat flee_to_base (95.0), and the bot flipped take_cover /
-- flee / refuel without reaching a safe place. Standing on the pick keeps
-- the old hold rules. Off (MAST, KEEL) = the old bids. No new numbers.
M.TAKE_COVER_NEED_SAFER_PICK = true  -- 2026-12-09
-- TAKE_COVER_PATH_DANGER_W (2026-12-09, Andrew approved 0.05, HELM): the
-- take_cover pick prices the pill-danger part of the travel at this weight;
-- the terrain part keeps TAKE_COVER_W_TRAVEL (0.6).
--   adj = safety - 0.6 * (travel - path_danger) - 0.05 * path_danger
-- path_danger = what the path search added for pill danger on the way
-- (cpathfinder.smart_cost_split). Before, the danger on the way counted at
-- 0.6, 4x the exposure at the spot (W_EXPO 0.15), so a tile beside the pill
-- beat a safe tile further off. lenovo_watch_oil 20261208_222708 bot1
-- t=89847 (brain tick, 29:57): pick (125,124) beside #9, safety -8.4,
-- travel 283; safe (126,134), safety 19.0, travel 539; old adj -178.2 vs
-- -304.4. Break-even weight is about 0.07.
-- TAKE_COVER_PATH_DANGER is the on/off switch; the weight stays a number,
-- because a preset or cfg= token cannot put false into a number constant
-- (init.lua _cfg_set refuses a type change). Off (MAST, KEEL) = the whole
-- travel at 0.6, as before.
M.TAKE_COVER_PATH_DANGER = true    -- 2026-12-09
M.TAKE_COVER_PATH_DANGER_W = 0.05  -- 2026-12-09 Andrew
-- TAKE_COVER_OUT_OF_RANGE (2026-12-09, Andrew via coordinator, HELM): a
-- take_cover tile inside any enemy (hostile or neutral, alive) pill's
-- range (PILL_RANGE_MAP, 9 squares) never wins over a tile outside every
-- pill's range, and the sticky pick does not hold such a tile when the scan
-- found an out-of-range one. No out-of-range tile = the old ranking.
-- Why: with TAKE_COVER_PATH_DANGER_W alone, take_cover_safer_pick (ROOST)
-- picked (126,128) beside #9 at t=97 (margin +7.9, path_danger 342) and
-- held it to t=247; out of #9's range at f+401 (limit 300). Off (MAST,
-- KEEL) = the old ranking. No new numbers.
M.TAKE_COVER_OUT_OF_RANGE = true  -- 2026-12-09
-- TAKE_COVER_LETHAL_PATH (2026-12-10, bug fix, HELM; needs
-- TAKE_COVER_PATH_DANGER): take_cover never picks a tile whose path the
-- tank cannot live through, and the danger on the way weighs more as the
-- armour runs down. Engine facts only, no new numbers:
--   ticks  = per path tile (the start tile left out) 256 / TERRAIN_SPEED,
--            x1.41 on a diagonal step (the path search's own price)
--   shots  = per enemy pill (hostile or neutral, alive, deployed):
--            floor(ticks on tiles within its range (live pill_range,
--            2048 wu = 8 squares) / its reload at its anger now)
--            (pt2_start.pill_interval: 100 50 25 12 6, as PT2 finish lock)
--   damage = sum of shots x the armour one shell takes (live hit_taken, 5)
--   lethal = damage >= armour: the tile is rejected (lethal_path). Every
--            tile lethal = no take_cover bid (reject lethal_path), so the
--            other goals (refuel, the take, the fight) decide.
--   weight = TAKE_COVER_PATH_DANGER_W x full armour / armour (0.05 at
--            40, 0.10 at 20, 0.20 at 10); the sticky pick obeys both.
-- Why: lenovo bench HELM vs MAST, DH-Oil Rig Corners (brain ticks):
--   20261209_235434_2_helm100c_g016 bot1 t=29210: armour 20 beside angry
--   enemy pill #14 (137,109); pick (128,110), travel 1079, path_danger
--   1058 (98%), adj -70.4 at 0.05; dead at t=29261 on the way.
--   20261209_235434_3_helm100c_g016 bot1 t=44697: armour 25 refuelling at
--   base #10; pick (108,123), travel 1197, path_danger 1142 (95%); dead
--   at t=44941, never left (110,114).
-- Off (MAST, KEEL) = the old pick and the flat 0.05.
M.TAKE_COVER_LETHAL_PATH = true  -- 2026-12-10
-- TAKE_COVER_PRETEND_HAUL_MARGIN (2026-12-10, bug fix, HELM): the haul
-- floor (TAKE_COVER_HAUL_FLOOR) for a HAUL_SHELL_SPLIT pretend carry (no
-- pill aboard, a pill take in an earlier step, a shell coming) needs the
-- pick to clear the calm danger margin TAKE_COVER_MIN_DANGER_MARGIN (8),
-- as an untriggered move does. A pretend carry has no pill to save; the
-- take is what is at stake. Below the margin the row falls through to the
-- other triggers (bad_ground, calm, reject) as if haul had not fired.
-- Why: 20261209_223606_4_helm100c_g010 bot0 t=71563 (brain tick, 23:52):
-- armour 30, attack_pill #10 plan_position; HAUL_SHELL no_blocker pill#11
-- pretend=true; take_cover bid 10 (hysteresis skipped) for (125,123),
-- danger margin 0.7, and beat the take (184.2). The take was dropped.
-- Off (MAST, KEEL) = the floor at any margin > 0.
M.TAKE_COVER_PRETEND_HAUL_MARGIN = true  -- 2026-12-10
-- DEFEND_ALARM_ALLY_SHELL_EXEMPT (2026-12-11, bug fix, HELM; needs
-- DEFEND_ALARM_HEAT): an ally's (or our own) shell that hits a team pill
-- is not an enemy hit for the defend alarm, also when pill strays were
-- near the pill at the time. Two parts (perception.lua):
--   (a) shell_source_class never answers "tank" for a NEUTRAL-labelled
--       shell (pillbox fire): a back-ray miss blames the nearest live
--       hostile/neutral pill in range (PILLBOX_RANGE_WU), else "npill".
--   (b) the own/ally heat exemption (_heat_shot_tick / _ally_heat_tick
--       inside HEAT_SELF_STAMP_TICKS) also applies when the source log saw
--       a shell (via=shell), unless that shell was an enemy tank's.
-- Why: 20261211_084947_1_hvm1211_g06 bot3 t=22487 (brain tick, 7:29):
-- ally bot2's HAUL_SHELL (fired t=22462 from (135,133)) hit our pill #14
-- (131,131). Hostile pill #4's strays were near; one missed its back-ray
-- and read as "tank", so PILL_HIT_SRC said src=tank via=shell, the ally
-- exemption was skipped, and DEFEND_ALARM_ON fired at t=22591 (FULL).
-- Off (MAST, KEEL) = the old rule. No new numbers.
M.DEFEND_ALARM_ALLY_SHELL_EXEMPT = true  -- 2026-12-11
-- CAPTURE_FREE_PILL_WSIM (2026-12-11, bug fix, HELM; Andrew): a dead pill
-- whose capture trip the world sim says we survive is priced as free.
-- "Free" needs three things, all from the capture route probe (goals.lua
-- capture_route_probe), which runs the wsim for the pool-4 leader only:
--   (1) the sim reaches the pill square, and the damage taken on the way
--       IN is no larger than our armour now (the engine kills a tank only
--       when damage > armour, tank.c; arriving at 0 armour is OK). The
--       exit leg is not checked: the bot can panic-build after the grab.
--   (2) no enemy tank's path to the pill is <= ours +
--       CAPTURE_FREE_PILL_RIVAL_MARGIN tiles.
--   (3) the pill is dead and not carried.
-- When free, the capture cost is min(cost, CAPTURE_FREE_PILL_COST_CAP),
-- also after the ground influence multiplier. A pill that turns free
-- asks for a replan at once (not at the next GOAL_REPLAN_INTERVAL).
-- Why: 20261211_084947_1_hvm1211_g06 bot2 t=4613 (brain tick, 1:32): our
-- dead pill #0 (124,113) was 12 path tiles away; the probe said "wsim
-- dmg=0 killed=false", but capture cost 11.5 lost to an on-base refuel
-- (11.0). The bot left at t=4979 and took the pill at about t=5316,
-- in a fight with enemy p1 on the pill square (armour 40 to 5).
-- Off (MAST, KEEL) = the wsim verdict picks the route only, not the price.
M.CAPTURE_FREE_PILL_WSIM = true  -- 2026-12-11
M.CAPTURE_FREE_PILL_RIVAL_MARGIN = 3  -- tiles; Andrew 2026-12-11
M.CAPTURE_FREE_PILL_COST_CAP = 8      -- Andrew 2026-12-11; beats kill_lgm on purpose
-- Radial falloff at the edge of PILL_RANGE_MAP. 0.5 = 50% drop, so the
-- rim reads as 50% of point-blank danger. The whole disk is in the
-- pill's actual fire range; the earlier 1-d/(R+1) curve dropped to
-- ~9% at the rim (boundary tiles read as nearly safe), the prior 0.25
-- value of this constant left it too aggressive at 75%.
M.PILL_DANGER_EDGE_FALLOFF = 0.5
M.PILL_RANGE_MAP    = 9    -- danger stamp radius (1 beyond actual fire range of 8)
M.PILL_FIRE_RANGE   = 8    -- actual pillbox firing range: PILLBOX_RANGE(2048) / 256 = 8 tiles
-- Front classification is ASYMMETRIC by purpose:
--   IDENTIFYING existing pills (role_of / counts / reposition eligibility)
--     uses FRONT_NEAR_RADIUS ??? a pill hugging the line still does front duty.
--   PLACING (what category a candidate TILE would fill: the strategic scan,
--     its heatmap, trail-drop, building-intent viz) uses the strict
--     FRONT_NEAR_RADIUS_PLACE=0 ??? a new pill only counts as filling the
--     front role if it stands ON a front-band tile (the yellow-circle "3"
--     overlay). The 2-tile halo let a repositioned pill's OLD spot pass as
--     a "front" cell and dodge the back-surplus skip ??? rebuild-in-place.
M.FRONT_NEAR_RADIUS       = 3  -- identify: existing pill counts front within this of the band
M.FRONT_NEAR_RADIUS_PLACE = 0  -- place: candidate tile must be ON the band to fill "front"
-- PLACE_FRONT_NEAR_CHEB (Andrew, 2026-12-13; hvm7 g16 bot1 t=11147): a
-- candidate tile for a placement counts as "front" when a front-band tile is
-- within PLACE_FRONT_NEAR_CHEB_R of it, a diagonal counting as 1 (Chebyshev:
-- the 3x3 round the tile). FRONT_NEAR_RADIUS_PLACE is not used then.
-- Example: (126,135) with the band on its west neighbour (125,135) is front.
-- The test is pill_portfolio.near_front_place, on on_front_line (the C copy
-- with PP_FRONT_C), so Lua and C give the same answer. FRONT_NEAR_RADIUS
-- (existing pills) is not changed. KEEL / MAST: false.
M.PLACE_FRONT_NEAR_CHEB   = true  -- Andrew, 2026-12-13
M.PLACE_FRONT_NEAR_CHEB_R = 1     -- Andrew, 2026-12-13: tiles, Chebyshev
M.MIN_TREEHIDE_DIST_MAP = 3  -- MIN_TREEHIDE_DIST (768) in map tiles
M.CROSSFIRE_MULTIPLIER_ENABLED = false  -- multiply danger by number of pills covering each tile

-- Influence grid tuning (territorial control layer)
M.BASE_INFLUENCE_RADIUS   = 12
M.BASE_INFLUENCE_STRENGTH = 100
M.PILL_INFLUENCE_RADIUS   = 8
M.PILL_INFLUENCE_STRENGTH = 60
-- 2026-12-07 (Andrew, shakedown Oil 20261207_020756_2 bot0 tick 53301): the
-- enemy stole back base 13, which no enemy pill guards and which is easily
-- taken back, yet its stamp (r12, 100) bent the front line deep into our
-- side and pulled a pill placement there. "pills only, with bases used while
-- the total live pills (both sides) is less than or under N", N = 4.
-- Bases stamp influence only while the live pills on the map (friendly +
-- hostile, not carried, not dead; neutral pills do not count) number this
-- many or fewer. Above it, only pills stamp. The early game, with few pills,
-- still gets a front line from the bases. One grid, so every influence
-- reader changes with it (pill roles, placement, goal pricing x2/x0.5, take
-- spots, standoff, haul, demine, double take). A value at or above the
-- map's pill count (16 on most maps, 999 always) = bases always stamp,
-- the old rule. Log effect: INF_CHANGE adds bases=on|off and live=N.
-- PRESETS.mast and PRESETS.keel = 999.
M.INF_BASES_MAX_LIVE_PILLS = 4
-- Influence tail: grow each side's stamped cores outward over passable ground
-- so unclaimed gaps between our pills/bases read as ours (and theirs as
-- theirs), and the front line forms where the two tails meet instead of at
-- the disc edges. Merged into the same signed grid, so every consumer and the
-- '1'/'3' overlays see it without change. See brain_pathfinder.c.
M.EXPAND_ENABLED       = true
M.EXPAND_SEED_MIN      = 20   -- |stamped| at/above this is a core the tail grows from
M.EXPAND_RADIUS        = 10   -- steps the tail reaches (one pill range plus a bit)
M.EXPAND_START         = 15   -- value at the core edge, 0 at RADIUS. Below every
                              -- hard threshold (+-50 goal mults, -20 deep-enemy take)
M.EXPAND_NEUTRAL_STEP  = 3    -- step cost inside a live NEUTRAL pill's range:
                              -- the tail penetrates ~1/3 as far and fades 3x faster
M.EXPAND_WATER_STEP    = 2    -- shallow water / boat tile. Deep sea, buildings,
                              -- walls and pillboxes block the tail outright
M.EXPAND_DEEP_MARGIN   = 4    -- tiles within this many tiles (king-move / Chebyshev)
                              -- of deep sea or of the map edge (off-map counts as
                              -- deep sea) are never claimed by the tail: no tail
                              -- value, and no growth passes through them, so the
                              -- front line stops short of the shore instead of
                              -- being drawn out over the water. Stamped cores are
                              -- unaffected (they still seed). 0 = old behaviour
M.INFLUENCE_ENEMY_TAIL = false -- does the ENEMY's influence grow too?
                              -- true = the old behaviour: both sides grow, and the
                              -- two tails cancel inside one signed grid, so the
                              -- front line settles midway and the blank ground
                              -- between the sides is split evenly.
                              -- false (default) = only OUR cores grow. Enemy bases
                              -- and pills keep their raw stamped discs (the stamp
                              -- radii above are untouched) but spread no further,
                              -- so nothing cancels our tail and unclaimed ground
                              -- reads as ours right up to the edge of their disc.
                              -- The merge still keeps the larger magnitude, so an
                              -- enemy footprint is never overwritten -- only its
                              -- faint outer ring (|stamp| < EXPAND_START) can flip.
                              -- Pushes the front line outward: more ground counts
                              -- as claimed, so placement, the back/front/aggro
                              -- portfolio and the beyond-front penalty all
                              -- encourage the bots to take and hold more land.
M.EXPAND_REFRESH_TICKS = 250  -- backstop rebuild; normally only on a stamp-set change
M.EXPAND_DEBUG_MAP     = false -- debug only: TAIL_MAP print2 (ASCII 64x64 around the
                              -- tank on every rebuild). Off for normal play
-- classify(): an unclaimed (0) tile away from any front line. true = "front"
-- (today's behaviour: fillable, placement can land there); false = "beyond"
-- (not a fillable role; the placement scan pays the beyond-front penalty).
M.FRONT_ZERO_IS_FRONT  = true
-- Front needs a target (2026-11-04). A placement spot counts as "front" only
-- when a known enemy base, enemy pill or neutral pill (this bot's own world
-- model; pills in a tank do not count) is within PLACE_FRONT_TARGET_RANGE
-- tiles (Euclidean, tile centre to tile centre, inclusive). A front spot with
-- no target in range gets the next class classify() gives: aggro, back, or
-- "beyond" for influence 0 (pill_portfolio.lua place_classify). Placement
-- scan and heatmap only; existing pills keep classify(). false = every front
-- spot keeps front credit, as before. PRESETS.keel = false.
M.PLACE_FRONT_NEED_TARGET  = true
M.PLACE_FRONT_TARGET_RANGE = M.PILL_FIRE_RANGE   -- 8 tiles: pill fire range

-- Pill anger decay: engine takes ~3000 ticks (speed 6->100, +1 every 32 ticks)
M.PILL_ANGER_DECAY = 3000
-- Per-hit anger increment. 1/3 means three hits saturate to fully angry.
M.PILL_ANGER_BUMP  = 0.3333

-- How many thinks running a pill square that an ally reported may sit in the
-- tank's view, with the engine listing no pill on it, before the record is
-- dropped (world.lua, forget_pills_missing_from_view). The server sends a bot
-- the pills in its view every FULL_SYNC_INTERVAL (250) engine ticks, which is
-- 125 thinks; this is that plus a margin.
M.PILL_ALLY_VIEW_GRACE = 150

-- Wall shielding: how much protection walls give against pill fire
-- WALL_HP_FULL / WALL_HP_HALF follow the live building_life rule
-- (info.rules, 1..255, classic 4): live_physics.lua group WALL rewrites them
-- when the rules arrive. src/bolo/building.c buildingAddItem: a full wall
-- falls on hit building_life + 1; a half wall has 1..building_life hits
-- left, and the brain cannot see the exact count, so it counts the middle,
-- rounded down: floor((building_life + 1) / 2). The values below are the
-- classic (building_life 4) numbers.
M.WALL_HP_FULL     = 5    -- shots to destroy a full wall (T_BUILDING): building_life + 1
M.WALL_HP_HALF     = 2    -- shots to destroy a half wall (T_HALFBUILD): floor((building_life + 1) / 2)
-- Shield cover in the shield scorers (attack_shield.lua, pill_cover.lua) is
-- counted in units of this many shots per wall. It stays 5 so the Lua
-- scorers match the C scorer (gh_shield_stamp.c WALL_SHOTS 5.0), which
-- does not read building_life.
M.SHIELD_WALL_COVER_SHOTS = 5
M.WALL_SHIELD_TIME = 200  -- ticks of wall cover = full shielding (~4 seconds)

-- River cost tuning ??? high base cost to discourage routing through water.
-- Tank moves very slowly in river, loses ammo, and can get stuck.
-- Only the water-escape builder (under self) makes river viable.
M.RIVER_BASE_COST       = 4    -- single river tile: momentum carries you through (slightly worse than forest)
M.RIVER_CONSECUTIVE_ADD = 12   -- extra cost per tile when parent is also river (speed drains to 3)
M.RIVER_AMMO_FACTOR     = 0.1  -- slight extra cost when carrying ammo (lose some crossing river)

-- LGM brain states (from lgm.h)
M.LGM_INTANK = 0
M.LGM_DEAD   = 1   -- dead / parachuted back in
M.LGM_MOVING = 2   -- out on a mission
M.LGM_BUILD_TIME = 20 -- ticks the LGM spends building at destination

-- Tank capacity constants (from gametype.h)
M.TANK_FULL_ARMOUR = 40
M.TANK_FULL_SHELLS = 40

-- Live game rules (live_physics.lua). Many constants here encode a classic
-- physics number: full armour 40, 5 armour per hit, reload 13, pill armour
-- 15, road speed 16. With LIVE_PHYSICS on, each think rescales them from
-- info.rules and the tank's own modifiers (info.mods). Under classic rules
-- every value stays exactly as written here. PRESETS.keel = false.
-- 2026-09-24.
M.LIVE_PHYSICS        = true
M.LIVE_PHYSICS_ARMOUR = true  -- armour lines: danger in hits taken, readiness as a fraction of full
M.LIVE_PHYSICS_SHELLS = true  -- shell lines: fraction of full shells, or tank / pill kills
M.LIVE_PHYSICS_RELOAD = true  -- TTK_TICKS_PER_HIT, FIRE_HOLD_TICKS follow our reload ticks
M.LIVE_PHYSICS_PILL   = true  -- pill armour, repair, range, anger; the world sim's pill rules
M.LIVE_PHYSICS_BASE   = true  -- base armour, capture line, steal line, regen staleness
M.LIVE_PHYSICS_LGM    = true  -- builder costs, build time, man speed, helicopter return
M.LIVE_PHYSICS_SPEED  = true  -- terrain speed caps / route costs (Lua and the C pathfinder + world sim)
M.LIVE_PHYSICS_TURN   = true  -- turn-time sizing (swerve turn, blitz ready timeout) and turn-radius speed caps
M.LIVE_PHYSICS_ACCEL  = true  -- brake / look-ahead distances and brake profiles follow our accel + brake rates
M.LIVE_PHYSICS_SHELL  = true  -- shell speed, gunsight max
M.LIVE_PHYSICS_WALL   = true  -- wall shots (WALL_HP_FULL / HALF, the getaway wall life, the C pathfinder's wall shells and cost) follow building_life
M.LIVE_PHYSICS_BLAST  = true  -- the builder blast model follows the lgm_blast_shape and pill_range rules (LGM_BLAST_SHAPE, LGM_BLAST_PILL_RANGE_WU)
-- Top-speed caps in info.speed units (engine speed x4): 64 = road top speed,
-- 48 = the navigation cruise cap. Live rules scale them with the road speed
-- rule and our speed modifier.
M.NAV_TOP_SPEED    = 64
M.NAV_CRUISE_SPEED = 48
-- Turn-radius speed caps (info.speed units). A tank's turn radius is speed /
-- turn rate, so the speed a turn can be taken at follows the turn rate, not
-- the top speed. Live rules scale these with the road turn rule and our turn
-- modifier; the nav code takes the lower of the cap above and this one.
M.NAV_TURN_TOP_SPEED    = 64
M.NAV_TURN_CRUISE_SPEED = 48
M.ORBIT_FAST_SPEED      = 16   -- orbit detector: faster than this near the goal can orbit
M.ORBIT_BRAKE_SPEED     = 8    -- orbit brake: slow to this to shrink the turn radius
M.KILL_LGM_TURN_DELTA   = 6    -- kill_lgm aim search: brads per think when a turn key is held
-- 2026-09-30 follow-ups (all need LIVE_PHYSICS and LIVE_PHYSICS_TURN):
-- STEER_TURN_SPEEDUP: the cornering caps above only ever came DOWN when the
-- turn rate was slower than the top speed. With this on, a turn rate that is
-- faster than the top speed (turn ratio / speed ratio > 1, e.g. turn 150)
-- raises the cornering cap by that same ratio, at most x
-- STEER_TURN_SPEEDUP_MAX, and never above our live top speed
-- (NAV_TOP_SPEED). Under classic rules the ratio is exactly 1: no change.
-- PRESETS.keel = false.
M.STEER_TURN_SPEEDUP     = true
M.STEER_TURN_SPEEDUP_MAX = 1.25   -- approved by Andrew (Sep 30): cornering cap may rise at most 25%
-- STEER_TERRAIN_TURN: the turn-radius caps, orbit speeds, swerve turn times
-- and kill_lgm turn step follow the live/classic turn rate of the terrain
-- the tank is on now (river/deep sea in a boat = the boat rule), not the
-- road rule. Each terrain is compared with its OWN classic rate, so classic
-- forest/swamp (0.5/0.25) change nothing. Only read when a turn rule differs
-- from classic. PRESETS.keel = false.
M.STEER_TERRAIN_TURN     = true
-- ENEMY_SPEED_OWN_MODS: the brain cannot see another tank's modifiers (it
-- sees only each tank's current speed), so the one enemy prediction built on
-- a fixed speed table -- the tank_combat aim lead's per-terrain caps
-- (C.MAP_SPEED, rules only) -- ignored them. With this on those caps also
-- take OUR speed modifier (Rule Roulette gives every tank the same one).
-- Needs LIVE_PHYSICS_SPEED. Speed 100 = no change. PRESETS.keel = false.
M.ENEMY_SPEED_OWN_MODS   = true
-- 2026-09-30 second follow-ups: predictions that still used classic numbers.
-- Each is an exact no-op when its rules are classic. PRESETS.keel = false.
-- LIVE_PHYSICS_LGM_WALK (needs LIVE_PHYSICS_LGM): the man's walk follows the
-- live man_speed_* rules in the C LGM walk sim (builder trips, rescue and
-- return ETAs, the builder shell gate), on his blessed tile
-- (MAN_SPEED_BLESSED = man_speed_refuel_base), and in the grass
-- ticks-per-tile estimates (REPAIR_DEAD_GRASS_TICKS_PER_TILE,
-- BUILDER_POOL_GRASS_TICKS_PER_TILE, WSIM_DWELL_TICKS_PER_TILE).
M.LIVE_PHYSICS_LGM_WALK      = true
-- LIVE_PHYSICS_WSIM_BUILD (needs LIVE_PHYSICS_LGM): the world sim's pill
-- placement dwell builds for lgm_build_ticks (WSIM_DWELL_BUILD_TICKS).
M.LIVE_PHYSICS_WSIM_BUILD    = true
-- LIVE_PHYSICS_SHELL_LIFE (needs LIVE_PHYSICS_SHELL): shell-path steps
-- (SHELL_MAX_STEPS) and the builder shell gate horizon
-- (LGM_SHELL_PREDICT_TICKS) scale with live / classic shell_life.
M.LIVE_PHYSICS_SHELL_LIFE    = true
-- LIVE_PHYSICS_PILL_RANGE_WU (needs LIVE_PHYSICS_PILL): PILLBOX_RANGE_WU (sea
-- cover, shell-source and cluster-guard range tests) = the live pill_range.
M.LIVE_PHYSICS_PILL_RANGE_WU = true
-- Braking distances. A stop from speed v takes v / (brake rate) ticks and
-- v^2 / (2 x brake rate) world units. The terms below multiply info.speed, so
-- live rules scale them by classic brake / live brake (brake rate x accel
-- modifier). The brake-profile gains (desired speed per wu of distance) scale
-- the other way.
M.NAV_BRAKE_MULT           = 12    -- approach brake zone starts at info.speed x this (wu)
M.NAV_BRAKE_MULT_PRECISE   = 24    -- the same for attack_pill / pill_place / the approach gate
M.NAV_BRAKE_FACTOR         = 0.08  -- approach brake: desired speed = distance x this
M.NAV_BRAKE_FACTOR_PRECISE = 0.04  -- the same for attack_pill / pill_place
M.AP_BRAKE_ZONE_FACTOR     = 0.03  -- approach-point brake zone (unused while FAST_APPROACH)
M.CLIFF_NAV_LOOK_TICKS     = 10    -- nav deep-sea emergency stop: look info.speed x this wu ahead
M.CLIFF_NAV_LOOK_MAX_STEPS = 6     -- ... in whole tiles, at most this many (scales with the longest stop)
M.INRANGE_COAST_PER_SPEED  = 2     -- in-range stop: coast distance = info.speed x this + 4 wu
M.KILL_LGM_SPEED_DELTA     = 2     -- kill_lgm aim search: info.speed change per think on throttle

-- Goal selection thresholds
M.ARMOUR_CRITICAL  = 5    -- flee immediately
M.ARMOUR_LOW       = 15   -- seek resupply
M.ARMOUR_MODERATE  = 25   -- conditionally force PPT when standoff is hot
M.SHELLS_LOW       = 19   -- seek resupply (~15 to kill a pill/base). 2026-09-06: 20 -> 19
                          -- (Andrew): a tank at exactly 20 shells is "plenty good to stay out
                          -- fighting", so 20 is no longer low -- no refuel candidate, no deficit
                          -- bonus, no urgency discount. KEEL value 20 lives in PRESETS.keel.
-- 2026-10-11 (Andrew; Virus horde): a cap on SHELLS_LOW where it gates or
-- prices an ATTACK (U.attack_shells_low): the pool-7 attack_base shells gate,
-- the pool-6 ammo penalty, and their eval_attack_* twins. Those read
-- min(SHELLS_LOW, this) when this is > 0. The refuel watermarks keep
-- SHELLS_LOW. 0 = off (today). The horde side sets 10: a horde tank never
-- refuels and lives on Virus's trickle of shells, so the 19 line (22 on
-- Medium) kept it off bases most of the time. SHELLS_LOW itself is left
-- alone: the difficulty bundles set it.
M.SIDE_SHELLS_LOW_CAP = 0

-- Ammo-deprivation: if a tank sits below AMMO_DEPRIVED_SHELLS for this long
-- during normal (non-opening) play it's flagged state.ammo_deprived ??? a lost
-- cause for resupply, so it goes all-in (joins any blitz, suicide-charges the
-- pill instead of holding at standoff). Cleared the moment shells recover to
-- AMMO_DEPRIVED_SHELLS. 50 ticks/sec, so 6000 = 120 s.
M.AMMO_DEPRIVED_SHELLS = 10             -- "min ammo" line for deprivation: the clock runs only while shells are BELOW this and resets the instant they recover to it. Lowered 20->10 so a tank isn't tracked toward decoy until genuinely low (<10) and sheds decoy status as soon as it's back to 10 (was: clock ran below 20 and only reset once shells climbed all the way back to 20)
M.AMMO_DEPRIVED_TICKS  = 3000           -- 60 s continuously below it (was 120 s ??? bots moped too long before going decoy)
-- A deprived bot is a SUICIDE decoy ??? it doesn't care about shells OR armour, so
-- refuel is heavily deprioritised (x this) instead of special-cased per-resource.
M.AMMO_DEPRIVED_REFUEL_MULT = 3         -- multiply refuel/flee cost while ammo_deprived (so attack_pill/blitz out-bids it)
-- Max time a bot stays deprived before the flag auto-resets: gives it a window to
-- actually refuel again; if still starved it re-earns deprivation ~60 s later.
-- Also reset on death (init.lua).
M.AMMO_DEPRIVED_MAX_TICKS   = 15000     -- ~5 min @ 50Hz

-- TEST AID (set 0 before merging to a release): freeze EVERY bot for this
-- many ticks at game start ??? outputs zeroed, brains still tick ??? so a human
-- can grab most of the map first and then watch ammo-deprivation/decoy
-- behavior kick in. Countdown printed to the console every 10 s by bot 0.
M.BOT_TEST_GLOBAL_HOLD_TICKS = 0        -- off (superseded by TEST_NEVER_REFUEL_CHANCE)

-- TEST AID (set 0 before merging to a release): each bot rolls this chance
-- at first think to become a NEVER-REFUEL bot ??? every refuel candidate is
-- rejected ("test_no_refuel" in the pool grid), so it burns its shells and
-- hits ammo-deprivation naturally, exercising the decoy path on any map.
-- Console prints "[TEST] bot N NEVER-REFUEL" at roll time; the followed
-- bot shows a red "TEST: NEVER-REFUEL" HUD banner (viz id test_no_refuel).
M.TEST_NEVER_REFUEL_CHANCE = 0        -- off (use -bot-init [ammoless] to target a specific bot)

-- PPT-force thresholds. PPT (Protected Pill Take) is normally only
-- chosen for high-HP pills (>= PPT_HEALTH_THRESHOLD). These knobs let
-- low-armour situations force PPT even on a soft pill, because the
-- bot can't afford to take return fire while charging:
--   - armour <= ARMOUR_LOW: always force PPT regardless of standoff
--     danger (we're one or two hits from flee territory).
--   - armour <= ARMOUR_MODERATE AND standoff danger >= ARMOUR_MOD_PPT_DANGER:
--     mid-armour and the chosen standoff is hot ??? too risky to charge
--     unshielded even on a low-HP pill.
M.ARMOUR_MOD_PPT_DANGER = 75
M.ARMOUR_COMBAT    = 30   -- seek resupply if next goal is attack_pill
M.SHELLS_COMBAT    = 30   -- seek resupply if next goal is attack_pill
M.ARMOUR_PER_PILL_HP = 2  -- estimated armour lost per pill HP when attacking
-- Hard "don't take a healthy pill on low armour" gate.  Applied as a
-- REJECT in the attack_pill eval pool and as an immediate abort at
-- the start of approach / build_walls / charge.  Heuristic: a near-
-- full-HP pill (>= UNSAFE_HP) deals more damage than we can absorb
-- with < UNSAFE_ARMOUR_FLOOR plating, so refusing the take is better
-- than dying mid-charge.
M.ATTACK_PILL_UNSAFE_HP_THRESHOLD  = 13
M.ATTACK_PILL_UNSAFE_ARMOUR_FLOOR  = 20
M.ATTACK_PILL_RISKY_ARMOUR         = 30   -- not "unsafe" (that's the 20 floor) but RISKY: below this, a SOLO (non-2+-tank-blitz) attack_pill gets +ATTACK_PILL_RISKY_PENALTY so the bot leans toward safer goals unless an ally shares the fire
M.ATTACK_PILL_RISKY_PENALTY        = 100  -- flat cost added per the above
-- "danger_nearby" penalty: when we abort/swerve out of a pill take
-- because an enemy LGM is within PILL_DANGER_NEARBY_RADIUS of the
-- target, stamp the pill_id for PILL_DANGER_NEARBY_TICKS so its
-- attack_pill (pool 6) cost is multiplied by PILL_DANGER_NEARBY_MULT
-- and we don't bounce right back onto it.  50 ticks/s, so 1500 ??? 30s.
M.PILL_DANGER_NEARBY_RADIUS = 3       -- 7x7 grid (radius 3) centered on pill
M.PILL_DANGER_NEARBY_TICKS  = 1500    -- ~30 s of cooldown
M.PILL_DANGER_NEARBY_MULT   = 1.5     -- 1.5x cost while stamp is active
-- Ally-avoid overlay cost ??? stamped on the 5x5 around an allied tank
-- doing a pill take (and the firing lane to the pill).  Set to roughly
-- half of STUCK_PENALTY (1500) so A* visibly routes around it without
-- treating it as a hard wall ??? and well above the tiny noise the prior
-- value (10) added.
M.ALLY_AVOID_COST           = 800
-- Blitz participant's EXACT tile: a converging blitzer marks the single tile a
-- fellow blitz tank currently occupies as effectively impassable so others route
-- around it (not the soft 800 used for the solo 5x5). Massive but sub-32767 so a
-- single occupied tile reroutes without hard-walling a tight cluster's approach.
M.ALLY_BLITZ_TILE_COST      = 12000
-- Penalty added to an ally tank's tile when the Dijkstra route tracer dodges it
-- at trace time (cpf.path_to obstacles). Large so an occupied tile is a last
-- resort, but finite so a fully-boxed tank still finds a step.
M.NAV_AVOID_PENALTY         = 1000000
-- Ally-pill-take priority window: when an ally is broadcasting
-- attack_pill on a target, REJECT our capture_pill candidate for the
-- same pill for this many ticks (~2 s @ 50Hz). Gives them first dibs
-- at the dead pill they killed instead of us swooping in.  Refreshes
-- every tick the ally is still on attack_pill, so it decays naturally
-- once they switch to capture_pill themselves.
M.ALLY_PILL_TAKE_PRIORITY_TICKS = 100
-- Known-world (/info kw) resync: min ticks between honoring ally /info kwq
-- queries, so a cluster of (re)spawns can't make us re-dump our whole known
-- world every tick. The dump itself drains a few objects per idle message slot.
M.KW_RESYNC_COOLDOWN = 150
M.REFUEL_MIN_STOCK = 5    -- skip bases with less than this in observed stock (not worth the trip).
                          -- Shells are raw; armour is counted in steps of five raw armour, the
                          -- info.base.armour number (util.lua base_armour_steps), so 5 = 25 raw.
-- Dynamic refuel targets (state.shell_target / state.armour_target).
-- Must stay above SHELLS_LOW (20) or offense pools (eval_attack_pill /
-- attack_tank) refuse to fire and the bot leaves base unable to fight.
M.REFUEL_BASELINE_SHELLS         = 25   -- minimum shell target, above offense gates
M.REFUEL_PER_ENEMY_TANK          = 6    -- shells budgeted per nearby hostile tank
M.REFUEL_ENEMY_TANK_RANGE        = 40   -- tiles: hostile tank counts toward combat target
M.REFUEL_MAX_ENEMY_TANKS_COUNTED = 2    -- cap on tanks counted in combat target
M.REFUEL_DEPLETION_PENALTY = 80   -- max penalty for a base that can't get us above LOW thresholds
M.REFUEL_OBS_STALE = 500  -- ignore observed stock older than this many ticks (base regenerates)
-- REFUEL_BASE_USABLE_STOCK (bug fix 2026-12-05, debug session
-- 20261205_115959_4_shakedown_bcb player 1 brain tick 77439): count a base's
-- stock as what the engine will hand out, not what it holds.  bases.c
-- basesRefueling gives armour only while base armour - base_armour_give (5)
-- >= base_min_armour (10), so 10-14 armour gives none and 20 gives 10.
-- HELM sat on its own base #15 holding 12-13 armour, gained nothing, and
-- died at 0 armour (28 deaths over two Bob's Country Bunker games).  Used
-- by the refuel score (supply_ratio), the refuel base rules (util.lua),
-- a new reject when armour is the need and the base gives none, and the
-- on-base leave checks.  false = raw stock (old rule); false in
-- PRESETS.mast and PRESETS.keel.
M.REFUEL_BASE_USABLE_STOCK = true
-- Low-stock markup (author, 2026-09-03): a base that gets PAST the low_stock
-- reject (it can supply at least one thing we need) but whose observed stock
-- of a resource we DO need is below REFUEL_MIN_STOCK is 10% dearer for each
-- such resource. Multiplicative on the base's whole cost, so it scales with the
-- trip; both short at once compounds to x1.21. Fresh observations only (within
-- REFUEL_OBS_STALE) -- an unseen or stale base pays nothing here, the staleness
-- terms own that. Compared the way the reject compares (see
-- refuel_low_stock_mult in goals.lua for the obs_armour units note).
M.REFUEL_LOW_ARMOUR_MULT = 1.10  -- need armour and obs_armour / 5 < REFUEL_MIN_STOCK
M.REFUEL_LOW_SHELLS_MULT = 1.10  -- need shells and obs_shells < REFUEL_MIN_STOCK
M.REFUEL_DEPLETED_COOLDOWN = 500  -- when a COMMITTED refuel goal is abandoned because its base went depleted, block that base tile for this many ticks (~10s at 50Hz) so finalize can't re-pick it the moment the depleted observation ages out (prevents the drive-there / observe-depleted / leave flip-flop). Re-arms on each abandon.
-- When true, suppress goal-replan while traveling to or topping up at a
-- refuel base. Prevents thrash where the goal scorer flips back to
-- attack/capture mid-refuel. Disable to test how the bot behaves with
-- normal replanning during refuel.
M.REFUEL_LOCK_IN = false
-- Wait-for-ally on refuel base. If we close to within REFUEL_ALLY_WAIT_DIST
-- (chebyshev tiles) of our target base and an ally tank is currently
-- standing on the base tile, enter the `wait_for_ally` substate and brake
-- until they leave or REFUEL_ALLY_WAIT_TICKS elapses (then we blocklist
-- the base and replan).  Keeps two bots from piling onto one base.
M.REFUEL_ALLY_WAIT_DIST  = 2     -- tiles
M.REFUEL_ALLY_WAIT_TICKS = 500   -- ~10 s @ 50 Hz
M.PILLS_MAX_HEALTH = 15   -- fully repaired pill
M.BASE_MIN_ARMOUR_CAPTURE = 0  -- engine reports 1 for all hostile bases (fog of war); 0 means truly dead/capturable

-- Turn penalty: cost per 45?? of direction change at each A* node.
-- Accounts for real game-time lost to deceleration, turning, re-acceleration.
-- 90?? turn = 2 steps ?? 2 = 4 cost.  Example: 7 turns ?? 4 = 28 extra cost
-- makes a winding maze path less attractive than a straight wall-shoot path.
M.TURN_COST_PER_45  = 2

-- Wall-shooting pathfinding
-- A* cost to path through a wall at the classic WALL_HP_FULL 5 shots (with
-- the rubble traverse). The C pathfinder gets it scaled by WALL_HP_FULL / 5
-- (live_physics.wall_shoot_cost, sent from steering.lua M.steer).
M.WALL_SHOOT_COST   = 30
M.SHELL_RESERVE     = 0    -- let tank use all shells to break walls
-- 2026-12-05: forest lane-clear shot (steering.lua, CAPTURE_FOREST_SHOT).
-- true: fire only when the shell stops on forest first, from the pose now
-- and each pose before the shoot key lands (fast_setup.LAG_TICKS engine
-- ticks, with the turn key). A boat, wall, half wall, live pill or base
-- that can be hit holds the shot (CAPTURE_FOREST_SHOT_HELD). The bug:
-- shakedown_bcb bot0 tick 1661 shot its own boat to river. false: fire
-- straight ahead with only the friendly-man check (2.2.1).
M.FOREST_SHOT_FIRST_HIT = true

-- Road-building pathfinding
-- Terrain types worth building roads on (maps terrain type ??? tree cost)
M.ROAD_BUILD_TERRAIN = {
  [M.T_RUBBLE]  = 2,   -- LGM_COST_ROAD
  [M.T_SWAMP]   = 2,   -- LGM_COST_ROAD
  [M.T_CRATER]  = 2,   -- LGM_COST_ROAD
  [M.T_RIVER]   = 2,   -- LGM can build 1 tile into river from land edge
}
M.ROAD_BUILD_COST    = 2    -- A* cost for a tile we plan to pave (= road cost, since it will become road)
M.TREE_RESERVE       = 4    -- BASE road-build reserve. Non-emergency roads use builder.road_tree_reserve(): this base + PILL_PLACE_TREE_COST per carried pill (uncapped GUARANTEE ??? always keep enough wood to deploy every carried pill) + ceil(worst nearby friendly pill deficit / PILL_REPAIR_AMOUNT) repair trees (???4). Roads only get built from genuine surplus. (The drowning-emergency road bypasses all reserves.)
M.ROAD_RESERVE_REPAIR_RADIUS = 20  -- friendly damaged pill within this many tiles adds its repair cost to the road reserve
M.ROAD_RIVER_COST    = 2    -- tree cost to build road on river

-- LGM man speeds by terrain type (from bolo_map.h)
-- Used to cap tank speed while LGM is out building
M.MAN_SPEED = {
  [M.T_DEEPSEA]   = 0,
  [M.T_BUILDING]  = 0,
  [M.T_RIVER]     = 0,
  [M.T_SWAMP]     = 4,
  [M.T_CRATER]    = 4,
  [M.T_RUBBLE]    = 4,
  [M.T_FOREST]    = 8,
  [M.T_ROAD]      = 16,
  [M.T_GRASS]     = 16,
  [M.T_BOAT]      = 16,
  [M.T_REFBASE]   = 16,
  [M.T_HALFBUILD] = 0,
  [M.T_PILLBOX]   = 0,
}
M.MAN_SPEED_BLESSED = 16  -- LGM speed on blessed square

-- Refuel base selection: weight for pill danger at the base itself.
-- Higher = more willing to travel further to a safe base.
-- Two calm neutral pills at 3 tiles produce danger ??? 20.
--   REFUEL: 20 ?? 20 = 400  ??? prefer safe base up to 400 path-cost units further
--   FLEE:   20 ?? 80 = 1600 ??? at critical armour, cross most maps to reach safety
M.REFUEL_DANGER_WEIGHT  = 20
-- Half a tile diagonal (sqrt(2)/2 = 0.7071), in TILES: the farthest a tank
-- parked on a base tile can sit from that tile's centre.  Used ONLY by the
-- refuel-pad reach test (goals.lua refuel_pad_pill_reach), which decides
-- whether a pill can shoot a tank while it DOCKS -- never by the driving
-- stamp.  The engine (pillbox.c -> util.c utilIsItemInRange) fires when the
-- euclidean distance from the PILL's tile centre to the TANK's world position
-- is <= PILLBOX_RANGE (2048 wu = PILL_FIRE_RANGE 8 tiles), so a pill can touch
-- a docked tank only when dist(pill tile, base tile) <= PILL_FIRE_RANGE + this
-- (= 8.7071 tiles).  Incident 20260903_193428 bot2 t=1563: refuel candidate
-- base#0 was priced raw 9 + base 45 + danger 427 (x danger{1.33}) = 640.9 with
-- the tank on 10 armour two tiles away, and lost to a base twelve tiles off at
-- 301.  The 427 was the RIM of the PILL_RANGE_MAP(9) danger stamp -- an angry
-- pill at exactly 9.0 tiles, which cannot hit that base tile from anywhere on
-- it.  The stamp keeps its 1-tile pad (it steers the DRIVE); the refuel pad
-- read now drops the pill layer when no pill reaches the pad.
M.REFUEL_PAD_TANK_OFFSET = 0.7071
-- REFUEL_PADHIT_REJECT (bug fix 2026-12-05, 20261205_025622 bot0 t=1800-2040):
-- refuel picked base #7 (125,137) while live pill #14 at (125,138) reached the
-- pad; danger added only ~125 to its cost, so the tank sat at armour 0-5 for
-- 240 ticks (base +5, pill -5). With the knob on, a base with a live, deployed
-- hostile or neutral pill DIRECTLY BESIDE it (one of the 4 cardinal
-- neighbours N/S/E/W, |dx| + |dy| == 1; cardinal only; diagonal pills never
-- reject, a blocker pill can still be built there; goals.lua
-- M.refuel_pad_pill_adjacent) is rejected as a REFUEL
-- base, in both refuel scoring paths. Andrew 2026-12-05 correction: the first
-- version rejected any base a pill could reach (fire range + 0.71). On Bob's
-- Country Bunker every own base has a neutral pill in that range, so HELM
-- never refuelled and sat at 0 shells from tick ~4000 (debug session
-- 20261205_113852_1_shakedown_bcb). Now only an adjacent pill rejects; a pill
-- farther off that still reaches the pad only adds danger cost. When every
-- known base is rejected, there is no refuel pick. Capturing a base
-- (capture_base, attack_base, base_steal) is not changed. false = the old cost-only rule;
-- false in PRESETS.mast and PRESETS.keel.
M.REFUEL_PADHIT_REJECT = true
-- REFUEL_PAD_PARK (Andrew 2026-12-05, Chew Toy 3 bot0 t=5400): bases #11
-- (114,110) and #12 (112,115) were full and next to the tank at 20 armour,
-- but each was 8.5-8.6 tiles from a neutral pill, so the pad-reach test
-- called it hit (padhit x danger 1.33, danger ~420) and the tank drove 28
-- tiles to base #10.  The pill reached only one corner of each tile.  With
-- the knob on, each live hostile/neutral pill is classed per base by its
-- tile-centre distance d (util.lua U.refuel_pad_park): d > 8 + 0.7071 cannot
-- reach, d <= 8 - 0.7071 covers the whole tile, else partial.  A base whose
-- reaching pills are all partial and which has a park point on the tile more
-- than PILL_FIRE_RANGE + REFUEL_PARK_MARGIN from every one of them is priced
-- as a pad no pill reaches (pill layer off, no x danger penalty, no
-- REFUEL_PADHIT_REJECT, no angry-pill-at-base cost), and the tank parks on
-- that point (steering.lua refuel branch).  false = the old whole-tile rule;
-- false in PRESETS.mast and PRESETS.keel.
M.REFUEL_PAD_PARK = true
-- Driving leeway (tiles) past PILL_FIRE_RANGE that a park point must keep
-- from every partial pill, so a tank that stops a little off the point is
-- still out of range.  Used only with REFUEL_PAD_PARK.
M.REFUEL_PARK_MARGIN = 0.15
-- How far (tiles) the park grid stays in from the base tile's edges, so a
-- tank that coasts a little past the point is still on the base tile.  Used
-- only with REFUEL_PAD_PARK.
M.REFUEL_PARK_EDGE_MARGIN = 0.15
-- Danger/threat-term multiplier applied across goal cost formulas
-- when state.cautious_mode is true (see init.lua).  Cautious mode
-- triggers on conditions like "LGM dead AND carrying pills" ??? we
-- can't afford to lose what we're carrying, so the danger terms
-- in cost formulas get pumped to bias hard toward safer routes /
-- targets.
M.CAUTIOUS_MODE_MULT = 5
-- PENALTY applied to refuel_at_base cost when the base's tile danger value is
-- > 0 (an EXPOSED refuel spot). Multiplies the final cost so refueling out in
-- the open is less attractive; a truly safe base (danger 0) keeps its raw cost
-- (no discount). Was a 0.75 safe-DISCOUNT, which made refuel too attractive
-- overall ??? flipped to a 1/0.75 unsafe-penalty (same safe:unsafe ratio, higher
-- absolute cost). ~1.33.
M.REFUEL_DANGER_PENALTY = 1 / 0.75
M.FLEE_DANGER_WEIGHT    = 80
-- Minimum score improvement required to switch from the current refuel/flee
-- base to a different one.  Prevents flip-flopping between two bases that
-- score within noise distance of each other as the tank moves.
-- Set to 30 to MATCH the generic GOAL_SWITCH_PENALTY: the refuel-specific
-- -REFUEL_SWITCH_THRESHOLD cost was removed (it double-damped the same switch,
-- see goals.lua), so this value now only labels the desc as `hyst{-N}`. Keeping
-- it at the real switch penalty (30) makes that label reflect the hysteresis
-- refuel actually pays via goal_selection, instead of overstating it at 100.
M.REFUEL_SWITCH_THRESHOLD = 30
-- REFUEL_BASE_STICK_MARGIN (Andrew, Dec 10 2026): the refuel base choice
-- keeps the current refuel / flee target unless another base is cheaper by
-- MORE than this many cost points. Case: debug session
-- 20261209_235434_1_helm100c_g016 bot1, brain ticks 10247-10797 (3.4-3.6
-- min): the winner flipped between base #6 and base #14 at every replan (cost
-- gaps 2-8). The tank stood on base #6's pad at 10397 and drove off; it
-- refuelled at #14 about 600 ticks (12 s) later. The goal layer's switch
-- penalty could not stop it: each refuel path hands goal selection only ONE
-- refuel row (its cheapest base), so the current base was never a row there.
-- Applied where the base is chosen, in both refuel paths (goals.lua
-- nearest_resupply_base and finalize_pools pool 1). The kept base keeps its
-- real cost (no discount), so refuel prices against other goals as before.
-- Log: REFUEL_STICK keep=#cur cost=.. best=#other cost=.. margin=N.
-- 0 = off (the old pick: cheapest base). PRESETS.mast and PRESETS.keel = 0.
M.REFUEL_BASE_STICK_MARGIN = 15
-- When fleeing at critical armour, reject any base with pill danger above this.
-- A calm pill at 2 tiles produces danger ~12; two pills ~24.  Sitting at such a
-- base with near-zero armour means death before the refuel completes.
M.FLEE_DANGER_REJECT = 10
-- Normal refuel: reject bases with danger above this.  Less strict than flee
-- (we have more armour to burn) but still avoids sitting next to hostile pills.
-- A calm pill at 2 tiles = danger ~12, at 3 tiles = ~10.  Two calm pills at
-- 4 tiles = ~15 combined.  Threshold 25 rejects only heavily exposed bases.
M.REFUEL_DANGER_REJECT  = 25

-- Goal lookahead: when within this distance (world units) of a capture goal,
-- pre-compute the next goal.  If the next goal isn't refueling here, steer
-- through the current target toward the next one instead of braking.
-- 3 tiles ?? 256 WU = 768.
M.LOOKAHEAD_DIST = 768

-- Staleness: penalise goals targeting objects we haven't seen recently.
-- During the opening rush, neutral bases get captured fast.  If we haven't
-- seen a base in STALE_PENALTY_START ticks, add STALE_PENALTY_PER_TICK
-- per tick of staleness to its path cost estimate.  After STALE_SKIP_TICKS
-- without seeing it, skip it entirely (probably already taken).
M.STALE_PENALTY_START    = 100   -- ticks before staleness penalty kicks in (~2 s)
M.STALE_PENALTY_PER_TICK = 0.5   -- cost per tick of staleness beyond the start
M.STALE_SKIP_TICKS       = 500   -- skip object entirely if unseen this long (~10 s)

-- Attack pill tuning
-- Shell travel distance = GUNSIGHT_MAX / 2 = 7 map tiles.  Engage from exactly
-- that range: close enough for shells to hit, far enough that pill shots are
-- harder to land.  Standoff ring is placed at 7 tiles (shell range) not 6.
M.ATTACK_PILL_STANDOFF = 7.4  -- desired engagement distance from pill (max shell range)
-- attack_pill event re-price (goals.note_reprice_events). An enemy tank that
-- dies within (PILLBOX_RANGE_WU / 256) + ATK_REPRICE_TANK_PAD tiles (Euclidean)
-- of a live hostile/neutral pill makes that pill's pool-6 price be made again
-- at once (the intercept term read the tank). The tank's place is its last
-- tile in this player's perc.enemy_tanks, if seen in the last
-- ATK_REPRICE_TANK_SEEN_TICKS ticks.
-- ATK_REPRICE_EVENTS is the master: false = no event re-price (init.lua
-- does not call note_reprice_events), the old behaviour. PRESETS.keel = false.
M.ATK_REPRICE_EVENTS          = true
M.ATK_REPRICE_TANK_PAD        = 2
M.ATK_REPRICE_TANK_SEEN_TICKS = 50
-- repair_pill give-way (init.lua, REPAIR_GIVE_WAY): when the tank cannot get
-- to the pill (its pool-5 row is INF for a reason other than the builder_can
-- split), the goal drops and the pill tile is kept out of pool 5 for this
-- many ticks (4 s), so the next replan does not choose it again at once.
-- REPAIR_GIVE_WAY is the master: false = the committed repair_pill goal never
-- gives way for these reasons, the old behaviour. PRESETS.keel = false.
M.REPAIR_GIVE_WAY             = true
M.REPAIR_GIVE_WAY_BLOCK_TICKS = 200
M.ATTACK_PILL_STANDOFF_CHARGE = 7.0  -- non-PPT charge pulls the engage spot in to here on the first charge tick (PPT keeps its shielded standoff)
M.ATTACK_PILL_RANGE    = 9.5  -- max distance to start shooting
M.ATTACK_PILL_MIN_ARMOUR = 1  -- minimum armour to attempt pill take

-- "Finish what you started" bias. When state.wounded_pill is set AND
-- that pill's current HP is at or below WOUNDED_FINISH_THRESHOLD, the
-- attack-pill cost evaluator scales the cost of OTHER pill takes by
-- up to WOUNDED_FINISH_OTHER_PENALTY. The penalty fades linearly with
-- ticks since wounded_pill was set (matches the 500-tick wounded
-- expiry in init.lua) and scales with how close the wounded pill is
-- to dead (1 HP gets the full penalty, threshold HP gets none). Self-
-- defense (attack_tank, flee) is unaffected ??? only sibling pill
-- takes get penalized so an enemy tank rush still wins priority.
M.WOUNDED_FINISH_THRESHOLD     = 10
M.WOUNDED_FINISH_DECAY_TICKS   = 15000  -- 5 min @ 50Hz
M.WOUNDED_FINISH_OTHER_PENALTY = 3.0  -- max cost multiplier on other pills

-- Cross-goal commit discount. Stacks with the existing 0.3x in-pool
-- pill discount: when the wounded pill is in the active "finish_other"
-- window, ALSO multiply the wounded-pill take's cost by this factor.
-- The 0.3x already nudges it past sibling pills; this further tilts
-- it past unrelated goals (capture_base, refuel, attack_tank when
-- not urgent, etc.). Decays alongside finish_other via the same
-- time_factor ??? fully active at age=0 (??0.5), back to ??1.0 once
-- WOUNDED_FINISH_DECAY_TICKS expires.
M.WOUNDED_COMMIT_DISCOUNT      = 0.5

-- Protected pill take (PPT). When the target pill's health is at least
-- PPT_HEALTH_THRESHOLD, the bot enters PPT mode: shorter standoff
-- (PPT_STANDOFF), and a slower / more precise charge so the carefully
-- chosen wall-shielded angle is preserved instead of overshooting it.
M.PPT_HEALTH_THRESHOLD = 8     -- only PPT if pill HP >= this
M.PPT_ANGER_THRESHOLD  = 0.34  -- ...OR force PPT when pill anger > this (~>1 hit): an angry pill reloads fast, don't charge it bare
-- 2026-10-11 (Andrew; Virus horde): true = never a protected take. The plan
-- turns PPT off the way it does for a pill_suicider (attack.lua, the PPT_SKIP
-- block): no shield scan, no gather_trees, no wall building, straight to the
-- plain standoff/charge take. The horde can build and farm trees, but it
-- respawns with none; this is the only knob that stops its protected take,
-- which would otherwise stall ~250 ticks in gather_trees before it charges.
-- false = today.
M.PPT_NEVER = false
M.SWERVE_SKIP_ARMOUR_PER_HP = 5  -- skip the kill/curve swerve while pill.health*this <= armour (we can tank finishing it, so buck in)
M.TANK_FINISH_MAX_HP    = 3    -- tank the finish only when remaining pill HP <= this
M.TANK_FINISH_MAX_ANGER = 0.25 -- ...AND the pill is currently CALM (anger <= this). An angrier pill reloads fast, so don't soak its last HP ??? swerve instead.
M.PPT_STANDOFF         = 7.0   -- pull in slightly closer than ATTACK_PILL_STANDOFF
M.PPT_CHARGE_MAX_SPEED = 4     -- speed cap during PPT charge (creep, not rush)
-- Cautious "boat in a river" cruise when on/stepping onto an ally's pill-take
-- ring (init.lua). info.speed is raw engine??4 (0..64; 16 max ??? 64). 28 ??? engine
-- 7 (~44% of max): steady per-tile progress, not the spd=4 dead-creep that PPT
-- uses. Decelerate only when ABOVE this; below it, keep steering's drive.
M.TAKE_CRAWL_MAX_SPEED = 28
-- Hard-brake override for the crawl: if we're within APPROACH_HARDBRAKE_DIST wu
-- of our OWN attack_pill stop point (approach point / in-range standoff) and
-- still moving faster than APPROACH_HARDBRAKE_SPEED, force a full brake even on
-- an ally take ring, so the crawl-cruise can't coast us through our own setup.
-- 128 wu = 1/2 tile; speed 8 = engine 2 (2x the speed<=4 in-position gate).
M.APPROACH_HARDBRAKE_DIST  = 128
M.APPROACH_HARDBRAKE_SPEED = 8
M.PPT_CHARGE_BRAKE_DIST = 32   -- start braking inside this many wu of standoff
-- Legacy (non-PPT) charge brakes on REACH, not standoff distance: it rolls in
-- until braking from the predicted stop (cpf.predict_stop) would still land a
-- shot on the pill, fixing a standoff that rounded just outside shell range.
-- This floor only bounds the creep so we never drive onto the pill.
M.CHARGE_MIN_STANDOFF   = 5.0  -- never creep closer than this many tiles from the pill
M.CHARGE_SUICIDE_STANDOFF = 1.5  -- ammo_deprived suicide charge: drive this close to the pill instead (??? adjacent; the pill tile is solid so can't go onto it)
-- Max ticks to wait at the approach point for the LGM to gather enough
-- trees for the shield walls before giving up and degrading to a
-- no-shield (legacy aim/charge) attack. 1500 = 30 s @ 50 Hz.
M.PPT_GATHER_TIMEOUT   = 1500
M.ATTACK_APPROACH_OFFSET = 2.25 -- tiles beyond standoff to start approach from
-- Precise final-approach homing: A* only has to get us within APPROACH_PRECISE_DIST
-- of the exact float approach point (approach_fx/fy); inside that the nav switches
-- to the exact-center creep so we land within APPROACH_PRECISE_TOL wu of it (the
-- in-position transition needs 16 wu ??? the loose 64 wu nav default parked us short
-- of it and stalled). Sized so the tank can brake from speed to the creep cap.
M.APPROACH_PRECISE_DIST = 384  -- wu (~1.5 tiles): engage exact creep within this of approach_fx
M.APPROACH_PRECISE_TOL  = 16   -- wu: homing tolerance (matches attack.lua approach DIST_TOL)
-- predict_stop: speed at/below which the brake sim stops early. MUST be 0 ??? the
-- sim loops `while speed > min_speed`, so any value >0 makes it return the tank's
-- CURRENT position (0 steps) whenever entry speed <= it, badly under-predicting
-- the stop at low speed (e.g. 4 ??? predicted 0 wu vs real ~24 wu) and causing a
-- speed limit-cycle in charge. Left as a tunable but keep at 0 (full sim).
M.PREDICT_STOP_MIN_SPEED = 0
-- predict_stop realism scale: the engine model under-predicts the real coast by
-- ~15% (tanks were stopping ~2 game-units short / overshooting the brake point),
-- so the wrapper stretches the predicted stop point outward from the tank by this
-- factor. Brakes fire slightly earlier and land on the spot. 1.0 = raw model.
M.STOP_PREDICT_SCALE = 1.15
-- Fast approach: when true the attack_pill `approach` substate skips BOTH the
-- standoff-relative proportional brake-zone crawl (stage 1, sdist*0.03) AND the
-- speed-4 precise creep (stage 2). Instead the tank cruises at full speed and
-- brakes purely off cpf.predict_stop, hitting KEY_SLOWER the tick the predicted
-- stop point lands on the approach point (within APPROACH_PRECISE_TOL = 16 wu).
-- Faster, tighter landings; relies on the engine-exact stop predictor being
-- accurate (it projects along the tank facing, valid since A* homes straight at
-- approach_fx on the final leg). Flip false to restore the staged creep.
M.FAST_APPROACH = true
-- Distance (wu, euclidean) from the destination at which the FAST_APPROACH
-- predict_stop fast-path hands off to the precise stage-2 creep. 256 wu = 1
-- tile. Shared by every substate that uses the fast-path (approach,
-- in_range_position) so they all switch to the creep at the same range.
M.FAST_APPROACH_HANDOFF_WU = 256
-- FAST_APPROACH_TURN_FIRST (Andrew, 2026-12-13, HELM): in every FAST_APPROACH
-- branch (the attack_pill `approach` substate's predict_stop throttle and
-- in_range_position's copy), while the heading error to the move target is
-- more than FAST_APPROACH_TURN_FIRST_DEG direction units, do not press
-- KEY_FASTER: brake and turn toward the target, so the tank turns near where
-- it is. Inside the limit the predict_stop throttle runs as before. Without
-- it a tank that faces away from its standoff (after a swerve) holds speed
-- 36-60 while it turns, drives one wide loop and comes in facing the wrong
-- way, then turns on the spot inside pill range (hvm8 g10 bot1 t=2761-2926).
-- Log: FAST_APPROACH_TURN_FIRST on/off lines (debug mode).
-- PRESETS.mast and PRESETS.keel = false.
M.FAST_APPROACH_TURN_FIRST = true         -- Andrew 2026-12-13
M.FAST_APPROACH_TURN_FIRST_DEG = 32       -- Andrew 2026-12-13: direction units (256 = full circle), 45 deg
M.FLEE_PILL_DIST       = 10  -- tiles to flee away from pill when giving up
-- Ticks the bot holds with goal "none" after a pill dies, before the
-- capture_pill drive. 0 (Andrew, Nov 17): go straight for the pill. Our
-- shells cannot hurt our tank and pass over a dead pill, so the old hold
-- only coasted the tank. A case that needs a swerve keeps the swerve; a
-- case that needs a straight drive after it gets its own step.
-- KEEL / MAST: 15.
M.POST_KILL_WAIT_TICKS = 0
-- Armour the tank needs to keep going on a pill take approach while it
-- carries pills (attack.lua approach abort). Andrew, Nov 17: 10 when it
-- carries one pill, 15 when it carries more than one. The old rule used
-- SQUAD_COMMANDER_MIN_ARMOUR (30) for any carried pill, and that left a
-- tank with armour 20 and one pill unable to finish a 1-health pill.
-- KEEL / MAST: 30 and 30 (old rule).
M.CARRY_APPROACH_MIN_ARMOUR_ONE  = 10
M.CARRY_APPROACH_MIN_ARMOUR_MANY = 15
-- The attack_pill goal is refused while the tank is under that floor, so
-- the bot refuels or picks another goal instead of picking the take and
-- dropping it every few ticks. KEEL / MAST: false (old rule).
M.CARRY_APPROACH_GOAL_REJECT = true
-- Turn ticks a swerve starts with on pill take v2's finish path (a 1-health
-- pill, still angry, charged with no cover). Andrew, Nov 17: try 27.
-- The old rule: 35 for a kill swerve, 40 for a defensive one. 0 = old rule.
-- With it on, that swerve also ENDS when the turn ticks run out (to
-- capture_pill when the pill is dead), instead of when the shells stop.
-- KEEL / MAST: 0.
M.PT2_FINISH_SWERVE_TURN_TICKS = 27
-- Capture lock on pill take v2's finish path (pt2_kill_lock.lua). Andrew,
-- Nov 17. When that swerve's turn ticks run out, the pill still lives and
-- our kill shell is still in the air, the tank used to swerve in place until
-- the shell landed. Now it drives to a dead pill that is free to capture
-- (nearest by travel) for as long as the kill shell flies, if the armour it
-- is expected to lose in that time leaves it at or above the floor:
--   expected loss = 5 per shot from the target pill, every other hostile or
--   neutral pill in range of the drive, and every enemy tank in range;
--   shots = ticks the kill shell has left / that gun's reload ticks.
-- The lock wins goal choice over everything else (take_cover too) and ends
-- the moment the kill shell dies, or at once when armour goes under the
-- floor or a new hostile pill or tank comes in range. Not on kill_hardline.
-- KEEL / MAST: false (old rule: wait for the shell).
M.PT2_FINISH_CAPTURE_LOCK = true
-- Armour floor for that lock: carrying no pill, one pill, two or more.
M.PT2_FINISH_LOCK_FLOOR_NONE = 10  -- Andrew, 2026-11-17
M.PT2_FINISH_LOCK_FLOOR_ONE  = 15  -- Andrew, 2026-11-17
M.PT2_FINISH_LOCK_FLOOR_MANY = 20  -- Andrew, 2026-11-17

-- Attack position planner (pick_attack_standoff in goals.lua)
M.ATTACK_PLAN_DIRS          = 12   -- candidate directions sampled around the pill
M.PILL_ATTACK_REPLAN_TICKS  = 150  -- re-evaluate standoff every ~3 s
M.ATTACK_PILL_TANK_PRESENT_PENALTY = 30  -- flat cost added to EVERY attack_pill candidate when a non-rejected enemy tank exists this eval (state._attack_tank_present, set by eval_attack_tank). Biases the bot toward dealing with the live tank instead of chipping pills. Shows as the `atk_tank{30}` term in the attack_pill breakdown.
M.PANIC_BUILD_NEAR_TILES = 12  -- reference range for the panic_build viz closeness gauge: the threat-distance bar is full when the enemy tank is adjacent and empty at this many tiles. Display-only (does not gate the build).
M.APPROACH_SLOW_IN_RANGE_PEN = 150 -- per-tile penalty for slow terrain within pill range on approach
-- Standoff influence bias: -inf * weight added to score, so the ring
-- candidate on the friendly side of the pill wins over the hostile side
-- at comparable terrain. A +50/-50 influence swing moves the score by
-- 200 ??? comparable to water_pen, less than crossfire. Keeps retreat
-- on low health from dumping us in enemy territory.
M.ATTACK_STANDOFF_INFLUENCE_WEIGHT = 2.0

-- plan_position: terrain analysis for best attack spot
M.ATTACK_SCAN_DEGREES       = 5    -- degrees per step around circle (72 spots at 5??)
M.ATTACK_SAFE_RADIUS        = 3    -- tiles around standoff to check for danger/maneuver room
M.ATTACK_DANGER_THRESHOLD   = 30   -- max total score to be considered safe
M.ATTACK_DANGER_HOTSPOT     = 15   -- any tile in maneuver area above this triggers B penalty

-- Standoff-spot scoring for a pill take. The spot scan now picks, per spot, the
-- point on the pill it can actually hit (centre or one of the 4 corners) and
-- REJECTS the spot outright when no aim point has a clean shell path — see
-- attack.spot_clear_aim. So the only thing left to score is how many trees sit
-- on the chosen line: each one eats a shell before the pill takes any.
M.STANDOFF_SHOT_TREE_PENALTY    = 8    -- per forest tile on the CHOSEN aim path
-- RETIRED (kept so old saves / any stray reference still resolve): a live pill,
-- a base or a wall on the line used to be a 200-point nudge on the CENTRE path.
-- A nudge is not a defence — 20260831_173448 bot2 took a spot with our own pill
-- dead on the centre line anyway because the rest of it scored well. Blocked
-- spots are now hard-rejected instead of penalized.
M.STANDOFF_SHOT_BLOCKED_PENALTY = 200

-- Walled-in pill fallback. When no standoff spot on the ring has a shell line
-- that misses every wall (a pill boxed in by built walls), the spot scan runs a
-- second pass in which walls count like trees on the line (a wall is 5 shells,
-- a half-built wall 4, the same numbers shot_path_obstacle_count uses) instead
-- of blocking. The take then shoots its way through the wall. Pills and bases
-- on the line still block. The C fast path is untouched: when it finds no spot
-- and this is on, the Lua sweep runs the wall pass. Off = exactly the old scan.
M.ATTACK_PILL_WALL_FALLBACK = false        -- keel false

-- Pill-take spots that sit deep inside enemy influence are much harder to
-- hold during the take. In mid/late game (phase != "opening"), multiply
-- those spots' total_score so a hostile-territory take ranks well below
-- a friendly/contested-territory alternative.
M.PILL_TAKE_HOSTILE_INF_THRESHOLD = -20  -- influence at or below = deep enemy territory
M.PILL_TAKE_HOSTILE_INF_MULT      = 5.0  -- score multiplier applied to such spots

-- Attack substates (approach ??? engage ??? reposition)
M.ATTACK_ENGAGE_RADIUS      = 1    -- mdist from standoff to enter engage substate (tight: standoff = shell range)
M.ATTACK_REPOSITION_RADIUS  = 3    -- mdist from standoff that triggers reposition
M.ATTACK_MIN_ENGAGE_TICKS   = 10   -- minimum ticks in engage before allowing reposition (anti-oscillation)

-- Flee-from-engage: John endures ~45 ticks of pill return fire before retreating.
-- A calm pill (anger=0) takes ~1 second to start returning fire; an angry pill
-- fires immediately.  The brain should flee earlier when the pill is already angry.
M.ENGAGE_MAX_INCOMING_TICKS = 45   -- max ticks under fire before fleeing (calm pill baseline)
M.ENGAGE_ANGRY_FLEE_FACTOR  = 0.5  -- at anger=1.0, flee after 50% of normal incoming time

-- Wall-shield attack tactic
-- Build a wall 1 tile from the pill to absorb return fire.  Tank stands at
-- max gunsight range (~7 tiles) from the pill, offset 25?? from the wall line
-- so shells travel at an angle that clears the wall tile.  The wall is adjacent
-- to the pill on the side facing the tank, catching most pill return fire.
-- Prebuild position (9 tiles) is outside the pill's 8-tile firing range.
M.WALL_SHIELD_ENABLED      = true   -- enable wall-shield tactic
M.WALL_SHIELD_MIN_TREES    = 4      -- minimum trees to attempt wall-shield
M.WALL_SHIELD_STANDOFF     = 7      -- desired tank distance from pill (map tiles) = max gunsight range
M.WALL_SHIELD_WALL_DIST    = 1      -- wall placement distance from pill (map tiles)
M.WALL_SHIELD_BUILD_COST   = 2      -- trees consumed per wall build
M.WALL_SHIELD_STANDOFF_ANGLE_OFFSET = 10 -- degrees offset from wall line so shells clear the wall (10?? at 7 tiles = ~1.2 tile offset, enough to miss 1-tile wall)
M.WALL_SHIELD_PREBUILD_STANDOFF = 9  -- prebuild position distance from pill (outside 8-tile range)
M.WALL_SHIELD_RETREAT_ANGLE    = 90  -- degrees perpendicular to pill->wall line for retreat
M.WALL_SHIELD_LGM_SAFE_TICKS  = 10  -- min ticks after LGM returns before shooting
M.WALL_SHIELD_LGM_TRIP_WEIGHT = 0.5 -- weight for LGM round-trip ticks in wall candidate scoring
M.WALL_SHIELD_LGM_MAX_TICKS   = 2000 -- max ticks to simulate LGM travel
M.PPT_BLOCKERS_ENOUGH         = 1   -- protected-take build phase ends in SUCCESS as soon as this many blockers are NEWLY placed (wall or dropped pillbox) ??? but ONLY when a blitz is underway (see PPT_BLOCKERS_ENOUGH_MIN_INWAIT / BLITZ_MIN_READY_TO_CHARGE). Solo, the full planned shield is built. 1 = one blocker is enough cover once the squad is overwhelming the pill.
M.PPT_BLOCKERS_ENOUGH_MIN_INWAIT = 1  -- the one-blocker early-success also applies while the commander is still building IF at least this many soldiers are already parked in blitz_wait (sharing the pill's fire). Pairs with BLITZ_MIN_READY_TO_CHARGE (the ready-to-charge quorum) as the other trigger.
M.SHIELD_ADJ_FRIENDLY_PENALTY = 3  -- shield-slot score: per would-be blocker slot that touches (8-neighbour) an existing friendly pill. A PENALTY, not a ban: a pill on such a slot doubles the double-take exposure of both pills and rarely adds cover the neighbour doesn't already give, but there are takes where it is still the right slot. Under a wall's 5 cover so it only breaks near-ties. (20260831_092854 bot2 t=8413: pill #5 dropped at (127,140) beside pill 6 at (127,139).)
M.SANITY_PILL_REPLANS_MAX = 3      -- attack_pill: consecutive shot-path sanity replans caused by a FRIENDLY pill in the line before the take is abandoned (each one also bans the angle; this is the backstop). SHARED counter across every blocked-line site (standoff sanity, blitz GO gate, charge, shoot_pill) so "spots tried" is one number for the whole take, not one per site.
M.CHARGE_SHOT_CHECK_AT_SPOT_TILES = 1.0  -- charge: how close (tiles) the tank must be to its standoff before the impassable-obstacle shot-path check is allowed to fire at all. While still driving in, the live gun line swings across whatever happens to be beside the target and clears itself on arrival — checking early binned whole takes (loss_b6 bot3 t=9483: a pill at (130,131) crossed the line to pill (129,130) 8 tiles out). Being closer to the pill than the standoff is also counts as "at spot".
M.BLOCKED_AIM_RETRY_TICKS = 10     -- blocked-line ladder: minimum ticks between two 5-aim-point clear-line searches at the SAME site on one goal. The search costs five shell simulations, and after a successful re-aim the gun needs a few ticks to swing onto the new corner, during which the live line is still blocked — so we hold rather than re-search (or abort) every tick.
-- Turn-in progress, 2026-11-03. In finetune the gun gets CLEAR_TURN_IN_TAPS
-- (6) ticks after the shot first reaches the pill to also clear a pill on the
-- line. In the recorded game (bot3, ATTACK_CLEARED t=7281 "turn-in clear
-- failed: +6/6 taps") the clear lane was narrower than one tap step, so every
-- tick counted and the take ended.
-- true => a tick that brings the gun closer to the nearest clear angle than
-- before does not count against the 6; the raw count has a hard cap of 12
-- (2 x 6). Steering turns toward the nearest clear angle instead of the pill
-- centre, so a tap that jumps past a narrow lane turns back to it. No new
-- value. Log line: FINETUNE_LANE. KEEL false.
M.CLEAR_TURN_TAP_PROGRESS = true
-- Minimum clear lane, 2026-11-03. The planner accepted a firing spot whose
-- aim had a clear lane of about 0.09 brad (a 4 world-unit gap at 7.2 tiles,
-- bot3 t=6765), smaller than one finetune tap.
-- > 0 => when the planner picks a firing spot and aim (the spot sweep in
-- plan_position and the shield scan winner), the shell must also reach the
-- pill clear of pills (and walls, bases, pending pills, as the aim test
-- already asks) at every gun angle within this many brad on both sides of
-- the aim. The sweep drops an aim that fails; a shield scan winner that
-- fails bans its angle and plans again (the pill-on-the-line replan, so the
-- take ends after SANITY_PILL_REPLANS_MAX spots). The C goal-pick sweep
-- (gh_attack.c, the attack.lua C fast path) uses the same rule, so the goal
-- pick and plan_position agree on the spot. 0 = off.
-- 0.125 brad is one smallest finetune tap: the lane must reach at least one
-- tap on each side of the aim, so a gun that ends one tap away from the aim
-- is still in the lane. Recorded cases: t=6765, a lane of 0.09 brad in total,
-- must fail; t=5123, 0.1875 brad left and 0.5 brad right, must pass.
-- Log lines: SHIELD_LANE, SHIELD_LANE_BAN, SHIELD_LANE_ABANDON. KEEL 0.
M.BLOCKER_MIN_LANE_BRAD = 0.125
-- Pill cover by health, 2026-11-03. The shield planner counted every friendly
-- pill on a square as PPT_PILL_WALL_EQUIV (3) walls of cover, whatever its
-- health, and a pill of any other owner on a square as a square to build on.
-- true => a friendly (own or allied) pill is worth floor(health / 5) walls
-- (pill_cover.lua; the C scan uses the same rule, naShieldPillCoverWalls):
-- 15 -> 3, 10-14 -> 2, 5-9 -> 1, 1-4 -> 0. A pill worth 0 walls (and any
-- enemy, neutral or dead pill) is not an existing blocker, and its square is
-- not a square to build on. Dropped pills the plan has yet to place are
-- unchanged (PPT_PILL_WALL_EQUIV each). No new value. KEEL false.
M.PILL_COVER_BY_HEALTH = true
M.PPT_COVER_TARGET_SHOTS = 15  -- build phase ends once shield cover reaches this many shots-to-break (friendly pill = PILLS_MAX_HEALTH 15, wall = SHIELD_WALL_COVER_SHOTS 5). 15 = one pill OR three walls. Independent of the blitz gate.
M.PPT_PILL_WALL_EQUIV = 3.0    -- a dropped/standing friendly pillbox blocker is worth this many WALLS of shield cover (PILLS_MAX_HEALTH 15 / SHIELD_WALL_COVER_SHOTS 5 = 3). The C combo scorer (gh_shield_stamp) weights a pill-filled slot accordingly, so one carried pill stands in for a 3-wall shield.
M.PPT_PILL_BLOCKERS_MAX = 2    -- cap on how many carried pillboxes the shield planner assumes it can drop onto buildable slots (matches builder.lua's PILLBOX_BLOCKERS_MAX). num_pill_blockers passed to the scorer = min(carried_pills, this).
-- GET_PILL_BLOCKERS (Andrew, 2026-12-04, experiment): a step of an
-- attack_pill take after plan_position picks a non-blitz wall-shield (PPT)
-- plan while we carry fewer than PPT_PILL_BLOCKERS_MAX pills. It fetches our
-- own worst placed pill(s) near the tank with the normal capture_pill goal
-- (goal._for_take; shot down by the reposition shoot phase, no team vote, no
-- placement afterwards), then resumes the take on the same target and plans
-- again with them as blockers. Eligible: BACK pills, or FRONT pills with
-- another friendly pill within GET_PILL_BLOCKERS_FRONT_NEIGHBOUR_TILES; never
-- aggro / util / the target / a take blocker / a pill an enemy tank or
-- hostile pill covers, and only when shells - pill health >= target health +
-- SHELL_RESERVE. Worst = lowest reposition position score
-- (goals.reposition_pos_terms). Off while a human ally plays (as reposition).
-- Once per take; ends on the pickup(s), on GET_PILL_BLOCKERS_TIMEOUT_TICKS per
-- pill, on a lost pill, on preemption, or when the take's target becomes the
-- blitz target (checked every GET_PILL_BLOCKERS_BLITZ_CHECK_TICKS).
-- attack.lua M.gpb_*. Off = no change. HELM on 2026-12-05, off again
-- 2026-12-10 (Andrew); PRESETS.mast and PRESETS.keel = false.
M.GET_PILL_BLOCKERS = false                    -- Andrew, 2026-12-10: off in HELM (fetched a blocker the take did not need; g066 bot1 t=42256)
M.GET_PILL_BLOCKERS_RANGE = 10                 -- tiles (euclidean) from the tank (or the target, GPB_RANGE_TANK_OR_TARGET); Andrew, 2026-12-04, experiment
M.GET_PILL_BLOCKERS_FRONT_NEIGHBOUR_TILES = 3  -- tiles (euclidean); Andrew, 2026-12-04, experiment
M.GET_PILL_BLOCKERS_TIMEOUT_TICKS = 750        -- brain ticks per pill (15 s at 50/s); Andrew, 2026-12-04, experiment
M.GET_PILL_BLOCKERS_BLITZ_CHECK_TICKS = 25     -- brain ticks between blitz checks (0.5 s); Andrew, 2026-12-04, experiment
-- GPB_RANGE_TANK_OR_TARGET (Andrew, 2026-12-05): a pill is in range when it
-- is within GET_PILL_BLOCKERS_RANGE of the tank OR of the take's target pill.
-- The worst placed pill of the union wins (distance is not a score term; the
-- tie-break stays: nearer to the tank, then the lower id). false = the tank
-- only (the old rule). PRESETS.mast and PRESETS.keel = false.
M.GPB_RANGE_TANK_OR_TARGET = true              -- Andrew, 2026-12-05
-- GPB_SOLO_BLITZ (Andrew, 2026-12-05): "a blitz means more than 1 tank". A
-- blitz with only us on the take (blitz party count 1: no ally broadcasts
-- attack_pill on the target past negotiation) is no blitz for the fetch gate,
-- so the fetch may run. The periodic blitz check (GET_PILL_BLOCKERS_BLITZ_
-- CHECK_TICKS) uses the same meaning: a member who joins mid-fetch ends the
-- fetch ("blitz"). A committed soldier never counts as solo. false = any
-- blitz skips (the old rule). PRESETS.mast and PRESETS.keel = false.
M.GPB_SOLO_BLITZ = true                        -- Andrew, 2026-12-05
-- GPB_TEAM_CAP (Andrew, 2026-12-05): a team-wide cap on pills in use as take
-- blockers. in_use = for each team bot (us + allies from their broadcasts):
-- its carried pills, up to PPT_PILL_BLOCKERS_MAX, while on an attack_pill
-- take or a fetch, plus 1 for a fetch in progress. team_pills = our team's
-- live placed pills + carried pills (our view + the carry= broadcasts).
-- cap = floor(team_pills * GPB_TEAM_CAP_FRAC). A fetch starts only while
-- in_use < cap and fetches at most min(PPT_PILL_BLOCKERS_MAX - carried,
-- cap - in_use) pills. Also: those held pills and the _in_use blocker pills
-- are left out of the pill portfolio counts (not utility; the utility
-- target stays 0). false = no cap, the old counts. PRESETS.mast and
-- PRESETS.keel = false.
M.GPB_TEAM_CAP = true                          -- Andrew, 2026-12-05
M.GPB_TEAM_CAP_FRAC = 0.25                     -- Andrew, 2026-12-05: cap = floor(team_pills * 0.25), round down
-- GPB_REFUEL_FIRST (Andrew, 2026-12-05): when GET_PILL_BLOCKERS finds an
-- eligible pill but skips only for shells ("no_shells"), the take goes to a
-- usable friendly base first (attack.gpb_base: usable shell stock, no live
-- hostile / neutral pill within PILL_FIRE_RANGE, no pool-1 reject, reachable),
-- tops shells up to TANK_FULL_SHELLS (the refuel_at_base goal, in place), then
-- resumes the take on the same target and GET_PILL_BLOCKERS decides once more.
-- No usable base: the old skip. Log lines GPB_PLAN, GPB_REFUEL.
-- false = the old skip. PRESETS.mast and PRESETS.keel = false.
M.GPB_REFUEL_FIRST = true                      -- Andrew, 2026-12-05
-- REPOS_NO_INTERRUPT_REFUEL (bug fix, Andrew, 2026-12-05; debug session
-- 20261205_145101_2_shakedown_bcb bot1 t=44197): a pill reposition bid does
-- not win while our goal is a refuel (refuel_at_base / flee_to_base) and our
-- shells are below the reposition pill's health + SHELL_RESERVE (the reserve
-- GET_PILL_BLOCKERS uses). Reject tag "low_shells_refuel".
-- false = the old rule. PRESETS.mast and PRESETS.keel = false.
M.REPOS_NO_INTERRUPT_REFUEL = true             -- Andrew, 2026-12-05
-- REPOS_DEAD_PILL_PICKUP (bug fix, Andrew, 2026-12-05; debug session
-- 20261205_213607_3_shakedown_bcb bot1 t=52618): our committed reposition
-- pill (the approved one, single or REPOSITION_DOUBLE pill 2) needs no
-- shells to pick up once it is dead, or once our shells in flight cover its
-- health. The capture goal stays valid at 0 shells while the kill shell
-- flies (init.lua), and the reposition pool does not reject it for
-- cooldown / low_ammo / low_shells_refuel (goals.lua). Log REPOS_DEAD_PICKUP.
-- false = the old rule (0 shells dropped the goal; the dead pill stayed).
-- PRESETS.mast and PRESETS.keel = false.
M.REPOS_DEAD_PILL_PICKUP = true                -- Andrew, 2026-12-05
-- REPOSITION_HANDOFF_ON_DEFEND (bug fix, Andrew, 2026-12-06; debug session
-- 20261205_233341_2_shakedown_oil bot1 t=33447): an approved reposition
-- (LOCK, x0.5 influence = 15) beat the defend alarm on our pill #6 (212.5)
-- and the pill was lost. With the knob on:
--   * the approved / locked reposition row costs LOCK + the bid's travel
--     term to the pill (PILL_REPOSITION_DISTANCE_W, no new weight);
--   * a defend alarm ON for another friendly pill this replan, and the
--     reposition pill not yet carried (alive, not in a tank, not the pair's
--     pill 2 with pill 1 in hand): the holder hands the approval to an ally
--     that is free and nearer the pill (/info rvh, ally answers /info rva),
--     else keeps it (REPO_YIELD_DEFEND); either way its reposition row is
--     out of the pool this replan (in reposition_shoot: the honest bid cost,
--     no influence mult) and the defend row pays no switch / commitment.
-- Logs REPO_HANDOFF and REPO_YIELD_DEFEND. false = the old rule.
-- PRESETS.mast and PRESETS.keel = false.
M.REPOSITION_HANDOFF_ON_DEFEND = true          -- Andrew, 2026-12-06
-- GPB_TWO_WITH_REFUEL (Andrew, 2026-12-05): fetch 2 blockers when, at the
-- fetch start, the team cap has room for 2, a 2nd eligible pill is within
-- GET_PILL_BLOCKERS_RANGE of the 1st, a usable base makes the trip
-- 2nd pill -> base -> standoff (or target) <= GPB_TWO_REFUEL_TRIP_TILES
-- (euclidean tiles), and our placed front pills stay >= front target - 1.
-- Then: fetch 1, fetch 2, top shells up at the base, take with 2 blockers.
-- Short of shells for the 2nd pill: 1 blocker, refuel per GPB_REFUEL_FIRST.
-- false = 1 blocker rules only. PRESETS.mast and PRESETS.keel = false.
M.GPB_TWO_WITH_REFUEL = true                   -- Andrew, 2026-12-05
M.GPB_TWO_REFUEL_TRIP_TILES = 40               -- Andrew, 2026-12-05: tiles, 2nd pill -> base -> standoff
-- Brain ticks a GET_PILL_BLOCKERS refuel step may take before the take
-- resumes with the shells it has (not set by Andrew; agent choice 2026-12-05).
M.GPB_REFUEL_TIMEOUT_TICKS = 3000
-- PILL_WAR_REAL (Andrew, 2026-12-05; debug session
-- 20261205_145101_1_shakedown_bcb bot0 t=20200): the pill war zone
-- (goals.lua detect_pill_war_zone) pairs a friendly pill with a hostile pill,
-- or with a neutral pill only while it is "under attack": our own view saw
-- its armour drop on the map (p.last_hit_tick; not in a tank, not a capture)
-- within the last PILL_WAR_SHOT_TICKS. No such pair: no pill war (the
-- callers' fallbacks). false = any neutral pill counts (the old rule).
-- PRESETS.mast and PRESETS.keel = false.
M.PILL_WAR_REAL = true                         -- Andrew, 2026-12-05
M.PILL_WAR_SHOT_TICKS = 9000                   -- Andrew, 2026-12-05: 1:30
-- PILL_WAR_BY_NEED (Andrew, 2026-12-06; debug session
-- 20261205_233341_1_shakedown_chew bot0 t=12800): the pill war zone took the
-- first friendly/hostile pair in table order (#3/#14, centre (120,140)),
-- while our pill #13 stood next to enemy #15 with no friendly pill in range.
-- On: of all pairs, pick the one whose friendly pill has the fewest other
-- live friendly pills within PILL_FIRE_RANGE; then the closer pair; then the
-- lower pill ids. Log PILL_WAR_PICK on change. false = the first pair (old).
-- PRESETS.mast and PRESETS.keel = false.
M.PILL_WAR_BY_NEED = true                      -- Andrew, 2026-12-06
-- PILL_WAR_NEAR_TANK (Andrew, 2026-12-06): "when looking at pill wars to
-- support, we should consider distance to the tank. driving to the far west
-- is silly when pill 10 is right there and needs support". PILL_WAR_BY_NEED
-- order becomes: fewest support, then the smallest straight-line distance
-- from our tank square to the pair midpoint, then the pair distance, then
-- the pill ids. false = the old order (no tank term). PRESETS.mast and
-- PRESETS.keel = false.
M.PILL_WAR_NEAR_TANK = true                    -- Andrew, 2026-12-06
-- PILL_WAR_SUPPORT_RADIUS (Andrew, 2026-12-06: "Support = the number of our
-- other live pills within 4 euclidean"): the PILL_WAR_BY_NEED support count
-- (how many other live friendly pills stand near OUR pill of the pair) uses
-- this straight-line radius in squares. nil = PILL_FIRE_RANGE (8), the old
-- radius. PRESETS.mast and PRESETS.keel = 8.
M.PILL_WAR_SUPPORT_RADIUS = 4                  -- Andrew, 2026-12-06
-- REPO_APPROVAL_SWITCH (bug fix, Andrew, 2026-12-05; debug session
-- 20261205_145101_4_shakedown_bcb bot0 t=87402-91903): (a) when the
-- reposition bid wins the pool for a pill other than the one our held
-- approval names, the old approval is dropped (log "approval pill#X dropped
-- for pill#Y", REPO_VOTE_TBL ev=dropped; no recent-memory) and the vote for
-- the new pill may open in the same pass. (b) a BID TIMEOUT for a pill we
-- never opened a vote for, because our own state held the OPEN gate shut
-- (approval held / our vote pending / a vote active), sets no fail cooldown.
-- false = the old rules. PRESETS.mast and PRESETS.keel = false.
M.REPO_APPROVAL_SWITCH = true                  -- Andrew, 2026-12-05
-- REPOSITION_DOUBLE (Andrew, 2026-12-05: "if there are two pills that both
-- need repositioning close by a vote can propose, move both at once").
-- When our reposition bid wins the pool and the OPEN gate passes, look for a
-- 2nd back pill (same eligibility as the 1st, own view) within
-- REPOSITION_DOUBLE_RANGE tiles (euclidean) of the 1st. The pair needs:
-- back surplus >= 2; front missing >= 2, or the front not short at all (the
-- single has no front rule; its need is the back surplus, here 2); 0 carried
-- pills (2 in hand at most, the single's "carrying" limit); shells for both
-- pills, or a usable base (attack.gpb_base) on a trip pill 1 -> base -> pill 2
-- of at most GPB_TWO_REFUEL_TRIP_TILES. ONE vote (rvo with the 2nd pill; a NO
-- on either pill fails the pair; a NO only on pill 2 opens a single vote on
-- pill 1 in the same pass, no fail cooldown). Then: pill 1 down + pick up,
-- refuel if shells < pill 2 health, pill 2 down + pick up, place both.
-- Log lines REPO_DOUBLE. false = single repositions only.
-- PRESETS.mast and PRESETS.keel = false.
M.REPOSITION_DOUBLE = true                     -- Andrew, 2026-12-05
M.REPOSITION_DOUBLE_RANGE = 10                 -- Andrew, 2026-12-05: tiles, same value as GET_PILL_BLOCKERS_RANGE
-- ── Pill take v2 (2026-11-16; pilltake_v2_old.lua) ──
-- Master knob. On: the v2 evaluator picks the take's standoff, its blockers
-- (built by build_walls) and, with PT2_CHAINS, a chain of pills that shoot
-- each other. On by default since 2026-11-18 (Andrew: HELM uses v2). Off:
-- v1 drives; v2 only runs side by side in debug runs (PT2_SIDE_BY_SIDE_LOG)
-- and changes nothing. Every PT2_* knob below acts only with the master on.
-- KEEL / MAST: off.
M.PILLTAKE_V2_EVALUATOR = true
-- Debug only: with BRAIN_DEBUG_MODE and print2 on, run v2 next to v1 at each
-- shield scan and log one PT2_CMP line (the strip removes the call from
-- opt/, so prod never runs it). It did change play under the model clock
-- (extra v2 work, split run ticks), so BRAIN_DEBUG_NO_FEEDBACK (on by
-- default) turns it off.
M.PT2_SIDE_BY_SIDE_LOG = true
-- Debug only: a headless debug run (winbolods -brain-debug) records the
-- pt2_* BrainTest layers, so a loaded session can show them. Each v2
-- evaluation then also keeps every candidate and walks the shadow cells
-- (pt2_shadow). No effect on play; the strip removes it from opt/.
M.PT2_RECORD_LAYERS = true
-- BRAIN_DEBUG_NO_FEEDBACK (2026-12-12, Andrew: "if you can find a way to
-- make opt games deterministic that works"): a debug tool knob, not bot
-- play. On: a -brain-debug game (viz, pool, jsonl, print2) plays the same
-- game as the same command line without -brain-debug under the model clock
-- (same snaps, same end). The debug work does nothing that changes a
-- decision or adds pill take v2 / A* / Dijkstra work, which the model clock
-- charges:
--   * no side-by-side v2 run on a take v2 does not drive
--     (PT2_SIDE_BY_SIDE_LOG; it also made the split run wait its ticks);
--   * the pt2_* layers do not move v2 behind v1's shield.scan
--     (PT2_V2_FIRST) and do not set keep_all (no lazy single takes);
--   * no debug-only refuel_angry_move tank-reach find (A* fallback).
--   * the pill_roles and pill_portfolio viz read pill roles with peek, so
--     they do not move the 60 s role cache the reposition scan reads.
-- The pt2_* layers still draw from v2's own result when v2 runs for play.
-- Off: the old debug runs (more logs, not the production game). It changes
-- nothing in a game without -brain-debug. PRESETS.mast and PRESETS.keel:
-- not listed, so on (true) there too (test_preset_mast rule 1: a preset
-- entry must differ from the default).
M.BRAIN_DEBUG_NO_FEEDBACK = true
-- Chains (N >= 2): a hostile pill met by the target's shells before they
-- reach the tank is a link; the take then counts it as a kill. Off: v2 at
-- N = 1 only (a link gives no credit). KEEL / MAST: false.
M.PT2_CHAINS = true
-- Shots of cover each chain ray needs behind its link: two walls (5 each),
-- or an allied pill of 10+ health (a pill counts by health; full health 15
-- meets it alone). The blocker search builds walls until the need is met,
-- up to PT2_BUILD_MAX. Inside the same tier (safe, kills) more cover on
-- the last chain pill's ray ranks higher: ally pill + wall (20) > ally pill
-- (15) > two walls (10). Andrew's value (Nov 16, second pass: "make double
-- take require at least two walls"; was 5).
M.PT2_CHAIN_BLOCKER_MIN_SHOTS = 10
-- On: a chain pill whose shells meet the next pill of the chain first is
-- covered by that pill, and only the last chain pill needs
-- PT2_CHAIN_BLOCKER_MIN_SHOTS of cover. The next pill always dies first
-- (it takes the shells), so each link covers only the one before it
-- (Andrew, Nov 17). Off: every chain pill needs that cover behind its link.
-- KEEL / MAST: false.
M.PT2_LINK_COVERS_PREV = true
-- PT2_LINK_CLEAR_FRONT (Nov 23, Andrew's yes, E2): a link counts only when
-- no cover stands in front of it (the ray's res.front == 0, planned
-- blockers too). A blocked link stops the pill's shells first: the chain
-- ends at that pill, and the blocker is its cover. Both evaluators (old Lua
-- and its C copy gh_pt2_old.c, and v2). false = a link counts with a
-- blocker in front (old), v2 cuts on any blocker in front. KEEL / MAST: false.
M.PT2_LINK_CLEAR_FRONT = true
-- PT2_WALL_OFF_DRIVE_LINE (2026-12-12, Andrew's bug report: the g13n 0-8
-- double take "build a blocker wall BEHIND where the standoff spot is").
-- The wall for non-chain pill #5 went on (124,135), between the hold point
-- and the standoff (124.4,134.4). The tank drove in straight from the hold
-- (in_range_position), met its own wall at (124,136) and gave up
-- ("in_range_position stalled"). The blocker search knew our shot lane,
-- not the drive line.
-- true: no planned blocker (wall or dropped pill, the plan and the extra
-- cover wall) goes on a square that the drive line crosses. The line runs
-- from the standoff out along its bearing, as far as the hold point search
-- walks (approach offset + one pill range): the hold, the approach point
-- and the standoff are all on it. The search then takes another square on
-- the pill's shell path, or the point is not covered (unsafe). Both
-- evaluators (old Lua + gh_pt2_old.c, v2 Lua + gh_pt2_v2.c). No new number.
-- Arena tests/scenario/neutralpair_g13n_drive_off / _on.
-- false = the old search. KEEL / MAST: false.
M.PT2_WALL_OFF_DRIVE_LINE = true
-- PT2_LINK_CUT_MIN_SHOTS (Nov 23, Andrew approved Nov 23, E2 thin cover):
-- with PT2_LINK_CLEAR_FRONT on, the cover in front of the next pill Y cuts
-- the link X -> Y only when it holds at least this many shots (the chain
-- bar). Thinner cover keeps the link: Y is judged with the chain bar, not
-- as a bystander. A forest is 1 shot and a wall 5, so one wall keeps it;
-- two walls (10) cut it. 0 = any cover cuts (the first E2). Both
-- evaluators (old Lua, its C copy, v2). KEEL / MAST: E2 is off there.
M.PT2_LINK_CUT_MIN_SHOTS = 10
-- PT2_PREFER_EXISTING_COVER (Nov 23, Andrew's yes, E1): v2 only. Two
-- points of the same safe and kills, both in the travel band
-- (PT2_TRAVEL_BAND_TICKS), rank by planned blockers first: fewer walls and
-- dropped pills win, before depth, own pill cover and leeway. Cover that
-- stands now beats cover the builder must make. false = the old order.
-- KEEL / MAST: false.
M.PT2_PREFER_EXISTING_COVER = true
-- PT2_REUSE_EXISTING_BLOCKERS (2026-12-06, Andrew: "should try to use the
-- existing blockers it just built a few minutes ago. why didn't it?";
-- debug session 20261206_014555_1_shakedown_bcb, player 0, pill #8 at
-- (107,106), tick 10645). v2 and its C port. Two points of the same safe
-- and kills: a point that needs no new wall or pill drop (its cover stands
-- now) beats a point that needs one, even outside the travel band. Before,
-- the walls (108,108), (109,109), (110,110) stood, v2 found the point at
-- 136 deg safe with no new wall, but its travel score (287) was not inside
-- the band (6.25) of a point that built 3 new walls (138 + 3 x 10 = 168),
-- so v2 picked that point and built 3 more walls. No new value.
-- false = the old rank. KEEL / MAST: false.
M.PT2_REUSE_EXISTING_BLOCKERS = true
-- PT2_LOW_ARMOUR_COVER (Andrew, 2026-12-07; debug session
-- 20261207_003915_1_shakedown_oil, bot1, tick 1347: armour 20, neutral
-- pill #4 at 15 health, a double take 4-6 with need=10 have=5 build=2;
-- the armour floor ATTACK_PILL_UNSAFE_ARMOUR_FLOOR 20 let it through).
-- Our armour at or under PT2_LOW_ARMOUR_COVER_ARM and the goal pill at
-- ATTACK_PILL_UNSAFE_HP_THRESHOLD health or more: each pill of the take
-- needs PT2_LOW_ARMOUR_COVER_SHOTS of cover (15 = three walls). The single
-- bar (PPT_COVER_TARGET_SHOTS) and the chain bar
-- (PT2_CHAIN_BLOCKER_MIN_SHOTS) rise to it before the fight (plan,
-- gather, approach, wall build; never in aim / charge / finish). No plan
-- reaches it (no point, no build spot, no trees): the take ends and pool 6
-- rejects the pill ("pt2_low_armour_cover") until we refuel, so the bot
-- refuels. Lua only: the C copies read the bars from inp (pt2_attack.lua).
-- false = the old bars. KEEL / MAST: false.
M.PT2_LOW_ARMOUR_COVER = true                 -- Andrew, 2026-12-07
M.PT2_LOW_ARMOUR_COVER_ARM = 20               -- Andrew, 2026-12-07: our armour <= this
M.PT2_LOW_ARMOUR_COVER_SHOTS = 15             -- Andrew, 2026-12-07: cover shots per pill (3 walls x SHIELD_WALL_COVER_SHOTS 5)
-- PT2_CHAINS_ONLY (S10, speed): the v2 runs whose answer counts only as a
-- safe chain (a non-goal A in group_step, the pt2_dbl shadow runs) plan no
-- single take. A ring with no safe chain stops the run ("no chain") when
-- it has a safe single take; a sure MUST mask with no usable link skips
-- the point's cast. Same decisions. false = plan every point as a full
-- run does.
M.PT2_CHAINS_ONLY = true
-- PT2_AIM_POINTS (Nov 23, Andrew's yes, E3): v2 only. 9 = the 5 aims
-- (centre and corners) plus the 4 edge midpoints of the pill's square at
-- inset 24 (pilltake_v2.AIMS9); the tank_shot tests and the CANT masks use
-- the list. The caller fires at the midpoints through
-- attack_shield.AIM_OFFSETS_TILE_FIRE9 (fire inset, as the corners).
-- 5 = the old aims. KEEL / MAST: 5.
M.PT2_AIM_POINTS = 9
-- PT2_AIM_AVOID_CHAIN_NEIGHBOUR (Nov 24, Andrew's yes): v2 only. "In a
-- double take like this, favor targeting a corner that isn't right beside
-- another pill or blocker in the chain." An aim is beside a chain member
-- when its corner or edge touches the square of another chain pill, or of
-- a blocker on a chain pill's ray (a wall or pill used as cover, a planned
-- wall, a dropped pill): a corner aim touches the 3 squares at its corner,
-- an edge midpoint the 1 square on its side, the centre none. Shells to
-- such an aim can graze that square. Two points of the same safe and kills
-- rank by it next (not beside first), before E1 and the rest; a point with
-- no plan takes its first clear aim that is not beside one. A preference,
-- never a ban. Log: aimnb= on PT2_CMP and PT2_DRIVE. false = the old aims
-- and rank. KEEL / MAST: false.
M.PT2_AIM_AVOID_CHAIN_NEIGHBOUR = true
-- PT2_FARTHEST_RING (Nov 24, Andrew's yes): v2 only. Prefer the farthest
-- standoff ring that works. v2 tries every ring of PT2_FARTHEST_RING_RADII
-- (absolute radii in squares, far to near, PPT and other takes alike), not
-- the old radius + {0, -0.4} with an inner ring only when nothing was
-- safe. Rank: safe, kills, the aim rule above, then the farther ring, then
-- the rest (fewer walls, depth, own pill cover, leeway). A farther ring
-- never beats more kills or a safe point; a ring too far fails the shot
-- test on its own. No builder rule: the attack builder goal drives in
-- the little more it needs. Log: R= on PT2_CMP and PT2_DRIVE.
-- false = the old rings. KEEL / MAST: false.
M.PT2_FARTHEST_RING = true
M.PT2_FARTHEST_RING_RADII = { 7.4, 7.2, 7.0, 6.6 }
-- PT2_FAVOR_BLOCKER_PLACE (Nov 24, Andrew's yes): v2 only. "If we have
-- friendly blocker pills in tank we should favor using them as blockers."
-- Rank: safe, kills, then the blocker pill tier, then walls nearer the
-- tank, then the aim rule, the farther ring and the rest. A friendly
-- blocker pill is a planned pill drop or a placed friendly pill on a chain
-- pill's ray; near = within 2.0 squares of the target pill, centre to
-- centre. Carrying a pill: tier 0 = the plan uses one and every one is
-- near, 1 = it uses one and one is not near, 2 = it uses none. Carrying
-- none: 0 = every one is near (or there is none), 1 = one is not. Then the
-- smaller largest distance from a planned wall to the firing square,
-- floored to whole squares (no wall = 0). Lower wins in both. Log: bpt=,
-- wfar= and carried= on PT2_CMP and PT2_DRIVE. false = the old rank.
-- KEEL / MAST: false.
M.PT2_FAVOR_BLOCKER_PLACE = true
-- PT2_STANDOFF_FIRST_BLOCKER (Andrew 2026-12-08, HELM): "the pill drop
-- calculated only AFTER the existing, unmodified 'choose standoff point'
-- and only THEN can it vary the standoff slightly like max 2 degrees each
-- side to try to find a block that blocks the pill but doesn't block our
-- shots." Carrying a pill: v2 picks the standoff with no carried pill (no
-- pill drop in its plans, no PT2_FAVOR_BLOCKER_PLACE keys). Then, for a
-- safe single take, the blocker search: the chosen point, then the points
-- of the same ring at +-1 and +-2 degrees round the pill (the one nearer
-- the tank first). At each, a pill drop on a square that blocks the
-- pill's fire at the tank and is off our shot's lane (v2's slot and lane
-- tests, then the plan's confirm). The first that works is the standoff;
-- none = no blocker pill for this take, the first point stays.
-- pilltake_v2.sfb, pt2_attack.lua. Log: PT2_SFB. Off (MAST, KEEL) = the
-- pill drop planned at every ring point, as before.
-- Blitz takes only (Andrew 2026-12-08: "I had actually meant ONLY for
-- blitz, I did not intend anything to touch the solo takes v2"): a take of
-- 2+ tanks (attack.lua blitz_2plus, pt2_attack.is_blitz2). Any other take
-- runs as with this knob off.
M.PT2_STANDOFF_FIRST_BLOCKER = true  -- Andrew 2026-12-08
-- BLITZ_COMMANDER_JOIN_BLOCKER (Andrew 2026-12-08, HELM): a blitz
-- commander plans its standoff as a solo take, so its plan had no blocker
-- search (PT2_STANDOFF_FIRST_BLOCKER above runs on 2+ tank takes only).
-- Andrew: the commander does not replan its standoff when the first
-- soldier joins, "but it can nudge the same amount as soldiers do to get a
-- better blocker if it wants". On: once per blitz, when the take becomes
-- 2+ tanks while the commander is in approach or blitz_wait before GO,
-- only the blocker search (pilltake_v2.sfb) at its standoff now, up to 2
-- degrees each side on the same ring, with its carried pills. Found = that
-- point and its pill-drop plan (a moved point passes the moved-spot test
-- first); none = the standoff and plan stay. Needs
-- PT2_STANDOFF_FIRST_BLOCKER. attack.lua M.blitz_cmdr_join_blocker,
-- pt2_attack.cmdr_join_search. Log: PT2_SFB why=commander_join.
-- Off (MAST, KEEL) = the commander keeps its solo plan.
M.BLITZ_COMMANDER_JOIN_BLOCKER = true  -- Andrew 2026-12-08
-- PT2_TIE_TANK_ANGLE (Andrew 2026-12-08, HELM): "All standoff points are
-- considered, but a scoring should pick the one closest to the tank's
-- current angle, all things being equal." Two points of the same safe and
-- kills, both in the travel band and equal on the blocker place keys
-- (bp_tier, wall_far, aimnb): the point whose bearing from its pill is
-- nearer the tank's bearing from that pill wins, before the ring radius
-- (PT2_FARTHEST_RING) and every later key. M.better, gh_pt2_v2.c better().
-- Off (MAST, KEEL) = the old order (radius first).
-- Every take, solo and blitz (Andrew 2026-12-08: "No bigger radius is not
-- more important than position", "7.2 vs 7.4 is not much").
M.PT2_TIE_TANK_ANGLE = true  -- Andrew 2026-12-08
-- PT2_START_WHILE_BUILDING (Nov 23, Andrew's yes, E4): v2 and its caller.
-- The take may start while the builder still builds the planned walls when
-- the armour holds the shells that get through (pt2_start.lua):
--   exposure = builder trip to the first wall + LGM_BUILD_TIME per wall +
--              the trips between walls (ticks)
--   interval = the pill's reload at its anger now (100 halved per landed
--              hit, floor 6), as the bot sees the anger
--   shells   = max(0, ceil(exposure / interval) - cover_now_shots), summed
--   start    when armour - shells * 5 >= ATTACK_RUSH_MIN_ARMOUR
-- A bystander that needs a planned wall: no start. Inside the travel band,
-- a point that may start ranks above one that must wait (after E1). The
-- hold point asks again with the live builder (pt2_attack.start_now_check);
-- on a yes the builder builds the rest while the take goes on.
-- false = wait for every wall. KEEL / MAST: false.
M.PT2_START_WHILE_BUILDING = true
-- PT2_START_BUILDER_SAFE (Nov 24, Andrew's yes). The early start above also
-- needs the builder to live through his remaining wall trips: walk out,
-- build, walk home (pt2_start.trip_timeline). Every live non-friendly pill
-- whose range reaches the tank's point fires at it from its next fire tick,
-- one shell per reload at its anger now. Each shell explodes where the
-- engine ends it: on the first square that stops it (a wall, a live pill,
-- a forest or boat, a planned wall from the tick the builder reaches it),
-- else on the tank or at the end of its range. It kills him only on that
-- square for a square hit, else inside the lgm_blast_shape area
-- (quick_repair.shell_end / blast_catches_man; pt2_attack.builder_trip_hit).
-- A kill: no early start; the take waits for the walls and the builder, or
-- starts later when the trips are clear.
-- After the hold (pt2_attack.builder_fire_hold / bg_trip_ok), with the
-- tank firing at the target pill (its reload falls one step per landed
-- tank shell): a take does not open fire (finetune to shoot_pill, the fast
-- setup stop, aim to charge) while the builder is out on a take wall and
-- the rest of his trip is not safe; it asks again each tick. A background
-- wall is not sent when its trip is not safe; the builder stays in and the
-- take goes on (the tank never waits for a background wall).
-- The fire hold also sits in danger.fire_block, the one check every fire
-- press goes through, so every way into the take's fire is held. Pill
-- shells already in flight count (pt2_attack.inflight_hit). While the
-- brain tracks the builder, his trip is what it sees of him: his real
-- arrival, the rest of his stay, the engine's own walk home
-- (danger.own_builder_timeline); else the walk estimate.
-- The take's own walls (Nov 24, Andrew's option a): before the builder
-- goes out from the tank to a v2 take's wall_shield wall, his trip gets
-- the same check, with every pill in range of the tank firing at it by
-- itself (the tank's fire counts only after the start check passed).
-- Unsafe: he stays in, that wall is dropped from the take's wall list (not
-- waited for, not missing) and the take goes on with its other blockers.
-- A new wall list (a new plan) checks it again (pt2_attack.shield_wall_ok).
-- Log effect: PT2_START ... builder unsafe (pill #id shell at +Nt hits (x,y)
-- builder at (x,y)) -> wait; after the hold "PT2_START t=.. fire builder
-- unsafe (...)" or "bg_wall=(x,y) builder unsafe (...)", once per change,
-- then "... builder safe -> go"; a take wall: "PT2_START t=.. shield_wall=
-- (x,y) builder unsafe (...) -> skip".
-- false = old rule (the tank's armour only). KEEL / MAST: false.
M.PT2_START_BUILDER_SAFE = true
-- PT2_START_ANGER_RISE (Nov 23, Andrew's spec): the start check above
-- counts the pills getting angrier while the walls go up. It walks the
-- ticks as the engine does (pt2_start.rise_shells): chain pill 1 takes a
-- tank shell per tank reload after the flight time, chain pill k+1 takes
-- the shells of chain pill k through a used link, bystanders take none.
-- A hit divides the reload by the live pill_angry_divisor (floor the
-- minimum); each calm period adds 1. Each wall counts from its finish tick.
-- The anger to hits map becomes ceil(anger / bump - 1e-6), and 3 or more
-- hits = the minimum reload; that map is shared with
-- attack.heat_hits_landed and pt2_kill_lock.pill_reload.
-- false = today's numbers. KEEL / MAST: false.
M.PT2_START_ANGER_RISE = true
-- PT2_EXTRA_COVER_WALLS (Nov 23, Andrew's yes, E5): v2 and its caller. A
-- safe point gets up to this many extra walls on the ray of the last chain
-- pill (a single take: A), decided after the rank. Each on a legal square
-- (the wall search's rules), the plan plus the extra walls never past
-- PT2_BUILD_MAX; the square nearest the tank's approach square first. The
-- builder builds them while the take goes on, only when he is free; the
-- tank never waits. 0 = none. KEEL / MAST: 0.
M.PT2_EXTRA_COVER_WALLS = 1
-- PT2_EXTRA_COVER_SKIP_PILL_LINE (Nov 24, Andrew's yes, run_c12 gap_n): v2
-- and its C port. "we don't need a wall blocker in addition to the pill.
-- at least not that close to the hostile pills, a wall blocker closer to
-- the tank might work though, it'd be quicker to build". When a friendly
-- pill already blocks the ray of the last chain pill (a planned pill drop
-- on the ray, or a placed friendly pill the ray meets), the extra walls
-- (PT2_EXTRA_COVER_WALLS) add no wall on that ray. On a ray no friendly
-- pill blocks, the extra wall stays the square nearest the tank's approach
-- square (the short builder trip). false = the old extra walls. MAST:
-- false.
M.PT2_EXTRA_COVER_SKIP_PILL_LINE = true
-- PT2_QUICK_SIDE_FIRST (Nov 24, Andrew, run_c13 gap_e: "do a double take
-- originating east hitting the west most pill, don't drive all the way
-- over, it's a waste of time"): v2 and its C port. The place keys that
-- rank before travel (PT2_FAVOR_BLOCKER_PLACE tier and walls,
-- PT2_AIM_AVOID_CHAIN_NEIGHBOUR, PT2_FARTHEST_RING) rank two points of the
-- same safe and kills only when both are inside the travel band
-- (PT2_TRAVEL_BAND_TICKS). A slower plan, such as the far side of the
-- pills after a lane fail or a ban near the tank, wins only on its travel
-- and build score. The same rank picks between the group runs (a plan for
-- another first pill). No new value. false = the old rank. MAST: false.
M.PT2_QUICK_SIDE_FIRST = true
-- PT2_MIRROR_SAFE_TIE (Nov 24, Andrew: a mirrored setup gives a mirrored
-- plan): v2 and its C port. On a full tie (S0), the point nearer the tank
-- wins, then the point further north (smaller y), and only then the
-- smaller angle as before. The old angle rule picks north of the pills on
-- the east side but south of them on the west side. No new value.
-- false = the old S0. MAST: false.
M.PT2_MIRROR_SAFE_TIE = true
-- Longest chain counted, pills. Proposal, awaiting Andrew's value.
M.PT2_MAX_CHAIN = 3
-- Ring step around the target, degrees. Andrew approved 1 for HELM (Nov 19):
-- 360 spots per ring. KEEL / MAST: 2.
M.PT2_ANGLE_STEP_DEG = 1
-- Extra range past the pill's 2048 wu when listing who can shoot a point
-- (covers leeway and one knockback), wu. Proposal, awaiting Andrew's value.
M.PT2_RANGE_MARGIN_WU = 128
-- Forest neither stops nor shields a ray (it stops one shell and is gone).
-- true is Andrew's value: "trees don't block enough to be counted".
M.PT2_FOREST_TRANSPARENT = true
-- Leeway: count the 8 points 32 wu around a candidate that also pass with
-- the same blockers; more ranks higher inside a tier, counted up to
-- PT2_LEEWAY_MIN. A chain needs at least PT2_LEEWAY_MIN. KEEL / MAST: false.
M.PT2_LEEWAY = true
M.PT2_LEEWAY_MIN = 6   -- of 8. Andrew approved Nov 24.
M.PT2_LEEWAY_TOP = 8   -- candidates that get the leeway test. Proposal, awaiting Andrew's value.
-- An allied pill in a point's cover ranks it above points covered by walls
-- only (same chain length). KEEL / MAST: false.
M.PT2_OWN_PILL_BONUS = true
-- Most blockers v2 plans to build for one point. Proposal, awaiting Andrew's value.
M.PT2_BUILD_MAX = 3
-- v1's forward nudge in v2's point test: when no aim is clear at a ring
-- point and some aims fall short, move the point toward the pill in v1's
-- steps (attack_shield NUDGE_STEP_WU 8, up to NUDGE_MAX_STEPS 32 = 256 wu),
-- smallest first, until one aim is clear. The point is then judged, and
-- driven to, where it lands. Andrew's go (Nov 17). KEEL / MAST: false.
M.PT2_AIM_NUDGE = true
-- Score cost per square to build, in travel-score units (lower score wins).
-- Proposal, awaiting Andrew's value.
M.PT2_BUILD_WALL_COST = 10
-- Travel band, ticks. Inside a tier (safe, kills) a point whose score
-- (travel plus PT2_BUILD_WALL_COST per wall, turned into ticks: one score
-- unit is one road square, 16 ticks) is within this many ticks of the
-- quickest point counts as equally quick; depth, allied pill and leeway
-- then decide. A slower point ranks below every point in the band (Oil
-- Rig, Nov 17: a 1-armour pill, v2 drove 14 squares for more depth).
-- Andrew's value (Nov 17). 0 = the old rank. KEEL / MAST: 0.
M.PT2_TRAVEL_BAND_TICKS = 100
-- Finish a 1-health pill without cover. Andrew (Nov 17): "Let's do >= 0.95
-- it can engage it without a blocker if it's only 1 armour left but it
-- needs the swerve logic activated, not a true hardline". When the target
-- pill has 1 health, its anger is at or under this value (about 3 s of
-- cooling after full anger) and our armour is ATTACK_RUSH_MIN_ARMOUR or
-- more, v2 needs no cover on the target's own ray. Other pills in range
-- keep their cover. The take is the normal one (approach, aim, shoot_pill)
-- with the swerve on, never kill_hardline. A take planned before the pill
-- qualified plans again once when it does. -1 = never (the old rule).
-- Andrew's value (Nov 17). KEEL / MAST: -1.
M.PT2_FINISH_NO_COVER_MAX_ANGER = 0.95
-- PT2_FAST_SETUP: a pill take v2 take drives onto its standoff already
-- aimed and fires while it moves (Andrew's spec, Nov 18). The bot works
-- out the gun angle the finetune would end on and a setup point on the
-- straight 16-direction line through the standoff (just out of range of
-- every enemy pill that can shoot along the run). The approach drives to
-- that setup point. Where the tank stops, if it is out of every pill's
-- range, it starts the run from there and moves back onto the line as it
-- goes; else it creeps to the setup point first. It faces that angle, then
-- drives in at full speed and brakes so it stops on the standoff. It fires
-- on any tick a shell from where it is and where it faces would hit the
-- pill with nothing in the way, also while it moves. It never fires when
-- the shell would hit our blocker or anything else first. The take uses
-- this only when the shot is clear from the standoff and from at least
-- PT2_LEEWAY_MIN of the 8 points 32 wu around it; else the old way.
-- false = the old way (KEEL / MAST).
M.PT2_FAST_SETUP = true
-- PT2_FAST_SETUP_UNDO_FRESH: when the fast setup plan fails at the in-range
-- step after the approach went to S, the undo gives the old path an
-- approach point made from the standoff now (the standoff pushed
-- ATTACK_APPROACH_OFFSET further from the pill, attack.lua's own rule). The
-- old undo put back the point saved when the approach began: often pill take
-- v2's hold point for the wall build, which is over by then.
-- 20261205_131558_1_shakedown_bcb bot1 t=13612: the tank at the standoff
-- drove 7 squares south to (140.03,133.07). A bug fix (fast_setup.lua).
-- false = the saved point (KEEL / MAST).
M.PT2_FAST_SETUP_UNDO_FRESH = true
-- PT2_FAST_SETUP_BLOCKED_REPLAN (2026-12-10, g066 bot1 t=42253, Andrew:
-- "fix all 3 problems", problem 1). The standoff point F can sit so close
-- to a solid square (a wall, a live pill: our own cover pill in g066) that
-- the tank's box cannot reach it: g066's so=(126.06,138.33) is 15 wu from
-- the cover pill #2's square. The run then stops off F (err_wu > the run's
-- 12 wu stop tolerance), the shot from there misses, and the old path drove
-- on to F for ever and never fired (PT2_FAST_SETUP_STOP shots=0 ->
-- OLD:miss, then in_range_position while the target shot it, 40 -> 10
-- armour). With this on, that stop counts as a blocked line: the angle is
-- banned and the take plans again (blocked_line_replan, the same counter
-- and limit as the other blocked-line replans). A stop on F that misses
-- still goes the old way. false = the old way (KEEL / MAST).
M.PT2_FAST_SETUP_BLOCKED_REPLAN = true
-- PT2_FAST_SETUP_BODY_FIT (2026-12-10, Andrew: approved follow-up to
-- PT2_FAST_SETUP_BLOCKED_REPLAN). The fast setup plan checks that the
-- tank's body fits at the standoff F (and at the setup point S) before it
-- drives there: the engine's own circle-vs-square test (tank.c
-- tankNudgeBuildings: radius = the tank_hit_radius rule, 112 wu) against
-- buildings, half buildings, live pills and hostile bases. Engine
-- geometry, not a tuning number. F that does not fit: the angle is banned
-- and the take plans again before the drive (PT2_FAST_SETUP_BODY_FIT_REPLAN);
-- S that does not fit: the old way. PT2_FAST_SETUP_BLOCKED_REPLAN stays as
-- the backup. false = no body check (KEEL / MAST).
M.PT2_FAST_SETUP_BODY_FIT = true
-- PT2_FAST_SETUP_BUILDER_SAFE (Andrew, 2026-12-06: "bot kills its own
-- builder from a pill take, sloppy"). 20261205_233341_1_shakedown_oil bot0
-- t=9427: during the fast setup run (substate in_range_position) a pill take
-- v2 background wall sent the builder to (132,131), on pill #15's line to
-- the tank; he was still walking there when #15's shell landed on him (9555).
-- (1) The run's fire asks pt2_attack.builder_fire_hold itself (log what =
-- "fs_fire"), so a held shot is not pressed, counted or logged as fired.
-- (2) builder.lua sends no background wall while fast setup runs
-- (goal._fs): it fires as shoot_pill does, and shoot_pill gets none. Log:
-- PT2_START ... bg_wall=(x,y) fast setup phase=P -> hold. Needs
-- PT2_START_BUILDER_SAFE for (1). false = the old rules (KEEL / MAST).
M.PT2_FAST_SETUP_BUILDER_SAFE = true
-- APPROACH_SKIP_RUNUP_ON_LANE (Nov 20, Andrew: "yes fix it"): the attack_pill
-- approach step drives to a run-up point ATTACK_APPROACH_OFFSET tiles behind
-- the standoff. When the tank is already on the firing lane at the standoff
-- (side offset and distance behind it <= APPROACH_SKIP_RUNUP_LANE_WU, distance
-- past it toward the pill <= APPROACH_SKIP_RUNUP_MAX_PAST_WU), that point is
-- behind it and the tank drove a full circle to reach it. true: once stopped
-- there (speed <= APPROACH_SKIP_RUNUP_STOP_SPEED) it creeps forward to the
-- standoff, or, when past it, fires from where it is if the shot test passes
-- (approach_skip.lua). A bug fix for every bot, no human-ally gate.
-- false = the old way (KEEL / MAST).
M.APPROACH_SKIP_RUNUP_ON_LANE      = true
M.APPROACH_SKIP_RUNUP_LANE_WU      = 128  -- the approach step's own spot tolerance
M.APPROACH_SKIP_RUNUP_MAX_PAST_WU  = 256  -- 1 tile (Nov 22, Andrew: yes)
M.APPROACH_SKIP_RUNUP_STOP_SPEED   = 4    -- the approach step's own SPEED_TOL
-- APPROACH_SKIP_RUNUP_SHIELD_CHECK (Nov 22, Andrew): past the standoff, the
-- run-up skip fires from where the tank is only when the take's own cover
-- test passes there too: pilltake_v2_old.judge at the tank's place with the
-- take's plan (approach_skip.shield_check). A clear shot alone is not
-- enough: one square past the standoff, the pill's ray can go round the
-- blockers. When the test fails, the tank drives back (the old way).
-- No numbers of its own. false = the shot test only (KEEL / MAST).
M.APPROACH_SKIP_RUNUP_SHIELD_CHECK = true
-- APPROACH_AVOID_BLOCKED_TILE (Dec 5 2026, bug fix): the attack_pill approach
-- (setup) point must be on a square a tank can enter. The setup checks
-- test terrain only, and a pill is an object, not terrain.
-- 20261205_155332_1_shakedown_chew bot1 t=11375: the blitz soldier's setup
-- (125.88,113.26) sat on friendly pill #8 at (125,113); the tank pushed into
-- it for ~290 ticks, STUCK_ESCAPE blocked the target pill and the blitz
-- was dropped. true: each approach tick, a point on a blocked square (a live
-- pill of any owner, building, half building, deep sea off a boat, a
-- hostile base a tank cannot drive over) moves at once, and a point the
-- tank cannot centre on moves after 50 ticks with no approach progress
-- while the tank is within 1.5 tiles of it, to the nearest point further
-- back on the same travel line or on the same ring round the pill
-- (approach_nudge.lua, log APPROACH_NUDGE). Up to 3 moves per approach; a
-- pick that finds no point is not counted and waits 50 ticks to retry.
-- false = the old way (KEEL / MAST).
M.APPROACH_AVOID_BLOCKED_TILE = true
-- SHOT_TRACK_OWN_SHELLS_ONLY: shot_tracker.lua keeps one of our shells "in
-- flight" only while a shell that is not a pill's or an enemy's is near
-- where it should be. The old match skipped only enemy shells, so a neutral
-- pill's shell leaving the target pill kept our shell that had just hit
-- that pill in flight for one more tick. On that tick the pill's health had
-- already dropped, so the in-flight count was one too high and the
-- kill-locked swerve started one shell early (Oil Rig carried-pills arena,
-- Nov 18: the pill lived on 1 health for 1500 ticks). A bug fix.
-- false = the old match (KEEL / MAST).
M.SHOT_TRACK_OWN_SHELLS_ONLY = true

-- PF_DANGER_INITIAL_LOAD: copy the threat pill grid into the pathfinder
-- danger grid on the first think tick (normal or manual) even when threat
-- did not rebuild that tick. Brain open and startup mode build the threat
-- grid with no copy, and calm pills never trigger a rebuild later, so the
-- pathfinder routed through pill fire at zero danger cost (diag double take,
-- Nov 18: drove past two pills and lost 20 armour). Andrew's yes (Nov 18).
-- false = the old copy-on-rebuild-only rule. KEEL / MAST: false.
M.PF_DANGER_INITIAL_LOAD = true

-- PT2_HAUL_KEEP_TAKE: while a pill take v2 runs (attack_pill with
-- goal._pt2, any sub), the haul triggers in goals.lua haul_flee_eval stop
-- using the threat.pill_at stamp and the enemy-tank range. The haul fires
-- only when a shell is really coming at our tank (danger.shells_incoming_near
-- hit test) from a pill outside the take chain or from an enemy tank. Chain
-- pill shells are left to fast setup's swerve. The armour trigger
-- (ARMOUR_LOW x level) stays. Diag double take, Nov 18: the 9-square stamp
-- fired take_cover at 8.2 squares, out of real range, and dropped the take.
-- Andrew's yes (Nov 18). false = the old triggers. KEEL / MAST: false.
M.PT2_HAUL_KEEP_TAKE = true
-- PT2_BLOCKER_MARK: a pill a pill take uses as a blocker is marked in use
-- (_in_use) and sent to allies on the pblk verb, from the moment the take is
-- the plan: the current take (v1 or v2), the same chain between its kills
-- and captures, and the best pending double-take plan of pool 6
-- (attack.take_blocker_tiles). Reposition skips a marked pill, and a
-- reposition already under way on it drops while the pill lives (init.lua
-- BLOCKER_YIELD). Owner's yes (Nov 24): "if a bot is using a built pill as a
-- blocker it needs to communicate that". A bug fix, no new number.
-- false = only the attack_pill goal's own scan marks. KEEL / MAST: false.
M.PT2_BLOCKER_MARK = true
-- PT2_REPAIR_BLOCKER_FIRST: before a pill take (v1 or v2, single or double
-- take) fires its first shot, a built friendly or ally pill on a blocker
-- tile of the take with health below the pill maximum is repaired to full
-- first, by the quick repair's own send rules and builder pool row
-- (quick_repair.lua pre_shoot / first_hold). The tank waits in aim at its
-- approach point while the repair goes out; the send may already go during
-- the approach. No wood, no path, a dead builder, a boat, tank or fire
-- risk on the errand, or an ally's repair claim: no wait, the take goes on.
-- A blitz is left alone (its GO is shared). Owner's yes (Nov 24):
-- "repairing the damaged blocker first sounds good". No new number.
-- Log: PT2_BLOCKER_REPAIR ... -> hold:<why> | done | skip:<why>.
-- false = the blocker is only repaired after the kill (QUICK_REPAIR_ON_TAKE).
-- KEEL / MAST: false.
M.PT2_REPAIR_BLOCKER_FIRST = true
-- PT2_REPAIR_NO_PACE (Nov 24, part of the approved P4): while the builder
-- is out on a take's quick blocker repair, the attack_pill tank is not
-- paced to his speed (steering.lua LGM pacing). He walks back to the tank
-- where it is. d2 noc beside_n: the paced approach took aim at t=499, the
-- rule off at t=315. false = old rule (paced). MAST: false.
M.PT2_REPAIR_NO_PACE = true
-- PT2_REPAIR_COVER_FULL (Nov 24, part of the approved P4): before a take's
-- first shot, a damaged friendly pill (health 1 .. 14, so also one under 5)
-- that the builder can repair counts as a blocker at full health (3 walls)
-- in the shield plan (pill_cover.cover_health, quick_repair.repair_full).
-- The take sends the repair, not a wall trip. A wall is planned only when
-- the repair cannot go: no wood, no walk, the builder dead or busy, or
-- first_hold skipped it. d2 noc beside_sw: ally (121,121) hp 9 counted 1
-- wall; bg wall (122,120) went out at t=234 and the builder died at t=349.
-- false = cover at the health now (old rule). MAST: false.
M.PT2_REPAIR_COVER_FULL = true
-- HAUL_KEEP_LGM_KILL: while kill_lgm has an enemy builder target close by
-- with a clear line of sight (pool 13's winner; pathfinder.wall_hp_between
-- == 0), the haul triggers in goals.lua haul_flee_eval stop using the
-- threat.pill_at stamp and the enemy-tank range, as PT2_HAUL_KEEP_TAKE does.
-- The haul fires only for a shell really coming at our tank or low armour
-- (ARMOUR_LOW x level). Close = tank to builder, Euclidean, within
-- HAUL_KEEP_LGM_KILL_TILES_ONE squares with 1 pill aboard, _MANY with more.
-- Play test 20261121_195017_5 bot2 t=42194: 1 pill aboard, our builder
-- dead, armour 40/40, the enemy builder 2.2 squares away in clear sight, no
-- shell coming: the haul chose flee_to_base over kill_lgm. Andrew's yes
-- (Nov 22, "9b-1", both distances his). false = the old triggers.
-- KEEL / MAST: false.
M.HAUL_KEEP_LGM_KILL = true
M.HAUL_KEEP_LGM_KILL_TILES_ONE  = 6   -- squares, 1 pill aboard (Andrew)
M.HAUL_KEEP_LGM_KILL_TILES_MANY = 4   -- squares, 2+ pills aboard (Andrew)
-- HAUL_ONE_PILL_BRAVE (Andrew, 2026-12-04, HELM): with exactly 1 pill aboard
-- and our builder out or dead (haul level 1.0), the ordinary haul triggers in
-- goals.lua haul_flee_eval are braver. The pill stamp fires the haul only
-- when threat.pill_at >= HAUL_ONE_PILL_BRAVE_PILL_AT (not > 0). A shell really
-- coming at the tank (pt2_haul_shell_src) also fires it, but only at armour
-- <= HAUL_ONE_PILL_BRAVE_SHELL_ARMOUR. Tank range and low armour are as before.
-- The PT2_HAUL_KEEP_TAKE and HAUL_KEEP_LGM_KILL branches keep their own rules;
-- 2+ pills aboard is unchanged. Bob's Country Bunker bot1 t=8297: 1 pill
-- aboard, builder farming, armour 40/40, no enemy tank, one calm pill at
-- pill_at=5 behind walls: it dropped a capture and fled to take_cover.
-- Log: HAUL_BRAVE1. false = the old rule (pill_at > 0). KEEL / MAST: false.
M.HAUL_ONE_PILL_BRAVE = true
M.HAUL_ONE_PILL_BRAVE_PILL_AT = 20        -- pill stamp needed to flee with exactly 1 carried pill
M.HAUL_ONE_PILL_BRAVE_SHELL_ARMOUR = 30   -- a real incoming shell fires the flee only at armour <= this
-- HAUL_SHELL_SPLIT (Andrew, 2026-12-05, HELM): the haul's "shell coming at
-- me" test is split in two (goals.lua haul_flee_eval, M.haul_split_earlier).
--   NO BLOCKER: the tank is not protected (not an attack_pill take, or the take
--     is still in an earlier step: select_pill, approach, plan_position,
--     build_walls, ws_prewait/advance/retreat/rebuild, gather_trees, seek_trees,
--     blitz_wait before the blitz GO with no shield). Any real incoming shell
--     fires the haul at any level > 0 and any armour, the take's own target
--     pill included.
--   WITH BLOCKER: past the point of no return (any other step, blitz_wait after
--     GO or behind a built shield). Today's rules: chain pills skipped, and
--     with 1 pill aboard level 1.0 + armour <= HAUL_ONE_PILL_BRAVE_SHELL_ARMOUR.
-- Also: 1 pill aboard with the builder in the tank is level 0.25 (was 0), and
-- a tank with no pill in an earlier take step acts as level 0.25 with ONLY the
-- no-blocker shell trigger (pretend carry). Debug session
-- 20261204_233909_2_helm_vs_mast_bcb bot0 t=26918..27243: blitz_wait before
-- GO, pill #1 shot it from 40 to 25 armour and no haul fired. Log: HAUL_SHELL.
-- false = the old rule. KEEL / MAST: false.
M.HAUL_SHELL_SPLIT = true
-- HAUL_SPLIT_AIM_HOLD_EARLIER (Andrew, 2026-12-05, HELM): attack_pill `aim`
-- counts as an EARLIER step (goals.lua M.haul_split_earlier) while the tank
-- HOLDS in aim: waiting on the anger cool-down gate (anger > 0.65) or on
-- quick_repair.first_hold. attack.lua's aim block marks the hold on the goal
-- (goal._aim_hold + goal._aim_hold_tick); a mark older than 2 ticks or a
-- substate other than aim does not count. Once aim goes on (detree, charge,
-- in_range_position, kill_hardline ...) it is past the point of no return as
-- before. Needs HAUL_SHELL_SPLIT. Debug session 20261205_025622_1_helm_vs_mast_bcb
-- bot1 t=8909..9574: held in aim on anger ~1.0, enemy tank shot it 20->0, no
-- haul. Log: AIM_HOLD. false = the old rule. KEEL / MAST: false.
M.HAUL_SPLIT_AIM_HOLD_EARLIER = true
-- HAUL_AVOID_COVER (Andrew, 2026-12-05, HELM): pills aboard and no builder
-- (haul level 1.0: carry >= 1 and our builder DEAD or MOVING) = stay in our
-- own influence territory and out of pill fire (haul_avoid.lua).
--   Goal reject: a candidate goal whose target square or route square is in
--     the fire of a live hostile/neutral pill (Euclidean <= PILL_FIRE_RANGE,
--     clear shell line) or on enemy ground (cpf.influence_at < 0) is
--     rejected. Exempt: refuel_at_base, flee_to_base, take_cover,
--     place_pill_strategic, rescue_lgm, defend_pill, kill_lgm, wait_for_lgm,
--     kill_me_wait, attack_pill (pill take keeps its own haul rules),
--     goto_tile, flee_pill, escape_water, and a chat order.
--   Flee base: at any haul level > 0 the flee goes to the friendly base whose
--     route has the fewest enemy-ground squares + covering pills (tie: lower
--     path cost); the current flee base is kept unless another is strictly
--     better.
-- Debug session 20261205_202031_1_shakedown_chew bot0 t=4997..7199: 2 pills
-- aboard, builder dead, it chose capture_base@143,126 under pills 4/5/6, was
-- shot, then fled on a route through enemy ground and died with both pills.
-- Logs: HAUL_AVOID_COVER, HAUL_FLEE_BASE. false = the old rule.
-- KEEL / MAST: false.
M.HAUL_AVOID_COVER = true
-- HAUL_FLEE_REFUEL_STICKY (2026-12-06): pills aboard and the builder out on a
-- job (alive, LGM_MOVING). The haul flee goes to the base the current
-- refuel_at_base goal already drives to, and keeps that base while the flee
-- goal holds. It does not re-choose by HAUL_AVOID_COVER route score
-- (haul_avoid.lua M.flee_pick). A dead builder keeps the route-score pick.
-- Why: with the builder in the tank the refuel scorer picks the base; with
-- the builder out the haul flee picks it. The two disagreed, and every short
-- builder job flipped the plan. Debug session
-- 20261206_014555_1_shakedown_bcb bot0 t=18300..19181: 1 pill aboard,
-- refuel_at_base #14 (118,114) won with the builder in; a tree repair job sent
-- the builder out 5 ticks later; the haul flee then picked #15 (116,141),
-- under the fire of pill #1. It flipped 8 times, never left, armour 10 -> 0.
-- Log: HAUL_FLEE_BASE "sticky". false = the old pick. KEEL / MAST: false.
M.HAUL_FLEE_REFUEL_STICKY = true
-- HAUL_LOW_TREES_NO_ENGAGE (Andrew, 2026-12-06, HELM): "engaging without
-- enough trees to panic build is stupid choice". A pill aboard, fewer trees
-- than one pill place (PILL_PLACE_TREE_COST) and a visible enemy tank within
-- the panic build range (OFF_BUILD_THREAT_RANGE, Euclidean squares) =
--   * the haul fires (goals.lua haul_flee_eval, level at least 0.25):
--     take_cover bids its haul floor and the flee is injected;
--   * every attack_tank pool row is rejected (a human's order is kept);
--   * the haul take_cover row and the flee_to_base row enter with no switch
--     and no commitment (hyst=none:low_trees; history still applies).
-- With PILL_PLACE_TREE_COST trees or more nothing changes. Debug session
-- 20261206_140605_1_shakedown_chew bot1 t=20447: carry 1, trees 3, tank #2 at
-- 5.3; attack_tank 61.3 beat the haul take_cover 122.7 (base 10 + switch 30 +
-- commitment 75 + history); the in-combat guard drop then set place_pill and
-- the place gate refused it (trees 3/4). Log: HAUL_LOW_TREES. false = the
-- old rule. KEEL / MAST: false.
M.HAUL_LOW_TREES_NO_ENGAGE = true
-- HAUL_FLEE_HOLD_TICKS (Andrew, 2026-12-07, HELM): when a haul trigger fires
-- the CRITICAL flee_to_base injection (goals.lua M.haul_flee_hold), the flee
-- stays injected for this many brain ticks after the trigger ends (150 brain
-- ticks = 3 s). It holds only while pills are aboard (haul level > 0), not in
-- a pretend carry and not in a "KILL ME". A hold tick does not restart the
-- count; only a new real trigger does. Carry 0 or the knob at 0 ends the hold.
-- Only the flee injection uses the hold: take_cover and every other reader of
-- the haul trigger are unchanged. Why: the shell trigger (HAUL_SHELL_SPLIT
-- no blocker) is true only while a shell is in flight at us. Debug session
-- g05 bot1 t=116832..116997: 1 pill aboard, builder in tank; a pill shell
-- injected the flee; at the timer replan 116897 no shell was in flight (last
-- hit 35 ticks before), no flee row was injected and capture_base beside an
-- enemy pill won. Each later hit injected the flee again, but it lost on
-- switch penalty + commitment. Log: HAUL_FLEE_HOLD. 0 = the old rule (no
-- hold). KEEL / MAST: 0.
M.HAUL_FLEE_HOLD_TICKS = 150
-- KILL_LGM_STUCK / HAUL_STUCK_UNDER_FIRE / KILL_LGM_LOS_BASES (Andrew,
-- 2026-12-05, HELM). Debug session 20261205_213607_4_shakedown_bcb bot1
-- t=85498..85640: 2 pills aboard, builder in tank, kill_lgm on a builder 3
-- squares south with a hostile base square between. kill_lgm priced it "LOS"
-- (pathfinder.wall_hp_between ignores bases), steering halted in range, the
-- fire gate saw the base block the shell and held fire. It sat on one square
-- 85 ticks, never fired, pill #3 shot it 20 -> 0, the 2 pills were lost.
-- Shared tracker (haul_avoid.lua M.tick, every think): "still" = the tank
-- has not moved HA.STILL_MOVE_WU (24, steering STUCK_MOVE_WU) from its anchor;
-- "fired" = shells went down; damage = state._last_damage_tick (armour down).
-- KILL_LGM_STUCK: while kill_lgm is the goal, no progress (tank moved, shell
-- fired, or the target builder STILL_MOVE_WU closer than its best) for
-- KILL_LGM_STUCK_TICKS, or STUCK_UNDER_FIRE_TICKS when damage came within
-- STUCK_UNDER_FIRE_TICKS = drop kill_lgm, block that builder for
-- KILL_LGM_STUCK_BLOCK_TICKS (refresh_kill_lgm skips him) and force a
-- replan. Any carry. Log: KILL_LGM_STUCK.
-- HAUL_STUCK_UNDER_FIRE: carry >= 1, damage within STUCK_UNDER_FIRE_TICKS,
-- still and no shell fired for STUCK_UNDER_FIRE_TICKS = haul level 1.0 and
-- triggered (goals.lua haul_flee_eval), a forced replan, and a kill_lgm goal
-- is dropped as above. Log: HAUL_STUCK_FIRE.
-- KILL_LGM_LOS_BASES: kill_lgm's LOS test (refresh_kill_lgm LOS branch and
-- standoff scan, steering's in-range halt, HAUL_KEEP_LGM_KILL) also counts a
-- base square that stops our shell (U.base_tile_stops_tank_shell, the fire
-- gate's rule). Blocked in range = drive to a standoff square, not halt.
-- false = the old rules. KEEL / MAST: false.
M.KILL_LGM_STUCK = true
M.HAUL_STUCK_UNDER_FIRE = true
M.KILL_LGM_LOS_BASES = true
M.KILL_LGM_STUCK_TICKS = 100        -- approved Dec 6 (= steering STUCK_TICKS); 6,000 ticks = 1 min
M.STUCK_UNDER_FIRE_TICKS = 40       -- approved Dec 6
M.KILL_LGM_STUCK_BLOCK_TICKS = 300  -- approved Dec 6
-- BUILDER_ENEMY_TANK_KEEPOUT (Andrew, 2026-12-06, HELM): "bots send out the
-- builder right close by to an enemy tank, too aggressive". The builder is
-- not sent on a trip (placement, builder pool jobs, every builder.decide
-- send) when a visible enemy tank is within the keep-out radius (Euclidean
-- squares; Andrew Dec 6, was Chebyshev) of the trip's target square or
-- of the straight walk from our tank's square to it; a placement scan square within the radius is not a
-- candidate. Radius per enemy: BOT for a player_bots slot, HUMAN otherwise.
-- Exempt: a player's own place order (goal pill_place) and the emergency
-- drop beside our tank (goal._place_forced: offensive_build / panic). No
-- recall: a player brain cannot call the builder back. Debug session
-- 20261205_233341_1_shakedown_oil bot0 t=4788: placement 2-3 squares from
-- enemy tank p3, builder died at 4955, pill fell neutral on the spot.
-- Module builder_keepout.lua. Log: BUILDER_KEEPOUT. false = the old rule.
-- KEEL / MAST: false.
M.BUILDER_ENEMY_TANK_KEEPOUT = true
M.BUILDER_ENEMY_BOT_KEEPOUT_TILES = 6    -- Andrew 2026-12-06
M.BUILDER_ENEMY_HUMAN_KEEPOUT_TILES = 6  -- Andrew 2026-12-06 (may go lower later)
-- BUILDER_TRIP_LIMIT (Andrew, 2026-12-07, HELM): limit how far the builder
-- is sent when a visible enemy tank could drive into gun range of his walk.
-- Walk S = our tank -> the target square's centre, length L (tiles,
-- Euclidean). d_min = the smallest distance from a visible enemy tank to S.
-- Cover: our / allied live pills at P (the point of S nearest that enemy)
-- within COVER_DEG of the direction P->enemy and closer to P than the enemy;
-- d_eff = d_min + COVER_TILES * min(n, COVER_MAX). L_max = max(MIN_TILES,
-- SLOPE * (d_eff - GUN_TILES) + OFFSET); d_eff >= FREE_TILES = no limit.
-- Refuse when L > L_max. (Enemy on grass 12 wu/tick, man 16 wu/tick, gun
-- range 7 tiles: the trip must end before the enemy can get within 7 of
-- it.) Runs inside builder_keepout.lua with the keep-out (same call sites,
-- same exemptions; both must pass). Log: BUILDER_TRIP_LIMIT.
-- KEEL / MAST: false.
M.BUILDER_TRIP_LIMIT = true            -- Andrew 2026-12-07
M.BUILDER_TRIP_MIN_TILES = 2           -- Andrew 2026-12-07: shortest walk always allowed
M.BUILDER_TRIP_SLOPE = 0.67            -- Andrew 2026-12-07: walk tiles per tile of d_eff past gun range
M.BUILDER_TRIP_GUN_TILES = 7           -- Andrew 2026-12-07: tank gun range
M.BUILDER_TRIP_OFFSET = 0.16           -- Andrew 2026-12-07
M.BUILDER_TRIP_FREE_TILES = 23         -- Andrew 2026-12-07: d_eff at or past this = no limit
M.BUILDER_TRIP_COVER_TILES = 3         -- Andrew 2026-12-07: d_eff bonus per covering pill
M.BUILDER_TRIP_COVER_MAX = 2           -- Andrew 2026-12-07: covering pills counted at most
M.BUILDER_TRIP_COVER_DEG = 30          -- Andrew 2026-12-07: max angle at P between P->enemy and P->pill
-- BUILDER_TRIP_ALL_ENEMIES (Andrew, 2026-12-08, HELM): true = L_max for
-- EVERY visible enemy tank (each with its own P, d, cover, d_eff) and the
-- smallest (strictest) counts; the log names that enemy. false = only the
-- enemy nearest the walk (the 2026-12-07 rule). KEEL / MAST: false.
M.BUILDER_TRIP_ALL_ENEMIES = true      -- Andrew 2026-12-08
-- BUILDER_TRIP_REPAIR_BONUS_TILES (Andrew, 2026-12-08): a pill repair (the
-- builder pool's topup row: our or an allied damaged, live pill) may walk
-- this many tiles more than L_max (the strictest enemy's with
-- BUILDER_TRIP_ALL_ENEMIES); no limit stays no limit. Not for a rebuild of
-- a dead pill, walls, farming or placements. Under BUILDER_TRIP_LIMIT (no
-- knob of its own). Log: bonus= on the BUILDER_TRIP_LIMIT line.
M.BUILDER_TRIP_REPAIR_BONUS_TILES = 3  -- Andrew 2026-12-08
-- BUILDER_TRIP_RACE (Andrew, 2026-12-10, HELM): replaces the d_min / d_eff
-- formula above (and the repair bonus) under BUILDER_TRIP_LIMIT; the 6-tile
-- keep-out and the 11-tile leash stay. The builder's trip (walk out at the
-- engine man speeds, lgm_build_ticks on the target, walk back) is raced
-- against each visible enemy tank driving its A* path to the target at the
-- engine tank speeds. A trip tile is danger when, at the builder's tick
-- there, the enemy is within BUILDER_TRIP_GUN_TILES with a clear shot
-- (steering.shot_path_clear). danger = danger tiles / trip tiles, worst
-- enemy; send when danger <= MAX_DANGER. Push-back: our shells in flight
-- (our / allied tanks', our / allied pills') passing within PUSH_NEAR_TILES
-- of an enemy tank's centre push it along their averaged direction by
-- min(PUSH_MAX, PUSH_PER_SHELL x shells) tiles before its A*. Case g066
-- (20261210_051927_4_helm100d_g066) bot1 t=42891, pill #13 top-up refused.
-- Module builder_keepout.lua. Log: BUILDER_TRIP_RACE. KEEL / MAST: false.
M.BUILDER_TRIP_RACE = true                -- Andrew 2026-12-10
M.BUILDER_TRIP_RACE_MAX_DANGER = 0.50     -- Andrew 2026-12-10: knob, may be tuned
M.BUILDER_TRIP_PUSH_NEAR_TILES = 1        -- Andrew 2026-12-10: shell path within this of the enemy's centre
M.BUILDER_TRIP_PUSH_MAX = 2               -- Andrew 2026-12-10: tiles (4+ shells)
M.BUILDER_TRIP_PUSH_PER_SHELL = 0.5       -- Andrew 2026-12-10: tiles per shell
-- BUILDER_TRIP_RACE_FAST (Andrew, 2026-12-10, HELM): CPU cuts for the race,
-- see builder_keepout.lua race.far / race.drive_cache. Skip an enemy that
-- cannot reach gun range of any trip tile in time at the top C.MAP_SPEED
-- (exact); trace its drive only to the trip's last tick; keep each
-- (enemy, target, our square) pushed start and drive for CACHE_TICKS brain
-- ticks (50 = 1 s), the danger count reruns each call. Off = the race as
-- before. KEEL / MAST: false.
-- FAST also runs the enemy's drive as ONE C A* (cpf_cost_to with a cost cap
-- from the trip's last tick and the enemy view: our green pills and live
-- neutral pills give danger, pills we see as red give none, no mine penalty,
-- no overlay). The enemy-view danger is a local ENEMY_GRID x ENEMY_GRID
-- window centred on the trip target (0 outside it), built once per race
-- evaluation and kept with the drive cache.
M.BUILDER_TRIP_RACE_FAST = true           -- Andrew 2026-12-10
M.BUILDER_TRIP_RACE_CACHE_TICKS = 50      -- Andrew 2026-12-10: 1 s (brain 3,000 = 1 min)
M.BUILDER_TRIP_RACE_ENEMY_GRID = 15       -- Andrew 2026-12-10: squares per side
-- BUILDER_TRIP_RACE_REACH (Andrew, 2026-12-10, HELM): the race's worst case
-- (the enemy drives only to shoot the builder) in place of one A* path to
-- the target. The builder's square every SAMPLE_TICKS brain ticks along
-- the trip, plus the build square; per enemy ONE C flood (cpf_reach_flood)
-- from its pushed start: every square it reaches by the trip's last tick,
-- with the arrival tick (enemy view; danger adds cost, never closes a
-- square). A sample is danger when a square reached by the sample's tick
-- is within BUILDER_TRIP_GUN_TILES of it with a clear shot. danger =
-- danger samples / samples, worst enemy; send when <= MAX_DANGER. The
-- enemy-view danger is the union of ENEMY_GRID windows centred on each
-- enemy start and each sample square (0 outside; still searched). Kept
-- in the CACHE_TICKS drive cache. Module builder_keepout.lua
-- (race.eval_reach). Log: BUILDER_TRIP_RACE_REACH (debug). Off = the A*
-- race (FAST or the full one). KEEL / MAST: false.
M.BUILDER_TRIP_RACE_REACH = true          -- Andrew 2026-12-10
M.BUILDER_TRIP_RACE_SAMPLE_TICKS = 50     -- Andrew 2026-12-10: 1 s (brain 3,000 = 1 min)
-- TRIP_RACE_REACH_TIME_ORDER (Fable review round 7, finding 6). The
-- BUILDER_TRIP_RACE_REACH flood ordered its squares by enemy-view cost but
-- cut them by drive time: a square closed on its cheapest path, and a
-- faster path with more cost was lost, so the race could think an enemy
-- needs more time than it does. true => the flood is ordered by drive time
-- (brainPathfinderReachFlood time_order): each tick is the enemy's fastest
-- drive and every square it can reach by the trip's last tick is listed.
-- The enemy-view danger no longer steers the flood (it never closed a
-- square). No new numbers. false => ordered by cost (the old flood).
-- PRESETS.mast and PRESETS.keel = false.
M.TRIP_RACE_REACH_TIME_ORDER = true
-- TRIP_RACE_OWNER_AGREE (Fable review round 7, finding 12). The enemy-view
-- danger window (race.enemy_window) and the "our shell" test
-- (race.enemies, the pill a shell came from) read pill owners two ways:
-- the window took every pill with armour, carried ones too, and only
-- "friendly"/"neutral" as danger; the shell test took only pills on the
-- ground and also "allied". true => the window uses the shell test's rule:
-- a pill carried in a tank (in_tank) is skipped (it does not fire and does
-- not shield), and "allied" counts as ours. Neutral pills stay danger to
-- the enemy. No new numbers. false => the old window. PRESETS.mast and
-- PRESETS.keel = false.
M.TRIP_RACE_OWNER_AGREE = true
-- BUILDER_TRIP_RACE_MEMORY (Andrew, 2026-12-13, HELM): the race also counts
-- an enemy tank not in view now but last seen within MEMORY_TICKS brain
-- ticks, at its last-seen square (state._btr_seen, one entry per player
-- number, fed each tick by perception and by the race; older entries are
-- dropped). A tank in view now uses its current position (no double
-- count). Only the race (M.trip) uses it: the 6-tile keep-out and the
-- placement scan still see only tanks in view. Module builder_keepout.lua
-- (race_list). Log: mem_seen_t= mem_at=(x,y) on BUILDER_TRIP_RACE when a
-- remembered tank sets the verdict. Off = tanks in view only. KEEL / MAST:
-- false.
M.BUILDER_TRIP_RACE_MEMORY = true         -- Andrew 2026-12-13
M.BUILDER_TRIP_RACE_MEMORY_TICKS = 100    -- Andrew 2026-12-13: 2 s (brain 3,000 = 1 min)
-- PT2_AIM_COOL_BY_BLOCKERS (Andrew, 2026-12-05, HELM): standing blockers of
-- THIS take cut the aim block's anger cool-down wait (attack.lua
-- M.aim_cool_hold / M.aim_cool_points). points = AIM_COOL_WALL_POINTS per
-- standing wall (building / half building) + AIM_COOL_PILL_POINTS per live
-- friendly / allied pill on the take's blocker squares (the shield scan's
-- chosen aim and the wall build queue), counted each tick. frac = min(1,
-- points / AIM_COOL_FULL_POINTS); the hold opens when anger <= 0.65 +
-- (start - 0.65) * frac, start = pill anger when the hold began. 15+ points =
-- no anger wait. The quick_repair first_hold wait does not change. Debug
-- session 20261205_025622_1_helm_vs_mast_bcb bot1: held 665 ticks behind a
-- built blocker pill on a 3-hp pill, killed by a tank. Log: AIM_COOL.
-- false = the old 0.65 gate. KEEL / MAST: false.
M.PT2_AIM_COOL_BY_BLOCKERS = true
-- SHIELD_SLOT_FIXES (Andrew, 2026-12-05, HELM): three fixes for a take's
-- shield / blocker slots. (1) A base square is not a slot: the brain map
-- holds a base as T_ROAD, so the terrain tests passed it, and the engine
-- refuses a build there (attack_shield.lua score_aim, gh_shield scan_c arg
-- 31, pilltake_v2_old.world_inp inp.buildable and gh_pt2_v2.c buildable,
-- attack.lua build_walls queue). (2) builder.lua: the wall dispatch never
-- sends the builder to a base square (log BUILDER_WALL_SKIP why=base, once
-- per square). (3) builder.lua: a carried pill for the take's own
-- wall_shield slot is not stopped by our own blitz line (the line from our
-- spot to the target pill); ally lines still count. Debug session
-- 20261205_025622_1_helm_vs_mast_bcb bot1 t=12164..12415: slot (102,131)
-- was our base, 250 ticks of BUILD dispatches, then replan. false = the old
-- rules. KEEL / MAST: false.
M.SHIELD_SLOT_FIXES = true
-- BASE_SHIELD_REFUEL_KIND_FIX (2026-12-05, HELM): the proactive base
-- shield (goals.lua: refuel_at_base won and the tank is on the base, a calm
-- pill in range) set goal.base_shield and the wall square, but builder.lua
-- set_mode only took base_shield mode for goal kind "none". The goal kind is
-- "refuel_at_base", so the wall was never built. Debug session
-- 20261205_131558_1_shakedown_bcb player0: pick=base_shield every tick from
-- brain tick 2400 (wall (116,140) vs pill (117,135), anger 0, dist 7); the
-- tank sat on the base with the builder home and 6 trees for about 150 brain
-- ticks, then a shell landed (armour 40 -> 35). true: set_mode also takes
-- refuel_at_base, when we have BASE_SHIELD_BUILD_COST trees and the tank
-- keeps a square to drive off the base with the wall up (log
-- BASE_SHIELD_NO_EXIT once per wall square). false = the old gate (the
-- proactive wall never goes up). KEEL / MAST: false.
M.BASE_SHIELD_REFUEL_KIND_FIX = true
-- BASE_SHIELD_ANY_GOAL (2026-12-06): the base shield wall also goes up when
-- the tank sits on a friendly base pad under flee_to_base (the pad is that
-- goal's base) or under refuel_at_base (any friendly pad, also when the goal
-- names a different base). builder.lua set_mode checks this each tick, with
-- the same pill rules as the goals.lua shield (pill BASE_SHIELD_MIN_DIST+
-- away; calm, or firing from 4+ tiles), BASE_SHIELD_BUILD_COST trees and a
-- way off the pad. decide()'s took-damage shield also takes flee_to_base.
-- Debug session 20261206_014555_1_shakedown_bcb bot0: from tick 18300 to
-- 19181 the tank sat on base #15 (116,141) in the fire of pill #1
-- (117,135), armour 10 -> 0, with 16-22 trees, while the goal flipped
-- between flee_to_base #15 and refuel_at_base #14 (118,114). The wall
-- (116,140) went up only when refuel_at_base #15 won at 19181. Log
-- BASE_SHIELD_ANY_GOAL when it arms. false = the old rules (refuel_at_base
-- on its own base, at a replan only). KEEL / MAST: false.
M.BASE_SHIELD_ANY_GOAL = true
-- BASE_SHIELD_CLOSE_PILL (2026-12-06): the BASE_SHIELD_ANY_GOAL wall also
-- goes up against a pill closer than BASE_SHIELD_MIN_DIST, or a firing pill
-- 3 away, when walls on squares next to the pad stop its shells to the
-- whole pad. builder.lua base_shield_close_plan works this out with the
-- engine's own shell walk to 25 points on the pad, and plans the fewest
-- walls (one or two, each BASE_SHIELD_BUILD_COST trees). No plan (a pill
-- next to the pad, or on a pad corner): no wall, BASE_SHIELD_CLOSE_SKIP
-- logged. Log BASE_SHIELD_CLOSE when it arms. Debug session
-- 20261206_014555_1_shakedown_bcb bot1: refuel_at_base #12 (102,131),
-- pill #15 (101,132) on the pad corner, 8 trees, no wall; dead at 2410.
-- Needs BASE_SHIELD_ANY_GOAL. false = the old pill rules. KEEL / MAST: false.
M.BASE_SHIELD_CLOSE_PILL = true
-- BASE_SHIELD_CLOSE_PARK (2026-12-06): when no BASE_SHIELD_CLOSE_PILL wall
-- plan stops the shell to every park point on the pad, take the fewest
-- walls (none, one, else two) that stop it to some points, and park the
-- tank on the stopped point with the most stopped points around it on the
-- 5x5 grid. The tank parks there under refuel_at_base and flee_to_base on
-- that pad (steering.lua refuel_park_target) while the plan is live. Log
-- BASE_SHIELD_CLOSE_PARK. Debug session 20261206_014555_1_shakedown_bcb
-- bot1: pad #12 (102,131), pill #15 (101,132) on the pad corner; both corner
-- walls left 7 of 25 points open, so no wall went up; dead at 2410. Andrew:
-- build a wall in the open corner and park so the pill hits the wall.
-- Needs BASE_SHIELD_CLOSE_PILL. false = the old rule (no wall, no park).
-- KEEL / MAST: false.
M.BASE_SHIELD_CLOSE_PARK = true
-- BASE_SHIELD_SUSTAIN (2026-12-06): keep the base shield up for the whole
-- refuel. Andrew: "It should sustain a recharge while grabbing trees as
-- needed and rebuilding the wall to charge longer" and "without losing
-- builder". Debug session 20261206_014555_1_shakedown_bcb. While the tank
-- refuels (or fled) on a friendly pad behind a planned shield wall, the
-- builder repairs a half wall (BASE_SHIELD_REPAIR_COST tree) and rebuilds a
-- wall that is rubble or gone (BASE_SHIELD_BUILD_COST). When trees are under
-- the cost of every planned wall, he harvests the nearest safe forest
-- (radius and tries as the gather: LGM_DEPLOY_DIST_REFUEL, LGM_GATHER_RETRIES;
-- never a forest next to the pad, since it can shield the pad). No forest
-- he may harvest: no harvest and no park hold for it (the old rule).
-- Safe: no forest square or straight walk square on a hostile pill's shell
-- line to the tank (that line ends at a standing wall), no enemy tank
-- keep-out (BUILDER_ENEMY_TANK_KEEPOUT), and no pill shell, in the air or
-- fired later at the tank, lands on him on the trip (the take's builder trip
-- model, pt2_attack.builder_trip_hit; a wall counts as up from the tick he
-- reaches it). No safe trip: he waits in the tank and the tank keeps
-- refuelling on its park point. Log BASE_SHIELD_SUSTAIN (build, repair,
-- rebuild, farm, farm_return, hold, give_up). false = the old rules (no
-- repair of a half wall, no harvest for the shield). KEEL / MAST: false.
M.BASE_SHIELD_SUSTAIN = true
-- BASE_SHIELD_V2_PLAN (2026-12-06): the base shield plan, second version
-- (base_shield_v2.lua M.plan). Andrew allowed behaviour changes here, with
-- one hard rule: never lose the builder, and "we'll always need just one
-- square beside the tank". For every pill threat, at any distance and
-- anger, it picks the park point first (one of the 25 pad grid points),
-- then at most one new wall: the pad neighbour square that point's shell
-- ray crosses. The park point and its in-grid neighbours (up to 8) must be
-- covered: out of range (centre distance > pill range, util.c:316), a shell
-- that misses, or a wall on the ray. No such point: the most covered
-- neighbours. Tie-breaks: no new wall (out of range first, then a standing
-- ring wall reused); no forest wall (weak cover: harvest, then build); the
-- wall not on another hostile pill's ray; shortest builder walk (gt);
-- nearest the grid centre. The wall keeps the tank a way off the pad.
-- The pill's start gate (BASE_SHIELD_ANGRY_SKIP) needs BASE_SHIELD_V2_STAY. Only with the engine-exact shell
-- walk (SHOT_SIM_ENGINE_EXACT). The park point stays live while the builder
-- is out, and no harvest may cut its cover forest. No one-wall plan: the old
-- rules. Log BASE_SHIELD_CLOSE_PARK (walls = every wall square counted),
-- BASE_SHIELD_V2_SKIP. false = the old rules. KEEL / MAST: false.
M.BASE_SHIELD_V2_PLAN = true
-- BASE_SHIELD_V2_SCHED (2026-12-06): the sustain loop's builder schedule
-- (builder.lua M.bsv2_sustain, base_shield_v2.lua track / gate / farm_ok).
-- Needs BASE_SHIELD_SUSTAIN. Hits per wall square (kept across a replan),
-- the pill interval measured from its last two fires (it overrides the
-- anger model, also in the trip check), repair after hit
-- BSV2_REPAIR_AT_HITS or of a half wall with an unknown count, the step-on
-- 1-2 gt after a landing, the depth wall, the first build the tick after a
-- shell lands on the tank, the tree reserve and one harvest trip. A held
-- send keeps the builder in the tank (the recall). Log BASE_SHIELD_V2 (land).
-- false = the BASE_SHIELD_SUSTAIN rules. KEEL / MAST: false.
M.BASE_SHIELD_V2_SCHED = true
-- BSV2_WATER_WALL (2026-12-11, Andrew: "water should get road then
-- blockers"). base_shield_v2.square_class: a swamp square takes a wall
-- ("can"; the engine builds a wall on swamp, lgm.c), and a river square is
-- "river": the builder lays a road on it first (BUILDMODE_ROAD,
-- ROAD_BUILD_TERRAIN[T_RIVER] trees), then the wall (a wall order on a
-- river builds a boat, so never a wall order there). The plan ranks a river
-- square with a forest square (extra work); the tree need counts the road
-- (refuel_fire_fallback shield_verdict, goals.lua refuel_unshieldable,
-- which uses square_class too). Only the v2 plan builds on a river; the
-- close plan (bsc_order_plan) and the side square still skip it.
-- false = the old rule: river and swamp take no wall. KEEL / MAST: false.
M.BSV2_WATER_WALL = true
-- BASE_SHIELD_V2_STAY (2026-12-06): stay or leave the shielded pad
-- (base_shield_v2.lua M.verdict), and no shot at the shield pill while the
-- sustain loop runs (M.hold_fire). Leave = the base is blocked for refuel
-- for BSV2_LEAVE_HOLD_GT (util.set_blocked). Leave when: an enemy tank within
-- TANK_COMBAT_ENGAGE_RANGE with a clear line; base armour under
-- BSV2_BASE_GIVE_MIN with tank armour not full; interval under BSV2_LEAVE_IV;
-- the last wall hit due with no repair possible; exposed and the hostile
-- fire rate is at least one shell per base give (BSV2_BASE_GIVE_GT), or the
-- base cannot cover the expected hits. Builder dead: stay for the shield's
-- hits left x interval. No pill-take handover bonus (only a proposal).
-- Log BASE_SHIELD_V2_LEAVE, BASE_SHIELD_V2_HOLD_FIRE. false = the old rules.
-- KEEL / MAST: false.
M.BASE_SHIELD_V2_STAY = true
-- BASE_SHIELD_PILL_AT_PAD (2026-12-10, debug session
-- 20261209_235434_3_helm100c_g016 bot0 15.5-15.8 min, base #10): the
-- shield ends pill_gone only when its pill is dead, not hostile/neutral, in
-- a tank, or out of PILL_RANGE_MAP of the PAD (world pill table). Before,
-- it read the tank-range perception list: each hit pushed the tank 1 tile
-- west, the pill dropped off at 10 steps, and the shield restarted on
-- every hit. false = the old test. KEEL / MAST: false.
M.BASE_SHIELD_PILL_AT_PAD = true
-- PILL_THREATS_EUCLID (2026-12-11, Andrew approved "don't use manhattan";
-- g08, pad (143,115), MAST pill #1 at (138,110)): perception's pill_threats
-- list (and nearest_hostile_pill) measure straight-line distance for the
-- PILL_RANGE_MAP test and the stored dist. Manhattan made the (5,5)
-- diagonal pill 10 (true 7.07, inside its fire range 8), so it was left
-- out; the base shield reads only this list, planned no wall, and the
-- carrier died on the pad. threat.lua already uses the Euclidean disk.
-- The BASE_SHIELD_PILL_AT_PAD pad test follows this knob too, so the
-- shield does not end pill_gone for the pill the pick just took.
-- false = the old Manhattan test. KEEL / MAST: false.
M.PILL_THREATS_EUCLID = true
-- RANGE_EUCLID (2026-12-11, Andrew: switch the Manhattan range tests to
-- straight-line distance; "don't use manhattan"). Shells, tanks and
-- builders move at any angle, so U.rdist measures straight-line distance
-- for every range cut, search radius, score distance and travel estimate
-- that used U.mdist (or a hand-written |dx|+|dy|, or max(|dx|,|dy|)).
-- Neighbour tests (<= 1, == 1), side-square-only tests and 4-way square
-- walks keep Manhattan. The limit values are unchanged. false = the old
-- Manhattan / Chebyshev measure. KEEL / MAST: false. Kept on purpose:
-- tank line-path step counts (exact for a line walk), the ORDER near-dead
-- radius (orders are off), the kill-LGM standoff diamond (spot layout, not
-- a range), place_line's square-scan test (exact for a square box).
M.RANGE_EUCLID = true
-- BASE_SHIELD_PICK_ORDER (2026-12-11, Andrew approved): the base shield's
-- fallback rules (used when the v2 plan has none) pick their walls in the
-- v2 order. Both the far-pill side wall and the close-pill plan rank the
-- wall choices: a safe park spot first (all its pad neighbours covered),
-- then more covered pad points, then no forest square, then the shorter
-- builder walk (engine speeds: road and grass the same). So a 45 degree
-- pill gets the diagonal wall when it covers more, and a side wall wins
-- a tie. Both rules also give the tank a park spot on the covered part of
-- the pad (the BASE_SHIELD_CLOSE_PARK park point). Two walls only when no
-- single wall gives a safe spot. builder.lua bsc_order_plan. No new
-- numbers. false = the old picks (side square; first full-cover wall).
-- KEEL / MAST: false.
M.BASE_SHIELD_PICK_ORDER = true
-- REFUEL_FIRE_FALLBACK (2026-12-11, Andrew approved): pill fire during a
-- refuel. On the pad, when a pill hits the tank (or reaches the pad as the
-- tank arrives), the refuel waits for the base shield; it leaves the pad
-- (blocks that base and picks again) only when no shield is possible: the
-- builder is dead, there are no trees for the wall and no forest to cut,
-- or a pill hit us and the shield finds no wall to build. On the way, when
-- a pill hits the tank, or the new route runs through a pill's fire range
-- (PILL_FIRE_RANGE), the refuel picks again if another base has a route
-- with fewer pills on it. No new numbers. refuel_fire_fallback.lua.
-- false = the old refuel (no abort, no re-pick). KEEL / MAST: false.
M.REFUEL_FIRE_FALLBACK = true
-- REFUEL_FIRE_PAD_TIE (2026-12-11, Andrew ordered the fix). With
-- REFUEL_FIRE_FALLBACK, a pad hit counted only when perception named the
-- fire source, and it names only a pill with anger over 0.3; the anger
-- rises only when that pill takes damage. A calm pill that nobody had shot
-- hit the tank on the pad 6 times (armour 25 -> 1) with no abort and no
-- shield (ex13 repro case B: the base shield had no plan). true => on the
-- pad, a hit with no named source is tied to the pill that reaches the pad
-- (the arrival reach test, nearest pill), so the abort / shield verdict
-- runs. No new numbers. false => only a named source counts (old rule).
-- KEEL / MAST: false.
M.REFUEL_FIRE_PAD_TIE = true
-- REFUEL_REJECT_UNSHIELDABLE (2026-12-11, Andrew: "With no builder, unless
-- there are natural blockers, it should reject refuel on such a base." and
-- "if we know we can't use blockers let's reject that base"). A refuel
-- base is rejected when a live hostile/neutral pill shoots its pad (within
-- PILL_FIRE_RANGE + REFUEL_PAD_TANK_OFFSET, with no wall or half wall in
-- the shell line: a standing wall there is a natural blocker) and no
-- blocker can stop it: our builder is dead (LGM_DEAD; a pad a pill hit us
-- on while he was dead counts too; lifts when he is back), or no square
-- beside the pad on the pill's side can take a wall (engine build rules:
-- no boat, deep sea, pill or base; river takes a road, then the wall), or
-- fewer trees than the walls need (BASE_SHIELD_BUILD_COST each, plus the
-- river road ROAD_BUILD_TERRAIN[T_RIVER]) and no forest to harvest. Also:
-- base_shield_pick's last-resort side square is never a pill, base or
-- boat square. Old rule: the tank drove to the pad, aborted there
-- (REFUEL_FIRE_ABORT why=builder_dead / no_wood / no_wall_spot), blocked
-- it 200 ticks and drove back again. No new numbers. goals.lua
-- M.refuel_unshieldable. KEEL / MAST: false.
M.REFUEL_REJECT_UNSHIELDABLE = true
-- REFUEL_SHIELDED_PRICE (2026-12-12, Andrew: "REFUEL_SHIELDED_PRICE sounds
-- good, but it should only count if the pill anger is low enough that it's
-- a valid move ... for now, let's just treat bases with 2 or more pills in
-- range how it is now"). Debug session 20261212_113145_1_g13_oil_helmloss
-- part7of21 bot0, brain ticks 29850-30000: own base #3 (130,137), 48
-- shells, was priced ~9,300-10,500 (danger 7368 from pill #8 at 7.1 tiles,
-- which covers the whole pad) while the base shield could wall it off, so
-- the tank left base #11 with 12/25 shells and never refuelled at #3. On:
-- in the refuel pool price, an own base whose pad exactly ONE pill shoots
-- with an open shell line, which the shield can stop (REFUEL_REJECT_
-- UNSHIELDABLE test), which the shield arm would take (builder.bsv2_pick,
-- the arm's own pick), and which is not too angry (base_shield_v2.
-- pill_angry_skip, the BASE_SHIELD_ANGRY_SKIP start test) drops that pill's
-- danger and adds the wall trip (builder walk there and back + time on the
-- square, existing BSV2 / REPAIR_DEAD constants; no new numbers). 2 or more
-- open-line pills: the old price. Log chip shieldprice{...} or
-- shieldprice_skip{why} on REFUEL_P1. goals.lua M.refuel_shield_price.
-- Needs REFUEL_REJECT_UNSHIELDABLE, BASE_SHIELD_ANY_GOAL, BASE_SHIELD_V2_PLAN
-- and BASE_SHIELD_V2_STAY. KEEL / MAST: false.
M.REFUEL_SHIELDED_PRICE = true
-- REFUEL_UNUSABLE_BLOCK_TICKS (2026-12-11, Andrew: "if we do try it and
-- find it unusable we can block it for 30s or something"; 30 s approved).
-- With REFUEL_REJECT_UNSHIELDABLE on, a refuel pad that refuel_fire_fallback
-- finds unusable on arrival or on a hit (REFUEL_FIRE_ABORT why=builder_dead /
-- no_wall_spot / no_wood) is blocked this long instead of
-- refuel_fire_fallback.BLOCK_TICKS (200). Brain ticks: 3000 = 1 min, so
-- 1500 = 30 s. Knob off: the old 200.
M.REFUEL_UNUSABLE_BLOCK_TICKS = 1500
-- BASE_SHIELD_HIT_ON_LINE (2026-12-11, Andrew ordered the fix; arenas
-- ex17_seablock_off / ex17_seablockE_off). When a pill hit the tank on a
-- refuel pad, the on-hit base shield (builder.lua decide, "Priority 0.5")
-- took the free square beside the pad closest in angle to the pill, with
-- no check that it was on any shell line. With deep sea on the pill-side
-- squares it built on the far side (east at t=970, south at t=1172): walls
-- that blocked nothing. true => only a square beside the pad that the
-- pill's shell to the tank flies over (base_shield_v2 M.ring_on_line, the
-- same shell walk as the v2 plan) can take the wall; pill, base, boat and
-- deep sea squares are out, a river square takes a road first (trees for
-- both: BASE_SHIELD_BUILD_COST + ROAD_RIVER_COST). None: no wall, and the
-- refuel fire check gives up the pad (why=no_wall_spot). No new numbers.
-- false => the angle pick (old). KEEL / MAST: false.
M.BASE_SHIELD_HIT_ON_LINE = true
-- REFUEL_CARRY_SAFE_BASE (2026-12-11, Andrew approved): while our tank
-- carries 1 or more pills, prefer a refuel base that no pill can shoot
-- (padsafe: the pad reach test, or a base saved by its REFUEL_PAD_PARK
-- park point). Today's pick is made first; then:
--   A. builder out on a job: a padsafe base counts only within
--      BUILDER_POOL_LEASH (U.leash_dist) of his job spot; it wins with no
--      distance limit. None that close = today's pick.
--   B. builder in the tank (or dead): a padsafe base counts only within
--      REFUEL_CARRY_SAFE_MAX_EXTRA straight-line tiles (U.edist) of the
--      tank and with a path; the cheapest one wins. None = today's pick.
--   C. no usable base (with a path) within REFUEL_CARRY_SAFE_MAX_EXTRA
--      straight-line tiles of the tank: the whole map's friendly bases,
--      padsafe first, then cost.
-- Cost decides inside each group. Not carrying = no change. Both refuel
-- picks (goals.lua nearest_resupply_base and finalize_pools pool 1) and
-- the haul flee pick (haul_avoid.lua M.flee_pick). Log chip:
-- carrysafe{...}. KEEL / MAST: false.
M.REFUEL_CARRY_SAFE_BASE = true
-- Rules B and C of REFUEL_CARRY_SAFE_BASE: how far a padsafe base may be
-- (rule B), and the "no base near" distance (rule C). Tiles, straight
-- line from the tank (U.edist). Andrew 2026-12-11.
M.REFUEL_CARRY_SAFE_MAX_EXTRA = 15  -- tiles, straight line from the tank; Andrew 2026-12-11
-- REFUEL_ANGRY_PILL_MOVE (2026-12-11, Andrew): refuelling on a pad under
-- base-shield cover, each repair of the wall costs 1 tree, and an angry
-- pill (its interval under the calm 100 gt) lands often and burns trees
-- fast. When the shield pill is angry, look for a safer base and leave
-- only if one exists ("if there's nowhere else" stay and keep repairing,
-- as before). A base counts when it is ours, padsafe, has stock for us,
-- no ally claims it for refuel, and is in reach by the
-- REFUEL_CARRY_SAFE_BASE rules (builder out: BUILDER_POOL_LEASH of his job
-- spot; else REFUEL_CARRY_SAFE_MAX_EXTRA straight-line tiles with a path).
-- The builder gets back into the tank first; then the pad is blocked, the
-- refuel pick is pinned to the safer base and the shield work there stops.
-- No new numbers. refuel_angry_move.lua. KEEL / MAST: false.
M.REFUEL_ANGRY_PILL_MOVE = true
-- BASE_SHIELD_NOFOREST_REJECT_TICKS (2026-12-10, Andrew approved 7 s; debug
-- session 20261209_223606_9_helm100c_g010 bot0 t=185060, pad (137,130)):
-- when the base shield gives up with no_forest, block that pad for refuel
-- for this many brain ticks (builder.lua M.bss_no_forest_reject,
-- U.set_blocked). Both refuel picks reject it and REFUEL_BASE_STICK_MARGIN
-- does not keep it. Log BASE_SHIELD_NOFOREST_REJECT, BLOCK set,
-- REFUEL_BLOCKED_DROP. 0 = off. KEEL / MAST: 0.
M.BASE_SHIELD_NOFOREST_REJECT_TICKS = 350  -- 7 s
M.AIM_COOL_WALL_POINTS = 5
M.AIM_COOL_PILL_POINTS = 15
M.AIM_COOL_FULL_POINTS = 15
-- AIM_FLOAT_ANGLE (Andrew, 2026-12-05): bug fix, use the engine's float gun
-- angle (info.tank_angle) in every heading check; info.direction is floored.
-- U.gun_angle(info) gives the angle every aim check uses: the float with the
-- knob on, the floored byte with it off. Seen: tank_angle 255.5, direction
-- 255; the charge turn saw the gun inside 1 brad (no turn tap) while the
-- fire check flew the real shell and saw a miss, so the tank sat still ~2 s.
-- Code that already read info.tank_angle keeps it. KEEL / MAST: false.
M.AIM_FLOAT_ANGLE = true
-- PANIC_BUILD_SPARE_PILL: Andrew, 2026-12-05: a carried pill with no job
-- (utility share 0, not a blocker for the current pill take, e.g. blitz
-- soldier) is placed now with a panic build. builder.spare_pill_panic: on an
-- attack_pill take that is a blitz soldier, in blitz_wait or in charge, with
-- the portfolio utility target 0 (PP.targets, as PLACE_HOLD_UTIL), the builder
-- runs the in-combat guard drop (guard_build_spot) while the tank keeps its
-- goal. Holds for a focused spike reserve / plan tile / pair second pill, a
-- builder out or busy, too few trees, or no spot. The blitz no-build net
-- (BLITZ_NO_BUILD_ACTIVE) does not block this drop. Log: SPARE_PILL_PANIC.
-- 20261204_233909_2_helm_vs_mast_bcb bot0 t=26919-27244. KEEL / MAST: false.
M.PANIC_BUILD_SPARE_PILL = false  -- Andrew, 2026-12-07: off (shakedown_oil bot0 t=19674 dropped a pill just before blitz GO)
-- PLACE_FRONT_FALLBACK (Andrew, 2026-12-05, HELM): try the front first, then
-- build as close to the front as we safely can (place_fallback.lua).
--   Step 0: the normal strategic scan (eval_place_pill_strategic). The "front
--     fail" clock starts at the first scan that does not end with the normal
--     place goal running (PLACE_NO_SPOT, PLACE_HOLD_LOWSCORE, or a spot whose
--     row loses the pool, e.g. to wsim). A placement (carry drops), carry 0,
--     or the normal place goal being the current goal resets it.
--   Step 1: after PLACE_FRONT_FALLBACK_TRY_TICKS on the clock, pick the safe
--     tile CLOSEST TO THE FRONT inside a band from the front line back to N
--     tiles behind it. N = STEP_TILES, + STEP_TILES every STEP_TICKS, up to
--     MAX_TILES. "Behind the front" = Euclidean tiles to the nearest front
--     line tile (PP.near_front / on_front_line, influence of opposite sign
--     next door). Safe = >= ENEMY_TILES from every seen enemy tank, out of
--     the fire range of every live hostile / neutral pill, a legal tile the
--     builder can reach. No portfolio surplus skip. Ties: closer to our tank.
--     The row pays no type switch / commitment and no wsim (safe by
--     construction).
--   Step 2: the panic build (builder.guard_build_spot, cost 1) when the band
--     is at MAX_TILES with no tile, or armour <= ARMOUR_LOW with >= 2 pills
--     for LOW_ARMOUR_TICKS without a break (first pill), then for
--     LOW_ARMOUR_NEXT_TICKS after each low-armour drop (each further pill).
-- Holds: focused spike reserve / owed plan tiles / pair second pill,
-- PLACE_HOLD_UTIL, blitz no-build, active attack_pill (the scan never runs).
-- Ticks are brain ticks (500 = 10 s). Log: PLACE_FALLBACK. Debug session
-- 20261204_233909_2_helm_vs_mast_bcb bot0 t=30014-32283: 3 pills carried for
-- 2,100 ticks, PLACE_NO_SPOT, died with 2 aboard. KEEL / MAST: false.
M.PLACE_FRONT_FALLBACK = true
M.PLACE_FRONT_FALLBACK_TRY_TICKS = 500    -- brain ticks (10 s) of front try first
M.PLACE_FRONT_FALLBACK_STEP_TILES = 2     -- band start, and growth per step
M.PLACE_FRONT_FALLBACK_STEP_TICKS = 250   -- brain ticks (5 s) per band step
M.PLACE_FRONT_FALLBACK_MAX_TILES = 8      -- widest band; then the panic build
M.PLACE_FRONT_FALLBACK_ENEMY_TILES = 5    -- min Euclidean tiles to every seen enemy tank
-- Step 1 pick cache (place_fallback.pick_cached): the full band scan runs at
-- most once per this many brain ticks while the fallback goal is current.
-- Andrew approved caching the pick, 2026-12-05.
M.PLACE_FRONT_FALLBACK_PICK_CACHE_TICKS = 25  -- brain ticks (0.5 s)
-- Step 2 low-armour panic (clock in place_fallback.clock, every eval):
-- armour <= ARMOUR_LOW with >= 2 pills. The first pill goes after
-- LOW_ARMOUR_TICKS of it without a break. A pill placed while the panic is
-- due (a low-armour drop) restarts the clock: each further pill goes
-- LOW_ARMOUR_NEXT_TICKS after the previous low-armour drop. Armour >
-- ARMOUR_LOW or carry < 2 resets it (the next low spell waits
-- LOW_ARMOUR_TICKS again).
M.PLACE_FRONT_FALLBACK_LOW_ARMOUR_TICKS = 1500  -- brain ticks (30 s). Andrew approved 30 s on 2026-12-05: give refuel a chance first
M.PLACE_FRONT_FALLBACK_LOW_ARMOUR_NEXT_TICKS = 500  -- brain ticks (10 s) from the previous low-armour drop. Andrew approved 10 s on 2026-12-05
-- PLACE_FALLBACK_SPACING (bug fix 2026-12-05, Andrew): the step 1 fallback
-- pick (place_fallback.pick) chose by depth behind the front and tank
-- distance only, with no friendly pill spacing: it placed pills at
-- (131,131) and (136,129) right beside our own pills, a pack of 6 around
-- (137,129). true => a band tile whose nearest live friendly / allied pill
-- (not in a tank, not dead; Manhattan, like the strategic scorer's spacing
-- term) is >= STRATEGIC_PLACE_PILL_SPACING (PILL_PLACE_TURTLE_SPACING in
-- turtle mode, the scorer's choice) beats every closer tile; then depth,
-- tank distance, row, column as before. No spaced tile: the largest
-- nearest-pill distance wins. Step 2 panic builds are not changed. Log:
-- PLACE_FALLBACK ... own_pill_d=N spacing=N class=0|1 at the end. false =
-- the old pick. False in PRESETS.mast and PRESETS.keel.
M.PLACE_FALLBACK_SPACING = true
-- PLACE_SCAN_PILL_LINE (Andrew, 2026-12-05, HELM): the strategic placement
-- scan (eval_place_pill_strategic) also scores a second square of the same R
-- around the pill line (place_line.lua). Pill line tile: our influence > 0
-- on the front line (next to enemy influence < 0) with a front target
-- (hostile / neutral pill not in a tank, hostile base) within
-- PLACE_FRONT_TARGET_RANGE. Line centre: the line tile nearest the pill war
-- zone midpoint, else nearest the tank. The second square runs only when the
-- centre is more than R tiles (Chebyshev) from the tank; tank square tiles
-- are not scored twice; same blitz-line / place_tile_check filters; each
-- square gets the capacity clamp R; the best of both wins, path cost as
-- before. Team utility rule: team_util = pills in our and allied tanks (at
-- least our carry), target = PP.targets(team total, the spare_pill_panic
-- count).utility; team_util <= target with carry 1 = no second square (the
-- last needed blocker stays close). Debug session
-- 20261205_025622_1_helm_vs_mast_bcb bot1 t=16647: tank (105,117), front
-- need, the band all east of x=117, PLACE_NO_SPOT, then the spare pill panic
-- dropped pills next to the tank. Log: PLACE_LINE_SCAN /
-- PLACE_LINE_SCAN_SKIP. false = tank square only. KEEL / MAST: false.
M.PLACE_SCAN_PILL_LINE = true
-- STANDOFF_NO_WATER (Andrew, 2026-12-05: never pick a standoff on boat/river/deep sea
-- (boat shells stop on the shore), unless the pill is nearly dead). A tank that
-- drives onto a BOAT tile picks up the boat, and a shell fired from a boat
-- explodes on the first land square (engine shells.c onBoat). Bob's Country
-- Bunker bot1: the blitz engage spot (122,119) was a boat square and the shot
-- toward pill #9 could never land. With the knob on, every pill-attack standoff /
-- engage / shoot-from spot skips a BOAT or DEEPSEA square always (deep sea kills
-- the tank), and a RIVER square unless the pill health is <=
-- STANDOFF_NO_WATER_PILL_HP. Helper: standoff_terrain.water_spot_rejected. Log:
-- STANDOFF_WATER. false = the old picks. KEEL / MAST: false.
-- STANDOFF_DRIVE_PILLS (Andrew, 2026-12-07; shakedown_oil bot1 t=19683): the
-- drive line from the SETUP point to the standoff must be free of live pills.
-- The terrain map never shows a pill (U.ttype is not T_PILLBOX on a pill
-- square), so the old T_PILLBOX test on that line never matched: blitz
-- soldier s1 parked at (142.85,137.53) with our live pill #6 on (141,136)
-- between it and its standoff (141.38,135.32). With the knob on, the line
-- is walked tile by tile (U.line_walk_tiles, no corner skip) and a live pill
-- of any owner, a wall, a half wall or a hostile base on it blocks it.
-- Checked in score_standoff, the BLITZ_SETUP_16DIR check and the blitz
-- soldier's pick from the scan (blitz_pick_from_scan). Log:
-- BLITZ_PICK_DRIVE_BLOCKED. false = the old checks. KEEL / MAST: false.
M.STANDOFF_DRIVE_PILLS = true
-- CHARGE_BLOCKED_REPLAN (Andrew, 2026-12-07; 20261207_003915_2_shakedown_oil
-- bot1 t=23255): a charge that has not moved 0.1 tile for CHARGE_BLOCKED_TICKS
-- while a live pill / wall / hostile base sits on the line from the tank to
-- the standoff bans that angle and picks another spot (blocked_line_replan).
-- Before: the tank pushed into our pill #9 for 128 ticks, then STUCK_FLEE.
-- Log: CHARGE_BLOCKED_REPLAN. KEEL / MAST: false.
M.CHARGE_BLOCKED_REPLAN = true
M.CHARGE_BLOCKED_TICKS  = 50   -- 0.5 s with no movement
M.STANDOFF_NO_WATER = true
M.STANDOFF_NO_WATER_PILL_HP = 3   -- RIVER allowed when pill health <= this (BOAT / DEEPSEA never)
-- STANDOFF_RIVER_LOWHP_PENALTY: a river standoff left in by the rule above
-- (pill health <= STANDOFF_NO_WATER_PILL_HP) is allowed but penalised. Only
-- pick_standoff's score_standoff can score a river spot (it also needs an
-- all-water shell line to the pill); there it is the water_pen for RIVER,
-- in score_standoff units (lower is better). The pill sweep (Lua and C),
-- the Lua shield scorer and pill take v2 reject river at any health already.
-- The C shield scan (gh_shield scan_c args 27..30) applies the same rule:
-- it skips boat / deep sea, and river while the pill health is above
-- STANDOFF_NO_WATER_PILL_HP; a river candidate it keeps ranks by its shield
-- total minus this penalty (shield score units, higher is better).
-- Andrew approved 150 on 2026-12-05 (the value score_standoff always used).
M.STANDOFF_RIVER_LOWHP_PENALTY = 150
-- PT2_DOUBLE_TAKE_DISCOUNT: pool 6 (attack_pill) prices a pill lower when
-- pill take v2 finds a safe double take on it (pt2_dbl.lua). A shadow v2
-- run per pill (only when another live hostile or neutral pill is in chain
-- reach) is cached; a row whose cache says safe chain, kills >= 2 and
-- have >= need with blockers we can really place (carried pills, trees for
-- walls) gets:
--   * xfire, coverage and danger of the other chain pills left out (diff
--     scan A coverage, diff scan B danger, spot and travel danger);
--   * the whole cost x PT2_DOUBLE_TAKE_MULT, once (stacks with wound and
--     spike; not under the blitz join discount).
-- The ammo term stays A's health only: the chain's other pill dies to its
-- own neighbour's shells. Needs PILLTAKE_V2_EVALUATOR and PT2_CHAINS.
-- Andrew's yes (Nov 18). false = the old pool 6 price. KEEL / MAST: false.
M.PT2_DOUBLE_TAKE_DISCOUNT = true
-- Cost multiplier on a double-take row. Andrew's value (Nov 18).
M.PT2_DOUBLE_TAKE_MULT = 0.6
-- A cached double-take answer older than this is run again, brain ticks
-- (50 per second: 250 = 5 s). Andrew's value (Nov 18). The capacity tier
-- row's dbl_cache (BRAIN_CAPACITY_LEVELS) wins over this knob.
M.PT2_DBL_CACHE_TICKS = 250
-- Shadow v2 runs per tick at most (each 4-19 ms), and only when the last
-- think left time under the tick budget. Andrew's value (Nov 18). With
-- PT2_DBL_SPLIT: parts per tick (more when a job needs them to finish in
-- PT2_DBL_SPLIT_MAX_TICKS). The tier row's dbl_evals wins over this knob.
M.PT2_DBL_EVALS_PER_TICK = 1
-- PT2_DBL_SPLIT (Nov 18, Andrew's yes): a shadow run (evaluate_group, about
-- 4.5 v2 evaluates) is a job of parts, one evaluate per part, spread over
-- PT2_DBL_SPREAD_TICKS ticks, evenly. The inputs are made once at the
-- start; the job is dropped when a pill changes, the entry would be
-- dropped, a wall changes near the group, or the job hits the tick cap.
-- The CPU guard checks one part's cost, not the whole run's. Round 2 (Nov 18): one-go C runs of
-- 6-11 ms let ticks run just over the 12 ms target (87% of the kills were
-- on a shadow-run tick). false = the run in one go. KEEL / MAST: false.
M.PT2_DBL_SPLIT = true
-- PT2_DBL_PART_LEAVE_REST (Nov 19, Andrew's yes): a split part may start only
-- when this think so far + the part's estimate + the EWMA of the rest of
-- the think after the shadow pump (the pool queue and everything after it,
-- parts taken off) stays under the tick target. Without it a 16 ms part on
-- an 18 ms target ran over on every part (Bot Host with no gh_pt2_old, game
-- 20261119_122256). EWMA weight: CAPACITY_EWMA_ALPHA. KEEL / MAST: false.
M.PT2_DBL_PART_LEAVE_REST = true
-- PT2_DBL_KILL_SAMPLE (Nov 30, overnight v2 capacity step 1): a split part
-- whose think was budget-killed gave no cost sample (the kill never lets
-- the part return), so may_part started the same part again on the next
-- tick and it was killed again. With this knob the next think charges the
-- part estimate max(estimate, tick target x CAPACITY_KILLED_COST_MULT), as
-- the capacity tiers charge a killed think; it holds until a real take
-- measures v2 again (state._pt2_v2_last_us). Off: the old estimate. The
-- killed job and its v2 cache are dropped either way (bug fix).
-- MAST: false (MAST has no pill take v2, so the row is inert there).
M.PT2_DBL_KILL_SAMPLE = true
-- Ticks one split job is spread over, brain ticks: part k of n (k from 0,
-- one whole v2 evaluate each) runs on tick floor(k * spread / n) of the
-- job. A due part also waits while this think so far plus its estimated
-- cost (EWMA of the parts) would reach the tick target. Andrew's value
-- for tier 10 (Nov 18); the tier row's dbl_spread wins over this knob.
M.PT2_DBL_SPREAD_TICKS = 5
-- A split job not done after this many ticks is dropped; the pill gets a
-- new job later. 2 x PT2_DBL_SPREAD_TICKS (Andrew, Nov 18). The tier
-- row's dbl_split wins over this knob.
M.PT2_DBL_SPLIT_MAX_TICKS = 10
-- PT2_DBL_PART_SLICE_TICKS (Nov 26, overnight CPU step 3b): one part of a
-- split job (one v2 evaluate) runs in a coroutine over up to this many
-- calls, as PT2_V2_SPLIT does for the real take: pilltake_v2.slicer yields
-- when the part's work for this tick is used (fixed work units, no timers,
-- so the split is the same on every machine), and the next tick's pump
-- resumes it. A yielded part goes on before a new part starts; a part that
-- yields ends the tick's double-take work. The answer can differ from the
-- part in one call only when the map changes between two slices. 0 = off,
-- the part in one call (KEEL / MAST).
M.PT2_DBL_PART_SLICE_TICKS = 0
-- PT2_SLICE_BY_TIME (Nov 30, overnight v2 capacity step 2; scheduling
-- only): v2 work runs to a deadline in each think, so a part no longer
-- has to fit in one think. Every heavy part of the shadow job (pt2_dbl)
-- and of the split take run (pt2_attack.split_step) is sliced; a slice
-- stops at the first stop point at or past
--   deadline = think start + tick target - (rest_hi[site] + margin)
-- (pilltake_v2.slicer by_time, gh_pt2_v2 unit_fn), after one stop point
-- at least. A part or a slice starts only with PT2_SLICE_MIN_FREE_MS to
-- the deadline. rest_hi: the highest time the think takes after the site,
-- decaying by PT2_REST_HI_DECAY per sample. margin: PT2_SLICE_MARGIN_MS,
-- plus max(0.5, killed think ms - target) on each budget kill in a part,
-- up to PT2_SLICE_MARGIN_MAX_MS, less PT2_SLICE_MARGIN_DECAY_MS per think
-- after a think with no kill. With it on, the part cost estimate decides
-- no start, and these tick limits do not apply: the shadow job's
-- dbl_split cap drop, the split run's PT2_AFTER_SCAN_MAX_TICKS and its
-- share of parts per tick (the stale rules alone end a job). false: as
-- before (MAST: 2.2.1 had no pill take v2).
M.PT2_SLICE_BY_TIME = true
M.PT2_SLICE_MARGIN_MS = 1.5
M.PT2_SLICE_MARGIN_MAX_MS = 6.0
M.PT2_SLICE_MARGIN_DECAY_MS = 0.01
M.PT2_SLICE_MIN_FREE_MS = 1.0
M.PT2_REST_HI_DECAY = 0.02
-- PT2_SLICE_MARGIN_FROM_MISS (Nov 30, overnight v2 capacity step 5; with
-- PT2_SLICE_BY_TIME only): the margin comes from measured misses, not from
-- kills. On each think after a think whose v2 work ran to a deadline (the
-- dbl or split site, a v2 slice or a kill in v2 work), the overshoot is
-- that think's full ms less the end the deadlines planned (target less the
-- margin). The last PT2_SLICE_MISS_WIN samples are kept, and the high mark
-- is the PT2_SLICE_MISS_RANK-th largest of them (3 of 64: about the 95th
-- percentile), so one stall does not hold a big margin for hundreds of
-- ticks and starve the split run and the shield scan. The margin is that
-- high mark plus PT2_SLICE_MISS_PAD_MS, no less than PT2_SLICE_MARGIN_MS and no more than
-- PT2_SLICE_MARGIN_MAX_MS. A kill adds nothing of its own (its overshoot
-- is measured like any other). false: the kill bump and the 0.01 decay
-- above (MAST: 2.2.1 had no pill take v2). Off by default since step 6
-- (Nov 30): in the stage 3c A/B the rank-3 margin's worst bot was worse in
-- one of the two pairs (0.413% against 0.401%), and the rule kept it only
-- if it was no worse in both.
M.PT2_SLICE_MARGIN_FROM_MISS = false
M.PT2_SLICE_MISS_WIN = 64
M.PT2_SLICE_MISS_RANK = 3
M.PT2_SLICE_MISS_PAD_MS = 0.25
-- PT2_SPLIT_HEALTH_REFRESH (Nov 30, step 5): v2 reads a pill's health only
-- as alive, as health 1 (the finish rule) and as an allied pill's cover
-- (5 shots per floor(health / 5)). A split take run is kept through a
-- health change that leaves all three the same; finish() reads the health
-- it outputs from the live pill. Other health changes, and owner, place,
-- in tank, key and target changes, still drop the run. false: any health
-- change drops it (MAST: 2.2.1 had no pill take v2).
M.PT2_SPLIT_HEALTH_REFRESH = true
-- PT2_SPLIT_DROP_NO_GIVEUP (Nov 30, step 5; with PT2_SLICE_BY_TIME only):
-- drops of a split take run never give v2 up (the run starts again);
-- SHIELD_SCAN_BLACKLIST_TRIES drops no longer end in GIVEUP why=drops.
-- false: as before (MAST: 2.2.1 had no pill take v2).
M.PT2_SPLIT_DROP_NO_GIVEUP = true
-- PT2_SPLIT_FREEZE_FIX (Dec 12, Andrew: "Can you fix that freezing top
-- priority"; 20261212_020921 Cyrus stood still 3:49-4:11 and 5:55-6:16):
-- the split run's finish waits for est_fin_ms + PT2_SLICE_MIN_FREE_MS free
-- time, and each wait moves est_fin_ms toward the last real finish. One
-- slow finish (14.2 ms on a busy machine) froze the estimate above the
-- tick's free time: the finish never ran, age drops restarted the run
-- with no give-up (PT2_SPLIT_DROP_NO_GIVEUP) and the take held the tank.
-- true =>
--   A. a run dropped while its finish waited resets the finish estimate
--      (est_fin_ms, fin_last_ms) to a fresh bot's (none), so the new
--      run's finish starts with PT2_SLICE_MIN_FREE_MS free;
--   B. drops of a run whose finish waited count to
--      SHIELD_SCAN_BLACKLIST_TRIES even with PT2_SPLIT_DROP_NO_GIVEUP:
--      then GIVEUP why=fin_wait, v1's plan, and the take moves.
-- No new numbers. false => the old rules. KEEL / MAST: false.
M.PT2_SPLIT_FREEZE_FIX = true
-- PT2_SPLIT_FIRST (Nov 30, step 5): on a tick where a split take run is
-- open, the double take shadow pump starts no new part (a part already
-- started goes on). false: as before (MAST: 2.2.1 had no pill take v2).
M.PT2_SPLIT_FIRST = true
-- PT2_SLICE_REAL_DEADLINE (Nov 30, step 6; with PT2_SLICE_BY_TIME only): the
-- v2 deadlines come from the host's real kill deadline (brain.deadline_us,
-- in clock_us units) less the high mark of the host's C time after the
-- brain returns (brain.last_post_us, decay PT2_REST_HI_DECAY) and the
-- margin, in place of the think's start plus the target less the hidden
-- time. Each budget kill logs PT2_KILL_GAP (kill time less the brain's own
-- time). false: as before (MAST: 2.2.1 had no pill take v2).
M.PT2_SLICE_REAL_DEADLINE = true
-- PT2_SPLIT_STATE_DROP (Nov 30, step 6): a split take part whose evaluate
-- finds the map changed under a lazy point (gh_pt2_v2 "STATE" error) drops
-- the run (PT2_SPLIT_DROP why=state) and starts it again; no GIVEUP. The
-- double take shadow drops its job the same way. false: the error gives v2
-- up as before (MAST: 2.2.1 had no pill take v2).
M.PT2_SPLIT_STATE_DROP = true
-- PT2_REST_TAIL (Dec 1, step 7; with PT2_SLICE_REAL_DEADLINE only): the
-- shadow pump at the think's end ("end" site) also keeps room for the Lua
-- work after it (the rest-of-think bookkeeping, the TICK_COST line, the log
-- flush, the output table): a high mark of its own (rest_hi.tail, decay
-- PT2_REST_HI_DECAY), sampled from the pump's exit to the think's return;
-- a think killed after the pump gives its kill time less the pump's exit.
-- "end" deadline = deadline_us - (post_hi + tail_hi + margin). Scheduling
-- only. false: as before (MAST: 2.2.1 had no pill take v2).
M.PT2_REST_TAIL = true
-- PT2_GAP_SAMPLE_EVERY (Dec 1, step 7; with PT2_SLICE_REAL_DEADLINE only;
-- log only): one think in this many logs PT2_GAP_SAMPLE, the last think's
-- host C time before its Lua call in parts (brain.gap_*: entry, info
-- build, map set, info push, wall and thread CPU, coastal mask builds).
-- 0: no samples (PT2_KILL_GAP still has the parts).
M.PT2_GAP_SAMPLE_EVERY = 50
-- SHIELD_SCAN_SLICED (Nov 30, step 5; with PT2_SLICE_BY_TIME only): v1's
-- shield scan runs in slices under the split site's start rule and
-- deadline (attack_shield.scan_slice). The scan's state is kept in the goal
-- until done; it starts again only on a new scan key. Its result is cached
-- with its start tick (SHIELD_SCAN_CACHE_TICKS counts from the start). A
-- budget kill inside a unit puts the unit back; no
-- SHIELD_SCAN_BLACKLIST_TRIES skip. The result is the one-call result.
-- false: one call per scan (MAST: 2.2.1 had no pill take v2).
M.SHIELD_SCAN_SLICED = true
-- PT2_KILL_STRIDE2 (Nov 30, overnight v2 capacity step 3; with
-- PT2_SLICE_BY_TIME only): a budget kill in a split take part never gives
-- up v2 (the part runs again, the margin grows). From the 2nd kill of the
-- same part on, that part runs again at angle step 2 (the tier 9 stride),
-- with the part's state kept; the next part goes back to
-- PT2_ANGLE_STEP_DEG. false: the reruns keep PT2_ANGLE_STEP_DEG (MAST:
-- 2.2.1 had no pill take v2).
M.PT2_KILL_STRIDE2 = true
-- PT2_SPLIT_FULL_VIZ (Nov 30, overnight v2 capacity step 3): with
-- PT2_SLICE_BY_TIME and a recording with the pill take overlay on, the
-- split take keeps every point for the overlay (keep_all) and its finish
-- finds the overlay's shadow cells (pt2_shadow) only when this is true.
-- keep_all turns off the lazy single takes and makes push_result build
-- every record: on the Acer Bot Host (it records) the push took 10 ms
-- (max 19 ms). The shadow cells (a ray per cell) made the finish 15 ms
-- (0.3 ms on the desktop with no overlay) and it was killed 3 and 4 times
-- a game. So a recorded game did not run as a game with no recording.
-- false: the overlay shows the plan with no other points and no shadow.
-- With no time slices both stay as they were (MAST true).
M.PT2_SPLIT_FULL_VIZ = false
-- PT2_DBL_PUMP_AT_END (Nov 30, overnight v2 capacity step 4; with
-- PT2_DBL_SPLIT and PT2_SLICE_BY_TIME): the shadow double-take job's parts
-- (pt2_dbl.pump) run at the end of the think, just before the rest-of-think
-- samples, not before the pool queue (goals.step_eval_queue). Nothing of
-- the think comes after them, so their deadline is think start + target -
-- margin - the hidden host time (rest_hi_hid), with no "dbl" rest. A job
-- the pool opens (pt2_dbl.get) runs its first part at that end too. A job
-- that ends at the think end is first read on the next think (one tick
-- later than before). The "dbl" rest mark stays at the old place: it is
-- the rest for the job's inputs (part 0) in get. Still skipped while the
-- pathfinder is running. false: the pump runs before the queue, as before
-- (MAST: 2.2.1 had no pill take v2).
M.PT2_DBL_PUMP_AT_END = true
-- PT2_TIER_STRIDE (Nov 30, overnight v2 capacity step 4; Andrew's tier 9
-- rule, every second standoff point): the pill take v2 input (split take and
-- shadow, pt2_attack.build_inp) takes its angle step from the capacity tier
-- row (BRAIN_CAPACITY_LEVELS pt2_angle_step: tier 10 = 1, tier 9 and lower =
-- 2). false: PT2_ANGLE_STEP_DEG at every tier (MAST: 2.2.1 had no pill
-- take v2).
M.PT2_TIER_STRIDE = true
-- Bench log: PT2_DBL_CPU / PT2_DBL_RUN / PT2_DBL_DROP as plain print()
-- lines without -brain-debug (log only, no play change). A release DS
-- drops print(): with PT2_DBL_EVENT_FILE set to a file name the lines also
-- go to <brain dir>/fs_events/<name>.
M.PT2_DBL_STDERR_LOG = false
M.PT2_DBL_EVENT_FILE = ""
-- PT2_DBL_CAN_WIN (Nov 18, Andrew's yes): pool 6 looks at the double take
-- of a pill only when its last cost without the discount x
-- PT2_DOUBLE_TAKE_MULT is under the best other pool-6 cost, or the pill is
-- our attack_pill target. The other rows get no shadow run and no
-- discount: they cannot win at the discount price. false = every pill.
-- KEEL / MAST: false.
M.PT2_DBL_CAN_WIN = true
-- PT2_DBL_CAN_WIN_FACTORS (bug fix Dec 8 2026: gate compares the same
-- factored costs the pool-6 pick uses): with POOL6_PICK_WITH_FACTORS on,
-- the PT2_DBL_CAN_WIN gate compares this pill's cost without the discount
-- x PT2_DOUBLE_TAKE_MULT x its pick factors (phase weight x influence x
-- neutral own ground) against the best other pool-6 cost x its pick
-- factors (goals.pool6_pick_factors). false = raw costs, as before.
-- KEEL / MAST: false.
M.PT2_DBL_CAN_WIN_FACTORS = true
-- PT2_DBL_CAN_WIN_EXCLUDE (2026-12-12, bug fix, g13n arena): the gate
-- above prices from the last cached pool-6 row. A row priced before the
-- shadow run has no double take, so its cost still holds the other chain
-- pills' crossfire, coverage, danger, spot and travel. The gate then
-- skips, the next row has no double take either, and the drops never
-- apply (#13 priced 103.9 against 78.9; with the drops about 48).
-- The shadow entry also goes stale (250 ticks, a pill hp change), and the
-- gate then blocks the run that would renew it.
-- true: a cached row with no double take is not compared. The gate lets
-- the pill through when this bot's shadow cache holds a fresh entry on it
-- that qualifies (the row is priced with the drops), or when the pill's
-- last finished entry qualified (pt2_dbl.get runs it again, under its own
-- CPU limits). Later gates compare the row with the drops. No new number.
-- KEEL / MAST: false.
M.PT2_DBL_CAN_WIN_EXCLUDE = true
-- PT2_DBL_NO_CROSS_INFLUENCE (Dec 5, Andrew's bug report: a double take
-- 0 and 2 across an influence barrier, Oil Rig Corners shakedown): a pill
-- take v2 chain may not hold a pill whose square is in enemy influence
-- (cpathfinder influence_at < 0) unless one of our live pills (friendly or
-- allied, health > 0, not carried) is within PILL_FIRE_RANGE (Euclidean)
-- of it. Such a chain gets no PT2_DOUBLE_TAKE_DISCOUNT and is never
-- planned: a barred target takes with chains off, a barred other pill is
-- left out of the chain (inp.chain_skip). Single takes are not touched.
-- No new number. pt2_dbl.lua (cross_bar, cross_inp); log PT2_DBL_SKIP.
-- false = the old rule. PRESETS.mast and PRESETS.keel = false.
M.PT2_DBL_NO_CROSS_INFLUENCE = true
-- PT2_DBL_CROSS_AT_STANDOFF (2026-12-12, Andrew: the g13 double take of
-- neutral pills 12 + 13 "would have standoff at about 136,119 ... clearly
-- not in enemy territory"). A NEUTRAL pill holds no ground: the enemy
-- influence on its square comes only from enemy pills near it. With this
-- on, PT2_DBL_NO_CROSS_INFLUENCE does not bar a neutral chain pill (target
-- or partner) for its own square. It tests the take's shooting square
-- instead: while such a pill is in the chain reach, the take (the double-
-- take shadow run and the real take) may stand only on a square with
-- influence >= 0, or with one of our pills within PILL_FIRE_RANGE of it.
-- Only when a chain partner is left in reach. No new number. pt2_dbl.lua
-- (cross_bar, stand_ok, cross_inp); log PT2_DBL_STAND. Arena
-- tests/scenario/neutralpair_g13n_off / _on. Needs
-- PT2_DBL_NO_CROSS_INFLUENCE. PRESETS.mast and PRESETS.keel = false.
M.PT2_DBL_CROSS_AT_STANDOFF = true
-- PT2_DBL_NO_CROSS_BASE_PHASE (2026-12-13, Andrew: "a double take where one
-- or both of the pills are in enemy influence, that double take should be
-- hard REJECTED but only while the bases counts for influence"; Oil Rig
-- g10 bot0, chain 6-4 with neutral #6 at influence -51). While bases stamp
-- influence (cpathfinder.inf_use_bases, state._inf_ub: INF_BASES_MAX_LIVE_PILLS
-- or fewer live pills), a chain pill (target or partner) with influence < 0
-- is barred with no exemption: not our support, not
-- PT2_DBL_CROSS_AT_STANDOFF. Barred is the same as PT2_DBL_NO_CROSS_INFLUENCE
-- on every path. Once bases stop stamping, the old rules apply. Single
-- takes are not touched. No new number. pt2_dbl.lua cross_bar; log
-- PT2_DBL_SKIP why=cross_influence_base_phase. Needs
-- PT2_DBL_NO_CROSS_INFLUENCE. PRESETS.mast and PRESETS.keel = false.
M.PT2_DBL_NO_CROSS_BASE_PHASE = true
-- PT2_DBL_NEED_BUILDER (Dec 9, Andrew's bug report: a bot went for double
-- takes with no builder): when our builder is dead (man_status = LGM_DEAD,
-- the same test pt2_attack.build_inp uses for no_builder), a double take
-- whose plan must build a blocker (a wall, or a carried pill to place) gets
-- no PT2_DOUBLE_TAKE_DISCOUNT and gives no BLITZ_NO_DOUBLE_TAKE "shadow"
-- sign. A double take that uses blockers already standing keeps its
-- discount. The live take plans with no_builder already, so it plans no
-- build then. No new number. pt2_dbl.lua (M.qualifies, why
-- no_builder_build_needed); log PT2_DBL_NOBUILD. false = the old rule.
-- PRESETS.mast and PRESETS.keel = false.
M.PT2_DBL_NEED_BUILDER = true
-- NEUTRAL_PAIR_TAKE (2026-12-12, Andrew: "as a human the OBVIOUS correct
-- move here is to take pills 12 & 13 ... 12 and 13 are even neutrals and
-- even a double take so it should have been priced cheaper"). Debug session
-- 20261212_113145_1_g13_oil_helmloss_part9of21 bot 1 (Sonny), brain ticks
-- ~36,900-41,350: two adjacent neutral pills cost 388 / 315 in pool 6,
-- about 94 of each being crossfire from the other pill, and the double
-- take never qualified (shadow run: no safe chain, "unsafe"), so the bot
-- shot an enemy base instead. On: in the pool-6 row of a live neutral pill
-- with a live neutral pill one square away (8 neighbours), when the double
-- take discount did not qualify, the partner's crossfire leaves the row
-- (the partner is the next take, not a bystander) and the row cost is
-- multiplied by NEUTRAL_PAIR_MULT. No chain is needed. A partner an ally
-- claims (PT2_CHAIN_CLAIM test) gives no pair price. The take itself is
-- not changed. goals.lua M.neutral_pair_partner; log NPAIR_ROW.
-- Arena tests/scenario/neutralpair_a_off / _on. PRESETS.mast and
-- PRESETS.keel = false.
-- 2026-12-12 evening (Andrew): false in HELM too. The pair price applied
-- only when the double take did not qualify, so it paid for two single
-- takes with a retreat between them. PT2_DBL_CROSS_AT_STANDOFF and
-- NEUTRAL_FACTOR_ANYWHERE price the pair as a real double take instead.
-- The code and NEUTRAL_PAIR_MULT stay for later.
M.NEUTRAL_PAIR_TAKE = false
-- NEUTRAL_PAIR_MULT: the pair price multiplier, its own constant (Andrew,
-- Dec 12: "use a different constant but 0.6 is ok"). It does not stack
-- with PT2_DOUBLE_TAKE_MULT: the pair price applies only when the double
-- take did not qualify. false = use PT2_DOUBLE_TAKE_MULT instead.
M.NEUTRAL_PAIR_MULT = 0.6
-- PT2_LIVE_SHELL (Nov 18, Andrew: rays must follow the engine's shell
-- exactly): the v2 shadow's shell walks (shadow.lua cast / tank_shot and
-- gh_pt2_old.c) use the live rules from info.rules (shell_speed,
-- shell_start_add, shell_life, tank_hit_radius, pill_fire_length), as the
-- engine's shell and the shot simulator do. A rule the exe does not send
-- stays classic. Under classic rules nothing changes. false = the classic
-- numbers always. KEEL / MAST: false.
M.PT2_LIVE_SHELL = true
-- SHOT_SIM_ENGINE_EXACT (Nov 19, Andrew: the shot simulator must match the
-- engine exactly, with separate rules for a pill's shell and a tank's
-- shell). cpf.simulate_shot* fly a pill's shell at utilCalcAngle (the
-- pill's own aim) for pill_fire_length squares, and the tank test in
-- simulate_shot_with_tanks uses the engine's hit circle (tank_hit_radius)
-- and the engine's float shell length. false = the old answers: atan2 angle
-- for a pill too, PILLBOX_FIRE_DISTANCE, a 128 box and whole squares in the
-- tank test. KEEL / MAST: false.
M.SHOT_SIM_ENGINE_EXACT = true
-- PT2_TANKSHOT_BLOCKERS (Nov 19, Andrew: v2 cast item 5). The v2 shadow's
-- tank_shot (our own shell at the pill) also stops where the engine stops
-- it: on a boat square, and on any other tank this bot can see (no
-- cheating), where it is now, on the engine's hit circle (tank_hit_radius).
-- A team mate's tank stops it too, as in the engine (shellsCalcCollision
-- skips only the shooter's own tank). false = walls, pills, bases and
-- planned blockers only. KEEL / MAST: false.
M.PT2_TANKSHOT_BLOCKERS = true
-- PT2_CHAIN_CLAIM (Nov 18, Andrew: "someone doing a double pill needs to
-- broadcast & claim BOTH pills"). A HELM 2v2 replay: pills 13 and 14 side
-- by side; one ally took 14, the other a 13+14 double take, and each claim
-- named only its target, so both went in. true = a v2 chain sends
-- "/info pch <target> <id> ..." and an ally's claim on a pill counts
-- whether it is their target or a chain pill. Two claims on one pill: the
-- engaged bot keeps; both engaged: the target claim keeps; else the
-- ALLY_CLAIMED_STEAL_FRAC cost band, then the lower player number. The
-- loser yields its target, or plans its chain without the pill; pt2_dbl
-- gives no discount on a chain with a claimed pill (pt2_claim.lua).
-- false = claims name the target only.
M.PT2_CHAIN_CLAIM = true
-- PT2_C_EVAL (Nov 18, Andrew: "we need a C port of pill take v2"): true =
-- pilltake_v2_old.evaluate runs the C copy (brains/GoalHunter/c/gh_pt2_old.c) when
-- the exe has it (global gh_pt2_old). The C gives the same result as the Lua
-- (parity test test_gh_pt2_old_parity), only faster. An older exe (Bot Host)
-- has no gh_pt2_old and runs the Lua. false = always the Lua.
M.PT2_C_EVAL = true
-- PT2_EVALUATOR (Nov 23, Andrew's design): which pill take evaluator runs
-- (pt2_eval.lua picks it). "old" = pilltake_v2_old.lua (rays cast per ring
-- point on every run, the C copy gh_pt2_old.c with PT2_C_EVAL). "v2" =
-- pilltake_v2.lua (Andrew's strip design): the same ring points, but
-- angle masks from each pill's blocker wedges drop the points that cannot
-- pass before any shell is cast, and the walls are searched over every
-- set. Default "v2" from the bench (pt2_bench eval=both, 1399 cases): v2
-- finds a safe take in 105 cases where old finds none, old finds none that
-- v2 misses, and where both are safe the kills and the depth are the same.
-- KEEL / MAST: "old".
M.PT2_EVALUATOR = "v2"
-- PT2_EVAL_BY_TIER (Nov 23, P2): the capacity tier row's pt2_eval wins over
-- PT2_EVALUATOR (BRAIN_CAPACITY_LEVELS). Andrew approved Nov 23.
-- false = PT2_EVALUATOR at every tier (KEEL, MAST: there it is "old").
M.PT2_EVAL_BY_TIER = true
-- PT2_C_STANDABLE (Nov 21, F4): true = the C copy (gh_pt2_old.c) does the
-- inp.in_map, inp.stay_in, inp.standable and inp.buildable tests itself,
-- from its terrain and pill caches and the tables world_inp gives once in
-- inp.c_std. Same answers as the Lua functions (test_gh_pt2_old_parity), no
-- Lua call per square. An older exe skips inp.c_std and calls the Lua
-- functions. false = the C calls the Lua functions (KEEL, MAST).
M.PT2_C_STANDABLE = true
-- PT2_AFTER_SCAN_SPLIT (Nov 21, F2, Andrew's yes): the plan tick runs only
-- v1's shield.scan; v2 (build_inp and evaluate_group) runs on the next
-- brain ticks, in parts, over at most PT2_AFTER_SCAN_MAX_TICKS work ticks
-- (pt2_attack.split_step). The same answer as v2 in one go. The take waits
-- in its plan until v2 is done. This knob also keeps
-- goal._shield_scan_pending until goal._shield_scan is set, so a budget
-- kill inside v2 does not leave the take with no plan; the same part
-- killed SHIELD_SCAN_BLACKLIST_TRIES times keeps v1's plan. false = v2 in
-- one go on the plan tick, the flag cleared before it (KEEL, MAST).
M.PT2_AFTER_SCAN_SPLIT = true
-- Work ticks for the split v2 run at most. Andrew's value (Nov 21): "it's
-- fine if it takes up to 5 ticks". A tick killed by the budget is not a
-- work tick.
M.PT2_AFTER_SCAN_MAX_TICKS = 5
-- PT2_SPLIT_ONE_PART_PER_TICK (Nov 23, Andrew's yes): the split v2 run
-- (PT2_AFTER_SCAN_SPLIT) runs at most one heavy part (a v2 evaluate, part
-- 1 and on) on each work tick. Part 0 (build_inp, light) may share a tick
-- with part 1. A run of n parts then takes n - 1 work ticks, and
-- PT2_AFTER_SCAN_MAX_TICKS does not squeeze the parts left into its last
-- tick. In a game the 3 heavy parts often ran on one tick (median 6.8 ms,
-- max 13.5 ms for the tick); one part is median 2.8 ms, max 7.5 ms. The
-- answer is the same. false = each work tick runs its share of the parts
-- left and more while the think is under the tick target, and the last
-- work tick runs all parts left (KEEL, MAST).
M.PT2_SPLIT_ONE_PART_PER_TICK = true
-- PT2_V2_SPLIT (Nov 23, Andrew's spec, P1): each heavy part of the split
-- run (one v2 evaluate) runs over up to PT2_V2_SPLIT_TICKS work ticks. The
-- evaluate keeps its state between ticks (a coroutine) and uses a work
-- budget per tick in points: ceil(2 x angle steps x rings / ticks); the
-- last tick runs what is left (pilltake_v2.slicer). The answer is the same
-- as the evaluate in one call; the drop and restart rules
-- (PT2_SPLIT_DROP, budget kills) are the same. Needs PT2_AFTER_SCAN_SPLIT.
-- false = each heavy part in one tick (KEEL, MAST).
M.PT2_V2_SPLIT = true
M.PT2_V2_SPLIT_TICKS = 5
-- PT2_WALL_MEMO (Nov 23, Andrew's spec, M1): v2's wall searches keep their
-- results across evaluates, by the search's whole input (pilltake_v2 WM),
-- one table per goal pill; a pill set or team change clears it. The
-- answer is the same. On the bench the memo hits 74% of the searches and
-- saves 73% of the search nodes, but the search is only 8% of the
-- evaluate (5.0 of 62 s): the keys cost 4.2 s and the kept results make
-- the other parts slower (the GC), so the evaluate is 21% slower in Lua
-- (75 s against 62 s). Proposal, awaiting Andrew's value: false (the spec
-- said true). false = no memo. KEEL and MAST have no row: the default is
-- their value (a row equal to the default fails test_preset_mast); a true
-- default needs both rows (false).
M.PT2_WALL_MEMO = false
-- PT2_WALL_MEMO_MAX: the memo's results in all; a new one past the cap
-- clears it all. The bench's peak is 17330 results (about 8 MB, 0.46 KB
-- each); a cap of 2000 clears 125 times and hits 2% only. Proposal,
-- awaiting Andrew's value.
M.PT2_WALL_MEMO_MAX = 20000
-- PT2_V2_C (Nov 24, P3): run pill take v2 in its C copy (gh_pt2_v2.c,
-- pilltake_v2.lua M.evaluate_c) when the exe has it. The result is the
-- one the Lua gives (test_gh_pt2_v2_parity), with PT2_V2_SPLIT too. An
-- older exe has no C copy and the Lua runs. false = the Lua copy.
M.PT2_V2_C = true
-- PT2_V2_CACHE (Nov 26, Andrew's design, speed only): v2's C copy keeps
-- the slow parts of each ring point from run to run of one target (one
-- slow cache entry per source and goal pill; pilltake_v2.lua pc_cache):
-- the filter, the shot test, the stub or the full record, and the plan.
-- score_fn, the sort, the band cut, score_of, rerank, leeway and the start
-- checks run fresh each run. A part is made again when a tank we see is
-- in the box of its shot walks. The entry is dropped when a pill, a base,
-- the shell rules or the terrain in its watch area (PT2_V2_CACHE_MARGIN)
-- change, or at
-- PT2_V2_CACHE_MAX_AGE_TICKS. A forest change only (cut or grown) drops
-- the kept plans and keeps the rest (PT2_FOREST_TRANSPARENT). A change of a
-- run input that the kept rays and square reads use (the builder dead or
-- back, the stay area, a shell rule) drops those rays and reads. With the knob
-- on, pt2_dbl keeps an entry when only our trees change (no v2 input).
-- false = a new cache for each group run, as before. MAST: false.
-- Default false (Nov 26, Andrew): this cache measured 9% slower than no
-- cache and used more memory; a per-pill cache is the next design.
M.PT2_V2_CACHE = false
-- PT2_V2_CACHE_MAX_AGE_TICKS: an entry older than this is dropped (a
-- backstop; the inputs above drop it first). pt2_dbl's PT2_DBL_CACHE_TICKS
-- (250) stays the refresh cadence: a refresh of a kept entry is cheap.
M.PT2_V2_CACHE_MAX_AGE_TICKS = 3000
-- PT2_V2_CACHE_MAX_ENTRIES: entries kept per source ("dbl", "take") per
-- player. When full (this or PT2_V2_CACHE_MAX_TOTAL_BYTES), a new goal pill
-- runs with no store and the kept entries stay; an entry goes when a drop
-- rule or the age drops it. A 2v2 on Chew Toy 3 has about 16 goal pills per
-- player in the shadow runs. Proposal, awaiting Andrew's value.
M.PT2_V2_CACHE_MAX_ENTRIES = 16
-- PT2_V2_CACHE_MAX_TOTAL_BYTES: the C store bytes of one source's entries
-- per player; no new entry past this. 0 = no cap. Proposal, awaiting
-- Andrew's value.
M.PT2_V2_CACHE_MAX_TOTAL_BYTES = 160 * 1024 * 1024
-- PT2_V2_CACHE_MAX_BYTES: an entry's C store past this many bytes is
-- cleared (its points and plans are made again). 0 = no cap. Proposal,
-- awaiting Andrew's value.
M.PT2_V2_CACHE_MAX_BYTES = 32 * 1024 * 1024
-- PT2_V2_CACHE_MARGIN (Andrew's value, Nov 26): the entry's watch area
-- is the shooting disks (pill reach: PILL_RANGE + PT2_RANGE_MARGIN_WU) of
-- the watched pills, made this many squares wider. The watched pills: the
-- group's pills (the goal and its chain pills), and each pill within
-- reach + margin of a ring point. Each ring point (and its builder origin)
-- gets a disk of this many squares too, and each square a kept part read
-- (shot walks, square flags, builder walk boxes) is watched as well. A
-- terrain or base change in the watch area drops the entry (a forest
-- change only: the plans), a pill change there drops it, and a change
-- outside it drops nothing.
M.PT2_V2_CACHE_MARGIN = 3
-- PT2_V2_CACHE_TAKE: the real take (pt2_attack) uses the cache too ("take"
-- entries). false = only the shadow double-take runs.
M.PT2_V2_CACHE_TAKE = true
-- PT2_V2_CACHE_CHECK (log only): each cached group run is run again with
-- no cache in the same think; a PT2_V2_CACHE_CHK line says if the best
-- point, its plan, safe and kills are the same. Slow: for tests only.
M.PT2_V2_CACHE_CHECK = false
-- PT2_V2_CACHE_CHECK_NOMEMO (log only): with PT2_V2_CACHE_CHECK, the run with
-- no cache also skips the two walk memos (tank shot memo, aim_wide's clear
-- shots), as a run made for the store does.
M.PT2_V2_CACHE_CHECK_NOMEMO = false
-- PT2_V2_CACHE_CHECK_TWICE / _TMP (log only): with PT2_V2_CACHE_CHECK, run
-- the group with no cache once more (twice=), and with a new store that is
-- not kept (tmp=); each is set against the first run with no cache.
M.PT2_V2_CACHE_CHECK_TWICE = false
M.PT2_V2_CACHE_CHECK_TMP = false
-- PT2_V2_CACHE_DROP_LOG (log only, Nov 26): one PT2_V2_CACHE_DROP line
-- (stderr) per store lookup: the tick, player, source, goal pill, result
-- (kept, drop, new, full) and for a drop what changed (the pill or base
-- field, the squares with their old and new tiles, the rules, the age).
M.PT2_V2_CACHE_DROP_LOG = false
-- PT2_V2_CACHE_PART_LOG (log only, Nov 26): with the store on, the C marks
-- what each ring point, ray, plan and pill A level read (gh_pt2_v2.c
-- pc_part_make). A PT2_V2_CACHE_PART line per lookup says which parts the
-- changes since the entry's start hit; a PT2_V2_CACHE_XPART line per
-- evaluate says the same for that pill A's parts shared over goal pills.
-- It changes no result.
M.PT2_V2_CACHE_PART_LOG = false
-- PT2_DG_* (Nov 27, degraded search study, speed only; ALL OFF): cheaper
-- pill take v2 searches. Each one changes play, so none is on without
-- Andrew's yes. The study: D:/Development/pt2_prof_nov25/degraded.
--   PT2_DG_REUSE      banned and score_fn answers kept across the rings
--   PT2_DG_STEP       every Nth standoff point (1 deg each) only
--   PT2_DG_STAGGER    with STEP: the kept points move one per ring
--   PT2_DG_FINE       with STEP: a skipped point in a blocker shadow runs
--                     too (the centre wedges of each pill X in range)
--   PT2_DG_EARLY      stop after a ring whose safe best builds nothing
--                     (or is a chain)
--   PT2_DG_RINGS3     three rings: the second ring of the radii is left out
--   PT2_DG_LOCAL_WIN  deg: only the points this near the last best of the
--                     same player, source and A; a full run each
--                     PT2_DG_LOCAL_EVERY runs, after a run with no safe
--                     take and after 200 ticks
--   PT2_DG_KCAP       the wall search builds at most this many blockers
--   PT2_DG_TRIES      at most this many plan confirm tries; with KCAP or
--                     TRIES a run with no safe best runs again in full
-- A number knob is off at 0. The shadow harness (log only, the played game
-- stays the same) is the env var WINBOLO_PT2_DG_SHADOW=1 (pt2_dgshadow.lua).
M.PT2_DG_REUSE = false
M.PT2_DG_STEP = 0
M.PT2_DG_STAGGER = false
M.PT2_DG_FINE = false
M.PT2_DG_EARLY = false
M.PT2_DG_RINGS3 = false
M.PT2_DG_LOCAL_WIN = 0
M.PT2_DG_LOCAL_EVERY = 8
M.PT2_DG_KCAP = 0
M.PT2_DG_TRIES = 0
-- PT2_RING_SHADOW (Nov 29, ring study, LOG ONLY, off): when a played pill
-- take v2 group picks a point on an inner ring (7.0 or 6.6), run two
-- copies of its inp in the same tick: a control with the played rings and
-- a shadow with only the outer rings (7.4, 7.2; nudge and the rest the
-- same), and log one PT2RS line (pt2_dgshadow.ring_run). The played game
-- stays the same, and the copies' time is left out of clock_us. In a DS:
-- -bot-init "0-7=<init.lua>[cfg=PT2_RING_SHADOW=true]". Env
-- WINBOLO_PT2_RING_SHADOW=1 also turns it on, but only where the brain
-- sandbox keeps os.getenv (--allow-unsafe-brains, BrainTest). Study:
-- D:/Development/pt2_prof_nov25/ringshadow.
M.PT2_RING_SHADOW = false
-- PT2_RING_DUMP (Nov 29, ring pictures, LOG ONLY, off): with
-- PT2_RING_SHADOW, each PT2RS line also writes the facts for a picture of
-- the case (the terrain window, the pills, every ring point's result, the
-- shells near the played bearing: pt2_dgshadow rd_body), on copies in the
-- same tick. PT2_RING_DUMP_DEG: the window (deg) around the played bearing
-- that gets the shells and rays. Tools: D:/Development/pt2_prof_nov25/ringshadow/pics.
M.PT2_RING_DUMP = false
-- PT2_ONE_RING_WALK (Nov 29, OFF; only the shadow below runs it so far):
-- one ring + an inward walk per bearing. Each bearing's 7.4 point is
-- scored as today (nudge too); when it is good (safe after the leeway
-- pass, kills >= the run's need) that bearing is done. Else the same
-- bearing on 7.2, then 7.0, then 6.6, up to the first good point. Every
-- point scored stays a candidate; the rank is today's. The need: 2 for a
-- chains-only run (pt2_dbl, a non-goal start pill), else 1 + the hostile
-- pills within reach of A, at most PT2_MAX_CHAIN. A point the lazy
-- single search does not plan is not good (its bearing walks on).
-- gh_pt2_v2.c orw_need_of / orw_mark, pilltake_v2.lua M.orw_need.
M.PT2_ONE_RING_WALK = false
-- PT2_ONE_RING_WALK_SHADOW (Nov 29, LOG ONLY, off): for every played v2
-- group (pilltake_v2.job_done) run two copies of its inp in the same
-- tick, a control (today's rings) and the walk (one_ring_walk on), and
-- log one PT2OW line (pt2_dgshadow.ow_run). The played game stays the
-- same; the copies' time is left out of clock_us. In a DS: -bot-init
-- "0-7=<init.lua>[cfg=PT2_ONE_RING_WALK_SHADOW=true]". Study:
-- D:/Development/pt2_prof_nov25/onering.
M.PT2_ONE_RING_WALK_SHADOW = false
M.PT2_RING_DUMP_DEG = 60
-- PP_FRONT_C (Nov 25, speed only): pill_portfolio's front tests
-- (on_front_line, near_front, the aggro neighbour count) run in C
-- (braincore.c) on the same influence grid. The same answers. Measured
-- Nov 25 (19 arena games, 548 replans): replan 1.20 to 0.87 ms mean
-- (-28 %), p95 4.13 to 1.82 ms.
-- false = the Lua loops over cpf.influence_at.
M.PP_FRONT_C = true
-- INF_SKIP (fa1d900c8, speed only): the influence grid is built again only
-- when its stamp list or the tail can change; otherwise the last complete
-- grid is kept. The same grid. false = the grid is built on every think,
-- as in 2.2.1. MAST: false.
M.INF_SKIP = true
-- SHIELD_SCAN_PENDING_SURVIVES_V2 (Nov 22, Andrew: "Fix it"): with
-- PT2_AFTER_SCAN_SPLIT off, v2 runs in one go on the plan tick. true: keep
-- goal._shield_scan_pending until goal._shield_scan is set, so a budget kill
-- inside v2 keeps the take in its plan; the next tick takes v1's answer from
-- v1's cache and runs v2 again; after SHIELD_SCAN_BLACKLIST_TRIES kills on
-- the same scan key v1's plan stands (pt2_attack.one_go). false = the flag
-- cleared before v2, so a kill there left no plan and the tank drove in
-- with no walls (20261121_002624 bot1 t=9247) (KEEL, MAST).
M.SHIELD_SCAN_PENDING_SURVIVES_V2 = true
-- PT2_V2_FIRST (Nov 23, Andrew's yes): on a protected take with v2 on
-- (PILLTAKE_V2_EVALUATOR) v2 runs before v1's shield.scan, and the scan runs
-- only when v2 gives no safe point, errors or gives up. v2 drives most
-- protected takes, and v1's answer then only fed the side-by-side log, so
-- the scan's cost on the plan tick is saved. When v2 drives, the plan is
-- the same as before: v1's standoff, the one part of v1's answer v2's
-- plan kept, is the goal's own standoff. A debug run with the PT2_CMP log
-- or a pt2_* BrainTest layer on keeps the old order (both need v1's
-- answer). The fallback scan runs on the tick v2 gives up (with
-- PT2_AFTER_SCAN_SPLIT, a few ticks after the plan tick, so on a newer
-- world) and keeps the scan cache, the budget-kill blacklist and the crash
-- catch. false = v1's scan first on every take (KEEL, MAST).
M.PT2_V2_FIRST = true
-- BLITZ_NO_DOUBLE_TAKE (Nov 22, Andrew: "No blitzes with double takes!
-- double takes need pills to target specific directions so other players
-- will throw it off"). true = a take under a double-take plan is never a
-- blitz (pt2_dbl.no_blitz): its own v2 plan kills 2+ pills, or this bot's
-- double-take cache qualifies on the pill with no ally claim on a chain
-- pill. Latched on the goal. The take opens no call (an open one closes),
-- squad status "dbl" sends committed soldiers away, a blitz leader drops
-- the blitz before GO and finishes solo with the plan, the bot answers no
-- call on the pill (availability "dbl"), and BLITZ_SWITCH does not pull it
-- to another pill. A blitz-only bot is not changed. false = old rule.
-- KEEL / MAST: false.
M.BLITZ_NO_DOUBLE_TAKE = true
-- PT2_CAPTURE_FILE (debug only): a file path. When set, every v2 evaluate
-- appends its inputs and the Lua result to the file, for the parity test
-- cases. "" = off.
M.PT2_CAPTURE_FILE = ""
-- PT2_PROF_LOG (log only): true = each double-take run times its parts
-- (the Lua around the v2 calls, every C part and callback) and writes a
-- PT2_DBL_PROF line to print2 (debug only). Each v2 evaluate and take plan
-- also writes a plain PT2EVAL / PT2PLAN line to stderr, with or without
-- -brain-debug. The timers cost time, so it is off by default. It does not
-- change any result.
M.PT2_PROF_LOG = false
-- PT2_CPROF_LOG (log only, with PT2_PROF_LOG): true = each v2 evaluate
-- writes the C evaluator's section table of that evaluate to stderr as one
-- PT2ZONES line (name=calls/us, most time first), with or without
-- -brain-debug. Add the lines of a game to get the game's table. Off by
-- default. It does not change any result.
M.PT2_CPROF_LOG = false
-- PT2_PROF_ZONES (log only, with PT2_PROF_LOG): false = time each evaluate
-- (PT2EVAL ms) with the C section profiler off, to see what the profiler
-- itself costs. The section columns (walks, c_ms) are then 0. It does not
-- change any result.
M.PT2_PROF_ZONES = true
-- REPLAN_PROF_LOG (debug or -brain-profile-log only): true = each goal
-- replan times its parts (replan_prof.lua: the pool evaluators, goals,
-- path searches, threat, ...) as self times and writes a REPLAN_PROF line;
-- REPLAN_PROF_GAME (the game's sums) every REPLAN_PROF_GAME_EVERY
-- replans. The timers cost time, so it is off by default. It does not
-- change any decision.
M.REPLAN_PROF_LOG = false
M.REPLAN_PROF_GAME_EVERY = 10
-- SHOT_PATH_SKIP_DEAD_PILLS: v1's shot-path checks (attack.lua
-- standoff_shot_obstacle, attack_shield.lua score_aim outgoing ray,
-- pathfinder.lua pill_shots_clear) count only a LIVE pill (health > 0, not
-- in a tank) as an obstacle, as the engine does (pillbox.c pillsHitSlot).
-- Our own live pills still stop our shells. A dead pill on the line made
-- SANITY_REAIM fire and pushed the standoff away from the short line.
-- Andrew (Nov 17). false = a dead pill blocks (the old rule; KEEL / MAST).
M.SHOT_PATH_SKIP_DEAD_PILLS = true
-- BLOCKER_ORTHOGONAL_ONLY: a shield blocker (a wall or a dropped pillbox) only
-- on one of the four squares orthogonally next to the target pill, never a
-- diagonal one or one further out. The shield scan then always runs in Lua
-- (attack_shield.lua score_aim filters the squares). Per-bot: the Tutorial
-- turns it on for its Station 5A demo bot, so the take it shows matches the
-- one the player is taught. false = the old free choice (PRESETS.keel).
M.BLOCKER_ORTHOGONAL_ONLY = false  -- keel false
-- STAY_AREA: the bot stays inside a set of map-square rectangles. Every goal
-- whose target square is outside is rejected ("outside STAY_AREA"), the man
-- gets no build order outside, the shield planner skips outside squares, and
-- the bot's own path planner fences the area (one-square ring at cost 32767;
-- engine terrain never changes). Format "x1:y1:x2:y2", inclusive; several
-- rectangles joined with '/'. ',' and ';' cannot be used: the cfg= token
-- splitter eats them. Per-bot: the Tutorial sets it on its Station 7 bot.
-- "" = off, the old behaviour (PRESETS.keel).
M.STAY_AREA = ""  -- keel ""
M.SHIELD_SCAN_BLACKLIST_TRIES = 2    -- a shield.scan that starts but never completes (per-tick budget kill unwinds the whole think) leaves its attempt marker behind; after this many incomplete attempts on the SAME scan key, skip the scan and attack with the no-shield plan instead of livelocking on a scan that can't fit the budget
M.SHIELD_SCAN_BLACKLIST_TICKS = 250  -- blacklist expiry (~5 s): after this long the marker is dropped and the scan may be retried (the key changing ??? pill hp, our armour, standoff ??? also resets it immediately)
M.WALL_SHIELD_LGM_STUCK_TICKS = 150  -- same-tile timeout for LGM simulation (~3 seconds)
-- Last-wall early end: once the FINAL wall blocker is dispatched (LGM out
-- building it) and the estimated LGM round-trip ??? go to the slot + LGM_BUILD_TIME
-- + walk back to the tank ??? is <= this many ticks, count the build phase over and
-- let the take proceed while the LGM finishes the last wall in parallel. The
-- already-built blockers protect the tank. ~5 s @ 50 Hz. Only fires for the last
-- blocker of a multi-wall shield (>=1 other blocker already up).
M.PPT_LAST_WALL_EARLY_TICKS = 250

-- Base shield: build a wall between the base and a hostile pill while refueling.
-- Only when pill is calm (anger low enough that LGM can build before shots arrive)
-- and far enough that the LGM has time to get out and back.
M.BASE_SHIELD_MAX_ANGER = 0.3   -- pill anger must be below this
M.BASE_SHIELD_MIN_DIST  = 3     -- pill must be 3+ tiles away
M.BASE_SHIELD_BUILD_COST = 2    -- trees consumed to build the wall
M.BASE_SHIELD_REPAIR_COST = 1   -- trees to repair a half wall (engine LGM_COST_REPAIRBUILDING, lgm.h)
-- C.BASE_SHIELD_V2_* numbers (2026-12-06). Units: game ticks (gt, 20 ms);
-- the brain thinks once per gt (state.tick + 1 per think, init.lua;
-- src/bolo/internal/tank.h:122-126), so gt = brain ticks, factor 1.
-- Wall life: a full wall takes 5 hits (the first makes it a half wall with
-- life BUILDING_LIFE 4, building.h:49; each hit takes 1, rubble at 0,
-- building.c:108-119). A map-start half wall takes 4.
M.BSV2_WALL_LIFE         = 5
M.BSV2_REPAIR_AT_HITS    = 4    -- Andrew Dec 6: repair after hit 4 (1 hit left), one trip to full
M.BSV2_REPAIR_AT_HITS_SHORT = 3 -- fallback under BSV2_REPAIR_LATE_MIN_IV: repair after hit 3
-- Interval for the hit-4 repair: step on STEP_ON_HI (2) + ONSQUARE_GT (35)
-- + the fire-detect lag BSV2_FIRE_SAME_GT (3) + 10 gt spare = 50.
M.BSV2_REPAIR_LATE_MIN_IV = 50
M.BSV2_REPAIR_MIN_IV     = 45   -- spec: repair only with this interval or more (gt)
-- BSV2_REPAIR_ONE_LEFT (2026-12-11, Andrew): drop the hit-3 repair. A half
-- wall is always repaired after hit BSV2_REPAIR_AT_HITS (1 hit left): the
-- builder needs only one gap between landings long enough for his trip,
-- and repairing every 3 hits means 1/3 more trips, so more builder
-- exposure. Faster pills too: the fixed BSV2_REPAIR_MIN_IV gate becomes
-- the trip's need, STEP_ON_HI + ONSQUARE_GT + FIRE_SAME_GT + our order
-- delay from info.ping_ms, (ping + 10) / 20 gt as the engine splits it
-- (base_shield_v2 M.repair_min_iv; 40 gt with no lag). No new
-- numbers. false = the old rule (hit 3 under BSV2_REPAIR_LATE_MIN_IV, gate
-- 45). KEEL / MAST: false.
M.BSV2_REPAIR_ONE_LEFT   = true
-- BSV2_REPAIR_AT_ONCE (2026-12-11, Andrew: "just make it repair after the
-- fourth wall hit"; arenas ex9_iv42_on / ex9_iv47_on). The hit-4 repair
-- must put the builder on the wall square just after hit 4 lands and off
-- it before hit 5. With the pill beside the wall the shell lands in its
-- fire tick (it starts shell_start_add steps out), so the brain sees hit 4
-- only after it landed, and the walk (15) plus the time on the square
-- (35) does not fit before hit 5 (42). The old gate waited for the hit-4
-- count, then sent in the gap before hit 5 (t=601, hit 5 at 606): the man
-- came to rubble and died on the rebuilt wall. true => (base_shield_v2
-- M.needs_repair, M.gate, M.track, M.verdict):
--   * a half wall with BSV2_REPAIR_AT_HITS - 1 hits is repair work, and
--     the gate sends when the man steps on just after the landing of hit
--     BSV2_REPAIR_AT_HITS (the gate's own step-on window, timed from the
--     last landing plus the interval): the send can come before that hit
--     lands;
--   * no repair send whose step-on follows a landing that leaves the wall
--     rubble (a late send): the man waits in the tank;
--   * the fire that is seen in the same tick as the full wall turns half
--     (the shell landed in its fire tick) is that first hit, not a second
--     one (it was counted twice, so the repair came one hit early);
--   * a no_rebuild leave waits while the builder is out (he walks back to
--     a tank on the pad, not to one driving away).
-- No new numbers. false => the old rules. KEEL / MAST: false.
M.BSV2_REPAIR_AT_ONCE    = true
-- BSV2_NO_REACH_LIMIT (2026-12-11, Andrew: "2s seems good"; arenas
-- ex21_noreach_on / _off). While the tank refuels on a base behind a planned base
-- shield wall, the wall job can be held with why=no_reach (no walk path
-- for the builder to the wall square, builder.lua
-- base_shield_sustain_decide). Nothing ended that wait: the tank sat on
-- the base while the pill hit it (ex16_riverNW, armour 25 -> 3). true =>
-- BSV2_NO_REACH_WAIT_GT brain ticks after the first no_reach hold the
-- tank gives up on the wall: BSV2.leave (the tank leaves, the old refuel
-- rules), and the base is blocked REFUEL_UNUSABLE_BLOCK_TICKS (the 30 s
-- unusable-base block, refuel_fire_fallback.abort_block_ticks). The v2
-- schedule holds the job why=gate between shell gaps, so the reach check
-- runs only a tick or two each pill interval: those gate holds keep the
-- count. It resets when the wall passes the reach check (sent, or held
-- refused / shell_due), the wall stands, or the tank leaves the base.
-- false => the old rule (wait). KEEL / MAST: false.
M.BSV2_NO_REACH_LIMIT    = true
M.BSV2_NO_REACH_WAIT_GT  = 100  -- Andrew Dec 11, "2s seems good"; 50 brain ticks = 1 s
M.BSV2_ONSQUARE_GT       = 35   -- spec: builder time on the wall square (lgm_build_ticks 20, lgm.c:1005, plus the step on and off)
M.BSV2_STEP_ON_LO        = 1    -- spec: step onto the square 1..2 gt after a landing
M.BSV2_STEP_ON_HI        = 2
M.BSV2_LEAVE_IV          = 12   -- spec: under this interval (gt) the tank leaves the pad
M.BSV2_TREE_RESERVE      = 3    -- spec: trees kept for the shield
M.BSV2_TREE_TARGET       = 12   -- Dec 6: harvest in the repair gaps while under this (one gap trip
                                --   gives lgm_gather_trees 4, a repair costs 1: 12 = 12 repairs or 6
                                --   rebuilds banked if the forest goes; well under the 40 cap)
M.BSV2_HARVEST_GT        = 44   -- Fable's figure for one harvest on the square (no engine line found)
M.BSV2_FARM_TRIPS        = 1    -- Dec 6: harvest trips per gap between wall jobs (was 1 per shield):
                                --   the builder is home most of the gap, the trees come in over the cycles
M.BSV2_FARM_SPARE_GT     = 15   -- Dec 6: the gap trip ends this long before the repair walk must
                                --   start: fire-detect lag BSV2_FIRE_SAME_GT 3 + 12 (~0.75 square
                                --   of LGM walk, 16 gt a square) for a detour or a late turn back
M.BSV2_BURST_CLEAR_WU    = 144  -- builder blast radius round a shell burst (lgm.c:642, 1679)
M.BSV2_BASE_GIVE_GT      = 46   -- gt between base armour gives (BASE_REFUEL_ARMOUR, bases.h:78)
M.BSV2_SHELL_GIVE_GT     = 7.5  -- gt between shell gives (BASE_REFUEL_SHELLS 7.5, bases.h:79; bases.c:2396 alternates 7 and 8)
M.BSV2_ANGRY_RECHECK_GT  = 100  -- an angry-pill skip blocks the base at least this long before a re-check
M.BSV2_BASE_GIVE_MIN     = 15   -- base armour needed for a give: BASE_MIN_ARMOUR 10 + BASE_ARMOUR_GIVE 5 (bases.h:71,75; bases.c:1244)
M.BSV2_LEAVE_HOLD_GT     = 300  -- 6 s refuel block on a base we left
-- BSV2_LEAVE_DROP_GOAL (2026-12-11, Andrew; ex9 iv42 off t=521..554, lag200
-- on t=1181..1255): a BASE_SHIELD_V2_LEAVE blocked the pad, but the
-- committed refuel_at_base goal stayed until a later refuel pass marked
-- the base _reject=blocked (refuel_hold stops the timer replan), so the
-- tank sat on the pad 33..74 thinks. true => the next think drops the
-- committed refuel goal on that pad at once (REFUEL_GOAL_REJECT ...
-- _reject=bsv2_leave) and replans. A builder who is out walks back to
-- the tank as usual; while he is out, BUILDER_SIM_TANK_MOVE's goal-change
-- re-sim keeps the old path when the new one gets him shot. false => wait
-- for the refuel pass (old). KEEL / MAST: false.
M.BSV2_LEAVE_DROP_GOAL   = true
-- PAD_LEAVE_SURVIVE_TURN (2026-12-11, Andrew picked option A: "leave only
-- if the tank can survive the turn"). With BSV2_LEAVE_DROP_GOAL the tank
-- left the pad at once on a BASE_SHIELD_V2_LEAVE why=last_hit, and the
-- exit (a ~180 degree turn on the pad next to the pill, then the drive out
-- of range) cost more armour than it had: arenas ex11_iv42 (left at armour
-- 8, died) and ex11_lagr (left at 4, one hit killed it; off refuelled to 6
-- and lived ~150 thinks longer); the angry-pill move (REFUEL_ANGRY_PILL_MOVE)
-- in ex10_safe_on left at 10, arrived at 5. true => before a pad leave
-- under pill fire (the base shield leave verdict, except enemy_tank, and the
-- angry-pill move) estimate the hits that land on the tank during the exit
-- (base_shield_v2 M.exit_estimate: turn at the engine turn rate and ramp,
-- drive out of the pill's range, the pill's interval and last fire, the
-- front wall's hits left take the shells of the turn). When the armour
-- cannot take them and staying still gains armour (the front wall stands,
-- the base can give), stay on the pad and keep refuelling (and repairing)
-- until it can. Once the leave is allowed, BSV2_LEAVE_DROP_GOAL still drops
-- the goal at once. No new numbers. false => leave at once (old). KEEL /
-- MAST: false.
M.PAD_LEAVE_SURVIVE_TURN = true
-- PAD_EXIT_AWAY (2026-12-11, Andrew ordered the fix; arena ex14_iv42_on).
-- After a base shield leave (BASE_SHIELD_SUSTAIN leave, t=605) the tank
-- faced the wall square west of the pad with the pill one square
-- south-west. The new route went east (a half turn); the tank turned the
-- short way, across the pill, and drove forward while it turned, so its
-- first move went west into (101,131), toward the pill; it died at
-- (106,131) t=764. true => from the leave until the tank is out of the
-- pill's range (or the exit time of base_shield_v2 M.exit_estimate is
-- over): no throttle while the tank faces toward the pill (brake, turn on
-- the spot by the side that does not sweep across the pill), drive
-- straight away from the pill when the route's next square lies toward it,
-- and turn the short way when the route turns the long way round
-- (base_shield_v2 M.exit_steer, from steering.lua M.steer). Only the pill's
-- square and our own tank. No new numbers. false => the route's keys (old).
-- KEEL / MAST: false.
M.PAD_EXIT_AWAY = true
-- BSV2_SHOVE_PARK_REF (2026-12-11, arena ex13_harvest_off): an ally's shell
-- hit the tank on the pad (t=2715) and shoved it off the covered park
-- point. From there the pill's ray missed the wall, so the harvest read "no
-- wall standing yet: free to go" and sent the farm with no gap check; the
-- wall fell with the builder away and the tank died on the pad. true =>
-- the shield's life for the harvest timing (farm_ok, repair_due) and the
-- stay/leave verdict is judged at the plan's park point (base_shield_v2
-- M.front_ref; no park point: the standing plan wall with the fewest hits
-- left); the shell landing (track, gate, exit estimate) still uses the
-- tank. Steering already drives the tank back to the park point. No new
-- numbers. false => the ray to the tank (old). KEEL / MAST: false.
M.BSV2_SHOVE_PARK_REF    = true
-- BSV2_OTHER_SHELLS (2026-12-11, arenas ex13_harvest_off / _helm): the
-- shield loop counted only the shield pill's fires. An ally charging the
-- pill fired down the pad's column: its shells took the half wall 3 hits
-- between two pill fires and hit the tank (HELM: killed it on the pad).
-- true => each visible non-pill shell is flown to its end (base_shield_v2
-- M.watch_other_shells, what a player sees on screen); a landing on a ring
-- half wall adds a hit (earlier repair, shorter wall life in the verdict:
-- the pill's and their interval together); landings on the tank give an
-- interval, and when it is BSV2_BASE_GIVE_GT or less (the base gives less
-- than they take) the verdict leaves (why=other_shells), the exposed rule
-- adds their rate, and PAD_LEAVE_SURVIVE_TURN does not hold (no gain). No
-- new numbers. false => pill fire only (old). KEEL / MAST: false.
M.BSV2_OTHER_SHELLS      = true
-- BSV2_EXPOSED_REBUILD_FIT (2026-12-11, arenas ex12_iv42_on /
-- ex12_lagr_on): after the wall's last hit the exposed tank stayed on the
-- bare pad while the plan had a wall to build and the builder lived, but
-- the send gate refused every gap (t=616 "rebuild why=gate quiet
-- walk=15+35>42") until a pill shell killed it (t=736). true => the plan
-- keeps the exposed tank only while a rebuild can pass the gate at this
-- interval (base_shield_v2 M.rebuild_fits: iv >= repair_min_iv and walk +
-- BSV2_ONSQUARE_GT <= iv - BSV2_STEP_ON_LO, or a forest square to clear, or
-- no wall missing); else the unshielded rule decides (leave when the pills
-- outshoot the base). PAD_LEAVE_SURVIVE_TURN never holds an exposed tank
-- (no front wall: no gain), so the two cannot deadlock. No new numbers.
-- false => stay while walls are planned (old). KEEL / MAST: false.
M.BSV2_EXPOSED_REBUILD_FIT = true
-- BSV2_PARK_BODY_FIT (2026-12-11, arena ex14_harv_on t=2238-2440): the
-- plan's park point was grid (1,1), (102.325, 131.325) on pad (102,131),
-- 83 wu from the wall (101,131). The tank is a circle of the tank_hit_radius
-- rule (112 wu) that the engine pushes out of every solid square (tank.c
-- tankNudgeBuildings), so it can never get there: it sat pressed on the
-- wall at x 102.438 (grid (2,1)) and never counted as arrived. When the
-- tank left that spot (a goal change, a shove), steering chased the point
-- it cannot reach and drove circles on the pad while the pill's shells hit
-- it. true => the plan ranks first the grid points where the tank's body
-- fits (fast_setup M.body_fit: walls, half walls, live pills, hostile
-- bases, and the plan's own wall square counted as solid); with none, the
-- old pick. Engine geometry, no new numbers. false => the old pick (it can
-- name a point the tank cannot reach). KEEL / MAST: false.
M.BSV2_PARK_BODY_FIT     = true
M.BSV2_HOLD_FIRE_BRADS   = 16   -- no shot when the gun is this close to the shield pill (256 brads a turn)
M.BSV2_RAY_CACHE_KEYS    = 8    -- pads x pills kept in the ray and plan caches
M.BSV2_FIRE_SAME_GT      = 3    -- two fire readings this close are one fire
M.BSV2_IV_MIN            = 6    -- shortest pill interval (pill_attack_min_ticks, live_physics.lua:53)
-- Builder speed (wu/gt) by square for the straight-line walk fallback
-- (bolo_map.h:93-101 MAP_MANSPEED_*; a zero square he builds on walks at
-- the base speed 16, lgm.c:947-949). The game walk uses cpf_lgm_travel_ticks_map.
M.BSV2_MAN_SPEED_ROAD    = 16
M.BSV2_MAN_SPEED_FOREST  = 8
M.BSV2_MAN_SPEED_SLOW    = 4

-- Basic pill capture (bpc) ??? circle-strafe attack inspired by human play.
-- Basic pill capture ??? "hardline" technique (from ErYan's replay):
-- Drive to standoff, park, face pill, pump shells.  After a few hits from
-- return fire, hard-turn away ??? the pill's predictive aim overshoots the
-- curve.  Retreat to base, refuel, return to finish.
-- Unified attack pill: curve-away evasion after taking hits
M.ATTACK_CURVE_AFTER_HITS = 2   -- actual return-fire HITS taken before the defensive swerve (one per tick our armour drops; charge/shoot/engage all count it the same way now ??? not armour points)
M.ATTACK_CURVE_TICKS      = 100  -- ticks of swerve dodge (2 seconds)
-- Run the same defensive swerve (ATTACK_CURVE_AFTER_HITS hits taken OR kill
-- locked) during the `charge` substate, not just engage/shoot_pill ??? so a
-- charging tank dodges return fire instead of driving straight in. The
-- deliberate no-dodge straight rush is the dedicated kill_hardline substate.
-- Flagged so it can be reverted to the old always-straight charge.
M.CHARGE_SWERVE_ENABLED   = true
M.ATTACK_RUSH_ARRIVE      = 1   -- mdist to pill to count as "arrived" during rush

-- Kill-rush fast path: a 1-HP, barely-provoked pill is a free kill. Skip the
-- careful standoff/shield planning and just drive point-blank and fire on the
-- first clear shot, eating whatever return fire the pill throws. Gated on
-- armour so we can afford the hits.
M.ATTACK_RUSH_MIN_ARMOUR  = 5     -- only rush when armour >= this (a 1-shot kill is near risk-free)
M.ATTACK_RUSH_MAX_ANGER   = 0.34  -- pill anger must be <= this (~one PILL_ANGER_BUMP)
M.ATTACK_RUSH_STANDOFF    = 1.5   -- tiles from pill center to park the point-blank charge

-- 2026-09-07: attack_pill's plan_position hold ("wait for the LGM to come back
-- before starting the angle sweep") had no exit for a man who is never coming
-- back. On Everard the man walked into a spot his straight-line engine walk
-- could not leave, the brain flagged state.lgm_stranded, and the take held in
-- plan_position for 79k ticks -- the tank never moved, so the danger field
-- never cleared, so the rescue that would have fetched him stayed suppressed.
-- A stranded man is exactly the case where waiting cannot pay off, so the hold
-- is skipped and plan_position proceeds (the rescue override, once un-stuck,
-- normally takes over anyway). No timeout is added -- a NON-stranded man that
-- is genuinely walking home is still worth waiting for, and every observed
-- freeze had the stranded flag set.
M.ATTACK_PP_HOLD_SKIP_STRANDED = true  -- false = hold even on a stranded man (pre-2026-09-07)
-- ATTACK_PP_HOLD_SAFE_SPOT (2026-12-11, g06 bot2 brain t=11215-11660): the
-- plan_position hold for a man out of the tank (attack.lua PP_HOLD_LGM) braked
-- the tank wherever it stood. In g06 that was (136,122), 3.6 squares from the
-- target pill #3, while a new builder walked back from his respawn: the tank
-- stood about 380 ticks and the pill hit it four times (40 -> 20 armour).
-- On: while it holds, the tank waits on the wait_for_lgm spot
-- (goals.pick_wait_spot: its own tile when that is safe and not under fire,
-- else the best safe tile toward the man). Logs PP_HOLD_SPOT. No new numbers:
-- the spot uses the WAIT_LGM_* values. Off: brake in place (KEEL, MAST).
M.ATTACK_PP_HOLD_SAFE_SPOT = true
M.HARDLINE_ENGAGE_RANGE   = 10    -- only switch to kill_hardline within this many tiles of the pill (PILL_FIRE_RANGE 8 + 2). Farther away, use the normal approach (which handles boats / disembark); the hardline land-rush only kicks in once we're near firing range.
-- On: the kill_hardline gate (1-HP pill, ATTACK_RUSH_MIN_ARMOUR,
-- ATTACK_RUSH_MAX_ANGER, blitz-only, HARDLINE_ENGAGE_RANGE) is tested again
-- each think in approach, aim and in_range_*, not only once at
-- plan_position: a tank that planned from far off rushes the 1-HP pill once
-- it is in range (Oil Rig, Nov 17). Andrew's yes (Nov 17). KEEL / MAST: false.
M.KILL_HARDLINE_RECHECK = true
M.HARDLINE_FIRE_AIM_TOL   = 8     -- kill_hardline fires only when the tank's heading is within this many degrees of the pill, so the shot we fire matches the pill-aimed line shot_path_clear validated (never lob a shell off-axis into a stray pillbox/base while driving).

-- Swerve durations (confirmed-kill swerve: pill dead or bullets_fired >= needed)
M.SWERVE_COVER_EXTEND_TILES = 0.5 -- swerve side-pick cover lines: extend the OUTER end (the 2-tile perpendicular sample point) this far further from the pill; the pill end stays the origin
M.SWERVE_TOTAL_TICKS      = 95  -- total swerve duration
M.SWERVE_TURN_TICKS       = 35  -- ticks of turning at start of swerve

-- Defensive swerve (pill still alive, took hits or crosshairs off): longer
M.SWERVE_DEFENSIVE_TOTAL_TICKS = 95
M.SWERVE_DEFENSIVE_TURN_TICKS  = 40

-- Early swerve exit: peel off before the full duration if no hostile shell is
-- actually heading at us and we aren't taking damage. The swerve's whole point
-- is dodging the pill's predictive return fire; if nothing is coming near, the
-- remaining straight portion is wasted time.
--   SWERVE_SHELL_NEAR_WU    ??? scan/awareness ring (viz): shells whose RELATIVE
--                             closest-approach to us is within this is shown.
--   SWERVE_HIT_RADIUS_WU    ??? the actual "will it HIT me" test: a shell whose
--                             relative closest-approach lands within this many WU
--                             of us connects, given how we're currently moving.
--                             The swerve stays ARMED while any shell will hit and
--                             ends the instant none do (we've dodged). Tank hit box
--                             is ~128 WU; 160 keeps a small safety margin.
--   SWERVE_ARM_TIMEOUT_TICKS ??? the swerve starts UNLOADED; if no shell is inside
--                             the circle (or predicted to land inside it) within
--                             this many ticks, nothing's incoming so the swerve
--                             finishes. Once ARMED it runs until the threat clears.
--                             ~1s @ 50Hz. (Replaces the old clear-tick early-exit.)
M.SWERVE_SHELL_NEAR_WU         = 400
M.SWERVE_HIT_RADIUS_WU         = 160
M.SWERVE_ARM_TIMEOUT_TICKS     = 50

-- Pill placement attack tactic
-- Place a friendly pill 1-5 tiles from a hostile pill.  The placed pill
-- auto-fires at nearby hostiles, creating a pill-vs-pill attrition war.
-- Tank adds DPS with its own shells to tip the balance.
-- From ErYan's replay: used for 12 of 14 pill captures (86%).
M.PILL_PLACE_DIST       = 2     -- ideal placement distance from target (tiles)
M.PILL_PLACE_DIST_MIN   = 1     -- minimum placement distance
M.PILL_PLACE_DIST_MAX   = 5     -- maximum placement distance
M.PILL_ENGAGE_DIST      = 6     -- tank shooting distance during pill-vs-pill engagement
M.PILL_CHAIN_MIN_HP     = 5     -- don't place a pill with less than this HP (dies too fast)
M.PILL_VS_MULTI_PENALTY = 1.5   -- expected attrition multiplier vs 2+ hostiles
M.PILL_PLACE_TREE_COST  = 4     -- trees consumed to place a pill (LGM_COST_PILLNEW)
M.PILL_PLACE_TIMEOUT    = 400   -- ticks to wait for LGM to place pill before giving up

-- Seek-trees: when carrying pills we can't afford to place (each needs
-- PILL_PLACE_TREE_COST wood) and we're out of trees, travel to a SAFE forest and
-- harvest instead of deadlocking on a build we can't pay for. The search is
-- map-wide (expanding rings) and prefers the nearest LOW-THREAT forest ???
-- harvesting in enemy territory gets the LGM killed. Late game forest is scarce,
-- so radius is large and distance barely dents the priority: getting wood to
-- deploy carried pills is non-optional.
M.SEEK_TREES_MAX_RADIUS   = 120  -- expanding-ring search cap (near full map) ??? travel far if we must
M.SEEK_TREES_MAX_THREAT   = 8    -- threat.at above this = enemy territory, skip that forest
M.SEEK_TREES_THREAT_WEIGHT = 6   -- ring-score penalty per unit threat (bias to safer trees within a band)
M.SEEK_TREES_INFLUENCE_WEIGHT = 8 -- ring-score BONUS per unit of our influence (favor own-territory forest)
M.SEEK_TREES_MIN_INFLUENCE = 3   -- skip forest whose influence is below -this (clearly enemy territory)
M.SEEK_TREES_RING_SLACK   = 6    -- after finding a forest, scan this many more rings so a safer/friendlier (our-influence) one can still win (kept small ??? the ring scan is O(r^2))
M.SEEK_TREES_CACHE_TICKS  = 150  -- reuse the chosen forest for this many ticks (forest is static) so the map-wide scan runs rarely, not every pool re-eval
M.SEEK_TREES_BASE_COST    = 40   -- base pool cost of the seek-trees goal
M.SEEK_TREES_CARRY_DISCOUNT = 6  -- cost reduction per carried pill (6 pills = strong pressure)
M.SEEK_TREES_DIST_WEIGHT  = 0.4  -- token per-tile distance term (kept small so far forest still wins)
M.SEEK_TREES_MIN_COST     = 4    -- cost floor
M.PILL_PLACE_ENGAGE_AIM = 4     -- aim correction threshold for firing during engage

-- Gunsight
M.GUNSIGHT_MAX = 13.875 -- max sightLen (in half-map-squares); shells travel sightLen/2 map tiles. Pulled back ~1 pixel ??? TODO revisit when shell-hitbox-improvements aim fixes are merged to main

-- Dynamic flee threshold (engage substate)
M.FLEE_ESCAPE_COST_DIVISOR  = 50   -- escape path cost units per +1 armour flee buffer
M.FLEE_SLOW_TERRAIN_BONUS   = 3    -- extra armour buffer when standing on slow terrain

-- Cost-based goal selection (unified scoring ??? all goals compete on same scale)
M.GOAL_SWITCH_PENALTY      = 30    -- base cost added when switching to a different goal group
M.GOAL_TARGET_SWITCH_PENALTY = 15  -- cost added when same group but different target
-- Ally-claimed cost penalty: if any other bot is broadcasting the same
-- goal (matched by kind + target_id, or kind + mx,my for tile-keyed
-- goals) we add this penalty so we prefer a different objective.
-- attack_tank is exempt ??? tank threats are time-critical and locally
-- observed; a stale ally broadcast shouldn't pull us off a fight.
-- refuel_at_base uses a much smaller SOFT penalty (just steer us to a
-- different base when possible) since refuel is fungible: it is NOT in
-- _REJECT_POOLS, and instead pays ALLY_CLAIMED_REFUEL_PENALTY PER ally
-- already targeting the same base (added at eval in the pool-1 branch).
-- A closer / more-urgent bot can still pick a crowded base and then brake
-- beside it (wait_for_ally) rather than being hard-rejected off it.
M.ALLY_CLAIMED_PENALTY        = 10000
M.ALLY_CLAIMED_REFUEL_PENALTY = 100  -- per ally, soft (see pool-1 eval branch)
-- "Steal margin" used by the ally-claimed REJECT path on hard-pools
-- (2,3,4,5,6,7). We only REJECT our candidate when the ally's
-- broadcast cost is at least this many units below ours; within the
-- band both bots keep the candidate so a 1-unit cost flicker (caused
-- by broadcast tick lag / cache freshness mismatch) can't flip the
-- yield direction every tick.
M.ALLY_CLAIMED_STEAL_THRESHOLD = 100   -- (legacy additive band; superseded by the ratio below)
-- Ratio-based steal band: a challenger must be at least this fraction cheaper
-- than the current holder to take over a claimed goal. Scale-invariant, so it
-- behaves the same for cheap pill captures (~20-40) and expensive base
-- captures (~1000s). 0.10 = "must be >=10% cheaper to steal".
M.ALLY_CLAIMED_STEAL_FRAC      = 0.10
-- capture_pill override: a drive-over grab has no sunk investment (no shells,
-- no setup), so essentially ANY cost edge should win the pickup ??? the closer
-- bot grabs it, the other re-routes for free. 0.01 = ">=1% cheaper steals".
-- (The killer-priority window and reposition guards still trump this.)
M.ALLY_CLAIMED_STEAL_FRAC_CAPTURE = 0.01
-- ALLY_CLAIM_TIE_ETA (Andrew 2026-12-11, g06 bot3 t5081: "their costs were
-- the same and bot3 is much closer"). Two attack_pill claims on one pill
-- whose costs are inside the ALLY_CLAIMED_STEAL_FRAC band: the bot with the
-- shorter path to its firing spot (cost_cache _spot, the Dijkstra path cost
-- tank -> spot) wins. The lower player number decides only when both paths
-- are equal. An engaged bot (past approach) still keeps the pill first.
-- true = the claim sends its path as "eta=" on /info extra; a dual hold in
-- the band settles by path; a challenger in the band with the shorter path
-- asks for the pill (stq carries its path) and the holder grants it; the
-- chain claim (pt2_claim.keep) settles its band the same way. false = the
-- band goes to the lower player number (dual hold, chain claim) or stays
-- with the holder (challenger). Log: SYNC_P6 / STEAL_REPLY / PCH_* reasons
-- "eta". KEEL / MAST: false.
M.ALLY_CLAIM_TIE_ETA = true
-- 2026-10-11 (Andrew; Virus horde): true = an ally's claim on an attack_pill
-- (pool 6) or attack_base (pool 7) target never rejects ours, so any number
-- of bots may pick the same pill or base (goals.lua sync_ally_claimed_rejects,
-- the same keep as "noclaimdead" gives pool 4). No steal request is sent and
-- nobody yields. The blitz_full reject on an open blitz still applies.
-- false = today: one bot (or one blitz) per target.
M.ATTACK_CLAIM_SHARE = false
-- ?????? attack_pill steal NEGOTIATION (stq / sta / str verbs) ??????????????????????????????????????????
-- A cheaper challenger no longer silently takes over an ally's pre-commit
-- attack_pill (the loser stayed committed as a zombie co-attacker ???
-- 20260713_010904_1 t=5022, three bots soloing pill #5). Instead it ASKS:
--   stq <pid> <to> <cost>  "I want to steal this from you, my score is N"
--   sta <pid> <to> <cost>  holder accepts (re-evaluated score Y) + yields
--   str <pid> <to> <cost>  holder rejects (re-evaluated score Y)
-- A holder past "approach" is NEVER stealable ??? it's already moving into
-- position. Only plan_position/approach holders can be asked.
M.STEAL_REQ_COOLDOWN   = 150 -- ticks between requests for the same pill (after send or a reject)
M.STEAL_GRANT_TTL      = 250 -- ticks a received accept stays valid in goal selection
M.STEAL_REPLY_DEADLINE = 20  -- holder answers with its cached score at latest after this many ticks
M.STEAL_REEVAL_MAX_AGE = 40  -- cached pool-6 score older than this defers the reply (waits for a fresh re-eval)
M.STEAL_YIELD_BLOCK    = 300 -- after yielding, don't re-pick that pill for this long (covers the gap until the winner's claim broadcast lands)
-- TARGETED STEAL REQUESTS + EARLY YIELD RELEASE (20260903_193428_1 bot3,
-- t=1266-1270). p4 sent bot3 two steal requests back to back -- `stq 4 3 188`
-- and `stq 0 3 379` -- while p4's own goal was attack_pill #5 and stayed #5 the
-- whole time (it was the commander of the pill-5 blitz). Bot3 yielded both, and
-- its pool 6 then showed pills #0 and #4 ally_claimed by p4 for the full
-- STEAL_YIELD_BLOCK (still up at t=1487) for takes p4 never went near.
-- VARIANT (c) fixes the two mechanical halves of that and nothing else:
--   * a request now goes out only for the row goal selection would actually
--     pick if the claim were lifted, at most one per replan;
--   * a yield block ends the moment the stealer's own advert shows it on
--     something else.
-- The prices on the wire stay the RAW cost_cache costs both sides always
-- traded -- no competed totals, no commitment adjustment, no `cq=` tag --
-- so ALLY_CLAIMED_STEAL_FRAC keeps deciding on exactly the numbers it used to.
M.STEAL_YIELD_RELEASE_GRACE = 60  -- ticks after a yield before a stealer's advert may release it (same incident: the yield block outlived the steal by 200+ ticks). One replan interval plus slack, so the stealer gets a full replan to pick the pill up -- its /info state is event-driven and only re-sends on a goal CHANGE, so its pre-yield goal would otherwise read as "went elsewhere" the very next tick
-- DEPRECATED / unused: the refuel ally-claim FCFS reject (and its
-- far-claimer override) was replaced by the SOFT per-ally cost penalty
-- (ALLY_CLAIMED_REFUEL_PENALTY). Refuel is no longer in _REJECT_POOLS, so
-- there is no first-come claim to override. Kept only to avoid a nil
-- lookup if any stale reference survives; safe to remove later.
M.REFUEL_CLAIM_FAR_TILES       = 10
M.GOAL_COMMITMENT_PER_TICK = 0.5   -- extra switch penalty per tick spent on current goal
M.GOAL_COMMITMENT_CAP      = 75    -- max commitment penalty (reached after 150 ticks / 3s)
-- COMMIT_RELEASE_ON_DONE (Andrew, 2026-12-05; 20261205_155332 shakedown chew
-- bot1 t=14797): the bot sat ~300 ticks on refuel_at_base #2 with armour 40,
-- shells 22-24 and a pill in hand. Its own refuel row said notlow, yet every
-- challenger paid the full commitment (75) to leave, so place_pill_strategic
-- (base 0.8) priced at 119.7 and lost. With this knob, while the CURRENT goal
-- is refuel_at_base, shells > SHELLS_LOW and armour has reached the armour
-- target the refuel block finishes at (state.armour_target, or ARMOUR_COMBAT
-- under the yield-to-ally cap), or the tank stands on a goal base with no
-- usable armour (goals.commit_release), the commitment is 0 for every
-- candidate. Peer review PR #664: "not low" (armour > ARMOUR_LOW) left
-- half filled and bounced after one hit. GOAL_SWITCH_PENALTY,
-- GOAL_TARGET_SWITCH_PENALTY, the ratio bar and the history penalty stay.
-- Log line: COMMIT_RELEASE. false = the old commitment (KEEL, MAST).
M.COMMIT_RELEASE_ON_DONE   = true  -- Andrew, 2026-12-05
M.REFUEL_FULL_COST_MULT    = 8.0   -- pool-1 cost multiplier ceiling when tank is between low and full thresholds; applied at goal-selection time so stale cache costs scale with current state. Ramp is QUADRATIC in fill (see refuel_shape): gentle when genuinely low (fill 0.3 ??? ~??1.6), punishing when nearly full (fill 0.9 ??? ~??6.7) so a near-full tank prices refuel out of contention against real goals (20260703_221238 t=24898: old linear ??3 gave a full-armour/60%-shells tank refuel at ~??2.2 ??? cheap enough to read as top priority). At max fullness the entry is skipped entirely.
-- Refuel dynamic cost shaping (applied live every tick at competition time so
-- the bot can peel off to a closer opportunity as armour/shells climb):
--   final = (cached + BASE_COST - BONUS * deficit_ratio) * full_mult
-- deficit_ratio = max((ARMOUR_LOW - armour)/ARMOUR_LOW, (SHELLS_LOW - shells)/SHELLS_LOW)
M.REFUEL_BASE_COST         = 45    -- flat floor so refuel-at-own-base isn't ~0
M.REFUEL_DEFICIT_BONUS     = 25    -- max discount when fully depleted
-- "Gotta share" scarcity shaping. REFUEL_FULL_COST_MULT (above) is the cost of
-- topping off PAST the LOW watermarks (SHELLS_LOW=20 / ARMOUR_LOW=15) toward
-- target. We steepen that ramp when the team is starved for bases, so a bot
-- leaves near the floor (~20 shells / ~15 armour) to free the base for
-- teammates, and keep it gentle (fill toward target) when bases are plentiful.
-- scarcity = 1 + RATIO_K*max(0, team_tanks/friendly_bases - 1) + LOCAL_K*nearby_allies
-- effective top-off mult = 1 + fill??*(REFUEL_FULL_COST_MULT-1)*scarcity
M.REFUEL_SHARE_ENABLED      = true
M.REFUEL_SHARE_RATIO_K      = 1.5  -- how hard base-scarcity (team tanks per friendly base, over 1.0) steepens the top-off ramp. Losing game (few bases, many tanks) => leave at the floor. 0 disables the ratio term.
M.REFUEL_SHARE_LOCAL_K      = 0.5  -- extra ramp per teammate currently within REFUEL_SHARE_LOCAL_TILES (more bots crowding this base now => leave sooner)
M.REFUEL_SHARE_LOCAL_TILES  = 20   -- tiles; an ally tank inside this counts as "locally competing" for the base
M.REFUEL_SHARE_SCARCITY_CAP = 8.0  -- clamp on the scarcity multiplier so the ramp can't explode
M.REFUEL_BASE_HOP_PENALTY   = 500  -- while standing ON a refuel base, every OTHER base costs +this, so an ally claiming our base (ally_claimed) can't bounce us off mid-refuel ??? we finish here. A depleted current base is rejected upstream, which still frees us to move to another base.
-- Mines: never hold the bot at base (REFUEL_MIN_MINES=0 ??? mines never count as
-- "need"), and topping mines past REFUEL_MINE_FREE adds an exponential staying-
-- cost so a mine-rich tank leaves sooner. cost = WEIGHT*(BASE^(mines-FREE) - 1).
M.REFUEL_MIN_MINES         = 0     -- mines below this still count as a refuel need (0 = never wait for mines)
M.REFUEL_MINE_FREE         = 5     -- mines up to here add no staying-cost
M.REFUEL_MINE_HOARD_BASE   = 1.3   -- exponential base for the per-extra-mine cost past FREE
M.REFUEL_MINE_HOARD_WEIGHT = 8     -- scale on the exponential mine-hoard cost term
-- 2026-09-06. The mine-hoard staying-cost above is an EVICTION lever, not a
-- toll on resupply: it exists to stop a tank parking on a pad purely to load
-- mines. With this flag on it is WAIVED (charged 0) while the tank is still
-- below a target (armour < armour_target or shells < shell_target) AND the base
-- it is parked on still holds at least REFUEL_MIN_STOCK of that same supply --
-- i.e. while the base can still give the tank something it actually came for.
-- At both targets, or on a base that has run dry of everything the tank still
-- needs (a base with nothing left but mines), the term applies in full and
-- still evicts. Incident 20260905_231835 bot2 t=67674: 35 armour, 20 shells,
-- 23 mines standing on base #4 priced refuel at 48 + 891.6 = 939.6, defend_pill
-- took it at 187, and the tank left the pad short of BOTH targets purely
-- because of the mines it was carrying -- then off the pad the same base
-- priced 48 again, so it hopped straight back.
M.REFUEL_MINE_HOARD_NEEDS_SUPPLY = true  -- waive the mine-hoard surcharge while the base can still supply a resource we're short of
M.ANGRY_PILL_AT_BASE_PENALTY = 200 -- added to pool-1 cost when an angry hostile pill is in fire range of the base
-- 2026-09-06. Refuel CANDIDACY, not refuel pricing. Before this flag a refuel
-- row only existed while the tank was at/below a low watermark (ARMOUR_LOW 15 /
-- SHELLS_LOW 20). Once a tank was off the pad and above both lines the row
-- vanished, so the only way back to a base was to fall to 20 shells first --
-- and the top-off ramp below (REFUEL_FULL_COST_MULT) only ever ran for a tank
-- that was ALREADY holding a refuel_at_base goal (build_eval_queue keeps pool 1
-- alive for the active goal, and the goal finishes at armour_target /
-- shell_target, not at the low line). With this on, refuel is a candidate
-- anywhere below the dynamic full targets and the ramp prices it: at 30/40
-- shells that is base x2.75, which normally loses to real work -- which is the
-- point. The author's rule: "20 is a good number to be 'you're full enough, go
-- do stuff unless it's worth the cost to keep recharging'".
M.REFUEL_TOPOFF_CANDIDATE  = false -- refuel is a candidate below FULL, not only below LOW (false = low-only, the KEEL rule).
                                   -- Benched 2026-09-06 (6-4 for ON, neutral) and switched back OFF the same day:
                                   -- Andrew prefers the low-line rule with SHELLS_LOW 19. Switch kept for cfg= benches.
-- Critical-armour flee: when true, injects a cost=40 flee_to_base candidate
-- into pool 1 so the tank retreats to a safe base. When false (default),
-- relies on the normal pool-1 refuel candidate ??? REFUEL_DEFICIT_BONUS
-- pushes its cost very low at critical armour, so refuel_at_base usually
-- wins naturally without a dedicated flee path. Flip on if you see the bot
-- fighting instead of retreating when almost dead.
--   false  = off (normal refuel handles it)
--   true   = flee whenever armour <= the flee threshold (critical)
--   "no_builder_and_carrying_only" = flee to PROTECT CARRIED PILLS, scaled by a
--     haul-protection LEVEL (0..1) that reflects how badly we need to bail:
--       ??? builder DEAD, or committed OUT on a mission (LGM_MOVING) ??? the pills
--         can't be placed soon and are pure liability ??? FULL protection (1.0) at
--         carry >= 1.
--       ??? builder still in tank ??? we can place them ourselves, so protect only a
--         STACK (carry >= 2), slightly weaker, ramping to full by
--         FLEE_HAUL_FULL_PILLS.
--     Triggers scale with level: a higher level reaches further for a threatening
--     tank (FLEE_HAUL_TANK_RANGE ?? level) and bails at higher armour (ARMOUR_LOW ??
--     level); only full strength also bails on mere hostile-pill coverage.
--     Critical armour always bails.
M.CRITICAL_FLEE_ENABLED      = "no_builder_and_carrying_only"
M.FLEE_HAUL_TANK_RANGE       = 12   -- tiles: an enemy tank within (?? level) counts as "engaging" for the haul flee
M.FLEE_HAUL_FULL_PILLS       = 4    -- have-builder haul protection ramps from carry=2 (weak) to full strength at this count
-- facing_away brake: when true, tank brakes to speed 8 (or 16 under
-- fire/race) if |heading_err| > 64 brad (~90??). Safer for U-turns but
-- sometimes over-brakes when plow + lookahead swing move_dir 132??.
-- Set false to let the tank carry momentum through sharp reorientations.
M.FACING_AWAY_BRAKE_ENABLED  = false
-- U-turn commitment (navigate). When the nav target is nearly straight
-- behind, the shortest-turn side flips with tiny waypoint/heading jitter:
-- the path is re-rooted from the tank's tile every tick, and an equal-cost
-- diagonal alternative makes the next tile alternate NE/SE of the tank,
-- swinging move_dir ~70 brad. Re-deciding L/R each tick then alternates
-- the turn key every ~10 ticks and the tank drives AWAY from its goal at
-- full speed (loss_b5 bot2 t=10203-10370: 6 tiles the wrong way; 23-28
-- such episodes per bot per game). Once |heading_err| exceeds COMMIT the
-- turn side is latched and held while |heading_err| stays >= HOLD; below
-- HOLD the plain shortest-side rule resumes. The latch also drops when
-- the goal changes or another steering mode ran last tick.
M.UTURN_COMMIT_BRAD = 96   -- latch the turn side beyond this |heading_err|
M.UTURN_HOLD_BRAD   = 80   -- keep the latched side down to this |heading_err|
-- Stay-for-LGM: when tank is at a base and LGM is returning soon, make the
-- refuel_at_base goal cheap enough to usually win but interruptible by an
-- immediate combat opportunity (close capture / close tank).
M.LGM_WAIT_COST            = 15    -- pool-1 cost floor when LGM is returning and tank is at the base (dangerous area)
M.LGM_WAIT_COST_SAFE       = 4     -- pool-1 cost floor when LGM is returning AND the base is in a low-threat area
M.LGM_WAIT_SAFE_THRESHOLD  = 30    -- threat value at/below which the safe floor is used; linear blend between this and 0
-- Multiplicative hysteresis: a different-group / different-target winner
-- must beat the current goal by this much to actually switch. The
-- additive penalties above are absolute and can be swamped by large
-- cost gaps; this percentage is proportional and stays meaningful at
-- any goal cost magnitude.
--   0.7 = the winner must cost ??? 70% of the current goal's cost to switch
--         (i.e. the winner has to be at least 30% cheaper).
M.GOAL_SWITCH_RATIO        = 0.7
-- HYST_STICK_HOLDS (bug fix 2026-12-05, debug session
-- 20261205_115959_1_shakedown_bcb bot1 t=5347): the GOAL_SWITCH_RATIO test
-- said "sticking with current" (take_cover 224 > refuel 301 * 0.7 = 210) and
-- moved refuel to pool[1], but the cost re-sort after wsim put take_cover
-- back first, so the bot switched anyway. With the knob on, the stick is
-- re-applied after that re-sort (same ratio test on the post-wsim costs;
-- a wsim-killed or unaffordable current goal does not stick). false = the
-- old rule (the re-sort wins); false in PRESETS.mast and PRESETS.keel.
M.HYST_STICK_HOLDS = true
-- Goal history / oscillation detection. The brain remembers the last
-- GOAL_HISTORY_SIZE picked goals; on each new selection, candidates
-- whose (kind, mx, my) or kind appears repeatedly get a gently
-- exponentially growing cost penalty. Catches refuel???capture???refuel
-- style loops where individual targets cycle but the *kind* keeps
-- coming back.
M.GOAL_HISTORY_SIZE        = 10
M.GOAL_HISTORY_EXP         = 1.4  -- penalty = BASE * (EXP^count - 1)
M.GOAL_HISTORY_TARGET_BASE = 25   -- per-(kind,mx,my) repeat
M.GOAL_HISTORY_KIND_BASE   = 8    -- per-kind any-target repeat
-- Ceiling on the COMBINED (target + kind) history penalty. BASE*(EXP^n - 1)
-- is unbounded: with EXP=1.4 a goal that recurred 7?? already carried ~+147 and
-- 15?? carries ~+3.4k, so late in a match a goal the bot legitimately keeps
-- needing (refuel above all) becomes permanently unreachable no matter how
-- cheap it really is. Anti-thrash is meant to break ties, not to remove goals
-- from the game. 150 still dwarfs the switch fee (30) + commitment cap (25).
M.GOAL_HISTORY_PEN_CAP     = 150
M.GOAL_MIN_COMMIT_TICKS    = 25    -- suppress non-urgent replan for this many ticks after a switch
M.GOAL_ABANDON_COOLDOWN    = 0     -- ticks before an abandoned goal can be picked again (0=disabled)
M.WALL_SHIELD_COMMITMENT        = 200  -- extra switch penalty when wall-shield attack is in progress
M.ATTACK_TANK_COMMITMENT_BONUS  = 50   -- extra commitment when currently fighting a tank (see it through)
M.ATTACK_PILL_COMMITMENT_BONUS  = 80   -- extra commitment when mid-attack on a pill; also revokes hysteresis exemption for attack_tank/capture_pill so they can't interrupt for free
-- 2026-11-16 (Andrew): pool 6 (attack_pill) sends ONE pill to the goal
-- competition. It picked that pill on its raw cost, and the phase weight and
-- the territory-influence scale (x0.5 in our ground, x2 in theirs) came only
-- after, so a cheap pill deep in enemy ground beat a dearer one at home that
-- the full score would choose. With this on, pool 6 picks its pill on raw
-- cost x phase weight x influence x NEUTRAL_PILL_OWN_GROUND_FACTOR -- the
-- same functions and numbers the competition uses. The pill keeps its raw
-- cost; the competition applies each factor once, as before. KEEL and MAST:
-- off (raw-cost pick).
M.POOL6_PICK_WITH_FACTORS = true
-- POOL6_PICK_AFTER_BACKFILL (2026-12-12, Andrew's bug report: the g13n
-- 0-8 double take beat the 12-13 neutral double take). On a replan,
-- build_eval_queue empties pool_partial, so the factor pick
-- (goals.lua M.repick_pool6_with_factors) found no rows and did nothing.
-- finalize_pools then filled pool 6 again from cost_cache (the backfill)
-- and kept the pill with the lowest RAW cost. POOL6_PICK_WITH_FACTORS and
-- NEUTRAL_PILL_OWN_GROUND_FACTOR never changed the pool-6 pill on a
-- replan. g13n brain tick 1,133: 0-8 raw 159.5 x 0.946 = 150.9, 12-13 raw
-- 195.8 x 0.558 = 109.3, but 0-8 went to the goal competition. With this
-- on, the factor pick runs after the backfill. No new number.
-- false = the old order (the pick before the backfill). KEEL / MAST: false.
M.POOL6_PICK_AFTER_BACKFILL = true
-- PT2_DBL_CLOSE_PENALTY (Andrew 2026-12-12, approved K = 10): a double
-- take's chain price (after PT2_DOUBLE_TAKE_MULT) gets
-- PT2_DBL_CLOSE_K x max(0, (PILL_FIRE_RANGE - d) / PILL_FIRE_RANGE), d =
-- squares from the chain's standoff point to the nearest live chain pill
-- (pt2_dbl.close_pen). A standoff deep in pill range costs a little more.
-- Log: PT2_DBL_CLOSE. false = no penalty. KEEL / MAST: false.
M.PT2_DBL_CLOSE_PENALTY = true
M.PT2_DBL_CLOSE_K = 10   -- Andrew Dec 12
-- XFIRE_AT_STANDOFF (Andrew 2026-12-12: "Yes, let's make that a switch we
-- can turn on or off."): the pool-6 crossfire term (GOAL_CROSSFIRE_PENALTY)
-- measures each other pill's distance from the standoff square, not from
-- the target pill's square. A double take uses its chain standoff; a
-- single take uses its firing spot (best_spot) when it has one. Same
-- formula, reach and weights (goals.xfire_point). Log: XFIRE_AT_SO.
-- false = the pill's square. KEEL / MAST: false.
M.XFIRE_AT_STANDOFF = true
-- PLACE_PICK_HOLD (2026-12-12, Andrew's bug report: the place pick flip-
-- flops; arena placeflip_a_off). The place scan (goals.lua
-- _eval_pps_body) took the plain best score every scan (about every 50
-- brain ticks). In g13 an enemy pill that changed owner moved the south
-- tiles above and below the north tile on each scan, so the goal tile went
-- B -> B2 -> A -> B2 in 6 s, the tank turned back, and no pill went down in
-- 20 s. Score gaps seen: 11.6 %, 19 % (5 % on the next scan) and 7 %.
-- With this on, the held tile stays the pick unless the best tile beats it
-- by PLACE_PICK_HOLD_MARGIN on every scan for PLACE_PICK_HOLD_TICKS
-- (goals.lua M.place_pick_hold). Values approved by Andrew 2026-12-12.
-- false = the plain best score each scan. KEEL / MAST: false.
M.PLACE_PICK_HOLD = true
-- Fraction of the held tile's score the best tile must beat it by (0.15 =
-- 15 %; above the 11.6 % and 7 % flips in g13).
M.PLACE_PICK_HOLD_MARGIN = 0.15
-- Brain ticks the best tile must keep that margin (3 scans in a row at the
-- 50-tick scan rate; one g13 owner swing lasts 75 brain ticks).
M.PLACE_PICK_HOLD_TICKS = 100
-- PLACE_FOREST_PENALTY (2026-12-12, Andrew: "Put the score of placement
-- positions directly on trees lower. Building in a tree requires farming
-- the tree first, which is slow. It could happen if needed but we want to
-- penalize it."). A pill order on a forest square is a tree cut first
-- (lgm.c LGM_PILL_REQUEST on FOREST -> LGM_TREE_REQUEST), then a second
-- builder trip for the pill (harvest resume). Benches g06 / g08 / g13: HELM
-- sent the builder to a forest place tile 10 of 156 times, and 6 of 9 cut
-- trips ended in HARVEST_DROP. Place-scan term 22 (goals.lua
-- M.forest_term): -PLACE_FOREST_PENALTY_SC on a forest tile. Not in the
-- front fallback (it ranks tiles by key, not score). KEEL / MAST: false.
M.PLACE_FOREST_PENALTY = true
-- Score points off a forest tile. Approved by Andrew 2026-12-12. About 15 %
-- of the median top place score (404 over 516 HELM scans); 80 % of the
-- #1 - #2 gaps were under 60, so a forest tile loses to a similar tile and
-- wins only when it is clearly better.
M.PLACE_FOREST_PENALTY_SC = 60
-- PLACE_FOREST_SPIRAL (Andrew 2026-12-13: "If the tile picked for building
-- is a forest, we immediately search N squares in a spiral around it and
-- try to find a tile within 15% of that score and take the first match.").
-- placefor_a_on: the first scan saw only forest tiles, PLACE_PICK_HOLD kept
-- the forest pick against a grass tile 41 points better, and the builder
-- cut the tree. goals.lua M.place_forest_spiral, before the hold. The 15 %
-- is PLACE_PICK_HOLD_MARGIN, against the forest tile's score without the
-- PLACE_FOREST_PENALTY term. KEEL / MAST: false.
M.PLACE_FOREST_SPIRAL = true
-- Spiral radius in squares (rings 1..N). Andrew 2026-12-13: N = 3.
M.PLACE_FOREST_SPIRAL_R = 3
-- 2026-11-16 (Andrew, value approved): a NEUTRAL live pill (from the bot's
-- own pill records) whose square has influence above 50 (our ground, the
-- same test as the x0.5 influence scale) costs this much more as an
-- attack_pill goal, on top of the x0.5. A neutral pill in our ground is free
-- to take. Applied in the pool 6 pick and in the competition (once each:
-- the pick only compares). 1.0 = off (KEEL and MAST).
M.NEUTRAL_PILL_OWN_GROUND_FACTOR = 0.75
-- NEUTRAL_FACTOR_ANYWHERE (2026-12-12, Andrew: "the discount shouldn't be
-- limited to our own ground except in the very early game, when the
-- influence grid considers bases"). While bases stamp influence
-- (cpathfinder.inf_use_bases: INF_BASES_MAX_LIVE_PILLS or fewer live
-- pills) the factor above keeps its influence > 50 test. Once bases stop
-- stamping, it applies to every live neutral pill, at any influence. The
-- opening phase still gets 1.0 (pool6_pick_factors). It stacks with
-- PT2_DOUBLE_TAKE_MULT as before (the raw cost holds the double-take
-- price). No new number. goals.lua M.neutral_own_ground_mult; init.lua
-- keeps the think's answer in state._inf_ub. PRESETS.mast and
-- PRESETS.keel = false.
M.NEUTRAL_FACTOR_ANYWHERE = true
-- defend_pill (reactive: a friendly pill is being destroyed NOW) vs an in-progress
-- attack_pill. How hard it is to pull us off the take scales with the take's real
-- investment: FULL hysteresis only while actually shooting/aiming (shells + position
-- at risk), MODERATE while merely building the shield (LGM/trees, recoverable), and
-- FREE otherwise (approach / planning ??? nothing invested yet).
M.DEFEND_ATTACK_BUILD_COMMITMENT = 40  -- moderate commitment defend_pill pays to interrupt a wall-building attack_pill
M.ATTACK_BASE_COMMITMENT_BONUS  = 250  -- extra commitment when mid-attack on a base ??? applied while we still have >=1 shell. Once you start a base, follow through; the ONLY non-urgent reason to break off is literally running out of shells (0). Critical-armour flee still preempts via the urgent goal-override path.
-- 2026-11-16 (Andrew): ATTACK_BASE_COMMITMENT_BONUS counts only after the
-- bot has fired at least one shell at that base during the current goal.
-- Before the first shot (the drive to the base) nothing is invested yet, so
-- a much cheaper goal on the way (a neutral pill in our own ground) can take
-- over. GOAL_SWITCH_PENALTY and the plain commitment stay. KEEL and MAST:
-- off (the bonus counted from the moment the goal was picked).
M.ATTACK_BASE_COMMIT_AFTER_FIRST_SHOT = true
-- CAPTURE_BASE_COMMIT_AFTER_SHOT (bug fix, Andrew, 2026-12-06; debug session
-- 20261205_233341_2_shakedown_oil bot0 t=37550): Andrew: the capture bonus
-- below "was meant to only happen once the bot started actually shooting the
-- base". It was added for the whole drive to any base, from 20 tiles away.
-- With the knob on, CAPTURE_BASE_COMMITMENT_BONUS counts only when this bot
-- shot that base down itself: the capture_base goal is our attack_base on it
-- with a shell fired, or our last shot at that base on attack_base was less
-- than ATTACK_BASE_COMMIT_TICKS ago (goals.capture_base_commit_bonus). Else
-- the plain commitment only. FINAL_SCORES shows cbcmt=. false = the old
-- rule. PRESETS.mast and PRESETS.keel = false.
M.CAPTURE_BASE_COMMIT_AFTER_SHOT = true        -- Andrew, 2026-12-06
M.CAPTURE_BASE_COMMITMENT_BONUS = 250  -- extra commitment when mid-CAPTURE of a base (driving onto a neutral/ground-down base). Comparable to ATTACK_BASE: if you did the work to grind a base down, follow through and actually take it ??? don't let a normal-cost goal (another base/pill, non-critical refuel) steal it. No shell gate (capturing needs no ammo). Critical-armour flee still preempts via the urgent goal-override path.
M.BLITZ_STANDOFF_SCORE_BUCKET   = 50   -- soldier blitz-standoff pick: ellipse spots are bucketed into score bands this wide; all spots in the best spot's band are the "best pool", and the soldier offers the one CLOSEST to its tank (least travel for ~equal shield quality) instead of the globally-top-scored far spot.
-- Blitz spot line-of-sight margin (tiles), 2026-09-24. A blitz spot's shot line
-- fails when a wall, live pill (any owner) or base comes closer to it than
-- MARGIN * d / L (d = distance from the aim point along the line, L = line
-- length; distance measured to the blocker's tile square). A tank that stops
-- off its spot swings the line about the aim point, so the margin tapers to 0
-- at the pill. Used by the soldier's spot pick, the soldier's replan, the
-- commander's arbiter and the blitz GO gate (spot_margin.lua). Solo takes never
-- read it. 0 = check off. KEEL 0.
M.BLITZ_SPOT_LOS_MARGIN         = 0.5
-- Blitz spot exact origin (fix A), 2026-09-24. true => the soldier keeps the
-- scan's validated FLOAT point and angle for its spot (standoff_fx/fy, bes,
-- goal._chosen_deg), so the commit, arbiter, GO gate and steering all use the
-- line the scan tested, a blocked replan can ban the angle, and a replanned
-- soldier re-broadcasts its new spot and avoids the commander's. false = the
-- tile centre and no angle, as before. KEEL false.
M.BLITZ_SPOT_EXACT_ORIGIN       = true
-- Blitz soldier waits for its full spot scan (Andrew Dec 8 2026, g06 case:
-- I:/dh_oil50_20261208_1702/g06 bot0 t=4055 joined p1's blitz on pill #2
-- before its full standoff scan was ready, offered the quick pick_standoff
-- spot (122.5,117.5), kept it, and lost 10 armour there to neutral pills
-- #10 and #11). true => while the scan is not ready, the negotiating soldier
-- offers NO spot (no bes, no bd): it keeps cmdr + sqst "nego", so the
-- commander keeps it pending (neither accepted nor rejected) until the spot
-- arrives. After BLITZ_SPOT_PENDING_MAX_TICKS (or when the scan is
-- blacklisted) it offers the quick spot as before. Log lines
-- BLITZ_SPOT_PENDING / BLITZ_SPOT_PENDING_TIMEOUT (soldier),
-- BLITZ_ARB_PENDING (commander). false = offer the quick spot at once.
-- MAST and KEEL false.
M.BLITZ_SPOT_WAIT_FOR_SCAN      = true
-- Longest wait for the scan, in brain ticks (20 ms each). A normal full
-- scan takes 6 ticks (72 angles, 12 per tick).
M.BLITZ_SPOT_PENDING_MAX_TICKS  = 30   -- Andrew Dec 8 2026: 0.6 s = 30 brain ticks
-- Blitz soldier moves to its scan spot (Andrew Dec 8 2026, same g06 case).
-- true => a soldier that offered and committed the quick pick_standoff spot
-- keeps driving the full scan; when the scan finishes with a different spot
-- (over 0.5 tile away) it re-commits to the scan spot and re-broadcasts bes,
-- so the commander re-checks it as usual. Not once the charge has started
-- (goal._blitz_committed) and only in approach or blitz_wait. Log line
-- BLITZ_SPOT_REPOSITION. false = keep the quick spot. MAST and KEEL false.
M.BLITZ_SPOT_SCAN_REPOSITION    = true
-- Blitz GO gate from the standoff (fix C), 2026-09-24. true => a blitz SOLDIER
-- waiting at its SETUP point runs the GO-time shot check from its planned
-- standoff float point (where the charge fires from), not from where it waits,
-- 2.25 tiles further out. false = the live tank position. KEEL false.
M.BLITZ_GO_GATE_FROM_STANDOFF   = true
-- Blitz soldier setup on the 16-direction line, 2026-11-03. true => the
-- soldier's setup (wait) point sits on the 16-direction travel line that ends
-- on the spot its charge stops at (the 7.0-ring pulled spot), on the same
-- setup ring as before. The engine moves a tank in 16 directions only, so
-- the old radial setup could end the charge up to half a tile off the spot.
-- Falls back to the radial point near a sector edge or when the new point
-- fails the passable / drive-line / threat checks (attack.lua
-- M.blitz_setup_16dir). Log line BLITZ_SETUP_16DIR. false = the radial
-- setup point, as before. KEEL false.
M.BLITZ_SETUP_16DIR             = true
-- Edge margin for BLITZ_SETUP_16DIR, in brads (1 brad = 1/256 turn, 1.41
-- degrees). When the bearing from the charge spot to the aim is less than
-- this far from the edge between two of the 16 travel directions, the
-- facing could round to the other direction, so the soldier keeps the
-- radial setup point (log fallback=near_boundary). 0 = never fall back,
-- 8 = always fall back. Only read when BLITZ_SETUP_16DIR is true. KEEL 0.5
-- (unused there: KEEL has BLITZ_SETUP_16DIR false).
M.BLITZ_SETUP_16DIR_EDGE_BRAD   = 0.5
-- Charge leeway, 2026-11-03. true => when the charge's live gun line is
-- blocked, the 5 aims (centre + 4 corners) are tested from the point where
-- the tank will stop (moving: the predicted stop on its travel line; stopped:
-- where it stands). A line that falls short from the live position does not
-- count as blocked. If any aim reaches the pill clear from that point, the
-- charge switches its aim there and keeps going; the angle is banned and a
-- new spot planned only when no aim is clear from it. Log line CHARGE_LEEWAY.
-- false = the old test from the live position (try_reaim). KEEL false.
M.CHARGE_LEEWAY                 = true
-- Blitz spot pending pills, 2026-09-25. true => a tile where a pill WILL stand
-- soon blocks a blitz shot line like a live pill: our man is out on a pill
-- build/repair trip, our place_pill_strategic target while we carry a pill, or
-- an ally's man on a pill trip (its lgmd advert ends in "P"; only sent with
-- this knob on). Read by the spot pick, the arbiter, blitz_clear_aim and the
-- standoff sanity check (squad.update_pending_pills fills
-- world.pending_pill_at). false = only live pills block. KEEL false.
M.BLITZ_SPOT_PENDING_PILLS      = true
-- Pill placement avoids blitz shot lines, 2026-09-25. true => while a blitz is
-- live (negotiating, committed, approach, blitz_wait, charge) every NEW pill
-- placement pick refuses a tile that would block a blitz shot line: our own
-- spot -> target pill, and each squadmate's broadcast spot (bes) -> the same
-- pill. "Would block" = the arbiter's own spot test (squad
-- blitz_spot_shot_blocked) passes without the tile and fails with a pill on it.
-- Covers the offensive/panic guard spot (builder.guard_build_spot), the
-- strategic scan (eval_place_pill_strategic), HARVEST_RESUME and the
-- pillbox-as-wall-blocker. Repairs are not affected (a pill cannot move).
-- false = the old picks. KEEL false.
M.PILL_PLACE_AVOID_BLITZ_LINE   = true
M.EARLY_CAPTURE_BASE_HYST_EXEMPT = true -- opening phase: capture_base skips ALL hysteresis (switch + commit + history), same as capture_pill
M.REFUEL_URGENCY_MIN       = 0.37  -- minimum urgency multiplier for refuel cost
-- Critical-armour need floor, expressed in the "need" convention used across
-- the brain: 0..1, HIGHER = more badly needed. The refuel evaluators carry the
-- INVERSE of it (`urgency`, a cost multiplier where LOWER = more urgent, see
-- eval_refuel / the pool-1 finalize path), so this maps to
-- urgency = min(urgency, 1 - REFUEL_CRITICAL_NEED_MIN) = 0.10.
-- Why: REFUEL_URGENCY_MIN floors urgency at 0.37, so armour=0 with full shells
-- priced refuel identically to armour=14 ??? the shells term is what the min()
-- was clamping against and armour could never speak louder. That left refuel
-- unable to out-bid the anti-thrash stack it had accumulated (switch fee +
-- commitment + the repeat-goal ratchet) and the bot cycled at 0 armour.
M.REFUEL_CRITICAL_NEED_MIN = 0.9   -- at/below ARMOUR_LOW, refuel need is at least this
M.REFUEL_COST_MULT = 1.0  -- whole-cost multiplier on the "refuel" GOAL_GROUP (refuel_at_base + flee_to_base, the same group the pill-suicider surcharge exempts), applied at the ONE selection-layer choke point in goal_selection next to the phase weight / influence / suicider passes. 1.0 = no change. >1 makes a bot resupply less readily (it holds the line longer and dies more), <1 more readily. DEFAULT ONLY: a per-bot "refuel=X" BRAIN_INIT_ARG token replaces it, so read goals.refuel_mult()
M.REFUEL_MIN_COST          = 25    -- routine-refuel cost floor: an on-base top-off otherwise collapses to ~4 and outbids free-pill grabs (20260703_210207 t=5747). Bypassed at ARMOUR_CRITICAL ??? survival refuel may enter the reserved <20 band.
-- REFUEL_RECHARGED_FLOOR (Andrew, 2026-12-07; shakedown_oil bot0 t=3050):
-- once armour is no longer low (> ARMOUR_LOW), the FINAL pool-1 refuel
-- cost (after the deficit bonus and after the LGM-wait clamp) never goes
-- below REFUEL_RECHARGED_FLOOR_COST. A tank on a pad with low shells and
-- recharged armour otherwise scored ~5 (25 - 19.7 shell deficit) or 4
-- (LGM-wait clamp) and sat while dead pills nearby cost 10. Applies after
-- the LGM-wait clamp too (Andrew: option b). false = no floor (mast, keel).
M.REFUEL_RECHARGED_FLOOR      = true   -- Andrew, 2026-12-07
M.REFUEL_RECHARGED_FLOOR_COST = 11     -- Andrew, 2026-12-07: pool-1 cost floor when armour > ARMOUR_LOW
                                   -- (with squared urgency: floor cost at
                                   -- bscore ?? 0.37; e.g. bscore=60 ??? ~22)
-- 2026-11-04 (Andrew): not-low refuel markup. When armour > ARMOUR_LOW AND
-- shells > SHELLS_LOW (neither is low, the same test refuel_need uses), the
-- urgency term is 1.0 and a well-stocked tank sees refuel at about 63, cheap
-- enough to win too often. Multiply the refuel cost by this. Applied after the
-- urgency multiply and after the REFUEL_MIN_COST floor in BOTH refuel cost
-- paths (eval_refuel and the pool-1 finalize path), and the LGM-wait cap in
-- goal_selection is scaled by the same factor, so the markup is in the final
-- number. The goal desc shows it as " x5.00 notlow(arm=40,sh=35)".
-- 1.0 = off (PRESETS.keel).
M.REFUEL_NOT_LOW_MULT      = 5.0
M.PILL_HEALTH_WEIGHT       = 5     -- cost per HP of hostile pill (full 15HP pill = +75)
-- ?????? Repair fix master toggle ??????????????????????????????????????????????????????????????????????????????????????????????????????????????????????????????????????????
-- false ??? repair_pill reverts to the 1.90-beta1 behavior: alive-damaged pills
-- only (no dead-pill rebuild-in-place), plain `max(0, path - dmg*BONUS)` cost,
-- and none of the post-1.90 guards (contested ??3, REPAIR_BASE_COST floor,
-- friendly-fire reject, reposition block) or the influence-exemption. true ???
-- current (post-1.90) behavior. Read live, so flipping this one constant is the
-- whole switch. Released builds set this false until the improvements are tested.
M.REPAIR_FIX_ENABLED       = true  -- repair fix ON (dead-pill rebuild + guards); tested OK
M.REPAIR_BASE_COST         = 30    -- flat floor so a close/damaged repair doesn't trivially out-rank other goals
M.REPAIR_DAMAGE_BONUS      = 3     -- cost reduction per missing HP on friendly pill
-- Low-damage markup on the repair_pill goal cost (live pills only; see
-- goals.repair_lowdmg_mult). mult(dmg) = 1 + (MAX-1) * r^(dmg-1) for
-- 1 <= dmg <= REPAIR_LOW_DMG_MAX, r = ((AT5-1)/(MAX-1))^(1/(LOW_MAX-1)),
-- else x1. With MAX 4.0, AT5 1.10, LOW_MAX 5:
--   dmg 1 x4.00 | 2 x2.28 | 3 x1.55 | 4 x1.23 | 5 x1.10 | 6+ x1.00
-- Applied after base + path - dmg*BONUS + stale, with the contest and spike
-- multipliers, before the phase weight. Dead pills (rebuild) and the builder
-- pool's own repair rows are not changed. MAX <= 1 = off (PRESETS.keel 1.0).
M.REPAIR_LOW_DMG_MULT_MAX  = 4.0   -- markup at dmg 1
M.REPAIR_LOW_DMG_MULT_AT5  = 1.10  -- markup at dmg REPAIR_LOW_DMG_MAX
M.REPAIR_LOW_DMG_MAX       = 5     -- last dmg with a markup; above it x1
-- REPAIR_BOOST (Nov 19, Andrew GO, board #241: "about 20% more repairing in
-- all the pills"). ONLY for a bot whose team has a human ally
-- (util.human_ally_boost; Andrew Nov 19: "all these are just for bots that
-- are allies to humans"). A bot-only game is unchanged. Two factors:
--   * the repair_pill goal cost (pool 5, live AND dead pills) x
--     REPAIR_BOOST_GOAL_MULT, after the low-damage, contest and spike
--     multipliers, before the phase weight and the goal switch penalty;
--     the fallback eval_repair_pill gets the same factor;
--   * the builder pool's topup and rebuild score x REPAIR_BOOST_BUILDER_MULT,
--     with the goal-pill / ping weight (builder_pool apply_goal_weight),
--     before the spike bonus and the BUILDER_POOL_MIN_SCORE bar. Not on a
--     forced (ping) row, which has its own flat bonus, and not on farm rows.
-- false = no factor (PRESETS.keel and PRESETS.mast).
M.REPAIR_BOOST              = true
M.REPAIR_BOOST_GOAL_MULT    = 0.8   -- pool-5 repair_pill cost x0.8
M.REPAIR_BOOST_BUILDER_MULT = 1.2   -- builder pool topup/rebuild score x1.2
-- TEST ONLY. true = util.human_ally_boost acts as if the team had a human
-- ally, so a bot-only bench game can measure the human-ally factors
-- (REPAIR_BOOST, REPAIR_SMALL_TOPUP, DEFEND_BOOST). Never true in play.
M.HUMAN_ALLY_BOOST_TEST_FORCE = false
M.REPAIR_CONTESTED_MULT    = 3.0   -- repair cost ??N when an enemy tank is closer to the pill than us (contested ??? likely futile)
-- Repair contest terms (2026-09-02 rework). REPAIR_CONTESTED_MULT above is kept
-- as the value and as the name anything older may still read; the live pool-5
-- code calls it REPAIR_UNDER_FIRE_MULT because that is now what it means.
--
-- The old "contested" test was (any enemy tank closer to the pill than we are,
-- at ANY range) OR (a hostile seen within DEFEND_ENEMY_NEAR_RADIUS of the pill
-- in the last DEFEND_SIGHT_FRESH_TICKS = 600 ticks = 12 s). Neither reads
-- whether the pill is actually being SHOT, so a repair stayed priced x3 for
-- twelve seconds after the shooter drove off, and a pill under live fire on the
-- far side of the map read exactly the same as one nobody had touched. Split in
-- two, both keyed on evidence the brain already keeps:
--   UNDER_FIRE      pill.last_hit_tick (world.lua stamps it on REAL damage
--                   only) is fresher than REPAIR_QUIET_TICKS -> shells are
--                   landing on it right now. x3: this repair walks the LGM
--                   into fire and the pill will just be re-damaged.
--   ENEMY_IN_RANGE  a hostile tank we can SEE this tick sits within
--                   PILL_FIRE_RANGE + PILL_REPOSITION_ENEMY_TANK_PAD of the
--                   pill (or is closer to it than we are and inside
--                   DEFEND_ENEMY_NEAR_RADIUS). A soft x1.5: it may start
--                   shooting, it is not shooting yet.
-- The two are exclusive (UNDER_FIRE supersedes) so the desc names exactly one.
M.REPAIR_QUIET_TICKS        = 75    -- ~1.5 s with no fresh hit on the pill = "the
                                    -- shelling has stopped". Also the LGM
                                    -- interlock in builder.lua (see
                                    -- REPAIR_HOLD_UNDER_FIRE_ENABLED) and the
                                    -- defend->repair handoff gate.
M.REPAIR_UNDER_FIRE_MULT    = 3.0   -- = REPAIR_CONTESTED_MULT; repair cost xN while
                                    -- the pill is still taking hits
M.REPAIR_ENEMY_IN_RANGE_MULT = 1.5  -- softer xN for a visible hostile tank near the
                                    -- pill that is not (yet) hitting it
-- ?????? Dead-pill repair (rebuild a friendly 0-HP pill IN PLACE) ?????????????????????????????????????????????
-- The LGM walks out with wood and the engine rebuilds it (lgm.c: a 0-armour
-- pill is the 4??LGM_COST_PILLREPAIR tier). Distinct from alive-damaged repair:
-- capture-in-tank is preferred when SAFE (flexible placement), but in danger
-- rebuilding-in-place risks the expendable LGM instead of the tank, so the cost
-- ignores pill-fire entirely and is driven only by terrain (LGM walk time +
-- reachability) and enemy-TANK snipe risk ??? which melts under a tank-count lead.
M.REPAIR_DEAD_BASE_COST          = 40    -- flat floor; keeps capture (???5 when safe) preferred in calm
M.REPAIR_DEAD_MIN_TREES          = 4     -- 0-HP rebuild needs LGM_COST_PILLREPAIR??4 wood; don't commit with less (engine would only partial-repair)
-- distance curve on TILE distance (mdist): flat in the sweet zone, gentle to
-- the knee, exponential beyond (cross-map repairs self-reject).
-- REPAIR_DEAD_COST_EUCLID (2026-12-08, bug fix, HELM; Andrew's Dec 8 2026
-- report: a dead pill's repair cost was "overly expensive"): the tile
-- distance in compute_repair_dead_cost is the straight-line distance
-- (U.edist), not Manhattan. The builder walks a straight line, and util.lua
-- says reach distances use the straight line. Manhattan inflates diagonal
-- trips, and past the knee every 2 tiles doubles the cost. Before: watch_oil
-- 20261208_222708 bot1 t=13429, pill (126,140) from (143,115): Manhattan 42
-- tiles, dist term 491,622; straight line 30.2 tiles. The same distance sets
-- the all-grass walk baseline of the terrain surcharge. Off (MAST, KEEL) =
-- Manhattan, as before.
M.REPAIR_DEAD_COST_EUCLID        = true  -- 2026-12-08
M.REPAIR_DEAD_SWEET_TILES        = 8     -- ~shooting distance: flat & attractive within
M.REPAIR_DEAD_KNEE_TILES         = 14    -- gentle rise sweet..knee; exponential past
M.REPAIR_DEAD_NEAR_W             = 4.8   -- cost per tile inside the sweet zone
M.REPAIR_DEAD_MID_W              = 15.6  -- cost per tile, sweet..knee
M.REPAIR_DEAD_EXP_BASE           = 2.0   -- exp growth base past the knee
M.REPAIR_DEAD_EXP_STEP_TILES     = 2.0   -- tiles per doubling past the knee
M.REPAIR_DEAD_EXP_SCALE          = 30    -- multiplier on (EXP_BASE^??? ??? 1)
-- mild terrain surcharge: LGM walk-ticks beyond an all-grass walk ?? this weight.
M.REPAIR_DEAD_TERRAIN_W          = 0.1
M.REPAIR_DEAD_GRASS_TICKS_PER_TILE = 16  -- MAP_MANSPEED_TGRASS; ticks the LGM needs per clear tile
-- snipe: enemy tanks in range of the pill that can pick off the stationary builder.
M.REPAIR_DEAD_SNIPE_RANGE        = 8     -- tiles
M.REPAIR_DEAD_SNIPE_PEN_PER_TANK = 60
M.REPAIR_DEAD_ADV_RELIEF_PER_TANK = 0.25 -- each net friendly tank cuts snipe risk this much
M.REPAIR_DEAD_ADV_FLOOR          = 0.1   -- min snipe multiplier (never fully free)
M.REPAIR_DEAD_LGM_MAX_TICKS      = 2000  -- LGM-travel sim budget (matches other callers)
M.REPAIR_DEAD_LGM_STUCK_TICKS    = 150
M.REPAIR_FRIENDLY_FIRE_REJECT_TICKS = 50   -- keel 400 (2026-11-01; 8 s). Knob, cfg=REPAIR_FRIENDLY_FIRE_REJECT_TICKS=N. 1 s @ 50 Hz: after a friendly shot (own or ally) lands on a friendly pill, refuse to repair it -- the team is shooting it down to reposition (perception sets pill._friendly_shot_tick)
M.ATTACK_PILL_BASE_COST    = 30    -- flat cost added to every attack_pill (like ATTACK_BASE_EXTRA_COST for bases) so a pill take isn't free vs other goals
M.ATTACK_BASE_EXTRA_COST   = 80    -- flat cost added to hostile base attacks
M.ATTACK_BASE_THREAT_WEIGHT = 3    -- multiplier for threat at base location (penalise bases behind enemy pills/tanks)
-- Close-out: a hostile base whose health (= real armour / 5) is at/below
-- CLOSEOUT_HEALTH is a few shots from neutral. Don't let the normal
-- SHELLS_LOW gate abandon it to refuel ??? finish it with ANY ammo (shells >
-- SHELL_RESERVE), and force the cost low so nothing routine outbids the kill.
-- (Once it neutralizes, attack_base's health>0 filter drops out and
-- capture_base's IMMINENT_CAPTURE_FLOOR=5 takes over to claim it.) A survival
-- refuel at ARMOUR_CRITICAL still prices below this, so we don't suicide.
M.ATTACK_BASE_CLOSEOUT_HEALTH = 3   -- health<=this (armour<=15, ~3 shots) = close it out
M.ATTACK_BASE_CLOSEOUT_COST   = 8   -- forced cost when closing out with ammo (beats refuel's 25 floor, sits above capture's 5)
-- ATTACK_BASE_MIN_SHELLS_GATE (2026-12-13, hvm6 Chew Toy 3, g35 p0
-- t=43760, Andrew: "Yes do that fix"): HELM respawned at 0 shells,
-- refuelled at empty bases, then started attack_base with 8 shells, fired
-- them all and died at 0 shells. With this on, a NEW attack_base or
-- capture_base on an ENEMY base is not picked below ATTACK_BASE_MIN_SHELLS
-- shells (goals.base_take_shell_gated). A NEUTRAL base is never gated (no
-- shells needed; it refuels us), so the init.lua startup neutral capture is
-- not gated either. A take already running on that base is kept.
-- KEEL and MAST: off.
M.ATTACK_BASE_MIN_SHELLS_GATE = true
M.ATTACK_BASE_MIN_SHELLS      = 10
M.ATTACK_BASE_MAX_WALLS    = 1    -- walls the base shot may cross and still fire (we grind them down). Pillboxes (any owner), other bases, and allied tanks ALWAYS block ??? if the shot isn't valid we drive in for a point-blank shot instead.
-- Crossfire-aware base engage point: instead of always driving point-blank to the
-- base (into any pill crossfire around it), trace the approach path and stop at the
-- CLOSEST path tile from which we can still land a shot on the base (LOS + in shell
-- reach) AND that no more than _MAX_CROSSFIRE enemy/neutral pills can fire on. If no
-- such tile exists, rush right up to the base (old behaviour).
M.ATTACK_BASE_ENGAGE_AVOID_CROSSFIRE = true  -- master toggle for the standoff-engage-point picker
M.ATTACK_BASE_ENGAGE_MAX_CROSSFIRE   = 0     -- max # of pills allowed to cover the engage tile (threat.coverage_at). 0 = fully out of pill fire; bump to 1+ to accept light exposure for a closer/faster shot
M.ATTACK_BASE_ENGAGE_REPLAN          = 40    -- ticks between engage-point recomputes (cached on the goal between)
-- Stalled-rush promotion: the point-blank rush can be rebuffed indefinitely by
-- pill knockback (crawl of a few wu/tick, never arrives, heading never sweeps
-- the base so the opportunistic fire never triggers). When in range with a
-- clear shot but the tank closed less than STALL_WU_PER_TICK x STALL_WINDOW
-- world-units over the last STALL_WINDOW ticks, it stops and shells the base
-- from where it is instead (full speed ~16 wu/tick; observed rebuffed crawl
-- ~4.5 wu/tick).
M.ATTACK_BASE_STALL_WU_PER_TICK = 6   -- avg closing speed below this = stalled
M.ATTACK_BASE_STALL_WINDOW      = 50  -- ~1 s @ 50 Hz measurement window
-- Point-blank orbit escape. At close range the discrete shot-trace can skip the
-- exact base tile even though the engine's base hitbox (wider than one tile,
-- pillbox.c) would register the hit, so the aim-shot latch test never fires and
-- the tank circles hunting a heading that never comes (observed: 600+ ticks of
-- BASE_NOFIRE heading_misses at corr~-95, spd 8, orbiting 2.7 tiles out). When
-- we're this close and the stall window shows no progress, latch to stop+pivot
-- regardless of the trace, and let the fire fallback shoot once we face the base.
M.ATTACK_BASE_POINTBLANK_WU   = 900   -- <= this (wu) = point-blank; ~3.5 tiles
M.ATTACK_BASE_POINTBLANK_CORR = 12    -- brad; fire fallback once body within this of aim
-- Own pill in the REAL shell lane (2026-12-06). The attack_base fire check
-- simulates the shell at the gun's real angle, but it stopped only for an ally
-- TANK in that lane: the shell sim is geometry only, so a live friendly pill
-- between the tank and the base did not stop it, and the bot shelled its own
-- pill to death (shakedown_oil 2026-12-05 bot1: pill #5 at (119,141), attack_base
-- #9). The straight aim line (shot_path_clear) missed the pill by one tile;
-- the body heading settled 1.9 brad off it, inside the turn deadband.
-- true: a live friendly pill on the real lane before the base holds fire
-- (log BASE_NOFIRE reason=friendly_pill_in_lane). When the heading has settled
-- (it will not turn further) the shot counts as blocked, so the stall latch
-- lets go and nav moves the tank; that tile is not picked again as the engage
-- or point-blank tile for this goal. false: the old rule (fire through it).
-- PRESETS.mast and PRESETS.keel = false.
M.ATTACK_BASE_LANE_FRIENDLY_PILL = true

-- Boat shoreline forward-alignment: while threading a shoreline afloat, sprint
-- only when the heading will cross into the same next tile the steering wants;
-- when it wouldn't (a corner-cut), decelerate toward this CRAWL rather than a
-- dead stop, so the tank keeps creeping + turning until it lines up (a full stop
-- stalls ??? it can't re-align a boat without some motion). engine speed ??4.
M.BOAT_ALIGN       = true -- master enable for the boat shoreline forward-alignment throttle
M.BOAT_ALIGN_CRAWL = 8   -- ~2 real wu/tick ??? slow enough that a turn can't corner-cut
M.BOAT_ALIGN_BRAD  = 16  -- heading within this of move_dir (~22??) counts as aligned -> sprint
-- Commit-to-finish: once we put a shot INTO a hostile base, lock onto finishing
-- it (init.lua goal-override). Stays committed until ATTACK_BASE_COMMIT_TICKS
-- after the last shot (refreshed each shot), then releases. Only flee or a tank/
-- LGM within ATTACK_BASE_PREEMPT_SHOOT_TILES preempts ??? don't chase a far tank/
-- LGM off a base we're nearly done shooting down.
M.ATTACK_BASE_COMMIT_TICKS        = 500   -- ~10 s @ 50 Hz since the last shot landed
M.ATTACK_BASE_PREEMPT_SHOOT_TILES = 8     -- tank/LGM must be within this (??? shooting distance) to break the base commit
M.GOAL_CROSSFIRE_PENALTY   = 100   -- goal cost per nearby hostile pill that can crossfire at standoff
-- 2026-10-11 (Andrew; Virus horde): multiplies the attack_pill crossfire term
-- above (GOAL_CROSSFIRE_PENALTY x proximity per other live pill in range), in
-- the pool-6 cost and its attack_pill_adjustments twin. 1.0 = today. The
-- horde side sets 0.25: survivors build their pills as one cluster
-- (PILL_PLACE_TURTLE), so each pill there carries the term once per
-- neighbour.
M.CROSSFIRE_MULT = 1.0
M.GOAL_CROSSFIRE_NEW_PILL_BASE = 40  -- attack_tank/kill_lgm: cost for the 1st pill whose fire-range covers the engage spot but NOT our current tile (NEW exposure only)
M.GOAL_CROSSFIRE_NEW_PILL_STEP = 10  -- ...and +this for each additional new-exposure pill (so 40, 90, 150, 230, ...)
M.BASE_PILL_COVER_PEN      = 3     -- capture_base/attack_base: flat cost per enemy pill whose fire-range covers the base tile (clear LOS) but does NOT already cover our current tile. Small per-base nudge toward safer bases; affects which base wins.
M.EXPLORE_BASE_COST        = 2000  -- base cost for exploration fallback (500 let explore outbid real goals far too easily ??? a goal has to be truly unaffordable before wandering wins)

-- Exploration
M.MIN_EXPLORE_DIST = 3  -- don't target frontier squares within this range

-- Builder / tree management
-- FARM_GATHER_RADIUS: how many tiles off-path to search for forest when in
--   "gather" mode and below need_trees.  Larger = more willing to detour.
-- FARM_OPPORTUNISTIC_RADIUS: radius for free on-path grabs (opportunistic/gather-stocked).
--   Keep small ??? every tile of LGM travel triggers steering pacing slowdown.
--   At radius 2, LGM walk time ??? 64 ticks; tank paced to ~6 WU/tick (70% of forest speed 8).
-- TREE_OPPORTUNISTIC_MAX: only opportunistically farm below this level.
--   No sense over-farming when the tank has no specific tree-consuming plan.
-- LGM_DEPLOY_DIST: max map-tile distance from tank to dispatch LGM for a farm/build.
--   Beyond this the pacing slowdown outweighs the benefit.
-- PILL_REPAIR_AMOUNT: armour restored PER TREE when repairing a pill.
--   Engine (pillbox.c pillsRepairPos): repairAmount = trees ?? PILL_REPAIR_AMOUNT(4);
--   the LGM takes ceil(deficit/4) trees per trip (lgm.c armour tiers), so a FULL
--   repair from any HP costs at most 4 trees. (Was M.PILL_REPAIR_COST=1/HP ???
--   a 4?? overestimate that made the gather target farm 15 trees for a dead pill.)
M.FARM_GATHER_RADIUS       = 3
M.FARM_OPPORTUNISTIC_RADIUS = 2
M.FARM_REFUEL_RADIUS       = 4   -- wider farm radius when stationary at refuel base
M.TREE_OPPORTUNISTIC_MAX   = 20
M.LGM_DEPLOY_DIST          = 3
M.LGM_DEPLOY_DIST_REFUEL   = 5   -- max deploy distance when stationary at base
-- Near an enemy tank, don't pull the LGM out to opportunistically farm unless
-- we're critically low on trees ??? farming exposes the LGM and stalls us while a
-- threat closes. Only farm within AVOID_DIST tiles of an enemy if trees < MIN.
M.FARM_ENEMY_AVOID_DIST    = 10  -- tiles (mdist) to nearest hostile tank
M.FARM_ENEMY_MIN_TREES     = 4   -- below this, farm anyway (need trees to build)
M.PILL_REPAIR_AMOUNT       = 4   -- armour per tree (engine PILL_REPAIR_AMOUNT)
M.LGM_ETA_DEPART_BUFFER    = 10  -- ticks: leave base this many ticks before LGM returns
M.LGM_NEARBY_TILES         = 3   -- tiles: consider LGM "nearby" within this range
M.LGM_NEARBY_ARRIVAL_TICKS = 60  -- ticks: if LGM arrives within this, skip rescue
M.LGM_NEARBY_NOPACE_TICKS  = 30  -- ticks: if LGM arrives within this, don't slow down
-- 2026-12-07 (Andrew): "We used to have the top speed lower for when lgm is
-- out so it can catch up. can we add that back in if you have >= 1 pills in
-- tank". steering.lua paces the tank to 0.7 x the builder's speed while he
-- is out, but not while he farms, on a quick take repair, or on capture_pill
-- and capture_base (races). true => with 1 or more pills in the tank, those
-- four exemptions do not apply and the tank paces for him. The walled-in,
-- rescue_lgm, escape_water and arriving-soon rules are unchanged.
-- false => the exemptions apply whatever the tank carries (the old rule).
-- Log effect: steer_why reads lgm_pacing on more ticks.
-- PRESETS.mast and PRESETS.keel = false.
M.LGM_PACE_WITH_PILLS = true
-- 2026-12-08 (Andrew): "the tank only needs to slow down when the man is
-- chasing after the tank and would not catch up otherwise". true => while
-- the builder is out, steering.lgm_chase_pace decides the pacing: no cap
-- while he walks out to his job square or works on it, and no cap while he
-- walks back and the tank-man gap closes. The cap (0.7 x his speed) applies
-- only while he walks back and the gap is above the smallest gap seen on
-- this walk back (the tank drove away from him). This rule replaces the
-- farm, quick-take, capture and LGM_PACE_WITH_PILLS tests. Kept: walled-in,
-- rescue_lgm, escape_water, the boat full stop and the arriving-soon rule.
-- Bridge: a road job on a river square that is the tank's square or its
-- next path step keeps the cap while he walks out and builds.
-- false => the old pacing decision. Log effect: steer_why reads lgm_pacing
-- on fewer ticks. PRESETS.mast and PRESETS.keel = false.
M.LGM_PACE_ONLY_CHASING = true
-- Review round 4 (finding 14): once the chase cap is on, it stays on until
-- the tank-man gap is this many world units (256 = 1 tile) below the
-- smallest gap seen on the walk back, or the man is within this many world
-- units of the tank (review round 5 finding 5: an exit also when the
-- smallest gap is below the margin). 0 = the cap ends on the first tick
-- the gap is at or below the smallest (as before): a tank faster than the
-- man then sped up again at once and he trailed. Only read with
-- LGM_PACE_ONLY_CHASING (false in MAST and KEEL).
M.LGM_PACE_CHASE_MARGIN_WU = 128   -- Andrew Dec 8 2026: 0.5 tile
-- 2026-12-08 (Andrew): capture trips run at full speed. true => a
-- capture_pill or capture_base goal is never paced for the builder
-- (steering.lgm_pace_cap), not even while he walks back and the gap grows,
-- and not with pills aboard (LGM_PACE_WITH_PILLS). This puts back the old
-- "captures are races" exemption that LGM_PACE_ONLY_CHASING replaced.
-- Andrew 2026-12-08 (later): the exemption holds only while the target
-- is within CAPTURE_PICKUP_TILES or the man is in the tank; a far capture
-- with the man out is paced (CAPTURE_PICKUP_FIRST below). Farm and
-- quick-take trips keep the LGM_PACE_ONLY_CHASING rule. Kept: the boat
-- full stop and the arriving-soon rule. false => the old pacing decision.
-- Log effect: steer_why reads lgm_pacing on fewer capture ticks.
-- PRESETS.mast and PRESETS.keel = false.
M.CAPTURE_FULL_SPEED = true
-- 2026-12-08 (Andrew): pace, not full speed, on a far capture while the
-- builder is out. A tank that drives across the map with the man running
-- far behind leaves him open to snipes. true => while the man is out of
-- the tank (LGM_MOVING) and the capture target is more than
-- CAPTURE_PICKUP_TILES away (straight line, tank to target), the capture
-- is not exempt from builder pacing (steering.capture_far_out). The tank
-- keeps driving the capture (it does not turn back to meet him); with
-- LGM_PACE_ONLY_CHASING it is capped at 0.7 x man speed only while he
-- walks back and the gap grows, not while he goes out or works. With
-- LGM_PACE_ONLY_CHASING off, the old rule paces the far capture while he
-- is out (no capture, farm or quick-take exemption). Target within
-- CAPTURE_PICKUP_TILES, or the man in the tank: full speed. The builder
-- pool may still send him on jobs (tree farming etc.) during a capture.
-- Not used for a stranded or walled-in man (rescue_lgm owns that), a sea
-- harvest, a reposition / take fetch (_for_take), a kill grab or a PT2
-- finish capture lock: those stay full speed.
-- Log: CAPTURE_FAR_PACE start / end lines (debug mode).
-- false => no far-capture pacing. PRESETS.mast and PRESETS.keel = false.
M.CAPTURE_PICKUP_FIRST = true
M.CAPTURE_PICKUP_TILES = 10   -- Andrew 2026-12-08: tiles, tank to target

-- 2026-09-07: the rescue_lgm override's "don't drive off to fetch the man
-- while we are being shot at" test. It used perc.under_fire, which is the
-- STATIC danger field at our tile (perception.lua: danger.danger_at(tile) > 0)
-- and therefore stays true for as long as ANY hostile or neutral pill's stamp
-- covers where we are standing. Anger is not required: a CALM pill still stamps
-- PILL_DANGER_BASE (8) over a PILL_RANGE_MAP (9 tile) disk whether or not it
-- ever fires, so a quiet standoff reads "under fire" for ever. That produced the Everard freeze: man stranded,
-- attack_pill holding in plan_position waiting for him, rescue suppressed
-- every replan by a field that only clears if we MOVE. Same reasoning the
-- builder pool already wrote down for its own eligibility gate, so the same
-- clock is used: danger.tank_fire_age (armour actually dropped, or a hostile
-- round's closest approach lands inside SWERVE_HIT_RADIUS_WU) with the pool's
-- BUILDER_POOL_UNDER_FIRE_TICKS window. _shot_by_tank is unchanged either way.
M.RESCUE_LGM_SUPPRESS_BY_FIRE_AGE = true   -- false = old static perc.under_fire rule

-- RESCUE_WAIT_NEAR_CAPTURE_TILES (Andrew's yes Dec 4 2026): when the stranded
-- builder rescue would fire (not fire-suppressed, builder not walled) and the
-- current goal is capture_pill with its dead pill this many tiles (Chebyshev)
-- or fewer from the tank, the rescue waits: the capture finishes first, and the
-- rescue wins the first replan after the capture goal ends. Walled rescues
-- still win at once. 0 / false = off, the old behaviour (PRESETS.keel, .mast).
M.RESCUE_WAIT_NEAR_CAPTURE_TILES = 4

-- wait_for_lgm: when the LGM is out (farming, opportunistic build) but
-- not stranded, inject a low-cost wait_for_lgm candidate so the bot
-- prefers to sit and pick him up before chasing a new objective.
M.WAIT_FOR_LGM_ENABLED     = false  -- master toggle; off = candidate never injected
M.WAIT_FOR_LGM_COST        = 50     -- (only meaningful while ENABLED is true)
-- Carrying a pillbox: even with the master toggle off, wait for the LGM to get
-- back so we can build the pill quickly. Injected at a deliberately HIGH priority
-- (low cost) and NOT suppressed during combat/flee/refuel ??? when holding a pill,
-- getting the LGM home to build takes precedence (per design intent).
M.WAIT_FOR_LGM_COST_CARRYING = 20
-- Danger-aware wait spot (pick_wait_spot in goals.lua): when the tank's own
-- tile has danger (or it's under fire), wait_for_lgm parks on a chosen SAFE
-- tile instead ??? scored ring of 8 bearings ?? radii {3,6,9} + the LGM's tile,
-- minimizing danger-weighted travel + BETA ?? the LGM's extra walk. Slides
-- toward the LGM when that side is safe, away from the pill when it isn't.
M.WAIT_LGM_DANGER_OK          = 0    -- threat.at at/below this counts as a safe tile
M.WAIT_LGM_BETA_COST          = 6    -- cost per tile of extra LGM walk (~1/3 of tank per-tile travel: prefer sliding toward the LGM when safe)
M.WAIT_LGM_DANGER_W           = 25   -- fallback weight per danger point when NO fully safe tile exists (pick least-bad)
M.WAIT_LGM_HOLD_ARRIVAL_TICKS = 150  -- ~3s: LGM arriving sooner ??? hold despite danger (moving drags the pickup point) ??? unless low armour AND under fire
-- Dec 8 2026 (Andrew's order), case g06 of a DH-Oil Rig run, bot 0, tick
-- 3682: the tank picked up a pill with its builder out 4 tiles away, inside
-- the range of enemy pill #2 at (128,113). wait_for_lgm cost 115 (20 base +
-- 95) beat attack_pill #2 (449), and pick_wait_spot's lgm_imminent hold kept
-- the tank on its tile in pill range for 76 ticks.
-- WAIT_LGM_NO_IMMINENT_HOLD: true = no lgm_imminent hold; the danger-aware
--   spot pick runs even when the man arrives soon. false = the old hold.
-- WAIT_LGM_DANGER_PENALTY: true = wait_for_lgm costs more for each live
--   hostile/neutral pill that has the tank's current position in fire range
--   (PILL_FIRE_RANGE tiles, pill tile centre to tank position). Per pill:
--     dist_term  = linear from WAIT_LGM_PILL_PEN_NEAR at 1 tile (or closer)
--                  down to WAIT_LGM_PILL_PEN_EDGE at PILL_FIRE_RANGE
--     anger_mult = 1 + (WAIT_LGM_PILL_ANGER_MAX_MULT - 1) * anger
--                  (the brain's own anger estimate, 0 calm .. 1 fully angry)
--     term       = dist_term * anger_mult
-- WAIT_LGM_WSIM_KILL_REJECT: true = when a pill has the tank in range, run
--   the wsim dwell model (stand at the wait spot for the builder's arrival
--   ticks, clamped WSIM_DWELL_MIN/MAX_TICKS) and reject wait_for_lgm on a
--   predicted death, under the same WSIM_* rules as the attack goals.
-- Numbers: Andrew Dec 8 2026.
-- PRESETS.mast and PRESETS.keel set all three switches false.
M.WAIT_LGM_NO_IMMINENT_HOLD    = true
M.WAIT_LGM_DANGER_PENALTY      = true
M.WAIT_LGM_WSIM_KILL_REJECT    = true
M.WAIT_LGM_PILL_PEN_NEAR       = 500  -- Andrew Dec 8 2026: tank 1 tile from the pill
M.WAIT_LGM_PILL_PEN_EDGE       = 20   -- Andrew Dec 8 2026: tank at the edge of pill range
M.WAIT_LGM_PILL_ANGER_MAX_MULT = 5    -- Andrew Dec 8 2026: calm pill x1, fully angry x5
M.ENEMY_LGM_RETURN_TICKS   = 3000    -- estimated ticks for enemy LGM to respawn (~60 sec)
M.RESPAWN_CACHE_WIPE_DIST  = 12       -- tiles; if respawn point is farther than this from death point, wipe all distance-dependent caches
M.ENEMY_LGM_DEAD_ATTACK_DISCOUNT = 0.5  -- multiply attack pill cost when enemy LGM is dead

-- -------------------------------------------------------------------------
-- Steering: deep-sea cliff safety
-- -------------------------------------------------------------------------
-- Step size (world units) for the global cliff brake's heading-ray scan in
-- steering.lua. 256 wu = 1 tile, so 64 wu is a quarter tile: whatever the
-- heading, a quarter-tile hop moves at most 0.25 tiles in x and 0.25 in y,
-- so it cannot jump clean over a tile, and every tile the tank's CENTER is
-- about to drive through gets a terrain lookup.
-- The old scan sampled once per WHOLE tile of look-ahead and could step over
-- a deep corner tile on a diagonal heading: on the DH-Oil Rig NE staircase
-- the single sample landed on road at (141,112) while the tank's centre path
-- clipped deep sea at (142,112) in between, and the tank drowned.
-- A tile the centre only grazes for less than a quarter tile (a dead-on
-- corner cut) can still slip between samples; that case is handled by the
-- lookahead cliff guard's L-step decomposition, not by this brake.
-- With the 768 wu look-ahead clamp this is at most 12 terrain lookups.
M.CLIFF_SCAN_STEP_WU = 64
-- Brake look-ahead (steering.lua) = cpf.predict_stop's stopping distance (the
-- calibrated engine model shared with the charge/approach brakes) + a
-- margin, capped. On 20260831_173448 bot2 the old speed*6 look-ahead let a
-- speed-52 tank slide 317 wu into deep sea after the brake fired.
M.CLIFF_MIN_SPEED       = 1      -- any motion: cliff brake + evade whenever the centre path crosses deep sea within the scan. Was a hard-coded 12, then 6; a swerve creeping at speed 4-8 on the shore (20260831_230309 bot2 t=7816) oscillated between "too slow for the brake" and "brake, no turn" and drifted into the water. With the evasive turn the old stuck-at-water's-edge worry no longer applies: a slow tank facing water turns away instead of freezing.
M.CLIFF_EVADE_BRADS     = 32     -- evasive turn: compare clear runway on rays rotated +-this (32 brads = 45 deg) and turn toward the freer side while braking
M.CLIFF_STOP_MARGIN_WU  = 64     -- a quarter tile: the travel between the sample that sees water and the brake biting
M.CLIFF_LOOK_MAX_WU     = 1280   -- 5 tiles: scan-cost bound (was 768)
-- CLIFF_MIN_SPEED note (2026-09-06): 1 is already the lowest value that still
-- means "moving". The remaining case is a tank at a dead stop, which the gate
-- skips entirely -- that is what CLIFF_STOP_MASK_ALL_GOALS below covers. 0 is
-- a benchable alternative (`cfg=CLIFF_MIN_SPEED=0`: it is a plain number, so
-- the per-bot override accepts it) that would run the whole brake+evade block
-- on a stopped tank as well; not proposed as a default, since a stopped tank
-- has no momentum problem and the evade would turn it every tick.

-- ── the 20260905_231835 bot3 drowning (t=71330) ───────────────────────────
-- Tank at world (36104,36093) = tile (141,140), i.e. 8 wu inside column 141
-- and 3 wu above row 141, with deep sea at (141,141) and headings wobbling
-- 133-135. Four things had to line up; these four knobs are the four halves
-- of the fix, the first two ON (they are the fix) and the last two OFF (they
-- are proposals, benchable, today's behaviour is the default).
--
-- 1. The brake ray corner-cut the killer tile. Its 64 wu samples only look up
--    the tile the sample LANDS in; at dir >= 134 the first sample jumped
--    (141,140) -> (140,141) and never tested (141,141) or (140,140), the two
--    tiles it cut across. It fired at dir <= 133 and missed at 134-135, so
--    the brake flickered on and off with the 2-brad wobble.
M.CLIFF_RAY_CORNER_CHECK = true   -- brake ray also tests the two tiles a both-axes sample hop cut across (KEEL: false)
-- 2. Once braked to a standstill the guard stops running (CLIFF_MIN_SPEED)
--    and navigate's single KEY_FASTER tick drove the tank in -- 6 wu south,
--    forward, no reverse gear involved. The attack_tank branch already had a
--    one-tile deep-sea mask; this generalises it to every goal at the single
--    choke point in M.steer. Clears KEY_FASTER, sets KEY_SLOWER, never turns.
M.CLIFF_STOP_MASK_ALL_GOALS = true  -- stopped/slow tank cannot accelerate into adjacent deep sea, any goal (KEEL: false)
-- 3. PROPOSAL (default OFF = today's behaviour). The turn-cap ramp floors at
--    `math.max(6, ...)`, so even a 172-degree u-turn keeps rolling at speed 6
--    instead of pivoting. ON drops that floor to 0 while the u-turn latch is
--    committed, i.e. every committed u-turn becomes a pivot in place. This is
--    a behaviour change on every map, not just shorelines -- bench it.
M.TURN_CAP_UTURN_PIVOT = false    -- committed u-turn: turn-cap floor 6 -> 0 (pivot in place)
-- 4. PROPOSAL (default OFF = today's behaviour). The u-turn latch picks its
--    side from the shorter angle with no terrain awareness; here the shorter
--    way round swept the nose south over the sea. ON prefers the side whose
--    half-turn sweep crosses no deep sea within a tile; a tie (both clear or
--    both fouled) keeps today's shorter-angle choice.
M.UTURN_SIDE_AVOID_SEA = false    -- u-turn side prefers the sweep with no deep sea under the nose
-- Turn cap from the next route square, 2026-11-03. The heading-error turn cap
-- in steer_core only works when the GOAL is within 4 tiles. Far from the goal
-- a tank with a large heading error to its next route square kept speed 48,
-- its turn radius was larger than the square's distance, and it drove circles
-- round the square (recorded game, player 2, brain ticks 1524-2266: about 7
-- squares of progress in 740 ticks, goal 6-12 tiles away).
-- true => the same turn cap (base_cap x ramp, floor 6) also applies when the
-- next route square is inside the tank's turning circle: distance to the
-- square < 2 x R x sin(heading error), with sin taken as 1 at 90 degrees or
-- more (a square behind the tank and nearer than one turn diameter), and
-- R = turn radius = (speed / 4) / (turn rate x 2 pi / 256), turn rate =
-- 2 brads per think x the live turn rule of the terrain under the tank x our
-- turn modifier. Small heading wobble far from the goal stays outside the
-- circle, so it does not slow the tank. No new value.
-- Log line: TURN_CAP_NEXT_SQUARE. KEEL false.
M.STEER_TURN_CAP_NEXT_SQUARE = true
-- Turn-circle cap on capture_pill's last step, 2026-11-14 (bot bug fix). On
-- the last step of capture_pill, the tank must drive over the pill's square.
-- The plow turn cap is loose (twice the cruise cap), and under the goal
-- lookahead it read the NEXT goal's heading error, so a tank already moving
-- when it came near a dead pill kept speed 44-48, its turning circle was wider
-- than the pill's distance, and it drove circles round the pill
-- (pilltag_guard_quickly_takes_prize_a_hunter_kills: player 0 one square off;
-- player 1 drove straight onto the pill and took it). true => on that step the
-- speed is also capped at the highest speed whose turning circle still reaches
-- the square: the turning-circle test above (distance < 2 x R x sin(heading
-- error)) solved for speed, from the heading error the turn keys steer by.
-- Engine turn physics only, no new value. The cap is set 4 below that speed:
-- the plow brake only brakes above cap + 4 and info.speed moves in steps of 4,
-- so at the bare circle speed the tank settled up to 4 over it and its circle
-- was about 41 wu too wide. capture_pill only (not capture_base). KEEL and
-- MAST false.
M.STEER_CAPTURE_TURN_CIRCLE_CAP = true

-- 5. STICKY CLIFF BRAKE (2026-09-06 drowning analysis, fix (c)).
--    Both guards above are decided FRESH every tick off a heading ray. While
--    the tank is turning, sub-tile jitter moves the ray by a couple of brads
--    and it misses the sea tile it hit last tick -- and on that tick navigate
--    runs normally and returns KEY_FASTER. Net result is forward creep at the
--    water's edge with a brake that "fired": 20260906_184924_1_drown13 bot0
--    t=29523 drowned with FULL armour and nobody near it, having braked on
--    only 5 of the last 23 ticks.
--    ON: when either guard names a deep-sea tile, remember it for
--    CLIFF_BRAKE_STICKY_TICKS brain ticks and clear KEY_FASTER / set
--    KEY_SLOWER at the single key exit point on EVERY one of those ticks,
--    whatever the ray sees. Turn keys pass through untouched, so the tank
--    keeps rotating away while it cannot accelerate. Boats are exempt (deep
--    sea is where they belong) and so is escape_water, which is how we
--    recover FROM water -- the same exemption the brake itself has.
--    It never issues a turn key and never sets KEY_FASTER.
M.CLIFF_BRAKE_STICKY       = true  -- latch "no forward throttle" after a cliff guard fires (KEEL: false)
M.CLIFF_BRAKE_STICKY_TICKS = 8     -- brain ticks (20 ms each) the latch holds

-- -------------------------------------------------------------------------
-- Shell trajectory prediction
-- -------------------------------------------------------------------------
-- bsin/bcos return integers in [-128,128] representing unit-vector components.
-- SHELL_SPEED is the simulation step size in raw world units BEFORE the /128
-- scaling.  Per step, the shell advances bsin(dir)*SHELL_SPEED/128 WU in X
-- and -bcos(dir)*SHELL_SPEED/128 WU in Y.  With SHELL_SPEED=32:
--   step size ??? 32 WU (1/8 of a map tile), 64 steps ??? 2048 WU = 8 map tiles.
M.SHELL_SPEED            = 32   -- simulation step size (WU, before /128 bsin scale)
M.SHELL_MAX_STEPS        = 64   -- max trajectory steps  (64 ?? 32/128 ?? max-bsin = 8 tiles)
M.DANGER_SHELL_IMPACT    = 100  -- danger value for every cell on a predicted shell path
M.DANGER_DECAY_TICKS_SHELL = 5  -- ticks before a shell-impact zone expires

-- LGM build-safety thresholds (compared against danger.danger_at value)
-- danger_at = DANGER_SHELL_IMPACT(100) if a shell passes through + pill_danger (0..~95)
M.LGM_DANGER_LOW  = 0    -- normal road/farm: any danger (shell or mild pill) aborts dispatch
M.LGM_DANGER_MED  = 20   -- repair pill: mild pill danger is acceptable
M.LGM_DANGER_HIGH = 80   -- emergency wall / refuel: only heavy fire (angry pill or shell) aborts
M.LGM_GATHER_MAX_DANGER = 20  -- pre-flight tree gather: mild pill danger on the LGM's harvest path is acceptable (don't refuse trees over a little danger). If the nearest tree's path is too hot, try the next-nearest up to LGM_GATHER_RETRIES.
M.LGM_GATHER_RETRIES    = 5   -- how many nearby forest candidates (nearest first) the gather tries before giving up

-- The LGM build-danger gate is retired for placements. It sampled a STRAIGHT
-- LINE the builder does not walk, against a danger field built for TANKS --
-- and pillboxes never target builders, which die to explosion splash. So it
-- refused on a model that did not apply to the unit it protected, and a single
-- predicted shell path (DANGER_SHELL_IMPACT 100) against a flat threshold of 80
-- closed it for good: the tank being shot at could NEVER dispatch its builder,
-- which is exactly when a guard pill in the ground is worth most.
-- (20260827_115304 bot3: PLACE_PILL_GATE reach=true safe=false from t=12523
-- until it died at t=12678, still holding 4 pills; the panic and emergency
-- retries hit the same wall.) Placements now pass LGM_DANGER_YOLO and the two
-- scores in danger.lua make the judgement instead. Other callers -- repair,
-- wall builds, demine -- keep their real thresholds.

-- Gate-failure breaker (builder.lua's place_pill branch). A refused build gate
-- used to be silent AND permanent: the tank sits on the drop spot, the 50-tick
-- replan re-picks the same goal at a LOWER cost each time (carry_discount keeps
-- growing), and the generic stuck detector is reset by every shell we fire back
-- (init.lua's fired_this_tick). Nothing breaks the loop, so the bot bleeds out
-- in place. Count consecutive refusals for one drop spot; past FAIL_TICKS give
-- the spot up ??? block the tile so the placement scan cannot hand it straight
-- back, and clear the goal so pick_goal has to look elsewhere.
-- How old the gate-failure stamp may be and still count as "consecutive".
-- builder.decide() evaluates the gate once per tick, and init.lua's stuck check
-- runs BEFORE decide() so it necessarily reads last tick's value ??? 2 ticks
-- covers that lag with one to spare. Anything older means decide() returned
-- early past the gate branch (drowning/slow-terrain road builds) or the tank
-- left and came back, neither of which is a consecutive run of refusals.
M.PLACE_GATE_STALE_TICKS = 2

-- -------------------------------------------------------------------------
-- Anticipatory reasoning: enemy intercept (TTK vs TTI)
-- -------------------------------------------------------------------------
M.INTERCEPT_PENALTY        = 30    -- cost added when enemy tank may arrive before we finish (was 120: with the ratio cap of 2 it fired as +240 on nearly every take with any enemy inside INTERCEPT_MAX_RANGE ??? far too harsh; 30 caps the effect at +60)
-- CAPTURE_OWN_DEAD_NO_INTERCEPT (2026-12-14, HELM; hvm9 g18 bot1 t=10316-10409,
-- our dead pill #14 priced 123-163 with intercept 46-59 while enemy p3 took it
-- at t=11002): the capture_pill price adds no INTERCEPT_PENALTY when the
-- target is our own team's dead pill on the map (health 0, not carried, the
-- engine still reports it as ours). An enemy tank that is closer is the threat
-- we must answer, not a reason to give the pill away. CAPTURE_PRICE logs
-- "intercept=0.0(own_dead_waived)". MAST / KEEL: false.
M.CAPTURE_OWN_DEAD_NO_INTERCEPT = true
M.INTERCEPT_SAFETY_MARGIN  = 0.8   -- TTK must be < TTI ?? this to avoid penalty
M.TTK_TICKS_PER_HIT        = 8     -- conservative: ticks per effective shell hit on pill
M.INTERCEPT_MAX_RANGE      = 20    -- only consider enemy tanks within this range of pill

-- -------------------------------------------------------------------------
-- Anticipatory reasoning: pill anger cooldown
-- -------------------------------------------------------------------------
M.ANGER_ATTACK_THRESHOLD   = 0.5   -- anger level above which we prefer to wait
M.ANGER_WAIT_MAX           = 500   -- max ticks we're willing to wait for cooldown (~10s)
-- The wait cap above shrinks (in ticks) when sitting out the cooldown is cheap
-- or pointless. Subtractions stack additively, floored at 0 ??? a 1-HP pill at
-- high armour waits ANGER_WAIT_MAX - 150 - 100 = 250 ticks (~5s).
M.ANGER_WAIT_NEAR_KILL_SUB    = 150  -- ticks (~3s) trimmed when the pill is one hit from death (<=NEAR_KILL_HP): a single shot kills it even fully angry, so the cooldown wait is wasted
M.ANGER_WAIT_NEAR_KILL_HP     = 1    -- pill health at/below which "one hit left" applies
M.ANGER_WAIT_HIGH_ARMOUR_SUB  = 100  -- ticks (~2s) trimmed when our armour is high (>=HIGH_ARMOUR_ARM): we can tank the angry pill on approach, so the wait matters less
M.ANGER_WAIT_HIGH_ARMOUR_ARM  = 30   -- armour at/above which the high-armour trim applies
M.ANGER_COST_PER_TICK      = 0.3   -- cost per tick of remaining anger cooldown

-- -------------------------------------------------------------------------
-- Anticipatory reasoning: armour drain projection
-- -------------------------------------------------------------------------
M.DRAIN_PROJECTION_MIN_TICKS = 20  -- min ticks under fire before projecting
M.DRAIN_ARMOUR_MARGIN      = 3     -- extra armour buffer above flee threshold

-- -------------------------------------------------------------------------
-- Anticipatory reasoning: contested base avoidance
-- -------------------------------------------------------------------------
-- Contested refuel base: MOVING enemy tanks near a base make it a bad place to
-- sit and resupply. Cost is a SUM over qualifying tanks of
--   PENALTY x (1 - dist/RANGE)
-- so a tank parked on the base costs the full PENALTY and one at the range edge
-- costs nothing (was a flat step that treated 14 tiles like 0). Distance is
-- U.rdist, matching the range test. A tank an ALLY is already
-- broadcasting an attack_tank goal against is skipped entirely ??? that threat is
-- someone else's job and shouldn't also scare us off the pumps. The terms just
-- add: no outnumbering multiplier (scaling by head count priced refuelling out
-- of reach). See goals.contested_penalty; both refuel paths share it.
M.CONTESTED_BASE_PENALTY   = 120   -- cost of ONE moving enemy tank sitting exactly on the base; scales linearly to 0 at CONTESTED_BASE_RANGE
M.CONTESTED_BASE_RANGE     = 15    -- enemy must be within this range of base (tiles); also the distance over which the penalty fades to 0
M.CONTESTED_BASE_HEADING   = 32    -- heading tolerance (bolo angle units, ~45??)

-- -------------------------------------------------------------------------
-- Anticipatory reasoning: angry pill at refuel base
-- -------------------------------------------------------------------------
M.ANGRY_REFUEL_THRESHOLD   = 0.6   -- pill anger above which we flee the base

-- -------------------------------------------------------------------------
-- Goal replan scheduling
-- -------------------------------------------------------------------------
M.GOAL_REPLAN_INTERVAL     = 50    -- ticks between goal decisions
-- 2026-11-06: which tick of the GOAL_REPLAN_INTERVAL a bot replans on.
-- "slot" = game tick phase slot * INTERVAL / 16 (rounded) from the bot's own
-- player slot, so bots in different slots replan on different ticks.
-- "random" (KEEL) = one math.random draw at Brain.open; on LuaJIT with no
-- seed set every bot draws the same value, so all bots replan together.
M.REPLAN_OFFSET_MODE       = "slot"
M.WARMUP_CAPTURE_MAX_COST  = 150   -- warm-up exemption: a capture_pill (dead pill pickup) priced at or below this wins even before the pools are warm. ~13 tiles by sea cost 34; a cross-map pickup is far above this. (20260831_173448 bot3: respawned in a boat, cost-34 water pickup lost to the explore fallback, landed, pills unreachable thereafter.)
M.WARMUP_MIN_REAL_GOALS    = 10   -- the rolling pool-eval warms up over ~14-49 ticks; until this many finite-cost (pickable) candidates exist across all pools the bot rides the explore fallback. Once reached: exit explore immediately (don't wait out GOAL_MIN_COMMIT) and stop showing the warmup reject row in the WINNERS panel.
-- WARMUP_IGNORE_EVAL_IV (Nov 19, Andrew GO): while the pool is not warm
-- (goals.warm_ready false), step_eval_queue pops its GOAL_CANDS_PER_TICK
-- candidates every tick and ignores the capacity tier's eval_iv. After a Bot
-- Host handoff at tier 1 (eval_iv 5) warm-up took 777 ticks. KEEL / MAST:
-- false (throttle always on).
M.WARMUP_IGNORE_EVAL_IV = true
-- WARMUP_KEEP_QUEUE (Nov 19, Andrew GO): while the pool is not warm, a replan
-- with no urgent, force or refuel-done reason (a timer replan) keeps the eval
-- queue and its place instead of rebuilding it from the top. The first replan
-- after a respawn, an urgent / forced / refuel-done replan, a missing queue
-- and a fully-swept queue still rebuild. pick_goal does not use the pools
-- before warm, so the rebuild only threw the progress away. KEEL / MAST:
-- false (every replan rebuilds).
M.WARMUP_KEEP_QUEUE = true
-- HUMAN_PILL_YIELD (Nov 19, Andrew GO, board #190): a bot leaves a dead pill
-- to an allied HUMAN that goes for it. Humans broadcast no ally claim, so
-- human_intent.lua reads the claim from what the bot sees (the human's tank
-- in a view, its shells) and goals.sync_ally_claimed_rejects rejects the
-- pool 4 / pool 5 row of that pill with "human_claim". The bot yields even
-- when it is much closer; it does not escort. Rules in human_intent.lua.
-- Numbers are Andrew's starting values (tune in testing), at 50 ticks/s.
-- KEEL / MAST: false (no human claim).
M.HUMAN_PILL_YIELD              = true
M.HUMAN_YIELD_RADIUS_TILES      = 12    -- dead pills within 12 tiles of the human
M.HUMAN_YIELD_CONE_DEG          = 35    -- heading within 35 deg of the pill
M.HUMAN_YIELD_TRACK_TICKS       = 50    -- 1 s position ring for the heading / closing test
M.HUMAN_YIELD_HOLD_TICKS        = 35    -- 0.7 s in the cone before the claim
M.HUMAN_YIELD_CLOSE_TILES       = 2.5   -- within 2.5 tiles: claim at once
M.HUMAN_YIELD_AWAY_COS          = 0.3   -- turned away: cos(heading, pill) < 0.3 ...
M.HUMAN_YIELD_AWAY_TICKS        = 50    -- ... for 1 s (also: not seen for 1 s) (Andrew, 2026-11-19)
M.HUMAN_YIELD_STOP_TILES        = 4     -- stopped farther than 4 tiles ... (Andrew, 2026-11-19)
M.HUMAN_YIELD_STOP_TICKS        = 150   -- ... for 3 s (Andrew, 2026-11-19)
M.HUMAN_YIELD_LIMIT_TICKS       = 750   -- hard limit 15 s ... (Andrew, 2026-11-19)
M.HUMAN_YIELD_LIMIT_NEAR_TILES  = 2     -- ... unless within 2 tiles (Andrew, 2026-11-19)
M.HUMAN_YIELD_POST_TICKS        = 50    -- still claimed 1 s after the release (Andrew, 2026-11-19)
M.HUMAN_YIELD_ENEMY_RATIO       = 0.7   -- no yield: a seen enemy tank/LGM < 0.7 x the human's distance
M.GOAL_POOL_COUNT          = 10    -- number of pool evaluators to spread across ticks
M.GOAL_CANDS_PER_TICK      = 1     -- A* cost_to evaluations per tick (round-robin)
M.STARTUP_HOLD_TICKS       = 16    -- hold still for this many ticks after brain start so the eval queue warms up before we commit to a direction

-- Incremental replan (experimental toggle). A replan tick runs the full
-- synchronous pipeline finalize_pools -> build_eval_queue -> pick_goal,
-- which is the dominant per-tick cost spike (~6ms on busy maps). The goal
-- DECISION (finalize_pools + pick_goal) must happen on the replan tick,
-- but build_eval_queue only seeds the NEXT cycle's eval queue, so it can
-- be deferred one tick to split the spike across two ticks. When true,
-- build_eval_queue runs on the tick AFTER the replan instead of inline.
-- Default false = original (single-tick) behavior. Flip to true to A/B.
M.INCREMENTAL_REPLAN       = false

-- -------------------------------------------------------------------------
-- Incremental Dijkstra (split-across-ticks full-map cost search)
-- -------------------------------------------------------------------------
-- One Dijkstra search produces cost-to-every-tile in ~14ms wall time. We
-- spread that work across DIJKSTRA_SPREAD_TICKS to keep per-tick cost low,
-- and rerun the search every DIJKSTRA_RECOMPUTE_INTERVAL ticks (or sooner
-- if the tank moves more than DIJKSTRA_RESTART_DIST tiles).
M.DIJKSTRA_SPREAD_TICKS         = 50    -- ticks to spread one search over (legacy; see per-range values below)
M.DIJKSTRA_SHORT_SPREAD_TICKS   = 25    -- (unused with hard budget; kept for reference)
M.DIJKSTRA_LONG_SPREAD_TICKS    = 125   -- half of RECOMPUTE_INTERVAL: long-range completes in ~2.5 s
M.DIJKSTRA_RECOMPUTE_INTERVAL   = 250   -- ticks between recompute kickoffs for long-range slate (5 s @ 50 Hz).
M.DIJKSTRA_RESTART_DIST         = 3     -- tank-moved threshold (tiles) to force restart
M.DIJKSTRA_MAX_COST             = 0     -- 0 = unlimited; long-range covers the whole map

-- Short-range "radar ping": fast local Dijkstra that restarts frequently
-- for responsive nearby navigation. Falls through to long-range for distant tiles.
M.DIJKSTRA_SHORT_INTERVAL       = 10    -- ticks between short-range restarts (0.2 s @ 50 Hz)
M.DIJKSTRA_SHORT_BUDGET         = 500   -- hard node-expansion cap per tick for short-range slates
                                        -- (10 ticks ?? 500 = 5000 nodes ??? 10-tile radius)
M.DIJKSTRA_SHORT_MAX_COST       = 0     -- 0 = unlimited; expansion budget limits coverage, not cost cap
M.DIJKSTRA_SHORT_RESTART_DIST   = 2     -- tank-moved threshold for short-range restart
-- ON-FOOT DEEP-SEA RULE IN THE DIJKSTRA NEXT-STEP FALLBACKS (2026-09-06
-- drowning analysis, fix (a)). brainPathfinderDijkstraNextStep's two
-- 8-neighbour fallbacks -- the live-obstacle veer and the "tank drifted off
-- the traced chain" descent -- picked a neighbour by min(g_land, g_boat) with
-- no on-foot passability test and no diagonal-corner rule, while the A*
-- expansion (brain_pathfinder.c:1514) and the Dijkstra edge builder (:2024)
-- both refuse a deep-sea step and a deep-sea corner cut for a boatless tank.
-- That is why `nav next=` named a deep sea tile on 14 of the 28 recorded
-- drownings. ON: both fallbacks apply the same rule, the traced chain step is
-- vetoed the same way (the trace enters on whichever boat layer is cheaper at
-- the DESTINATION, so it too can hand a boatless tank a boat-route step). A
-- tank in a boat is untouched, and so is the layer the g comes from: reading
-- the LAND layer only was tried and broke the sea-pill harvest, because a boat
-- tile's land-layer node is never reached and a boatless tank could then never
-- be routed onto a boat (tests/sea_pills_test.py variant B). The rule is about
-- what a tank may ENTER, not about which layer priced it. Plumbed to the C
-- pathfinder in cpathfinder.lua's M.configure as "nextstep_foot_sea_rule".
M.PF_NEXTSTEP_FOOT_SEA_RULE     = true  -- boatless tank is never handed a deep-sea next step (KEEL: false)
-- Dijkstra next step, 2026-09-25. The slate's g-cost is cost FROM THE SLATE
-- ROOT, so the two next-step fallbacks (veer round a live obstacle tile, and
-- "tank drifted off the traced chain") picked the neighbour with the LOWEST g,
-- which is the neighbour nearest the root: the tank turned back to the tile it
-- had just left (20260925_105315 bot9 t=2931-3055, A->B->A round p0's avoid
-- tiles). true => both fallbacks first pick the neighbour that touches the
-- traced chain furthest toward the destination; the old pick only when no
-- neighbour touches the chain ahead. Needs the engine to know the config key
-- "nextstep_chain_veer" (an older engine ignores it). KEEL false.
M.PF_NEXTSTEP_CHAIN_VEER        = true
-- Path flip guard, 2026-09-25. true => when the next path step is the tile
-- the tank just left (A->B->A) and not the destination, steering runs a fresh
-- A* from the current tile instead of the Dijkstra step, while the tank stays
-- on that tile, for at most PF_FLIP_FRESH_ASTAR_TICKS path calls. The A* gets
-- the same ally avoid tiles as the Dijkstra step (added to the cost overlay
-- for that one call). The test is one tile compare per path call; the cost is
-- a full A* on every path call while the hold is on, which is why it is
-- capped. KEEL false.
M.PF_FLIP_FRESH_ASTAR           = true
-- 2026-09-26: cap on the flip hold above, in path calls (about one per tick
-- while driving). At the cap the hold is spent: Dijkstra steps again on that
-- tile and no new hold starts until the tank moves. Before it the hold had no
-- cap. KEEL 60 (unused there: PF_FLIP_FRESH_ASTAR is false).
M.PF_FLIP_FRESH_ASTAR_TICKS     = 60
-- Slate root heading, 2026-11-03. The Dijkstra slate root has no arrival
-- direction, so its first steps paid no turn cost: a full reverse at speed
-- was as cheap as going straight on, and with two routes of near equal cost
-- the slate could pick the step behind the tank. Steering then made a U-turn
-- at speed 48 that became a wide loop (recorded game, player 2, brain ticks
-- 2147-2328, about 230 ticks lost). true => each slate is started with the
-- tank heading and the root's first steps pay the same turn cost (turn_cost
-- per 45 degrees) as every other step. No new cost value. Plumbed to the C
-- pathfinder in cpathfinder.lua's M.configure as "start_heading". KEEL false.
M.PF_START_HEADING              = true
-- Route keep, 2026-11-03. The slates are rooted at the tank, and each new
-- slate can pick a different first step from a route of near equal cost, so
-- the tank turned from one to the other and drove in circles in a forest
-- (debug session 20261103_165532_1_v3_anchor_helm_s205, player 2, brain
-- ticks 1524-2266). When a new slate wants another first step, the old route
-- is priced again with the current costs (C side,
-- brainPathfinderDijkstraKeepCheck) and the tank keeps its old step when
--   g_keep <= g_new + max(PF_REROUTE_KEEP_MARGIN, PF_REROUTE_KEEP_FRAC * g_new)
-- g_new = new route cost to the destination; g_keep = new slate cost to the
-- old step + the old route from there. 12 is more than a full reverse on a
-- diagonal step (11.3), so a pure geometry change does not turn the tank; an
-- angry pill adds 50-200 per step, so a real threat still does. Logic in
-- cpathfinder.lua M.route_keep (log tag PF_KEEP). Both 0 = off, the old
-- behaviour exactly. KEEL 0 and 0.
M.PF_REROUTE_KEEP_MARGIN        = 12
M.PF_REROUTE_KEEP_FRAC          = 0.06
-- Most slate restarts in a row that may keep the same old step; at the next
-- one the tank takes the new step. Unused while the two knobs above are 0.
M.PF_REROUTE_KEEP_MAX_RESTARTS  = 3
M.DIJKSTRA_USE_FOR_GOALS        = true  -- replace cost_to in step_eval_queue with dijkstra
                                        -- lookup_by_kind. Pill pools use kind=1 (low-danger
                                        -- slate), other pools use kind=0 (normal-danger slate).
M.DIJKSTRA_EXACT                = true  -- track per-node shell budget so wall_shoot edges
                                        -- deplete shells exactly like cost_to does. true = matches
                                        -- A* bit-for-bit, slightly slower. false = optimistic
                                        -- (assume infinite shells, faster but can plan paths the
                                        -- executor refuses).
M.DIJKSTRA_PILL_DANGER_SCALE    = 0.1   -- danger weighting for the "pill take" Dijkstra slate.
                                        -- Pill goals intentionally drive into danger, so the
                                        -- routing search should under-weight it (matches the
                                        -- 0.1 that step_eval_queue temporarily sets for pill pools).

-- Strategic pill placement (idle deployment near front line / friendly base)
M.STRATEGIC_PLACE_ENABLED       = true
M.STRATEGIC_PLACE_SEARCH_RADIUS = 12    -- tiles around the tank to search for a placement spot. Widened from 8: the spot-quality floor (STRATEGIC_PLACE_MIN_SCORE) holds placement whenever no GOOD spot is within range, so a too-tight radius made a slightly-forward tank carry pills forever (its 8-tile bubble was all front/enemy ground). 12 reaches the good back/guardian spots near our bases without lowering standards. CPU is (2R+1)^2 but bounded by the capacity clamp (place_r) on constrained ticks; far spots also cost more travel (path_cost), so they still only win when worth it.
M.STRATEGIC_PLACE_AGGRO_SEARCH_RADIUS = 14  -- wider scan when filling the AGGRO role: aggro tiles sit beyond the front (negative influence), deeper than the default radius reaches from the tank's (rear) position. Lets a good forward aggro tile up to 14 tiles out be found + placed.
-- ── Focused spike placement (2026-11-01, Andrew) ──
-- FOCUS_SPIKE_ENABLED is the master switch. Off = the placement scan is
-- exactly the old one. On, ONLY for a tile whose category is "aggro"
-- (PP.classify): goals.lua eval_place_pill_strategic and its heatmap mirror
--   * also score every tile within PILL_FIRE_RANGE (a 17x17 square) of each
--     hostile base this bot has seen (world.bases), when the scan can place
--     an aggro pill at all. Tiles already in the tank square are skipped;
--   * ebase: + ENEMY_BASE_BONUS per hostile base within PILL_FIRE_RANGE
--     (Manhattan, the same test as the coverage terms);
--   * depth: + DEPTH_WEIGHT per point of enemy influence (-influence),
--     capped at DEPTH_CAP;
--   * no beyond-front penalty (inf) and no own-base proximity (prx);
--   * tank distance (dst) costs TANK_DIST_WEIGHT per tile, not 0.5;
--   * the centre bias (ctr) uses the hostile base with the most other hostile
--     bases within 2 x PILL_FIRE_RANGE (ties: lower tile id), not the normal
--     centre. Same CENTER_BIAS_CAP / _WEIGHT.
-- builder.lua then sends the builder from up to PLACE_DISPATCH_MAX_DIST with
-- no dispatch trigger, and init.lua drops the goal once the builder is out,
-- so the tank does not keep driving in. Off while PILL_PLACE_TURTLE is on.
-- PRESETS.keel = false.
M.FOCUS_SPIKE_ENABLED                   = true
M.FOCUS_SPIKE_PLACE_ENEMY_BASE_BONUS  = 60    -- per hostile base the aggro tile covers
M.FOCUS_SPIKE_PLACE_DEPTH_WEIGHT      = 2     -- per point of enemy influence under the tile
M.FOCUS_SPIKE_PLACE_DEPTH_CAP         = 80    -- most the depth term can add
M.FOCUS_SPIKE_PLACE_TANK_DIST_WEIGHT  = 0.1   -- per tile from the tank (normal tiles: 0.5)
-- ── Focused spike rules (2026-11-01 late, Andrew: "run with this") ──
-- spike.lua owns these. All are read ONLY while FOCUS_SPIKE_ENABLED is on,
-- except the SPIKE_REPAIR_* / SPIKE_CARE_* group (see below). A rule that
-- fails sends the pill to the normal (old) aggro placement, never alone.
--  * Base lead (FOCUS_SPIKE_BASE_RULE): bases this bot's world model holds as
--    ours ("friendly") and theirs ("hostile"); deep only when
--    ours >= theirs x BASE_RATIO and ours - theirs >= BASE_LEAD.
--  * Pills (FOCUS_SPIKE_PILL_RULE): team pills (our deployed live pills +
--    this tank's carried + pills allies advertise as carried) >= MIN_PILLS,
--    and the front role at its NORMAL portfolio target (PP.normal_targets).
--  * Pair (FOCUS_SPIKE_PAIR): "off" = one focused spike per pill (the first
--    version of this rule). "solo" = deep only with a second pill ready:
--    this tank carries >= 2 pills and wood for both (2 x PILL_PLACE_TREE_COST).
--    The tank holds at its dispatch tile while the builder makes both trips;
--    the second trip goes first (SPIKE_PAIR_SECOND_COST, builder pool waits).
--    The second tile: aggro, within SPIKE_PAIR_COVER_DIST (euclid) of the
--    first with clear line of sight, within PLACE_DISPATCH_MAX_DIST of the
--    tank, not forest; ebase gives no credit for a hostile base the first
--    already covers. It must land within SPIKE_PAIR_WINDOW ticks of the
--    first. A miss: the first gets spike care at once and the area (within
--    SPIKE_FAIL_COOLDOWN_RADIUS of the first) gets no focused spike for
--    SPIKE_FAIL_COOLDOWN ticks. "team" (an ally carrying a pill joins by
--    advert) is NOT built yet: it acts as "solo".
M.FOCUS_SPIKE_BASE_RULE       = true
-- Neutral as enemy (FOCUS_SPIKE_NEUTRAL_AS_ENEMY, 2026-11-01, Andrew: "let's
-- do all our stuff from now on with FOCUS_SPIKE_NEUTRAL_AS_ENEMY but I'm glad
-- it's a knob we can tweak later"). On: the base lead rule's "theirs" is
-- hostile + neutral + every base whose owner this bot does not know (on the
-- map but not seen yet, or a record with no owner). Off: hostile only.
-- PRESETS.keel = false (no effect there: the focused spike is off).
M.FOCUS_SPIKE_NEUTRAL_AS_ENEMY = true
M.FOCUS_SPIKE_BASE_RATIO      = 1.5
M.FOCUS_SPIKE_BASE_LEAD       = 3
M.FOCUS_SPIKE_PILL_RULE       = true
M.FOCUS_SPIKE_MIN_PILLS       = 8
M.FOCUS_SPIKE_PAIR            = "solo"   -- "off" | "solo" | "team" (team = solo for now)
M.SPIKE_PAIR_WINDOW          = 300      -- ticks from the first landing to the second landing
M.SPIKE_PAIR_COVER_DIST      = 8        -- tiles (euclid) between the two spikes, with LOS
M.SPIKE_PAIR_SECOND_COST     = 1        -- pool cost of the second trip (wins the tank pool)
M.SPIKE_FAIL_COOLDOWN        = 1500     -- ticks with no focused spike near a failed pair
M.SPIKE_FAIL_COOLDOWN_RADIUS = 16       -- tiles (U.rdist) around the first spike
M.SPIKE_SYNC_TICKS           = 50       -- reserved for "team" (not built)
M.SPIKE_JOIN_TIMEOUT         = 750      -- reserved for "team" (not built)
-- PP_DEFAULT_* (Andrew, 2026-12-04, HELM: "the goal is to have almost 0
-- pills in tanks"; values 20/50/30): the normal pill portfolio shares
-- (pill_portfolio.lua) when no "portfolio=B/F/A[/U]" token is given, as
-- back / front / aggro / utility fractions that sum to 1. Utility 0 means
-- no pill is held in a tank as a utility reserve: PP targets_for gives a
-- 0-share role no leftover slot, so the utility target is 0 and goals.lua
-- PLACE_HOLD_UTIL never holds a carried pill (and the last-pill 1.5x cost
-- never applies). Bob's Country Bunker bot0 held 1 pill for ~1,950 brain
-- ticks with util=2 <= reserve=2 under the old 15% share. A "portfolio="
-- token still overrides these. The win shares (FOCUS_SPIKE_WIN_*) and
-- utility to aggro are unchanged (utility to aggro adds 0 here).
-- KEEL / MAST: 0.20 / 0.45 / 0.20 / 0.15 (the old shares; BACK needs no row).
M.PP_DEFAULT_BACK  = 0.20
M.PP_DEFAULT_FRONT = 0.50
M.PP_DEFAULT_AGGRO = 0.30
M.PP_DEFAULT_UTIL  = 0
-- PP_UTIL_PER_PILLS (Andrew, 2026-12-10, HELM): a number N > 0 makes the
-- utility target ceil(total / N) pills (capped at total) in place of the
-- utility share; the rest of the pills split over front / aggro / back by
-- their shares (pill_portfolio.lua targets_for). 8 pills -> 1, 9 -> 2.
-- Utility to aggro (M.u2a_on) still gives utility 0. 0 = off: the share
-- rule above (PRESETS.mast and PRESETS.keel).
M.PP_UTIL_PER_PILLS = 8  -- Andrew, 2026-12-10: utility target = ceil(total / 8)
-- UTIL_RESERVE_TEAM_VIEW (bug fix 2026-12-10, scenario util_reserve_place,
-- debug session 20261210_120846_1_final_util_reser_602c6c): two allies, 12
-- team pills, utility target 2, p0 carried 2 and p1 carried 1. Each bot saw
-- team utility 3 > 2 on its own; p1 placed at t=1447 and p0 (its 2-carry
-- bypass) at t=1450, and the team ended at utility 1. true = the utility
-- reserve tests count the pills that allies are about to put down as
-- already placed (place_pending.team_util): an ally's pending placement
-- (lgmd "P" builder trip; a place_pill_strategic goal from a lower player
-- number), and every pill past the first in an ally's tank (the 2-carry
-- bypass will place it). Read by the PLACE_HOLD_UTIL guard (goals.lua), the
-- spare pill panic (builder.lua: placed only while team utility > target;
-- before, it ran only when the target was 0, so never with
-- PP_UTIL_PER_PILLS) and the pill line lone-pill skip (place_line.lua).
-- false = each bot counts team utility alone (PRESETS.mast and keel).
M.UTIL_RESERVE_TEAM_VIEW = true               -- bug fix 2026-12-10
-- Win shares (FOCUS_SPIKE_WIN_SHARES, 2026-11-01 night, Andrew: "up the
-- proportion of aggressive pills in those 'we could win if we spiked'
-- situations"). While the base lead rule and the pill rule both pass (a rule
-- whose knob is off counts as a pass, as in spike.check), the portfolio
-- targets (PP.targets) become WIN_BACK / WIN_FRONT / WIN_AGGRO / WIN_UTIL,
-- label source "win". When they stop passing, the normal shares come back
-- (the defaults, or the "portfolio=" token's shares). The pill rule always
-- reads the NORMAL front target, so the switch cannot turn itself off.
-- Log line: FOCUS_SPIKE_WIN_SHARES. Read only while FOCUS_SPIKE_ENABLED is
-- on, so PRESETS.keel needs no entry.
M.FOCUS_SPIKE_WIN_SHARES      = true
M.FOCUS_SPIKE_WIN_BACK        = 0.10
M.FOCUS_SPIKE_WIN_FRONT       = 0.40
M.FOCUS_SPIKE_WIN_AGGRO       = 0.35
M.FOCUS_SPIKE_WIN_UTIL        = 0.15
-- Utility to aggro (FOCUS_SPIKE_UTIL_TO_AGGRO, 2026-11-01, Andrew: "When 'I
-- can deep spike!' kicks in, yes, utility should be 0. Let's use those pills
-- to attack."). At the same moment as the win shares (the base lead and pill
-- rules pass), the live utility share becomes 0 and its share goes to aggro:
-- with win shares on 10/40/50/0, with win shares off (normal 20/45/20/15,
-- MAST) 20/45/35/0; the HELM normal 20/50/30/0 has no utility to move.
-- A role with share 0 gets no leftover slot (PP targets_for), so the
-- utility reserve is 0: no PLACE_HOLD_UTIL hold and no last-pill 1.5x
-- cost. When the rules fail again, the utility share comes back. The pill
-- rule reads the NORMAL targets, so the switch cannot turn itself off.
-- Log line: FOCUS_SPIKE_UTIL_TO_AGGRO. PRESETS.keel = false.
M.FOCUS_SPIKE_UTIL_TO_AGGRO   = true
-- ── Focused spike deny plan and team vote (2026-11-01, Andrew: "the true
-- 'focused' spikes ... requires a passing vote of majority (not all)") ──
-- FOCUS_SPIKE_RULE: "deny" = focus_vote.lua: with no passed vote, play is
-- KEEL (no deep placement, normal shares, no spike care). "count" = the base
-- lead and pill rules above, per bot (the first builds, kept for benches).
-- The deny plan, from each bot's own world model, about once per PLAN_INTERVAL:
--  * clusters: single-link groups of bases within CLUSTER_GAP tiles (euclid);
--  * target bases: every base not ours (hostile, neutral, unknown); a base
--    with no known position counts in the total but cannot be covered;
--  * cover tiles per cluster: greedy, every target base within
--    PILL_FIRE_RANGE (euclid, inclusive) of our pills (our live pills count);
--    placeable, not forest, out of range of every known live hostile pill.
--    A cluster with a base that cannot be covered is skipped;
--  * defense per cluster (armour = last seen hp / 15):
--      pills:  armour per known hostile pill within PILL_FIRE_RANGE +
--              DEFENSE_PILL_MARGIN of a target base or cover tile;
--      tanks:  DEFENSE_TANK_WEIGHT per enemy tank seen within
--              DEFENSE_TANK_RANGE in the last DEFENSE_TANK_MEMORY ticks;
--      route:  armour x DEFENSE_ROUTE_WEIGHT per hostile pill that sees a
--              tile of the lowest-cost route from our nearest base or pill
--              (exposed tiles cost ROUTE_EXPOSED_COST more; a tank in a 2x2
--              forest block 3+ tiles away on either axis is hidden, the
--              engine rule); each pill counted once;
--      detour: DEFENSE_DETOUR_WEIGHT per 10 tiles the route is longer than
--              the straight line.
--    Label: shallow (no route tile in hostile pill range), deep (exposed),
--    hidden ("deep, hidden route": in range but hidden by forest).
--    defense >= DEFENSE_MAX: skipped (no route at all counts as DEFENSE_MAX);
--  * rank = target bases / (tiles + DEFENSE_WEIGHT x defense); with
--    UNDEFENDED_FIRST, clusters with defense < UNDEFENDED_MAX come first;
--    shallow before deep when ranks are within 10%; then nearer our bases;
--  * spare K = team pills - the NORMAL front target; whole clusters, best
--    first, while K and MAX_TILES allow;
--  * pass: planned / total target bases >= DENY_FRAC (and tiles to place).
-- The vote (copy of the reposition vote): a bot whose plan passes and whose
-- placement goal won its pool opens it; ballots: yes + pledge (carried
-- pills, ETA) or no + reason (not_target, tile_covered, home_attacked,
-- better, cooldown, defended); silence = yes; VOTE_WINDOW_TICKS, early when
-- every bot answered. Pass: YES > half the team bots (proposer included,
-- humans do not vote) and pledges >= tiles. Go: tile -> player, nearest ETA
-- first; each assigned bot places at APPROVED_COST. Active APPROVAL_TTL ticks
-- or until every tile is placed; placed tiles keep spike care
-- (SPIKE_CARE_TICKS). Abort: lost_pill, tile_covered, home_attacked
-- (ABORT_HOME_ATTACKED), route_blocked (route defense >= DEFENSE_MAX). Fail or
-- abort: team cooldown VOTE_FAIL_COOLDOWN (not for a fail by "better" only).
-- While active the win shares and utility to aggro switch on (their knobs).
-- PRESETS.keel: FOCUS_SPIKE_ENABLED = false, so none of this runs.
-- "cluster" (2026-11-01, Andrew: "evaluate each cluster and see if we can
-- completely take out refueling in that cluster by spiking"): the same vote,
-- but each plan is ONE cluster, judged on its own. It passes only when the
-- spare pills K can put EVERY target base of that cluster within
-- PILL_FIRE_RANGE of our pills (no DENY_FRAC). Risk per cluster (only what
-- this bot saw; each factor adds; only the total is compared with
-- DEFENSE_MAX, so no factor alone disqualifies):
--   spot:   SPOT_WEIGHT x armour per known hostile pill that can fire at the
--           SAFEST place our tank can stand to send the builder: any
--           tank-passable tile within PLACE_DISPATCH_MAX_DIST (U.leash_dist) of
--           the spike spot from which the builder walk reaches it (forest
--           hiding counts as safe). Pills never shoot builders (pillsUpdate
--           targets tanks only), so a spot in a hostile pill's range is
--           allowed. The cover greedy breaks ties by this.
--   route:  as "deny", on the route to the stand places;
--   detour: as "deny";
--   tanks:  as "deny" (a factor, never a skip alone);
--   spare credit: minus SPARE_CREDIT per spare pill beyond the need (K -
--           need at plan time), at most SPARE_CREDIT_MAX.
-- Hostile pills near the bases that cannot fire at the stand places or the
-- route do not count. Each pill counts once (spot before route). A bot
-- pledges its pills only with armour >= PLEDGE_MIN_ARMOR, else it votes yes
-- with pledge 0. Short pledges fail the vote (why=pledges). During a plan a
-- covered spike spot is re-picked for the same bases; when no spot covers
-- them all the plan aborts (why=incomplete). "deny" and "count" stay as the
-- old options.
M.FOCUS_SPIKE_RULE                 = "deny"   -- "deny" | "cluster" | "count"
M.FOCUS_SPIKE_SPOT_WEIGHT          = 2.0
M.FOCUS_SPIKE_SPARE_CREDIT         = 0.5
M.FOCUS_SPIKE_SPARE_CREDIT_MAX     = 1.0
M.FOCUS_SPIKE_PLEDGE_MIN_ARMOR     = 20       -- of 40
-- Stand places tried with the builder walk sim before a spot counts as out
-- of reach (focus_vote.best_stand).
M.FOCUS_SPIKE_STAND_REACH_CHECKS   = 8
-- Ticks a plan spot's stand place is kept (focus_vote.plan_stand) while the
-- known hostile pills do not change.
M.FOCUS_SPIKE_STAND_CACHE_TICKS    = 250
-- Single-link gap between bases of one cluster (euclid, inclusive). 9 =
-- the shooting distance of a pill (2026-11-01, Andrew: "16 tiles is too big.
-- We need that to be shooting distance of a pill, 9 tiles"). Read only while
-- FOCUS_SPIKE_ENABLED is on (PRESETS.keel: off).
M.FOCUS_SPIKE_CLUSTER_GAP          = 9
M.FOCUS_SPIKE_DENY_FRAC            = 0.5
M.FOCUS_SPIKE_PLAN_INTERVAL        = 50       -- ticks between plans
-- FOCUS_PLAN_OFFSET_MODE (2026-11-06): which tick of each
-- FOCUS_SPIKE_PLAN_INTERVAL a bot makes its spike plan on.
--   "first": the first tick the plan code runs, then every INTERVAL ticks
--            after the last plan. Bots that join together all plan on the
--            same tick (8-9 ms early in the game, most of the budget kills).
--   "slot":  game time, by player slot: the plan tick is one tick after the
--            slot's REPLAN_OFFSET_MODE="slot" replan tick, so no two slots
--            plan on the same tick and no plan lands on any slot's replan tick.
-- A plan tick that the bot misses (no think on that tick) runs on the next tick.
-- Plans made for a vote ballot (focus_vote.ballot) do not change.
-- KEEL "first" (today's behaviour).
M.FOCUS_PLAN_OFFSET_MODE           = "slot"
M.FOCUS_SPIKE_MAX_TILES            = 12       -- fits the 124-byte message
M.FOCUS_SPIKE_VOTE_WINDOW_TICKS    = 25
M.FOCUS_SPIKE_APPROVED_COST        = 80
-- FOCUS_SPIKE_PLAN_FLAT (2026-11-02): the pool row of a plan tile keeps
-- FOCUS_SPIKE_APPROVED_COST after the phase weight and gets no influence
-- x2 (goals.focus_plan_flat). A spike spot is always in enemy ground, so
-- the x2 always applied: in run10 the row won 7 of 687 pool passes and no
-- spike pill was placed. Not while armour <= ARMOUR_LOW or shells <=
-- SHELLS_LOW (refuel and flee win). Switch and commitment penalties still
-- apply. KEEL false (old pricing); keel_focus, _loose, _bench true.
M.FOCUS_SPIKE_PLAN_FLAT            = false
M.FOCUS_SPIKE_APPROVAL_TTL         = 1500
M.FOCUS_SPIKE_VOTE_FAIL_COOLDOWN   = 1500
M.FOCUS_SPIKE_HOME_ATTACK_RANGE    = 8
M.FOCUS_SPIKE_ABORT_HOME_ATTACKED  = true
-- How an active plan tests "home attacked" for the abort: "base_lost" (a
-- base that was ours at the go is lost) or "tank_near" (the ballot test: an
-- enemy tank within FOCUS_SPIKE_HOME_ATTACK_RANGE of one of our bases).
M.FOCUS_SPIKE_HOME_ABORT_RULE      = "base_lost"
-- FOCUS_SPIKE_HOME_ABORT_NEAR (2026-11-02, with "base_lost"): 0 = every lost
-- base ends the plan (the old rule). > 0 = only a lost base within this many
-- tiles of the bot's tank ends it; a farther loss is dropped and the plan
-- goes on. Why: in the bench, 19 of 26 home_attacked ends lost a base 13-41
-- tiles from both plan bots, and the base stayed lost 2 minutes later in 19
-- of 26, so the abort did not win it back. KEEL 0. Focus presets 0 too:
-- 16 gave the same losses (4 of 12) and +1 focus base in bench n6.
M.FOCUS_SPIKE_HOME_ABORT_NEAR      = 0
-- FOCUS_SPIKE_SOLO_CARRIER (2026-11-02): with FOCUS_SPIKE_ALL_AGGRO, only the
-- team bot that carries the most pills (tie: lower player number) picks
-- spike spots; the other plan bots hold no spot and keep their normal goals
-- (defend, recapture, refuel). false = every carrier picks (the old rule).
-- KEEL false. Focus presets false too: true gave 5 losses (4 before) and
-- 55 focus bases at the end (61 before) in bench n8.
M.FOCUS_SPIKE_SOLO_CARRIER         = false
-- When a bot on an active plan learns a hostile pill in fire range of a plan
-- tile: "abort" ends the plan; "repick" finds one new tile for the bases that
-- tile was to cover (same bot), or drops those bases, and aborts only when the
-- bases left fall below FOCUS_SPIKE_DENY_FRAC of all target bases.
M.FOCUS_SPIKE_TILE_COVERED_RULE    = "abort"
M.FOCUS_SPIKE_BETTER_MARGIN        = 0.1      -- "better": my planned fraction beats theirs by this
M.FOCUS_SPIKE_STDERR_LOG           = false    -- plain print() lines for the bench
-- Bench event file: with FOCUS_SPIKE_STDERR_LOG on and this set to a file
-- name, each bench line is also appended to <brain dir>/fs_events/<name>.
-- A release WinBoloDS drops brain print() output (wb_log debug level is
-- compiled out), so the bench reads this file. "" = off. The fs_events
-- folder must exist (the brain does not create folders).
M.FOCUS_SPIKE_EVENT_FILE           = ""
M.FOCUS_SPIKE_DEFENSE_PILL_MARGIN  = 2
M.FOCUS_SPIKE_DEFENSE_TANK_RANGE   = 12
M.FOCUS_SPIKE_DEFENSE_TANK_MEMORY  = 600
M.FOCUS_SPIKE_DEFENSE_TANK_WEIGHT  = 0.5
M.FOCUS_SPIKE_DEFENSE_ROUTE_WEIGHT = 2.0
M.FOCUS_SPIKE_DEFENSE_DETOUR_WEIGHT = 0.5
M.FOCUS_SPIKE_DEFENSE_WEIGHT       = 1.0
M.FOCUS_SPIKE_DEFENSE_MAX          = 3.0
M.FOCUS_SPIKE_UNDEFENDED_FIRST     = true
M.FOCUS_SPIKE_UNDEFENDED_MAX       = 0.5
M.FOCUS_SPIKE_ROUTE_EXPOSED_COST   = 50       -- extra route cost of a tile a hostile pill sees
M.FOCUS_SPIKE_ROUTE_PAD            = 12       -- route search box padding (tiles)
M.FOCUS_SPIKE_ROUTE_CACHE_TICKS    = 1500
-- Spike care (SPIKE_REPAIR_PRIORITY). Read OUTSIDE the deep path (builder
-- pool, the tank repair_pill pool, the spkd advert), so PRESETS.keel = false.
-- A spike pill is one this bot placed by the deep rule (seen to land), or
-- one an ally advertises (spkd=XXYYCCCC: tile + tick low 16 bits). For
-- SPIKE_CARE_TICKS after it lands, and while its tile still classifies as
-- aggro: builder pool rebuild/topup rows on it get + SPIKE_REPAIR_BONUS
-- (chip spike_care{} on the BP line), top up from SPIKE_REPAIR_MIN_MISSING hp
-- missing (normal BUILDER_POOL_TOPUP_MIN_MISSING), and reach
-- SPIKE_REPAIR_LEASH tiles (normal repair leash 11); the tank repair_pill row
-- on it costs x (1 - SPIKE_REPAIR_TANK_DISCOUNT).
-- Bonus 200: the farm row tops out near 159 and a routine 4-hp top-up is
-- 120 - trip, so a 1-hp spike top-up (30 - trip + 200) still outranks both.
M.SPIKE_REPAIR_PRIORITY      = true
M.SPIKE_CARE_TICKS           = 3000
M.SPIKE_REPAIR_BONUS         = 200
M.SPIKE_REPAIR_MIN_MISSING   = 1
M.SPIKE_REPAIR_LEASH         = 15
M.SPIKE_REPAIR_TANK_DISCOUNT = 0.5
-- Care by range (2026-11-01, Andrew: "just make any pill that's in range of
-- an enemy base have that discount"). On: spike care (SPIKE_REPAIR_BONUS on
-- builder repair rows, the wider SPIKE_REPAIR_LEASH, the tank repair discount
-- and the FOCUS_SPIKE_DEFEND_DISCOUNT on defend_pill) goes to ANY live pill of
-- ours with a hostile base within PILL_FIRE_RANGE (euclid, inclusive), as this
-- bot knows the bases. It does not depend on the pill class. The care starts
-- when the pill comes in range (care src "range") and keeps the normal time
-- limits (SPIKE_CARE_TICKS; FOCUS_SPIKE_DEFEND_TICKS for the defend discount).
-- Every care tag (also a plan tag) goes when no hostile base is in range, for
-- example after we take the base. false = off (the default and PRESETS.keel):
-- care needs the aggro class, as before. keel_focus, _loose and _bench on.
M.FOCUS_SPIKE_CARE_BY_RANGE  = false
-- Spike defend discount (2026-11-01, Andrew: "a 30% discount on defend_pill
-- for say 120 seconds"). A pill placed on a spot of a passed focused spike
-- plan (care src "plan": every bot of the team tags it when it sees it land)
-- gets its defend_pill cost x (1 - FOCUS_SPIKE_DEFEND_DISCOUNT) for
-- FOCUS_SPIKE_DEFEND_TICKS after it lands (6000 = 120 s at 50 ticks/s). It
-- applies before the well-defended clamp, so a held pill is still raised to
-- DEFEND_WELL_DEFENDED_COST (chip spike_defend{x0.70} on the defend_pill row).
-- 0 = off (the default and PRESETS.keel); keel_focus, _loose, _bench 0.30.
M.FOCUS_SPIKE_DEFEND_DISCOUNT = 0
M.FOCUS_SPIKE_DEFEND_TICKS    = 6000
-- Neutral pills in the cluster plan (2026-11-01, Andrew: "if there are
-- neutrals in range of the cluster, we can score that lower, since those
-- would interfere with the enemy refuelling there, too"). A neutral pill has
-- no allies, so pillsUpdate fires at every team's tanks. On:
--  * cover: a target base within PILL_FIRE_RANGE of a known live neutral
--    pill counts as covered, as our own pills do (a cluster covered that way
--    needs 0 spike pills and is not proposed);
--  * risk: neutral pills count like hostile pills in the stand place and
--    route exposure (armour / 15 x weight, forest hiding counts).
-- Only what this bot saw (last seen armour > 0). Plan line: ncov=<base ids>.
-- false = off (the default and PRESETS.keel); keel_focus, _loose, _bench on.
M.FOCUS_SPIKE_NEUTRAL_PILL_COVER = false
-- Adaptive spike spot (2026-11-01, Andrew: "a focus spike is just that a
-- focus, not even a specific slot. There should be a scoring that gets
-- updated over time of best spot. It could change if ex. wall so built where
-- first spot was chosen." and "If it can get close to spike its safer. Long
-- lgm run out is risky. But risks should be taken sometimes."). On: a passed
-- vote gives each pledged bot target BASES (claims, go verb fsk), not fixed
-- spike spots. Every FOCUS_SPIKE_RESCORE_TICKS each claiming bot scores the
-- spike spots within PILL_FIRE_RANGE of its claimed bases that are not yet
-- covered, from where its tank is now:
--   score = FOCUS_SPIKE_BASE_PAYOFF x claimed bases newly covered
--           - (stand risk + route risk + travel cost + builder run cost)
--   stand risk  = FOCUS_SPIKE_SPOT_WEIGHT x armour/15 per known hostile pill
--                 that sees the stand place;
--   route risk  = FOCUS_SPIKE_DEFENSE_ROUTE_WEIGHT x armour/15 per other
--                 hostile pill that sees the tank's map path to the stand;
--   travel cost = floor(tank -> stand distance / 10) x DEFENSE_DETOUR_WEIGHT;
--   builder run = FOCUS_SPIKE_LGM_RUN_COST per tile, stand -> spot (euclid).
-- The stand place: see FOCUS_SPIKE_STAND_RADIUS (KEEL: the tank-passable
-- tile within PLACE_DISPATCH_MAX_DIST, U.leash_dist, with the lowest stand
-- risk + builder run cost). The payoff: see FOCUS_SPIKE_CLOSE_PAYOFF and
-- FOCUS_SPIKE_MULTI_BOOST. A spot is left
-- out when it is not placeable now, or when its danger (stand risk + route
-- risk) is over FOCUS_SPIKE_DEFENSE_MAX. A hostile or neutral pill near the
-- spot does not rule it out (bug fix, 2026-11-01): a pill never shoots a
-- builder or a pill, so only the tank risk counts. The travel and builder run costs are not danger:
-- they never rule a spot out by themselves.
-- The bot changes its spot only for a score better by FOCUS_SPIKE_SWITCH_MARGIN
-- (20% of the current score, at least 0.20). A claimed base no spot can cover
-- is released (claim verb fsc) for another bot to take.
-- false = off (the default and PRESETS.keel); keel_focus, _loose, _bench on.
M.FOCUS_SPIKE_ADAPTIVE_SPOT   = false
-- FOCUS_SPIKE_RESCORE_TICKS: the brain ticks from the start of one rescore
-- pass to the start of the next. KEEL 50 (1 s); keel_focus, _loose, _bench
-- 100 (2 s).
M.FOCUS_SPIKE_RESCORE_TICKS   = 50     -- brain ticks (1 s)
-- FOCUS_SPIKE_RESCORE_SLICES: the thinks one levelling rescore pass
-- (FOCUS_SPIKE_ALL_AGGRO) is cut into, for a lower CPU peak per think. Each
-- think scores the next 1/N of the spots (the stand search and the route
-- risk). The spot of the bot stays until the pass is finished; the pick,
-- change and drop rules apply only then. The inputs (tank tile, boat
-- state, m, S, every c(b)) are fixed at the start of the pass; a change of
-- them mid-pass waits for the next pass. The builder out of the tank or no
-- pill carried throws the pass away. The answer is the same as one full
-- pass while the world does not change.
-- The first pick of a plan waits N thinks. The claim mode is always one
-- pass. KEEL 1 (the full pass in one think); keel_focus, _loose, _bench 5.
M.FOCUS_SPIKE_RESCORE_SLICES  = 1
M.FOCUS_SPIKE_BASE_PAYOFF     = 1.0
M.FOCUS_SPIKE_LGM_RUN_COST    = 0.1    -- per tile, stand place -> spike spot
M.FOCUS_SPIKE_SWITCH_MARGIN   = 0.20
-- Spike spots fully scored per rescore (the rest are cut by payoff, then by
-- distance from the tank), and builder reach checks per rescore.
M.FOCUS_SPIKE_RESCORE_MAX_SPOTS = 40
M.FOCUS_SPIKE_RESCORE_REACH_CHECKS = 4
-- Wide stand search (2026-11-01, Andrew approved): the tiles a stand place of
-- a spike spot may be on, Manhattan from the spot (at most
-- PLACE_DISPATCH_MAX_DIST). 1 = KEEL: the old search (the lowest stand risk +
-- builder run, nearest ring first, no travel and no route in the pick). > 1:
--  step A ranks every tank-passable tile within the radius that the tank's
--  Dijkstra map reaches by stand risk + builder run + travel (ties: the
--  shorter map distance, then the lower tile key);
--  step B traces the route risk (M.path_risk along the map path) only for
--  the best 3 of step A. The stand place is the one of the 3 with the lowest
--  stand + route + travel + run whose danger is allowed.
-- With a radius > 1 every spike spot found is scored (no
-- FOCUS_SPIKE_RESCORE_MAX_SPOTS cut).
M.FOCUS_SPIKE_STAND_RADIUS    = 1
-- Closer = more payoff (2026-11-01, Andrew approved): on, the payoff for each
-- base of S a spot covers is FOCUS_SPIKE_BASE_PAYOFF x (R + 1 - d) / R, d =
-- euclid spot -> base, R = PILL_FIRE_RANGE (8: (9 - d) / 8; 1.00 at d = 1,
-- 0.625 at d = 4, 0.125 at d = 8). false = KEEL: BASE_PAYOFF per base.
M.FOCUS_SPIKE_CLOSE_PAYOFF    = false
-- Multi-base boost (2026-11-01, Andrew approved): when 2 or more bases of S
-- are within FOCUS_SPIKE_MULTI_RADIUS (euclid, inclusive) of the spot, the
-- payoff is multiplied by FOCUS_SPIKE_MULTI_BOOST. Example (close payoff on):
-- 4 tiles from two bases = (0.625 + 0.625) x 1.5 = 1.875. 1.0 = KEEL.
M.FOCUS_SPIKE_MULTI_RADIUS    = 5
M.FOCUS_SPIKE_MULTI_BOOST     = 1.0
-- Ticks a released base waits for a taker before the plan ends incomplete.
M.FOCUS_SPIKE_RELEASE_WAIT    = 100
-- All aggressive pills in a spike (2026-11-01, Andrew: "we need to push for
-- using ALL the aggressive pills in a spike", and "of a cluster, count the min
-- times a base is covered, then find all the bases covered by that many, and
-- then favor a point that will cover those bases or as many as they can").
-- Needs FOCUS_SPIKE_ADAPTIVE_SPOT. On, while a plan is active:
--  * Reservation: every pill a team bot carries (also one it picks up during
--    the plan) is for the spike. No other goal or build path places it: only
--    a spike spot of the plan, or a repair of a pill that stands already.
--  * Levelling: for each target base b of the plan, c(b) = our live pills
--    within PILL_FIRE_RANGE (euclid, inclusive; with
--    FOCUS_SPIKE_NEUTRAL_PILL_COVER also the live neutral pills) + the spike
--    spots placed by the plan + the spike spots that teammates picked and did
--    not build yet (go verb fss). m = min c(b); S = the bases with c(b) = m.
--    The payoff of a spot = FOCUS_SPIKE_BASE_PAYOFF per base of S it covers;
--    the rest of the score is as above. No base claims.
--  * End: why=all_laid when no team bot carries a pill and no picked spot is
--    left (at least one plan spike pill placed), why=ttl at
--    FOCUS_SPIKE_APPROVAL_TTL. With no pill placed, or when no bot has a
--    picked spot for FOCUS_SPIKE_RELEASE_WAIT while pills are left: abort
--    incomplete.
-- The pill roles are not written: the normal pill evaluation classifies the
-- spike pills. false = off (the default and PRESETS.keel); keel_focus, _loose
-- and _bench on.
M.FOCUS_SPIKE_ALL_AGGRO       = false
M.STRATEGIC_PLACE_FRONT_WEIGHT  = 3.0  -- bonus per tile of proximity to front line
M.STRATEGIC_PLACE_BASE_WEIGHT   = 2.0   -- bonus per tile of proximity to nearest friendly base
M.STRATEGIC_PLACE_THREAT_WEIGHT = 1.5   -- penalty per unit of threat.at(pos)
M.STRATEGIC_PLACE_PILL_SPACING  = 5     -- target minimum tile gap from existing friendly pills
-- Clustering penalty grows exponentially as a spot crowds an existing friendly
-- pill: pen = W * (BASE ^ (SPACING - dist) - 1), clamped to CAP. With W=25,
-- BASE=2, SPACING=5: dist 4???25, 3???75, 2???175, 1???375 (capped 400). Past the
-- ~150 MIN_SCORE floor by dist 2, so placement effectively refuses < ~3 tiles
-- and is nudged toward the full 5-tile gap.
M.STRATEGIC_PLACE_PILL_PENALTY_W    = 25    -- exponential penalty scale
M.STRATEGIC_PLACE_PILL_PENALTY_BASE = 2.0   -- exponential growth base (per tile closer)
M.STRATEGIC_PLACE_PILL_PENALTY_CAP  = 400   -- clamp on the clustering penalty
M.STRATEGIC_PLACE_LOS_WEIGHT    = 0.5   -- bonus per tile of LOS coverage
M.STRATEGIC_PLACE_LOS_DIRS      = 8     -- number of directions to sample for LOS
M.STRATEGIC_PLACE_LOS_MAX_RANGE = 8     -- max tiles to trace per LOS ray
M.STRATEGIC_PLACE_BASE_COST     = 60    -- base cost so it loses to attack/capture but beats explore
-- Near-enemy-tank placement penalty (combat zone): flat add to a NON-emergency
-- place_pill_strategic cost when an enemy tank is within euclidean range of the
-- chosen spot. CLOSE supersedes NEAR. The offensive_build emergency drop is exempt.
M.STRATEGIC_PLACE_NEAR_TANK_DIST     = 10
M.STRATEGIC_PLACE_NEAR_TANK_PENALTY  = 30
M.STRATEGIC_PLACE_CLOSE_TANK_DIST    = 7
M.STRATEGIC_PLACE_CLOSE_TANK_PENALTY = 60
M.STRATEGIC_PLACE_MAX_BASE_DIST       = 15    -- don't place pills too far from bases
M.STRATEGIC_PLACE_DEFENSE_RADIUS      = 8     -- radius to count defending pills
-- PLACE_DEFENSE_NEED_RADIUS (Andrew, 2026-12-06): the strategic placement
-- sc2 "base defense need" term (eval scan and heatmap mirror only) counts
-- friendly pills within this radius (Manhattan, count_pills_near) instead of
-- STRATEGIC_PLACE_DEFENSE_RADIUS: a pill 5-8 away gave little real support,
-- so the spot lost its underdefended bonus. The unguarded-base checks keep
-- STRATEGIC_PLACE_DEFENSE_RADIUS. PRESETS.mast and PRESETS.keel = 8 (old).
M.PLACE_DEFENSE_NEED_RADIUS = 4                -- tiles (U.rdist); Andrew, 2026-12-06
M.STRATEGIC_PLACE_UNDERDEFENDED_BONUS = 50    -- bonus per missing defender (target: 2)
M.STRATEGIC_PLACE_BEYOND_FRONT_PENALTY = 100  -- penalty for placing in enemy territory
M.STRATEGIC_PLACE_FRONT_PROX_CAP      = 80    -- influence cap for front proximity bonus
M.STRATEGIC_PLACE_FRONT_PROX_WEIGHT   = 0.5   -- weight for front proximity score
M.STRATEGIC_PLACE_SPACING_BONUS       = 15    -- bonus for a well-spaced spot (>= SPACING, <= BONUS_MAX)
M.STRATEGIC_PLACE_SPACING_BONUS_MAX   = 8     -- upper tile bound for the spacing bonus (still in mutual fire support)
M.STRATEGIC_PLACE_OFFENSIVE_THRESHOLD = 0.6   -- strength ratio to switch to offensive
M.STRATEGIC_PLACE_SPIKE_BONUS         = 80    -- bonus for placing adjacent to hostile base
-- Carry-time urgency: every tick a pill sits in the tank, place_pill cost
-- drops by this much, capped. After ~600 ticks the pill is essentially free.
M.STRATEGIC_PLACE_CARRY_DISCOUNT_PER_TICK = 0.5
M.STRATEGIC_PLACE_CARRY_DISCOUNT_MAX      = 300

-- Carry value penalties ??? increase placement cost when carrying is useful
M.STRATEGIC_PLACE_CARRY_EARLY_PENALTY     = 40   -- opening/early_expansion phase
M.STRATEGIC_PLACE_CARRY_CAPTURE_PENALTY   = 60   -- dead pill nearby to capture
M.STRATEGIC_PLACE_CARRY_ATTACK_PENALTY    = 30   -- currently attacking a pill
M.STRATEGIC_PLACE_CARRY_CAPTURE_RANGE     = 15   -- tiles: dead pill within this triggers carry

-- Enemy pill proximity scoring
M.STRATEGIC_PLACE_ENEMY_PILL_DANGER_RANGE  = 7    -- within fire range = penalty
M.STRATEGIC_PLACE_ENEMY_PILL_DANGER_PEN    = 80   -- penalty for being in fire range
M.STRATEGIC_PLACE_ENEMY_PILL_SWEET_MIN     = 8    -- sweet spot min distance
M.STRATEGIC_PLACE_ENEMY_PILL_SWEET_MAX     = 11   -- sweet spot max distance
M.STRATEGIC_PLACE_ENEMY_PILL_SWEET_BONUS   = 40   -- bonus for crossfire support position
M.STRATEGIC_PLACE_ENEMY_PILL_FAR_RANGE     = 15   -- outer limit for small bonus
M.STRATEGIC_PLACE_ENEMY_PILL_FAR_BONUS     = 10   -- small bonus for general proximity
-- PLACE_ENEMY_REACH (2026-11-02): the placement scan's rch term. rch = this
-- weight x (known hostile pills + known hostile bases) a pill on the spot
-- could shoot: Euclidean tile distance <= PILLBOX_RANGE_WU / 256 (8 tiles
-- under classic rules; the live pill_range when LIVE_PHYSICS_PILL_RANGE_WU
-- is on), the same test as the engine's utilIsItemInRange. Hostile = owner
-- "hostile" in this bot's own world model (not ours, not allied); neutral
-- pills, dead pills (health 0) and carried pills do not count. On a focused
-- spike tile ebase already pays for hostile bases, so rch counts pills only
-- there. 0 = no rch term (the old scoring). KEEL 0.
M.PLACE_ENEMY_REACH = 0
-- LONG_BUILD_TERMS (Andrew, 2026-12-04): three extra terms for the regular
-- strategic placement scan (longbuild.lua), only when the clamped scan radius
-- is >= LONG_BUILD_MIN_RADIUS and the build is not urgent (place_urgent), not
-- turtle, not a focused spike tile (deep) and not a spike pair second.
--   enm  -W x (1 - d/(R+1)) x (1 - age/T) per enemy tank seen within the last
--        T brain ticks within R tiles (Euclidean), sum capped at ENEMY_CAP;
--   fcov +COVER_W per friendly live pill within PILL_FIRE_RANGE, max COVER_MAX;
--   sea  -SEA_W x max(0, share - FREE) / (1 - FREE), share = outer deep sea
--        tiles in the radius-8 disc (border-seeded flood fill, plus any deep
--        sea component >= SEA_MIN_COMPONENT tiles); waived near a friendly base.
--   enm + sea capped at PENALTY_CAP. Each weight 0 = that term off.
-- false = the old scan (KEEL, MAST).
M.LONG_BUILD_TERMS = true                      -- Andrew, 2026-12-04
M.LONG_BUILD_MIN_RADIUS = 5                    -- tiles (clamped scan radius); Andrew, 2026-12-04
M.LONG_BUILD_ENEMY_MEMORY_TICKS = 1500         -- brain ticks (30 s at 50/s); Andrew, 2026-12-04
M.LONG_BUILD_ENEMY_RADIUS = 8                  -- tiles (Euclidean); Andrew, 2026-12-04
M.LONG_BUILD_ENEMY_W = 60                      -- Andrew, 2026-12-04
M.LONG_BUILD_ENEMY_CAP = 100                   -- Andrew, 2026-12-04
M.LONG_BUILD_COVER_W = 50                      -- per friendly pill in range; Andrew, 2026-12-04
M.LONG_BUILD_COVER_MAX = 2                     -- pills; Andrew, 2026-12-04
M.LONG_BUILD_SEA_W = 60                        -- Andrew, 2026-12-04
M.LONG_BUILD_SEA_FREE = 0.25                   -- share of outer sea that costs nothing; Andrew, 2026-12-04
M.LONG_BUILD_SEA_MIN_COMPONENT = 400           -- tiles; Andrew, 2026-12-04
M.LONG_BUILD_SEA_RESCAN_TICKS = 500            -- brain ticks between deep-sea recounts; Andrew, 2026-12-04
M.LONG_BUILD_PENALTY_CAP = 120                 -- enm + sea; Andrew, 2026-12-04
-- PLACE_SUPPORT_TERMS (Andrew, 2026-12-05; 20261205_155332 shakedown chew
-- bot1 t=17597 picked (106,134): forest all round, deep sea a fifth of its
-- fire disc): two terrain terms for the strategic placement scan
-- (longbuild.lua), on every scan except turtle, never on a focused spike
-- tile (deep) or a spike pair second. Urgent builds and short scans get them
-- too (a spot's terrain does not depend on the hurry).
--   dead     -DEAD_COVER_W x share of deep sea in the Euclidean r <= 8 disc
--            (197 tiles; an off-map tile counts as deep sea, unknown not);
--   fpocket  -FOREST_POCKET_W x share of forest in the r <= 3 disc (29 tiles).
-- Each weight 0 = that term off. false = the old scan (KEEL, MAST).
M.PLACE_SUPPORT_TERMS = true                   -- Andrew, 2026-12-05
M.PLACE_DEAD_COVER_W = 60                      -- Andrew, 2026-12-05
M.PLACE_FOREST_POCKET_W = 40                   -- Andrew, 2026-12-05
-- PLACE_DEEP_SEA_PENALTY (Andrew, 2026-12-06): a pill next to deep sea
-- covers less ground and is easy to reach by boat. Strategic placement term
-- sea (sea_penalty.lua): d = straight-line distance (tile centres) from the
-- candidate square to the nearest deep-sea square (C.T_DEEPSEA; an off-map
-- square counts as deep sea, an unknown square does not: the same test as
-- the PLACE_SUPPORT_TERMS dead term), searched within
-- PLACE_DEEP_SEA_PENALTY_RADIUS only (dx*dx + dy*dy <= R*R).
--   sea = -MAX x (MIN / MAX)^((d - 1) / (R - 1))
-- (MAX 250, MIN 100, R 6: -250 x 0.4^((d - 1) / 5), "meant to be a pretty
-- hefty penalty"): d=1 -250, sqrt2 -232.1, 2 -208.2, 3 -173.4, 4 -144.4,
-- 5 -120.2, 6 -100; no deep sea within R = 0. Exempt (0): a square within
-- PLACE_DEEP_SEA_EXEMPT_RADIUS (straight line) of any base (any owner) or
-- any player start square (info.gameinfo.starts, BrainInfo num_starts /
-- start_x / start_y; world.starts). Same squares as the dead term (not
-- turtle, not a focused spike tile, not a spike pair second); it adds to
-- dead, which is unchanged. false = no sea term. PRESETS.mast and
-- PRESETS.keel = false.
M.PLACE_DEEP_SEA_PENALTY = true                -- Andrew, 2026-12-06
M.PLACE_DEEP_SEA_PENALTY_MAX = 250             -- penalty at d = 1; Andrew, 2026-12-06
M.PLACE_DEEP_SEA_PENALTY_MIN = 100             -- penalty at d = RADIUS; Andrew, 2026-12-06: a hefty penalty out to R
M.PLACE_DEEP_SEA_PENALTY_RADIUS = 6            -- tiles, deep-sea search; Andrew, 2026-12-06
M.PLACE_DEEP_SEA_EXEMPT_RADIUS = 5             -- tiles, base / start exemption; Andrew, 2026-12-06
-- PLACE_DEEP_SEA_REJECT (Andrew, 2026-12-06: "instead of -250 to -100 we
-- should just straight-up reject those ones"): with PLACE_DEEP_SEA_PENALTY
-- on, a square that would get a sea term (deep sea within RADIUS, not
-- exempt; not turtle, not a focused spike tile, not a spike pair second)
-- is not a placement candidate at all (eval scan and heatmap mirror), so
-- the sea term never adds anything. One PLACE_DEEP_SEA_REJECT log line per
-- scan. No candidate left = no scan pick, as for any other reject. false =
-- the old behaviour: the square stays a candidate and gets -250 .. -100.
-- KEEL / MAST: false.
M.PLACE_DEEP_SEA_REJECT = true                 -- Andrew, 2026-12-06
-- PLACE_ALARM_SUPPORT (Andrew, 2026-12-05; 20261205_155332 shakedown chew
-- bot1 t=17697/18047/18079): friendly pill #0 (119,126) had its defend alarm
-- ON (hostile #3 6 tiles off) while the bot carried 2 pills, and a cost-1
-- strategic placement at (106,134), 13+ tiles away in a forest pocket, beat
-- defend_pill every time; #0 died ~18184. With this knob, while a friendly
-- pill's alarm is ON this replan (eval_defend_pill_alarm's DEFEND_ALARM_ON,
-- held pills already rejected), the bot carries a pill and the placement is
-- not urgent (place_urgent / panic / offensive build / spike pair paths are
-- unchanged), the strategic scan is the 13x13 square around that pill (the
-- one nearest the tank when several alarm) and only tiles within
-- PLACE_ALARM_SUPPORT_RADIUS (Euclidean, tile centres) are candidates. All
-- other terms and rejections apply. A tile with the alarm's attacking tank
-- within PILL_FIRE_RANGE (Euclidean) gets + ATTACKER_BONUS. No such tile (or
-- the best is under the min-score floor, tested with the bonus included): no
-- placement row this replan, so defend_pill is not beaten by a placement.
-- Latch (peer review PR #664): the place goal carries the pill as _als_id;
-- while it is the current goal, that pill stays in the stash when its alarm
-- is off only for too_close (inside DEFEND_ALARM_MIN_DIST), so the disc does
-- not drop out at the 9-tile ring. false = the old scan (KEEL, MAST).
M.PLACE_ALARM_SUPPORT = true                   -- Andrew, 2026-12-05
M.PLACE_ALARM_SUPPORT_RADIUS = 6              -- tiles, Euclidean; Andrew, 2026-12-05
M.PLACE_ALARM_SUPPORT_ATTACKER_BONUS = 60     -- Andrew, 2026-12-05
-- ALARM_SUPPORT_PLACE (Andrew, 2026-12-10; debug session
-- 20261210_051927_4_helm100d_g066 bot1 t=42897): our pill #13 had a full
-- defend alarm and no support pill. bot1 sat at the 9-tile defend ring with
-- 2 pills and placed nothing; #13 was lost. Trigger: a friendly pill with a
-- defend alarm (low or full) and PSV2 support 0 (no other live pill of ours
-- within PSV2_SUPPORT_R). Module alarm_support.lua.
--   1. Placement-scan tiles within ALARM_SUPPORT_RADIUS (Euclidean) of that
--      pill get + TILE_BONUS_FULL (full alarm) or + TILE_BONUS_LOW (low).
--      The scan area does not change.
--   2. A place_pill_strategic row picked with that bonus pays no type switch
--      and no commitment while the trigger holds. SKIP_HYST_SCOPE "defend":
--      only when the current goal is defend_pill; "any": any current goal.
--   3. ALARM_SUPPORT_BG_PLACE: the tank keeps its goal and nav. The builder
--      alone places a carried pill on the support pick when the pick is
--      within ALARM_SUPPORT_BG_LEASH (leash distance) of the tank now. Builder
--      in the tank, not in a boat, trees aboard, keep-out and trip limit
--      (builder_keepout.refused), builder can reach, path danger check
--      (place_tile_check). Never across the map. Log: ALARM_SUPPORT_BG.
-- Logs: ALARM_SUPPORT_HYST, ALARM_SUPPORT_PICK. KEEL / MAST: false.
M.ALARM_SUPPORT_PLACE = true                   -- Andrew, 2026-12-10
M.ALARM_SUPPORT_TILE_BONUS_FULL = 120          -- Andrew, 2026-12-10: score, full alarm
M.ALARM_SUPPORT_TILE_BONUS_LOW = 60            -- Andrew, 2026-12-10: score, low alarm
M.ALARM_SUPPORT_RADIUS = 6                     -- Andrew, 2026-12-10: tiles, Euclidean, pill to tile
M.ALARM_SUPPORT_SKIP_HYST_SCOPE = "defend"     -- Andrew, 2026-12-10: "defend" / "any"
M.ALARM_SUPPORT_BG_PLACE = true                -- Andrew, 2026-12-10
M.ALARM_SUPPORT_BG_LEASH = 11                  -- Andrew, 2026-12-10: tiles, leash distance
-- PLACE_EVAL_AS_IF_BUILDER (Andrew, 2026-12-13, HELM; debug session
-- 20261213_213727_1_hvm9_g18_oil_HELM_L, bot1 brain t=9819-10123): bot1
-- carried 2 pills with the builder out on a harvest. Our pill #14 had a
-- defend alarm and no support, but no support pill was placed: the
-- placement scan and the background placement both need the builder in
-- the tank. #14 was lost near t=10105.
-- On: a "build pill" option is checked as if the builder were in the tank.
--   1. The place_pill_strategic row (goals.lua _eval_pps_body): the scan
--      runs while the builder is out (alive, not in a boat, not on a place
--      trip). The row competes in the pool as usual. If it wins while he
--      is out, the goal becomes rescue_lgm (the tank drives to meet him,
--      goal._as_if); when he is back the place row pays no type switch
--      and no commitment.
--   2. The background placement (builder.alarm_support_bg): when every
--      check passes but "builder_out", the tank goes to meet him
--      (rescue_lgm, goal._as_if = "bg"). This rescue is picked before the
--      pools, so it beats the haul flee: the haul flee guards pills the
--      builder cannot place, and this rescue ends that state soonest.
--      Critical armour and the rescue fire gate (RESCUE_LGM_SUPPRESS_BY_FIRE_AGE)
--      still stop it. Once he is aboard the background placement sends him.
-- The builder is never sent anywhere new while he is out (no recall).
-- Log: PLACE_AS_IF_BUILDER. PRESETS.mast and PRESETS.keel = false.
M.PLACE_EVAL_AS_IF_BUILDER = true              -- Andrew, 2026-12-13
-- ALARM_SUPPORT_ANY_TYPE (Andrew, 2026-12-13, HELM; same case): a placement
-- scan tile within ALARM_SUPPORT_RADIUS of a pill that alarm_support.alarmed
-- returns (ours, low or full alarm, 0 support) skips the surplus skip, the
-- PSV2 type gate (psv.cats) and the STRICT_NEED gate, as a dead-pill square
-- (PLACE_DEAD_PILL_SPOTS) does. Term 11 (portfolio deficit) is 0 there.
-- The back / front / aggro ratios do not decide these tiles.
-- Log: PLACE_CAND_TOP asx=1. PRESETS.mast and PRESETS.keel = false.
M.ALARM_SUPPORT_ANY_TYPE = true                -- Andrew, 2026-12-13
-- PLACE_STRATEGIC_V2 (Andrew, 2026-12-06; Chew Toy 3 Corners bot0 t=30826):
-- "place_pill_strategic v2" (place_strategic_v2.lua). Only how the scan
-- picks a square for a front / aggro placement. "Our pills" = friendly and
-- allied. Support of pill P = other live our pills within PSV2_SUPPORT_R.
-- Focus list, first with a valid square wins:
--   1 our front/aggro pills with 0 support (dead ones too);
--   2 enemy pills / bases on the front/aggro line with no live our pill
--     within PSV2_SUPPORT_R;
--   3 our front/aggro pills with 1 support;
--   4 the first front-line square on the ray tank -> enemy centre of mass.
-- Ties: alarm FULL > LOW > none, nearer the tank, lower id. Candidates:
-- PSV2_BAND_MIN..PSV2_BAND_MAX from the focus (focus 4: 0..BAND_MAX).
-- Score = score_cell + PSV2_SUPPORT_K x (front/aggro our pills, dead or
-- alive, with < 2 support, within BAND_MIN..BAND_MAX of the square); no
-- sc4 clustering penalty in a focus. Every reject still applies. Front and
-- aggro both low: both types are candidates in a focus. With the knob on,
-- place_r is a hard limit (no pill-line / line-extra squares). No valid
-- square in any focus: the normal scan. Logs PSV2.
-- false = the old scan. PRESETS.mast and PRESETS.keel = false.
M.PLACE_STRATEGIC_V2 = true                    -- Andrew, 2026-12-06
M.PSV2_SUPPORT_R = 4.5                         -- Andrew, 2026-12-06: tiles, Euclidean, pill to pill
M.PSV2_BAND_MIN = 2                            -- Andrew, 2026-12-06: tiles, focus to candidate
M.PSV2_BAND_MAX = 4.5                          -- Andrew, 2026-12-06: tiles, focus to candidate
M.PSV2_SUPPORT_K = 100                         -- Andrew, 2026-12-06: score per weak pill the square supports

-- PLACE_DEAD_PILL_SPOTS (Andrew, 2026-12-13; hvm7 g16 bot0 t=6604): the
-- strategic scan never looked at squares by a dead pill. bot0 carried 2
-- pills next to dead neutral pill #5 (139,128) beside our base; square
-- (137,129) would have scored ~710-750 but PSV2 only scanned round its
-- focus and dropped non front/aggro squares, so (124,139) at 599.6 won.
-- With this on, every placeable square within PLACE_DEAD_PILL_R (tiles,
-- Euclidean, tile centres) of a dead pill (health 0, not in a tank,
-- neutral or hostile) is a candidate in the strategic scan, even outside
-- the scan square or focus area, in ANY category: no PSV2 category
-- filter, no surplus skip, no STRATEGIC_PLACE_STRICT_NEED. Every other
-- reject still applies. Such a square gets +PLACE_DEAD_PILL_BONUS once. A
-- dead pill with an allied pill (on the map) within PLACE_DEAD_PILL_R is
-- skipped. Logs dpill= in PLACE_CAND_TOP and dpill=[...] in PSV2
-- (place_dead_pill.lua). false = the old scan. PRESETS.mast and
-- PRESETS.keel = false.
M.PLACE_DEAD_PILL_SPOTS = true                 -- Andrew, 2026-12-13
M.PLACE_DEAD_PILL_R = 4                        -- Andrew, 2026-12-13: tiles, Euclidean, dead pill to square
M.PLACE_DEAD_PILL_BONUS = 100                  -- Andrew, 2026-12-13: score, once per square

-- PLACE_ALLY_PENDING_AS_PILL (Andrew, 2026-12-05; 20261205_184430 shakedown
-- oil: bot0 sent its builder to (126,114) at t=3839, bot1 knew at t=3841,
-- yet at t=3897 bot1 picked (126,113) with the full "no pill here" credit).
-- "the other bots need to operate like there's already a pill there (for
-- place_pill_strategic; panic build can do as it wants)". true = in the
-- strategic placement scan, an ally's pending strategic pill (builder out on
-- the trip, lgmd "P"; or, from a lower player number, a broadcast
-- place_pill_strategic goal) is a live friendly pill: pill counts, spacing,
-- coverage, guardian and the portfolio counts (back/front/aggro, by the
-- tile's role) all see it. A dead builder ("D") or a tile that already has
-- the real pill does not count. Panic, forced and urgent builds do not use
-- it. See place_pending.lua. false = the old scan (KEEL, MAST).
M.PLACE_ALLY_PENDING_AS_PILL = true            -- Andrew, 2026-12-05

-- PLACE_YIELD_TO_CLOSER_ALLY (Andrew, 2026-12-05; same shakedown, t=3747:
-- bot1 at (137,109) carrying 2 was 27 path from (126,113); t=3800 bot0 at
-- (138,124) carrying 1 picked (126,114) at A* 318). "bad idea to send it so
-- far across the map when the closer ally is going to build it up there".
-- true = strategic placement term 19: a tile gets -PLACE_ALLY_CLOSER_PENALTY
-- when an ally that carries a pill (fresh slot, tank and builder not dead,
-- tank in view) is closer to it (Manhattan, tank to tile) than our tank; a
-- tie goes to the lower player number. One penalty per tile, not one per
-- ally. No hard yield: the penalty decides. And when our own place goal is
-- near an ally's broadcast place goal, the closer tank keeps its spot (the
-- ally pending claim is not counted). Not on spike pairs or urgent, panic,
-- forced builds. false = the old scan (KEEL, MAST).
M.PLACE_YIELD_TO_CLOSER_ALLY = true            -- Andrew, 2026-12-05
M.PLACE_ALLY_CLOSER_PENALTY = 200              -- PENDING Andrew's approval (proposed 2026-12-05)

-- Pill war reinforcement
M.STRATEGIC_PLACE_WAR_ZONE_BONUS          = 60   -- bonus for tiles near an active pill war
-- Portfolio model (see PILL_REPOSITION_PLAN.md / pill_portfolio.lua). Classify
-- friendly pills into back/front/aggro and bias placement toward the under-target
-- role (default shares 20 back / 45 front / 20 aggro / 15 utility, where utility
-- = blockers + carried reserve; a per-bot "portfolio=B/F/A[/U]" BRAIN_INIT_ARG
-- token replaces them, so read pill_portfolio.TARGET_* live, never these
-- numbers). Roles (pill_portfolio.classify): front = near the front line;
-- aggro = own tile in enemy influence OR surrounded by it; back = positive
-- influence and outside the front range.
M.AGGRO_NEG_NEIGHBORS                = 5      -- pill role = aggro if >= this many of its 8 adjacent tiles have negative influence (or own tile negative)
-- Per-unit deficit bias. Strong (>= BEYOND_FRONT_PENALTY) so an under-target
-- aggressive role can pull placement past sc3's beyond-front penalty.
M.STRATEGIC_PLACE_PORTFOLIO_WEIGHT   = 120
-- Protective coverage: bonus per friendly pill / base within fire range a spot
-- covers. Pills weighted higher (mutual support is the key protector signal).
M.STRATEGIC_PLACE_COVERAGE_PILL_WEIGHT = 25
M.STRATEGIC_PLACE_COVERAGE_BASE_WEIGHT = 15
-- Base guardian: every friendly base should have >=1 pill in shooting range.
-- Big bonus per currently-unguarded base a candidate spot would cover.
M.STRATEGIC_PLACE_GUARDIAN_BONUS = 150
-- Guardian surplus cap: the guardian bonus is withheld when the spot's
-- category already holds >= CAP x its portfolio target (back 4/1 with
-- CAP=3 -> no more guard-placed back pills; 2/1 still guards).
M.STRATEGIC_PLACE_GUARDIAN_SURPLUS_CAP = 3
-- Hardcore balance: non-panic strategic placement fills ONLY the single
-- most-needed category (see the hard gate in the placement scan);
-- classification drift with a moving front line otherwise bleeds the
-- portfolio out of balance. false reverts to any-under-target.
M.STRATEGIC_PLACE_STRICT_NEED = true
-- Minimum spot SCORE to deploy a carried pill (eval_place_pill_strategic). The
-- carry / util-surplus cost discounts make placement EAGER (win the goal); this
-- keeps the QUALITY bar on WHERE it goes so an eager bot doesn't dump a pill at a
-- mediocre spot. Reference scores: role-fill alone ??? 120 (PORTFOLIO_WEIGHT),
-- a base guardian ??? 150+, a well-positioned protector 250-400. 150 ??? a deficit-
-- role spot must ALSO have real positioning (proximity/coverage) or guard a base.
-- Bypassed when placement is urgent (naked base under fire / about to die).
M.STRATEGIC_PLACE_MIN_SCORE = 150
-- ...BUT relax the bar the more util/carried pills the team is hoarding over the
-- reserve: holding a pile of pills is itself bad, so accept a less-perfect spot
-- rather than carry forever. Effective floor = MIN_SCORE ??? util_surplus??DROP,
-- never below FLOOR_MIN (so an exposed/purposeless spot is still always held).
-- e.g. surplus 0???150, 1???125, 2???100, 3???75, 4+???70.
M.STRATEGIC_PLACE_MIN_SCORE_SURPLUS_DROP = 25
M.STRATEGIC_PLACE_MIN_SCORE_FLOOR        = 70
-- Out-of-ratio urgency: placement cost is discounted when a pill type is in
-- deficit. Per-deficit-unit fraction, capped.
M.STRATEGIC_PLACE_IMBALANCE_DISCOUNT     = 0.25
M.STRATEGIC_PLACE_IMBALANCE_MAX_DISCOUNT = 0.60
-- Util-surplus urgency: once we hold MORE carried/util pills than the utility
-- reserve, deploying gets cheaper per surplus pill (capped) so the team actively
-- empties tanks of the excess instead of hoarding it. Strengthened (was
-- 0.25 / 0.60) now that trail-drop is gone ??? place_pill_strategic is the ONLY
-- path that sheds the hoard, so it must win the goal competition hard when pills
-- pile up: surplus 1 ??? 40% off, 2 ??? 80% off, 3+ ??? 85% off (capped).
M.STRATEGIC_PLACE_UTIL_SURPLUS_DISCOUNT     = 0.40
M.STRATEGIC_PLACE_UTIL_SURPLUS_MAX_DISCOUNT = 0.85
-- Per-TANK multi-carry push (vs the team-wide surplus above): each pill THIS
-- tank holds beyond the first cuts placement cost further ??? one tank hogging
-- 3 utility pills is worse than 3 tanks holding 1 each (one death loses the
-- whole reserve, and carried pills can't block takes). Carrying >= 2 also
-- BYPASSES the util-reserve hold: the reserve only justifies keeping ONE in
-- the tank; the extras get placed even while team util is at/below reserve.
M.STRATEGIC_PLACE_MULTI_CARRY_DISCOUNT     = 0.25  -- per carried pill beyond the first
M.STRATEGIC_PLACE_MULTI_CARRY_MAX_DISCOUNT = 0.50  -- cap (3+ extras)
-- Build-urgency range widening: as the urge to place grows (time carried
-- and/or multiple pills in the tank), the placement scan reaches further for
-- a good spot of the needed type instead of waiting for one to appear inside
-- the default radius. urgency = max(carry_time/CARRY_DISCOUNT_MAX cap,
-- (carried-1)/2 cap 1); extra radius = floor(urgency ?? this). Applied on top
-- of the default/aggro radius, still capped by the capacity clamp (place_r).
M.STRATEGIC_PLACE_URGENCY_RANGE_BONUS = 6
-- Flat cost multiplier for place_pill_strategic. <1 = preferred. Combined
-- with the carry discount this makes "I'm holding a pill" a near-overriding
-- priority compared to attack/capture goals. Trimmed 0.1 ??? 0.085 to make
-- deploying a carried pill win a bit more readily across the board.
M.STRATEGIC_PLACE_COST_MULT          = 0.085
-- How close a hostile TANK has to be for goal_selection to pin a normal
-- place_pill_strategic under the cheapest attack_tank row ("fighting a tank
-- beats casually dropping a pill"). Manhattan tiles, measured from OUR tank to
-- the nearest VISIBLE hostile tank (perception.nearest_hostile_tank). Default
-- 7 = TANK_COMBAT_ENGAGE_RANGE, i.e. gun range: the pin means "fight first
-- when the fight is imminent", and a tank that cannot shoot us this second is
-- not an imminent fight. Incident 20260903_105448 bot2 t=34774: a cost-1.0
-- placement (four pills aboard, carry discount maxed) was pinned to 2163
-- because an attack_tank row priced 2162 for an enemy 15 tiles away across
-- water this tank could not cross -- so nothing was ever placed and the bot
-- died carrying all four. Distance, not "is the fight winnable": attack_tank's
-- own viability check called that 2162 row viable, so any cost/odds threshold
-- would have to be tuned against attack_tank's pricing and would drift with
-- it. The EMERGENCY build (goal._place_forced) is exempt from the pin at any
-- range, as before.
M.PLACE_PIN_ENEMY_RANGE              = 7
-- Defensive pill build: when an enemy tank is visible, place at ??45?? from
-- the threat direction, 2-5 tiles out, with clear LGM path.
M.DEFENSIVE_BUILD_MIN_DIST     = 1    -- tiles from tank (inner bound, tried FIRST ??? nearest spiral out)
M.DEFENSIVE_BUILD_MAX_DIST     = 5    -- tiles from tank (outer bound)
-- Offensive build: nearest enemy tank must be within this (euclidean) to
-- trigger. 8 is exactly a pillbox's reach -- PILLBOX_RANGE 2048 WU over 256 WU
-- per tile -- so a pill dropped now can actually engage the tank that caused
-- it. The deleted antitank drop used 12, which only made sense beside its
-- midpoint spot (that put the pill 6 tiles nearer the enemy); with a ??45??
-- close-in spot, a trigger at 12 places a pill that cannot reach until the
-- enemy closes 4 more tiles. Also deliberately distinct from the odds rings' 15.
M.OFF_BUILD_THREAT_RANGE       = 8
M.DEFENSIVE_BUILD_ANGLE_OFFSET = 32   -- ??45?? in WinBolo 256-unit circle
-- BUILDER_FIREFIGHT_SPOT (Andrew 2026-12-11, hvm1211 g06 bot2 t14992: "that
-- bot just sat there taking tank damage and didn't build safely"). The
-- emergency drop beside our tank (goal._place_forced: offensive / panic
-- build) picks one spot toward the enemy tank; the send check refused it 97
-- ticks in a row (shell_will_hit) while the tank lost 20 armour. true = when
-- that send is refused and an enemy tank is in view, builder.firefight_spot
-- tries every square DEFENSIVE_BUILD_MIN_DIST..MAX_DIST round the tank,
-- ordered by bearing: behind (enemy -> our tank, carried on) +-
-- BUILDER_FIREFIGHT_SPOT_ANGLE_DEG first, then outwards, the side toward the
-- enemy last; the first square the guard-spot tests and the send checks
-- pass gets the pill. false = no retry (the tank waits for the one spot).
-- Log: BUILDER_FIREFIGHT_SPOT. KEEL / MAST: false.
M.BUILDER_FIREFIGHT_SPOT = true
-- Andrew 2026-12-11: "at ~30 degrees off from directly behind the line from
-- enemy tank to our tank is usually pretty safe".
M.BUILDER_FIREFIGHT_SPOT_ANGLE_DEG = 30
-- BUILDER_FIREFIGHT_SPOT_MAX_PER_TICK (Andrew 2026-12-11): the firefight
-- search looks at most this many squares a tick (a refused tick cost 5 to
-- 13 ms when it looked at all ~95). A cursor carries on next tick; it goes
-- back to the start when our tank or the enemy tank changes square, after
-- a full sweep, and after a square is sent.
M.BUILDER_FIREFIGHT_SPOT_MAX_PER_TICK = 12
-- BUILDER_FIREFIGHT_SPOT_TOP_EVERY_TICK (Andrew 2026-12-11): of those 12,
-- the first 4 squares of the order (both 30-degree lines, nearest) are
-- looked at every tick; the other 8 walk the rest in a shuffled order, a
-- fresh shuffle each sweep. A fixed walk aliased with a pill's fire period
-- (96 squares / 12 = an 8-tick sweep = one pill shot gap) and never saw the
-- one square that cleared between shots.
M.BUILDER_FIREFIGHT_SPOT_TOP_EVERY_TICK = 4
-- BUILDER_FIREFIGHT_SPOT_BAND_DEG (Andrew 2026-12-11): the firefight order
-- sorts squares into bands of this many degrees by |angle - 30| (band 0 =
-- 15..45 off behind), nearest square first inside a band. 0 = the old pure
-- angle order.
M.BUILDER_FIREFIGHT_SPOT_BAND_DEG = 15
-- Support-pill veto: a healthy friendly/allied pill within this radius IS the
-- guard an offensive build would drop ??? skip building another beside it. A pill
-- at or below MIN_HP is nearly dead and doesn't count (build the replacement
-- while it still soaks a few shots).
--
-- The offensive build requires the pill to be within this radius of BOTH us and
-- the enemy: one that covers us but cannot shoot the tank we are fighting is
-- not support for THIS fight. The in-combat guard drop deliberately keeps the
-- tank-only test ??? see nearby_support_pill.
M.SUPPORT_PILL_RADIUS           = 8    -- tiles: pill fire range ??? it engages anything shooting us
M.SUPPORT_PILL_MIN_HP           = 4    -- cover pill hp <= this => doesn't count as cover
-- DEATH_BUILD_ARMOUR / DEATH_BUILD_HIT_WINDOW / PANIC_BUILD_ARMOUR are gone.
-- All three were armour thresholds deciding when to dump a carried pill, and
-- armour alone says nothing about whether anything is actually threatening us
-- -- which is how a bot at armour 10, with the nearest enemy 15 tiles away and
-- not even visible, dumped four pills in 200 ticks. The panic build now reads
-- the two scores in danger.lua instead:
--
--   threshold = min(35, 50 - vulnerability * 0.8)
--   panic     = carrying and builder aboard and not in a boat
--               and vulnerability <= 50 and imdanger <= threshold
--
-- so the more we stand to lose, the less arriving danger it takes to justify
-- banking it. With a DEAD/out builder the pill can't be placed at all, so the
-- haul-protection flee (CRITICAL_FLEE_ENABLED) still covers that case.
-- Emergency offensive_build dispatches the LGM to run to the spot from wherever the
-- tank is (no within-1-tile gate). Cap how far we'll send the LGM: spots are
-- picked at <= DEFENSIVE_BUILD_MAX_DIST, +1 slack for tank drift between
-- candidate selection and dispatch. Beyond this the LGM walk is too slow/risky.
M.PLACE_EMERGENCY_MAX_DIST     = 6    -- tiles: max tank->spot for emergency LGM dispatch
-- capture_pill cost: path^1.5 * DIST_SCALE + threat * DANGER_WEIGHT.
--   Close+safe   ??? very low cost (always high priority)
--   Close+hot    ??? danger term pushes cost up, deprioritises vs safer goals
--   Far (any)    ??? path^1.5 grows fast, nearly ignored beyond ~200 path cost
M.CAPTURE_PILL_BASE_COST     = 20     -- flat floor so capture_pill never beats a trivially cheap goal
M.CAPTURE_PILL_DIST_SCALE    = 0.05   -- coefficient on path_cost^1.5
M.CAPTURE_PILL_DANGER_SCALE  = 0.10   -- coefficient on danger (linear, wsim handles lethality)
-- "Free pill" value bonus: a dead pill that's close and safe is an easy grab ???
-- worth a flat VALUE subtracted from its cost (floored at MIN_COST), so a
-- pristine grab lands near MIN_COST and outranks routine goals INCLUDING a
-- near-zero-cost on-base refuel top-off. (The old ??0.5 multiplier could never
-- get under refuel's floor: 20260703_210207 t=5747, top-off cost 4.5 beat
-- capture 31.6??0.5=15.8 while two free corpses sat uncontested ??? the enemy
-- took them. Free pills are transient; base stock isn't.) NOT binary: the
-- bonus scales from VALUE (best, at zero danger / point-blank) to 0 (none) by
-- a "badness" = max(distance-over, danger). Both ramp to full price quickly
-- once past their thresholds.
--   distance: full bonus within our shooting reach ?? RANGE_MULT; beyond that,
--     badness climbs to 1.0 over DIST_FALLOFF tiles.
--   danger: threat.at at the pill tile (folds in pillbox crossfire AND enemy-tank
--     radius, already reduced by LOS/blockers/distance). One covering pill
--     (~PILL_DANGER_BASE) still keeps a strong bonus; DANGER_FALLOFF ??? two
--     calm pills, where the bonus has faded to ~none.
-- Cost-scale contract: routine goals live at ??? ~20; the band below 20 is
-- reserved for survival-critical work (flee-level refuel bypasses
-- REFUEL_MIN_COST; urgent defends go negative). A pristine free-pill grab
-- floors at MIN_COST = 20 ??? the cheapest ROUTINE goal, under routine
-- refuel's 25 floor but never into the reserved band.
M.CAPTURE_FREE_PILL_VALUE      = 30    -- flat cost bonus for a pristine grab (danger 0, in range)
M.CAPTURE_FREE_PILL_MIN_COST   = 20    -- floor after the bonus ??? cheapest routine goal, above the reserved <20 band
M.CAPTURE_FREE_PILL_RANGE_MULT = 1.5   -- ?? TANK_COMBAT_ENGAGE_RANGE = free-grab distance
M.CAPTURE_FREE_PILL_DIST_FALLOFF   = 5  -- tiles past grab range ??? bonus gone
M.CAPTURE_FREE_PILL_DANGER_FALLOFF = 16 -- danger (??? 2 calm pills) ??? bonus gone

-- Race-mode capture: bias capture pathfinding toward direct routes and relax
-- steering speed caps so we don't lose races to opponents driving straight.
-- Wsim lethality rejection still vetoes actually-suicidal paths.
M.CAPTURE_THREAT_WEIGHT      = 0.3    -- danger_scale override on capture A* fallback (default ~1.0)
M.CAPTURE_RACE_MODE_CAPTURE  = true   -- tag every capture_* goal with race_mode
M.CAPTURE_RACE_MODE_IMMINENT = true   -- also tag race_mode whenever imminent-capture fires

-- ?????? capture_pill DIRECT-ROUTE probe ??????
-- The pill we are going to pick up is DEAD: it radiates no danger of its own,
-- so the danger-weighted Dijkstra slate routes us the long way round OTHER
-- pills' fire fields that we may well be able to drive straight through. For
-- the ONE pill we are actually going for, ask the direct question instead:
-- A* with danger switched OFF, then the wsim "do I die driving that?".
--   survive ??? keep the direct route and its cost
--   die     ??? re-ask A* with danger ON and use that route and cost
-- COST CONTROL: an A* is ~7-10 ms against a ~12 ms per-bot think budget, so
-- the probe only ever runs for the FOCUS pill (the one we hold a capture_pill
-- goal / kill_pickup claim on, else the current pool-4 leader), never per
-- candidate, and never more than one A* in a single think ??? the "die ??? re-ask
-- with danger" half runs on the NEXT tick. Every other capture_pill candidate
-- keeps the cheap Dijkstra lookup for the ranking pass.
M.CAPTURE_ROUTE_DIRECT       = true  -- master switch for the probe
M.CAPTURE_ROUTE_ASTAR_BUDGET = 4000  -- A* node budget; matches compute_pool4_cost's land-only probe
M.CAPTURE_ROUTE_TTL          = 100   -- ticks (~2 s) a verdict stays good before we re-probe
M.CAPTURE_ROUTE_MOVE_TILES   = 6     -- re-probe once the tank is this far (U.rdist) from where we probed
M.CAPTURE_ROUTE_MIN_TIER     = 6     -- skip the probe below this capacity tier ??? the CPU is already hot
-- Only probe once we are reasonably CLOSE (tank???pill Manhattan tiles, the same
-- measure the pool-4 intercept and free-pill terms use). A far body is not worth
-- an A* and a wsim: most of that route is ground we have not seen, the verdict
-- goes stale long before the tank arrives (the tank crosses MOVE_TILES and we
-- re-probe anyway), and trace_last_search only hands back 64 waypoints ??? so on a
-- long path the wsim answers "do I die?" about the first fraction of it and calls
-- that the whole route. Beyond this the cheap Dijkstra slate cost stands, exactly
-- as it did before the probe existed.
M.CAPTURE_ROUTE_MAX_TILES    = 10    -- tank???pill U.rdist tiles; farther pills are never probed
-- LONG ROUTES (Andrew, Dec 10, Dispatch #1515; g066 capture #11). true = a
-- focus pill past CAPTURE_ROUTE_MAX_TILES is probed too: the same direct A*
-- and wsim, the danger A* when the direct run is refused. A long route keeps
-- the direct cost only when the sim and the traced path both reach the pill;
-- a sim out of ticks (WSIM_MAX_TICKS) or a path that stops short is not
-- proven safe, so the danger A* prices it. No new cap: the A* budget is
-- CAPTURE_ROUTE_ASTAR_BUDGET and the sim is WSIM_MAX_TICKS. Logs
-- CAPTURE_ROUTE_LONG and CAPTURE_PRICE. KEEL / MAST: false (the slate cost
-- stands past the range, "NOT PROBED").
M.CAPTURE_ROUTE_LONG_PRICE   = true

-- Imminent-capture priority. A capturable (health==0) pill/base a few steps
-- away is essentially a free pickup. Collapse its cost to a small positive
-- floor so refuel / attack_tank / place_strategic can't outscore it and
-- leave the body on the ground. Gated on armour so a one-hit-from-dead tank
-- still flees instead of chasing the pickup.
M.IMMINENT_CAPTURE_PATH_COST  = 30   -- path cost below which capture is "imminent"
M.IMMINENT_CAPTURE_FLOOR      = 5    -- cost floor applied to imminent captures
M.IMMINENT_CAPTURE_MIN_ARMOUR = 8    -- suppress override if armour below this (let flee win)
-- Distance limit on the imminent floor for DEAD PILLS (Andrew, 2026-12-01).
-- Road tiles are cheap, so a dead pill 20 or more tiles away can have a path
-- cost under IMMINENT_CAPTURE_PATH_COST and get the floor of 5. Then a bot
-- drops its own pill take for a far body, or a far bot wins the ally capture
-- race against a near one. With this knob, the floor applies only when the
-- pill is at most this many tiles from the tank. The tile distance is
-- U.rdist, the same measure as CAPTURE_ROUTE_MAX_TILES, so the
-- "NOT-PROBED(21 tiles > 10)" text and this limit count tiles the same way.
-- Bases do not use this limit (capture_base keeps the old rule).
-- 0, nil or false = no distance limit (the old rule). PRESETS.mast uses 0.
M.IMMINENT_CAPTURE_MAX_TILES  = 5

-- Fresh-kill pickup. The moment WE (or our blitz) drop a pill to 0 armour,
-- commit HARD to grabbing the body ??? overriding refuel / flee / survival
-- ENTIRELY (no armour gate, unlike imminent-capture above). A wasted kill
-- hands the pill straight back to the enemy, so this is worth dying for: if
-- the grabber dies mid-pickup an ally finishes it. When multiple blitz
-- killers claim the same pill, the one with the LOWEST Dijkstra path cost to
-- the pill grabs (tie ??? lower player number) and the rest stand down and
-- resume normal goals. Goes through goal_selection's Override 3b. Shot-clear
-- hold reuses POST_KILL_WAIT_TICKS.
M.KILL_PICKUP_ENABLED = true
M.KILL_PICKUP_TTL     = 250    -- rolling TTL: ticks the claim survives since the
                               -- last kill/refresh (~5 s). The grabber refreshes
                               -- it every replan while driving in, so it only
                               -- lapses if the grabber stops making the claim.
M.KILL_PICKUP_HANDOFF = true   -- defer the pickup to the blitz member with the
                               -- LOWEST capture_pill score (tie ??? lower player #)
-- Grab TIMEOUT: absolute cap measured from the FIRST claim of a pill. The
-- grabber refreshes the rolling TTL every tick while pursuing, so this is the
-- real "give up" deadline ??? a grabber that hasn't completed the pickup by now
-- drops the claim and the pill reopens to anyone. The unreachable WAY OUT
-- (Override 3b drops on an INF capture cost) usually fires first for walled-in
-- bodies; this backstops the reachable-but-slow case. ~10 s. A body you just
-- killed is normally a few tiles away, so a real grab finishes well inside it.
M.KILL_PICKUP_MAX_TICKS = 500
-- Lethal exit, 2026-11-03. The claim overrides refuel / flee / survival, and
-- before this it ended only on the TTL, the cap, the pill gone / taken /
-- ours again, or an INF route. A recorded game (player 2, brain ticks
-- 6564-6750) drove into a live pill one square past the body until it died.
-- true => Override 3b drops the claim when capture_pill's own direct-route
-- probe (capture_route_probe) holds a fresh verdict that the wsim of the
-- drive to the body KILLS us (the "refused: LETHAL" log line), and normal
-- goal selection decides. Freshness uses the probe's own rules (CAPTURE_ROUTE_
-- TTL, tank moved CAPTURE_ROUTE_MOVE_TILES, threat rebuild). No new value.
-- Log line: KILL_PICKUP_EXIT lethal. KEEL false.
M.KILL_PICKUP_LETHAL_EXIT = true
-- Lethal replan, 2026-11-03. The lethal exit above acts only when a replan
-- runs Override 3b, and nothing started one: in the recorded game the probe
-- said LETHAL at brain tick 6725 (armour 10), the next timer replan came too
-- late, and the tank died at 6750 still on the claim.
-- true => when capture_route_probe's verdict for the claimed body is LETHAL
-- (same pill id as state.kill_pickup, goal is the kill grab, verdict still
-- current), raise the force-replan flag (reason "KILL PICKUP LETHAL") once per
-- verdict, so the replan runs on the same think. No new value.
-- Log line: KILL_PICKUP_LETHAL_REPLAN. KEEL false.
M.KILL_PICKUP_LETHAL_REPLAN = true
-- Pair pickup (2026-09-25). When the blitz that killed the pill had at least
-- this many tanks, the TWO best claimers keep their claims (rank 1 and rank 2
-- under the handoff rule: lower kc, tie -> lower player number); rank 3+ stand
-- down as before. A smaller blitz keeps only the best claimer. Blitz size is
-- recorded on the claim when it is made (state.kill_pickup.squad_n, attack.lua
-- mark_kill_pickup): the largest count of committed tanks on that pill (self +
-- allies on attack_pill for it, past negotiation, not dead) that this bot saw
-- during the take; 1 when the take was not a blitz. Each claimer uses ITS OWN
-- recorded size (they normally agree; a bot that missed a joiner can disagree).
-- While on (> 0), our own cost is rounded like the kc broadcast (%.0f) before
-- the compare, so both claimers compare the same numbers.
-- 0 = OFF (single grabber, unrounded compare, exactly the KEEL behaviour).
M.KILL_PICKUP_PAIR_MIN_SQUAD = 3   -- default 3; KEEL 0 (off)
-- Chain pickup claim (2026-12-01, bug fix). A double take kills two pills,
-- but the fresh-kill claim (kg) named only the pill the take was aimed at,
-- so an ally saw the other dead pill as free and drove a long way to it
-- while the killer, near both, picked up both (recorded game, from t=4204).
-- true => the claim also covers the other pills of the chain we sent on
-- "/info pch" (pt2_claim.lua), while each one is dead and not picked up:
-- kg is sent as a list ("kg=3,5"), every ally rejects each listed pill
-- (kill_claimed), and when the first pill is picked up the claim moves on
-- to the next dead chain pill, with the same TTL and cap as before.
-- false = the claim names one pill only. MAST false.
M.KILL_PICKUP_CLAIM_CHAIN = true
-- Strategic-center bias: the placement scan is tank-centric, but spots near the
-- chosen strategic center (war zone / base-vs-threat / contested pill) score
-- higher. Bonus = max(0, CAP - dist_to_center) * WEIGHT. Optional (0 if no center).
M.STRATEGIC_PLACE_CENTER_BIAS_CAP    = 16   -- tiles; beyond this the center bias is 0
M.STRATEGIC_PLACE_CENTER_BIAS_WEIGHT = 4    -- score per tile closer to the strategic center

-- ── Defensive turtle placement (2026-09-29, Andrew; Virus survivors) ──
-- PILL_PLACE_TURTLE is the one master switch. Off (default) = the strategic
-- placement scan is exactly today's. On, the scan (goals.lua
-- eval_place_pill_strategic, and its heatmap mirror) builds ONE defended
-- cluster instead of spreading pills out:
--   * home: the friendly pill with the most friendly pills within
--     PILL_FIRE_RANGE (ties: nearer the tank, then lower tile id); with no
--     friendly pill yet, the nearest friendly base. The home is the
--     strategic-center bias (existing CENTER_BIAS_CAP / _WEIGHT) AND the
--     centre of the scan square, so a far tank still finds spots at home.
--     No home at all = the normal centre chain and tank-centric scan.
--   * the pill-spacing term uses PILL_PLACE_TURTLE_SPACING, not
--     STRATEGIC_PLACE_PILL_SPACING, so pills may stand close together;
--   * the pill-type balance does not steer it: no surplus skip, no
--     STRICT_NEED gate, and the portfolio term (port) is 0;
--   * four weights come from Easy's "back / defensive" placement bundle
--     (MODE_LEVELS.default.easy), below, through one shared table;
--   * the under-defended bonus (bdef) is PILL_PLACE_TURTLE_UNDERDEFENDED_BONUS
--     (0), not Easy's 80: it pays for FEW friendly pills near the candidate
--     tile, which pushes a new pill out of the cluster.
-- Any difficulty can turn it on: `preset=turtle` or
-- `cfg=PILL_PLACE_TURTLE=true`, or the `survivor` init word (M.SIDE_SETTINGS).
-- A runtime cfg=PILL_PLACE_TURTLE=false or `horde` turns it off again
-- (Virus sends `horde` when a survivor turns); the tunables are read only
-- while the switch is on. The turtle base behaviour below is not part of
-- this switch: it runs only in Turtle2 mode (mode=turtle2).
M.PILL_PLACE_TURTLE = false
-- Easy's back/defensive placement weights. MODE_LEVELS.default.easy reads
-- the same table, so Easy and turtle share one set of numbers.
local EASY_DEFENSIVE_PLACE = {
  base_weight          = 4.0,   -- STRATEGIC_PLACE_BASE_WEIGHT (default 2.0)
  threat_weight        = 3.0,   -- STRATEGIC_PLACE_THREAT_WEIGHT (default 1.5)
  beyond_front_penalty = 250,   -- STRATEGIC_PLACE_BEYOND_FRONT_PENALTY (default 100)
  spike_bonus          = 0,     -- STRATEGIC_PLACE_SPIKE_BONUS (default 80)
}
M.PILL_PLACE_TURTLE_BASE_WEIGHT          = EASY_DEFENSIVE_PLACE.base_weight
M.PILL_PLACE_TURTLE_THREAT_WEIGHT        = EASY_DEFENSIVE_PLACE.threat_weight
M.PILL_PLACE_TURTLE_BEYOND_FRONT_PENALTY = EASY_DEFENSIVE_PLACE.beyond_front_penalty
M.PILL_PLACE_TURTLE_SPIKE_BONUS          = EASY_DEFENSIVE_PLACE.spike_bonus
-- Under-defended bonus per missing defender (target 2) while turtling
-- (default STRATEGIC_PLACE_UNDERDEFENDED_BONUS = 50, Easy 80). It counts
-- friendly pills within DEFENSE_RADIUS of the CANDIDATE tile, so any value
-- above 0 scores a tile higher the fewer pills stand near it: the opposite
-- of a cluster. 0 = that term is silent while turtling.
M.PILL_PLACE_TURTLE_UNDERDEFENDED_BONUS  = 0
-- Target minimum tile gap between friendly pills while turtling (default
-- STRATEGIC_PLACE_PILL_SPACING = 5). 2 = only a tile right next to a pill
-- pays the clustering penalty (PENALTY_W x (BASE^1 - 1) = 25); from 2 tiles
-- out the existing spacing bonus (+15 up to SPACING_BONUS_MAX) applies.
M.PILL_PLACE_TURTLE_SPACING = 2

-- ── Turtle bases: stay near the nest (2026-10-02, Andrew) ──
-- Read only in Turtle2 mode (mode=turtle2; goals.lua M.turtle_nest_on).
-- Turtle2 bots care less about bases overall, unless the base is near their
-- own ground. This whole block (and TURTLE_NO_INFLUENCE_TAIL below) is gated
-- by the bot's mode, not by a knob. Every other mode, Turtle included, plays
-- as before this block: nothing below is read, and the own-ground distance
-- grid is never built.
--   * Base-run end (strategy.lua): the opening phase ends, and the phase
--     becomes middle, once taken bases (owned by anyone, i.e. not neutral)
--     >= ceil(TURTLE_BASE_RUN_END_FRAC x total bases). The 500-tick
--     OPENING_MIN_TICKS minimum and the PHASE_HYSTERESIS_TICKS wait still
--     apply. This ends the WHOLE opening. 0 = off (the normal opening test).
--   * Far-base cost (goals.lua M.turtle_far): d = Chebyshev tiles from the
--     base tile to the nearest tile with influence > 0 (our ground; 0 when
--     the base tile is on it). capture_base and attack_base rows for that
--     base cost x min(2^(d / TURTLE_BASE_DOUBLE_TILES), TURTLE_BASE_MULT_CAP),
--     applied before the snap floors (IMMINENT capture, steal, close-out
--     still win). The IMMINENT test reads the multiplied cost, so a far dead
--     base is not IMMINENT for a Turtle2 bot. No positive tile anywhere = x1.
--     DOUBLE_TILES 0 = off.
--   * d is cached per base and recomputed every TURTLE_BASE_D_REFRESH_TICKS
--     (one C distance transform of the influence grid, then one lookup per
--     base). d stops at the distance where the multiplier reaches the cap
--     (at most 64 tiles), and a base past that reads d = that cap.
--   * We own a base or placed pill but enemy influence cancels all of it (no
--     tile reads > 0): d = Chebyshev to the nearest friendly base/pill
--     centre instead, shown as d=..(centre).
--   * An older exe without the C helper falls back to a Lua ring search,
--     spread over thinks at about TURTLE_BASE_D_READS_PER_TICK tile reads.
M.TURTLE_BASE_RUN_END_FRAC    = 0.25
M.TURTLE_BASE_DOUBLE_TILES    = 8
M.TURTLE_BASE_MULT_CAP        = 16
M.TURTLE_BASE_D_REFRESH_TICKS = 50   -- cache life of d, not a behaviour knob
M.TURTLE_BASE_D_READS_PER_TICK = 1000 -- fallback search budget, not a behaviour knob
-- Turtle bots build no influence tail (the EXPAND_* block above): their
-- ground is only the stamped discs around their own bases and pills, so
-- "near our ground" for the far-base cost means near the nest itself. Read
-- only in Turtle2 mode (mode=turtle2; goals.lua M.influence_tail_on). A
-- tail built before the bot was in Turtle2 mode is cleared.
-- false = the tail as before.
M.TURTLE_NO_INFLUENCE_TAIL    = true

-- Tank combat
M.TANK_COMBAT_ENABLED           = true
M.TANK_COMBAT_MIN_SHELLS        = 10    -- don't engage with fewer shells
-- ATTACK_TANK_CLOSE_ANY_SHELLS (Andrew, 2026-12-07): an enemy tank within
-- ATTACK_TANK_CLOSE_RADIUS (Euclidean tiles, tank centre to tank centre) of
-- our tank is not rejected for low shells (the TANK_COMBAT_MIN_SHELLS gate and
-- the shells-on-arrival skip) unless we hold 0 shells. The low-shells cost
-- penalty still applies. KEEL / MAST: false.
M.ATTACK_TANK_CLOSE_ANY_SHELLS = true
M.ATTACK_TANK_CLOSE_RADIUS     = 4.5
-- ATTACK_TANK_ALARM_ANY_SHELLS (Andrew, 2026-12-14, HELM; hvm9 g18 bot1 t=9897,
-- pill #14 lost with 9 shells in the tank): an enemy tank that causes a
-- friendly pill's defend alarm (low or full) this replan is never rejected
-- for shell count while we hold at least 1 shell. Waived: the
-- TANK_COMBAT_MIN_SHELLS gate, the shells-on-arrival skip, the heat-pill
-- shells check (attack_tank and defend heat) and the TANK_COMBAT_FLEE_SHELLS
-- exit. Everything else is judged as normal. The trigger enemy comes from
-- the alarm pass (state._alarm_enemy). Debug line: ALARM_ANY_SHELLS.
-- MAST: false.
M.ATTACK_TANK_ALARM_ANY_SHELLS = true
-- ATTACK_TANK_PILL_LETHAL (2026-12-12, bug fix, HELM): an attack_tank
-- candidate is judged against the enemy pills that reach our square.
-- Engine facts only, no new numbers (goals.lua M.attack_tank_pill_lethal):
--   ttl   = armour / sum over those pills of hit_taken (5) / its reload at
--           its anger now (pt2_start.pill_interval: 100 50 25 12 6 engine
--           ticks), in engine ticks
--   fight = tank_kill_shells (8: the enemy's armour is not visible, so
--           full) x our reload (13) + (distance - TANK_COMBAT_ENGAGE_RANGE)
--           squares x 256 / TERRAIN_SPEED of our square
--   ttl < fight: the candidate is rejected (REJECT{pill_lethal ttl= fight=},
--           log ATK_PILL_LETHAL) and a live attack_tank goal on that tank is
--           dropped at once (init.lua goal check, ATK_PILL_LETHAL_DROP).
--   else: the existing threat.at(square) term x full armour / armour.
-- A human's `attack <tank>` order is not judged. Why: debug session
-- 20261212_113145_1_g13_oil_helmloss_part9of21 bot 1 (Sonny), brain ticks
-- 41,447-41,548: armour 30 inside MAST pill #2's range, the LOS fast-engage
-- price (45, 33 at armour 10) beat take_cover every re-plan; the pill term
-- was a flat threat.at; dead to the pill (shell_pill). Arena
-- tests/scenario/attacklethal_a_off / _on. PRESETS.mast and PRESETS.keel
-- = false.
M.ATTACK_TANK_PILL_LETHAL = true
-- ATTACK_TANK_PILL_LETHAL_SEEN_RATE (2026-12-12, HELM; only with the knob
-- above): the pill rate above uses the anger proxy, which moves only when
-- we SEE the pill's armour drop. In the case the pill was angry (hits
-- every ~22 engine ticks) but the proxy said calm (here_pill_at 7), so the
-- test alone would not have fired. With this on, rate = max(the pill sum,
-- how fast our own armour is falling now): the last hits that follow each
-- other within one calm pill reload (pill_attack_ticks). No new number.
-- It counts every source (a tank's shells too). PRESETS.mast / keel =
-- false.
M.ATTACK_TANK_PILL_LETHAL_SEEN_RATE = true
M.TANK_COMBAT_MIN_ARMOUR        = 10    -- don't engage with less armour
M.TANK_COMBAT_MAX_RANGE         = 15    -- only consider tanks within this many tiles
M.TANK_COMBAT_AIM_BONUS         = 40    -- cost reduction if already aimed near target
M.TANK_COMBAT_AIM_THRESHOLD     = 20    -- bolo angle units (~28??) for aim bonus
M.TANK_COMBAT_ENGAGE_RANGE      = 7     -- tiles: start shooting at this distance (~max shell range)
-- Pill-take guard: while the bot is on an attack_pill goal, attack_tank
-- candidates past shoot range get an exponentially-growing euclidean-distance
-- penalty so a far tank can't preempt the pill take (only a CLOSE, threatening
-- one can). penalty = min(BASE^(edist-RANGE) * K, CAP).
M.ATTACK_FAR_PREEMPT_RANGE = 7      -- tiles: euclidean shoot range; no penalty within this
M.ATTACK_FAR_PREEMPT_BASE  = 1.7    -- exponential base per tile beyond range (~+70%/tile)
M.ATTACK_FAR_PREEMPT_K     = 8      -- multiplier on the exponential term
M.ATTACK_FAR_PREEMPT_CAP   = 1e6    -- penalty ceiling (effectively un-preemptable when far)
M.TANK_COMBAT_STANDOFF_RANGE    = 7     -- tiles: nav target when closing (at max shell range)
-- TANK_COMBAT_CLOSE_NO_PARK (2026-12-13, hvm4 standstill scan): in the
-- attack_tank "close" substate the standoff square is one of the squares
-- TANK_COMBAT_STANDOFF_RANGE out from the enemy, rounded to a square. The
-- rounding can pick the square the tank already stands on while the tank is
-- still a little past TANK_COMBAT_ENGAGE_RANGE (7.3 squares in g21). The
-- tank then has arrived, brakes, and never reaches "engage", so it never
-- shoots; two bots did this to each other for 45 s. With this on, a close
-- whose standoff square is the tank's own square drives at the enemy until
-- it is in engage range. KEEL and MAST: off (the tank parked).
M.TANK_COMBAT_CLOSE_NO_PARK     = true
M.TANK_COMBAT_OPTIMAL_DIST      = 5     -- tiles: ideal engagement distance
M.TANK_COMBAT_TOO_CLOSE         = 2     -- tiles: back off if closer than this
M.TANK_COMBAT_FLEE_ARMOUR       = 0     -- disengage if armour drops to this (0 = never flee on armour alone)
M.TANK_COMBAT_FLEE_SHELLS       = 0     -- disengage if shells drop to this (0 = never flee on shells alone)
-- Pillbox-crossfire disengage: break off a tank chase if our own tile is
-- covered by this much enemy PILL danger (don't trade armour into a tank
-- that's camping under its own pillboxes). Applies in EVERY phase ??? this is
-- the disengage that actually matters. ~one angry pill or a couple of calm
-- ones overlapping. Tune up to be more willing to fight near pills.
M.TANK_COMBAT_DEFENDED_DANGER   = 30
M.TANK_COMBAT_NEAR_PILL_PENALTY = 80    -- cost penalty if enemy is near a hostile pill (crossfire)
M.TANK_COMBAT_NEAR_PILL_RANGE   = 5     -- tiles: how close to hostile pill counts
M.TANK_COMBAT_BASE_COST         = 30    -- base cost so pills/captures usually win over tank hunting
M.TANK_COMBAT_SHELL_SPEED       = 32    -- WU per sim step (for lead-target calc)
M.TANK_COMBAT_SHELL_STEPS_PER_TILE = 8  -- steps for shell to cross 1 tile (256/32)
M.TANK_COMBAT_JINK_PERIOD       = 10    -- ticks between jink direction changes
M.TANK_COMBAT_JINK_ANGLE        = 32    -- bolo angle offset for lateral jink (~45??)
M.TANK_COMBAT_OPPORTUNISTIC_RANGE = 4   -- tiles: fire at enemy if already aimed near them
M.TANK_COMBAT_OPPORTUNISTIC_AIM = 8     -- bolo angle units (~11??) aim tolerance for opportunistic shot
-- DRIVEBY_REQUIRE_REACH: the two drive-by shots at an enemy tank
-- (steering.lua "Opportunistic shooting while navigating", init.lua
-- opportunistic tank shot) walk the shell at the present sight
-- (info.gunrange) and fire only when it reaches the tank (a hostile tank hit
-- on the way counts). lgm_kill_lag_near, 2026-11-22: at sight 2-4 these
-- shells burst at 288-544 wu, short of a tank 500-640 wu away; 18 of 18
-- drive-by first shells landed short. Andrew's yes (Nov 22, item 13 idea 1).
-- false = the longest sight and no reach test, as before. KEEL / MAST: false.
M.DRIVEBY_REQUIRE_REACH = true
-- DRIVEBY_YIELD_LGM_KILL: while the kill-LGM fire check (init.lua) has a
-- hostile builder in range (kill_lgm.man_in_fire_range: the check's own
-- gates, within KILL_LGM_SHOOT_RANGE), both drive-by tank shots hold fire,
-- so the shell and the reload stay for the man. lgm_kill_lag_near,
-- 2026-11-22: on the even jobs the nose swept across the enemy tank on its
-- way to the man and a drive-by shell went first. Andrew's yes (Nov 22,
-- item 13 idea 2). false = the drive-by shots fire as before. KEEL / MAST:
-- false.
M.DRIVEBY_YIELD_LGM_KILL = true
-- ── attack_tank aim and fire knobs (2026-10-01, Joust) ─────────────────────
-- Every default below is the OLD behaviour; Joust turns them on for its bots
-- with PRESETS.joust (data/maps/Joust.scenario.lua, game.bot_init). Each
-- has its old value in PRESETS.keel.
-- COMBAT_CLIFF_AIM_KEEP: in attack_tank ENGAGE, when the global cliff brake
-- fires (heading ray meets deep sea), keep the brake and drop accelerate but
-- take the AIM turn and the shot from tank_combat_steer instead of the evade
-- turn. Off: the brake returns its evade turn and the aim and shot are lost
-- that tick (tests/scenario/acquire_shore).
M.COMBAT_CLIFF_AIM_KEEP          = false
-- TANK_COMBAT_TURN_FIRST_BRADS: in engage, no KEY_FASTER while the aim error
-- is more than this many brads. 0 = off (always hold the dodge speed).
M.TANK_COMBAT_TURN_FIRST_BRADS   = 0
-- LEAD_CAP_USE_MEASURED: the lead model's per-terrain speed cap is the larger
-- of C.MAP_SPEED[terrain] and the target's measured speed. Off: a boat on
-- deep sea (MAP_SPEED 3) is led at 3 wu/tick while it sails at 16
-- (tests/scenario/lead_aim_boat).
M.LEAD_CAP_USE_MEASURED          = false
-- TANK_COMBAT_FIRE_MAX_FLIGHT: in engage, do not fire when the shell's flight
-- to the lead point is longer than the shell lives (live shell_life and the
-- current gunsight). Off: fire whatever the range.
M.TANK_COMBAT_FIRE_MAX_FLIGHT    = false
-- TANK_COMBAT_FIRE_CHECK_HEADING: in engage, the shot-path check also walks
-- the line the GUN points along, not only the line to the aim point, and holds
-- fire while that line runs into a pill, base or wall. The bot fires with the
-- gun up to TANK_COMBAT_AIM_GATE_BRADS off the aim line, and beside our own
-- pill that is enough to put the shell into it (tests/scenario/heat_pill_F).
-- Off: the aim line only.
M.TANK_COMBAT_FIRE_CHECK_HEADING = true   -- keel false
-- TANK_COMBAT_AIM_GATE_BRADS: in engage, fire when the gun is within this
-- many brads of the lead point. 3 = the old gate.
M.TANK_COMBAT_AIM_GATE_BRADS     = 3
-- WALL_SHOOT_LIFE_MAX: walls whose live building_life (info.rules) is above
-- this are never shot by the combat wall-clear, the nav wall-clear, the
-- drive-by wall shot or the stuck fallback; the stuck fallback reverses out
-- instead. 0 = no limit (old behaviour: every wall is shot).
M.WALL_SHOOT_LIFE_MAX            = 0
-- BOAT_SHELL_DODGE: a tank on a boat turns and changes speed to get out of
-- the way of a hostile shell its keys would leave it in the path of
-- (steering.lua boat_shell_dodge). Off: the keys are never changed for a
-- shell. BOAT_SHELL_DODGE_GAP: wu; a shell that comes closer than this
-- (larger of |dx| and |dy|) counts as a hit. tank.c tests 128-144.
M.BOAT_SHELL_DODGE               = false
M.BOAT_SHELL_DODGE_GAP           = 192
-- BOAT_SHELL_DODGE_DEFER: brain ticks. Keep the planned keys (the aim) while
-- the best dodge would still clear the gap if it started this much later.
-- 0 = dodge the first tick a shell threatens.
M.BOAT_SHELL_DODGE_DEFER         = 0
-- BOAT_SHELL_DODGE_CHANCE: 0..1. The chance that the boat dodges a threat.
-- The bot rolls once when a threat starts (the first brain tick a shell
-- would hit the boat with its planned keys) and keeps that answer until no
-- shell threatens the boat. So it does not switch between dodging and not
-- dodging each tick. The roll is a hash of the tick, the player number and
-- state.replan_offset (no math.random), so a seed always plays the same.
-- 1 = always dodge (old behaviour; no roll is made).
M.BOAT_SHELL_DODGE_CHANCE        = 1.0
-- EDGE_COST_REFRESH_THINKS: rebuild the pathfinder's Dijkstra edge-cost table
-- every this many thinks (steering.lua M.steer). Added when the table was
-- built once in Brain.open and kept until the map pointer changed, so terrain
-- that differed from the open-time map stayed priced as the old tile: in
-- Joust the slate route named an arena wall as plain water and the boat drove
-- into it for good. The C pathfinder now updates the table for each changed
-- square at every Dijkstra start, so this full rebuild is no longer needed
-- for that; it is kept for now. 0 = never.
M.EDGE_COST_REFRESH_THINKS       = 0
-- ── attack_tank: heat a FRIENDLY pill mid-fight (2026-09-06) ──────────────
-- While fighting enemy tank E, a friendly pill CLOSER to E than we are is a
-- second gun already in position -- but only if it is angry. The engine's
-- pill "anger" IS its reload period `speed`: PILLBOX_ATTACK_NORMAL 100 =
-- calm, PILLBOX_MAX_FIRERATE 6 = angriest (src/bolo/internal/pillbox.h:46-48).
-- It is NOT additive -- every damaging shell HALVES it (speed /= 2, clamped
-- up to 6; src/bolo/pillbox.c:504-511), so the ladder from calm is
--     100 -> 50 -> 25 -> 12 -> 6   = exactly HEAT_MAX_HITS (4) hits (attack.lua).
-- The server damages a pill on ANY shell that lands on its tile, with no
-- ownership test (src/bolo/shells.c:658-661), so OUR shell angers our OWN
-- pill and costs it 1 armour -- hence HEAT_MIN_HP. The pill cools by +1 speed
-- per PILLBOX_COOLDOWN_TIME (32) ticks (src/bolo/pillbox.c:347-355), i.e.
-- 6 -> 100 in 94 x 32 = 3008 ticks (which is what PILL_ANGER_DECAY models);
-- across a 4-shot volley (3 x TANK_RELOAD_TIME 13 = 39 engine ticks,
-- src/bolo/internal/tank.h:161) it recovers 1-2 points that the next hit
-- halves straight off again, so cool-down never adds a shot to the count.
-- The brain cannot read `speed`; it uses world.lua's anger PROXY, which adds
-- PILL_ANGER_BUMP per observed armour drop -- one bump == one halving -- so
--     shots_needed = HEAT_MAX_HITS - round(anger / PILL_ANGER_BUMP), then capped
-- by the pill's health via attack.lua heat_allowed_shots (see MIN_HP below).
M.ATTACK_TANK_HEAT_PILL         = true  -- master: heat a friendly pill during attack_tank
-- Heat-only attack_tank (2026-09-29, Andrew; Virus survivors get it from
-- the `survivor` init word, M.SIDE_SETTINGS): the bot never closes on or
-- shoots an enemy tank itself. An attack_tank row stands only while a friendly pill can be heated at that
-- tank (goals.lua eval_attack_tank, gate "heat_only"), and the fight loop
-- holds still instead of close/engage (steering.lua tank_combat_steer).
-- Not touched: a human's `attack <tank>` order, a "kill me" delivery, and the
-- opportunistic shot on other goals (init.lua). Needs ATTACK_TANK_HEAT_PILL;
-- with that off, attack_tank only ever runs on an order.
M.ATTACK_TANK_PILL_HEAT_ONLY    = false
-- Peace list (2026-10-01, Andrew; Pillbox Tag hunters). The init token
-- "peace=1/3/4" names seats this bot does not pick a fight with: they are
-- never an attack_tank or kill_lgm target and get no opportunistic shot
-- (goals.lua eval_attack_tank gate "peace", refresh_kill_lgm, init.lua
-- opportunistic fire). "peace=" with nothing after it empties the list. A
-- listed seat whose shell hits this bot is a normal enemy for
-- PEACE_HOSTILE_TICKS; then, for PEACE_COOLDOWN_TICKS, the seat is left
-- alone again even if it hits this bot again. A hit after that starts a new
-- hostile spell. Brain ticks (50 a second). An empty list (the default)
-- changes nothing. A human's `attack <tank>` order on a listed seat still
-- fights it.
M.PEACE_ENABLED                 = true
M.PEACE_HOSTILE_TICKS           = 1500  -- 30 s
M.PEACE_COOLDOWN_TICKS          = 250   -- 5 s
M.ATTACK_TANK_HEAT_MIN_HP       = 5     -- health floor of the volley cap: a pill at or below this
                                        -- affords no heat shells at all. The cap scales linearly to
                                        -- PILLS_MAX_HEALTH (15 -> all 4 halvings): hp 15/13/10/7/6
                                        -- buy 4/3/2/1/0 shells. See attack.lua heat_allowed_shots.
                                        -- (The ladder length 4 is NOT a knob -- it is the engine's,
                                        -- HEAT_MAX_HITS in attack.lua.)
M.ATTACK_TANK_HEAT_MAX_FRAC     = 0.75  -- skip a pill already at >= this fraction of max anger
-- Which health cap limits the volley. Two values, so the proportional rule can
-- be benched on its own against the rule it replaced:
--   "proportional" (default) allow = round(4 x (hp - MIN_HP) / (15 - MIN_HP)),
--                            so hp 15/13/10/7/6 buy 4/3/2/1/0 shells; a volley
--                            cut short by it exits `hp_cap`.
--   "floor"                  no proportional cap: the volley runs to
--                            shots_needed, limited only by "a shot must not
--                            take the pill below MIN_HP" (allow = hp - MIN_HP,
--                            so hp 6 buys 1); it exits `hp_floor`, and entry
--                            refuses only a pill ALREADY under MIN_HP.
-- No PRESETS.keel entry: the master ATTACK_TANK_HEAT_PILL is false there, so
-- keel never reads this.
M.ATTACK_TANK_HEAT_CAP_MODE     = "proportional"
M.ATTACK_TANK_HEAT_MAX_MISSES   = 2     -- spare shells allowed for misses before abandoning the volley
M.ATTACK_TANK_HEAT_RETRY_TICKS  = 150   -- don't re-enter on the same pill within this many ticks
M.ATTACK_TANK_HEAT_MAX_TICKS    = 150   -- hard ceiling on one volley (aim + fire). Rotating onto the
                                        -- pill is the slow part: a measured volley spent 39 of its 42
                                        -- brain ticks taking aim_corr from +10 to +1, and a drifting
                                        -- tank can hover just outside the +-1 fire gate forever. Bounds
                                        -- "standing next to our own pill instead of fighting".
-- Stuck-fire: when aimed at enemy but shot_path_clear keeps rejecting
-- (wall in the way), fire anyway after this many ticks. Shells will
-- chip the wall until LOS opens up, so two tanks dug in on opposite
-- sides of a wall don't sit there forever. Reset whenever a normal
-- clear shot fires or we leave engage. ~30 ticks ??? 1s.
M.TANK_COMBAT_STUCK_FIRE_TICKS  = 30
-- STUCK-FIRE HOLD (2026-10-15, bot bug fix).  A tick that fails the aim,
-- shells, steady or range gate while the tank still sits on the same square
-- keeps the stuck-fire count instead of zeroing it.  That is any aim miss,
-- small or large, and also a tick with no shells.  A target behind a wall at 1-3
-- squares jitters, its lead swings the aim off the gate most ticks, and the
-- zeroed count never reached 30: the hunter sat beside it and never fired.
-- A kept count can be at 30 when the gun next comes onto the aim (after a
-- long turn, or after a reload on the same square); the shot still needs
-- the aim and shells gates, so it fires only once the gun is on the target.
-- false = the old way (any gate miss zeroes the count).
M.TANK_COMBAT_STUCK_FIRE_HOLD  = true  -- keel false (2026-10-15: engage beside a walled tank)

-- Heading-stability fire gate (see steering.lua tank_combat_steer): only trust
-- the lead once the target's heading has held steady, so we don't fire during a
-- knockback bump (a landed hit shoves the target sideways, decaying over a few
-- ticks) or a reversal. Pure speed changes from terrain don't trip this.
M.TANK_COMBAT_STEADY_MIN_SPEED  = 4     -- WU/tick below which heading is ignored (treat as point shot)
M.TANK_COMBAT_STEADY_TURN_RAD   = 0.20  -- max heading change/tick (~11??) to still count as "steady"
M.TANK_COMBAT_STEADY_TICKS      = 3     -- consecutive steady ticks required before firing

-- Kill-LGM shoot gates.  LGMs are small (1 tile, hitbox even smaller),
-- move slowly (~3 wu/tick), and die in one hit ??? so we fire from
-- farther than tank-combat opportunistic but require tighter aim.
M.KILL_LGM_SHOOT_RANGE = 8   -- tiles: open fire when within this distance
M.KILL_LGM_NAV_INSET   = 3   -- tiles: nav target sits this far INSIDE the engage boundary
                             -- so tank crosses into engage range with forward momentum
                             -- (engage trigger still fires at SHOOT_RANGE; only the
                             -- "where to drive to" target gets pulled in)

-- 2026-10-15: lead and fire gate.  The shell flight time (flight_ticks)
-- and the man's velocity are both in brain ticks now, so the textbook
-- lead needs no scale: 0.77 under-led by exactly 23% (flight 43 brain
-- ticks, man walks 16 wu per brain tick) and the shell landed behind
-- him.  The fire gate is the engine's full kill radius, 128 wu; 64 held
-- fire on shots that would kill.  pilltag_man_kill: 5/8 seeds -> 8/8.
-- Both read at use time (kill_lgm.predict_aim, init.lua fire gate).
M.KILL_LGM_LEAD_SCALE = 1.00  -- keel 0.77 (both tiers: linear v*T and dest_lock sim steps)
M.KILL_LGM_FIRE_WU    = 128   -- keel 64 (burst must land this close to the predicted man)
-- 2026-11-21: kill-LGM aim with keys in flight (lgm_aim.lua). Session
-- 20261121_195017_5__2v2_combined, bot 2 on a remote Bot Host: keys took
-- effect 3 brain ticks late, the crosshair search asked again for sight
-- steps already on the way (sight 14 -> 2 -> 12 -> 2 -> 10 -> 2), and the
-- fire check scored the snapshot's sight, not the sight the shell left with
-- (missed by about 500 wu). All on; KEEL / MAST: all off (the old aim).
M.LGM_AIM_KEYS_IN_FLIGHT  = true  -- search plans from info + the keys sent, not yet seen
M.LGM_AIM_DELAY_EST       = true  -- the delay D is measured online per bot
M.LGM_AIM_DELAY_DEFAULT   = 1     -- D before any measure: 1 = a bot inside the server
M.LGM_AIM_DELAY_MAX       = 14    -- = LAG_COMP_MAX_TICKS (server rewind cap, 280 ms)
M.LGM_AIM_DELAY_WINDOW    = 32    -- thinks of history for the D measure
M.LGM_AIM_LAUNCH_POSE     = true  -- fire check scores the pose the shell leaves from;
                                  -- the fire think's sight / turn keys stay as scored
M.LGM_AIM_TURN_RULE       = true  -- search turns at the terrain turn rate + engine ramp,
                                  -- not KILL_LGM_TURN_DELTA
M.LGM_AIM_SEARCH_MOVE     = true  -- search moves speed/4 wu a think (engine), not speed wu
M.LGM_AIM_SIGHT_TAP       = true  -- search may tap the sight one step (odd sight lengths)
-- LGM_AIM_DELAY_CONFIRM: the kill-LGM fire check holds fire until the delay
-- measure has confirmed D: D has LGM_AIM_DELAY_WINDOW / 2 (16) samples in
-- the window. Confirmed stays set until D changes; after a change, fire
-- holds again until the new D is confirmed (lgm_aim.delay_confirmed).
-- lgm_kill_lag_near (2026-11-22): job 1 of every 3-tick game fired at
-- t=158 on D=4 (true delay 3) and the shell left at sight 6, not 4.
-- Andrew's yes (Nov 22, item 13 idea 3). false = fire on any D. KEEL /
-- MAST: false.
M.LGM_AIM_DELAY_CONFIRM   = true
-- LGM_AIM_DELAY_BEST_RATE: in the delay measure (lgm_aim choose) a d may win,
-- and D may be confirmed, only when no other d with samples has a lower
-- error rate, a d still short of the window / 2 samples included. That d
-- blocks the switch and wins only once it has its own samples.
-- lgm_kill_lag_near (2026-11-22): at t=122 D=4 won on 2/16 errors while
-- D=3 had 0/15; the shell at t=158 left on D=4. Andrew's yes (Nov 22, item
-- 19). false = the lowest rate among the d with window / 2 samples. KEEL /
-- MAST: false.
M.LGM_AIM_DELAY_BEST_RATE = true
-- Teleport check of the man's velocity (kill_lgm.update_velocity): a man
-- seen at the same place for n thinks (a repeated snapshot) may then move
-- up to n x 16 wu; the velocity is kept. false = any jump > 16 wu resets it.
M.LGM_TELEPORT_REPEAT_VIEW = true
-- Lead point (kill_lgm.lead_point): the shell flight time is refitted to the
-- distance of the lead point until it repeats. false = the old two passes,
-- which only lengthen it (they led a crossing man too far).
M.LGM_AIM_LEAD_CONVERGE   = true
-- 2026-11-21 (play test 20261121_231141): kill-LGM fixes. All on; KEEL /
-- MAST: all off (the old aim).
-- Where and when a tank shell ends, for the kill-LGM and capture-LGM-hunt
-- aim, from info.rules (kill_lgm.shell_travel / flight_ticks): classic
-- 128 * sight + 32 wu. false = 128 * sight wu (13 of 13 hunt shells burst
-- 31-39 wu past the brain's burst).
M.LGM_SHELL_MODEL_RULES   = true
-- Fire line check (init.lua kill-LGM fire block): walk the shell's tiles to
-- the AIM tile and test the man's own tile too; keep a cached answer only
-- while the man's tile and the aim tile stay the same. false = stop at the
-- man's tile, before its pill test, and keep the answer 10 ticks.
M.LGM_FIRE_LOS_STRICT     = true
-- A man who stops after a walk is at work: lead him where he stands for
-- the rest of lgm_build_ticks, then on his walk back the way he came
-- (kill_lgm.stop_return_plan). false = the linear lead of his last walk.
M.LGM_LEAD_STOP_RETURN    = true
-- 2026-12-07 (Andrew; session 20261207_180326_4_oil50b_g05 bot 1,
-- t=69264-69290): two kill-LGM misses.
-- LGM_AIM_LEAD_AT_LAUNCH_SL: the fire check leads the man for the flight of
-- the sight the shell really leaves with (lgm_aim.launch_impact), not the
-- sight the lead was made for (kill_lgm.lead_for_T, same tier). Shot 1: lead
-- for sight 8, shell left at sight 9 (5 ticks longer), missed by 178 wu.
-- false = score the old lead point. KEEL / MAST: false.
M.LGM_AIM_LEAD_AT_LAUNCH_SL = true
-- LGM_AIM_TERRAIN_SPEED: the linear lead keeps the measured heading of a
-- moving man but walks him at the engine speed of his tile (MAN_SPEED, 16
-- wu a tick on grass and road; kill_lgm.terrain_speed_v). Shot 2: the
-- measured v_y read 12.8 / 14.4 / 16.0, lead error 72 wu. A man below
-- LGM_DEST_MIN_SPEED, or on a tile of speed 0, keeps the measured velocity.
-- false = the measured velocity. KEEL / MAST: false.
M.LGM_AIM_TERRAIN_SPEED   = true
-- LGM_AIM_TERRAIN_SPEED_MIN_FRAC (2026-12-07, review): the tile speed
-- replaces the measured speed only when the measured speed is at least
-- this fraction of it; slower (he is slowing, turning or blocked) keeps
-- the measured velocity. Andrew approved 2026-12-08.
M.LGM_AIM_TERRAIN_SPEED_MIN_FRAC = 0.75   -- Andrew approved 2026-12-08
-- LGM_FIRE_RETURN_HOLD (2026-12-07, Andrew): a man walking home
-- (find_dest_pill why = "returning") heads for his tank, which moves, so his
-- path bends and the straight lead is weak. When the burst-to-lead gap is
-- above LGM_FIRE_RETURN_HOLD_WU and smaller than last tick's gap for the
-- same man, hold the shot (the aim is still closing), at most
-- LGM_FIRE_RETURN_HOLD_MAX_TICKS ticks in a row; then fire if still inside
-- the fire check. A gap at or below the hold WU fires at once; a man not
-- returning is never held (kill_lgm.return_hold). false = fire at once.
-- KEEL / MAST: false.
M.LGM_FIRE_RETURN_HOLD          = true
M.LGM_FIRE_RETURN_HOLD_WU       = 100  -- wu: a gap at or below this fires at once
M.LGM_FIRE_RETURN_HOLD_MAX_TICKS = 3   -- brain ticks: most holds in a row per man
-- LGM_OWNER_BY_IDNUM (2026-12-07, Andrew): the engine gives an enemy LGM
-- object the idnum of its owner's player number, the same idnum his tank
-- object carries (players.c playersGetBrainLgmsInRect /
-- playersGetBrainTanksInRect: both pass the player index). perception ties
-- the man to the enemy tank with that id (near_tank_idnum = ob.idnum), so
-- "his tank" is right even when another tank stood nearer at first
-- sighting. false = the nearest enemy tank within 4 tiles on first
-- sighting. KEEL / MAST: false.
M.LGM_OWNER_BY_IDNUM      = true
-- LGM_AIM_RETURN_PURSUIT (2026-12-07, Andrew): a man walking home
-- (find_dest_pill why = "returning") with his tank visible this tick is led
-- by a tick-by-tick sim (kill_lgm.return_pursuit_sim): his tank moves by its
-- measured velocity, he walks toward it at the man speed of his tile, and he
-- enters it inside lgm_return_tolerance (128 wu, lgm.c lgmReturn). New
-- predict_aim tier "return_pursuit" in place of the linear tier; also in
-- kill_lgm.lead_for_T. When he enters the tank before the burst, the fire
-- check holds (status "enters_tank"). false = the linear tier.
-- KEEL / MAST: false.
M.LGM_AIM_RETURN_PURSUIT  = true
-- LGM_PURSUIT_ENTER_MOVING_TICKS (2026-12-07, Andrew): with
-- LGM_AIM_RETURN_PURSUIT, the "enters_tank" hold applies only when his tank
-- has been moving (measured speed >= 1 wu per brain tick,
-- kill_lgm.OWNER_MOVING_WU) for at least this many brain ticks in a row. A
-- tank that just set off from rest measures ~0 velocity, so the sim walked
-- him into a tank that was driving away (arena try2: hold on every tick, a
-- 108-tick walk home, no shot). Below the streak the predicted entry is
-- ignored and the shot is checked as normal at the pursuit aim point.
-- Read only with LGM_AIM_RETURN_PURSUIT (false in KEEL / MAST).
M.LGM_PURSUIT_ENTER_MOVING_TICKS = 10
-- LGM_AIM_PURSUIT_TURN_BLEND (2026-12-08): with LGM_AIM_RETURN_PURSUIT, when
-- his tank is turning (heading change above LGM_AIM_PURSUIT_TURN_BRADS
-- brads per brain tick over the last 8 brain ticks it was seen,
-- kill_lgm.note_owner_pos; heading = the tank object's frame x 16), the
-- aim point = LGM_AIM_PURSUIT_TURN_WEIGHT x the pursuit point + (1 - weight)
-- x the straight-line point (the dest_lock / linear tier the pursuit
-- replaces). The pursuit sim moves his tank on its measured velocity, which
-- a turn makes wrong (arena lgm_return_snipe scene B: the tank turns east
-- 25 ticks after the shot). Also in kill_lgm.lead_for_T.
-- false = the pursuit point alone. KEEL / MAST: false.
M.LGM_AIM_PURSUIT_TURN_BLEND  = false
-- Proposed 2026-12-08, awaiting Andrew (both numbers below). Read only with
-- LGM_AIM_PURSUIT_TURN_BLEND.
M.LGM_AIM_PURSUIT_TURN_BRADS  = 2    -- Andrew Dec 8 2026: 2 (was 1, below the 2-brad smallest measurable rate); brads per brain tick: "turning" above this
M.LGM_AIM_PURSUIT_TURN_WEIGHT = 0.5  -- weight of the pursuit point while turning
-- 2026-11-22: the same shell model (kill_lgm.shell_travel / sight_for, from
-- info.rules: classic 128 * sight + 32 wu) for every other site that needs
-- where a tank shell ends: the kill_mine and sea-pill detonate sight and
-- burst test, the pill and tank fire ranges (steering.lua, attack.lua),
-- danger.lua's own-shell start (rules.shell_start_add, not 5), and the
-- debug crosshairs. false = 128 * sight wu, start 5, as before. KEEL / MAST:
-- false.
M.SHELL_MODEL_RULES_ALL   = true
-- TEST ONLY: hold our own keys back this many thinks before the engine gets
-- them (a remote seat's delay on a local server). 0 = off. Never in a game.
M.TEST_KEY_DELAY_THINKS   = 0
-- TEST_SHOT_SOURCE_SAY (test only, 2026-11-22): the brain tells the arena in
-- chat which code pressed fire (lgm_aim.note_shot_source). Only the
-- lgm_kill_lag arenas turn it on (cfg token). Off = no message.
M.TEST_SHOT_SOURCE_SAY    = false
-- TEST_FORCE_GOAL (test only, 2026-12-10): pins this bot to one goal for a
-- scenario. "attack_pill:<mx>:<my>" = attack that pill (capture it when it
-- dies) and let nothing else replace the goal: not refuel, flee, stuck or
-- an attack abort (force_goal.lua). Set per bot with the init token
-- cfg=TEST_FORCE_GOAL=attack_pill:122:131 (':' not ',' --
-- the token parser splits on ',').  "" = off, in every preset.
M.TEST_FORCE_GOAL         = ""
-- TEST_GOAL_SAY (test only, 2026-12-10): the brain tells the arena in chat
-- each goal change ("goalsay <tick>:<kind>:<target> ...",
-- force_goal.say_goal). It reports only and changes no goal. The value
-- is the chat's player mask (bit N = player N; the arena names an ally, so
-- the enemy hears nothing); our own bit is dropped. Only the g066_defend_13
-- arena turns it on (cfg token). 0 = off, no message.
M.TEST_GOAL_SAY           = 0
-- ── LGM destination aim (2026-09-25) ──────────────────────────────────────
-- An enemy builder walks a straight line from where his tank stood to the
-- CENTRE of the tile he was sent to (lgm.c lgmNewPrimaryRequest sets destX/Y
-- to tile*256+128; lgmMoveAway re-aims at it every tick). A common job is a
-- repair of his own team's DEAD pill. When his recent positions lie on one
-- clean line and that line, projected forward, passes a dead hostile pill,
-- kill_lgm.predict_aim takes the PILL CENTRE as his destination instead of
-- the map-edge point the 3-window dest_lock uses: the lead sim stops at the
-- pill (he stands there for LGM_BUILD_TIME, 20 game ticks), and any predicted
-- impact inside the pill tile snaps to the tile centre. A dead pill does not
-- stop a shell (pillsIsPillHit needs armour > 0), so the shell must END its
-- life in that tile. With C.BLAST_DEAD_PILL_OPEN the dead pill's tile is open
-- ground for the builder death test (lgm.c lgmBlastCatches): the blast kills
-- a man within 128 wu of it, and the hold-fire timing tests that distance.
-- Without it (KEEL) the tile counts as SOLID, so the blast kills only a man
-- on that same tile. The centre is the point with the most margin. When the man is
-- not walking a clean line (just out of the tank, stopped, turning, sliding
-- along a wall, turned back, heading to his own tank) nothing is locked and
-- the old predictor runs unchanged.
-- HARD ONLY: M.MODE_LEVELS turns all five switches (AIM, LIVE_PILLS,
-- HOLD_FIRE, INTERCEPT, PASS_THROUGH) off in every medium and easy bundle, so Easy/Medium keep the old
-- aim and fire gate. No difficulty token = C.DIFFICULTY "hard" = on.
M.LGM_DEST_AIM            = true  -- master switch (keel false = old aim exactly)
M.LGM_DEST_WINDOW_TICKS   = 20    -- brain ticks of position history the heading fit uses
M.LGM_DEST_MIN_SAMPLES    = 6     -- fewer samples than this in the window = no heading (fallback)
M.LGM_DEST_COLLINEAR_WU   = 24    -- max distance (wu) of any sample from the oldest->newest chord (man pos is 16-wu quantized)
M.LGM_DEST_BACKSTEP_WU    = 16    -- a sample may fall this far BEHIND the previous one along the chord (turned back = fallback)
M.LGM_DEST_MIN_SPEED      = 3     -- wu/tick over the window AND over the last 4 ticks; slower = stopped / stuck (fallback)
M.LGM_DEST_MIN_SPEED_FRAC = 0.8   -- measured speed / terrain speed below this = sliding along a wall (fallback); 0 = off
M.LGM_DEST_RAY_TILES      = 16    -- how far ahead of the man the ray looks for a dead pill
M.LGM_DEST_PERP_WU        = 96    -- a pill centre within this distance (wu) of the ray counts as on it ...
M.LGM_DEST_PERP_DEG       = 3     -- ... widened to along*tan(this) further out (heading noise grows with range)
-- 2026-09-25 (Andrew's review): he also walks to a LIVE hostile pill below
-- full armour to repair it (lgm.c refuses a walk to a full pill). A live pill
-- STOPS the shell: it goes off at the tile centre on the first tick it is in
-- the tile (shellsCalcCollision -> pillsIsPillHit). A live pill's tile is
-- solid for the builder death test, so only a man on the tile dies. Note: our
-- shell damages that pill, and a live pill in range shoots back; the pill-
-- danger logic is unchanged.
M.LGM_DEST_LIVE_PILLS     = true  -- live hostile pill with 0 < health < PILLS_MAX_HEALTH is a candidate too
-- Hold fire while a destination pill is locked until the predicted blast goes
-- off while he stands on the pill tile (entered it, not yet LGM_BUILD_TIME 20
-- ticks past his arrival). The gun keeps aiming at the pill centre so it is
-- ready. "Otherwise we just make the LGM mad." (Andrew). No lock = old fire.
M.LGM_DEST_HOLD_FIRE      = true
-- 2026-09-25 (Andrew): with the hold on, first try to kill him on his walk IN,
-- before he steps onto the pill tile (a dead man repairs nothing). The lead
-- sim stops him at the pill centre, so the lead point never goes through the
-- pill. Walk-in shot when the lead point is off the pill tile, in shell reach
-- (14 x 128 wu) and no LIVE pill stops the shell before it; else the hold-fire
-- pill window as before. Needs LGM_DEST_HOLD_FIRE (without it the lead tier
-- already fires on the walk in).
M.LGM_DEST_INTERCEPT      = true
-- 2026-09-25 (Andrew): wrong guess. He walks on more than 16 wu (the engine's
-- arrive tolerance) past the locked pill's centre without stopping: that pill
-- is not his job. Never lock it again while he keeps this heading; look further
-- along the line for the next pill (then intercept / window again), none =
-- plain lead. Forgotten when his heading is lost (stop, turn, walk home).
M.LGM_DEST_PASS_THROUGH   = true

-- ── LGM-kill improvements: ONE MASTER SWITCH (2026-09-13, Andrew) ─────────
-- (Ported onto main 2026-11-13.)  The master for the whole 2026-09-13
-- LGM-kill package.  OFF, the brain is exactly what it was before the
-- package: the shared fire check is KILL_LGM_FIRE_WU (above), the capture
-- shot uses CAPTURE_LGM_HUNT_FIRE_WU (or 100 when that is -1), capture-hunt
-- candidates are admitted by the old along-the-ray test (7 tiles ahead,
-- 128 wu off the ray), min-perp ranking, a held range key from 2 steps out,
-- and no aim refinement.  ON, all of it changes together -- see
-- LGM_KILL_FIRE_WU, CAPTURE_LGM_HUNT_TRACK_TILES,
-- CAPTURE_LGM_HUNT_PICK_NEAREST_PILL, CAPTURE_SIGHT_HOLD_MIN_STEPS,
-- LGM_KILL_AIM_WU and LGM_KILL_AIM_TILES, which hold the VALUES but are only
-- read while this is true.
--
-- kill_lgm.tuning() is the one place that reads it; every check takes the
-- table that returns and tests one field.
--
-- DIFFICULTY: the package is HARD ONLY.  MODE_LEVELS sets it false in the
-- easy and medium bundles of default (turtle copies those bundles); hard has
-- no entry, so hard gets it.
-- KEEL: false.
M.LGM_KILL_IMPROVED    = true

-- ── The ONE LGM-kill fire check (2026-09-13, Andrew) ──────────────────────
-- Every LGM-kill shot in the brain asks the same question: is the predicted
-- shell impact close enough to the man's predicted position to be worth a
-- shell?  This is that distance, in world units, while LGM_KILL_IMPROVED is
-- on.  The shared kill_lgm evaluator, the capture-pill hunt shot (unless
-- CAPTURE_LGM_HUNT_FIRE_WU overrides it), the armour-trigger hunt shot and
-- the overlays all read it.  With the package off, the shared evaluator
-- uses KILL_LGM_FIRE_WU instead, as before.
--
-- What the ENGINE does (src/bolo/lgm.c lgmDeathCheck): a man standing on OPEN
-- GROUND dies when a shell explodes within MAP_SQUARE_MIDDLE = 128 wu of him
-- (half a tile).  A man standing on a SOLID square (a live pill, a base, a
-- building) dies ONLY when the shell lands in his EXACT tile -- no splash at
-- all.  The exact-tile test is separate in the code and is NOT changed by this
-- knob; it matches the engine and must stay.
--
-- The default equals the real open-ground blast: 128 wu.  2026-11-13 Andrew
-- set it to 128 (it was 256) because a shot whose predicted impact is more
-- than 128 wu from the predicted builder does not kill him.  KEEL: 64.
-- 2026-11-30: 144, the classic builder kill circle from #668
-- (lgm_blast_shape 2). Never below 144 (Andrew).
-- 2026-12-07 (Andrew): 140, "use 140 to give just a bit of extra leeway"
-- (4 wu inside the 144 kill circle for the aim error that is left).
-- PRESETS.mast and PRESETS.keel keep their old values (144 / 64).
M.LGM_KILL_FIRE_WU     = 140  -- wu: take the shot 4 wu inside the classic builder kill circle of 144 (#668)

-- ── Aim target: a QUARTER tile (2026-09-13, Andrew) ───────────────────────
-- LGM_KILL_FIRE_WU says when the shot is worth taking.  This says when the AIM
-- is finished.  Aim error = the distance from the predicted impact point (at
-- the length the shot will actually fly at) to the man's predicted point.
-- Above this the capture hunt keeps closing the error every tick; the shot
-- still goes the moment the error is inside the fire check, so "shoot inside
-- the blast reach, aim for a quarter tile" -- each shell is fired while the
-- next one is being aimed better.
--
-- Why the aim needed help at all.  Nothing ever "held" the aim once a shot was
-- allowed; these are floors the old code could not get under:
--   * the gunsight steps in 128 wu units along the ray, so the along-the-ray
--     residual alone is up to 64 wu at the best possible rounding;
--   * steering's turn deadband is 2 brads for every goal, and at the 6-7 tile
--     range this shot is taken at (~1700 wu) 2 brads is about 80 wu SIDEWAYS --
--     on its own wider than the quarter tile we are asking for.
-- The refinement search (init.lua STEP 4b) picks the turn and sight step that
-- minimise the error, with a deadband derived from THIS knob and the range
-- (asin(AIM_WU / dist), floored at 1 brad) instead of the flat 2.
--
-- H1 arena, same seed (2026-09-13): aim error at the shot, median 143 -> 100
-- wu, captures 15 both.  Read only while LGM_KILL_IMPROVED is true.
-- KEEL: 64 (moot: keel turns the master off, so no refinement runs).
M.LGM_KILL_AIM_WU      = 64   -- wu: keep refining until the impact is this close

-- ── How CLOSE the man must be before the aim refinement runs at all ───────
-- (2026-09-13, Andrew.)  The straight-line distance from the tank to the
-- man's PREDICTED point, in tiles.  Beyond it the hunt steers exactly as it
-- did before the aim work -- the sight follows the man, the turn is only the
-- nudge -- and STEP 4b does nothing.  Inside it the refinement drives the aim
-- down to LGM_KILL_AIM_WU.
--
-- Why the limit exists.  The refinement asks for a much sharper turn than the
-- nudge does, and at 7-10 tiles out that turn goes on a lead point that is
-- still seconds away: the approach line to the corpse bends, the tank arrives
-- late or off the pill, and the hunt itself gets shorter.  Measured in H1 --
-- with no limit the run held HALF the hunting ticks it held with the
-- refinement off (499 against 1163), for the same captures.  With 5 tiles:
-- 26 shots / 1168 hunting ticks / 10 builder deaths seen; 3 tiles never
-- engaged.  Close in, the same sharp turn is exactly what puts the shell on
-- him.
--
-- 0 = no limit (refine at any range).
-- Read only while LGM_KILL_IMPROVED is true.
-- KEEL: 5 (moot: keel turns the master off, so no refinement runs).
M.LGM_KILL_AIM_TILES   = 5    -- tiles: refine only this close to the man

-- The refinement search's THROTTLE axis (2026-09-13, Andrew).  Off by design:
-- a speed step moves the tank about 2 wu in a tick against an along-the-ray
-- residual of up to 64 wu, while the capture-hunt's whole promise is that it
-- never brakes for the builder (the throttle stays navigation's).  true opens
-- the axis for a bench.  Read only while LGM_KILL_IMPROVED is true.
-- KEEL: false.
M.LGM_KILL_AIM_THROTTLE = false

-- The engine's real kill radius (lgm.c MAP_SQUARE_MIDDLE).  Not a tuning
-- value -- it is what the engine does -- but it lives here so the debug
-- overlay can draw "what would actually kill" next to "what we shoot at".
-- (2026-09-13.)  KEEL: 128 (the engine is the same in keel).
M.LGM_ENGINE_KILL_WU   = 128

-- ── Capture-pill LGM hunt (2026-09-08) ────────────────────────────────────
-- A hostile LGM standing on or beside the dead pill we are driving to grab is
-- a builder rebuilding the corpse out from under us: the moment his repair
-- lands, the free pill becomes a live enemy pillbox and the capture is gone.
-- So while the goal is capture_pill the bot SWEEPS the target tile: it keeps
-- driving at the pill (the throttle is still 100% navigation's, never braked
-- for the LGM) but hands the TURN keys to the kill_lgm aim solution whenever
-- that aim is close enough to where navigation wanted to point anyway.  The
-- goal never changes -- there is no kill_lgm substate, no goal churn, and the
-- capture logic is untouched; this is a steering blend only.
--
-- Firing needs no new gate: init.lua's kill-LGM block already fires at ANY
-- hostile LGM in KILL_LGM_SHOOT_RANGE whatever the goal is.  What it does NOT
-- do under capture_pill is drive the gunsight (that driver is gated on goal ==
-- kill_lgm), so the crosshair sat wherever the last goal left it and the
-- impact-point gate almost never opened.  The hunt drives the gunsight too.
M.CAPTURE_LGM_HUNT               = true  -- master switch (KEEL: false)
M.CAPTURE_LGM_HUNT_CIRCLE        = true  -- true: the hunt region is a TRUE
                                         -- CIRCLE (Euclidean, dx^2+dy^2 <= R^2)
                                         -- around the target pill; false: the
                                         -- old CHEBYSHEV box (a (2R+1)^2 square).
                                         -- Andrew (2026-09-09) wanted a circle.
                                         -- KEEL: false (box), but moot -- the
                                         -- whole feature is keel-off.
M.CAPTURE_LGM_HUNT_RADIUS        = 7     -- tiles, measured FROM THE TARGET PILL
                                         -- (goal.mx/my), not from the tank.
                                         -- Euclidean when CAPTURE_LGM_HUNT_CIRCLE.
                                         -- Andrew (2026-09-10): widened 2.5 -> 7
                                         -- to cast a much wider net for hostile
                                         -- LGMs near the swept pill. NOTE the
                                         -- SHOT still needs the man within max
                                         -- shell travel (7 tiles along the ray)
                                         -- and KILL_LGM_SHOOT_RANGE of the TANK,
                                         -- and the sweep-line NUDGE only applies
                                         -- inside CAPTURE_LGM_HUNT_SWEEP_FOCUS_RADIUS
                                         -- (still 2.5) -- so widening this grows
                                         -- who we AIM/FIRE at, not who we steer for.
M.CAPTURE_LGM_HUNT_SIGHT_ON_PILL  = true  -- while sweeping with NO LGM in the
                                         -- radius, rest the crosshair on the
                                         -- target pill: step the gunrange toward
                                         -- whichever length lands the sight
                                         -- Euclidean-closest to it. The instant
                                         -- an LGM enters the radius we target the
                                         -- MAN instead (see init.lua's lgm
                                         -- branch), and the instant the sweep
                                         -- ends the gunrange drives back to full.
                                         -- KEEL: false.
-- Heading tolerance: how far the aim may pull the nose off the navigation
-- heading before we give the turn back to navigation.  The engine's direction
-- unit is 256 per full turn ("brads"), so 26 ~= 36 deg ~= 20% of a half turn,
-- which is the error budget Andrew set.  Inside CAPTURE_LGM_HUNT_NEAR_TILES of
-- the pill the budget widens: we are about to arrive, a wide swing costs
-- almost no ground, and that is exactly where the builder is.
M.CAPTURE_LGM_HUNT_TOL_BRADS      = 26
M.CAPTURE_LGM_HUNT_TOL_NEAR_BRADS = 45
M.CAPTURE_LGM_HUNT_NEAR_TILES     = 4    -- Manhattan tank->pill distance below
                                         -- which TOL_NEAR_BRADS applies
-- Second trigger: the man can be invisible (perception drops tree-hidden LGMs
-- more than 3 tiles out) while his repair is plainly visible as the TARGET
-- pill's armour going UP.  When that happens there is nobody to aim at, so the
-- hunt aims at the pill tile itself and shells it -- knocking the armour back
-- down is the point, and a dead pill cannot be hurt by our own shells.
M.CAPTURE_LGM_HUNT_ARMOUR_TRIGGER = true
M.CAPTURE_LGM_HUNT_ARMOUR_TICKS   = 100  -- how long one armour rise keeps the
                                         -- trigger hot (~2 s @ 50 Hz)
-- Andrew (2026-09-08): the box shrinks as we close in -- the radius is capped
-- at OUR OWN Chebyshev distance to the pill, so we only turn for a man who is
-- at least as close to the corpse as we are.  A builder on the far side of a
-- pill we are one tile from grabbing is not worth a 63-degree swing away from
-- it; on the pill itself the radius is 0 and the drive-over capture ends the
-- goal that tick anyway.
-- Benched 2026-09-08 (Mutatis 4v4, 10 seeds vs stock): uncapped +4.6, capped
-- +4.1, 7 of 10 games tick-identical (the cap never engaged) -- Andrew:
-- "sweep, uncapped it is!".  Off by default; kept as the option.
M.CAPTURE_LGM_HUNT_RADIUS_CAP_BY_DIST = false

-- ── Capture-target LGM hunt: sweep-line nudge + opportunistic kill (2026-09-09)
-- Design (Andrew, approved): "efficient sweep, opportunistic kill, with a small
-- heading nudge."  The old tol-turn-blend aimed the nose FULLY at the man and
-- pinned the heading in a deadband while the throttle stayed at full -- the 2062
-- stalemate, where the tank swept past the shot forever.  Instead we keep the
-- SWEEP heading (toward the pill/waypoint) as the base and only BIAS it a few
-- brads toward the man, and only so far as the resulting ray still crosses the
-- pill tile, so the drive-over capture is never sacrificed for the shot.  The
-- shot itself is opportunistic: drive the gunsight onto the man and fire when
-- the predicted impact lands inside the fire check (or in his exact tile if he
-- stands on a solid square -- see below).
--
-- SWEEP_FOCUS_RADIUS: within this Euclidean distance (tiles) of the swept pill
-- the sweep owns the heading and the nudge applies.  Kept SEPARATE from the
-- shoot radius (CAPTURE_LGM_HUNT_RADIUS) so the "how close before we bias the
-- heading" and "how close a man counts as on this pill" can be tuned apart.
-- KEEL: 2.5 (moot -- the whole feature is keel-off).
M.CAPTURE_LGM_HUNT_SWEEP_FOCUS_RADIUS = 2.5
-- SWEEP_NUDGE_BRADS: the MAX heading nudge (brads, 256 = full turn) toward the
-- best-candidate man, applied on top of the sweep heading and clamped so the
-- ray still crosses the pill tile.  This is a bounded bias, NOT a chase -- it
-- can never re-introduce the 2062 pin because it can't pull the heading off the
-- pill line.  KEEL: 0 (no nudge -- the old tol-turn-blend runs unchanged).
M.CAPTURE_LGM_HUNT_SWEEP_NUDGE_BRADS = 10
-- FIRE_WU: PER-FEATURE OVERRIDE of the shared LGM-kill fire check for the
-- capture-target shot only (2026-09-13, Andrew).  -1 (the default) means
-- "use M.LGM_KILL_FIRE_WU", so the capture shot and the shared kill_lgm
-- evaluator open at exactly the same distance and there is only one number
-- to tune; any value >= 0 overrides it for this shot alone.  (It cannot
-- simply be nil: the cfg=/preset= override path refuses a name that is not
-- already in this table, and preset=keel must still be able to set it.)
-- With LGM_KILL_IMPROVED off (easy and medium), -1 means 100 wu, the value
-- this knob held before the package, so those levels play as they did.
-- As with the shared check, a man on a SOLID square (a live pill, a base or a
-- building; a dead pill is open ground, see BLAST_DEAD_PILL_OPEN) is killed by
-- lgm.c ONLY when the shell lands in his EXACT tile (lgmDeathCheckAtPosition:
-- solid square => same-square-only, no splash), so that shot uses the
-- exact-tile test instead of this radius.
-- KEEL: 64 (the old shared ½-tile check, pinned so keel is unchanged).
M.CAPTURE_LGM_HUNT_FIRE_WU       = -1
-- TRACK_TILES: how far from the TANK a hostile LGM can stand and still be the
-- man the hunt tracks, in tiles, measured STRAIGHT (Euclidean tank -> his
-- predicted point).  He must also be inside CAPTURE_LGM_HUNT_RADIUS of the
-- target pill, as before.  (2026-09-13, Andrew.)
--
-- What this replaces (read only while LGM_KILL_IMPROVED): the old admission was
-- ALONG THE CURRENT HEADING -- 0 < along <= 7 tiles -- plus a 128 wu limit on
-- his distance from the shell ray.  While the nose was still swinging onto him
-- he failed both, so the hunt dropped back to resting the sight on the pill and
-- the gunsight yo-yoed (14 -> 8 -> 14) between two different targets, one for
-- the nose and one for the sight.  A straight radius does not care which way
-- the nose points, so the man stays the target across the whole turn and the
-- sight closes on him once instead of twice.  The FIRE decision is untouched:
-- the shot still needs the predicted impact inside the fire check (or his
-- exact tile on a solid square) and him inside KILL_LGM_SHOOT_RANGE.
-- KEEL: 7 (the old 7-tile reach; note keel also turns the package off, which
-- restores the along-the-ray SHAPE as well as this distance).
M.CAPTURE_LGM_HUNT_TRACK_TILES   = 10
-- PICK_NEAREST_PILL: when more than one hostile LGM qualifies, which one the
-- hunt tracks (2026-09-13, Andrew).  true = the one whose predicted point is
-- CLOSEST TO THE TARGET PILL (tie-break: the smaller distance from the shell
-- ray); false = the old pick, smallest distance from the ray, tie-break
-- nearest along it.
--
-- Switching target mid-aim is fine here, and is the point: the pill is the
-- thing we are trying to take, so the man standing nearest to it is the one
-- about to rebuild it out from under us.  A man passing by predicts away from
-- the pill; a man walking in to repair predicts onto it.  KEEL: false.
M.CAPTURE_LGM_HUNT_PICK_NEAREST_PILL = true
-- HOLD_MIN_STEPS: the gunsight gap (in sightLen units) at which the capture
-- sight driver HOLDS the range key instead of TAPPING it once (2026-09-13,
-- Andrew).  A held key steps the engine EVERY engine tick; the brain thinks
-- every SECOND tick, and the engine applies a packet 2-3 ticks after we send
-- it, so a hold keeps stepping for a few ticks after the sight has arrived.
-- Recorded overshoot (session 20260913_001400_1_survival, bot 12, ticks
-- 4585-4592): 14, 12, 10, 8, 8, 10, 12, 14 -- the sight sailed past the
-- target and came back.
-- 2 = today's behaviour (hold whenever more than one unit is left).
-- Read only while LGM_KILL_IMPROVED is true.
-- KEEL: 2.  Left at 2 on purpose: raising it is a separate decision.
M.CAPTURE_SIGHT_HOLD_MIN_STEPS   = 2
-- BLAST_DEAD_PILL_OPEN (2026-11-06): the engine's builder blast test
-- (lgm.c lgmBlastCatches) counts a DEAD pill's square as open ground: a blast
-- there kills a man within 128 wu, on that square or across its edge, and
-- not a man in its far corner. Only a LIVE pill (pillsIsPillHit, armour > 0),
-- a base or a building is solid (same-square-only kill). A shell that HITS a
-- pill or a wall is a hit on its square, the shot that kills the pill or
-- turns the wall to rubble included (shells.c outSquareHit): same-square-only,
-- as for any live pill. The brain reads the
-- pill's health from what the player sees (the pill sprite and the pill
-- status panel both show a dead pill). true = a man on a dead pill is aimed
-- at with the open-ground rule (init.lua lgm_on_solid). KEEL: false (any
-- deployed pill, dead or alive, is solid -- the old engine rule).
M.BLAST_DEAD_PILL_OPEN = true
-- SHELL_STOPS_ON_FOREST_BOAT (2026-11-07): the engine stops every shell on
-- the first forest or boat square on its line (mapIsPassable), and always
-- has. true = the brain's shell model does the same: the builder shell gate
-- stops a shell there (danger.lua shell_stops_on), and the capture shot at a
-- builder finds where its own shell stops (danger.lua capture_shot_end and
-- capture_man_killable). The engine counts that stop as a hit on the
-- square (shells.c outSquareHit), so the blast kills only a man on that
-- square. The brain always models that rule: it is not a knob.
-- KEEL: false (the old brain: a shell flies on over a forest or a boat).
M.SHELL_STOPS_ON_FOREST_BOAT = true
-- REFIRE_MAX_MISSES: keep firing at the same man every reload-available tick,
-- but give up after this many consecutive misses (a shot whose flight completed
-- with the man still alive).  Counter resets on a kill or a target change, and
-- is DROPPED when he leaves the hunt radius.  A miss is only counted at the NEXT
-- fire (once the prior shot's flight is over), so =3 means up to 4 shells go out
-- before the cap engages.  Stops us dumping the whole magazine at a man we can't
-- actually hit (e.g. one weaving just off the pill line).  =0 disables the CAP
-- (not the refire -- the block still re-fires every reload tick; moot anyway
-- while the master switch is keel-off).  KEEL: 0.
M.CAPTURE_LGM_HUNT_REFIRE_MAX_MISSES = 3

-- ── Capture-target LGM PRIORITY (2026-09-08) ─────────────────────────────
-- Andrew's alternative to the sweep above, and an INDEPENDENT knob so the two
-- can be benched against each other and against KEEL.  Same problem -- an
-- enemy builder rebuilding the corpse we are driving at -- and the opposite
-- answer: instead of blending the turret onto him while the goal stays
-- capture_pill, this leaves steering alone entirely and changes WHICH GOAL
-- WINS.  Any hostile LGM within CAPTURE_LGM_PRIORITY_RADIUS tiles of the
-- CAPTURE TARGET PILL gets his kill_lgm pool row (pool 13) CAPPED at
-- CAPTURE_LGM_PRIORITY_MAX_COST, one under the imminent-capture floor, so
-- kill_lgm takes the goal, we shoot him, and then ordinary pool competition
-- resumes -- capture_pill may or may not win back, priced exactly as before.
-- NOTHING else moves: capture_pill's own pricing, kill_lgm's execution and
-- the hysteresis rules are all untouched.  (kill_lgm is already in
-- HYST_EXEMPT in goals.lua, so it pays no cross-type switch penalty to
-- displace an incumbent -- that is pre-existing and is not changed here; the
-- pool-grid chip prints the pre-multiply total next to the multiplied one so
-- the whole number is still hand-computable.)
--
-- THE MEMORY.  The discount has to survive the goal switch it causes, or it
-- flip-flops: it is only visible while we are on capture_pill, so the tick
-- kill_lgm wins, the discount would vanish and capture_pill would win back.
-- goals.lua's refresh_kill_lgm therefore keeps state.cap_prio -- stamped from
-- the goal while the goal is capture_pill, HELD while the goal is kill_lgm,
-- dropped on any other goal or as soon as the tile stops being capturable.
--
-- WITH THE SWEEP.  The two are independent and when both are on both act:
-- the sweep only steers while the goal IS capture_pill, and this option is
-- what decides whether it still is.  In practice the priority takes the goal
-- first and the sweep then has nothing to do until capture_pill wins back.
-- Benched 2026-09-08 (same seeds, same opponent): priority -1.8 mean, 5-5, one
-- outright loss (13 drownings on seed 19), more tank deaths -- chasing a man
-- up to 8 tiles out pulls the tank off its line more than the sweep's
-- turret-only turn.  Andrew chose the uncapped sweep; this stays as an
-- off-by-default option.
M.CAPTURE_LGM_PRIORITY        = false -- master switch (KEEL: false)
M.CAPTURE_LGM_PRIORITY_RADIUS = 8     -- tiles, CHEBYSHEV, measured FROM THE
                                      -- CAPTURE TARGET PILL (not the tank) --
                                      -- deliberately the same box metric as
                                      -- CAPTURE_LGM_HUNT_RADIUS so the two
                                      -- radii mean the same shape and can be
                                      -- read against each other: a 17x17 box
                                      -- around the corpse against the sweep's
                                      -- 5x5.
-- Andrew (2026-09-08): "abandon 0.333 and properly just cap it".  A multiplier
-- could not take priority: a capture of a dead pill within
-- IMMINENT_CAPTURE_PATH_COST is floored at a flat IMMINENT_CAPTURE_FLOOR (5),
-- and a third of the cheapest kill_lgm row (LOS base 5 + 3 per tile) only got
-- under 5 with the man within ~3 tiles of the tank; the standoff branch (base
-- 20) never did.  So inside the radius the man's kill_lgm row is instead
-- CAPPED at this cost, applied LAST (after the repair-futile penalty): one
-- under the capture floor, so it wins the pool wherever he stands in the box.
M.CAPTURE_LGM_PRIORITY_MAX_COST = 4
M.CAPTURE_LGM_PRIORITY_LOG_TICKS = 50 -- brain ticks between CAPTURE_LGM_PRIO
                                      -- heartbeat lines; the start/stop
                                      -- transitions always print.

M.TANK_COMBAT_LOS_EXTRA_RANGE       = 3    -- tiles beyond ENGAGE_RANGE that qualify for LOS fast-engage
M.TANK_COMBAT_LOS_BASE_COST         = 5    -- very cheap base cost when enemy is in-range with clear LOS
M.TANK_COMBAT_LOS_COST_PER_TILE     = 3    -- added cost per tile of separation in LOS engage
M.TANK_COMBAT_WALL_PENALTY_PER_HP   = 20   -- cost penalty per wall HP above 1 block (WALL_HP_FULL, 5 at building_life 4)
                                            -- 0-1 block: no penalty; 2 blocks: +100; 5 blocks: +400
M.TANK_COMBAT_LOW_SHELLS_THRESHOLD  = 20   -- shells below this trigger a cost penalty

-- Ghost tank tracking: when an enemy tank goes out of sight (e.g. hides in a
-- forest), keep it as a TARGETABLE "ghost" at an extrapolated position for a
-- short window so the bot hunts it down instead of instantly giving up.
M.GHOST_TANK_TTL_TICKS      = 100   -- ~2 s @ 50 Hz: keep ghosting after last sighting (only while the ghost tile or a cardinal neighbour has trees; open-ground ghosts are dropped ??? a tank there would be visible)
M.GHOST_TANK_HIST           = 10    -- position samples used to average heading/speed
M.GHOST_TANK_COST_PENALTY   = 40    -- added attack_tank cost for a ghost (prefer a tank we can actually see)
M.TANK_COMBAT_LOW_SHELLS_COST_PER   = 1.5  -- cost per shell below threshold (0???30, 10???15, 15???7.5)
M.TANK_COMBAT_BOAT_MULT            = 0.8   -- cost multiplier for enemy on river/boat (exposed)
M.TANK_COMBAT_DEEPSEA_MULT         = 0.25  -- cost multiplier for enemy on deep sea (one-shot kill)

-- Emergency pill drop (aIndy: drop pill when about to die to save it)
M.EMERGENCY_DROP_ENABLED        = true
M.EMERGENCY_DROP_SEARCH_DIRS    = 8     -- directions to search for safe drop tile

-- Base Killer Mode (aIndy: auto-activate when team outnumbers opponents)
M.BASE_KILLER_TEAM_ADVANTAGE    = 2     -- activate when team has this many more players
M.BASE_KILLER_ATTACK_DISCOUNT   = 0.3   -- multiply attack_base cost (makes bases top priority)
M.BASE_KILLER_PILL_PENALTY      = 2.0   -- multiply attack_pill cost (deprioritize pills)
-- Spiking pills: a hostile/neutral pill within firing range of a friendly
-- base denies us refuel there ("spiking"). Clearing spikes is prioritized
-- with a SMALL discount on the spike itself plus a SMALL whole-cost
-- multiplier on every other attack_pill candidate while ANY spike exists
-- (applied once, not per spike). BOTH effects scale with the spike's
-- DECISIVENESS
-- (1/cover, where cover = spikes sitting on its least-contested base):
-- a lone spike whose removal fully frees a base gets the full values; one
-- of 4 pills co-spiking an area barely registers (that area is lost ???
-- killing one changes nothing). Deliberately mild: the tilt is within
-- pool 6 only, so attack_tank / kill_lgm / refuel keep their normal
-- cross-pool balance. (Replaces BASE_THREAT_PILL_DISCOUNT=0.5, which
-- lived only in the dead eval_attack_pill path and never affected live
-- selection.)
M.SPIKE_PILL_DISCOUNT           = 0.7   -- combat-cost multiplier at FULL decisiveness (lerps toward 1.0 as cover grows: cover 2 ??? 0.85, 4 ??? 0.925)
M.SPIKE_OTHER_PENALTY_MULT      = 1.2   -- whole-cost multiplier on every NON-spiking attack_pill candidate at full decisiveness (lerps toward 1.0: cover 2 ??? 1.10, 4 ??? 1.05)
-- SPIKE_PEN_SKIP_MAX_SHOTS (2026-11-03): no spike cross-penalty on a pill
-- that is nearly dead. When this player's own world model says the attack
-- target pill dies in at most this many of our shells, its
-- SPIKE_OTHER_PENALTY_MULT is x1.0: finishing it is a few shots, not a
-- wander away from the spike. Shots = ceil(known armour / armour one shell
-- takes). The engine takes rules.pill_shell_damage per shell (classic
-- PILLBOX_SHELL_DAMAGE = 1, src/bolo/internal/pillbox.h:56; applied in
-- pillsDamagePos, src/bolo/pillbox.c:928-938, scaled there by the host's
-- pill damage percent, which the brain cannot read). The brain reads the
-- rule from info.rules.pill_shell_damage (1 when not sent). So under
-- classic rules shots = armour, and 5 means armour 5 or less.
-- 0 = off (every non-spiking pill pays the penalty, as before). KEEL 0.
M.SPIKE_PEN_SKIP_MAX_SHOTS      = 5
-- Breadth scaling: each base a spike denies BEYOND the first strengthens the
-- discount pull by this fraction (decisive 3-base spike: effect x1.7 ???
-- 1-0.3*1.7 = 0.49 ??? floored at SPIKE_DISCOUNT_FLOOR). Applied on top of
-- decisiveness, so a co-spiked wide pill still pulls weakly (dec scales the
-- whole effect first: dec 0.5 + 3 bases ??? x0.745).
M.SPIKE_BASES_BONUS             = 0.35
M.SPIKE_DISCOUNT_FLOOR          = 0.5   -- combat multiplier never drops below this
-- Net tilt toward a spike ??? (0.3 + 0.2)/cover = 50%/cover (lone spike 50%,
-- pair 25%, quad 12.5%).

-- Automatic de-mine interrupt (demine.lua): shoot known mines in crosshair
-- range, pushing a kill_mine goal over the current one and popping back
-- when cleared. Cost per mine = dist * (1 + BEHIND_MULT * angoff/128) ???
-- mines near the current heading are strongly preferred over ones behind.
M.DEMINE_ENABLE       = true
M.DEMINE_MIN_SHELLS   = 3     -- don't start a clear with fewer shells than this
M.DEMINE_MIN_DIST_WU  = 512   -- >= 2 tiles: never detonate a mine at our own feet
M.DEMINE_BEHIND_MULT  = 2.0   -- directly-behind mine costs 3x its distance
M.DEMINE_SCAN_PERIOD  = 5     -- ticks between eligibility scans
M.DEMINE_MAX_TICKS    = 150   -- give up (pop + tile cooldown) after ~3s
M.DEMINE_LAND_WU      = 100   -- shell end-of-life must land this close to the mine tile center
-- Terrain repair (demine.lua): pave mine craters / rubble / crater-flood
-- water with roads when the LGM can do it safely in OUR territory
-- (influence > 0). A parallel LGM job like farming ??? the tank carries on
-- with its goal while the LGM walks out and paves; the job retires when the
-- tile is paved (timeout / enemy-near / tank-left-it-behind backstops).
M.TREPAIR_ENABLE       = true
M.TREPAIR_RADIUS       = 3   -- tiles from the tank a repairable tile may be (was 5; halved ??? full radius fired too often)
M.TREPAIR_MAX_TICKS    = 400 -- give up (drop job + tile cooldown) after ~8s
M.TREPAIR_ENEMY_RANGE  = 10  -- no repairs (and abort) with a hostile tank this close
M.TREPAIR_ABANDON_DIST = 6   -- drop the job if the tank is this many tiles past it and the LGM never left
-- TREPAIR_REACH_CHECK (bug fix 2026-12-05, 20261205_025622 bot0 t=4225):
-- demine.lua starts a repair when the walk check passes, and a wall built
-- the next tick can cut the builder off from the tile. The builder.lua
-- dispatch re-checked trees / danger / refuse() but never reach, so the man
-- walked into the wall 11 times until the 400-tick timeout. With the knob on,
-- the dispatch asks lgm_can_reach before it sends the ROAD order. The verdict
-- is kept for TREPAIR_REACH_CACHE_TICKS brain ticks (a new tank square or job
-- tile asks again). Unreachable: the job ends, the tile gets the 500-tick
-- cooldown, and one TREPAIR_DONE ... unreachable line is printed.
-- false = the old dispatch; false in PRESETS.mast and PRESETS.keel.
M.TREPAIR_REACH_CHECK = true
M.TREPAIR_REACH_CACHE_TICKS = 25  -- brain ticks (0.5 s)

-- Friendly pill as barrier bonus (aIndy: use friendly pills as shields)
M.FPILL_BARRIER_BONUS           = 80    -- cost reduction when friendly pill is between us and target

-- Pill repositioning. Legacy badness conditions (ORPHAN_DIST/THRESHOLD, AFAIK
-- from aIndy's "pissing") are RETIRED ??? reposition now scores on the influence
-- portfolio (see pill_portfolio.lua / PILL_REPOSITION_PLAN.md): cost is driven
-- primarily by category balance (default shares 20/45/20/15
-- back/front/aggressive/utility, per-bot overridable via "portfolio=").
M.PILL_REPOSITION_ENABLED       = true
-- BASE_COST: the honest BID floor. Win-then-vote means this cost must actually
-- WIN the goal pool for a vote to open, so it is tuned to sit just above routine
-- combat goals (attack_pill ~88) and above dead-pill capture (~20): a genuinely
-- worthwhile back pill (surplus + close + safe) dips below the field and wins;
-- a base-guard / threatened / far pill stays well above and never does. FIRST-
-- PASS magnitudes ??? tune SURPLUS/BASE_PROTECT/ACTIVITY/DISTANCE against play.
-- (Was 500 in the old flat-80-approval flow, where the raw cost never won.)
M.PILL_REPOSITION_BASE_COST     = 150   -- honest BID floor (must beat the field to trigger a vote)
M.PILL_REPOSITION_SURPLUS_W     = 50    -- PRIMARY discount per pill over its category allotment (imbalance)
M.PILL_REPOSITION_COVERAGE_PILL_W = 25  -- cost added for ONE friendly pill covered in fire range (good mutual support: keep)
M.PILL_REPOSITION_EXCESS_PILL_W   = 35  -- discount per friendly pill BEYOND the first in fire range (over-covered: roll surplus forward)
M.PILL_REPOSITION_COVERAGE_BASE_W = 20  -- cost added per friendly base covered in fire range
M.PILL_REPOSITION_ADJACENCY_W   = 30    -- discount per friendly pill in the 8 neighbors (double-take risk)
M.PILL_REPOSITION_OVEREXTEND_W  = 60    -- discount for an aggressive pill deeper than -50 influence
M.PILL_REPOSITION_LEGACY_CAP    = 40    -- cap on the legacy "bad spot" discount (orphan/crossfire/terrain); secondary to surplus (trimmed 75->40 to fire less)
M.PILL_ROLE_REEVAL_TICKS        = 3000  -- re-evaluate a pill's back/front/aggro role every 60s (influence shifts over time)
M.PILL_UTILITY_TARGET_FRAC      = 0.25  -- desired share of pills available as blockers/utility; below this, hold a spare pill in tank
M.ALLY_BLOCKER_REJECT_TICKS     = 150   -- ticks a pill stays rejected from our pools after an ally declares it a blocker while we were targeting it (yield window so we don't immediately re-pick it)
M.PILL_REPOSITION_MIN_SHELLS    = 15    -- need this many shells to reposition (must shoot the pill down to 0 to pick it up)
-- 2026-09-30: let a reposition run during the "opening" phase. Off, the
-- opening refuses it in eval_reposition_pill and in the vote's can_carry_now,
-- as it always has. A scenario that keeps every base neutral (Pillbox Tag)
-- never leaves the opening, so it turns this on per bot. KEEL: false.
M.PILL_REPOSITION_IN_OPENING   = false
M.REPOSITION_DEMOLISH_GRACE_TICKS = 1500 -- ~30s: while demolishing a pill for reposition, suppress repair_pill on it (avoid shoot???repair???shoot oscillation)
M.REPAIR_REPOSITION_BLOCK_TICKS = 400  -- 8s @ 50Hz: block repair_pill on a pill we're repositioning (driven by the live goal each tick) AND for this long AFTER the reposition goal ends ??? so a freed pool can't immediately heal the pill we just shot down. Covers the gap REPOSITION_DEMOLISH_GRACE missed (it only refreshes while reposition_steer is firing).
-- Reposition risk penalties (raise cost = discourage repositioning):
M.PILL_REPOSITION_FEW_PILLS_THRESHOLD = 3   -- team total pills (deployed + carried) at/below which reposition is penalized
M.PILL_REPOSITION_FEW_PILLS_PENALTY   = 400 -- cost added when the team has few pills (can't afford to take one offline)
M.PILL_REPOSITION_ENEMY_TANK_PAD      = 5   -- tiles beyond PILL_FIRE_RANGE within which an enemy tank counts as "around" the pill
M.PILL_REPOSITION_ENEMY_TANK_W        = 150 -- cost added per enemy tank within (PILL_FIRE_RANGE + pad) of the pill
M.PILL_REPOSITION_UNPROTECTED_PENALTY = 100 -- extra cost when enemy tanks are near AND no friendly pill covers this one (no support)
-- ?????? Reposition score v2 (win-then-vote) factors ???????????????????????????????????????????????????????????????????????????????????????
-- The reposition score lists EVERY live friendly pill (own + ally); only BACK
-- pills are eligible to win + be moved. Score (a COST, lower = more worth
-- moving) = BASE + travel*DIST_W + base_protect + enemy_activity + enemy_tank
--           - surplus_disc - cardinal_adj_disc. The best eligible pill competes
-- in the pool at this honest cost; only if it WINS does a team vote open.
M.PILL_REPOSITION_DISTANCE_W          = 1.0  -- weight on Dijkstra travel cost tank->pill (closer = cheaper)
M.PILL_REPOSITION_CARDINAL_ADJ_W      = 40   -- discount per FRIENDLY pill 1 tile away in a cardinal dir (N/S/E/W) ??? thin redundant clusters
M.PILL_REPOSITION_BASE_PROTECT_W      = 120  -- penalty per friendly base the pill covers (within PILL_FIRE_RANGE) ??? a base-guard has a real job; more bases = more penalty (strong: one base pushes it out of winning range)
-- REPOSITION_REQUIRE_BACK_SURPLUS (Andrew, Dec 10 2026; debug session
-- 20261209_235434_1_helm100c_g016 bot0 t=18050: pill 13 was the only cover
-- for 4 friendly bases, back 1/1, and the bot still moved it). On: no back pill
-- can be the reposition pick while the back line is at or under its target
-- (back_surplus <= 0). The R1 rule in eval_reposition_pill said this, but the
-- pick loop never checked it. A committed move (lock, pair, handoff, dead-pill
-- pickup) still finishes. Off: any back pill can be picked (old rule).
M.REPOSITION_REQUIRE_BACK_SURPLUS = true
-- REPOSITION_UNIQUE_COVER (Andrew, Dec 10 2026; same session, pills 2 and 12
-- both guard base 10 and sit 1 tile apart on the diagonal). On, in
-- reposition_pos_terms: base_pen counts only the friendly bases within
-- PILL_FIRE_RANGE that no other live friendly/allied pill covers (unique
-- bases) x PILL_REPOSITION_BASE_PROTECT_W; a shared base counts 0. The
-- adjacency discount (PILL_REPOSITION_CARDINAL_ADJ_W) also counts the 4
-- diagonal neighbours. Off: every covered base counts; N/S/E/W only (old rule).
M.REPOSITION_UNIQUE_COVER = true
-- REPOSITION_FRONT_ISOLATED (Andrew, Dec 10 2026): a FRONT pill may be the
-- reposition pick too, but only when it is isolated (no other live
-- friendly/allied pill within PILL_FIRE_RANGE), covers no friendly base
-- within PILL_FIRE_RANGE, has no live hostile pill within
-- PILL_REPOSITION_ENEMY_ACTIVITY_PILL_RANGE, no enemy tank within the
-- reposition tank radius, and a fully decayed enemy-activity stamp. No
-- back-surplus gate on it. Off: only back pills (old rule).
M.REPOSITION_FRONT_ISOLATED = true
-- Enemy-activity penalty: decays over DECAY_TICKS. Stamped per-tick whenever a
-- hostile pill is within PILL_RANGE or a hostile LGM within LGM_RANGE of the
-- pill (state._repo_enemy_activity[pid] = tick). Repositioning kills the pill
-- temporarily, so it's dangerous while enemies are (or recently were) near.
M.PILL_REPOSITION_ENEMY_ACTIVITY_W          = 250  -- penalty at full strength (just-seen)
M.PILL_REPOSITION_ENEMY_ACTIVITY_PILL_RANGE = 10   -- tiles: hostile PILL within this of the pill = activity
M.PILL_REPOSITION_ENEMY_ACTIVITY_LGM_RANGE  = 6    -- tiles: hostile LGM within this of the pill = activity
M.PILL_REPOSITION_ENEMY_ACTIVITY_DECAY_TICKS = 1500 -- ~30s @ 50Hz: penalty decays linearly to 0 over this
M.PILL_REPOSITION_COOLDOWN_TICKS      = 1500 -- ~30s @ 50Hz: after THIS bot finishes (or abandons) a reposition, it won't START another for this long. Per-bot rate limit so a single tank doesn't churn reposition after reposition. A committed/locked reposition is never blocked by this (it's allowed to finish). 0 disables.
M.PILL_REPOSITION_LOCK_TICKS          = 750 -- ~15s @ 50Hz: hold a committed reposition until the pill is demolished or this elapses
M.PILL_REPOSITION_LOCK_COST           = 30  -- locked-in reposition cost (beats routine goal churn; sub-30 survival goals still preempt)
-- Legacy (unused; kept for reference / any external readers):
M.PILL_REPOSITION_ORPHAN_DIST   = 15
M.PILL_REPOSITION_THRESHOLD     = 50

-- ?????? Reposition VOTING (team consensus) ??????????????????????????????????????????????????????????????????????????????????????????????????????????????????
-- Reposition no longer fires off the raw pool-10 cost alone. A bot that wants to
-- move a back pill opens a team VOTE; it only carries the move out if the vote
-- passes (silence = abstain = yes; any NO blocks). Allies vote NO when moving the
-- pill would be unsafe or they have a better candidate (see reposition_vote.lua).
M.REPOSITION_VOTE_ENABLED               = true
M.REPOSITION_VOTE_WINDOW_TICKS          = 25   -- HARD timeout cap (~0.5s @ 50Hz): the vote resolves EARLY the moment every active ally has cast a ballot (usually a few ticks); this only bounds the wait when an ally stays silent
-- Pacing model (simple 30/30): the team may MOVE one pill every ~30s
-- (RECENT_MEMORY, timed from consumption / observed execution ??? never from
-- a vote merely passing), and a FAILED vote costs the whole team a flat
-- ~30s before anyone proposes again (FAIL_COOLDOWN ??? retrying a just-vetoed
-- move via a different proposer is spam; the NO reasons haven't changed).
-- (Replaces the imbalance-scaled INITIATE_COOLDOWN model.)
M.REPOSITION_VOTE_FAIL_COOLDOWN         = 1500 -- ~30s @ 50Hz: team-wide proposal hold after ANY failed vote (own or observed)
M.REPOSITION_VOTE_BID_TIMEOUT_MARGIN    = 15   -- ticks ON TOP of WINDOW_TICKS: a capture_pill+reposition BID that never gets approved inside this budget (proposal lost, vote never opened, ballots never came back) is abandoned instead of parking in `approach` forever. The drop reuses the FAIL_COOLDOWN hold so the pool doesn't re-select the same reposition next replan
M.REPOSITION_VOTE_RECENT_MEMORY_TICKS   = 1500 -- ~30s @ 50Hz: a bot votes NO (and won't propose) if it remembers a reposition EXECUTING within this window
M.REPOSITION_URGENT_SCORE               = 0    -- candidates scoring below this are URGENT (actively harmful position): the proposer bypasses the recent-memory blackout and voters skip the recent_repo NO. Safety NOs (blocker / enemy near / better candidate) and the fail cooldown still apply.
M.REPOSITION_VOTE_ENEMY_NEAR_TILES      = 15   -- BASE range: vote NO if ANY enemy tank is within this many tiles of the pill AND nothing else covers it
M.REPOSITION_VOTE_TANK_COVER_TILES      = 10   -- BASE range: vote NO if the pill IS covered by >=1 other pill but ANY enemy tank is within this many tiles
-- Gate relaxation. The two proximity gates above are the main reason a vote
-- fails, and at full range they can hold the back line frozen forever. Two
-- inputs relax them.
--
-- (1) LOCAL STRENGTH ladder. Count allied and enemy tanks within the gate's
-- BASE range of the pill, with the VOTER COUNTING ITSELF whenever its own tank
-- is inside that range (info.objects omits our own tank, so the vote adds it
-- explicitly). Equal numbers buys nothing:
--   * allies >  enemies      ??? range x STALE_RANGE_SCALE (15->12, 10->8): the
--                              enemy has to be closer before it matters
--   * allies >= 2 * enemies  ??? the distance gates are SKIPPED entirely: at 2:1
--                              the team can cover the pill's downtime, so enemy
--                              presence is no reason to veto at all. (>=2x
--                              implies >, so this tier also carries the scale.)
-- The skip touches ONLY the two distance gates ??? blocker, just_built,
-- recent_repo and better_candidate all still apply.
--
-- (2) STALE ??? the shared "last reposition" clock (state._repo_last_seen_tick,
-- stamped on approved/executing/executed moves) is older than STALE_TICKS. No
-- move on record at all (clock nil) counts as stale: nothing has happened yet,
-- so be brave. Worth the same STALE_RANGE_SCALE.
--
-- Staleness and strength are ALTERNATIVES, not cumulative: the range floors at
-- one 0.8 application even when both hold (never 0.64).
M.REPOSITION_STALE_TICKS                = 3000 -- ~2 minutes of brain ticks (brains think 25/s) with no team reposition = stale
M.REPOSITION_STALE_RANGE_SCALE          = 0.8  -- range multiplier when stale AND/OR our side outnumbers theirs nearby (never squared; 2:1 skips the gates outright)
-- USER-TUNABLE FLAG: with any HUMAN player on our team, don't reposition at
-- all, ever. Repositioning takes a pill offline for a while and rearranges a
-- back line a human teammate is reading and relying on; a human hasn't opted
-- into the bots' consensus and can't vote in it. Set this to FALSE to re-enable
-- repositioning in mixed human/bot teams.
-- Detection is engine-authoritative, not a broadcast heuristic ??? see
-- util.human_ally_count (info.allies & ~info.player_bots). Enforced in three
-- places so one bot mis-detecting can't carry a move: eval_reposition_pill
-- produces no candidate, the vote never OPENs, and any voter that does see a
-- human vetoes with reason "human_allies".
M.REPOSITION_DISABLE_WITH_HUMAN_ALLIES  = true
M.PILL_JUST_BUILT_TICKS                 = 1500 -- 1 minute ??? freshly placed pills settle before anyone may propose moving them. Voters NO with reason "just_built" and eval_reposition_pill won't even offer such a pill as a candidate. Age comes from world.pills[].placed_tick, stamped in world.lua on a REAL placement (carried->deployed, or alive at a tile it wasn't at before) ??? never on a plain re-sighting
M.REPOSITION_VOTE_APPROVAL_TTL          = 1500 -- ~30s @ 50Hz of ACTIONABLE time: the TTL burns only on ticks the initiator can actually act (can_carry_now ??? LGM in tank, hands free, shells); busy stretches pause it, with a hard wall-clock cap at 3?? TTL. While an approval is held, luxury LGM dispatches (opportunistic farm / road_ahead / trepair) are suppressed so the window isn't wasted
M.REPOSITION_APPROVED_COST              = 80   -- fixed reposition cost for the initiator on the pill its team vote APPROVED; beats routine goals (capture/base/place) so the move actually wins the pool, while sub-80 survival/refuel goals can still preempt
M.REPOSITION_VOTE_RESULT_LATCH_TICKS    = 120  -- keep the vote-result panel on screen this long after resolve so it's readable
M.REPOS_GUARD_TTL                       = 1500 -- ~30s: reposition-target tiles stay repair/defend/rebuild-proof this long past the last refresh (refreshed every tick while the move runs, so this is the tail AFTER the vote pass / goal broadcast stops ??? generous so slow pickups and comms gaps can't let a rebuild slip in)
M.REPOS_PLACE_EXCLUDE_RADIUS            = 5    -- tiles: place_pill_strategic refuses candidate tiles within this of a live _repos_guard entry ??? the pickup CREATED the coverage hole the scorer wants to fill, so without this the vacated tile re-wins and the pill is rebuilt where it stood (20260704_022107 t=5625)
-- REPOS_APPROVAL_RESUME (bug fix, Andrew, 2026-12-12; debug session
-- 20261212_113145_1_g13_oil_helmloss_part9of21 bot1, brain ticks
-- 40054-40855): a passed swap vote (pills #11 + #1) lost its goal to
-- take_cover / defend / attack_base. The interrupt ended "our reposition",
-- so init.lua started PILL_REPOSITION_COOLDOWN_TICKS, and the approved row
-- then got REJECT{cooldown} until the approval ran out: no swap. On: a goal
-- interrupt while the approval (state._repo_approved_pid) is held does not
-- start the cooldown (it starts when the approval is gone unresumed), and
-- the approved pill's row skips the cooldown reject and is the row offered
-- after the interrupt. The approval TTL and its expiry are unchanged; the
-- lgm_busy reject still waits for the builder. No new numbers. KEEL / MAST:
-- false.
M.REPOS_APPROVAL_RESUME = true
-- INF_GHOST_STAMP (bug fix, Andrew, 2026-12-12; same debug session, the
-- swap of pills #11 + #1): a picked-up pill stops stamping influence at
-- once, so the front line jumps back to the next pills and the place scan
-- puts the pill down at or near the tile it just left. On: when our team
-- picks up one of our own or an ally's pills (a swap pickup, or a builder
-- pickup of a dead own pill), the influence grid keeps a ghost stamp at the
-- old tile (PILL_INFLUENCE_RADIUS, PILL_INFLUENCE_STRENGTH). The ghost
-- fades linearly to 0 over INF_GHOST_FADE_TICKS brain ticks and ends at
-- once when that pill is placed again. No ghost when the enemy takes the
-- pill. Own-team knowledge only (the pill's owner and in-tank flag).
-- reposition_vote.ghost_update / ghost_stamp. KEEL / MAST: false.
M.INF_GHOST_STAMP = true
-- AWAITS ANDREW: 1500 = REPOSITION_VOTE_APPROVAL_TTL; other option 3000 = PILL_ROLE_REEVAL_TICKS
M.INF_GHOST_FADE_TICKS = 1500
-- INF_GHOST_YIELD (Andrew, 2026-12-12: "the ghost is invalidated if an
-- enemy places a pill inside it"): a hostile pill that appears live on the
-- map inside the ghost's stamp area (PILL_INFLUENCE_RADIUS round the old
-- tile) after our pill died ends the ghost at once; if it appears between
-- the death and the pickup, no ghost starts. Hostile pills that stood there
-- while our pill was alive do not count. Log line GHOST_YIELD. Needs
-- INF_GHOST_STAMP. No new numbers. reposition_vote.ghost_update.
-- KEEL / MAST: false.
M.INF_GHOST_YIELD = true
-- BUILD_OFF_ALLY_FIRE_LINE (Andrew, 2026-12-12; test game with Elvis: during
-- his double take our bot put a pill on his lane, in the path of his shots
-- to the pill and of the pill's shells back at him): while a HUMAN team-mate
-- is seen shooting at a hostile pill (his shell near it or on a line to it
-- within ORDER_HUMAN_SHOOTING_WINDOW_TICKS, his tank in view), no build of
-- ours goes on a lane square: the shell walk from his tank to the pill his
-- shells fly at now, and back from that pill to him. A crossfire pill he
-- does not shoot is not a lane: cover between him and it stays allowed
-- (2026-12-13). In a double take the next pill's lane starts when his
-- shells turn to it. Placement scan, every builder send, the builder
-- pool and the background support place. A player's own place order is
-- exempt. Human only: bot-only games do not change. Module
-- ally_fire_lane.lua. Log ALLY_FIRE_LANE / ALLY_FIRE_LANE_REJECT. No new
-- numbers. KEEL / MAST: false.
M.BUILD_OFF_ALLY_FIRE_LINE = true
-- REPOS_PLACE_FROM_VOTE (Andrew, 2026-12-12; the alternative to
-- INF_GHOST_STAMP for the same problem, built so the two can be compared):
-- remember a moved pill's old tile and the pill balance (PP.counts) at the
-- start of the move: the swap vote's approval, or the think one of our own
-- pills is seen dead on the map. Placing that pill uses the frozen balance
-- (place_pill_strategic's pf_counts). The old tile, its 8 neighbours and
-- the squares that were behind the front at the start of the move (our
-- ground, not on the band, within PILL_INFLUENCE_RADIUS of the old tile)
-- are banned as place spots (near_repos_origin, also in the place
-- fallback). No new numbers.
-- reposition_vote.place_vote_update / place_vote_ctx. HELM, KEEL, MAST: false
-- (MAST gets it from this default; PRESETS.mast lists only changed knobs).
M.REPOS_PLACE_FROM_VOTE = false
-- Exponential "redundant pill" discount: the MORE friendly pills already cover a
-- pill, the exponentially cheaper it is to move (a redundant back pill is the
-- best thing to relocate). disc = min(CAP, W * (BASE^covering_pills - 1)),
-- subtracted from the reposition position-cost. BASE>1 ??? grows fast.
M.REPOSITION_COVERAGE_EXP_BASE  = 1.7
M.REPOSITION_COVERAGE_EXP_W     = 60
M.REPOSITION_COVERAGE_EXP_CAP   = 400
M.REPOSITION_VOTE_SCORE_TOPN    = 5    -- how many of a tank's top reposition candidates the score visualizers keep/show
-- Reposition position-scan scheduling: the heavy O(pills^2) coverage scan is
-- decoupled from the (busy) replan tick. Once the cache is this stale we look
-- for a QUIET tick (this tick's OWN elapsed-so-far at/below the rolling average,
-- measured at the scheduler point) to rescan; if none shows up within +MAX_DEFER
-- ticks we force it so it can't starve.
M.REPOSITION_SCORE_INTERVAL  = 50   -- ticks of staleness before a rescan is due (~1s, matches replan cadence)
M.REPOSITION_SCORE_MAX_DEFER = 40   -- extra ticks we'll wait for a quiet tick before forcing the rescan
-- Hard floor: with this many or fewer BUILT (deployed) team pills, NO reposition
-- happens at all ??? we can't afford to take one offline. (Stricter, absolute gate
-- vs the softer PILL_REPOSITION_FEW_PILLS_* cost penalty.)
M.REPOSITION_MIN_TEAM_PILLS  = 4

-- Defensive trail dropping
-- Trail drop DISABLED: it dispatched the LGM to drop a carried pill behind a
-- moving tank via a direct BUILDMODE_PBOX, circumventing place_pill_strategic
-- (no scored spot search, no portfolio ratio, no PLACE_PILL_GATE). Surplus pills
-- should be deployed through place_pill_strategic, which is scored + ratio-aware
-- and already gets cheaper the more the team hoards (util-surplus discount).
M.TRAIL_DROP_ENABLED            = false
M.TRAIL_DROP_MIN_PILLS          = 2     -- must carry at least this many pills
M.TRAIL_DROP_NO_PILL_RADIUS     = 6     -- no friendly pill within this range
M.TRAIL_DROP_BEHIND_DIST        = 2     -- tiles behind current heading
M.TRAIL_DROP_COOLDOWN           = 300   -- ticks between trail drops
M.TRAIL_DROP_MIN_SPEED          = 4     -- tank must be moving at this speed

-- Defend pill response
M.PILL_ATTACK_COOLDOWN       = 200   -- ticks before clearing under_attack flag (~4 sec)
-- DEFEND_BOOST (Nov 20, Andrew: "let's also make defend_pill 20% more
-- likely"): every defend_pill row cost (travel, arrived and alarm rungs) x
-- DEFEND_BOOST_GOAL_MULT, after all its other terms, before the phase weight
-- and the goal switch penalty. ONLY for a bot whose team has a human ally
-- (util.human_ally_boost); a bot-only game is unchanged.
-- false = no factor (PRESETS.keel and PRESETS.mast).
M.DEFEND_BOOST           = true
-- Nov 20 bench: x0.8 gave +169% defend time; Andrew approved 0.9.
M.DEFEND_BOOST_GOAL_MULT = 0.9
M.DEFEND_PILL_BASE_COST      = 250   -- intrinsic commitment cost of a defense trip; distance
                                     -- adds on top, threat multipliers scale the sum DOWN

-- Defend formula (eval_defend_pill): cost = (base+travel) * threat_mult
-- * lateness * readiness for the LIVE tiers (siege/setup/sight); quiet
-- pills use the DEFEND_QUIET_DMG_COST curve below instead. Threat evidence only ever
-- LOWERS the cost (multiplier < 1, strongest live tier wins); lateness
-- only ever RAISES it. Multiplicative on a ~250 base so common threatened
-- cases land naturally around 100-300 instead of clipping the MIN floor ???
-- severity and distance stay ordered. Hand-tunable; expect these to move
-- after Heat Lab runs.
M.DEFEND_ENEMY_NEAR_RADIUS   = 10    -- hostile tank within this of a team pill -> sighting stamp
M.DEFEND_LGM_NEAR_RADIUS     = 6     -- setup-tell stamp radius: hostile LGM seen within this of a
                                     -- team pill, a wall/halfwall APPEARING (non-friendly builder;
                                     -- threat.lua terrain diff), or a hostile pill freshly planted
                                     -- (world.lua) ??? all stamp _lgm_near_tick
M.DEFEND_DMG_FRESH_TICKS     = 400   -- last_hit_tick age for "active siege" (~8 s)
M.DEFEND_SIGHT_FRESH_TICKS   = 600   -- sighting/setup stamp age still counted (~12 s), linear decay
M.DEFEND_SETUP_MULT          = 0.25  -- LGM building/planting nearby: the MOST savable moment
                                     -- (nothing lost yet, build interruptible) -> strongest tier
M.DEFEND_SIEGE_MULT          = 0.30  -- fresh damage on a FULL-health pill; scales toward 1 as hp
                                     -- drops (almost-dead = mostly lost = weak pull; recovery is
                                     -- capture/rebuild territory)
M.DEFEND_SIGHT_MULT          = 0.50  -- hostile tank seen near the pill (prevention tier)
M.DEFEND_COVERAGE_MULT       = 0.95  -- per covering friendly pill (heat-up potential); threat-gated
-- WEAR DISCOUNT on the sight/setup-tier defend cost. Linear in standing
-- damage (hits taken = PILLS_MAX_HEALTH - health): a worn pill is fragile and
-- worth guarding, so protecting it should outbid guarding an untouched one at
-- the same tier. Tops out at ~33% off for a nearly-dead pill (13 hits ->
-- ~29% off, 5 hits -> ~11%).
-- NOT applied to the siege tier (its savability logic deliberately runs the
-- other way: an almost-dead pill under fire is mostly lost) and NOT to the
-- quiet tier (the DEFEND_QUIET_DMG_COST curve below already prices wear).
-- Incident: full-hp pill #0 outbid hp-2 pill #14, both sight-tier, at
-- session 20260831_113629 bot3 t=19709.
M.DEFEND_WEAR_WEIGHT         = 0.3333
-- QUIET-PILL DAMAGE CURVE. A pill with NO activity around it ??? no fresh
-- damage (siege), no setup tell (hostile LGM), no sighting ??? is NOT priced
-- off the (base+travel)*mult product at all. It is priced ONLY by how
-- chewed-up it already is. Rationale: an untouched pill is barely worth
-- leaving your post for; each hit it has taken raises the urgency of going
-- back and standing on it.
-- Indexed by HITS TAKEN = PILLS_MAX_HEALTH - health (the persistent wear,
-- NOT pill.attack_damage, which is a recent-burst accumulator that world.lua
-- zeroes PILL_ATTACK_COOLDOWN ticks after the last hit ??? always 0 on a quiet
-- pill). Above the top index the cost eases HALFWAY toward
-- DEFEND_QUIET_DMG_FLOOR per extra hit (5 -> 275, 6 -> 262, 7 -> 256 ...),
-- so 5+ converges on the floor instead of stepping off a cliff.
-- Final quiet cost = (curve + dij_travel) * readiness, then the
-- well-defended clamp (which RAISES bids under DEFEND_WELL_DEFENDED_COST up
-- to it) and the flat-cost tiebreaker sliver. The two-tier floor
-- (DEFEND_MIN_COST / DEFEND_SIGHT_MIN_COST) does NOT apply to quiet bids ???
-- the curve supersedes it; that floor stays for sight-only precaution bids.
M.DEFEND_QUIET_DMG_COST  = { [0] = 1500, [1] = 1000, [2] = 800, [3] = 500, [4] = 300 }
M.DEFEND_QUIET_DMG_FLOOR = 250
M.DEFEND_ACTIVE_WINDOW       = 50    -- ticks (~1 s): >= 2 hits on the pill inside this window = it is
                                     -- being killed RIGHT NOW; the measured ticks-per-hit gives its TTL.
                                     -- Fewer = no late penalty (shooter paused / rate unknown)
M.DEFEND_ETA_PER_COST        = 6     -- rough ticks of travel per dij cost unit (ETA estimate)
M.DEFEND_FUTILITY_MAX        = 3.0   -- cap on the late-arrival cost multiplier during a siege
M.DEFEND_MIN_COST            = 100   -- floor backstop, rarely hit with the multipliers above.
-- Precaution floor: a defend bid with NO fresh damage and NO setup tell
-- (no "a pill block is being built -> take incoming" LGM sighting) is
-- responding to a mere drive-by ??? floor it here instead of
-- DEFEND_MIN_COST so sight-only defends don't outbid real work.
M.DEFEND_SIGHT_MIN_COST      = 200
-- Well-defended gate: when allied tanks ALREADY at the pill cover the
-- enemies there in proportion to the overall team sizes, the bid jumps
-- straight to this cost so the rest of the team doesn't swarm one pill.
-- Required coverage rounds in the defenders' favour:
--   R = ceil(their_team / our_team); well-defended when
--   foes_near <= allies_near * R (allies exclude the bidder itself).
-- Ex: teams 5v10 -> R=2 -> one defender holding vs two attackers is
-- enough; teams 3v4 -> R=2 as well; equal teams -> 1v1 covers it.
M.DEFEND_WELL_DEFENDED_COST   = 500
M.DEFEND_WELL_DEFENDED_RADIUS = 10   -- Euclidean tiles around the pill
-- defend_pill steal band: distance decides (defend costs are base-
-- dominated + flat-clamped, with a travel*0.01 tiebreaker restoring the
-- ordering) ??? the closer responder's sliver-cheaper bid takes the claim
-- from a farther ally that merely re-scored first.
M.ALLY_CLAIMED_STEAL_FRAC_DEFEND = 0.005
-- Readiness scaling: an under-equipped responder is a WORSE defender ???
-- each of shells-below-SHELLS_LOW and armour-below-ARMOUR_LOW adds up
-- to +1.0x to the bid (linear in the deficit, capped). Feeds the total-
-- score steal: of equally distant allies, the best-equipped goes.
M.DEFEND_READY_SHELLS   = 20    -- full weight at/above (= SHELLS_LOW)
M.DEFEND_READY_ARMOUR   = 15    -- full weight at/above (= ARMOUR_LOW)
M.DEFEND_READY_MAX_MULT = 2.5
                                     -- Sits ABOVE attack_tank engage (~11) and mid-take
                                     -- attack_pill locks (10-50), so on arrival the fight
                                     -- takes over from the drive; below explore (500) and
                                     -- most fresh attacks, so defense still wins the pool.

-- Arrival handoff: within this Euclidean tile radius of the pill, the
-- "travel closer" phase is COMPLETE ??? the travel formula stops bidding
-- entirely (it must not beat real close-range goals like attack_tank or
-- repair_pill) and the pill's bid becomes the heat-up action alone.
M.DEFEND_ARRIVE_RADIUS       = 10
M.DEFEND_HEAT_COST           = 200   -- flat bid for "put 3 shells in the pill to anger it".

-- =========================================================================
-- DEFEND "ALARM MODE" (2026-09-06, Andrew's redesign of the MAIN defend_pill
-- evaluator).  DEFEND_ALARM_MODE=true replaces the whole urgency ladder above
-- (siege / setup / sight / quiet / cover / late / ready / welldef / tb AND the
-- ARRIVED heat-watch-repair rungs) with one flat rule:
--
--   defend_pill stays VISIBLE in the pool, but is REJECTED unless an ALARM
--   holds for that pill.  The alarm is on ONLY while ALL THREE hold:
--     1. a hostile tank is VISIBLE RIGHT NOW (this tick's perception, not a
--        remembered sighting and not a ghost) within DEFEND_ALARM_ENEMY_TILES
--        of the pill;
--     2. AND one of
--        (a) the pill took damage FROM AN ENEMY inside the last
--            DEFEND_ALARM_WINDOW_TICKS, or
--        (b) a wall went up / a hostile pill appeared inside
--            DEFEND_ALARM_BUILD_RADIUS of the pill inside the same window,
--            with a HOSTILE LGM seen inside that same stamp in the window
--            (the OBJECT_HOSTILE bit is the whole attribution -- Andrew,
--            2026-09-06: "if we know the LGM is an enemy, that's sufficient");
--     3. AND we are MORE than DEFEND_ALARM_MIN_DIST tiles from the pill.
--     4. AND the pill is not already WELL DEFENDED
--        (DEFEND_ALARM_WELL_DEFENDED, below).
--   The instant any condition stops holding the row goes back to REJECTED and
--   a bot standing on that goal DROPS it (init.lua's goal-validity hook) --
--   no hysteresis, no commitment, no arrived ladder.
--
--   Cost while the alarm holds:
--     max(DEFEND_ALARM_MIN_COST,
--         DEFEND_ALARM_BASE_COST - hits x DEFEND_ALARM_HIT_DISCOUNT)
--     + the Dijkstra cost along the path to the pill, STOPPED at the first
--       path tile within DEFEND_ALARM_DIJ_STOP_TILES of the pill.
--
-- Every distance here is EUCLIDEAN tiles, matching the metric the old
-- evaluator uses for its own radii (arrival handoff, live-enemy, well-defended)
-- rather than the Chebyshev one perception uses for its _enemy_near stamps.
--
-- Only DEFEND_ALARM_MODE has a PRESETS.keel entry: with it false NOTHING in
-- this block is read, so the other knobs are inert and need no keel value.
-- =========================================================================
M.DEFEND_ALARM_MODE           = true
M.DEFEND_ALARM_ENEMY_TILES    = 11   -- cond 1: hostile tank visible THIS TICK within this
                                     -- euclidean tile radius of the pill.  Hard precondition:
                                     -- the tick nothing hostile is visible in the ring the
                                     -- alarm is off (reject `alarm_off:no_enemy_near`).
M.DEFEND_ALARM_WINDOW_TICKS   = 250  -- 5 s at 50 brain ticks/s (one think per 20 ms frame).
                                     -- Applies to the TRIGGERS only (2a damage, 2b build).
M.DEFEND_ALARM_BUILD_RADIUS   = 4    -- cond 2b: stamp radius around a watched pill, in
                                     -- euclidean tiles.  The offset list is computed ONCE at
                                     -- module load (perception.lua ALARM_STAMP), never per tick.
-- Andrew, 2026-12-06: 9 -> 4 (shakedown_oil _2 bot0 t=37600: the alarm for
-- pill #15 went off at 8.6 tiles while bot0 drove past on capture_base, and
-- the pill fell 15 ticks later). PRESETS.mast = 9.
-- Andrew, 2026-12-07: 4 -> back to 9. With DEFEND_ALARM_CLOSE_BY_STATE on,
-- condition 3 depends on the CURRENT goal: inside 9 the alarm is off only
-- while we already defend the pill, so the 8.6-tile drive-past above now
-- keeps the alarm on.
M.DEFEND_ALARM_MIN_DIST       = 9    -- cond 3: we must be MORE than this many tiles from the
                                     -- pill.  Inside it there is nothing to travel to
                                     -- (reject `alarm_off:too_close`).
-- cond 4 (2026-09-07): a pill that is ALREADY HELD raises no alarm.  Andrew:
-- "Let's just reject the ones that are well_defended / No need to raise that
-- alarm if it's well_defended."  Exactly the KEEL evaluator's well-defended
-- gate (see DEFEND_WELL_DEFENDED_RADIUS above), asked through the same shared
-- counting pass: R = ceil(their_team/our_team), held when
-- foes_near <= allies_near * R, both counted within
-- DEFEND_WELL_DEFENDED_RADIUS euclidean tiles of the pill, this bot excluded,
-- allies = allied tanks at the pill PLUS allies whose broadcast goal is a
-- defend_pill/repair_pill response aimed there.  Rejects with
-- `alarm_off:well_defended(...)`; the evaluator then moves on to the next
-- alarmed pill, and a bot already ON such a defend goal drops it through the
-- same status function in init.lua's goal-validity hook.  No PRESETS.keel
-- entry: DEFEND_ALARM_MODE is false in keel, so none of this is read there.
M.DEFEND_ALARM_WELL_DEFENDED  = true
-- DEFEND_WD_COUNT_BY_TARGET (Andrew, 2026-12-05): the well-defended count
-- (alarm condition 4 and the KEEL clamp) also counts an ally whose broadcast
-- goal is defend_pill/repair_pill with broadcast `target` = this pill. Both
-- goals carry target_id, so init.lua sends no mx/my for them and the mx/my
-- match never fired in a real game: two bots both answered one attacker.
-- While this bot is on defend_pill/repair_pill for the same pill, only a
-- lower player number's claim counts. false = mx/my match only (2.2.1).
M.DEFEND_WD_COUNT_BY_TARGET = true              -- Andrew, 2026-12-05
-- DEFEND_ALARM_UNCOVERED_NO_HYST (bug fix, Andrew, 2026-12-06; debug session
-- 20261205_233341_2_shakedown_oil bot0 t=37550): bot0 drove to capture base
-- #14 while our pill #15, 9.5 tiles away, was shot. Its defend alarm row
-- cost 34.5 but paid switch 30 + commitment 325 (389.4), so capture_base
-- (62.6) won and the pill died. No ally was answering the alarm. With the
-- knob on, an alarmed defend_pill row pays no switch and no commitment
-- (hysteresis "none:alarm_uncovered") when no ally answers that pill: no
-- ally on defend_pill / repair_pill for it and no ally placing a pill round
-- it (the responders of the well-defended rule, goals.defend_alarm_responders).
-- An ally on it, the close-interrupt row, or an attack_pill current goal:
-- the normal rules. Logs DEFEND_UNCOVERED_NO_HYST. false = the old rule.
-- PRESETS.mast and PRESETS.keel = false.
M.DEFEND_ALARM_UNCOVERED_NO_HYST = true        -- Andrew, 2026-12-06
-- DEFEND_ALARM_V2 (Andrew, 2026-12-06; Chew Toy 3 Corners bot0 t=30826):
-- the defend_pill alarm's condition 1 (tank path) becomes an AIM test
-- (defend_alarm_v2.lua): an enemy tank within DEFEND_ALARM_V2_AIM_TILES
-- (Euclidean) whose facing wedge (+-AIM_HALF_DEG) touches the AIM_RADIUS
-- circle round the pill, held AIM_HOLD_TICKS straight by the same tank,
-- and kept AIM_OFF_TICKS after the aim stops. The LGM path is unchanged.
-- Condition 2 (hit / build trigger) no longer rejects: without it the
-- alarm is LOW and the row pays + NO_HIT_COST (+ NO_HIT_COST_MULTI instead
-- when 2+ tanks pass condition 1); with it the alarm is FULL (no add). An
-- uncovered LOW row pays LOW_SWITCH_MULT x (switch + commitment); FULL pays
-- none (DEFEND_ALARM_UNCOVERED_NO_HYST). PLACE_ALARM_SUPPORT is off while
-- this is on. REPOSITION_HANDOFF_ON_DEFEND sees LOW and FULL alarms.
-- false = the old alarm. PRESETS.mast and PRESETS.keel = false.
M.DEFEND_ALARM_V2 = true                       -- Andrew, 2026-12-06
M.DEFEND_ALARM_V2_AIM_TILES = 10               -- Andrew, 2026-12-06: tiles, Euclidean, tank to pill
M.DEFEND_ALARM_V2_AIM_RADIUS = 4.5             -- Andrew, 2026-12-06: tiles, circle round the pill
M.DEFEND_ALARM_V2_AIM_HALF_DEG = 11.25         -- Andrew, 2026-12-06: degrees, half of one 16-step
M.DEFEND_ALARM_V2_AIM_HOLD_TICKS = 50          -- Andrew, 2026-12-06: ticks of aim, same tank id
M.DEFEND_ALARM_V2_AIM_OFF_TICKS = 50           -- Andrew, 2026-12-06: ticks kept after the aim stops
M.DEFEND_ALARM_V2_NO_HIT_COST = 50             -- Andrew, 2026-12-06: LOW alarm add, one tank
M.DEFEND_ALARM_V2_NO_HIT_COST_MULTI = 25       -- Andrew, 2026-12-06: LOW alarm add, 2+ tanks
M.DEFEND_ALARM_V2_LOW_SWITCH_MULT = 0.5        -- Andrew, 2026-12-06: LOW uncovered row pays this x (switch + commitment)
M.DEFEND_ALARM_BASE_COST      = 100  -- flat cost of an alarmed defend trip before the discount
M.DEFEND_ALARM_HIT_DISCOUNT   = 10   -- subtracted per enemy hit counted in the window
M.DEFEND_ALARM_MIN_COST       = 50   -- floor the discount can never go below
M.DEFEND_ALARM_DIJ_STOP_TILES = 9    -- stop summing per-tile Dijkstra cost once the traced path
                                     -- is within this many euclidean tiles of the pill
-- CLOSE INTERRUPT (Andrew, Nov 18).  Condition 3 (too_close) is waived, and
-- ONLY condition 3, while our CURRENT goal is one of:
--   * attack_pill in a set-up step with no shell fired at the pill yet
--     (substate plan_position / approach / blitz_wait, goal._attack_start_tick
--     unset, goal._fired 0, goal._charge_shells unset);
--   * capture_pill with goal.reposition, any substate but reposition_shoot;
--   * the defend_pill goal this rule itself started, on the same pill (so the
--     goal-validity hook does not drop it at once and flip back).
-- Conditions 1, 2 and 4 still have to hold.  The row costs the alarm net
-- (max(MIN_COST, BASE_COST - hits x HIT_DISCOUNT)) with NO Dijkstra part (we
-- are already inside MIN_DIST); goal_selection then adds the normal switch +
-- commitment and multiplies that TOTAL by DEFEND_ALARM_CLOSE_TOTAL_MULT.
-- Real game: bot3 drove a set-up take 7.8-8.9 tiles from its own pill while an
-- enemy shot the pill dead, the row rejected too_close the whole time.
-- KEEL / MAST: false / 1.0 (too_close always rejects).
M.DEFEND_ALARM_CLOSE_INTERRUPT  = true
M.DEFEND_ALARM_CLOSE_TOTAL_MULT = 0.5  -- Andrew, 2026-11-18
-- CLOSE BY STATE (Andrew, 2026-12-07).  Replaces the close interrupt above
-- (M.defend_close_interrupt returns nil while this is on).  Game g06: the
-- interrupt's "defend_pill/held" clause never ended, the plain defend_pill
-- drove onto the pill square and drew a neighbouring enemy pill's fire onto
-- our own pill.  Condition 3 now depends on the CURRENT goal:
--   * inside DEFEND_ALARM_MIN_DIST the alarm is off (too_close) ONLY while
--     the current goal already defends pill P (goals.lua
--     M.defend_close_by_state): attack_tank on the alarm's enemy or on any
--     enemy tank within DEFEND_ALARM_ENEMY_TILES of P; kill_lgm on an enemy
--     builder within ENEMY_TILES of P; defend_pill on P in the heat sub-mode;
--     repair_pill on P; place_pill_strategic with its spot within 4.5 tiles
--     of P; our builder out on a wall/pill build within 4.5 tiles of P.
--   * any other goal: the alarm stays ON at any distance, priced the normal
--     way (the Dijkstra part already stops DIJ_STOP_TILES out).
--   * a plain defend_pill on P (no heat) inside MIN_DIST has ARRIVED: the
--     alarm turns off, the goal ends, and the pill holds its alarm off for
--     DEFEND_ALARM_ARRIVE_HOLD_TICKS (any goal), so we do not pick it again
--     at once.
-- KEEL / MAST: false (MIN_DIST rejects too_close, the close interrupt
-- rules as before).
M.DEFEND_ALARM_CLOSE_BY_STATE    = true
M.DEFEND_ALARM_ARRIVE_HOLD_TICKS = 50   -- brain ticks (100 game ticks = 1 s). Andrew, 2026-12-07. KEEL / MAST: 0
-- MINIMUM HOLD (Andrew, 2026-12-09).  Once the alarm turns ON for a pill, it
-- stays on for at least this many brain ticks while the pill is alive and
-- still ours, whatever the alarm test says in that time (no enemy in range,
-- too close, arrive hold).  The pill dying or changing owner ends the hold
-- at once.  A pill that allies already cover (the alarm test counts it
-- well defended, a.wd_held) is never held: the alarm goes off as without
-- the hold (Dec 9 2026, d2ef43cb9).  Game 20261209_185641_3_helm10b_g08 bot0: the
-- alarm went off 32 ticks after it turned on, with an enemy tank 9.9 tiles
-- away and an enemy builder about to wall beside the pill.
-- 250 brain ticks = 5 s (3,000 brain ticks = 1 min).  KEEL / MAST: 0 (no hold).
M.DEFEND_ALARM_MIN_HOLD = 250
-- THREAT HOLD (Andrew approved 10 tiles, 2026-12-10).  After the minimum
-- hold, an ARRIVED off reason (arrive_hold, or too_close arrived) does not
-- turn the alarm off while a clear threat is within this many euclidean
-- tiles of the pill (the DEFEND_WELL_DEFENDED_RADIUS metric): an enemy tank
-- or enemy builder seen this tick, or an enemy build inside the alarm window
-- with the builder seen inside it.  Never when allies cover the pill
-- (well defended) or the current goal already defends it (kill_lgm,
-- attack_tank, ... per DEFEND_ALARM_CLOSE_BY_STATE).  The alarm only keeps
-- defend_pill in the pool at its normal price.  Game g08 2026-12-10,
-- defend_pill t=60390-60422: arrive_hold turned the alarm off with an enemy
-- tank 9.9 tiles away and an enemy builder 31 ticks from a wall beside the
-- pill.  Log DEFEND_ALARM_THREAT_HOLD, threat_hold(...) on DEFEND_ALARM_ON.
-- goals.lua M.defend_threat_hold.  KEEL / MAST: 0 (off).
M.DEFEND_ALARM_THREAT_TILES = 10
-- STAY SPOT (Andrew 2026-12-10).  The nav target of a defend_pill goal is
-- always a safe square inside DEFEND_ARRIVE_RADIUS (euclidean) of the pill,
-- not the pill square: inside the radius, our own square when no enemy pill
-- reaches it, else the nearest reachable safe square in the radius; outside
-- the radius, the nearest reachable safe square in the radius.  None: the
-- pill square.  The goal itself (mx/my, cost, alarm) does not change, and
-- the alarm and its holds never change the nav.  Game g066_defend_13_final
-- p1 drove onto the pill square beside enemy pill #10 and died in its fire.
-- Log DEFEND_STAY.  goals.lua M.defend_stay_spot.  KEEL / MAST: false.
M.DEFEND_STAY_SPOT = true
-- DEFEND_DEAD_PILL (Andrew, 2026-12-14, HELM; hvm9 g18: our pill #14 died
-- at t=10105 four tiles from bot1, enemy p3 picked it up at t=11002 with no
-- answer). defend_pill may target our own team's DEAD pill (health 0, on the
-- map, not carried). The alarm pool rejected dead pills as "dead".
-- Row (goals.lua M.defend_dead_check), all must hold:
--   * a visible enemy tank within DEFEND_DEAD_PILL_ENEMY_TILES of the pill;
--   * our tank within DEFEND_DEAD_PILL_MAX_TANK_TILES of the pill;
--   * we saw the pill die (p._died_tick) at most DEFEND_DEAD_PILL_RECENT_TICKS
--     ago (no death tick seen -> no row);
--   * armour >= DEFEND_DEAD_PILL_MIN_ARMOUR and shells >=
--     DEFEND_DEAD_PILL_MIN_SHELLS, unless we are already inside
--     DEFEND_ARRIVE_RADIUS;
--   * enemy tanks near the pill do not outnumber us + allied tanks near it.
-- Cost: DEFEND_DEAD_PILL_BASE_COST + the defend travel cost, then the usual
-- selection multipliers. No heat (an alarm-only path). Switching TO this
-- row pays no switch and no commitment (goals.lua M.defend_uncovered_row,
-- the DEFEND_ALARM_UNCOVERED_NO_HYST path) unless an ally already answers
-- the pill: in g18 the row cost 18.8 raw but paid switch 30 + commit 54.5
-- and lost to place_pill_strategic 99.7. Once running, the row stays offered
-- and the goal holds while an enemy is within DEFEND_DEAD_PILL_HOLD_TILES.
-- The goal carries goal.repair, so builder_pool.repair_feeder seeds the
-- rebuild (needs BUILDER_POOL_TREES_REBUILD trees) once in reach; the seeded
-- dispatch does not end this goal. The goal ends when the pill is alive
-- again, no longer ours, or no visible enemy tank is within
-- DEFEND_DEAD_PILL_HOLD_TILES. While the goal runs (or the
-- DEFEND_DEAD_SWAP_TO_CAPTURE latch is set) the builder does no on-path
-- farm trip (builder.lua, beside the capture_base exception).
-- Log: DEFEND_DEAD, DEFEND_DEAD_END (reason gone|taken|carried|alive|no_enemy, or
-- lost_replan when another goal wins a replan, init.lua). MAST / KEEL: false.
M.DEFEND_DEAD_PILL                = true
M.DEFEND_DEAD_PILL_ENEMY_TILES    = 8     -- Andrew, 2026-12-14
M.DEFEND_DEAD_PILL_MAX_TANK_TILES = 15    -- Andrew, 2026-12-14
M.DEFEND_DEAD_PILL_RECENT_TICKS   = 1500  -- brain ticks (30 s). Andrew, 2026-12-14
M.DEFEND_DEAD_PILL_MIN_ARMOUR     = 15    -- Andrew, 2026-12-14
M.DEFEND_DEAD_PILL_MIN_SHELLS     = 5     -- Andrew, 2026-12-14
M.DEFEND_DEAD_PILL_BASE_COST      = 30    -- Andrew, 2026-12-14
-- Enemy radius for a RUNNING dead-pill defend (hold test, and the row while
-- the current goal is this defend on the same pill). Entry still uses
-- DEFEND_DEAD_PILL_ENEMY_TILES (8). 2026-12-14 overnight, g18 pill #14.
M.DEFEND_DEAD_PILL_HOLD_TILES     = 11
-- Hopeless check for the dead-pill defend row (Andrew, 2026-12-14): the row
-- is rejected ONLY when ALL of these hold: 1) our builder is dead, 2) no
-- live friendly/allied pill covers the dead pill (within PILL_FIRE_RANGE),
-- 3) no allied tank near the pill, 4) at least DEFEND_DEAD_PILL_REJECT_FOES
-- enemy tanks near the pill, 5) we carry 1 or more pills. Log reason
-- "hopeless". (Replaces the old foes > friends "outnumbered" reject.)
M.DEFEND_DEAD_PILL_REJECT_FOES    = 2     -- Andrew, 2026-12-14
-- DEFEND_DEAD_SWAP_TO_CAPTURE (Andrew, 2026-12-14): swap rule. If the final
-- ranking has the dead-pill defend row #1 and capture_pill of the SAME pill
-- #2, capture runs, and keeps running on later replans while the defend row
-- is #1 (latch state._dd_swap; log DEFEND_DEAD_SWAP). Off: both rows simply
-- compete in the pool. Andrew: "there might be a reason that capture pill
-- was more expensive. If it was a dangerous capture." MAST / KEEL: false.
M.DEFEND_DEAD_SWAP_TO_CAPTURE     = false
-- DEFEND_DEAD_SUPPORT (Andrew, 2026-12-14, HELM; hvm9 g18 pill #14 arena
-- g18p14): "make defend_pill win here, then favor both building support
-- pills, and heating them up with 4 shots then repairing them".
-- While a dead-pill defend (DEFEND_DEAD_PILL) is valid:
--   * goal pick (goals.lua M.defend_dead_wins_pass): while the pool offers
--     the dead-pill defend row, place_pill_strategic rows and REPO captures
--     of our own live pills (capture_pill + goal.reposition) are rejected.
--     Tank combat, refuel and the capture of the dead pill still compete.
--   * nav (init.lua): the defend stay spot (DEFEND_STAY_SPOT) near the dead
--     pill, not the pill square. Capture_pill stays its own pool row.
--   * support pill (alarm_support.lua): the dead pill counts as a FULL alarm
--     with no support, so the placement scan adds ALARM_SUPPORT_TILE_BONUS_FULL
--     within ALARM_SUPPORT_RADIUS and builder.alarm_support_bg places a
--     carried pill in the background (leash, keep-out, trip limit, reach and
--     path danger checks as before). No carried pill: nothing is fetched.
--   * heat + repair (dead_support.lua): a support pill placed during the
--     defend gets one heat volley of at most DEFEND_DEAD_SUPPORT_HEAT_SHOTS
--     (min with the attack_tank heat rules: gun range, LOS, ATTACK_TANK_HEAT_
--     MIN_HP / hp cap, MAX_FRAC anger, retry, misses, MAX_TICKS), then the
--     builder repairs it (builder_pool.repair_feeder seeds a top-up).
-- Log: DEFEND_DEAD_WINS, DEFEND_DEAD_SUPPORT. MAST / KEEL: false.
M.DEFEND_DEAD_SUPPORT             = true
M.DEFEND_DEAD_SUPPORT_HEAT_SHOTS  = 4     -- Andrew, 2026-12-14
-- DEFEND_DEAD_SUPPORT_MAX_DIST (Andrew, 2026-12-14, g18p14: "WEAK distance
-- is way too far. build it closer"): a support tile for the dead pill is at
-- most this many tiles (Euclidean) from it (dead_support.place_pick). The
-- leash from the tank no longer rejects a close tile: the dead-pill defend
-- moves its stay spot toward it (goals.defend_stay_spot, support_approach).
M.DEFEND_DEAD_SUPPORT_MAX_DIST    = 4     -- approved (Andrew, 2026-12-14): "build it closer"
-- DEFEND_DEAD_SUPPORT_KEEPOUT: true = the builder keep-out (builder_keepout:
-- enemy radius on the tile and the walk, then the trip limit / trip race)
-- applies to the dead-pill support send as for every other send. false =
-- the support send skips it (place_pick, alarm_support_bg, send_refused).
-- g18p14 s4 t=766..889: the trip race refused every close tile (enemy reach
-- danger 3/4..6/6, max 0.50); s5 t=1040: the enemy radius refused 47 of
-- 47 close tiles for the second carried pill. s6/s7 (false): the builder
-- walked 9 tiles at once, died on the way back, #14 taken; s5 (true) held
-- #14. The default matches MAST / KEEL, so no preset row.
M.DEFEND_DEAD_SUPPORT_KEEPOUT     = true  -- Andrew, 2026-12-14: false gave reckless builder sends and worse results in s6/s7 (g18p14: builder killed, #14 taken); builder protection stays on
-- DEFEND_SWEEP_HEAT (Andrew, 2026-12-14, HELM): "it has to be getting closer
-- to the DEAD pill to count as a sweep, then figure out which pill(s) is
-- best to heat up". A sweep = a visible enemy tank driving in fast to pick up
-- one of our (or an allied) DEAD pills: speed >= DEFEND_SWEEP_MIN_SPEED (wu
-- per brain tick, perception vx/vy), its heading ray passes the dead pill
-- (LGM_DEST_PERP_WU / LGM_DEST_PERP_DEG, the builder-aim ray rule), its
-- distance is falling, and it is within DEFEND_DEAD_PILL_ENEMY_TILES of the
-- pill. Own view only. Then one of our LIVE pills is heated so it shoots the
-- sweeper (dead_support.lua M.sweep_pick): it must cover the dead pill or the
-- run-in path (PILL_FIRE_RANGE), be in our gun range with clear LOS, and pass
-- the heat limits. Best = most path covered, then least anger, then more hp,
-- then lower id. A second pill only when the first volley was capped.
-- Log: SWEEP_HEAT. MAST / KEEL: false.
M.DEFEND_SWEEP_HEAT               = true
M.DEFEND_SWEEP_MIN_SPEED          = 8     -- wu/brain tick; NEEDS ANDREW'S YES (= APPROACH_HARDBRAKE_SPEED / steering's 8 wu "stationary" cutoff)
-- ALARM HEAT (Andrew, Nov 18).  While we hold an alarm-mode defend_pill goal
-- for pill D and enemy tank E is at D, heat a friendly pill with the
-- attack_tank heat volley (attack.lua defend_heat_steer; same rules as
-- ATTACK_TANK_HEAT_*: our gun range, LOS, MIN_HP / CAP_MODE hp cap,
-- MAX_FRAC anger, RETRY / MAX_MISSES / MAX_TICKS).
--   ENGAGED = an enemy hit on D in DEFEND_ALARM_WINDOW_TICKS, or a hostile
--   (enemy tank) shell within HEAT_ALLY_SHELL_RADIUS of D this tick.
--   Engaged: never D; only a neighbour pill with E inside PILL_FIRE_RANGE.
--   Not engaged: D or a neighbour; with an enemy tank within
--   DEFEND_HEAT_NEAR_ENEMY_TILES of the pill, the volley is at most
--   DEFEND_HEAT_NEAR_ENEMY_MAX_SHOTS shells (min with the hp cap).
-- Pick: closest to E, then more shots, then lower id.  The volley starts
-- only on a pill in our gun range now (no detour).  Our own heat hits do not
-- count as alarm hits (perception.lua, HEAT_SELF_STAMP_TICKS).
-- KEEL / MAST: false.  The two numeric knobs need no keel / mast entry: the
-- master is off there, so they are never read.
-- Hysteresis for the stay spot (Andrew 2026-12-10).  Once a defend_pill
-- goal has been inside DEFEND_ARRIVE_RADIUS of its pill, the tank may roam
-- out to this euclidean distance with no pull-back (from=roam).  Beyond it,
-- the nav target is again the nearest safe square inside
-- DEFEND_ARRIVE_RADIUS (from=out).  Also the search radius for a new spot
-- when we are hit on the current one (why=under_fire).  Unused when
-- DEFEND_STAY_SPOT is off (KEEL / MAST).
M.DEFEND_STAY_ROAM_RADIUS = 12
-- ALARM LGM (Andrew, 2026-12-04).  A hostile LGM seen THIS TICK within
-- DEFEND_ALARM_LGM_TILES of the pill satisfies condition 1 when no hostile
-- tank is visible inside DEFEND_ALARM_ENEMY_TILES.  Real game: the enemy tank
-- sat 8.5 tiles out but outside every view we had; only its LGM was visible,
-- 2.2 tiles from our pill, building an enemy pill there.
--   * A hostile tank inside the 11 ring: this rule does nothing (the old
--     conditions and the old 100 / -10 per hit / 50 cost).
--   * LGM only: the LGM itself is condition 2.  Base cost is
--     DEFEND_ALARM_LGM_BUILD_COST when a NEW enemy wall or pill appeared
--     within DEFEND_ALARM_LGM_TILES of the pill inside DEFEND_ALARM_WINDOW_TICKS,
--     else DEFEND_ALARM_LGM_COST.  Enemy hits still take
--     DEFEND_ALARM_HIT_DISCOUNT each off that base, floor DEFEND_ALARM_MIN_COST.
--   * Conditions 3 and 4 apply unchanged.
-- The hostile LGM also opens the build watch (perception.lua), so a wall or
-- pill that LGM puts down counts as new.  The watch then sweeps a disc of
-- max(DEFEND_ALARM_BUILD_RADIUS, DEFEND_ALARM_LGM_TILES); condition 2b still
-- counts only builds inside DEFEND_ALARM_BUILD_RADIUS.
-- KEEL / MAST: false.
M.DEFEND_ALARM_LGM            = true  -- Andrew, 2026-12-04
M.DEFEND_ALARM_LGM_TILES      = 5     -- euclidean tiles, hostile LGM -> pill (Andrew, 2026-12-04)
M.DEFEND_ALARM_LGM_COST       = 160   -- LGM-only alarm, nothing new built (Andrew, 2026-12-04)
M.DEFEND_ALARM_LGM_BUILD_COST = 120   -- LGM-only alarm, new enemy wall/pill within LGM_TILES (Andrew, 2026-12-04)
M.DEFEND_ALARM_HEAT                = true
M.DEFEND_HEAT_NEAR_ENEMY_TILES     = 9   -- euclidean tiles, enemy tank -> heated pill (Andrew, 2026-11-18)
M.DEFEND_HEAT_NEAR_ENEMY_MAX_SHOTS = 2   -- volley cap while an enemy is that close (Andrew, 2026-11-18)
M.HEAT_REQUIRE_ENEMY_RANGE   = 10    -- heat only with a hostile tank VISIBLE within this
                                     -- euclidean range of the pill (and not actively
                                     -- shelling it ??? taking_damage blocks first).
                                     -- Loses to attack_tank (~11) and close repair (<100);
                                     -- beats explore (500) when nothing else is pressing.
M.HEAT_PILL_SHOTS            = 3     -- shells per heat sequence
M.HEAT_PILL_MIN_HP           = 6     -- don't shave a pill that can't spare the HP
M.HEAT_PILL_MAX_ANGER        = 0.4   -- already hot -> more shells add nothing (3 hits saturate)
M.HEAT_SELF_STAMP_TICKS      = 150   -- world.lua skips the under_attack stamp this long after our
                                     -- own heat shot / an all-friendly shell watch stamp (covers
                                     -- shell flight) ??? tickling must not read as an enemy siege
M.HEAT_ALLY_SHELL_RADIUS     = 2     -- perception's shell watch: shells within this of a team pill
                                     -- count as "about to hit it"; ALL friendly-labeled -> ally
                                     -- heating (suppress alarm), ANY hostile/neutral -> real attack
M.HEAT_SEQUENCE_TICKS        = 150   -- estimated heat volley length: aim + 3 reload cycles + flight
M.HEAT_REPAIR_OVERLAP_MARGIN = 100   -- safety margin on the timed ally-repair overlap check: block
                                     -- heating only when their repair ETA lands within
                                     -- HEAT_SEQUENCE_TICKS + this of now
-- Enemy-near repair hold: OFF by default. When the pool has committed to
-- repair_pill, the LGM goes ??? holding him in the tank while the pill dies
-- (then getting stuck-blocked for waiting) defends nothing. Flip on to
-- restore the old "never walk the LGM toward a seen enemy" caution.
M.REPAIR_HOLD_ENEMY_NEAR_ENABLED = false
M.REPAIR_HOLD_ENEMY_NEAR_TICKS = 400 -- hold the repair LGM dispatch while a hostile tank was seen
                                     -- near the pill this recently (~8 s) ??? don't walk the little
                                     -- guy into a live fight; the pool's contested x3 already
                                     -- de-prioritizes the trip itself
-- Under-fire repair hold: ON. This is the interlock the enemy-near hold above
-- was reaching for and got wrong. "A hostile was seen somewhere near this pill
-- in the last 8 s" is not a reason to keep the little guy in the tank -- it is
-- true for most of a real game and it is why the flag above had to be turned
-- off. "A shell landed on this pill less than REPAIR_QUIET_TICKS ago" is: the
-- LGM walks at 1 tile/~13 ticks and dies to a single hit, so sending him while
-- the volley is still landing simply loses him. The moment the hits stop, he
-- goes. Set false to dispatch regardless (the pre-2026-09-02 behaviour).
M.REPAIR_HOLD_UNDER_FIRE_ENABLED = true

-- LGM repair-dispatch RANGE. These were four bare locals inside
-- builder.decide (DANGER_LOW/HIGH, DIST_BASE/DIST_DANGEROUS); they are
-- constants now because a second caller needs to read the same numbers.
-- The cap is danger-blended: insist the tank be within DIST_BASE tiles of the
-- pill while nothing is shooting at us, widening toward DIST_DANGEROUS as the
-- tank's own local threat climbs from DANGER_LOW to DANGER_HIGH ("get as close
-- as we can while it is safe", re-evaluated every tick).
--
-- The second caller is defend_pill_score's REPAIR handoff: a defend win that
-- means "fix this pill" must not steer the tank AT the pill tile (a live pill
-- is impassable), so it drives to its hold tile instead -- but only when that
-- tile is inside the UNSCALED DIST_BASE cap, or the LGM could never be
-- dispatched from where we parked and the tank would sit there forever.
M.REPAIR_DISPATCH_DIST_BASE      = 5    -- tiles, calm
M.REPAIR_DISPATCH_DIST_DANGEROUS = 12   -- tiles, at DANGER_HIGH
M.REPAIR_DISPATCH_DANGER_LOW     = 50   -- threat_at_tank where the widening starts
M.REPAIR_DISPATCH_DANGER_HIGH    = 150  -- ...and where it is fully widened

-- REPAIR STANDOFF (2026-11-03). With a repair_pill goal the tank drives to a
-- STANDOFF square, not to the pill, and sends the builder from there
-- (repair_standoff.lua has the full rule). A square is safe from a hostile or
-- neutral pill when it is at least pill range (PILLBOX_RANGE_WU / 256, 8
-- tiles) + REPAIR_STANDOFF_MARGIN_TILES from that pill, or (with
-- REPAIR_STANDOFF_WALL_COVER) when the pill is not heated
-- (anger <= REPAIR_STANDOFF_HEATED_ANGER) and a wall stops every shell line
-- from it to the tank body. The standoff is the safe square nearest the pill
-- within REPAIR_DISPATCH_DIST_DANGEROUS whose builder walk is within
-- REPAIR_STANDOFF_MAX_WALK_TICKS and whose tank route enters no unsafe
-- square. None: the tank pushes in as before. Seen in debug session
-- 20261103_192602 part 2, player 2: the tank parked one square from the pill
-- inside the range of two neutral pills, their misses kept the under-fire
-- hold on and the repair never went out. Log line: REPAIR_STANDOFF.
-- KEEL false (the tank drove to the pill square).
M.REPAIR_STANDOFF_ENABLED        = true
M.REPAIR_STANDOFF_MARGIN_TILES   = 1.0   -- tiles past pill range
M.REPAIR_STANDOFF_MAX_WALK_TICKS = 400   -- builder walk sim, standoff -> pill
M.REPAIR_STANDOFF_WALL_COVER     = true  -- a wall-covered square is safe
M.REPAIR_STANDOFF_HEATED_ANGER   = 0.34  -- above this anger, walls do not count

-- Strategy / game phase detection
M.OPENING_MIN_TICKS       = 500    -- ~10 seconds minimum opening phase
M.OPENING_UNREACHABLE_GRACE_TICKS = 1500  -- ~30s: only AFTER this do we drop genuinely-unreachable (INF dijkstra cost) neutral bases from the opening-exit count. Before it, the cold-start dijkstra surface hasn't expanded and bases legitimately aren't reached yet, so every neutral still counts (don't disrupt the early land-grab).
M.OPENING_BASE_RESCORE_TILES = 10  -- opening phase: one tick before every replan, force a strict-A* rescore of every base within this many tiles of the tank (the incremental base eval is dijkstra-only, so nearby bases sit at INF during the cold-start until the surface reaches them). Makes them selectable at the imminent replan.
M.PHASE_HYSTERESIS_TICKS  = 100    -- ~2 seconds of consistent signal before switching
M.ENDGAME_PILL_RATIO      = 0.70   -- >70% of pills = endgame
M.ENDGAME_BASE_RATIO      = 0.80   -- >80% of bases = endgame
M.FRONT_LINE_INTERVAL     = 50     -- recompute front line every ~1 second

-- How far (tiles, Manhattan tank???goal) the phase-weight bias fades to neutral
-- (1.0), PER goal type. The phase preference is a LOCAL strategy ??? full weight at
-- the tank, lerping to 1.0 by this distance. Big = the bias reaches far (we'll
-- travel for it); small = only nearby goals feel it. Per-pool so e.g. opening
-- capture_base reaches across the map (bases are the priority) while a far
-- capture_pill stops pulling us off course. `default` covers any pool not listed.
M.PHASE_WEIGHT_DIST_FALLOFF = {
  default      = 40,
  capture_base = 90,   -- bases are the opening priority ??? chase them far
  capture_pill = 18,   -- don't cross the map for a dead pill
  attack_pill  = 30,
}

-- Phase-dependent goal cost multipliers.
-- < 1.0 = cheaper (more attractive), > 1.0 = more expensive (less attractive).
-- Keys must match the pool_name strings used in goals.lua.
M.PHASE_WEIGHTS = {
  opening = {
    capture_base     = 0.3,
    capture_pill     = 0.5,
    repair_pill      = 2.0,
    attack_pill      = 3.0,
    attack_base      = 2.0,
    place_strategic  = 3.0,
    defend_pill      = 2.0,
  },
  middle = {
    capture_base     = 1.0,
    capture_pill     = 1.0,
    repair_pill      = 0.8,
    attack_pill      = 0.6,
    attack_base      = 1.2,
    place_strategic  = 0.7,
    defend_pill      = 0.5,
  },
  -- endgame_winning + endgame_losing: ALL pools held at 1.0 for now
  -- while we tune the rest of the pipeline.  Real endgame weights to
  -- be reintroduced once mid-game cost balance is settled.
  endgame_winning = {
    capture_base     = 1.0,
    capture_pill     = 1.0,
    repair_pill      = 1.0,
    attack_pill      = 1.0,
    attack_base      = 1.0,
    place_strategic  = 1.0,
    defend_pill      = 1.0,
  },
  endgame_losing = {
    capture_base     = 1.0,
    capture_pill     = 1.0,
    repair_pill      = 1.0,
    attack_pill      = 1.0,
    attack_base      = 1.0,
    place_strategic  = 1.0,
    defend_pill      = 1.0,
  },
}

-- Forward world simulation (cworldsim)
M.WSIM_ENABLED             = true   -- enable forward sim for goal evaluation
M.WSIM_MAX_TICKS           = 300    -- max ticks to simulate per path
M.WSIM_DAMAGE_COST_WEIGHT  = 10     -- cost per point of predicted armor damage
M.WSIM_KILL_REJECT         = true   -- hard-reject goals where sim predicts death
M.WSIM_KILL_PERSIST_TICKS  = 50     -- ~1s: keep a KILL verdict on a goal (kind@tile) for this long so it stays rejected on ticks where wsim is capped/disabled ??? stops the bot flapping back onto a lethal goal before refuel/hysteresis take over
M.WSIM_KILL_REJECT_OPENING = false  -- enforce the death-reject in the opening phase too. Default false: opening is the critical land-grab window ??? dying to grab a base is an acceptable trade, so we don't let wsim veto an attempt.

-- Fresh-kill "sweep the pill you killed" incentive. When WE kill a pill
-- (our attack_pill target dies), keep its capture attractive for a window by
-- DAMPING the world-sim pill-fire danger penalty on that capture ??? so a
-- neighbouring pill's predicted shots don't scare us off finishing the sweep
-- and handing the enemy a free rebuild. The wsim KILL (predicted-death) reject
-- is NOT damped, so it still won't suicide into the fire.
M.SWEEP_KILL_WINDOW        = 300    -- ticks (~6s) the sweep incentive lasts after our kill
M.SWEEP_KILL_WSIM_MULT     = 0.3    -- damp the wsim danger penalty to this fraction during the window
M.WSIM_OPENING_ENABLED     = false  -- run wsim AT ALL during the opening phase. Default false: same reasoning ??? taking bases early is so important that we'd rather be reckless and risk dying than have wsim's damage-cost shaping pull us off an opportunity.
M.WSIM_LGM_DEATH_PENALTY   = 200    -- extra cost if sim predicts LGM will die
-- World sim fixes (Nov 21, Andrew's values). cworldsim.snapshot pushes them
-- to the C sim with wsim_set_fixes (an older exe without it keeps the old
-- model). KEEL, MAST and R221 keep the old model.
-- WSIM_DRIVE_WHILE_SLIDING (E): true = our tank keeps driving along its
-- path while a shell push moves it, as in the game (tank.c drives, then
-- adds the push), and the push is the game's WinBolo push: tank_slide_step
-- (32 WU) along the shell angle, then each tick the magnitude loses
-- (magnitude >> tank_bump_decay_shift) + 1. false = the old 26 WU x 0.80
-- slide, and no driving until it stops.
M.WSIM_DRIVE_WHILE_SLIDING = true
-- WSIM_HIT_FULL_DIST / WSIM_HIT_FAR_FRAC (A): a pill hit on a moving tank
-- d squares away does full shell damage up to FULL_DIST squares, then
-- shell_damage x (1 - (1 - FAR_FRAC) x (d - FULL_DIST) / (range - FULL_DIST)),
-- range = pill range in squares (8), rounded half up. Damage 5 gives
-- 5,5,4,4,3,3,2 at 2..8 squares. Both 0 = the old 1 - dist/range discount
-- (at least 1 inside half range). A parked tank takes full damage either way.
M.WSIM_HIT_FULL_DIST = 2  -- Andrew, 2026-11-21
M.WSIM_HIT_FAR_FRAC  = 0.4  -- Andrew, 2026-11-21
-- WSIM_PILL_COOLDOWN_STEP (2026-12-06, G4): the C world sim's calm-down of
-- a pill. The engine adds 1 to the pill's speed (its reload) when the
-- cooldown runs out, and starts a new cooldown of pill_cooldown_ticks while
-- speed < pill_attack_ticks (pillbox.c:744-751, 988-993). The old sim
-- doubled the speed once and stopped (brain_worldsim.c:839-846), so a pill
-- calmed far too fast. true = the engine rule (wsim_set_fixes field
-- pill_cooldown_step; an older exe ignores it). false = the old doubling.
-- KEEL / MAST: false.
M.WSIM_PILL_COOLDOWN_STEP = true
-- WSIM_CAPTURE_EXIT_MAX (C): capture_pill sims (the goal pool sim and the
-- CAPTURE_ROUTE sim) drive ON to the pill square (the pickup is instant,
-- no dwell), then back along the incoming path, at most this many squares
-- and never past the path start. The C sim ends that exit leg as soon as
-- the tank is out of pill range of every pill that fired at it in the run
-- (at once when none did). A death on the exit leg is still a KILL.
-- 0 = the old sim (the goal pool to the pill square, CAPTURE_ROUTE to the
-- square next to it, no exit leg).
M.WSIM_CAPTURE_EXIT_MAX = 10  -- Andrew, 2026-11-21
-- WSIM_CAPTURE_EXIT_DMG_WEIGHT: exit leg damage costs this share of
-- WSIM_DAMAGE_COST_WEIGHT in the goal pool:
--   extra = (damage - exit_damage) x W + exit_damage x W x this.
M.WSIM_CAPTURE_EXIT_DMG_WEIGHT = 0.5  -- Andrew, 2026-11-21

-- Dwell: how long the tank has to STAND STILL at the destination once it
-- gets there. The sim keeps running for this many ticks after arrival, with
-- the tank parked and taking full (undiscounted) shell damage ??? that window
-- is where a bot that drives up next to a hostile pillbox actually dies, and
-- before this existed the sim stopped dead on arrival and never priced it.
--
-- For a pill placement the dwell is the LGM round trip: walk out to the drop
-- spot, build, walk back. LGM walk speed on grass is MAN_SPEED = 16 WU/tick
-- over a 256 WU tile = 16 ticks/tile (forest is 2x slower, swamp/crater/
-- rubble 4x ??? we deliberately assume grass rather than simulating terrain).
-- LGM_BUILD_TIME is 20 ticks (lgm.h:79). So:
--   dwell = 2 * tiles * WSIM_DWELL_TICKS_PER_TILE + WSIM_DWELL_BUILD_TICKS
-- ~340 ticks for 10 tiles, ~500 for 15.
M.WSIM_DWELL_TICKS_PER_TILE = 16    -- LGM walk ticks per tile on grass
M.WSIM_DWELL_BUILD_TICKS    = 20    -- LGM_BUILD_TIME
-- Floor: even placing under our own tracks, the LGM has to step off the
-- tank, build and step back ??? roughly a 2-tile round trip plus the build.
M.WSIM_DWELL_MIN_TICKS      = 80
-- Ceiling: past this the prediction is guesswork anyway, and every dwell
-- tick is sim time inside the brain's per-tick budget.
M.WSIM_DWELL_MAX_TICKS      = 600
-- Tick budget for placement goals specifically. WSIM_MAX_TICKS (300) at
-- ~21 sim-ticks/tile only reaches ~14 tiles, so a 15-tile drive was being
-- cut off before the dangerous part ??? and now the dwell has to fit after it
-- too. 15 tiles (~315 ticks) + a 500-tick dwell needs ~815; 1000 leaves room.
-- The sim is cooperatively abortable, so overrunning degrades to a
-- `truncated` result rather than blowing the tick budget.
M.WSIM_PLACE_MAX_TICKS      = 1000

-- Flat cost added when a sim run comes back `truncated` -- it ran out of
-- ticks instead of reaching a natural end (arrival, or death). Truncation
-- means UNKNOWN, and without this the pool reads the low damage number off
-- the simulated prefix as evidence the trip is SAFE, which is backwards: the
-- part that was never simulated is the far end of the route, which is
-- exactly where a bot driving into a defended area gets killed.
--
-- Sized deliberately small. A truncated run is unknown, not lethal, and
-- over-pricing it would push the bot off long-but-fine routes. At
-- WSIM_DAMAGE_COST_WEIGHT = 10 this is 2.5 armour points -- about half a
-- shell hit of caution. Enough to lose a tie against an equivalent route
-- that was simulated all the way through; nowhere near WSIM_LGM_DEATH_PENALTY
-- (200) and nothing like the +99999 kill reject.
M.WSIM_TRUNCATED_COST       = 25

-- =========================================================================
-- BRAIN_CAPACITY_LEVELS[1..10]: 1=10%, 10=100%. Levers per tier:
--   dij_short  : SHORT-slate nodes/tick (default 500). Powers steering nav.
--   dij_long   : LONG-slate nodes/tick (default ~560 from 70k/125 ticks).
--   scan_step  : eval_pill_difficulty step in degrees (5/10/20/45).
--   pp_spread  : plan_position scan spread over N ticks. 1=do all 72
--                angles in one tick (best). N=spread across N ticks
--                (~72/N angles per tick). At tier 1 (spread=50) the
--                full 72-angle sweep completes in ~1 s. No resolution
--                loss ??? always 5?? / 72 angles regardless of tier.
--   ttl_mult   : multiplier on pool-6 diff_cache distance-tier TTLs.
--   eval_iv    : ticks between step_eval_queue pops (1=every tick).
--   wsim       : sims top-N of the merged ~9-entry pool[]. nil=all, false=skip.
--   place_r    : caps STRATEGIC_PLACE_SEARCH_RADIUS for the pool-8 placement
--                scan. 12 at every tier (PLACE_R_FLAT; Andrew Dec 4: 2,
--                Andrew Dec 6: "change place_r to 12 for helm").
--                Before: 12 at the top tiers, down to 2 under CPU load.
--   tank_step  : eval_attack_tank standoff scan step in degrees (default 5).
--   dbl_cache / dbl_evals / dbl_spread / dbl_split :
--                PT2_DBL_CACHE_TICKS, PT2_DBL_EVALS_PER_TICK,
--                PT2_DBL_SPREAD_TICKS and PT2_DBL_SPLIT_MAX_TICKS for
--                this tier (pt2_dbl.lua). Andrew's values (Nov 18): cache
--                250 and 1 run per tick at every tier; spread 5 (tier 10)
--                up to 25 (tier 1); cap = 2 x spread.
--   pt2_angle_step : the pill take v2 standoff angle step in degrees for
--                this tier (PT2_TIER_STRIDE; else PT2_ANGLE_STEP_DEG).
--                Andrew's tier 9 rule (Nov 30): tier 10 = 1 (every point),
--                tier 9 and lower = 2 (every second point).
--   pt2_eval   : the pill take evaluator of this tier, "v2" or "old"; it
--                wins over PT2_EVALUATOR when PT2_EVAL_BY_TIER is on
--                (pt2_eval.lua). Andrew approved Nov 23: tiers
--                10-7 "v2", 6 and below "old" (old is cheaper: bench median
--                old Lua 10.9 ms, v2 Lua 15.5 ms, old C 0.43 ms).
--   sb_positions / sb_step : shield-blocker ring scan density.
--                positions ?? step ??? angular coverage. Tier 10 keeps the
--                legacy 28 ?? 0.5?? (~??7??) sweep. Lower tiers drop to
--                fewer positions across a proportionally wider step so
--                coverage stays similar but per-scan cost drops.
--   bo_resim_iv : ticks between the builder-out re-sims for this tier
--                (BUILDER_SIM_TANK_MOVE; else BUILDER_OUT_RESIM_EVERY).
--                Andrew Dec 11: 5 (0.1 s) at every tier, with
--                BUILDER_OUT_DODGE ("every 5 ticks a 2 s forward sim").
--                With BUILDER_OUT_DODGE off the row is not used:
--                BUILDER_OUT_RESIM_EVERY (50) runs.
-- =========================================================================
M.BRAIN_CAPACITY_LEVELS = {
  [10] = { dij_short=500, dij_long=560, scan_step=5,  pp_spread=1,  ttl_mult=1.0, eval_iv=1, wsim=nil,   place_r=12, tank_step=5,  sb_positions=28, sb_step=0.5, dbl_cache=250, dbl_evals=1, dbl_spread=5, dbl_split=10, pt2_eval="v2", pt2_angle_step=1, bo_resim_iv=5 },
  [9]  = { dij_short=500, dij_long=450, scan_step=5,  pp_spread=6,  ttl_mult=1.0, eval_iv=1, wsim=nil,   place_r=12, tank_step=5,  sb_positions=28, sb_step=0.5, dbl_cache=250, dbl_evals=1, dbl_spread=6, dbl_split=12, pt2_eval="v2", pt2_angle_step=2, bo_resim_iv=5 },
  [8]  = { dij_short=450, dij_long=350, scan_step=10, pp_spread=12, ttl_mult=1.1, eval_iv=1, wsim=5,     place_r=12, tank_step=10, sb_positions=28, sb_step=0.5, dbl_cache=250, dbl_evals=1, dbl_spread=7, dbl_split=14, pt2_eval="v2", pt2_angle_step=2, bo_resim_iv=5 },
  [7]  = { dij_short=400, dij_long=275, scan_step=10, pp_spread=17, ttl_mult=1.3, eval_iv=1, wsim=5,     place_r=12, tank_step=10, sb_positions=28, sb_step=0.5, dbl_cache=250, dbl_evals=1, dbl_spread=8, dbl_split=16, pt2_eval="v2", pt2_angle_step=2, bo_resim_iv=5 },
  [6]  = { dij_short=400, dij_long=200, scan_step=20, pp_spread=22, ttl_mult=1.5, eval_iv=2, wsim=3,     place_r=12, tank_step=10, sb_positions=28, sb_step=0.5, dbl_cache=250, dbl_evals=1, dbl_spread=10, dbl_split=20, pt2_eval="old", pt2_angle_step=2, bo_resim_iv=5 },
  [5]  = { dij_short=400, dij_long=150, scan_step=20, pp_spread=28, ttl_mult=1.7, eval_iv=2, wsim=3,     place_r=12, tank_step=20, sb_positions=28, sb_step=0.5, dbl_cache=250, dbl_evals=1, dbl_spread=12, dbl_split=24, pt2_eval="old", pt2_angle_step=2, bo_resim_iv=5 },
  [4]  = { dij_short=400, dij_long=100, scan_step=20, pp_spread=33, ttl_mult=2.0, eval_iv=3, wsim=1,     place_r=12, tank_step=20, sb_positions=28, sb_step=0.5, dbl_cache=250, dbl_evals=1, dbl_spread=14, dbl_split=28, pt2_eval="old", pt2_angle_step=2, bo_resim_iv=5 },
  [3]  = { dij_short=400, dij_long=75,  scan_step=45, pp_spread=39, ttl_mult=2.5, eval_iv=3, wsim=1,     place_r=12, tank_step=45, sb_positions=28, sb_step=0.5, dbl_cache=250, dbl_evals=1, dbl_spread=16, dbl_split=32, pt2_eval="old", pt2_angle_step=2, bo_resim_iv=5 },
  [2]  = { dij_short=400, dij_long=50,  scan_step=45, pp_spread=44, ttl_mult=3.0, eval_iv=4, wsim=false, place_r=12, tank_step=45, sb_positions=28, sb_step=0.5, dbl_cache=250, dbl_evals=1, dbl_spread=20, dbl_split=40, pt2_eval="old", pt2_angle_step=2, bo_resim_iv=5 },
  [1]  = { dij_short=400, dij_long=25,  scan_step=45, pp_spread=50, ttl_mult=4.0, eval_iv=5, wsim=false, place_r=12, tank_step=45, sb_positions=28, sb_step=0.5, dbl_cache=250, dbl_evals=1, dbl_spread=25, dbl_split=50, pt2_eval="old", pt2_angle_step=2, bo_resim_iv=5 },
}

-- PLACE_R_FLAT (Dec 4, Andrew's yes): the pool-8 placement scan radius is
-- the same at every tier (the rows above): 2 from Dec 4, 12 from Dec 6
-- (Andrew: "change place_r to 12 for helm"). Bench: DH-Oil Rig Corners 2v2,
-- 400 games, place_r 2 vs 12 won 240-157-3 (60%, p about 0.00003); Bob's
-- Country Bunker agreed (54-41). false: the old per-tier radius in
-- PLACE_R_OLD_ROWS (MAST: 2.2.1 had 12 at tiers 10 and 9, down to 2 at tier
-- 1). A BENCH_ROW_OVERRIDE that sets place_r still wins over the old rows.
M.PLACE_R_FLAT = true
M.PLACE_R_OLD_ROWS = { [10]=12, [9]=12, [8]=11, [7]=10, [6]=8, [5]=5, [4]=5, [3]=4, [2]=3, [1]=2 }

-- BENCH_ROW_OVERRIDE: TEST ONLY. A bench changes single fields of the tier
-- row above for chosen players only (bench_row.lua has the rules). "" = off.
-- Format, no ',' ';' or spaces: p<N>[+<N>...]:<field>=<value>[:...], e.g.
--   p2+3:pp_spread=50:eval_iv=5      p2+3:capture_route=off
-- <N> = 0-based player number. wsim takes nil / false / a number, pt2_eval
-- "old" / "v2". capture_route=off turns the capture route probe off as if the
-- bot were below CAPTURE_ROUTE_MIN_TIER. The row is a copy; the table above
-- is never written. Pass it per bot: -bot-init "0-7=<path>[cfg=BENCH_ROW_OVERRIDE=...]".
M.BENCH_ROW_OVERRIDE = ""

-- Hard ceiling on the angles ONE advance_pill_eval_chunk call may sweep,
-- regardless of what pp_spread asks for. The chunk cursor only advances AFTER
-- evaluate_pill_difficulty returns, so a chunk too big to fit the per-tick
-- budget makes ZERO progress and re-runs identically every tick ??? a livelock.
-- Tier 10 (pp_spread=1) asked for all 72 angles (~9 ms) in one call; capped at
-- 12 it needs 6 ticks per sweep, which fits any budget the host hands out.
M.PP_ANGLES_PER_TICK_CAP    = 12
-- Escape hatch for a chunk that STILL can't fit (mirrors the shield-scan
-- blacklist): the budget kill unwinds the whole think, so kills are counted by
-- a marker written BEFORE the call. After this many kills at the same cursor,
-- the sweep is abandoned and the pill is held off the attack pool for
-- PP_BLACKLIST_TICKS so pick_goal doesn't instantly re-adopt the same take.
M.PP_CHUNK_KILL_TRIES       = 3
M.PP_CHUNK_ATTEMPT_TTL      = 250   -- ticks (~5 s): stale attempt markers are dropped, so isolated kills never accumulate into a blacklist
M.PP_BLACKLIST_TICKS        = 500   -- ticks (~10 s) the pill stays out of attack_pill / plan_position after its sweep is abandoned

-- ?????? Replan rate control ??????
-- A replan tick is the most expensive shape the brain runs (build/finalize
-- pools + pick_goal). Several urgent-replan triggers are LEVEL conditions
-- rather than edges, so they re-fire every tick for as long as the condition
-- holds; when base cost plus drift pushes such a tick past the per-bot budget
-- the bot budget-kills forever (the goal is re-selected identically each tick
-- and the only exit is completing a think). These bound how often the
-- level-ish triggers may pay for a full replan.
M.REPLAN_MIN_INTERVAL       = 5     -- ticks: floor between soft/level-triggered full replans (hard events bypass it)
M.ATK_PREEMPT_MIN_INTERVAL  = 10    -- ticks: floor between attack_pill "tank preempt" replans specifically
M.ATK_PREEMPT_NEAR_TILES    = 8     -- tiles: nearest enemy crossing INTO this radius counts as a change worth replanning for

-- ?????? Tick-budget kill catch-all ??????
-- Last-resort guard above the per-call blacklists (PP_* above, the shield
-- scan): those only count kills that land inside the one call they guard, and
-- a kill landing in the replan path touches neither. This one counts kills at
-- the granularity of the whole think, keyed on the goal shape that was running.
M.THINK_KILL_TRIES          = 5     -- consecutive budget-killed thinks in the same (kind,substate,target) before the goal is abandoned
M.THINK_KILL_TTL            = 50    -- ticks: a stale attempt marker is dropped, so isolated kills never accumulate
M.GOAL_BLACKLIST_TICKS      = 750   -- ticks (~15 s) the (kind,target) pair stays out of goal selection
M.REPLAN_LOG_MIN_TIER       = 3     -- capacity tier below which the per-candidate replan dumps (FINAL_SCORES / pool[] / gc:) are skipped

-- Tier control: per-tier ms history corroborates raise decisions; drops
-- are aggressive (multi-tier on bigger overruns + on host-killed ticks).
M.CAPACITY_EWMA_ALPHA       = 0.20  -- EWMA blend on think/target ratio AND per-tier ms.
M.CAPACITY_DROP_RATIO       = 1.20  -- drop 1 tier when smoothed ratio > 1.2.
M.CAPACITY_DROP_BIG_RATIO   = 1.50  -- drop 2 tiers when smoothed ratio > 1.5.
M.CAPACITY_RAISE_RATIO      = 0.70  -- raise 1 tier (with corroboration) when ratio < 0.7.
M.CAPACITY_RAISE_FREE_RATIO = 0.40  -- raise 1 tier (skip corroboration) when ratio < 0.4.
M.CAPACITY_KILLED_CUT       = 1     -- tiers to drop when wasKilled (host force-killed last tick). KEEL 3.
M.CAPACITY_KILLED_COST_MULT = 1.5   -- a killed tick reports lastThinkMs ??? the budget (the kill fires AT the cap), so both EWMAs would learn "we fit, barely" from a tick that did NOT fit ??? and the per-tier history then corroborates raising straight back into the kill. Charge a kill at least target ?? this instead.
M.CAPACITY_KILLED_AVOID     = 50    -- ticks to avoid a tier that just got killed at. KEEL 200.
-- 2026-11-06: one kill on its own does not cut tiers. Think cost is almost
-- the same at every tier, and most kills are a single slow tick (a replan
-- tick) that ends at 100-104% of the budget, so a cut on every kill only
-- sends the bot down to tier 1 for no saving. A kill cuts tiers (and marks
-- the tier for CAPACITY_KILLED_AVOID) only when it is at least the
-- CAPACITY_KILL_STREAK_N-th kill inside the last CAPACITY_KILL_STREAK_WINDOW
-- ticks, counting this one. Every kill still feeds the inflated cost
-- (CAPACITY_KILLED_COST_MULT) into both EWMAs, so a bot that is really too
-- slow still drops through the ratio test. KEEL 1: every kill cuts.
M.CAPACITY_KILL_STREAK_N      = 2
M.CAPACITY_KILL_STREAK_WINDOW = 100   -- ticks
-- CAPACITY_KILL_CUT_FLOOR (Nov 30, overnight v2 capacity step 4b; inside
-- Andrew's approved tier 9 rule): a kill streak cuts the tier no lower than
-- this, and a tier at or below it is not marked killed. A tier already below
-- it is held on a kill, never raised. The ratio rule (> 1.2 / > 1.5) can still
-- go below it. 0 = off (cut to 1, mark every cut tier, as before). MAST 0.
M.CAPACITY_KILL_CUT_FLOOR     = 9
-- CAPACITY_HOST_TIER (Dec 1, approved by Andrew): one tier for every bot the
-- host runs. The host (bot_manager.c, in the DS and in the Bot Host program)
-- smooths the average of each bot's think ms over its target, and passes the
-- tier as brain.host_tier. The host tier drops at most 1 step per
-- CAPACITY_HOST_DROP_HOLD_S while the smoothed ratio is over
-- CAPACITY_DROP_RATIO. It rises 1 step only when the ratio is under
-- CAPACITY_RAISE_RATIO and no drop condition was seen for
-- CAPACITY_HOST_RAISE_HOLD_S. With CAPACITY_DROP_CHEAPER_ONLY the host also
-- drops only to a tier whose own smoothed ratio is at least
-- CAPACITY_DROP_CHEAPER_MIN lower; an untried lower tier is probed only from
-- tier 10 or after a step down that was cheaper, so a load that costs the
-- same at every tier stops after one probe. A brain passes these six values
-- to the host once (brain.host_drop_hold_s and the others).
-- One bot with a kill streak (CAPACITY_KILL_STREAK_N kills in
-- CAPACITY_KILL_STREAK_WINDOW) goes 1 tier under the host tier (never more,
-- and not under CAPACITY_KILL_CUT_FLOOR), and comes back to the host tier
-- when the streak window passes. false = the per-bot rule below (MAST).
-- A pinned tier (-brain-tier, -brain-tier-player, WINBOLO_BRAIN_TIER or the
-- BrainTest panel) wins over all of this, for the whole game.
M.CAPACITY_HOST_TIER          = true
M.CAPACITY_HOST_DROP_HOLD_S   = 1     -- seconds between two host tier drops
M.CAPACITY_HOST_RAISE_HOLD_S  = 10    -- seconds with no drop condition before a raise
-- Anti-bounce for the per-bot rule (Dec 1, approved by Andrew). Used when
-- CAPACITY_HOST_TIER is false; CAPACITY_DROP_CHEAPER_ONLY / _MIN also for the
-- host tier's drops and the kill-streak step under the host tier.
--   CAPACITY_RAISE_HOLD_S: after a drop, no raise for this many seconds.
--   CAPACITY_DROP_HOLD_S: after a raise, no ratio drop for this many
--     seconds. A kill streak cut can still drop.
--   CAPACITY_DROP_CHEAPER_ONLY: a ratio drop goes only to a tier whose own
--     ms history (state._tier_ms) is at least CAPACITY_DROP_CHEAPER_MIN
--     (a fraction) under the current tier's history. A tier with no history
--     yet counts as cheaper. If no lower tier is cheaper, the tier stays.
-- MAST: 0, 0, false (2.2.1 had no holds).
M.CAPACITY_RAISE_HOLD_S       = 5
M.CAPACITY_DROP_HOLD_S        = 2
M.CAPACITY_DROP_CHEAPER_ONLY  = true
M.CAPACITY_DROP_CHEAPER_MIN   = 0.05
M.CAPACITY_RAISE_HEADROOM   = 0.90  -- raise only if next-tier history < target * this.
M.CAPACITY_DEFAULT_TIER     = 10    -- start at full quality; throttle on observed pressure.
-- Test override: when non-nil, ignore brain.targetMs and pretend this is
-- the per-bot budget. Lets you force the throttle tiers to engage even
-- when the host has plenty of headroom. Set to 0.75 to drive the bot
-- into low tiers and verify the levers actually fire. nil = use host's
-- published targetMs (production behavior).
M.CAPACITY_FORCED_TARGET_MS = nil

-- ?????? Profiling lite (debug brain only) ???????????????????????????????????????????????????????????????????????????????????????????????????????????????
-- Fraction of the per-tick budget above which the debug brain's end-of-tick
-- NEAR_BUDGET line prints its stage breakdown (see init.lua "profiling
-- lite"). Only ever read from inside `if BRAIN_DEBUG_MODE` blocks, so opt/
-- never touches it ??? but the constants twins are kept byte-identical by
-- convention, hence the same line lives in opt/constants.lua.
M.PROFILE_LITE_NEAR_FRAC = 0.85

-- ?????? Squad coordination (Phase 1: pill blitz) ??????????????????????????????????????????????????????????????????????????????????????????
M.HARASSER_FRAC       = 0.0    -- fraction of the protocol-bot set that are harassers (floor).
                               -- 2026-09-07 (Andrew): "we do not have any harassers" -- 0.20 -> 0.0;
                               -- with FRAC and FRAC_MAX both 0, is_harasser designates nobody. KEEL 0.20.
-- Dynamic harasser ramp: once we hold a clear BASE advantage (base_strength past
-- HARASSER_BASE_THRESHOLD) AND aren't bleeding pills (pill strength at/above
-- HARASSER_PILL_FLOOR), raise the harasser fraction from HARASSER_FRAC up toward
-- HARASSER_FRAC_MAX ??? dominating bases while holding pills means we can spare more
-- bots to harass. Below the base threshold, or while losing a lot of pills, it
-- stays at the HARASSER_FRAC floor.
M.HARASSER_FRAC_MAX       = 0.0   -- harasser fraction ceiling at full base dominance (2026-09-07: 0.50 -> 0.0, no harassers; KEEL 0.50)
M.HARASSER_BASE_THRESHOLD = 0.60  -- base_strength (friendly/contested) where the ramp starts
M.HARASSER_PILL_FLOOR     = 0.40  -- min pill strength to allow ramping ("at least not losing a lot")
M.BASELINE_SQUAD_SIZE = 3      -- commanders = ceil(non-harasser count / this)
M.SQUAD_ALLY_MAX_AGE  = 1750   -- ticks; allies staler than this drop out of the protocol set

-- ?????? 2026-06-01 brainstorm features ??? ALL DEFAULT OFF (flip to test) ???????????????????????????
-- New behaviors land behind flags so the verified post-merge brain is
-- unchanged until each is enabled. See SQUAD_BRAINSTORM_DECISIONS_2026-06-01.md.
M.DYNAMIC_COMMANDERS   = true   -- R0: commander = whoever is mid hard-take (else current deterministic roles)
M.HARD_TAKE_MIN_HP     = 12     -- R0: pill HP at/above which a take is "hard" (spawns a squad/commander)
M.CIRCLE_REINFORCE_ENABLED = true  -- R3-exec: uncommitted bots reinforce nearest losing circle
M.CIRCLE_REINFORCE_TIMEOUT = 1500  -- R3: base ticks (~30s) to reach the safe tile; scaled by travel distance
M.UTIL_ACTIVE_PICKUP   = true   -- R1b: actively pick up a back pill to hit the util reserve target (STUB ??? no-op)
-- Harasser model: a harasser is just a normal GoalHunter bot whose attack_pill
-- cost is multiplied by this, biasing it AWAY from the (congested) pill economy
-- and toward bases / tank fights / defense via ordinary goal selection. The old
-- R4 base-stealer mission (HARASSER_TAKE_BASES / _REAR_PUSH / _MINE) was scrapped.
M.HARASSER_PILL_COST_MULT = 5.0
-- Harasser distance de-emphasis: every distance-tied cost term in a harasser's
-- combat goals (attack_pill travel, attack_tank / kill_lgm path_cost + LOS
-- per-tile + far-preempt) is multiplied by this, so harassers roam far to fight
-- instead of being pinned near home. 1.0 = no discount; lower = ranges farther.
M.HARASSER_TRAVEL_MULT = 0.2
-- ?????? Pillbox suiciders (map opt-in) ????????????????????????????????????????????????????????????????????????????????????????????????????????????????????????
-- On a map listed here the harasser slate is REPURPOSED: every bot the harasser
-- assignment would have flagged (same HARASSER_FRAC / dynamic-ramp machinery,
-- so this table changes WHICH role they get, never HOW MANY) becomes a
-- "pill_suicider" instead, and nobody on that map is a harasser. A suicider is
-- an ordinary GoalHunter bot with three differences:
--   * a goal-cost surcharge on everything EXCEPT hitting pills and refuelling
--     (PILL_SUICIDER_OTHER_MULT / _DEFEND_MULT below),
--   * it NEVER enters the defensive swerve (no dodging the pill it is taking ???
--     it charges straight in and keeps firing; the pill-DEAD "kill" swerve
--     still runs, that one is the capture/exit handoff, not a dodge),
--   * it never builds shield walls / blockers (forced non-PPT, shield.scan
--     skipped entirely ??? which also saves that scan's tick budget).
-- Everything else ??? squad membership, blitz calls/joins/standoff slots,
-- commanding a blitz ??? is unchanged.
-- KEY FORMAT: exactly what the engine reports as info.gameinfo.mapname, i.e.
-- the map file's BASENAME with no directory and no ".map" extension
-- (server_sim.c strips both), e.g. "data/maps/Survival.map" -> "Survival".
M.PILL_SUICIDER_MAPS = { ["Survival"] = true }
-- A HUMAN TEAM-MATE CLOSE BY MAKES THE BOT A SUICIDER FOR THIS PILL.
--
-- The lobby docs promise it in one line: "Bots <= 7 tiles from a human will
-- suicide when attacking a pill (no wall blockers built, for brevity)". The
-- reason is what a person sees, not what the bot scores: building a wall
-- shield takes trees, a gather detour and a slow shielded creep, and a human
-- standing next to the bot is watching it do nothing for half a minute. Close
-- to a person the bot goes straight in.
--
-- WHAT THE DISTANCE DOES ON ITS OWN is exactly what state.is_pill_suicider
-- already does to a take: it forces _is_ppt off, so the shield scan, the
-- gather_trees pre-flight and the build_walls substate are all skipped and
-- the take runs down the plain standoff/charge path. On its own it does NOT
-- make the bot a suicider anywhere else -- no goal-cost surcharge, no armour
-- check waived, no swerve change -- because the promise is about blockers,
-- not about the bot's life.
--
-- That wall skip applies to an ORDERED attack and one the bot chose itself,
-- because the decision point is shared (attack.update_attack_substate).
--
-- Chebyshev tiles from the BOT's own tank, measured against allied tanks the
-- bot can SEE (util.human_ally_near). 0 turns off the wall skip and the run
-- below.
M.ORDER_HUMAN_NEAR_SUICIDE_TILES = 7   -- keel 0 (off)
-- 2026-09-24: for an ORDERED attack only, the human-near rule also starts the
-- FULL ping suicide run (orders.human_near_suicide): no refuel, no shell or
-- armour checks, stay on the pill until the tank or the pill dies.  "Ordered"
-- means the bot holds an attack_pill order (o.held) on that same pill; an
-- attack_pill goal the bot chose for itself gets only the wall skip above.
-- Needs PING_SUICIDE_ENABLED and ORDER_HUMAN_NEAR_SUICIDE_TILES > 0.  The
-- human is the run's sender, so a bare "cancel" from them ends it.
M.ORDER_HUMAN_NEAR_SUICIDE_RUN = true   -- keel false
-- 2026-10-02 (Andrew): being near is not enough for the RUN.  The suicide
-- run above starts only for a human team-mate within the same tiles who is
-- SHOOTING AT THE PILL.  The 7-tile check itself is unchanged, and a human
-- who is near but not shooting still gets the wall skip (attack.lua, no
-- walls, no tree gather; HUMAN_NEAR_BLITZ_CAP below caps the blitz wait).
-- "Shooting" means: within the last ORDER_HUMAN_SHOOTING_WINDOW_TICKS brain
-- ticks (50 = 1 s) a shell FIRED BY THAT HUMAN (the engine gives every
-- shell's owner) was within ORDER_HUMAN_SHOT_NEAR_TILES of the pill centre,
-- or flying on a line that passes within ORDER_HUMAN_SHOT_LINE_TILES of it
-- (exact shell angle, inside the shell's flight left).  The pill losing
-- armour is not read (the bot's own hits would count).
-- orders.note_human_shooting keeps the record (per human, for the bot's
-- attack_pill target); orders.human_near_suicide reads it.
M.ORDER_HUMAN_NEAR_NEEDS_SHOOTING   = true  -- keel false (near is enough)
M.ORDER_HUMAN_SHOOTING_WINDOW_TICKS = 150   -- keel 150 (moot; NEEDS_SHOOTING off)
M.ORDER_HUMAN_SHOT_NEAR_TILES       = 1.5   -- keel 1.5 (moot)
M.ORDER_HUMAN_SHOT_LINE_TILES       = 1.0   -- keel 1.0 (moot)
-- 2026-10-02: a line reading does not count when an enemy tank in view sits
-- on the shell's line (within ORDER_HUMAN_SHOT_LINE_TILES) before the pill:
-- the human is shooting at the tank.  Near readings are not filtered.
M.ORDER_HUMAN_SHOT_SKIP_TANK_ON_LINE = true -- keel false
-- 2026-10-02 (Andrew): a human team-mate within ORDER_HUMAN_NEAR_SUICIDE_TILES
-- (the wall-skip case, goal._human_near) and the take is a blitz: the bot
-- waits at most HUMAN_ATTACK_BLITZ_WAIT_MAX_S seconds at its spot, commander
-- (GO) and soldier (goes without the GO) alike.  A commander with no soldier
-- at all goes the moment it reaches its spot, blitz-only or not.
M.HUMAN_NEAR_BLITZ_CAP              = true  -- keel false (no cap)
-- 2026-10-02 (Andrew): a blitz SOLDIER still driving to its setup point when
-- the commander charges (GO, or the commander's broadcast shows a firing
-- substate): as close to the pill as its setup point is, or closer
-- (Euclidean): it joins the charge now.  Further out: it drops the goal and
-- goal selection picks again.  If that hands the same pill back while the
-- charge still runs (an order on the pill, or the blitz row), the new goal
-- joins the charge at once, so there is no drop-and-repick loop.
M.BLITZ_SOLDIER_JOIN_CHARGE         = true  -- keel false (drive on to the setup point)
-- Suicider goal-cost surcharge. User's spec, verbatim: "instead of doing
-- attack_pill 0.33, do everything but refuel 3x cost" ??? plus the addendum
-- "defend_pill specifically is x6, not x3". Applied at ONE choke point
-- (goal_selection's pool loop in goals.lua), keyed on goal.kind, so every pool
-- is covered:
--
--   attack_pill                     x1  (EXEMPT ??? the one job)
--   refuel_at_base / flee_to_base   x1  (EXEMPT ??? the whole "refuel" GOAL_GROUP;
--                                        a suicider still keeps itself fuelled)
--   defend_pill                     x6  PILL_SUICIDER_DEFEND_MULT
--   capture_pill / place_pill_strategic / offensive_build / wait_for_lgm x1 (EXEMPT:
--     scooping and fielding the pills it kills IS the job; panic drops are
--     survival; and waiting for its own LGM must never lose to the x3)
--   everything else                 x3  PILL_SUICIDER_OTHER_MULT
--     (capture_base, repair_pill, attack_base, attack_tank, kill_lgm,
--      reposition, rescue_lgm, explore, ...)
--
-- attack_pill is exempted rather than tripled along with the rest because
-- tripling EVERY pool including attack_pill would leave all relative
-- preferences unchanged (a no-op); the intent the earlier 0.333 expressed is
-- attack_pill-favoured, and exempting it is the multiplicative equivalent.
-- Net: a suicider is unwilling to do anything but hit pills and stay fuelled.
M.PILL_SUICIDER_OTHER_MULT  = 3.0  -- x3 on every non-exempt goal kind
M.PILL_SUICIDER_DEFEND_MULT = 6.0  -- x6 on defend_pill specifically (parking on a pill is the LAST thing it should do)
-- Recruitment (slice 2): a soldier answers a nearby commander's pill take when
-- it's in a follow-the-call state and not too low on resources.
M.SQUAD_MIN_HELP_SHELLS  = 3   -- below this shells a soldier won't answer (hard decline)
-- Armour needed to OPEN/LEAD a blitz (be its commander). Joining has no armour
-- floor ??? a partner shares the fire ??? EXCEPT while carrying a pillbox (cautious
-- mode): then a joiner needs commander-level armour too, so it doesn't risk the
-- pill it's holding by diving in weak. Established leaders aren't demoted if
-- their armour later drops (avoids abandoning a take mid-flight).
M.SQUAD_COMMANDER_MIN_ARMOUR = 30
M.SQUAD_REFUEL_OK_ARMOUR = 25  -- a refueling soldier may answer only if already at/above this
M.SQUAD_REFUEL_OK_SHELLS = 10  -- ...and this (i.e. it was topping off, not desperate)
M.SQUAD_HELP_RANGE       = 30  -- tiles; only answer a commander whose pill is within this
M.SQUAD_CMD_RACE_TOL     = 3   -- ticks; two blitz calls on one pill opened within this of each other count as a same-tick race (broken by lower player id); otherwise first-to-the-take keeps command
M.SQUAD_BLITZ_AIM_TOL    = 8   -- brad; a blitz soldier must be facing the pill within this before it reports rdy=1 (so on GO it can fire/charge immediately, not spin to aim)
M.SQUAD_MAX_SIZE         = 3   -- max SOLDIERS per squad; with the commander that's 4 tanks total per blitz. A full squad recruits no more. 2026-09-05: raised 1 -> 3 (default party 2..2 -> 2..4). Bigger calls were only reachable through a per-bot "blitz=2/4" token (the Survival scenario's WAVE_BLITZ_MAX), and they worked much better than 2-tank takes: the party MIN is unchanged at 2, so a call still GOes with two tanks, it just no longer turns away a third and fourth joiner. DEFAULT ONLY: it seeds squad.lua's runtime party MAX (= this + 1, tanks including the commander); a per-bot "blitz=MIN[/MAX]" BRAIN_INIT_ARG token replaces it, so read squad.blitz_max()/squad.blitz_soldier_cap(), never this constant
M.SQUAD_BLITZ_COST       = 30  -- flat attack_pill cost a squad soldier assigns its commander's blitz pill: low enough to win normal goals, high enough that attack_tank/flee/refuel can still preempt
M.SQUAD_BLITZ_BUCKET     = 5   -- a blitz standoff is picked at random from clear-LOS spots scoring within this of the best
M.SQUAD_BLITZ_GO_EARLY_READY = 2   -- commander fires GO as soon as this many TOTAL blitzers are ready (in position + aimed), without waiting for the rest or the READY_TIMEOUT. Counts the commander as 1 (same convention as BLITZ_MIN_READY_TO_CHARGE), so 2 = commander + 1 ready soldier already goes; a still-approaching extra joins on the broadcast GO. DEFAULT ONLY: together with BLITZ_MIN_READY_TO_CHARGE (max of the two, both 2) it seeds squad.lua's ONE runtime party MIN, which a per-bot "blitz=" token replaces; the code reads squad.blitz_min().
M.SQUAD_BLITZ_READY_TIMEOUT = 550  -- ticks (~11s @ 50Hz) the commander waits in blitz_wait for ALL soldiers to report rdy before firing GO anyway -- but only if the party (commander + committed soldiers) has reached squad.blitz_min(); short-handed at the deadline the commander ABANDONS the blitz instead. Sized to cover a worst-case in-place aim: a 180-deg turn on swamp/crater/river/rubble (turn rate 0.25 brad/tick) is ~512 ticks (~10.4s), so the timeout must exceed that or the commander GOes before a slow-terrain soldier can finish turning to face the pill. (A genuinely stuck/dead soldier still can't stall past this.)
M.SQUAD_BLITZ_WAIT_TIMEOUT  = 1500 -- ticks (~30s) hard backstop: a soldier holding in blitz_wait abandons the take if the commander's GO never arrives (commander silently stuck/disconnected). Faster aborts (commander died / retargeted) fire on their own signals.
M.SQUAD_BLITZ_PROGRESS_CHECK = 250  -- ticks (~5s): commander re-checks soldier approach this often in blitz_wait; if the closest still-coming soldier got closer since last check, the ready-timeout is extended by another PROGRESS_CHECK (keep waiting on a tank that's still closing; stop extending once it stalls). Also the size of the grace a near-deadline "where are you?" query (SQUAD_BLITZ_QUERY_LEAD) buys an unseen-but-closing soldier.
M.SQUAD_BLITZ_BD_REFRESH_TICKS = 500  -- ticks (~10s): how often a COMMITTED, still-approaching soldier recomputes its broadcast walk distance (bd) as a FALLBACK signal. The commander measures visible soldiers' progress itself every tick from their live tank positions, so this slow, >=1-tile-quantized broadcast only matters when a soldier is out of the commander's perception ??? kept coarse to avoid /info spam. A direct commander query (bwq) force-refreshes it immediately when it's about to matter (see SQUAD_BLITZ_QUERY_LEAD).
M.SQUAD_BLITZ_QUERY_LEAD = 50  -- ticks (~1s): when the blitz_wait GO timeout is this close to firing AND a still-pending soldier is out of the commander's sight (so it's relying on that soldier's coarse broadcast bd), the commander broadcasts a "where are you now?" query (bwq). The soldier answers by force-refreshing bd this tick; if the fresh answer shows it's still closing, the commander grants one more PROGRESS_CHECK window instead of giving up.
-- Andrew Dec 8 2026: 1.5 tiles (was 2; g06 session 2 bot1 t=23953: its
-- spots north of pill #5 were 0.65, 1.29 and 1.93 tiles from the commander's,
-- so the re-pick went south into enemy ground).  MAST keeps 2.
M.SQUAD_BLITZ_CLASH_TILES = 1.5 -- two standoffs within this EUCLIDEAN distance (tiles) conflict; the commander makes the nearer/junior soldier repick so spots stay >= this far apart
M.SQUAD_BLITZ_PREEMPT_TANK_TILES = 10  -- a committed blitz only yields to attack_tank when the hostile tank is within this many tiles of us (close enough to actually threaten); farther tanks don't break the blitz
M.BLITZ_MIN_SUICIDERS = 0  -- at GO the commander designates random SOLDIERS as temporary pill_suiciders until at least this many members of the blitz are suiciders, counting those already suiciders by token or slate (and counting the commander itself); never a bot that already is one, and the commander designates ITSELF only when the soldiers cannot cover the minimum. 0 = never designate = today's behaviour. DEFAULT ONLY: a per-bot "blitzsuiciders=N" BRAIN_INIT_ARG token replaces it, so read squad.blitz_min_suiciders()
M.BLITZ_SUICIDER_MAX_TICKS = 1600  -- ticks (~32s) hard backstop on a blitz-designated suicider: 2 x SQUAD_BLITZ_READY_TIMEOUT (550) plus a ~500-tick charge window. The designation normally ends when the blitz does (pill dead/taken, take abandoned, commander gone, death); this is the "nothing ever told us" floor so a bot can't stay a suicider for the rest of the game
M.BLITZ_CONTESTED_RANGE = 9  -- EUCLIDEAN tiles: the take of a pill is CONTESTED when a live hostile TANK is seen this close to that pill. Only REAL sightings count (perception's enemy_tanks, which is hostile-only) -- never a ghost, which is a guess at where an unseen tank went and is no basis for rewriting the whole party's role. 9 is a bit over tank gun range, so "an enemy that can already shoot at the take, plus slack"
M.BLITZ_CONTESTED_ALL_SUICIDERS = false  -- master ON/OFF switch for the whole CONTESTED-TAKE rule (see BLITZ_CONTESTED_RANGE). The rule: on a contested take the commander designates BLITZ_CONTESTED_SUICIDERS of the party temporary pill_suiciders at GO, regardless of BLITZ_MIN_SUICIDERS, and re-checks on its replans while the take is live in case an enemy arrives later. The idea was that a contested take is the one that usually gets undone -- the defender's LGM walks back out and repairs the pill while our survivors reload -- and a suicider is the role that hunts that LGM instead of backing off. OFF BY DEFAULT since 2026-09-05: ten-seed benches against stock KEEL said the rule costs games even in its one-suicider form -- 2v2 DH-Oil Rig KEEL 7-3, 6v6 Easter KEEL 6-3 (9 played). (The first form designated EVERY blitzer, which is where the name comes from; cutting it to one did not rescue it.) MECHANISM KEPT, not deleted: opt in per bot with `cfg=BLITZ_CONTESTED_ALL_SUICIDERS=true`, which is how tests/blitz_contested_test.py still exercises it, and how the next bench can re-test it without a rebuild. Precedence is unchanged: permanent "suicider"/"nosuicider" token > blitz temp designation > harasser slate; a "noblitz" bot is in no blitz so it is never designated
M.BLITZ_CONTESTED_SUICIDERS = 1  -- how many members of a CONTESTED take become suiciders, for ANY party of 2 or more (party COUNTS THE COMMANDER). Picked exactly like the BLITZ_MIN_SUICIDERS quota: SOLDIERS first, uniformly at random with the brain's seeded RNG (so a -brain-lua-seed run designates the same tank every time), and the commander designates ITSELF only when the soldiers cannot cover the number. Members that are ALREADY suiciders (permanent token, harasser slate, or a designation queued this same tick) COUNT toward it, so a party whose only soldier is already a suicider designates nobody new. A party of 1 (a solo take, no blitz call) designates nothing at all. 2026-09-05 evening: bench said all-suiciders loses; one per take. The designation is a once-per-take latch -- a party that GROWS after the designation designates nothing more.
-- ── Blitz "only swerve when hit" (2026-09-10) ─────────────────────────────
-- When >= BLITZ_ONLY_WHEN_HIT_MIN tanks are COMMITTED to blitzing ONE pill, a
-- committed blitzer holds its PROACTIVE swerves (kill-locked, anger, LGM-near)
-- until it takes ANY hit -- armour dropping below the value it committed with.
-- The idea: with enough bodies on the pill the overwhelm only works if nobody
-- peels off early; an undamaged blitzer that curves away on a kill-lock or an
-- angry pill just thins the rush.  Hits-taken swerves and the pill-DEAD swerve
-- (the hand-off to capture, not a dodge) are UNCHANGED, as is the ARMOUR_CRITICAL
-- drain-disengage safety net.  Below the threshold, or once hit, behaviour is
-- exactly as today.  A/B: preset=keel vs preset=keel;cfg=BLITZ_SWERVE_ONLY_WHEN_HIT=1.
M.BLITZ_SWERVE_ONLY_WHEN_HIT = true   -- default ON; KEEL false
M.BLITZ_ONLY_WHEN_HIT_MIN    = 3      -- committed-blitzer threshold (self + allies on the same pill)
M.BLITZ_ABORT_BUILD_ON_READY = true  -- if a soldier JOINS while the commander is mid build_walls (laying its guard pills/shield), abandon the remaining blocks and rally NOW (build_walls -> blitz_wait, unshielded charge route). The joiner's simultaneous overwhelm replaces the shield as protection ??? same routing as if the joiner had answered before the in-position decision. Off = finish the shield first, then rally (original behavior).
M.BLITZ_MIN_READY_TO_CHARGE = 2  -- (used with BLITZ_ABORT_BUILD_ON_READY) DEFAULT ONLY, see SQUAD_BLITZ_GO_EARLY_READY: minimum READY blitzers ??? total tanks in position and aimed (rdy=1) ??? required before the commander abandons the build and charges. The commander itself always counts as 1 (it's at its standoff). 2 = commander + one ready soldier; a still-approaching 3rd is left to keep closing and joins the charge when it arrives. Default 2 = original abort-on-join behavior.
-- BLITZ_BLOCKER_PILL (Andrew, 2026-12-07, HELM): in a blitz, a member that
-- carries a pill builds it as a BLOCKER pill on the target pill's fire line
-- to its own standoff, off its own shot and off the other members' charge
-- and drive lines, and off their aims (an ally may move to another corner
-- or the centre within SQUAD_BLITZ_AIM_TOL). The build starts when the last
-- member's ETA <= man walk + LGM_BUILD_TIME (last ourselves: our own ETA,
-- so the man leaves while our tank still drives in; Andrew 2026-12-08).
-- The square goes out as "/info bbk <pill> <mx> <my> <st>"; allies re-aim
-- around it. The commander holds GO while a blocker is starting or building
-- (or planned and still buildable in the time left), up to
-- BLITZ_BLOCKER_TIMEOUT_TICKS, then charges as today. With the blocker up,
-- the member fires from cover (goal._bbk_cover).
-- BLITZ_ABORT_BUILD_ON_READY does not touch this build (it acts only in
-- build_walls). blitz_blocker.lua. Log: BLITZ_BLOCKER. Off (MAST, KEEL) =
-- none of this runs: no state, no logs, no messages.
M.BLITZ_BLOCKER_PILL = true            -- Andrew 2026-12-07
-- BLITZ_BLOCKER_TIMEOUT_TICKS (Andrew, 2026-12-07): the longest the
-- commander holds GO for a blocker pill, in brain ticks (50 = 1 s),
-- counted from its first GO verdict (all other members ready).
-- Was 100 (2 s): a man walk + build of 144-167 ticks never fit it.
M.BLITZ_BLOCKER_TIMEOUT_TICKS = 175    -- Andrew 2026-12-08: 3.5 s
-- BLITZ_BLOCKER_NO_DISPATCH_TICKS (Andrew, 2026-12-08): a blocker in phase
-- start whose build order did not go out in this many brain ticks
-- (150 = 3 s; the man stayed out on another job) is cancelled.
M.BLITZ_BLOCKER_NO_DISPATCH_TICKS = 150  -- Andrew approved 2026-12-08
-- BLITZ_COVER_ONLY_AT_STANDOFF (Andrew 2026-12-08 (delegated decision,
-- review), HELM): a member with its blocker pill up fires from cover at GO
-- (blitz_blocker.fire_from_cover) only when it was already parked in
-- blitz_wait before the GO tick. A GO on its first blitz_wait tick (it was
-- still driving in when the set was ready: early GO en route) charges and
-- fires while driving, as without the blocker. Arena A take 4: the cover
-- creep (slow drive, stop, aim) took ~177 ticks to the first shot while the
-- soldier charged alone. blitz_blocker.lua. Log: BLITZ_BLOCKER ... why=
-- cover_skip_en_route. Off (MAST, KEEL) = fire from cover at every GO.
M.BLITZ_COVER_ONLY_AT_STANDOFF = true  -- Andrew 2026-12-08
-- BLITZ_BLOCKER_SPOT_NO_MOVE (Andrew 2026-12-08, HELM): a soldier builds
-- its blocker pill only on a square that works for both tanks' spots with
-- no move: the commander's GO gate (shell walk + LOS margin, its aim set)
-- passes from the commander's live position once it is parked in
-- blitz_wait, and our own aim from our standoff passes the commander's
-- spot test. No commander in our view (no state heard for this take) = no
-- pick (why=no_cmdr_view); commander still driving in = plan from its
-- run-up ray, no build order until it parks (why=cmdr_moving), then a
-- re-pick from its live position. After GO a blocker being built or built
-- stays in our bbk broadcast, so the commander's arbitration still leaves
-- our own square out. Arena A take 1 (coverG): our view of the commander
-- was stale at the pick, (139,125) blocked its GO line (t=676 replan),
-- and the bbk clear at GO got our spot rejected (t=788 re-pick).
-- blitz_blocker.lua. Off (MAST, KEEL) = the 9acf4a400 behaviour.
M.BLITZ_BLOCKER_SPOT_NO_MOVE = true  -- Andrew 2026-12-08
-- BLITZ_BLOCKER_READY_UNSEEN_CMDR (2026-12-08, bug fix, HELM): with
-- BLITZ_BLOCKER_SPOT_NO_MOVE on, a commander that broadcasts a ready
-- substate (blitz_wait) but whose tank is not in our view counts as parked:
-- its GO gate is tested from its run-up ray (it waits on that ray and will
-- not move before GO), and the build order may go out. Before, "parked"
-- needed its tank in our view, so the wait (why=cmdr_moving) never ended
-- and held its GO until the hold ran out: arena A job 3 (tie), commander
-- parked at (148,120), soldier at (130,126), GO held 156 ticks.
-- blitz_blocker.lua. Off (MAST, KEEL) = parked only when seen stopped.
M.BLITZ_BLOCKER_READY_UNSEEN_CMDR = true  -- 2026-12-08
-- BLITZ_BLOCKER_QUICK_REPAIR (Andrew 2026-12-08, bug fix, HELM): "whoever
-- build the blocker should be quick-repairing it". In a blitz the tank whose
-- man built the take's blocker pill owns its quick repair, commander or
-- soldier. Its square counts as a take blocker for quick_repair.lua
-- pick_blocker even when no take marks the tile _in_use; a pill on an
-- ally's blitz blocker square ("b"/"d" on bbk) is left to that ally, so two
-- men are never sent. The send timing rules (T_safe, margin, wood, certain
-- death) do not change. Before: the blitz blocker square is in no shield
-- scan, so it was never _in_use and arena A job 3 sent no repair while the
-- blocker went 15 -> 5. Off (MAST, KEEL) = _in_use blockers only.
M.BLITZ_BLOCKER_QUICK_REPAIR = true  -- 2026-12-08
-- QUICK_REPAIR_OWN_SHELL_EXACT (2026-12-08, bug fix, HELM): with
-- QUICK_REPAIR_SKIP_OWN_FIRE, our own shell counts as "at the target" by the
-- engine's own flight and pill hit test: flown from our pose on its fire
-- tick (tank place, float tank angle, gunsight) by the engine's shell walk
-- (quick_repair.fired_shell_hits); with no pose, an integer replay from the
-- snapshot (quick_repair.engine_shell_reaches). The float walk used the
-- shell's 8-bit angle and missed shells that hit the target on their last
-- move, so they stamped our blocker as friendly fire and the pool refused
-- its quick repair (arena A job 3, tie3). Off (MAST, KEEL) = the float walk.
M.QUICK_REPAIR_OWN_SHELL_EXACT = true  -- 2026-12-08
-- BLITZ_SOLDIER_SKIP_SOLO_BUILD (Andrew 2026-12-08, HELM): a blitz soldier
-- that is committed commits its negotiated spot from its own solo take's
-- build substates too (gather_trees, detree, build_walls), not only from
-- plan_position / approach, and goes straight to the blitz. Before, a
-- soldier that entered gather_trees while it negotiated stalled there until
-- the 250-tick no-progress exit (arena A job 4). attack.lua
-- blitz_soldier_precommit_sub. Log: BLITZ_SOLDIER_SKIP_SOLO_BUILD.
-- Off (MAST, KEEL) = plan_position and approach only, as before.
M.BLITZ_SOLDIER_SKIP_SOLO_BUILD = true  -- Andrew 2026-12-08
-- INFO_EXTRA_KEEP_HANDSHAKE (Andrew 2026-12-08, HELM): an ally key that
-- arrives on its own verb (set_handshake in ally_state.lua: brj, bac, pblk,
-- bwl) is not evicted by that ally's next "/info extra", which carries only
-- the extra slate. Before, merge_info dropped every key the extra did not
-- carry, so these keys were lost a few ticks after they arrived (arena A:
-- pblk rx t=508, gone at t=511; a commander that sends pblk and extra in the
-- same batch loses it at once). A kept key still leaves on its own clear
-- message, or at an /info extra once it is older than its keep window
-- (ally_state HS_KEEP_TICKS: brj/bac 25 ticks, pblk/bwl 650 ticks).
-- Off (MAST, KEEL) = the old eviction.
M.INFO_EXTRA_KEEP_HANDSHAKE = true     -- Andrew 2026-12-08
-- BLITZ_CANCEL_CLEARS_ACCEPT (bug found in blitz_safety_S2 Dec 8 2026,
-- HELM): a soldier stays committed after its commander cancels the take.
-- The commander's last accept (bac) stays in the soldier's ally slot: its
-- 25-tick age limit (ally_state HS_KEEP_TICKS.bac) is checked only when an
-- /info extra arrives, and bcc cleared only the call. squad.update still
-- sees the accept, so the soldier drives on (S2: p0 t=484..1207, lost
-- armour, died). On: (a) bcc also clears the sender's bac; (b) squad.update
-- ignores a bac older than HS_KEEP_TICKS.bac; (c) in plan_position /
-- approach a committed soldier drops the take when the commander is not on
-- it (attack.blitz_cmdr_on_take, the blitz_wait test) and has no open call
-- on the pill. Log: BLITZ_CMDR_OFF_TAKE. Off (MAST, KEEL) = as before.
M.BLITZ_CANCEL_CLEARS_ACCEPT = true    -- Andrew 2026-12-08
-- ── DIFFICULTY (Stage 3 Pass A) control-flow knobs ───────────────────────
-- All default to the NO-OP value so Hard (MODE_LEVELS.default.hard = {}) stays
-- bit-for-bit today's brain; Easy/Medium set them in MODE_LEVELS below. Read on
-- C. only (both C and state are already Brain.think upvalues). PURE control
-- flow -- no math.random anywhere, fully deterministic.
M.BLITZ_ENABLED   = true   -- false => this bot never OPENS or JOINS a blitz (solo
                           -- takes only). Reuses the tested state.blitz_disabled
                           -- "noblitz" path at every gate; the noblitz token still
                           -- wins. Easy = false.
M.BLITZ_ONLY_PILL_ATTACKS = false -- true => this bot attacks a LIVE pill ONLY
                           -- inside a blitz: as a commander whose party met the
                           -- blitz MIN and went GO, or as a soldier of one. No
                           -- solo pill attack at all: the pool-6 row of a pill it
                           -- can neither join nor lead is REJECTED "blitz_only";
                           -- a take that would start firing without a GO is
                           -- dropped (BLITZ_ONLY_ABORT); a pill under
                           -- HARD_TAKE_MIN_HP is still blitzed (no "finish it
                           -- solo" shortcut) and a commander with nobody joined
                           -- never goes GO alone: it waits out READY_TIMEOUT
                           -- (plus up to BLITZ_ONLY_EXTEND_MAX extensions when
                           -- BLITZ_ONLY_EXTEND_WAIT is on) and then gives the
                           -- take up. Dead-pill grabs
                           -- (capture_pill, pool 4) are NOT pill attacks and are
                           -- unchanged. The "blitzonly" init flag
                           -- (state.blitz_only) turns the same gate on per bot
                           -- and is what a scenario uses; either one on = on.
                           -- Read through squad.blitz_only(state). KEEL false.
M.BLITZ_ONLY_EXTEND_WAIT = true -- true => under blitz-only (flag or knob
                           -- above) a blitz COMMANDER goes GO only when the
                           -- PARKED set (itself + soldiers at their spots in
                           -- a ready substate) reaches squad.blitz_min(). At
                           -- READY_TIMEOUT with fewer parked it neither
                           -- charges nor abandons: it adds another
                           -- SQUAD_BLITZ_READY_TIMEOUT to the wait
                           -- (BLITZ_WAIT_EXTEND in print2), at most
                           -- BLITZ_ONLY_EXTEND_MAX times; after that a
                           -- timeout short of the parked set gives the take
                           -- up (BLITZ_ABANDON_SHORT). false = the old GO
                           -- rules. No effect without blitz-only. KEEL false.
M.BLITZ_ONLY_EXTEND_MAX = 3 -- 2026-09-26: cap on the BLITZ_ONLY_EXTEND_WAIT
                           -- extensions per take. Before it there was no cap:
                           -- a commander nobody joined extended forever, its
                           -- soldiers followed it (BLITZ_SOLDIER_WAIT_FOLLOW
                           -- _CMDR) and BLITZ_NO_BUILD_ACTIVE kept pill
                           -- building off all that time. At the cap the
                           -- commander clears the goal; that closes the call
                           -- (bcc) and its soldiers leave blitz_wait when its
                           -- broadcast goal changes. Only read with
                           -- BLITZ_ONLY_EXTEND_WAIT on. KEEL 3 (unused there).
M.BLITZ_ONLY_CMDR_NEEDS_FREE = true -- true => under blitz-only a bot may
                           -- START a new take as commander (a pill with no
                           -- blitz of ours, no negotiation and no open call)
                           -- only when itself + its FREE live allies >=
                           -- squad.blitz_min(). Free = alive and in no blitz:
                           -- no open call of its own, not a commander on a
                           -- take (sqst "blitz"), not answering a commander
                           -- (cmdr set, sqst "nego"/"join") and not in any
                           -- commander's bac list (squad.free_ally_count).
                           -- A blocked row is REJECTED "blitz_only"
                           -- (BLITZ_CMDR_GATE in print2), so the bot falls
                           -- through to its other goals, including joining a
                           -- short open blitz. Joins, a take we already lead
                           -- and our availability to recruiters are not
                           -- touched. Also: a soldier answers the call on its
                           -- goal pill, not just the nearest call. false =
                           -- old rules. No effect without blitz-only. KEEL
                           -- false.
M.BLITZ_SOLDIER_WAIT_FOLLOW_CMDR = true -- true => under blitz-only with
                           -- BLITZ_ONLY_EXTEND_WAIT, a soldier in blitz_wait
                           -- restarts its SQUAD_BLITZ_WAIT_TIMEOUT backstop
                           -- from the commander's last message while that
                           -- commander still has the call open on our pill
                           -- and still names us in bac. So the soldier waits
                           -- as long as the commander extends
                           -- (BLITZ_WAIT_FOLLOW in print2). A commander that
                           -- goes silent, closes the call or drops us from
                           -- bac stops the restarts, and the old 1500-tick
                           -- backstop runs from that point; dead / retarget
                           -- still abort at once. false = the backstop counts
                           -- from blitz_wait entry (20260925_134920 bot2
                           -- t=3044: p2 timed out while C3 was at extension
                           -- 2). KEEL false.
M.BLITZ_NOSPOT_RENEGOTIATE = true -- true => (1) clear_attack_goal also drops
                           -- squad_blitz_accepted, and a committed soldier
                           -- whose negotiated engage spot is gone
                           -- ("BLITZ_COMMIT NO-SPOT") drops it too, so the
                           -- soldier negotiates again and the commander's
                           -- arbiter re-checks the new spot
                           -- (BLITZ_ACCEPT_DROP in print2). (2) A blitz
                           -- soldier's own plan_position pick skips every
                           -- spot within SQUAD_BLITZ_CLASH_TILES of the
                           -- commander's or a squadmate's bes
                           -- (BLITZ_ALLY_SPOT_SKIP); all skipped = the attack
                           -- goal clears and the soldier negotiates. (3) A
                           -- blitz soldier with a goal standoff but no engage
                           -- spot broadcasts that standoff as bes, so the
                           -- arbiter sees it. false = the old rules: the
                           -- accept outlives the goal, the soldier re-commits
                           -- with no spot and self-scans unchecked and silent
                           -- (20260925_134920 bot2 t=3079: spot 0.25 tile
                           -- from C3's). KEEL false.
M.BLITZ_GO_ACCEPTED_ONLY = true -- true => the commander's GO counts
                           -- (squad.blitz_ready_status inwait/ready, used by
                           -- blitz_wait GO and the en-route GO) and the
                           -- suicider pick (squad.blitz_members) take only
                           -- soldiers in its own accept list (bac). The
                           -- committed total (abandon rule) is unchanged.
                           -- false = any soldier broadcasting cmdr=us on our
                           -- pill counts (20260925_134920 bot3 t=3889:
                           -- set_inwait=3 with p2 not accepted). KEEL false.
M.BLITZ_LINES_AFTER_LEAVE = true -- true => squad.blitz_shot_lines keeps the
                           -- lines of a blitz we just left (yield, steal,
                           -- switch, goal cleared) until that blitz ends:
                           -- the pill dies / is taken / leaves the map, no
                           -- ally is on attack_pill on it and no call is
                           -- open on it, or SQUAD_BLITZ_WAIT_TIMEOUT ticks
                           -- since we were last in it (squad.blitz_window,
                           -- BLITZ_WINDOW in print2). Lines then = every
                           -- live ally's bes on that pill; our own old spot
                           -- is not a line. false = the lines stop the tick
                           -- our goal leaves the blitz (20260925_134920 bot3
                           -- t=4003). KEEL false.
M.BLITZ_NO_BUILD_ACTIVE = true -- true => no NEW pill build while this bot
                           -- is in a live blitz or inside the blitz window
                           -- above: set_mode will not dispatch place_pill
                           -- (strategic, guard drop, harvest resume,
                           -- pill_place), the strategic scan and the
                           -- OFF_BUILD panic drop skip, trail drops skip.
                           -- Repairs, walls and the take's own shield /
                           -- pillbox blockers are not affected
                           -- (PLACE_BLOCKED in print2, on change only).
                           -- false = the old rules (20260925_134920 bot3
                           -- t=4003: man sent out 1 tick after STEAL_YIELD,
                           -- dead at t=4004). KEEL false.
M.PLACE_PILL_MAN_PATH_SAFE = false -- true => refuse a NEW pill tile when the
                           -- tile or any tile on the man's straight line
                           -- from the tank (the line lgm_path_safe_enhanced
                           -- samples, taken at every tile) is within
                           -- PILL_FIRE_RANGE (euclidean) of a live hostile
                           -- or neutral pill, or lies on a live blitz / ally
                           -- shot line (squad blitz lines, spot -> pill,
                           -- line crosses the tile square). A forest tile in
                           -- that fire is covered by the same refusal: a
                           -- shell stops on forest and its blast kills a man
                           -- within half a tile. Applied in the strategic
                           -- scan, the guard-spot search and at dispatch.
                           -- false = no path test (the place_pill danger gate
                           -- stays off). KEEL false.
M.PLACE_PILL_BEHIND_ONLY = false -- true => inside a live blitz window a NEW
                           -- pill tile must be on the far side of the tank
                           -- from the blitz pill: dot(tile - tank,
                           -- pill - tank) <= 0. Same three sites as above.
                           -- No effect outside a blitz window. false = any
                           -- side. KEEL false.
-- STRATEGIC_PLACE_DURING_ATTACK_PILL (bug fix 2026-12-05, 20261205_131558
-- bcb bot1 t=20945): bot1 was on attack_pill #3 (131,130), a neutral pill,
-- carrying 2 pills, from t=20608 to t=20960 and placed neither. Two gates
-- dropped the regular strategic build: eval_place_pill_strategic returned
-- nil on an attack_pill goal ("don't interrupt active combat goals"), and
-- the blitz window (BLITZ_NO_BUILD_ACTIVE) refused every new pill though the
-- tank was 16+ tiles from the pill. Andrew's ruling: while attacking a pill
-- with pills aboard, build them with the regular strategic build.
-- true => (a) on an attack_pill goal with >= 1 pill carried, the regular
-- strategic placement is scored and competes; (b) the blitz window does not
-- refuse a new pill (strategic scan and the set_mode net) while the tank is
-- outside PILL_FIRE_RANGE of the blitz pill (builder.blitz_build_exempt).
-- The send-time man-safety checks (certain death, the man-path test when on)
-- still apply. false = the old gates (2.2.1). False in PRESETS.mast and
-- PRESETS.keel.
M.STRATEGIC_PLACE_DURING_ATTACK_PILL = true
M.SQUAD_KILL_RECOVER = true -- true => squad.update snapshots its per-tick
                           -- outputs (squad_cmdr, squad_blitz_target, ...) and,
                           -- when a budget kill cut it short, the next tick
                           -- puts them back before any goal logic reads them
                           -- (SQUAD_UPDATE_KILLED in print2). false = no
                           -- snapshot, no restore (a killed update leaves them
                           -- nil). KEEL false.
M.AHEAD_PILL_FRAC = 0     -- team is "ahead" when state.strength (pill lead ratio)
                           -- >= this. 0 => always ahead => no downstream change.
M.AHEAD_BASE_FRAC = 0      -- ...OR state.base_strength (base lead ratio) >= this.
M.BEHIND_ATTACK_MULT = 1.0 -- when NOT state.team_ahead, multiply attack_pill /
                           -- attack_base / attack_tank cost by this at the pool
                           -- choke point. 1.0 = no-op. Medium = 1.3.
M.AHEAD_BLITZ_ONLY = false -- true => only OPEN a blitz call while team_ahead; still
                           -- ANSWERS someone else's call (availability). Medium = true.
M.OUTNUMBERED_DISENGAGE = false -- true => tank_combat breaks off (substate=disengage)
                                -- when local enemies outnumber allies (see below).
                                -- Keeps the opening-phase land-grab exemption.
M.OUTNUMBERED_NET = 2      -- n_enemy - n_ally >= this triggers the disengage above.
-- ── DIFFICULTY (Stage 3 Pass B) aim/fire/reaction handicaps ──────────────
-- All default to the NO-OP value so Hard (MODE_LEVELS.default.hard = {}) stays
-- bit-for-bit today's brain; Easy/Medium set them in MODE_LEVELS below. The
-- three read sites early-out at the default so nothing (not even the hash /
-- float rotation) is computed at 0. DETERMINISTIC: the only randomness is a
-- (tick-block + target + per-bot) hash in util.aim_error_point -- NO math.random.
M.AIM_ERROR_BRADS = 0      -- >0 => a deterministic per-bot/per-target aim-point
                           -- offset (up to +/- this many brads, changing on a slow
                           -- period) added to the aim POINT BEFORE the shell-path
                           -- check, so moving-target shots (tank engage + kill_lgm)
                           -- miss a little. 0 = no offset. Easy = 4, Medium = 1.
M.FIRE_HOLD_TICKS = 0      -- >0 => brain-side reload gate: after a combat shot,
                           -- suppress the next KEY_SHOOT for this many THINKS
                           -- (state.tick is per-think). UNITS: a think = 1 frame
                           -- = 2 engine ticks, and TANK_RELOAD_TIME is 13 engine
                           -- ticks ~= 6.5 thinks, so a value <= ~7 has NO effect
                           -- (the engine's own reload already dominates). Base
                           -- close-out is exempt. 0 = no gate. Easy = 16
                           -- (~0.3s between shots), Medium = 8 (just past reload).
M.REACTION_DELAY_TICKS = 0 -- >0 => queue the URGENT goal re-decision this many
                           -- ticks instead of running it the tick the trigger
                           -- fires (bot reacts slower). Never delays safety
                           -- (cliff/swerve/drain-disengage/flee). 0 = no delay.
                           -- Easy = 20, Medium = 8.
M.LGM_MISS_WU = 0          -- >0 => shots at a MAN only (kill_lgm aim point):
                           -- outside the LGM_HIT_PCT draw the aim point moves
                           -- this many world units off him (behind a walking
                           -- man, any of 16 directions for a still one), so
                           -- the shell bursts near him and misses (a man dies
                           -- inside 128 wu of a burst).
                           -- See util.lgm_miss_point. 0 = no offset. KEEL 0.
M.LGM_HIT_PCT = 100        -- with LGM_MISS_WU > 0: the percent of aim blocks
                           -- that aim true at the man. KEEL 100.
-- Outbound /info batching: several internal-channel messages are packed into the
-- one BrainInfo.sendmessage buffer per tick (joined by comms.MSG_SEP), capped here
-- so the packed string stays under PACKET_MAX_CHAT_MESSAGE (128; bot_manager.c
-- truncates there). 124 leaves a few bytes margin. The first message is always
-- accepted even if oversized (matches pre-batch behavior); later ones only join if
-- they fit. Anything that doesn't fit re-queues next tick.
M.MSG_BATCH_MAX = 124
-- Ally right-of-way: brake to let a higher-priority ally (lower player number)
-- pass when our projected path tiles cross theirs.
M.ALLY_YIELD_MIN_SPEED  = 6   -- below this speed a tank can't reach its projected tiles, so it neither yields nor is yielded to
M.ALLY_YIELD_LOOKAHEAD  = 2   -- how many tiles ahead (along heading) to project for both us and the ally when checking for a path crossing
M.SQUAD_BLITZ_REPICK_GAP  = 1   -- min ticks between standoff repicks. Safe at 1: brj rejects are spot-tagged "pn:[mx,my]", so a soldier only repicks when the commander rejected the spot it is CURRENTLY offering ??? a stale reject for an already-abandoned spot is ignored, so there's no candidate-list burn (see read_cmdr_brj).
-- Pick-to-join blitz discount: while negotiating to join a commander's blitz,
-- multiply the candidate pill's pool-6 cost by a distance factor (<=1, so it
-- only ever discounts). Distance is the dijkstra slate path cost to the pill.
-- Piecewise: <=NEAR -> NEAR_MULT; NEAR..MID -> NEAR_MULT..MID_MULT;
-- MID..FULL -> MID_MULT..1.0; >=FULL -> 1.0 (no discount). A pill whose entry
-- is reject/sentinel'd (no usable cost, e.g. armour_too_low on a hard pill ???
-- the typical blitz target) gets factor * REF_COST instead so it's still joinable.
M.SQUAD_BLITZ_JOIN_MIN_MULT    = 0.25  -- biggest blitz-join discount (factor at d=0); exponential rises to 1.0 (no discount) at FULL_TILES
M.SQUAD_BLITZ_JOIN_FULL_TILES  = 20    -- path tiles at which the join discount fully vanishes; beyond this there's no pull to join (the score, not a range gate, decides)
M.SQUAD_BLITZ_JOIN_REF_COST    = 120
M.SQUAD_BLITZ_INRANGE_TILES    = 9    -- euclidean tiles: if an OPEN, not-full blitz pill (or the blitzing commander's tank) is within this shooting distance of our tank, stack an extra flat discount on its attack_pill (we could already help kill it). ~tank gun range + slack.
M.SQUAD_BLITZ_INRANGE_MULT     = 0.5  -- the extra in-shooting-range multiplier (0.5 = another -50% on top of the distance-curve join discount)
M.AMMO_DEPRIVED_BLITZ_MULT     = 0.6  -- ammo_deprived bots: flat overall multiplier on the blitz-join factor (40% off, near AND far ??? a far call at factor 1.0 becomes 0.6, joinable) so a useless-for-shooting tank throws itself into blitzes more readily; distance shape unchanged
-- If blitz_negotiate can't find an appropriate standoff for a blitz pill, reject
-- that pill (no re-discount / no re-pick) for this many ticks (~30s @ 50 tps).
M.SQUAD_BLITZ_NOSPOT_REJECT_TICKS = 1500
-- Negotiation watchdog: a soldier offering to join a blitz holds goal=none
-- (blitz-negotiation pause gate in goals.lua) until the commander accepts. A
-- healthy commander rosters a conflict-free soldier within a tick or two; if no
-- accept arrives within TIMEOUT ticks (wedged commander, perpetual spot clash,
-- unreachable), abandon the negotiation and reject that pill for REJECT ticks so
-- the soldier stops re-picking it and does something else instead of idling.
M.SQUAD_BLITZ_NEGOTIATE_TIMEOUT_TICKS = 250   -- ~5s awaiting accept before giving up
M.SQUAD_BLITZ_NEGOTIATE_REJECT_TICKS  = 500   -- ~10s cooldown on the abandoned pill
M.SQUAD_BLITZ_COMMIT_GRACE_TICKS      = 5     -- after committing to a blitz, wait this many ticks before the "pulled to another goal -> leave the squad" check fires (lets pick_goal adopt the blitz attack_pill goal post-accept)
-- Comm-line latch: how long a one-tick "busy/declined/no-spot" response stays
-- drawn in blitz_comm_lines so transient rejects are actually visible (~0.4s).
M.BLITZ_COMM_LATCH_TICKS       = 18
-- Urgent replan when a tank WE CAN SEE dies. Any visible enemy death triggers;
-- an ally death only triggers if within ALLY_RANGE tiles (manhattan) AND there's
-- a DROPPED pill to grab ??? a dead (not-in-tank) pillbox within PILL_RANGE tiles
-- (euclidean). The whole point of the ally-death interrupt is noticing pills the
-- dead teammate dropped; with nothing to grab it only churned a live goal to none.
M.TANK_DEATH_REPLAN_ALLY_RANGE = 20
M.TANK_DEATH_REPLAN_PILL_RANGE = 12

-- JSONL logger (logger.lua) per-tick accumulator cap. logger.event /
-- logger.reason append all through a tick and the whole set is serialized
-- into that tick's record. This caps how many of each a single tick may
-- carry: past the cap new entries are dropped and counted, and one summary
-- entry ("logger:dropped N events (cap M)") lands in the record instead.
-- Backstop only ??? a tick that legitimately wants more than this is already
-- producing a log line nobody can read, and an uncapped tick record is how
-- a serialization overrun becomes a permanent per-tick budget kill.
M.LOGGER_TICK_MAX_ENTRIES = 256

-- =========================================================================
-- vulnerability / imdanger ??? the two 0-100 build scores (danger.lua)
-- =========================================================================
-- Both start at 50 and move up (better) or down (worse). 50 is neutral, 75
-- is in our favour, 25 is real concern. Every factor below is a signed
-- contribution to that 50, and they are sized so the full set spans the
-- range -- see VULNERABILITY_AND_BUILDS_PLAN.md for the derivations.
--
-- vulnerability = what I stand to lose (armour + cargo). Intrinsic to the
-- tank; nothing about the world.
M.VULN_ARMOUR_SPAN     = 50    -- full armour = +25, empty = -25 (span/2 each way)
M.VULN_ARMOUR_CAP      = 40    -- min(armour, this): the engine marks DEATH by
                               -- pushing armour ABOVE TANK_FULL_ARMOUR, which
                               -- would otherwise read a corpse as safest.
M.VULN_CARRY_EMPTY     = 25    -- 0 pills: nothing to lose
M.VULN_CARRY_FULL      = -25   -- 4+ pills: everything to lose (linear from 1 pill = 0)
M.VULN_CARRY_SATURATE  = 4     -- pills at which the carry term bottoms out

-- imdanger = what is arriving at me. Environmental; nothing about our state.
M.IMD_COVER_MAX        = 30    -- our pills covering us, max contribution
M.IMD_COVER_PER_UNIT   = 10    -- 3 calm pills, or 1 heated one, reaches the max
M.IMD_COVER_HEATED_MULT= 3     -- a fast-firing pill counts triple
M.HEATED_ANGER         = 0.6   -- anger at/above this = "heated". TWO hits:
                               -- PILL_ANGER_BUMP 0.3333 x2 = 0.6666 clears it,
                               -- and the engine HALVES reload per hit
                               -- (100 -> 50 -> 25 -> 12 -> 6), so two hits is
                               -- 4x normal output. 0.67 would have meant three.
M.IMD_COVER_W_NEAR     = 1.00  -- d <= 4
M.IMD_COVER_W_MID      = 0.75  -- 4 < d <= 8   (8 = a pillbox's true reach)
M.IMD_COVER_W_FAR      = 0.25  -- 8 < d <= 9   (PILL_RANGE_MAP's 1-tile margin)
M.IMD_EXPOSURE_MAX     = -10   -- hostile pill has our tile in range
M.IMD_EXPOSURE_DIV     = 100   -- threat.pill_at value at which exposure saturates
M.IMD_SHELLS_ONE       = -8    -- one hostile shell arriving
M.IMD_SHELLS_MANY      = -15   -- two or more
M.IMD_SHELLS_RADIUS_WU = 768   -- 3 tiles. Wider than the 160-WU hit test: the
                               -- signal wanted is "someone is shooting at us
                               -- and may correct their aim", and at 0.625
                               -- tiles a shell flickers hit/miss as we swerve.
M.IMD_ODDS_MAX         = -35   -- outnumbered up close
M.IMD_ODDS_FAR_MAX     = -10   -- a gathering at range worries only a dying bot
M.IMD_ODDS_SCALE       = 47    -- one unopposed enemy inside 8 saturates ODDS_MAX
M.IMD_ODDS_W_NEAR      = 0.75  -- d <= 8
M.IMD_ODDS_W_FAR       = 0.25  -- 8 < d <= 15
M.IMD_ODDS_NEAR_TILES  = 8
M.IMD_ODDS_FAR_TILES   = 15
M.SCORE_ALLY_MAX_AGE   = 1750  -- ticks: ally slate older than this is ignored
                               -- when excluding enemies an ally is engaging

-- Emergency-build pill spacing. Chebyshev, and a RANKING key rather than a
-- rejection: a spot is classified clear / diagonal / orthogonal by the worst
-- crowding against any pill we already have, and the search prefers the best
-- class available. Nothing is refused for spacing -- dying with pills aboard
-- is worse than a badly spaced pill.
--
-- The comparator is STRICTLY LESS THAN: gap 2 makes exactly the eight tiles
-- touching a pill non-clear (the 3x3 around it). "Within 2" would read as <= 2
-- and take in the 5x5 ring instead -- three times the area, and `clear` would
-- almost never be reachable near a pill group.
M.PANIC_BUILD_MIN_PILL_GAP = 2

-- =========================================================================
-- Placement dispatch, and giving up (builder.lua)
-- =========================================================================
-- Send the builder from where we stand instead of driving onto the spot first,
-- when ANY of these fires. The old rule was pdist <= 1 for a normal placement,
-- so the tank had to close the distance itself -- and arriving is what made the
-- answer "no".
M.PLACE_DISPATCH_VULN     = 30   -- vulnerability at/below this => dispatch
M.PLACE_DISPATCH_IMDANGER = 30   -- imdanger at/below this => dispatch
M.PLACE_DISPATCH_MAX_DIST = 15   -- tiles: furthest we will send the builder on a
                                 -- trigger. Beyond this the walk is too long to
                                 -- be worth committing to (it cannot be recalled).
-- PLACE_COVERAGE_DRIVE_CLOSER (Andrew, 2026-12-07; 20261207_003915_2_shakedown_oil
-- bot1 t=27997): on the "coverage" trigger only, the tank drives on and sends
-- the builder from PLACE_COVERAGE_SEND_DIST (leash distance) or from the first
-- square a hostile pill covers, whichever comes first. A shorter walk gives
-- enemy tanks less time to shoot the builder. KEEL / MAST: false.
M.PLACE_COVERAGE_DRIVE_CLOSER = true
M.PLACE_COVERAGE_SEND_DIST    = 5    -- tiles
-- PLACE_FEW_CHOICES_DRIVE_CLOSER (Andrew, 2026-12-13; hvm7 g16
-- 20261213_123238_1_part3of32 bot1 t=11147): the place scan of a strategic
-- placement scored only PLACE_FEW_CHOICES_N squares or fewer (the scan box
-- round the tank clipped the PSV2 band), so its pick is poor. Then the
-- builder is not sent while the tank is more than PLACE_FEW_CHOICES_MAX_SEND
-- (leash distance) from the spot: the tank drives on and the replans rescan
-- from closer. Before: a 14.4-tile send on the "coverage" trigger, and an
-- enemy tank killed the builder. Exempt: the "vuln" and "imdanger" triggers,
-- a forced / emergency placement (_place_forced) and a focused spike spot
-- (its tank stops at the stand place, so a hold there would never end).
-- The world sim's send point (WSIM_PLACE_SEND_POINT) uses the same limit.
-- KEEL / MAST: false.
M.PLACE_FEW_CHOICES_DRIVE_CLOSER = true    -- Andrew, 2026-12-13
M.PLACE_FEW_CHOICES_MAX_SEND     = 10      -- Andrew, 2026-12-13: tiles, U.leash_dist
M.PLACE_FEW_CHOICES_N            = 10      -- Andrew, 2026-12-13: scored squares
-- WSIM_PLACE_SEND_POINT (Andrew, 2026-12-10; debug session
-- 20261210_051927_4_helm100d_g066 bot1 t=42707-42847): the world sim of a
-- place_pill_strategic row drove the tank ONTO the drop square (124,132),
-- 3 tiles from enemy pill #10, and parked it there for the dwell. It said
-- KILL (+100,000) and the support pill for our pill #13 lost every replan.
-- The real dispatch (builder.set_mode) never drives onto a covered square.
-- With this on, when the drop square is covered by a hostile pill (the
-- "coverage" test of builder.dispatch_trigger), the sim path ends at the
-- builder's send point: the first square (the tank's own square first) whose
-- leash distance to the drop square is <= PLACE_COVERAGE_SEND_DIST, or that
-- a hostile pill covers too, within PLACE_DISPATCH_MAX_DIST. The dwell (the
-- builder's walk out, the build and the walk back) is then served there.
-- PLACE_COVERAGE_DRIVE_CLOSER off: the send point is the first square within
-- PLACE_DISPATCH_MAX_DIST, as that dispatch sends. No new number.
-- false = the sim drives onto the drop square. KEEL / MAST: false.
M.WSIM_PLACE_SEND_POINT = true                 -- Andrew, 2026-12-10

-- The LGM danger gate, neutralised rather than deleted at its call site: a
-- threshold nothing exceeds, so the path sample is never taken for a placement.
-- lgm_path_safe_enhanced samples a STRAIGHT LINE the builder does not walk,
-- against a danger field built for TANKS -- and pillboxes never target builders.
-- It refused on a model that does not apply to the unit it protects, and being
-- shot at closed it permanently, which is exactly when a guard pill pays.
-- Other callers (repair, wall builds, demine) keep their real thresholds.
M.LGM_DANGER_YOLO = 1e9

-- Giving up on a placement spot. Four clauses, see builder.decide.
M.PLACE_REFUSE_GIVEUP_TICKS = 100  -- ~2s of CONSECUTIVE gate refusals of one
                                   -- target => block and abandon. Sized against
                                   -- the 20260827 incident: bot3 was parked 155
                                   -- ticks between arriving and dying, so a
                                   -- 600-tick trigger would never have fired.
M.PLACE_GIVEUP_BLOCK_TICKS  = 600  -- 12s the abandoned tile stays blocked.
                                   -- lgm_can_reach measures from the tank's
                                   -- CURRENT position, so unreachable is not a
                                   -- property of the tile -- from six tiles east
                                   -- the answer may flip. Hence a timed block.
-- PLACE_UNREACH_DRIVE_UP (bug fix 2026-12-05, 20261205_131558 bcb bot1
-- t=19847): the tank sat on its base at (137,121) with 2 pills, east of a
-- river. Each covered drop spot west of it, 13-16 tiles out, fired the
-- "coverage" long send; the man's walk sim cannot cross the river, so the
-- gate read reach=false and gave up "unreachable" on the first tick, though
-- the tank's A* to the spot succeeded. Five spots were blocked in 20 ticks
-- and no pill was placed. true => when the only trigger is "coverage" and
-- the tank is not on the spot, decide() does not give up: the tank drives
-- closer and the man goes when he can reach (builder.place_drive_up). The
-- PLACE_REFUSE_GIVEUP_TICKS count restarts each time the tank gets closer,
-- so a tank that cannot get closer still gives up ("refused").
-- false = give up "unreachable" at once (2.2.1). False in PRESETS.mast and
-- PRESETS.keel.
M.PLACE_UNREACH_DRIVE_UP = true

-- PLACE_LINE_CENTRE_OUT_OF_FIRE (bug fix 2026-12-05, 20261205_131558 bcb
-- bot1 t=19847): tank on its base at (137,121), 2 pills. The pill line
-- square centred on (130,127), next to neutral pill #3 (131,130), so every
-- line spot was in its fire and the pick (129,126) won only because nothing
-- better was scanned; the front forest between us and hostile bases #6 /
-- #14 (x 127..132, y 113..122) was never scored. true => with
-- PLACE_SCAN_PILL_LINE on and a line square scanned, one more square of the
-- same R around the band tile nearest the same point that is out of fire of
-- every live hostile / neutral pill (Euclidean <= PILL_FIRE_RANGE, tile
-- centres). The old line square stays; the scores pick the winner. No extra
-- square when that tile is the old centre or more than half of its square
-- is already scanned. Log: PLACE_LINE_EXTRA / PLACE_LINE_EXTRA_SKIP /
-- PLACE_LINE_EXTRA_BEST. false = the line square only (old rule). False in
-- PRESETS.mast and PRESETS.keel.
M.PLACE_LINE_CENTRE_OUT_OF_FIRE = true

-- PLACE_SC9_EUCLID_FIRE (bug fix 2026-12-05, 20261205_131558 bcb bot1
-- t=19847): sc9, the enemy pill term of the placement score, called a tile
-- "in danger" at Manhattan <= STRATEGIC_PLACE_ENEMY_PILL_DANGER_RANGE (7) to
-- the nearest live hostile / neutral pill. Pill fire is Euclidean <=
-- PILL_FIRE_RANGE (8): a tile (+5,+5) from a pill is in fire but got the
-- +40 sweet-spot bonus. true => in danger = Euclidean <= PILL_FIRE_RANGE
-- (tile centres) to any such pill; the term values do not change. false =
-- the Manhattan test (old rule). False in PRESETS.mast and PRESETS.keel.
M.PLACE_SC9_EUCLID_FIRE = true

-- Map-edge band. minesExistPos returns TRUE unconditionally inside it
-- (global.h MAP_MINE_EDGE_*), so the engine refuses ANY build there, mine or
-- not. Mirrored brain-side or an edge placement refuses forever with nothing in
-- the log to say why.
M.MAP_EDGE_BAND = 20

-- Placement trip flag (state._place_trip) -- one record per builder dispatch
-- for a placement, harvest or not. See VULNERABILITY_AND_BUILDS_PLAN.md,
-- "The trip flag" / "Harvest, then place".
M.PLACE_TRIP_ACCEPT_TICKS  = 5    -- LGM still aboard this long after the request:
                                  -- the engine refused it, clear (not_accepted)
M.PLACE_TRIP_MAX_TICKS     = 2000 -- builder never came back (40s): clear (timeout)
                                  -- so wait_for_lgm suppression cannot stick forever
M.HARVEST_RESUME_MARGIN_ABS  = 30   -- resume unless the tile's score fell by more
M.HARVEST_RESUME_MARGIN_FRAC = 0.15 -- than max(ABS, dispatch_score x FRAC)
M.HARVEST_RESUME_MAX_TICKS   = 25   -- resume request not dispatched within this
                                    -- many ticks (decide() early-returned every
                                    -- tick, e.g. water_build): drop it (stalled)

-- ── Follow-through: finish the build you harvested for (2026-09-02) ───────
-- While a HARVEST trip is live the builder is out of the tank, so
-- eval_place_pill_strategic's `actionable` gate (carried >= 1 AND
-- man == LGM_INTANK) returned nil and the placement row simply vanished from
-- the pool for the whole walk. The tank then took whatever won next -- at
-- 20260902_030233 bot2 t=37012 that was refuel_at_base 22 tiles away -- and
-- when the man came back with the wood the re-score had collapsed (311 -> 182)
-- because half of the placement score is measured from where the TANK stands
-- (strategic centre, spike base, nearest hostile pill). The harvest was thrown
-- away (HARVEST_DROP worse_than_margin) and placement restarted elsewhere.
--
-- So while the trip is live the placement keeps bidding, at a FLAT price: this
-- is not "drive somewhere and build", it is "stay where you already are until
-- the man gets back", which costs nothing but the wait. Where 25 sits, cheapest
-- first, in the band it competes against:
--   10    take_cover haul / panic floor (TAKE_COVER_HAUL_FLOOR)  -- BEATS us
--   20-30 a real attack_tank engage (TANK_COMBAT_BASE_COST 30)   -- BEATS us
--         (and goal_selection's "a normal place_pill_strategic must never
--          out-rank an attack_tank" clamp still applies to this row, so a live
--          tank fight takes the tank whatever the arithmetic says)
--   25    >>> PLACE_FOLLOW_THROUGH_COST <<<
--   30    defend_pill WATCH (DEFEND_WATCH_COST)                  -- loses
--   34    seek_trees at carry=1 (SEEK_TREES_BASE_COST 40 - 6)    -- loses
--   40    defend_pill REPAIR (DEFEND_REPAIR_COST)                -- loses
--   45+   refuel (REFUEL_BASE_COST floor; ~60-130 at 35 armour)  -- loses
--   60    attack_base / STRATEGIC_PLACE_BASE_COST                -- loses
--   120   calm take_cover (TAKE_COVER_CALM_MIN)                  -- loses
-- The row is pinned to this number AFTER the phase weight (place_strategic is
-- x3.0 in opening, x0.7 mid) for the same reason the number is flat at all --
-- a hold has no travel and no local phase preference to scale -- and it is
-- exempt from the influence x2/x0.5 like defend_pill: the trip tile's influence
-- is a property of the spot the pool already picked, not of standing near it.
M.PLACE_FOLLOW_THROUGH_COST = 25
-- How far from the trip tile the tank may hold while the man is out. Reuses the
-- builder's CALM dispatch range (REPAIR_DISPATCH_DIST_BASE, 5) rather than a
-- number of its own: being inside it is exactly the condition for the resume
-- dispatch to be a short walk for the returning builder. The tank does NOT
-- have to stand ON the tile -- the man is walking to it.
M.PLACE_FOLLOW_THROUGH_HOLD_DIST = M.REPAIR_DISPATCH_DIST_BASE
-- =========================================================================
-- take_cover (2026-09-01)
-- =========================================================================
-- A goal whose whole job is "stand somewhere less lethal".  Two field
-- incidents drove it (20260901_000042_1_loss_b6 bot3):
--   A t=11075 -- carrying 2 pills with a DEAD builder, two enemy tanks
--     closing.  The only "get out of here" reaction the brain had was a
--     BUILD (danger.should_panic_build), which returns false with "lgm_out"
--     when the builder is gone, so the bot stood still and then died 1v2.
--   B t=16625 -- full tank, one tile from a forest, parked inside an ANGRY
--     hostile pill's range for 130 ticks: defend_pill produced no bid
--     (heat blocked), attack_tank was gated by pill_crossfire, repair
--     needed the LGM, and the haul flee's destination picker rejected every
--     base as "empty" because a full tank needs nothing.
--
-- take_cover is ALWAYS evaluated and ALWAYS emits a pool row (pool 14), so
-- its score is visible even when it loses; when it genuinely shouldn't be
-- considered the row carries a reject reason instead of vanishing.
--
-- Per-tile safety, every term hand-computable from the printed row:
--   safety(t) = W_COVER*cover(t) - W_EXPO*expo(t)
--               - W_ENEMY*enemy(t) + W_ALLY*ally(t)
--   pick      = argmax over candidates of safety(t) - W_TRAVEL*travel(t)
--   margin    = safety(pick) - safety(here)
M.TAKE_COVER_W_COVER   = 8     -- per cover UNIT (danger.cover_weight sum, capped at
                               -- IMD_COVER_MAX/IMD_COVER_PER_UNIT = 3): one pill
                               -- inside 4 tiles is worth 8 safety points.
M.TAKE_COVER_W_EXPO    = 0.15  -- per point of threat.pill_at: an angry pill's ~204
                               -- at its centre costs ~30 (= one covering own pill
                               -- x4), a calm pill's 8 costs ~1.
M.TAKE_COVER_W_ENEMY   = 20    -- per danger.odds_weight unit of visible enemy tank:
                               -- one enemy inside 8 tiles (w 0.75) costs 15.
M.TAKE_COVER_W_ALLY    = 4     -- per odds_weight unit of visible allied tank: a
                               -- friend nearby helps, but a quarter as much as an
                               -- enemy hurts (we are the one being shot at).
M.TAKE_COVER_W_TRAVEL  = 0.6   -- per unit of smart_cost. Grass is 2.0/tile in
                               -- brain_pathfinder.c, so a 6-tile grass drive costs
                               -- ~7 points -- roughly one own-pill's worth of cover.
M.TAKE_COVER_MIN_MARGIN = 8    -- with NO trigger, only bid when the best tile is at
                               -- least this much safer than standing still (about
                               -- one covering pill); otherwise REJECT no_safer_tile.
-- ...but "safer" has to mean SAFER FROM SOMETHING. The margin is the sum of
-- four terms and two of them (cover, ally) are COMFORT: a tile that is merely
-- shaded by one more of our own pills, with the same zero incoming pill fire
-- and the same zero enemy tanks as where we stand, is not an escape. At
-- 20260902_000405 bot2 t=22561 the whole 12.0 margin was cover*8 + ally*4 with
-- expo and enemy identical at both tiles -- nothing was being avoided -- and
-- that calm bid still preempted a live defend on a pill being shelled at 5
-- hits/s. So the CALM branch (the one with no real-danger trigger behind it)
-- gates on the DANGER half only: W_EXPO * dexpo + W_ENEMY * denemy, i.e. the
-- harm the move actually avoids. The full margin still sets the discount.
M.TAKE_COVER_MIN_DANGER_MARGIN = 8  -- calm branch: how much AVOIDED HARM (pill
                               -- fire + enemy tanks) the pick must buy before
                               -- take_cover bids at all.
-- 2026-12-05 TAKE_COVER_CALM_LEVELS: the CALM take_cover bid scales with what
-- the tank has to lose (goals.lua M.take_cover_calm_level). Risk level 0 =
-- carry 0-1 and the builder alive (in the tank or out on a job); 1 = carry 2,
-- or the builder dead; 2 = carry 3+, or carry 2 and the builder dead.
-- Only the calm trigger changes; near-ring enemies always count in full.
--   A: far-ring enemy weight in the calm danger margin (here AND pick):
--      level 0 = FAR_W_L0, level 1 = FAR_W_L1, level 2 = IMD_ODDS_W_FAR.
--   B: 0 shells and a refuel_at_base row in the pool: level 0 = no calm bid,
--      level 1 = need L1_NO_SHELL_MARGIN, level 2 = need MIN_DANGER_MARGIN.
-- (20261205_115959 bcb bot1 t=5347: carry 0, 0 shells, two far-ring enemies
-- at 12 and 14 tiles = danger 10 >= 8, and calm cover 224 beat refuel 300.)
-- false = the old gate (PRESETS.mast and PRESETS.keel).
M.TAKE_COVER_CALM_LEVELS = true
M.TAKE_COVER_CALM_FAR_W_L0 = 0      -- level 0: far-ring enemies ignored
M.TAKE_COVER_CALM_FAR_W_L1 = 0.125  -- level 1: half of IMD_ODDS_W_FAR (0.25)
M.TAKE_COVER_CALM_L1_NO_SHELL_MARGIN = 12  -- level 1, 0 shells, refuel in pool
M.TAKE_COVER_BASE_COST = 60    -- untriggered/bad-ground bid before the margin
                               -- discount: loses to a real attack (20-30) and to
                               -- capture work, beats seek_trees filler at 34+.
M.TAKE_COVER_CALM_MIN  = 120   -- ...but a CALM bid (no haul, no panic, no bad
                               -- ground -- just a safer tile) may only ever beat
                               -- FILLER. 120 sits above the whole live band it
                               -- was preempting -- attack_tank engage (~20-30),
                               -- a defend rescue (100-300), a close repair
                               -- (<100) -- and below explore (500), so calm
                               -- cover is what you do when there is genuinely
                               -- nothing else. (seek_trees, 34 at carry 1, also
                               -- outbids it now; wanting wood while nothing is
                               -- shooting at you is the same kind of idle.)
                               -- calm cost = max(CALM_MIN, BASE_COST - K*margin),
                               -- so with BASE_COST 60 the discount is inert and
                               -- the calm bid is simply the floor -- deliberate:
                               -- the discount was what let the margin talk it
                               -- down into the live band in the first place.
M.TAKE_COVER_K         = 1.0   -- cost = max(1, BASE_COST - K * margin)
M.TAKE_COVER_HAUL_FLOOR = 10   -- the "get the cargo out" / "panic but cannot build"
                               -- floor. Below attack_tank's engage band on purpose:
                               -- when this fires, leaving IS the plan.
M.TAKE_COVER_BAD_GROUND_PILL_AT = M.TANK_COMBAT_DEFENDED_DANGER  -- 30 = "an angry
                               -- pill covers this tile"; same line attack_tank
                               -- disengages on, so the two agree about bad ground.
M.TAKE_COVER_SCAN_TICKS   = 10   -- reuse the last scan for this many ticks
M.TAKE_COVER_STICKY_TICKS = 500  -- keep a chosen tile this long (as pick_wait_spot)
M.TAKE_COVER_STICKY_DIST  = 12   -- ...unless the tank wandered further than this
M.TAKE_COVER_HOLD_RELEASE_MARGIN = 4  -- while holding, release once standing here is
                               -- within this much of how safe the pick looked
M.TAKE_COVER_PILL_NEIGHBOUR_RANGE = 15  -- own/allied pills within this many tiles
                               -- contribute their 8 neighbours as candidates
M.TAKE_COVER_BASE_TILE_RANGE      = 15  -- friendly base tiles within this many
M.TAKE_COVER_REJECT_COST = 1e8 -- sentinel for a rejected pool-14 entry: never wins,
                               -- but < 1e29 so the WINNERS strip still renders it
                               -- (same trick as REPOSITION_REJECT_COST)

-- defend_pill ARRIVED-but-heat-blocked "watch" bid. Previously that case
-- produced NO bid at all, which is how incident B ended up on seek_trees
-- inside an angry pill's range. Must LOSE to a real attack_tank (~20-30)
-- and to take_cover's haul floor (10), and BEAT seek_trees (40 - carry*6,
-- so 34 at carry=1).
M.DEFEND_WATCH_COST = 30

-- defend_pill ARRIVED-and-we-can-actually-FIX-it bid. The watch ladder had no
-- rung for "the shelling stopped, I am parked next to a chewed-up pill with the
-- LGM aboard and 23 trees". taking_damage blocks heat for DEFEND_DMG_FRESH_TICKS
-- (400 = 8 s), which drops the bid to WATCH and the defender then babysits a
-- 9/15 pill it could have healed. Priced BETWEEN watch (30) and heat (200):
-- repairing beats standing around, but a live attack_tank (~20-30) or a haul
-- flee (10) still wins, and the LGM interlock in builder.lua is what actually
-- decides whether the man leaves the tank.
M.DEFEND_REPAIR_COST = 40

-- ── sea-pill harvest (2026-09-01) ─────────────────────────────────────────
-- Dead pills sitting in DEEP SEA off a shore. capture_pill's deep-sea branch
-- prices a mine→crater→river→boat entrance instead of the old flat
-- `deepsea_no_boat` reject. See SEA_PILL_HARVEST_PLAN.md.
M.SEA_PILL_ENABLED            = true  -- master switch for the deep-sea branch of capture_pill
M.SEA_PILL_SCAN_PERIOD        = 50    -- ticks between full re-plans (matches the pool's own 50t CAPTURE_CAND cadence)
M.SEA_PILL_CLUSTER_RADIUS     = 3     -- dead sea pills within this many tiles are ONE harvest cluster (one boat trip takes them all)
M.SEA_PILL_ENTRANCE_MAX_DIST  = 12    -- how far from the cluster we will look for a water entrance S
M.PILLBOX_RANGE_WU            = 2048  -- pillbox.h PILLBOX_RANGE. util.c utilIsItemInRange is INCLUSIVE and euclidean
                                      -- in world units, so this is the exact circle a pill can fire into
M.SEA_COVER_MARGIN_CALM_WU    = 0     -- a CALM pill (anger < HEATED_ANGER) reloads slowly and has to notice us first:
                                      -- sail right up to its 8-tile line
M.SEA_COVER_MARGIN_HOT_WU     = 256   -- a HEATED pill is already firing on a short reload: keep one tile of buffer
                                      -- (covered radius 9.0 tiles instead of 8.0)
M.SEA_PILL_PILL_SAFE_RANGE    = 9     -- PILL_FIRE_RANGE(8) + 1, measured EUCLIDEAN (U.edist): every hostile/neutral pill
                                      -- this close to a cluster tile or a boat-path tile gets the line-of-fire test
M.SEA_PILL_ENEMY_TANK_NEAR    = 10    -- a visible enemy tank this close (EUCLIDEAN) to the cluster or the boat path rejects
                                      -- (or aborts) the harvest — a boat is one shell from dead
M.SEA_PILL_MIN_SHELLS         = 3     -- shells reserved to detonate the mine: one to land on it, +1 slack, +1 margin
M.SEA_PILL_MIN_SHELLS_FOREST  = 5     -- ...and more when a FOREST tile sits in the F->S lane: a shell dies on the first
                                      -- forest it meets and only turns it to grass (shells.c:803), so that one is wasted
M.SEA_PILL_FIRE_DIST          = 2     -- F sits exactly this many tiles from S: 512 wu > the 384 wu mine blast box
M.SEA_PILL_MAX_DETONATE_SHOTS = 4     -- give up (and replan) after this many shells at the mine
M.SEA_BOAT_TREES              = 20    -- LGM_COST_BOAT (lgm.h:54): a wall built on RIVER is a BOAT and costs 20 trees
M.SEA_MINE_TREES              = 1     -- LGM_COST_MINE (lgm.h:57): laying the mine itself costs 1 tree (plus 1 mine)
M.SEA_PILL_TREES_TOTAL        = 21    -- 20 + 1 — what a mine-then-boat entrance needs IN HAND before lay_mine may start
                                      -- (a live mine on our own shore while the LGM is off farming is the failure mode)
M.SEA_TREES_PER_FOREST        = 4     -- LGM_GATHER_TREE (lgm.h:61): one harvested forest tile yields 4 trees
M.SEA_TREES_RADIUS            = 12    -- forest is only counted as obtainable within this many tiles of S or of the tank
M.SEA_COMPONENT_BOX           = 16    -- BFS box (tiles either side of the cluster) for the connected-water scan
M.SEA_COMPONENT_MIN_WATER     = 3     -- the pills' water must hold at least this many tiles MORE than the pills themselves,
                                      -- or there is nothing for a boat to sail (a one-tile puddle is not a sea)
M.SEA_COMPONENT_MAX_TILES     = 1200  -- hard cap on that BFS so an ocean map cannot flood the whole grid each rescan
M.SEA_FLOOD_WAIT_TICKS        = 900   -- how long to wait after the mine goes off for the crater to flood to RIVER
                                      -- (floodfill.c counts FLOOD_FILL_WAIT down before it converts; it is not instant)
M.SEA_TREES_MIN_INFLUENCE     = 0     -- SUPERSEDED BY THE COVERAGE TEST (2026-09-01). sea_count_safe_forest used to
                                      -- require cpf.influence_at above this to call a forest tile harvestable. par2 bot3
                                      -- t=23410 showed why that is the wrong question: two hostile BASES owned the corner
                                      -- by influence, so a shore we were actively raiding with four pills aboard read as
                                      -- "no trees in territory" for the rest of the game. The gate is now "no live
                                      -- hostile/neutral PILLBOX covers the tile" (range + heated margin + line of fire,
                                      -- the same rule the boat uses for water). Nothing reads this value any more; it is
                                      -- left defined only so an old config that sets it does not become a nil-index.
M.SEA_PILL_TREE_LEG_PER_TREE  = 6     -- cost charged per missing tree for the seek_trees leg (≈ one LGM farm round trip / 4 trees)
M.SEA_NOGO_SPEED_CAP          = 16    -- info.speed cap (0..64) while covered water is near: a boat's turn RADIUS grows
                                      -- with speed (the turn RATE is terrain-fixed), so 52 overshoots a turn by ~1 tile
                                      -- and 16 by ~0.3. Slowing early is what keeps it out; braking late does not
M.SEA_NOGO_SLOW_RADIUS        = 1.5   -- tiles: within this of a covered tile, hold the cap
M.SEA_NOGO_HEADING_RADIUS     = 3     -- tiles: within this, never accelerate while turning hard
M.SEA_NOGO_TURN_BRADS         = 32    -- 32/256 = 45 degrees off the next waypoint counts as "turning hard"
M.SEA_NOGO_AVOID_PENALTY      = 30000 -- trace-time cost for covered water in the nav obstacle set: a wall in all but name
M.SEA_ROUTE_LOOKAHEAD         = 3     -- waypoints ahead on the safe water route the boat steers for while collecting
M.SEA_PILL_BOAT_STEP_COST     = 12    -- cost per boat-path tile when scoring candidate S tiles (river/boat terrain cost ≈ grass)
M.SEA_PILL_DANGER_W           = 2.0   -- weight on threat.pill_at along S and the boat path in the S score
M.SEA_PILL_COST_MULT          = 0.3   -- the pills are FREE, so the whole trip is priced at 30% of its travel
M.SEA_PILL_COST_FLOOR         = 5     -- ...but never below this, so a real fight beside us still wins
M.SEA_PILL_COMMITMENT         = 400   -- hysteresis bonus from lay_mine until the boat exists (a live mine on our own shore must be finished)
M.SEA_PILL_LEG_COMMITMENT     = 150   -- smaller surcharge for the NON-committed substates of a live plan (fetching a
                                      -- mine, farming the wood, driving to the firing spot). A plan with resource legs
                                      -- prices around 25 and loses to routine goals; without this the bot walks off
                                      -- mid-leg and starts over
M.SEA_PILL_ABORT_RECHECK      = 25    -- ticks between abort re-checks while holding at F
M.SEA_PILL_LOG_PERIOD         = 50    -- rate limit for SEA_REJECT lines
M.SEA_PILL_BLACKLIST_TICKS    = 1500  -- an S that did not flood is off the table this long
M.SEA_PILL_SUB_TIMEOUT        = 3000  -- no progress in a substate this long → abort and replan. The resource legs
                                      -- reset it on every tree/mine that arrives, so this only fires on a real stall
M.POOL_REJECT_COST            = 1e30  -- the ONE cost a rejected pool row displays. Shaping multipliers (influence x2,
                                      -- suicider, phase weight, hysteresis) skip it and it is pinned back before the
                                      -- sort, so FINAL_SCORES shows 1e30 instead of an unreadable 5e43
M.SEA_BASE_STOCK_STALE        = 3000  -- a base whose stock reading is older than this counts as "never read" when
                                      -- looking for mines: base stock is only reported first-hand up close, so an
                                      -- unvisited base must not read as empty (that cost sea_pills_D 500 ticks of
                                      -- explore while sitting 4 tiles from a base holding 90 mines)
M.SEA_PILL_CLAIM_RADIUS       = 3     -- an ally's deep-sea capture target claims every dead sea pill this close (same as the cluster radius)

-- =========================================================================
-- BEGIN pill-damage attribution + land capture clusters (2026-09-01)
-- Added for the 20260901_160325_1_par2 bot3 incident (t=17930-18600): six
-- free dead pills sat unclaimed for 700 ticks while defend/take_cover cycled
-- on a HEALTHY team pill that was only catching STRAY shells from a neutral
-- pillbox shooting at our tank.  Three rules, in one delimited block so the
-- whole change is greppable.
-- =========================================================================

-- --- Part 1: how scary is the thing that hit our pill? -------------------
-- Pillboxes only ever fire at TANKS (pillbox.c), so a shell that lands on a
-- team pill from an enemy/neutral pillbox is a MISS aimed at somebody else.
-- A tank shelling our pill is deliberate and will finish the job; a stray is
-- noise.  The factor scales the DISCOUNT the siege tier gives (see
-- defend_pill_score): 1.0 leaves the tier exactly as it was, 0.25 keeps only
-- a quarter of its urgency.
M.DEFEND_SRC_TANK_MULT       = 1.0   -- aimed tank fire: unchanged, the old behaviour
M.DEFEND_SRC_EPILL_MULT      = 0.5   -- enemy pillbox stray: half the urgency
M.DEFEND_SRC_NPILL_MULT      = 0.25  -- neutral pillbox stray: a quarter
M.DEFEND_WATCH_MIN_HP_FRAC   = 2/3   -- ARRIVED watch on non-tank damage only below this hp
                                     -- fraction: a 13/15 pill catching strays is fine

-- Shell -> source attribution (perception.lua).  A shell's muzzle is on its
-- own back-ray: walk BACKWARDS from where we see it and see whether a live
-- hostile/neutral pillbox sits on that line.
M.PILL_SRC_SHELL_RADIUS      = 3     -- tiles: a non-friendly shell this close to a team
                                     -- pill is logged as a possible hit on it
M.PILL_SRC_SHELL_WINDOW      = 90    -- ticks a logged shell sighting stays eligible to
                                     -- explain a hit (the hp drop is reported after the
                                     -- shell object is already gone)
M.PILL_SRC_ORIGIN_SLOP_WU    = 384   -- 1.5 tiles: how far off the back-ray a pillbox
                                     -- centre may sit and still count as the muzzle
M.PILL_SRC_PRESENCE_WINDOW   = 300   -- ticks: with NO shells seen at all, a hostile-tank
                                     -- sighting stamp this fresh means "tank fire"
M.PILL_SRC_LOG_MAX           = 8     -- ring size of per-pill shell sightings

-- --- Part 2: land dead-pill clusters ------------------------------------
-- Mirrors SEA_PILL_CLUSTER_RADIUS on land.  Six dead pills in one heap are
-- one errand, not six: price each member as its share of the trip.
M.CAPTURE_CLUSTER_RADIUS      = 3    -- dead pills within this many tiles chain into one cluster
M.CAPTURE_CLUSTER_DIVISOR_MAX = 6    -- cap on the divisor (a 20-pill heap is not 20x cheaper)
M.CAPTURE_CLUSTER_MIN_COST    = 5    -- the discount can never price a capture below this
M.CAPTURE_CLUSTER_SCAN_TICKS  = 50   -- guard re-scan cadence (5 shell sims per guard pill)

-- --- Part 3: hostile territory over the cluster -------------------------
-- The discount must not walk a tank into a fortress.  Count the live
-- hostile/neutral pillboxes that can actually put a shell on a cluster tile
-- (PILLBOX_RANGE + the heated margin AND a clear line of fire, the same test
-- the sea harvest uses) and price the cluster back up.
M.CAPTURE_CLUSTER_GUARD_MULT  = 0.75 -- surcharge PER covering pill (1 -> x1.75, 2 -> x2.5)
M.CAPTURE_CLUSTER_GUARD_MAX   = 4.0  -- cap: three or more guards is already a no-go
-- =========================================================================
-- END pill-damage attribution + land capture clusters
-- =========================================================================

-- =========================================================================
-- BEGIN armour-aware base pricing + IMMINENT BASE STEAL  (20260901)
-- =========================================================================
-- ENGINE FACTS (src/bolo/internal/bases.h, src/bolo/public/global.h):
--   BASE_FULL_ARMOUR   90   a base tops out at 90 armour
--   MIN_ARMOUR_CAPTURE  9   at or below 9 the base is DEAD / drive-on capturable
--   DAMAGE              5   one tank shell takes 5 armour off a base
--   BASE_TICKS_BETWEEN_REFUEL 1000  a base regains +1 armour / +1 shell /
--                           +1 mine once per 1000 ticks (basesUpdateStock)
-- So a FULL base is ceil((90 - 9) / 5) = 17 shells away from capturable, and a
-- base at armour <= 14 is ONE shell away.
--
-- WHAT THE BOT CAN ACTUALLY SEE.  basesGetItems (bases.c ~1649) FOGS hostile
-- base armour in the per-tick object scan: an enemy base reports direction = 1
-- ("alive") or 0 ("capturable"), never its armour.  That is why
-- world.bases[id].health for a HOSTILE base is only ever 0 or 1 -- reading it as
-- an armour number is wrong (allied bases do report armour/5, i.e. 0..18, which
-- is what makes the confusion so easy).
--
-- The REAL armour reaches a bot through EVENT_BASE_STOCK.  The server culls that
-- event to neutral/allied bases for HUMANS but sends every one of them to BOTS
-- (server_sim.c ~3667: `if (evType == EVENT_BASE_STOCK && !recipientIsBot)`), and
-- world.lua stores it as bases[id].obs_armour with bases[id].obs_tick (RAW
-- armour, 0..90; every writer stores this unit, see util.lua
-- base_armour_steps).  So
-- obs_armour/obs_tick is the ONLY armour source for a hostile base.  It is
-- emitted on CHANGE only, which means:
--   * while anyone is shelling the base it refreshes every hit (age ~0),
--   * an idle base below full refreshes once per refuel cycle (age <= 1000),
--   * a base at full armour/shells/mines never refreshes at all -- and that is
--     the safe direction, because "no reading" prices at FULL markup.
-- It also means a stale reading can only UNDERSTATE armour by the regen rate
-- (+1 per 1000 ticks); nothing but our own shells drives it down.
M.BASE_FULL_ARMOUR         = 90   -- bases.h BASE_FULL_ARMOUR
M.BASE_CAPTURE_ARMOUR      = 9    -- bases.h MIN_ARMOUR_CAPTURE
M.BASE_SHELL_DAMAGE        = 5    -- global.h DAMAGE (per shell, on a base)
M.BASE_FULL_SHELLS_TO_KILL = 17   -- ceil((90 - 9) / 5): the markup denominator

-- (1) ARMOUR-AWARE attack_base MARKUP.  ATTACK_BASE_EXTRA_COST is the flat
-- "attacking a base is an errand, not a stroll" surcharge.  It was flat, so a
-- base one shell from falling cost the same 80 as an untouched one.  It now
-- scales with the WORK LEFT: shells-still-needed / 17.  A stale reading decays
-- the discount linearly back to the full flat price over BASE_MARKUP_STALE
-- ticks -- old information must never make a healthy base look free, and the
-- decayed price can never drop below what the fresh reading would have paid.
M.BASE_MARKUP_STALE = 1200  -- = BASE_STEAL_OBS_STALE (was 500 = REFUEL_OBS_STALE).
                            -- 500 was half a base refuel cycle, and an idle
                            -- damaged base only re-reports once per
                            -- BASE_TICKS_BETWEEN_REFUEL (1000): base #8 at
                            -- 20260902_000405 bot2 t=22561 had a 560-tick-old
                            -- reading of 74 armour (13 of 17 shells left) and was
                            -- still priced as a never-seen full base. The reading
                            -- can only understate armour by +1 regen per 1000
                            -- ticks, so the wider window is the same safe
                            -- direction the steal already trusts.

-- FRIENDLY PILL COVER on an attack_base errand -- the mirror of the steal's
-- hostile coverage guard (refresh_base_steal: a base we can only reach down a
-- pillbox's line of fire is not a free base). Our OWN live pills within
-- PILL_FIRE_RANGE of the base tile, or of any tile on the straight approach we
-- would drive down, are doing part of this job already: they shell the base and
-- they shoot the tanks that come to defend it. Nothing priced that, so a base
-- sitting under one of our pillboxes cost exactly as much to attack as one deep
-- in their half. Each covering pill multiplies the ENGAGE half of the candidate
-- cost -- (armour-aware markup + threat), NOT the travel: a friendly pill does
-- not shorten the drive.
--
-- Unlike the hostile guard this is a RANGE test only, with no line-of-fire shot
-- sim. It is a discount, not a veto, so over-counting is the safe direction, and
-- the sim is the expensive half (5 shell sims per pill).
M.ATTACK_BASE_FRIENDLY_COVER_MULT  = 0.8  -- per covering friendly/allied live pill
M.ATTACK_BASE_FRIENDLY_COVER_FLOOR = 0.5  -- ...never below half, however many
M.ATTACK_BASE_LOG_CANDS            = 2    -- how many pool-7 candidates the
                                          -- P7_CANDS diagnostic line prints.
                                          -- finalize competes only the best;
                                          -- the runner-up is what tells you WHY
                                          -- the best won

-- (2) IMMINENT BASE STEAL.  A hostile base a shell or three from capturable,
-- sitting right next to us while we have the ammo to finish it, is not a normal
-- attack_base errand -- it is a free base.  Price it at a snap floor so it wins
-- the pool outright; the existing armour-0 IMMINENT capture then takes the
-- hand-off the moment the base falls.
--
-- NOTE ON THE ARMOUR NUMBER.  The brief for this change said "armour <= 3",
-- written in the allied /5 DISPLAY scale.  obs_armour is in ENGINE units, so the
-- same gate is 24 = MIN_ARMOUR_CAPTURE(9) + 3 x DAMAGE(5): three shells or fewer
-- from capturable.
M.BASE_STEAL_MAX_ARMOUR = 24   -- fresh-observed engine armour at/below which a
                               -- base is "one push" from falling (<= 3 shells)
M.BASE_STEAL_RANGE      = 6    -- tiles (U.rdist) from the tank to the base
M.BASE_STEAL_COST       = 10   -- snap cost floor in the attack_base slot. Sits
                               -- above capture's IMMINENT_CAPTURE_FLOOR (5) and
                               -- below refuel's REFUEL_BASE_COST floor (25).
M.BASE_STEAL_OBS_STALE  = 1200 -- max age of the armour reading the steal will
                               -- act on. Wider than BASE_MARKUP_STALE on
                               -- purpose: an idle damaged base only reports once
                               -- per BASE_TICKS_BETWEEN_REFUEL (1000), so a 500
                               -- window would blank a real steal for half of
                               -- every cycle. Safe because the only thing that
                               -- can have happened since the reading is +1 regen
                               -- per 1000 ticks (or someone else shooting it,
                               -- which only helps).
-- Guards. The steal must not be a way to drive into a pillbox's field of fire
-- for a cheap base, and it must not fire from a boat or on a nearly-dead tank.
M.BASE_STEAL_MIN_ARMOUR = 8    -- = IMMINENT_CAPTURE_MIN_ARMOUR: same tank-armour
                               -- floor the imminent capture already respects
M.BASE_STEAL_COVER_RANGE = 9   -- tiles: pill-scan radius for the coverage guard
                               -- (= SEA_PILL_PILL_SAFE_RANGE, PILLBOX_RANGE 8
                               -- plus a tile of heat margin)

-- (3) PANEL.  The pool grid lists every base candidate it has, cheapest first;
-- this caps how many rows the base pools render so a 16-base map stays legible.
-- The ACTIVE goal's row is always kept even when it falls outside the cap.
M.BASE_PANEL_MAX = 6
-- =========================================================================
-- END armour-aware base pricing + IMMINENT BASE STEAL
-- =========================================================================

-- ── stuck-dest blame gate (2026-09-01) ────────────────────────────────────
M.STUCK_DEST_BLAME_TICKS = 100 -- the stuck escalation only BLACKLISTS its destination when that
                               -- dest has been pursued continuously this long; the escape itself
                               -- always runs (par1b bot3 t=8533: 3 ticks of pursuit stamped a
                               -- fresh base "unreachable" for 600t on another base's evidence)

-- =========================================================================
-- BUILDER POOL — LGM side-quests as a parallel track (2026-09-02)
-- =========================================================================
-- The incident: 20260901_160325_1_par2 bot2, t=21071-21661. bot2 places its
-- own blocker p15 at (125,114) for a take on pill #10; p15 dies to return fire
-- at 21471; for the next 190 ticks the LGM sits idle IN THE TANK with 13 trees
-- about 6 tiles from the corpse while the tank (correctly) finishes the take.
-- At 21661 a 1.6 bot drives over p15 and takes it. A 4-tree LGM repair would
-- have converted a dead pill back into a live friendly one -- undriveable,
-- race over -- and it never had a chance to run, because builder dispatch is
-- slaved to the TANK's goal. The tank goal was right; the architecture lost
-- the pill.
--
-- Fix: a second arbiter for a second resource. The goal pool decides what the
-- TANK does; the builder pool decides what the MAN does. Scored candidates
-- compete every tick, the winner (if any) gets the one LGM, and the whole
-- thing is gated by an eligibility stack whose every denial is named.
--
-- What is NOT a pool row: walls, placements and sea legs. Those are goal-owned
-- work with no existence outside their goal (builder.set_mode still owns them
-- and pre-empts the pool by MODE, exactly as before).
-- =========================================================================
M.BUILDER_POOL_ENABLED = true   -- master switch; false = behaviour at the HARBOR tag

-- ── Leash ────────────────────────────────────────────────────────────────
-- How far from the TANK a side-quest target may sit. The man walks at roughly
-- BUILDER_POOL_GRASS_TICKS_PER_TILE per clear tile and dies to a single hit,
-- so the round trip is what is actually being bounded: 8 tiles out is ~128
-- ticks each way on grass, i.e. a ~5 s errand. Anything further stops being a
-- side-quest and becomes a reason to move the tank (that is the out-of-leash
-- repair_pill goal, below).
M.BUILDER_POOL_LEASH = 8
-- BUILDER_LEASH_EUCLID (2026-11-02, Andrew's order): every builder leash test
-- (the pool's farm/repair/spike-care reach and its 2 x leash collection,
-- builder_can_repair, the repair dispatch feeder) and every
-- PLACE_DISPATCH_MAX_DIST test (the long send in builder.lua, spike.second_ok,
-- the goals.lua focus hold, the focus_vote stand place search) measures
-- STRAIGHT-LINE distance (U.leash_dist), because the engine's builder walks a
-- straight line. Manhattan overstated a diagonal walk by up to 41%. The
-- values (8, 11, 15, and PLACE_DISPATCH_MAX_DIST 15) are unchanged. KEEL is true as well -- the change is for all
-- bots; the knob is only a rollback. false = the old Manhattan measure.
M.BUILDER_LEASH_EUCLID = true
M.BUILDER_POOL_GRASS_TICKS_PER_TILE = 16   -- = REPAIR_DEAD_GRASS_TICKS_PER_TILE
                                           -- (MAP_MANSPEED_TGRASS); only used for
                                           -- the fallback ETA when the walk sim
                                           -- declines to answer
M.BUILDER_POOL_LGM_MAX_TICKS   = 2000      -- walk-sim budget (matches every other caller)
M.BUILDER_POOL_LGM_STUCK_TICKS = 150
-- LGM_TRIP_REAL_START (bug fix 2026-12-05, 20261204_221649 bot1 t=8322):
-- when builder_pool.lgm_trip's walk sim from the centre of the tank's square
-- fails, walk again from where the engine puts the man
-- (danger.lgm_start_pos). false = the old centre-only walk; false in
-- PRESETS.mast and PRESETS.keel so MAST stays identical.
M.LGM_TRIP_REAL_START = true
-- With LGM_TRIP_REAL_START on, builder.spare_pill_panic reuses its
-- guard_build_spot verdict for this many brain ticks (the check runs every
-- tick while it holds, and each unreachable candidate costs two walk sims).
-- A new tank square, carry, threat square or take pill searches again.
-- Knob off: no cache.
M.LGM_TRIP_REAL_START_SPOT_CACHE_TICKS = 25  -- brain ticks (0.5 s)

-- ── The RETURN leg: where the tank will BE, not where it is (2026-09-06) ──
-- M.lgm_trip used to charge `2 x outbound`: the man walks out, and the walk
-- home is a mirror image of the walk out, as if the tank had waited on the
-- spot. It does not wait. It is a tank with a goal, and by the time the man
-- has finished building it can be a dozen tiles away -- so the mirrored return
-- leg is the wrong number in the one direction that matters: a forest AHEAD of
-- the tank and a forest BEHIND it price identically, and the pool picks the
-- one the tank is driving away from as often as not.
--
-- With this on, the return leg is walked to where the tank is predicted to be
-- after (outbound + LGM_BUILD_TIME) ticks, and
--     trip = outbound + LGM_BUILD_TIME + back
-- replaces 2 x outbound + LGM_BUILD_TIME.
--
-- ALONG THE ROUTE, NOT ALONG A STRAIGHT LINE (Andrew, 2026-09-06). The first
-- version extrapolated heading x speed, which is wrong for the case the change
-- exists to fix: a tank that is going somewhere TURNS, and a straight line off
-- its instantaneous heading walks it into the scenery. The bot already has the
-- answer -- state.pf.path_chain, the committed route steering is driving this
-- very tick -- so the prediction walks THAT, at the engine's per-terrain speed
-- caps, and stops at the horizon or at the route's end. Nothing is re-searched:
-- no A*, no Dijkstra, no second trace. See builder_pool.route_forecast for the
-- engine citations (bolo_map.h MAP_SPEED_T*, tank.c:2028 and :1614-1621,
-- server_sim_tick.c:319/766, luabrainshandler.c:1216) that establish
-- C.MAP_SPEED as world units per BRAIN tick, needing no conversion.
--
-- Fallbacks all land on the tank's CURRENT tile, which makes back == out --
-- the old number -- so a fallback costs information and never a candidate:
-- no usable route, a predicted tile the man cannot stand on, or a return walk
-- the sim cannot complete. The row prints which one happened (predsrc{} and
-- the pred computation segment).
--
-- HORIZON: 400 brain ticks, 8 s at the engine's 50 ticks/s. Approved by
-- Andrew 2026-09-06. It binds rarely by design -- an 11-tile repair round trip
-- is ~370 ticks -- so its job is to stop a very long errand extrapolating a
-- route the tank will have replanned twice over, not to trim ordinary ones.
M.BUILDER_POOL_RETURN_PREDICT = true
M.BUILDER_POOL_RETURN_PREDICT_MAX_TICKS = 400
-- How far the tank may be from the nearest point of state.pf.path_chain before
-- the chain is treated as somebody else's plan and the prediction falls back.
-- The chain's own first point is where the SEARCH started, which the tank has
-- since driven away from, so a snap is needed; 2 tiles is tight enough that a
-- chain left over from an abandoned goal cannot be mistaken for a live one.
M.BUILDER_POOL_RETURN_PREDICT_ROUTE_SNAP = 2
-- BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE (2026-12-08, Andrew, HELM): walk the
-- route steering drives THIS tick. state.pf.path_chain can be an old A*
-- trace: steering takes cpf.trace_path() (the last A* search, which stays
-- "done" until the next one) before the Dijkstra trace. Arena fwd_bias M2A
-- s1: a 1-tile A* search at t=1148 left path_chain = {109,126} for the rest
-- of the game, so every prediction said "no_route" and the man's chase after
-- the tank going east was never priced. On: a chain that does not hold
-- steering's next step (pf.next_mx/my) is replaced by the Dijkstra trace to
-- pf.dest when that holds it, else no prediction (builder_pool.live_chain).
-- On the tick the Dijkstra is rebuilt it has no trace (M2A s1: every
-- t = 1 mod 10); the last good trace to the same pf.dest serves then.
-- Off (MAST, KEEL) = path_chain as it is.
M.BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE = true
-- BUILDER_POOL_RETURN_PREDICT_CHASE (2026-12-08, Andrew, HELM): price the
-- walk back as a chase. The tank keeps driving its route while the man walks
-- back, paced only while it pulls away (LGM_PACE_ONLY_CHASING, 0.7 x his
-- speed as in steering.lua); back = when he catches it on the route, or
-- reaches the route end (builder_pool.chase_back). M2A s1 t=2154: back 57
-- (walk to the tank's square at out + build) against 231 really walked.
-- BP_DISPATCH: chase=<how>@(x,y) back_old= back_chase=.
-- Off (MAST, KEEL) = back is the walk to the tank's square at out + build.
M.BUILDER_POOL_RETURN_PREDICT_CHASE = true

-- ── Value: the front-distance clock ──────────────────────────────────────
-- A dead pill AT the contact line is ticking -- the enemy is right there and
-- will drive over it. One deep in our own rear can wait all game. The
-- influence map already knows where the line is (pill_portfolio.on_front_line
-- mirrors brainPathfinderFindFrontLine), so front distance is free: ring-scan
-- outward from the target until a front tile is found.
--
--   value = BASE[type] + FRONT_URGENCY * max(0, (FRONT_MAX - front_dist)/FRONT_MAX)
--
-- front_dist is in tiles, capped at FRONT_MAX (beyond which the clock has
-- stopped and the job is worth its base alone).
M.BUILDER_POOL_FRONT_MAX_TILES = 12   -- ring-scan cap; also the "clock stopped" distance
M.BUILDER_POOL_FRONT_URGENCY   = 120  -- value added to a job sitting ON the front line
M.BUILDER_POOL_VALUE_REBUILD   = 200  -- a 0-HP friendly pill: 4 trees turn a corpse the
                                      -- enemy can DRIVE OVER into a live pill they cannot.
                                      -- The single highest-leverage LGM errand there is.
M.BUILDER_POOL_VALUE_TOPUP     = 60   -- a damaged-but-alive friendly pill: real value, no
                                      -- race against a driver -- nobody can steal it
M.BUILDER_POOL_VALUE_FARM      = 15   -- opportunistic wood, at a full woodpile. No clock
                                      -- at all -- a forest is not going anywhere and
                                      -- nobody can steal it
-- ...but wood being the thing we are SHORT of is itself a reason to spend the
-- man, and at 15 flat the farm row could never clear MIN_SCORE even for a
-- forest one tile away (a 1-tile round trip already costs 26). So the row
-- earns its keep only when the woodpile is genuinely low:
--     value_farm = VALUE_FARM + FARM_URGENCY x max(0, FARM_LOW_TREES - trees)
-- The ceiling is deliberate arithmetic, not a coincidence:
--     15 + 12 x 12 = 159  <  VALUE_REBUILD (200)
-- so DEAD-PILL REBUILD OUTRANKS FARM ALWAYS, at any tree count, exactly as the
-- plan requires -- and it falls out of the numbers rather than a special case.
-- Above FARM_LOW_TREES the row still exists (always-show) and still loses,
-- leaving ordinary top-ups to decide()'s Priority 4 on-path farm, which is
-- strictly better at that job: it picks forest the TANK is going to drive past.
M.BUILDER_POOL_FARM_LOW_TREES  = 12
M.BUILDER_POOL_FARM_URGENCY    = 12
-- ── Four-wedge farm discovery (2026-09-06) ───────────────────────────────
-- Discovery used to offer exactly ONE farm row: the nearest forest tile in the
-- whole (2 x LEASH + 1)^2 square. The engine's LGM does not pathfind -- the
-- walk sim (brain_pathfinder.c lgmTravelTicksCore) replays a STRAIGHT LINE
-- with a crude slide and reports "stuck" when it cannot get through -- so the
-- nearest forest is routinely the WRONG one: put a building or a strip of
-- water between the tank and it and the single row reads `unreachable`, or
-- walks a slow scraping path, while a clear forest one tile further out in
-- another direction is never a candidate at all.
--
-- So the scan is split into FOUR 90-degree wedges centred on N, E, S and W
-- (boundaries on the 45-degree diagonals) and the nearest forest in EACH wedge
-- becomes its own row. Up to four rows, competing on the EXISTING farm score
-- -- no new term, no new weight: the trip cost the rows already pay is what
-- prices a blocked walk out of the running, and now there is something for it
-- to lose to.
--
-- 4 = four wedges. 1 = the pre-2026-09-06 single nearest tile, byte for byte
-- (the scan order, the distance metric and the tile-key tie-break are all
-- unchanged; with one bucket every tile lands in it and the same tile wins).
-- Any other value is read as 1.
M.BUILDER_POOL_FARM_SECTORS    = 4
-- BUILDER_FORWARD_BIAS (2026-12-07, Andrew): keep the builder ahead of the
-- tank, not behind it. builder_pool.travel_dir gives the tank's travel
-- direction: toward the route point BUILDER_FORWARD_PATH_TILES tiles ahead
-- (state.pf.path_chain), else the tank's heading when it moved in the last
-- 8 ticks, else none.
--   Farm rows: the trip cost (tripcost{}) x fwd{}, from the angle between
--     the travel direction and tank->forest: <= 45 deg x
--     BUILDER_FORWARD_FARM_AHEAD, 45-135 deg x 1.0, > 135 deg x
--     BUILDER_FORWARD_FARM_BEHIND.
--   Slow-terrain road (init.lua state.slow_build): of the tank's tile and
--     the next 2 route tiles that are slow terrain, the FARTHEST one the man
--     can walk to and build on (LGM_BUILD_TIME) before the tank gets there.
--     None: the tank's own tile, as before. Logs SLOW_BUILD_FWD on change.
-- false = the old rows and the old road tile. PRESETS.mast and PRESETS.keel
-- = false.
M.BUILDER_FORWARD_BIAS         = true
M.BUILDER_FORWARD_PATH_TILES   = 3     -- route point this many tiles ahead
M.BUILDER_FORWARD_FARM_AHEAD   = 0.7   -- tripcost x this, forest <= 45 deg ahead
M.BUILDER_FORWARD_FARM_BEHIND  = 1.5   -- tripcost x this, forest > 135 deg (behind)
M.BUILDER_POOL_TOPUP_PER_HP    = 6    -- + this per point of missing armour on a top-up, so
                                      -- a 4/15 pill outbids a 14/15 one
M.BUILDER_POOL_TOPUP_MIN_MISSING = 4  -- don't walk out for less than one tree's worth
                                      -- (PILL_REPAIR_AMOUNT) of damage
-- REPAIR_SMALL_TOPUP (Nov 19, board #241): the pool makes topup rows from
-- BUILDER_POOL_TOPUP_MIN_MISSING_SMALL missing hp instead of
-- BUILDER_POOL_TOPUP_MIN_MISSING. builder_pool.topup_min_missing() is the one
-- reader. builder_can_repair (the pool-5 hand-off, REPAIR_SPLIT) uses the same
-- minimum while the knob is on, so a pill the pool would not take is never
-- handed to it: it stays a repair_pill tank goal row. Spike, quick, seed and
-- ping rows keep their own rules. false = the old minimum and the old
-- hand-off (the default; KEEL and MAST had it). Like REPAIR_BOOST, ONLY for a bot
-- whose team has a human ally (util.human_ally_boost).
-- Default false (Nov 20 bench, DH-Oil Rig seed 3, 4 hard bots, forced human
-- ally): REPAIR_BOOST alone moved the share of damaged-pill time on repair
-- from 4.0% to 4.4% (+10%); with this knob too it was 6.5% (+63%), this knob
-- alone 7.3% (+83%). The target was about +20%, so only REPAIR_BOOST is on.
M.REPAIR_SMALL_TOPUP                   = false
M.BUILDER_POOL_TOPUP_MIN_MISSING_SMALL = 2
-- REPAIR_SPLIT_TOPUP_MIN_ALWAYS (Andrew, Dec 10 2026): builder_can_repair
-- (the repair_pill split) applies the pool's topup minimum for EVERY bot,
-- not only one with a human ally under REPAIR_SMALL_TOPUP. A live pill
-- missing less than BUILDER_POOL_TOPUP_MIN_MISSING gets no pool row, so the
-- split must not take the tank goal's row to INF for it: the repair_pill goal
-- keeps it, drives to the standoff point and sends the builder from there.
-- Case: debug session 20261209_235434_1_helm100c_g016 bot1, pill #3 at 12/15
-- (missing 3) from brain tick 10280 to 17643 (3.4-5.9 min). The goal won,
-- the split took the row to INF before the tank reached the standoff point,
-- and the pool had cands=0. The loop repeated about 25 times; never repaired.
-- Log: REPAIR_SPLIT ... KEEP small_topup missing=N min=M.
-- false = the old hand-off. PRESETS.mast and PRESETS.keel = false.
M.REPAIR_SPLIT_TOPUP_MIN_ALWAYS = true

-- ── Trip and danger: what the job COSTS ──────────────────────────────────
--   cost = TRIP_W * round_trip_ticks + DANGER_W * threat_at_target
--   score = value - cost           (higher is better; ties break deterministically)
-- TRIP_W is set so that the 8-tile leash edge (~256 ticks round trip on grass)
-- costs 128 -- roughly the whole front-urgency bonus. A job at the leash edge
-- therefore needs to be genuinely urgent to beat a nearer one.
M.BUILDER_POOL_TRIP_W   = 0.5
M.BUILDER_POOL_DANGER_W = 1.5   -- threat.at() at the target tile
M.BUILDER_POOL_MIN_SCORE = 20   -- below this the errand is not worth the man's time at all
                                -- (keeps the farm row from firing on every quiet tick)

-- ── Repair rows: damage, and TIME. Nothing else. (Andrew, 2026-09-05) ─────
-- The author's rule for repairing pills, verbatim: "it should linearly scale
-- so closer gets priority, but damage is the most important, up to 11 tiles.
-- The danger on the tile should not matter. The time to get there is what it
-- should count for 'distance' (close with lots of swamp in between will be
-- slower to repair than far but all road) -- it should easily beat any harvest
-- trees, unless you don't have enough trees to repair of course."
--
-- So a rebuild/topup row is priced by TWO numbers and no others:
--
--   score = REPAIR_HP_W x missing_hp - REPAIR_TRIP_W x round_trip_ticks
--
-- missing_hp = PILLS_MAX_HEALTH - hp, so a corpse is a flat 15 and the row
-- ranges 120 (the 4-hp minimum top-up) .. 450 (a corpse). No base constant, no
-- front-line clock, no threat term:
--   * the FRONT CLOCK is gone because damage already IS the urgency the clock
--     was standing in for, and mixing the two made a lightly-worn pill on the
--     line outbid a corpse in the rear;
--   * the DANGER term is gone by explicit instruction. The tile's threat does
--     not change how much the pill is worth or how long the walk takes.
-- Trip is the SIMULATED LGM WALK (brainPathfinderLgmTravelTicks), out and back
-- plus LGM_BUILD_TIME, which is the whole point of the rule: swamp/crater at 4
-- wu/tick is 64 ticks a tile against road/grass at 16 wu/tick = 16 ticks a
-- tile, so "4 tiles through swamp" (272t out) prices ABOVE "8 tiles on road"
-- (128t out) exactly as the author asked.
--
-- REPAIR_TRIP_W is half the old TRIP_W: at 0.25 an 11-tile road round trip
-- (~372t) costs 93, so a corpse at the leash edge (450 - 93 = 357) still beats
-- a 4-hp top-up under the tank's tracks (120). Damage first, distance second.
--
-- FARM: unchanged formula, and the crossover lands on the tree gate by itself.
-- A top-up is only affordable when trees - reserve >= 1, i.e. trees >= 5 with
-- the default base reserve of 4; at 5 trees the farm row is worth
-- 15 + 12 x (12 - 5) = 99, under the 120 a 4-hp top-up is worth before its
-- trip is charged. Every tree count at which a repair can be paid for is a
-- tree count at which the repair outranks farming. Below it the tree_reserve
-- gate refuses the repair and the farm row is what runs -- which is the
-- author's "unless you don't have enough trees to repair of course".
M.BUILDER_POOL_REPAIR_LINEAR = true   -- false = the pre-2026-09-05 formula
                                      -- (VALUE_REBUILD/TOPUP + front clock -
                                      -- TRIP_W x trip - DANGER_W x threat)
M.BUILDER_POOL_REPAIR_HP_W   = 30     -- score per point of missing armour
M.BUILDER_POOL_REPAIR_TRIP_W = 0.25   -- score per tick of simulated round trip
-- Repair reach. 11 tiles (same measure as BUILDER_POOL_LEASH: straight line
-- under BUILDER_LEASH_EUCLID, Manhattan without), for
-- rebuild and topup rows only -- the farm row keeps the 8-tile leash, because
-- opportunistic wood was never worth a longer walk. The walk-sim budget covers
-- it with room to spare: the slowest ground the LGM can cross is swamp/crater/
-- rubble at 4 wu/tick, i.e. 256/4 = 64 ticks a tile, so the worst 11-tile
-- straight-line trip is 11 x 64 = 704 ticks against a
-- BUILDER_POOL_LGM_MAX_TICKS budget of 2000 (which is charged ONE WAY -- see
-- M.lgm_trip). No raise needed.
M.BUILDER_POOL_REPAIR_LEASH  = 11

-- ── A SEEDED ROW COMPETES; the goal's own pill gets a nudge (2026-09-06) ──
-- The incident (20260905_231835_2_oilrig_2v2_repair_seed1, bot2, t=67922).
-- The tank held defend_pill on pill #5 at (139,142), 14/15 hp, and the goal's
-- own repair order seeded the pool with a ONE-hp top-up of it. That seeded row
-- scored 30 x 1 - 0.25 x 254 = -34, i.e. under MIN_SCORE and not worth the
-- walk -- but it sorted FIRST by construction, and its feeder goal also made
-- the pool read `mode_owned (suppressed/defend_pill)` for every other row. Ten
-- tiles away pill #13 at (123,139) was on 10/15 under fire, worth ~87, and it
-- never competed: `BP_DENY ... reason=under_fire(2t) ... score=-34`.
--
-- SEEDED_COMPETES makes the seeded row an ordinary row on the SCORE side: the
-- same formula, the same MIN_SCORE bar, the same ordering. It keeps exactly
-- the three waivers the seed is FOR (the mode gate, the leash and the tree
-- reserve, all three answered by the goal that seeded it) and loses the one
-- thing that was never justified -- sorting ahead of a better job, and closing
-- the pool to it. Closing it took two forms and both go: `goal.repair` stops
-- removing defend_pill from BUILDER_POOL_TRAVEL_GOALS, and the feeder goal's
-- own `reserve_eta = 0` ("my seeded job is pending, nobody else may take the
-- man", builder.lua) stops being charged to the rows it is competing against.
-- Either one alone still refused the 5-hp repair: with the mode gate opened
-- the first run of tests/seeded_repair_test arena A read
-- `BP_DENY ... reason=reserve(0 < trip 346) ... score=74`.
--
-- GOAL_PILL_BONUS is the tie-breaker that survives that change (Andrew, "20%
-- score boost"): the row whose pill IS the tank goal's target (defend_pill /
-- repair_pill, matched on goal.target_id) has its finished score MULTIPLIED by
-- this. The tank is parked there, the man is going home to that tile, and the
-- goal already decided that pill matters -- but it is now a 20% thumb on the
-- scale rather than an unconditional first place. It multiplies the whole
-- score, so a row that is already negative gets MORE negative, which is the
-- right direction: 1.2 x "not worth the walk" is still not worth the walk.
M.BUILDER_POOL_SEEDED_COMPETES = true   -- false = seeded sorts first, mode gate
                                        -- closes the pool behind it (pre-2026-09-06)
M.BUILDER_POOL_GOAL_PILL_BONUS = 1.2    -- x score for the tank goal's own pill;
                                        -- 1.0 = no bonus (the chip is not printed)
-- A HUMAN'S BOT-COMMAND PING ON ONE OF OUR LIVE PILLS (Andrew, 2026-09-24):
-- the bot(s) that TAKE that defend order multiply the pill's builder-pool
-- repair row by this, whatever their goal is afterwards.  It lasts BUILDER_POOL_PING_PILL_TICKS, or until the pill
-- is dead, fully repaired (PILLS_MAX_HEALTH), no longer ours, or a bot-command
-- ping lands on another of our pills (which takes over).  Where the goal-pill
-- bonus above also applies, the larger of the two is used, never both.
M.BUILDER_POOL_PING_PILL_BONUS = 2.0    -- keel 1.0 (KEEL had no ping bonus)
M.BUILDER_POOL_PING_PILL_TICKS = 500    -- keel 500 (10 s; moot with the bonus at 1.0)
-- THE PING DEFEND REPAIR (Andrew, 2026-09-26: "a bot ping on a friendly
-- pillbox to be defend but ALSO a 100% sure REPAIR once the tank is within say
-- 10 tiles of it").  The bonus above is only a weight on a 10 s clock, and the
-- repair feeder seeds only now and then: the ORDER INJECTED defend goal
-- (goals.order_goal, alarm mode) never carries goal.repair, and the pool's
-- own defend_pill row for the pill carries it only when defend_pill_score
-- picks its repair handoff (shelling quiet REPAIR_QUIET_TICKS, man aboard,
-- trees, no ally repair inbound) and the order pass keeps that row as the
-- held one.  A seeded dispatch then clears the defend goal.  With this on,
-- a bot that HOLDS a human's bot-command
-- ping defend order on one of our pills that is damaged (0 < hp < max) and
-- whose tank is within PING_DEFEND_REPAIR_RANGE tiles (straight line, the
-- DEFEND_ARRIVE_RADIUS metric) FORCES the pill's builder-pool row
-- (builder_pool.ping_force):
--   * it is sorted first, whatever any other row scores, and its printed score
--     is bp_raw + PING_DEFEND_REPAIR_BONUS so the panel shows it on top;
--   * it waives the leash, TOPUP_MIN_MISSING, the tree reserve (it needs one
--     tree, the engine's lgm_cost_pill_repair), the goal's reserve_eta, the
--     mode_owned gate, MIN_SCORE, the ping / goal-pill weight and the
--     take_blocker / friendly_fire / blocked / repos discovery guards;
--   * it KEEPS the man-safety gates: fire_exchange, under_fire (the tank hit
--     inside BUILDER_POOL_UNDER_FIRE_TICKS) and the shell gate (a shell-gated
--     forced row holds the man; no other job takes him), plus ally_repairing
--     and unreachable.  Armour at ARMOUR_CRITICAL (the order is paused) ends it,
--     and so does a live flee_to_base / refuel_at_base goal (reactive, so it
--     outbids the order: the tank is driving away and must not leave the man
--     behind on a job).
--   * NO WOOD (0 trees): step 1 is a forced harvest -- the farm row with the
--     shortest walk out is forced the same way (its path-safety gate kept);
--     the repair follows when the man is home with wood.
-- It lasts while the order holds, not on a clock, and repeats until full.
M.PING_DEFEND_REPAIR       = true   -- keel false (KEEL only had the weight)
M.PING_DEFEND_REPAIR_RANGE = 10     -- tiles, straight line; keel 10 (moot, master off)
M.PING_DEFEND_REPAIR_BONUS = 1000   -- points added to the forced row's printed
                                    -- score; keel 1000 (moot, master off)

-- ── Eligibility ──────────────────────────────────────────────────────────
-- Under-fire: NOT a single-tick test. perc.under_fire is "the danger field at
-- our tile is non-zero", which is true for most of a firefight's quiet moments
-- and false in the gap between two shells that are both aimed at us. The man's
-- risky moments are the two ENDS of the trip (departure and return splash), so
-- what matters is whether anything has actually connected or is inbound
-- RECENTLY. danger.tank_fire_age() stamps a clock on either evidence:
--   * armour dropped since last tick (state.took_damage_this_tick), or
--   * a hostile shell's closest approach lands inside SWERVE_HIT_RADIUS_WU
--     (danger.shells_incoming_near's own hit test).
M.BUILDER_POOL_UNDER_FIRE_TICKS = 100  -- 2 s: no hit and no inbound shell for this long
                                       -- before the man may leave. Deliberately longer
                                       -- than REPAIR_QUIET_TICKS (75, which is about a
                                       -- PILL going quiet) -- this one is about the TANK,
                                       -- and the tank is where the man starts and ends
M.BUILDER_POOL_RESERVE_MARGIN   = 40   -- ticks of slack the round trip must leave inside
                                       -- b.reserve_eta. A wall shield that finds the man
                                       -- still walking is the failure this prevents
M.BUILDER_POOL_TREE_RESERVE_EXTRA = 0  -- extra wood held back on top of the goal's own
                                       -- declared need (road_tree_reserve / _trees_for_walls
                                       -- / the sea plan). 0 = trust those numbers
M.BUILDER_POOL_PATH_DANGER = M.LGM_DANGER_MED   -- lgm_path_safe_enhanced threshold for the
                                                -- trip: same tier the repair dispatch uses

-- ── The shell gate (2026-09-06) ──────────────────────────────────────────
-- A HARD STOP, not a score term: at the moment the pool would dispatch, every
-- shell already in the air is flown forward tick by tick and the man is walked
-- forward alongside it, and if the engine's own LGM kill rule fires at any
-- tick the dispatch is refused FOR THAT TICK. The row stays a candidate --
-- next tick the shell has moved on and the same row goes.
--
-- This is not the danger field and it is not the under-fire clock. Those two
-- ask "is this a dangerous PLACE" and "have we been shot at LATELY"; this asks
-- the one question that has an exact answer: is that particular round, on that
-- particular heading, going to land on this particular man. See
-- danger.lgm_shell_gate for the engine rules it mirrors (lgm.c:1264).
M.BUILDER_POOL_SHELL_GATE = true
-- ENGINE ticks, and the horizon for BOTH halves of the prediction -- the shell
-- flight and the man's walk. 63 is the longest a shell can live
-- (shells.c shellLifeTicks = 1 + 8 x range - 5, at a pillbox's
-- PILLBOX_FIRE_DISTANCE of 8.375 tiles); a tank's own round lives 52. Past that
-- there is nothing left to predict, because there is no shell left.
M.LGM_SHELL_PREDICT_TICKS = 63
-- The engine's LGM blast radius, in world units: lgm.c lgmDeathCheckAtPosition
-- kills the man when the explosion is within MAP_SQUARE_MIDDLE of him (on a
-- tile that is not solid). global.h MAP_SQUARE_MIDDLE = 128. Not a tunable --
-- changing it makes the gate disagree with the engine.
-- This is the radius of lgm_blast_shape 0 ("Half-square circle"), the
-- classic shape before 2.2.2 (from 2.2.2 the classic shape is 2);
-- U.lgm_open_blast_catches picks the shape the game plays with.
M.LGM_SHELL_KILL_RADIUS_WU = 128
-- The other two lgm_blast_shape values (src/bolo/internal/lgm.h): 1, the
-- "Mac Bolo box", is |dx| < LGM_BLAST_MAC_BOX_HALF_WU and |dy| < that;
-- 2, the "Mac Bolo equivalent area circle", has the radius
-- LGM_BLAST_MAC_AREA_RADIUS_WU (256 / sqrt(pi), about 144.4, the box's
-- area). Engine facts, not tunables.
M.LGM_BLAST_MAC_BOX_HALF_WU = 128
M.LGM_BLAST_MAC_AREA_RADIUS_WU = 144
-- 2026-11-07: the builder blast shape every builder blast model uses (the
-- shell gate, the kill-builder aim and the blast check before a shot,
-- through U.lgm_open_blast_catches): 0 the half-square circle, 1 the Mac
-- Bolo box, 2 the Mac Bolo equivalent area circle. live_physics.lua group
-- BLAST (LIVE_PHYSICS_BLAST) sets it from the lgm_blast_shape rule each
-- think. With no rules sent, or with LIVE_PHYSICS or LIVE_PHYSICS_BLAST
-- off, it stays at this start value.
-- 2026-11-25: the start value is 2, the engine's classic shape from 2.2.2
-- (it was 0, the classic shape before 2.2.2). PRESETS.keel keeps 0.
M.LGM_BLAST_SHAPE = 2
-- 2026-11-07: the engine stops every shape at the pill_range rule (lgm.h
-- lgmBlastOpenGroundCatches): a builder further than this from the
-- explosion is safe. Classic 2048, far past every shape, so it changes
-- nothing. live_physics.lua group BLAST sets it from pill_range each think.
M.LGM_BLAST_PILL_RANGE_WU = 2048
-- The engine's shell-vs-tank hit zone, in world units: tank.h:102
-- TANK_HIT_RADIUS = 112 ("one-tile mid-radius (128) - 16 wu"), tested as a
-- CIRCLE by tankIsTankHitAtPosition. The shell gate uses it for one thing --
-- deciding that a round aimed at us ends on our hull -- so it is a mirror of
-- an engine constant, not a tunable.
M.TANK_HIT_RADIUS_WU = 112
-- 2026-11-14: the last check before the keys go out (danger.fire_block).
-- If the shell we would fire now will for sure kill our own builder, or an
-- ally's builder we can see, within FIRE_BLOCK_WINDOW_SECONDS, the fire bit
-- is taken off (held keys and taps). Movement keys stay. "For sure": the
-- map as it is now, the builder walks at his usual speed and is not
-- stopped. KEEL fired anyway (it shot its own builder while he repaired
-- the pill it was heating).
M.FIRE_BLOCK_FRIENDLY_BUILDER = true
-- 2026-11-14 (Andrew): our own builder walled in -- standing on a wall
-- square, or shut in a ring of walls -- can never walk home, and the bot sat
-- waiting for him. With this on, the brain finds that from its own map
-- (goals.lgm_walled_kind), the rescue override takes the goal at once (no
-- fire gate, no build-dispatch carve-out) and drives at him through the
-- walls. In a ring it shoots a ring wall and he walks out. On a wall square
-- the only freeing shot hits his own square and kills him, and
-- danger.fire_block lets that shot through: a dead builder parachutes back
-- to the tank. 2026-11-16: a builder on the square of a LIVE pillbox (any
-- owner) is the same case ("on_pill"): he cannot move, the tank cannot
-- drive onto the pill to fetch him, so the bot shoots the pill, the shell
-- kills him and he parachutes home. Only our OWN builder; an ally's builder
-- is still protected. KEEL and MAST: off (the bot waited).
M.LGM_WALLED_KILL = true
-- LGM_SEA_KILL (2026-12-13, hvm4 standstill scan): our builder on a deep
-- sea square while the tank is not in a boat. A builder dies where the tank
-- was (lgm.c lgmKill parachutes him to tankGetWorld), so one killed while
-- the tank sat in a boat lands on deep sea. His speed there is 0 unless our
-- tank is in a boat beside him (lgmReturnStepCore, lgmCheckTankBoat), so he
-- never walks home. The rescue path to his square failed every pass, the
-- goal flapped rescue_lgm / none and the tank sat for up to 12 minutes
-- (g16 p0). With this on, goals.lgm_walled_kind answers "on_sea": the
-- rescue drives to the nearest land square in shell range of him
-- (TANK_COMBAT_ENGAGE_RANGE squares) and shoots his square. Any shell burst
-- catches a builder on open ground (lgmBlastCatches), so he dies and
-- parachutes to the tank on land. Needs LGM_WALLED_KILL. KEEL and MAST: off.
M.LGM_SEA_KILL = true
-- LGM_NEARBY_NEEDS_OUT (2026-12-13, hvm4 standstill scan): the boat full
-- stop in steering.lgm_pace_cap ("builder nearby and we are in a boat: stop
-- so he can reach us") read state.builder.lgm_nearby, a flag only the
-- stranded check sets and only goal selection clears. With the builder back
-- in the tank and no replan clearing it, the flag stayed true and the boat
-- stopped dead: g41 p2 sat in its boat beside a sea pill for 320 s
-- (capture_pill collect). With this on, the stop and the "arriving soon"
-- exemption apply only while the builder is out walking. KEEL and MAST: off.
M.LGM_NEARBY_NEEDS_OUT = true
-- LGM_RESCUE_ROUND_OWN_PILL (2026-12-13, hvm4 g47 bcb p0, 62 s): our own
-- live pill stood between the stranded builder and the tank, so he could
-- not walk in, and the rescue path (pills are an overlay cost, not solid,
-- in the path grid) pushed the tank into the corner between that pill and
-- another of ours until the pill died. With this on, the rescue drives
-- round the pill on a 4-way route (no corner squeeze) to the nearest
-- square his straight walk reaches (steering.rescue_round_step), within
-- TANK_COMBAT_ENGAGE_RANGE squares of him. KEEL and MAST: off.
M.LGM_RESCUE_ROUND_OWN_PILL = true
-- LGM_STRANDED_BLESS_DISPATCH (Nov 21, Andrew: "Yes"): the stranded check
-- and loaded_no_lgm_eval give the walk-home sim the builder's job square as
-- the blessed square while he stands on it, with the engine's rule for which
-- orders bless (lgm_bless.lua, lgm.c lgmNewPrimaryRequest). Before, a builder
-- on the pill he just put down read "cannot move" and the tank drove off to
-- rescue him. A builder on a solid square that is not his job square (a pill
-- someone else put down on him) is still stranded. false = no bless (KEEL / MAST).
M.LGM_STRANDED_BLESS_DISPATCH = true
-- LGM_STRANDED_RECHECK (Nov 21, Andrew: "Yes"): while lgm_stranded is set,
-- run the same walk every 50 brain ticks and clear the flag when he can walk
-- home again (log LGM_STRANDED_CLEAR). Before, the flag stayed set until he
-- was back in the tank. false = the old way (KEEL / MAST).
M.LGM_STRANDED_RECHECK = true
-- LGM_FROZEN_FETCH (Dec 5 2026, shakedown 20261205_184430 oil, bot1: the
-- builder stuck on the edge of our own pill square for 32,000 ticks while
-- the bot waited; Andrew: "he just needs to drive up to it"). A builder out
-- walking whose reported place has not changed for LGM_FROZEN_TICKS brain
-- ticks is stranded, whatever the walk sim says (lgm_bless.update_frozen).
-- The flag holds until he is back in the tank or has walked more than
-- LGM_FROZEN_RELEASE_WU away, so the stranded recheck cannot clear it.
-- rescue_lgm then drives the tank to him and lgmReturn takes him in at
-- 128 wu. false = the old way (KEEL / MAST).
M.LGM_FROZEN_FETCH = true
M.LGM_FROZEN_TICKS = 150          -- 3 s; a job takes LGM_BUILD_TIME 20 ticks
M.LGM_FROZEN_RELEASE_WU = 384     -- 1.5 squares; the slide along a pill edge is less
-- How far the "prison" check looks from the builder, in map squares, each
-- way. 2 = a 5x5 box centred on him: the walkable floor he is shut in may
-- reach 2 squares from him, and a walkable square farther out means "not
-- walled". So a 3x3 floor always counts, a 4x4 floor counts when he stands
-- on one of its middle four squares, and a ring of walls round one square
-- (the usual prison) always counts. Approved by Andrew on 2026-11-14:
-- "even to like 4x4 would be plenty".
M.LGM_WALLED_BOX_RADIUS = 2
-- How far ahead the check looks, in seconds of game time (50 ticks each).
M.FIRE_BLOCK_WINDOW_SECONDS = 2.0
-- The engine tests a builder where he was one tick before the blast (a
-- bot's shell is rewound one tick). His place is tested on that tick and
-- this many ticks to each side of it, for the input delay.
M.FIRE_BLOCK_TIMING_SLACK_TICKS = 1
M.BUILDER_POOL_TREES_REBUILD = 4  -- = REPAIR_DEAD_MIN_TREES / LGM_COST_PILLREPAIR x 4
M.BUILDER_POOL_TREES_TOPUP   = 1  -- one tree = PILL_REPAIR_AMOUNT(4) armour
M.BUILDER_POOL_TREES_FARM    = 0  -- a farm trip SPENDS nothing, it brings wood home
-- BUILDER_DEAD_REBUILD_NO_BASE_RESERVE (bug fix, Andrew, 2026-12-05; debug
-- session 20261205_213607_4_shakedown_bcb bot0 t=75678): a builder-pool
-- rebuild row for a DEAD friendly/allied pill drops the base TREE_RESERVE
-- from its tree reserve check. The pills / goal / sea parts still count.
-- Rebuilding a dead pill is the job the base reserve keeps wood for; with
-- 5 trees, need 4 and base 4 the old check (5 - 4 < 4) refused it and the
-- pill stayed dead. Damaged-pill top-ups and other rows keep the full
-- reserve. Log BP_DEAD_REBUILD_RESERVE. false = the old rule.
-- PRESETS.mast and PRESETS.keel = false.
M.BUILDER_DEAD_REBUILD_NO_BASE_RESERVE = true   -- Andrew, 2026-12-05
-- BUILDER_PILL_REPAIR_NO_TREE_RESERVE (bug fix, Andrew, 2026-12-08; debug
-- session 20261208_222708_1_lenovo_watch_oil bot0): "Trees reserve should
-- never be a reason not to repair a pillbox." A builder-pool rebuild or
-- top-up row for a friendly/allied pill ignores the WHOLE tree reserve
-- (base, pills, goal and sea parts). It still needs its own trees_need.
-- Seen: BP_DENY job=topup (126,140) tree_reserve(8,11,4) at t=12250 and
-- job=rebuild tree_reserve(46,11,4) at t=12542, with 11 trees in the tank.
-- false = the old rule. PRESETS.mast and PRESETS.keel = false.
M.BUILDER_PILL_REPAIR_NO_TREE_RESERVE = true   -- Andrew, 2026-12-08

-- ── Substate classes ─────────────────────────────────────────────────────
-- ONE table, keyed by substate name (they are unique enough across goals that
-- a per-kind nesting would only duplicate rows). Two classes:
--
--   "travel"  the tank is driving, aiming at nothing, and nothing is aimed at
--             it as a consequence of what it is doing. The man may go, gated
--             by reserve_eta and the under-fire clock.
--   "fire"    the tank is in a shooting exchange. Shells detonating on or near
--             it splash the man at departure AND at return, which are exactly
--             the two ends of the errand. DENY, unconditionally.
--
-- Anything not listed DENIES (mode_owned). That default is deliberate: a new
-- substate should have to be classified on purpose, not inherit permission.
-- The LGM-work substates (ws_prebuild / ws_rebuild / build_walls / dispatch)
-- are absent because builder.set_mode has already turned them into a goal-tied
-- MODE by the time the pool is asked, and mode_owned names them better.
M.BUILDER_POOL_SUBSTATE_CLASS = {
  -- attack_pill, travel half
  plan_position   = "travel",
  approach        = "travel",
  gather_trees    = "travel",
  blitz_wait      = "travel",
  ws_prewait      = "travel",
  ws_advance      = "travel",
  ws_retreat      = "travel",
  detree          = "travel",
  navigate        = "travel",
  select_pill     = "travel",
  loiter          = "travel",
  curve_away      = "travel",
  post_engage     = "travel",
  disengage       = "travel",
  reposition      = "travel",
  -- capture_pill / sea, travel half
  collect_target  = "travel",
  collect         = "travel",
  pickup          = "travel",
  seek_trees      = "travel",
  entrance_plan   = "travel",
  wait_place      = "travel",
  -- fire exchange: every substate where a shell is in flight either way
  shoot_pill            = "fire",
  engage                = "fire",
  ws_engage             = "fire",
  charge                = "fire",
  swerve                = "fire",
  kill_hardline         = "fire",
  aim                   = "fire",
  in_range_aim          = "fire",
  in_range_aim_pre      = "fire",
  in_range_aim_finetune = "fire",
  in_range_position     = "fire",
  finish                = "fire",
  rush                  = "fire",
  close                 = "fire",
  heat_pill_aim         = "fire",
  heat_pill_position    = "fire",
  heat_pill_shoot       = "fire",
  heat_done             = "fire",
  reposition_shoot      = "fire",
}
-- Goal kinds that map to builder mode "suppressed" and carry NO substate, but
-- whose suppression is about keeping the man aboard for THIS goal rather than
-- about being in a fight. A defender parked and watching is the plan's
-- "defend-watch" travel class. A defender with goal.repair set was excluded --
-- that one is a pool FEEDER (it seeds the job directly), not a side-quest --
-- but under BUILDER_POOL_SEEDED_COMPETES it is NOT, because excluding it also
-- shut every OTHER row out of the pool behind a `mode_owned` the seed itself
-- had caused. The seeded row waives the mode gate on its own account; it no
-- longer imposes one on its neighbours.
M.BUILDER_POOL_TRAVEL_GOALS = { defend_pill = true }
-- Builder modes that are "idle-ish": no goal has spoken for the man, so the
-- pool may spend him freely. Everything else that is not "suppressed" is a
-- goal-tied working mode and denies with mode_owned.
M.BUILDER_POOL_IDLE_MODES = {
  opportunistic  = true,
  infrastructure = true,
  repair_nearby  = true,
}
-- Free builder on a land pill pickup, 2026-11-04. capture_pill used to give
-- the builder mode "gather", but a land pickup never sets need_trees, so the
-- gather step never ran and "gather" is not an idle mode above: the pool
-- answered mode_owned (gather) to every job (rebuild a dead pill, top up,
-- farm) for the whole drive. Recorded: print2_bot2.log t=10577 of
-- 20261103_230822_1_v5_anchor_helm_s205_part2of23, "owner=capture_pill/gather
-- elig=no: mode_owned (gather) cands=4 ok=0 trees=12/res=8".
-- true => a land capture_pill (no goal.sea) gives the builder mode
-- "opportunistic", the same as capture_base, so the pool may send the builder
-- on its jobs during the drive. The pool's own checks (under fire, fire
-- exchange, leash, tree reserve, claims) are unchanged, and the sea pickup
-- (goal.sea) keeps its own modes. Log effect: BUILDER_POOL lines read
-- owner=capture_pill/opportunistic instead of elig=no: mode_owned (gather).
-- false = "gather" as before. KEEL false.
M.CAPTURE_PILL_BUILDER_FREE = true
-- BUILDER_POOL_PLACE_NODISPATCH_IDLE (2026-12-14, HELM; hvm9 g18 bot1
-- t=9997-10105, pill #14 lost 4 tiles from an idle builder): while a
-- place_pill_strategic goal is in its no-dispatch state (builder.set_mode's
-- PLACE_PILL_SETMODE "-> no-dispatch": the tank is not yet close enough to
-- send, or no pill/man is aboard), the builder mode "place_pill_strategic"
-- counts as idle for the builder pool, the same as the capture_pill
-- exemption above. The pool may send the builder on its jobs (repair, top-up,
-- rebuild). The place goal re-checks the builder every tick: while the man is
-- out, set_mode answers no-dispatch, and once he is back the normal dispatch
-- runs. The pool's own checks (fire, leash, trees, claims) are unchanged.
-- Log: BUILDER_POOL ... owner=place_pill_strategic ... place_nodispatch_idle.
-- MAST / KEEL: false (mode_owned as before).
M.BUILDER_POOL_PLACE_NODISPATCH_IDLE = true

-- ── Builder sends: refuse only certain death (2026-11-04) ─────────────────
-- Andrew: "go through the code, meticulously, to all the places the LGM can
-- be sent out. I want the LGM blocked if it will get killed 100% for sure,
-- and I want it able to go out otherwise, even under heavy fire."
-- true => every place that sends the builder out (builder.decide's sites and
-- the builder pool's winner) refuses a send ONLY when danger.lgm_certain_death
-- says a shell already in the air will kill him on that exact errand. Every
-- refusal that was about shells, the under-fire clock, a fire_exchange
-- substate, an angry pill or a danger-field sample along the walk
-- (lgm_path_safe_enhanced, threat_at_tank, the place_pill man_path tile check,
-- the repair under-fire hold, the trepair "unsafe LGM walk") is skipped.
-- Refusals that are not about fire stay. The prediction is lgm_shell_gate's
-- model, with more of the engine in it: a shell also ends on another visible
-- tank (never its shooter's), on a base the brain can prove stops it, and on
-- expiry one tick after its last move; a tank's shell is tested against where
-- the builder was at each rewind 1 .. BUILDER_CERTAIN_DEATH_REWIND_MAX ticks
-- earlier (the engine's rewind; any one that kills counts), and a builder
-- back in the tank cannot die. No future shots are predicted.
-- Log effect: each refusal prints one line
--   BUILDER_CERTAIN_DEATH t=<tick> site=<site> dest=(x,y) shell from <src>
--   at +<n>t, <ending>
-- and the pool's BP_DENY reason reads "shell_will_hit (...)" as before.
-- Pool rows no longer read under_fire(...), fire_exchange:<sub> or
-- path_unsafe, and BUILDER_HOLD_UNDER_FIRE no longer prints.
-- false = the old checks, and the pool's shell check is lgm_shell_gate.
-- KEEL false.
M.BUILDER_SEND_CERTAIN_DEATH_ONLY = true
-- Proposal P1 (Andrew 2026-12-10): no builder send into a pill's predicted
-- shots. With BUILDER_SEND_CERTAIN_DEATH_ONLY the only fire check left on a
-- send was certain death (a shell already in the air), so the bot sent its
-- builder out between a pill's shots and lost it (turns_report g066; arena
-- p1_builder_out_under_pill_fire). On: every send (builder.lua send_refused,
-- the builder pool's winner gate) runs danger.pill_shot_predict over the
-- builder's trip (out, build, back): each live non-friendly pill's coming
-- shots at our tank (pillsUpdate fire cycle and range, pillsTargetTankMove
-- aim, our c-sim track or a still tank), plus the shells in the air, flown
-- by the certain-death shell model. A predicted blast that kills him =
-- refused; else sent, even under fire. Lag: info.ping_ms starts the trip
-- (ping + 10) / 20 ticks late and tries each fire tick +- half of that.
-- No tuning numbers: engine constants and rules only (see danger.lua).
-- Exempt: goal pill_place and the deep-sea pill harvest (sea_mine /
-- sea_boat). The forced place beside the tank (goal._place_forced) is
-- checked too (2026-12-11, hvm1211 g06 bot3 t4455: the drop sent him into
-- fire and he died); knob off, it is exempt as before.
-- Checked like every send (Andrew 2026-12-11): the forced wall-shield slot
-- of a pill take, the base shield sustain loop (+ farm), a quick repair of
-- a take blocker (pool row.quick) and the blitz blocker.
-- Log: BUILDER_PILL_SHOT_PRED t= refuse|close site= job= dest= pill=#id
-- shot_tick= hit_tick= miss_dist= how= lag= jit= trip= shells=, once per
-- refusal or close call; pool rows read BP_DENY reason pill_shot(...).
-- false = today's sends. KEEL / MAST false.
M.BUILDER_HOLD_UNDER_PILL_FIRE = true
-- Steer instead of refuse (Andrew 2026-12-10), with BUILDER_HOLD_UNDER_PILL_FIRE
-- only: when the prediction refuses a send with our tank on its nav path,
-- try this many other tank paths over the steer window (danger.lua
-- pill_shot_steer: away from the pill, then 90 degrees left and right, ...).
-- Each is the same c-sim + shot prediction. One with no predicted hit
-- (least tank damage first) sends him, and the tank drives that path for
-- the window or the trip, whichever is shorter; then its nav again. None:
-- refused. 0 = refuse only (the prediction alone). KEEL / MAST: the knob
-- above is off, so none.
M.BUILDER_SEND_STEER_PATHS = 2
-- The steer window in seconds (50 brain ticks a second).
M.BUILDER_SEND_STEER_SECONDS = 5
-- The steer kill margin in world units (256 = one square), with
-- BUILDER_SEND_STEER_PATHS >= 1 only: the shot prediction counts a blast
-- within the kill radius plus this of him as a hit. The real tank drives
-- up to a square off the c-sim track (p1 arena, 2026-12-10: a blast
-- predicted 0.87 squares from him killed him), so a near miss steers or
-- refuses. 0 = the kill radius only.
M.BUILDER_SEND_STEER_MARGIN_WU = 128
-- BUILDER_SEND_STEER_MARGIN_LAG (2026-12-13, Andrew: "lag-scaled it is!"):
-- true = the margin above grows with our command lag. A local bot (ping 0)
-- uses BUILDER_SEND_STEER_MARGIN_MIN_WU (64). Each lag tick adds the
-- distance the tank drives in one 20 ms move at top road speed
-- (BUILDER_SEND_STEER_MARGIN_LAG_SPEED_WU), up to BUILDER_SEND_STEER_
-- MARGIN_WU (128). lag ticks = floor((ping_ms + 10) / 20), as in
-- danger.lua pill_shot_predict. So 0 ms = 64, 40 ms = 96, 100+ ms = 128.
-- The margin covers both the builder kill zone and the tank hit zone
-- (BUILDER_SEND_STEER_MARGIN_TANK), in the send check and the builder-out
-- dodge. false = the fixed BUILDER_SEND_STEER_MARGIN_WU. KEEL / MAST: false.
M.BUILDER_SEND_STEER_MARGIN_LAG = true
-- The margin at no lag (2026-12-13, approved: 64).
M.BUILDER_SEND_STEER_MARGIN_MIN_WU = 64
-- Tank top road speed in world units per 20 ms move: the engine's
-- MAP_SPEED_TROAD (src/bolo/internal/bolo_map.h) and classic speed_road
-- (live_physics.lua). No brain constant held it, so it is named here.
M.BUILDER_SEND_STEER_MARGIN_LAG_SPEED_WU = 16
-- BUILDER_SEND_KILL_FROM_RULES (2026-12-12, Andrew: "Go ahead and use what
-- you think"): true = the builder-send shot prediction (danger.lua, the send
-- check and the builder-out dodge) takes its kill radius from the live
-- blast reach (U.lgm_open_blast_reach: the lgm_blast_shape rule, 144 under
-- classic rules), so the steer zone is 144 + BUILDER_SEND_STEER_MARGIN_WU
-- = 272. false = the old fixed LGM_SHELL_KILL_RADIUS_WU 128 (zone 256).
-- KEEL / MAST: false.
M.BUILDER_SEND_KILL_FROM_RULES = true
-- The steer margin on our tank too (Lead 2026-12-11, panic-drop arena,
-- brain t=10621): the prediction ends an enemy shell on our tank only
-- inside the tank hit radius of the c-sim track. The real tank drove 11
-- wu off that track in 12 ticks; the shell passed 118 wu from the track
-- (radius 112), hit the real tank and the blast killed him.
-- true => with BUILDER_SEND_STEER_PATHS >= 1 and the margin above > 0, a
-- shell that passes within the tank hit radius plus BUILDER_SEND_STEER_
-- MARGIN_WU of our tank's track is also tested as a blast there (it may
-- hit the real tank); it flies on, so its later ends are tested too.
-- false => only a shell inside the hit radius ends on our tank.
-- PRESETS.mast and PRESETS.keel = false.
M.BUILDER_SEND_STEER_MARGIN_TANK = true
-- A predicted pill shot ends at the first thing it hits, as the engine
-- does (Andrew/Lead 2026-12-11, base shield sustain false alarms; arena
-- ex2_bss_on brain t=775: 9 refusals "how=tank miss_dist=0.42"). The
-- prediction (danger.lua fly_shell) puts a pill's new shell where it
-- stands after its fire tick and tested squares only after each later
-- move. That first square was never tested: pill (101,132) shot at our
-- tank on the pad (102,131), the shell started on the wall square
-- (101,131), its first move took it to the pad square, and the
-- prediction flew it on to the tank, where the blast caught the builder
-- walking out to repair that wall. The engine (shellsUpdate, then
-- shellsCalcCollision on the moved shell) ends it on the wall; the
-- tank's armour did not drop.
-- true => a predicted pill shot is also tested on the square it stands
-- on after its fire tick (a live pill but its own, our tank or another
-- tank, a base that stops it, a wall, a half wall, a forest or a boat):
-- the shell ends there.
-- false => tested only after its first move (the old prediction).
-- Shells already in the air are tested as before (the engine has tested
-- the square they stand on). PRESETS.mast and PRESETS.keel = false.
M.PILL_SHOT_PRED_FIRE_SQUARE = true
-- The send margins as the engine kills (Andrew/Lead 2026-12-11, arena
-- ex2_bss_on: with the fire-square fix the base shield sustain sends were
-- still refused, by BUILDER_SEND_STEER_MARGIN_WU round a blast on the wall
-- square and round a blast on the tank's front edge).
-- true => with the margins on (BUILDER_SEND_STEER_PATHS >= 1 and
-- BUILDER_SEND_STEER_MARGIN_WU > 0) the kill test in the pill shot
-- prediction (danger.lua fly_shell) adds BUILDER_SEND_STEER_MARGIN_WU only
-- where the engine can kill him:
--   a. a blast on a solid square (a wall, a half wall, a live pill or a
--      base square, or a shell's hit on the pill, wall or terrain there):
--      no margin; only a builder on that square dies (lgm.c
--      lgmBlastCatches).
--   b. a hit on our tank ("tank", or "tank_near" with
--      BUILDER_SEND_STEER_MARGIN_TANK): the blast stays where the shell
--      stops, on the tank's side toward the shooter. The margin (for the
--      real tank off its c-sim track, and for his steps off his plan)
--      counts for a builder level with or in front of the tank's centre
--      along the shell's flight, and for one walking back into the tank; a
--      builder behind it, leaving by the back of the tank, is caught only
--      inside the blast area (hitRulesBuilderCaught).
--   c. any other blast on open ground: the margin as before.
-- false => the margin counts round every blast. PRESETS.mast and
-- PRESETS.keel = false.
M.BUILDER_SEND_MARGIN_EXACT = true
-- BUILDER_STEER_NO_DEST_SQUARE (2026-12-11, Andrew; ex9 lag200 bot0 t=1175:
-- a steer verdict sent him to repair the shield wall, the next think
-- refused the same send, and a pill shell landed on that wall square at
-- the predicted hit tick and killed him). true => when the nav-path
-- prediction's hit is a square hit (wall, pill, base, terrain) on the
-- job's own square, no steer candidate is tried: the send is refused.
-- He stands on that square for the whole job, and a hit there kills him
-- there only (BUILDER_SEND_MARGIN_EXACT); a steer miss on it hangs on
-- a few ticks of the tank's start. Log: BUILDER_PILL_SHOT_PRED ... refuse
-- ... nosteer=dest_square. false => steer candidates as before. KEEL /
-- MAST: false.
M.BUILDER_STEER_NO_DEST_SQUARE = true
-- Builder sim with our tank's own moves (Andrew/Lead 2026-12-11; the
-- panic_drop_tank_shell deaths: an enemy shell hit our tank after the send
-- and pushed it off its track, the tank then drove off (flee_to_base), and
-- the next shell missed the tank and landed on the builder's way home).
-- true =>
--   1. knockback: the send check (danger.lua pill_shot_predict and
--      lgm_certain_death) flies each shell in the air at our tank's track;
--      a predicted hit pushes the track from the next tick on with the
--      engine's WinBolo push (tank.c tankShellKnockback: tank_slide_step
--      along the shell angle, the magnitude losing (m >> tank_bump_decay_
--      shift) + 1 each tick; a new hit replaces the push). Then the other
--      shells fly at the pushed track, and his walk home follows it.
--   2. own move: while our builder is out, the same sim runs every
--      BUILDER_OUT_RESIM_EVERY ticks and once when the tank's goal changes,
--      with his walk from where he is now and the track of the tank's plan
--      then. If a shell in the air kills him, the tank keeps the old
--      (shield) path until the next run (BUILDER_MOVE_VETO).
-- false => the track has no push and the tank takes any new plan.
-- PRESETS.mast and PRESETS.keel = false.
M.BUILDER_SIM_TANK_MOVE = true
-- BUILDER_OUT_RESIM_HORIZON / BUILDER_OUT_RESIM_EVERY (Andrew 2026-12-11,
-- BUILDER_SIM_TANK_MOVE part 2): while our builder is out, the sim looks
-- HORIZON ticks ahead (his whole return and the tank's plan) and runs every
-- EVERY ticks, plus once when the tank's goal changes. Brain ticks, as the
-- send-steer window (BUILDER_SEND_STEER_SECONDS x 50). The capacity tier
-- row's bo_resim_iv (BRAIN_CAPACITY_LEVELS) wins over EVERY when
-- BUILDER_OUT_DODGE is on (5 at every tier); with it off, EVERY runs.
-- HORIZON 100 (2 s) since Andrew 2026-12-11 ("every 5 ticks a 2 s
-- forward sim"); PRESETS.mast and PRESETS.keel keep 250.
M.BUILDER_OUT_RESIM_HORIZON = 100   -- 2 s
M.BUILDER_OUT_RESIM_EVERY   = 50    -- 1 s
-- BUILDER_OUT_DODGE (Andrew 2026-12-11; BUILDER_SIM_TANK_MOVE part 2):
-- while our builder is out, each re-sim (every bo_resim_iv ticks) tests
-- the tank's plan with the full send-check prediction: the shells in the
-- air and the pills' coming shots (pill_fire_ticks / pill_aim), flown at
-- the tank and at our builder (his walk home to the tank's track; the kill
-- radius plus BUILDER_SEND_STEER_MARGIN_WU). Each shell that hits the tank
-- pushes its track as the engine does (tankShellKnockback, and the
-- building nudge stops it; the c-sim's engine push). When the plan kills
-- him, the sim tests 4 inputs held from the tank's heading now: straight
-- (accelerate), left and right (turn hard, accelerate), brake (to a stop;
-- no reverse). The tank holds the first clean input (the least tank damage
-- in the c-sim on a tie) until the next run; none clean: the input whose
-- kill is latest. When the plan is clean again, normal driving resumes.
-- Log: BUILDER_OUT_DODGE. false => the old re-sim (shells in the air on
-- the plan only, and the lock on the old path), every
-- BUILDER_OUT_RESIM_EVERY ticks.
-- PRESETS.mast and PRESETS.keel = false.
M.BUILDER_OUT_DODGE = true
-- BUILDER_OUT_DODGE_PLAN_FALLBACK (Fable review round 7, finding 5). When
-- the plan kills our builder and no held input is clean, the old pick took
-- the input whose kill is latest among the inputs only, so it could swap to
-- an input that kills him sooner than the plan. true => the plan's kill
-- tick is the mark to beat: an input is picked only when its kill is
-- strictly later; else the plan is kept (rule "keep"; C:
-- brainWorldSimDodgePick, Lua: danger.lua M._bod_pick). No new numbers.
-- false => the old pick. PRESETS.mast and PRESETS.keel = false.
M.BUILDER_OUT_DODGE_PLAN_FALLBACK = true
-- LGM_DISPATCH_KEEP_SEEN (Andrew 2026-12-12, "Yes, fix it"; arena
-- ex9_lag_on with -brain-lag-ms 100, brain t=951-1006). The dispatch
-- record (state._lgm_dispatch, init.lua) was cleared 1 + D thinks after
-- the order (D = quick_repair.lag_d, the key delay) while the builder still
-- read as in the tank. Under lag the brain sees him leave later (the order's
-- trip plus the view's age), so the record was gone before he was seen out:
-- every builder-out model then took the "back" branch (no walk out, no stand).
-- true => the record stays until the brain has seen the builder out on that
-- errand (danger.fire_block own.seen_out) and back in the tank. An order he
-- never acts on is cleared at 1 + D + the view's age in thinks (info.ping_ms
-- split as the engine does: ((ping + 10) / 20) / 2, the pill shot
-- prediction's `down`). No new numbers. false => the old clear.
-- PRESETS.mast and PRESETS.keel = false.
M.LGM_DISPATCH_KEEP_SEEN = true
-- BUILDER_SIM_STUCK_BLESS (Andrew 2026-12-12; arena ex9_lag_on). In the
-- builder-out sims' walk home ("back": no stand left), a builder on a
-- square with man speed 0 (the wall he just built) never moved when no
-- blessed square was set: the sim kept him on the wall square, a pill shell
-- that clipped it "killed" him, and the dodge drove the tank off its base.
-- The engine blesses his job square (lgm.c lgmMoveAway), so he walks off it
-- at man_speed_refuel_base. true => in the walk home, when no blessed square
-- is set and his own square has man speed 0, that square is blessed (C:
-- brain_worldsim.c wsim_dodge; Lua: danger.lua walk_home and fb_timeline).
-- No new numbers. false => the old walk (he stays). PRESETS.mast and
-- PRESETS.keel = false.
M.BUILDER_SIM_STUCK_BLESS = true
-- BUILDER_OUT_DODGE_SHIELD_HOLD (Andrew 2026-12-12; arena ex9_lag_on).
-- While the tank is parked on a base shield park point (steering.lua
-- bsc_park_target: goal._bsc_park live and goal._bsc_arrived, the tank on
-- that base), builder_move_veto does not run the builder-out dodge: the
-- tank holds its covered park point. The base shield send already times the
-- builder's trip to the pill's shots (BUILDER_PILL_SHOT_PRED). No new
-- numbers. false => the dodge runs there too. PRESETS.mast and PRESETS.keel
-- = false.
M.BUILDER_OUT_DODGE_SHIELD_HOLD = true
-- Send-steer lock guard (Andrew/Lead 2026-12-11; g06 bot2 brain t=7278-7515).
-- A safe send with pill shots on the nav path locks the tank onto the
-- c-sim track (danger.lua pill_send_check) for the trip. In g06 the track
-- came from the previous goal's nav chain (the attack_pill route to its
-- shoot square, the tank's own square): the new goal's search was still
-- running. The tank parked there for 237 ticks under pill #3 and lost 10
-- armour. true =>
--   1. our_track_long gives no track (the tank stands, as with no chain)
--      while the nav chain was traced to another square than the nav
--      destination now (a stale chain), so no lock is made from it;
--   2. a send-steer lock ends when the goal changes kind, target or square;
--   3. a send-steer lock ends when our armour falls below its value at the
--      lock.
-- Log: SEND_STEER_DROP t= why=goal|armour, TRACK_STALE_CHAIN t=.
-- No new numbers. false = the lock holds to its window end. KEEL / MAST:
-- false.
M.BUILDER_SEND_NAV_LOCK_GUARD = true
-- SEND_STEER_YIELD_SWERVE (2026-12-12, Andrew's bug report: g13n np9, the
-- tank died at brain 1,814 and did not dodge). The swerve armed at brain
-- 1,712. At 1,717 a builder topup send needed a steer candidate, and its
-- send-steer lock took the steering from the swerve until the armour drop
-- at 1,767. The swerve's turn ticks ran out under the lock, so after it the
-- swerve drove straight down the shell line. true =>
--   1. while an attack_pill swerve runs, a send that needs a steer
--      candidate is refused (danger.pill_shot_steer tries none);
--   2. while it runs, a safe nav-path send makes no send-steer lock;
--   3. a send-steer lock ends when a swerve starts (SEND_STEER_DROP
--      why=swerve).
-- No new numbers. false = the lock steers during a swerve. KEEL / MAST:
-- false.
M.SEND_STEER_YIELD_SWERVE = true
-- SEND_STEER_FOLLOW_AHEAD (2026-12-12, same g13n np9 death). The lock
-- follows its track by driving to the track square 2 past the one nearest
-- the tank. The np9 track went (136,119) (135,119) (136,119) (136,118):
-- the nearest was always the first (136,119), and 2 past it was
-- (136,119) again, the tank's own square. The tank braked there for 50
-- brain ticks (1,717-1,767) in the shell line. true => the nearest square
-- is searched only from the last one found (the tank never goes back on
-- the track), and a target on the tank's own square moves to the next
-- track square. No new numbers. false = the old pick. KEEL / MAST: false.
M.SEND_STEER_FOLLOW_AHEAD = true
-- The rewinds the certain-death check tries for a tank's shell: r = 1 .. this.
-- The engine rewinds a human's shell by his measured view age (up to
-- LAG_COMP_MAX_TICKS 14), minus SHELL_LGM_REWIND_LESS 1 against builders; the
-- brain cannot see his lag, so the shell counts as a kill when it kills the
-- builder at ANY r. A safety margin: a larger value gives more refusals, not
-- fewer. 13: a 260 ms ping gives view age (260 + 20) / 20 = 14, minus 1
-- against builders = 13. 1 = a bot's exact rewind (the old check).
-- A pill's shell is always r = 0. Log effect: BUILDER_CERTAIN_DEATH and the
-- quick repair's death text show the r that kills (rewind=3 of 1..13). KEEL 1.
M.BUILDER_CERTAIN_DEATH_REWIND_MAX = 13
-- 2026-12-05 (shakedown BCB bot0, tick 801): a pill shell chased our tank as
-- it drove south. The certain-death check held the tank still, so it saw the
-- shell hit the hull 4 ticks early, far from the builder; the real hit came
-- beside him and killed him. true => when a shell not ours flies within
-- LGM_SHELL_HULL_TRACK_NEAR_WU of our tank, danger.lgm_certain_death runs the
-- c-sim once that tick to drive the tank along its nav path
-- (state.pf.path_chain) and tests our hull at each shell tick where the tank
-- will be then. The blast test on the builder is the same. Other tanks still
-- stand still. false => our tank stands still (the old check).
-- Log line: LGM_HULL_TRACK (shell id, end tick, end point, hull, builder).
-- PRESETS.mast and PRESETS.keel = false.
M.LGM_SHELL_HULL_TRACK = true
-- How near (world units) a shell's straight path must come to our tank
-- before LGM_SHELL_HULL_TRACK runs the c-sim. 768 = 3 squares.
M.LGM_SHELL_HULL_TRACK_NEAR_WU = 768
-- 2026-12-10 (helm100c_g016 bot0, tick 3253): the builder went to farm the
-- forest (142,120) while the tank fled north. A pill shell ran out beside
-- him at 3304 and killed him; the certain-death check let him go. Its walk
-- was not the engine's: it walked the forest at 16 (the engine: 8), it
-- walked him home the same steps in reverse to where the tank stood, and
-- it had him in the tank 5 ticks before the shell ended. The engine walks
-- him straight at the moving tank and takes him in only within 128 of it.
-- true => danger.lgm_certain_death walks him as lgm.c does: the target
-- square is blessed only when its man speed is 0, he stands
-- rules.lgm_build_ticks for every job, then walks home at the tank's place
-- each tick (its nav path, M.our_track, or where it stands when it has no
-- path), and he is out until within 128 of it on each axis. A shell's end
-- of life is tested on its last move tick too (the server's builder check
-- in that game tested him there). The forest he farms stops no shell after
-- his stand (it is grass then). false => the old walk.
-- 2026-12-10 (later): the caller names the job (farm, road, wall, boat,
-- mine, pill, repair). The target square is as the job leaves it from his
-- arrival tick (lgm.c lgmDoWork runs on arrival, before the stand): a farm
-- is grass, a road a road, a wall a building, a pill or a repair a live
-- pill, a boat a boat; a mine leaves the forest, and it stops shells. A
-- road, wall or pill order on a forest is a farm (lgmCheckNewRequest).
-- Every job stands rules.lgm_build_ticks (the engine has one time). No job
-- named: as above. danger.lgm_shell_gate walks him the same way (EW.begin).
-- Callers that name the job: the builder pool (row.type), the quick repair,
-- the blitz blocker, and builder.lua's send_refused (each send site's job,
-- builder.lua SEND_SITE_JOB; 2026-12-10, PR #664 review round 6).
-- Log effect: BUILDER_CERTAIN_DEATH ends walk_home=track or walk_home=still,
-- then job=<kind> when the job is named.
-- PRESETS.mast and PRESETS.keel = false.
M.BUILDER_CERTAIN_DEATH_ENGINE_WALK = true
-- 2026-12-11 (hvm1211 g06 bot3, brain tick 4455): the forced pill drop sent
-- the builder while an enemy tank's shell was one tick from our tank. The
-- shell landed beside him and killed him. The check tests a tank's shell
-- against where he was r = 1 .. REWIND_MAX ticks before the blast, and it
-- had him in the tank on errand tick 0, so a blast on tick 1 was never
-- tested on him. The engine puts him down on the send tick.
-- true => danger.lgm_certain_death and danger.pill_shot_predict (the
-- BUILDER_HOLD_UNDER_PILL_FIRE check, also under ping lag) have him at his
-- start place (danger.lgm_start_pos) on errand tick 0. Ticks before 0: in
-- the tank. The world sim (brain_worldsim.c) already has him out on the
-- dispatch tick; danger.lgm_shell_gate never asks tick 0.
-- false => in the tank on errand tick 0 (the old check).
-- PRESETS.mast and PRESETS.keel = false.
M.BUILDER_CERTAIN_DEATH_OUT_AT_SEND = true
-- 2026-12-11 (hvm1211 g06 bot2, brain tick 9307): a quick repair sent the
-- builder while a pill shell aimed at our tank was in flight. Our tank was
-- stuck on rubble facing south, away from its path. The hull track
-- (LGM_SHELL_HULL_TRACK, danger.our_track) drove it straight down the path
-- with no turn, so the shell missed the predicted hull and the check let
-- him go. The real tank stayed put; the shell ended on it beside him and
-- killed him.
-- true => danger.our_track runs the c-sim with real turn on
-- (cworldsim.set_real_turn, as danger.our_track_long does): the tank turns
-- from its heading at the terrain's turn rate under the turn speed cap,
-- and moves on its 16-way heading. false => it heads straight down the
-- path (the old track). The certain-death check and its walk home use it.
-- PRESETS.mast and PRESETS.keel = false.
M.BUILDER_CERTAIN_DEATH_TURN_TRACK = true
-- 2026-12-07 (shakedown Oil, 20261207_020756_1 bot0, tick 2790): a pill's
-- shell flew into the forest square the builder stood on and killed him. The
-- engine counts a shell's hit on a forest or a boat as a hit on that square
-- (shells.c outSquareHit): the shell stops there, and a builder anywhere on
-- the square dies. danger.lgm_certain_death has a check for this since
-- 88e98ee50 (Nov 7), but that check reads C.BLAST_TERRAIN_SQUARE_HIT, and
-- this constant was never set, so the shell flew on through the forest in
-- the prediction and the send was allowed.
-- true => a shell ends on a forest or a boat square in the certain-death
-- prediction, and the builder test uses the square rule (how "terrain").
-- false => the shell flies through (the old check). Log effect: more
-- BUILDER_CERTAIN_DEATH lines, with "terrain" as the ending.
-- PRESETS.mast and PRESETS.keel = false.
M.BLAST_TERRAIN_SQUARE_HIT = true
-- Andrew, same order: "That said, let's avoid just idle tree harvesting when
-- under fire once we have a minimum level of trees in tank (no need to risk
-- it). This should be behind another feature flag type thing"
-- true => while danger.tank_fire_age is under BUILDER_POOL_UNDER_FIRE_TICKS,
-- and the tank holds BUILDER_NO_IDLE_FARM_MIN_TREES trees or more, the idle
-- harvests do not go: the pool's farm rows (reject
-- "idle_farm_under_fire(<age>t, trees <n> >= <min>)") and decide()'s
-- on-path farm (Priority 4; prints IDLE_FARM_UNDER_FIRE once per change).
-- Harvests a build needs now still go: the gather mode while trees are
-- under its need_trees (a pill take's walls, a sea plan's boat), the forest
-- under a wall-shield slot, a forest placement spot, and a ping-forced
-- harvest. Building jobs still go.
-- false = no such block. KEEL false.
M.BUILDER_NO_IDLE_FARM_UNDER_FIRE = true
-- The minimum: the same number the on-path farm's enemy-near brake already
-- calls "critically low" (FARM_ENEMY_MIN_TREES). Below it the farm still goes.
M.BUILDER_NO_IDLE_FARM_MIN_TREES = M.FARM_ENEMY_MIN_TREES
-- CAPTURE_KEEP_BUILDER (Andrew, 2026-12-13, HELM): "when on capture_pill and
-- within 2.5 euclidean tiles of the dead pill, reject all tree harvests and
-- reject all road builds that are just 'cleanups' unless that the current
-- tile or the nav's next tile is ... -- but otherwise, we want to keep the
-- builder in tank so that in case a panic build becomes necessary, the
-- builder is there. Oh, harvests are allowed if there's not enough trees to
-- build at least one pillbox."
-- Andrew 2026-12-13 (later): "yes for neutral and enemy, no for ally unless
-- any enemy tank is within shooting range."
-- Active while the goal is capture_pill and the tank (world / 256) is within
-- CAPTURE_KEEP_BUILDER_R Euclidean tiles of the pill's square CENTRE
-- (goal.mx + 0.5, goal.my + 0.5), and:
--   * a dead enemy or neutral pill: always;
--   * a team pill (ours or an ally's: the reposition kind, or world.pills
--     owner "friendly" / "allied"): only while an enemy tank we see this
--     tick (perc.enemy_tanks) is within TANK_COMBAT_ENGAGE_RANGE tiles of us.
-- While active (capture_keep_builder.lua):
--   * every tree harvest (BUILDMODE_FARM: the pool's farm rows, the gather,
--     the on-path farm, the base shield farm, the wall slot's forest clear)
--     is refused, unless trees < PILL_PLACE_TREE_COST (4 = LGM_COST_PILLNEW);
--   * every road (BUILDMODE_ROAD: road_ahead, slow_build, trepair) is
--     refused unless its square is the tank's square or the nav's next
--     square (state.pf.next_mx/my). The drowning road is on the tank square.
--     A river road that is step 1 of a wall (wall slot, base shield) is a
--     wall build and is left alone.
--   * walls, pills, mines and panic builds are left alone.
-- Log: CAPTURE_KEEP_BUILDER on/off once per change (dist, trees), and one
-- CAPTURE_KEEP_BUILDER reject line per job kind (harvest / road_cleanup)
-- per active spell. PRESETS.mast and PRESETS.keel = false.
M.CAPTURE_KEEP_BUILDER = true             -- Andrew 2026-12-13
M.CAPTURE_KEEP_BUILDER_R = 2.5            -- Andrew 2026-12-13: tiles, Euclidean, to the pill square centre
-- Andrew, 2026-11-04: "attack_tank, attack_base, capture_pill should have no
-- such restrictions" (the builder mode "suppressed", which keeps the builder
-- in the tank).
-- true => attack_tank and attack_base give builder mode "opportunistic"
-- instead of "suppressed", so decide() does not stop at its suppressed bail
-- and the pool does not answer mode_owned for them. A sea capture_pill in a
-- substate that is not one of its builder jobs (seek_trees, lay_mine,
-- build_boat) is "opportunistic" too; those three keep their modes. A land
-- capture_pill is CAPTURE_PILL_BUILDER_FREE's. A terrain-repair job may also
-- start during attack_tank. Shell safety is the certain-death prediction
-- (BUILDER_SEND_CERTAIN_DEATH_ONLY).
-- Log effect: BUILDER_POOL lines read owner=attack_tank/opportunistic, not
-- elig=no: fire_exchange:<sub> or mode_owned (suppressed/...).
-- false = "suppressed" as before. KEEL false.
M.BUILDER_FREE_COMBAT_GOALS = true

-- ── Quick repair of a take blocker (2026-11-04) ───────────────────────────
-- Andrew approved: during an attack_pill take, send the builder to repair a
-- friendly take-blocker pill (damaged or dead) as soon as the repair can no
-- longer get in the way: after the target pill dies and after every hostile
-- shell in the air that will hit the blocker has landed. quick_repair.lua has
-- the whole rule; in short, every tick:
--   T_kill   = landing tick of the shell that takes the target to 0 (our
--              in-flight shells, sorted by landing); with
--              QUICK_REPAIR_PREDICT_SHOTS and the take in its firing run, the
--              shells still needed are fired one reload apart and fly the
--              current distance; otherwise unknown (no send).
--   T_safe   = max(T_kill, landing tick of each non-friendly shell in the air
--              that reaches the blocker tile).
--   T_repair = now + 1 + walk ticks (the armour comes back on arrival; the
--              build dwell comes after, lgm.c lgmMoveAway).
--   send when T_repair >= T_safe + QUICK_REPAIR_MARGIN_TICKS, the builder is
--   in the tank, the wood is there and danger.lgm_certain_death is false.
-- The send goes through the builder pool as a "quick" row: the take_blocker
-- refusal, the leash, the mode check, the tree reserve and MIN_SCORE are
-- waived for that one row on that tick only; wood, reach, the ally claim and
-- the certain-death check stay. No other repair path changes.
-- Log effect: QUICK_REPAIR t=.. pill=(x,y) hp=.. target=(x,y) T_kill=..
-- src=inflight|predict T_safe=.. walk=.. dwell=0 -> send|wait:<why>, once per
-- change; BP_DISPATCH for the row carries quick=1.
-- false = the blocker is never repaired during the take, as before. KEEL false.
M.QUICK_REPAIR_ON_TAKE = true
-- true => when our in-flight shells do not cover the target's armour, T_kill
-- is predicted from the shots not yet fired (see above). false = T_kill is
-- known only once the killing shell is in the air. KEEL false.
M.QUICK_REPAIR_PREDICT_SHOTS = true
-- Brain ticks the repair must land after T_safe (Andrew approved 2).
M.QUICK_REPAIR_MARGIN_TICKS = 2
-- QUICK_REPAIR_SKIP_OWN_FIRE (Nov 22, Andrew: "Sure"). Our own shells at the
-- target fly past the blocker, and perception stamps the blocker with
-- friendly fire (REPAIR_FRIENDLY_FIRE_REJECT_TICKS). That stamp refused the
-- quick row until the last shell was 1 s gone, about 2.8 s per take late
-- (1.2 to 3.6 s) in the grass double-take demo. true = the quick row reads a
-- second stamp that leaves out our own tank's shells on their way to the
-- take target (quick_repair.own_shell_at_target). Ally shells and our other
-- shells still stamp it. Every other repair path reads the first stamp, as
-- before. false = the quick row reads the first stamp. KEEL / MAST: false.
M.QUICK_REPAIR_SKIP_OWN_FIRE = true
-- QUICK_REPAIR_TANK_CLEAR_TICKS (Nov 22, Andrew: 16). A pill that shoots at
-- our tank shoots along the builder's way out to the blocker, and a shell it
-- fires after the send is not in the certain-death check. While a live
-- non-friendly pill can shoot our tank, the quick repair sends only when no
-- non-friendly shell lands on the tank within this many ticks AND no such
-- pill's next shot (its last fire + its reload, the flight to the tank) can
-- land within it (quick_repair.tank_clear). 0 = off. KEEL / MAST: 0.
M.QUICK_REPAIR_TANK_CLEAR_TICKS = 16
-- Tank clear counts a dead pill's shells (Lead 2026-12-11; g06 t9303-9340:
-- the shooter pill #7 was dead with its last shell in flight at our tank,
-- QUICK_REPAIR logged "T_kill src=dead", and tank_clear saw no live pill
-- in range, so it never looked at the shell; the builder died).
-- true => with no live non-friendly pill in range of our tank, tank_clear
-- still refuses on a pill shell (owner neutral) that lands on the tank
-- square within QUICK_REPAIR_TANK_CLEAR_TICKS.
-- false => no live pill in range: clear, shells not looked at.
-- PRESETS.mast and PRESETS.keel = false.
M.QUICK_REPAIR_TANK_CLEAR_DEAD_PILL = true
-- SWERVE_AVOID_REPAIR_SIDE (Nov 24, Andrew). In a double take the builder
-- died on 6 of 12 quick repairs: the swerve picked the side with the most
-- cover, and a friendly pill in fire range is +3 cover, so it chose the
-- blocker's side and steered the pill shots (aimed at the swerving tank)
-- through the repair. Andrew: "trace the path of the pill to our tank,
-- that's the dividing line. if we swerve all pill shots will flow in one
-- side of that line or the other" and "we'll need to pick a side BEFORE the
-- builder goes out". true => at the quick repair's send, the swerve side
-- whose shot fan (rays from each live non-friendly pill that can shoot our
-- tank to the swerve's points, quick_repair.lua "The repair-side rules")
-- misses the blocker, and that has no terrain hazard on attack.lua's side
-- score (deep-water retreat, -10 out-of-range tile), is committed on the
-- goal; every swerve that starts while that repair runs takes it. A swerve
-- with a damaged blocker and no repair out takes the one clean unblocked
-- side too. No such side: the old cover pick (and the send waits for
-- QUICK_REPAIR_WAIT_ALL_PILLS).
-- Log effect: SWERVE_REPAIR_SIDE t=.. blocker=(x,y) left=clean|dirty|blocked
-- right=.. chosen=L|R why=clean_side|clean_unblocked|committed|cover:<why>;
-- the QUICK_REPAIR line gets side=L|R|-(why L=.. R=..), QUICK_REPAIR_SEND
-- gets side=L|R|-.
-- false = old rule (the cover pick always). KEEL / MAST: false.
M.SWERVE_AVOID_REPAIR_SIDE = true
-- QUICK_REPAIR_WAIT_ALL_PILLS (Nov 24, Andrew: "look forward to predict if
-- lgm will repair while shots from the pill could still be <= D away ...
-- simulating new shots as well until the ticks where the pill will die").
-- true => before the send, every live non-friendly pill whose range covers
-- the blocker and our tank fires its future shots (next fire, then one a
-- reload, until it dies: T_kill for the take target, never for the
-- others), aimed at the tank, or into the swerve side once the swerve
-- starts. The send waits while one of them crosses the blocker during the
-- builder's errand (out, arrival, LGM_BUILD_TIME dwell) or meets him on his
-- walk. A pill whose fan on the committed (or running) swerve side is
-- clean does not count. While he is out on a quick repair the test runs
-- every tick from where he stands; a conflict prints QUICK_REPAIR_ABORT
-- why=pill_fire_predict (a player brain cannot call him back, so it is a
-- log only).
-- Log effect: QUICK_REPAIR ... -> wait:fire_predict (the take target's
-- shot) | wait:other_pill (another pill's shot) (pill #id shot at +Nt
-- meets the blocker|builder|side at +Nt); QUICK_REPAIR_ABORT
-- why=pill_fire_predict.
-- false = old rule (only the take target's kill and the shells in the
-- air). KEEL / MAST: false.
M.QUICK_REPAIR_WAIT_ALL_PILLS = true
-- QUICK_REPAIR_DEATH_TICK_SHOT (Nov 24): the fire prediction counts a shot
-- on the take target's kill tick (the engine lets a pill fire in the tick
-- it dies). a5 noc beside_e: pill #0's fire event and its health 0 both
-- came at t=521; that shell killed the builder at t=532.
-- false = old rule (no shot on the kill tick). MAST: false.
M.QUICK_REPAIR_DEATH_TICK_SHOT = true
-- QUICK_REPAIR_KILL_SLOP_TICKS (Nov 24, value 2 approved by the owner): the
-- fire prediction lets the take target fire this many ticks past T_kill.
-- a5 noc beside_e: at t=449 T_kill was predicted 520 (first 458, reload
-- 13, flight 49); the shells landed 508 and 521 (flight 50), and the pill
-- fired at 521. The a5 batch: the last predicted T_kill against the kill
-- seen was 2 late in beside_w (507 / 509), 1 late in beside_e, else on
-- time or early. 0 = old rule. MAST: 0.
M.QUICK_REPAIR_KILL_SLOP_TICKS = 2
-- QUICK_REPAIR_LAG_AWARE (Nov 25): the quick repair under network lag.
-- A bot that plays through the network sees its own tank where its keys
-- put it, but every shell it sees is a round trip late. Two parts:
--   1. shot_tracker: our own shell shows in the view only a round trip
--      after the press, that many steps behind the shot we predict. The old
--      test lost it in flight (60 ms) or never found it (150 ms), so the
--      take's in-flight shells came and went and T_kill moved by one reload
--      from tick to tick: L060_rb2_v_sw sent at t=618 (T_kill 680), the
--      next tick said 693, the outbound check aborted at 624 and the
--      builder died at 633. Now each shot finds the lag its real shell has
--      (the nearest match 0 .. age - 1 steps behind) and keeps it.
--   2. quick_repair, builder_pool, init: the builder leaves D thinks after
--      the order, our next shot too, and a target seen dead counts as dead
--      D - 1 thinks later. D is lgm_aim.delay (the key delay the bot
--      measures; 1 inside the server). With D = 1 this part is the old rule.
-- Arena, 27 take cases (pt2_grass_double_take_demo) at 0 / 60 / 150 ms:
--   old rule: builder deaths 0 / 2 / 7, quick repairs sent 26 / 16 / 14,
--             aborts 8 / 10 / 12.
--   this rule: builder deaths 0 / 0 / 1, quick repairs sent 26 / 26 / 27,
--             aborts 8 / 8 / 4. No tank deaths in either. 0 ms is the old
--             game line for line. The bot measures D = 1 there (the arena
--             bot predicts its own tank), so part 2 did not act; part 1 did.
-- false = the old rule. MAST: false.
M.QUICK_REPAIR_LAG_AWARE = true
-- How far (tiles) past the blocker's square a shell's ray may pass and
-- still count as a hit, for both rules above; for the builder, how much
-- nearer to him a shell's explosion counts (the engine's blast area is used
-- as is at 0). Andrew Nov 24 set 0.0: the squares and the blast area exactly
-- as the engine has them.
M.REPAIR_FIRE_LANE_MARGIN_TILES = 0.0
-- The take substates in which the tank is shooting the target pill: the
-- firing run that QUICK_REPAIR_PREDICT_SHOTS needs.
M.QUICK_REPAIR_FIRE_SUBSTATES = {
  charge = true, engage = true, ws_engage = true, shoot_pill = true,
  kill_hardline = true, finish = true,
}

-- ── Claims (multi-bot arbitration) ───────────────────────────────────────
-- Five allies must not all repair the same pill. The claim rides the existing
-- /info extra channel as `bpj=TTXXYYCCCCEEEE` (type, tile, claim tick low 16
-- bits, ETA) alongside `lgmd`. Arbitration is deterministic and needs no
-- wall clock: earlier claim tick wins; a same-tick race breaks to the LOWER
-- player number (the same rule the blitz commander and the standoff-spot
-- picker use). A live claim also removes the target from allies' DISCOVERY --
-- the claim covers the outcome, not just the trip.
M.BUILDER_POOL_CLAIM_MAX_AGE = M.SQUAD_ALLY_MAX_AGE or 1750  -- claim expiry (heartbeat gap)
M.BUILDER_POOL_CLAIM_TYPES = { rebuild = 1, topup = 2, farm = 3 }
-- 2026-11-04 REPAIR CLAIM BY ARRIVAL. true => a repair claim (rebuild/topup)
-- also carries the tick our builder reaches the pill: 4 more hex chars on bpj,
-- `bpj=TTXXYYCCCCEEEEAAAA`, AAAA = arrival tick low 16 bits. An ally then
-- decides by arrival, not by claim tick: it does not send its own builder to
-- that pill when the claimant arrives at the same tick or earlier, and it may
-- send when its own builder would arrive strictly earlier. A claim is
-- ignored once BUILDER_POOL_JOB_MAX_TICKS have gone by after its arrival tick
-- (the claimant's own job record is gone by then). Farm claims and an ally
-- that sends no arrival keep the claim-tick rule.
-- Log effect: REPAIR_CLAIM_TX / _RX / _YIELD / _GO / _CLEAR lines.
-- false = the old 14-char bpj and the claim-tick rule only. KEEL false.
M.BUILDER_REPAIR_CLAIM_SHARE = true

-- ── Ally CAPTURE guard (2026-09-05) ──────────────────────────────────────
-- The bpj claim above says "my man is fixing that pill". It says nothing about
-- the OTHER way an ally can be spoken for by a corpse: driving over to SCOOP
-- it. Rebuilding a dead pill an ally is on its way to collect makes it a live
-- friendly pill -- undriveable -- so the kill and the trip are both wasted, and
-- our four trees bought the team nothing it did not already have.
--
-- Allies already advertise that intent on the /info state slate as
-- `goal=capture_pill|pill_place` plus `target=<pill id>` (or `mx`/`my` when the
-- goal carries no object id -- see the _need_mxmy gate in init.lua's broadcast
-- block). This guard reads that advert and refuses the rebuild.
--
-- TWO ways the block ends, and they are deliberately different:
--   MOVE-ON   the ally's LATEST advert names a different goal or a different
--             pill. Ends the block THAT TICK, whatever its age -- the slate is
--             replaced wholesale by set_info, so "latest" is all there is.
--   SILENCE   the ally stopped talking altogether (killed, kicked, removed).
--             The block then expires TTL ticks after its last advert of ANY
--             kind. BRAIN ticks: 50 = 1 s (the brain thinks every second
--             100-a-second engine tick), so 350 = 7 s.
--
-- The age is measured against slot.last_tick (the ally's last message of any
-- kind), NOT slot.state_tick (its last full /info state). /info state is
-- event-driven plus a 30 s heartbeat, so a 7 s budget on state_tick would
-- expire mid-drive on an ally whose goal simply has not changed -- which is
-- precisely the ally we must keep blocking. Freshness here means "is this ally
-- still alive and talking"; whether its GOAL is current is answered by the
-- move-on test, which needs no clock.
M.BUILDER_POOL_ALLY_CAPTURE_GUARD = true   -- master switch; false = pre-2026-09-05
M.BUILDER_POOL_ALLY_CAPTURE_TTL   = 350    -- brain ticks = 7 s of silence (Andrew's spec). A brain thinks once per 20 ms
                                           -- frame = 50/s (the server sim tick is a 10 ms half-step, 100/s; brain tick =
                                           -- sim tick / 2). 2026-09-06: was 175 (= 3.5 s) from a wrong 25/s assumption.
M.BUILDER_POOL_ALLY_CAPTURE_GOALS = { capture_pill = true, pill_place = true }

-- ── Job lifecycle ────────────────────────────────────────────────────────
M.BUILDER_POOL_JOB_MAX_TICKS = 900   -- the man never came back (18 s): drop the job record
                                     -- so a lost LGM cannot hold the claim forever
M.BUILDER_POOL_ABORT_GRACE   = 30    -- ticks after dispatch before an abort may be declared
                                     -- (the engine takes a few ticks to move him off tile)

-- ── Panel ────────────────────────────────────────────────────────────────
-- Section 15 in the pool_grid JSON. NOT a new pool: the 1..10 grid numbering
-- and the 11..14 strips are untouched, so old recordings still load.
M.BUILDER_POOL_PANEL_IDX  = 15
M.BUILDER_POOL_PANEL_ROWS = 12   -- cap on side-quest rows rendered (always-show rule
                                 -- keeps rejects visible; this only bounds a huge map)
                                 -- 2026-09-06: 8 -> 12. BUILDER_POOL_FARM_SECTORS
                                 -- can now put FOUR farm rows in the pool beside the
                                 -- repair rows, and at 8 the tail was silently dropped
                                 -- from the panel. DISPLAY ONLY -- no decision reads
                                 -- this, so it gets no keel entry.

-- =========================================================================
-- Lua garbage collector
-- =========================================================================
-- The brain allocates a lot: ~94 KB per think per bot (brain_alloc_stats via
-- -brain-profile-log), which at 50 thinks/s across four bots is ~19 MB/s, so
-- how the collector is configured is a fair question to ask.
--
-- Brain.open used to ask for Lua 5.4's generational collector, but production
-- runs on LuaJIT, where the 5.4->5.1 compat shim in luabrainshandler.c swallows
-- collectgarbage("generational") and the brain silently got LuaJIT's stock
-- incremental settings.  These are the knobs LuaJIT actually has:
--
--   GC_PAUSE   -- % of the post-collection heap the heap may reach before the
--                 next cycle starts. LuaJIT's default is 200 (collect when the
--                 heap doubles).
--   GC_STEPMUL -- how much work each incremental step does relative to
--                 allocation. LuaJIT's default is 200. Higher = the same total
--                 work in fewer, larger steps.
--
-- MEASURED on a 12000-tick 4-bot DH-Oil Rig prod run (per-think ms over all
-- bots; full table in tests/cpuopt_results.md). The sweep is recorded here so
-- nobody has to repeat it -- in the range these knobs cover, they do not move
-- this workload:
--
--   pause/stepmul   mean    p50    p90    p99     max
--   200/200 (dflt)  0.80   0.74   1.26   2.12   10.45
--   150/200         0.82   0.76   1.30   2.20    9.33
--   300/200         0.81   0.75   1.29   2.14   12.38
--   150/400         0.79   0.73   1.27   2.25    7.55
--   200/400         0.77   0.71   1.25   2.11   10.27
--   250/400         0.78   0.72   1.22   2.15    9.60
--   200/600         0.76   0.70   1.22   2.20    8.21
--   200/200 again   0.76   0.70   1.22   2.12    8.40
--   200/400 again   0.75   0.69   1.21   2.12    9.78
--   200/800 again   0.77   0.70   1.22   2.31    7.86
--
-- The two repeats differ from their first sample by ~0.04 ms on p50, which is
-- the size of the entire spread across the sweep: the collector is not what
-- the tail is waiting on, and no setting here buys anything real. 200/400 is
-- kept because it was a hair ahead of the default on p50/p90 in both samples
-- and behind in neither. Setting them at all is still worth it -- the call
-- these replaced did nothing on LuaJIT, so the collector was configured by
-- accident rather than on purpose.
M.GC_PAUSE   = 200
M.GC_STEPMUL = 400

-- GC_MODE -- who decides when the collector runs (LuaJIT hosts only).
--   "auto"  -- the stock collector: LuaJIT collects while the brain
--              allocates, so the work lands inside the think. MEASURED
--              (Nov 2026, 5 bots, DH-Oil Rig): 57-70% of over-budget thinks
--              finished a GC cycle inside the think, and a cycle end adds
--              ~3 ms (4.7-5.8 ms on plan/replan ticks). KEEL value.
--   "slack" -- the host stops the automatic collector for this bot and runs
--              small collector steps AFTER each think, in the time left
--              before the bot's think deadline less a 2 ms margin
--              (src/bolo/brain_gc.c). A heavy tick with no time left runs no
--              collection. If the heap grows past 1.5x its size after the
--              last full cycle (+4 MB), steps run anyway, at most 1 ms per
--              think; past 2x (+8 MB) the cycle is finished at once.
-- Brain.open hands this to the host as the global BRAIN_GC_MODE. The host
-- reads it once, after the first think. GC_PAUSE / GC_STEPMUL still apply in
-- both modes (GC_STEPMUL sets how much work one step does).
M.GC_MODE = "slack"

-- ══════════════════════════════════════════════════════════════════════════
-- LOADED, BUILDER-LESS — the state, and what the brain does about it
-- ══════════════════════════════════════════════════════════════════════════
-- THE INCIDENT (4v4, 2026-09): a bot carrying five pillboxes whose LGM had
-- been killed picked attack_tank, drove in, and died. Everything it was
-- holding fell on the ground as corpses for whoever was still alive nearby.
--
-- WHY THAT IS A LOSING TRADE, in engine terms:
--   * a killed LGM is choppered back from a RANDOM start tile at 3 world
--     units per engine tick (~85 brain ticks a tile) to where the tank stood
--     when he died, and then WALKS.  A tank death does NOT bring him back:
--     lgm.c lgmTankDied only clears nextAction.  So "the builder will be
--     along shortly" can be a minute of map, and dying does not shorten it.
--   * with no builder the pills aboard cannot be placed at all.  They are
--     not a resource while he is away, they are cargo.
--   * a shell is DAMAGE 5 against TANK_FULL_ARMOUR 40, so eight clean hits
--     end the tank and hand the whole stack to the enemy.
--
-- THE STATE is recomputed EVERY TICK from engine truth and never latched:
--   loaded_no_lgm = carried_pills >= LOADED_NO_LGM_MIN_PILLS
--                   and (man is DEAD
--                        or (man is OUT WALKING and his return ETA, from the
--                            same walk sim the builder pool prices trips
--                            with, is > LOADED_NO_LGM_ETA_TICKS))
-- A walk sim that cannot complete the return at all (STUCK -- the stranded
-- case) counts as "longer than any threshold".
--
-- Everything below is what changes while it holds.  Each is its own knob and
-- each has a PRESETS.keel entry that restores the pre-change behaviour.
M.LOADED_NO_LGM_MIN_PILLS = 3     -- pills aboard before the state can hold
M.LOADED_NO_LGM_ETA_TICKS = 1000  -- 20 s: a walk home longer than this is "away"
-- The walk sim is budgeted (cpf_lgm_travel_ticks), so the ETA half of the
-- test is re-run on this cadence and cached between, exactly like the
-- stranded check in goal_selection.  The DEAD half is free and is read every
-- tick regardless.
M.LOADED_NO_LGM_ETA_RECHECK_TICKS = 50

-- 1. ATTACKING.  While the state holds, the FINAL competed cost of every
-- attack_tank / attack_pill / attack_base / defend_pill row is multiplied by
-- this.  A MULTIPLIER, not a reject: with an empty pool the bot must still be
-- able to shoot back at something.  Applied after hysteresis and after the
-- influence x0.5/x2 rule, at the same choke point as the suicider surcharge,
-- and printed as its own `nobuild{}` chip so the row still adds up.
M.ATTACK_NO_BUILDER_MULT = 10     -- keel 1 (no such multiplier)

-- 2. ESCAPING.  While the state holds, flee_to_base and a take_cover row that
-- fired on its haul / panic trigger enter the competition with NO hysteresis
-- at all -- no type-switch flat, no commitment, and no multiplicative
-- stickiness bar.  ASYMMETRIC on purpose: once one of them IS the incumbent,
-- every other row pays the normal switch cost to get off it, so the tank does
-- not bounce straight back out of cover.
M.ESCAPE_NO_BUILDER_SKIP_HYST = true   -- keel false

-- 2b. HAULING OUT OF A SET-UP TAKE (Andrew, Nov 18, option A).  Any loaded
-- tank, LGM alive or dead.  A take_cover row that fired on its "haul"
-- trigger (prefix "haul" only -- not panic_no_build, calm, bad_ground or
-- released) enters with NO hysteresis -- no switch flat, no commitment, no
-- ATTACK_PILL_COMMITMENT_BONUS and no GOAL_SWITCH_RATIO bar -- while the
-- current goal is attack_pill in a set-up step with no shell at the pill yet
-- (goals.lua M.attack_pill_in_setup / M.ATTACK_PILL_SETUP_SUBS).  The
-- history penalty is a separate step and still applies.  Real game: bot3
-- t=90491, 2 pills aboard, attack_pill/build_walls; haul cover bid 10 but
-- paid sw 30 + cmt 75 + bonus 80, lost to the take and lost both pills.
-- KEEL / MAST: false.
M.TAKE_COVER_HAUL_SETUP_NO_HYST = true

-- 3. CAPTURING.  A corpse is only worth picking up if we live to place it,
-- and with no builder we cannot place anything at all -- so a capture in the
-- state is priced as pure risk with none of the usual sweeteners.
--   danger multiplier   replaces the cautious-mode x5 on the danger term
--   free-pill bonus     scaled by ..._FREE_BONUS_MULT (0 = no bonus at all)
--   cluster discount    off: "three corpses in one trip" is not a discount
--                       when the trip is the thing that kills us.  The
--                       hostile-territory GUARD multiplier still applies.
--   route probe strict  capture_route_probe rejects on ANY wsim damage (not
--                       just a predicted kill) and uses the danger-weighted
--                       A* rather than the direct one.
-- capture_base gets the danger multiplier and nothing else.
-- KEEL NOTE: the state requires >= 3 pills aboard, so state.cautious_mode
-- (any carried pill) is ALWAYS true inside it -- which makes CAUTIOUS_MODE_MULT
-- (5) the exact pre-change value of the danger multiplier, and 1.0 the exact
-- pre-change value of the free-bonus scale.
M.CAPTURE_NO_LGM_DANGER_MULT      = 20     -- keel 5 (= CAUTIOUS_MODE_MULT)
M.CAPTURE_NO_LGM_FREE_BONUS_MULT  = 0      -- keel 1 (full CAPTURE_FREE_PILL_VALUE ramp)
M.CAPTURE_NO_LGM_CLUSTER_DISCOUNT = false  -- keel true
M.CAPTURE_NO_LGM_ROUTE_STRICT     = true   -- keel false
-- capture_base gets the danger multiplier and NOTHING else.  Pool 3 has no
-- danger term at all today -- it is priced on travel and staleness -- so this
-- knob is the multiplier on a term that does not otherwise exist, and its KEEL
-- value is therefore 0 ("no such term"), not CAUTIOUS_MODE_MULT.  Charged as
--     threat.at(base tile) x CAPTURE_PILL_DANGER_SCALE x this
-- so it reads in the same units as the capture_pill danger term beside it.
M.CAPTURE_BASE_NO_LGM_DANGER_MULT = 20     -- keel 0 (term absent)

-- A flat cost added to every capture_base row before the phase weight. For a
-- game mode that wants its bots to leave the bases alone (a Pillbox Tag hunter
-- has a prize to chase, and a round where every base stays neutral never
-- leaves the opening phase, whose x0.3 makes a near base beat the prize).
-- Refuel is its own pool and takes neutral bases too, so it is not touched.
M.CAPTURE_BASE_EXTRA_COST = 0              -- keel 0 (term absent)

-- A base this close is taken anyway: a capture_base row whose base is within
-- this many tiles of the tank does NOT pay CAPTURE_BASE_EXTRA_COST. The
-- distance is Manhattan tiles (U.mdist) from the tank's tile to the base,
-- because that is what every capture_base site has to hand; the rows hold a
-- travel COST, not a tile count. 0 = no waiver, the extra applies at every
-- distance (the old behaviour).
M.CAPTURE_BASE_EXTRA_FREE_DIST = 0         -- keel 0 (no waiver)

-- 4. "KILL ME" -- handing the stack to a team-mate who can still build.
--
-- Allied shells DO hurt allied tanks (tank.c tankIsTankHit only ignores the
-- shooter's OWN shells), and the corpses a killed tank drops keep the dead
-- player's ownership -- which capture_pill already scoops, because an
-- ally-owned corpse is a legal capture target.  So the team can move a stack
-- off a builder-less tank deliberately instead of losing it to the enemy.
--
-- INITIATOR: while the state holds and no escape trigger is firing, bid a
-- `kill_me_wait` row.  It drives to a cover tile from the take_cover picker,
-- parks, and advertises a token on the periodic /info extra slate carrying
-- that tile and our armour.  The token is dropped on the next heartbeat when
-- the state clears (man back, tank died, respawn) or an enemy tank comes
-- within KILL_ME_CANCEL_ENEMY_TILES, and the goal goes with it.
-- RESPONDER: each advertising ally becomes an extra pool-9 row of kind
-- attack_tank whose target is that ALLY.  Rejected (priced INF, row still
-- shown with its reason) when our own man is not in the tank, or when we do
-- not carry enough shells to finish the job.  Priced RESPONDER_BASE + the
-- Dijkstra travel cost to the ally's tile, and deliberately exempt from BOTH
-- the influence x0.5/x2 rule and ATTACK_NO_BUILDER_MULT -- it is a delivery,
-- not an attack.
M.KILL_ME_ENABLED = true          -- master; keel false (nothing below is read)
M.KILL_ME_WAIT_COST = 15          -- initiator row: beats routine goals, loses
                                  -- to a real escape (flee ~40, take_cover ~48)
M.KILL_ME_CANCEL_ENEMY_TILES = 10 -- an enemy tank this close cancels the request
M.KILL_ME_RESPONDER_BASE = 20     -- responder row: base + dijkstra travel
-- Shells the responder must hold: ceil(ally_armour / TANK_SHELL_DAMAGE) plus
-- this margin, and never below TANK_COMBAT_MIN_SHELLS.  Under-gunned help is
-- worse than none -- it wakes the ally's armour up and leaves it standing.
M.KILL_ME_SHELL_MARGIN = 2
M.TANK_SHELL_DAMAGE = 5           -- tank.c DAMAGE per shell (armour is out of 40)
-- Cooldown starts on an ACTUAL kill, never on a cancelled request, so a
-- request that fizzles can be re-made immediately.
M.KILL_ME_COOLDOWN_TICKS = 3000
-- COMMIT TO DIE. Once an ally has claimed our request and its tank is within
-- this many tiles of us, its shells are the plan -- so the armour they take
-- off must not read as danger. While that holds (state.km.executing) the
-- haul ladder's armour trigger, the critical-armour flee injection and the
-- kill_me_wait row's own armour floor are all waived. An enemy tank inside
-- KILL_ME_CANCEL_ENEMY_TILES still cancels everything: that shell could be
-- anybody's.
M.KILL_ME_EXECUTE_TILES = 12
-- Claim band for the kill_me row, in the ALLY_CLAIMED_STEAL_FRAC_* family: a
-- challenger has to be 10% cheaper than the ally already claiming the request
-- before it takes the job over.
M.ALLY_CLAIMED_STEAL_FRAC_KILLME = 0.10
-- KILL_ME_WAIT_STICKY (bug fix, Andrew, 2026-12-06; debug session
-- 20261205_233341_1_shakedown_chew bot1 t=8647): bot1 waited at armour 5
-- with 3 pills and no builder. Ally bot0 had claimed it and was shooting it.
-- At the replan the cover picker chose a new wait tile (129,144) instead of
-- (128,146). The pool then priced that row as a new target: switch 15 +
-- commitment 50 + history 150 (its own ten earlier wait tiles). It cost
-- 222.5, refuel_at_base won at 69.4, the token dropped and bot0 left. With
-- the knob on, a kill_me_wait row is the same goal as the kill_me_wait we
-- hold, on any tile: no target switch, no commitment, no history penalty.
-- While an ally claims us, the row also keeps the tile we hold, so the wait
-- tile stops moving under the claimant. Logs KILL_ME_STICKY.
-- false = the old rule. PRESETS.mast and PRESETS.keel = false.
M.KILL_ME_WAIT_STICKY = true                   -- Andrew, 2026-12-06

-- ══════════════════════════════════════════════════════════════════════════
-- BOT COMMANDS (chat orders) — stage 1
-- ══════════════════════════════════════════════════════════════════════════
-- A human ally types "attack 5", "all defend 3", "socrates retreat" in
-- team (or all) chat.  Every bot on the team hears the same line, prices the
-- trip and the cheapest one takes the job; while it holds the order every
-- OTHER strategic goal is stamped REJECTED in the pool (chip "order") so the
-- pool visualizer still shows what lost and why.  Reactive goals (kill_lgm,
-- take_cover, refuel, escape) keep bidding, so an order never stops the bot
-- defending itself.  See orders.lua for the wire protocol and the auction.
--
-- MASTER SWITCH.  With it false nothing in this block is read: no chat line
-- is parsed, no /info ob* verb is sent, no pool row is rejected.
M.BOT_COMMANDS_ENABLED  = true   -- keel false
-- How long one order holds the bot before goal selection is free again.
-- 3000 ticks = 60 s at 50 ticks/s.  A repeat of the same line refreshes it.
M.ORDER_FOCUS_TICKS     = 3000   -- keel 3000 (moot; master off)
-- A GO-THERE ORDER HOLDS FOR THIS LONG AFTER IT ARRIVES (Andrew, Sep 15).
-- The 60 s focus above is the TRAVEL budget: it bounds the drive, and an
-- order that never gets there lapses on it the way it always did.  The moment
-- the tank is on (or beside) the square the clock is replaced by this one, so
-- "go there" means about ten seconds of standing on the spot rather than
-- whatever is left of a minute.  500 ticks = 10 s at 50 ticks/s.  The bot
-- says the number when it arrives, so this knob is what it promises.
M.ORDER_GOTO_HOLD_TICKS = 500    -- keel 500 (moot; master off)
-- 2026-10-04: A GO-THERE ORDER REACHES THE SQUARE ITSELF.  The order counts
-- as arrived (the hold starts) when the tank is within this many squares of
-- the target, measured as the larger of the two axes.  0 = on the square.
-- 1 = on it or on any of the eight round it (keel: the old arrival test).
M.ORDER_GOTO_ARRIVE_TILES = 0    -- keel 1
-- The way out when the square cannot be reached (a wall, a pill on it,
-- another tank parked there): once the tank is within one square, a timer
-- starts, and after this many ticks the order counts as arrived anyway.  The
-- timer resets when the tank leaves the one-square ring.  A bot that arrives
-- this way parks where it is, because the hold park (orders.hold_parked) and
-- steering still use the one-square test.  0 = no fallback (keel).
M.ORDER_GOTO_ARRIVE_FALLBACK_TICKS = 100   -- keel 0
-- 2026-10-14 (Andrew): A BLOCKED SQUARE ARRIVES FROM THE RING.  While the
-- tank is in the one-square ring and has not arrived, every think looks at
-- the target square.  If another tank (any team), a pillbox (any owner) or a
-- wall (building or damaged building) is on it, the order arrives at once,
-- with no timer.  An open square keeps the two rules above.  false = only
-- the square itself or the fallback timer.  Keel false: keel already
-- arrives anywhere in the one-square ring.
M.ORDER_GOTO_ARRIVE_BLOCKED_RING = true   -- keel false
-- 2026-10-15: THE FALLBACK TIMER COUNTS ONLY TICKS WITHOUT PROGRESS.  With
-- this on, the ORDER_GOTO_ARRIVE_FALLBACK_TICKS timer restarts every think
-- the tank gets closer to the centre of the square than it has been since it
-- came into the one-square ring.  A tank still driving onto the square is
-- never cut short; a tank that is wedged, held off by something the blocked
-- test cannot see, or swinging back and forth beside the square arrives
-- once it has gone that many ticks without getting closer.  false = the
-- timer runs from the first think in the ring (keel: no timer at all).
M.ORDER_GOTO_FALLBACK_STALL = true   -- keel false
-- 2026-10-15: A SQUARE NO PATH REACHES IS SWAPPED FOR THE NEAREST ONE THAT
-- IS.  While a go-there order travels, once the tank's own route search
-- (the KIND_NORMAL Dijkstra slate) has finished and has no route to the
-- square (deep sea without a boat, an island, a square shut in by walls),
-- the order's square becomes the nearest square the search did reach,
-- nearest by the larger of the two axes, cheapest route on a tie.  Done
-- once per order.  false = drive at the square until the order lapses.
M.ORDER_GOTO_RETARGET_UNREACHABLE = true   -- keel false
-- 2026-10-15: A GO-THERE ORDER DRIVES ONTO ITS SQUARE AT SPEED.  Lined up
-- on the square, the tank holds speed and brakes on the engine stop
-- predictor instead of the distance-proportional approach brake (see
-- steering.lua, "goto_fast").  false = the approach brake (keel).
-- OFF LIVE for now (2026-10-15): on in an 8-seed sweep it made
-- pilltag_base_cap (seed 42 too), pilltag_fort_lead and pilltag_fort_trail
-- fail more often than on main.  It is not wrong in itself: the bot holder
-- reaches the script's go-there squares sooner, and those arenas then play
-- out differently.  Andrew to decide; see PR #510.
M.GOTO_FAST_ARRIVE = false  -- keel false
-- 2026-10-15 (Andrew: "if it's blocked, just say you're there and move on to
-- the next goal"): A BLOCKED SQUARE IS AN ARRIVAL WITH NO HOLD.  When
-- ORDER_GOTO_ARRIVE_BLOCKED_RING arrives an order from the ring, the order
-- is over on that think: no hold, no park beside the square, no decoy hold,
-- and goal selection takes over.  false = the hold (or decoy hold) runs as
-- after any arrival (keel).
M.ORDER_GOTO_BLOCKED_RELEASE = true   -- keel false
-- 2026-10-15: A SLOW DRIVE IS NOT A STUCK TANK FOR THE LOOKAHEAD COLLAPSE.
-- The stuck tracker's window only restarts on 24 world units of progress
-- in ONE think (full speed is about 16), so after 30 thinks on one path
-- step the lookahead collapse turned every tank back to its own square,
-- even one that was driving onto the step.  With this on, the collapse
-- has its own clock, which restarts each time the tank has driven 24
-- world units closer to the step since the clock last restarted.  Only
-- for the last step, the goal's own square, and for a tank on land (not
-- in a boat).  The stuck recovery and its
-- blacklist keep the old window, and so does the collapse on the way
-- there (earlier versions that changed those made sea_pills, kill_me_C
-- and others fail).
-- false = the collapse uses the old window (keel).
M.STUCK_COLLAPSE_ACCUM = true   -- keel false
-- 2026-10-15 (Andrew: "Do not count shooting your own pill down as
-- stuck"): SHOOTING OUR OWN PILL DOWN IS NOT A STUCK TANK.  In the
-- reposition shoot phase of capture_pill (substate reposition_shoot) the
-- tank stops beside its own pill on purpose and fires until the pill is
-- dead.  The stuck recovery read that stop as no progress, so after
-- STUCK_TICKS of shooting it put a penalty on the square between the tank
-- and the built prize (pilltag_hop_ahead seed 99).  With this on, that
-- phase counts as intentionally stationary: the stuck clock does not run,
-- and a new window starts when the shooting ends.
-- false = the shooting phase counts toward the stuck clock (keel).
M.STUCK_EXEMPT_REPOSITION_SHOOT = true   -- keel false
-- 2026-10-15 (Andrew approved): THE LOOKAHEAD COLLAPSE NEEDS A BLOCKED STEP.
-- The collapse turns the tank back to its own square 30 thinks after the
-- path's next square last changed.  Its window restarts only when one think
-- closes 24 world units, and a tank moves at most about 16 in one think, so
-- a tank pushed back by shells or slowed on the way fired it on an open
-- step (pilltag_hop_ahead seed 99, brain ticks 1192 and 1329).  With this
-- on, the collapse fires only when the next step is really blocked: a
-- building, half building or deep sea square, a live pillbox or another
-- tank on it, a blocked corner square on a diagonal step, or the tank's
-- off-centre body sweeping into a blocked side square (a longer step only).
-- A step between land and river is open (Andrew approved, review of PR
-- #593): river is drivable, the path planner already prices it
-- (RIVER_BASE_COST, RIVER_CONSECUTIVE_ADD, the ammo factor), and turning
-- back at the bank makes the tank enter the river from a standstill, the
-- slowest crossing and the one that loses the most ammo.
-- The stuck recovery and its penalty at STUCK_TICKS do not change.
-- false = the collapse fires on any step (keel).
M.STUCK_COLLAPSE_NEEDS_CLIP = true   -- keel false
-- 2026-10-15 (Andrew approved): BRAKE WHILE THE LOOKAHEAD IS COLLAPSED.
-- When the collapse aims the tank at its own square, capture_pill and
-- capture_base (and any "plow" goal) kept their plow-through speed, and so
-- did a cruise far from the goal: the tank drove round its own square at
-- turn speed and never settled on it.  With this on, while the steering
-- target is the collapsed own square the throttle brakes to
-- ORBIT_BRAKE_SPEED (the orbit brake's speed, for the same reason: a small
-- turn radius), and starts again from a standstill only when the tank is
-- not yet on the square's centre.
-- false = plow-through / cruise speed as before (keel).
M.STUCK_COLLAPSE_BRAKE = true   -- keel false
-- THE HOLD PHASE STILL FIGHTS.  While the hold runs the hard goto lock comes
-- off and goal selection runs again, so attack_tank and kill_lgm can win --
-- but the tank must not DRIVE anywhere: it was sent to that square.  These
-- are the goal kinds M.steer parks on (no throttle, turning and shooting
-- only) and the two stuck detectors read as deliberate.  A goal that only
-- works by moving (take_cover, escape_water, a flee) is NOT in here, so
-- survival still drives.  A table, so it is not a preset entry; the master
-- switch already turns the whole feature off.
M.ORDER_HOLD_PARK_KINDS = {
  goto_tile = true, attack_tank = true, kill_lgm = true, none = true,
}
-- GO-THERE DECOY HARD HOLD (Andrew, 2026-09-24).  A bot-command PING on open
-- ground is "go there and hold"; with this on, the arrival decides what the
-- hold is.  No enemy (or neutral) pill within PILL_FIRE_RANGE of the pinged
-- square: the order ends on arrival, in silence.  One or more: a HARD hold,
-- "decoying 10s" -- the tank parks on the square and never drives, shoots
-- only enemy tanks and builders in gun range, and nothing it would decide
-- for itself (refuel, take_cover, a flee, a water escape, a stuck handler)
-- takes it off.  It ends when those pills are down, after
-- ORDER_GOTO_HOLD_TICKS, on a caution ping beside the tank, a cancel, the
-- tank's death, or a new order that names the bot (a new ping elsewhere
-- goes to a free bot: ORDER_HOLDER_KEEPS_JOB).  Chat "!goto" and scenario hints keep the
-- soft hold.  false = every ping hold is the soft hold above, as before.
-- See orders.lua (GO-THERE DECOY HARD HOLD) for the whole rule.
-- 2026-09-24: a new order from a person (chat or bot-command ping) makes
-- every bot forget every older order it does not hold, so a replaced, dead
-- or stuck holder's old job is never handed back and re-taken
-- (orders.clear_older_orders).  Bots the new order is not for keep what they
-- hold.  Scenario hints are kept.  false = the old hand-back behaviour.
M.ORDER_NEW_CLEARS_ALL = true   -- keel false
-- 2026-09-24: ONE PING, ONE BOT.  Andrew pinged "go here" once and two bots
-- both said "on my way" (the Sep 24 single-player replay: p1 and p2 acked
-- the same solo order in the same frame).  When two bots both take a solo
-- order their claims cross, and each dropped the order on the other's claim,
-- so often NOBODY went.  With this on: the cheaper claim keeps the order
-- (ties to the lower player number) and only the other one drops it; the
-- solo ack and ON_MY_WAY marker wait ORDER_AUCTION_TICKS for that, so the
-- bot that drops it never says it was coming; and a bid that arrives before
-- this bot's own auction on that order is open is kept, not thrown away.
-- false = both drop, the ack is at once, an early bid is lost (as before).
M.ORDER_CLAIM_TIEBREAK = true  -- keel false
-- 2026-09-24: "Don't pass the order back" (Andrew).  A bot that lets an
-- order go without finishing it -- it died, or a newer order replaced it --
-- still says so on the wire (obr), so every bot stops counting it as a
-- holder, but no bot re-bids the order and nobody else is sent.  Group
-- partners keep their share.  false = the next cheapest bot takes it over.
M.ORDER_NO_HAND_BACK = true    -- keel false
-- 2026-09-28: A PERSON'S ATTACK ORDER DOES NOT WAIT LONG FOR A BLITZ (Andrew:
-- "when a human gives that command it's important that they actually follow
-- it in a timely manner").  Seconds, counted from the first tick the bot runs
-- the attack_pill goal for a held order on that pill.  Once they are up,
-- every wait for blitz partners on that take ends and the bot goes in: the
-- commander's blitz_wait GO (no READY_TIMEOUT wait, no blitz-only extension,
-- no short-handed abandon), the soldier's wait for the commander's GO, the
-- plan_position hold for a blitz accept, and the plan_position hold for the
-- man to get back in.  An attack the bot picked for itself is not touched.
-- 0 = no cap (the old waits).
M.HUMAN_ATTACK_BLITZ_WAIT_MAX_S = 5   -- keel 0
-- 2026-09-29: A PERSON'S ATTACK ORDER DOES NOT GATHER TREES LONG either.
-- Seconds, counted from the first tick the bot gathers trees (the protected
-- take's gather_trees pre-flight) for a held order on that pill.  Once they
-- are up, gathering ends the way PPT_GATHER_TIMEOUT ends it: the take drops
-- the walls and goes in unshielded.  An attack the bot picked for itself
-- keeps the full PPT_GATHER_TIMEOUT.  0 = no cap (the old wait).
M.HUMAN_ATTACK_GATHER_MAX_S = 5   -- keel 0
-- 2026-09-24: a bot whose man is out of the tank is NOT busy for an order
-- (Andrew: "the man is out of the tank should not stop the interrupt").
-- It takes the order and drives off; the builder walks back to the tank.
-- A capture_pill with the man sent to the pill is not busy either.
-- false = the bot answers "Busy (man_out)" / "Busy (capturing)" and keeps
-- its goal.
M.ORDER_MAN_OUT_TAKES = true   -- keel false
M.ORDER_GOTO_DECOY = true        -- keel false (2026-09-24: KEEL had the soft hold only)
-- 2026-09-25: A BOT KEEPS THE JOB A PERSON GAVE IT (Andrew, PR #393).  Ping
-- pill 1, then ping pill 2, however long after: the bot on pill 1 stays on
-- pill 1 and a FREE bot takes pill 2.  A bot that holds an order from a
-- person (a ping or a chat line; not a scenario hint) answers every auction
-- "no", the way a busy bot does, and if it wins an auction it bid on before
-- it held anything, it offers that order to the others (obo) instead of
-- taking it.  A decoy hold is such an order too, so a ping elsewhere no
-- longer ends it.  An order that NAMES the bot ("socrates attack 5", a
-- selection, all, nearby) still switches it.  With every bot holding a job
-- the auction finds nobody: one bot says "All bots busy", and the order
-- stays known, so a bot that comes free inside ORDER_FOCUS_TICKS takes it
-- (with ORDER_NO_FREE_TAKES_LOWEST on, the cheapest holder switches instead).
-- false = the auction winner leaves its old order for the new one.
M.ORDER_HOLDER_KEEPS_JOB = true   -- keel false
-- 2026-09-25: a repeat ping on the same PILL, BASE or TANK adds one bot per
-- ping.  On plain ground ("go there") it did too; Andrew: it should only
-- refresh the first bot's order.  false = a repeat ping on a ground square
-- refreshes the order and adds no bot while a bot holds it; with no bot on
-- the order (the holder died or let it go, or nobody was free) it sends one
-- bot again and the order stays a one-bot order.  true = every repeat adds
-- one (keel).
M.ORDER_LAND_REPEAT_ADDS = false  -- keel true
-- 2026-09-25: NO FREE BOT, THE CHEAPEST BUSY ONE SWITCHES (Andrew, PR #393).
-- Only used with ORDER_HOLDER_KEEPS_JOB on.  A ping or chat auction that no
-- free bot can take goes to the bot on a person's job with the lowest cost
-- to the new target (a tie goes to the lower player number).  It drops its
-- old order and says "No free bot. Leaving ... for ...".  A bot on a decoy
-- hold is never taken.  The same goes for each slot a repeat ping adds, but
-- never to a bot that already holds that order.  false = nobody goes: one
-- bot says "All bots busy" and the order waits for a bot to come free.
M.ORDER_NO_FREE_TAKES_LOWEST = true  -- keel false
-- 2026-10-04: THE BID PRICES IN A REFUEL STOP AND A FIGHT.  A bot that will
-- stop at a base on the way (shells < SHELLS_LOW on an order that needs
-- shells -- any order when ORDER_REFUEL_SKIP_NO_SHELLS is off -- or armour
-- <= ARMOUR_LOW) bids path(bot -> nearest friendly base) + estimate(base ->
-- target) + ORDER_BID_REFUEL_STOP_COST instead of its straight path.  A bot
-- whose goal is attack_tank or kill_lgm adds ORDER_BID_ENGAGED_COST.  The
-- terms add.  Every term is on the ORDER_BID and ORDER_TAKE debug lines.
-- false = the bid is the travel cost alone (keel).
M.ORDER_BID_STOP_AWARE = true        -- keel false
M.ORDER_BID_REFUEL_STOP_COST = 30    -- keel 0
M.ORDER_BID_ENGAGED_COST = 30        -- keel 0
-- 2026-10-04: A BOT SHOOTING A PILL IS BUSY, AND A HOLDER CAN HAND OFF.
-- Master switch.  With it on:
--   * a bot on attack_pill in a shooting phase (see orders.SHOOTING_PILL)
--     is busy for new orders ("Busy (taking pill)"), its own pick or an order;
--   * a bot on a person's job (ORDER_HOLDER_KEEPS_JOB) that is not busy bids
--     a NORMAL bid + ORDER_HANDOFF_PENALTY on a new auction.  If it wins, it
--     keeps working its old job and asks the team to take that one (obq).  A
--     free bot that claims the old job lets it go to the new one at once; with
--     no claim in ORDER_HANDOFF_WAIT_TICKS it drops the old job and goes.
-- false = holders bid "no" (or the ORDER_NO_FREE_TAKES_LOWEST switch cost),
-- and shooting a pill is not busy (keel).
M.ORDER_HANDOFF = true               -- keel false
M.ORDER_HANDOFF_PENALTY = 15         -- keel 0
M.ORDER_HANDOFF_WAIT_TICKS = 100     -- keel 0
-- CHAINED HANDOFFS (2026-10-04).  The relief auction for a holder's old job
-- is an order auction too, so another holder that is not shooting a pill may
-- win it (with ORDER_HANDOFF_PENALTY) and ask for relief of ITS old job in
-- turn: a 2-3 bot hop toward nearer jobs.  The hop count travels with the
-- relief (obq OLD HOP MASK ROOT ASKER); a relief at hop >= this value takes
-- FREE bots only.  A bot already in the chain (MASK) never bids on it.
-- 0 or 1 = holders answer every relief "no" (single hop; keel).
M.ORDER_HANDOFF_MAX_HOPS = 3         -- keel 0
-- 2026-10-16: A HELD ORDER SKIPS THE WARM-UP.  pick_goal (goals.lua) runs
-- goal selection from the first think a bot holds a usable order, and skips
-- special_mode_goal (harasser / circle reinforce) while it holds one.
-- false = a held order waits for warm-up and special_mode_goal runs (keel).
M.ORDER_SKIPS_WARMUP = true          -- keel false
-- 2026-10-16: THE ORDER'S GOAL KIND FOLLOWS THE TARGET.  Three fixes for
-- order goal loops:
--   * goals.order_goal: "capture pill N" on a live enemy or neutral pill
--     becomes attack_pill (the kill hands over to capture_pill);
--   * goals.order_goal: a base order becomes attack_base or capture_base
--     from the base's state (the kind init.lua's validity check keeps);
--   * orders.lua goal_kind: "capture pill N" on our own live pill is turned
--     down with "pill #N is already ours".
-- false = the order's own kind is used as it is, no refusal (keel).
M.ORDER_GOAL_KIND_FIX = true         -- keel false
-- 2026-10-05 (Andrew): THE HUMAN IS DECOYING FOR US.  A pill shoots the
-- CLOSEST tank in its range; a wall does not stop it picking that tank.  So
-- a human team-mate standing behind a blocker (a wall, or one of our pills)
-- that sits between him and an enemy pill draws that pill's fire into the
-- blocker.  The bot attacking that pill reads it (orders.human_decoy_check,
-- every think) when ALL of these hold:
--   * its goal is attack_pill on that pill (its own pick or an order);
--   * a visible human ally (util.human_ally_near's filter) is within
--     PILL_FIRE_RANGE of the pill (Euclidean tiles);
--   * that human is closer to the pill than our tank (he is its target).
--     With several, the one closest to the pill;
--   * decoy_getaway.block() at the human's square says "wall",
--     "wall_damaged" or "pill" with a value >= HUMAN_DECOY_MIN_BLOCK.
-- The flag stays HUMAN_DECOY_HOLD_TICKS (150 = 3 s) after the tests last
-- held.  It drops at once when the goal is something else, the pill is
-- dead / ours / carried, or the tank dies.  While it stands:
--   * standoff choice (attack.human_decoy_cost): + HUMAN_DECOY_SPACING_COST
--     per tile the spot is inside HUMAN_DECOY_MIN_TILES of the human, and
--     + HUMAN_DECOY_BEHIND_COST per tile the spot is closer to the pill than
--     (the human's distance + HUMAN_DECOY_BEHIND_MARGIN).  Costs, not rules:
--     with every spot close, the bot still attacks;
--   * the human walks to within HUMAN_DECOY_MIN_TILES of the chosen spot: a
--     fresh spot, at most once per HUMAN_DECOY_REPICK_TICKS;
-- 2026-10-14 (Andrew, PR #510 review item 3): the spot-to-human distance
-- above is a PROJECTED distance (HUMAN_DECOY_PROJECTED).  The spot and the
-- human are both pushed out from the pill centre onto the circle of radius
-- PILL_FIRE_RANGE, and the distance is the chord between the two points
-- (2 R sin(dtheta / 2)).  Only the angle round the pill counts: a spot
-- straight behind the human or in front of him is distance 0.  So
-- HUMAN_DECOY_MIN_TILES is 2 (was 5 straight tiles).  false = the straight
-- spot-to-human distance, as before.
--   * HUMAN_DECOY_REPICK_MAX re-picks per standoff (1).  On that re-pick a
--     spot within HUMAN_DECOY_MIN_TILES of the human is not a choice (a
--     rule, not a cost).  If no spot is left, the bot keeps its spot and
--     takes the pill as usual.  No more re-picks until a new goal or a new
--     standoff from another cause.  0 = no limit, as before.  Why: a human
--     standing still beside the only arc made the bot re-pick every
--     HUMAN_DECOY_REPICK_TICKS and never shoot.
--   * no human-near suicide run and no charge now (attack ping or human
--     shooting); a running one ends.  The bot-command + attack ping pair is
--     a person's direct order and still starts the run.
-- Why: the bot rushing in, or parking beside the human, takes the pill's
-- fire off the blocker and onto a tank.
-- false = exactly the old behaviour (no new state is touched).
M.HUMAN_DECOY_AWARE         = true   -- keel false
M.HUMAN_DECOY_MIN_BLOCK     = 0.5    -- keel 0.5 (moot; master off)
M.HUMAN_DECOY_HOLD_TICKS    = 150    -- keel 150 (moot)
-- Andrew Dec 8 2026: 1.5 tiles (was 2; g06 bot1 t=3930 re-picked off a
-- good spot when ally p0 passed 1.78 tiles from it).  MAST keeps 2.
M.HUMAN_DECOY_MIN_TILES     = 1.5    -- keel 5 (moot); mast 2
M.HUMAN_DECOY_SPACING_COST  = 10     -- keel 10 (moot)
M.HUMAN_DECOY_BEHIND_COST   = 20     -- keel 20 (moot)
M.HUMAN_DECOY_BEHIND_MARGIN = 0.5    -- keel 0.5 (moot)
M.HUMAN_DECOY_REPICK_TICKS  = 50     -- keel 50 (moot)
M.HUMAN_DECOY_PROJECTED     = true   -- keel false
M.HUMAN_DECOY_REPICK_MAX    = 1      -- keel 0
-- Re-pick only when we are near our spot (Andrew Dec 8 2026, g06 case:
-- I:/dh_oil50_20261208_1702/g06 bot1 t=3930 was ~21 tiles from its good
-- spot (121.5,111.0) on pill #2 when ally p0 drove past 1.78 tiles from it;
-- the re-pick's hard rule then left only (135,113) in enemy ground, and p0
-- was gone 2 s later).  true => HUMAN_DECOY_REPICK (decoy and stopped-ally
-- causes) waits while our own tank is more than
-- HUMAN_DECOY_REPICK_SELF_RANGE tiles (straight) from the current spot.
-- Nothing is counted while it waits.  Log line HUMAN_DECOY_REPICK_DEFER
-- (at most once per 100 ticks).  false = re-pick at any distance, as
-- before.  MAST and KEEL false.
M.HUMAN_DECOY_REPICK_SELF_GATE  = true
-- Andrew Dec 8 2026: 5 tiles.
M.HUMAN_DECOY_REPICK_SELF_RANGE = 5
-- No blitz without a safe standoff (Andrew Dec 8 2026, g06 case:
-- I:/dh_oil50_20261208_1702/g06 bot1 t=3930, blitz commander on pill #2:
-- the decoy re-pick left 4 spots and the winner (135,113) was in enemy
-- ground; enemy tank #3 was later seen at (143,115) and bot 1 was shot up).
-- true => at the commander's plan_position pick (the first pick and the
-- human-decoy / ally re-pick), a candidate spot is UNSAFE when (A or C)
-- and B:  A = a live pill other than the target that is not ours (hostile
-- or neutral) has the spot in PILL_FIRE_RANGE;  B = enemy ground (the
-- pick's influence term "infl" > 0);  C = an enemy tank we see is within
-- BLITZ_REJECT_ENEMY_TANK_RANGE tiles.  Every candidate unsafe: the
-- commander clears the take (the call closes, soldiers leave), the pill is
-- held off the pool for PP_BLACKLIST_TICKS, and pick_goal re-plans.  One
-- safe candidate: the pick is as before.  Not after GO.  Log lines
-- BLITZ_SPOT_UNSAFE and BLITZ_REJECT_NO_SAFE_SPOT.  false = as before.
-- MAST and KEEL false.
-- This knob OR BLITZ_SPOT_RECHECK turns on two more commander tests (one
-- gate, attack.lua M.blitz_cmdr_spot_safety_on): the first-pick safe filter
-- (the first pick keeps only the safe candidates, same ranking, log line
-- BLITZ_SAFE_FIRST_PICK; none safe = the give-up above) and the moved-spot
-- test (PPT pull, shield winner, approach skip: an unsafe move is dropped,
-- log lines BLITZ_PPT_PULL_UNSAFE / BLITZ_MOVED_SPOT_UNSAFE).
M.BLITZ_REJECT_NO_SAFE_SPOT     = true
M.BLITZ_REJECT_ENEMY_TANK_RANGE = 8   -- Andrew Dec 8 2026: 8 tiles
-- Part A only with a direct shot (Andrew Dec 8 2026): a pill in
-- PILL_FIRE_RANGE of the spot counts for A only when its shell reaches the
-- spot (the C shell simulation, pill shot, pill tile to spot tile; a wall or
-- a live pill in between stops it, a base never stops a pill shell).
-- Used by every caller of the unsafe test (the commander pick, the soldier
-- pick, the re-check on the way).  false = range only.  MAST and KEEL false.
M.BLITZ_STANDOFF_SAFETY_LOS     = true
-- Re-check the blitz standoff on the way (Andrew Dec 8 2026; g06 session 1
-- bot1 t=4460: commander spot (135.9,113.5), enemy tank #3 seen at
-- (143,115); g06 session 2 bot1 t=24250: soldier spot (137.37,134.21),
-- enemy tank #2 at (129,134)).  The test is the BLITZ_REJECT_NO_SAFE_SPOT
-- one (M.blitz_spot_unsafe: (A or C) and B), with B read again at the spot.
-- true => before GO, while a blitz commander or committed soldier drives
-- to its spot (approach) or waits there (blitz_wait), the spot is tested
-- once every BLITZ_SPOT_RECHECK_TICKS.  Unsafe:
--   commander: plan a new spot among the SAFE candidates (same ranking);
--     none safe => give the blitz up as BLITZ_REJECT_NO_SAFE_SPOT does;
--   soldier: pick a new safe spot from the scan, or leave the blitz
--     (BLITZ_SOLDIER_LEAVE_UNSAFE; the pill is held off for PP_BLACKLIST_TICKS).
-- Log line BLITZ_SPOT_RECHECK.  false = as before.  MAST and KEEL false.
-- This knob OR BLITZ_REJECT_NO_SAFE_SPOT also turns on the commander's
-- first-pick safe filter and moved-spot test (see BLITZ_REJECT_NO_SAFE_SPOT).
M.BLITZ_SPOT_RECHECK        = true
M.BLITZ_SPOT_RECHECK_TICKS  = 25   -- Andrew Dec 8 2026: 0.5 s = 25 brain ticks
-- Soldiers test their own standoff too (Andrew Dec 8 2026): the blitz spot
-- pick (negotiation, the quick pick_standoff spot, the scan reposition)
-- skips unsafe spots; no safe spot => the soldier leaves the blitz
-- (BLITZ_SOLDIER_LEAVE_UNSAFE) and the pill is held off for
-- PP_BLACKLIST_TICKS.  false = as before.  MAST and KEEL false.
M.BLITZ_SOLDIER_SPOT_SAFETY = true
-- After a blitz is given up as unsafe (the commander finds no safe spot, at
-- the pick or in the re-check; a soldier leaves because its spot is unsafe),
-- this bot's pool-6 cost for that pill is multiplied by
-- BLITZ_UNSAFE_PENALTY_MULT for BLITZ_UNSAFE_PENALTY_TICKS from the reject
-- tick ("unsafe_rej" term in the pool row), so it does not rejoin at once.
-- The PP_BLACKLIST_TICKS hard skip still runs too.  false = as before.
-- MAST and KEEL false.
M.BLITZ_UNSAFE_PENALTY       = true
M.BLITZ_UNSAFE_PENALTY_MULT  = 2      -- Andrew Dec 8 2026: 2x for 20 s
M.BLITZ_UNSAFE_PENALTY_TICKS = 1000   -- Andrew Dec 8 2026: 20 s = 1000 brain ticks
-- 2026-10-14 (Andrew, PR #510 review item 3): THE STANDOFF IS NEVER ON AN
-- ALLY.  Every standoff pick (pill takes: pick_standoff, the blitz spot pick,
-- plan_position; tank attacks: evaluate_tank_standoff), decoy or not:
--   * no spot on a human ally's square or within STANDOFF_AVOID_HUMAN_TILES
--     squares of it (Chebyshev; 1 = his square and the 8 round it);
--   * no spot on an ally bot's square (STANDOFF_AVOID_ALLY_BOT; the square
--     only).
-- Enemy tanks: no rule.  Allies are the visible ally tanks (the
-- util.human_ally_near filter).  If every spot breaks the rule, the pick
-- is as before (the bot still attacks).  A human who stops on or next to
-- the chosen spot after the pick (the same position two thinks running)
-- makes one re-pick per standoff.  On a decoy pill that re-pick counts
-- toward HUMAN_DECOY_REPICK_MAX.  0 / false = no rule, as before.
M.STANDOFF_AVOID_HUMAN_TILES = 1     -- keel 0
M.STANDOFF_AVOID_ALLY_BOT   = true   -- keel false
-- Test seam: a bitmask of seats the detection reads as human even though
-- the engine flags them as bots.  The scenario gate has no human seat, so
-- its arena (tests/scenario/order_human_decoy) sets this with bot_init.
-- It touches the detection only (orders.human_decoy_check, and the human
-- test of ally_fire_lane.lua, tests/scenario/allyfire_a_*), never the
-- human-near run or charge now.  0 = no seat.
M.HUMAN_DECOY_TEST_HUMANS   = 0      -- keel 0
-- 2026-10-14 (Andrew): AN ALLY BOT DECOYS TOO.  true = the detection
-- (orders.human_decoy_check) takes a visible ally BOT as the decoy under the
-- same tests as a human: in the pill's range, strictly closer to the pill
-- than us, and decoy_getaway.block() at its square >= HUMAN_DECOY_MIN_BLOCK.
-- Strictly closer means two bots never each take the other as the decoy.
-- Every decoy rule (stay wide, no rush, the projected spacing, the re-pick,
-- the stopped-ally re-pick, the standoff ring) then uses that ally.
-- false = humans only (and HUMAN_DECOY_TEST_HUMANS seats).
M.HUMAN_DECOY_ALLY_BOTS     = true   -- keel false
-- 2026-10-14 (Andrew): NO OWN BLOCKERS ON A DECOY PILL.  While the decoy
-- flag stands on the goal's pill, the take is not a protected (PPT) take
-- (PPT_SKIP reason=human_decoy) and the wall commit builds no wall
-- ("decoy: no own blockers"), so a flag that comes after the plan counts
-- too.  The ally's blocker is the cover.  false = walls as before.
M.HUMAN_DECOY_NO_BLOCKERS   = true   -- keel false
-- HUMAN_DECOY_CAND logging.  Each standoff pick on a decoy pill logs one
-- line: the winner, its terms and how many spots had human-decoy costs.
-- true prints every candidate row; logging only, no behaviour.
M.HUMAN_DECOY_CAND_LOG      = false
-- DECOY GETAWAY (Andrew, 2026-09-24).  A decoy hold (ORDER_GOTO_DECOY) looks
-- for a way out the moment it starts: a chain of up to
-- DECOY_GETAWAY_MAX_STEPS squares, each one ring further out from the start
-- square than the one before (never sideways or back: the walls behind are
-- shot away by then), each one shielded from the counted pills by a wall or
-- one of our own pills, or out of their range.
-- A square's SAFETY is the mean over those pills of how well it is shielded
-- from each one: a full wall DECOY_GETAWAY_WALL_FULL, a damaged wall
-- DECOY_GETAWAY_WALL_DAMAGED, our pill health / PILLS_MAX_HEALTH, out of
-- range 1.0, open 0.  A tree or a boat is not cover.  A chain scores the sum
-- of its squares' safety with the LAST square counted
-- DECOY_GETAWAY_LAST_WEIGHT times.  The bot parks facing the next square of
-- the chain; DECOY_GETAWAY_HITS armour losses taken while parked (counted
-- from its arrival on that square) move it ONE square.  Hits on the way do
-- not count.  At the last square it parks and the hold ends the way it
-- always does.  It looks again at most every DECOY_GETAWAY_RESCAN_TICKS, and
-- only when a pill or a shield changed.  See decoy_getaway.lua.  false = the
-- hold never moves (as before).
M.DECOY_GETAWAY              = true   -- keel false
M.DECOY_GETAWAY_MAX_STEPS    = 5      -- keel 5 (moot; master off)
M.DECOY_GETAWAY_HITS         = 1      -- keel 1 (moot)
M.DECOY_GETAWAY_LAST_WEIGHT  = 2.0    -- keel 2.0 (moot)
M.DECOY_GETAWAY_RESCAN_TICKS = 50     -- keel 50 (moot)
-- 2026-10-05: WATCH THE WALLS THAT BLOCK A COUNTED PILL.  A counted pill
-- whose shell does not reach the decoy square is not in P, and the scan
-- remembers the square that stopped its shell (a wall, or a pill of ours).
-- The look-again check also watches those squares (their terrain, and the
-- owner and health of a pill on them), so a wall shot away mid-hold starts
-- a fresh scan.  Before this, a hold with no chain watched only the tank
-- square and the counted pill ids: a pill whose wall fell kept shooting a
-- bot that never looked again (recorded game 20261005_232149, bot4).
-- false = only the chain's own shield squares are watched (as before).
M.DECOY_GETAWAY_WATCH_BLOCKED = true  -- keel false
-- 2026-10-05: A HIT WITH NO CHAIN LOOKS AGAIN AT ONCE.  Parked with no
-- chain, an armour loss starts a fresh scan in the same think, without the
-- DECOY_GETAWAY_RESCAN_TICKS wait.  If that scan finds a chain, the hit is
-- kept as the hit that moves the bot, so it steps at once.  (A chain found
-- by any other scan still waits for a fresh hit, as before.)  false = a hit
-- with no chain does nothing until the next look-again check (as before).
M.DECOY_GETAWAY_HIT_RESCAN    = true  -- keel false
-- 2026-10-06: THE FAST BLOCKED WATCH.  The blocked-pill squares above are
-- checked every this many brain ticks, apart from the look-again check
-- (DECOY_GETAWAY_RESCAN_TICKS, which keeps the tank square, the counted
-- pills and the chain's shields).  The check reads terrain only; a scan runs
-- only when a watched square changed.  Recorded game 20261005_232149: the
-- wall fell at t=1956 and the next look came at t=1980.
M.DECOY_GETAWAY_WATCH_TICKS   = 1     -- keel 50
-- 2026-10-06: THE RECENTLY DEAD PILL.  A pill that died this many brain
-- ticks ago or less still counts for the getaway (the counted pills, P,
-- the chain search, the blocker step's closest pill): its shells are still
-- in flight.  The hold's own pill count (orders.decoy_pills) is not
-- changed.  Recorded game 20261006_002825 (bot2): pill 4 died at t=3152,
-- the t=3169 scan dropped it and drove the chain down its line, and its
-- shells in flight hit the bot three times.  0 = a dead pill never counts.
M.DECOY_GETAWAY_DEAD_PILL_TICKS = 40  -- keel 0
-- 2026-09-26: THE MOVE TIMEOUT.  A getaway move that has not reached its
-- square after this many ticks (the square still drivable, but an enemy tank
-- on it or a long pathfinder detour) parks on the square the tank is on and
-- scans again from there.  Before the cap the tank drove about under fire for
-- the rest of the hold, hits not counted and fights refused.
M.DECOY_GETAWAY_MOVE_TICKS   = 300    -- keel 300 (moot)
M.DECOY_GETAWAY_WALL_FULL    = 1.0    -- keel 1.0 (moot)
M.DECOY_GETAWAY_WALL_DAMAGED = 0.5    -- keel 0.5 (moot)
-- CLOSENESS (Andrew: "we should favor tiles that are closer to the pillbox.
-- Decoying is easier when the decoyer is close to the pillbox").  A square's
-- value in the chain score is safety + DECOY_GETAWAY_PROX_WEIGHT * prox,
-- prox = max(0, 1 - d / PILL_FIRE_RANGE), d = the straight-line distance in
-- tiles to the nearest counted pill.  It never makes an open square usable.
-- 0 = safety alone.
M.DECOY_GETAWAY_PROX_WEIGHT  = 0.5    -- keel 0
-- 2026-09-24: THE BLOCKER STEP (Andrew: consider ONLY the CLOSEST hostile
-- pill; move on when the blocker has "2 or less shots left").  Parked on a
-- chain square (never the decoy square), the shell line from the counted
-- pill closest to the PARK square, to the park square (not to the tank: a
-- knock off the square keeps the same line), is walked for blockers: walls
-- (full or damaged) and live pills of ours or an ally's.  With two or more
-- blockers on it the tank waits.  With one, that LAST blocker alone is
-- counted: the pill shells it still stops are the shots left.  With none,
-- shots left is 0.  Shots left <= DECOY_GETAWAY_BLOCKER_SHOTS moves the tank
-- on without waiting for a hit.  A hit still moves it.  A shell that stops
-- short of the park square: no count.  (Comment corrected 2026-09-26: it
-- used to say the line ran to the tank and the shots of every blocker were
-- summed.)  false = hits only.
M.DECOY_GETAWAY_BLOCKER_STEP  = true  -- keel false
M.DECOY_GETAWAY_BLOCKER_SHOTS = 2     -- keel 2 (not used: the step is off)
-- 2026-10-06 (Andrew): THE BLOCKER STEP also runs while parked on the decoy
-- square itself, before the first step, by the same rule (closest counted
-- pill, its last blocker, shots left <= DECOY_GETAWAY_BLOCKER_SHOTS: step to
-- the chain's first square).  A hit still moves it too.  Recorded game
-- 20261006_011834 (bot0): the wall between pill 12 and the decoy square was
-- damaged at t=5482 and the bot waited for a hit until t=5529.
-- false = the first step waits for a hit.
M.DECOY_GETAWAY_BLOCKER_STEP_FIRST = true  -- keel false
-- 2026-10-14 (Andrew, PR #510 review item 4): THE BLOCKER CHECK CADENCE.
-- THE BLOCKER STEP's check (the closest counted pill and its shell trace to
-- the park square, M.closest_pill + M.blockers) runs every Nth think, not
-- every think.  Between checks the last result is used again.  The bots are
-- staggered: a bot checks when (tick + player number) % N == 0.  A check
-- runs at once (whatever the tick) when there is no result yet, the park
-- square changed, the result is N or more thinks old, the pill is gone,
-- died, came alive, moved, changed owner or is not counted any more, or a
-- blocker on the line changed (a wall damaged or gone, a pill of ours
-- changed armour).  The wall-hit sounds are still heard every think and the
-- last wall's shots are worked out again from the hit ledger every think,
-- so a hit counts at once.  1 = every think.
M.DECOY_GETAWAY_BLOCKER_CHECK_EVERY = 4  -- keel 1
-- 2026-10-06 (Andrew): THE SHIELDED CHAIN.  With no counted pill able to
-- reach the decoy square (P empty), the scan still builds a chain against
-- the counted pills blocked only by a blocker (a full or damaged wall, a
-- live pill of ours or an ally's), as if they could reach, scored the same
-- way.  So a chain is ready before the wall falls and the blocker step has
-- a square to step to.  The SCAN line names them Ps=[..].  false = no
-- chain while P is empty.
M.DECOY_GETAWAY_SHIELDED_CHAIN = true  -- keel false
-- 2026-10-06 (Andrew): STAY THE CLOSEST.  Every chain square must be
-- strictly closer (edist, square centres) to each pill the chain is
-- against than every visible human ally tank within PILL_FIRE_RANGE of
-- that pill, so the pill keeps shooting the bot, not the human.  A square
-- that fails is not used.  false = humans are not looked at.
M.DECOY_GETAWAY_STAY_CLOSEST = true    -- keel false
-- The engine rules the shots left are worked out from: building_life
-- (BUILDING_LIFE, src/bolo/internal/building.h) and pill_shell_damage
-- (PILLBOX_SHELL_DAMAGE, src/bolo/internal/pillbox.h).  A full wall stops
-- WALL_LIFE + 1 shells; a damaged wall's life left is hidden, so it counts
-- 1; a pill stops ceil(armour / PILL_SHELL_DAMAGE).  WALL_LIFE is the
-- classic 4 here; live_physics.lua (group WALL) sets it to the live
-- info.rules.building_life when the rules arrive.
M.DECOY_GETAWAY_WALL_LIFE     = 4     -- keel 4
M.DECOY_GETAWAY_PILL_SHELL_DAMAGE = 1 -- keel 1
-- 2026-09-24 (Andrew): the diagonal step.  When the next chain square is
-- diagonal to the tank's square, the nav Dijkstra often goes round by a
-- side square: a diagonal edge costs DMUL8 1.41 x the WHOLE step cost,
-- danger included (brain_pathfinder.c, slate expand, new_g = g + tc *
-- DMUL8[d]), so a side square with less pill danger is cheaper.  Under
-- fire that is two slow turns.  true = while a getaway MOVES, drive
-- straight at a diagonal next square when both side squares and the
-- square itself are drivable (no wall, pill or deep sea: the same corner
-- rule the pathfinder uses).  Other goals are not changed.
M.DECOY_GETAWAY_DIAGONAL      = true  -- keel false
-- Auction window.  The design said 6 ticks; a brain thinks every 2 game
-- ticks and a bid is seen on the ally's NEXT think, so 6 is tight -- 10
-- gives every ally one full round trip.  The auction still ends EARLY the
-- moment every active ally has answered, so the window is only a cap.
M.ORDER_AUCTION_TICKS   = 10     -- keel 10 (moot; master off)
-- Steal hysteresis: a free bot takes a live order off its holder only when
-- its own travel price is lower by BOTH of these, and only after the holder
-- has had the job for ORDER_STEAL_HOLD_TICKS.
M.ORDER_STEAL_PCT       = 0.20   -- keel 0.20 (moot; master off)
M.ORDER_STEAL_MIN_TILES = 2      -- keel 2 (moot; master off)
M.ORDER_STEAL_HOLD_TICKS = 100   -- keel 100 (moot; master off)
-- Bids are Dijkstra COST units, not tiles, so the min-tiles rule above is
-- converted with this "what one plain tile costs" scale.
M.ORDER_TILE_COST       = 4      -- keel 4 (moot; master off)
-- `nearby <verb> <target>`: every bot within this many tiles OF THE TARGET
-- (never of the sender -- distance is always measured to the target so every
-- bot computes the same answer).
M.ORDER_NEARBY_TILES    = 10     -- keel 10 (moot; master off)
-- THREE SHOTS = COME HERE.  The server's "!goto <mx> <my> <sx> <sy>" line
-- carries the SHOOTER's tile, and only a bot inside the shooter's screen
-- takes the order: this is how far that reaches, measured the way a screen
-- is (the larger of the two axes), so 14 is the 29x29 view.  A "!goto x y"
-- with no shooter tile -- a human typing it -- keeps ORDER_NEARBY_TILES.
M.ORDER_SHOT_VIEW_TILES = 14     -- keel 14 (moot; master off)
-- A line of only bot names SELECTS them; the sender's next order goes to the
-- selected set with no auction.  The selection lapses after this.
M.ORDER_SELECT_TICKS    = 500    -- keel 500 (moot; master off)
-- The same order said again to a bot that already holds it refreshes the
-- focus AND gets one "Still on it." line back.  This is the floor between
-- two of those lines, so a key held down cannot fill the chat with them.
-- 50 ticks = 1 s.
M.ORDER_REPEAT_ACK_TICKS = 50    -- keel 50 (moot; master off)
-- `attack <tank name>`: how long the named tank may be missing before the
-- order ends.  From inside the brain a dead tank and one that drove out of
-- sight look the same -- it drops out of the object scan and its remembered
-- ghost ages out -- so one timer covers both.  Long enough that a blink
-- behind a forest is not the end of the job.  500 ticks = 10 s.
M.ORDER_TANK_LOST_TICKS = 500    -- keel 500 (moot; master off)
-- Price of an ordered goal the pools did not offer this tick (a defend_pill
-- with no alarm, a take_cover with no trigger, an attack_tank out of engage
-- range).  Low enough to beat the rejected strategic field, high enough that
-- a real emergency (flee at critical armour, a builder in reach) still wins.
M.ORDER_INJECT_COST     = 20     -- keel 20 (moot; master off)
-- Orders that do NOT need shells (sweeping a dead pill, retreating, taking a
-- neutral base) send the bot straight there: the refuel row is rejected too
-- while armour is above the escape line.  false = refuel competes as usual.
M.ORDER_REFUEL_SKIP_NO_SHELLS = true   -- keel false
-- Goal kinds that keep bidding under an order.  Everything NOT in here is
-- STRATEGIC and gets the "order" reject while the slot is live.  A knob so
-- the split can be retuned without touching goal selection.
-- NOT in PRESETS.keel: a preset entry must be a scalar (_cfg_set refuses
-- tables), and the master switch above already turns the whole feature off.
M.ORDER_REACTIVE_KINDS = {
  attack_tank = true, kill_lgm = true, take_cover = true,
  refuel_at_base = true, flee_to_base = true, flee_pill = true,
  escape_water = true, rescue_lgm = true, kill_me_wait = true,
  mine_crater = true, none = true,
}
-- "A stuck escape in progress" for busy().  The old test read
-- state._stuck_escape_count, which counts CONSECUTIVE stuck recoveries at one
-- tile and is only ever zeroed when it reaches its own hard-escape threshold
-- or on respawn -- so one stuck moment early in a game left the bot "busy"
-- for the rest of it and it could never take an order.  state.stuck_for is
-- the live counter (zeroed the moment the tank moves or fires), and 150 is
-- the same tile-stuck limit steering.lua uses to fire its escape.
M.ORDER_STUCK_BUSY_TICKS = 150   -- keel 150 (moot; master off)

-- ══════════════════════════════════════════════════════════════════════════
-- BOT COMMANDS — stage 2 (pings, focus, reposition switch, the speaking bot)
-- ══════════════════════════════════════════════════════════════════════════
-- PINGS.  The engine already delivers a teammate's smart ping to the brain as
-- an EVENT_PING; orders.lua turns the BOT COMMAND kind into an order and the
-- CAUTION kind into a cancel/retreat.  The tile the ping lands on picks the
-- verb (enemy live pill -> attack, dead pill -> sweep, enemy/neutral base ->
-- capture, our own pill/base -> defend, an ally bot -> select it, an enemy
-- tank -> attack_tank, open ground -> go there and hold).
-- A ping resolves to whatever sits on the EXACT tile; only when that tile is
-- empty is the 3x3 ring searched, and then the nearer candidate wins (ties on
-- player number).  This is the ring radius, in tiles.
M.ORDER_PING_RING = 1            -- keel 1 (moot; master off)
-- How long a ping order's anchor tile stays matchable, so a repeat ping in
-- the same 3x3 ADDS a bot to the same order instead of opening a new one.
-- Same clock as the focus timer.
M.ORDER_PING_MATCH_TICKS = 3000  -- keel 3000 (moot; master off)

-- FOCUS.  "focus bases" / "take bases" / "focus pills" / "take pills" /
-- "focus off" in chat.  Team-wide, for the whole game or until changed, and
-- `cancel all` does not touch it.  It works by PRICING, not by rejecting: the
-- OTHER class pays this multiplier and the focused class keeps its real price,
-- so a pill never becomes artificially cheap next to attack_tank, refuel,
-- escape or take_cover and survival still wins when it should.
--   focus bases -> every PILL goal pays it
--                  (attack_pill, capture_pill, defend_pill, repair_pill,
--                   reposition, place_pill_strategic)
--   focus pills -> every BASE goal pays it (capture_base, attack_base)
-- Applied at ONE choke point, the assembled-pool pass in goal_selection right
-- beside the pill-suicider surcharge, and shown in every affected row's term
-- breakdown as "|focus: x3.0 (bases)" so the panel stays hand-computable.
M.FOCUS_OTHER_COST_MULT = 3.0    -- keel 1.0 (no focus factor at all)
-- The speaking bot re-broadcasts the team's focus and reposition settings on
-- this period so a bot that joined or respawned late latches the same values.
-- The settings ride their own /info verbs (obf / obp) rather than the state
-- slate, which is already close to the 124-byte batch budget.
M.ORDER_LATCH_REBROADCAST_TICKS = 1500   -- keel 1500 (moot; master off) 30 s

-- BOT PINGS.  When a team turns this on, a bot puts an ATTACK marker on the
-- map every time it takes an attack_pill or attack_tank goal, so the team can
-- see what the bots are going for without reading chat.  ON by default
-- (2026-09-29): the markers show the team what the bots do while the bots
-- stay quiet in chat (BOT_CHAT_DEFAULT below).  The team setting is
-- "bot pings on" / "bot pings off"; this is the value a game starts at.
--
-- The ON_MY_WAY marker a bot places when it takes an ORDER is NOT covered by
-- this switch.  That one answers a person who just gave the order, so it is
-- always sent.
M.BOT_PINGS_DEFAULT      = true   -- keel false (2026-09-29: pings on by default)
-- DO THE BOTS SPEAK THEIR GOAL CONFIRMATIONS?  The team setting is "bot chat
-- on" / "bot chat off"; this is the value a game starts at, and it is FALSE
-- (2026-09-29): the bots are quiet until a team says "bot chat on", and
-- "bot pings" (ON by default) shows their goals on the map.  Off silences the goal
-- lines only -- the ack, the group ack, "Still on it.", "holding 10s",
-- "Released", "Refuelling, coming back".  An answer a person is owed for a
-- line they just typed (help, "didn't understand", "Busy", the setting
-- confirmations) is never silenced: see sayg in orders.lua.
M.BOT_CHAT_DEFAULT       = false  -- keel true (moot; master off)
-- WHO HEARS "init updated: N tokens", the line a bot says when a scenario
-- hands it a new init table (game.bot_init).  false = the allied BOTS only:
-- Virus retunes a bot on every infection and Pillbox Tag on every tag, and
-- each time every bot said the line to every human on its team.  true = the
-- whole team, humans included (the old line).
M.BOT_INIT_LINE_TO_HUMANS = false -- keel true (2026-10-01: newswire spam)
-- A "Busy (...)" answer to a SCENARIO HINT.  A hint has no person behind it,
-- so true drops the line; a hint a busy bot cannot take is refused in
-- silence, as a hint that cannot be built already is.  false = say it.
M.ORDER_HINT_BUSY_SILENT  = true  -- keel false (2026-10-01: newswire spam)
-- The "release" SCENARIO HINT (2026-10-14): ends whatever order the bot
-- holds -- the held order, its travel lock and its hold phase, and a running
-- patrol or escort -- and gives no new one, so goal selection runs on its
-- own at once.  NO SCRIPT SENDS IT TODAY.  Pillbox Tag was written to send
-- it when the prize went up, to call off a chase order that would otherwise
-- hold for up to ORDER_FOCUS_TICKS, and then moved to a forced attack order
-- on the prize instead (2026-10-15).  The verb is kept for a future scenario
-- that needs to end an order without giving a new one.
-- false = the verb is unknown and ignored in silence (the brain had no word
-- that only ends an order; a script sent "hold", a goto to its own square).
M.ORDER_RELEASE_HINT      = true  -- keel false (2026-10-14: Pillbox Tag)
-- The "attack" SCENARIO HINT takes `pill = N` (2026-10-14): the same
-- attack_pill order a person gets with "attack pill <id>".  N is the
-- script's 1-based pillbox number, so the order is on the brain's pill N - 1.
-- Pillbox Tag sends it to each hunter when the prize is set down.
-- false = the `pill` key is not read: an attack hint names a `player` only,
-- and one with only `pill` is ignored.
M.ORDER_HINT_ATTACK_PILL  = true  -- keel false (2026-10-14: Pillbox Tag)
-- A FORCED attack-pill SCENARIO HINT (2026-10-15): { verb = "attack",
-- pill = N, force = true }.  While the bot holds that order, its attack on
-- that pill does not give the take up for a preference: an enemy builder
-- within PILL_DANGER_NEARBY_RADIUS of the pill (it holds and fires, as a
-- committed blitz does) and the armour-vs-pill-HP floors at approach,
-- build_walls and charge (as CHARGE NOW does).  Aborts where the take cannot
-- go on (no shells, pill dead, no shot, a stall) still apply.  Pillbox Tag
-- forces the hunters' attack on the built prize, which an enemy builder
-- beside it otherwise made them pick and drop every few ticks.  Only the
-- scenario hint has the key; chat and bot commands cannot force.
-- false = the `force` key is not read.
M.ORDER_HINT_FORCE        = true  -- keel false (2026-10-15: Pillbox Tag)
-- FINISH RUN (2026-10-15, Andrew: "if the pillbox is <= 4 health, ... path
-- to the pill itself and then as soon as there's a clear line of fire,
-- shoot").  A take on a FORCED scenario attack order (ORDER_HINT_FORCE:
-- Pillbox Tag's hunters on the built prize) whose pill has 1 to
-- FINISH_RUN_MAX_ARMOUR armour skips plan_position, the standoff and the
-- approach spot: it rides kill_hardline (attack.lua M.finish_run_update),
-- drives the path to a square beside the pill at top speed, shoots the walls
-- on that path, and fires the moment the shell line to the pill is clear and
-- in reach, until the pill dies.  Only a forced order starts it, so only a
-- scenario that forces one (Pillbox Tag, walled.FINISH_RUN) gets it.
-- false = the old way (plan_position, standoff, approach).
M.FINISH_RUN              = true  -- keel false (2026-10-15: Pillbox Tag)
M.FINISH_RUN_MAX_ARMOUR   = 4     -- keel 4 (moot while FINISH_RUN is off)
-- When no square beside the pill can be reached, the run gives way to the
-- old way (plan_position) and may not start again on that goal for this many
-- ticks.  0 = wipe the bad squares and try again on the very next think,
-- which repeats a failed path search every think while the pill stays
-- sealed off.
M.FINISH_RUN_RETRY_TICKS  = 25    -- keel 0 (2026-10-16)
-- A REPEATED HINT IN THE HOLD PHASE (2026-10-15).  The same hint again while
-- the bot holds that go-there order on its square sets the hold clock
-- (ORDER_GOTO_HOLD_TICKS), as a repeated chat line does.  false = it sets the
-- 60 s focus (ORDER_FOCUS_TICKS), so a "hold" hint sent every 500 ticks kept
-- the hold for ever.
M.ORDER_HINT_HOLD_EXPIRY_FIX = true  -- keel false
-- A DEAD PILL BESIDE A BOT ON AN ORDER (2026-10-15).  While an order is held,
-- capture_pill for a dead pill (health 0, not carried, any owner, our own
-- team's too) within ORDER_NEAR_DEAD_PILL_RADIUS squares (Chebyshev, from the
-- tank's square) is NOT given the "order" reject: it competes at its normal
-- cost.  In a go-there hold it can win as a fight would, so the bot picks
-- the pill up and then goes back to the held square.  On human_fort seed 1
-- player 0 sat 8.7 s on a "hold" beside his own team's dead prize.
-- false = every capture_pill is rejected under an order, as before.
M.ORDER_NEAR_DEAD_PILL_CAPTURE = true  -- keel false
M.ORDER_NEAR_DEAD_PILL_RADIUS  = 2     -- keel 2 (moot; the bool is off)
-- FIGHT COST MULTIPLIER (2026-10-14): a script makes this bot's tank fights
-- and hiding dearer with game.bot_init(p, { cfg = "FIGHT_COST_MULT=10" }).
-- Every attack_tank, kill_lgm and take_cover row in the pool costs
-- FIGHT_COST_MULT times as much, after the influence scaling and before
-- hysteresis (FINAL_SCORES prints it as fight=).  Pillbox Tag sets it on the
-- hunters while the prize stands as a fort, so the fort is the target and an
-- enemy tank or a safe tile is only rarely worth the detour, and puts it
-- back to 1 when the prize is picked up.
-- Not applied:
--   * to an ordered row (a person or a script asked for that goal), or to
--     the "kill me" delivery row (an attack_tank on an ALLY);
--   * to a reject sentinel row (cost at or above TAKE_COVER_REJECT_COST);
--   * while armour is at or below ARMOUR_CRITICAL, the line where every
--     order pauses: a dying tank fights back or hides at the normal price.
-- 1.0 = no change (the default: nothing in an ordinary game sets it).
M.FIGHT_COST_MULT         = 1.0
-- false = FIGHT_COST_MULT is not read: a script that sets it changes nothing.
M.FIGHT_COST_MULT_ENABLED = true  -- keel false (2026-10-14: Pillbox Tag)
-- ROUND-SCOPED cfg= KNOBS (2026-10-14): constants a RUNNING brain takes from
-- game.bot_init (Brain.on_init), but a NEW brain does not take from the init
-- table it starts with.  Every round starts every bot on a fresh brain built
-- from the last table the script handed it, so a knob a script set for one
-- moment of a round (Pillbox Tag's x10 while the prize stands as a fort)
-- would otherwise come back on at the next round's first tick, even on
-- another map or with no script at all, and the script, which starts the new
-- round believing the knob is at its default, would never put it back.  At
-- start-up such a token is refused (logged, IGNORED) and the knob stays at
-- its constants.lua value.  A table, so cfg= cannot change the list.
M.CFG_RUNTIME_ONLY = { FIGHT_COST_MULT = true }
-- Shortest gap between two ATTACK markers from the SAME bot about the SAME
-- target.  A bot re-plans the same goal often, and without this every replan
-- would put another marker on the same pill.  1500 ticks is 30 s.
M.ORDER_PING_REPEAT_TICKS = 1500  -- keel 1500 (moot; master off) 30 s

-- PING SUICIDE RUN (Andrew, 2026-09-24).  A person puts a BOT COMMAND ping
-- on an enemy pill and then, within PING_SUICIDE_WINDOW_TICKS, an ATTACK ping
-- on the SAME pill.  Every allied bot whose goal is attack_pill on that pill
-- (the bots the bot command sent, and any bot that was already attacking it)
-- goes on a SUICIDE RUN: straight at the pill, firing, with nothing allowed
-- to stop it -- no refuel, no flee, no take_cover, no shell or armour gate,
-- no LGM rescue.  It holds until the tank dies or the pill is dead (armour 0,
-- ours, carried, or gone).  A "cancel" line or a caution ping is the one
-- escape hatch.  See orders.lua (PING SUICIDE RUN) for the whole rule.
-- The window is in BRAIN ticks: the brain thinks every second engine tick,
-- so 50 brain ticks = 1 s.  The order is bot command FIRST, attack SECOND.
M.PING_SUICIDE_ENABLED      = true   -- keel false (2026-09-24: KEEL had no suicide run)
M.PING_SUICIDE_WINDOW_TICKS = 50     -- keel 50 (moot; PING_SUICIDE_ENABLED off)
-- When no square beside the pill can be reached, the run does not end: it
-- forgets which squares failed and tries them all again after this long.
M.PING_SUICIDE_RETRY_TICKS  = 50     -- keel 50 (moot; PING_SUICIDE_ENABLED off)
-- AIM (2026-10-02, bot bug): the run used to steer its heading along the
-- path and fire whenever that heading was within HARDLINE_FIRE_AIM_TOL (8
-- brads = 11 degrees) of the pill.  At 7 tiles that is 1.4 tiles off, so the
-- shells flew past the pill, and once the path bent away the bot stopped
-- firing.  Now, once a shell can reach the pill with a clear line, the bot
-- turns to FACE the pill (and drives at it), and fires only when the shell
-- line passes within SUICIDE_AIM_HIT_HALF_TILES of the pill centre.  A shell
-- reaches gunrange/2 tiles; the bot fires only within that plus
-- SUICIDE_AIM_REACH_PAD_TILES (the old gate used + 1, so shells fell short).
-- The CHARGE NOW rush (PING_ATTACK_CHARGE_NOW below) aims the same way.
M.SUICIDE_AIM_AT_PILL         = true  -- keel false (old: aim along the path, 8-brad gate)
M.SUICIDE_AIM_HIT_HALF_TILES  = 0.4   -- keel 0.4 (moot; SUICIDE_AIM_AT_PILL off)
M.SUICIDE_AIM_REACH_PAD_TILES = 0.5   -- keel 0.5 (moot; SUICIDE_AIM_AT_PILL off)
-- PACE (2026-10-02, Andrew): the run stays about SUICIDE_PACE_AHEAD_TILES
-- closer to the pill than the nearest visible human team-mate.  Not that
-- far ahead: top speed.  Lead kept (or no human visible) and already
-- aiming at the pill in shell reach: hold still and keep firing; it pushes
-- in only to keep the lead.  Not yet aiming: the old cruise speed.
-- 0 = off (old behaviour: always cruise speed).
M.SUICIDE_PACE_AHEAD_TILES    = 1     -- keel 0 (off)
-- A suicide run holds at max shell range; when pill hits shove it past
-- (range - SUICIDE_HOLD_MARGIN_TILES) it accelerates back in at top speed.
-- A CHARGE NOW rush paces the same way (one shared pace block, steering.lua).
M.SUICIDE_HOLD_MARGIN_TILES   = 0.5   -- keel 0 (moot; SUICIDE_AIM_AT_PILL off)
-- CHARGE NOW (2026-10-02, Andrew): an ATTACK ping from a human team-mate on a
-- pill this bot is attacking (its attack_pill goal, ordered or its own) means
-- "go now".  No blocker standing in the take's wall slots yet: the bot drops
-- the plan and charges in to shell range, firing as it goes (kill_hardline,
-- with the SUICIDE_AIM_* aim and the suicide run's SUICIDE_PACE_AHEAD_TILES /
-- SUICIDE_HOLD_MARGIN_TILES pace: it holds at max shell reach, pushes back
-- in when pill hits shove it out, and pushes closer to stay ahead of a human
-- team-mate).  No tile beside the pill reachable: the goal is kept and it
-- falls back to the careful way below.  A blocker already up: it carries
-- on the careful way (standoff, aim, fire) but builds no more walls,
-- gathers no trees and waits for nothing (no blitz wait, no anger
-- cool-down).  NOT a suicide run:
-- refuel, flee and armour checks stay (CHARGE_NOW_IGNORE_SAFETY below waives
-- them).  Ends when the goal leaves that pill,
-- the pill dies or is ours, the tank dies, or a caution ping lands on the bot
-- or the pill.  The bot-command + ATTACK double ping is still the suicide
-- run; this is the ATTACK ping on its own.
M.PING_ATTACK_CHARGE_NOW      = true  -- keel false

-- CHARGE NOW IGNORES SAFETY (2026-10-02, Andrew): "If [a human] pings the
-- attack on the pill already targeted by the bot, it should then ignore its
-- own armour, trees, ammo and just go in."  While charge-now is on (state.
-- _charge_now, goal._charge_now) the bot takes the suicide run's waivers:
--   * pick_goal keeps the attack_pill goal (goals.lua), so no refuel, no
--     flee, no take_cover and no critical-armour order pause can win;
--   * no armour-floor abort in attack.lua (armour_unsafe_for_pill_take and
--     the carrying-a-pill floor on approach), no emergency pill drop;
--   * no "not enough shells" abort, and 0 shells does not invalidate the
--     goal (init.lua): it drives in with no shells, like the suicide run;
--   * no "Refuelling, coming back" chat line.
-- Trees were already skipped by charge-now itself.  Unlike the suicide run
-- it still ends when the goal ends, and the careful (blocker standing)
-- path is kept.  false = the PING_ATTACK_CHARGE_NOW behaviour as it was:
-- refuel, flee and armour checks stay.
M.CHARGE_NOW_IGNORE_SAFETY    = true  -- keel false

-- 2026-10-11 (Andrew; Virus horde): false = a solo take (not a 2+ blitz)
-- does not abort in charge or shoot_pill when its shells (plus on-target
-- shells in flight) are fewer than the wall shots plus the pill's HP. The
-- horde's shells come back on their own, so it keeps firing instead of
-- dropping the take. The 200-tick no-progress timeout still ends a take that
-- lands nothing. true = today.
M.SOLO_SHELL_ABORT = true

-- SHOOT_PILL_ABORT_FIX (2026-12-06, bot bug, Andrew ordered the fix; debug
-- session 20261206_014555_1_shakedown_bcb, player 0, pill #8 at (107,106),
-- t=10072). The shell check in shoot_pill and charge dropped a take that was
-- landing: "obstacles=1 hp=15 needed=16 have=15 inflight=0". Two faults:
--   1. Our shell fired at 10046 was one step from the tree at (109,108) and
--      cleared it, but the tree still counted as 1 shot to clear.
--   2. Our shells fired at 10059 and 10072 were in the air toward the pill
--      (they hit it at 10110 and 10123), but they counted as 0 in flight,
--      because the tree still stood on their line.
-- true: each shell in the air, oldest first, lands on the first tree or wall
-- on its line that still needs hits; a square that gets the hits it needs
-- costs no more shots, and later shells fly on through it. Same hit costs
-- as before (tree 1, wall 5, half wall 4); no new value. Logs
-- SHOOT_PILL_ABORT_FIX_KEEP / CHARGE_ABORT_FIX_KEEP when this keeps a take
-- the old count would drop. false = the old count. KEEL / MAST: false.
M.SHOOT_PILL_ABORT_FIX = true

-- A HUMAN SHOOTING THE PILL = CHARGE NOW (2026-10-02, Andrew).  A bot with
-- an attack_pill goal (ordered or its own) that sees a human team-mate
-- shooting at that pill (orders.note_human_shooting: a shell that human
-- fired on or at the pill, within ORDER_HUMAN_SHOOTING_WINDOW_TICKS) charges as if
-- that human had sent an ATTACK ping on the pill: same record, same
-- behaviour, CHARGE_NOW_IGNORE_SAFETY applies.  No distance from the bot is
-- needed.  The human-near suicide run is checked first and wins.  A charge
-- the human cancelled with a CAUTION ping does not restart on the same pill
-- until the bot has had some other goal.
M.HUMAN_SHOOTING_CHARGE_NOW   = true  -- keel false
-- A charge whose straight rush found no tile beside the pill (it fell back
-- to the careful way) does not restart from human shooting on that pill for
-- this many brain ticks (50 = 1 s), or until the bot has had some other
-- real goal.  Stops a drop-and-repick loop of "Charging pill #N".  In the
-- same window a still-running charge whose goal dropped and picked the
-- same pill again goes the careful way at once (attack.lua), not back into
-- the straight rush.
M.CHARGE_NOW_ABORT_WAIVE_TICKS = 500  -- keel 500 (moot; both charge-now starts off)

-- How far the seat a bot is escorting may drift from where the bot was last
-- sent before the escort re-aims.  A hint may name its own `distance`; this
-- is what one that does not gets.  Three squares keeps the pair together
-- without re-running the order every think as the escorted tank rolls.
--
-- NO `keel` ENTRY.  Scenario hints did not exist in the keel baseline, so
-- there is no pre-change value for a keel bot to reproduce: it is never
-- hinted and never reads this.
M.ORDER_HINT_ESCORT_TILES = 3

-- ══════════════════════════════════════════════════════════════════════════
-- PRESETS — named bundles of constant overrides, applied per bot
-- ══════════════════════════════════════════════════════════════════════════
-- A bot given the BRAIN_INIT_ARG token "preset=NAME" has every entry of
-- M.PRESETS[NAME] written into ITS OWN copy of this table before any other
-- module requires it (init.lua, right after `require("constants")`), so
-- module-level captures like squad.lua's BLITZ_MAX see the preset value.
-- Explicit "cfg=NAME=VALUE" tokens are applied AFTER the preset whatever
-- order they appear in, so a cfg= always wins.
--
-- The point is A/B play: two sides of the same game, same brain, same build,
-- one running today's constants and one running the older behaviour --
--   -bot-init "0-1=<brain>[preset=keel],2-3=<brain>[]"
-- (see tests/ab_bench.py).
--
-- ── RULE (2026-09-05) ─────────────────────────────────────────────────────
-- EVERY behaviour change from now on adds its PRE-CHANGE value to `keel`, in
-- the same commit that changes the constant, with a dated one-line comment.
-- That is the whole contract: `preset=keel` must always reproduce the KEEL
-- baseline (tag b29c6225 in winbolo2) behaviour, so a bench never has to
-- rebuild an old brain to have something to compare against. A change that
-- forgets its entry here silently makes the baseline drift, and every bench
-- result taken afterwards is measuring less than it says it is.
--
-- Only PLAIN VALUES belong here (numbers, booleans, strings): the override
-- refuses to write a table or a function, and refuses a value whose type does
-- not match the constant it replaces.
M.PRESETS = {
  keel = {
    -- 2026-12-07 (Andrew): no blocker pill in a blitz (BLITZ_BLOCKER_PILL
    -- comment).
    BLITZ_BLOCKER_PILL = false,
    -- 2026-12-08 (Andrew): offer the quick spot at once and keep it
    -- (BLITZ_SPOT_WAIT_FOR_SCAN / BLITZ_SPOT_SCAN_REPOSITION comments).
    BLITZ_SPOT_WAIT_FOR_SCAN = false,
    BLITZ_SPOT_SCAN_REPOSITION = false,
    -- 2026-12-08 (Andrew): fire from cover at every GO
    -- (BLITZ_COVER_ONLY_AT_STANDOFF comment).
    BLITZ_COVER_ONLY_AT_STANDOFF = false,
    -- 2026-12-08 (Andrew): blocker square picked as before, bbk cleared
    -- at GO (BLITZ_BLOCKER_SPOT_NO_MOVE comment).
    BLITZ_BLOCKER_SPOT_NO_MOVE = false,
    -- 2026-12-08: parked only when seen stopped
    -- (BLITZ_BLOCKER_READY_UNSEEN_CMDR comment).
    BLITZ_BLOCKER_READY_UNSEEN_CMDR = false,
    -- 2026-12-08: _in_use blockers only (BLITZ_BLOCKER_QUICK_REPAIR comment).
    BLITZ_BLOCKER_QUICK_REPAIR = false,
    -- 2026-12-08: the float walk (QUICK_REPAIR_OWN_SHELL_EXACT comment).
    QUICK_REPAIR_OWN_SHELL_EXACT = false,
    -- 2026-12-08: the cached terrain factor (PILL_DANGER_LIVE_TERRAIN comment).
    PILL_DANGER_LIVE_TERRAIN = false,
    -- 2026-12-08: the charge shot test (CHARGE_SHOT_PILL_STOP comment).
    CHARGE_SHOT_PILL_STOP = false,
    -- 2026-12-08: arrival at the centre (QUICK_REPAIR_LIVE_ENTRY comment).
    QUICK_REPAIR_LIVE_ENTRY = false,
    -- 2026-12-08: the entry tick (QUICK_REPAIR_SHELL_TILE_EXIT comment).
    QUICK_REPAIR_SHELL_TILE_EXIT = false,
    -- 2026-12-09: the old take_cover bids (TAKE_COVER_NEED_SAFER_PICK comment).
    TAKE_COVER_NEED_SAFER_PICK = false,
    -- 2026-12-09: the whole travel at 0.6 (TAKE_COVER_PATH_DANGER_W comment).
    TAKE_COVER_PATH_DANGER = false,
    -- 2026-12-09: the old ranking (TAKE_COVER_OUT_OF_RANGE comment).
    TAKE_COVER_OUT_OF_RANGE = false,
    -- 2026-12-10: no lethal path test (TAKE_COVER_LETHAL_PATH comment).
    TAKE_COVER_LETHAL_PATH = false,
    -- 2026-12-10: the pretend haul floor at any margin
    -- (TAKE_COVER_PRETEND_HAUL_MARGIN comment).
    TAKE_COVER_PRETEND_HAUL_MARGIN = false,
    -- 2026-12-11: an ally shell can read as an enemy tank hit
    -- (DEFEND_ALARM_ALLY_SHELL_EXEMPT comment).
    DEFEND_ALARM_ALLY_SHELL_EXEMPT = false,
    -- 2026-12-11: the wsim verdict does not price a capture
    -- (CAPTURE_FREE_PILL_WSIM comment).
    CAPTURE_FREE_PILL_WSIM = false,
    -- 2026-12-08 (Andrew): Manhattan repair-dead distance
    -- (REPAIR_DEAD_COST_EUCLID comment).
    REPAIR_DEAD_COST_EUCLID = false,
    -- 2026-12-08 (Andrew): the lgm_imminent hold and no pill penalty on
    -- wait_for_lgm (WAIT_LGM_NO_IMMINENT_HOLD comment).
    WAIT_LGM_NO_IMMINENT_HOLD = false,
    WAIT_LGM_DANGER_PENALTY = false,
    WAIT_LGM_WSIM_KILL_REJECT = false,
    -- 2026-12-08 (Andrew): re-pick at any distance
    -- (HUMAN_DECOY_REPICK_SELF_GATE comment).
    HUMAN_DECOY_REPICK_SELF_GATE = false,
    -- 2026-12-08 (Andrew): blitz with any spot
    -- (BLITZ_REJECT_NO_SAFE_SPOT comment).
    BLITZ_REJECT_NO_SAFE_SPOT = false,
    -- 2026-12-08 (Andrew): no spot re-check, soldiers blitz from any spot
    -- (BLITZ_SPOT_RECHECK, BLITZ_SOLDIER_SPOT_SAFETY comments).
    BLITZ_SPOT_RECHECK = false,
    BLITZ_SOLDIER_SPOT_SAFETY = false,
    BLITZ_STANDOFF_SAFETY_LOS = false,
    BLITZ_UNSAFE_PENALTY = false,
    -- 2026-12-08: blitz standoffs stay 2 tiles apart, as before the 1.5
    -- change (SQUAD_BLITZ_CLASH_TILES comment).
    SQUAD_BLITZ_CLASH_TILES = 2,
    -- 2026-12-08 (Andrew): the pill drop planned at every ring point
    -- (PT2_STANDOFF_FIRST_BLOCKER comment).
    PT2_STANDOFF_FIRST_BLOCKER = false,
    -- 2026-12-08 (Andrew): the commander keeps its solo plan when a
    -- soldier joins (BLITZ_COMMANDER_JOIN_BLOCKER comment).
    BLITZ_COMMANDER_JOIN_BLOCKER = false,
    -- 2026-12-08 (Andrew): the ring radius before the tank's angle
    -- (PT2_TIE_TANK_ANGLE comment).
    PT2_TIE_TANK_ANGLE = false,
    -- 2026-12-08 (Andrew): a committed soldier stays in its solo build
    -- substate (BLITZ_SOLDIER_SKIP_SOLO_BUILD comment).
    BLITZ_SOLDIER_SKIP_SOLO_BUILD = false,
    -- 2026-12-08 (Andrew): an ally's /info extra evicts its handshake keys,
    -- as before (INFO_EXTRA_KEEP_HANDSHAKE comment).
    INFO_EXTRA_KEEP_HANDSHAKE = false,
    -- 2026-12-08: a soldier stays committed after bcc, as before
    -- (BLITZ_CANCEL_CLEARS_ACCEPT comment).
    BLITZ_CANCEL_CLEARS_ACCEPT = false,
    -- 2026-12-07: no forward bias on farm rows and the slow-terrain road
    -- (BUILDER_FORWARD_BIAS comment).
    BUILDER_FORWARD_BIAS = false,
    -- 2026-12-05: forest shot fires straight ahead with no first-hit test,
    -- as before (FOREST_SHOT_FIRST_HIT comment).
    FOREST_SHOT_FIRST_HIT = false,
    -- 2026-11-06: Lua collection after the think, in free time (GC_MODE
    -- comment); "auto" = the stock collector inside the think, as before.
    GC_MODE = "auto",
    -- 2026-10-10: man-only aim handicap (the Tutorial's Station 7 bot);
    -- 0 / 100 aim straight at the man as before.
    LGM_MISS_WU = 0, LGM_HIT_PCT = 100,
    -- 2026-11-04: not-low refuel markup; 1.0 is no markup.
    REFUEL_NOT_LOW_MULT = 1.0,
    -- 2026-10-01: flat capture_base cost for game modes; 0 is no such term.
    CAPTURE_BASE_EXTRA_COST = 0,
    -- 2026-10-01: a base this many tiles away skips that cost; 0 is no waiver.
    CAPTURE_BASE_EXTRA_FREE_DIST = 0,
    -- 2026-10-01: wall pass for a walled-in pill; off is the old scan.
    ATTACK_PILL_WALL_FALLBACK = false,
    -- 2026-09-24: live game rules. The bot rescales its physics constants
    -- from info.rules and its own modifiers (a no-op under classic rules).
    -- KEEL reads the classic numbers whatever the scenario sets.
    LIVE_PHYSICS                  = false,
    -- 2026-09-30: live-physics follow-ups (faster turn raises the cornering
    -- cap, enemy speed takes our speed modifier, turn scaling per terrain).
    STEER_TURN_SPEEDUP            = false,
    STEER_TERRAIN_TURN            = false,
    ENEMY_SPEED_OWN_MODS          = false,
    -- 2026-09-30: the man's walk, the world-sim build dwell, shell life and
    -- the pill range in world units follow the live rules.
    LIVE_PHYSICS_LGM_WALK         = false,
    LIVE_PHYSICS_WSIM_BUILD       = false,
    LIVE_PHYSICS_SHELL_LIFE       = false,
    LIVE_PHYSICS_PILL_RANGE_WU    = false,
    -- 2026-11-25: the builder blast start value was 0, the half-square
    -- circle of 128 (the engine's classic shape before 2.2.2).
    LGM_BLAST_SHAPE               = 0,
    -- 2026-10-01: attack_tank aim/fire knobs for Joust. All default off; KEEL
    -- pinned at the same old values.
    COMBAT_CLIFF_AIM_KEEP         = false,
    TANK_COMBAT_TURN_FIRST_BRADS  = 0,
    LEAD_CAP_USE_MEASURED         = false,
    TANK_COMBAT_FIRE_MAX_FLIGHT   = false,
    TANK_COMBAT_AIM_GATE_BRADS    = 3,
    WALL_SHOOT_LIFE_MAX           = 0,
    BOAT_SHELL_DODGE              = false,
    BOAT_SHELL_DODGE_GAP          = 192,
    BOAT_SHELL_DODGE_DEFER        = 0,
    BOAT_SHELL_DODGE_CHANCE       = 1.0,
    EDGE_COST_REFRESH_THINKS      = 0,
    -- 2026-09-08: while on capture_pill the bot now sweeps the target tile for
    -- an enemy builder rebuilding the corpse -- the kill_lgm aim solution takes
    -- the TURN keys whenever it points within CAPTURE_LGM_HUNT_TOL_BRADS of
    -- where navigation wanted to go (throttle stays navigation's, always), and
    -- the gunsight driver runs so the existing opportunistic LGM shot can
    -- actually open.  KEEL drives straight past a repairing man: it never turns
    -- for him and never moves the crosshair under capture_pill, so the shot
    -- gate (impact point within 64 wu of the lead point) essentially never
    -- opened and the pill came back to life under the bot's nose.
    -- This one flag restores all of that; the five knobs below are unread while
    -- it is false and are pinned here only so a later tweak to one of their
    -- DEFAULTS cannot leak into the baseline.
    CAPTURE_LGM_HUNT              = false,
    CAPTURE_LGM_HUNT_CIRCLE       = false,  -- box (Chebyshev); moot, feature keel-off
    CAPTURE_LGM_HUNT_SIGHT_ON_PILL = false, -- no sight-over-pill; moot, feature keel-off
    CAPTURE_LGM_HUNT_RADIUS       = 2,
    CAPTURE_LGM_HUNT_TOL_BRADS    = 26,
    CAPTURE_LGM_HUNT_TOL_NEAR_BRADS = 45,
    CAPTURE_LGM_HUNT_NEAR_TILES   = 4,
    CAPTURE_LGM_HUNT_ARMOUR_TRIGGER = true,
    CAPTURE_LGM_HUNT_ARMOUR_TICKS = 100,
    CAPTURE_LGM_HUNT_RADIUS_CAP_BY_DIST = true,  -- 2026-09-08: pinned (feature is keel-off)
    CAPTURE_LGM_HUNT_SWEEP_FOCUS_RADIUS = 2.5,  -- moot, feature keel-off
    CAPTURE_LGM_HUNT_SWEEP_NUDGE_BRADS = 0,     -- no heading nudge (no-op value)
    --   2026-09-13: the LGM-kill package (hard only).  KEEL: master off, so
    --   none of the values below it is read; they are pinned to the old play
    --   anyway.
    LGM_KILL_IMPROVED             = false,      -- master OFF: the whole 2026-09-13 LGM-kill package is out
    LGM_KILL_FIRE_WU              = 64,         -- the old shared ½-tile LGM-kill fire check (engine kills at 128)
    CAPTURE_LGM_HUNT_FIRE_WU      = 64,         -- capture fire check = the shared ½-tile check (no wider shot)
    CAPTURE_LGM_HUNT_TRACK_TILES  = 7,          -- the old 7-tile reach (shape is restored by the master being off)
    CAPTURE_LGM_HUNT_PICK_NEAREST_PILL = false, -- old pick: smallest distance from the shell ray
    CAPTURE_SIGHT_HOLD_MIN_STEPS  = 2,          -- hold the range key from 2 units out (today's behaviour)
    LGM_KILL_AIM_WU               = 64,         -- moot: no aim refinement with the master off
    LGM_KILL_AIM_TILES            = 5,          -- moot: no aim refinement with the master off
    LGM_KILL_AIM_THROTTLE         = false,      -- refinement never touches the throttle
    LGM_ENGINE_KILL_WU            = 128,        -- engine fact (lgm.c MAP_SQUARE_MIDDLE), overlay only
    BLAST_DEAD_PILL_OPEN          = false,      -- 2026-11-06: a dead pill's square is solid for the builder blast, as the old engine had it
    SHELL_STOPS_ON_FOREST_BOAT    = false,      -- 2026-11-07: the brain's shells fly on over a forest or a boat, as the old brain had it
    CAPTURE_LGM_HUNT_REFIRE_MAX_MISSES = 0,     -- no capture-target refire (off)
    -- 2026-09-08: a hostile LGM within CAPTURE_LGM_PRIORITY_RADIUS tiles
    -- (Chebyshev) of the pill the capture flow is driving at now gets his
    -- kill_lgm pool row capped at CAPTURE_LGM_PRIORITY_MAX_COST, so kill_lgm
    -- outbids capture_pill, the builder is shot, and the pool then runs
    -- normally.  KEEL prices every kill_lgm row the same wherever the man is
    -- standing, so the builder rebuilt the corpse out from under the bot and
    -- the free pill became a live enemy pillbox.  This is the ALTERNATIVE to
    -- CAPTURE_LGM_HUNT above (steering blend, goal never changes) and the two
    -- knobs are independent so they can be benched against each other.
    -- The three knobs below are unread while the master is false and are
    -- pinned only so a later tweak to one of their DEFAULTS cannot leak into
    -- the baseline.
    CAPTURE_LGM_PRIORITY          = false,
    CAPTURE_LGM_PRIORITY_RADIUS   = 8,
    CAPTURE_LGM_PRIORITY_MAX_COST = 4,      -- 2026-09-08: cap replaced the 0.333 multiplier
    CAPTURE_LGM_PRIORITY_LOG_TICKS = 50,
    -- 2026-09-06: while on attack_tank, the bot now interrupts the fight to
    -- put the exact number of shells needed into a FRIENDLY pill that sits
    -- closer to the enemy tank than we do (in gun range, clear LOS, >= 5 HP,
    -- under 75% anger), maxing its heat so it reloads at PILLBOX_MAX_FIRERATE
    -- and fights the tank alongside us. KEEL never shoots its own pills, so
    -- attack_tank goes straight from the disengage checks to close/engage.
    ATTACK_TANK_HEAT_PILL         = false,
    -- 2026-09-29: heat-only attack_tank (no tank fighting of its own). KEEL
    -- fights every tank it picks.
    ATTACK_TANK_PILL_HEAT_ONLY    = false,
    -- 2026-10-01: peace list. KEEL ignores the "peace=" token and fights
    -- every enemy it picks.
    PEACE_ENABLED                 = false,
    -- 2026-09-29: defensive turtle placement (one pill cluster at home).
    -- KEEL spreads its pills by the normal placement scan.
    PILL_PLACE_TURTLE             = false,
    -- 2026-11-01: focused spike placement (enemy-base tiles, ebase/depth terms,
    -- long builder send). KEEL scores aggro tiles like any other tile.
    FOCUS_SPIKE_ENABLED         = false,
    -- 2026-11-06: spike plan on the first tick the plan code runs (no slot phase).
    FOCUS_PLAN_OFFSET_MODE      = "first",
    -- 2026-11-01: spike defend discount off (defend_pill costs as before).
    FOCUS_SPIKE_DEFEND_DISCOUNT = 0,
    -- 2026-11-01: neutral pills are not counted in the spike cluster plan.
    FOCUS_SPIKE_NEUTRAL_PILL_COVER = false,
    -- 2026-11-01: fixed spike spots from the vote (no adaptive spot).
    FOCUS_SPIKE_ADAPTIVE_SPOT      = false,
    -- 2026-11-01: no pill reservation and no levelling (no adaptive spot).
    FOCUS_SPIKE_ALL_AGGRO          = false,
    -- 2026-11-01: stand place next to the spot (no wide stand search), flat
    -- payoff per base, no multi-base boost.
    FOCUS_SPIKE_STAND_RADIUS       = 1,
    FOCUS_SPIKE_CLOSE_PAYOFF       = false,
    FOCUS_SPIKE_MULTI_RADIUS       = 5,
    FOCUS_SPIKE_MULTI_BOOST        = 1.0,
    FOCUS_SPIKE_RESCORE_TICKS      = 50,
    FOCUS_SPIKE_RESCORE_SLICES     = 1,
    FOCUS_SPIKE_PLAN_FLAT          = false,
    FOCUS_SPIKE_HOME_ABORT_NEAR    = 0,
    FOCUS_SPIKE_SOLO_CARRIER       = false,
    -- 2026-11-02: no rch term in the placement scan (enemy reach weight).
    PLACE_ENEMY_REACH              = 0,
    -- 2026-11-04: every front placement spot keeps front credit, with or
    -- without an enemy base, enemy pill or neutral pill in range.
    PLACE_FRONT_NEED_TARGET        = false,
    -- 2026-11-03: every non-spiking pill pays the spike cross-penalty,
    -- however few shots it needs.
    SPIKE_PEN_SKIP_MAX_SHOTS       = 0,
    BUILDER_LEASH_EUCLID           = true,
    -- 2026-11-01: spike care needs the aggro class (no care by range).
    FOCUS_SPIKE_CARE_BY_RANGE      = false,
    -- 2026-11-01: utility to aggro while the focused spike rules pass. KEEL
    -- keeps its utility share.
    FOCUS_SPIKE_UTIL_TO_AGGRO      = false,
    -- 2026-11-01: neutral and unknown bases count as theirs in the deep
    -- spike base lead rule. KEEL has no focused spike.
    FOCUS_SPIKE_NEUTRAL_AS_ENEMY   = false,
    -- 2026-11-01: spike care (builder pool bonus, wider repair reach, tank
    -- repair discount, spkd advert). KEEL repairs spike pills like any pill.
    SPIKE_REPAIR_PRIORITY         = false,
    -- 2026-10-02: turtle bases. KEEL keeps the normal opening test and
    -- prices every base the same however far it is from its own ground
    -- (only read in Turtle2 mode, mode=turtle2).
    TURTLE_BASE_RUN_END_FRAC      = 0,
    TURTLE_BASE_DOUBLE_TILES      = 0,
    TURTLE_BASE_MULT_CAP          = 1,
    -- KEEL keeps the influence tail for turtle bots too.
    TURTLE_NO_INFLUENCE_TAIL      = false,
    -- 2026-09-06: the MAIN defend_pill evaluator is now ALARM MODE (see the
    -- DEFEND_ALARM_* block above): defend_pill is REJECTED unless a hostile
    -- tank is visible within 11 tiles of the pill RIGHT NOW, something enemy
    -- hit it or built beside it in the last 5 s, and we are more than 9 tiles
    -- away; the cost is a flat 100 - 10/hit (floor 50) plus the Dijkstra path
    -- stopped 9 tiles out.  KEEL is the whole old urgency ladder --
    -- siege/setup/sight/quiet tiers, coverage, lateness, readiness, the
    -- well-defended clamp, the two-tier floor, the tiebreaker AND the ARRIVED
    -- heat / watch / repair rungs.  This one flag restores all of it; every
    -- other DEFEND_ALARM_* knob is unread while it is false.
    DEFEND_ALARM_MODE             = false,
    --   2026-11-18: too_close waived while a set-up take / reposition is the
    --   goal (close interrupt), total x0.5. KEEL: too_close always rejects.
    DEFEND_ALARM_CLOSE_INTERRUPT  = false,
    DEFEND_ALARM_CLOSE_TOTAL_MULT = 1.0,
    --   2026-12-07: inside MIN_DIST the alarm is off only while the current
    --   goal defends the pill; arrive hold 1 s. KEEL: too_close always rejects.
    DEFEND_ALARM_CLOSE_BY_STATE    = false,
    DEFEND_ALARM_ARRIVE_HOLD_TICKS = 0,
    --   2026-12-09: alarm stays on 5 s once on. KEEL: no hold.
    DEFEND_ALARM_MIN_HOLD          = 0,
    --   2026-12-10: a threat near the pill keeps an arrived alarm on. KEEL: off.
    DEFEND_ALARM_THREAT_TILES      = 0,
    --   2026-12-10: defend_pill stays out of enemy pill fire. KEEL: off.
    DEFEND_STAY_SPOT               = false,
    --   2026-11-18: alarm defend heats D or a neighbour pill. KEEL: no heat.
    --   (DEFEND_HEAT_NEAR_ENEMY_* need no entry: unread with this off.)
    DEFEND_ALARM_HEAT             = false,
    --   2026-12-04: a hostile LGM near the pill raises the alarm. KEEL: tank only.
    DEFEND_ALARM_LGM              = false,
    --   2026-12-04: experiment, fetch own pills as take blockers. KEEL: none.
    GET_PILL_BLOCKERS             = false,
    --   2026-12-05: GPB range union, solo blitz, team cap. KEEL: none.
    GPB_RANGE_TANK_OR_TARGET      = false,
    GPB_SOLO_BLITZ                = false,
    GPB_TEAM_CAP                  = false,
    --   2026-12-05: GPB refuel first, two blockers with a refuel, no
    --   reposition over a low-shell refuel. KEEL: none.
    GPB_REFUEL_FIRST              = false,
    GPB_TWO_WITH_REFUEL           = false,
    REPOS_NO_INTERRUPT_REFUEL     = false,
    DEFEND_STAY_ROAM_RADIUS        = 12,     -- unused: DEFEND_STAY_SPOT off
    --   2026-12-05: 0 shells dropped a reposition with the kill shell in flight.
    REPOS_DEAD_PILL_PICKUP        = false,
    --   2026-12-06: an approved reposition beat a defend alarm; lock had no travel.
    REPOSITION_HANDOFF_ON_DEFEND  = false,
    --   2026-12-05: a neutral pill makes a pill war only when seen shot.
    PILL_WAR_REAL                 = false,
    --   2026-12-06: the war zone took the first pill pair, not the neediest.
    PILL_WAR_BY_NEED              = false,
    --   2026-12-06: sc2 base defense need counted friendly pills within 8, not 4.
    PLACE_DEFENSE_NEED_RADIUS     = 8,
    --   2026-12-06: the war zone pick ignored the distance to our tank.
    PILL_WAR_NEAR_TANK            = false,
    --   2026-12-06: war zone support counted friendly pills within 8.
    PILL_WAR_SUPPORT_RADIUS       = 8,
    --   2026-12-05: a won reposition bid replaces a held approval.
    REPO_APPROVAL_SWITCH          = false,
    --   2026-12-05: one vote moves two close back pills. KEEL: none.
    REPOSITION_DOUBLE             = false,
    --   2026-12-04: long regular builds score enm/fcov/sea. KEEL: no such terms.
    LONG_BUILD_TERMS              = false,
    --   2026-12-05: placement dead-cover / forest-pocket terms. KEEL: none.
    PLACE_SUPPORT_TERMS           = false,
    --   2026-12-06: placement deep-sea proximity term. KEEL: none.
    PLACE_DEEP_SEA_PENALTY        = false,
    --   2026-12-06: reject squares the deep-sea term would penalise. KEEL: none.
    PLACE_DEEP_SEA_REJECT         = false,
    --   2026-12-05: alarmed pill pulls placement to within 6 of it. KEEL: none.
    PLACE_ALARM_SUPPORT           = false,
    --   2026-12-05: well-defended counts defend/repair claims by target. KEEL: mx/my only.
    DEFEND_WD_COUNT_BY_TARGET     = false,
    --   2026-12-06: uncovered defend alarm pays no switch/commitment. KEEL: none.
    DEFEND_ALARM_UNCOVERED_NO_HYST = false,
    --   2026-12-06: defend alarm aim test + LOW level. KEEL: none.
    DEFEND_ALARM_V2               = false,
    --   2026-12-06: placement focus list (weak pills first). KEEL: none.
    PLACE_STRATEGIC_V2            = false,
    --   2026-12-06: capture_base bonus only after our own shot. KEEL: whole drive.
    CAPTURE_BASE_COMMIT_AFTER_SHOT = false,
    --   2026-12-06: a moved kill_me_wait tile is the same goal. KEEL: a new target.
    KILL_ME_WAIT_STICKY           = false,
    --   2026-12-07: refuel cost floor 11 once armour is not low. KEEL: none.
    REFUEL_RECHARGED_FLOOR        = false,
    --   2026-12-07: live pills block the setup-to-standoff drive line. KEEL: none.
    STANDOFF_DRIVE_PILLS          = false,
    --   2026-12-07: a charge stuck on a blocked drive line re-picks its spot. KEEL: none.
    CHARGE_BLOCKED_REPLAN         = false,
    --   2026-12-07: covered placement spot: drive closer before the send. KEEL: none.
    PLACE_COVERAGE_DRIVE_CLOSER   = false,
    --   2026-12-10: place row wsim ends at the builder send point. KEEL: drove onto the spot.
    WSIM_PLACE_SEND_POINT         = false,
    --   2026-12-10: alarm support placement (bonus, no hysteresis, background). KEEL: none.
    ALARM_SUPPORT_PLACE           = false,
    --   2026-12-13 (Andrew): place options checked as if the builder were in the tank. KEEL: none.
    PLACE_EVAL_AS_IF_BUILDER      = false,
    --   2026-12-13 (Andrew): alarm support tiles skip the pill-type gates. KEEL: none.
    ALARM_SUPPORT_ANY_TYPE        = false,
    --   2026-12-07: close enemy tank, no low-shells reject. KEEL: none.
    ATTACK_TANK_CLOSE_ANY_SHELLS  = false,
    --   2026-12-14 (Andrew): alarm trigger enemy, no shell-count reject. KEEL: none.
    ATTACK_TANK_ALARM_ANY_SHELLS  = false,
    --   2026-12-05: refuel commitment released when not low. KEEL: none.
    COMMIT_RELEASE_ON_DONE        = false,
    -- 2026-09-05: raised to 3, i.e. the default blitz party went 2..2 -> 2..4.
    SQUAD_MAX_SIZE                = 1,
    -- 2026-09-10: undamaged committed blitzers hold proactive swerves once 3+
    -- are on one pill.  KEEL keeps the boolean off (bit-for-bit); the MIN is
    -- pinned at its default so it's neutral even if the boolean were flipped on.
    BLITZ_SWERVE_ONLY_WHEN_HIT    = false,
    BLITZ_ONLY_WHEN_HIT_MIN       = 3,
    -- 2026-09-24: blitz-only pill attacks (no solo takes). Default is already
    -- off; pinned so a later default flip cannot leak into the baseline.
    BLITZ_ONLY_PILL_ATTACKS       = false,
    -- 2026-09-24: a budget-killed squad.update no longer leaves squad_cmdr /
    -- squad_blitz_target nil for the next tick's goal logic. KEEL had no
    -- snapshot or restore.
    SQUAD_KILL_RECOVER            = false,
    -- 2026-09-24: blitz spots (soldier pick + replan, commander arbiter, GO
    -- gate) must keep a tapering distance (0.5 * d / L) from walls, pills and
    -- bases on the shot line. KEEL had no margin: shell test only.
    BLITZ_SPOT_LOS_MARGIN         = 0,
    -- 2026-09-24: the soldier keeps the scan's float spot point + angle (bes,
    -- standoff, _chosen_deg) and re-broadcasts after a replan. KEEL used the
    -- tile centre and set no angle.
    BLITZ_SPOT_EXACT_ORIGIN       = false,
    -- 2026-09-24: the blitz soldier's GO gate tests from its standoff. KEEL
    -- tested from the live tank at its SETUP point.
    BLITZ_GO_GATE_FROM_STANDOFF   = false,
    -- 2026-09-25: a 3+ blitz kill keeps TWO capture_pill claimers (rank 1 and
    -- 2), and our own cost is rounded like kc before the handoff compare. KEEL
    -- kept one grabber and compared the unrounded cost. 0 = off.
    KILL_PICKUP_PAIR_MIN_SQUAD    = 0,
    -- 2026-11-03: the fresh-kill claim ends when capture_pill's direct-route
    -- probe says the grab is LETHAL. KEEL kept the claim through it.
    KILL_PICKUP_LETHAL_EXIT       = false,
    --   2026-12-10: the capture route probe prices long routes. KEEL: not probed.
    CAPTURE_ROUTE_LONG_PRICE      = false,
    -- 2026-11-03: a LETHAL verdict on the claimed body forces a replan at
    -- once. KEEL waited for the next replan.
    KILL_PICKUP_LETHAL_REPLAN     = false,
    -- 2026-11-03: the turn cap also applies when the next route square is
    -- inside the turning circle. KEEL capped only within 4 tiles of the goal.
    STEER_TURN_CAP_NEXT_SQUARE    = false,
    -- 2026-11-14: on capture_pill's last step the speed is also capped so
    -- the turning circle still reaches the square. KEEL kept plow speed and
    -- could drive circles round a dead pill one square away.
    STEER_CAPTURE_TURN_CIRCLE_CAP = false,
    -- 2026-11-03: a finetune turn-in tick that brings the gun closer to the
    -- clear lane does not count against CLEAR_TURN_IN_TAPS (hard cap 2x), and
    -- steering turns toward the lane. KEEL counted every tick and turned
    -- toward the pill centre.
    CLEAR_TURN_TAP_PROGRESS       = false,
    -- 2026-11-03: the planner asks for a clear lane of +/-0.5 brad around the
    -- aim of a firing spot. KEEL took any aim whose own line was clear.
    BLOCKER_MIN_LANE_BRAD         = 0,
    -- 2026-11-03: the shield planner weights a friendly pill by
    -- floor(health / 5) walls. KEEL counted every friendly pill as
    -- PPT_PILL_WALL_EQUIV walls.
    PILL_COVER_BY_HEALTH          = false,
    -- 2026-11-03: a repair_pill tank drives to a standoff square out of
    -- hostile and neutral pill range (or behind a wall) and sends the builder
    -- from there. KEEL drove to the pill square.
    REPAIR_STANDOFF_ENABLED       = false,
    -- 2026-11-03: the blitz soldier's setup point sits on the 16-direction
    -- travel line that ends on its charge spot. KEEL used the radial point.
    BLITZ_SETUP_16DIR             = false,
    BLITZ_SETUP_16DIR_EDGE_BRAD   = 0.5,
    -- 2026-11-03: the charge tests its aims from its stop point and keeps
    -- going when one is clear. KEEL tested from the live tank and replanned.
    CHARGE_LEEWAY                 = false,
    -- 2026-09-25: under blitz-only, the commander goes GO only with
    -- blitz_min tanks PARKED; at timeout it extends the wait. KEEL went GO at
    -- READY_TIMEOUT with whoever was committed (or abandoned if short).
    BLITZ_ONLY_EXTEND_WAIT        = false,
    -- 2026-09-26: cap on those extensions. KEEL never extended, so the cap
    -- is never read there; same value as the default.
    BLITZ_ONLY_EXTEND_MAX         = 3,
    -- 2026-09-25: under blitz-only, a new commander take needs itself + free
    -- allies >= blitz_min, and a soldier answers the call on its goal pill.
    -- KEEL opened a take with nobody free to join it and answered the
    -- nearest call only.
    BLITZ_ONLY_CMDR_NEEDS_FREE    = false,
    -- 2026-09-25 (evening): under blitz-only a blitz_wait soldier restarts its
    -- wait backstop while the commander keeps the call open and names it in
    -- bac. KEEL timed out 1500 ticks after entering blitz_wait.
    BLITZ_SOLDIER_WAIT_FOLLOW_CMDR = false,
    -- 2026-09-25 (evening): a cleared goal / NO-SPOT commit drops the blitz
    -- accept and renegotiates; a soldier's own spot pick keeps the clash
    -- distance from the commander's and squadmates' bes; a soldier with only
    -- a goal standoff broadcasts it as bes. KEEL kept the stale accept,
    -- self-scanned unchecked and sent no bes.
    BLITZ_NOSPOT_RENEGOTIATE      = false,
    -- 2026-09-25 (evening): GO parked/ready counts and the suicider pick take
    -- only soldiers in the commander's accept list. KEEL counted any soldier
    -- naming it as cmdr.
    BLITZ_GO_ACCEPTED_ONLY        = false,
    -- 2026-09-25 (evening): blitz shot lines stay live after we leave a blitz
    -- until it ends. KEEL dropped them with the goal.
    BLITZ_LINES_AFTER_LEAVE       = false,
    -- 2026-09-25 (evening): no new pill build in a live blitz or its window.
    -- KEEL built whenever the goal allowed it.
    BLITZ_NO_BUILD_ACTIVE         = false,
    -- 2026-09-25 (evening): refuse a new pill tile whose man path crosses
    -- pill fire or a blitz line. Default false = KEEL; listed so an A/B
    -- that turns it on has one place to look.
    PLACE_PILL_MAN_PATH_SAFE      = false,
    -- 2026-09-25 (evening): in a blitz window, new pill tiles only behind
    -- the tank. Default false = KEEL; listed for the same reason.
    PLACE_PILL_BEHIND_ONLY        = false,
    -- 2026-09-25: a pill our man or an ally's man is walking to build blocks a
    -- blitz spot's shot line like a live pill. KEEL: only live pills block.
    BLITZ_SPOT_PENDING_PILLS      = false,
    -- 2026-09-25: new pill placements refuse a tile on a live blitz shot line.
    -- KEEL placed anywhere.
    PILL_PLACE_AVOID_BLITZ_LINE   = false,
    -- 2026-09-25: the Dijkstra next-step fallbacks follow the traced chain
    -- toward the destination. KEEL took the lowest g (toward the slate root).
    PF_NEXTSTEP_CHAIN_VEER        = false,
    -- 2026-09-25: an A->B->A next step forces a fresh A*. KEEL kept the step.
    PF_FLIP_FRESH_ASTAR           = false,
    -- 2026-09-26: cap on that hold. Unused with the guard off; same value as
    -- the default.
    PF_FLIP_FRESH_ASTAR_TICKS     = 60,
    -- 2026-11-03: the Dijkstra slate root pays the turn cost from the tank
    -- heading. KEEL gave the root's first steps no turn cost.
    PF_START_HEADING              = false,
    -- 2026-11-03: the route keep is off. KEEL took every new first step.
    PF_REROUTE_KEEP_MARGIN        = 0,
    PF_REROUTE_KEEP_FRAC          = 0,
    -- 2026-09-05 (evening): BLITZ_CONTESTED_ALL_SUICIDERS had an entry here and
    -- no longer needs one -- the bench sent it back and its DEFAULT is now
    -- false, which is already the KEEL value. A knob whose default equals its
    -- keel value is not a change any more.
    -- 2026-09-05: the builder pool and the tank's repair filter now refuse to
    -- rebuild a dead pill an ALLY has advertised as its capture_pill /
    -- pill_place target. KEEL rebuilt it and made the ally's scoop impossible.
    BUILDER_POOL_ALLY_CAPTURE_GUARD = false,
    -- 2026-09-05: repair rows (rebuild/topup) are now priced
    -- HP_W(30) x missing - TRIP_W(0.25) x round_trip and nothing else -- no
    -- front clock, no threat term, no path-safety gate -- and reach 11 tiles
    -- instead of 8. KEEL is the old VALUE_REBUILD/TOPUP + front clock -
    -- 0.5 x trip - 1.5 x threat formula at the 8-tile leash, with
    -- lgm_path_safe_enhanced still able to refuse the trip. This one flag
    -- restores all of it (the leash and the path gate are gated on it too).
    BUILDER_POOL_REPAIR_LINEAR = false,
    -- 2026-09-06: at the moment of dispatch the pool now flies every shell in
    -- the air forward 63 engine ticks, walks the man forward beside it, and
    -- refuses the tick outright if the engine's LGM kill rule would fire.
    -- KEEL sends the man regardless and finds out.
    BUILDER_POOL_SHELL_GATE = false,
    -- 2026-09-06: refuel is now a CANDIDATE anywhere below the full targets,
    -- priced by the existing top-off ramp (base x2.75 at 30/40 shells). KEEL
    -- only ever offered a refuel row when the tank was at/below ARMOUR_LOW or
    -- SHELLS_LOW, so a tank that left a base above both lines could not go
    -- back for a top-off until it had burned down to 20 shells.
    REFUEL_TOPOFF_CANDIDATE = false,
    -- 2026-09-07: harassers removed (HARASSER_FRAC 0.20 -> 0, FRAC_MAX 0.50 -> 0).
    HARASSER_FRAC = 0.20,
    HARASSER_FRAC_MAX = 0.50,
    -- 2026-09-07: rescue_lgm's fire suppression now reads danger.tank_fire_age
    -- (nothing has actually hit us or been inbound for
    -- BUILDER_POOL_UNDER_FIRE_TICKS) instead of perc.under_fire, the static
    -- danger field at our tile. KEEL is the static field, which ANY hostile or
    -- neutral pill in stamp range holds true forever -- calm or angry, firing or
    -- not -- and which therefore never lets a stranded man be fetched from
    -- inside that pill's disk.
    RESCUE_LGM_SUPPRESS_BY_FIRE_AGE = false,
    -- 2026-12-04: the stranded-builder rescue waited for no capture; 0 is off.
    RESCUE_WAIT_NEAR_CAPTURE_TILES = 0,
    -- 2026-09-07: attack_pill no longer holds in plan_position waiting for an
    -- LGM the brain has already flagged state.lgm_stranded. KEEL holds for
    -- him regardless, which is the other half of the Everard deadlock.
    ATTACK_PP_HOLD_SKIP_STRANDED = false,
    -- 2026-12-11: the plan_position hold brakes in place, even in pill fire.
    ATTACK_PP_HOLD_SAFE_SPOT = false,
    -- 2026-09-06: SHELLS_LOW 20 -> 19 (Andrew: "SHELLS_LOW=19 is really what I
    -- want"). KEEL treats exactly 20 shells as low; the new default does not.
    SHELLS_LOW = 20,
    -- 2026-09-06: farm discovery now splits the leash square into four
    -- 90-degree wedges (N/E/S/W) and offers the nearest forest in EACH as its
    -- own row, so a nearer forest the LGM cannot straight-line to loses to a
    -- clear one in another direction. KEEL offered exactly ONE farm row, the
    -- nearest forest anywhere in the square, take it or leave it.
    BUILDER_POOL_FARM_SECTORS = 1,
    -- 2026-09-06: the LGM's return leg is now walked to where the TANK is
    -- predicted to be after outbound + LGM_BUILD_TIME ticks, marched along its
    -- own committed route (state.pf.path_chain) at the engine's per-terrain
    -- speed caps, so trip = out + build + back. KEEL charged 2 x out: the walk
    -- home mirrored the walk out, as if the tank had stood still, which priced
    -- a forest ahead of a moving tank exactly like one behind it.
    BUILDER_POOL_RETURN_PREDICT = false,
    -- 2026-12-08 (Andrew): path_chain as it is, even an old A* trace
    -- (BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE comment).
    BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE = false,
    -- 2026-12-08 (Andrew): back = the walk to the tank's square at out +
    -- build (BUILDER_POOL_RETURN_PREDICT_CHASE comment).
    BUILDER_POOL_RETURN_PREDICT_CHASE = false,
    -- 2026-09-06: the global cliff brake's heading ray now also tests the two
    -- tiles a 64 wu sample hop cut across when it changed BOTH axes. KEEL only
    -- looked up the tile each sample landed in, so on the DH-Oil Rig staircase
    -- the ray stepped clean over the deep tile 3 wu in front of the tank
    -- (20260905_231835 bot3 t=71330) and no brake fired.
    CLIFF_RAY_CORNER_CHECK = false,
    -- 2026-09-06: a stopped or crawling tank can no longer accelerate into a
    -- deep-sea tile directly ahead (or diagonally corner-cut) whatever its
    -- goal -- M.steer clears KEY_FASTER and sets KEY_SLOWER. KEEL had that
    -- mask on attack_tank only (that one is unconditional and still runs), so
    -- every other goal's navigate branch could drive a braked tank in.
    CLIFF_STOP_MASK_ALL_GOALS = false,
    -- 2026-09-06: a cliff guard that names a deep-sea tile now latches "no
    -- forward throttle" for CLIFF_BRAKE_STICKY_TICKS brain ticks, applied at
    -- M.steer's single key exit point. KEEL re-decides the brake from scratch
    -- every tick off the heading ray, so on the ticks the ray's sub-tile
    -- jitter missed the sea tile navigate re-issued KEY_FASTER and the tank
    -- crept forward between brakes -- 20260906_184924_1_drown13 bot0 t=29523
    -- drowned at full armour with nobody near it after braking on 5 of its
    -- last 23 ticks.
    CLIFF_BRAKE_STICKY = false,
    -- 2026-09-06: the Dijkstra next-step fallbacks (and the traced-chain step)
    -- now refuse to hand a boatless tank a deep-sea tile, applying the same
    -- on-foot deep-sea / diagonal-corner rule the A* and the edge builder
    -- already use, and reading the LAND layer's g only. KEEL picks by
    -- min(g_land, g_boat) with no passability test at all, which is why
    -- `nav next=` named deep sea on 14 of the 28 recorded drownings.
    PF_NEXTSTEP_FOOT_SEA_RULE = false,
    -- 2026-09-06: the pool-1 mine-hoard staying-cost is now WAIVED while the
    -- tank is still below a target and the base under it still holds
    -- REFUEL_MIN_STOCK of that supply. KEEL charges it whenever the tank is
    -- parked on the base and carries more than REFUEL_MINE_FREE mines, so a
    -- 35-armour/20-shell tank with 23 mines priced its own base at 48 + 891.6
    -- and was driven off it before it had refuelled (20260905_231835 bot2
    -- t=67674).
    REFUEL_MINE_HOARD_NEEDS_SUPPLY = false,
    -- 2026-09-06: a SEEDED builder-pool row (the tank goal's own repair order)
    -- is now scored, bars-checked and ORDERED like every other row, and its
    -- feeder goal no longer makes the pool `mode_owned` -- nor charges them its
    -- own reserve_eta=0 -- for the rows it is competing against. KEEL sorts the
    -- seeded row first whatever it scores
    -- and closes the pool behind it -- which is how a 1-hp top-up worth -34
    -- kept a 5-hp repair worth ~87 off the man for good (20260905_231835 bot2
    -- t=67922).
    BUILDER_POOL_SEEDED_COMPETES = false,
    -- 2026-09-06: the row whose pill is the TANK goal's own target
    -- (defend_pill / repair_pill target_id) has its score multiplied by 1.2.
    -- KEEL has no such bonus -- under KEEL that pill was first by seeding
    -- instead, so 1.0 is the value that reproduces it.
    BUILDER_POOL_GOAL_PILL_BONUS = 1.0,
    -- 2026-09-24: a human's bot-command ping on one of our pills doubles that
    -- pill's builder-pool repair row for 10 s.  KEEL had no such bonus.
    BUILDER_POOL_PING_PILL_BONUS = 1.0,
    BUILDER_POOL_PING_PILL_TICKS = 500,
    -- 2026-09-26: a bot holding a human's ping defend order on a damaged pill
    -- of ours, with its tank within 10 tiles, forces the man to repair it
    -- (harvesting first with no wood).  KEEL had only the weight above.
    PING_DEFEND_REPAIR = false,
    PING_DEFEND_REPAIR_RANGE = 10,
    PING_DEFEND_REPAIR_BONUS = 1000,
    -- 2026-09-08: the "loaded, builder-less" state (>= 3 pills aboard and the
    -- man dead or more than 20 s of walking away).  Six knobs, one per thing
    -- that changes inside it; every one of these values is what the brain did
    -- before the state existed.
    --   attack rows (attack_tank / attack_pill / attack_base / defend_pill)
    --   were not multiplied at all --
    ATTACK_NO_BUILDER_MULT        = 1,
    --   flee_to_base and a triggered take_cover paid the ordinary switch +
    --   commitment penalty and the multiplicative stickiness bar --
    ESCAPE_NO_BUILDER_SKIP_HYST   = false,
    --   2026-11-18: a haul take_cover paid full hysteresis vs a set-up take.
    TAKE_COVER_HAUL_SETUP_NO_HYST = false,
    --   2026-12-05: the calm take_cover gate did not look at carry, builder
    --   or shells: far-ring enemies always at full weight, need 8.
    TAKE_COVER_CALM_LEVELS        = false,
    --   capture_pill's danger term carried the cautious-mode x5 (the state
    --   implies a carried pill, so cautious_mode was always on inside it),
    --   the free-pill bonus ran its full ramp, the cluster discount applied
    --   and capture_route_probe only refused a route the wsim said was
    --   LETHAL, on the danger-free direct A* --
    CAPTURE_NO_LGM_DANGER_MULT      = 5,
    CAPTURE_NO_LGM_FREE_BONUS_MULT  = 1,
    CAPTURE_NO_LGM_CLUSTER_DISCOUNT = true,
    CAPTURE_NO_LGM_ROUTE_STRICT     = false,
    --   and capture_base had no danger term at all --
    CAPTURE_BASE_NO_LGM_DANGER_MULT = 0,
    --   and there was no "kill me" tactic: no kill_me_wait row, no token on
    --   the slate, no ally-targeted pool-9 row, no target override in the
    --   fight loop.  This one flag turns the whole feature off; every other
    --   KILL_ME_* knob is unread while it is false.
    KILL_ME_ENABLED               = false,
    --   and there were no chat orders at all: no line was parsed, no /info
    --   ob* verb went out, no pool row carried an "order" reject.  This one
    --   flag turns the whole feature off; the rest are pinned at their
    --   defaults only so a later tweak to one cannot leak into the baseline.
    --   ORDER_REACTIVE_KINDS is a TABLE and cannot ride a preset, but it is
    --   unread while the master is false.
    BOT_COMMANDS_ENABLED          = false,
    ORDER_FOCUS_TICKS             = 3000,
    ORDER_GOTO_HOLD_TICKS         = 500,
    ORDER_AUCTION_TICKS           = 10,
    ORDER_STEAL_PCT               = 0.20,
    ORDER_STEAL_MIN_TILES         = 2,
    ORDER_STEAL_HOLD_TICKS        = 100,
    ORDER_TILE_COST               = 4,
    ORDER_NEARBY_TILES            = 10,
    ORDER_SHOT_VIEW_TILES         = 14,
    ORDER_SELECT_TICKS            = 500,
    ORDER_REPEAT_ACK_TICKS        = 50,
    ORDER_TANK_LOST_TICKS         = 500,
    ORDER_INJECT_COST             = 20,
    ORDER_REFUEL_SKIP_NO_SHELLS   = false,
    ORDER_STUCK_BUSY_TICKS        = 150,
    ORDER_PING_RING               = 1,
    ORDER_PING_MATCH_TICKS        = 3000,
    ORDER_LATCH_REBROADCAST_TICKS = 1500,
    BOT_PINGS_DEFAULT             = false,
    BOT_CHAT_DEFAULT              = true,
    BOT_INIT_LINE_TO_HUMANS       = true,
    ORDER_HINT_BUSY_SILENT        = false,
    --   2026-10-10: shield blockers on orthogonal squares only (Tutorial).
    BLOCKER_ORTHOGONAL_ONLY       = false,
    STAY_AREA                     = "",
    --   2026-10-14: the "release" scenario hint ends a held order. KEEL
    --   had no such verb: an unknown verb, ignored.
    ORDER_RELEASE_HINT            = false,
    --   2026-10-14: the "attack" scenario hint takes `pill = N`. KEEL read
    --   `player` only.
    ORDER_HINT_ATTACK_PILL        = false,
    --   2026-10-15: a scenario attack-pill hint can be forced. KEEL had no
    --   `force` key.
    ORDER_HINT_FORCE              = false,
    --   2026-10-15: a forced attack order on a pill with 4 armour or less
    --   is a finish run (path in, shoot walls, fire on a clear line). KEEL
    --   had no finish run: plan_position, standoff and approach as usual.
    FINISH_RUN                    = false,
    --   2026-10-16: a finish run that finds no square beside the pill falls
    --   back to plan_position for FINISH_RUN_RETRY_TICKS. KEEL retried on
    --   the next think.
    FINISH_RUN_RETRY_TICKS        = 0,
    --   2026-10-15: an engage tick off the aim gate on the same square
    --   keeps the stuck-fire count. KEEL zeroed it on any gate miss.
    TANK_COMBAT_STUCK_FIRE_HOLD   = false,
    --   2026-10-15: a repeated hint in the hold phase sets the hold clock.
    --   KEEL set the 60 s focus, so a repeated "hold" never ended.
    ORDER_HINT_HOLD_EXPIRY_FIX    = false,
    --   2026-10-15: under an order, capture_pill for a dead pill within 2
    --   squares is not rejected. KEEL rejected every capture_pill.
    ORDER_NEAR_DEAD_PILL_CAPTURE  = false,
    --   2026-10-14: a script can make attack_tank, kill_lgm and take_cover
    --   dearer with cfg=FIGHT_COST_MULT. KEEL had no such multiplier.
    FIGHT_COST_MULT_ENABLED       = false,
    --   2026-10-15: a script can scale every pill's danger stamp with
    --   cfg=PILL_DANGER_MULT. KEEL had no such multiplier (1.0).
    PILL_DANGER_MULT              = 1.0,
    --   2026-09-17: a bot attacking a pill with a HUMAN team-mate within 7
    --   tiles now skips the wall shield and goes straight in (the lobby docs
    --   promise it). KEEL never looked at where the humans were: 0 = off, so
    --   only a designated pill_suicider skips the blockers, as before.
    ORDER_HUMAN_NEAR_SUICIDE_TILES = 0,
    ORDER_HUMAN_NEAR_SUICIDE_RUN   = false,
    ORDER_PING_REPEAT_TICKS       = 1500,
    --   2026-09-24: bot command ping + attack ping on the same pill within
    --   1 s sends every bot on that pill on a suicide run. KEEL had no such
    --   gesture: off, and the two tuning knobs pinned at their defaults.
    PING_SUICIDE_ENABLED          = false,
    PING_SUICIDE_WINDOW_TICKS     = 50,
    PING_SUICIDE_RETRY_TICKS      = 50,
    --   2026-10-02: the suicide run faces the pill to fire (tight hit gate,
    --   real shell reach) and paces itself one tile ahead of the nearest
    --   human. KEEL aimed along its path with the 8-brad gate, at cruise.
    SUICIDE_AIM_AT_PILL           = false,
    SUICIDE_AIM_HIT_HALF_TILES    = 0.4,
    SUICIDE_AIM_REACH_PAD_TILES   = 0.5,
    SUICIDE_PACE_AHEAD_TILES      = 0,
    SUICIDE_HOLD_MARGIN_TILES     = 0,
    --   2026-10-02: an ATTACK ping on a pill the bot is attacking = charge
    --   now. KEEL read a lone ATTACK ping as a marker only.
    PING_ATTACK_CHARGE_NOW        = false,
    --   2026-10-02: charge now ignores the bot's own armour, trees and
    --   ammo. KEEL had no charge now at all.
    CHARGE_NOW_IGNORE_SAFETY      = false,
    --   2026-10-02: a human seen shooting the bot's target pill starts
    --   charge now. KEEL had no charge now at all.
    HUMAN_SHOOTING_CHARGE_NOW     = false,
    CHARGE_NOW_ABORT_WAIVE_TICKS  = 500,
    --   2026-10-02: the human-near rule needs the human to be shooting at
    --   the pill. KEEL counted any visible human within the tiles.
    ORDER_HUMAN_NEAR_NEEDS_SHOOTING   = false,
    ORDER_HUMAN_SHOOTING_WINDOW_TICKS = 150,
    ORDER_HUMAN_SHOT_NEAR_TILES       = 1.5,
    ORDER_HUMAN_SHOT_LINE_TILES       = 1.0,
    --   2026-10-02: an enemy tank on the shell's line before the pill
    --   cancels a line reading. KEEL counted the line reading anyway.
    ORDER_HUMAN_SHOT_SKIP_TANK_ON_LINE = false,
    --   2026-10-02: human near = blitz wait capped at
    --   HUMAN_ATTACK_BLITZ_WAIT_MAX_S; a late soldier joins the charge or
    --   drops the goal. KEEL: no cap, and the soldier drove on to its spot.
    HUMAN_NEAR_BLITZ_CAP              = false,
    BLITZ_SOLDIER_JOIN_CHARGE         = false,
    --   2026-09-24: a ping "go there" next to an enemy pill is a HARD decoy
    --   hold, and one with no pill in range ends on arrival. KEEL had only
    --   the soft 10 s hold that any reactive goal could drive away from.
    ORDER_GOTO_DECOY              = false,
    --   2026-09-24: a decoy hold turns to face a chain of shielded squares
    --   and drives it after the first hit. KEEL's hold never moved.
    DECOY_GETAWAY                 = false,
    DECOY_GETAWAY_MAX_STEPS       = 5,
    DECOY_GETAWAY_HITS            = 1,
    DECOY_GETAWAY_LAST_WEIGHT     = 2.0,
    DECOY_GETAWAY_RESCAN_TICKS    = 50,
    DECOY_GETAWAY_WATCH_BLOCKED   = false,
    DECOY_GETAWAY_HIT_RESCAN      = false,
    DECOY_GETAWAY_WATCH_TICKS     = 50,
    DECOY_GETAWAY_DEAD_PILL_TICKS = 0,
    DECOY_GETAWAY_MOVE_TICKS      = 300,
    DECOY_GETAWAY_WALL_FULL       = 1.0,
    DECOY_GETAWAY_WALL_DAMAGED    = 0.5,
    DECOY_GETAWAY_PROX_WEIGHT     = 0,
    DECOY_GETAWAY_BLOCKER_STEP    = false,
    DECOY_GETAWAY_BLOCKER_SHOTS   = 2,
    DECOY_GETAWAY_BLOCKER_STEP_FIRST = false,
    DECOY_GETAWAY_BLOCKER_CHECK_EVERY = 1,
    DECOY_GETAWAY_SHIELDED_CHAIN  = false,
    DECOY_GETAWAY_STAY_CLOSEST    = false,
    DECOY_GETAWAY_WALL_LIFE       = 4,
    DECOY_GETAWAY_PILL_SHELL_DAMAGE = 1,
    DECOY_GETAWAY_DIAGONAL        = false,
    ORDER_NEW_CLEARS_ALL         = false,
    ORDER_CLAIM_TIEBREAK          = false,
    ORDER_NO_HAND_BACK            = false,
    --   2026-09-28: an attacking bot on a person's order waits at most
    --   HUMAN_ATTACK_BLITZ_WAIT_MAX_S for blitz partners.  KEEL: no cap.
    HUMAN_ATTACK_BLITZ_WAIT_MAX_S = 0,
    --   2026-09-29: an attacking bot on a person's order gathers trees for
    --   at most HUMAN_ATTACK_GATHER_MAX_S.  KEEL: no cap.
    HUMAN_ATTACK_GATHER_MAX_S     = 0,
    ORDER_MAN_OUT_TAKES           = false,
    --   2026-09-25: a bot holding a person's order keeps it against a new
    --   ping, and a repeat ping on plain ground adds no bot.  KEEL: the
    --   auction winner switched, and every repeat ping added a bot.
    ORDER_HOLDER_KEEPS_JOB        = false,
    ORDER_LAND_REPEAT_ADDS        = true,
    --   2026-09-25: with no free bot, the cheapest bot on a person's job
    --   switched to the new order.  KEEL: holders never bid.
    ORDER_NO_FREE_TAKES_LOWEST    = false,
    --   2026-10-04: a go-there order arrives on the square itself, with a
    --   timer for a square it cannot reach.  KEEL: within one square, no timer.
    ORDER_GOTO_ARRIVE_TILES       = 1,
    ORDER_GOTO_ARRIVE_FALLBACK_TICKS = 0,
    --   2026-10-14: a go-there order arrives from the one-square ring when
    --   a tank, a pill or a wall is on the square.  KEEL: no such check.
    ORDER_GOTO_ARRIVE_BLOCKED_RING = false,
    --   2026-10-15: the fallback timer counts only thinks without progress,
    --   an unreachable square is swapped for the nearest reachable one, and
    --   the last square is driven at speed.  KEEL: none of the three.
    ORDER_GOTO_FALLBACK_STALL     = false,
    ORDER_GOTO_RETARGET_UNREACHABLE = false,
    GOTO_FAST_ARRIVE              = false,
    --   2026-10-15: a blocked square ends the order with no hold; the stuck
    --   tracker counts the distance driven since its window started.  KEEL:
    --   neither.
    ORDER_GOTO_BLOCKED_RELEASE    = false,
    STUCK_COLLAPSE_ACCUM          = false,
    --   2026-10-15: shooting our own pill down (reposition_shoot) does not
    --   run the stuck clock.  KEEL counted it as no progress.
    STUCK_EXEMPT_REPOSITION_SHOOT = false,
    --   2026-10-15: the lookahead collapse fires only on a blocked next
    --   step.  KEEL collapsed on any step after 30 thinks.
    STUCK_COLLAPSE_NEEDS_CLIP     = false,
    --   2026-10-15: brake while the lookahead is collapsed to our own
    --   square.  KEEL kept plow-through / cruise speed.
    STUCK_COLLAPSE_BRAKE          = false,
    --   2026-10-04: the bid prices in a refuel stop and a fight.  KEEL: the
    --   bid is the travel cost alone.
    ORDER_BID_STOP_AWARE          = false,
    ORDER_BID_REFUEL_STOP_COST    = 0,
    ORDER_BID_ENGAGED_COST        = 0,
    --   2026-10-04: shooting a pill is busy, and a holder may win a new
    --   order and hand its old one off.  KEEL: holders bid "no".
    ORDER_HANDOFF                 = false,
    ORDER_HANDOFF_PENALTY         = 0,
    ORDER_HANDOFF_WAIT_TICKS      = 0,
    ORDER_HANDOFF_MAX_HOPS        = 0,
    --   2026-10-16: a held order skips warm-up and special_mode_goal, and
    --   the order's goal kind follows the target.  KEEL: neither.
    ORDER_SKIPS_WARMUP            = false,
    ORDER_GOAL_KIND_FIX           = false,
    --   2026-10-05: a human drawing a pill's fire into a blocker is read;
    --   the bot keeps wide of him and does not rush.  KEEL: not read.
    HUMAN_DECOY_AWARE             = false,
    HUMAN_DECOY_MIN_BLOCK         = 0.5,
    HUMAN_DECOY_HOLD_TICKS        = 150,
    HUMAN_DECOY_MIN_TILES         = 5,
    HUMAN_DECOY_SPACING_COST      = 10,
    HUMAN_DECOY_BEHIND_COST       = 20,
    HUMAN_DECOY_BEHIND_MARGIN     = 0.5,
    HUMAN_DECOY_REPICK_TICKS      = 50,
    HUMAN_DECOY_TEST_HUMANS       = 0,
    --   2026-10-14: projected spot-to-human distance, one re-pick per
    --   standoff, and no standoff on an ally.  KEEL: straight distance,
    --   no limit, no ally rule.
    HUMAN_DECOY_PROJECTED         = false,
    HUMAN_DECOY_REPICK_MAX        = 0,
    STANDOFF_AVOID_HUMAN_TILES    = 0,
    STANDOFF_AVOID_ALLY_BOT       = false,
    --   2026-10-14: an ally bot can be the decoy, and a decoy pill gets no
    --   walls of our own.  KEEL: humans only, walls as before.
    HUMAN_DECOY_ALLY_BOTS         = false,
    HUMAN_DECOY_NO_BLOCKERS       = false,
    --   FOCUS_OTHER_COST_MULT is the one stage-2 knob that is NOT covered by
    --   the master switch: the focus multiplier sits inside the cost
    --   competition, so its keel value has to be the identity, 1.0, for the
    --   baseline pool numbers to come out unchanged.
    FOCUS_OTHER_COST_MULT         = 1.0,
    --   2026-09-30: a reposition may run in the opening phase.  KEEL: the
    --   opening refused it.
    PILL_REPOSITION_IN_OPENING    = false,
    --   2026-10-15: kill_lgm leads by the full textbook amount and fires
    --   on the engine's 128 wu kill radius.  KEEL led 0.77 and fired only
    --   inside 64 wu.
    KILL_LGM_LEAD_SCALE           = 0.77,
    KILL_LGM_FIRE_WU              = 64,
    --   2026-10-16: engage also checks the gun's own line before it fires, so
    --   a gun a few brads off the aim line cannot shoot our own pill.  KEEL
    --   checked the aim line only.
    TANK_COMBAT_FIRE_CHECK_HEADING = false,
    --   2026-12-13: a close whose standoff square is the tank's own square
    --   drives at the enemy. KEEL parked there, out of engage range.
    TANK_COMBAT_CLOSE_NO_PARK      = false,
    --   2026-12-13: no new attack_base / capture_base on an enemy base
    --   below 10 shells.
    --   KEEL started them with any shells.
    ATTACK_BASE_MIN_SHELLS_GATE    = false,
    --   2026-12-13: squares by a dead pill are scan candidates in any
    --   category, +100. KEEL never scanned them.
    PLACE_DEAD_PILL_SPOTS          = false,
    --   2026-12-13: a scan with 10 or fewer scored squares sends the builder
    --   from 10 tiles or less. KEEL sent it from up to 15.
    PLACE_FEW_CHOICES_DRIVE_CLOSER = false,
    --   2026-12-13: a placement tile 1 square (diagonals too) from the front
    --   band is "front". KEEL needed the tile on the band.
    PLACE_FRONT_NEAR_CHEB          = false,
    --   2026-11-01: a friendly shell near our pill blocks its repair for 1 s
    --   (50 ticks).  KEEL blocked it for 8 s, so allied shots at an enemy pill
    --   on the next tile could keep our pill unrepaired until it died.
    REPAIR_FRIENDLY_FIRE_REJECT_TICKS = 400,
    --   2026-11-04: a land capture_pill frees the builder for pool jobs.
    --   KEEL kept the builder in "gather" (mode_owned) for the whole drive.
    CAPTURE_PILL_BUILDER_FREE     = false,
    --   2026-12-14: a no-dispatch placement leaves the builder idle for the pool. KEEL: mode_owned.
    BUILDER_POOL_PLACE_NODISPATCH_IDLE = false,
    --   2026-12-14: no intercept term on our own dead pill. KEEL: intercept as before.
    CAPTURE_OWN_DEAD_NO_INTERCEPT = false,
    --   2026-12-14: defend_pill on our own dead pill. KEEL: dead pills rejected.
    DEFEND_DEAD_PILL              = false,
    --   2026-12-14: no defend -> capture swap on our dead pill. KEEL: no dead-pill defend at all.
    DEFEND_DEAD_SWAP_TO_CAPTURE   = false,
    --   2026-12-14: dead-pill defend wins, support pill + heat + repair. KEEL: none.
    DEFEND_DEAD_SUPPORT           = false,
    --   2026-12-14: heat a live pill against an enemy sweeping our dead pill. KEEL: none.
    DEFEND_SWEEP_HEAT             = false,
    --   2026-11-04: the builder is refused a send only on certain death.
    --   KEEL refused on the under-fire clock, fire_exchange substates, angry
    --   pills, path danger samples, and (pool) lgm_shell_gate.
    BUILDER_SEND_CERTAIN_DEATH_ONLY = false,
    --   2026-12-10: the builder stays in while a hostile pill fires at the
    --   tank (P1). KEEL sent it on its old fire checks.
    BUILDER_HOLD_UNDER_PILL_FIRE  = false,
    --   2026-12-10: a refused send tries other tank paths (steer).
    BUILDER_SEND_STEER_PATHS      = 0,
    --   2026-12-11: a shell near our tank's c-sim track may hit it.
    BUILDER_SEND_STEER_MARGIN_TANK = false,
    --   2026-12-13: the send steer margin grows with lag (64 to 128).
    BUILDER_SEND_STEER_MARGIN_LAG = false,
    --   2026-12-11: a predicted pill shot ends on the square it stands on
    --   after its fire tick. KEEL tested it only after its first move.
    PILL_SHOT_PRED_FIRE_SQUARE = false,
    --   2026-12-11: the send margin only where the engine can kill him.
    BUILDER_SEND_MARGIN_EXACT = false,
    --   2026-12-11: knockback and own moves in the builder send sim.
    BUILDER_SIM_TANK_MOVE = false,
    --   2026-12-11: no held-input dodge while the builder is out, and the
    --   re-sim looks 250 ticks ahead.
    BUILDER_OUT_DODGE = false,
    BUILDER_OUT_RESIM_HORIZON = 250,
    --   Fable round 7: with no clean input, the latest kill of the inputs.
    BUILDER_OUT_DODGE_PLAN_FALLBACK = false,
    --   2026-12-12: the dispatch record clears 1 + D thinks after the order.
    LGM_DISPATCH_KEEP_SEEN = false,
    --   2026-12-12: the walk-home sims leave a builder on a speed-0 square.
    BUILDER_SIM_STUCK_BLESS = false,
    --   2026-12-12: the builder-out dodge runs on a base shield park point.
    BUILDER_OUT_DODGE_SHIELD_HOLD = false,
    --   2026-12-11: the send-steer lock ends on a goal change or a hit,
    --   and a stale nav chain makes no track. KEEL held it to the end.
    BUILDER_SEND_NAV_LOCK_GUARD   = false,
    --   2026-11-14: fire is held when our shell would for sure kill our
    --   own or an ally's builder. KEEL fired anyway.
    FIRE_BLOCK_FRIENDLY_BUILDER = false,
    --   2026-11-14: a walled-in builder is rescued at once; one on a wall
    --   square (or, 2026-11-16, a live pill square) is shot free (killed).
    --   KEEL waited for him.
    LGM_WALLED_KILL = false,
    --   2026-12-13: a builder on deep sea (tank not in a boat) is shot
    --   free (killed). KEEL waited for him.
    LGM_SEA_KILL = false,
    --   2026-12-13: the boat full stop for a nearby builder needs him out.
    --   KEEL also stopped on a stale flag with him in the tank.
    LGM_NEARBY_NEEDS_OUT = false,
    --   2026-12-13: a rescue drives round our own pill that blocks the
    --   builder's walk in. KEEL pushed at the pill.
    LGM_RESCUE_ROUND_OWN_PILL = false,
    --   2026-12-05: a builder who has not moved for 3 s is fetched by the
    --   tank. KEEL waited for him.
    LGM_FROZEN_FETCH = false,
    --   2026-12-05: an ally's pending strategic pill counts as built in the
    --   placement scan, and a tile an ally with a pill is closer to scores
    --   lower. KEEL did not look at ally claims or ally tanks.
    PLACE_ALLY_PENDING_AS_PILL = false,
    PLACE_YIELD_TO_CLOSER_ALLY = false,
    --   2026-11-16: pool 6 picks its pill on the full factors (phase weight,
    --   influence, neutral-own-ground). KEEL picked on raw cost.
    POOL6_PICK_WITH_FACTORS = false,
    --   2026-11-16: pill take v2 (master on by default since 2026-11-18).
    --   KEEL had no v2: no chains, no leeway, no allied-pill tier.
    PILLTAKE_V2_EVALUATOR = false,
    PT2_CHAINS = false,
    PT2_LINK_COVERS_PREV = false,
    PT2_LINK_CLEAR_FRONT = false,
    PT2_PREFER_EXISTING_COVER = false,
    PT2_REUSE_EXISTING_BLOCKERS = false,
    PT2_LOW_ARMOUR_COVER = false,
    PT2_CHAINS_ONLY = false,
    PT2_AIM_POINTS = 5,
    PT2_AIM_AVOID_CHAIN_NEIGHBOUR = false,
    PT2_FARTHEST_RING = false,
    PT2_FAVOR_BLOCKER_PLACE = false,
    PT2_START_WHILE_BUILDING = false,
    PT2_START_ANGER_RISE = false,
    PT2_EXTRA_COVER_WALLS = 0,
    PT2_EXTRA_COVER_SKIP_PILL_LINE = false,
    PT2_QUICK_SIDE_FIRST = false,
    PT2_MIRROR_SAFE_TIE = false,
    PT2_LEEWAY = false,
    PT2_OWN_PILL_BONUS = false,
    PT2_AIM_NUDGE = false,
    PT2_TRAVEL_BAND_TICKS = 0,
    PT2_FINISH_NO_COVER_MAX_ANGER = -1,
    --   2026-11-18: no fast setup run (old rule).
    PT2_FAST_SETUP = false,
    --   2026-12-05: the fast setup undo puts back the saved approach point (old rule).
    PT2_FAST_SETUP_UNDO_FRESH = false,
    --   2026-12-10: a fast setup run stopped off an unreachable standoff goes the old way (old rule).
    PT2_FAST_SETUP_BLOCKED_REPLAN = false,
    --   2026-12-10: no tank body check at the fast setup standoff (old rule).
    PT2_FAST_SETUP_BODY_FIT = false,
    --   2026-12-06: fast setup's run fire and background walls skip the builder check (old rule).
    PT2_FAST_SETUP_BUILDER_SAFE = false,
    --   2026-11-18: a neutral pill's shell can keep our shell in flight (old rule).
    SHOT_TRACK_OWN_SHELLS_ONLY = false,
    PF_DANGER_INITIAL_LOAD = false,
    PT2_HAUL_KEEP_TAKE = false,
    HAUL_KEEP_LGM_KILL = false,
    -- 2026-12-04: 1 pill aboard hauled on any pill stamp (old rule).
    HAUL_ONE_PILL_BRAVE = false,
    -- 2026-12-05: one haul shell rule; 1 pill aboard with builder in tank is level 0 (old rule).
    HAUL_SHELL_SPLIT = false,
    -- 2026-12-05: aim holding on anger / first repair is past the point of no return (old rule).
    HAUL_SPLIT_AIM_HOLD_EARLIER = false,
    -- 2026-12-05: hauling with no builder could take any goal; flee went to the cheapest base (old rule).
    HAUL_AVOID_COVER = false,
    -- 2026-12-06: the haul flee re-chose its base with the builder out on a job (old rule).
    HAUL_FLEE_REFUEL_STICKY = false,
    -- 2026-12-10: the repair split handed a pill missing < 4 hp to a pool with no row for it (old rule).
    REPAIR_SPLIT_TOPUP_MIN_ALWAYS = false,
    -- 2026-12-10: the refuel base choice kept no current base; the cheapest base won (old rule).
    REFUEL_BASE_STICK_MARGIN = 0,
    -- 2026-12-10: any back pill could be the reposition pick with no back surplus (old rule).
    REPOSITION_REQUIRE_BACK_SURPLUS = false,
    -- 2026-12-10: the reposition base guard counted every covered base; N/S/E/W neighbours only (old rule).
    REPOSITION_UNIQUE_COVER = false,
    -- 2026-12-10: no front pill could be the reposition pick (old rule).
    REPOSITION_FRONT_ISOLATED = false,
    -- 2026-12-06: a pill aboard with too few trees for a panic place could still engage a close tank (old rule).
    HAUL_LOW_TREES_NO_ENGAGE = false,
    -- 2026-12-07: the haul flee was injected only while its trigger held (old rule).
    HAUL_FLEE_HOLD_TICKS = 0,
    -- 2026-12-05: no kill_lgm stuck drop, no stuck-under-fire haul, bases not in kill_lgm LOS (old rules).
    KILL_LGM_STUCK = false,
    HAUL_STUCK_UNDER_FIRE = false,
    KILL_LGM_LOS_BASES = false,
    -- 2026-12-06: the builder went out with an enemy tank by his target (old rule).
    BUILDER_ENEMY_TANK_KEEPOUT = false,
    -- 2026-12-07 (Andrew): no builder trip limit near a visible enemy tank (old rule).
    BUILDER_TRIP_LIMIT = false,
    -- 2026-12-08 (Andrew): the trip limit used only the enemy nearest the walk.
    BUILDER_TRIP_ALL_ENEMIES = false,
    -- 2026-12-10 (Andrew): the trip limit was the d_min / d_eff formula, no enemy race.
    BUILDER_TRIP_RACE = false,
    BUILDER_TRIP_RACE_FAST = false,
    BUILDER_TRIP_RACE_REACH = false,
    --   Fable round 7: the reach flood ordered by cost (cut by time).
    TRIP_RACE_REACH_TIME_ORDER = false,
    TRIP_RACE_OWNER_AGREE = false,
    -- 2026-12-13 (Andrew): the race saw only enemy tanks in view now.
    BUILDER_TRIP_RACE_MEMORY = false,
    -- 2026-12-13 (Andrew): FAST_APPROACH held KEY_FASTER while it turned (wide loop).
    FAST_APPROACH_TURN_FIRST = false,
    -- 2026-12-05: a dead-pill rebuild row keeps the base tree reserve (old rule).
    BUILDER_DEAD_REBUILD_NO_BASE_RESERVE = false,
    -- 2026-12-08: the tree reserve could refuse a pill rebuild / top-up row.
    BUILDER_PILL_REPAIR_NO_TREE_RESERVE = false,
    -- 2026-12-05: blockers do not cut the anger cool-down wait (old 0.65 gate).
    PT2_AIM_COOL_BY_BLOCKERS = false,
    -- 2026-12-05: a base square can be a shield slot; own blitz line stops a pill blocker (old rules).
    SHIELD_SLOT_FIXES = false,
    -- 2026-12-05: the proactive base shield wall is never built (old set_mode gate).
    BASE_SHIELD_REFUEL_KIND_FIX = false,
    -- 2026-12-06: base shield only for refuel_at_base on its own base, at a replan (old rule).
    BASE_SHIELD_ANY_GOAL = false,
    -- 2026-12-06: no base shield against a pill closer than 3, or firing from 3 (old rule).
    BASE_SHIELD_CLOSE_PILL = false,
    -- 2026-12-06: no part-cover wall and park point for a close pill (old rule).
    BASE_SHIELD_CLOSE_PARK = false,
    -- 2026-12-06: no half-wall repair and no tree harvest for the base shield (old rule).
    BASE_SHIELD_SUSTAIN = false,
    -- 2026-12-06: base shield v2 off: no park-first one-wall plan (old rule).
    BASE_SHIELD_V2_PLAN = false,
    -- 2026-12-06: base shield v2 off: no builder shell-gap schedule (old rule).
    BASE_SHIELD_V2_SCHED = false,
    -- 2026-12-11: river and swamp take no base shield wall (old rule).
    BSV2_WATER_WALL = false,
    -- 2026-12-06: base shield v2 off: no stay/leave verdict, no hold fire (old rule).
    BASE_SHIELD_V2_STAY = false,
    -- 2026-12-10: the shield pill test reads the tank-range perception list (old rule).
    BASE_SHIELD_PILL_AT_PAD = false,
    -- 2026-12-11: pill_threats measured with Manhattan distance (old rule).
    PILL_THREATS_EUCLID = false,
    RANGE_EUCLID = false,
    -- 2026-12-11: base shield fallback walls: side square, first full-cover wall (old rule).
    BASE_SHIELD_PICK_ORDER = false,
    -- 2026-12-11: no refuel abort or re-pick under pill fire (old rule).
    REFUEL_FIRE_FALLBACK = false,
    -- 2026-12-11: carrying pills, the refuel base pick ignores pad safety (old rule).
    REFUEL_CARRY_SAFE_BASE = false,
    -- 2026-12-11: base shield repair after hit 3 under iv 50, no repair under iv 45 (old rule).
    BSV2_REPAIR_ONE_LEFT = false,
    -- 2026-12-11: an angry shield pill does not move the refuel to a safer base (old rule).
    REFUEL_ANGRY_PILL_MOVE = false,
    -- 2026-12-11: a steer may send him to a job square the nav-path shot lands on (old rule).
    BUILDER_STEER_NO_DEST_SQUARE = false,
    -- 2026-12-11: a base shield leave waits for the refuel pass to drop the goal (old rule).
    BSV2_LEAVE_DROP_GOAL = false,
    -- 2026-12-11: base shield hit-4 repair waits for the hit-4 count; late sends allowed (old rule).
    BSV2_REPAIR_AT_ONCE = false,
    -- 2026-12-11: a base shield no_reach hold waits on the base with no limit (old rule).
    BSV2_NO_REACH_LIMIT = false,
    -- 2026-12-12: a split take run's finish estimate never resets; finish waits never give up (old rule).
    PT2_SPLIT_FREEZE_FIX = false,
    -- 2026-12-11: a pad leave under pill fire does not wait for armour to survive the exit (old rule).
    PAD_LEAVE_SURVIVE_TURN = false,
    -- 2026-12-11: a refuel pad hit counts only with a named (angry) fire source (old rule).
    REFUEL_FIRE_PAD_TIE = false,
    -- 2026-12-11: a refuel pad a pill shoots that no blocker can cover is not rejected (old rule).
    REFUEL_REJECT_UNSHIELDABLE = false,
    -- 2026-12-12: a pad one calm pill shoots keeps its full danger price, even when the base shield would stop it (old rule).
    REFUEL_SHIELDED_PRICE = false,
    -- 2026-12-12: a goal interrupt during a held swap approval starts the cooldown; the approved row gets REJECT{cooldown} (old rule).
    REPOS_APPROVAL_RESUME = false,
    -- 2026-12-12: a picked-up own pill stops stamping influence at once; no ghost stamp at its old tile (old rule).
    INF_GHOST_STAMP = false,
    INF_GHOST_YIELD = false,
    -- 2026-12-12: builds may go on a human ally's fire lane (old rule).
    BUILD_OFF_ALLY_FIRE_LINE = false,
    -- 2026-12-12: no frozen vote-time balance, no origin ban (old rule).
    REPOS_PLACE_FROM_VOTE = false,
    -- 2026-12-11: the base shield's front wall is the ray to the tank, even when shoved (old rule).
    BSV2_SHOVE_PARK_REF = false,
    -- 2026-12-11: the on-hit base shield wall is the ring square nearest the pill's angle (old rule).
    BASE_SHIELD_HIT_ON_LINE = false,
    -- 2026-12-11: a base shield pad exit follows the route's keys, even toward the pill (old rule).
    PAD_EXIT_AWAY = false,
    -- 2026-12-11: the base shield counts only the shield pill's shells (old rule).
    BSV2_OTHER_SHELLS = false,
    -- 2026-12-11: an exposed tank stays while walls are planned, fit or not (old rule).
    BSV2_EXPOSED_REBUILD_FIT = false,
    -- 2026-12-11: the base shield park point may be a spot the tank's body cannot reach (old rule).
    BSV2_PARK_BODY_FIT = false,
    -- 2026-12-12: the builder-send kill radius is the fixed 128 (old rule).
    BUILDER_SEND_KILL_FROM_RULES = false,
    -- 2026-12-10: no refuel block on a pad after a no_forest shield give-up.
    BASE_SHIELD_NOFOREST_REJECT_TICKS = 0,
    -- 2026-12-06: the world sim pill cooldown doubles the interval (old rule).
    WSIM_PILL_COOLDOWN_STEP = false,
    -- 2026-12-05: heading checks on the floored info.direction (old rule).
    AIM_FLOAT_ANGLE = false,
    -- 2026-12-05: no front fallback; a pill with no front spot stays aboard (old rule).
    PLACE_FRONT_FALLBACK = false,
    -- 2026-12-05: the placement scan is the tank square only (old rule).
    PLACE_SCAN_PILL_LINE = false,
    -- 2026-12-05: standoffs may sit on boat / river / deep sea (old picks).
    STANDOFF_NO_WATER = false,
    -- 2026-12-05: lgm_trip walks only from the centre of the tank's square (old rule).
    LGM_TRIP_REAL_START = false,
    -- 2026-12-05: an unreachable covered drop spot is given up at once (old rule).
    PLACE_UNREACH_DRIVE_UP = false,
    -- 2026-12-05: no extra out-of-fire pill line square (old rule).
    PLACE_LINE_CENTRE_OUT_OF_FIRE = false,
    -- 2026-12-05: sc9 "in danger" = Manhattan <= 7 to the nearest pill (old rule).
    PLACE_SC9_EUCLID_FIRE = false,
    -- 2026-12-05: no strategic build on attack_pill / in a blitz window (old rule).
    STRATEGIC_PLACE_DURING_ATTACK_PILL = false,
    -- 2026-12-05: the terrain-repair dispatch never re-checked builder reach (old rule).
    TREPAIR_REACH_CHECK = false,
    -- 2026-12-05: a refuel base a live pill reaches only cost more (old rule).
    REFUEL_PADHIT_REJECT = false,
    -- 2026-12-05: a pill that reaches part of a refuel base counts against the whole base (old rule).
    REFUEL_PAD_PARK = false,
    -- 2026-12-05: a base's raw stock counted, even armour it cannot give (old rule).
    REFUEL_BASE_USABLE_STOCK = false,
    -- 2026-12-05: the fallback pill pick had no friendly pill spacing (old rule).
    PLACE_FALLBACK_SPACING = false,
    -- 2026-12-05: the wsim re-sort could undo a hysteresis stick (old rule).
    HYST_STICK_HOLDS = false,
    -- 2026-12-04: the old 20/45/20/15 portfolio (15% utility reserve).
    PP_DEFAULT_FRONT = 0.45,
    PP_DEFAULT_AGGRO = 0.20,
    PP_DEFAULT_UTIL = 0.15,
    -- 2026-12-10: keep the 15% share rule (no ceil(total / 8) utility target).
    PP_UTIL_PER_PILLS = 0,
    UTIL_RESERVE_TEAM_VIEW = false,
    PT2_DOUBLE_TAKE_DISCOUNT = false,
    PT2_DBL_SPLIT = false,
    PT2_DBL_PART_LEAVE_REST = false,
    PT2_DBL_CAN_WIN = false,
    PT2_DBL_CAN_WIN_FACTORS = false,
    -- 2026-12-12: the gate compares a row without the double-take drops (old rule).
    PT2_DBL_CAN_WIN_EXCLUDE = false,
    PT2_DBL_NO_CROSS_INFLUENCE = false,
    -- 2026-12-12: a neutral chain pill is barred for its own square (old rule).
    PT2_DBL_CROSS_AT_STANDOFF = false,
    -- 2026-12-13: no base-phase bar; support and the neutral rule apply (old rule).
    PT2_DBL_NO_CROSS_BASE_PHASE = false,
    -- 2026-12-12: planned blockers may go on the tank's drive line (old rule).
    PT2_WALL_OFF_DRIVE_LINE = false,
    -- 2026-12-12: the pool-6 factor pick before the backfill (old order).
    POOL6_PICK_AFTER_BACKFILL = false,
    -- 2026-12-12: no closeness penalty on a double take (old rule).
    PT2_DBL_CLOSE_PENALTY = false,
    -- 2026-12-12: crossfire measured from the pill's square (old rule).
    XFIRE_AT_STANDOFF = false,
    -- 2026-12-12: the place pick is the plain best score each scan (old rule).
    PLACE_PICK_HOLD = false,
    -- 2026-12-12: a send-steer lock steers during a swerve (old rule).
    SEND_STEER_YIELD_SWERVE = false,
    -- 2026-12-12: the send-steer lock follows the first nearest track square (old rule).
    SEND_STEER_FOLLOW_AHEAD = false,
    -- 2026-12-12: no score penalty on a forest place tile (old rule).
    PLACE_FOREST_PENALTY = false,
    -- 2026-12-13: no spiral search round a forest place pick (old rule).
    PLACE_FOREST_SPIRAL = false,
    -- 2026-12-12: the neutral factor only in our ground (old rule).
    NEUTRAL_FACTOR_ANYWHERE = false,
    --   2026-12-09: no discount on a double take that must build with the builder dead.
    PT2_DBL_NEED_BUILDER = false,
    -- 2026-12-12: an adjacent neutral pill pair is priced as two single takes (old rule).
    NEUTRAL_PAIR_TAKE = false,
    -- 2026-12-12: no pill lethal test on attack_tank (flat threat term).
    ATTACK_TANK_PILL_LETHAL = false,
    ATTACK_TANK_PILL_LETHAL_SEEN_RATE = false,
    PT2_LIVE_SHELL = false,
    SHOT_SIM_ENGINE_EXACT = false,
    PT2_TANKSHOT_BLOCKERS = false,
    --   2026-11-19: ring step 2 degrees (HELM: 1).
    PT2_ANGLE_STEP_DEG = 2,
    --   2026-11-19: warm-up keeps the eval_iv throttle and rebuilds the
    --   eval queue on every replan.
    WARMUP_IGNORE_EVAL_IV = false,
    WARMUP_KEEP_QUEUE = false,
    --   2026-11-19: no human pill claim.
    HUMAN_PILL_YIELD = false,
    --   2026-11-19: no repair boost (REPAIR_SMALL_TOPUP and
    --   HUMAN_ALLY_BOOST_TEST_FORCE are false by default).
    REPAIR_BOOST = false,
    DEFEND_BOOST = false,
    APPROACH_SKIP_RUNUP_ON_LANE = false,
    -- 2026-12-05: the approach point could sit on a pill / wall square (old rule).
    APPROACH_AVOID_BLOCKED_TILE = false,
    APPROACH_SKIP_RUNUP_SHIELD_CHECK = false,
    LGM_STRANDED_BLESS_DISPATCH = false,
    LGM_STRANDED_RECHECK = false,
    PT2_CHAIN_CLAIM = false,
    --   2026-11-18: pill take v2 in Lua only (no C copy).
    PT2_C_EVAL = false,
    --   2026-11-21: the C copy calls the Lua square tests.
    PT2_C_STANDABLE = false,
    PT2_AFTER_SCAN_SPLIT = false,
    --   2026-11-23: the split v2 run packs its parts into few ticks.
    PT2_SPLIT_ONE_PART_PER_TICK = false,
    PT2_V2_SPLIT = false,
    --   2026-11-24: pill take v2 in Lua only (no C copy).
    PT2_V2_C = false,
    --   2026-11-26: no slow cache (a new cache for each group run).
    PT2_V2_CACHE = false,
    --   2026-11-23: the old pill take evaluator (no shadow map).
    PT2_EVALUATOR = "old",
    PT2_EVAL_BY_TIER = false,
    --   2026-11-21: the old world sim (no driving while pushed, 1 - d/range
    --   hit discount, capture sim with no exit leg).
    WSIM_DRIVE_WHILE_SLIDING = false,
    WSIM_HIT_FULL_DIST = 0,
    WSIM_HIT_FAR_FRAC = 0,
    WSIM_CAPTURE_EXIT_MAX = 0,
    --   2026-11-21: the old kill-LGM aim (keys act at once, snapshot sight).
    LGM_AIM_KEYS_IN_FLIGHT = false,
    LGM_AIM_DELAY_EST = false,
    LGM_AIM_LAUNCH_POSE = false,
    LGM_AIM_TURN_RULE = false,
    LGM_AIM_SEARCH_MOVE = false,
    LGM_AIM_SIGHT_TAP = false,
    LGM_AIM_DELAY_CONFIRM = false,
    LGM_AIM_DELAY_BEST_RATE = false,
    LGM_TELEPORT_REPEAT_VIEW = false,
    LGM_AIM_LEAD_CONVERGE    = false,
    LGM_SHELL_MODEL_RULES    = false,
    LGM_FIRE_LOS_STRICT      = false,
    LGM_LEAD_STOP_RETURN     = false,
    --   2026-12-07: the lead for the lead sight's flight, measured man speed.
    LGM_AIM_LEAD_AT_LAUNCH_SL = false,
    LGM_AIM_TERRAIN_SPEED    = false,
    LGM_FIRE_RETURN_HOLD     = false,
    --   2026-12-07: owner = nearest tank at first sighting; linear lead home.
    LGM_OWNER_BY_IDNUM       = false,
    LGM_AIM_RETURN_PURSUIT   = false,
    LGM_AIM_PURSUIT_TURN_BLEND = false,
    --   2026-11-22: drive-by tank shots at any sight, no reach test.
    DRIVEBY_REQUIRE_REACH    = false,
    DRIVEBY_YIELD_LGM_KILL   = false,
    SHELL_MODEL_RULES_ALL    = false,
    --   2026-11-22: a budget kill in v2 (one go) loses the plan (old rule).
    SHIELD_SCAN_PENDING_SURVIVES_V2 = false,
    --   2026-11-23: v1's shield scan before v2 on every take (old order).
    PT2_V2_FIRST = false,
    --   2026-11-22: a double take can still be a blitz (old rule).
    BLITZ_NO_DOUBLE_TAKE = false,
    --   2026-11-22: our own shells at the target refuse the quick repair.
    QUICK_REPAIR_SKIP_OWN_FIRE = false,
    --   2026-11-22: the quick repair does not wait for the tank to be clear.
    QUICK_REPAIR_TANK_CLEAR_TICKS = 0,
    QUICK_REPAIR_TANK_CLEAR_DEAD_PILL = false,
    --   2026-11-24: the swerve side is the cover pick; the quick repair
    --   does not wait for other pills' predicted shots.
    SWERVE_AVOID_REPAIR_SIDE = false,
    QUICK_REPAIR_WAIT_ALL_PILLS = false,
    --   2026-11-24: the early take start looks at the tank's armour only.
    PT2_START_BUILDER_SAFE = false,
    --   2026-11-17: hold 15 ticks with no goal after a kill (old rule).
    POST_KILL_WAIT_TICKS = 15,
    --   2026-11-17: carrying-pill approach floor 30 (old rule).
    CARRY_APPROACH_MIN_ARMOUR_ONE = 30,
    CARRY_APPROACH_MIN_ARMOUR_MANY = 30,
    CARRY_APPROACH_GOAL_REJECT = false,
    --   2026-11-17: finish-path swerve turn ticks use the old rule.
    PT2_FINISH_SWERVE_TURN_TICKS = 0,
    --   2026-11-17: no capture lock while the kill shell flies (old rule).
    PT2_FINISH_CAPTURE_LOCK = false,
    --   2026-11-17: a dead pill blocks v1's shot-path checks (old rule).
    SHOT_PATH_SKIP_DEAD_PILLS = false,
    --   2026-12-06: trees our shells in flight will clear still count (old rule).
    SHOOT_PILL_ABORT_FIX = false,
    --   2026-11-17: the kill_hardline gate tested again after plan_position.
    KILL_HARDLINE_RECHECK = false,
    --   2026-11-16: neutral live pill in our ground x0.75. KEEL: x1.
    NEUTRAL_PILL_OWN_GROUND_FACTOR = 1.0,
    --   2026-11-16: the attack_base commitment bonus counts only after the
    --   first shell at the base. KEEL counted it from the start of the goal.
    ATTACK_BASE_COMMIT_AFTER_FIRST_SHOT = false,
    --   2026-12-06: a live friendly pill in the real shell lane to the
    --   base holds fire. KEEL fired through it.
    ATTACK_BASE_LANE_FRIENDLY_PILL = false,
    --   2026-11-04: a tank's shell is a kill when it kills the builder at
    --   any rewind 1..13. KEEL tested rewind 1 only.
    BUILDER_CERTAIN_DEATH_REWIND_MAX = 1,
    --   2026-12-05: the certain-death check drives our tank along its nav
    --   path for the hull test. KEEL held the tank still.
    LGM_SHELL_HULL_TRACK          = false,
    --   2026-12-10: the certain-death check walks the builder as the
    --   engine does. KEEL walked the walk sim's path out and back.
    BUILDER_CERTAIN_DEATH_ENGINE_WALK = false,
    --   2026-12-11: the certain-death check has the builder out at his
    --   start place on the send tick. KEEL had him in the tank then.
    BUILDER_CERTAIN_DEATH_OUT_AT_SEND = false,
    BUILDER_CERTAIN_DEATH_TURN_TRACK = false,
    --   2026-12-07: a shell stops on a forest or boat square in the
    --   certain-death test. KEEL let it fly through.
    BLAST_TERRAIN_SQUARE_HIT      = false,
    --   2026-12-07: pace for the builder with 1+ pills aboard. KEEL kept
    --   the farm, quick-take and capture exemptions.
    LGM_PACE_WITH_PILLS           = false,
    --   2026-12-08: pace for the builder only while he chases the tank on
    --   his walk back. KEEL paced for the whole errand.
    LGM_PACE_ONLY_CHASING         = false,
    --   2026-12-08: captures near or with the man in never paced for
    --   the builder; a far capture with him out is paced. KEEL had neither.
    CAPTURE_FULL_SPEED            = false,
    CAPTURE_PICKUP_FIRST          = false,
    --   2026-12-07: bases stamp influence only while live pills <= 4.
    --   KEEL: bases always stamp.
    INF_BASES_MAX_LIVE_PILLS      = 999,
    --   2026-11-04: no idle tree harvest while under fire with enough trees.
    --   KEEL harvested whenever the other checks allowed.
    BUILDER_NO_IDLE_FARM_UNDER_FIRE = false,
    --   2026-12-13 (Andrew): harvests and cleanup roads went out next to a dead pill on capture_pill.
    CAPTURE_KEEP_BUILDER = false,
    --   2026-11-04: attack_tank, attack_base and a sea capture_pill between
    --   its builder jobs free the builder. KEEL kept him in ("suppressed").
    BUILDER_FREE_COMBAT_GOALS     = false,
    --   2026-11-04: quick repair of a take blocker inside the safe window.
    --   KEEL never repaired a live blocker during the take.
    QUICK_REPAIR_ON_TAKE          = false,
    --   2026-11-04: T_kill also from shots not yet fired (firing run only).
    --   KEEL had no such prediction.
    QUICK_REPAIR_PREDICT_SHOTS    = false,
    --   2026-11-04: low-damage markup on the repair_pill cost. KEEL priced
    --   a 1-HP top-up like any other repair (x1).
    REPAIR_LOW_DMG_MULT_MAX       = 1.0,
    --   2026-11-04: repair claims carry the builder's arrival tick and allies
    --   yield by arrival. KEEL sent the 14-char bpj and used the claim tick.
    BUILDER_REPAIR_CLAIM_SHARE    = false,
    --   2026-11-06: capacity tier after a budget kill.  KEEL cut 3 tiers on
    --   every kill and avoided that tier for 200 ticks.  STREAK_N 1 makes
    --   every kill cut, so the window value is not read.
    CAPACITY_KILLED_CUT           = 3,
    CAPACITY_KILLED_AVOID         = 200,
    CAPACITY_KILL_STREAK_N        = 1,
    --   2026-11-06: replan phase from the bot's player slot.  KEEL used the
    --   math.random draw (the same value on every bot under LuaJIT).
    REPLAN_OFFSET_MODE            = "random",
    -- 2026-09-25: the kill_lgm lead predictor now takes a dead hostile pill on
    -- the enemy builder's straight-line heading as his destination (lead sim
    -- stops at the pill, impact inside the pill tile snaps to its centre).
    -- KEEL leads him toward the map edge (3-window dest_lock) or linearly.
    -- The tuning knobs below are unread while the master is false and are
    -- pinned only so a later tweak to one of their DEFAULTS cannot leak into
    -- the baseline.
    LGM_DEST_AIM                  = false,
    LGM_DEST_WINDOW_TICKS         = 20,
    LGM_DEST_MIN_SAMPLES          = 6,
    LGM_DEST_COLLINEAR_WU         = 24,
    LGM_DEST_BACKSTEP_WU          = 16,
    LGM_DEST_MIN_SPEED            = 3,
    LGM_DEST_MIN_SPEED_FRAC       = 0.8,
    LGM_DEST_RAY_TILES            = 16,
    LGM_DEST_PERP_WU              = 96,
    LGM_DEST_PERP_DEG             = 3,
    LGM_DEST_LIVE_PILLS           = false,
    LGM_DEST_HOLD_FIRE            = false,
    -- 2026-09-25: walk-in intercept before the pill window, and dropping a
    -- pill he walked through (look further along his line). KEEL: neither.
    LGM_DEST_INTERCEPT            = false,
    LGM_DEST_PASS_THROUGH         = false,
    -- 2026-11-03: attack_pill event re-price and repair_pill give-way.
    -- KEEL: neither.
    ATK_REPRICE_EVENTS            = false,
    REPAIR_GIVE_WAY               = false,
    -- 2026-12-11: an ally claim tie in the cost band goes to the shorter
    -- path. KEEL: the lower player number.
    ALLY_CLAIM_TIE_ETA            = false,
    -- 2026-12-11: no other-spot retry for a refused emergency drop.
    BUILDER_FIREFIGHT_SPOT        = false,
  },
  -- nolgm_off: RUDDER as it stood BEFORE the loaded, builder-less work
  -- (2026-09-08) -- every knob that work added, at its pre-change value, and
  -- nothing else. The "stock RUDDER" side of that feature's isolation bench
  -- (the eight cfg= tokens it replaces do not fit the 128-byte init arg).
  nolgm_off = {
    ATTACK_NO_BUILDER_MULT          = 1,
    ESCAPE_NO_BUILDER_SKIP_HYST     = false,
    CAPTURE_NO_LGM_DANGER_MULT      = 5,
    CAPTURE_NO_LGM_FREE_BONUS_MULT  = 1,
    CAPTURE_NO_LGM_CLUSTER_DISCOUNT = true,
    CAPTURE_NO_LGM_ROUTE_STRICT     = false,
    CAPTURE_BASE_NO_LGM_DANGER_MULT = 0,
    KILL_ME_ENABLED                 = false,
  },
  -- turtle: the "Defensive Turtle" placement on any difficulty (2026-09-29).
  -- Only the master switch; its tunables (PILL_PLACE_TURTLE_*) sit beside it.
  -- preset= is applied after the difficulty bundle, so this works at every
  -- level. Virus sends the `survivor` / `horde` word instead (see
  -- M.SIDE_SETTINGS below), because a preset cannot be taken back at runtime
  -- and a side word can.
  turtle = {
    PILL_PLACE_TURTLE = true,
  },
  -- joust: the Joust scenario's bots (2026-10-01). Joust hands every bot
  -- this preset with game.bot_init, so the knobs touch no other game.
  joust = {
    COMBAT_CLIFF_AIM_KEEP         = true,
    TANK_COMBAT_TURN_FIRST_BRADS  = 24,
    LEAD_CAP_USE_MEASURED         = true,
    TANK_COMBAT_FIRE_MAX_FLIGHT   = false,  -- off: fire at any range, a boat may sail into it
    TANK_COMBAT_AIM_GATE_BRADS    = 24,     -- fire early: a miss costs one shell, back in 2 s
    TANK_COMBAT_STEADY_TICKS      = 0,      -- do not wait for the target's heading to settle
    WALL_SHOOT_LIFE_MAX           = 8,
    BOAT_SHELL_DODGE              = true,
    BOAT_SHELL_DODGE_DEFER        = 8,
    EDGE_COST_REFRESH_THINKS      = 250,    -- about 10 s; arena walls never fall
    -- Per level, on top of the values above (init.lua _apply_cfg_tokens).
    -- Hard keeps the values above. Medium and Easy aim worse, fire slower
    -- and wait for a steadier target. Joust is always "outnumbered" in a
    -- Free For All, so the lower levels must not disengage for it, or a 4-6
    -- bot round stalls.
    -- 2026-10-01: Andrew found the first Medium far too easy in play, so
    -- Medium moved halfway to Hard (he play-tested it: good). Easy plays on
    -- the general Medium bundle (the block at the end of this file), with
    -- the values below.
    -- Why the first Easy beat Medium: shell dodging. A bot that dodges
    -- shells turns away from its aim, fires later and wastes more shells,
    -- so in Joust it loses more than it saves. Medium dodged and Easy did
    -- not, so Easy won 12-4 in 16 games. Medium with dodging off beat plain
    -- Medium 13-3. Easy now dodges, aims wider, leads a sailing boat too
    -- slowly (LEAD_CAP_USE_MEASURED off) and fires less often.
    -- Bench (Free For All Joust, 4 and 6 bots, target 10, winner = side of
    -- the top scorer): Hard beat Medium 8-0, Medium beat Easy 7-1 (and 28-4
    -- in a 32-game run), Hard beat Easy 8-0.
    -- 2026-10-02: Hard dodges a threat on a coin flip (Andrew:
    -- "unpredictability is good"). Hard with dodging off beat Hard with
    -- dodging on 25-7 in 32 games (it fires 36% more), but a dodger wins
    -- more of the close fights. Hard otherwise keeps the values above.
    by_difficulty = {
      hard = {
        BOAT_SHELL_DODGE_CHANCE   = 0.5,
      },
      medium = {
        OUTNUMBERED_DISENGAGE     = false,
        AIM_ERROR_BRADS           = 3,
        FIRE_HOLD_TICKS           = 10,
        REACTION_DELAY_TICKS      = 8,
        TANK_COMBAT_STEADY_TICKS  = 2,
        TANK_COMBAT_AIM_GATE_BRADS = 18,
      },
      easy = {
        OUTNUMBERED_DISENGAGE     = false,
        AIM_ERROR_BRADS           = 10,
        FIRE_HOLD_TICKS           = 35,
        REACTION_DELAY_TICKS      = 20,
        TANK_COMBAT_STEADY_TICKS  = 8,
        TANK_COMBAT_AIM_GATE_BRADS = 24,
        BOAT_SHELL_DODGE          = true,
        LEAD_CAP_USE_MEASURED     = false,
      },
    },
  },
}

-- Focused spike bench presets (2026-11-01 night). The -bot-init [..] text
-- reaches the brain as a key table, so one bot gets ONE preset= and ONE
-- cfg= (a second one with the same key replaces the first). These two carry
-- keel in full, so a variant is one preset plus at most one cfg=:
--   keel_focus      keel + REPAIR_FRIENDLY_FIRE_REJECT_TICKS 50 + every deep
--                   spike rule, spike care, the win shares and utility to
--                   aggro on.
--   keel_focus_raw  keel + REPAIR_FRIENDLY_FIRE_REJECT_TICKS 50 + deep
--                   placement with no rule, no pair, no care, no win shares,
--                   no utility to aggro.
--   keel_focus_loose  keel_focus with easier base and pill rules: team
--                   pills >= 6 (not 8), base lead >= 2 (not 3), ratio 1.25
--                   (not 1.5). The front-at-target part is the same.
--   keel_focus, keel_focus_loose and keel_focus_bench use FOCUS_SPIKE_RULE
--   "cluster" (the per-cluster vote, 2026-11-01).
-- They apply only when named, so play does not change.
do
  local function keel_plus(extra)
    local t = {}
    for k, v in pairs(M.PRESETS.keel) do t[k] = v end
    t.REPAIR_FRIENDLY_FIRE_REJECT_TICKS = 50
    for k, v in pairs(extra) do t[k] = v end
    return t
  end
  M.PRESETS.keel_focus = keel_plus({
    FOCUS_SPIKE_RULE = "cluster",
    FOCUS_SPIKE_ENABLED = true, FOCUS_SPIKE_BASE_RULE = true,
    FOCUS_SPIKE_PILL_RULE = true, FOCUS_SPIKE_PAIR = "solo",
    SPIKE_REPAIR_PRIORITY = true, FOCUS_SPIKE_WIN_SHARES = true,
    FOCUS_SPIKE_UTIL_TO_AGGRO = true, FOCUS_SPIKE_NEUTRAL_AS_ENEMY = true,
    -- 2 minutes: a focused spike trip is long (cross to the cluster, maybe by
    -- a hidden route). The default 1500 (30 s) came from the reposition vote.
    FOCUS_SPIKE_APPROVAL_TTL = 6000,
    FOCUS_SPIKE_TILE_COVERED_RULE = "repick",
    FOCUS_SPIKE_DEFEND_DISCOUNT = 0.30, FOCUS_SPIKE_DEFEND_TICKS = 6000,
    FOCUS_SPIKE_NEUTRAL_PILL_COVER = true,
    FOCUS_SPIKE_ADAPTIVE_SPOT = true,
    FOCUS_SPIKE_ALL_AGGRO = true,
    FOCUS_SPIKE_CARE_BY_RANGE = true,
    FOCUS_SPIKE_STAND_RADIUS = 15, FOCUS_SPIKE_CLOSE_PAYOFF = true,
    FOCUS_SPIKE_MULTI_BOOST = 1.5,
    FOCUS_SPIKE_RESCORE_TICKS = 100, FOCUS_SPIKE_RESCORE_SLICES = 5,
    FOCUS_SPIKE_PLAN_FLAT = true,
    FOCUS_SPIKE_HOME_ABORT_NEAR = 0,   -- 16 tested Nov 2: no gain (bench n6)
    FOCUS_SPIKE_SOLO_CARRIER = false,  -- true tested Nov 2: worse (bench n8)
  })
  M.PRESETS.keel_focus_raw = keel_plus({
    FOCUS_SPIKE_RULE = "count",
    FOCUS_SPIKE_ENABLED = true, FOCUS_SPIKE_BASE_RULE = false,
    FOCUS_SPIKE_PILL_RULE = false, FOCUS_SPIKE_PAIR = "off",
    SPIKE_REPAIR_PRIORITY = false, FOCUS_SPIKE_WIN_SHARES = false,
    FOCUS_SPIKE_UTIL_TO_AGGRO = false, FOCUS_SPIKE_NEUTRAL_AS_ENEMY = false,
  })
  M.PRESETS.keel_focus_loose = keel_plus({
    FOCUS_SPIKE_RULE = "cluster",
    FOCUS_SPIKE_ENABLED = true, FOCUS_SPIKE_BASE_RULE = true,
    FOCUS_SPIKE_PILL_RULE = true, FOCUS_SPIKE_PAIR = "solo",
    SPIKE_REPAIR_PRIORITY = true, FOCUS_SPIKE_WIN_SHARES = true,
    FOCUS_SPIKE_UTIL_TO_AGGRO = true, FOCUS_SPIKE_NEUTRAL_AS_ENEMY = true,
    FOCUS_SPIKE_MIN_PILLS = 6, FOCUS_SPIKE_BASE_LEAD = 2, FOCUS_SPIKE_BASE_RATIO = 1.25,
    FOCUS_SPIKE_APPROVAL_TTL = 6000,
    FOCUS_SPIKE_TILE_COVERED_RULE = "repick",
    FOCUS_SPIKE_DEFEND_DISCOUNT = 0.30, FOCUS_SPIKE_DEFEND_TICKS = 6000,
    FOCUS_SPIKE_NEUTRAL_PILL_COVER = true,
    FOCUS_SPIKE_ADAPTIVE_SPOT = true,
    FOCUS_SPIKE_ALL_AGGRO = true,
    FOCUS_SPIKE_CARE_BY_RANGE = true,
    FOCUS_SPIKE_STAND_RADIUS = 15, FOCUS_SPIKE_CLOSE_PAYOFF = true,
    FOCUS_SPIKE_MULTI_BOOST = 1.5,
    FOCUS_SPIKE_RESCORE_TICKS = 100, FOCUS_SPIKE_RESCORE_SLICES = 5,
    FOCUS_SPIKE_PLAN_FLAT = true,
    FOCUS_SPIKE_HOME_ABORT_NEAR = 0,   -- 16 tested Nov 2: no gain (bench n6)
    FOCUS_SPIKE_SOLO_CARRIER = false,  -- true tested Nov 2: worse (bench n8)
  })
  -- Bench: plain KEEL plus the deny vote (no REPAIR_FRIENDLY_FIRE_REJECT_TICKS
  -- change), so a game plays exactly as preset=keel until the first vote, and
  -- the plain stderr lines on.
  local kb = {}
  for k, v in pairs(M.PRESETS.keel) do kb[k] = v end
  for k, v in pairs(M.PRESETS.keel_focus) do
    if k:sub(1, 12) == "FOCUS_SPIKE_" or k == "SPIKE_REPAIR_PRIORITY" then kb[k] = v end
  end
  kb.FOCUS_SPIKE_RULE = "cluster"
  kb.FOCUS_SPIKE_STDERR_LOG = true
  M.PRESETS.keel_focus_bench = kb
end

-- ── PRESETS.mast (2026-11-14) ─────────────────────────────────────────────
-- MAST = tag 2.2.1 (commit f76366c34), the last real release. With
-- `preset=mast` this one brain plays like the release 2.2.1 bot, so a bench
-- can test one knob against MAST with no old brain:
--   0-1=<brain>[preset=mast],2-3=<brain>[preset=mast cfg=KNOB=VALUE]
-- An entry is here only where the value differs from today's default:
--   * a knob that is in 2.2.1's constants.lua: its 2.2.1 default;
--   * a knob added after 2.2.1: the value that gives the 2.2.1 behaviour
--     (the old behaviour, or off).
-- A sub-value that is read only while its master switch is on is not here
-- when the master is off here (the FOCUS_SPIKE_* values under
-- FOCUS_SPIKE_ENABLED, and CAPTURE_LGM_HUNT_TRACK_TILES and
-- CAPTURE_LGM_HUNT_PICK_NEAREST_PILL under LGM_KILL_IMPROVED; LGM_KILL_FIRE_WU
-- is here at 144, its value before 2026-12-07, so the 140 stays HELM's). So
-- `preset=mast cfg=<master>=true` tests the feature with today's values.
-- RULE: every new behaviour knob adds its MAST value (the 2.2.1 behaviour)
-- here, in the same commit that adds the knob. test_preset_mast.lua checks
-- the 2.2.1 defaults.
M.PRESETS.mast = {
  -- Added after 2.2.1 (2026-12-07, Andrew): 2.2.1 built no blocker pill in
  -- a blitz (BLITZ_BLOCKER_PILL comment).
  BLITZ_BLOCKER_PILL                = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): 2.2.1 offered the quick spot at
  -- once and kept it (BLITZ_SPOT_WAIT_FOR_SCAN comment).
  BLITZ_SPOT_WAIT_FOR_SCAN          = false,
  BLITZ_SPOT_SCAN_REPOSITION        = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): 2.2.1 had no blocker pill, so
  -- no cover rule (BLITZ_COVER_ONLY_AT_STANDOFF comment).
  BLITZ_COVER_ONLY_AT_STANDOFF      = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): 2.2.1 had no blocker pill, so
  -- no blocker spot rule (BLITZ_BLOCKER_SPOT_NO_MOVE comment).
  BLITZ_BLOCKER_SPOT_NO_MOVE        = false,
  -- Added after 2.2.1 (2026-12-08): 2.2.1 had no blocker pill
  -- (BLITZ_BLOCKER_READY_UNSEEN_CMDR comment).
  BLITZ_BLOCKER_READY_UNSEEN_CMDR   = false,
  -- Added after 2.2.1 (2026-12-08): 2.2.1 had no blocker pill
  -- (BLITZ_BLOCKER_QUICK_REPAIR comment).
  BLITZ_BLOCKER_QUICK_REPAIR        = false,
  -- Added after 2.2.1 (2026-12-08): 2.2.1 had no quick repair
  -- (QUICK_REPAIR_OWN_SHELL_EXACT comment).
  QUICK_REPAIR_OWN_SHELL_EXACT      = false,
  -- Added after 2.2.1 (2026-12-08): 2.2.1 stamped with the cached terrain
  -- factor (PILL_DANGER_LIVE_TERRAIN comment).
  PILL_DANGER_LIVE_TERRAIN          = false,
  -- Added after 2.2.1 (2026-12-08): 2.2.1's charge fired through its own
  -- pills (CHARGE_SHOT_PILL_STOP comment).
  CHARGE_SHOT_PILL_STOP             = false,
  -- Added after 2.2.1 (2026-12-08): 2.2.1 had no quick repair
  -- (QUICK_REPAIR_LIVE_ENTRY comment).
  QUICK_REPAIR_LIVE_ENTRY           = false,
  -- Added after 2.2.1 (2026-12-08): 2.2.1 had no quick repair
  -- (QUICK_REPAIR_SHELL_TILE_EXIT comment).
  QUICK_REPAIR_SHELL_TILE_EXIT      = false,
  -- Added after 2.2.1 (2026-12-09): 2.2.1 bid the take_cover floor for a
  -- pick that was not safer (TAKE_COVER_NEED_SAFER_PICK comment).
  TAKE_COVER_NEED_SAFER_PICK        = false,
  -- Added after 2.2.1 (2026-12-09, Andrew): 2.2.1 priced the danger on the
  -- way at 0.6 (TAKE_COVER_PATH_DANGER_W comment).
  TAKE_COVER_PATH_DANGER            = false,
  -- Added after 2.2.1 (2026-12-09): 2.2.1 let a tile in a pill's range win
  -- (TAKE_COVER_OUT_OF_RANGE comment).
  TAKE_COVER_OUT_OF_RANGE           = false,
  -- Added after 2.2.1 (2026-12-10): 2.2.1 picked a cover tile through
  -- lethal pill fire (TAKE_COVER_LETHAL_PATH comment).
  TAKE_COVER_LETHAL_PATH            = false,
  -- Added after 2.2.1 (2026-12-10): 2.2.1 bid the pretend haul floor at any
  -- margin (TAKE_COVER_PRETEND_HAUL_MARGIN comment).
  TAKE_COVER_PRETEND_HAUL_MARGIN    = false,
  -- Added after 2.2.1 (2026-12-11): 2.2.1 could count an ally's shell as an
  -- enemy tank hit (DEFEND_ALARM_ALLY_SHELL_EXEMPT comment).
  DEFEND_ALARM_ALLY_SHELL_EXEMPT    = false,
  -- Added after 2.2.1 (2026-12-11, Andrew): 2.2.1 priced a capture without
  -- the wsim verdict (CAPTURE_FREE_PILL_WSIM comment).
  CAPTURE_FREE_PILL_WSIM            = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): 2.2.1 priced a dead pill's
  -- repair on Manhattan distance (REPAIR_DEAD_COST_EUCLID comment).
  REPAIR_DEAD_COST_EUCLID           = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): 2.2.1 held on lgm_imminent and
  -- had no pill penalty on wait_for_lgm (WAIT_LGM_NO_IMMINENT_HOLD comment).
  WAIT_LGM_NO_IMMINENT_HOLD         = false,
  WAIT_LGM_DANGER_PENALTY           = false,
  WAIT_LGM_WSIM_KILL_REJECT         = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): 2.2.1 re-picked at any
  -- distance (HUMAN_DECOY_REPICK_SELF_GATE comment).
  HUMAN_DECOY_REPICK_SELF_GATE      = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): 2.2.1 blitzed from any spot
  -- (BLITZ_REJECT_NO_SAFE_SPOT comment).
  BLITZ_REJECT_NO_SAFE_SPOT         = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): 2.2.1 never re-checked the
  -- spot on the way and soldiers blitzed from any spot
  -- (BLITZ_SPOT_RECHECK, BLITZ_SOLDIER_SPOT_SAFETY comments).
  BLITZ_SPOT_RECHECK                = false,
  BLITZ_SOLDIER_SPOT_SAFETY         = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): range only for part A
  -- (BLITZ_STANDOFF_SAFETY_LOS comment).
  BLITZ_STANDOFF_SAFETY_LOS         = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): no cost penalty after an unsafe
  -- blitz reject (BLITZ_UNSAFE_PENALTY comment).
  BLITZ_UNSAFE_PENALTY              = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): 2.2.1 spaced 2 tiles from
  -- a human or ally (HUMAN_DECOY_MIN_TILES comment).
  HUMAN_DECOY_MIN_TILES             = 2,
  -- Added after 2.2.1 (2026-12-08, Andrew): 2.2.1 kept blitz spots 2
  -- tiles apart (SQUAD_BLITZ_CLASH_TILES comment).
  SQUAD_BLITZ_CLASH_TILES           = 2,
  -- Added after 2.2.1 (2026-12-08, Andrew): 2.2.1 had no pill take v2
  -- (PT2_STANDOFF_FIRST_BLOCKER comment).
  PT2_STANDOFF_FIRST_BLOCKER        = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): 2.2.1 had no pill take v2
  -- (BLITZ_COMMANDER_JOIN_BLOCKER comment).
  BLITZ_COMMANDER_JOIN_BLOCKER      = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): 2.2.1 had no pill take v2
  -- (PT2_TIE_TANK_ANGLE comment).
  PT2_TIE_TANK_ANGLE                = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): in 2.2.1 a committed soldier
  -- stayed in its solo build substate (BLITZ_SOLDIER_SKIP_SOLO_BUILD).
  BLITZ_SOLDIER_SKIP_SOLO_BUILD     = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): in 2.2.1 an ally's /info extra
  -- evicted its handshake keys (INFO_EXTRA_KEEP_HANDSHAKE comment).
  INFO_EXTRA_KEEP_HANDSHAKE         = false,
  -- Added after 2.2.1 (2026-12-08): in 2.2.1 a soldier stayed committed
  -- after bcc (BLITZ_CANCEL_CLEARS_ACCEPT comment).
  BLITZ_CANCEL_CLEARS_ACCEPT        = false,
  -- Added after 2.2.1 (2026-12-05): 2.2.1 had no pill take v2 chains
  -- (PT2_DBL_NO_CROSS_INFLUENCE comment).
  PT2_DBL_NO_CROSS_INFLUENCE        = false,
  -- Added after 2.2.1 (2026-12-12): 2.2.1 had no pill take v2 chains
  -- (PT2_DBL_CROSS_AT_STANDOFF comment).
  PT2_DBL_CROSS_AT_STANDOFF         = false,
  -- Added after 2.2.1 (2026-12-13): 2.2.1 had no pill take v2 chains
  -- (PT2_DBL_NO_CROSS_BASE_PHASE comment).
  PT2_DBL_NO_CROSS_BASE_PHASE       = false,
  -- Added after 2.2.1 (2026-12-12): 2.2.1 had no pill take v2
  -- (PT2_WALL_OFF_DRIVE_LINE comment).
  PT2_WALL_OFF_DRIVE_LINE           = false,
  -- Added after 2.2.1 (2026-12-12): 2.2.1 picked pool 6 on raw cost
  -- (POOL6_PICK_AFTER_BACKFILL comment).
  POOL6_PICK_AFTER_BACKFILL         = false,
  -- Added after 2.2.1 (2026-12-12): 2.2.1 had no double takes
  -- (PT2_DBL_CLOSE_PENALTY comment).
  PT2_DBL_CLOSE_PENALTY             = false,
  -- Added after 2.2.1 (2026-12-12): crossfire from the pill's square in
  -- 2.2.1 (XFIRE_AT_STANDOFF comment).
  XFIRE_AT_STANDOFF                 = false,
  -- Added after 2.2.1 (2026-12-12): 2.2.1 took the plain best place
  -- score each scan (PLACE_PICK_HOLD comment).
  PLACE_PICK_HOLD                   = false,
  -- Added after 2.2.1 (2026-12-12): 2.2.1 had no send-steer lock
  -- (SEND_STEER_YIELD_SWERVE comment).
  SEND_STEER_YIELD_SWERVE           = false,
  -- Added after 2.2.1 (2026-12-12): 2.2.1 had no send-steer lock
  -- (SEND_STEER_FOLLOW_AHEAD comment).
  SEND_STEER_FOLLOW_AHEAD           = false,
  -- Added after 2.2.1 (2026-12-12): 2.2.1 scored a forest place tile
  -- like grass (PLACE_FOREST_PENALTY comment).
  PLACE_FOREST_PENALTY              = false,
  -- Added after 2.2.1 (2026-12-13): 2.2.1 kept a forest place pick
  -- (PLACE_FOREST_SPIRAL comment).
  PLACE_FOREST_SPIRAL               = false,
  -- Added after 2.2.1 (2026-12-12): 2.2.1 had no pill take v2 chains
  -- (PT2_DBL_CAN_WIN_EXCLUDE comment).
  PT2_DBL_CAN_WIN_EXCLUDE           = false,
  -- Added after 2.2.1 (2026-12-12): 2.2.1 gave the neutral factor only in
  -- our ground (NEUTRAL_FACTOR_ANYWHERE comment).
  NEUTRAL_FACTOR_ANYWHERE           = false,
  -- Added after 2.2.1 (2026-12-09): 2.2.1 gave the double-take discount
  -- with the builder dead (PT2_DBL_NEED_BUILDER comment).
  PT2_DBL_NEED_BUILDER              = false,
  -- Added after 2.2.1 (2026-12-12): 2.2.1 priced a neutral pill pair as
  -- two single takes (NEUTRAL_PAIR_TAKE comment).
  NEUTRAL_PAIR_TAKE                 = false,
  -- Added after 2.2.1 (2026-12-12): 2.2.1 fought a tank inside an enemy
  -- pill's range at any armour (ATTACK_TANK_PILL_LETHAL comment).
  ATTACK_TANK_PILL_LETHAL           = false,
  ATTACK_TANK_PILL_LETHAL_SEEN_RATE = false,
  -- Added after 2.2.1 (2026-12-07): 2.2.1 had no forward bias on farm rows
  -- or the slow-terrain road (BUILDER_FORWARD_BIAS comment).
  BUILDER_FORWARD_BIAS              = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): 2.2.1 walked path_chain as it
  -- was (BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE comment).
  BUILDER_POOL_RETURN_PREDICT_LIVE_ROUTE = false,
  -- Added after 2.2.1 (2026-12-08, Andrew): 2.2.1 priced no chase
  -- (BUILDER_POOL_RETURN_PREDICT_CHASE comment).
  BUILDER_POOL_RETURN_PREDICT_CHASE = false,
  -- Added after 2.2.1 (2026-12-05): 2.2.1 fired the forest shot with no
  -- first-hit test (FOREST_SHOT_FIRST_HIT comment).
  FOREST_SHOT_FIRST_HIT             = false,
  -- In 2.2.1: the 2.2.1 default.
  CAPACITY_KILLED_AVOID             = 200,
  CAPACITY_KILLED_CUT               = 3,
  CAPTURE_LGM_HUNT_FIRE_WU          = 100,
  REPAIR_FRIENDLY_FIRE_REJECT_TICKS = 400,
  -- Added after 2.2.1: the 2.2.1 behaviour.
  ATK_REPRICE_EVENTS                = false,
  ATTACK_BASE_COMMIT_AFTER_FIRST_SHOT = false,
  ATTACK_BASE_LANE_FRIENDLY_PILL    = false,
  BLITZ_SETUP_16DIR                 = false,
  BLOCKER_MIN_LANE_BRAD             = 0,
  BUILDER_CERTAIN_DEATH_REWIND_MAX  = 1,
  BUILDER_FREE_COMBAT_GOALS         = false,
  BUILDER_HOLD_UNDER_PILL_FIRE      = false,
  BUILDER_SEND_STEER_PATHS          = 0,
  BUILDER_SEND_STEER_MARGIN_TANK    = false,  -- 2.2.1 had no send steer or its margin
  BUILDER_SEND_STEER_MARGIN_LAG     = false,  -- 2.2.1 had no send margin
  PILL_SHOT_PRED_FIRE_SQUARE        = false,  -- 2.2.1 had no pill shot prediction
  BUILDER_SEND_MARGIN_EXACT         = false,  -- 2.2.1 had no send margin
  BUILDER_SIM_TANK_MOVE             = false,  -- 2.2.1 had no send sim
  BUILDER_OUT_DODGE                 = false,  -- 2.2.1 had no builder-out dodge
  BUILDER_OUT_DODGE_PLAN_FALLBACK   = false,  -- 2.2.1 had no builder-out dodge
  LGM_DISPATCH_KEEP_SEEN            = false,  -- 2026-12-12: 2.2.1 cleared the dispatch record 1 + D thinks after the order
  BUILDER_SIM_STUCK_BLESS           = false,  -- 2026-12-12: 2.2.1 had no builder-out walk-home sim
  BUILDER_OUT_DODGE_SHIELD_HOLD     = false,  -- 2026-12-12: 2.2.1 had no builder-out dodge
  BUILDER_OUT_RESIM_HORIZON         = 250,
  BUILDER_SEND_NAV_LOCK_GUARD       = false,
  ATTACK_PP_HOLD_SAFE_SPOT          = false,
  BUILDER_LEASH_EUCLID              = false,  -- Manhattan leash, as in 2.2.1
  BUILDER_NO_IDLE_FARM_UNDER_FIRE   = false,
  CAPTURE_KEEP_BUILDER              = false,  -- 2026-12-13 Andrew: 2.2.1 sent harvests and cleanup roads next to a dead pill on capture_pill
  BUILDER_REPAIR_CLAIM_SHARE        = false,
  BUILDER_SEND_CERTAIN_DEATH_ONLY   = false,
  CAPACITY_KILL_CUT_FLOOR           = 0,      -- a kill cut can go to tier 1
  CAPACITY_KILL_STREAK_N            = 1,      -- every kill cuts tiers (2.2.1)
  CAPACITY_HOST_TIER                = false,  -- each bot picks its own tier (2.2.1)
  CAPACITY_RAISE_HOLD_S             = 0,      -- no hold after a drop (2.2.1)
  CAPACITY_DROP_HOLD_S              = 0,      -- no hold after a raise (2.2.1)
  CAPACITY_DROP_CHEAPER_ONLY        = false,  -- a drop need not be cheaper (2.2.1)
  CAPTURE_PILL_BUILDER_FREE         = false,
  BUILDER_POOL_PLACE_NODISPATCH_IDLE = false,  -- 2026-12-14: 2.2.1 denied every pool job as mode_owned (place_pill_strategic)
  CAPTURE_OWN_DEAD_NO_INTERCEPT     = false,  -- 2026-12-14: 2.2.1 added the intercept term to our own dead pill
  DEFEND_DEAD_PILL                  = false,  -- 2026-12-14: 2.2.1 rejected defend_pill on a dead pill
  DEFEND_DEAD_SUPPORT               = false,  -- 2026-12-14: 2.2.1 had no dead-pill support pill / heat
  DEFEND_SWEEP_HEAT                 = false,  -- 2026-12-14: 2.2.1 had no sweep heat
  CHARGE_LEEWAY                     = false,
  CLEAR_TURN_TAP_PROGRESS           = false,
  FIRE_BLOCK_FRIENDLY_BUILDER       = false,
  FOCUS_SPIKE_ENABLED               = false,
  GC_MODE                           = "auto",
  KILL_PICKUP_LETHAL_EXIT           = false,
  CAPTURE_ROUTE_LONG_PRICE          = false,  -- 2026-12-10: 2.2.1 never probed past CAPTURE_ROUTE_MAX_TILES
  KILL_PICKUP_CLAIM_CHAIN           = false,  -- 2.2.1 claimed one pill only
  KILL_HARDLINE_RECHECK             = false,
  KILL_PICKUP_LETHAL_REPLAN         = false,
  LGM_DEST_AIM                      = false,
  LGM_DEST_HOLD_FIRE                = false,
  LGM_DEST_INTERCEPT                = false,
  LGM_DEST_LIVE_PILLS               = false,
  LGM_DEST_PASS_THROUGH             = false,
  LGM_KILL_IMPROVED                 = false,
  LGM_WALLED_KILL                   = false,
  LGM_SEA_KILL                      = false,  -- 2026-12-13: 2.2.1 waited for a builder on deep sea
  LGM_NEARBY_NEEDS_OUT              = false,  -- 2026-12-13: 2.2.1 stopped the boat on a stale nearby flag
  LGM_RESCUE_ROUND_OWN_PILL         = false,  -- 2026-12-13: 2.2.1 pushed at our own pill between it and the builder
  TANK_COMBAT_CLOSE_NO_PARK         = false,  -- 2026-12-13: 2.2.1 parked on a standoff out of engage range
  ATTACK_BASE_MIN_SHELLS_GATE       = false,  -- 2026-12-13: 2.2.1 started base takes with any shells
  PLACE_DEAD_PILL_SPOTS             = false,  -- 2026-12-13: 2.2.1 never scanned squares by a dead pill
  PLACE_FEW_CHOICES_DRIVE_CLOSER    = false,  -- 2026-12-13: 2.2.1 sent the builder up to 15 tiles from a few-choice scan
  PLACE_FRONT_NEAR_CHEB             = false,  -- 2026-12-13: 2.2.1 needed a front placement tile on the band
  LIVE_PHYSICS_WALL                 = false,  -- 2.2.1 had no WALL group
  NEUTRAL_PILL_OWN_GROUND_FACTOR    = 1.0,
  PF_REROUTE_KEEP_FRAC              = 0,
  PF_REROUTE_KEEP_MARGIN            = 0,
  PF_START_HEADING                  = false,
  PILL_COVER_BY_HEALTH              = false,
  PLACE_FRONT_NEED_TARGET           = false,
  POOL6_PICK_WITH_FACTORS           = false,
  PT2_AIM_NUDGE                     = false,
  PILLTAKE_V2_EVALUATOR             = false,  -- 2.2.1 had no pill take v2
  PT2_CHAINS                        = false,  -- 2.2.1 had no pill take v2
  PT2_LINK_COVERS_PREV              = false,
  PT2_LINK_CLEAR_FRONT              = false,  -- 2.2.1 had no pill take v2
  PT2_PREFER_EXISTING_COVER         = false,  -- 2.2.1 had no pill take v2
  PT2_REUSE_EXISTING_BLOCKERS       = false,  -- 2.2.1 had no pill take v2
  PT2_LOW_ARMOUR_COVER              = false,  -- 2.2.1 had no pill take v2
  PT2_CHAINS_ONLY                   = false,  -- 2.2.1 had no pill take v2
  PT2_AIM_POINTS                    = 5,      -- 2.2.1 had no pill take v2
  PT2_AIM_AVOID_CHAIN_NEIGHBOUR     = false,  -- 2.2.1 had no pill take v2
  PT2_FARTHEST_RING                 = false,  -- 2.2.1 had no pill take v2
  PT2_FAVOR_BLOCKER_PLACE           = false,  -- 2.2.1 had no pill take v2
  PT2_START_WHILE_BUILDING          = false,  -- 2.2.1 had no pill take v2
  PT2_START_ANGER_RISE              = false,  -- 2.2.1 counted round(anger / bump) hits
  PT2_EXTRA_COVER_WALLS             = 0,      -- 2.2.1 had no pill take v2
  PT2_EXTRA_COVER_SKIP_PILL_LINE    = false,  -- 2.2.1 had no pill take v2
  PT2_QUICK_SIDE_FIRST              = false,  -- 2.2.1 had no pill take v2
  PT2_MIRROR_SAFE_TIE               = false,  -- 2.2.1 had no pill take v2
  PT2_LEEWAY                        = false,
  PT2_OWN_PILL_BONUS                = false,
  PT2_TRAVEL_BAND_TICKS             = 0,
  PT2_FINISH_NO_COVER_MAX_ANGER     = -1,
  PT2_FAST_SETUP                    = false,
  PT2_FAST_SETUP_UNDO_FRESH         = false,  -- 2.2.1 had no fast setup
  PT2_FAST_SETUP_BLOCKED_REPLAN     = false,  -- 2.2.1 had no fast setup
  PT2_FAST_SETUP_BODY_FIT           = false,  -- 2.2.1 had no fast setup
  PT2_FAST_SETUP_BUILDER_SAFE       = false,  -- 2.2.1 had no fast setup
  SHOT_TRACK_OWN_SHELLS_ONLY        = false,
  PF_DANGER_INITIAL_LOAD            = false,  -- 2.2.1 copied danger only on rebuild
  PT2_HAUL_KEEP_TAKE                = false,  -- 2.2.1 had no pill take v2
  PT2_BLOCKER_MARK                  = false,  -- 2.2.1 marked the attack_pill scan only
  PT2_REPAIR_BLOCKER_FIRST          = false,  -- 2.2.1 repaired a take blocker after the kill only
  PT2_REPAIR_NO_PACE                = false,  -- 2.2.1 paced the tank for every build trip
  PT2_REPAIR_COVER_FULL             = false,  -- 2.2.1 counted a pill's cover at its health now
  HAUL_KEEP_LGM_KILL                = false,  -- 2.2.1 hauled on pill stamp / tank range
  PT2_DOUBLE_TAKE_DISCOUNT          = false,  -- 2.2.1 had no pill take v2
  PT2_DBL_SPLIT                     = false,  -- 2.2.1 had no pill take v2
  PT2_DBL_PART_LEAVE_REST           = false,  -- 2.2.1 had no pill take v2
  PT2_DBL_KILL_SAMPLE               = false,  -- 2.2.1 had no pill take v2
  PT2_SLICE_BY_TIME                 = false,  -- 2.2.1 had no pill take v2
  PT2_SLICE_MARGIN_MS               = 0,      -- 2.2.1 had no pill take v2
  PT2_SLICE_MARGIN_MAX_MS           = 0,      -- 2.2.1 had no pill take v2
  PT2_SLICE_MARGIN_DECAY_MS         = 0,      -- 2.2.1 had no pill take v2
  PT2_SLICE_MIN_FREE_MS             = 0,      -- 2.2.1 had no pill take v2
  PT2_REST_HI_DECAY                 = 0,      -- 2.2.1 had no pill take v2
  PT2_SPLIT_HEALTH_REFRESH          = false,  -- 2.2.1 had no pill take v2
  PT2_SPLIT_DROP_NO_GIVEUP          = false,  -- 2.2.1 had no pill take v2
  PT2_SPLIT_FIRST                   = false,  -- 2.2.1 had no pill take v2
  PT2_SLICE_REAL_DEADLINE           = false,  -- 2.2.1 had no pill take v2
  PT2_SPLIT_STATE_DROP              = false,  -- 2.2.1 had no pill take v2
  PT2_REST_TAIL                     = false,  -- 2.2.1 had no pill take v2
  PT2_GAP_SAMPLE_EVERY              = 0,      -- 2.2.1 had no pill take v2 (log only)
  SHIELD_SCAN_SLICED                = false,  -- 2.2.1 had no pill take v2
  PT2_KILL_STRIDE2                  = false,  -- 2.2.1 had no pill take v2
  PT2_SPLIT_FULL_VIZ                = true,   -- 2.2.1 had no pill take v2
  PT2_DBL_PUMP_AT_END               = false,  -- 2.2.1 had no pill take v2
  PT2_TIER_STRIDE                   = false,  -- 2.2.1 had no pill take v2
  PLACE_R_FLAT                      = false,  -- 2.2.1 place_r: 12 at tier 10, down to 2 at tier 1
  PT2_DBL_CAN_WIN                   = false,  -- 2.2.1 had no pill take v2
  PT2_DBL_CAN_WIN_FACTORS           = false,  -- 2.2.1 had no pill take v2
  PT2_LIVE_SHELL                    = false,  -- 2.2.1 had no pill take v2
  SHOT_SIM_ENGINE_EXACT             = false,  -- 2.2.1 shot sim: atan2 pill angle, 128 box
  PT2_TANKSHOT_BLOCKERS             = false,  -- 2.2.1 had no pill take v2
  PT2_ANGLE_STEP_DEG                = 2,      -- 2.2.1 had no pill take v2
  WARMUP_IGNORE_EVAL_IV             = false,  -- 2.2.1: eval_iv throttle in warm-up too
  WARMUP_KEEP_QUEUE                 = false,  -- 2.2.1: every replan rebuilt the queue
  HUMAN_PILL_YIELD                  = false,  -- 2.2.1 had no human pill claim
  REPAIR_BOOST                      = false,  -- 2.2.1 had no repair boost
  DEFEND_BOOST                      = false,  -- 2.2.1 had no defend boost
  APPROACH_SKIP_RUNUP_ON_LANE       = false,  -- 2.2.1 drove back to the run-up point
  APPROACH_AVOID_BLOCKED_TILE       = false,  -- 2.2.1: the approach point could sit on a pill / wall square
  APPROACH_SKIP_RUNUP_SHIELD_CHECK  = false,  -- 2.2.1 had no run-up skip
  LGM_STRANDED_BLESS_DISPATCH       = false,  -- 2.2.1 had no bless in the stranded walk
  LGM_STRANDED_RECHECK              = false,  -- 2.2.1 kept the stranded flag until home
  LGM_FROZEN_FETCH                  = false,  -- 2.2.1 waited for a builder who never moved
  PLACE_ALLY_PENDING_AS_PILL        = false,  -- 2.2.1 did not count an ally's pending pill
  PLACE_YIELD_TO_CLOSER_ALLY        = false,  -- 2.2.1 did not mark down tiles a closer ally would take
  PT2_CHAIN_CLAIM                   = false,  -- 2.2.1 had no pill take v2
  PT2_C_EVAL                        = false,  -- 2.2.1 had no pill take v2
  PT2_C_STANDABLE                   = false,  -- 2.2.1 had no pill take v2
  PT2_AFTER_SCAN_SPLIT              = false,  -- 2.2.1 had no pill take v2
  IMMINENT_CAPTURE_MAX_TILES        = 0,      -- 2.2.1: no distance limit on the imminent pill floor
  PT2_SPLIT_ONE_PART_PER_TICK       = false,  -- 2.2.1 had no pill take v2
  PT2_V2_SPLIT                      = false,  -- 2.2.1 had no pill take v2
  PT2_V2_C                          = false,  -- 2.2.1 had no pill take v2
  PT2_EVALUATOR                     = "old",  -- 2.2.1 had no pill take v2
  PT2_EVAL_BY_TIER                  = false,  -- 2.2.1 had no pill take v2
  WSIM_DRIVE_WHILE_SLIDING          = false,  -- 2.2.1 world sim: no driving while pushed
  WSIM_HIT_FULL_DIST                = 0,      -- 2.2.1 world sim: 1 - d/range discount
  WSIM_HIT_FAR_FRAC                 = 0,
  WSIM_CAPTURE_EXIT_MAX             = 0,      -- 2.2.1 world sim: capture sim with no exit leg
  LGM_AIM_KEYS_IN_FLIGHT            = false,  -- 2.2.1 kill-LGM aim: keys act at once
  LGM_AIM_DELAY_EST                 = false,
  LGM_AIM_LAUNCH_POSE               = false,  -- 2.2.1 fire check: snapshot sight
  LGM_AIM_TURN_RULE                 = false,
  LGM_AIM_SEARCH_MOVE               = false,
  LGM_AIM_SIGHT_TAP                 = false,
  LGM_AIM_DELAY_CONFIRM             = false,  -- 2.2.1 had no delay measure
  LGM_AIM_DELAY_BEST_RATE           = false,  -- 2.2.1 had no delay measure
  LGM_TELEPORT_REPEAT_VIEW          = false,  -- 2.2.1: any 32 wu jump resets the velocity
  LGM_AIM_LEAD_CONVERGE             = false,  -- 2.2.1: two-pass lead, only lengthens
  LGM_SHELL_MODEL_RULES             = false,  -- 2.2.1: shell bursts at 128 * sight
  LGM_FIRE_LOS_STRICT               = false,  -- 2.2.1: line check stops at the man's tile
  LGM_LEAD_STOP_RETURN              = false,  -- 2.2.1: no stop-and-return lead
  LGM_AIM_LEAD_AT_LAUNCH_SL         = false,  -- 2.2.1: lead for the lead sight's flight
  LGM_AIM_TERRAIN_SPEED             = false,  -- 2.2.1: measured man velocity
  LGM_FIRE_RETURN_HOLD              = false,  -- 2.2.1: no hold on a returning man
  LGM_OWNER_BY_IDNUM                = false,  -- 2.2.1: owner = nearest tank at first sighting
  LGM_AIM_RETURN_PURSUIT            = false,  -- 2.2.1: linear lead for a man walking home
  LGM_AIM_PURSUIT_TURN_BLEND        = false,  -- 2.2.1: no pursuit, so no blend
  LGM_KILL_FIRE_WU                  = 144,    -- before 2026-12-07 (read only with LGM_KILL_IMPROVED)
  DRIVEBY_REQUIRE_REACH             = false,  -- 2.2.1: drive-by tank shots at any sight
  DRIVEBY_YIELD_LGM_KILL            = false,  -- 2.2.1: drive-by shots with a man in range
  SHELL_MODEL_RULES_ALL             = false,  -- 2.2.1: other shell sites at 128 * sight
  SHIELD_SCAN_PENDING_SURVIVES_V2   = false,  -- 2.2.1 had no pill take v2
  PT2_V2_FIRST                      = false,  -- 2.2.1 had no pill take v2
  BLITZ_NO_DOUBLE_TAKE              = false,  -- 2.2.1 had no double takes
  QUICK_REPAIR_SKIP_OWN_FIRE        = false,  -- 2.2.1 had no quick repair
  QUICK_REPAIR_TANK_CLEAR_TICKS     = 0,      -- 2.2.1 had no quick repair
  QUICK_REPAIR_TANK_CLEAR_DEAD_PILL = false,  -- 2.2.1 had no quick repair
  SWERVE_AVOID_REPAIR_SIDE          = false,  -- 2.2.1: the cover pick always
  QUICK_REPAIR_WAIT_ALL_PILLS       = false,  -- 2.2.1 had no quick repair
  QUICK_REPAIR_DEATH_TICK_SHOT      = false,  -- 2.2.1 had no quick repair
  QUICK_REPAIR_KILL_SLOP_TICKS      = 0,      -- 2.2.1 had no quick repair
  QUICK_REPAIR_LAG_AWARE            = false,  -- 2.2.1 had no quick repair
  PT2_START_BUILDER_SAFE            = false,  -- 2.2.1 had no pill take v2
  POST_KILL_WAIT_TICKS              = 15,
  CARRY_APPROACH_MIN_ARMOUR_ONE     = 30,
  CARRY_APPROACH_MIN_ARMOUR_MANY    = 30,
  CARRY_APPROACH_GOAL_REJECT        = false,
  PT2_FINISH_SWERVE_TURN_TICKS      = 0,
  PT2_FINISH_CAPTURE_LOCK           = false,
  DEFEND_ALARM_CLOSE_INTERRUPT      = false,
  DEFEND_ALARM_CLOSE_TOTAL_MULT     = 1.0,
  DEFEND_ALARM_CLOSE_BY_STATE       = false,  -- 2.2.1: too_close at MIN_DIST whatever the goal
  DEFEND_ALARM_ARRIVE_HOLD_TICKS    = 0,      -- 2.2.1 had no arrive hold
  DEFEND_ALARM_MIN_HOLD             = 0,      -- 2.2.1: the alarm went off the tick a condition failed
  DEFEND_ALARM_THREAT_TILES         = 0,      -- 2026-12-10: 2.2.1 had no threat hold on an arrived alarm
  DEFEND_STAY_SPOT                  = false,  -- 2026-12-10: 2.2.1 drove to the pill square
  DEFEND_STAY_ROAM_RADIUS           = 12,     -- unused: DEFEND_STAY_SPOT off
  DEFEND_ALARM_HEAT                 = false,
  DEFEND_ALARM_MIN_DIST             = 9,      -- 2.2.1 dropped the alarm inside 9 tiles
  DEFEND_ALARM_LGM                  = false,  -- 2.2.1: only a hostile tank raises the alarm
  GET_PILL_BLOCKERS                 = false,  -- 2.2.1 fetched no pill for a take (experiment)
  GPB_RANGE_TANK_OR_TARGET          = false,  -- 2.2.1 fetched no pill for a take
  GPB_SOLO_BLITZ                    = false,  -- 2.2.1 fetched no pill for a take
  GPB_TEAM_CAP                      = false,  -- 2.2.1 had no blocker cap; held pills counted as utility
  GPB_REFUEL_FIRST                  = false,  -- 2.2.1 fetched no pill for a take
  GPB_TWO_WITH_REFUEL               = false,  -- 2.2.1 fetched no pill for a take
  REPOS_NO_INTERRUPT_REFUEL         = false,  -- 2.2.1: a reposition bid could end a refuel at any shell count
  REPOS_DEAD_PILL_PICKUP            = false,  -- 2.2.1: 0 shells dropped a reposition; the dead pill stayed
  REPOSITION_HANDOFF_ON_DEFEND      = false,  -- 2.2.1: a flat-LOCK reposition beat a defend alarm
  PILL_WAR_REAL                     = false,  -- 2.2.1: any neutral pill near our pill made a pill war
  PILL_WAR_BY_NEED                  = false,  -- 2.2.1: the war zone was the first pill pair in table order
  PLACE_DEFENSE_NEED_RADIUS         = 8,      -- 2.2.1: sc2 counted friendly pills within 8 (STRATEGIC_PLACE_DEFENSE_RADIUS)
  PILL_WAR_NEAR_TANK                = false,  -- 2.2.1: the war zone pick ignored the distance to our tank
  PILL_WAR_SUPPORT_RADIUS           = 8,      -- 2.2.1: war zone support counted friendly pills within PILL_FIRE_RANGE 8
  REPO_APPROVAL_SWITCH              = false,  -- 2.2.1: a held approval blocked the vote for a newly won bid
  REPOSITION_DOUBLE                 = false,  -- 2.2.1 moved one pill per vote
  LONG_BUILD_TERMS                  = false,  -- 2.2.1 had no enm/fcov/sea placement terms
  PLACE_SUPPORT_TERMS               = false,  -- 2.2.1 had no dead-cover/forest-pocket placement terms
  PLACE_DEEP_SEA_PENALTY            = false,  -- 2.2.1 had no deep-sea proximity placement term
  PLACE_DEEP_SEA_REJECT             = false,  -- 2.2.1 never rejected a square for nearby deep sea
  PLACE_ALARM_SUPPORT               = false,  -- 2.2.1 placement ignored a defend alarm
  DEFEND_WD_COUNT_BY_TARGET         = false,  -- 2.2.1 well-defended matched defend/repair claims by mx/my only
  DEFEND_ALARM_UNCOVERED_NO_HYST    = false,  -- 2.2.1: an alarm nobody answered still paid switch + commitment
  DEFEND_ALARM_V2                   = false,  -- 2.2.1: alarm needed a tank within 11 + a hit / build trigger
  PLACE_STRATEGIC_V2                = false,  -- 2.2.1: placement scan had no weak-pill focus list
  CAPTURE_BASE_COMMIT_AFTER_SHOT    = false,  -- 2.2.1: the capture bonus held for the whole drive to any base
  KILL_ME_WAIT_STICKY               = false,  -- 2.2.1: a moved kill_me_wait tile paid switch + commitment + history
  REFUEL_RECHARGED_FLOOR            = false,  -- 2.2.1: an on-pad refuel with armour not low could fall to ~4
  STANDOFF_DRIVE_PILLS              = false,  -- 2.2.1: a pill on the setup-to-standoff drive line did not block it
  CHARGE_BLOCKED_REPLAN             = false,  -- 2.2.1: a charge stuck on a blocker waited for STUCK_FLEE
  PLACE_COVERAGE_DRIVE_CLOSER       = false,  -- 2.2.1 sent the builder up to 15 tiles to a covered spot
  WSIM_PLACE_SEND_POINT             = false,  -- 2026-12-10: 2.2.1's place wsim drove onto the drop square
  ALARM_SUPPORT_PLACE               = false,  -- 2026-12-10: 2.2.1 had no alarm support placement
  PLACE_EVAL_AS_IF_BUILDER          = false,  -- 2026-12-13 Andrew: 2.2.1 scanned for a place only with the builder in the tank
  ALARM_SUPPORT_ANY_TYPE            = false,  -- 2026-12-13 Andrew: 2.2.1 had no alarm support placement
  ATTACK_TANK_CLOSE_ANY_SHELLS      = false,  -- 2.2.1 rejected attack_tank below 10 shells at any range
  ATTACK_TANK_ALARM_ANY_SHELLS      = false,  -- 2026-12-14 Andrew: 2.2.1 rejected attack_tank below 10 shells at any range
  COMMIT_RELEASE_ON_DONE            = false,  -- 2.2.1 kept the full commitment on a stocked refuel
  TAKE_COVER_HAUL_SETUP_NO_HYST     = false,
  TAKE_COVER_CALM_LEVELS            = false,  -- 2.2.1 calm gate: far ring in full, need 8, no carry/builder/shell levels
  QUICK_REPAIR_ON_TAKE             = false,
  QUICK_REPAIR_PREDICT_SHOTS        = false,
  REFUEL_NOT_LOW_MULT               = 1.0,
  REPAIR_GIVE_WAY                   = false,
  REPAIR_LOW_DMG_MULT_MAX           = 1.0,
  REPAIR_STANDOFF_ENABLED           = false,
  REPLAN_OFFSET_MODE                = "random",
  SHOOT_PILL_ABORT_FIX              = false,  -- 2026-12-06 bug fix, 2.2.1 counted the old way
  SHOT_PATH_SKIP_DEAD_PILLS         = false,
  SPIKE_PEN_SKIP_MAX_SHOTS          = 0,
  SPIKE_REPAIR_PRIORITY             = false,
  STEER_CAPTURE_TURN_CIRCLE_CAP     = false,
  STEER_TURN_CAP_NEXT_SQUARE        = false,
  INF_SKIP                          = false,  -- 2.2.1 built the influence grid every think
  LGM_BLAST_SHAPE                   = 0,      -- 2.2.1 had no blast shape rule (#691)
  PP_FRONT_C                        = false,  -- 2.2.1 ran the front tests in Lua
  RESCUE_WAIT_NEAR_CAPTURE_TILES    = 0,      -- 2.2.1: a near capture never held off the builder rescue
  HAUL_ONE_PILL_BRAVE               = false,  -- 2.2.1: 1 pill aboard hauled on any pill stamp
  HAUL_SHELL_SPLIT                  = false,  -- 2.2.1 had one haul shell rule, 1 pill + builder in tank = level 0
  HAUL_SPLIT_AIM_HOLD_EARLIER       = false,  -- 2.2.1: a take in aim was always past the point of no return
  HAUL_AVOID_COVER                  = false,  -- 2.2.1: hauling with no builder took any goal; flee to the cheapest base
  HAUL_FLEE_REFUEL_STICKY           = false,  -- 2.2.1: the haul flee did not keep the refuel base
  REPAIR_SPLIT_TOPUP_MIN_ALWAYS     = false,  -- 2.2.1: the repair split handed small topups to a pool with no row
  REFUEL_BASE_STICK_MARGIN          = 0,      -- 2.2.1: the refuel base choice kept no current base; the cheapest won
  REPOSITION_REQUIRE_BACK_SURPLUS   = false,  -- 2.2.1: any back pill could be the reposition pick with no back surplus
  REPOSITION_UNIQUE_COVER           = false,  -- 2.2.1: reposition base guard counted every covered base; N/S/E/W only
  REPOSITION_FRONT_ISOLATED         = false,  -- 2.2.1: no front pill could be the reposition pick
  HAUL_LOW_TREES_NO_ENGAGE          = false,  -- 2.2.1: carry with < 4 trees could engage a close tank
  HAUL_FLEE_HOLD_TICKS              = 0,      -- 2.2.1: the haul flee was injected only while its trigger held
  KILL_LGM_STUCK                    = false,  -- 2.2.1: kill_lgm had no stuck drop
  HAUL_STUCK_UNDER_FIRE             = false,  -- 2.2.1: still + shot with pills aboard did not haul
  KILL_LGM_LOS_BASES                = false,  -- 2.2.1: kill_lgm's LOS test ignored bases
  BUILDER_ENEMY_TANK_KEEPOUT        = false,  -- 2.2.1 sent the builder with an enemy tank by his target
  BUILDER_TRIP_LIMIT                = false,  -- 2026-12-07 Andrew: 2.2.1 had no trip limit near an enemy tank
  BUILDER_TRIP_ALL_ENEMIES          = false,  -- 2026-12-08 Andrew: the trip limit used only the enemy nearest the walk
  BUILDER_TRIP_RACE                 = false,  -- 2026-12-10 Andrew: 2.2.1 had no enemy race for a builder trip
  BUILDER_TRIP_RACE_FAST            = false,  -- 2026-12-10 Andrew: 2.2.1 had no enemy race for a builder trip
  BUILDER_TRIP_RACE_REACH           = false,  -- 2026-12-10 Andrew: 2.2.1 had no enemy race for a builder trip
  TRIP_RACE_REACH_TIME_ORDER        = false,  -- 2.2.1 had no enemy race for a builder trip
  TRIP_RACE_OWNER_AGREE             = false,  -- 2.2.1 had no enemy race for a builder trip
  BUILDER_TRIP_RACE_MEMORY          = false,  -- 2026-12-13 Andrew: 2.2.1 had no enemy race for a builder trip
  FAST_APPROACH_TURN_FIRST          = false,  -- 2026-12-13 Andrew: 2.2.1 held KEY_FASTER while the fast approach turned
  BUILDER_DEAD_REBUILD_NO_BASE_RESERVE = false,  -- 2.2.1: the base tree reserve blocked a dead-pill rebuild
  BUILDER_PILL_REPAIR_NO_TREE_RESERVE = false,  -- 2.2.1: the tree reserve could refuse a pill repair
  PT2_AIM_COOL_BY_BLOCKERS          = false,  -- 2.2.1: blockers never cut the anger cool-down wait
  SHIELD_SLOT_FIXES                 = false,  -- 2.2.1: a base square could be a shield slot
  BASE_SHIELD_REFUEL_KIND_FIX       = false,  -- 2.2.1 never built the proactive base shield wall
  BASE_SHIELD_ANY_GOAL              = false,  -- 2.2.1: no base shield for flee_to_base or another base's refuel
  BASE_SHIELD_CLOSE_PILL            = false,  -- 2.2.1: no base shield against a pill closer than 3, or firing from 3
  BASE_SHIELD_CLOSE_PARK            = false,  -- 2.2.1: no part-cover wall and park point for a close pill
  BASE_SHIELD_SUSTAIN               = false,  -- 2.2.1: no half-wall repair and no tree harvest for the base shield
  BASE_SHIELD_V2_PLAN               = false,  -- 2026-12-06: 2.2.1 had no park-first one-wall plan
  BASE_SHIELD_V2_SCHED              = false,  -- 2026-12-06: 2.2.1 had no builder shell-gap schedule
  BSV2_WATER_WALL                   = false,  -- 2026-12-11: 2.2.1 built no base shield wall on river or swamp
  BASE_SHIELD_V2_STAY               = false,  -- 2026-12-06: 2.2.1 had no stay/leave verdict or hold fire
  BASE_SHIELD_PILL_AT_PAD           = false,  -- 2026-12-10: 2.2.1 read the shield pill from the tank-range list
  PILL_THREATS_EUCLID               = false,  -- 2026-12-11: 2.2.1 measured pill_threats with Manhattan distance
  RANGE_EUCLID                      = false,  -- 2026-12-11: 2.2.1 measured ranges with Manhattan distance
  BASE_SHIELD_PICK_ORDER            = false,  -- 2026-12-11: 2.2.1 had no ranked fallback base shield wall
  REFUEL_FIRE_FALLBACK              = false,  -- 2026-12-11: 2.2.1 had no refuel abort or re-pick under pill fire
  REFUEL_CARRY_SAFE_BASE            = false,  -- 2026-12-11: 2.2.1 picked a carrying refuel base on cost alone
  BSV2_REPAIR_ONE_LEFT              = false,  -- 2026-12-11: 2.2.1 had no base shield repair (v2 off)
  REFUEL_ANGRY_PILL_MOVE            = false,  -- 2026-12-11: 2.2.1 had no base shield, so no angry-pill move
  BUILDER_STEER_NO_DEST_SQUARE      = false,  -- 2026-12-11: 2.2.1 had no send steer
  BSV2_LEAVE_DROP_GOAL              = false,  -- 2026-12-11: 2.2.1 had no base shield leave
  BSV2_REPAIR_AT_ONCE               = false,  -- 2026-12-11: 2.2.1 had no base shield repair (v2 off)
  BSV2_NO_REACH_LIMIT               = false,  -- 2026-12-11: 2.2.1 had no base shield, so no no_reach wait
  PT2_SPLIT_FREEZE_FIX              = false,  -- 2026-12-12: 2.2.1 had no pill take v2
  PAD_LEAVE_SURVIVE_TURN            = false,  -- 2026-12-11: 2.2.1 had no base shield leave, so no exit-hit check
  REFUEL_FIRE_PAD_TIE               = false,  -- 2026-12-11: 2.2.1 had no refuel abort under pill fire, so no pad-hit tie
  REFUEL_REJECT_UNSHIELDABLE        = false,  -- 2026-12-11: 2.2.1 refuelled on a pad a pill shoots that no blocker could cover
  REFUEL_SHIELDED_PRICE             = false,  -- 2026-12-12: 2.2.1 had no base shield, so no shielded refuel price
  REPOS_APPROVAL_RESUME             = false,  -- 2026-12-12: 2.2.1 started the swap cooldown on any interrupt
  INF_GHOST_STAMP                   = false,  -- 2026-12-12: 2.2.1 dropped a picked-up pill's influence at once
  INF_GHOST_YIELD                   = false,  -- 2026-12-12: 2.2.1 had no ghost to end
  BUILD_OFF_ALLY_FIRE_LINE          = false,  -- 2026-12-12: 2.2.1 built on a human ally's fire lane
  BSV2_SHOVE_PARK_REF               = false,  -- 2026-12-11: 2.2.1 had no base shield harvest or verdict
  BASE_SHIELD_HIT_ON_LINE           = false,  -- 2026-12-11: 2.2.1 put the on-hit base shield wall at the pill's angle
  PAD_EXIT_AWAY                     = false,  -- 2026-12-11: 2.2.1 had no base shield leave, so no pad exit steer
  BSV2_OTHER_SHELLS                 = false,  -- 2026-12-11: 2.2.1 had no base shield hit count
  BSV2_EXPOSED_REBUILD_FIT          = false,  -- 2026-12-11: 2.2.1 had no base shield stay verdict
  BSV2_PARK_BODY_FIT                = false,  -- 2026-12-11: 2.2.1 had no base shield park point
  BASE_SHIELD_NOFOREST_REJECT_TICKS = 0,      -- 2026-12-10: 2.2.1 had no refuel block after a no_forest give-up
  WSIM_PILL_COOLDOWN_STEP           = false,  -- 2026-12-06: 2.2.1 world sim doubled the pill interval on cooldown
  AIM_FLOAT_ANGLE                   = false,  -- 2.2.1 aimed with the floored info.direction
  PLACE_FRONT_FALLBACK              = false,  -- 2.2.1 kept carrying when the scan found no spot
  PLACE_SCAN_PILL_LINE              = false,  -- 2.2.1 scanned the tank square only
  STANDOFF_NO_WATER                 = false,  -- 2.2.1: standoffs could sit on boat / river / deep sea
  LGM_TRIP_REAL_START               = false,  -- 2.2.1: lgm_trip walked only from the centre of the tank's square
  PLACE_UNREACH_DRIVE_UP            = false,  -- 2.2.1 gave up an unreachable covered drop spot at once
  PLACE_LINE_CENTRE_OUT_OF_FIRE     = false,  -- 2.2.1 scanned no extra out-of-fire pill line square
  PLACE_SC9_EUCLID_FIRE             = false,  -- 2.2.1: sc9 "in danger" = Manhattan <= 7 to the nearest pill
  STRATEGIC_PLACE_DURING_ATTACK_PILL = false, -- 2.2.1: no strategic build on attack_pill / in a blitz window
  TREPAIR_REACH_CHECK               = false,  -- 2.2.1: the terrain-repair dispatch never re-checked builder reach
  REFUEL_PADHIT_REJECT              = false,  -- 2.2.1: a refuel base a live pill reaches only cost more
  REFUEL_PAD_PARK                   = false,  -- 2.2.1: a pill reaching part of a refuel base counted against the whole base
  REFUEL_BASE_USABLE_STOCK          = false,  -- 2.2.1: a base's raw stock counted, even armour it cannot give
  PLACE_FALLBACK_SPACING            = false,  -- 2.2.1 had no fallback pick (PLACE_FRONT_FALLBACK); old pick had no pill spacing
  HYST_STICK_HOLDS                  = false,  -- 2.2.1: the wsim re-sort could undo a hysteresis stick
  LGM_SHELL_HULL_TRACK              = false,  -- 2.2.1: the certain-death hull test held our tank still
  BUILDER_CERTAIN_DEATH_ENGINE_WALK = false,  -- 2.2.1: the certain-death walk was the walk sim's, out and back
  BUILDER_CERTAIN_DEATH_OUT_AT_SEND = false,  -- 2.2.1: the certain-death check had him in the tank on the send tick
  BUILDER_CERTAIN_DEATH_TURN_TRACK  = false,  -- 2.2.1: the certain-death hull track did not turn
  BLAST_TERRAIN_SQUARE_HIT          = false,  -- 2.2.1: certain-death shells flew through forest and boats
  LGM_PACE_WITH_PILLS               = false,  -- 2.2.1: no builder pacing while farming or capturing, pills or not
  LGM_PACE_ONLY_CHASING             = false,  -- 2.2.1: paced for the whole builder errand, not only his chase back
  CAPTURE_FULL_SPEED                = false,  -- 2.2.1: captures followed the pacing rule above
  CAPTURE_PICKUP_FIRST              = false,  -- 2.2.1: no far-capture pacing rule (captures followed the rule above)
  INF_BASES_MAX_LIVE_PILLS          = 999,    -- 2.2.1: bases always stamped influence
  PP_DEFAULT_FRONT                  = 0.45,   -- 2.2.1 portfolio 20/45/20/15
  PP_DEFAULT_AGGRO                  = 0.20,
  PP_DEFAULT_UTIL                   = 0.15,   -- 2.2.1 held a 15% utility reserve in tanks
  PP_UTIL_PER_PILLS                 = 0,      -- 2.2.1 kept the share rule (no ceil(total / 8) utility target)
  UTIL_RESERVE_TEAM_VIEW            = false,  -- 2.2.1 counted team utility per bot, alone
  ALLY_CLAIM_TIE_ETA                = false,  -- 2.2.1: a claim tie in the cost band went to the lower player number
  BUILDER_FIREFIGHT_SPOT            = false,  -- 2.2.1: a refused emergency drop waited for its one spot
  BUILDER_SEND_KILL_FROM_RULES      = false,  -- 2026-12-12: 2.2.1 had no send steer; the old fixed 128 kill radius
}

-- ── SIDE SETTINGS (2026-09-29, Andrew; Virus) ─────────────────────────
-- What the init words `survivor` and `horde` write into C (init.lua
-- _apply_cfg_tokens). Each word also sets state.side, and the never-refuel
-- flag (init.lua Brain.apply_init_tokens): horde never refuels, survivor does.
--
-- Unlike a preset, a side can be taken back at runtime: every setting one
-- side turns on, the other side writes back to its default. So a survivor who
-- is handed `horde` mid-round loses all of them. A new survivor or horde
-- setting goes here, in BOTH tables.
--
-- Precedence: level < preset < side < cfg. A side word beats preset=keel, and
-- an explicit cfg= in the same init table still beats the side word.
-- With no side word nothing here is applied, so every other game plays as
-- before.
--
-- The brain code tests the knobs, never the side: a side is only the name of
-- a list of values. A side table must not name a knob a difficulty bundle
-- sets (SHELLS_LOW, GOAL_CROSSFIRE_PENALTY, SQUAD_MAX_SIZE, ...): the side
-- would write it back to the Hard value over the lobby's level. Use a knob of
-- its own that changes how the bundle's value is used (SIDE_SHELLS_LOW_CAP,
-- CROSSFIRE_MULT).
--
-- 2026-10-11 (Andrew): the horde attacks survivor pills. Thirteen horde bots
-- took almost no pills: each pill and base went to one bot (or one blitz),
-- the shell watermarks were set for a 40-shell tank, every other pill near
-- the target added crossfire cost, and a full-HP pill sent the bot to gather
-- trees for a wall shield it had no time for. The horde can build and farm;
-- only PPT_NEVER stops its protected pillbox take. The five attack knobs below (ATTACK_CLAIM_SHARE ..
-- CROSSFIRE_MULT) turn those off for the horde.
M.SIDE_SETTINGS = {
  survivor = {
    ATTACK_TANK_PILL_HEAT_ONLY = true,
    PILL_PLACE_TURTLE          = true,
    ATTACK_CLAIM_SHARE         = false,
    SIDE_SHELLS_LOW_CAP        = 0,
    SOLO_SHELL_ABORT           = true,
    PPT_NEVER                  = false,
    CROSSFIRE_MULT             = 1.0,
  },
  horde = {
    ATTACK_TANK_PILL_HEAT_ONLY = false,
    PILL_PLACE_TURTLE          = false,
    ATTACK_CLAIM_SHARE         = true,
    SIDE_SHELLS_LOW_CAP        = 10,
    SOLO_SHELL_ABORT           = false,
    PPT_NEVER                  = true,
    CROSSFIRE_MULT             = 0.25,
  },
}

-- ── PER-(MODE, DIFFICULTY) LEVEL BUNDLES ──────────────────────────────────
-- Beside M.PRESETS, and applied the same way (init.lua, right after
-- require("constants"), through the shared _cfg_set): a flat CONST -> scalar
-- map per (mode, difficulty). `difficulty=` is parsed today but nothing read
-- it (every bot played Hard); this wires it to per-level knob bundles.
--
-- Precedence is level < preset < cfg: MODE_LEVELS[mode][difficulty] applies
-- FIRST, then any preset=, then any cfg=. So `preset=keel` still reproduces
-- keel at any difficulty and a cfg= token still overrides one knob.
--
-- hard = {} is EMPTY by definition: default/Hard is today's constants,
-- bit-for-bit. Every value below is a plain scalar the same _cfg_set writes
-- and type-checks (unknown names, tables and type changes are refused). The
-- All Stage 3 handicap knobs are now LANDED below: the control-flow set
-- (BLITZ_ENABLED, AHEAD_PILL_FRAC, AHEAD_BASE_FRAC, BEHIND_ATTACK_MULT,
-- AHEAD_BLITZ_ONLY, OUTNUMBERED_DISENGAGE) and the aim/fire/reaction trio
-- (AIM_ERROR_BRADS, FIRE_HOLD_TICKS, REACTION_DELAY_TICKS). Each defaults to
-- its no-op so Hard (empty bundle) is bit-for-bit today's brain.
--
-- Every value below is FIRST-PASS -- to be benched preset=keel vs
-- difficulty=<level> per the approve-values rule; expect them to move.
-- Two values are deliberate (Andrew's) calls worth naming:
--   * DEFEND_ALARM_BASE_COST at Easy makes Easy defend its pills MORE SLOWLY
--     (a steal window for new players) -- detection range (DEFEND_ALARM_ENEMY_TILES)
--     is left at 11 so it still notices and turns up ("defends its own").
--   * ATTACK_PILL_RISKY_ARMOUR = 40 at Easy == TANK_FULL_ARMOUR, so Easy pays
--     the risky-take penalty on essentially EVERY pill take -- intended.
M.MODE_LEVELS = {
  default = {
    hard = {},                    -- empty = today's constants (no-op)
    medium = {
      LGM_KILL_IMPROVED = false,    -- 2026-09-13: the LGM-kill package is HARD ONLY
      SQUAD_MAX_SIZE = 1,
      HARD_TAKE_MIN_HP = 13, BLITZ_SWERVE_ONLY_WHEN_HIT = false, SQUAD_HELP_RANGE = 18,
      -- press when ahead (Stage 3 Pass A)
      AHEAD_PILL_FRAC = 0.55, AHEAD_BASE_FRAC = 0.55, BEHIND_ATTACK_MULT = 1.3, AHEAD_BLITZ_ONLY = true,
      -- skill (mild) — Stage 3 Pass B aim/fire/reaction trio
      AIM_ERROR_BRADS = 1, FIRE_HOLD_TICKS = 8, REACTION_DELAY_TICKS = 8,
      TANK_COMBAT_STEADY_TICKS = 5, TANK_COMBAT_STEADY_MIN_SPEED = 6,
      TANK_COMBAT_JINK_PERIOD = 15, TANK_COMBAT_JINK_ANGLE = 24, GHOST_TANK_TTL_TICKS = 60,
      -- gives ground
      TANK_COMBAT_FLEE_ARMOUR = 12, TANK_COMBAT_FLEE_SHELLS = 4, OUTNUMBERED_DISENGAGE = true,
      ARMOUR_CRITICAL = 8, ENGAGE_MAX_INCOMING_TICKS = 40,
      -- picks its fights
      ATTACK_PILL_RISKY_ARMOUR = 34, ATTACK_PILL_RISKY_PENALTY = 150, TANK_COMBAT_BASE_COST = 40,
      GOAL_CROSSFIRE_PENALTY = 150,
      -- placement (moderate forward)
      STRATEGIC_PLACE_FRONT_WEIGHT = 2.0, STRATEGIC_PLACE_BASE_WEIGHT = 3.0,
      STRATEGIC_PLACE_THREAT_WEIGHT = 2.0, STRATEGIC_PLACE_BEYOND_FRONT_PENALTY = 150,
      STRATEGIC_PLACE_SPIKE_BONUS = 40,
      -- defend / carry (a step down from Hard)
      DEFEND_ALARM_BASE_COST = 140,
      STRATEGIC_PLACE_CARRY_DISCOUNT_PER_TICK = 0.35, STRATEGIC_PLACE_CARRY_DISCOUNT_MAX = 200,
      SEEK_TREES_CARRY_DISCOUNT = 4,
      -- no rebuild under fire (softer than Easy)
      REPAIR_UNDER_FIRE_MULT = 8.0, REPAIR_QUIET_TICKS = 150, REPAIR_DEAD_ADV_RELIEF_PER_TANK = 0.10,
      -- fuelled
      ARMOUR_LOW = 18, SHELLS_LOW = 22, ARMOUR_COMBAT = 33, SHELLS_COMBAT = 33,
      -- LGM destination aim is Hard only (Andrew, 2026-09-25): the old lead
      -- predictor and the old fire gate, exactly as before the feature.
      LGM_DEST_AIM = false, LGM_DEST_LIVE_PILLS = false, LGM_DEST_HOLD_FIRE = false,
      LGM_DEST_INTERCEPT = false, LGM_DEST_PASS_THROUGH = false,
    },
    easy = {
      -- Blitz: solo, never gangs up (BLITZ_ENABLED=false is the Stage 3 Pass A
      -- "solo" switch -- NOT SQUAD_MAX_SIZE=1, which never reaches quorum)
      BLITZ_ENABLED = false,
      LGM_KILL_IMPROVED = false,    -- 2026-09-13: the LGM-kill package is HARD ONLY
      SQUAD_MAX_SIZE = 1, HARD_TAKE_MIN_HP = 15,
      BLITZ_SWERVE_ONLY_WHEN_HIT = false,
      -- Skill: bad at moving targets; pills/bases stay accurate
      -- Stage 3 Pass B aim/fire/reaction trio
      AIM_ERROR_BRADS = 4, FIRE_HOLD_TICKS = 16, REACTION_DELAY_TICKS = 20,
      CAPTURE_LGM_HUNT = false,                 -- drives straight; won't snipe a builder off a corpse
      TANK_COMBAT_STEADY_TICKS = 10, TANK_COMBAT_STEADY_MIN_SPEED = 10,
      TANK_COMBAT_JINK_PERIOD = 30, TANK_COMBAT_JINK_ANGLE = 12,
      TANK_COMBAT_OPPORTUNISTIC_RANGE = 0, GHOST_TANK_TTL_TICKS = 25,
      -- Aggression / refuse takes
      ATTACK_PILL_RISKY_ARMOUR = 40, ATTACK_PILL_RISKY_PENALTY = 250,
      ATTACK_PILL_UNSAFE_HP_THRESHOLD = 9, ATTACK_PILL_UNSAFE_ARMOUR_FLOOR = 28,
      ATTACK_RUSH_MIN_ARMOUR = 41,              -- >full armour -> never point-blank rushes
      GOAL_CROSSFIRE_PENALTY = 250, TANK_COMBAT_BASE_COST = 60,
      -- Caution: peels off, gives ground
      ATTACK_CURVE_AFTER_HITS = 1, SWERVE_SKIP_ARMOUR_PER_HP = 40,  -- NB 40 not 0
      TANK_COMBAT_FLEE_ARMOUR = 18, TANK_COMBAT_FLEE_SHELLS = 6,    -- keep < SHELLS_LOW
      OUTNUMBERED_DISENGAGE = true,                                -- gives ground when outnumbered
      ENGAGE_MAX_INCOMING_TICKS = 25, ARMOUR_CRITICAL = 12,        -- keep <= ARMOUR_LOW
      -- Steady / predictable (goal hysteresis)
      GOAL_SWITCH_PENALTY = 60, GOAL_SWITCH_RATIO = 0.5, GOAL_COMMITMENT_CAP = 150,
      GOAL_MIN_COMMIT_TICKS = 75, REFUEL_LOCK_IN = true, ATTACK_PILL_COMMITMENT_BONUS = 120,
      -- Placement: back / defensive. Four of these come from
      -- EASY_DEFENSIVE_PLACE (the same numbers PILL_PLACE_TURTLE uses).
      STRATEGIC_PLACE_FRONT_WEIGHT = 1.0,
      STRATEGIC_PLACE_BASE_WEIGHT = EASY_DEFENSIVE_PLACE.base_weight,
      STRATEGIC_PLACE_THREAT_WEIGHT = EASY_DEFENSIVE_PLACE.threat_weight,
      STRATEGIC_PLACE_BEYOND_FRONT_PENALTY = EASY_DEFENSIVE_PLACE.beyond_front_penalty,
      STRATEGIC_PLACE_SPIKE_BONUS = EASY_DEFENSIVE_PLACE.spike_bonus,
      STRATEGIC_PLACE_UNDERDEFENDED_BONUS = 80,
      -- Defend slow / loaded ambush target
      DEFEND_ALARM_BASE_COST = 220,             -- ENEMY_TILES unchanged at 11 ("defends its own")
      KILL_ME_ENABLED = false,
      STRATEGIC_PLACE_CARRY_DISCOUNT_PER_TICK = 0.2, STRATEGIC_PLACE_CARRY_DISCOUNT_MAX = 120,
      SEEK_TREES_CARRY_DISCOUNT = 2, ATTACK_NO_BUILDER_MULT = 20,   -- a RESTRAINT, raise it
      -- No rebuild under fire
      REPAIR_UNDER_FIRE_MULT = 20.0, REPAIR_QUIET_TICKS = 300, REPAIR_DEAD_ADV_RELIEF_PER_TANK = 0.0,
      -- Route caution (multiplicative on coverage -- safe vs absolute thresholds)
      CROSSFIRE_MULTIPLIER_ENABLED = true,
      -- Refuel: predictable, fuelled
      ARMOUR_LOW = 22, SHELLS_LOW = 24, ARMOUR_COMBAT = 36, SHELLS_COMBAT = 36,
      -- LGM destination aim is Hard only (Andrew, 2026-09-25): the old lead
      -- predictor and the old fire gate, exactly as before the feature.
      LGM_DEST_AIM = false, LGM_DEST_LIVE_PILLS = false, LGM_DEST_HOLD_FIRE = false,
      LGM_DEST_INTERCEPT = false, LGM_DEST_PASS_THROUGH = false,
    },
  },
}

-- Turtle mode: each level is the matching default level plus the turtle
-- pill placement switch (PILL_PLACE_TURTLE, above). Built from the default
-- bundles here, not copied by hand, so a change to a default level reaches
-- turtle too. No new values: it is the same switch preset=turtle turns on.
do
  local turtle = {}
  for level, bundle in pairs(M.MODE_LEVELS.default) do
    local t = {}
    for k, v in pairs(bundle) do t[k] = v end
    t.PILL_PLACE_TURTLE = true
    turtle[level] = t
  end
  M.MODE_LEVELS.turtle = turtle
end

-- Turtle2 mode: Turtle plus the nest base rules (the TURTLE_BASE_* block and
-- TURTLE_NO_INFLUENCE_TAIL, above). Those rules are gated by the mode itself
-- (goals.lua M.turtle_nest_on: C.MODE == "turtle2"), not by a knob, so each
-- level is a plain copy of the matching Turtle level (PILL_PLACE_TURTLE true
-- comes from Turtle's bundle). Built from Turtle's bundles here, so a change
-- to a Turtle or default level reaches Turtle2 too.
do
  local turtle2 = {}
  for level, bundle in pairs(M.MODE_LEVELS.turtle) do
    local t = {}
    for k, v in pairs(bundle) do t[k] = v end
    turtle2[level] = t
  end
  M.MODE_LEVELS.turtle2 = turtle2
end

-- Joust Easy plays on the general Medium bundle (2026-10-01). For every
-- knob where the general Easy bundle differs from the general Medium
-- bundle, Joust's easy table writes the Medium value back (Hard's value
-- where Medium sets none). So in Joust, Easy differs from Medium only in
-- the Joust values in PRESETS.joust.by_difficulty. It is built from the two
-- bundles here, so a later change to either bundle reaches Joust too.
-- Knobs that Joust's own tables set are left alone. Only PRESETS.joust
-- changes; no other game reads it.
do
  local joust = M.PRESETS.joust
  local easy = joust.by_difficulty.easy
  local med, low = M.MODE_LEVELS.default.medium, M.MODE_LEVELS.default.easy
  local names = {}
  for k in pairs(med) do names[k] = true end
  for k in pairs(low) do names[k] = true end
  for k in pairs(names) do
    local mv = med[k]
    if mv == nil then mv = M[k] end
    local ev = low[k]
    if ev == nil then ev = M[k] end
    if mv ~= ev and easy[k] == nil and joust[k] == nil then easy[k] = mv end
  end
end

return M
