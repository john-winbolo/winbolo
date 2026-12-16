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
 *
 *   run_gfx_prefs_skin_path
 *       the game saves where the loaded skin's files are, and the
 *       standalone Log Viewer opens a skin from that path when it cannot
 *       find the skin by its id, as with a Steam Workshop skin. The path
 *       is read back only for the skin it was saved for, is kept while
 *       that skin is chosen and does not load, and is cleared when the
 *       built-in assets are chosen.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx_prefs.h"
#include "gfx_settings.h"
#include "skin_source.h"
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
                             "builtin:example"));
    UT_ASSERT(prefsSetString(GFX_PREFS_SECTION, GFX_PREFS_TILE_DETAIL_KEY,
                             "2"));
    prefsShutdown();
    prefsInit(jsonPath);
    gfxPrefsReadSkinId(id, sizeof(id));
    UT_ASSERT_MSG(strcmp(id, "builtin:example") == 0,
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

#ifndef WB_SKINS_FIXTURE_DIR
#define WB_SKINS_FIXTURE_DIR "tests/fixtures/skins"
#endif

/* An id no scan location holds, in the form a Workshop skin's id has. */
#define PATH_SKIN_ID   "workshop:424242"
#define OTHER_SKIN_ID  "workshop:171717"

static int checkSkinPath(const char *jsonPath, const char *fixture) {
    char path[SKIN_PATH_MAX];
    char shortPath[4];

    prefsInit(jsonPath);

    /* Nothing saved yet. */
    strcpy(path, "stale");
    UT_ASSERT(!gfxPrefsReadSkinPath(PATH_SKIN_ID, path, sizeof(path)));
    UT_ASSERT_MSG(path[0] == '\0', "path with none saved is '%s'", path);

    /* The id alone does not resolve: this is what the viewer sees for a
       Workshop skin. */
    UT_ASSERT(!skinSetActive(PATH_SKIN_ID));
    UT_ASSERT(!skinGetActivePath(path, sizeof(path)));
    UT_ASSERT(path[0] == '\0');

    /* A skin chosen that did not load saves nothing. */
    gfxPrefsWriteSkinPath();
    UT_ASSERT(!gfxPrefsReadSkinPath(PATH_SKIN_ID, path, sizeof(path)));

    /* Opened from a path, it is the loaded skin under that id. */
    UT_ASSERT_MSG(skinSetActiveFromPath(PATH_SKIN_ID, fixture),
                  "skinSetActiveFromPath('%s') failed", fixture);
    UT_ASSERT(strcmp(skinGetActive(), PATH_SKIN_ID) == 0);
    UT_ASSERT(strcmp(skinGetRequested(), PATH_SKIN_ID) == 0);
    UT_ASSERT(skinGetActiveSource() != NULL);
    UT_ASSERT(skinGetActivePath(path, sizeof(path)));
    UT_ASSERT_MSG(strcmp(path, fixture) == 0, "loaded path is '%s'", path);
    UT_ASSERT(!skinGetActivePath(shortPath, sizeof(shortPath)));
    UT_ASSERT(shortPath[0] == '\0');

    /* The game saves it; it reads back after a reload, for that id only. */
    gfxPrefsWriteSkinPath();
    prefsShutdown();
    prefsInit(jsonPath);
    UT_ASSERT(gfxPrefsReadSkinPath(PATH_SKIN_ID, path, sizeof(path)));
    UT_ASSERT_MSG(strcmp(path, fixture) == 0, "saved path is '%s'", path);
    UT_ASSERT(!gfxPrefsReadSkinPath(OTHER_SKIN_ID, path, sizeof(path)));
    UT_ASSERT(path[0] == '\0');
    UT_ASSERT(!gfxPrefsReadSkinPath("", path, sizeof(path)));
    UT_ASSERT(!gfxPrefsReadSkinPath(NULL, path, sizeof(path)));
    UT_ASSERT(!gfxPrefsReadSkinPath(PATH_SKIN_ID, shortPath,
                                    sizeof(shortPath)));
    UT_ASSERT(shortPath[0] == '\0');

    /* What the viewer does: the id fails, the saved path opens. */
    UT_ASSERT(!skinSetActive(PATH_SKIN_ID));
    UT_ASSERT(gfxPrefsReadSkinPath(PATH_SKIN_ID, path, sizeof(path)));
    UT_ASSERT(skinSetActiveFromPath(PATH_SKIN_ID, path));
    UT_ASSERT(strcmp(skinGetActive(), PATH_SKIN_ID) == 0);

    /* The same skin chosen but not loaded keeps the saved path. */
    UT_ASSERT(!skinSetActive(PATH_SKIN_ID));
    gfxPrefsWriteSkinPath();
    UT_ASSERT(gfxPrefsReadSkinPath(PATH_SKIN_ID, path, sizeof(path)));

    /* A path that does not open: the built-in assets, the id still chosen. */
    UT_ASSERT(!skinSetActiveFromPath(PATH_SKIN_ID, "no_such_skin_here"));
    UT_ASSERT(skinGetActive()[0] == '\0');
    UT_ASSERT(skinGetActiveSource() == NULL);
    UT_ASSERT(strcmp(skinGetRequested(), PATH_SKIN_ID) == 0);
    UT_ASSERT(!skinSetActiveFromPath(PATH_SKIN_ID, ""));
    UT_ASSERT(!skinSetActiveFromPath(PATH_SKIN_ID, NULL));
    UT_ASSERT(!skinSetActiveFromPath("", fixture));
    UT_ASSERT(skinGetRequested()[0] == '\0');

    /* The built-in assets chosen clears what was saved. */
    UT_ASSERT(skinSetActive(""));
    gfxPrefsWriteSkinPath();
    UT_ASSERT(!gfxPrefsReadSkinPath(PATH_SKIN_ID, path, sizeof(path)));
    return 0;
}

int run_gfx_prefs_skin_path(void) {
    const char *dir = getenv("WB_SKINS_FIXTURE_DIR");
    char jsonPath[1024];
    char corrupt[1100];
    char fixture[512];
    int rc;

    if (dir == NULL || dir[0] == '\0') dir = WB_SKINS_FIXTURE_DIR;
    snprintf(fixture, sizeof(fixture), "%s/basic", dir);

    UT_ASSERT(utScratchPath(jsonPath, sizeof(jsonPath),
                            "gfx_prefs_skin_path.json"));
    snprintf(corrupt, sizeof(corrupt), "%s.corrupt", jsonPath);
    remove(jsonPath);
    remove(corrupt);

    rc = checkSkinPath(jsonPath, fixture);

    /* The registry and the document are global: leave both as found. */
    skinSetActive("");
    prefsShutdown();
    remove(jsonPath);
    remove(corrupt);
    return rc;
}
