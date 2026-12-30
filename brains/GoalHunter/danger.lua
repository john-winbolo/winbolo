local bit = require('bitcompat')
-- =========================================================================
-- GoalHunter/danger.lua — shell trajectory prediction + LGM dispatch safety
-- =========================================================================
--
-- Two danger sources are combined in danger_at():
--
--   1. Shell trajectories (Layer 1 — fast decaying)
--      For each visible hostile OBJECT_SHOT, ray-cast forward in 32-WU steps
--      up to 8 map-tile range (64 steps × 32 WU).  Every map cell the shell
--      passes through (and the wall it hits) is marked in shell_map with an
--      expiry of tick + DANGER_DECAY_TICKS_SHELL.  Casting stops at solid
--      terrain (T_BUILDING / T_HALFBUILD).
--
--      NOTE: we always trace the full remaining range; we can't know how far
--      through its life a shell already is.  This is intentionally pessimistic
--      — false positives are cheap, false negatives are fatal for the LGM.
--
--   2. Pill proximity (Layer 2 — persistent)
--      We cannot recover a pillbox's fire *direction* from the brain API
--      (obj.direction encodes health for OBJECT_PILLBOX, not bearing), so
--      omnidirectional pill_danger from pathfinder.lua is used instead.
--      This covers all cells within PILL_RANGE_MAP of any hostile/neutral pill.
--
-- lgm_path_safe() walks the straight-line tank→destination path and returns
-- false if any cell's danger_at value exceeds the caller's threshold.  Three
-- priority thresholds are defined in constants.lua:
--   LGM_DANGER_LOW  (0)  — any danger aborts (normal road / farm)
--   LGM_DANGER_MED  (20) — mild pill danger OK (repair pill)
--   LGM_DANGER_HIGH (80) — only heavy fire aborts (emergency wall / refuel)
-- =========================================================================

local C      = require("constants")
local U      = require("util")
local threat = require("threat")
local print2 = require("print2")
-- ally_state is a leaf module (no requires of its own), so pulling it in here
-- is safe. perception.lua must NOT be required — it requires danger, so that
-- direction is a load cycle; the score functions take `info`/`world`/`state`
-- as parameters instead.
local ally_state = require("ally_state")
-- kill_lgm requires only constants and util at load, so this is no cycle.
-- Read for its SHELL_RULES (the host's shell rules).
local kill_lgm = require("kill_lgm")
-- cworldsim requires only constants, so this is no cycle. Used for our
-- tank's track (C.LGM_SHELL_HULL_TRACK).
local wsim = require("cworldsim")

local M = {}

-- Sample fractions along a straight LGM path: three interior samples for a
-- path longer than 4 tiles, one midpoint otherwise. Module scope because they
-- are constants -- lgm_path_safe built a fresh table on every call.
local FRACS_LONG  = { 0.25, 0.5, 0.75 }
local FRACS_SHORT = { 0.5 }

-- M.shell_map[mkey] = expires_tick
-- Cells on predicted hostile-shell trajectories this tick.
-- Lives on M (not a closure-private local) so the state serializer can
-- include it in snapshots and replays see the same shell predictions.
M.shell_map = {}

function M.reset()
  -- Mutate in place so any cached references stay valid.
  for k in pairs(M.shell_map) do M.shell_map[k] = nil end
end

-- -------------------------------------------------------------------------
-- Internal: trace all visible hostile shell trajectories
-- -------------------------------------------------------------------------
local function predict_shells(info, tick)
  local tank_mx = bit.rshift(info.tankx, 8)
  local tank_my = bit.rshift(info.tanky, 8)

  for _, ob in ipairs(info.objects) do
    if ob.type == OBJECT_SHOT and (bit.band(ob.info, OBJECT_HOSTILE)) ~= 0
       and U.rdist(bit.rshift(ob.x, 8), bit.rshift(ob.y, 8), tank_mx, tank_my) <= 10 then
      -- Use floats so we accumulate sub-tile fractions accurately
      local wx = ob.x + 0.0
      local wy = ob.y + 0.0
      -- Per-step displacement: bsin/bcos return [-128,128], divide by 128 to
      -- get a unit vector, then multiply by SHELL_SPEED (32 WU per step).
      local step_x =  U.bsin(ob.direction) * C.SHELL_SPEED / 128
      local step_y = -U.bcos(ob.direction) * C.SHELL_SPEED / 128

      for _ = 1, C.SHELL_MAX_STEPS do
        wx = wx + step_x
        wy = wy + step_y

        -- Out of map bounds?
        if wx < 0x100 or wx > 0xFEFF or wy < 0x100 or wy > 0xFEFF then
          break
        end

        local mx = bit.rshift(math.floor(wx), 8)
        local my = bit.rshift(math.floor(wy), 8)

        -- Mark this cell as dangerous
        local k = U.mkey(mx, my)
        M.shell_map[k] = tick + C.DANGER_DECAY_TICKS_SHELL

        -- Stop at solid terrain (shell impacts here)
        local tt = bit.band(U.traw(mx, my), TERRAIN_MASK)
        if tt == C.T_BUILDING or tt == C.T_HALFBUILD then
          break
        end
      end
    end
  end
end

-- -------------------------------------------------------------------------
-- Internal: expire old shell-map entries (called every 10 ticks)
-- -------------------------------------------------------------------------
local function purge_shell_map(tick)
  for k, exp in pairs(M.shell_map) do
    if tick >= exp then
      M.shell_map[k] = nil
    end
  end
end

-- -------------------------------------------------------------------------
-- Public: combined danger value at a map cell
-- Returns 0..200+  (DANGER_SHELL_IMPACT + pill_danger)
-- -------------------------------------------------------------------------
function M.danger_at(mx, my, tick, world)
  local k = U.mkey(mx, my)
  local shell_val = (M.shell_map[k] and tick < M.shell_map[k])
                    and C.DANGER_SHELL_IMPACT or 0
  local threat_val = threat.at(mx, my)
  return shell_val + threat_val
end

-- -------------------------------------------------------------------------
-- Public: check whether the straight-line path tank→(dest_mx, dest_my)
-- has maximum danger <= threshold at every cell.
-- Returns true  = safe to dispatch LGM
--         false = do not dispatch (danger exceeds threshold somewhere)
-- -------------------------------------------------------------------------
function M.lgm_path_safe(info, dest_mx, dest_my, threshold, tick, world)
  local tx = bit.rshift(info.tankx, 8)
  local ty = bit.rshift(info.tanky, 8)
  local dx = math.abs(dest_mx - tx)
  local dy = math.abs(dest_my - ty)
  local steps = math.max(dx, dy)

  -- Check destination only when tank is already there
  if steps == 0 then
    return M.danger_at(dest_mx, dest_my, tick, world) <= threshold
  end

  for s = 0, steps do
    local t  = s / steps
    local cx = math.floor(tx + (dest_mx - tx) * t + 0.5)
    local cy = math.floor(ty + (dest_my - ty) * t + 0.5)
    if M.danger_at(cx, cy, tick, world) > threshold then
      return false
    end
  end
  return true
end

-- -------------------------------------------------------------------------
-- Enhanced LGM path safety: samples midpoints and handles wall detours.
-- The straight-line check above can miss dangers on the actual LGM path
-- (which routes around walls) or flag tiles the LGM never traverses.
-- This version samples at quarter-points and checks perpendicular offsets
-- when midpoints hit impassable terrain.
-- -------------------------------------------------------------------------
-- excluded_pill_mx/my: optional. When set, the pill at (mx,my) has its
-- own per-tile contribution subtracted from danger_at before the
-- threshold check. Use when dispatching the LGM for a build that's IN
-- this pill's danger footprint while we're committed to killing it
-- (mirrors self_dr in goals.lua: the target shouldn't scare us off
-- its own approach corridor).
local function danger_at_excl(mx, my, tick, world, excl_pcontrib)
  local d = M.danger_at(mx, my, tick, world)
  if excl_pcontrib then
    local contrib = excl_pcontrib[my * 256 + mx]
    if contrib then d = d - contrib end
    if d < 0 then d = 0 end
  end
  return d
end

function M.lgm_path_safe_enhanced(info, dest_mx, dest_my, threshold, tick, world,
                                   excluded_pill_mx, excluded_pill_my)
  local excl_pcontrib = nil
  if excluded_pill_mx and excluded_pill_my then
    excl_pcontrib = threat.pill_contrib[excluded_pill_my * 256 + excluded_pill_mx]
  end

  -- Quick check: destination
  if danger_at_excl(dest_mx, dest_my, tick, world, excl_pcontrib) > threshold then
    return false
  end

  local tx = bit.rshift(info.tankx, 8)
  local ty = bit.rshift(info.tanky, 8)
  local ddx = dest_mx - tx
  local ddy = dest_my - ty
  local dist = math.abs(ddx) + math.abs(ddy)

  if dist <= 1 then
    return danger_at_excl(tx, ty, tick, world, excl_pcontrib) <= threshold
  end

  -- Sample at fractions along the straight line. The two tables are constants
  -- (see FRACS_LONG / FRACS_SHORT at module scope); building them here meant
  -- one table per call, and this is called for every LGM path test.
  local fracs = dist > 4 and FRACS_LONG or FRACS_SHORT
  for _, frac in ipairs(fracs) do
    local sx = math.floor(tx + ddx * frac + 0.5)
    local sy = math.floor(ty + ddy * frac + 0.5)
    local stt = U.ttype(sx, sy)

    if stt == C.T_BUILDING or stt == C.T_HALFBUILD then
      -- LGM goes around walls: check perpendicular offsets
      local len = math.sqrt(ddx * ddx + ddy * ddy)
      local px = len > 0 and math.floor(-ddy / len + 0.5) or 0
      local py = len > 0 and math.floor(ddx / len + 0.5) or 0
      local ok1 = danger_at_excl(sx + px, sy + py, tick, world, excl_pcontrib) <= threshold
      local ok2 = danger_at_excl(sx - px, sy - py, tick, world, excl_pcontrib) <= threshold
      if not (ok1 or ok2) then return false end
    else
      if danger_at_excl(sx, sy, tick, world, excl_pcontrib) > threshold then
        return false
      end
    end
  end

  return true
end

-- -------------------------------------------------------------------------
-- Public: closest-point-of-approach scan of all visible DANGEROUS shells
-- (hostile or neutral — both can damage us) against a point (px, py in WU —
-- typically our own tank).
--
-- For each such OBJECT_SHOT we compute the minimum distance its forward
-- trajectory comes to (px, py) over its remaining flight (clamped to
-- SHELL_MAX_STEPS, same pessimistic full-range assumption as predict_shells —
-- we can't know how far through its life a shell already is). A shell whose
-- closest approach is within `radius` WU counts as "incoming near" — this also
-- covers any shell currently sitting inside the radius (its t*=0 sample is its
-- present position).
--
-- Returns:
--   threatened (bool)  — at least one dangerous shell passes within radius
--   detail     (table) — { {sx,sy, cx,cy, dist, threat}, ... } for the viz.
--                        sx/sy = shell pos, cx/cy = closest-approach point.
--
-- Cheap: a handful of shells, O(1) math each. radius defaults to
-- SWERVE_SHELL_NEAR_WU.
-- -------------------------------------------------------------------------
-- Returns (will_hit_any, detail). For each hostile/neutral shell we compute its
-- closest approach to the tank IN THE TANK'S MOVING FRAME (relative velocity =
-- shell_vel − tank_vel), so a shell we're successfully dodging reads as a MISS.
--   * threat (red) = that relative closest approach lands within SWERVE_HIT_RADIUS_WU
--     of us → it WILL hit given how we're moving. The marker (cx,cy) is the
--     closest-approach point drawn around our CURRENT position, so it sits ON the
--     tank exactly when the shot connects. "no red marker on the tank" = dodged.
--   * radius is just the scan/awareness ring (viz cull); the hit test is tighter.
-- All velocities are WU per SIM STEP (t in sim steps, matching SHELL_SPEED).
function M.shells_incoming_near(info, px, py, radius)
  radius = radius or C.SWERVE_SHELL_NEAR_WU or 400
  local r2 = radius * radius
  local hit_r2 = (C.SWERVE_HIT_RADIUS_WU or 160); hit_r2 = hit_r2 * hit_r2
  local will_hit = false
  local detail = {}
  if not info.objects then return false, detail end
  -- Our OWN velocity from instantaneous heading + speed (a direct engine field —
  -- NO laggy position-delta sampling): the tank advances `engine_speed` WU/tick
  -- (utilCalcDistance), engine_speed = info.speed/4, /2 again for per-sim-step →
  -- info.speed/8. Same angle convention as the shell (bsin_f, -bcos_f: 0=N,64=E).
  local tstep = (info.speed or 0) / 8
  local tvx =  U.bsin_f(info.direction or 0) * tstep
  local tvy = -U.bcos_f(info.direction or 0) * tstep
  for _, ob in ipairs(info.objects) do
    -- Any shell that can damage us counts: hostile AND neutral both hurt our tank
    -- (a neutral pillbox fires on everyone). Our own / friendly shells are safe.
    if ob.type == OBJECT_SHOT
       and ((bit.band(ob.info, OBJECT_HOSTILE)) ~= 0 or (bit.band(ob.info, OBJECT_NEUTRAL)) ~= 0) then
      -- RELATIVE velocity (shell − tank), WU per sim step.
      local vx =  U.bsin_f(ob.direction) * C.SHELL_SPEED - tvx
      local vy = -U.bcos_f(ob.direction) * C.SHELL_SPEED - tvy
      local r0x = ob.x - px
      local r0y = ob.y - py
      local vv  = vx * vx + vy * vy
      -- t* = projection of -r0 onto the RELATIVE velocity, clamped to remaining flight.
      local t = 0
      if vv > 0 then
        t = -(r0x * vx + r0y * vy) / vv
        if t < 0 then t = 0 elseif t > C.SHELL_MAX_STEPS then t = C.SHELL_MAX_STEPS end
      end
      -- Closest-approach OFFSET from us in our moving frame; |offset| = miss dist.
      -- Marker = our pos + offset → lands ON the tank when the shell will hit.
      local offx = r0x + vx * t
      local offy = r0y + vy * t
      local d2 = offx * offx + offy * offy
      if d2 <= r2 then   -- within the scan ring → show it + test for a hit
        local is_hit = d2 <= hit_r2
        if is_hit then will_hit = true end
        detail[#detail + 1] = {
          sx = ob.x, sy = ob.y, cx = px + offx, cy = py + offy,
          dist = math.sqrt(d2), threat = is_hit,
          owner = ob.owner or 255, dir = ob.direction,
        }
      end
    end
  end
  return will_hit, detail
end

-- =========================================================================
-- lgm_shell_gate — the HARD STOP on sending the man into a shell already in
-- the air (2026-09-06, author's rule, verbatim):
--
--   "if we know we can predict shells for at most 63 ticks, let's do that,
--    and if any shell will kill our builder (predict the builder for 63 ticks
--    also) then we should HARD STOP sending it out right then. shells and
--    builder are very predictable so this is worth doing. I realize a tank can
--    impact reality quicker than 63 ticks but it's a good start."
--
-- WHY 63, AND IN WHAT UNIT. shells.c shellLifeTicks is
-- `1 + 8 x range_tiles - 5` ENGINE ticks; a pillbox fires at
-- PILLBOX_FIRE_DISTANCE 8.375 tiles, so 1 + 67 - 5 = 63 is the longest a shell
-- can possibly live, and a tank's own shot lives 52. EVERY tick count in this
-- function is an ENGINE tick -- the shell moves SHELL_SPEED (32 WU) per engine
-- tick and the LGM walk sim counts engine ticks too. The brain thinks every
-- SECOND engine tick, so `now` (a brain tick) never appears in here.
--
-- WHAT ACTUALLY KILLS THE MAN (src/bolo/lgm.c lgmDeathCheckAtPosition:1264,
-- reached from shells.c only when a shell EXPLODES -- lines 368 and 452, the
-- collision path and the end-of-life path). Given the explosion at (wx,wy):
--
--   solid = the explosion tile is BUILDING / HALFBUILDING / has a LIVE
--           pillbox (pillsIsPillHit, armour > 0) / has a base. A dead pill's
--           tile is open ground, so a shell that flies over a corpse and ends
--           there is tested with the open-ground rule, as case 3 below does;
--   not solid -> the man dies if the explosion is in the lgm_blast_shape
--           rule's area round him (U.lgm_open_blast_catches): by default
--           euclidean dist(man, explosion) <= MAP_SQUARE_MIDDLE (128 WU,
--           half a tile); the Mac Bolo box (|dx|, |dy| < 128) or a 144 WU
--           circle when the game plays with those;
--   solid    -> he dies only if his TILE is the explosion tile (he can stand
--           on a base or on a live pill he is repairing; he can never stand
--           in a wall).
--
-- A SHELL FLYING THROUGH THE MAN DOES NOT TOUCH HIM. That single fact is the
-- shape of this whole function: the question is not "does the shell cross his
-- path" (it usually does, and answering that would refuse every dispatch on a
-- shelled lane forever) -- it is "does the shell END where he is standing".
-- So each shell is flown forward and its ENDING is what gets tested, and a
-- shell has exactly three ways to end (shells.c shellsUpdate/shellsCalcCollision):
--
--   1. it reaches a solid tile -- a wall, or a LIVE pillbox, and with
--      C.SHELL_STOPS_ON_FOREST_BOAT a forest or a boat. The engine recentres
--      the explosion on that tile and counts it a hit on the tile
--      (shells.c outSquareHit), so only a man standing ON that tile dies.
--      A boat's shell stops on the shore and on a bridge too, with the same
--      rule, but the brain cannot see which shells a boat fired, so those
--      fly on here. Every hit on a wall is a hit on its tile, the one that
--      turns it to rubble included, and the brain cannot see how many hits
--      a wall has left, so a wall is always this case. Stop tracking.
--   2. it reaches OUR TANK's hull (within TANK_HIT_RADIUS, tank.h:102 = 112 WU)
--      and we did not fire it -- a shell never hits its own owner. It explodes
--      where it is, over open ground, so the 128-WU rule applies. This is the
--      case that matters most: a round aimed at the tank, landing on the hull,
--      with the man who has just stepped off it standing 60 WU away. Stop.
--   3. it runs out of life -- ob.life ticks from now, exactly -- and explodes
--      where it happens to be. 128-WU rule.
--
-- The tank is assumed to hold its ground for the window, which is the same
-- assumption the man's walk already makes (it starts from where the tank is
-- now). A tank that drives off makes the gate pessimistic, never blind.
--
-- Bases are deliberately NOT treated as stoppers even though the engine can
-- explode a shell on one (basesCanHit depends on the shell's owner, which
-- would have to be resolved against team state here). Flying on THROUGH a base
-- tile can only ever add a refusal, never miss one, so the error is on the
-- safe side.
--
-- WHAT THE BRAIN CAN SEE OF A SHELL (brain_data.c, bot branch):
--   ob.x, ob.y     world position this tick
--   ob.angle       the EXACT 8-bit bradian heading (ob.direction is the old
--                  16-compass-point snap, +-11.25 deg, and is NOT used here)
--   ob.life        remaining flight in engine ticks
--   ob.owner       firing player number, 0xFF for a pillbox
--   ob.info        HOSTILE / NEUTRAL bits; 0 = friendly
-- Friendly shells are propagated too: a shell is a shell, and our own round
-- landing on the man kills him exactly like anyone else's.
--
-- WHERE THE MAN WILL BE: cpf_lgm_walk_path, which is the SAME simulation
-- lgm_trip prices the trip with (brain_pathfinder.c lgmTravelTicksCore), asked
-- for its first LGM_SHELL_PREDICT_TICKS positions. He starts at the tank's
-- TILE CENTRE, like every other lgm_trip call, and leaves on dispatch+1 -- the
-- one-tick offset is at most 16 WU of walk against a 128 WU kill radius, so
-- tick t of the walk is read as tick t of the shell. The window covers the
-- WHOLE errand where the errand fits in it -- out, the LGM_BUILD_TIME stand on
-- the target, and the walk home -- see man_at.
--
-- WHAT IT STILL CANNOT SEE, and the author already said so: "a tank can impact
-- reality quicker than 63 ticks but it's a good start." Only shells ALREADY IN
-- THE AIR are propagated. A pillbox that reloads while the man is out fires a
-- round this gate was never shown, and the tank is assumed to hold its ground.
-- The gate is a filter on what is knowable now, not a guarantee.
-- =========================================================================

-- Reused across calls: the walk path comes back as a flat pair list
-- (x1,y1,x2,y2,...) written into this table by the C sim, so a gate that runs
-- every tick a dispatch is possible allocates nothing.
local WALK = {}

-- C.BUILDER_CERTAIN_DEATH_ENGINE_WALK: the engine's errand (walk out, stand,
-- the job's change to the target square, walk home), shared by
-- lgm_shell_gate and lgm_certain_death so the two checks agree. Its
-- functions are filled in below, after the walk-home helpers (EW.begin,
-- EW.man_at, EW.dest_tt, EW.dest_pill, EW.dest_solid).
local EW = {}

-- Where the man is at engine tick `t` of the errand, from the walk WALK holds.
--
-- THE WHOLE ERRAND, not just the walk out. A short trip fits inside the
-- window twice over -- one tile of grass is 16 ticks each way and the build is
-- LGM_BUILD_TIME (20), so an errand next door is 52 of the 63 ticks -- and
-- modelling him as STANDING on the target for the rest of the window is simply
-- wrong about where he will be. It is also the half that gets him killed: the
-- first arena run of this feature lost the man on his way HOME, to a round the
-- gate had not been asked about because its model had him parked at the pill.
--
--   t in [1, nw]                  outbound, WALK[t]
--   t in (nw, nw + dwell]         standing on the target, WALK[nw]
--   t after that                  the same steps in reverse, back to the tank
--   nw == 0 (adjacent target, or a first tile he cannot enter)  the tank tile
local function man_at(nw, dwell, t, home_x, home_y)
  if nw < 1 then return home_x, home_y end
  local i
  if t <= nw then
    i = t
  elseif t <= nw + dwell then
    i = nw
  else
    i = nw - (t - nw - dwell)
    if i < 1 then return home_x, home_y end     -- home, and staying there
  end
  return WALK[i * 2 - 1], WALK[i * 2]
end

-- Shell class name for the reason string / the deny key. There is no shell
-- IDENTITY in the brain API (idnum carries angle+owner, not a serial), so the
-- best a reason line can name is who fired it.
local function shell_src(ob)
  local owner = ob.owner or 0
  if owner == 255 then return "pill" end
  return "p" .. owner
end

-- Is (mx,my) a tile a shell explodes ON, in the engine's sense? Two of
-- shellsCalcCollision's three terrain-ish stoppers:
--   * impassable terrain -- BUILDING / HALFBUILDING (mapIsPassable), and
--     with C.SHELL_STOPS_ON_FOREST_BOAT FOREST / BOAT, which stop every shell;
--   * a LIVE pillbox -- pillsIsPillHit requires armour > 0 and inTank == FALSE,
--     so a CORPSE does not stop a shell (which is exactly the tile the man is
--     usually walking to) and neither does one riding in somebody's tank.
-- Bases are left out on purpose -- see the header. Owner does not enter into
-- the pill test: pillsIsPillHit stops a shell on ANY live pill, including its
-- own owner's.
-- Returns true when the shell stops there. Every such stop is a hit on the
-- square: only a man on it dies.
local function forest_or_boat_stops(tt)
  return (tt == C.T_FOREST or tt == C.T_BOAT) and C.SHELL_STOPS_ON_FOREST_BOAT
end

-- A live pill on (mx,my) stops the shell. shellsCalcCollision tests this
-- first, before any tank.
local function live_pill_stops(world, mx, my)
  local lst = world and world.pill_at and world.pill_at[my * 256 + mx]
  if lst then
    for i = 1, #lst do
      local p = lst[i].pill
      if p and (p.health or 0) > 0 and not p.in_tank then return true end
    end
  end
  return false
end

-- The terrain on (mx,my) stops the shell. shellsCalcCollision tests this
-- last, after the tanks.
local function terrain_stops(mx, my)
  local tt = U.ttype(mx, my)
  if tt == C.T_BUILDING or tt == C.T_HALFBUILD then return true end
  return forest_or_boat_stops(tt) and true or false
end

local function shell_stops_on(world, mx, my)
  return terrain_stops(mx, my) or live_pill_stops(world, mx, my)
end
M.shell_stops_on = shell_stops_on

-- How far along its line the engine first tests a shell that a tank
-- centred at the line's origin fires. shellsAddItem (shells.c) puts the
-- shell shell_start_add steps out (shellApplyStartOffset), and shellsUpdate
-- moves it one step (shellAdvance1Tick) before its first collision test
-- (shellsCalcCollision). Classic: 32 * (5 + 1) = 192 wu. The places before
-- that are never tested. The numbers are the host's shell rules
-- (kill_lgm.SHELL_RULES, set from info.rules each think).
function M.tank_shell_first_test_wu()
  local SR = kill_lgm.SHELL_RULES
  return SR.speed * (SR.start_add + 1)
end

-- The first forest or boat square a shell fired from (ox,oy) along the unit
-- heading (hx,hy) stops on, out to max_t wu. The shell is stepped as the
-- engine moves it, one shell_speed step a tick, and each step's square is
-- tested, so a line that only clips the corner of a forest square stops
-- there too. start_t is the first place tested, in wu along the line; nil
-- is a shell a tank centred at (ox,oy) fires (M.tank_shell_first_test_wu),
-- so the tank's own square and anything inside the start offset are not
-- tested, as in the engine. Returns t (wu along the line), mx, my, or nil
-- when no forest or boat is on the line or C.SHELL_STOPS_ON_FOREST_BOAT is
-- off. Only forests and boats: the capture shot's other rules (a man on a
-- wall, a live pill or a base) stay as they were.
function M.forest_boat_stop(ox, oy, hx, hy, max_t, start_t)
  if not C.SHELL_STOPS_ON_FOREST_BOAT then return nil end
  local step = kill_lgm.SHELL_RULES.speed
  local t = start_t or M.tank_shell_first_test_wu()
  while t <= max_t do
    local mx = bit.rshift(math.floor(ox + hx * t), 8)
    local my = bit.rshift(math.floor(oy + hy * t), 8)
    if forest_or_boat_stops(U.ttype(mx, my)) then return t, mx, my end
    t = t + step
  end
  return nil
end

-- Where a shell fired from (ox,oy) along (hx,hy) to an impact dist wu away
-- blows up, and which square that blast is a hit on.
--   -> ex, ey, sq_mx, sq_my
-- No forest or boat on the line: ex, ey = the impact point, sq_* nil. A
-- forest or a boat on it: ex, ey = that square's middle (the engine
-- recentres the explosion there), and sq_mx, sq_my = that square: the
-- blast is a hit on it, so only a man on it dies. The square is the one the
-- shell stops on, not the man's.
function M.capture_shot_end(ox, oy, hx, hy, dist)
  local _, smx, smy = M.forest_boat_stop(ox, oy, hx, hy, dist)
  if smx then
    return smx * 256 + 128, smy * 256 + 128, smx, smy
  end
  return ox + hx * dist, oy + hy * dist
end

-- Does the 256-wu tile box at (mx,my) meet the ray from (ox,oy) along unit
-- (hx,hy), out to maxT wu? Slab test.
function M.ray_crosses_tile(ox, oy, hx, hy, mx, my, maxT)
  local x0, y0 = mx * 256, my * 256
  local x1, y1 = x0 + 256, y0 + 256
  local tmin, tmax = 0, maxT
  if math.abs(hx) < 1e-9 then
    if ox < x0 or ox > x1 then return false end
  else
    local ta, tb = (x0 - ox) / hx, (x1 - ox) / hx
    if ta > tb then ta, tb = tb, ta end
    if ta > tmin then tmin = ta end
    if tb < tmax then tmax = tb end
    if tmin > tmax then return false end
  end
  if math.abs(hy) < 1e-9 then
    if oy < y0 or oy > y1 then return false end
  else
    local ta, tb = (y0 - oy) / hy, (y1 - oy) / hy
    if ta > tb then ta, tb = tb, ta end
    if ta > tmin then tmin = ta end
    if tb < tmax then tmax = tb end
    if tmin > tmax then return false end
  end
  return tmax >= tmin
end

-- Can a shot along this heading, at some gun range out to max_t wu, kill a
-- man on square (cmx,cmy) at world (mwx,mwy)? perp and along are his
-- distances off and along the line; man_solid is init.lua's lgm_on_solid
-- for his square (a wall, a live pill, a base: only a hit on that square
-- kills him).
-- A forest or a boat on the line stops every shell that would go past it,
-- so the shot reaches only that far (reach). The stop's blast is a hit on
-- the stop square: it kills him if he is on that square. Before the stop
-- the shell can land anywhere, so an open-ground man is in reach if some
-- point of the line before the stop is in the lgm_blast_shape rule's area
-- round him (U.lgm_open_blast_catches):
-- the point level with him, or the stop point when the stop is short of him.
-- With no forest or boat on the line this is the old test exactly: the ray
-- crosses his tile (solid), or U.lgm_open_blast_catches_perp (open; 0 is
-- perp <= 128).
function M.capture_man_killable(ox, oy, hx, hy, max_t, cmx, cmy, mwx, mwy,
                                perp, along, man_solid)
  local st, smx, smy = M.forest_boat_stop(ox, oy, hx, hy, max_t)
  local reach = st or max_t
  if smx and smx == cmx and smy == cmy then return true end
  if man_solid then
    return M.ray_crosses_tile(ox, oy, hx, hy, cmx, cmy, reach)
  end
  if along <= reach then return U.lgm_open_blast_catches_perp(perp, hx, hy) end
  return U.lgm_open_blast_catches(ox + hx * reach - mwx, oy + hy * reach - mwy)
end

-- M.lgm_shell_gate(world, info, dest_mx, dest_my)
--   -> nil                 nothing in the air can reach him
--   -> hit (table)         REFUSE. Fields, all of which the reason line and
--                          the overlay are built from:
--        t       ENGINE ticks from now at which it lands
--        sx, sy  the shell's world position then (the impact point)
--        lx, ly  the man's predicted world position then
--        src     "p3" (a player) / "pill" (a NEUTRAL pillbox)
--        how     which of the three endings: "wall" (a wall, a live pill,
--                a forest or a boat), "tank" (our hull), "expiry" (out of
--                life), or the should-not-happen "unknown_life"
--        solid   true when it was the same-tile rule that fired ("wall")
--        walk_n  how many walk steps were simulated
--
-- C.BUILDER_CERTAIN_DEATH_ENGINE_WALK (2026-12-10): the man walks as
-- lgm_certain_death walks him (EW.begin / EW.man_at): put down where the
-- engine puts him, the target walked at its own speed, the rules' stand,
-- his job's change to the target from his arrival tick (job, a JOB_KIND
-- name; nil = not known), and the walk home at the moving tank; he is not
-- tested while he is in the tank. An end of life is tested on the last move
-- tick and the tick after, as there. Off: the walk sim's walk out and back,
-- as before.
function M.lgm_shell_gate(world, info, dest_mx, dest_my, job)
  if not C.BUILDER_POOL_SHELL_GATE then return nil end
  local objs = info.objects
  if not objs then return nil end

  -- Cheapest possible bail: no shell anywhere in view, no walk sim at all.
  -- ipairs, not `#objs`: the object array is a PERSISTENT table the host
  -- overwrites in place and nils the tail of, so its length operator has no
  -- guaranteed answer -- ipairs stops at the first nil, which is the count.
  local any = false
  for _, ob in ipairs(objs) do
    if ob.type == OBJECT_SHOT then any = true; break end
  end
  if not any then return nil end

  local N = C.LGM_SHELL_PREDICT_TICKS or 63
  local TANK_HIT2 = (C.TANK_HIT_RADIUS_WU or 112) ^ 2
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)

  local ew = C.BUILDER_CERTAIN_DEATH_ENGINE_WALK
             and type(cpf_lgm_walk_path_wu) == "function"
  local nw, dwell, home_x, home_y
  if ew then
    nw, home_x, home_y, dwell = EW.begin(world, info, dest_mx, dest_my, N, job)
  else
    -- The man's walk, same sim and same blessed destination as M.lgm_trip.
    nw = cpf_lgm_walk_path(tmx, tmy, dest_mx, dest_my, dest_mx, dest_my,
                           N, C.BUILDER_POOL_LGM_STUCK_TICKS or 150, WALK)
    dwell = C.LGM_BUILD_TIME or 20
    -- No step at all (adjacent target, blocked first tile): he is still a man
    -- standing on the tank's tile, which is a position worth testing.
    home_x = tmx * 256 + 128
    home_y = tmy * 256 + 128
  end

  for _, ob in ipairs(objs) do
    if ob.type == OBJECT_SHOT then
      -- The shell's own clock. `life` is the engine's `length` -- the exact
      -- number of ticks it has left -- so the expiry is a KNOWN tick, not a
      -- range of guesses. A shell we somehow have no life for is treated as
      -- able to expire on ANY tick of the window instead: pessimistic, never
      -- blind. (It should not happen; a snapshot shell always has length >= 1.)
      local life = ob.life or 0
      local known_life = life > 0
      -- The tick it explodes of its own accord, or nil when that is past the
      -- horizon (it cannot be, at N = 63: shellLifeTicks caps there. Written
      -- so that lowering LGM_SHELL_PREDICT_TICKS cannot invent an expiry at
      -- the edge of the window for a shell that is still flying).
      local expires_at = (known_life and life <= N) and life or nil
      if not known_life or life > N then life = N end
      local ours = (ob.owner == info.player_number)
      local vx =  U.bsin_f(ob.angle or 0) * C.SHELL_SPEED
      local vy = -U.bcos_f(ob.angle or 0) * C.SHELL_SPEED
      local sx, sy = ob.x + 0.0, ob.y + 0.0
      -- stopped: the shell ended on a pill, the hull or the terrain (or
      -- left the map) before its life ran out.
      local stopped = false
      for t = 1, life do
        sx = sx + vx
        sy = sy + vy
        if sx < 0x100 or sx > 0xFEFF or sy < 0x100 or sy > 0xFEFF then
          stopped = true
          break
        end
        local smx = bit.rshift(math.floor(sx), 8)
        local smy = bit.rshift(math.floor(sy), 8)
        -- With the engine walk he is nil while he is in the tank: no test.
        local lx, ly
        if ew then
          lx, ly = EW.man_at(t)
        else
          lx, ly = man_at(nw, dwell, t, home_x, home_y)
        end
        -- The engine's order (shells.c shellsCalcCollision): a live pill,
        -- then the tanks, then a base, then the terrain. So a shell that
        -- reaches our hull over a forest or a boat hits the tank, and that
        -- blast is open ground at the shell's place, not a hit on the
        -- square.
        -- (1) a live pill, and (3) below a wall, a forest or a boat: the
        -- engine recentres the explosion on that tile and counts it a hit
        -- on the square, so only a man standing ON it dies.
        local on_sq = lx and bit.rshift(lx, 8) == smx and bit.rshift(ly, 8) == smy
        if live_pill_stops(world, smx, smy)
           or (ew and EW.dest_pill(t, smx, smy)) then
          if on_sq then
            return { t = t, sx = smx * 256 + 128, sy = smy * 256 + 128,
                     lx = lx, ly = ly, src = shell_src(ob), how = "wall",
                     solid = true, walk_n = nw, home = ew and EW.how or nil }
          end
          stopped = true
          break
        end
        -- The lgm_blast_shape rule's area (0: within
        -- LGM_SHELL_KILL_RADIUS_WU, 128).
        local near_man = lx and U.lgm_open_blast_catches(sx - lx, sy - ly)
        -- (2) our own hull. A shell never hits the tank that fired it, so our
        -- own rounds fly straight through.
        if not ours then
          local hx = sx - info.tankx
          local hy = sy - info.tanky
          if hx * hx + hy * hy < TANK_HIT2 then
            if near_man then
              return { t = t, sx = sx, sy = sy, lx = lx, ly = ly,
                       src = shell_src(ob), how = "tank", solid = false,
                       walk_n = nw, home = ew and EW.how or nil }
            end
            stopped = true
            break
          end
        end
        -- (3) a wall, a forest or a boat. With the engine walk, the target
        -- square as his job leaves it (EW.dest_tt).
        local stops
        if ew then
          local tt = EW.dest_tt(t, smx, smy, U.ttype(smx, smy))
          stops = tt == C.T_BUILDING or tt == C.T_HALFBUILD
                  or forest_or_boat_stops(tt) or false
        else
          stops = terrain_stops(smx, smy)
        end
        if stops then
          if on_sq then
            return { t = t, sx = smx * 256 + 128, sy = smy * 256 + 128,
                     lx = lx, ly = ly, src = shell_src(ob), how = "wall",
                     solid = true, walk_n = nw, home = ew and EW.how or nil }
          end
          stopped = true
          break
        end
        -- (4) end of life, over open ground.
        if near_man and (not known_life or t == expires_at) then
          return { t = t, sx = sx, sy = sy, lx = lx, ly = ly,
                   src = shell_src(ob), how = known_life and "expiry" or "unknown_life",
                   solid = false, walk_n = nw, home = ew and EW.how or nil }
        end
      end
      -- (4b) With the engine walk, the end of life is tested on the tick
      -- after the last move too, where the shell stands (lgm_certain_death
      -- tests both ticks).
      if ew and not stopped and expires_at and expires_at < N + 1 then
        local t = expires_at + 1
        local lx, ly = EW.man_at(t)
        if lx and U.lgm_open_blast_catches(sx - lx, sy - ly) then
          return { t = t, sx = sx, sy = sy, lx = lx, ly = ly,
                   src = shell_src(ob), how = "expiry", solid = false,
                   walk_n = nw, home = EW.how }
        end
      end
    end
  end
  return nil
end

-- Snapshot of the walk the last gate call simulated, for the overlay. Copied
-- ONLY when the gate actually refuses (rare), so the common path stays free.
function M.lgm_shell_gate_walk(hit)
  local out = {}
  local n = hit and hit.walk_n or 0
  for i = 1, n * 2 do out[i] = WALK[i] end
  return out, n
end

-- =========================================================================
-- M.lgm_certain_death(world, info, dest_mx, dest_my) -> nil | hit
--
-- C.BUILDER_SEND_CERTAIN_DEATH_ONLY (2026-11-04). Andrew: "I want the LGM
-- blocked if it will get killed 100% for sure, and I want it able to go out
-- otherwise, even under heavy fire." This is the one check every send asks
-- with that knob on. It is lgm_shell_gate's model (the same walk sim, the same
-- shells in the air, the same `hit` table) with the parts of the engine the
-- old check left out put back in. It runs whatever BUILDER_POOL_SHELL_GATE says.
--
-- What it reads, all of it visible to this player: the shells in
-- info.objects (exact angle, owner and remaining life), the other tanks in
-- info.objects, our tank, the pills and bases on the brain map, and the
-- terrain. No shell is invented: a pill that fires again, or a tank that
-- shoots after the send, is not in it.
--
-- The engine, tick by tick (shells.c shellsUpdate / shellsCalcCollision):
--   * a shell with length > 0 moves (SHELL_SPEED a tick), then collides;
--     with length 0 it does not move and explodes where it is. So a shell
--     with life L moves on ticks 1..L and expires on tick L + 1, at its
--     place after L moves.
--   * collisions, in this order: a live pill on the square (armour > 0, not
--     in a tank) - the blast moves to the square's centre; any tank but the
--     shooter's, within tank_hit_radius (strictly less) - the blast is at the
--     shell; a base that stops it (below) - the square's centre; a wall
--     (building / half building) - the square's centre.
--   * the builder test (lgm.c lgmBlastCatches) for every blast: a blast on a
--     building, a half building, a live pill on the ground or a base kills
--     only a builder on that square; elsewhere (a dead pill's square too)
--     one within MAP_SQUARE_MIDDLE (<=). C.BLAST_DEAD_PILL_OPEN false (KEEL,
--     or unset) counts a dead pill as solid too, the old engine rule.
--     A shell that hits a pill (1 below) or a wall (4 below) is a hit on
--     that square whatever the hit leaves there (shells.c outSquareHit), so
--     the shot that kills a pill and the shot that turns a wall to rubble
--     use the square rule too. The brain cannot see how many hits a wall
--     has left; it does not need to, as every hit on it is the square rule.
--     With C.BLAST_TERRAIN_SQUARE_HIT (unset = off) a forest or a boat,
--     which stop every shell, end it too (4 below), with the same square
--     rule. A boat's shell on the shore or a bridge is a hit on its square
--     as well, but the brain cannot see which shells a boat fired, so those
--     fly on.
--   * a tank's shell tests the builder where he was r ticks earlier
--     (shellsBlastTestBuilder). A bot's shell rewinds 1; a human's rewinds
--     his measured view age (up to LAG_COMP_MAX_TICKS 14) minus
--     SHELL_LGM_REWIND_LESS 1, and the brain cannot see his lag. So the
--     blast is tested at every r = 1 .. C.BUILDER_CERTAIN_DEATH_REWIND_MAX,
--     and the shell counts as a kill when ANY r kills him (the safe side: a
--     larger MAX gives more refusals, not fewer). With no builder out at
--     some r (still in the tank, or home again) that r has no test and does
--     not kill; when no r kills, the shell is not a kill. The shell's flight
--     is worked out once; only the builder's place repeats per r, and the r
--     loop stops at the first r that kills. The hit names that r and the
--     range (hit.rewind, "3 of 1..13"), and hit.lx, hit.ly are his place at
--     that r. A pill's shell tests him where he is now (r = 0 only).
--   * the builder leaves the tank on the tick after the order; tick t of his
--     walk is read as tick t of the shell, as lgm_shell_gate does.
--   * his walk starts where the engine puts him down: the tank's own world
--     position moved LGM_START_OFFSET towards the target square's centre
--     (lgm.c lgmApplyStartOffset, see M.lgm_start_pos), not the centre of
--     the tank's square. The centre can be most of a square away from the
--     tank, which put him on the wrong side of a blast.
--
-- Bases (bases.c basesCanHit), only when the brain can see the answer; when
-- it cannot, the shell flies on, which is lgm_shell_gate's answer:
--   * a pill's shell (owner NEUTRAL) never stops at a base;
--   * our own shell: util.base_stops_tank_shell, with our boat state now;
--   * an enemy's shell at one of our side's bases: it stops when the armour
--     the brain sees (armour / BASE_BRAIN_ARMOUR_DIV) is above
--     base_hit_armour;
--   * an ally's shell at a hostile base: base_stops_tank_shell on land, which
--     is a stop on a boat too;
--   * a base seen only through an ally's report is not used.
--
-- Our tank (C.LGM_SHELL_HULL_TRACK, 2026-12-05): with the knob on, and a
-- shell not ours whose path comes within LGM_SHELL_HULL_TRACK_NEAR_WU of the
-- tank, our hull is tested at tick t where the c-sim drives the tank on its
-- nav path (M.our_track), not where it stands now. The shell that chased a
-- tank driving away hit the hull 4 ticks later than the frozen test said,
-- beside the builder (shakedown BCB bot0, tick 801). Knob off, or no shell
-- near, or no usable path: the tank stands still, as before.
--
-- What it still cannot see: the other tanks are taken to stand still; a
-- shell's angle is the 8-bit one the snapshot carries.
-- =========================================================================

-- bases.c basesGetBrainBaseInRect: a base on our side shows its armour / 5.
-- An engine fact, not a tuning value.
local BASE_BRAIN_ARMOUR_DIV = 5

-- Where the builder is at tick t of the errand, or nil when he is in the
-- tank (before he leaves, and after he is home). nw == 0 (no step at all)
-- keeps lgm_shell_gate's answer: he is on the tank.
local function man_at_cd(nw, dwell, t, home_x, home_y)
  if t < 1 then return nil end
  if nw < 1 then return home_x, home_y end
  local i
  if t <= nw then
    i = t
  elseif t <= nw + dwell then
    i = nw
  else
    i = nw - (t - nw - dwell)
    if i < 1 then return nil end
  end
  return WALK[i * 2 - 1], WALK[i * 2]
end

-- -------------------------------------------------------------------------
-- The engine's walk home (C.BUILDER_CERTAIN_DEATH_ENGINE_WALK).
--
-- lgm.c lgmReturn, once a tick after the stand: he turns to the tank
-- where it is that tick (utilCalcAngle), steps at his square's man speed
-- (utilCalcDistance), the y part first, then the x part, each only onto a
-- square he can walk on, and he is back in the tank when he is within
-- lgm_return_tolerance (LGM_RETURN_MAX_GOAL, 128) of it on each axis after
-- the step. RET[2k-1], RET[2k] is his place after return step k.
-- -------------------------------------------------------------------------
local RET = {}
-- lgm.h LGM_RETURN_MAX_GOAL; M.set_rules reads rules.lgm_return_tolerance.
local LGM_RETURN_MAX_GOAL = 128

-- util.c utilCalcAngle: bradians (0 = north, 64 = east) from 1 to 2.
local function eng_angle(x1, y1, x2, y2)
  local dx, dy = x2 - x1, y2 - y1
  local a = math.atan(math.abs(dx) / math.abs(dy))
  a = (a / (2.0 * 3.14159)) * 360.0
  a = (256.0 / 360.0) * a
  if dx <= 0 and dy <= 0 then a = 256.0 - a
  elseif dx > 0 and dy >= 0 then a = 128.0 - a
  elseif dx <= 0 and dy >= 0 then a = a + 128.0 end
  return a
end

-- util.c roundDouble: half away from zero.
local function eng_round(v)
  if v >= 0 then return math.floor(v + 0.5) end
  return -math.floor(-v + 0.5)
end

-- util.c utilCalcDistance: the x, y step for angle a at speed.
local function eng_step(a, speed)
  a = a - 64
  if a < 0 then a = a + 256.0 end
  local r = (((360.0 / 256.0) * a) / 360.0) * (2.0 * 3.14159)
  return eng_round(speed * math.cos(r)), eng_round(speed * math.sin(r))
end

-- The builder's man speed on (mx, my) on his way home. On the target square
-- it is dest_speed (EW.begin: the refuel base speed on his blessed square,
-- else the square's speed after the job). No walk sim: 16.
local function home_man_speed(mx, my, dmx, dmy, dest_speed)
  if mx == dmx and my == dmy then return dest_speed end
  if type(cpf_lgm_man_speed) ~= "function" then return 16 end
  return cpf_lgm_man_speed(mx, my) or 16
end

-- Fill RET with his walk home from (x, y), starting on errand tick t0 + 1,
-- for at most `steps` steps. The tank stands at trk[t] on errand tick t
-- when trk_n > 0 (trk[trk_n] after that), else at (still_x, still_y).
-- Returns the number of places written, and the step he is back in the
-- tank on (nil: not inside the window).
local function walk_home(x, y, t0, steps, dmx, dmy, trk_n, trk, still_x,
                         still_y, onboat, refuel, dest_speed)
  local n = 0
  -- C.BUILDER_SIM_STUCK_BLESS: his own square has man speed 0 (the wall he
  -- built) and is not the blessed one: bless it, as lgmReturnStepCore does
  -- with the engine's blessX/blessY; the bless ends when he steps off it.
  local sbx, sby = -1, -1
  if C.BUILDER_SIM_STUCK_BLESS and not onboat then
    local bmx, bmy = bit.rshift(x, 8), bit.rshift(y, 8)
    if home_man_speed(bmx, bmy, dmx, dmy, dest_speed) <= 0 then sbx, sby = bmx, bmy end
  end
  for k = 1, steps do
    local tx, ty = still_x, still_y
    if trk_n > 0 then
      local j = t0 + k
      if j > trk_n then j = trk_n end
      tx, ty = trk[2 * j - 1], trk[2 * j]
    end
    if x == tx and y == ty then return n, k end
    local a = eng_angle(x, y, tx, ty)
    local bmx, bmy = bit.rshift(x, 8), bit.rshift(y, 8)
    local speed
    if onboat or (bmx == sbx and bmy == sby) then speed = refuel
    else speed = home_man_speed(bmx, bmy, dmx, dmy, dest_speed) end
    local xa, ya = eng_step(a, speed)
    local nbmx = bit.rshift(x + xa, 8)
    local nbmy = bit.rshift(y + ya, 8)
    if onboat or home_man_speed(bmx, nbmy, dmx, dmy, dest_speed) > 0
       or (bmx == sbx and nbmy == sby) then
      y = y + ya
    else
      nbmy = bmy
    end
    if onboat or home_man_speed(nbmx, nbmy, dmx, dmy, dest_speed) > 0
       or (nbmx == sbx and nbmy == sby) then
      x = x + xa
    end
    if sbx >= 0 and (bit.rshift(x, 8) ~= sbx or bit.rshift(y, 8) ~= sby) then
      sbx, sby = -1, -1
    end
    if math.abs(x - tx) <= LGM_RETURN_MAX_GOAL
       and math.abs(y - ty) <= LGM_RETURN_MAX_GOAL then
      return n, k
    end
    n = k
    RET[2 * k - 1], RET[2 * k] = x, y
  end
  return n, nil
end

M._walk_home, M._RET = walk_home, RET   -- tests (test_bod_lag_fix.lua)

-- man_at_cd with the engine's walk home: RET instead of the walk out in
-- reverse, and in the tank only from step home_k on.
local function man_at_ew(nw, dwell, t, home_x, home_y, ret_n, home_k)
  if t < 1 then return nil end
  if nw < 1 then return home_x, home_y end
  if t <= nw then return WALK[t * 2 - 1], WALK[t * 2] end
  if t <= nw + dwell then return WALK[nw * 2 - 1], WALK[nw * 2] end
  local k = t - nw - dwell
  if home_k and k >= home_k then return nil end
  if k > ret_n then k = ret_n end
  if k < 1 then return WALK[nw * 2 - 1], WALK[nw * 2] end
  return RET[2 * k - 1], RET[2 * k]
end

-- -------------------------------------------------------------------------
-- The job he goes to do (C.BUILDER_CERTAIN_DEATH_ENGINE_WALK).
--
-- Callers name it: "farm", "road", "wall", "boat", "mine", "pill" (put a
-- carried pill down) or "repair" (a pill; the builder pool's "rebuild" and
-- "topup" are repairs). nil or any other name: the job is not known, and
-- the model keeps its first engine-walk answer (a forest target is farmed,
-- and a shell flies over it after his stand).
--
-- The engine, all of it facts:
--   * every job stands the same time: lgmMoveAway sets waitTime =
--     rules.lgm_build_ticks on arrival (lgm.c:1005; LGM_BUILD_TIME 20,
--     lgm.h:104, sim_rules.c:148). There is no time per job.
--   * the work is done on the arrival tick, before the stand: lgmMoveAway
--     calls lgmDoWork right after it sets waitTime (lgm.c:1007), and the
--     server runs lgmUpdate before shellsUpdate in a game tick
--     (server_sim_tick.c:1017, :1120). So from his arrival tick on, a shell
--     sees the square as the job left it.
--   * lgmCheckNewRequest changes the order first: a road, a wall or a pill
--     on a forest square with no pill or base is a farm (lgm.c:393, :415,
--     :461); a wall on a river is a boat (:425); a pill on a pill is a
--     repair (:465).
--   * lgmDoWork (lgm.c:1286): a farm turns the forest to grass (:1324); a
--     road turns the square to road (:1342); a wall to a building (:1358);
--     a boat turns the river to a boat (:1376); a mine leaves the terrain
--     (:1390, the mine flag only); a new pill is a live pill (:1441), and a
--     repair gives the pill armour (:1413).
--   * his walk home (lgmReturn, lgm.c:1120): his blessed square walks at
--     man_speed_refuel_base. A road on a river, a boat, a wall and a pill
--     bless the target (lgm.c:803-817); a farm, a mine and a road on land
--     do not, so he leaves it at its own speed after the job (grass, road,
--     or the mined square's own).
-- -------------------------------------------------------------------------
local JOB_KIND = {
  farm = "farm", road = "road", wall = "wall", boat = "boat", mine = "mine",
  pill = "pill", repair = "repair", rebuild = "repair", topup = "repair",
}
M.JOB_KIND = JOB_KIND

-- Any pill on the ground on (mx, my), dead or alive (pillsExistPos).
local function pill_on_ground(world, mx, my)
  local lst = world and world.pill_at and world.pill_at[my * 256 + mx]
  if lst then
    for i = 1, #lst do
      local p = lst[i].pill
      if p and not p.in_tank then return true end
    end
  end
  return false
end

-- EW.begin(world, info, dest_mx, dest_my, N, job) -> nw, home_x, home_y, dwell
-- Walks him out into WALK (as lgm_certain_death's engine walk does) and
-- sets up the stand, the job's change to the target and the walk home.
function EW.begin(world, info, dest_mx, dest_my, N, job)
  local home_x, home_y = M.lgm_start_pos(info, dest_mx, dest_my)
  -- lgmMoveAway walks the blessed square at the refuel base speed only
  -- when its own man speed is 0. Else he walks it at its own speed (a
  -- forest to farm: 8). The walk sim always gives the blessed square 16,
  -- so it is blessed here only when he cannot walk it.
  local bx, by = dest_mx, dest_my
  if type(cpf_lgm_man_speed) == "function" then
    local sp = cpf_lgm_man_speed(dest_mx, dest_my)
    if sp and sp > 0 then bx, by = 0, 0 end
  end
  local nw = cpf_lgm_walk_path_wu(home_x, home_y, dest_mx, dest_my, bx, by,
                                  N, C.BUILDER_POOL_LGM_STUCK_TICKS or 150, WALK)
  local rules = info.rules
  local dwell = (rules and rules.lgm_build_ticks) or C.LGM_BUILD_TIME or 20
  local refuel = (rules and rules.man_speed_refuel_base) or C.MAN_SPEED_BLESSED or 16
  EW.world, EW.info, EW.N = world, info, N
  EW.home_x, EW.home_y = home_x, home_y
  EW.dmx, EW.dmy, EW.nw, EW.dwell, EW.refuel = dest_mx, dest_my, nw, dwell, refuel
  EW.made, EW.ret_n, EW.home_k, EW.how = false, 0, nil, nil
  EW.trk_n, EW.trk = nil, nil
  EW.after_tt, EW.after_pill, EW.legacy = nil, false, false
  EW.dest_speed = refuel
  local kind = job and JOB_KIND[job]
  EW.job = kind
  if not kind then
    EW.legacy = true
    return nw, home_x, home_y, dwell
  end
  local tt = U.ttype(dest_mx, dest_my)
  local pill = pill_on_ground(world, dest_mx, dest_my)
  local base = world and world.base_at and world.base_at[dest_my * 256 + dest_mx] and true or false
  -- lgmCheckNewRequest's changes to the order.
  if (kind == "road" or kind == "wall" or kind == "pill")
     and tt == C.T_FOREST and not pill and not base then
    kind = "farm"
  elseif kind == "wall" and tt == C.T_RIVER then
    kind = "boat"
  elseif kind == "pill" and pill then
    kind = "repair"
  end
  EW.job = kind
  -- lgmDoWork's change to the square, and his speed on it going home.
  if kind == "farm" then
    if tt == C.T_FOREST and not pill and not base then EW.after_tt = C.T_GRASS end
    EW.dest_speed = (rules and rules.man_speed_grass) or refuel
  elseif kind == "road" then
    if tt ~= C.T_BUILDING and tt ~= C.T_HALFBUILD and tt ~= C.T_BOAT
       and tt ~= C.T_DEEPSEA and not pill and not base then
      EW.after_tt = C.T_ROAD
    end
    if tt ~= C.T_RIVER then
      EW.dest_speed = (rules and rules.man_speed_road) or refuel
    end
  elseif kind == "wall" then
    if tt ~= C.T_BUILDING and tt ~= C.T_RIVER and tt ~= C.T_BOAT
       and tt ~= C.T_DEEPSEA and not pill and not base then
      EW.after_tt = C.T_BUILDING
    end
  elseif kind == "boat" then
    if tt == C.T_RIVER then EW.after_tt = C.T_BOAT end
  elseif kind == "mine" then
    if type(cpf_lgm_man_speed) == "function" then
      EW.dest_speed = cpf_lgm_man_speed(dest_mx, dest_my) or refuel
    end
  elseif kind == "pill" then
    if not pill and not base and tt ~= C.T_BUILDING and tt ~= C.T_HALFBUILD
       and tt ~= C.T_RIVER and tt ~= C.T_BOAT and tt ~= C.T_DEEPSEA then
      EW.after_pill = true
    end
  elseif kind == "repair" then
    if pill then EW.after_pill = true end
  end
  return nw, home_x, home_y, dwell
end

-- Where he is on errand tick t, or nil when he is in the tank. His walk
-- home is made the first time a tick after the stand is asked, so a shell
-- that ends sooner runs no c-sim. Its tank is where the tank will be: its
-- nav path (M.our_track) when it has one ("track"), else where it stands
-- now ("still").
function EW.man_at(t)
  local nw, dwell = EW.nw, EW.dwell
  if not EW.made and nw >= 1 and t > nw + dwell then
    EW.made = true
    local info = EW.info
    -- The pill shot prediction sets its own track (EW.trk_n / EW.trk): the
    -- long one, or a steer candidate's. Else the 64-tick nav track.
    local hn, trk = EW.trk_n, EW.trk
    if not hn then hn, trk = M.our_track(EW.world, info) end
    EW.how = (hn > 0) and "track" or "still"
    -- The last tick a test asks about is N + 1 (an end of life).
    EW.ret_n, EW.home_k = walk_home(WALK[nw * 2 - 1], WALK[nw * 2], nw + dwell,
                                    math.max(0, EW.N + 1 - nw - dwell),
                                    EW.dmx, EW.dmy, hn, trk, info.tankx,
                                    info.tanky, info.inboat, EW.refuel,
                                    EW.dest_speed)
  end
  return man_at_ew(nw, dwell, t, EW.home_x, EW.home_y, EW.ret_n, EW.home_k)
end

-- The terrain a shell meets on (mx, my) at errand tick t, given tt there
-- now. The target square is as the job left it from his arrival tick on.
-- A job not known: the forest he farms is grass once his stand ends.
function EW.dest_tt(t, mx, my, tt)
  local nw = EW.nw
  if mx ~= EW.dmx or my ~= EW.dmy or nw < 1 then return tt end
  if EW.legacy then
    if tt == C.T_FOREST and t > nw + EW.dwell then return C.T_GRASS end
    return tt
  end
  if EW.after_tt and t >= nw then return EW.after_tt end
  return tt
end

-- A live pill on (mx, my) at errand tick t that the job made (a new pill,
-- or a repaired one).
function EW.dest_pill(t, mx, my)
  return EW.after_pill and mx == EW.dmx and my == EW.dmy
         and EW.nw >= 1 and t >= EW.nw
end

-- man_at_cd's shape for EW.man_at.
local function ew_man_at_cd(_, _, t) return EW.man_at(t) end

-- C.BUILDER_CERTAIN_DEATH_OUT_AT_SEND: the engine puts him down on the send
-- tick, so on errand tick 0 he stands at his start place (home_x, home_y),
-- not in the tank. Errand ticks before 0 stay in the tank.
local function man_at_cd_out(nw, dwell, t, home_x, home_y)
  if t == 0 then return home_x, home_y end
  return man_at_cd(nw, dwell, t, home_x, home_y)
end
local function ew_man_at_cd_out(_, _, t, home_x, home_y)
  if t == 0 then return home_x, home_y end
  return EW.man_at(t)
end

-- lgmBlastCatches's "solid" for a blast at world (ex, ey) on tick t, when
-- the job made the target square solid (a building or a live pill). nil:
-- ask the square as it is now.
function EW.dest_solid(t, ex, ey)
  local mx = bit.rshift(math.floor(ex), 8)
  local my = bit.rshift(math.floor(ey), 8)
  if mx ~= EW.dmx or my ~= EW.dmy or EW.nw < 1 or t < EW.nw then return nil end
  if EW.after_pill or EW.after_tt == C.T_BUILDING then return true end
  return nil
end

-- lgmBlastCatches's "solid" square: a building, a half building, a live pill
-- on the ground (pillsIsPillHit: armour > 0, not in a tank) or a base. A dead
-- pill's square is open ground. C.BLAST_DEAD_PILL_OPEN false (KEEL, or
-- unset) keeps the old rule, where any pill on the ground (pillsExistPos,
-- alive or dead) was solid.
local function blast_square_solid(world, mx, my)
  local tt = U.ttype(mx, my)
  if tt == C.T_BUILDING or tt == C.T_HALFBUILD then return true end
  local k = my * 256 + mx
  local lst = world and world.pill_at and world.pill_at[k]
  if lst then
    local dead_open = C.BLAST_DEAD_PILL_OPEN
    for i = 1, #lst do
      local p = lst[i].pill
      if p and not p.in_tank and (not dead_open or (p.health or 0) > 0) then
        return true
      end
    end
  end
  if world and world.base_at and world.base_at[k] then return true end
  return false
end

-- pill_hit: the blast is a shell's hit on the pill or the wall on its
-- square. That is the square rule whatever the hit leaves there, the shot
-- that kills the pill or turns the wall to rubble included (lgm.c
-- lgmBlastCatches, squareHit).
-- solid: true = the square rule whatever the square is now (the job made
-- it solid, EW.dest_solid); nil = ask the square.
local function blast_catches(world, lx, ly, ex, ey, kill2, pill_hit, solid)
  local emx = bit.rshift(math.floor(ex), 8)
  local emy = bit.rshift(math.floor(ey), 8)
  if pill_hit or solid or blast_square_solid(world, emx, emy) then
    return bit.rshift(math.floor(lx), 8) == emx
       and bit.rshift(math.floor(ly), 8) == emy
  end
  local dx, dy = ex - lx, ey - ly
  -- The lgm_blast_shape rule's area when this brain has the helper
  -- (U.lgm_open_blast_catches); else the 128 WU circle.
  if U.lgm_open_blast_catches then
    return U.lgm_open_blast_catches(dx, dy)
  end
  return dx * dx + dy * dy <= kill2
end

-- Does the base on (mx, my) stop shell `ob` for sure? See the header.
local function base_stops_for_sure(world, info, ob, mx, my)
  local e = world and world.base_at and world.base_at[my * 256 + mx]
  local b = e and e.base
  if not b then return false end
  if b._ally_only then return false end
  local owner = ob.owner or 255
  if owner == 255 then return U.base_stops_pill_shell() end
  if owner == info.player_number then
    return U.base_stops_tank_shell(world, b, U.tank_shell_on_boat(world))
  end
  if bit.band(ob.info or 0, OBJECT_HOSTILE) ~= 0 then
    if b.owner ~= "friendly" then return false end
    local sr = world and world._shell_rules
    local hit = (sr and sr.hit) or U.CLASSIC_BASE_HIT_ARMOUR
    return (b.health or 0) * BASE_BRAIN_ARMOUR_DIV > hit
  end
  if b.owner == "hostile" then return U.base_stops_tank_shell(world, b, false) end
  return false
end

-- lgm.c LGM_START_OFFSET: how far from the tank the engine puts the builder
-- down, towards his target. An engine fact, not a tuning value.
local LGM_START_OFFSET = 16

-- C integer division: the quotient with its fraction dropped (towards 0).
local function idiv_trunc(a, b)
  local q = a / b
  if q >= 0 then return math.floor(q) end
  return math.ceil(q)
end

-- The whole part of the square root of n (n >= 0), exact for any n below
-- 2^52.
local function isqrt(n)
  local r = math.floor(math.sqrt(n))
  while r * r > n do r = r - 1 end
  while (r + 1) * (r + 1) <= n do r = r + 1 end
  return r
end

-- M.lgm_start_pos(info, dest_mx, dest_my) -> x, y
--
-- Where the engine puts the builder down when he is sent to square
-- (dest_mx, dest_my): lgm.c lgmNewPrimaryRequest sets his target to the
-- square's centre and puts him on the tank (tankGetWorld), then
-- lgmApplyStartOffset moves him LGM_START_OFFSET towards the target:
--   dist = whole part of sqrt(dx^2 + dy^2), dx, dy = target - tank;
--   only when dist > LGM_START_OFFSET:
--     x = tank x + dx * LGM_START_OFFSET / dist (C division, towards 0),
--     y the same;
--   and not when he could not walk there: the tank's square, the square
--   the y part enters, and the square the x part enters from there must
--   all have a man speed above 0 (cpf_lgm_man_speed, the walk sim's view
--   of mapGetManSpeed). A tank on a boat skips that test
--   (lgmCheckTankBoat), so he always gets the offset there.
-- Otherwise he starts on the tank itself. World units.
function M.lgm_start_pos(info, dest_mx, dest_my)
  local x, y = info.tankx, info.tanky
  local dx = dest_mx * 256 + 128 - x
  local dy = dest_my * 256 + 128 - y
  local dist = isqrt(dx * dx + dy * dy)
  if dist <= LGM_START_OFFSET then return x, y end
  local nx = x + idiv_trunc(dx * LGM_START_OFFSET, dist)
  local ny = y + idiv_trunc(dy * LGM_START_OFFSET, dist)
  if not info.inboat and type(cpf_lgm_man_speed) == "function" then
    local bmx, bmy = bit.rshift(x, 8), bit.rshift(y, 8)
    local nbmx, nbmy = bit.rshift(nx, 8), bit.rshift(ny, 8)
    -- No answer (no pathfinder yet) counts as walkable.
    local function blocked(mx, my)
      local sp = cpf_lgm_man_speed(mx, my)
      return sp ~= nil and sp == 0
    end
    if blocked(bmx, bmy) then return x, y end
    if nbmy ~= bmy and blocked(bmx, nbmy) then return x, y end
    if nbmx ~= bmx and blocked(nbmx, nbmy) then return x, y end
  end
  return nx, ny
end

-- Reused across calls: the tanks a shell can end on, as flat triples
-- (x, y, player number). Our tank first.
local TANKS = {}

-- -------------------------------------------------------------------------
-- Our tank's track (C.LGM_SHELL_HULL_TRACK).
--
-- TRACK[2t-1], TRACK[2t] = our tank's world x, y at the end of sim tick t,
-- t = 1 .. n, from the c-sim (brain_worldsim.c) driving the tank along the
-- path steering follows: state.pf.path_chain, the chain builder_pool's
-- route_forecast reads. The chain is snapped to the tank as route_forecast
-- does (nearest waypoint, within BUILDER_POOL_RETURN_PREDICT_ROUTE_SNAP
-- tiles); the sim drives from the waypoint after the tank's own square (or
-- from the nearest waypoint when the tank is off the chain). After tick n the
-- tank stands at TRACK[n]. No usable chain, or an exe without
-- wsim_our_track: n = 0, and the caller keeps the tank where it is.
--
-- One c-sim run per tick and chain (memo below); steering replaces the chain
-- table only when a search completes, so a tick with a new chain after an
-- early caller runs at most twice.
-- -------------------------------------------------------------------------
local TRACK = {}
-- The c-sim keeps 64 ticks: LGM_SHELL_PREDICT_TICKS (63) moves plus the
-- expiry tick after them.
local TRACK_TICKS = 64
-- Most waypoints the sim gets: 64 ticks at road speed (16 WU) is 4 squares.
local TRACK_MAX_WP = 16
local track_memo = { tick = nil, chain = false, n = 0 }
-- The brain's state, for the tick and the nav chain. Set by M.update.
local track_state = nil

function M.set_track_state(state) track_state = state end

-- Forget the memo (tests).
function M.reset_track()
  track_memo.tick, track_memo.chain, track_memo.n = nil, false, 0
end

-- The long track (M.our_track_long): the whole builder trip, for the pill
-- shot prediction only. Its own table and memo, so M.our_track and its
-- users see the same 64 ticks as before.
local TRACK_LONG = {}
-- The C sim keeps WSIM_TRACK_LONG_MAX ticks (src/bolo/internal/
-- brain_worldsim.h): the longest trip seen (274) plus the lag shift.
local TRACK_LONG_MAX = 288
local long_memo = { tick = nil, chain = false, n = 0, ticks = 0, dmg = 0 }

-- Tests: make M.our_track (and M.our_track_long) give `n` points `pts`
-- (x1, y1, x2, y2, ...) on state st's tick (st.pf.path_chain must be a
-- table).
function M._test_track(st, n, pts)
  track_state = st
  for i = 1, 2 * n do TRACK[i] = pts[i]; TRACK_LONG[i] = pts[i] end
  track_memo.tick, track_memo.chain, track_memo.n = st.tick, st.pf.path_chain, n
  long_memo.tick, long_memo.chain, long_memo.n = st.tick, st.pf.path_chain, n
  long_memo.ticks = TRACK_LONG_MAX
end

-- The sim's path from the nav chain, snapped to the tank (see above): at
-- most max_wp waypoints. nil when there is no usable chain.
local function track_path(world, info, chain, max_wp)
  local nwp = chain and math.floor(#chain / 2) or 0
  if nwp < 1 then return nil end
  if not (world and world.pills) then return nil end
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)
  local best_i, best_d = nil, math.huge
  for i = 1, nwp do
    local dx = chain[2 * i - 1] - tmx
    local dy = chain[2 * i] - tmy
    local d = dx * dx + dy * dy
    if d < best_d then best_d, best_i = d, i end
  end
  local snap = C.BUILDER_POOL_RETURN_PREDICT_ROUTE_SNAP or 2
  if best_d > snap * snap then return nil end
  local first = (best_d == 0) and best_i + 1 or best_i
  if first > nwp then return nil end
  local path = {}
  for i = first, math.min(nwp, first + max_wp - 1) do
    path[#path + 1] = chain[2 * i - 1]
    path[#path + 1] = chain[2 * i]
  end
  return path
end

-- M.our_track(world, info) -> n, TRACK
function M.our_track(world, info)
  local st = track_state
  if not st then return 0, TRACK end
  local now = st.tick or 0
  local chain = st.pf and st.pf.path_chain
  local m = track_memo
  if m.tick == now and m.chain == chain then return m.n, TRACK end
  m.tick, m.chain, m.n = now, chain, 0
  if not (chain and math.floor(#chain / 2) >= 1) then return 0, TRACK end
  if type(rawget(_G, "wsim_our_track")) ~= "function" then return 0, TRACK end
  local path = track_path(world, info, chain, TRACK_MAX_WP)
  if not path then return 0, TRACK end
  wsim.snapshot(world, info, path, nil)
  -- Real speed: a still or slow tank covers far less ground than terrain
  -- speed from tick 1. The snapshot's clear turned it off; turn it off
  -- again after the run so no later wsim caller sees it.
  wsim.set_real_speed(true, info)
  -- C.BUILDER_CERTAIN_DEATH_TURN_TRACK: the tank turns from its heading
  -- at the terrain's turn rate (and the turn speed cap), as in
  -- M.our_track_long. Off: it heads straight down the path.
  local turn = C.BUILDER_CERTAIN_DEATH_TURN_TRACK
  if turn then wsim.set_real_turn(true, info) end
  wsim.run(TRACK_TICKS)
  if turn then wsim.set_real_turn(false) end
  wsim.set_real_speed(false)
  local n = wsim.our_track(TRACK_TICKS, TRACK)
  m.n = n or 0
  return m.n, TRACK
end

-- M.our_track_long(world, info, ticks) -> n, TRACK_LONG: as M.our_track,
-- over `ticks` ticks (at most TRACK_LONG_MAX): the whole builder trip, for
-- the pill shot prediction (C.BUILDER_HOLD_UNDER_PILL_FIRE). The sim gets
-- the whole chain (at most WSIM_MAX_PATH, 256 waypoints, brain_worldsim.h),
-- not TRACK_MAX_WP: a long trip can drive past 4 squares. One run per tick
-- and chain; a later call that wants more ticks runs again.
function M.our_track_long(world, info, ticks)
  local st = track_state
  if not st then return 0, TRACK_LONG end
  if ticks > TRACK_LONG_MAX then ticks = TRACK_LONG_MAX end
  local now = st.tick or 0
  local chain = st.pf and st.pf.path_chain
  -- C.BUILDER_SEND_NAV_LOCK_GUARD: a chain traced for another goal (the new
  -- goal's search is still running) is not the path steering will drive:
  -- no track, the tank stands (g06 bot2 t=7278: the attack_pill chain to
  -- the tank's own square made a 237-tick lock there).
  if C.BUILDER_SEND_NAV_LOCK_GUARD and chain and st.pf.chain_goal_kind then
    local sg = st.goal
    if not sg or sg.kind ~= st.pf.chain_goal_kind or sg.target_id ~= st.pf.chain_goal_tid then
      if st._stale_chain_log ~= now then
        st._stale_chain_log = now
        print2(string.format("TRACK_STALE_CHAIN t=%d chain=%s#%s goal=%s#%s -> no track",
               now, tostring(st.pf.chain_goal_kind), tostring(st.pf.chain_goal_tid),
               tostring(sg and sg.kind), tostring(sg and sg.target_id)))
      end
      return 0, TRACK_LONG
    end
  end
  local m = long_memo
  if m.tick == now and m.chain == chain and m.ticks >= ticks then return m.n, TRACK_LONG end
  m.tick, m.chain, m.n, m.ticks, m.dmg = now, chain, 0, ticks, 0
  if not (chain and math.floor(#chain / 2) >= 1) then return 0, TRACK_LONG end
  if type(rawget(_G, "wsim_our_track_long")) ~= "function" then return 0, TRACK_LONG end
  local path = track_path(world, info, chain, 256)
  if not path then return 0, TRACK_LONG end
  wsim.snapshot(world, info, path, nil)
  wsim.set_real_speed(true, info)
  wsim.set_real_turn(true, info)   -- the tank turns from its heading
  local r = wsim.run(ticks)
  wsim.set_real_turn(false)
  wsim.set_real_speed(false)
  local n = wsim.our_track_long(ticks, TRACK_LONG)
  m.n = n or 0
  m.dmg = (type(r) == "table" and r.damage) or 0
  return m.n, TRACK_LONG
end

-- The tank armour the last M.our_track_long run lost to pill fire (the
-- c-sim's damage model): the planned path's cost for the steer choice.
function M.our_track_long_damage() return long_memo.dmg or 0 end

-- C.BUILDER_SEND_GOAL_END_TRACK (Andrew 2026-12-17, ex20_pdt_dodge brain
-- t=9005): the send hands over the pill that the tank's build goal is
-- for, so the tank drops that goal on the next tick and drives on for
-- the next one. The nav chain (the build goal's) is then not what the
-- tank drives: in the arena it braked to park one square west, while
-- the real tank turned back to attack_tank and drove on south-west at
-- 4 to 7 wu a tick (84 wu off the chain's track 31 ticks later). The
-- track here is a dead reckoning instead: the c-sim's hold keys (no turn,
-- no accelerate or brake key; brain_worldsim.c wsim_hold_step) from the
-- tank's real speed and heading, with the engine's building nudge.
-- M.our_track_hold(world, info, ticks) -> n, TRACK_HOLD; one run per tick.
local TRACK_HOLD = {}
local hold_memo = { tick = nil, n = 0, ticks = 0, dmg = 0 }
function M.our_track_hold(world, info, ticks)
  local st = track_state
  if not st then return 0, TRACK_HOLD end
  if ticks > TRACK_LONG_MAX then ticks = TRACK_LONG_MAX end
  local now = st.tick or 0
  local m = hold_memo
  if m.tick == now and m.ticks >= ticks then return m.n, TRACK_HOLD end
  m.tick, m.n, m.ticks, m.dmg = now, 0, ticks, 0
  if type(rawget(_G, "wsim_our_track_long")) ~= "function" then return 0, TRACK_HOLD end
  if not (world and world.pills) then return 0, TRACK_HOLD end
  wsim.snapshot(world, info, nil, nil)
  wsim.set_real_speed(true, info)
  wsim.set_real_turn(true, info)
  if not wsim.set_hold_keys(true, 0, 0, info) then
    wsim.set_real_turn(false)
    wsim.set_real_speed(false)
    return 0, TRACK_HOLD
  end
  local r = wsim.run(ticks)
  wsim.set_hold_keys(false)
  wsim.set_real_turn(false)
  wsim.set_real_speed(false)
  local n = wsim.our_track_long(ticks, TRACK_HOLD)
  m.n = n or 0
  m.dmg = (type(r) == "table" and r.damage) or 0
  return m.n, TRACK_HOLD
end
-- Tests: make M.our_track_hold give `n` points `pts` on state st's tick.
function M._test_hold_track(st, n, pts)
  track_state = st
  for i = 1, 2 * n do TRACK_HOLD[i] = pts[i] end
  hold_memo.tick, hold_memo.n, hold_memo.ticks, hold_memo.dmg = st.tick, n, TRACK_LONG_MAX, 0
end

-- The build goals a pill send ends (C.BUILDER_SEND_GOAL_END_TRACK): the
-- tank carries the pill for them, and the send hands over its last one.
local GOAL_END_KINDS = { place_pill_strategic = true, pill_place = true }
local function send_ends_goal(state, info, job)
  local g = state and state.goal
  return job == "pill" and g ~= nil and GOAL_END_KINDS[g.kind] == true
         and (tonumber(info.carried_pills) or 1) <= 1
end
M._send_ends_goal = send_ends_goal   -- unit tests

-- M.cand_track(world, info, cand, ticks) -> n, trk, damage: the c-sim run
-- of our tank (real speed and turn: it starts on its heading and speed)
-- along steer candidate cand.path (x1, y1, ... squares) for `ticks` ticks;
-- after it, or when it arrives, the tank stands.
-- The track is kept on the candidate (cand.trk); damage is the armour the
-- run lost to pill fire.
function M.cand_track(world, info, cand, ticks)
  if ticks > TRACK_LONG_MAX then ticks = TRACK_LONG_MAX end
  cand.trk = cand.trk or {}
  if type(rawget(_G, "wsim_our_track_long")) ~= "function" then return 0, cand.trk, 0 end
  wsim.snapshot(world, info, cand.path, nil)
  wsim.set_real_speed(true, info)
  wsim.set_real_turn(true, info)   -- the tank turns from its heading
  local r = wsim.run(ticks)
  wsim.set_real_turn(false)
  wsim.set_real_speed(false)
  local n = wsim.our_track_long(ticks, cand.trk) or 0
  return n, cand.trk, (type(r) == "table" and r.damage) or 0
end

-- Does shell `ob`'s straight path over `moves` ticks come within `near` WU
-- of (px, py)? The closest point of the segment, in world units.
local function shell_path_near(ob, px, py, moves, near)
  local vx =  U.bsin_f(ob.angle or 0) * C.SHELL_SPEED * moves
  local vy = -U.bcos_f(ob.angle or 0) * C.SHELL_SPEED * moves
  local dx, dy = px - ob.x, py - ob.y
  local l2 = vx * vx + vy * vy
  local u = 0
  if l2 > 0 then
    u = (dx * vx + dy * vy) / l2
    if u < 0 then u = 0 elseif u > 1 then u = 1 end
  end
  local ex, ey = dx - vx * u, dy - vy * u
  return ex * ex + ey * ey <= near * near
end

-- -------------------------------------------------------------------------
-- One shell's flight to its end, and the builder test at that end
-- (lgm_certain_death, M.pill_shot_predict).
--
-- cx: the check (world, info, N, KILL2, TANK_HIT2, man_at, nw, dwell,
-- home_x, home_y, ew, trk_n, nt, rewind_max, dest_mx, dest_my; lag: the
-- ticks his errand starts after errand tick 0 (M.pill_shot_predict's lag);
-- quiet: no LGM_HULL_TRACK line; miss: nil, or a table that keeps the
-- nearest blast that did not catch him). ob: a shell (x, y, angle, life,
-- owner, idnum) as it stands on errand tick `off` (0 = now). hp: nil = the
-- float step of its angle (a shell in the air: the snapshot's 8-bit angle);
-- else { xs, ys, ax, ay }, the engine's 1/256 steps (utilCalcDistanceHP)
-- and accumulators (shellAdvance1Tick, shells.c). Returns the hit, or nil.
-- -------------------------------------------------------------------------
local CD_CX = {}

-- Our tank's place on errand tick e from track TRACK (trk_n points,
-- trk_n > 0): TRACK[e], or its last point after tick trk_n. Errand tick 0
-- (or before) is now: the tank stands where it is (TANKS[1], TANKS[2]); the
-- track starts at tick 1. A shell with life 0 ends on errand tick 0
-- (fly_shell's expiry test(life) with the engine walk), and k = 0 read
-- TRACK[-1] = nil (hvm14 brain crashes, danger.lua:1655). A point the track
-- does not hold falls back to the same place.
local function track_point(TRACK, trk_n, e)
  if e >= 1 then
    local k = (e <= trk_n) and e or trk_n
    local x, y = TRACK[2 * k - 1], TRACK[2 * k]
    if x and y then return x, y end
  end
  return TANKS[1], TANKS[2]
end

-- C.PLACE_NUDGE_SIM (Andrew 2026-12-17, ex20_pdt_dodge engine t=18010):
-- the pill his job puts down (or repairs) is solid, and the engine pushes
-- our tank out of it when the tank's circle overlaps its square
-- (tankNudgeCircleCore; fast_setup.nudge_circle). A shell predicted to hit
-- the tank on its track can then miss the pushed tank, fly on, and hit
-- the new pill next to him. The push moves the tank, and its later moves
-- start from where the push left it, so the push carries on to the rest of
-- the track (the offset). Returns n, track: our tank's points for errand
-- ticks 1 .. n (n = max(trk_n, need)); on each tick the pill stands
-- (EW.dest_pill(e - lag)) and the tank's circle overlaps its square, the
-- point is pushed out. Returns nil when no point moves. R, iters: the
-- tank_hit_radius and tank_nudge_iterations rules.
local NUDGE_TRK = {}
local function place_nudge_track(world, trk_n, trk, need, lag, R, iters)
  if not (EW.after_pill and (EW.nw or 0) >= 1 and EW.dmx) then return nil end
  local FS = require("fast_setup")
  local dmx, dmy = EW.dmx, EW.dmy
  local minx, miny = dmx * 256, dmy * 256
  local base = FS.solid_fn(world)
  local function solid(mx, my)
    return (mx == dmx and my == dmy) or base(mx, my)
  end
  local R2 = R * R
  local n = math.max(trk_n, need)
  local any = false
  local ox, oy = 0, 0
  for e = 1, n do
    local tx, ty = track_point(trk, trk_n, e)
    local x, y = tx + ox, ty + oy
    if EW.dest_pill(e - lag, dmx, dmy) then
      local qx = x < minx and minx or (x > minx + 256 and minx + 256 or x)
      local qy = y < miny and miny or (y > miny + 256 and miny + 256 or y)
      if (x - qx) ^ 2 + (y - qy) ^ 2 < R2 then
        local nx, ny, moved = FS.nudge_circle(x, y, R, iters, solid)
        if moved then
          any = true
          x, y = nx, ny
          ox, oy = x - tx, y - ty
        end
      end
    end
    NUDGE_TRK[2 * e - 1], NUDGE_TRK[2 * e] = x, y
  end
  if not any then return nil end
  return n, NUDGE_TRK
end
M._place_nudge_track = place_nudge_track   -- unit tests

local function fly_shell(cx, ob, off, hp)
  local world, info, N = cx.world, cx.info, cx.N
  local man_at, nw, dwell = cx.man_at, cx.nw, cx.dwell
  local home_x, home_y = cx.home_x, cx.home_y
  local ew, trk_n, nt, lag = cx.ew, cx.trk_n, cx.nt, cx.lag or 0
  local TRACK = cx.trk or TRACK
  local KILL2, TANK_HIT2 = cx.KILL2, cx.TANK_HIT2
  local MARGIN2, TMARGIN2 = cx.MARGIN2, cx.TMARGIN2
  local life = ob.life
  local known_life = type(life) == "number" and life >= 0
  local moves = (known_life and life <= N) and life or N
  -- A pill's shell: r = 0 only. A tank's shell: every r = 1 .. r_hi.
  local r_lo, r_hi = 0, 0
  if (ob.owner or 255) ~= 255 then r_lo, r_hi = 1, cx.rewind_max end
  local vx =  U.bsin_f(ob.angle or 0) * C.SHELL_SPEED
  local vy = -U.bcos_f(ob.angle or 0) * C.SHELL_SPEED
  local sx, sy = ob.x + 0.0, ob.y + 0.0
  local xs, ys, ax, ay
  if hp then xs, ys, ax, ay = hp[1], hp[2], hp[3], hp[4] end
  local src = shell_src(ob)
  local ended = false
  -- C.PILL_SHOT_PRED_FIRE_SQUARE: a predicted pill shot (hp) is
  -- tested on the square it stands on after its fire tick too (t = 0, no
  -- move): the engine tests the shell there. Its own pill does not stop it.
  local t_lo = 1
  local own_pill
  if hp and C.PILL_SHOT_PRED_FIRE_SQUARE then
    t_lo = 0
    own_pill = world and world.pills and world.pills[ob.idnum]
  end
  -- The builder test for a blast at (ex, ey) on flight tick t (errand tick
  -- off + t): a kill when any rewind r_lo .. r_hi kills him. lx, ly are his
  -- place at that r. His own errand clock runs `lag` ticks behind.
  -- tcx, tcy: for a hit on our tank ("tank", "tank_near"), its track
  -- point on that tick (C.BUILDER_SEND_MARGIN_EXACT).
  local exact = MARGIN2 and C.BUILDER_SEND_MARGIN_EXACT
  local function test(t, ex, ey, how, tcx, tcy)
    if cx.probe or cx.clear_scan then return nil end
    local e = off + t
    cx.end_x, cx.end_y, cx.end_t = ex, ey, e
    local sq_hit = how == "pill" or how == "wall" or how == "terrain"
    local solid = ew and EW.dest_solid(e - lag, ex, ey)
    for r = r_lo, r_hi do
      local lx, ly = man_at(nw, dwell, e - r - lag, home_x, home_y)
      local caught = lx and blast_catches(world, lx, ly, ex, ey, KILL2, sq_hit, solid)
      if lx and not caught and MARGIN2 and (lx - ex) ^ 2 + (ly - ey) ^ 2 <= MARGIN2 then
        if not exact then
          caught = true
        elseif sq_hit or solid
               or blast_square_solid(world, bit.rshift(math.floor(ex), 8),
                                     bit.rshift(math.floor(ey), 8)) then
          -- C.BUILDER_SEND_MARGIN_EXACT (a): a blast on a solid square
          -- kills only a builder on that square (lgm.c lgmBlastCatches):
          -- no margin.
          caught = false
        elseif tcx then
          -- (b) a hit on our tank: the margin is for the real tank off
          -- its track and for his own steps off his plan, and the shell
          -- lands on the tank's side toward the shooter. A builder behind
          -- the tank's centre along the shell's flight, and leaving it
          -- (not nearer the centre than a tick before), gets no margin,
          -- only the blast area. One walking back into the tank does: he
          -- walks toward the blast (panic_drop_tank_shell).
          local behind = (lx - tcx) * vx + (ly - tcy) * vy > 0
          if behind then
            local px, py = man_at(nw, dwell, e - r - lag - 1, home_x, home_y)
            if px and (lx - tcx) ^ 2 + (ly - tcy) ^ 2
                      < (px - tcx) ^ 2 + (py - tcy) ^ 2 then
              behind = false
            end
          end
          caught = not behind
        else
          caught = true                     -- (c) open ground: unchanged
        end
      end
      if caught then
        local h = { t = e, sx = ex, sy = ey, lx = lx, ly = ly, src = src,
                 how = how, solid = (how == "wall" or how == "pill"
                                     or how == "base" or how == "terrain"),
                 walk_n = nw, home = ew and EW.how or nil,
                 job = ew and EW.job or nil,
                 rewind = (r_lo == r_hi) and tostring(r)
                          or string.format("%d of %d..%d", r, r_lo, r_hi) }
        if trk_n > 0 and not cx.quiet then
          -- Our predicted hull point at the end tick, for the log.
          h.tracked, h.shell_id = true, ob.idnum
          h.hull_x, h.hull_y = track_point(TRACK, trk_n, e)
          print2(string.format(
            "LGM_HULL_TRACK t=%s dest=(%d,%d) shell=#%s end=+%dt %s at (%.0f,%.0f) hull=(%d,%d) builder=(%.0f,%.0f) track=%dt",
            tostring(track_memo.tick), cx.dest_mx, cx.dest_my, tostring(ob.idnum),
            e, tostring(how), ex, ey, h.hull_x, h.hull_y, lx, ly, trk_n))
        end
        return h
      end
      local m = cx.miss
      if lx and m then
        local dx, dy = lx - ex, ly - ey
        local d = math.sqrt(dx * dx + dy * dy)
        if not m.d or d < m.d then
          m.d, m.e, m.ob, m.off, m.how = d, e, ob, off, how
        end
      end
    end
    return nil
  end
  for t = t_lo, moves do
    if t == 0 then
      -- C.PILL_SHOT_PRED_FIRE_SQUARE: where it stands now.
    elseif xs then
      -- shellAdvance1Tick: whole world units out of the 1/256 accumulators.
      ax, ay = ax + xs, ay + ys
      local mx_, my_ = math.floor(ax / 256), math.floor(ay / 256)
      ax, ay = ax - mx_ * 256, ay - my_ * 256
      sx, sy = sx + mx_, sy + my_
    else
      sx = sx + vx
      sy = sy + vy
    end
    if sx < 0x100 or sx > 0xFEFF or sy < 0x100 or sy > 0xFEFF then
      cx.end_x, cx.end_y, cx.end_t = sx, sy, off + t
      ended = true
      break
    end
    local smx = bit.rshift(math.floor(sx), 8)
    local smy = bit.rshift(math.floor(sy), 8)
    local cx_, cy_ = smx * 256 + 128, smy * 256 + 128
    local e = off + t
    local hit, how = false, nil
    -- (1) a live pill on the square.
    local lst = world and world.pill_at and world.pill_at[smy * 256 + smx]
    if lst then
      for i = 1, #lst do
        local p = lst[i].pill
        if p and (p.health or 0) > 0 and not p.in_tank and p ~= own_pill then
          hit, how = true, "pill"
          break
        end
      end
    end
    -- With the engine walk: the pill his job puts down or repairs.
    if not hit and ew and EW.dest_pill(e - lag, smx, smy) then
      hit, how = true, "pill"
    end
    if hit then
      local h = test(t, cx_, cy_, how)
      if h then return h end
      ended = true
      break
    end
    -- (2) any tank but the shooter's. Our tank (i == 0) stands at its
    -- track point for errand tick e when there is a track.
    local htx, hty
    for i = 0, nt - 1 do
      if TANKS[i * 3 + 3] ~= ob.owner then
        local tx, ty = TANKS[i * 3 + 1], TANKS[i * 3 + 2]
        if i == 0 and trk_n > 0 then
          tx, ty = track_point(TRACK, trk_n, e)
        end
        local hx = sx - tx
        local hy = sy - ty
        local d2 = hx * hx + hy * hy
        if d2 < TANK_HIT2 then
          hit = true
          how = (i == 0) and "tank" or ("tank_p" .. tostring(TANKS[i * 3 + 3]))
          if i == 0 then htx, hty = tx, ty end
          break
        end
        -- C.BUILDER_SEND_STEER_MARGIN_TANK: near our tank's track the real
        -- tank may be in its way: a blast here too, and the shell flies on.
        if i == 0 and TMARGIN2 and d2 < TMARGIN2 then
          local h = test(t, sx, sy, "tank_near", tx, ty)
          if h then return h end
        end
      end
    end
    if hit then
      -- C.BUILDER_SIM_TANK_MOVE (knock_track): the tick it hits our tank.
      if cx.probe then
        if how == "tank" then return { t = e, knock = true } end
        return nil
      end
      local h = test(t, sx, sy, how, htx, hty)
      if h then return h end
      ended = true
      break
    end
    -- (3) a base that stops it; (4) a wall, or with
    -- C.BLAST_TERRAIN_SQUARE_HIT a forest or a boat (not on a base
    -- square).
    local on_base = world and world.base_at and world.base_at[smy * 256 + smx]
    if on_base and base_stops_for_sure(world, info, ob, smx, smy) then
      local h = test(t, cx_, cy_, "base")
      if h then return h end
      ended = true
      break
    end
    if not on_base then
      local tt = U.ttype(smx, smy)
      -- With the engine walk: the target square as his job leaves it
      -- (EW.dest_tt; a farmed forest is grass, and a shell flies over).
      if ew then tt = EW.dest_tt(e - lag, smx, smy, tt) end
      if tt == C.T_BUILDING or tt == C.T_HALFBUILD then
        local h = test(t, cx_, cy_, "wall")
        if h then return h end
        ended = true
        break
      end
      -- C.SHELL_PRED_FOREST_CLEAR: a forest or boat square an earlier
      -- shell hit is grass or river now (shells.c mapSetPos): a shell that
      -- comes later flies over it. A shell on the same tick still stops.
      local key = smy * 256 + smx
      local cl = cx.cleared
      if (tt == C.T_FOREST or tt == C.T_BOAT) and C.BLAST_TERRAIN_SQUARE_HIT
         and not (cl and cl[key] and e > cl[key]) then
        local out = cx.clear_out
        if out and (not out[key] or e < out[key]) then out[key] = e end
        local h = test(t, cx_, cy_, "terrain")
        if h then return h end
        ended = true
        break
      end
    end
  end
  -- (5) end of life, one tick after the last move, where it stands.
  -- With the engine walk, also on the tick of the last move: the
  -- server's builder check for an end of life (log_BuilderCheck,
  -- helm100c_g016 frames 893 and 3330) tested him where the brain saw
  -- him on that tick.
  if not ended and known_life and life <= N then
    if ew then
      local h = test(life, sx, sy, "expiry")
      if h then return h end
    end
    local h = test(life + 1, sx, sy, "expiry")
    if h then return h end
  end
  return nil
end

-- -------------------------------------------------------------------------
-- C.SHELL_PRED_FOREST_CLEAR: the squares the shells in the air clear
-- -------------------------------------------------------------------------
-- A shell that hits a forest square turns it to grass, and one that hits a
-- boat turns it to river (shells.c shellsCalcCollision, mapSetPos). A later
-- shell on the same line then flies on over that square. The scan flies
-- every shell in the air with no builder test and keeps, for each forest or
-- boat square a shell ends on, the first errand tick it ends there. The
-- next scan flies them again with those squares clear after those ticks,
-- until the set stays the same (one scan for each shell at most). The send
-- check then flies its shells with cx.cleared set (fly_shell). Returns the
-- set (my * 256 + mx = errand tick), or nil when there is nothing to clear.
local function same_clears(a, b)
  if not a or not b then return a == b end
  for k, v in pairs(a) do if b[k] ~= v then return false end end
  for k in pairs(b) do if a[k] == nil then return false end end
  return true
end

local function scan_clears(cx, objs)
  cx.cleared = nil
  if not (C.SHELL_PRED_FOREST_CLEAR and C.BLAST_TERRAIN_SQUARE_HIT and objs) then
    return nil
  end
  local n = 0
  for _, ob in ipairs(objs) do
    if ob.type == OBJECT_SHOT then n = n + 1 end
  end
  if n < 2 then return nil end
  local cur
  cx.clear_scan = true
  for _ = 1, n do
    local out = {}
    cx.clear_out, cx.cleared = out, cur
    for _, ob in ipairs(objs) do
      if ob.type == OBJECT_SHOT then fly_shell(cx, ob, 0, nil) end
    end
    if next(out) == nil then out = nil end
    if same_clears(out, cur) then break end
    cur = out
  end
  cx.clear_scan, cx.clear_out = nil, nil
  cx.cleared = cur
  return cur
end
M._scan_clears = scan_clears

-- -------------------------------------------------------------------------
-- C.BUILDER_SIM_TANK_MOVE (1): the push a shell in the air gives our tank
-- when it hits it (tank.c tankShellKnockback, WinBolo push: tank_slide_mac
-- off). The hit sets bump = utilCalcDistance(shell angle, tank_slide_step)
-- * 512 (a new hit replaces the push); each tick after it the tank moves
-- bump >> 9 (sign kept, tankBumpStep) and the magnitude loses
-- (m >> tank_bump_decay_shift) + 1 (tankBumpDecay). The brain is not sent
-- these two rules: their classic values (tank.h), as brain_worldsim.c's.
-- M.set_rules reads rules.tank_slide_step / rules.tank_bump_decay_shift.
-- -------------------------------------------------------------------------
local TANK_SLIDE_STEP = 32        -- tank.h TANK_SLIDE
local TANK_BUMP_DECAY_SHIFT = 2   -- tank.h TANK_BUMP_DECAY_SHIFT
local KN_CX = {}
local KN_T, KN_A = {}, {}
local KTRK_CD, KTRK_P, KTRK_BO, KTRK_N = {}, {}, {}, {}

local function bump_move(b)
  if b >= 0 then return bit.rshift(b, 9) end
  return -bit.rshift(-b, 9)
end

local function bump_decay(b)
  local m = (b >= 0) and b or -b
  m = m - (bit.rshift(m, TANK_BUMP_DECAY_SHIFT) + 1)
  if m <= 0 then return 0 end
  return (b >= 0) and m or -m
end

-- out = track trk (trk_n points; still at (sx, sy) with none, at its last
-- point after it) plus the pushes of the nh hits KN_T / KN_A (tick, shell
-- angle). A hit on tick t moves the tank from tick t + 1. The track runs
-- to tick lmin at least, and on until the push has died out. Returns its
-- length.
local function knock_fill(trk_n, trk, sx, sy, nh, lmin, out)
  local ox, oy, bx, by = 0, 0, 0, 0
  -- Past the last hit's push too.
  for i = 1, nh do
    if KN_T[i] + 1 > lmin then lmin = KN_T[i] + 1 end
  end
  local t = 0
  while true do
    t = t + 1
    for i = 1, nh do
      if KN_T[i] == t - 1 then
        local dx, dy = eng_step(KN_A[i], TANK_SLIDE_STEP)
        bx, by = dx * 512, dy * 512
      end
    end
    ox, oy = ox + bump_move(bx), oy + bump_move(by)
    bx, by = bump_decay(bx), bump_decay(by)
    local x, y = sx, sy
    if trk_n > 0 then
      local k = (t <= trk_n) and t or trk_n
      x, y = trk[2 * k - 1], trk[2 * k]
    end
    out[2 * t - 1], out[2 * t] = x + ox, y + oy
    if t >= lmin and t >= trk_n and bx == 0 and by == 0 then return t end
  end
end

-- knock_track(world, info, nt, trk_n, trk, lmin, out, ew) -> n, out, nh:
-- the shells in the air flown at our tank's track (fly_shell, every end it
-- has; TANKS[1 .. nt] filled): the one that hits it first pushes the track,
-- then the rest fly at the pushed track, until no shell hits it. nh = 0:
-- no hit, and trk_n, trk come back unchanged.
local function knock_track(world, info, nt, trk_n, trk, lmin, out, ew)
  local objs = info.objects
  if not objs then return trk_n, trk, 0 end
  local cx = KN_CX
  cx.world, cx.info, cx.N = world, info, C.LGM_SHELL_PREDICT_TICKS or 63
  cx.TANK_HIT2 = (C.TANK_HIT_RADIUS_WU or 112) ^ 2
  cx.KILL2, cx.MARGIN2, cx.TMARGIN2 = 0, nil, nil
  cx.nt, cx.ew, cx.lag, cx.quiet, cx.miss, cx.rewind_max = nt, ew, 0, true, nil, 1
  cx.probe = true
  local sx, sy = info.tankx, info.tanky
  local nh, n = 0, nil
  local used = nil
  while true do
    if nh == 0 then
      cx.trk, cx.trk_n = trk, trk_n
      if trk_n <= 0 then
        n = knock_fill(0, trk, sx, sy, 0, 1, out)
        cx.trk, cx.trk_n = out, n
      end
    else
      cx.trk, cx.trk_n = out, n
    end
    local best, bi = nil, nil
    for i, ob in ipairs(objs) do
      if ob.type == OBJECT_SHOT and not (used and used[i]) then
        local h = fly_shell(cx, ob, 0, nil)
        if h and (not best or h.t < best) then best, bi = h.t, i end
      end
    end
    if not best then break end
    used = used or {}
    used[bi] = true
    nh = nh + 1
    KN_T[nh], KN_A[nh] = best, objs[bi].angle or 0
    n = knock_fill(trk_n, trk, sx, sy, nh, lmin, out)
  end
  cx.probe = nil
  cx.trk = nil
  if nh == 0 then return trk_n, trk, 0 end
  return n, out, nh
end
-- Tests: knock_track with our tank (and no other) in TANKS.
function M._knock_test(world, info, trk_n, trk, lmin, out)
  TANKS[1], TANKS[2], TANKS[3] = info.tankx, info.tanky, info.player_number
  return knock_track(world, info, 1, trk_n, trk, lmin, out, nil)
end

-- job (C.BUILDER_CERTAIN_DEATH_ENGINE_WALK): the job he goes to do, a
-- JOB_KIND name ("farm", "road", "wall", "boat", "mine", "pill", "repair",
-- "rebuild", "topup"). nil: not known (see JOB_KIND).
function M.lgm_certain_death(world, info, dest_mx, dest_my, job)
  local objs = info.objects
  if not objs then return nil end
  local any = false
  for _, ob in ipairs(objs) do
    if ob.type == OBJECT_SHOT then any = true; break end
  end
  if not any then return nil end

  local N = C.LGM_SHELL_PREDICT_TICKS or 63
  local KILL = C.LGM_SHELL_KILL_RADIUS_WU or 128
  local KILL2 = KILL * KILL
  local TANK_HIT2 = (C.TANK_HIT_RADIUS_WU or 112) ^ 2
  -- The walk starts where the engine puts him down (M.lgm_start_pos), in
  -- world units. A game built before cpf_lgm_walk_path_wu existed starts
  -- him on the tank square's centre, as before.
  -- With no step at all (nw == 0) he stands where he was put down.
  local nw
  local home_x, home_y = info.tankx, info.tanky
  -- C.BUILDER_CERTAIN_DEATH_ENGINE_WALK: the engine's walk (see the knob).
  local ew = C.BUILDER_CERTAIN_DEATH_ENGINE_WALK
             and type(cpf_lgm_walk_path_wu) == "function"
  local dwell = C.LGM_BUILD_TIME or 20
  if ew then
    -- The walk out, the stand, the job and the walk home: EW.begin.
    nw, home_x, home_y, dwell = EW.begin(world, info, dest_mx, dest_my, N, job)
  elseif type(cpf_lgm_walk_path_wu) == "function" then
    home_x, home_y = M.lgm_start_pos(info, dest_mx, dest_my)
    nw = cpf_lgm_walk_path_wu(home_x, home_y, dest_mx, dest_my, dest_mx, dest_my,
                              N, C.BUILDER_POOL_LGM_STUCK_TICKS or 150, WALK)
  else
    nw = cpf_lgm_walk_path(bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8),
                           dest_mx, dest_my, dest_mx, dest_my,
                           N, C.BUILDER_POOL_LGM_STUCK_TICKS or 150, WALK)
  end
  local rewind_max = math.max(1, math.floor(C.BUILDER_CERTAIN_DEATH_REWIND_MAX or 1))
  -- The engine's stand and walk home (EW.man_at): every job stands
  -- rules.lgm_build_ticks, and he walks home at where the tank will be.
  local man_at = ew and ew_man_at_cd or man_at_cd
  -- C.BUILDER_CERTAIN_DEATH_OUT_AT_SEND: out at his start place on errand
  -- tick 0, so a tank's shell that lands on tick 1 (r = 1) is tested on him.
  if C.BUILDER_CERTAIN_DEATH_OUT_AT_SEND then
    man_at = ew and ew_man_at_cd_out or man_at_cd_out
  end

  -- C.LGM_SHELL_HULL_TRACK: our tank moves on its nav path, when a shell
  -- not ours flies near it. trk_n = 0 keeps it where it is.
  local trk_n = 0
  if C.LGM_SHELL_HULL_TRACK then
    local near = C.LGM_SHELL_HULL_TRACK_NEAR_WU or 768
    for _, ob in ipairs(objs) do
      if ob.type == OBJECT_SHOT and (ob.owner or 255) ~= info.player_number then
        local life = ob.life
        local mv = (type(life) == "number" and life >= 0 and life <= N) and life or N
        if shell_path_near(ob, info.tankx, info.tanky, mv, near) then
          trk_n = M.our_track(world, info)
          break
        end
      end
    end
  end

  local nt = 1
  TANKS[1], TANKS[2], TANKS[3] = info.tankx, info.tanky, info.player_number
  for _, ob in ipairs(objs) do
    if ob.type == OBJECT_TANK and ob.x and ob.y then
      TANKS[nt * 3 + 1], TANKS[nt * 3 + 2], TANKS[nt * 3 + 3] = ob.x, ob.y, ob.idnum
      nt = nt + 1
    end
  end

  -- C.BUILDER_SIM_TANK_MOVE: a shell that hits our tank pushes its track.
  local ktrk = nil
  if C.BUILDER_SIM_TANK_MOVE then
    local kn, kt, nh = knock_track(world, info, nt, trk_n, TRACK, N + 1, KTRK_CD, ew)
    if nh > 0 then
      trk_n, ktrk = kn, kt
      if ew then EW.trk_n, EW.trk = kn, kt end
    end
  end

  local cx = CD_CX
  cx.trk = ktrk
  cx.world, cx.info, cx.N, cx.KILL2, cx.TANK_HIT2 = world, info, N, KILL2, TANK_HIT2
  cx.man_at, cx.nw, cx.dwell, cx.home_x, cx.home_y = man_at, nw, dwell, home_x, home_y
  cx.ew, cx.trk_n, cx.nt, cx.rewind_max = ew, trk_n, nt, rewind_max
  cx.dest_mx, cx.dest_my, cx.lag, cx.quiet, cx.miss = dest_mx, dest_my, 0, false, nil
  -- C.SHELL_PRED_FOREST_CLEAR: the forest and boat squares they clear.
  scan_clears(cx, objs)
  for _, ob in ipairs(objs) do
    if ob.type == OBJECT_SHOT then
      local h = fly_shell(cx, ob, 0, nil)
      if h then cx.cleared = nil; return h end
    end
  end
  cx.cleared = nil
  return nil
end

-- One line per refusal, in the shell_will_hit style: the site that wanted
-- to send him, where to, whose shell, how many game ticks (20 ms frames,
-- one per brain tick) from now it lands, which ending it is, and the
-- rewind that kills (rewind=3 of 1..13).
function M.log_certain_death(now, site, mx, my, hit)
  print2(string.format(
    "BUILDER_CERTAIN_DEATH t=%d site=%s dest=(%d,%d) shell_will_hit (shell from %s at +%dt, %s, rewind=%s)%s%s",
    now or 0, tostring(site), mx or -1, my or -1, tostring(hit.src), hit.t or -1,
    tostring(hit.how), tostring(hit.rewind),
    hit.home and (" walk_home=" .. hit.home) or "",
    hit.job and (" job=" .. hit.job) or ""))
end

-- -------------------------------------------------------------------------
-- C.BUILDER_HOLD_UNDER_PILL_FIRE (Andrew 2026-12-10, proposal P1, second
-- form): refuse a send only when a pill shot is predicted to kill the
-- builder on his trip. M.pill_shot_predict(state, world, info, now,
-- dest_mx, dest_my, job) -> res or nil (nil: no prediction possible).
--
-- THE TRIP is lgm_certain_death's engine errand (EW.begin / EW.man_at):
-- the walk out (capped at BUILDER_POOL_LGM_STUCK_TICKS steps), the stand
-- (rules.lgm_build_ticks), the job's change to the target square, and the
-- engine's walk home to where the tank will be (up to
-- BUILDER_POOL_LGM_STUCK_TICKS steps). The trip ends on his home tick.
--
-- OUR TANK over the trip: M.our_track (the c-sim along the nav path) when
-- it has one, then still at its last point; else still where it is now
-- (speed 0). Its speed byte on errand tick e is the world units it moved
-- per tick over ticks e - 2 .. e, rounded (tankGetSpeed is
-- (BYTE)tank->speed, tank.c:952; checked on the off run's recording: every
-- pill shell's bearing within 0.6 brad), and its direction is that move's
-- bearing (utilCalcAngle).
--
-- EACH NON-FRIENDLY LIVE PILL on the ground (what our player sees: its
-- square, owner, health, and the shells in view) fires as pillsUpdate does
-- (pillbox.c:740-842), one engine tick at a time:
--   * reload counts up to the pill's speed (its fire interval); with the
--     tank in range (utilIsItemInRange, euclidean <= rules.pill_range
--     2048 from the square's middle, util.c:295-323) a pill that has the
--     tank in sight (justSeen) fires and reloads from 0; one that has not
--     sets justSeen and reloads from 0 (no shot); out of range clears
--     justSeen.
--   * its speed: the spacing of its shells in view (each one traced back
--     to its square, aged by quick_repair.shell_lead), else
--     quick_repair.pill_next_fire's reload (the engine's halving ladder at
--     its anger). Its phase: pill_next_fire (its youngest shell, or the
--     tick we heard it fire). The calm speed rise (speed + 1 every
--     rules.pill_cooldown_ticks, pillbox.c:745-753) is left out: it can
--     only make the pill fire less, so leaving it out refuses more.
--   * aim (pillsTargetTank, pillbox.c:1289): speed 0 aims at the tank;
--     else pillsTargetTankMove (pillbox.c:1355-1449), ported in pill_aim.
--   * the shell (shellsAddItem, shells.c:232): start_add (5) steps out,
--     one 1/256 step move on the fire tick, life
--     shellLifeTicks(pill_fire_length 8.375, shell_life 8, start_add 5) =
--     63 (shells.c:139), so 62 left after that move.
-- Each predicted shell then flies through fly_shell, the certain-death
-- check's own end tests and builder test (lgmBlastCatches). The shells in
-- the air fly there too.
--
-- LAG (info.ping_ms, the round trip; braincore.c:1011): the engine's split
-- (botLagSplitFrames, bot_manager.c:1104) is total = (ping + 10) / 20
-- game ticks (20 ms frames, one per brain tick; the world half-step the
-- shells and pills run on, src/server/sim/server_sim_tick.c:1026), down = total / 2
-- (the view's age), up = the rest (the command's trip). Everything is
-- predicted from what the brain sees, so his errand starts `total` ticks
-- after errand tick 0 (cx.lag). The pill's phase is known only to within
-- the view's age: each predicted fire tick f is also tried at
-- f - down .. f + down. ping_ms 0 (a local bot): no shift.
--
-- res: { hit = the first kill (fly_shell's h, with .pill, .f), miss = the
-- nearest blast that missed, shots = the predicted shells (debug), n =
-- predicted shells, lag, jit, trip = his home tick }.
-- -------------------------------------------------------------------------

-- pillbox.h:130 MAX_AIM_ITERATE; M.set_rules reads rules.pill_aim_iterations.
local PILL_AIM_ITERATE = 200
-- tank.h:174 TANK_SUBTRACT.
local TANK_SUBTRACT = 128

-- util.c utilGet16Dir: the 16-direction bearing for the aim's tank step
-- (each covers up to base + BRADIAN_ADD8 8).
local function get16dir(a)
  local d = 0
  while d < 256 do
    if a <= d + 8 then return d % 256 end
    d = d + 16
  end
  return 0
end

-- util.c utilCalcDistanceHP: the 1/256 step.
local function eng_step_hp(a, speed)
  a = a - 64
  if a < 0 then a = a + 256.0 end
  local r = (((360.0 / 256.0) * a) / 360.0) * (2.0 * 3.14159)
  return eng_round(speed * math.cos(r) * 256.0), eng_round(speed * math.sin(r) * 256.0)
end

-- mapGetSpeed(...) > 0 for the aim's tank step (bolo_map.c:727): a live
-- pill and a building are 0; on a boat every other square moves.
local function aim_square_moves(world, mx, my, onboat)
  local lst = world and world.pill_at and world.pill_at[my * 256 + mx]
  if lst then
    for i = 1, #lst do
      local p = lst[i].pill
      if p and not p.in_tank then
        return (p.health or 0) <= 0
      end
    end
  end
  if world and world.base_at and world.base_at[my * 256 + mx] then return true end
  if onboat then return true end
  local tt = U.ttype(mx, my)
  return not (tt == C.T_BUILDING or tt == C.T_HALFBUILD)
end

-- pillsTargetTank with pill_aim_mac 0 and pill_massage_range <= 0 (the
-- default rules): the bearing a pill at (px, py) fires at for a tank at
-- (tx, ty) with travel angle ang and speed byte spd.
local function pill_aim(world, px, py, tx, ty, ang, spd, onboat, ss, sa, rad)
  if spd == 0 then return eng_angle(px, py, tx, ty) end
  local tax, tay = eng_step(get16dir(ang), spd)
  local est = eng_angle(px, py, tx, ty)
  local ret = est
  local ax_, ay_ = eng_step(est, ss)
  local shx, shy = px + ax_, py + ay_
  local count = 1
  while count < PILL_AIM_ITERATE do
    local dx, dy = tx - shx, ty - shy
    if math.abs(dx) < rad and math.abs(dy) < rad and dx * dx + dy * dy < rad * rad then
      return est
    end
    count = count + 1
    local nx = tx + tax + ((tax >= 0) and TANK_SUBTRACT or -TANK_SUBTRACT)
    local ny = ty + tay + ((tay >= 0) and TANK_SUBTRACT or -TANK_SUBTRACT)
    local nbmx, nbmy = bit.rshift(nx, 8), bit.rshift(ny, 8)
    local bmx, bmy = bit.rshift(tx, 8), bit.rshift(ty, 8)
    if aim_square_moves(world, bmx, nbmy, onboat) then ty = ty + tay end
    if aim_square_moves(world, nbmx, bmy, onboat) then tx = tx + tax end
    est = eng_angle(px, py, tx, ty)
    ax_, ay_ = eng_step(est, ss)
    shx, shy = px + (count + sa) * ax_, py + (count + sa) * ay_
    ret = est
  end
  return ret
end
M._pill_aim = pill_aim

-- Our tank on errand tick e: x, y, travel angle, speed byte.
-- trk: the track table (default TRACK, the 64-tick one).
local function tank_at(info, trk_n, e, trk)
  if trk_n <= 0 or e < 1 then return info.tankx, info.tanky, 0, 0 end
  local TRACK = trk or TRACK
  local k = (e <= trk_n) and e or trk_n
  local x, y = TRACK[2 * k - 1], TRACK[2 * k]
  if e > trk_n then return x, y, 0, 0 end
  -- Over the last two ticks (from tick 0 on ticks 1 and 2): the track's
  -- integer steps alternate.
  local px, py, span = info.tankx, info.tanky, k
  if k > 2 then px, py, span = TRACK[2 * k - 5], TRACK[2 * k - 4], 2 end
  local dx, dy = x - px, y - py
  local spd = math.floor(math.sqrt(dx * dx + dy * dy) / span + 0.5)
  if spd == 0 then return x, y, 0, 0 end
  return x, y, eng_angle(px, py, x, y), spd
end
M._tank_at = tank_at

-- C.BUILDER_HOLD_UNDER_PILL_FIRE: each hostile pill's shots as we see
-- them, once a tick (init.lua, after M.update). A pill's shell is first in
-- view QR.shell_lead steps out (shell_start_add plus its fire-tick move),
-- so a shell of ours to see that near its pill was fired this tick. The
-- gap between two such shots is the pill's reload then (pillsUpdate:
-- reload counts up to speed, then it fires). p._pf_last: the last shot
-- seen; p._pf_gap: the gap before it. A shot that hit something before we
-- saw it makes one gap twice as long; the next shot puts it right. A gap
-- over pill_attack_ticks (the slowest a pill reloads) is a pill with no
-- target for a while, not its reload: the old gap stays.
function M.note_pill_fire(world, info, now)
  if not (world and world.pills and info and info.objects) then return end
  local QR = require("quick_repair")
  local x = require("live_physics").context(info, M._LPX) or {}
  M._LPX = x
  local slow = x.pill_attack_ticks or 100
  local lead = QR.shell_lead(info)
  local near = (lead + 0.5) * C.SHELL_SPEED
  for _, ob in ipairs(info.objects) do
    if ob.type == OBJECT_SHOT and (ob.owner or 255) == 255 and (ob.info or 0) ~= 0 then
      for _, p in pairs(world.pills) do
        if (p.health or 0) > 0 and not p.in_tank and p.mx and p._pf_last ~= now then
          local ddx, ddy = ob.x - (p.mx * 256 + 128), ob.y - (p.my * 256 + 128)
          if ddx * ddx + ddy * ddy <= near * near then
            local k = math.floor(math.sqrt(ddx * ddx + ddy * ddy) / C.SHELL_SPEED + 0.5)
            local vx =  U.bsin_f(ob.angle or 0) * C.SHELL_SPEED
            local vy = -U.bcos_f(ob.angle or 0) * C.SHELL_SPEED
            if k <= lead and QR.ticks_to_tile(ob.x + 0.0, ob.y + 0.0, -vx, -vy, p.mx, p.my, lead + 1) then
              if p._pf_last and now > p._pf_last and now - p._pf_last <= slow then
                p._pf_gap = now - p._pf_last
              end
              p._pf_last = now
              break
            end
          end
        end
      end
    end
  end
end

-- The fire ticks (errand ticks 1 .. h_end) of pill p, as pillsUpdate.
local FIRE = {}
-- Pill p's fire interval as we see it and its next possible shot tick
-- (pill_fire_ticks; C.BUILDER_OUT_DODGE sends both to the C run).
local function pill_reload_seen(p, info, now, x)
  local QR = require("quick_repair")
  local _, reload, last = QR.pill_next_fire(p, info, now, x)
  local pcx, pcy = p.mx * 256 + 128, p.my * 256 + 128
  -- The spacing of its shells in view.
  local lead = QR.shell_lead(info)
  -- The live shell speed (a mod may change it).
  local ss = (x and x.shell_speed) or C.SHELL_SPEED
  local seen, ns = {}, 0
  for _, ob in ipairs(info.objects or {}) do
    if ob.type == OBJECT_SHOT and (ob.owner or 255) == 255 and (ob.info or 0) ~= 0 then
      local vx =  U.bsin_f(ob.angle or 0) * ss
      local vy = -U.bcos_f(ob.angle or 0) * ss
      if QR.ticks_to_tile(ob.x + 0.0, ob.y + 0.0, -vx, -vy, p.mx, p.my,
                          C.LGM_SHELL_PREDICT_TICKS or 63) then
        local ddx, ddy = ob.x - pcx, ob.y - pcy
        local k = math.floor(math.sqrt(ddx * ddx + ddy * ddy) / ss + 0.5)
        ns = ns + 1
        seen[ns] = now - math.max(0, k - lead)
      end
    end
  end
  local R = reload
  if ns >= 2 then
    table.sort(seen)
    local best
    for i = 2, ns do
      local d = seen[i] - seen[i - 1]
      if d > 0 and (not best or d < best) then best = d end
    end
    if best then R = best end
  end
  -- The gap between its last two shots we saw (M.note_pill_fire).
  if p._pf_gap and (not R or p._pf_gap < R) then R = p._pf_gap end
  if not R or R < 1 then R = 1 end
  if p._pf_last and p._pf_last <= now and (not last or p._pf_last > last) then last = p._pf_last end
  local nxt = now + 1
  if last and last + R > nxt then nxt = last + R end
  return R, nxt
end

local function pill_fire_ticks(p, info, now, x, h_end, trk_n, range2, trk)
  local R, nxt = pill_reload_seen(p, info, now, x)
  local pcx, pcy = p.mx * 256 + 128, p.my * 256 + 128
  local function in_range(e)
    local tx, ty = tank_at(info, trk_n, e, trk)
    local dx, dy = tx - pcx, ty - pcy
    return dx * dx + dy * dy <= range2
  end
  local n = 0
  local js, r
  if in_range(0) then
    js = true
    r = R - (nxt - now)
    if r < 0 then r = 0 end
  else
    js, r = false, R
  end
  for e = 1, h_end do
    if r < R then r = r + 1 end
    if r >= R then
      if in_range(e) then
        if js then n = n + 1; FIRE[n] = e end
        js, r = true, 0
      else
        js = false
      end
    end
  end
  return n, R
end

-- The pills' coming shots on our tank's track trk (pill_fire_ticks,
-- pill_aim, each fire tick +- down for the jitter): visit(ob, f, id, hp)
-- for each, with ob the shell after the move on its fire tick f and hp its
-- engine steps (fly_shell). visit returns true to stop. Returns true when
-- it stopped.
local SHOT_TRIED = {}
local function pill_shots_each(world, info, now, x, h_end, trk_n, trk, range2,
                               down, ss, sa, rad, life0, visit)
  local ids = {}
  for id, p in pairs(world.pills or {}) do
    if (p.health or 0) > 0 and not p.in_tank and not p.carrier
       and p.owner ~= "friendly" and p.owner ~= "allied" then
      ids[#ids + 1] = id
    end
  end
  table.sort(ids, function(a, b) return tostring(a) < tostring(b) end)
  local tried = SHOT_TRIED
  for _, id in ipairs(ids) do
    local p = world.pills[id]
    local nf = pill_fire_ticks(p, info, now, x, h_end, trk_n, range2, trk)
    local pcx, pcy = p.mx * 256 + 128, p.my * 256 + 128
    for k in pairs(tried) do tried[k] = nil end
    for i = 1, nf do
      for j = -down, down do
        local f = FIRE[i] + j
        if f >= 1 and f <= h_end and not tried[f] then
          tried[f] = true
          local tx, ty, tang, tspd = tank_at(info, trk_n, f, trk)
          local a = pill_aim(world, pcx, pcy, tx, ty, tang, tspd,
                             info.inboat and true or false, ss, sa, rad)
          local xa, ya = eng_step(a, ss)
          local xs, ys = eng_step_hp(a, ss)
          local ox, oy = pcx + sa * xa, pcy + sa * ya
          -- The move on its fire tick.
          local mvx, mvy = math.floor(xs / 256), math.floor(ys / 256)
          local hp = { xs, ys, xs - mvx * 256, ys - mvy * 256 }
          local ob = { x = ox + mvx, y = oy + mvy, angle = a, life = life0,
                       owner = 255, idnum = id }
          if visit(ob, f, id, hp) then return true end
        end
      end
    end
  end
  return false
end

-- C.BUILDER_SEND_STEER_MARGIN_LAG: the steer margin for this ping. Off:
-- the fixed BUILDER_SEND_STEER_MARGIN_WU. On: BUILDER_SEND_STEER_MARGIN_
-- MIN_WU plus the tank's top road speed for each lag tick (the distance
-- it can drive before our order acts), capped at BUILDER_SEND_STEER_
-- MARGIN_WU. Lag ticks as in pill_shot_predict: floor((ping + 10) / 20).
-- A print2 line when the margin or the ping changes.
local MARGIN_LOG = { m = nil, ping = nil }
function M.steer_margin(info, now)
  local cap = C.BUILDER_SEND_STEER_MARGIN_WU or 0
  if not C.BUILDER_SEND_STEER_MARGIN_LAG or cap <= 0 then return cap end
  local ping = tonumber(info and info.ping_ms) or 0
  if ping < 0 then ping = 0 end
  local lag = math.floor((ping + 10) / 20)
  local m = math.min(cap, (C.BUILDER_SEND_STEER_MARGIN_MIN_WU or 64)
    + (C.BUILDER_SEND_STEER_MARGIN_LAG_SPEED_WU or 16) * lag)
  if m ~= MARGIN_LOG.m or ping ~= MARGIN_LOG.ping then
    MARGIN_LOG.m, MARGIN_LOG.ping = m, ping
    print2(string.format("SEND_STEER_MARGIN t=%d margin=%d ping=%d lag=%d cap=%d",
      now or -1, m, ping, lag, cap))
  end
  return m
end

local PRED_CX = {}
local PRED_MISS = {}

-- cand (C.BUILDER_SEND_STEER_PATHS): nil = our tank on its nav path (the
-- long c-sim track, M.our_track_long); else a steer candidate (see
-- M.pill_shot_steer): the tank drives cand.path for cand.ticks ticks
-- (M.cand_track), starting `lag` ticks late (the command delay), and
-- stands after that. res.tank_dmg: the armour that c-sim run lost.
local LAGTRK = {}
function M.pill_shot_predict(state, world, info, now, dest_mx, dest_my, job, cand)
  if type(cpf_lgm_walk_path_wu) ~= "function" then return nil end
  if not (info and info.tankx and world) then return nil end
  local cus = rawget(_G, "clock_us")
  local t0 = cus and cus() or nil
  local LP = require("live_physics")
  local x = LP.context(info, M._LPX) or {}
  M._LPX = x
  local rules = info.rules or {}
  local ss = (type(rules.shell_speed) == "number" and rules.shell_speed > 0) and rules.shell_speed or 32
  local sa = (type(rules.shell_start_add) == "number" and rules.shell_start_add >= 0) and rules.shell_start_add or 5
  local rad = (type(rules.tank_hit_radius) == "number" and rules.tank_hit_radius > 0) and rules.tank_hit_radius or 112
  local slife = (type(rules.shell_life) == "number" and rules.shell_life > 0) and rules.shell_life or 8
  local flen = (type(rules.pill_fire_length) == "number" and rules.pill_fire_length > 0) and rules.pill_fire_length or 8.375
  -- shells.c:139 shellLifeTicks, less the move on its fire tick.
  local life0 = 1 + math.floor(slife * flen) - sa - 1
  local range = x.pill_range or 2048
  local range2 = range * range

  -- The lag (see the header).
  local ping = tonumber(info.ping_ms) or 0
  if ping < 0 then ping = 0 end
  local total = math.floor((ping + 10) / 20)
  local down = math.floor(total / 2)

  -- The trip.
  local STUCK = C.BUILDER_POOL_LGM_STUCK_TICKS or 150
  local nw, home_x, home_y, dwell = EW.begin(world, info, dest_mx, dest_my, STUCK, job)
  EW.N = nw + dwell + STUCK
  -- Our tank over the whole trip window (and the lag after it).
  local need = EW.N + 1 + total
  local trk_n, trk = M.our_track_long(world, info, need)
  local tdmg = long_memo.dmg or 0
  -- C.BUILDER_SEND_GOAL_END_TRACK: the send ends the tank's build goal, so
  -- the track is the dead reckoning (M.our_track_hold), not the chain's.
  local hold = false
  if not cand and C.BUILDER_SEND_GOAL_END_TRACK and send_ends_goal(state, info, job) then
    local hn, htrk = M.our_track_hold(world, info, need)
    if hn > 0 then
      trk_n, trk, tdmg, hold = hn, htrk, hold_memo.dmg or 0, true
    end
  end
  if cand then
    local cn, ctrk, cdmg = M.cand_track(world, info, cand, math.min(need, cand.ticks))
    tdmg, cand.n = cdmg, cn
    if total > 0 then
      -- The command delay: the nav path for `total` ticks, then the
      -- candidate's moves from where that leaves the tank.
      local lx, ly = info.tankx, info.tanky
      for t = 1, total do
        if trk_n > 0 then
          local k = (t <= trk_n) and t or trk_n
          lx, ly = trk[2 * k - 1], trk[2 * k]
        end
        LAGTRK[2 * t - 1], LAGTRK[2 * t] = lx, ly
      end
      local ox, oy = lx - info.tankx, ly - info.tanky
      for t = 1, cn do
        LAGTRK[2 * (total + t) - 1] = ctrk[2 * t - 1] + ox
        LAGTRK[2 * (total + t)] = ctrk[2 * t] + oy
      end
      trk_n, trk = total + cn, LAGTRK
    else
      trk_n, trk = cn, ctrk
    end
  end
  local nt = 1
  TANKS[1], TANKS[2], TANKS[3] = info.tankx, info.tanky, info.player_number
  for _, ob in ipairs(info.objects or {}) do
    if ob.type == OBJECT_TANK and ob.x and ob.y then
      TANKS[nt * 3 + 1], TANKS[nt * 3 + 2], TANKS[nt * 3 + 3] = ob.x, ob.y, ob.idnum
      nt = nt + 1
    end
  end
  -- C.BUILDER_SIM_TANK_MOVE: a shell in the air that hits our tank pushes
  -- its track; the shells, his walk home and the pills' aim use the pushed
  -- track. The steer lock follows the planned one (res.trk).
  local plan_n, plan_trk = trk_n, trk
  -- C.PLACE_NUDGE_SIM: our tank pushed out of the pill his job puts down
  -- (place_nudge_track), from the planned track; the shells in the air
  -- knock it as the planned one (C.BUILDER_SIM_TANK_MOVE).
  local nudge_n, nudge_trk
  if C.PLACE_NUDGE_SIM then
    local R = tonumber(x.tank_hit_radius) or rad
    local iters = tonumber(x.tank_nudge_iterations)
                  or LP.CLASSIC.tank_nudge_iterations
    nudge_n, nudge_trk = place_nudge_track(world, trk_n, trk, need, total, R, iters)
  end
  if C.BUILDER_SIM_TANK_MOVE then
    trk_n, trk = knock_track(world, info, nt, trk_n, trk, need, KTRK_P, true)
    if nudge_n then
      nudge_n, nudge_trk = knock_track(world, info, nt, nudge_n, nudge_trk, need, KTRK_N, true)
    end
  end
  EW.trk_n, EW.trk = trk_n, trk
  local trip
  if nw < 1 then
    trip = dwell
  else
    EW.man_at(nw + dwell + 1)
    trip = nw + dwell + (EW.home_k or (EW.ret_n + 1))
  end
  -- C.BUILDER_CERTAIN_DEATH_OUT_AT_SEND: out at his start place on his
  -- errand tick 0 (the lag shifts his clock, see fly_shell), not in the tank.
  local out0 = C.BUILDER_CERTAIN_DEATH_OUT_AT_SEND
  local function man_at(_, _, t)
    if t > trip then return nil end
    if t == 0 and out0 then return home_x, home_y end
    return EW.man_at(t)
  end

  local cx = PRED_CX
  local KILL = C.LGM_SHELL_KILL_RADIUS_WU or 128
  -- C.BUILDER_SEND_KILL_FROM_RULES: the live blast reach (144 classic).
  if C.BUILDER_SEND_KILL_FROM_RULES then KILL = U.lgm_open_blast_reach() end
  -- C.BUILDER_SEND_STEER_MARGIN_WU: with steering on, a blast within the
  -- kill radius plus the margin of him is a hit too (the real tank is up
  -- to a square off the c-sim track).
  cx.MARGIN2 = nil
  local SM = M.steer_margin(info, now)
  if math.floor(C.BUILDER_SEND_STEER_PATHS or 0) >= 1 and SM > 0 then
    cx.MARGIN2 = (KILL + SM) ^ 2
  end
  -- C.BUILDER_SEND_STEER_MARGIN_TANK: the same margin around our tank's
  -- track for an enemy shell's tank hit (fly_shell, "tank_near").
  cx.TMARGIN2 = nil
  if cx.MARGIN2 and C.BUILDER_SEND_STEER_MARGIN_TANK then
    cx.TMARGIN2 = ((C.TANK_HIT_RADIUS_WU or 112) + SM) ^ 2
  end
  cx.world, cx.info, cx.N = world, info, C.LGM_SHELL_PREDICT_TICKS or 63
  cx.KILL2, cx.TANK_HIT2 = KILL * KILL, (C.TANK_HIT_RADIUS_WU or 112) ^ 2
  cx.man_at, cx.nw, cx.dwell, cx.home_x, cx.home_y = man_at, nw, dwell, home_x, home_y
  cx.ew, cx.trk_n, cx.nt, cx.trk = true, trk_n, nt, trk
  cx.rewind_max = math.max(1, math.floor(C.BUILDER_CERTAIN_DEATH_REWIND_MAX or 1))
  cx.dest_mx, cx.dest_my, cx.lag, cx.quiet = dest_mx, dest_my, total, true
  local miss = PRED_MISS
  miss.d, miss.e, miss.ob, miss.off, miss.how = nil, nil, nil, nil, nil
  cx.miss = miss
  local dbg = BRAIN_DEBUG_MODE and {} or nil
  local res = { lag = total, jit = down, trip = trip, n = 0, shots = dbg,
                tank_dmg = tdmg, trk_n = plan_n, trk = plan_trk, hold = hold }

  -- C.SHELL_PRED_FOREST_CLEAR: the forest and boat squares they clear.
  scan_clears(cx, info.objects)
  -- The shells in the air.
  for _, ob in ipairs(info.objects or {}) do
    if ob.type == OBJECT_SHOT then
      local h = fly_shell(cx, ob, 0, nil)
      if dbg then
        dbg[#dbg + 1] = { x0 = ob.x, y0 = ob.y, x1 = cx.end_x, y1 = cx.end_y,
                          f = 0, e = cx.end_t, hit = h and true or false }
      end
      if h then
        h.pill, h.f = shell_src(ob), nil
        res.hit = h
        break
      end
    end
  end
  -- C.PLACE_NUDGE_SIM: the shells in the air again, with our tank pushed
  -- out of the pill his job puts down (place_nudge_track). A shell that
  -- misses the pushed tank flies on; a blast that catches him refuses the
  -- send (res.hit.nudge; the log says how=<how>+nudge).
  if not res.hit and nudge_n then
    cx.trk_n, cx.trk = nudge_n, nudge_trk
    for _, ob in ipairs(info.objects or {}) do
      if ob.type == OBJECT_SHOT then
        local h = fly_shell(cx, ob, 0, nil)
        if h then
          h.pill, h.f, h.nudge = shell_src(ob), nil, true
          res.hit = h
          break
        end
      end
    end
    cx.trk_n, cx.trk = trk_n, trk
  end

  -- The pills' coming shots.
  local h_end = trip + total
  if not res.hit then
    pill_shots_each(world, info, now, x, h_end, trk_n, trk, range2, down,
                    ss, sa, rad, life0, function(ob, f, id, hp)
      res.n = res.n + 1
      local h = fly_shell(cx, ob, f, hp)
      if dbg then
        dbg[#dbg + 1] = { x0 = ob.x, y0 = ob.y, x1 = cx.end_x, y1 = cx.end_y,
                          f = f, e = cx.end_t, hit = h and true or false, pill = id }
      end
      if h then
        h.pill, h.f = id, f
        res.hit = h
        return true
      end
      return false
    end)
  end
  if miss.d then
    res.miss = { d = miss.d, e = miss.e, f = miss.off,
                 pill = miss.ob and (miss.off and miss.off > 0 and miss.ob.idnum
                                     or shell_src(miss.ob)) }
  end
  cx.miss, cx.cleared = nil, nil
  if t0 then res.us = cus() - t0 end
  return res
end

-- -------------------------------------------------------------------------
-- Steer the tank so the send can go (C.BUILDER_SEND_STEER_PATHS,
-- C.BUILDER_SEND_STEER_SECONDS; Andrew 2026-12-10)
-- -------------------------------------------------------------------------
-- When the prediction says a pill shot kills the builder with our tank on
-- its nav path, try N other tank paths over the steer window: the tank
-- drives straight away from the pill, then at 90 degrees to that line
-- (left, right), then 45 and 135 degrees, then straight at it: each new
-- one is as far as it can be from the ones before. Each path runs to the
-- last square the tank can drive on that line within the window at its
-- square's terrain speed (cworldsim DEFAULT_TERRAIN_SPEED; building, half
-- building, deep sea and a pill square stop it). Each candidate is the
-- same simulation: the c-sim drives our tank (real speed) along it, and
-- the prediction flies every pill shot at the tank on THAT track (seen
-- reload, engine aim, engine shell moves, kill radius, lag window) against
-- his trip, whose walk home follows that track. The pick: the candidate
-- with no predicted hit and the least tank damage in its c-sim run (the
-- first one on a tie). None: refused.
local STEER_OFF = { 0, 64, -64, 32, -32, 96, -96, 128 }
-- Brain ticks a second: the game runs 100 ticks a second and the brain
-- thinks on every second one.
local BRAIN_TICKS_PER_SEC = 50
local STOP_TT = nil

local function steer_candidates(world, info, pill, ticks, n)
  local out = {}
  if not pill then return out end
  local ws = require("cworldsim").DEFAULTS.terrain_speed
  if not STOP_TT then
    STOP_TT = { [C.T_BUILDING] = true, [C.T_HALFBUILD] = true, [C.T_DEEPSEA] = true }
  end
  local tx, ty = info.tankx, info.tanky
  local tmx, tmy = bit.rshift(tx, 8), bit.rshift(ty, 8)
  local spd = ws[U.ttype(tmx, tmy)] or 12
  local reach = ticks * spd
  local a0 = eng_angle(pill.mx * 256 + 128, pill.my * 256 + 128, tx, ty)
  for i = 1, math.min(n, #STEER_OFF) do
    local a = (a0 + STEER_OFF[i]) % 256
    -- util.c utilCalcDistance's direction (eng_step) as a unit vector.
    local r = ((a - 64) % 256) * (2.0 * 3.14159) / 256.0
    local sx, sy = math.cos(r), math.sin(r)
    local path, lmx, lmy = {}, tmx, tmy
    local d = 128
    while d <= reach do
      local mx = bit.rshift(math.floor(tx + sx * d), 8)
      local my = bit.rshift(math.floor(ty + sy * d), 8)
      if mx < 1 or my < 1 or mx > 254 or my > 254 then break end
      if mx ~= lmx or my ~= lmy then
        local tt = U.ttype(mx, my)
        if STOP_TT[tt] or (ws[tt] or 0) <= 0 then break end
        local lst = world.pill_at and world.pill_at[my * 256 + mx]
        if lst and #lst > 0 then break end
        local k = #path
        path[k + 1], path[k + 2] = mx, my
        lmx, lmy = mx, my
      end
      d = d + 128
    end
    if #path >= 2 then
      out[#out + 1] = { path = path, ang = a, off = STEER_OFF[i],
                        mx = path[#path - 1], my = path[#path] }
    end
  end
  return out
end
M._steer_candidates = steer_candidates

-- An attack_pill swerve is running (C.SEND_STEER_YIELD_SWERVE: the swerve
-- owns the steering; no send-steer lock while it runs).
local function swerving(state)
  local g = state and state.goal
  return g ~= nil and g.kind == "attack_pill" and g.substate == "swerve"
end
M._swerving = swerving

-- Is pill id `pid` the target of our attack_pill goal (any substate)?
-- C.SEND_STEER_YIELD_ATTACK_TARGET.
function M.shooter_is_attack_target(state, pid)
  local g = state and state.goal
  return type(pid) == "number" and g ~= nil and g.kind == "attack_pill"
         and g.target_id == pid
end

-- M.pill_shot_steer(state, world, info, now, mx, my, job) -> res: the
-- prediction on the nav path; on a hit, the steer candidates. res.hit =
-- refused. res.steer = the candidate to drive (the send goes). res.cands =
-- every candidate tried (each with .res).
function M.pill_shot_steer(state, world, info, now, mx, my, job)
  local res = M.pill_shot_predict(state, world, info, now, mx, my, job)
  if not (res and res.hit) then return res end
  local n = math.floor(C.BUILDER_SEND_STEER_PATHS or 0)
  if n < 1 or info.inboat then return res end
  -- C.SEND_STEER_YIELD_SWERVE: a steer would take the wheel from the
  -- running swerve (its dodge), so no candidate is tried: refused.
  if C.SEND_STEER_YIELD_SWERVE and swerving(state) then
    res.swerve = true
    return res
  end
  -- C.SEND_STEER_YIELD_ATTACK_TARGET (2026-12-14, hvm11 g02 bot0 brain
  -- 44155 / 44904): the shot that would hit him comes from the pill our
  -- attack_pill goal is shooting. A steer would take the tank off that pill
  -- (it stopped firing and the take was lost); the kill is his protection.
  -- No candidate is tried: refused for this tick, and the take goes on.
  if C.SEND_STEER_YIELD_ATTACK_TARGET and M.shooter_is_attack_target(state, res.hit.pill) then
    res.atk_target = true
    return res
  end
  -- C.BUILDER_STEER_NO_DEST_SQUARE (2026-12-11, ex9 lag200 bot0 t=1175):
  -- the nav-path shot lands on his job's own square (a wall or pill he
  -- builds there: a square hit, which kills him on that square only, see
  -- C.BUILDER_SEND_MARGIN_EXACT). He stands on that square for the whole
  -- job, so no tank path is tried: refused. A steer "miss" there hangs on
  -- which side of the square's edge the pill's shell starts, and that
  -- moves with a few ticks of the tank's start (t=1175 said miss with the
  -- tank modelled still for the command delay; t=1176, the steer route
  -- already driving, said hit; he died on the square at the hit tick).
  local h0 = res.hit
  if C.BUILDER_STEER_NO_DEST_SQUARE and h0.solid and h0.sx and bit.rshift(math.floor(h0.sx), 8) == mx
     and bit.rshift(math.floor(h0.sy), 8) == my then
    res.dest_sq = true
    return res
  end
  local ticks = math.floor((C.BUILDER_SEND_STEER_SECONDS or 5) * BRAIN_TICKS_PER_SEC)
  -- The pill whose shot kills him; a shell in the air: the nearest live
  -- hostile pill.
  local pill = type(res.hit.pill) == "number" and world.pills[res.hit.pill] or nil
  if not pill then
    local bd
    for _, p in pairs(world.pills or {}) do
      if (p.health or 0) > 0 and not p.in_tank and not p.carrier
         and p.owner ~= "friendly" and p.owner ~= "allied" then
        local dx, dy = p.mx * 256 + 128 - info.tankx, p.my * 256 + 128 - info.tanky
        local dd = dx * dx + dy * dy
        if not bd or dd < bd then bd, pill = dd, p end
      end
    end
  end
  local cands = steer_candidates(world, info, pill, ticks, n)
  local best
  for _, c in ipairs(cands) do
    c.ticks = ticks
    local r = M.pill_shot_predict(state, world, info, now, mx, my, job, c)
    c.res = r
    if r and not r.hit and (not best or r.tank_dmg < best.res.tank_dmg) then best = c end
  end
  res.cands = cands
  res.steer_ticks = ticks
  if best then
    local r = best.res
    r.cands, r.steer, r.nav_hit, r.steer_ticks = cands, best, res.hit, ticks
    res = r
  end
  return res
end

-- The send check (builder.lua send_refused, the builder pool's winner
-- gate): M.pill_shot_steer, its log, and on a steer the tank's orders:
-- state._send_steer = { mx, my, until_t, goal } (steering.lua drives to
-- the candidate's last square until until_t: the steer window or the
-- trip, whichever is shorter). Returns res; res.hit = refused.
-- The squares of track trk (x1, y1, ...) over ticks 1..k, each once in
-- order: the path steering follows (steering.lua M.steer).
local function trk_squares(trk, k)
  local path, lmx, lmy = {}, -1, -1
  for t = 1, k do
    local smx, smy = bit.rshift(trk[2 * t - 1], 8), bit.rshift(trk[2 * t], 8)
    if smx ~= lmx or smy ~= lmy then
      path[#path + 1] = smx
      path[#path + 1] = smy
      lmx, lmy = smx, smy
    end
  end
  return path
end

-- Does the send-steer lock (state._send_steer) end on tick t? Returns why
-- ("window", "home", "goal", "armour") or nil (it holds). steering.lua drops
-- the lock on any why.
--   window: t reached until_t (the steer window or the trip).
--   home:   the builder is in the tank past the command delay (the send did
--           not go, or he is home).
--   C.BUILDER_SEND_NAV_LOCK_GUARD only:
--   goal:   the goal changed kind or target (or square, for a goal with no
--           target) since the lock;
--   armour: our armour fell below its value at the lock (the prediction did
--           not hold). Logs SEND_STEER_DROP.
-- The send-steer lock's target on its track (steering.lua M.steer): the
-- index j of the track square (p[j], p[j + 1]) to drive to, 2 squares past
-- the one nearest the tank (tmx, tmy). C.SEND_STEER_FOLLOW_AHEAD: the
-- search starts at the last nearest square found (ss.bj; the track can
-- pass the same square twice), and a target on the tank's own square moves
-- on to the next track square (steer_core brakes on its own square).
function M.send_steer_follow(ss, p, tmx, tmy)
  local ahead = C.SEND_STEER_FOLLOW_AHEAD
  local j0 = ahead and ss.bj or 1
  if j0 > #p - 1 then j0 = 1 end
  local bj, bd = j0, nil
  for j = j0, #p - 1, 2 do
    local dx, dy = p[j] - tmx, p[j + 1] - tmy
    local d = dx * dx + dy * dy
    if not bd or d < bd then bj, bd = j, d end
  end
  local j = math.min(bj + 4, #p - 1)
  if ahead then
    ss.bj = bj
    while j < #p - 1 and p[j] == tmx and p[j + 1] == tmy do j = j + 2 end
  end
  return j
end

local bod_pill_live   -- below (the builder-out dodge)

-- C.SEND_STEER_LETHAL_DROP: would a tank at square (mx, my) be in range of a
-- live hostile or neutral pill whose next hit kills it? The engine kills a
-- tank when a hit is bigger than its armour. Returns the pill, or nil.
function M.lethal_pill_at(world, info, mx, my)
  if not world or (info.armour or 0) >= (C.TANK_SHELL_DAMAGE or 5) then return nil end
  local r2 = C.PILL_FIRE_RANGE * C.PILL_FIRE_RANGE
  for _, p in pairs(world.pills or {}) do
    if p.owner ~= "friendly" and p.owner ~= "allied" and bod_pill_live(p) then
      local dx, dy = p.mx - mx, p.my - my
      if dx * dx + dy * dy <= r2 then return p end
    end
  end
  return nil
end

function M.send_steer_end(state, info, t, world)
  local ss = state._send_steer
  if not ss then return "none" end
  if C.SEND_STEER_LETHAL_DROP then
    local p = M.lethal_pill_at(world, info, ss.mx, ss.my)
    if p then
      print2(string.format(
        "SEND_STEER_DROP t=%d why=lethal lock=(%d,%d)@%d from=%d armour=%d pill=#%s",
        t, ss.mx or -1, ss.my or -1, ss.until_t or -1, ss.t0 or -1, info.armour or -1,
        tostring(p.id)))
      return "lethal"
    end
  end
  if C.SEND_STEER_YIELD_SWERVE and swerving(state) then
    print2(string.format(
      "SEND_STEER_DROP t=%d why=swerve lock=(%d,%d)@%d from=%d armour=%d",
      t, ss.mx or -1, ss.my or -1, ss.until_t or -1, ss.t0 or -1, info.armour or -1))
    return "swerve"
  end
  if C.BUILDER_SEND_NAV_LOCK_GUARD then
    local g0, sg = ss.goal_at, state.goal
    local drop = nil
    if g0 and (not sg or sg.kind ~= g0.kind or sg.target_id ~= g0.target_id
               or ((g0.target_id == nil or g0.target_id < 0)
                   and (sg.mx ~= g0.mx or sg.my ~= g0.my))) then
      drop = "goal"
    elseif ss.arm0 and (info.armour or 0) < ss.arm0 then
      drop = "armour"
    end
    if drop then
      print2(string.format(
        "SEND_STEER_DROP t=%d why=%s lock=(%d,%d)@%d from=%d goal=%s#%s->%s#%s armour=%d->%d",
        t, drop, ss.mx or -1, ss.my or -1, ss.until_t or -1, ss.t0 or -1,
        tostring(g0 and g0.kind), tostring(g0 and g0.target_id),
        tostring(sg and sg.kind), tostring(sg and sg.target_id),
        ss.arm0 or -1, info.armour or -1))
      return drop
    end
  end
  if t >= ss.until_t then return "window" end
  if info.man_status == C.LGM_INTANK and t > (ss.t0 or t) + (ss.lag or 0) + 4 then
    return "home"
  end
  return nil
end

-- C.SEND_STEER_DROP_ON_JOB_END (2026-12-14, hvm11 g02 bot0 brain 44179):
-- the send-steer lock made by a builder pool send belongs to that job
-- (job.steer, builder_pool.rung). When the job ends, or its quick repair is
-- aborted (QUICK_REPAIR_ABORT), the lock goes at once and the goal steers
-- again. Logs SEND_STEER_DROP why=<why>. Returns true when it dropped one.
function M.drop_job_steer(state, job, now, why)
  if not C.SEND_STEER_DROP_ON_JOB_END then return false end
  local ss = state and state._send_steer
  if not (job and job.steer and ss and ss == job.steer) then return false end
  state._send_steer = nil
  print2(string.format(
    "SEND_STEER_DROP t=%d why=%s lock=(%d,%d)@%d from=%d job=%s@(%d,%d)",
    now or 0, tostring(why), ss.mx or -1, ss.my or -1, ss.until_t or -1, ss.t0 or -1,
    tostring(job.type), job.mx or -1, job.my or -1))
  return true
end

-- C.SEND_STEER_YIELD_ATTACK_TARGET, nav-lock part (Andrew 2026-12-16,
-- refit_blkline_g45): true while our attack_pill goal is in a fire substate
-- (the tank is parked on its firing line or shooting).
local FIRE_SUBSTATES = { in_range_aim_pre = true, in_range_aim = true,
                         in_range_aim_finetune = true, shoot_pill = true }
local function attack_firing(state)
  local g = state and state.goal
  return g ~= nil and g.kind == "attack_pill" and FIRE_SUBSTATES[g.substate or ""] == true
end
M.attack_firing = attack_firing

function M.pill_send_check(state, world, info, now, site, job, mx, my)
  local cus = rawget(_G, "clock_us")
  local t0 = cus and cus() or nil
  local res = M.pill_shot_steer(state, world, info, now, mx, my, job)
  if res and t0 then res.us_all = cus() - t0 end
  if res and res.steer then
    local c = res.steer
    local win = math.min(res.steer_ticks or 0, (res.trip or 0) + (res.lag or 0))
    -- Follow the candidate's simulated track (its squares), not its
    -- waypoints: a nav route between far waypoints can leave the track.
    local path = c.path
    local k = math.min(win, c.n or 0)
    if c.trk and k >= 1 then path = trk_squares(c.trk, k) end
    state._send_steer = { mx = c.mx, my = c.my, until_t = now + win,
                          path = path, t0 = now, lag = res.lag or 0, site = site,
                          goal_at = state.goal and { kind = state.goal.kind,
                            target_id = state.goal.target_id,
                            mx = state.goal.mx, my = state.goal.my },
                          arm0 = info.armour,
                          goal = { kind = "goto_tile", mx = c.mx, my = c.my,
                                   wx = U.m2w(c.mx), wy = U.m2w(c.my), target_id = -1,
                                   _send_steer = true } }
  elseif res and not res.hit and (res.n or 0) > 0 and res.trk and (res.trk_n or 0) > 0
         and math.floor(C.BUILDER_SEND_STEER_PATHS or 0) >= 1
         and not (C.SEND_STEER_YIELD_SWERVE and swerving(state))
         and not (C.SEND_STEER_YIELD_ATTACK_TARGET and attack_firing(state)) then
    -- A send on the nav path with pill shots predicted: the prediction is
    -- safe only if the tank drives that path, so it does, for the steer
    -- window or the trip: to the square the track has it on at that tick.
    -- C.SEND_STEER_YIELD_ATTACK_TARGET: no lock while the take is firing.
    -- In refit_blkline_g45_off the lock (from an old nav path) drove p0 off
    -- its verified line at t=609, so it never fired at #14. The send still
    -- goes; with the tank parked the same check said miss, and he lived.
    local S = math.floor((C.BUILDER_SEND_STEER_SECONDS or 5) * BRAIN_TICKS_PER_SEC)
    local win = math.min(S, (res.trip or 0) + (res.lag or 0))
    local k = math.min(win, res.trk_n)
    if k >= 1 then
      local tmx, tmy = bit.rshift(res.trk[2 * k - 1], 8), bit.rshift(res.trk[2 * k], 8)
      -- The track's squares to the window end, for steering to follow.
      local path = trk_squares(res.trk, k)
      state._send_steer = { mx = tmx, my = tmy, until_t = now + win, nav = true,
                            path = path, t0 = now, lag = res.lag or 0, site = site,
                            goal_at = state.goal and { kind = state.goal.kind,
                              target_id = state.goal.target_id,
                              mx = state.goal.mx, my = state.goal.my },
                            arm0 = info.armour,
                            goal = { kind = "goto_tile", mx = tmx, my = tmy,
                                     wx = U.m2w(tmx), wy = U.m2w(tmy), target_id = -1,
                                     _send_steer = true } }
      if C.SEND_STEER_LETHAL_DROP and M.lethal_pill_at(world, info, tmx, tmy) then
        state._send_steer = nil
        print2(string.format("SEND_STEER_LETHAL t=%d end=(%d,%d) armour=%d -> no lock",
                             now or 0, tmx, tmy, info.armour or -1))
      end
      res.nav_lock = state._send_steer
    end
  end
  if res and not res.hit and not res.steer and not res.nav_lock and (res.n or 0) > 0
     and C.SEND_STEER_YIELD_ATTACK_TARGET and attack_firing(state) then
    res.fire_yield = true
  end
  M.log_pill_shot_pred(state, now, site, job, mx, my, res)
  return res
end

-- One BUILDER_PILL_SHOT_PRED line per refusal (hit) and per send with a
-- predicted blast that missed him (a close call: the nearest one). The
-- same site, job, verdict and pill on consecutive ticks prints once.
-- shot_tick: the brain tick the shell is fired (air = in the air now);
-- hit_tick: the brain tick it ends; miss_dist: squares from its blast to
-- him (0.00 for a square hit on his square).
function M.log_pill_shot_pred(state, now, site, job, mx, my, res)
  if not res then return end
  local h, verdict, pill, f, e, d
  if res.steer then
    h = res.nav_hit
    verdict, pill, f, e = "steer", h.pill, h.f, h.t
    local dx, dy = (h.lx or 0) - (h.sx or 0), (h.ly or 0) - (h.sy or 0)
    d = math.sqrt(dx * dx + dy * dy) / 256
    if h.solid then d = 0 end
  elseif res.hit then
    h = res.hit
    verdict, pill, f, e = "refuse", h.pill, h.f, h.t
    local dx, dy = (h.lx or 0) - (h.sx or 0), (h.ly or 0) - (h.sy or 0)
    d = math.sqrt(dx * dx + dy * dy) / 256
    if h.solid then d = 0 end
  elseif res.miss then
    verdict, pill, f, e = "close", res.miss.pill, res.miss.f, res.miss.e
    d = (res.miss.d or 0) / 256
  elseif res.nav_lock then
    verdict, e, d = "lock", 0, 0
  else
    return
  end
  local k = string.format("%s|%s|%s|%s", tostring(site), tostring(job), verdict, tostring(pill))
  state._bpsp = state._bpsp or {}
  local last = state._bpsp[k]
  state._bpsp[k] = now
  if BRAIN_DEBUG_MODE and res.us then
    print2(string.format("BPSP_US t=%d us=%.1f n=%d cands=%d", now or 0,
                         res.us_all or res.us, res.n or 0, res.cands and #res.cands or 0))
  end
  if last and now - last <= 1 then return end
  print2(string.format(
    "BUILDER_PILL_SHOT_PRED t=%d %s site=%s job=%s dest=(%d,%d) pill=#%s shot_tick=%s hit_tick=%d miss_dist=%.2f how=%s lag=%d jit=%d trip=%d shells=%d",
    now or 0, verdict, tostring(site), tostring(job), mx or -1, my or -1,
    tostring(pill), (f and f > 0) and tostring(now + f) or "air", (now or 0) + (e or 0),
    d, tostring(h and (h.nudge and (tostring(h.how) .. "+nudge") or h.how) or (res.miss and "miss")), res.lag or 0, res.jit or 0,
    res.trip or 0, res.n or 0) .. (res.dest_sq and " nosteer=dest_square" or "")
    .. (res.atk_target and " nosteer=attack_target" or "")
    .. (res.fire_yield and " nolock=attack_firing" or ""))
  if res.cands then
    for i, c in ipairs(res.cands) do
      local r = c.res or {}
      print2(string.format(
        "BUILDER_PILL_SHOT_CAND t=%d cand=%d off=%d to=(%d,%d) %s dmg=%d%s",
        now or 0, i, c.off or 0, c.mx or -1, c.my or -1,
        r.hit and ("hit pill=#" .. tostring(r.hit.pill) .. " how=" .. tostring(r.hit.how)) or "miss",
        r.tank_dmg or 0, (res.steer == c) and " chosen" or ""))
      if BRAIN_DEBUG_MODE and c.trk then
        local pts = {}
        for t = 1, (c.n or 0), 4 do
          pts[#pts + 1] = string.format("%d,%d", c.trk[2 * t - 1] or 0, c.trk[2 * t] or 0)
        end
        print2(string.format("BPSP_CAND t=%d i=%d chosen=%d pts=%s", now or 0, i,
                             (res.steer == c) and 1 or 0, table.concat(pts, ";")))
      end
    end
  end
  if BRAIN_DEBUG_MODE and res.trk and (res.trk_n or 0) > 0 and not res.steer then
    local pts = {}
    for t = 1, res.trk_n, 4 do
      pts[#pts + 1] = string.format("%d,%d", res.trk[2 * t - 1] or 0, res.trk[2 * t] or 0)
    end
    print2(string.format("BPSP_NAV t=%d lock=%s%s pts=%s", now or 0,
                         res.nav_lock and string.format("(%d,%d)@%d", res.nav_lock.mx,
                           res.nav_lock.my, res.nav_lock.until_t) or "none", res.hold and " trk=hold" or "",
                         table.concat(pts, ";")))
  end
  if BRAIN_DEBUG_MODE then
    for _, s in ipairs(res.shots or {}) do
      print2(string.format("BPSP_SHELL t=%d dest=(%d,%d) pill=%s f=%d x0=%.0f y0=%.0f x1=%.0f y1=%.0f end=%d hit=%d",
        now or 0, mx or -1, my or -1, tostring(s.pill or "air"), s.f or 0,
        s.x0 or 0, s.y0 or 0, s.x1 or 0, s.y1 or 0, (now or 0) + (s.e or 0), s.hit and 1 or 0))
    end
    local pts = {}
    local step = 4
    for t = 1, res.trip or 0, step do
      local lx, ly = EW.man_at(t)
      if lx then pts[#pts + 1] = string.format("%.0f,%.0f", lx, ly) end
    end
    print2(string.format("BPSP_TRIP t=%d dest=(%d,%d) lag=%d pts=%s", now or 0,
                         mx or -1, my or -1, res.lag or 0, table.concat(pts, ";")))
  end
end

-- -------------------------------------------------------------------------
-- Public: call once per tick (after world.update, before build decisions)
-- -------------------------------------------------------------------------
function M.update(info, tick, state)
  if state then track_state = state end
  predict_shells(info, tick)
  if tick % 10 == 0 then
    purge_shell_map(tick)
  end
end

-- -------------------------------------------------------------------------
-- Sustained "the TANK is in a firefight" clock (builder pool, 2026-09-02).
--
-- perc.under_fire is a SINGLE-TICK test -- "the danger field at our tile is
-- non-zero" -- and it is the wrong question for deciding whether to let the
-- LGM out. It is true through the quiet minutes of a standoff with a calm pill
-- in range, and it is false in the gap between two shells that are both aimed
-- at us. The man's risky moments are the two ENDS of his trip (splash at
-- departure, splash at return), so what matters is whether anything has
-- actually connected or is genuinely inbound RECENTLY.
--
-- Two pieces of evidence, both of which the brain already keeps:
--   * armour dropped since last tick (init.lua's state.took_damage_this_tick),
--   * a hostile/neutral shell whose closest approach IN OUR MOVING FRAME lands
--     inside SWERVE_HIT_RADIUS_WU -- i.e. shells_incoming_near's own hit test,
--     the same one the swerve uses to decide a shell WILL connect. A shell we
--     are successfully dodging reads as a miss and does not restart the clock.
--
-- update_fire_clock stamps state._tank_fire_tick on either; tank_fire_age
-- reports how long ago that was (nil = never, this game/life). Deterministic:
-- game ticks only, no wall clock.
-- -------------------------------------------------------------------------
function M.update_fire_clock(state, info, tick)
  if state._tank_fire_clock_tick == tick then return end
  state._tank_fire_clock_tick = tick
  local why = nil
  if state.took_damage_this_tick then
    why = "armour"
  else
    local will_hit = M.shells_incoming_near(info, info.tankx, info.tanky,
                                            C.SWERVE_SHELL_NEAR_WU)
    if will_hit then why = "shell" end
  end
  if why then
    state._tank_fire_tick = tick
    state._tank_fire_why  = why
  end
end

-- Ticks since the last hit / inbound shell, plus which of the two it was.
-- nil when nothing has ever hit us (a fresh spawn, a quiet game).
function M.tank_fire_age(state, tick)
  local t = state._tank_fire_tick
  if not t then return nil, nil end
  return tick - t, state._tank_fire_why
end

-- C.BUILDER_NO_IDLE_FARM_UNDER_FIRE (2026-11-04): an idle tree harvest is
-- blocked while the tank's fire clock is hot and it already holds
-- BUILDER_NO_IDLE_FARM_MIN_TREES trees. Returns the fire age and the minimum
-- when blocked, nil otherwise (and always nil with the knob off). Asked by
-- builder.decide's on-path farm and the builder pool's farm rows.
function M.idle_farm_blocked(state, info, now)
  if not C.BUILDER_NO_IDLE_FARM_UNDER_FIRE then return nil end
  local min = C.BUILDER_NO_IDLE_FARM_MIN_TREES or C.FARM_ENEMY_MIN_TREES
  if (info.trees or 0) < min then return nil end
  local age = M.tank_fire_age(state, now)
  if age ~= nil and age < (C.BUILDER_POOL_UNDER_FIRE_TICKS or 100) then
    return age, min
  end
  return nil
end

-- =========================================================================
-- vulnerability / imdanger — the two build scores
-- =========================================================================
-- Both are 0-100, clamped, and HIGHER IS BETTER. 50 is neutral. They exist so
-- the decision "should I dump a pill right now" reads two separate questions
-- instead of one armour threshold:
--
--   vulnerability — what I stand to lose (armour, cargo). Intrinsic.
--   imdanger      — what is arriving at me (cover, exposure, shells, odds).
--                   Environmental; says nothing about our own state.
--
-- Both return the score AND a terms table, because every printed breakdown
-- has to let the final number be recomputed by hand. All distances Euclidean,
-- in map tiles; boundary values belong to the closer, higher-weighted band.
-- =========================================================================

local function clamp01_100(v)
  if v < 0 then return 0 elseif v > 100 then return 100 end
  return v
end

-- Carry term: 0 pills is the safest we get (nothing to lose), 1 pill is
-- neutral, and it falls linearly to the floor at VULN_CARRY_SATURATE.
local function carry_term(n)
  if n <= 0 then return C.VULN_CARRY_EMPTY end
  local span = C.VULN_CARRY_SATURATE - 1
  if span <= 0 then return C.VULN_CARRY_FULL end
  local t = (n - 1) / span
  if t > 1 then t = 1 end
  return C.VULN_CARRY_FULL * t
end

-- M.vulnerability(info) -> score, terms
function M.vulnerability(info)
  local armour = info.armour or 0
  if armour > C.VULN_ARMOUR_CAP then armour = C.VULN_ARMOUR_CAP end
  local t_armour = (armour / C.VULN_ARMOUR_CAP) * C.VULN_ARMOUR_SPAN
                   - (C.VULN_ARMOUR_SPAN / 2)
  local pills    = info.carried_pills or 0
  local t_carry  = carry_term(pills)
  local score    = clamp01_100(50 + t_armour + t_carry)
  return score, { armour = t_armour, carry = t_carry,
                  armour_raw = info.armour or 0, pills = pills }
end

-- Distance weight for the cover term. A pillbox's real reach is 8 tiles
-- (PILLBOX_RANGE 2048 WU / 256). The 8..9 band is PILL_RANGE_MAP's deliberate
-- one-tile margin, kept as a small credit for a pill that nearly covers us.
local function cover_weight(d)
  if d <= 4 then return C.IMD_COVER_W_NEAR end
  if d <= 8 then return C.IMD_COVER_W_MID end
  if d <= 9 then return C.IMD_COVER_W_FAR end
  return 0
end

local function odds_weight(d)
  if d <= C.IMD_ODDS_NEAR_TILES then return C.IMD_ODDS_W_NEAR, true end
  if d <= C.IMD_ODDS_FAR_TILES  then return C.IMD_ODDS_W_FAR,  false end
  return 0, false
end

-- Published so goals.lua's take_cover scorer prices a CANDIDATE TILE with the
-- exact same distance bands imdanger prices the tank's own tile with. Two
-- copies of these ladders would drift and the panel numbers would stop
-- reconciling with the SCORES line.
M.cover_weight = cover_weight
M.odds_weight  = odds_weight

-- Is some ally already engaging enemy tank `id`? Read from the /info state
-- slate. Two guards matter: gate on goal == "attack_tank" FIRST, because
-- `target` is a PILL id when the ally's goal is attack_pill (an ally attacking
-- pill #3 would otherwise suppress enemy tank player 3), and only trust a
-- slate fresh enough to still describe reality.
local function enemy_is_ally_engaged(now, id)
  if id == nil then return false, nil, nil end
  for pn, slot in ally_state.iter_active(now, C.SCORE_ALLY_MAX_AGE) do
    local inf = slot.info
    if inf and inf.goal == "attack_tank" then
      local tgt = tonumber(inf.target)
      if tgt ~= nil and tgt == id then
        -- Age reported so a suppression traced in the log can be judged: a
        -- slate is only as good as how recently the ally sent it.
        return true, pn, now - (slot.last_tick or now)
      end
    end
  end
  return false, nil, nil
end

-- M.imdanger(info, world, state) -> score, terms
--
-- `state` supplies only state.tick (for slate freshness). `world` supplies
-- world.pills for the cover term. Neither is required as a module.
function M.imdanger(info, world, state)
  local now = (state and state.tick) or 0
  local tmx = bit.rshift(info.tankx, 8)
  local tmy = bit.rshift(info.tanky, 8)

  -- cover (0 .. +IMD_COVER_MAX): our own pillboxes protecting us. They shoot
  -- at whatever is attacking us, so being inside one's range is real cover.
  -- Friendly AND allied, deployed only. A heated pill counts triple because
  -- the engine halves its reload per hit.
  local units, n_cover, n_heated = 0, 0, 0
  local cover_pills = nil   -- viz: every contributing pill with its units
  for _, p in pairs((world and world.pills) or {}) do
    if (p.owner == "friendly" or p.owner == "allied")
       and not p.in_tank and (p.health or 0) > 0 then
      local d = U.edist(tmx, tmy, p.mx, p.my)
      local w = cover_weight(d)
      if w > 0 then
        local hot = (p.anger or 0) >= C.HEATED_ANGER
        local u   = w * (hot and C.IMD_COVER_HEATED_MULT or 1)
        units   = units + u
        n_cover = n_cover + 1
        if hot then n_heated = n_heated + 1 end
        if BRAIN_DEBUG_MODE then
          cover_pills = cover_pills or {}
          cover_pills[#cover_pills + 1] = { mx = p.mx, my = p.my, d = d, u = u, hot = hot }
        end
      end
    end
  end
  local t_cover = units * C.IMD_COVER_PER_UNIT
  if t_cover > C.IMD_COVER_MAX then t_cover = C.IMD_COVER_MAX end

  -- exposure (0 .. IMD_EXPOSURE_MAX): a hostile pill has our tile in range, so
  -- this is bad ground to linger on. threat.pill_at, NOT threat.at or
  -- danger_at -- those fold in tanks and shell stamps, counted in their own
  -- terms below. Note this only really registers once a pill is ANGRY (anger
  -- rises on damage taken, never from firing at us), which is correct rather
  -- than a gap: a calm pill's threat to us IS its shells, and the shells term
  -- already counts those. This term means "ground covered by a pill that is
  -- firing fast".
  local pill_at  = threat.pill_at(tmx, tmy) or 0
  local expo_frac = pill_at / C.IMD_EXPOSURE_DIV
  if expo_frac > 1 then expo_frac = 1 end
  local t_expo = C.IMD_EXPOSURE_MAX * expo_frac

  -- shells (0 / ONE / MANY): hostile shots arriving near us.
  local _, sdetail = M.shells_incoming_near(info, info.tankx, info.tanky,
                                            C.IMD_SHELLS_RADIUS_WU)
  local n_shells = 0
  for i = 1, #sdetail do
    if (sdetail[i].dist or 1e9) <= C.IMD_SHELLS_RADIUS_WU then
      n_shells = n_shells + 1
    end
  end
  local t_shells = 0
  if n_shells >= 2 then t_shells = C.IMD_SHELLS_MANY
  elseif n_shells == 1 then t_shells = C.IMD_SHELLS_ONE end

  -- odds (0 .. IMD_ODDS_MAX): are we outnumbered by tanks right now. Our own
  -- tank is NOT in info.objects, so nothing is added for self -- this measures
  -- who is around me, not headcount. (perc.allied_tank_count does `+ 1 = us`
  -- and cannot be reused here.)
  local near_net, far_net = 0, 0
  local n_enemy, n_ally, n_skipped = 0, 0, 0
  local skipped, counted = nil, nil
  if info.objects then
    for _, ob in ipairs(info.objects) do
      if ob.type == OBJECT_TANK then
        local omx, omy = bit.rshift(ob.x, 8), bit.rshift(ob.y, 8)
        local d = U.edist(tmx, tmy, omx, omy)
        local w, is_near = odds_weight(d)
        if w > 0 then
          if (bit.band(ob.info, OBJECT_HOSTILE)) ~= 0 then
            local engaged, by, age = enemy_is_ally_engaged(now, ob.idnum)
            if engaged then
              n_skipped = n_skipped + 1
              if BRAIN_DEBUG_MODE then
                skipped = skipped or {}
                skipped[#skipped + 1] = { id = ob.idnum, d = d, by = by, age = age,
                                          mx = omx, my = omy }
              end
            else
              n_enemy = n_enemy + 1
              if is_near then near_net = near_net + w else far_net = far_net + w end
              if BRAIN_DEBUG_MODE then
                counted = counted or {}
                counted[#counted + 1] = { id = ob.idnum, d = d, w = w,
                                          near = is_near, foe = true,
                                          mx = omx, my = omy }
              end
            end
          else
            n_ally = n_ally + 1
            if is_near then near_net = near_net - w else far_net = far_net - w end
            if BRAIN_DEBUG_MODE then
              counted = counted or {}
              counted[#counted + 1] = { id = ob.idnum, d = d, w = w,
                                        near = is_near, foe = false,
                                        mx = omx, my = omy }
            end
          end
        end
      end
    end
  end
  local t_near = -near_net * C.IMD_ODDS_SCALE
  if t_near > 0 then t_near = 0 elseif t_near < C.IMD_ODDS_MAX then t_near = C.IMD_ODDS_MAX end
  local t_far = -far_net * C.IMD_ODDS_SCALE
  if t_far > 0 then t_far = 0 elseif t_far < C.IMD_ODDS_FAR_MAX then t_far = C.IMD_ODDS_FAR_MAX end
  local t_odds = t_near + t_far
  if t_odds > 0 then t_odds = 0 elseif t_odds < C.IMD_ODDS_MAX then t_odds = C.IMD_ODDS_MAX end

  local score = clamp01_100(50 + t_cover + t_expo + t_shells + t_odds)
  return score, {
    cover = t_cover, exposure = t_expo, shells = t_shells, odds = t_odds,
    cover_units = units, n_cover = n_cover, n_heated = n_heated,
    pill_at = pill_at, n_shells = n_shells,
    near = t_near, far = t_far, near_net = near_net, far_net = far_net,
    n_enemy = n_enemy, n_ally = n_ally, n_skipped = n_skipped,
    skipped = skipped, counted = counted, cover_pills = cover_pills,
  }
end

-- =========================================================================
-- The panic build trigger
-- =========================================================================
-- Dump a pill into the ground NOW, because we are about to lose what we are
-- carrying. Replaces a bare armour threshold: armour alone said nothing about
-- whether anything was actually threatening us, which is how a bot at armour
-- 10 with no enemy in sight dumped four pills in 200 ticks.
--
--   threshold = min(35, 50 - vulnerability * 0.8)
--   panic     = carrying and builder aboard and not in a boat
--               and vulnerability <= 50 and imdanger <= threshold
--
-- The sliding threshold is the whole idea: the more we stand to lose, the less
-- arriving danger it takes to justify banking it. The cap at 35 is
-- load-bearing -- anything reading 40 or above can never panic at any armour,
-- which permanently excludes quiet ground (50) and distant-only outnumbering
-- (40). Without it a nearly-dead bot would panic on an empty field.
function M.panic_threshold(vuln)
  local t = 50 - vuln * 0.8
  if t > 35 then t = 35 end
  return t
end

-- M.should_panic_build(state, info) -> bool, threshold, why
--
-- NO HYSTERESIS, deliberately. If conditions improve the bot should stop
-- panicking. A panic build is a single tick -- pick_goal, set_mode and decide
-- all run in the same brain tick, so it fires, picks a spot at ring 1-5 and
-- dispatches before the tick ends -- after which man_status is no longer
-- LGM_INTANK and it cannot re-fire until the builder is home. That bounds it
-- at one pill per builder round trip whatever the scores do meanwhile, which
-- is what hysteresis would have been protecting, so there is nothing left for
-- it to buy.
function M.should_panic_build(state, info)
  local carrying = (info.carried_pills or 0) >= 1
  -- Carrying is NOT implied by the scores and has to be stated: at armour 0
  -- with no pills, vulnerability is 50 + (-25) + 25 = exactly 50, which passes
  -- the inclusive gate -- so under fire an empty tank would panic with nothing
  -- to place, electing a cost-1 goal that dead-ends at no dispatch. Carrying
  -- nothing RAISES vulnerability, because having nothing to lose is safer.
  if not carrying then return false, nil, "not_carrying" end
  if info.man_status ~= C.LGM_INTANK then return false, nil, "lgm_out" end
  if info.inboat then return false, nil, "inboat" end

  return M.panic_scores(state)
end

-- M.panic_scores(state) -> bool, threshold, why
--
-- The SCORE half of should_panic_build, with the builder/carry/boat gates
-- left out. should_panic_build calls it after its own gates, so the two can
-- never disagree about the numbers; take_cover calls it directly to ask "do
-- the scores say panic?" for the case where the answer is yes but the panic
-- REACTION (a build) is impossible -- lgm_out / not_carrying / inboat. That
-- combination is exactly incident A: panic true, no builder, nothing happened.
function M.panic_scores(state)
  local v = state.vuln
  local i = state.imdanger
  if v == nil or i == nil then return false, nil, "no_scores" end
  if v > 50 then return false, nil, "vuln_ok" end

  local thresh = M.panic_threshold(v)
  if i > thresh then return false, thresh, "imdanger_ok" end
  return true, thresh, "panic"
end

-- M.scores(info, world, state) -> vuln, imd, vterms, iterms
-- Computes both and logs the full breakdown. Kept as one call so the log line
-- is emitted once per tick with both halves, rather than twice out of order.
function M.scores(info, world, state)
  local v, vt = M.vulnerability(info)
  local i, it = M.imdanger(info, world, state)
  print2(string.format(
    "SCORES t=%d vuln=%.1f = 50 + arm{%+.1f}(%d/%d) + carry{%+.1f}(%d pills)",
    (state and state.tick) or 0, v, vt.armour, vt.armour_raw,
    C.VULN_ARMOUR_CAP, vt.carry, vt.pills))
  -- near_net/far_net are printed alongside the clamped contributions so odds is
  -- derivable, not merely checkable: near = clamp(-35,0, -near_net * SCALE).
  print2(string.format(
    "       imdanger=%.1f = 50 + cover{%+.1f}(%.2fu %dp %dhot) + expo{%+.1f}(pill_at=%.0f)"
    .. " + shells{%+.1f}(%d near) + odds{%+.1f}(near{%+.1f}=net %.2f, far{%+.1f}=net %.2f;"
    .. " %de %da %dskip)",
    i, it.cover, it.cover_units, it.n_cover, it.n_heated, it.exposure, it.pill_at,
    it.shells, it.n_shells, it.odds, it.near, it.near_net, it.far, it.far_net,
    it.n_enemy, it.n_ally, it.n_skipped))
  if it.counted then
    for _, t in ipairs(it.counted) do
      print2(string.format("       ODDS %-5s #%d @%.1ft ring=%s w=%.2f",
                           t.foe and "enemy" or "ally", t.id or -1, t.d or -1,
                           t.near and "near" or "far", t.w or 0))
    end
  end
  if it.skipped then
    for _, s in ipairs(it.skipped) do
      print2(string.format(
        "       ODDS skip enemy #%d @%.1ft — engaged by ally #%d (slate age %dt)",
        s.id or -1, s.d or -1, s.by or -1, s.age or -1))
    end
  end
  return v, i, vt, it
end

-- =========================================================================
-- M.fire_block(state, world, info, keys, taps, now) -> keys, taps
--
-- The last check before the keys go out. If we press fire now, will the
-- shell for sure kill our own builder, or a builder we know is an ally's,
-- within C.FIRE_BLOCK_WINDOW_SECONDS? If so, take the fire bit off both the
-- held keys and the taps. Movement keys stay as they are.
--
-- "For sure" means: the map stays as it is now, the builder walks at his
-- usual speed and is not stopped, and the shell flies through the map as it
-- is now. Only what this player can see is used.
--
-- Our shell, as the engine fires it (tank.c tankUpdate, shells.c
-- shellsAddItem):
--   * angle: the tank's float angle (info.tank_angle);
--   * start: tank + shell_start_add (classic 5) x utilCalcDistance(angle,
--     shell_speed), whole numbers (C.SHELL_MODEL_RULES_ALL: the rule's
--     value; off: always 5);
--   * steps: utilCalcDistanceHP (x256, rounded) with a carried fraction
--     (shellAdvance1Tick);
--   * moves: shellLifeTicks = 1 + (int)(shell_life * gunrange / 2) -
--     shell_start_add;
--   * each world tick it moves, then shellsCalcCollision tests, in order:
--     (1) a live pill (armour > 0, not in a tank) on its square: blast at
--     the square's centre; (2) any tank but ours within tank_hit_radius
--     (112, strictly less): blast where the shell is; (3) a base that
--     stops it (util.base_stops_tank_shell): blast at the centre; (4) not
--     on a base, terrain that is not passable (mapIsPassable: building,
--     half building, forest, boat; on a boat also grass, road, rubble,
--     swamp): blast at the centre;
--   * with no hit, it blasts where it stands one tick after its last move.
-- The builder kill test is lgm.c lgmBlastCatches (blast_catches above):
-- on a solid blast square (building, half building, pill, base) only a
-- builder on that square dies; else a builder within 128 WU dies. A
-- builder in his tank is safe.
--
-- Where each builder is on each tick:
--   * ours: we know where we sent him (state._lgm_dispatch). He walks there
--     (cpf_lgm_walk_path_wu, the engine's walk), stays rules.lgm_build_ticks
--     ticks, then walks back to the tank's square and is safe in the tank.
--     Once he has been at the spot, or he walks away from it, he is on the
--     way back. With no known spot he walks back. A build order sent this
--     tick (he is still in the tank) starts at lgm.c's start offset.
--   * an ally's builder we can see (OBJECT_BUILDMAN, not hostile): the
--     ally's own lgmd advert gives his spot; he walks there, stays, then
--     walks back to the ally's tank if we can see it (else he stays). With
--     no advert he keeps the motion we saw over the last few ticks. With no
--     motion seen he stands where he is.
-- Which place is tested: a bot's shell is rewound one tick against every
-- builder (shells.c SHELL_LGM_REWIND_LESS and shellsBlastTestBuilder: a
-- bot's rewind is always 1), so the engine tests the builder where he was
-- one tick before the blast. We test that tick, and
-- C.FIRE_BLOCK_TIMING_SLACK_TICKS ticks to each side for the input delay.
-- A tick before now uses the place we saw him at on that tick.
-- State lives in state._fire_block (think() has no free upvalue).
-- =========================================================================

-- lgm.h LGM_MIN_GOAL / LGM_MAX_GOAL: the builder is at his spot when he is
-- this close on both axes. An engine fact.
local LGM_GOAL_BOX = 16
-- The engine's own numbers when info.rules does not carry them (and the
-- start with C.SHELL_MODEL_RULES_ALL off).
local FB_SHELL_START_ADD = 5
local FB_BASE_SPEED = 32
local FB_BASE_LIFE = 8
-- How many seen positions a builder keeps (for his motion, and for the
-- ticks before now that the rewind tests).
local FB_HIST = 5

-- Builder place per tick: TL[2t+1], TL[2t+2] for t = 0 .. n, or false
-- when he is in the tank at t. Reused, one builder at a time.
local TL = {}
local WB = {}

local function fb_round(x)
  if x >= 0 then return math.floor(x + 0.5) end
  return -math.floor(-x + 0.5)
end

-- utilCalcDistance / utilCalcDistanceHP for a float bradian angle.
local function fb_dist(angle, speed, scale)
  local a = angle - 64
  if a < 0 then a = a + 256 end
  local rad = a * (2 * math.pi / 256)
  return fb_round(speed * math.cos(rad) * scale),
         fb_round(speed * math.sin(rad) * scale)
end

local function fb_in_box(x, y, cx, cy, slack)
  local b = LGM_GOAL_BOX + (slack or 0)
  local dx, dy = x - cx, y - cy
  return dx >= -b and dx <= b and dy >= -b and dy <= b
end

-- Fill TL from tick `t0` with a walk from (sx, sy) to square (mx, my).
-- (bx, by): the blessed square (default: the target square).
-- Returns the next free tick, the last place and whether he got there.
local function fb_walk(t0, last, sx, sy, mx, my, bx, by)
  local need = last - t0 + 1
  if need <= 0 then return t0, sx, sy, false end
  if type(cpf_lgm_walk_path_wu) ~= "function" then return t0, sx, sy, false end
  local n = cpf_lgm_walk_path_wu(math.floor(sx), math.floor(sy), mx, my, bx or mx, by or my,
                                 need, C.BUILDER_POOL_LGM_STUCK_TICKS or 150, WB) or 0
  local x, y = sx, sy
  local t = t0
  for i = 1, n do
    if t > last then break end
    x, y = WB[i * 2 - 1], WB[i * 2]
    TL[t * 2 + 1], TL[t * 2 + 2] = x, y
    t = t + 1
  end
  local there = fb_in_box(x, y, mx * 256 + 128, my * 256 + 128)
  return t, x, y, there
end

-- Fill TL[t0 .. last] with one place (x, y), or false for "in the tank".
local function fb_hold(t0, last, x, y)
  for t = t0, last do
    if x then TL[t * 2 + 1], TL[t * 2 + 2] = x, y
    else TL[t * 2 + 1], TL[t * 2 + 2] = false, false end
  end
  return last + 1
end

-- The errand from now: phase "go" (to the spot), "dwell" (at the spot,
-- `dwell` ticks left) or "back" (to home). home_mx nil = no home known
-- (he stays where the walk ends). Returns a short text of the model.
local function fb_timeline(last, x, y, phase, dmx, dmy, dwell, home_mx, home_my)
  TL[1], TL[2] = x, y
  local t = 1
  if phase == "go" then
    local there
    t, x, y, there = fb_walk(t, last, x, y, dmx, dmy)
    if not there then
      -- Stuck, or the window ends first: he stays where the walk ends.
      fb_hold(t, last, x, y)
      return "go"
    end
    phase = "dwell"
  end
  if phase == "dwell" then
    t = fb_hold(t, math.min(last, t + math.max(0, dwell) - 1), x, y)
    phase = "back"
  end
  -- t: the tick his walk home starts (the second result).
  if t > last then return "dwell", t end
  if home_mx == nil then
    fb_hold(t, last, x, y)
    return "back_nohome", t
  end
  -- C.BUILDER_SIM_STUCK_BLESS: he stands on a square with man speed 0
  -- (the wall he built): that square is his blessed one (walk_home above).
  local bx, by = nil, nil
  if C.BUILDER_SIM_STUCK_BLESS and type(cpf_lgm_man_speed) == "function" then
    local smx, smy = bit.rshift(math.floor(x), 8), bit.rshift(math.floor(y), 8)
    if (cpf_lgm_man_speed(smx, smy) or 1) <= 0 then bx, by = smx, smy end
  end
  local home
  t, x, y, home = fb_walk(t, last, x, y, home_mx, home_my, bx, by)
  if home then fb_hold(t, last, false, false)
  else fb_hold(t, last, x, y) end
  return "back"
end

-- Linear motion from the seen positions (an ally builder with no advert).
local function fb_timeline_motion(last, x, y, vx, vy)
  for t = 0, last do
    TL[t * 2 + 1], TL[t * 2 + 2] = x + vx * t, y + vy * t
  end
end

-- Our shell fired now. Returns blast tick (world ticks from now), x, y,
-- pill_hit (the square rule for sure), how; or nil (off the map).
local FB_TANKS = {}
local function fb_shell(world, info)
  local rules = info.rules or {}
  local speed = rules.shell_speed or FB_BASE_SPEED
  local life = rules.shell_life or FB_BASE_LIFE
  local angle = info.tank_angle or info.direction or 0
  local len = (info.gunrange or 14) / 2
  local add = FB_SHELL_START_ADD
  if C.SHELL_MODEL_RULES_ALL and type(rules.shell_start_add) == "number"
     and rules.shell_start_add >= 0 then
    add = rules.shell_start_add
  end
  local moves = 1 + math.floor(life * len) - add
  if moves < 0 then moves = 0 end
  local ax, ay = fb_dist(angle, speed, 1)
  local hx, hy = fb_dist(angle, speed, 256)
  local x = info.tankx + add * ax
  local y = info.tanky + add * ay
  local accx, accy = 0, 0
  local on_boat = info.inboat and true or false
  local hit_r = rules.tank_hit_radius or C.TANK_HIT_RADIUS_WU or 112
  local hit2 = hit_r * hit_r
  local nt = 0
  for _, ob in ipairs(info.objects or {}) do
    if ob.type == OBJECT_TANK and ob.x and ob.y and ob.idnum ~= info.player_number then
      FB_TANKS[nt * 2 + 1], FB_TANKS[nt * 2 + 2] = ob.x, ob.y
      nt = nt + 1
    end
  end
  for k = 1, moves do
    -- shellAdvance1Tick: whole steps off a x256 carry (arithmetic shift).
    accx = accx + hx
    accy = accy + hy
    local mvx = math.floor(accx / 256)
    local mvy = math.floor(accy / 256)
    accx = accx - mvx * 256
    accy = accy - mvy * 256
    x = x + mvx
    y = y + mvy
    if x < 0 or x > 0xFFFF or y < 0 or y > 0xFFFF then return nil end
    local smx, smy = bit.rshift(x, 8), bit.rshift(y, 8)
    local cx, cy = smx * 256 + 128, smy * 256 + 128
    local key = smy * 256 + smx
    -- (1) a live pill.
    local lst = world and world.pill_at and world.pill_at[key]
    if lst then
      for i = 1, #lst do
        local p = lst[i].pill
        if p and (p.health or 0) > 0 and not p.in_tank then
          return k, cx, cy, true, "pill"
        end
      end
    end
    -- (2) a tank but ours.
    for i = 0, nt - 1 do
      local dx, dy = x - FB_TANKS[i * 2 + 1], y - FB_TANKS[i * 2 + 2]
      if dx * dx + dy * dy < hit2 then return k, x, y, false, "tank" end
    end
    -- (3) a base; (4) terrain.
    local be = world and world.base_at and world.base_at[key]
    if be then
      local b = be.base
      if b and not b._ally_only and U.base_stops_tank_shell(world, b, on_boat) then
        return k, cx, cy, true, "base"
      end
    else
      local tt = U.ttype(smx, smy)
      if tt == C.T_BUILDING or tt == C.T_HALFBUILD then
        return k, cx, cy, true, "wall"
      end
      if tt == C.T_FOREST or tt == C.T_BOAT then
        return k, cx, cy, false, "terrain"
      end
      if on_boat and (tt == C.T_GRASS or tt == C.T_ROAD
                      or tt == C.T_RUBBLE or tt == C.T_SWAMP) then
        return k, cx, cy, false, "land"
      end
    end
  end
  return moves + 1, x, y, false, "expiry"
end
M.fb_shell = fb_shell   -- for test_shell_model_all.lua

-- Track one builder's errand across ticks: has he been at his spot, and is
-- he walking away from it. `tr` is his record in state._fire_block.
local function fb_track(tr, key, x, y, dcx, dcy, now, box_slack)
  if tr.key ~= key then
    tr.key = key
    tr.arrive = nil
    tr.back = false
    tr.lastd = nil
  end
  if dcx then
    local d = U.rdist(x, y, dcx, dcy)   -- world units
    if fb_in_box(x, y, dcx, dcy, box_slack) then
      if not tr.arrive then tr.arrive = now end
    elseif tr.arrive then
      tr.back = true           -- he was there and has left
    elseif tr.lastd and d > tr.lastd + 8 then
      tr.back = true           -- he turned away before he got there
    end
    tr.lastd = d
  end
end
M.fb_track = fb_track   -- steering.lgm_chase_pace (C.LGM_PACE_ONLY_CHASING)

-- Keep the place we saw a builder at this tick (newest first). A gap of
-- more than 2 ticks starts the list again.
local function fb_hist_push(tr, x, y, now)
  local h = tr.hist
  if tr.hist_tick == now then return end
  if tr.hist_tick and now - tr.hist_tick > 2 then
    for i = #h, 1, -1 do h[i] = nil end
  end
  table.insert(h, 1, { x = x, y = y, t = now })
  if #h > FB_HIST then h[#h] = nil end
  tr.hist_tick = now
end

-- Does a blast at (ex, ey) on tick T kill the builder in TL? The engine
-- tests him one tick before the blast (the bot's rewind), so T - 1 is the
-- centre of the ticks tested. A tick before now (t < 0) is the place in
-- hist (seen positions, newest first) from that tick, if we have one.
local function fb_catches(world, T, last, ex, ey, kill2, pill_hit, hist, now)
  local S = math.max(0, math.floor(C.FIRE_BLOCK_TIMING_SLACK_TICKS or 1))
  for t = T - 1 - S, T - 1 + S do
    local lx, ly = nil, nil
    if t >= 0 and t <= last then
      lx, ly = TL[t * 2 + 1], TL[t * 2 + 2]
    elseif t < 0 and hist then
      for i = 1, #hist do
        if hist[i].t == now + t then lx, ly = hist[i].x, hist[i].y; break end
      end
    end
    if lx and blast_catches(world, lx, ly, ex, ey, kill2, pill_hit) then
      return t, lx, ly
    end
  end
  return nil
end

-- PT2_START_BUILDER_SAFE (pt2_attack.current_trip): where our own builder
-- is on each tick t = 0 .. last from now, from what the brain sees of him,
-- not from a walk estimate. The same model fire_block uses: his real
-- arrival at his spot (the tracker below, kept every think), the
-- rest of his stay there, then the engine's own walk home
-- (cpf_lgm_walk_path_wu: straight at the tank, blocked squares slide or
-- stop him). A walk that cannot be made leaves him where it ends.
-- Returns out[t] = { x, y } in tiles or false (in the tank), and the model
-- text; or nil when he is not out or the tracker has not seen him.
function M.own_builder_timeline(state, info, now, last)
  local fb = state and state._fire_block
  local own = fb and fb.own
  if not own or info.man_status ~= C.LGM_MOVING or not info.man_x or not info.man_y then
    return nil
  end
  if not own.hist_tick or now - own.hist_tick > 1 then return nil end
  local disp = state._lgm_dispatch
  local rules = info.rules or {}
  local dwell_full = rules.lgm_build_ticks or C.LGM_BUILD_TIME or 20
  local tmx, tmy = bit.rshift(info.tankx or 0, 8), bit.rshift(info.tanky or 0, 8)
  local model
  if disp and not own.back and own.key == disp.tick then
    if own.arrive then
      model = fb_timeline(last, info.man_x, info.man_y, "dwell", disp.x, disp.y,
                          dwell_full - (now - own.arrive), tmx, tmy)
    else
      model = fb_timeline(last, info.man_x, info.man_y, "go", disp.x, disp.y,
                          dwell_full, tmx, tmy)
    end
  else
    model = fb_timeline(last, info.man_x, info.man_y, "back", nil, nil, 0, tmx, tmy)
  end
  local out = {}
  for t = 0, last do
    local x, y = TL[t * 2 + 1], TL[t * 2 + 2]
    out[t] = x and { x / 256, y / 256 } or false
  end
  return out, model
end

-- -------------------------------------------------------------------------
-- C.BUILDER_SIM_TANK_MOVE (2): the tank's own moves while our builder is
-- out. M.builder_out_plan_hit(state, world, info, now) -> hit or nil: the
-- send check's sim from now: our tank on the track of the plan it has now
-- (M.our_track_long along the nav chain; none: it stands), pushed by the
-- shells in the air that hit it (knock_track); our builder as
-- own_builder_timeline sees him (to his spot, his stand) and then the
-- engine's walk home (walk_home) to that track; each shell in the air
-- flown at them (fly_shell, the send check's margins). hit: the first
-- shell that kills him (fly_shell's h).
-- -------------------------------------------------------------------------
local BO_CX = {}
local BO = { t_back = nil, made = false, n = 0, trk_n = 0, trk = nil }

local function bo_man_at(_, _, t)
  if t < 0 then t = 0 end
  local tb = BO.t_back
  if tb and t >= tb then
    if not BO.made then
      BO.made = true
      local k0 = math.max(0, tb - 1)
      local x, y = TL[k0 * 2 + 1], TL[k0 * 2 + 2]
      BO.ret_n, BO.home_k = 0, 0
      if x then
        local info = BO.info
        local rules = info.rules or {}
        local refuel = rules.man_speed_refuel_base or C.MAN_SPEED_BLESSED or 16
        BO.ret_n, BO.home_k = walk_home(x, y, k0, math.max(0, BO.n - k0), BO.dmx, BO.dmy,
                                        BO.trk_n, BO.trk, info.tankx, info.tanky,
                                        info.inboat, refuel, refuel)
      end
    end
    local k = t - (tb - 1)
    if BO.home_k and k >= BO.home_k then return nil end
    if BO.ret_n < 1 then
      local k0 = math.max(0, tb - 1)
      return TL[k0 * 2 + 1] or nil, TL[k0 * 2 + 2] or nil
    end
    if k > BO.ret_n then k = BO.ret_n end
    return RET[2 * k - 1], RET[2 * k]
  end
  if t > BO.n then t = BO.n end
  local x, y = TL[t * 2 + 1], TL[t * 2 + 2]
  if not x then return nil end
  return x, y
end

function M.builder_out_plan_hit(state, world, info, now)
  if info.man_status ~= C.LGM_MOVING or not info.man_x or not info.man_y then return nil end
  if type(cpf_lgm_walk_path_wu) ~= "function" then return nil end
  local objs = info.objects
  if not objs then return nil end
  local any = false
  for _, ob in ipairs(objs) do
    if ob.type == OBJECT_SHOT then any = true; break end
  end
  if not any then return nil end
  local N = C.LGM_SHELL_PREDICT_TICKS or 63
  -- His place from now (own_builder_timeline's model), with no walk home.
  -- C.BUILDER_OUT_RESIM_HORIZON ticks ahead: his whole return and the
  -- tank's plan.
  local fb = state and state._fire_block
  local own = fb and fb.own
  local disp = state._lgm_dispatch
  local rules = info.rules or {}
  local dwell_full = rules.lgm_build_ticks or C.LGM_BUILD_TIME or 20
  local last = math.max(N + 1, math.floor(C.BUILDER_OUT_RESIM_HORIZON or 250))
  local model, t_back
  if own and own.hist_tick and now - own.hist_tick <= 1 and disp
     and not own.back and own.key == disp.tick then
    if own.arrive then
      model, t_back = fb_timeline(last, info.man_x, info.man_y, "dwell", disp.x, disp.y,
                                  dwell_full - (now - own.arrive), nil, nil)
    else
      model, t_back = fb_timeline(last, info.man_x, info.man_y, "go", disp.x, disp.y,
                                  dwell_full, nil, nil)
    end
  else
    model, t_back = fb_timeline(last, info.man_x, info.man_y, "back", nil, nil, 0, nil, nil)
  end
  BO.t_back, BO.made, BO.n, BO.info = t_back, false, last, info
  BO.dmx, BO.dmy = disp and disp.x or -1, disp and disp.y or -1
  -- Our tank on its plan now, pushed by the shells that hit it.
  local trk_n, trk = M.our_track_long(world, info, last)
  local nt = 1
  TANKS[1], TANKS[2], TANKS[3] = info.tankx, info.tanky, info.player_number
  for _, ob in ipairs(objs) do
    if ob.type == OBJECT_TANK and ob.x and ob.y then
      TANKS[nt * 3 + 1], TANKS[nt * 3 + 2], TANKS[nt * 3 + 3] = ob.x, ob.y, ob.idnum
      nt = nt + 1
    end
  end
  trk_n, trk = knock_track(world, info, nt, trk_n, trk, last, KTRK_BO, nil)
  BO.trk_n, BO.trk = trk_n, trk
  local cx = BO_CX
  local KILL = C.LGM_SHELL_KILL_RADIUS_WU or 128
  -- C.BUILDER_SEND_KILL_FROM_RULES: the live blast reach (144 classic).
  if C.BUILDER_SEND_KILL_FROM_RULES then KILL = U.lgm_open_blast_reach() end
  cx.MARGIN2, cx.TMARGIN2 = nil, nil
  local SM = M.steer_margin(info, now)
  if math.floor(C.BUILDER_SEND_STEER_PATHS or 0) >= 1 and SM > 0 then
    cx.MARGIN2 = (KILL + SM) ^ 2
    if C.BUILDER_SEND_STEER_MARGIN_TANK then
      cx.TMARGIN2 = ((C.TANK_HIT_RADIUS_WU or 112) + SM) ^ 2
    end
  end
  cx.world, cx.info, cx.N = world, info, N
  cx.KILL2, cx.TANK_HIT2 = KILL * KILL, (C.TANK_HIT_RADIUS_WU or 112) ^ 2
  cx.man_at, cx.nw, cx.dwell, cx.home_x, cx.home_y = bo_man_at, 0, 0, info.man_x, info.man_y
  cx.ew, cx.trk_n, cx.nt, cx.trk = nil, trk_n, nt, trk
  cx.rewind_max = math.max(1, math.floor(C.BUILDER_CERTAIN_DEATH_REWIND_MAX or 1))
  cx.dest_mx, cx.dest_my, cx.lag, cx.quiet, cx.miss = BO.dmx, BO.dmy, 0, true, nil
  for _, ob in ipairs(objs) do
    if ob.type == OBJECT_SHOT then
      local h = fly_shell(cx, ob, 0, nil)
      if h then
        h.model = model
        return h
      end
    end
  end
  return nil
end

-- The lock that keeps the old path: the send-steer lock's shape
-- (steering.lua follows ss.path) until the next run.
local function bo_lock(state, info, now, path, every)
  local n = #path
  local mx, my = path[n - 1], path[n]
  return { mx = mx, my = my, until_t = now + every, nav = true, veto = true,
           path = path, t0 = now, lag = 0,
           goal = { kind = "goto_tile", mx = mx, my = my,
                    wx = U.m2w(mx), wy = U.m2w(my), target_id = -1,
                    _send_steer = true } }
end

local function bo_log(now, why, h, goal)
  print2(string.format(
    "BUILDER_MOVE_VETO t=%d why=%s goal=%s#%s shell=%s end=+%dt how=%s at (%.0f,%.0f) builder=(%.0f,%.0f) model=%s",
    now or 0, tostring(why), tostring(goal and goal.kind), tostring(goal and goal.target_id),
    tostring(h.src), h.t or -1, tostring(h.how), h.sx or 0, h.sy or 0,
    h.lx or 0, h.ly or 0, tostring(h.model)))
end

-- The goal's key: a new key is a goal change.
local function bo_key(goal)
  return string.format("%s|%s", tostring(goal and goal.kind),
                       tostring(goal and goal.target_id))
end

-- The track's squares from now (the plan steering follows), or nil.
local function bo_plan_path(world, info)
  local n, trk = M.our_track_long(world, info,
                                  math.floor(C.BUILDER_OUT_RESIM_HORIZON or 250))
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)
  -- No track: the tank stands on its square.
  if n < 1 then return { tmx, tmy, tmx, tmy } end
  local path = trk_squares(trk, n)
  if #path < 4 then
    if #path < 2 then path = { tmx, tmy } end
    path[#path + 1], path[#path + 2] = path[#path - 1], path[#path]
  end
  return path
end

-- steering.lua, each tick before it drives (C.BUILDER_SIM_TANK_MOVE).
-- While our builder is out the sim runs every bo_resim_iv ticks (the
-- capacity tier row, else C.BUILDER_OUT_RESIM_EVERY), and once when the goal steering drives changes (an event, not
-- each tick). When it kills him, the tank keeps the old (shield) path: the
-- send-steer lock is kept, or a lock on the old plan's path is made, until
-- the next run. ss_why: the send-steer lock's end this tick
-- (M.send_steer_end), or nil (no lock, or it holds). Returns true when a
-- lock that was ending is kept.
local function bo_run(state, world, info, goal, now, why)
  local cus = rawget(_G, "clock_us")
  local t0 = cus and cus() or nil
  local h = M.builder_out_plan_hit(state, world, info, now)
  local us = t0 and (cus() - t0) or -1
  print2(string.format("BUILDER_RESIM t=%d why=%s goal=%s#%s us=%.0f %s",
         now or 0, why, tostring(goal and goal.kind), tostring(goal and goal.target_id),
         us, h and ("hit how=" .. tostring(h.how) .. " end=+" .. tostring(h.t)) or "safe"))
  return h
end

-- -------------------------------------------------------------------------
-- C.BUILDER_OUT_DODGE (Andrew 2026-12-11): while our builder is out, the
-- re-sim tests the tank's plan, and when it kills him, 4 held inputs from
-- the tank's heading now (BOD_CANDS). The whole test is one C call
-- (wsim_dodge, brain_worldsim.c brainWorldSimDodgePick): each candidate
-- runs once, tick by tick in the engine's order (our tank, our builder,
-- the pills, the shells), with every number from info.rules, and stops on
-- the first blast that kills him. C picks the input. Lua sends what our
-- player sees and prints the line.
-- -------------------------------------------------------------------------
local BOD_PLAN = { name = "plan", plan = true }
local BOD_CANDS = {
  { name = "straight", turn = 0,  accel = 1 },
  { name = "left",     turn = -1, accel = 1 },
  { name = "right",    turn = 1,  accel = 1 },
  { name = "brake",    turn = 0,  accel = -1 },
}
-- wsim_dodge's candidates: { plan, turn, accel } each, the plan first.
local BOD_CAND_KEYS = { 1, 0, 0,  0, 0, 1,  0, -1, 1,  0, 1, 1,  0, 0, -1 }
local BOD_HOW = { "pill", "tank", "tank_p", "base", "wall", "expiry" }
local BOD_SRC = { [0] = "air", "pill", "ghost" }
local BOD_ST = { path = {}, go = {}, shells = {}, pills = {}, bases = {},
                 tanks = {}, cands = BOD_CAND_KEYS, out = {} }
local BOD_PILL_IDS, BOD_PILL_IX = {}, {}
local BOD_OB = {}

-- The nav chain our_track_long drives (its stale-chain guard), or nil.
local function bod_plan_path(world, info)
  local st = track_state
  local chain = st and st.pf and st.pf.path_chain
  if not (chain and math.floor(#chain / 2) >= 1) then return nil end
  if C.BUILDER_SEND_NAV_LOCK_GUARD and st.pf.chain_goal_kind then
    local sg = st.goal
    if not sg or sg.kind ~= st.pf.chain_goal_kind or sg.target_id ~= st.pf.chain_goal_tid then
      return nil
    end
  end
  return track_path(world, info, chain, 256)
end

local function bod_clear(t)
  for i = #t, 1, -1 do t[i] = nil end
  return t
end

function bod_pill_live(p)
  return (p.health or 0) > 0 and not p.in_tank and not p.carrier and p.mx ~= nil
end

-- Fills BOD_ST with what our player sees. False when it cannot run.
local function bod_fill(state, world, info, now, last)
  local st = BOD_ST
  local rules = info.rules or {}
  local fb = state and state._fire_block
  local own = fb and fb.own
  local disp = state and state._lgm_dispatch
  st.player = info.player_number or 0
  st.tank_x, st.tank_y = info.tankx, info.tanky
  st.tank_dir, st.tank_speed = info.direction or 0, info.speed or 0
  st.tank_armour = info.armour or 0
  st.tank_onboat = info.inboat and 1 or 0
  st.horizon = last
  -- steering.lua's turn speed cap (as cworldsim.set_real_turn sends it).
  st.cap_base = U.nav_turn_cap(C.NAV_CRUISE_SPEED, C.NAV_TURN_CRUISE_SPEED) / 4
  st.cap_start, st.cap_floor = U.TURN_CAP_START, U.TURN_CAP_FLOOR / 4
  local path = bod_plan_path(world, info)
  local sp = bod_clear(st.path)
  if path then for i = 1, #path do sp[i] = path[i] end end

  -- Our builder: his errand phase from the dispatch we sent.
  st.man_x, st.man_y = info.man_x, info.man_y
  local dwell_full = rules.lgm_build_ticks or 0
  local go = bod_clear(st.go)
  st.dest_mx, st.dest_my = disp and disp.x or 0, disp and disp.y or 0
  st.bless_x, st.bless_y = 0, 0
  local model
  if own and own.hist_tick and now - own.hist_tick <= 1 and disp
     and not own.back and own.key == disp.tick then
    st.bless_x, st.bless_y = disp.x, disp.y
    if own.arrive then
      model, st.phase = "dwell", 1
      st.dwell_left = math.max(0, dwell_full - (now - own.arrive))
      -- C.BUILDER_OUT_DODGE_DWELL_DONE: his stand is over, he walks now.
      if C.BUILDER_OUT_DODGE_DWELL_DONE and st.dwell_left <= 0 then st.phase = 2 end
    else
      model, st.phase, st.dwell_left = "go", 0, dwell_full
      local n = 0
      if type(cpf_lgm_walk_path_wu) == "function" then
        n = cpf_lgm_walk_path_wu(math.floor(info.man_x), math.floor(info.man_y),
                                 disp.x, disp.y, disp.x, disp.y, math.min(last, 128),
                                 C.BUILDER_POOL_LGM_STUCK_TICKS or 150, WB) or 0
      end
      for i = 1, 2 * n do go[i] = WB[i] end
      local ex, ey = info.man_x, info.man_y
      if n > 0 then ex, ey = WB[2 * n - 1], WB[2 * n] end
      if not fb_in_box(ex, ey, disp.x * 256 + 128, disp.y * 256 + 128) then
        -- Stuck, or the window ends first: he stays where the walk ends.
        st.dwell_left = last + 1
      end
    end
  else
    model, st.phase, st.dwell_left = "back", 2, 0
    if disp and bit.rshift(info.man_x, 8) == disp.x and bit.rshift(info.man_y, 8) == disp.y then
      st.bless_x, st.bless_y = disp.x, disp.y
    end
  end
  -- C.BUILDER_SIM_STUCK_BLESS: the C walk home blesses his own square when
  -- no square is blessed and his square has man speed 0.
  st.stuck_bless = C.BUILDER_SIM_STUCK_BLESS and 1 or 0
  st.plan_fallback = C.BUILDER_OUT_DODGE_PLAN_FALLBACK and 1 or 0
  st.margin_wu = C.BUILDER_OUT_DODGE_MARGIN and math.floor(M.steer_margin(info, now)) or 0
  local ping = tonumber(info.ping_ms) or 0
  if ping < 0 then ping = 0 end
  st.jitter_down = math.floor(math.floor((ping + 10) / 20) / 2)
  st.rewind_max = math.max(1, math.floor(C.BUILDER_CERTAIN_DEATH_REWIND_MAX or 1))

  -- The pills, in pill order.
  local ids = bod_clear(BOD_PILL_IDS)
  for id in pairs(world.pills or {}) do ids[#ids + 1] = id end
  table.sort(ids, function(a, b)
    if type(a) == "number" and type(b) == "number" then return a < b end
    return tostring(a) < tostring(b)
  end)
  local x = require("live_physics").context(info, M._LPX) or {}
  M._LPX = x
  local pl = bod_clear(st.pills)
  local ix = BOD_PILL_IX
  for k in pairs(ix) do ix[k] = nil end
  for i, id in ipairs(ids) do
    local p = world.pills[id]
    local live = bod_pill_live(p)
    local fires = live and p.owner ~= "friendly" and p.owner ~= "allied"
    local R, wait = 1, 1
    if fires then
      local nxt
      R, nxt = pill_reload_seen(p, info, now, x)
      wait = math.max(1, nxt - now)
    end
    local b = #pl
    pl[b + 1], pl[b + 2] = p.mx or 0, p.my or 0
    pl[b + 3], pl[b + 4] = live and 1 or 0, fires and 1 or 0
    pl[b + 5], pl[b + 6], pl[b + 7] = R, wait, type(id) == "number" and id or i
    if p.mx then ix[p.my * 256 + p.mx] = i - 1 end
  end

  -- The bases: which shells each stops, and whether our tank and builder
  -- may go on it (a hostile base with armour is a wall to both).
  local bs = bod_clear(st.bases)
  local ob = BOD_OB
  for _, b in pairs(world.bases or {}) do
    if b.mx then
      local n = #bs
      local ok = not (b.owner == "hostile" and (b.health or 1) > 0)
      bs[n + 1], bs[n + 2] = b.mx, b.my
      ob.owner, ob.info = 255, 0
      bs[n + 3] = base_stops_for_sure(world, info, ob, b.mx, b.my) and 1 or 0
      ob.owner, ob.info = st.player, 0
      bs[n + 4] = base_stops_for_sure(world, info, ob, b.mx, b.my) and 1 or 0
      ob.owner, ob.info = -1, OBJECT_HOSTILE
      bs[n + 5] = base_stops_for_sure(world, info, ob, b.mx, b.my) and 1 or 0
      ob.owner, ob.info = -1, 0
      bs[n + 6] = base_stops_for_sure(world, info, ob, b.mx, b.my) and 1 or 0
      bs[n + 7], bs[n + 8] = ok and 1 or 0, ok and 1 or 0
    end
  end

  -- The shells in the air and the other tanks.
  local sh = bod_clear(st.shells)
  local tk = bod_clear(st.tanks)
  local our_boat = U.tank_shell_on_boat(world) and 1 or 0
  for _, o in ipairs(info.objects or {}) do
    if o.type == OBJECT_SHOT and o.x and o.y then
      local owner = o.owner or 255
      local cls = 3
      if owner == 255 then cls = 0
      elseif owner == st.player then cls = 1
      elseif bit.band(o.info or 0, OBJECT_HOSTILE) ~= 0 then cls = 2 end
      -- A pill's shell still on a live pill's square came from that pill.
      local pi = 255
      if owner == 255 then
        local k = ix[bit.rshift(o.y, 8) * 256 + bit.rshift(o.x, 8)]
        if k then pi = k end
      end
      local life = (type(o.life) == "number" and o.life >= 0) and o.life or -1
      local n = #sh
      sh[n + 1], sh[n + 2], sh[n + 3], sh[n + 4] = o.x, o.y, o.angle or 0, life
      sh[n + 5], sh[n + 6], sh[n + 7] = owner, pi, cls == 1 and our_boat or 0
      sh[n + 8], sh[n + 9] = cls, o.idnum or 0
    elseif o.type == OBJECT_TANK and o.x and o.y then
      local n = #tk
      tk[n + 1], tk[n + 2], tk[n + 3] = o.x, o.y, o.idnum or 255
    end
  end
  return model
end

M._bod_fill, M._BOD_ST = bod_fill, BOD_ST   -- tests (test_bod_lag_fix.lua)

-- Tests: where shell ob blows up on our tank's track (trk_n, trk; 0 = it
-- stands at info.tankx, tanky), with no builder out: x, y, errand tick.
function M._bod_blast(world, info, ob, trk_n, trk)
  local cx = {}
  cx.world, cx.info, cx.N = world, info, C.LGM_SHELL_PREDICT_TICKS or 63
  cx.KILL2, cx.TANK_HIT2 = 0, (C.TANK_HIT_RADIUS_WU or 112) ^ 2
  cx.man_at = function() return nil end
  cx.nw, cx.dwell, cx.home_x, cx.home_y = 0, 0, info.tankx, info.tanky
  cx.trk_n, cx.trk, cx.nt, cx.lag, cx.quiet, cx.rewind_max = trk_n or 0, trk, 1, 0, true, 1
  cx.dest_mx, cx.dest_my = -1, -1
  TANKS[1], TANKS[2], TANKS[3] = info.tankx, info.tanky, info.player_number
  fly_shell(cx, ob, 0, nil)
  return cx.end_x, cx.end_y, cx.end_t
end

-- The pick from the candidates' results (res[i] = { name, hit, dmg }, the
-- plan first), for the stubbed runs of the tests (M._bod_eval_hook); the
-- C run picks with the same rule (brainWorldSimDodgePick). The plan clean:
-- nil (normal driving). Else the clean input with the least tank damage
-- (the first on a tie), rule "clean"; none clean: the input whose kill is
-- latest (the first on a tie), rule "latest". With
-- C.BUILDER_OUT_DODGE_PLAN_FALLBACK the plan's kill is the mark to beat:
-- only an input whose kill is strictly later than the plan's is picked,
-- else nil, rule "keep" (the plan). Returns the index into res and the rule.
function M._bod_pick(res)
  if not res[1].hit then return nil, "plan" end
  local fallback = C.BUILDER_OUT_DODGE_PLAN_FALLBACK
  local pick, late = nil, nil
  for i = 2, #res do
    local r = res[i]
    if not r.hit then
      if not pick or r.dmg < res[pick].dmg then pick = i end
    elseif fallback then
      if r.hit.t > (late and res[late].hit.t or res[1].hit.t) then late = i end
    elseif not late or r.hit.t > res[late].hit.t then
      late = i
    end
  end
  if pick then return pick, "clean" end
  if fallback and not late then return nil, "keep" end
  return late, "latest"
end
-- Tests: stub the candidate runs (fn(cand) -> hit, dmg).
M._bod_eval_hook = nil

local BOD_RULE = { [0] = "plan", "clean", "latest", "keep" }

-- M.builder_out_dodge(state, world, info, now) -> cand or nil, plan hit:
-- one re-sim. nil = the plan is clean (or no sim): normal driving.
local BOD_RES = {}
function M.builder_out_dodge(state, world, info, now)
  if info.man_status ~= C.LGM_MOVING or not info.man_x or not info.man_y then return nil end
  local hook = M._bod_eval_hook
  local run = rawget(_G, "wsim_dodge")
  if not hook and (type(run) ~= "function" or type(info.rules) ~= "table") then
    return nil
  end
  local cus = rawget(_G, "clock_us")
  local t0 = cus and cus() or nil
  local res = BOD_RES
  for i = #res, 1, -1 do res[i] = nil end
  local pi, rule
  local kept, dropped = 0, 0
  if hook then
    local h, dmg = hook(BOD_PLAN)
    res[1] = { name = "plan", hit = h, dmg = dmg or 0 }
    if h then
      for i, c in ipairs(BOD_CANDS) do
        local hc, dc = hook(c)
        res[i + 1] = { name = c.name, hit = hc, dmg = dc or 0, cand = c }
      end
    end
    pi, rule = M._bod_pick(res)
  else
    local N = C.LGM_SHELL_PREDICT_TICKS or 63
    local last = math.max(N + 1, math.floor(C.BUILDER_OUT_RESIM_HORIZON or 250))
    local model = bod_fill(state, world, info, now, last)
    local st = BOD_ST
    local ok, p, r, nr, k, d = pcall(run, info.rules, info.mods or {}, st)
    if not ok then
      print2("BUILDER_OUT_DODGE_ERR t=" .. tostring(now) .. " " .. tostring(p))
      return nil
    end
    kept, dropped = k or 0, d or 0
    for i = 1, nr or 0 do
      local o = st.out[i]
      local hit = nil
      if o.dead then
        hit = { t = o.tick, how = BOD_HOW[o.how] or tostring(o.how),
                src = BOD_SRC[o.src], shell_id = o.src_id, f = o.fire_tick,
                rewind = o.rewind, sx = o.blast_x, sy = o.blast_y,
                lx = o.man_x, ly = o.man_y, model = model }
        if o.src ~= 0 then hit.pill = o.src_id end
      end
      local c = (i == 1) and BOD_PLAN or BOD_CANDS[i - 1]
      res[i] = { name = c.name, hit = hit, dmg = o.damage or 0,
                 cand = (i > 1) and c or nil }
    end
    if not res[1] then return nil end
    pi, rule = p, BOD_RULE[r] or tostring(r)
  end
  local us = t0 and (cus() - t0) or -1
  local parts = {}
  for i, r in ipairs(res) do
    parts[i] = r.name .. ":" .. (r.hit and ("hit@+" .. tostring(r.hit.t)) or "ok")
  end
  print2(string.format("BUILDER_OUT_DODGE t=%d cands=%s pick=%s rule=%s kept=%d dropped=%d us=%.0f",
         now or 0, table.concat(parts, ","), pi and res[pi].name or "plan", rule,
         kept, dropped, us))
  M._bod_last_us = us
  return pi and res[pi].cand or nil, res[1].hit
end

-- C.BUILDER_OUT_DODGE: one re-sim (M.builder_out_dodge). The picked input
-- is held until the next run (state._bo_keys, steering.lua M.bo_dodge_keys).
local function bo_dodge_run(state, world, info, goal, now, why, every)
  local cand, h = M.builder_out_dodge(state, world, info, now)
  print2(string.format("BUILDER_RESIM t=%d why=%s goal=%s#%s us=%.0f %s",
         now or 0, why, tostring(goal and goal.kind), tostring(goal and goal.target_id),
         M._bod_last_us or -1,
         h and ("hit how=" .. tostring(h.how) .. " end=+" .. tostring(h.t)) or "safe"))
  if cand then
    state._bo_keys = { name = cand.name, turn = cand.turn, accel = cand.accel,
                       until_t = now + every }
  else
    state._bo_keys = nil
  end
end

-- steering.lua, after it drives: while a held input (C.BUILDER_OUT_DODGE)
-- runs, its keys replace the turn and speed keys.
function M.bo_dodge_keys(state, info, keys, taps, now)
  local bk = state._bo_keys
  if not bk then return keys, taps end
  if info.man_status ~= C.LGM_MOVING or now > bk.until_t then
    state._bo_keys = nil
    return keys, taps
  end
  local drive = bit.bor(KEY_TURNLEFT, KEY_TURNRIGHT, KEY_FASTER, KEY_SLOWER)
  keys = bit.band(keys or 0, bit.bnot(drive))
  taps = bit.band(taps or 0, bit.bnot(drive))
  if bk.turn < 0 then keys = bit.bor(keys, KEY_TURNLEFT)
  elseif bk.turn > 0 then keys = bit.bor(keys, KEY_TURNRIGHT) end
  if bk.accel > 0 then keys = bit.bor(keys, KEY_FASTER)
  elseif bk.accel < 0 then keys = bit.bor(keys, KEY_SLOWER) end
  return keys, taps
end

-- C.BUILDER_OUT_DODGE_SHIELD_HOLD: is the tank parked on its base shield
-- park point? The close plan's park point is live for this goal
-- (goal._bsc_park, builder.lua base_shield_any_goal, set each tick), the
-- tank has arrived there (goal._bsc_arrived, steering.lua bsc_park_target)
-- and it is on that base.
function M.on_shield_park(info, goal)
  local P = goal and goal._bsc_park
  if not (P and goal._bsc_arrived and P.bmx and info.tankx and info.tanky) then
    return false
  end
  return bit.rshift(info.tankx, 8) == P.bmx and bit.rshift(info.tanky, 8) == P.bmy
end

function M.builder_move_veto(state, world, info, goal, now, ss_why)
  if info.man_status ~= C.LGM_MOVING then
    state._bo_plan = nil
    state._bo_keys = nil
    return false
  end
  local cap = state._capacity
  local dodge = C.BUILDER_OUT_DODGE
  local every
  if dodge then
    every = math.max(1, math.floor(cap and cap.bo_resim_iv
                                   or C.BUILDER_OUT_RESIM_EVERY or 50))
  else
    every = math.max(1, math.floor(C.BUILDER_OUT_RESIM_EVERY or 50))
  end
  local key = bo_key(goal)
  local bp = state._bo_plan
  local disp = state._lgm_dispatch
  local errand = disp and disp.tick or -1
  if not bp or bp.errand ~= errand then
    -- His errand's first tick out: the plan the send check cleared.
    bp = { errand = errand, key = key, next_t = now + every,
           path = bo_plan_path(world, info) }
    state._bo_plan = bp
    return false
  end
  local changed = bp.key ~= key
  local due = now >= bp.next_t
  local ss = state._send_steer
  if dodge and C.BUILDER_OUT_DODGE_SHIELD_HOLD and M.on_shield_park(info, goal) then
    -- The tank holds its base shield park point: no dodge, no held keys.
    if changed or due then
      bp.key, bp.next_t = key, now + every
      print2(string.format("BUILDER_RESIM t=%d why=%s goal=%s#%s shield_hold",
             now or 0, changed and "goal" or "every", tostring(goal and goal.kind),
             tostring(goal and goal.target_id)))
    end
    state._bo_keys = nil
    return false
  end
  if dodge then
    -- Each run tests the plan steering drives now (the send-steer lock's
    -- path too); no lock is made or kept.
    if not (changed or due) then return false end
    bp.key, bp.next_t = key, now + every
    bo_dodge_run(state, world, info, goal, now, changed and "goal" or "every", every)
    return false
  end
  if ss and not ss_why then
    -- The lock holds: the tank already drives the cleared path.
    if due then bp.next_t = now + every end
    return false
  end
  if ss and (ss_why == "home" or ss_why == "none" or ss_why == "swerve") then return false end
  if not (changed or due) then return false end
  bp.key, bp.next_t = key, now + every
  local h = bo_run(state, world, info, goal, now, changed and "goal" or "every")
  if h then
    if ss then
      ss.until_t = now + every
      bo_log(now, "lock_" .. tostring(ss_why), h, goal)
      return true
    end
    if bp.path then
      state._send_steer = bo_lock(state, info, now, bp.path, every)
      bo_log(now, "plan", h, goal)
    end
    return false
  end
  if not ss then bp.path = bo_plan_path(world, info) or bp.path end
  return false
end

local metrics_mod = nil

-- init.lua: may the dispatch record (state._lgm_dispatch) go? Called while
-- the builder reads as in the tank. Old rule: 1 + D thinks after the order
-- (D = quick_repair.lag_d, the key delay). C.LGM_DISPATCH_KEEP_SEEN: once
-- fire_block has seen him out on this errand (own.seen_out) he is back now;
-- an order not seen acted on waits the view's age as well (info.ping_ms as
-- the engine splits it, the pill shot prediction's `down`).
function M.dispatch_done(state, info, now)
  local disp = state._lgm_dispatch
  if not disp then return true end
  local age = now - (disp.tick or 0)
  local bound = 1 + require("quick_repair").lag_d(state)
  if not C.LGM_DISPATCH_KEEP_SEEN then return age > bound end
  local fb = state._fire_block
  if fb and fb.own and fb.own.seen_out == disp.tick then return true end
  local ping = tonumber(info and info.ping_ms) or 0
  if ping < 0 then ping = 0 end
  return age > bound + math.floor(math.floor((ping + 10) / 20) / 2)
end

function M.fire_block(state, world, info, keys, taps, now)
  if not C.FIRE_BLOCK_FRIENDLY_BUILDER then return keys, taps end
  local fb = state._fire_block
  if not fb then
    fb = { own = {}, ally = {} }
    state._fire_block = fb
  end
  local rules = info.rules or {}
  local dwell_full = rules.lgm_build_ticks or C.LGM_BUILD_TIME or 20
  local own_status = info.man_status
  local disp = state._lgm_dispatch

  -- Track our builder every tick.
  local own = fb.own
  own.hist = own.hist or {}
  if own_status == C.LGM_MOVING and info.man_x and info.man_y then
    fb_hist_push(own, info.man_x, info.man_y, now)
    if disp then
      fb_track(own, disp.tick, info.man_x, info.man_y,
               disp.x * 256 + 128, disp.y * 256 + 128, now, 0)
      own.seen_out = disp.tick
    else
      fb_track(own, -1, info.man_x, info.man_y, nil, nil, now, 0)
    end
  else
    -- In the tank: the engine finds no builder to test on these ticks.
    for i = #own.hist, 1, -1 do own.hist[i] = nil end
    own.hist_tick = nil
  end

  -- Track the ally builders we can see every tick.
  local seen = fb.seen or {}
  fb.seen = seen
  for k in pairs(seen) do seen[k] = nil end
  for _, ob in ipairs(info.objects or {}) do
    if ob.type == OBJECT_BUILDMAN and ob.idnum ~= info.player_number
       and bit.band(ob.info or 0, OBJECT_HOSTILE) == 0 then
      local pn = ob.idnum
      local tr = fb.ally[pn]
      if not tr then tr = { hist = {} }; fb.ally[pn] = tr end
      seen[pn] = ob
      fb_hist_push(tr, ob.x, ob.y, now)
      local slot = ally_state.get and ally_state.get(pn)
      local ld = slot and slot.info and slot.info.lgmd
      local dmx, dmy
      if ld and ld ~= "-" and #ld >= 8 then
        dmx = tonumber(string.sub(ld, 1, 2), 16)
        dmy = tonumber(string.sub(ld, 3, 4), 16)
      end
      tr.dmx, tr.dmy = dmx, dmy
      if dmx then
        -- 16 WU slack: the snapshot gives his place to 16 WU.
        fb_track(tr, dmy * 256 + dmx, ob.x, ob.y, dmx * 256 + 128, dmy * 256 + 128, now, 16)
      else
        fb_track(tr, -1, ob.x, ob.y, nil, nil, now, 0)
      end
    end
  end

  if bit.band(keys or 0, KEY_SHOOT) == 0 and bit.band(taps or 0, KEY_SHOOT) == 0 then
    return keys, taps
  end

  -- PT2_START_BUILDER_SAFE: the take's fire hold, here at the one check
  -- every fire press goes through, so no way into the take's fire (finetune,
  -- fast setup, shoot_pill, charge, engage, kill_hardline, finish) can miss
  -- it. While our builder is out on a take wall and a pill shell would kill
  -- him on the rest of his trip with the tank firing at the target pill
  -- (pt2_attack.builder_fire_hold), the fire bit comes off.
  if C.PT2_START_BUILDER_SAFE and own_status == C.LGM_MOVING then
    local g = state.goal
    if g and g.kind == "attack_pill"
       and require("pt2_attack").builder_fire_hold(state, g, world, info, now) then
      if not metrics_mod then metrics_mod = require("metrics") end
      metrics_mod.inc("fire_block_pt2_builder")
      return bit.band(keys or 0, bit.bnot(KEY_SHOOT)), bit.band(taps or 0, bit.bnot(KEY_SHOOT))
    end
  end

  -- Is any builder of ours or an ally's out?
  local own_new = own_status == C.LGM_INTANK and disp
                  and (now - (disp.tick or now)) <= 2 and own.seen_out ~= disp.tick
  local own_out = (own_status == C.LGM_MOVING and info.man_x) or own_new
  if not own_out and next(seen) == nil then return keys, taps end

  local T, ex, ey, pill_hit, how = fb_shell(world, info)
  if not T then return keys, taps end
  local win = math.floor((C.FIRE_BLOCK_WINDOW_SECONDS or 2.0) * 50 + 0.5)
  if T > win then return keys, taps end
  local S = math.max(0, math.floor(C.FIRE_BLOCK_TIMING_SLACK_TICKS or 1))
  local last = math.max(0, math.min(win, T - 1 + S))
  local kill = C.LGM_SHELL_KILL_RADIUS_WU or 128
  local kill2 = kill * kill
  local tmx, tmy = bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8)

  local who, model, bt, bx, by = nil, nil, nil, nil, nil
  -- LGM_WALLED_KILL: our own builder stands on a wall square or on a live
  -- pill square (goals.lgm_walled_kind "on_wall" / "on_pill", set only
  -- while he is out walking). He can never move again, the only shot that
  -- frees him is a shot on his own square, and that shot kills him (lgm.c
  -- lgmBlastCatches). A dead builder parachutes back, so that shot is not
  -- held, also when the pill is our own or a neutral one. A builder in a
  -- ring of walls ("prison") keeps the normal check: a shot on a ring wall
  -- does not kill a builder beside it, he walks out through the hole. This
  -- is for OUR builder only; an ally's builder is still checked below.
  -- LGM_SEA_KILL: a builder on deep sea ("on_sea") is the same case: he
  -- never moves again, and the shot that kills him sends him home.
  local own_walled = (C.LGM_WALLED_KILL
                      and (state.lgm_walled == "on_wall"
                           or state.lgm_walled == "on_pill"
                           or (C.LGM_SEA_KILL and state.lgm_walled == "on_sea"))
                      and own_status == C.LGM_MOVING) and true or false
  if own_out and not own_walled then
    if own_new then
      local sx, sy = M.lgm_start_pos(info, disp.x, disp.y)
      model = fb_timeline(last, sx, sy, "go", disp.x, disp.y, dwell_full, tmx, tmy)
    elseif disp and not own.back and own.key == disp.tick then
      if own.arrive then
        model = fb_timeline(last, info.man_x, info.man_y, "dwell", disp.x, disp.y,
                            dwell_full - (now - own.arrive), tmx, tmy)
      else
        model = fb_timeline(last, info.man_x, info.man_y, "go", disp.x, disp.y,
                            dwell_full, tmx, tmy)
      end
    else
      model = fb_timeline(last, info.man_x, info.man_y, "back", nil, nil, 0, tmx, tmy)
    end
    bt, bx, by = fb_catches(world, T, last, ex, ey, kill2, pill_hit,
                            not own_new and own.hist or nil, now)
    if bt then who = "ours" end
  end
  if not who then
    for pn, ob in pairs(seen) do
      local tr = fb.ally[pn]
      local hmx, hmy = nil, nil
      for _, o2 in ipairs(info.objects or {}) do
        if o2.type == OBJECT_TANK and o2.idnum == pn and o2.x then
          hmx, hmy = bit.rshift(o2.x, 8), bit.rshift(o2.y, 8)
          break
        end
      end
      if tr.dmx and not tr.back then
        if tr.arrive then
          model = fb_timeline(last, ob.x, ob.y, "dwell", tr.dmx, tr.dmy,
                              dwell_full - (now - tr.arrive), hmx, hmy)
        else
          model = fb_timeline(last, ob.x, ob.y, "go", tr.dmx, tr.dmy,
                              dwell_full, hmx, hmy)
        end
        model = "lgmd_" .. model
      elseif tr.dmx and tr.back and hmx then
        model = "lgmd_" .. fb_timeline(last, ob.x, ob.y, "back", nil, nil, 0, hmx, hmy)
      else
        local h = tr.hist
        local o = h[#h]
        local vx, vy = 0, 0
        if o and h[1] and h[1].t > o.t then
          vx = (h[1].x - o.x) / (h[1].t - o.t)
          vy = (h[1].y - o.y) / (h[1].t - o.t)
        end
        fb_timeline_motion(last, ob.x, ob.y, vx, vy)
        model = (vx ~= 0 or vy ~= 0) and "motion" or "still"
      end
      bt, bx, by = fb_catches(world, T, last, ex, ey, kill2, pill_hit, tr.hist, now)
      if bt then who = "ally player " .. tostring(pn); break end
    end
  end
  if not who then return keys, taps end

  keys = bit.band(keys or 0, bit.bnot(KEY_SHOOT))
  taps = bit.band(taps or 0, bit.bnot(KEY_SHOOT))
  if not metrics_mod then metrics_mod = require("metrics") end
  metrics_mod.inc("fire_block_friendly_builder")
  fb.blocks = (fb.blocks or 0) + 1
  fb.last_block = now
  if BRAIN_DEBUG_MODE then
    local g = state.goal
    local dx, dy = bx - ex, by - ey
    print2(string.format(
      "FIRE_BLOCK t=%d goal=%s target=%s blast=(%.0f,%.0f) sq=(%d,%d) at +%dt how=%s builder=%s model=%s at %+dt pos=(%.0f,%.0f) dist=%.0f reach=%s blocks=%d",
      now, tostring(g and g.kind), tostring(g and (g._heat_pid or g.target_id or g.pill_id or g.mx)),
      ex, ey, bit.rshift(math.floor(ex), 8), bit.rshift(math.floor(ey), 8), T, tostring(how),
      who, tostring(model), bt, bx, by, math.sqrt(dx * dx + dy * dy),
      pill_hit and "same_square" or tostring(kill), fb.blocks))
  end
  return keys, taps
end

-- The engine rules the models above read as module values: the builder's
-- return box, the knockback step and decay, and the pill aim passes. Once a
-- think (perception), from info.rules; a missing rule keeps the classic
-- value (tank.h, lgm.h, pillbox.h). The slide step and the decay shift take
-- 0 as a value.
function M.set_rules(rules)
  local function num(k, dflt, lo)
    local v = rules and rules[k]
    if type(v) == "number" and v >= lo then return v end
    return dflt
  end
  LGM_RETURN_MAX_GOAL = num("lgm_return_tolerance", 128, 1)
  TANK_SLIDE_STEP = num("tank_slide_step", 32, 0)
  TANK_BUMP_DECAY_SHIFT = num("tank_bump_decay_shift", 2, 0)
  PILL_AIM_ITERATE = num("pill_aim_iterations", 200, 1)
end

return M
