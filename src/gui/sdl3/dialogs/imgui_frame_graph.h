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
 * Name:          imgui_frame_graph.h
 * Purpose:       The frame-time graph drawn (frame_graph.h
 *                keeps its figures): a strip with a bar for
 *                each of the last few seconds' frames, the
 *                part of each spent waiting dimmed over the
 *                part spent drawing, guide lines at 16.7 and
 *                33.3 ms and at the display's own interval,
 *                and a line of figures under it. Over the
 *                game in its top left corner, in the
 *                benchmark's line over a run, and as a small
 *                graph in a row of the benchmark's results.
 *                Built into the desktop game only
 *                (WINBOLO_FRAME_GRAPH).
 *********************************************************/

#ifndef IMGUI_FRAME_GRAPH_H
#define IMGUI_FRAME_GRAPH_H

#include <SDL3/SDL.h>

#include "../frame_graph.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The game's graph over the game, when it is shown: in the top left corner
 * of the game's picture, under the menu bar, clear of the status panels on
 * the right, the messages at the foot and the build buttons half way down
 * the left. Takes no input. Call once a frame inside the game's ImGui
 * frame; nothing when the graph is off. */
void imguiFrameGraphOverlay(SDL_Window *window);

/* Graph g as an item of the ImGui window being drawn, with its figures
 * under it. Nothing for a graph with no frames. */
void imguiFrameGraphItem(const FrameGraph *g, SDL_Window *window);

/* A run's bars (frameGraphSpark) as an item one text line high, for a cell
 * of the results' table, and the width it takes. tip is its tooltip. */
void  imguiFrameGraphSpark(const float *bars, int n, float worstMs,
                           const char *tip);
float imguiFrameGraphSparkWidth(int n);

#ifdef __cplusplus
}
#endif

#endif /* IMGUI_FRAME_GRAPH_H */
