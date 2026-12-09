-- take_cover_safer_pick -- take_cover must not send a tank to a tile that is
-- no safer than where it stands (C.TAKE_COVER_NEED_SAFER_PICK, 69c031029).
--
-- THE INCIDENT. Debug session 20261208_222708_5_lenovo_watch_oil, bot1, brain
-- tick 89847 (29:57). The tank was at (126,125), right beside enemy pill #9
-- at (125,125). Armour 10, shells 17, mines 11, trees 8, one pill aboard
-- (#4), builder out, so panic_no_build fired. take_cover picked (125,124),
-- also beside #9: safety -8.4 against -8.1 where it stood (margin -0.4). The
-- old bid (the cost 10 floor) still won, and from 89747 to 89895 the goal
-- flipped between flee_to_base, place_pill_strategic and take_cover. The tank
-- never left #9's fire, and it died at about 89890.
--
-- THE ARENA. Map: data/maps/DH-Oil Rig Corners.map, unchanged. The loader
-- moves it by (-2,-2), so every square below is a game square, as the bot's
-- log prints them. The script rebuilds the 89847 world:
--   * the 16 pills where they stood at 89847, added in brain id order (map
--     pill n = brain #n-1). Enemy: #0 #2 #9 #10 #11. Ours: all the others.
--     #4 is put in our tank (carry=1). Armour 15 each.
--   * the bases' owners at 89847: #7 and #8 the enemy's, all others ours.
--   * our bot (GoalHunter, seat 1) at (126,125) with the 89847 stocks. Its
--     builder is killed on the tank (game.kill_lgm force), so he is out.
--   * the enemy tank #3 (tests/brains/fire_at_heading.lua, seat 3) at
--     (131,121), heading 154, shooting all the time. It cannot die. Its
--     shells are topped up every 100 frames.
--   * the ground the game had changed (TILES, from brainrec.btr).
--   * #9 angry: three armour drops before the set-up (the bot saw it shot),
--     and shot interval HOT (20 ticks) for the whole watch.
--   * our tank waits at PRE_AT (124,118) from frame PRE_F, then at frame 60
--     it jumps to (126,125). A take_cover scan from PRE_AT keeps no sticky
--     pick next to #9.
-- Not rebuilt: the ally tank (16 squares away, weight 0 at 89847) and the
-- other enemy tank (20 squares away).
-- Our tank cannot die either (can_die), so the run can measure when it leaves
-- #9's fire; the tick its armour reaches 0 is logged ("would have died").
--
-- THE MEASURE. "Out of #9's fire" = our tank more than LEAVE_R (9.0) squares
-- from #9's centre (pill fire range 8, the refuel pad test uses 8.71).
-- TC_OUT is the brain tick it first gets out, counted from the set-up.
--
-- THE VERDICT (knob on, HELM): out of #9's fire within LEAVE_LIMIT brain
-- ticks, and (gate print2) no take_cover bid with margin <= 0 that is not a
-- hold, and at least one TAKE_COVER_REJECT reason=no_gain.
-- The twin take_cover_safer_pick_old runs the same set-up with
-- cfg=TAKE_COVER_NEED_SAFER_PICK=false (the MAST value). Its gate wants the
-- old bid (margin <= 0) to appear, and its verdict wants the tank still in
-- #9's fire at LEAVE_LIMIT.
--
-- One arena frame is one brain tick (the hook tick steps by 2).
--
-- GATE: ticks=9000 bots=0 ai=yesfull gametype=open
-- GATE: print2=TAKE_COVER_REJECT\st=\d+\sreason=no_gain
-- GATE: print2_not=TAKE_COVER\st=\d+\sat=\S+\spick=\S+\strig=(haul|panic_no_build|bad_ground)\scost=\d+\shere=\S+\sbest=\S+\smargin=(-|0\.0\s)

local OUR_BRAIN = "../brains/GoalHunter/init.lua"
local FOE_BRAIN = "../tests/brains/fire_at_heading.lua"
local US, FOE = 1, 3

-- A twin sets TC_TOKENS / TC_EXPECT_LEAVE after including this file, so
-- they are read when used, not when this chunk runs.
local function TOKENS() return TC_TOKENS or "" end
local function EXPECT_LEAVE() if TC_EXPECT_LEAVE == nil then return true end return TC_EXPECT_LEAVE end
local LEAVE_R = 9.0
local LEAVE_LIMIT = 300    -- brain ticks (6 s). Dec 9 runs: HELM out at f+175, old at f+441
local WATCH = 3500                             -- brain ticks after set-up
local PRE_F = 10       -- frame our tank is first put at PRE_AT
local PRE_AT = { 124, 118 }   -- pre-hold square: its first take_cover scan leaves no sticky pick near #9
local pre = false
local HOT = 20         -- #9's shot interval (ticks): angry, as it was after the tank shot it

-- The 89847 pills, brain id order: x, y, enemy?
local PILLS = {
  { 122, 113, true  }, { 114, 115, false }, { 122, 122, true  }, { 134, 122, false },
  { 128, 126, false }, { 118, 123, false }, { 114, 124, false }, { 128, 125, false },
  { 118, 125, false }, { 125, 125, true  }, { 129, 118, true  }, { 110, 136, true  },
  { 131, 117, false }, { 123, 137, false }, { 127, 127, false }, { 120, 131, false },
}
-- The ground at 89847, read from the game's brainrec.btr (engine tick
-- 179694): every square in x 104-149, y 106-147 that the game had changed
-- from the map file. Mostly forest cut to grass (364), plus roads, craters,
-- rubble and walls. Codes 0-15 in TILE_NAMES order.
local TILE_NAMES = { "building", "river", "swamp", "crater", "road", "forest", "rubble",
  "grass", "half_building", "boat", "mine_swamp", "mine_crater", "mine_road",
  "mine_forest", "mine_rubble", "mine_grass" }
local TILES = {
  {113,107,7},{114,107,7},{115,107,7},{116,107,7},{117,107,7},{118,107,7},{119,107,7},{124,107,1},{125,107,7},{128,107,7},
  {132,107,7},{133,107,7},{134,107,7},{135,107,7},{136,107,7},{137,107,7},{138,107,7},{139,107,7},{113,108,7},{114,108,7},
  {115,108,7},{116,108,7},{117,108,7},{118,108,7},{119,108,7},{120,108,7},{124,108,7},{125,108,7},{127,108,4},{128,108,7},
  {129,108,7},{132,108,4},{133,108,7},{134,108,7},{135,108,7},{136,108,7},{137,108,7},{138,108,7},{139,108,7},{113,109,7},
  {114,109,7},{115,109,4},{116,109,7},{117,109,4},{118,109,7},{119,109,7},{120,109,7},{121,109,7},{122,109,7},{124,109,7},
  {125,109,7},{126,109,8},{127,109,4},{128,109,4},{129,109,7},{130,109,7},{131,109,7},{132,109,7},{133,109,4},{134,109,7},
  {135,109,7},{136,109,7},{137,109,4},{138,109,7},{139,109,7},{117,110,7},{118,110,7},{119,110,7},{120,110,7},{121,110,7},
  {122,110,7},{123,110,7},{124,110,7},{125,110,7},{126,110,7},{127,110,7},{128,110,7},{129,110,7},{130,110,7},{131,110,7},
  {132,110,7},{133,110,7},{134,110,7},{135,110,7},{107,113,7},{108,113,7},{109,113,7},{143,113,7},{144,113,7},{145,113,7},
  {107,114,7},{108,114,7},{109,114,7},{125,114,7},{126,114,7},{127,114,7},{140,114,6},{143,114,7},{144,114,7},{145,114,7},
  {107,115,1},{108,115,7},{109,115,4},{125,115,7},{126,115,7},{127,115,7},{140,115,6},{143,115,4},{144,115,7},{145,115,7},
  {107,116,7},{108,116,7},{109,116,7},{117,116,3},{122,116,6},{125,116,7},{126,116,7},{127,116,7},{140,116,6},{143,116,7},
  {144,116,7},{145,116,7},{107,117,1},{108,117,4},{109,117,7},{110,117,4},{125,117,7},{126,117,7},{127,117,7},{133,117,8},
  {142,117,7},{143,117,7},{107,118,1},{108,118,4},{109,118,7},{110,118,7},{117,118,3},{118,118,3},{121,118,3},{122,118,3},
  {125,118,7},{126,118,7},{127,118,7},{132,118,8},{142,118,7},{107,119,7},{108,119,7},{109,119,7},{110,119,7},{117,119,3},
  {118,119,3},{120,119,6},{121,119,3},{122,119,3},{125,119,7},{126,119,7},{142,119,7},{143,119,7},{144,119,7},{145,119,7},
  {107,120,1},{108,120,7},{109,120,7},{110,120,7},{121,120,6},{125,120,8},{126,120,0},{127,120,7},{142,120,7},{143,120,7},
  {144,120,7},{145,120,7},{107,121,7},{108,121,7},{109,121,7},{110,121,7},{115,121,6},{124,121,6},{125,121,7},{142,121,7},
  {107,122,7},{108,122,7},{109,122,7},{110,122,7},{125,122,7},{127,122,7},{142,122,7},{107,123,7},{108,123,7},{109,123,7},
  {110,123,7},{125,123,7},{126,123,7},{127,123,7},{142,123,7},{143,123,7},{107,124,7},{108,124,7},{109,124,7},{110,124,7},
  {124,124,8},{128,124,8},{142,124,7},{107,125,7},{108,125,7},{109,125,4},{110,125,4},{114,125,7},{115,125,7},{116,125,7},
  {117,125,7},{118,125,7},{119,125,7},{120,125,7},{121,125,7},{122,125,7},{123,125,7},{129,125,7},{130,125,7},{131,125,7},
  {132,125,7},{133,125,7},{134,125,7},{135,125,7},{136,125,7},{137,125,7},{138,125,7},{142,125,7},{107,126,1},{108,126,4},
  {109,126,4},{110,126,4},{114,126,4},{115,126,7},{116,126,7},{117,126,7},{118,126,7},{119,126,7},{120,126,7},{122,126,7},
  {123,126,7},{129,126,7},{130,126,7},{131,126,7},{132,126,7},{133,126,7},{134,126,7},{135,126,7},{136,126,7},{137,126,7},
  {138,126,7},{142,126,7},{107,127,7},{108,127,7},{109,127,7},{110,127,3},{114,127,7},{115,127,7},{116,127,7},{117,127,7},
  {118,127,7},{119,127,7},{120,127,7},{121,127,7},{122,127,7},{123,127,7},{129,127,7},{130,127,7},{131,127,7},{132,127,7},
  {133,127,7},{134,127,7},{135,127,7},{136,127,7},{137,127,7},{138,127,7},{142,127,7},{107,128,7},{109,128,7},{110,128,8},
  {116,128,3},{124,128,6},{140,128,8},{142,128,7},{107,129,7},{108,129,7},{109,129,7},{110,129,4},{119,129,3},{121,129,6},
  {125,129,7},{142,129,7},{143,129,7},{107,130,7},{108,130,7},{109,130,7},{110,130,7},{120,130,6},{122,130,3},{125,130,7},
  {140,130,0},{142,130,7},{107,131,7},{108,131,7},{109,131,7},{110,131,7},{116,131,6},{125,131,7},{142,131,7},{107,132,7},
  {108,132,7},{109,132,7},{110,132,7},{125,132,7},{126,132,7},{127,132,7},{142,132,7},{107,133,7},{108,133,7},{109,133,7},
  {110,133,7},{125,133,7},{126,133,7},{127,133,7},{142,133,7},{108,134,7},{109,134,7},{110,134,7},{125,134,7},{126,134,7},
  {127,134,7},{142,134,7},{107,135,7},{108,135,7},{109,135,7},{110,135,7},{125,135,7},{126,135,7},{127,135,7},{142,135,7},
  {143,135,7},{107,136,4},{108,136,7},{109,136,7},{125,136,7},{126,136,7},{127,136,7},{143,136,7},{144,136,7},{145,136,7},
  {108,137,7},{109,137,4},{125,137,7},{126,137,7},{127,137,7},{143,137,4},{145,137,7},{107,138,7},{108,138,7},{109,138,7},
  {125,138,7},{126,138,7},{127,138,7},{143,138,7},{144,138,7},{145,138,7},{107,139,7},{108,139,7},{109,139,7},{143,139,7},
  {144,139,7},{145,139,7},{117,142,7},{118,142,7},{119,142,7},{120,142,7},{121,142,7},{122,142,7},{123,142,7},{124,142,7},
  {125,142,7},{126,142,7},{127,142,7},{128,142,7},{129,142,7},{130,142,7},{131,142,7},{132,142,7},{134,142,7},{135,142,7},
  {113,143,7},{114,143,4},{115,143,4},{116,143,7},{117,143,7},{118,143,7},{119,143,7},{120,143,7},{121,143,7},{122,143,7},
  {123,143,7},{125,143,7},{127,143,7},{129,143,7},{130,143,7},{135,143,7},{136,143,7},{137,143,4},{138,143,7},{139,143,7},
  {113,144,7},{114,144,7},{115,144,7},{116,144,7},{117,144,7},{118,144,7},{119,144,7},{120,144,7},{121,144,7},{123,144,7},
  {125,144,7},{126,144,7},{127,144,7},{139,144,7},{113,145,7},{114,145,7},{115,145,7},{116,145,7},{117,145,7},{118,145,7},
  {119,145,7},{121,145,7},
}
local tiles_done = 0

local CARRIED = 5                 -- map pill 5 = brain #4, in our tank
local P9 = 10                     -- map pill 10 = brain #9, the one beside us
local ENEMY_BASES = { [8] = true, [9] = true }   -- brain #7 and #8

local frame = 0
local spawned = {}
local pn = {}                     -- brain id + 1 -> map pill number
local placed = false
job = nil
local said_end = false

function on_choose_start(g, p)
  if p == US then return 1 end
  if p == FOE then return 2 end
  return nil
end

function can_die(g, kind, n, killer, cause, pill)
  if kind == "tank" and (n == FOE or n == US) then return false end
  return nil
end

-- Before the set-up our tank waits at PRE_AT, out of #9's range. #9 holds
-- its fire on our tank until the set-up.
function can_target(pill, p)
  if p == US and not job then return false end
  return nil
end

local function place_world(g)
  for n = 1, g.num_pills() do
    if g.pill(n) then g.remove_pill(n) end
  end
  for i, p in ipairs(PILLS) do
    local n, e = g.add_pill(p[1], p[2], p[3] and FOE or US, 15)
    pn[i] = n
    if n == nil then g.log("TCX add_pill " .. i .. " failed: " .. tostring(e)) end
  end
  for i = 1, g.num_bases() do
    if g.base(i) then g.set_base_owner(i, ENEMY_BASES[i] and FOE or US) end
  end
  g.log(string.format("TCX pills added: #9 is map pill %s, carried #4 is %s",
    tostring(pn[P9]), tostring(pn[CARRIED])))
end

local function owners(g)
  for i, p in ipairs(PILLS) do
    local n = pn[i]
    local q = n and g.pill(n)
    if q and not q.in_tank then
      local want = p[3] and FOE or US
      if q.owner ~= want then g.set_pill_owner(n, want) end
    end
  end
end

local function dist9(t)
  return math.sqrt((t.wx / 256 - 125.5) ^ 2 + (t.wy / 256 - 125.5) ^ 2)
end

function on_tick(g, tick)
  frame = frame + 1
  if not placed then
    placed = true
    place_world(g)
  end
  if tiles_done < #TILES then
    local n = 0
    while tiles_done < #TILES and n < 200 do
      tiles_done = tiles_done + 1; n = n + 1
      local t = TILES[tiles_done]
      local ok, e = g.set_tile(t[1], t[2], g.TERRAIN[TILE_NAMES[t[3] + 1]])
      if ok == nil then g.log("TCX set_tile " .. t[1] .. "," .. t[2] .. " failed: " .. tostring(e)) end
    end
    if tiles_done == #TILES then g.log("TCX ground: " .. #TILES .. " squares set") end
  end
  if not spawned[US] and frame >= 2 then
    spawned[US] = true
    local u, err = g.spawn_bot{ slot = US, name = "Bot1", brain = OUR_BRAIN, team = 2,
                                start = 1, init = g.init_tokens(TOKENS()) }
    if u == nil then g.log("TCX spawn_bot(us) failed: " .. tostring(err)) end
    g.log("TCX tokens '" .. TOKENS() .. "'")
  end
  if not spawned[FOE] and frame >= 4 then
    spawned[FOE] = true
    local u, err = g.spawn_bot{ slot = FOE, name = "Enemy3", brain = FOE_BRAIN, team = 1, start = 2 }
    if u == nil then g.log("TCX spawn_bot(foe) failed: " .. tostring(err)) end
  end
  if frame <= 240 then
    g.set_team(US, 2); g.set_team(FOE, 1)
    owners(g)
  end
  local t, tf = g.tank(US), g.tank(FOE)
  if not t or not tf then return end

  -- #9 was angry at 89847: our tank had been shooting it. Three armour
  -- drops before the set-up give the bot the same view (one anger bump each).
  if frame == 40 or frame == 46 or frame == 52 then
    local p9 = g.pill(pn[P9])
    if p9 then g.set_pill_armour(pn[P9], p9.armour - 1) end
  end

  if not job and not pre and frame >= PRE_F and not t.dead then
    pre = true
    g.teleport(US, PRE_AT[1], PRE_AT[2], 166); g.set_boat(US, false); g.set_speed(US, 0)
    g.teleport(FOE, 131, 121, 154); g.set_boat(FOE, false); g.set_speed(FOE, 0)
  end

  if not job then
    if frame >= 60 and not t.dead and not tf.dead then
      g.teleport(US, 126, 125, 166); g.set_boat(US, false); g.set_speed(US, 0)
      g.teleport(FOE, 131, 121, 154); g.set_boat(FOE, false); g.set_speed(FOE, 0)
      g.set_stocks(US, { armour = 10, shells = 17, mines = 11, trees = 8 })
      g.set_stocks(FOE, { armour = 15, shells = 40, mines = 0, trees = 0 })
      local okp, ep = g.give_pill(US, pn[CARRIED])
      local okl, el = g.kill_lgm(US, nil, true)
      g.set_pill_speed(pn[P9], HOT)
      job = { f0 = frame, tick0 = g.tick(), out_f = nil, arm = 10, zero_f = nil,
              dmin = 1e9, dmax = 0 }
      g.log(string.format("TCX start f%d tick %d us=(126,125) foe=(131,121) give_pill=%s %s kill_lgm=%s %s",
        frame, job.tick0, tostring(okp), tostring(ep or ""), tostring(okl), tostring(el or "")))
    end
    return
  end

  local f = frame - job.f0
  if f <= WATCH then
    if f % 100 == 0 then g.set_stocks(FOE, { armour = 15, shells = 40 }) end
    local p7 = g.pill(pn[8])
    if p7 and p7.armour < 15 and p7.armour > 0 then g.set_pill_armour(pn[8], 15) end
    if f % 10 == 0 then
      local p9 = g.pill(pn[P9])
      if p9 and p9.speed and p9.speed > HOT then g.set_pill_speed(pn[P9], HOT) end
    end
    local d = dist9(t)
    if d > job.dmax then job.dmax = d end
    if not job.out_f and d > LEAVE_R then
      job.out_f = f
      g.log(string.format("TCX out of #9 fire f+%d tick %d at (%d,%d) d=%.1f armour %d",
        f, g.tick(), t.mx, t.my, d, t.armour))
    end
    if t.armour ~= job.arm then
      g.log(string.format("TCX armour %d -> %d f+%d tick %d at (%d,%d) d9=%.1f",
        job.arm, t.armour, f, g.tick(), t.mx, t.my, d))
      if t.armour == 0 and not job.zero_f then job.zero_f = f end
      job.arm = t.armour
    end
    if f % 50 == 0 then
      local p9 = g.pill(pn[P9])
      g.log(string.format("TCX f+%d tick %d us=(%d,%d) d9=%.1f arm=%d sh=%d pills=%d p9=%s",
        f, g.tick(), t.mx, t.my, d, t.armour, t.shells, t.pills or -1,
        p9 and string.format("o%d a%d", p9.owner, p9.armour) or "gone"))
    end
  end
  if (f >= WATCH or tick >= GATE_TICKS - 300) and not said_end then
    said_end = true
    local out = job.out_f and string.format("f+%d (%.1f s)", job.out_f, job.out_f / 50) or "never"
    local zero = job.zero_f and string.format("f+%d", job.zero_f) or "no"
    local left = job.out_f ~= nil and job.out_f <= LEAVE_LIMIT
    g.log(string.format("TCX result out=%s limit=%d dmax=%.1f armour0=%s", out, LEAVE_LIMIT, job.dmax, zero))
    if EXPECT_LEAVE() then
      verdict(left, string.format("out of #9 fire %s (limit %d) armour0=%s", out, LEAVE_LIMIT, zero))
    else
      verdict(not left, string.format("knob off: still in #9 fire at limit %d, out %s armour0=%s", LEAVE_LIMIT, out, zero))
    end
  end
end
