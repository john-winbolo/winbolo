-- lgm_return_snipe_C_nopursuit -- lgm_return_snipe_C (the enemy tank parked) with HELM defaults
-- but LGM_AIM_RETURN_PURSUIT false: the linear lead for a man walking home.
-- See lgm_return_snipe_A for the arena, the measures and the verdict.
--
-- GATE: ticks=24000 bots=0 ai=yesfull gametype=open include=tests/scenario/lgm_return_snipe_A.scenario.lua

LRS_PLAN = "park"
LRS_WORK = { -3, -5 }     -- as lgm_return_snipe_C
LRS_TOKENS = "cfg=LGM_AIM_RETURN_PURSUIT=false"
