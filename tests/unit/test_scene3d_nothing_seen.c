/*
 * Tests for scene3dViewInputNothingSeen() in
 * src/gui/sdl3/scene3d/scene3d_view_input.h: the game's 3D view is drawn
 * black, not as an empty sky, while the player's memory of the map holds no
 * square yet (scene3d_view_snapshot.c).
 */

#include <string.h>

#include "test_harness.h"
#include "scene3d/scene3d_view_input.h"

int run_scene3d_view_nothing_seen(void) {
    static OverviewMap om;

    /* No map at all is not "nothing seen": that view is left as it was. */
    UT_ASSERT(!scene3dViewInputNothingSeen(NULL));

    /* A memory just reset, before the client's first tick. */
    memset(&om, 0, sizeof(om));
    UT_ASSERT(scene3dViewInputNothingSeen(&om));

    /* One square seen is enough to draw the world. */
    om.seenCount = 1;
    UT_ASSERT(!scene3dViewInputNothingSeen(&om));

    /* The whole map seeded at once, as a game without fog has it. */
    om.seenCount = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
    UT_ASSERT(!scene3dViewInputNothingSeen(&om));
    return 0;
}
