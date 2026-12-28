/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
*Name:          Single Player picker
*Filename:      imgui_sp_picker.cpp
*Purpose:
*  The screen Single Player opens before the lobby. Three
*  columns: the modes in their groups on the left, the picked
*  mode's summary and the page its script describes for itself
*  in the middle (or, with none, the facts and rules in
*  data/single_player.json),
*  and on the right a recording of play from the embedded log
*  viewer's reel, its beats played in turn with their captions
*  and the scenario's panels over it, in 2D or in 3D by the
*  switch the map previews share, and the bot counts. Under
*  them, "Don't show this again" and Back, Lobby settings and
*  Play.
*
*  Runs its own ImGui context and event loop, as the other
*  menu screens do. The reel's viewer is a single instance:
*  it is closed whenever the mode changes and when the screen
*  closes, so the lobby's recap opens its own afterwards.
*
*  Also carries out the lobby half of a pick (spLobbyPlan):
*  the scripts, the bots the start could not seat, and Play's
*  start, sent from the lobby's own frame through the same
*  calls its buttons make.
*********************************************************/

#include <SDL3/SDL.h>

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "imgui.h"
#include "../../imgui_theme.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"
#include "imgui_dialog_utils.h"
#include "dialog_prefs_pump.h"
#include "dialog_footer.h"
#include "imgui_nav_outline.h"
#include "imgui_controller_prompt.h"
#include "../imgui_steam_nav.h"
#include "../wb_theme.h"

#include "lobby/lobby_internal.h"  /* the reel, Add Bot, Ready */

extern "C" {
#include "../sdl3draw.h"
#include "../view3d_switch.h"
#include "../../gamefront.h"
#include "../../lang.h"
#include "client_sim.h"
#include "client_net.h"
#include "imgui_keyboard.h"
#include "../../../common/wb_log.h"
#include "../../../scenario/scenario_host.h"  /* scenarioHostReadPage */
#include "../map_preview_view.h"  /* mapPreviewViewWants3d, mapPreviewDrawViewSwitch */
#include "imgui_sp_picker.h"
}
#include "scenario_page_view.h"
#include "../../../logviewer/game_view3d.h"  /* lv_view3dSetDetail, the clip's 3D looks */
#include "../scene3d/scene3d_view.h"         /* SCENE3D_VIEW_QUALITY_HIGH */
#include "../view3d_detail.h"                /* gameFrontView3dDetailInEffect */
#include "../../../logviewer/lv_zoom_text.h"  /* LV_ZOOM_STEP_LIST */

/* ------------------------------------------------------------------ */
/* The clip                                                            */
/* ------------------------------------------------------------------ */

/* The embedded viewer's 3D calls for a host that draws the view with a
 * camera of its own (lv_embed_3d.c). Hand-declared as lobby_internal.h
 * declares the reel's: logviewer.h does not build beside the client's
 * headers. */
extern "C" {
bool  lvEmbed3dAvailable(void);
bool  lvEmbed3dBegin(int quality, int samples, const char *skinPath);
bool  lvEmbed3dIsOn(void);
void  lvEmbed3dEnd(void);
void  lvEmbed3dSetCamera(int fromSlot, float fromX, float fromY, float fromHeading,
                         bool fromTrack, int toSlot, float toX, float toY,
                         float toHeading, bool toTrack, float share, float slide,
                         float zoom, float low);
void  lvEmbed3dRestart(void);
void *lvEmbed3dFrame(int width, int height, float step, float clock, int ownSlot);
int   lvEmbedSlotOfName(const char *name);
bool  lvEmbedTankPlace(int slot, float *x, float *y);
void  lvEmbedSetZoomStep(int index);
}

/* The 3D camera on the followed tank: behind it at the director scripts'
 * own tilt and distance (DIR_CAM3D_DEFAULT_TILT and _ZOOM), turning as it
 * turns. */
#define SP_CLIP_3D_SLIDE 0.30f
#define SP_CLIP_3D_ZOOM  1.0f

/* The recording playing in the clip frame. One at a time: the viewer the
 * reel runs on has a single instance. */
struct SpClip {
    int    mode = -1;         /* index of the mode it was opened for, -1 none */
    bool   open = false;      /* the reel is up */
    bool   missing = false;   /* no recording, or it would not load */
    int    beat = 0;          /* the beat playing */
    int    zoomStep = -1;     /* the 2D zoom step set, -1 none yet */
    /* Beats that start at or past the end of the recording, found once its
     * length is known, are left out. With none left the whole recording
     * plays, with no caption. */
    bool   beatsChecked = false;
    bool   beatGone[SP_BEATS_MAX] = {};
    bool   whole = false;
    bool   followed = false;  /* the beat's follow name has been found */
    int    slot = -1;         /* the followed player's slot, -1 until found */
    Uint64 lookMs = 0;        /* when the name was last looked for, 0 not yet */
    ImVec2 rect;
    /* The 3D picture: a view of the reel's own, made on the game's device
     * while the 2D and 3D switch is on 3D. */
    bool   view3d = false;    /* lvEmbed3dBegin made one for this reel */
    bool   failed3d = false;  /* it could not be made: the clip stays 2D */
    bool   shown3d = false;   /* the last frame drew the 3D picture */
    float  clock3d = 1.0f;    /* seconds the view has been drawn for, from 1 */
    /* The tank the 3D camera is on this beat: the followed one once it has
     * been on the map, until then a stand-in, -1 none yet. The view holds
     * at the last place it saw either while it has no tank. */
    bool   slotSeen = false;
    int    standIn = -1;
};

static SpClip s_clip;

static void spClipEnd3d(void) {
    if (s_clip.view3d) lvEmbed3dEnd();
    s_clip.view3d  = false;
    s_clip.shown3d = false;
}

static void spClipClose(void) {
    /* The 3D view goes before the reel it draws from. */
    spClipEnd3d();
    if (s_clip.open) {
        lvEmbedSetShowPanels(false);
        lobbyReelEnd();
    }
    s_clip = SpClip{};
}

/* The beat playing, or NULL for a mode with none. */
static const SpBeat *spClipBeat(const SpMode *m) {
    if (m->beatCount <= 0 || s_clip.whole) return nullptr;
    if (s_clip.beat < 0 || s_clip.beat >= m->beatCount) s_clip.beat = 0;
    return &m->beats[s_clip.beat];
}

/* The recording's bytes, on malloc terms: the viewer owns them from the
 * open on and lets them go with free(). Beside the executable first, then
 * from the working folder, as the other data files are read. */
static uint8_t *spClipRead(const char *rel, size_t *outLen) {
    char path[FILENAME_MAX];
    void *data = nullptr;
    size_t len = 0;
    const char *base = SDL_GetBasePath();
    *outLen = 0;
    if (base != nullptr && base[0] != '\0') {
        SDL_snprintf(path, sizeof(path), "%s%s", base, rel);
        data = SDL_LoadFile(path, &len);
    }
    if (data == nullptr) data = SDL_LoadFile(rel, &len);
    if (data == nullptr || len == 0) {
        SDL_free(data);
        return nullptr;
    }
    uint8_t *buf = (uint8_t *)malloc(len);
    if (buf != nullptr) {
        memcpy(buf, data, len);
        *outLen = len;
    }
    SDL_free(data);
    return buf;
}

/* The clip width, in points, that the zoom values in single_player.json are
 * chosen for: the clip in a 1024 by 768 window. A wider clip is zoomed in by
 * as much again, so it shows about the same squares around the action at
 * any window size. */
#define SP_CLIP_ZOOM_REF_W 440.0f

/* The Log Viewer's zoom step nearest zoom. */
static int spClipZoomStep(float zoom) {
    static const float steps[] = { LV_ZOOM_STEP_LIST };
    int best = 0;
    for (int i = 1; i < (int)SDL_arraysize(steps); i++) {
        if (SDL_fabsf(steps[i] - zoom) < SDL_fabsf(steps[best] - zoom)) best = i;
    }
    return best;
}

/* The 2D zoom for the beat playing, the beat's own or else the recording's,
 * scaled to the clip's width. Set as each beat starts and when the clip is
 * resized, not on every frame: a zoom the player turned the wheel to stays
 * for the rest of the beat. */
static void spClipApplyZoom(const SpMode *m, const SpBeat *b, float clipW) {
    if (!s_clip.open) return;
    float zoom = (b != nullptr && b->zoom > 0.0f) ? b->zoom : m->zoom;
    if (clipW > 0.0f) zoom *= clipW / SP_CLIP_ZOOM_REF_W;
    const int step = spClipZoomStep(zoom);
    if (step != s_clip.zoomStep) {
        lvEmbedSetZoomStep(step);
        s_clip.zoomStep = step;
    }
}

/* Puts the reel at the start of beat i, or the next after it not left out,
 * and plays it. */
static void spClipStartBeat(const SpMode *m, int i) {
    int at = 0;
    if (m->beatCount > 0) {
        at = i % m->beatCount;
        for (int k = 0; k < m->beatCount && s_clip.beatGone[at]; k++) {
            at = (at + 1) % m->beatCount;
        }
    }
    s_clip.beat = at;
    /* The beat's zoom is set afresh (spClipApplyZoom). */
    s_clip.zoomStep = -1;
    const SpBeat *b = spClipBeat(m);
    lvEmbedSeekToTime(b != nullptr ? (uint32_t)(b->start * 1000.0f) : 0u);
    lvEmbedPlay();
    s_clip.followed = false;
    s_clip.slot = -1;
    s_clip.lookMs = 0;
    s_clip.slotSeen = false;
    s_clip.standIn = -1;
    /* No smoke or wrecks carried over from the beat before. */
    if (s_clip.view3d) lvEmbed3dRestart();
}

static void spClipOpen(int modeIdx, const SpMode *m, ImVec2 rect) {
    spClipClose();
    s_clip.mode = modeIdx;
    s_clip.rect = rect;
    if (m->recording[0] == '\0') {
        s_clip.missing = true;
        return;
    }
    size_t len = 0;
    uint8_t *buf = spClipRead(m->recording, &len);
    if (buf == nullptr) {
        WB_LOG_INFO(WB_LOG_CAT_GUI, "Single Player picker: no recording at %s",
                    m->recording);
        s_clip.missing = true;
        return;
    }
    s_clip.open = lobbyReelOpenStandalone(buf, len, rect);
    if (!s_clip.open) {
        WB_LOG_WARN(WB_LOG_CAT_GUI,
                    "Single Player picker: %s would not play", m->recording);
        lobbyReelEnd();
        s_clip.missing = true;
        return;
    }
    /* Drawn from nobody's side: the recording is an example, not the
     * player's own round. */
    lvEmbedSetSelfName("");
    /* The scenario's panel, status line and announcement over the picture,
     * as the followed player had them. Off again when the clip closes, so
     * the lobby's reel shows only the map. */
    lvEmbedSetShowPanels(true);
    /* The viewer opens the reel at its widest zoom (0.5x); the clip is shown
     * at the beat's or the mode's own (spClipApplyZoom). */
    spClipStartBeat(m, 0);
}

/* Moves on to the next beat at the end of this one, from the last back to
 * the first, and keeps the view on the player the beat follows. A beat with
 * no end of its own runs to the end of the recording. */
static void spClipTick(const SpMode *m) {
    if (!s_clip.open) return;
    uint32_t cur = 0, total = 0;
    lvEmbedGetProgress(&cur, &total);
    if (total == 0) return;
    if (!s_clip.beatsChecked) {
        /* A beat that starts at or past the end would seek there and back
         * again on every frame. */
        s_clip.beatsChecked = true;
        int gone = 0;
        for (int i = 0; i < m->beatCount; i++) {
            if ((uint32_t)(m->beats[i].start * 1000.0f) >= total) {
                s_clip.beatGone[i] = true;
                gone++;
            }
        }
        if (gone > 0) {
            WB_LOG_WARN(WB_LOG_CAT_GUI,
                        "Single Player picker: %d of %d beats of %s start at "
                        "or past the end of the recording (%u ms); left out",
                        gone, m->beatCount, m->recording, (unsigned)total);
            s_clip.whole = gone >= m->beatCount;
            spClipStartBeat(m, s_clip.beat);
            return;
        }
    }
    const SpBeat *b = spClipBeat(m);
    uint32_t endMs = total;
    if (b != nullptr && b->end > b->start &&
        (uint32_t)(b->end * 1000.0f) < total) {
        endMs = (uint32_t)(b->end * 1000.0f);
    }
    /* At the end, or stopped there: the viewer stops at the end of the log
     * rather than wrapping. */
    if (cur + 50 >= endMs || !lvEmbedIsPlaying()) {
        spClipStartBeat(m, s_clip.beat + 1);
        b = spClipBeat(m);
    }
    /* The name looked for when the beat starts, and while it is not found
     * again at most once a second. */
    if (b != nullptr && b->follow[0] != '\0' &&
        (!s_clip.followed || s_clip.slot < 0)) {
        const Uint64 now = SDL_GetTicks();
        if (s_clip.lookMs == 0 || now - s_clip.lookMs >= 1000) {
            s_clip.lookMs = now;
            if (!s_clip.followed) {
                s_clip.followed = lvEmbedFocusPlayerByName(b->follow);
            }
            if (s_clip.slot < 0) s_clip.slot = lvEmbedSlotOfName(b->follow);
        }
    }
}

/* Whether the clip is to be drawn in 3D: the choice the map previews share
 * (map_preview_mode.h) is 3D, the game's device can draw the 3D view
 * (mapPreviewViewWants3d, false in builds with no 3D), the reel was opened
 * on SDL's GPU renderer (lvEmbed3dAvailable), and no view for this clip has
 * failed to be made. */
static bool spClipCan3d(void) {
    return s_clip.open && !s_clip.failed3d && lvEmbed3dAvailable();
}

static bool spClipWants3d(void) {
    return spClipCan3d() && mapPreviewViewWants3d();
}

/* The slot the 3D camera follows: the beat's player once their tank has
 * been on the map this beat, held at its last place while it is dead (the
 * view keeps where it last saw each tank). Until then, or for a beat that
 * follows nobody, a stand-in: the first tank on the map, kept for the beat
 * once chosen. -1 when no tank has been on the map. */
static int spClip3dSubject(void) {
    float x, y;
    if (s_clip.slot >= 0) {
        if (!s_clip.slotSeen && lvEmbedTankPlace(s_clip.slot, &x, &y)) {
            s_clip.slotSeen = true;
        }
        if (s_clip.slotSeen) return s_clip.slot;
    }
    if (s_clip.standIn < 0) {
        for (int i = 0; i < MAX_TANKS; i++) {
            if (lvEmbedTankPlace(i, &x, &y)) {
                s_clip.standIn = i;
                break;
            }
        }
    }
    return s_clip.standIn >= 0 ? s_clip.standIn : s_clip.slot;
}

/* The clip's 3D picture at rect's size in points, made the first time it is
 * wanted for the reel open, in the player's 3D quality and their active
 * skin. NULL while the view is being made, its ground built, or when it
 * cannot be: the 2D picture is shown then. */
static SDL_Texture *spClip3dFrame(ImVec2 rect) {
    if (!spClipWants3d()) {
        spClipEnd3d();
        return nullptr;
    }
    if (!s_clip.view3d) {
        const int quality = gameFrontView3dQuality < VIEW3D_QUALITY_CUSTOM
                                ? gameFrontView3dQuality
                                : SCENE3D_VIEW_QUALITY_HIGH;
        /* NULL: the active skin, the one the player's own 3D view uses. */
        if (!lvEmbed3dBegin(quality, 0, nullptr)) {
            WB_LOG_INFO(WB_LOG_CAT_GUI,
                        "Single Player picker: the clip's 3D view could not "
                        "be made; it stays 2D");
            s_clip.failed3d = true;
            lvEmbed3dEnd();
            return nullptr;
        }
        if (gameFrontView3dQuality >= VIEW3D_QUALITY_CUSTOM) {
            /* Custom's own values, as the lobby's reel draws with. */
            Scene3dDetail detail;
            gameFrontView3dDetailInEffect(&detail);
            lv_view3dSetDetail(&detail);
        }
        lv_view3dSetBaseBeams(gameFrontView3dHudBaseBeams);
        lv_view3dSetWind(gameFrontView3dWind);
        s_clip.view3d = true;
        s_clip.clock3d = 1.0f;
        /* A new view has seen no tank yet: the camera's subject is found
         * afresh. */
        s_clip.slotSeen = false;
        s_clip.standIn = -1;
    }
    if (!lvEmbed3dIsOn()) {
        /* The view gave up on its thread: not tried again for this clip. */
        s_clip.failed3d = true;
        spClipEnd3d();
        return nullptr;
    }
    const int slot = spClip3dSubject();
    if (slot < 0) return nullptr;
    float fb = ImGui::GetIO().DisplayFramebufferScale.x;
    if (fb <= 0.0f) fb = 1.0f;
    float step = ImGui::GetIO().DeltaTime;
    if (!(step > 0.0f)) step = 0.0f;
    if (step > 0.1f) step = 0.1f;
    s_clip.clock3d += step;
    lvEmbed3dSetCamera(slot, 0.0f, 0.0f, 0.0f, false, slot, 0.0f, 0.0f, 0.0f,
                       false, 1.0f, SP_CLIP_3D_SLIDE, SP_CLIP_3D_ZOOM, 0.0f);
    /* -1: nobody's side, every team in its team colours. */
    return (SDL_Texture *)lvEmbed3dFrame((int)(rect.x * fb), (int)(rect.y * fb),
                                         step, s_clip.clock3d, -1);
}

/* ------------------------------------------------------------------ */
/* Drawing helpers                                                     */
/* ------------------------------------------------------------------ */

static ImVec4 spAccent(void) {
    return wbThemeColor(g_theme->hostTagText);
}

static void spSectionHeading(const char *text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
}

/* "1 bot" or "N bots", into out. */
static void spBotCount(int n, char *out, size_t outLen) {
    if (n == 1) {
        SDL_strlcpy(out, langGetText(STR_SPPICK_BOT_ONE), outLen);
    } else {
        MessageArgs args = {};
        args.number = n;
        SDL_strlcpy(out, langGetTextFmt(STR_SPPICK_BOT_MANY, &args), outLen);
    }
}

/* The one-line account of who plays: a free-for-all, sides with enemies,
 * or the player's side alone against what the scenario sends. */
static void spBotSummary(const SpMode *m, const int *values, char *out,
                         size_t outLen) {
    int enemies, allies, everyone;
    MessageArgs args = {};
    spModeBotSides(m, values, &enemies, &allies, &everyone);
    out[0] = '\0';
    if (m->botCount == 0) return;
    if (everyone > 0 || (enemies == 0 && allies == 0 &&
                         m->bots[0].side == SP_SIDE_FREE_FOR_ALL)) {
        spBotCount(everyone, args.string1, sizeof(args.string1));
        SDL_strlcpy(out, langGetTextFmt(STR_SPPICK_SUM_FFA, &args), outLen);
        return;
    }
    bool hasEnemySetting = false;
    for (int i = 0; i < m->botCount; i++) {
        if (m->bots[i].side == SP_SIDE_ENEMY) hasEnemySetting = true;
    }
    if (hasEnemySetting) {
        spBotCount(enemies, args.string2, sizeof(args.string2));
        if (allies > 0) {
            spBotCount(allies, args.string1, sizeof(args.string1));
            SDL_strlcpy(out, langGetTextFmt(STR_SPPICK_SUM_TEAM_VS, &args), outLen);
        } else {
            SDL_strlcpy(args.string1, args.string2, sizeof(args.string1));
            SDL_strlcpy(out, langGetTextFmt(STR_SPPICK_SUM_VS, &args), outLen);
        }
        return;
    }
    if (allies > 0) {
        spBotCount(allies, args.string1, sizeof(args.string1));
        SDL_strlcpy(out, langGetTextFmt(STR_SPPICK_SUM_WAVES, &args), outLen);
    } else {
        SDL_strlcpy(out, langGetText(STR_SPPICK_SUM_ALONE_WAVES), outLen);
    }
}

/* A filled, rounded box around what the callback draws, the full width of
 * the column. */
template <typename F>
static void spBox(const char *id, ImU32 bg, ImU32 border, float pad, F body) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    ImVec2 start = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    ImGui::PushID(id);
    ImGui::SetCursorScreenPos(ImVec2(start.x + pad, start.y + pad));
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - pad * 2.0f);
    body();
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    ImGui::PopID();
    ImVec2 end(start.x + w, ImGui::GetItemRectMax().y + pad);
    dl->ChannelsSetCurrent(0);
    dl->AddRectFilled(start, end, bg, 6.0f);
    if (border != 0) dl->AddRect(start, end, border, 6.0f);
    dl->ChannelsMerge();
    ImGui::SetCursorScreenPos(ImVec2(start.x, end.y));
    ImGui::Dummy(ImVec2(w, 0.0f));
}

/* ------------------------------------------------------------------ */
/* The screen                                                          */
/* ------------------------------------------------------------------ */

static_assert(SP_SETTINGS_MAX == SCN_SETTINGS_MAX, "SP_SETTINGS_MAX");
static_assert(SP_SETTING_ID_LEN == SCN_SETTING_ID_LEN, "SP_SETTING_ID_LEN");

/* The page of a mode's script and the values chosen on it, read the first
 * time the mode is picked and kept until the screen closes. A page made by a
 * function is read again, from the same map or mod, when a value changes. */
struct SpModePage {
    char       map[FILENAME_MAX];   /* "" for a mod, which file names */
    char       file[SP_SCRIPT_LEN];
    ScnPage    page;
    ScnSetting rows[SCN_SETTINGS_MAX];
    int32_t    values[SCN_SETTINGS_MAX];
    int        numRows;
    bool       has;
};

struct SpPickerState {
    SpModeList *list;
    int  sel;
    int  values[SP_MODES_MAX][SP_BOT_SETTINGS_MAX];
    SpModePage *pages[SP_MODES_MAX];
    bool dontShow;
    bool focusPending;
};

/* The mode list, in the file's group order and, within a group, the file's
 * mode order. Selecting a row picks it; arrows and the D-pad move between
 * rows as they do in any list. */
static void spDrawModeList(SpPickerState *st, float s) {
    const SpModeList *list = st->list;
    for (int g = 0; g < list->groupCount; g++) {
        bool any = false;
        for (int i = 0; i < list->modeCount; i++) {
            if (SDL_strcmp(list->modes[i].group, list->groups[g].id) == 0) any = true;
        }
        if (!any) continue;
        if (g > 0) ImGui::Spacing();
        spSectionHeading(list->groups[g].label);
        for (int i = 0; i < list->modeCount; i++) {
            const SpMode *m = &list->modes[i];
            if (SDL_strcmp(m->group, list->groups[g].id) != 0) continue;
            ImGui::PushID(i);
            const bool selected = (i == st->sel);
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            const float  w   = ImGui::GetContentRegionAvail().x;
            const float  wrapW = w - 16.0f * s;
            const ImVec2 nameSize = ImGui::CalcTextSize(m->name);
            const ImVec2 tagSize  = ImGui::CalcTextSize(m->summary, nullptr, false, wrapW);
            const float  h = 8.0f * s + nameSize.y + 2.0f * s + tagSize.y + 8.0f * s;
            if (ImGui::Selectable("##mode", selected, 0, ImVec2(w, h))) {
                st->sel = i;
            }
            if (st->focusPending && selected) {
                ImGui::SetItemDefaultFocus();
            }
            ImDrawList *dl = ImGui::GetWindowDrawList();
            if (!selected) {
                dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h),
                                  ImGui::GetColorU32(ImGuiCol_FrameBg), 4.0f);
            } else {
                dl->AddRect(pos, ImVec2(pos.x + w, pos.y + h),
                            ImGui::GetColorU32(ImGuiCol_NavCursor), 4.0f, 0, 2.0f);
            }
            dl->AddText(ImVec2(pos.x + 8.0f * s, pos.y + 8.0f * s),
                        ImGui::GetColorU32(ImGuiCol_Text), m->name);
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize() * 0.9f,
                        ImVec2(pos.x + 8.0f * s, pos.y + 10.0f * s + nameSize.y),
                        ImGui::GetColorU32(ImGuiCol_TextDisabled), m->summary,
                        nullptr, wrapW);
            ImGui::PopID();
            ImGui::Dummy(ImVec2(0.0f, 2.0f * s));
        }
    }
}

/* Has a function's page made again with the values chosen now. One that comes
 * back with nothing to draw is a script's mistake, already in the log, and the
 * page on the screen stays. */
static void spPageAgain(SpModePage *mp) {
    SpModePage *made = (SpModePage *)SDL_calloc(1, sizeof(*made));
    uint8_t    *blob = (uint8_t *)malloc(SCN_PAGE_BLOB_MAX);
    ScnPageAsk  ask  = { mp->rows, mp->values, mp->numRows, nullptr };
    size_t      len  = 0;

    if (made != nullptr && blob != nullptr &&
        scenarioHostReadPage(mp->map[0] != '\0' ? mp->map : nullptr, mp->file,
                             gameFrontHostingScenarioDir, &ask, made->file,
                             sizeof(made->file), made->rows, &made->numRows,
                             blob, &len) &&
        scnPageBlobRead(blob, len, &made->page) &&
        scenarioPageViewHas(&made->page)) {
        mp->page = made->page;
    }
    free(blob);
    SDL_free(made);
}

/* Reads one script's page into mp. False, with mp->has false, for a script
 * that is not there or describes none. */
static bool spPageRead(SpModePage *mp, const char *mapPath, const char *file) {
    uint8_t *blob = (uint8_t *)malloc(SCN_PAGE_BLOB_MAX);
    size_t   len  = 0;

    if (blob == nullptr) return false;
    SDL_strlcpy(mp->map, mapPath != nullptr ? mapPath : "", sizeof(mp->map));
    mp->has = scenarioHostReadPage(mapPath, file, gameFrontHostingScenarioDir,
                                   nullptr, mp->file, sizeof(mp->file),
                                   mp->rows, &mp->numRows, blob, &len) &&
              len > 0 && scnPageBlobRead(blob, len, &mp->page) &&
              scenarioPageViewHas(&mp->page);
    free(blob);
    for (int i = 0; i < mp->numRows; i++) mp->values[i] = mp->rows[i].def;
    return mp->has;
}

/* The page of the picked mode: the script beside its map, else the first of
 * its scripts that has one. NULL when none does. */
static SpModePage *spPageOf(SpPickerState *st) {
    const SpMode *m  = &st->list->modes[st->sel];
    SpModePage   *mp = st->pages[st->sel];

    if (mp == nullptr) {
        mp = (SpModePage *)SDL_calloc(1, sizeof(*mp));
        if (mp == nullptr) return nullptr;
        st->pages[st->sel] = mp;
        if (m->map[0] != '\0' && !spPageRead(mp, m->map, nullptr)) {
            const char *base = SDL_GetBasePath();
            char        path[FILENAME_MAX];

            SDL_snprintf(path, sizeof(path), "%s%s", base ? base : "", m->map);
            spPageRead(mp, path, nullptr);
        }
        for (int i = 0; i < m->scriptCount && !mp->has; i++) {
            spPageRead(mp, nullptr, m->scripts[i]);
        }
    }
    return mp->has ? mp : nullptr;
}

static void spDrawPage(SpModePage *mp, float s) {
    ScnPageView v = {};

    v.page       = &mp->page;
    v.file       = mp->file;
    v.localSaves = true;
    v.rows       = mp->rows;
    v.numRows    = mp->numRows;
    v.values     = mp->values;
    v.canEdit    = true;
    scenarioPageViewDraw(&v, s);
    for (int c = 0; c < v.numChanges; c++) {
        for (int i = 0; i < mp->numRows; i++) {
            if (SDL_strcmp(mp->rows[i].id, v.changes[c].id) == 0) {
                mp->values[i] = v.changes[c].value;
            }
        }
    }
    if (v.numChanges > 0 && mp->page.live) spPageAgain(mp);
}

static void spDrawDetails(const SpMode *m, SpModePage *mp, float s) {
    ImGui::PushFont(nullptr, ImGui::GetFontSize() * 1.6f);
    ImGui::TextColored(spAccent(), "%s", m->name);
    ImGui::PopFont();
    ImGui::TextWrapped("%s", m->summary);
    ImGui::Spacing();

    if (mp != nullptr) {
        spDrawPage(mp, s);
        return;
    }

    /* Fact boxes, side by side, wrapping to a new row when the column runs
     * out. */
    if (m->factCount > 0) {
        const float avail = ImGui::GetContentRegionAvail().x;
        float x = 0.0f;
        for (int i = 0; i < m->factCount; i++) {
            const SpFact *f = &m->facts[i];
            const float labelSize = ImGui::GetFontSize() * 0.8f;
            ImVec2 ls = ImGui::GetFont()->CalcTextSizeA(labelSize, FLT_MAX, 0.0f, f->label);
            ImVec2 vs = ImGui::CalcTextSize(f->value);
            float bw = (ls.x > vs.x ? ls.x : vs.x) + 20.0f * s;
            float bh = ls.y + vs.y + 12.0f * s;
            if (x > 0.0f && x + bw > avail) {
                x = 0.0f;
                ImGui::NewLine();
            }
            if (x > 0.0f) ImGui::SameLine(0.0f, 8.0f * s);
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImDrawList *dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p, ImVec2(p.x + bw, p.y + bh),
                              ImGui::GetColorU32(ImGuiCol_FrameBg), 6.0f);
            dl->AddText(ImGui::GetFont(), labelSize, ImVec2(p.x + 10.0f * s, p.y + 5.0f * s),
                        ImGui::GetColorU32(ImGuiCol_TextDisabled), f->label);
            dl->AddText(ImVec2(p.x + 10.0f * s, p.y + 7.0f * s + ls.y),
                        ImGui::GetColorU32(ImGuiCol_Text), f->value);
            ImGui::Dummy(ImVec2(bw, bh));
            x += bw + 8.0f * s;
        }
    }

    ImGui::Spacing();
    ImGui::Spacing();
    if (m->ruleCount > 0) spSectionHeading(langGetText(STR_SPPICK_HOW_IT_WORKS));
    for (int i = 0; i < m->ruleCount; i++) {
        ImGui::TextWrapped("%s", m->rules[i]);
        ImGui::Spacing();
    }

    if (m->howToWin[0] != '\0') {
        ImGui::Spacing();
        ImVec4 accent = spAccent();
        ImU32 border = ImGui::GetColorU32(ImVec4(accent.x, accent.y, accent.z, 0.6f));
        spBox("howtowin", ImGui::GetColorU32(ImGuiCol_FrameBg), border, 10.0f * s, [&]() {
            ImGui::TextColored(accent, "%s", langGetText(STR_SPPICK_HOW_TO_WIN));
            ImGui::TextWrapped("%s", m->howToWin);
        });
    }
}

/* ASCII capitals for the caption over the clip; anything else is left as
 * written. */
static void spUpper(const char *in, char *out, size_t outLen) {
    size_t i = 0;
    for (; in[i] != '\0' && i + 1 < outLen; i++) {
        char c = in[i];
        out[i] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
    }
    out[i] = '\0';
}

/* The clip takes the height left above the panel under it (`belowH`), up
 * to three quarters of its width. Room is kept under it for the longest
 * line of text of the mode's beats, so the panel under it holds still as
 * the beats change. */
static void spDrawClip(SpPickerState *st, const SpMode *m, float s, float belowH) {
    const float w = floorf(ImGui::GetContentRegionAvail().x);
    float below = belowH;
    float textH = 0.0f;
    for (int i = 0; i < m->beatCount; i++) {
        if (m->beats[i].text[0] == '\0') continue;
        float th = ImGui::CalcTextSize(m->beats[i].text, nullptr, false, w).y;
        if (th > textH) textH = th;
    }
    if (textH > 0.0f) below += ImGui::GetStyle().ItemSpacing.y * 2.0f + textH;
    float h = floorf(ImGui::GetContentRegionAvail().y - below);
    if (h > floorf(w * 0.75f)) h = floorf(w * 0.75f);
    if (h < 80.0f * s) h = 80.0f * s;
    const ImVec2 rect(w, h);

    if (s_clip.mode != st->sel) {
        spClipOpen(st->sel, m, rect);
    }
    spClipTick(m);
    const SpBeat *beat = s_clip.open ? spClipBeat(m) : nullptr;
    spClipApplyZoom(m, beat, w);

    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    SDL_Texture *scene = s_clip.open ? spClip3dFrame(rect) : nullptr;
    s_clip.shown3d = scene != nullptr;
    if (scene != nullptr) {
        ImGui::Image((ImTextureID)scene, rect);
        lvEmbedDrawPanelsImGui(p0.x, p0.y, rect.x, rect.y);
    } else if (s_clip.open) {
        /* The 2D reel, its panels with it; also while the 3D picture is
         * being made. */
        lobbyReelRenderPreview(rect);
    } else {
        dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + h),
                          ImGui::GetColorU32(ImGuiCol_FrameBg), 6.0f);
        const char *none = langGetText(STR_SPPICK_NO_CLIP);
        ImVec2 ts = ImGui::CalcTextSize(none);
        dl->AddText(ImVec2(p0.x + (w - ts.x) * 0.5f, p0.y + (h - ts.y) * 0.5f),
                    ImGui::GetColorU32(ImGuiCol_TextDisabled), none);
        ImGui::Dummy(rect);
    }
    dl->AddRect(p0, ImVec2(p0.x + w, p0.y + h), ImGui::GetColorU32(ImGuiCol_Border), 6.0f);

    /* The beat's caption in big letters across the foot of the picture,
     * over a band that fades out upwards so it reads on any map. The top
     * is the scenario's panels' and the switch's. */
    if (beat != nullptr && beat->caption[0] != '\0') {
        char cap[SP_LABEL_LEN];
        spUpper(beat->caption, cap, sizeof(cap));
        const float size = ImGui::GetFontSize() * 1.6f;
        ImVec2 cs = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, cap);
        const float band = cs.y + 22.0f * s;
        dl->AddRectFilledMultiColor(ImVec2(p0.x, p0.y + h - band), ImVec2(p0.x + w, p0.y + h),
                                    IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0),
                                    IM_COL32(0, 0, 0, 200), IM_COL32(0, 0, 0, 200));
        dl->AddText(ImGui::GetFont(), size,
                    ImVec2(p0.x + 12.0f * s, p0.y + h - cs.y - 8.0f * s),
                    IM_COL32(255, 255, 255, 255), cap);
    }

    /* The 2D and 3D switch in the picture's top-right corner, the top-left
     * being the scenario panel's: the map previews' own button, turning the
     * one choice they share. Only over a clip that plays. */
    if (s_clip.open) {
        mapPreviewDrawViewSwitch(p0.x, p0.y, w, h, true, spClipCan3d(),
                                 s_clip.view3d && !s_clip.shown3d,
                                 langGetText(STR_SPPICK_CLIP_TO_3D_TIP),
                                 langGetText(STR_SPPICK_CLIP_TO_2D_TIP),
                                 s_clip.failed3d
                                     ? langGetText(STR_SPPICK_CLIP_3D_FAILED)
                                     : nullptr);
    }

    if (beat != nullptr && beat->text[0] != '\0') {
        ImGui::Spacing();
        ImGui::TextWrapped("%s", beat->text);
    }
}

static void spDrawBots(SpPickerState *st, const SpMode *m, float s) {
    int *values = st->values[st->sel];
    char summary[SP_LINE_LEN];
    spBotSummary(m, values, summary, sizeof(summary));

    spBox("bots", ImGui::GetColorU32(ImGuiCol_PopupBg),
          ImGui::GetColorU32(ImGuiCol_Border), 10.0f * s, [&]() {
        spSectionHeading(langGetText(STR_SPPICK_WHOS_PLAYING));
        if (summary[0] != '\0') {
            ImGui::SameLine(0.0f, 16.0f * s);
            ImGui::TextUnformatted(summary);
        }
        const float btn = ImGui::GetFrameHeight() * 1.4f;
        const float rowW = ImGui::GetContentRegionAvail().x;
        for (int i = 0; i < m->botCount; i++) {
            const SpBotSetting *b = &m->bots[i];
            ImGui::PushID(i);
            ImGui::BeginGroup();
            ImGui::TextUnformatted(b->label);
            MessageArgs args = {};
            args.number  = b->min;
            args.number2 = b->max;
            ImGui::TextDisabled("%s", langGetTextFmt(STR_SPPICK_RANGE, &args));
            ImGui::EndGroup();

            /* − value + at the right of the row. */
            const float valW = ImGui::CalcTextSize("00").x + 12.0f * s;
            const float ctlW = btn * 2.0f + valW + ImGui::GetStyle().ItemSpacing.x * 2.0f;
            ImGui::SameLine(rowW - ctlW > 0.0f ? rowW - ctlW : 0.0f);
            ImGui::BeginGroup();
            MessageArgs nameArgs = {};
            SDL_strlcpy(nameArgs.string1, b->label, sizeof(nameArgs.string1));
            const bool canRemove = spModeBotCanRemove(m, values, i);
            const bool canAdd    = spModeBotCanAdd(m, values, i);
            ImGui::BeginDisabled(!canRemove);
            if (ImGui::Button("-", ImVec2(btn, btn))) values[i]--;
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", langGetTextFmt(STR_SPPICK_ONE_FEWER, &nameArgs));
            }
            ImGui::SameLine();
            char num[8];
            SDL_snprintf(num, sizeof(num), "%d", values[i]);
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(valW, btn));
            ImGui::PushFont(nullptr, ImGui::GetFontSize() * 1.3f);
            ImVec2 ns = ImGui::CalcTextSize(num);
            ImGui::GetWindowDrawList()->AddText(
                ImVec2(p.x + (valW - ns.x) * 0.5f, p.y + (btn - ns.y) * 0.5f),
                ImGui::GetColorU32(spAccent()), num);
            ImGui::PopFont();
            ImGui::SameLine();
            ImGui::BeginDisabled(!canAdd);
            if (ImGui::Button("+", ImVec2(btn, btn))) values[i]++;
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                if (!canAdd && values[i] < b->max) {
                    MessageArgs capArgs = {};
                    capArgs.number = spModeBotCap(m);
                    ImGui::SetTooltip("%s", langGetTextFmt(STR_SPPICK_CAP, &capArgs));
                } else {
                    ImGui::SetTooltip("%s", langGetTextFmt(STR_SPPICK_ONE_MORE, &nameArgs));
                }
            }
            ImGui::EndGroup();
            ImGui::PopID();
        }
        if (m->botNote[0] != '\0') {
            ImGui::TextDisabled("%s", m->botNote);
        }
    });
}

extern "C" int imguiSpPickerShow(SpPickerChoice *out) {
    SDL_Window *window = sdl3DrawGetWindow();
    SDL_Renderer *renderer = sdl3DrawGetRenderer();
    if (!window || !renderer || out == nullptr) return SP_PICKER_SKIP;

    SpPickerState st = {};
    st.list = (SpModeList *)SDL_calloc(1, sizeof(SpModeList));
    if (st.list == nullptr) return SP_PICKER_SKIP;
    if (!spModesLoadDefault(st.list)) {
        WB_LOG_WARN(WB_LOG_CAT_GUI,
                    "Single Player picker: %s is missing or holds no modes; "
                    "opening the lobby", SP_MODES_FILE);
        SDL_free(st.list);
        return SP_PICKER_SKIP;
    }
    for (int i = 0; i < st.list->modeCount; i++) {
        spModeBotDefaults(&st.list->modes[i], st.values[i]);
    }
    /* Open on the mode picked last time in this run, else the first. */
    static char s_lastId[SP_ID_LEN] = "";
    for (int i = 0; i < st.list->modeCount; i++) {
        if (SDL_strcmp(st.list->modes[i].id, s_lastId) == 0) st.sel = i;
    }
    st.focusPending = true;

    int savedLogW = 0, savedLogH = 0;
    SDL_RendererLogicalPresentation savedLogMode = SDL_LOGICAL_PRESENTATION_DISABLED;
    dialogSaveLogicalPresentation(renderer, &savedLogW, &savedLogH, &savedLogMode);

#if !BOLO_MOBILE
    /* The size the lobby that follows opens at, so the window does not jump
     * between the two. */
    {
        int w = 1024, h = 768;
        if (gameFrontLobbyW > 0 && gameFrontLobbyH > 0) {
            w = gameFrontLobbyW;
            h = gameFrontLobbyH;
        }
        if (w < 1024) w = 1024;
        if (h < 700) h = 700;
        dialogSetWindowSize(window, w, h);
    }
    dialogSetWindowTitle(window, langGetText(STR_SPPICK_TITLE));
    SDL_SetWindowResizable(window, true);
#endif
    dialogRestorePosition(window);
    SDL_ShowWindow(window);
    SDL_RaiseWindow(window);

    int screenW = 1024, screenH = 768;
    SDL_GetWindowSize(window, &screenW, &screenH);
    float s = dialogComputeScale(screenW, screenH);
#if !BOLO_MOBILE
    if (!uiModeIsSteamDeck() && !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN)) {
        s = 1.0f;
    }
#endif

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.ConfigNavCursorVisibleAlways = true;
    io.IniFilename = nullptr;
    ImGui::StyleColorsDark();
    imguiApplyBoloTheme();
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);
    dialogApplyScaling(s);

    /* The menu's background game is neither run nor drawn here, as in the
     * lobby: the screen covers it, and its bots and picture would cost as
     * much again as the clip. It carries on from where it was on Back. */

    int result = SP_PICKER_BACK;
    bool running = true;

    while (running) {
        Uint64 frameCapStart = dialogFrameCapBegin();
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            sdl3ImguiView3dSwitchEvent(&ev);
            ImGui_ImplSDL3_ProcessEvent(&ev);
            dialogHandleGamepadCancelEvent(window, &ev);   /* B is Back */
            if (dialogHandleDevicePresetEvent(window, &ev)) continue;
            dialogHandleWindowMoveResize(window, &ev);
            if (dialogHandleQuitEvent(window, &ev)) {
                result = SP_PICKER_BACK;
                running = false;
            }
        }

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        dialogResetTextInputArea(window);
        dialogOverrideFramebufferScale(renderer);
        ImGui::NewFrame();
        imguiSteamNavActivateMenuSet();
        imguiSteamNavFeedCurrentContext();
        controllerDialogsRenderMenu();

        int winW, winH;
        SDL_GetWindowSize(window, &winW, &winH);
        const DialogSafeInsets ins = dialogGetSafeInsets(window);

        ImGui::SetNextWindowPos(ImVec2(ins.left, ins.top));
        ImGui::SetNextWindowSize(ImVec2((float)winW - ins.left - ins.right,
                                        (float)winH - ins.top - ins.bottom));
        ImGui::SetNextWindowBgAlpha(0.92f);
        ImGui::Begin("##SpPicker", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);

        if (WBUI::DrawPanelCloseX()) {
            result = SP_PICKER_BACK;
            running = false;
        }

        /* Header: the title and one line on what the screen is for. */
        ImGui::PushFont(nullptr, ImGui::GetFontSize() * 1.5f);
        ImGui::TextColored(spAccent(), "%s", langGetText(STR_SPPICK_TITLE));
        ImGui::PopFont();
        ImGui::SameLine(0.0f, 16.0f * s);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", langGetText(STR_SPPICK_INTRO));
        ImGui::Separator();
        ImGui::Spacing();

        const SpMode *m = &st.list->modes[st.sel];

        /* The footer's height is kept back so the three columns end above
         * it. */
        const ImGuiStyle &style = ImGui::GetStyle();
        const float buttonH = ImGui::GetFrameHeight() * 1.5f;
        /* One row: the buttons are its tallest item. */
        const float footerH = buttonH + style.ItemSpacing.y * 3.0f +
                              style.WindowPadding.y + 2.0f;
        const float bodyH = ImGui::GetContentRegionAvail().y - footerH;
        const float bodyW = ImGui::GetContentRegionAvail().x;
        const float gap = 16.0f * s;
        float leftW  = floorf(bodyW * 0.22f);
        float midW   = floorf(bodyW * 0.31f);
        if (leftW < 200.0f * s) leftW = 200.0f * s;
        const float rightW = bodyW - leftW - midW - gap * 2.0f;

        ImGui::BeginChild("##modes", ImVec2(leftW, bodyH), ImGuiChildFlags_NavFlattened);
        spDrawModeList(&st, s);
        ImGui::EndChild();
        if (st.sel != (int)(m - st.list->modes)) m = &st.list->modes[st.sel];

        ImGui::SameLine(0.0f, gap);
        ImGui::BeginChild("##details", ImVec2(midW, bodyH), ImGuiChildFlags_NavFlattened);
        ImGui::PushID(st.sel);
        spDrawDetails(m, spPageOf(&st), s);
        ImGui::PopID();
        ImGui::EndChild();

        ImGui::SameLine(0.0f, gap);
        ImGui::BeginChild("##right", ImVec2(rightW, bodyH),
                          ImGuiChildFlags_NavFlattened,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        /* Who's playing sits at the bottom of the column; the clip fills the
         * space above it. */
        {
            const float botsH = ImGui::GetFrameHeight() * 1.4f * (float)m->botCount +
                                ImGui::GetTextLineHeightWithSpacing() * 2.0f +
                                (m->botNote[0] != '\0' ? ImGui::GetTextLineHeightWithSpacing() : 0.0f) +
                                24.0f * s;
            spDrawClip(&st, m, s, botsH + style.ItemSpacing.y * 2.0f + style.WindowPadding.y);
            ImGui::Spacing();
            float y = ImGui::GetCursorPosY();
            float bottom = ImGui::GetWindowHeight() - botsH - style.WindowPadding.y;
            if (bottom > y) ImGui::SetCursorPosY(bottom);
            spDrawBots(&st, m, s);
        }
        ImGui::EndChild();

        /* Footer: the checkbox on the left, the three buttons on the
         * right with Play last. */
        ImGui::Separator();
        ImGui::Spacing();
        {
            /* The checkbox is centred on the buttons' row; its explanation
             * follows on the same line when there is room before the
             * buttons, and is a tooltip otherwise. */
            const float rowY = ImGui::GetCursorPosY();
            /* Ticked, it names the Settings tab that turns the screen back
             * on (imgui_settings.cpp, its General tab). */
            char hint[256];
            if (st.dontShow) {
                MessageArgs tabArgs = {};
                SDL_strlcpy(tabArgs.string1, langGetText(STR_DLGLOBBY_CHAT_GENERAL),
                            sizeof(tabArgs.string1));
                SDL_strlcpy(hint, langGetTextFmt(STR_SPPICK_DONT_SHOW_ON, &tabArgs),
                            sizeof(hint));
            } else {
                SDL_strlcpy(hint, langGetText(STR_SPPICK_DONT_SHOW_OFF), sizeof(hint));
            }
            ImGui::SetCursorPosY(rowY + (buttonH - ImGui::GetFrameHeight()) * 0.5f);
            ImGui::Checkbox(langGetText(STR_SPPICK_DONT_SHOW), &st.dontShow);
            const bool checkHovered = ImGui::IsItemHovered();
            const float hintX = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x +
                                16.0f * s;

            MessageArgs playArgs = {};
            SDL_strlcpy(playArgs.string1, m->name, sizeof(playArgs.string1));
            char playLabel[128];
            SDL_strlcpy(playLabel, langGetTextFmt(STR_SPPICK_PLAY, &playArgs), sizeof(playLabel));
            const char *backLabel  = langGetText(STR_BACK);
            const char *lobbyLabel = langGetText(STR_SPPICK_LOBBY);
            const float padX = style.FramePadding.x * 3.0f;
            const float backW  = ImGui::CalcTextSize(backLabel).x + padX * 2.0f;
            const float lobbyW = ImGui::CalcTextSize(lobbyLabel).x + padX * 2.0f;
            float playW = ImGui::CalcTextSize(playLabel).x + padX * 2.0f;
            if (playW < 220.0f * s) playW = 220.0f * s;
            const float rowW = backW + lobbyW + playW + style.ItemSpacing.x * 2.0f;
            const float buttonsX = ImGui::GetContentRegionMax().x - rowW;

            if (hintX + ImGui::CalcTextSize(hint).x + 16.0f * s <= buttonsX) {
                ImGui::SetCursorPos(ImVec2(hintX, rowY + (buttonH - ImGui::GetTextLineHeight()) * 0.5f));
                ImGui::TextDisabled("%s", hint);
            } else if (checkHovered) {
                imguiHelpTooltip(hint);
            }
            ImGui::SetCursorPos(ImVec2(buttonsX, rowY));

            WBUI::PushCancelStyle();
            if (ImGui::Button(backLabel, ImVec2(backW, buttonH))) {
                result = SP_PICKER_BACK;
                running = false;
            }
            WBUI::PopCancelStyle();
            ImGui::SameLine();
            if (ImGui::Button(lobbyLabel, ImVec2(lobbyW, buttonH))) {
                out->play = false;
                result = SP_PICKER_START;
                running = false;
            }
            if (ImGui::IsItemHovered()) {
                imguiHelpTooltip(langGetText(STR_SPPICK_LOBBY_TIP));
            }
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button,        ImVec4(0.15f, 0.55f, 0.15f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.65f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive,  ImVec4(0.10f, 0.45f, 0.10f, 1.0f));
            if (ImGui::Button(playLabel, ImVec2(playW, buttonH))) {
                out->play = true;
                result = SP_PICKER_START;
                running = false;
            }
            ImGui::PopStyleColor(3);
        }
        if (WBUI::CancelKeyPressed()) {
            result = SP_PICKER_BACK;
            running = false;
        }
        st.focusPending = false;

        ImGui::End();

        sdl3ImguiView3dSwitchNotice();
        dialogDrawNavOutline();
        keyboardUpdate();
        ImGui::Render();
        SDL_SetRenderDrawColor(renderer, 30, 30, 30, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        sdl3DrawDebugFrameDump(); /* the WINBOLO_DEBUG_UI script; nothing without it */
        SDL_RenderPresent(renderer);
        if (dialogPumpPrefsMovedWindow(window)) {
            s = dialogRebuildForWindow(window);
        }
        dialogFrameCapEnd(frameCapStart);
    }

    /* The viewer goes before the lobby can want it for its recap. The clip's
     * 3D view went with it (lvEmbed3dEnd): it was made with the active skin
     * and never steady, so the game's device keeps its shared pipelines. */
    spClipClose();

    if (result == SP_PICKER_START) {
        out->mode = st.list->modes[st.sel];
        memcpy(out->values, st.values[st.sel], sizeof(out->values));
        SDL_strlcpy(s_lastId, out->mode.id, sizeof(s_lastId));
        const SpModePage *mp = spPageOf(&st);
        if (mp != nullptr) {
            SpScriptSettings *set = &out->settings;

            SDL_strlcpy(set->file, mp->file, sizeof(set->file));
            set->count = mp->numRows;
            for (int i = 0; i < mp->numRows; i++) {
                SDL_strlcpy(set->row[i].id, mp->rows[i].id, sizeof(set->row[i].id));
                set->row[i].value = mp->values[i];
                set->row[i].def   = mp->rows[i].def;
            }
        }
    }
    /* Ticked and left with Back too: the player said not to show it. */
    if (st.dontShow) spPickerSetEnabled(false);

    for (int i = 0; i < SP_MODES_MAX; i++) SDL_free(st.pages[i]);
    SDL_free(st.list);

    dialogDismissKeyboard(window);
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    dialogRestoreLogicalPresentation(renderer, savedLogW, savedLogH, savedLogMode);
#if !BOLO_MOBILE
    SDL_SetWindowResizable(window, true);
#endif
    SDL_FlushEvent(SDL_EVENT_QUIT);
    return result;
}

/* ------------------------------------------------------------------ */
/* The lobby's half                                                    */
/* ------------------------------------------------------------------ */

/* Where the lobby is in carrying out the plan. */
enum SpLobbyStep {
    SP_LOBBY_WAIT = 0,  /* the lobby's first frames: nothing sent yet */
    SP_LOBBY_SCRIPTS,   /* the script list sent, waiting for it to come back */
    SP_LOBBY_SETTINGS,  /* the script's settings sent, waiting for them */
    SP_LOBBY_BOTS,      /* adding bots one at a time */
    SP_LOBBY_START,     /* Play: ready up */
    SP_LOBBY_DONE
};

static struct {
    int    step;
    int    frames;
    int    botsSent;
    int    botsBase;   /* slots filled when the bots step began */
    int    tries;
    Uint64 sentMs;
} s_lobbyRun;

static int spLobbyConnectedSlots(ClientSim *cs) {
    int n = 0;
    for (int i = 0; i < MAX_TANKS; i++) {
        const ClientLobbySlot *lp = clientSimGetLobbySlot(cs, (BYTE)i);
        if (lp != nullptr && lp->connected) n++;
    }
    return n;
}

/* Whether the lobby's script list is the one the plan asked for. */
static bool spLobbyScriptsMatch(ClientSim *cs, const SpLobbyPlan *plan) {
    if (clientSimGetLobbyScriptCount(cs) != plan->scriptCount) return false;
    for (int i = 0; i < plan->scriptCount; i++) {
        const char *f = clientSimGetLobbyScriptFile(cs, i);
        if (f == nullptr || SDL_strcmp(f, plan->scripts[i]) != 0) return false;
    }
    return true;
}

/* Whether the lobby has the settings the plan asks for, sending the ones it
 * has not when send is set. One the server's operator holds is left alone. */
static bool spLobbySettingsMatch(ClientSim *cs, const SpScriptSettings *set,
                                 bool send) {
    bool match = true;

    for (int i = 0; i < set->count; i++) {
        const char *id = set->row[i].id;
        int32_t     v  = 0;

        if (clientSimGetLobbyScriptSettingLocked(cs, set->file, id)) continue;
        /* A setting at the value the script starts with is not reported. */
        if (!clientSimGetLobbyScriptSetting(cs, set->file, id, &v)) {
            v = set->row[i].def;
        }
        if (v == set->row[i].value) continue;
        match = false;
        if (send) {
            clientSimNetSendSetScriptSetting(cs, set->file, id,
                                             set->row[i].value);
        }
    }
    return match;
}

extern "C" void spPickerLobbyFrame(ClientSim *cs) {
    SpLobbyPlan *plan = spLobbyPlan();
    if (!plan->active) {
        s_lobbyRun = {};
        return;
    }
    if (cs == nullptr || !clientSimIsSinglePlayer(cs) || !clientSimIsInLobby(cs)) {
        return;
    }
    const Uint64 now = SDL_GetTicks();
    switch (s_lobbyRun.step) {
        case SP_LOBBY_WAIT:
            /* A few frames for the lobby's slots and script list to arrive,
             * as the debug autostart waits before it readies up. */
            if (++s_lobbyRun.frames >= 10) {
                s_lobbyRun.step = SP_LOBBY_SCRIPTS;
            }
            break;
        case SP_LOBBY_SCRIPTS:
            if (plan->scriptCount == 0 || spLobbyScriptsMatch(cs, plan)) {
                s_lobbyRun.step = SP_LOBBY_SETTINGS;
                s_lobbyRun.sentMs = 0;
                s_lobbyRun.tries = 0;
                break;
            }
            /* Sent again after a second without an answer: the server turns
             * a list down that comes too soon after the last one. */
            if (s_lobbyRun.sentMs == 0 || now - s_lobbyRun.sentMs > 1200) {
                if (s_lobbyRun.tries >= 5) {
                    WB_LOG_WARN(WB_LOG_CAT_GUI,
                                "Single Player picker: the lobby did not take "
                                "the script list; left in the lobby");
                    plan->autoStart = false;
                    s_lobbyRun.step = SP_LOBBY_BOTS;
                    s_lobbyRun.sentMs = 0;
                    break;
                }
                const char *files[SP_SCRIPTS_MAX];
                for (int i = 0; i < plan->scriptCount; i++) files[i] = plan->scripts[i];
                clientSimNetSendSetScriptList(cs, files, plan->scriptCount);
                s_lobbyRun.sentMs = now;
                s_lobbyRun.tries++;
            }
            break;
        case SP_LOBBY_SETTINGS:
            /* Before the bots and Play, because a change to a setting takes
             * back every player's Ready. Sent again as the list is: the
             * server turns down a setting whose script it has not put on
             * the list yet. */
            if (spLobbySettingsMatch(cs, &plan->settings, false)) {
                s_lobbyRun.step = SP_LOBBY_BOTS;
                s_lobbyRun.sentMs = 0;
                break;
            }
            if (s_lobbyRun.sentMs == 0 || now - s_lobbyRun.sentMs > 1200) {
                if (s_lobbyRun.tries >= 5) {
                    WB_LOG_WARN(WB_LOG_CAT_GUI,
                                "Single Player picker: the lobby did not take "
                                "the settings of %s; left in the lobby",
                                plan->settings.file);
                    plan->autoStart = false;
                    s_lobbyRun.step = SP_LOBBY_BOTS;
                    s_lobbyRun.sentMs = 0;
                    break;
                }
                spLobbySettingsMatch(cs, &plan->settings, true);
                s_lobbyRun.sentMs = now;
                s_lobbyRun.tries++;
            }
            break;
        case SP_LOBBY_BOTS: {
            /* One at a time, through the Add Bot button's own call, each
             * after the last has taken its slot. Counted by the slots that
             * fill rather than by the sends, so an add the lobby turned down
             * (Add Bot is off while the CPU speed test runs) is sent again. */
            const int connected = spLobbyConnectedSlots(cs);
            if (s_lobbyRun.sentMs == 0) {
                s_lobbyRun.sentMs = now;
                s_lobbyRun.botsBase = connected;
            }
            /* Never below 0: a player who leaves once the bots have begun
             * to go in takes a slot away. */
            const int added = SDL_max(connected - s_lobbyRun.botsBase, 0);
            if (added >= plan->botCount || s_lobbyRun.botsSent >= SP_BOTS_MAX * 2) {
                if (!lobbyAddBotPending(cs)) s_lobbyRun.step = SP_LOBBY_START;
                break;
            }
            if (now - s_lobbyRun.sentMs > 60000) {
                WB_LOG_WARN(WB_LOG_CAT_GUI,
                            "Single Player picker: %d of %d bots added; left "
                            "in the lobby", added, plan->botCount);
                plan->autoStart = false;
                s_lobbyRun.step = SP_LOBBY_START;
                break;
            }
            if (!lobbyAddBotPending(cs) && lobbyAddBotOffReason(cs) == nullptr) {
                lobbySendAddBotDebounced(cs, -1, plan->botTeams[added]);
                s_lobbyRun.botsSent++;
            }
            break;
        }
        case SP_LOBBY_START:
            if (plan->autoStart) lobbySendReadyToggle(cs, true);
            s_lobbyRun.step = SP_LOBBY_DONE;
            break;
        default:
            break;
    }
    if (s_lobbyRun.step == SP_LOBBY_DONE) {
        spLobbyPlanClear();
        s_lobbyRun = {};
    }
}

extern "C" void spPickerLobbyClosed(void) {
    /* Whatever the picked game still had to do goes with the lobby it was
     * for, so a later lobby does not carry it out. */
    spLobbyPlanClear();
    s_lobbyRun = {};
}
