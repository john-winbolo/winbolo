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

/* Smoke from some of the chimneys at ultra quality (scene3d_chimney.h):
 * which chimneys smoke, that they keep smoking as their chunk is built
 * again, that only so many are drawn, how a puff moves, the skin's keys
 * for it, and the chimneys the ground builder lists. */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "global.h"
#include "tilenum.h"
#include "overview_types.h"
#include "skin_scene3d.h"
#include "scene3d/scene3d_chimney.h"
#include "scene3d/scene3d_gltf.h"
#include "scene3d/scene3d_ground.h"
#include "scene3d/scene3d_look.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_models.h"
#include "scene3d/scene3d_palette.h"
#include "scene3d/scene3d_pieces.h"

static const uint8_t kSmoke[4] = { 212, 208, 200, 255 };

/* The share of the squares of the map whose chimney smokes. */
static float smokingShare(float share) {
    int x, y, n = 0;
    for (x = 0; x < MAP_ARRAY_SIZE; x++) {
        for (y = 0; y < MAP_ARRAY_SIZE; y++) {
            if (scene3dChimneySmokes(x, y, share)) n++;
        }
    }
    return (float)n / (float)(MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
}

/* The share that smokes is the share asked for, never all of them at the
 * built-in share, the same every time, and a square that smokes at one
 * share smokes at any bigger one. */
int run_scene3d_chimney_share(void) {
    int x, y;
    UT_ASSERT(smokingShare(0.0f) == 0.0f);
    UT_ASSERT(smokingShare(-1.0f) == 0.0f);
    UT_ASSERT(smokingShare(1.0f) == 1.0f);
    UT_ASSERT(smokingShare(2.0f) == 1.0f);
    UT_ASSERT_MSG(fabsf(smokingShare(SCENE3D_BUILD_SMOKE) - SCENE3D_BUILD_SMOKE) <
                      0.01f,
                  "%f", smokingShare(SCENE3D_BUILD_SMOKE));
    UT_ASSERT(fabsf(smokingShare(0.6f) - 0.6f) < 0.01f);
    UT_ASSERT(SCENE3D_BUILD_SMOKE > 0.0f && SCENE3D_BUILD_SMOKE < 0.5f);
    for (x = 0; x < MAP_ARRAY_SIZE; x += 3) {
        for (y = 0; y < MAP_ARRAY_SIZE; y += 5) {
            bool quarter = scene3dChimneySmokes(x, y, 0.25f);
            UT_ASSERT(quarter == scene3dChimneySmokes(x, y, 0.25f));
            if (quarter) UT_ASSERT(scene3dChimneySmokes(x, y, 0.5f));
        }
    }
    /* Neighbours are not all alike: no square's choice is its row's. */
    {
        int alike = 0;
        for (x = 1; x < 64; x++) {
            if (scene3dChimneySmokes(x, 10, 0.25f) ==
                scene3dChimneySmokes(x - 1, 10, 0.25f)) {
                alike++;
            }
        }
        UT_ASSERT(alike < 60);
    }
    return 0;
}

/* Whether two lists of placements are the same. */
static bool samePuffs(const Scene3dPlacement *a, int na,
                      const Scene3dPlacement *b, int nb) {
    return na == nb && memcmp(a, b, sizeof(*a) * (size_t)na) == 0;
}

/* A chimney keeps smoking as its chunk is built again, its puffs where they
 * were; one built again elsewhere starts afresh; one no longer built stops,
 * its smoke drifting off and gone after a puff's life; the first chimneys a
 * chunk is given smoke as if they always had, and one that comes later
 * starts from nothing. */
int run_scene3d_chimney_steady(void) {
    static Scene3dChimneySmoke s;
    static const float one[1][3] = { { 20.5f, 1.2f, 30.5f } };
    static const float two[2][3] = { { 20.5f, 1.2f, 30.5f },
                                     { 25.3f, 1.2f, 31.7f } };
    Scene3dPlacement before[SCENE3D_CHIMNEY_PUFFS], after[SCENE3D_CHIMNEY_PUFFS];
    int nb, na, i;
    float t;

    scene3dChimneySmokeReset(&s);
    scene3dChimneySmokeAdvance(&s, 0.25f);
    scene3dChimneySmokeSetChunk(&s, 7, one, 1);
    UT_ASSERT(s.count == 1);
    /* Smoking as if it always had: a whole column already. */
    nb = scene3dChimneyPuffs(&s.at[0], s.clock, kSmoke, before,
                             SCENE3D_CHIMNEY_PUFFS);
    UT_ASSERT_MSG(nb >= SCENE3D_CHIMNEY_PUFFS - 1, "%d puffs", nb);

    /* Built again with the same chimney: it smokes on as it was. */
    scene3dChimneySmokeSetChunk(&s, 7, one, 1);
    UT_ASSERT(s.count == 1 && s.at[0].until == SCENE3D_CHIMNEY_SMOKING);
    na = scene3dChimneyPuffs(&s.at[0], s.clock, kSmoke, after,
                             SCENE3D_CHIMNEY_PUFFS);
    UT_ASSERT(samePuffs(before, nb, after, na));

    /* Another chimney comes later: it starts from nothing and grows. */
    scene3dChimneySmokeSetChunk(&s, 7, two, 2);
    UT_ASSERT(s.count == 2);
    UT_ASSERT(scene3dChimneyPuffs(&s.at[1], s.clock, kSmoke, after,
                                  SCENE3D_CHIMNEY_PUFFS) <= 1);
    for (t = 0.0f; t < SCENE3D_CHIMNEY_LIFE; t += 0.1f) {
        scene3dChimneySmokeAdvance(&s, 0.1f);
    }
    na = scene3dChimneyPuffs(&s.at[1], s.clock, kSmoke, after,
                             SCENE3D_CHIMNEY_PUFFS);
    UT_ASSERT_MSG(na >= SCENE3D_CHIMNEY_PUFFS - 1, "%d puffs", na);

    /* Another chunk's list leaves this one's alone. */
    scene3dChimneySmokeSetChunk(&s, 8, NULL, 0);
    UT_ASSERT(s.count == 2 && s.at[0].until == SCENE3D_CHIMNEY_SMOKING &&
              s.at[1].until == SCENE3D_CHIMNEY_SMOKING);

    /* The second building is knocked down: its chimney stops, no new puff
       leaves it, and those in the air rise on until they are gone. */
    scene3dChimneySmokeSetChunk(&s, 7, one, 1);
    UT_ASSERT(s.count == 2 && s.at[1].until == s.clock);
    nb = scene3dChimneyPuffs(&s.at[1], s.clock, kSmoke, before,
                             SCENE3D_CHIMNEY_PUFFS);
    for (i = 0; i < 6; i++) scene3dChimneySmokeAdvance(&s, 0.25f);
    na = scene3dChimneyPuffs(&s.at[1], s.clock, kSmoke, after,
                             SCENE3D_CHIMNEY_PUFFS);
    UT_ASSERT_MSG(na < nb && na > 0, "%d then %d", nb, na);
    for (i = 0; i < na; i++) {
        UT_ASSERT(after[i].pos[1] > s.at[1].pos[1] + 0.05f);
    }
    for (t = 0.0f; t < SCENE3D_CHIMNEY_LIFE; t += 0.25f) {
        scene3dChimneySmokeAdvance(&s, 0.25f);
    }
    UT_ASSERT(s.count == 1);
    UT_ASSERT(s.at[0].pos[0] == one[0][0] && s.at[0].pos[2] == one[0][2]);

    /* A reset forgets every chimney, and the chunks' first lists smoke
       whole again. */
    scene3dChimneySmokeReset(&s);
    UT_ASSERT(s.count == 0 && s.clock == 0.0f);
    scene3dChimneySmokeSetChunk(&s, 7, two, 2);
    UT_ASSERT(scene3dChimneyPuffs(&s.at[1], s.clock, kSmoke, after,
                                  SCENE3D_CHIMNEY_PUFFS) >=
              SCENE3D_CHIMNEY_PUFFS - 1);

    /* The clock taken back after an hour leaves the smoke as it was. */
    scene3dChimneySmokeReset(&s);
    scene3dChimneySmokeSetChunk(&s, 7, one, 1);
    while (s.clock < 3599.9f) scene3dChimneySmokeAdvance(&s, 0.25f);
    nb = scene3dChimneyPuffs(&s.at[0], s.clock + 0.2f, kSmoke, before,
                             SCENE3D_CHIMNEY_PUFFS);
    scene3dChimneySmokeAdvance(&s, 0.2f);
    UT_ASSERT(s.clock < 3000.0f && s.count == 1);
    na = scene3dChimneyPuffs(&s.at[0], s.clock, kSmoke, after,
                             SCENE3D_CHIMNEY_PUFFS);
    UT_ASSERT(na == nb);
    for (i = 0; i < na; i++) {
        UT_ASSERT(fabsf(after[i].pos[0] - before[i].pos[0]) < 0.01f &&
                  fabsf(after[i].pos[1] - before[i].pos[1]) < 0.01f &&
                  after[i].param == before[i].param);
    }
    return 0;
}

/* Only the chimneys nearest the eye in the drawn area smoke, so many and no
 * more, each with so many puffs and no more. */
int run_scene3d_chimney_cap(void) {
    static Scene3dChimneySmoke s;
    static float pos[SCENE3D_GROUND_SMOKE_MAX][3];
    static Scene3dPlacement out[SCENE3D_CHIMNEY_KEPT];
    const float eye[3] = { 100.0f, 8.0f, 112.0f };
    const float target[3] = { 100.0f, 0.0f, 100.0f };
    float forward[3], len;
    int picked[SCENE3D_CHIMNEY_KEPT];
    int chunk, k, n, i;

    for (i = 0; i < 3; i++) forward[i] = target[i] - eye[i];
    len = sqrtf(forward[0] * forward[0] + forward[1] * forward[1] +
                forward[2] * forward[2]);
    for (i = 0; i < 3; i++) forward[i] /= len;
    scene3dChimneySmokeReset(&s);
    /* Thirty-two chimneys in each of eight chunks, a row of them every
       square along x, a row for each chunk along z. */
    for (chunk = 0; chunk < 8; chunk++) {
        for (k = 0; k < SCENE3D_GROUND_SMOKE_MAX; k++) {
            pos[k][0] = 84.5f + (float)k;
            pos[k][1] = 1.2f;
            pos[k][2] = 96.5f + (float)chunk * 3.0f;
        }
        scene3dChimneySmokeSetChunk(&s, chunk, (const float (*)[3])pos,
                                    SCENE3D_GROUND_SMOKE_MAX);
    }
    UT_ASSERT(s.count == 8 * SCENE3D_GROUND_SMOKE_MAX);

    n = scene3dChimneySmokePick(&s, eye, target, forward, 40.0f, picked,
                                SCENE3D_CHIMNEY_DRAWN);
    UT_ASSERT(n == SCENE3D_CHIMNEY_DRAWN);
    /* The nearest the eye, nearest first. */
    {
        float last = 0.0f, farthest = 0.0f, d;
        bool taken[SCENE3D_CHIMNEY_KEPT];
        memset(taken, 0, sizeof(taken));
        for (i = 0; i < n; i++) {
            const float *p = s.at[picked[i]].pos;
            d = (p[0] - eye[0]) * (p[0] - eye[0]) +
                (p[1] - eye[1]) * (p[1] - eye[1]) +
                (p[2] - eye[2]) * (p[2] - eye[2]);
            UT_ASSERT(d >= last);
            last = d;
            taken[picked[i]] = true;
        }
        farthest = last;
        for (i = 0; i < s.count; i++) {
            const float *p = s.at[i].pos;
            float along = (p[0] - eye[0]) * forward[0] +
                          (p[1] - eye[1]) * forward[1] +
                          (p[2] - eye[2]) * forward[2];
            if (taken[i] || along < -1.0f) continue;
            d = (p[0] - eye[0]) * (p[0] - eye[0]) +
                (p[1] - eye[1]) * (p[1] - eye[1]) +
                (p[2] - eye[2]) * (p[2] - eye[2]);
            UT_ASSERT(d >= farthest);
        }
    }
    /* None out of reach of what the camera looks at, nor behind the eye. */
    n = scene3dChimneySmokePick(&s, eye, target, forward, 3.0f, picked,
                                SCENE3D_CHIMNEY_KEPT);
    for (i = 0; i < n; i++) {
        const float *p = s.at[picked[i]].pos;
        UT_ASSERT((p[0] - 100.0f) * (p[0] - 100.0f) +
                      (p[2] - 100.0f) * (p[2] - 100.0f) <=
                  9.0f);
    }
    UT_ASSERT(n > 0 && n < 20);
    {
        const float back[3] = { 0.0f, 0.0f, 1.0f };
        n = scene3dChimneySmokePick(&s, eye, target, back, 40.0f, picked,
                                    SCENE3D_CHIMNEY_KEPT);
        for (i = 0; i < n; i++) {
            UT_ASSERT(s.at[picked[i]].pos[2] >= eye[2] - 1.0f);
        }
    }

    /* The puffs: never more than the cap, however many chimneys. */
    n = scene3dChimneySmokePlace(&s, eye, target, forward, 40.0f, kSmoke, out,
                                 SCENE3D_CHIMNEY_KEPT);
    UT_ASSERT(n > 0 && n <= SCENE3D_CHIMNEY_DRAWN * SCENE3D_CHIMNEY_PUFFS);
    for (k = 0; k < 40; k++) {
        scene3dChimneySmokeAdvance(&s, 0.137f);
        n = scene3dChimneyPuffs(&s.at[k], s.clock, kSmoke, out,
                                SCENE3D_CHIMNEY_KEPT);
        UT_ASSERT(n <= SCENE3D_CHIMNEY_PUFFS && n >= SCENE3D_CHIMNEY_PUFFS - 1);
    }
    /* And no more than the room given. */
    UT_ASSERT(scene3dChimneySmokePlace(&s, eye, target, forward, 40.0f, kSmoke,
                                       out, 5) == 5);
    UT_ASSERT(scene3dChimneySmokePlace(&s, eye, target, forward, 40.0f, kSmoke,
                                       out, 0) == 0);

    /* More chimneys than are kept: the rest wait their turn. */
    for (chunk = 8; chunk < 40; chunk++) {
        scene3dChimneySmokeSetChunk(&s, chunk, (const float (*)[3])pos,
                                    SCENE3D_GROUND_SMOKE_MAX);
    }
    UT_ASSERT(s.count == SCENE3D_CHIMNEY_KEPT);
    return 0;
}

/* A puff: faint, small as it leaves the chimney and growing, rising and
 * carried downwind, the way the clouds drift, and gone a square or two
 * away. */
int run_scene3d_chimney_look(void) {
    Scene3dChimney c;
    Scene3dPlacement out[SCENE3D_CHIMNEY_PUFFS];
    int n, i;
    memset(&c, 0, sizeof(c));
    c.pos[0] = 40.5f;
    c.pos[1] = 1.3f;
    c.pos[2] = 60.5f;
    c.from = -100.0f;
    c.until = SCENE3D_CHIMNEY_SMOKING;
    c.seed = 12345u;
    n = scene3dChimneyPuffs(&c, 50.0f, kSmoke, out, SCENE3D_CHIMNEY_PUFFS);
    UT_ASSERT(n >= SCENE3D_CHIMNEY_PUFFS - 1);
    for (i = 0; i < n; i++) {
        const Scene3dPlacement *p = &out[i];
        float dx = p->pos[0] - c.pos[0], dz = p->pos[2] - c.pos[2];
        float down = dx * SCENE3D_CHIMNEY_WIND_X + dz * SCENE3D_CHIMNEY_WIND_Z;
        UT_ASSERT(p->kind == SCENE3D_MODEL_PUFF);
        UT_ASSERT(p->flags == SCENE3D_ENT_EFFECT);
        UT_ASSERT(p->param >= SCENE3D_PUFF_BILLOW + SCENE3D_CHIMNEY_STAGE_FIRST &&
                  p->param < SCENE3D_PUFF_BILLOW + SCENE3D_BILLOW_STAGES);
        UT_ASSERT(memcmp(p->rgba, kSmoke, 4) == 0);
        UT_ASSERT(p->pos[1] >= c.pos[1] - 0.01f &&
                  p->pos[1] <= c.pos[1] + SCENE3D_CHIMNEY_RISE + 0.05f);
        UT_ASSERT(down >= -0.01f && down <= SCENE3D_CHIMNEY_DRIFT + 0.01f);
        UT_ASSERT(sqrtf(dx * dx + dz * dz) < 2.0f);
        UT_ASSERT(p->scale > 0.0f && p->scale <= SCENE3D_CHIMNEY_GROWN * 1.1f);
        if (i > 0) {
            /* Each older than the one before: further on, higher, bigger
               and as thin or thinner. */
            const Scene3dPlacement *q = &out[i - 1];
            float qdown = (q->pos[0] - c.pos[0]) * SCENE3D_CHIMNEY_WIND_X +
                          (q->pos[2] - c.pos[2]) * SCENE3D_CHIMNEY_WIND_Z;
            UT_ASSERT(down > qdown);
            UT_ASSERT(p->pos[1] > q->pos[1] - 0.04f);
            UT_ASSERT(p->param >= q->param);
        }
    }
    /* The youngest is low and small, the oldest far on and thin. */
    UT_ASSERT(out[0].scale < 0.5f * SCENE3D_CHIMNEY_GROWN);
    UT_ASSERT(out[n - 1].param >= SCENE3D_PUFF_BILLOW + SCENE3D_BILLOW_STAGES - 2);
    /* The same clock, the same smoke. */
    {
        Scene3dPlacement again[SCENE3D_CHIMNEY_PUFFS];
        UT_ASSERT(scene3dChimneyPuffs(&c, 50.0f, kSmoke, again,
                                      SCENE3D_CHIMNEY_PUFFS) == n);
        UT_ASSERT(memcmp(again, out, sizeof(out[0]) * (size_t)n) == 0);
    }
    /* Not yet begun: nothing. */
    c.from = 50.0f;
    UT_ASSERT(scene3dChimneyPuffs(&c, 50.0f, kSmoke, out,
                                  SCENE3D_CHIMNEY_PUFFS) == 0);
    return 0;
}

/* The skin's keys: [Scene3dBuildings] ChimneySmoke, the share, held to 0..1,
 * and [Scene3dPalette] FxSmokeChimney, its colour. */
int run_skin_scene3d_chimney_smoke(void) {
    static const char kIni[] = "[Scene3dBuildings]\nChimneySmoke=0.6\n";
    static const char kOff[] = "[Scene3dBuildings]\nChimneySmoke=0\n";
    static const char kOver[] = "[Scene3dBuildings]\nchimneysmoke=3\n";
    static const char kSame[] = "[Scene3dBuildings]\nChimneySmoke=0.25\n";
    static const char kPal[] = "[Scene3dPalette]\nFxSmokeChimney=#102030\n";
    SkinScene3dBuildings b;
    SkinScene3dPalette pal;
    Scene3dLook look;
    Scene3dBuildings rules;

    scene3dBuildingsBuiltIn(&rules);
    UT_ASSERT(rules.chimneySmoke == SCENE3D_BUILD_SMOKE);
    UT_ASSERT(kScene3dBuildingsBuiltIn.chimneySmoke == SCENE3D_BUILD_SMOKE);

    skinScene3dBuildingsParseIni(kIni, sizeof(kIni) - 1, &b);
    UT_ASSERT(skinScene3dBuildingsCount(&b) == 1);
    UT_ASSERT(b.value[SKIN_BUILD_CHIMNEY_SMOKE] == 0.6f);
    scene3dLookBuiltIn(&look);
    scene3dLookSetBuildings(&look, &b);
    UT_ASSERT(look.haveBuildings && look.buildings.chimneySmoke == 0.6f);
    UT_ASSERT(look.buildings.chimneys == SCENE3D_BUILD_CHIMNEYS);

    skinScene3dBuildingsParseIni(kOff, sizeof(kOff) - 1, &b);
    scene3dLookSetBuildings(&look, &b);
    UT_ASSERT(look.haveBuildings && look.buildings.chimneySmoke == 0.0f);

    skinScene3dBuildingsParseIni(kOver, sizeof(kOver) - 1, &b);
    UT_ASSERT(b.value[SKIN_BUILD_CHIMNEY_SMOKE] == 1.0f);
    scene3dLookSetBuildings(&look, &b);
    UT_ASSERT(look.buildings.chimneySmoke == 1.0f);

    /* The built-in share alone changes nothing. */
    skinScene3dBuildingsParseIni(kSame, sizeof(kSame) - 1, &b);
    scene3dLookSetBuildings(&look, &b);
    UT_ASSERT(!look.haveBuildings);

    /* Held to its range however the rules are made. */
    rules.chimneySmoke = -0.5f;
    scene3dBuildingsHold(&rules);
    UT_ASSERT(rules.chimneySmoke == 0.0f);
    rules.chimneySmoke = 4.0f;
    scene3dBuildingsHold(&rules);
    UT_ASSERT(rules.chimneySmoke == 1.0f);

    /* The colour, by its palette name. */
    UT_ASSERT(SCENE3D_PALI_FX_SMOKE_CHIMNEY >= SCENE3D_PAL_SHADER_COLOURS &&
              SCENE3D_PALI_FX_SMOKE_CHIMNEY < SCENE3D_PAL_COLOURS);
    {
        static const uint8_t kBuiltIn[3] = { SCENE3D_PAL_FX_SMOKE_CHIMNEY };
        UT_ASSERT(memcmp(kScene3dPaletteBuiltIn
                             .colour[SCENE3D_PALI_FX_SMOKE_CHIMNEY],
                         kBuiltIn, 3) == 0);
    }
    skinScene3dPaletteParseIni(kPal, sizeof(kPal) - 1, &pal);
    UT_ASSERT(skinScene3dPaletteCount(&pal) == 1);
    UT_ASSERT(pal.colour[SCENE3D_PALI_FX_SMOKE_CHIMNEY] == 0x102030);
    scene3dLookSetPalette(&look, &pal);
    UT_ASSERT(scene3dLookPalette(&look) != NULL);
    UT_ASSERT(scene3dLookPalette(&look)->colour[SCENE3D_PALI_FX_SMOKE_CHIMNEY][0] ==
                  0x10 &&
              scene3dLookPalette(&look)->colour[SCENE3D_PALI_FX_SMOKE_CHIMNEY][2] ==
                  0x30);
    return 0;
}

/* ---- the chimneys the ground builder lists ---- */

#define CCX 3
#define CCY 4
#define CX0 (CCX * SCENE3D_CHUNK_SQUARES)
#define CY0 (CCY * SCENE3D_CHUNK_SQUARES)

/* A chunk of grass with a block of five by five buildings, a wreck and a
 * rubble square. */
static OverviewMap *chimneyMap(void) {
    OverviewMap *om = (OverviewMap *)calloc(1, sizeof(*om));
    int x, y;
    if (om == NULL) return NULL;
    memset(om->tile, OVERVIEW_UNSEEN, sizeof(om->tile));
    for (x = CX0; x < CX0 + SCENE3D_CHUNK_SQUARES; x++) {
        for (y = CY0; y < CY0 + SCENE3D_CHUNK_SQUARES; y++) {
            om->tile[x][y] = GRASS;
            om->flags[x][y] = OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT;
        }
    }
    for (x = CX0 + 3; x < CX0 + 8; x++) {
        for (y = CY0 + 3; y < CY0 + 8; y++) om->tile[x][y] = BUILDING;
    }
    om->tile[CX0 + 11][CY0 + 11] = HALFBUILDING;
    return om;
}

/* A skin's chimney, for the model builder below: a stack from y 0.9 to 1.4
 * round (0.45, 0.45), and with `marked` a little part at (0.72, 0.22) from
 * y 1.0 to 1.05 named _smoke (4 in its read for the shades). */
typedef struct ChimneyModels {
    bool marked;
} ChimneyModels;

static void chimneyBoxFlags(Scene3dMesh *out, uint32_t first, bool isRef,
                            float flags) {
    uint32_t i;
    for (i = first; i < out->vertCount; i++) {
        out->verts[i].uv[0] = isRef ? flags : SCENE3D_UV_NONE;
        out->verts[i].uv[1] = isRef ? 0.0f : SCENE3D_UV_NONE;
        out->verts[i].tag[0] = SCENE3D_TAG_NONE;
    }
}

static bool chimneyModelFn(void *ctx, Scene3dMesh *out, int kind, int param,
                           const uint8_t colour[4], unsigned *image) {
    const ChimneyModels *cm = (const ChimneyModels *)ctx;
    static const uint8_t kGrey[4] = { 120, 110, 100, 255 };
    bool isRef = kind == SCENE3D_GLTF_PIECE_REF;
    uint32_t first = out->vertCount;
    (void)colour;
    if (image != NULL) *image = 0;
    if (kind != SCENE3D_GLTF_PIECE && !isRef) return false;
    if (param / SCENE3D_PIECE_VARIANTS != SCENE3D_PIECE_ROOF_CHIMNEY) {
        return false;
    }
    {
        const float lo[3] = { 0.40f, 0.90f, 0.40f }, hi[3] = { 0.50f, 1.40f, 0.50f };
        if (!scene3dMeshAddBox(out, lo, hi, kGrey, SCENE3D_FACE_ALL)) {
            return false;
        }
        chimneyBoxFlags(out, first, isRef, 0.0f);
    }
    if (cm->marked) {
        const float lo[3] = { 0.70f, 1.00f, 0.20f }, hi[3] = { 0.74f, 1.05f, 0.24f };
        first = out->vertCount;
        if (!scene3dMeshAddBox(out, lo, hi, kGrey, SCENE3D_FACE_ALL)) {
            return false;
        }
        chimneyBoxFlags(out, first, isRef, 4.0f);
    }
    return true;
}

/* Whether (x, z) within its square is (u, v) of a piece turned by some
 * quarter turn. */
static bool turnedFrom(float x, float z, float u, float v) {
    const float at[4][2] = { { u, v }, { 1.0f - v, u }, { 1.0f - u, 1.0f - v },
                             { v, 1.0f - u } };
    float fx = x - floorf(x), fz = z - floorf(z);
    int t;
    for (t = 0; t < 4; t++) {
        if (fabsf(fx - at[t][0]) < 1e-3f && fabsf(fz - at[t][1]) < 1e-3f) {
            return true;
        }
    }
    return false;
}

/* The ground builder lists the chimneys that smoke beside the chunk: none
 * with a share of 0, those of the squares the share picks, the same every
 * build, each over its own building square and at the top of its chimney;
 * none in the plain look, which builds no chimneys, nor without a list;
 * and for a skin's chimney, the top of its _smoke part, or of the piece. */
int run_scene3d_ground_chimney_smoke(void) {
    OverviewMap *om = chimneyMap();
    Scene3dGroundSeen *seen = (Scene3dGroundSeen *)calloc(1, sizeof(*seen));
    Scene3dGroundImages images, again;
    Scene3dMesh mesh;
    Scene3dBuildings rules;
    Scene3dPieceSet set;
    ChimneyModels models;
    int all, i, k, rc = 0;

    scene3dMeshInit(&mesh);
    scene3dGroundImagesInit(&images);
    scene3dGroundImagesInit(&again);
    UT_CHECK(om != NULL && seen != NULL);
    scene3dGroundSetDetail(false);
    scene3dGroundSeenReset(seen);
    scene3dGroundSeenSetDetail(seen, false);
    scene3dGroundSeenSetMiniature(seen, true);
    /* Every lot pitched, a chimney on every pitched square, all smoking. */
    scene3dBuildingsBuiltIn(&rules);
    rules.flatRoofs = rules.tankRoofs = rules.hutRoofs = 0;
    rules.pitchedRoofs = 1;
    rules.chimneys = 1;
    rules.chimneySmoke = 1.0f;
    scene3dGroundSeenSetBuildings(seen, &rules);
    UT_CHECK(scene3dGroundBuildChunkImages(seen, &mesh, &images, om, NULL, NULL,
                                           CCX, CCY,
                                           SCENE3D_GROUND_STYLE_PAINTED));
    all = images.smokeCount;
    UT_CHECK_MSG(all >= 9 && all <= 25, "%d chimneys", all);
    for (i = 0; i < all; i++) {
        const float *p = images.smoke[i];
        int mx = (int)floorf(p[0]), my = (int)floorf(p[2]);
        UT_CHECK(om->tile[mx][my] == BUILDING);
        /* Over the roof's ridge, as the 3D view builds its chimney. */
        UT_CHECK_MSG(p[1] > SCENE3D_WALL_HEIGHT && p[1] < 2.0f, "%f", p[1]);
        for (k = 0; k < i; k++) {
            UT_CHECK((int)floorf(images.smoke[k][0]) != mx ||
                     (int)floorf(images.smoke[k][2]) != my);
        }
    }

    /* Built again: the same list. */
    UT_CHECK(scene3dGroundBuildChunkImages(seen, &mesh, &again, om, NULL, NULL,
                                           CCX, CCY,
                                           SCENE3D_GROUND_STYLE_PAINTED));
    UT_CHECK(again.smokeCount == all);
    UT_CHECK(memcmp(again.smoke, images.smoke,
                    sizeof(images.smoke[0]) * (size_t)all) == 0);

    /* A quarter: those of the squares a quarter picks, and of no other. */
    rules.chimneySmoke = 0.25f;
    scene3dGroundSeenSetBuildings(seen, &rules);
    UT_CHECK(scene3dGroundBuildChunkImages(seen, &mesh, &again, om, NULL, NULL,
                                           CCX, CCY,
                                           SCENE3D_GROUND_STYLE_PAINTED));
    UT_CHECK(again.smokeCount < all);
    {
        int want = 0, at = 0;
        for (i = 0; i < all; i++) {
            int mx = (int)floorf(images.smoke[i][0]);
            int my = (int)floorf(images.smoke[i][2]);
            if (!scene3dChimneySmokes(mx, my, 0.25f)) continue;
            want++;
            UT_CHECK(at < again.smokeCount &&
                     memcmp(again.smoke[at], images.smoke[i],
                            sizeof(images.smoke[0])) == 0);
            at++;
        }
        UT_CHECK(again.smokeCount == want);
    }

    /* None at a share of 0, and the mesh as at a share of 1. */
    {
        Scene3dMesh first;
        scene3dMeshInit(&first);
        rules.chimneySmoke = 1.0f;
        scene3dGroundSeenSetBuildings(seen, &rules);
        UT_CHECK(scene3dGroundBuildChunkImages(seen, &first, &again, om, NULL,
                                               NULL, CCX, CCY,
                                               SCENE3D_GROUND_STYLE_PAINTED));
        rules.chimneySmoke = 0.0f;
        scene3dGroundSeenSetBuildings(seen, &rules);
        UT_CHECK(scene3dGroundBuildChunkImages(seen, &mesh, &again, om, NULL,
                                               NULL, CCX, CCY,
                                               SCENE3D_GROUND_STYLE_PAINTED));
        UT_CHECK(again.smokeCount == 0);
        UT_CHECK(mesh.vertCount == first.vertCount &&
                 memcmp(mesh.verts, first.verts,
                        sizeof(Scene3dVertex) * mesh.vertCount) == 0);
        scene3dMeshFree(&first);
    }

    /* The plain look builds no chimneys. */
    rules.chimneySmoke = 1.0f;
    scene3dGroundSeenSetBuildings(seen, &rules);
    scene3dGroundSeenSetMiniature(seen, false);
    UT_CHECK(scene3dGroundBuildChunkImages(seen, &mesh, &again, om, NULL, NULL,
                                           CCX, CCY,
                                           SCENE3D_GROUND_STYLE_PAINTED));
    UT_CHECK(again.smokeCount == 0);
    scene3dGroundSeenSetMiniature(seen, true);

    /* A skin's chimney: from the top of its _smoke part, turned with it. */
    memset(&set, 0, sizeof(set));
    set.variants[SCENE3D_PIECE_ROOF_CHIMNEY] = 1;
    scene3dGroundSeenSetPieces(seen, &set);
    models.marked = true;
    scene3dGroundSeenSetModels(seen, chimneyModelFn, &models);
    UT_CHECK(scene3dGroundBuildChunkImages(seen, &mesh, &again, om, NULL, NULL,
                                           CCX, CCY,
                                           SCENE3D_GROUND_STYLE_PAINTED));
    UT_CHECK_MSG(again.smokeCount == all, "%d of %d", again.smokeCount, all);
    for (i = 0; i < again.smokeCount; i++) {
        const float *p = again.smoke[i];
        UT_CHECK_MSG(fabsf(p[1] - 1.05f) < 1e-3f, "%f", p[1]);
        UT_CHECK_MSG(turnedFrom(p[0], p[2], 0.72f, 0.22f), "%f %f", p[0], p[2]);
    }
    /* And with none, from the top of the piece. */
    models.marked = false;
    scene3dGroundSeenSetModels(seen, NULL, NULL);
    scene3dGroundSeenSetModels(seen, chimneyModelFn, &models);
    UT_CHECK(scene3dGroundBuildChunkImages(seen, &mesh, &again, om, NULL, NULL,
                                           CCX, CCY,
                                           SCENE3D_GROUND_STYLE_PAINTED));
    UT_CHECK(again.smokeCount == all);
    for (i = 0; i < again.smokeCount; i++) {
        const float *p = again.smoke[i];
        UT_CHECK_MSG(fabsf(p[1] - 1.40f) < 1e-3f, "%f", p[1]);
        UT_CHECK_MSG(turnedFrom(p[0], p[2], 0.45f, 0.45f), "%f %f", p[0], p[2]);
    }

done:
    scene3dGroundSeenSetModels(seen, NULL, NULL);
    scene3dMeshFree(&mesh);
    scene3dGroundImagesFree(&images);
    scene3dGroundImagesFree(&again);
    free(om);
    free(seen);
    return rc;
}
