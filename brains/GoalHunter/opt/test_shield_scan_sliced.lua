-- =========================================================================
-- test_shield_scan_sliced.lua -- standalone unit tests (2026-11-30, v2
-- capacity step 5) for SHIELD_SCAN_SLICED: attack_shield.scan_slice runs
-- the Lua shield scan in slices.
--
--   * parity: on frozen inputs the sliced result is the one-call result,
--     field for field, with every stop point taken (one unit per slice);
--   * a budget kill inside a unit (score_candidate, a nudge ring square,
--     the neighbor bonus): the kill is raised, the unit runs again on the
--     next slice, and the result is still the one-call result;
--   * the slate calls (gh_shield stand-in) reach the C side in the same
--     order with the same arguments as in one call;
--   * with gh_shield nil (the Lua neighbor bonus) as well.
-- No engine: terrain is all road and the shell simulator is a stand-in
-- whose own shot misses the pill from some points (so the nudge rings run).
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_shield_scan_sliced.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end

local C   = require("constants")
local U   = require("util")
local cpf = require("cpathfinder")

_G.print2 = _G.print2 or function() end
U.ttype      = function() return 4 end       -- road everywhere
U.ttype_peek = function() return 4 end
U.base_tile_stops_tank_shell = function() return false end
cpf.SHOT_TANK = cpf.SHOT_TANK or 0
cpf.SHOT_PILL = cpf.SHOT_PILL or 1
cpf.lgm_travel_ticks_map = function() return 10 end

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

-- ── Shell stand-in ───────────────────────────────────────────────────────
local PMX, PMY = 100, 100
local function line(ox, oy, tx, ty, row_shift)
  local out, seen = {}, {}
  local ax, ay, bx, by = ox / 256, oy / 256, tx / 256, ty / 256
  for i = 0, 64 do
    local f = i / 64
    local mx = math.floor(ax + (bx - ax) * f)
    local my = math.floor(ay + (by - ay) * f) + row_shift
    local k = my * 256 + mx
    if not seen[k] then seen[k] = true; out[#out + 1] = { mx = mx, my = my } end
  end
  return out
end
-- kill_call: a budget kill on that simulate_shot call (once)
local shots, kill_call = 0, nil
cpf.simulate_shot = function(ox, oy, tx, ty, kind)
  shots = shots + 1
  if kill_call and shots == kill_call then
    kill_call = nil
    error("x.lua:1: tick_budget_exceeded (test)", 0)
  end
  if kind == cpf.SHOT_PILL then
    return line(ox, oy, tx, ty, 0)
  end
  local t = line(ox, oy, tx, ty, -1)
  for i = #t, 1, -1 do if t[i].mx == PMX then table.remove(t, i) end end
  -- our shot reaches the pill from about two points in three (the nudge
  -- pass moves the others forward until it does)
  if (math.floor(ox / 8) + math.floor(oy / 8)) % 3 ~= 0 then
    t[#t + 1] = { mx = PMX, my = PMY }
  end
  return t
end

local function make_world()
  local target = { id = 1, mx = PMX, my = PMY, owner = "hostile", health = 15 }
  local f1 = { id = 2, mx = 102, my = 100, owner = "friendly", health = 15 }
  local f2 = { id = 3, mx = 101, my = 103, owner = "friendly", health = 9 }
  return {
    pills   = { [1] = target, [2] = f1, [3] = f2 },
    pill_at = { [PMY * 256 + PMX] = { { id = 1, pill = target } },
                [100 * 256 + 102] = { { id = 2, pill = f1 } },
                [103 * 256 + 101] = { { id = 3, pill = f2 } } },
    bases = {},
  }, target
end

-- Deep equality; functions count as equal.
local function deep_eq(a, b, seen, path)
  path = path or "r"
  if type(a) ~= type(b) then return false, path end
  if type(a) == "function" then return true end
  if type(a) ~= "table" then
    if type(a) == "number" and a ~= a and b ~= b then return true end
    if a == b then return true end
    return false, path .. "=" .. tostring(a) .. "/" .. tostring(b)
  end
  if a == b then return true end
  seen = seen or {}
  if seen[a] == b then return true end
  seen[a] = b
  for k, v in pairs(a) do
    local ok, p = deep_eq(v, b[k], seen, path .. "." .. tostring(k))
    if not ok then return false, p end
  end
  for k in pairs(b) do if a[k] == nil then return false, path .. "." .. tostring(k) .. " missing" end end
  return true
end

-- gh_shield stand-in: records every slate call; the neighbor bonus gives
-- each candidate its best base aim (from the slate) so the result depends
-- on the slate's content. kill_nb: a budget kill in the next bonus call.
local slate_log, kill_nb = {}, false
local function make_gh()
  local slate = {}
  return {
    slate_clear = function(n)
      slate_log[#slate_log + 1] = "clear " .. n
      slate = { n = n }
    end,
    slate_set = function(...)
      local a = { ... }
      local parts = {}
      for i = 1, select("#", ...) do parts[i] = tostring(a[i]) end
      slate_log[#slate_log + 1] = "set " .. table.concat(parts, ",")
      slate[a[1] .. ":" .. a[2] .. ":" .. a[3]] = a
    end,
    slate_set_nudge_used = function(ci, ai0, ni)
      slate_log[#slate_log + 1] = string.format("nudge %d,%d,%d", ci, ai0, ni)
      slate["u" .. ci .. ":" .. ai0] = ni
    end,
    run_neighbor_bonus = function(n_cand, n_aims)
      if kill_nb then kill_nb = false; error("x.lua:1: tick_budget_exceeded (nb)", 0) end
      local out = {}
      for ci = 1, n_cand do
        local base = (ci - 1) * 29
        for k = 1, 29 do out[base + k] = 0 end
        local best, bai = -1, 0
        for ai0 = 0, n_aims - 1 do
          local ni = slate["u" .. ci .. ":" .. ai0] or 0
          local e = slate[ci .. ":" .. ni .. ":" .. ai0] or slate[ci .. ":0:" .. ai0]
          if e and not e[4] then
            local sc = e[5] * 3 + e[16]
            if sc > best then best, bai = sc, ai0 + 1 end
          end
        end
        if bai > 0 then
          out[base + 1], out[base + 2], out[base + 3] = bai, best, ci % 3
          out[base + 4], out[base + 5], out[base + 6], out[base + 7] = 1, best, 0, 0
        end
      end
      return out
    end,
  }
end

local function scan_args(world, target, deg)
  local R = 6
  local rad = math.rad(deg)
  local cx, cy = PMX + 0.5 + math.sin(rad) * R, PMY + 0.5 - math.cos(rad) * R
  return { n = 15, target, world, math.floor(cx), math.floor(cy), deg, cx, cy, R, false, 40, 9, 2.5, 1, nil, 0 }
end

-- The one-call reference: result, slate log, shot count.
local function one_call(S, deg)
  local world, target = make_world()
  local a = scan_args(world, target, deg)
  for k in pairs(slate_log) do slate_log[k] = nil end
  shots = 0
  local r = S.scan(unpack(a, 1, a.n))
  local log = {}
  for i, v in ipairs(slate_log) do log[i] = v end
  return r, log, shots
end

-- Sliced: stop time 0 (every stop point taken). kills: simulate_shot call
-- numbers for a kill (counted over the whole run), nb_kill: a kill in the
-- neighbor bonus. Returns result, slate log, slices, kills raised.
local function sliced(S, deg, kills, nb_kill)
  local world, target = make_world()
  local job = { args = scan_args(world, target, deg) }
  for k in pairs(slate_log) do slate_log[k] = nil end
  shots = 0
  local kq = {}
  for _, k in ipairs(kills or {}) do kq[#kq + 1] = k end
  kill_call = table.remove(kq, 1)
  kill_nb = nb_kill or false
  local r, n_slices, n_raised = nil, 0, 0
  for _ = 1, 100000 do
    n_slices = n_slices + 1
    -- the slate as another scan between two slices might leave it
    local mark = #slate_log
    local ok, res = pcall(S.scan_slice, job, 0)
    if not ok then
      check("only budget kills raised", tostring(res):find("tick_budget_exceeded", 1, true) ~= nil, res)
      n_raised = n_raised + 1
      -- the next kill; one at or before this shot is the retry's first
      -- shot (the same unit killed again)
      kill_call = kill_call or table.remove(kq, 1)
      if kill_call and kill_call <= shots then kill_call = shots + 1 end
    elseif res ~= S.SCAN_WAIT then
      r = res
      break
    end
    -- the slate calls only reach gh_shield in the slice with the bonus (a
    -- slice killed in the bonus sends them too)
    if ok and #slate_log ~= mark then
      local last = slate_log[#slate_log]
      check("slate calls only right before the bonus", false, last)
      break
    end
  end
  local log = {}
  for i, v in ipairs(slate_log) do log[i] = v end
  return r, log, n_slices, n_raised, job
end

for _, mode in ipairs({ "gh_shield stand-in", "no gh_shield (Lua bonus)" }) do
  print("== " .. mode)
  _G.gh_shield = (mode == "gh_shield stand-in") and make_gh() or nil
  package.loaded["attack_shield"] = nil
  local S = require("attack_shield")
  for _, deg in ipairs({ 90, 200 }) do
    local ref, rlog, rshots = one_call(S, deg)
    local nm = string.format("deg %d: ", deg)
    check(nm .. "reference has candidates", ref and ref.candidates and #ref.candidates > 1, ref and ref.candidates and #ref.candidates)
    local nudged = 0
    for _, c in ipairs(ref.candidates or {}) do
      for _, a in pairs(c.aims or {}) do if a.nudge_wu then nudged = nudged + 1 end end
    end
    check(nm .. "the nudge pass ran (some aims nudged)", nudged > 0, nudged)
    -- every stop point
    local r, log, n, nr = sliced(S, deg)
    local ok, p = deep_eq(r, ref)
    check(nm .. "sliced = one call, field for field", ok, p)
    check(nm .. "many slices", n > 10, n)
    check(nm .. "no kill raised", nr == 0, nr)
    if _G.gh_shield then
      local okl, pl = deep_eq(log, rlog)
      check(nm .. "same slate calls, same order", okl, pl)
    end
    -- kills inside units: early (a score_candidate), late (a nudge ring
    -- square), and two in a row on the same unit
    local cases = { { 3 }, { math.floor(rshots * 0.8) }, { 7, 7 }, { 2, 20, rshots - 2 } }
    for _, ks in ipairs(cases) do
      local r2, log2, _, nr2, job2 = sliced(S, deg, ks)
      local name = nm .. "kill at shot " .. table.concat(ks, "+")
      local ok2, p2 = deep_eq(r2, ref)
      check(name .. ": same result", ok2, p2)
      check(name .. ": kills raised", nr2 == #ks, nr2)
      check(name .. ": no restart", (job2.restarts or 0) == 0 and job2.starts == 1, job2.restarts)
      if _G.gh_shield then
        local okl2, pl2 = deep_eq(log2, rlog)
        check(name .. ": same slate calls", okl2, pl2)
      end
    end
    if _G.gh_shield then
      local r3, log3, _, nr3 = sliced(S, deg, nil, true)
      local ok3, p3 = deep_eq(r3, ref)
      check(nm .. "kill in the neighbor bonus: same result", ok3 and nr3 == 1, p3)
      -- the bonus ran twice: the slate went to gh_shield twice, the same
      -- calls each time
      local half = #log3 / 2
      local same = #log3 == 2 * #rlog
      for i = 1, half do if log3[i] ~= log3[half + i] or log3[i] ~= rlog[i] then same = false end end
      check(nm .. "kill in the neighbor bonus: slate sent again whole", same, #log3)
    end
  end
  -- far stop: one slice does it all
  local ref = one_call(S, 90)
  local world, target = make_world()
  local job = { args = scan_args(world, target, 90) }
  local r = S.scan_slice(job, math.huge)
  check("stop far away: done in one slice", r ~= S.SCAN_WAIT and deep_eq(r, ref) and job.slices == 1, job.slices)
  check("one call after: M._slice cleared", S._slice == nil)
end

-- the knob and its MAST row
check("SHIELD_SCAN_SLICED default true", C.SHIELD_SCAN_SLICED == true)
check("PRESETS.mast SHIELD_SCAN_SLICED = false", C.PRESETS.mast.SHIELD_SCAN_SLICED == false)

_G.gh_shield = nil
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
