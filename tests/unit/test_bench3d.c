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
 * The 3D view's benchmark, the parts with no window
 * (src/gui/sdl3/bench3d.c).
 *
 *   - bench3d_stats: average, 1% low, min, max and median fps
 *                    and ms from a list of frame times: one
 *                    frame, all the same, under 100 frames,
 *                    exactly 200, none, a 0 ms frame
 *   - bench3d_plan:  the runs from the ticked boxes, in the
 *                    order resolution, skin, quality; none
 *                    with a group empty; "N runs, about M
 *                    minutes"
 *   - bench3d_path:  the camera is a function of the run's
 *                    time alone, moves continuously, stays
 *                    over the land, and goes from the chase
 *                    camera to straight down
 *   - bench3d_text:  the Markdown and CSV of a fixed set of
 *                    results, byte for byte
 *   - bench3d_grouped: whole numbers with their thousands
 *                    grouped by a comma, the table's grouped
 *                    cells, and the run the summary line is of
 *   - bench3d_popup: the Benchmark window opens from the
 *                    button, closes on its buttons, its X or
 *                    another box in its place with nothing
 *                    left set, and comes back after runs
 *********************************************************/

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "test_harness.h"
#include "gui/sdl3/bench3d.h"

static int closeTo(float a, float b, float within) {
    return fabsf(a - b) <= within;
}

int run_bench3d_stats(void) {
    Bench3dStats st;

    /* None. */
    UT_ASSERT(!bench3dStatsFrom(NULL, 0, &st));
    UT_ASSERT(st.frames == 0 && st.avgFps == 0.0f);

    /* One frame of 10 ms: every figure is 100 fps / 10 ms. */
    float one[1] = { 10.0f };
    UT_ASSERT(bench3dStatsFrom(one, 1, &st));
    UT_ASSERT(st.frames == 1);
    UT_ASSERT(closeTo(st.avgFps, 100.0f, 0.001f));
    UT_ASSERT(closeTo(st.lowFps, 100.0f, 0.001f));
    UT_ASSERT(closeTo(st.minFps, 100.0f, 0.001f));
    UT_ASSERT(closeTo(st.maxFps, 100.0f, 0.001f));
    UT_ASSERT(closeTo(st.medianMs, 10.0f, 0.0001f));
    UT_ASSERT(closeTo(st.seconds, 0.01f, 0.00001f));

    /* All the same. */
    float same[50];
    for (int i = 0; i < 50; i++) same[i] = 4.0f;
    UT_ASSERT(bench3dStatsFrom(same, 50, &st));
    UT_ASSERT(closeTo(st.avgFps, 250.0f, 0.01f) && closeTo(st.lowFps, 250.0f, 0.01f) &&
              closeTo(st.minFps, 250.0f, 0.01f) && closeTo(st.maxFps, 250.0f, 0.01f) &&
              closeTo(st.medianMs, 4.0f, 0.0001f));

    /* Under 100 frames: the slowest 1% is the one slowest frame. Four
       frames, given out of order and left as they were. */
    float few[4] = { 20.0f, 5.0f, 10.0f, 5.0f };
    UT_ASSERT(bench3dStatsFrom(few, 4, &st));
    UT_ASSERT(few[0] == 20.0f && few[1] == 5.0f);  /* not sorted in place */
    UT_ASSERT(closeTo(st.avgFps, 4.0f * 1000.0f / 40.0f, 0.001f));
    UT_ASSERT(closeTo(st.lowFps, 50.0f, 0.001f));
    UT_ASSERT(closeTo(st.minFps, 50.0f, 0.001f));
    UT_ASSERT(closeTo(st.maxFps, 200.0f, 0.001f));
    /* Even count: the middle two (5 and 10) averaged. */
    UT_ASSERT(closeTo(st.medianMs, 7.5f, 0.0001f));

    /* 200 frames: the slowest 1% is the two slowest. 198 of 5 ms, one of
       20 and one of 30: low = 1000 / 25. Odd counts take the middle one. */
    float many[201];
    for (int i = 0; i < 198; i++) many[i] = 5.0f;
    many[198] = 30.0f;
    many[199] = 20.0f;
    UT_ASSERT(bench3dStatsFrom(many, 200, &st));
    UT_ASSERT(closeTo(st.lowFps, 40.0f, 0.001f));
    UT_ASSERT(closeTo(st.minFps, 1000.0f / 30.0f, 0.001f));
    UT_ASSERT(closeTo(st.maxFps, 200.0f, 0.001f));
    UT_ASSERT(closeTo(st.avgFps, 200.0f * 1000.0f / (198.0f * 5.0f + 50.0f), 0.01f));
    UT_ASSERT(closeTo(st.medianMs, 5.0f, 0.0001f));
    many[200] = 1.0f;
    UT_ASSERT(bench3dStatsFrom(many, 201, &st));
    UT_ASSERT(closeTo(st.medianMs, 5.0f, 0.0001f));
    UT_ASSERT(closeTo(st.maxFps, 1000.0f, 0.01f));
    /* 201 frames: three in the slowest 1% (30, 20, 5). */
    UT_ASSERT(closeTo(st.lowFps, 3000.0f / 55.0f, 0.01f));

    /* A frame timed as 0 ms is taken as the shortest there is, not
       divided by. */
    float zero[2] = { 0.0f, 10.0f };
    UT_ASSERT(bench3dStatsFrom(zero, 2, &st));
    UT_ASSERT(isfinite(st.maxFps) && closeTo(st.maxFps, 1000.0f / BENCH3D_SHORTEST_MS, 1.0f));
    return 0;
}

int run_bench3d_plan(void) {
    bool res[3] = { true, false, true };
    bool skin[3] = { true, true, false };
    bool q[4] = { false, true, false, true };
    Bench3dRun runs[16];
    int n = bench3dPlanRuns(res, 3, skin, 3, q, 4, runs, 16);
    UT_ASSERT_MSG(n == 8, "n %d", n);
    /* Resolution, then skin, then quality. */
    static const int want[8][3] = {
        { 0, 0, 1 }, { 0, 0, 3 }, { 0, 1, 1 }, { 0, 1, 3 },
        { 2, 0, 1 }, { 2, 0, 3 }, { 2, 1, 1 }, { 2, 1, 3 },
    };
    for (int i = 0; i < 8; i++) {
        UT_ASSERT_MSG(runs[i].res == want[i][0] && runs[i].skin == want[i][1] &&
                      runs[i].quality == want[i][2],
                      "run %d is %d %d %d", i, runs[i].res, runs[i].skin,
                      runs[i].quality);
    }
    /* Counted past the room given, written no further than it. */
    Bench3dRun two[2];
    memset(two, 0x7f, sizeof two);
    UT_ASSERT(bench3dPlanRuns(res, 3, skin, 3, q, 4, two, 2) == 8);
    UT_ASSERT(two[1].res == 0 && two[1].skin == 0 && two[1].quality == 3);
    UT_ASSERT(bench3dPlanRuns(res, 3, skin, 3, q, 4, NULL, 0) == 8);
    /* A group with nothing ticked: no runs. */
    bool none[4] = { false, false, false, false };
    UT_ASSERT(bench3dPlanRuns(res, 3, skin, 3, none, 4, runs, 16) == 0);
    UT_ASSERT(bench3dPlanRuns(none, 3, skin, 3, q, 4, runs, 16) == 0);
    UT_ASSERT(bench3dPlanRuns(res, 3, none, 3, q, 4, runs, 16) == 0);

    /* The lengths as the section names them. */
    UT_ASSERT(bench3dWarmupSeconds(BENCH3D_QUICK) == 1.5f);
    UT_ASSERT(bench3dMeasureSeconds(BENCH3D_QUICK) == 8.0f);
    UT_ASSERT(bench3dWarmupSeconds(BENCH3D_FULL) == 3.0f);
    UT_ASSERT(bench3dMeasureSeconds(BENCH3D_FULL) == 20.0f);
    /* Each run with its time to get ready: Quick 14.5 s, Full 28 s. */
    UT_ASSERT(bench3dPlanSeconds(0, BENCH3D_QUICK) == 0);
    UT_ASSERT(bench3dPlanMinutes(0, BENCH3D_QUICK) == 0);
    UT_ASSERT(bench3dPlanSeconds(1, BENCH3D_QUICK) == 15);
    UT_ASSERT(bench3dPlanMinutes(1, BENCH3D_QUICK) == 1);
    UT_ASSERT(bench3dPlanSeconds(4, BENCH3D_QUICK) == 58);
    UT_ASSERT(bench3dPlanMinutes(4, BENCH3D_QUICK) == 1);
    UT_ASSERT(bench3dPlanMinutes(5, BENCH3D_QUICK) == 2);
    UT_ASSERT(bench3dPlanSeconds(6, BENCH3D_FULL) == 168);
    UT_ASSERT(bench3dPlanMinutes(6, BENCH3D_FULL) == 3);
    UT_ASSERT(bench3dPlanMinutes(80, BENCH3D_FULL) == 38);
    return 0;
}

/* The smaller angle between two headings. */
static float turnBetween(float a, float b) {
    float d = fmodf(fabsf(a - b), 6.2831853f);
    return d > 3.14159265f ? 6.2831853f - d : d;
}

int run_bench3d_path(void) {
    /* Everard Island's land, near enough. */
    const int box[4] = { 96, 94, 160, 156 };
    Bench3dPath path;
    bench3dPathFromBox(box, &path);
    /* South west to north east, a fifth in from the edges. */
    UT_ASSERT(path.fromX < path.toX && path.fromY > path.toY);
    UT_ASSERT(path.fromX >= (float)box[0] && path.toX <= (float)box[2] + 1.0f);
    UT_ASSERT(path.toY >= (float)box[1] && path.fromY <= (float)box[3] + 1.0f);

    const float lengths[2] = { 9.5f, 23.0f };
    for (int l = 0; l < 2; l++) {
        float length = lengths[l];
        Bench3dCam a, b, last;
        /* The same time twice, and after other times between, is the same
           camera. */
        bench3dPathAt(&path, 4.25f, length, &a);
        bench3dPathAt(&path, 1.0f, length, &b);
        bench3dPathAt(&path, 4.25f, length, &b);
        UT_ASSERT(memcmp(&a, &b, sizeof a) == 0);

        /* The start: the chase camera facing along the way it goes. */
        bench3dPathAt(&path, 0.0f, length, &a);
        UT_ASSERT(a.slide == 0.0f && a.zoom == 1.0f);
        UT_ASSERT(closeTo(a.x, path.fromX, 0.0001f) && closeTo(a.y, path.fromY, 0.0001f));
        UT_ASSERT(closeTo(a.heading, 0.785398f, 0.05f));  /* north east */
        /* The end: straight down, high up, back where it began, facing the
           other way. */
        bench3dPathAt(&path, length, length, &b);
        UT_ASSERT(b.slide == 1.0f && b.zoom == BENCH3D_PATH_TOP_ZOOM);
        UT_ASSERT(closeTo(b.x, path.fromX, 0.001f) && closeTo(b.y, path.fromY, 0.001f));
        UT_ASSERT(closeTo(turnBetween(a.heading, b.heading), 3.14159f, 0.001f));
        /* Before the start and past the end are held to them. */
        bench3dPathAt(&path, -5.0f, length, &last);
        UT_ASSERT(memcmp(&last, &a, sizeof a) == 0);
        bench3dPathAt(&path, length + 9.0f, length, &last);
        UT_ASSERT(memcmp(&last, &b, sizeof b) == 0);

        /* Continuous: no step in 1 ms jumps, and every point is over the
           land. The fastest it goes is the way back across. */
        float dx = path.toX - path.fromX, dy = path.toY - path.fromY;
        float across = sqrtf(dx * dx + dy * dy);
        float fastest = across / ((1.0f - BENCH3D_PATH_ACROSS - BENCH3D_PATH_TURN) * length);
        float fastestTurn = 3.14159f * 1.5f / (BENCH3D_PATH_TURN * length);
        const float step = 0.001f;
        bench3dPathAt(&path, 0.0f, length, &last);
        for (float t = step; t <= length; t += step) {
            Bench3dCam c;
            bench3dPathAt(&path, t, length, &c);
            float moved = sqrtf((c.x - last.x) * (c.x - last.x) +
                                (c.y - last.y) * (c.y - last.y));
            UT_ASSERT_MSG(moved <= fastest * step * 1.01f + 1e-4f,
                          "length %.1f t %.3f moved %f", (double)length,
                          (double)t, (double)moved);
            UT_ASSERT_MSG(turnBetween(c.heading, last.heading) <=
                              fastestTurn * step + 1e-4f,
                          "length %.1f t %.3f turned", (double)length, (double)t);
            UT_ASSERT(fabsf(c.slide - last.slide) <= 0.02f);
            UT_ASSERT(fabsf(c.zoom - last.zoom) <= 0.02f);
            UT_ASSERT(c.slide >= 0.0f && c.slide <= 1.0f);
            UT_ASSERT(c.heading >= 0.0f && c.heading < 6.2832f);
            UT_ASSERT_MSG(c.x >= (float)box[0] && c.x <= (float)box[2] + 1.0f &&
                          c.y >= (float)box[1] && c.y <= (float)box[3] + 1.0f,
                          "t %.3f at %f %f", (double)t, (double)c.x, (double)c.y);
            last = c;
        }
    }

    /* No box, or a box the wrong way round, is the whole map. */
    bench3dPathFromBox(NULL, &path);
    UT_ASSERT(path.fromX > 0.0f && path.toX < 256.0f);
    const int bad[4] = { 10, 10, 5, 5 };
    Bench3dPath again;
    bench3dPathFromBox(bad, &again);
    UT_ASSERT(memcmp(&path, &again, sizeof path) == 0);
    return 0;
}

static void row(Bench3dResult *r, int w, int h, const char *skin,
                const char *quality) {
    memset(r, 0, sizeof *r);
    r->width = w;
    r->height = h;
    snprintf(r->skin, sizeof r->skin, "%s", skin);
    snprintf(r->quality, sizeof r->quality, "%s", quality);
}

int run_bench3d_text(void) {
    Bench3dResult rows[3];
    row(&rows[0], 1280, 800, "Default", "Low");
    rows[0].ok = true;
    rows[0].stats.avgFps = 143.21f;
    rows[0].stats.lowFps = 98.04f;
    rows[0].stats.minFps = 61.5f;
    rows[0].stats.maxFps = 210.0f;
    rows[0].stats.medianMs = 6.875f;
    rows[0].cpuMs = 1.234f;
    rows[0].waitMs = 3.5f;
    rows[0].triangles = 123456.4f;
    rows[0].draws = 87.6f;
    rows[0].readyS = 2.25f;
    rows[0].vramMb = 211.6f;
    row(&rows[1], 3840, 2160, "Mini | Paint, v2", "Ultra");
    rows[1].ok = true;
    rows[1].stats.avgFps = 30.0f;
    rows[1].stats.lowFps = 22.5f;
    rows[1].stats.minFps = 20.0f;
    rows[1].stats.maxFps = 40.0f;
    rows[1].stats.medianMs = 33.33f;
    rows[1].cpuMs = 2.0f;
    rows[1].waitMs = 25.0f;
    rows[1].triangles = 1000000.0f;
    rows[1].draws = 300.0f;
    rows[1].readyS = 10.0f;
    rows[1].vramMb = 1536.0f;
    row(&rows[2], 1920, 1080, "Alien", "High");
    rows[2].ok = false;
    snprintf(rows[2].error, sizeof rows[2].error, "stopped");

    static const char *const cols[BENCH3D_COLS] = {
        "Resolution", "Skin", "Quality", "Average fps", "Min fps",
        "Max fps", "1% low fps", "Median ms", "CPU ms", "Wait ms",
        "Triangles", "Draws", "Ready s", "VRAM MB",
    };
    Bench3dHeader h;
    memset(&h, 0, sizeof h);
    h.title = "WinBolo 3D benchmark";
    h.count = 2;
    h.label[0] = "GPU";
    h.value[0] = "llvmpipe (vulkan)";
    h.label[1] = "Scene";
    h.value[1] = "Everard Island, static scene";

    static const char wantMd[] =
        "**WinBolo 3D benchmark**\n"
        "\n"
        "- GPU: llvmpipe (vulkan)\n"
        "- Scene: Everard Island, static scene\n"
        "\n"
        "| Resolution | Skin              | Quality | Average fps | Min fps | Max fps | 1% low fps | Median ms | CPU ms | Wait ms | Triangles | Draws | Ready s | VRAM MB |\n"
        "|------------|-------------------|---------|------------:|--------:|--------:|-----------:|----------:|-------:|--------:|----------:|------:|--------:|--------:|\n"
        "| 1280x800   | Default           | Low     |       143.2 |    61.5 |   210.0 |       98.0 |      6.88 |   1.23 |    3.50 |   123,456 |    88 |     2.2 |     212 |\n"
        "| 3840x2160  | Mini \\| Paint, v2 | Ultra   |        30.0 |    20.0 |    40.0 |       22.5 |     33.33 |   2.00 |   25.00 | 1,000,000 |   300 |    10.0 |    1536 |\n"
        "| 1920x1080  | Alien             | High    |     stopped |       - |       - |          - |         - |      - |       - |         - |     - |       - |       - |\n";
    char md[4096];
    size_t need = bench3dFormatMarkdown(&h, cols, rows, 3, md, sizeof md);
    UT_ASSERT_MSG(strcmp(md, wantMd) == 0, "markdown was:\n%s", md);
    UT_ASSERT(need == strlen(wantMd));
    /* Too little room: cut short and ended, and the length still the
       whole text's. */
    char cut[40];
    UT_ASSERT(bench3dFormatMarkdown(&h, cols, rows, 3, cut, sizeof cut) == need);
    UT_ASSERT(strlen(cut) == sizeof cut - 1);
    UT_ASSERT(strncmp(cut, wantMd, sizeof cut - 1) == 0);
    UT_ASSERT(bench3dFormatMarkdown(&h, cols, rows, 3, NULL, 0) == need);

    static const char wantCsv[] =
        "WinBolo 3D benchmark\n"
        "GPU,llvmpipe (vulkan)\n"
        "Scene,\"Everard Island, static scene\"\n"
        "\n"
        /* Numbers not grouped, so a spreadsheet reads them as numbers. */
        "Resolution,Skin,Quality,Average fps,Min fps,Max fps,1% low fps,Median ms,CPU ms,Wait ms,Triangles,Draws,Ready s,VRAM MB,Error\n"
        "1280x800,Default,Low,143.2,61.5,210.0,98.0,6.88,1.23,3.50,123456,88,2.2,212,\n"
        "3840x2160,\"Mini | Paint, v2\",Ultra,30.0,20.0,40.0,22.5,33.33,2.00,25.00,1000000,300,10.0,1536,\n"
        "1920x1080,Alien,High,,,,,,,,,,,,stopped\n";
    char csv[4096];
    size_t csvNeed = bench3dFormatCsv(&h, cols, "Error", rows, 3, csv, sizeof csv);
    UT_ASSERT_MSG(strcmp(csv, wantCsv) == 0, "csv was:\n%s", csv);
    UT_ASSERT(csvNeed == strlen(wantCsv));

    /* A quote in a field is doubled. */
    row(&rows[0], 640, 480, "The \"Best\"", "Low");
    rows[0].ok = false;
    snprintf(rows[0].error, sizeof rows[0].error, "x");
    bench3dFormatCsv(NULL, cols, "Error", rows, 1, csv, sizeof csv);
    UT_ASSERT_MSG(strstr(csv, "640x480,\"The \"\"Best\"\"\",Low,") != NULL,
                  "csv was:\n%s", csv);
    return 0;
}

int run_bench3d_grouped(void) {
    static const struct {
        double      value;
        const char *want;
    } cases[] = {
        { 0.0, "0" },
        { 7.0, "7" },
        { 999.0, "999" },
        { 999.4, "999" },
        { 999.6, "1,000" },
        { 1000.0, "1,000" },
        { 12345.0, "12,345" },
        { 123456.4, "123,456" },
        { 1234567.0, "1,234,567" },
        { 1000000000.0, "1,000,000,000" },
        { -1.0, "-1" },
        { -999.0, "-999" },
        { -1000.0, "-1,000" },
        { -1234567.0, "-1,234,567" },
        { -0.2, "0" },
    };
    char out[32];
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        bench3dFormatGrouped(cases[i].value, out, sizeof out);
        UT_ASSERT_MSG(strcmp(out, cases[i].want) == 0, "%f gave \"%s\", not \"%s\"",
                      cases[i].value, out, cases[i].want);
    }
    /* Too little room: cut short and ended, never a comma left at the end. */
    char cut[6];
    bench3dFormatGrouped(1234567.0, cut, sizeof cut);
    UT_ASSERT_MSG(strcmp(cut, "1,234") == 0, "cut \"%s\"", cut);
    char four[5];
    bench3dFormatGrouped(1234567.0, four, sizeof four);
    UT_ASSERT_MSG(strcmp(four, "1,23") == 0, "four \"%s\"", four);
    char two[2];
    bench3dFormatGrouped(1234.0, two, sizeof two);
    UT_ASSERT(strcmp(two, "1") == 0);
    bench3dFormatGrouped(5.0, NULL, 0);  /* nothing written, no crash */

    /* The table's cells: triangles and draws grouped, the frame rates as
       they were, Average, Min and Max side by side. */
    Bench3dResult r;
    row(&r, 1920, 1080, "Default", "High");
    r.ok = true;
    r.stats.avgFps = 142.04f;
    r.stats.minFps = 97.3f;
    r.stats.maxFps = 188.4f;
    r.stats.lowFps = 101.0f;
    r.triangles = 2345678.0f;
    r.draws = 1500.0f;
    char cell[32];
    bench3dCell(&r, BENCH3D_COL_TRIANGLES, cell, sizeof cell);
    UT_ASSERT_MSG(strcmp(cell, "2,345,678") == 0, "triangles \"%s\"", cell);
    bench3dCell(&r, BENCH3D_COL_DRAWS, cell, sizeof cell);
    UT_ASSERT_MSG(strcmp(cell, "1,500") == 0, "draws \"%s\"", cell);
    UT_ASSERT(BENCH3D_COL_MIN == BENCH3D_COL_AVG + 1 &&
              BENCH3D_COL_MAX == BENCH3D_COL_AVG + 2);
    bench3dCell(&r, BENCH3D_COL_AVG, cell, sizeof cell);
    UT_ASSERT(strcmp(cell, "142.0") == 0);
    bench3dCell(&r, BENCH3D_COL_MIN, cell, sizeof cell);
    UT_ASSERT(strcmp(cell, "97.3") == 0);
    bench3dCell(&r, BENCH3D_COL_MAX, cell, sizeof cell);
    UT_ASSERT(strcmp(cell, "188.4") == 0);

    /* The run the summary line is of: the last with figures. */
    Bench3dResult rows[3];
    row(&rows[0], 1280, 800, "Default", "Low");
    row(&rows[1], 1920, 1080, "Default", "Low");
    row(&rows[2], 1920, 1080, "Alien", "Low");
    UT_ASSERT(bench3dLastFinished(rows, 3) == -1);
    UT_ASSERT(bench3dLastFinished(NULL, 3) == -1);
    UT_ASSERT(bench3dLastFinished(rows, 0) == -1);
    rows[0].ok = true;
    UT_ASSERT(bench3dLastFinished(rows, 3) == 0);
    rows[1].ok = true;
    /* A stopped run after it is passed over. */
    UT_ASSERT(bench3dLastFinished(rows, 3) == 1);
    rows[2].ok = true;
    UT_ASSERT(bench3dLastFinished(rows, 3) == 2);
    return 0;
}

/* The Benchmark window's open and close, as the pre-game dialog drives it
   each frame: asked for, drawn, closed by its buttons, by its X or by
   another box taking its place, given way to runs and back. */
int run_bench3d_popup(void) {
    Bench3dPopup p;
    memset(&p, 0, sizeof p);

    /* Not up: nothing to open, and a frame with it not drawn is nothing. */
    UT_ASSERT(!bench3dPopupIsUp(&p));
    UT_ASSERT(!bench3dPopupWantsOpen(&p));
    UT_ASSERT(!bench3dPopupStep(&p, false, false));
    UT_ASSERT(!bench3dPopupIsUp(&p));

    /* The button: opened this frame and drawn, then drawn on and on. */
    bench3dPopupAsk(&p);
    UT_ASSERT(bench3dPopupIsUp(&p));
    UT_ASSERT(bench3dPopupWantsOpen(&p));
    UT_ASSERT(!bench3dPopupStep(&p, true, false));
    UT_ASSERT(!bench3dPopupWantsOpen(&p));
    UT_ASSERT(!bench3dPopupStep(&p, true, false));
    UT_ASSERT(bench3dPopupIsUp(&p));
    /* Asked for again while up: no second opening. */
    bench3dPopupAsk(&p);
    UT_ASSERT(!bench3dPopupWantsOpen(&p));

    /* Close, Escape or B: closed on that frame, and nothing left set. */
    UT_ASSERT(bench3dPopupStep(&p, true, true));
    UT_ASSERT(!bench3dPopupIsUp(&p));
    UT_ASSERT(!bench3dPopupWantsOpen(&p));
    UT_ASSERT(!bench3dPopupStep(&p, false, false));

    /* The X, or another box opened in its place (Key Setup, Controller
       Disconnected): up on one frame, not drawn on the next. Closed. */
    bench3dPopupAsk(&p);
    UT_ASSERT(!bench3dPopupStep(&p, true, false));
    UT_ASSERT(bench3dPopupStep(&p, false, false));
    UT_ASSERT(!bench3dPopupIsUp(&p));
    /* And it opens again from the button as the first time. */
    bench3dPopupAsk(&p);
    UT_ASSERT(bench3dPopupWantsOpen(&p));
    UT_ASSERT(!bench3dPopupStep(&p, true, false));

    /* Asked for, but another box would not let it open: closed, not left
       asking to open on every frame after. */
    bench3dPopupForget(&p);
    bench3dPopupAsk(&p);
    UT_ASSERT(bench3dPopupStep(&p, false, false));
    UT_ASSERT(!bench3dPopupIsUp(&p));
    UT_ASSERT(!bench3dPopupWantsOpen(&p));

    /* Run: drawn on the frame Run was pressed, then the runs have the window
       for as long as they go (the dialog does not call it then). When they
       end it is opened again, with the results. */
    bench3dPopupAsk(&p);
    UT_ASSERT(!bench3dPopupStep(&p, true, false));
    bench3dPopupRunStarted(&p);
    UT_ASSERT(bench3dPopupIsUp(&p));
    UT_ASSERT(bench3dPopupWantsOpen(&p));
    UT_ASSERT(!bench3dPopupStep(&p, true, false));
    UT_ASSERT(!bench3dPopupWantsOpen(&p));
    UT_ASSERT(bench3dPopupIsUp(&p));
    /* Back from the runs but something else opened in its place: closed. */
    bench3dPopupRunStarted(&p);
    UT_ASSERT(bench3dPopupStep(&p, false, false));
    UT_ASSERT(!bench3dPopupIsUp(&p));
    /* Run pressed with the window closed (it cannot be): nothing. */
    bench3dPopupRunStarted(&p);
    UT_ASSERT(!bench3dPopupIsUp(&p));

    /* The Settings dialog closed with it up: forgotten. */
    bench3dPopupAsk(&p);
    UT_ASSERT(!bench3dPopupStep(&p, true, false));
    bench3dPopupForget(&p);
    UT_ASSERT(!bench3dPopupIsUp(&p));
    UT_ASSERT(!bench3dPopupWantsOpen(&p));
    return 0;
}
