/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
*Name:          Scenario page view
*Filename:      scenario_page_view.cpp
*Purpose:
*  Draws the page a script describes for itself. See
*  scenario_page_view.h.
*
*  Every element is drawn at the cursor and told how wide it
*  may be, so an element reads the same at the top of a page
*  and in the third cell of a row.
*********************************************************/

#include <SDL3/SDL.h>
#include <float.h>
#include <math.h>

#include "imgui.h"
#include "imgui_internal.h" /* ImGui::RenderCheckMark, ImDrawListSplitter */
#include "imgui_dialog_utils.h"
#include "../wb_theme.h"
#include "lobby/lobby_internal.h" /* lobbyRenderLockBadge */

extern "C" {
#include "../../lang.h"
#include "../../../scenario/scenario_store.h"
}
#include "scenario_page_eval.h"
#include "scenario_page_view.h"

/* ── Panels ─────────────────────────────────────────────────────────── */

#define SCN_PAGE_PANELS_MAX 16

static struct {
    const char      *name;
    ScnPagePanelDraw draw;
} s_panels[SCN_PAGE_PANELS_MAX];
static int s_numPanels = 0;

extern "C" void scenarioPagePanelRegister(const char *name,
                                          ScnPagePanelDraw draw) {
    int i;

    if (name == NULL || name[0] == '\0' || draw == NULL) return;
    for (i = 0; i < s_numPanels; i++) {
        if (SDL_strcmp(s_panels[i].name, name) == 0) break;
    }
    if (i >= SCN_PAGE_PANELS_MAX) return;
    s_panels[i].name = name;
    s_panels[i].draw = draw;
    if (i == s_numPanels) s_numPanels++;
}

static ScnPagePanelDraw scnPagePanelFind(const char *name) {
    for (int i = 0; i < s_numPanels; i++) {
        if (SDL_strcmp(s_panels[i].name, name) == 0) return s_panels[i].draw;
    }
    return NULL;
}

/* ── Values ─────────────────────────────────────────────────────────── */

struct ScnPageDraw {
    ScnPageView   *v;
    const ScnPage *p;
    float          s;
    int            preset;       /* the preset the values are, or -1       */
    bool           customActive; /* Custom is lit, and what it opens drawn */
    bool           keepCustom;   /* Custom was pressed, or a value changed
                                    under it: it stays lit even on values
                                    that are a preset's                    */
    bool           hidesCovered; /* the page has a presets element         */
    bool           alignFrame;   /* text shares its line with a control    */
};

static int scnPageRowOf(const ScnPageView *v, const char *id) {
    const ScnSetting *s = scnSettingFind(v->rows, v->numRows, id);

    return s != NULL ? (int)(s - v->rows) : -1;
}

static bool scnPageRowLocked(const ScnPageView *v, int row) {
    return v->locked != NULL && v->locked[row];
}

/* The preset the values are, leaving out what the operator holds: that is not
 * the player's, so it does not make the rest Custom. */
static int scnPagePresetOf(const ScnPageView *v) {
    ScnSetting rows[SCN_SETTINGS_MAX];
    int32_t    values[SCN_SETTINGS_MAX];
    int        n = 0;

    for (int i = 0; i < v->numRows && n < SCN_SETTINGS_MAX; i++) {
        if (scnPageRowLocked(v, i)) continue;
        rows[n]   = v->rows[i];
        values[n] = v->values[i];
        n++;
    }
    return scnPresetMatch(v->page, rows, values, n);
}

static bool scnPageGet(void *ud, const char *name, char *out,
                       size_t outLen) {
    const ScnPageView *v = (const ScnPageView *)ud;

    if (SDL_strncmp(name, "save.", 5) == 0) {
        return v->localSaves && v->file != NULL &&
               scenarioStoreText(v->file, name + 5, out, outLen);
    }
    if (SDL_strncmp(name, "setting.", 8) == 0) {
        int row = scnPageRowOf(v, name + 8);

        if (row < 0) return false;
        scnSettingToText(&v->rows[row], v->values[row], out, outLen);
        return true;
    }
    return false;
}

extern "C" void scenarioPageViewChange(ScnPageView *v, const char *id,
                                       int32_t value) {
    int row = scnPageRowOf(v, id);
    int i;

    if (row < 0 || !v->canEdit || scnPageRowLocked(v, row) ||
        !scnSettingValueOk(&v->rows[row], value) || v->values[row] == value) {
        return;
    }
    for (i = 0; i < v->numChanges; i++) {
        if (SDL_strcmp(v->changes[i].id, id) == 0) break;
    }
    if (i >= SCN_SETTINGS_MAX) return;
    SDL_strlcpy(v->changes[i].id, id, sizeof(v->changes[i].id));
    v->changes[i].value = value;
    if (i == v->numChanges) v->numChanges++;
}

extern "C" void scenarioSettingText(const ScnSetting *st, int32_t v,
                                    char *out, size_t outLen) {
    MessageArgs args = {};

    if (st->type == SCN_SETTING_TYPE_CHOICE) {
        const char *w = scnSettingChoiceText(st, v);

        if (w == NULL) w = "";
        if (v == st->def) {
            SDL_strlcpy(args.string1, w, sizeof(args.string1));
            SDL_snprintf(out, outLen, "%s",
                         langGetTextFmt(
                             STR_DLGLOBBY_DETAILS_SETTING_CHOICE_DEFAULT,
                             &args));
        } else {
            SDL_snprintf(out, outLen, "%s", w);
        }
        return;
    }

    if (st->type == SCN_SETTING_TYPE_BOOL) {
        langid id;

        if (v == st->def) {
            id = v != 0 ? STR_DLGLOBBY_DETAILS_SETTING_ON_DEFAULT
                        : STR_DLGLOBBY_DETAILS_SETTING_OFF_DEFAULT;
        } else {
            id = v != 0 ? STR_DLGLOBBY_DETAILS_SETTING_ON
                        : STR_DLGLOBBY_DETAILS_SETTING_OFF;
        }
        SDL_snprintf(out, outLen, "%s", langGetText(id));
        return;
    }
    if (v == st->def) {
        args.number = v;
        SDL_snprintf(out, outLen, "%s",
                     langGetTextFmt(STR_DLGLOBBY_DETAILS_SETTING_DEFAULT,
                                    &args));
    } else {
        SDL_snprintf(out, outLen, "%ld", (long)v);
    }
}

/* ── One element's parts ────────────────────────────────────────────── */

static bool scnPageHolds(const ScnPageDraw *d, int node, int attr) {
    return !scnPageHas(d->p, node, attr) ||
           scnPageCondHolds(scnPageAttr(d->p, node, attr), scnPageGet, d->v);
}

/* Whether an element is drawn now: its own condition, and for a control the
 * presets cover, that the player is on Custom. */
static bool scnPageShown(const ScnPageDraw *d, int node) {
    if (!scnPageHolds(d, node, SCN_PAGE_A_WHEN)) return false;
    if (d->p->nodes[node].type == SCN_PAGE_SETTING) {
        const char *id = scnPageAttr(d->p, node, SCN_PAGE_A_SETTING);

        if (scnPageRowOf(d->v, id) < 0) return false;
        if (d->hidesCovered && !d->customActive &&
            scnPresetsCover(d->p, id)) {
            return false;
        }
    }
    return true;
}

static void scnPageText(const ScnPageDraw *d, int node, int attr, char *out,
                        size_t outLen) {
    scnPageFormat(scnPageAttr(d->p, node, attr), scnPageGet, d->v, out,
                  outLen);
}

static ImVec4 scnPageAccent(void) {
    return wbThemeColor(g_theme->hostTagText);
}

static ImVec4 scnPageColor(const char *name, ImVec4 other) {
    if (SDL_strcmp(name, "good") == 0) return wbThemeColor(g_theme->statusReady);
    if (SDL_strcmp(name, "warn") == 0) return wbThemeColor(g_theme->statusHighPing);
    if (SDL_strcmp(name, "bad") == 0) return wbThemeColor(g_theme->statusDisconnected);
    if (SDL_strcmp(name, "accent") == 0) return scnPageAccent();
    if (SDL_strcmp(name, "muted") == 0) {
        return ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    }
    return other;
}

static void scnPageColored(ImVec4 col, const char *text) {
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
}

/* A frame round what body draws, w wide. body is told the width inside it.
 * look is asked for the colours after the body, when what the mouse is over is
 * known. A splitter of its own rather than the draw list's one, because frames
 * nest. */
template <typename F, typename L>
static void scnPageFrame(float w, float pad, F body, L look) {
    ImDrawListSplitter splitter;
    ImDrawList        *dl    = ImGui::GetWindowDrawList();
    const ImVec2       start = ImGui::GetCursorScreenPos();
    const ImVec2       inside(start.x + pad, start.y + pad);
    ImVec2             end;
    ImU32              fill  = ImGui::GetColorU32(ImGuiCol_FrameBg);
    ImU32              line  = 0;
    float              thick = 1.0f;

    splitter.Split(dl, 2);
    splitter.SetCurrentChannel(dl, 1);
    ImGui::SetCursorScreenPos(inside);
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - pad * 2.0f);
    /* An empty frame still has a top left corner. */
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    ImGui::SetCursorScreenPos(inside);
    body(w - pad * 2.0f);
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    end = ImVec2(start.x + w, ImGui::GetItemRectMax().y + pad);
    look(start, end, &fill, &line, &thick);
    splitter.SetCurrentChannel(dl, 0);
    dl->AddRectFilled(start, end, fill, 6.0f);
    if (line != 0) dl->AddRect(start, end, line, 6.0f, 0, thick);
    splitter.Merge(dl);
    ImGui::SetCursorScreenPos(start);
    ImGui::Dummy(ImVec2(w, end.y - start.y));
}

static ImVec2 scnPageFactSize(const ScnPageDraw *d, const char *label,
                              const char *value) {
    ImVec2 ls = ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize() * 0.8f,
                                                FLT_MAX, 0.0f, label);
    ImVec2 vs = ImGui::CalcTextSize(value);

    return ImVec2(SDL_max(ls.x, vs.x) + 20.0f * d->s,
                  ls.y + vs.y + 12.0f * d->s);
}

static void scnPageFact(const ScnPageDraw *d, int node, float w) {
    char         label[SCN_PAGE_VALUE_LEN];
    char         value[SCN_PAGE_VALUE_LEN];
    ImDrawList  *dl    = ImGui::GetWindowDrawList();
    const ImVec2 p     = ImGui::GetCursorScreenPos();
    const float  labelH = ImGui::GetFontSize() * 0.8f;
    ImVec2       size;

    scnPageText(d, node, SCN_PAGE_A_LABEL, label, sizeof(label));
    scnPageText(d, node, SCN_PAGE_A_VALUE, value, sizeof(value));
    size = scnPageFactSize(d, label, value);
    if (size.x > w) size.x = w;
    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y),
                      ImGui::GetColorU32(ImGuiCol_FrameBg), 6.0f);
    dl->PushClipRect(p, ImVec2(p.x + size.x, p.y + size.y), true);
    dl->AddText(ImGui::GetFont(), labelH,
                ImVec2(p.x + 10.0f * d->s, p.y + 5.0f * d->s),
                ImGui::GetColorU32(ImGuiCol_TextDisabled), label);
    dl->AddText(ImVec2(p.x + 10.0f * d->s, p.y + 7.0f * d->s + labelH),
                ImGui::GetColorU32(scnPageColor(
                    scnPageAttr(d->p, node, SCN_PAGE_A_COLOR),
                    ImGui::GetStyleColorVec4(ImGuiCol_Text))),
                value);
    dl->PopClipRect();
    ImGui::Dummy(size);
}

static float scnPageButtonWidth(const char *text) {
    return ceilf(ImGui::CalcTextSize(text, NULL, true).x) +
           ImGui::GetStyle().FramePadding.x * 4.0f;
}

/* The presets and Custom, as buttons that wrap. Pressing a preset gives every
 * setting the presets cover its value; pressing Custom changes nothing and
 * opens their own controls. */
static void scnPagePresets(ScnPageDraw *d, float w) {
    ScnPageView *v    = d->v;
    const float  left = ImGui::GetCursorScreenPos().x;
    const float  gap  = 6.0f * d->s;

    ImGui::PushID("presets");
    for (int i = 0; i <= (int)d->p->numPresets; i++) {
        const bool  custom = i == (int)d->p->numPresets;
        const char *name   = custom ? langGetText(STR_DLGLOBBY_PRESET_CUSTOM)
                                    : d->p->presets[i].name;
        const bool  lit = custom ? d->customActive
                                 : !d->customActive && d->preset == i;
        const float bw  = SDL_min(ImGui::CalcTextSize(name).x +
                                      ImGui::GetStyle().FramePadding.x * 4.0f,
                                  w);

        if (i > 0 && ImGui::GetItemRectMax().x + gap + bw <= left + w) {
            ImGui::SameLine(0.0f, gap);
        }
        ImGui::PushID(i);
        if (lit) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.55f, 0.15f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.65f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.10f, 0.45f, 0.10f, 1.0f));
        }
        /* The lit one stays at full strength for a player who can only look,
           because it is what they are looking for. */
        ImGui::BeginDisabled(!v->canEdit && !lit);
        if (ImGui::Button(name, ImVec2(bw, 0.0f)) && v->canEdit) {
            d->keepCustom = custom;
            for (int r = 0; !custom && r < v->numRows; r++) {
                if (!scnPresetsCover(d->p, v->rows[r].id)) continue;
                scenarioPageViewChange(v, v->rows[r].id,
                                       scnPresetValue(d->p, i, &v->rows[r]));
            }
        }
        ImGui::EndDisabled();
        if (lit) ImGui::PopStyleColor(3);
        ImGui::PopID();
    }
    ImGui::PopID();
}

/* One setting: its label, and its control at the right. */
static void scnPageSetting(ScnPageDraw *d, int row, const char *label,
                           float w) {
    ScnPageView      *v      = d->v;
    const ScnSetting *st     = &v->rows[row];
    const int32_t     value  = v->values[row];
    const bool        locked = scnPageRowLocked(v, row);
    const float       left   = ImGui::GetCursorPosX();
    const float       ctlW   = SDL_min(ImGui::GetFontSize() * 9.0f, w * 0.5f);
    const float       lockW  = locked ? ImGui::GetTextLineHeight() +
                                            ImGui::GetStyle().ItemSpacing.x
                                      : 0.0f;
    int32_t           to     = value;
    char              shown[64];

    if (label == NULL || label[0] == '\0') {
        label = st->label[0] != '\0' ? st->label : st->id;
    }
    ImGui::PushID(st->id);
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(left + w - ctlW - ImGui::GetStyle().ItemSpacing.x);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::PopTextWrapPos();
    ImGui::SameLine();
    ImGui::SetCursorPosX(left + w - ctlW);
    scenarioSettingText(st, value, shown, sizeof(shown));
    ImGui::BeginDisabled(locked && v->canEdit);
    if (!v->canEdit) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(shown);
    } else if (st->type == SCN_SETTING_TYPE_BOOL) {
        bool on = value != 0;

        if (ImGui::Checkbox("##value", &on)) to = on ? 1 : 0;
    } else {
        ImGui::SetNextItemWidth(ctlW - lockW);
        if (ImGui::BeginCombo("##value", shown)) {
            const int choices = (int)scnSettingChoices(st);

            for (int c = 0; c < choices; c++) {
                const int32_t pick = (int32_t)((int64_t)st->min +
                                               (int64_t)c * st->step);
                char          item[64];

                scenarioSettingText(st, pick, item, sizeof(item));
                ImGui::PushID(c);
                if (ImGui::Selectable(item, pick == value)) to = pick;
                ImGui::PopID();
                if (pick == value) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
    }
    ImGui::EndDisabled();
    if (locked) lobbyRenderLockBadge();
    ImGui::EndGroup();
    ImGui::PopID();
    if (locked && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s",
                          langGetText(STR_DLGLOBBY_DETAILS_SETTING_LOCKED_TIP));
    }
    if (to != value) {
        scenarioPageViewChange(v, st->id, to);
        if (scnPresetsCover(d->p, st->id)) d->keepCustom = true;
    }
}

/* The number an attribute reads as, 0 for one that is not a number. */
static int scnPageNumber(const ScnPageDraw *d, int node, int attr) {
    char text[SCN_PAGE_TEXT_MAX + 1];

    scnPageText(d, node, attr, text, sizeof(text));
    return SDL_atoi(text);
}

/* A button: pressing it gives each setting it names its value, which the
 * script worked out when the page was made, and asks the caller for the bots
 * it adds. */
static void scnPageButton(ScnPageDraw *d, int node, float w) {
    ScnPageView *v   = d->v;
    const char  *set = scnPageAttr(d->p, node, SCN_PAGE_A_SET);
    char         text[SCN_PAGE_TEXT_MAX + 1];
    char         id[SCN_PAGE_NAME_LEN];
    char         value[SCN_PAGE_VALUE_LEN];

    const bool   adds = scnPageHas(d->p, node, SCN_PAGE_A_ADD_BOT);

    scnPageText(d, node, SCN_PAGE_A_TEXT, text, sizeof(text));
    ImGui::BeginDisabled(!v->canEdit || (adds && !v->canAddBots));
    ImGui::PushID("button");
    if (ImGui::Button(text, ImVec2(SDL_min(scnPageButtonWidth(text), w),
                                   0.0f))) {
        while (scnPageSetNext(&set, id, sizeof(id), value, sizeof(value))) {
            int     row = scnPageRowOf(v, id);
            int32_t to;

            if (row < 0 || !scnSettingFromText(&v->rows[row], value, &to)) {
                continue;
            }
            scenarioPageViewChange(v, id, to);
            if (scnPresetsCover(d->p, id)) d->keepCustom = false;
        }
        if (adds) {
            scnPageText(d, node, SCN_PAGE_A_ADD_BOT, v->addMode,
                        sizeof(v->addMode));
            v->addBots = scnPageHas(d->p, node, SCN_PAGE_A_BOTS)
                             ? scnPageNumber(d, node, SCN_PAGE_A_BOTS)
                             : 1;
            v->addTeam = scnPageNumber(d, node, SCN_PAGE_A_TEAM);
        }
    }
    ImGui::PopID();
    ImGui::EndDisabled();
}

static void scnPageCheck(const ScnPageDraw *d, int node) {
    const bool   on   = scnPageHolds(d, node, SCN_PAGE_A_ON);
    const float  size = ImGui::GetTextLineHeight();
    ImDrawList  *dl   = ImGui::GetWindowDrawList();
    const ImVec2 p    = ImGui::GetCursorScreenPos();
    const ImVec2 q(p.x + size, p.y + size);
    char         text[SCN_PAGE_TEXT_MAX + 1];

    if (on) {
        dl->AddRectFilled(p, q,
                          ImGui::GetColorU32(wbThemeColor(g_theme->statusReady)),
                          3.0f);
        ImGui::RenderCheckMark(dl, ImVec2(p.x + size * 0.2f, p.y + size * 0.2f),
                               IM_COL32(255, 255, 255, 255), size * 0.6f);
    } else {
        dl->AddRect(p, q, ImGui::GetColorU32(ImGuiCol_TextDisabled), 3.0f);
    }
    ImGui::Dummy(ImVec2(size, size));
    scnPageText(d, node, SCN_PAGE_A_TEXT, text, sizeof(text));
    if (text[0] != '\0') {
        ImGui::SameLine();
        ImGui::TextUnformatted(text);
    }
}

/* ── Layout ─────────────────────────────────────────────────────────── */

static void scnPageColumn(ScnPageDraw *d, int first, float w);
static void scnPageRow(ScnPageDraw *d, const int *nodes, int n, float w);

/* A box, or an option: a box that is pressed to give its setting a value and
 * is lit while the setting has it. */
static void scnPageBox(ScnPageDraw *d, int node, float w) {
    ScnPageView *v      = d->v;
    const bool   option = d->p->nodes[node].type == SCN_PAGE_OPTION;
    int          row    = -1;
    int32_t      value  = 0;
    bool         lit;

    if (option) {
        row = scnPageRowOf(v, scnPageAttr(d->p, node, SCN_PAGE_A_SETTING));
        if (row >= 0 &&
            !scnSettingFromText(&v->rows[row],
                                scnPageAttr(d->p, node, SCN_PAGE_A_VALUE),
                                &value)) {
            row = -1;
        }
    }
    lit = row >= 0 && v->values[row] == value;
    scnPageFrame(
        w, 8.0f * d->s,
        [&](float inner) {
            char   label[SCN_PAGE_TEXT_MAX + 1];
            ImVec4 col = ImGui::GetStyleColorVec4(option ? ImGuiCol_Text
                                                         : ImGuiCol_TextDisabled);

            scnPageText(d, node, SCN_PAGE_A_LABEL, label, sizeof(label));
            if (label[0] != '\0') {
                scnPageColored(lit ? scnPageAccent() : col, label);
            }
            scnPageColumn(d, d->p->nodes[node].child, inner);
        },
        [&](ImVec2 start, ImVec2 end, ImU32 *fill, ImU32 *line, float *thick) {
            if (row >= 0 && v->canEdit && !scnPageRowLocked(v, row)) {
                /* Over the whole box, and after what the box holds: a control
                   inside it was given to ImGui first and keeps the mouse. */
                ImGui::SetCursorScreenPos(start);
                if (ImGui::InvisibleButton("##pick",
                                           ImVec2(end.x - start.x,
                                                  end.y - start.y),
                                           ImGuiButtonFlags_EnableNav)) {
                    scenarioPageViewChange(v, v->rows[row].id, value);
                    if (scnPresetsCover(d->p, v->rows[row].id)) {
                        d->keepCustom = true;
                    }
                }
                imguiHandOnHover();
                if (ImGui::IsItemHovered()) {
                    *fill = ImGui::GetColorU32(ImGuiCol_FrameBgHovered);
                }
            }
            *line = ImGui::GetColorU32(ImGuiCol_Border);
            if (lit) {
                *line  = ImGui::GetColorU32(scnPageAccent());
                *thick = 2.0f;
            }
        });
}

/* The children to draw now, an unknown element's own in its place. */
static int scnPageGather(const ScnPageDraw *d, int first, int *out, int n) {
    for (int i = first; i >= 0 && n < SCN_PAGE_NODES_MAX;
         i = d->p->nodes[i].next) {
        if (!scnPageShown(d, i)) continue;
        if (d->p->nodes[i].type == SCN_PAGE_UNKNOWN) {
            n = scnPageGather(d, d->p->nodes[i].child, out, n);
        } else {
            out[n++] = i;
        }
    }
    return n;
}

static void scnPageNodeDraw(ScnPageDraw *d, int node, float w) {
    const ScnPageNode *n     = &d->p->nodes[node];
    const char        *color = scnPageAttr(d->p, node, SCN_PAGE_A_COLOR);
    char               text[1024];

    ImGui::PushID(node);
    ImGui::BeginDisabled(!scnPageHolds(d, node, SCN_PAGE_A_ENABLED));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
    if (d->alignFrame &&
        (n->type == SCN_PAGE_TEXT || n->type == SCN_PAGE_HEADING ||
         n->type == SCN_PAGE_CHECK)) {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() +
                             ImGui::GetStyle().FramePadding.y);
    }
    switch (n->type) {
    case SCN_PAGE_ROW: {
        int kids[SCN_PAGE_NODES_MAX];
        int k = scnPageGather(d, n->child, kids, 0);

        if (k > 0) scnPageRow(d, kids, k, w);
        break;
    }
    case SCN_PAGE_BOX:
    case SCN_PAGE_OPTION:
        scnPageBox(d, node, w);
        break;
    case SCN_PAGE_HEADING:
        scnPageText(d, node, SCN_PAGE_A_TEXT, text, sizeof(text));
        ImGui::PushFont(NULL, ImGui::GetStyle().FontSizeBase * 1.15f);
        scnPageColored(scnPageColor(color, scnPageAccent()), text);
        ImGui::PopFont();
        break;
    case SCN_PAGE_TEXT:
    case SCN_PAGE_RULE:
        scnPageText(d, node, SCN_PAGE_A_TEXT, text, sizeof(text));
        scnPageColored(
            scnPageColor(color, ImGui::GetStyleColorVec4(ImGuiCol_Text)), text);
        break;
    case SCN_PAGE_FACT:
        scnPageFact(d, node, w);
        break;
    case SCN_PAGE_GOAL:
        scnPageText(d, node, SCN_PAGE_A_TEXT, text, sizeof(text));
        scnPageFrame(
            w, 10.0f * d->s,
            [&](float) {
                scnPageColored(scnPageAccent(),
                               langGetText(STR_SPPICK_HOW_TO_WIN));
                ImGui::TextUnformatted(text);
            },
            [&](ImVec2, ImVec2, ImU32 *, ImU32 *line, float *) {
                ImVec4 a = scnPageAccent();

                *line = ImGui::GetColorU32(ImVec4(a.x, a.y, a.z, 0.6f));
            });
        break;
    case SCN_PAGE_PRESETS:
        if (d->p->numPresets > 0) scnPagePresets(d, w);
        break;
    case SCN_PAGE_SETTING: {
        int row = scnPageRowOf(
            d->v, scnPageAttr(d->p, node, SCN_PAGE_A_SETTING));

        scnPageText(d, node, SCN_PAGE_A_LABEL, text, sizeof(text));
        if (row >= 0) scnPageSetting(d, row, text, w);
        break;
    }
    case SCN_PAGE_BUTTON:
        scnPageButton(d, node, w);
        break;
    case SCN_PAGE_CHECK:
        scnPageCheck(d, node);
        break;
    case SCN_PAGE_LINE: {
        const ImVec2 p = ImGui::GetCursorScreenPos();

        ImGui::GetWindowDrawList()->AddLine(
            p, ImVec2(p.x + w, p.y), ImGui::GetColorU32(ImGuiCol_Separator));
        ImGui::Dummy(ImVec2(w, 1.0f));
        break;
    }
    case SCN_PAGE_PANEL: {
        ScnPagePanelDraw draw =
            scnPagePanelFind(scnPageAttr(d->p, node, SCN_PAGE_A_NAME));

        if (draw != NULL) {
            draw(d->v, w, d->s);
        } else {
            scnPageColumn(d, n->child, w);
        }
        break;
    }
    default:
        scnPageColumn(d, n->child, w);
        break;
    }
    ImGui::PopTextWrapPos();
    ImGui::EndDisabled();
    ImGui::PopID();
}

/* How wide an element asks to be in a row, or 0 for one that takes a share of
 * what the others leave. */
static float scnPageNatural(const ScnPageDraw *d, int node) {
    char text[1024];

    if (scnPageHas(d->p, node, SCN_PAGE_A_WEIGHT)) return 0.0f;
    switch (d->p->nodes[node].type) {
    case SCN_PAGE_TEXT:
        scnPageText(d, node, SCN_PAGE_A_TEXT, text, sizeof(text));
        return ceilf(ImGui::CalcTextSize(text).x) + 1.0f;
    case SCN_PAGE_HEADING:
        scnPageText(d, node, SCN_PAGE_A_TEXT, text, sizeof(text));
        return ceilf(ImGui::CalcTextSize(text).x * 1.15f) + 2.0f;
    case SCN_PAGE_BUTTON:
        scnPageText(d, node, SCN_PAGE_A_TEXT, text, sizeof(text));
        return scnPageButtonWidth(text);
    case SCN_PAGE_CHECK: {
        float w = ImGui::GetTextLineHeight();

        scnPageText(d, node, SCN_PAGE_A_TEXT, text, sizeof(text));
        if (text[0] != '\0') {
            w += ImGui::GetStyle().ItemSpacing.x + 1.0f +
                 ceilf(ImGui::CalcTextSize(text).x);
        }
        return w;
    }
    case SCN_PAGE_FACT: {
        char value[SCN_PAGE_VALUE_LEN];

        scnPageText(d, node, SCN_PAGE_A_LABEL, text, SCN_PAGE_VALUE_LEN);
        scnPageText(d, node, SCN_PAGE_A_VALUE, value, sizeof(value));
        return scnPageFactSize(d, text, value).x;
    }
    default:
        return 0.0f;
    }
}

static float scnPageWeight(const ScnPageDraw *d, int node) {
    const char *w = scnPageAttr(d->p, node, SCN_PAGE_A_WEIGHT);

    return w[0] >= '1' && w[0] <= '9' ? (float)(w[0] - '0') : 1.0f;
}

/* Side by side, going to a new line where the next one does not fit. A line's
 * spare width goes to the elements on it that take a share, by weight. */
static void scnPageRow(ScnPageDraw *d, const int *nodes, int n, float w) {
    const float gap      = 8.0f * d->s;
    const float shareMin = ImGui::GetFontSize() * 9.0f;
    const float left     = ImGui::GetCursorScreenPos().x;
    const bool  align    = d->alignFrame;
    float       y        = ImGui::GetCursorScreenPos().y;
    int         at       = 0;

    ImGui::BeginGroup();
    while (at < n) {
        float used    = 0.0f;
        float spare   = w;
        float weights = 0.0f;
        float x       = left;
        float bottom  = y;
        int   end;

        d->alignFrame = false;
        for (end = at; end < n; end++) {
            const int   type    = d->p->nodes[nodes[end]].type;
            const float natural = scnPageNatural(d, nodes[end]);
            const float between = end > at ? gap : 0.0f;
            const float need    = between + (natural > 0.0f ? natural : shareMin);

            if (end > at && used + need > w) break;
            used += need;
            spare -= between + natural;
            if (natural <= 0.0f) weights += scnPageWeight(d, nodes[end]);
            if (type == SCN_PAGE_SETTING || type == SCN_PAGE_PRESETS ||
                type == SCN_PAGE_BUTTON) {
                d->alignFrame = true;
            }
        }
        for (; at < end; at++) {
            float mine = scnPageNatural(d, nodes[at]);

            if (mine <= 0.0f) {
                mine = floorf(spare * scnPageWeight(d, nodes[at]) / weights);
            }
            if (mine > w) mine = w;
            ImGui::SetCursorScreenPos(ImVec2(x, y));
            ImGui::BeginGroup();
            scnPageNodeDraw(d, nodes[at], mine);
            ImGui::EndGroup();
            bottom = SDL_max(bottom, ImGui::GetItemRectMax().y);
            x += mine + gap;
        }
        y = bottom + (end < n ? ImGui::GetStyle().ItemSpacing.y : 0.0f);
    }
    d->alignFrame = align;
    ImGui::SetCursorScreenPos(ImVec2(left, y));
    ImGui::Dummy(ImVec2(w, 0.0f));
    ImGui::EndGroup();
}

/* One under another. Facts that follow each other share lines, and a run of
 * rules is headed. */
static void scnPageColumn(ScnPageDraw *d, int first, float w) {
    int        nodes[SCN_PAGE_NODES_MAX];
    const int  n     = scnPageGather(d, first, nodes, 0);
    const bool align = d->alignFrame;
    int        prev  = SCN_PAGE_UNKNOWN;

    d->alignFrame = false;
    for (int i = 0; i < n; i++) {
        const int type = d->p->nodes[nodes[i]].type;

        if (type == SCN_PAGE_FACT) {
            int end = i + 1;

            while (end < n && d->p->nodes[nodes[end]].type == SCN_PAGE_FACT) {
                end++;
            }
            scnPageRow(d, nodes + i, end - i, w);
            i = end - 1;
        } else {
            if (type == SCN_PAGE_RULE && prev != SCN_PAGE_RULE) {
                scnPageColored(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled),
                               langGetText(STR_SPPICK_HOW_IT_WORKS));
            }
            scnPageNodeDraw(d, nodes[i], w);
            if (type == SCN_PAGE_RULE) ImGui::Spacing();
        }
        prev = type;
    }
    d->alignFrame = align;
}

/* ── The page ───────────────────────────────────────────────────────── */

extern "C" bool scenarioPageViewHas(const ScnPage *page) {
    return page != NULL && (page->first >= 0 || page->numPresets > 0);
}

extern "C" void scenarioPageViewDraw(ScnPageView *v, float s) {
    ScnPageDraw   d    = {};
    ImGuiStorage *kept = ImGui::GetStateStorage();
    const float   w    = ImGui::GetContentRegionAvail().x;
    ImGuiID       id;

    v->numChanges = 0;
    if (!scenarioPageViewHas(v->page)) return;
    d.v      = v;
    d.p      = v->page;
    d.s      = s;
    d.preset = -1;

    ImGui::PushID(v->file != NULL ? v->file : "page");
    id = ImGui::GetID("##custom");
    d.keepCustom = v->canEdit && kept->GetBool(id, false);
    if (v->page->numPresets > 0) {
        d.preset       = scnPagePresetOf(v);
        d.customActive = d.keepCustom || d.preset < 0;
    }
    for (int i = 0; i < v->page->numNodes; i++) {
        if (v->page->nodes[i].type == SCN_PAGE_PRESETS) d.hidesCovered = true;
    }
    if (v->page->first >= 0) {
        scnPageColumn(&d, v->page->first, w);
    } else {
        /* Presets with no page round them: the buttons, and what they set. */
        scnPagePresets(&d, w);
        for (int i = 0; d.customActive && i < v->numRows; i++) {
            if (scnPresetsCover(v->page, v->rows[i].id)) {
                scnPageSetting(&d, i, NULL, w);
            }
        }
    }
    if (v->canEdit) kept->SetBool(id, d.keepCustom);
    ImGui::PopID();
}
