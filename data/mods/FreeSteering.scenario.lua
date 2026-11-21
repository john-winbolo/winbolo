-- =========================================================================
-- Free Steering — a mod that makes a tank drive exactly where it points.
--
-- In the stock game a tank drives along whichever of the 16 compass
-- directions is nearest the way it faces, so its path can run up to 11
-- degrees to one side of its gunsight. This mod turns on the rule that
-- makes it drive along its exact facing instead.
--
--   tank_free_steering  a tank drives along the exact way it faces, at
--                       every angle and every speed, so it goes where its
--                       gunsight points.
--
-- Each player's own game predicts its tank under the same rule, so there is
-- nothing to set per player. The computer players still plan their driving
-- along the 16 directions.
--
-- kind = "mod" and bound = false: it can be added to any round on any map,
-- and it leaves the win condition alone.
-- =========================================================================

scenario = {
  name = "Free Steering",
  description = "Tanks drive exactly where they point, rather than along the nearest of the 16 compass directions.",
  api = 1,
  author = "WinBolo",
  updated = "2026-11-22T00:00Z",
  kind = "mod",
  bound = false,

  callbacks = {
    on_setup = "Turns on the free steering rule.",
  },
}

-- Once, before the round's first tick. Rules go back to the stock table at
-- every round start, so this sets it again each round.
function on_setup()
  game.set_rule("tank_free_steering", 1)
end
