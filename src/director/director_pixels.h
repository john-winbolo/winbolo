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
 *Name:          Director Pixels
 *Filename:      director_pixels.h
 *Purpose:
 *  The pixel work a director script's run does on a
 *  picture after the view is read back: a picture placed
 *  at any size and place, text masks, the soft edge round
 *  text, bands, fades and cross-fades. Plain C on the
 *  processor, no window or graphics card, so the same
 *  input gives the same bytes whichever renderer drew the
 *  view, and it is unit tested.
 *
 *  A picture here is 8-bit RGB, three bytes a pixel, rows
 *  `pitch` bytes apart.
 *********************************************************/

#ifndef DIRECTOR_PIXELS_H
#define DIRECTOR_PIXELS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LvDirPic {
  uint8_t *px;
  int      w, h, pitch;
} LvDirPic;

/* Puts src (sw x sh pixels, `bytes` 3 for RGB or 4 for RGBA with its own
 * transparency, rows spitch apart) into dst with its top left corner at x0 y0
 * and each of its pixels `scale` dst pixels across, and over it alpha (0 to
 * 1). Each dst pixel gets the average of the src area it covers, a pixel at
 * the picture's edge the share it covers, so the picture can be any size and
 * at any fraction of a pixel: it moves and grows smoothly. At scale 1 on
 * whole pixels each pixel is copied exactly. False when out of memory, or
 * when bytes is not 3 or 4 or spitch is less than a row of sw pixels. */
bool lvDirPixPlace(LvDirPic *dst, const uint8_t *src, int sw, int sh, int spitch, int bytes,
                   double x0, double y0, double scale, float alpha);

/* Paints colour into dst through mask (mw x mh coverage, 0 to 1) at left
 * top, each pixel by its coverage times opacity. */
void lvDirPixMask(LvDirPic *dst, const float *mask, int mw, int mh, int left, int top,
                  const uint8_t colour[3], float opacity);

/* The most pixels a text's edge is grown by, and blurred by. Growing costs
 * the mask's pixels times the radius squared, so a large edge on large text
 * (outline 0.3 on text half the height of a 1080 picture is 160 pixels) would
 * take minutes; 32 pixels is several times the default edge on any text up to
 * a 2160 picture's height (0.07 of 0.06 of 2160 is 9 pixels). */
#define LV_DIR_HALO_PX_MAX 32.0f

/* The soft edge round a mask: out (w x h) is the mask grown by radius
 * pixels with round, smooth ends, then blurred by about soft pixels. Each is
 * LV_DIR_HALO_PX_MAX at most. */
void lvDirPixHalo(const float *mask, int w, int h, float radius, float soft, float *out);

/* Paints colour over the rectangle at opacity, cut to dst. */
void lvDirPixFill(LvDirPic *dst, int left, int top, int w, int h, const uint8_t colour[3],
                  float opacity);

/* Each pixel becomes num/den of itself and the rest colour, to the nearest
 * whole value. */
void lvDirPixFade(LvDirPic *dst, const uint8_t colour[3], int num, int den);

/* Each pixel of a becomes num/den of b's and the rest a's own, to the
 * nearest whole value; a and b the same size. */
void lvDirPixCross(LvDirPic *a, const LvDirPic *b, int num, int den);

/* The backing behind the status column and the newswire, as the game's
 * OVERVIEW_HUD_BACK_ALPHA (sdl3draw.c), and the newswire's transparency in
 * percent, as its OVERVIEW_NEWS_TRANSPARENCY_DEFAULT. */
#define LV_DIR_HUD_BACK_ALPHA        160
#define LV_DIR_HUD_NEWS_TRANSPARENCY 30

struct OverviewHudLayout;

/* The game's panels round its full screen map (sdl3draw.c's in-window map
 * overview) laid over dst at alpha (0 to 1): the status column's dark backing
 * and the newswire's, a grey frame round the column, the build strip and the
 * newswire, the ridge between the base and tank bars, and the pieces of the
 * classic window `classic` (its 515x325 layout drawn `zoom` pixels a pixel)
 * cut and laid where lay puts them, lay being overviewHudLayout's for dst's
 * size. The column's pieces and frames are solid, the newswire's piece and
 * frame at its transparency, each piece sized with a Lanczos filter. The
 * panels are made whole first and then laid over dst at alpha, so where a
 * piece covers the backing only the piece shows through. False when out of
 * memory. */
bool lvDirPixHud(LvDirPic *dst, const LvDirPic *classic, int zoom,
                 const struct OverviewHudLayout *lay, float alpha);

#ifdef __cplusplus
}
#endif

#endif /* DIRECTOR_PIXELS_H */
