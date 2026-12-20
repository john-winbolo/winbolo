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
 *Name:          Scene3D View
 *Filename:      scene3d_view.h
 *Purpose:
 *  The whole 3D view as one object. It owns the drawer, the
 *  tile atlas texture, the 256 ground chunk meshes and the
 *  record of which need rebuilding, the table of built
 *  models and the camera. A host gives it an overview
 *  snapshot each frame and draws the texture it returns.
 *
 *  Nothing here reads the game client's globals: the tile
 *  sheet, the snapshot and the camera's focus all come in
 *  through calls, so the game and the Log Viewer host it
 *  the same way.
 *
 *  One frame for a host:
 *    fill the snapshot (under the client mutex, in the game)
 *    tex = scene3dViewRender(view, snap, false, w, h, dt);
 *    SDL_RenderTexture(renderer, tex, NULL, &dest);
 *    draw scene3dViewLabels() as text at their positions
 *
 *  Every call belongs on the thread that owns the renderer,
 *  but for scene3dViewCreate, which a host may call on a
 *  thread of its own.
 *
 *  What the views in a process share: one set of the
 *  drawer's shaders and pipelines for each GPU device
 *  (scene3dGpuCreate), one Scene3dSkin for each skin
 *  (scene3dViewSetSkinModels), and for each skin, look and
 *  device one table of uploaded models and the textures of
 *  the skin's images. Each view holds what it uses and the
 *  last to let go of a thing destroys it, so a second view
 *  is quick to make and costs little more memory than its
 *  own ground and pictures.
 *********************************************************/

#ifndef SCENE3D_VIEW_H
#define SCENE3D_VIEW_H

#include <stdbool.h>
#include <stdint.h>

#include "scene3d_camera.h"
#include "scene3d_detail.h"
#include "scene3d_world_clock.h"

#ifdef __cplusplus
extern "C" {
#endif

struct SDL_GPUDevice;
struct SDL_Renderer;
struct SDL_Texture;
struct OverviewSnapshot;
struct Scene3dSkinProvider;
struct Scene3dLook;

typedef struct Scene3dView Scene3dView;

#define SCENE3D_VIEW_LABEL_TEXT 40

#define SCENE3D_LABEL_TANK 0 /* a player's name above a tank */
#define SCENE3D_LABEL_PILL 1 /* a pillbox's number */
#define SCENE3D_LABEL_BASE 2 /* a base's number */

/* Text for the host to draw over the picture, centred on (x, y), which are
 * pixels from the top left of the texture scene3dViewRender returned. The
 * view has laid the labels out so that none lies on another or on a tank,
 * pillbox or base. (ownerX, ownerY) is the label's own place over what it
 * names; one that was moved from there to make room has moved set, and the
 * host draws a thin line from (lineX0, lineY0) at its owner to (lineX1,
 * lineY1) at the label's edge. */
typedef struct Scene3dViewLabel {
  float   x, y;
  float   ownerX, ownerY;
  bool    moved;
  float   lineX0, lineY0, lineX1, lineY1;
  uint8_t kind;    /* SCENE3D_LABEL_* */
  uint8_t playerNum; /* for a tank's name, the slot of the player it names */
  uint8_t rgba[4];
  char    text[SCENE3D_VIEW_LABEL_TEXT];
} Scene3dViewLabel;

/* A tank in the last picture, for a host that draws its own marks over it,
 * such as an armour bar. (x, y) is the point over the tank a name is centred
 * on, in pixels from the picture's top left; it is meaningful only while
 * inFront is set, and inView says it also lies inside the picture. inReach
 * says the camera is near enough for the tank's name (scene3dLabelInReach),
 * so marks over the tank go by it. */
typedef struct Scene3dViewTank {
  float   mapX, mapY;  /* the tank's centre, in map squares */
  float   x, y;
  bool    inFront;
  bool    inView;
  bool    inReach;
  uint8_t relation;    /* SCENE3D_VIEW_TANK_* */
  uint8_t playerNum;
  uint8_t rgba[4];
  char    name[SCENE3D_VIEW_LABEL_TEXT];
} Scene3dViewTank;

#define SCENE3D_VIEW_TANK_OTHER 0
#define SCENE3D_VIEW_TANK_SELF  1
#define SCENE3D_VIEW_TANK_ALLY  2
#define SCENE3D_VIEW_TANK_ENEMY 3

/* device is the GPU device behind renderer (SDL_GetGPURendererDevice); the
 * caller keeps both alive until scene3dViewDestroy. NULL when either is NULL
 * or the drawer cannot be made on this device. */
Scene3dView *scene3dViewCreate(struct SDL_GPUDevice *device,
                               struct SDL_Renderer *renderer);
/* The same with its drawer made for `samples` samples a pixel (1, 2, 4 or
 * 8, lowered to what the device can do), where scene3dViewCreate asks for
 * 4. The count is fixed for the view's life: a host that wants another
 * makes the view again. */
Scene3dView *scene3dViewCreateSamples(struct SDL_GPUDevice *device,
                                      struct SDL_Renderer *renderer,
                                      int samples);
/* The samples the view's drawer was asked for when it was made, and the
 * samples it draws with, which may be fewer where the graphics card cannot
 * draw that many. */
int scene3dViewSamplesAsked(const Scene3dView *v);
int scene3dViewSamples(const Scene3dView *v);
void scene3dViewDestroy(Scene3dView *v);
/* Whether the view's GPU device has been lost (scene3dGpuLost): it draws
 * nothing more, every render returning NULL at once, and the host lets go of
 * it as of a view that could not be made. */
bool scene3dViewLost(const Scene3dView *v);

/* For a host that gets a first view ready over several frames behind a
 * loading screen. DeviceReady: the device's pipelines for a view of
 * `samples` samples a pixel are made, so scene3dViewCreateSamples does not
 * make them; each sample count has pipelines of its own. MakingBegin starts
 * making them a few at a time (scene3dGpuMaking* in scene3d_gpu.h), NULL
 * where they are made already. DefaultSamples is the count
 * scene3dViewCreate asks for. SkinFiles is how many files the view's skin may give, and
 * WarmSkinFile reads one ahead of its first use (scene3dSkinWarmFile), into
 * the skin every view of it shares. PrepareImages reads the skin's ground,
 * sky and piece images now rather than before the next chunk is built.
 * ChunkBuilds counts the chunks built since the view was made. */
struct Scene3dGpuMaking;
bool scene3dViewDeviceReady(struct SDL_GPUDevice *device, int samples);
/* Whether those are being made now, on any thread: a view made meanwhile
 * waits for them, so a caller that must not wait asks this first. */
bool scene3dViewDeviceBuilding(struct SDL_GPUDevice *device, int samples);
struct Scene3dGpuMaking *scene3dViewMakingBegin(struct SDL_GPUDevice *device,
                                                int samples);
int scene3dViewDefaultSamples(void);
/* Starts making a view with scene3dViewCreateSamples on a thread of its own
 * (scene3d_maker.h, which names the thread `name`): taken with
 * scene3dMakerTake once scene3dMakerDone, the result a Scene3dView or NULL;
 * one given up is destroyed once it is made. NULL, with nothing started,
 * while too many given-up makers are still running. device and renderer
 * must stay alive until it is taken or scene3dMakerWaitAll has run. */
struct Scene3dMaker;
struct Scene3dMaker *scene3dViewMakerStart(struct SDL_GPUDevice *device,
                                           struct SDL_Renderer *renderer,
                                           int samples, const char *name);
int scene3dViewSkinFiles(const Scene3dView *v);
void scene3dViewWarmSkinFile(Scene3dView *v, int index);
void scene3dViewPrepareImages(Scene3dView *v);
unsigned scene3dViewChunkBuilds(const Scene3dView *v);
/* What a view made again in place of another carries on from it, so that the
 * picture goes on where it was: the camera (where it is, which way it faces,
 * how far up and out it is, and a look round), the world's time and whether
 * it stands still (scene3d_world_clock.h), and the clock the entity builder
 * keeps the life about the water by. Read with scene3dViewKeep from the old
 * view before it is destroyed and given to the new one with
 * scene3dViewCarryOn before its first render. What the old view had built,
 * and the effects under way in it, are not carried. */
typedef struct Scene3dViewKept {
  bool              have;   /* read from a view */
  Scene3dCamera     camera;
  bool              haveLast;
  float             lastX, lastZ, lastHeading;
  float             zoom;
  float             topDown, topDownX, topDownZ, topDownDistance;
  bool              topDownLooks;
  Scene3dWorldClock world;
  bool              paused;
  float             clock;
  float             entityClock;
} Scene3dViewKept;

void scene3dViewKeep(const Scene3dView *v, Scene3dViewKept *out);
void scene3dViewCarryOn(Scene3dView *v, const Scene3dViewKept *kept);

/* The tile sheet the ground is textured from: width * height * 4 bytes of
 * R, G, B, A, top row first. posX / posY give each tilenum index's top left
 * corner in the sheet at 1x, and scale is how many sheet pixels there are to
 * one of those (the sheet's tile is 16 * scale pixels). Copies what it needs.
 * May be called again when the skin or the scale changes; every chunk is
 * then rebuilt. Until the first call the ground is drawn in flat colours. */
bool scene3dViewSetTileSheet(Scene3dView *v, const uint8_t *rgba, int width,
                             int height, const int posX[256],
                             const int posY[256], int scale);

/* Where the models come from (scene3d_skin.h): a skin's files through the
 * provider, each model falling back to the built-in one; or NULL (or a NULL
 * fetch) for the built-in models alone, which a new view has. Every model and
 * chunk is then built again, so a host calls it again when its skin changes.
 * The skin's images for painted ground (Ground images in scene3d_skin.h)
 * come through the same provider: they are read and handed to the drawer
 * before the next frame or picture of a square is drawn.
 *
 * share names the skin (scene3d_skin_share.h): every view in the process
 * given the same share reads the skin's files through one Scene3dSkin, made
 * with the provider the first of them gave, and every view on the same GPU
 * device in the same look draws the same uploaded models and textures. Views
 * given the same share must be given the same skin and the same look. 0 is
 * a skin of this view's own. The provider is copied, and its ctx handed over
 * where it says how (Scene3dSkinProvider.drop): kept by the skin it makes, or
 * dropped at once where the skin is already there. A ctx with no drop the
 * caller keeps alive for as long as any view holds the skin. */
void scene3dViewSetSkinModels(Scene3dView *v,
                              const struct Scene3dSkinProvider *provider,
                              uint64_t share);

/* Reads the skin's images for painted ground, its building pieces and the
 * marks in the sky now, where the skin has changed since they were last
 * read, and hands them to the drawer, as the next render would: for a host
 * that makes a view on a thread of its own and has it ready to draw before
 * the window shows it, so the window does not wait on the images. Called on
 * that thread only while no other thread uses the view, and only where the
 * view's skin is one no other view holds (scene3dSkinShareHoldBrief). */
void scene3dViewReadSkinImages(Scene3dView *v);

/* While keep is set, what the views made on device share that takes long to
 * make (the drawer's shaders and pipelines, scene3dGpuKeepShared) stays made
 * after the last view on it is destroyed, so that the next view made there
 * is quick. A host that owns the device and makes views on it now and then
 * sets it, and clears it before it destroys the device. */
void scene3dViewKeepDevice(struct SDL_GPUDevice *device, bool keep);

/* The colours of the world (scene3d_look.h): the sky, the light, the haze,
 * the water and the ground. Copied. NULL, or a look that gives nothing, is
 * the built-in colours, which a new view has. When the ground's colours are
 * not what they were, every chunk is built again; the rest, how often the
 * ground's images repeat among it, comes in with the next frame. A host
 * calls it again when its skin changes. */
void scene3dViewSetLook(Scene3dView *v, const struct Scene3dLook *look);

/* Forgets the ground it has built, for a new map or a new game. */
void scene3dViewReset(Scene3dView *v);

/* 0 is the chase camera and 1 is top-down with north up. Held to 0..1. */
void  scene3dViewSetSlide(Scene3dView *v, float slide);
float scene3dViewSlide(const Scene3dView *v);

/* A look round with the camera (scene3dCameraLookHold in scene3d_camera.h):
 * while held, LookBy turns it about what it follows, yaw radians to the right
 * and pitch radians further above; let go, it goes back by itself. */
void scene3dViewLookHold(Scene3dView *v, bool held);
void scene3dViewLookBy(Scene3dView *v, float yaw, float pitch);
bool scene3dViewLookHeld(const Scene3dView *v);

/* While keep is set a look let go stays where it was left, and cleared it
 * goes back (scene3dCameraLookKeep). Off unless set. */
void scene3dViewLookKeep(Scene3dView *v, bool keep);
/* A look let go stays where it was left, on the tank too
 * (scene3dCameraLookStay). Off unless set. */
void scene3dViewLookStay(Scene3dView *v, bool stay);

/* While off is set the camera has been moved off the tank: the focus given
 * (scene3dViewSetFocus) is the point it looks at and the heading its facing,
 * at every slide (scene3dCameraSetOffTank). Off unless set. */
void scene3dViewSetOffTank(Scene3dView *v, bool off);

/* Holds the field of view at fov radians at every slide, or 0 for the rig's
 * own (scene3dCameraHoldFov). 0 unless set. */
void scene3dViewHoldFov(Scene3dView *v, float fov);

/* Where the camera sits when the snapshot has no living local tank and no
 * item view to follow: map squares, and a heading in radians clockwise from
 * north. A host with no local player (the Log Viewer) calls this every frame
 * with the tank it is following. Cleared by scene3dViewClearFocus. */
void scene3dViewSetFocus(Scene3dView *v, float mapX, float mapY,
                         float heading);
void scene3dViewClearFocus(Scene3dView *v);

/* With first set, the focus comes before the snapshot's own tank and item
 * view too: a host that moves the camera itself, as the Log Viewer does. */
void scene3dViewSetFocusFirst(Scene3dView *v, bool first);

/* How many milliseconds into a frame it may go on building ground that has
 * nothing built yet, which is otherwise built in the frame that first draws
 * it, however much of it there is: past that, the rest of it is left out of
 * the picture and built in the frames after, at least one chunk a frame.
 * With a limit, such ground is also handed to the ground builder's threads
 * while they have room, and what they finish is uploaded for as long as the
 * limit allows. 0, the default, is no limit. For a host that does not show
 * a picture until its ground is all there (a map preview). */
void scene3dViewSetBuildBudget(Scene3dView *v, float ms);
/* With on set, nothing a frame shows depends on how long frames take or
 * when they come by the clock on the wall: each frame takes in every chunk
 * the ground builder's threads were given in the frame before, waiting for
 * them if it must; the models made ahead and the ground under substitute
 * squares are built in full rather than for as long as a frame allows; and
 * a long wait between frames is not taken for a pause. With no build budget
 * as well (scene3dViewSetBuildBudget), the same steps, clock and lists give
 * the same pictures: for a host that writes every frame of a film. Off
 * unless set. */
void scene3dViewSetSteady(Scene3dView *v, bool on);
/* How many threads the ground builder builds on from now on: more than the
 * view was made with, for a host that wants a lot of ground at once and has
 * cores to spare (scene3dGroundBuilderSetThreads), or 0 for the number it
 * was made with. */
void scene3dViewSetBuildThreads(Scene3dView *v, int threads);
/* How many threads the ground builder builds on now. */
int scene3dViewBuildThreads(const Scene3dView *v);
/* How many chunks in reach the last frame left to a later one by that
 * budget, or still being built on the builder's threads: 0 once the ground
 * in the picture is all built. */
int scene3dViewChunksWaiting(const Scene3dView *v);
/* What the view has done towards its ground and models since it was made,
 * counted for timing log lines and changing nothing: the chunks it built on
 * the drawing thread and the time that took, upload included; the chunks it
 * took from the ground builder's threads and the time their uploads took;
 * and how many models the table it shares holds. */
typedef struct Scene3dViewBuildCounts {
  unsigned builtHere;
  uint64_t builtHereNs;
  unsigned takenFromThreads;
  uint64_t takenNs;
  int      models;
} Scene3dViewBuildCounts;
void scene3dViewBuildCounts(const Scene3dView *v, Scene3dViewBuildCounts *out);

/* How far the eye stands from what it looks at, as a multiple of the rig's
 * own distance at the present slide: below 1 is nearer, above 1 further and
 * showing more of the map. 1 unless set. Held to the two limits; the
 * furthest is far enough for a map preview to show a whole map from part of
 * the way up the slide, and the two together let a map preview keep its eye
 * where it is as it tilts from low behind to straight down. */
#define SCENE3D_VIEW_ZOOM_MIN 0.15f
#define SCENE3D_VIEW_ZOOM_MAX 64.0f
void  scene3dViewSetZoom(Scene3dView *v, float zoom);
float scene3dViewZoom(const Scene3dView *v);

/* A pan of the following camera: it is moved along the ground by `across`
 * squares to its right and `ahead` squares the way it faces, whichever way
 * that is this frame, so the spot panned to stays where it is in the
 * picture as the camera turns with the tank. With north up that is east
 * and north. Not in an item view, nor over a window, which place the camera
 * themselves. 0, 0 for none. */
void scene3dViewSetPan(Scene3dView *v, float across, float ahead);
/* How far the following camera is raised over its rig, in squares, eye and
 * target together; 0 for none. Not in an item view. The eye is kept above
 * the ground whatever this says. */
void scene3dViewSetPanUp(Scene3dView *v, float up);

/* Takes the camera `share` of the way (0..1) from where the slide and the
 * zoom put it to looking straight down with north up at the point (mapX,
 * mapY), in map squares, from `distance` squares above the ground there
 * (scene3dCameraTowardsTopDown): the picture a 2D map of the same ground
 * would show, square for square, once share is 1. The blur at the top and
 * bottom of the picture and the clouds under the eye go as it turns. 0, as
 * a view starts, leaves the camera as the slide and the zoom put it. Kept
 * until it is given again. */
void scene3dViewSetTopDown(Scene3dView *v, float share, float mapX, float mapY,
                           float distance);

/* The camera for a frame of the change to a host's 2D view and back
 * (scene3d_handover.h): turned show->turn of the way to straight down over
 * the 2D view's middle, from the height at which its squares are the 2D
 * view's size (scene3dViewSetTopDown), or left to the slide and the zoom
 * when the change is not on the picture. */
struct Scene3dHandoverShow;
struct Scene3dHandoverMap;
void scene3dViewHandover(Scene3dView *v, const struct Scene3dHandoverShow *show,
                         const struct Scene3dHandoverMap *map);

/* The camera for the straight down key: share of the way (0..1) to looking
 * straight down with north up over map's middle, from the height at which
 * its squares are map's size in a picture viewH pixels tall
 * (scene3dViewSetTopDown), the picture a 2D view of the same ground shows.
 * A look round held, or on its way back, turns the camera from there
 * (scene3dCameraLookFromTopDown). A share of 0, or no map, leaves the camera
 * to the slide and the zoom. */
void scene3dViewStraightDown(Scene3dView *v, float share,
                             const struct Scene3dHandoverMap *map, float viewH);

/* The cross-fade of the change: draws `over` on the renderer's target over
 * dest, `share` (0..1) of the way from what is there to it, by the share
 * alone. Neither picture's own alpha is read: what is there is darkened by a
 * rect of the share's alpha and `over` added on top, its colours scaled by
 * the share. A renderer that cannot add like that blends by over's alpha.
 * Leaves the texture's and the renderer's blend modes as they were drawn
 * with before (none for the texture). */
struct SDL_FRect;
void scene3dViewCrossFade(struct SDL_Renderer *renderer,
                          struct SDL_Texture *over,
                          const struct SDL_FRect *dest, float share);

/* Whether little clouds drift between the eye and the ground when the
 * camera is slid far enough towards straight down to stand above them
 * (scene3dCameraClouds in scene3d_camera.h). On unless set; a view a
 * map is edited in turns them off. Low quality has none either way. Off,
 * there are none overhead either and the sky is drawn with its own. */
void scene3dViewSetClouds(Scene3dView *v, bool on);

/* Whether, with clouds on, the same clouds are seen overhead when the eye
 * is below their sheet (scene3dCameraCloudsOverhead), in place of the
 * sky's own. On unless set; off, they are seen from above only. */
void scene3dViewSetCloudsOverhead(Scene3dView *v, bool on);

/* The time the next frames are drawn at, in seconds: what moves the water's
 * waves, the clouds and the trees' sway (Scene3dGpuFrame.time). A host that
 * wants the same motion on every run gives its own clock each frame; 0, as
 * a view starts, is the drawer's own clock. Kept until it is given again. */
void scene3dViewSetClock(Scene3dView *v, float seconds);

/* Whether the game the view shows is paused. While it is, nothing in the
 * picture of the world moves (scene3d_world_clock.h): the water, the trees,
 * the clouds, the explosions part way through, the smoke, the birds, the
 * flags and the rest stand as they are, and carry on from there when it is
 * set false. The camera, its turns and zoom, and the labels stay live. Off
 * unless set; a host that draws no paused game never sets it. A host with
 * its own clock (scene3dViewSetClock) holds that still itself. */
void scene3dViewSetPaused(Scene3dView *v, bool paused);

/* The seconds the next render moves the world on by, in place of its dt:
 * the pace of a replay, which may be paused, stepped or played at another
 * rate. 0 or less stands the world still for that render. Given for one
 * render only; a render with none given moves it on by its dt. */
void scene3dViewSetWorldStep(Scene3dView *v, float seconds);

/* Whether birds fly up out of a forest when a shell bursts in it, a tree is
 * felled or a tank drives in, all in sight, with ambient life on. On unless
 * set; a view a map is edited in turns them off. */
void scene3dViewSetBirds(Scene3dView *v, bool on);

/* Whether the wind moves trees and ground cover: the player's wind setting.
 * On unless set; off, they stand still. Flags fly either way. */
void scene3dViewSetWind(Scene3dView *v, bool on);

/* Whether each tank's hull keeps to the way it travels while its turret
 * and gun turn to where it aims (scene3dEntitiesSetHullFollowsIn), for a
 * tank whose model has a turret. Off unless set. */
void scene3dViewSetHullFollows(Scene3dView *v, bool on);

/* Whether a damaged tank gives off smoke and fire. On unless set; off, the
 * damage it is given still shows the tank being hit. */
void scene3dViewSetHurtSmoke(Scene3dView *v, bool on);

/* The colour each player's tank is drawn in, by player number, in place of
 * the self, ally and enemy colours: a recording's team colours. count is how
 * many entries rgba holds; players past it are grey. NULL goes back to the
 * three colours. */
void scene3dViewSetPlayerColours(Scene3dView *v, const uint8_t (*rgba)[4],
                                 int count);

/* The picture player playerNum's tank flies on a flag on its aerial in
 * place of its pennant: SCENE3D_TANK_PICTURE_W by _H pixels of R, G, B, A,
 * top row first (scene3dTankPictureCompose in scene3d_models.h makes one),
 * which the view copies to the GPU at once and keeps until it is given
 * again. NULL, which is how every player starts, takes it away, and the tank
 * has its pennant in its colour again. The flag is drawn wherever the tank
 * is, in every look and at every quality, with its aerial
 * (scene3dEntityAerialFlag in scene3d_entities.h). A host gives each player
 * the picture it knows them by: their country's flag, or the bot chip for a
 * bot, and none for a player whose country it does not know. False where the
 * picture could not be put on the GPU, which leaves the pennant. */
bool scene3dViewSetTankPicture(Scene3dView *v, int playerNum,
                               const uint8_t *rgba);

/* How damaged each player's tank is, by player number: damage[i] for player
 * i, 0 for a tank with all its armour up to 1 for one with none left, or
 * SCENE3D_DAMAGE_UNKNOWN (scene3d_entities.h). count is how many entries
 * damage holds; players past it are unknown, and NULL makes every one
 * unknown, which is how the view starts. A tank known to be damaged
 * SCENE3D_SMOKE_FROM or more trails smoke, more and darker the worse it is,
 * at medium quality and up (scene3dEntitiesSetDamage). Kept until it is
 * given again. A host gives only what its viewer may know: the game, its
 * player's own tank and no other. */
void scene3dViewSetPlayerDamage(Scene3dView *v, const float *damage,
                                int count);

/* The colours of the pillboxes and bases, for a host that draws them in
 * their owner's team colour: the one on square (squares[i][0],
 * squares[i][1]) in rgba[i], for count of them. Its model on the ground and
 * its base's beam are drawn in it in place of the colour its tile says
 * (green for the player's side, red for an enemy's, yellow for a base
 * nobody holds), and a chunk whose colours change is built again. NULL
 * lists or a count of 0, which is how the view starts, colour every one by
 * its tile. The host gives them again whenever they change; a square left
 * out goes back to its tile's colour. */
void scene3dViewSetItemColours(Scene3dView *v, const uint8_t (*squares)[2],
                               const uint8_t (*rgba)[4], int count);

/* The bases someone holds that are dead (the cross in the base status), by
 * square, count of them. At high and ultra quality each one's flag is drawn
 * at the foot of its pole, still in the base's colour, until it comes back:
 * at ultra it comes down and goes back up, at high it is simply down. A skin
 * whose [Scene3d] says BaseFlagDeadLowered=Off leaves them up. A base nobody
 * holds is left out by the host. NULL or a count of 0, which is how the view
 * starts, is none; the host gives them again whenever they change. */
void scene3dViewSetDeadBases(Scene3dView *v, const uint8_t (*squares)[2],
                             int count);

/* The ground's style: painted, which is how it starts, or with each square
 * wearing its classic tile from the tile sheet. Every chunk is rebuilt on a
 * change. */
void scene3dViewSetGroundTiles(Scene3dView *v, bool tiles);
bool scene3dViewGroundTiles(const Scene3dView *v);

/* Which tank the ring on the ground marks. SCENE3D_VIEW_MARK_SELF, which is
 * how the view starts, is the player's own; a host with no player of its own
 * names the one its viewer has picked, or SCENE3D_VIEW_MARK_NONE. */
#define SCENE3D_VIEW_MARK_SELF (-2)
#define SCENE3D_VIEW_MARK_NONE (-1)
void scene3dViewSetMarkedPlayer(Scene3dView *v, int playerNum);

/* Whether a thin beam of light rises over each base near what the camera
 * follows, coloured by owner as the base is, so a base behind walls can be
 * found. The beams fade out towards the edge of their range and as the
 * camera goes up towards straight above (scene3dBeamStrength in
 * scene3d_models.h). Off unless set. */
void scene3dViewSetBaseBeams(Scene3dView *v, bool on);
/* Whether those beams are a whole map's: over every base however far off it
 * is, wide and tall enough to be seen from where a whole map is in the
 * picture, and fading only near straight down (scene3dBeamMapStrength,
 * scene3dBeamMapScale). For a map preview. Off unless set. */
void scene3dViewSetBaseBeamsMap(Scene3dView *v, bool on);

/* Whether a faint line is drawn along the edges of the map's squares, on the
 * ground, to judge distance by. Off until it is set. */
void scene3dViewSetGrid(Scene3dView *v, bool on);
/* Whether the grid is drawn with the view's skin where the player's own
 * setting is `setting`: the skin's Grid On or Off where it gives one
 * (scene3dLookGrid), the setting where not. */
bool scene3dViewSkinGrid(const Scene3dView *v, bool setting);

/* Keeps the picture to a window of squares (scene3d_window.h), or to none
 * with NULL or a window that is off, which is how a view starts: nothing of
 * any square outside it shows, is labelled, listed or picked, and nothing
 * further than two squares from it is built; every pixel whose line of sight
 * meets level ground outside it is `colour` (0..1, kept from
 * the last call that gave one), and the camera looks straight down on it
 * with north up, the window filling the shorter side of the picture and its
 * middle the picture's, whatever the slide, zoom, look round, turn to the map
 * or camera settings are; a square is picked where the pixel meets level
 * ground. */
struct Scene3dWindow;
void scene3dViewSetWindow(Scene3dView *v, const struct Scene3dWindow *window,
                          const float colour[3]);
/* Whether the point (mapX, mapY), in map squares, is in the window the
 * picture is kept to: true for every point with none. */
bool scene3dViewWindowHas(const Scene3dView *v, float mapX, float mapY);

/* How strong the grid's lines are: 1, as a view starts, is the game's faint
 * line, and a larger number is darker and stays in sight further from the
 * camera, for a view a map is edited in. */
void scene3dViewSetGridStrength(Scene3dView *v, float strength);

/* How ground out of sight and the focus blur are drawn. A view starts with
 * the built-in look: dim 1, blur 0, no line, SCENE3D_FOCUS_BUILT_IN at a
 * strength of 1.
 *   sightDim       how much ground out of sight is dimmed, greyed and
 *                  cooled, 0 (drawn as in sight) to 1 (in full). Every
 *                  quality.
 *   sightBlur      how much it is blurred, 0 for none, 1 a little out of
 *                  focus, up to 2. Medium quality and up.
 *   sightLine      a thin line round what is in sight. Medium and up.
 *   focusBlur      SCENE3D_FOCUS_* (scene3d_gpu.h), and focusStrength how
 *                  strong, 0 for none to 2, 1 its own. Medium quality and
 *                  up; the blurs by distance are ultra's alone, and at medium
 *                  and high the one at the top and bottom is drawn for them.
 * The view's other hosts show everything in sight and leave these alone. */
typedef struct Scene3dViewBlurs {
  float    sightDim;
  float    sightBlur;
  bool     sightLine;
  uint32_t focusBlur;
  float    focusStrength;
} Scene3dViewBlurs;
void scene3dViewSetBlurs(Scene3dView *v, const Scene3dViewBlurs *blurs);

/* Puts the blurs into a frame scene3dViewFrameBase began: what the view does
 * with its own, for a still drawn the way the game draws. */
struct Scene3dGpuFrame;
void scene3dViewBlursFrame(const Scene3dViewBlurs *blurs,
                           struct Scene3dGpuFrame *frame);

/* What every frame of a view starts from, for a camera rig at a zoom and a
 * quality (SCENE3D_QUALITY_*): the frame cleared, the camera's matrix and
 * eye, the view's light, sky and haze, its shadows and its sharp picture at
 * the rig's own distance. The rest of a view's frame (grid, marks, a skin's
 * colours, clouds) goes on top. For a still drawn the way the game draws. */
struct Scene3dGpuFrame;
void scene3dViewFrameBase(struct Scene3dGpuFrame *frame,
                          const Scene3dCamera *cam, float zoom,
                          uint32_t quality);


/* The colour the player's own tank is drawn in when the host gives no
 * colours for the players, as R, G, B, A. */
const uint8_t *scene3dViewOwnColour(void);
/* The colour this view draws the player's own tank in, in place of that
 * one, when the host gives no colours for the players: R, G, B, A, copied.
 * NULL goes back to it, which is how a view starts. */
void scene3dViewSetOwnColour(Scene3dView *v, const uint8_t rgba[4]);

/* The host has changed the squares from (x0, y0) to (x1, y1), corners
 * included, in the map memory or the heights it draws from. The chunks that
 * read those squares are built again, nearest what the camera looks at
 * first, and the rest of the ground is kept. A host that changes heights
 * and says nothing has every chunk built again at the next sync, which is
 * right for a new map and slow for a few squares: one that calls this for
 * every square whose height it changes, before the next render, keeps that
 * from happening. Changed tiles are found with or without it. */
void scene3dViewSquaresChanged(Scene3dView *v, int x0, int y0, int x1,
                               int y1);

/* Squares outlined on the ground, each by a thin line just inside its edges
 * that follows the ground's height and lies on the roof of a building, as
 * the hover square's marker does: a host's brush, say, showing every square
 * it will touch. squares holds count pairs of bytes, map x and then y. Copies them, at
 * most SCENE3D_VIEW_OUTLINED_MAX; none unless set, and a count of 0 clears
 * them. Apart from the hover square, which is drawn as well. */
#define SCENE3D_VIEW_OUTLINED_MAX 1024
void scene3dViewSetOutlinedSquares(Scene3dView *v, const uint8_t *squares,
                                   int count);

/* Marks on squares, shown on whatever is drawn there (the ground, the roof
 * and walls of a building, trees) with a band along the edge of each kind's
 * squares: selected squares tinted blue and hatched, ground waiting to be
 * placed tinted amber, and the ring of sea the game mines round the map's
 * edge darkened, with a mine's cross on each block of three squares by
 * three where they are big enough to show one and the mines' yellow along
 * its inner edge
 * (SCENE3D_PAL_MINE_*). marks holds a byte of SCENE3D_VIEW_SQUARE_* bits for
 * each square, marks[mx * 256 + my]; copied, and NULL clears them. Marks
 * cost nothing to draw but the copy, which is compared with the last one
 * and sent to the drawer only when it differs. None unless set. */
#define SCENE3D_VIEW_SQUARE_SELECTED 0x1u
#define SCENE3D_VIEW_SQUARE_PENDING  0x2u
#define SCENE3D_VIEW_SQUARE_MINED    0x4u
void scene3dViewSetSquareMarks(Scene3dView *v, const uint8_t *marks);

/* Squares drawn in place of the map memory's: tile, flags and, when the
 * entry says so, height (Scene3dSubstitute in scene3d_overlay.h). The chunks
 * that read them are built again from a copy of the map with them in and
 * drawn in place of the map's own, which are kept and come back when the
 * list is emptied. The map memory, picking and the outlines go on reading
 * the map as it is. Copied, and compared with the last list given, so a host
 * may give the same list every frame; count 0 clears them. A changed list
 * builds its chunks nearest what the camera looks at first, as many as fit
 * in a few milliseconds a frame, and the rest show the map's own ground
 * until their turn. */
struct Scene3dSubstitute;
void scene3dViewSetSubstitutes(Scene3dView *v,
                               const struct Scene3dSubstitute *squares,
                               int count);

/* How many chunks the substitutes needed built at the last render, how many
 * were built, and how long that took in milliseconds. Any pointer may be
 * NULL. */
void scene3dViewSubstituteStats(const Scene3dView *v, int *wanted, int *built,
                                float *ms);

/* Whether tanks, builders and shells are drawn moving every frame, part of
 * the way each frame to where the lists have them, in place of stepping
 * once a sim tick. On unless set; off draws them exactly where the lists
 * say, which a picture of one moment wants. */
void scene3dViewSetSmoothMotion(Scene3dView *v, bool on);

/* Whether the player's own tank gets a name label as the others do. Off
 * unless set. */
void scene3dViewSetLabelSelf(Scene3dView *v, bool on);

/* Whether pillboxes and bases have their numbers over them. Both on until
 * set. */
void scene3dViewSetNumberLabels(Scene3dView *v, bool pills, bool bases);

/* How big the host draws a label's text, in the picture's pixels: about how
 * wide one character is and how tall a line. The layout sizes each label by
 * these. 7 by 13 unless set. */
void scene3dViewSetLabelMetrics(Scene3dView *v, float charWidth,
                                float lineHeight);

/* Rectangles of the picture the layout keeps labels out of, each as left,
 * top, right and bottom in pixels from its top left: the panels a host draws
 * over the scene. Copies them; at most 8 are kept. None unless set. */
void scene3dViewSetLabelAvoid(Scene3dView *v, const float (*rects)[4],
                              int count);

/* The four corners of the hover square's marker in the last picture, x then
 * y for each, going round it. The marker lies on the ground, at the foot of
 * a wall on the square. False with no hover square or with a corner behind
 * the camera. A host draws a faint outline through them over the picture,
 * so the square still shows where a wall or trees hide the marker: a wall in
 * front of the square, or the square's own wall. */
bool scene3dViewHoverOutline(const Scene3dView *v, float xy[8]);

/* The gunsight's marker in the last picture, for the same faint outline: its
 * four arms, each the inner end's x and y and then the outer end's. The
 * marker lies on the ground, at the foot of a wall, half wall or pillbox on
 * its square, so the outline shows it through the wall. False when no
 * gunsight was drawn or part of it is behind the camera. */
bool scene3dViewGunsightOutline(const Scene3dView *v, float xy[16]);

/* Whether an explosion near the followed tank shakes the camera. On unless
 * set: a player is in the tank, a viewer of a recording or of the menu's
 * background game is not. */
void scene3dViewSetShake(Scene3dView *v, bool on);

/* The player's choices for the camera (scene3d_camera.h): straight down at
 * every slide and zoom, with north up (scene3dCameraSetTopDown), how far
 * below the horizon it looks at the top of the slide in degrees
 * (scene3dCameraSetTopPitch), and how many seconds its turn behind the tank
 * is smoothed over (scene3dCameraSetTurnTime). Unless set, a camera that
 * turns with the tank at once and goes to straight down. */
void scene3dViewSetCameraTopDown(Scene3dView *v, bool topDown);
void scene3dViewSetCameraTopPitch(Scene3dView *v, float degrees);
void scene3dViewSetCameraTurnTime(Scene3dView *v, float seconds);
/* How the chase camera picks its facing from the aim: a
 * Scene3dCamHeadingMode (scene3dCameraSetHeadingMode). */
void scene3dViewSetCameraHeadingMode(Scene3dView *v, int mode);
/* A debug aid: while the camera faces by Bubble, its bubble drawn on the
 * ground, a circle of SCENE3D_CAM_BUBBLE_RADIUS round its centre with a dot
 * there, orange while the tank pushes on its edge and flashing red when it
 * pops. Off unless set. */
void scene3dViewSetCameraBubbleShown(Scene3dView *v, bool shown);
/* Manual heading: back to behind the aim (scene3dCameraManualToAim), and
 * whether the facing is off it (scene3dCameraManualOffAim). */
void scene3dViewCameraManualToAim(Scene3dView *v);
bool scene3dViewCameraManualOffAim(const Scene3dView *v);

/* Drops the tracks, scorch marks, wrecks and other effects remembered from
 * earlier frames and keeps the ground: for a jump in time, where what is
 * remembered did not lead up to the moment now shown. The ground in sight
 * and the bases' flags are shown as they are at the moment jumped to, not
 * faded or lowered into it, so a jump made with the world standing still
 * (scene3dViewSetWorldStep) shows that moment as it is. */
void scene3dViewForgetEffects(Scene3dView *v);

/* The square a marker is drawn on, usually the one under the mouse.
 * Negative mapX for none. */
void scene3dViewSetHoverSquare(Scene3dView *v, int mapX, int mapY);
/* Whether that marker is drawn faint, at half its alpha: a build target
 * locked in with nothing steering it. Solid unless set. */
void scene3dViewSetHoverFaint(Scene3dView *v, bool faint);

/* Photo mode's hands on the camera (scene3d_photo.h). SetLookAngles puts a look
 * round where it is given, yaw radians to the right and pitch radians
 * further above (below 0 lower), in place of adding to it as LookBy does.
 * SetLens narrows the field of view to `share` of the rig's (0 or 1 for the
 * rig's own, which a view starts with). SetGunsightShown leaves the
 * gunsight's marker out of the picture while false; shown unless set.
 * CameraPutBack makes the camera again what it was when copied from
 * scene3dViewCamera, its easing and look round included. */
void scene3dViewSetLookAngles(Scene3dView *v, float yaw, float pitch);
void scene3dViewSetLens(Scene3dView *v, float share);
void scene3dViewSetGunsightShown(Scene3dView *v, bool shown);
void scene3dViewCameraPutBack(Scene3dView *v, const Scene3dCamera *saved);

/* A copy of the last picture for saving, made on the GPU while the frames
 * go on (scene3dGpuTargetReadStart): ShotStart asks for it, NULL when it
 * cannot; ShotPoll is 1 once it is done, with *rgba a malloc'd width *
 * height * 4 bytes of R, G, B, A, top row first, for the caller to free, 0
 * while it is on its way and -1 when it failed; ShotDrop lets go of it,
 * done or not, and must come before the view is destroyed. */
struct Scene3dViewShot;
struct Scene3dViewShot *scene3dViewShotStart(Scene3dView *v);
int scene3dViewShotPoll(Scene3dView *v, struct Scene3dViewShot *shot,
                        uint8_t **rgba, int *width, int *height);
void scene3dViewShotDrop(Scene3dView *v, struct Scene3dViewShot *shot);

/* Draws the scene for this snapshot at width x height pixels and returns the
 * finished picture as a texture of the renderer given at creation. dt is the
 * time since the last call in seconds and moves the camera. The texture
 * belongs to the view and stays valid until the next call with a different
 * size, or scene3dViewDestroy. NULL when nothing could be drawn.
 * deathShown has the world drawn although the snapshot says the player's
 * death has gone to black, for a host that puts the black off. */
struct SDL_Texture *scene3dViewRender(Scene3dView *v,
                                      const struct OverviewSnapshot *snap,
                                      bool deathShown, int width, int height,
                                      float dt);

/* Whether the player's own tank was last seen by this view to go down in
 * deep sea with no boat under it and has not come back since
 * (scene3dEntitiesSelfSankIn), for a host that times its death's black by
 * it. False for NULL, and once the view has not drawn for longer than it
 * takes to count as a stretch away, as what it knows may be out of date. */
bool scene3dViewSelfSank(const Scene3dView *v);

/* The camera as the last render left it, for a host that projects its own
 * overlays with scene3dCameraWorldToScreen. */
const Scene3dCamera *scene3dViewCamera(const Scene3dView *v);

/* The map square under pixel (px, py) of the last picture: the one whose
 * ground the pixel's ray comes down on. Walls and half walls do not stop the
 * ray, so a pixel on a wall's side or roof picks the square of the ground
 * behind it, or the wall's own square at its foot; hills do. False when the
 * pixel shows sky or ground off the map. */
bool scene3dViewPickSquare(const Scene3dView *v, float px, float py,
                           int *mapX, int *mapY);

/* The point of the ground under pixel (px, py) of the last picture, in map
 * squares and fractions of one, through any wall as scene3dViewPickSquare
 * goes. Off the map it is the point of the plane the flat ground lies in.
 * False when the pixel shows sky. */
bool scene3dViewPickPoint(const Scene3dView *v, float px, float py,
                          float *mapX, float *mapY);

/* What the last render left for the host to draw as text. */
int                     scene3dViewLabelCount(const Scene3dView *v);
const Scene3dViewLabel *scene3dViewLabels(const Scene3dView *v);

/* A pillbox in sight within the range its number is drawn at, at the last
 * render: the middle of its square and the armour its tile shows, 0 (dead)
 * to SCENE3D_VIEW_PILL_ARMOUR_FULL. scene3dViewNumberPoint gives where a
 * mark over it goes. */
#define SCENE3D_VIEW_PILL_ARMOUR_FULL 15
typedef struct Scene3dViewPill {
  float   mapX, mapY;
  uint8_t armour;
  bool    friendly;
} Scene3dViewPill;
int                    scene3dViewPillCount(const Scene3dView *v);
const Scene3dViewPill *scene3dViewPills(const Scene3dView *v);

/* Every tank the last render drew. */
int                    scene3dViewTankCount(const Scene3dView *v);
const Scene3dViewTank *scene3dViewTanks(const Scene3dView *v);

/* How far above the ground under him the builder on foot nearest (mapX,
 * mapY), within half a square, stood in the last render. He stands on the
 * ground everywhere, inside a wall or a pillbox and the boards round one
 * being built as well, so this is 0 or close to it; 0 for none there. */
float scene3dViewBuilderLift(const Scene3dView *v, float mapX, float mapY);

/* Where the point `lift` squares above the ground at (mapX, mapY) is in the
 * last picture, in pixels from its top left. False for a point behind the
 * camera; one in front but outside the picture returns true with coordinates
 * outside it. */
bool scene3dViewProject(const Scene3dView *v, float mapX, float mapY,
                        float lift, float *sx, float *sy);

/* Where the number over the pillbox or base on the square whose middle is
 * (mapX, mapY) is centred in the last picture before the labels are laid
 * out: its own place, which a label moved aside to make room is drawn away
 * from. For a host that draws its own marks over the number. False for a
 * point behind the camera, as scene3dViewProject. */
bool scene3dViewNumberPoint(const Scene3dView *v, float mapX, float mapY,
                            float *sx, float *sy);

/* The way from the middle of the last picture towards a point of the map
 * that may be outside it or behind the camera, as a unit vector in the
 * picture (x right, y down): where a mark at the picture's edge for it goes.
 * False when the point is where the camera looks. */
bool scene3dViewDirection(const Scene3dView *v, float mapX, float mapY,
                          float *dx, float *dy);

/* Puts the eye at `eye` looking at `target`, both in world units (x east,
 * y up, z south, a square a unit), with a field of view of fovDegrees from
 * the top of the picture to the bottom, in place of where the camera rig
 * would put it: for a picture taken from a chosen place. up is the way up
 * the picture, or NULL for straight up (north when looking straight up or
 * down). The rig goes on following its focus all the while, and the
 * entities and the chimneys' smoke still go by its eye. Kept until given
 * again; a NULL eye goes back to the rig's. Off unless set. */
void scene3dViewSetEye(Scene3dView *v, const float eye[3],
                       const float target[3], const float up[3],
                       float fovDegrees);

/* A light of the host's own in place of the view's, for pictures:
 *   bearing   the side of the sky it comes from, degrees clockwise from
 *             north (SCENE3D_LIGHT_BEARING is the view's own)
 *   height    how far above the horizon it is, in degrees; 0 for the
 *             view's own
 *   colours   sun and sky are the light's colour and the light all round,
 *             in place of the view's and the look's
 *   fogStart, fogEnd
 *             where the haze begins and is complete, from the eye, used
 *             where fogEnd is past fogStart
 *   dusk      most of the light taken away, the sky's colour with it: to
 *             see what gives light of its own
 * Copied; NULL goes back to the view's own light, which a view starts
 * with. */
typedef struct Scene3dViewLight {
  float bearing;
  float height;
  bool  colours;
  float sun[3];
  float sky[3];
  float fogStart, fogEnd;
  bool  dusk;
} Scene3dViewLight;
void scene3dViewSetLight(Scene3dView *v, const Scene3dViewLight *light);

/* What a frame spends on its looks: low leaves out the glow, the shading of
 * creases, the blur and the tone curve; high adds to medium. Medium until
 * set. */
#define SCENE3D_VIEW_QUALITY_LOW    0
#define SCENE3D_VIEW_QUALITY_MEDIUM 1
#define SCENE3D_VIEW_QUALITY_HIGH   2
#define SCENE3D_VIEW_QUALITY_ULTRA  3
void scene3dViewSetQuality(Scene3dView *v, int level);
/* What a frame spends, value by value (scene3d_detail.h), in place of a
 * quality's values: a host's own. The samples in it are not read here (see
 * scene3dViewCreateSamples). A quality forced on the drawer from the
 * environment wins over it, as over scene3dViewSetQuality. */
void scene3dViewSetDetail(Scene3dView *v, const Scene3dDetail *detail);
/* The most a side of the view's shadow map may be, in pixels, for a small
 * picture whose shadows look the same from a smaller map
 * (scene3dGpuSetShadowSideMost); 0, as a view starts, for the full size its
 * quality gives. May be changed at any time. */
void scene3dViewSetShadowSideMost(Scene3dView *v, int most);
/* The values frames are drawn with now. */
const Scene3dDetail *scene3dViewDetail(const Scene3dView *v);

/* A picture of one square of map memory on its own, for a host that shows
 * what something looks like in this view: the square's tile and its
 * OVERVIEW_F_* flags built as the view builds its ground, as it looks with
 * the tile `beside` on the squares east and west of it and grass everywhere
 * else, and then only the square itself, seen from above and to the south
 * west in the view's own light, quality and ground style, size pixels a side.
 * A road square with road beside it is a straight piece of road. Where
 * nothing was drawn the picture is clear, and its colours are premultiplied
 * by their alpha, which the texture's blend mode says.
 *
 * The view keeps SCENE3D_VIEW_SQUARE_PICTURES of them, one for each slot, and
 * draws a slot's again only when its tiles, flags or size differ from the last
 * call's or the view's quality, ground style or tile sheet has changed since.
 * The texture belongs to the view and stays valid until the next call for
 * the same slot, or scene3dViewDestroy. Call it between renders, not during
 * one. NULL when nothing could be drawn. */
#define SCENE3D_VIEW_SQUARE_PICTURES 5
struct SDL_Texture *scene3dViewSquarePicture(Scene3dView *v, int slot,
                                             uint8_t tile, uint8_t flags,
                                             uint8_t beside, int size);

/* How long the last render took on the CPU, in milliseconds, and how many
 * chunks and models it drew. Any pointer may be NULL. */
void scene3dViewStats(const Scene3dView *v, float *renderMs, int *chunksDrawn,
                      int *modelsDrawn);

/* What the last render's frame cost the drawer: its draw calls and
 * triangles (Scene3dGpuStats in scene3d_gpu.h). Zeroed for no view. */
struct Scene3dGpuStats;
void scene3dViewGpuStats(const Scene3dView *v, struct Scene3dGpuStats *out);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_VIEW_H */
