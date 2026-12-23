-- lgm_return_snipe_C_old -- lgm_return_snipe_A with the parked tank (as _C) and the old kill-LGM aim (as _A_old).
-- See lgm_return_snipe_A for the arena, the measures and the verdict.
--
-- GATE: ticks=24000 bots=0 ai=yesfull gametype=open include=tests/scenario/lgm_return_snipe_A.scenario.lua
-- GATE: expect=fail the old aim lands short of a man walking home (146-219 wu on jobs 2, 4 and 5)

LRS_PLAN = "park"
LRS_WORK = { -3, -5 }     -- a longer walk home (see lgm_return_snipe_A)
LRS_TOKENS = "cfg=LGM_AIM_LEAD_AT_LAUNCH_SL=false;cfg=LGM_AIM_TERRAIN_SPEED=false;"
          .. "cfg=LGM_FIRE_RETURN_HOLD=false;cfg=LGM_OWNER_BY_IDNUM=false;"
          .. "cfg=LGM_AIM_RETURN_PURSUIT=false;cfg=LGM_KILL_FIRE_WU=144"

-- 2026-12-18: 4 of 8 for this longer walk. The "far" mark in
-- lgm_return_snipe_A fits A's 47-tick walk, not this 81-tick one. From
-- layouts 1, 7 and 8 the lead point is past our longest reach (1,824 wu
-- burst + 140 wu fire check) from the first tick we can measure his walk,
-- so only jobs 2, 4, 5 and 6 can be won. The arena is deterministic:
-- seeds 42, 7 and 1234 give the same result.
LRS_NEED_KILLS = 4
