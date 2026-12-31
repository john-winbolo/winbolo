-- duel_sidemiss with TANK_COMBAT_AIM_KEY_DELAY off: the old engage aim,
-- which takes the gun of the snapshot as the gun a shot leaves with. With
-- the keys 5 brain ticks late the two tanks keep missing each other, left
-- then right (2026-12-18: 48 % hits, 61 % of the misses swap sides).
--
-- GATE: ticks=12000 bots=0 gametype=open ai=yesfull include=tests/scenario/duel_sidemiss.scenario.lua
-- GATE: expect=fail the old aim, kept to show the bug; repaid by TANK_COMBAT_AIM_KEY_DELAY

DUEL_TOKENS = "cfg=TEST_KEY_DELAY_THINKS=4;cfg=TANK_COMBAT_AIM_KEY_DELAY=false"
