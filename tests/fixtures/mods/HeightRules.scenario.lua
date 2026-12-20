-- =========================================================================
-- Height Rules — a mod that makes the height of the ground matter.
--
-- A map may give every square a ground height, in units of an eighth of a
-- wall. The stock game ignores it: a map with hills plays exactly as its
-- flat copy does. This mod turns on the three rules that read it.
--
--   height_slope_speed  the percent of its speed a tank or a builder loses
--                       for each unit the ground rises over the next
--                       square. It never drops below a quarter of its
--                       speed, and going downhill it gains half as much, up
--                       to a quarter more.
--   height_step_block   a step between two neighbouring squares of more
--                       than this many units is a wall to tanks and
--                       builders, from above and from below. The computer
--                       players plan round such steps.
--   height_sight        higher ground between a player and a square hides
--                       that square, and a player on high ground sees over
--                       buildings and pillboxes lower down. Each player's
--                       own game works this out for its own screen.
--
-- On a map with no heights none of the three changes anything.
--
-- kind = "mod" and bound = false: it can be added to any round on any map,
-- and it leaves the win condition alone.
-- =========================================================================

scenario = {
  name = "Height Rules",
  description = "Hills slow tanks and builders, cliffs block them, and high ground hides what is behind it. Does nothing on a flat map.",
  api = 1,
  author = "WinBolo",
  updated = "2026-11-20T00:00Z",
  kind = "mod",
  bound = false,

  settings = {
    -- A setting offers at most 100 values, so these stop short of what the
    -- rules themselves allow (100 and 255).
    { id = "slope", label = "Speed lost per unit of climb (%)", type = "int",
      min = 0, max = 50, step = 1, default = 10 },
    { id = "step", label = "Tallest step a tank can cross (8 = one wall, 0 = any)",
      type = "int", min = 0, max = 64, step = 1, default = 6 },
    { id = "sight", label = "Hills hide what is behind them", type = "bool",
      default = true },
  },

  callbacks = {
    on_setup = "Turns on the slope speed, blocked step and hill sight rules with the values set in the lobby.",
  },
}

-- Once, before the round's first tick. Rules go back to the stock table at
-- every round start, so this sets them again each round.
function on_setup()
  game.set_rule("height_slope_speed", game.setting("slope"))
  game.set_rule("height_step_block", game.setting("step"))
  game.set_rule("height_sight", game.setting("sight") and 1 or 0)
end
