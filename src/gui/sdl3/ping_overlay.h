/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Ping Overlay
 *Filename:      ping_overlay.h
 *Purpose:
 *  The smart-ping pie menu and the markers for pings that
 *  have arrived.
 *
 *  Two halves, in two places:
 *
 *   * pingOverlayHandleEvent runs at the very top of the main
 *     window's event pump, before ImGui is offered the event
 *     at all. It owns the chord that opens the menu, the
 *     cursor while it is open, and the release that decides
 *     which ping to send. It has to run first because the
 *     map overview lays an InvisibleButton over its picture
 *     to catch a right-drag as a pan: give ImGui the press
 *     and the pan starts, and the swallow block in the pump
 *     then drops the event before the game ever sees it.
 *
 *     Running before ImGui means io.WantCaptureMouse cannot
 *     be asked whether the press was over a panel, so the
 *     answer comes from the frame just drawn instead: each
 *     view records where its map is on screen and whether the
 *     pointer was over it (pingOverlaySetClassicSurface /
 *     pingOverlaySetOverviewSurface /
 *     pingOverlaySetScene3dSurface), and a press opens the
 *     pie only inside that.
 *
 *   * pingOverlayDraw runs inside the ImGui frame and paints
 *     the menu, the world markers and the off-screen edge
 *     markers into the foreground draw list — the same list
 *     the tablet controls draw on, so the ordering against
 *     the rest of the in-game overlay is already settled.
 *
 *  The geometry each half needs is in ping_pie.h and
 *  ping_edge.h; this file is the state machine and the
 *  drawing.
 *
 *  One coordinate space, everywhere: the renderer's own,
 *  which is what ImGui draws and reports the mouse in and
 *  what SDL_ConvertEventToRenderCoordinates turns an event
 *  into. Every event handed to pingOverlayHandleEvent must
 *  already be converted, every rect handed to the surface
 *  setters must be in it, and anything read from SDL in
 *  window coordinates (SDL_GetMouseState) is converted on
 *  the way in. The two spaces are the same until a logical
 *  presentation is set — Steam Deck, Android desktop mode,
 *  mobile tablet — and mixing them there draws the pie
 *  offset and hit-tests the map against the wrong pixels.
 *********************************************************/

#ifndef WINBOLO_PING_OVERLAY_H
#define WINBOLO_PING_OVERLAY_H

#include <SDL3/SDL.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ClientSim;
struct OverviewCamera;

/* ------------------------------------------------------------------
 * The map surface, recorded once per frame by whichever view drew it
 * ------------------------------------------------------------------
 *
 * The event hook runs before ImGui, so it cannot ask ImGui anything about
 * the pointer. These say where the map was last frame and whether the
 * pointer was on it and not on a panel; a chord press outside that opens
 * nothing. They also tell the drawer which coordinate system a ping's world
 * position converts through — the classic view's offset/sub-position pair,
 * the overview's camera, or the 3D view's camera.
 *
 * Call exactly one of them per frame while a game is up, and
 * pingOverlayClearSurface whenever no map is on screen.
 */

/* Whether the classic view is the one that takes the pointer, and so records
 * the surface: not with the overview or the 3D view filling the window
 * (overviewInWindow), nor with the 3D view over the classic view's own play
 * field (scene3dInClassic), which records its own. The classic view drawn with
 * the 3D skin is still the classic view. */
static inline bool pingClassicTakesPointer(bool overviewInWindow,
                                           bool scene3dInClassic) {
    return !overviewInWindow && !scene3dInClassic;
}

/* The classic 15x15 view. Its rectangle comes from sdl3draw, so the caller
 * passes only whether the pointer was over it with no ImGui window on top. */
void pingOverlaySetClassicSurface(bool hoverable);

/* The map overview filling the game window. (x, y, w, h) is where its image
 * was blitted, in the same coordinates ImGui reports the mouse in; `cam` is the
 * camera it was drawn with (copied, so the caller may go on moving it) and
 * viewW/viewH the offscreen's size, which is what the camera's own
 * conversions are measured against. */
void pingOverlaySetOverviewSurface(float x, float y, float w, float h,
                                   bool hoverable,
                                   const struct OverviewCamera *cam,
                                   int viewW, int viewH);

#if defined(WINBOLO_SCENE3D)
struct Scene3dView;

/* The 3D view, filling the game window in the full screen map's place or over
 * the classic view's play field. (x, y, w, h) is where its picture was blitted, in
 * the same coordinates as above; `view` the 3D view that drew it, whose last
 * picture's camera turns a point of the picture into the square under it and
 * a square into a point of the picture. `clear` is the part of the picture
 * no HUD panel covers, as left, top, right and bottom from the picture's
 * corner: the edge markers keep inside it, as they keep off the full screen
 * map's panels. */
void pingOverlaySetScene3dSurface(float x, float y, float w, float h,
                                  bool hoverable,
                                  const struct Scene3dView *view,
                                  const float clear[4]);
#endif

/* No map on screen: the lobby, or a frame that could not draw one. A chord
 * press then opens nothing. */
void pingOverlayClearSurface(void);

/* Rasterise the six ping icons out of data/ui/ping/ onto this renderer.
 * Safe to call again on a renderer change; the previous textures are freed.
 * An icon that will not load leaves its slot empty and the drawer falls back
 * to a plain disc, so a missing file costs the marker its glyph and nothing
 * else. */
void pingOverlayInit(SDL_Renderer *renderer);

/* Free the icon textures. */
void pingOverlayShutdown(void);

/* Offer one SDL event to the pie menu, in the renderer's coordinates (see the
 * invariant above — the caller converts before offering). Returns true when
 * the menu consumed it, so the caller stops treating it as a game input — a
 * press that opens the pie must not also drive a build or a shot.
 *
 * Called from the top of the main window's event pump, before ImGui: an
 * event this takes is not offered to ImGui either, so the overview's pan
 * item never activates under a chord and never sees the release. */
bool pingOverlayHandleEvent(struct ClientSim *cs, const SDL_Event *ev);

/* Is the pie menu open right now? For the in-game input that is polled or
 * read straight off an event rather than routed through
 * pingOverlayHandleEvent — the mouse wheel's gunsight adjust — so it stays
 * out of the way while the player is choosing a ping. */
bool pingOverlayIsMenuOpen(void);

/* Draw the menu and every ping still on its clock. Call once per frame from
 * inside the ImGui frame, while a game is running. */
void pingOverlayDraw(struct ClientSim *cs);

#ifdef __cplusplus
}
#endif

#endif /* WINBOLO_PING_OVERLAY_H */
