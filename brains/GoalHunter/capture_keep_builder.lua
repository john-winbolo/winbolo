-- capture_keep_builder.lua -- C.CAPTURE_KEEP_BUILDER (2026-12-13, Andrew).
--
-- Andrew: "when on capture_pill and within 2.5 euclidean tiles of the dead
-- pill, reject all tree harvests and reject all road builds that are just
-- 'cleanups' unless that the current tile or the nav's next tile is (as
-- those would help in speedy capture_pill) -- but otherwise, we want to keep
-- the builder in tank so that in case a panic build becomes necessary, the
-- builder is there. Oh, harvests are allowed if there's not enough trees to
-- build at least one pillbox."
--
-- Active: goal kind capture_pill, and the tank (world / 256, tile units)
-- within C.CAPTURE_KEEP_BUILDER_R Euclidean tiles of the pill square's
-- CENTRE (goal.mx + 0.5, goal.my + 0.5).
-- While active:
--   * a harvest (BUILDMODE_FARM) is refused unless trees < one new pill
--     (PILL_PLACE_TREE_COST = LGM_COST_PILLNEW = 4);
--   * a road (BUILDMODE_ROAD) is refused unless its square is the tank's
--     square or the nav's next square (state.pf.next_mx / next_my). A river
--     road that is step 1 of a wall (cmd.wall_step) is a wall build: kept.
--   * everything else (walls, pills, mines, panic builds) goes as before.
-- Gate points: builder.decide (every send of the builder ends there) and
-- builder_pool's row check (a farm row is rejected there, so the pool picks
-- another job instead of a farm that decide would throw away).
local C      = require("constants")
local bit    = require("bit")
local print2 = require("print2")

local M = {}

-- The pill-count floor: below it a harvest still goes.
local function tree_floor()
  return C.PILL_PLACE_TREE_COST or 4
end
M.tree_floor = tree_floor

-- on, dist: is the rule live this tick, and the tank's Euclidean distance
-- (tiles) to the pill square's centre (nil when the goal is not capture_pill).
function M.eval(state, info)
  if not C.CAPTURE_KEEP_BUILDER then return false, nil end
  local g = state and state.goal
  if not (g and g.kind == "capture_pill" and g.mx and g.my) then return false, nil end
  if not (info and info.tankx and info.tanky) then return false, nil end
  local dx = info.tankx / 256.0 - (g.mx + 0.5)
  local dy = info.tanky / 256.0 - (g.my + 0.5)
  local d = math.sqrt(dx * dx + dy * dy)
  return d <= (C.CAPTURE_KEEP_BUILDER_R or 2.5), d
end

-- update: M.eval once a tick (cached on state._ckb), with one on / off log
-- line per change. Returns on.
function M.update(state, info, now)
  local s = state._ckb
  if not s then s = { on = false }; state._ckb = s end
  if s.tick == now and s.tick ~= nil then return s.on end
  local on, d = M.eval(state, info)
  s.tick, s.dist = now, d
  if on ~= s.on then
    local g = state.goal
    print2(string.format("CAPTURE_KEEP_BUILDER %s t=%d pill=(%s,%s) dist=%s r=%.2f trees=%d",
      on and "on" or "off", now or 0,
      tostring(g and g.mx), tostring(g and g.my),
      d and string.format("%.2f", d) or "-", C.CAPTURE_KEEP_BUILDER_R or 2.5,
      (info and info.trees) or 0))
    s.on = on
    s.logged = nil
  end
  return on
end

-- One reject line per job kind per active spell.
local function note(state, now, kind, detail)
  local s = state._ckb
  if not s then return end
  s.logged = s.logged or {}
  if s.logged[kind] then return end
  s.logged[kind] = true
  print2(string.format("CAPTURE_KEEP_BUILDER reject t=%d kind=%s dist=%s %s",
    now or 0, kind, s.dist and string.format("%.2f", s.dist) or "-", detail or ""))
end
M._note = note

-- harvest_ok: may a harvest go now (the trees floor)?
local function harvest_ok(info)
  return (info.trees or 0) < tree_floor()
end

-- road_ok: is the road square the tank's square or the nav's next square?
local function road_ok(state, info, x, y)
  if x == bit.rshift(info.tankx, 8) and y == bit.rshift(info.tanky, 8) then return true end
  local pf = state.pf
  if pf and pf.next_mx and pf.next_mx >= 0 and x == pf.next_mx and y == pf.next_my then
    return true
  end
  return false
end

-- reject: the reason ("harvest" / "road_cleanup") builder.decide refuses
-- cmd for, or nil. Calls M.update itself.
function M.reject(state, info, now, cmd)
  if not M.update(state, info, now) then return nil end
  if not (cmd and cmd.action and cmd.x and cmd.y) then return nil end
  if cmd.action == BUILDMODE_FARM then
    if harvest_ok(info) then return nil end
    note(state, now, "harvest", string.format("target=(%d,%d) trees=%d >= %d",
      cmd.x, cmd.y, info.trees or 0, tree_floor()))
    return "harvest"
  end
  if cmd.action == BUILDMODE_ROAD then
    if cmd.wall_step then return nil end
    if road_ok(state, info, cmd.x, cmd.y) then return nil end
    local pf = state.pf
    note(state, now, "road_cleanup", string.format(
      "target=(%d,%d) site=%s tank=(%d,%d) next=(%s,%s) trees=%d",
      cmd.x, cmd.y, tostring(cmd.site or "-"),
      bit.rshift(info.tankx, 8), bit.rshift(info.tanky, 8),
      tostring(pf and pf.next_mx), tostring(pf and pf.next_my), info.trees or 0))
    return "road_cleanup"
  end
  return nil
end

-- pool_reject: the reject string for a builder_pool farm row, or nil.
function M.pool_reject(state, info, now, row)
  if not (row and row.type == "farm") then return nil end
  if not M.update(state, info, now) then return nil end
  if harvest_ok(info) then return nil end
  note(state, now, "harvest", string.format("site=pool_farm target=(%d,%d) trees=%d >= %d",
    row.mx or -1, row.my or -1, info.trees or 0, tree_floor()))
  return string.format("capture_keep_builder(harvest, trees %d >= %d)",
    info.trees or 0, tree_floor())
end

return M
