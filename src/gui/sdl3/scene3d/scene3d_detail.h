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
 *Name:          Scene3D detail
 *Filename:      scene3d_detail.h
 *Purpose:
 *  What the 3D view spends on its looks, one value for
 *  each thing that costs: Scene3dDetail. Each of the four
 *  quality levels (low, medium, high and ultra) is one of
 *  these, made by scene3dDetailPreset from one table
 *  (scene3d_detail.c), and a player may set the values one
 *  by one instead (Custom in Settings). The drawer, the
 *  entity builder and the view read the values, never the
 *  level: a frame given the preset of a level is drawn as
 *  that level always was.
 *
 *  Every value is a level from 0 up, the higher the
 *  costlier, so two sets can be compared and one held
 *  under another (scene3dDetailCap). The anti-aliasing is
 *  kept as its count of samples a pixel, 1, 2, 4 or 8,
 *  whose level is 0 to 3.
 *
 *  Plain C with no SDL in it, so the frontend and the unit
 *  tests use it as the view does.
 *********************************************************/

#ifndef SCENE3D_DETAIL_H
#define SCENE3D_DETAIL_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Scene3dDetail.shadows: none, or a shadow map 1024, 2048 or 4096 pixels a
 * side, the last with smoother edges. */
#define SCENE3D_SHADOWS_OFF    0
#define SCENE3D_SHADOWS_LOW    1
#define SCENE3D_SHADOWS_MEDIUM 2
#define SCENE3D_SHADOWS_HIGH   3

/* The least side a shadow map is held to by scene3dDetailShadowSide. */
#define SCENE3D_SHADOW_SIDE_LEAST 256

/* The side in pixels of the shadow map for Scene3dDetail.shadows: 0 for
 * SCENE3D_SHADOWS_OFF, 1024 for low, 4096 for high and 2048 for anything
 * else. Where `most` is not 0 the side is no more than the largest power of
 * two not over it, and never under SCENE3D_SHADOW_SIDE_LEAST. */
uint32_t scene3dDetailShadowSide(int shadows, uint32_t most);

/* Scene3dDetail.bloom: no glow round what is brighter than white; the glow
 * smeared once; twice, the second time wider; and twice with shafts of
 * light from the sun and a wider glow again (the wider glow is drawn by the
 * rich finish, so only with lighting on). */
#define SCENE3D_BLOOM_OFF    0
#define SCENE3D_BLOOM_LOW    1
#define SCENE3D_BLOOM_MEDIUM 2
#define SCENE3D_BLOOM_HIGH   3

/* Scene3dDetail.contact: the creases where things meet the ground not
 * darkened; darkened from half a square round each pixel; or from eight
 * places within three quarters of a square, from distances drawn as full
 * floats, and smoothed keeping to one distance. */
#define SCENE3D_CONTACT_OFF      0
#define SCENE3D_CONTACT_BASIC    1
#define SCENE3D_CONTACT_DETAILED 2

/* Scene3dDetail.trees: how far from the eye trees keep their leaves and the
 * small things on the ground are drawn: 8 squares and no ground cover, with
 * a forest's spare trees left out; 12 and 11; 18 and 16. */
#define SCENE3D_TREES_LOW    0
#define SCENE3D_TREES_MEDIUM 1
#define SCENE3D_TREES_HIGH   2

/* Scene3dDetail.water: boats, mines and tanks on boats still on the water,
 * or riding its swell. */
#define SCENE3D_WATER_FLAT  0
#define SCENE3D_WATER_SWELL 1

/* Scene3dDetail.effects: the particles and other effects the entity builder
 * makes. Low: fewer puffs, no smoke from damaged tanks, no wading spray.
 * Medium: all of those. High: the water's fuller rings and a dead base's
 * flag kept down. Full: fuller explosions, fire, wreck columns, gun smoke,
 * track dust and prints, craters filling with water, chimney smoke, grass
 * pushed aside, base flags that come down and go up, soft puffs. */
#define SCENE3D_EFFECTS_LOW    0
#define SCENE3D_EFFECTS_MEDIUM 1
#define SCENE3D_EFFECTS_HIGH   2
#define SCENE3D_EFFECTS_FULL   3

/* Scene3dDetail.pillSmoke: what a pillbox damaged enough to smoke gives off.
 * None; a few small puffs climbing from it over and over (4, 7 once it is
 * dead); or a tall column of billows. */
#define SCENE3D_PILL_SMOKE_NONE   0
#define SCENE3D_PILL_SMOKE_PUFFS  1
#define SCENE3D_PILL_SMOKE_COLUMN 2

typedef struct Scene3dDetail {
  uint8_t samples;    /* anti-aliasing: samples a pixel, 1, 2, 4 or 8. Read
                         when the view's drawer is made */
  uint8_t finish;     /* 1: the frame is drawn bright and finished after
                         (post-processing), which the glow, the creases, the
                         clouds and the blurs need; 0: straight into the
                         picture with colours cut off at white, and no clouds
                         in the sky */
  uint8_t shadows;    /* SCENE3D_SHADOWS_* */
  uint8_t bloom;      /* SCENE3D_BLOOM_* */
  uint8_t contact;    /* SCENE3D_CONTACT_* */
  uint8_t trees;      /* SCENE3D_TREES_* */
  uint8_t water;      /* SCENE3D_WATER_* */
  uint8_t lighting;   /* 1: the rich lighting: lit and textured surfaces, the
                         rippled water reflecting the sky, a skin's normal and
                         finish maps, light from blasts, the fuller sky and
                         the rich finish (the air, the tone curve, the dark
                         corners of the picture) */
  uint8_t effects;    /* SCENE3D_EFFECTS_* */
  uint8_t pillSmoke;  /* SCENE3D_PILL_SMOKE_* */
  uint8_t ambient;    /* 1: life that goes on round the player: the birds in
                         the forests, the gulls over the sea, the ducks on
                         rivers, the bubbles in swamps, and swamps built as
                         marsh, reeds thick along their water */
  uint8_t focusKinds; /* 1: every kind of focus blur is drawn; 0: those by
                         distance are not, and the blur at the top and bottom
                         of the picture is drawn in their place
                         (scene3dDetailFocusDrawn) */
  uint8_t motion;     /* 1: a tank's aerial sways and is thrown, its hull
                         rocks back as it fires and shudders when hit, and its
                         exhaust smokes */
  uint8_t shake;      /* 1: the camera shakes at an explosion near the
                         player's tank */
} Scene3dDetail;

/* The four quality levels, as the Settings dialog numbers them
 * (SCENE3D_VIEW_QUALITY_* of scene3d_view.h). */
#define SCENE3D_PRESET_LOW    0
#define SCENE3D_PRESET_MEDIUM 1
#define SCENE3D_PRESET_HIGH   2
#define SCENE3D_PRESET_ULTRA  3
#define SCENE3D_PRESETS       4

/* The values of each quality level, by SCENE3D_PRESET_*. */
extern const Scene3dDetail kScene3dDetailPresets[SCENE3D_PRESETS];

/* The values of a quality level; a level out of range is held to the
 * nearest. */
void scene3dDetailPreset(int preset, Scene3dDetail *out);

/* The same for the drawer's SCENE3D_QUALITY_* (scene3d_gpu.h), whose 0 is
 * medium, as is anything past ultra. */
void scene3dDetailOfQuality(uint32_t quality, Scene3dDetail *out);

/* Each value by its number, for the settings, the preferences and the tools
 * that set them one by one. */
#define SCENE3D_DETAIL_SAMPLES     0
#define SCENE3D_DETAIL_FINISH      1
#define SCENE3D_DETAIL_SHADOWS     2
#define SCENE3D_DETAIL_BLOOM       3
#define SCENE3D_DETAIL_CONTACT     4
#define SCENE3D_DETAIL_TREES       5
#define SCENE3D_DETAIL_WATER       6
#define SCENE3D_DETAIL_LIGHTING    7
#define SCENE3D_DETAIL_EFFECTS     8
#define SCENE3D_DETAIL_PILL_SMOKE  9
#define SCENE3D_DETAIL_AMBIENT     10
#define SCENE3D_DETAIL_FOCUS_KINDS 11
#define SCENE3D_DETAIL_MOTION      12
#define SCENE3D_DETAIL_SHAKE       13
#define SCENE3D_DETAIL_COUNT       14
/* The first SCENE3D_DETAIL_CUSTOM of them are the ones a player sets in
 * Custom; the focus blur's kinds, the tank's motion and the camera's shake
 * come from the player's own settings. */
#define SCENE3D_DETAIL_CUSTOM      11

/* How many levels value `which` has (2 for an on/off one), 0 for no such
 * value. */
int scene3dDetailLevels(int which);
/* A value's level, 0 up; for the anti-aliasing 0 to 3 for 1, 2, 4 and 8
 * samples. -1 for no such value. */
int scene3dDetailLevel(const Scene3dDetail *d, int which);
/* Sets a value by its level, held to the levels it has. */
void scene3dDetailSetLevel(Scene3dDetail *d, int which, int level);
/* A short name for each value, the same in every language: for the
 * preferences' keys and a tool's command line. NULL for no such value. */
const char *scene3dDetailName(int which);
/* The value named so, or -1. */
int scene3dDetailByName(const char *name);

/* Which focus blur is drawn (SCENE3D_FOCUS_* of scene3d_gpu.h) when `asked`
 * is asked for at a strength, 1 its own: none when it asks for none or the
 * strength is nothing, the blur at the top and bottom of the picture in place
 * of one by distance where those are not drawn (focusKinds), and otherwise
 * the one asked for. It says nothing of the post-processing (finish), without
 * which no blur is drawn at all. */
uint32_t scene3dDetailFocusDrawn(const Scene3dDetail *d, uint32_t asked,
                                 float strength);

/* Whether two sets are the same in every value. */
bool scene3dDetailSame(const Scene3dDetail *a, const Scene3dDetail *b);
/* Lowers each value of d that is above cap's to cap's. */
void scene3dDetailCap(Scene3dDetail *d, const Scene3dDetail *cap);

/* The sample count a drawer uses when samples are asked for and the device
 * can do the counts in `supported`, bit k for 2 to the k (bit 0, one sample,
 * is always taken as supported): the most it can do that is not more than
 * asked. */
int scene3dDetailSamplesUsable(int wanted, unsigned supported);

/* When a view compares its map memory with the ground it has built, and so
 * when the ground takes up what its detail says (the swamp's reeds, the
 * shore's wet band, the craters that fill): at the first frame, when the
 * memory's generation changes, every 30 frames whatever, and at the frame
 * after its detail changes. */
typedef struct Scene3dGroundPace {
  bool     synced;     /* compared at least once since it was last reset */
  bool     owed;       /* compared at the next frame whatever */
  unsigned generation; /* the memory's generation at the last compare */
  int      frames;     /* frames since then */
} Scene3dGroundPace;

/* Counts a frame: whether to compare at it, the memory being at
 * `generation`. */
bool scene3dGroundPaceDue(Scene3dGroundPace *p, unsigned generation);
/* The compare was made, the memory at `generation`. */
void scene3dGroundPaceDone(Scene3dGroundPace *p, unsigned generation);
/* Puts want in *have, the view's detail: whether that changed it, and if
 * it did, the next frame compares. */
bool scene3dGroundPaceDetail(Scene3dGroundPace *p, Scene3dDetail *have,
                             const Scene3dDetail *want);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_DETAIL_H */
