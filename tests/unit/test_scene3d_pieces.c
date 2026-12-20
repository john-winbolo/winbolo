/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*********************************************************
 * A skin's buildings (scene3d_pieces.h): the rules of its
 * [Scene3dBuildings] section, read and held to their
 * ranges; its building pieces, found, read and refused by
 * the skin; and the ground builder taking them in place of
 * its own, turned, coloured and meeting at their rims, and
 * building its own where a skin gives none.
 *********************************************************/

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "overview_types.h"
#include "skin_scene3d.h"
#include "skin_source.h"
#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_look.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_pieces.h"
#include "scene3d/scene3d_skin.h"

#define BUILDINGS_TEST_DIR "skin_scene3d_buildings_test_dir"

static const char kBuildingsIni[] =
    "[Scene3d]\n"
    "Storeys=4\n"                    /* [Scene3d]'s, which has none */
    "\n"
    "[Scene3dBuildings]\n"
    "lotsizemin = 2\n"               /* case and spaces */
    "LotSizeMax=3\n"
    "LotSplit=0\n"                   /* under its range: 1 */
    "PitchedRoofs=5.6\n"             /* a whole number: 6 */
    "TankRoofs=many\n"               /* not a number: left built-in */
    "Storeys=9\n"                    /* over its range: 4 */
    "RubbleSpill=0.25\n"
    "RubbleAmount=-2\n"              /* under its range: 0 */
    "Windows=3\n"                    /* not an entry */
    "\n"
    "[Scene3dBuildingsOld]\n"
    "WallRun=2\n";                   /* another section */

static int checkBuildingsSection(const SkinScene3dBuildings *s,
                                 const char *label) {
    UT_ASSERT_MSG(s->value[SKIN_BUILD_LOT_SIZE_MIN] == 2.0f, "%s", label);
    UT_ASSERT_MSG(s->value[SKIN_BUILD_LOT_SIZE_MAX] == 3.0f, "%s", label);
    UT_ASSERT_MSG(s->value[SKIN_BUILD_LOT_SPLIT] == 1.0f, "%s", label);
    UT_ASSERT_MSG(s->value[SKIN_BUILD_PITCHED_ROOFS] == 6.0f, "%s", label);
    UT_ASSERT_MSG(s->value[SKIN_BUILD_TANK_ROOFS] == SKIN_NUMBER_NONE, "%s",
                  label);
    UT_ASSERT_MSG(s->value[SKIN_BUILD_STOREYS] == 4.0f, "%s", label);
    UT_ASSERT_MSG(s->value[SKIN_BUILD_RUBBLE_SPILL] == 0.25f, "%s", label);
    UT_ASSERT_MSG(s->value[SKIN_BUILD_RUBBLE_AMOUNT] == 0.0f, "%s", label);
    UT_ASSERT_MSG(s->value[SKIN_BUILD_WALL_RUN] == SKIN_NUMBER_NONE, "%s",
                  label);
    UT_ASSERT_MSG(skinScene3dBuildingsCount(s) == 7, "%s: %d set", label,
                  skinScene3dBuildingsCount(s));
    return 0;
}

/* [Scene3dBuildings] from text and from a folder skin, the rules it makes,
 * and the built-in rules, checked against their values. */
int run_skin_scene3d_buildings(void) {
    SkinScene3dBuildings fromText;
    SkinInfo info;
    SkinSource *src;
    Scene3dLook look;
    Scene3dBuildings b;
    char path[512];
    int rc;

    scene3dBuildingsBuiltIn(&b);
    UT_ASSERT(memcmp(&b, &kScene3dBuildingsBuiltIn, sizeof(b)) == 0);
    UT_ASSERT(scene3dBuildingsIsBuiltIn(&b) && scene3dBuildingsIsBuiltIn(NULL));
    UT_ASSERT(b.lotSizeMin == 1 && b.lotSizeMax == 4 && b.lotSplit == 3);
    UT_ASSERT(b.flatRoofs == 3 && b.tankRoofs == 1 && b.pitchedRoofs == 2 &&
              b.hutRoofs == 2);
    UT_ASSERT(b.wallRun == 5 && b.storeys == 2 && b.doors == 3 &&
              b.chimneys == 3 && b.roofProps == 4);
    UT_ASSERT(b.rubbleSpill == 0.15f && b.rubbleAmount == 1.0f);
    UT_ASSERT(b.pieceWeathering == 0 && b.pieceWeatheringAmount == 1.0f);

    /* Nothing given: every entry absent. */
    skinScene3dBuildingsParseIni(NULL, 0, &fromText);
    UT_ASSERT(skinScene3dBuildingsCount(&fromText) == 0);
    skinSourceReadIni(NULL, &info);
    UT_ASSERT(skinScene3dBuildingsCount(&info.scene3dBuildings) == 0);

    skinScene3dBuildingsParseIni(kBuildingsIni, sizeof(kBuildingsIni) - 1,
                                 &fromText);
    rc = checkBuildingsSection(&fromText, "text");
    if (rc != 0) return rc;
    UT_ASSERT(skinScene3dBuildingsApplyKey(&fromText, "Doors", "x"));
    UT_ASSERT(!skinScene3dBuildingsApplyKey(&fromText, "Look", "Plain"));

    /* The skin source reads the same from a folder. */
    if (!SDL_CreateDirectory(BUILDINGS_TEST_DIR)) {
        UT_FAIL("SDL_CreateDirectory('%s') failed", BUILDINGS_TEST_DIR);
    }
    snprintf(path, sizeof(path), "%s/skin.ini", BUILDINGS_TEST_DIR);
    if (!SDL_SaveFile(path, kBuildingsIni, sizeof(kBuildingsIni) - 1)) {
        SDL_RemovePath(BUILDINGS_TEST_DIR);
        UT_FAIL("writing '%s' failed", path);
    }
    src = skinSourceOpen(BUILDINGS_TEST_DIR);
    if (src != NULL) {
        skinSourceReadIni(src, &info);
        skinSourceClose(src);
    }
    SDL_RemovePath(path);
    SDL_RemovePath(BUILDINGS_TEST_DIR);
    UT_ASSERT_MSG(src != NULL, "skinSourceOpen('%s') failed",
                  BUILDINGS_TEST_DIR);
    rc = checkBuildingsSection(&info.scene3dBuildings, "folder");
    if (rc != 0) return rc;

    /* The rules it makes: the built-in ones but for what it names. */
    scene3dLookBuiltIn(&look);
    UT_ASSERT(scene3dLookBuildings(&look) == NULL);
    scene3dLookSetBuildings(&look, &info.scene3dBuildings);
    UT_ASSERT(look.haveBuildings);
    UT_ASSERT(scene3dLookBuildings(&look) == &look.buildings);
    UT_ASSERT(look.buildings.lotSizeMin == 2 && look.buildings.lotSizeMax == 3);
    UT_ASSERT(look.buildings.lotSplit == 1);
    UT_ASSERT(look.buildings.pitchedRoofs == 6 && look.buildings.tankRoofs == 1);
    UT_ASSERT(look.buildings.storeys == 4);
    UT_ASSERT(look.buildings.rubbleSpill == 0.25f);
    UT_ASSERT(look.buildings.rubbleAmount == 0.0f);
    UT_ASSERT(look.buildings.wallRun == 5);

    /* The pieces' weathering: a switch by its word or number, and how much
       of it, held to 0..1. */
    skinScene3dBuildingsParseIni("[Scene3dBuildings]\nPieceWeathering=on\n"
                                 "PieceWeatheringAmount=1.5\n",
                                 64, &fromText);
    UT_ASSERT(skinScene3dBuildingsCount(&fromText) == 2);
    scene3dLookSetBuildings(&look, &fromText);
    UT_ASSERT(look.haveBuildings && look.buildings.pieceWeathering == 1);
    UT_ASSERT(look.buildings.pieceWeatheringAmount == 1.0f);
    skinScene3dBuildingsParseIni("[Scene3dBuildings]\nPieceWeathering=Off\n"
                                 "PieceWeatheringAmount=0.25\n",
                                 66, &fromText);
    scene3dLookSetBuildings(&look, &fromText);
    UT_ASSERT(look.buildings.pieceWeathering == 0);
    UT_ASSERT(look.buildings.pieceWeatheringAmount == 0.25f);
    skinScene3dBuildingsParseIni("[Scene3dBuildings]\nPieceWeathering=2\n",
                                 37, &fromText);
    scene3dLookSetBuildings(&look, &fromText);
    UT_ASSERT(look.buildings.pieceWeathering == 1);

    /* No lot narrower than the widest may be. */
    skinScene3dBuildingsParseIni("[Scene3dBuildings]\nLotSizeMin=6\n"
                                 "LotSizeMax=2\n",
                                 45, &fromText);
    scene3dLookSetBuildings(&look, &fromText);
    UT_ASSERT(look.buildings.lotSizeMax == 2 && look.buildings.lotSizeMin == 2);

    /* A section that names only built-in values changes nothing. */
    skinScene3dBuildingsParseIni("[Scene3dBuildings]\nStoreys=2\nDoors=3\n",
                                 37, &fromText);
    UT_ASSERT(skinScene3dBuildingsCount(&fromText) == 2);
    scene3dLookSetBuildings(&look, &fromText);
    UT_ASSERT(!look.haveBuildings);
    UT_ASSERT(scene3dLookBuildings(&look) == NULL);
    scene3dLookSetBuildings(&look, NULL);
    UT_ASSERT(scene3dBuildingsIsBuiltIn(&look.buildings));
    return 0;
}

/* ---- piece files ---- */

/* A piece: an upright slab along the square's north side, standing from
   below the ground to y 0.5, in one colour and material. */
static bool slab(Scene3dMesh *m, float x0, const uint8_t rgba[4]) {
    const float lo[3] = { x0, -0.2f, 0.0f };
    const float hi[3] = { 1.0f, 0.5f, 0.1f };
    uint32_t first = m->vertCount;
    if (!scene3dMeshAddBox(m, lo, hi, rgba, SCENE3D_FACE_ALL)) return false;
    scene3dMeshSetMaterial(m, first, SCENE3D_MATERIAL_MASONRY);
    return true;
}

/* A .glb of m whose masonry part is named `name`. */
static bool glbNamed(Scene3dGltfBuffer *out, const Scene3dMesh *m,
                     const char *name) {
    Scene3dGltfBuffer raw;
    uint32_t jsonLength, binLength, total;
    char *json, *at;
    size_t was, now;
    bool ok = false;

    scene3dGltfBufferInit(&raw);
    scene3dGltfBufferInit(out);
    if (!scene3dGltfWrite(&raw, m, NULL, "piece")) goto done;
    memcpy(&jsonLength, raw.data + 12, 4);
    json = (char *)calloc(jsonLength + strlen(name) + 8, 1);
    if (json == NULL) goto done;
    memcpy(json, raw.data + 20, jsonLength);
    at = strstr(json, "\"name\":\"masonry\"");
    if (at == NULL) {
        free(json);
        goto done;
    }
    was = strlen("\"name\":\"masonry\"");
    now = strlen("\"name\":\"\"") + strlen(name);
    memmove(at + now, at + was, jsonLength - (size_t)(at - json) - was);
    memcpy(at, "\"name\":\"", 8);
    memcpy(at + 8, name, strlen(name));
    at[now - 1] = '"';
    jsonLength = (uint32_t)(jsonLength - was + now);
    while (jsonLength % 4u != 0u) json[jsonLength++] = ' ';
    {
        uint32_t oldJson;
        memcpy(&oldJson, raw.data + 12, 4);
        memcpy(&binLength, raw.data + 20 + oldJson, 4);
        total = 12u + 8u + jsonLength + 8u + binLength;
        out->data = (uint8_t *)malloc(total);
        if (out->data != NULL) {
            uint32_t word;
            memcpy(out->data, raw.data, 12);
            memcpy(out->data + 8, &total, 4);
            memcpy(out->data + 12, &jsonLength, 4);
            word = 0x4E4F534Au;
            memcpy(out->data + 16, &word, 4);
            memcpy(out->data + 20, json, jsonLength);
            memcpy(out->data + 20 + jsonLength, raw.data + 20 + oldJson,
                   8u + binLength);
            out->size = total;
            out->cap = total;
            ok = true;
        }
    }
    free(json);
done:
    scene3dGltfBufferFree(&raw);
    return ok;
}

#define PIECE_FILES 8

typedef struct PieceFile {
    char     name[64];
    uint8_t *data;
    size_t   size;
    int      notes;
    bool     refused;
    char     reason[160];  /* the last refusal's */
} PieceFile;

typedef struct PieceFake {
    PieceFile file[PIECE_FILES];
    int       count;
} PieceFake;

static bool pieceFetch(void *ctx, const char *name, uint8_t **data,
                       size_t *size) {
    PieceFake *f = (PieceFake *)ctx;
    int i;
    for (i = 0; i < f->count; i++) {
        if (strcmp(f->file[i].name, name) != 0) continue;
        *data = (uint8_t *)malloc(f->file[i].size);
        if (*data == NULL) return false;
        memcpy(*data, f->file[i].data, f->file[i].size);
        *size = f->file[i].size;
        return true;
    }
    return false;
}

static void pieceNote(void *ctx, const char *name, const char *reason) {
    PieceFake *f = (PieceFake *)ctx;
    int i;
    for (i = 0; i < f->count; i++) {
        if (strcmp(f->file[i].name, name) != 0) continue;
        f->file[i].notes++;
        f->file[i].refused = reason != NULL;
        snprintf(f->file[i].reason, sizeof(f->file[i].reason), "%s",
                 reason != NULL ? reason : "");
    }
}

static bool pieceServe(PieceFake *f, int piece, int variant,
                       const Scene3dGltfBuffer *glb) {
    PieceFile *file;
    if (f->count >= PIECE_FILES) return false;
    file = &f->file[f->count];
    memset(file, 0, sizeof(*file));
    if (!scene3dPieceFile(piece, variant, file->name, sizeof(file->name))) {
        return false;
    }
    file->data = (uint8_t *)malloc(glb->size);
    if (file->data == NULL) return false;
    memcpy(file->data, glb->data, glb->size);
    file->size = glb->size;
    f->count++;
    return true;
}

static PieceFile *pieceFileOf(PieceFake *f, int piece, int variant) {
    char name[64];
    int i;
    scene3dPieceFile(piece, variant, name, sizeof(name));
    for (i = 0; i < f->count; i++) {
        if (strcmp(f->file[i].name, name) == 0) return &f->file[i];
    }
    return NULL;
}

/* The skin's pieces: counted up to the first variant missing, a piece
 * reaching out of its square refused, each read in white with its team
 * parts and again in black with its rims marked, and a piece the skin does
 * not give built by nobody. */
int run_scene3d_pieces_skin(void) {
    static const uint8_t kOwn[4] = { 200, 100, 50, 255 };
    PieceFake fake;
    Scene3dSkinProvider p;
    Scene3dSkin *s = NULL;
    Scene3dPieceSet set;
    Scene3dMesh m, got, ref;
    Scene3dGltfBuffer plain, team, wide;
    char name[64];
    uint32_t i;
    int rc = 0;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&m);
    scene3dMeshInit(&got);
    scene3dMeshInit(&ref);
    scene3dGltfBufferInit(&plain);
    scene3dGltfBufferInit(&team);
    scene3dGltfBufferInit(&wide);

    UT_CHECK(scene3dPieceFile(SCENE3D_PIECE_FACADE_BAY, 0, name, sizeof(name)));
    UT_CHECK(strcmp(name, "3d/build_facade_bay.glb") == 0);
    UT_CHECK(scene3dPieceFile(SCENE3D_PIECE_RUBBLE_WALL, 9, name, sizeof(name)));
    UT_CHECK(strcmp(name, "3d/build_rubble_wall_10.glb") == 0);
    UT_CHECK(!scene3dPieceFile(SCENE3D_PIECE_RUBBLE_WALL, 10, name,
                               sizeof(name)));
    UT_CHECK(!scene3dPieceFile(SCENE3D_PIECES, 0, name, sizeof(name)));
    UT_CHECK(scene3dPieceLies(SCENE3D_PIECE_RUBBLE_HEAP));
    UT_CHECK(!scene3dPieceLies(SCENE3D_PIECE_FACADE_BAY));
    UT_CHECK(scene3dPieceColour(SCENE3D_PIECE_ROOF_FLAT_MID) ==
             SCENE3D_PIECE_ROOF);

    UT_CHECK(slab(&m, 0.0f, kOwn));
    UT_CHECK(scene3dPieceSizeCheck(&m, NULL));
    UT_CHECK(glbNamed(&plain, &m, "masonry"));
    UT_CHECK(glbNamed(&team, &m, "masonry_team_rim"));
    scene3dMeshClear(&m);
    UT_CHECK(slab(&m, -0.4f, kOwn));
    UT_CHECK(!scene3dPieceSizeCheck(&m, NULL));
    UT_CHECK(glbNamed(&wide, &m, "masonry"));

    /* Two bays, the third missing; a wreck's wall with a team part that is
       its rim; a gable that reaches out of its square. */
    UT_CHECK(pieceServe(&fake, SCENE3D_PIECE_FACADE_BAY, 0, &plain));
    UT_CHECK(pieceServe(&fake, SCENE3D_PIECE_FACADE_BAY, 1, &plain));
    UT_CHECK(pieceServe(&fake, SCENE3D_PIECE_FACADE_BAY, 3, &plain));
    UT_CHECK(pieceServe(&fake, SCENE3D_PIECE_WRECK_WALL, 0, &team));
    UT_CHECK(pieceServe(&fake, SCENE3D_PIECE_ROOF_GABLE, 0, &wide));

    /* No provider: none. */
    s = scene3dSkinCreate();
    UT_CHECK(s != NULL);
    scene3dSkinPieces(s, &set);
    UT_CHECK(!scene3dPieceSetAny(&set));
    memset(&p, 0, sizeof(p));
    p.fetch = pieceFetch;
    p.note = pieceNote;
    p.ctx = &fake;
    scene3dSkinSetProvider(s, &p);
    scene3dSkinPieces(s, &set);
    UT_CHECK(scene3dPieceSetAny(&set));
    UT_CHECK_MSG(set.variants[SCENE3D_PIECE_FACADE_BAY] == 2, "%d bays",
                 set.variants[SCENE3D_PIECE_FACADE_BAY]);
    UT_CHECK(set.variants[SCENE3D_PIECE_WRECK_WALL] == 1);
    UT_CHECK(set.variants[SCENE3D_PIECE_ROOF_GABLE] == 0);
    UT_CHECK(set.variants[SCENE3D_PIECE_WALL_POST] == 0);
    UT_CHECK(pieceFileOf(&fake, SCENE3D_PIECE_ROOF_GABLE, 0)->refused);
    UT_CHECK(!pieceFileOf(&fake, SCENE3D_PIECE_FACADE_BAY, 0)->refused);
    UT_CHECK(pieceFileOf(&fake, SCENE3D_PIECE_FACADE_BAY, 3)->notes == 0);

    /* A bay as it is, and read again for its shades: no team part, no
       rims. */
    UT_CHECK(scene3dSkinBuildModel(s, &got, SCENE3D_GLTF_PIECE,
                                   SCENE3D_PIECE_FACADE_BAY *
                                       SCENE3D_PIECE_VARIANTS,
                                   NULL, NULL));
    UT_CHECK(scene3dSkinBuildModel(s, &ref, SCENE3D_GLTF_PIECE_REF,
                                   SCENE3D_PIECE_FACADE_BAY *
                                       SCENE3D_PIECE_VARIANTS,
                                   NULL, NULL));
    UT_CHECK(got.vertCount == 24 && ref.vertCount == got.vertCount);
    for (i = 0; i < got.vertCount; i++) {
        UT_CHECK(memcmp(got.verts[i].rgba, kOwn, 4) == 0);
        UT_CHECK(memcmp(ref.verts[i].rgba, kOwn, 4) == 0);
        UT_CHECK(ref.verts[i].uv[0] == 0.0f);
        UT_CHECK(memcmp(got.verts[i].pos, ref.verts[i].pos,
                        sizeof(got.verts[i].pos)) == 0);
    }
    /* The wreck's wall: white and black, every point a rim. */
    scene3dMeshClear(&got);
    scene3dMeshClear(&ref);
    UT_CHECK(scene3dSkinBuildModel(s, &got, SCENE3D_GLTF_PIECE,
                                   SCENE3D_PIECE_WRECK_WALL *
                                       SCENE3D_PIECE_VARIANTS,
                                   NULL, NULL));
    UT_CHECK(scene3dSkinBuildModel(s, &ref, SCENE3D_GLTF_PIECE_REF,
                                   SCENE3D_PIECE_WRECK_WALL *
                                       SCENE3D_PIECE_VARIANTS,
                                   NULL, NULL));
    UT_CHECK(ref.vertCount == got.vertCount && got.vertCount > 0);
    for (i = 0; i < got.vertCount; i++) {
        UT_CHECK(got.verts[i].rgba[0] == 255 && got.verts[i].rgba[1] == 255);
        UT_CHECK(ref.verts[i].rgba[0] == 0 && ref.verts[i].rgba[2] == 0);
        UT_CHECK(ref.verts[i].uv[0] == 1.0f);
        /* The masonry it is named, rim or not. */
        UT_CHECK(fabsf(sqrtf(got.verts[i].normal[0] * got.verts[i].normal[0] +
                             got.verts[i].normal[1] * got.verts[i].normal[1] +
                             got.verts[i].normal[2] * got.verts[i].normal[2]) -
                       SCENE3D_MATERIAL_MASONRY) < 1e-3f);
    }
    /* A piece it does not give, a variant past those it gives and the
       refused gable: nothing, and no built-in. */
    scene3dMeshClear(&got);
    UT_CHECK(!scene3dSkinBuildModel(s, &got, SCENE3D_GLTF_PIECE,
                                    SCENE3D_PIECE_WALL_POST *
                                        SCENE3D_PIECE_VARIANTS,
                                    NULL, NULL));
    UT_CHECK(!scene3dSkinBuildModel(s, &got, SCENE3D_GLTF_PIECE,
                                    SCENE3D_PIECE_FACADE_BAY *
                                            SCENE3D_PIECE_VARIANTS + 2,
                                    NULL, NULL));
    UT_CHECK(!scene3dSkinBuildModel(s, &got, SCENE3D_GLTF_PIECE_REF,
                                    SCENE3D_PIECE_ROOF_GABLE *
                                        SCENE3D_PIECE_VARIANTS,
                                    NULL, NULL));
    UT_CHECK(got.vertCount == 0);

done:
    scene3dSkinDestroy(s);
    for (i = 0; i < (uint32_t)fake.count; i++) free(fake.file[i].data);
    scene3dGltfBufferFree(&plain);
    scene3dGltfBufferFree(&team);
    scene3dGltfBufferFree(&wide);
    scene3dMeshFree(&m);
    scene3dMeshFree(&got);
    scene3dMeshFree(&ref);
    return rc;
}

/* count small boxes inside a square, each of 12 triangles: standing on the
   ground near the middle, low enough for ground cover. */
static bool boxes(Scene3dMesh *m, int count, const uint8_t rgba[4]) {
    int i;
    scene3dMeshClear(m);
    for (i = 0; i < count; i++) {
        float a = 0.002f * (float)(i % 50), b = 0.002f * (float)(i / 50);
        const float lo[3] = { -0.1f + a, 0.0f, -0.1f + b };
        const float hi[3] = { 0.1f + a, 0.2f, 0.1f + b };
        uint32_t first = m->vertCount;
        if (!scene3dMeshAddBox(m, lo, hi, rgba, SCENE3D_FACE_ALL)) return false;
        scene3dMeshSetMaterial(m, first, SCENE3D_MATERIAL_MASONRY);
    }
    return true;
}

/* The most triangles a building piece and a ground cover piece may have:
   one over refused by the size check and by the skin, with its reason; the
   most taken. A building piece moved inside its square for the size check
   alone. */
int run_scene3d_pieces_tris_limit(void) {
    static const uint8_t kGrey[4] = { 128, 128, 128, 255 };
    const int cover = SCENE3D_COVER_PIECE(0);
    int overBuild = (int)(SCENE3D_PIECE_TRIS_MAX / 12u) + 1;
    int overCover = (int)(SCENE3D_COVER_PIECE_TRIS_MAX / 12u) + 1;
    PieceFake fake;
    Scene3dSkinProvider p;
    Scene3dSkin *s = NULL;
    Scene3dPieceSet set;
    Scene3dMesh m;
    Scene3dGltfBuffer glb;
    const char *why = NULL;
    uint32_t i;
    int rc = 0;

    memset(&fake, 0, sizeof(fake));
    scene3dMeshInit(&m);
    scene3dGltfBufferInit(&glb);

    UT_CHECK(scene3dPieceIsCover(cover));
    UT_CHECK(scene3dPieceTrisMax(cover) == SCENE3D_COVER_PIECE_TRIS_MAX);
    UT_CHECK(scene3dPieceTrisMax(SCENE3D_PIECE_WALL_CROSS) ==
             SCENE3D_PIECE_TRIS_MAX);
    /* The shipped skins' largest, with room to spare. */
    UT_CHECK(SCENE3D_PIECE_TRIS_MAX > 2846u);
    UT_CHECK(SCENE3D_COVER_PIECE_TRIS_MAX > 160u);

    /* Cover: one box over refused, the most taken. */
    UT_CHECK(boxes(&m, overCover, kGrey));
    UT_CHECK(m.indexCount / 3u > SCENE3D_COVER_PIECE_TRIS_MAX);
    UT_CHECK(!scene3dPieceSizeCheckOf(cover, &m, &why));
    UT_CHECK(why != NULL && strstr(why, "triangles") != NULL);
    UT_CHECK(glbNamed(&glb, &m, "masonry"));
    UT_CHECK(pieceServe(&fake, cover, 0, &glb));
    scene3dGltfBufferFree(&glb);
    UT_CHECK(boxes(&m, overCover - 1, kGrey));
    UT_CHECK(m.indexCount / 3u <= SCENE3D_COVER_PIECE_TRIS_MAX);
    UT_CHECK(scene3dPieceSizeCheckOf(cover, &m, NULL));

    /* A building piece: the boxes moved into the square. */
    UT_CHECK(boxes(&m, overBuild, kGrey));
    for (i = 0; i < m.vertCount; i++) {
        m.verts[i].pos[0] += 0.5f;
        m.verts[i].pos[2] += 0.5f;
    }
    UT_CHECK(m.indexCount / 3u > SCENE3D_PIECE_TRIS_MAX);
    why = NULL;
    UT_CHECK(!scene3dPieceSizeCheckOf(SCENE3D_PIECE_WALL_CROSS, &m, &why));
    UT_CHECK(why != NULL && strstr(why, "triangles") != NULL);
    UT_CHECK(!scene3dPieceSizeCheck(&m, NULL));
    UT_CHECK(glbNamed(&glb, &m, "masonry"));
    UT_CHECK(pieceServe(&fake, SCENE3D_PIECE_WALL_CROSS, 0, &glb));
    scene3dGltfBufferFree(&glb);
    m.vertCount -= 24u;
    m.indexCount -= 36u;
    UT_CHECK(m.indexCount / 3u <= SCENE3D_PIECE_TRIS_MAX);
    UT_CHECK(scene3dPieceSizeCheckOf(SCENE3D_PIECE_WALL_CROSS, &m, NULL));
    UT_CHECK(glbNamed(&glb, &m, "masonry"));
    UT_CHECK(pieceServe(&fake, SCENE3D_PIECE_WALL_POST, 0, &glb));

    /* The skin refuses the two over, saying how many, and takes the one at
       the most. */
    s = scene3dSkinCreate();
    UT_CHECK(s != NULL);
    memset(&p, 0, sizeof(p));
    p.fetch = pieceFetch;
    p.note = pieceNote;
    p.ctx = &fake;
    scene3dSkinSetProvider(s, &p);
    scene3dSkinPieces(s, &set);
    UT_CHECK(set.variants[cover] == 0);
    UT_CHECK(set.variants[SCENE3D_PIECE_WALL_CROSS] == 0);
    UT_CHECK(set.variants[SCENE3D_PIECE_WALL_POST] == 1);
    UT_CHECK(pieceFileOf(&fake, cover, 0)->refused);
    UT_CHECK_MSG(strstr(pieceFileOf(&fake, cover, 0)->reason,
                        "over the 256 a ground cover piece may have") != NULL,
                 "%s", pieceFileOf(&fake, cover, 0)->reason);
    UT_CHECK(pieceFileOf(&fake, SCENE3D_PIECE_WALL_CROSS, 0)->refused);
    UT_CHECK_MSG(strstr(pieceFileOf(&fake, SCENE3D_PIECE_WALL_CROSS, 0)->reason,
                        "over the 4096 a building piece may have") != NULL,
                 "%s", pieceFileOf(&fake, SCENE3D_PIECE_WALL_CROSS, 0)->reason);
    UT_CHECK(!pieceFileOf(&fake, SCENE3D_PIECE_WALL_POST, 0)->refused);

done:
    scene3dSkinDestroy(s);
    for (i = 0; i < (uint32_t)fake.count; i++) free(fake.file[i].data);
    scene3dGltfBufferFree(&glb);
    scene3dMeshFree(&m);
    return rc;
}

/* ---- the ground taking pieces ---- */

#define PCX 2
#define PCY 3
#define PX0 (PCX * SCENE3D_CHUNK_SQUARES)
#define PY0 (PCY * SCENE3D_CHUNK_SQUARES)

/* A chunk of live grass. */
static OverviewMap *pieceMap(void) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    int x, y;
    if (om == NULL) return NULL;
    scene3dGroundSetDetail(false);
    memset(om->tile, OVERVIEW_UNSEEN, sizeof(om->tile));
    for (x = PX0; x < PX0 + SCENE3D_CHUNK_SQUARES; x++) {
        for (y = PY0; y < PY0 + SCENE3D_CHUNK_SQUARES; y++) {
            om->tile[x][y] = GRASS;
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    return om;
}

/* What the fake model builder gives: a slab along the north side in its own
 * colour (kMark), and a team slab in front of it, white read and black for
 * its shades; a wreck's wall whose top corners are rims. */
static const uint8_t kMark[4] = { 1, 2, 3, 255 };
static const uint8_t kWhite4[4] = { 255, 255, 255, 255 };

typedef struct PieceModels {
    bool give;   /* build anything at all */
    int  calls;
} PieceModels;

static bool pieceModelFn(void *ctx, Scene3dMesh *out, int kind, int param,
                         const uint8_t colour[4], unsigned *image) {
    PieceModels *pm = (PieceModels *)ctx;
    int piece = param / SCENE3D_PIECE_VARIANTS;
    bool isRef = kind == SCENE3D_GLTF_PIECE_REF;
    uint32_t first = out->vertCount, i;
    (void)colour;
    if (image != NULL) *image = 0;
    pm->calls++;
    if (kind != SCENE3D_GLTF_PIECE && !isRef) return false;
    if (!pm->give) return false;
    if (piece == SCENE3D_PIECE_WRECK_WALL) {
        /* A quad along the north side, its top corners rims at y 0.5. */
        static const float pos[4][3] = { { 0.0f, -0.2f, 0.0f },
                                         { 0.0f, 0.5f, 0.0f },
                                         { 1.0f, 0.5f, 0.0f },
                                         { 1.0f, -0.2f, 0.0f } };
        if (!scene3dMeshReserve(out, 4, 6)) return false;
        for (i = 0; i < 4; i++) {
            Scene3dVertex *v = &out->verts[out->vertCount++];
            memset(v, 0, sizeof(*v));
            memcpy(v->pos, pos[i], sizeof(v->pos));
            v->normal[2] = -SCENE3D_MATERIAL_MASONRY;
            memcpy(v->rgba, kMark, 4);
            v->uv[0] = isRef && pos[i][1] > 0.0f ? 1.0f : SCENE3D_UV_NONE;
            v->uv[1] = isRef ? 0.0f : SCENE3D_UV_NONE;
            v->tag[0] = SCENE3D_TAG_NONE;
        }
        out->indices[out->indexCount++] = first;
        out->indices[out->indexCount++] = first + 1;
        out->indices[out->indexCount++] = first + 2;
        out->indices[out->indexCount++] = first;
        out->indices[out->indexCount++] = first + 2;
        out->indices[out->indexCount++] = first + 3;
        return true;
    }
    {
        const float lo[3] = { 0.0f, -0.2f, 0.0f }, hi[3] = { 1.0f, 0.5f, 0.05f };
        const float tlo[3] = { 0.2f, 0.0f, -0.02f },
                    thi[3] = { 0.8f, 0.3f, 0.0f };
        uint8_t black[4] = { 0, 0, 0, 255 };
        if (!scene3dMeshAddBox(out, lo, hi, kMark, SCENE3D_FACE_ALL) ||
            !scene3dMeshAddBox(out, tlo, thi, isRef ? black : kWhite4,
                               SCENE3D_FACE_ALL)) {
            return false;
        }
        for (i = first; i < out->vertCount; i++) {
            out->verts[i].uv[0] = isRef ? 0.0f : SCENE3D_UV_NONE;
            out->verts[i].uv[1] = isRef ? 0.0f : SCENE3D_UV_NONE;
        }
    }
    return true;
}

static bool meshSameAs(const Scene3dMesh *a, const Scene3dMesh *b) {
    return a->vertCount == b->vertCount && a->indexCount == b->indexCount &&
           memcmp(a->verts, b->verts, sizeof(Scene3dVertex) * a->vertCount) ==
               0 &&
           memcmp(a->indices, b->indices, sizeof(uint32_t) * a->indexCount) ==
               0;
}

static uint32_t countColour(const Scene3dMesh *m, const uint8_t rgb[3]) {
    uint32_t i, n = 0;
    for (i = 0; i < m->vertCount; i++) {
        if (memcmp(m->verts[i].rgba, rgb, 3) == 0) n++;
    }
    return n;
}

/* The ground with a skin's pieces: a chunk built the same with no pieces,
 * with pieces a model builder builds nothing for, and with the built-in
 * rules given; the plain look's sides of a block of four
 * buildings each a facade_bay, turned to face out, its team part in the
 * wall's colour; and a wreck's walls meeting at their rims. */
int run_scene3d_ground_pieces(void) {
    static const uint8_t kWall[3] = { 172, 112, 82 }; /* the built-in wall */
    OverviewMap *om = pieceMap();
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    Scene3dMesh builtIn, got;
    Scene3dPieceSet set;
    Scene3dBuildings rules;
    PieceModels models;
    uint32_t i, mark;
    int rc = 0, pass;

    scene3dMeshInit(&builtIn);
    scene3dMeshInit(&got);
    UT_CHECK(om != NULL && seen != NULL);
    memset(&models, 0, sizeof(models));
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetDetail(seen, false);
    /* A block of four buildings, a wreck and a rubble square. */
    om->tile[PX0 + 4][PY0 + 4] = BUILDING;
    om->tile[PX0 + 5][PY0 + 4] = BUILDING;
    om->tile[PX0 + 4][PY0 + 5] = BUILDING;
    om->tile[PX0 + 5][PY0 + 5] = BUILDING;
    om->tile[PX0 + 10][PY0 + 10] = HALFBUILDING;
    om->tile[PX0 + 12][PY0 + 4] = RUBBLE;

    for (pass = 0; pass < 2; pass++) {
        bool miniature = pass == 1;
        UT_CHECK(scene3dGroundSeenSetMiniature(seen, miniature) == miniature);
        scene3dGroundSeenSetModels(seen, pieceModelFn, &models);
        scene3dGroundSeenSetPieces(seen, NULL);
        UT_CHECK(scene3dGroundBuildChunkIn(seen, &builtIn, om, NULL, NULL, PCX,
                                           PCY, SCENE3D_GROUND_STYLE_PAINTED));
        UT_CHECK(countColour(&builtIn, kMark) == 0);

        /* The built-in rules given are none given. */
        scene3dBuildingsBuiltIn(&rules);
        UT_CHECK(!scene3dGroundSeenSetBuildings(seen, &rules));
        UT_CHECK(scene3dGroundBuildChunkIn(seen, &got, om, NULL, NULL, PCX, PCY,
                                           SCENE3D_GROUND_STYLE_PAINTED));
        UT_CHECK_MSG(meshSameAs(&got, &builtIn), "pass %d", pass);

        /* Every piece given, but the builder builds none: the same
           chunk as with no pieces. */
        memset(&set, 0, sizeof(set));
        for (i = 0; i < SCENE3D_PIECES; i++) set.variants[i] = 1;
        UT_CHECK(scene3dGroundSeenSetPieces(seen, &set));
        models.give = false;
        UT_CHECK(scene3dGroundBuildChunkIn(seen, &got, om, NULL, NULL, PCX, PCY,
                                           SCENE3D_GROUND_STYLE_PAINTED));
        UT_CHECK_MSG(meshSameAs(&got, &builtIn), "pass %d", pass);
        models.give = true;

        /* The sides: two to each of the four squares, each a slab facing
           out; in the plain look the bays alone, and in the miniature look
           with the doors. */
        memset(&set, 0, sizeof(set));
        set.variants[SCENE3D_PIECE_FACADE_BAY] = 1;
        set.variants[SCENE3D_PIECE_FACADE_DOOR] = 1;
        scene3dGroundSeenSetPieces(seen, &set);
        UT_CHECK(scene3dGroundBuildChunkIn(seen, &got, om, NULL, NULL, PCX, PCY,
                                           SCENE3D_GROUND_STYLE_PAINTED));
        mark = countColour(&got, kMark);
        UT_CHECK_MSG(mark == 8u * 24u, "pass %d: %u marked", pass, mark);
        for (i = 0; i < got.vertCount; i++) {
            const Scene3dVertex *v = &got.verts[i];
            float fx, fz, edge;
            if (memcmp(v->rgba, kMark, 3) != 0) continue;
            fx = v->pos[0] - (float)(PX0 + 4);
            fz = v->pos[2] - (float)(PY0 + 4);
            /* Within the block, and on its outside. */
            UT_CHECK(fx >= -1e-4f && fx <= 2.0f + 1e-4f);
            UT_CHECK(fz >= -1e-4f && fz <= 2.0f + 1e-4f);
            edge = fminf(fminf(fx, 2.0f - fx), fminf(fz, 2.0f - fz));
            UT_CHECK_MSG(edge <= 0.05f + 1e-4f, "%f in", edge);
            /* Its foot stretched down to the ground, which is level at 0. */
            UT_CHECK(v->pos[1] >= -1e-4f && v->pos[1] <= 0.5f + 1e-4f);
        }
        if (!miniature) {
            /* The team part in the wall's colour, in the plain look. */
            UT_CHECK(countColour(&got, kWall) >= 8u * 24u);
            UT_CHECK(countColour(&got, kWhite4) == 0);
        }

        /* The wreck's walls meet at the square's corners: the two rims at
           each corner are the same height, which is the corner's and not
           the piece's own. */
        memset(&set, 0, sizeof(set));
        set.variants[SCENE3D_PIECE_WRECK_WALL] = 1;
        scene3dGroundSeenSetPieces(seen, &set);
        UT_CHECK(scene3dGroundBuildChunkIn(seen, &got, om, NULL, NULL, PCX, PCY,
                                           SCENE3D_GROUND_STYLE_PAINTED));
        {
            float cornerY[2][2];
            int seenAt[2][2];
            memset(seenAt, 0, sizeof(seenAt));
            for (i = 0; i < got.vertCount; i++) {
                const Scene3dVertex *v = &got.verts[i];
                int cx, cz;
                if (memcmp(v->rgba, kMark, 3) != 0 || v->pos[1] <= 0.0f) {
                    continue;
                }
                cx = (int)lroundf(v->pos[0]) - (PX0 + 10);
                cz = (int)lroundf(v->pos[2]) - (PY0 + 10);
                UT_CHECK(cx >= 0 && cx <= 1 && cz >= 0 && cz <= 1);
                UT_CHECK(v->pos[1] != 0.5f);
                if (seenAt[cx][cz]++ == 0) {
                    cornerY[cx][cz] = v->pos[1];
                } else {
                    UT_CHECK_MSG(v->pos[1] == cornerY[cx][cz],
                                 "corner %d,%d: %f and %f", cx, cz,
                                 v->pos[1], cornerY[cx][cz]);
                }
            }
            UT_CHECK(seenAt[0][0] == 2 && seenAt[1][0] == 2 &&
                     seenAt[0][1] == 2 && seenAt[1][1] == 2);
        }

        /* No pieces again: the first chunk again. */
        UT_CHECK(scene3dGroundSeenSetPieces(seen, NULL));
        UT_CHECK(scene3dGroundBuildChunkIn(seen, &got, om, NULL, NULL, PCX, PCY,
                                           SCENE3D_GROUND_STYLE_PAINTED));
        UT_CHECK(meshSameAs(&got, &builtIn));
    }

done:
    scene3dMeshFree(&builtIn);
    scene3dMeshFree(&got);
    free(seen);
    free(om);
    return rc;
}

/* The rules change what the miniature look builds, and back. */
int run_scene3d_ground_rules(void) {
    OverviewMap *om = pieceMap();
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    Scene3dMesh builtIn, got;
    Scene3dBuildings rules;
    int rc = 0, x, y;

    scene3dMeshInit(&builtIn);
    scene3dMeshInit(&got);
    UT_CHECK(om != NULL && seen != NULL);
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetDetail(seen, false);
    scene3dGroundSeenSetMiniature(seen, true);
    for (x = PX0 + 2; x < PX0 + 12; x++) {
        for (y = PY0 + 2; y < PY0 + 5; y++) om->tile[x][y] = BUILDING;
    }
    om->tile[PX0 + 3][PY0 + 8] = HALFBUILDING;
    UT_CHECK(scene3dGroundBuildChunkIn(seen, &builtIn, om, NULL, NULL, PCX, PCY,
                                       SCENE3D_GROUND_STYLE_PAINTED));

    scene3dBuildingsBuiltIn(&rules);
    rules.storeys = 3;
    UT_CHECK(scene3dGroundSeenSetBuildings(seen, &rules));
    UT_CHECK(!scene3dGroundSeenSetBuildings(seen, &rules));
    UT_CHECK(scene3dGroundBuildChunkIn(seen, &got, om, NULL, NULL, PCX, PCY,
                                       SCENE3D_GROUND_STYLE_PAINTED));
    UT_CHECK(!meshSameAs(&got, &builtIn));

    scene3dBuildingsBuiltIn(&rules);
    rules.rubbleAmount = 0.0f;
    rules.rubbleSpill = 0.0f;
    UT_CHECK(scene3dGroundSeenSetBuildings(seen, &rules));
    UT_CHECK(scene3dGroundBuildChunkIn(seen, &got, om, NULL, NULL, PCX, PCY,
                                       SCENE3D_GROUND_STYLE_PAINTED));
    UT_CHECK(got.vertCount < builtIn.vertCount);

    UT_CHECK(scene3dGroundSeenSetBuildings(seen, NULL));
    UT_CHECK(scene3dGroundBuildChunkIn(seen, &got, om, NULL, NULL, PCX, PCY,
                                       SCENE3D_GROUND_STYLE_PAINTED));
    UT_CHECK(meshSameAs(&got, &builtIn));

done:
    scene3dMeshFree(&builtIn);
    scene3dMeshFree(&got);
    free(seen);
    free(om);
    return rc;
}

/* ---- a piece's part names ---- */

/* What the fake builder of run_scene3d_piece_parts gives as a facade_bay: a
 * slab in the stone class; a box shown only for a lot of two windows to a
 * side (kMark) and one only for a lot of one (kOther); and a box over the
 * eaves that rises with the lot's parapet (kHigh). */
static const uint8_t kOther[4] = { 4, 5, 6, 255 };
static const uint8_t kHigh[4] = { 7, 8, 9, 255 };

static bool partBox(Scene3dMesh *out, bool isRef, float x0, float y0,
                    float z0, float x1, float y1, float z1,
                    const uint8_t rgba[4], int flags, int cls,
                    uint32_t ifMask, uint32_t notMask) {
    const float lo[3] = { x0, y0, z0 }, hi[3] = { x1, y1, z1 };
    uint32_t first = out->vertCount, i;
    if (!scene3dMeshAddBox(out, lo, hi, rgba, SCENE3D_FACE_ALL)) return false;
    for (i = first; i < out->vertCount; i++) {
        Scene3dVertex *v = &out->verts[i];
        v->uv[0] = isRef ? (float)flags : SCENE3D_UV_NONE;
        v->uv[1] = isRef ? (float)cls : SCENE3D_UV_NONE;
        if (isRef && (ifMask != 0u || notMask != 0u)) {
            v->tag[0] = (float)ifMask;
            v->tag[1] = (float)notMask;
        } else {
            v->tag[0] = SCENE3D_TAG_NONE;
            v->tag[1] = 0.0f;
        }
    }
    return true;
}

static bool partsModelFn(void *ctx, Scene3dMesh *out, int kind, int param,
                         const uint8_t colour[4], unsigned *image) {
    static const uint8_t kBlack4[4] = { 0, 0, 0, 255 };
    bool isRef = kind == SCENE3D_GLTF_PIECE_REF;
    (void)ctx;
    (void)colour;
    if (image != NULL) *image = 0;
    if (kind != SCENE3D_GLTF_PIECE && !isRef) return false;
    if (param / SCENE3D_PIECE_VARIANTS != SCENE3D_PIECE_FACADE_BAY) {
        return false;
    }
    return partBox(out, isRef, 0.0f, -0.2f, 0.0f, 1.0f, 0.5f, 0.05f,
                   isRef ? kBlack4 : kWhite4, 0, SCENE3D_PIECE_CLASS_STONE, 0u,
                   0u) &&
           partBox(out, isRef, 0.2f, 0.1f, -0.02f, 0.4f, 0.3f, 0.0f, kMark, 0,
                   0, SCENE3D_PIECE_CHOICE(WIN2), 0u) &&
           partBox(out, isRef, 0.6f, 0.1f, -0.02f, 0.8f, 0.3f, 0.0f, kOther, 0,
                   0, 0u, SCENE3D_PIECE_CHOICE(WIN2)) &&
           partBox(out, isRef, 0.1f, 1.05f, 0.0f, 0.9f, 1.10f, 0.05f, kHigh, 2,
                   0, 0u, 0u);
}

/* A part's name read: its colour class, which multiplies its own colour, its
 * rim and parapet, and its choices, as scene3dGltfReadRims marks them; and
 * the ground taking a facade_bay whose parts are such, in the plain look
 * and the miniature. */
int run_scene3d_piece_parts(void) {
    static const uint8_t kGrey[4] = { 128, 128, 128, 255 };
    static const uint8_t kStone[3] = { 204, 192, 170 }; /* the built-in top */
    OverviewMap *om = NULL;
    Scene3dGroundSeen *seen = NULL;
    Scene3dPiecePart part;
    Scene3dGltfBuffer glb;
    Scene3dMesh m, got, ref;
    Scene3dPieceSet set;
    char name[96];
    uint32_t i, mark, other, high;
    int rc = 0, pass;

    scene3dMeshInit(&m);
    scene3dMeshInit(&got);
    scene3dMeshInit(&ref);
    scene3dGltfBufferInit(&glb);

    /* The words. */
    UT_CHECK(scene3dPieceClassOfWord("team", 4) == SCENE3D_PIECE_CLASS_TEAM);
    UT_CHECK(scene3dPieceClassOfWord("stone_dark", 5) ==
             SCENE3D_PIECE_CLASS_STONE);
    UT_CHECK(scene3dPieceClassOfWord("ston", 4) < 0);
    UT_CHECK(strcmp(scene3dPieceClassName(SCENE3D_PIECE_CLASS_GLASS),
                    "glass") == 0);
    UT_CHECK(strcmp(scene3dPieceChoiceName(SCENE3D_PIECE_CHOICE_AT_WEST_END),
                    "west_end") == 0);
    snprintf(name, sizeof(name), "masonry_wall_if_win2_rim_not_pitched_parapet");
    scene3dPiecePartWords(name, &part);
    UT_CHECK_MSG(strcmp(name, "masonry_wall") == 0, "left %s", name);
    UT_CHECK(part.rim && part.parapet);
    UT_CHECK(part.ifMask == SCENE3D_PIECE_CHOICE(WIN2));
    UT_CHECK(part.notMask == SCENE3D_PIECE_CHOICE(PITCHED));
    snprintf(name, sizeof(name), "masonry_stone_weather_top_rim");
    scene3dPiecePartWords(name, &part);
    UT_CHECK(strcmp(name, "masonry_stone") == 0 && part.rim);
    UT_CHECK(part.weather == SCENE3D_PIECE_WEATHER_TOP);
    UT_CHECK(scene3dPieceWeatherPart(SCENE3D_PIECE_WEATHER_ROOF) == 16);
    UT_CHECK(strcmp(scene3dPieceWeatherName(SCENE3D_PIECE_WEATHER_KIT),
                    "kit") == 0);
    UT_CHECK(scene3dPieceWeatherOf(SCENE3D_PIECE_WALL_STRAIGHT,
                                   SCENE3D_PIECE_CLASS_TEAM) ==
             SCENE3D_PIECE_WEATHER_FORT);
    UT_CHECK(scene3dPieceWeatherOf(SCENE3D_PIECE_ROOF_PITCH_MID,
                                   SCENE3D_PIECE_CLASS_ROOF) ==
             SCENE3D_PIECE_WEATHER_TILES);
    UT_CHECK(scene3dPieceWeatherOf(SCENE3D_PIECE_WRECK_WALL,
                                   SCENE3D_PIECE_CLASS_WALL) ==
             SCENE3D_PIECE_WEATHER_NONE);
    UT_CHECK(scene3dPieceWeatherOf(SCENE3D_PIECE_FACADE_BAY,
                                   SCENE3D_PIECE_CLASSES) ==
             SCENE3D_PIECE_WEATHER_NONE);
    snprintf(name, sizeof(name), "track_left");
    scene3dPiecePartWords(name, &part);
    UT_CHECK(strcmp(name, "track_left") == 0 && !part.rim && part.ifMask == 0u);
    UT_CHECK(scene3dPieceShows(0u, 0u, 0u));
    UT_CHECK(!scene3dPieceShows(SCENE3D_PIECE_CHOICE(WIN2), 0u, 0u));
    UT_CHECK(!scene3dPieceShows(0u, SCENE3D_PIECE_CHOICE(WIN2),
                                SCENE3D_PIECE_CHOICE(WIN2)));

    /* A class part read: the shade of the colour it is read in, times its
       own colour; and read for its shades, its marks. */
    UT_CHECK(slab(&m, 0.0f, kGrey));
    UT_CHECK(glbNamed(&glb, &m,
                      "masonry_stone_dark_20_if_win2_not_pitched_parapet_rim"));
    UT_CHECK(scene3dGltfRead(&got, glb.data, glb.size, kWhite4, NULL));
    {
        static const uint8_t kBlack[4] = { 0, 0, 0, 255 };
        UT_CHECK(scene3dGltfReadRims(&ref, glb.data, glb.size, kBlack, NULL));
    }
    UT_CHECK(got.vertCount == m.vertCount && ref.vertCount == got.vertCount);
    for (i = 0; i < got.vertCount; i++) {
        const Scene3dVertex *v = &got.verts[i], *r = &ref.verts[i];
        float len = sqrtf(v->normal[0] * v->normal[0] +
                          v->normal[1] * v->normal[1] +
                          v->normal[2] * v->normal[2]);
        /* 204 times 128 over 255, and none of black. */
        UT_CHECK_MSG(v->rgba[0] == 102 && v->rgba[1] == 102, "%u",
                     v->rgba[0]);
        UT_CHECK(r->rgba[0] == 0 && r->rgba[2] == 0);
        UT_CHECK(fabsf(len - SCENE3D_MATERIAL_MASONRY) < 1e-3f);
        UT_CHECK(r->uv[0] == 3.0f);
        UT_CHECK(r->uv[1] == (float)SCENE3D_PIECE_CLASS_STONE);
        UT_CHECK(r->tag[0] == (float)SCENE3D_PIECE_CHOICE(WIN2));
        UT_CHECK(r->tag[1] == (float)SCENE3D_PIECE_CHOICE(PITCHED));
    }
    /* A part of no class, weathered as what stands on a roof. */
    scene3dGltfBufferFree(&glb);
    UT_CHECK(glbNamed(&glb, &m, "masonry_weather_kit"));
    {
        static const uint8_t kBlack[4] = { 0, 0, 0, 255 };
        UT_CHECK(scene3dGltfReadRims(&ref, glb.data, glb.size, kBlack, NULL));
    }
    for (i = 0; i < ref.vertCount; i++) {
        UT_CHECK(ref.verts[i].uv[1] ==
                 (float)(SCENE3D_PIECE_CLASSES + 32 * SCENE3D_PIECE_WEATHER_KIT));
        UT_CHECK(ref.verts[i].tag[0] == SCENE3D_TAG_NONE);
    }
    /* A team part still takes the shade alone. */
    scene3dGltfBufferFree(&glb);
    UT_CHECK(glbNamed(&glb, &m, "masonry_team_dark_20"));
    UT_CHECK(scene3dGltfRead(&got, glb.data, glb.size, kWhite4, NULL));
    for (i = 0; i < got.vertCount; i++) {
        UT_CHECK(got.verts[i].rgba[0] == 204);
    }

    /* The ground. */
    om = pieceMap();
    seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    UT_CHECK(om != NULL && seen != NULL);
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetDetail(seen, false);
    om->tile[PX0 + 4][PY0 + 4] = BUILDING;
    om->tile[PX0 + 5][PY0 + 4] = BUILDING;
    om->tile[PX0 + 4][PY0 + 5] = BUILDING;
    om->tile[PX0 + 5][PY0 + 5] = BUILDING;
    memset(&set, 0, sizeof(set));
    set.variants[SCENE3D_PIECE_FACADE_BAY] = 1;
    for (pass = 0; pass < 2; pass++) {
        bool miniature = pass == 1;
        scene3dGroundSeenSetMiniature(seen, miniature);
        scene3dGroundSeenSetModels(seen, partsModelFn, NULL);
        scene3dGroundSeenSetPieces(seen, &set);
        UT_CHECK(scene3dGroundBuildChunkIn(seen, &got, om, NULL, NULL, PCX, PCY,
                                           SCENE3D_GROUND_STYLE_PAINTED));
        /* Each side one box or the other, never both: eight sides in the
           plain look, and those with no door in the miniature. */
        mark = countColour(&got, kMark);
        other = countColour(&got, kOther);
        high = countColour(&got, kHigh);
        UT_CHECK_MSG(mark + other == high && high > 0u, "pass %d: %u and %u",
                     pass, mark, other);
        if (!miniature) {
            UT_CHECK(high == 8u * 24u);
            /* Never weathered in the plain look. */
            for (i = 0; i < got.vertCount; i++) {
                if (memcmp(got.verts[i].rgba, kHigh, 3) == 0) {
                    UT_CHECK(got.verts[i].tag[1] == 0.0f);
                }
            }
            /* No choices in the plain look; the stone class is the wall's
               top, which its parapets are too; and the parapet 0.07, less
               the 0.10 pieces are made for. */
            UT_CHECK(mark == 0u);
            UT_CHECK_MSG(countColour(&got, kStone) >= 8u * 24u, "%u stone",
                         countColour(&got, kStone));
            for (i = 0; i < got.vertCount; i++) {
                const Scene3dVertex *v = &got.verts[i];
                if (memcmp(v->rgba, kHigh, 3) != 0) continue;
                UT_CHECK_MSG(fabsf(v->pos[1] - 1.05f + 0.03f) < 1e-4f ||
                                 fabsf(v->pos[1] - 1.10f + 0.03f) < 1e-4f,
                             "%f", v->pos[1]);
            }
        } else {
            /* Unweathered in the miniature: marked as no part of a
               building, drawn as it is. */
            for (i = 0; i < got.vertCount; i++) {
                if (memcmp(got.verts[i].rgba, kHigh, 3) == 0) {
                    UT_CHECK(got.verts[i].tag[1] == 1024.0f);
                }
            }
        }
    }

    /* Weathered where the skin has it: the team part of a facade_bay as a
       building's face (part 1 on a square of height 0), half as much. */
    {
        Scene3dBuildings rules;
        scene3dBuildingsBuiltIn(&rules);
        rules.pieceWeathering = 1;
        rules.pieceWeatheringAmount = 0.5f;
        UT_CHECK(scene3dGroundSeenSetBuildings(seen, &rules));
        UT_CHECK(scene3dGroundBuildChunkIn(seen, &got, om, NULL, NULL, PCX, PCY,
                                           SCENE3D_GROUND_STYLE_PAINTED));
        high = 0;
        for (i = 0; i < got.vertCount; i++) {
            if (memcmp(got.verts[i].rgba, kHigh, 3) != 0) continue;
            high++;
            UT_CHECK_MSG(fabsf(got.verts[i].tag[1] - 1025.21f) < 1e-3f, "%f",
                         got.verts[i].tag[1]);
        }
        UT_CHECK(high > 0u);
        UT_CHECK(scene3dGroundSeenSetBuildings(seen, NULL));
    }

done:
    scene3dGltfBufferFree(&glb);
    scene3dMeshFree(&m);
    scene3dMeshFree(&got);
    scene3dMeshFree(&ref);
    free(seen);
    free(om);
    return rc;
}

/* ---- the built-in buildings as pieces ---- */

/* A building's side, a wreck's wall and a rubble heap, each built as a
 * piece: inside the bounds a piece has, a wall standing down to its footing
 * and weathered as a building's face; a side with two windows to it
 * different from one with one; nothing where the square takes no such
 * piece; and the ground built as before after. */
int run_scene3d_ground_capture(void) {
    OverviewMap *om = pieceMap();
    Scene3dGroundCapture want;
    Scene3dMesh one, two, builtIn, again;
    uint32_t i, faces = 0;
    bool footing = false;
    int rc = 0;

    scene3dMeshInit(&one);
    scene3dMeshInit(&two);
    scene3dMeshInit(&builtIn);
    scene3dMeshInit(&again);
    UT_CHECK(om != NULL);
    scene3dGroundSetMiniature(true);
    UT_CHECK(scene3dGroundBuildChunk(&builtIn, om, NULL, NULL, PCX, PCY));
    om->tile[PX0 + 4][PY0 + 4] = BUILDING;
    om->tile[PX0 + 10][PY0 + 10] = HALFBUILDING;
    om->tile[PX0 + 12][PY0 + 4] = RUBBLE;

    memset(&want, 0, sizeof(want));
    want.piece = SCENE3D_PIECE_FACADE_BAY;
    want.mx = PX0 + 4;
    want.my = PY0 + 4;
    want.turn = 0;
    want.door = 0;
    want.noCorners = true;
    want.haveLook = true;
    memset(want.look.brick, 140, 3);
    memset(want.look.stone, 160, 3);
    memset(want.look.roof, 90, 3);
    memset(want.look.glass, 40, 3);
    memset(want.look.door, 70, 3);
    want.look.windows = 1;
    want.look.winWide = 0.28f;
    want.look.grime = 0.37f;
    want.look.parapet = SCENE3D_PIECE_PARAPET;
    UT_CHECK(scene3dGroundCapturePiece(&one, om, NULL, &want));
    UT_CHECK(one.vertCount > 0 && one.indexCount > 0);
    UT_CHECK(scene3dPieceSizeCheckOf(want.piece, &one, NULL));
    for (i = 0; i < one.vertCount; i++) {
        const Scene3dVertex *v = &one.verts[i];
        if (v->pos[1] == -1.0f) footing = true;
        if (v->tag[1] > 1000.0f &&
            (int)(v->tag[1] - 1024.0f + 0.5f) % 32 == 1) {
            faces++;
        }
        /* The north side, facing north. */
        UT_CHECK(v->pos[2] < 0.1f);
    }
    UT_CHECK(footing && faces > 0u);
    want.look.windows = 2;
    want.look.winWide = 0.175f;
    UT_CHECK(scene3dGroundCapturePiece(&two, om, NULL, &want));
    UT_CHECK(!meshSameAs(&one, &two));

    /* A wreck's wall and a rubble heap. */
    want.piece = SCENE3D_PIECE_WRECK_WALL;
    want.mx = PX0 + 10;
    want.my = PY0 + 10;
    UT_CHECK(scene3dGroundCapturePiece(&one, om, NULL, &want));
    UT_CHECK(one.vertCount > 0 && scene3dPieceSizeCheckOf(want.piece, &one,
                                                          NULL));
    want.piece = SCENE3D_PIECE_RUBBLE_HEAP;
    want.mx = PX0 + 12;
    want.my = PY0 + 4;
    want.turn = -1;
    UT_CHECK(scene3dGroundCapturePiece(&one, om, NULL, &want));
    UT_CHECK(one.vertCount > 0 && scene3dPieceSizeCheckOf(want.piece, &one,
                                                          NULL));
    /* A square that takes no such piece. */
    want.piece = SCENE3D_PIECE_ROOF_GABLE;
    UT_CHECK(!scene3dGroundCapturePiece(&one, om, NULL, &want));
    UT_CHECK(one.vertCount == 0);

    /* And the ground as before. */
    om->tile[PX0 + 4][PY0 + 4] = GRASS;
    om->tile[PX0 + 10][PY0 + 10] = GRASS;
    om->tile[PX0 + 12][PY0 + 4] = GRASS;
    UT_CHECK(scene3dGroundBuildChunk(&again, om, NULL, NULL, PCX, PCY));
    UT_CHECK(meshSameAs(&again, &builtIn));

done:
    scene3dGroundSetMiniature(false);
    scene3dMeshFree(&one);
    scene3dMeshFree(&two);
    scene3dMeshFree(&builtIn);
    scene3dMeshFree(&again);
    free(om);
    return rc;
}
