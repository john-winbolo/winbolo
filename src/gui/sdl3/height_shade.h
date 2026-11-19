/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          height_shade.h
 * Purpose:
 *   How a top-down view shows ground height: each square is lightened or
 *   darkened by its slope, lit from the north-west; a contour line runs
 *   along every square edge where the ground crosses a multiple of a wall;
 *   and a step too tall to drive across gets a dark band on its low side
 *   and a pale line along its top.
 *
 *   One set of rules for the classic view, the full screen map, the map
 *   previews and the Log Viewer, so the same hill reads the same in all of
 *   them. A map with no heights draws nothing here at all.
 *
 *   Everything is in this header, static, so each of the several targets
 *   that draw a map picks it up with its include and no list of sources
 *   has to change. It reads a height array and nothing else of the sim.
 *
 *   Heights are the layout every public height reader hands out:
 *   heights[(x * 256) + y], in MAP_HEIGHT_PER_WALL units.
 *********************************************************/

#ifndef HEIGHT_SHADE_H
#define HEIGHT_SHADE_H

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HEIGHT_SHADE_SIDE 256
/* Units of height in one wall; MAP_HEIGHT_PER_WALL in types.h. A contour is
   drawn at every multiple of it. */
#define HEIGHT_SHADE_WALL 8
/* The step drawn as a cliff when the game's height_step_block rule is off
   or not known, as in a map preview: the Height Rules mod's own default, so
   a preview marks the cliffs that mod would block. */
#define HEIGHT_SHADE_DEFAULT_STEP 6

/* How many strengths of shadow and of light there are, and the alpha one
   strength adds. A slope twice as steep is one strength darker. */
#define HEIGHT_SHADE_DARK_LEVELS  8
#define HEIGHT_SHADE_LIGHT_LEVELS 6
#define HEIGHT_SHADE_DARK_ALPHA   18
#define HEIGHT_SHADE_LIGHT_ALPHA  16
/* The light is a warm white and a contour a pale tan: the game's ground
   tiles are dark, so what is laid over them has to be light to be seen.
   A cliff is the one dark mark, with a pale line along its top. */
#define HEIGHT_SHADE_LIGHT_R 255
#define HEIGHT_SHADE_LIGHT_G 244
#define HEIGHT_SHADE_LIGHT_B 200
#define HEIGHT_SHADE_CONTOUR_R 235
#define HEIGHT_SHADE_CONTOUR_G 200
#define HEIGHT_SHADE_CONTOUR_B 120

static inline int heightShadeAt(const uint8_t *heights, int x, int y) {
    if (x < 0) x = 0;
    if (x >= HEIGHT_SHADE_SIDE) x = HEIGHT_SHADE_SIDE - 1;
    if (y < 0) y = 0;
    if (y >= HEIGHT_SHADE_SIDE) y = HEIGHT_SHADE_SIDE - 1;
    return heights[(x * HEIGHT_SHADE_SIDE) + y];
}

/* How much light a square takes with the sun in the north-west: above zero
   on ground that rises to the south and east, and so faces the light; below
   zero on ground that falls away from it. Zero on the level. The number is
   the rise across the square west to east plus the rise north to south, in
   height units. */
static inline int heightShadeLight(const uint8_t *heights, int x, int y) {
    return (heightShadeAt(heights, x + 1, y) - heightShadeAt(heights, x - 1, y)) +
           (heightShadeAt(heights, x, y + 1) - heightShadeAt(heights, x, y - 1));
}

/* The light as a strength: 1 to HEIGHT_SHADE_LIGHT_LEVELS lit, -1 to
   -HEIGHT_SHADE_DARK_LEVELS shaded, 0 for level ground. */
static inline int heightShadeLevel(const uint8_t *heights, int x, int y) {
    int light = heightShadeLight(heights, x, y);
    int level;

    if (light == 0) return 0;
    if (light > 0) {
        level = (light + 1) / 2;
        return level > HEIGHT_SHADE_LIGHT_LEVELS ? HEIGHT_SHADE_LIGHT_LEVELS : level;
    }
    level = (1 - light) / 2;
    return -(level > HEIGHT_SHADE_DARK_LEVELS ? HEIGHT_SHADE_DARK_LEVELS : level);
}

static inline int heightShadeStep(int stepBlock) {
    return stepBlock > 0 ? stepBlock : HEIGHT_SHADE_DEFAULT_STEP;
}

/* What lies on the edge between two neighbouring squares of heights a and
   b: nothing, a contour, or a cliff with a on its low side or its high. */
#define HEIGHT_SHADE_EDGE_NONE       0
#define HEIGHT_SHADE_EDGE_CONTOUR    1
#define HEIGHT_SHADE_EDGE_CLIFF_LOW  2   /* a is the low side */
#define HEIGHT_SHADE_EDGE_CLIFF_HIGH 3   /* a is the high side */

static inline int heightShadeEdge(int a, int b, int stepBlock) {
    int step = heightShadeStep(stepBlock);

    if (b - a > step) return HEIGHT_SHADE_EDGE_CLIFF_LOW;
    if (a - b > step) return HEIGHT_SHADE_EDGE_CLIFF_HIGH;
    if (a / HEIGHT_SHADE_WALL != b / HEIGHT_SHADE_WALL) return HEIGHT_SHADE_EDGE_CONTOUR;
    return HEIGHT_SHADE_EDGE_NONE;
}

/* One square of a picture that gives each square a single pixel: the colour
   in *r, *g, *b is shaded by the slope, pulled towards tan where a contour
   runs along the square's east or south edge, and towards black where the
   square is at the foot of a cliff. Level ground with no edge is left as it
   came. */
static inline void heightShadePixel(const uint8_t *heights, int stepBlock,
                                    int x, int y,
                                    uint8_t *r, uint8_t *g, uint8_t *b) {
    int here, level, k, cr, cg, cb;
    bool contour = false;
    bool foot = false;
    static const int kDx[4] = { 1, 0, -1, 0 };
    static const int kDy[4] = { 0, 1, 0, -1 };

    if (heights == NULL) return;
    here = heightShadeAt(heights, x, y);
    level = heightShadeLevel(heights, x, y);
    for (k = 0; k < 4; k++) {
        int edge = heightShadeEdge(here, heightShadeAt(heights, x + kDx[k], y + kDy[k]),
                                   stepBlock);
        if (edge == HEIGHT_SHADE_EDGE_CLIFF_LOW) foot = true;
        if (edge == HEIGHT_SHADE_EDGE_CONTOUR && k < 2) contour = true;
    }
    if (level == 0 && !contour && !foot) return;

    cr = *r; cg = *g; cb = *b;
    if (level > 0) {
        int a = level * HEIGHT_SHADE_LIGHT_ALPHA;
        cr += (HEIGHT_SHADE_LIGHT_R - cr) * a / 255;
        cg += (HEIGHT_SHADE_LIGHT_G - cg) * a / 255;
        cb += (HEIGHT_SHADE_LIGHT_B - cb) * a / 255;
    } else if (level < 0) {
        int a = -level * HEIGHT_SHADE_DARK_ALPHA;
        cr -= cr * a / 255;
        cg -= cg * a / 255;
        cb -= cb * a / 255;
    }
    if (foot) {
        cr = cr * 35 / 100;
        cg = cg * 35 / 100;
        cb = cb * 35 / 100;
    } else if (contour) {
        cr = (cr * 70 + HEIGHT_SHADE_CONTOUR_R * 30) / 100;
        cg = (cg * 70 + HEIGHT_SHADE_CONTOUR_G * 30) / 100;
        cb = (cb * 70 + HEIGHT_SHADE_CONTOUR_B * 30) / 100;
    }
    *r = (uint8_t) cr;
    *g = (uint8_t) cg;
    *b = (uint8_t) cb;
}

/* What heightShadeDraw is told about the map it draws over. */
typedef struct {
    const uint8_t *heights;   /* NULL, the flat map: nothing is drawn */
    int            stepBlock; /* the game's height_step_block, or 0 */
    /* Squares to leave alone: where skipTiles[(x * 256) + y] == skipValue.
       The full screen map hands its memory here so ground the player has
       never seen stays black. NULL skips none. */
    const uint8_t *skipTiles;
    uint8_t        skipValue;
} HeightShade;

/* The rectangles of one draw, kept so each strength goes down in one call. */
#define HEIGHT_SHADE_BUCKET_CONTOUR (HEIGHT_SHADE_DARK_LEVELS + HEIGHT_SHADE_LIGHT_LEVELS)
#define HEIGHT_SHADE_BUCKET_CLIFF   (HEIGHT_SHADE_BUCKET_CONTOUR + 1)
#define HEIGHT_SHADE_BUCKET_BRINK   (HEIGHT_SHADE_BUCKET_CLIFF + 1)
#define HEIGHT_SHADE_BUCKETS        (HEIGHT_SHADE_BUCKET_BRINK + 1)

typedef struct {
    SDL_FRect *rects;
    uint8_t   *buckets;
    SDL_FRect *sorted;
    int        count;
    int        cap;
} HeightShadeBatch;

static inline void heightShadePush(HeightShadeBatch *batch, int bucket,
                                   float x, float y, float w, float h) {
    if (batch->count == batch->cap) {
        int        cap = batch->cap == 0 ? 1024 : batch->cap * 2;
        SDL_FRect *rects = (SDL_FRect *) SDL_realloc(batch->rects, sizeof(SDL_FRect) * (size_t) cap);
        uint8_t   *buckets;
        SDL_FRect *sorted;

        if (rects == NULL) return;
        batch->rects = rects;
        buckets = (uint8_t *) SDL_realloc(batch->buckets, (size_t) cap);
        if (buckets == NULL) return;
        batch->buckets = buckets;
        sorted = (SDL_FRect *) SDL_realloc(batch->sorted, sizeof(SDL_FRect) * (size_t) cap);
        if (sorted == NULL) return;
        batch->sorted = sorted;
        batch->cap = cap;
    }
    batch->rects[batch->count].x = x;
    batch->rects[batch->count].y = y;
    batch->rects[batch->count].w = w;
    batch->rects[batch->count].h = h;
    batch->buckets[batch->count] = (uint8_t) bucket;
    batch->count++;
}

/* Draws the shading, the contours and the cliff bands for the map squares
   left..right by top..bottom, both ends included. (originX, originY) is
   where the corner of map square 0,0 falls on the target, and a square is
   tileW by tileH pixels. Goes over terrain that is already drawn; leaves
   the renderer's blend mode and draw colour as it found them. Only on the
   thread that owns the renderer. */
static inline void heightShadeDraw(SDL_Renderer *renderer, const HeightShade *hs,
                                   int left, int top, int right, int bottom,
                                   float originX, float originY,
                                   float tileW, float tileH) {
    /* One batch for each file that draws: the storage is reused from frame
       to frame and lives as long as the program. */
    static HeightShadeBatch batch;
    int        starts[HEIGHT_SHADE_BUCKETS + 1];
    int        fill[HEIGHT_SHADE_BUCKETS];
    int        x, y, i, k;
    float      line, band;
    SDL_BlendMode wasBlend = SDL_BLENDMODE_NONE;
    Uint8      wasR = 0, wasG = 0, wasB = 0, wasA = 0;

    if (renderer == NULL || hs == NULL || hs->heights == NULL) return;
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > HEIGHT_SHADE_SIDE - 1) right = HEIGHT_SHADE_SIDE - 1;
    if (bottom > HEIGHT_SHADE_SIDE - 1) bottom = HEIGHT_SHADE_SIDE - 1;
    if (left > right || top > bottom) return;

    /* A contour is a sixteenth of a square wide and a cliff band three,
       neither thinner than a pixel. */
    line = tileW / 16.0f;
    if (line < 1.0f) line = 1.0f;
    band = tileW * 3.0f / 16.0f;
    if (band < 1.0f) band = 1.0f;
    if (band > tileW) band = tileW;

    batch.count = 0;
    for (x = left; x <= right; x++) {
        float sx = originX + (float) x * tileW;
        for (y = top; y <= bottom; y++) {
            float sy = originY + (float) y * tileH;
            int   here, level, east, south;

            if (hs->skipTiles != NULL &&
                hs->skipTiles[(x * HEIGHT_SHADE_SIDE) + y] == hs->skipValue) {
                continue;
            }
            here = heightShadeAt(hs->heights, x, y);
            level = heightShadeLevel(hs->heights, x, y);
            if (level < 0) {
                heightShadePush(&batch, -level - 1, sx, sy, tileW, tileH);
            } else if (level > 0) {
                heightShadePush(&batch, HEIGHT_SHADE_DARK_LEVELS + level - 1, sx, sy,
                                tileW, tileH);
            }

            /* The east and south edges belong to this square, so every edge
               in the picture is looked at once. A cliff's band is drawn in
               whichever of the two squares is the low one. */
            east = heightShadeEdge(here, heightShadeAt(hs->heights, x + 1, y),
                                   hs->stepBlock);
            if (x == HEIGHT_SHADE_SIDE - 1) east = HEIGHT_SHADE_EDGE_NONE;
            if (east == HEIGHT_SHADE_EDGE_CONTOUR) {
                heightShadePush(&batch, HEIGHT_SHADE_BUCKET_CONTOUR,
                                sx + tileW - line, sy, line, tileH);
            } else if (east == HEIGHT_SHADE_EDGE_CLIFF_LOW) {
                heightShadePush(&batch, HEIGHT_SHADE_BUCKET_CLIFF,
                                sx + tileW - band, sy, band, tileH);
                heightShadePush(&batch, HEIGHT_SHADE_BUCKET_BRINK,
                                sx + tileW, sy, line, tileH);
            } else if (east == HEIGHT_SHADE_EDGE_CLIFF_HIGH) {
                heightShadePush(&batch, HEIGHT_SHADE_BUCKET_CLIFF,
                                sx + tileW, sy, band, tileH);
                heightShadePush(&batch, HEIGHT_SHADE_BUCKET_BRINK,
                                sx + tileW - line, sy, line, tileH);
            }
            south = heightShadeEdge(here, heightShadeAt(hs->heights, x, y + 1),
                                    hs->stepBlock);
            if (y == HEIGHT_SHADE_SIDE - 1) south = HEIGHT_SHADE_EDGE_NONE;
            if (south == HEIGHT_SHADE_EDGE_CONTOUR) {
                heightShadePush(&batch, HEIGHT_SHADE_BUCKET_CONTOUR,
                                sx, sy + tileH - line, tileW, line);
            } else if (south == HEIGHT_SHADE_EDGE_CLIFF_LOW) {
                heightShadePush(&batch, HEIGHT_SHADE_BUCKET_CLIFF,
                                sx, sy + tileH - band, tileW, band);
                heightShadePush(&batch, HEIGHT_SHADE_BUCKET_BRINK,
                                sx, sy + tileH, tileW, line);
            } else if (south == HEIGHT_SHADE_EDGE_CLIFF_HIGH) {
                heightShadePush(&batch, HEIGHT_SHADE_BUCKET_CLIFF,
                                sx, sy + tileH, tileW, band);
                heightShadePush(&batch, HEIGHT_SHADE_BUCKET_BRINK,
                                sx, sy + tileH - line, tileW, line);
            }
        }
    }
    if (batch.count == 0) return;

    /* Sorted by strength, so each one is a single run of rectangles. */
    SDL_memset(starts, 0, sizeof(starts));
    for (i = 0; i < batch.count; i++) starts[batch.buckets[i] + 1]++;
    for (k = 0; k < HEIGHT_SHADE_BUCKETS; k++) {
        starts[k + 1] += starts[k];
        fill[k] = starts[k];
    }
    for (i = 0; i < batch.count; i++) {
        batch.sorted[fill[batch.buckets[i]]++] = batch.rects[i];
    }

    SDL_GetRenderDrawBlendMode(renderer, &wasBlend);
    SDL_GetRenderDrawColor(renderer, &wasR, &wasG, &wasB, &wasA);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    for (k = 0; k < HEIGHT_SHADE_BUCKETS; k++) {
        int n = starts[k + 1] - starts[k];

        if (n == 0) continue;
        if (k < HEIGHT_SHADE_DARK_LEVELS) {
            SDL_SetRenderDrawColor(renderer, 0, 0, 0,
                                   (Uint8) ((k + 1) * HEIGHT_SHADE_DARK_ALPHA));
        } else if (k < HEIGHT_SHADE_BUCKET_CONTOUR) {
            SDL_SetRenderDrawColor(renderer, HEIGHT_SHADE_LIGHT_R, HEIGHT_SHADE_LIGHT_G,
                                   HEIGHT_SHADE_LIGHT_B,
                                   (Uint8) ((k - HEIGHT_SHADE_DARK_LEVELS + 1) *
                                            HEIGHT_SHADE_LIGHT_ALPHA));
        } else if (k == HEIGHT_SHADE_BUCKET_CONTOUR) {
            SDL_SetRenderDrawColor(renderer, HEIGHT_SHADE_CONTOUR_R, HEIGHT_SHADE_CONTOUR_G,
                                   HEIGHT_SHADE_CONTOUR_B, 150);
        } else if (k == HEIGHT_SHADE_BUCKET_CLIFF) {
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 235);
        } else {
            SDL_SetRenderDrawColor(renderer, HEIGHT_SHADE_CONTOUR_R, HEIGHT_SHADE_CONTOUR_G,
                                   HEIGHT_SHADE_CONTOUR_B, 230);
        }
        SDL_RenderFillRects(renderer, batch.sorted + starts[k], n);
    }
    SDL_SetRenderDrawBlendMode(renderer, wasBlend);
    SDL_SetRenderDrawColor(renderer, wasR, wasG, wasB, wasA);
}

/* The classic view's call: the back buffer's squares, placed the way
   mapViewDrawTiles places them. (bufferLeft, bufferTop) is the map square
   the back buffer's square 0,0 holds, and cols by rows its size; the other
   arguments are the ones mapViewDrawTiles is given. */
static inline void heightShadeDrawBuffer(SDL_Renderer *renderer, const HeightShade *hs,
                                         int bufferLeft, int bufferTop,
                                         int cols, int rows,
                                         int originX, int originY,
                                         int tileW, int tileH,
                                         int edgeX, int edgeY) {
    float zeroX = (float) (originX - tileW - edgeX) - (float) bufferLeft * (float) tileW;
    float zeroY = (float) (originY - tileH - edgeY) - (float) bufferTop * (float) tileH;

    heightShadeDraw(renderer, hs, bufferLeft, bufferTop, bufferLeft + cols - 1,
                    bufferTop + rows - 1, zeroX, zeroY, (float) tileW, (float) tileH);
}

#ifdef __cplusplus
}
#endif

#endif /* HEIGHT_SHADE_H */
