-- TEST STAGING REQUESTS (test only, 2026-12-19): one-shot state requests a
-- scenario hands a bot through game.bot_init({ cfg = "..." }), so an arena
-- can put the brain into a state a real game reached by a path the arena
-- cannot replay. Each request is a string knob; the brain acts once each time
-- the string changes to a new non-empty value (the value doubles as a request
-- id, so the same request can be sent again with a new id).
--
--   TEST_CLEAR_PATH = "<id>"
--     Clear the tank's route memory: state.pf (status, next step, path
--     chain, A* cache keys). A teleported tank otherwise keeps the route of
--     the square it was moved from, and the "running" fallback walks that old
--     chain (steering.cpf_path_to). In a real game the chain is the one the
--     tank drove. General: any arena that moves a tank by script can use it.
--
--   TEST_TRIP_MEET = "<mx>:<my>:<reason>[:<id>]"
--     Put a builder trip record (state._trip_out, builder_keepout) in place
--     for a send to square (mx,my), already on the meet plan with that
--     reason, as builder_keepout.trip_update leaves it when it marks the
--     meet ("stuck", "no_progress", "unsafe"). Only while the builder is out
--     (LGM_MOVING); the record then lives and ends by the normal rules
--     (trip_update: he is home or dead). A scenario's builder_order is not a
--     brain send, so it makes no trip record; this stands in for one.
--
-- Both are inert while the knob is "" (the default, in every preset).
-- No C mirror: route memory and the trip record are Lua state only.
local C = require("constants")
local print2 = require("print2")

local M = {}

local function clear_path(state, now)
  local pf = state.pf
  if not pf then return end
  pf.status = "idle"
  pf.next_mx, pf.next_my = -1, -1
  pf.src_mx, pf.src_my = -1, -1
  pf.dest_mx, pf.dest_my = -1, -1
  pf.age = 0
  pf.path_chain = nil
  pf.chain_goal_kind, pf.chain_goal_tid = nil, nil
  pf._on_path_cache, pf._on_path_chain = nil, nil
  print2(string.format("TEST_CLEAR_PATH t=%d id=%s -- route memory cleared", now, tostring(C.TEST_CLEAR_PATH)))
end

local function trip_meet(state, info, now)
  local spec = C.TEST_TRIP_MEET
  local mx, my, why = spec:match("^(%d+):(%d+):(%a[%w_]*)")
  if not mx then
    print2(string.format("TEST_TRIP_MEET bad spec '%s' -- want <mx>:<my>:<reason>[:<id>]; IGNORED", spec))
    return true
  end
  if info.man_status ~= C.LGM_MOVING then return false end   -- wait until he is out
  local ld = state._lgm_dispatch
  state._trip_out = { tick = (ld and ld.tick) or now, mx = tonumber(mx), my = tonumber(my), np = 0,
                      out_seen = true, meet = why, test = true }
  print2(string.format("TEST_TRIP_MEET t=%d dest=(%s,%s) meet=%s -- trip record on the meet plan", now, mx, my, why))
  return true
end

-- init.lua, every think, before builder_keepout.trip_update and the goal pick.
function M.update(state, info, now)
  local s = state._test_staging
  if not s then s = {}; state._test_staging = s end
  local cp = C.TEST_CLEAR_PATH
  if cp ~= "" and cp ~= s.clear_path then
    s.clear_path = cp
    clear_path(state, now)
  end
  local tm = C.TEST_TRIP_MEET
  if tm ~= "" and tm ~= s.trip_meet then
    if trip_meet(state, info, now) then s.trip_meet = tm end
  end
end

return M
