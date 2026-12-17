/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * players_panel.cpp - the in-game players panel. See players_panel.h.
 *
 * Every size here is in font units (em, the font size), so the panel follows
 * the UI scale and the Steam Deck's larger font without numbers of its own:
 *   row height        2.2 em, and at least 44 pt where it is touched
 *   badge icons       1.4 em, rasterised at that pixel size
 *   row toggles       chat, voice and pings in a column of their own at the
 *                     right of the name: 1.4 em icons in buttons 1.9 em wide,
 *                     and at least 44 pt square where they are touched
 *   counters inline   when they leave the name column 13 em; narrower, they
 *                     are in the Scores view only (layoutColumns)
 *   volume slider     8 em, down to 6 em where that keeps the open strip on
 *                     one line or the strip is narrow
 *   compact footer    the footer's buttons sit behind More on a touch
 *                     screen under 50 em wide, and on any panel under 36 em
 *                     wide or 22 em tall, so an open row does not squeeze
 *                     the list to a few lines
 */

#include "players_panel.h"

#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"

extern "C" {
#include "global.h"
#include "client_sim.h"
#include "client_net.h"
#include "player_flags.h"
#include "ping_display.h"
#include "../lang.h"
#include "../ui_mode.h"
#include "../tiles.h"
#if defined(WINBOLO_VOICE)
#include "../voice.h"
#endif
#include "sdl3imgui.h"
}

#include "dialogs/imgui_dialog_utils.h"
#include "dialogs/imgui_mute_widgets.h"
#include "dialogs/imgui_report_player.h"
#include "dialogs/dialog_footer.h"

/* winbolo.c: the server's Allow New Players switch the footer offers. */
extern "C" void windowMenuAllowNewPlayers_toggle(struct ClientSim *cs);
extern "C" bool allowNewPlayers;

/* ---- Panel state ---------------------------------------------------------- */

/* The open row's slot, or -1. One at a time. */
static int  s_openRow = -1;
/* Who was in that slot when the row was opened: the name, and the bits that
 * say which saved entry is theirs. The row's buttons act on the slot, so the
 * row closes when somebody else is in it. */
static char    s_openName[PLAYER_NAME_LEN] = "";
static uint8_t s_openFlags = 0;
#define OPEN_ROW_WHO_FLAGS (PLAYER_FLAG_BOT | PLAYER_FLAG_WBN_VERIFIED)
/* Put the keyboard / controller focus on the open row's first button on the
 * next frame (the row was opened from the keyboard or a controller), or back
 * on this row's line (-1: nowhere). */
static bool s_focusStrip = false;
/* Scroll the list so the whole open strip shows, for the first frames after
 * it opens: the focus moving onto its first button scrolls to that button
 * alone, a frame later, and would leave the rest of the strip cut off. */
static int s_scrollToStrip = 0;
static int  s_focusRowNext = -1;
/* The row the focus is on, for the controller's X (tick for alliance). */
static int  s_focusedRow = -1;
/* Showing the Scores view in place of the list. */
static bool s_scoresView = false;
/* The compact footer's More is open. */
static bool s_moreOpen = false;
/* The list had a scroll bar last frame: the column names over it are
 * laid out to the scroll bar's left. */
static bool s_listScrollbar = false;
/* Height the footer took last frame, so the list above it can be sized to
 * leave it room before it is drawn. */
static float s_footerH = 0.0f;
/* A Block that could not be stored (the saved list is full), shown in the
 * open strip until the row closes. */
static bool s_blockFailed = false;

bool playersPanelCloseOpenRow(void) {
    /* B or Escape over Report's window is that window's: it closes itself,
     * and the row under it stays open. */
    if (reportPlayerTakeCancel()) return true;
    if (s_openRow < 0) return false;
    s_focusRowNext = s_openRow;
    s_openRow = -1;
    s_focusStrip = false;
    s_blockFailed = false;
    return true;
}

static void openRowToggle(int slot, const PlayersPanelSlot *who, bool fromNav) {
    if (s_openRow == slot) {
        playersPanelCloseOpenRow();
        return;
    }
    s_openRow = slot;
    snprintf(s_openName, sizeof(s_openName), "%s", who->name ? who->name : "");
    s_openFlags = (uint8_t)(who->flags & OPEN_ROW_WHO_FLAGS);
    s_focusStrip = fromNav;
    s_scrollToStrip = 3;
    s_blockFailed = false;
}

/* ---- Layout helpers ------------------------------------------------------- */

static float panelEm(void) { return ImGui::GetFontSize(); }

/* Where fingers touch it: the touch layout, and the phone and tablet builds
 * whatever layout they are in. */
static bool panelIsTouch(void) {
    return uiModeIsTablet() || BOLO_MOBILE;
}

/* A button's height: one frame, and on a touch layout at least 40 pt. */
static float panelButtonH(void) {
    float h = ImGui::GetFrameHeight();
    if (panelIsTouch()) {
        const float touchH = 40.0f * sdl3ImguiPanelUiScale();
        if (touchH > h) h = touchH;
    }
    return h;
}

static float panelRowH(void) {
    float h = panelEm() * 2.2f;
    if (panelIsTouch()) {
        const float touchH = 44.0f * sdl3ImguiPanelUiScale();
        if (touchH > h) h = touchH;
    }
    return h;
}

/* A run of buttons that wraps: each call puts the next item on the current
 * line if `w` still fits before `right`, else starts a new line at `left`. */
typedef struct {
    float left;
    float right;
    bool  first;
} FlowLine;

static void flowBegin(FlowLine *fl, float left, float right) {
    fl->left = left;
    fl->right = right;
    fl->first = true;
}

static void flowPlace(FlowLine *fl, float w) {
    if (fl->first) {
        fl->first = false;
        return;
    }
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    ImGui::SameLine(0.0f, gap);
    const float x = ImGui::GetCursorScreenPos().x;
    if (x + w > fl->right) {
        ImGui::NewLine();
        ImGui::SetCursorScreenPos(ImVec2(fl->left, ImGui::GetCursorScreenPos().y));
    }
}

static float buttonW(const char *label) {
    return ImGui::CalcTextSize(label, NULL, true).x +
           ImGui::GetStyle().FramePadding.x * 2.0f;
}

/* A white-mask icon at `size`, tinted, with a tooltip. */
static void panelIcon(SDL_Texture *tex, float size, ImVec4 tint,
                      const char *tip) {
    if (!tex) {
        ImGui::Dummy(ImVec2(size, size));
        return;
    }
    ImGui::ImageWithBg((ImTextureID)tex, ImVec2(size, size), ImVec2(0, 0),
                       ImVec2(1, 1), ImVec4(0, 0, 0, 0), tint);
    if (tip) imguiHelpTooltip(tip);
}

/* A five-pointed star's outline in a `size` square at `at`: the same points
 * as data/ui/star_full.svg, for the not-allied mark. */
static void drawStarOutline(ImVec2 at, float size, ImU32 col) {
    static const float pts[10][2] = {
        {12.0f, 2.0f}, {15.09f, 8.26f}, {22.0f, 9.27f}, {17.0f, 14.14f},
        {18.18f, 21.02f}, {12.0f, 17.77f}, {5.82f, 21.02f}, {7.0f, 14.14f},
        {2.0f, 9.27f}, {8.91f, 8.26f},
    };
    ImVec2 p[10];
    const float k = size / 24.0f;
    for (int i = 0; i < 10; i++) {
        p[i] = ImVec2(at.x + pts[i][0] * k, at.y + pts[i][1] * k);
    }
    ImGui::GetWindowDrawList()->AddPolyline(p, 10, col, ImDrawFlags_Closed,
                                            SDL_max(1.0f, size / 14.0f));
}

/* ---- The counters --------------------------------------------------------- */

/* Column order is the end-of-round recap's: kills, deaths, base captures,
 * pill captures, builder kills, builder deaths. */
#define STAT_COLS 6

static unsigned statValue(const ClientPlayerStats *p, int c) {
    switch (c) {
        case 0:  return p->kills;
        case 1:  return p->deaths;
        case 2:  return p->baseCaptures;
        case 3:  return p->pillCaptures;
        case 4:  return p->lgmKills;
        default: return p->lgmDeaths;
    }
}

static const langid kStatColStr[STAT_COLS] = {
    STR_DLGLOBBY_LASTROUND_COL_KILLS,
    STR_DLGLOBBY_LASTROUND_COL_DEATHS,
    STR_DLGLOBBY_LASTROUND_COL_BASE,
    STR_DLGLOBBY_LASTROUND_COL_PILL,
    STR_DLGLOBBY_LASTROUND_COL_LGMK,
    STR_DLGLOBBY_LASTROUND_COL_LGMD,
};

/* The header mark for counter column c, drawn at the cursor: the map's own
 * art for what the column counts, with the written name on the tooltip, or
 * the written name alone where there is no art to draw. */
static void drawStatHeader(int c, SDL_Texture *tiles, float skullGap) {
    const char *label = langGetText(kStatColStr[c]);
    if (!tiles) {
        ImGui::TextUnformatted(label);
        return;
    }
    bool drewIcon = true;
    switch (c) {
        case 0:
            sdl3ImguiPanelDrawAtlasIcon(tiles, TANK_SELF_0_X, TANK_SELF_0_Y,
                                        TILE_SIZE_X, TILE_SIZE_Y);
            break;
        case 1:
            drewIcon = sdl3ImguiPanelDrawSkull(1.0f);
            break;
        case 2:
            sdl3ImguiPanelDrawAtlasIcon(tiles, BASE_GOOD_X, BASE_GOOD_Y,
                                        TILE_SIZE_X, TILE_SIZE_Y);
            break;
        case 3:
            sdl3ImguiPanelDrawAtlasIcon(tiles, PILL_EVIL15_X, PILL_EVIL15_Y,
                                        TILE_SIZE_X, TILE_SIZE_Y);
            break;
        case 4:
            sdl3ImguiPanelDrawAtlasIcon(tiles, LGM0_X, LGM0_Y,
                                        LGM_WIDTH, LGM_HEIGHT);
            break;
        default:
            /* The builder with a small skull after him: "builders lost",
             * against the previous column's bare builder for the ones you
             * killed. */
            sdl3ImguiPanelDrawAtlasIcon(tiles, LGM0_X, LGM0_Y,
                                        LGM_WIDTH, LGM_HEIGHT);
            imguiHelpTooltip(label);
            ImGui::SameLine(0.0f, skullGap);
            drewIcon = sdl3ImguiPanelDrawSkull(PLAYERS_SKULL_BADGE_SCALE);
            break;
    }
    if (drewIcon) imguiHelpTooltip(label);
    else          ImGui::TextUnformatted(label);
}

/* ---- One frame's layout --------------------------------------------------- */

typedef struct {
    struct ClientSim *cs;
    PlayersPanelSlot  slots[PANEL_SLOTS];
    ClientPlayerStats stats[PANEL_SLOTS];
    bool              isAlly[PANEL_SLOTS];
    int               self;          /* -1 for a spectator */
    PlayerBitMap      talkingMap;
    float             em;
    float             rowH;
    float             iconPx;        /* badges and toggles: 1.4 em */
    bool              showStats;     /* counters on the rows */
    bool              scores;        /* the Scores view */
    /* x positions, screen space, fixed for every row */
    float             left;          /* the rows' left edge */
    float             right;         /* the rows' right edge */
    float             checkX, starX, flagX, nameX;
    float             nameRight;     /* where the name and its badges stop */
    float             togglesX;      /* the chat / voice / pings column */
    float             toggleW;       /* one toggle's button */
    float             toggleH;
    float             toggleGap;
    float             statColW;
    float             statsLeft;     /* left edge of the counter block */
    float             pingRight;     /* the ping's right edge */
    float             chevronX;
    float             skullGap;
    float             statIconW[STAT_COLS];
} PanelLayout;

static float statsBlockW(const PanelLayout *L) {
    return L->statColW * STAT_COLS;
}

/* Centre x for content `w` wide in counter column c. */
static float statCentreX(const PanelLayout *L, int c, float w) {
    return IM_TRUNC(L->statsLeft + L->statColW * (float)c +
                    (L->statColW - w) * 0.5f);
}

/* How far the last column's builder-and-skull header is moved right of
 * centre, so the builder rather than the pair sits over the number. */
static float statLastHeaderNudge(void) {
    return IM_TRUNC(ImGui::GetTextLineHeight() * (2.0f / 9.0f));
}

static void pingText(const PlayersPanelSlot *s, char *buf, size_t n) {
    if (s->ping > 0) snprintf(buf, n, "%d ms", (int)s->ping);
    else             snprintf(buf, n, "---");
}

static void layoutColumns(PanelLayout *L) {
    const ImGuiStyle &sty = ImGui::GetStyle();
    const float gap = sty.ItemSpacing.x;
    const float checkW = ImGui::GetFrameHeight();
    float flagW = 0.0f;
    sdl3ImguiFlagSize(&flagW, NULL);
    flagW *= 1.2f;

    L->checkX = L->left + L->em * 0.4f;
    L->starX  = L->checkX + checkW + gap;
    L->flagX  = L->starX + L->em * 1.2f + gap;
    L->nameX  = L->flagX + flagW + gap;

    /* The ping column holds a three-digit ping, so the counters to its left
     * start at the same x on every row; a ping of a second or more reaches
     * into the gap before it. */
    const float pingW = ImGui::CalcTextSize("999 ms").x;
    L->chevronX  = L->right - L->em * 1.2f;
    L->pingRight = L->scores ? L->right - L->em * 0.4f : L->chevronX - gap;

    /* One width for all six counter columns, so they read as a grid: the
     * widest of the single-sprite header art, a two-digit count and the
     * widest count on the list now, with 0.6 em between columns. The builder-and-skull mark of the last
     * column can be wider than that; what it reaches past the column on the
     * right (drawColumnHeader nudges it right) is kept clear of the ping
     * rather than widening all six. */
    const float lineH = ImGui::GetTextLineHeight();
    const ImVec2 tileSz = sdl3ImguiPanelAtlasIconSize(TILE_SIZE_X, TILE_SIZE_Y);
    const float lgmW = sdl3ImguiPanelAtlasIconSize(LGM_WIDTH, LGM_HEIGHT).x;
    L->skullGap = IM_TRUNC(lineH * 0.25f);
    const float iconW[STAT_COLS] = {
        tileSz.x, lineH, tileSz.x, tileSz.x, lgmW,
        lgmW + L->skullGap + lineH * PLAYERS_SKULL_BADGE_SCALE,
    };
    float colW = ImGui::CalcTextSize("99").x;
    for (int c = 0; c < STAT_COLS; c++) {
        L->statIconW[c] = iconW[c];
        if (c < STAT_COLS - 1 && iconW[c] > colW) colW = iconW[c];
        unsigned most = 0;
        for (int i = 0; i < PANEL_SLOTS; i++) {
            const unsigned v = statValue(&L->stats[i], c);
            if (v > most) most = v;
        }
        if (most > 99) {
            char num[16];
            snprintf(num, sizeof(num), "%u", most);
            const float w = ImGui::CalcTextSize(num).x;
            if (w > colW) colW = w;
        }
    }
    L->statColW = colW + L->em * 0.6f;
    float lastExtra = (iconW[STAT_COLS - 1] - L->statColW) * 0.5f +
                      statLastHeaderNudge();
    if (lastExtra < 0.0f) lastExtra = 0.0f;
    const float statsRight = L->pingRight - pingW - gap * 2.0f - lastExtra;
    L->statsLeft = statsRight - statsBlockW(L);

    /* A wide panel spaces the columns out, up to an em more each, from
     * what the name column has beyond 22 em. */
    const float spare = L->statsLeft - L->em * 0.5f - L->nameX - L->em * 22.0f;
    if (spare > 0.0f) {
        L->statColW += SDL_min(spare / (float)STAT_COLS, L->em);
        L->statsLeft = statsRight - statsBlockW(L);
    }

    /* The toggles: a 1.4 em icon in a button with a little room round it,
     * and on a touch layout a button at least 44 pt each way, as the rows
     * are. */
    L->toggleW = IM_ROUND(L->iconPx + L->em * 0.5f);
    L->toggleH = IM_ROUND(L->iconPx + L->em * 0.4f);
    if (panelIsTouch()) {
        const float touch = IM_ROUND(44.0f * sdl3ImguiPanelUiScale());
        if (touch > L->toggleW) L->toggleW = touch;
        if (touch > L->toggleH) L->toggleH = touch;
    }
    if (L->toggleH > L->rowH) L->toggleH = L->rowH;
    L->toggleGap = IM_ROUND(L->em * 0.15f);
    const float togglesW = L->toggleW * 3.0f + L->toggleGap * 2.0f;

    /* Counters on the rows wherever they leave the name and its badges
     * room: a name and its badges take about 9 em, and the toggles their
     * column after that. Narrower, they are in the Scores view only. */
    const float nameMinW = L->em * 9.0f + togglesW + L->em * 0.8f;
    L->showStats = L->scores ||
                   L->statsLeft - L->em * 0.5f - L->nameX >= nameMinW;

    /* The toggles sit at the right end of the name's room, the same x on
     * every row, so they read as a column of controls apart from the
     * platform and account badges that follow the name. */
    L->nameRight = L->showStats ? L->statsLeft - L->em * 0.5f
                                : L->pingRight - ImGui::CalcTextSize("999 ms").x - L->em;
    L->togglesX = IM_ROUND(L->nameRight - togglesW);
}

/* ---- Rows ----------------------------------------------------------------- */

/* One player's row, the cursor left at the start of the next. */
static void drawRow(PanelLayout *L, int slot, int stripe) {
    struct ClientSim *cs = L->cs;
    const PlayersPanelSlot *s = &L->slots[slot];
    const bool isSelf = (slot == L->self);
    const bool isBot  = (s->flags & PLAYER_FLAG_BOT) != 0;
    const bool canOpen = !isSelf && !L->scores;
    const bool isOpen = canOpen && s_openRow == slot;
    ImDrawList *dl = ImGui::GetWindowDrawList();

    const ImVec2 top(L->left, ImGui::GetCursorScreenPos().y);
    const ImVec2 bot(L->right, top.y + L->rowH);
    const bool hovered = canOpen &&
        ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
        ImGui::IsMouseHoveringRect(top, bot, false);

    /* The row's background: the zebra, your own row darker, the open row in
     * the selection colour, and the hover over whichever it is. Painted
     * before anything on the row is submitted, so it is underneath. */
    if (stripe & 1) {
        dl->AddRectFilled(top, bot, ImGui::GetColorU32(ImGuiCol_TableRowBgAlt));
    }
    if (isSelf) dl->AddRectFilled(top, bot, IM_COL32(0, 0, 0, 64));
    if (isOpen) dl->AddRectFilled(top, bot, ImGui::GetColorU32(ImGuiCol_Header));
    if (hovered) dl->AddRectFilled(top, bot, ImGui::GetColorU32(ImGuiCol_HeaderHovered));
    dl->AddLine(ImVec2(top.x, bot.y - 1.0f), ImVec2(bot.x, bot.y - 1.0f),
                ImGui::GetColorU32(ImGuiCol_TableBorderLight));

    /* The whole row is one Selectable, for the click, the focus stop and A.
     * It is drawn first so the cells land over it; AllowOverlap leaves the
     * alliance tick clickable on its own. Its own hover and press colours
     * are cleared because the band above paints them, evenly, where ImGui
     * would drop the hover while the pointer crosses the tick. */
    ImGui::SetCursorScreenPos(top);
    if (canOpen) {
        char id[32];
        snprintf(id, sizeof(id), "##prow%d", slot);
        if (s_focusRowNext == slot) {
            ImGui::SetKeyboardFocusHere();
            s_focusRowNext = -1;
        }
        ImGui::PushStyleColor(ImGuiCol_Header,        ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive,  ImVec4(0, 0, 0, 0));
        if (ImGui::Selectable(id, isOpen,
                              ImGuiSelectableFlags_AllowOverlap |
                              ImGuiSelectableFlags_NoAutoClosePopups,
                              ImVec2(L->right - L->left, L->rowH))) {
            const bool fromNav = ImGui::GetIO().NavVisible ||
                                 !ImGui::IsMouseReleased(ImGuiMouseButton_Left);
            openRowToggle(slot, s, fromNav);
        }
        ImGui::PopStyleColor(3);
        if (ImGui::IsItemFocused()) s_focusedRow = slot;
        imguiHandOnHover();
    } else {
        ImGui::Dummy(ImVec2(L->right - L->left, L->rowH));
    }

    auto cyAt = [&](float x, float h) {
        ImGui::SetCursorScreenPos(ImVec2(x, top.y + (L->rowH - h) * 0.5f));
    };
    /* Text is lifted a little: ImGui's line box has room above the capitals
     * and almost none below, so a box centred on the row sits the letters
     * low. The same 12% the lobby's list uses. */
    auto cyText = [&](float x) {
        const float h = ImGui::GetTextLineHeight();
        ImGui::SetCursorScreenPos(ImVec2(x, top.y + (L->rowH - h) * 0.5f -
                                            L->em * 0.12f));
    };

    /* Alliance tick: its own control and its own focus stop. */
    if (!isSelf) {
        char id[32];
        snprintf(id, sizeof(id), "##chk%d", slot);
        cyAt(L->checkX, ImGui::GetFrameHeight());
        bool checked = s->checked;
        if (ImGui::Checkbox(id, &checked)) {
            clientSimTogglePlayerCheckState(cs, (BYTE)slot);
        }
        if (ImGui::IsItemFocused()) s_focusedRow = slot;

        /* Alliance star: gold when allied with you, an empty outline when
         * not. */
        const float starPx = L->em * 1.2f;
        cyAt(L->starX, starPx);
        if (L->isAlly[slot]) {
            panelIcon(sdl3ImguiPanelIcon(PANEL_ICON_STAR_FULL), starPx,
                      ImVec4(1, 1, 1, 1), langGetText(STR_DLGPLAYERS_TIP_ALLIED));
        } else {
            drawStarOutline(ImGui::GetCursorScreenPos(), starPx,
                            ImGui::GetColorU32(ImGuiCol_TextDisabled));
            ImGui::Dummy(ImVec2(starPx, starPx));
            imguiHelpTooltip(langGetText(STR_DLGPLAYERS_TIP_NOT_ALLIED));
        }
    }

    /* Flag. A bot has no country. */
    if (!isBot && s->country && s->country[0] != '\0') {
        float flagH = 0.0f;
        /* drawCountryFlagWithTip draws at the badge size; scale the font so
         * the flag grows with the 1.4 em badges beside it. */
        ImGui::SetWindowFontScale(1.2f);
        sdl3ImguiFlagSize(NULL, &flagH);
        cyAt(L->flagX, flagH);
        drawCountryFlagWithTip(s->country);
        ImGui::SetWindowFontScale(1.0f);
    }

    /* Name, then the badges after it, cut off before the toggles' column
     * rather than drawn over it. */
    ImGui::PushClipRect(ImVec2(L->nameX, top.y),
                        ImVec2(L->togglesX - L->em * 0.6f, bot.y), true);
    char fallback[16];
    const char *label = s->name && s->name[0] ? s->name : NULL;
    if (!label) {
        snprintf(fallback, sizeof(fallback), "%d", slot + 1);
        label = fallback;
    }
    const bool unfielded = clientSimSlotIsUnfielded(cs, (BYTE)slot);
    if (unfielded) {
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * 0.45f);
    }
    cyText(L->nameX);
    ImGui::TextUnformatted(label);
    if (unfielded) ImGui::PopStyleVar();
    if (isSelf) {
        ImGui::SameLine(0.0f, L->em * 0.3f);
        cyText(ImGui::GetCursorScreenPos().x);
        ImGui::TextDisabled("%s", langGetText(STR_DLGPLAYERS_YOU));
    }
    /* Platform, verified shield and Steam (the bot chip for a bot), at
     * 1.4 em: renderPlayerNameEx sizes them off the font, so the font is
     * scaled for the call. */
    ImGui::SameLine(0.0f, L->em * 0.4f);
    {
        const float x = ImGui::GetCursorScreenPos().x;
        ImGui::SetWindowFontScale(1.4f);
        cyAt(x, L->iconPx);
        RenderPlayerNameOpts nameOpts = { L->isAlly[slot], true };
        renderPlayerNameEx(NULL, s->flags, s->clientType, "", false, &nameOpts);
        ImGui::SetWindowFontScale(1.0f);
    }
    ImGui::PopClipRect();

    /* The toggles: chat, voice and pings, each muted or let through with one
     * click, the same cells the lobby's list draws. Grey while that part
     * reaches you, the red badge while you have muted it. They come after
     * the row's Selectable, so a click on one is the toggle's and does not
     * open the row. Your own row has only the voice cell, which turns your
     * microphone off and on; a bot's has only the pings, hidden for this
     * game. */
    {
        const float ty = IM_ROUND(top.y + (L->rowH - L->toggleH) * 0.5f);
        float tx = L->togglesX;
        auto nextCell = [&]() {
            if (ImGui::IsItemFocused()) s_focusedRow = slot;
            tx += L->toggleW + L->toggleGap;
        };
        ImGui::SetCursorScreenPos(ImVec2(tx, ty));
        renderPlayerChatMuteCell(cs, slot, s->flags, isSelf, L->iconPx,
                                 L->toggleW, L->toggleH);
        nextCell();
        ImGui::SetCursorScreenPos(ImVec2(tx, ty));
#if defined(WINBOLO_VOICE)
        if (isBot) {
            ImGui::Dummy(ImVec2(L->toggleW, L->toggleH));
        } else {
            renderPlayerMicCell(cs, slot, s->flags, L->talkingMap, isSelf,
                                L->iconPx, L->toggleW, L->toggleH, true);
        }
#else
        ImGui::Dummy(ImVec2(L->toggleW, L->toggleH));
#endif
        nextCell();
        ImGui::SetCursorScreenPos(ImVec2(tx, ty));
        renderPlayerPingMuteCell(cs, slot, isSelf, L->iconPx,
                                 L->toggleW, L->toggleH);
        nextCell();
    }

    /* Counters. */
    if (L->showStats) {
        for (int c = 0; c < STAT_COLS; c++) {
            char num[16];
            snprintf(num, sizeof(num), "%u", statValue(&L->stats[slot], c));
            cyText(statCentreX(L, c, ImGui::CalcTextSize(num).x));
            ImGui::TextUnformatted(num);
        }
    }

    /* Ping, right-aligned, in its band colour. */
    {
        char ping[16];
        pingText(s, ping, sizeof(ping));
        cyText(L->pingRight - ImGui::CalcTextSize(ping).x);
        ImGui::PushStyleColor(ImGuiCol_Text,
            imguiPingBandColor(cs ? clientSimGetPlayerPingBand(cs, (BYTE)slot)
                                  : pingBandClassify(s->ping)));
        ImGui::TextUnformatted(ping);
        ImGui::PopStyleColor();
    }

    /* The open / closed mark. */
    if (canOpen) {
        const float sz = L->em * 0.35f;
        const ImVec2 c(L->chevronX + L->em * 0.5f, top.y + L->rowH * 0.5f);
        const ImU32 col = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        if (isOpen) {
            dl->AddTriangleFilled(ImVec2(c.x - sz, c.y - sz * 0.5f),
                                  ImVec2(c.x + sz, c.y - sz * 0.5f),
                                  ImVec2(c.x, c.y + sz * 0.6f), col);
        } else {
            dl->AddTriangleFilled(ImVec2(c.x - sz * 0.5f, c.y - sz),
                                  ImVec2(c.x - sz * 0.5f, c.y + sz),
                                  ImVec2(c.x + sz * 0.6f, c.y), col);
        }
    }

    /* On to the next line, a row down. */
    ImGui::SetCursorScreenPos(ImVec2(L->left, bot.y));
}

#if defined(WINBOLO_VOICE)
/* The open strip's volume slider, `w` by `h` at the cursor: a dark track
 * filled up to the value, the handle at the fill's end and the percentage
 * written inside it. The strip behind it is drawn in the frame
 * colour, so an ordinary slider's frame would not show against it. */
static bool volumeSlider(const char *id, int *pct, int maxPct, float w, float h) {
    const ImGuiStyle &sty = ImGui::GetStyle();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + w, p0.y + h);
    const ImGuiID wid = ImGui::GetID(id);
    const bool active = ImGui::GetActiveID() == wid;
    const bool hovered = ImGui::IsWindowHovered() &&
                         ImGui::IsMouseHoveringRect(p0, p1);

    /* The track and the fill go under the slider, which draws only its
     * handle and text: the handle's travel is ImGui's (2 px in from each end,
     * GrabMinSize wide). */
    const float grabW = SDL_max(sty.GrabMinSize, h * 0.35f);
    ImVec4 track = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    track.x *= 0.7f; track.y *= 0.7f; track.z *= 0.7f; track.w = 1.0f;
    if (hovered || active) {
        track.x += 0.04f; track.y += 0.04f; track.z += 0.04f;
    }
    dl->AddRectFilled(p0, p1, ImGui::GetColorU32(track), sty.FrameRounding);
    const float t = maxPct > 0 ? (float)*pct / (float)maxPct : 0.0f;
    const float travelL = p0.x + 2.0f + grabW * 0.5f;
    const float travelR = p1.x - 2.0f - grabW * 0.5f;
    const float fillR = travelL + (travelR - travelL) * SDL_clamp(t, 0.0f, 1.0f);
    dl->AddRectFilled(p0, ImVec2(fillR, p1.y), ImGui::GetColorU32(ImGuiCol_Button),
                      sty.FrameRounding, ImDrawFlags_RoundCornersLeft);

    ImGui::PushStyleColor(ImGuiCol_FrameBg,        ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive,  ImVec4(0, 0, 0, 0));
    /* The handle in the accent colour, so it stands out from the fill. */
    ImVec4 grab = ImGui::GetStyleColorVec4(ImGuiCol_CheckMark);
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, grab);
    grab.x = SDL_min(1.0f, grab.x + 0.15f);
    grab.y = SDL_min(1.0f, grab.y + 0.15f);
    grab.z = SDL_min(1.0f, grab.z + 0.15f);
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, grab);
    ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, grabW);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        ImVec2(sty.FramePadding.x, (h - ImGui::GetFontSize()) * 0.5f));
    ImGui::SetNextItemWidth(w);
    const bool changed = ImGui::SliderInt(id, pct, 0, maxPct, "");
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(5);

    /* The percentage, on whichever side of the handle has the room: the
     * handle is at the middle for 100%, where centred text would sit under
     * it. */
    char text[16];
    snprintf(text, sizeof(text), "%d%%", *pct);
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const float inset = sty.FramePadding.x;
    const float tx = (*pct * 2 >= maxPct) ? p0.x + inset : p1.x - inset - ts.x;
    dl->AddText(ImVec2(tx, p0.y + (h - ts.y) * 0.5f),
                ImGui::GetColorU32(ImGuiCol_Text), text);
    return changed;
}
#endif

/* The strip of buttons under the open row. Ordinary buttons, so the D-pad
 * walks them; what they set goes into the saved mute list. Chat and voice
 * are muted from the row's own toggles, so they have no buttons here.
 *
 * Three groups: Hide / Show pings, the volume, and Block with Report to its
 * right. They share one line where they fit, Block and Report at the right
 * end. Where they do not, Hide pings takes the first line and the volume and
 * Block and Report the next, still at the right; and on a strip too narrow
 * even for that, each group has its own line. */
static void drawOpenStrip(PanelLayout *L, int slot) {
    struct ClientSim *cs = L->cs;
    const PlayersPanelSlot *s = &L->slots[slot];
    const bool isBot = (s->flags & PLAYER_FLAG_BOT) != 0;
    const ImGuiStyle &sty = ImGui::GetStyle();
    const float pad = L->em * 0.5f;
    const float gap = sty.ItemSpacing.x;
    const float lineGap = L->em * 0.4f;
    const float btnH = panelButtonH();
    ImDrawList *dl = ImGui::GetWindowDrawList();

    const float top = ImGui::GetCursorScreenPos().y;
    ImDrawListSplitter split;
    split.Split(dl, 2);
    split.SetCurrentChannel(dl, 1);
    ImGui::PushID(slot);

    const float left = L->left + pad * 1.5f;
    const float right = L->right - pad;
    const float avail = right - left;

    const unsigned saved = sdl3ImguiPlayerSavedMutes((unsigned char)slot);
    bool focusFirst = s_focusStrip;
    s_focusStrip = false;
    auto takeFocus = [&]() {
        if (focusFirst) {
            ImGui::SetKeyboardFocusHere();
            focusFirst = false;
        }
    };

    /* What the strip holds this frame, and each group's width. */
    struct MuteBtn { langid off, on; unsigned bit; bool isOn; const char *label; };
    MuteBtn mutes[1];
    int muteCount = 0;
    mutes[muteCount++] = { STR_DLGPLAYERS_HIDE_PINGS, STR_DLGPLAYERS_SHOW_PINGS,
                           SAVED_MUTE_PINGS, clientSimIsPingMuted(cs, (uint8_t)slot), NULL };
    float muteW = 0.0f;
    for (int i = 0; i < muteCount; i++) {
        mutes[i].label = langGetText(mutes[i].isOn ? mutes[i].on : mutes[i].off);
        muteW += buttonW(mutes[i].label) + (i > 0 ? gap : 0.0f);
    }

    const bool blocked = (saved & SAVED_MUTE_ALL) == SAVED_MUTE_ALL;
    const char *blockLabel = langGetText(blocked ? STR_BLOCKED_UNBLOCK : STR_BLOCKED_BLOCK);
    const float blockW = isBot ? 0.0f : buttonW(blockLabel);
    /* Report, after Block: WinBolo.net's report form for this player. */
    const char *reportLabel = langGetText(STR_REPORT_BUTTON);
    const float reportW = isBot ? 0.0f : buttonW(reportLabel);
    const float reportRoom = isBot ? 0.0f : gap + reportW;
    /* Block sits at least an em clear of whatever is before it. */
    const float blockLead = isBot ? 0.0f : L->em;

    /* The slider is 8 em, and gives up to 2 em of that where it lets the
     * strip keep to one line. */
    const float sliderMax = L->em * 8.0f, sliderMin = L->em * 6.0f;
    bool hasVolume = false;
    const char *volLabel = NULL;
    float volLabelW = 0.0f, sliderW = 0.0f;
#if defined(WINBOLO_VOICE)
    if (!isBot) {
        hasVolume = true;
        volLabel = langGetText(STR_DLGPLAYERS_VOLUME);
        volLabelW = ImGui::CalcTextSize(volLabel).x;
    }
#endif
    bool oneLine;
    if (hasVolume) {
        const float room = avail - (muteW + gap * 2.0f + volLabelW + gap +
                                    blockLead + blockW + reportRoom);
        oneLine = room >= sliderMin;
        sliderW = oneLine ? SDL_min(room, sliderMax)
                          : SDL_clamp(avail - volLabelW - gap, sliderMin, sliderMax);
    } else {
        oneLine = muteW + blockLead + blockW + reportRoom <= avail;
    }
    const float volW = volLabelW + gap + sliderW;
    const bool volBlockShare = volW + blockLead + blockW + reportRoom <= avail;

    float y = top + pad;
    float x = left;
    auto newLine = [&]() {
        y += btnH + lineGap;
        x = left;
    };

    /* The mute button. */
    for (int i = 0; i < muteCount; i++) {
        const float w = buttonW(mutes[i].label);
        if (i > 0) {
            x += gap;
            if (x + w > right) newLine();
        }
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        takeFocus();
        if (mutes[i].isOn) imguiPushMuteOnButton();
        const bool pressed = ImGui::Button(mutes[i].label, ImVec2(0, btnH));
        if (mutes[i].isOn) imguiPopButtonColours();
        imguiHandOnHover();
        x += w;
        if (!pressed) continue;
        const bool want = !mutes[i].isOn;
        /* A player goes into the saved list; a bot has no name worth
         * keeping and a full list has no room, so those pings are hidden for
         * this game only. */
        if (!sdl3ImguiSetPlayerSavedMute(cs, (unsigned char)slot,
                                         mutes[i].bit, want)) {
            sdl3ImguiSetPlayerGameMute(cs, (unsigned char)slot,
                                       mutes[i].bit, want);
        }
    }

#if defined(WINBOLO_VOICE)
    /* Their playback volume here, for this session: the same per-player
     * volume the row used to carry. Nothing arrives from a bot, a player
     * with no microphone or one who has muted their own, so it is greyed
     * for them. */
    if (hasVolume) {
        if (oneLine) x += gap * 2.0f;
        else         newLine();
        ImGui::SetCursorScreenPos(ImVec2(x, y + (btnH - ImGui::GetTextLineHeight()) * 0.5f));
        ImGui::TextDisabled("%s", volLabel);
        x += volLabelW + gap;
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        const bool hasMic  = (s->flags & PLAYER_FLAG_HAS_MIC) != 0;
        const bool selfMut = (s->flags & PLAYER_FLAG_VOICE_MUTED) != 0;
        const bool dead = !hasMic || selfMut;
        if (dead) ImGui::BeginDisabled();
        int pct = (int)(voiceGetPlayerVolume(slot) * 100.0f + 0.5f);
        takeFocus();
        if (volumeSlider("##vol", &pct, (int)(VOICE_PLAYER_VOLUME_MAX * 100.0f),
                         sliderW, btnH)) {
            voiceSetPlayerVolume(slot, (float)pct / 100.0f);
        }
        imguiHelpTooltip(langGetText(STR_PLAYER_TIP_VOICE_VOLUME));
        if (dead) ImGui::EndDisabled();
        x += sliderW;
    }
#endif

    /* Block / Unblock and Report, at the right end of their line. */
    if (!isBot) {
        if (!oneLine && !volBlockShare) newLine();
        else if (!oneLine && !hasVolume) newLine();
        float bx = right - reportRoom - blockW;
        if (bx < x + blockLead && x > left) bx = x + blockLead;
        if (bx < left) bx = left;
        ImGui::SetCursorScreenPos(ImVec2(bx, y));
        takeFocus();
        imguiPushDangerButton();
        if (ImGui::Button(blockLabel, ImVec2(0, btnH))) {
            s_blockFailed = !sdl3ImguiSetPlayerSavedMute(
                cs, (unsigned char)slot, SAVED_MUTE_ALL, !blocked);
        }
        imguiPopButtonColours();
        if (!blocked) imguiHelpTooltip(langGetText(STR_DLGPLAYERS_TIP_BLOCK));
        imguiHandOnHover();
        ImGui::SameLine(0.0f, gap);
        if (ImGui::Button(reportLabel, ImVec2(0, btnH))) {
            /* The name alone: the row adds the player's location to it. */
            char bare[PLAYER_NAME_LEN];
            if (!clientSimGetPlayerNameOf(cs, (BYTE)slot, bare, sizeof(bare))) {
                SDL_strlcpy(bare, s->name ? s->name : "", sizeof(bare));
            }
            reportPlayerStart(cs, slot, bare,
                              (s->flags & PLAYER_FLAG_WBN_VERIFIED) != 0);
        }
        imguiHelpTooltip(langGetText(STR_REPORT_TIP));
        imguiHandOnHover();
    }
    y += btnH;
    if (s_blockFailed) {
        ImGui::SetCursorScreenPos(ImVec2(left, y + lineGap));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.45f, 0.40f, 1.0f));
        ImGui::TextUnformatted(langGetText(STR_BLOCKED_LIST_FULL));
        ImGui::PopStyleColor();
        y = ImGui::GetCursorScreenPos().y - sty.ItemSpacing.y;
    }
    ImGui::PopID();

    /* The strip's background, now its height is known: a shade over the
     * list, with the accent bar down its left edge that ties it to the row
     * above. */
    const float bottom = y + pad;
    split.SetCurrentChannel(dl, 0);
    dl->AddRectFilled(ImVec2(L->left, top), ImVec2(L->right, bottom),
                      ImGui::GetColorU32(ImGuiCol_FrameBg));
    dl->AddRectFilled(ImVec2(L->left, top), ImVec2(L->left + L->em * 0.2f, bottom),
                      ImGui::GetColorU32(ImGuiCol_CheckMark));
    split.Merge(dl);
    if (s_scrollToStrip > 0) {
        s_scrollToStrip--;
        ImGui::ScrollToRect(ImGui::GetCurrentWindow(),
                            ImRect(ImVec2(L->left, top - L->rowH),
                                   ImVec2(L->right, bottom)));
    }
    ImGui::SetCursorScreenPos(ImVec2(L->left, bottom));
}

/* A blank line where a player who left mid-round sat: it keeps their place,
 * so the lines below do not move up under the pointer. */
static void drawBlankRow(PanelLayout *L, int stripe) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 top(L->left, ImGui::GetCursorScreenPos().y);
    const ImVec2 bot(L->right, top.y + L->rowH);
    if (stripe & 1) {
        dl->AddRectFilled(top, bot, ImGui::GetColorU32(ImGuiCol_TableRowBgAlt));
    }
    ImGui::Dummy(ImVec2(L->right - L->left, L->rowH));
    ImGui::SetCursorScreenPos(ImVec2(L->left, bot.y));
}

/* The column names over the rows. */
static void drawColumnHeader(PanelLayout *L) {
    const float y = ImGui::GetCursorScreenPos().y;
    const float h = ImGui::GetTextLineHeightWithSpacing() + L->em * 0.2f;
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::SetWindowFontScale(0.85f);
    ImGui::SetCursorScreenPos(ImVec2(L->nameX, y));
    ImGui::TextUnformatted(langGetText(STR_DLGLOBBY_LASTROUND_COL_NAME));
    const char *pingLabel = langGetText(STR_DLGPLAYERS_COL_PING);
    ImGui::SetCursorScreenPos(ImVec2(L->pingRight - ImGui::CalcTextSize(pingLabel).x, y));
    ImGui::TextUnformatted(pingLabel);
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopStyleColor();
    if (L->showStats) {
        SDL_Texture *tiles = sdl3ImguiPanelTilesTexture();
        for (int c = 0; c < STAT_COLS; c++) {
            float hx = statCentreX(L, c, L->statIconW[c]);
            /* The builder-and-skull pair centres between its two sprites;
             * nudged right, the builder sits over the number. */
            if (c == STAT_COLS - 1) hx += statLastHeaderNudge();
            ImGui::SetCursorScreenPos(ImVec2(hx, y));
            drawStatHeader(c, tiles, L->skullGap);
        }
    }
    ImGui::SetCursorScreenPos(ImVec2(L->left, y + h));
}

/* ---- Header and footer ---------------------------------------------------- */

static void drawHeader(struct ClientSim *cs, int playerCount, bool compact,
                       bool showClose, bool *open) {
    const ImGuiStyle &sty = ImGui::GetStyle();
    const float em = panelEm();
    const float btnH = panelButtonH();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 winPos = ImGui::GetWindowPos();
    const float winW = ImGui::GetWindowWidth();
    const float top = ImGui::GetCursorScreenPos().y;
    const float left = ImGui::GetCursorScreenPos().x;
    const float closeW = showClose ? em * 2.0f : 0.0f;
    const float right = winPos.x + winW - sty.WindowPadding.x - closeW;

    ImDrawListSplitter split;
    split.Split(dl, 2);
    split.SetCurrentChannel(dl, 1);

    ImGui::SetCursorScreenPos(ImVec2(left, top + em * 0.3f));
    FlowLine fl;
    flowBegin(&fl, left, right);

    char title[96];
    snprintf(title, sizeof(title), "%s (%d)",
             langGetText(STR_DLGPLAYERS_TITLE), playerCount);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(title);
    ImGui::SameLine(0.0f, em * 1.0f);
    fl.first = true;   /* the title is not a button: start the run here */

    /* Scores: a button that swaps the view, lit while the scores show. */
    {
        const char *label = langGetText(STR_DLGPLAYERS_SCORES);
        flowPlace(&fl, buttonW(label));
        const bool on = s_scoresView;
        if (on) {
            ImVec4 lit = ImGui::GetStyleColorVec4(ImGuiCol_CheckMark);
            lit.w = 0.75f;
            ImGui::PushStyleColor(ImGuiCol_Button, lit);
        }
        if (ImGui::Button(label, ImVec2(0, btnH))) {
            s_scoresView = !s_scoresView;
            playersPanelCloseOpenRow();
            s_focusRowNext = -1;
        }
        if (on) ImGui::PopStyleColor();
        imguiHandOnHover();
    }

    /* Selection: what the alliance request goes to. The label says so where
     * there is room for it. */
    if (!compact) {
        const char *sel = langGetText(STR_DLGPLAYERS_SELECT);
        ImGui::SameLine(0.0f, em * 1.0f);
        if (ImGui::GetCursorScreenPos().x + ImGui::CalcTextSize(sel).x < right) {
            ImGui::TextDisabled("%s", sel);
            ImGui::SameLine();
            fl.first = true;
        }
    }
    const struct { langid id; int which; } sels[4] = {
        { STR_DLGPLAYERS_ALL, 0 }, { STR_DLGPLAYERS_NONE, 1 },
        { STR_DLGPLAYERS_ALLIES, 2 }, { STR_DLGPLAYERS_NEARBY, 3 },
    };
    for (int i = 0; i < 4; i++) {
        const char *label = langGetText(sels[i].id);
        flowPlace(&fl, buttonW(label));
        if (ImGui::Button(label, ImVec2(0, btnH))) {
            switch (sels[i].which) {
                case 0: clientSimCheckAllNonePlayers(cs, true);  break;
                case 1: clientSimCheckAllNonePlayers(cs, false); break;
                case 2: clientSimCheckAlliedPlayers(cs);         break;
                default: clientSimCheckNearbyPlayers(cs);        break;
            }
        }
        imguiHandOnHover();
    }

    const float bottom = ImGui::GetCursorScreenPos().y + em * 0.3f;
    split.SetCurrentChannel(dl, 0);
    dl->AddRectFilled(ImVec2(winPos.x, top - sty.WindowPadding.y),
                      ImVec2(winPos.x + winW, bottom),
                      ImGui::GetColorU32(ImGuiCol_TitleBgActive));
    split.Merge(dl);

    if (showClose && open) {
        if (WBUI::DrawPanelCloseX()) *open = false;
    }
    ImGui::SetCursorScreenPos(ImVec2(left, bottom + sty.ItemSpacing.y));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
}

/* The alliance actions, the votes and the server switch: what the panel's
 * foot always offered. On a compact panel only More shows until it is
 * pressed, so the list keeps its height; an alliance request waiting for an
 * answer shows either way. */
static void drawFooter(struct ClientSim *cs, bool compact) {
    const ImGuiStyle &sty = ImGui::GetStyle();
    const float em = panelEm();
    const float btnH = panelButtonH();
    const float left = ImGui::GetCursorScreenPos().x;
    const float right = left + ImGui::GetContentRegionAvail().x;
    const float startY = ImGui::GetCursorScreenPos().y;

    ImGui::Separator();

    /* An alliance request to answer: here so a controller can reach it (the
     * overlay's own dialog takes no controller input). */
    {
        const char *reqName = NULL;
        BYTE reqNum = 0;
        if (sdl3ImguiPanelAlliancePending(&reqName, &reqNum)) {
            MessageArgs args = {};
            strncpy(args.playerName, reqName, sizeof(args.playerName) - 1);
            args.playerFlags = clientSimGetPlayerAccountFlags(cs, reqNum);
            clientSimGetPlayerCountryCode(cs, reqNum, args.playerCountry);
            ImGui::TextWrapped("%s", langGetTextFmt(STR_DLGALLIANCE_BLURB, &args));
            if (ImGui::Button(langGetText(STR_DLGALLIANCE_ACCEPT), ImVec2(0, btnH))) {
                clientSimAllianceAccept(cs, reqNum);
                sdl3ImguiPanelAllianceClearPending();
            }
            imguiHandOnHover();
            ImGui::SameLine();
            if (ImGui::Button(langGetText(STR_DLGALLIANCE_DECLINE), ImVec2(0, btnH))) {
                sdl3ImguiPanelAllianceClearPending();
            }
            imguiHandOnHover();
        }
    }

    if (compact) {
        const char *more = langGetText(STR_DLGPLAYERS_MORE);
        const bool lit = s_moreOpen;
        if (lit) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        if (ImGui::Button(more, ImVec2(-FLT_MIN, btnH))) s_moreOpen = !s_moreOpen;
        if (lit) ImGui::PopStyleColor();
        imguiHandOnHover();
        if (!s_moreOpen) {
            s_footerH = ImGui::GetCursorScreenPos().y - startY;
            return;
        }
    }

    const PanelAllianceState al = sdl3ImguiPanelAllianceState(cs);
    const bool votes = clientSimGetNetStatus(cs) == netRunning &&
                       clientSimIsLobbyAvailable(cs);

    /* One wrapping run: the alliance pair on the left, the votes pushed to
     * the right end where there is room for them. */
    FlowLine fl;
    flowBegin(&fl, left, right);
    const float fillW = compact ? (right - left - sty.ItemSpacing.x) * 0.5f : 0.0f;
    auto footButton = [&](const char *label) -> float {
        float w = compact ? fillW : buttonW(label);
        flowPlace(&fl, w);
        return w;
    };

    {
        const char *label = langGetText(STR_REQUEST_ALLIANCE);
        float w = footButton(label);
        if (!al.canRequest) ImGui::BeginDisabled();
        if (ImGui::Button(label, ImVec2(compact ? w : 0, btnH))) {
            clientSimRequestAllianceSelected(cs);
            sdl3ImguiNoteAllianceRequested();
        }
        imguiHandOnHover();
        if (!al.canRequest) ImGui::EndDisabled();
        if (al.rankedGame && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("%s", langGetText(STR_ALLIANCE_RANKED_DISABLED));
        }
    }
    {
        const char *label = langGetText(STR_LEAVE_ALLIANCE);
        float w = footButton(label);
        if (!al.canLeave) ImGui::BeginDisabled();
        if (ImGui::Button(label, ImVec2(compact ? w : 0, btnH))) {
            clientSimLeaveAllianceSelf(cs);
        }
        imguiHandOnHover();
        if (!al.canLeave) ImGui::EndDisabled();
    }

    /* The server's Allow New Players switch, on the same line as the
     * alliance pair where it fits, so the footer keeps to one line. */
    {
        const char *label = langGetText(STR_ALLOW_NEW_PLAYERS);
        const float w = ImGui::GetFrameHeight() + sty.ItemInnerSpacing.x +
                        ImGui::CalcTextSize(label, NULL, true).x;
        flowPlace(&fl, w);
        const float y = ImGui::GetCursorScreenPos().y;
        ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x,
                                         y + (btnH - ImGui::GetFrameHeight()) * 0.5f));
        bool anp = (bool)allowNewPlayers;
        if (ImGui::Checkbox(label, &anp)) {
            windowMenuAllowNewPlayers_toggle(cs);
        }
    }

    bool surrDisabled = false;
    bool meUnassigned = false;
    if (votes) {
        /* Teams with a human on them, for the surrender precondition. */
        bool teamSeen[17] = {0};
        int activeTeams = 0;
        for (int i = 0; i < PANEL_SLOTS; i++) {
            const ClientLobbySlot *ls = clientSimGetLobbySlot(cs, (BYTE)i);
            if (!ls || !ls->connected || ls->isBot) continue;
            uint8_t t = ls->teamNumber;
            if (t == 0 || t > 16) continue;
            if (!teamSeen[t]) { teamSeen[t] = true; activeTeams++; }
        }
        const ClientLobbySlot *meSlot =
            clientSimGetLobbySlot(cs, clientSimGetMyPlayerNum(cs));
        meUnassigned = (meSlot && meSlot->teamNumber == 0);
        surrDisabled = (activeTeams != 2) || meUnassigned;

        const char *backLabel = langGetText(STR_VOTE_BACK_TO_LOBBY);
        const char *surrLabel = langGetText(STR_VOTE_SURRENDER);
        if (!compact) {
            /* Right-aligned as a pair when they fit on this line. */
            const float pairW = buttonW(backLabel) + sty.ItemSpacing.x + buttonW(surrLabel);
            flowPlace(&fl, pairW);
            const float wantX = right - pairW;
            if (ImGui::GetCursorScreenPos().x < wantX) {
                ImGui::SetCursorScreenPos(ImVec2(wantX, ImGui::GetCursorScreenPos().y));
            }
            fl.first = true;
        }
        float w = footButton(backLabel);
        if (ImGui::Button(backLabel, ImVec2(compact ? w : 0, btnH))) {
            clientSimNetSendGameVoteToggle(cs, GAME_VOTE_KIND_BACK_TO_LOBBY,
                                           GAME_VOTE_TOGGLE_OPEN_ONLY);
            clientSimSetGameVoteWidgetVisible(cs, GAME_VOTE_KIND_BACK_TO_LOBBY, true);
        }
        imguiHandOnHover();
        w = footButton(surrLabel);
        if (surrDisabled) ImGui::BeginDisabled();
        imguiPushDangerButton();
        if (ImGui::Button(surrLabel, ImVec2(compact ? w : 0, btnH))) {
            clientSimNetSendGameVoteToggle(cs, GAME_VOTE_KIND_SURRENDER,
                                           GAME_VOTE_TOGGLE_OPEN_ONLY);
            clientSimSetGameVoteWidgetVisible(cs, GAME_VOTE_KIND_SURRENDER, true);
        }
        imguiPopButtonColours();
        if (surrDisabled) ImGui::EndDisabled();
        if (surrDisabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("%s", langGetText(meUnassigned
                                                ? STR_VOTE_SURRENDER_PICK_TEAM_TIP
                                                : STR_VOTE_SURRENDER_TWO_TEAMS_TIP));
        }
    }

    /* A controller cannot hover for a disabled button's tooltip, so the
     * reasons are written out under the buttons instead. */
    if (uiShouldUseControllerMode()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        if (al.rankedGame) {
            ImGui::TextWrapped("%s", langGetText(STR_ALLIANCE_RANKED_DISABLED));
        }
        if (votes && surrDisabled) {
            ImGui::TextWrapped("%s", langGetText(meUnassigned
                                                 ? STR_VOTE_SURRENDER_PICK_TEAM_TIP
                                                 : STR_VOTE_SURRENDER_TWO_TEAMS_TIP));
        }
        ImGui::PopStyleColor();
    }

    /* Answers for a vote in flight: here so a controller can reach them. */
    if (votes) {
        static const uint8_t kinds[] = {
            GAME_VOTE_KIND_BACK_TO_LOBBY, GAME_VOTE_KIND_SURRENDER
        };
        for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
            const uint8_t vkind = kinds[k];
            ClientGameVoteSnapshot vs = {};
            if (!clientSimGetGameVote(cs, vkind, &vs)) continue;
            if (vs.active != GAME_VOTE_ACTIVE_RUNNING) continue;
            /* Surrender votes are the surrendering team's alone. */
            if (!clientSimMayAnswerGameVote(cs, vs.kind, vs.teamId)) continue;
            const char *vnm = langGetText(vkind == GAME_VOTE_KIND_BACK_TO_LOBBY
                                          ? STR_VOTE_BACK_TO_LOBBY
                                          : STR_VOTE_SURRENDER);
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%s: %u / %u", vnm, (unsigned)vs.yesCount,
                        (unsigned)vs.threshold);
            ImGui::SameLine();
            const BYTE me = clientSimGetMyPlayerNum(cs);
            const bool myYes = (me < 16) && ((vs.votes >> me) & 1u);
            char yLbl[40], nLbl[40];
            snprintf(yLbl, sizeof(yLbl), "%s##vy%u", langGetText(STR_YES), (unsigned)vkind);
            snprintf(nLbl, sizeof(nLbl), "%s##vn%u", langGetText(STR_NO), (unsigned)vkind);
            if (myYes) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.6f, 0.0f, 1.0f));
            if (ImGui::Button(yLbl, ImVec2(em * 4.5f, btnH)))
                clientSimNetSendGameVoteToggle(cs, vkind, GAME_VOTE_TOGGLE_YES);
            if (myYes) ImGui::PopStyleColor();
            imguiHandOnHover();
            ImGui::SameLine();
            if (ImGui::Button(nLbl, ImVec2(em * 4.5f, btnH)))
                clientSimNetSendGameVoteToggle(cs, vkind, GAME_VOTE_TOGGLE_NO);
            imguiHandOnHover();
        }
    }

    s_footerH = ImGui::GetCursorScreenPos().y - startY;
}

/* The controller's buttons for this panel, as a line of hints under it. */
static void drawControllerHints(void) {
    const float em = panelEm();
    const float r = em * 0.55f;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const struct { const char *glyph; ImU32 col; langid text; } hints[4] = {
        { "A", IM_COL32(60, 170, 70, 255),  STR_DLGPLAYERS_HINT_OPEN },
        { "B", IM_COL32(200, 60, 60, 255),  STR_DLGPLAYERS_HINT_CLOSE_ROW },
        { "Y", IM_COL32(220, 180, 40, 255), STR_DLGPLAYERS_SCORES },
        { "X", IM_COL32(60, 120, 220, 255), STR_DLGPLAYERS_HINT_SELECT },
    };
    for (int i = 0; i < 4; i++) {
        if (i > 0) ImGui::SameLine(0.0f, em * 1.2f);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float lineH = ImGui::GetTextLineHeight();
        const ImVec2 c(p.x + r, p.y + lineH * 0.5f);
        dl->AddCircleFilled(c, r, hints[i].col, 20);
        const ImVec2 gs = ImGui::CalcTextSize(hints[i].glyph);
        dl->AddText(ImVec2(c.x - gs.x * 0.5f, c.y - gs.y * 0.5f),
                    IM_COL32(255, 255, 255, 255), hints[i].glyph);
        ImGui::Dummy(ImVec2(r * 2.0f, lineH));
        ImGui::SameLine(0.0f, em * 0.4f);
        ImGui::TextDisabled("%s", langGetText(hints[i].text));
    }
}

/* ---- The panel ------------------------------------------------------------ */

static void renderContent(struct ClientSim *cs, bool *open) {
    if (!cs) return;
    PanelLayout L = {};
    L.cs = cs;
    sdl3ImguiPanelSlots(L.slots);
    L.self = clientSimIsSpectator(cs) ? -1 : (int)clientSimGetMyPlayerNum(cs);
    for (int i = 0; i < PANEL_SLOTS; i++) {
        const ClientPlayerStats *ps = clientSimGetPlayerStats(cs, (BYTE)i);
        if (ps) L.stats[i] = *ps;
        L.isAlly[i] = L.slots[i].enabled && i != L.self && L.self >= 0 &&
                      clientSimIsPlayerAlly(cs, (BYTE)L.self, (BYTE)i);
    }
#if defined(WINBOLO_VOICE)
    L.talkingMap = voiceGetTalkingMap();
#endif
    L.em     = panelEm();
    L.rowH   = panelRowH();
    L.iconPx = IM_ROUND(L.em * 1.4f);
    L.scores = s_scoresView;

    /* A row that left, or a view that changed, takes its open strip with
     * it. So does a slot that now holds somebody else: the strip's buttons
     * act on the slot, and Block must not land on a player who took the
     * place of the one the row was opened for. */
    if (s_openRow >= 0) {
        const PlayersPanelSlot *o = &L.slots[s_openRow];
        const bool sameWho = o->enabled &&
            strcmp(o->name ? o->name : "", s_openName) == 0 &&
            (uint8_t)(o->flags & OPEN_ROW_WHO_FLAGS) == s_openFlags;
        if (!sameWho || s_scoresView) {
            s_openRow = -1;
            s_focusStrip = false;
            s_blockFailed = false;
        }
    }

    /* Rows: every player, and a blank for a slot whose player left this
     * round with a score, so the lines below them stay where they were. */
    int rows[PANEL_SLOTS];
    bool blank[PANEL_SLOTS];
    int rowCount = 0;
    int playerCount = 0;
    for (int i = 0; i < PANEL_SLOTS; i++) {
        bool isBlank = false;
        if (!L.slots[i].enabled) {
            bool scored = false;
            for (int c = 0; c < STAT_COLS && !scored; c++)
                if (statValue(&L.stats[i], c) != 0) scored = true;
            if (!scored) continue;
            isBlank = true;
        } else {
            playerCount++;
        }
        blank[rowCount] = isBlank;
        rows[rowCount++] = i;
    }

    const float contentW = ImGui::GetContentRegionAvail().x;
    const bool compact = contentW < L.em * 50.0f;
    /* The footer goes behind More where the list would otherwise be left a
     * few lines: a touch screen under 50 em wide, a panel under 22 em tall,
     * or one under 36 em wide, where the buttons would take three lines. */
    const float panelH = ImGui::GetWindowHeight();
    const bool compactFooter = (panelIsTouch() && compact) ||
                               panelH < L.em * 22.0f ||
                               contentW < L.em * 36.0f;
    const bool inPopOut = sdl3ImguiPanelInPopOut();
    drawHeader(cs, playerCount, compact, !inPopOut && open != NULL, open);

    /* The controller's keys: Y swaps the view, X ticks the focused row for an
     * alliance request. A opens a row and B closes it through ImGui's own
     * activate and the window's cancel ladder. */
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        !ImGui::GetIO().WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false)) {
            s_scoresView = !s_scoresView;
            playersPanelCloseOpenRow();
            s_focusRowNext = -1;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false) &&
            s_focusedRow >= 0 && s_focusedRow != L.self &&
            L.slots[s_focusedRow].enabled) {
            clientSimTogglePlayerCheckState(cs, (BYTE)s_focusedRow);
        }
    }
    s_focusedRow = -1;

    /* The list, in its own scrolling child, sized to leave the footer its
     * room below it. */
    const bool hints = uiShouldUseControllerMode();
    float reserve = s_footerH + ImGui::GetStyle().ItemSpacing.y;
    if (reserve < panelButtonH()) reserve = panelButtonH() * 2.0f;
    if (hints) reserve += ImGui::GetTextLineHeightWithSpacing();
    /* The column names stay above the list as it scrolls. They are laid
     * out against the list's width, less its scroll bar when it had one
     * last frame. */
    L.left  = ImGui::GetCursorScreenPos().x;
    L.right = L.left + ImGui::GetContentRegionAvail().x -
              (s_listScrollbar ? ImGui::GetStyle().ScrollbarSize : 0.0f);
    layoutColumns(&L);
    if (rowCount > 0) drawColumnHeader(&L);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                        ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));
    ImGui::BeginChild("##playersList", ImVec2(0.0f, -reserve),
                      ImGuiChildFlags_NavFlattened);
    {
        s_listScrollbar = ImGui::GetCurrentWindow()->ScrollbarY;
        /* The scroll bar came or went this frame: the rows take the new
         * width now, the column names next frame. */
        const float listRight = L.left + ImGui::GetContentRegionAvail().x;
        if (listRight != L.right) {
            L.right = listRight;
            layoutColumns(&L);
        }
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                            ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));
        for (int r = 0; r < rowCount; r++) {
            if (blank[r]) {
                drawBlankRow(&L, r);
                continue;
            }
            drawRow(&L, rows[r], r);
            if (s_openRow == rows[r]) {
                ImGui::PopStyleVar();
                drawOpenStrip(&L, rows[r]);
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                                    ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));
            }
        }
        ImGui::PopStyleVar();
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    drawFooter(cs, compactFooter);
    if (hints) drawControllerHints();

    /* Report's reason choice, when a row's Report was pressed. */
    reportPlayerRender(cs);
}

void playersPanelRenderContent(struct ClientSim *cs) {
    renderContent(cs, NULL);
}

void playersPanelRenderWindow(struct ClientSim *cs, bool *open) {
    ImGuiIO &io = ImGui::GetIO();
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    const float em = panelEm();
    const float uiScale = sdl3ImguiPanelUiScale();
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar |
                             ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoScrollWithMouse;

    /* A phone, or any window too small to hold the panel with the map
     * beside it: the whole screen, which is the only way the list, an open
     * row and the footer all fit. A tablet keeps the centred 80% it had. */
    const ImVec2 work = vp->WorkSize;
    const bool phone = (uiModeIsTablet() &&
                        (work.x < em * 60.0f || work.y < em * 30.0f)) ||
                       work.x < em * 48.0f || work.y < em * 24.0f;
    if (phone) {
        ImGui::SetNextWindowPos(vp->WorkPos, ImGuiCond_Always);
        ImGui::SetNextWindowSize(vp->WorkSize, ImGuiCond_Always);
        flags |= ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings;
    } else if (uiModeIsTablet()) {
        ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x * 0.8f, io.DisplaySize.y * 0.8f),
                                 ImGuiCond_Always);
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        flags |= ImGuiWindowFlags_NoResize;
    } else {
        /* Opens at 62 em, or 90% of the work area on a small window so
         * some of the map stays in view; it can be resized down to 30 em,
         * where the counters move to Scores and the footer behind More. */
        const float maxW = vp->WorkSize.x, maxH = vp->WorkSize.y;
        ImGui::SetNextWindowSize(ImVec2(SDL_min(em * 62.0f, maxW * 0.9f),
                                        SDL_min(em * 30.0f, maxH * 0.9f)),
                                 ImGuiCond_FirstUseEver);
        float minW = SDL_min(em * 30.0f, maxW);
        ImGui::SetNextWindowSizeConstraints(ImVec2(minW, SDL_min(200.0f * uiScale, maxH)),
                                            ImVec2(maxW, maxH));
    }
    char title[128];
    snprintf(title, sizeof(title), "%s###playerspanel", langGetText(STR_DLGPLAYERS_TITLE));
    if (!ImGui::Begin(title, NULL, flags)) {
        ImGui::End();
        return;
    }
    renderContent(cs, open);
    ImGui::End();
}
