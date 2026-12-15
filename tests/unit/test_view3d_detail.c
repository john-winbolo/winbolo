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

/*
 * The 3D view's quality values (src/gui/sdl3/scene3d/scene3d_detail.c) and
 * the player's choice of a level or Custom (src/gui/sdl3/view3d_detail.c):
 *
 *   - view3d_detail_presets:      each level's values, as the table gives
 *                                 them.
 *   - view3d_detail_of_quality:   each SCENE3D_QUALITY_* gives the values
 *                                 the drawer, the view and the entity
 *                                 builder decided from the level before
 *                                 there were values.
 *   - view3d_detail_ground_pace:  when the view compares its ground with
 *                                 the map memory: a change of detail at
 *                                 the next frame.
 *   - view3d_detail_prefs:        the choice and Custom's values written and
 *                                 read back, a file from before Custom with
 *                                 "3D View Quality" alone, and values out of
 *                                 range.
 *   - view3d_detail_custom_pick:  Custom picked the first time takes the
 *                                 showing level's values, and after that
 *                                 keeps its own.
 *   - view3d_detail_focus_drawn:  which focus blur is drawn for each asked
 *                                 for, with and without the kinds by
 *                                 distance, and at no strength.
 *   - view3d_detail_bench_custom: the benchmark's runs with Custom ticked,
 *                                 and its values listed under the results.
 *   - view3d_detail_samples:      anti-aliasing the graphics card cannot do
 *                                 falls to the most it can.
 *   - view3d_detail_wind_prefs:   the wind setting written and read back,
 *                                 on with no key.
 *   - view3d_detail_wind_not_custom: the wind setting off leaves every
 *                                 level reading as itself, never as Custom,
 *                                 with the same values.
 */

#include <stdio.h>
#include <string.h>

#include "test_harness.h"
#include "gui/sdl3/view3d_detail.h"
#include "gui/sdl3/scene3d/scene3d_detail.h"
#include "gui/sdl3/scene3d/scene3d_gpu.h" /* SCENE3D_QUALITY_* */
#include "gui/sdl3/bench3d.h"

#ifndef _WIN32
#include <unistd.h>
#include "common/prefs.h"
#endif

/* One level's values, in the struct's order. */
static bool detailIs(const Scene3dDetail *d, int samples, int finish,
                     int shadows, int bloom, int contact, int trees, int water,
                     int lighting, int effects, int pillSmoke, int ambient,
                     int focusKinds, int motion, int shake) {
  return d->samples == samples && d->finish == finish &&
         d->shadows == shadows && d->bloom == bloom &&
         d->contact == contact && d->trees == trees && d->water == water &&
         d->lighting == lighting && d->effects == effects &&
         d->pillSmoke == pillSmoke && d->ambient == ambient &&
         d->focusKinds == focusKinds && d->motion == motion &&
         d->shake == shake;
}

int run_view3d_detail_presets(void) {
  Scene3dDetail d;
  scene3dDetailPreset(SCENE3D_PRESET_LOW, &d);
  UT_ASSERT(detailIs(&d, 2, 0, SCENE3D_SHADOWS_LOW, SCENE3D_BLOOM_OFF,
                     SCENE3D_CONTACT_OFF, SCENE3D_TREES_LOW,
                     SCENE3D_WATER_FLAT, 0, SCENE3D_EFFECTS_LOW,
                     SCENE3D_PILL_SMOKE_NONE, 0, 0, 0, 0));
  scene3dDetailPreset(SCENE3D_PRESET_MEDIUM, &d);
  UT_ASSERT(detailIs(&d, 4, 1, SCENE3D_SHADOWS_MEDIUM, SCENE3D_BLOOM_LOW,
                     SCENE3D_CONTACT_BASIC, SCENE3D_TREES_MEDIUM,
                     SCENE3D_WATER_FLAT, 0, SCENE3D_EFFECTS_MEDIUM,
                     SCENE3D_PILL_SMOKE_PUFFS, 0, 0, 1, 1));
  scene3dDetailPreset(SCENE3D_PRESET_HIGH, &d);
  UT_ASSERT(detailIs(&d, 4, 1, SCENE3D_SHADOWS_HIGH, SCENE3D_BLOOM_MEDIUM,
                     SCENE3D_CONTACT_BASIC, SCENE3D_TREES_HIGH,
                     SCENE3D_WATER_FLAT, 0, SCENE3D_EFFECTS_HIGH,
                     SCENE3D_PILL_SMOKE_PUFFS, 1, 0, 1, 1));
  scene3dDetailPreset(SCENE3D_PRESET_ULTRA, &d);
  UT_ASSERT(detailIs(&d, 8, 1, SCENE3D_SHADOWS_HIGH, SCENE3D_BLOOM_HIGH,
                     SCENE3D_CONTACT_DETAILED, SCENE3D_TREES_HIGH,
                     SCENE3D_WATER_SWELL, 1, SCENE3D_EFFECTS_FULL,
                     SCENE3D_PILL_SMOKE_COLUMN, 1, 1, 1, 1));
  /* Out of range is held to the nearest level. */
  Scene3dDetail medium, end;
  scene3dDetailPreset(SCENE3D_PRESET_MEDIUM, &medium);
  scene3dDetailPreset(9, &d);
  scene3dDetailPreset(SCENE3D_PRESET_ULTRA, &end);
  UT_ASSERT(scene3dDetailSame(&d, &end));
  scene3dDetailPreset(-1, &d);
  scene3dDetailPreset(SCENE3D_PRESET_LOW, &end);
  UT_ASSERT(scene3dDetailSame(&d, &end));

  /* Each value by its index, its levels and its name, both ways. */
  for (int i = 0; i < SCENE3D_DETAIL_COUNT; i++) {
    const char *name = scene3dDetailName(i);
    UT_ASSERT_MSG(name != NULL && scene3dDetailByName(name) == i,
                  "value %d's name", i);
    UT_ASSERT_MSG(scene3dDetailLevels(i) >= 2, "value %d's levels", i);
    for (int level = 0; level < scene3dDetailLevels(i); level++) {
      Scene3dDetail set = medium;
      scene3dDetailSetLevel(&set, i, level);
      UT_ASSERT_MSG(scene3dDetailLevel(&set, i) == level,
                    "value %d level %d", i, level);
    }
  }
  UT_ASSERT(scene3dDetailByName("nonsense") < 0);
  /* The anti-aliasing's levels are counts: 1, 2, 4 and 8. */
  Scene3dDetail aa = medium;
  scene3dDetailSetLevel(&aa, SCENE3D_DETAIL_SAMPLES, 3);
  UT_ASSERT(aa.samples == 8);
  scene3dDetailSetLevel(&aa, SCENE3D_DETAIL_SAMPLES, 0);
  UT_ASSERT(aa.samples == 1);

  /* Held to high's, value by value: what a map preview draws. */
  Scene3dDetail ultra, high, capped;
  scene3dDetailPreset(SCENE3D_PRESET_ULTRA, &ultra);
  scene3dDetailPreset(SCENE3D_PRESET_HIGH, &high);
  capped = ultra;
  scene3dDetailCap(&capped, &high);
  UT_ASSERT(scene3dDetailSame(&capped, &high));
  capped = medium;
  scene3dDetailCap(&capped, &high);
  UT_ASSERT(scene3dDetailSame(&capped, &medium));
  return 0;
}

int run_view3d_detail_of_quality(void) {
  /* What each level decided before there were values, written out as the
   * drawer, the view and the entity builder asked it: the drawer told
   * ultra it was high and kept "ultra" beside it. */
  static const uint32_t qualities[] = {
      SCENE3D_QUALITY_DEFAULT, SCENE3D_QUALITY_LOW, SCENE3D_QUALITY_MEDIUM,
      SCENE3D_QUALITY_HIGH, SCENE3D_QUALITY_ULTRA, 99};
  for (size_t i = 0; i < sizeof qualities / sizeof qualities[0]; i++) {
    uint32_t asked = qualities[i];
    bool ultra = asked == SCENE3D_QUALITY_ULTRA;
    uint32_t q = ultra ? SCENE3D_QUALITY_HIGH : asked;
    if (q == SCENE3D_QUALITY_DEFAULT || q > SCENE3D_QUALITY_HIGH) {
      q = SCENE3D_QUALITY_MEDIUM;
    }
    bool low = q == SCENE3D_QUALITY_LOW;
    bool high = q == SCENE3D_QUALITY_HIGH;
    Scene3dDetail d;
    scene3dDetailOfQuality(asked, &d);
    /* The drawer. */
    UT_ASSERT_MSG(d.finish == !low, "%u finish", asked);
    int want = low ? 0 : high ? 2 : 1;
    UT_ASSERT_MSG(d.shadows != SCENE3D_SHADOWS_OFF &&
                      d.shadows - 1 == want,
                  "%u shadow map", asked);
    UT_ASSERT_MSG((d.shadows >= SCENE3D_SHADOWS_HIGH) == high,
                  "%u shadow softness", asked);
    UT_ASSERT_MSG((d.bloom >= SCENE3D_BLOOM_MEDIUM) == high,
                  "%u glow rounds", asked);
    UT_ASSERT_MSG((d.bloom >= SCENE3D_BLOOM_HIGH) == ultra,
                  "%u wide glow and shafts", asked);
    UT_ASSERT_MSG((d.contact != SCENE3D_CONTACT_OFF) == !low,
                  "%u corners", asked);
    UT_ASSERT_MSG((d.contact >= SCENE3D_CONTACT_DETAILED) == ultra,
                  "%u detailed corners", asked);
    UT_ASSERT_MSG(d.trees == (low    ? SCENE3D_TREES_LOW
                              : high ? SCENE3D_TREES_HIGH
                                     : SCENE3D_TREES_MEDIUM),
                  "%u trees", asked);
    UT_ASSERT_MSG((d.water >= SCENE3D_WATER_SWELL) == ultra, "%u swell",
                  asked);
    UT_ASSERT_MSG(d.lighting == ultra, "%u lighting", asked);
    UT_ASSERT_MSG(d.focusKinds == ultra, "%u focus kinds", asked);
    /* The one change from before: the anti-aliasing, which was 4 at every
     * level, is 2 at low and 8 at ultra. */
    UT_ASSERT_MSG(d.samples == (low ? 2 : ultra ? 8 : 4), "%u samples",
                  asked);
    /* The entity builder and the view. */
    UT_ASSERT_MSG((d.effects <= SCENE3D_EFFECTS_LOW) == low, "%u few effects",
                  asked);
    UT_ASSERT_MSG((d.effects >= SCENE3D_EFFECTS_FULL) == ultra,
                  "%u full effects", asked);
    UT_ASSERT_MSG((d.effects == SCENE3D_EFFECTS_HIGH) == (high && !ultra),
                  "%u high effects", asked);
    UT_ASSERT_MSG(d.pillSmoke == (low     ? SCENE3D_PILL_SMOKE_NONE
                                  : ultra ? SCENE3D_PILL_SMOKE_COLUMN
                                          : SCENE3D_PILL_SMOKE_PUFFS),
                  "%u pillbox smoke", asked);
    UT_ASSERT_MSG(d.ambient == high, "%u birds", asked);
    UT_ASSERT_MSG(d.motion == !low && d.shake == !low, "%u motion", asked);
  }
  return 0;
}

int run_view3d_detail_ground_pace(void) {
  Scene3dGroundPace pace;
  Scene3dDetail have, want;
  int frame;
  memset(&pace, 0, sizeof pace);
  scene3dDetailOfQuality(SCENE3D_QUALITY_MEDIUM, &have);
  /* The first frame compares, and the next ones with the memory as it was
     do not, until the 30th. */
  UT_ASSERT(scene3dGroundPaceDue(&pace, 7));
  scene3dGroundPaceDone(&pace, 7);
  for (frame = 1; frame < 30; frame++) {
    UT_ASSERT_MSG(!scene3dGroundPaceDue(&pace, 7), "frame %d", frame);
  }
  UT_ASSERT(scene3dGroundPaceDue(&pace, 7));
  scene3dGroundPaceDone(&pace, 7);
  /* A new generation compares at once. */
  UT_ASSERT(!scene3dGroundPaceDue(&pace, 7));
  UT_ASSERT(scene3dGroundPaceDue(&pace, 8));
  scene3dGroundPaceDone(&pace, 8);
  UT_ASSERT(!scene3dGroundPaceDue(&pace, 8));
  /* The same detail again changes nothing. */
  want = have;
  UT_ASSERT(!scene3dGroundPaceDetail(&pace, &have, &want));
  UT_ASSERT(!scene3dGroundPaceDue(&pace, 8));
  /* Ultra, with the swamp's reeds and the craters that fill: the next
     frame compares, so the ground takes them up then, and once only. */
  scene3dDetailOfQuality(SCENE3D_QUALITY_ULTRA, &want);
  UT_ASSERT(scene3dGroundPaceDetail(&pace, &have, &want));
  UT_ASSERT(scene3dDetailSame(&have, &want));
  UT_ASSERT_MSG(scene3dGroundPaceDue(&pace, 8),
                "a change of detail waits for the next compare");
  scene3dGroundPaceDone(&pace, 8);
  UT_ASSERT(!scene3dGroundPaceDue(&pace, 8));
  return 0;
}

#ifdef _WIN32

int run_view3d_detail_prefs(void) { return 0; }

#else

static void cleanup(const char *path) {
  char sibling[1100];
  unlink(path);
  snprintf(sibling, sizeof sibling, "%s.tmp", path);
  unlink(sibling);
  snprintf(sibling, sizeof sibling, "%s.corrupt", path);
  unlink(sibling);
}

int run_view3d_detail_prefs(void) {
  char path[1024];
  UT_ASSERT(utScratchPath(path, sizeof path, "prefs.json"));
  cleanup(path);

  /* A file from before Custom: "3D View Quality" alone. */
  prefsInit(path);
  UT_ASSERT(prefsSetString("WINDOW", "3D View Quality", "2"));
  prefsShutdown();
  prefsInit(path);
  View3dQuality q;
  view3dQualityRead(&q);
  UT_ASSERT(q.choice == SCENE3D_PRESET_HIGH);
  UT_ASSERT(!q.customSet);
  /* Custom picked for the first time from there is high's values. */
  view3dQualityPick(&q, VIEW3D_QUALITY_CUSTOM);
  Scene3dDetail high;
  scene3dDetailPreset(SCENE3D_PRESET_HIGH, &high);
  UT_ASSERT(scene3dDetailSame(&q.custom, &high));
  prefsShutdown();
  cleanup(path);

  /* Custom's values written and read back from the file. */
  prefsInit(path);
  view3dQualityDefaults(&q);
  view3dQualityPick(&q, VIEW3D_QUALITY_CUSTOM);
  view3dQualitySetCustom(&q, SCENE3D_DETAIL_SAMPLES, 3);
  view3dQualitySetCustom(&q, SCENE3D_DETAIL_FINISH, 0);
  view3dQualitySetCustom(&q, SCENE3D_DETAIL_SHADOWS, SCENE3D_SHADOWS_OFF);
  view3dQualitySetCustom(&q, SCENE3D_DETAIL_BLOOM, SCENE3D_BLOOM_HIGH);
  view3dQualitySetCustom(&q, SCENE3D_DETAIL_CONTACT, SCENE3D_CONTACT_DETAILED);
  view3dQualitySetCustom(&q, SCENE3D_DETAIL_TREES, SCENE3D_TREES_LOW);
  view3dQualitySetCustom(&q, SCENE3D_DETAIL_WATER, SCENE3D_WATER_SWELL);
  view3dQualitySetCustom(&q, SCENE3D_DETAIL_LIGHTING, 1);
  view3dQualitySetCustom(&q, SCENE3D_DETAIL_EFFECTS, SCENE3D_EFFECTS_FULL);
  view3dQualitySetCustom(&q, SCENE3D_DETAIL_PILL_SMOKE,
                         SCENE3D_PILL_SMOKE_NONE);
  view3dQualitySetCustom(&q, SCENE3D_DETAIL_AMBIENT, 1);
  Scene3dDetail written = q.custom;
  /* Then a level chosen: Custom's values are kept beside it. */
  view3dQualityPick(&q, SCENE3D_PRESET_LOW);
  view3dQualityWrite(&q);
  prefsShutdown();
  prefsInit(path);
  View3dQuality back;
  view3dQualityRead(&back);
  UT_ASSERT(back.choice == SCENE3D_PRESET_LOW);
  UT_ASSERT(back.customSet);
  for (int i = 0; i < SCENE3D_DETAIL_CUSTOM; i++) {
    UT_ASSERT_MSG(scene3dDetailLevel(&back.custom, i) ==
                      scene3dDetailLevel(&written, i),
                  "%s: wrote %d, read %d", view3dDetailKey(i),
                  scene3dDetailLevel(&written, i),
                  scene3dDetailLevel(&back.custom, i));
  }
  char buff[32];
  prefsGetString("WINDOW", "3D View Custom Anti-aliasing", "", buff,
                 sizeof buff);
  UT_ASSERT_MSG(strcmp(buff, "8") == 0, "samples kept as %s", buff);
  /* And they come back when Custom is picked again. */
  view3dQualityPick(&back, VIEW3D_QUALITY_CUSTOM);
  Scene3dDetail shown;
  view3dQualityShown(&back, &shown);
  for (int i = 0; i < SCENE3D_DETAIL_CUSTOM; i++) {
    UT_ASSERT(scene3dDetailLevel(&shown, i) == scene3dDetailLevel(&written, i));
  }
  prefsShutdown();
  cleanup(path);

  /* Out of range: the choice reads as medium, and a value as the level's
   * it was made from. Custom chosen with no values is medium's. */
  prefsInit(path);
  UT_ASSERT(prefsSetString("WINDOW", "3D View Quality", "7"));
  UT_ASSERT(prefsSetString("WINDOW", "3D View Custom Shadows", "9"));
  UT_ASSERT(prefsSetString("WINDOW", "3D View Custom Anti-aliasing", "3"));
  UT_ASSERT(prefsSetString("WINDOW", "3D View Custom Bloom", "x"));
  view3dQualityRead(&q);
  UT_ASSERT(q.choice == SCENE3D_PRESET_MEDIUM);
  Scene3dDetail medium;
  scene3dDetailPreset(SCENE3D_PRESET_MEDIUM, &medium);
  UT_ASSERT(q.custom.shadows == medium.shadows);
  UT_ASSERT(q.custom.samples == medium.samples);
  UT_ASSERT(q.custom.bloom == medium.bloom);
  UT_ASSERT(prefsSetString("WINDOW", "3D View Quality", "4"));
  view3dQualityRead(&q);
  UT_ASSERT(q.choice == VIEW3D_QUALITY_CUSTOM && q.customSet);
  view3dQualityShown(&q, &shown);
  UT_ASSERT(scene3dDetailSame(&shown, &medium));
  prefsShutdown();
  cleanup(path);
  return 0;
}

int run_view3d_detail_wind_prefs(void) {
  char path[1024];
  UT_ASSERT(utScratchPath(path, sizeof path, "prefs.json"));
  cleanup(path);

  /* No key: on. */
  prefsInit(path);
  UT_ASSERT(view3dWindRead());
  /* Off written and read back from the file, then on again. */
  view3dWindWrite(false);
  prefsShutdown();
  prefsInit(path);
  UT_ASSERT(!view3dWindRead());
  char buff[16];
  prefsGetString("WINDOW", VIEW3D_WIND_KEY, "", buff, sizeof buff);
  UT_ASSERT_MSG(strcmp(buff, "No") == 0, "kept as %s", buff);
  view3dWindWrite(true);
  prefsShutdown();
  prefsInit(path);
  UT_ASSERT(view3dWindRead());
  /* No in any case is off; anything else is on. */
  UT_ASSERT(prefsSetString("WINDOW", VIEW3D_WIND_KEY, "no"));
  UT_ASSERT(!view3dWindRead());
  UT_ASSERT(prefsSetString("WINDOW", VIEW3D_WIND_KEY, "x"));
  UT_ASSERT(view3dWindRead());
  prefsShutdown();
  cleanup(path);
  return 0;
}

int run_view3d_detail_wind_not_custom(void) {
  char path[1024];
  UT_ASSERT(utScratchPath(path, sizeof path, "prefs.json"));
  /* It is not one of Custom's values. */
  for (int i = 0; i < SCENE3D_DETAIL_COUNT; i++) {
    const char *key = view3dDetailKey(i);
    UT_ASSERT(key == NULL || strcmp(key, VIEW3D_WIND_KEY) != 0);
  }
  for (int level = SCENE3D_PRESET_LOW; level <= SCENE3D_PRESET_ULTRA;
       level++) {
    cleanup(path);
    prefsInit(path);
    View3dQuality q;
    view3dQualityDefaults(&q);
    view3dQualityPick(&q, level);
    view3dQualityWrite(&q);
    Scene3dDetail before;
    view3dQualityInEffect(&q, true, true, &before);
    view3dWindWrite(false);
    prefsShutdown();
    prefsInit(path);
    View3dQuality back;
    view3dQualityRead(&back);
    UT_ASSERT(!view3dWindRead());
    UT_ASSERT_MSG(back.choice == level && back.chosen && !back.customSet,
                  "level %d read as %d", level, back.choice);
    Scene3dDetail shown, preset, after;
    view3dQualityShown(&back, &shown);
    scene3dDetailPreset(level, &preset);
    UT_ASSERT_MSG(scene3dDetailSame(&shown, &preset), "level %d", level);
    view3dQualityInEffect(&back, true, true, &after);
    UT_ASSERT_MSG(scene3dDetailSame(&before, &after), "level %d", level);
    prefsShutdown();
  }
  cleanup(path);
  return 0;
}

#endif /* !_WIN32 */

#ifdef _WIN32
int run_view3d_detail_wind_prefs(void) { return 0; }
int run_view3d_detail_wind_not_custom(void) { return 0; }
#endif

int run_view3d_detail_custom_pick(void) {
  View3dQuality q;
  view3dQualityDefaults(&q);
  UT_ASSERT(q.choice == SCENE3D_PRESET_MEDIUM && !q.customSet);
  /* A value is not changed under a level. */
  view3dQualitySetCustom(&q, SCENE3D_DETAIL_SHADOWS, SCENE3D_SHADOWS_OFF);
  UT_ASSERT(!q.customSet);

  /* From each level, the first Custom is that level's values. */
  for (int level = SCENE3D_PRESET_LOW; level <= SCENE3D_PRESET_ULTRA;
       level++) {
    view3dQualityDefaults(&q);
    view3dQualityPick(&q, level);
    Scene3dDetail was, now;
    view3dQualityShown(&q, &was);
    view3dQualityPick(&q, VIEW3D_QUALITY_CUSTOM);
    view3dQualityShown(&q, &now);
    UT_ASSERT_MSG(scene3dDetailSame(&was, &now), "from level %d", level);
  }

  /* After that, Custom keeps its own whatever level was showing. */
  view3dQualityDefaults(&q);
  view3dQualityPick(&q, SCENE3D_PRESET_HIGH);
  view3dQualityPick(&q, VIEW3D_QUALITY_CUSTOM);
  view3dQualitySetCustom(&q, SCENE3D_DETAIL_EFFECTS, SCENE3D_EFFECTS_LOW);
  view3dQualityPick(&q, SCENE3D_PRESET_ULTRA);
  Scene3dDetail shown, ultra;
  view3dQualityShown(&q, &shown);
  scene3dDetailPreset(SCENE3D_PRESET_ULTRA, &ultra);
  UT_ASSERT(scene3dDetailSame(&shown, &ultra));
  view3dQualityPick(&q, VIEW3D_QUALITY_CUSTOM);
  view3dQualityShown(&q, &shown);
  Scene3dDetail want;
  scene3dDetailPreset(SCENE3D_PRESET_HIGH, &want);
  want.effects = SCENE3D_EFFECTS_LOW;
  UT_ASSERT(scene3dDetailSame(&shown, &want));

  /* What the game draws: the tank motion and camera shake settings at
   * every choice, and in Custom the focus blur's kinds. */
  Scene3dDetail drawn;
  view3dQualityPick(&q, SCENE3D_PRESET_LOW);
  view3dQualityInEffect(&q, true, true, &drawn);
  UT_ASSERT(drawn.motion == 1 && drawn.shake == 1 && drawn.focusKinds == 0);
  view3dQualityPick(&q, SCENE3D_PRESET_HIGH);
  view3dQualityInEffect(&q, false, false, &drawn);
  UT_ASSERT(drawn.motion == 0 && drawn.shake == 0 && drawn.focusKinds == 0);
  view3dQualityPick(&q, VIEW3D_QUALITY_CUSTOM);
  view3dQualityInEffect(&q, true, false, &drawn);
  UT_ASSERT(drawn.motion == 1 && drawn.shake == 0 && drawn.focusKinds == 1);
  return 0;
}

int run_view3d_detail_focus_drawn(void) {
  static const struct {
    uint32_t asked, without, with;
  } kinds[] = {
      {SCENE3D_FOCUS_BUILT_IN, SCENE3D_FOCUS_BUILT_IN, SCENE3D_FOCUS_BUILT_IN},
      {SCENE3D_FOCUS_OFF, SCENE3D_FOCUS_OFF, SCENE3D_FOCUS_OFF},
      {SCENE3D_FOCUS_DEPTH, SCENE3D_FOCUS_BUILT_IN, SCENE3D_FOCUS_DEPTH},
      {SCENE3D_FOCUS_BAND, SCENE3D_FOCUS_BUILT_IN, SCENE3D_FOCUS_BAND},
      {SCENE3D_FOCUS_CLOSE, SCENE3D_FOCUS_BUILT_IN, SCENE3D_FOCUS_CLOSE},
      /* No kind there is. */
      {SCENE3D_FOCUS_KINDS, SCENE3D_FOCUS_BUILT_IN, SCENE3D_FOCUS_BUILT_IN},
  };
  UT_ASSERT(sizeof(kinds) / sizeof(kinds[0]) == SCENE3D_FOCUS_KINDS + 1);
  for (int preset = 0; preset < SCENE3D_PRESETS; preset++) {
    Scene3dDetail d;
    scene3dDetailPreset(preset, &d);
    for (int i = 0; i < (int)(sizeof(kinds) / sizeof(kinds[0])); i++) {
      uint32_t want = preset == SCENE3D_PRESET_ULTRA ? kinds[i].with
                                                     : kinds[i].without;
      UT_ASSERT_MSG(scene3dDetailFocusDrawn(&d, kinds[i].asked, 1.0f) == want &&
                        scene3dDetailFocusDrawn(&d, kinds[i].asked, 0.01f) ==
                            want &&
                        scene3dDetailFocusDrawn(&d, kinds[i].asked, 2.0f) ==
                            want,
                    "level %d, kind %u", preset, (unsigned)kinds[i].asked);
      UT_ASSERT_MSG(scene3dDetailFocusDrawn(&d, kinds[i].asked, 0.0f) ==
                        SCENE3D_FOCUS_OFF,
                    "level %d, kind %u at no strength", preset,
                    (unsigned)kinds[i].asked);
    }
  }
  return 0;
}

int run_view3d_detail_bench_custom(void) {
  /* The four levels and Custom, as the Benchmark window ticks them. */
  bool res[1] = {true};
  bool skin[2] = {true, true};
  bool q[5] = {false, false, true, false, true};
  Bench3dRun runs[8];
  int n = bench3dPlanRuns(res, 1, skin, 2, q, 5, runs, 8);
  UT_ASSERT_MSG(n == 4, "n %d", n);
  static const int want[4][2] = {{0, 2}, {0, 4}, {1, 2}, {1, 4}};
  for (int i = 0; i < 4; i++) {
    UT_ASSERT_MSG(runs[i].skin == want[i][0] && runs[i].quality == want[i][1],
                  "run %d is %d %d", i, runs[i].skin, runs[i].quality);
  }
  /* Custom alone. */
  bool customOnly[5] = {false, false, false, false, true};
  n = bench3dPlanRuns(res, 1, skin, 1, customOnly, 5, runs, 8);
  UT_ASSERT(n == 1 && runs[0].quality == VIEW3D_QUALITY_CUSTOM);

  /* Its values listed under the results, in both texts. */
  Bench3dResult row;
  memset(&row, 0, sizeof row);
  row.width = 1280;
  row.height = 800;
  snprintf(row.skin, sizeof row.skin, "Default");
  snprintf(row.quality, sizeof row.quality, "Custom");
  row.ok = true;
  row.stats.avgFps = 60.0f;
  static const char *const cols[BENCH3D_COLS] = {
      "Resolution", "Skin", "Quality", "Avg", "Min", "Max", "1% low",
      "Median", "CPU", "Wait", "Triangles", "Draws", "Ready"};
  Bench3dHeader h;
  memset(&h, 0, sizeof h);
  h.title = "3D benchmark";
  h.notesTitle = "Custom quality";
  h.noteLabel[0] = "Anti-aliasing";
  h.noteValue[0] = "8x";
  h.noteLabel[1] = "Shadows";
  h.noteValue[1] = "Off";
  h.noteCount = 2;
  char md[4096], csv[4096];
  size_t mdLen = bench3dFormatMarkdown(&h, cols, &row, 1, md, sizeof md);
  UT_ASSERT(mdLen < sizeof md);
  const char *table = strstr(md, "| Custom");
  const char *notes = strstr(md, "**Custom quality**\n\n- Anti-aliasing: 8x\n"
                                 "- Shadows: Off\n");
  UT_ASSERT_MSG(table != NULL && notes != NULL && notes > table,
                "markdown:\n%s", md);
  size_t csvLen = bench3dFormatCsv(&h, cols, "Error", &row, 1, csv, sizeof csv);
  UT_ASSERT(csvLen < sizeof csv);
  const char *csvNotes =
      strstr(csv, "\nCustom quality\nAnti-aliasing,8x\nShadows,Off\n");
  UT_ASSERT_MSG(csvNotes != NULL && csvNotes > strstr(csv, "Custom,"),
                "csv:\n%s", csv);
  /* None without a Custom run. */
  h.noteCount = 0;
  bench3dFormatMarkdown(&h, cols, &row, 1, md, sizeof md);
  UT_ASSERT(strstr(md, "Custom quality") == NULL);
  return 0;
}

int run_view3d_detail_samples(void) {
  /* Bits 0 to 3 for 1, 2, 4 and 8 samples. */
  const unsigned all = 0xFu, upTo4 = 0x7u, only1 = 0x1u, gap = 0x5u;
  UT_ASSERT(scene3dDetailSamplesUsable(8, all) == 8);
  UT_ASSERT(scene3dDetailSamplesUsable(8, upTo4) == 4);
  UT_ASSERT(scene3dDetailSamplesUsable(4, upTo4) == 4);
  UT_ASSERT(scene3dDetailSamplesUsable(8, only1) == 1);
  UT_ASSERT(scene3dDetailSamplesUsable(2, gap) == 1);
  UT_ASSERT(scene3dDetailSamplesUsable(8, gap) == 4);
  UT_ASSERT(scene3dDetailSamplesUsable(1, all) == 1);
  UT_ASSERT(scene3dDetailSamplesUsable(0, all) == 1);
  /* A count that is not one asks for the most below it. */
  UT_ASSERT(scene3dDetailSamplesUsable(6, all) == 4);

  /* Each level's count on a card that cannot draw it: the most below. */
  Scene3dDetail level;
  scene3dDetailPreset(SCENE3D_PRESET_ULTRA, &level);
  UT_ASSERT(scene3dDetailSamplesUsable(level.samples, upTo4) == 4);
  UT_ASSERT(scene3dDetailSamplesUsable(level.samples, all) == 8);
  scene3dDetailPreset(SCENE3D_PRESET_LOW, &level);
  UT_ASSERT(scene3dDetailSamplesUsable(level.samples, only1) == 1);
  UT_ASSERT(scene3dDetailSamplesUsable(level.samples, all) == 2);
  scene3dDetailPreset(SCENE3D_PRESET_HIGH, &level);
  UT_ASSERT(scene3dDetailSamplesUsable(level.samples, gap) == 4);
  return 0;
}
