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
 *Name:          Hint draw
 *Filename:      hint_draw.c
 *Purpose:
 *  Draws the on-screen hints over a view. See hint_draw.h.
 *********************************************************/

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "hint_draw.h"
#include "gfx_settings.h"
#include "../lang.h"

/* How solid every hint is drawn: its marks, its words and the plates under
 * them. The strengths below are what each would be at 1. */
#define HINT_OPACITY 0.5f

/* How solid the circle of a pillbox as angry as it gets is drawn. One less
 * angry lies between the two, by how angry it is. */
#define HINT_OPACITY_ANGRY 0.6f

/* How many straight pieces a pillbox's circle is drawn in. */
#define HINT_RING_PIECES 96

/* The shot line's dashes, in map squares, and how far from the tank's
 * middle the line starts, so the tank itself is left clear. */
#define HINT_DASH_ON     0.30f
#define HINT_DASH_OFF    0.20f
#define HINT_SHOT_START  0.65f

/* How tall the words are, as a part of a square, and the least in pixels. */
#define HINT_WORDS_SQUARE_PART 0.47f
#define HINT_WORDS_MIN_PX      13.0f

/* The same for the row along the bottom of a small view. */
#define HINT_STRIP_SQUARE_PART 0.36f
#define HINT_STRIP_MIN_PX      12.0f

/* The smallest square, in pixels, a view may have and still be given the
 * words. */
#define HINT_WORDS_MIN_UNIT_PX 14.0f

/* The words kept as textures. */
#define HINT_LABELS_MAX 12

typedef struct HintColour {
    Uint8 r, g, b, a;
} HintColour;

static const HintColour kRing       = { 255, 84, 64, 235 };
static const HintColour kShotHit    = { 96, 232, 112, 240 };
static const HintColour kShotStop   = { 255, 84, 64, 240 };
static const HintColour kShotOut    = { 236, 236, 236, 170 };
static const HintColour kBlock      = { 88, 204, 255, 240 };
static const HintColour kStand      = { 255, 255, 255, 235 };
static const HintColour kShade      = { 0, 0, 0, 110 };

typedef struct HintLabel {
    char         text[96];
    TTF_Font    *font;
    SDL_Texture *tex;
    float        w, h;
} HintLabel;

static HintSet       s_set;
static bool          s_valid       = false;
static Uint32        s_refreshMs   = 0;
static Uint32        s_blockerMs   = 0;
static bool          s_haveBlocker = false;
static float         s_ringShown[MAX_PILLS];
static HintHeat      s_heat;
static HintLabel     s_labels[HINT_LABELS_MAX];
static int           s_labelNext   = 0;
static SDL_Renderer *s_labelRenderer = NULL;

/* Holds each ring's strength back so that none comes up faster than
 * HINT_DRAW_RING_FADE_MS allows. shown keeps what each pillbox's ring was last
 * drawn at; a pillbox with no ring in the set starts again from nothing. A
 * ring going down is not held back. */
static void hintEaseRings(HintSet *set, float shown[MAX_PILLS],
                          Uint32 elapsedMs) {
    float next[MAX_PILLS];
    float step = (float) elapsedMs / (float) HINT_DRAW_RING_FADE_MS;
    int   i;

    memset(next, 0, sizeof(next));
    for (i = 0; i < set->ringCount; i++) {
        HintRing *ring = &set->rings[i];
        float     most = shown[ring->pill] + step;
        if (ring->strength > most) ring->strength = most;
        next[ring->pill] = ring->strength;
    }
    memcpy(shown, next, sizeof(next));
}

void hintDrawRefresh(struct ClientSim *cs, Uint32 nowMs) {
    unsigned parts = HINT_PART_RINGS | HINT_PART_SHOT;
    /* Nothing was up before the first refresh of a tank's life. */
    Uint32   elapsedMs = s_valid ? nowMs - s_refreshMs : 0;

    if (!gfxGetHints() || cs == NULL) {
        s_valid       = false;
        s_haveBlocker = false;
        memset(s_ringShown, 0, sizeof(s_ringShown));
        memset(&s_heat, 0, sizeof(s_heat));
        return;
    }
    if (!s_valid || !s_haveBlocker ||
        nowMs - s_blockerMs >= (Uint32) HINT_DRAW_BLOCKER_MS) {
        parts |= HINT_PART_BLOCKERS;
        s_blockerMs   = nowMs;
        s_haveBlocker = true;
    }
    if (!s_valid) memset(&s_set, 0, sizeof(s_set));
    s_valid     = clientHintsBuild(cs, parts, &s_heat, &s_set);
    hintEaseRings(&s_set, s_ringShown, elapsedMs);
    s_refreshMs = nowMs;
    if (!s_valid) s_haveBlocker = false;
}

const HintSet *hintDrawCurrent(Uint32 nowMs) {
    if (!gfxGetHints() || !s_valid) return NULL;
    if (nowMs - s_refreshMs > (Uint32) HINT_DRAW_STALE_MS) return NULL;
    return &s_set;
}

void hintDrawFlush(void) {
    int i;
    for (i = 0; i < HINT_LABELS_MAX; i++) {
        if (s_labels[i].tex != NULL) SDL_DestroyTexture(s_labels[i].tex);
    }
    memset(s_labels, 0, sizeof(s_labels));
    s_labelNext     = 0;
    s_labelRenderer = NULL;
}

/* ------------------------------------------------------------------ */

static bool hintPoint(const HintDrawView *v, float mapX, float mapY, float *sx,
                      float *sy) {
    if (!v->project(v->ctx, mapX, mapY, sx, sy)) return false;
    *sx += v->offX;
    *sy += v->offY;
    return true;
}

/* A strength from 0 to 255 as it is drawn. */
static Uint8 hintAlpha(Uint8 a) {
    return (Uint8) ((float) a * HINT_OPACITY + 0.5f);
}

static float hintLineWidth(const HintDrawView *v) {
    float w = v->unitPx / 14.0f;
    return w < 2.0f ? 2.0f : w;
}

/* One straight piece between two points of the picture, as a quad, drawn as
 * solid as opacity says. */
static void hintSegmentPxAt(SDL_Renderer *r, float ax, float ay, float bx,
                            float by, float width, HintColour c,
                            float opacity) {
    SDL_Vertex  vtx[4];
    int         idx[6] = { 0, 1, 2, 2, 1, 3 };
    float       dx = bx - ax, dy = by - ay;
    float       len = sqrtf(dx * dx + dy * dy);
    float       nx, ny;
    SDL_FColor  col;
    int         i;

    if (len < 0.01f) return;
    nx = -dy / len * width * 0.5f;
    ny = dx / len * width * 0.5f;
    col.r = (float) c.r / 255.0f;
    col.g = (float) c.g / 255.0f;
    col.b = (float) c.b / 255.0f;
    col.a = (float) c.a * opacity / 255.0f;
    vtx[0].position.x = ax + nx; vtx[0].position.y = ay + ny;
    vtx[1].position.x = ax - nx; vtx[1].position.y = ay - ny;
    vtx[2].position.x = bx + nx; vtx[2].position.y = by + ny;
    vtx[3].position.x = bx - nx; vtx[3].position.y = by - ny;
    for (i = 0; i < 4; i++) {
        vtx[i].color       = col;
        vtx[i].tex_coord.x = 0.0f;
        vtx[i].tex_coord.y = 0.0f;
    }
    SDL_RenderGeometry(r, NULL, vtx, 4, idx, 6);
}

static void hintSegmentPx(SDL_Renderer *r, float ax, float ay, float bx,
                          float by, float width, HintColour c) {
    hintSegmentPxAt(r, ax, ay, bx, by, width, c, HINT_OPACITY);
}

/* A straight piece between two points of the map, with a dark edge under
 * it so it reads on grass as well as on water. */
static void hintSegment(const HintDrawView *v, float ax, float ay, float bx,
                        float by, float width, HintColour c) {
    float sax, say, sbx, sby;
    if (!hintPoint(v, ax, ay, &sax, &say)) return;
    if (!hintPoint(v, bx, by, &sbx, &sby)) return;
    hintSegmentPx(v->r, sax, say, sbx, sby, width + 2.0f, kShade);
    hintSegmentPx(v->r, sax, say, sbx, sby, width, c);
}

/* A colour at a part of its strength. */
static HintColour hintFaded(HintColour c, float strength) {
    c.a = (Uint8) ((float) c.a * strength);
    return c;
}

static void hintRing(const HintDrawView *v, const HintRing *ring) {
    HintColour c = hintFaded(kRing, ring->strength);
    HintColour shade = hintFaded(kShade, ring->strength);
    float      opacity = HINT_OPACITY +
                         (HINT_OPACITY_ANGRY - HINT_OPACITY) * ring->anger;
    /* A ring the tank is inside is drawn thicker. */
    float      width = hintLineWidth(v) * (ring->inside ? 1.5f : 1.0f);
    float      px[HINT_RING_PIECES + 1], py[HINT_RING_PIECES + 1];
    bool       ok[HINT_RING_PIECES + 1];
    int        i;

    for (i = 0; i <= HINT_RING_PIECES; i++) {
        float a = (float) i * (2.0f * 3.14159265f / (float) HINT_RING_PIECES);
        ok[i] = hintPoint(v, ring->mapX + cosf(a) * ring->radius,
                          ring->mapY + sinf(a) * ring->radius, &px[i], &py[i]);
    }
    /* The dark edge all the way round first, so no piece's edge lies over
     * its neighbour's colour. */
    for (i = 0; i < HINT_RING_PIECES; i++) {
        if (ok[i] && ok[i + 1]) {
            hintSegmentPxAt(v->r, px[i], py[i], px[i + 1], py[i + 1],
                            width + 2.0f, shade, opacity);
        }
    }
    for (i = 0; i < HINT_RING_PIECES; i++) {
        if (ok[i] && ok[i + 1]) {
            hintSegmentPxAt(v->r, px[i], py[i], px[i + 1], py[i + 1], width, c,
                            opacity);
        }
    }
}

/* A map square: its outline, and a wash of the colour over it. */
static void hintSquare(const HintDrawView *v, int mx, int my, HintColour c,
                       Uint8 fillAlpha) {
    float      cx[4], cy[4];
    float      width = hintLineWidth(v) * 1.4f;
    float      in = 0.06f; /* the outline sits just inside the square */
    float      x0 = (float) mx + in, y0 = (float) my + in;
    float      x1 = (float) mx + 1.0f - in, y1 = (float) my + 1.0f - in;
    int        i;

    if (!hintPoint(v, x0, y0, &cx[0], &cy[0])) return;
    if (!hintPoint(v, x1, y0, &cx[1], &cy[1])) return;
    if (!hintPoint(v, x1, y1, &cx[2], &cy[2])) return;
    if (!hintPoint(v, x0, y1, &cx[3], &cy[3])) return;
    if (fillAlpha > 0) {
        SDL_Vertex vtx[4];
        int        idx[6] = { 0, 1, 2, 0, 2, 3 };
        for (i = 0; i < 4; i++) {
            vtx[i].position.x  = cx[i];
            vtx[i].position.y  = cy[i];
            vtx[i].color.r     = (float) c.r / 255.0f;
            vtx[i].color.g     = (float) c.g / 255.0f;
            vtx[i].color.b     = (float) c.b / 255.0f;
            vtx[i].color.a     = (float) hintAlpha(fillAlpha) / 255.0f;
            vtx[i].tex_coord.x = 0.0f;
            vtx[i].tex_coord.y = 0.0f;
        }
        SDL_RenderGeometry(v->r, NULL, vtx, 4, idx, 6);
    }
    for (i = 0; i < 4; i++) {
        int n = (i + 1) & 3;
        hintSegmentPx(v->r, cx[i], cy[i], cx[n], cy[n], width + 2.0f, kShade);
    }
    for (i = 0; i < 4; i++) {
        int n = (i + 1) & 3;
        hintSegmentPx(v->r, cx[i], cy[i], cx[n], cy[n], width, c);
    }
}

/* A dashed line between two points of the map. The dashes run towards the
 * far end, a square in about a second, when march is set. */
static void hintDashes(const HintDrawView *v, float ax, float ay, float bx,
                       float by, HintColour c, bool march, Uint32 nowMs) {
    float dx = bx - ax, dy = by - ay;
    float len = sqrtf(dx * dx + dy * dy);
    float period = HINT_DASH_ON + HINT_DASH_OFF;
    float phase = march ? fmodf((float) (nowMs % 100000u) / 1000.0f, period) : 0.0f;
    float width = hintLineWidth(v);
    float t;

    if (len < 0.05f) return;
    dx /= len;
    dy /= len;
    for (t = phase - period; t < len; t += period) {
        float t0 = t < 0.0f ? 0.0f : t;
        float t1 = t + HINT_DASH_ON;
        if (t1 > len) t1 = len;
        if (t1 <= t0) continue;
        hintSegment(v, ax + dx * t0, ay + dy * t0, ax + dx * t1, ay + dy * t1,
                    width, c);
    }
}

static const HintLabel *hintLabelFor(const HintDrawView *v, const char *text) {
    SDL_Color    white = { 255, 255, 255, 255 };
    SDL_Surface *surf;
    HintLabel   *slot;
    int          i;

    if (v->font == NULL || text == NULL || text[0] == '\0') return NULL;
    if (s_labelRenderer != v->r) {
        hintDrawFlush();
        s_labelRenderer = v->r;
    }
    for (i = 0; i < HINT_LABELS_MAX; i++) {
        if (s_labels[i].tex != NULL && s_labels[i].font == v->font &&
            strcmp(s_labels[i].text, text) == 0) {
            return &s_labels[i];
        }
    }
    surf = TTF_RenderText_Blended(v->font, text, 0, white);
    if (surf == NULL) return NULL;
    slot = &s_labels[s_labelNext];
    s_labelNext = (s_labelNext + 1) % HINT_LABELS_MAX;
    if (slot->tex != NULL) SDL_DestroyTexture(slot->tex);
    memset(slot, 0, sizeof(*slot));
    slot->tex = SDL_CreateTextureFromSurface(v->r, surf);
    if (slot->tex != NULL) {
        slot->w    = (float) surf->w;
        slot->h    = (float) surf->h;
        slot->font = v->font;
        SDL_strlcpy(slot->text, text, sizeof(slot->text));
        SDL_SetTextureBlendMode(slot->tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(slot->tex, SDL_SCALEMODE_LINEAR);
    }
    SDL_DestroySurface(surf);
    return slot->tex != NULL ? slot : NULL;
}

/* Words on a dark plate with an edge of the hint's colour, centred on a
 * point of the map and lifted clear of it by a part of a square. */
static void hintWords(const HintDrawView *v, float mapX, float mapY, float lift,
                      const char *text, HintColour c) {
    const HintLabel *label = hintLabelFor(v, text);
    float            sx, sy, padX, padY, tw, th;
    SDL_FRect        plate, dst;

    if (label == NULL) return;
    if (!hintPoint(v, mapX, mapY, &sx, &sy)) return;
    /* The face is the message bar's, opened for the window's zoom. The
     * words are drawn at a set part of a square instead, and never smaller
     * than can be read. */
    th = v->unitPx * HINT_WORDS_SQUARE_PART;
    if (th < HINT_WORDS_MIN_PX) th = HINT_WORDS_MIN_PX;
    tw   = label->w * th / label->h;
    padX = th * 0.35f;
    padY = th * 0.12f;
    plate.w = tw + padX * 2.0f;
    plate.h = th + padY * 2.0f;
    plate.x = floorf(sx - plate.w * 0.5f);
    plate.y = floorf(sy - lift * v->unitPx - plate.h * 0.5f);
    SDL_SetRenderDrawBlendMode(v->r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(v->r, 12, 14, 18, hintAlpha(215));
    SDL_RenderFillRect(v->r, &plate);
    SDL_SetRenderDrawColor(v->r, c.r, c.g, c.b, hintAlpha(255));
    SDL_RenderRect(v->r, &plate);
    dst.x = plate.x + padX;
    dst.y = plate.y + padY;
    dst.w = tw;
    dst.h = th;
    SDL_SetTextureColorMod(label->tex, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(label->tex, hintAlpha(255));
    SDL_RenderTexture(v->r, label->tex, NULL, &dst);
}

/* The words in one row along the bottom of the picture, each in the colour of
 * its square. Either may be NULL. */
static void hintStrip(const HintDrawView *v, const char *build,
                      const char *stand) {
    char             buildText[96], standText[96];
    const HintLabel *label[2];
    HintColour       col[2] = { kBlock, kStand };
    SDL_FRect        plate, dst;
    float            th, gap, padX, padY, total = 0.0f, tw[2] = { 0.0f, 0.0f };
    int              i, shown = 0;

    SDL_strlcpy(buildText, build != NULL ? build : "", sizeof(buildText));
    SDL_strlcpy(standText, stand != NULL ? stand : "", sizeof(standText));
    label[0] = hintLabelFor(v, buildText);
    label[1] = hintLabelFor(v, standText);
    th = v->unitPx * HINT_STRIP_SQUARE_PART;
    if (th < HINT_STRIP_MIN_PX) th = HINT_STRIP_MIN_PX;
    for (i = 0; i < 2; i++) {
        if (label[i] == NULL) continue;
        tw[i] = label[i]->w * th / label[i]->h;
        total += tw[i];
        shown++;
    }
    if (shown == 0) return;
    gap  = shown > 1 ? th * 1.2f : 0.0f;
    padX = th * 0.5f;
    padY = th * 0.12f;
    /* A long translation is shrunk to the picture's width. */
    if (total + gap + padX * 2.0f > v->strip->w) {
        float k = v->strip->w / (total + gap + padX * 2.0f);
        th *= k; gap *= k; padX *= k; padY *= k; total *= k;
        tw[0] *= k;
        tw[1] *= k;
    }
    plate.w = total + gap + padX * 2.0f;
    plate.h = th + padY * 2.0f;
    plate.x = floorf(v->strip->x + (v->strip->w - plate.w) * 0.5f);
    plate.y = floorf(v->strip->y + v->strip->h - plate.h - th * 0.25f);
    SDL_SetRenderDrawBlendMode(v->r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(v->r, 12, 14, 18, hintAlpha(170));
    SDL_RenderFillRect(v->r, &plate);
    dst.x = plate.x + padX;
    dst.y = plate.y + padY;
    dst.h = th;
    for (i = 0; i < 2; i++) {
        if (label[i] == NULL) continue;
        dst.w = tw[i];
        SDL_SetTextureColorMod(label[i]->tex, col[i].r, col[i].g, col[i].b);
        SDL_SetTextureAlphaMod(label[i]->tex, hintAlpha(255));
        SDL_RenderTexture(v->r, label[i]->tex, NULL, &dst);
        dst.x += tw[i] + gap;
    }
}

static HintColour hintShotColour(HintStop stop) {
    switch (stop) {
        case HINT_STOP_ENEMY_PILL:
        case HINT_STOP_ENEMY_BASE: return kShotHit;
        case HINT_STOP_RANGE:      return kShotOut;
        default:                   return kShotStop;
    }
}

static const char *hintBuildWords(HintBuild build, int wallTrees) {
    switch (build) {
        case HINT_BUILD_NEED_TREES: {
            MessageArgs args;
            memset(&args, 0, sizeof(args));
            args.number = wallTrees;
            return langGetTextFmt(STR_HINT_BUILD_NEED_TREES, &args);
        }
        case HINT_BUILD_PILL:      return langGetText(STR_HINT_BUILD_PILL);
        case HINT_BUILD_WALL:      return langGetText(STR_HINT_BUILD_WALL);
        case HINT_BUILD_TWO_WALLS: return langGetText(STR_HINT_BUILD_TWO_WALLS);
        default:                   return NULL;
    }
}

/* A colour with its strength cut, for the second blocker offered. */
static HintColour hintDim(HintColour c, bool dim) {
    return dim ? hintFaded(c, 0.55f) : c;
}

void hintDrawRender(const HintDrawView *view, const HintSet *set,
                    unsigned layers, Uint32 nowMs) {
    SDL_BlendMode oldBlend = SDL_BLENDMODE_NONE;
    int           i;

    if (view == NULL || set == NULL || view->r == NULL || view->project == NULL) {
        return;
    }
    SDL_GetRenderDrawBlendMode(view->r, &oldBlend);
    SDL_SetRenderDrawBlendMode(view->r, SDL_BLENDMODE_BLEND);

    if (layers & HINT_DRAW_GROUND) {
        for (i = 0; i < set->ringCount; i++) {
            hintRing(view, &set->rings[i]);
        }
        for (i = set->blockerCount - 1; i >= 0; i--) {
            const HintBlocker *b = &set->blockers[i];
            bool               dim = i > 0;
            if (b->build != HINT_BUILD_NONE) {
                hintSquare(view, b->blockMX, b->blockMY, hintDim(kBlock, dim),
                           dim ? 50 : 110);
            }
            hintSquare(view, b->standMX, b->standMY, hintDim(kStand, dim),
                       dim ? 30 : 70);
            if (!dim) {
                hintDashes(view, b->standX, b->standY, b->aimX, b->aimY, kStand,
                           false, nowMs);
                /* A cross where to stop, when it is not the middle. */
                if (fabsf(b->standX - (float) b->standMX - 0.5f) > 0.01f ||
                    fabsf(b->standY - (float) b->standMY - 0.5f) > 0.01f) {
                    float arm = 0.14f;
                    float w = hintLineWidth(view);
                    hintSegment(view, b->standX - arm, b->standY - arm,
                                b->standX + arm, b->standY + arm, w, kStand);
                    hintSegment(view, b->standX - arm, b->standY + arm,
                                b->standX + arm, b->standY - arm, w, kStand);
                }
            }
        }
        if (set->shot.valid) {
            HintColour c = hintShotColour(set->shot.stop);
            float      dx = set->shot.toX - set->shot.fromX;
            float      dy = set->shot.toY - set->shot.fromY;
            float      len = sqrtf(dx * dx + dy * dy);
            if (len > HINT_SHOT_START) {
                hintDashes(view, set->shot.fromX + dx / len * HINT_SHOT_START,
                           set->shot.fromY + dy / len * HINT_SHOT_START,
                           set->shot.toX, set->shot.toY, c, true, nowMs);
            }
            if (set->shot.stop != HINT_STOP_RANGE) {
                hintSquare(view, set->shot.stopMX, set->shot.stopMY, c, 0);
            } else {
                /* A shell that runs out: a small cross where it lands. */
                float arm = 0.18f;
                float w = hintLineWidth(view);
                hintSegment(view, set->shot.toX - arm, set->shot.toY - arm,
                            set->shot.toX + arm, set->shot.toY + arm, w, c);
                hintSegment(view, set->shot.toX - arm, set->shot.toY + arm,
                            set->shot.toX + arm, set->shot.toY - arm, w, c);
            }
        }
    }

    /* No words on a view whose squares are smaller than the words would
     * be, as the 3D view's corner map: the marks alone are drawn there. */
    if ((layers & HINT_DRAW_WORDS) && view->strip != NULL) {
        if (set->blockerCount > 0) {
            hintStrip(view, hintBuildWords(set->blockers[0].build, set->wallTrees),
                      langGetText(STR_HINT_STAND));
        }
    } else if ((layers & HINT_DRAW_WORDS) && view->unitPx >= HINT_WORDS_MIN_UNIT_PX) {
        /* The first blocker offered is the one named. */
        if (set->blockerCount > 0) {
            const HintBlocker *b = &set->blockers[0];
            /* Below a blocker that is level with the pillbox or south of
             * it, so the words on the pillbox's own square, which go above,
             * are not covered. */
            hintWords(view, (float) b->blockMX + 0.5f, (float) b->blockMY + 0.5f,
                      b->blockMY < b->targetMY ? 0.85f : -0.85f,
                      hintBuildWords(b->build, set->wallTrees), kBlock);
            hintWords(view, (float) b->standMX + 0.5f, (float) b->standMY + 0.5f,
                      -0.85f, langGetText(STR_HINT_STAND), kStand);
        }
    }
    SDL_SetRenderDrawBlendMode(view->r, oldBlend);
}
