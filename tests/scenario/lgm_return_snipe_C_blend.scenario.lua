-- lgm_return_snipe_C_blend -- lgm_return_snipe_C (the enemy tank parked) with HELM defaults
-- and LGM_AIM_PURSUIT_TURN_BLEND true: the pursuit lead blended with the
-- straight-line lead while his tank turns.
-- See lgm_return_snipe_A for the arena, the measures and the verdict.
--
-- GATE: ticks=24000 bots=0 ai=yesfull gametype=open include=tests/scenario/lgm_return_snipe_A.scenario.lua

LRS_PLAN = "park"
LRS_WORK = { -3, -5 }     -- a longer walk home (see lgm_return_snipe_A)

LRS_TOKENS = "cfg=LGM_AIM_PURSUIT_TURN_BLEND=true"

-- 2026-12-18: 4 of 8 for this longer walk. The "far" mark in
-- lgm_return_snipe_A fits A's 47-tick walk, not this 81-tick one. From
-- layouts 1, 7 and 8 the lead point is past our longest reach (1,824 wu
-- burst + 140 wu fire check) from the first tick we can measure his walk,
-- so only jobs 2, 4, 5 and 6 can be won. The arena is deterministic:
-- seeds 42, 7 and 1234 give the same result.
LRS_NEED_KILLS = 4
