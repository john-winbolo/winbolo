/*
 * SkinSource directory/zip parity (src/gui/sdl3/skin_source.c).
 *
 * A skin is a directory or a zip, and every asset reader resolves names the
 * same way whichever it is. This test opens the committed directory fixture,
 * zips it twice with skinSourceZipDirectory — once flat, once under a
 * wrapping top-level folder, the shape a 1.x .wsf has — and asserts all three
 * sources answer the same relative names with the same bytes: skin.ini parses
 * to the same SkinInfo, the 2.x sounds/ wav and the 1.x flat wav both
 * resolve, and a sprite reads back byte-for-byte. The wrapped zip passing
 * proves the single common top-level folder is stripped from the index.
 *
 * It then writes a second, one-file skin whose ini names no
 * RecommendedFilter, because the value that means "the author did not say"
 * is not the zero a SkinInfo starts life as.
 *
 * No .wsf or .zip is committed: the archives are built in the working
 * directory and removed at the end.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "skin_source.h"
#include "test_harness.h"

/* The hostile-archive check writes entry names skinSourceZipDirectory never
 * would, so it drives minizip's writer itself; the 3d/ round trip reads the
 * names an archive holds with its reader. */
#include "unzip.h"
#include "zip.h"

#ifndef WB_SKINS_FIXTURE_DIR
#define WB_SKINS_FIXTURE_DIR "tests/fixtures/skins"
#endif

#define FLAT_ZIP    "skin_flat_test.zip"
#define WRAPPED_ZIP "skin_wrapped_test.zip"

/* Scratch skin the WorkshopId round trip builds and then removes, as a
 * directory and as the archive made from it. The two ids differ so the
 * second write cannot pass on the first one's value, and so do the two
 * publisher ids written beside them. The third id is written with no
 * publisher, which has to leave the publisher already recorded alone. */
#define WORKSHOP_DIR         "skin_workshop_test_dir"
#define WORKSHOP_ZIP         "skin_workshop_test.wsf"
#define WORKSHOP_ID_DIR      1234567890ULL
#define WORKSHOP_ID_ZIP      9876543210ULL
#define WORKSHOP_ID_REPUB    1357924680ULL
#define WORKSHOP_AUTHOR_DIR  76561197960287930ULL
#define WORKSHOP_AUTHOR_ZIP  76561198012345678ULL

/* An id no skin on disk can carry: skinSetActive scans the machine's real
 * prefpath and base-path skins folders, which are not assumed to be empty. */
#define MISSING_ID  "user:__wb_missing_skin__"

/* Scratch skin the absent-key check writes and then removes: a skin.ini that
 * names no RecommendedFilter, which the committed fixture does. */
#define NOKEY_DIR   "skin_nokey_test_dir"

/* The hostile archive, the directory it is extracted into, and the file its
 * escaping entries try to write one level above that directory. The scratch
 * directory sits inside a parent of its own so "../<name>" from inside it
 * lands somewhere this test owns and can check, not in the working
 * directory itself. */
#define HOSTILE_ZIP          "skin_hostile_test.wsf"
#define HOSTILE_PARENT       "skin_hostile_test_parent"
#define HOSTILE_DIR          HOSTILE_PARENT "/scratch"
#define HOSTILE_ESCAPE_NAME  "skin_hostile_escaped.txt"
#define HOSTILE_ESCAPE       HOSTILE_PARENT "/" HOSTILE_ESCAPE_NAME

static void removeSkinDir(const char *dir);

/* Every source must agree with the directory fixture's skin.ini. */
static int checkIni(const SkinInfo *info, const char *label) {
    UT_ASSERT_MSG(strcmp(info->name, "Basic Test Skin") == 0,
                  "%s: Name is '%s'", label, info->name);
    UT_ASSERT_MSG(strcmp(info->author, "WinBolo Tests") == 0,
                  "%s: Author is '%s'", label, info->author);
    UT_ASSERT_MSG(strcmp(info->notes, "Fixture for test_skin_source") == 0,
                  "%s: Notes is '%s'", label, info->notes);
    UT_ASSERT_MSG(info->maxPixelDensity == 2,
                  "%s: MaxPixelDensity is %d", label, info->maxPixelDensity);
    UT_ASSERT_MSG(info->inGameRotate == 0,
                  "%s: InGameRotate is %d", label, info->inGameRotate);
    UT_ASSERT_MSG(info->recommendedFilter == SKIN_FILTER_PIXELART,
                  "%s: RecommendedFilter is %d", label,
                  info->recommendedFilter);
    UT_ASSERT_MSG(info->workshopId == 0,
                  "%s: WorkshopId is not zero", label);
    return 0;
}

/* A head read has to hand back a prefix of the full read: the first bytes
   when the file is longer than asked for, and every byte when it is not.
   The density scan reads sheet headers this way, so a zip source must not
   need the whole entry inflated to answer. */
static int checkHead(SkinSource *src, const char *label,
                     const unsigned char *refPng, size_t refLen) {
    unsigned char head[16];
    unsigned char *whole;
    size_t got = 0;

    UT_ASSERT_MSG(refLen > sizeof(head),
                  "%s: fixture PNG is %d bytes, too short for the head check",
                  label, (int)refLen);

    if (!skinSourceReadHead(src, "tank_self_00.png", head, sizeof(head), &got)) {
        UT_FAIL("%s: head read of tank_self_00.png failed", label);
    }
    UT_ASSERT_MSG(got == sizeof(head),
                  "%s: head read returned %d bytes, asked for %d",
                  label, (int)got, (int)sizeof(head));
    UT_ASSERT_MSG(memcmp(head, refPng, sizeof(head)) == 0,
                  "%s: head read differs from the start of the full read",
                  label);

    /* Asking for more than the file holds gets the whole file and no more. */
    whole = (unsigned char *)SDL_malloc(refLen + 64);
    if (whole == NULL) {
        UT_FAIL("%s: out of memory", label);
    }
    if (!skinSourceReadHead(src, "tank_self_00.png", whole, refLen + 64, &got)) {
        SDL_free(whole);
        UT_FAIL("%s: oversized head read of tank_self_00.png failed", label);
    }
    if (got != refLen || memcmp(whole, refPng, refLen) != 0) {
        SDL_free(whole);
        UT_FAIL("%s: oversized head read gave %d bytes, full read gave %d, "
                "or the bytes differ", label, (int)got, (int)refLen);
    }
    SDL_free(whole);

    if (skinSourceReadHead(src, "not_in_this_skin.png", head, sizeof(head), &got)) {
        UT_FAIL("%s: head read of a name that isn't there succeeded", label);
    }
    return 0;
}

/* Open an archive and match it against the directory source's answers. */
static int checkArchive(const char *zipPath, const char *label,
                        const unsigned char *refPng, size_t refLen) {
    SkinSource *src;
    SkinInfo info;
    void *png = NULL;
    size_t pngLen = 0;
    int rc;

    src = skinSourceOpen(zipPath);
    UT_ASSERT_MSG(src != NULL, "%s: skinSourceOpen('%s') failed",
                  label, zipPath);

    skinSourceReadIni(src, &info);
    rc = checkIni(&info, label);
    if (rc != 0) {
        skinSourceClose(src);
        return rc;
    }

    if (!skinSourceExists(src, "tank_self_00.png") ||
        !skinSourceExists(src, "grass.png") ||
        !skinSourceExists(src, "sounds/hit_tank_far.wav") ||
        !skinSourceExists(src, "bubbles.wav")) {
        skinSourceClose(src);
        UT_FAIL("%s: an expected name is missing from the index", label);
    }

    if (!skinSourceRead(src, "tank_self_00.png", &png, &pngLen)) {
        skinSourceClose(src);
        UT_FAIL("%s: reading tank_self_00.png failed", label);
    }
    if (pngLen != refLen ||
        memcmp(png, refPng, refLen) != 0) {
        SDL_free(png);
        skinSourceClose(src);
        UT_FAIL("%s: tank_self_00.png differs from the directory read "
                "(%d vs %d bytes)", label, (int)pngLen, (int)refLen);
    }
    if (((const unsigned char *)png)[pngLen] != '\0') {
        SDL_free(png);
        skinSourceClose(src);
        UT_FAIL("%s: read buffer is not NUL-terminated at [len]", label);
    }
    SDL_free(png);

    rc = checkHead(src, label, refPng, refLen);
    skinSourceClose(src);
    return rc;
}

static int checkSkinSources(const char *fixture) {
    SkinSource *dirSrc;
    SkinInfo info;
    void *png = NULL;
    size_t pngLen = 0;
    int rc;

    dirSrc = skinSourceOpen(fixture);
    if (dirSrc == NULL) {
        UT_FAIL("fixture missing or unreadable: %s", fixture);
    }

    skinSourceReadIni(dirSrc, &info);
    rc = checkIni(&info, "directory");
    if (rc != 0) {
        skinSourceClose(dirSrc);
        return rc;
    }

    if (!skinSourceExists(dirSrc, "tank_self_00.png") ||
        !skinSourceExists(dirSrc, "sounds/hit_tank_far.wav") ||
        !skinSourceExists(dirSrc, "bubbles.wav")) {
        skinSourceClose(dirSrc);
        UT_FAIL("directory: an expected name is missing from the index");
    }
    if (skinSourceExists(dirSrc, "not_in_this_skin.png")) {
        skinSourceClose(dirSrc);
        UT_FAIL("directory: a name that isn't there resolved");
    }

    if (!skinSourceRead(dirSrc, "tank_self_00.png", &png, &pngLen)) {
        skinSourceClose(dirSrc);
        UT_FAIL("directory: reading tank_self_00.png failed");
    }
    if (pngLen == 0) {
        SDL_free(png);
        skinSourceClose(dirSrc);
        UT_FAIL("directory: tank_self_00.png read as empty");
    }
    /* SDL_LoadFile's contract, which the zip arm has to match. */
    if (((const unsigned char *)png)[pngLen] != '\0') {
        SDL_free(png);
        skinSourceClose(dirSrc);
        UT_FAIL("directory: read buffer is not NUL-terminated at [len]");
    }

    rc = checkHead(dirSrc, "directory", (const unsigned char *)png, pngLen);
    if (rc != 0) {
        SDL_free(png);
        skinSourceClose(dirSrc);
        return rc;
    }

    /* The ini is parsed once and cached, so a second read is the same
       answer out of the cache rather than a fresh parse. */
    {
        SkinInfo again;
        skinSourceReadIni(dirSrc, &again);
        if (memcmp(&again, &info, sizeof(info)) != 0) {
            SDL_free(png);
            skinSourceClose(dirSrc);
            UT_FAIL("directory: a second skinSourceReadIni disagrees with the first");
        }
    }
    skinSourceClose(dirSrc);

    if (!skinSourceZipDirectory(fixture, FLAT_ZIP, NULL)) {
        SDL_free(png);
        UT_FAIL("skinSourceZipDirectory('%s', '%s', NULL) failed",
                fixture, FLAT_ZIP);
    }
    if (!skinSourceZipDirectory(fixture, WRAPPED_ZIP, "basic")) {
        SDL_free(png);
        UT_FAIL("skinSourceZipDirectory('%s', '%s', \"basic\") failed",
                fixture, WRAPPED_ZIP);
    }

    rc = checkArchive(FLAT_ZIP, "flat zip",
                      (const unsigned char *)png, pngLen);
    if (rc == 0) {
        rc = checkArchive(WRAPPED_ZIP, "wrapped zip",
                          (const unsigned char *)png, pngLen);
    }

    SDL_free(png);
    return rc;
}

/* SKIN_FILTER_NEAREST is 0, so a SkinInfo that has only been zeroed reads as
 * a recommendation of Nearest — a filter the author never asked for. A skin
 * whose ini does not mention the key, and a read with no source at all, both
 * have to come back SKIN_FILTER_NONE instead. */
static int checkNoRecommendedFilter(void) {
    static const char ini[] = "[Skin]\nName=No Filter Key\nMaxPixelDensity=1\n";
    char path[512];
    SkinSource *src;
    SkinInfo info;

    skinSourceReadIni(NULL, &info);
    UT_ASSERT_MSG(info.recommendedFilter == SKIN_FILTER_NONE,
                  "no source: RecommendedFilter is %d, want %d",
                  info.recommendedFilter, SKIN_FILTER_NONE);

    if (!SDL_CreateDirectory(NOKEY_DIR)) {
        UT_FAIL("SDL_CreateDirectory('%s') failed", NOKEY_DIR);
    }
    snprintf(path, sizeof(path), "%s/skin.ini", NOKEY_DIR);
    if (!SDL_SaveFile(path, ini, sizeof(ini) - 1)) {
        UT_FAIL("writing '%s' failed", path);
    }

    src = skinSourceOpen(NOKEY_DIR);
    if (src == NULL) {
        UT_FAIL("skinSourceOpen('%s') failed", NOKEY_DIR);
    }
    skinSourceReadIni(src, &info);
    /* And once more: the second answer comes out of the source's own cached
       SkinInfo, which is cleared the same way the caller's is. */
    skinSourceReadIni(src, &info);
    skinSourceClose(src);

    UT_ASSERT_MSG(strcmp(info.name, "No Filter Key") == 0,
                  "no key: Name is '%s', so that ini did not parse", info.name);
    UT_ASSERT_MSG(info.recommendedFilter == SKIN_FILTER_NONE,
                  "no key: RecommendedFilter is %d, want %d",
                  info.recommendedFilter, SKIN_FILTER_NONE);
    return 0;
}

/* Writes one stored entry with the exact name given, which is how a hostile
 * or archiver-made zip gets names skinSourceZipDirectory would never write. */
static int zipPutRaw(zipFile zf, const char *name, const char *body) {
    zip_fileinfo zi;
    memset(&zi, 0, sizeof(zi));
    if (zipOpenNewFileInZip(zf, name, &zi, NULL, 0, NULL, 0, NULL,
                            Z_DEFLATED, Z_DEFAULT_COMPRESSION) != ZIP_OK) {
        return -1;
    }
    if (zipWriteInFileInZip(zf, body, (unsigned int)strlen(body)) != ZIP_OK) {
        zipCloseFileInZip(zf);
        return -1;
    }
    return zipCloseFileInZip(zf) == ZIP_OK ? 0 : -1;
}

/* A .wsf is handed around, and Publish unpacks whatever it holds, so an
 * entry name that climbs out of the skin must never become a path. This
 * archive carries one such entry, plus the __MACOSX/ tree Finder's Compress
 * adds beside a skin folder; the skin's own files sit under one folder the
 * way that archiver leaves them. The reader has to drop both kinds, still
 * strip the folder, and extract nothing outside the scratch directory. */
static int checkHostileArchive(void) {
    SkinSource *src;
    SkinInfo    info;
    zipFile     zf;
    void       *buf = NULL;
    size_t      len = 0;
    SDL_PathInfo pi;
    int         rc = -1;

    remove(HOSTILE_ZIP);
    remove(HOSTILE_ESCAPE);
    removeSkinDir(HOSTILE_DIR);
    SDL_CreateDirectory(HOSTILE_PARENT);

    zf = zipOpen(HOSTILE_ZIP, APPEND_STATUS_CREATE);
    if (zf == NULL) {
        UT_FAIL("could not create %s", HOSTILE_ZIP);
    }
    if (zipPutRaw(zf, "mytheme/skin.ini",
                  "[Skin]\nName=Hostile\n") != 0 ||
        zipPutRaw(zf, "mytheme/grass.png", "not really a png") != 0 ||
        zipPutRaw(zf, "mytheme/sounds/bubbles.wav", "not a wav") != 0 ||
        zipPutRaw(zf, "__MACOSX/mytheme/._grass.png", "resource fork") != 0 ||
        zipPutRaw(zf, "mytheme/.DS_Store", "finder") != 0 ||
        zipPutRaw(zf, "../" HOSTILE_ESCAPE_NAME, "escaped") != 0 ||
        zipPutRaw(zf, "mytheme/../../" HOSTILE_ESCAPE_NAME, "escaped") != 0) {
        zipClose(zf, NULL);
        UT_FAIL("could not write the hostile entries");
    }
    zipClose(zf, NULL);

    src = skinSourceOpen(HOSTILE_ZIP);
    UT_ASSERT_MSG(src != NULL, "hostile archive did not open at all");

    /* The junk was dropped before the common folder was worked out, so the
     * skin's own names resolve at the top level. */
    skinSourceReadIni(src, &info);
    if (strcmp(info.name, "Hostile") != 0) {
        skinSourceClose(src);
        UT_FAIL("skin.ini under the wrapping folder was not found; Name is "
                "'%s'", info.name);
    }
    if (!skinSourceExists(src, "grass.png") ||
        !skinSourceExists(src, "sounds/bubbles.wav")) {
        skinSourceClose(src);
        UT_FAIL("the skin's own files did not resolve once the junk was "
                "dropped");
    }
    if (skinSourceExists(src, "../" HOSTILE_ESCAPE_NAME) ||
        skinSourceExists(src, "../../" HOSTILE_ESCAPE_NAME) ||
        skinSourceExists(src, HOSTILE_ESCAPE_NAME)) {
        skinSourceClose(src);
        UT_FAIL("an entry that climbs out of the skin was indexed");
    }
    if (skinSourceExists(src, "__macosx/mytheme/._grass.png") ||
        skinSourceExists(src, "._grass.png") ||
        skinSourceExists(src, ".ds_store")) {
        skinSourceClose(src);
        UT_FAIL("an archiver housekeeping entry was indexed");
    }

    /* Extraction writes the real files under the scratch directory and
     * nothing beside it. */
    if (!skinSourceExtractTo(src, HOSTILE_DIR)) {
        skinSourceClose(src);
        UT_FAIL("extraction of the hostile archive failed outright");
    }
    skinSourceClose(src);

    if (SDL_GetPathInfo(HOSTILE_ESCAPE, &pi)) {
        UT_FAIL("extraction wrote %s outside the scratch directory",
                HOSTILE_ESCAPE);
    }
    if (!SDL_LoadFile(HOSTILE_DIR "/grass.png", &len)) {
        UT_FAIL("extraction did not write grass.png into the scratch "
                "directory");
    }
    buf = SDL_LoadFile(HOSTILE_DIR "/sounds/bubbles.wav", &len);
    if (buf == NULL || len != strlen("not a wav")) {
        SDL_free(buf);
        UT_FAIL("extraction did not write sounds/bubbles.wav");
    }
    SDL_free(buf);
    rc = 0;
    return rc;
}

int run_skin_source_dir_and_zip(void) {
    const char *dir = getenv("WB_SKINS_FIXTURE_DIR");
    char fixture[512];
    int rc;

    if (dir == NULL || dir[0] == '\0') dir = WB_SKINS_FIXTURE_DIR;
    snprintf(fixture, sizeof(fixture), "%s/basic", dir);

    rc = checkSkinSources(fixture);
    if (rc == 0) rc = checkNoRecommendedFilter();
    if (rc == 0) rc = checkHostileArchive();

    remove(FLAT_ZIP);
    remove(WRAPPED_ZIP);
    remove(HOSTILE_ZIP);
    remove(HOSTILE_ESCAPE);
    removeSkinDir(HOSTILE_DIR);
    SDL_RemovePath(HOSTILE_PARENT);
    /* One file went in, so the directory empties without a walk. */
    remove(NOKEY_DIR "/skin.ini");
    SDL_RemovePath(NOKEY_DIR);
    return rc;
}

/* skinGetActive names the skin whose assets are loaded; skinGetRequested
 * names the one the player picked. They part company on an id that cannot be
 * resolved right now — a Workshop item still downloading, a .wsf on a drive
 * that is not mounted — and it is the requested id that is written to
 * WinBolo.json, so a skin that is momentarily absent is not erased from the
 * preferences by the next save. */
static int checkActiveVsRequested(void) {
    /* Built-in assets: nothing loaded and nothing chosen. */
    if (!skinSetActive("")) {
        UT_FAIL("skinSetActive(\"\") returned false");
    }
    if (skinGetActive()[0] != '\0') {
        UT_FAIL("after \"\": skinGetActive() is '%s', want empty",
                skinGetActive());
    }
    if (skinGetRequested()[0] != '\0') {
        UT_FAIL("after \"\": skinGetRequested() is '%s', want empty",
                skinGetRequested());
    }
    if (skinGetActiveSource() != NULL) {
        UT_FAIL("after \"\": skinGetActiveSource() is not NULL");
    }

    /* A skin that is not there: the load fails and the built-in assets stay
     * loaded, but the id survives as the choice. */
    if (skinSetActive(MISSING_ID)) {
        UT_FAIL("skinSetActive(\"%s\") returned true", MISSING_ID);
    }
    if (skinGetActive()[0] != '\0') {
        UT_FAIL("after a failed load: skinGetActive() is '%s', want empty",
                skinGetActive());
    }
    if (skinGetActiveSource() != NULL) {
        UT_FAIL("after a failed load: skinGetActiveSource() is not NULL");
    }
    if (strcmp(skinGetRequested(), MISSING_ID) != 0) {
        UT_FAIL("after a failed load: skinGetRequested() is '%s', want '%s'",
                skinGetRequested(), MISSING_ID);
    }

    /* "default" is the built-in assets by another name, and clears both. */
    if (!skinSetActive("default")) {
        UT_FAIL("skinSetActive(\"default\") returned false");
    }
    if (skinGetActive()[0] != '\0' || skinGetRequested()[0] != '\0') {
        UT_FAIL("after \"default\": active '%s', requested '%s', want both "
                "empty", skinGetActive(), skinGetRequested());
    }

    /* NULL clears both the same way. Requested is put back first so the
     * clear is what the assertion is reading. */
    skinSetActive(MISSING_ID);
    if (!skinSetActive(NULL)) {
        UT_FAIL("skinSetActive(NULL) returned false");
    }
    if (skinGetActive()[0] != '\0' || skinGetRequested()[0] != '\0') {
        UT_FAIL("after NULL: active '%s', requested '%s', want both empty",
                skinGetActive(), skinGetRequested());
    }
    return 0;
}

int run_skin_active_vs_requested(void) {
    int rc = checkActiveVsRequested();

    /* The registry is global: leave it on the built-in assets for whatever
     * test runs next. */
    skinSetActive("");
    return rc;
}

/* Publishing to the Workshop writes the item's id back into the skin, so a
 * later publish updates that item instead of making a second one, and the
 * publisher's SteamID beside it, so a later publish can tell that author's
 * own item from one that arrived inside somebody else's skin. The skin on
 * disk is a directory or an archive, and either way every other key in
 * skin.ini and every other file in the skin has to come through untouched —
 * an archive is unpacked, edited and zipped up again to get there.
 *
 * The directory under test is the fixture run through skinSourceExtractTo,
 * so that walk is covered too, and the archive is that directory zipped. */

/* Everything the fixture's skin.ini carries besides WorkshopId: the rewrite
 * has to hand all of it back exactly as it found it. */
static int checkOtherIniKeys(const SkinInfo *info, const char *label) {
    UT_ASSERT_MSG(strcmp(info->name, "Basic Test Skin") == 0,
                  "%s: Name is '%s'", label, info->name);
    UT_ASSERT_MSG(strcmp(info->author, "WinBolo Tests") == 0,
                  "%s: Author is '%s'", label, info->author);
    UT_ASSERT_MSG(strcmp(info->notes, "Fixture for test_skin_source") == 0,
                  "%s: Notes is '%s'", label, info->notes);
    UT_ASSERT_MSG(info->maxPixelDensity == 2,
                  "%s: MaxPixelDensity is %d", label, info->maxPixelDensity);
    UT_ASSERT_MSG(info->recommendedFilter == SKIN_FILTER_PIXELART,
                  "%s: RecommendedFilter is %d", label,
                  info->recommendedFilter);
    return 0;
}

static int checkWorkshopIdRoundtrip(const char *fixture) {
    SkinSource *src;
    SkinInfo    info;
    int         rc;

    src = skinSourceOpen(fixture);
    if (src == NULL) {
        UT_FAIL("fixture missing or unreadable: %s", fixture);
    }
    if (!skinSourceExtractTo(src, WORKSHOP_DIR)) {
        skinSourceClose(src);
        UT_FAIL("skinSourceExtractTo('%s') failed", WORKSHOP_DIR);
    }
    skinSourceClose(src);

    /* Directory skin: skin.ini is rewritten where it sits. */
    if (!skinSetWorkshopId(WORKSHOP_DIR, WORKSHOP_ID_DIR,
                           WORKSHOP_AUTHOR_DIR)) {
        UT_FAIL("skinSetWorkshopId('%s', %llu) failed", WORKSHOP_DIR,
                (unsigned long long)WORKSHOP_ID_DIR);
    }
    src = skinSourceOpen(WORKSHOP_DIR);
    if (src == NULL) {
        UT_FAIL("reopening the extracted directory '%s' failed", WORKSHOP_DIR);
    }
    skinSourceReadIni(src, &info);
    skinSourceClose(src);
    if (info.workshopId != WORKSHOP_ID_DIR) {
        UT_FAIL("directory: WorkshopId is %llu, want %llu",
                (unsigned long long)info.workshopId,
                (unsigned long long)WORKSHOP_ID_DIR);
    }
    if (info.workshopAuthor != WORKSHOP_AUTHOR_DIR) {
        UT_FAIL("directory: WorkshopAuthor is %llu, want %llu",
                (unsigned long long)info.workshopAuthor,
                (unsigned long long)WORKSHOP_AUTHOR_DIR);
    }
    rc = checkOtherIniKeys(&info, "directory");
    if (rc != 0) return rc;

    /* Archive skin, under a second id: the one already in the ini has to be
     * replaced rather than joined by another, and the id read back says
     * which happened — a leftover line sits after the new one, so a parse
     * would come away with the old value. */
    if (!skinSourceZipDirectory(WORKSHOP_DIR, WORKSHOP_ZIP, NULL)) {
        UT_FAIL("skinSourceZipDirectory('%s', '%s', NULL) failed",
                WORKSHOP_DIR, WORKSHOP_ZIP);
    }
    if (!skinSetWorkshopId(WORKSHOP_ZIP, WORKSHOP_ID_ZIP,
                           WORKSHOP_AUTHOR_ZIP)) {
        UT_FAIL("skinSetWorkshopId('%s', %llu) failed", WORKSHOP_ZIP,
                (unsigned long long)WORKSHOP_ID_ZIP);
    }
    src = skinSourceOpen(WORKSHOP_ZIP);
    if (src == NULL) {
        UT_FAIL("reopening the rebuilt archive '%s' failed", WORKSHOP_ZIP);
    }
    skinSourceReadIni(src, &info);
    if (!skinSourceExists(src, "tank_self_00.png") ||
        !skinSourceExists(src, "sounds/hit_tank_far.wav")) {
        skinSourceClose(src);
        UT_FAIL("archive: a file did not survive the rebuild");
    }
    skinSourceClose(src);
    if (info.workshopId != WORKSHOP_ID_ZIP) {
        UT_FAIL("archive: WorkshopId is %llu, want %llu",
                (unsigned long long)info.workshopId,
                (unsigned long long)WORKSHOP_ID_ZIP);
    }
    if (info.workshopAuthor != WORKSHOP_AUTHOR_ZIP) {
        UT_FAIL("archive: WorkshopAuthor is %llu, want %llu",
                (unsigned long long)info.workshopAuthor,
                (unsigned long long)WORKSHOP_AUTHOR_ZIP);
    }
    rc = checkOtherIniKeys(&info, "archive");
    if (rc != 0) return rc;

    /* A write with no publisher: the id changes and the publisher already in
     * the ini stays, rather than being replaced by a line saying nobody
     * published it. The directory still carries the first write's pair. */
    if (!skinSetWorkshopId(WORKSHOP_DIR, WORKSHOP_ID_REPUB, 0)) {
        UT_FAIL("skinSetWorkshopId('%s', %llu, 0) failed", WORKSHOP_DIR,
                (unsigned long long)WORKSHOP_ID_REPUB);
    }
    src = skinSourceOpen(WORKSHOP_DIR);
    if (src == NULL) {
        UT_FAIL("reopening the directory '%s' failed", WORKSHOP_DIR);
    }
    skinSourceReadIni(src, &info);
    skinSourceClose(src);
    if (info.workshopId != WORKSHOP_ID_REPUB) {
        UT_FAIL("unknown publisher: WorkshopId is %llu, want %llu",
                (unsigned long long)info.workshopId,
                (unsigned long long)WORKSHOP_ID_REPUB);
    }
    if (info.workshopAuthor != WORKSHOP_AUTHOR_DIR) {
        UT_FAIL("unknown publisher: WorkshopAuthor is %llu, want the %llu the "
                "earlier write left", (unsigned long long)info.workshopAuthor,
                (unsigned long long)WORKSHOP_AUTHOR_DIR);
    }
    return checkOtherIniKeys(&info, "unknown publisher");
}

/* SDL_RemovePath will not delete a directory with anything left in it, so
   the files go first, and sounds/ before the folder holding it. */
static void removeDirFiles(const char *dir) {
    char **list;
    int    count = 0;
    int    i;

    list = SDL_GlobDirectory(dir, "*", 0, &count);
    if (list == NULL) return;
    for (i = 0; i < count; i++) {
        char full[512];
        if (list[i] == NULL || list[i][0] == '\0') continue;
        snprintf(full, sizeof(full), "%s/%s", dir, list[i]);
        SDL_RemovePath(full);
    }
    SDL_free(list);
}

static void removeSkinDir(const char *dir) {
    char sub[512];

    snprintf(sub, sizeof(sub), "%s/sounds", dir);
    removeDirFiles(sub);
    SDL_RemovePath(sub);
    snprintf(sub, sizeof(sub), "%s/3d", dir);
    removeDirFiles(sub);
    SDL_RemovePath(sub);
    removeDirFiles(dir);
    SDL_RemovePath(dir);
}

int run_skin_workshop_id_roundtrip(void) {
    const char *dir = getenv("WB_SKINS_FIXTURE_DIR");
    char fixture[512];
    int rc;

    if (dir == NULL || dir[0] == '\0') dir = WB_SKINS_FIXTURE_DIR;
    snprintf(fixture, sizeof(fixture), "%s/basic", dir);

    rc = checkWorkshopIdRoundtrip(fixture);

    removeSkinDir(WORKSHOP_DIR);
    remove(WORKSHOP_ZIP);
    return rc;
}

/* The [MapPalette] section. A skin may name any subset of the colours a
 * zoomed-out map is drawn in; the ones it does not name have to come back
 * SKIN_COLOUR_NONE so map_colours keeps its built-in for those. 0 is a real
 * colour here (black road), so "absent" cannot be 0 the way a zeroed struct
 * would give. */
#define PALETTE_DIR "skin_map_palette_test_dir"

int run_skin_map_palette(void) {
    static const char ini[] =
        "[Skin]\n"
        "Name=Palette Skin\n"
        "MaxPixelDensity=2\n"
        "\n"
        "[MapPalette]\n"
        "Grass=#123456\n"          /* the documented spelling */
        "Swamp=abcdef\n"           /* bare, and lower case */
        "Road=0xFF0000\n"          /* 0x, and upper case */
        "deepsea=#000000\n"        /* key case is not significant; 0 is a colour */
        "MarkerGood=#00ff00\n"
        "MarkerSelf=#010203\n"
        "TeamGrey=#111111\n"          /* the first of the seventeen */
        "teampurple=#222222\n"        /* the last, key case ignored */
        "Rubble=#12345\n"          /* five digits: not a colour */
        "Crater=#1234567\n"        /* seven: not a colour either */
        "Forest=green\n"           /* not hex at all */
        "Boat=\n"                   /* empty */
        "\n"
        "[SomethingElse]\n"
        "Grass=#ffffff\n"          /* a section we do not know is skipped */
        "Name=Wrong Name\n";
    char path[512];
    SkinSource *src;
    SkinInfo info;
    int rc = 0;

    /* No source at all: every entry absent, so a palette read before any skin
       is chosen leaves the built-ins alone rather than painting everything
       black. */
    skinSourceReadIni(NULL, &info);
    UT_ASSERT_MSG(info.mapPalette.grass == SKIN_COLOUR_NONE &&
                  info.mapPalette.road == SKIN_COLOUR_NONE &&
                  info.mapPalette.markerGood == SKIN_COLOUR_NONE,
                  "no source: grass %d, road %d, markerGood %d, want %d",
                  info.mapPalette.grass, info.mapPalette.road,
                  info.mapPalette.markerGood, SKIN_COLOUR_NONE);

    if (!SDL_CreateDirectory(PALETTE_DIR)) {
        UT_FAIL("SDL_CreateDirectory('%s') failed", PALETTE_DIR);
    }
    snprintf(path, sizeof(path), "%s/skin.ini", PALETTE_DIR);
    if (!SDL_SaveFile(path, ini, sizeof(ini) - 1)) {
        UT_FAIL("writing '%s' failed", path);
    }

    src = skinSourceOpen(PALETTE_DIR);
    if (src == NULL) {
        remove(path);
        removeSkinDir(PALETTE_DIR);
        UT_FAIL("skinSourceOpen('%s') failed", PALETTE_DIR);
    }
    skinSourceReadIni(src, &info);
    skinSourceClose(src);
    remove(path);
    removeSkinDir(PALETTE_DIR);

    /* [Skin] still parses with another section after it. */
    UT_ASSERT_MSG(strcmp(info.name, "Palette Skin") == 0,
                  "Name is '%s': the [Skin] section did not parse, or a later "
                  "section was read as part of it", info.name);
    UT_ASSERT_MSG(info.maxPixelDensity == 2,
                  "MaxPixelDensity is %d, want 2", info.maxPixelDensity);

    /* The three spellings of a colour. */
    UT_ASSERT_MSG(info.mapPalette.grass == 0x123456,
                  "Grass is %06x, want 123456", info.mapPalette.grass);
    UT_ASSERT_MSG(info.mapPalette.swamp == 0xabcdef,
                  "Swamp is %06x, want abcdef", info.mapPalette.swamp);
    UT_ASSERT_MSG(info.mapPalette.road == 0xff0000,
                  "Road is %06x, want ff0000", info.mapPalette.road);

    /* Black is a colour, not an absence. */
    UT_ASSERT_MSG(info.mapPalette.deepSea == 0,
                  "DeepSea is %d, want 0 — black has to survive as a value",
                  info.mapPalette.deepSea);

    UT_ASSERT_MSG(info.mapPalette.markerGood == 0x00ff00,
                  "MarkerGood is %06x, want 00ff00", info.mapPalette.markerGood);

    /* Four ways to write something that is not a colour. Each leaves its own
       entry absent and none of them disturbs the others. */
    UT_ASSERT_MSG(info.mapPalette.rubble == SKIN_COLOUR_NONE,
                  "Rubble is %d: five digits was taken as a colour",
                  info.mapPalette.rubble);
    UT_ASSERT_MSG(info.mapPalette.crater == SKIN_COLOUR_NONE,
                  "Crater is %d: seven digits was taken as a colour",
                  info.mapPalette.crater);
    UT_ASSERT_MSG(info.mapPalette.forest == SKIN_COLOUR_NONE,
                  "Forest is %d: 'green' was taken as a colour",
                  info.mapPalette.forest);
    UT_ASSERT_MSG(info.mapPalette.boat == SKIN_COLOUR_NONE,
                  "Boat is %d: an empty value was taken as a colour",
                  info.mapPalette.boat);

    /* markerSelf and the seventeen assignable colours are settable, and an
     * unnamed one of the seventeen is left alone rather than dragged along
     * with its neighbours. */
    UT_ASSERT_MSG(info.mapPalette.markerSelf == 0x010203,
                  "MarkerSelf is %d, want 010203", info.mapPalette.markerSelf);
    UT_ASSERT_MSG(info.mapPalette.team[0] == 0x111111,
                  "TeamGrey is %d, want 111111", info.mapPalette.team[0]);
    UT_ASSERT_MSG(info.mapPalette.team[SKIN_TEAM_COLOUR_COUNT - 1] == 0x222222,
                  "teampurple is %d, want 222222",
                  info.mapPalette.team[SKIN_TEAM_COLOUR_COUNT - 1]);
    {
        int i;
        for (i = 1; i < SKIN_TEAM_COLOUR_COUNT - 1; i++) {
            UT_ASSERT_MSG(info.mapPalette.team[i] == SKIN_COLOUR_NONE,
                          "team[%d] is %d, but the ini named neither it nor "
                          "anything next to it", i, info.mapPalette.team[i]);
        }
    }

    /* Keys the ini never named. */
    UT_ASSERT_MSG(info.mapPalette.building == SKIN_COLOUR_NONE &&
                  info.mapPalette.halfBuilding == SKIN_COLOUR_NONE &&
                  info.mapPalette.river == SKIN_COLOUR_NONE &&
                  info.mapPalette.markerEvil == SKIN_COLOUR_NONE &&
                  info.mapPalette.markerNeutral == SKIN_COLOUR_NONE,
                  "an unnamed key came back set");

    return rc;
}

/* The [Scene3d] section: the 3D view's world colours. Every key the section
 * has, written in a folder skin and read back by the skin source and by the
 * text reader Scene3dShot uses, which have to agree; then a zip of the same
 * folder. Each key gets a colour of its own, so a key that lands in the
 * wrong entry is caught. */
#define SCENE3D_DIR "skin_scene3d_test_dir"
#define SCENE3D_ZIP "skin_scene3d_test.wsf"

static const struct {
    const char *key;
    size_t      offset;
} kScene3dColourKeys[] = {
    { "SkyTop",      offsetof(SkinScene3d, skyTop) },
    { "SkyHorizon",  offsetof(SkinScene3d, skyHorizon) },
    { "Clouds",      offsetof(SkinScene3d, clouds) },
    { "FarSea",      offsetof(SkinScene3d, farSea) },
    { "Sun",         offsetof(SkinScene3d, sun) },
    { "SkyLight",    offsetof(SkinScene3d, skyLight) },
    { "Haze",        offsetof(SkinScene3d, haze) },
    { "River",       offsetof(SkinScene3d, river) },
    { "DeepSea",     offsetof(SkinScene3d, deepSea) },
    { "Foam",        offsetof(SkinScene3d, foam) },
    { "Shore",       offsetof(SkinScene3d, shore) },
    { "RiverBed",    offsetof(SkinScene3d, riverBed) },
    { "SeaBed",      offsetof(SkinScene3d, seaBed) },
    { "Grass",       offsetof(SkinScene3d, grass) },
    { "Swamp",       offsetof(SkinScene3d, swamp) },
    { "Rubble",      offsetof(SkinScene3d, rubble) },
    { "Crater",      offsetof(SkinScene3d, crater) },
    { "CraterFloor", offsetof(SkinScene3d, craterFloor) },
    { "CraterRim",   offsetof(SkinScene3d, craterRim) },
    { "Road",        offsetof(SkinScene3d, road) },
    { "RoadLines",   offsetof(SkinScene3d, roadLines) },
    { "Paving",      offsetof(SkinScene3d, paving) },
    { "Kerb",        offsetof(SkinScene3d, kerb) },
    { "BasePad",     offsetof(SkinScene3d, basePad) },
    { "ForestFloor", offsetof(SkinScene3d, forestFloor) },
    { "ForestShade", offsetof(SkinScene3d, forestShade) },
    { "Rock",        offsetof(SkinScene3d, rock) },
    { "RockFoot",    offsetof(SkinScene3d, rockFoot) },
    { "Earth",       offsetof(SkinScene3d, earth) },
    { "Wall",        offsetof(SkinScene3d, wall) },
    { "WallFoot",    offsetof(SkinScene3d, wallFoot) },
    { "WallTop",     offsetof(SkinScene3d, wallTop) },
    { "Roof",        offsetof(SkinScene3d, roof) },
    { "HalfWall",    offsetof(SkinScene3d, halfWall) },
    { "HalfWallTop", offsetof(SkinScene3d, halfWallTop) },
    { "BridgeEdge",  offsetof(SkinScene3d, bridgeEdge) },
    { "BridgeRail",  offsetof(SkinScene3d, bridgeRail) },
    { "BridgePier",  offsetof(SkinScene3d, bridgePier) },
    { "Remembered",  offsetof(SkinScene3d, remembered) },
    { "Unseen",      offsetof(SkinScene3d, unseen) },
    { "NorthMark",   offsetof(SkinScene3d, northMark) },
    { "SouthMark",   offsetof(SkinScene3d, southMark) },
    { "SeaDots",     offsetof(SkinScene3d, seaDots) },
    { "WaterAbyss",  offsetof(SkinScene3d, waterAbyss) },
    { "RiverBedDark", offsetof(SkinScene3d, riverBedDark) },
    { "RiverBedSpeck", offsetof(SkinScene3d, riverBedSpeck) },
};
#define SCENE3D_COLOUR_KEYS \
    (int)(sizeof(kScene3dColourKeys) / sizeof(kScene3dColourKeys[0]))

/* How often each ground image repeats: numbers, after Shadow and
 * HazeDistance. */
static const struct {
    const char *key;
    size_t      offset;
} kScene3dRepeatKeys[] = {
    { "GrassRepeat",       offsetof(SkinScene3d, grassRepeat) },
    { "SwampRepeat",       offsetof(SkinScene3d, swampRepeat) },
    { "RubbleRepeat",      offsetof(SkinScene3d, rubbleRepeat) },
    { "CraterRepeat",      offsetof(SkinScene3d, craterRepeat) },
    { "ForestFloorRepeat", offsetof(SkinScene3d, forestFloorRepeat) },
    { "ShoreRepeat",       offsetof(SkinScene3d, shoreRepeat) },
    { "RockRepeat",        offsetof(SkinScene3d, rockRepeat) },
    { "RoadRepeat",        offsetof(SkinScene3d, roadRepeat) },
    { "PavingRepeat",      offsetof(SkinScene3d, pavingRepeat) },
    { "KerbRepeat",        offsetof(SkinScene3d, kerbRepeat) },
    { "BasePadRepeat",     offsetof(SkinScene3d, basePadRepeat) },
    { "WallRepeat",        offsetof(SkinScene3d, wallRepeat) },
    { "WallTopRepeat",     offsetof(SkinScene3d, wallTopRepeat) },
    { "RoofRepeat",        offsetof(SkinScene3d, roofRepeat) },
    { "HalfWallRepeat",    offsetof(SkinScene3d, halfWallRepeat) },
    { "HalfWallTopRepeat", offsetof(SkinScene3d, halfWallTopRepeat) },
    { "BridgeDeckRepeat",  offsetof(SkinScene3d, bridgeDeckRepeat) },
    { "BridgeRailRepeat",  offsetof(SkinScene3d, bridgeRailRepeat) },
    { "BridgePierRepeat",  offsetof(SkinScene3d, bridgePierRepeat) },
    { "RoadSolidRepeat",   offsetof(SkinScene3d, roadSolidRepeat) },
};
#define SCENE3D_REPEAT_KEYS \
    (int)(sizeof(kScene3dRepeatKeys) / sizeof(kScene3dRepeatKeys[0]))

/* Where things go on the models: numbers after the repeats, each with the
 * value the test gives it, inside its range and some below zero. */
static const struct {
    const char *key;
    size_t      offset;
    float       value;
} kScene3dPointKeys[] = {
    { "TankMuzzleHeight",  offsetof(SkinScene3d, tankMuzzleHeight),  0.45f },
    { "TankMuzzleAhead",   offsetof(SkinScene3d, tankMuzzleAhead),   0.6f },
    { "TankAerial",        offsetof(SkinScene3d, tankAerial),        0.0f },
    { "TankAerialRight",   offsetof(SkinScene3d, tankAerialRight),   -0.2f },
    { "TankAerialAhead",   offsetof(SkinScene3d, tankAerialAhead),   -0.35f },
    { "TankAerialFoot",    offsetof(SkinScene3d, tankAerialFoot),    0.5f },
    { "TankExhaust",       offsetof(SkinScene3d, tankExhaust),       1.0f },
    { "TankExhaustRight",  offsetof(SkinScene3d, tankExhaustRight),  0.15f },
    { "TankExhaustAhead",  offsetof(SkinScene3d, tankExhaustAhead),  -0.5f },
    { "TankExhaustHeight", offsetof(SkinScene3d, tankExhaustHeight), 0.25f },
    { "TankSmokeAhead",    offsetof(SkinScene3d, tankSmokeAhead),    -0.1f },
    { "TankSmokeHeight",   offsetof(SkinScene3d, tankSmokeHeight),   0.3f },
    { "BoatDeckHeight",    offsetof(SkinScene3d, boatDeckHeight),    0.2f },
    { "BaseBeamFoot",      offsetof(SkinScene3d, baseBeamFoot),      0.125f },
    { "TankFlagScale",     offsetof(SkinScene3d, tankFlagScale),     1.5f },
};
#define SCENE3D_POINT_KEYS \
    (int)(sizeof(kScene3dPointKeys) / sizeof(kScene3dPointKeys[0]))

/* The sky's numbers: the marks in it and the way round, each with the value
 * the test gives it, inside its range. */
static const struct {
    const char *key;
    size_t      offset;
    float       value;
} kScene3dSkyKeys[] = {
    { "NorthMarkSize",  offsetof(SkinScene3d, northMarkSize),  3.5f },
    { "NorthMarkGlow",  offsetof(SkinScene3d, northMarkGlow),  0.75f },
    { "SouthMarkSize",  offsetof(SkinScene3d, southMarkSize),  1.5f },
    { "SouthMarkGlow",  offsetof(SkinScene3d, southMarkGlow),  0.0f },
    { "SkyMarkHeight",  offsetof(SkinScene3d, skyMarkHeight),  6.0f },
    { "NorthMarkHeight", offsetof(SkinScene3d, northMarkHeight), 17.0f },
    { "SouthMarkHeight", offsetof(SkinScene3d, southMarkHeight), 25.0f },
    { "SkyBrightening", offsetof(SkinScene3d, skyBrightening), 0.25f },
    { "CloudsEast",     offsetof(SkinScene3d, cloudsEast),     0.5f },
    { "CloudsSouth",    offsetof(SkinScene3d, cloudsSouth),    1.0f },
    { "SunBearing",     offsetof(SkinScene3d, sunBearing),     90.0f },
    { "SunHeight",      offsetof(SkinScene3d, sunHeight),      45.0f },
    { "SunCurve",       offsetof(SkinScene3d, sunCurve),       2.0f },
    { "SkyMarkBearing", offsetof(SkinScene3d, skyMarkBearing), 180.0f },
    { "SkyBearing",     offsetof(SkinScene3d, skyBearing),     270.0f },
};
#define SCENE3D_SKY_KEYS \
    (int)(sizeof(kScene3dSkyKeys) / sizeof(kScene3dSkyKeys[0]))

/* The water's and the bank's numbers and RevealSpeed, each with the value
 * the test gives it, inside its range. */
static const struct {
    const char *key;
    size_t      offset;
    float       value;
} kScene3dWaterKeys[] = {
    { "SeaDotsShallow",  offsetof(SkinScene3d, seaDotsShallow),  0.5f },
    { "SeaDotsDeep",     offsetof(SkinScene3d, seaDotsDeep),     1.5f },
    { "WaterOpacity",    offsetof(SkinScene3d, waterOpacity),    0.5f },
    { "SeaBedDepth",     offsetof(SkinScene3d, seaBedDepth),     2.0f },
    { "RiverBedDepth",   offsetof(SkinScene3d, riverBedDepth),   0.75f },
    { "SeaDrop",         offsetof(SkinScene3d, seaDrop),         0.25f },
    { "WaterAbsorption", offsetof(SkinScene3d, waterAbsorption), 3.0f },
    { "RiverAbsorption", offsetof(SkinScene3d, riverAbsorption), 1.25f },
    { "BankSlope",       offsetof(SkinScene3d, bankSlope),       0.5f },
    { "RiverOpacity",    offsetof(SkinScene3d, riverOpacity),    0.75f },
    { "WaterRipples",    offsetof(SkinScene3d, waterRipples),    0.125f },
    { "WaterBlotches",   offsetof(SkinScene3d, waterBlotches),   0.375f },
    { "RiverEdge",       offsetof(SkinScene3d, riverEdge),       0.625f },
    { "RiverBankWet",    offsetof(SkinScene3d, riverBankWet),    0.875f },
    { "BankSteps",       offsetof(SkinScene3d, bankSteps),       6.0f },
    { "RevealSpeed",     offsetof(SkinScene3d, revealSpeed),     2.5f },
};
#define SCENE3D_WATER_KEYS \
    (int)(sizeof(kScene3dWaterKeys) / sizeof(kScene3dWaterKeys[0]))

/* The On/Off switches after ShoreBand, and TreePlanting, each set to its
 * second word (On, Single): 1. */
static const struct {
    const char *key;
    size_t      offset;
    const char *word;
} kScene3dSwitchKeys[] = {
    { "WaterGrid",        offsetof(SkinScene3d, waterGrid),        "On" },
    { "HorizonSea",       offsetof(SkinScene3d, horizonSea),       "On" },
    { "RoofGrid",         offsetof(SkinScene3d, roofGrid),         "On" },
    { "Grid",             offsetof(SkinScene3d, grid),             "On" },
    { "RoadTile",         offsetof(SkinScene3d, roadTile),         "On" },
    { "BridgePosts",      offsetof(SkinScene3d, bridgePosts),      "On" },
    { "CraterTile",       offsetof(SkinScene3d, craterTile),       "On" },
    { "WaterTile",        offsetof(SkinScene3d, waterTile),        "On" },
    { "ShoreTile",        offsetof(SkinScene3d, shoreTile),        "On" },
    { "SeaDotsFlat",      offsetof(SkinScene3d, seaDotsFlat),      "On" },
    { "WallBricks",       offsetof(SkinScene3d, wallBricks),       "On" },
    { "BuildWork",        offsetof(SkinScene3d, buildWork),        "On" },
    { "TreePlanting",     offsetof(SkinScene3d, treePlanting),     "Single" },
    { "PillPickUp",       offsetof(SkinScene3d, pillPickUp),       "On" },
    { "BaseRise",         offsetof(SkinScene3d, baseRise),         "On" },
};
#define SCENE3D_SWITCH_KEYS \
    (int)(sizeof(kScene3dSwitchKeys) / sizeof(kScene3dSwitchKeys[0]))

static float scene3dWaterAt(const SkinScene3d *s, int i) {
    return *(const float *)(const void *)((const char *)s +
                                          kScene3dWaterKeys[i].offset);
}

static int32_t scene3dSwitchAt(const SkinScene3d *s, int i) {
    return *(const int32_t *)(const void *)((const char *)s +
                                            kScene3dSwitchKeys[i].offset);
}

static float scene3dSkyAt(const SkinScene3d *s, int i) {
    return *(const float *)(const void *)((const char *)s +
                                          kScene3dSkyKeys[i].offset);
}

static float scene3dPointAt(const SkinScene3d *s, int i) {
    return *(const float *)(const void *)((const char *)s +
                                          kScene3dPointKeys[i].offset);
}

/* Every key the section has: the colours, Shadow and HazeDistance, the
 * repeats, the points, the sky's numbers, Look, SightDim and the three
 * blurs, the seven materials, PaletteSky, Trees, BuilderLanding, BaseFlagDeadLowered,
 * CraterSmoke, BoatSplash and RoadSettle; ShoreBand and
 * ShoreBandStrength; the water's numbers and the switches. */
#define SCENE3D_ALL_KEYS \
    (SCENE3D_COLOUR_KEYS + 2 + SCENE3D_REPEAT_KEYS + SCENE3D_POINT_KEYS + \
     SCENE3D_SKY_KEYS + 1 + 4 + 7 + 7 + 2 + SCENE3D_WATER_KEYS + \
     SCENE3D_SWITCH_KEYS)

/* The repeat the test gives key i, within the range, a different one for
 * each. */
static float scene3dTestRepeat(int i) {
    return 0.25f * (float)(i + 1);
}

static float scene3dRepeatAt(const SkinScene3d *s, int i) {
    return *(const float *)(const void *)((const char *)s +
                                          kScene3dRepeatKeys[i].offset);
}

/* The colour the test gives key i: a different one for each. */
static int32_t scene3dTestColour(int i) {
    return (int32_t)(0x102030 + i * 0x010305);
}

static int32_t scene3dColourAt(const SkinScene3d *s, int i) {
    return *(const int32_t *)(const void *)((const char *)s +
                                            kScene3dColourKeys[i].offset);
}

/* Writes skin.ini with every [Scene3d] key into dir. */
static int writeScene3dSkin(const char *dir, char *text, size_t textMax) {
    char path[512];
    size_t used;
    int i;

    used = (size_t)snprintf(text, textMax,
                            "[Skin]\nName=Scene3d Skin\n\n"
                            "[MapPalette]\nGrass=#010101\n\n"
                            "[Scene3d]\n");
    for (i = 0; i < SCENE3D_COLOUR_KEYS && used < textMax; i++) {
        used += (size_t)snprintf(text + used, textMax - used, "%s=#%06x\n",
                                 kScene3dColourKeys[i].key,
                                 (unsigned)scene3dTestColour(i));
    }
    for (i = 0; i < SCENE3D_REPEAT_KEYS && used < textMax; i++) {
        used += (size_t)snprintf(text + used, textMax - used, "%s=%g\n",
                                 kScene3dRepeatKeys[i].key,
                                 (double)scene3dTestRepeat(i));
    }
    for (i = 0; i < SCENE3D_POINT_KEYS && used < textMax; i++) {
        used += (size_t)snprintf(text + used, textMax - used, "%s=%g\n",
                                 kScene3dPointKeys[i].key,
                                 (double)kScene3dPointKeys[i].value);
    }
    for (i = 0; i < SCENE3D_SKY_KEYS && used < textMax; i++) {
        used += (size_t)snprintf(text + used, textMax - used, "%s=%g\n",
                                 kScene3dSkyKeys[i].key,
                                 (double)kScene3dSkyKeys[i].value);
    }
    for (i = 0; i < SCENE3D_WATER_KEYS && used < textMax; i++) {
        used += (size_t)snprintf(text + used, textMax - used, "%s=%g\n",
                                 kScene3dWaterKeys[i].key,
                                 (double)kScene3dWaterKeys[i].value);
    }
    for (i = 0; i < SCENE3D_SWITCH_KEYS && used < textMax; i++) {
        used += (size_t)snprintf(text + used, textMax - used, "%s=%s\n",
                                 kScene3dSwitchKeys[i].key,
                                 kScene3dSwitchKeys[i].word);
    }
    if (used < textMax) {
        used += (size_t)snprintf(text + used, textMax - used,
                                 "Shadow=0.4\nhazedistance = 1.25\n"
                                 "look = miniature\n"
                                 "focusblur = band\nFocusBlurStrength=1.5\n"
                                 "SightBlur=0.25\nSightDim=0.75\n"
                                 "WallMaterial=Plain\n"
                                 "RoofMaterial=Plain\nFlatRoofMaterial=Plain\n"
                                 "StoneMaterial=Plain\nRoadMaterial=Plain\n"
                                 "PavingMaterial=Plain\nDeckMaterial=Plain\n"
                                 "PaletteSky=On\nTrees=firs\n"
                                 "BuilderLanding=hover\n"
                                 "BaseFlagDeadLowered=off\n"
                                 "CraterSmoke=off\n"
                                 "BoatSplash=off\n"
                                 "RoadSettle=off\n"
                                 "ShoreBand=off\nshorebandstrength = 0.5\n"
                                 "\n[After]\nGrass=#ffffff\nShadow=0.9\n"
                                 "Look=Plain\n");
    }
    UT_ASSERT_MSG(used < textMax, "the test's skin.ini does not fit");
    if (!SDL_CreateDirectory(dir)) {
        UT_FAIL("SDL_CreateDirectory('%s') failed", dir);
    }
    snprintf(path, sizeof(path), "%s/skin.ini", dir);
    if (!SDL_SaveFile(path, text, used)) {
        UT_FAIL("writing '%s' failed", path);
    }
    return 0;
}

static int checkScene3dEvery(const SkinScene3d *s, const char *label) {
    int i;
    for (i = 0; i < SCENE3D_COLOUR_KEYS; i++) {
        UT_ASSERT_MSG(scene3dColourAt(s, i) == scene3dTestColour(i),
                      "%s: %s is %06x, want %06x", label,
                      kScene3dColourKeys[i].key,
                      (unsigned)scene3dColourAt(s, i),
                      (unsigned)scene3dTestColour(i));
    }
    UT_ASSERT_MSG(s->shadow == 0.4f, "%s: Shadow is %f, want 0.4", label,
                  (double)s->shadow);
    UT_ASSERT_MSG(s->hazeDistance == 1.25f,
                  "%s: HazeDistance is %f, want 1.25", label,
                  (double)s->hazeDistance);
    for (i = 0; i < SCENE3D_REPEAT_KEYS; i++) {
        UT_ASSERT_MSG(scene3dRepeatAt(s, i) == scene3dTestRepeat(i),
                      "%s: %s is %f, want %f", label, kScene3dRepeatKeys[i].key,
                      (double)scene3dRepeatAt(s, i),
                      (double)scene3dTestRepeat(i));
    }
    for (i = 0; i < SCENE3D_POINT_KEYS; i++) {
        UT_ASSERT_MSG(scene3dPointAt(s, i) == kScene3dPointKeys[i].value,
                      "%s: %s is %f, want %f", label, kScene3dPointKeys[i].key,
                      (double)scene3dPointAt(s, i),
                      (double)kScene3dPointKeys[i].value);
    }
    for (i = 0; i < SCENE3D_SKY_KEYS; i++) {
        UT_ASSERT_MSG(scene3dSkyAt(s, i) == kScene3dSkyKeys[i].value,
                      "%s: %s is %f, want %f", label, kScene3dSkyKeys[i].key,
                      (double)scene3dSkyAt(s, i),
                      (double)kScene3dSkyKeys[i].value);
    }
    for (i = 0; i < SCENE3D_WATER_KEYS; i++) {
        UT_ASSERT_MSG(scene3dWaterAt(s, i) == kScene3dWaterKeys[i].value,
                      "%s: %s is %f, want %f", label, kScene3dWaterKeys[i].key,
                      (double)scene3dWaterAt(s, i),
                      (double)kScene3dWaterKeys[i].value);
    }
    for (i = 0; i < SCENE3D_SWITCH_KEYS; i++) {
        UT_ASSERT_MSG(scene3dSwitchAt(s, i) == 1, "%s: %s is %d, want 1",
                      label, kScene3dSwitchKeys[i].key,
                      (int)scene3dSwitchAt(s, i));
    }
    UT_ASSERT_MSG(s->look == SKIN_LOOK_MINIATURE, "%s: Look is %d, want %d",
                  label, (int)s->look, SKIN_LOOK_MINIATURE);
    UT_ASSERT_MSG(s->focusBlur == 3 && s->focusBlurStrength == 1.5f &&
                      s->sightBlur == 0.25f && s->sightDim == 0.75f,
                  "%s: the blurs are %d, %f, %f and the dim %f", label,
                  (int)s->focusBlur, (double)s->focusBlurStrength,
                  (double)s->sightBlur, (double)s->sightDim);
    for (i = 0; i < 7; i++) {
        UT_ASSERT_MSG(s->material[i] == (i == 0 ? 2 : 1),
                      "%s: material %d is %d", label, i, (int)s->material[i]);
    }
    UT_ASSERT_MSG(s->paletteSky == SKIN_SWITCH_ON && s->trees == SKIN_TREES_FIRS,
                  "%s: PaletteSky %d, Trees %d", label, (int)s->paletteSky,
                  (int)s->trees);
    UT_ASSERT_MSG(s->builderLanding == SKIN_LANDING_HOVER,
                  "%s: BuilderLanding %d", label, (int)s->builderLanding);
    UT_ASSERT_MSG(s->baseFlagDeadLowered == SKIN_SWITCH_OFF,
                  "%s: BaseFlagDeadLowered %d", label,
                  (int)s->baseFlagDeadLowered);
    UT_ASSERT_MSG(s->craterSmoke == SKIN_SWITCH_OFF, "%s: CraterSmoke %d",
                  label, (int)s->craterSmoke);
    UT_ASSERT_MSG(s->roadSettle == SKIN_SWITCH_OFF, "%s: RoadSettle %d",
                  label, (int)s->roadSettle);
    UT_ASSERT_MSG(s->boatSplash == SKIN_SWITCH_OFF, "%s: BoatSplash %d",
                  label, (int)s->boatSplash);
    UT_ASSERT_MSG(s->shoreBand == SKIN_SWITCH_OFF &&
                      s->shoreBandStrength == 0.5f,
                  "%s: ShoreBand %d, ShoreBandStrength %f", label,
                  (int)s->shoreBand, (double)s->shoreBandStrength);
    UT_ASSERT_MSG(skinScene3dCount(s) == SCENE3D_ALL_KEYS,
                  "%s: %d entries set, want %d", label, skinScene3dCount(s),
                  SCENE3D_ALL_KEYS);
    return 0;
}

int run_skin_scene3d_keys(void) {
    static char text[8192];
    SkinScene3d fromText;
    SkinSource *src;
    SkinInfo info;
    int rc;

    /* Every key the section has is in the table above, and so tested. */
    UT_ASSERT_MSG(SCENE3D_ALL_KEYS ==
                      (int)(sizeof(SkinScene3d) / sizeof(int32_t)),
                  "the test names %d keys, the section has %d",
                  SCENE3D_ALL_KEYS,
                  (int)(sizeof(SkinScene3d) / sizeof(int32_t)));

    rc = writeScene3dSkin(SCENE3D_DIR, text, sizeof(text));
    if (rc != 0) {
        removeSkinDir(SCENE3D_DIR);
        return rc;
    }
    src = skinSourceOpen(SCENE3D_DIR);
    if (src == NULL) {
        removeSkinDir(SCENE3D_DIR);
        UT_FAIL("skinSourceOpen('%s') failed", SCENE3D_DIR);
    }
    skinSourceReadIni(src, &info);
    skinSourceClose(src);
    removeSkinDir(SCENE3D_DIR);

    rc = checkScene3dEvery(&info.scene3d, "folder");
    if (rc != 0) return rc;
    /* [MapPalette] and [Scene3d] each keep their own Grass. */
    UT_ASSERT_MSG(info.mapPalette.grass == 0x010101,
                  "[MapPalette] Grass is %06x, want 010101",
                  (unsigned)info.mapPalette.grass);
    UT_ASSERT_MSG(strcmp(info.name, "Scene3d Skin") == 0, "Name is '%s'",
                  info.name);

    /* The text reader gives the same, and leaves the text as it was. */
    {
        size_t len = strlen(text);
        char copy[4096];
        memcpy(copy, text, len + 1);
        skinScene3dParseIni(text, len, &fromText);
        UT_ASSERT_MSG(memcmp(copy, text, len + 1) == 0,
                      "skinScene3dParseIni changed the text");
    }
    rc = checkScene3dEvery(&fromText, "text");
    if (rc != 0) return rc;
    UT_ASSERT_MSG(memcmp(&fromText, &info.scene3d, sizeof(fromText)) == 0,
                  "the skin source and the text reader disagree");
    return 0;
}

int run_skin_scene3d_values(void) {
    static const char ini[] =
        "[Scene3d]\n"
        "SkyTop=#000000\n"         /* black is a colour */
        "Grass=12345\n"            /* five digits */
        "Swamp=#1234567\n"         /* seven */
        "River=blue\n"             /* not hex */
        "Road=\n"                  /* empty */
        "  wall  =  0xA0B0C0  \r\n"   /* spaces, case and a CR */
        "Shadow=2\n"               /* over its range */
        "HazeDistance=0.01\n"      /* under it */
        "Unknown=#ffffff\n"        /* not a key */
        "[Scene3d-old]\n"
        "Roof=#ffffff\n";          /* another section */
    static const char ranges[] =
        "[Scene3d]\nShadow=-3\nHazeDistance=99\n";
    static const char badNumbers[] =
        "[scene3d]\nShadow=lots\nHazeDistance=1.0x\n";
    static const char emptyNumber[] =
        "[Scene3d]\nShadow=\nHazeDistance=nan\n";
    SkinScene3d s;
    SkinInfo info;

    /* No source and no text: every entry absent. */
    skinSourceReadIni(NULL, &info);
    UT_ASSERT(skinScene3dCount(&info.scene3d) == 0);
    UT_ASSERT(info.scene3d.grass == SKIN_COLOUR_NONE);
    UT_ASSERT(info.scene3d.shadow == SKIN_NUMBER_NONE);
    skinScene3dParseIni(NULL, 0, &s);
    UT_ASSERT(skinScene3dCount(&s) == 0);
    skinScene3dParseIni("[Skin]\nName=x\n", 14, &s);
    UT_ASSERT(skinScene3dCount(&s) == 0);

    skinScene3dParseIni(ini, sizeof(ini) - 1, &s);
    UT_ASSERT_MSG(s.skyTop == 0, "SkyTop is %d, want black", (int)s.skyTop);
    UT_ASSERT_MSG(s.grass == SKIN_COLOUR_NONE, "five digits read as a colour");
    UT_ASSERT_MSG(s.swamp == SKIN_COLOUR_NONE, "seven digits read as a colour");
    UT_ASSERT_MSG(s.river == SKIN_COLOUR_NONE, "'blue' read as a colour");
    UT_ASSERT_MSG(s.road == SKIN_COLOUR_NONE, "an empty value read as a colour");
    UT_ASSERT_MSG(s.wall == 0xa0b0c0, "Wall is %06x, want a0b0c0",
                  (unsigned)s.wall);
    UT_ASSERT_MSG(s.shadow == SKIN_SCENE3D_SHADOW_MAX,
                  "Shadow=2 gave %f, want it held to %f", (double)s.shadow,
                  (double)SKIN_SCENE3D_SHADOW_MAX);
    UT_ASSERT_MSG(s.hazeDistance == SKIN_SCENE3D_HAZE_DISTANCE_MIN,
                  "HazeDistance=0.01 gave %f, want it held to %f",
                  (double)s.hazeDistance,
                  (double)SKIN_SCENE3D_HAZE_DISTANCE_MIN);
    UT_ASSERT_MSG(s.roof == SKIN_COLOUR_NONE,
                  "a key in another section was read");
    UT_ASSERT_MSG(skinScene3dCount(&s) == 4, "%d entries set, want 4",
                  skinScene3dCount(&s));

    UT_ASSERT_MSG(s.look == SKIN_LOOK_NONE, "Look set with none given");

    /* Look takes its names alone, in any case; anything else leaves it. */
    skinScene3dParseIni("[Scene3d]\nLook=Fancy\n", 21, &s);
    UT_ASSERT_MSG(s.look == SKIN_LOOK_NONE, "'Fancy' read as a look");
    UT_ASSERT(skinScene3dCount(&s) == 0);
    skinScene3dParseIni("[Scene3d]\nLook = PLAIN\nLook=x\n", 30, &s);
    UT_ASSERT_MSG(s.look == SKIN_LOOK_PLAIN, "Look is %d, want plain",
                  (int)s.look);
    UT_ASSERT(skinScene3dCount(&s) == 1);

    skinScene3dParseIni(ranges, sizeof(ranges) - 1, &s);
    UT_ASSERT(s.shadow == SKIN_SCENE3D_SHADOW_MIN);
    UT_ASSERT(s.hazeDistance == SKIN_SCENE3D_HAZE_DISTANCE_MAX);

    skinScene3dParseIni(badNumbers, sizeof(badNumbers) - 1, &s);
    UT_ASSERT_MSG(s.shadow == SKIN_NUMBER_NONE, "'lots' read as a number");
    UT_ASSERT_MSG(s.hazeDistance == SKIN_NUMBER_NONE,
                  "'1.0x' read as a number");

    skinScene3dParseIni(emptyNumber, sizeof(emptyNumber) - 1, &s);
    UT_ASSERT_MSG(s.shadow == SKIN_NUMBER_NONE, "an empty number was read");
    UT_ASSERT_MSG(s.hazeDistance == SKIN_NUMBER_NONE, "'nan' was read");

    /* Grid takes Light as well as the switch's words. */
    skinScene3dParseIni("[Scene3d]\nGrid=Light\n", 21, &s);
    UT_ASSERT_MSG(s.grid == SKIN_GRID_LIGHT, "Grid=Light gave %d, want %d",
                  (int)s.grid, SKIN_GRID_LIGHT);
    skinScene3dParseIni("[Scene3d]\nWaterGrid=Light\n", 26, &s);
    UT_ASSERT_MSG(s.waterGrid == SKIN_CHOICE_NONE,
                  "WaterGrid read Light, a word only Grid takes");

    /* One key by itself. */
    skinScene3dClear(&s);
    UT_ASSERT(skinScene3dApplyKey(&s, "FOAM", "#123456"));
    UT_ASSERT(!skinScene3dApplyKey(&s, "Foams", "#123456"));
    UT_ASSERT(s.foam == 0x123456);
    UT_ASSERT(skinScene3dCount(&s) == 1);
    return 0;
}

int run_skin_scene3d_zip(void) {
    static char text[4096];
    SkinSource *src;
    SkinInfo info;
    int rc;

    rc = writeScene3dSkin(SCENE3D_DIR, text, sizeof(text));
    if (rc == 0 && !skinSourceZipDirectory(SCENE3D_DIR, SCENE3D_ZIP, "wrapped")) {
        rc = -1;
    }
    removeSkinDir(SCENE3D_DIR);
    if (rc != 0) {
        remove(SCENE3D_ZIP);
        UT_FAIL("could not make %s", SCENE3D_ZIP);
    }
    src = skinSourceOpen(SCENE3D_ZIP);
    if (src == NULL) {
        remove(SCENE3D_ZIP);
        UT_FAIL("skinSourceOpen('%s') failed", SCENE3D_ZIP);
    }
    skinSourceReadIni(src, &info);
    skinSourceClose(src);
    remove(SCENE3D_ZIP);
    return checkScene3dEvery(&info.scene3d, "zip");
}

/* Where things go on a skin's models, as [Scene3d] numbers: each held to its
 * range, those below zero kept, and each standing on its own. */
int run_skin_scene3d_points(void) {
    static const char ini[] =
        "[Scene3d]\n"
        "TankMuzzleHeight=5\n"       /* over its range */
        "TankMuzzleAhead=0.65\n"
        "TankAerial=0\n"             /* 0 is a value: no aerial */
        "TankAerialRight=-0.25\n"    /* below zero, and inside the range */
        "TankAerialAhead=-3\n"       /* under its range */
        "tankaerialfoot = 0.4 \n"    /* key case and spaces */
        "BoatDeckHeight=-0.5\n"      /* under a range that starts at 0 */
        "BaseBeamFoot=high\n"        /* not a number */
        "TankExhaustHeight=\n";      /* empty */
    SkinScene3d s;

    skinScene3dParseIni(ini, sizeof(ini) - 1, &s);
    UT_ASSERT_MSG(s.tankMuzzleHeight == SKIN_SCENE3D_TANK_HEIGHT_MAX,
                  "TankMuzzleHeight=5 gave %f", (double)s.tankMuzzleHeight);
    UT_ASSERT(s.tankMuzzleAhead == 0.65f);
    UT_ASSERT(s.tankAerial == 0.0f);
    UT_ASSERT(s.tankAerialRight == -0.25f);
    UT_ASSERT_MSG(s.tankAerialAhead == SKIN_SCENE3D_TANK_AHEAD_MIN,
                  "TankAerialAhead=-3 gave %f", (double)s.tankAerialAhead);
    UT_ASSERT(s.tankAerialFoot == 0.4f);
    UT_ASSERT_MSG(s.boatDeckHeight == SKIN_SCENE3D_BOAT_DECK_MIN,
                  "BoatDeckHeight=-0.5 gave %f", (double)s.boatDeckHeight);
    UT_ASSERT(s.baseBeamFoot == SKIN_NUMBER_NONE);
    UT_ASSERT(s.tankExhaustHeight == SKIN_NUMBER_NONE);
    /* Never named. */
    UT_ASSERT(s.tankExhaust == SKIN_NUMBER_NONE);
    UT_ASSERT(s.tankSmokeAhead == SKIN_NUMBER_NONE);
    UT_ASSERT(s.grass == SKIN_COLOUR_NONE);
    /* A number below zero is set, and every range is above "absent". */
    UT_ASSERT(SKIN_NUMBER_SET(s.tankAerialRight));
    UT_ASSERT(SKIN_NUMBER_SET(SKIN_SCENE3D_TANK_AHEAD_MIN));
    UT_ASSERT(SKIN_NUMBER_SET(SKIN_SCENE3D_TANK_RIGHT_MIN));
    UT_ASSERT(!SKIN_NUMBER_SET(SKIN_NUMBER_NONE));
    UT_ASSERT_MSG(skinScene3dCount(&s) == 7, "%d entries set, want 7",
                  skinScene3dCount(&s));

    /* One key by itself. */
    skinScene3dClear(&s);
    UT_ASSERT(skinScene3dApplyKey(&s, "TankSmokeAhead", "-0.2"));
    UT_ASSERT(s.tankSmokeAhead == -0.2f);
    UT_ASSERT(skinScene3dCount(&s) == 1);
    UT_ASSERT(!skinScene3dApplyKey(&s, "TankSmoke", "1"));
    return 0;
}

/* ---- a skin's 3d/ folder through a zip and back ----
 *
 * A folder skin with files at its top level, in sounds/ and in 3d/ is zipped
 * as the Workshop publish zips it, opened from the zip, and extracted to a
 * new folder as the publish's rebuild of an archive extracts it. Every file
 * comes through byte for byte and reads the same from each, and what no
 * reader looks at is left out. */

#define ROUND_DIR     "skin_3d_round_dir"
#define ROUND_ZIP     "skin_3d_round.wsf"
#define ROUND_WRAPPED "skin_3d_round_wrapped.wsf"
#define ROUND_OUT     "skin_3d_round_out"
#define ROUND_REZIP   "skin_3d_round_rezip.wsf"

/* The files the folder holds, as a reader names them. */
static const char *const kRoundFiles[] = {
    "skin.ini",
    "grass.png",
    "readme.txt",
    "sounds/bubbles.wav",
    "3d/tank.glb",
    "3d/ground_grass.png",
};
#define ROUND_FILES (int)(sizeof(kRoundFiles) / sizeof(kRoundFiles[0]))

/* File i's bytes: a few hundred of them, zeros among them, different for
 * each file. */
static size_t roundBytes(int i, unsigned char *out, size_t max) {
    size_t n = 200 + (size_t)i * 97, k;
    if (i == 0) {
        static const char ini[] =
            "[Skin]\nName=Round Trip\n\n[Scene3d]\nGrass=#123456\n"
            "TankMuzzleHeight=0.2\nTankAerial=0\nBoatDeckHeight=0.18\n";
        n = sizeof(ini) - 1;
        memcpy(out, ini, n);
        return n;
    }
    if (n > max) n = max;
    for (k = 0; k < n; k++) {
        out[k] = (unsigned char)((k * 37u + (unsigned)i * 11u) & 0xffu);
    }
    return n;
}

static int writeRoundFile(const char *dir, const char *name,
                          const unsigned char *bytes, size_t len) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    UT_ASSERT_MSG(SDL_SaveFile(path, bytes, len), "writing '%s' failed", path);
    return 0;
}

static int writeRoundSkin(void) {
    unsigned char bytes[1024];
    int i, rc;
    SDL_CreateDirectory(ROUND_DIR);
    SDL_CreateDirectory(ROUND_DIR "/sounds");
    SDL_CreateDirectory(ROUND_DIR "/3d");
    /* A folder under 3d/ is not read, nor anything in it. */
    SDL_CreateDirectory(ROUND_DIR "/3d/blend");
    for (i = 0; i < ROUND_FILES; i++) {
        size_t len = roundBytes(i, bytes, sizeof(bytes));
        rc = writeRoundFile(ROUND_DIR, kRoundFiles[i], bytes, len);
        if (rc != 0) return rc;
    }
    rc = writeRoundFile(ROUND_DIR, "3d/blend/tank.blend",
                        (const unsigned char *)"not read", 8);
    /* Housekeeping a file manager leaves, which no reader takes. */
    if (rc == 0) {
        rc = writeRoundFile(ROUND_DIR, "3d/.DS_Store",
                            (const unsigned char *)"finder", 6);
    }
    if (rc == 0) {
        rc = writeRoundFile(ROUND_DIR, "3d/._tank.glb",
                            (const unsigned char *)"double", 6);
    }
    return rc;
}

static void removeRoundDir(const char *dir) {
    char sub[512];
    snprintf(sub, sizeof(sub), "%s/3d/blend", dir);
    removeDirFiles(sub);
    SDL_RemovePath(sub);
    removeSkinDir(dir);
}

/* Every file reads from src as the folder holds it, and the ini parses to
 * the folder's. */
static int checkRoundSource(SkinSource *src, const SkinInfo *want,
                            const char *label) {
    unsigned char bytes[1024];
    SkinInfo info;
    int i;
    for (i = 0; i < ROUND_FILES; i++) {
        size_t len = roundBytes(i, bytes, sizeof(bytes));
        void *got = NULL;
        size_t gotLen = 0;
        UT_ASSERT_MSG(skinSourceRead(src, kRoundFiles[i], &got, &gotLen),
                      "%s: reading %s failed", label, kRoundFiles[i]);
        if (gotLen != len || memcmp(got, bytes, len) != 0) {
            SDL_free(got);
            UT_FAIL("%s: %s differs (%d bytes, want %d)", label,
                    kRoundFiles[i], (int)gotLen, (int)len);
        }
        SDL_free(got);
    }
    UT_ASSERT_MSG(!skinSourceExists(src, "3d/blend/tank.blend") &&
                  !skinSourceExists(src, "blend/tank.blend"),
                  "%s: a file under 3d/blend/ is in the index", label);
    /* The folder itself indexes every name it holds; what came through a
     * zip has no housekeeping left. */
    UT_ASSERT_MSG(strcmp(label, "folder") == 0 ||
                  (!skinSourceExists(src, "3d/.ds_store") &&
                   !skinSourceExists(src, "3d/._tank.glb")),
                  "%s: housekeeping under 3d/ is in the index", label);
    skinSourceReadIni(src, &info);
    UT_ASSERT_MSG(memcmp(&info, want, sizeof(info)) == 0,
                  "%s: skin.ini reads differently", label);
    return 0;
}

/* The extracted folder holds each file byte for byte, and nothing the
 * folder skin had that no reader takes. */
static int checkRoundFolder(const char *dir, const char *label) {
    unsigned char bytes[1024];
    char path[512];
    SDL_PathInfo pi;
    int i;
    for (i = 0; i < ROUND_FILES; i++) {
        size_t len = roundBytes(i, bytes, sizeof(bytes)), gotLen = 0;
        void *got;
        snprintf(path, sizeof(path), "%s/%s", dir, kRoundFiles[i]);
        got = SDL_LoadFile(path, &gotLen);
        UT_ASSERT_MSG(got != NULL, "%s: %s was not written", label, path);
        if (gotLen != len || memcmp(got, bytes, len) != 0) {
            SDL_free(got);
            UT_FAIL("%s: %s differs", label, path);
        }
        SDL_free(got);
    }
    snprintf(path, sizeof(path), "%s/3d/blend", dir);
    UT_ASSERT_MSG(!SDL_GetPathInfo(path, &pi), "%s: %s was written", label,
                  path);
    snprintf(path, sizeof(path), "%s/3d/.ds_store", dir);
    UT_ASSERT_MSG(!SDL_GetPathInfo(path, &pi), "%s: %s was written", label,
                  path);
    return 0;
}

/* Whether the archive has an entry of exactly this name. */
static bool zipHasEntry(const char *zipPath, const char *name) {
    unzFile zf = unzOpen(zipPath);
    bool found;
    if (zf == NULL) return false;
    found = unzLocateFile(zf, name, 1) == UNZ_OK;
    unzClose(zf);
    return found;
}

static int checkRoundTrip(void) {
    static const char *const kZips[] = { ROUND_ZIP, ROUND_WRAPPED };
    SkinSource *src;
    SkinInfo want;
    int rc, z;

    rc = writeRoundSkin();
    if (rc != 0) return rc;
    src = skinSourceOpen(ROUND_DIR);
    UT_ASSERT_MSG(src != NULL, "skinSourceOpen('%s') failed", ROUND_DIR);
    skinSourceReadIni(src, &want);
    rc = checkRoundSource(src, &want, "folder");
    skinSourceClose(src);
    if (rc != 0) return rc;
    UT_ASSERT(strcmp(want.name, "Round Trip") == 0);
    UT_ASSERT(want.scene3d.tankMuzzleHeight == 0.2f);
    UT_ASSERT(want.scene3d.boatDeckHeight == 0.18f);

    UT_ASSERT(skinSourceZipDirectory(ROUND_DIR, ROUND_ZIP, NULL));
    UT_ASSERT(skinSourceZipDirectory(ROUND_DIR, ROUND_WRAPPED, "round"));
    /* The zip carries the 3d/ files under their own names, and leaves out
     * the folder under 3d/ and the housekeeping. */
    UT_ASSERT(zipHasEntry(ROUND_ZIP, "3d/tank.glb"));
    UT_ASSERT(zipHasEntry(ROUND_ZIP, "3d/ground_grass.png"));
    UT_ASSERT(zipHasEntry(ROUND_ZIP, "sounds/bubbles.wav"));
    UT_ASSERT(zipHasEntry(ROUND_WRAPPED, "round/3d/tank.glb"));
    UT_ASSERT(!zipHasEntry(ROUND_ZIP, "3d/blend/tank.blend"));
    UT_ASSERT(!zipHasEntry(ROUND_ZIP, "3d/.DS_Store"));
    UT_ASSERT(!zipHasEntry(ROUND_ZIP, "3d/._tank.glb"));

    for (z = 0; z < 2; z++) {
        src = skinSourceOpen(kZips[z]);
        UT_ASSERT_MSG(src != NULL, "skinSourceOpen('%s') failed", kZips[z]);
        rc = checkRoundSource(src, &want, kZips[z]);
        if (rc == 0 && !skinSourceExtractTo(src, ROUND_OUT)) rc = -1;
        skinSourceClose(src);
        UT_ASSERT_MSG(rc == 0, "%s: reading or extracting failed", kZips[z]);
        rc = checkRoundFolder(ROUND_OUT, kZips[z]);
        if (rc != 0) return rc;
        /* And the extracted folder reads as the first did. */
        src = skinSourceOpen(ROUND_OUT);
        UT_ASSERT_MSG(src != NULL, "skinSourceOpen('%s') failed", ROUND_OUT);
        rc = checkRoundSource(src, &want, "extracted");
        skinSourceClose(src);
        removeRoundDir(ROUND_OUT);
        if (rc != 0) return rc;
    }

    /* Publishing writes the Workshop id into an archive by extracting it,
     * editing skin.ini and zipping it again: the 3d/ files come through. */
    UT_ASSERT(skinSourceZipDirectory(ROUND_DIR, ROUND_REZIP, NULL));
    UT_ASSERT(skinSetWorkshopId(ROUND_REZIP, 4242ULL, 0));
    src = skinSourceOpen(ROUND_REZIP);
    UT_ASSERT(src != NULL);
    {
        unsigned char bytes[1024];
        void *got = NULL;
        size_t gotLen = 0, len = roundBytes(4, bytes, sizeof(bytes));
        SkinInfo info;
        bool same;
        skinSourceReadIni(src, &info);
        same = skinSourceRead(src, "3d/tank.glb", &got, &gotLen) &&
               gotLen == len && memcmp(got, bytes, len) == 0;
        SDL_free(got);
        skinSourceClose(src);
        UT_ASSERT_MSG(same, "3d/tank.glb did not survive the Workshop id "
                            "rewrite");
        UT_ASSERT(info.workshopId == 4242ULL);
        UT_ASSERT(info.scene3d.boatDeckHeight == 0.18f);
    }
    return 0;
}

int run_skin_source_3d_round_trip(void) {
    int rc;
    removeRoundDir(ROUND_DIR);
    removeRoundDir(ROUND_OUT);
    rc = checkRoundTrip();
    removeRoundDir(ROUND_DIR);
    removeRoundDir(ROUND_OUT);
    remove(ROUND_ZIP);
    remove(ROUND_WRAPPED);
    remove(ROUND_REZIP);
    return rc;
}

/* Names inside 3d/ are held to the same rules as any other: one that would
 * climb out of the skin, or that names a drive, is never indexed and never
 * written; housekeeping is dropped; one in a folder under 3d/ is indexed but
 * not extracted, since nothing reads it there; and an archiver's spelling of
 * a good name (backslashes, capitals, a leading slash) still finds it. */
#define HOSTILE3D_ZIP     "skin_3d_hostile_test.wsf"
#define HOSTILE3D_PARENT  "skin_3d_hostile_parent"
#define HOSTILE3D_DIR     HOSTILE3D_PARENT "/scratch"
#define HOSTILE3D_ESCAPE  "skin_3d_escaped.txt"

static int checkHostile3d(void) {
    static const char *const kRefused[] = {
        "3d/../../" HOSTILE3D_ESCAPE,
        "3d/../skin.ini",
        "3d/./boat.glb",
        "3d//base.glb",
        "3d/c:mine.glb",
        "3d/..",
    };
    SkinSource *src;
    zipFile zf;
    SDL_PathInfo pi;
    size_t i;
    void *buf;
    size_t len = 0;

    zf = zipOpen(HOSTILE3D_ZIP, APPEND_STATUS_CREATE);
    UT_ASSERT_MSG(zf != NULL, "could not create %s", HOSTILE3D_ZIP);
    if (zipPutRaw(zf, "skin.ini", "[Skin]\nName=Hostile 3d\n") != 0 ||
        zipPutRaw(zf, "3d/tank.glb", "tank") != 0 ||
        zipPutRaw(zf, "3D\\SHELL.GLB", "shell") != 0 ||
        zipPutRaw(zf, "/3d/wreck.glb", "wreck") != 0 ||
        zipPutRaw(zf, "3d/sub/deep.glb", "deep") != 0 ||
        zipPutRaw(zf, "3d/._tank.glb", "double") != 0) {
        zipClose(zf, NULL);
        UT_FAIL("could not write the entries");
    }
    for (i = 0; i < sizeof(kRefused) / sizeof(kRefused[0]); i++) {
        if (zipPutRaw(zf, kRefused[i], "escaped") != 0) {
            zipClose(zf, NULL);
            UT_FAIL("could not write '%s'", kRefused[i]);
        }
    }
    zipClose(zf, NULL);

    src = skinSourceOpen(HOSTILE3D_ZIP);
    UT_ASSERT_MSG(src != NULL, "the archive did not open");
    if (!skinSourceExists(src, "3d/tank.glb") ||
        !skinSourceExists(src, "3d/shell.glb") ||
        !skinSourceExists(src, "3d/wreck.glb") ||
        !skinSourceExists(src, "3d/sub/deep.glb")) {
        skinSourceClose(src);
        UT_FAIL("a good name under 3d/ did not resolve");
    }
    if (skinSourceExists(src, "3d/._tank.glb")) {
        skinSourceClose(src);
        UT_FAIL("housekeeping under 3d/ was indexed");
    }
    for (i = 0; i < sizeof(kRefused) / sizeof(kRefused[0]); i++) {
        if (skinSourceExists(src, kRefused[i])) {
            skinSourceClose(src);
            UT_FAIL("'%s' was indexed", kRefused[i]);
        }
    }
    if (skinSourceExists(src, HOSTILE3D_ESCAPE) ||
        skinSourceExists(src, "boat.glb") || skinSourceExists(src, "base.glb")) {
        skinSourceClose(src);
        UT_FAIL("a refused name resolved by another spelling");
    }

    if (!skinSourceExtractTo(src, HOSTILE3D_DIR)) {
        skinSourceClose(src);
        UT_FAIL("extraction failed outright");
    }
    skinSourceClose(src);
    UT_ASSERT_MSG(!SDL_GetPathInfo(HOSTILE3D_PARENT "/" HOSTILE3D_ESCAPE, &pi),
                  "extraction wrote outside the scratch directory");
    UT_ASSERT_MSG(!SDL_GetPathInfo(HOSTILE3D_DIR "/3d/sub", &pi),
                  "extraction wrote a folder under 3d/");
    buf = SDL_LoadFile(HOSTILE3D_DIR "/3d/tank.glb", &len);
    UT_ASSERT_MSG(buf != NULL && len == 4, "3d/tank.glb was not extracted");
    SDL_free(buf);
    buf = SDL_LoadFile(HOSTILE3D_DIR "/3d/shell.glb", &len);
    UT_ASSERT_MSG(buf != NULL && len == 5, "3d/shell.glb was not extracted");
    SDL_free(buf);
    buf = SDL_LoadFile(HOSTILE3D_DIR "/skin.ini", &len);
    UT_ASSERT_MSG(buf != NULL &&
                  strstr((const char *)buf, "Hostile 3d") != NULL,
                  "skin.ini was not extracted, or was overwritten");
    SDL_free(buf);
    return 0;
}

int run_skin_source_3d_hostile(void) {
    int rc;
    remove(HOSTILE3D_ZIP);
    remove(HOSTILE3D_PARENT "/" HOSTILE3D_ESCAPE);
    removeSkinDir(HOSTILE3D_DIR);
    SDL_CreateDirectory(HOSTILE3D_PARENT);
    rc = checkHostile3d();
    remove(HOSTILE3D_ZIP);
    remove(HOSTILE3D_PARENT "/" HOSTILE3D_ESCAPE);
    removeSkinDir(HOSTILE3D_DIR);
    SDL_RemovePath(HOSTILE3D_PARENT);
    return rc;
}

/* ---- which views a skin has anything for ----
 *
 * Small skins, each a folder and then the .wsf made from it, which must give
 * the same answer. The files' bytes do not matter: the names decide, and for
 * the 3D view the [Scene3d] keys. */

#define CONTENT_DIR "skin_content_test_dir"
#define CONTENT_ZIP "skin_content_test.wsf"

static const struct {
    const char *what;
    const char *ini;       /* NULL: no skin.ini */
    const char *files[3];
    SkinContent want;
} kContentSkins[] = {
    { "a sprite's .png", "[Skin]\nName=A\n", { "grass.png" },
      SKIN_CONTENT_2D },
    { "a sprite's .svg, with no skin.ini", NULL, { "road_t1.svg" },
      SKIN_CONTENT_2D },
    { "a finer .png alone", "[Skin]\nName=A\n", { "tank_self_00@4x.png" },
      SKIN_CONTENT_2D },
    { "a whole sheet, in capitals", "[Skin]\nName=A\n", { "SKIN32.BMP" },
      SKIN_CONTENT_2D },
    { "a background", "[Skin]\nName=A\n", { "background.bmp" },
      SKIN_CONTENT_2D },
    { "a 3d folder", "[Skin]\nName=A\n", { "3d/tank.glb" },
      SKIN_CONTENT_3D },
    { "[Scene3d] keys", "[Skin]\nName=A\n[Scene3d]\nGrass=#123456\n",
      { NULL }, SKIN_CONTENT_3D },
    /* A picture that is no sprite, and the 2D map's colours, are not 2D
       art. */
    { "a 3d folder, a preview picture and [MapPalette]",
      "[Skin]\nName=A\n[MapPalette]\nGrass=#123456\n",
      { "3d/tank.glb", "preview.png" }, SKIN_CONTENT_3D },
    { "sprites and a 3d folder", "[Skin]\nName=A\n",
      { "grass.png", "3d/tank.glb" }, SKIN_CONTENT_BOTH },
    { "sprites and [Scene3d] keys",
      "[Skin]\nName=A\n[Scene3d]\nGrass=#123456\n", { "grass.png" },
      SKIN_CONTENT_BOTH },
    { "sounds alone", "[Skin]\nName=A\n", { "sounds/bubbles.wav" },
      SKIN_CONTENT_NONE },
};

static int checkContent(const char *path, int i, const char *label) {
    SkinSource *src = skinSourceOpen(path);
    SkinContent first, again;
    bool only2d;
    UT_ASSERT_MSG(src != NULL, "%s (%s) did not open", kContentSkins[i].what,
                  label);
    first  = skinSourceContent(src);
    again  = skinSourceContent(src);
    only2d = skinSourceIs2dOnly(src);
    skinSourceClose(src);
    UT_ASSERT_MSG(first == kContentSkins[i].want, "%s (%s) gave %d, want %d",
                  kContentSkins[i].what, label, (int)first,
                  (int)kContentSkins[i].want);
    UT_ASSERT_MSG(again == first, "%s (%s) gave %d the second time",
                  kContentSkins[i].what, label, (int)again);
    UT_ASSERT_MSG(only2d == ((first & SKIN_CONTENT_3D) == 0),
                  "%s (%s): the 2D only rule disagrees", kContentSkins[i].what,
                  label);
    return 0;
}

static int checkContentSkin(int i) {
    const unsigned char bytes[] = { 1, 2, 3, 4 };
    int f, rc = 0;
    SDL_CreateDirectory(CONTENT_DIR);
    SDL_CreateDirectory(CONTENT_DIR "/sounds");
    SDL_CreateDirectory(CONTENT_DIR "/3d");
    if (kContentSkins[i].ini != NULL) {
        rc = writeRoundFile(CONTENT_DIR, "skin.ini",
                            (const unsigned char *)kContentSkins[i].ini,
                            strlen(kContentSkins[i].ini));
    }
    for (f = 0; rc == 0 && f < 3 && kContentSkins[i].files[f] != NULL; f++) {
        rc = writeRoundFile(CONTENT_DIR, kContentSkins[i].files[f], bytes,
                            sizeof(bytes));
    }
    if (rc == 0) rc = checkContent(CONTENT_DIR, i, "folder");
    if (rc == 0) {
        UT_ASSERT(skinSourceZipDirectory(CONTENT_DIR, CONTENT_ZIP, "wrapped"));
        rc = checkContent(CONTENT_ZIP, i, "zip");
    }
    return rc;
}

int run_skin_source_content(void) {
    int i, rc = 0;
    UT_ASSERT(skinSourceContent(NULL) == SKIN_CONTENT_NONE);
    UT_ASSERT(SKIN_CONTENT_BOTH == (SKIN_CONTENT_2D | SKIN_CONTENT_3D));
    for (i = 0; rc == 0 &&
                i < (int)(sizeof(kContentSkins) / sizeof(kContentSkins[0]));
         i++) {
        rc = checkContentSkin(i);
        removeSkinDir(CONTENT_DIR);
        remove(CONTENT_ZIP);
    }
    return rc;
}
