/*
 * imgui_game_viewport.cpp - Game background rendering and input handling
 *
 * Copyright (c) 1998-2026 John Morrison.
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 */

#include "imgui_game_viewport.h"
#include "imgui_main_menu.h"
#include "imgui_dock.h"
#include "imgui_item_info.h"
#include "imgui_clip_gif.h"
#include "imgui.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

/* Include logviewer.h (which pulls in backend.h with updateType enum and lv_ declarations).
 * Do NOT include draw.h by bare name — it resolves to src/gui/sdl3/draw.h which
 * pulls in bolo headers with conflicting type definitions. */
extern "C" {
    #include "logviewer.h"
    #include "../lv_dock_fit.h"
    #include "../lv_tank_pick.h"
    #include "../lv_marks.h"
    void lv_screenMouseInformationClick(int xPos, int yPos);
    void lv_screenMouseClick(int xPos, int yPos);
    void lv_screenSelectTank(int slot);
    void lv_screenChooseTank(int slot);
    void lv_screenTogglePerspective(unsigned char playerNum);
    int lv_screenPerspectivePlayer(void);
    void lv_screenClearPerspective(void);
    int lv_drawTankAtPoint(float xPoints, float yPoints);
    void lv_clientMutexWaitFor(void);
    void lv_clientMutexRelease(void);
    struct SDL_Texture *lv_drawGetGameTexture(void);
    void lv_drawZoomIn(int mouseScreenX, int mouseScreenY);
    void lv_drawZoomOut(int mouseScreenX, int mouseScreenY);
    float lv_drawGetZoomLevel(void);
    void lv_windowPlay(void);
    void lv_windowPause(void);
    void lv_screenGetSubOffset(int *x, int *y);
    void lv_screenPanToTotalPixels(int totalPxX, int totalPxY);
    #include "../game_view3d.h"
}
#if defined(LV_SCENE3D)
#include "scene3d_view.h"
#endif

static LogViewerState *s_lv = nullptr;

/* Tile size constant from tiles.h */
#define TILE_SIZE_X 16
#define TILE_SIZE_Y 16

/* Direction constants for lv_screenUpdate() - uses updateType enum from backend.h */

/* Drag threshold in pixels - must match main.c */
#define DRAG_THRESHOLD 4

/* Drag state. Pan position is tracked as a total in zoom-1 native pixels
 * so the drag handler can pan smoothly at sub-tile granularity instead of
 * snapping to whole tiles. */
static bool s_is_dragging = false;
/* The tank the last click on the map was on, -1 for none: the second click
 * of a double click must be on the same tank. */
static int s_last_click_tank = -1;
/* The player whose view was shown before the first click of a pair did
 * anything, -1 for all teams: what the second click of the pair decides on. */
static int s_view_before_pair = -1;
static bool s_is_mouse_down = false;
static float s_drag_start_x = 0.0f;
static float s_drag_start_y = 0.0f;
static int s_drag_start_total_px_x = 0;
static int s_drag_start_total_px_y = 0;

/* The lines drawn on the map with Shift and the left button (lv_marks.h),
 * and whether one is being drawn now. */
static LvMarks s_marks;
static bool s_marking = false;
/* The line's width in points, with a dark edge round it so it shows on any
 * ground, and its colour. */
#define MARK_THICK      4.0f
#define MARK_EDGE_THICK 7.0f
#define MARK_R 255
#define MARK_G 221
#define MARK_B 0
/* Points closer than this on the screen to the last one kept are dropped. */
#define MARK_MIN_STEP   2.0f

void lv_imgui_game_viewport_init(struct LogViewerState *lv) {
    s_lv = lv;
    s_is_dragging = false;
    s_is_mouse_down = false;
    s_drag_start_x = 0.0f;
    s_drag_start_y = 0.0f;
    s_drag_start_total_px_x = 0;
    s_drag_start_total_px_y = 0;
    s_marking = false;
    lvMarksClear(&s_marks);
}

static int screen_to_game_coords(float screen_x, float screen_y,
                                  int *game_x, int *game_y);

static uint64_t marks_now_ms(void) {
    return (uint64_t)(ImGui::GetTime() * 1000.0);
}

/* Where the map's top left pixel at the current pan is drawn on the screen,
 * the pan in map pixels at zoom 1, and the zoom: what turns a point on the
 * screen into one on the map and back. */
static void marks_view(float *originX, float *originY, float *panX, float *panY, float *zoom) {
    LvDockMargins dock = { 0, 0, 0, 0 };
    unsigned char ox = 0, oy = 0;
    int sx = 0, sy = 0;

    lv_imgui_dock_map_margins(&dock.left, &dock.top, &dock.right, &dock.bottom);
    lv_screenGetOffsets(&ox, &oy);
    lv_screenGetSubOffset(&sx, &sy);
    *originX = (float)dock.left;
    *originY = lv_imgui_get_menu_bar_height() + (float)dock.top;
    *panX = (float)((int)ox * TILE_SIZE_X + sx);
    *panY = (float)((int)oy * TILE_SIZE_Y + sy);
    *zoom = lv_drawGetZoomLevel();
    if (*zoom <= 0.0f) *zoom = 1.0f;
}

/* Shift and the left button on the map draws a line; the line follows the
 * mouse until the button comes up. Returns 1 while it has the mouse, so the
 * map is neither moved nor clicked. */
static int marks_process_input(ImGuiIO& io) {
    float originX, originY, panX, panY, zoom;

    if (s_marking) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            lvMarksEnd(&s_marks, marks_now_ms());
            s_marking = false;
            return 1;
        }
        if (ImGui::IsMousePosValid()) {
            marks_view(&originX, &originY, &panX, &panY, &zoom);
            lvMarksAdd(&s_marks, panX + (io.MousePos.x - originX) / zoom,
                       panY + (io.MousePos.y - originY) / zoom, MARK_MIN_STEP / zoom);
        }
        return 1;
    }
    if (io.KeyShift && !io.WantCaptureMouse && !s_is_mouse_down &&
        !lv_clip_gif_frame_has_mouse() &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        int game_x, game_y;
        if (!screen_to_game_coords(io.MousePos.x, io.MousePos.y, &game_x, &game_y)) {
            return 0;
        }
        marks_view(&originX, &originY, &panX, &panY, &zoom);
        lvMarksBegin(&s_marks, panX + (io.MousePos.x - originX) / zoom,
                     panY + (io.MousePos.y - originY) / zoom);
        s_marking = true;
        return 1;
    }
    return 0;
}

/* Read the current pan position as a single total in zoom-1 native pixels. */
static void get_total_pan_pixels(int *outX, int *outY) {
    unsigned char ox = 0, oy = 0;
    int sx = 0, sy = 0;
    lv_screenGetOffsets(&ox, &oy);
    lv_screenGetSubOffset(&sx, &sy);
    *outX = (int)ox * TILE_SIZE_X + sx;
    *outY = (int)oy * TILE_SIZE_Y + sy;
}

void lv_imgui_game_viewport_render_background(void) {
    /* This function is now a no-op - the game texture is rendered
     * in the main loop via lv_drawBlitGameTexture() which already
     * handles the menu bar offset.
     * 
     * The input processing is handled separately in 
     * lv_imgui_game_viewport_process_input() which is called after
     * ImGui renders to check if input should go to the game.
     */
}

/* Convert screen coordinates to game texture coordinates.
 * Accounts for menu bar offset at the top of the window, the user
 * zoom level, and the sub-pixel pan offset from smooth scrolling.
 * Returns 1 if coordinates are within game texture bounds, 0 otherwise.
 */
static int screen_to_game_coords(float screen_x, float screen_y,
                                  int *game_x, int *game_y) {
    float menu_bar_height = lv_imgui_get_menu_bar_height();
    float zoom = lv_drawGetZoomLevel();
    if (zoom <= 0.0f) zoom = 1.0f;

    /* The blit srcRect starts at (subPxX, subPxY) in the texture target,
     * so screen pixel 0 corresponds to texture pixel subPxX, not 0. */
    int subPxX = 0, subPxY = 0;
    lv_screenGetSubOffset(&subPxX, &subPxY);

    /* The map starts under the menu bar, past the left and top sidebars. */
    LvDockMargins full = { 0, 0, 0, 0 };
    LvDockMargins dock = { 0, 0, 0, 0 };
    lv_imgui_dock_margins(&full.left, &full.top, &full.right, &full.bottom);
    /* The map goes under a sidebar whose unused part is clear, so it starts
     * at the window's edge there. */
    lv_imgui_dock_map_margins(&dock.left, &dock.top, &dock.right, &dock.bottom);

    /* A sidebar's part of the window is not map, even where the map's last
     * square runs a little way under the sidebar's edge. The clear part of a
     * sidebar is map; its panels are not. */
    if (full.left + full.top + full.right + full.bottom > 0 &&
        !lv_imgui_dock_point_on_map(screen_x, screen_y)) {
        *game_x = *game_y = 0;
        return 0;
    }

    *game_x = (int)((screen_x - (float)dock.left) / zoom) + subPxX;
    *game_y = (int)((screen_y - menu_bar_height - (float)dock.top) / zoom) + subPxY;

    /* Check if coordinates are within game texture bounds */
    if (*game_x < 0 || *game_y < 0) {
        return 0;
    }

    /* Use actual viewport tile count, not a hardcoded limit */
    int game_width = (s_lv->screenSizeX + 1) * TILE_SIZE_X;
    int game_height = (s_lv->screenSizeY + 1) * TILE_SIZE_Y;

    if (*game_x >= game_width || *game_y >= game_height) {
        return 0;
    }

    return 1;
}

/* ---- the 3D view ----
 * The scene is drawn by game_view3d.c over the map's part of the window.
 * Here: the mouse and keys that move its camera, and the tank names over it.
 *
 *   drag            moves the camera over the map (and frees it from a tank)
 *   right drag      turns the camera
 *   wheel           nearer or further along the zoom rungs, and past the
 *                   furthest up towards straight down and on to the 2D
 *                   map, as in the game (logviewer.c's event loop); + and
 *                   - the same (imgui_main_menu.cpp)
 *   Page Up / Down  the slide, as in the game
 *   arrow keys      move the camera
 *   click on a tank selects it, and the camera follows it
 *   F4              follow the selected tank / leave the camera free */
/* How far each goes is the 3D view's free camera's (scene3d_freecam.h),
 * through lv_view3dCameraInput. */

static bool s_v3d_left_down = false;
static bool s_v3d_dragging = false;
static bool s_v3d_right_down = false;
static ImVec2 s_v3d_press;
static ImVec2 s_v3d_last;

/* A point of the window, in points, as a pixel of the scene. false when the
 * scene has not been drawn or the point is outside it. */
static bool view3d_local(const ImVec2 &p, float *lx, float *ly) {
    float rx, ry, rw, rh;
    const float scale = ImGui::GetIO().DisplayFramebufferScale.x > 0.0f
                            ? ImGui::GetIO().DisplayFramebufferScale.x : 1.0f;
    if (!lv_view3dRect(&rx, &ry, &rw, &rh)) return false;
    *lx = p.x * scale - rx;
    *ly = p.y * scale - ry;
    return *lx >= 0.0f && *ly >= 0.0f && *lx < rw && *ly < rh;
}

static int view3d_process_input(ImGuiIO &io) {
    int processed = 0;
    float lx = 0.0f, ly = 0.0f;
    const bool overUi = io.WantCaptureMouse;

    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && s_v3d_left_down) {
        /* Released: a press that never became a drag is a click. */
        if (!s_v3d_dragging && !overUi && view3d_local(io.MousePos, &lx, &ly)) {
            const int tank = lv_view3dTankAt(lx, ly);
            if (tank >= 0) {
                lv_clientMutexWaitFor();
                lv_screenSelectTank(tank);
                lv_clientMutexRelease();
                lv_view3dSetCameraMode(LV_VIEW3D_CAMERA_FOLLOW);
            }
            processed = 1;
        }
        s_v3d_left_down = false;
        s_v3d_dragging = false;
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
        s_v3d_right_down = false;
    }

    if (!overUi && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        view3d_local(io.MousePos, &lx, &ly)) {
        s_v3d_left_down = true;
        s_v3d_dragging = false;
        s_v3d_press = s_v3d_last = io.MousePos;
    } else if (s_v3d_left_down) {
        const float dx = io.MousePos.x - s_v3d_press.x;
        const float dy = io.MousePos.y - s_v3d_press.y;
        if (!s_v3d_dragging && (fabsf(dx) >= DRAG_THRESHOLD || fabsf(dy) >= DRAG_THRESHOLD)) {
            s_v3d_dragging = true;
        }
        if (s_v3d_dragging &&
            (io.MousePos.x != s_v3d_last.x || io.MousePos.y != s_v3d_last.y)) {
            /* Places outside the view still pan, while the drag runs on past
               its edge; with no view rectangle there is nothing to pan. */
            float fx = 0.0f, fy = 0.0f, tx = 0.0f, ty = 0.0f;
            float rx, ry, rw, rh;
            if (lv_view3dRect(&rx, &ry, &rw, &rh)) {
                view3d_local(s_v3d_last, &fx, &fy);
                view3d_local(io.MousePos, &tx, &ty);
                lv_view3dPan(fx, fy, tx, ty);
            }
            s_v3d_last = io.MousePos;
            processed = 1;
        }
    }

    Scene3dFreeCamInput in = {};
    in.dt = io.DeltaTime;
    if (!overUi && ImGui::IsMouseClicked(ImGuiMouseButton_Right) &&
        view3d_local(io.MousePos, &lx, &ly)) {
        s_v3d_right_down = true;
        s_v3d_last = io.MousePos;
    } else if (s_v3d_right_down && io.MouseDelta.x != 0.0f) {
        /* Turns the camera; the ground goes the way the mouse does. */
        in.turnDx = io.MouseDelta.x;
    }

    if (!io.WantCaptureKeyboard) {
        if (ImGui::IsKeyDown(ImGuiKey_PageUp))     in.tiltKeys  += 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_PageDown))   in.tiltKeys  -= 1.0f;
        in.tiltUpPress   = ImGui::IsKeyPressed(ImGuiKey_PageUp, false);
        in.tiltDownPress = ImGui::IsKeyPressed(ImGuiKey_PageDown, false);
        if (ImGui::IsKeyDown(ImGuiKey_LeftArrow))  in.panAcross -= 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_RightArrow)) in.panAcross += 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_UpArrow))    in.panAhead  += 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_DownArrow))  in.panAhead  -= 1.0f;
    }
    if (lv_view3dCameraInput(&in, io.DisplayFramebufferScale.x) != 0 ||
        (lv_view3dRect(NULL, NULL, NULL, NULL) &&
         (in.panAcross != 0.0f || in.panAhead != 0.0f))) {
        processed = 1;
    }

    if (!io.WantCaptureKeyboard) {
        if (ImGui::IsKeyPressed(ImGuiKey_F4, false)) {
            lv_view3dSetCameraMode(lv_view3dCameraMode() == LV_VIEW3D_CAMERA_FOLLOW
                                       ? LV_VIEW3D_CAMERA_FREE
                                       : LV_VIEW3D_CAMERA_FOLLOW);
            processed = 1;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
            if (s_lv->playIsPlaying) {
                lv_windowPause();
            } else {
                lv_windowPlay();
            }
            processed = 1;
        }
    }
    return processed;
}

/* The names over the scene's tanks, under the panels. */
static void view3d_draw_labels(void) {
#if defined(LV_SCENE3D)
    const Scene3dView *view = lv_view3dView();
    float rx, ry, rw, rh;
    if (view == nullptr || !lv_view3dRect(&rx, &ry, &rw, &rh)) return;
    const float scale = ImGui::GetIO().DisplayFramebufferScale.x > 0.0f
                            ? ImGui::GetIO().DisplayFramebufferScale.x : 1.0f;
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    dl->PushClipRect(ImVec2(rx / scale, ry / scale),
                     ImVec2((rx + rw) / scale, (ry + rh) / scale), true);
    {
        /* What the view lays the next frame's labels out with. */
        const ImVec2 sample = ImGui::CalcTextSize("Mn0e");
        scene3dViewSetLabelMetrics(lv_view3dView(), sample.x * 0.25f * scale,
                                   (sample.y + 2.0f) * scale);
    }
    const int count = scene3dViewLabelCount(view);
    const Scene3dViewLabel *labels = scene3dViewLabels(view);
    /* A label moved aside to make room has a thin line back to what it
       names. The lines go down first, so that none crosses a word. */
    for (int i = 0; i < count; i++) {
        const Scene3dViewLabel *l = &labels[i];
        if (!l->moved) continue;
        const ImVec2 a((rx + l->lineX0) / scale, (ry + l->lineY0) / scale);
        const ImVec2 b((rx + l->lineX1) / scale, (ry + l->lineY1) / scale);
        dl->AddLine(a, b, IM_COL32(0, 0, 0, 150), 2.5f,
                    ImDrawFlags_StrokeLegacy);
        dl->AddLine(a, b, IM_COL32(255, 255, 255, 200), 1.0f,
                    ImDrawFlags_StrokeLegacy);
    }
    for (int i = 0; i < count; i++) {
        const Scene3dViewLabel *l = &labels[i];
        const ImVec2 size = ImGui::CalcTextSize(l->text);
        const ImVec2 pos(floorf((rx + l->x) / scale - size.x * 0.5f),
                         floorf((ry + l->y) / scale - size.y * 0.5f));
        dl->AddRectFilled(ImVec2(pos.x - 3.0f, pos.y - 1.0f),
                          ImVec2(pos.x + size.x + 3.0f, pos.y + size.y + 1.0f),
                          IM_COL32(0, 0, 0, 120), 3.0f);
        dl->AddText(pos, IM_COL32(255, 255, 255, 255), l->text);
    }
    dl->PopClipRect();
#endif
}

void lv_imgui_game_viewport_hover(void) {
    ImGuiIO& io = ImGui::GetIO();
    /* The 2D map's pillbox tooltip asks which square the mouse is over. */
    if (lv_view3dHasInput()) return;
    int game_x, game_y;
    int number, team = -1, colour = -1;
    unsigned char owner = NEUTRAL, armour = 0;
    char name[PLAYER_NAME_LEN];

    /* Only over the map of the overview, with nothing of ImGui's under the
     * mouse, and not while the map is dragged. */
    if (s_lv == nullptr || s_lv->isLoaded == 0 || s_lv->gameView) return;
    if (io.WantCaptureMouse || s_is_dragging || s_marking || !ImGui::IsMousePosValid()) return;
    /* Nor over the crop frame of recording mode, which has the mouse. */
    if (lv_clip_gif_frame_has_mouse()) return;
    if (!screen_to_game_coords(io.MousePos.x, io.MousePos.y, &game_x, &game_y)) return;

    name[0] = '\0';
    lv_clientMutexWaitFor();
    number = lv_screenPillAt(game_x, game_y, &owner, &armour, &team);
    if (number > 0 && owner != NEUTRAL) {
        lv_screenGetPlayerName(name, owner, sizeof(name));
        if (name[0] == '\0') snprintf(name, sizeof(name), "%d", (int)owner);
    }
    if (team >= 0) colour = lv_screenTeamColour(team);
    lv_clientMutexRelease();

    if (number > 0) {
        lv_imgui_item_info_pill_tooltip(number, (owner != NEUTRAL) ? name : nullptr, colour,
                                        armour);
    }
}

bool lv_imgui_game_viewport_mouse_held(void) {
    return s_is_mouse_down;
}

int lv_imgui_game_viewport_process_input(void) {
    ImGuiIO& io = ImGui::GetIO();
    int input_processed = 0;
    
    /* Only process input if a log is loaded */
    if (s_lv->isLoaded == 0) {
        return 0;
    }
    if (lv_view3dHasInput() && !s_lv->gameView) {
        s_is_mouse_down = false;
        s_is_dragging = false;
        return view3d_process_input(io);
    }
    
    /* A line being drawn on the map has the left button until it comes up:
     * the map is neither moved nor clicked. The right button and the keys
     * below still work while it is drawn. */
    const bool marking = marks_process_input(io) != 0;
    if (marking) {
        input_processed = 1;
    }

    /* Check if ImGui wants to capture input - if so, don't process for game.
     * The crop frame of recording mode is the same: a press on it moves or
     * sizes the frame. A press that the map already has stays the map's. */
    if (io.WantCaptureMouse || (!s_is_mouse_down && lv_clip_gif_frame_has_mouse())) {
        /* ImGui UI is using the mouse - reset drag state */
        if (s_is_mouse_down && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            s_is_mouse_down = false;
            s_is_dragging = false;
        }
        return input_processed;
    }

    /* Mouse-wheel zoom is handled directly in the main SDL event loop
     * in logviewer.c (gated on lv_imgui_want_capture_mouse), so it works
     * regardless of whether a log is loaded yet and doesn't depend on
     * io.MouseWheel surviving across ImGui frame boundaries. */

    /* Process mouse input */
    if (!marking && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (!s_is_mouse_down) {
            /* Mouse just went down - start tracking */
            s_is_mouse_down = true;
            s_is_dragging = false;
            s_drag_start_x = io.MousePos.x;
            s_drag_start_y = io.MousePos.y;
            get_total_pan_pixels(&s_drag_start_total_px_x,
                                 &s_drag_start_total_px_y);
        } else {
            /* Mouse is still down - check for drag */
            float dx = io.MousePos.x - s_drag_start_x;
            float dy = io.MousePos.y - s_drag_start_y;

            /* Check if we've exceeded the drag threshold */
            if (!s_is_dragging) {
                if (dx >= DRAG_THRESHOLD || dx <= -DRAG_THRESHOLD ||
                    dy >= DRAG_THRESHOLD || dy <= -DRAG_THRESHOLD) {
                    s_is_dragging = true;
                }
            }

            /* Pan in zoom-1 native pixel units: each on-screen pixel maps
             * to 1/zoom texture pixels. Drag right => see further left of
             * map, so subtract the delta. */
            if (s_is_dragging) {
                float zoom = lv_drawGetZoomLevel();
                if (zoom <= 0.0f) zoom = 1.0f;
                int delta_px_x = (int)(dx / zoom);
                int delta_px_y = (int)(dy / zoom);
                int new_total_x = s_drag_start_total_px_x - delta_px_x;
                int new_total_y = s_drag_start_total_px_y - delta_px_y;

                lv_screenPanToTotalPixels(new_total_x, new_total_y);
                input_processed = 1;
            }
        }
    }

    if (!marking && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        if (s_is_mouse_down) {
            if (s_is_dragging) {
                /* End of drag - finalize position (sub-pixel-aware, see above) */
                float dx = io.MousePos.x - s_drag_start_x;
                float dy = io.MousePos.y - s_drag_start_y;
                float zoom = lv_drawGetZoomLevel();
                if (zoom <= 0.0f) zoom = 1.0f;
                int delta_px_x = (int)(dx / zoom);
                int delta_px_y = (int)(dy / zoom);
                int new_total_x = s_drag_start_total_px_x - delta_px_x;
                int new_total_y = s_drag_start_total_px_y - delta_px_y;

                lv_screenPanToTotalPixels(new_total_x, new_total_y);
            } else {
                /* Click without drag - handle as selection */
                int game_x, game_y;
                if (screen_to_game_coords(io.MousePos.x, io.MousePos.y, &game_x, &game_y)) {
                    /* A click on a tank's picture selects that tank: the
                     * Tank panel shows it and the map marks it. In
                     * Information mode that is all it does to the players,
                     * and the square under the click still gets its
                     * information. In Select Team mode the tank is also the
                     * team picked, as a click on its square was before. */
                    int tank = lv_drawTankAtPoint(io.MousePos.x, io.MousePos.y);
                    /* Which click in a row this is (ImGui counts them by
                     * its double click time and distance). */
                    const int clicks = (int)io.MouseClickedLastCount[ImGuiMouseButton_Left];
                    const int prevTank = (clicks >= 2) ? s_last_click_tank : -1;
                    s_last_click_tank = tank;
                    /* The view as it is before the first click of a pair
                     * (the 1st, the 3rd... click of a row) does anything. */
                    if ((clicks % 2) != 0) {
                        lv_clientMutexWaitFor();
                        s_view_before_pair = lv_screenPerspectivePlayer();
                        lv_clientMutexRelease();
                    }
                    if (lv_imgui_get_mode_information()) {
                        if (tank >= 0) {
                            lv_clientMutexWaitFor();
                            lv_screenSelectTank(tank);
                            lv_clientMutexRelease();
                        }
                        lv_screenMouseInformationClick(game_x, game_y);
                    } else if (tank >= 0) {
                        lv_clientMutexWaitFor();
                        lv_screenChooseTank(tank);
                        lv_clientMutexRelease();
                    } else {
                        lv_screenMouseClick(game_x, game_y);
                    }
                    /* A double click on a tank also changes whose view is
                     * shown, in either mode: the view of that tank's player
                     * comes on, or goes off again when it was on before the
                     * double click. The click itself did all a single click
                     * does, just above; in Select Team mode that can have
                     * moved a view that was on to this tank, so the state to
                     * end in is set here, whatever the first click did. */
                    if (tank >= 0) {
                        const LvMapClickView view =
                            lvMapClickViewsTank(clicks, tank, prevTank, s_view_before_pair);
                        if (view != LV_MAP_VIEW_KEEP) {
                            lv_clientMutexWaitFor();
                            const int now = lv_screenPerspectivePlayer();
                            if (view == LV_MAP_VIEW_OFF && now >= 0) {
                                /* The HUD panel's X. The tank stays selected. */
                                lv_screenClearPerspective();
                            } else if (view == LV_MAP_VIEW_ON && now != tank) {
                                /* The HUD panel's call for a click on a tank
                                 * whose view is not on. */
                                lv_screenTogglePerspective((unsigned char)tank);
                            }
                            lv_clientMutexRelease();
                        }
                    }
                    input_processed = 1;
                }
            }
            
            s_is_mouse_down = false;
            s_is_dragging = false;
        }
    }
    
    /* Right-click for centering on point */
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        if (!io.WantCaptureMouse) {
            int game_x, game_y;
            if (screen_to_game_coords(io.MousePos.x, io.MousePos.y, &game_x, &game_y)) {
                lv_screenMouseCentreClick(game_x, game_y);
                input_processed = 1;
            }
        }
    }
    
    /* Keyboard input - arrow keys for scrolling */
    if (!io.WantCaptureKeyboard) {
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) {
            lv_screenUpdate(left);
            input_processed = 1;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) {
            lv_screenUpdate(right);
            input_processed = 1;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) {
            lv_screenUpdate(up);
            input_processed = 1;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) {
            lv_screenUpdate(down);
            input_processed = 1;
        }
        /* Spacebar toggles playback. Matches the Play/Pause button in the
         * Controls panel; same isLoaded gating since the function returns
         * early when no log is loaded. */
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
            if (s_lv->playIsPlaying) {
                lv_windowPause();
            } else {
                lv_windowPlay();
            }
            input_processed = 1;
        }
    }

    return input_processed;
}

bool lv_imgui_game_viewport_map_to_screen(float mapX, float mapY, float *sx, float *sy) {
    float originX, originY, panX, panY, zoom;
    if (lv_view3dHasInput()) {
#if defined(LV_SCENE3D)
        float rx, ry, rw, rh, px, py;
        const Scene3dView *view = lv_view3dView();
        const float scale = ImGui::GetIO().DisplayFramebufferScale.x > 0.0f
                                ? ImGui::GetIO().DisplayFramebufferScale.x : 1.0f;
        if (view == nullptr || !lv_view3dRect(&rx, &ry, &rw, &rh) ||
            !scene3dViewProject(view, mapX, mapY, 0.0f, &px, &py)) {
            return false;
        }
        *sx = (rx + px) / scale;
        *sy = (ry + py) / scale;
        return true;
#else
        return false;
#endif
    }
    marks_view(&originX, &originY, &panX, &panY, &zoom);
    *sx = originX + (mapX * TILE_SIZE_X - panX) * zoom;
    *sy = originY + (mapY * TILE_SIZE_Y - panY) * zoom;
    return true;
}

void lv_imgui_game_viewport_draw_marks(void) {
    static ImVec2 pts[LV_MARKS_MAX_POINTS];
    float originX, originY, panX, panY, zoom;
    uint64_t now = marks_now_ms();
    int i, j;

    if (s_lv == nullptr || s_lv->isLoaded == 0 || s_lv->gameView) return;
    if (lv_view3dHasInput()) {
        /* The lines are drawn on the 2D map's squares. */
        view3d_draw_labels();
        return;
    }
    lvMarksPrune(&s_marks, now);
    if (s_marks.count == 0) return;

    /* Under the panels and the menu bar, over the map. */
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    marks_view(&originX, &originY, &panX, &panY, &zoom);
    for (i = 0; i < s_marks.count; i++) {
        const LvMarkStroke *st = lvMarksAt(&s_marks, i);
        const float alpha = lvMarksAlpha(st, now);
        if (alpha <= 0.0f || st->count == 0) continue;
        const ImU32 edge = IM_COL32(0, 0, 0, (int)(160.0f * alpha));
        const ImU32 fill = IM_COL32(MARK_R, MARK_G, MARK_B, (int)(255.0f * alpha));
        for (j = 0; j < st->count; j++) {
            pts[j].x = originX + (st->pts[j].x - panX) * zoom;
            pts[j].y = originY + (st->pts[j].y - panY) * zoom;
        }
        if (st->count == 1) {
            /* Shift and a click without a drag: a dot. */
            dl->AddCircleFilled(pts[0], MARK_EDGE_THICK * 0.5f, edge);
            dl->AddCircleFilled(pts[0], MARK_THICK * 0.5f, fill);
        } else {
            dl->AddPolyline(pts, st->count, edge, ImDrawFlags_None, MARK_EDGE_THICK);
            dl->AddPolyline(pts, st->count, fill, ImDrawFlags_None, MARK_THICK);
        }
    }
}
