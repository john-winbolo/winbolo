/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The random map options: no two controls share an ImGui ID.
 *
 * ImGui makes a control's ID from its label, so two labels that are the same
 * word in a translation give two controls one ID unless each has its own
 * (Outline and Shape in the Map Maker style panel are both one word in
 * Polish). This draws the options for every map type and Map Maker preset in
 * every language of data/lang and moves the mouse down the controls. Each ID
 * must be hovered in one unbroken stretch: an ID that comes back lower down
 * belongs to two controls.
 */
#include <stdio.h>
#include <string.h>

#include <map>
#include <set>
#include <string>

#include "imgui.h"
#include "imgui_internal.h"

#include "mapeditor_imgui.h"
#include "../../src/gui/lang.h"
#include "../../src/gui/sdl3/lang_names.inc"

extern "C" {
#include "test_harness.h"
extern char *(*ut_langText)(langid id);
}

namespace {

std::map<langid, std::string> s_text;

char *textFor(langid id) {
    auto it = s_text.find(id);
    return it == s_text.end() ? nullptr : &it->second[0];
}

/* Adds the STR_X=text lines of one language file over what is loaded. */
bool loadLang(const char *code) {
    static std::map<std::string, langid> ids;
    if (ids.empty()) {
        for (const LangNameEntry &e : kLangNameTable) ids[e.name] = e.id;
    }
    std::string path = std::string(WB_REPO_ROOT_DIR) + "/data/lang/" + code + ".txt";
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    static char line[16384];
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        auto it = ids.find(line);
        if (it == ids.end()) continue;
        s_text[it->second] = eq + 1;
        found++;
    }
    fclose(f);
    return found > 0;
}

constexpr float kWinW = 700.0f;
constexpr float kWinH = 1600.0f;

void frame(MapGenConfig *cfg, float mouseY) {
    ImGuiIO &io = ImGui::GetIO();
    io.DeltaTime = 1.0f / 60.0f;
    io.AddMousePosEvent(60.0f, mouseY);
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(kWinW, kWinH));
    ImGui::Begin("options", nullptr, ImGuiWindowFlags_NoDecoration);
    mapGenImguiControls(cfg);
    ImGui::End();
    ImGui::Render();
}

/* Returns how many controls the mouse met, or -1 with the height at which an
 * ID came back in *atY. */
int sweep(MapGenConfig *cfg, float *atY) {
    std::set<ImGuiID> seen;
    ImGuiID last = 0;
    frame(cfg, -100.0f);
    frame(cfg, -100.0f);
    for (float y = 2.0f; y < kWinH; y += 6.0f) {
        frame(cfg, y);
        ImGuiID id = ImGui::GetCurrentContext()->HoveredId;
        if (id != 0 && id != last && !seen.insert(id).second) {
            *atY = y;
            return -1;
        }
        if (id != 0) last = id;
    }
    return (int)seen.size();
}

} // namespace

extern "C" int run_mapgen_imgui_ids_unique(void) {
    static const char *const codes[] = {
        "en", "cs", "de", "es", "fr", "it", "ja", "ko", "nl", "pl",
        "pt-BR", "ru", "sv", "tr", "uk", "zh-CN", "zh-TW",
    };
    int rc = 0;
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename  = nullptr;
    io.LogFilename  = nullptr;
    io.DisplaySize  = ImVec2(kWinW, kWinH);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->AddFontDefault();
    ut_langText = textFor;

    for (const char *code : codes) {
        s_text.clear();
        /* A string a language does not have is shown in English. */
        UT_CHECK_MSG(loadLang("en") && loadLang(code), "a data/lang file could not be read");
        for (int type = 0; type < MAPGEN_TYPE_COUNT; type++) {
            int presets = type == MAPGEN_MAKER ? mapGenPresetCount() : 1;
            for (int p = 0; p < presets; p++) {
                MapGenConfig cfg = mapGenDefaultConfig(type);
                if (type == MAPGEN_MAKER) cfg.params.maker.preset = p;
                float y = 0.0f;
                int n = sweep(&cfg, &y);
                char msg[160];
                snprintf(msg, sizeof(msg),
                         "%s, map type %d, preset %d: %s (%d controls, y %.0f)",
                         code, type, p,
                         n < 0 ? "two controls share an ID" : "too few controls met",
                         n, y);
                UT_CHECK_MSG(n >= 8, "%s", msg);
            }
        }
    }
done:
    ut_langText = nullptr;
    s_text.clear();
    ImGui::DestroyContext(ctx);
    return rc;
}
