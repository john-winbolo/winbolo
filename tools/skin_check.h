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
 *Name:          Skin check
 *Filename:      skin_check.h
 *Purpose:
 *  What a skin supplies, what falls back to the game's own,
 *  and what the game refuses or never reads, worked out by
 *  the game's own skin code: the skin is opened with
 *  skin_source.c, its sheet built with tileloader.c, its
 *  skin.ini read with the game's parser and its 3D files
 *  handed to scene3d_skin.c through a provider that records
 *  what was asked for, used and refused. No window, no GPU
 *  and nothing written.
 *
 *  A report is a list of lines, each in one area, about one
 *  name, with a status:
 *    SUPPLIED  the skin's own is used
 *    MISSING   the skin gives none; the game's own is used
 *    WARNING   used, but changed or limited on the way in
 *    PROBLEM   the game refuses it or never reads it
 *    NOTE      a fact with nothing to do
 *  Lines are sorted by area, then by name, so two reports
 *  of the same skin are the same text.
 *********************************************************/

#ifndef SKIN_CHECK_H
#define SKIN_CHECK_H

#include <stdbool.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum SkinCheckStatus {
  SKIN_CHECK_SUPPLIED = 0,
  SKIN_CHECK_MISSING,
  SKIN_CHECK_WARNING,
  SKIN_CHECK_PROBLEM,
  SKIN_CHECK_NOTE
} SkinCheckStatus;

/* The areas, in the order a report shows them. */
typedef enum SkinCheckArea {
  SKIN_CHECK_AREA_SKIN = 0,
  SKIN_CHECK_AREA_INI,
  SKIN_CHECK_AREA_2D,
  SKIN_CHECK_AREA_CRATERS,
  SKIN_CHECK_AREA_BACKGROUND,
  SKIN_CHECK_AREA_SOUNDS,
  SKIN_CHECK_AREA_LOOK,
  SKIN_CHECK_AREA_MODELS,
  SKIN_CHECK_AREA_TREES,
  SKIN_CHECK_AREA_BIRDS,
  SKIN_CHECK_AREA_PIECES,
  SKIN_CHECK_AREA_COVER,
  SKIN_CHECK_AREA_GROUND,
  SKIN_CHECK_AREA_SKY,
  SKIN_CHECK_AREA_TEAM,
  SKIN_CHECK_AREA_UNREAD,
  SKIN_CHECK_AREAS
} SkinCheckArea;

typedef struct SkinCheckLine {
  int             area;   /* SkinCheckArea */
  char           *name;   /* the file, key or thing the line is about */
  SkinCheckStatus status;
  int             weight; /* how many things the line counts for */
  char           *text;
  int             seq;    /* the order it was added, for a stable sort */
} SkinCheckLine;

/* What one sprite of the 2D sheet came from, for --json. */
typedef struct SkinCheckSprite {
  const char *name;
  int         width, height; /* the slot at 1x */
  char        from[16];      /* svg, png, sheet, turned or built-in */
  int         densities;     /* a bit for each @Nx file, 1 << N */
} SkinCheckSprite;

typedef struct SkinCheckReport {
  char            *path;
  bool             unreadable; /* the skin could not be opened at all */
  char             skinName[128];
  char             author[128];
  char             kind[96];   /* "2D only" and the rest */
  int              supplied, missing, warnings, problems;
  SkinCheckLine   *lines;
  int              count, cap;
  SkinCheckSprite *sprites;
  int              spriteCount;
} SkinCheckReport;

/* Checks the skin folder or packed skin at path into out, which is emptied
 * first and freed with skinCheckFree. False where it cannot be read at all
 * (out->unreadable is then set and one line says why). Writes nothing and
 * opens no window. */
bool skinCheckRun(const char *path, SkinCheckReport *out);
void skinCheckFree(SkinCheckReport *r);

/* 0 for a usable skin, 1 where the game refuses or ignores part of it (or,
 * with strict, where anything was changed on the way in), 2 where it cannot
 * be read. */
int skinCheckExitCode(const SkinCheckReport *r, bool strict);

/* The report as text, quiet leaving out all but warnings, problems and the
 * summary. */
void skinCheckPrintText(FILE *f, const SkinCheckReport *r, bool quiet);

/* The report as one JSON object (cJSON), returned malloc'd; NULL with no
 * memory. A caller with several builds an array of them. */
char *skinCheckJson(const SkinCheckReport *r);

/* The first line in area about name, or NULL; for the unit tests. */
const SkinCheckLine *skinCheckFind(const SkinCheckReport *r, int area,
                                   const char *name);

/* The word the glTF writer names material m's parts with (scene3d_gltf.h,
 * Parts), "track" for both tracks; NULL past the last. */
const char *skinCheckMaterialWord(int material);

/* An area's heading and a status's word. */
const char *skinCheckAreaName(int area);
const char *skinCheckStatusWord(SkinCheckStatus status);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_CHECK_H */
