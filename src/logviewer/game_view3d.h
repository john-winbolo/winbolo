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
 *Name:          Game View 3D
 *Filename:      game_view3d.h
 *Purpose:
 *  The Log Viewer's host for the 3D view (scene3d_view.h):
 *  the replayed world drawn as a 3D scene in place of the
 *  2D map, with a camera the viewer moves.
 *
 *  The camera has two modes. Follow keeps it on a tank: the
 *  one selected, or the one whose view is on. Free leaves
 *  it where the viewer puts it: a drag moves it over the
 *  map and a right drag turns it. In both the slide runs
 *  from a low camera behind the tank (0) to straight down
 *  with north up (1), and the zoom moves the eye nearer or
 *  further.
 *
 *  A recording has no fog: every square is drawn as live,
 *  and every tank, builder and shell the 2D map draws is in
 *  the scene.
 *
 *  This header names no type of the viewer's or the game's,
 *  so both sides include it.
 *********************************************************/

#ifndef LV_GAME_VIEW3D_H
#define LV_GAME_VIEW3D_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

struct Scene3dView;
struct Scene3dDetail;

/* Plain C with nothing drawn, so every build of the viewer can name its
 * types. */
#include "../gui/sdl3/scene3d/scene3d_freecam.h"

#define LV_VIEW3D_CAMERA_FOLLOW 0
#define LV_VIEW3D_CAMERA_FREE   1
/* The camera of a reel nobody steers: low, turning slowly round a tank, and
 * going to another after a while or when that one dies. */
#define LV_VIEW3D_CAMERA_REEL   2

#if defined(LV_SCENE3D)

/* Whether the 3D view can be drawn: the viewer's renderer is SDL's GPU one. */
bool lv_view3dAvailable(void);

/* Turns the view on or off and has the 2D map drawn afresh when it comes
 * back (logviewer.c). What the viewer's controls call. */
void lvHostSetView3d(bool on);

/* The 2D/3D switch the key, the menu and the button share: the other view
 * from the one shown, saved as the game's 3D View setting (logviewer.c). */
void lvHostSwitchView3d(void);

/* The switch. Turning it on where the view is not available does nothing. */
bool lv_view3dIsOn(void);
void lv_view3dSetOn(bool on);

/* Before the renderer goes, and whenever a log is opened or closed. */
void lv_view3dShutdown(void);
void lv_view3dReset(void);

/* Starts making the view on a thread of its own, if it is not made and can
 * be: called when a log is opened in the 3D view, so that the view's shaders
 * and pipelines are built while the log loads rather than in the frame that
 * first draws it. The view is made on such a thread whenever it is first
 * asked for. Until it is made, and until its first picture (and the first of
 * each log) has all its ground, lv_view3dFrame and lv_view3dReelFrame draw
 * nothing and the host shows its 2D map or reel. */
void lv_view3dPrepare(void);
/* On, and its first picture has been drawn: what lv_view3dFrame shows is the
 * scene rather than nothing. */
bool lv_view3dReady(void);

/* Draws the scene of the present moment over the rectangle (x, y, w, h) of
 * the window, in pixels. Takes the client mutex itself while it reads the
 * replayed world. false when nothing was drawn, and the caller draws the 2D
 * map instead. */
bool lv_view3dFrame(float x, float y, float w, float h);

/* For a host that lays the scene out itself, as the lobby's reel does: draws
 * the scene of the present moment at width x height pixels and returns the
 * picture, which stays good until the next frame is drawn. NULL when nothing
 * was drawn. */
struct SDL_Texture *lv_view3dReelFrame(int width, int height);
/* Takes the reel camera to a point of the map, in squares, and keeps it
 * there for a few seconds before it goes back to the tanks: a highlight's
 * place. */
void lv_view3dReelLookAt(float mapX, float mapY);
/* Hands the reel camera to the player: the free camera, from where the reel
 * camera is, at its slide and distance, so nothing jumps. Nothing unless the
 * reel camera is on. lv_view3dReelGiveBack puts the reel camera back, which
 * goes on from where the player left the view; it and the next shutdown put
 * back the slide the viewer had before. */
void lv_view3dReelTake(void);
void lv_view3dReelGiveBack(void);
bool lv_view3dReelTaken(void);

/* A camera a host scripts, in place of the viewer's own, and the frames of a
 * host that steps the recording itself: the game's 3D benchmark, which plays
 * a recording a fixed step a frame. The camera is on its way from one
 * subject to another, share of the way there (1 once arrived); a subject is
 * a player's tank (slot 0 or more: the camera sits behind it, and stays
 * where the tank was last seen while it is off the map) or a place in map
 * squares and a facing in radians clockwise from north. The slide and the
 * zoom are drawn as given, not held to the zoom rungs. While a host's camera
 * is set no tank is ringed, and the clouds and the base beams are on
 * whatever the viewer's settings say, which are left as they are. NULL gives
 * the camera back to the viewer. */
typedef struct LvView3dHostCam {
  int   fromSlot, toSlot;
  float fromX, fromY, fromHeading;
  float toX, toY, toHeading;
  float share;
  float slide, zoom;
} LvView3dHostCam;
void lv_view3dSetHostCamera(const LvView3dHostCam *cam);
/* After lv_view3dSetHostCamera, which takes it back to false for both: a
 * subject that is a tank sits at the tank's place but faces the camera's
 * own heading (fromHeading, toHeading) rather than the tank's, so the
 * camera moves with the tank without turning with it. */
void lv_view3dSetHostTrack(bool from, bool to);
/* After lv_view3dSetHostCamera, which takes it back to 0: how far below the
 * chase angle the camera looks, 0 to 1, 1 being the lowest a look round with
 * the camera goes (SCENE3D_CAM_LOOK_MIN_PITCH). */
void lv_view3dSetHostLow(float low);
/* Whether the view marks the mines on the ground; on unless set off. Only
 * the marks: mines going off, craters and floods are drawn either way. */
void lv_view3dSetShowMines(bool on);
/* Draws the scene of the present moment at width x height pixels with the
 * host's camera, the world in the picture moved on by step seconds from the
 * last frame (0 leaves it as it stands) and drawn at the time clock, in
 * seconds above 0 (scene3dViewSetClock), so that a host which gives the same
 * steps and times draws the same frames. Returns the picture, good until
 * the next frame, or NULL when nothing was drawn or the ground in the
 * picture is not all built yet. Nothing unless a host's camera is set. */
struct SDL_Texture *lv_view3dHostFrame(int width, int height, float step,
                                       float clock);
/* For a host that writes every frame it draws, as WbvRender's director
 * scripts do (lv_embed_3d.c). Steady: the frames go by the steps and the
 * times given and never by the clock on the wall (scene3dViewSetSteady), the
 * ground in sight is built whole in the frame that first shows it, each host
 * frame is finished on the device before lv_view3dHostFrame returns, and the
 * views made one after another while it is on keep their shaders and
 * pipelines; off
 * before the renderer goes. Samples: the samples a pixel the next view made
 * is drawn with (1, 2, 4 or 8, lowered to what the device can do), 0 for the
 * view's own; a view already made keeps its own until it is shut down.
 * HostRestart: the next host frame finds the world afresh, as after a jump,
 * with no smoke, wrecks or marks from the frames before and every followed
 * tank looked for again. Off and 0 unless set. */
void lv_view3dSetSteady(bool on);
void lv_view3dSetSamples(int samples);
void lv_view3dHostRestart(void);
/* For such a host when it is done with the 3D view, before it destroys
 * device: the view shut down, steady off, the shaders and pipelines kept on
 * device let go, the skin set with lv_view3dSetHostSkin closed and the skin
 * models kept for the next view let go. Needs no reel to be open, nor the
 * viewer's renderer to be up. */
struct SDL_GPUDevice;
void lv_view3dHostDone(struct SDL_GPUDevice *device);
/* The box of squares of the last frame's map that are not all deep sea
 * (min x, min y, max x, max y). False before the first frame of a log and
 * for a map with no land. */
bool lv_view3dLandBox(int box[4]);

/* The rectangle the last frame was drawn over, in pixels. false before the
 * first. */
bool lv_view3dRect(float *x, float *y, float *w, float *h);

/* The view itself, for its labels. NULL while the 3D view is off. */
struct Scene3dView *lv_view3dView(void);

int   lv_view3dCameraMode(void);
void  lv_view3dSetCameraMode(int mode);
float lv_view3dSlide(void);
void  lv_view3dSetSlide(float slide);
float lv_view3dZoom(void);
void  lv_view3dSetZoom(float zoom);
/* What the view spends on its looks: 0 low, 1 medium, 2 high, 3 ultra. */
int   lv_view3dQuality(void);
void  lv_view3dSetQuality(int level);
/* Values to draw with in place of the quality's (scene3d_detail.h), copied:
 * the game's lobby reel gives its Custom ones. NULL, or a level given to
 * lv_view3dSetQuality after, goes back to the quality's. The viewer's own
 * setting never gives any. */
void  lv_view3dSetDetail(const struct Scene3dDetail *detail);
/* Whether a beam of light is drawn over each base near the camera's focus
 * (scene3dViewSetBaseBeams). The game's own setting for it, which the viewer
 * reads and does not change. On unless set. */
void  lv_view3dSetBaseBeams(bool on);
/* Whether there are clouds, and whether they are also seen overhead
 * (scene3dViewSetClouds, scene3dViewSetCloudsOverhead). The game's own
 * settings, which the viewer reads and does not change. On unless set. */
void  lv_view3dSetClouds(bool on, bool overhead);
/* Whether the wind moves trees and ground cover (scene3dViewSetWind). The
 * game's own setting, which the viewer reads and does not change. On unless
 * set. */
void  lv_view3dSetWind(bool on);
/* Whether damaged tanks trail smoke, each by its armour as the recording
 * states it (scene3dViewSetPlayerDamage). Every tank may: a recording is
 * watched after the fact, and the Tank panel shows any tank's armour. On
 * unless set. */
bool  lv_view3dTankSmoke(void);
void  lv_view3dSetTankSmoke(bool on);
/* The skin the view is drawn in, its models and the colours of its world:
 * NULL for the active skin (the 2D map's, and the view's unless set), "" for
 * the built-in look, or a skin's folder or archive. Kept until set again,
 * through the view being shut down and made again. False where path does
 * not open as a skin, the skin then left as it was. */
bool  lv_view3dSetHostSkin(const char *path);

/* Moves the free camera so the ground that was under pixel (fromX, fromY) of
 * the scene is under (toX, toY): a drag. Changes to the free camera. */
void lv_view3dPan(float fromX, float fromY, float toX, float toY);
/* Turns the free camera clockwise by radians. Changes to the free camera. */
void lv_view3dTurn(float radians);
/* This frame's mouse and keys on the camera (scene3d_freecam.h), by the
 * rules the viewer and the lobby's replay share: a turning drag turns it
 * (and changes to the free camera), the wheel and the zoom keys step it
 * along the zoom rungs as in the game's 3D view, raising it past the
 * furthest and going on to the 2D map one step past straight down, the
 * tilt keys tilt it and the arrow keys drag the picture, pxScale being the
 * scene's pixels per point. What changed, as SCENE3D_FREECAM_* bits. */
unsigned lv_view3dCameraInput(const Scene3dFreeCamInput *in, float pxScale);
/* The scene's pixels per point of the host's picture of it: the window's
 * pixel density, or the framebuffer scale of the lobby's replay. 1 unless
 * set. */
void lv_view3dSetPixelScale(float pxPerPoint);

/* The change to the 2D map (scene3d_handover.h). A zoom out past the
 * furthest (lv_view3dCameraInput) turns the camera straight down over the
 * point it looks at, at the height where its squares are the size of the 2D
 * map's at the zoom it lands on, and fades into the 2D map, put at that zoom
 * with that point in the middle; a zoom in from there (draw.c's zoom stop)
 * or lv_view3dHandoverBack fades back and turns the camera back to the
 * slide and the zoom the player had, with the 2D map put back as it was.
 * The view stays on through it.
 *
 * HandoverFrame moves it on, once a frame while the view is on and before
 * it is drawn, for a picture w x h pixels whose corner is the 2D map's.
 * Then: SceneShown says whether the scene is drawn at all (not once the 2D
 * map is the whole picture), MapShare how much of the picture is the 2D
 * map (the host draws the map first and the scene over it, which
 * lv_view3dFrame fades by that), and HasInput whether the scene, and not
 * the 2D map, has the pointer and the keys. HandoverBack starts back to the
 * 3D view and says true when the change was under way: the 2D/3D key's
 * press then, and not a change of the setting. */
void  lv_view3dHandoverFrame(float w, float h);
bool  lv_view3dSceneShown(void);
float lv_view3dMapShare(void);
bool  lv_view3dHasInput(void);
bool  lv_view3dHandoverBack(void);
/* For a host that keeps the change's time itself, as WbvRender's director
 * scripts do, in place of HandoverFrame: the change put at `seconds` from
 * the 3D view (scene3dHandoverSetSeconds: 0 the 3D view, up to the turn's
 * and the fade's seconds added together for the 2D map), over a 2D map whose
 * middle is (centreX, centreY) in squares and whose squares are squarePx of the
 * picture's pixels across, for a picture viewH pixels tall. Below 0 there is
 * no change: the 3D view alone, as the view is when it is turned on. The
 * camera then turns and the picture fades as HandoverFrame has them, with
 * SceneShown and MapShare saying the same, and nothing of the 2D map's zoom
 * or place is touched. */
void  lv_view3dHostHandover(float seconds, float centreX, float centreY,
                            float squarePx, float viewH);
/* Puts the camera over a point of the map, in squares. Changes to the free
 * camera. */
void lv_view3dLookAt(float mapX, float mapY);

/* The player whose tank is drawn at pixel (px, py) of the scene, or -1. */
int lv_view3dTankAt(float px, float py);

/* Saves the scene of the present moment as a PNG, with no panel, label or
 * mark on it: the scene's own size on the window times scale (1 or 2). A
 * size the renderer cannot make is saved at 1. The size saved goes in
 * *outW and *outH. false when the view is off or the file could not be
 * written. Render thread, between frames' drawing. */
#define LV_VIEW3D_PICTURE_MAX_SCALE 2
bool lv_view3dSavePng(const char *path, int scale, int *outW, int *outH);

/* For a GIF of the 3D scene. CaptureSize is the size of the scene on the
 * window, which is the size of a frame; false while the view is off or has
 * not drawn. CaptureFrame draws the scene of the present moment, dt seconds
 * on from the last, into a texture of that size the renderer can read back,
 * and returns it: the same texture each time while the size stays. NULL when
 * it cannot. Render thread. */
struct SDL_Texture;
bool lv_view3dCaptureSize(int *w, int *h);
struct SDL_Texture *lv_view3dCaptureFrame(float dt);

/* Photo mode (logviewer.c): the scene over the whole window with every panel,
 * label and mark left off and the camera free. Turning it on turns the 3D
 * view on; turning it off puts the 3D view and the camera back as they were.
 * lvHostSavePicture asks for a PNG of the scene in the folder GIFs are saved
 * to, at scale 1 or 2; it is written at the next frame and a note on the
 * window says where. */
bool lvHostPhotoMode(void);
void lvHostSetPhotoMode(bool on);
void lvHostSavePicture(int scale);

#else

/* A build without the 3D view (the web viewer, and the lobby reel and
 * lv_embed.c in the iOS, Android and web clients): the same calls, doing
 * nothing. */
static inline bool lv_view3dAvailable(void) { return false; }
static inline void lvHostSetView3d(bool on) { (void)on; }
static inline void lvHostSwitchView3d(void) {}
static inline bool lv_view3dIsOn(void) { return false; }
static inline void lv_view3dSetOn(bool on) { (void)on; }
static inline void lv_view3dShutdown(void) {}
static inline void lv_view3dReset(void) {}
static inline void lv_view3dPrepare(void) {}
static inline bool lv_view3dReady(void) { return false; }
static inline bool lv_view3dFrame(float x, float y, float w, float h) {
  (void)x; (void)y; (void)w; (void)h;
  return false;
}
static inline struct SDL_Texture *lv_view3dReelFrame(int width, int height) {
  (void)width; (void)height;
  return 0;
}
static inline void lv_view3dReelLookAt(float mapX, float mapY) {
  (void)mapX; (void)mapY;
}
static inline void lv_view3dReelTake(void) {}
static inline void lv_view3dReelGiveBack(void) {}
static inline bool lv_view3dReelTaken(void) { return false; }
typedef struct LvView3dHostCam {
  int   fromSlot, toSlot;
  float fromX, fromY, fromHeading;
  float toX, toY, toHeading;
  float share;
  float slide, zoom;
} LvView3dHostCam;
static inline void lv_view3dSetHostCamera(const LvView3dHostCam *cam) {
  (void)cam;
}
static inline void lv_view3dSetHostTrack(bool from, bool to) {
  (void)from; (void)to;
}
static inline void lv_view3dSetHostLow(float low) { (void)low; }
static inline void lv_view3dSetShowMines(bool on) { (void)on; }
static inline struct SDL_Texture *lv_view3dHostFrame(int width, int height,
                                                     float step, float clock) {
  (void)width; (void)height; (void)step; (void)clock;
  return 0;
}
static inline void lv_view3dSetSteady(bool on) { (void)on; }
static inline void lv_view3dSetSamples(int samples) { (void)samples; }
static inline void lv_view3dHostRestart(void) {}
struct SDL_GPUDevice;
static inline void lv_view3dHostDone(struct SDL_GPUDevice *device) { (void)device; }
static inline bool lv_view3dLandBox(int box[4]) {
  (void)box;
  return false;
}
static inline bool lv_view3dRect(float *x, float *y, float *w, float *h) {
  (void)x; (void)y; (void)w; (void)h;
  return false;
}
static inline struct Scene3dView *lv_view3dView(void) { return 0; }
static inline int   lv_view3dCameraMode(void) { return LV_VIEW3D_CAMERA_FOLLOW; }
static inline void  lv_view3dSetCameraMode(int mode) { (void)mode; }
static inline float lv_view3dSlide(void) { return 0.0f; }
static inline void  lv_view3dSetSlide(float slide) { (void)slide; }
static inline float lv_view3dZoom(void) { return 1.0f; }
static inline void  lv_view3dSetZoom(float zoom) { (void)zoom; }
static inline int   lv_view3dQuality(void) { return 1; }
static inline void  lv_view3dSetQuality(int level) { (void)level; }
static inline void  lv_view3dSetDetail(const struct Scene3dDetail *detail) {
  (void)detail;
}
static inline void  lv_view3dSetBaseBeams(bool on) { (void)on; }
static inline void  lv_view3dSetClouds(bool on, bool overhead) {
  (void)on; (void)overhead;
}
static inline void  lv_view3dSetWind(bool on) { (void)on; }
static inline bool  lv_view3dTankSmoke(void) { return false; }
static inline void  lv_view3dSetTankSmoke(bool on) { (void)on; }
static inline bool  lv_view3dSetHostSkin(const char *path) {
  (void)path;
  return false;
}
static inline void lv_view3dPan(float fromX, float fromY, float toX, float toY) {
  (void)fromX; (void)fromY; (void)toX; (void)toY;
}
static inline void lv_view3dTurn(float radians) { (void)radians; }
static inline unsigned lv_view3dCameraInput(const Scene3dFreeCamInput *in,
                                            float pxScale) {
  (void)in;
  (void)pxScale;
  return 0;
}
static inline void  lv_view3dSetPixelScale(float pxPerPoint) { (void)pxPerPoint; }
static inline void  lv_view3dHandoverFrame(float w, float h) { (void)w; (void)h; }
static inline bool  lv_view3dSceneShown(void) { return false; }
static inline float lv_view3dMapShare(void) { return 0.0f; }
static inline bool  lv_view3dHasInput(void) { return false; }
static inline bool  lv_view3dHandoverBack(void) { return false; }
static inline void  lv_view3dHostHandover(float seconds, float centreX, float centreY,
                                          float squarePx, float viewH) {
  (void)seconds; (void)centreX; (void)centreY; (void)squarePx; (void)viewH;
}
static inline void lv_view3dLookAt(float mapX, float mapY) { (void)mapX; (void)mapY; }
static inline int lv_view3dTankAt(float px, float py) {
  (void)px; (void)py;
  return -1;
}
static inline bool lv_view3dSavePng(const char *path, int scale, int *outW,
                                    int *outH) {
  (void)path; (void)scale; (void)outW; (void)outH;
  return false;
}
static inline bool lv_view3dCaptureSize(int *w, int *h) {
  (void)w; (void)h;
  return false;
}
static inline struct SDL_Texture *lv_view3dCaptureFrame(float dt) {
  (void)dt;
  return 0;
}
static inline bool lvHostPhotoMode(void) { return false; }
static inline void lvHostSetPhotoMode(bool on) { (void)on; }
static inline void lvHostSavePicture(int scale) { (void)scale; }

#endif /* LV_SCENE3D */

#ifdef __cplusplus
}
#endif

#endif /* LV_GAME_VIEW3D_H */
