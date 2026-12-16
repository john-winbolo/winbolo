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
 * Name:          map_preview_popup.cpp
 * Purpose:       Modal-popup wrapper around MapPreviewView
 *                (see map_preview_view.{h,cpp}). The render
 *                / zoom / pan / pinch / keyboard logic lives
 *                in the widget; this file just owns one
 *                singleton instance and shows it inside an
 *                ImGui::BeginPopupModal so existing call
 *                sites (which use the public API in
 *                map_preview_popup.h) keep working unchanged.
 *********************************************************/

#include <cstdio>
#include <cstring>
#include <cfloat>   /* FLT_MAX — unbounded text measure */
#include <cmath>    /* sqrtf */

#include <SDL3/SDL.h>

#include "imgui.h"
#include "dialogs/dialog_footer.h"        /* C++ (namespace WBUI) — outside extern "C" */
#include "dialogs/imgui_dialog_utils.h"   /* imguiPush/PopNearestSampling */

extern "C" {
#include "global.h"
#include "map_preview_popup.h"
#include "map_preview_view.h"
#include "macos_pinch.h"
#include "../lang.h"
#include "client_sim.h"   /* clientSimGetLobbySlot, ClientLobbySlot */
#include "client_net.h"   /* clientSimNetSendLobbyClaimStart */
#include "client_command.h"  /* START_CLAIM_TEAM_SIDE — the holder menu's Team side action */
#include "start_sides.h"     /* startSideMaskFor / startSideBits — side masks over the parsed starts */
#include "minimap_render.h"  /* MINIMAP_OWNER_OFFSIDE — dims an off-side start's boat and dot */
#include "../ui_mode.h"   /* uiShouldUseControllerMode */
}
#include "lobby_start_markers.h"   /* shared start-ownership marker helpers and side rules */
#include "lobby_start_list.h"      /* controller-mode non-spatial start list */

/* Singleton popup state. */
static bool             g_popupOpen        = false;
static MapPreviewView  *g_popupView        = NULL;
/* Set when the user clicks "Change" — the lobby polls this each
 * frame via mapPreviewPopupConsumeChangeRequest to know it should
 * open the Choose Map dialog. */
static bool             g_changeRequested  = false;
/* Controls whether the "Change" button renders. Lobby sets this
 * per-frame based on local edit authority (host / admin / openHost). */
static bool             g_showChangeButton = true;

/* Lobby start-picker context, set per-frame via
 * mapPreviewPopupSetStartPicker and cleared at the end of each
 * RenderModal so a non-lobby frame can't draw labels off a stale cs. */
static ClientSim       *g_startPickerCs           = NULL;
static int              g_startPickerMySlot       = -1;
static bool             g_startPickerEffectiveHost = false;

/* Drag-to-move state. >=0 while dragging a claim to a new start:
 * g_startDragSlot is the lobby slot whose claim is moving, g_startDragFrom
 * the 1-based start it began on. */
static int              g_startDragSlot = -1;
static int              g_startDragFrom = -1;
/* Set with g_startDragSlot when the press landed on a start the presser
 * does not hold (shared starts only): the press may still become a drag of
 * that holder, but a release without movement joins the start instead. */
static bool             g_startDragJoin = false;
/* 1-based start the right-click "assign to someone" menu is acting on. */
static int              g_assignMenuStart = -1;

static void ensureView(void) {
    if (!g_popupView) {
        g_popupView = mapPreviewViewCreate();
        /* Big enough for the beams over the bases, which the small previews
           it is opened from go without. */
        mapPreviewViewSetBaseBeams(g_popupView, true);
    }
}

void mapPreviewPopupOpenCompressed(const BYTE *compressedData, int compressedLen,
                                   int boundsMinX, int boundsMinY,
                                   int boundsMaxX, int boundsMaxY) {
    if (!compressedData || compressedLen <= 0) return;
    ensureView();
    if (!g_popupView) return;
    mapPreviewViewLoadCompressed(g_popupView, compressedData, compressedLen);
    mapPreviewViewSetInitialBounds(g_popupView,
                                    boundsMinX, boundsMinY,
                                    boundsMaxX, boundsMaxY);
    g_popupOpen = true;
}

void mapPreviewPopupOpenFile(const char *mapPath,
                             int boundsMinX, int boundsMinY,
                             int boundsMaxX, int boundsMaxY) {
    if (!mapPath || mapPath[0] == '\0') return;
    ensureView();
    if (!g_popupView) return;
    mapPreviewViewLoadFile(g_popupView, mapPath);
    mapPreviewViewSetInitialBounds(g_popupView,
                                    boundsMinX, boundsMinY,
                                    boundsMaxX, boundsMaxY);
    g_popupOpen = true;
}

void mapPreviewPopupOnClick(const BYTE *compressedData, int compressedLen,
                            int boundsMinX, int boundsMinY,
                            int boundsMaxX, int boundsMaxY) {
    if (!ImGui::IsItemClicked()) return;
    mapPreviewPopupOpenCompressed(compressedData, compressedLen,
                                  boundsMinX, boundsMinY,
                                  boundsMaxX, boundsMaxY);
}

void mapPreviewPopupOnClickFile(const char *mapPath,
                                int boundsMinX, int boundsMinY,
                                int boundsMaxX, int boundsMaxY) {
    if (!ImGui::IsItemClicked()) return;
    mapPreviewPopupOpenFile(mapPath, boundsMinX, boundsMinY,
                            boundsMaxX, boundsMaxY);
}

/* Zoom level a "jump to this square" lands on. 2x is the same step
 * mapPreviewViewSetInitialBounds opens at, so a jump looks like a normal
 * open that happens to be somewhere specific. Only ever raises the zoom —
 * a user already zoomed in further keeps their level. */
#define POPUP_FOCUS_MIN_ZOOM 2.0f

void mapPreviewPopupFocusMapSquare(const BYTE *compressedData, int compressedLen,
                                   int boundsMinX, int boundsMinY,
                                   int boundsMaxX, int boundsMaxY,
                                   int mapSqX, int mapSqY) {
    /* Already open: keep the loaded map (and the user's zoom) and just
     * travel — reloading would flash the whole view for no reason. */
    if (!g_popupOpen) {
        mapPreviewPopupOpenCompressed(compressedData, compressedLen,
                                      boundsMinX, boundsMinY,
                                      boundsMaxX, boundsMaxY);
    }
    if (!g_popupOpen || !g_popupView) return;
    mapPreviewViewCenterOnMapSquare(g_popupView, mapSqX, mapSqY,
                                    POPUP_FOCUS_MIN_ZOOM);
}

void mapPreviewPopupRenderOffscreen(SDL_Renderer *renderer, int winW, int winH) {
    /* Intentionally no-op — the popup's offscreen is rendered INSIDE
     * the modal body (mapPreviewPopupRenderModal) where we know the
     * actual content rect minus title bar / padding. Sizing the
     * offscreen with the raw 0.8x window size pre-NewFrame produced a
     * texture whose aspect ratio didn't match the Image rect once
     * the title bar was accounted for — ImGui then stretched on one
     * axis, drifting the displayed zoom away from a perfect square.
     * Kept as a stub for ABI compatibility with existing callers. */
    (void)renderer; (void)winW; (void)winH;
}

/* The slots reserving a start come from lobbyStartHolders in
 * lobby_start_markers.h — several of them once starts can be shared, in
 * slot order, so the overlay and the menu agree on who is on a start. */

/* 1-based start nearest the cursor within a comfortable pixel radius, among
 * starts currently visible in the popup image; -1 if none. Shared by the
 * pan-suppression pre-pass and the overlay's interaction so both agree on
 * what the pointer is over. */
static int startPickerHoverStart(ImVec2 imgMin, ImVec2 contentSize) {
    if (!g_popupView) return -1;
    int texW = 0, texH = 0;
    mapPreviewViewGetTextureSize(g_popupView, &texW, &texH);
    if (texW <= 0 || texH <= 0) return -1;
    BYTE numStarts = mapPreviewViewGetStartCount(g_popupView);
    int cap = numStarts > MAX_STARTS ? MAX_STARTS : numStarts;
    ImVec2 mp = ImGui::GetMousePos();
    int best = -1;
    float bestD2 = 0.0f;
    for (int i = 1; i <= cap; i++) {
        BYTE mx, my;
        if (!mapPreviewViewGetStart(g_popupView, (BYTE)i, &mx, &my)) continue;
        float tx, ty;
        if (!mapPreviewViewWorldToScreen(g_popupView, mx, my, &tx, &ty)) continue;
        float sx = imgMin.x + (tx / (float)texW) * contentSize.x;
        float sy = imgMin.y + (ty / (float)texH) * contentSize.y;
        if (sx < imgMin.x || sx > imgMin.x + contentSize.x ||
            sy < imgMin.y || sy > imgMin.y + contentSize.y) continue;
        /* Hit area = the (invisible) ~5-tile-diameter circle, min 80 px,
         * scaling with zoom. Radius = half of that. */
        float hitR = 40.0f;  /* 80 px diameter minimum */
        float bx, by;
        if (mapPreviewViewWorldToScreen(g_popupView, mx + 1, my, &bx, &by)) {
            float spxPerTile = fabsf((bx - tx) / (float)texW * contentSize.x);
            float r = 2.5f * spxPerTile;
            if (r > hitR) hitR = r;
        }
        float ex = sx - mp.x, ey = sy - mp.y, d2 = ex * ex + ey * ey;
        if (d2 > hitR * hitR) continue;
        if (best < 0 || d2 < bestD2) { best = i; bestD2 = d2; }
    }
    return best;
}

/* Draw a highlight ring at a single 1-based start, mapped into the displayed
 * image rect — used in controller mode to show which start the focusable list
 * has focus on. Same world->screen path as startPickerHoverStart. No-op when
 * the start isn't mapped (e.g. minimap zoom) or falls off the image rect. */
static void highlightStartOnMap(ImVec2 imgMin, ImVec2 contentSize, int start1) {
    if (!g_popupView || start1 < 1) return;
    int texW = 0, texH = 0;
    mapPreviewViewGetTextureSize(g_popupView, &texW, &texH);
    if (texW <= 0 || texH <= 0) return;
    BYTE mx, my;
    if (!mapPreviewViewGetStart(g_popupView, (BYTE)start1, &mx, &my)) return;
    float tx, ty;
    if (!mapPreviewViewWorldToScreen(g_popupView, mx, my, &tx, &ty)) return;
    float sx = imgMin.x + (tx / (float)texW) * contentSize.x;
    float sy = imgMin.y + (ty / (float)texH) * contentSize.y;
    if (sx < imgMin.x || sx > imgMin.x + contentSize.x ||
        sy < imgMin.y || sy > imgMin.y + contentSize.y) return;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddCircle(ImVec2(sx, sy), 16.0f, IM_COL32(255, 255, 255, 235), 0, 3.0f);
    dl->AddCircle(ImVec2(sx, sy), 16.0f, IM_COL32(0, 0, 0, 160), 0, 1.0f);
}

/* True when the start picker wants the left-drag (a drag is active, or the
 * cursor is over a movable claimed start), so the caller can stop
 * mapPreviewViewHandleInput from panning the map out from under the drag. */
static bool startPickerWantsDrag(ImVec2 imgMin, ImVec2 contentSize,
                                 bool imgHovered) {
    if (g_startDragSlot >= 0) return true;
    if (!imgHovered || !g_startPickerCs) return false;
    int hov = startPickerHoverStart(imgMin, contentSize);
    if (hov < 1) return false;
    int holders[MAX_TANKS];
    int nHold = lobbyStartHolders(g_startPickerCs, hov, holders, MAX_TANKS);
    if (nHold <= 0) return false;
    if (g_startPickerEffectiveHost) return true;
    /* You can drag yourself off a start, shared or not. */
    for (int h = 0; h < nHold; h++) {
        if (holders[h] == g_startPickerMySlot) return true;
    }
    return false;
}

/* True on the frame a right click on a start opens its menu (the host on
 * any start, a holder on one they hold), so the caller keeps that press from
 * the 3D camera, whose right drag turns it. */
static bool startPickerTakesRightClick(ImVec2 imgMin, ImVec2 contentSize,
                                       bool imgHovered) {
    if (!imgHovered || !g_startPickerCs ||
        !ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        return false;
    }
    int hov = startPickerHoverStart(imgMin, contentSize);
    if (hov < 1) return false;
    if (g_startPickerEffectiveHost) return true;
    int holders[MAX_TANKS];
    int nHold = lobbyStartHolders(g_startPickerCs, hov, holders, MAX_TANKS);
    for (int h = 0; h < nHold; h++) {
        if (holders[h] == g_startPickerMySlot) return true;
    }
    return false;
}

/* Side mask of every start the popup has parsed — the same startSideMaskFor
 * the server and the lobby's cache apply, over the bounding box of the
 * parsed starts. masks[] is 1-based (MAX_STARTS + 1 entries); returns the
 * start count, 0 when no map has parsed. onMap[], when given, is filled the
 * same way with whether each start is on the map. */
static int startPickerSideMasks(BYTE *masks, bool *onMap = NULL) {
    if (!g_popupView) return 0;
    int n = mapPreviewViewGetStartCount(g_popupView);
    if (n > MAX_STARTS) n = MAX_STARTS;
    BYTE xs[MAX_STARTS + 1], ys[MAX_STARTS + 1];
    bool have[MAX_STARTS + 1];
    int minX = 255, minY = 255, maxX = 0, maxY = 0;
    for (int i = 1; i <= n; i++) {
        have[i] = mapPreviewViewGetStart(g_popupView, (BYTE)i, &xs[i], &ys[i]);
        if (!have[i]) continue;
        if (xs[i] < minX) minX = xs[i];
        if (xs[i] > maxX) maxX = xs[i];
        if (ys[i] < minY) minY = ys[i];
        if (ys[i] > maxY) maxY = ys[i];
    }
    for (int i = 1; i <= n; i++) {
        masks[i] = have[i] ? startSideMaskFor(xs[i], ys[i], minX, minY, maxX, maxY)
                           : 0;
        if (onMap != NULL) onMap[i] = have[i];
    }
    return n;
}

/* Fill owners[] (0-based, start index i+1) from the picker context so the map
 * render can colour each start: 0=unclaimed,1=self,2=ally,3=enemy, with
 * MINIMAP_OWNER_OFFSIDE set on a start the viewer's own team side rejects so
 * the render dims it. The view redraws its offscreen from this array every
 * frame, so a side change shows at once. Returns the count (0 when there's
 * no lobby context, e.g. a non-lobby caller). */
static int startPickerComputeOwners(uint8_t *owners, int maxN) {
    ClientSim *cs = g_startPickerCs;
    if (!cs || !g_popupView) return 0;
    int n = mapPreviewViewGetStartCount(g_popupView);
    if (n > maxN) n = maxN;
    BYTE masks[MAX_STARTS + 1] = {0};
    int  maskCount = startPickerSideMasks(masks);
    int  myTeam    = lobbySlotTeam(cs, g_startPickerMySlot);
    for (int i = 1; i <= n; i++) {
        uint8_t o = (uint8_t)lobbyStartClassifyShared(cs, i, g_startPickerMySlot);
        if (i <= maskCount && lobbyStartOffSide(cs, myTeam, masks[i])) {
            o |= MINIMAP_OWNER_OFFSIDE;
        }
        owners[i - 1] = o;
    }
    return n;
}

/* Draw the reserving players' names (solid) or "(open)" (translucent)
 * beside each start, then claim a start on a click (not a pan-drag) — a
 * free one, or, with shared starts on, one others already hold. All
 * positions go through the Phase-2 transform (texture px), mapped into
 * the displayed image rect [imgMin, imgMin + contentSize]. */
static void renderStartPickerOverlay(ImVec2 imgMin, ImVec2 contentSize,
                                     bool imgHovered) {
    ClientSim *cs = g_startPickerCs;
    if (!cs || !g_popupView) return;
    int texW = 0, texH = 0;
    mapPreviewViewGetTextureSize(g_popupView, &texW, &texH);
    if (texW <= 0 || texH <= 0) return;

    BYTE numStarts = mapPreviewViewGetStartCount(g_popupView);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    int capStarts = numStarts > MAX_STARTS ? MAX_STARTS : numStarts;

    /* Ownership colouring lives in the map render (boat sprite / dot colour),
     * not here — this overlay draws holder name labels and the hover ring,
     * and drives the pointer interaction. */
    int hover = startPickerHoverStart(imgMin, contentSize);

    /* Side mask of every start, and whether the viewer's own team side
     * rejects it: such a start draws dimmed, and a player who is not the
     * host can neither click nor drop onto it. */
    BYTE masks[MAX_STARTS + 1] = {0};
    int  maskCount = startPickerSideMasks(masks);
    int  myTeam    = lobbySlotTeam(cs, g_startPickerMySlot);
    /* Off-side for a given team; the overlay judges by the viewer's team,
     * a drag by the dragged player's. */
    auto offSideFor = [&](int st, int teamId) {
        return st >= 1 && st <= maskCount && lobbyStartOffSide(cs, teamId, masks[st]);
    };
    auto offSideAt = [&](int st) { return offSideFor(st, myTeam); };

    bool  shown[MAX_STARTS + 1] = {false};
    float scrX[MAX_STARTS + 1], scrY[MAX_STARTS + 1];
    /* Every holder of each start, and where its stacked name lines were
     * drawn, so a press can tell which holder the host grabbed. */
    int   holderList[MAX_STARTS + 1][MAX_TANKS];
    int   nHolderOf[MAX_STARTS + 1] = {0};
    float nameTop[MAX_STARTS + 1]   = {0.0f};
    float nameLineH = ImGui::GetTextLineHeight() + 3.0f;

    for (int i = 1; i <= capStarts; i++) {
        nHolderOf[i] = 0;
        BYTE mx, my;
        if (!mapPreviewViewGetStart(g_popupView, (BYTE)i, &mx, &my)) continue;
        nHolderOf[i] = lobbyStartHolders(cs, i, holderList[i], MAX_TANKS);
        float texX, texY;
        /* Invalid at minimap zoom — labels simply hide (don't drift). */
        if (!mapPreviewViewWorldToScreen(g_popupView, mx, my, &texX, &texY)) continue;
        float sx = imgMin.x + (texX / (float)texW) * contentSize.x;
        float sy = imgMin.y + (texY / (float)texH) * contentSize.y;
        /* Off the image rect — don't bleed labels past the panel. */
        if (sx < imgMin.x || sx > imgMin.x + contentSize.x ||
            sy < imgMin.y || sy > imgMin.y + contentSize.y) continue;
        shown[i] = true; scrX[i] = sx; scrY[i] = sy;

        /* Holder names (full, as in main) above the boat, one line each and
         * stacked in slot order with the first holder on top, or "(open)"
         * for a free start. The boat itself is already coloured by the one
         * class the start folds to; each name keeps its own owner's colour,
         * so a shared start shows who is really on it. The ONLY hover style
         * change is "(open)" going full white. */
        bool offSideHere = offSideAt(i);
        if (nHolderOf[i] > 0) {
            /* The bottom line keeps the single-holder position (6 px of air
             * over the boat); extra holders stack upward from there. */
            float blockBottom = sy - 6.0f + (nameLineH - ImGui::GetTextLineHeight());
            nameTop[i] = blockBottom - (float)nHolderOf[i] * nameLineH;
            for (int h = 0; h < nHolderOf[i]; h++) {
                const char *label =
                    clientSimGetLobbySlot(cs, (BYTE)holderList[i][h])->playerName;
                /* Ally green, enemy red, else white. */
                LobbyStartOwner o = lobbyStartClassify(cs, holderList[i][h],
                                                       g_startPickerMySlot);
                ImU32 fg = (o == LSO_ALLY)  ? IM_COL32(120, 230, 120, 255)
                         : (o == LSO_ENEMY) ? IM_COL32(235, 90, 90, 255)
                                            : IM_COL32(255, 255, 255, 255);
                ImU32 bg = IM_COL32(0, 0, 0, 185);
                /* Off-side for the viewer's team: half the label's alpha,
                 * matching the faded boat under it. */
                if (offSideHere) {
                    fg = lobbyStartDimColor(fg);
                    bg = lobbyStartDimColor(bg);
                }
                ImVec2 ts = ImGui::CalcTextSize(label);
                ImVec2 p(sx - ts.x * 0.5f, nameTop[i] + (float)h * nameLineH);
                dl->AddRectFilled(ImVec2(p.x - 3, p.y - 1),
                                  ImVec2(p.x + ts.x + 3, p.y + ts.y + 1), bg, 3.0f);
                dl->AddText(p, fg, label);
            }
        } else {
            const char *label = langGetText(STR_DLGLOBBY_START_OPEN);
            bool hot = (i == hover);
            /* Hover brightens the "(open)" label, but stays short of full
             * white so it doesn't read as harshly. */
            ImU32 fg = hot ? IM_COL32(235, 235, 235, 215) : IM_COL32(220, 220, 220, 150);
            ImU32 bg = hot ? IM_COL32(0, 0, 0, 130)       : IM_COL32(0, 0, 0, 90);
            if (offSideHere) {
                fg = lobbyStartDimColor(fg);
                bg = lobbyStartDimColor(bg);
            }
            ImVec2 ts = ImGui::CalcTextSize(label);
            ImVec2 p(sx - ts.x * 0.5f, sy - ts.y - 6.0f);  /* centred above boat */
            dl->AddRectFilled(ImVec2(p.x - 3, p.y - 1),
                              ImVec2(p.x + ts.x + 3, p.y + ts.y + 1), bg, 3.0f);
            dl->AddText(p, fg, label);
        }
    }

    /* ---- Pointer interaction ----
     * Left-click a start = choose it for yourself. Drag a movable claimed
     * start = move that player to another start. Right-click (with edit
     * permission, or on a start you hold) = the assign / holder menu. A
     * start that the placed player's team side rejects — the dragged
     * player during a drag, the viewer otherwise — takes neither a click
     * nor a drop from a player who is not the host — the server would
     * refuse the claim — and its tooltip says so; the host keeps every
     * action and is told which team the start is off-side for. */
    ImVec2 mp     = ImGui::GetMousePos();
    bool   host   = g_startPickerEffectiveHost;
    int    mySlot = g_startPickerMySlot;
    /* Hover tooltip ~75% transparent so it doesn't block the map. */
    auto translucentTooltip = [&](const char *text) {
        ImVec4 pbg = ImGui::GetStyleColorVec4(ImGuiCol_PopupBg); pbg.w *= 0.25f;
        ImVec4 pbd = ImGui::GetStyleColorVec4(ImGuiCol_Border);  pbd.w *= 0.25f;
        ImGui::PushStyleColor(ImGuiCol_PopupBg, pbg);
        ImGui::PushStyleColor(ImGuiCol_Border, pbd);
        ImGui::SetTooltip("%s", text);
        ImGui::PopStyleColor(2);
    };

    if (g_startDragSlot >= 0) {
        /* Esc cancels the drag without reassigning. */
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            g_startDragSlot = -1;
            g_startDragFrom = -1;
            g_startDragJoin = false;
            return;
        }
        ImVec2 dd = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
        bool moved = (dd.x * dd.x + dd.y * dd.y >= 16.0f);
        /* The drop target is judged against the dragged player's team, not
         * the viewer's: the host may be moving someone on another team.
         * Only the host may drop anyone on an off-side start. */
        bool dropOffSide = offSideFor(hover, lobbySlotTeam(cs, g_startDragSlot));
        bool dropBlocked = dropOffSide && !host;
        /* While actually dragging, carry the player's NAME on the cursor
         * (the start boats are static). */
        if (moved) {
            const ClientLobbySlot *ds = clientSimGetLobbySlot(cs, (BYTE)g_startDragSlot);
            if (ds && ds->playerName[0]) {
                const char *nm = ds->playerName;
                ImVec2 ts = ImGui::CalcTextSize(nm);
                ImVec2 p(mp.x + 12.0f, mp.y - ts.y * 0.5f);
                dl->AddRectFilled(ImVec2(p.x - 3, p.y - 1),
                                  ImVec2(p.x + ts.x + 3, p.y + ts.y + 1),
                                  IM_COL32(0, 0, 0, 200), 3.0f);
                dl->AddText(p, IM_COL32(255, 255, 255, 255), nm);
            }
            ImGui::SetMouseCursor(dropBlocked ? ImGuiMouseCursor_Arrow
                                              : ImGuiMouseCursor_ResizeAll);
            if (dropOffSide) {
                char tip[192];
                lobbyStartOffSideTip(cs, g_startDragSlot, host, hover, tip, sizeof(tip));
                translucentTooltip(tip);
            }
        }
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            /* A real drag reassigns the dragged player to the target — onto
             * a held start that now means joining it, since the server no
             * longer swaps anyone out. A no-move click is a join when the
             * presser does not hold the start (shared starts), and
             * otherwise does nothing, as it always did. */
            if (moved && hover >= 1 && !dropBlocked) {
                clientSimNetSendLobbyClaimStart(cs, (BYTE)g_startDragSlot,
                                                (BYTE)hover);
            } else if (!moved && g_startDragJoin && g_startDragFrom >= 1 &&
                       g_startPickerMySlot >= 0) {
                clientSimNetSendLobbyClaimStart(cs, (BYTE)g_startPickerMySlot,
                                                (BYTE)g_startDragFrom);
            }
            g_startDragSlot = -1;
            g_startDragFrom = -1;
            g_startDragJoin = false;
        }
        return;
    }

    if (imgHovered && hover >= 1) {
        const int  nHold = nHolderOf[hover];
        int  holder      = (nHold > 0) ? holderList[hover][0] : -1;
        bool free        = (nHold == 0);
        bool mine        = false;
        for (int h = 0; h < nHold; h++) {
            if (holderList[hover][h] == mySlot) mine = true;
        }
        bool shared      = lobbySharedStartsEnabled();
        bool offSide     = offSideAt(hover);
        /* Nothing to do on an off-side start unless you are the host or
         * already hold it — your own claim can still be dragged away. */
        bool blocked     = offSide && !host && !mine;
        bool canGrab     = (nHold > 0) && (host || mine);    /* drag to move */
        /* Click to take the start: a free one, or — with shared starts —
         * one others hold, which you join without pushing them off. */
        bool canJoin     = shared && !free && !mine && mySlot >= 0 && !blocked;
        bool canClick    = (free && mySlot >= 0 && !blocked) || canJoin;

        ImGui::SetMouseCursor(canGrab  ? ImGuiMouseCursor_ResizeAll
                            : canClick ? ImGuiMouseCursor_Hand
                                       : ImGuiMouseCursor_Arrow);

        /* Tooltip reflects what's actually possible: "click to start here
         * too" only where joining is on, and an off-side start says so in
         * place of the usual text. Several holders are listed comma-joined. */
        char tip[256];
        MessageArgs targs = {};
        targs.number = hover;
        if (offSide) {
            lobbyStartOffSideTip(cs, mySlot, host, hover, tip, sizeof(tip));
        } else if (free) {
            SDL_snprintf(tip, sizeof(tip), "%s",
                         langGetTextFmt(host ? STR_STARTPICK_TIP_FREE_HOST
                                             : STR_STARTPICK_TIP_FREE, &targs));
        } else {
            if (mine && nHold == 1) {
                SDL_strlcpy(targs.playerName, langGetText(STR_STARTPICK_YOU),
                            sizeof(targs.playerName));
            } else {
                lobbyStartHolderNames(cs, hover, targs.playerName,
                                      sizeof(targs.playerName));
            }
            int id;
            if (canJoin) id = host ? STR_STARTPICK_TIP_HELD_JOIN_HOST
                                   : STR_STARTPICK_TIP_HELD_JOIN;
            else         id = host ? STR_STARTPICK_TIP_HELD_HOST
                                   : STR_STARTPICK_TIP_HELD;
            SDL_snprintf(tip, sizeof(tip), "%s", langGetTextFmt(id, &targs));
        }
        translucentTooltip(tip);

        /* Right-click opens the menu: the host on any start, a holder on
         * a start they hold. */
        if ((host || mine) && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            g_assignMenuStart = hover;
            ImGui::OpenPopup("##assignStart");
        }

        if (canGrab) {
            /* Press begins a potential drag-to-move. Which holder moves:
             * the one whose stacked name line the press landed on (the host
             * sorting out a shared start), else yourself when you hold it,
             * else the first holder. A no-move release joins the start when
             * you are not on it, and otherwise does nothing — both handled
             * in the drag branch above. */
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                int pick = -1;
                if (host && nHold > 1 && shown[hover]) {
                    int line = (int)((mp.y - nameTop[hover]) / nameLineH);
                    if (line >= 0 && line < nHold) pick = holderList[hover][line];
                }
                if (pick < 0) pick = mine ? mySlot : holder;
                g_startDragSlot = pick;
                g_startDragFrom = hover;
                g_startDragJoin = shared && !mine;
            }
        } else if (canClick && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            /* Free start, or one you are joining: a plain click takes it. */
            ImVec2 dd = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
            if (dd.x * dd.x + dd.y * dd.y < 16.0f)
                clientSimNetSendLobbyClaimStart(cs, (BYTE)mySlot, (BYTE)hover);
        }
    }

    /* The menu on a start (mapPreviewPopupStartMenuItems), shared with the
     * lobby's own map panel. */
    if (ImGui::BeginPopup("##assignStart")) {
        int st = g_assignMenuStart;
        mapPreviewPopupStartMenuItems(cs, st, mySlot, host,
                                      st >= 1 && st <= maskCount,
                                      (st >= 1 && st <= maskCount) ? masks[st] : 0);
        ImGui::EndPopup();
    }
}

/* See map_preview_popup.h. Each holder gets a section of two entries: Team
 * side hands the start back and has the server re-pick on that holder's
 * side at once (Auto for a team with no side); Unassign frees it and leaves
 * the holder unplaced until the next lobby event. When several players
 * share the start each section is headed by its holder's name and
 * separated from the next, so it is clear whose actions they are. Then, for
 * the host, a separator and the assign list — every connected tank, grouped
 * by team with a divider between teams, a player whose side rejects this
 * start suffixed "(off-side)" but still assignable. A holder who is not the
 * host sees only their own section; on a free start only the host's list
 * appears. */
void mapPreviewPopupStartMenuItems(ClientSim *cs, int st, int mySlot,
                                   bool host, bool haveMask, BYTE sideMask) {
    if (cs == NULL) return;
    int  holders[MAX_TANKS];
    int  nHold    = (st >= 1) ? lobbyStartHolders(cs, st, holders, MAX_TANKS) : 0;
    bool occupied = (nHold > 0);
    bool anySection = false;
    for (int h = 0; h < nHold; h++) {
        int holder = holders[h];
        /* Only the host acts for other people. */
        if (!host && holder != mySlot) continue;
        if (anySection) ImGui::Separator();
        anySection = true;
        /* Whose entries these are — only worth saying when the start is
         * shared, so a single holder's menu reads as it always did. */
        if (nHold > 1) {
            const ClientLobbySlot *hs = clientSimGetLobbySlot(cs, (BYTE)holder);
            ImGui::TextDisabled("%s", (hs && hs->playerName[0])
                                          ? hs->playerName
                                          : langGetText(STR_STARTPICK_SLOT_FALLBACK));
        }
        BYTE holderSide = lobbyTeamSide(cs, lobbySlotTeam(cs, holder));
        char actLbl[64];
        if (startSideBits(holderSide) != 0) {
            SDL_snprintf(actLbl, sizeof(actLbl), "%s \xC2\xB7 %s##teamSide%d",
                         langGetText(STR_DLGLOBBY_START_TEAM_SIDE),
                         langGetText(lobbySideCompassId(holderSide)), holder);
        } else {
            SDL_snprintf(actLbl, sizeof(actLbl), "%s##teamSide%d",
                         langGetText(STR_DLGLOBBY_START_AUTO), holder);
        }
        if (ImGui::Selectable(actLbl)) {
            clientSimNetSendLobbyClaimStart(cs, (BYTE)holder, START_CLAIM_TEAM_SIDE);
            ImGui::CloseCurrentPopup();
        }
        SDL_snprintf(actLbl, sizeof(actLbl), "%s##unassign%d",
                     langGetText(STR_DLGLOBBY_START_UNASSIGN), holder);
        if (ImGui::Selectable(actLbl)) {
            clientSimNetSendLobbyClaimStart(cs, (BYTE)holder, 0xFF);
            ImGui::CloseCurrentPopup();
        }
    }
    if (host) {
        if (anySection) ImGui::Separator();
        /* Assigning no longer displaces anyone once starts can be
         * shared, so the caption stops promising a swap. */
        bool swaps = occupied && !lobbySharedStartsEnabled();
        ImGui::TextDisabled("%s", langGetText(swaps ? STR_STARTPICK_SWAP_WITH
                                                    : STR_STARTPICK_ASSIGN_TO));
        ImGui::Separator();
        bool firstGroup = true;
        for (int team = 0; team <= 15; team++) {
            bool groupOpened = false;
            for (int k = 0; k < MAX_TANKS; k++) {
                const ClientLobbySlot *sl = clientSimGetLobbySlot(cs, (BYTE)k);
                if (!sl || !sl->connected) continue;
                if ((int)sl->teamNumber != team) continue;
                if (!groupOpened) {
                    if (!firstGroup) ImGui::Separator();  /* HR between teams */
                    firstGroup  = false;
                    groupOpened = true;
                }
                /* The host may still hand out an off-side start; the
                 * suffix says this player's side rejects it. */
                bool offSideFor = st >= 1 && haveMask &&
                                  lobbyStartOffSide(cs, team, sideMask);
                char lbl[128];
                SDL_snprintf(lbl, sizeof(lbl), "%s%s%s##assign%d",
                             sl->playerName[0] ? sl->playerName
                                 : langGetText(STR_STARTPICK_SLOT_FALLBACK),
                             offSideFor ? " " : "",
                             offSideFor ? langGetText(STR_DLGLOBBY_START_OFFSIDE_SUFFIX)
                                        : "",
                             k);
                if (ImGui::Selectable(lbl) && st >= 1) {
                    clientSimNetSendLobbyClaimStart(cs, (BYTE)k, (BYTE)st);
                    ImGui::CloseCurrentPopup();
                }
            }
        }
    }
}

void mapPreviewPopupRenderModal(SDL_Renderer *renderer) {
    (void)renderer;
    if (!g_popupOpen) {
        g_startPickerCs     = NULL;  /* consume even when closed */
        g_startPickerMySlot = -1;
        g_startDragSlot     = -1;    /* never resume a drag across re-open */
        g_startDragFrom     = -1;
        g_startDragJoin     = false;
        g_assignMenuStart   = -1;
        return;
    }
    /* Non-modal so the chat / ready / team UI behind it stays
     * interactive. Default geometry mirrors the Choose Map dialog
     * (small top/left gutter, height leaves ~3 chat lines visible
     * at the bottom) so the popup never covers the chat — but the
     * user can drag and resize it and the new geometry sticks
     * across re-opens (ImGui retains per-window state via the
     * "Map Preview" ID). */
    {
        /* Default geometry matches the Choose Map dialog
         * (imgui_lobby.cpp lobbyChooseMapRenderWindow): full screen minus
         * a 15px gutter and ~3 lines at the bottom, with the same min
         * sizes and 0.85-height cap. */
        ImVec2 displaySize = ImGui::GetIO().DisplaySize;
        const float kGutter = 15.0f;
        float lineH = ImGui::GetTextLineHeightWithSpacing();
        float winW = displaySize.x - kGutter * 2.0f;
        float winH = displaySize.y - kGutter * 2.0f - lineH * 3.0f;
        if (winW < 480.0f) winW = 480.0f;
        if (winH < 320.0f) winH = 320.0f;
        if (winH > displaySize.y * 0.85f) winH = displaySize.y * 0.85f;
        ImGui::SetNextWindowSize(ImVec2(winW, winH),  ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos (ImVec2(kGutter, kGutter),
                                 ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSizeConstraints(ImVec2(320.0f, 240.0f),
                                            ImVec2(FLT_MAX, FLT_MAX));
    }
    bool windowOpen = ImGui::Begin("Map Preview##full", &g_popupOpen,
                                   ImGuiWindowFlags_NoScrollbar
                                   | ImGuiWindowFlags_NoScrollWithMouse);
    if (windowOpen) {
        /* Esc only closes when this window has focus — without that
         * guard, hitting Escape anywhere else in the lobby would
         * close the preview unexpectedly. */
        if (ImGui::IsWindowFocused() &&
            ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            g_popupOpen = false;
        }
        /* Reserve room below the image for the DialogFooter — the button
         * row PLUS the separator + spacing it draws above the row. (Just
         * one frame-height clipped the buttons in this NoScrollbar
         * window.) The image fills everything above. */
        float btnRowH = ImGui::GetFrameHeightWithSpacing()
                      + ImGui::GetStyle().ItemSpacing.y * 3.0f + 2.0f;
        ImVec2 full = ImGui::GetContentRegionAvail();
        ImVec2 contentSize(full.x, full.y - btnRowH);
        if (contentSize.y < 64.0f) contentSize.y = 64.0f;

        /* Controller mode swaps the spatial zoom/pan/click picker for a
         * focusable start list down the left, with the map kept on the
         * right as a highlight-only view of the focused start. The pad
         * drives the list (Space/A claims); no wheel/drag/zoom. */
        bool controllerPicker = uiShouldUseControllerMode() && g_startPickerCs;
        float listW = 0.0f;
        ImVec2 mapSize = contentSize;
        if (controllerPicker) {
            listW = contentSize.x * 0.34f;
            if (listW < 200.0f) listW = 200.0f;
            if (listW > contentSize.x - 120.0f) listW = contentSize.x - 120.0f;
            if (listW < 0.0f) listW = 0.0f;
            mapSize.x = contentSize.x - listW - ImGui::GetStyle().ItemSpacing.x;
            if (mapSize.x < 64.0f) mapSize.x = 64.0f;
        }

        /* Render the offscreen at the actual map rect size now
         * that we know it (excludes title bar / window padding /
         * button-row reservation, and the list column in controller
         * mode). Done inside the modal — mid-frame SDL_SetRenderTarget
         * is safe here, same pattern the chooser uses. */
        if (mapSize.x > 0 && mapSize.y > 0 && g_popupView) {
            /* Colour each start by ownership before the boats/dots render. */
            uint8_t owners[MAX_STARTS];
            int nOwn = startPickerComputeOwners(owners, MAX_STARTS);
            mapPreviewViewSetStartOwners(g_popupView, nOwn ? owners : NULL, nOwn);
            /* Opened from the lobby, a start is claimed by clicking it, so
             * its 3D picture rings the starts as the lobby's panel does;
             * opened from anywhere else it shows a tank at each. */
            mapPreviewViewSetStartRings(g_popupView, g_startPickerCs != NULL);
            mapPreviewViewRenderOffscreen(g_popupView, renderer,
                                           (int)mapSize.x,
                                           (int)mapSize.y);
        }
        if (mapPreviewViewIsReady(g_popupView)) {
            SDL_Texture *tex = mapPreviewViewGetTexture(g_popupView);
            if (tex && controllerPicker) {
                /* Focusable start list on the left; the pad navigates it and
                 * activates a free start to claim. The map on the right is
                 * highlight-only — no wheel/drag/zoom input is fed. */
                int startCount = mapPreviewViewGetStartCount(g_popupView);
                /* The list applies the same side rules as the marker
                 * overlay, so a start the pad cannot take reads off-side
                 * in both places. */
                BYTE listMasks[MAX_STARTS + 1] = {0};
                bool listOnMap[MAX_STARTS + 1] = {false};
                startPickerSideMasks(listMasks, listOnMap);
                /* NavFlattened so the list's rows live in the popup window's
                 * focus scope — the pad navigates straight into them and
                 * B/Escape still closes the popup in one press (no extra
                 * nav-cancel step backing out of a child first). */
                ImGui::BeginChild("##StartListCol", ImVec2(listW, contentSize.y),
                                  ImGuiChildFlags_NavFlattened);
                int focusedStart = lobbyStartListRender(g_startPickerCs,
                                                        g_startPickerMySlot,
                                                        startCount, listMasks,
                                                        listOnMap);
                ImGui::EndChild();
                ImGui::SameLine();
                ImVec2 imgMin = ImGui::GetCursorScreenPos();
                bool nearest = mapPreviewViewWantsNearestSampling(g_popupView);
                if (nearest) imguiPushNearestSampling();
                ImGui::Image((ImTextureID)tex, mapSize);
                if (nearest) imguiPopNearestSampling();
                highlightStartOnMap(imgMin, mapSize, focusedStart);
                /* In 3D the focused start's ring is outlined too. */
                mapPreviewViewSetStartsInFocus(g_popupView, -1, focusedStart);
                mapPreviewViewDrawControls(g_popupView, imgMin.x, imgMin.y,
                                           mapSize.x, mapSize.y);
            } else if (tex) {
                ImVec2 imgMin = ImGui::GetCursorScreenPos();
                /* Point-sample the zoomed map: the widget's offscreen is
                 * already built at the display size, so bilinear here only
                 * re-blended crisp tile art across the sub-pixel gap between
                 * the integer texture and the float Image rect. */
                bool nearest = mapPreviewViewWantsNearestSampling(g_popupView);
                if (nearest) imguiPushNearestSampling();
                ImGui::Image((ImTextureID)tex, contentSize);
                if (nearest) imguiPopNearestSampling();
                /* Overlay an InvisibleButton on the image rect so a
                 * click-drag pans the map instead of dragging the whole
                 * popup window around the lobby. The button takes the
                 * drag as an active item (which suppresses ImGui's
                 * drag-body-to-move-window); the title bar still moves
                 * the window. Mirrors the Choose Map dialog's preview. */
                ImGui::SetCursorScreenPos(imgMin);
                ImGui::SetNextItemAllowOverlap();
                ImGui::InvisibleButton("##MapPreviewPan", contentSize);
                bool   imgHovered = ImGui::IsItemHovered();
                /* Yield the left-drag to the start picker when over a movable
                 * marker (or mid-drag) so the map doesn't pan under the drag. */
                bool panSuppress = startPickerWantsDrag(imgMin, contentSize, imgHovered);
                MapPreviewInputOpts opts = { !panSuppress, true, true, true };
                /* A right click that opens a start's menu turns no camera. */
                bool menuClick = startPickerTakesRightClick(imgMin, contentSize,
                                                            imgHovered);
                mapPreviewViewHandleInput(g_popupView, imgHovered && !menuClick,
                                          &opts);
                renderStartPickerOverlay(imgMin, contentSize, imgHovered);
                /* In 3D the ring under the pointer is outlined. */
                mapPreviewViewSetStartsInFocus(g_popupView,
                    g_startPickerCs != NULL &&
                            ImGui::IsMouseHoveringRect(
                                imgMin, ImVec2(imgMin.x + contentSize.x,
                                               imgMin.y + contentSize.y))
                        ? startPickerHoverStart(imgMin, contentSize) : -1,
                    -1);
                /* The 2D/3D switch, top-left. */
                mapPreviewViewDrawControls(g_popupView, imgMin.x, imgMin.y,
                                           contentSize.x, contentSize.y);

                /* Controller, spatial view (no start-picker list): the pad
                 * pans via the D-pad (arrowPan, fed as arrow keys) but has no
                 * wheel to zoom, so overlay two focusable zoom buttons. "+"/"-"
                 * are punctuation, not localizable captions. Hidden in mouse
                 * mode (wheel zoom) and in the controller list view above. */
                /* The touch layout has no wheel either, and iOS gives no
                   pinch through the macOS path, so it gets the same pair. */
                if ((uiShouldUseControllerMode() && !g_startPickerCs) ||
                    (BOLO_MOBILE && uiModeIsTablet())) {
                    /* Placing the buttons moves the cursor to the image
                     * top-left; save it first and restore it last so the
                     * footer below still lays out at the bottom (where the
                     * pan InvisibleButton left the cursor), matching mouse
                     * mode exactly. */
                    ImVec2 afterSpatial = ImGui::GetCursorScreenPos();
                    float btn = ImGui::GetFrameHeight();
                    float pad = 8.0f;
                    /* A row down, under the 2D/3D switch. */
                    float top = imgMin.y + pad + btn + 4.0f;
                    ImGui::SetCursorScreenPos(ImVec2(imgMin.x + pad, top));
                    ImGui::SetNextItemAllowOverlap();
                    if (ImGui::Button("+##zoomIn", ImVec2(btn, btn)))
                        mapPreviewViewZoomIn(g_popupView);
                    ImGui::SetCursorScreenPos(
                        ImVec2(imgMin.x + pad, top + btn + 4.0f));
                    ImGui::SetNextItemAllowOverlap();
                    if (ImGui::Button("-##zoomOut", ImVec2(btn, btn)))
                        mapPreviewViewZoomOut(g_popupView);
                    ImGui::SetCursorScreenPos(afterSpatial);
                }
            }
            /* Zoom indicator overlay — aligned to the bottom-right of
             * the IMAGE rect, sitting just above the button row so it
             * doesn't overlap. Hidden in controller mode (no zoom). */
            if (!controllerPicker) {
                char zoomText[16];
                SDL_snprintf(zoomText, sizeof(zoomText), "%.2fx",
                             mapPreviewViewGetZoom(g_popupView));
                ImVec2 textSize = ImGui::CalcTextSize(zoomText);
                ImVec2 windowPos = ImGui::GetWindowPos();
                ImVec2 windowSize = ImGui::GetWindowSize();
                float pad = 8.0f;
                ImVec2 textPos(
                    windowPos.x + windowSize.x - textSize.x - pad
                        - ImGui::GetStyle().WindowPadding.x,
                    windowPos.y + windowSize.y - textSize.y - pad
                        - ImGui::GetStyle().WindowPadding.y - btnRowH);
                ImDrawList *dl = ImGui::GetWindowDrawList();
                ImVec2 bgMin(textPos.x - 4, textPos.y - 2);
                ImVec2 bgMax(textPos.x + textSize.x + 4, textPos.y + textSize.y + 2);
                dl->AddRectFilled(bgMin, bgMax, IM_COL32(0, 0, 0, 160), 4.0f);
                dl->AddText(textPos, IM_COL32(255, 255, 255, 220), zoomText);
            }
        } else {
            macOSPinchZoomConsume(); /* drain so it doesn't jump when data arrives */
            mapPreviewViewTouchPinchConsume();
            ImGui::Text("Map preview loading...");
        }

        /* Footer row — standard 2-button dialog footer (dialog_footer.h:
         * back-out/Close on the left, primary on the right). When the
         * lobby grants map-change permission we show [Close] [Choose map];
         * otherwise it's a lone view-only [Close]. "Choose map" latches a
         * request the lobby polls (mapPreviewPopupConsumeChangeRequest) to
         * open its Choose Map dialog. */
        if (g_showChangeButton) {
            int f = WBUI::DialogFooter(langGetText(STR_CLOSE),
                                       langGetText(STR_DLGLOBBY_CHOOSE_MAP_BTN));
            if (f == WBUI::FOOTER_CONFIRM) {
                g_changeRequested = true;
                g_popupOpen       = false;
            } else if (f == WBUI::FOOTER_CANCEL) {
                g_popupOpen = false;
            }
        } else {
            if (WBUI::DialogFooter(nullptr, langGetText(STR_CLOSE)) != WBUI::FOOTER_NONE) {
                g_popupOpen = false;
            }
        }
    }
    ImGui::End();

    /* Consume the per-frame picker context so the next frame must
     * re-set it (a non-lobby caller of the popup gets no overlay). */
    g_startPickerCs     = NULL;
    g_startPickerMySlot = -1;
}

void mapPreviewPopupClose(void) {
    if (g_popupOpen) {
        g_popupOpen = false;
    }
    g_assignMenuStart = -1;
}

bool mapPreviewPopupIsOpen(void) {
    return g_popupOpen;
}

void mapPreviewPopupRefreshOpen(const BYTE *compressedData, int compressedLen) {
    if (!g_popupOpen) return;
    if (!compressedData || compressedLen <= 0) return;
    ensureView();
    if (!g_popupView) return;
    /* Keep the user's current zoom/pan across the in-place reload —
     * the user opened this popup intentionally and is mid-interaction,
     * so snapping back to auto-fit would feel jarring. */
    mapPreviewViewLoadCompressedKeepCamera(g_popupView,
                                            compressedData,
                                            compressedLen);
}

void mapPreviewPopupSetShowChange(bool show) {
    g_showChangeButton = show;
}

void mapPreviewPopupSetStartPicker(struct ClientSim *cs, int myPlayerNum,
                                   bool effectiveHost) {
    g_startPickerCs            = cs;
    g_startPickerMySlot        = myPlayerNum;
    g_startPickerEffectiveHost = effectiveHost;
}

bool mapPreviewPopupConsumeChangeRequest(void) {
    bool v = g_changeRequested;
    g_changeRequested = false;
    return v;
}

void mapPreviewPopupDestroy(void) {
    if (g_popupView) {
        mapPreviewViewDestroy(g_popupView);
        g_popupView = NULL;
    }
    g_popupOpen = false;
}
