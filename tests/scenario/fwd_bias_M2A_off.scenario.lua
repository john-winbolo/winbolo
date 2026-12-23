-- fwd_bias_M2A_off -- knob OFF twin (cfg=BUILDER_FORWARD_BIAS=false) of fwd_bias_M2A.
-- See tests/scenario/fwd_bias/common.lua for the field, the scenes and the
-- measures. A measurement, not a check: skipped by the gate; run it with
-- --run-skipped (and several -seed values) beside its twin.
--
-- GATE: ticks=30000 bots=0 ai=yesfull gametype=open include=tests/scenario/fwd_bias/common.lua skip=measurement arena (BUILDER_FORWARD_BIAS A/B), not a check

FWD_SCENE = "M2A"
FWD_OFF = true
