-- g06_send_lock_freeze_off -- the knob off (C.TREPAIR_ON_ROUTE=false, the
-- MAST / KEEL rule): after the kill the road repair picks the rubble off the
-- tank's route and sends the builder in #3's fire, as at g06 hvm1211 bot2
-- t=7278. See g06_send_lock_freeze for the arena, the measures and the
-- verdict. PASS when at least one builder road trip goes off the tank's
-- route, with the old repair job (print2 TREPAIR_JOB ... during
-- capture_pill) and no TREPAIR_OFF_ROUTE refusal.
--
-- GATE: ticks=12000 bots=1 ai=yesfull gametype=open include=tests/scenario/g06_send_lock_freeze.scenario.lua
-- GATE: print2=TREPAIR_JOB\st=\d+\stile@\S+\stt=6\scost=\d+\sduring\scapture_pill
-- GATE: print2_not=TREPAIR_OFF_ROUTE

SLF_WANT = "old"
SLF_CFG = "TREPAIR_ON_ROUTE=false"
