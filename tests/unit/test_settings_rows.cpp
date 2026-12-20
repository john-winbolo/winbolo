/*
 * Tests for the Settings window's rows (imgui_settings_rows.h): every
 * control in a tab starts at the same x and pickers, sliders and fields share
 * one width; clicking a tick box row's name ticks the box; a panel too narrow
 * for the two columns puts each name above its control; and up and down move
 * through the controls in the order they are drawn, passing over the names;
 * and a group heading opens and closes the rows under it.
 *
 * Each case drives a real ImGui context with no renderer: one window drawing
 * a few rows the way a Settings tab draws them.
 */

#include "imgui.h"
#include "imgui_internal.h"

#include "test_harness.h"
#include "imgui_settings_rows.h"

namespace {

enum { ROW_COMBO, ROW_BOX, ROW_SLIDER, ROW_FIELD, ROW_COUNT };

struct RowsRig {
    ImGuiContext *ctx      = nullptr;
    float         winW     = 700.0f;
    bool          box      = false;
    int           pick     = 0;
    int           level    = 50;
    char          text[32] = "name";
    bool          boxChanged = false;
    bool          focusFirst = false;  /* SetKeyboardFocusHere before the combo, once */
    ImRect        rect[ROW_COUNT];     /* each control's rect, this frame */
    ImGuiID       id[ROW_COUNT];
    float         nameY    = 0.0f;     /* the combo row's name, screen y */
    float         nameX    = 0.0f;     /* where the names start, screen x */
    bool          stacked  = false;
    float         valueW   = 0.0f;
    int           detail   = 1;
    bool          groupOpen = false;   /* the group's rows were drawn */
    ImRect        groupHead;           /* the group heading's rect */
    ImRect        detailRect;          /* the picker inside the group */
    float         noteX    = 0.0f;     /* the note under it, screen x */
};

void rigFrame(RowsRig &r) {
    ImGui::SetCurrentContext(r.ctx);
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(10.0f, 10.0f));
    ImGui::SetNextWindowSize(ImVec2(r.winW, 400.0f));
    ImGui::Begin("Rows", nullptr, ImGuiWindowFlags_NoSavedSettings);
    settingsRowsBegin("##rows");
    r.nameX = ImGui::GetWindowPos().x + settingsRowsState().x0;

    static const char *items[] = { "One", "Two", "Three" };
    r.nameY = ImGui::GetCursorScreenPos().y;
    settingsRowLabel("A picker:");
    if (r.focusFirst) {
        ImGui::SetKeyboardFocusHere();
        r.focusFirst = false;
    }
    ImGui::Combo("##combo", &r.pick, items, 3);
    r.rect[ROW_COMBO] = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    r.id[ROW_COMBO] = ImGui::GetItemID();

    settingsRowHeading("Group");
    if (settingsRowCheckbox("A tick box with a longer name", &r.box)) {
        r.boxChanged = true;
    }
    r.rect[ROW_BOX] = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    r.id[ROW_BOX] = ImGui::GetItemID();

    settingsRowLabel("A slider", nullptr, 1);
    ImGui::SliderInt("##slider", &r.level, 0, 100, "%d%%");
    r.rect[ROW_SLIDER] = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    r.id[ROW_SLIDER] = ImGui::GetItemID();

    settingsRowLabel("A field");
    ImGui::InputText("##field", r.text, sizeof(r.text));
    r.rect[ROW_FIELD] = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    r.id[ROW_FIELD] = ImGui::GetItemID();

    /* A group that opens and closes, with a picker row and the note under
       it, as the 3D tab's quality details are drawn. */
    static const char *levels[] = { "Low", "Medium", "High" };
    r.groupOpen = settingsRowGroup("Details");
    r.groupHead = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    if (r.groupOpen) {
        settingsRowCombo("A detail", "##detail", &r.detail, levels, 3);
        r.detailRect = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        settingsRowNoteUnder("A change takes a moment.");
        r.noteX = ImGui::GetItemRectMin().x;
    }

    r.stacked = settingsRowsState().stacked;
    r.valueW  = settingsRowsState().valueW;
    settingsRowsEnd();
    ImGui::End();
    ImGui::Render();
}

void rigFrames(RowsRig &r, int n) {
    for (int i = 0; i < n; i++) rigFrame(r);
}

void rigCreate(RowsRig &r, float winW) {
    r = RowsRig();
    r.winW = winW;
    r.ctx  = ImGui::CreateContext();
    ImGui::SetCurrentContext(r.ctx);
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename  = nullptr;
    io.LogFilename  = nullptr;
    io.DisplaySize  = ImVec2(1000.0f, 800.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.ConfigFlags  |= ImGuiConfigFlags_NavEnableKeyboard;
    io.Fonts->AddFontDefault();
    /* The first frame measures the names; the second lays out by them. */
    rigFrames(r, 2);
}

void rigClose(RowsRig &r) {
    if (r.ctx) ImGui::DestroyContext(r.ctx);
    r.ctx = nullptr;
}

void rigClick(RowsRig &r, ImVec2 at) {
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(at.x, at.y);
    rigFrame(r);
    io.AddMouseButtonEvent(0, true);
    rigFrame(r);
    io.AddMouseButtonEvent(0, false);
    rigFrame(r);
}

void rigKey(RowsRig &r, ImGuiKey key) {
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(key, true);
    rigFrame(r);
    io.AddKeyEvent(key, false);
    rigFrame(r);
}

bool closeTo(float a, float b) {
    return a - b < 0.5f && b - a < 0.5f;
}

} // namespace

/* Every control starts at one x, the picker, slider and field are the same
   width, and the names sit to their left on the same line. */
extern "C" int run_settings_rows_controls_line_up(void) {
    RowsRig r;
    int rc = 0;
    rigCreate(r, 700.0f);

    UT_CHECK_MSG(!r.stacked, "a wide panel should lay the rows out in two columns");
    for (int i = 1; i < ROW_COUNT; i++) {
        UT_CHECK_MSG(closeTo(r.rect[i].Min.x, r.rect[ROW_COMBO].Min.x),
                     "every control should start at the same x");
    }
    UT_CHECK(closeTo(r.rect[ROW_COMBO].GetWidth(), r.valueW));
    UT_CHECK(closeTo(r.rect[ROW_SLIDER].GetWidth(), r.valueW));
    UT_CHECK(closeTo(r.rect[ROW_FIELD].GetWidth(), r.valueW));
    UT_CHECK_MSG(r.rect[ROW_COMBO].Min.x > r.nameX + 20.0f,
                 "the controls should sit right of the names");
    UT_CHECK_MSG(closeTo(r.rect[ROW_COMBO].Min.y, r.nameY),
                 "a name and its control should share a line");
done:
    rigClose(r);
    return rc;
}

/* A click on a tick box row's name ticks the box, and a second untick it,
   the way a box's own label does. */
extern "C" int run_settings_rows_name_click_toggles(void) {
    RowsRig r;
    int rc = 0;
    rigCreate(r, 700.0f);

    const ImVec2 onName(r.nameX + 4.0f, r.rect[ROW_BOX].GetCenter().y);
    UT_CHECK(!r.box);
    rigClick(r, onName);
    UT_CHECK_MSG(r.box, "clicking the name should tick the box");
    UT_CHECK_MSG(r.boxChanged, "the row should report the change");
    r.boxChanged = false;
    rigClick(r, onName);
    UT_CHECK_MSG(!r.box, "clicking the name again should untick it");
    UT_CHECK(r.boxChanged);
done:
    rigClose(r);
    return rc;
}

/* A panel too narrow for both columns puts each name above its control,
   and the controls still start at one x. */
extern "C" int run_settings_rows_narrow_stacks(void) {
    RowsRig r;
    int rc = 0;
    rigCreate(r, 180.0f);

    UT_CHECK_MSG(r.stacked, "a narrow panel should stack the rows");
    UT_CHECK_MSG(r.rect[ROW_COMBO].Min.y > r.nameY + 4.0f,
                 "the control should be below its name");
    UT_CHECK(closeTo(r.rect[ROW_FIELD].Min.x, r.rect[ROW_COMBO].Min.x));
    UT_CHECK_MSG(r.rect[ROW_COMBO].Max.x <= 10.0f + 180.0f,
                 "the control should fit the panel");
done:
    rigClose(r);
    return rc;
}

/* Down steps from control to control in the order they are drawn, never
   stopping on a name; up comes back the same way; and a slider, once
   activated, takes left and right. */
extern "C" int run_settings_rows_nav_order(void) {
    RowsRig r;
    int rc = 0;
    rigCreate(r, 700.0f);
    ImGuiContext &g = *r.ctx;

    r.focusFirst = true;
    rigFrames(r, 2);
    UT_CHECK_MSG(g.NavId == r.id[ROW_COMBO], "the picker should hold the focus");
    for (int i = 1; i < ROW_COUNT; i++) {
        rigKey(r, ImGuiKey_DownArrow);
        UT_CHECK_MSG(g.NavId == r.id[i], "down should reach the next control");
    }
    for (int i = ROW_COUNT - 2; i >= 0; i--) {
        rigKey(r, ImGuiKey_UpArrow);
        UT_CHECK_MSG(g.NavId == r.id[i], "up should reach the control above");
    }

    /* To the slider, activate it, and step it to the right. */
    rigKey(r, ImGuiKey_DownArrow);
    rigKey(r, ImGuiKey_DownArrow);
    UT_CHECK(g.NavId == r.id[ROW_SLIDER]);
    {
        const int before = r.level;
        rigKey(r, ImGuiKey_Space);
        rigKey(r, ImGuiKey_RightArrow);
        UT_CHECK_MSG(r.level > before, "right should raise the slider");
        rigKey(r, ImGuiKey_LeftArrow);
        rigKey(r, ImGuiKey_LeftArrow);
        UT_CHECK_MSG(r.level < before, "left should lower the slider");
    }
done:
    rigClose(r);
    return rc;
}

/* A group heading spans both columns and no more; open, its picker row lines
   up with the rows outside it and the note sits under the control; a click
   on the heading closes the group. */
extern "C" int run_settings_rows_group(void) {
    RowsRig r;
    int rc = 0;
    rigCreate(r, 700.0f);

    UT_CHECK_MSG(r.groupOpen, "the group should start open");
    UT_CHECK(closeTo(r.detailRect.Min.x, r.rect[ROW_COMBO].Min.x));
    UT_CHECK(closeTo(r.detailRect.GetWidth(), r.valueW));
    UT_CHECK_MSG(closeTo(r.noteX, r.rect[ROW_COMBO].Min.x),
                 "the note should start in the control column");
    UT_CHECK_MSG(r.groupHead.Max.x <= r.rect[ROW_COMBO].Max.x + 8.0f,
                 "the heading should be no wider than the rows");
    rigClick(r, r.groupHead.GetCenter());
    UT_CHECK_MSG(!r.groupOpen, "a click on the heading should close the group");
done:
    rigClose(r);
    return rc;
}
