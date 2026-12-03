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
 *Name:          Map Preview Starts
 *Filename:      map_preview_starts.c
 *Purpose:
 *  See map_preview_starts.h.
 *********************************************************/

#include "map_preview_starts.h"

#include <math.h>
#include <string.h>

#include "tilenum.h"
#include "types.h"      /* MAP_ARRAY_SIZE */

void mapPreviewStartTanks(const MapPreviewStart *starts, int count,
                          screenTanks *out) {
  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof(*out));
  if (starts == NULL) {
    return;
  }
  for (int i = 0; i < count && i < MAX_TANKS; i++) {
    screenPosTank *t = &out->pos[out->numTanksScreen++];
    BYTE dir = (BYTE)(starts[i].dir & 15);
    /* A tank arriving at a start stands on the middle of its square, and
       the list gives a tank by its picture's corner, half a square before
       its middle: the square's own corner. */
    t->mx = starts[i].x;
    t->my = starts[i].y;
    t->angle = (BYTE)(dir * 16);
    t->frame = (BYTE)(TANK_GOOD_ADD + TANK_BOAT_ADD + dir);
    t->playerNum = (BYTE)i;
  }
}

bool mapPreviewShows3dLoading(bool chosen3d, bool can3d, bool haveMap,
                              bool showing3d) {
  return chosen3d && can3d && haveMap && !showing3d;
}

int mapPreviewEdgeMineMarks(uint8_t *marks, uint8_t bit) {
  int count = 0;
  if (marks == NULL) {
    return 0;
  }
  for (int x = 0; x < MAP_ARRAY_SIZE; x++) {
    for (int y = 0; y < MAP_ARRAY_SIZE; y++) {
      bool ring = x <= MAP_MINE_EDGE_LEFT || x >= MAP_MINE_EDGE_RIGHT ||
                  y <= MAP_MINE_EDGE_TOP || y >= MAP_MINE_EDGE_BOTTOM;
      marks[x * MAP_ARRAY_SIZE + y] = ring ? bit : 0;
      count += ring ? 1 : 0;
    }
  }
  return count;
}

/* Whether a label at (x, y), w by h, overlaps the rectangle r. */
static bool labelOverlaps(float x, float y, float w, float h,
                          const float r[4]) {
  return r != NULL && x < r[2] && x + w > r[0] && y < r[3] && y + h > r[1];
}

/* Keeps a label w by h inside a picture pictureW by pictureH. */
static void labelKeepIn(float *x, float *y, float w, float h, float pictureW,
                        float pictureH) {
  if (*x > pictureW - w) *x = pictureW - w;
  if (*y > pictureH - h) *y = pictureH - h;
  if (*x < 0.0f) *x = 0.0f;
  if (*y < 0.0f) *y = 0.0f;
}

void mapPreviewStartLabelPlace(float cx, float cy, float towardX,
                               float towardY, float ringR, float textW,
                               float textH, float pictureW, float pictureH,
                               const float avoid[4], float *outX,
                               float *outY) {
  float dx = towardX - cx, dy = towardY - cy;
  float length = sqrtf(dx * dx + dy * dy);
  float ux = 0.0f, uy = -1.0f;
  float x = 0.0f, y = 0.0f;
  if (length >= MAP_PREVIEW_LABEL_TOWARD_LEAST) {
    ux = dx / length;
    uy = dy / length;
  }
  /* Far enough along the way that the whole label is past the ring: its
     middle as far again as the label reaches back towards the ring. */
  float reach = ringR + MAP_PREVIEW_LABEL_GAP + fabsf(ux) * textW * 0.5f +
                fabsf(uy) * textH * 0.5f;
  for (int side = 1; side >= -1; side -= 2) {
    x = cx + ux * reach * (float)side - textW * 0.5f;
    y = cy + uy * reach * (float)side - textH * 0.5f;
    labelKeepIn(&x, &y, textW, textH, pictureW, pictureH);
    if (!labelOverlaps(x, y, textW, textH, avoid)) {
      break;
    }
  }
  if (labelOverlaps(x, y, textW, textH, avoid)) {
    /* Neither side is clear of the buttons: under them. */
    y = avoid[3] + MAP_PREVIEW_LABEL_GAP;
    labelKeepIn(&x, &y, textW, textH, pictureW, pictureH);
  }
  if (outX != NULL) *outX = x;
  if (outY != NULL) *outY = y;
}
