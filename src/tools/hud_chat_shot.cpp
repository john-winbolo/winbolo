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
 * Name:          hud_chat_shot.cpp
 * Purpose:       Draws the HUD's chat line over a picture of the
 *                game, with no window, and writes a PNG; and
 *                checks, the same way, what keys and clicks in
 *                the line do.
 *
 *   HudChatShot shot BACK.png OUT.png classic|full DEST
 *               [list] [none] [refused] [limit] TEXT
 *       BACK is the classic window at a whole zoom, or the full
 *       screen map with its HUD, as WbvRender draws them. DEST is
 *       All, Allies, Nearby or Selected. With "list" the mouse
 *       clicks the destination first. With "none" nobody is
 *       selected, and "refused" is the moment after Enter was
 *       pressed so. "limit" is that moment for the spam limit.
 *   HudChatShot check
 *
 * The line is hud_chat_line.cpp, the code the game draws it
 * with, placed by hud_chat.cpp. Run from the folder that holds
 * data/, for the font.
 *********************************************************/

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

#include "../gui/imgui_fonts.h"
#include "../gui/imgui_theme.h"
#include "../gui/sdl3/hud_chat_line.h"
#include "../gui/sdl3/overview_hud_layout.h"

/* imgui_fonts.h asks the game which language's fonts to add. */
extern "C" void gameFrontGetLanguageCode(char *out, int outSize) {
    SDL_strlcpy(out, "en", (size_t)outSize);
}

static SDL_Renderer *s_renderer;
static SDL_Texture  *s_back;
static HudChatLineIn s_in;
static HudChatLineState s_line;
static char s_text[128];
/* Frames that ended with ImGui's focus in the line and its focus cursor on,
   when the game draws its focus outline there. */
static int s_outlined;

/* One frame, as the game's loop does it, less SDL's events: the caller gives
   ImGui its keys and mouse. */
static HudChatLineOut frame(void) {
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    const HudChatLineOut out = hudChatLineDraw(&s_in, &s_line, s_text, sizeof(s_text));
    if (s_line.focused && !s_line.listOpen && ImGui::GetCurrentContext()->NavCursorVisible)
        s_outlined++;
    ImGui::Render();
    SDL_SetRenderDrawColor(s_renderer, 0, 0, 0, 255);
    SDL_RenderClear(s_renderer);
    if (s_back) SDL_RenderTexture(s_renderer, s_back, nullptr, nullptr);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), s_renderer);
    return out;
}

/* A hand holds the button for 50 to 100 ms, not for one frame, and the line
   must leave the press alone for all of it. press is what the line reported
   while the button was down. */
static void click(float x, float y, HudChatLineOut *press, HudChatLineOut *release) {
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);
    frame();
    io.AddMouseButtonEvent(0, true);
    *press = frame();
    for (int i = 1; i < 6; i++) {
        const HudChatLineOut held = frame();
        if (held.picked >= 0) press->picked = held.picked;
        if (held.clickedAway) press->clickedAway = true;
    }
    io.AddMouseButtonEvent(0, false);
    *release = frame();
}

static HudChatLineOut key(ImGuiKey k, bool shift) {
    ImGuiIO &io = ImGui::GetIO();
    if (shift) io.AddKeyEvent(ImGuiMod_Shift, true);
    io.AddKeyEvent(k, true);
    const HudChatLineOut out = frame();
    io.AddKeyEvent(k, false);
    if (shift) io.AddKeyEvent(ImGuiMod_Shift, false);
    frame();
    return out;
}

/* Two keys that go down in the same frame, first before second. */
static HudChatLineOut twoKeys(ImGuiKey first, ImGuiKey second) {
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(first, true);
    io.AddKeyEvent(second, true);
    const HudChatLineOut out = frame();
    io.AddKeyEvent(first, false);
    io.AddKeyEvent(second, false);
    /* The caret comes back after the Enter. */
    for (int i = 0; i < 6; i++) frame();
    return out;
}

static bool start(int w, int h) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    if (!SDL_Init(SDL_INIT_VIDEO)) return false;
    SDL_Window *window = SDL_CreateWindow("HudChatShot", w, h, SDL_WINDOW_HIDDEN);
    s_renderer = window ? SDL_CreateRenderer(window, "software") : nullptr;
    if (!s_renderer) return false;
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigNavCursorVisibleAlways = true;   /* as the game has it */
    io.ConfigInputTextCursorBlink = false;
    ImGui::StyleColorsDark();
    imguiApplyBoloTheme();
    imguiLoadBoloFont(18.0f);
    ImGui_ImplSDL3_InitForSDLRenderer(window, s_renderer);
    ImGui_ImplSDLRenderer3_Init(s_renderer);
    /* The dummy window never has the focus or a frame of its own to read. */
    io.DisplaySize = ImVec2((float)w, (float)h);
    io.AddFocusEvent(true);
    s_in.names[HUD_CHAT_ALL]      = "All";
    s_in.names[HUD_CHAT_ALLIES]   = "Allies";
    s_in.names[HUD_CHAT_NEARBY]   = "Nearby";
    s_in.names[HUD_CHAT_SELECTED] = "Selected";
    s_in.haveSelected = true;
    s_line.wantCaret  = true;
    return true;
}

static int s_failed;
#define CHECK(cond) \
    do { \
        const bool ok_ = (cond); \
        printf("%s  %s\n", ok_ ? "ok  " : "FAIL", #cond); \
        if (!ok_) s_failed++; \
    } while (0)

static int check(void) {
    if (!start(1030, 650)) return 1;
    hudChatRectClassic(162, 36, 480, 480, 2.0f, false, &s_in.rect);
    ImGuiIO &io = ImGui::GetIO();
    SDL_strlcpy(s_text, "draft", sizeof(s_text));
    s_line.selectAll = true;
    for (int i = 0; i < 6; i++) frame();
    CHECK(s_line.caret && s_line.focused && !s_line.wantCaret);

    /* A draft opened again is selected, so typing replaces it. */
    io.AddInputCharactersUTF8("hi");
    HudChatLineOut out = frame();
    CHECK(strcmp(s_text, "hi") == 0);

    out = key(ImGuiKey_Tab, false);
    CHECK(out.step == 1 && s_line.caret);
    out = key(ImGuiKey_Tab, true);
    CHECK(out.step == -1 && s_line.caret);
    CHECK(strcmp(s_text, "hi") == 0);
    key(ImGuiKey_UpArrow, false);
    key(ImGuiKey_DownArrow, false);
    CHECK(s_line.caret);

    /* Asked for again: the text stays and the caret goes to its end. */
    key(ImGuiKey_Home, false);
    s_line.wantCaret = true;
    for (int i = 0; i < 4; i++) frame();
    io.AddInputCharactersUTF8("!");
    frame();
    CHECK(strcmp(s_text, "hi!") == 0);

    /* Enter reports itself once, keeps the text, and the caret comes back
       while the line stays open (a message that was refused). */
    out = key(ImGuiKey_Enter, false);
    CHECK(out.enter && strcmp(s_text, "hi!") == 0);
    for (int i = 0; i < 6; i++) frame();
    CHECK(s_line.caret);

    /* The list, by mouse. */
    HudChatLineOut press, release;
    const HudChatRect &r = s_in.rect;
    click(r.x + 10, r.y + r.h * 0.5f, &press, &release);
    for (int i = 0; i < 3; i++) frame();
    CHECK(s_line.listOpen && s_line.focused);
    click(r.x + 20, r.y - r.pad - r.fontPx * 0.5f, &press, &release);
    CHECK(press.picked == HUD_CHAT_SELECTED || release.picked == HUD_CHAT_SELECTED);
    for (int i = 0; i < 6; i++) frame();
    CHECK(!s_line.listOpen && s_line.caret);

    /* A click on the map. */
    click(300, 200, &press, &release);
    CHECK(press.clickedAway || release.clickedAway);
    CHECK(strcmp(s_text, "hi!") == 0);

    /* The game then drops the line's focus. A click on the text, or the line
       asked for again, brings it back with no focus outline on the way. */
    s_outlined = 0;
    ImGui::SetWindowFocus(nullptr);
    frame();
    CHECK(!s_line.focused);
    click(r.x + r.w * 0.5f, r.y + r.h * 0.5f, &press, &release);
    CHECK(s_line.caret && s_outlined == 0);
    s_outlined = 0;
    ImGui::SetWindowFocus(nullptr);
    frame();
    CHECK(!s_line.focused);
    s_line.wantCaret = true;
    for (int i = 0; i < 6; i++) frame();
    CHECK(s_line.caret && s_outlined == 0);
    ImGui::SetWindowFocus(nullptr);
    frame();

    /* Text for selected players and none selected: Enter leaves it alone, and
       the caret comes back to it. The caller shows the refusal. */
    s_in.dest         = HUD_CHAT_SELECTED;
    s_in.haveSelected = false;
    s_in.refuseShare  = 1.0f;
    s_line.wantCaret  = true;   /* the click on the map took it */
    for (int i = 0; i < 6; i++) frame();
    out = key(ImGuiKey_Enter, false);
    CHECK(out.enter && out.picked < 0 && strcmp(s_text, "hi!") == 0);
    for (int i = 0; i < 6; i++) frame();
    CHECK(s_line.caret);
    s_in.haveSelected = true;
    s_in.refuseShare  = 0.0f;

    /* Enter held down for a second and a half is one Enter, also while the
       line stays open for the spam limit. */
    s_in.limitMs = 5000;
    int enters = 0;
    io.AddKeyEvent(ImGuiKey_Enter, true);
    for (int i = 0; i < 90; i++) enters += frame().enter ? 1 : 0;
    io.AddKeyEvent(ImGuiKey_Enter, false);
    for (int i = 0; i < 6; i++) enters += frame().enter ? 1 : 0;
    CHECK(enters == 1);
    CHECK(s_line.caret && strcmp(s_text, "hi!") == 0);
    out = key(ImGuiKey_Enter, false);
    CHECK(out.enter);
    s_in.limitMs = 0;
    for (int i = 0; i < 6; i++) frame();

    /* Tab and Enter in one frame: a Tab before the Enter moves the destination
       the message goes to, and one after it does not. */
    out = twoKeys(ImGuiKey_Tab, ImGuiKey_Enter);
    CHECK(out.enter && out.step == 1);
    out = twoKeys(ImGuiKey_Enter, ImGuiKey_Tab);
    CHECK(out.enter && out.step == 0);
    out = twoKeys(ImGuiKey_KeypadEnter, ImGuiKey_Tab);
    CHECK(out.enter && out.step == 0);
    CHECK(s_line.caret);

    /* The caret came and went above, and no frame drew the focus outline. */
    CHECK(s_outlined == 0);

    /* Closed with its list open, the list goes too. */
    click(r.x + 10, r.y + r.h * 0.5f, &press, &release);
    frame();
    CHECK(s_line.listOpen);
    hudChatLineClosed(&s_line);
    CHECK(!s_line.listOpen);
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui::NewFrame();
    CHECK(!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel));
    ImGui::EndFrame();

    /* Start dismisses the on-screen keyboard by clearing the active field.
       The pad then sends arrows and Space (A) through imgui_steam_nav.cpp. */
    s_in.controller = true;
    s_in.dest = HUD_CHAT_ALL;
    hudChatRectClassic(162, 36, 480, 480, 2.0f, true, &s_in.rect);
    s_line.wantCaret = true;
    for (int i = 0; i < 6; i++) frame();
    CHECK(s_line.caret);
    ImGui::ClearActiveID();
    for (int i = 0; i < 3; i++) frame();
    CHECK(!s_line.caret && s_line.focused);
    key(ImGuiKey_LeftArrow, false);
    key(ImGuiKey_Space, false);
    for (int i = 0; i < 3; i++) frame();
    CHECK(s_line.listOpen);
    key(ImGuiKey_DownArrow, false);
    out = key(ImGuiKey_Space, false);
    CHECK(out.picked == HUD_CHAT_ALLIES);
    s_in.dest = HUD_CHAT_ALLIES;
    for (int i = 0; i < 6; i++) frame();
    CHECK(!s_line.listOpen && s_line.caret && strcmp(s_text, "hi!") == 0);

    printf("%d failed\n", s_failed);
    return s_failed ? 1 : 0;
}

static int shot(int argc, char **argv) {
    SDL_Surface *back = SDL_LoadPNG(argv[2]);
    if (!back) { fprintf(stderr, "%s: %s\n", argv[2], SDL_GetError()); return 1; }
    const float w = (float)back->w, h = (float)back->h;
    if (!start(back->w, back->h)) { fprintf(stderr, "%s\n", SDL_GetError()); return 1; }
    s_back = SDL_CreateTextureFromSurface(s_renderer, back);

    if (strcmp(argv[4], "full") == 0) {
        OverviewHudLayout hud;
        if (!overviewHudLayout(back->w, back->h, false, &hud)) return 1;
        hudChatRectFullScreen(0, 0, w, h, hud.newswireX, hud.newswireY, hud.newswireW,
                              hud.scale, false, &s_in.rect);
    } else {
        /* The classic window is 515 by 325 with the 240-pixel view at 81,18. */
        const float zoom = w / 515.0f;
        hudChatRectClassic(81 * zoom, 18 * zoom, 240 * zoom, 240 * zoom, zoom, false,
                           &s_in.rect);
    }
    s_in.dest = hudChatDestParse(argv[5]);
    bool list = false;
    for (int i = 6; i < argc; i++) {
        if (strcmp(argv[i], "list") == 0) list = true;
        else if (strcmp(argv[i], "limit") == 0) {
            s_in.limitMs     = 3600;
            s_in.refuseShare = 1.0f;
        }
        else if (strcmp(argv[i], "none") == 0) s_in.haveSelected = false;
        else if (strcmp(argv[i], "refused") == 0) {
            s_in.haveSelected = false;
            s_in.refuseShare  = 1.0f;
        }
        else SDL_strlcpy(s_text, argv[i], sizeof(s_text));
    }
    for (int i = 0; i < 6; i++) frame();
    if (list) {
        HudChatLineOut a, b;
        click(s_in.rect.x + 10, s_in.rect.y + s_in.rect.h * 0.5f, &a, &b);
        for (int i = 0; i < 6; i++) frame();
    }
    SDL_Surface *pic = SDL_RenderReadPixels(s_renderer, nullptr);
    if (!pic || !SDL_SavePNG(pic, argv[3])) {
        fprintf(stderr, "%s: %s\n", argv[3], SDL_GetError());
        return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "check") == 0) return check();
    if (argc >= 6 && strcmp(argv[1], "shot") == 0) return shot(argc, argv);
    fprintf(stderr, "HudChatShot shot BACK.png OUT.png classic|full DEST "
                    "[list] [none] [refused] [limit] TEXT\n"
                    "HudChatShot check\n");
    return 2;
}
