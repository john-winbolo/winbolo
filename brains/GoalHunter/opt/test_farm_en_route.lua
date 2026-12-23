-- =========================================================================
-- test_farm_en_route.lua -- standalone unit tests (Andrew, 2026-12-17) for
-- C.FARM_EN_ROUTE_ONLY (farm_en_route.lua, builder.set_mode / decide).
--   0. knobs: on by default, off in KEEL and MAST.
--   1. a tree ahead of the tank, by the path: farm it (ok).
--   2. a tree behind the tank, by the path: refused (behind).
--   3. a tree ahead whose walk back meets the tank only after it reaches
--      the path's end: refused (strand).
--   4. a tree by the tank that the path does not pass: refused (off_path).
--   5. a tree ahead on an unsafe walk: refused (danger).
--   6. no tree: no farm, and set_mode never puts the builder in "gather"
--      (the tank does not wait for wood).
--   7. no nav path: no farm.
--   8. the builder pool's farm rows before the standoff: the same rule.
--
-- The C bindings are stubbed in Lua: get_terrain (a grid). No enemy is
-- seen, so the trip race (builder_keepout.trip) has nothing to race.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_farm_en_route.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path
-- print2 is stripped in the opt/ copy (no strip.sh beside it), so the
-- checks that read its lines run only in the source copy
local HAS_PRINT2 = io.open("strip.sh", "r") ~= nil
if not HAS_PRINT2 then print("(opt/ copy: print2 line checks skipped)") end

local LOG = {}
local function cap(...)
  local t = {}
  for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end
  LOG[#LOG + 1] = table.concat(t, "")
end
package.loaded["print2"] = cap
_G.print2 = cap
_G.gh_threat = _G.gh_threat or setmetatable({}, { __index = function()
  return function() return 0 end
end })
_G.clock_us = _G.clock_us or function() return os.clock() * 1e6 end
_G.cpf_dijkstra_lookup_by_kind = function() return 10 end
_G.cpf_dijkstra_trace_path_by_kind = function() return nil end
_G.cpf_estimate_tank_travel_ticks = function() return 50 end
_G.cpf_lgm_travel_ticks_map = function() return 10 end
_G.KIND_NORMAL = 0
_G.TERRAIN_MASK = _G.TERRAIN_MASK or 0x0F
_G.OBJECT_TANK, _G.OBJECT_SHOT = _G.OBJECT_TANK or 0, _G.OBJECT_SHOT or 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1
_G.BUILDMODE_FARM = _G.BUILDMODE_FARM or 1

local GRID = {}
local GRID_DEFAULT = 7                       -- grass
_G.get_terrain = function(mx, my)
  return GRID[my * 256 + mx] or GRID_DEFAULT
end
local function clear_map() GRID = {}; GRID_DEFAULT = 7 end

local C       = require("constants")
local builder = require("builder")
local FER     = require("farm_en_route")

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
local function logged(pat)
  for _, s in ipairs(LOG) do if s:find(pat) then return s end end
  return nil
end

-- ── fixtures ─────────────────────────────────────────────────────────────
-- We are p0, tank centre (100.5, 128.5), in the tank, 0 trees.
local NOW = 5000
local TMX, TMY = 100, 128
local function tinfo()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           carried_pills = 0, man_status = C.LGM_INTANK, inboat = false,
           armour = 40, shells = 40, trees = 0, mines = 0, player_number = 0,
           allies = 0x1, player_bots = 0x1, objects = {}, speed = 0,
           rules = { lgm_build_ticks = 20 } }
end
-- A nav chain (squares) on the straight line (x0, y0) -> (x1, y1).
local function line(x0, y0, x1, y1)
  local c = {}
  local n = math.max(math.abs(x1 - x0), math.abs(y1 - y0))
  for i = 0, n do
    c[#c + 1] = x0 + math.floor((x1 - x0) * i / n + 0.5)
    c[#c + 1] = y0 + math.floor((y1 - y0) * i / n + 0.5)
  end
  return c
end
local function tstate(chain)
  local n = chain and #chain or 0
  return { tick = NOW, perc = { enemy_tanks = {} }, builder = {},
           world = { pills = {} },
           pf = { path_chain = chain, status = "done",
                  dest_mx = n >= 2 and chain[n - 1] or -1, dest_my = n >= 2 and chain[n] or -1 } }
end
local function forest(x, y) GRID[y * 256 + x] = C.T_FOREST end
local OPEN = {
  can_reach = function() return true end,
  safe = function() return true end,
  refuse = function() return false end,
}
local function pick(st, o)
  LOG = {}
  return FER.pick(st, st.world, tinfo(), NOW, st.builder, o or OPEN)
end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("FARM_EN_ROUTE_ONLY default true", C.FARM_EN_ROUTE_ONLY == true)
check("PRESETS.keel off", C.PRESETS.keel.FARM_EN_ROUTE_ONLY == false)
check("PRESETS.mast off", C.PRESETS.mast.FARM_EN_ROUTE_ONLY == false)
check("uses LGM_DEPLOY_DIST_REFUEL 5 and LGM_GATHER_RETRIES 5 (no new numbers)",
      C.LGM_DEPLOY_DIST_REFUEL == 5 and C.LGM_GATHER_RETRIES == 5)

-- ── 1. tree ahead ────────────────────────────────────────────────────────
print("1. a tree ahead by the path: farm it")
do
  clear_map(); forest(90, 130)
  local st = tstate(line(100, 128, 80, 128))
  local cmd = pick(st)
  check("farm (90,130)", cmd and cmd.x == 90 and cmd.y == 130 and cmd.action == BUILDMODE_FARM
        and cmd.site == "farm_en_route", cmd and (cmd.x .. "," .. cmd.y))
  local l = logged("^FARM_EN_ROUTE ")
  if HAS_PRINT2 then
    check("log: tree=(90,130) ahead=10 meet=th/t_end -> ok",
          l and l:find("tree=%(90,130%) ahead=10 meet=%d+/%d+ %-> ok"), l)
  end
  local th, te
  if l then th, te = l:match("meet=(%d+)/(%d+)") end
  if HAS_PRINT2 then
    check("he is home before the tank reaches the end", th and tonumber(th) <= tonumber(te), l)
  end
end

-- ── 2. tree behind ───────────────────────────────────────────────────────
print("2. a tree behind the tank: refused")
do
  clear_map(); forest(104, 129)
  local st = tstate(line(104, 128, 80, 128))
  -- the tank stands at (100,128), four squares along the chain
  local cmd = pick(st)
  check("no farm", cmd == nil)
  if HAS_PRINT2 then
    check("log: tree=(104,129) skip why=behind", logged("tree=%(104,129%) ahead=%-?%d+ meet=%- %-> skip why=behind"),
          table.concat(LOG, " | "))
    check("log: why=none (no tree ahead)", logged("tree=%- .*skip why=none"))
  end
end

-- ── 3. walk back strands ─────────────────────────────────────────────────
print("3. a tree ahead whose walk back strands him: refused")
do
  clear_map(); forest(90, 133)
  -- a short drive (10 squares, ~213 ticks): out ~11 squares + 20 ticks
  -- farm, then back: he is not home before the tank stops at (90,128).
  local st = tstate(line(100, 128, 90, 128))
  local cmd = pick(st)
  check("no farm", cmd == nil)
  if HAS_PRINT2 then
    check("log: tree=(90,133) skip why=strand", logged("tree=%(90,133%) ahead=%d+ meet=%S+ %-> skip why=strand"),
          table.concat(LOG, " | "))
  end
  -- the same tree on a longer drive: he catches the tank on the way.
  local st2 = tstate(line(100, 128, 70, 128))
  local cmd2 = pick(st2)
  check("longer drive: farm (90,133)", cmd2 and cmd2.x == 90 and cmd2.y == 133)
end

-- ── 4. off the path ──────────────────────────────────────────────────────
print("4. a tree by the tank but not by the path: refused")
do
  clear_map(); forest(100, 133)
  local st = tstate(line(100, 128, 100, 110))   -- north, away from it
  local cmd = pick(st)
  check("no farm", cmd == nil)
  -- (100,133) is within 5 of the chain's first square, the tank's: behind
  if HAS_PRINT2 then
    check("logged behind or off_path", logged("tree=%(100,133%).*skip why=behind")
          or logged("tree=%(100,133%).*skip why=off_path"), table.concat(LOG, " | "))
  end
  -- the chain starts two squares north of the tank (proj.chain's snap):
  -- (100,133) is 5 from the tank, 7 from the path.
  clear_map(); forest(100, 133)
  local st2 = tstate(line(100, 126, 100, 110))
  check("no farm", pick(st2) == nil)
  if HAS_PRINT2 then
    check("(100,133): off_path (7 from the path)", logged("tree=%(100,133%).*skip why=off_path"),
          table.concat(LOG, " | "))
  end
end

-- ── 5. danger ────────────────────────────────────────────────────────────
print("5. an unsafe walk: refused")
do
  clear_map(); forest(90, 130)
  local st = tstate(line(100, 128, 80, 128))
  local cmd = pick(st, { can_reach = OPEN.can_reach, refuse = OPEN.refuse,
                         safe = function() return false end })
  check("no farm", cmd == nil)
  if HAS_PRINT2 then
    check("log: skip why=danger", logged("tree=%(90,130%).*skip why=danger"), table.concat(LOG, " | "))
  end
  local cmd2 = pick(tstate(line(100, 128, 80, 128)), { can_reach = OPEN.can_reach,
                         safe = OPEN.safe, refuse = function() return true end })
  check("send check refuses: no farm", cmd2 == nil)
end

-- ── 6. no tree: no wait ──────────────────────────────────────────────────
print("6. no tree: no farm, no gather wait")
do
  clear_map()
  local st = tstate(line(100, 128, 80, 128))
  check("no farm", pick(st) == nil)
  if HAS_PRINT2 then
    check("log: why=none", logged("tree=%- .*skip why=none"))
  end
  -- set_mode on the drive: farm_en_route on, mode not "gather"
  local goal = { kind = "attack_pill", substate = "approach", _fer_need = 6, _is_ppt = true,
                 target_id = 1, mx = 80, my = 128 }
  local s2 = tstate(line(100, 128, 80, 128))
  s2.goal = goal
  builder.set_mode(s2, s2.world, tinfo(), goal)
  check("set_mode: farm_en_route need 6", s2.builder.farm_en_route and s2.builder.farm_en_route.need == 6)
  check("set_mode: mode is not gather (no wait)", s2.builder.mode ~= "gather", s2.builder.mode)
  local i2 = tinfo(); i2.trees = 6
  builder.set_mode(s2, s2.world, i2, goal)
  check("trees on hand: no farm_en_route", s2.builder.farm_en_route == nil)
  C.FARM_EN_ROUTE_ONLY = false
  builder.set_mode(s2, s2.world, tinfo(), goal)
  check("knob off: no farm_en_route", s2.builder.farm_en_route == nil)
  C.FARM_EN_ROUTE_ONLY = true
end

-- ── 7. no nav path ───────────────────────────────────────────────────────
print("7. no nav path: no farm")
do
  clear_map(); forest(101, 129)
  local st = tstate(nil)
  check("no farm", pick(st) == nil)
  if HAS_PRINT2 then
    check("log: why=none (no nav path)", logged("skip why=none %(no nav path%)"))
  end
end

-- ── 8. the builder pool's farm rows ──────────────────────────────────────
-- ── 7b. a stale steering chain: the Dijkstra trace to pf.dest ───────────
print("7b. stale 2-square chain: the trace to pf.dest is the path")
do
  clear_map()
  forest(90, 130)
  local st = tstate({ 100, 128, 99, 128 })     -- old A* trace, not to dest
  st.pf.dest_mx, st.pf.dest_my = 80, 128
  st.pf.next_mx, st.pf.next_my = 99, 128
  local full = line(100, 128, 80, 128)
  cpf_dijkstra_trace_path = function(kind, dx, dy)
    if dx == 80 and dy == 128 then return full end
    return nil
  end
  check("farm (90,130) on the traced path", pick(st) ~= nil)
  cpf_dijkstra_trace_path = function() return nil end
  local st2 = tstate({ 100, 128, 99, 128 })
  st2.pf.dest_mx, st2.pf.dest_my = 80, 128
  st2.pf.next_mx, st2.pf.next_my = 99, 128
  st2._fer_trace = st._fer_trace
  check("rebuild tick: the last trace to the same dest serves", pick(st2) ~= nil)
  local st3 = tstate({ 100, 128, 99, 128 })
  st3.pf.dest_mx, st3.pf.dest_my = 80, 128
  check("no trace: no path, no farm", pick(st3) == nil)
  cpf_dijkstra_trace_path = nil
end

print("8. pool farm rows: the same rule before the standoff")
do
  clear_map()
  local st = tstate(line(100, 128, 80, 128))
  st.goal = { kind = "attack_pill", substate = "plan_position" }
  check("ahead (90,130): go", FER.pool_reject(st, tinfo(), 90, 130) == nil)
  check("behind (104,129): farm_en_route(behind)",
        FER.pool_reject(st, tinfo(), 104, 129) == "farm_en_route(behind)")
  check("off path (90,136): farm_en_route(off_path)",
        FER.pool_reject(st, tinfo(), 90, 136) == "farm_en_route(off_path)")
  local s2 = tstate(line(100, 128, 90, 128)); s2.goal = st.goal
  check("strands (90,133): farm_en_route(strand)",
        FER.pool_reject(s2, tinfo(), 90, 133) == "farm_en_route(strand)")
  local s3 = tstate(nil); s3.goal = st.goal
  check("no nav path: refused", FER.pool_reject(s3, tinfo(), 101, 129) == "farm_en_route(none (no nav path))")
  st.goal = { kind = "attack_pill", substate = "aim" }
  check("at the standoff (aim): not this rule", FER.pool_reject(st, tinfo(), 104, 129) == nil)
  st.goal = { kind = "explore" }
  check("another goal: not this rule", FER.pool_reject(st, tinfo(), 104, 129) == nil)
end

print(string.format("%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
