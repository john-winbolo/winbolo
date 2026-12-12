-- =========================================================================
-- test_builder_send_job.lua -- standalone unit tests (2026-12-10) for the
-- job kind that builder.lua's send_refused passes to danger.lgm_certain_death
-- (C.BUILDER_CERTAIN_DEATH_ENGINE_WALK reads it; PR #664 review round 6,
-- finding 1).
--   1. every send site in builder.lua maps to a danger.JOB_KIND key, or
--      passes its own job.
--   2. send_refused passes the site's job; an explicit job wins; a site not
--      in the table passes nil (the legacy walk).
--   3. every builder pool row type maps to a JOB_KIND key.
-- No engine: lgm_certain_death is a stub that records its job argument.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_builder_send_job.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local function cap() end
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
_G.OBJECT_TANK, _G.OBJECT_SHOT = _G.OBJECT_TANK or 0, _G.OBJECT_SHOT or 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1

local C       = require("constants")
local danger  = require("danger")
local builder = require("builder")
local pool    = require("builder_pool")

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

local JK = danger.JOB_KIND
local SJ = builder._SEND_SITE_JOB

-- ── 1. every send site maps ──────────────────────────────────────────────
print("1. send sites in builder.lua")
do
  local f = assert(io.open("builder.lua", "rb"))
  local src = f:read("*a")
  f:close()
  local n = 0
  for site, rest in src:gmatch('refuse%("([%w_]+)",([^\n]*)') do
    n = n + 1
    check("site " .. site .. " -> " .. tostring(SJ[site]),
          (SJ[site] and JK[SJ[site]]) or site == "base_shield_sustain", SJ[site])
  end
  for site in src:gmatch('send_refused%(state, world, info, now, "([%w_]+)"') do
    n = n + 1
    check("site " .. site .. " -> " .. tostring(SJ[site]), SJ[site] and JK[SJ[site]], SJ[site])
  end
  check("found the send sites", n >= 11, n)
  for site, job in pairs(SJ) do
    check("table " .. site .. " is a JOB_KIND key", JK[job] ~= nil, job)
  end
  -- The two sites that pass their own job.
  check("base_shield_sustain passes its job",
        src:find('refuse%("base_shield_sustain", w%.mx, w%.my,%s*\n%s*s%.kind == "clear" and "farm" or %(s%.kind == "road" and "road" or "wall"%)%)') ~= nil)
  check("wall-shield slot passes its job",
        src:find('refuse%(b%.mode, wx, wy, can_pbox and "pill" or "wall"%)') ~= nil)
end

-- ── 2. send_refused passes the job ───────────────────────────────────────
print("2. send_refused passes the job")
do
  local saved_cd, saved_ko = C.BUILDER_SEND_CERTAIN_DEATH_ONLY, C.BUILDER_ENEMY_TANK_KEEPOUT
  C.BUILDER_SEND_CERTAIN_DEATH_ONLY = true
  C.BUILDER_ENEMY_TANK_KEEPOUT = false
  local real = danger.lgm_certain_death
  local got, calls = "unset", 0
  danger.lgm_certain_death = function(w, i, x, y, job) calls = calls + 1; got = job; return nil end
  local st = { tick = 100, builder = { mode = "x" } }
  local function job_of(site, job)
    got = "unset"
    builder._send_refused(st, {}, {}, 100, site, 10, 10, job)
    return got
  end
  check("road_ahead -> road", job_of("road_ahead") == "road", got)
  check("gather -> farm", job_of("gather") == "farm", got)
  check("place_pill -> pill", job_of("place_pill") == "pill", got)
  check("sea_mine -> mine", job_of("sea_mine") == "mine", got)
  check("sea_boat -> wall (a boat on a river)", job_of("sea_boat") == "wall", got)
  check("trepair -> road", job_of("trepair") == "road", got)
  check("explicit job wins", job_of("gather", "wall") == "wall", got)
  check("wall-shield mode site with job pill", job_of("attack_wall", "pill") == "pill", got)
  check("unknown site -> nil (legacy)", job_of("no_such_site") == nil, got)
  -- Knob off: no call at all (the old fire checks run instead).
  C.BUILDER_SEND_CERTAIN_DEATH_ONLY = false
  local c0 = calls
  builder._send_refused(st, {}, {}, 100, "gather", 10, 10)
  check("knob off: no certain-death call", calls == c0, calls - c0)
  danger.lgm_certain_death = real
  C.BUILDER_SEND_CERTAIN_DEATH_ONLY, C.BUILDER_ENEMY_TANK_KEEPOUT = saved_cd, saved_ko
end

-- ── 3. pool row types ────────────────────────────────────────────────────
print("3. builder pool row types")
do
  local n = 0
  for t in pairs(pool.TYPE_RANK) do
    n = n + 1
    check("pool row " .. t .. " is a JOB_KIND key", JK[t] ~= nil, JK[t])
  end
  check("pool has 3 row types", n == 3, n)
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
