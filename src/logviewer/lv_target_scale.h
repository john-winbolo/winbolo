/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * lv_target_scale.h - how many render-target pixels the Log Viewer's map
 * gives each pixel of the game's art.
 *
 * The map is drawn into a render target and the target is copied to the
 * window. Drawn at one target pixel an art pixel, the copy magnifies it and
 * art finer than the game's 16 px a square (a skin's @2x or @4x pictures)
 * is lost. So the target is drawn at the scale the map has on the window,
 * rounded up to a whole number, and the copy then has little or nothing
 * left to magnify.
 *
 * Header only and free of SDL, so the sum can be tested on its own
 * (tests/unit/test_lv_dock_fit.c).
 */

#ifndef LV_TARGET_SCALE_H
#define LV_TARGET_SCALE_H

/* One map square in pixels of the game's art (TILE_SIZE_X). */
#define LV_TARGET_SQUARE_PX 16

/* The largest texture side used when the renderer does not say what its
 * largest is: what every renderer the viewer runs on can make. */
#define LV_TARGET_SAFE_MAX_PX 4096

/* Target pixels per art pixel for a map shown at zoom (1.0 is the game's
 * size, 16 window points a square) on a display of density pixels a point.
 * The zoom on the display rounded up, at least 1; 1 below a zoom of 1, where
 * the copy makes the map smaller and finer art would not show; at most
 * sheetScale, past which the tile sheet has no finer art to give; and small
 * enough that a target of squaresX by squaresY squares fits a texture of
 * maxTexturePx a side (0 or less: not known, LV_TARGET_SAFE_MAX_PX). */
static inline int lvTargetScale(float zoom, float density, int sheetScale,
                                int squaresX, int squaresY, int maxTexturePx) {
    float onDisplay;
    int   k;

    if (!(zoom >= 1.0f)) return 1;   /* below 1, and NaN */
    if (!(density > 0.0f)) density = 1.0f;
    if (sheetScale < 1) sheetScale = 1;
    if (squaresX < 1) squaresX = 1;
    if (squaresY < 1) squaresY = 1;
    if (maxTexturePx <= 0) maxTexturePx = LV_TARGET_SAFE_MAX_PX;

    onDisplay = zoom * density;
    k = (int)onDisplay;
    if ((float)k < onDisplay) k++;
    if (k > sheetScale) k = sheetScale;
    while (k > 1 && (squaresX * LV_TARGET_SQUARE_PX * k > maxTexturePx ||
                     squaresY * LV_TARGET_SQUARE_PX * k > maxTexturePx)) {
        k--;
    }
    return (k < 1) ? 1 : k;
}

#endif /* LV_TARGET_SCALE_H */
