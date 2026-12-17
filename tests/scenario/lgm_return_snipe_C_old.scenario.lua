-- lgm_return_snipe_C_old -- lgm_return_snipe_A with the parked tank (as _C) and the old kill-LGM aim (as _A_old).
-- See lgm_return_snipe_A for the arena, the measures and the verdict.
--
-- GATE: ticks=24000 bots=0 ai=yesfull gametype=open include=tests/scenario/lgm_return_snipe_A.scenario.lua

LRS_PLAN = "park"
LRS_WORK = { -3, -5 }     -- a longer walk home (see lgm_return_snipe_A)
LRS_TOKENS = "cfg=LGM_AIM_LEAD_AT_LAUNCH_SL=false;cfg=LGM_AIM_TERRAIN_SPEED=false;"
          .. "cfg=LGM_FIRE_RETURN_HOLD=false;cfg=LGM_OWNER_BY_IDNUM=false;"
          .. "cfg=LGM_AIM_RETURN_PURSUIT=false;cfg=LGM_KILL_FIRE_WU=144"
