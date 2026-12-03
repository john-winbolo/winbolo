/*
 * Tests for two in-game boxes that another popup can take the place of: the
 * Controller Disconnected box (imgui_controller_disconnect.cpp) and the
 * tutorial / scenario message (imgui_tutorial_overlay.cpp). A popup opened at
 * the top level, as Key Setup is on Ctrl+K, closes whichever box is up. The
 * box is then shown again once that popup has gone, and counts as open in
 * between, so a solo game stays paused for it. A reconnected pad, or the end
 * of the round, drops it instead.
 *
 * Each case drives a real ImGui context with no renderer. A frame draws the
 * box under test, then a stand-in for Key Setup, in the order the game draws
 * them.
 */

#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"

#include "test_harness.h"
#include "imgui_controller_disconnect.h"
#include "imgui_tutorial_overlay.h"
#include "tutorial_text.h"

extern "C" {
#include "gui/lang.h"   /* langGetText, STR_CTRL_DISC_TITLE */
}

/* What the two boxes call outside themselves, cut down to what the cases
   watch. No renderer, so the disconnect box loads no icon. */
static int  s_msgDrawn     = 0;     /* frames the message body was drawn */
static bool s_msgPressOk   = false; /* the next drawn frame presses OK */
static char s_msgText[64];          /* the text last drawn */

extern "C" SDL_Renderer *sdl3DrawGetRenderer(void) { return nullptr; }
extern "C" float sdl3ImguiGetUiScale(void) { return 1.0f; }
extern "C" void inputSwallowKeyUntilRelease(int scancode) { (void)scancode; }

extern "C" int tutorialResolveText(const char *src, TutorialSeg *out, int max) {
    (void)out;
    (void)max;
    SDL_strlcpy(s_msgText, src ? src : "", sizeof(s_msgText));
    return 0;
}

extern "C" bool imguiRichSegmentsBody(const TutorialSeg *segments,
                                      int segmentCount, bool *focusFirst) {
    (void)segments;
    (void)segmentCount;
    (void)focusFirst;
    s_msgDrawn++;
    bool press = s_msgPressOk;
    s_msgPressOk = false;
    return press;
}

namespace {

enum BoxUnderTest { BOX_DISCONNECT, BOX_MESSAGE };

struct PopRig {
    ImGuiContext *ctx        = nullptr;
    BoxUnderTest  box        = BOX_DISCONNECT;
    bool          openOther  = false; /* open the stand-in this frame */
    bool          closeOther = false; /* close the stand-in this frame */
    bool          boxUp      = false; /* the disconnect box was open this frame */
    bool          otherUp    = false; /* the stand-in was drawn this frame */
};

void rigFrame(PopRig &r) {
    ImGui::SetCurrentContext(r.ctx);
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    if (r.box == BOX_DISCONNECT) {
        (void)controllerDisconnectRender();
        r.boxUp = ImGui::IsPopupOpen(langGetText(STR_CTRL_DISC_TITLE));
    } else {
        tutorialOverlayRender(nullptr);
    }
    /* The stand-in for Key Setup: opened at the top level after the box is
       drawn, as the game draws Key Setup after both boxes. */
    if (r.openOther) {
        ImGui::OpenPopup("Other###popup_reshow_other");
        r.openOther = false;
    }
    r.otherUp = false;
    if (ImGui::BeginPopupModal("Other###popup_reshow_other", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        r.otherUp = true;
        ImGui::TextUnformatted("other");
        if (r.closeOther) {
            ImGui::CloseCurrentPopup();
            r.closeOther = false;
        }
        ImGui::EndPopup();
    }
    ImGui::Render();
}

void rigFrames(PopRig &r, int n) {
    for (int i = 0; i < n; i++) rigFrame(r);
}

void rigCreate(PopRig &r, BoxUnderTest box) {
    r       = PopRig();
    r.box   = box;
    r.ctx   = ImGui::CreateContext();
    ImGui::SetCurrentContext(r.ctx);
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename  = nullptr;
    io.LogFilename  = nullptr;
    io.DisplaySize  = ImVec2(800.0f, 600.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->AddFontDefault();
    s_msgDrawn   = 0;
    s_msgPressOk = false;
    s_msgText[0] = '\0';
}

void rigClose(PopRig &r) {
    /* Leave both boxes closed for the next case in this process. */
    controllerDisconnectClose();
    if (r.ctx) {
        rigFrame(r);
        ImGui::DestroyContext(r.ctx);
    }
    r.ctx = nullptr;
    tutorialOverlayReset();
}

} // namespace

/* The disconnect box, replaced by another popup, counts as open while that
   popup is up and comes back once it closes. */
extern "C" int run_controller_disconnect_reshows_after_popup(void) {
    PopRig r;
    int rc = 0;
    rigCreate(r, BOX_DISCONNECT);

    controllerDisconnectOpen();
    rigFrame(r);
    UT_CHECK(r.boxUp);
    UT_CHECK(controllerDisconnectIsOpen());

    r.openOther = true;
    rigFrames(r, 2);
    UT_CHECK(r.otherUp);
    UT_CHECK_MSG(!r.boxUp, "the box should have given way to the other popup");
    UT_CHECK_MSG(controllerDisconnectIsOpen(),
                 "the box should still count as open while it waits");

    rigFrames(r, 5);
    UT_CHECK(r.otherUp);
    UT_CHECK_MSG(!r.boxUp, "the box came back over the other popup");

    r.closeOther = true;
    rigFrames(r, 2);
    UT_CHECK(!r.otherUp);
    UT_CHECK_MSG(r.boxUp, "the box should come back once the other popup closes");
    UT_CHECK(controllerDisconnectIsOpen());
done:
    rigClose(r);
    return rc;
}

/* A pad reconnected while the box waits behind another popup drops it: it
   does not come back. */
extern "C" int run_controller_disconnect_reconnect_while_replaced(void) {
    PopRig r;
    int rc = 0;
    rigCreate(r, BOX_DISCONNECT);

    controllerDisconnectOpen();
    rigFrame(r);
    r.openOther = true;
    rigFrames(r, 3);
    UT_CHECK(!r.boxUp);
    UT_CHECK(controllerDisconnectIsOpen());

    controllerDisconnectClose();
    UT_CHECK(!controllerDisconnectIsOpen());

    r.closeOther = true;
    rigFrames(r, 4);
    UT_CHECK(!r.otherUp);
    UT_CHECK_MSG(!r.boxUp, "the box came back after the pad reconnected");
    UT_CHECK(!controllerDisconnectIsOpen());
done:
    rigClose(r);
    return rc;
}

/* A pad reconnected on the same frame another popup took the box's place
   drops it as well. */
extern "C" int run_controller_disconnect_reconnect_as_replaced(void) {
    PopRig r;
    int rc = 0;
    rigCreate(r, BOX_DISCONNECT);

    controllerDisconnectOpen();
    rigFrame(r);
    r.openOther = true;
    rigFrame(r);                   /* the other popup opens over the box */
    controllerDisconnectClose();   /* the reconnect, before the box draws */
    rigFrame(r);
    UT_CHECK(!controllerDisconnectIsOpen());

    r.closeOther = true;
    rigFrames(r, 4);
    UT_CHECK_MSG(!r.boxUp, "the box came back after the pad reconnected");
done:
    rigClose(r);
    return rc;
}

/* The game ending under the box drops it: the next game draws in a new ImGui
   context, and the box does not come up there. */
extern "C" int run_controller_disconnect_close_drops_for_next_game(void) {
    PopRig r;
    int rc = 0;
    rigCreate(r, BOX_DISCONNECT);

    controllerDisconnectOpen();
    rigFrames(r, 2);
    UT_CHECK(r.boxUp);

    /* The game ends: the box is closed and the game's context goes. */
    controllerDisconnectClose();
    ImGui::DestroyContext(r.ctx);
    rigCreate(r, BOX_DISCONNECT);

    rigFrames(r, 4);
    UT_CHECK_MSG(!r.boxUp, "the box came up in the next game");
    UT_CHECK_MSG(!controllerDisconnectIsOpen(),
                 "the box still counts as open in the next game");

    /* A controller lost in the next game opens it as usual. */
    controllerDisconnectOpen();
    rigFrame(r);
    UT_CHECK(r.boxUp);
done:
    rigClose(r);
    return rc;
}

/* A message replaced by another popup keeps its text, counts as up (so the
   tutorial stays paused and no next message is taken), and is shown again
   once that popup closes. */
extern "C" int run_tutorial_overlay_reshows_after_popup(void) {
    PopRig r;
    int rc = 0;
    int drawn = 0;
    rigCreate(r, BOX_MESSAGE);

    tutorialOverlayShowText("first");
    rigFrame(r);
    UT_CHECK(s_msgDrawn == 1);
    UT_CHECK(tutorialOverlayIsOpen());

    r.openOther = true;
    rigFrames(r, 2);
    UT_CHECK(r.otherUp);
    drawn = s_msgDrawn;
    rigFrames(r, 5);
    UT_CHECK_MSG(s_msgDrawn == drawn, "the message drew over the other popup");
    UT_CHECK_MSG(tutorialOverlayIsOpen(),
                 "the message should still count as up while it waits");

    /* The next message waits for this one. */
    tutorialOverlayShowText("second");

    r.closeOther = true;
    rigFrames(r, 2);
    UT_CHECK(!r.otherUp);
    UT_CHECK_MSG(s_msgDrawn > drawn, "the message did not come back");
    UT_CHECK_MSG(strcmp(s_msgText, "first") == 0,
                 "the message came back as \"%s\"", s_msgText);

    /* OK closes it, and the next message can be shown. */
    s_msgPressOk = true;
    rigFrame(r);
    UT_CHECK(!tutorialOverlayIsOpen());
    tutorialOverlayShowText("second");
    rigFrame(r);
    UT_CHECK(strcmp(s_msgText, "second") == 0);
done:
    rigClose(r);
    return rc;
}

/* The round ending while a message waits behind another popup drops it. */
extern "C" int run_tutorial_overlay_close_drops_waiting(void) {
    PopRig r;
    int rc = 0;
    int drawn = 0;
    rigCreate(r, BOX_MESSAGE);

    tutorialOverlayShowText("first");
    rigFrame(r);
    r.openOther = true;
    rigFrames(r, 3);
    UT_CHECK(tutorialOverlayIsOpen());

    tutorialOverlayClose();
    UT_CHECK(!tutorialOverlayIsOpen());

    drawn = s_msgDrawn;
    r.closeOther = true;
    rigFrames(r, 4);
    UT_CHECK_MSG(s_msgDrawn == drawn, "the message came back after the round ended");
done:
    rigClose(r);
    return rc;
}
