-- C.INF_BASES_MAX_LIVE_PILLS: bases stamp influence only while the live
-- friendly + hostile pills (not carried) number this many or fewer.
-- Run: luajit test_inf_bases_max_live_pills.lua
package.path = "./?.lua;" .. package.path
local C   = require("constants")
local cpf = require("cpathfinder")

local pass, fail = 0, 0
local function check(name, ok)
  if ok then pass = pass + 1; print("  ok   " .. name)
  else fail = fail + 1; print("  FAIL " .. name) end
end

local function world_with(pills)
  local w = { pills = {}, bases = { [1] = { owner = "hostile", mx = 50, my = 50 } } }
  for i, p in ipairs(pills) do w.pills[i] = p end
  return w
end
local function P(owner, hp, in_tank) return { owner = owner, health = hp or 15, in_tank = in_tank, mx = 10, my = 10 } end

local old = C.INF_BASES_MAX_LIVE_PILLS
C.INF_BASES_MAX_LIVE_PILLS = 4

local ub, live = cpf.inf_use_bases(world_with({}))
check("no pills -> bases on, live 0", ub == true and live == 0)
ub, live = cpf.inf_use_bases(world_with({ P("friendly"), P("hostile"), P("friendly"), P("hostile") }))
check("4 live -> bases on (<= N)", ub == true and live == 4)
ub, live = cpf.inf_use_bases(world_with({ P("friendly"), P("hostile"), P("friendly"), P("hostile"), P("hostile") }))
check("5 live -> bases off", ub == false and live == 5)
ub, live = cpf.inf_use_bases(world_with({ P("friendly"), P("hostile"), P("friendly"), P("hostile"),
  P("neutral"), P("hostile", 0), P("friendly", 15, true) }))
check("neutral, dead and carried pills do not count", ub == true and live == 4)

C.INF_BASES_MAX_LIVE_PILLS = 999
local many = {}
for i = 1, 16 do many[i] = P(i % 2 == 0 and "friendly" or "hostile") end
check("999 -> bases on with 16 live (old rule)", (cpf.inf_use_bases(world_with(many))))
C.INF_BASES_MAX_LIVE_PILLS = 16
check("16 -> bases on with 16 live", (cpf.inf_use_bases(world_with(many))))
C.INF_BASES_MAX_LIVE_PILLS = nil
check("nil -> bases on", (cpf.inf_use_bases(world_with(many))))

-- The knob is in the skip key list: a change forces a rebuild.
C.INF_BASES_MAX_LIVE_PILLS = 4
local st, w = {}, world_with({ P("friendly") })
cpf.inf_stamps_same(st, w)
check("same keys -> same", cpf.inf_stamps_same(st, w) == true)
C.INF_BASES_MAX_LIVE_PILLS = 8
check("knob change -> not same", cpf.inf_stamps_same(st, w) == false)

C.INF_BASES_MAX_LIVE_PILLS = old
check("PRESETS keel/mast keep bases (999)",
  C.PRESETS and C.PRESETS.mast and C.PRESETS.mast.INF_BASES_MAX_LIVE_PILLS == 999
  and C.PRESETS.keel and C.PRESETS.keel.INF_BASES_MAX_LIVE_PILLS == 999)

print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
