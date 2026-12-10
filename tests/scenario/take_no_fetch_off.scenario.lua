-- take_no_fetch_off -- take_no_fetch with GET_PILL_BLOCKERS=true: the fetch.
--
-- The twin of take_no_fetch (same map, layout and pins). Only the knob, the
-- WANT and the GATE print2 lines differ. It shows the fetch the HELM value
-- turns off still happens in this layout, so take_no_fetch's PASS is the
-- knob's work and not a layout that never fetches.
--
-- THE FEATURE. C.GET_PILL_BLOCKERS (attack.lua M.gpb_*) is false in HELM
-- since 973752673 (Andrew, 2026-12-10). With it on, a take whose plan is a
-- wall-shield (PPT) plan first fetches our own worst placed pill near the
-- tank or the target (a capture_pill goal with _for_take) to use as a
-- blocker. In game g066 (helm100d) bot1 t=42256 it fetched pill #9 although
-- the take did not need it: PT2_REUSE_BLOCKERS had said "no new blocker,
-- standing cover wins" (our pill #2, 15 shots of cover) 3 ticks before.
--
-- THE CASE, copied from g066 bot1 t=42247..42256 (offsets from the target):
--   target T   enemy pill, 8 armour                 g066 #10 (121,132)
--   our tank   T + (-2, 13), 40 armour, 37 shells,  g066 (119,145)
--              11 trees, 1 pill carried
--   cover C    our pill, 15 armour, T + (0, 6)      g066 #2 (125,138) was
--              (see "cover moved" below)              at T + (4, 6)
--   near N     our pill, 15 armour, T + (-5, 7):    g066 #9 (116,139),
--              6.7 from the tank, 8.6 from T          the pill it fetched
--   5 more of our pills (15 armour) behind the tank, so the team has 8
--   pills as in g066 (team_pills=8, GPB_TEAM_CAP cap=2).
-- Not copied: g066's #13 next to T and the ally (team_pills counted its
-- carried pill; here a 7th placed pill stands in for it). N is a pill that
-- stands from the start: the brain stamps p.placed_tick only on a pill it
-- sees arrive, and "placed a few seconds before" is not part of any rule
-- in force (the lead, 2026-12-10), so no recency is staged.
--
-- COVER MOVED. With C at g066's T + (4, 6) the HELM bot parks at its
-- standoff point (145,131) behind C and never fires: PT2_FAST_SETUP_STOP
-- shots=0 -> OLD:miss, then in_range_position at 8.6 tiles while T takes
-- its armour 40 -> 10 (run r1, 2026-12-10). That stall is a separate bot
-- problem, reported, not fixed here. With C straight below T the plan is
-- the same kind (PT2_REUSE_BLOCKERS: standing cover wins, have=15
-- need=15) and the take runs, so the fetch is the only thing that differs.
--
-- WHAT IS SCRIPTED. The enemy tank: tests/brains/idle.lua, parked far out
-- of the way (it only owns T; it cannot die). The field is grass, no base,
-- no forest. Pins in both twins: TANK_COMBAT_ENABLED=false (the bots chase
-- the owner's idle tank otherwise; blitz_blocker_A smoke run 1), and
-- PILL_REPOSITION_ENABLED=false (in run r1 a reposition vote picked up two
-- of the 5 back pills; that is a capture_pill on our own pill that is not
-- the fetch, and it would hide the answer in both twins).
--
-- WHAT IS MEASURED (scenario side): every pickup of one of our placed pills
-- (on_pill_picked_up; a fetch ends in one), T's first hit, T dead, T
-- captured. The brain's own lines (print2, the GATE lines below) give the
-- fetch decision: GET_PILL_BLOCKERS ... result=start.
--
-- PASS (this arena, HELM): T captured by our tank within the round, and no
-- placed pill of ours picked up before the capture. The brain must print no
-- GET_PILL_BLOCKERS / GPB_PLAN line at all.
-- PASS (take_no_fetch_off, cfg=GET_PILL_BLOCKERS=true): one of our placed
-- pills is picked up before T is captured, and the brain printed
-- GET_PILL_BLOCKERS ... result=start (the fetch the knob turns off).
--
-- Clock: game.tick() counts 100 a second (README, "The clock doubled").
--
-- GATE: ticks=12000 bots=0 ai=yesfull gametype=open
-- GATE: print2=GET_PILL_BLOCKERS.*result=start

TNF_WANT = "fetch"
TNF_TOKENS = "cfg=GET_PILL_BLOCKERS=true"

local FOE_BRAIN = "../tests/brains/idle.lua"
local P0, FOE = 0, 2
local PINS = "cfg=TANK_COMBAT_ENABLED=false;cfg=PILL_REPOSITION_ENABLED=false"
local Tp = { x = 140, y = 125 }            -- the target's square
local TANK = { -2, 13 }
local COVER = { 0, 6 }
local NEAR = { -5, 7 }
local MORE = { { -12, 15 }, { -8, 21 }, { 0, 22 }, { 7, 18 }, { 12, 12 } }
local SETTLE = 300                         -- ticks kept after the capture

local function opt(name, dflt)
  local v = rawget(_G, name)
  if v == nil then return dflt end
  return v
end

local frame = 0
local spawned = {}
local phase = "setup"
local T, K, Cn, Nn = nil, nil, nil, nil
local OURS = {}                            -- placed pill n -> label
local A = { picks = {}, hit = nil, dead = nil, cap = nil, start = nil }

local function tokens()
  local t = PINS
  local extra = opt("TNF_TOKENS", "")
  if extra ~= "" then t = t .. ";" .. extra end
  return t
end

function on_choose_start(g, p) return 1 end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and n == FOE then return false end
  return nil
end

function on_pill_picked_up(g, n, p, scripted)
  if scripted then return end
  local t = g.tank(P0)
  g.log(string.format("TNF pickup tick %d pill %d (%s) by p%d tank=(%s,%s) captured=%s",
    g.tick(), n, OURS[n] or (n == T and "T" or (n == K and "K" or "?")), p,
    tostring(t and t.mx), tostring(t and t.my), tostring(A.cap ~= nil)))
  if OURS[n] and not A.cap then A.picks[#A.picks + 1] = { n = n, tick = g.tick(), what = OURS[n] } end
end

function on_pill_placed(g, n, p, armour, scripted)
  if scripted then return end
  g.log(string.format("TNF placed tick %d pill %d by p%d armour %d", g.tick(), n, p, armour))
end

local function add(g, d, label)
  local n, e = g.add_pill(Tp.x + d[1], Tp.y + d[2], P0, 15)
  if not n then g.log("TNF add_pill refused " .. label .. ": " .. tostring(e)); return nil end
  OURS[n] = label
  return n
end

function on_tick(g, tick)
  frame = frame + 1
  if not spawned[P0] and frame >= 2 then
    spawned[P0] = true
    local u, err = g.spawn_bot{ slot = P0, name = "HELM", team = 2, start = 1,
                                init = g.init_tokens(tokens()) }
    if u == nil then g.log("TNF spawn_bot(p0) failed: " .. tostring(err)) end
    g.log("TNF tokens " .. tokens() .. " want=" .. opt("TNF_WANT", "nofetch"))
  end
  if not spawned[FOE] and frame >= 4 then
    spawned[FOE] = true
    local u, err = g.spawn_bot{ slot = FOE, name = "Owner", brain = FOE_BRAIN, team = 1, start = 1 }
    if u == nil then g.log("TNF spawn_bot(foe) failed: " .. tostring(err)) end
  end
  if frame <= 240 then g.set_team(P0, 2); g.set_team(FOE, 1) end
  local t0, tf = g.tank(P0), g.tank(FOE)
  if not t0 or not tf then return end

  if phase == "setup" then
    if frame == 60 then
      local ok = g.fill_rect(Tp.x - 28, Tp.y - 24, Tp.x + 38, Tp.y + 28, g.TERRAIN.grass)
      g.log("TNF field " .. tostring(ok))
    end
    if frame == 70 then
      g.teleport(P0, Tp.x + TANK[1], Tp.y + TANK[2], 64); g.set_boat(P0, false); g.set_speed(P0, 0)
    end
    if frame == 140 then
      -- after the fill has landed (a teleport onto the field at frame 70
      -- was refused: "the square will not take it")
      local ok, e = g.teleport(FOE, Tp.x + 34, Tp.y + 24, 192)
      g.set_boat(FOE, false); g.set_speed(FOE, 0)
      g.log("TNF foe teleport " .. tostring(ok) .. " " .. tostring(e))
    end
    if frame == 150 then
      local e
      T, e = g.add_pill(Tp.x, Tp.y, FOE, 8)
      if not T then g.log("TNF add_pill T refused: " .. tostring(e)) end
      Cn = add(g, COVER, "cover")
      Nn = add(g, NEAR, "near")
      for i, d in ipairs(MORE) do add(g, d, "more" .. i) end
      K, e = g.add_pill(Tp.x - 20, Tp.y + 24, P0, 15)
      if not K then g.log("TNF add_pill K refused: " .. tostring(e)) end
    end
    if frame == 154 then
      local ok, e = g.give_pill(P0, K)
      g.log("TNF give_pill K " .. tostring(ok) .. " " .. tostring(e))
      g.set_stocks(P0, { armour = 40, shells = 37, trees = 11, mines = 0 })
      g.teleport(P0, Tp.x + TANK[1], Tp.y + TANK[2], 64); g.set_speed(P0, 0)
      A.start = g.tick()
      local c, n = g.pill(Cn), g.pill(Nn)
      g.log(string.format("TNF start tick %d T=%s(%d,%d) cover=%s(%d,%d) near=%s(%d,%d) K=%s tank=(%d,%d) pills=%s",
        A.start, tostring(T), Tp.x, Tp.y, tostring(Cn), c and c.x or -1, c and c.y or -1,
        tostring(Nn), n and n.x or -1, n and n.y or -1, tostring(K), t0.mx, t0.my, tostring(g.tank(P0).pills)))
      phase = "run"
    end
    return
  end

  local tp = T and g.pill(T)
  if tp and not A.hit and tp.armour < 8 and not tp.in_tank then
    A.hit = tick
    g.log(string.format("TNF T first hit tick %d armour %d tank=(%d,%d)", tick, tp.armour, t0.mx, t0.my))
  end
  if tp and tp.armour == 0 and not tp.in_tank and not A.dead then
    A.dead = tick
    g.log(string.format("TNF T dead tick %d tank=(%d,%d) shells=%d", tick, t0.mx, t0.my, t0.shells))
  end
  if tp and tp.owner == P0 and not A.cap then
    A.cap = tick
    g.log(string.format("TNF T captured tick %d by p0 tank=(%d,%d) shells=%d armour=%d",
      tick, t0.mx, t0.my, t0.shells, t0.armour))
  end
  if (tick - A.start) % 500 == 0 then
    g.log(string.format("TNF state tick %d tank=(%d,%d) a%d s%d pills=%d T=a%s o%s foe=(%d,%d)",
      tick, t0.mx, t0.my, t0.armour, t0.shells, t0.pills or -1,
      tostring(tp and tp.armour), tostring(tp and tp.owner), tf.mx, tf.my))
  end
  if A.cap and tick >= A.cap + SETTLE then
    local ok, why = VERDICT_CHECK(g)
    verdict(ok, why)
  end
end

VERDICT_CHECK = function(g)
  local want = opt("TNF_WANT", "nofetch")
  local first = A.picks[1]
  local s = string.format("cap=%s dead=%s hit=%s picks=%d%s",
    A.cap and tostring(A.cap - A.start) or "-", A.dead and tostring(A.dead - A.start) or "-",
    A.hit and tostring(A.hit - A.start) or "-", #A.picks,
    first and string.format(" first=%s@%d", first.what, first.tick - A.start) or "")
  g.log("TNF_RESULT " .. want .. " " .. s)
  if want == "nofetch" then
    if #A.picks > 0 then return false, "own pill picked up before the capture; " .. s end
    if not A.cap then return false, "T not captured; " .. s end
    return true, s
  else
    if #A.picks == 0 then return false, "no own pill fetched before the capture; " .. s end
    return true, s
  end
end
