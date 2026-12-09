/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * A build without WINBOLO_HEIGHTS and maps that have ground heights. The
 * file is compiled only in such a build; the build with heights has
 * test_map_height.c and the other height cases in its place.
 *
 *   heights_off_map_reads_flat     - a map file with a height chunk reads
 *     without error and flat, from a file and from memory, and the bytes
 *     that tell two maps apart are its body alone.
 *   heights_off_wire_reads_flat    - a compressed map with heights, as a
 *     server built with them sends one, loads flat; one that is cut short is
 *     still refused; a compressed map made here carries none; and a rules
 *     event with the three height bytes set after tank_free_steering reads
 *     back with that rule as sent.
 *   heights_off_seed_reads_flat    - a random map seed that asks for hills
 *     reads as the flat map of the same seed, a seed written here asks for
 *     none, and a generator config that asks for hills makes flat ground.
 *   heights_off_editor_keeps_heights - the Map Editor's read carries a
 *     file's heights, a mirror moves them with the terrain, mapWrite puts
 *     them back in the file, and the game's own read of that file is flat.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "global.h"
#include "types.h"
#include "bolo_map.h"
#include "bolo_map_validate.h"
#include "pillbox.h"
#include "bases.h"
#include "starts.h"
#include "mapgen.h"
#include "sim_rules.h"
#include "control_event.h"
#include "transport_control_codec.h"
#include "mapeditor_symmetry.h"
#include "test_harness.h"

typedef struct {
    map       mp;
    pillboxes pb;
    bases     bs;
    starts    ss;
} HoWorld;

static void hoCreate(HoWorld *w) {
    mapCreate(&w->mp);
    pillsCreate(&w->pb);
    basesCreate(&w->bs);
    startsCreate(&w->ss);
}

static void hoDestroy(HoWorld *w) {
    startsDestroy(&w->ss);
    basesDestroy(&w->bs);
    pillsDestroy(&w->pb);
    mapDestroy(&w->mp);
}

/* The whole of a file. The caller frees it. */
static uint8_t *hoReadFile(const char *path, size_t *outLen) {
    FILE    *f = fopen(path, "rb");
    long     size;
    uint8_t *buf;

    *outLen = 0;
    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = (uint8_t *) malloc((size_t) size + 1);
    if (buf != NULL && fread(buf, 1, (size_t) size, f) == (size_t) size) {
        *outLen = (size_t) size;
    } else {
        free(buf);
        buf = NULL;
    }
    fclose(f);
    return buf;
}

/* How many squares of the map are above 0. */
static int hoRaised(HoWorld *w) {
    int x, y;
    int count = 0;

    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            if (w->mp->height[x][y] != 0) {
                count++;
            }
        }
    }
    return count;
}

static void hoFixturePath(char *path, size_t cap) {
    snprintf(path, cap, "%s/hills_small.map", WB_MAP_FIXTURE_DIR);
}

int run_heights_off_map_reads_flat(void) {
    HoWorld        w;
    char           path[1024];
    size_t         len = 0;
    uint8_t       *bytes;
    size_t         at = 0;
    size_t         chunkLen = 0;
    unsigned char *identity = NULL;
    size_t         identityLen = 0;

    hoFixturePath(path, sizeof(path));
    bytes = hoReadFile(path, &len);
    UT_ASSERT_MSG(bytes != NULL, "%s could not be read", path);
    /* The file does have heights, or the rest of this would prove nothing. */
    UT_ASSERT_MSG(boloMapFindChunk(bytes, len, BOLO_MAP_HEIGHT_CHUNK_MAGIC,
                                   &at, &chunkLen),
                  "%s has no height chunk", path);

    hoCreate(&w);
    UT_ASSERT_MSG(mapRead(path, &w.mp, &w.pb, &w.bs, &w.ss) == TRUE,
                  "mapRead refused a map with heights");
    UT_ASSERT_MSG(mapHasHeights(&w.mp) == FALSE && hoRaised(&w) == 0,
                  "a map with heights read with %d raised squares",
                  hoRaised(&w));
    UT_ASSERT(mapGetHeight(&w.mp, 128, 128) == 0);
    hoDestroy(&w);

    hoCreate(&w);
    UT_ASSERT_MSG(mapReadFromMemory(bytes, (int) len, &w.mp, &w.pb, &w.bs,
                                    &w.ss) == TRUE,
                  "mapReadFromMemory refused a map with heights");
    UT_ASSERT_MSG(hoRaised(&w) == 0, "the map read from memory has heights");
    hoDestroy(&w);

    /* What two ends compare to tell a map: the body, with no chunk after
       it, so the file is the same map as its flat copy. */
    UT_ASSERT(boloMapIdentityBytes(bytes, len, &identity, &identityLen));
    UT_ASSERT_MSG(identityLen == at,
                  "the map's identity is %lu bytes, not its %lu byte body",
                  (unsigned long) identityLen, (unsigned long) at);
    UT_ASSERT(memcmp(identity, bytes, identityLen) == 0);
    free(identity);
    free(bytes);
    return 0;
}

int run_heights_off_wire_reads_flat(void) {
    ControlEncodeBodyFn enc = transportControlCodecBodyEncoder(CTRL_SIM_RULES);
    ControlDecodeBodyFn dec = transportControlCodecBodyDecoder(CTRL_SIM_RULES);
    ControlEvent        evt;
    ControlEvent        back;
    uint8_t             buf[1024];
    size_t              len = 0;
    SimRules            rules;
    HoWorld             w, r;
    BYTE               *blob;
    BYTE               *raw;
    BYTE               *sent;
    uLongf              rawLen;
    uLongf              sentLen;
    int                 blobLen;
    int                 x, y, i;

    blob = (BYTE *) malloc(MAP_COMPRESSED_MAX_SIZE);
    raw = (BYTE *) malloc(MAP_UNCOMPRESSED_SIZE + MAP_HEIGHT_ARRAY_LEN);
    sent = (BYTE *) malloc(MAP_COMPRESSED_MAX_SIZE);
    UT_ASSERT(blob != NULL && raw != NULL && sent != NULL);

    /* A map with heights in its array, which only the Map Editor's read
       leaves there, still goes out as a flat map: the stream is the header
       and the terrain and nothing more. */
    hoCreate(&w);
    for (x = 100; x <= 152; x++) {
        for (y = 100; y <= 152; y++) {
            w.mp->mapItem[x][y] = GRASS;
            mapSetHeight(&w.mp, (BYTE) x, (BYTE) y, 9);
        }
    }
    blobLen = mapSaveCompressedMap(&w.mp, &w.pb, &w.bs, &w.ss, blob,
                                   MAP_COMPRESSED_MAX_SIZE);
    UT_ASSERT(blobLen > 0);
    rawLen = MAP_UNCOMPRESSED_SIZE + MAP_HEIGHT_ARRAY_LEN;
    UT_ASSERT(uncompress(raw, &rawLen, blob, (uLong) blobLen) == Z_OK);
    UT_ASSERT_MSG(rawLen == MAP_UNCOMPRESSED_SIZE,
                  "a compressed map made here is %lu bytes unpacked, not the "
                  "%lu of a flat one", (unsigned long) rawLen,
                  (unsigned long) MAP_UNCOMPRESSED_SIZE);
    hoDestroy(&w);

    /* The same stream as a server built with heights sends it: the height
       array after the terrain, each byte less the one before. It loads, and
       the map is flat. */
    for (i = 0; i < MAP_HEIGHT_ARRAY_LEN; i++) {
        raw[MAP_UNCOMPRESSED_SIZE + i] = (BYTE) ((i % 97) == 0 ? 3 : 0);
    }
    sentLen = MAP_COMPRESSED_MAX_SIZE;
    UT_ASSERT(compress(sent, &sentLen, raw,
                       MAP_UNCOMPRESSED_SIZE + MAP_HEIGHT_ARRAY_LEN) == Z_OK);
    hoCreate(&r);
    UT_ASSERT_MSG(mapLoadCompressedMap(&r.mp, &r.pb, &r.bs, &r.ss, sent,
                                       (int) sentLen) == TRUE,
                  "a compressed map with heights was refused");
    UT_ASSERT_MSG(mapHasHeights(&r.mp) == FALSE && hoRaised(&r) == 0,
                  "a compressed map with heights loaded with %d raised "
                  "squares", hoRaised(&r));
    UT_ASSERT(r.mp->mapItem[120][120] == GRASS);

    /* A height array one byte short is neither map, here as anywhere. */
    sentLen = MAP_COMPRESSED_MAX_SIZE;
    UT_ASSERT(compress(sent, &sentLen, raw,
                       MAP_UNCOMPRESSED_SIZE + MAP_HEIGHT_ARRAY_LEN - 1) ==
              Z_OK);
    UT_ASSERT_MSG(mapLoadCompressedMap(&r.mp, &r.pb, &r.bs, &r.ss, sent,
                                       (int) sentLen) == FALSE,
                  "a height array one byte short was accepted");
    hoDestroy(&r);
    free(sent);
    free(raw);
    free(blob);

    /* The rules event. tank_free_steering is the first byte of the last
       list of the tail and the three height bytes follow it, so a body from
       this build stops at it, and the full body a server with the height
       rules on sends decodes with the rule this build has in its place. */
    UT_ASSERT(enc != NULL && dec != NULL);
    simRulesClassic(&rules);
    rules.tank_free_steering = 1;
    memset(&evt, 0, sizeof(evt));
    evt.type = CTRL_SIM_RULES;
#define HO_FILL(name) evt.u.simRules.name = rules.name;
    CTRL_SIM_RULES_ALL_FIELDS(HO_FILL)
#undef HO_FILL
    UT_ASSERT(enc(&evt, NULL, buf, sizeof(buf), &len) == ENCODE_OK);
    UT_ASSERT_MSG(len == CTRL_SIM_RULES_EXT4_BODY_LEN - 3,
                  "a rules event with tank_free_steering on is %lu bytes, "
                  "not %lu", (unsigned long) len,
                  (unsigned long) (CTRL_SIM_RULES_EXT4_BODY_LEN - 3));
    UT_ASSERT_MSG(buf[len - 1] == 1, "the tail ends %u, not 1", buf[len - 1]);
    UT_ASSERT(dec(buf, len, &back));
    UT_ASSERT(back.u.simRules.tank_free_steering == 1);
    /* As a server with the height rules on sends it. */
    buf[len] = 10;
    buf[len + 1] = 6;
    buf[len + 2] = 1;
    UT_ASSERT(dec(buf, len + 3, &back));
    UT_ASSERT(back.u.simRules.tank_free_steering == 1);
    /* A body that stops before it: free steering stays classic. */
    UT_ASSERT(dec(buf, len - 1, &back));
    UT_ASSERT(back.u.simRules.tank_free_steering == 0);
    /* One byte past the tail is refused, as it always is. */
    buf[len + 3] = 0;
    UT_ASSERT(!dec(buf, len + 4, &back));
    /* A rule number means the same rule in a build with heights. */
    UT_ASSERT(SIM_RULE_tank_free_steering == SIM_RULE_COUNT - 1);
    UT_ASSERT(SIM_RULE_tank_free_steering == SIM_RULE_pill_start_from_map + 1);
    /* No such rules are in the table a scenario or the lobby names. */
    UT_ASSERT(simRulesRuleIndex("height_slope_speed") < 0);
    UT_ASSERT(simRulesRuleIndex("height_step_block") < 0);
    UT_ASSERT(simRulesRuleIndex("height_sight") < 0);
    UT_ASSERT(simRulesRuleIndex("tank_free_steering") >= 0);
    return 0;
}

int run_heights_off_seed_reads_flat(void) {
    MapGenConfig cfg = mapGenDefaultConfig(MAPGEN_TOURNAMENT);
    MapGenConfig read;
    char         flat[64];
    char         hilly[64];
    char         again[64];
    HoWorld      w;

    /* A config that asks for hills is written as the flat seed. */
    cfg.seed = 12345;
    cfg.hills = 0;
    mapGenConfigToSeed(&cfg, flat, sizeof(flat));
    UT_ASSERT(flat[0] != '\0');
    cfg.hills = 5;
    mapGenConfigToSeed(&cfg, again, sizeof(again));
    UT_ASSERT_MSG(strcmp(flat, again) == 0,
                  "a config with hills wrote \"%s\", not the flat \"%s\"",
                  again, flat);

    /* The seed a build with heights writes for the same map with hills: it
       reads, as the flat map. */
    snprintf(hilly, sizeof(hilly), "%sY5", flat);
    read = mapGenDefaultConfig(MAPGEN_TOURNAMENT);
    read.hills = 7;
    UT_ASSERT_MSG(mapGenSeedToConfig(hilly, &read),
                  "the seed \"%s\" was refused", hilly);
    UT_ASSERT_MSG(read.hills == 0, "the seed \"%s\" read with hills %d",
                  hilly, read.hills);
    UT_ASSERT(read.seed == cfg.seed);
    mapGenConfigToSeed(&read, again, sizeof(again));
    UT_ASSERT(strcmp(flat, again) == 0);

    /* And the generator raises none, whatever the config says. */
    hoCreate(&w);
    cfg.x1 = MAP_MINE_EDGE_LEFT + 1;
    cfg.y1 = MAP_MINE_EDGE_TOP + 1;
    cfg.x2 = MAP_MINE_EDGE_RIGHT - 1;
    cfg.y2 = MAP_MINE_EDGE_BOTTOM - 1;
    cfg.hills = MAPGEN_HILLS_MAX;
    mapGenRun(w.mp, w.bs, w.pb, w.ss, &cfg);
    UT_ASSERT_MSG(hoRaised(&w) == 0,
                  "the generator raised %d squares", hoRaised(&w));
    hoDestroy(&w);
    return 0;
}

int run_heights_off_editor_keeps_heights(void) {
    HoWorld  first, saved, game;
    char     fixture[1024];
    char     path[1024];
    size_t   len = 0;
    uint8_t *bytes;
    size_t   at = 0;
    size_t   chunkLen = 0;
    int      x, y;
    int      raised;
    BYTE     leftHeight, rightHeight, leftTile, rightTile;

    hoFixturePath(fixture, sizeof(fixture));
    UT_ASSERT(utScratchPath(path, sizeof(path), "kept.map"));

    /* The editor's read carries the heights the game's read leaves out. */
    hoCreate(&first);
    UT_ASSERT_MSG(mapReadCarryHeights(fixture, &first.mp, &first.pb,
                                      &first.bs, &first.ss) == TRUE,
                  "the editor's read refused %s", fixture);
    raised = hoRaised(&first);
    UT_ASSERT_MSG(raised > 0 && mapHasHeights(&first.mp) == TRUE,
                  "the editor's read left the map flat");

    /* Saved as it was read, the file holds the same heights. */
    UT_ASSERT_MSG(mapWrite(path, &first.mp, &first.pb, &first.bs,
                           &first.ss) == TRUE, "mapWrite failed");
    bytes = hoReadFile(path, &len);
    UT_ASSERT(bytes != NULL);
    UT_ASSERT_MSG(boloMapFindChunk(bytes, len, BOLO_MAP_HEIGHT_CHUNK_MAGIC,
                                   &at, &chunkLen),
                  "the saved map has no height chunk");
    hoCreate(&saved);
    UT_ASSERT(mapReadFromMemoryCarryHeights(bytes, (int) len, &saved.mp,
                                            &saved.pb, &saved.bs,
                                            &saved.ss) == TRUE);
    free(bytes);
    UT_ASSERT_MSG(memcmp(saved.mp->height, first.mp->height,
                         sizeof(first.mp->height)) == 0,
                  "the heights changed between the read and the save");
    UT_ASSERT(memcmp(saved.mp->mapItem, first.mp->mapItem,
                     sizeof(first.mp->mapItem)) == 0);

    /* The game reads the saved file flat. */
    hoCreate(&game);
    UT_ASSERT(mapRead(path, &game.mp, &game.pb, &game.bs, &game.ss) == TRUE);
    UT_ASSERT_MSG(hoRaised(&game) == 0, "the game's read of it has heights");
    hoDestroy(&game);

    /* An edit that moves terrain moves the heights it carries with it: a
       mirror of the whole map swaps each row end for end. The tallest
       square of the fixture and the square opposite it trade places. */
    {
        int bestX = 0, bestY = 0;
        const int x1 = MAP_MINE_EDGE_LEFT + 1;
        const int x2 = MAP_MINE_EDGE_RIGHT - 1;

        for (x = x1; x <= x2; x++) {
            for (y = 0; y < MAP_ARRAY_SIZE; y++) {
                if (first.mp->height[x][y] > first.mp->height[bestX][bestY]) {
                    bestX = x;
                    bestY = y;
                }
            }
        }
        leftHeight = first.mp->height[bestX][bestY];
        leftTile = first.mp->mapItem[bestX][bestY];
        rightHeight = first.mp->height[x1 + x2 - bestX][bestY];
        rightTile = first.mp->mapItem[x1 + x2 - bestX][bestY];
        symmetryMirrorH(first.mp, first.bs, first.pb, first.ss, x1,
                        MAP_MINE_EDGE_TOP + 1, x2, MAP_MINE_EDGE_BOTTOM - 1);
        UT_ASSERT_MSG(first.mp->height[x1 + x2 - bestX][bestY] == leftHeight &&
                      first.mp->mapItem[x1 + x2 - bestX][bestY] == leftTile &&
                      first.mp->height[bestX][bestY] == rightHeight &&
                      first.mp->mapItem[bestX][bestY] == rightTile,
                      "the mirror did not move the height at (%d,%d) with "
                      "its terrain", bestX, bestY);
        UT_ASSERT(hoRaised(&first) == raised);
    }

    hoDestroy(&saved);
    hoDestroy(&first);
    return 0;
}
