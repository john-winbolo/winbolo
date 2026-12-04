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
 * Name:          imgui_autoq.cpp
 * Purpose:       See imgui_autoq.h.
 *********************************************************/

#include "imgui_autoq.h"

#include <SDL3/SDL.h>
#include "imgui.h"
#include "imgui_dialog_utils.h"
#include "imgui_bench3d.h"
#include "imgui_settings_rows.h"
#include "../sdl3draw.h"
#include "../auto_quality.h"
#include "../bench3d.h"
#include "../bench3d_run.h"
#include "../map_preview_3d.h"
#include "../view3d_detail.h"
#include "../scene3d/scene3d_view.h"  /* SCENE3D_VIEW_QUALITY_* */
#include "../../lang.h"

extern "C" void gameFrontSaveCurrentPrefs(void);
extern "C" int prefsFlush(void);

/* The check's answers go to the file there and then, not at the game's end:
   an offer turned down must stay turned down if the game then stops without
   closing. */
static void savePrefsNow(void) {
    gameFrontSaveCurrentPrefs();
    prefsFlush();
}
/* Whether the player may pause this game themselves, and the in-game
   Settings panel opened on its 3D tab (sdl3imgui.cpp). */
extern "C" bool sdl3ImguiUserPauseAllowed(struct ClientSim *cs);
extern "C" void sdl3ImguiOpenSettings3dTab(void);

/* How long the 3D view has to have been showing, with nothing else up,
   before the offer is made: the game's own first pictures come first. */
#define AUTOQ_OFFER_AFTER_MS 1500

#define AUTOQ_OFFER_ID  "###autoqOffer"
#define AUTOQ_RESULT_ID "###autoqResult"
#define AUTOQ_CUSTOM_ID "###autoqCustom"

static const langid kLevelNames[AUTO_QUALITY_LEVELS] = {
    STR_BENCH3D_Q_LOW, STR_BENCH3D_Q_MEDIUM, STR_BENCH3D_Q_HIGH,
    STR_BENCH3D_Q_ULTRA,
};

static struct {
    /* A check under way. */
    bool             active;
    bool             inGame;      /* started in a game: the game's loop
                                     hands it the frames */
    bool             fromOffer;   /* started from the first-time offer */
    bool             runStarted;  /* the level's run could be started */
    AutoQualityCheck check;
    int              level;       /* the level being measured; -1 none yet */
    int              width, height;
    /* The line saying what the last check of this session came to. */
    char             line[512];
    bool             haveLine;
    /* The game's boxes. */
    bool             offerUp, offerFocus;
    bool             resultUp, resultFocus;
    Uint64           boxSince;    /* when the box now up came up */
    Uint64           dueSince;    /* since when the offer has been due; 0 */
} s_q;

/* A check for machines with nobody at them. WINBOLO_DEBUG_AUTOQ answers the
   game's boxes by itself, each three seconds after it comes up: its first
   letter the offer ("r" Run the check, "n" Not now), its second the box
   saying what was chosen ("s" 3D settings, "o" OK), its third the button on
   the 3D tab ("b" presses it once), its fourth the box asked over Custom
   ("r" Run the check, "c" Cancel). A "-" is no answer. True once box (0 the
   offer, 1 the outcome, 2 the button, 3 Custom's box) has been up that long
   and the letter is its. */
static bool debugAnswers(int box, char letter, Uint64 upSince) {
    static const char *text = nullptr;
    static bool read = false;
    if (!read) {
        read = true;
        text = SDL_getenv("WINBOLO_DEBUG_AUTOQ");
    }
    if (text == nullptr || (int)SDL_strlen(text) <= box) return false;
    return text[box] == letter && SDL_GetTicks() - upSince >= 3000;
}

static const char *levelName(int level) {
    if (level < 0 || level >= AUTO_QUALITY_LEVELS) return "?";
    return langGetText(kLevelNames[level]);
}

/* The display's refresh rate, 0 when it is not known. */
static int displayRefreshHz(SDL_Renderer *renderer) {
    SDL_Window *window = renderer != nullptr ? SDL_GetRenderWindow(renderer)
                                             : nullptr;
    if (window == nullptr) return 0;
    const SDL_DisplayMode *mode =
        SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
    if (mode == nullptr || mode->refresh_rate < 1.0f) return 0;
    return (int)(mode->refresh_rate + 0.5f);
}

static bool canMeasure(void) {
    return sdl3DrawScene3dWhyNot() == SDL3DRAW_SCENE3D_OK &&
           mapPreview3dCanDraw();
}

/* A quality never chosen becomes a chosen one, as it stands: the offer is
   not made again. */
static void markChosen(void) {
    View3dQuality q;
    gameFrontView3dQualityGet(&q);
    if (q.chosen) return;
    q.chosen = true;
    gameFrontView3dQualityPut(&q);
    savePrefsNow();
}

static bool startLevel(int level) {
    static Bench3dRunTexts texts;
    texts.stopped   = langGetText(STR_BENCH3D_ERR_STOPPED);
    texts.noSkin    = langGetText(STR_BENCH3D_ERR_SKIN);
    texts.noMap     = langGetText(STR_BENCH3D_ERR_MAP);
    texts.noView    = langGetText(STR_BENCH3D_ERR_VIEW);
    texts.notReady  = langGetText(STR_BENCH3D_ERR_NOT_READY);
    texts.noPicture = langGetText(STR_BENCH3D_ERR_NO_PICTURE);
    return bench3dRunCheckStart(sdl3DrawGetRenderer(), s_q.width, s_q.height,
                                SCENE3D_VIEW_QUALITY_LOW + level,
                                levelName(level), &texts);
}

typedef enum { AUTOQ_END_DONE, AUTOQ_END_STOPPED } AutoqEnd;

/* The check ends: its outcome is applied and said, or it was stopped and
   nothing changes. */
static void finish(AutoqEnd how) {
    AutoQualityOutcome out;
    SDL_zero(out);
    if (how == AUTOQ_END_DONE) autoQualityOutcomeOf(&s_q.check, &out);
    MessageArgs args;
    SDL_zero(args);
    if (how == AUTOQ_END_STOPPED) {
        SDL_strlcpy(s_q.line, langGetText(STR_AUTOQ_STOPPED), sizeof(s_q.line));
    } else if (!out.ok) {
        SDL_strlcpy(s_q.line, langGetText(STR_AUTOQ_FAILED), sizeof(s_q.line));
    } else {
        View3dQuality q;
        gameFrontView3dQualityGet(&q);
        view3dQualityPick(&q, out.level);
        gameFrontView3dQualityPut(&q);
        gameFrontView3dCheck.have = true;
        gameFrontView3dCheck.level = out.level;
        gameFrontView3dCheck.fps = out.fps;
        gameFrontView3dCheck.width = s_q.width;
        gameFrontView3dCheck.height = s_q.height;
        gameFrontView3dCheck.refreshHz = s_q.check.refreshHz;
        gameFrontView3dCheck.holds = out.holds;
        gameFrontView3dCheck.paced = out.paced;
        savePrefsNow();
        SDL_strlcpy(args.string1, levelName(out.level), sizeof(args.string1));
        args.number = out.fps;
        args.number2 = out.wantedFps;
        langid id = !out.holds ? STR_AUTOQ_SET_UNDER
                               : out.paced ? STR_AUTOQ_SET_PACED
                                           : STR_AUTOQ_SET;
        SDL_strlcpy(s_q.line, langGetTextFmt(id, &args), sizeof(s_q.line));
    }
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "3D quality check: %s",
                s_q.line);
    /* Stopped or failed, the offer has still been answered. */
    if (s_q.fromOffer) markChosen();
    s_q.haveLine = true;
    s_q.active = false;
    s_q.level = -1;
    /* The rows are the check's own, not a benchmark's to show. */
    bench3dRunClearResults();
    if (s_q.inGame) {
        /* No dialog's closing gives the runs' 3D view up here. */
        bench3dRunRelease();
        if (s_q.fromOffer) {
            s_q.resultUp = true;
            s_q.resultFocus = true;
            s_q.boxSince = SDL_GetTicks();
        }
    }
}

static void autoqStart(bool inGame, bool fromOffer) {
    if (s_q.active || bench3dRunActive()) return;
    SDL_Renderer *renderer = sdl3DrawGetRenderer();
    s_q.width = s_q.height = 0;
    if (renderer == nullptr ||
        !SDL_GetCurrentRenderOutputSize(renderer, &s_q.width, &s_q.height) ||
        s_q.width < 1 || s_q.height < 1) {
        s_q.width = 1024;
        s_q.height = 768;
    }
    autoQualityBegin(&s_q.check, displayRefreshHz(renderer));
    s_q.active = true;
    s_q.inGame = inGame;
    s_q.fromOffer = fromOffer;
    s_q.level = -1;
    s_q.runStarted = false;
    s_q.haveLine = false;
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "3D quality check: %dx%d, display %d Hz, wanted %d fps "
                "(%.1f with the spare)",
                s_q.width, s_q.height, s_q.check.refreshHz,
                s_q.check.wantedFps,
                (double)((float)s_q.check.wantedFps * AUTO_QUALITY_SPARE));
    imguiAutoQualityAdvance();
}

extern "C" bool imguiAutoQualityActive(void) {
    return s_q.active;
}

extern "C" bool imguiAutoQualityAdvance(void) {
    if (!s_q.active) return false;
    for (;;) {
        if (bench3dRunActive()) return true;
        if (s_q.level >= 0) {
            /* The level's run has ended, or could not be started. */
            AutoQualityReading r;
            SDL_zero(r);
            if (s_q.runStarted) {
                if (bench3dRunWasStopped()) {
                    finish(AUTOQ_END_STOPPED);
                    return false;
                }
                Bench3dCheckReading got;
                if (bench3dRunCheckReading(&got)) {
                    r.ok = got.ok;
                    r.frames = got.frames;
                    r.avgFps = got.avgFps;
                    r.medianMs = got.medianMs;
                    r.slowMs = got.slowMs;
                    r.waitMs = got.waitMs;
                    r.vsyncOn = got.vsyncOn;
                }
            }
            autoQualityGive(&s_q.check, s_q.level, &r);
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "3D quality check: %s: %s, %d frames, avg %.1f fps, "
                        "median %.2f ms, 19 in 20 under %.2f ms, wait %.2f "
                        "ms%s%s: %s",
                        levelName(s_q.level), r.ok ? "measured" : "no figures",
                        r.frames, (double)r.avgFps, (double)r.medianMs,
                        (double)r.slowMs, (double)r.waitMs,
                        r.vsyncOn ? ", VSync stayed on" : "",
                        s_q.check.paced[s_q.level] ? ", paced by the display"
                                                   : "",
                        s_q.check.holds[s_q.level] ? "holds" : "does not hold");
        }
        int next = autoQualityNext(&s_q.check);
        if (next < 0) {
            finish(AUTOQ_END_DONE);
            return false;
        }
        s_q.level = next;
        s_q.runStarted = startLevel(next);
    }
}

extern "C" const char *imguiAutoQualityRunLine(const char *level,
                                              const char *left) {
    MessageArgs args;
    SDL_zero(args);
    SDL_strlcpy(args.string1, level != nullptr ? level : "", sizeof(args.string1));
    SDL_strlcpy(args.string2, left != nullptr ? left : "", sizeof(args.string2));
    return langGetTextFmt(STR_AUTOQ_RUN_LINE, &args);
}

/* A tooltip wrapped to a readable width, shown over a disabled button
   too. */
static void autoqTooltip(const char *text) {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip |
                              ImGuiHoveredFlags_AllowWhenDisabled)) {
        return;
    }
    if (ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

/* A small box in the middle of the window, as wide as a short paragraph. */
static bool beginBox(const char *title, const char *id) {
    char name[160];
    SDL_snprintf(name, sizeof(name), "%s%s", title, id);
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f,
                                   vp->Pos.y + vp->Size.y * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    return ImGui::BeginPopupModal(name, nullptr,
                                  ImGuiWindowFlags_NoResize |
                                  ImGuiWindowFlags_AlwaysAutoResize |
                                  ImGuiWindowFlags_NoSavedSettings);
}

static void boxText(const char *text) {
    float wrap = SDL_min(ImGui::GetFontSize() * 24.0f,
                         ImGui::GetMainViewport()->Size.x * 0.8f);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
}

static bool boxCancelPressed(void) {
    return ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
           ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
}

extern "C" void imguiAutoQualityButton(SettingsRenderCtx *ctx) {
    bool inGame = ctx != nullptr && ctx->inGame;
    const char *why = nullptr;
    if (!canMeasure()) {
        why = langGetText(STR_AUTOQ_WHY_NO_3D);
    } else if (inGame && !sdl3ImguiUserPauseAllowed(ctx->cs)) {
        why = langGetText(STR_AUTOQ_WHY_NETWORK);
    }
    View3dQuality q;
    gameFrontView3dQualityGet(&q);
    ImGui::SameLine();
    ImGui::BeginDisabled(why != nullptr);
    char label[96];
    SDL_snprintf(label, sizeof(label), "%s##autoqChoose",
                 langGetText(STR_AUTOQ_BUTTON));
    char customTitle[160];
    SDL_snprintf(customTitle, sizeof(customTitle), "%s" AUTOQ_CUSTOM_ID,
                 langGetText(STR_AUTOQ_CUSTOM_TITLE));
    static Uint64 buttonSince = 0, customSince = 0;
    static bool buttonPressed = false;
    if (buttonSince == 0) buttonSince = SDL_GetTicks();
    bool debugPress = why == nullptr && !buttonPressed &&
                      debugAnswers(2, 'b', buttonSince);
    if (debugPress) buttonPressed = true;
    if (ImGui::Button(label) || debugPress) {
        if (q.choice == VIEW3D_QUALITY_CUSTOM) {
            /* It would put a level in place of the player's own values:
               asked first, with a way out. */
            ImGui::OpenPopup(customTitle);
        } else {
            autoqStart(inGame, false);
        }
    }
    ImGui::EndDisabled();
    imguiHandOnHover();
    autoqTooltip(why != nullptr ? why : langGetText(STR_AUTOQ_BUTTON_TIP));

    if (beginBox(langGetText(STR_AUTOQ_CUSTOM_TITLE), AUTOQ_CUSTOM_ID)) {
        if (ImGui::IsWindowAppearing()) customSince = SDL_GetTicks();
        boxText(langGetText(STR_AUTOQ_CUSTOM_WARN));
        ImGui::Spacing();
        if (ImGui::Button(langGetText(STR_AUTOQ_RUN),
                          ImVec2(dialogFontW(150.0f), 0)) ||
            debugAnswers(3, 'r', customSince)) {
            ImGui::CloseCurrentPopup();
            autoqStart(inGame, false);
        }
        imguiHandOnHover();
        ImGui::SameLine();
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        if (ImGui::Button(langGetText(STR_CANCEL),
                          ImVec2(dialogFontW(110.0f), 0)) ||
            boxCancelPressed() || debugAnswers(3, 'c', customSince)) {
            ImGui::CloseCurrentPopup();
        }
        imguiHandOnHover();
        ImGui::EndPopup();
    }
}

static const char *lastText(langid id) {
    MessageArgs args;
    SDL_zero(args);
    SDL_strlcpy(args.string1, levelName(gameFrontView3dCheck.level),
                sizeof(args.string1));
    args.number = gameFrontView3dCheck.fps;
    args.number2 = gameFrontView3dCheck.width;
    args.number3 = gameFrontView3dCheck.height;
    return langGetTextFmt(id, &args);
}

/* Where a line about the check wraps. Inside the Settings rows it sits
   under the quality's picker in the control column; elsewhere it runs the
   window's width. */
static float autoqLineWrap() {
    if (!settingsRowsActive()) return 0.0f;
    SettingsRows &r = settingsRowsState();
    ImGui::SetCursorPosX(r.valueX);
    return r.stacked ? 0.0f : r.valueX + r.valueW;
}

extern "C" void imguiAutoQualityLastLine(void) {
    if (!gameFrontView3dCheck.have) return;
    ImGui::PushTextWrapPos(autoqLineWrap());
    ImGui::TextDisabled("%s", lastText(STR_AUTOQ_LAST));
    ImGui::PopTextWrapPos();
}

extern "C" bool imguiAutoQualityLastText(char *out, size_t cap) {
    if (out == nullptr || cap == 0) return false;
    out[0] = '\0';
    if (!gameFrontView3dCheck.have) return false;
    SDL_strlcpy(out, lastText(STR_AUTOQ_SYSINFO_VALUE), cap);
    return true;
}

extern "C" void imguiAutoQualityLine(SettingsRenderCtx *ctx) {
    (void)ctx;
    if (s_q.haveLine) {
        /* What the check of this session came to. */
        ImGui::PushTextWrapPos(autoqLineWrap());
        ImGui::TextUnformatted(s_q.line);
        ImGui::PopTextWrapPos();
        return;
    }
    imguiAutoQualityLastLine();
}

extern "C" bool imguiAutoQualityHoldsGame(void) {
    return s_q.offerUp || s_q.resultUp || (s_q.active && s_q.inGame);
}

extern "C" void imguiAutoQualityGameFrame(struct ClientSim *cs,
                                          bool view3dShowing, bool canPause,
                                          bool otherBoxUp) {
    (void)cs;
    char offerTitle[160], resultTitle[160];
    SDL_snprintf(offerTitle, sizeof(offerTitle), "%s" AUTOQ_OFFER_ID,
                 langGetText(STR_AUTOQ_PROMPT_TITLE));
    SDL_snprintf(resultTitle, sizeof(resultTitle), "%s" AUTOQ_RESULT_ID,
                 langGetText(STR_AUTOQ_PROMPT_TITLE));

    if (!s_q.active && !s_q.offerUp && !s_q.resultUp) {
        View3dQuality q;
        gameFrontView3dQualityGet(&q);
        AutoQualityOfferWhen when;
        SDL_zero(when);
        when.qualityChosen = q.chosen;
        when.view3dShowing = view3dShowing;
        when.canPause = canPause;
        when.otherBoxUp = otherBoxUp;
        if (!when.qualityChosen) {
            /* Asked only of a player who has never chosen. */
            when.canMeasure = canMeasure();
            const char *forced = SDL_getenv("WINBOLO_SCENE3D_QUALITY");
            when.qualityForced = forced != nullptr && forced[0] != '\0';
        }
        if (autoQualityOfferNow(&when) != AUTO_QUALITY_OFFER_NOW) {
            s_q.dueSince = 0;
        } else {
            Uint64 now = SDL_GetTicks();
            if (s_q.dueSince == 0) s_q.dueSince = now;
            if (now - s_q.dueSince >= AUTOQ_OFFER_AFTER_MS) {
                s_q.dueSince = 0;
                s_q.offerUp = true;
                s_q.offerFocus = true;
                s_q.boxSince = now;
                ImGui::OpenPopup(offerTitle);
            }
        }
    }

    if (s_q.offerUp) {
        bool run = false, notNow = false;
        if (beginBox(langGetText(STR_AUTOQ_PROMPT_TITLE), AUTOQ_OFFER_ID)) {
            boxText(langGetText(STR_AUTOQ_PROMPT));
            ImGui::Spacing();
            MessageArgs args;
            SDL_zero(args);
            View3dQuality q;
            gameFrontView3dQualityGet(&q);
            SDL_strlcpy(args.string1, levelName(q.choice), sizeof(args.string1));
            ImGui::PushStyleColor(ImGuiCol_Text,
                                  ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            boxText(langGetTextFmt(STR_AUTOQ_PROMPT_LATER, &args));
            ImGui::PopStyleColor();
            ImGui::Spacing();
            if (s_q.offerFocus) {
                ImGui::SetKeyboardFocusHere();
                s_q.offerFocus = false;
            }
            run = ImGui::Button(langGetText(STR_AUTOQ_RUN),
                                ImVec2(dialogFontW(150.0f), 0));
            imguiHandOnHover();
            ImGui::SameLine();
            notNow = ImGui::Button(langGetText(STR_AUTOQ_NOT_NOW),
                                   ImVec2(dialogFontW(110.0f), 0)) ||
                     boxCancelPressed();
            imguiHandOnHover();
            run = run || debugAnswers(0, 'r', s_q.boxSince);
            notNow = notNow || debugAnswers(0, 'n', s_q.boxSince);
            if (run || notNow) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        } else {
            /* Closed some other way: as Not now. */
            notNow = true;
        }
        if (run) {
            s_q.offerUp = false;
            autoqStart(true, true);
        } else if (notNow) {
            s_q.offerUp = false;
            markChosen();
        }
    }

    if (s_q.resultUp) {
        if (s_q.resultFocus && !ImGui::IsPopupOpen(resultTitle)) {
            ImGui::OpenPopup(resultTitle);
        }
        bool close = false, settings = false;
        if (beginBox(langGetText(STR_AUTOQ_PROMPT_TITLE), AUTOQ_RESULT_ID)) {
            boxText(s_q.line);
            ImGui::Spacing();
            if (s_q.resultFocus) {
                ImGui::SetKeyboardFocusHere();
                s_q.resultFocus = false;
            }
            close = ImGui::Button(langGetText(STR_OK),
                                  ImVec2(dialogFontW(110.0f), 0)) ||
                    boxCancelPressed();
            imguiHandOnHover();
            ImGui::SameLine();
            settings = ImGui::Button(langGetText(STR_AUTOQ_OPEN_SETTINGS),
                                     ImVec2(dialogFontW(150.0f), 0));
            imguiHandOnHover();
            close = close || debugAnswers(1, 'o', s_q.boxSince);
            settings = settings || debugAnswers(1, 's', s_q.boxSince);
            if (close || settings) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        } else if (!s_q.resultFocus) {
            close = true;
        }
        if (close || settings) s_q.resultUp = false;
        if (settings) sdl3ImguiOpenSettings3dTab();
    }
}

extern "C" bool imguiAutoQualityGameShell(SDL_Window *window,
                                          SDL_Renderer *renderer) {
    if (!s_q.active || !s_q.inGame || window == nullptr || renderer == nullptr) {
        return false;
    }
    /* Moves the check on; false once it has ended. */
    if (!imguiBench3dRunning()) return false;
    /* The runs' frame is laid out in the window's own points, as the
       dialogs' frames are; the game's presentation is put back after it. */
    int w = 0, h = 0;
    SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
    dialogSaveLogicalPresentation(renderer, &w, &h, &mode);
    bool close = false, quitApp = false;
    imguiBench3dShellFrame(window, renderer, &close, &quitApp);
    dialogRestoreLogicalPresentation(renderer, w, h, mode);
    if (close) {
        /* The window's close or a quit stopped the runs: handed on to the
           game, which decides what a quit does. */
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&ev);
    }
    return true;
}

extern "C" void imguiAutoQualityCancel(void) {
    if (!s_q.active) return;
    bench3dRunStop();
    finish(AUTOQ_END_STOPPED);
}

extern "C" void imguiAutoQualityGameClosed(void) {
    if (s_q.inGame) imguiAutoQualityCancel();
    s_q.offerUp = false;
    s_q.resultUp = false;
    s_q.dueSince = 0;
}
