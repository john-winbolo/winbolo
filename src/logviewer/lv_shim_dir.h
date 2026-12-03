/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * lv_shim_dir.h - the standalone and web Log Viewers' copy of the game's
 * utilGetDir (src/bolo/util.c), which those targets cannot compile.
 * bolo_shim.c's utilGetDir calls it. It is in a header so the unit test
 * lv_shim_dir_matches_game (tests/unit/test_lv_shim_dir.c) can call it
 * beside the game's and compare the two.
 *
 * Issue #736 is to remove this copy, and the test with it.
 */

#ifndef LV_SHIM_DIR_H
#define LV_SHIM_DIR_H

#include "platform_types.h"  /* BYTE, TURNTYPE */

/* Converts an angle in bradians (0-255) to the 16 step facing, 0-15. */
static inline BYTE lvShimUtilGetDir(TURNTYPE value) {
  BYTE returnValue; /* Value to return */

  if (value <= 8) {
    returnValue = 0;
  } else if (value <= 24) {
    returnValue = 1;
  } else if (value <= 40) {
    returnValue = 2;
  } else if (value <= 56) {
    returnValue = 3;
  } else if (value <= 72) {
    returnValue = 4;
  } else if (value <= 88) {
    returnValue = 5;
  } else if (value <= 104) {
    returnValue = 6;
  } else if (value <= 120) {
    returnValue = 7;
  } else if (value <= 136) {
    returnValue = 8;
  } else if (value <= 152) {
    returnValue = 9;
  } else if (value <= 168) {
    returnValue = 10;
  } else if (value <= 184) {
    returnValue = 11;
  } else if (value <= 200) {
    returnValue = 12;
  } else if (value <= 216) {
    returnValue = 13;
  } else if (value <= 232) {
    returnValue = 14;
  } else if (value <= 248) {
    returnValue = 15;
  } else {
    returnValue = 0;
  }

  return returnValue;
}

#endif /* LV_SHIM_DIR_H */
