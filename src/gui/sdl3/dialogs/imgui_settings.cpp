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
 * Name:          imgui_settings.cpp
 * Purpose:       ImGui pre-game settings dialog.
 *                Shown as an overlay panel over the
 *                background game, same as the welcome
 *                dialog.
 *********************************************************/

#include <cstring>
#include <vector>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "../../imgui_theme.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"
#include "imgui_dialog_utils.h"
#include "dialog_prefs_pump.h"
#include "imgui_nav_outline.h"
#include "imgui_settings_rows.h"
#include "imgui_controller_prompt.h"
#include "dialog_footer.h"
#include "workshop_publish_modal.h"  /* declarations only; the calls are
                                        desktop-only, like the module */
#include "imgui_settings_workshop.h" /* the same */
#include "nanosvg.h"
#include "nanosvgrast.h"
#include "../imgui_steam_nav.h"

extern "C" {
#include "../sdl3draw.h"
#include "../scene3d/scene3d_inset.h"  /* the corner map's three sizes */
#include "../scene3d/scene3d_camera.h" /* the Camera heading modes */
#include "../scene3d/scene3d_gpu.h"    /* scene3dGpuSamplesFor — the anti-aliasing offered */
#include "../view3d_detail.h"          /* the quality and its Custom values */
#include "../../ui_mode.h"
#include "../../gamefront.h"
#include "global.h"
#include "client_enums.h"  /* labelLen */
#include "upload_policy.h"  /* UploadPolicy, ScriptUploadPolicy — upload combos */
#include "view_policy.h"  /* ViewPolicy — hosting visibility rows */
#include "server_voice_mode.h"  /* ServerVoiceMode — hosting voice combo */
#include "spec_delay.h"  /* HOSTING_SPEC_DELAY_MAX_SECS — hosting spectator delay */
#include "pause_state.h"  /* SIM_PAUSES_PER_PLAYER_MAX — hosting pauses combo */
#include "playername_validate.h"
#include "frame_pacing.h"  /* FrameLimit — the Frame rate choices */
#include "word_filter.h"   /* the Hide Offensive Words checkbox */
#include "../bg_game.h"
#include "../view3d_switch.h"
#include "../skin_source.h"
#include "../skin_preview.h"
#if defined(WINBOLO_SCENE3D)
#include "settings_skin_turntable.h"  /* the Skin row's 3D turntable */
#include "../skin_turntable_3d.h"     /* letting it go */
#endif
#include "../gfx_settings.h"
#include "../tileloader.h"
#include "../settings_locks.h"
#include "../../lang.h"
#include "../../../steam/steam_wrapper.h"
#include "../workshop_sync.h"  /* workshopSyncGeneration — the skin picker */
#include "imgui_settings.h"
#include "../native_dialog.h"
#if defined(__EMSCRIPTEN__)
extern "C" {
#include "../../../wasm/web3d.h"  /* web3dCannotDraw */
}
#endif
#if defined(WINBOLO_SCENE3D)
#include "imgui_bench3d.h"
#include "imgui_autoq.h"
#endif
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
#include "imgui_display_mode.h"  /* the Display tab's Window group */
#endif
#include "imgui_keyboard.h"
#include "imgui_keysetup.h"
#include "imgui_winbolonet.h"
#include "imgui_news.h"
#include "../../../bothost/bothost_embed.h"  /* botHostEmbedGet/SetMax — the Bot Host Max bots row */
#include "../../../bothost/bothost_optout.h" /* BOT_HOST_MAX_*, botHostMaxFormat */
#include "../../../common/prefs.h"           /* prefsSetString — the saved Max bots */
#if defined(WINBOLO_VOICE)
#include "../../voice.h"
#include "voice_core.h"  /* VOICE_DEVICE_NAME_MAX — the device name buffers */
#endif
#include "../../../common/debug_switches.h"
#include "mute_session.h"  /* the Blocked players tab */
#include "../sdl3imgui.h"  /* drawCountryFlagWithTip, sdl3ImguiFlagSize */
}
#include <time.h>
#include "imgui_mute_widgets.h"

/* Zoom constants (mirrors winbolo.h values) */
#ifndef ZOOM_FACTOR_NORMAL
#define ZOOM_FACTOR_NORMAL 1
#define ZOOM_FACTOR_DOUBLE 2
#define ZOOM_FACTOR_QUAD   4
#endif

/* Globals from winbolo.c */
extern "C" {
  extern bool showGunsight;
  extern bool autoScrollingEnabled;
  extern bool smoothScrollingEnabled;
  extern bool letterboxBarsGray;
  extern bool showPillLabels;
  extern bool showBaseLabels;
  extern int  frameRate;
  extern labelLen labelMsg;
  extern labelLen labelTank;
  extern bool labelSelf;
  extern BYTE zoomFactor;
  extern bool soundEffects;
  extern bool positionalSound;
  extern bool backgroundSound;
  extern bool useSoundKeepalive;
  extern int  soundVolume;
  extern int  windowMasterVolume;
  extern bool showNewswireMessages;
  extern bool showAssistantMessages;
  extern bool showAIMessages;
  extern bool showNetworkStatusMessages;
  extern bool showNetworkDebugMessages;

  void windowSetFrameRate(int newFrameRate, bool setTimer);
  void windowAutomaticScrolling_toggle(struct ClientSim *cs);
  void windowSmoothScrolling_toggle(void);
  void windowShowGunsight_toggle(struct ClientSim *cs);
  void windowLetterboxBarsGray_toggle(void);
  void windowShowPillLabels_toggle(struct ClientSim *cs);
  void windowShowBaseLabels_toggle(struct ClientSim *cs);
  void windowSoundEffects_toggle(void);
  void windowPositionalSound_toggle(void);
  void windowBackgroundSoundChange_toggle(void);
  void windowSoundKeepalive(void);
  void windowSetSoundVolume(int pct);
  void windowSetMasterVolume(int pct);
#if defined(WINBOLO_VOICE)
  /* Voice apply/persist helpers — winbolo.c on the desktop, main_wasm.c in
     the browser build, both beside windowSetSoundVolume. */
  void windowSetVoiceEnabled(bool on);
  void windowSetVoiceMode(int mode);
  void windowSetVoiceMicGain(float gain);
  void windowSetVoiceVolume(float gain);
  void windowSetShowTankMicIcons(bool on);
  bool windowGetShowTankMicIcons(void);
#if defined(WINBOLO_VOICE_AEC)
  void windowSetVoiceEchoCancel(bool on);
  bool windowGetVoiceEchoCancel(void);
  bool windowGetVoiceEchoCancelAvailable(void);
  bool windowGetVoiceEchoCancelPlatform(void);
#endif
#endif
  void windowMenuNewswire_toggle(struct ClientSim *cs);
  void windowMenuAssistant_toggle(struct ClientSim *cs);
  void windowMenuAI_toggle(struct ClientSim *cs);
  void windowMenuNetwork_toggle(struct ClientSim *cs);
  void windowMenuNetworkDebug_toggle(struct ClientSim *cs);
  void windowLabelOwnTank_toggle(struct ClientSim *cs);
  void windowSetMessageLabelLen(struct ClientSim *cs, labelLen newLen);
  void windowSetTankLabelLen(struct ClientSim *cs, labelLen newLen);
  void windowFullScreenChoose(bool on);
  bool clientSimSetPlayerName(struct ClientSim *cs, char *value);
  void clientSimGetPlayerName(struct ClientSim *cs, char *value, size_t valueSize);
  bool clientSimIsSinglePlayer(const struct ClientSim *cs);
  bool clientSimIsSpectator(const struct ClientSim *cs);
  void clientSimNetSendNameChange(struct ClientSim *cs, const char *newName);

#if defined(__IPHONEOS__)
  bool iosCrashReportingGetEnabled(void);
  void iosCrashReportingSetEnabled(bool enabled);
#endif
}

/* Cached language-info icon. The SDL renderer is process-lifetime, so the
 * texture stays valid between settings opens. */
static SDL_Texture *s_langInfoIcon = nullptr;
static bool s_langInfoIconAttempted = false;

/* Shared player-name edit buffer for the General tab, used by both settings
 * shells. Seeded from the persisted name via imguiSettingsSeedPlayerName(). */
static char s_playerNameBuf[PLAYER_NAME_LEN];
/* Why the last name applied from that buffer was refused, 0 for nothing. */
static langid s_playerNameError = 0;

/* Chain a Noto Sans CJK font into the atlas covering exactly the CJK
 * codepoints that appear in the picker's language-name labels. Without
 * this, language entries written in their native script (日本語, 한국어,
 * 简体中文, 繁體中文) render as tofu in the dropdown until the user
 * actually selects them — a chicken-and-egg UX problem.
 *
 * The umbrella font is NotoSansCJKsc-Regular.otf: every regional Noto
 * Sans CJK .otf shares the same character set (CJK Unified Ideographs +
 * Hiragana + Katakana + Hangul) and differs only in glyph forms for
 * disputed-region ideographs. SC is therefore sufficient to render
 * names from all four CJK regions; the active-language chain (which
 * runs first via imguiLoadBoloFontSized) already wins for any
 * codepoints that overlap, so JP users still see JP-style kanji
 * elsewhere in the UI.
 *
 * Storage: ImGui keeps a pointer to the glyph range, so the ImWchar
 * vector must outlive the atlas. A function-local static suffices —
 * only one settings dialog atlas can exist at a time. */
static void chainPickerNameGlyphs(LangFileEntry *entries, int count,
                                  float fontSize) {
    if (!entries || count <= 0) return;

    ImFontGlyphRangesBuilder builder;
    bool anyCjk = false;
    for (int i = 0; i < count; i++) {
        const char *name = entries[i].meta.name;
        if (!name || !*name) continue;
        for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
            if (*p >= 0x80) { anyCjk = true; break; }
        }
        builder.AddText(name);
    }
    if (!anyCjk) return;

    static ImVector<ImWchar> pickerRanges;
    pickerRanges.clear();
    builder.BuildRanges(&pickerRanges);
    if (pickerRanges.empty()) return;

    int            sz   = 0;
    unsigned char *data = imguiFontLoadData(
        "data/fonts/NotoSansCJKsc-Regular.otf", &sz);
    if (!data) {
        WB_LOG_WARN(WB_LOG_CAT_ASSET, "imgui_settings: NotoSansCJKsc-Regular.otf missing — "
                "picker CJK names will render as tofu");
        return;
    }

    ImFontConfig cfg;
    cfg.MergeMode    = true;
    cfg.OversampleH  = 1;
    cfg.OversampleV  = 1;
    cfg.GlyphRanges  = pickerRanges.Data;
    ImGui::GetIO().Fonts->AddFontFromMemoryTTF(data, sz, fontSize, &cfg);
}

/* Seed the shared player-name edit buffer from the persisted name, and drop
 * the error about the name that was in it. */
extern "C" void imguiSettingsSeedPlayerName(void) {
    s_playerNameError = 0;
    s_playerNameBuf[0] = '\0';
    gameFrontGetPlayerName(s_playerNameBuf);
}

/* Hand the name in the edit buffer to the live sim, when there is one.
 * Returns false when another player in the game has the name. */
static bool settingsNameToSim(SettingsRenderCtx *ctx) {
    if (ctx->cs == nullptr) return true;
    /* A spectator has no player to rename: the name is for the next game. */
    if (clientSimIsSpectator(ctx->cs)) return true;
    /* The sim refuses the name the player already has, exactly as spelled; a
     * change of capitals is a change. */
    char current[PLAYER_NAME_LEN];
    current[0] = '\0';
    clientSimGetPlayerName(ctx->cs, current, sizeof(current));
    if (strcmp(current, s_playerNameBuf) == 0) return true;
    if (!clientSimSetPlayerName(ctx->cs, s_playerNameBuf)) return false;
    /* A single player sim does not send the change on by itself. Its server
     * holds the name the lobby's player list shows, so it is told here. */
    if (ctx->inLobby && clientSimIsSinglePlayer(ctx->cs)) {
        clientSimNetSendNameChange(ctx->cs, s_playerNameBuf);
    }
    return true;
}

/* Save the name in the edit buffer and use it in the live sim. Returns the
 * error to show, 0 for none; a name somebody else has is not saved. */
static langid settingsApplyName(SettingsRenderCtx *ctx) {
    if (!settingsNameToSim(ctx)) return STR_DLGSETNAME_INUSE_ERR;
    gameFrontSetPlayerName(s_playerNameBuf);
    return 0;
}

/* What the server running in this process holds fixed for this shell. */
static SettingsServerLock settingsServerLockNow(const SettingsRenderCtx *ctx) {
    return settingsServerLock(ctx->inLobby, gameFrontGetServerSim() != nullptr,
                              ctx->cs != nullptr &&
                                  clientSimIsSinglePlayer(ctx->cs));
}

/* The line above greyed settings that says why they are. */
static void settingsServerLockLine(SettingsServerLock lock) {
    if (lock == SETTINGS_SERVER_LOCK_NONE) return;
    const ImVec4 lockColour(1.0f, 0.85f, 0.4f, 1.0f);
    settingsRowNote(langGetText(STR_DLGSETTINGS_HOSTING_LOCKED), &lockColour);
    ImGui::Spacing();
}

/* -------------------------------------------------------
 * General tab — player identity shared by the pre-game dialog,
 * the lobby's panel and the in-game overlay: the validated player-name control
 * (locked while signed in to WinBolo.net) and the WinBolo.net
 * account section.  ctx->cs is NULL pre-game; on a successful
 * name change the live sim is updated only when it is non-NULL.
 * ------------------------------------------------------- */
extern "C" void imguiSettingsRenderGeneralTab(SettingsRenderCtx *ctx) {
    bool wbnActive = gameFrontGetWinbolonetUse();
    if (wbnActive) {
        /* Refresh the buffer from gameFront in case WBN login just set it */
        gameFrontGetPlayerName(s_playerNameBuf);
    }
    /* Locked as when signed in, and for the same reason the name cannot be
     * changed: on the web, a network game's server refuses a name change
     * from a web player. A game the page runs itself (practice, the
     * tutorial) has a local server and keeps the control. */
    bool webNetworkGame = false;
#ifdef __EMSCRIPTEN__
    webNetworkGame = ctx->cs != nullptr && gameFrontGetServerSim() == nullptr;
#endif
    const bool nameLocked = settingsNameLocked(
        wbnActive, webNetworkGame,
        ctx->inLobby && ctx->cs != nullptr && clientSimIsSpectator(ctx->cs));
    char applyBuf[64];
    snprintf(applyBuf, sizeof(applyBuf), "%s##name", langGetText(STR_DLGSETTINGS_APPLY));
    if (nameLocked) ImGui::BeginDisabled();
    /* The name and its Apply button share the control column. */
    settingsRowLabel(langGetText(STR_DLGSETTINGS_PLAYERNAME));
    settingsRowSplitForButton(applyBuf);
    if (ImGui::InputText("##playerName", s_playerNameBuf, PLAYER_NAME_LEN,
                         ImGuiInputTextFlags_EnterReturnsTrue)) {
        s_playerNameBuf[PLAYER_NAME_LAST] = '\0';
        char validated[PLAYER_NAME_LEN];
        PlayerNameValidationError nameErr = PLAYER_NAME_OK;
        if (playerNameValidate(s_playerNameBuf, validated, PLAYER_NAME_LEN, &nameErr)) {
            SDL_strlcpy(s_playerNameBuf, validated, PLAYER_NAME_LEN);
            s_playerNameError = settingsApplyName(ctx);
        } else {
            switch (nameErr) {
                case PLAYER_NAME_ERR_EMPTY:
                    s_playerNameError = STR_DLGSETNAME_BLANK_ERR;
                    break;
                case PLAYER_NAME_ERR_RESERVED_PREFIX:
                    s_playerNameError = STR_DLGSETNAME_STAR_ERR;
                    break;
                case PLAYER_NAME_ERR_RESERVED_SUFFIX:
                    s_playerNameError = STR_NAME_INVALID_RESERVED_SUFFIX;
                    break;
                case PLAYER_NAME_ERR_MIXED_SCRIPTS:
                    s_playerNameError = STR_NAME_INVALID_MIXED_SCRIPTS;
                    break;
                case PLAYER_NAME_ERR_INVALID_UTF8:
                case PLAYER_NAME_ERR_DISALLOWED_CHAR:
                case PLAYER_NAME_ERR_TOO_LONG:
                default:
                    s_playerNameError = STR_NAME_INVALID_CHARS;
                    break;
            }
        }
    }
    ImGui::SameLine();
    {
        if (ImGui::Button(applyBuf)) {
            s_playerNameBuf[PLAYER_NAME_LAST] = '\0';
            char validated[PLAYER_NAME_LEN];
            PlayerNameValidationError nameErr = PLAYER_NAME_OK;
            if (playerNameValidate(s_playerNameBuf, validated, PLAYER_NAME_LEN, &nameErr)) {
                SDL_strlcpy(s_playerNameBuf, validated, PLAYER_NAME_LEN);
                s_playerNameError = settingsApplyName(ctx);
            } else {
                switch (nameErr) {
                    case PLAYER_NAME_ERR_EMPTY:
                        s_playerNameError = STR_DLGSETNAME_BLANK_ERR;
                        break;
                    case PLAYER_NAME_ERR_RESERVED_PREFIX:
                        s_playerNameError = STR_DLGSETNAME_STAR_ERR;
                        break;
                    case PLAYER_NAME_ERR_RESERVED_SUFFIX:
                        s_playerNameError = STR_NAME_INVALID_RESERVED_SUFFIX;
                        break;
                    case PLAYER_NAME_ERR_MIXED_SCRIPTS:
                        s_playerNameError = STR_NAME_INVALID_MIXED_SCRIPTS;
                        break;
                    case PLAYER_NAME_ERR_INVALID_UTF8:
                    case PLAYER_NAME_ERR_DISALLOWED_CHAR:
                    case PLAYER_NAME_ERR_TOO_LONG:
                    default:
                        s_playerNameError = STR_NAME_INVALID_CHARS;
                        break;
                }
            }
        }
        imguiHandOnHover();
    }
    if (nameLocked) ImGui::EndDisabled();
    if (wbnActive) {
        settingsRowNote(langGetText(STR_DLGSETNAME_WBN_LOCKED));
    }
    if (s_playerNameError != 0) {
        const ImVec4 errColour(1.0f, 0.4f, 0.4f, 1.0f);
        settingsRowNote(langGetText(s_playerNameError), &errColour);
    }

    /* Draws itself as rows while the tab's rows are open. */
    imguiWinbolonetDrawSection(ctx->inGame || ctx->inLobby);
}

/* -------------------------------------------------------
 * Language picker — combo + info popup shared by both settings
 * shells.  Each shell passes its own scanned entries and owns their
 * lifecycle.  curLangIdx is recomputed each frame from the persisted
 * language code, so the picker holds no selection state.  On a pick
 * that changes the CJK font region it sets ctx->wantAtlasRebuild;
 * each shell consumes that into its own atlas-rebuild path.
 * ------------------------------------------------------- */
extern "C" void imguiSettingsRenderLanguagePicker(LangFileEntry *entries,
                                                  int count,
                                                  SettingsRenderCtx *ctx) {
    /* Current selection: match the persisted code against the entries;
       fall back to entry 0 (English baseline). */
    int curLangIdx = 0;
    {
        char curCode[32];
        curCode[0] = '\0';
        gameFrontGetLanguageCode(curCode, (int)sizeof(curCode));
        if (curCode[0] != '\0') {
            for (int i = 0; i < count; i++) {
                if (strcmp(curCode, entries[i].code) == 0) {
                    curLangIdx = i;
                    break;
                }
            }
        }
    }

    /* The picker and its info button share the control column. */
    settingsRowLabel(langGetText(STR_DLGSETTINGS_LANGUAGE_LBL));
    settingsRowSplit(ImGui::GetFrameHeight() +
                     ImGui::GetStyle().FramePadding.x * 2.0f +
                     ImGui::GetStyle().ItemSpacing.x);
    const char *curLangLabel =
        (curLangIdx >= 0 && curLangIdx < count &&
         entries[curLangIdx].meta.name[0] != '\0')
            ? entries[curLangIdx].meta.name
            : langGetText(STR_DLGLANG_NAME);
    if (ImGui::BeginCombo("##language", curLangLabel)) {
        for (int i = 0; i < count; i++) {
            const char *itemLabel =
                (entries[i].meta.name[0] != '\0')
                    ? entries[i].meta.name
                    : entries[i].code;
            bool selected = (curLangIdx == i);
            if (ImGui::Selectable(itemLabel, selected)) {
                /* CJK region in effect before the switch, for the
                   rebuild decision below. */
                char oldCode[32] = {0};
                gameFrontGetLanguageCode(oldCode, (int)sizeof(oldCode));
                const char *oldCjkPath = cjkNotoFontPath(oldCode);

                if (i == 0) {
                    /* English baseline — drop any loaded override.
                     * Persist as "en" rather than "" so that on
                     * relaunch gameFrontStart treats this as a
                     * deliberate choice and skips langAutoDetect
                     * (otherwise a German-locale machine would flip
                     * back to German on every restart). */
                    langUnloadFile();
                    gameFrontSetLanguageCode("en");
                } else {
                    if (langLoadFile(entries[i].path)) {
                        gameFrontSetLanguageCode(entries[i].code);
                    }
                }

                /* Only a CJK-region change needs a font-atlas rebuild;
                 * Latin↔Latin and same-region CJK switches just pick up
                 * the new strings next frame.  cjkNotoFontPath returns
                 * stable per-region static pointers, so compare identity. */
                char newCode[32] = {0};
                gameFrontGetLanguageCode(newCode, (int)sizeof(newCode));
                if (cjkNotoFontPath(newCode) != oldCjkPath) {
                    ctx->wantAtlasRebuild = true;
                }
            }
        }
        ImGui::EndCombo();
    }

    /* Info icon next to the combo opens a popup carrying the author /
     * notes.  Lazy-load the icon once using the process-lifetime
     * renderer; size it font-relatively to suit the current metrics. */
    if (!s_langInfoIcon && !s_langInfoIconAttempted) {
        s_langInfoIconAttempted = true;
        SDL_Renderer *renderer = sdl3DrawGetRenderer();
        int iconPx = (int)ImGui::GetFontSize();
        if (iconPx < 16) iconPx = 16;
        s_langInfoIcon = imguiLoadSvgIcon(renderer, "data/ui/dialog-info.svg", iconPx);
        if (!s_langInfoIcon) {
            char basePathBuf[FILENAME_MAX];
            const char *base = SDL_GetBasePath();
            if (base) {
                SDL_snprintf(basePathBuf, sizeof(basePathBuf),
                             "%sdata/ui/dialog-info.svg", base);
                s_langInfoIcon = imguiLoadSvgIcon(renderer, basePathBuf, iconPx);
            }
        }
    }

    /* langGetLoadedMeta() may be non-NULL for a loaded file; prefer
     * that for non-English entries so live re-translation of the meta
     * works.  Entry 0's meta is the English baseline. */
    ImGui::SameLine();
    float iconH = ImGui::GetFrameHeight();
    ImVec2 iconSz(iconH, iconH);
    bool openInfo = false;
    if (s_langInfoIcon) {
        if (ImGui::ImageButton("##langInfoBtn",
                               (ImTextureID)s_langInfoIcon,
                               iconSz)) {
            openInfo = true;
        }
        imguiHandOnHover();
    } else {
        if (ImGui::SmallButton("?##langInfoBtn")) {
            openInfo = true;
        }
        imguiHandOnHover();
    }
    if (openInfo) {
        ImGui::OpenPopup("##LangInfoPopup");
    }
    if (ImGui::BeginPopup("##LangInfoPopup")) {
        const LangFileMeta *displayMeta = nullptr;
        if (curLangIdx == 0 || curLangIdx >= count) {
            displayMeta = (count > 0) ? &entries[0].meta : nullptr;
        } else {
            const LangFileMeta *loaded = langGetLoadedMeta();
            displayMeta = loaded ? loaded : &entries[curLangIdx].meta;
        }
        float wrapW = ImGui::GetFontSize() * 20.0f;
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapW);
        if (displayMeta) {
            ImGui::TextWrapped("%s%s",
                               langGetText(STR_DLGLANG_AUTHOR_CAPTION),
                               displayMeta->author);
            if (displayMeta->notes[0] != '\0') {
                ImGui::TextWrapped("%s%s",
                                   langGetText(STR_DLGLANG_NOTES_CAPTION),
                                   displayMeta->notes);
            }
        }
        ImGui::Separator();
        ImGui::TextDisabled("%s",
                            langGetText(STR_DLGLANG_DEFAULTNOTE));
        ImGui::TextDisabled("%s",
                            langGetText(STR_DLGLANG_MIDGAME_NOTE));
        ImGui::PopTextWrapPos();
        ImGui::EndPopup();
    }
}

/* -------------------------------------------------------
 * Controls tab — the Set Keys button, shared by both shells.
 * The shared renderer only sets ctx->wantKeySetup; each shell
 * launches key setup after the frame (the pre-game modal tears
 * down and rebuilds its context; the in-game overlay opens the
 * key-setup overlay).  In-game-only controls (relative steering,
 * gamepad scroll) are drawn inline by that shell.
 * ------------------------------------------------------- */
extern "C" void imguiSettingsRenderControlsTab(SettingsRenderCtx *ctx) {
    /* On mobile only the tablets' desktop layout, by the test below. */
    if (!uiModeIsTablet()) {
        settingsRowLabel(langGetText(STR_DLGKEYSETUP_TITLE));
        if (ImGui::Button(langGetText(STR_DLGSETTINGS_SETKEYS), ImVec2(dialogFontW(120.0f), 0))) {
            ctx->wantKeySetup = true;
        }
        imguiHandOnHover();
    }
}

/* Source tag shown beside a skin's name in the picker. */
static const char *skinKindLabel(SkinKind kind) {
    switch (kind) {
        case SKIN_KIND_WORKSHOP: return langGetText(STR_DLGSKIN_SRC_WORKSHOP);
        case SKIN_KIND_USER:     return langGetText(STR_DLGSKIN_SRC_USER);
        case SKIN_KIND_BUILTIN:
        default:                 return langGetText(STR_DLGSKIN_SRC_BUILTIN);
    }
}

/* Which views a skin changes, shown beside its name in both pickers: "2D",
   "3D" or "2D + 3D", and "" for a skin with nothing for either.  The Default
   skin has both. */
static const char *skinContentLabel(SkinContent content) {
    switch (content) {
        case SKIN_CONTENT_2D:   return langGetText(STR_DLGSKIN_HAS_2D);
        case SKIN_CONTENT_3D:   return langGetText(STR_DLGSKIN_HAS_3D);
        case SKIN_CONTENT_BOTH: return langGetText(STR_DLGSKIN_HAS_2D_3D);
        case SKIN_CONTENT_NONE:
        default:                return "";
    }
}

/* The dim tag at the right of a picker's row: which views the skin changes
   and, where source is not null, where it came from, "(2D + 3D, Built-in)".
   "" when there is nothing to say. */
static void skinRowTag(SkinContent content, const char *source, char *out,
                       size_t len) {
    const char *views = skinContentLabel(content);
    if (source == nullptr) source = "";
    if (views[0] == '\0' && source[0] == '\0') {
        out[0] = '\0';
        return;
    }
    SDL_snprintf(out, len, "(%s%s%s)", views,
                 (views[0] != '\0' && source[0] != '\0') ? ", " : "", source);
}

/* How wide a picker's row is to be: short of the tag at its right, rather
   than let a full-width row push the tag outside the popup and clip it.  The
   row still takes the click everywhere but under the tag. */
static float skinRowWidth(const char *name, const char *tag) {
    const float nameW = ImGui::CalcTextSize(name).x;
    const float rowW  = ImGui::GetContentRegionAvail().x -
                        ImGui::CalcTextSize(tag).x -
                        ImGui::GetStyle().ItemSpacing.x;
    return rowW < nameW ? nameW : rowW;
}

/* The tag itself, after the row. */
static void skinRowDrawTag(const char *tag) {
    if (tag[0] == '\0') return;
    ImGui::SameLine();
    ImGui::TextDisabled("%s", tag);
}

/* Which scan location an id came from.  The scan stamps the location into
   the id's prefix, so the closed combo can tag the active skin without
   listing the directories again. */
static SkinKind skinKindFromId(const char *id) {
    if (strncmp(id, "builtin:", 8) == 0)  return SKIN_KIND_BUILTIN;
    if (strncmp(id, "workshop:", 9) == 0) return SKIN_KIND_WORKSHOP;
    return SKIN_KIND_USER;
}

/* Set when a pick fails to load, cleared by the next one that succeeds.
   File scope because both settings shells share the tab renderer. */
static bool s_skinLoadFailed = false;

/* Rows for the open picker, plus whether it was open on the previous frame.
   A scan is a directory listing across three locations, with each candidate
   opened for its skin.ini and which views it changes, so it runs on the frame the popup opens and not again
   until it is reopened — which also means a skin dropped into the folder
   while the dialog is up shows up the next time the combo is opened.
   File scope because both settings shells share the tab renderer. */
static std::vector<SkinEntry> s_skinRows;
static bool s_skinPopupWasOpen = false;

/* The same for the plain skin list on the 3D tab.  The two pickers share the
   rows: they are on different tabs, so only one of them is ever open. */
#if IMGUI_SETTINGS_3D_TAB
static bool s_skin3dPopupWasOpen = false;
#endif

/* The skin the player chose, copied into out.  The player's choice, not what
   loaded, so a skin whose files are not there right now still shows as
   picked.  Copied, not aliased: skinSetActive() rewrites the registry's own
   copy of the requested id. */
static void skinCopyRequested(char *out, size_t len) {
    const char *a = skinGetRequested();
    SDL_strlcpy(out, a != nullptr ? a : "", len);
}

/* The name a shut skin picker shows for activeId.  It needs only the active
   skin, so it takes the name from that skin's own ini, falling back to the
   id's text after the ':', which is what the scan would name it.  No id is
   the built-in assets, shown as Default. */
static void skinChosenName(const char *activeId, char *out, size_t len) {
    if (activeId[0] == '\0') {
        SDL_strlcpy(out, langGetText(STR_DLGSKIN_DEFAULT), len);
        return;
    }
    SkinInfo info;
    skinSourceReadIni(skinGetActiveSource(), &info);
    const char *name = info.name;
    if (name[0] == '\0') {
        const char *colon = strchr(activeId, ':');
        name = (colon != nullptr) ? colon + 1 : activeId;
    }
    SDL_strlcpy(out, name, len);
}

/* Which views the chosen skin changes, for a shut picker.  Asked of the
   loaded skin, which keeps the answer, so no file is looked at. */
static SkinContent skinChosenContent(const char *activeId) {
    if (activeId[0] == '\0') return SKIN_CONTENT_BOTH;
    return skinSourceContent(skinGetActiveSource());
}

/* Whether a Workshop download has finished since a skin picker last looked.
   A download finishing while a picker is open leaves its rows stale.  The
   sync consumes Steam's installed edge and moves its generation on; a
   generation not seen yet is that edge.  Both pickers ask here, so whichever
   is drawn takes the edge.

   The item that just finished downloading may be the one the player picked
   before it existed locally, so on the edge that skin is loaded.  activeId
   is the caller's own copy, so this does not hand skinSetActive its own
   buffer. */
static bool skinWorkshopEdge(const char *activeId, SettingsRenderCtx *ctx) {
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
    static uint32_t s_workshopGenSeen = 0;
    const uint32_t  workshopGen       = workshopSyncGeneration();
    const bool      workshopChanged   = workshopGen != s_workshopGenSeen;
    s_workshopGenSeen = workshopGen;
#else
    /* No Workshop on these builds: the stub's edge never fired here. */
    const bool workshopChanged = false;
#endif
    if (workshopChanged && activeId[0] != '\0' &&
        skinGetActiveSource() == nullptr && skinSetActive(activeId)) {
        s_skinLoadFailed = false;
        ctx->wantSkinReload = true;
    }
    return workshopChanged;
}

/* Lists the skins there are into s_skinRows, for a picker that has just
   opened. */
static void skinScanRows(void) {
    s_skinRows.clear();
    int found = skinScanCount();
    if (found > 0) {
        s_skinRows.resize((size_t)found);
        found = skinScan(s_skinRows.data(), found);
        s_skinRows.resize((size_t)(found > 0 ? found : 0));
    }
}

/* The Default row picked: back to the built-in assets. */
static void skinPickDefault(SettingsRenderCtx *ctx) {
    skinSetActive("");
    s_skinLoadFailed = false;
    gameFrontSaveCurrentPrefs();
    ctx->wantSkinReload = true;
}

/* A skin row picked.  activeId is the skin chosen before, the caller's own
   copy. */
static void skinPick(const char *id, const char *activeId,
                     SettingsRenderCtx *ctx) {
    if (skinSetActive(id)) {
        s_skinLoadFailed = false;
        gameFrontSaveCurrentPrefs();
        ctx->wantSkinReload = true;
    } else {
        /* A failed load clears to the built-in assets, so put the previous
           skin back instead of letting a bad pick reset it. */
        skinSetActive(activeId);
        s_skinLoadFailed = true;
    }
}

/* The whole publish path is desktop-only.  skin_preview.c is a client source;
   the Android, iOS and browser builds compile this file against their own
   source lists, which carry the PNG reader but not the writer, so a call to
   skinWritePreviewPng would not link there.  BOLO_MOBILE covers Android and
   iOS but not Emscripten, hence both halves. */
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)

/* The skin the Publish button last opened the window on.  A publish still
   uploading keeps the window on its own skin (workshopPublishPrepare refuses
   another), so this is also the skin a finished publish belongs to.  The
   context both callbacks below are handed. */
static char s_skinPublishPath[SKIN_PATH_MAX];

/* The skin id the Publish button last opened the window on, beside its
   path. The button only has the picked skin's id before it is pressed, so
   this says whether s_skinPublishPath is the picked skin's path. */
static char s_skinPublishReqId[SKIN_ID_MAX];

/* Builds the item's content — one .wsf, whichever shape the skin has on disk
   — and writes a preview where the window asks for it. */
static bool skinPublishBuild(void *ctx, const char *folder,
                             char *previewOut, size_t previewLen) {
    const char  *path = (const char *)ctx;
    char         archive[SKIN_PATH_MAX * 2];
    char         name[SKIN_ID_MAX];
    SDL_PathInfo info;

    (void)previewLen;

    /* The archive is named after the skin, which is the id's text after the
       ':' — the same name the scan would give it. */
    {
        const char *id = skinGetRequested();
        const char *colon = (id != nullptr) ? strchr(id, ':') : nullptr;
        if (colon != nullptr) {
            SDL_strlcpy(name, colon + 1, sizeof(name));
        } else {
            SDL_strlcpy(name, (id != nullptr && id[0] != '\0') ? id : "skin",
                        sizeof(name));
        }
    }
    SDL_snprintf(archive, sizeof(archive), "%s/%s.wsf", folder, name);

    if (!SDL_GetPathInfo(path, &info)) return false;
    if (info.type == SDL_PATHTYPE_DIRECTORY) {
        /* A folder holding one archive is read as that archive, so the item
           gets the archive itself rather than a zip wrapping it. */
        char inner[SKIN_PATH_MAX];
        if (skinSourceResolveArchive(path, inner, sizeof(inner))) {
            if (!workshopPublishCopyFile(inner, archive)) return false;
        } else if (!skinSourceZipDirectory(path, archive, nullptr)) {
            return false;
        }
    } else if (!workshopPublishCopyFile(path, archive)) {
        return false;
    }

    /* A preview that will not render is not a reason to stop: the item
       publishes without one and Steam shows its own placeholder. */
    if (!skinWritePreviewPng(skinGetActiveSource(), previewOut)) {
        previewOut[0] = '\0';
    }
    return true;
}

/* The published id and author go into the skin's skin.ini. */
static bool skinPublishRecordId(void *ctx, uint64_t id, uint64_t author) {
    return skinSetWorkshopId((const char *)ctx, id, author);
}

static const WorkshopPublishSpec s_skinPublishSpec = {
    "##SkinPublish",
    STR_DLGSKIN_PUBLISH_HEADING,
    STR_DLGSKIN_PUBLISH_UPDATE,
    "Skin",
    skinPublishBuild,
    skinPublishRecordId,
    s_skinPublishPath,
};
#endif  /* !BOLO_MOBILE && !__EMSCRIPTEN__ */

#if defined(WINBOLO_VOICE)
/* The audio devices offered by the two combos in the voice section.
 *
 * Enumerating asks the driver what is plugged in, which is far too much to do
 * on every frame of a dialog that redraws continuously, so the lists are held
 * here and refreshed when the section comes back on screen.  "Came back" is
 * read off the frame the section last drew on: it draws every frame while it
 * is visible, so any gap in that run is it having been away.  Deriving it that
 * way rather than seeding the lists when the dialog opens is what makes both
 * ways into this tab — the pre-game dialog and the in-game overlay — refresh
 * without either of them having to ask.
 *
 * Names are copied rather than pointed at: the voice module's own list is only
 * good until the next count, and this one is read for the whole frame.  The
 * cap is the same order as the backend's; a machine with more devices than
 * this plugged in shows the first of them. */
#define VOICE_DEVICE_LIST_CAP 32
static int  s_voiceMicCount = 0;
static int  s_voiceOutCount = 0;
static char s_voiceMicNames[VOICE_DEVICE_LIST_CAP][VOICE_DEVICE_NAME_MAX];
static char s_voiceOutNames[VOICE_DEVICE_LIST_CAP][VOICE_DEVICE_NAME_MAX];
static int  s_voiceDeviceFrame = -1;

/* Refills one list from the voice module, capped at what there is room for. */
static int voiceFillDeviceNames(bool recording,
                                char names[][VOICE_DEVICE_NAME_MAX]) {
    int count = recording ? voiceRecordingDeviceCount()
                          : voicePlaybackDeviceCount();
    if (count > VOICE_DEVICE_LIST_CAP) count = VOICE_DEVICE_LIST_CAP;
    for (int i = 0; i < count; i++) {
        const char *name = recording ? voiceRecordingDeviceName(i)
                                     : voicePlaybackDeviceName(i);
        SDL_strlcpy(names[i], name ? name : "", VOICE_DEVICE_NAME_MAX);
    }
    return count;
}

/* Brings both lists up to date for this frame, called by each device combo.
 * The first check is for the second combo of a pair: both are drawn in the
 * same frame off one enumeration, so only the first of them does the work.
 * ImGui::GetFrameCount() counts frames in the current context, so a caller
 * drawing in a context of its own refills on its first draw, which is the
 * same answer the frame comparison gives. */
static void voiceRefreshDeviceLists(void) {
    int frame = ImGui::GetFrameCount();
    if (frame == s_voiceDeviceFrame) return;  /* second combo, same frame */
    if (frame != s_voiceDeviceFrame + 1) {
        s_voiceMicCount = voiceFillDeviceNames(true, s_voiceMicNames);
        s_voiceOutCount = voiceFillDeviceNames(false, s_voiceOutNames);
    }
    s_voiceDeviceFrame = frame;
}

/* The voice controls below are drawn by more than one caller, each passing
 * the width its own layout gives the control. */

extern "C" void imguiSettingsVoiceModeCombo(float comboWidth) {
    const char *voiceModeLabels[] = {
        langGetText(STR_DLGSETTINGS_VOICE_MODE_OFF),
        langGetText(STR_DLGSETTINGS_VOICE_MODE_PTT),
        langGetText(STR_DLGSETTINGS_VOICE_MODE_OPEN),
    };
    int curModeIdx = (int)voiceGetMode();
    if (curModeIdx < 0 || curModeIdx > 2) curModeIdx = 0;
    if (settingsRowsActive()) {
        settingsRowLabel(langGetText(STR_DLGSETTINGS_VOICE_MODE));
    } else {
        ImGui::TextUnformatted(langGetText(STR_DLGSETTINGS_VOICE_MODE));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(comboWidth);
    }
    if (ImGui::BeginCombo("##voicemode", voiceModeLabels[curModeIdx])) {
        for (int i = 0; i < 3; i++) {
            if (ImGui::Selectable(voiceModeLabels[i], curModeIdx == i)) {
                windowSetVoiceMode(i);
            }
        }
        ImGui::EndCombo();
    }
}

extern "C" bool imguiSettingsVoiceDeviceCombo(bool recording, float comboWidth) {
#if defined(__IPHONEOS__)
    /* iOS picks the route itself - speaker, wired or Bluetooth headset - and
       SDL's CoreAudio driver there reports only the one default device each
       way, so there is nothing to choose between.  Left out as on the web. */
    (void)recording;
    (void)comboWidth;
    return false;
#endif
    voiceRefreshDeviceLists();
    int count = recording ? s_voiceMicCount : s_voiceOutCount;
    /* Left out entirely where there is nothing to choose between — the web
       build has the browser pick — rather than drawn as an empty control. */
    if (count <= 0) return false;
    char (*names)[VOICE_DEVICE_NAME_MAX] =
        recording ? s_voiceMicNames : s_voiceOutNames;
    /* Copied because picking an entry rewrites what the getter returns,
       and the rest of the list is compared against it after that. */
    char wanted[VOICE_DEVICE_NAME_MAX];
    SDL_strlcpy(wanted,
                recording ? voiceGetRecordingDevice() : voiceGetPlaybackDevice(),
                sizeof(wanted));
    /* The closed combo names the chosen device even when it is not
       plugged in, so an absent headset still reads as the choice rather
       than silently as the default it is running on. */
    const char *deviceLabel = langGetText(recording
                                              ? STR_DLGSETTINGS_VOICE_MICDEVICE
                                              : STR_DLGSETTINGS_VOICE_OUTDEVICE);
    if (settingsRowsActive()) {
        settingsRowLabel(deviceLabel);
    } else {
        ImGui::TextUnformatted(deviceLabel);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(comboWidth);
    }
    if (ImGui::BeginCombo(recording ? "##voicemicdev" : "##voiceoutdev",
                          wanted[0] != '\0'
                              ? wanted
                              : langGetText(STR_DLGSETTINGS_VOICE_DEVICE_DEFAULT))) {
        if (ImGui::Selectable(langGetText(STR_DLGSETTINGS_VOICE_DEVICE_DEFAULT),
                              wanted[0] == '\0')) {
            if (recording) {
                voiceSetRecordingDevice("");
            } else {
                voiceSetPlaybackDevice("");
            }
        }
        for (int i = 0; i < count; i++) {
            /* Scoped by index: two devices can carry the same name. */
            ImGui::PushID(i);
            if (ImGui::Selectable(names[i], strcmp(names[i], wanted) == 0)) {
                if (recording) {
                    voiceSetRecordingDevice(names[i]);
                } else {
                    voiceSetPlaybackDevice(names[i]);
                }
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    return true;
}

extern "C" void imguiSettingsVoiceMicGainSlider(float sliderWidth) {
    float gain = voiceGetMicGain();
    bool changed;
    if (settingsRowsActive()) {
        settingsRowLabel(langGetText(STR_DLGSETTINGS_VOICE_MICGAIN));
        changed = ImGui::SliderFloat("##micgain", &gain, 0.0f, 4.0f, "%.2fx");
    } else {
        ImGui::SetNextItemWidth(sliderWidth);
        changed = ImGui::SliderFloat(langGetText(STR_DLGSETTINGS_VOICE_MICGAIN),
                                     &gain, 0.0f, 4.0f, "%.2fx");
    }
    if (changed) {
        windowSetVoiceMicGain(gain);
    }
}

extern "C" void imguiSettingsVoiceLevelMeter(float barWidth) {
    if (settingsRowsActive()) {
        /* The bar and the word after it share the control column, the
           bar leaving room for the longer of the two words. */
        const float wordW = SDL_max(
            ImGui::CalcTextSize(langGetText(STR_DLGSETTINGS_VOICE_TRANSMITTING)).x,
            ImGui::CalcTextSize(langGetText(STR_DLGSETTINGS_VOICE_NOTTRANSMITTING)).x);
        settingsRowLabel(langGetText(STR_DLGSETTINGS_VOICE_LEVEL));
        barWidth = settingsRowValueWidth() - wordW - ImGui::GetStyle().ItemSpacing.x;
        if (barWidth < ImGui::GetFontSize() * 4.0f) barWidth = ImGui::GetFontSize() * 4.0f;
    } else {
        ImGui::TextUnformatted(langGetText(STR_DLGSETTINGS_VOICE_LEVEL));
        ImGui::SameLine();
    }
    ImGui::ProgressBar(voiceGetInputMeter(), ImVec2(barWidth, 0.0f));
    ImGui::SameLine();
    /* Spelt out both ways rather than a colour that only means something
       to players who can tell the two greens apart. */
    if (voiceIsTransmitting()) {
        ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.4f, 1.0f), "%s",
                           langGetText(STR_DLGSETTINGS_VOICE_TRANSMITTING));
    } else {
        ImGui::TextDisabled("%s",
                            langGetText(STR_DLGSETTINGS_VOICE_NOTTRANSMITTING));
    }
}

extern "C" void imguiSettingsVoiceMicTest(float barWidth) {
    /* Records first and plays back after, rather than monitoring live:
       on laptop speakers a live monitor is a feedback loop that howls.
       Scoped, because the cancel shares its label with the buttons the
       in-game overlay puts in this same window. */
    ImGui::PushID("voiceMicTest");
    VoiceMicTestState micTest = voiceMicTestGetState();
    /* In the Settings rows the button, and while it runs the Cancel, the
       word and the bar, sit in the control column, the bar taking what the
       other two leave of it. */
    const bool rows = settingsRowsActive();
    if (rows) {
        settingsRowValueOnly();
        if (micTest != VOICE_MICTEST_IDLE) {
            const ImGuiStyle &st = ImGui::GetStyle();
            const float wordW = SDL_max(
                ImGui::CalcTextSize(langGetText(STR_DLGSETTINGS_VOICE_MICTEST_RECORDING)).x,
                ImGui::CalcTextSize(langGetText(STR_DLGSETTINGS_VOICE_MICTEST_PLAYING)).x);
            barWidth = settingsRowValueWidth() -
                       settingsRowButtonWidth(langGetText(STR_CANCEL)) -
                       wordW - st.ItemSpacing.x * 2.0f;
            if (barWidth < ImGui::GetFontSize() * 3.0f) barWidth = ImGui::GetFontSize() * 3.0f;
        }
    }
    if (micTest == VOICE_MICTEST_IDLE) {
        if (ImGui::Button(langGetText(STR_DLGSETTINGS_VOICE_LOOPBACK))) {
            voiceMicTestStart();
        }
    } else {
        if (ImGui::Button(langGetText(STR_CANCEL))) {
            voiceMicTestCancel();
        }
        ImGui::SameLine();
        ImGui::TextUnformatted(
            langGetText(micTest == VOICE_MICTEST_RECORDING
                            ? STR_DLGSETTINGS_VOICE_MICTEST_RECORDING
                            : STR_DLGSETTINGS_VOICE_MICTEST_PLAYING));
        ImGui::SameLine();
        ImGui::ProgressBar(voiceMicTestProgress(), ImVec2(barWidth, 0.0f));
    }
    ImGui::PopID();
}
#endif

/* -------------------------------------------------------
 * Display tab — the display controls shared by the pre-game dialog
 * and the in-game overlay: frame rate, window size, UI scale, full
 * screen, letterbox and the map HUD panels.  Frame rate and
 * letterbox apply in both; window size and UI scale only apply
 * in-game (ctx->inGame), and their results are returned via
 * ctx->pendingZoom / ctx->wantAtlasRebuild for the in-game shell to
 * apply after the frame, the full screen pick likewise via
 * ctx->pendingFullScreen.  The skin's settings are on the Skin tab.
 * ------------------------------------------------------- */
#if IMGUI_SETTINGS_3D_TAB
/* How ground out of sight and the focus blur are drawn in the 3D view, under
   a heading of their own in its section. A control that does nothing at the
   chosen quality is shown but cannot be changed, and says which it needs. */
static void view3dSightAndFocus() {
    /* What the quality draws: these need post-processing, and the focus
       blurs by distance are drawn at Ultra and in Custom alone. At Medium and
       High a saved one is drawn as the blur at the top and bottom of the
       picture and shows here as that; the saved choice stays as it is, for
       Ultra to draw again. */
    Scene3dDetail detail;
    gameFrontView3dDetailInEffect(&detail);
    bool finished = detail.finish != 0;
    settingsRowHeading(langGetText(STR_DLG3D_SIGHT_HEADING));

    int dim = gameFrontView3dSightDim;
    settingsRowLabel(langGetText(STR_DLG3D_SIGHT_DIM),
                     langGetText(STR_DLG3D_SIGHT_DIM_TIP));
    if (ImGui::SliderInt("##view3dSightDim", &dim, 0, 100, "%d%%",
                         ImGuiSliderFlags_AlwaysClamp)) {
        gameFrontView3dSightDim = dim;
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) gameFrontSaveCurrentPrefs();
    settingsRowTip(langGetText(STR_DLG3D_SIGHT_DIM_TIP));

    ImGui::BeginDisabled(!finished);
    const char *blurTip = langGetText(finished ? STR_DLG3D_SIGHT_BLUR_TIP
                                               : STR_DLG3D_NEEDS_POST);
    int blur = gameFrontView3dSightBlur;
    settingsRowLabel(langGetText(STR_DLG3D_SIGHT_BLUR), blurTip);
    if (ImGui::SliderInt("##view3dSightBlur", &blur, 0,
                         VIEW3D_SIGHT_BLUR_MAX, "%d%%",
                         ImGuiSliderFlags_AlwaysClamp)) {
        gameFrontView3dSightBlur = blur;
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) gameFrontSaveCurrentPrefs();
    settingsRowTip(blurTip);
    bool line = (bool)gameFrontView3dSightLine;
    if (settingsRowCheckbox(langGetText(STR_DLG3D_SIGHT_LINE), &line,
                            langGetText(finished ? STR_DLG3D_SIGHT_LINE_TIP
                                                 : STR_DLG3D_NEEDS_POST))) {
        gameFrontView3dSightLine = line;
        gameFrontSaveCurrentPrefs();
    }
    ImGui::EndDisabled();

    ImGui::BeginDisabled(!finished);
    const char *kinds[] = { langGetText(STR_DLG3D_FOCUS_TOP_BOTTOM),
                            langGetText(STR_DLG3D_LEVEL_OFF),
                            langGetText(STR_DLG3D_FOCUS_DISTANCE),
                            langGetText(STR_DLG3D_FOCUS_BAND),
                            langGetText(STR_DLG3D_FOCUS_CLOSE) };
    const char *focusTip = langGetText(finished ? STR_DLG3D_FOCUS_TIP
                                                : STR_DLG3D_NEEDS_POST);
    /* The kind drawn at a strength of its own, so a strength of 0 does not
       show as Off and grey the slider that undoes it. */
    int kind = finished ? (int)scene3dDetailFocusDrawn(
                              &detail, (uint32_t)gameFrontView3dFocusBlur, 1.0f)
                        : gameFrontView3dFocusBlur;
    settingsRowLabel(langGetText(STR_DLG3D_FOCUS), focusTip);
    if (ImGui::BeginCombo("##view3dFocusBlur", kinds[kind])) {
        for (int k = 0; k < VIEW3D_FOCUS_KINDS; k++) {
            /* A kind the quality does not draw is listed but cannot be
               picked, with the reason. */
            bool can = (int)scene3dDetailFocusDrawn(&detail, (uint32_t)k,
                                                    1.0f) == k;
            ImGui::BeginDisabled(!can);
            if (ImGui::Selectable(kinds[k], k == kind) && k != kind) {
                gameFrontView3dFocusBlur = k;
                gameFrontSaveCurrentPrefs();
            }
            if (k == kind) ImGui::SetItemDefaultFocus();
            ImGui::EndDisabled();
            if (!can) {
                settingsRowTip(langGetText(STR_DLG3D_FOCUS_NEEDS), nullptr,
                               true);
            }
        }
        ImGui::EndCombo();
    }
    settingsRowTip(focusTip);
    ImGui::BeginDisabled(kind == VIEW3D_FOCUS_OFF);
    const char *strengthTip = langGetText(finished ? STR_DLG3D_FOCUS_STRENGTH_TIP
                                                   : STR_DLG3D_NEEDS_POST);
    int strength = gameFrontView3dFocusStrength;
    settingsRowLabel(langGetText(STR_DLG3D_FOCUS_STRENGTH), strengthTip, 1);
    if (ImGui::SliderInt("##view3dFocusStrength", &strength, 0,
                         VIEW3D_FOCUS_STRENGTH_MAX, "%d%%",
                         ImGuiSliderFlags_AlwaysClamp)) {
        gameFrontView3dFocusStrength = strength;
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) gameFrontSaveCurrentPrefs();
    settingsRowTip(strengthTip);
    ImGui::EndDisabled();
    ImGui::EndDisabled();

    /* The skin's values are only a recommendation, which the player
     * may take as their own. */
    View3dSkinValues skin;
    gameFrontView3dSkinValues(&skin);
    if (skin.named != 0) {
        char said[256];
        size_t at = 0;
        said[0] = '\0';
        if (skin.named & VIEW3D_SKIN_SIGHT_DIM) {
            MessageArgs args;
            SDL_zero(args);
            args.number = skin.sightDim;
            at = SDL_strlcpy(said, langGetTextFmt(STR_DLG3D_SKIN_VALUES_DIM, &args),
                             sizeof(said));
        }
        if ((skin.named & VIEW3D_SKIN_SIGHT_BLUR) && at < sizeof(said)) {
            MessageArgs args;
            SDL_zero(args);
            args.number = skin.sightBlur;
            at += (size_t)SDL_snprintf(said + at, sizeof(said) - at, "%s%s",
                                       at ? ", " : "",
                                       langGetTextFmt(STR_DLG3D_SKIN_VALUES_BLUR,
                                                      &args));
        }
        if ((skin.named & VIEW3D_SKIN_FOCUS_BLUR) && at < sizeof(said)) {
            MessageArgs args;
            SDL_zero(args);
            SDL_utf8strlcpy(args.string1, kinds[skin.focusBlur],
                            sizeof(args.string1));
            at += (size_t)SDL_snprintf(said + at, sizeof(said) - at, "%s%s",
                                       at ? ", " : "",
                                       langGetTextFmt(STR_DLG3D_SKIN_VALUES_FOCUS,
                                                      &args));
        }
        if ((skin.named & VIEW3D_SKIN_FOCUS_STRENGTH) && at < sizeof(said)) {
            MessageArgs args;
            SDL_zero(args);
            args.number = skin.focusStrength;
            SDL_snprintf(said + at, sizeof(said) - at, "%s%s", at ? ", " : "",
                         langGetTextFmt(STR_DLG3D_SKIN_VALUES_STRENGTH, &args));
        }
        char tip[512];
        SDL_snprintf(tip, sizeof(tip), "%s %s. %s",
                     langGetText(STR_DLG3D_SKIN_VALUES_NAMED), said,
                     langGetText(STR_DLG3D_SKIN_VALUES_TIP));
        settingsRowLabel(langGetText(STR_DLG3D_SKIN_VALUES), tip);
        if (ImGui::Button(langGetText(STR_DLG3D_SKIN_VALUES_USE))) {
            if (skin.named & VIEW3D_SKIN_SIGHT_DIM) {
                gameFrontView3dSightDim = skin.sightDim;
            }
            if (skin.named & VIEW3D_SKIN_SIGHT_BLUR) {
                gameFrontView3dSightBlur = skin.sightBlur;
            }
            if (skin.named & VIEW3D_SKIN_FOCUS_BLUR) {
                gameFrontView3dFocusBlur = skin.focusBlur;
            }
            if (skin.named & VIEW3D_SKIN_FOCUS_STRENGTH) {
                gameFrontView3dFocusStrength = skin.focusStrength;
            }
            gameFrontSaveCurrentPrefs();
        }
        settingsRowTip(tip);
    }
}
#endif

/* The full screen map's panel settings: how see-through the newswire, the
 * builder tools and the status panel are drawn, and the newswire's auto-hide.
 * The desktop's full screen map and the touch layout's full screen read
 * the same four settings; touchLayout picks the transparency tooltips, since
 * the builder tools and the status panel sit in different places there.
 * Each slider is applied as it moves so the panel changes under it, and
 * written to the preferences once it is let go. The web shows none of
 * them. */
#if !defined(__EMSCRIPTEN__)
static void renderFullScreenPanelSettings(bool touchLayout) {
    int trans = sdl3DrawGetNewswireTransparency();
    settingsRowLabel(langGetText(STR_DLGSETTINGS_NEWS_TRANSPARENCY),
                     langGetText(STR_DLGSETTINGS_NEWS_TRANSPARENCY_TIP));
    if (ImGui::SliderInt("##newstransparency",
                         &trans, 0, OVERVIEW_HUD_TRANSPARENCY_MAX,
                         "%d%%")) {
        sdl3DrawSetNewswireTransparency(trans);
    }
    settingsRowTip(langGetText(STR_DLGSETTINGS_NEWS_TRANSPARENCY_TIP));
    if (ImGui::IsItemDeactivatedAfterEdit()) gameFrontSaveCurrentPrefs();

    bool autoHide = sdl3DrawGetNewswireAutoHide();
    if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_NEWS_AUTOHIDE),
                            &autoHide,
                            langGetText(STR_DLGSETTINGS_NEWS_AUTOHIDE_TIP))) {
        sdl3DrawSetNewswireAutoHide(autoHide);
        gameFrontSaveCurrentPrefs();
    }

    int buildTrans = sdl3DrawGetBuildPanelTransparency();
    const char *buildTip = langGetText(touchLayout
                                           ? STR_DLGSETTINGS_BUILD_TRANSPARENCY_TOUCH_TIP
                                           : STR_DLGSETTINGS_BUILD_TRANSPARENCY_TIP);
    settingsRowLabel(langGetText(STR_DLGSETTINGS_BUILD_TRANSPARENCY), buildTip);
    if (ImGui::SliderInt("##buildtransparency",
                         &buildTrans, 0, OVERVIEW_HUD_TRANSPARENCY_MAX,
                         "%d%%")) {
        sdl3DrawSetBuildPanelTransparency(buildTrans);
    }
    settingsRowTip(buildTip);
    if (ImGui::IsItemDeactivatedAfterEdit()) gameFrontSaveCurrentPrefs();

    int statusTrans = sdl3DrawGetStatusPanelTransparency();
    const char *statusTip = langGetText(touchLayout
                                            ? STR_DLGSETTINGS_STATUS_TRANSPARENCY_TOUCH_TIP
                                            : STR_DLGSETTINGS_STATUS_TRANSPARENCY_TIP);
    settingsRowLabel(langGetText(STR_DLGSETTINGS_STATUS_TRANSPARENCY), statusTip);
    if (ImGui::SliderInt("##statustransparency",
                         &statusTrans, 0, OVERVIEW_HUD_TRANSPARENCY_MAX,
                         "%d%%")) {
        sdl3DrawSetStatusPanelTransparency(statusTrans);
    }
    settingsRowTip(statusTip);
    if (ImGui::IsItemDeactivatedAfterEdit()) gameFrontSaveCurrentPrefs();
}
#endif

extern "C" void imguiSettingsRenderDisplayTab(SettingsRenderCtx *ctx) {
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
    /* ---- Window: windowed, full screen, or full screen at a resolution ----
       Its full screen flag goes out through ctx->pendingFullScreen, as the
       Full Screen tick's did, and its kind is set on the window after the
       frame (imguiDisplayModeApplyPending). */
    imguiDisplayModeGroup(ctx);
#endif

    /* ---- Frame rate — desktop only ---- The browser paces the web game and
       the mobile game loops keep their own pace, so the choice does nothing
       there and is left out. A pick applies at once in a game, and is
       written to the preferences as it is made. */
#if !defined(__EMSCRIPTEN__) && !BOLO_MOBILE
    if (!uiModeIsTablet()) {
        const int frCount = 4;
        const char *frLabels[frCount] = {
            langGetText(STR_FRAMELIMIT_MATCH_DISPLAY),
            "60",
            "30",
            langGetText(STR_FRAMELIMIT_UNLIMITED),
        };
        const int frValues[frCount] = { FRAME_LIMIT_DISPLAY, FRAME_LIMIT_60,
                                        FRAME_LIMIT_30, FRAME_LIMIT_UNLIMITED };
        /* A value that is none of the four shows as Match display. */
        int curFrIdx = 0;
        for (int i = 0; i < frCount; i++) {
            if (frameRate == frValues[i]) { curFrIdx = i; break; }
        }
        /* The help line on the name and on the picker, as the other rows
           have their tips. The picker takes the rows' shared width. */
        const char *frHelp = langGetText(STR_FRAMELIMIT_HELP);
        settingsRowLabel(langGetText(STR_DLGSYSINFO_FRAMERATE), frHelp);
        if (ImGui::BeginCombo("##framerate", frLabels[curFrIdx])) {
            for (int i = 0; i < frCount; i++) {
                bool selected = (curFrIdx == i);
                if (ImGui::Selectable(frLabels[i], selected) && i != curFrIdx) {
                    windowSetFrameRate(frValues[i], ctx->inGame);
                    gameFrontSaveCurrentPrefs();
                }
            }
            ImGui::EndCombo();
        }
        settingsRowTip(frHelp);
    }
#endif

    /* The web canvas follows the page, so it has no window size to pick. */
#ifndef __EMSCRIPTEN__
    /* ---- Window size — desktop, in-game only ---- */
    if (ctx->inGame && !uiModeIsTablet()) {
        const char *zoomLabels[] = {
            langGetText(STR_MENU_NORMAL),
            langGetText(STR_MENU_DOUBLE),
            langGetText(STR_MENU_TRIPLE),
            langGetText(STR_MENU_QUAD),
            langGetText(STR_MENU_CUSTOM_RESIZABLE),
        };
        BYTE zoomValues[] = { ZOOM_FACTOR_NORMAL, ZOOM_FACTOR_DOUBLE, ZOOM_FACTOR_TRIPLE, ZOOM_FACTOR_QUAD, ZOOM_FACTOR_CUSTOM };
#if BOLO_MOBILE
        /* A mobile window cannot be resized, so Custom (resizable) is left
           off the tablets' desktop layout; it would only pick the zoom that
           fits. */
        const int zoomCount = 4;
#else
        const int zoomCount = 5;
#endif
        int curZoomIdx = 0;
        for (int i = 0; i < zoomCount; i++) {
            if (zoomFactor == zoomValues[i]) { curZoomIdx = i; break; }
        }
        settingsRowLabel(langGetText(STR_DLGSETTINGS_WINDOWSIZE));
        if (ImGui::BeginCombo("##windowsize", zoomLabels[curZoomIdx])) {
            for (int i = 0; i < zoomCount; i++) {
                bool selected = (curZoomIdx == i);
                if (ImGui::Selectable(zoomLabels[i], selected)) {
                    ctx->pendingZoom = (unsigned char)zoomValues[i];
                }
            }
            ImGui::EndCombo();
        }
    }
#endif

    /* ---- UI scale — desktop, in-game only, not Steam Deck ---- */
    if (ctx->inGame && !uiModeIsTablet() && !uiModeIsSteamDeck()) {
        const char *scaleLabels[] = {
            langGetText(STR_DLGSETTINGS_UISCALE_AUTO),
            langGetText(STR_DLGSETTINGS_UISCALE_SMALL),
            langGetText(STR_DLGSETTINGS_UISCALE_MEDIUM),
            langGetText(STR_DLGSETTINGS_UISCALE_LARGE),
        };
        int usIdx = (int)uiUiScaleGet();
        if (usIdx < 0 || usIdx > 3) usIdx = 0;
        settingsRowLabel(langGetText(STR_DLGSETTINGS_UISCALE));
        if (ImGui::BeginCombo("##uiscale", scaleLabels[usIdx])) {
            for (int i = 0; i < 4; i++) {
                bool sel = (usIdx == i);
                if (ImGui::Selectable(scaleLabels[i], sel) && i != usIdx) {
                    uiUiScaleSet((UiScalePref)i);
                    gameFrontSaveCurrentPrefs();
                    ctx->wantAtlasRebuild = true;
                }
            }
            ImGui::EndCombo();
        }
    }

    /* On mobile only the tablets' desktop layout has the classic screen
       these settings shape; the touch layout leaves them out, as before. */
    if (!BOLO_MOBILE || !uiModeIsTablet()) {
    settingsRowHeading(langGetText(STR_DLGSETTINGS_FULLSCREEN));
#if BOLO_MOBILE
    /* ---- Full screen, the tablets' ---- A mobile window always fills the
       screen, so the choice is the full screen map or the classic screen, as
       the desktop's is in a game. The tick reads the preference and is applied
       after the frame, like the desktop's: in a game it brings the map up or
       takes it down, outside one it is the choice the next game opens with. */
    {
        bool fs = (bool)gameFrontFullScreen;
        if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_FULLSCREEN), &fs,
                                langGetText(STR_DLGSETTINGS_FULLSCREEN_IPAD_TIP))) {
            ctx->pendingFullScreen = fs ? 1 : 0;
        }
    }
#endif
    /* The desktop's full screen choice is the Window group at the top of
       the tab (imguiDisplayModeGroup). */

    /* ---- Letterbox bars ---- */
    {
        bool lb = (bool)letterboxBarsGray;
        if (settingsRowCheckbox(langGetText(STR_MENU_LETTERBOX_GRAY), &lb,
                                "Fill the fullscreen border bars with gray "
                                "instead of black (when your monitor's aspect "
                                "ratio differs from the game).")) {
            windowLetterboxBarsGray_toggle();
        }
    }

#if !defined(__EMSCRIPTEN__)
    /* ---- The full screen map's HUD panels ---- These follow the map view
       they belong to: desktop and Deck here, and the iOS touch layout's own
       full screen below. */
    if (!uiModeIsTablet()) renderFullScreenPanelSettings(false);
#endif

    /* ---- The simplified view ---- Both surfaces it covers are desktop and
       Deck, the same as the map view settings above, so it follows their
       tablet test.  Each tick is applied and written as it is clicked: the
       views read the setting every frame, so the change shows at once. */
    if (!uiModeIsTablet()) {
        settingsRowHeading(langGetText(STR_DLGSETTINGS_MAPVIEW));

        /* The short name for the column; the full sentence opens the tip. */
        bool simple = gfxGetSimplifiedZoomOut();
        if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_SIMPLEZOOM_SHORT),
                                &simple,
                                langGetText(STR_DLGSETTINGS_SIMPLEZOOM), 0,
                                langGetText(STR_DLGSETTINGS_SIMPLEZOOM_TIP))) {
            gfxSetSimplifiedZoomOut(simple);
            gameFrontSaveCurrentPrefs();
        }

        /* Set in and disabled under its parent: with the simplified view
           off there is nothing for it to hold back, and the tick would read
           as a second, independent switch. */
        ImGui::BeginDisabled(!simple);
        bool overviewOnly = gfxGetSimplifiedOverviewOnly();
        if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_SIMPLEZOOM_OVERVIEW),
                                &overviewOnly,
                                langGetText(STR_DLGSETTINGS_SIMPLEZOOM_OVERVIEW_TIP),
                                1)) {
            gfxSetSimplifiedOverviewOnly(overviewOnly);
            gameFrontSaveCurrentPrefs();
        }
        ImGui::EndDisabled();
    }
    }

#if BOLO_MOBILE
    /* ---- Full screen, the touch layout's ---- The map fills the screen with
       the controls over it (sdl3DrawIsTabletMapFullScreen). The tick reads
       the preference, since an iOS window is full screen whatever it says,
       and is applied after the frame like the desktop's, where it becomes the
       flag and, in a game, brings the map up. */
    if (uiModeIsTablet()) {
        settingsRowHeading(langGetText(STR_DLGSETTINGS_FULLSCREEN));
        bool fs = (bool)gameFrontFullScreen;
        if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_FULLSCREEN), &fs,
                                langGetText(STR_DLGSETTINGS_FULLSCREEN_TOUCH_TIP))) {
            ctx->pendingFullScreen = fs ? 1 : 0;
        }
        renderFullScreenPanelSettings(true);
    }
#endif
}

/* -------------------------------------------------------
 * Skin tab — the skin picker and the settings for how its art is drawn:
 * tile detail, animation smoothness, texture filter and fog of war style.
 * Shared by the pre-game dialog and the in-game overlay, and shown on
 * every platform.  A skin or tile detail pick needs the tile sheet and
 * sound set rebuilt, which the shell does after the frame off
 * ctx->wantSkinReload.
 * ------------------------------------------------------- */
extern "C" void imguiSettingsRenderSkinTab(SettingsRenderCtx *ctx) {
    /* ---- Skin ---- */
    settingsRowHeading(langGetText(STR_DLGSETTINGS_SKIN));
    {
        /* The player's choice, not what loaded, so a skin whose files are
           not there right now still shows as picked.  Copied, not aliased:
           skinSetActive() below rewrites the registry's own copy of the
           requested id. */
        char activeId[SKIN_ID_MAX];
        skinCopyRequested(activeId, sizeof(activeId));

        /* The shut combo shows the active skin's name, which views it
           changes and the source from the id's prefix.  No id is the
           built-in assets, which have no source to name. */
        char preview[SKIN_NAME_MAX + 96];
        skinChosenName(activeId, preview, sizeof(preview));
        {
            char tag[96];
            skinRowTag(skinChosenContent(activeId),
                       activeId[0] != '\0'
                           ? skinKindLabel(skinKindFromId(activeId)) : nullptr,
                       tag, sizeof(tag));
            if (tag[0] != '\0') {
                SDL_strlcat(preview, " ", sizeof(preview));
                SDL_strlcat(preview, tag, sizeof(preview));
            }
        }

        const bool workshopChanged = skinWorkshopEdge(activeId, ctx);

#if defined(WINBOLO_SCENE3D)
        /* The 3D turntable of the skin highlighted in the picker
           (settings_skin_turntable.h), where the 3D view can be drawn: in
           the control column under the tile strip, where the picker's open
           list never covers it. The skin highlighted is the picker's row
           under the pointer, or the one its keyboard or controller focus is
           on, while the list is open, and otherwise the skin the game
           draws. */
        const bool turntable = settingsSkinTurntableAvailable();
        const char *hoveredId = nullptr, *hoveredPath = nullptr;
        const char *focusedId = nullptr, *focusedPath = nullptr;
#endif
        settingsRowLabel(langGetText(STR_DLGSETTINGS_SKIN));
        if (ImGui::BeginCombo("##skin", preview)) {
            if (!s_skinPopupWasOpen || workshopChanged) {
                s_skinPopupWasOpen = true;
                skinScanRows();
            }

            /* -1 is the Default row, which has no id and no source.  An
               active skin deleted since it was picked is not in the rows
               either, and lands here too. */
            int cur = -1;
            for (int i = 0; i < (int)s_skinRows.size(); i++) {
                if (strcmp(s_skinRows[(size_t)i].id, activeId) == 0) {
                    cur = i;
                    break;
                }
            }

            char tag[96];
            /* Default first: clears back to the built-in assets. */
            skinRowTag(SKIN_CONTENT_BOTH, nullptr, tag, sizeof(tag));
            if (ImGui::Selectable(
                    langGetText(STR_DLGSKIN_DEFAULT), activeId[0] == '\0',
                    ImGuiSelectableFlags_None,
                    ImVec2(skinRowWidth(langGetText(STR_DLGSKIN_DEFAULT), tag),
                           0.0f)) &&
                activeId[0] != '\0') {
                skinPickDefault(ctx);
            }
#if defined(WINBOLO_SCENE3D)
            if (ImGui::IsItemHovered()) { hoveredId = ""; hoveredPath = ""; }
            if (ImGui::IsItemFocused()) { focusedId = ""; focusedPath = ""; }
#endif
            skinRowDrawTag(tag);
            for (int i = 0; i < (int)s_skinRows.size(); i++) {
                const SkinEntry &e = s_skinRows[(size_t)i];
                bool sel = (cur == i);
                /* A pending row says what it is waiting on instead of naming
                   its source — it has no folder to be a source yet. */
                skinRowTag(e.content,
                           e.pending ? langGetText(STR_DLGSKIN_DOWNLOADING)
                                     : skinKindLabel(e.kind),
                           tag, sizeof(tag));
                ImGui::PushID(i);
                ImGui::BeginDisabled(e.pending);
                if (ImGui::Selectable(e.displayName, sel,
                                      ImGuiSelectableFlags_None,
                                      ImVec2(skinRowWidth(e.displayName, tag),
                                             0.0f)) &&
                    strcmp(e.id, activeId) != 0) {
                    skinPick(e.id, activeId, ctx);
                }
#if defined(WINBOLO_SCENE3D)
                if (ImGui::IsItemHovered()) { hoveredId = e.id; hoveredPath = e.path; }
                if (ImGui::IsItemFocused()) { focusedId = e.id; focusedPath = e.path; }
#endif
                skinRowDrawTag(tag);
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::EndCombo();
        } else {
            s_skinPopupWasOpen = false;
        }
        if (s_skinLoadFailed) {
            const ImVec4 errColour(1.0f, 0.4f, 0.4f, 1.0f);
            settingsRowNote(langGetText(STR_DLGSKIN_LOADERR), &errColour);
        }

        /* Name / author / notes off the active skin's skin.ini.  Default has
           no source, and three "N/A" rows say nothing, so show none. */
        SkinSource *src = skinGetActiveSource();
        if (src != nullptr) {
            SkinInfo info;
            const char *na = langGetText(STR_DLGSKIN_NA);
            skinSourceReadIni(src, &info);
            settingsRowLabel(langGetText(STR_DLGSKIN_NAME_LBL));
            ImGui::TextUnformatted(info.name[0] != '\0' ? info.name : na);
            settingsRowLabel(langGetText(STR_DLGSKIN_AUTHOR_LBL));
            ImGui::TextUnformatted(info.author[0] != '\0' ? info.author : na);
            /* Notes can run long: wrapped inside the control column. */
            settingsRowLabel(langGetText(STR_DLGSKIN_NOTES_LBL));
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + settingsRowValueWidth());
            ImGui::TextUnformatted(info.notes[0] != '\0' ? info.notes : na);
            ImGui::PopTextWrapPos();

            /* Unlike the three above, no row at all when the author did not
               name a filter — an "N/A" recommendation says nothing.  The
               name is the same word the Texture filter dropdown below uses.
               Shown only; the player's own setting is what applies. */
            const char *recName = nullptr;
            switch (info.recommendedFilter) {
                case SKIN_FILTER_NEAREST:
                    recName = langGetText(STR_DLGSKIN_TEXFILTER_NEAREST);
                    break;
                case SKIN_FILTER_LINEAR:
                    recName = langGetText(STR_DLGSKIN_TEXFILTER_LINEAR);
                    break;
                case SKIN_FILTER_PIXELART:
                    recName = langGetText(STR_DLGSKIN_TEXFILTER_PIXELART);
                    break;
                default:
                    break;
            }
            if (recName != nullptr) {
                settingsRowLabel(langGetText(STR_DLGSKIN_RECFILTER_LBL));
                ImGui::TextUnformatted(recName);
            }
        }

        /* Sample of the sheet that is live right now.  The tiles reload
           after the frame, so the strip trails a selection by a frame. */
        auto drawTileStrip = []() {
            static const struct { int x, y; } previewTiles[] = {
                { TANK_SELF_0_X,  TANK_SELF_0_Y  },
                { TANK_SELF_1_X,  TANK_SELF_1_Y  },
                { TANK_SELF_2_X,  TANK_SELF_2_Y  },
                { TANK_SELF_3_X,  TANK_SELF_3_Y  },
                { TANK_SELF_4_X,  TANK_SELF_4_Y  },
                { TANK_SELF_5_X,  TANK_SELF_5_Y  },
                { TANK_SELF_6_X,  TANK_SELF_6_Y  },
                { TANK_SELF_7_X,  TANK_SELF_7_Y  },
                { TANK_SELF_8_X,  TANK_SELF_8_Y  },
                { TANK_SELF_9_X,  TANK_SELF_9_Y  },
                { TANK_SELF_10_X, TANK_SELF_10_Y },
                { TANK_SELF_11_X, TANK_SELF_11_Y },
                { TANK_SELF_12_X, TANK_SELF_12_Y },
                { TANK_SELF_13_X, TANK_SELF_13_Y },
                { TANK_SELF_14_X, TANK_SELF_14_Y },
                { TANK_SELF_15_X, TANK_SELF_15_Y },
                { BASE_GOOD_X,    BASE_GOOD_Y    },
                { PILL_GOOD15_X,  PILL_GOOD15_Y  },
                { GRASS_X,        GRASS_Y        },
                { ROAD_CROSS_X,   ROAD_CROSS_Y   },
                { SWAMP_X,        SWAMP_Y        },
            };
            const int n = (int)(sizeof(previewTiles) / sizeof(previewTiles[0]));
            /* Kept inside the control column at their full size: the strip
               breaks onto a second line rather than shrink the tiles below
               their own pixels. */
            const float tileW = ImGui::GetTextLineHeight() + 1.0f;
            int perLine = (int)((settingsRowValueWidth() + 1.0f) / tileW);
            if (perLine < 1) perLine = 1;
            for (int i = 0; i < n; i++) {
                if (i % perLine == 0) {
                    settingsRowValueOnly();
                } else {
                    ImGui::SameLine(0.0f, 1.0f);
                }
                imguiDrawTileIcon(previewTiles[i].x, previewTiles[i].y);
            }
        };

        drawTileStrip();
#if defined(WINBOLO_SCENE3D)
        if (turntable) {
            /* The list opens with its focus on its first row, which the
               player has not chosen: the focus counts once it has moved. */
            static char s_firstFocus[SKIN_ID_MAX];
            static bool s_haveFirstFocus = false, s_focusMoved = false;
            if (!s_skinPopupWasOpen) {
                s_haveFirstFocus = false;
                s_focusMoved = false;
            } else if (focusedId != nullptr && !s_focusMoved) {
                if (!s_haveFirstFocus) {
                    SDL_strlcpy(s_firstFocus, focusedId, sizeof(s_firstFocus));
                    s_haveFirstFocus = true;
                } else if (strcmp(s_firstFocus, focusedId) != 0) {
                    s_focusMoved = true;
                }
            }
            if (!s_focusMoved) {
                focusedId = nullptr;
                focusedPath = nullptr;
            }
            const char *rowId = hoveredId != nullptr ? hoveredId : focusedId;
            const char *rowPath = hoveredId != nullptr ? hoveredPath : focusedPath;
            settingsRowValueOnly();
            settingsSkinTurntable(rowId, rowPath);
        }
#endif

#if !BOLO_MOBILE
        /* A phone has no file manager to open the folder in: skins reach it
           by other means, so the button is left off, as the folder pickers
           are. */
        settingsRowValueOnly();
        if (ImGui::Button(langGetText(STR_DLGSKIN_OPENFOLDER))) {
            /* SDL_GetPrefPath already ends in a separator. */
            const char *prefDir = SDL_GetPrefPath("WinBolo", "WinBolo");
            if (prefDir != nullptr) {
                char dir[SKIN_PATH_MAX];
                char url[SKIN_PATH_MAX + 16];
                SDL_snprintf(dir, sizeof(dir), "%sskins", prefDir);
                SDL_free((void *)prefDir);
                SDL_CreateDirectory(dir);
                /* file:// wants forward slashes and an extra leading one for
                   a Windows "C:\..." path, giving "file:///C:/...". */
                SDL_snprintf(url, sizeof(url), "file://%s%s",
                             dir[0] == '/' ? "" : "/", dir);
                for (char *c = url; *c != '\0'; c++) {
                    if (*c == '\\') *c = '/';
                }
                imguiOpenUrl(url);
            }
        }
        imguiHandOnHover();
#endif

        /* Runtime check, not an #ifdef: the stub build answers false, so the
           button simply isn't there when Steam isn't running. Browsing the
           Workshop is on the Steam Workshop tab, beside what it installs. */
        if (steam_workshop_available()) {
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
            /* Publishing is for a skin the player put in their own folder and
               that actually loaded: the built-in art has no files to send, a
               Workshop skin belongs to whoever published it, and a skin that
               failed to load has no source to draw a preview from. */
            const char *reqId = skinGetRequested();
            const bool  canPublish =
                reqId != nullptr && reqId[0] != '\0' &&
                skinKindFromId(reqId) == SKIN_KIND_USER &&
                skinGetActiveSource() != nullptr;
            /* Another item still uploading refuses this skin. The picked
               skin's path is known here only when it is the skin the window
               last opened on; for any other skin "" is asked, which is busy
               while any upload runs. */
            const bool  publishBusy =
                canPublish &&
                workshopPublishBusyFor(strcmp(reqId, s_skinPublishReqId) == 0
                                           ? s_skinPublishPath
                                           : "");

            /* Its own line in the control column: beside Open skins folder
               the pair would run past the column's edge. */
            settingsRowValueOnly();
            ImGui::BeginDisabled(!canPublish || publishBusy);
            if (ImGui::Button(langGetText(STR_DLGSKIN_PUBLISH))) {
                /* The picker's rows only live while its combo is open, so the
                   skin's path on disk comes from a scan made here. */
                char path[SKIN_PATH_MAX];
                path[0] = '\0';
                int found = skinScanCount();
                if (found > 0) {
                    std::vector<SkinEntry> rows((size_t)found);
                    found = skinScan(rows.data(), found);
                    for (int i = 0; i < found; i++) {
                        if (strcmp(rows[(size_t)i].id, reqId) == 0) {
                            SDL_strlcpy(path, rows[(size_t)i].path,
                                        sizeof(path));
                            break;
                        }
                    }
                }
                /* No path is a skin that went away since it was picked; there
                   is nothing to publish, so the modal does not open. */
                if (path[0] != '\0') {
                    /* The window takes these only for a fresh start; on the
                       skin whose publish is still running it keeps the live
                       state instead. */
                    SkinInfo info;
                    skinSourceReadIni(skinGetActiveSource(), &info);
                    const char *name = info.name;
                    if (name[0] == '\0') {
                        const char *colon = strchr(reqId, ':');
                        name = (colon != nullptr) ? colon + 1 : reqId;
                    }
                    if (workshopPublishPrepare(path, name, info.notes,
                                               info.workshopId,
                                               info.workshopAuthor)) {
                        SDL_strlcpy(s_skinPublishPath, path,
                                    sizeof(s_skinPublishPath));
                        SDL_strlcpy(s_skinPublishReqId, reqId,
                                    sizeof(s_skinPublishReqId));
                        ImGui::OpenPopup(s_skinPublishSpec.popupId);
                    }
                }
            }
            ImGui::EndDisabled();
            imguiHandOnHover();
            /* A disabled item is not hovered as far as ImGui is concerned
               unless it is asked for, and the reason it is disabled is exactly
               what the player needs to read. */
            if ((!canPublish || publishBusy) &&
                ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled |
                                     ImGuiHoveredFlags_ForTooltip)) {
                ImGui::SetTooltip("%s",
                                  langGetText(canPublish
                                                  ? STR_DLGSKIN_PUBLISH_WORKING
                                                  : STR_DLGSKIN_PUBLISH_NEEDUSER));
            }

            workshopPublishDraw(&s_skinPublishSpec);
#endif  /* !BOLO_MOBILE && !__EMSCRIPTEN__ */
        }

        /* Tile detail.  A pick only shows once the sheet is rebuilt, so it
           asks for a skin reload the same way picking a skin does.  Nothing
           to choose between when the skin has no art above its base size,
           which is the common case: all three modes build the same sheet.
           tileLoaderGetDensityInfo caches on the source pointer, so asking
           every frame is a pointer compare, not a rescan. */
        {
            const char *detailLabels[] = {
                langGetText(STR_DLGSKIN_TILEDETAIL_CLASSIC),
                langGetText(STR_DLGSKIN_TILEDETAIL_MATCHZOOM),
                langGetText(STR_DLGSKIN_TILEDETAIL_HIGH),
            };
            int tdIdx = (int)gfxGetTileDetail();
            if (tdIdx < 0 || tdIdx > 2) tdIdx = 0;
            /* Each mode reads a different field of the scan: Match to zoom
               takes one density for the whole sheet (highestAll), High detail
               takes each sprite's own (so it is worth having as soon as any
               sprite is finer, which is what highestAny says).  A skin whose
               finer art covers only some sprites therefore has something to
               choose between, but not Match to zoom — that builds Classic's
               tiles. */
            const SkinDensityInfo *di =
                tileLoaderGetDensityInfo(skinGetActiveSource());
            bool allOneSize    = di->highestAny <= 1;
            bool zoomIsClassic = di->highestAll <= 1;

            ImGui::BeginDisabled(allOneSize);
            settingsRowLabel(langGetText(STR_DLGSKIN_TILEDETAIL),
                             allOneSize
                                 ? langGetText(STR_DLGSKIN_TILEDETAIL_ONESIZE_TIP)
                                 : nullptr);
            if (ImGui::BeginCombo("##tiledetail", detailLabels[tdIdx])) {
                for (int i = 0; i < 3; i++) {
                    bool sel = (tdIdx == i);
                    bool sameAsClassic = (!allOneSize && zoomIsClassic &&
                                          i == TILE_DETAIL_MATCH_ZOOM);
                    ImGui::BeginDisabled(sameAsClassic);
                    if (ImGui::Selectable(detailLabels[i], sel) && i != tdIdx) {
                        gfxSetTileDetail((GfxTileDetail)i);
                        gameFrontSaveCurrentPrefs();
                        ctx->wantSkinReload = true;
                    }
                    ImGui::EndDisabled();
                    /* A disabled item is not hovered as far as ImGui is
                       concerned unless it is asked for, and the reason it is
                       disabled is exactly what the player needs to read. */
                    if (sameAsClassic &&
                        ImGui::IsItemHovered(
                            ImGuiHoveredFlags_AllowWhenDisabled |
                            ImGuiHoveredFlags_ForTooltip)) {
                        ImGui::SetTooltip(
                            "%s",
                            langGetText(STR_DLGSKIN_TILEDETAIL_PARTIAL_TIP));
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::EndDisabled();
            if (allOneSize) {
                imguiHelpTooltip(langGetText(STR_DLGSKIN_TILEDETAIL_ONESIZE_TIP));
            }
        }

        /* Animation smoothness, and the shell override.  Both are read where
           a sprite's screen position is worked out, so a pick shows on the
           next frame with no sheet rebuild.  Neither is greyed by what the
           skin holds: this is about where a sprite is put on screen, not how
           much detail it has, and it shows at any zoom above 1 even with
           16x16 art. */
        {
            const char *smoothLabels[] = {
                langGetText(STR_DLGSKIN_ANIMSMOOTH_CLASSIC),
                langGetText(STR_DLGSKIN_ANIMSMOOTH_PIXEL),
                langGetText(STR_DLGSKIN_ANIMSMOOTH_SMOOTH),
            };
            int asIdx = (int)gfxGetAnimSmoothness();
            if (asIdx < 0 || asIdx > 2) asIdx = 0;

            settingsRowLabel(langGetText(STR_DLGSKIN_ANIMSMOOTH));
            if (ImGui::BeginCombo("##animsmooth", smoothLabels[asIdx])) {
                for (int i = 0; i < 3; i++) {
                    bool sel = (asIdx == i);
                    if (ImGui::Selectable(smoothLabels[i], sel) && i != asIdx) {
                        gfxSetAnimSmoothness((GfxAnimSmoothness)i);
                        gameFrontSaveCurrentPrefs();
                    }
                }
                ImGui::EndCombo();
            }

            /* Redundant once everything already moves smoothly, so it only
               appears in the other two modes. */
            if (gfxGetAnimSmoothness() != GFX_ANIM_SMOOTH) {
                bool ss = gfxGetSmoothShells();
                if (settingsRowCheckbox(langGetText(STR_DLGSKIN_SMOOTHSHELLS), &ss,
                                        nullptr, 1)) {
                    gfxSetSmoothShells(ss);
                    gameFrontSaveCurrentPrefs();
                }
            }
        }

        /* Texture filter.  Set on the sheet that is already there, so a
           pick shows on the next frame with no rebuild.  Not greyed by
           what the skin holds: it applies to whatever art is loaded. */
        {
            const char *filterLabels[] = {
                langGetText(STR_DLGSKIN_TEXFILTER_NEAREST),
                langGetText(STR_DLGSKIN_TEXFILTER_LINEAR),
                langGetText(STR_DLGSKIN_TEXFILTER_PIXELART),
            };
            int tfIdx = (int)gfxGetTextureFilter();
            if (tfIdx < 0 || tfIdx > 2) tfIdx = 0;

            /* What the active skin's author recommends, if anything, so the
               entry they named can say so.  The ini is cached after the
               first read, and a NULL source answers SKIN_FILTER_NONE, so
               reading it every frame costs a struct copy. */
            SkinInfo recInfo;
            skinSourceReadIni(skinGetActiveSource(), &recInfo);
            const int recFilter = recInfo.recommendedFilter;

            settingsRowLabel(langGetText(STR_DLGSKIN_TEXFILTER),
                             langGetText(STR_DLGSKIN_TEXFILTER_TIP));
            /* The closed combo shows the plain name: the tag belongs in the
               list, beside the entry it is about. */
            if (ImGui::BeginCombo("##texfilter", filterLabels[tfIdx])) {
                for (int i = 0; i < 3; i++) {
                    bool sel = (tfIdx == i);
                    char label[128];
                    if (i == recFilter) {
                        SDL_snprintf(label, sizeof(label), "%s %s",
                                     filterLabels[i],
                                     langGetText(STR_DLGSKIN_RECOMMENDED_TAG));
                    } else {
                        SDL_strlcpy(label, filterLabels[i], sizeof(label));
                    }
                    if (ImGui::Selectable(label, sel) && i != tfIdx) {
                        gfxSetTextureFilter((GfxTextureFilter)i);
                        gameFrontSaveCurrentPrefs();
                        sdl3DrawSetTilesScaleMode(
                            sdl3DrawScaleModeForFilter((GfxTextureFilter)i));
                    }
                }
                ImGui::EndCombo();
            }
            imguiHelpTooltip(langGetText(STR_DLGSKIN_TEXFILTER_TIP));
        }

        /* Fog of war style.  Read where each view washes its hidden squares,
           so a pick shows on the next frame with no rebuild of anything.  Not
           greyed by what the server allows: the wash is this client painting
           ground it is already being sent, and the pick changes the colour of
           that paint and nothing else. */
        {
            const char *fogLabels[FOG_STYLE_COUNT] = {
                langGetText(STR_DLGSKIN_FOGSTYLE_GREY),
                langGetText(STR_DLGSKIN_FOGSTYLE_DARK),
                langGetText(STR_DLGSKIN_FOGSTYLE_DARKROADS),
                langGetText(STR_DLGSKIN_FOGSTYLE_NONE),
            };
            const char *fogTips[FOG_STYLE_COUNT] = {
                langGetText(STR_DLGSKIN_FOGSTYLE_GREY_TIP),
                langGetText(STR_DLGSKIN_FOGSTYLE_DARK_TIP),
                langGetText(STR_DLGSKIN_FOGSTYLE_DARKROADS_TIP),
                langGetText(STR_DLGSKIN_FOGSTYLE_NONE_TIP),
            };
            int fsIdx = (int)gfxGetFogStyle();
            if (fsIdx < 0 || fsIdx >= FOG_STYLE_COUNT) fsIdx = 0;

            settingsRowLabel(langGetText(STR_DLGSKIN_FOGSTYLE),
                             langGetText(STR_DLGSKIN_FOGSTYLE_TIP));
            if (ImGui::BeginCombo("##fogstyle", fogLabels[fsIdx])) {
                for (int i = 0; i < FOG_STYLE_COUNT; i++) {
                    bool sel = (fsIdx == i);
                    if (ImGui::Selectable(fogLabels[i], sel) && i != fsIdx) {
                        gfxSetFogStyle((FogStyle)i);
                        gameFrontSaveCurrentPrefs();
                    }
                    /* One line each, on the entry it is about, so the list
                       says what it is offering without a tip per row in the
                       closed control. */
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                        ImGui::SetTooltip("%s", fogTips[i]);
                    }
                }
                ImGui::EndCombo();
            }
            imguiHelpTooltip(langGetText(STR_DLGSKIN_FOGSTYLE_TIP));

            /* None is the one entry a player could read as switching fog of
               war off, so it says plainly that it has not.  Read back from
               the store rather than from fsIdx above, which was taken before
               the combo and is a frame behind a pick made in it.  Wrapped and
               dimmed the way the other notes in this dialog are. */
            if (gfxGetFogStyle() == FOG_STYLE_NONE) {
                settingsRowNote(langGetText(STR_DLGSKIN_FOGSTYLE_NONE_NOTE));
            }
        }
    }
}

#if IMGUI_SETTINGS_3D_TAB
/* -------------------------------------------------------
 * 3D tab — every setting of the 3D view, shared by the pre-game
 * dialog and the in-game overlay: the quality and the skin at the
 * top, then the rest under headings, each section a function of
 * its own.  The game reads these settings each frame, so a change
 * shows at once where the GPU renderer is running; each is written
 * to the preferences as it is made.
 * ------------------------------------------------------- */

/* The 3D view's quality, which decides how much of the skin's look is drawn
   and which of the settings further down can be changed: one of the four
   levels, or Custom, whose values are set one by one under Quality
   details. */
static void view3dQuality(SettingsRenderCtx *ctx) {
    const char *levels[VIEW3D_QUALITY_CHOICES] = {
        langGetText(STR_BENCH3D_Q_LOW), langGetText(STR_BENCH3D_Q_MEDIUM),
        langGetText(STR_BENCH3D_Q_HIGH), langGetText(STR_BENCH3D_Q_ULTRA),
        langGetText(STR_DLG3D_Q_CUSTOM) };
    int quality = gameFrontView3dQuality;
#if defined(__EMSCRIPTEN__)
    /* The web draws Low, Medium and High (src/wasm/web3d.c): Ultra's exact
       distances need a picture of one sample a pixel, where the web draws
       four, and Custom's values are mostly Ultra's. Nor is there the
       automatic check, which plays the benchmark. */
    (void)ctx;
    const int choices = SCENE3D_PRESET_HIGH + 1;
    if (quality >= choices) quality = SCENE3D_PRESET_HIGH;
    settingsRowLabel(langGetText(STR_DLG3D_QUALITY), langGetText(STR_DLG3D_QUALITY_TIP));
#else
    const int choices = VIEW3D_QUALITY_CHOICES;
    settingsRowLabel(langGetText(STR_DLG3D_QUALITY), langGetText(STR_DLG3D_QUALITY_TIP));
    /* The picker leaves room in the control column for the automatic
       check's button after it. */
    settingsRowSplitForButton(langGetText(STR_AUTOQ_BUTTON));
#endif
    if (ImGui::Combo("##view3dQuality", &quality, levels, choices)) {
        View3dQuality q;
        gameFrontView3dQualityGet(&q);
        bool firstCustom = quality == VIEW3D_QUALITY_CUSTOM && !q.customSet;
        int was = q.choice;
        view3dQualityPick(&q, quality);
        gameFrontView3dQualityPut(&q);
        /* Medium and High draw the blur at the top and bottom of the picture
           for a focus blur by distance; Custom draws the one by distance, so
           when it starts from one of them it starts from what was shown. */
        if (firstCustom && (was == SCENE3D_PRESET_MEDIUM ||
                            was == SCENE3D_PRESET_HIGH)) {
            Scene3dDetail from;
            scene3dDetailPreset(was, &from);
            gameFrontView3dFocusBlur = (int)scene3dDetailFocusDrawn(
                &from, (uint32_t)gameFrontView3dFocusBlur, 1.0f);
        }
        gameFrontSaveCurrentPrefs();
    }
    settingsRowTip(langGetText(STR_DLG3D_QUALITY_TIP), nullptr, true);
#if !defined(__EMSCRIPTEN__)
    /* The automatic check, on the same row, and what it last came to under
       it in the control column. */
    imguiAutoQualityButton(ctx);
    imguiAutoQualityLine(ctx);
#endif
}

extern "C" int imguiSettings3dDetailLevelNames(int which, const char **out) {
    static const langid offOn[] = { STR_DLG3D_LEVEL_OFF, STR_DLG3D_LEVEL_ON };
    static const langid four[] = { STR_DLG3D_LEVEL_OFF, STR_DLG3D_LEVEL_LOW,
                                   STR_DLG3D_LEVEL_MEDIUM,
                                   STR_DLG3D_LEVEL_HIGH };
    static const langid corners[] = { STR_DLG3D_LEVEL_OFF,
                                      STR_DLG3D_LEVEL_BASIC,
                                      STR_DLG3D_LEVEL_DETAILED };
    static const langid trees[] = { STR_DLG3D_LEVEL_LOW,
                                    STR_DLG3D_LEVEL_MEDIUM,
                                    STR_DLG3D_LEVEL_HIGH };
    static const langid water[] = { STR_DLG3D_LEVEL_FLAT,
                                    STR_DLG3D_LEVEL_SWELL };
    static const langid effects[] = { STR_DLG3D_LEVEL_LOW,
                                      STR_DLG3D_LEVEL_MEDIUM,
                                      STR_DLG3D_LEVEL_HIGH,
                                      STR_DLG3D_LEVEL_FULL };
    static const langid smoke[] = { STR_DLG3D_LEVEL_NONE,
                                    STR_DLG3D_LEVEL_PUFFS,
                                    STR_DLG3D_LEVEL_COLUMN };
    const langid *ids = offOn;
    switch (which) {
    case SCENE3D_DETAIL_SAMPLES: {
        /* Off, then the counts. */
        static char counts[3][16];
        out[0] = langGetText(STR_DLG3D_LEVEL_OFF);
        for (int i = 0; i < 3; i++) {
            MessageArgs args;
            SDL_zero(args);
            args.number = 2 << i;
            SDL_strlcpy(counts[i], langGetTextFmt(STR_DLG3D_LEVEL_SAMPLES, &args),
                        sizeof(counts[i]));
            out[i + 1] = counts[i];
        }
        return 4;
    }
    case SCENE3D_DETAIL_SHADOWS:
    case SCENE3D_DETAIL_BLOOM:      ids = four; break;
    case SCENE3D_DETAIL_CONTACT:    ids = corners; break;
    case SCENE3D_DETAIL_TREES:      ids = trees; break;
    case SCENE3D_DETAIL_WATER:      ids = water; break;
    case SCENE3D_DETAIL_EFFECTS:    ids = effects; break;
    case SCENE3D_DETAIL_PILL_SMOKE: ids = smoke; break;
    default: break;
    }
    int n = scene3dDetailLevels(which);
    for (int i = 0; i < n; i++) out[i] = langGetText(ids[i]);
    return n;
}

#if !defined(__EMSCRIPTEN__)
/* The samples a pixel the graphics card draws the 3D view with when asked
   for this many: the most it can that is not more. Any count where there is
   no device to ask. */
static int view3dSamplesInUse(int samples) {
    SDL_GPUDevice *device = sdl3DrawGetGpuDevice();
    return device == nullptr ? samples : scene3dGpuSamplesFor(device, samples);
}

static bool view3dSamplesSupported(int samples) {
    return view3dSamplesInUse(samples) == samples;
}

/* Quality details: each value Custom sets, in a group that may be folded
   away. Under one of the four levels they show the level's values and
   cannot be changed; under Custom each can, and is saved as it is. A value
   that does nothing without post-processing cannot be changed while that
   is off, and says so. */
static void view3dQualityDetails() {
    if (!settingsRowGroup(langGetText(STR_DLG3D_DETAILS))) return;
    View3dQuality q;
    gameFrontView3dQualityGet(&q);
    const bool custom = q.choice == VIEW3D_QUALITY_CUSTOM;
    Scene3dDetail shown;
    view3dQualityShown(&q, &shown);
    if (!custom) {
        settingsRowNote(langGetText(STR_DLG3D_DETAILS_NOTE));
    }
    static const struct { int which; langid label, tip; } rows[] = {
        { SCENE3D_DETAIL_SAMPLES,    STR_DLG3D_D_AA,         STR_DLG3D_D_AA_TIP },
        { SCENE3D_DETAIL_FINISH,     STR_DLG3D_D_POST,       STR_DLG3D_D_POST_TIP },
        { SCENE3D_DETAIL_SHADOWS,    STR_DLG3D_D_SHADOWS,    STR_DLG3D_D_SHADOWS_TIP },
        { SCENE3D_DETAIL_BLOOM,      STR_DLG3D_D_BLOOM,      STR_DLG3D_D_BLOOM_TIP },
        { SCENE3D_DETAIL_CONTACT,    STR_DLG3D_D_CORNERS,    STR_DLG3D_D_CORNERS_TIP },
        { SCENE3D_DETAIL_TREES,      STR_DLG3D_D_TREES,      STR_DLG3D_D_TREES_TIP },
        { SCENE3D_DETAIL_WATER,      STR_DLG3D_D_WATER,      STR_DLG3D_D_WATER_TIP },
        { SCENE3D_DETAIL_LIGHTING,   STR_DLG3D_D_LIGHTING,   STR_DLG3D_D_LIGHTING_TIP },
        { SCENE3D_DETAIL_EFFECTS,    STR_DLG3D_D_EFFECTS,    STR_DLG3D_D_EFFECTS_TIP },
        { SCENE3D_DETAIL_PILL_SMOKE, STR_DLG3D_D_PILL_SMOKE, STR_DLG3D_D_PILL_SMOKE_TIP },
        { SCENE3D_DETAIL_AMBIENT,    STR_DLG3D_D_AMBIENT,    STR_DLG3D_D_AMBIENT_TIP },
    };
    const int count = (int)(sizeof(rows) / sizeof(rows[0]));
    for (int i = 0; i < count; i++) {
        const int which = rows[i].which;
        const bool needsPost = which == SCENE3D_DETAIL_BLOOM ||
                               which == SCENE3D_DETAIL_CONTACT;
        const bool postOff = needsPost && !shown.finish;
        const char *names[8];
        int n = imguiSettings3dDetailLevelNames(which, names);
        int level = scene3dDetailLevel(&shown, which);
        /* The anti-aliasing shows the count in use, which is less than the
           level's or Custom's where the graphics card cannot draw that
           many. */
        int askedSamples = shown.samples;
        if (which == SCENE3D_DETAIL_SAMPLES) {
            Scene3dDetail inUse = shown;
            inUse.samples = (uint8_t)view3dSamplesInUse(shown.samples);
            level = scene3dDetailLevel(&inUse, which);
        }
        const bool samplesFell = which == SCENE3D_DETAIL_SAMPLES &&
                                 (1 << level) != askedSamples;
        char tip[512];
        if (samplesFell) {
            MessageArgs args;
            SDL_zero(args);
            args.number = askedSamples;
            args.number2 = 1 << level;
            SDL_strlcpy(tip, langGetTextFmt(STR_DLG3D_AA_FALLS, &args),
                        sizeof(tip));
        } else {
            SDL_strlcpy(tip, postOff ? langGetText(STR_DLG3D_NEEDS_POST)
                                     : langGetText(rows[i].tip),
                        sizeof(tip));
        }
        ImGui::PushID(which);
        ImGui::BeginDisabled(!custom || postOff);
        settingsRowLabel(langGetText(rows[i].label), tip);
        if (which == SCENE3D_DETAIL_SAMPLES) {
            /* A count the graphics card cannot draw is listed but cannot be
               picked, with the reason. */
            if (ImGui::BeginCombo("##view3dDetail", names[level])) {
                for (int l = 0; l < n; l++) {
                    int samples = 1 << l;
                    bool can = view3dSamplesSupported(samples);
                    ImGui::BeginDisabled(!can);
                    if (ImGui::Selectable(names[l], l == level) && l != level) {
                        view3dQualitySetCustom(&q, which, l);
                        gameFrontView3dQualityPut(&q);
                        gameFrontSaveCurrentPrefs();
                    }
                    ImGui::EndDisabled();
                    if (!can) {
                        settingsRowTip(langGetText(STR_DLG3D_AA_UNSUPPORTED),
                                       nullptr, true);
                    }
                }
                ImGui::EndCombo();
            }
        } else if (ImGui::Combo("##view3dDetail", &level, names, n)) {
            view3dQualitySetCustom(&q, which, level);
            gameFrontView3dQualityPut(&q);
            gameFrontSaveCurrentPrefs();
        }
        ImGui::EndDisabled();
        settingsRowTip(tip, nullptr, true);
        if (which == SCENE3D_DETAIL_SAMPLES && custom) {
            /* Under the row's control, wrapped: beside it, it runs off a
               narrow window. */
            settingsRowNoteUnder(langGetText(STR_DLG3D_AA_REMAKE_NOTE));
        }
        ImGui::PopID();
    }
}
#endif /* !__EMSCRIPTEN__ */

/* The skins by name, with which views each one changes.  It picks the same
   skin as the Skin tab's Skin picker, which is the one to use for a skin's
   source, its author and notes, the skins folder and publishing; a pick here is applied and saved the same
   way, and reloads the tile sheet after the frame through
   ctx->wantSkinReload. */
static void view3dSkinPicker(SettingsRenderCtx *ctx) {
    char activeId[SKIN_ID_MAX];
    skinCopyRequested(activeId, sizeof(activeId));
    char tag[96];
    char shown[SKIN_NAME_MAX + 96];
    skinChosenName(activeId, shown, sizeof(shown));
    skinRowTag(skinChosenContent(activeId), nullptr, tag, sizeof(tag));
    if (tag[0] != '\0') {
        SDL_strlcat(shown, " ", sizeof(shown));
        SDL_strlcat(shown, tag, sizeof(shown));
    }
    const bool workshopChanged = skinWorkshopEdge(activeId, ctx);

    settingsRowLabel(langGetText(STR_DLGSETTINGS_SKIN));
    if (ImGui::BeginCombo("##skin3d", shown)) {
        if (!s_skin3dPopupWasOpen || workshopChanged) {
            s_skin3dPopupWasOpen = true;
            skinScanRows();
        }
        /* Default first: clears back to the built-in assets. */
        skinRowTag(SKIN_CONTENT_BOTH, nullptr, tag, sizeof(tag));
        if (ImGui::Selectable(
                langGetText(STR_DLGSKIN_DEFAULT), activeId[0] == '\0',
                ImGuiSelectableFlags_None,
                ImVec2(skinRowWidth(langGetText(STR_DLGSKIN_DEFAULT), tag),
                       0.0f)) &&
            activeId[0] != '\0') {
            skinPickDefault(ctx);
        }
        skinRowDrawTag(tag);
        for (int i = 0; i < (int)s_skinRows.size(); i++) {
            const SkinEntry &e = s_skinRows[(size_t)i];
            const bool sel = strcmp(e.id, activeId) == 0;
            /* Scoped by index: two skins can carry the same name.  A skin
               still downloading is listed but cannot be picked yet. */
            ImGui::PushID(i);
            ImGui::BeginDisabled(e.pending);
            skinRowTag(e.content, nullptr, tag, sizeof(tag));
            if (ImGui::Selectable(e.displayName, sel,
                                  ImGuiSelectableFlags_None,
                                  ImVec2(skinRowWidth(e.displayName, tag),
                                         0.0f)) && !sel) {
                skinPick(e.id, activeId, ctx);
            }
            skinRowDrawTag(tag);
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    } else {
        s_skin3dPopupWasOpen = false;
    }
    if (s_skinLoadFailed) {
        settingsRowValueOnly();
        ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f),
                           "%s", langGetText(STR_DLGSKIN_LOADERR));
    }
}

#if !defined(__EMSCRIPTEN__)
/* Whether the 2D side of the 2D/3D switch is drawn with the 3D skin, the
   first thing on the tab. It stands with the 3D view's own switch off as
   well: the 2D view is what shows then. Greyed where the 3D view cannot be
   drawn on this computer, since the classic sprites draw the 2D view there
   whatever it says. The web has no such choice: its 2D view is always the
   classic one. */
static void view3d2dSkinSwitch() {
    bool skin = gameFrontView3d2dView == VIEW3D_2D_VIEW_SKIN;
    ImGui::BeginDisabled(sdl3DrawScene3dWhyNot() == SDL3DRAW_SCENE3D_NEVER);
    if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_3D_2D_SKIN), &skin,
                            langGetText(STR_DLGSETTINGS_3D_2D_SKIN_TIP))) {
        gameFrontView3d2dView = skin ? VIEW3D_2D_VIEW_SKIN
                                     : VIEW3D_2D_VIEW_CLASSIC;
        gameFrontSaveCurrentPrefs();
    }
    ImGui::EndDisabled();
}
#endif

/* The name of the key bound to code into out, or "(no key)" where none
   is. */
static void view3dKeyNameInto(int code, char *out, size_t cap) {
    const char *name = code > 0 ? SDL_GetScancodeName((SDL_Scancode)code) : "";
    SDL_utf8strlcpy(out, (name != nullptr && name[0] != '\0')
                             ? name : langGetText(STR_VIEW3D_HINT_NO_KEY),
                    cap);
}

/* The line naming a Scene3dCamHeadingMode in the Camera heading picker. */
static langid view3dHeadingName(int mode) {
    return mode == SCENE3D_CAM_HEADING_BUBBLE ? STR_DLG3D_HEADING_BUBBLE
                                              : STR_DLG3D_HEADING_FOLLOW;
}

/* The switch that turns the 3D view on. The game reads the view's setting
   each frame, so a tick in a game changes the view
   at once where the GPU renderer is running; where it is not, the renderer
   is chosen at the next start. */
static void view3dEnableSwitch() {
    bool view3d = (bool)gameFrontView3d;
    /* Tried at this start and it cannot be drawn here: the control is
       shown but cannot be changed, with the reason under it. */
#if defined(__EMSCRIPTEN__)
    bool never = web3dCannotDraw();
    /* On the web a tick the view could not follow can still be taken
       off; only ticking it is kept from the player. */
    ImGui::BeginDisabled(never && !view3d);
#else
    bool never = sdl3DrawScene3dWhyNot() == SDL3DRAW_SCENE3D_NEVER;
    ImGui::BeginDisabled(never);
#endif
    /* The tooltip names the keys as they are bound now. */
    char enableTip[2400];
    {
        keyItems keys;
        windowGetKeys(&keys);
        MessageArgs args;
        SDL_zero(args);
        view3dKeyNameInto(keys.kiView3d, args.string1, sizeof(args.string1));
        view3dKeyNameInto(keys.kiView3dSlideUp, args.string2, sizeof(args.string2));
        view3dKeyNameInto(keys.kiView3dSlideDown, args.string3,
                          sizeof(args.string3));
        size_t at = SDL_utf8strlcpy(enableTip,
                                    langGetTextFmt(STR_DLG3D_ENABLE_TIP_1, &args),
                                    sizeof(enableTip));
        SDL_zero(args);
        view3dKeyNameInto(keys.kiOverviewFollow, args.string1, sizeof(args.string1));
        view3dKeyNameInto(keys.kiView3dStraightDown, args.string2,
                          sizeof(args.string2));
        if (at + 1 < sizeof(enableTip)) {
            enableTip[at++] = ' ';
            SDL_utf8strlcpy(enableTip + at,
                            langGetTextFmt(STR_DLG3D_ENABLE_TIP_2, &args),
                            sizeof(enableTip) - at);
        }
    }
    if (settingsRowCheckbox(langGetText(STR_DLG3D_ENABLE), &view3d, enableTip)) {
        gameFrontView3d = view3d;
        gameFrontSaveCurrentPrefs();
#if !defined(__EMSCRIPTEN__)
        /* Turned on here is a press of the switch: the view's first making
           of the run is shown by the bar over the 2D picture, not the
           loading screen. Turned off while that is under way, the bar goes
           and it finishes quietly. On the web the view follows the setting
           itself (src/wasm/web3d.c). */
        if (view3d) {
            (void)sdl3DrawScene3dAvailableOnPress();
        }
        sdl3DrawScene3dPrepareWant(view3d);
#endif
    }
    ImGui::EndDisabled();
    /* The one note kept on the page: why the box cannot be ticked, or that
       the tick needs a restart. */
    const char *note = nullptr;
    if (never) {
        note = langGetText(STR_BENCH3D_WHY_NO_3D);
    }
#if !defined(__EMSCRIPTEN__)
    else if (gameFrontView3d && !sdl3DrawScene3dAvailable() &&
             !sdl3DrawScene3dPreparing()) {
        note = langGetText(STR_DLG3D_RESTART);
    }
#endif
    if (note != nullptr) settingsRowNote(note);
}

/* How the ground and the corner map look in the 3D view. */
static void view3dViewSection() {
    settingsRowHeading(langGetText(STR_DLGSETTINGS_3D_VIEW));
    bool tiles = (bool)gameFrontView3dTiles;
    if (settingsRowCheckbox(langGetText(STR_DLG3D_TILES), &tiles,
                            langGetText(STR_DLG3D_TILES_TIP))) {
        gameFrontView3dTiles = tiles;
        gameFrontSaveCurrentPrefs();
    }
    bool grid = (bool)gameFrontView3dGrid;
    if (settingsRowCheckbox(langGetText(STR_DLG3D_GRID), &grid,
                            langGetText(STR_DLG3D_GRID_TIP))) {
        gameFrontView3dGrid = grid;
        gameFrontSaveCurrentPrefs();
    }
    bool hull = (bool)gameFrontView3dHullFollows;
    if (settingsRowCheckbox(langGetText(STR_DLG3D_HULL), &hull,
                            langGetText(STR_DLG3D_HULL_TIP))) {
        gameFrontView3dHullFollows = hull;
        gameFrontSaveCurrentPrefs();
    }
#if !defined(__EMSCRIPTEN__)
    /* The same size the grip on the corner map's top right corner sets,
       shown as whichever of the three it is nearest. The web's 3D view has
       no corner map. */
    const char *sizes[] = { langGetText(STR_DLGSETTINGS_UISCALE_SMALL),
                            langGetText(STR_DLGSETTINGS_UISCALE_MEDIUM),
                            langGetText(STR_DLGSETTINGS_UISCALE_LARGE) };
    const char *insetTip = langGetText(STR_DLG3D_INSET_SIZE_TIP);
    int size = scene3dInsetNearestChoice(gameFrontView3dInsetSize);
    settingsRowLabel(langGetText(STR_DLG3D_INSET_SIZE), insetTip);
    if (ImGui::Combo("##view3dInsetSize", &size, sizes, SCENE3D_INSET_SIZES)) {
        gameFrontView3dInsetSize = scene3dInsetChoiceSize(size);
        gameFrontSaveCurrentPrefs();
    }
    settingsRowTip(insetTip);
#endif
}

/* Where the camera starts, how it turns and how it looks down. */
static void view3dCameraSection() {
    settingsRowHeading(langGetText(STR_DLGSETTINGS_3D_CAMERA));
    const char *opens[] = { langGetText(STR_DLG3D_OPENS_LEFT),
                            langGetText(STR_DLG3D_OPENS_BEHIND),
                            langGetText(STR_DLG3D_OPENS_ABOVE) };
    int open = gameFrontView3dOpen;
    settingsRowLabel(langGetText(STR_DLG3D_OPENS));
    if (ImGui::Combo("##view3dOpens", &open, opens, 3)) {
        gameFrontView3dOpen = open;
        gameFrontSaveCurrentPrefs();
    }
    bool topDown = (bool)gameFrontView3dTopDown;
    if (settingsRowCheckbox(langGetText(STR_DLG3D_TOP_DOWN), &topDown,
                            langGetText(STR_DLG3D_TOP_DOWN_TIP))) {
        gameFrontView3dTopDown = topDown;
        gameFrontSaveCurrentPrefs();
    }
    /* Straight down keeps north up and never tilts, so the three below say
       nothing while it is on: greyed, names and all. */
    ImGui::BeginDisabled(topDown);
    /* How the camera behind the tank picks its facing: the first is
       straight behind the aim. */
    {
        const char *headingTip = langGetText(STR_DLG3D_HEADING_TIP);
        int heading = gameFrontView3dCamHeading;
        if (heading < 0 || heading >= VIEW3D_CAM_HEADING_COUNT) heading = 0;
        settingsRowLabel(langGetText(STR_DLG3D_HEADING), headingTip, 1);
        if (ImGui::BeginCombo("##view3dCamHeading",
                              langGetText(view3dHeadingName(heading)))) {
            for (int i = 0; i < VIEW3D_CAM_HEADING_COUNT; i++) {
                /* The index as the ID: the name changes with the language. */
                ImGui::PushID(i);
                bool picked = ImGui::Selectable(langGetText(view3dHeadingName(i)),
                                                i == heading);
                ImGui::PopID();
                if (picked &&
                    i != gameFrontView3dCamHeading) {
                    gameFrontView3dCamHeading = i;
                    gameFrontSaveCurrentPrefs();
                }
            }
            ImGui::EndCombo();
        }
        settingsRowTip(headingTip);
    }
    const char *turnTip = langGetText(STR_DLG3D_TURN_TIP);
    float turnTime = gameFrontView3dTurnTime;
    /* Greys out, name and all, under any camera heading but Follow Aim,
       which turns its own way. */
    ImGui::BeginDisabled(gameFrontView3dCamHeading !=
                         VIEW3D_CAM_HEADING_FOLLOW);
    settingsRowLabel(langGetText(STR_DLG3D_TURN), turnTip, 1);
    if (ImGui::SliderFloat("##view3dTurnTime", &turnTime,
                           0.0f, VIEW3D_TURN_TIME_MAX, "%.2f s",
                           ImGuiSliderFlags_AlwaysClamp)) {
        gameFrontView3dTurnTime = turnTime;
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) gameFrontSaveCurrentPrefs();
    settingsRowTip(turnTip);
    ImGui::EndDisabled();
    const char *angleTip = langGetText(STR_DLG3D_TOP_ANGLE_TIP);
    float topAngle = gameFrontView3dTopAngle;
    settingsRowLabel(langGetText(STR_DLG3D_TOP_ANGLE), angleTip);
    if (ImGui::SliderFloat("##view3dTopAngle", &topAngle,
                           VIEW3D_TOP_ANGLE_MIN, VIEW3D_TOP_ANGLE_MAX,
                           "%.0f deg", ImGuiSliderFlags_AlwaysClamp)) {
        gameFrontView3dTopAngle = topAngle;
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) gameFrontSaveCurrentPrefs();
    settingsRowTip(angleTip);
    ImGui::EndDisabled();
    bool shake = (bool)gameFrontView3dShake;
    if (settingsRowCheckbox(langGetText(STR_DLG3D_SHAKE), &shake,
                            langGetText(STR_DLG3D_SHAKE_TIP))) {
        gameFrontView3dShake = shake;
        gameFrontSaveCurrentPrefs();
    }
    bool motion = (bool)gameFrontView3dTankMotion;
    if (settingsRowCheckbox(langGetText(STR_DLG3D_TANK_MOTION), &motion,
                            langGetText(STR_DLG3D_TANK_MOTION_TIP))) {
        gameFrontView3dTankMotion = motion;
        gameFrontSaveCurrentPrefs();
    }
}

/* What the 3D view draws over the scene to tell the player what the classic
   view shows in other ways. */
static void view3dMarkersSection() {
    settingsRowHeading(langGetText(STR_DLGSETTINGS_3D_MARKERS));
    bool armour = (bool)gameFrontView3dHudArmour;
    if (settingsRowCheckbox(langGetText(STR_DLG3D_HUD_ARMOUR), &armour)) {
        gameFrontView3dHudArmour = armour;
        gameFrontSaveCurrentPrefs();
    }
    bool builder = (bool)gameFrontView3dHudBuilder;
    if (settingsRowCheckbox(langGetText(STR_DLG3D_HUD_BUILDER), &builder)) {
        gameFrontView3dHudBuilder = builder;
        gameFrontSaveCurrentPrefs();
    }
    bool baseStock = (bool)gameFrontView3dHudBaseStock;
    if (settingsRowCheckbox(langGetText(STR_DLG3D_HUD_BASE_STOCK), &baseStock,
                            langGetText(STR_DLG3D_HUD_BASE_STOCK_TIP))) {
        gameFrontView3dHudBaseStock = baseStock;
        gameFrontSaveCurrentPrefs();
    }
    bool pillArmour = (bool)gameFrontView3dHudPillArmour;
    if (settingsRowCheckbox(langGetText(STR_DLG3D_HUD_PILL_ARMOUR), &pillArmour,
                            langGetText(STR_DLG3D_HUD_PILL_ARMOUR_TIP))) {
        gameFrontView3dHudPillArmour = pillArmour;
        gameFrontSaveCurrentPrefs();
    }
    bool baseBeams = (bool)gameFrontView3dHudBaseBeams;
    if (settingsRowCheckbox(langGetText(STR_DLG3D_HUD_BASE_BEAMS), &baseBeams,
                            langGetText(STR_DLG3D_HUD_BASE_BEAMS_TIP))) {
        gameFrontView3dHudBaseBeams = baseBeams;
        gameFrontSaveCurrentPrefs();
    }
}

/* The clouds, the smoke from the player's tank and the flags on tanks. */
static void view3dSkySection() {
    settingsRowHeading(langGetText(STR_DLGSETTINGS_3D_SKY));
    /* The clouds are drawn with post-processing alone, and the smoke from
       the tank with more than the fewest effects. A quality never locks
       these, so they can be changed for later; the tooltip says what they
       need. */
    Scene3dDetail detail;
    gameFrontView3dDetailInEffect(&detail);
    const bool finished = detail.finish != 0;
    bool clouds = (bool)gameFrontView3dClouds;
    if (settingsRowCheckbox(langGetText(STR_DLG3D_CLOUDS), &clouds,
                            langGetText(finished ? STR_DLG3D_CLOUDS_TIP
                                                 : STR_DLG3D_NEEDS_POST))) {
        gameFrontView3dClouds = clouds;
        gameFrontSaveCurrentPrefs();
    }
    /* Set in and greyed under its parent: with clouds off there are none
       to see overhead. */
    ImGui::BeginDisabled(!clouds);
    bool overhead = (bool)gameFrontView3dCloudsOverhead;
    if (settingsRowCheckbox(langGetText(STR_DLG3D_CLOUDS_OVERHEAD), &overhead,
                            langGetText(STR_DLG3D_CLOUDS_OVERHEAD_TIP), 1)) {
        gameFrontView3dCloudsOverhead = overhead;
        gameFrontSaveCurrentPrefs();
    }
    ImGui::EndDisabled();
    /* A matter of taste, not of cost: no quality sets it. */
    bool wind = (bool)gameFrontView3dWind;
    if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_3D_WIND), &wind,
                            langGetText(STR_DLGSETTINGS_3D_WIND_TIP))) {
        gameFrontView3dWind = wind;
        gameFrontSaveCurrentPrefs();
    }
    const bool smokes = detail.effects > SCENE3D_EFFECTS_LOW;
    bool tankSmoke = (bool)gameFrontView3dTankSmoke;
    if (settingsRowCheckbox(langGetText(STR_DLG3D_TANK_SMOKE), &tankSmoke,
                            langGetText(smokes ? STR_DLG3D_TANK_SMOKE_TIP
                                               : STR_DLG3D_NEEDS_EFFECTS))) {
        gameFrontView3dTankSmoke = tankSmoke;
        gameFrontSaveCurrentPrefs();
    }
    bool tankFlags = (bool)gameFrontView3dTankFlags;
    if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_3D_TANK_FLAGS),
                            &tankFlags,
                            langGetText(STR_DLGSETTINGS_3D_TANK_FLAGS_TIP))) {
        gameFrontView3dTankFlags = tankFlags;
        gameFrontSaveCurrentPrefs();
    }
}

extern "C" void imguiSettingsRender3dTab(SettingsRenderCtx *ctx) {
#if !defined(__EMSCRIPTEN__)
    view3d2dSkinSwitch();
#endif
    view3dEnableSwitch();
    view3dQuality(ctx);
#if !defined(__EMSCRIPTEN__)
    /* Not on the web, whose levels are fixed: four samples a pixel at each,
       and no Custom to set them in. */
    view3dQualityDetails();
#endif
    view3dSkinPicker(ctx);
    view3dViewSection();
    view3dCameraSection();
    view3dMarkersSection();
    view3dSkySection();
    view3dSightAndFocus();
#if !defined(__EMSCRIPTEN__)
    /* The benchmark plays a recording through the desktop's own 3D view. */
    imguiBench3dSection(ctx);
#endif
}
#endif

/* -------------------------------------------------------
 * Sound tab — the audio controls shared by the pre-game dialog and
 * the in-game overlay: the sound effect, background sound and
 * keepalive toggles, the volume slider, and the voice section
 * (mode, the push to talk key, devices, microphone gain and test,
 * echo cancelling and playback volume).  Each control applies
 * through its own setter as it is changed, so nothing here is
 * returned to the shell on ctx.
 * ------------------------------------------------------- */
extern "C" void imguiSettingsRenderSoundTab(SettingsRenderCtx *ctx) {
    /* ---- Sound ---- */
    settingsRowHeading(langGetText(STR_DLGSETTINGS_SOUND));
    {
        bool se = (bool)soundEffects;
        if (settingsRowCheckbox(langGetText(STR_MENU_SOUND_EFFECTS), &se)) windowSoundEffects_toggle();
    }
    /* The web client does not define positionalSound; the desktop, iOS and
       Android do. */
#if !defined(__EMSCRIPTEN__)
    {
        bool ps = (bool)positionalSound;
        if (settingsRowCheckbox(langGetText(STR_DLGLOBBY_POSITIONAL_SOUND_CB), &ps)) windowPositionalSound_toggle();
    }
#endif
    if (!uiModeIsTablet()) {
        bool bgs = (bool)backgroundSound;
        if (settingsRowCheckbox(langGetText(STR_MENU_BACKGROUND_SOUND), &bgs)) windowBackgroundSoundChange_toggle();
    }
#if !BOLO_MOBILE
    if (!uiModeIsTablet()) {
        bool sk = (bool)useSoundKeepalive;
        if (settingsRowCheckbox(langGetText(STR_MENU_SOUND_KEEPALIVE), &sk)) windowSoundKeepalive();
    }
#endif
    /* The volumes show their value inside the slider. */
    {
        int vol = windowMasterVolume;
        settingsRowLabel(langGetText(STR_DLGSETTINGS_MASTER_VOLUME));
        if (ImGui::SliderInt("##mastervolume", &vol, 0, 100, "%d%%")) windowSetMasterVolume(vol);
    }
    {
        int vol = soundVolume;
        settingsRowLabel(langGetText(STR_DLGSETTINGS_EFFECTS_VOLUME));
        if (ImGui::SliderInt("##effectsvolume", &vol, 0, 100, "%d%%")) windowSetSoundVolume(vol);
    }
#if defined(WINBOLO_VOICE)
    /* The third of the three, drawn here rather than down in the voice
       section so all of them read as one group.  Its own disable, since it is
       outside the one that section puts around itself. */
    {
        bool voiceOnForVolume = voiceIsEnabled();
        float vol = voiceGetOutputVolume();
        /* The disable takes in the name as well as the slider, so the row
           greys out as one. */
        if (!voiceOnForVolume) ImGui::BeginDisabled();
        settingsRowLabel(langGetText(STR_DLGSETTINGS_VOICE_VOLUME));
        if (ImGui::SliderFloat("##voicevolume", &vol, 0.0f, 2.0f, "%.2fx")) {
            windowSetVoiceVolume(vol);
        }
        if (!voiceOnForVolume) ImGui::EndDisabled();
    }

    /* ---- Voice ---- */
    settingsRowHeading(langGetText(STR_DLGSETTINGS_VOICE));
    /* Ahead of every control below, so the microphone is held open for the
       whole of this frame: the input meter further down needs a live level to
       show, and the controls in between can reach into the voice module,
       which decides there and then whether anything still wants the device.
       Not drawing this section is what gives the hold up again — it lasts a
       quarter of a second from the last frame that drew the section, and
       the next voice tick then releases the device — so only the pre-game
       dialog, whose exit stops the ticking, says so explicitly when it
       closes. */
    voiceSettingsSectionDrawn();
    /* Read the master switch once: the checkbox below writes it, and
       BeginDisabled / EndDisabled have to be told the same answer. */
    bool voiceOn = voiceIsEnabled();
    if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_VOICE_ENABLE), &voiceOn)) {
        windowSetVoiceEnabled(voiceOn);
    }
    /* Said once, above the controls, on a server that drops what it is sent:
       the devices, the level meter and the microphone test below are all
       local and still worth having, but nothing said here reaches anyone. */
    if (voiceServerHasVoiceOff()) {
        settingsRowNote(langGetText(STR_DLGSETTINGS_VOICE_SERVER_OFF));
    }
    /* Every control below depends on the switch above: set in, and greyed
       with it. */
    settingsRowsIndent(1);
    if (!voiceOn) ImGui::BeginDisabled();
    imguiSettingsVoiceModeCombo(dialogFontW(140.0f));
    /* The binding itself is set in Key Setup; showing it here is so the
       player can see which key push to talk is on without leaving. */
#if defined(__IPHONEOS__) || defined(__ANDROID__)
    /* On a touch screen the talk button on the game screen is the key. */
    if (voiceGetMode() == VOICE_MODE_PTT && uiModeIsTablet()) {
        settingsRowNote(langGetText(STR_DLGSETTINGS_VOICE_PTT_TOUCH));
    } else
#endif
    if (voiceGetMode() == VOICE_MODE_PTT) {
        keyItems pttKeys;
        windowGetKeys(&pttKeys);
        const char *pttName =
            SDL_GetScancodeName((SDL_Scancode)pttKeys.kiPushToTalk);
        if (!pttName || pttName[0] == '\0') {
            pttName = langGetText(STR_DLGKEYSETUP_NONE_VAL);
        }
        settingsRowLabel(langGetText(STR_DLGSETTINGS_VOICE_PTTKEY));
        ImGui::TextUnformatted(pttName);
    }
    imguiSettingsVoiceDeviceCombo(true, dialogFontW(240.0f));
    imguiSettingsVoiceDeviceCombo(false, dialogFontW(240.0f));
    imguiSettingsVoiceMicGainSlider(dialogFontW(200.0f));
    imguiSettingsVoiceLevelMeter(dialogFontW(200.0f));
    imguiSettingsVoiceMicTest(dialogFontW(200.0f));
#if defined(WINBOLO_VOICE_AEC)
    {
        /* Three states, and the checkbox shows the saved preference in all
           of them: the setting is saved either way, so the row reports who
           is cancelling rather than taking the player's choice away.  Greyed
           when the system is doing the work, because then there is nothing
           here to switch, and greyed when no canceller came up at all; the
           reason is a grey line under it. */
        bool aecPlatform = windowGetVoiceEchoCancelPlatform();
        bool aecOurs = !aecPlatform && windowGetVoiceEchoCancelAvailable();
        bool echoCancel = windowGetVoiceEchoCancel();
        if (!aecOurs) ImGui::BeginDisabled();
        if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_VOICE_ECHOCANCEL),
                                &echoCancel)) {
            windowSetVoiceEchoCancel(echoCancel);
        }
        if (!aecOurs) {
            ImGui::EndDisabled();
            settingsRowNote(langGetText(
                aecPlatform ? STR_DLGSETTINGS_VOICE_ECHOCANCEL_PLATFORM
                            : STR_DLGSETTINGS_VOICE_ECHOCANCEL_UNAVAILABLE));
        }
    }
#endif
    {
        /* The short name for the column; the full sentence is the tip. */
        bool micIcons = windowGetShowTankMicIcons();
        if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_VOICE_TANKICONS_SHORT),
                                &micIcons,
                                langGetText(STR_DLGSETTINGS_VOICE_TANKICONS))) {
            windowSetShowTankMicIcons(micIcons);
        }
    }
    if (!voiceOn) ImGui::EndDisabled();
    settingsRowsIndent(0);
#endif
}

/* -------------------------------------------------------
 * Game/HUD tab — gameplay/HUD controls shared by the pre-game
 * dialog and the in-game overlay: scrolling behaviour, the
 * gunsight, label controls, and message toggles.  ctx->cs is
 * NULL pre-game (the toggles tolerate it).
 * ------------------------------------------------------- */
extern "C" void imguiSettingsRenderGameHudTab(SettingsRenderCtx *ctx) {
    struct ClientSim *cs = ctx->cs;
    /* The pillbox and base labels repaint the game's status panels. A lobby
       has none, so there only the setting changes, and the panels read it when
       the game starts. */
    struct ClientSim *roundCs = ctx->inLobby ? nullptr : ctx->cs;
    /* ---- Auto scrolling ---- */
    {
        bool as = (bool)autoScrollingEnabled;
        if (settingsRowCheckbox(langGetText(STR_MENU_AUTO_SCROLLING), &as)) {
            windowAutomaticScrolling_toggle(ctx->cs);
        }
    }

    /* ---- Smooth scrolling ---- the arrow keys of a keyboard; on mobile only
       the tablets' desktop layout has one. */
    if (!BOLO_MOBILE || !uiModeIsTablet()) {
        bool ss = (bool)smoothScrollingEnabled;
        if (settingsRowCheckbox(langGetText(STR_MENU_SMOOTH_SCROLLING), &ss)) {
            windowSmoothScrolling_toggle();
        }
    }

    /* ---- Show gunsight ---- */
    {
        bool gs = (bool)showGunsight;
        if (settingsRowCheckbox(langGetText(STR_MENU_SHOW_GUNSIGHT), &gs)) {
            /* In a lobby too: the player's tank is already there, and the web
               client does not set its gunsight again when the game starts. */
            windowShowGunsight_toggle(ctx->cs);
        }
    }

    /* ---- Labels ---- */
    settingsRowHeading(langGetText(STR_DLGSETTINGS_LABELS));
    /* Two and three short choices: the radio buttons stay, side by side in
       the control column, so every choice shows without opening a picker. */
    settingsRowLabel(langGetText(STR_DLGSETTINGS_MSGNAMES));
    {
        bool isShort = (labelMsg == lblShort);
        char shortBuf[64], longBuf[64];
        snprintf(shortBuf, sizeof(shortBuf), "%s##msg", langGetText(STR_SHORT));
        snprintf(longBuf,  sizeof(longBuf),  "%s##msg", langGetText(STR_LONG));
        if (ImGui::RadioButton(shortBuf, isShort))  windowSetMessageLabelLen(cs, lblShort);
        ImGui::SameLine();
        if (ImGui::RadioButton(longBuf,  !isShort)) windowSetMessageLabelLen(cs, lblLong);
    }
    settingsRowLabel(langGetText(STR_DLGSETTINGS_TANKLABELS));
    {
        char noneBuf[64], shortBuf[64], longBuf[64];
        snprintf(noneBuf,  sizeof(noneBuf),  "%s##tank", langGetText(STR_NONE));
        snprintf(shortBuf, sizeof(shortBuf), "%s##tank", langGetText(STR_SHORT));
        snprintf(longBuf,  sizeof(longBuf),  "%s##tank", langGetText(STR_LONG));
        if (ImGui::RadioButton(noneBuf,  labelTank == lblNone))  windowSetTankLabelLen(cs, lblNone);
        ImGui::SameLine();
        if (ImGui::RadioButton(shortBuf, labelTank == lblShort)) windowSetTankLabelLen(cs, lblShort);
        ImGui::SameLine();
        if (ImGui::RadioButton(longBuf,  labelTank == lblLong))  windowSetTankLabelLen(cs, lblLong);
    }
    {
        bool noSelf = !(bool)labelSelf;
        if (settingsRowCheckbox(langGetText(STR_MENU_NO_OWN_LABEL), &noSelf)) windowLabelOwnTank_toggle(cs);
    }
    {
        bool pl = (bool)showPillLabels;
        if (settingsRowCheckbox(langGetText(STR_MENU_PILLBOX_LABELS), &pl)) windowShowPillLabels_toggle(roundCs);
    }
    {
        bool bl = (bool)showBaseLabels;
        if (settingsRowCheckbox(langGetText(STR_MENU_BASE_LABELS), &bl)) windowShowBaseLabels_toggle(roundCs);
    }

    /* ---- Messages ---- */
    settingsRowHeading(langGetText(STR_DLGSETTINGS_MESSAGES));
    { bool nw = (bool)showNewswireMessages;      if (settingsRowCheckbox(langGetText(STR_MENU_NEWSWIRE_MSGS),  &nw)) windowMenuNewswire_toggle(cs); }
    { bool am = (bool)showAssistantMessages;     if (settingsRowCheckbox(langGetText(STR_MENU_ASSISTANT_MSGS), &am)) windowMenuAssistant_toggle(cs); }
    { bool ai = (bool)showAIMessages;            if (settingsRowCheckbox(langGetText(STR_MENU_AI_MSGS),        &ai)) windowMenuAI_toggle(cs); }
    { bool ns = (bool)showNetworkStatusMessages; if (settingsRowCheckbox(langGetText(STR_MENU_NETSTATUS_MSGS), &ns)) windowMenuNetwork_toggle(cs); }
    { bool nd = (bool)showNetworkDebugMessages;  if (settingsRowCheckbox(langGetText(STR_MENU_NETDEBUG_MSGS),  &nd)) windowMenuNetworkDebug_toggle(cs); }
    /* The offensive word filter (word_filter.h). The filter holds the
     * setting itself; gamefront.c reads and saves it with the rest of the
     * MENU preferences. */
    { bool fw = wordFilterIsEnabled() != 0;      if (settingsRowCheckbox(langGetText(STR_MENU_FILTER_WORDS),   &fw)) wordFilterSetEnabled(fw ? 1 : 0); }
}

/* Folder-picker glue for the Hosting tab's Upload Directory field. The
 * SDL folder dialog is async — its callback (may fire on another thread)
 * stashes the chosen path and a flag, and the next render frame applies it
 * via the write-through setter.  The editable InputText remains the primary
 * input and the fallback on platforms without a native folder dialog.
 * iOS shows none of the folder fields, so it has none of this glue. */
#if !BOLO_MOBILE
static char s_hostingPickedDir[FILENAME_MAX];
static bool s_hostingDirPicked = false;

static void SDLCALL hostingUploadDirDialogCallback(void *userdata,
                                                   const char *const *filelist,
                                                   int filter) {
    (void)userdata;
    (void)filter;
    if (filelist && filelist[0]) {
        SDL_strlcpy(s_hostingPickedDir, filelist[0], FILENAME_MAX);
        s_hostingDirPicked = true;
    }
}

/* Same async-picker glue for the Log Directory field. Kept on its own
 * statics so a pending pick can't cross-wire with the Upload Directory
 * picker above. */
static char s_hostingLogPickedDir[FILENAME_MAX];
static bool s_hostingLogDirPicked = false;

/* And again for the Scenario Directory field, on statics of its own for the
 * same reason. */
static char s_hostingScnPickedDir[FILENAME_MAX];
static bool s_hostingScnDirPicked = false;

static void SDLCALL hostingScenarioDirDialogCallback(void *userdata,
                                                     const char *const *filelist,
                                                     int filter) {
    (void)userdata;
    (void)filter;
    if (filelist && filelist[0]) {
        SDL_strlcpy(s_hostingScnPickedDir, filelist[0], FILENAME_MAX);
        s_hostingScnDirPicked = true;
    }
}

/* And for the Script Upload Directory field, on statics of its own for the
 * same reason. */
static char s_hostingScriptPickedDir[FILENAME_MAX];
static bool s_hostingScriptDirPicked = false;

static void SDLCALL hostingScriptUploadDirDialogCallback(void *userdata,
                                                         const char *const *filelist,
                                                         int filter) {
    (void)userdata;
    (void)filter;
    if (filelist && filelist[0]) {
        SDL_strlcpy(s_hostingScriptPickedDir, filelist[0], FILENAME_MAX);
        s_hostingScriptDirPicked = true;
    }
}

static void SDLCALL hostingLogDirDialogCallback(void *userdata,
                                                const char *const *filelist,
                                                int filter) {
    (void)userdata;
    (void)filter;
    if (filelist && filelist[0]) {
        SDL_strlcpy(s_hostingLogPickedDir, filelist[0], FILENAME_MAX);
        s_hostingLogDirPicked = true;
    }
}
#endif

/* One visibility row: the category label, a 4-way policy combo, and — only
 * while that combo reads Decay — the decay-seconds box.  The combo index is
 * the ViewPolicy value, the enum being in display order.  An edit comes back
 * in *policy / *secs with the matching flag set, so the caller pushes just
 * the field the host touched through that category's setter. */
static void hostingViewRow(const char *id, langid label, int *policy,
                           int *secs, bool *policyEdited, bool *secsEdited) {
    const char *modes[4] = {
        langGetText(STR_DLGLOBBY_VIEW_ALWAYS),
        langGetText(STR_DLGLOBBY_VIEW_KEY),
        langGetText(STR_DLGLOBBY_VIEW_DECAY),
        langGetText(STR_DLGLOBBY_VIEW_OFF)
    };
    *policyEdited = false;
    *secsEdited   = false;

    ImGui::PushID(id);
    settingsRowLabel(langGetText(label));
    /* While it reads Decay the seconds box and its word share the control
       column with the picker. */
    const float decayW = ImGui::GetFontSize() * 6.0f;
    const bool  decay  = (*policy == (int)viewPolicyDecay);
    if (decay) {
        settingsRowSplit(decayW +
                         ImGui::CalcTextSize(langGetText(STR_DLGLOBBY_VIEW_DECAY_SECS)).x +
                         ImGui::GetStyle().ItemSpacing.x * 2.0f);
    }
    if (ImGui::Combo("##policy", policy, modes, 4)) {
        *policyEdited = true;
    }
    if (decay) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(decayW);
        if (ImGui::InputInt("##decay", secs, 1, 5)) {
            *secsEdited = true;
        }
        ImGui::SameLine();
        ImGui::TextUnformatted(langGetText(STR_DLGLOBBY_VIEW_DECAY_SECS));
    }
    ImGui::PopID();
}

/* The name of a value row, in the name column; the widget follows in the
 * control column under a hidden "##" label. indent sets a setting that
 * depends on the one above it in. */
static void hostingLabel(langid label, int indent = 0,
                         const char *tip = nullptr) {
    settingsRowLabel(langGetText(label), tip, indent);
}

/* -------------------------------------------------------
 * Hosting tab — settings for the server the client spins up
 * when hosting from the game finder.  Shared by the pre-game
 * dialog, the lobby's panel and the in-game overlay.
 * ------------------------------------------------------- */
extern "C" void imguiSettingsRenderHostingTab(SettingsRenderCtx *ctx) {
    const SettingsServerLock lock = settingsServerLockNow(ctx);
    const bool rulesLocked = lock != SETTINGS_SERVER_LOCK_NONE;
    settingsServerLockLine(lock);
    ImGui::BeginDisabled(lock == SETTINGS_SERVER_LOCK_ALL);

    /* ---- Port ---- */
    {
        int port = gameFrontHostingPort;
        hostingLabel(STR_DLGSETTINGS_HOSTING_PORT);
        if (ImGui::InputInt("##hostingport", &port)) {
            if (port < 1024)  port = 1024;
            if (port > 65535) port = 65535;
            gameFrontSetHostingPort((unsigned short)port);
        }
    }

    /* ---- Server name and description ----
     * What the game finder shows for a game hosted from here: the name in
     * place of this host's address, the description when a player points
     * at or selects the game. Same shape as the directory fields below: the
     * buffer follows the setting until the field is being edited, and the
     * edit is committed on Enter or when the field loses focus. The setters
     * sanitise, so what the field shows afterwards is what goes out. The
     * buffers hold the wire caps (32 / 200 bytes) plus the NUL, so ImGui
     * stops typing at the cap. */
    {
        static char nameBuf[sizeof(gameFrontHostingServerName)];
        static char descBuf[sizeof(gameFrontHostingServerDesc)];
        static bool nameEditing = false;
        static bool descEditing = false;
        if (!nameEditing) {
            SDL_strlcpy(nameBuf, gameFrontHostingServerName, sizeof(nameBuf));
        }
        if (!descEditing) {
            SDL_strlcpy(descBuf, gameFrontHostingServerDesc, sizeof(descBuf));
        }
        hostingLabel(STR_DLGSETTINGS_HOSTING_SERVERNAME, 0,
                     langGetText(STR_DLGSETTINGS_HOSTING_SERVERNAME_TIP));
        bool nameCommit = ImGui::InputText("##hostingservername", nameBuf,
                                           sizeof(nameBuf),
                                           ImGuiInputTextFlags_EnterReturnsTrue);
        nameEditing = ImGui::IsItemActive();
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s",
                              langGetText(STR_DLGSETTINGS_HOSTING_SERVERNAME_TIP));
        }
        if (nameCommit || ImGui::IsItemDeactivatedAfterEdit()) {
            gameFrontSetHostingServerName(nameBuf);
        }
        hostingLabel(STR_DLGSETTINGS_HOSTING_SERVERDESC, 0,
                     langGetText(STR_DLGSETTINGS_HOSTING_SERVERDESC_TIP));
        bool descCommit = ImGui::InputText("##hostingserverdesc", descBuf,
                                           sizeof(descBuf),
                                           ImGuiInputTextFlags_EnterReturnsTrue);
        descEditing = ImGui::IsItemActive();
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s",
                              langGetText(STR_DLGSETTINGS_HOSTING_SERVERDESC_TIP));
        }
        if (descCommit || ImGui::IsItemDeactivatedAfterEdit()) {
            gameFrontSetHostingServerDesc(descBuf);
        }
    }

    /* ---- Spectators ---- */
    {
        bool allow = gameFrontHostingAllowSpec;
        if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_HOSTING_ALLOWSPEC), &allow)) {
            gameFrontSetHostingAllowSpec(allow);
        }
        /* Max stays visible but greyed when spectators are off; its value is
         * preserved so toggling back on restores the previous number. */
        ImGui::BeginDisabled(!allow);
        int maxSpec = gameFrontHostingMaxSpec;
        hostingLabel(STR_DLGSETTINGS_HOSTING_MAXSPEC, 1);
        if (ImGui::InputInt("##hostingmaxspec", &maxSpec)) {
            if (maxSpec < 1)  maxSpec = 1;
            if (maxSpec > 32) maxSpec = 32;
            gameFrontSetHostingMaxSpec(maxSpec);
        }
        /* Seconds behind the game that spectators watch; 0 is live. */
        int specDelay = gameFrontHostingSpecDelay;
        hostingLabel(STR_DLGSETTINGS_HOSTING_SPECDELAY, 1,
                     langGetText(STR_DLGSETTINGS_HOSTING_SPECDELAY_TIP));
        if (ImGui::InputInt("##hostingspecdelay", &specDelay, 5, 30)) {
            if (specDelay < 0) specDelay = 0;
            if (specDelay > HOSTING_SPEC_DELAY_MAX_SECS) {
                specDelay = HOSTING_SPEC_DELAY_MAX_SECS;
            }
            gameFrontSetHostingSpecDelay(specDelay);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s",
                              langGetText(STR_DLGSETTINGS_HOSTING_SPECDELAY_TIP));
        }
        ImGui::EndDisabled();
    }

    /* ---- Guests ---- */
    {
        /* Logged-out web players. The hosted server only tells WinBolo.net,
         * which decides whether such a player gets a join code. */
        bool allowGuests = gameFrontHostingAllowGuests;
        if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_HOSTING_ALLOWGUESTS),
                                &allowGuests,
                                langGetText(STR_DLGSETTINGS_HOSTING_ALLOWGUESTS_TIP))) {
            gameFrontSetHostingAllowGuests(allowGuests);
        }
    }

    /* ---- Pauses per player ----
     * The Pauses per player a hosted game's lobby starts with, and goes
     * back to when the lobby empties. The host can still change it in the
     * lobby, which does not change this setting. Same items as the lobby's
     * control. */
    {
        const char *pauseItems[SIM_PAUSES_PER_PLAYER_MAX + 1] = {
            langGetText(STR_DLGLOBBY_PAUSES_NONE), "1", "2", "3",
        };
        int pauseIdx = gameFrontHostingPausesPerPlayer;
        if (pauseIdx < 0) pauseIdx = 0;
        if (pauseIdx > SIM_PAUSES_PER_PLAYER_MAX) {
            pauseIdx = SIM_PAUSES_PER_PLAYER_MAX;
        }
        hostingLabel(STR_DLGSETTINGS_HOSTING_PAUSES);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s",
                              langGetText(STR_DLGSETTINGS_HOSTING_PAUSES_TIP));
        }
        if (ImGui::Combo("##hostingpauses", &pauseIdx, pauseItems,
                         SIM_PAUSES_PER_PLAYER_MAX + 1)) {
            gameFrontSetHostingPausesPerPlayer(pauseIdx);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s",
                              langGetText(STR_DLGSETTINGS_HOSTING_PAUSES_TIP));
        }
    }

    /* ---- Map scripts ---- */
    ImGui::BeginDisabled(rulesLocked);
    {
        bool runScripts = gameFrontHostingScripts;
        if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_HOSTING_SCRIPTS),
                                &runScripts)) {
            gameFrontSetHostingScripts(runScripts);
        }
        /* The narrower choice under it: what this host does with scripts
         * players send it. Off refuses them, and a map a player uploaded
         * here plays plainly even when it carries a scenario inside the .map
         * file; Allow keeps them for the session; Allow and keep saves them
         * to the directory below. Greyed while scripts are off altogether,
         * which already turns them down; the value is kept so switching
         * scripts back on restores what the host chose. */
        ImGui::BeginDisabled(!runScripts);
        {
            /* Combo display order is Off / Allow / Persist, but the enum
             * values are not in that order (ALLOW=0, OFF=1, PERSIST=2) — map
             * explicitly. */
            static const int kScriptPolicyByIndex[3] = {
                SCRIPT_UPLOAD_OFF, SCRIPT_UPLOAD_ALLOW, SCRIPT_UPLOAD_PERSIST
            };
            const char *scriptPolicyItems[3] = {
                langGetText(STR_DLGSETTINGS_HOSTING_UPLOAD_OFF),
                langGetText(STR_DLGSETTINGS_HOSTING_SCRIPTUPLOAD_SESSION),
                langGetText(STR_DLGSETTINGS_HOSTING_SCRIPTUPLOAD_KEEP)
            };
            int scriptIdx = 0;  /* default Off */
            for (int i = 0; i < 3; ++i) {
                if (kScriptPolicyByIndex[i] == gameFrontHostingScriptUploadPolicy) {
                    scriptIdx = i;
                    break;
                }
            }
            hostingLabel(STR_DLGSETTINGS_HOSTING_SCRIPTUPLOADS, 1);
            if (ImGui::Combo("##hostingscriptuploads", &scriptIdx,
                             scriptPolicyItems, 3)) {
                gameFrontSetHostingScriptUploadPolicy(
                    kScriptPolicyByIndex[scriptIdx]);
            }

            /* Directory and caps only bite on Persist (Off/Allow never keep
             * a script past the session). */
            if (gameFrontHostingScriptUploadPolicy == SCRIPT_UPLOAD_PERSIST) {
                /* Not on iOS: it has no folder picker, and its folders are
                   always the defaults in the app's own storage
                   (gamefront.c). */
#if !BOLO_MOBILE
                static char scriptDirBuf[FILENAME_MAX];
                static bool scriptDirEditing = false;
                if (s_hostingScriptDirPicked) {
                    gameFrontSetHostingScriptUploadDir(s_hostingScriptPickedDir);
                    s_hostingScriptDirPicked = false;
                }
                if (!scriptDirEditing) {
                    SDL_strlcpy(scriptDirBuf, gameFrontHostingScriptUploadDir,
                                sizeof(scriptDirBuf));
                }
                hostingLabel(STR_DLGSETTINGS_HOSTING_SCRIPTUPLOADDIR, 2);
                settingsRowSplitForButton(langGetText(STR_MAPEDIT_BROWSE));
                bool scriptCommit = ImGui::InputText(
                    "##hostingscriptuploaddirfield",
                    scriptDirBuf, sizeof(scriptDirBuf),
                    ImGuiInputTextFlags_EnterReturnsTrue);
                scriptDirEditing = ImGui::IsItemActive();
                if (scriptCommit || ImGui::IsItemDeactivatedAfterEdit()) {
                    gameFrontSetHostingScriptUploadDir(scriptDirBuf);
                }
                /* Distinct ID from the other Browse buttons, which share the
                 * same label and can be on screen at the same time. */
                ImGui::SameLine();
                ImGui::PushID("hostingscriptuploaddir");
                if (ImGui::Button(langGetText(STR_MAPEDIT_BROWSE))) {
                    SDL_Window *win = sdl3DrawGetWindow();
                    const char *loc = gameFrontHostingScriptUploadDir[0]
                                          ? gameFrontHostingScriptUploadDir
                                          : NULL;
                    nativeDialogShowOpenFolder(hostingScriptUploadDirDialogCallback,
                                               NULL, win, loc, false);
                }
                ImGui::PopID();
#endif

                int scriptMaxFiles = gameFrontHostingScriptUploadMaxFiles;
                hostingLabel(STR_DLGSETTINGS_HOSTING_UPLOAD_MAXFILES, 2);
                if (ImGui::InputInt("##hostingscriptuploadmaxfiles",
                                    &scriptMaxFiles)) {
                    if (scriptMaxFiles < 1)   scriptMaxFiles = 1;
                    if (scriptMaxFiles > 255) scriptMaxFiles = 255;
                    gameFrontSetHostingScriptUploadMaxFiles(scriptMaxFiles);
                }
                int scriptMaxStorage = gameFrontHostingScriptUploadMaxStorage;
                hostingLabel(STR_DLGSETTINGS_HOSTING_UPLOAD_MAXSTORAGE, 2);
                if (ImGui::InputInt("##hostingscriptuploadmaxstorage",
                                    &scriptMaxStorage)) {
                    if (scriptMaxStorage < 1)    scriptMaxStorage = 1;
                    if (scriptMaxStorage > 4095) scriptMaxStorage = 4095;
                    gameFrontSetHostingScriptUploadMaxStorage(scriptMaxStorage);
                }
            }

            /* Whether players may save a copy of this host's mods and
             * scenarios. Greyed with the rest, since a host that runs no
             * scripts has none to share. */
            /* The short name for the column; the full sentence opens the
               tip. */
            bool shareScripts = gameFrontHostingShareScripts;
            if (settingsRowCheckbox(
                    langGetText(STR_DLGSETTINGS_HOSTING_SHARESCRIPTS_SHORT),
                    &shareScripts,
                    langGetText(STR_DLGSETTINGS_HOSTING_SHARESCRIPTS), 1,
                    langGetText(STR_DLGSETTINGS_HOSTING_SHARESCRIPTS_TIP))) {
                gameFrontSetHostingShareScripts(shareScripts);
            }
        }
        ImGui::EndDisabled();

        /* The scenarios this host offers on their own, independently of any
         * map — what the lobby's mod chooser lists. Same shape as the Upload
         * Directory field below: an editable field that is the primary input
         * and the fallback where there is no native folder dialog, with
         * Browse filling it in. Not on iOS: it has no folder picker, and its
         * folders are always the defaults in the app's own storage
         * (gamefront.c). */
#if !BOLO_MOBILE
        static char scnDirBuf[FILENAME_MAX];
        static bool scnDirEditing = false;
        if (s_hostingScnDirPicked) {
            gameFrontSetHostingScenarioDir(s_hostingScnPickedDir);
            s_hostingScnDirPicked = false;
        }
        if (!scnDirEditing) {
            SDL_strlcpy(scnDirBuf, gameFrontHostingScenarioDir,
                        sizeof(scnDirBuf));
        }
        hostingLabel(STR_DLGSETTINGS_HOSTING_SCENARIODIR);
        settingsRowSplitForButton(langGetText(STR_MAPEDIT_BROWSE));
        bool scnCommit = ImGui::InputText(
            "##hostingscenariodirfield",
            scnDirBuf, sizeof(scnDirBuf), ImGuiInputTextFlags_EnterReturnsTrue);
        scnDirEditing = ImGui::IsItemActive();
        if (scnCommit || ImGui::IsItemDeactivatedAfterEdit()) {
            gameFrontSetHostingScenarioDir(scnDirBuf);
        }
        /* Distinct ID from the Upload Directory and Log Directory Browse
         * buttons, which share the same label and can be on screen at the
         * same time. */
        ImGui::SameLine();
        ImGui::PushID("hostingscenariodir");
        if (ImGui::Button(langGetText(STR_MAPEDIT_BROWSE))) {
            SDL_Window *win = sdl3DrawGetWindow();
            const char *loc = gameFrontHostingScenarioDir[0]
                                  ? gameFrontHostingScenarioDir : NULL;
            nativeDialogShowOpenFolder(hostingScenarioDirDialogCallback, NULL,
                                       win, loc, false);
        }
        ImGui::PopID();
#endif
    }
    ImGui::EndDisabled();

    /* ---- Map uploads ---- */
    {
        /* Combo display order is Off / Allow / Persist, but the enum values
         * are not in that order (ALLOW=0, OFF=1, PERSIST=2) — map explicitly. */
        static const int kPolicyByIndex[3] = {
            UPLOAD_POLICY_OFF, UPLOAD_POLICY_ALLOW, UPLOAD_POLICY_PERSIST
        };
        const char *policyItems[3] = {
            langGetText(STR_DLGSETTINGS_HOSTING_UPLOAD_OFF),
            langGetText(STR_DLGSETTINGS_HOSTING_UPLOAD_ALLOW),
            langGetText(STR_DLGSETTINGS_HOSTING_UPLOAD_PERSIST)
        };
        int idx = 1;  /* default Allow */
        for (int i = 0; i < 3; ++i) {
            if (kPolicyByIndex[i] == gameFrontHostingUploadPolicy) { idx = i; break; }
        }
        hostingLabel(STR_DLGSETTINGS_HOSTING_MAPUPLOADS);
        if (ImGui::Combo("##hostingmapuploads", &idx, policyItems, 3)) {
            gameFrontSetHostingUploadPolicy(kPolicyByIndex[idx]);
        }

        /* File/storage caps only bite on Persist (Off/Allow never write). */
        if (gameFrontHostingUploadPolicy == UPLOAD_POLICY_PERSIST) {
            /* Upload directory — editable text field is the primary input and
             * the fallback where no native folder dialog exists; Browse fills
             * it via SDL_ShowOpenFolderDialog. Not on iOS: it has no folder
             * picker, and its folders are always the defaults in the app's
             * own storage (gamefront.c). */
#if !BOLO_MOBILE
            static char dirBuf[FILENAME_MAX];
            static bool dirEditing = false;
            /* Apply a folder chosen on a previous frame. */
            if (s_hostingDirPicked) {
                gameFrontSetHostingUploadDir(s_hostingPickedDir);
                s_hostingDirPicked = false;
            }
            /* Re-seed from the global whenever the field isn't being edited,
             * so Browse results and the persisted value show without
             * clobbering in-progress typing. */
            if (!dirEditing) {
                SDL_strlcpy(dirBuf, gameFrontHostingUploadDir, sizeof(dirBuf));
            }
            hostingLabel(STR_DLGSETTINGS_HOSTING_UPLOADDIR, 1);
            settingsRowSplitForButton(langGetText(STR_MAPEDIT_BROWSE));
            bool commit = ImGui::InputText(
                "##hostinguploaddirfield",
                dirBuf, sizeof(dirBuf), ImGuiInputTextFlags_EnterReturnsTrue);
            dirEditing = ImGui::IsItemActive();
            if (commit || ImGui::IsItemDeactivatedAfterEdit()) {
                gameFrontSetHostingUploadDir(dirBuf);
            }
            ImGui::SameLine();
            if (ImGui::Button(langGetText(STR_MAPEDIT_BROWSE))) {
                SDL_Window *win = sdl3DrawGetWindow();
                const char *loc = gameFrontHostingUploadDir[0]
                                      ? gameFrontHostingUploadDir : NULL;
                nativeDialogShowOpenFolder(hostingUploadDirDialogCallback, NULL,
                                           win, loc, false);
            }
#endif

            int maxFiles = gameFrontHostingUploadMaxFiles;
            hostingLabel(STR_DLGSETTINGS_HOSTING_UPLOAD_MAXFILES, 1);
            if (ImGui::InputInt("##hostinguploadmaxfiles", &maxFiles)) {
                if (maxFiles < 1)   maxFiles = 1;
                if (maxFiles > 255) maxFiles = 255;
                gameFrontSetHostingUploadMaxFiles(maxFiles);
            }
            int maxStorage = gameFrontHostingUploadMaxStorage;
            hostingLabel(STR_DLGSETTINGS_HOSTING_UPLOAD_MAXSTORAGE, 1);
            if (ImGui::InputInt("##hostinguploadmaxstorage", &maxStorage)) {
                if (maxStorage < 1)    maxStorage = 1;
                if (maxStorage > 4095) maxStorage = 4095;
                gameFrontSetHostingUploadMaxStorage(maxStorage);
            }
        }
    }

    /* ---- Round logging ---- */
    {
        bool logging = gameFrontHostingLogging;
        if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_HOSTING_ENABLELOG),
                                &logging)) {
            gameFrontSetHostingLogging(logging);
        }
        if (gameFrontHostingLogging) {
            /* Log directory — editable text field is the primary input and
             * the fallback where no native folder dialog exists; Browse fills
             * it via SDL_ShowOpenFolderDialog. Not on iOS: it has no folder
             * picker, and its folders are always the defaults in the app's
             * own storage (gamefront.c). */
#if !BOLO_MOBILE
            static char logDirBuf[FILENAME_MAX];
            static bool logDirEditing = false;
            /* Apply a folder chosen on a previous frame. */
            if (s_hostingLogDirPicked) {
                gameFrontSetHostingLogDir(s_hostingLogPickedDir);
                s_hostingLogDirPicked = false;
            }
            /* Re-seed from the global whenever the field isn't being edited,
             * so Browse results and the persisted value show without
             * clobbering in-progress typing. */
            if (!logDirEditing) {
                SDL_strlcpy(logDirBuf, gameFrontHostingLogDir, sizeof(logDirBuf));
            }
            hostingLabel(STR_DLGSETTINGS_HOSTING_LOGDIR, 1);
            settingsRowSplitForButton(langGetText(STR_MAPEDIT_BROWSE));
            bool commit = ImGui::InputText(
                "##hostinglogdirfield",
                logDirBuf, sizeof(logDirBuf), ImGuiInputTextFlags_EnterReturnsTrue);
            logDirEditing = ImGui::IsItemActive();
            if (commit || ImGui::IsItemDeactivatedAfterEdit()) {
                gameFrontSetHostingLogDir(logDirBuf);
            }
            /* Distinct ID from the Upload Directory Browse button, which
             * shares the same label and can be on screen at the same time. */
            ImGui::SameLine();
            ImGui::PushID("hostinglogdir");
            if (ImGui::Button(langGetText(STR_MAPEDIT_BROWSE))) {
                SDL_Window *win = sdl3DrawGetWindow();
                const char *loc = gameFrontHostingLogDir[0]
                                      ? gameFrontHostingLogDir : NULL;
                nativeDialogShowOpenFolder(hostingLogDirDialogCallback, NULL,
                                           win, loc, false);
            }
            ImGui::PopID();
#endif

            /* Hand the finished round's log to players who ask for it, so
             * their post-game recap plays. Nested under logging because
             * there is nothing to serve without a recording. */
            bool serveReplays = gameFrontHostingServeReplays;
            if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_HOSTING_SERVEREPLAY),
                                    &serveReplays, nullptr, 1)) {
                gameFrontSetHostingServeReplays(serveReplays);
            }
        }
    }

    /* ---- Voice chat ----
     * What the hosted server does with the voice its clients send it.
     * Fixed when the server starts, so this is read at host time and there
     * is no lobby control for it. */
    {
        /* Combo display order is On / Off / Proximity, and the enum values
         * happen to run ON=0, OFF=1, PROXIMITY=2 — map explicitly anyway so
         * a later reordering of either list cannot silently mismatch. */
        static const int kVoiceByIndex[3] = {
            serverVoiceOn, serverVoiceOff, serverVoiceProximity
        };
        const char *voiceItems[3] = {
            langGetText(STR_DLGSETTINGS_HOSTING_VOICE_ON),
            langGetText(STR_DLGSETTINGS_HOSTING_VOICE_OFF),
            langGetText(STR_DLGSETTINGS_HOSTING_VOICE_PROXIMITY)
        };
        int idx = 0;  /* default On */
        for (int i = 0; i < 3; ++i) {
            if (kVoiceByIndex[i] == gameFrontHostingVoiceMode) { idx = i; break; }
        }
        hostingLabel(STR_DLGSETTINGS_HOSTING_VOICE, 0,
                     langGetText(STR_DLGSETTINGS_HOSTING_VOICE_TIP));
        if (ImGui::Combo("##hostingvoice", &idx, voiceItems, 3)) {
            gameFrontSetHostingVoiceMode(kVoiceByIndex[idx]);
        }
        /* Proximity is stored and sent but nothing acts on it yet, so say so
         * rather than let a host think picking it changed anything. */
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", langGetText(STR_DLGSETTINGS_HOSTING_VOICE_TIP));
        }
    }

#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__) && \
    !defined(WINBOLO_HIDE_LOBBY_BOT_HOSTS)
    /* ---- Bot Hosts ----
     * The dedicated server's -bothosts, -bothost-code and -bothostkey for a
     * game hosted from here (server_bothost_hosting.h); the next hosted game
     * applies them. The text fields follow the setting until they are being
     * edited, and commit on Enter or when they lose focus, as the server
     * name does. The list is checked with the server's own parser each time
     * the field's text changes, so a bad entry shows while it is typed. */
    {
        static char listBuf[SERVER_BOT_HOSTS_TEXT_LEN];
        static char keyBuf[SERVER_BOT_HOST_KEY_MAX + 1];
        static bool listEditing = false;
        static bool keyEditing = false;
        static char checkedText[SERVER_BOT_HOSTS_TEXT_LEN];
        static bool checkedOnce = false;
        static bool listOk = true;
        static char listErr[256];

        ImGui::SeparatorText(
            langGetText(STR_DLGSETTINGS_HOSTING_BOTHOSTS_GROUP));

        if (!listEditing) {
            SDL_strlcpy(listBuf, gameFrontHostingBotHosts, sizeof(listBuf));
        }
        hostingLabel(STR_DLGSETTINGS_HOSTING_BOTHOSTS);
        bool listCommit = ImGui::InputText("##hostingbothosts", listBuf,
                                           sizeof(listBuf),
                                           ImGuiInputTextFlags_EnterReturnsTrue);
        listEditing = ImGui::IsItemActive();
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s",
                              langGetText(STR_DLGSETTINGS_HOSTING_BOTHOSTS_TIP));
        }
        if (listCommit || ImGui::IsItemDeactivatedAfterEdit()) {
            gameFrontSetHostingBotHosts(listBuf);
        }
        if (!checkedOnce || strcmp(checkedText, listBuf) != 0) {
            SDL_strlcpy(checkedText, listBuf, sizeof(checkedText));
            listOk = serverBotHostListCheck(listBuf, listErr, sizeof(listErr));
            checkedOnce = true;
        }
        if (!listOk) {
            ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s %s",
                               langGetText(STR_DLGSETTINGS_HOSTING_BOTHOSTS_BAD),
                               listErr);
        }

        /* Official / Custom. A build with WINBOLO_BOTHOST_OFFICIAL_ONLY
         * shows Custom greyed, and its hosted game always uses Official. */
        {
            const bool officialOnly = botHostEmbedOfficialOnly();
            const char *codeItems[2] = {
                langGetText(STR_DLGSETTINGS_HOSTING_BOTHOSTCODE_OFFICIAL),
                langGetText(STR_DLGSETTINGS_HOSTING_BOTHOSTCODE_CUSTOM)
            };
            int code = (gameFrontHostingBotHostCustom && !officialOnly) ? 1 : 0;
            hostingLabel(STR_DLGSETTINGS_HOSTING_BOTHOSTCODE);
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0f);
            if (ImGui::BeginCombo("##hostingbothostcode", codeItems[code])) {
                for (int i = 0; i < 2; ++i) {
                    const bool locked = (i == 1 && officialOnly);
                    ImGui::BeginDisabled(locked);
                    if (ImGui::Selectable(codeItems[i], i == code)) {
                        gameFrontSetHostingBotHostCustom(i == 1);
                    }
                    ImGui::EndDisabled();
                    if (locked &&
                        ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                        ImGui::SetTooltip("%s", langGetText(
                            STR_DLGSETTINGS_HOSTING_BOTHOSTCODE_LOCKED));
                    }
                    if (i == code) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            } else if (ImGui::IsItemHovered()) {
                if (officialOnly) {
                    ImGui::SetTooltip("%s\n\n%s",
                        langGetText(STR_DLGSETTINGS_HOSTING_BOTHOSTCODE_TIP),
                        langGetText(STR_DLGSETTINGS_HOSTING_BOTHOSTCODE_LOCKED));
                } else {
                    ImGui::SetTooltip("%s",
                        langGetText(STR_DLGSETTINGS_HOSTING_BOTHOSTCODE_TIP));
                }
            }
        }

        if (!keyEditing) {
            SDL_strlcpy(keyBuf, gameFrontHostingBotHostKey, sizeof(keyBuf));
        }
        hostingLabel(STR_DLGSETTINGS_HOSTING_BOTHOSTKEY);
        bool keyCommit = ImGui::InputText("##hostingbothostkey", keyBuf,
                                          sizeof(keyBuf),
                                          ImGuiInputTextFlags_EnterReturnsTrue);
        keyEditing = ImGui::IsItemActive();
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s",
                              langGetText(STR_DLGSETTINGS_HOSTING_BOTHOSTKEY_TIP));
        }
        if (keyCommit || ImGui::IsItemDeactivatedAfterEdit()) {
            gameFrontSetHostingBotHostKey(keyBuf);
        }
    }
#endif

    /* ---- Visibility ----
     * The eight view rules a game hosted from here starts with: the
     * pill / base / allied-tank policies, classic mode, allies in trees,
     * positional sound, the overview window and line of sight.  The host can still change
     * them from the lobby once the game is up, and this dialog has no
     * path into a running game.  The setters persist to prefs and clamp
     * the seconds, so the values go through them untouched. */
    ImGui::BeginDisabled(rulesLocked);
    {
        int policy, secs;
        bool policyEdited, secsEdited;

        settingsRowHeading(langGetText(STR_DLGLOBBY_VISIBILITY_LBL));

        policy = gameFrontViewPillPolicy;
        secs   = gameFrontViewPillDecaySecs;
        hostingViewRow("viewpill", STR_DLGLOBBY_VIEW_PILL, &policy, &secs,
                       &policyEdited, &secsEdited);
        if (policyEdited) gameFrontSetViewPillPolicy(policy);
        if (secsEdited)   gameFrontSetViewPillDecaySecs(secs);

        policy = gameFrontViewBasePolicy;
        secs   = gameFrontViewBaseDecaySecs;
        hostingViewRow("viewbase", STR_DLGLOBBY_VIEW_BASE, &policy, &secs,
                       &policyEdited, &secsEdited);
        if (policyEdited) gameFrontSetViewBasePolicy(policy);
        if (secsEdited)   gameFrontSetViewBaseDecaySecs(secs);

        policy = gameFrontViewAllyPolicy;
        secs   = gameFrontViewAllyDecaySecs;
        hostingViewRow("viewally", STR_DLGLOBBY_VIEW_ALLY, &policy, &secs,
                       &policyEdited, &secsEdited);
        if (policyEdited) gameFrontSetViewAllyPolicy(policy);
        if (secsEdited)   gameFrontSetViewAllyDecaySecs(secs);

        bool classic = gameFrontClassicMode;
        if (settingsRowCheckbox(langGetText(STR_DLGLOBBY_CLASSIC_MODE_CB),
                                &classic,
                                langGetText(STR_DLGLOBBY_CLASSIC_MODE_TIP))) {
            gameFrontSetClassicMode(classic);
        }

        bool trees = gameFrontAlliesInTrees;
        if (settingsRowCheckbox(langGetText(STR_DLGLOBBY_ALLIES_TREES_CB),
                                &trees,
                                langGetText(STR_DLGLOBBY_ALLIES_TREES_TIP))) {
            gameFrontSetAlliesInTrees(trees);
        }

        bool sound = gameFrontPositionalSound;
        if (settingsRowCheckbox(langGetText(STR_DLGLOBBY_POSITIONAL_SOUND_CB),
                                &sound,
                                langGetText(STR_DLGLOBBY_POSITIONAL_SOUND_TIP))) {
            gameFrontSetPositionalSound(sound);
        }

        /* Which block of squares the map overview keeps live round the
         * player's own tank. A combo rather than a tick box because the
         * choice is a named mode, and the index is the OverviewWindow
         * value, so the entries are in enum order. */
        const char *windows[] = {
            langGetText(STR_DLGLOBBY_WINDOW_EXPANDED),
            langGetText(STR_DLGLOBBY_WINDOW_CLASSIC),
            langGetText(STR_DLGLOBBY_WINDOW_NONE),
        };
        int window = gameFrontOverviewWindow;
        ImGui::PushID("overviewwindow");
        settingsRowLabel(langGetText(STR_DLGLOBBY_OVERVIEW_WINDOW),
                         langGetText(STR_DLGLOBBY_OVERVIEW_WINDOW_TIP));
        if (ImGui::Combo("##window", &window, windows,
                         (int)OVERVIEW_WINDOW_COUNT)) {
            gameFrontSetOverviewWindow(window);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s",
                              langGetText(STR_DLGLOBBY_OVERVIEW_WINDOW_TIP));
        }
        ImGui::PopID();

        /* What stops the player seeing inside that block. A tick box
         * because there is one rule to turn on, though the setting
         * carries a selector so another rule can join it. */
        bool sight = (gameFrontLineOfSight != (int)lineOfSightOff);
        if (settingsRowCheckbox(langGetText(STR_DLGLOBBY_LINE_OF_SIGHT_CB),
                                &sight,
                                langGetText(STR_DLGLOBBY_LINE_OF_SIGHT_TIP))) {
            gameFrontSetLineOfSight(sight ? (int)lineOfSightBuildingsAndTrees
                                          : (int)lineOfSightOff);
        }

        /* The seven controls above are the lobby's Custom row in another
         * shape, so the choice behind them is recorded the same way. Left
         * out, a set made here would be overwritten on the next start by
         * whatever preset was remembered before it.
         *
         * saveCustom is true: everything these controls hold was typed in
         * here by hand, so a set that matches no preset is a set the
         * player made and is worth keeping.
         *
         * Not while they are locked: the lobby behind this panel is then
         * writing its live settings into the same preferences, and what it
         * passes through while a preset goes on is not a set the player
         * made. */
        if (!rulesLocked) {
            VisibilitySettings chosen;
            gameFrontGetVisibilitySettings(&chosen);
            gameFrontRememberVisibility(&chosen, true);
        }
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();

    ImGui::Spacing();
    settingsRowNote(langGetText(STR_DLGSETTINGS_HOSTING_APPLYNOTE));
}

#if !defined(__EMSCRIPTEN__)
/* -------------------------------------------------------
 * Network tab — port mapping, NAT traversal and the news
 * popup.  Shared by the pre-game dialog and the lobby's panel.
 * ------------------------------------------------------- */
extern "C" void imguiSettingsRenderNetworkTab(SettingsRenderCtx *ctx) {
#if !BOLO_MOBILE
    const SettingsServerLock lock = settingsServerLockNow(ctx);
    settingsServerLockLine(lock == SETTINGS_SERVER_LOCK_ALL
                               ? lock : SETTINGS_SERVER_LOCK_NONE);
    /* Port mapping and NAT traversal are not built for iOS. The short names
       for the column; each full sentence is the tip. */
    settingsRowNote(langGetText(STR_DLGSETTINGS_NET_HELP));
    ImGui::Spacing();
    ImGui::BeginDisabled(lock == SETTINGS_SERVER_LOCK_ALL);
    {
        bool b = gameFrontUseUpnp;
        if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_USE_UPNP_SHORT), &b,
                                langGetText(STR_DLGSETTINGS_USE_UPNP))) {
            gameFrontUseUpnp = b;
        }
    }
    {
        bool b = gameFrontUseNatTraversal;
        if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_USE_NATTRAV_SHORT), &b,
                                langGetText(STR_DLGSETTINGS_USE_NATTRAV))) {
            gameFrontUseNatTraversal = b;
        }
    }
    ImGui::EndDisabled();
#else
    (void)ctx;
#endif
    {
        const char *cur = newsPrefGetAutoShow();
        /* "unset" and "show" both default the checkbox to
         * checked; only an explicit "dontShow" unchecks it.
         * Toggling never writes "unset". */
        bool b = (strcmp(cur, "dontShow") != 0);
        if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_NEWS_AUTOSHOW_SHORT), &b,
                                langGetText(STR_DLGSETTINGS_NEWS_AUTOSHOW))) {
            newsPrefSetAutoShow(b ? "show" : "dontShow");
        }
    }
#if !BOLO_MOBILE && !defined(WINBOLO_HIDE_LOBBY_BOT_HOSTS)
    /* This computer's Bot Host max bots, before a join: the same saved
     * setting as the lobby's Max bots box (Dynamic, 0 to 16). 0 runs no
     * Bot Host here at all. Dynamic shows the bots the host offers now,
     * "Dynamic (4)", while it is connected to a server. */
    {
        const int max = botHostEmbedGetMax();
        char preview[48];
        BotHostEmbedStatus hostNow;
        botHostEmbedGetStatus(&hostNow);
        if (max < 0 && hostNow.running && hostNow.connected &&
            !hostNow.sameServer) {
            MessageArgs da = {};
            da.number = hostNow.slots;
            SDL_strlcpy(preview,
                        langGetTextFmt(STR_DLGLOBBY_BOTHOST_MAX_DYNAMIC_FMT,
                                       &da),
                        sizeof(preview));
        } else if (max < 0) {
            SDL_strlcpy(preview,
                        langGetText(STR_DLGSETTINGS_BOTHOST_MAX_AUTO),
                        sizeof(preview));
        } else {
            SDL_snprintf(preview, sizeof(preview), "%d", max);
        }
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(langGetText(STR_DLGSETTINGS_BOTHOST_MAX));
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", langGetText(STR_DLGSETTINGS_BOTHOST_MAX_TIP));
        }
        ImGui::SameLine();
        const ImGuiStyle &st = ImGui::GetStyle();
        ImGui::SetNextItemWidth(
            SDL_max(ImGui::CalcTextSize("00").x,
                  ImGui::CalcTextSize(preview).x)
            + st.FramePadding.x * 2.0f + ImGui::GetFrameHeight());
        int picked = max;
        if (ImGui::BeginCombo("##bothostmax", preview)) {
            for (int v = BOT_HOST_MAX_AUTO; v <= BOT_HOST_MAX_TOP; v++) {
                char item[32];
                if (v < 0) {
                    SDL_strlcpy(item,
                                langGetText(STR_DLGSETTINGS_BOTHOST_MAX_AUTO),
                                sizeof(item));
                } else {
                    SDL_snprintf(item, sizeof(item), "%d", v);
                }
                ImGui::PushID(v + 1);
                if (ImGui::Selectable(item, v == max)) picked = v;
                if (v < 0 && ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s",
                        langGetText(STR_DLGLOBBY_BOTHOST_MAX_DYNAMIC_TIP));
                }
                if (v == max) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            ImGui::EndCombo();
        } else if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", langGetText(STR_DLGSETTINGS_BOTHOST_MAX_TIP));
        }
        if (picked != max) {
            char text[16];
            botHostMaxFormat(picked, text, sizeof(text));
            prefsSetString(BOT_HOST_MAX_PREFS_SECTION,
                           BOT_HOST_MAX_PREFS_KEY, text);
            botHostEmbedSetMax(picked);
        }
    }
#endif
}
#endif

#if defined(__IPHONEOS__)
extern "C" void imguiSettingsRenderCrashReporting(void) {
    /* ---- Crash Reporting ---- */
    settingsRowHeading(langGetText(STR_DLGSETTINGS_CRASH_REPORTING));
    bool cr = iosCrashReportingGetEnabled();
    if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_ENABLE_CRASH), &cr,
                            langGetText(STR_DLGSETTINGS_CRASH_HELP))) {
        iosCrashReportingSetEnabled(cr);
    }
    settingsRowNote(langGetText(STR_DLGSETTINGS_CRASH_NEXTLAUNCH));
}
#endif

/* The blocking settings loop.  inTool is the call of the map editor or the
 * Log Viewer run inside WinBolo: the tool already has the window at the size
 * it wants and its own title in it, so the window is left alone, the tool's
 * last frame (backdrop) is drawn behind the panel in place of the background
 * game, and the tutorial button is left out because the tool has no way to
 * hand over to the tutorial. The Controls tab is left out too: its only
 * control opens key setup, which resizes and retitles the window, and the
 * keys it sets are the game's, not the tool's. */
static void settingsShowLoop(bool inTool, SDL_Texture *backdrop,
                             SettingsBackdropRedrawFn redraw) {
    SDL_Window *window = sdl3DrawGetWindow();
    SDL_Renderer *renderer = sdl3DrawGetRenderer();
    if (!window || !renderer) return;

    /* Save logical presentation */
    int savedLogW = 0, savedLogH = 0;
    SDL_RendererLogicalPresentation savedLogMode = SDL_LOGICAL_PRESENTATION_DISABLED;
    dialogSaveLogicalPresentation(renderer, &savedLogW, &savedLogH, &savedLogMode);

    int screenW, screenH;
    SDL_GetWindowSize(window, &screenW, &screenH);
    if (screenW <= 0 || screenH <= 0) { screenW = 1024; screenH = 768; }
    float s = dialogComputeScale(screenW, screenH);

    if (!inTool) {
#if !BOLO_MOBILE
        /* Keep the window at the same size as the welcome dialog */
        dialogSetWindowSize(window, 1024, 768);
        dialogSetWindowTitle(window, langGetText(STR_DLGSETTINGS_WINTITLE));
        SDL_SetWindowResizable(window, true);
#endif
        dialogRestorePosition(window);
    }
    SDL_ShowWindow(window);
    SDL_RaiseWindow(window);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    imguiRegisterPlatformOpenUrl();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.ConfigNavCursorVisibleAlways = true;
    io.IniFilename = nullptr;

    ImGui::StyleColorsDark();
    imguiApplyBoloTheme();
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    /* Scan available translations BEFORE loading fonts. The dropdown
     * displays each language's name in its native script (日本語, 한국어,
     * etc.); we need those codepoints in the atlas from the first
     * frame, otherwise the picker tofus the very entries the user
     * needs to click on. Re-scanning every frame would hit the disk
     * on every redraw; the picker is local to this dialog so a fresh
     * scan on next open is sufficient if a translator drops a new
     * file in data/lang/. */
    int            langCount = 0;
    LangFileEntry *langEntries = langPickerScan(&langCount);

    dialogApplyScaling(s);
    {
        float pickerFontSize = (s <= 1.05f) ? 18.0f : 20.0f * s;
        chainPickerNameGlyphs(langEntries, langCount, pickerFontSize);
    }

    /* Load current player name into the shared edit buffer */
    imguiSettingsSeedPlayerName();

    /* Background game */
    BgGame *bg = inTool ? nullptr : bgGameGetShared();
    bool hasBg = (bg != nullptr);
    Uint64 lastTickTime = SDL_GetTicks();

    /* Initialise WBN popup state and kick off token validation */
    imguiWinbolonetReset();
    imguiWinbolonetStartValidation();

    bool running = true;
    /* A quit taken while the tool's settings window was up (see the event
       loop); pushed again for the tool after the window closes. */
    bool quitForTool = false;
#if !defined(__ANDROID__)  /* iOS: key setup from the iPad's desktop layout */
    bool showKeySetup = false;
    /* Full screen pick from the Display tab, applied after Present alongside
       key setup: -1 = nothing pending, 0 = leave full screen, 1 = enter it. */
    signed char pendingFullScreen = -1;
#endif

    /* When the language picker reports a CJK-region change it sets
     * ctx.wantAtlasRebuild, which we translate into this flag and act on
     * after Present — rebuilding the atlas in-place so non-Latin glyphs
     * render in the same dialog session (no app restart needed). */
    bool        pendingFontRebuild = false;

    /* Set when the Skin combo changes.  gameFrontReloadSkins() destroys and
     * rebuilds the tile texture, so it runs after Present, not mid-frame. */
    bool        pendingSkinReload = false;

    while (running) {
#if defined(WINBOLO_SCENE3D)
        /* The 3D benchmark's runs have the window to themselves, at no frame
           cap, with the background game held where it is. */
        if (imguiBench3dRunning()) {
            bool close = false, quitApp = false;
            imguiBench3dShellFrame(window, renderer, &close, &quitApp);
            if (close) running = false;
            /* As the event loop below takes a quit: handed back to the tool,
               or to the game's own quit. */
            if (quitApp && inTool) quitForTool = true;
            if (quitApp && !inTool) dialogRequestQuit();
            lastTickTime = SDL_GetTicks();
            continue;
        }
#endif
        Uint64 frameCapStart = dialogFrameCapBegin();
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            /* The 2D/3D switch, as in a game; the background game follows
               the setting it changes. */
            sdl3ImguiView3dSwitchEvent(&ev);
            ImGui_ImplSDL3_ProcessEvent(&ev);
            dialogHandleGamepadCancelEvent(window, &ev);
            if (dialogHandleDevicePresetEvent(window, &ev)) continue;
            dialogHandleWindowMoveResize(window, &ev);
            if (inTool) {
                /* The tool decides whether a quit ends the application (the
                 * editor may have an unsaved map to ask about); the quit is
                 * handed back to it once this window has closed. */
                DialogQuitAction qa = dialogQuitClassify(&ev, SDL_GetWindowID(window));
                if (qa == DIALOG_QUIT_APPLICATION) quitForTool = true;
                if (qa != DIALOG_QUIT_NONE) running = false;
            } else if (dialogHandleQuitEvent(window, &ev)) {
                running = false;
            }
        }

        /* Tick the background game */
        if (hasBg && !bg->paused) {
            bgGameTickFixed(bg, &lastTickTime);
        } else if (hasBg && bg->paused) {
            lastTickTime = SDL_GetTicks();
        }

#if defined(WINBOLO_VOICE)
        /* This dialog owns the event loop while it is up, so the voice pump
         * the in-game loop normally runs has to happen here too — otherwise
         * the loopback test is silent whenever settings are opened before a
         * game starts. NULL because this is the pre-game dialog: it has no
         * client (its own SettingsRenderCtx sets cs to null), so only the
         * local loopback path runs. */
        voiceTick(NULL);
#endif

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

        /* Transparent full-screen host window */
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2((float)winW, (float)winH));
        ImGui::SetNextWindowBgAlpha(0.0f);
        ImGui::Begin("##SettingsBg", nullptr,
                     ImGuiWindowFlags_NoTitleBar |
                     ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);

        /* Centered overlay panel, 80% of the window wide so the tab names
           fit whole: never narrower than the 680px it used to be, and no
           wider than 900px, past which the settings only gain empty space. */
        float panelW = SDL_clamp((float)winW * 0.8f, 680.0f * s, 900.0f * s);
        float panelH = 580.0f * s;
        if (panelW > (float)winW * 0.95f) panelW = (float)winW * 0.95f;
        if (panelH > (float)winH * 0.95f) panelH = (float)winH * 0.95f;

        ImGui::SetNextWindowPos(ImVec2(((float)winW - panelW) * 0.5f, ((float)winH - panelH) * 0.5f));
        ImGui::SetNextWindowSize(ImVec2(panelW, panelH));
        ImGui::SetNextWindowBgAlpha(0.85f);
        ImGui::Begin("##SettingsPanel", nullptr,
                     ImGuiWindowFlags_NoTitleBar |
                     ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse);

        /* Top-right close X. */
        if (WBUI::DrawPanelCloseX()) {
            running = false;
        }

        /* Title */
        {
            ImGui::SetWindowFontScale(1.4f);
            const char *title = langGetText(STR_DLGSETTINGS_TITLE);
            ImVec2 textSize = ImGui::CalcTextSize(title);
            ImGui::SetCursorPosX((panelW - textSize.x) * 0.5f);
            ImGui::Text("%s", title);
            ImGui::SetWindowFontScale(1.0f);
        }
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        /* Scrollable content region so the Close footer below stays pinned and
         * always visible no matter how tall the settings list grows. */
        float settingsFooterH = ImGui::GetFrameHeightWithSpacing() +
                                ImGui::GetStyle().ItemSpacing.y * 3.0f + 4.0f;
        ImGui::BeginChild("##settingsScroll", ImVec2(0.0f, -settingsFooterH), ImGuiChildFlags_NavFlattened);

        SettingsRenderCtx ctx = {};
        ctx.cs = nullptr;
        ctx.inGame = false;
        ctx.pendingZoom = 255;
        ctx.pendingFullScreen = -1;

        /* Controller tab cycling: shoulder buttons (or the Steam menu-tab
           actions where the pad is hidden from SDL) step through the visible
           tabs, skipping any that aren't present and wrapping at the ends. */
        enum { STAB_GENERAL, STAB_DISPLAY, STAB_SKIN, STAB_3D, STAB_SOUND, STAB_CONTROLS, STAB_GAMEHUD, STAB_HOSTING, STAB_WORKSHOP, STAB_LAST, STAB_BLOCKED, STAB_COUNT };
        static int s_pgActiveTab = STAB_GENERAL;
        static int s_pgForceTab  = -1;
        bool present[STAB_COUNT];
        present[STAB_GENERAL] = true;
        present[STAB_DISPLAY] = true;
        present[STAB_SKIN]    = true;
        /* The 3D view's settings, wherever the 3D view is built; the touch
           layout has no 3D view to set. */
#if IMGUI_SETTINGS_3D_TAB
        present[STAB_3D]      = !uiModeIsTablet();
#else
        present[STAB_3D]      = false;
#endif
        present[STAB_SOUND]   = true;
        present[STAB_GAMEHUD] = true;
        /* The blocked-players list is local on every platform, the web
           included (localStorage there). */
        present[STAB_BLOCKED] = true;
        /* Mobile can host too; a browser tab can't listen for connections. */
#if defined(__EMSCRIPTEN__)
        present[STAB_HOSTING] = false;
#else
        present[STAB_HOSTING] = true;
#endif
#if !defined(__ANDROID__)  /* iOS: the iPad's desktop layout only, by the tablet test */
        present[STAB_CONTROLS] = !uiModeIsTablet() && !inTool;
#else
        present[STAB_CONTROLS] = false;
#endif
        /* UPnP, NAT traversal and the news popup mean nothing in a browser.
           iOS and Android show the tab for the news popup alone. */
#if !defined(__EMSCRIPTEN__)
        present[STAB_LAST]     = true;
#else
        present[STAB_LAST]     = false;
#endif
        /* The Workshop's module is desktop only, and the tab needs Steam. */
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
        present[STAB_WORKSHOP] = steam_workshop_available();
#else
        present[STAB_WORKSHOP] = false;
#endif
        {
            int shift = (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) ? 1 : 0)
                      - (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) ? 1 : 0);
            if (shift == 0) shift = imguiSteamNavConsumeMenuTabShift();
            if (shift != 0) {
                int i = s_pgActiveTab;
                do { i = (i + shift + STAB_COUNT) % STAB_COUNT; } while (!present[i] && i != s_pgActiveTab);
                s_pgForceTab = i;
            }
            /* WINBOLO_DEBUG_SETTINGS3D, for machines with nobody at them:
               the dialog opens on its 3D tab. */
            static bool debugTab = false;
            if (!debugTab) {
                debugTab = true;
                if (debugSwitchGet("WINBOLO_DEBUG_SETTINGS3D") != nullptr &&
                    present[STAB_3D]) {
                    s_pgForceTab = STAB_3D;
                }
            }
        }

        /* With ten tabs the bar is wider than a 1280-wide window: it scrolls,
           so every name is shown whole, and the chosen tab is brought into
           view. */
        if (ImGui::BeginTabBar("##settingsTabs",
                               ImGuiTabBarFlags_FittingPolicyScroll)) {
            if (ImGui::BeginTabItem(langGetText(STR_DLGLOBBY_CHAT_GENERAL), nullptr,
                    s_pgForceTab == STAB_GENERAL ? ImGuiTabItemFlags_SetSelected : 0)) {
                s_pgActiveTab = STAB_GENERAL;
                ImGui::BeginChild("##generalPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
                settingsRowsBegin("##rows");
                imguiSettingsRenderGeneralTab(&ctx);
                imguiSettingsRenderLanguagePicker(langEntries, langCount, &ctx);

                /* ---- Tutorial ---- */
                if (!inTool) {
                    settingsRowHeading(langGetText(STR_DLGSETTINGS_TUTORIAL));
                    settingsRowValueOnly();
                    if (ImGui::Button(langGetText(STR_DLGSETTINGS_PLAY_TUTORIAL), ImVec2(dialogFontW(140.0f), 0))) {
                        gameFrontRequestPlayTutorial();
                        running = false;  /* Close settings; openSettings handler routes to openTutorial. */
                    }
                    imguiHandOnHover();
                    {
                        bool showOnMain = gameFrontGetShowTutorialButton();
                        if (settingsRowCheckbox(langGetText(STR_DLGSETTINGS_SHOW_ON_MAIN), &showOnMain)) {
                            gameFrontSetShowTutorialButton(showOnMain);
                        }
                    }
                }

#if defined(__IPHONEOS__)
                imguiSettingsRenderCrashReporting();
#endif
                settingsRowsEnd();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_DISPLAY), nullptr,
                    s_pgForceTab == STAB_DISPLAY ? ImGuiTabItemFlags_SetSelected : 0)) {
                s_pgActiveTab = STAB_DISPLAY;
                ImGui::BeginChild("##displayPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
                settingsRowsBegin("##rows");
                imguiSettingsRenderDisplayTab(&ctx);
                settingsRowsEnd();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_TAB_SKIN), nullptr,
                    s_pgForceTab == STAB_SKIN ? ImGuiTabItemFlags_SetSelected : 0)) {
                s_pgActiveTab = STAB_SKIN;
                ImGui::BeginChild("##skinPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
                settingsRowsBegin("##rows");
                imguiSettingsRenderSkinTab(&ctx);
                settingsRowsEnd();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
#if IMGUI_SETTINGS_3D_TAB
            if (present[STAB_3D] &&
                ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_TAB_3D), nullptr,
                    s_pgForceTab == STAB_3D ? ImGuiTabItemFlags_SetSelected : 0)) {
                s_pgActiveTab = STAB_3D;
                ImGui::BeginChild("##view3dPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
                settingsRowsBegin("##rows");
                imguiSettingsRender3dTab(&ctx);
                settingsRowsEnd();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
#endif
            if (ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_SOUND), nullptr,
                    s_pgForceTab == STAB_SOUND ? ImGuiTabItemFlags_SetSelected : 0)) {
                s_pgActiveTab = STAB_SOUND;
                ImGui::BeginChild("##soundPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
                settingsRowsBegin("##rows");
                imguiSettingsRenderSoundTab(&ctx);
                settingsRowsEnd();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
#if !defined(__ANDROID__)
            if (present[STAB_CONTROLS]) {
                if (ImGui::BeginTabItem(langGetText(STR_LV_WIN_CONTROLS), nullptr,
                        s_pgForceTab == STAB_CONTROLS ? ImGuiTabItemFlags_SetSelected : 0)) {
                    s_pgActiveTab = STAB_CONTROLS;
                    ImGui::BeginChild("##controlsPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
                    settingsRowsBegin("##rows");
                    imguiSettingsRenderControlsTab(&ctx);
                    settingsRowsEnd();
                    ImGui::EndChild();
                    ImGui::EndTabItem();
                }
            }
#endif
            if (ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_TAB_GAMEHUD), nullptr,
                    s_pgForceTab == STAB_GAMEHUD ? ImGuiTabItemFlags_SetSelected : 0)) {
                s_pgActiveTab = STAB_GAMEHUD;
                ImGui::BeginChild("##gamehudPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
                settingsRowsBegin("##rows");
                imguiSettingsRenderGameHudTab(&ctx);
                settingsRowsEnd();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
#if !defined(__EMSCRIPTEN__)
            if (ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_TAB_HOSTING), nullptr,
                    s_pgForceTab == STAB_HOSTING ? ImGuiTabItemFlags_SetSelected : 0)) {
                s_pgActiveTab = STAB_HOSTING;
                ImGui::BeginChild("##hostingPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
                settingsRowsBegin("##rows");
                imguiSettingsRenderHostingTab(&ctx);
                settingsRowsEnd();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
#endif
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
            if (present[STAB_WORKSHOP] &&
                ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_WORKSHOP_HEADING), nullptr,
                    s_pgForceTab == STAB_WORKSHOP ? ImGuiTabItemFlags_SetSelected : 0)) {
                s_pgActiveTab = STAB_WORKSHOP;
                ImGui::BeginChild("##workshopPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
                imguiSettingsWorkshopSection();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
#endif
#if !defined(__EMSCRIPTEN__)  /* see present[STAB_LAST] */
            if (ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_NETWORK), nullptr,
                    s_pgForceTab == STAB_LAST ? ImGuiTabItemFlags_SetSelected : 0)) {
                s_pgActiveTab = STAB_LAST;
                ImGui::BeginChild("##networkPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
                settingsRowsBegin("##rows");
                imguiSettingsRenderNetworkTab(&ctx);
                settingsRowsEnd();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
#endif
            if (ImGui::BeginTabItem(langGetText(STR_DLGSETTINGS_TAB_BLOCKED), nullptr,
                    s_pgForceTab == STAB_BLOCKED ? ImGuiTabItemFlags_SetSelected : 0)) {
                s_pgActiveTab = STAB_BLOCKED;
                ImGui::BeginChild("##blockedPanel", ImVec2(0, 0), ImGuiChildFlags_NavFlattened);
                imguiSettingsRenderBlockedTab(&ctx);
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        s_pgForceTab = -1;

#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
        /* The "Keep this display mode?" box, drawn whichever tab is open; a
           revert records its change in ctx as Apply does. */
        imguiDisplayModeKeepBox(&ctx);
#endif

        /* Translate the language picker's CJK-rebuild request into the
           pre-game atlas-rebuild flag consumed after Present.  Additive:
           never clobber an already-pending rebuild. */
        if (ctx.wantAtlasRebuild) pendingFontRebuild = true;
        /* Same deal for a skin change: the reload happens after Present. */
        if (ctx.wantSkinReload) pendingSkinReload = true;
#if !defined(__ANDROID__)
        /* The shared Controls tab requests key setup via the flag; honour it
           through the existing showKeySetup teardown below. */
        if (ctx.wantKeySetup) showKeySetup = true;
        /* The Display tab's full screen tick rides the same teardown: the
           window changes size, so the context has to be rebuilt for it. */
        if (ctx.pendingFullScreen >= 0) pendingFullScreen = ctx.pendingFullScreen;
#endif

        ImGui::EndChild(); /* ##settingsScroll */

        /* Close is affirmative here ("I'm done, keep settings"), not a
         * cancel-equivalent — Settings has no destructive action to
         * back out of, changes apply live. Use the confirm slot so it
         * gets default primary styling, not the muted Cancel grey. */
        int f = WBUI::DialogFooter(/*cancelLabel*/ nullptr,
                                   /*confirmLabel*/ langGetText(STR_CLOSE));
        if (f != WBUI::FOOTER_NONE) {
            running = false;
        }

        ImGui::End(); /* ##SettingsPanel */
        ImGui::End(); /* ##SettingsBg */

#if defined(WINBOLO_SCENE3D)
        /* The Benchmark window, over the panel. Drawn after the panel's
           Close row, so the Escape that closes the window is not also seen
           there as closing Settings. */
        imguiBench3dPopup(&ctx);
#endif

        sdl3ImguiView3dSwitchNotice();
        dialogDrawNavOutline();
        keyboardUpdate();   /* controller text entry for this dialog's fields */
        ImGui::Render();
        SDL_SetRenderDrawColor(renderer, 30, 30, 30, 255);
        SDL_RenderClear(renderer);

        /* Render background game with overlay */
        if (hasBg) {
            bgGameRender(bg, renderer, winW, winH);
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 140);
            SDL_FRect overlayRect = { 0, 0, (float)winW, (float)winH };
            SDL_RenderFillRect(renderer, &overlayRect);
        } else if (backdrop) {
            /* The tool's frame from before the window opened, dimmed
             * the same way. Stretched over the whole target, which is the
             * size it was read at unless the window is resized meanwhile. */
            SDL_RenderTexture(renderer, backdrop, nullptr, nullptr);
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 140);
            SDL_RenderFillRect(renderer, nullptr);
        }

        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
#if defined(WINBOLO_SCENE3D)
        /* The Skin row's turntable is let go of once it has gone unseen for
           a moment: on another tab, or scrolled out of sight. */
        skinTurntable3dReleaseIfUnseen();
#endif
        sdl3DrawDebugFrameDump(); /* the WINBOLO_DEBUG_UI script; nothing without it */
        SDL_RenderPresent(renderer);
        /* sync cloud prefs from menus (login join + debounced upload) */
        const bool prefsMovedWindow = dialogPumpPrefsMovedWindow(window);
        dialogFrameCapEnd(frameCapStart);

        /* Rebuild the font atlas in-place when the user picks a
         * language whose CJK requirement differs from the one that's
         * currently baked into the atlas. Doing this between Present
         * and the next NewFrame is safe — no draw commands are
         * pending against the old font texture. We re-add Inter (and
         * the chained CJK font, picked up automatically inside
         * imguiLoadBoloFontSized via gameFrontGetLanguageCode) at the
         * same pixel size dialogApplyScaling() used so the dialog's
         * style metrics still match. The SDL3 backend exposes the
         * ImGuiBackendFlags_RendererHasTextures contract, so atlas
         * texture lifecycle (WantDestroy on the old, WantCreate on
         * the new) is handled automatically inside the next
         * RenderDrawData call — we don't need to drive it manually. */
        if (pendingFontRebuild) {
            /* Mirror dialogApplyScaling() — `s` already includes the
               Deck multiplier from dialogComputeScale, so the rebuilt
               atlas matches what the dialog opened with. */
            float fontSize = (s <= 1.05f) ? 18.0f : 20.0f * s;
            ImGui::GetIO().Fonts->Clear();
            imguiLoadBoloFont(fontSize);
            chainPickerNameGlyphs(langEntries, langCount, fontSize);
            pendingFontRebuild = false;
        }

        /* Rebuild the tile sheet and sound set for a new skin here, between
         * Present and the next NewFrame — the old tile texture may still be
         * referenced by draw data before Present. */
        if (pendingSkinReload) {
            pendingSkinReload = false;
            gameFrontReloadSkins();
            /* The tool's frame behind the window, drawn again in the new
             * skin (imguiSettingsShowInTool). */
            if (inTool && redraw != nullptr) {
                SDL_Texture *again = redraw();
                if (again != nullptr) backdrop = again;
            }
        }

#if !defined(__ANDROID__)
        /* Two things need the dialog's ImGui context torn down and rebuilt
           between Present and the next NewFrame: running key setup, which owns
           the context while it is up, and a full screen change, which lands the
           dialog on a differently sized surface.  Both rebuild from the live
           window size below, so they share one block. */
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
        /* The Window group's kind of full screen changes the window's size
           as the flag does, so it rides the same block. */
        const bool displayPending = imguiDisplayModeHasPending();
#else
        const bool displayPending = false;
#endif
        if (showKeySetup || pendingFullScreen >= 0 || displayPending ||
            prefsMovedWindow) {
            bool        doKeySetup   = showKeySetup;
            signed char doFullScreen = pendingFullScreen;
            showKeySetup = false;
            pendingFullScreen = -1;

            /* Tear down current ImGui context */
            ImGui_ImplSDLRenderer3_Shutdown();
            ImGui_ImplSDL3_Shutdown();
            ImGui::DestroyContext();

            /* Run the key setup dialog (blocking) */
            if (doKeySetup) imguiKeySetupShow();

            /* Move the window before the size is read back; the SyncWindow
               inside makes the new size readable straight away. The kind
               first, so the flag going on goes straight to it. */
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
            if (displayPending) imguiDisplayModeApplyPending();
#endif
            if (doFullScreen >= 0) windowFullScreenChoose(doFullScreen != 0);

            /* Re-create ImGui context for the settings loop */
            SDL_GetWindowSize(window, &screenW, &screenH);
            if (screenW <= 0 || screenH <= 0) { screenW = 1024; screenH = 768; }
            s = dialogComputeScale(screenW, screenH);

            IMGUI_CHECKVERSION();
            ImGui::CreateContext();
            imguiRegisterPlatformOpenUrl();
            ImGuiIO &ioNew = ImGui::GetIO();
            ioNew.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
            ioNew.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
            ioNew.ConfigNavCursorVisibleAlways = true;
            ioNew.IniFilename = nullptr;

            ImGui::StyleColorsDark();
            imguiApplyBoloTheme();
            ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
            ImGui_ImplSDLRenderer3_Init(renderer);
            dialogApplyScaling(s);
            {
                /* `s` already factors in the Deck multiplier from
                   dialogComputeScale, so 20*s matches the dialog's
                   main font size. */
                float pickerFontSize = (s <= 1.05f) ? 18.0f : 20.0f * s;
                chainPickerNameGlyphs(langEntries, langCount, pickerFontSize);
            }
            /* The shared name buffer is file-scope; re-seed it for the
               rebuilt context alongside the language/atlas resync. */
            imguiSettingsSeedPlayerName();

            /* Which tab is open lived in the context we just destroyed, so the
               tab bar would come back on the first one.  s_pgActiveTab is file
               scope and survived; force the bar back to it so the player lands
               where they left off — on Display for a full screen tick, on
               Controls coming back out of key setup. */
            s_pgForceTab = s_pgActiveTab;
#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
            /* A Keep box up before the rebuild opens again after it. */
            imguiDisplayModeSurfaceRebuilt();
#endif

            if (!inTool) {
                dialogSetWindowSize(window, 1024, 768);
                dialogSetWindowTitle(window, langGetText(STR_DLGSETTINGS_WINTITLE));
            }

            lastTickTime = SDL_GetTicks();
        }
#endif
    }

#if defined(WINBOLO_VOICE)
    /* The Sound tab holds the microphone open for its level meter. That hold
     * lasts a quarter of a second from the last frame that drew the tab, and
     * it is a voice tick after that which releases the device.
     * Nothing ticks voice at the menu we are handing back to, so the release
     * has to happen here or the recording device runs on with no-one draining
     * it. The in-game overlay needs no such call: the game loop keeps
     * ticking. */
    voiceSettingsSectionClosed();
#endif

#if !BOLO_MOBILE && !defined(__EMSCRIPTEN__)
    /* Closed with the Keep box up: the last display mode goes back. */
    imguiDisplayModeDialogClosed();
#endif

#if defined(WINBOLO_SCENE3D)
    /* Runs still going when the window closed are stopped, putting back the
     * skin and VSync before the settings are written below; their results go
     * with the dialog. */
    imguiBench3dDialogClosed();
    /* The Skin row's turntable goes with the window: its views and all it
     * holds on the GPU. */
    skinTurntable3dRelease();
#endif

    /* Flush the in-memory settings (player name, address/ports, language,
     * keys, tank options, ...) into the prefs document now the dialog has
     * closed, so anything changed here marks the doc sync-dirty and rides the
     * debounced cloud upload — the same persistence Key Setup gets on OK.
     * prefsSetString skips unchanged values, so closing without edits writes
     * nothing and triggers no upload. */
    {
        keyItems liveKeys;
        windowGetKeys(&liveKeys);
        gameFrontPutPrefs(&liveKeys);
    }

    dialogDismissKeyboard(window);
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();

    if (langEntries) {
        langPickerFreeEntries(langEntries, langCount);
    }

    dialogRestoreLogicalPresentation(renderer, savedLogW, savedLogH, savedLogMode);

#if !BOLO_MOBILE
    SDL_SetWindowResizable(window, true);
#endif

    SDL_FlushEvent(SDL_EVENT_QUIT);

    if (quitForTool) {
        SDL_Event quitEv;
        SDL_zero(quitEv);
        quitEv.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&quitEv);
    }
}

extern "C" void imguiSettingsShow(void) {
    settingsShowLoop(false, nullptr, nullptr);
}

extern "C" void imguiSettingsShowInTool(SDL_Texture *backdrop,
                                        SettingsBackdropRedrawFn redraw) {
    settingsShowLoop(true, backdrop, redraw);
}

/* ---- Blocked players ------------------------------------------------------
 * The saved mute list (client_frontend/mute_session.h) as a table: who is in
 * it, which of their chat, voice and pings are kept out, and a way to take
 * them off it. Below that, an add-by-name field for a WinBolo.net account, and
 * the players seen this session, so someone can be blocked after they have
 * left the game. Shown in both settings shells and on every platform: the
 * list is local, kept beside WinBolo.json or, in the browser, in
 * localStorage. */

/* The verified shield and the "WinBolo.net" word after a name, or the amber
 * "unverified name" tag. */
static void blockedDrawKindTag(bool verified) {
    ImGui::SameLine();
    if (verified) {
        const float px = ImGui::GetFontSize();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() +
                             (ImGui::GetTextLineHeight() - px) * 0.5f);
        imguiShieldBadge(px, IM_COL32(90, 160, 240, 255));
        imguiHelpTooltip(langGetText(STR_PLAYER_TIP_WBN_VERIFIED));
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.40f, 0.65f, 0.95f, 1.0f));
        ImGui::SetWindowFontScale(0.85f);
        ImGui::TextUnformatted(langGetText(STR_BLOCKED_TAG_WBN));
        ImGui::SetWindowFontScale(1.0f);
        ImGui::PopStyleColor();
    } else {
        ImGui::SetWindowFontScale(0.85f);
        imguiUnverifiedTag(langGetText(STR_BLOCKED_TAG_UNVERIFIED));
        ImGui::SetWindowFontScale(1.0f);
        imguiHelpTooltip(langGetText(STR_BLOCKED_TIP_UNVERIFIED));
    }
}

/* One switch cell: the switch and the word for its state beside it. */
static bool blockedSwitchCell(const char *id, bool *on) {
    bool changed = imguiSwitch(id, on);
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", langGetText(*on ? STR_BLOCKED_STATE_BLOCKED
                                              : STR_BLOCKED_STATE_ALLOWED));
    return changed;
}

extern "C" void imguiSettingsRenderBlockedTab(SettingsRenderCtx *ctx) {
    (void)ctx;
    MuteList *list = muteSessionList();
    const float em = ImGui::GetFontSize();

    ImGui::SeparatorText(langGetText(STR_DLGSETTINGS_TAB_BLOCKED));
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", langGetText(STR_BLOCKED_HELP));
    ImGui::PopStyleColor();
    if (muteSessionLoadHadProblem()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.75f, 0.30f, 1.0f));
        ImGui::TextWrapped("%s", langGetText(STR_BLOCKED_LOAD_PROBLEM));
        ImGui::PopStyleColor();
    }
    ImGui::Spacing();

    /* ---- The list ---- */
    int removeIdx = -1;
    bool changed = false;
    if (list->count == 0) {
        ImGui::TextDisabled("%s", langGetText(STR_BLOCKED_EMPTY));
    } else if (ImGui::BeginTable("##blockedList", 5,
                                 ImGuiTableFlags_RowBg |
                                 ImGuiTableFlags_BordersInnerH |
                                 ImGuiTableFlags_PadOuterX)) {
        const float switchColW = ImGui::GetFrameHeight() * 1.8f +
            ImGui::GetStyle().ItemSpacing.x +
            SDL_max(ImGui::CalcTextSize(langGetText(STR_BLOCKED_STATE_BLOCKED)).x,
                  ImGui::CalcTextSize(langGetText(STR_BLOCKED_STATE_ALLOWED)).x);
        ImGui::TableSetupColumn(langGetText(STR_DLGLOBBY_LASTROUND_COL_NAME),
                                ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn(langGetText(STR_BLOCKED_COL_CHAT),
                                ImGuiTableColumnFlags_WidthFixed, switchColW);
        ImGui::TableSetupColumn(langGetText(STR_BLOCKED_COL_VOICE),
                                ImGuiTableColumnFlags_WidthFixed, switchColW);
        ImGui::TableSetupColumn(langGetText(STR_BLOCKED_COL_PINGS),
                                ImGuiTableColumnFlags_WidthFixed, switchColW);
        ImGui::TableSetupColumn("##remove", ImGuiTableColumnFlags_WidthFixed,
                                ImGui::CalcTextSize(langGetText(STR_BLOCKED_REMOVE)).x +
                                ImGui::GetStyle().FramePadding.x * 4.0f);
        ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, ImGui::GetStyleColorVec4(ImGuiCol_Header));
        ImGui::TableHeadersRow();
        ImGui::PopStyleColor();
        for (int i = 0; i < list->count; i++) {
            MuteEntry *e = &list->entries[i];
            ImGui::PushID(i);
            ImGui::TableNextRow(0, ImGui::GetFrameHeightWithSpacing());
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(e->name);
            blockedDrawKindTag(e->kind == MUTE_KIND_WBN);
            ImGui::TableNextColumn();
            changed |= blockedSwitchCell("##chat", &e->chat);
            ImGui::TableNextColumn();
            changed |= blockedSwitchCell("##voice", &e->voice);
            ImGui::TableNextColumn();
            changed |= blockedSwitchCell("##pings", &e->pings);
            ImGui::TableNextColumn();
            if (ImGui::Button(langGetText(STR_BLOCKED_REMOVE), ImVec2(-FLT_MIN, 0))) {
                removeIdx = i;
            }
            imguiHandOnHover();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    /* A switch writes straight into the entry, so the list's version has not
     * moved: bump it here so the game in progress applies the change. An
     * entry switched all off stays in the list until it is removed, so the
     * row does not vanish under the pointer. */
    if (changed) {
        list->version++;
        muteSessionCommit();
    }
    if (removeIdx >= 0 && muteListRemove(list, removeIdx)) {
        muteSessionCommit();
    }

    /* ---- Add by WinBolo.net name ---- */
    ImGui::Spacing();
    static char s_addName[MUTE_NAME_MAX] = "";
    static langid s_addError = 0;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(langGetText(STR_BLOCKED_ADD_LABEL));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(em * 16.0f);
    bool submit = ImGui::InputTextWithHint("##blockedAdd",
                                           langGetText(STR_BLOCKED_ADD_HINT),
                                           s_addName, sizeof(s_addName),
                                           ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button(langGetText(STR_BLOCKED_ADD), ImVec2(em * 5.0f, 0))) submit = true;
    imguiHandOnHover();
    if (submit && s_addName[0] != '\0') {
        char clean[MUTE_NAME_MAX];
        if (!playerNameValidateForVerified(s_addName, clean, sizeof(clean), NULL)) {
            s_addError = STR_BLOCKED_ADD_BAD_NAME;
        } else if (!muteSessionSetPlayer(clean, true, true, true, true)) {
            s_addError = STR_BLOCKED_LIST_FULL;
        } else {
            s_addError = 0;
            s_addName[0] = '\0';
        }
    }
    if (s_addError != 0) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.45f, 0.40f, 1.0f));
        ImGui::TextWrapped("%s", langGetText(s_addError));
        ImGui::PopStyleColor();
    }

    /* ---- Recently played with ---- */
    ImGui::Spacing();
    ImGui::SeparatorText(langGetText(STR_BLOCKED_RECENT));
    const int recentCount = muteSessionRecentCount();
    if (recentCount == 0) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", langGetText(STR_BLOCKED_RECENT_EMPTY));
        ImGui::PopStyleColor();
    } else if (ImGui::BeginTable("##blockedRecent", 3,
                                 ImGuiTableFlags_RowBg |
                                 ImGuiTableFlags_BordersInnerH |
                                 ImGuiTableFlags_PadOuterX)) {
        const float btnW = SDL_max(ImGui::CalcTextSize(langGetText(STR_BLOCKED_BLOCK)).x,
                                 ImGui::CalcTextSize(langGetText(STR_BLOCKED_UNBLOCK)).x) +
                           ImGui::GetStyle().FramePadding.x * 4.0f;
        ImGui::TableSetupColumn("##who", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("##when", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("##act", ImGuiTableColumnFlags_WidthFixed, btnW);
        for (int i = 0; i < recentCount; i++) {
            const MuteRecentPlayer *p = muteSessionRecent(i);
            if (!p) continue;
            ImGui::PushID(1000 + i);
            ImGui::TableNextRow(0, ImGui::GetFrameHeightWithSpacing());
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            if (p->country[0] != '\0') {
                float flagH = 0.0f;
                sdl3ImguiFlagSize(NULL, &flagH);
                const float y = ImGui::GetCursorPosY();
                ImGui::SetCursorPosY(y + (ImGui::GetFrameHeight() - flagH) * 0.5f);
                if (drawCountryFlagWithTip(p->country)) ImGui::SameLine();
                ImGui::SetCursorPosY(y);
                ImGui::AlignTextToFramePadding();
            }
            ImGui::TextUnformatted(p->name);
            blockedDrawKindTag(p->verified);
            ImGui::TableNextColumn();
            {
                char when[128];
                time_t t = (time_t)p->lastSeen;
                struct tm tmv;
#if defined(_WIN32)
                localtime_s(&tmv, &t);
#else
                localtime_r(&t, &tmv);
#endif
                if (p->mapName[0] != '\0') {
                    snprintf(when, sizeof(when), "%02d:%02d \xC2\xB7 %s",
                             tmv.tm_hour, tmv.tm_min, p->mapName);
                } else {
                    snprintf(when, sizeof(when), "%02d:%02d",
                             tmv.tm_hour, tmv.tm_min);
                }
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%s", when);
            }
            ImGui::TableNextColumn();
            const MuteEntry *e = muteListMatch(list, p->name, p->verified);
            const bool blocked = e && e->chat && e->voice && e->pings;
            if (!blocked) imguiPushDangerButton();
            if (ImGui::Button(langGetText(blocked ? STR_BLOCKED_UNBLOCK
                                                  : STR_BLOCKED_BLOCK),
                              ImVec2(-FLT_MIN, 0))) {
                if (!muteSessionSetPlayer(p->name, p->verified, !blocked,
                                          !blocked, !blocked)) {
                    s_addError = STR_BLOCKED_LIST_FULL;
                }
            }
            if (!blocked) imguiPopButtonColours();
            imguiHandOnHover();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}
