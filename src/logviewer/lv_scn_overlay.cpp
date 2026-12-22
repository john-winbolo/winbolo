/*
 * lv_scn_overlay.cpp - a recording's scenario panel, status line and
 * announcement at the playhead, and the embedded reel's drawing of them
 *
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The first half reads the playhead (lv_scn*Take) and lays the three out
 * over a picture of the game (lv_scnOverlayDraw); the standalone viewer's
 * Scenario Panel window and status line read through the same calls.
 *
 * The second half is the embedded reel's switch for them and its two ways
 * of drawing them: into the host's own ImGui frame (lvEmbedDrawPanelsImGui),
 * or onto the renderer's current target through an ImGui context of its own
 * (lvEmbedDrawPanels), for a host with no ImGui frame, such as WbvRender.
 */

#include "lv_scn_overlay.h"
#include "lv_presentation.h"
#include "../gui/sdl3/scenario_panel_arrow.h" /* SCN_PANEL_WORLD_PER_SQUARE */
#include "../gui/imgui_fonts.h"               /* imguiFontLoadData */

#include "imgui.h"
#include "imgui_impl_sdlrenderer3.h"
#include <SDL3/SDL.h>

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>

/* draw.h and backend.h are not included by name: their bolo headers clash
 * with this file's, as in imgui_scenario_panel.cpp. */
extern "C" {
    struct SDL_Texture  *lv_drawGetTilesTexture(void);
    struct SDL_Renderer *lv_drawGetSDLRenderer(void);
    uint32_t lv_screenGetTimeRunning(void);
    bool lv_playersIsInUse(BYTE playerNumber);
    void lv_playersGetPlayerName(BYTE playerNum, char *dest, size_t destSize);
    void lv_playersGetTankDetails(BYTE playerNumber, BYTE *mx, BYTE *my,
                                  BYTE *px, BYTE *py, BYTE *frame,
                                  bool *onBoat);
    void lv_clientMutexWaitFor(void);
    void lv_clientMutexRelease(void);
    bool lvEmbedIsActive(void);
#if defined(LV_SCENE3D)
    #include "game_view3d.h"
#endif
}
#if defined(LV_SCENE3D)
#include "scene3d_view.h"
#endif

/* ── The playhead ─────────────────────────────────────────────────────── */

/* The name a slot is playing under, for a name primitive, or NULL for a slot
 * nobody holds. One buffer a slot, since a list may name several. */
static const char *panelPlayerName(void *ctx, uint8_t slot) {
    static char names[MAX_TANKS][64];

    (void)ctx;
    if (slot >= MAX_TANKS || !lv_playersIsInUse(slot)) {
        return NULL;
    }
    lv_playersGetPlayerName(slot, names[slot], sizeof(names[slot]));
    return names[slot];
}

/* The way the picture faces, radians clockwise from north, for the panel's
 * rose and needles: the 3D view's camera while its scene is shown, and 0 for
 * the 2D map, which is north-up. */
static float panelViewYaw(void) {
#if defined(LV_SCENE3D)
    if (lv_view3dSceneShown()) {
        const Scene3dView *view = lv_view3dView();
        const Scene3dCamera *cam =
            (view != nullptr) ? scene3dViewCamera(view) : nullptr;
        if (cam != nullptr) return cam->yaw;
    }
#endif
    return 0.0f;
}

/* The row's bytes as they stood under the lock. Static because they are
 * several kilobytes. */
static uint8_t  s_bytes[SCN_PANEL_MAX];
static uint16_t s_len = 0;

bool lv_scnPanelTake(ScnPanelList *list, ScnPanelDrawEnv *env) {
    const LvPresPanelRow *row;
    bool                  have;
    uint32_t              tick = 0;
    bool                  haveSelf = false;
    float                 selfX = 0.0f, selfY = 0.0f;

    if (list == NULL || env == NULL) {
        return false;
    }
    /* Playback writes the stores on the decode timer, so the row is copied
     * out under its lock and parsed from the copy. */
    lv_clientMutexWaitFor();
    row  = lv_screenFollowedPanelRow();
    have = (row != NULL && row->len <= SCN_PANEL_MAX);
    if (have) {
        s_len = row->len;
        memcpy(s_bytes, row->bytes, row->len);
        tick = lv_screenServerTickAt(lv_screenGetTimeRunning());
        /* The followed tank, for a needle_to to point from: its square and
           the pixel in it, sixteen world units a pixel. A slot nobody holds
           reads as square 0, which no tank stands on. */
        {
            BYTE slot = lv_screenFollowedSlot();
            BYTE mx = 0, my = 0, px = 0, py = 0, frame = 0;
            bool onBoat = false;
            if (slot < MAX_TANKS && lv_playersIsInUse(slot)) {
                lv_playersGetTankDetails(slot, &mx, &my, &px, &py, &frame,
                                         &onBoat);
            }
            if (mx != 0 && my != 0) {
                haveSelf = true;
                selfX = (float)mx * (float)SCN_PANEL_WORLD_PER_SQUARE +
                        (float)px * 16.0f;
                selfY = (float)my * (float)SCN_PANEL_WORLD_PER_SQUARE +
                        (float)py * 16.0f;
            }
        }
    }
    lv_clientMutexRelease();
    if (!have || scnPanelParse(s_bytes, s_len, list) != SCN_PANEL_OK) {
        return false;
    }

    memset(env, 0, sizeof(*env));
    env->playerName = panelPlayerName;
    env->ctx        = NULL;
    env->tick       = tick;
    env->scale      = 0.0f;
    env->alpha      = 1.0f;
    env->tiles      = (void *)lv_drawGetTilesTexture();
    env->yaw        = panelViewYaw();
    env->haveSelf   = haveSelf;
    env->selfX      = selfX;
    env->selfY      = selfY;
    return true;
}

bool lv_scnStatusTake(char *line, size_t lineSize) {
    bool have = false;

    if (line == NULL || lineSize == 0) {
        return false;
    }
    line[0] = '\0';
    /* Copied out under the playback lock, as the panel row is. */
    lv_clientMutexWaitFor();
    {
        const LvPresStatus *row = lv_screenFollowedStatus();
        if (row != NULL) {
            uint32_t tick = lv_screenServerTickAt(lv_screenGetTimeRunning());
            have = scnStatusLineText(row->text, row->endsAt, tick, line,
                                     lineSize);
        }
    }
    lv_clientMutexRelease();
    return have;
}

/* Whether an announcement is for the player in slot: one to everyone always
 * is, one to a slot only to that slot, and one to a team only to a slot whose
 * team log_TeamSet has named and matches. A pair naming both a slot and a
 * team is taken as the slot, as the panel rows and the markers are. */
static bool announceFor(const LvPresAnnounce *a, BYTE slot) {
    BYTE team = 0;

    if (a->destPlayer < MAX_TANKS) {
        return a->destPlayer == slot;
    }
    if (a->destTeam == 0) {
        return true;
    }
    return slot < MAX_TANKS && lv_screenGetSlotTeam(slot, &team) &&
           team == a->destTeam;
}

bool lv_scnAnnounceTake(char *text, size_t textSize, float *shareX) {
    bool have = false;

    if (text == NULL || textSize == 0) {
        return false;
    }
    text[0] = '\0';
    if (shareX != NULL) *shareX = 0.5f;
    lv_clientMutexWaitFor();
    {
        const LvPresAnnounce *a = lv_screenGetAnnounce();
        if (a != NULL && a->set && announceFor(a, lv_screenFollowedSlot())) {
            uint32_t now     = lv_screenServerTickAt(lv_screenGetTimeRunning());
            uint32_t arrived = lv_screenServerTickAt(a->ms);
            if (scnAnnounceRemaining(a->text, arrived, a->ticks, now, NULL)) {
                snprintf(text, textSize, "%s", a->text);
                if (shareX != NULL && a->hasPos) {
                    *shareX = scnAnnouncePosShare(a->posX);
                }
                have = true;
            }
        }
    }
    lv_clientMutexRelease();
    return have;
}

/* ── Drawing ──────────────────────────────────────────────────────────── */

void lv_scnOutlinedText(ImDrawList *dl, ImFont *font, float height, ImVec2 pos,
                        float edgePx, const char *text) {
    const ImU32 edge = IM_COL32(0, 0, 0, 255);

    if (dl == nullptr || font == nullptr || text == nullptr) {
        return;
    }
    if (edgePx < 1.0f) edgePx = 1.0f;
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (dx == 0 && dy == 0) continue;
            dl->AddText(font, height,
                        ImVec2(pos.x + (float)dx * edgePx,
                               pos.y + (float)dy * edgePx),
                        edge, text);
        }
    }
    dl->AddText(font, height, pos, IM_COL32(255, 255, 255, 255), text);
}

/* The panel square's side as a share of the picture's shorter side: 136
 * pixels in a 600 by 340 clip, about the 128 the standalone viewer opens it
 * at, and the same share of a larger picture. */
#define LV_SCN_OVERLAY_PANEL_SHARE 0.40f

/* The smallest side the square is drawn at, in pixels. Below it the small
 * text in it cannot be read, and a picture too small for it shows no panel. */
#define LV_SCN_OVERLAY_PANEL_MIN 64.0f

/* The gap between the square, the text and the picture's edges, as a share
 * of the shorter side, and its least in pixels. */
#define LV_SCN_OVERLAY_INSET_SHARE 0.02f
#define LV_SCN_OVERLAY_INSET_MIN   3.0f

/* The status line's and the announcement's letter height, as a share of the
 * shorter side, held between the two sizes after it: about the game's own
 * size (18 pixels) in a 340-high clip. */
#define LV_SCN_OVERLAY_TEXT_SHARE 0.055f
#define LV_SCN_OVERLAY_TEXT_MIN   10.0f
#define LV_SCN_OVERLAY_TEXT_MAX   40.0f

/* The least a line is shrunk to fit across its room, as a share of its
 * letter height; a line still too wide at that is cut off at the sides. */
#define LV_SCN_OVERLAY_TEXT_SHRINK_MIN 0.6f

/* The panel's background: the dark grey of the viewer's windows, at about
 * four fifths, darker than the game's default panel (43 percent,
 * SCN_BG_OPACITY_DEFAULT in scn_panel_prefs.h) so the small writing in a
 * small square still reads over bright ground, and a little of the map
 * still shows through. */
#define LV_SCN_OVERLAY_PANEL_BG IM_COL32(20, 22, 26, 200)

/* Draws text's rows (split at "\n") from top, each centred on share across
 * the room [left, right), shrunk to fit it when too wide. Gives the y under
 * the last row. */
static float overlayRows(ImDrawList *dl, ImFont *font, const char *text,
                         float left, float right, float top, float letter,
                         float share, float edgePx) {
    const float room = right - left;
    const char *r    = text;
    char        row[LV_PRES_ANNOUNCE_MAX + SCN_STATUS_LINE_MAX + 1];

    while (r != NULL && *r != '\0') {
        const char *e = strchr(r, '\n');
        size_t      n = (e != NULL) ? (size_t)(e - r) : strlen(r);
        float       height = letter;
        float       lx = 0.0f, shrink = 1.0f;
        ImVec2      size;

        if (n >= sizeof(row)) n = sizeof(row) - 1;
        memcpy(row, r, n);
        row[n] = '\0';
        size = font->CalcTextSizeA(height, FLT_MAX, 0.0f, row);
        /* scnTextLineAcross is the game's rule for a line in the Scenario
           Text window, in its units; here a unit is a pixel. */
        scnTextLineAcross(room, size.x + 2.0f * edgePx, share, &lx, &shrink);
        if (shrink < 1.0f) {
            if (shrink < LV_SCN_OVERLAY_TEXT_SHRINK_MIN) {
                shrink = LV_SCN_OVERLAY_TEXT_SHRINK_MIN;
            }
            height = floorf(letter * shrink);
            size   = font->CalcTextSizeA(height, FLT_MAX, 0.0f, row);
            lx     = share * room - size.x * 0.5f;
            if (lx > room - size.x) lx = room - size.x;
            if (lx < 0.0f) lx = 0.0f;
            if (size.x > room) lx = (room - size.x) * 0.5f;
        }
        if (row[0] != '\0') {
            lv_scnOutlinedText(dl, font, height,
                               ImVec2(floorf(left + lx + edgePx), floorf(top)),
                               edgePx, row);
        }
        top += letter * 1.25f;
        r = (e != NULL) ? e + 1 : NULL;
    }
    return top;
}

void lv_scnOverlayDraw(float x, float y, float w, float h) {
    static ScnPanelList list;
    ScnPanelDrawEnv     env;
    char                status[SCN_STATUS_LINE_MAX];
    char                announce[LV_PRES_ANNOUNCE_MAX + 1];
    float               announceShare = 0.5f;
    ImDrawList         *dl   = ImGui::GetWindowDrawList();
    ImFont             *font = ImGui::GetFont();
    float               shorter, inset, side, letter, edgePx;
    float               textLeft, textRight, textTop;
    bool                havePanel, haveStatus, haveAnnounce;

    if (dl == nullptr || font == nullptr || w < 1.0f || h < 1.0f) {
        return;
    }
    havePanel    = lv_scnPanelTake(&list, &env);
    haveStatus   = lv_scnStatusTake(status, sizeof(status));
    haveAnnounce = lv_scnAnnounceTake(announce, sizeof(announce),
                                      &announceShare);
    if (!havePanel && !haveStatus && !haveAnnounce) {
        return;
    }

    shorter = (w < h) ? w : h;
    inset   = floorf(shorter * LV_SCN_OVERLAY_INSET_SHARE);
    if (inset < LV_SCN_OVERLAY_INSET_MIN) inset = LV_SCN_OVERLAY_INSET_MIN;
    side    = floorf(shorter * LV_SCN_OVERLAY_PANEL_SHARE);
    letter  = floorf(shorter * LV_SCN_OVERLAY_TEXT_SHARE);
    if (letter < LV_SCN_OVERLAY_TEXT_MIN) letter = LV_SCN_OVERLAY_TEXT_MIN;
    if (letter > LV_SCN_OVERLAY_TEXT_MAX) letter = LV_SCN_OVERLAY_TEXT_MAX;
    /* One pixel of edge at the game's 18-pixel line, more on a larger one. */
    edgePx  = floorf(letter / 18.0f + 0.5f);
    if (edgePx < 1.0f) edgePx = 1.0f;

    dl->PushClipRect(ImVec2(x, y), ImVec2(x + w, y + h), true);

    textLeft  = x + inset;
    textRight = x + w - inset;
    textTop   = y + inset;
    if (havePanel && side >= LV_SCN_OVERLAY_PANEL_MIN) {
        /* The top-left corner of the picture, in by the inset: where the
           game opens a panel (scnPanelDefaultPlace). */
        const float px = floorf(x + inset);
        const float py = floorf(y + inset);
        dl->AddRectFilled(ImVec2(px, py), ImVec2(px + side, py + side),
                          LV_SCN_OVERLAY_PANEL_BG);
        env.scale = side / (float)SCN_PANEL_UNITS;
        scnPanelDraw(&list, px, py, &env);
        /* The text goes beside the square, top to its top, as the game's
           Scenario Text window opens beside a panel
           (scnTextBesidePanelPlace). With too little room there it goes
           across the whole picture under the square instead. */
        if (textRight - (px + side + inset) >= w * 0.35f) {
            textLeft = px + side + inset;
        } else {
            textTop = py + side + inset;
        }
    }

    if (haveStatus) {
        textTop = overlayRows(dl, font, status, textLeft, textRight, textTop,
                              letter, 0.5f, edgePx);
    }
    if (haveAnnounce) {
        overlayRows(dl, font, announce, textLeft, textRight, textTop, letter,
                    announceShare, edgePx);
    }

    dl->PopClipRect();
}

/* ── The embedded reel ────────────────────────────────────────────────── */

/* Off until a host turns it on, and off again at lvEmbedEnd, so the round
 * recap's reel shows only the map unless its host asks. */
static bool s_showPanels = false;

/* The ImGui context lvEmbedDrawPanels draws through, and the renderer its
 * textures (the font) were made on. */
static ImGuiContext *s_ctx         = nullptr;
static SDL_Renderer *s_ctxRenderer = nullptr;

extern "C" void lvEmbedSetShowPanels(bool on) {
    s_showPanels = on;
}

extern "C" bool lvEmbedShowPanels(void) {
    return s_showPanels;
}

extern "C" void lvEmbedDrawPanelsImGui(float x, float y, float w, float h) {
    if (!s_showPanels || !lvEmbedIsActive()) {
        return;
    }
    lv_scnOverlayDraw(x, y, w, h);
}

/* Lets go of the context and the textures it made on its renderer. */
static void panelsContextDrop(void) {
    ImGuiContext *before;

    if (s_ctx == nullptr) {
        return;
    }
    before = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(s_ctx);
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui::DestroyContext(s_ctx);
    ImGui::SetCurrentContext(before != s_ctx ? before : nullptr);
    s_ctx         = nullptr;
    s_ctxRenderer = nullptr;
}

/* The context, made the first time and again for a new renderer, with the
 * game's Inter font when the data folder has it and ImGui's own when not.
 * Leaves the context current. False when it cannot be made. */
static bool panelsContextUse(SDL_Renderer *renderer) {
    if (s_ctx != nullptr && s_ctxRenderer != renderer) {
        panelsContextDrop();
    }
    if (s_ctx == nullptr) {
        s_ctx = ImGui::CreateContext();
        if (s_ctx == nullptr) {
            return false;
        }
        ImGui::SetCurrentContext(s_ctx);
        ImGuiIO &io    = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        {
            static const char *paths[] = { "data/fonts/InterVariable.ttf",
                                           "data/InterVariable.ttf" };
            unsigned char *data = nullptr;
            int            size = 0;
            for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
                data = imguiFontLoadData(paths[i], &size);
                if (data != nullptr) break;
            }
            if (data != nullptr) {
                ImFontConfig config;
                config.OversampleH = 3;
                config.OversampleV = 2;
                io.Fonts->AddFontFromMemoryTTF(data, size, 18.0f, &config);
            } else {
                io.Fonts->AddFontDefault();
            }
        }
        if (!ImGui_ImplSDLRenderer3_Init(renderer)) {
            ImGui::DestroyContext(s_ctx);
            s_ctx = nullptr;
            return false;
        }
        s_ctxRenderer = renderer;
    }
    ImGui::SetCurrentContext(s_ctx);
    return true;
}

extern "C" bool lvEmbedDrawPanels(const float dst[4]) {
    SDL_Renderer *renderer;
    ImGuiContext *before;
    int           outW = 0, outH = 0;

    if (!s_showPanels || !lvEmbedIsActive() || dst == NULL) {
        return false;
    }
    renderer = lv_drawGetSDLRenderer();
    if (renderer == NULL ||
        !SDL_GetCurrentRenderOutputSize(renderer, &outW, &outH) || outW < 1 ||
        outH < 1) {
        return false;
    }

    before = ImGui::GetCurrentContext();
    if (!panelsContextUse(renderer)) {
        ImGui::SetCurrentContext(before);
        return false;
    }
    {
        ImGuiIO &io                 = ImGui::GetIO();
        io.DisplaySize              = ImVec2((float)outW, (float)outH);
        io.DisplayFramebufferScale  = ImVec2(1.0f, 1.0f);
        io.DeltaTime                = 1.0f / 60.0f;
    }
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui::NewFrame();
    /* One window over the whole target with nothing of its own drawn: it is
       only there for its draw list. */
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2((float)outW, (float)outH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##lvembedpanels", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoNav |
                     ImGuiWindowFlags_NoFocusOnAppearing);
    lv_scnOverlayDraw(dst[0], dst[1], dst[2], dst[3]);
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::Render();
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
    ImGui::SetCurrentContext(before);
    return true;
}

extern "C" void lvEmbedPanelsShutdown(void) {
    panelsContextDrop();
    s_showPanels = false;
}
