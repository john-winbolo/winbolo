/*
 * Tests for selecting the lobby chat history with the mouse
 * (lobby_chat_select.cpp): dragging over a wrapped row, over a newline, from
 * the middle of a multi-byte character and from a link; new lines keeping the
 * selection and a cleared history dropping it; the right-click menu; and a
 * finger, which scrolls and never selects.
 *
 * Each case drives a real ImGui context with no renderer. A frame draws a
 * small stand-in for the lobby's history: plain lines in one wrapped draw,
 * then, when the case has one, a line that is all link.
 */

#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"

#include "test_harness.h"
#include "lobby/lobby_chat_select.h"

namespace {

struct ChatRig {
    ImGuiContext    *ctx        = nullptr;
    const char      *text       = "";
    const char      *link       = nullptr; /* where the link line starts in text */
    const char      *wrapAfter  = nullptr; /* rows are as wide as this text */
    ImGuiMouseSource source     = ImGuiMouseSource_Mouse;
    int              linkClicks = 0;
    ImVec2           origin;               /* where the text starts */
    bool             menuOpen   = false;
    ImRect           menuRect;
};

/* What was last put on the clipboard. */
char s_clipboard[256];

const char *rigGetClipboard(ImGuiContext *) { return s_clipboard; }

void rigSetClipboard(ImGuiContext *, const char *text) {
    ImStrncpy(s_clipboard, text, sizeof(s_clipboard));
}

void rigFrame(ChatRig &r) {
    ImGui::SetCurrentContext(r.ctx);
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(10.0f, 10.0f));
    ImGui::SetNextWindowSize(ImVec2(500.0f, 300.0f));
    ImGui::Begin("lobby", nullptr, ImGuiWindowFlags_NoTitleBar);
    ImGui::BeginChild("history", ImVec2(450.0f, 200.0f), ImGuiChildFlags_Borders);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));

    const char *plainEnd = r.link ? r.link - 1 : r.text + strlen(r.text);
    const float wrap = r.wrapAfter ? ImGui::CalcTextSize(r.wrapAfter).x + 1.0f
                                   : 400.0f;
    r.origin = ImGui::GetCursorScreenPos();
    lobbyChatSelectBegin(r.text);
    lobbyChatSelectText(r.text, plainEnd, r.origin, wrap);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap);
    ImGui::TextUnformatted(r.text, plainEnd);
    ImGui::PopTextWrapPos();
    if (r.link) {
        lobbyChatSelectText(r.link, r.link + strlen(r.link),
                            ImGui::GetCursorScreenPos(), 0.0f);
        if (ImGui::TextLink(r.link) && !lobbyChatSelectIsDragRelease()) {
            r.linkClicks++;
        }
    }
    ImGui::PopStyleVar();
    lobbyChatSelectEnd("Copy", "Copy all");

    ImGui::EndChild();
    ImGui::End();

    const ImGuiContext &g = *ImGui::GetCurrentContext();
    r.menuOpen = g.OpenPopupStack.Size > 0 && g.OpenPopupStack[0].Window;
    if (r.menuOpen) r.menuRect = g.OpenPopupStack[0].Window->Rect();
    ImGui::Render();
}

void rigFrames(ChatRig &r, int n) {
    for (int i = 0; i < n; i++) rigFrame(r);
}

void rigCreate(ChatRig &r, const char *text) {
    r      = ChatRig();
    r.text = text;
    r.ctx  = ImGui::CreateContext();
    ImGui::SetCurrentContext(r.ctx);
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename  = nullptr;
    io.LogFilename  = nullptr;
    /* On a Mac ImGui swaps Ctrl and Cmd as the keys come in, so the Ctrl+C
     * that rigCopy presses would not be the copy key. Off, the same presses
     * copy on every platform. */
    io.ConfigMacOSXBehaviors = false;
    io.DisplaySize  = ImVec2(800.0f, 600.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->AddFontDefault();
    ImGui::GetPlatformIO().Platform_GetClipboardTextFn = rigGetClipboard;
    ImGui::GetPlatformIO().Platform_SetClipboardTextFn = rigSetClipboard;
    s_clipboard[0] = '\0';
    lobbyChatSelectReset();
    rigFrames(r, 3);
}

void rigClose(ChatRig &r) {
    lobbyChatSelectReset();
    if (r.ctx) ImGui::DestroyContext(r.ctx);
    r.ctx = nullptr;
}

/* Just right of `before`, the start of row `row`. */
ImVec2 rigAt(const ChatRig &r, int row, const char *before) {
    return ImVec2(r.origin.x + ImGui::CalcTextSize(before).x + 1.0f,
                  r.origin.y + ((float)row + 0.5f) * ImGui::GetFontSize());
}

void rigMove(ChatRig &r, ImVec2 pos) {
    ImGui::GetIO().AddMouseSourceEvent(r.source);
    ImGui::GetIO().AddMousePosEvent(pos.x, pos.y);
    rigFrames(r, 2);
}

void rigButton(ChatRig &r, int button, bool down) {
    ImGui::GetIO().AddMouseSourceEvent(r.source);
    ImGui::GetIO().AddMouseButtonEvent(button, down);
    rigFrames(r, 2);
}

void rigClick(ChatRig &r, int button, ImVec2 pos) {
    rigMove(r, pos);
    rigButton(r, button, true);
    rigButton(r, button, false);
}

void rigDrag(ChatRig &r, ImVec2 from, ImVec2 to) {
    rigMove(r, from);
    rigButton(r, 0, true);
    rigMove(r, to);
    rigButton(r, 0, false);
}

/* Press Ctrl+C. Returns what it copied, empty when it copied nothing. */
const char *rigCopy(ChatRig &r) {
    ImGuiIO &io = ImGui::GetIO();
    s_clipboard[0] = '\0';
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    rigFrames(r, 2);
    io.AddKeyEvent(ImGuiKey_C, true);
    rigFrames(r, 2);
    io.AddKeyEvent(ImGuiKey_C, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    rigFrames(r, 3);
    return s_clipboard;
}

} // namespace

#define CHECK_COPIES(r, want)                                                 \
    UT_CHECK_MSG(strcmp(rigCopy(r), (want)) == 0, "copied \"%s\"", s_clipboard)

/* A drag onto the second row of a wrapped line copies the blank at the wrap
   and no newline. */
extern "C" int run_lobby_chat_select_wrapped_row(void) {
    ChatRig r;
    int rc = 0;
    rigCreate(r, "alpha beta gamma delta");
    r.wrapAfter = "alpha beta";
    rigFrame(r);

    rigDrag(r, rigAt(r, 0, "alpha "), rigAt(r, 1, "gamma"));
    CHECK_COPIES(r, "beta gamma");

    /* A plain click clears it. */
    rigClick(r, 0, rigAt(r, 0, "al"));
    CHECK_COPIES(r, "");
done:
    rigClose(r);
    return rc;
}

/* A drag over two chat lines copies the newline between them, whichever way
   the mouse went. */
extern "C" int run_lobby_chat_select_across_newline(void) {
    ChatRig r;
    int rc = 0;
    rigCreate(r, "ann: one\nbob: two\n");

    rigDrag(r, rigAt(r, 0, "ann: "), rigAt(r, 1, "bob"));
    CHECK_COPIES(r, "one\nbob");
    rigDrag(r, rigAt(r, 1, "bob"), rigAt(r, 0, "ann: "));
    CHECK_COPIES(r, "one\nbob");
done:
    rigClose(r);
    return rc;
}

/* Either half of a two-byte character picks the boundary on that side of it,
   never the middle of it. */
extern "C" int run_lobby_chat_select_multibyte(void) {
    ChatRig r;
    int rc = 0;
    ImVec2 left, right;
    float width;
    rigCreate(r, "caf\xC3\xA9 \xC3\xA0 la");

    left  = rigAt(r, 0, "caf");
    width = ImGui::CalcTextSize("\xC3\xA9").x;
    right = ImVec2(left.x + width - 2.0f, left.y);
    rigDrag(r, left, rigAt(r, 0, "caf\xC3\xA9 \xC3\xA0"));
    CHECK_COPIES(r, "\xC3\xA9 \xC3\xA0");
    rigDrag(r, right, rigAt(r, 0, "caf\xC3\xA9 \xC3\xA0"));
    CHECK_COPIES(r, " \xC3\xA0");
done:
    rigClose(r);
    return rc;
}

/* A click on a link follows it. A drag that starts on it selects from the
   press and does not follow it. */
extern "C" int run_lobby_chat_select_link_row(void) {
    static const char text[] = "ann: one\n@12:34";
    ChatRig r;
    int rc = 0;
    rigCreate(r, text);
    r.link = text + 9;
    rigFrames(r, 2);

    rigClick(r, 0, rigAt(r, 1, "@1"));
    UT_CHECK_MSG(r.linkClicks == 1, "%d clicks", r.linkClicks);

    rigDrag(r, rigAt(r, 1, "@12"), rigAt(r, 0, "ann: "));
    UT_CHECK_MSG(r.linkClicks == 1, "the drag followed the link");
    CHECK_COPIES(r, "one\n@12");

    rigDrag(r, rigAt(r, 1, ""), rigAt(r, 1, "@12"));
    UT_CHECK_MSG(r.linkClicks == 1, "a drag within the link followed it");
    CHECK_COPIES(r, "@12");
done:
    rigClose(r);
    return rc;
}

extern "C" int run_lobby_chat_select_append_keeps(void) {
    ChatRig r;
    int rc = 0;
    rigCreate(r, "ann: one\n");

    rigDrag(r, rigAt(r, 0, "ann: "), rigAt(r, 0, "ann: one"));
    r.text = "ann: one\nbob: two\n";
    rigFrames(r, 2);
    CHECK_COPIES(r, "one");
done:
    rigClose(r);
    return rc;
}

/* A cleared history drops the selection, also when new lines have made it as
   long again before the next frame. */
extern "C" int run_lobby_chat_select_clear_drops(void) {
    ChatRig r;
    int rc = 0;
    rigCreate(r, "ann: one\n");

    rigDrag(r, rigAt(r, 0, "ann: "), rigAt(r, 0, "ann: one"));
    r.text = "";
    rigFrames(r, 2);
    r.text = "ann: one\n";
    rigFrames(r, 2);
    CHECK_COPIES(r, "");

    rigDrag(r, rigAt(r, 0, "ann: "), rigAt(r, 0, "ann: one"));
    CHECK_COPIES(r, "one");
    r.text = "cat: a longer line\n";
    rigFrames(r, 2);
    CHECK_COPIES(r, "");
done:
    rigClose(r);
    return rc;
}

/* A right-click selects the chat line under it, both rows of a wrapped one,
   and opens the menu. Inside a selection it leaves the selection alone. */
extern "C" int run_lobby_chat_select_right_click_line(void) {
    ChatRig r;
    int rc = 0;
    ImVec2 copyItem;
    rigCreate(r, "alpha beta gamma\nbob: two\n");
    r.wrapAfter = "alpha beta";
    rigFrame(r);

    rigClick(r, 1, rigAt(r, 1, "ga"));
    UT_CHECK(r.menuOpen);
    copyItem = ImVec2(r.menuRect.GetCenter().x,
                      r.menuRect.Min.y + ImGui::GetStyle().WindowPadding.y +
                          ImGui::GetFontSize() * 0.5f);
    rigClick(r, 0, copyItem);
    UT_CHECK(!r.menuOpen);
    UT_CHECK_MSG(strcmp(s_clipboard, "alpha beta gamma") == 0,
                 "the menu copied \"%s\"", s_clipboard);

    rigDrag(r, rigAt(r, 0, ""), rigAt(r, 0, "alpha"));
    rigClick(r, 1, rigAt(r, 0, "al"));
    UT_CHECK(r.menuOpen);
    /* A click outside closes the menu and keeps the selection. */
    rigClick(r, 0, rigAt(r, 8, ""));
    UT_CHECK(!r.menuOpen);
    CHECK_COPIES(r, "alpha");
done:
    rigClose(r);
    return rc;
}

/* A finger that moves selects nothing. One that holds still opens the menu,
   and lifting it does not follow the link under it. */
extern "C" int run_lobby_chat_select_touch(void) {
    static const char text[] = "ann: one\n@12:34";
    ChatRig r;
    int rc = 0;
    rigCreate(r, text);
    r.link   = text + 9;
    r.source = ImGuiMouseSource_TouchScreen;
    rigFrames(r, 2);

    rigDrag(r, rigAt(r, 0, ""), rigAt(r, 0, "ann: one"));
    UT_CHECK(!lobbyChatSelectIsDragging());
    UT_CHECK(!r.menuOpen);
    CHECK_COPIES(r, "");

    rigMove(r, rigAt(r, 1, "@1"));
    rigButton(r, 0, true);
    rigFrames(r, 20);
    UT_CHECK_MSG(!r.menuOpen, "the menu opened too soon");
    rigFrames(r, 15);
    UT_CHECK(r.menuOpen);
    rigButton(r, 0, false);
    UT_CHECK_MSG(r.linkClicks == 0, "lifting the finger followed the link");
    UT_CHECK(r.menuOpen);
done:
    rigClose(r);
    return rc;
}
