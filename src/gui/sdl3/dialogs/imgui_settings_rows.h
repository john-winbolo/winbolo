/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The Settings window's rows: each setting is one row of two columns, its
 * name on the left and its control on the right, every control starting at
 * the same x and pickers and sliders sharing one width, so a tab reads as a
 * list. Group headings and the occasional grey note span both columns.
 *
 * A tab draws its rows between settingsRowsBegin and settingsRowsEnd. The
 * name column is as wide as the widest name the tab drew last frame, up to a
 * cap that is the same on every tab; a longer name wraps inside the column.
 * Where the two columns do not fit the panel, each name goes above its
 * control instead.
 *
 * The row under the mouse, or holding the controller or keyboard focus, is
 * shaded faintly across both columns, so the eye can follow a name across
 * to its control.
 *
 * A group of rows can sit under a heading that opens and closes it
 * (settingsRowGroup), and a row can carry a grey line under its control
 * (settingsRowNoteUnder).
 *
 * Header-only, so every file that draws part of a Settings tab can use it.
 * Positions come from SameLine and SetCursorPosX rather than an ImGui table,
 * which lets headings and notes span both columns.
 */
#pragma once

#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"   /* ImGuiWindow::WorkRect, the focus rectangle */

struct SettingsRows {
    float   x0;          /* where the rows start, window-local */
    float   labelW;      /* the name column */
    float   gap;         /* between the name column and the controls */
    float   valueX;      /* where every control starts, window-local */
    float   valueW;      /* the width of pickers, sliders and fields */
    float   totalW;      /* both columns */
    float   indentW;     /* how far a dependent setting's name is set in */
    bool    stacked;     /* name above control: the panel is too narrow */
    int     baseIndent;  /* added to every row's own indent */
    bool    active;      /* between settingsRowsBegin and settingsRowsEnd */
    float   widestSeen;  /* the widest name drawn this frame */
    ImGuiID key;         /* the tab's own storage */

    /* The row being drawn, and the shading. The shaded row is the one found
       under the mouse or the focus last frame, drawn behind this frame's
       row of the same place in the tab. */
    bool    rowOpen;
    float   rowTop;      /* screen y */
    int     rowIndex;    /* rows drawn so far in this tab, less one */
    int     hotRow;      /* the row to shade this frame */
    float   hotHeight;   /* its height last frame */
    int     nextHot;     /* the row to shade next frame */
    float   nextHotHeight;
};

inline SettingsRows &settingsRowsState() {
    static SettingsRows s;
    return s;
}

/* True while a Settings tab is drawing its rows: a section shared with other
   windows draws itself as rows only then. */
inline bool settingsRowsActive() {
    return settingsRowsState().active;
}

/* The name column's cap and the control width, in font widths. One cap for
   every tab, so tabs look alike when switching between them. */
#define SETTINGS_ROWS_NAME_CAP    16.0f
#define SETTINGS_ROWS_VALUE_W     15.0f
#define SETTINGS_ROWS_GAP         1.5f
#define SETTINGS_ROWS_INDENT      1.0f
#define SETTINGS_ROWS_TIP_WRAP    28.0f

/* A tooltip wrapped to a readable width, for the item just drawn; more, when
   given, follows the first text after a gap. Shown on hover, and on the
   controller or keyboard focus, as imguiHelpTooltip is. */
inline void settingsRowTip(const char *tip, const char *more = nullptr,
                           bool whenDisabled = false) {
    const bool haveTip  = tip != nullptr && tip[0] != '\0';
    const bool haveMore = more != nullptr && more[0] != '\0';
    if (!haveTip && !haveMore) return;
    ImGuiHoveredFlags flags = ImGuiHoveredFlags_ForTooltip;
    if (whenDisabled) flags |= ImGuiHoveredFlags_AllowWhenDisabled;
    if (!ImGui::IsItemHovered(flags)) return;
    if (ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * SETTINGS_ROWS_TIP_WRAP);
        if (haveTip) ImGui::TextUnformatted(tip);
        if (haveTip && haveMore) ImGui::Spacing();
        if (haveMore) ImGui::TextUnformatted(more);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

/* The left and right screen x of the shading. */
inline void settingsRowsShadeX(float *left, float *right) {
    SettingsRows &r = settingsRowsState();
    const float pad = ImGui::GetStyle().ItemSpacing.x * 0.5f;
    const float x = ImGui::GetWindowPos().x - ImGui::GetScrollX() + r.x0;
    float w = r.totalW;
    if (r.stacked) {
        ImGuiWindow *win = ImGui::GetCurrentWindow();
        w = win->WorkRect.Max.x - x;
    }
    *left  = x - pad;
    *right = x + w + pad;
}

/* Ends the row being drawn: measures it, and notes whether the mouse or the
   focus is in it for next frame's shading. */
inline void settingsRowClose() {
    SettingsRows &r = settingsRowsState();
    if (!r.rowOpen) return;
    r.rowOpen = false;
    const float sp     = ImGui::GetStyle().ItemSpacing.y;
    const float bottom = ImGui::GetCursorScreenPos().y - sp;
    const float height = bottom - r.rowTop;
    if (height <= 0.0f) return;
    float left, right;
    settingsRowsShadeX(&left, &right);
    const ImVec2 rowMin(left, r.rowTop - sp * 0.5f);
    const ImVec2 rowMax(right, bottom + sp * 0.5f);

    ImGuiContext &g = *ImGui::GetCurrentContext();
    bool hot = false;
    if (g.NavHighlightItemUnderNav) {
        /* Steered by the controller or the keys: the row holding the
           focused control. */
        ImGuiWindow *w  = ImGui::GetCurrentWindow();
        ImGuiWindow *nw = g.NavWindow;
        if (g.NavId != 0 && nw != nullptr &&
            (nw == w || nw->RootWindowForNav == w->RootWindowForNav)) {
            ImRect nav = ImGui::WindowRectRelToAbs(nw, nw->NavRectRel[g.NavLayer]);
            ImVec2 c((nav.Min.x + nav.Max.x) * 0.5f, (nav.Min.y + nav.Max.y) * 0.5f);
            hot = c.x >= rowMin.x && c.x < rowMax.x && c.y >= rowMin.y && c.y < rowMax.y;
        }
    } else {
        hot = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
              ImGui::IsMouseHoveringRect(rowMin, rowMax, false);
    }
    if (hot) {
        r.nextHot       = r.rowIndex;
        r.nextHotHeight = height;
    }
}

/* Starts a row: ends the one before, and shades this one when it was the
   row under the mouse or the focus. */
inline void settingsRowOpen() {
    SettingsRows &r = settingsRowsState();
    settingsRowClose();
    r.rowIndex++;
    r.rowOpen = true;
    ImGui::SetCursorPosX(r.x0);
    r.rowTop = ImGui::GetCursorScreenPos().y;
    if (r.rowIndex == r.hotRow && r.hotHeight > 0.0f) {
        const float sp = ImGui::GetStyle().ItemSpacing.y;
        float left, right;
        settingsRowsShadeX(&left, &right);
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(left, r.rowTop - sp * 0.5f),
            ImVec2(right, r.rowTop + r.hotHeight + sp * 0.5f),
            ImGui::GetColorU32(ImGuiCol_Header, 0.35f),
            ImGui::GetStyle().FrameRounding);
    }
}

/* Starts a tab's rows. The id keeps the tab's name column width, and the
   shaded row, from frame to frame. */
inline void settingsRowsBegin(const char *id) {
    SettingsRows &r = settingsRowsState();
    const float font = ImGui::GetFontSize();
    const float labelCap = font * SETTINGS_ROWS_NAME_CAP;
    ImGuiStorage *st = ImGui::GetStateStorage();
    r.key     = ImGui::GetID(id);
    float widest = st->GetFloat(r.key, labelCap);
    r.x0      = ImGui::GetCursorPosX();
    r.labelW  = widest < labelCap ? widest : labelCap;
    r.gap     = font * SETTINGS_ROWS_GAP;
    r.valueW  = font * SETTINGS_ROWS_VALUE_W;
    r.indentW = font * SETTINGS_ROWS_INDENT;
    r.totalW  = r.labelW + r.gap + r.valueW;
    r.valueX  = r.x0 + r.labelW + r.gap;
    r.stacked = r.totalW > ImGui::GetContentRegionAvail().x;
    if (r.stacked) {
        r.valueX = r.x0 + r.indentW;
        float avail = ImGui::GetContentRegionAvail().x - r.indentW;
        if (r.valueW > avail) r.valueW = avail;
        r.totalW = ImGui::GetContentRegionAvail().x;
    }
    r.active        = true;
    r.baseIndent    = 0;
    r.widestSeen    = 0.0f;
    r.rowOpen       = false;
    r.rowIndex      = -1;
    r.hotRow        = st->GetInt(r.key + 1, -1);
    r.hotHeight     = st->GetFloat(r.key + 2, 0.0f);
    r.nextHot       = -1;
    r.nextHotHeight = 0.0f;
}

/* Sets every following row in by this many steps, for a run of settings
   that all depend on the one above them; 0 ends the run. */
inline void settingsRowsIndent(int steps) {
    settingsRowsState().baseIndent = steps;
}

inline void settingsRowsEnd() {
    SettingsRows &r = settingsRowsState();
    settingsRowClose();
    ImGuiStorage *st = ImGui::GetStateStorage();
    if (r.widestSeen > 0.0f) st->SetFloat(r.key, r.widestSeen);
    st->SetInt(r.key + 1, r.nextHot);
    st->SetFloat(r.key + 2, r.nextHotHeight);
    r.active = false;
}

/* A row's name, with its tooltip, then the cursor at the control column with
   the shared width set for the control drawn next. indent sets a setting
   that depends on the one above in a little. The name is plain text, so the
   controller and keyboard pass over it to the control. Returns true when the
   name was clicked, for a tick box row to toggle on. */
inline bool settingsRowLabel(const char *text, const char *tip = nullptr,
                             int indent = 0, const char *tipMore = nullptr) {
    SettingsRows &r = settingsRowsState();
    settingsRowOpen();
    const float in = r.indentW * (float)(indent + r.baseIndent);
    /* Names written for "Name: [value]" lose the colon: the column says
       which value is whose. */
    const char *end = text + strlen(text);
    while (end > text && (end[-1] == ':' || end[-1] == ' ')) end--;
    const float w = ImGui::CalcTextSize(text, end).x + in;
    if (w > r.widestSeen) r.widestSeen = w;
    ImGui::SetCursorPosX(r.x0 + in);
    ImGui::AlignTextToFramePadding();
    /* A name wider than the column wraps inside it rather than run under
       the control. */
    const bool wrap = !r.stacked && w > r.labelW + 0.5f;
    if (wrap) ImGui::PushTextWrapPos(r.x0 + r.labelW);
    ImGui::TextUnformatted(text, end);
    if (wrap) ImGui::PopTextWrapPos();
    settingsRowTip(tip, tipMore, true);
    const bool clicked = ImGui::IsItemClicked();
    if (r.stacked) {
        ImGui::SetCursorPosX(r.valueX + in);
    } else {
        ImGui::SameLine(r.valueX);
    }
    ImGui::SetNextItemWidth(r.valueW);
    return clicked;
}

/* A row with nothing in the name column: the cursor goes straight to the
   control column, for a button or the skin's tiles. */
inline void settingsRowValueOnly(int indent = 0) {
    SettingsRows &r = settingsRowsState();
    settingsRowOpen();
    if (r.stacked) {
        ImGui::SetCursorPosX(r.valueX + r.indentW * (float)(indent + r.baseIndent));
    } else {
        ImGui::SetCursorPosX(r.valueX);
    }
}

/* A tick box row: the box in the control column, the name on the left
   ticking it too, as a box's own label does. In the narrow form the name
   goes after the box, as a plain tick box draws it. */
inline bool settingsRowCheckbox(const char *label, bool *v,
                                const char *tip = nullptr, int indent = 0,
                                const char *tipMore = nullptr) {
    SettingsRows &r = settingsRowsState();
    ImGui::PushID(label);
    bool changed;
    if (r.stacked) {
        settingsRowOpen();
        ImGui::SetCursorPosX(r.x0 + r.indentW * (float)(indent + r.baseIndent));
        changed = ImGui::Checkbox(label, v);
        settingsRowTip(tip, tipMore, true);
    } else {
        const bool nameClicked = settingsRowLabel(label, tip, indent, tipMore);
        changed = ImGui::Checkbox("##box", v);
        settingsRowTip(tip, tipMore, true);
        if (nameClicked && !changed) {
            *v = !*v;
            changed = true;
        }
    }
    ImGui::PopID();
    return changed;
}

/* The width of a button with this label. */
inline float settingsRowButtonWidth(const char *label) {
    return ImGui::CalcTextSize(label, nullptr, true).x +
           ImGui::GetStyle().FramePadding.x * 2.0f;
}

/* For a field or picker that shares its row with buttons as wide as
   othersW (their spacing included): sets the width that leaves them room
   inside the control column. */
inline void settingsRowSplit(float othersW) {
    SettingsRows &r = settingsRowsState();
    float w = r.valueW - othersW;
    const float least = ImGui::GetFontSize() * 4.0f;
    if (w < least) w = least;
    ImGui::SetNextItemWidth(w);
}

/* The same, for one button after the field. */
inline void settingsRowSplitForButton(const char *buttonLabel) {
    settingsRowSplit(settingsRowButtonWidth(buttonLabel) +
                     ImGui::GetStyle().ItemSpacing.x);
}

/* The control column's width. */
inline float settingsRowValueWidth() {
    return settingsRowsState().valueW;
}

/* A group heading across both columns, no wider than the rows. */
inline void settingsRowHeading(const char *text) {
    SettingsRows &r = settingsRowsState();
    settingsRowClose();
    ImGui::SetCursorPosX(r.x0);
    ImGuiWindow *w = ImGui::GetCurrentWindow();
    const float saved = w->WorkRect.Max.x;
    if (!r.stacked) {
        const float right = ImGui::GetCursorScreenPos().x + r.totalW;
        if (right < saved) w->WorkRect.Max.x = right;
    }
    ImGui::SeparatorText(text);
    w->WorkRect.Max.x = saved;
}

/* A group heading across both columns that opens and closes the rows under
   it, no wider than the rows. Returns true while the group is open; the
   caller draws the group's rows only then. Open at first unless flags say
   otherwise. */
inline bool settingsRowGroup(const char *text,
                             ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_DefaultOpen) {
    SettingsRows &r = settingsRowsState();
    settingsRowClose();
    ImGui::SetCursorPosX(r.x0);
    ImGuiWindow *w = ImGui::GetCurrentWindow();
    const float saved = w->WorkRect.Max.x;
    if (!r.stacked) {
        const float right = ImGui::GetCursorScreenPos().x + r.totalW;
        if (right < saved) w->WorkRect.Max.x = right;
    }
    const bool open = ImGui::CollapsingHeader(text, flags);
    w->WorkRect.Max.x = saved;
    return open;
}

/* A picker row: the name, then a combo of count items at the shared width.
   Returns true when a new item was picked. Inside BeginDisabled it is the
   greyed row that shows a value set elsewhere. */
inline bool settingsRowCombo(const char *name, const char *id, int *v,
                             const char *const *items, int count,
                             const char *tip = nullptr, int indent = 0) {
    settingsRowLabel(name, tip, indent);
    const bool changed = ImGui::Combo(id, v, items, count);
    settingsRowTip(tip, nullptr, true);
    return changed;
}

/* A row that shows a value as text in the control column, for a setting
   that is read here but changed elsewhere. */
inline void settingsRowValueText(const char *name, const char *value,
                                 const char *tip = nullptr, int indent = 0) {
    settingsRowLabel(name, tip, indent);
    ImGui::TextUnformatted(value);
    settingsRowTip(tip, nullptr, true);
}

/* A short grey line under the row just drawn, in the control column, for
   what the control above it does when changed. It belongs to that row, so
   the row's shading takes it in. */
inline void settingsRowNoteUnder(const char *text) {
    SettingsRows &r = settingsRowsState();
    ImGui::SetCursorPosX(r.valueX);
    ImGui::PushTextWrapPos(r.stacked ? 0.0f : r.valueX + r.valueW);
    ImGui::PushStyleColor(ImGuiCol_Text,
                          ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
}

/* One short line across both columns, for the few notes a player needs to
   read without hovering: why a setting cannot be changed, or an error.
   Grey unless a colour is given. */
inline void settingsRowNote(const char *text, const ImVec4 *colour = nullptr) {
    SettingsRows &r = settingsRowsState();
    settingsRowClose();
    ImGui::SetCursorPosX(r.x0);
    ImGui::PushTextWrapPos(r.stacked ? 0.0f : r.x0 + r.totalW);
    if (colour != nullptr) {
        ImGui::PushStyleColor(ImGuiCol_Text, *colour);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text,
                              ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    }
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
}
