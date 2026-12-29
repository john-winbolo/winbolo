/*
 * imgui_coach.h - the Log Viewer's Post-Game Coach panel
 *
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef LV_IMGUI_COACH_H
#define LV_IMGUI_COACH_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Another log has opened: what the panel shows is worked out again the next
 * time it draws. */
void lv_imgui_coach_log_opened(void);

/* The panel. Draws nothing while its Windows menu option is off. loaded is
 * false while no log is open. */
void lv_imgui_coach_window(bool loaded);

/* The reach of the pillboxes the page showing is about, over the map, while
 * playback is at that page's moment. Call it in the ImGui frame after the
 * map's other marks. */
void lv_imgui_coach_draw_marks(void);

#ifdef __cplusplus
}
#endif

#endif /* LV_IMGUI_COACH_H */
