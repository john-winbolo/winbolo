-- ml_goal_dummy_weights.lua -- print a weights file in the ml_weights.lua
-- format with made-up numbers, for testing the plumbing of the learned
-- goal-cost multiplier (C.ML_GOAL_MODE) before a trained file exists. The
-- output plays no better than noise: never ship it.
--
--   luajit tools/ml_goal_dummy_weights.lua [seed] [scale] > ml_weights.lua
--
-- The numbers come from a fixed integer generator, so the same seed gives
-- the same file under LuaJIT and Lua 5.4. `scale` (default 1) multiplies the
-- last layer; 0 gives a model whose every multiplier is 1.

local script_dir = (arg and arg[0] or ""):match("^(.*)[/\\][^/\\]*$") or "."
package.path = script_dir .. "/../brains/GoalHunter/?.lua;" .. package.path
local F = require("features")

local seed  = tonumber(arg and arg[1]) or 1
local scale = tonumber(arg and arg[2]) or 1
local SIZES = { F.N, 32, 16, 1 }

-- Park-Miller: every product stays under 2^53, so doubles carry it exactly.
local state = (seed % 2147483646) + 1
local function rnd()
  state = (state * 16807) % 2147483647
  return (state % 2001 - 1000) / 1000      -- -1..1 in steps of 0.001
end

local out = {}
local function put(s) out[#out + 1] = s end
put("-- Made-up weights from tools/ml_goal_dummy_weights.lua (seed " .. seed
    .. ", scale " .. scale .. "). For plumbing tests only.\n")
put("return {\n  version = 1,\n  feature_version = " .. F.VERSION
    .. ",\n  n_in = " .. F.N .. ",\n  layers = {\n")
for li = 1, #SIZES - 1 do
  local n_in, n_out = SIZES[li], SIZES[li + 1]
  local k = (li == #SIZES - 1) and scale or 1
  put("    { w = {\n")
  for _ = 1, n_out do
    local row = {}
    for c = 1, n_in do row[c] = string.format("%.17g", rnd() * k / 4) end
    put("        {" .. table.concat(row, ",") .. "},\n")
  end
  local b = {}
  for r = 1, n_out do b[r] = string.format("%.17g", rnd() * k / 4) end
  put("      },\n      b = {" .. table.concat(b, ",") .. "} },\n")
end
put("  },\n}\n")
io.write(table.concat(out))
