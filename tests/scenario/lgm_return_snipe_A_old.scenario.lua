-- lgm_return_snipe_A_old -- lgm_return_snipe_A with the old kill-LGM aim: LGM_AIM_LEAD_AT_LAUNCH_SL, LGM_AIM_TERRAIN_SPEED,
-- LGM_FIRE_RETURN_HOLD, LGM_OWNER_BY_IDNUM and LGM_AIM_RETURN_PURSUIT false,
-- LGM_KILL_FIRE_WU 144 (their MAST values).
-- See lgm_return_snipe_A for the arena, the measures and the verdict.
--
-- GATE: ticks=24000 bots=0 ai=yesfull gametype=open include=tests/scenario/lgm_return_snipe_A.scenario.lua
-- GATE: expect=fail the old aim misses one of the seven jobs lgm_return_snipe_A wins

LRS_PLAN = "south"
LRS_TOKENS = "cfg=LGM_AIM_LEAD_AT_LAUNCH_SL=false;cfg=LGM_AIM_TERRAIN_SPEED=false;"
          .. "cfg=LGM_FIRE_RETURN_HOLD=false;cfg=LGM_OWNER_BY_IDNUM=false;"
          .. "cfg=LGM_AIM_RETURN_PURSUIT=false;cfg=LGM_KILL_FIRE_WU=144"
