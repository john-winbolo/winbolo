-- =========================================================================
-- test_repos_place_from_vote.lua -- standalone unit tests (2026-12-12) for
-- C.REPOS_PLACE_FROM_VOTE (Andrew; the alternative to INF_GHOST_STAMP):
-- a moved pill (a swap, or a dead own pill picked up) is placed with the
-- pill balance from the start of the move, and never on its old tile or
-- the 8 squares around it.
--   1. knob and presets
--   2. place_vote_update: a swap approval starts an entry (vote-time counts)
--   3. carried, then placed: the entry ends
--   4. a dead own pill starts an entry that counts it in its last role
--   5. the entry ends when the approval goes, the pill is alive again, or
--      another side carries it
--   6. place_vote_ctx: only a carried entry, the earliest first
--   7. goals.lua place scan: origin ban, vote-time behind ban, frozen balance
--   8. knob off
-- No engine: influence and path costs are stubs.
--
-- Run from this directory:
--   ../../build/_deps/luajit_src-src/src/luajit.exe test_repos_place_from_vote.lua
-- =========================================================================

package.path = "./?.lua;" .. package.path

local C  = require("constants")
local RV = require("reposition_vote")
local PP = require("pill_portfolio")
getmetatable(require("print2")).__call = function() end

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

local function pill(mx, my, owner, in_tank, health, role)
  return { mx = mx, my = my, owner = owner or "friendly", in_tank = in_tank or false,
           health = health or 15, role = role }
end
-- Influence stand-in: ours (10) south of row 120, the band on row 120,
-- enemy (-10) north of it.
local cpf = require("cpathfinder")
cpf.influence_at = function(x, y) if y > 120 then return 10 elseif y == 120 then return 1 else return -10 end end
PP.on_front_line = function(x, y) return y == 120 or y == 121 end
-- PP.counts stand-in: back / front by the pill's role field.
local real_counts = PP.counts
PP.counts = function(world)
  local c = { back = 0, front = 0, aggro = 0, utility = 0 }
  for _, p in pairs(world.pills) do
    if p.in_tank then
      if p.owner == "friendly" or p.owner == "allied" then c.utility = c.utility + 1 end
    elseif p.owner == "friendly" and (p.health or 0) > 0 then
      local r = p.role or "back"
      c[r] = c[r] + 1
    end
  end
  return c
end

-- ── 1. knob ──────────────────────────────────────────────────────────────
print("1. knob and presets")
check("REPOS_PLACE_FROM_VOTE default false (HELM off)", C.REPOS_PLACE_FROM_VOTE == false, C.REPOS_PLACE_FROM_VOTE)
check("PRESETS.mast: not set (MAST = the false default)", C.PRESETS.mast.REPOS_PLACE_FROM_VOTE == nil,
      C.PRESETS.mast.REPOS_PLACE_FROM_VOTE)
check("PRESETS.keel = false", C.PRESETS.keel.REPOS_PLACE_FROM_VOTE == false, C.PRESETS.keel.REPOS_PLACE_FROM_VOTE)
C.REPOS_PLACE_FROM_VOTE = true

-- ── 2. swap approval ─────────────────────────────────────────────────────
print("2. a swap approval starts an entry")
do
  local st = { _repo_approved_pid = 11 }
  local w = { pills = { [11] = pill(135, 114, nil, nil, nil, "back"), [3] = pill(111, 100, nil, nil, nil, "back"),
                        [9] = pill(150, 150, nil, nil, nil, "front") } }
  RV.place_vote_update(st, w, 100)
  local e = st._repo_pv and st._repo_pv[11]
  check("entry for the approved pill", e ~= nil)
  check("  origin (135,114)", e and e.ox == 135 and e.oy == 114)
  check("  src vote", e and e.src == "vote", e and e.src)
  check("  vote-time counts back=2 front=1", e and e.counts.back == 2 and e.counts.front == 1,
        e and (e.counts.back .. "/" .. e.counts.front))
  check("  no entry for the other pills", st._repo_pv[3] == nil and st._repo_pv[9] == nil)
  local b = e and e.behind or {}
  check("  behind: our ground off the band within 8 (135,122)", b[122 * 256 + 135] == true)
  check("  behind: not the band (135,121)", b[121 * 256 + 135] == nil)
  check("  behind: not enemy ground (135,110)", b[110 * 256 + 135] == nil)
  check("  behind: not outside 8 (144,122)", b[122 * 256 + 144] == nil)
  -- Shot down: the counts drop, the entry keeps the vote-time ones.
  w.pills[11].health = 0
  st._repo_approved_pid = nil      -- consumed at the shoot-down
  RV.place_vote_update(st, w, 200)
  e = st._repo_pv and st._repo_pv[11]
  check("shot down, approval consumed: entry kept (not \"alive\")", e ~= nil and e.src == "vote")
  check("  vote-time counts kept", e and e.counts.back == 2, e and e.counts.back)

  -- ── 3. carried, placed ─────────────────────────────────────────────────
  print("3. carried, then placed")
  w.pills[11] = pill(130, 120, "friendly", true)
  RV.place_vote_update(st, w, 300)
  check("in our tank: carried", st._repo_pv[11].carried == true)
  check("  origin kept at (135,114)", st._repo_pv[11].ox == 135 and st._repo_pv[11].oy == 114)
  local ctx = RV.place_vote_ctx(st)
  check("ctx = the carried entry", ctx == st._repo_pv[11])
  w.pills[11] = pill(130, 100)
  RV.place_vote_update(st, w, 400)
  check("placed: entry ends", st._repo_pv == nil, st._repo_pv)
end

-- ── 4. dead own pill ─────────────────────────────────────────────────────
print("4. a dead own pill starts an entry")
do
  local st = {}
  local w = { pills = { [2] = pill(128, 126, nil, nil, 0, "front"), [1] = pill(112, 126, nil, nil, nil, "front") } }
  RV.place_vote_update(st, w, 50)
  local e = st._repo_pv and st._repo_pv[2]
  check("entry for the dead pill", e ~= nil and e.src == "dead", e and e.src)
  check("  counts the dead pill in its last role (front=2)", e and e.counts.front == 2, e and e.counts.front)
end

-- ── 5. ends ──────────────────────────────────────────────────────────────
print("5. entry ends")
do
  local st = { _repo_approved_pid = 11 }
  local w = { pills = { [11] = pill(135, 114) } }
  RV.place_vote_update(st, w, 10)
  st._repo_approved_pid = nil      -- expired, pill still standing
  RV.place_vote_update(st, w, 20)
  check("approval gone, pill alive: ends", st._repo_pv == nil)

  st = {}
  w = { pills = { [2] = pill(128, 126, nil, nil, 0) } }
  RV.place_vote_update(st, w, 10)
  w.pills[2].health = 15           -- repaired
  RV.place_vote_update(st, w, 20)
  check("dead pill alive again: ends", st._repo_pv == nil)

  st = {}
  w = { pills = { [2] = pill(128, 126, nil, nil, 0) } }
  RV.place_vote_update(st, w, 10)
  w.pills[2] = pill(128, 126, "hostile", true)
  RV.place_vote_update(st, w, 20)
  check("enemy carries it: ends", st._repo_pv == nil)
end

-- ── 6. ctx ───────────────────────────────────────────────────────────────
print("6. place_vote_ctx")
do
  check("no entries: nil", RV.place_vote_ctx({}) == nil)
  local st = { _repo_pv = { [1] = { t = 50, carried = false }, [2] = { t = 90, carried = true },
                            [3] = { t = 70, carried = true } } }
  check("earliest carried entry", RV.place_vote_ctx(st) == st._repo_pv[3])
end

-- ── 7. goals.lua place scan ──────────────────────────────────────────────
print("7. goals.lua: origin ban and frozen balance")
do
  local src = io.open("goals.lua"):read("*a")
  check("near_repos_origin bans the origin and its 8 neighbours",
        src:find("math.abs(cx - pvb.ox) <= 1 and math.abs(cy - pvb.oy) <= 1", 1, true) ~= nil)
  check("near_repos_origin bans the vote-time behind squares",
        src:find("pvb.behind and pvb.behind[cy * 256 + cx]", 1, true) ~= nil)
  local _, n = src:gsub("if state%._repo_pv_ban then pf_counts = state%._repo_pv_ban%.counts end", "")
  check("frozen counts in the scan and the heatmap mirror", n == 2, n)
  local _, n2 = src:gsub("if state%._repo_pv_ban then pf_place_n = pf_place_n %- 1 end", "")
  check("moved pill not counted twice (scan and mirror)", n2 == 2, n2)
end

-- ── 8. knob off ──────────────────────────────────────────────────────────
print("8. knob off")
do
  C.REPOS_PLACE_FROM_VOTE = false
  local st = { _repo_approved_pid = 11, _repo_pv = { [5] = {} } }
  RV.place_vote_update(st, { pills = { [11] = pill(1, 1) } }, 10)
  check("knob off: no entries, state cleared", st._repo_pv == nil)
end

PP.counts = real_counts
print(string.format("\n%d passed, %d failed", pass, fail))
if fail > 0 then os.exit(1) end
