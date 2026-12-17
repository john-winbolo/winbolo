-- pt2_dgshadow.lua — the degraded search shadow (log only, Nov 27).
--
-- On with env WINBOLO_PT2_DG_SHADOW=1 (init.lua). At each group start
-- (pilltake_v2.group_begin) the full search and each degraded search
-- (the PT2_DG_* knobs, constants.lua) run on a copy of the same inp, in
-- the same tick. A copy has its own job and cache (no doll store, no wall
-- memo), no slicer and its own callbacks (pt2_attack binds them fresh).
-- It reads terrain with util.ttype_peek, not the U.ttype change detector
-- (a tile the copy reads first would be a terrain change on another
-- tick), and env's own fields come back after it. So the played game does
-- not change. The shadow's time is left out of clock_us and
-- brain.lastThinkMs (init.lua).
--
-- stderr lines:
--   DGS  one per run: the run's best (v = the variant, "full" = the full
--        search on the copy)
--   DGR  the full search's safe standoff points per ring (keep_all), when
--        its best is a blocker take
--   DGP  the played group's best (pilltake_v2.job_done)
-- tools: D:/Development/pt2_prof_nov25/degraded/tools/dg_stats.py

local M = {}

local floor = math.floor

M.VARS = {
  { n = "full" },
  { n = "reuse", f = { dg_reuse = true } },
  { n = "local15", f = { dg_local_win = 15, dg_local_every = 8 }, own_local = true },
  { n = "wedge3", f = { dg_step = 3, dg_fine = true } },
  { n = "early", f = { dg_early = true } },
  { n = "rings3", rings3 = true },
  { n = "half2", f = { dg_step = 2, dg_stagger = true, dg_fine = true } },
  { n = "depth2", f = { dg_kcap = 2, dg_tries = 4 } },
  { n = "step2", f = { dg_step = 2 } },
  { n = "step3", f = { dg_step = 3 } },
}

local LOCAL = {}
M.n_skip, M.n_run = 0, 0

local function raw_us()
  local f = rawget(_G, "_dg_clock_raw")
  return f and f() or 0
end

local function err(s)
  local e = io and io.stderr
  if e then e:write(s, "\n") end
end

local function copy_inp(inp, v)
  local cp = {}
  for k, x in pairs(inp) do cp[k] = x end
  cp._dg_copy = true
  cp._v2_cache, cp.v2_pcache, cp._v2_pc_entry, cp._v2_pc_part = nil, nil, nil, nil
  cp._v2_pc_off = true
  -- the wall memo (PT2_WALL_MEMO) is shared module state: a hit is not
  -- counted as slicer work, so a copy that fills it moves the played
  -- run's yields. The copy runs with no memo (same answers).
  cp.wall_memo, cp._wm_t, cp._wm_goal = false, nil, nil
  cp.v2_slice, cp.v2_prof, cp._prof_head, cp.v2_zone_log, cp.v2_nozones = nil, nil, nil, nil, nil
  cp.ring_radii = {}
  for i, r in ipairs(inp.ring_radii or {}) do cp.ring_radii[i] = r end
  inp._dg_rebind(cp)
  if v then
    for k, x in pairs(v.f or {}) do cp[k] = x end
    if v.rings3 and #cp.ring_radii == 4 then table.remove(cp.ring_radii, 2) end
    if v.own_local then cp._dg_local = LOCAL end
  end
  return cp
end

-- a record's blocker kinds (rays that reach the tank and that blockers
-- cover to the bar, the ally cover, the built plan) and its margin
local function kinds_of(b)
  local mg, kinds, nk = nil, {}, 0
  for _, r in ipairs(b.rays or {}) do
    if r.hit == "tank" then
      -- the margin: a chain ray its link covers has no cover bar
      if not r.link_cover then
        local m = (r.cover or 0) - (r.bar or 0)
        if not mg or m < mg then mg = m end
      end
      if r.ok and (r.n_block or 0) > 0 and (r.cover or 0) >= (r.bar or 0) then
        for _, bk in ipairs(r.block or {}) do
          if not kinds[bk.kind] then kinds[bk.kind] = true; nk = nk + 1 end
        end
      end
    end
  end
  if b.ally_cover and not kinds.ally_pill then kinds.ally_pill = true; nk = nk + 1 end
  if b.plan and #b.plan > 0 and not kinds.built then kinds.built = true; nk = nk + 1 end
  return kinds, nk, mg
end

local function kinds_str(kinds)
  local l = {}
  for k in pairs(kinds) do l[#l + 1] = k end
  table.sort(l)
  return #l > 0 and table.concat(l, "+") or "-"
end

local function line(tag, head, v, us, res, extra)
  local b = res and res.best
  local nH = res and res.hostile and #res.hostile or 0
  if not b then
    return string.format("%s %s v=%s us=%d eff=0 blk=0 kinds=- none=1 nH=%d%s", tag, head, v, us, nH, extra or "")
  end
  local eff = b.safe and not b.why_unsafe and not res.no_chain
  local kinds, nk, mg = kinds_of(b)
  local A = res.A
  return string.format(
    "%s %s v=%s us=%d eff=%d blk=%d kinds=%s A=%s,%s deg=%s r=%s k=%d sc=%.2f nb=%d mg=%.2f ac=%d lw=%.1f ex=%.3f st=%.3f nT=%d nH=%d px=%d py=%d%s",
    tag, head, v, us, eff and 1 or 0, (eff and nk > 0) and 1 or 0, kinds_str(kinds),
    tostring(A and A.mx), tostring(A and A.my), tostring(b.deg), tostring(b.radius), b.kills or 0,
    b.score or 0, b.plan and #b.plan or 0, mg or 99, b.ally_cover and 1 or 0, b.leeway or -1,
    b.exposure or -1, b.shells_through or -1, b.T and #b.T or 0, nH, floor(b.px or 0), floor(b.py or 0),
    extra or "")
end

local function head_of(inp)
  local g = inp.A
  return string.format("p=%s t=%s src=%s g=%d,%d", tostring(inp._v2_pc_pn), tostring(inp._v2_pc_now),
    tostring(inp._v2_pc_src or "take"), g.mx, g.my)
end

-- runs of consecutive whole degrees (around 360) in a set
local function runs(set)
  local l = {}
  for d in pairs(set) do l[#l + 1] = d end
  if #l == 0 then return "" end
  table.sort(l)
  local out, lo, prev = {}, l[1], l[1]
  for i = 2, #l do
    if l[i] ~= prev + 1 then out[#out + 1] = { lo, prev }; lo = l[i] end
    prev = l[i]
  end
  out[#out + 1] = { lo, prev }
  if #out > 1 and out[1][1] == 0 and out[#out][2] == 359 then
    out[1][1] = out[#out][1] - 360
    out[#out] = nil
  end
  local s = {}
  for _, r in ipairs(out) do s[#s + 1] = r[1] .. "_" .. r[2] end
  return table.concat(s, ",")
end

-- DGR: the full search's safe points per ring, on the best's A
local function ring_runs(inp, V2, res, head)
  local goalA = inp.A
  local A = res.A or goalA
  local cp = copy_inp(inp, nil)
  cp.keep_all = true
  if A ~= goalA then
    cp.A = A
    if cp.set_A then cp.set_A(A) end
    if cp.chains_only_runs then cp.chains_only = true end
  end
  local t0 = raw_us()
  local ok, r = pcall(V2.evaluate, cp)
  local us = raw_us() - t0
  if not ok or not r or not r.all then return end
  local S, SB, rings = {}, {}, {}
  for _, x in ipairs(r.all) do
    if x.safe and x.radius and x.deg and not x.why_unsafe then
      local R = x.radius
      if not S[R] then S[R], SB[R] = {}, {}; rings[#rings + 1] = R end
      local d = floor(x.deg + 0.5) % 360
      S[R][d] = true
      local _, nk = kinds_of(x)
      if nk > 0 then SB[R][d] = true end
    end
  end
  table.sort(rings, function(a, b) return a > b end)
  local parts = {}
  for _, R in ipairs(rings) do
    parts[#parts + 1] = string.format("%s:S=%s:SB=%s", tostring(R), runs(S[R]), runs(SB[R]))
  end
  local b = res.best
  err(string.format("DGR %s us=%d A=%d,%d bdeg=%s br=%s nall=%d %s", head, us, A.mx, A.my,
    tostring(b and b.deg), tostring(b and b.radius), #r.all, table.concat(parts, " ")))
end

-- WINBOLO_PT2_DG_ONLY (test only): a comma list of the variants to run;
-- "none" runs no search (the copy only)
local ONLY = os and os.getenv and os.getenv("WINBOLO_PT2_DG_ONLY")
local ONLY_SET = nil
if ONLY and ONLY ~= "" then
  ONLY_SET = {}
  for w in ONLY:gmatch("[^,]+") do ONLY_SET[w] = true end
end

-- inp.env is shared with the copies, and the C evaluate writes into it
-- (env.omx, env.omy: the builder's origin). Keep its fields and put them
-- back after the shadow.
local function env_keep(env)
  local k = {}
  for x, v in pairs(env or {}) do k[x] = v end
  return k
end
local function env_back(env, k)
  if not env then return end
  local del = {}
  for x in pairs(env) do if k[x] == nil then del[#del + 1] = x end end
  for _, x in ipairs(del) do env[x] = nil end
  for x, v in pairs(k) do if env[x] ~= v then env[x] = v end end
end

local run_body
function M.run(inp, V2)
  if not inp._dg_rebind or not inp.A then M.n_skip = M.n_skip + 1; return end
  -- test only: WINBOLO_PT2_DG_AT=p:t0:t1 runs the shadow only for player p
  -- on ticks t0..t1 (finding which run changes the played game)
  local at = os and os.getenv and os.getenv("WINBOLO_PT2_DG_AT")
  if at then
    local ap, a0, a1 = at:match("^(%d+):(%d+):(%d+)$")
    local now = tonumber(inp._v2_pc_now) or -1
    if tostring(inp._v2_pc_pn) ~= ap or now < tonumber(a0) or now > tonumber(a1) then return end
  end
  local t0 = raw_us()
  local keep = (not (ONLY_SET and ONLY_SET.noenv)) and env_keep(inp.env)
  local watch
  if ONLY_SET and ONLY_SET.watch then
    watch = {}
    local function snap(name, t)
      if type(t) ~= "table" then return end
      watch[#watch + 1] = { name, t, env_keep(t) }
    end
    snap("inp", inp)
    snap("env", inp.env)
    for i, pl in ipairs(inp.pills or {}) do snap("pill" .. i, pl) end
    if inp._world and inp._world.pills then
      for id, pl in pairs(inp._world.pills) do snap("wpill" .. tostring(id), pl) end
    end
    for i, ch in ipairs(type(inp.chains) == "table" and inp.chains or {}) do
      snap("chain" .. i, ch)
      if type(ch) == "table" then for k, v in pairs(ch) do if type(v) == "table" then snap("chain" .. i .. "." .. tostring(k), v) end end end
    end
    for k, v in pairs(inp) do if type(v) == "table" and k ~= "env" and k ~= "pills" then snap("inp." .. tostring(k), v) end end
  end
  -- U.ttype and U.traw are change detectors (util.lua): a tile the copy
  -- reads first is a change the played game finds on another tick. The
  -- shadow reads terrain with the peek readers only (same values).
  local U = require("util")
  local o_tt, o_raw = U.ttype, U.traw
  local env = inp.env
  local o_ett = env and env.ttype
  if not (ONLY_SET and ONLY_SET.nopeek) then
    U.ttype = U.ttype_peek
    U.traw = function(mx, my) return get_terrain(mx, my) end
    if env and rawequal(o_ett, o_tt) then env.ttype = U.ttype_peek end
  end
  local ok_b, err_b = pcall(run_body, inp, V2)
  U.ttype, U.traw = o_tt, o_raw
  if env then env.ttype = o_ett end
  if not ok_b then error(err_b, 0) end
  if watch then
    for _, w in ipairs(watch) do
      local name, t, old = w[1], w[2], w[3]
      for k, v in pairs(t) do
        if old[k] ~= v then err(string.format("DGX %s changed %s.%s %s -> %s", head_of(inp), name, tostring(k), tostring(old[k]), tostring(v))) end
      end
      for k, v in pairs(old) do
        if t[k] == nil then err(string.format("DGX %s removed %s.%s", head_of(inp), name, tostring(k))) end
      end
    end
  end
  if keep then env_back(inp.env, keep) end
  local dt = raw_us() - t0
  _G._dg_hide_us = (_G._dg_hide_us or 0) + dt
  _G._dg_think_us = (_G._dg_think_us or 0) + dt
end

run_body = function(inp, V2)
  if ONLY_SET and ONLY_SET.none then
    local t0 = raw_us()
    copy_inp(inp, nil)
    if ONLY_SET.spin then while raw_us() - t0 < (ONLY_SET.spin300 and 300000 or 20000) do end end
    if ONLY_SET.junk then
      local j = {}
      for i = 1, 20000 do j[i] = { i, i + 1, tostring(i) } end
    end
    return
  end
  local lw, lc = V2.last_work, V2.last_cprof
  local head = head_of(inp)
  local full
  for _, v in ipairs(M.VARS) do
    if ONLY_SET and not ONLY_SET[v.n] then goto next_v end
    local cp = copy_inp(inp, v)
    if ONLY_SET and ONLY_SET.noscore then
      cp.score_fn = function() return 0 end
      cp.banned = function() return false end
    end
    if ONLY_SET and ONLY_SET.nochain then cp.chains = nil end
    if ONLY_SET and ONLY_SET.noxc then cp.extra_cover_walls = 0 end
    if ONLY_SET and ONLY_SET.nolgm then cp.lgm_ticks = function() return nil end end
    local t0 = raw_us()
    local ok, res = pcall((ONLY_SET and ONLY_SET.single) and V2.evaluate or V2.evaluate_group, cp)
    local us = raw_us() - t0
    if not ok then
      err(string.format("DGS %s v=%s err=%s", head, v.n, tostring(res):gsub("%s", "_")))
    else
      local fb = res.v2 and res.v2.stat and res.v2.stat.dg_fb
      err(line("DGS", head, v.n, us, res, fb and string.format(" fb=%d", fb) or ""))
      if v.n == "full" then full = res end
    end
    ::next_v::
  end
  if full and full.best then
    local b = full.best
    local _, nk = kinds_of(b)
    if b.safe and not b.why_unsafe and not full.no_chain and nk > 0 and not ONLY_SET then ring_runs(inp, V2, full, head) end
  end
  V2.last_work, V2.last_cprof = lw, lc
  M.n_run = M.n_run + 1
end

-- ── PT2_RING_SHADOW (Nov 29, ring study, log only) ─────────────────────
-- At the played group's end (pilltake_v2.job_done), when its best is on
-- an inner ring (radius below 7.1: the 7.0 and 6.6 rings), two copies of
-- the same inp run in this tick: a control with the played rings ("C")
-- and a shadow with only the rings above 7.1 ("S": 7.4, 7.2). The played
-- run started some ticks before (PT2_V2_SPLIT), so the verdict compares S
-- with C (the same tick); ctl=1 when C's best is the played best. One
-- PT2RS line per inner ring pick:
--   v=  S against C: NONE (S has no best), SAME_TIER (same safe, kills,
--       blocker tier and aim rule; dsc = S score - C score; why = the
--       first other key that differs), or WORSE_<field> / BETTER_<field>:
--       the first rank field that differs (safe, kills, bp_tier, aimnb)
--   band: the travel band (score units); out of it the keys after safe
--       and kills do not rank (PT2_QUICK_SIDE_FIRST), the score does
--   vp= S against the played best, the same way
--   us_c, us_s: the copies' time (C and Lua together), left out of clock_us
-- Per best (prefix p = played, c = control, s = shadow): r ring, d deg,
-- x y the standoff point (wu), s safe (and a chain if it needs one), k
-- kills, a aim beside a chain member, b blocker tier, w wall_far, n walls
-- and pills to build, sc score, u nudge steps (8 wu), A the best's pill A.
M.rs_n, M.rs_us = 0, 0
local RS_INNER = 7.1

local function rs_rec(res)
  local b = res and res.best
  if not b then return nil end
  local A = res.A
  return {
    eff = (b.safe and not b.why_unsafe and not res.no_chain) and true or false,
    k = b.kills or 0, a = b.aimnb and true or false, b = b.bp_tier or 0, w = b.wall_far or 0,
    r = b.radius, d = b.deg, x = floor(b.px or 0), y = floor(b.py or 0),
    n = b.plan and #b.plan or 0, sc = b.score or 0, u = floor((b.nudge_wu or 0) / 8 + 0.5),
    amx = A and A.mx, amy = A and A.my,
  }
end

local function rs_str(p, q)
  if not q then return string.format("%sr=none", p) end
  return string.format("%sr=%s %sd=%s %sx=%d %sy=%d %ss=%d %sk=%d %sa=%d %sb=%d %sw=%d %sn=%d %ssc=%.2f %su=%d %sA=%s,%s",
    p, tostring(q.r), p, tostring(q.d), p, q.x, p, q.y, p, q.eff and 1 or 0, p, q.k, p, q.a and 1 or 0,
    p, q.b, p, q.w, p, q.n, p, q.sc, p, q.u, p, tostring(q.amx), tostring(q.amy))
end

-- s against ref, in the M.better key order (safe, kills, blocker tier,
-- aim rule). Same on those: SAME_TIER, the score diff and why: the
-- first other key that differs (wall_far+ = S's walls farther, wall_far-
-- = nearer; then n walls), or "score".
local function rs_verdict(s, ref)
  if not s then return "NONE", nil, "-" end
  if not ref then return "REF_NONE", nil, "-" end
  if s.eff ~= ref.eff then return s.eff and "BETTER_safe" or "WORSE_safe", nil, "-" end
  if s.k ~= ref.k then return s.k > ref.k and "BETTER_kills" or "WORSE_kills", nil, "-" end
  if s.b ~= ref.b then return s.b < ref.b and "BETTER_bp_tier" or "WORSE_bp_tier", nil, "-" end
  if s.a ~= ref.a then return (not s.a) and "BETTER_aim" or "WORSE_aim", nil, "-" end
  local why = "score"
  if s.w ~= ref.w then why = s.w > ref.w and "wall_far+" or "wall_far-"
  elseif s.n ~= ref.n then why = s.n > ref.n and "walls+" or "walls-" end
  return "SAME_TIER", s.sc - ref.sc, why
end

local function rs_same(a, b)
  if not a or not b then return a == b end
  return a.r == b.r and a.d == b.d and a.x == b.x and a.y == b.y and a.amx == b.amx and a.amy == b.amy
end

-- the copy's group run with the given rings (nil: the played ones)
local function rs_group(inp, V2, keep_outer)
  local cp = copy_inp(inp, nil)
  if keep_outer then
    local rr = {}
    for _, r in ipairs(cp.ring_radii) do if r > RS_INNER then rr[#rr + 1] = r end end
    cp.ring_radii = rr
  end
  local t0 = raw_us()
  local ok, res = pcall(V2.evaluate_group, cp)
  return ok, res, raw_us() - t0
end

-- ── PT2_RING_DUMP (Nov 29, ring pictures, LOG ONLY, off) ──────────────
-- With PT2_RING_SHADOW: at each PT2RS line, the facts for a picture of
-- the case, on more copies of the same inp in the same tick (the peek
-- terrain readers, env kept, time left out of clock_us as above):
--   PT2RT  the bot's terrain bytes (get_terrain, raw: type | vis | mine)
--          on a 48 x 48 square window around the goal pill, row by row (hex)
--   PT2RP  each pill: square, health, owner, ally, hostile; PT2RK the
--          other tanks the shell test knows (env.ts_tanks) and our tank
--   PT2RA  per A of the group (the goal, then each hostile pill in range
--          of it), a keep_all evaluate on every ring with no chains-only
--          cut (so every point is in the result), then one PT2RD line per
--          ring point: st = F:<filter> (in_map, stay_in, standable,
--          banned), R:<reject why> (A_OUT_OF_RANGE, CANT, OUTGOING:<why>,
--          ...), or P (a planned record: safe, kills, chain, the pills
--          whose ray is not covered, the plan); for an OUTGOING:short
--          point the nudge walk (nudge_aim's steps, again here); for a
--          point within PT2_RING_DUMP_DEG of the played bearing (and the
--          bests) the 5 aims' shells (tank_shot: why, the last square)
--          and every pill ray (PT2RX: pill, hit, end, link, cover, bar,
--          blockers)
local RD_WIN = 24
local function rd_sq(sq) return string.format("%d.%d", sq % 256, floor(sq / 256)) end

local function rd_aims(cp, V2, A, px, py, extra)
  local SH = require("shadow")
  local env = cp.env
  local aims = (cp.aim_points == 9) and V2.AIMS9 or V2.AIMS
  local o = {}
  env.omx, env.omy = floor(px / 256), floor(py / 256)
  for ai, off in ipairs(aims) do
    local ok, why, ln = SH.tank_shot(env, px, py, A.mx * 256 + off[1], A.my * 256 + off[2], A.mx, A.my, extra, {})
    local last = ln and #ln > 0 and rd_sq(ln[#ln]) or "-"
    o[#o + 1] = string.format("%d:%s:%s", ai, ok and "ok" or tostring(why), last)
  end
  return table.concat(o, ",")
end

-- nudge_aim (pilltake_v2) step by step on a point with no clear aim: how
-- far it walked toward A and why it stopped
local function rd_nudge(cp, V2, ctx, A, px, py)
  local SH = require("shadow")
  local env = cp.env
  local aims = ctx.aims
  local acx, acy = A.mx * 256 + 128, A.my * 256 + 128
  local dx, dy = acx - px, acy - py
  local d = math.sqrt(dx * dx + dy * dy)
  if d < 1 then return "nwhy=d0" end
  env.omx, env.omy = floor(px / 256), floor(py / 256)
  local live = {}
  for ai, off in ipairs(aims) do
    local ok, why = SH.tank_shot(env, px, py, A.mx * 256 + off[1], A.my * 256 + off[2], A.mx, A.my, nil, {})
    if not ok and why == "short" then live[#live + 1] = ai end
  end
  if #live == 0 then return "nwhy=noshort0" end
  local tx, ty = A.mx * 256, A.my * 256
  local lx, ly, last_ok_step = px, py, 0
  for step = 1, cp.nudge_max_steps do
    local nw = step * cp.nudge_step_wu
    local frac = nw / d
    local nx, ny = floor(px + dx * frac + 0.5), floor(py + dy * frac + 0.5)
    local mx, my = floor(nx / 256), floor(ny / 256)
    if cp.in_map(mx, my) and cp.stay_in(mx, my) and cp.standable(mx, my) then
      env.omx, env.omy = mx, my
      lx, ly, last_ok_step = nx, ny, step
      local n, whys = 0, {}
      for i = 1, #live do
        local ai = live[i]
        local off = aims[ai]
        local ok, why = SH.tank_shot(env, nx, ny, tx + off[1], ty + off[2], A.mx, A.my, nil, {})
        if ok and V2._aim_wide and not V2._aim_wide(ctx, nx, ny, ai, nil) then ok, why = false, "narrow" end
        if ok then return string.format("nwhy=found nst=%d nx=%d ny=%d nai=%d", step, nx, ny, ai) end
        whys[#whys + 1] = tostring(why)
        if why == "short" then n = n + 1; live[n] = ai end
      end
      for k = n + 1, #live do live[k] = nil end
      if n == 0 then
        return string.format("nwhy=blocked nst=%d nx=%d ny=%d nlast=%s", step, nx, ny, table.concat(whys, "/"))
      end
    end
  end
  return string.format("nwhy=max nst=%d nx=%d ny=%d", last_ok_step, lx, ly)
end

local function rd_rays(tag, rec)
  for _, r in ipairs(rec.rays or {}) do
    local X = r.X
    local bl = {}
    for _, b in ipairs(r.block or {}) do bl[#bl + 1] = string.format("%s@%s:%s", tostring(b.kind), rd_sq(b.sq), tostring(b.shots)) end
    local sq = {}
    for _, s in ipairs(r.sq or {}) do sq[#sq + 1] = rd_sq(s) end
    err(string.format("PT2RX %s X=%s,%s hit=%s t=%s ex=%s ey=%s link=%s cover=%s front=%s bar=%s ok=%s lc=%s blk=%s sq=%s",
      tag, tostring(X and X.mx), tostring(X and X.my), tostring(r.hit), tostring(r.t), tostring(r.end_x), tostring(r.end_y),
      r.link and (r.link.mx .. "," .. r.link.my) or "-", tostring(r.cover), tostring(r.front), tostring(r.bar),
      tostring(r.ok), tostring(r.link_cover), #bl > 0 and table.concat(bl, ";") or "-", table.concat(sq, ";")))
  end
end

local function rd_rec_str(rec)
  local ch = {}
  for _, X in ipairs(rec.chain or {}) do ch[#ch + 1] = X.mx .. "." .. X.my end
  local un = {}
  for _, ui in ipairs(rec.uncovered or {}) do
    local r = rec.rays and rec.rays[ui]
    if r and r.X then un[#un + 1] = string.format("%d.%d:%s:%s/%s", r.X.mx, r.X.my, tostring(r.hit), tostring(r.cover), tostring(r.bar)) end
  end
  local pl = {}
  for _, q in ipairs(rec.plan or {}) do pl[#pl + 1] = string.format("%s@%d.%d", q.kind == "pill" and "p" or "w", q.mx, q.my) end
  return string.format("safe=%d wu=%s k=%d px=%d py=%d nud=%d ai=%s ch=%s un=%s pl=%s sc=%.2f bp=%s wf=%s aimnb=%s lee=%s",
    rec.safe and 1 or 0, tostring(rec.why_unsafe or "-"), rec.kills or 0, floor(rec.px or 0), floor(rec.py or 0),
    floor(rec.nudge_wu or 0), tostring(rec.aim_idx), #ch > 0 and table.concat(ch, ";") or "-",
    #un > 0 and table.concat(un, ";") or "-", #pl > 0 and table.concat(pl, ";") or "-", rec.score or -1,
    tostring(rec.bp_tier), tostring(rec.wall_far), tostring(rec.aimnb), tostring(rec.leeway))
end

local function rd_best(tag, head, cp, V2, b, A)
  if not b then return end
  local ex = {}
  for _, q in ipairs(b.plan or {}) do ex[q.my * 256 + q.mx] = q.shots end
  err(string.format("PT2RB %s %s A=%d,%d r=%s d=%s %s xc=%s aims=%s", head, tag, A.mx, A.my, tostring(b.radius), tostring(b.deg),
    rd_rec_str(b), (function()
      local l = {}
      for _, w in ipairs(b.extra_cover or {}) do l[#l + 1] = w.mx .. "." .. w.my end
      return #l > 0 and table.concat(l, ";") or "-"
    end)(), rd_aims(cp, V2, A, floor(b.px), floor(b.py), ex)))
  rd_rays(head .. " " .. tag, b)
end

local function rd_body(job, V2, rc, rsr, head)
  local C = require("constants")
  local inp = job.inp
  local goalA = job.goalA
  local env = inp.env
  -- terrain window
  local x0, y0 = goalA.mx - RD_WIN, goalA.my - RD_WIN
  for y = y0, y0 + 2 * RD_WIN - 1 do
    local row = {}
    for x = x0, x0 + 2 * RD_WIN - 1 do
      local v = (x >= 0 and x <= 255 and y >= 0 and y <= 255) and get_terrain(x, y) or 255
      row[#row + 1] = string.format("%02x", v % 256)
    end
    err(string.format("PT2RT %s x0=%d y=%d %s", head, x0, y, table.concat(row)))
  end
  for i, p in ipairs(inp.pills or {}) do
    local al = env.is_ally(p) and 1 or 0
    err(string.format("PT2RP %s i=%d id=%s mx=%s my=%s hp=%s owner=%s ally=%d", head, i, tostring(inp.ids and inp.ids[p]),
      tostring(p.mx), tostring(p.my), tostring(p.health), tostring(p.owner), al))
  end
  local tk = env.ts_tanks or {}
  local tl = {}
  for i = 1, #tk, 2 do tl[#tl + 1] = tk[i] .. "," .. tk[i + 1] end
  err(string.format("PT2RK %s me=%s,%s tanks=%s band=%s step=%s nudge=%s/%sx%s lane=%s far=%s", head, tostring(inp.tank_wx), tostring(inp.tank_wy),
    #tl > 0 and table.concat(tl, ";") or "-", tostring(inp.travel_band), tostring(inp.angle_step), tostring(inp.aim_nudge),
    tostring(inp.nudge_max_steps), tostring(inp.nudge_step_wu), tostring(inp.min_lane_brad), tostring(V2.far_on(inp))))
  -- the bests
  local pb = job.res and job.res.best
  local pA = (job.res and job.res.A) or goalA
  local played_deg = pb and pb.deg

  -- played, control and shadow bests: their own A, the copy's env
  local cp0 = copy_inp(inp, nil)
  rd_best("p", head, cp0, V2, pb, pA)
  if rsr and rsr.best then rd_best("s", head, cp0, V2, rsr.best, rsr.A or goalA) end
  -- per A
  local As = { goalA }
  local pr = inp.pill_range + inp.range_margin
  for _, p in ipairs((rc and rc.hostile) or {}) do
    local dx, dy = (p.mx - goalA.mx) * 256, (p.my - goalA.my) * 256
    if p ~= goalA and dx * dx + dy * dy <= pr * pr and not (inp.chain_skip and inp.chain_skip[p]) then As[#As + 1] = p end
  end
  local win = C.PT2_RING_DUMP_DEG or 60
  for _, A in ipairs(As) do
    local cp = copy_inp(inp, nil)
    cp.keep_all = true
    cp.chains_only = false
    cp.A = A
    if cp.set_A then cp.set_A(A) end
    local t0 = raw_us()
    local ok, r = pcall(V2.evaluate, cp)
    local us = raw_us() - t0
    if not ok or not r then
      err(string.format("PT2RA %s A=%d,%d err=%s", head, A.mx, A.my, tostring(r):gsub("%s", "_")))
    else
      local b = r.best
      err(string.format("PT2RA %s A=%d,%d goal=%d us=%d nall=%d best_r=%s best_d=%s best_k=%s best_safe=%s",
        head, A.mx, A.my, A == goalA and 1 or 0, us, r.all and #r.all or -1, tostring(b and b.radius), tostring(b and b.deg),
        tostring(b and b.kills), tostring(b and b.safe)))
      -- index the result by ring and degree
      local byk = {}
      local pcx, pcy = A.mx + 0.5, A.my + 0.5
      for _, x in ipairs(r.all or {}) do
        local R = x.radius
        if not R and x.cx then
          local dd = math.sqrt((x.cx - pcx) ^ 2 + (x.cy - pcy) ^ 2)
          local bestR, bd = nil, 1e9
          for _, rr in ipairs(cp.ring_radii) do if math.abs(rr - dd) < bd then bd, bestR = math.abs(rr - dd), rr end end
          R = bestR
        end
        local dg = floor((x.deg or -1) + 0.5)
        byk[tostring(R) .. ":" .. dg] = x
      end
      local ctx = V2._new_ctx(cp, A)
      local nsteps = floor(360 / cp.angle_step + 0.5)
      for _, R in ipairs(cp.ring_radii) do
        for s = 0, nsteps - 1 do
          local deg = s * cp.angle_step
          local cx = pcx + math.sin(math.rad(deg)) * R
          local cy = pcy - math.cos(math.rad(deg)) * R
          local mx, my = floor(cx), floor(cy)
          local px, py = floor(cx * 256), floor(cy * 256)
          local st
          local near = played_deg and (math.abs(((deg - played_deg) + 540) % 360 - 180) <= win)
          local x = byk[tostring(R) .. ":" .. deg]
          if cp.banned and cp.banned(deg) then st = "F:banned"
          elseif not cp.in_map(mx, my) then st = "F:in_map"
          elseif not cp.stay_in(mx, my) then st = "F:stay_in"
          elseif not cp.standable(mx, my) then st = "F:standable"
          elseif not x then st = "F:missing"
          elseif x.rejected then
            st = "R:" .. tostring(x.rejected)
            if x.rejected == "OUTGOING:short" or (near and tostring(x.rejected):match("^OUTGOING")) then
              st = st .. " " .. rd_nudge(cp, V2, ctx, A, px, py)
            end
          else
            st = "P " .. rd_rec_str(x)
          end
          local aims = ""
          if near and not st:match("^F:") then aims = " aims=" .. rd_aims(cp, V2, A, px, py, nil) end
          err(string.format("PT2RD %s A=%d,%d r=%s d=%d x=%d y=%d %s%s", head, A.mx, A.my, tostring(R), deg, px, py, st, aims))
          if near and x and not x.rejected then rd_rays(string.format("%s A=%d,%d r=%s d=%d", head, A.mx, A.my, tostring(R), deg), x) end
        end
      end
    end
  end
end

local function rs_body(job, V2, played)
  local inp = job.inp
  local lw, lc = V2.last_work, V2.last_cprof
  local okc, rc, us_c = rs_group(inp, V2, false)
  local oks, rsr, us_s = rs_group(inp, V2, true)
  V2.last_work, V2.last_cprof = lw, lc
  local g = job.goalA
  local head = string.format("t=%s p=%s src=%s g=%d,%d", tostring(inp._rs_now), tostring(inp._rs_pn),
    tostring(inp._rs_src or "take"), g.mx, g.my)
  if not okc or not oks then
    err(string.format("PT2RS %s err=%s", head, tostring(okc and rsr or rc):gsub("%s", "_")))
    return us_c, us_s
  end
  local c, s = rs_rec(rc), rs_rec(rsr)
  local v, dsc, why = rs_verdict(s, c)
  local vp, dscp = rs_verdict(s, played)
  err(string.format("PT2RS %s v=%s dsc=%s why=%s vp=%s dscp=%s ctl=%d band=%.2f us_c=%d us_s=%d nrings=%d %s %s %s",
    head, v, dsc and string.format("%.2f", dsc) or "-", why, vp, dscp and string.format("%.2f", dscp) or "-",
    rs_same(c, played) and 1 or 0, inp.travel_band or -1, us_c, us_s, #(inp.ring_radii or {}),
    rs_str("p", played), rs_str("c", c), rs_str("s", s)))
  -- PT2_RING_DUMP (log only): the picture facts of this case
  if require("constants").PT2_RING_DUMP then
    local okd, ed = pcall(rd_body, job, V2, rc, rsr, head)
    V2.last_work, V2.last_cprof = lw, lc
    if not okd then err(string.format("PT2RA %s err=%s", head, tostring(ed):gsub("%s", "_"))) end
  end
  return us_c, us_s
end

function M.ring_run(job, V2)
  local inp = job.inp
  local res = job.res
  local b = res and res.best
  if not (b and b.radius and b.radius < RS_INNER) then return end
  if not inp._dg_rebind or not job.goalA or not V2.far_on(inp) then M.n_skip = M.n_skip + 1; return end
  local t0 = raw_us()
  local played = rs_rec(res)
  -- the same guards as M.run: the peek terrain readers, env kept
  local keep = env_keep(inp.env)
  local U = require("util")
  local o_tt, o_raw = U.ttype, U.traw
  local env = inp.env
  local o_ett = env and env.ttype
  U.ttype = U.ttype_peek
  U.traw = function(mx, my) return get_terrain(mx, my) end
  if env and rawequal(o_ett, o_tt) then env.ttype = U.ttype_peek end
  -- inp.A is the goal pill here (group_step puts it back)
  local ok_b, err_b = pcall(rs_body, job, V2, played)
  U.ttype, U.traw = o_tt, o_raw
  if env then env.ttype = o_ett end
  env_back(inp.env, keep)
  if not ok_b then err("PT2RS err=" .. tostring(err_b):gsub("%s", "_")) end
  local dt = raw_us() - t0
  M.rs_n, M.rs_us = M.rs_n + 1, M.rs_us + dt
  _G._dg_hide_us = (_G._dg_hide_us or 0) + dt
  _G._dg_think_us = (_G._dg_think_us or 0) + dt
end

-- ── PT2_ONE_RING_WALK_SHADOW (Nov 29, one ring + inward walk, log only) ──
-- At every played group's end (pilltake_v2.job_done, far rings on) two
-- copies of the same inp run in this tick: a control with today's rings
-- ("c") and the walk (one_ring_walk on, "w"). One PT2OW line per run:
--   v=  w against c: SAME_POINT (same ring, deg, point and pill A),
--       SAME_TIER (same safe, kills, blocker tier and aim rule; dsc = w
--       score - c score; why as PT2RS), WORSE_<field> / BETTER_<field>
--       (the first rank field that differs), NONE (w has no best, c has),
--       BOTH_NONE, REF_NONE (c has none, w has: flag)
--   ctl=1: c's best is the played best
--   need: the largest kill need of the copies' runs (orw_need)
--   runs: evaluates per copy (the group's start pills)
--   pc, pw: points scored (all rings); rc, rw: per ring (7.4/7.2/7.0/6.6)
--   us_c, us_w: the copies' time (C and Lua together), left out of clock_us
-- Per best the PT2RS fields (prefix c, w; see rs_str).
M.ow_n, M.ow_us = 0, 0

local function ow_group(inp, V2, walk)
  local cp = copy_inp(inp, nil)
  cp.one_ring_walk = walk and true or nil
  cp._orw_count, cp._orw_acc = true, {}
  local t0 = raw_us()
  local ok, res = pcall(V2.evaluate_group, cp)
  return ok, res, raw_us() - t0, cp._orw_acc
end

local function ow_rn(acc, nr)
  local l, tot = {}, 0
  for i = 1, nr do
    local n = acc[i] or 0
    l[i] = tostring(n)
    tot = tot + n
  end
  return table.concat(l, "/"), tot
end

local function ow_body(job, V2, played)
  local inp = job.inp
  local lw, lc = V2.last_work, V2.last_cprof
  local okc, rc, us_c, ac = ow_group(inp, V2, false)
  local okw, rw, us_w, aw = ow_group(inp, V2, true)
  V2.last_work, V2.last_cprof = lw, lc
  local g = job.goalA
  local head = string.format("t=%s p=%s src=%s g=%d,%d", tostring(inp._rs_now), tostring(inp._rs_pn),
    tostring(inp._rs_src or "take"), g.mx, g.my)
  if not okc or not okw then
    err(string.format("PT2OW %s err=%s", head, tostring(okc and rw or rc):gsub("%s", "_")))
    return
  end
  local c, w = rs_rec(rc), rs_rec(rw)
  local v, dsc, why
  if not c and not w then v, why = "BOTH_NONE", "-"
  elseif rs_same(c, w) then v, dsc, why = "SAME_POINT", 0, "-"
  else v, dsc, why = rs_verdict(w, c) end
  local nr = #(inp.ring_radii or {})
  local rcs, pc = ow_rn(ac, nr)
  local rws, pw = ow_rn(aw, nr)
  err(string.format("PT2OW %s v=%s dsc=%s why=%s ctl=%d need=%s runs=%d/%d pc=%d pw=%d rc=%s rw=%s us_c=%d us_w=%d band=%.2f %s %s",
    head, v, dsc and string.format("%.2f", dsc) or "-", why, rs_same(c, played) and 1 or 0,
    tostring(aw.need or ac.need or "-"), ac.runs or 0, aw.runs or 0, pc, pw, rcs, rws, us_c, us_w,
    inp.travel_band or -1, rs_str("c", c), rs_str("w", w)))
end

function M.ow_run(job, V2)
  local inp = job.inp
  if not inp._dg_rebind or not job.goalA or not V2.far_on(inp) then M.n_skip = M.n_skip + 1; return end
  local t0 = raw_us()
  local played = rs_rec(job.res)
  -- the same guards as M.run: the peek terrain readers, env kept
  local keep = env_keep(inp.env)
  local U = require("util")
  local o_tt, o_raw = U.ttype, U.traw
  local env = inp.env
  local o_ett = env and env.ttype
  U.ttype = U.ttype_peek
  U.traw = function(mx, my) return get_terrain(mx, my) end
  if env and rawequal(o_ett, o_tt) then env.ttype = U.ttype_peek end
  local ok_b, err_b = pcall(ow_body, job, V2, played)
  U.ttype, U.traw = o_tt, o_raw
  if env then env.ttype = o_ett end
  env_back(inp.env, keep)
  if not ok_b then err("PT2OW err=" .. tostring(err_b):gsub("%s", "_")) end
  local dt = raw_us() - t0
  M.ow_n, M.ow_us = M.ow_n + 1, M.ow_us + dt
  _G._dg_hide_us = (_G._dg_hide_us or 0) + dt
  _G._dg_think_us = (_G._dg_think_us or 0) + dt
end

function M.played(job, V2)
  local inp = job.inp
  if not inp or not job.goalA or not inp._dg_rebind then return end
  local g = job.goalA
  local head = string.format("p=%s t=%s src=%s g=%d,%d", tostring(inp._v2_pc_pn), tostring(inp._v2_pc_now),
    tostring(inp._v2_pc_src or "take"), g.mx, g.my)
  local t0 = raw_us()
  err(line("DGP", head, "played", 0, job.res, ""))
  local dt = raw_us() - t0
  _G._dg_hide_us = (_G._dg_hide_us or 0) + dt
  _G._dg_think_us = (_G._dg_think_us or 0) + dt
end

-- PT2_RANK_DUMP (pt2_rankdump, log only) uses the same copy and guards
M.copy_inp, M.env_keep, M.env_back, M.raw_us = copy_inp, env_keep, env_back, raw_us

return M
