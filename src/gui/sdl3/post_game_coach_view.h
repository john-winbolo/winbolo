/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * post_game_coach_view.h — the pages of the Post-Game Coach that are on one
 * player's own play, as words and as marks on a map. The lobby's coach
 * (lobby_post_game_coach.cpp) and the Log Viewer's (imgui_coach.cpp) both
 * draw their pages with these, so the two read the same.
 */

#ifndef POST_GAME_COACH_VIEW_H
#define POST_GAME_COACH_VIEW_H

#include <cstddef>
#include <cstdint>

#include "imgui.h"
#include "../lang.h"
#include "../../bolo/public/post_game_coach.h"

static const ImU32 COACH_COL_GOOD = IM_COL32(96, 200, 112, 255);
static const ImU32 COACH_COL_MID  = IM_COL32(200, 200, 120, 255);
static const ImU32 COACH_COL_LOST = IM_COL32(232, 84, 72, 255);
static const ImU32 COACH_COL_FIX  = IM_COL32(200, 56, 48, 255);

/* The small print's size against the style's own. */
static const float COACH_FONT_SMALL = 0.85f;

/* m:ss of round time, into one of a few buffers so a sentence can hold two. */
const char *coachClock(uint32_t ms);

void coachWrapped(const char *text);
void coachWrappedColored(ImU32 col, const char *text);
/* The small print's font; ImGui::PopFont ends it. */
void coachPushSmall(void);
/* A word on a coloured tab, in the small print, on the line's text middle:
 * the FIX before a fix's heading and the Try: before its tip. fill 0 draws
 * an outline in place of the tab. */
void coachChip(const char *text, ImU32 fill, ImU32 ink);
/* A tick a line high, drawn: the UI font has no glyph for one. */
void coachTick(ImU32 col);

/* The heading, what happened, how often and when, and what to try, for one
 * of the player's own fixes; tip is 0 for a fix with nothing to try.
 * clockMs is added to the time the page names, for a host whose clock
 * does not start with the round. */
void coachSelfFixText(const CoachItem *it, uint32_t clockMs, langid *title, char *body, size_t bodySz,
                      langid *tip);
/* One thing the player did well, as a short line. */
const char *coachSelfWellText(const CoachItem *it);

/* A fix as it stands on its page. */
void coachDrawFix(langid title, const char *body, langid tip);

/* Where a map point is on the screen; false when it has no place there. */
typedef bool (*CoachMapToScreen)(float mapX, float mapY, ImVec2 *out);

/* A ring of radius squares round map point (cx, cy): a circle in 2D, the
 * circle on the ground in 3D. fill 0 for none. False when part of it could
 * not be placed. */
bool coachMarkRing(ImDrawList *dl, CoachMapToScreen place, float cx, float cy, float radius, ImU32 line,
                   float thick, ImU32 fill = 0);

/* The reach of each pillbox that could hit the player when fix it happened. */
void coachSelfDrawReach(ImDrawList *dl, CoachMapToScreen place, const CoachRound *g, const CoachItem *it);

#endif /* POST_GAME_COACH_VIEW_H */
