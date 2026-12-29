#include "server_sim.h"
#include "server_sim_internal.h"
#include "bases.h"
#include "bolo_map.h"
#include "pillbox.h"
#include "shells.h"
#include "tank.h"
#include "test_harness.h"

static int check_shot(GameSim *sim, WORLD x, WORLD y, TURNTYPE angle, BYTE range) {
  BYTE mx, my, px, py;
  int sightX, sightY;
  tank *tk = &sim->tanks[0];

  tankSetGunsightLength(tk, range);
  tankGetGunsightAt(sim, tk, x, y, angle, &mx, &my, &px, &py);
  /* The returned position is the top left of the 17 by 17 crosshair. */
  sightX = mx * 16 + px + 8;
  sightY = my * 16 + py + 8;

  shellsAddItem(sim, &sim->shs, x, y, angle, range / 2.0f, 0, NEUTRAL, DMG_NO_PILL, FALSE);
  UT_ASSERT(sim->shs != NULL);
  /* Stop after the last collision check, before expiry removes the shell. */
  int ticks = sim->shs->length;
  for (int i = 0; i < ticks; i++) {
    shellsUpdate(sim, NULL, 0, NULL, &sim->ss);
  }
  shells shot = sim->shs;
  UT_ASSERT(shot != NULL && !shot->shellDead && shot->length == 0);
  UT_ASSERT_MSG(sightX == shot->x / 16 && sightY == shot->y / 16,
                "from (%u,%u) angle %.3f range %u: sight pixel (%d,%d), shell at (%u,%u)",
                x, y, angle, range, sightX, sightY, shot->x, shot->y);
  shellsDestroy(&sim->shs);
  return 0;
}

int run_gunsight_endpoint(void) {
  ServerSim *server = ut_make_running_sim("Gunner");
  int rc = 0;
  UT_ASSERT(server != NULL);
  GameSim *sim = &server->sim;
  UT_CHECK(sim->tanks[0] != NULL);
  tankSetDestroyed(&sim->tanks[0], FALSE);
  basesSetNumBases(&sim->bs, 0);
  pillsSetNumPills(&sim->pb, 0);
  for (int y = 39; y <= 55; y++) {
    for (int x = 32; x <= 48; x++) {
      mapSetPos(sim, &sim->mp, x, y, GRASS, FALSE, FALSE);
    }
  }

  /* These NNE shots land one world unit apart. The first ends at x = 11007
   * in square (42,40), the second at x = 11008 in square (43,40). */
  UT_CHECK(check_shot(sim, 10311, 12178, BRADIANS_NNEAST, 14) == 0);
  UT_CHECK(check_shot(sim, 10312, 12178, BRADIANS_NNEAST, 14) == 0);
  for (int range = GUNSIGHT_MIN; range <= GUNSIGHT_MAX; range++) {
    for (int angle = 0; angle < 256; angle++) {
      UT_CHECK(check_shot(sim, 10311, 12178, (TURNTYPE)angle, (BYTE)range) == 0);
    }
  }

  /* A fractional heading and range with different rules. This shot lands
   * on the left edge of square 45. The classic launch offset falls short. */
  sim->rules.shell_start_add = 2;
  sim->rules.shell_speed = 27;
  sim->rules.shell_life = 7;
  UT_CHECK(check_shot(sim, 10303, 12178, 56.125f, 13) == 0);
done:
  serverSimDestroy(server);
  return rc;
}
