/*
 * The skin and Tile Detail choices the game and the standalone Log Viewer
 * both read out of WinBolo.json (gfx_prefs.c).
 *
 *   run_gfx_prefs_skin_and_tile_detail
 *       a skin id and a Tile Detail written under [SETTINGS] the way the
 *       game saves them read back after a reload; a missing key reads as
 *       the built-in assets and Classic; an id longer than the caller's
 *       buffer is cut and terminated; and a Tile Detail out of range, or
 *       no number at all, reads as Classic.
 */

#include <stdio.h>
#include <string.h>

#include "gfx_prefs.h"
#include "gfx_settings.h"
#include "common/prefs.h"
#include "test_harness.h"

int run_gfx_prefs_skin_and_tile_detail(void) {
    char jsonPath[1024];
    char corrupt[1100];
    char id[64];
    char shortId[8];

    /* The parse alone. */
    UT_ASSERT(gfxPrefsParseTileDetail(NULL) == GFX_TILE_DETAIL_CLASSIC);
    UT_ASSERT(gfxPrefsParseTileDetail("") == GFX_TILE_DETAIL_CLASSIC);
    UT_ASSERT(gfxPrefsParseTileDetail("0") == GFX_TILE_DETAIL_CLASSIC);
    UT_ASSERT(gfxPrefsParseTileDetail("1") == GFX_TILE_DETAIL_MATCH_ZOOM);
    UT_ASSERT(gfxPrefsParseTileDetail("2") == GFX_TILE_DETAIL_HIGH);
    UT_ASSERT(gfxPrefsParseTileDetail("3") == GFX_TILE_DETAIL_CLASSIC);
    UT_ASSERT(gfxPrefsParseTileDetail("-1") == GFX_TILE_DETAIL_CLASSIC);
    UT_ASSERT(gfxPrefsParseTileDetail("High") == GFX_TILE_DETAIL_CLASSIC);

    UT_ASSERT(utScratchPath(jsonPath, sizeof(jsonPath), "gfx_prefs.json"));
    snprintf(corrupt, sizeof(corrupt), "%s.corrupt", jsonPath);
    remove(jsonPath);
    remove(corrupt);

    /* Nothing saved: the built-in assets and Classic. */
    prefsInit(jsonPath);
    strcpy(id, "stale");
    gfxPrefsReadSkinId(id, sizeof(id));
    UT_ASSERT_MSG(id[0] == '\0', "skin id with no key is '%s'", id);
    gfxSetTileDetail(GFX_TILE_DETAIL_HIGH);
    gfxPrefsReadTileDetail();
    UT_ASSERT(gfxGetTileDetail() == GFX_TILE_DETAIL_CLASSIC);

    /* Saved the way gamefront.c saves them, then read after a reload. */
    UT_ASSERT(prefsSetString(GFX_PREFS_SECTION, GFX_PREFS_SKIN_KEY,
                             "builtin:miniature"));
    UT_ASSERT(prefsSetString(GFX_PREFS_SECTION, GFX_PREFS_TILE_DETAIL_KEY,
                             "2"));
    prefsShutdown();
    prefsInit(jsonPath);
    gfxPrefsReadSkinId(id, sizeof(id));
    UT_ASSERT_MSG(strcmp(id, "builtin:miniature") == 0,
                  "skin id after a reload is '%s'", id);
    gfxPrefsReadTileDetail();
    UT_ASSERT(gfxGetTileDetail() == GFX_TILE_DETAIL_HIGH);

    /* A buffer too short for the id gets as much as fits. */
    memset(shortId, 'x', sizeof(shortId));
    gfxPrefsReadSkinId(shortId, sizeof(shortId));
    UT_ASSERT_MSG(strcmp(shortId, "builtin") == 0,
                  "cut skin id is '%s'", shortId);

    /* A value out of range falls back. */
    UT_ASSERT(prefsSetString(GFX_PREFS_SECTION, GFX_PREFS_TILE_DETAIL_KEY,
                             "7"));
    gfxPrefsReadTileDetail();
    UT_ASSERT(gfxGetTileDetail() == GFX_TILE_DETAIL_CLASSIC);

    prefsShutdown();
    gfxSettingsResetDefaults();
    remove(jsonPath);
    remove(corrupt);
    return 0;
}
