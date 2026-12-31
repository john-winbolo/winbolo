-- lgm_return_snipe_B -- lgm_return_snipe_A with the enemy tank driving south for 40 brain ticks, then turning east (a dodge).
-- See lgm_return_snipe_A for the arena, the measures and the verdict.
--
-- GATE: ticks=24000 bots=0 ai=yesfull gametype=open include=tests/scenario/lgm_return_snipe_A.scenario.lua

LRS_PLAN = "dodge"

-- Andrew, 2026-12-17: 3 of 8 is fine for the dodge. After the first shell,
-- his tank turns east and the lead point runs away as fast as we chase
-- (1,740-2,450 wu against an 1,824 wu longest shot), so jobs 1, 2, 7 and 8
-- cannot be won from those layouts.
LRS_NEED_KILLS = 3
