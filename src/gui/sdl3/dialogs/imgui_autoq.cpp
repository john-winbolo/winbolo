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
#include "../frame_limit.h"  /* frameLimitWindowRefreshHz, framePacingRefreshKnown */
#include "../map_preview_3d.h"
#include "../view3d_detail.h"
#include "../scene3d/scene3d_view.h"  /* SCENE3D_VIEW_QUALITY_* */
#include "../../lang.h"
#include "../../../common/debug_switches.h"

extern "C" void gameFrontSaveCurrentPrefs(void);
extern "C" int prefsFlush(void);

/* The check's answers go to the file there and then, not at the game's end:
   an offer turned down must stay turned down if the game then stops without
   closing. */
static void savePrefsNow(void) {
    gameFrontSaveCurrentPrefs();
    prefsFlush();
}
/* Whether the player may pause this game themselves (sdl3imgui.cpp). */
extern "C" bool sdl3ImguiUserPauseAllowed(struct ClientSim *cs);
/* The Frame rate setting, a FrameLimit (winbolo.c). */
extern "C" int frameRate;

/* How long the 3D view has to have been showing, with nothing else up,
   before the offer is made: the game's own first pictures come first. */
#define AUTOQ_OFFER_AFTER_MS 1500

#define AUTOQ_ASK_ID    "###autoqAsk"
#define AUTOQ_RESULT_ID "###autoqResult"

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
    /* What Put it back restores: the quality and the last check as they
       were when the check started. */
    AutoQualityUndo  undo;
    /* The question asked before every check. In a game the game's frame
       draws it, over everything; on the menu the 3D tab's button does. */
    bool             askUp, askFocus;
    bool             askInGame;   /* asked in a single player game */
    bool             askFirstTime;   /* the first-time offer */
    int              askAnswer;   /* 0 none yet, 1 Yes, 2 No: acted on in
                                     the next frame */
    /* The box saying what the check came to, drawn where the question
       was. */
    bool             resultUp, resultFocus;
    bool             resultInGame;
    int              resultAnswer;   /* 0 none yet, 1 OK, 2 Put it back */
    AutoQualityEnd   end;
    int              shownLevel;  /* the level set, for END_SET */
    int              shownFps;    /* the rate it ran at, for END_SET */
    int              keptChoice;  /* the quality kept, for the others */
    Uint64           boxSince;    /* when the box now up came up */
    Uint64           dueSince;    /* since when the offer has been due; 0 */
} s_q;

/* A check for machines with nobody at them. WINBOLO_DEBUG_AUTOQ answers the
   check's boxes by itself, each three seconds after it comes up: its first
   letter the question asked before a check, the first-time offer's or
   Choose for me's ("r" Yes, choose for me, "n" No), its second the box
   saying what the check came to ("o" OK, "p" Put it back), its third the
   button on the 3D tab ("b" presses it once). A "-" is no answer. True once
   box (0 the question, 1 the outcome, 2 the button) has been up that long
   and the letter is its. */
static bool debugAnswers(int box, char letter, Uint64 upSince) {
    static const char *text = nullptr;
    static bool read = false;
    if (!read) {
        read = true;
        text = debugSwitchGet("WINBOLO_DEBUG_AUTOQ");
    }
    if (text == nullptr || (int)SDL_strlen(text) <= box) return false;
    return text[box] == letter && SDL_GetTicks() - upSince >= 3000;
}

static const char *levelName(int level) {
    if (level < 0 || level >= AUTO_QUALITY_LEVELS) return "?";
    return langGetText(kLevelNames[level]);
}

/* A choice's name, Custom included. */
static const char *choiceName(int choice) {
    if (choice == VIEW3D_QUALITY_CUSTOM) return langGetText(STR_DLG3D_Q_CUSTOM);
    return levelName(choice);
}

/* The display's refresh rate, 0 when it is not known
   (framePacingRefreshKnown). */
static int displayRefreshHz(SDL_Renderer *renderer) {
    SDL_Window *window = renderer != nullptr ? SDL_GetRenderWindow(renderer)
                                             : nullptr;
    double hz = frameLimitWindowRefreshHz(window);
    if (!framePacingRefreshKnown(hz)) return 0;
    return (int)(hz + 0.5);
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
    /* Always the recorded game, as the question says, whatever the
       Benchmark window last played; the fixed scene only stands in when the
       recording cannot be played. The window's own choice is put back. */
    int asked = bench3dRunAskedSource();
    bench3dRunSetSource(BENCH3D_SOURCE_RECORDING);
    bool started = bench3dRunCheckStart(sdl3DrawGetRenderer(), s_q.width,
                                        s_q.height,
                                        SCENE3D_VIEW_QUALITY_LOW + level,
                                        levelName(level), &texts);
    bench3dRunSetSource(asked);
    return started;
}

/* The check ends: its outcome is applied, or it was stopped or could not
   run and nothing changes. Either way the box saying so comes up where the
   question was asked. */
static void finish(bool stopped) {
    AutoQualityOutcome out;
    SDL_zero(out);
    if (!stopped) autoQualityOutcomeOf(&s_q.check, &out);
    s_q.end = autoQualityEndOf(stopped, &out);
    if (s_q.end == AUTO_QUALITY_END_SET) {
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
        s_q.shownLevel = out.level;
        s_q.shownFps = out.wholeFps;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "3D quality check: set to %s, %d fps (%d wanted)%s%s",
                    levelName(out.level), out.wholeFps, out.wantedFps,
                    out.holds ? "" : ", the lowest, not held",
                    out.paced ? ", paced by the display" : "");
    } else {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "3D quality check: %s",
                    stopped ? "stopped" : "could not be run");
    }
    /* Stopped or failed, the offer has still been answered. */
    if (s_q.fromOffer) markChosen();
    View3dQuality now;
    gameFrontView3dQualityGet(&now);
    s_q.keptChoice = now.choice;
    s_q.active = false;
    s_q.level = -1;
    /* The rows are the check's own, not a benchmark's to show. */
    bench3dRunClearResults();
    if (s_q.inGame) {
        /* No dialog's closing gives the runs' 3D view up here. */
        bench3dRunRelease();
    }
    s_q.resultUp = true;
    s_q.resultFocus = true;
    s_q.resultInGame = s_q.inGame;
    s_q.resultAnswer = 0;
    s_q.boxSince = SDL_GetTicks();
}

/* Put it back: the quality and the last check as they were before the
   check, written to the preferences at once. */
static void putBack(void) {
    View3dQuality q;
    gameFrontView3dQualityGet(&q);
    autoQualityUndoApply(&s_q.undo, &q, &gameFrontView3dCheck);
    gameFrontView3dQualityPut(&q);
    savePrefsNow();
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "3D quality check: put back to %s", choiceName(q.choice));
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
    int refreshHz = displayRefreshHz(renderer);
    autoQualityBegin(&s_q.check, refreshHz);
    /* The rate aimed at follows the Frame rate setting. */
    s_q.check.wantedFps = autoQualityWantedFpsFor(refreshHz, frameRate);
    View3dQuality q;
    gameFrontView3dQualityGet(&q);
    autoQualityUndoKeep(&s_q.undo, &q, &gameFrontView3dCheck);
    s_q.active = true;
    s_q.inGame = inGame;
    s_q.fromOffer = fromOffer;
    s_q.level = -1;
    s_q.runStarted = false;
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "3D quality check: %dx%d, display %d Hz, Frame rate choice "
                "%d, wanted %d fps (%.1f with the spare)",
                s_q.width, s_q.height, s_q.check.refreshHz, frameRate,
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
                    finish(true);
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
            finish(false);
            return false;
        }
        s_q.level = next;
        s_q.runStarted = startLevel(next);
    }
}

extern "C" void imguiAutoQualityRunLines(void) {
    ImGui::TextUnformatted(langGetText(STR_AUTOQ_RUN_LINE));
    MessageArgs args;
    SDL_zero(args);
    args.number = s_q.check.runs + 1;
    args.number2 = autoQualityRunsMost(&s_q.check);
    if (args.number2 < args.number) args.number2 = args.number;
    ImGui::TextDisabled("%s", langGetTextFmt(STR_AUTOQ_RUN_COUNT, &args));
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
    char name[192];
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

/* The width a box's text wraps at: a short paragraph, or less of a narrow
   window. */
static float boxWrapWidth(void) {
    return SDL_min(ImGui::GetFontSize() * 24.0f,
                   ImGui::GetMainViewport()->Size.x * 0.8f);
}

static void boxText(const char *text) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + boxWrapWidth());
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
}

/* A box's quiet line, dimmed. */
static void boxQuietText(const char *text) {
    ImGui::PushStyleColor(ImGuiCol_Text,
                          ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    boxText(text);
    ImGui::PopStyleColor();
}

static bool boxCancelPressed(void) {
    return ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
           ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
}

/* A box's button: at least minAt18 wide (at the 18 px font), wider for a
   longer label. */
static float buttonWidth(const char *label, float minAt18) {
    float text = ImGui::CalcTextSize(label, nullptr, true).x +
                 ImGui::GetStyle().FramePadding.x * 2.0f;
    return SDL_max(dialogFontW(minAt18), text);
}

/* The second of a box's two buttons: beside the first, or under it when the
   two together are wider than the box's text. */
static void besideOrUnder(float firstW, float secondW) {
    float both = firstW + ImGui::GetStyle().ItemSpacing.x + secondW;
    if (both <= boxWrapWidth()) ImGui::SameLine();
}

/* The question asked before every check. Yes starts the check, No (Escape
   and a controller's B too) leaves everything as it is; the first-time
   offer is answered either way. */
static void drawAsk(void) {
    char title[160];
    SDL_snprintf(title, sizeof(title), "%s" AUTOQ_ASK_ID,
                 langGetText(STR_AUTOQ_PROMPT_TITLE));
    if (s_q.askFocus && !ImGui::IsPopupOpen(title)) {
        ImGui::OpenPopup(title);
        s_q.boxSince = SDL_GetTicks();
    }
    View3dQuality q;
    gameFrontView3dQualityGet(&q);
    AutoQualityAsk ask;
    autoQualityAskOf(s_q.askInGame, s_q.askFirstTime, q.choice, &ask);
    bool yes = false, no = false;
    if (beginBox(langGetText(STR_AUTOQ_PROMPT_TITLE), AUTOQ_ASK_ID)) {
        boxText(langGetText(STR_AUTOQ_PROMPT));
        if (ask.pauseLine) {
            ImGui::Spacing();
            boxText(langGetText(STR_AUTOQ_PAUSE_LINE));
        }
        ImGui::Spacing();
        MessageArgs tab;
        SDL_zero(tab);
        SDL_strlcpy(tab.string1, langGetText(STR_DLGSETTINGS_TAB_3D),
                    sizeof(tab.string1));
        boxText(langGetTextFmt(STR_AUTOQ_CHANGE_LINE, &tab));
        if (ask.customLine) {
            ImGui::Spacing();
            boxText(langGetText(STR_AUTOQ_CUSTOM_WARN));
        }
        ImGui::Spacing();
        ImGui::Spacing();
        char noLabel[160];
        MessageArgs keep;
        SDL_zero(keep);
        SDL_strlcpy(keep.string1, choiceName(ask.keepChoice),
                    sizeof(keep.string1));
        SDL_strlcpy(noLabel, langGetTextFmt(STR_AUTOQ_NOT_NOW, &keep),
                    sizeof(noLabel));
        const char *yesLabel = langGetText(STR_AUTOQ_RUN);
        float yesW = buttonWidth(yesLabel, 150.0f);
        float noW = buttonWidth(noLabel, 110.0f);
        /* Yes has the focus, except over Custom, where the check would put
           a level in place of the player's own values: there No has it. */
        bool focusNo = ask.customLine;
        if (s_q.askFocus && !focusNo) ImGui::SetKeyboardFocusHere();
        yes = ImGui::Button(yesLabel, ImVec2(yesW, 0));
        imguiHandOnHover();
        besideOrUnder(yesW, noW);
        if (s_q.askFocus && focusNo) ImGui::SetKeyboardFocusHere();
        s_q.askFocus = false;
        no = ImGui::Button(noLabel, ImVec2(noW, 0)) || boxCancelPressed();
        imguiHandOnHover();
        if (ask.onceLine) {
            ImGui::Spacing();
            boxQuietText(langGetText(STR_AUTOQ_PROMPT_LATER));
        }
        yes = yes || debugAnswers(0, 'r', s_q.boxSince);
        no = no || debugAnswers(0, 'n', s_q.boxSince);
        /* An answer is acted on, and the box closed, in the frame after it
           is given: the Escape or Enter that gave it is then no longer new,
           so the Settings window's own Close row under the box does not
           take it as well. */
        if (s_q.askAnswer != 0) {
            yes = s_q.askAnswer == 1;
            no = !yes;
            s_q.askAnswer = 0;
            ImGui::CloseCurrentPopup();
        } else {
            if (yes) s_q.askAnswer = 1;
            else if (no) s_q.askAnswer = 2;
            yes = no = false;
        }
        ImGui::EndPopup();
    } else if (!s_q.askFocus) {
        /* Closed some other way: as No. */
        no = true;
        s_q.askAnswer = 0;
    }
    if (yes || no) s_q.askUp = false;
    if (yes) {
        autoqStart(s_q.askInGame, s_q.askFirstTime);
    } else if (no && s_q.askFirstTime) {
        markChosen();
    }
}

/* The box saying what the check came to. OK (Escape and B too) closes it;
   after a level was set, Put it back restores what was there before. */
static void drawResult(void) {
    char title[160];
    MessageArgs args;
    SDL_zero(args);
    if (s_q.end == AUTO_QUALITY_END_SET) {
        SDL_strlcpy(args.string1, levelName(s_q.shownLevel),
                    sizeof(args.string1));
        args.number = s_q.shownFps;
        SDL_strlcpy(title, langGetTextFmt(STR_AUTOQ_SET_TITLE, &args),
                    sizeof(title));
    } else {
        SDL_strlcpy(args.string1, choiceName(s_q.keptChoice),
                    sizeof(args.string1));
        SDL_strlcpy(title, langGetText(STR_AUTOQ_UNCHANGED_TITLE),
                    sizeof(title));
    }
    char id[192];
    SDL_snprintf(id, sizeof(id), "%s" AUTOQ_RESULT_ID, title);
    if (s_q.resultFocus && !ImGui::IsPopupOpen(id)) {
        ImGui::OpenPopup(id);
    }
    bool ok = false, back = false;
    if (beginBox(title, AUTOQ_RESULT_ID)) {
        langid body = s_q.end == AUTO_QUALITY_END_SET     ? STR_AUTOQ_SET
                      : s_q.end == AUTO_QUALITY_END_STOPPED ? STR_AUTOQ_STOPPED
                                                            : STR_AUTOQ_FAILED;
        boxText(langGetTextFmt(body, &args));
        ImGui::Spacing();
        ImGui::Spacing();
        const char *okLabel = langGetText(STR_OK);
        float okW = buttonWidth(okLabel, 110.0f);
        if (s_q.resultFocus) {
            ImGui::SetKeyboardFocusHere();
            s_q.resultFocus = false;
        }
        ok = ImGui::Button(okLabel, ImVec2(okW, 0)) || boxCancelPressed();
        imguiHandOnHover();
        if (s_q.end == AUTO_QUALITY_END_SET) {
            const char *backLabel = langGetText(STR_AUTOQ_PUT_BACK);
            float backW = buttonWidth(backLabel, 150.0f);
            besideOrUnder(okW, backW);
            back = ImGui::Button(backLabel, ImVec2(backW, 0));
            imguiHandOnHover();
            back = back || debugAnswers(1, 'p', s_q.boxSince);
        }
        ok = ok || debugAnswers(1, 'o', s_q.boxSince);
        /* Acted on in the next frame, as the question's answer is. */
        if (s_q.resultAnswer != 0) {
            back = s_q.resultAnswer == 2;
            ok = !back;
            s_q.resultAnswer = 0;
            ImGui::CloseCurrentPopup();
        } else {
            if (back) s_q.resultAnswer = 2;
            else if (ok) s_q.resultAnswer = 1;
            ok = back = false;
        }
        ImGui::EndPopup();
    } else if (!s_q.resultFocus) {
        ok = true;
        s_q.resultAnswer = 0;
    }
    if (ok || back) s_q.resultUp = false;
    if (back) putBack();
}

extern "C" void imguiAutoQualityButton(SettingsRenderCtx *ctx) {
    bool inGame = ctx != nullptr && ctx->inGame;
    const char *why = nullptr;
    if (!canMeasure()) {
        why = langGetText(STR_AUTOQ_WHY_NO_3D);
    } else if (inGame && !sdl3ImguiUserPauseAllowed(ctx->cs)) {
        why = langGetText(STR_AUTOQ_WHY_NETWORK);
    } else if (ctx != nullptr && ctx->inLobby) {
        why = langGetText(STR_BENCH3D_WHY_IN_LOBBY);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(why != nullptr);
    char label[96];
    SDL_snprintf(label, sizeof(label), "%s##autoqChoose",
                 langGetText(STR_AUTOQ_BUTTON));
    static Uint64 buttonSince = 0;
    static bool buttonPressed = false;
    if (buttonSince == 0) buttonSince = SDL_GetTicks();
    bool debugPress = why == nullptr && !buttonPressed &&
                      debugAnswers(2, 'b', buttonSince);
    if (debugPress) buttonPressed = true;
    if ((ImGui::Button(label) || debugPress) && !s_q.active && !s_q.askUp &&
        !s_q.resultUp) {
        /* Asked first, always. In a game the game's frame draws the
           question over the Settings panel; on the menu it is drawn below. */
        s_q.askUp = true;
        s_q.askFocus = true;
        s_q.askInGame = inGame;
        s_q.askFirstTime = false;
        s_q.askAnswer = 0;
        s_q.boxSince = SDL_GetTicks();
    }
    ImGui::EndDisabled();
    imguiHandOnHover();
    autoqTooltip(why != nullptr ? why : langGetText(STR_AUTOQ_BUTTON_TIP));

    if (s_q.askUp && !s_q.askInGame) drawAsk();
    if (s_q.resultUp && !s_q.resultInGame) drawResult();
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
    imguiAutoQualityLastLine();
}

extern "C" bool imguiAutoQualityHoldsGame(void) {
    return (s_q.askUp && s_q.askInGame) ||
           (s_q.resultUp && s_q.resultInGame) || (s_q.active && s_q.inGame);
}

extern "C" void imguiAutoQualityGameFrame(struct ClientSim *cs,
                                          bool view3dShowing, bool canPause,
                                          bool otherBoxUp) {
    (void)cs;
    if (!s_q.active && !s_q.askUp && !s_q.resultUp) {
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
                /* The first-time offer: the same question, once. */
                s_q.dueSince = 0;
                s_q.askUp = true;
                s_q.askFocus = true;
                s_q.askInGame = true;
                s_q.askFirstTime = true;
                s_q.askAnswer = 0;
                s_q.boxSince = now;
            }
        }
    }

    if (s_q.askUp && s_q.askInGame) drawAsk();
    if (s_q.resultUp && s_q.resultInGame) drawResult();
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
    if (s_q.active) {
        bench3dRunStop();
        finish(true);
        /* Nobody is left to read the box saying so. */
        s_q.resultUp = false;
    }
    /* The menu's boxes go with the dialog. */
    if (!s_q.askInGame) s_q.askUp = false;
    if (!s_q.resultInGame) s_q.resultUp = false;
}

extern "C" void imguiAutoQualityGameClosed(void) {
    if (s_q.inGame) imguiAutoQualityCancel();
    /* A question still up with the game gone is put away unanswered: the
       first-time offer comes again in the next game. */
    if (s_q.askInGame) s_q.askUp = false;
    if (s_q.resultInGame) s_q.resultUp = false;
    s_q.dueSince = 0;
}
