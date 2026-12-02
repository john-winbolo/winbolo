/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * A picture of the map at one moment of a recording, with no window on the
 * screen. Temporary: it exists to compare the viewer's map drawing before and
 * after a change to it, byte for byte, and is deleted with that work.
 *
 *   "Log Viewer.exe" -image <prefix> <log.wbv> (-ms M | -tick N) [-round R]
 *                    [-zoom Z] [-size WxH] [-teamcolours on|off]
 *                    [-player SLOT] [-simple on|off] [-centre X,Y]
 *                    [-nosprites] [-sheetscale 1|2|3|4]
 *   "Log Viewer.exe" -image <prefix> <log.wbv> (-ms M | -tick N) [-round R]
 *                    -player SLOT -gameview [-zoom 1|2|3|4]
 *                    [-teamcolours on|off] [-sheetscale 1|2|3|4]
 *
 * Plays the log from its start to the time asked, as -dump does (lv_dump.h:
 * -ms, -tick and -round mean the same), then draws one frame the way the
 * viewer's own window does and writes two PNG files:
 *   <prefix>-target.png  the render target the map is drawn into
 *   <prefix>-window.png  the window after the target is copied to it and the
 *                        overlays (names, bars, numbers) are drawn over it
 *
 * It reads no preferences: the built-in art, Tile Detail Classic, and the
 * rest from the command line.
 *   -zoom       one of the viewer's zoom steps (LV_ZOOM_STEP_LIST); 1
 *   -size       the window in pixels; 1024x768
 *   -teamcolours on
 *   -player     the slot whose view the map shows; none
 *   -simple     the simplified view below 1x; off
 *   -centre     the map square put in the middle of the window; without it
 *               the middle of the land, as the viewer's first view of a log
 *   -nosprites  no tanks, shells or builders, and nothing drawn for them
 *   -sheetscale the scale the tile sheet is built at; 4, the viewer's own.
 *               The render target is drawn at the zoom rounded up (the
 *               window's pixel density is 1), at most this: at 1 it is
 *               16 pixels a square at every zoom
 *   -gameview   the viewer's game view (the grave key) following -player,
 *               which it needs, for one frame, written to <prefix>-window.png
 *               only. The window is the game view's: 515x325 times the zoom.
 *               -zoom is the game view's zoom, 1 to 4; 3, as the grave key
 *               starts it. Team colours are off, as the game view turns them
 *               off. -size, -centre, -simple and -nosprites are refused
 *
 * Only plain C types here.
 */

#ifndef LV_IMAGE_H
#define LV_IMAGE_H

#ifdef __cplusplus
extern "C" {
#endif

/* What lvImageMain returns. */
#define LV_IMAGE_OK         0
#define LV_IMAGE_ERR_ARGS   1   /* the command line was not understood */
#define LV_IMAGE_ERR_OPEN   2   /* the log could not be opened or decoded */
#define LV_IMAGE_ERR_TICK   3   /* the log does not hold that time, or that player */
#define LV_IMAGE_ERR_WRITE  4   /* a picture could not be written */
#define LV_IMAGE_ERR_VIDEO  5   /* SDL, the window, the renderer or the art failed */

/* Whether the command line asks for pictures: its first argument is -image. */
int lvImageWanted(int argc, char **argv);

/* Read the command line, write the pictures and return the process exit
 * code. Errors are written to stderr. */
int lvImageMain(int argc, char **argv);

#ifdef __cplusplus
}
#endif

#endif /* LV_IMAGE_H */
