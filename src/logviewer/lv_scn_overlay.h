/*
 * lv_scn_overlay.h - a recording's scenario panel, status line and
 * announcement at the playhead, read out for drawing
 *
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The standalone viewer's Scenario Panel window and status line, and the
 * embedded reel's copy of them over its picture, read the playhead through
 * the same calls here, so the two show the same list, clock and line.
 *
 * lv_scnOverlayDraw lays the three out over a picture of the game: the
 * panel square in the top-left corner, as the game opens it, and the status
 * line and the announcement in the room right of it, as the game's Scenario
 * Text window opens beside a panel. It draws into the current ImGui window's
 * draw list in the current font, so a host with its own ImGui frame calls it
 * inside that frame.
 */

#ifndef LV_SCN_OVERLAY_H
#define LV_SCN_OVERLAY_H

#include <stdbool.h>
#include <stddef.h>
#include "scenario_panel.h"
#include "../gui/sdl3/scenario_panel_draw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The list the followed player had on screen at the playhead, parsed into
 * list, and what the drawer needs beside it in env: the name callback, the
 * server's tick at the playhead, the followed tank's place for a needle_to,
 * the skin's tile sheet and the view's yaw. env's scale is left 0 and its
 * alpha 1, for the caller to size. False, with list and env not to be used,
 * while there is no list to draw. */
bool lv_scnPanelTake(ScnPanelList *list, ScnPanelDrawEnv *env);

/* The followed player's status line at the playhead, with its countdown, as
 * scnStatusLineText writes it. False, with line empty, while there is none. */
bool lv_scnStatusTake(char *line, size_t lineSize);

/* The announcement the followed player had on screen at the playhead, and
 * the share across the view the script put its centre at (0.5 when it gave
 * none). False, with text empty, while none is up for them. */
bool lv_scnAnnounceTake(char *text, size_t textSize, float *shareX);

/* Draws the panel square, the status line and the announcement over a
 * picture of the game whose top-left is (x, y) and whose size is w by h, in
 * the current ImGui window's coordinates. Sizes come from the picture's
 * shorter side, so the panel is the same share of the picture at any size.
 * Draws nothing while no log is loaded. */
void lv_scnOverlayDraw(float x, float y, float w, float h);

#ifdef __cplusplus
}

#include "imgui.h"

/* text at height pixels with its top-left at pos, white, with a black edge
 * edgePx pixels wide on every side: the look of the game's status line. */
void lv_scnOutlinedText(ImDrawList *dl, ImFont *font, float height, ImVec2 pos,
                        float edgePx, const char *text);
#endif

#endif /* LV_SCN_OVERLAY_H */
