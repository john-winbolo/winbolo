-- lgm_return_snipe_A_blend -- lgm_return_snipe_A (the enemy tank driving south) with HELM defaults
-- and LGM_AIM_PURSUIT_TURN_BLEND true: the pursuit lead blended with the
-- straight-line lead while his tank turns.
-- See lgm_return_snipe_A for the arena, the measures and the verdict.
--
-- GATE: ticks=24000 bots=0 ai=yesfull gametype=open include=tests/scenario/lgm_return_snipe_A.scenario.lua

LRS_PLAN = "south"

LRS_TOKENS = "cfg=LGM_AIM_PURSUIT_TURN_BLEND=true"
