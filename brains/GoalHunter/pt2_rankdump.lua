-- pt2_rankdump.lua — the pill take v2 rank dump (PT2_RANK_DUMP, log only).
--
-- On with env WINBOLO_PT2_RANK_DUMP=1 in a -brain-debug game (init.lua).
-- At each finished v2 plan (pilltake_v2 job_done) the goal pill's search
-- runs again on a keep_all copy of the plan's inp (pt2_dgshadow.copy_inp:
-- own job and cache, no wall memo, no slicer, own callbacks), with the
-- same terrain peek and env guards as the shadows. Its time is left out of
-- clock_us. So the played game does not change.
--
-- print2 lines (t = the plan's tick):
--   PT2_RANK_HEAD   the plan: inputs of M.better, the played best, the
--                   copy's best (same=1: the copy agrees)
--   PT2_RANK_PT     the first TOP points by M.better order
--   PT2_RANK_SEC    per 30 degree sector: counts and the best point
--   PT2_RANK_WEST   the best safe kills >= 1 point on the west side (deg
--                   210-330) and the first M.better key between it and the
--                   played best (pilltake_v2.better_key; chk=ok: the key's
--                   answer agrees with M.better)
--   PT2_RANK_WREJ   the west side's rejects (reason counts), unsafe points
--                   (why_unsafe counts) and kills 0 points
--   PT2_RANK_TRAVEL what the travel score of the best and of the best west
--                   point is made of: the Dijkstra cost from the tank to the
--                   standoff square (score_fn's square), the scan spot's
--                   _hd_cost, the non-green price, n_built * build_cost,
--                   and the plain Dijkstra cost to the hold point, the plan
--                   squares and the pill (for comparison only)
-- A point: deg R so=(cx,cy) sq=(mx,my) safe k sc (score) base (score_fn)
-- dij est hd green pen nb (n_built) sn (start_now) blk lee tmin (tier_min)
-- inb (in_band) bpt (bp_tier) wfar (wall_far) aimnb uns (why_unsafe) plan.

local M = {}

local print2 = require("print2")
local floor = math.floor

M.TOP = 12
M.WEST_LO, M.WEST_HI = 210, 330

local function why_str(w)
  if w == nil then return "-" end
  if type(w) == "table" then
    local l = {}
    for k, v in pairs(w) do l[#l + 1] = tostring(k) .. ":" .. tostring(v) end
    table.sort(l)
    return (table.concat(l, ","):gsub("%s", "_"))
  end
  return (tostring(w):gsub("%s", "_"))
end

local function b01(v) if v == nil then return "-" end return v and "1" or "0" end
local function num(v, f) if v == nil then return "-" end return string.format(f or "%.1f", v) end

local function plan_str(r)
  local p = {}
  for _, s in ipairs(r.plan or {}) do
    p[#p + 1] = string.format("(%d,%d)%s", s.mx, s.my, s.kind == "pill" and "P" or "W")
  end
  return #p > 0 and table.concat(p, "") or "-"
end

local function parts_of(cp, r)
  if not (cp.score_parts and r.deg and r.mx) then return {} end
  local ok, p = pcall(cp.score_parts, r.deg, r.mx, r.my, r.cx, r.cy)
  return ok and p or {}
end

local function rec_str(cp, r)
  local p = parts_of(cp, r)
  return string.format(
    "deg=%.1f R=%.2f so=(%.2f,%.2f) sq=(%d,%d) safe=%s k=%d sc=%s base=%s dij=%s est=%s hd=%s sw=%s green=%s pen=%s"
    .. " nb=%s sn=%s blk=%s lee=%s tmin=%s inb=%s bpt=%s wfar=%s aimnb=%s uns=%s unsr=%s plan=%s soi=%s mi=%s",
    r.deg or -1, r.radius or 0, r.cx or 0, r.cy or 0, r.mx or -1, r.my or -1, b01(r.safe), r.kills or 0,
    num(r.score), num(r.base), num(p.dij), num(p.est), num(p.hd), num(p.sw, "%.0f"), b01(p.green), num(p.pen, "%.0f"),
    tostring(r.n_built or "-"), b01(r.start_now), tostring(r.blk or "-"), tostring(r.leeway or "-"),
    num(r.tier_min), b01(r.in_band), tostring(r.bp_tier or "-"), tostring(r.wall_far or "-"),
    b01(r.aimnb), why_str(r.why_unsafe), b01(r.unsearched), plan_str(r),
    -- INF_STANDOFF_GRID: the point's square on the standoff grid and the
    -- main grid (the rank's so_inf key reads the first)
    r.px and rawget(_G, "cpf_standoff_influence_at")
      and tostring(cpf_standoff_influence_at(floor(r.px / 256), floor(r.py / 256))) or "-",
    r.px and tostring(cpf_influence_at(floor(r.px / 256), floor(r.py / 256))) or "-")
end

local function is_west(r)
  return r.deg and r.deg >= M.WEST_LO and r.deg <= M.WEST_HI
end

local function body(job, V2, DG)
  local inp = job.inp
  local A = job.goalA
  local t = tostring(inp._rs_now)
  local played = job.res and job.res.best
  local cp = DG.copy_inp(inp, nil)
  cp.keep_all = true
  cp.A = A
  if cp.set_A then cp.set_A(A) end
  local lw, lc = V2.last_work, V2.last_cprof
  local t0 = DG.raw_us()
  local ok, r = pcall(V2.evaluate, cp)
  local us = DG.raw_us() - t0
  V2.last_work, V2.last_cprof = lw, lc
  if not ok or not r or not r.all then
    print2(string.format("PT2_RANK_HEAD t=%s A=(%d,%d) err=%s", t, A.mx, A.my, why_str(ok and "no_all" or r)))
    return
  end
  local cap, band = inp.leeway_min, inp.travel_band
  local pec, swb = inp.prefer_existing_cover, inp.start_while_building
  local far = V2.far_on and V2.far_on(inp) or false
  local qf = r.qsf_floor
  local function fl(x) return qf and x and qf[V2.qsf_key(x)] or nil end
  local function better(a, b) return V2.better(a, b, cap, band, pec, swb, false, far, inp, fl(a)) end
  local function key(a, b)
    local w, k = V2.better_key(a, b, cap, band, pec, swb, false, far, inp, fl(a))
    local real = better(a, b)
    return w, k, (real == w) and "ok" or "MISMATCH"
  end
  local recs, rejs = {}, {}
  for _, x in ipairs(r.all) do
    if x.rejected ~= nil then rejs[#rejs + 1] = x else recs[#recs + 1] = x end
  end
  -- the copy's best and the played best
  local cb = r.best
  local function same(a, b)
    return a and b and a.deg == b.deg and a.radius == b.radius and a.cx == b.cx and a.cy == b.cy
  end
  local win = played
  for _, x in ipairs(recs) do if same(x, played) then win = x; break end end
  if win and played and win ~= played and not win.hold then win.hold = played.hold end
  local tk = inp._rk_tank or {}
  print2(string.format(
    "PT2_RANK_HEAD t=%s p=%s A=(%d,%d) tank_sq=(%s,%s) boat=%s nall=%d nrec=%d nrej=%d band=%s cap=%s pec=%s swb=%s far=%s"
    .. " qsf=%s mirror=%s reuse=%s floor=%s bc=%s prev=(%s,%s) tank_w=(%s,%s) played=%s/%s/%s copy=%s/%s/%s same=%d us=%d",
    t, tostring(inp._rs_pn), A.mx, A.my, tostring(tk[1]), tostring(tk[2]), tostring(tk[3]), #r.all, #recs, #rejs,
    tostring(band), tostring(cap), b01(pec), b01(swb), b01(far), b01(inp.quick_side_first), b01(inp.mirror_tie),
    b01(inp.reuse_blockers), num(fl(win)), tostring(inp.build_cost), tostring(inp.prev_px), tostring(inp.prev_py),
    tostring(inp.tank_wx), tostring(inp.tank_wy),
    num(played and played.deg), num(played and played.radius, "%.2f"), num(played and played.score),
    num(cb and cb.deg), num(cb and cb.radius, "%.2f"), num(cb and cb.score), same(cb, played) and 1 or 0, us))
  -- M.better order (a mixed ring list may not be a strict order: then by
  -- safe, kills, score)
  local ord = {}
  for i, x in ipairs(recs) do ord[i] = x end
  local sok = pcall(table.sort, ord, better)
  if not sok then
    for i, x in ipairs(recs) do ord[i] = x end
    table.sort(ord, function(a, b)
      if a.safe ~= b.safe then return a.safe and true or false end
      if a.kills ~= b.kills then return (a.kills or 0) > (b.kills or 0) end
      return (a.score or 0) < (b.score or 0)
    end)
  end
  for i = 1, math.min(M.TOP, #ord) do
    print2(string.format("PT2_RANK_PT t=%s i=%d ord=%s %s", t, i, sok and "better" or "skscore", rec_str(cp, ord[i])))
  end
  -- per 30 degree sector
  local sec = {}
  for _, x in ipairs(recs) do
    local s = floor(((x.deg or 0) % 360) / 30)
    local e = sec[s] or { n = 0, safe = 0, sk = 0, rej = 0 }
    sec[s] = e
    e.n = e.n + 1
    if x.safe then e.safe = e.safe + 1 end
    if x.safe and (x.kills or 0) >= 1 then e.sk = e.sk + 1 end
    if not e.best or better(x, e.best) then e.best = x end
  end
  for _, x in ipairs(rejs) do
    local s = floor(((x.deg or 0) % 360) / 30)
    local e = sec[s] or { n = 0, safe = 0, sk = 0, rej = 0 }
    sec[s] = e
    e.rej = e.rej + 1
  end
  for s = 0, 11 do
    local e = sec[s]
    if e then
      print2(string.format("PT2_RANK_SEC t=%s sec=%03d-%03d n=%d safe=%d sk1=%d rej=%d best: %s", t, s * 30, s * 30 + 29,
        e.n, e.safe, e.sk, e.rej, e.best and rec_str(cp, e.best) or "-"))
    end
  end
  -- the best safe kills >= 1 west point against the played best
  local wb = nil
  for _, x in ipairs(recs) do
    if is_west(x) and x.safe and (x.kills or 0) >= 1 and (not wb or better(x, wb)) then wb = x end
  end
  if wb and win then
    local w1, k1, c1 = key(win, wb)
    local w2, k2, c2 = key(wb, win)
    print2(string.format("PT2_RANK_WEST t=%s winner_vs_west: key=%s winner_wins=%s chk=%s | west_vs_winner: key=%s west_wins=%s chk=%s | west: %s",
      t, k1, b01(w1), c1, k2, b01(w2), c2, rec_str(cp, wb)))
  else
    print2(string.format("PT2_RANK_WEST t=%s none (no safe kills>=1 point at deg %d-%d)", t, M.WEST_LO, M.WEST_HI))
  end
  -- the west side's rejects, unsafe points and kills 0 points
  local rc, uc, k0, nw, ex = {}, {}, 0, 0, {}
  for _, x in ipairs(rejs) do
    if is_west(x) then
      local w = why_str(x.rejected)
      rc[w] = (rc[w] or 0) + 1
      if #ex < 6 then ex[#ex + 1] = string.format("rej@%.0f/(%.2f,%.2f):%s", x.deg, x.cx or 0, x.cy or 0, w) end
    end
  end
  for _, x in ipairs(recs) do
    if is_west(x) then
      nw = nw + 1
      if not x.safe then
        local w = why_str(x.why_unsafe)
        uc[w] = (uc[w] or 0) + 1
        if #ex < 12 then ex[#ex + 1] = string.format("uns@%.0f/R%.2f:%s", x.deg, x.radius or 0, w) end
      elseif (x.kills or 0) < 1 then
        k0 = k0 + 1
      end
    end
  end
  local function cnt(t2)
    local l = {}
    for k, v in pairs(t2) do l[#l + 1] = k .. "=" .. v end
    table.sort(l)
    return #l > 0 and table.concat(l, " ") or "-"
  end
  print2(string.format("PT2_RANK_WREJ t=%s west_recs=%d rejects{%s} unsafe{%s} safe_kills0=%d ex=%s",
    t, nw, cnt(rc), cnt(uc), k0, #ex > 0 and table.concat(ex, " ") or "-"))
  -- what the travel score is made of
  local function travel(tag, x)
    if not x then return end
    local p = parts_of(cp, x)
    local dj = cp.dij_at
    local h = x.hold
    local hold = h and dj and string.format("(%.2f,%.2f):%s", h.fx, h.fy, num(dj(floor(h.fx), floor(h.fy)))) or "-"
    local pl = {}
    for _, s in ipairs(x.plan or {}) do
      pl[#pl + 1] = string.format("(%d,%d):%s", s.mx, s.my, dj and num(dj(s.mx, s.my)) or "-")
    end
    print2(string.format(
      "PT2_RANK_TRAVEL t=%s %s deg=%.1f sq=(%d,%d) score=%s = base %s + n_built %s * bc %s | base = dij %s%s + hd %s%s"
      .. " | dij_hold=%s dij_plan=%s dij_pill=%s",
      t, tag, x.deg or -1, x.mx or -1, x.my or -1, num(x.score), num(x.base), tostring(x.n_built), tostring(inp.build_cost),
      num(p.dij), p.est and (" (off map: est " .. num(p.est) .. ")") or "", num(p.hd),
      p.pen and (" (non-green: " .. num(p.pen, "%.0f") .. ")") or "", hold,
      #pl > 0 and table.concat(pl, " ") or "-", dj and num(dj(A.mx, A.my)) or "-"))
  end
  travel("winner", win)
  travel("west", wb)
end

function M.run(job, V2)
  local inp = job.inp
  if not inp or not job.goalA or not inp._dg_rebind then return end
  local DG = require("pt2_dgshadow")
  local t0 = DG.raw_us()
  -- the same guards as the shadows: the peek terrain readers, env kept
  local keep = DG.env_keep(inp.env)
  local U = require("util")
  local o_tt, o_raw = U.ttype, U.traw
  local env = inp.env
  local o_ett = env and env.ttype
  U.ttype = U.ttype_peek
  U.traw = function(mx, my) return get_terrain(mx, my) end
  if env and rawequal(o_ett, o_tt) then env.ttype = U.ttype_peek end
  local ok_b, err_b = pcall(body, job, V2, DG)
  U.ttype, U.traw = o_tt, o_raw
  if env then env.ttype = o_ett end
  DG.env_back(inp.env, keep)
  if not ok_b then print2("PT2_RANK_HEAD err=" .. tostring(err_b):gsub("%s", "_")) end
  local dt = DG.raw_us() - t0
  _G._dg_hide_us = (_G._dg_hide_us or 0) + dt
  _G._dg_think_us = (_G._dg_think_us or 0) + dt
end

return M
