-- lgm_return_snipe_C_blend -- lgm_return_snipe_C (the enemy tank parked) with HELM defaults
-- and LGM_AIM_PURSUIT_TURN_BLEND true: the pursuit lead blended with the
-- straight-line lead while his tank turns.
-- See lgm_return_snipe_A for the arena, the measures and the verdict.
--
-- GATE: ticks=24000 bots=0 ai=yesfull gametype=open include=tests/scenario/lgm_return_snipe_A.scenario.lua

LRS_PLAN = "park"
LRS_WORK = { -3, -5 }     -- a longer walk home (see lgm_return_snipe_A)

LRS_TOKENS = "cfg=LGM_AIM_PURSUIT_TURN_BLEND=true"
