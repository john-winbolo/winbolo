-- take_cover_safer_pick_old -- take_cover_safer_pick with
-- TAKE_COVER_NEED_SAFER_PICK off (its MAST value): the old take_cover bids.
-- See take_cover_safer_pick for the arena and the measures. The gate wants
-- the old bid to appear: a take_cover bid with margin <= 0 that is not a
-- hold. The verdict wants the tank still in #9's fire at LEAVE_LIMIT: the
-- old bid holds it on a square beside #9 (Dec 9: take_cover (126,127) from
-- t=97 to t=397, out at f+441).
--
-- GATE: ticks=9000 bots=0 ai=yesfull gametype=open include=tests/scenario/take_cover_safer_pick.scenario.lua
-- GATE: print2=TAKE_COVER\st=\d+\sat=\S+\spick=\S+\strig=(haul|panic_no_build|bad_ground)\scost=\d+\shere=\S+\sbest=\S+\smargin=(-|0\.0\s)
-- GATE: print2_not=TAKE_COVER_REJECT\st=\d+\sreason=no_gain

-- All three take_cover knobs at their MAST values (Dec 9: the path-danger
-- weight and the out-of-range rule came after this twin).
TC_TOKENS = "cfg=TAKE_COVER_NEED_SAFER_PICK=false;cfg=TAKE_COVER_PATH_DANGER_W=false;"
         .. "cfg=TAKE_COVER_OUT_OF_RANGE=false"
TC_EXPECT_LEAVE = false
