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
 *Name:          Scene Feed
 *Filename:      lv_scene_feed.h
 *Purpose:
 *  The whole replayed world at one moment, as plain bytes:
 *  every square's tile, and every tank, builder, shell and
 *  explosion with a whole-map position. The viewer's 3D
 *  view is drawn from it.
 *
 *  The viewer's own lists share their type names with the
 *  game's and differ in layout, so the file that fills this
 *  (screen.c) and the one that reads it (game_view3d.c)
 *  cannot include each other's headers. This one names
 *  neither side's types and both include it.
 *********************************************************/

#ifndef LV_SCENE_FEED_H
#define LV_SCENE_FEED_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LV_SCENE_MAP        256
#define LV_SCENE_MAX_TANKS  16
#define LV_SCENE_MAX_THINGS 256
#define LV_SCENE_NAME_LEN   64
#define LV_SCENE_MAX_ITEMS  32  /* every pillbox and base there can be */
#define LV_SCENE_NO_UNDER   0xFF /* LvSceneFeed::under where there is no
                                    pillbox: the map memory's unseen */

/* A tank as the 2D map draws it: mx/my and the offsets are the picture's top
 * left corner, half a square before the tank's centre, and frame carries the
 * facing, the boat and whose side it is on as the game's tank frames do. */
typedef struct LvSceneTank {
  uint8_t mx, my;     /* map square */
  uint8_t px, py;     /* 0..15 inside it */
  uint8_t wx, wy;     /* 0..255 inside it */
  uint8_t angle;      /* 0..255 facing */
  uint8_t frame;
  uint8_t slot;       /* player number */
  uint8_t colour;     /* the team's palette entry (lv_screenTeamColour) */
  char    name[LV_SCENE_NAME_LEN];
  float   damage;     /* how much of its armour it has lost as the recording
                         states it, 0 whole .. 1 none left, or below 0 when
                         the recording does not say */
} LvSceneTank;

/* A pillbox or base on the map in the colour the 2D map draws it in with
 * team colours on: its team's palette entry (lv_screenTeamColour), and for
 * a pillbox nobody holds the dialog's Neutral entry. A base nobody holds is
 * drawn as the game draws a neutral base, dead or not, and has no entry. */
typedef struct LvSceneItem {
  uint8_t mx, my;      /* map square */
  uint8_t colour;      /* the palette entry */
  uint8_t neutralBase; /* 1 for a base nobody holds; colour is not used */
} LvSceneItem;

/* A builder, a shell or an explosion, with the game's frame numbers. */
typedef struct LvSceneThing {
  uint8_t mx, my, px, py, wx, wy, frame;
} LvSceneThing;

typedef struct LvSceneFeed {
  uint8_t      tile[LV_SCENE_MAP][LV_SCENE_MAP]; /* [x][y] tile number */
  uint8_t      mine[LV_SCENE_MAP][LV_SCENE_MAP]; /* [x][y] 1 for a shown mine */
  /* [x][y] for a square with a pillbox on it, the tile its ground would
   * show with the pillbox gone; LV_SCENE_NO_UNDER on every other square. */
  uint8_t      under[LV_SCENE_MAP][LV_SCENE_MAP];
  bool         teamColours;  /* tanks, pillboxes and bases are drawn in
                                their team's colour */
  bool         freeSteering; /* the tank_free_steering rule is on at the
                                playhead (LvRules::tankFreeSteering) */
  /* With teamColours, every pillbox and base on the map. None without. */
  int          itemCount;
  LvSceneItem  items[LV_SCENE_MAX_ITEMS];
  /* The squares of the dead bases someone holds (no armour left, the cross
   * in the base status), whose flags the 3D view lowers; with or without
   * team colours. */
  int          deadBaseCount;
  uint8_t      deadBases[LV_SCENE_MAX_ITEMS][2];
  int          tankCount;
  LvSceneTank  tanks[LV_SCENE_MAX_TANKS];
  int          lgmCount;
  LvSceneThing lgms[LV_SCENE_MAX_TANKS];
  int          bulletCount;
  LvSceneThing bullets[LV_SCENE_MAX_THINGS];
  /* The box of squares that are not all deep sea, or haveLand false for a
   * map with nothing on it. */
  bool         haveLand;
  int          landX0, landY0, landX1, landY1;
} LvSceneFeed;

/* Fills out from the replayed world as it stands, with the lag view's places
 * when that is on, as the 2D map draws them. false, with out untouched, when
 * no log is loaded. Call with the client mutex held. whole says every square's
 * tile is to be worked out; otherwise only the squares in and beside the land
 * box are, and the rest of tile and mine are left as the caller has them.
 * A call that is not whole also leaves the squares by the land as they are
 * when nothing they are made from has moved since the last call with the
 * same out (no tick, seek, load or edit): the caller keeps out between
 * calls, and asks for whole after changing it or handing in another. */
bool lv_screenSceneFeed(LvSceneFeed *out, bool whole);

#ifdef __cplusplus
}
#endif

#endif /* LV_SCENE_FEED_H */
