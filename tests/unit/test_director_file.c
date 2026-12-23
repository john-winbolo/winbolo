/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The director script WbvRender's "-script FILE" reads
 * (src/director/director_file.h): a whole file read, the defaults a short
 * one gets, each kind of line it refuses with the line's number, and the
 * pictures of a shot at rates that divide the recording's 50 entries a second
 * and at one that does not; and a 3d shot's own lines, its quality and its
 * camera, each camera line the director takes being one the 3D benchmark's
 * reader (bench3d_play.h) takes as well. Then the lines a trailer adds: text,
 * cards, images, the view as a window in the frame, fades, cross-fades, the
 * sequence and the video; the arithmetic behind them (where text goes, the
 * window at a moment, which pictures make each picture of the sequence) and
 * the pixel work (director_pixels.h).
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "director_file.h"
#include "director_pixels.h"
#include "director_cam3d.h"
#include "bench3d_play.h"
#include "overview_hud_layout.h"
#include "test_harness.h"

/* Parse text into a fresh director; the caller frees it. */
static LvDirector *udParse(const char *text, bool *ok, char *err, size_t errLen) {
  LvDirector *d = (LvDirector *)calloc(1, sizeof(LvDirector));
  if (d == NULL) {
    *ok = false;
    return NULL;
  }
  *ok = lvDirParse(text, strlen(text), d, err, errLen);
  return d;
}

int run_director_file_parse(void) {
  static const char text[] =
      "# the trailer's first two shots\r\n"
      "log  \"recordings/a game.wbv\"  \r\n"
      "out frames/{shot}/{frame}.png\n"
      "size 3840 2160\n"
      "backdrop #102030\n"
      "rate 25\n"
      "\n"
      "   # the shots' own values, until a shot says otherwise\n"
      "skin classic-bw\n"
      "zoom 4\n"
      "warmup 2.5\n"
      "shot bw 3.5 8.3\n"
      "shot colour 3.5 8.3\n"
      "  skin default\n"
      "  follow name Big Bob \n"
      "  zoom auto\n"
      "shot sky 30 31.01\n"
      "  view 3d\n"
      "  skin3d alien\n"
      "  follow 5\n"
      "  camera 30 look 114.5 143 90 top 2 0\n"
      "  camera 30.5 follow 3 chase 1\n";
  char err[512];
  bool ok;
  LvDirector *d = udParse(text, &ok, err, sizeof err);

  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT_MSG(strcmp(d->log, "recordings/a game.wbv") == 0, "log '%s'", d->log);
  UT_ASSERT(strcmp(d->out, "frames/{shot}/{frame}.png") == 0);
  UT_ASSERT(d->width == 3840 && d->height == 2160 && !d->fitExact);
  UT_ASSERT(d->backdrop[0] == 0x10 && d->backdrop[1] == 0x20 && d->backdrop[2] == 0x30);
  UT_ASSERT(d->rate == 25);
  UT_ASSERT(d->shotCount == 3);

  /* The values before the first shot are every shot's. */
  UT_ASSERT(strcmp(d->shots[0].name, "bw") == 0);
  UT_ASSERT(d->shots[0].fromMs == 3500 && d->shots[0].toMs == 8300);
  UT_ASSERT(strcmp(d->shots[0].skin, "classic-bw") == 0);
  UT_ASSERT(d->shots[0].zoom == 4 && d->shots[0].warmupMs == 2500);
  UT_ASSERT(d->shots[0].view == LV_DIR_VIEW_CLASSIC);
  UT_ASSERT(d->shots[0].followSlot == 0 && d->shots[0].followName[0] == '\0');
  UT_ASSERT(d->shots[0].line == 12);

  /* A shot's own lines change that shot only. */
  UT_ASSERT(strcmp(d->shots[1].skin, "default") == 0);
  UT_ASSERT_MSG(strcmp(d->shots[1].followName, "Big Bob") == 0, "follow '%s'",
                d->shots[1].followName);
  UT_ASSERT(d->shots[1].zoom == 0);
  UT_ASSERT(lvDirShotZoom(d, &d->shots[1]) == 6);   /* 3840 / 515 is 7, 2160 / 325 is 6 */
  UT_ASSERT(lvDirShotZoom(d, &d->shots[0]) == 4);

  /* Times go to the nearest 20 ms entry. */
  UT_ASSERT_MSG(d->shots[2].toMs == 31020, "to %u", (unsigned)d->shots[2].toMs);
  UT_ASSERT(d->shots[2].view == LV_DIR_VIEW_3D);
  UT_ASSERT(strcmp(d->shots[2].skin3d, "alien") == 0);
  UT_ASSERT(d->shots[2].followSlot == 5);
  UT_ASSERT(strcmp(d->shots[2].skin, "classic-bw") == 0);
  UT_ASSERT(d->shots[2].cameraCount == 2 && d->shots[2].cameraLine == 21);
  UT_ASSERT(strcmp(d->shots[2].camera[0], "camera 30 look 114.5 143 90 top 2 0") == 0);
  UT_ASSERT(strcmp(d->shots[2].camera[1], "camera 30.5 follow 3 chase 1") == 0);

  /* fit exact and backdrop as three numbers. */
  {
    static const char exact[] =
        "log a.wbv\nfit exact\nbackdrop 255 0 7\nshot one 0 1\n";
    LvDirector *e = udParse(exact, &ok, err, sizeof err);
    UT_ASSERT(e != NULL);
    UT_ASSERT_MSG(ok, "refused: %s", err);
    UT_ASSERT(e->fitExact);
    UT_ASSERT(e->backdrop[0] == 255 && e->backdrop[1] == 0 && e->backdrop[2] == 7);
    free(e);
  }
  free(d);
  return 0;
}

int run_director_file_defaults(void) {
  static const char text[] =
      "log benchmark.wbv\n"
      "out frames/{frame}.png\n"
      "shot fight 3.5 8.3";       /* no newline at the end */
  char err[512];
  bool ok;
  LvDirector *d = udParse(text, &ok, err, sizeof err);

  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->width == LV_DIR_DEFAULT_W && d->height == LV_DIR_DEFAULT_H);
  UT_ASSERT(!d->fitExact);
  UT_ASSERT(d->backdrop[0] == 0 && d->backdrop[1] == 0 && d->backdrop[2] == 0);
  UT_ASSERT(d->rate == LV_DIR_DEFAULT_RATE);
  UT_ASSERT(d->shotCount == 1);
  UT_ASSERT(d->shots[0].view == LV_DIR_VIEW_CLASSIC);
  UT_ASSERT(strcmp(d->shots[0].skin, LV_DIR_DEFAULT_SKIN) == 0);
  UT_ASSERT(d->shots[0].skin3d[0] == '\0');
  UT_ASSERT(d->shots[0].followSlot == 0 && d->shots[0].followName[0] == '\0');
  UT_ASSERT(d->shots[0].zoom == 0);
  UT_ASSERT(d->shots[0].warmupMs == LV_DIR_DEFAULT_WARMUP);
  /* 1920 x 1080 holds the view three times over. */
  UT_ASSERT(lvDirShotZoom(d, &d->shots[0]) == 3);
  free(d);

  /* With no out line the pictures go to frames/ beside the file, named by
     shot. */
  d = udParse("log x.wbv\nshot a 0 1\nshot b 1 2\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(strcmp(d->out, LV_DIR_DEFAULT_OUT) == 0);
  free(d);
  return 0;
}

/* One faulty file: refused, and the fault names the line wanted (0 for a
 * fault of the whole file) and has `words` in it. */
static int udRefused(const char *text, int line, const char *words) {
  char err[512];
  char want[32];
  bool ok;
  LvDirector *d = udParse(text, &ok, err, sizeof err);

  UT_ASSERT(d != NULL);
  free(d);
  UT_ASSERT_MSG(!ok, "accepted: %s", text);
  if (line > 0) {
    snprintf(want, sizeof want, "line %d: ", line);
    UT_ASSERT_MSG(strncmp(err, want, strlen(want)) == 0, "'%s' for '%s'", err, text);
  } else {
    UT_ASSERT_MSG(strncmp(err, "line ", 5) != 0, "'%s' for '%s'", err, text);
  }
  UT_ASSERT_MSG(strstr(err, words) != NULL, "'%s' has no '%s'", err, words);
  return 0;
}

int run_director_file_bad(void) {
  static const struct {
    const char *text;
    int         line;
    const char *words;
  } cases[] = {
    { "log a.wbv\nsideways 1\nshot a 0 1\n",           2, "unknown word" },
    { "log a.wbv\nshot a 0\n",                          2, "NAME FROM TO" },
    { "log a.wbv\nshot a 2 1\n",                        2, "TO must be after" },
    { "log a.wbv\nshot a 1 1\n",                        2, "TO must be after" },
    { "log a.wbv\nshot a -1 1\n",                       2, "seconds" },
    { "log a.wbv\nshot a 1,5 3\n",                      2, "seconds" },
    { "log a.wbv\nshot a.b 1 3\n",                      2, "name" },
    { "log a.wbv\nshot a 0 1\nshot a 1 2\n",            3, "already on line 2" },
    { "log a.wbv\nshot a 0 1\nsize 960 540\n",          3, "before the first shot" },
    { "log a.wbv\nshot a 0 1\nrate 25\n",               3, "before the first shot" },
    { "log a.wbv\nrate 0\nshot a 0 1\n",                2, "rate" },
    { "log a.wbv\nrate 241\nshot a 0 1\n",              2, "rate" },
    { "log a.wbv\nrate 2.5\nshot a 0 1\n",              2, "rate" },
    { "log a.wbv\nsize 1920\nshot a 0 1\n",             2, "size" },
    { "log a.wbv\nsize 0 10\nshot a 0 1\n",             2, "size" },
    { "log a.wbv\nfit stretch\nshot a 0 1\n",           2, "centre or exact" },
    { "log a.wbv\nbackdrop 1 2\nshot a 0 1\n",          2, "backdrop" },
    { "log a.wbv\nbackdrop 1 2 256\nshot a 0 1\n",      2, "backdrop" },
    { "log a.wbv\nbackdrop #12345g\nshot a 0 1\n",      2, "backdrop" },
    { "log a.wbv\nout x/{name}_{frame}.png\nshot a 0 1\n", 2, "{shot} and {frame}" },
    { "log a.wbv\nshot a 0 1\n  view top\n",            3, "unknown view" },
    { "log a.wbv\nshot a 0 1\n  zoom 9\n",              3, "zoom" },
    { "log a.wbv\nshot a 0 1\n  zoom 0\n",              3, "zoom" },
    { "log a.wbv\nshot a 0 1\n  follow 16\n",           3, "follow" },
    { "log a.wbv\nshot a 0 1\n  follow name\n",         3, "follow" },
    { "log a.wbv\nshot a 0 1\n  warmup 601\n",          3, "warmup" },
    { "log a.wbv\nshot a 0 1\n  skin\n",                3, "skin" },
    { "log a.wbv\ncamera 1 follow 0 chase 1\nshot a 0 1\n", 2, "belong to a shot" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 1 orbit 0 chase 1\n", 4, "camera takes" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 1 look 1 2 chase 1\n", 4, "look takes" },
    { "log a.wbv\nshot a 0 1\n camera 1 follow 0 chase 1\n", 3, "3d shot" },
    { "log a.wbv\nsize 1000 600\nshot a 0 1\n zoom 2\n", 3, "larger than size" },
    { "log a.wbv\na b c d e f g h i j k l m n o p q\nshot a 0 1\n", 2, "too many words" },
    /* Faults of the whole file. */
    { "shot a 0 1\n",                                   0, "log PATH" },
    { "log a.wbv\n# nothing else\n",                    0, "no shot" },
    { "log a.wbv\nout x/{shot}.png\nshot a 0 1\n",      0, "{frame}" },
    { "log a.wbv\nout x/{frame}.png\nshot a 0 1\nshot b 1 2\n", 0, "{shot}" },
    { "log a.wbv\nsize 500 300\nshot a 0 1\n",          0, "smaller than the classic view" },
  };
  size_t i;

  for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
    if (udRefused(cases[i].text, cases[i].line, cases[i].words) != 0) {
      UT_FAIL("case %d", (int)i);
    }
  }
  /* fit exact takes no notice of a size the view does not fit. */
  {
    char err[512];
    bool ok;
    LvDirector *d = udParse("log a.wbv\nsize 500 300\nfit exact\nshot a 0 1\n zoom 4\n",
                            &ok, err, sizeof err);
    UT_ASSERT(d != NULL);
    UT_ASSERT_MSG(ok, "refused: %s", err);
    UT_ASSERT(lvDirShotZoom(d, &d->shots[0]) == 4);
    free(d);
  }
  return 0;
}

int run_director_file_frames(void) {
  LvDirShot s;
  char path[64];
  int f;

  memset(&s, 0, sizeof s);
  s.fromMs = 3500;
  s.toMs = 8300;

  /* 50 a second: one a log entry. */
  UT_ASSERT(lvDirRateExact(50) && lvDirRateExact(25) && lvDirRateExact(10));
  UT_ASSERT(lvDirRateExact(1) && lvDirRateExact(2) && lvDirRateExact(5));
  UT_ASSERT(!lvDirRateExact(60) && !lvDirRateExact(24) && !lvDirRateExact(30));
  UT_ASSERT(lvDirFrameCount(&s, 50) == 240);
  for (f = 0; f < 240; f++) {
    UT_ASSERT(lvDirFrameEntry(f, 50) == (uint32_t)f);
  }
  /* 25 a second: every other entry. */
  UT_ASSERT(lvDirFrameCount(&s, 25) == 120);
  UT_ASSERT(lvDirFrameEntry(1, 25) == 2 && lvDirFrameEntry(119, 25) == 238);
  /* 60 a second: the nearest entry, so five pictures a second show an entry
     the picture before showed too, and every entry is shown. */
  UT_ASSERT(lvDirFrameCount(&s, 60) == 288);
  {
    int repeats = 0;
    uint32_t last = 0;
    for (f = 1; f < 60; f++) {
      uint32_t e = lvDirFrameEntry(f, 60);
      UT_ASSERT(e == last || e == last + 1);
      if (e == last) repeats++;
      last = e;
    }
    UT_ASSERT_MSG(repeats == 10, "%d repeats in a second", repeats);
    UT_ASSERT(lvDirFrameEntry(60, 60) == 50);
  }
  /* A span that is not a whole number of pictures ends on the picture
     before TO. */
  s.toMs = 3560;
  UT_ASSERT(lvDirFrameCount(&s, 25) == 2);
  UT_ASSERT(lvDirFrameCount(&s, 50) == 3);

  UT_ASSERT(lvDirFramePath("out/{shot}_{frame}.png", "bw", 7, path, sizeof path));
  UT_ASSERT_MSG(strcmp(path, "out/bw_00007.png") == 0, "'%s'", path);
  UT_ASSERT(lvDirFramePath("{shot}/{shot}-{frame}", "a", 123456, path, sizeof path));
  UT_ASSERT(strcmp(path, "a/a-123456") == 0);
  UT_ASSERT(!lvDirFramePath("{shot}_{frame}.png", "a", 1, path, 8));

  UT_ASSERT(lvDirFitZoom(2060, 1300) == 4);
  UT_ASSERT(lvDirFitZoom(2059, 1300) == 3);
  UT_ASSERT(lvDirFitZoom(514, 1000) == 0);
  UT_ASSERT(lvDirFitZoom(100000, 100000) == LV_DIR_ZOOM_MAX);
  return 0;
}

int run_director_file_3d(void) {
  static const char text[] =
      "log a.wbv\n"
      "size 400 300\n"
      "quality ultra\n"
      "shot one 3.5 8.3\n"
      "  view 3d\n"
      "shot two 9 11\n"
      "  view 3d\n"
      "  quality low\n"
      "  camera 9 follow name Turing chase 1.2 0\n"
      "  camera 9.5 follow name \"Big  Bob\" top 2\n"
      "  camera 10 follow 15 0.25 0.2 2.5\n"
      "  camera 10.5 look 0 256 -90 1 16\n";
  static const struct {
    const char *text;
    int         line;
    const char *words;
  } bad[] = {
    { "log a.wbv\nquality best\nshot a 0 1\n",                          2, "quality takes" },
    { "log a.wbv\nquality\nshot a 0 1\n",                               2, "quality takes" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera -1 follow 0 chase 1\n",  4, "TIME" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 1 follow 16 chase 1\n",  4, "0 to 15" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 1 follow name\n",        4, "needs a player's name" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 1 follow name \"Big Bob chase 1\n", 4, "closing" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 1 follow 0 sideways 1\n", 4, "TILT" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 1 follow 0 1.5 1\n",     4, "TILT" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 1 follow 0 chase 0.1\n", 4, "ZOOM" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 1 follow 0 chase 17\n",  4, "ZOOM" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 1 follow 0 chase 1 -1\n", 4, "GLIDE" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 1 follow 0 chase\n",     4, "TILT ZOOM" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 1 follow 0 chase 1 1 1\n", 4, "TILT ZOOM" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 1 look 257 2 0 chase 1\n", 4, "0 to 256" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 1 look 1 -2 0 chase 1\n",  4, "0 to 256" },
    /* A file of 3d shots alone may be smaller than the classic view; one
       with a classic shot may not. */
    { "log a.wbv\nsize 400 300\nshot a 0 1\n view 3d\nshot b 1 2\n",   0, "smaller than the classic view" },
  };
  char err[512];
  bool ok;
  size_t i;
  int k;
  LvDirector *d = udParse(text, &ok, err, sizeof err);

  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->shotCount == 2);
  UT_ASSERT(d->shots[0].view == LV_DIR_VIEW_3D && d->shots[0].cameraCount == 0);
  UT_ASSERT(d->shots[0].quality == LV_DIR_QUALITY_ULTRA);
  UT_ASSERT(d->shots[1].quality == LV_DIR_QUALITY_LOW);
  UT_ASSERT(d->shots[1].cameraCount == 4 && d->shots[1].cameraLine == 9);
  /* A player followed by name is kept beside the line, whose slot is 0. */
  UT_ASSERT_MSG(strcmp(d->shots[1].camera[0], "camera 9 follow 0 chase 1.2 0") == 0,
                "'%s'", d->shots[1].camera[0]);
  UT_ASSERT(strcmp(d->shots[1].cameraName[0], "Turing") == 0);
  UT_ASSERT_MSG(strcmp(d->shots[1].camera[1], "camera 9.5 follow 0 top 2") == 0,
                "'%s'", d->shots[1].camera[1]);
  UT_ASSERT_MSG(strcmp(d->shots[1].cameraName[1], "Big Bob") == 0, "'%s'",
                d->shots[1].cameraName[1]);
  UT_ASSERT(strcmp(d->shots[1].camera[2], "camera 10 follow 15 0.25 0.2 2.5") == 0);
  UT_ASSERT(d->shots[1].cameraName[2][0] == '\0');
  UT_ASSERT(strcmp(d->shots[1].camera[3], "camera 10.5 look 0 256 -90 1 16") == 0);
  /* Every line the director takes, the benchmark's reader takes whole. */
  for (k = 0; k < d->shots[1].cameraCount; k++) {
    Bench3dPlay play;
    int badLine = -1;
    const char *line = d->shots[1].camera[k];
    UT_ASSERT_MSG(bench3dPlayParse(line, strlen(line), &play, &badLine) == 0,
                  "the benchmark refuses '%s'", line);
    UT_ASSERT(play.keyCount == 1);
  }
  free(d);

  /* With no quality line a shot is drawn at high. */
  d = udParse("log a.wbv\nshot a 0 1\n view 3d\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->shots[0].quality == LV_DIR_DEFAULT_QUALITY &&
            LV_DIR_DEFAULT_QUALITY == LV_DIR_QUALITY_HIGH);
  free(d);

  for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    if (udRefused(bad[i].text, bad[i].line, bad[i].words) != 0) {
      UT_FAIL("case %d", (int)i);
    }
  }
  /* A TIME written with 300 digits, longer than a camera line is kept, is
     refused before the player's number is put after it. */
  {
    static char longTime[512];
    size_t at = (size_t)snprintf(longTime, sizeof longTime,
                                 "log a.wbv\nshot a 0 1\n view 3d\n camera ");
    for (k = 0; k < 299; k++) longTime[at++] = '0';
    snprintf(longTime + at, sizeof longTime - at, "1 follow 3 chase 1\n");
    if (udRefused(longTime, 4, "camera line too long") != 0) {
      UT_FAIL("a camera line with a 300 digit TIME");
    }
  }

  UT_ASSERT(lvDirQualitySamples(LV_DIR_QUALITY_LOW) == 2);
  UT_ASSERT(lvDirQualitySamples(LV_DIR_QUALITY_MEDIUM) == 4);
  UT_ASSERT(lvDirQualitySamples(LV_DIR_QUALITY_HIGH) == 4);
  UT_ASSERT(lvDirQualitySamples(LV_DIR_QUALITY_ULTRA) == 8);
  /* A 3d shot's pictures at 60 a second are each 1/60 s after the last. */
  UT_ASSERT(lvDirFrameMicros(0, 60) == 0);
  UT_ASSERT(lvDirFrameMicros(1, 60) == 16666);
  UT_ASSERT(lvDirFrameMicros(3, 60) == 50000);
  UT_ASSERT(lvDirFrameMicros(60, 60) == 1000000);
  UT_ASSERT(lvDirFrameMicros(7, 50) == 140000);
  return 0;
}

/* A float close enough to the value wanted. */
static bool udNear(double got, double want) {
  return got > want - 1e-4 && got < want + 1e-4;
}

int run_director_file_map(void) {
  static const char text[] =
      "log a.wbv\n"
      "size 400 300\n"                 /* a map shot needs no room for the classic view */
      "mapground simple\n"
      "shot island 3.5 8.3\n"
      "  view map\n"
      "  mapcam 6 land\n"
      "  mapcam 3.5 follow 0 4 0\n"
      "  mapcam 4 follow name \"Big  Bob\" 2.5\n"
      "  mapcam 5 look 114.5 256 0.1 2\n"
      "  mapcam 6 follow name Turing 16 0.5\n"
      "  mapcam 7 land 3\n"
      "shot plain 9 10\n"
      "  view map\n"
      "  mapground full\n";
  static const struct {
    const char *text;
    int         line;
    const char *words;
  } bad[] = {
    { "log a.wbv\nmapcam 1 land\nshot a 0 1\n",                     2, "belong to a shot" },
    { "log a.wbv\nshot a 0 1\n mapcam 1 land\n",                    3, "map shot" },
    { "log a.wbv\nshot a 0 1\n view 3d\n mapcam 1 land\n",          4, "map shot" },
    { "log a.wbv\nshot a 0 1\n view 3d\n mapcam 1 look 2 2 1\n",    4, "classic shot" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam -1 land\n",        4, "TIME" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam 1 orbit 0 1\n",    4, "mapcam takes" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam 1 follow 16 1\n",  4, "0 to 15" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam 1 follow name\n",  4, "needs a player's name" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam 1 follow name \"Big Bob 1\n", 4, "closing" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam 1 follow 0\n",     4, "ZOOM [GLIDE]" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam 1 follow 0 1 1 1\n", 4, "ZOOM [GLIDE]" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam 1 follow 0 0.05\n", 4, "ZOOM is a number" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam 1 follow 0 17\n",  4, "ZOOM is a number" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam 1 follow 0 far\n", 4, "ZOOM is a number" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam 1 look 257 2 1\n", 4, "0 to 256" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam 1 look 2 -1 1\n",  4, "0 to 256" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam 1 look 2\n",       4, "0 to 256" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam 1 land 2 3\n",     4, "only [GLIDE]" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam 1 land -2\n",      4, "GLIDE" },
    { "log a.wbv\nshot a 0 1\n view map\n mapcam 1 follow 0 1 x\n", 4, "GLIDE" },
    { "log a.wbv\nshot a 0 1\n mapground flat\n",                   3, "full or simple" },
    { "log a.wbv\nmapground\nshot a 0 1\n",                         2, "full or simple" },
    /* A classic shot still needs room for its view. */
    { "log a.wbv\nsize 400 300\nshot a 0 1\n view map\nshot b 1 2\n", 0, "smaller than the classic view" },
  };
  char err[512];
  bool ok;
  size_t i;
  int from, to;
  float share;
  LvDirector *d = udParse(text, &ok, err, sizeof err);
  const LvDirShot *s;

  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->shotCount == 2);
  s = &d->shots[0];
  UT_ASSERT(s->view == LV_DIR_VIEW_MAP && !lvDirShotHas3d(s));
  UT_ASSERT(s->ground == LV_DIR_GROUND_SIMPLE);
  UT_ASSERT(d->shots[1].ground == LV_DIR_GROUND_FULL);
  UT_ASSERT(d->defaults.ground == LV_DIR_GROUND_SIMPLE);
  UT_ASSERT(s->mapCamCount == 6 && s->mapCamLine == 6);
  /* In order of time; a line at the same time as one before goes after it. */
  UT_ASSERT(udNear(s->mapCam[0].t, 3.5) && s->mapCam[0].kind == LV_DIR_MAPCAM_FOLLOW);
  UT_ASSERT(s->mapCam[0].slot == 0 && s->mapCam[0].name[0] == '\0');
  UT_ASSERT(udNear(s->mapCam[0].zoom, 4.0) && udNear(s->mapCam[0].glide, 0.0));
  UT_ASSERT_MSG(strcmp(s->mapCam[1].name, "Big Bob") == 0, "'%s'", s->mapCam[1].name);
  UT_ASSERT(udNear(s->mapCam[1].zoom, 2.5) && udNear(s->mapCam[1].glide, 1.0));
  UT_ASSERT(s->mapCam[2].kind == LV_DIR_MAPCAM_LOOK);
  UT_ASSERT(udNear(s->mapCam[2].x, 114.5) && udNear(s->mapCam[2].y, 256.0));
  UT_ASSERT(udNear(s->mapCam[2].zoom, 0.1) && udNear(s->mapCam[2].glide, 2.0));
  UT_ASSERT(s->mapCam[3].kind == LV_DIR_MAPCAM_LAND && udNear(s->mapCam[3].t, 6.0));
  UT_ASSERT(udNear(s->mapCam[3].glide, 1.0) && s->mapCam[3].zoom == 0.0f);
  UT_ASSERT(strcmp(s->mapCam[4].name, "Turing") == 0 && udNear(s->mapCam[4].zoom, 16.0));
  UT_ASSERT(s->mapCam[5].kind == LV_DIR_MAPCAM_LAND && udNear(s->mapCam[5].glide, 3.0));

  /* The lines in force at a time. */
  lvDirMapCamAt(&d->shots[1], 9.5, &from, &to, &share);
  UT_ASSERT(from == -1 && to == -1 && share == 1.0f);
  lvDirMapCamAt(s, 1.0, &from, &to, &share);         /* before the first: the first */
  UT_ASSERT(from == 0 && to == 0 && share == 1.0f);
  lvDirMapCamAt(s, 3.5, &from, &to, &share);
  UT_ASSERT(from == 0 && to == 0 && share == 1.0f);
  lvDirMapCamAt(s, 4.5, &from, &to, &share);         /* half way: eased, still a half */
  UT_ASSERT(from == 0 && to == 1 && udNear(share, 0.5));
  lvDirMapCamAt(s, 4.25, &from, &to, &share);        /* a quarter in: eased to 0.15625 */
  UT_ASSERT(from == 0 && to == 1 && udNear(share, 0.15625));
  lvDirMapCamAt(s, 5.5, &from, &to, &share);
  UT_ASSERT(from == 1 && to == 2 && udNear(share, 0.25 * 0.25 * (3.0 - 0.5)));
  lvDirMapCamAt(s, 6.0, &from, &to, &share);         /* two lines at 6: the later one */
  UT_ASSERT(from == 3 && to == 4 && udNear(share, 0.0));
  lvDirMapCamAt(s, 100.0, &from, &to, &share);
  UT_ASSERT(from == 4 && to == 5 && share == 1.0f);

  /* The zoom goes by the same share each step, and the middle so that one
     point stays still. */
  UT_ASSERT(udNear(lvDirMapZoomBlend(4.0f, 0.5f, 0.0f), 4.0));
  UT_ASSERT(udNear(lvDirMapZoomBlend(4.0f, 0.5f, 1.0f), 0.5));
  UT_ASSERT(udNear(lvDirMapZoomBlend(4.0f, 1.0f, 0.5f), 2.0));
  UT_ASSERT(udNear(lvDirMapZoomBlend(2.0f, 2.0f, 0.3f), 2.0));
  UT_ASSERT(udNear(lvDirMapCentreShare(4.0f, 1.0f, 0.5f), 1.0 / 3.0));
  UT_ASSERT(udNear(lvDirMapCentreShare(1.0f, 4.0f, 0.5f), 2.0 / 3.0));
  UT_ASSERT(udNear(lvDirMapCentreShare(2.0f, 2.0f, 0.3f), 0.3));
  UT_ASSERT(udNear(lvDirMapCentreShare(4.0f, 1.0f, 0.0f), 0.0));
  UT_ASSERT(udNear(lvDirMapCentreShare(4.0f, 1.0f, 1.0f), 1.0));
  {
    /* The point still in the picture: where the two framings agree. With the
       middles 0 and 30 and zooms 4 and 1 it is -10, as (-10 - 0) * 4 =
       (-10 - 30) * 1, so at every share (-10 - middle) * zoom is -40. */
    float k;
    for (k = 0.0f; k <= 1.0f; k += 0.125f) {
      float z = lvDirMapZoomBlend(4.0f, 1.0f, k);
      float c = 30.0f * lvDirMapCentreShare(4.0f, 1.0f, k);
      UT_ASSERT_MSG(udNear((-10.0f - c) * z, -40.0), "share %g: %g", k,
                    (double)((-10.0f - c) * z));
    }
  }
  /* The land in a picture with half a square spare round it. */
  UT_ASSERT(udNear(lvDirMapFitZoom(960, 540, 100, 60), 540.0 / (61.0 * 16.0)));
  UT_ASSERT(udNear(lvDirMapFitZoom(960, 540, 200, 20), 960.0 / (201.0 * 16.0)));
  free(d);

  /* A classic shot takes follow and look lines for its view's place. */
  d = udParse("log a.wbv\nshot a 0 4\n mapcam 0 look 115.5 109.5 1\n"
              " mapcam 2 follow 3 1 1.5\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  s = &d->shots[0];
  UT_ASSERT(s->view == LV_DIR_VIEW_CLASSIC && s->mapCamCount == 2);
  UT_ASSERT(s->mapCam[0].kind == LV_DIR_MAPCAM_LOOK && udNear(s->mapCam[0].x, 115.5));
  UT_ASSERT(s->mapCam[1].kind == LV_DIR_MAPCAM_FOLLOW && s->mapCam[1].slot == 3);
  UT_ASSERT(udNear(s->mapCam[1].glide, 1.5));
  free(d);

  for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    if (udRefused(bad[i].text, bad[i].line, bad[i].words) != 0) {
      UT_FAIL("case %d", (int)i);
    }
  }
  {
    /* At most LV_DIR_MAPCAMS_MAX mapcam lines. */
    char many[4096];
    size_t n = (size_t)snprintf(many, sizeof many, "log a.wbv\nshot a 0 99\n view map\n");
    int k;
    for (k = 0; k <= LV_DIR_MAPCAMS_MAX; k++) {
      n += (size_t)snprintf(many + n, sizeof many - n, " mapcam %d land\n", k);
    }
    if (udRefused(many, 4 + LV_DIR_MAPCAMS_MAX, "at most 32 mapcam") != 0) {
      UT_FAIL("too many mapcam lines");
    }
  }
  return 0;
}

int run_director_file_change(void) {
  static const char text[] =
      "log a.wbv\n"
      "size 960 540\n"
      "warmup 2\n"
      "shot open 10 30\n"
      "  view map\n"
      "  mapcam 10 follow 0 4 0\n"
      "  change 15 3d 2\n"
      "  camera 15 look 130.5 128.5 0 top 2.38 0\n"
      "  change 20 map 0\n"
      "  change 25 3d\n"
      "shot back 40 45\n"
      "  view 3d\n"
      "  change 41 map\n"
      "  mapcam 40 land\n"
      "shot sky 50 51\n"
      "  view 3d\n"
      "shot flat 50 51\n"
      "  view map\n";
  static const struct {
    const char *text;
    int         line;
    const char *words;
  } bad[] = {
    { "log a.wbv\nchange 1 3d\nshot a 0 2\n",                         2, "belong to a shot" },
    { "log a.wbv\nshot a 0 2\n change 1 3d\n",                        3, "map or 3d shot" },
    { "log a.wbv\nshot a 0 2\n view map\n change 1 map\n",            4, "map view already" },
    { "log a.wbv\nshot a 0 2\n view 3d\n change 1 3d\n",              4, "3d view already" },
    { "log a.wbv\nshot a 0 2\n view map\n change 1 3d\n change 1.2 3d\n", 5, "3d view already" },
    { "log a.wbv\nshot a 0 2\n view map\n change 1 top\n",            4, "3d or map" },
    { "log a.wbv\nshot a 0 2\n view map\n change 1\n",                4, "change takes TIME" },
    { "log a.wbv\nshot a 0 2\n view map\n change x 3d\n",             4, "change takes TIME" },
    { "log a.wbv\nshot a 0 2\n view map\n change 1 3d 1 2\n",         4, "change takes TIME" },
    { "log a.wbv\nshot a 0 2\n view map\n change 1 3d 61\n",          4, "SECONDS" },
    { "log a.wbv\nshot a 0 2\n view map\n change 1 3d -1\n",          4, "SECONDS" },
    { "log a.wbv\nshot a 1 2\n view map\n change 0.5 3d\n",           4, "between the shot's FROM and TO" },
    { "log a.wbv\nshot a 1 2\n view map\n change 2 3d\n",             4, "between the shot's FROM and TO" },
    { "log a.wbv\nshot a 0 9\n view map\n change 1 3d 2\n change 2.5 map\n", 5, "has ended" },
    { "log a.wbv\nshot a 0 9\n view map\n change 3 3d\n change 1 map\n", 5, "has ended" },
    /* Camera lines need a 3d shot or a change; mapcam lines a map shot or a
       change. */
    { "log a.wbv\nshot a 0 2\n view map\n camera 1 follow 0 chase 1\n", 4, "3d shot" },
    { "log a.wbv\nshot a 0 2\n view 3d\n mapcam 1 land\n",            4, "map shot" },
  };
  char err[512];
  bool ok;
  size_t i;
  LvDirector *d = udParse(text, &ok, err, sizeof err);
  const LvDirShot *s;

  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->shotCount == 4);
  s = &d->shots[0];
  UT_ASSERT(lvDirShotHas3d(s) && s->changeCount == 3);
  UT_ASSERT(s->cameraCount == 1 && s->mapCamCount == 1);
  UT_ASSERT(s->change[0].to == LV_DIR_VIEW_3D && udNear(s->change[0].t, 15.0));
  UT_ASSERT(udNear(s->change[0].seconds, 2.0) && s->change[0].line == 7);
  UT_ASSERT(s->change[1].to == LV_DIR_VIEW_MAP && udNear(s->change[1].seconds, 0.0));
  /* With no SECONDS, the viewer's own change. */
  UT_ASSERT(udNear(s->change[2].seconds, 0.55));

  /* Where the shot is, from the map (1) to the 3D view (0). */
  UT_ASSERT(udNear(lvDirChangePlace(s, 10.0), 1.0));
  UT_ASSERT(udNear(lvDirChangePlace(s, 15.0), 1.0));
  UT_ASSERT(udNear(lvDirChangePlace(s, 15.5), 0.75));
  UT_ASSERT(udNear(lvDirChangePlace(s, 16.0), 0.5));
  UT_ASSERT(udNear(lvDirChangePlace(s, 17.0), 0.0));
  UT_ASSERT(udNear(lvDirChangePlace(s, 19.99), 0.0));
  UT_ASSERT(udNear(lvDirChangePlace(s, 20.0), 1.0));     /* a cut */
  UT_ASSERT(udNear(lvDirChangePlace(s, 25.275), 0.5));
  UT_ASSERT(udNear(lvDirChangePlace(s, 29.0), 0.0));
  UT_ASSERT(udNear(lvDirChangePlace(&d->shots[1], 40.0), 0.0));
  UT_ASSERT(udNear(lvDirChangePlace(&d->shots[1], 41.275), 0.5));
  UT_ASSERT(udNear(lvDirChangePlace(&d->shots[1], 44.0), 1.0));
  UT_ASSERT(udNear(lvDirChangePlace(&d->shots[3], 50.5), 1.0));

  /* The 3D view is drawn from the warm-up before the first change to it, or
     from the shot's own warm-up. */
  UT_ASSERT(udNear(lvDir3dFrom(s), 13.0));
  UT_ASSERT(udNear(lvDir3dFrom(&d->shots[1]), 38.0));
  UT_ASSERT(udNear(lvDir3dFrom(&d->shots[2]), 48.0));
  UT_ASSERT(lvDir3dFrom(&d->shots[3]) > 51.0 && !lvDirShotHas3d(&d->shots[3]));
  free(d);
  d = udParse("log a.wbv\nshot a 1 9\n view map\n change 1.5 3d\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(udNear(lvDir3dFrom(&d->shots[0]), 0.0));     /* not before the recording */
  free(d);

  for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    if (udRefused(bad[i].text, bad[i].line, bad[i].words) != 0) {
      UT_FAIL("case %d", (int)i);
    }
  }
  {
    /* At most LV_DIR_CHANGES_MAX changes. */
    char many[2048];
    size_t n = (size_t)snprintf(many, sizeof many, "log a.wbv\nshot a 0 99\n view map\n");
    int k;
    for (k = 0; k <= LV_DIR_CHANGES_MAX; k++) {
      n += (size_t)snprintf(many + n, sizeof many - n, " change %d %s\n", k + 1,
                            (k % 2 == 0) ? "3d" : "map");
    }
    if (udRefused(many, 4 + LV_DIR_CHANGES_MAX, "at most 8 changes") != 0) {
      UT_FAIL("too many changes");
    }
  }
  return 0;
}

/* ------------------------------------------------------------------ */
/* Text                                                               */
/* ------------------------------------------------------------------ */

int run_director_file_text(void) {
  static const char text[] =
      "log a.wbv\n"
      "size 1920 1080\n"
      "textstyle colour #ffeedd\n"
      "textstyle size 0.08\n"
      "textstyle outline 0\n"
      "shot a 10 20\n"
      "  text 11 12.5 \"Hello\"\n"
      "  text +0.5 end \"Two \\\"lines\\\"\\nand a \\\\\" lower-left size 0.05 fade 0\n"
      "  text +1 +2 \"Ünïcödé — ok\" at 0.25 0.75 align right colour #102030\n"
      "  text 9 10.5 Word top\n"
      "  textstyle band on\n"
      "  textstyle bandopacity 0.25\n"
      "  textstyle font \"fonts/My Font.ttf\"\n"
      "  textstyle bold off\n"
      "shot b 30 31\n"
      "  text 30 31 \"x\" lower-right\n";
  static const struct {
    const char *text;
    int         line;
    const char *words;
  } bad[] = {
    { "log a.wbv\ntext 1 2 \"x\"\nshot a 0 3\n",                 2, "belong to a shot" },
    { "log a.wbv\nshot a 0 3\n text 1\n",                          3, "FROM TO" },
    { "log a.wbv\nshot a 0 3\n text 2 1 \"x\"\n",                  3, "after its FROM" },
    { "log a.wbv\nshot a 0 3\n text 1 1 \"x\"\n",                  3, "after its FROM" },
    { "log a.wbv\nshot a 0 3\n text 5 6 \"x\"\n",                  3, "outside the shot" },
    { "log a.wbv\nshot a 10 13\n text 1 2 \"x\"\n",                3, "outside the shot" },
    { "log a.wbv\nshot a 0 3\n text +-1 2 \"x\"\n",                3, "FROM TO" },
    { "log a.wbv\nshot a 0 3\n text end 2 \"x\"\n",                3, "FROM TO" },
    { "log a.wbv\nshot a 0 3\n text 1 2 \"x\n",                    3, "no closing" },
    { "log a.wbv\nshot a 0 3\n text 1 2 \"x\"y\n",                 3, "closing" },
    { "log a.wbv\nshot a 0 3\n text 1 2 \"\"\n",                   3, "1 to 511 bytes" },
    { "log a.wbv\nshot a 0 3\n text 1 2 \"x\" middle\n",           3, "does not take \"middle\"" },
    { "log a.wbv\nshot a 0 3\n text 1 2 \"x\" at 0.5\n",           3, "at takes" },
    { "log a.wbv\nshot a 0 3\n text 1 2 \"x\" at 1.5 0.5\n",       3, "at takes" },
    { "log a.wbv\nshot a 0 3\n text 1 2 \"x\" align up\n",         3, "align takes" },
    { "log a.wbv\nshot a 0 3\n text 1 2 \"x\" size 0.6\n",         3, "size is" },
    { "log a.wbv\nshot a 0 3\n text 1 2 \"x\" size 0\n",           3, "size is" },
    { "log a.wbv\nshot a 0 3\n text 1 2 \"x\" colour red\n",       3, "#RRGGBB" },
    { "log a.wbv\nshot a 0 3\n text 1 2 \"x\" fade -1\n",          3, "fade is" },
    { "log a.wbv\ntextstyle\nshot a 0 3\n",                        2, "textstyle takes" },
    { "log a.wbv\ntextstyle shine on\nshot a 0 3\n",               2, "textstyle takes" },
    { "log a.wbv\ntextstyle size 0.9\nshot a 0 3\n",               2, "textstyle size" },
    { "log a.wbv\ntextstyle outline 0.5\nshot a 0 3\n",            2, "textstyle outline" },
    { "log a.wbv\ntextstyle outlineopacity 2\nshot a 0 3\n",       2, "outlineopacity" },
    { "log a.wbv\ntextstyle colour 1 2\nshot a 0 3\n",             2, "textstyle colour" },
    { "log a.wbv\ntextstyle bold yes\nshot a 0 3\n",               2, "on or off" },
    { "log a.wbv\ntextstyle font\nshot a 0 3\n",                   2, "textstyle takes" },
  };
  char err[512];
  bool ok;
  size_t i;
  LvDirector *d = udParse(text, &ok, err, sizeof err);
  const LvDirShot *s;
  LvDirText t;
  int left, top, align;

  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  s = &d->shots[0];
  UT_ASSERT(s->textCount == 4);
  /* Plain times are the recording's, +N from the shot's start, end its end. */
  UT_ASSERT(udNear(s->text[0].from, 1.0) && udNear(s->text[0].to, 2.5));
  UT_ASSERT(udNear(s->text[1].from, 0.5) && udNear(s->text[1].to, 10.0));
  UT_ASSERT(udNear(s->text[2].from, 1.0) && udNear(s->text[2].to, 2.0));
  UT_ASSERT(udNear(s->text[3].from, -1.0) && udNear(s->text[3].to, 0.5));
  /* Quotes, line breaks and escapes; one unquoted word; UTF-8 kept as it is. */
  UT_ASSERT(strcmp(s->text[0].words, "Hello") == 0);
  UT_ASSERT_MSG(strcmp(s->text[1].words, "Two \"lines\"\nand a \\") == 0, "'%s'",
                s->text[1].words);
  UT_ASSERT(strcmp(s->text[2].words, "\xc3\x9cn\xc3\xaf" "c\xc3\xb6" "d\xc3\xa9 \xe2\x80\x94 ok") == 0);
  UT_ASSERT(strcmp(s->text[3].words, "Word") == 0);
  /* Options, and the style's defaults where none is given. */
  UT_ASSERT(s->text[0].place == LV_DIR_PLACE_CENTRE && s->text[0].align == LV_DIR_ALIGN_PLACE);
  UT_ASSERT(s->text[0].size == 0.0f && s->text[0].fade < 0.0f && !s->text[0].hasColour);
  UT_ASSERT(s->text[1].place == LV_DIR_PLACE_LOWER_LEFT);
  UT_ASSERT(udNear(s->text[1].size, 0.05) && s->text[1].fade == 0.0f);
  UT_ASSERT(s->text[2].place == LV_DIR_PLACE_AT && udNear(s->text[2].x, 0.25) &&
            udNear(s->text[2].y, 0.75) && s->text[2].align == LV_DIR_ALIGN_RIGHT);
  UT_ASSERT(s->text[2].hasColour && s->text[2].colour[0] == 0x10 &&
            s->text[2].colour[2] == 0x30);
  UT_ASSERT(s->text[3].place == LV_DIR_PLACE_TOP && s->text[0].line == 7);
  /* textstyle before the first shot is every shot's; after a shot line, that
     shot's. */
  UT_ASSERT(s->style.colour[0] == 0xff && s->style.colour[2] == 0xdd);
  UT_ASSERT(udNear(s->style.size, 0.08) && s->style.outline == 0.0f);
  UT_ASSERT(s->style.band && udNear(s->style.bandOpacity, 0.25) && !s->style.bold);
  UT_ASSERT(strcmp(s->style.font, "fonts/My Font.ttf") == 0);
  UT_ASSERT(!d->shots[1].style.band && d->shots[1].style.bold);
  UT_ASSERT(udNear(d->shots[1].style.size, 0.08) && d->shots[1].style.font[0] == '\0');
  free(d);

  /* The defaults: white, 0.06 of the height, 0.3 s fades, a soft dark edge. */
  d = udParse("log a.wbv\nshot a 0 1\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL && ok);
  s = &d->shots[0];
  UT_ASSERT(s->style.colour[0] == 255 && s->style.colour[1] == 255 && s->style.colour[2] == 255);
  UT_ASSERT(udNear(s->style.size, 0.06) && udNear(s->style.fade, 0.3) && s->style.bold);
  UT_ASSERT(udNear(s->style.outline, 0.07) && udNear(s->style.soft, 0.05));
  UT_ASSERT(udNear(s->style.outlineOpacity, 0.75) && !s->style.band);
  UT_ASSERT(s->textCount == 0 && !lvDirShotDressed(s));
  free(d);

  /* A text's opacity: 0 before FROM and from TO, rising and falling over
     its fade, 1 between. */
  memset(&t, 0, sizeof t);
  t.from = 1.0;
  t.to = 3.0;
  UT_ASSERT(lvDirTextAlpha(&t, 0.99, 0.5f) == 0.0f);
  UT_ASSERT(lvDirTextAlpha(&t, 1.0, 0.5f) == 0.0f);
  UT_ASSERT(udNear(lvDirTextAlpha(&t, 1.25, 0.5f), 0.5));
  UT_ASSERT(udNear(lvDirTextAlpha(&t, 2.0, 0.5f), 1.0));
  UT_ASSERT(udNear(lvDirTextAlpha(&t, 2.9, 0.5f), 0.2));
  UT_ASSERT(lvDirTextAlpha(&t, 3.0, 0.5f) == 0.0f);
  UT_ASSERT(lvDirTextAlpha(&t, 1.0, 0.0f) == 1.0f);         /* no fade */
  UT_ASSERT(udNear(lvDirTextAlpha(&t, 2.0, 4.0f), 0.25));   /* a fade longer than half */

  /* Where a block goes, in a 1920 x 1080 picture. */
  t.align = LV_DIR_ALIGN_PLACE;
  t.place = LV_DIR_PLACE_CENTRE;
  lvDirTextPlace(&t, 1920, 1080, 400, 100, &left, &top, &align);
  UT_ASSERT(left == 760 && top == 490 && align == LV_DIR_ALIGN_CENTRE);
  t.place = LV_DIR_PLACE_TOP;
  lvDirTextPlace(&t, 1920, 1080, 400, 100, &left, &top, &align);
  UT_ASSERT_MSG(left == 760 && top == 76, "%d %d", left, top);          /* 0.07 * 1080 */
  t.place = LV_DIR_PLACE_BOTTOM;
  lvDirTextPlace(&t, 1920, 1080, 400, 100, &left, &top, &align);
  UT_ASSERT_MSG(top == 904, "%d", top);                                  /* 1004 - 100 */
  t.place = LV_DIR_PLACE_LOWER_LEFT;
  lvDirTextPlace(&t, 1920, 1080, 400, 100, &left, &top, &align);
  UT_ASSERT_MSG(left == 115 && top == 814 && align == LV_DIR_ALIGN_LEFT, "%d %d", left, top);
  t.place = LV_DIR_PLACE_LOWER_RIGHT;
  lvDirTextPlace(&t, 1920, 1080, 400, 100, &left, &top, &align);
  UT_ASSERT_MSG(left == 1405 && top == 814 && align == LV_DIR_ALIGN_RIGHT, "%d", left);
  t.place = LV_DIR_PLACE_LOWER_CENTRE;
  lvDirTextPlace(&t, 1920, 1080, 400, 100, &left, &top, &align);
  UT_ASSERT(left == 760 && top == 814);
  t.place = LV_DIR_PLACE_TOP_RIGHT;
  lvDirTextPlace(&t, 1920, 1080, 400, 100, &left, &top, &align);
  UT_ASSERT(left == 1405 && top == 76 && align == LV_DIR_ALIGN_RIGHT);
  t.place = LV_DIR_PLACE_TOP_LEFT;
  lvDirTextPlace(&t, 1920, 1080, 400, 100, &left, &top, &align);
  UT_ASSERT(left == 115 && top == 76 && align == LV_DIR_ALIGN_LEFT);
  /* The same file at 960 x 540: everything half. */
  t.place = LV_DIR_PLACE_LOWER_LEFT;
  lvDirTextPlace(&t, 960, 540, 200, 50, &left, &top, &align);
  UT_ASSERT_MSG(left == 58 && top == 407, "%d %d", left, top);
  /* at X Y: the block's middle there; align moves which side is there. */
  t.place = LV_DIR_PLACE_AT;
  t.x = 0.25f;
  t.y = 0.75f;
  lvDirTextPlace(&t, 1920, 1080, 400, 100, &left, &top, &align);
  UT_ASSERT(left == 280 && top == 760 && align == LV_DIR_ALIGN_CENTRE);
  t.align = LV_DIR_ALIGN_RIGHT;
  lvDirTextPlace(&t, 1920, 1080, 400, 100, &left, &top, &align);
  UT_ASSERT(left == 80 && align == LV_DIR_ALIGN_RIGHT);
  t.align = LV_DIR_ALIGN_LEFT;
  lvDirTextPlace(&t, 1920, 1080, 400, 100, &left, &top, &align);
  UT_ASSERT(left == 480 && align == LV_DIR_ALIGN_LEFT);
  /* Kept inside the picture; in the middle when wider than it. */
  t.x = 0.0f;
  t.y = 1.0f;
  t.align = LV_DIR_ALIGN_PLACE;
  lvDirTextPlace(&t, 1920, 1080, 400, 100, &left, &top, &align);
  UT_ASSERT(left == 0 && top == 980);
  lvDirTextPlace(&t, 1920, 1080, 2000, 100, &left, &top, &align);
  UT_ASSERT(left == -40);

  for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    if (udRefused(bad[i].text, bad[i].line, bad[i].words) != 0) {
      UT_FAIL("case %d", (int)i);
    }
  }
  {
    /* At most LV_DIR_TEXTS_MAX text lines a shot. */
    char many[4096];
    size_t n = (size_t)snprintf(many, sizeof many, "log a.wbv\nshot a 0 99\n");
    int k;
    for (k = 0; k <= LV_DIR_TEXTS_MAX; k++) {
      n += (size_t)snprintf(many + n, sizeof many - n, " text %d %d \"t\"\n", k, k + 1);
    }
    if (udRefused(many, 3 + LV_DIR_TEXTS_MAX, "at most 16 text lines") != 0) {
      UT_FAIL("too many texts");
    }
  }
  /* A text with more than the 16 words other lines are split into. */
  d = udParse("log a.wbv\nshot a 0 3\n text 0 1 \"a b c d e f g h i j k l m n o p q r s\" "
              "top size 0.1 colour #ffffff fade 1\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  free(d);
  return 0;
}

/* ------------------------------------------------------------------ */
/* Cards, images and a shot's backdrop                                 */
/* ------------------------------------------------------------------ */

int run_director_file_card(void) {
  static const struct {
    const char *text;
    int         line;
    const char *words;
  } bad[] = {
    { "card t\n",                                       1, "card takes" },
    { "card t 0\n",                                     1, "card takes" },
    { "card t 3601\n",                                  1, "card takes" },
    { "card t.x 2\n",                                   1, "card takes" },
    { "card t 2\ncard t 1\n",                           2, "already on line 1" },
    { "card t 2\n view 3d\n",                           2, "a card has no recording" },
    { "card t 2\n camera 1 follow 0 chase 1\n",         2, "a card has no recording" },
    { "card t 2\n frame +0 0.5\n",                      2, "a card has no recording" },
    { "card t 2\n zoom 2\n",                            2, "a card has no recording" },
    { "log a.wbv\nshot a 0 1\n view card\n",            3, "card NAME SECONDS" },
    { "card t 2\nshot a 0 1\n",                         0, "log PATH" },
    { "card t 2\n backdrop 1 2\n",                      2, "backdrop" },
    { "card t 2\n image\n",                             2, "picture's path" },
    { "card t 2\n image a.png size 9\n",                2, "image's size" },
    { "card t 2\n image a.png at 0.5\n",                2, "at takes" },
    { "card t 2\n image a.png tiled\n",                 2, "does not take \"tiled\"" },
    { "image a.png\ncard t 2\n",                        1, "belong to a shot" },
    { "card t 2\n image a.png\n image a.png\n image a.png\n image a.png\n image a.png\n",
      6, "at most 4 images" },
  };
  char err[512];
  bool ok;
  size_t i;
  LvDirector *d;
  const LvDirShot *s;

  /* A file of cards alone needs no recording. */
  d = udParse("size 960 540\nbackdrop #010203\n"
              "card title 2.5\n"
              "  backdrop #0a0b0c\n"
              "  image \"art/the logo.png\" size 0.4 at 0.5 0.35\n"
              "  image back.png fill\n"
              "  image x.bmp\n"
              "  text +0.5 end \"WinBolo\" bottom\n"
              "card end 0.02\n",
              &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->shotCount == 2 && d->log[0] == '\0');
  s = &d->shots[0];
  UT_ASSERT(s->view == LV_DIR_VIEW_CARD && s->fromMs == 0 && s->toMs == 2500);
  UT_ASSERT(lvDirFrameCount(s, 50) == 125 && lvDirFrameCount(s, 24) == 60);
  UT_ASSERT(s->hasBackdrop && s->backdrop[0] == 0x0a && s->backdrop[2] == 0x0c);
  UT_ASSERT(d->backdrop[0] == 1 && !d->shots[1].hasBackdrop);
  UT_ASSERT(s->imageCount == 3);
  UT_ASSERT(strcmp(s->image[0].path, "art/the logo.png") == 0);
  UT_ASSERT(s->image[0].fit == LV_DIR_IMAGE_SIZE && udNear(s->image[0].size, 0.4) &&
            udNear(s->image[0].x, 0.5) && udNear(s->image[0].y, 0.35));
  UT_ASSERT(s->image[1].fit == LV_DIR_IMAGE_FILL && udNear(s->image[1].x, 0.5));
  UT_ASSERT(s->image[2].fit == LV_DIR_IMAGE_FIT && s->image[2].line == 7);
  /* A card's plain times are from its start. */
  UT_ASSERT(udNear(s->text[0].from, 0.5) && udNear(s->text[0].to, 2.5));
  UT_ASSERT(lvDirShotDressed(s) && lvDirShotDressed(&d->shots[1]));
  UT_ASSERT(!lvDirShotHas3d(s));
  UT_ASSERT(d->shots[1].toMs == 20 && lvDirFrameCount(&d->shots[1], 50) == 1);
  free(d);

  /* Cards among shots; a card's own lines do not reach the next shot; a
     card's plain text time is from its start, a shot's the recording's. */
  d = udParse("log a.wbv\nview 3d\ncard t 2\n text 1 2 \"x\"\nshot a 10 12\n text 11 12 \"y\"\n"
              " backdrop 9 9 9\n",
              &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->shots[0].view == LV_DIR_VIEW_CARD && d->shots[1].view == LV_DIR_VIEW_3D);
  UT_ASSERT(udNear(d->shots[0].text[0].from, 1.0) && udNear(d->shots[1].text[0].from, 1.0));
  UT_ASSERT(d->shots[1].textCount == 1 && d->shots[1].hasBackdrop &&
            d->shots[1].backdrop[1] == 9 && !d->shots[0].hasBackdrop);
  free(d);

  for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    if (udRefused(bad[i].text, bad[i].line, bad[i].words) != 0) {
      UT_FAIL("case %d", (int)i);
    }
  }
  return 0;
}

/* ------------------------------------------------------------------ */
/* The view as a window in the frame                                   */
/* ------------------------------------------------------------------ */

int run_director_file_window(void) {
  static const struct {
    const char *text;
    int         line;
    const char *words;
  } bad[] = {
    { "log a.wbv\nframe 0 1\nshot a 0 3\n",              2, "belong to a shot" },
    { "log a.wbv\nshot a 0 3\n frame 0\n",               3, "frame takes" },
    { "log a.wbv\nshot a 0 3\n frame 0 1 2 3 4 5\n",     3, "frame takes" },
    { "log a.wbv\nshot a 0 3\n frame x 1\n",             3, "frame takes" },
    { "log a.wbv\nshot a 0 3\n frame 0 0.01\n",          3, "SCALE" },
    { "log a.wbv\nshot a 0 3\n frame 0 5\n",             3, "SCALE" },
    { "log a.wbv\nshot a 0 3\n frame 0 1 3 0.5\n",       3, "X and Y" },
    { "log a.wbv\nshot a 0 3\n frame 0 1 -1\n",          3, "GLIDE" },
    { "log a.wbv\nfit exact\nshot a 0 3\n frame 0 1\n",  4, "fit centre" },
  };
  char err[512];
  bool ok;
  size_t i;
  float scale, x, y;
  LvDirector *d;
  const LvDirShot *s;

  d = udParse("log a.wbv\nsize 960 540\n"
              "shot a 30 36\n"
              "  frame +1 1 0.5 0.5 3\n"
              "  frame 30 0.35\n"
              "  frame +5 0.5 0.25 0.75 0\n"
              "shot b 40 41\n"
              "  zoom 3\n"
              "  frame +0 0.4 2\n",
              &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  s = &d->shots[0];
  /* In order of time; the defaults X Y 0.5 0.5 and GLIDE 1. */
  UT_ASSERT(s->frameCount == 3 && s->frameLine == 4);
  UT_ASSERT(udNear(s->frame[0].t, 0.0) && udNear(s->frame[0].scale, 0.35) &&
            udNear(s->frame[0].x, 0.5) && udNear(s->frame[0].glide, 1.0));
  UT_ASSERT(udNear(s->frame[1].t, 1.0) && udNear(s->frame[1].glide, 3.0));
  UT_ASSERT(udNear(s->frame[2].t, 5.0) && udNear(s->frame[2].x, 0.25) &&
            udNear(s->frame[2].y, 0.75) && s->frame[2].glide == 0.0f);
  UT_ASSERT(lvDirShotDressed(s));
  UT_ASSERT(udNear(d->shots[1].frame[0].glide, 2.0) && udNear(d->shots[1].frame[0].x, 0.5));

  /* At a moment: the first line's before it, glides eased, the size
     changing by the same share each moment. */
  UT_ASSERT(lvDirFrameAt(s, -3.0, &scale, &x, &y) && udNear(scale, 0.35) && udNear(x, 0.5));
  UT_ASSERT(lvDirFrameAt(s, 1.0, &scale, &x, &y) && udNear(scale, 0.35));
  UT_ASSERT(lvDirFrameAt(s, 2.5, &scale, &x, &y));
  UT_ASSERT_MSG(udNear(scale, sqrtf(0.35f)), "%f", (double)scale);   /* halfway: the mean */
  UT_ASSERT(lvDirFrameAt(s, 4.0, &scale, &x, &y) && udNear(scale, 1.0));
  UT_ASSERT(lvDirFrameAt(s, 4.99, &scale, &x, &y) && udNear(scale, 1.0) && udNear(y, 0.5));
  UT_ASSERT(lvDirFrameAt(s, 5.0, &scale, &x, &y) && udNear(scale, 0.5) && udNear(x, 0.25) &&
            udNear(y, 0.75));                                        /* a cut */
  {
    /* Growing steadily: each picture's window as large as the one before or
       larger. */
    float last = 0.0f;
    int f;
    for (f = 50; f <= 200; f++) {
      UT_ASSERT(lvDirFrameAt(s, f / 50.0, &scale, &x, &y));
      UT_ASSERT(scale >= last);
      last = scale;
    }
  }
  UT_ASSERT(!lvDirFrameAt(NULL, 0.0, &scale, &x, &y));

  /* The classic view's zoom: the least whole zoom as tall as the largest
     window; the shot's own zoom when it gives one. */
  UT_ASSERT(udNear(lvDirFrameMaxScale(s), 1.0));
  UT_ASSERT(lvDirWindowZoom(s, 540) == 2);     /* 540 > 325: 2 */
  UT_ASSERT(lvDirWindowZoom(s, 1080) == 4);    /* 1080 > 975: 4 */
  UT_ASSERT(lvDirWindowZoom(s, 325) == 1);
  UT_ASSERT(lvDirWindowZoom(s, 326) == 2);
  UT_ASSERT(lvDirWindowZoom(s, 16384) == LV_DIR_ZOOM_MAX);
  UT_ASSERT(lvDirWindowZoom(&d->shots[1], 540) == 3);
  free(d);

  /* A size smaller than the classic view is fine for a windowed shot, and a
     zoom larger than the size too. */
  d = udParse("log a.wbv\nsize 320 180\nshot a 0 1\n frame 0 1\nshot b 1 2\n zoom 8\n"
              " frame 0 0.5\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  free(d);

  for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    if (udRefused(bad[i].text, bad[i].line, bad[i].words) != 0) {
      UT_FAIL("case %d", (int)i);
    }
  }
  return 0;
}

/* ------------------------------------------------------------------ */
/* Fades, cross-fades and the sequence                                 */
/* ------------------------------------------------------------------ */

int run_director_file_joins(void) {
  static const struct {
    const char *text;
    int         line;
    const char *words;
  } bad[] = {
    { "log a.wbv\ncrossfade 1\nshot a 0 3\n",                         2, "belong to a shot" },
    { "log a.wbv\nshot a 0 3\n crossfade\n",                          3, "crossfade takes" },
    { "log a.wbv\nshot a 0 3\n crossfade -1\n",                       3, "crossfade takes" },
    { "log a.wbv\nshot a 0 3\n fadein\n",                             3, "fadein takes" },
    { "log a.wbv\nshot a 0 3\n fadeout 1 #zz0000\n",                  3, "fadeout takes" },
    { "log a.wbv\nshot a 0 3\n fadeout 1 1 2\n",                      3, "fadeout takes" },
    { "log a.wbv\nshot a 0 3\n crossfade 1\n",                        3, "no shot to fade into" },
    { "log a.wbv\nshot a 0 3\n crossfade 1\n fadeout 1\nshot b 3 6\n", 3, "no fadeout" },
    { "log a.wbv\nshot a 0 3\n crossfade 1\nshot b 3 6\n fadein 1\n", 3, "no fadein" },
    { "log a.wbv\nshot a 0 1\n fadein 0.6\n fadeout 0.6\n",           2, "too short" },
    { "log a.wbv\nshot a 0 1\n crossfade 1.5\nshot b 0 3\n",          2, "too short" },
    { "log a.wbv\nshot a 0 3\n crossfade 1\nshot b 0 1.5\n crossfade 1\nshot c 0 3\n",
      4, "too short" },
  };
  char err[512];
  bool ok;
  size_t i;
  int start[LV_DIR_SHOTS_MAX];
  bool skip[LV_DIR_SHOTS_MAX];
  int k, num, den, total;
  const uint8_t *colour;
  LvDirBlend b;
  LvDirector *d;
  const LvDirShot *s;

  /* A fadein before the first shot is every shot's, so the shot after a
     cross-fade has one, and is refused. */
  if (udRefused("log a.wbv\nfadein 0.2\ncard t 2\n crossfade 1\nshot a 0 3\n", 4,
                "no fadein") != 0) {
    UT_FAIL("default fadein after a cross-fade");
  }

  d = udParse("log a.wbv\nrate 50\n"
              "card t 2\n fadein 0.2 #ff0000\n crossfade 1\n"
              "shot a 10 13\n fadeout 0.5 10 20 30\n"
              "shot b 20 21\n crossfade 0.1\n"
              "shot c 30 32\n fadein 0.2\n",
              &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT(!ok);   /* c fades in after b's cross-fade */
  UT_ASSERT_MSG(strstr(err, "no fadein") != NULL, "%s", err);
  free(d);

  d = udParse("log a.wbv\nrate 50\n"
              "card t 2\n fadein 0.2 #ff0000\n crossfade 1\n"
              "shot a 10 13\n fadeout 0.5 10 20 30\n"
              "shot b 20 21\n crossfade 0.1\n"
              "shot c 30 32\n fadeout 0.2\n",
              &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  /* Fades: of N pictures, picture j of a fade-in shows j/N of the shot, of a
     fade-out (N-1-j)/N. */
  s = &d->shots[0];
  UT_ASSERT(lvDirFadeAt(s, 0, 100, 50, &num, &den, &colour) && num == 0 && den == 10);
  UT_ASSERT(colour[0] == 255 && colour[1] == 0);
  UT_ASSERT(lvDirFadeAt(s, 9, 100, 50, &num, &den, &colour) && num == 9 && den == 10);
  UT_ASSERT(!lvDirFadeAt(s, 10, 100, 50, &num, &den, &colour) && num == 1 && den == 1);
  UT_ASSERT(!lvDirFadeAt(s, 99, 100, 50, &num, &den, &colour));
  s = &d->shots[1];
  UT_ASSERT(!lvDirFadeAt(s, 124, 150, 50, &num, &den, &colour));
  UT_ASSERT(lvDirFadeAt(s, 125, 150, 50, &num, &den, &colour) && num == 24 && den == 25);
  UT_ASSERT(lvDirFadeAt(s, 149, 150, 50, &num, &den, &colour) && num == 0 && den == 25);
  UT_ASSERT(colour[0] == 10 && colour[1] == 20 && colour[2] == 30);
  UT_ASSERT(lvDirSecondsFrames(0.5, 25) == 13 && lvDirSecondsFrames(0.0, 50) == 0);
  UT_ASSERT(lvDirSecondsFrames(1.0 / 3.0, 60) == 20);

  /* The sequence: t 0-99, a from 50 (t's last 50 under a's first 50), b from
     200, c from 245 (b's last 5 under c's first 5); 345 pictures. */
  total = lvDirSequencePlan(d, NULL, start);
  UT_ASSERT_MSG(total == 345, "%d", total);
  UT_ASSERT(start[0] == 0 && start[1] == 50 && start[2] == 200 && start[3] == 245);
  UT_ASSERT(lvDirSequenceAt(d, NULL, 0, &b) && b.a == 0 && b.fa == 0 && b.b == -1);
  UT_ASSERT(lvDirSequenceAt(d, NULL, 49, &b) && b.a == 0 && b.fa == 49 && b.b == -1);
  /* Picture j of a cross-fade of N shows (j+1)/(N+1) of the next shot. */
  UT_ASSERT(lvDirSequenceAt(d, NULL, 50, &b) && b.a == 0 && b.fa == 50 && b.b == 1 &&
            b.fb == 0 && b.num == 1 && b.den == 51);
  UT_ASSERT(lvDirSequenceAt(d, NULL, 99, &b) && b.a == 0 && b.fa == 99 && b.b == 1 &&
            b.fb == 49 && b.num == 50 && b.den == 51);
  UT_ASSERT(lvDirSequenceAt(d, NULL, 100, &b) && b.a == 1 && b.fa == 50 && b.b == -1);
  UT_ASSERT(lvDirSequenceAt(d, NULL, 199, &b) && b.a == 1 && b.fa == 149 && b.b == -1);
  UT_ASSERT(lvDirSequenceAt(d, NULL, 200, &b) && b.a == 2 && b.fa == 0 && b.b == -1);
  UT_ASSERT(lvDirSequenceAt(d, NULL, 245, &b) && b.a == 2 && b.fa == 45 && b.b == 3 &&
            b.fb == 0 && b.num == 1 && b.den == 6);
  UT_ASSERT(lvDirSequenceAt(d, NULL, 249, &b) && b.b == 3 && b.fb == 4 && b.num == 5);
  UT_ASSERT(lvDirSequenceAt(d, NULL, 250, &b) && b.a == 3 && b.fa == 5 && b.b == -1);
  UT_ASSERT(lvDirSequenceAt(d, NULL, 344, &b) && b.a == 3 && b.fa == 99);
  UT_ASSERT(!lvDirSequenceAt(d, NULL, 345, &b) && !lvDirSequenceAt(d, NULL, -1, &b));
  {
    /* Every picture of every shot is in the sequence once, in order. */
    int seen[4] = {0, 0, 0, 0};
    for (k = 0; k < total; k++) {
      UT_ASSERT(lvDirSequenceAt(d, NULL, k, &b));
      UT_ASSERT(b.fa == seen[b.a]);
      seen[b.a]++;
      if (b.b >= 0) {
        UT_ASSERT(b.fb == seen[b.b]);
        seen[b.b]++;
      }
    }
    UT_ASSERT(seen[0] == 100 && seen[1] == 150 && seen[2] == 50 && seen[3] == 100);
  }
  /* A shot left out: its neighbours join; the cross-fade of the shot before
     it goes into the next one drawn. */
  memset(skip, 0, sizeof skip);
  skip[1] = true;
  total = lvDirSequencePlan(d, skip, start);
  UT_ASSERT_MSG(total == 195 && start[1] == -1 && start[2] == 50 && start[3] == 95,
                "%d %d %d", total, start[2], start[3]);
  UT_ASSERT(lvDirSequenceAt(d, skip, 50, &b) && b.a == 0 && b.b == 2 && b.den == 51);
  /* The last shot's cross-fade, left out, is a cut. */
  skip[1] = false;
  skip[3] = true;
  total = lvDirSequencePlan(d, skip, start);
  UT_ASSERT_MSG(total == 250, "%d", total);
  /* The fades checked again with shots left out: every shot drawn passes;
     with c left out b's cross-fade has nothing to fade into (its line, 9);
     with a left out t's second-long cross-fade goes into b, a second long,
     which has its own cross-fade as well (b's line, 8). */
  UT_ASSERT_MSG(lvDirCheckFades(d, NULL, err, sizeof err), "%s", err);
  UT_ASSERT(!lvDirCheckFades(d, skip, err, sizeof err));
  UT_ASSERT_MSG(strncmp(err, "line 9: ", 8) == 0 && strstr(err, "no shot to fade into"),
                "%s", err);
  memset(skip, 0, sizeof skip);
  skip[1] = true;
  UT_ASSERT(!lvDirCheckFades(d, skip, err, sizeof err));
  UT_ASSERT_MSG(strncmp(err, "line 8: ", 8) == 0 && strstr(err, "too short"), "%s", err);
  free(d);

  /* A shot drawn after a cross-fade, past one left out, may not fade in. */
  d = udParse("log a.wbv\nrate 50\n"
              "card t 1\n crossfade 0.2\n"
              "shot a 10 11\n"
              "shot b 20 21\n fadein 0.2\n",
              &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  memset(skip, 0, sizeof skip);
  UT_ASSERT_MSG(lvDirCheckFades(d, skip, err, sizeof err), "%s", err);
  skip[1] = true;
  UT_ASSERT(!lvDirCheckFades(d, skip, err, sizeof err));
  UT_ASSERT_MSG(strncmp(err, "line 4: ", 8) == 0 && strstr(err, "no fadein") &&
                strstr(err, "shot b"), "%s", err);
  free(d);

  /* All cuts: shots one after another. */
  d = udParse("log a.wbv\nrate 25\nshot a 0 1\nshot b 5 7\ncard c 1\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL && ok);
  UT_ASSERT(lvDirSequencePlan(d, NULL, start) == 100 && start[1] == 25 && start[2] == 75);
  UT_ASSERT(!lvDirShotDressed(&d->shots[0]));
  free(d);

  for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    if (udRefused(bad[i].text, bad[i].line, bad[i].words) != 0) {
      UT_FAIL("case %d", (int)i);
    }
  }
  return 0;
}

/* ------------------------------------------------------------------ */
/* The sequence's and the video's lines                                */
/* ------------------------------------------------------------------ */

int run_director_file_video(void) {
  static const struct {
    const char *text;
    int         line;
    const char *words;
  } bad[] = {
    { "log a.wbv\nshot a 0 1\nsequence s/{frame}.png\n",   3, "before the first shot" },
    { "log a.wbv\nshot a 0 1\nvideo a.mp4\n",              3, "before the first shot" },
    { "log a.wbv\nsequence s/{shot}_{frame}.png\nshot a 0 1\n", 2, "no {shot}" },
    { "log a.wbv\nsequence s/x.png\nshot a 0 1\n",         2, "{frame}" },
    { "log a.wbv\nsequence\nshot a 0 1\n",                 2, "sequence takes" },
    { "log a.wbv\nvideo\nshot a 0 1\n",                    2, "video needs" },
    { "log a.wbv\nvideoquality 52\nshot a 0 1\n",          2, "videoquality" },
    { "log a.wbv\nvideoquality -1\nshot a 0 1\n",          2, "videoquality" },
    { "log a.wbv\nvideoframes maybe\nshot a 0 1\n",        2, "keep or delete" },
    { "log a.wbv\nfit exact\nsequence s/{frame}.png\nshot a 0 1\n", 0, "fit centre" },
    { "log a.wbv\nfit exact\nvideo a.mp4\nshot a 0 1\n",   0, "fit centre" },
    { "log a.wbv\nsize 961 540\nvideo a.mp4\nshot a 0 1\n", 0, "even width" },
  };
  char err[512];
  bool ok;
  size_t i;
  LvDirector *d;

  d = udParse("log a.wbv\nshot a 0 1\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL && ok);
  UT_ASSERT(d->sequence[0] == '\0' && d->video[0] == '\0' && !d->hasOut);
  UT_ASSERT(d->videoCrf == LV_DIR_DEFAULT_CRF && d->videoKeepFrames);
  free(d);

  d = udParse("log a.wbv\nout o/{shot}_{frame}.png\nsequence \"all of it/{frame}.png\"\n"
              "video \"out/the trailer.mp4\"\nvideoquality 23\nvideoframes delete\n"
              "shot a 0 1\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->hasOut && strcmp(d->sequence, "all of it/{frame}.png") == 0);
  UT_ASSERT(strcmp(d->video, "out/the trailer.mp4") == 0);
  UT_ASSERT(d->videoCrf == 23 && !d->videoKeepFrames);
  free(d);

  for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    if (udRefused(bad[i].text, bad[i].line, bad[i].words) != 0) {
      UT_FAIL("case %d", (int)i);
    }
  }
  return 0;
}

/* Each shot as its own video through ffmpeg, the shots joined, and how
 * ffmpeg is run. */
int run_director_file_shotvideo(void) {
  static const struct {
    const char *text;
    int         line;
    const char *words;
  } bad[] = {
    { "log a.wbv\nshot a 0 1\nshotvideo s/{shot}.mp4\n",   3, "before the first shot" },
    { "log a.wbv\nshot a 0 1\njoin all.mp4\n",             3, "before the first shot" },
    { "log a.wbv\nshot a 0 1\nffmpeg ffmpeg\n",            3, "before the first shot" },
    { "log a.wbv\nshot a 0 1\nvideopreset fast\n",         3, "before the first shot" },
    { "log a.wbv\nshotvideo\nshot a 0 1\n",                2, "shotvideo takes" },
    { "log a.wbv\nshotvideo s/{shot}_{frame}.mp4\nshot a 0 1\n", 2, "no {frame}" },
    { "log a.wbv\nshotvideo s/{take}.mp4\nshot a 0 1\n",   2, "shotvideo takes" },
    { "log a.wbv\nshotvideo s/a.mp4\nshot a 0 1\nshot b 1 2\n", 0, "{shot}" },
    { "log a.wbv\njoin\nshot a 0 1\n",                     2, "join needs" },
    { "log a.wbv\njoin all.mp4\nshot a 0 1\n",             0, "needs a shotvideo" },
    { "log a.wbv\nvideopreset quick\nshot a 0 1\n",        2, "videopreset" },
    { "log a.wbv\nvideopreset\nshot a 0 1\n",              2, "videopreset" },
    { "log a.wbv\nffmpeg\nshot a 0 1\n",                   2, "ffmpeg takes" },
    { "log a.wbv\nffmpeg \"wsl.exe ffmpeg\nshot a 0 1\n",  2, "ffmpeg takes" },
    { "log a.wbv\nffmpeg a b c d e f g h i j k l m n o p\nshot a 0 1\n", 2, "too many words" },
    { "log a.wbv\nshotvideo s/{shot}.mp4\nout f/{shot}_{frame}.png\nshot a 0 1\n", 0,
      "no picture files" },
    { "log a.wbv\nshotvideo s/{shot}.mp4\nsequence q/{frame}.png\nshot a 0 1\n", 0,
      "no picture files" },
    { "log a.wbv\nshotvideo s/{shot}.mp4\nvideo all.mp4\nshot a 0 1\n", 0,
      "no picture files" },
    { "log a.wbv\nshotvideo s/{shot}.mp4\nfit exact\nshot a 0 1\n", 0, "fit centre" },
    { "log a.wbv\nshotvideo s/{shot}.mp4\nsize 1920 1081\nshot a 0 1\n", 0, "even width" },
  };
  char err[512];
  char buf[256];
  char rel[256];
  const char *words[6];
  bool ok;
  size_t i;
  LvDirector *d;

  /* None of it by default: pictures as files, ffmpeg as itself. */
  d = udParse("log a.wbv\nshot a 0 1\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL && ok);
  UT_ASSERT(d->shotVideo[0] == '\0' && d->join[0] == '\0' && d->ffmpeg[0] == '\0');
  UT_ASSERT(strcmp(d->videoPreset, LV_DIR_DEFAULT_PRESET) == 0);
  free(d);

  d = udParse("log a.wbv\nshotvideo \"the shots/{shot}.mp4\"\njoin \"out/the trailer.mp4\"\n"
              "videopreset medium\nvideoquality 16\n"
              "ffmpeg wsl.exe   \"my ffmpeg\" -nostdin \n"
              "shot a 0 1\n  crossfade 0.5\nshot b 1 2\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(strcmp(d->shotVideo, "the shots/{shot}.mp4") == 0);
  UT_ASSERT(strcmp(d->join, "out/the trailer.mp4") == 0);
  UT_ASSERT(strcmp(d->videoPreset, "medium") == 0 && d->videoCrf == 16);
  UT_ASSERT_MSG(strcmp(d->ffmpeg, "wsl.exe   \"my ffmpeg\" -nostdin") == 0, "ffmpeg '%s'",
                d->ffmpeg);
  UT_ASSERT(!d->hasOut && d->sequence[0] == '\0');
  /* The shot's video's name, as a picture's is made. */
  UT_ASSERT(lvDirFramePath(d->shotVideo, "b", 0, buf, sizeof buf));
  UT_ASSERT_MSG(strcmp(buf, "the shots/b.mp4") == 0, "%s", buf);
  free(d);

  /* One shot needs no {shot}. */
  d = udParse("log a.wbv\nshotvideo one.mp4\nshot a 0 1\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  free(d);

  for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    if (udRefused(bad[i].text, bad[i].line, bad[i].words) != 0) {
      UT_FAIL("case %d", (int)i);
    }
  }

  /* The command's words. */
  UT_ASSERT(lvDirCommandWords("ffmpeg", buf, sizeof buf, words, 6) == 1);
  UT_ASSERT(strcmp(words[0], "ffmpeg") == 0 && words[1] == NULL);
  UT_ASSERT(lvDirCommandWords("  wsl.exe\tffmpeg  ", buf, sizeof buf, words, 6) == 2);
  UT_ASSERT(strcmp(words[0], "wsl.exe") == 0 && strcmp(words[1], "ffmpeg") == 0);
  UT_ASSERT(words[2] == NULL);
  UT_ASSERT(lvDirCommandWords("\"C:/Program Files/ff/ffmpeg.exe\" -nostdin", buf, sizeof buf,
                              words, 6) == 2);
  UT_ASSERT(strcmp(words[0], "C:/Program Files/ff/ffmpeg.exe") == 0);
  UT_ASSERT(strcmp(words[1], "-nostdin") == 0);
  UT_ASSERT(lvDirCommandWords("", buf, sizeof buf, words, 6) == -1);
  UT_ASSERT(lvDirCommandWords("   ", buf, sizeof buf, words, 6) == -1);
  UT_ASSERT(lvDirCommandWords("\"open", buf, sizeof buf, words, 6) == -1);
  UT_ASSERT(lvDirCommandWords("a\"b\"", buf, sizeof buf, words, 6) == -1);
  UT_ASSERT(lvDirCommandWords("\"a\"b", buf, sizeof buf, words, 6) == -1);
  UT_ASSERT(lvDirCommandWords("a b c d e", buf, sizeof buf, words, 6) == 5);
  UT_ASSERT(lvDirCommandWords("a b c d e f", buf, sizeof buf, words, 6) == -1);
  UT_ASSERT(lvDirCommandWords("abcdef", buf, 6, words, 6) == -1);
  UT_ASSERT(lvDirCommandWords("abcde", buf, 6, words, 6) == 1);

  UT_ASSERT(lvDirPresetOk("ultrafast") && lvDirPresetOk("slow") && lvDirPresetOk("placebo"));
  UT_ASSERT(!lvDirPresetOk("Slow") && !lvDirPresetOk("") && !lvDirPresetOk(NULL));

  /* The way from a folder to a file. */
  UT_ASSERT(lvDirRelativePath("C:/temp/cut/", "C:/temp/cut/shots/a.mp4", rel, sizeof rel));
  UT_ASSERT_MSG(strcmp(rel, "shots/a.mp4") == 0, "%s", rel);
  UT_ASSERT(lvDirRelativePath("c:\\temp\\cut", "C:/temp/other/a.mp4", rel, sizeof rel));
  UT_ASSERT_MSG(strcmp(rel, "../other/a.mp4") == 0, "%s", rel);
  UT_ASSERT(lvDirRelativePath("/home/x/run/./out/", "/home/x/run/out/../shots/b.mp4", rel,
                              sizeof rel));
  UT_ASSERT_MSG(strcmp(rel, "../shots/b.mp4") == 0, "%s", rel);
  UT_ASSERT(lvDirRelativePath("/", "/a.mp4", rel, sizeof rel));
  UT_ASSERT_MSG(strcmp(rel, "a.mp4") == 0, "%s", rel);
  UT_ASSERT(lvDirRelativePath("/a/b/c/", "/a/b/c.mp4", rel, sizeof rel));
  UT_ASSERT_MSG(strcmp(rel, "../c.mp4") == 0, "%s", rel);
  UT_ASSERT(!lvDirRelativePath("C:/temp/", "D:/temp/a.mp4", rel, sizeof rel));
  UT_ASSERT(!lvDirRelativePath("C:/temp/", "/temp/a.mp4", rel, sizeof rel));
  UT_ASSERT(!lvDirRelativePath("temp/", "temp/a.mp4", rel, sizeof rel));
  UT_ASSERT(!lvDirRelativePath("/a/", "/a/b/c.mp4", rel, 4));
  return 0;
}

/* ------------------------------------------------------------------ */
/* The pixel work                                                      */
/* ------------------------------------------------------------------ */

int run_director_pixels(void) {
  uint8_t src[4 * 3 * 3];
  uint8_t px[8 * 6 * 3];
  uint8_t px2[8 * 6 * 3];
  uint8_t rgba[2 * 4];
  LvDirPic dst = {px, 8, 6, 8 * 3};
  LvDirPic other = {px2, 8, 6, 8 * 3};
  const uint8_t black[3] = {0, 0, 0};
  const uint8_t white[3] = {255, 255, 255};
  float mask[3 * 3], halo[7 * 7];
  int i, x, y;

  for (i = 0; i < (int)sizeof src; i++) src[i] = (uint8_t)(i * 7 + 3);

  /* At scale 1 on whole pixels: copied exactly, nothing else touched. */
  memset(px, 50, sizeof px);
  UT_ASSERT(lvDirPixPlace(&dst, src, 4, 3, 12, 3, 2.0, 1.0, 1.0, 1.0f));
  for (y = 0; y < 6; y++) {
    for (x = 0; x < 8; x++) {
      const uint8_t *p = px + y * 24 + x * 3;
      bool inside = x >= 2 && x < 6 && y >= 1 && y < 4;
      for (i = 0; i < 3; i++) {
        uint8_t want = inside ? src[(y - 1) * 12 + (x - 2) * 3 + i] : 50;
        UT_ASSERT_MSG(p[i] == want, "%d,%d,%d: %d not %d", x, y, i, p[i], want);
      }
    }
  }
  /* Half a pixel to the right: the edge pixels half covered, the rest the
     average of two. */
  memset(px, 0, sizeof px);
  memset(src, 200, sizeof src);
  UT_ASSERT(lvDirPixPlace(&dst, src, 4, 3, 12, 3, 0.5, 0.0, 1.0, 1.0f));
  UT_ASSERT(px[0] == 100 && px[3] == 200 && px[12] == 100 && px[15] == 0);
  /* Half size: each pixel the average of four. */
  for (i = 0; i < 12; i++) src[i] = (i / 3 % 2 == 0) ? 0 : 255;    /* row 0: 0 255 0 255 */
  for (i = 12; i < 24; i++) src[i] = 0;                           /* row 1: all 0 */
  memset(px, 9, sizeof px);
  UT_ASSERT(lvDirPixPlace(&dst, src, 4, 2, 12, 3, 0.0, 0.0, 0.5, 1.0f));
  UT_ASSERT_MSG(px[0] == 64 && px[3] == 64 && px[6] == 9 && px[24] == 9, "%d %d", px[0], px[3]);
  /* Its own transparency: half see-through white over black is mid grey;
     wholly see-through leaves it. */
  rgba[0] = rgba[1] = rgba[2] = 255;
  rgba[3] = 128;
  rgba[4] = rgba[5] = rgba[6] = 255;
  rgba[7] = 0;
  memset(px, 0, sizeof px);
  UT_ASSERT(lvDirPixPlace(&dst, rgba, 2, 1, 8, 4, 0.0, 0.0, 1.0, 1.0f));
  UT_ASSERT(px[0] == 128 && px[3] == 0);
  /* Off the picture: nothing, and no fault. */
  UT_ASSERT(lvDirPixPlace(&dst, rgba, 2, 1, 8, 4, 100.0, -50.0, 1.0, 1.0f));
  /* Refused: pixels that are not RGB or RGBA, and rows shorter than the
     width says. */
  UT_ASSERT(!lvDirPixPlace(&dst, rgba, 2, 1, 8, 2, 0.0, 0.0, 1.0, 1.0f));
  UT_ASSERT(!lvDirPixPlace(&dst, rgba, 2, 1, 7, 4, 0.0, 0.0, 1.0, 1.0f));

  /* A mask: each pixel by its coverage times the opacity. */
  memset(px, 0, sizeof px);
  for (i = 0; i < 9; i++) mask[i] = (i == 4) ? 1.0f : 0.5f;
  lvDirPixMask(&dst, mask, 3, 3, -1, -1, white, 1.0f);
  UT_ASSERT(px[0] == 255 && px[3] == 128 && px[24] == 128 && px[27] == 128 && px[6] == 0);
  lvDirPixMask(&dst, mask, 3, 3, 6, 4, white, 0.5f);               /* cut at the edge */
  UT_ASSERT(px[(5 * 8 + 7) * 3] == 128 && px[(4 * 8 + 6) * 3] == 64);

  /* The soft edge: grown by the radius, round, and blurred. */
  memset(halo, 0, sizeof halo);
  {
    float m[7 * 7];
    memset(m, 0, sizeof m);
    m[3 * 7 + 3] = 1.0f;
    lvDirPixHalo(m, 7, 7, 2.0f, 0.0f, halo);
    /* Whole inside the circle, half on its edge, none past it. */
    UT_ASSERT(halo[3 * 7 + 3] == 1.0f && halo[3 * 7 + 4] == 1.0f && halo[2 * 7 + 3] == 1.0f);
    UT_ASSERT(halo[3 * 7 + 5] == 0.5f && halo[1 * 7 + 3] == 0.5f);
    UT_ASSERT(halo[3 * 7 + 6] == 0.0f && halo[1 * 7 + 1] < 0.5f);   /* round, not square */
    lvDirPixHalo(m, 7, 7, 2.0f, 1.0f, halo);
    UT_ASSERT(halo[3 * 7 + 3] < 1.0f && halo[3 * 7 + 3] > 0.3f && halo[3 * 7 + 6] > 0.0f);
  }

  /* A band. */
  memset(px, 0, sizeof px);
  lvDirPixFill(&dst, -2, 4, 4, 9, white, 0.5f);
  UT_ASSERT(px[(4 * 8) * 3] == 128 && px[(5 * 8 + 1) * 3] == 128 && px[(5 * 8 + 2) * 3] == 0 &&
            px[(3 * 8) * 3] == 0);

  /* A fade: num/den of the picture, to the nearest whole value. */
  memset(px, 200, sizeof px);
  lvDirPixFade(&dst, black, 1, 3);
  UT_ASSERT(px[0] == 67 && px[sizeof px - 1] == 67);
  memset(px, 200, sizeof px);
  lvDirPixFade(&dst, white, 0, 10);
  UT_ASSERT(px[0] == 255);
  memset(px, 200, sizeof px);
  lvDirPixFade(&dst, black, 10, 10);
  UT_ASSERT(px[0] == 200);
  /* A cross-fade: num/den of b over a. */
  memset(px, 0, sizeof px);
  memset(px2, 255, sizeof px2);
  lvDirPixCross(&dst, &other, 1, 51);
  UT_ASSERT(px[0] == 5 && px[sizeof px - 1] == 5);
  memset(px, 0, sizeof px);
  lvDirPixCross(&dst, &other, 50, 51);
  UT_ASSERT(px[0] == 250);
  return 0;
}

/* A shot's own recording: a log line after a shot line names the recording
 * that shot is drawn from, the file's log line the rest's; a file with no log
 * line of its own is read when every shot that is not a card names one. */
int run_director_file_logs(void) {
  static const struct {
    const char *text;
    int         line;
    const char *words;
  } bad[] = {
    { "shot a 0 1\n log a.wbv\nshot b 1 2\n",           0, "log PATH" },
    { "shot a 0 1\n",                                   0, "log PATH" },
    { "log a.wbv\nshot a 0 1\n log\n",                  3, "recording's path" },
    { "log a.wbv\ncard t 2\n log b.wbv\n",              3, "a card has no recording" },
    { "log a.wbv\nshot a 0 1\n log b.wbv\nrate 25\n",   4, "before the first shot" },
  };
  char err[512];
  bool ok;
  size_t i;
  LvDirector *d;

  for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    if (udRefused(bad[i].text, bad[i].line, bad[i].words) != 0) {
      UT_FAIL("case %d", (int)i);
    }
  }

  /* The file's recording for shots that name none, a shot's own for it. */
  d = udParse("log main.wbv\n"
              "shot a 0 1\n"
              "shot b 1 2\n"
              "  log \"other/a game.wbv\"\n"
              "  view 3d\n"
              "card t 1\n"
              "shot c 2 3\n",
              &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->shotCount == 4);
  UT_ASSERT(strcmp(d->log, "main.wbv") == 0);
  UT_ASSERT(d->shots[0].log[0] == '\0');
  UT_ASSERT(strcmp(lvDirShotLog(d, &d->shots[0]), "main.wbv") == 0);
  UT_ASSERT(strcmp(d->shots[1].log, "other/a game.wbv") == 0);
  UT_ASSERT(strcmp(lvDirShotLog(d, &d->shots[1]), "other/a game.wbv") == 0);
  UT_ASSERT(d->shots[1].view == LV_DIR_VIEW_3D);
  UT_ASSERT(strcmp(lvDirShotLog(d, &d->shots[2]), "") == 0);
  /* A shot's log line is its own: the next shot is back on the file's. */
  UT_ASSERT(strcmp(lvDirShotLog(d, &d->shots[3]), "main.wbv") == 0);
  free(d);

  /* No log line for the file: every shot names its own, cards need none. */
  d = udParse("card title 1\n"
              "shot a 0 1\n log a.wbv\n"
              "shot b 5 6\n log b.wbv\n crossfade 0.2\n"
              "shot c 1 2\n log a.wbv\n",
              &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->log[0] == '\0');
  UT_ASSERT(strcmp(lvDirShotLog(d, &d->shots[1]), "a.wbv") == 0);
  UT_ASSERT(strcmp(lvDirShotLog(d, &d->shots[2]), "b.wbv") == 0);
  UT_ASSERT(strcmp(lvDirShotLog(d, &d->shots[3]), "a.wbv") == 0);
  UT_ASSERT(d->shots[2].crossFade > 0.19 && d->shots[2].crossFade < 0.21);
  free(d);
  return 0;
}

/* The own and mines lines, and track camera lines: read, kept for the file
 * and each shot, and refused when wrong. */
int run_director_file_own(void) {
  static const struct {
    const char *text;
    int         line;
    const char *words;
  } bad[] = {
    { "log a.wbv\nshot a 0 1\n own\n",                        3, "own takes" },
    { "log a.wbv\nshot a 0 1\n own 16\n",                     3, "own takes" },
    { "log a.wbv\nshot a 0 1\n own name\n",                   3, "own takes" },
    { "log a.wbv\ncard t 2\n own 1\n",                        3, "a card has no recording" },
    { "log a.wbv\nshot a 0 1\n mines off\n",                  3, "mines takes" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 0 track 0\n", 4, "FACING" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 0 track 16 0 chase 1\n", 4,
      "player's number" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 0 track 2 90 chase\n", 4, "TILT ZOOM" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 0 track 2 90 2 1\n", 4, "TILT is" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 0 track 2 90 chase 0.1\n", 4, "ZOOM is" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 0 track 2 90 -1.5 1\n", 4, "TILT is" },
    { "log a.wbv\nshot a 0 1\n view 3d\n camera 0 look 9 9 0 -2 1\n", 4, "TILT is" },
  };
  char err[512];
  bool ok;
  size_t i;
  LvDirector *d;

  for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    if (udRefused(bad[i].text, bad[i].line, bad[i].words) != 0) {
      UT_FAIL("case %d", (int)i);
    }
  }

  d = udParse("log a.wbv\n"
              "own follow\n"
              "mines hidden\n"
              "shot a 0 1\n"
              "shot b 1 2\n"
              "  own 5\n"
              "  mines shown\n"
              "  view 3d\n"
              "  camera 1.5 track 3 90 chase 0.45 0\n"
              "  camera 1 follow 2 0.3 1\n"
              "  camera 1.5 track name \"Big Tank\" 270 0.1 0.6 0.5\n"
              "shot c 2 3\n"
              "  own name Pike\n",
              &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->shotCount == 3);
  /* Before the first shot: every shot's. */
  UT_ASSERT(d->shots[0].own == LV_DIR_OWN_FOLLOW);
  UT_ASSERT(d->shots[0].minesHidden);
  UT_ASSERT(d->shots[1].own == LV_DIR_OWN_SLOT && d->shots[1].ownSlot == 5);
  UT_ASSERT(!d->shots[1].minesHidden);
  UT_ASSERT(d->shots[2].own == LV_DIR_OWN_NAME);
  UT_ASSERT(strcmp(d->shots[2].ownName, "Pike") == 0);
  UT_ASSERT(d->shots[2].minesHidden);
  /* A track line is kept as the look line the benchmark reads, at 0 0. */
  UT_ASSERT(d->shots[1].cameraCount == 3);
  UT_ASSERT(d->shots[1].cameraTrack[0]);
  UT_ASSERT(d->shots[1].cameraTrackSlot[0] == 3);
  UT_ASSERT_MSG(strcmp(d->shots[1].camera[0], "camera 1.5 look 0 0 90 chase 0.45 0") == 0,
                "%s", d->shots[1].camera[0]);
  UT_ASSERT(!d->shots[1].cameraTrack[1]);
  UT_ASSERT(d->shots[1].cameraTrackSlot[1] == -1);
  UT_ASSERT(strcmp(d->shots[1].camera[1], "camera 1 follow 2 0.3 1") == 0);
  UT_ASSERT(d->shots[1].cameraTrack[2]);
  UT_ASSERT(strcmp(d->shots[1].cameraName[2], "Big Tank") == 0);
  UT_ASSERT_MSG(strcmp(d->shots[1].camera[2], "camera 1.5 look 0 0 270 0.1 0.6 0.5") == 0,
                "%s", d->shots[1].camera[2]);
  UT_ASSERT(d->shots[1].cameraLow[0] == 0.0f && d->shots[1].cameraLow[2] == 0.0f);
  free(d);

  /* A TILT below 0 is kept as chase, its depth beside it. */
  d = udParse("log a.wbv\n"
              "shot a 0 1\n"
              "  view 3d\n"
              "  camera 0 track 2 90 -0.5 0.6\n"
              "  camera 0.5 look 9 9 0 -1 1 0\n",
              &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT_MSG(strcmp(d->shots[0].camera[0], "camera 0 look 0 0 90 chase 0.6") == 0, "%s",
                d->shots[0].camera[0]);
  UT_ASSERT(d->shots[0].cameraLow[0] == 0.5f);
  UT_ASSERT_MSG(strcmp(d->shots[0].camera[1], "camera 0.5 look 9 9 0 chase 1 0") == 0, "%s",
                d->shots[0].camera[1]);
  UT_ASSERT(d->shots[0].cameraLow[1] == 1.0f);
  free(d);

  /* A quoted name whose opening quote stands alone keeps its first letter. */
  d = udParse("log a.wbv\nshot a 0 1\n view map\n mapcam 0 follow name \" Bob\" 2\n"
              " mapcam 0.5 follow name \" Big Bob \" 2\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT_MSG(strcmp(d->shots[0].mapCam[0].name, "Bob") == 0, "'%s'",
                d->shots[0].mapCam[0].name);
  UT_ASSERT_MSG(strcmp(d->shots[0].mapCam[1].name, "Big Bob") == 0, "'%s'",
                d->shots[0].mapCam[1].name);
  free(d);

  /* No own or mines line: own unset, mines shown, no own3d. */
  d = udParse("log a.wbv\nshot a 0 1\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->shots[0].own == LV_DIR_OWN_UNSET);
  UT_ASSERT(!d->shots[0].minesHidden);
  UT_ASSERT(d->shots[0].own3d == 0);
  free(d);

  /* own3d: the 3D part's own player in a shot with a change, and only there. */
  d = udParse("log a.wbv\nsize 960 540\nshot a 0 4\n  view map\n  own 10\n  own3d 4\n"
              "  change 1 3d\n", &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->shots[0].own == LV_DIR_OWN_SLOT && d->shots[0].ownSlot == 10);
  UT_ASSERT(d->shots[0].own3d == 5);
  free(d);
  if (udRefused("log a.wbv\nshot a 0 1\n view 3d\n own3d 2\n", 2, "own3d is for a shot") != 0) {
    UT_FAIL("own3d without a change");
  }
  if (udRefused("log a.wbv\nshot a 0 1\n view map\n own3d 16\n", 4, "0 to 15") != 0) {
    UT_FAIL("own3d 16");
  }
  return 0;
}

int run_director_file_skins(void) {
  static const char text[] =
      "log a.wbv\n"
      "skin classic\n"
      "skin3d deep\n"
      "shot both 10 20\n"
      "  view map\n"
      "  skin3d mini\n"
      "  skin default\n"
      "  change 15 3d\n"
      "shot one 10 20\n"
      "  view map\n"
      "  skin3d mini\n"
      "  change 15 3d\n"
      "shot noskin3d 10 20\n"
      "  view 3d\n"
      "  skin plain\n"
      "  change 15 map\n"
      "shot nochange 10 20\n"
      "  view map\n"
      "  skin default\n"
      "shot threed 10 20\n"
      "  view 3d\n"
      "  skin default\n"
      "card title 1\n";
  char err[512];
  bool ok;
  LvDirector *d = udParse(text, &ok, err, sizeof err);
  const LvDirShot *s;

  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->shotCount == 6);
  /* A change, a skin line of its own and a skin3d: two skins. */
  s = &d->shots[0];
  UT_ASSERT(s->skinOwn && lvDirShotTwoSkins(s));
  UT_ASSERT(strcmp(s->skin, "default") == 0 && strcmp(s->skin3d, "mini") == 0);
  /* The skin line before the first shot is not the shot's own: one skin. */
  s = &d->shots[1];
  UT_ASSERT(!s->skinOwn && !lvDirShotTwoSkins(s));
  UT_ASSERT(strcmp(s->skin, "classic") == 0 && strcmp(s->skin3d, "mini") == 0);
  /* skin3d from the lines before the first shot, with a skin line of its
     own: two skins. */
  s = &d->shots[2];
  UT_ASSERT(s->skinOwn && lvDirShotTwoSkins(s) && strcmp(s->skin3d, "deep") == 0);
  /* No change: one skin, whatever the lines. */
  UT_ASSERT(d->shots[3].skinOwn && !lvDirShotTwoSkins(&d->shots[3]));
  UT_ASSERT(d->shots[4].skinOwn && !lvDirShotTwoSkins(&d->shots[4]));
  UT_ASSERT(!d->shots[5].skinOwn && !lvDirShotTwoSkins(&d->shots[5]));
  UT_ASSERT(!d->defaults.skinOwn);
  free(d);

  /* A shot with a change and a skin line but no skin3d anywhere: one skin. */
  d = udParse("log a.wbv\nshot a 1 9\n view map\n skin default\n change 2 3d\n", &ok, err,
              sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->shots[0].skinOwn && !lvDirShotTwoSkins(&d->shots[0]));
  free(d);
  return 0;
}

/* The hud line: off by default, on for a map shot or a shot with a change
 * and refused anywhere else; how much of the game's panels each moment shows
 * (fading out over a change to the 3D view, in over one to the map); and the
 * panels laid over a picture (director_pixels.h), with the game's own
 * layout for its size. */
int run_director_file_hud(void) {
  char err[512];
  bool ok;
  LvDirector *d;
  const LvDirShot *s;

  d = udParse("log a.wbv\nsize 1920 1080\n"
              "shot plain 1 9\n  view map\n"
              "shot map 1 9\n  view map\n  hud on\n"
              "shot change 214 223.6\n  view map\n  hud on\n  change 217.8 3d 1.2\n"
              "shot back 1 9\n  view 3d\n  hud on\n  change 2 map 1\n"
              "shot off 1 9\n  view map\n  hud on\n  hud off\n",
              &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->shotCount == 5);
  UT_ASSERT(!d->defaults.hud);
  s = &d->shots[0];
  UT_ASSERT(!s->hud && s->hudLine == 0);
  UT_ASSERT(lvDirHudAlpha(s, 5.0, 50) == 0.0f);
  s = &d->shots[1];
  UT_ASSERT(s->hud && s->hudLine == 7);
  UT_ASSERT(lvDirHudAlpha(s, 1.0, 50) == 1.0f && lvDirHudAlpha(s, 8.98, 50) == 1.0f);
  /* Solid up to the change, then out evenly: the picture at its start one
     sixtieth down at 50 a second, none at the last before its end. */
  s = &d->shots[2];
  UT_ASSERT(lvDirHudAlpha(s, 214.0, 50) == 1.0f);
  UT_ASSERT(udNear(lvDirHudAlpha(s, 217.78, 50), 1.0));
  UT_ASSERT_MSG(udNear(lvDirHudAlpha(s, 217.8, 50), 1.0 - 1.0 / 60.0), "%f",
                (double)lvDirHudAlpha(s, 217.8, 50));
  UT_ASSERT(udNear(lvDirHudAlpha(s, 218.4, 50), 0.5 - 1.0 / 60.0));
  UT_ASSERT(udNear(lvDirHudAlpha(s, 218.98, 50), 0.0));
  UT_ASSERT(lvDirHudAlpha(s, 219.0, 50) == 0.0f && lvDirHudAlpha(s, 223.0, 50) == 0.0f);
  /* A shot that starts in the 3D view: none, then in over the change. */
  s = &d->shots[3];
  UT_ASSERT(lvDirHudAlpha(s, 1.5, 50) == 0.0f);
  UT_ASSERT(udNear(lvDirHudAlpha(s, 2.48, 50), 0.5));
  UT_ASSERT(lvDirHudAlpha(s, 3.5, 50) == 1.0f);
  UT_ASSERT(!d->shots[4].hud);
  free(d);

  if (udRefused("log a.wbv\nshot a 0 1\n  hud on\n", 3, "hud is for a map shot") != 0) {
    UT_FAIL("hud in a classic shot");
  }
  if (udRefused("log a.wbv\nshot a 0 1\n  view 3d\n  hud on\n", 4, "hud is for a map shot") !=
      0) {
    UT_FAIL("hud in a 3d shot");
  }
  if (udRefused("log a.wbv\nhud on\nshot a 0 1\n  view map\n", 2, "belong to a shot") != 0) {
    UT_FAIL("hud before the first shot");
  }
  if (udRefused("card a 1\n  hud on\n", 2, "a card has no recording") != 0) {
    UT_FAIL("hud in a card");
  }
  if (udRefused("log a.wbv\nshot a 0 1\n  view map\n  hud yes\n", 4, "hud takes on or off") !=
      0) {
    UT_FAIL("hud yes");
  }

  /* The panels over a grey picture, cut from a classic window of one colour
     at zoom 2, laid out by the game for 1920x1080. */
  {
    enum { W = 1920, H = 1080, Z = 2 };
    uint8_t *pic = (uint8_t *)malloc((size_t)W * H * 3);
    uint8_t *cl = (uint8_t *)malloc((size_t)LV_DIR_VIEW_W * Z * LV_DIR_VIEW_H * Z * 3);
    LvDirPic dst, src;
    OverviewHudLayout lay;
    const OverviewHudElement *build, *man;
    int i, x, y, gapX;
    const uint8_t *p;

    UT_ASSERT(pic != NULL && cl != NULL);
    for (i = 0; i < LV_DIR_VIEW_W * Z * LV_DIR_VIEW_H * Z; i++) {
      cl[i * 3 + 0] = 200;
      cl[i * 3 + 1] = 10;
      cl[i * 3 + 2] = 30;
    }
    memset(pic, 100, (size_t)W * H * 3);
    dst.px = pic;
    dst.w = W;
    dst.h = H;
    dst.pitch = W * 3;
    src.px = cl;
    src.w = LV_DIR_VIEW_W * Z;
    src.h = LV_DIR_VIEW_H * Z;
    src.pitch = src.w * 3;
    UT_ASSERT(overviewHudLayout(W, H, false, &lay));
    build = &lay.el[OVERVIEW_HUD_BUILDSELECT];
    man = &lay.el[OVERVIEW_HUD_MANSTATUS];

    /* None at alpha 0. */
    UT_ASSERT(lvDirPixHud(&dst, &src, Z, &lay, 0.0f));
    for (i = 0; i < W * H * 3; i++) {
      if (pic[i] != 100) UT_FAIL("alpha 0 changed the picture");
    }

    UT_ASSERT(lvDirPixHud(&dst, &src, Z, &lay, 1.0f));
    /* A piece is the classic window's colour. */
    x = (int)(build->dstX + build->dstW * 0.5f);
    y = (int)(build->dstY + build->dstH * 0.5f);
    p = pic + ((size_t)y * W + (size_t)x) * 3;
    UT_ASSERT_MSG(p[0] == 200 && p[1] == 10 && p[2] == 30, "%d %d %d", p[0], p[1], p[2]);
    /* The column's backing between two pieces: the picture at 95/255. */
    gapX = (int)lrintf(man->dstX + man->dstW) + 2;
    y = (int)(man->dstY + man->dstH * 0.5f);
    p = pic + ((size_t)y * W + (size_t)gapX) * 3;
    UT_ASSERT_MSG(p[0] == 37 && p[1] == 37 && p[2] == 37, "%d", p[0]);
    /* The frame: dark against the column, light outside. */
    y = (int)(lay.columnY + lay.columnH * 0.5f);
    p = pic + ((size_t)y * W + (size_t)lrintf(lay.columnX) - 1) * 3;
    UT_ASSERT_MSG(p[0] == 49, "%d", p[0]);
    p = pic + ((size_t)y * W + (size_t)lrintf(lay.columnX) - 7) * 3;
    UT_ASSERT_MSG(p[0] == 165, "%d", p[0]);
    /* The map between the panels is left alone. */
    p = pic + ((size_t)500 * W + 960) * 3;
    UT_ASSERT(p[0] == 100 && p[1] == 100 && p[2] == 100);

    /* At half, the piece half over the picture. */
    memset(pic, 100, (size_t)W * H * 3);
    UT_ASSERT(lvDirPixHud(&dst, &src, Z, &lay, 0.5f));
    x = (int)(build->dstX + build->dstW * 0.5f);
    y = (int)(build->dstY + build->dstH * 0.5f);
    p = pic + ((size_t)y * W + (size_t)x) * 3;
    UT_ASSERT_MSG(p[0] == 150 && p[1] == 55 && p[2] == 65, "%d %d %d", p[0], p[1], p[2]);
    free(pic);
    free(cl);
  }
  return 0;
}

/* Whether a run draws the 3D view, and so needs the graphics card: a 3d shot
 * or a shot with a change among those drawn; never a card, a classic shot or
 * a map shot alone. */
int run_director_file_gpu(void) {
  static const char flat[] =
      "log a.wbv\n"
      "card title 1\n"
      "shot a 1 2\n"
      "shot b 1 2\n"
      "  view map\n";
  static const char some3d[] =
      "log a.wbv\n"
      "shot a 1 2\n"
      "shot sky 1 2\n"
      "  view 3d\n"
      "shot b 1 2\n"
      "  view map\n";
  static const char change[] =
      "log a.wbv\n"
      "shot a 1 2\n"
      "shot open 1 9\n"
      "  view map\n"
      "  change 3 3d\n";
  bool skip[LV_DIR_SHOTS_MAX];
  char err[512];
  bool ok;
  LvDirector *d;

  UT_ASSERT(!lvDirNeedsGpu(NULL, NULL));
  d = udParse(flat, &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(!lvDirNeedsGpu(d, NULL));
  free(d);

  d = udParse(some3d, &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(lvDirNeedsGpu(d, NULL));
  memset(skip, 0, sizeof skip);
  UT_ASSERT(lvDirNeedsGpu(d, skip));
  /* The 3d shot left out: none of the rest needs it. */
  skip[1] = true;
  UT_ASSERT(!lvDirNeedsGpu(d, skip));
  free(d);

  d = udParse(change, &ok, err, sizeof err);
  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(lvDirNeedsGpu(d, NULL));
  memset(skip, 0, sizeof skip);
  skip[1] = true;
  UT_ASSERT(!lvDirNeedsGpu(d, skip));
  free(d);
  return 0;
}

/* A 3d shot's camera (director_cam3d.h): the lines put in order of time by
 * the benchmark's reader, a player named by name put in by the slot found
 * for them, a track line's tank and facing kept to its key, a line below the
 * chase angle eased in, and a shot with no line behind its followed player. */
int run_director_cam3d(void) {
  static const char text[] =
      "log a.wbv\n"
      "shot a 10 20\n"
      "  view 3d\n"
      "  follow 2\n"
      "  camera 12 track 1 90 chase 1 0\n"
      "  camera 10 follow name Bob 0.5 2 0\n"
      "  camera 14 look 100 100 0 top 1 2\n"
      "  camera 16 follow 3 -0.5 1 0\n"
      "shot b 10 20\n"
      "  view 3d\n"
      "  follow 5\n";
  const int names[4] = {-1, 7, -1, -1};
  char err[512];
  bool ok;
  LvDirector *d = udParse(text, &ok, err, sizeof err);
  DirCam3d *cam = (DirCam3d *)calloc(1, sizeof(DirCam3d));
  DirCam3dAt at;

  UT_ASSERT(d != NULL && cam != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(d->shots[0].cameraCount == 4);
  /* Each line's TIME, kept as read, in the order written. */
  UT_ASSERT(d->shots[0].cameraAt[0] == 12.0f && d->shots[0].cameraAt[1] == 10.0f);
  UT_ASSERT(d->shots[0].cameraAt[2] == 14.0f && d->shots[0].cameraAt[3] == 16.0f);

  /* A line naming a player needs the slot found for them. */
  UT_ASSERT(!dirCam3dSet(cam, &d->shots[0], 2, NULL, err, sizeof err));
  UT_ASSERT_MSG(dirCam3dSet(cam, &d->shots[0], 2, names, err, sizeof err), "%s", err);
  UT_ASSERT(cam->play.keyCount == 4);

  /* Before the first line's time, and at it: behind Bob (slot 7). */
  dirCam3dAt(cam, 9.0, &at);
  UT_ASSERT(at.toSlot == 7 && !at.toTrack && !at.fromTrack);
  UT_ASSERT(udNear(at.slide, 0.5) && udNear(at.zoom, 2.0) && udNear(at.low, 0.0));
  dirCam3dAt(cam, 11.0, &at);
  UT_ASSERT(at.toSlot == 7 && udNear(at.share, 1.0));

  /* The track line, a cut: with tank 1, facing east whatever it does. */
  dirCam3dAt(cam, 13.0, &at);
  UT_ASSERT_MSG(at.toSlot == 1 && at.toTrack, "slot %d", at.toSlot);
  UT_ASSERT(udNear(at.toHeading, 3.14159265 / 2.0));
  UT_ASSERT(udNear(at.share, 1.0) && udNear(at.slide, 0.0));

  /* Half way through the two-second glide to the place: from the tracked
     tank, still tracked, to the place, part of the way. */
  dirCam3dAt(cam, 15.0, &at);
  UT_ASSERT(at.fromSlot == 1 && at.fromTrack && at.toSlot < 0 && !at.toTrack);
  UT_ASSERT(udNear(at.toX, 100.0) && udNear(at.toY, 100.0));
  UT_ASSERT_MSG(at.share > 0.0f && at.share < 1.0f, "share %f", (double)at.share);

  /* The low line, a cut: half way below the chase angle. */
  dirCam3dAt(cam, 17.0, &at);
  UT_ASSERT(at.toSlot == 3 && !at.toTrack && udNear(at.low, 0.5));

  /* No camera line: behind the followed player, at the view's own chase. */
  UT_ASSERT(dirCam3dSet(cam, &d->shots[1], 5, NULL, err, sizeof err));
  dirCam3dAt(cam, 12.0, &at);
  UT_ASSERT(at.toSlot == 5 && at.fromSlot == 5 && !at.toTrack);
  UT_ASSERT(udNear(at.slide, DIR_CAM3D_DEFAULT_TILT) && udNear(at.zoom, DIR_CAM3D_DEFAULT_ZOOM));
  free(cam);
  free(d);
  return 0;
}

/* Where a shot with changes is between the 3D view (0) and the map (1)
 * (lvDirChangePlace): its own view's before the first change, evenly along
 * a change in either direction, a change of no seconds a cut, and the view
 * the last change went to after it. */
int run_director_change_place(void) {
  static const char text[] =
      "log a.wbv\n"
      "shot sky 10 30\n"
      "  view 3d\n"
      "  change 12 map 4\n"
      "  change 20 3d 0\n"
      "  change 25 map 1\n"
      "shot flat 10 20\n"
      "  view map\n"
      "shot top 10 20\n"
      "  view 3d\n";
  char err[512];
  bool ok;
  LvDirector *d = udParse(text, &ok, err, sizeof err);
  const LvDirShot *s;

  UT_ASSERT(d != NULL);
  UT_ASSERT_MSG(ok, "refused: %s", err);
  UT_ASSERT(udNear(lvDirChangePlace(NULL, 12.0), 0.0));
  s = &d->shots[0];
  UT_ASSERT(s->changeCount == 3);
  /* A 3d shot: the 3D view up to its first change, and at its start. */
  UT_ASSERT(udNear(lvDirChangePlace(s, 0.0), 0.0));
  UT_ASSERT(udNear(lvDirChangePlace(s, 11.99), 0.0));
  UT_ASSERT(udNear(lvDirChangePlace(s, 12.0), 0.0));
  /* To the map over four seconds, evenly. */
  UT_ASSERT(udNear(lvDirChangePlace(s, 13.0), 0.25));
  UT_ASSERT(udNear(lvDirChangePlace(s, 15.0), 0.75));
  UT_ASSERT(udNear(lvDirChangePlace(s, 16.0), 1.0));
  UT_ASSERT(udNear(lvDirChangePlace(s, 19.99), 1.0));
  /* A change of no seconds: the 3D view at once. */
  UT_ASSERT(udNear(lvDirChangePlace(s, 20.0), 0.0));
  UT_ASSERT(udNear(lvDirChangePlace(s, 24.0), 0.0));
  /* The last change, half way, then the map to the end and past it. */
  UT_ASSERT(udNear(lvDirChangePlace(s, 25.5), 0.5));
  UT_ASSERT(udNear(lvDirChangePlace(s, 26.0), 1.0));
  UT_ASSERT(udNear(lvDirChangePlace(s, 99.0), 1.0));
  /* With no change, the shot's own view throughout. */
  UT_ASSERT(udNear(lvDirChangePlace(&d->shots[1], 15.0), 1.0));
  UT_ASSERT(udNear(lvDirChangePlace(&d->shots[2], 15.0), 0.0));
  free(d);
  return 0;
}
