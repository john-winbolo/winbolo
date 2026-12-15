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
 * Name:          lobby_chat_select.h
 * Purpose:       Selecting and copying the text of a chat
 *                history with the mouse, and its Copy menu.
 *                The history is drawn by its own renderer;
 *                this is told where each piece of text goes
 *                and does the rest. Needs only ImGui.
 *
 * One frame, inside the scrolling child window the history is drawn in:
 *
 *     lobbyChatSelectBegin(text);
 *     for each piece: lobbyChatSelectText(...), then draw the piece
 *     lobbyChatSelectEnd(copy, copyAll);
 *
 * There is one selection at a time, and it belongs to the child window it
 * was made in.
 *********************************************************/

#ifndef LOBBY_CHAT_SELECT_H
#define LOBBY_CHAT_SELECT_H

#include "imgui.h"

/* Start a frame of the history `text`, the whole string that is drawn. It
 * must stay valid and unchanged until lobbyChatSelectEnd. A selection whose
 * text has changed since the last frame is dropped here. */
void lobbyChatSelectBegin(const char *text);

/* [begin, end) of that string is about to be drawn at screen position pos in
 * the current font, wrapped at wrapWidth, or not wrapped when that is 0. Call
 * it before the draw, so the highlight lands behind the text. Pieces come in
 * the order of the string. */
void lobbyChatSelectText(const char *begin, const char *end, ImVec2 pos,
                         float wrapWidth);

/* Ask before following a link that reports a click: true when this release
 * ends a mouse drag, which selects text instead. */
bool lobbyChatSelectIsDragRelease(void);

/* After everything in the history is drawn: take the mouse and Ctrl+C, scroll
 * for a drag past an edge, and draw the menu with these two labels. Leaves the
 * layout cursor where it is. */
void lobbyChatSelectEnd(const char *copyLabel, const char *copyAllLabel);

/* Is the mouse dragging out a selection now? */
bool lobbyChatSelectIsDragging(void);

/* Drop the selection and any press in progress. */
void lobbyChatSelectReset(void);

#endif /* LOBBY_CHAT_SELECT_H */
