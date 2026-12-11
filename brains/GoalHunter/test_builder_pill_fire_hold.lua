-- =========================================================================
-- test_builder_pill_fire_hold.lua -- standalone unit tests (2026-12-10) for
-- C.BUILDER_HOLD_UNDER_PILL_FIRE (proposal P1: keep the builder in the tank
-- while a hostile pill fires at the tank). danger.pill_fire_hold,
-- builder.lua send_refused, builder_pool.pill_fire_reject.
-- Arena p1_builder_out_under_pill_fire (849dfc487): with only the certain-
-- death check, the bot sent its builder to a tree (game 1218) and a road
-- repair (game 5228) while pill #1 shot the tank; both builders died.
--   0. knobs: on by default, off in KEEL and MAST.
--   1. a hostile pill in range, threat above the limit: every errand site
--      is refused, bail "pill_fire", one log line per hold.
--   2. per-site limits: gather LGM_GATHER_MAX_DANGER, slow_build
--      LGM_DANGER_MED, water_build LGM_DANGER_HIGH.
--   3. no hold: our own pill in range, the hostile pill out of range, or
--      no threat at the tank.
--   4. exempt sends: goal pill_place, the forced place, sea_mine /
--      sea_boat, base shield sustain, the forced wall-shield slot.
--   5. builder pool: a row is rejected with reason pill_fire(...); a quick
--      repair row is not.
--   6. knob off: no hold, no log (today's sends).
-- No engine: lgm_certain_death is a stub (no shell), keep-out off.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_builder_pill_fire_hold.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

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
_G.OBJECT_TANK, _G.OBJECT_SHOT = _G.OBJECT_TANK or 0, _G.OBJECT_SHOT or 1
_G.OBJECT_HOSTILE = _G.OBJECT_HOSTILE or 1

local C       = require("constants")
local danger  = require("danger")
local builder = require("builder")
local BP      = require("builder_pool")
C.BUILDER_ENEMY_TANK_KEEPOUT = false        -- the keep-out has its own test
danger.lgm_certain_death = function() return nil end   -- no shell in the air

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
local function count(pat)
  local n = 0
  for _, s in ipairs(LOG) do if s:find(pat) then n = n + 1 end end
  return n
end

-- ── Fixtures ─────────────────────────────────────────────────────────────
-- The arena layout: tank at (106,132), hostile pill #0 at (99,131) (7.1
-- squares: in range 8), our pill #1 at (104,133).
local NOW = 609
local TMX, TMY = 106, 132
local function tinfo()
  return { tankx = TMX * 256 + 128, tanky = TMY * 256 + 128,
           man_status = C.LGM_INTANK, inboat = false, trees = 10,
           player_number = 0, objects = {} }
end
local function tworld(hostile_at)
  local h = hostile_at or { 99, 131 }
  return { pills = {
    [0] = { owner = "neutral", health = 15, mx = h[1], my = h[2] },
    [1] = { owner = "friendly", health = 6, mx = 104, my = 133 },
  } }
end
local function tstate(threat, goal)
  return { tick = NOW, perc = { threat_at_tank = threat, enemy_tanks = {} },
           goal = goal, builder = { mode = "opportunistic" } }
end
local function refused(st, w, site, now, job)
  return builder._send_refused(st, w, tinfo(), now or NOW, site, 106, 129, job)
end

-- ── 0. knobs ─────────────────────────────────────────────────────────────
print("0. knobs")
check("BUILDER_HOLD_UNDER_PILL_FIRE default true", C.BUILDER_HOLD_UNDER_PILL_FIRE == true)
check("PRESETS.keel off", C.PRESETS.keel.BUILDER_HOLD_UNDER_PILL_FIRE == false)
check("PRESETS.mast off", C.PRESETS.mast.BUILDER_HOLD_UNDER_PILL_FIRE == false)

-- ── 1. hostile pill firing: errands held ─────────────────────────────────
print("1. hostile pill in range, threat above the limit")
do
  for _, site in ipairs({ "road_ahead", "trepair", "onpath_farm", "place_pill",
                          "trail_drop", "base_shield" }) do
    LOG = {}
    local st = tstate(site == "base_shield" and 90 or 5)
    check(site .. " held", refused(st, tworld(), site) == true)
    check(site .. " bail why=pill_fire",
          st._builder_no_dispatch and st._builder_no_dispatch.why == "pill_fire",
          st._builder_no_dispatch and st._builder_no_dispatch.why)
  end
  LOG = {}
  local st = tstate(5)
  refused(st, tworld(), "trepair")
  local s = logged("^BUILDER_HOLD_PILL_FIRE ")
  check("log line format",
        s == "BUILDER_HOLD_PILL_FIRE t=609 site=trepair job=road dest=(106,129) pill=#0(99,131) threat_at_tank=5.0 > 0",
        s)
  refused(st, tworld(), "trepair", NOW + 1)
  check("same hold next tick: one line", count("^BUILDER_HOLD_PILL_FIRE") == 1, count("^BUILDER_HOLD_PILL_FIRE"))
  refused(st, tworld(), "trepair", NOW + 20)
  check("logs again after a gap", count("^BUILDER_HOLD_PILL_FIRE") == 2, count("^BUILDER_HOLD_PILL_FIRE"))
end

-- ── 2. per-site limits ───────────────────────────────────────────────────
print("2. per-site limits")
do
  check("gather: threat 20 (= LGM_GATHER_MAX_DANGER) sends",
        refused(tstate(C.LGM_GATHER_MAX_DANGER), tworld(), "gather") == false)
  check("gather: threat 21 held", refused(tstate(C.LGM_GATHER_MAX_DANGER + 1), tworld(), "gather") == true)
  check("slow_build: threat LGM_DANGER_MED sends",
        refused(tstate(C.LGM_DANGER_MED), tworld(), "slow_build") == false)
  check("slow_build: above MED held", refused(tstate(C.LGM_DANGER_MED + 1), tworld(), "slow_build") == true)
  check("water_build: threat LGM_DANGER_HIGH sends",
        refused(tstate(C.LGM_DANGER_HIGH), tworld(), "water_build") == false)
  check("water_build: above HIGH held", refused(tstate(C.LGM_DANGER_HIGH + 1), tworld(), "water_build") == true)
  check("onpath_farm: threat 1 > LGM_DANGER_LOW held", refused(tstate(1), tworld(), "onpath_farm") == true)
end

-- ── 3. no hold ───────────────────────────────────────────────────────────
print("3. no hold")
do
  LOG = {}
  local w = tworld()
  w.pills[0] = nil                                    -- only our pill in range
  check("our pill only: sends", refused(tstate(30), w, "trepair") == false)
  check("hostile pill 9 squares away: sends", refused(tstate(30), tworld({ 97, 132 }), "trepair") == false)
  local wd = tworld()
  wd.pills[0].health = 0
  check("dead hostile pill: sends", refused(tstate(30), wd, "trepair") == false)
  check("threat 0: sends", refused(tstate(0), tworld(), "trepair") == false)
  check("no log", logged("BUILDER_HOLD_PILL_FIRE") == nil, LOG[1])
end

-- ── 4. exempt sends ──────────────────────────────────────────────────────
print("4. exempt sends")
do
  LOG = {}
  check("goal pill_place", refused(tstate(30, { kind = "pill_place" }), tworld(), "place_pill") == false)
  check("forced place beside the tank",
        refused(tstate(30, { kind = "attack_tank", _place_forced = true }), tworld(), "place_pill") == false)
  check("forced only exempts place_pill",
        refused(tstate(30, { kind = "attack_tank", _place_forced = true }), tworld(), "trepair") == true)
  LOG = {}
  for _, site in ipairs({ "sea_mine", "sea_boat", "base_shield_sustain", "base_shield_sustain_farm" }) do
    check(site .. " sends", refused(tstate(100), tworld(), site) == false)
  end
  local st = tstate(100)
  st.builder.mode = "wall_shield"
  check("forced wall_shield slot sends", refused(st, tworld(), "wall_shield", NOW, "wall") == false)
  check("no log for exempt sends", logged("BUILDER_HOLD_PILL_FIRE") == nil, LOG[1])
  st.builder.bg_wall = true
  check("background wall_shield wall above HIGH held", refused(st, tworld(), "wall_shield", NOW, "wall") == true)
  local st2 = tstate(C.LGM_DANGER_HIGH)
  st2.builder.mode, st2.builder.bg_wall = "wall_shield", true
  check("background wall_shield wall at HIGH sends", refused(st2, tworld(), "wall_shield", NOW, "wall") == false)
end

-- ── 5. builder pool ──────────────────────────────────────────────────────
print("5. builder pool")
do
  LOG = {}
  local st = tstate(5)
  local h = danger.pill_fire_hold(st, tworld(), tinfo(), C.LGM_DANGER_LOW)
  check("pill_fire_hold finds pill #0", h and h.id == 0 and h.mx == 99 and h.my == 131, h and h.id)
  local row = { type = "rebuild", mx = 104, my = 133 }
  check("row rejected", BP.pill_fire_reject(st, NOW, row, h) == true)
  check("reason pill_fire(...)", row.reject == "pill_fire(pill #0 at (99,131) threat_at_tank=5.0)", row.reject)
  check("reject_key", row.reject_key == "pill_fire:0", row.reject_key)
  check("pool log line", logged("^BUILDER_HOLD_PILL_FIRE t=609 site=pool:rebuild job=rebuild dest=%(104,133%) pill=#0") ~= nil,
        LOG[1])
  local q = { type = "rebuild", mx = 104, my = 133, quick = true }
  check("quick repair row not rejected", BP.pill_fire_reject(st, NOW, q, h) == false and q.reject == nil)
  check("no hold: row not rejected", BP.pill_fire_reject(st, NOW, { type = "farm", mx = 1, my = 1 }, nil) == false)
end

-- ── 6. knob off ──────────────────────────────────────────────────────────
print("6. knob off")
do
  C.BUILDER_HOLD_UNDER_PILL_FIRE = false
  LOG = {}
  check("pill_fire_hold nil", danger.pill_fire_hold(tstate(30), tworld(), tinfo(), 0) == nil)
  for _, site in ipairs({ "road_ahead", "trepair", "onpath_farm", "gather", "place_pill", "slow_build" }) do
    check(site .. " sends", refused(tstate(100), tworld(), site) == false)
  end
  check("no log", logged("BUILDER_HOLD_PILL_FIRE") == nil, LOG[1])
  C.BUILDER_HOLD_UNDER_PILL_FIRE = true
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
