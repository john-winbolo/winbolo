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
 * Name:          lobby_chat_select.cpp
 * Purpose:       Mouse selection, the Copy menu and Ctrl+C
 *                for a chat history drawn as plain text.
 *                See lobby_chat_select.h.
 *********************************************************/

#include "imgui.h"
#include "imgui_internal.h"  /* the word wrap functions, ItemAdd, ButtonBehavior, key owners */
#include "lobby_chat_select.h"

/* How long a finger holds still before the menu opens, in seconds, and how far
 * it may wander meanwhile, in ImGui units. The distance is the one a drag
 * needs before it scrolls (kTouchScrollThreshold in imgui_touch.cpp). */
static const float kLongPressSeconds = 0.5f;
static const float kLongPressWobble  = 10.0f;

static const char *const kMenuId = "##chatSelectMenu";

/* One row as it is drawn this frame. begin and end are byte offsets into the
 * history; the blanks or newline a wrap skips are not in any row. Several rows
 * share one y where a line is drawn as text and links side by side. */
typedef struct SelectRow {
    int    begin;
    int    end;
    ImVec2 pos;
} SelectRow;

typedef struct SelectState {
    ImGuiID window;      /* the child window the selection is in */
    int     lastFrame;   /* when that window was last drawn */

    /* Byte offsets into the history. Equal means nothing is selected. hash is
     * of the history up to the later one: text added after that keeps the
     * selection, and any change before it drops the selection. */
    int     anchor;
    int     head;
    ImGuiID hash;

    ImGuiID pressId;     /* the item a left press in the history landed on */
    bool    pressTouch;  /* the press is a finger */
    bool    dragging;
    float   scrollCarry; /* part of a pixel not scrolled yet */

    bool    clickedLast; /* the last mouse click was in this history */
} SelectState;

static SelectState s_sel = {};

/* The frame being drawn, between Begin and End. */
static const char         *s_text    = NULL;
static int                 s_textLen = 0;
static ImVector<SelectRow> s_rows;

void lobbyChatSelectReset(void) {
    s_sel = SelectState{};
}

bool lobbyChatSelectIsDragging(void) {
    return s_sel.dragging;
}

static ImGuiID selectHash(void) {
    return ImHashData(s_text, (size_t)ImMax(s_sel.anchor, s_sel.head));
}

static void selectSet(int anchor, int head) {
    s_sel.anchor = anchor;
    s_sel.head   = head;
    s_sel.hash   = selectHash();
}

static void selectEndPress(void) {
    s_sel.pressId     = 0;
    s_sel.dragging    = false;
    s_sel.scrollCarry = 0.0f;
}

void lobbyChatSelectBegin(const char *text) {
    const ImGuiWindow *window = ImGui::GetCurrentWindow();
    const int          frame  = ImGui::GetFrameCount();

    s_text    = text;
    s_textLen = (int)ImStrlen(text);
    s_rows.resize(0);

    if (s_sel.window != window->ID) return;
    /* Not drawn for a while (another tab was open): the selection stays, but a
     * press or a click from before means nothing now. */
    if (frame != s_sel.lastFrame && frame != s_sel.lastFrame + 1) {
        selectEndPress();
        s_sel.clickedLast = false;
    }
    s_sel.lastFrame = frame;

    if (ImMax(s_sel.anchor, s_sel.head) > s_textLen ||
        selectHash() != s_sel.hash) {
        selectEndPress();
        selectSet(0, 0);
    }
}

/* The width of the character at s as the text renderer advances over it, with
 * *next one past its last byte. */
static float selectCharWidth(const char *s, const char *end, const char **next) {
    ImGuiContext &g = *GImGui;
    unsigned int  c = (unsigned int)(unsigned char)*s;

    *next = s + (c < 0x80 ? 1 : ImTextCharFromUtf8(&c, s, end));
    if (c == '\r') return 0.0f;
    return g.FontBaked->GetCharAdvance((ImWchar)c) * g.FontBakedScale;
}

/* The screen x of byte offset `offset` in a row. */
static float selectRowX(const SelectRow &row, int offset) {
    const char *s   = s_text + row.begin;
    const char *end = s_text + row.end;
    float       x   = row.pos.x;

    while (s < end && s < s_text + offset) x += selectCharWidth(s, end, &s);
    return x;
}

static bool selectIsEmpty(void) {
    return s_sel.anchor == s_sel.head;
}

static void selectDrawRow(const SelectRow &row) {
    const int from = ImMin(s_sel.anchor, s_sel.head);
    const int to   = ImMax(s_sel.anchor, s_sel.head);
    float     x0, x1;

    if (from > row.end || to < row.begin || from == to) return;
    x0 = selectRowX(row, from);
    x1 = selectRowX(row, to);
    if (row.begin == row.end && from <= row.begin && to > row.end) {
        /* A blank line inside the selection: show a sliver, as ImGui's own
         * text boxes do. */
        x1 = x0 + ImTrunc(ImGui::CalcTextSize(" ").x * 0.5f);
    }
    if (x1 <= x0) return;
    ImGui::GetWindowDrawList()->AddRectFilled(
        ImVec2(x0, row.pos.y),
        ImVec2(x1, row.pos.y + ImGui::GetTextLineHeight()),
        ImGui::GetColorU32(ImGuiCol_TextSelectedBg));
}

/* Split the piece into rows with the same two functions the text renderer
 * wraps with, so the rows here are the rows on screen. */
void lobbyChatSelectText(const char *begin, const char *end, ImVec2 pos,
                         float wrapWidth) {
    ImGuiContext      &g        = *GImGui;
    const ImGuiWindow *window   = ImGui::GetCurrentWindow();
    const bool         selected = s_sel.window == window->ID;
    const char        *s        = begin;

    if (window->SkipItems) return;
    /* The text renderer starts on a whole pixel. */
    pos.x = ImTrunc(pos.x);
    pos.y = ImTrunc(pos.y);
    /* An empty piece still takes up a row. */
    do {
        const char *rowEnd = end;
        SelectRow   row;

        if (wrapWidth > 0.0f) {
            rowEnd = ImFontCalcWordWrapPositionEx(g.Font, g.FontSize, s, end,
                                                  wrapWidth);
        }
        row.begin = (int)(s - s_text);
        row.end   = (int)(rowEnd - s_text);
        row.pos   = pos;
        s_rows.push_back(row);
        if (selected) selectDrawRow(row);

        pos.y += g.FontSize;
        s = wrapWidth > 0.0f ? ImTextCalcWordWrapNextLineStart(rowEnd, end) : end;
    } while (s < end);
}

/* The row under pos, or -1. With several on one y, the one pos.x is in, else
 * the last of them. */
static int selectRowAt(ImVec2 pos) {
    const float height = ImGui::GetTextLineHeight();
    int         found  = -1;

    for (int i = 0; i < s_rows.Size; i++) {
        const SelectRow &row = s_rows[i];
        if (pos.y < row.pos.y || pos.y >= row.pos.y + height) continue;
        found = i;
        if (pos.x < selectRowX(row, row.end)) break;
    }
    return found;
}

/* The byte offset of the character boundary nearest to pos. Above the text is
 * its start, and below the text is its end. */
static int selectOffsetAt(ImVec2 pos) {
    const char *s, *end;
    float       x;
    int         i;

    if (s_rows.Size == 0 || pos.y < s_rows[0].pos.y) return 0;
    i = selectRowAt(pos);
    if (i < 0) return s_rows.back().end;
    s   = s_text + s_rows[i].begin;
    end = s_text + s_rows[i].end;
    x   = s_rows[i].pos.x;
    while (s < end) {
        const char *next;
        const float width = selectCharWidth(s, end, &next);
        if (pos.x < x + width * 0.5f) break;
        x += width;
        s = next;
    }
    return (int)(s - s_text);
}

/* Is pos on a character of the selection? Right of a row's end counts as the
 * newline or blank that ends the row. */
static bool selectContains(ImVec2 pos) {
    const int   i = selectRowAt(pos);
    const char *s, *end;
    float       x;
    int         offset;

    if (i < 0 || pos.x < s_rows[i].pos.x) return false;
    s   = s_text + s_rows[i].begin;
    end = s_text + s_rows[i].end;
    x   = s_rows[i].pos.x;
    while (s < end) {
        const char *next;
        x += selectCharWidth(s, end, &next);
        if (pos.x < x) break;
        s = next;
    }
    offset = (int)(s - s_text);
    return offset >= ImMin(s_sel.anchor, s_sel.head) &&
           offset < ImMax(s_sel.anchor, s_sel.head);
}

/* Select the chat line under pos, all its rows but not its newline. Nothing is
 * selected when there is no line there. */
static void selectLineAt(ImVec2 pos) {
    const int i = selectRowAt(pos);
    int       begin, end;

    if (i < 0) {
        selectSet(0, 0);
        return;
    }
    begin = s_rows[i].begin;
    end   = s_rows[i].end;
    while (begin > 0 && s_text[begin - 1] != '\n') begin--;
    while (end < s_textLen && s_text[end] != '\n') end++;
    selectSet(begin, end);
}

static void selectCopy(int from, int to) {
    ImGuiTextBuffer copy;

    copy.append(s_text + from, s_text + to);
    ImGui::SetClipboardText(copy.c_str());
}

static void selectCopySelection(void) {
    selectCopy(ImMin(s_sel.anchor, s_sel.head), ImMax(s_sel.anchor, s_sel.head));
}

/* Has the mouse gone past ImGui's drag threshold from where the left button
 * went down? Measured from the position rather than read from ImGui's drag
 * state, which does not count a move that arrives with the release. */
static bool selectPastThreshold(void) {
    const ImGuiIO &io = ImGui::GetIO();
    const ImVec2   moved(io.MousePos.x - io.MouseClickedPos[0].x,
                         io.MousePos.y - io.MouseClickedPos[0].y);
    return ImGui::IsMousePosValid() &&
           ImLengthSqr(moved) >= io.MouseDragThreshold * io.MouseDragThreshold;
}

bool lobbyChatSelectIsDragRelease(void) {
    const ImGuiIO &io = ImGui::GetIO();
    return io.MouseReleased[0] &&
           io.MouseSource != ImGuiMouseSource_TouchScreen &&
           selectPastThreshold();
}

/* Move the selection's end to the mouse. Past the top or bottom edge, scroll
 * that way too, faster the further out the mouse is. */
static void selectDragTo(const ImRect &view) {
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    const float  height = ImGui::GetTextLineHeight();
    ImVec2       pos    = ImGui::GetIO().MousePos;
    float        past   = 0.0f;
    float        whole;

    if (!ImGui::IsMousePosValid(&pos)) return;
    if (pos.y < view.Min.y) past = pos.y - view.Min.y;
    if (pos.y >= view.Max.y) past = pos.y - view.Max.y + 1.0f;
    pos.y = ImClamp(pos.y, view.Min.y, view.Max.y - 1.0f);
    selectSet(s_sel.anchor, selectOffsetAt(pos));

    if (past == 0.0f) {
        s_sel.scrollCarry = 0.0f;
        return;
    }
    /* Lines a second: 4 at the edge, 8 more for each line height past it, 60
     * at most. ImGui scrolls by whole pixels, so the rest is carried over to
     * the next frame. */
    s_sel.scrollCarry += ImSign(past) * height *
                         ImMin(4.0f + 8.0f * ImAbs(past) / height, 60.0f) *
                         ImGui::GetIO().DeltaTime;
    whole = ImTrunc(s_sel.scrollCarry);
    s_sel.scrollCarry -= whole;
    if (whole != 0.0f) ImGui::SetScrollY(window->Scroll.y + whole);
}

/* Make this window the one the selection is in. */
static void selectAdoptWindow(const ImGuiWindow *window) {
    if (s_sel.window == window->ID) return;
    s_sel           = SelectState{};
    s_sel.window    = window->ID;
    s_sel.lastFrame = ImGui::GetFrameCount();
    s_sel.hash      = selectHash();
}

/* Follow a left press on the history. id is the selecting item, and tapped is
 * whether it reported a click. The press may have landed on a link instead,
 * which then holds it as any button does. Returns true when a finger has held
 * still long enough for the menu. */
static bool selectFollowPress(ImGuiWindow *window, ImGuiID id, bool tapped,
                              const ImRect &view) {
    ImGuiContext  &g  = *GImGui;
    const ImGuiIO &io = g.IO;

    if (io.MouseClicked[0] && g.ActiveId != 0 && g.ActiveIdWindow == window &&
        view.Contains(io.MousePos)) {
        selectAdoptWindow(window);
        selectEndPress();
        s_sel.pressId    = g.ActiveId;
        s_sel.pressTouch = io.MouseSource == ImGuiMouseSource_TouchScreen;
        if (!s_sel.pressTouch) {
            const int offset = selectOffsetAt(io.MousePos);
            selectSet(offset, offset);
        }
    }
    if (s_sel.window != window->ID || s_sel.pressId == 0) return false;

    /* Something else took the mouse: a finger that moved is scrolling the
     * history, or a dialog came up. */
    if (io.MouseDown[0] && g.ActiveId != s_sel.pressId) {
        selectEndPress();
        return false;
    }

    if (s_sel.pressTouch) {
        if (!io.MouseDown[0]) {
            if (tapped) selectSet(0, 0);
            selectEndPress();
        } else if (io.MouseDownDuration[0] >= kLongPressSeconds &&
                   io.MouseDragMaxDistanceSqr[0] <
                       kLongPressWobble * kLongPressWobble) {
            /* With no active item, lifting the finger clicks nothing. */
            ImGui::ClearActiveID();
            selectEndPress();
            return true;
        }
        return false;
    }

    if (!s_sel.dragging && selectPastThreshold()) {
        s_sel.dragging = true;
        if (io.MouseDown[0] && g.ActiveId != id) {
            /* The press was on a link. Take it over, so the release does not
             * follow the link. */
            ImGui::SetActiveID(id, window);
            g.ActiveIdMouseButton = 0;
            ImGui::SetKeyOwner(ImGuiKey_MouseLeft, id);
            s_sel.pressId = id;
        }
    }
    if (s_sel.dragging) selectDragTo(view);
    if (!io.MouseDown[0]) selectEndPress();
    return false;
}

static void selectMenu(const char *copyLabel, const char *copyAllLabel) {
    const ImGuiID escOwner = ImGui::GetID("##chatSelectEscape");

    if (!ImGui::BeginPopup(kMenuId)) return;
    if (ImGui::MenuItem(copyLabel, NULL, false, !selectIsEmpty())) {
        selectCopySelection();
    }
    if (ImGui::MenuItem(copyAllLabel, NULL, false, s_textLen > 0)) {
        selectCopy(0, s_textLen);
    }
    /* Escape closes the menu and does nothing else. Left to ImGui, the menu
     * would be gone before the lobby is drawn, and the lobby would take the
     * same press as a request to leave. So the key is claimed for the next
     * frame, which keeps ImGui off it, and once pressed it is locked until it
     * is let go. */
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, ImGuiInputFlags_None, escOwner)) {
        ImGui::CloseCurrentPopup();
        ImGui::SetKeyOwner(ImGuiKey_Escape, escOwner,
                           ImGuiInputFlags_LockUntilRelease);
    } else {
        ImGui::SetKeyOwner(ImGuiKey_Escape, escOwner);
    }
    ImGui::EndPopup();
}

void lobbyChatSelectEnd(const char *copyLabel, const char *copyAllLabel) {
    ImGuiContext  &g       = *GImGui;
    const ImGuiIO &io      = g.IO;
    ImGuiWindow   *window  = ImGui::GetCurrentWindow();
    const ImGuiID  id      = window->GetID("##chatSelect");
    const ImGuiID  menuId  = window->GetID(kMenuId);
    const ImRect   view    = window->ClipRect;
    bool           pressed = false, hovered = false, held = false;
    bool           openMenu;

    if (window->SkipItems) return;

    /* One item over the whole visible area, after the links so that they are
     * asked first. It holds the mouse during a drag, which also keeps a window
     * that can move from moving. Keyboard and controller focus skip it. */
    if (ImGui::ItemAdd(view, id, NULL, ImGuiItemFlags_NoNav)) {
        pressed = ImGui::ButtonBehavior(view, id, &hovered, &held,
                                        ImGuiButtonFlags_NoNavFocus);
    }
    /* As a click on empty space does. */
    if (held && g.IO.ConfigNavCursorVisibleAuto) g.NavCursorVisible = false;

    for (int b = 0; b < IM_COUNTOF(io.MouseClicked); b++) {
        const ImGuiWindow *over = g.HoveredWindow;
        if (!io.MouseClicked[b]) continue;
        if (over == window) selectAdoptWindow(window);
        s_sel.clickedLast = over != NULL && s_sel.window == window->ID &&
                            (over == window || over->PopupId == menuId);
    }

    openMenu = selectFollowPress(window, id, pressed, view);
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
        ImGui::IsWindowHovered() && view.Contains(io.MousePos)) {
        openMenu = true;
    }
    if (openMenu) {
        selectAdoptWindow(window);
        if (!selectContains(io.MousePos)) selectLineAt(io.MousePos);
        ImGui::OpenPopup(kMenuId);
    }

    if (s_sel.window == window->ID && s_sel.dragging) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    } else if (hovered) {
        const int i = selectRowAt(io.MousePos);
        if (i >= 0 && io.MousePos.x >= s_rows[i].pos.x &&
            io.MousePos.x < selectRowX(s_rows[i], s_rows[i].end)) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
        }
    }

    /* Only after a click here: a nav-flattened child shares its focus route
     * with the window around it, so the route alone would also answer when the
     * last click was on a button outside the history. A text field being
     * edited outranks this route and keeps its own Ctrl+C. */
    if (s_sel.window == window->ID && s_sel.clickedLast && !selectIsEmpty() &&
        ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_C, ImGuiInputFlags_RouteFocused,
                        id)) {
        selectCopySelection();
    }

    selectMenu(copyLabel, copyAllLabel);
    s_text    = NULL;
    s_textLen = 0;
}
