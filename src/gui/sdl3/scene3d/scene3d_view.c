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
 *Filename:      scene3d_view.c
 *Purpose:
 *  See scene3d_view.h.
 *********************************************************/

#include "scene3d_view.h"
#include "scene3d_view_parts.h"
#include "scene3d_view_input.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "overview_types.h"
#include "tilenum.h"

#include "scene3d_camera.h"
#include "scene3d_chimney.h"
#include "scene3d_chunk_reach.h"
#include "scene3d_entities.h"
#include "scene3d_flags.h"
#include "scene3d_gltf.h"
#include "scene3d_gpu.h"
#include "scene3d_handover.h"
#include "scene3d_flood.h"
#include "scene3d_ground.h"
#include "scene3d_label_reach.h"
#include "scene3d_overlay.h"
#include "scene3d_photo.h"
#include "scene3d_reveal.h"
#include "scene3d_mesh.h"
#include "scene3d_models.h"
#include "scene3d_look.h"
#include "scene3d_maker.h"
#include "scene3d_skin.h"
#include "scene3d_skin_share.h"
#include "scene3d_types.h"
#include "scene3d_window.h"
#include "scene3d_world_clock.h"

#define VIEW_MSAA            4
#define VIEW_MAX_PLACEMENTS  512
/* Room for every effect's model built ahead (SCENE3D_EFFECT_MODELS_MAX) at
 * two qualities, and the tanks, builders, aerials, trees and birds of a
 * full game beside them. */
#define VIEW_MAX_MODELS      1024
/* The models' table is found into by a hash of kind, param and colour, in
 * twice as many slots as it has models. */
#define VIEW_MODEL_SLOTS     (2 * VIEW_MAX_MODELS)
/* How many of the effects' models are built ahead in a frame, and the time
 * a frame may spend on them, after which the rest wait for the next. */
#define VIEW_AHEAD_A_FRAME   8
#define VIEW_AHEAD_NS        1500000u
/* The player's own tank in a pale colour that stands out on a road as well
 * as on grass, and is neither an ally's green nor an enemy's red, where the
 * host gives no colours for the players. */
static const uint8_t kViewOwnColour[4] = {226, 222, 204, 255};
/* The most images of one skin's files kept on the GPU at once. The tank, the
 * tank on a boat, the builder's five poses, the parachute, the wreck, the
 * shell, the explosion's eight stages, the sixteen stages of a pillbox, the
 * base, the boat, the mine and four trees come to 41; a skin may have more
 * with its birds, other trees and building pieces, and a model whose image
 * finds no room is drawn in its vertex colours (viewTexture). Files whose
 * images are the same share one. */
#define VIEW_MAX_TEXTURES    48
#define VIEW_MAX_LABELS      96
/* How many colours of base beam are kept built at once: the three a base's
 * tile gives and a team colour for each entry of a host's palette. */
#define VIEW_BEAM_COLOURS    20
/* Chunks whose centre is further than this from the point the camera looks
 * at are not drawn. The haze is complete well inside it. */
#define VIEW_DRAW_RADIUS     46.0f
/* How much of the sun a shadow takes away, unless a skin says (Shadow). */
#define VIEW_SHADOW_STRENGTH 0.75f
/* Half the diagonal of a chunk, in squares. */
#define VIEW_CHUNK_RADIUS    11.4f
/* How far above the ground a name is anchored, and a pill or base number. */
#define VIEW_NAME_HEIGHT     0.95f
#define VIEW_NUMBER_HEIGHT   0.80f
/* How far up the picture, in squares of ground, a tank's name is moved when
 * the camera looks straight down. */
#define VIEW_NAME_TOP_RAISE  0.85f
/* Numbers further than this from the focus are left out. */
#define VIEW_NUMBER_RANGE    24.0f
/* The gunsight's sprite is 17 game pixels wide and placed by its corner. */
#define VIEW_GUNSIGHT_HALF   (8.5f / 16.0f)
#define VIEW_MARKER_LIFT     0.03f
/* How many chunks whose ground changed are started being built again in one
 * frame: on the ground builder's threads, or, where it has none, on the
 * frame's own, one a frame so that a change touching several chunks is
 * spread over as many frames. */
#define VIEW_REBUILDS_A_FRAME 4
#define VIEW_REBUILDS_A_FRAME_HERE 1
/* With no build budget, a chunk with nothing built yet is built on the
 * ground builder's threads, nearest first, but for those that come within
 * this many squares of what the camera looks at, built here and now so the
 * picture is never empty there (scene3d_chunk_reach.h). The chunks a chunk
 * past the draw's reach, and those behind the eye, are started on the
 * threads too while they have room, so the ground the camera turns or
 * drives to is mostly built before it is drawn. */
#define VIEW_HERE_REACH 6.0f
#define VIEW_AHEAD_RING ((float)SCENE3D_CHUNK_SQUARES)
/* How many threads the ground builder has: none on a machine with one core,
 * one with two or three, two with more. */
#define VIEW_GROUND_THREADS_MAX 2
/* Past this time spent in a frame uploading chunks built on the builder's
 * threads, the rest wait for the next frame; at least one is uploaded. A
 * heavy chunk takes more than this by itself, so that is one a frame. */
#define VIEW_TAKE_NS 500000ull
/* How long a frame spends building chunks over substitute squares, in
 * nanoseconds; at least one is built in any frame that has one waiting. */
#define VIEW_SUBSTITUTE_BUDGET_NS 4000000ull
/* The least the eye is kept above the ground under it, and the pitch (radians
 * below the horizon) past which the camera is too near straight down for the
 * ground to reach it. */
#define VIEW_EYE_CLEARANCE      0.6f
#define VIEW_EYE_LIFT_MAX_PITCH 1.2f
/* The near and far planes of an eye put at a point of its own
 * (scene3dViewSetEye). */
#define VIEW_EYE_NEAR 0.1f
#define VIEW_EYE_FAR  200.0f

/* Where a moving thing was drawn last frame, so this frame can draw it part
 * of the way to where the sim now has it. */
typedef struct ViewTrack {
  uint8_t kind;
  uint8_t playerNum;
  bool    taken;
  float   pos[3];
  float   heading;
  float   aim;   /* a tank's: where it aims, its heading plus its turret's
                    turn (Scene3dPlacement.turret) */
  float   pitch, roll;
  /* A builder under his parachute's: where the lists had him last frame,
     the speed he is taken to fly at, in squares a second along each axis,
     where the lists had him `fromAge` seconds ago that the speed is
     measured from, and the seconds since the lists last moved him. */
  float   listed[2];
  float   vel[2];
  float   from[2];
  float   fromAge;
  float   since;
} ViewTrack;

/* How quickly a drawn thing closes on its place in the sim, per second (the
 * gap shrinks by 1 - exp(-rate * dt) a frame), and the jump past which it is
 * put straight there: a respawn, or a seek in a recording. */
#define VIEW_TRACK_RATE       28.0f
#define VIEW_TRACK_SHELL_RATE 55.0f
#define VIEW_TRACK_TURN_RATE  16.0f
#define VIEW_TRACK_CUT        1.5f

/* A builder under his parachute flies straight at a steady speed, but the
 * lists move him a game pixel (VIEW_PIXEL squares) at a time, a few ticks
 * apart, so easing him to each would have him hop and stop. He is drawn
 * flying on at the speed he is measured to fly at over the last
 * VIEW_GLIDE_SPAN seconds, once he has been seen for VIEW_GLIDE_WARM, and
 * drawn back gently towards where the lists have him (VIEW_GLIDE_PULL a
 * second), never further from it than VIEW_GLIDE_SLACK. A move in the lists
 * longer than VIEW_GLIDE_JUMP is not flying: the landing, a respawn or a
 * seek. */
#define VIEW_PIXEL            0.0625f
#define VIEW_GLIDE_SPAN       1.2f
#define VIEW_GLIDE_WARM       0.25f
#define VIEW_GLIDE_PULL       2.5f
#define VIEW_GLIDE_SLACK      0.09f
#define VIEW_GLIDE_JUMP       0.25f

typedef struct ViewModel {
  uint8_t            kind;
  uint8_t            param;
  uint8_t            rgba[4];
  Scene3dGpuMesh    *mesh;
  /* The skin file's image it is drawn with, one of the view's textures and
   * not its own, or NULL; and how far its tracks' coordinates move for each
   * square round their loops (scene3dGltfTrackAdvance). */
  Scene3dGpuTexture *texture;
  float              advance[2][2];
  const struct ViewTexture *maps; /* the texture's, with its maps */
  /* Where its gun parts turn about as a tank's barrel is raised
     (scene3dMeshGunPivot): up and ahead of its middle; gun is false for a
     model with no gun part. */
  bool               gun;
  float              gunPivot[2];
  /* It has a turret (scene3dMeshTurret), which a draw turns with its gun
     parts to where the tank aims, about this x and z of its own space. */
  bool               turret;
  float              turretPivot[2];
} ViewModel;

/* A skin file's image on the GPU, shared by every model from that file in
 * every colour: the skin's id for it (Scene3dSkinImage.id), with the file's
 * normal map and finish map, each NULL for none, and the normal map's
 * scale. */
typedef struct ViewTexture {
  unsigned           id;
  Scene3dGpuTexture *texture;
  Scene3dGpuTexture *normal;
  Scene3dGpuTexture *finish;
  float              normalScale;
} ViewTexture;

/* The meshes of a chunk's models that come with a skin file's image
 * (scene3dGroundBuildChunkImages), each drawn after the chunk with its
 * image's texture, one of the view's. Made the first time a chunk has such
 * a model; a chunk that never has one has none of this. */
typedef struct ViewChunkImages {
  int                count;
  Scene3dGpuMesh    *mesh[SCENE3D_GROUND_IMAGES_MAX];
  /* The image each mesh was built for and the hash of what it was uploaded
   * from, where known, so that a mesh that comes out the same when its chunk
   * is built again is not uploaded again. */
  unsigned           image[SCENE3D_GROUND_IMAGES_MAX];
  uint64_t           hash[SCENE3D_GROUND_IMAGES_MAX];
  bool               hashKnown[SCENE3D_GROUND_IMAGES_MAX];
  Scene3dGpuTexture *texture[SCENE3D_GROUND_IMAGES_MAX];
  const struct ViewTexture *maps[SCENE3D_GROUND_IMAGES_MAX]; /* each one's,
                                                              with its maps,
                                                              or NULL */
} ViewChunkImages;

/* The models built from one skin share in one look, and the textures of
 * the skin's images, on one GPU device: made by whichever view on the device
 * wants one first and drawn by every view there that holds this, so that a
 * second view of the same skin uploads nothing again. Held by each such view
 * and let go of with the last of them, which destroys it all through its
 * own drawer. The look is in `stamp`: the palette the built-in models are
 * coloured from and the deck the skin's tank stands on its boat at. */
typedef struct ViewShared {
  Scene3dSkinShare  *share;
  SDL_GPUDevice     *device;
  uint32_t           stamp;
  int                holders;
  ViewModel          models[VIEW_MAX_MODELS];
  int                modelCount;
  /* models[slot[h] - 1] for a hash h of a model's key, 0 for none. */
  uint16_t           modelSlot[VIEW_MODEL_SLOTS];
  ViewTexture        textures[VIEW_MAX_TEXTURES];
  int                textureCount;
  struct ViewShared *next;
} ViewShared;

/* How many places round its owner a label may be given, and how many
 * rectangles of the picture a host may keep labels out of. */
#define VIEW_LABEL_SLOTS 9
#define VIEW_LABEL_AVOID 8
/* The gap kept between two labels and between a label and a thing, in
 * pixels; how much clearer than that a label's own place must be before it
 * goes back there, and for how many seconds; and how fast a label moves to a
 * new place. */
#define VIEW_LABEL_GAP        2.0f
#define VIEW_LABEL_BACK_GAP   8.0f
#define VIEW_LABEL_BACK_AFTER 0.7f
#define VIEW_LABEL_MOVE_RATE  20.0f
/* Longer than this between two renders and the view counts as having been
 * off: twice the longest step its hosts pass on. */
#define VIEW_GAP_NS 500000000ull
/* A leader line shorter than this is not drawn. */
#define VIEW_LABEL_LEADER_MIN 6.0f

/* What a label was collected with, beside the label itself: who it names,
 * how far that is from the eye, and the owner's box in the picture as an
 * index into the list of boxes. */
typedef struct ViewLabelWant {
  uint16_t key;
  float    dist;
  int      owner;
} ViewLabelWant;

/* Where a label was put in the frames before, by who it names, so that it
 * stays there until it has to move. */
typedef struct ViewLabelMemo {
  uint16_t key;
  uint8_t  slot;
  bool     seen;
  bool     fresh;     /* made this frame: nothing to move from */
  float    ox, oy;    /* the label's middle from its own place, as drawn */
  float    freeFor;   /* seconds its own place has been clear */
} ViewLabelMemo;

/* One picture of a single square (scene3dViewSquarePicture) and what it was
 * last drawn from. */
typedef struct ViewSquarePicture {
  Scene3dGpuTarget *target;
  SDL_Texture      *tex;
  int               size;
  bool              drawn;
  uint8_t           tile, flags, beside;
  Scene3dDetail     detail;
  bool              tiles;
  unsigned          atlasGen;
  unsigned          modelsGen;
} ViewSquarePicture;

struct Scene3dView {
  SDL_GPUDevice *device;
  SDL_Renderer  *renderer;
  Scene3dGpu    *gpu;

  Scene3dGpuTarget *target;
  SDL_Texture      *targetTex;
  int               targetW, targetH;

  Scene3dGpuTexture *atlasTex;
  Scene3dAtlas       atlas;
  bool               haveAtlas;
  /* Counts the tile sheets given, so a picture drawn from an older one is
   * known to be out of date. */
  unsigned           atlasGen;

  ViewSquarePicture squarePics[SCENE3D_VIEW_SQUARE_PICTURES];

  Scene3dGroundSeen *seen;
  uint8_t            dirty[SCENE3D_CHUNK_COUNT];
  Scene3dGpuMesh    *chunk[SCENE3D_CHUNK_COUNT];
  /* Builds the chunks whose ground changed on threads of its own, while the
   * frames draw what they had; building[i] is 1 while chunk i is being
   * built there. chunkHash[i] is the hash of what chunk i was last uploaded
   * from, where chunkHashKnown[i]. */
  Scene3dGroundBuilder *builder;
  uint8_t            building[SCENE3D_CHUNK_COUNT];
  uint64_t           chunkHash[SCENE3D_CHUNK_COUNT];
  bool               chunkHashKnown[SCENE3D_CHUNK_COUNT];
  ViewChunkImages   *chunkImages[SCENE3D_CHUNK_COUNT];
  Scene3dMesh        scratch;
  /* Half the height of the wreck's top half in the look it was measured
     in (scene3dSkinTopRest): 0 until measured, and again once the models
     are dropped; -1 where it could not be built. */
  float              topRest;
  int                topRestStyle;
  Scene3dGroundImages scratchImages; /* what a chunk build puts beside
                                        scratch */
  Scene3dGroundPace  pace; /* when the ground is next compared with the map
                              memory */
  /* The host has said which squares' heights it changed since the last
   * sync (scene3dViewSquaresChanged), so a new sum over the heights is
   * taken as it is and the chunks are not all built again. */
  bool               heightsTold;
  /* Counts the chunks built, so what lies on the ground is laid again
   * after the ground under it changes. */
  unsigned           chunkBuilds;
  /* How lit each square is drawn, moving as squares come into sight and go
   * out of it, and the lit map made from it for the drawer. The chunks are
   * built all live and the drawer colours them by the map. */
  Scene3dReveal     *reveal;
  uint8_t           *litTexels;
  bool               litSent;  /* the drawer has litTexels as they are */
  bool               litTiles; /* the style it was told with them */
  /* The bases' flags that come down their poles and go back up when a base
   * in sight changes hands, at ultra quality, and stay down while a base is
   * dead, at high and ultra (scene3d_flags.h). flagSquares are the squares
   * with a base's tile, found whenever the ground is synced. deadSquares are
   * the dead bases someone holds, as the host gave them
   * (scene3dViewSetDeadBases). flagDrop is how far the flag of the base
   * model the chunks are built with comes down, measured for flagDropGen of
   * modelsGen and the model builder flagDropFn. */
  Scene3dFlags        flags;
  uint8_t             flagSquares[SCENE3D_FLAGS_BASES][2];
  int                 flagSquareCount;
  uint8_t             deadSquares[SCENE3D_FLAGS_BASES][2];
  int                 deadCount;
  float               flagDrop;
  bool                flagDropKnown;
  unsigned            flagDropGen;
  Scene3dGroundModelFn flagDropFn;
  /* The colours of the pillboxes and bases the host gave
   * (scene3dViewSetItemColours), and the bases held in the colour they had
   * while their flags come down, as last handed to the ground's record with
   * them. */
  Scene3dGroundItemColour hostItems[SCENE3D_GROUND_ITEM_COLOURS];
  int                 hostItemCount;
  uint8_t             heldSquares[SCENE3D_FLAGS_DOWN][2];
  uint8_t             heldRgba[SCENE3D_FLAGS_DOWN][4];
  int                 heldCount;
  /* The smoke from some of the chimneys at ultra quality
   * (scene3d_chimney.h): the chimneys of the chunks as last built. */
  Scene3dChimneySmoke chimneys;

  /* The models and textures it draws with: the ones every view of its skin
   * and look on its device shares (ViewShared), held from the first time
   * one is wanted until the skin or the look changes. NULL until then. */
  struct ViewShared *shared;
  /* The effects' models to build ahead of their first use
   * (scene3dEntitiesEffectModelsForIn), for the values and skin bursts they
   * were listed for, and how many of them have been built. */
  Scene3dModelKey ahead[SCENE3D_EFFECT_MODELS_MAX];
  int             aheadCount, aheadDone;
  Scene3dDetail   aheadDetail;
  bool            aheadBursts;
  /* Where the models come from: a skin's files, or the built-in ones while
   * it has no provider (scene3dViewSetSkinModels). The skin is the share's,
   * which every view given the same skin holds (scene3d_skin_share.h).
   * modelsGen counts the providers and the looks given, so a picture made
   * with another one is known to be out of date. */
  Scene3dSkinShare *share;
  Scene3dSkin      *skin;
  unsigned          modelsGen;
  /* The colours of the world: a skin's, or the built-in ones
   * (scene3dViewSetLook). A new look counts in modelsGen as well, since a
   * picture of a square is drawn in them. */
  Scene3dLook  look;
  /* The look is not the built-in one (scene3dLookIsBuiltIn): a skin's own,
   * whose gulls and ducks are only those of its files. */
  bool         lookOwn;
  /* The skin's images for painted ground are to be read again and handed to
   * the drawer before the next chunk is built: the skin has changed. */
  bool         groundImagesStale;
  /* When the view was made, and whether its first frame has been drawn:
   * for the log lines that say how long the switch to it took. */
  Uint64       madeNs;
  bool         firstFrameDrawn;
  /* Read with them: the surfaces the skin gives an image for, and its mask
   * of its swamp image's water (scene3dSkinSwampWater), NULL for none, which
   * the entity builder lays its swamp bubbles by. */
  uint32_t     groundSurfaces;
  uint8_t     *swampWater;
  int          swampSide;

  Scene3dGpuMesh *hoverMesh;
  Scene3dGpuMesh *hoverFaintMesh;
  Scene3dGpuMesh *gunsightMesh;
  /* The squares the host has asked to be outlined on the ground
   * (scene3dViewSetOutlinedSquares), and the mesh of their outlines, which
   * is laid again when the squares or the ground under them change. */
  uint8_t         outlined[SCENE3D_VIEW_OUTLINED_MAX][2];
  int             outlinedCount;
  bool            outlinedStale;
  unsigned        outlinedAtBuild;
  Scene3dGpuMesh *outlineMesh;
  /* The Bubble camera's bubble drawn on the ground, a debug aid
   * (scene3dViewSetCameraBubbleShown): whether it is asked for, its mesh,
   * laid again every frame it shows, and how much is left of the flash of
   * the last pop, in seconds. */
  bool            bubbleShown;
  Scene3dGpuMesh *bubbleMesh;
  float           bubbleFlash;
  /* The marks the host has put on squares (scene3dViewSetSquareMarks),
   * marks[mx * 256 + my], whether any is set, and whether the lit map's blue
   * is still to be written from them. */
  uint8_t        *marks;
  bool            haveMarks;
  bool            marksStale;
  /* The squares drawn in place of the map's (scene3dViewSetSubstitutes), the
   * copy of the map and its heights with them in that their chunks are built
   * from, and those chunks. */
  Scene3dOverlay  overlay;
  OverviewMap    *subMap;
  uint8_t        *subHeights;
  Scene3dGpuMesh *subChunk[SCENE3D_CHUNK_COUNT];
  ViewChunkImages *subImages[SCENE3D_CHUNK_COUNT];
  int             subWanted, subBuilt;
  float           subMs;
  bool            subHeld; /* some subChunk may be built */

  /* The squares the picture is kept to (scene3dViewSetWindow) and the
   * colour drawn everywhere else; and the map the picture is drawn from while
   * it is kept to them, with every other square taken out, and the
   * generation that map is given, which moves on when the map or the squares
   * the window covers do. */
  Scene3dWindow   window;
  float           windowColour[3];
  OverviewMap    *windowMap;
  int             windowMapped[4];
  unsigned        windowFrom, windowGeneration;

  Scene3dCamera camera;
  /* This view's own memory of marks, wrecks and effects. */
  Scene3dEntityState *entities;
  bool          haveFocus;
  float         focusX, focusZ, focusHeading;
  float         lastX, lastZ, lastHeading;
  bool          haveLast;
  /* When the last render started, 0 before the first, and whether it was of
   * the blackout. */
  Uint64        lastRenderNs;
  bool          lastBlackout;

  /* The eye's distance from what it looks at, as a multiple of the rig's
   * own. 1 leaves the rig as it is. */
  float zoom;
  /* The camera's share of the way to straight down over (topDownX,
   * topDownZ) from topDownDistance above it (scene3dViewSetTopDown): 0 the
   * rig as it is. */
  float topDown;
  float topDownX, topDownZ, topDownDistance;
  /* A look round turns the camera from there (scene3dViewStraightDown). */
  bool topDownLooks;
  /* The following camera's pan (scene3dViewSetPan), in its own frame, and
   * how far it is raised (scene3dViewSetPanUp). */
  float panAcross, panAhead, panUp;
  /* Whether a focus the host set comes before the snapshot's own tank. */
  bool  focusFirst;
  /* How far into a frame chunks that have nothing built yet may still be
   * built, 0 for no limit (scene3dViewSetBuildBudget); when this frame
   * started, how many it built, and how many in reach it left. */
  Uint64 buildBudgetNs;
  Uint64 buildFrameNs;
  int    buildsThisFrame;
  int    statWaiting;
  /* Each frame goes by what it is given and never by the clock on the wall
   * (scene3dViewSetSteady). */
  bool   steady;
  /* Counted for timing log lines (scene3dViewBuildCounts): chunks built on
   * this thread and the time that took, and chunks taken from the builder's
   * threads and the time their uploads took. */
  unsigned countBuiltHere, countTaken;
  Uint64   countBuiltHereNs, countTakenNs;
  /* Whether clouds drift under the eye when it is above their sheet, and
   * whether they are also drawn overhead when it is below. */
  bool  clouds;
  bool  cloudsOverhead;
  /* The time a host draws its frames at (scene3dViewSetClock); 0 for the
   * drawer's own clock. */
  float clock;
  /* The world's time (scene3d_world_clock.h): whether the host has the game
   * paused (scene3dViewSetPaused), and the seconds the next render moves the
   * world on by in place of its dt (scene3dViewSetWorldStep), where given. */
  Scene3dWorldClock world;
  bool  paused;
  bool  worldStepGiven;
  float worldStep;
  /* A jump in time (scene3dViewForgetEffects) wants the ground in sight
   * shown as it is at the next render. */
  bool  revealSettleOwed;
  /* Colours a host gave for the players' tanks, in place of the self, ally
   * and enemy ones. */
  uint8_t playerRgba[MAX_TANKS][4];
  bool    havePlayerRgba;
  /* How damaged a host says each player's tank is
   * (scene3dViewSetPlayerDamage), handed to the entity builder before each
   * build. */
  float   playerDamage[MAX_TANKS];
  /* The picture each player's tank flies on its aerial in place of its
   * pennant (scene3dViewSetTankPicture), on the GPU; NULL for none. */
  Scene3dGpuTexture *tankPicture[MAX_TANKS];
  bool    labelSelf;
  /* Pillboxes' and bases' numbers are left out (scene3dViewSetNumberLabels). */
  bool    hidePillNumbers;
  bool    hideBaseNumbers;
  int     markPlayer;  /* SCENE3D_VIEW_MARK_* or a player number */
  /* The ground wears the classic tiles in place of the painted style. */
  bool    groundTiles;
  /* What a frame spends on its looks: the SCENE3D_QUALITY_* last set, and
   * the values a frame is drawn with, that quality's or a host's own
   * (scene3dViewSetDetail). The drawer and the entity builder read the
   * values alone. */
  uint32_t      quality;
  Scene3dDetail detail;
  /* The samples a pixel the drawer was asked for when it was made. */
  int           samplesAsked;
  Scene3dGpuMesh *selfMesh;
  /* Whether a beam of light is drawn over each base near the focus, and the
   * beams built so far: one for each colour a base has been drawn in
   * (nobody's, a friend's, an enemy's, or a team's the host gave) at each
   * strength step, beamRgba[i] the colour of beamMesh[i]. */
  bool            baseBeams;
  bool            baseBeamsMap; /* the beams are a whole map's */
  /* Whether the edges of the map's squares are drawn on the ground. */
  bool            grid;
  float           gridStrength; /* 1 is the game's faint line */
  /* How ground out of sight and the focus blur are drawn, once set
   * (scene3dViewSetBlurs); until then the built-in look. */
  Scene3dViewBlurs blurs;
  bool            blursSet;
  Scene3dGpuMesh *beamMesh[VIEW_BEAM_COLOURS][SCENE3D_BEAM_STEPS];
  uint8_t         beamRgba[VIEW_BEAM_COLOURS][4];
  int             beamColours;

  int hoverX, hoverY;
  /* Whether the hover square is drawn faint (scene3dViewSetHoverFaint). */
  bool hoverFaint;
  /* Whether the gunsight's marker is left out (scene3dViewSetGunsightShown). */
  bool  sightHidden;
  /* Where the gunsight's marker was drawn in the last picture: its middle
   * in map squares. It lies on the ground, VIEW_MARKER_LIFT over it. */
  bool  sightDrawn;
  float sightX, sightZ;
  /* The heights the last render used, for picking between renders. They are
   * the snapshot's, so they last as long as the host keeps the snapshot. */
  const uint8_t *lastHeights;
  uint32_t       heightsSum;
  bool           hadHeights;

  Scene3dPlacement placements[VIEW_MAX_PLACEMENTS];
  ViewTrack        tracks[VIEW_MAX_PLACEMENTS];
  int              trackCount;
  bool             smoothMotion;
  Scene3dViewLabel labels[VIEW_MAX_LABELS];
  int              labelCount;
  ViewLabelWant    labelWants[VIEW_MAX_LABELS];
  float            labelOwners[VIEW_MAX_LABELS + MAX_TANKS][4];
  bool             labelOwnerTank[VIEW_MAX_LABELS + MAX_TANKS];
  int              labelOwnerCount;
  ViewLabelMemo    labelMemos[VIEW_MAX_LABELS];
  int              labelMemoCount;
  float            labelAvoid[VIEW_LABEL_AVOID][4];
  int              labelAvoidCount;
  float            labelCharW, labelLineH;
  Scene3dViewTank  tanks[MAX_TANKS];
  int              tankCount;
  /* Each builder on foot the last render drew: x, z, and how far above the
     ground there he stood. */
  float            builderLift[MAX_TANKS][3];
  int              builderCount;
  /* The pillboxes in sight near the focus at the last render, for marks
   * the host draws over them (scene3dViewPills). */
  Scene3dViewPill  pills[MAX_PILLS];
  int              pillCount;

  float statMs;
  int   statChunks;
  int   statModels;

  /* An eye put at a point of its own (scene3dViewSetEye): where it is, what
   * it looks at, which way is up (all 0 for the usual up) and the field of
   * view in degrees. The camera the rig moved is kept in rigCamera while the
   * picture is drawn from the eye, and the rig goes on from it. */
  bool          eyeFixed;
  float         eyeAt[3], eyeTarget[3], eyeUp[3];
  float         eyeFov;
  bool          rigKept;
  Scene3dCamera rigCamera;

  /* A light of the host's own in place of the view's (scene3dViewSetLight). */
  bool             lightSet;
  Scene3dViewLight light;
  /* The player's own tank's colour where the host gives one
   * (scene3dViewSetOwnColour), in place of kViewOwnColour. */
  bool             ownSet;
  uint8_t          ownRgba[4];
};

/* The colour the player's own tank is drawn in when no player colours are
 * given. */
static const uint8_t *viewOwnColour(const Scene3dView *v) {
  return v->ownSet ? v->ownRgba : kViewOwnColour;
}

static void viewDropSquarePictures(Scene3dView *v);

/* ---- markers ---- */

static bool markerQuad(Scene3dMesh *m, float x0, float z0, float x1, float z1,
                       const uint8_t rgba[4]) {
  const float p0[3] = {x0, 0.0f, z0};
  const float p1[3] = {x0, 0.0f, z1};
  const float p2[3] = {x1, 0.0f, z1};
  const float p3[3] = {x1, 0.0f, z0};
  return scene3dMeshAddQuad(m, p0, p1, p2, p3, NULL, rgba);
}

/* The outline of one square, lying on y = 0 with its north west corner at the
 * origin, at the alpha given: the hover square's own, or half of it for a
 * faint one, as the classic view halves its mouse square's. */
#define VIEW_HOVER_ALPHA 190
static Scene3dGpuMesh *buildHoverMesh(Scene3dGpu *gpu, uint8_t alpha) {
  const uint8_t colour[4] = {255, 255, 255, alpha};
  const float t = 0.07f;
  Scene3dMesh m;
  Scene3dGpuMesh *out;
  scene3dMeshInit(&m);
  markerQuad(&m, 0.0f, 0.0f, 1.0f, t, colour);
  markerQuad(&m, 0.0f, 1.0f - t, 1.0f, 1.0f, colour);
  markerQuad(&m, 0.0f, t, t, 1.0f - t, colour);
  markerQuad(&m, 1.0f - t, t, 1.0f, 1.0f - t, colour);
  out = scene3dGpuMeshCreate(gpu, &m);
  scene3dMeshFree(&m);
  return out;
}

/* A cross with an open middle, centred on the origin on y = 0. */
static Scene3dGpuMesh *buildGunsightMesh(Scene3dGpu *gpu) {
  static const uint8_t colour[4] = {255, 255, 255, 220};
  const float t = 0.035f, inner = 0.12f, outer = 0.5f;
  Scene3dMesh m;
  Scene3dGpuMesh *out;
  scene3dMeshInit(&m);
  markerQuad(&m, -outer, -t, -inner, t, colour);
  markerQuad(&m, inner, -t, outer, t, colour);
  markerQuad(&m, -t, -outer, t, -inner, colour);
  markerQuad(&m, -t, inner, t, outer, colour);
  out = scene3dGpuMeshCreate(gpu, &m);
  scene3dMeshFree(&m);
  return out;
}

/* A ring lying on y = 0 round the origin, wider than a tank: it marks the
 * player's own tank, whose dark hull is hard to find on a road from above. */
static Scene3dGpuMesh *buildSelfMesh(Scene3dGpu *gpu) {
  static const uint8_t colour[4] = {255, 236, 120, 200};
  const int steps = 24;
  const float inner = 0.58f, outer = 0.68f;
  Scene3dMesh m;
  Scene3dGpuMesh *out;
  scene3dMeshInit(&m);
  for (int i = 0; i < steps; i++) {
    float a0 = 6.2831853f * (float)i / (float)steps;
    float a1 = 6.2831853f * (float)(i + 1) / (float)steps;
    const float p0[3] = {cosf(a0) * inner, 0.0f, sinf(a0) * inner};
    const float p1[3] = {cosf(a0) * outer, 0.0f, sinf(a0) * outer};
    const float p2[3] = {cosf(a1) * outer, 0.0f, sinf(a1) * outer};
    const float p3[3] = {cosf(a1) * inner, 0.0f, sinf(a1) * inner};
    scene3dMeshAddQuad(&m, p0, p1, p2, p3, NULL, colour);
  }
  out = scene3dGpuMeshCreate(gpu, &m);
  scene3dMeshFree(&m);
  return out;
}

/* ---- create and destroy ---- */

static void viewDropTarget(Scene3dView *v) {
  if (v->targetTex != NULL) {
    SDL_DestroyTexture(v->targetTex);
    v->targetTex = NULL;
  }
  if (v->target != NULL) {
    scene3dGpuTargetDestroy(v->gpu, v->target);
    v->target = NULL;
  }
  v->targetW = v->targetH = 0;
}

/* What the ground builder's threads work out for each mesh they build: the
 * order an upload keeps its triangles in, which needs no device. */
static void *viewPrepareMesh(void *ctx, const Scene3dMesh *mesh) {
  (void)ctx;
  return scene3dGpuMeshOrderMake(mesh);
}

static void viewUnprepareMesh(void *ctx, void *prepared) {
  (void)ctx;
  scene3dGpuMeshOrderFree((Scene3dGpuMeshOrder *)prepared);
}

/* A chunk's meshes of models with images, all of them. */
static void viewDropChunkImages(Scene3dView *v, ViewChunkImages **images) {
  if (*images == NULL) {
    return;
  }
  for (int i = 0; i < (*images)->count; i++) {
    scene3dGpuMeshDestroy(v->gpu, (*images)->mesh[i]);
  }
  free(*images);
  *images = NULL;
}

/* Tells the drawer how many squares a copy of each ground image covers, as
 * the look says. */
static void viewSetGroundRepeats(Scene3dView *v) {
  float repeat[SCENE3D_SURFACE_COUNT];
  for (int i = 0; i < SCENE3D_SURFACE_COUNT; i++) {
    repeat[i] = scene3dLookRepeat(&v->look, i);
  }
  scene3dGpuSetGroundRepeats(v->gpu, repeat, SCENE3D_SURFACE_COUNT);
}

static void viewDropChunks(Scene3dView *v);

/* Reads the skin's images for painted ground, when the skin has changed,
 * hands them to the drawer and tells the ground's record which surfaces
 * have one; where that is not what it was, every chunk is built again. */
static void viewSyncGroundImages(Scene3dView *v) {
  Scene3dSkinGround ground;
  uint32_t surfaces = 0;
  if (!v->groundImagesStale) {
    return;
  }
  v->groundImagesStale = false;
  Uint64 began = SDL_GetTicksNS();
  if (scene3dSkinGround(v->skin, &ground) &&
      scene3dGpuSetGroundImages(v->gpu, ground.rgba, ground.count,
                                ground.side, ground.layer,
                                SCENE3D_SURFACE_COUNT)) {
    for (int i = 0; i < SCENE3D_SURFACE_COUNT; i++) {
      if (ground.layer[i] >= 0) {
        surfaces |= 1u << i;
      }
    }
  } else {
    scene3dGpuSetGroundImages(v->gpu, NULL, 0, 0, NULL, 0);
  }
  scene3dSkinGroundFree(&ground);
  v->groundSurfaces = surfaces;
  free(v->swampWater);
  v->swampWater = NULL;
  v->swampSide = 0;
  if ((surfaces & (1u << SCENE3D_SURFACE_SWAMP)) != 0) {
    scene3dSkinSwampWater(v->skin, &v->swampWater, &v->swampSide);
  }
  if (scene3dGroundSeenSetSurfaces(v->seen, surfaces)) {
    viewDropChunks(v);
  }
  /* The building pieces it gives, read with the ground's images. */
  {
    Scene3dPieceSet pieces;
    scene3dSkinPieces(v->skin, &pieces);
    if (scene3dGroundSeenSetPieces(v->seen, &pieces)) {
      viewDropChunks(v);
    }
  }
  /* The skin's images for the marks in the sky, read with the ground's. */
  for (int mark = 0; mark < 2; mark++) {
    Scene3dSkinSky sky;
    scene3dSkinSkyImage(v->skin, mark, &sky);
    scene3dGpuSetSkyImage(v->gpu, mark, sky.rgba, sky.side);
    scene3dSkinSkyFree(&sky);
  }
  SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
               "scene3d: the skin's ground, piece and sky "
               "images read in %.1f ms",
               (double)(SDL_GetTicksNS() - began) / 1.0e6);
}

static void viewDropChunks(Scene3dView *v) {
  for (int i = 0; i < SCENE3D_CHUNK_COUNT; i++) {
    if (v->chunk[i] != NULL) {
      scene3dGpuMeshDestroy(v->gpu, v->chunk[i]);
      v->chunk[i] = NULL;
    }
    if (v->subChunk[i] != NULL) {
      scene3dGpuMeshDestroy(v->gpu, v->subChunk[i]);
      v->subChunk[i] = NULL;
    }
    viewDropChunkImages(v, &v->chunkImages[i]);
    viewDropChunkImages(v, &v->subImages[i]);
  }
  scene3dOverlayAllStale(&v->overlay);
  /* What is being built was started from what is now out of date. */
  scene3dGroundBuilderForget(v->builder);
  memset(v->building, 0, sizeof v->building);
  memset(v->chunkHashKnown, 0, sizeof v->chunkHashKnown);
  memset(v->dirty, 0, sizeof v->dirty);
  scene3dGroundSeenReset(v->seen);
  scene3dRevealReset(v->reveal);
  v->pace.synced = false;
  /* Ground built again from nothing lowers no flag for what it finds. */
  scene3dFlagsReset(&v->flags);
  v->flagSquareCount = 0;
  scene3dChimneySmokeReset(&v->chimneys);
}

Scene3dView *scene3dViewCreate(SDL_GPUDevice *device, SDL_Renderer *renderer) {
  return scene3dViewCreateSamples(device, renderer, VIEW_MSAA);
}

Scene3dView *scene3dViewCreateSamples(SDL_GPUDevice *device,
                                      SDL_Renderer *renderer, int samples) {
  if (device == NULL || renderer == NULL) {
    return NULL;
  }
  Scene3dView *v = calloc(1, sizeof *v);
  if (v == NULL) {
    return NULL;
  }
  v->device = device;
  v->renderer = renderer;
  v->hoverX = v->hoverY = -1;
  v->zoom = 1.0f;
  v->clouds = true;
  v->cloudsOverhead = true;
  v->markPlayer = SCENE3D_VIEW_MARK_SELF;
  v->smoothMotion = true;
  v->labelCharW = 7.0f;
  v->labelLineH = 13.0f;
  v->quality = SCENE3D_QUALITY_MEDIUM;
  scene3dDetailOfQuality(v->quality, &v->detail);
  v->samplesAsked = samples;
  /* Nothing is known of any tank's damage until a host says. */
  for (int i = 0; i < MAX_TANKS; i++) {
    v->playerDamage[i] = SCENE3D_DAMAGE_UNKNOWN;
  }
  v->madeNs = SDL_GetTicksNS();
  v->seen = malloc(sizeof *v->seen);
  v->reveal = malloc(sizeof *v->reveal);
  {
    int cores = SDL_GetNumLogicalCPUCores();
    int threads = cores >= 4 ? VIEW_GROUND_THREADS_MAX : cores >= 2 ? 1 : 0;
    v->builder = scene3dGroundBuilderCreate(threads);
    scene3dGroundBuilderSetPrepare(v->builder, viewPrepareMesh,
                                   viewUnprepareMesh, NULL);
  }
  v->litTexels = malloc((size_t)SCENE3D_LIT_MAP_SIDE * SCENE3D_LIT_MAP_SIDE * 4);
  v->gpu = scene3dGpuCreate(device, samples);
  if (v->seen == NULL || v->reveal == NULL || v->litTexels == NULL ||
      v->gpu == NULL || v->builder == NULL) {
    scene3dViewDestroy(v);
    return NULL;
  }
  memset(v->seen, 0, sizeof *v->seen);
  scene3dGroundSeenReset(v->seen);
  scene3dGroundSeenSetLitByDrawer(v->seen, true);
  scene3dRevealReset(v->reveal);
  scene3dMeshInit(&v->scratch);
  scene3dGroundImagesInit(&v->scratchImages);
  scene3dCameraInit(&v->camera);
  /* Picks are made against this view's own ground, so two views in one
   * process do not pick against each other's walls. */
  v->camera.ground = v->seen;
  v->entities = scene3dEntityStateCreate();
  /* The built-in models, shared with every view not yet told of a skin. */
  v->share = scene3dSkinShareHold(0, NULL);
  v->skin = scene3dSkinShareSkin(v->share);
  /* The look with no skin, and the ground colours that go with it, until a
   * host gives another (scene3dViewSetLook). */
  scene3dLookBuiltIn(&v->look);
  scene3dGroundSeenSetColours(v->seen, scene3dLookGround(&v->look));
  if (v->entities == NULL || v->skin == NULL) {
    scene3dViewDestroy(v);
    return NULL;
  }
  viewSetGroundRepeats(v);
  scene3dEntityStateSetGround(v->entities, v->seen);
  scene3dGpuSetEntities(v->gpu, v->entities);
  v->camera.entities = v->entities;
  /* A tank's lean comes in its model matrix, so one model serves every
   * slope. */
  scene3dEntitiesLeanInMatrixIn(v->entities, true);
  v->hoverMesh = buildHoverMesh(v->gpu, VIEW_HOVER_ALPHA);
  v->hoverFaintMesh = buildHoverMesh(v->gpu, VIEW_HOVER_ALPHA / 2);
  v->gunsightMesh = buildGunsightMesh(v->gpu);
  v->selfMesh = buildSelfMesh(v->gpu);
  /* A quality forced on the drawer holds from the first frame, before any
   * host sets one. */
  if (scene3dGpuForcedQuality(v->gpu) != SCENE3D_QUALITY_DEFAULT) {
    scene3dViewSetQuality(v, SCENE3D_VIEW_QUALITY_MEDIUM);
  }
  SDL_LogDebug(SDL_LOG_CATEGORY_RENDER, "scene3d: a view made in %.1f ms",
               (double)(SDL_GetTicksNS() - v->madeNs) / 1.0e6);
  return v;
}

static void viewDropBeams(Scene3dView *v);
static void viewDropModels(Scene3dView *v);

void scene3dViewKeepDevice(SDL_GPUDevice *device, bool keep) {
  scene3dGpuKeepShared(device, keep);
}

bool scene3dViewLost(const Scene3dView *v) {
  return v != NULL && scene3dGpuLost(v->gpu);
}

bool scene3dViewDeviceReady(SDL_GPUDevice *device, int samples) {
  return scene3dGpuSharedMade(device, samples);
}

bool scene3dViewDeviceBuilding(SDL_GPUDevice *device, int samples) {
  return scene3dGpuSharedBuilding(device, samples);
}

Scene3dGpuMaking *scene3dViewMakingBegin(SDL_GPUDevice *device, int samples) {
  return scene3dGpuMakingBegin(device, samples);
}

int scene3dViewDefaultSamples(void) {
  return VIEW_MSAA;
}

/* What a view's maker makes it from. */
typedef struct ViewMakerArg {
  SDL_GPUDevice *device;
  SDL_Renderer  *renderer;
  int            samples;
} ViewMakerArg;

static void *viewMakerMake(void *arg, SDL_AtomicInt *callOff) {
  const ViewMakerArg *a = (const ViewMakerArg *)arg;
  (void)callOff;
  return scene3dViewCreateSamples(a->device, a->renderer, a->samples);
}

static void viewMakerDrop(void *made, void *arg) {
  (void)arg;
  scene3dViewDestroy((Scene3dView *)made);
}

Scene3dMaker *scene3dViewMakerStart(SDL_GPUDevice *device,
                                    SDL_Renderer *renderer, int samples,
                                    const char *name) {
  ViewMakerArg a;
  a.device = device;
  a.renderer = renderer;
  a.samples = samples;
  return scene3dMakerStart(name, viewMakerMake, viewMakerDrop, &a, sizeof a);
}

int scene3dViewSkinFiles(const Scene3dView *v) {
  return v != NULL ? scene3dSkinFileCount(v->skin) : 0;
}

void scene3dViewWarmSkinFile(Scene3dView *v, int index) {
  if (v != NULL) {
    scene3dSkinWarmFile(v->skin, index);
  }
}

void scene3dViewPrepareImages(Scene3dView *v) {
  if (v != NULL) {
    viewSyncGroundImages(v);
  }
}

unsigned scene3dViewChunkBuilds(const Scene3dView *v) {
  return v != NULL ? v->chunkBuilds : 0u;
}

void scene3dViewKeep(const Scene3dView *v, Scene3dViewKept *out) {
  if (out == NULL) return;
  memset(out, 0, sizeof *out);
  if (v == NULL) return;
  out->have = true;
  out->camera = v->camera;
  out->haveLast = v->haveLast;
  out->lastX = v->lastX;
  out->lastZ = v->lastZ;
  out->lastHeading = v->lastHeading;
  out->zoom = v->zoom;
  out->topDown = v->topDown;
  out->topDownX = v->topDownX;
  out->topDownZ = v->topDownZ;
  out->topDownDistance = v->topDownDistance;
  out->topDownLooks = v->topDownLooks;
  out->world = v->world;
  out->paused = v->paused;
  out->clock = v->clock;
  out->entityClock = scene3dEntitiesClockIn(v->entities);
}

void scene3dViewCarryOn(Scene3dView *v, const Scene3dViewKept *kept) {
  if (v == NULL || kept == NULL || !kept->have) return;
  /* The camera's own state, still asking this view's ground and entity
     builder and not the old one's. */
  const struct Scene3dGroundSeen *ground = v->camera.ground;
  struct Scene3dEntityState *entities = v->camera.entities;
  v->camera = kept->camera;
  v->camera.ground = ground;
  v->camera.entities = entities;
  v->haveLast = kept->haveLast;
  v->lastX = kept->lastX;
  v->lastZ = kept->lastZ;
  v->lastHeading = kept->lastHeading;
  v->zoom = kept->zoom;
  v->topDown = kept->topDown;
  v->topDownX = kept->topDownX;
  v->topDownZ = kept->topDownZ;
  v->topDownDistance = kept->topDownDistance;
  v->topDownLooks = kept->topDownLooks;
  v->world = kept->world;
  v->paused = kept->paused;
  v->clock = kept->clock;
  if (kept->entityClock >= 1.0f) {
    scene3dEntitiesSetClockIn(v->entities, kept->entityClock);
  }
}

/* The view whose look's palette the process's palette is now
 * (scene3dGroundSetPalette and scene3dModelSetPalette, which the models built
 * outside a chunk and the effects' models are coloured from), NULL for none.
 * Each view takes it back before it draws, so a view of another skin, such
 * as the skin previewed in the Settings window, never leaves its palette for
 * the game's view to build in. Read and written on the thread that draws. */
static const Scene3dView *gPaletteView = NULL;

/* Makes the process's palette this view's look's, where another view's is
 * there. */
static void viewTakePalette(Scene3dView *v) {
  if (gPaletteView == v) {
    return;
  }
  scene3dGroundSetPalette(scene3dLookPalette(&v->look));
  scene3dModelSetPalette(scene3dLookPalette(&v->look));
  gPaletteView = v;
}

void scene3dViewDestroy(Scene3dView *v) {
  if (v == NULL) {
    return;
  }
  if (gPaletteView == v) {
    gPaletteView = NULL;
  }
  if (v->gpu != NULL) {
    /* The 2D renderer may still hold drawing that reads the target. */
    SDL_FlushRenderer(v->renderer);
    viewDropTarget(v);
    viewDropSquarePictures(v);
    if (v->seen != NULL) {
      viewDropChunks(v);
    }
    viewDropModels(v);
    if (v->hoverMesh != NULL) scene3dGpuMeshDestroy(v->gpu, v->hoverMesh);
    if (v->hoverFaintMesh != NULL) {
      scene3dGpuMeshDestroy(v->gpu, v->hoverFaintMesh);
    }
    if (v->outlineMesh != NULL) scene3dGpuMeshDestroy(v->gpu, v->outlineMesh);
    if (v->bubbleMesh != NULL) scene3dGpuMeshDestroy(v->gpu, v->bubbleMesh);
    if (v->gunsightMesh != NULL) scene3dGpuMeshDestroy(v->gpu, v->gunsightMesh);
    if (v->selfMesh != NULL) scene3dGpuMeshDestroy(v->gpu, v->selfMesh);
    viewDropBeams(v);
    if (v->atlasTex != NULL) scene3dGpuTextureDestroy(v->gpu, v->atlasTex);
    for (int i = 0; i < MAX_TANKS; i++) {
      scene3dGpuTextureDestroy(v->gpu, v->tankPicture[i]);
    }
    scene3dGpuSetEntities(v->gpu, NULL);
    scene3dGpuDestroy(v->gpu);
  }
  /* Its threads stop before anything they read goes. */
  scene3dGroundBuilderDestroy(v->builder);
  scene3dEntityStateDestroy(v->entities);
  scene3dSkinShareLetGo(v->share);
  scene3dMeshFree(&v->scratch);
  scene3dGroundImagesFree(&v->scratchImages);
  scene3dOverlayFree(&v->overlay);
  free(v->subMap);
  free(v->subHeights);
  free(v->windowMap);
  free(v->swampWater);
  free(v->marks);
  free(v->seen);
  free(v->reveal);
  free(v->litTexels);
  free(v);
}

/* How far in from its sides a tile's rect is, in sheet pixels. */
#define TILE_EDGE_IN (1.0f / 64.0f)

bool scene3dViewSetTileSheet(Scene3dView *v, const uint8_t *rgba, int width,
                             int height, const int posX[256],
                             const int posY[256], int scale) {
  if (v == NULL || rgba == NULL || width <= 0 || height <= 0 || scale < 1) {
    return false;
  }
  Scene3dVramKind vramWas = scene3dGpuVramUse(v->gpu, SCENE3D_VRAM_GROUND);
  Scene3dGpuTexture *tex = scene3dGpuTextureCreateAtlas(
      v->gpu, rgba, width, height, 16 * scale);
  scene3dGpuVramUse(v->gpu, vramWas);
  if (tex == NULL) {
    return false;
  }
  if (v->atlasTex != NULL) {
    scene3dGpuTextureDestroy(v->gpu, v->atlasTex);
  }
  v->atlasTex = tex;
  v->atlasGen++;

  const float tile = 16.0f * (float)scale;
  memset(&v->atlas, 0, sizeof v->atlas);
  for (int i = 0; i < 256; i++) {
    float x = (float)(posX[i] * scale);
    float y = (float)(posY[i] * scale);
    /* Index 0's place is the sheet's top left, which is also what an index
     * the table has no entry for reads as. Those keep their zero rect when
     * they would fall outside the sheet. */
    if (x + tile > (float)width || y + tile > (float)height) {
      continue;
    }
    /* The whole tile, in from its sides by a hair (TILE_EDGE_IN of a sheet
     * pixel) so that a square's far side never reads the next tile. Half a
     * pixel in would draw the tile's outer pixels half as wide as the rest,
     * and a pattern that runs across squares (the building's chequer) would
     * show a line of small checks along every side. The sampler takes the
     * nearest pixel and each tile has its own smaller sizes, so no wider
     * margin is needed. */
    v->atlas.tile[i].u0 = (x + TILE_EDGE_IN) / (float)width;
    v->atlas.tile[i].v0 = (y + TILE_EDGE_IN) / (float)height;
    v->atlas.tile[i].u1 = (x + tile - TILE_EDGE_IN) / (float)width;
    v->atlas.tile[i].v1 = (y + tile - TILE_EDGE_IN) / (float)height;
  }
  v->haveAtlas = true;
  viewDropChunks(v);
  return true;
}

void scene3dViewReset(Scene3dView *v) {
  if (v == NULL) {
    return;
  }
  viewDropChunks(v);
  v->lastHeights = NULL;
  v->heightsTold = false;
  v->outlinedStale = true;
  scene3dEntitiesResetIn(v->entities);
  v->camera.placed = false;
  v->camera.fireFollowed = false;
  v->haveLast = false;
  v->trackCount = 0;
  v->lastRenderNs = 0;
  v->lastBlackout = false;
}

void scene3dViewSetSlide(Scene3dView *v, float slide) {
  if (v != NULL) {
    scene3dCameraSetSlide(&v->camera, slide);
  }
}

float scene3dViewSlide(const Scene3dView *v) {
  return v != NULL ? v->camera.slide : 0.0f;
}

void scene3dViewLookHold(Scene3dView *v, bool held) {
  if (v != NULL) {
    scene3dCameraLookHold(&v->camera, held);
  }
}

void scene3dViewLookBy(Scene3dView *v, float yaw, float pitch) {
  if (v != NULL) {
    scene3dCameraLookBy(&v->camera, yaw, pitch);
  }
}

bool scene3dViewLookHeld(const Scene3dView *v) {
  return v != NULL && v->camera.lookHeld;
}

bool scene3dViewSelfSank(const Scene3dView *v) {
  if (v == NULL || v->lastRenderNs == 0 ||
      SDL_GetTicksNS() - v->lastRenderNs > VIEW_GAP_NS) {
    return false;
  }
  return scene3dEntitiesSelfSankIn(v->entities);
}

void scene3dViewLookKeep(Scene3dView *v, bool keep) {
  if (v != NULL) {
    scene3dCameraLookKeep(&v->camera, keep);
  }
}

void scene3dViewLookStay(Scene3dView *v, bool stay) {
  if (v != NULL) {
    scene3dCameraLookStay(&v->camera, stay);
  }
}

void scene3dViewSetOffTank(Scene3dView *v, bool off) {
  if (v != NULL) {
    scene3dCameraSetOffTank(&v->camera, off);
  }
}

void scene3dViewHoldFov(Scene3dView *v, float fov) {
  if (v != NULL) {
    scene3dCameraHoldFov(&v->camera, fov);
  }
}

void scene3dViewSetFocus(Scene3dView *v, float mapX, float mapY,
                         float heading) {
  if (v == NULL) {
    return;
  }
  v->haveFocus = true;
  v->focusX = mapX;
  v->focusZ = mapY;
  v->focusHeading = heading;
}

void scene3dViewClearFocus(Scene3dView *v) {
  if (v != NULL) {
    v->haveFocus = false;
  }
}

void scene3dViewSetHoverSquare(Scene3dView *v, int mapX, int mapY) {
  if (v == NULL) {
    return;
  }
  if (mapX < 0 || mapY < 0 || mapX >= MAP_ARRAY_SIZE ||
      mapY >= MAP_ARRAY_SIZE) {
    v->hoverX = v->hoverY = -1;
  } else {
    v->hoverX = mapX;
    v->hoverY = mapY;
  }
}

void scene3dViewSetHoverFaint(Scene3dView *v, bool faint) {
  if (v != NULL) {
    v->hoverFaint = faint;
  }
}

void scene3dViewSetLookAngles(Scene3dView *v, float yaw, float pitch) {
  if (v != NULL && isfinite(yaw) && isfinite(pitch)) {
    v->camera.lookYaw = yaw;
    v->camera.lookPitch = pitch;
  }
}

void scene3dViewSetLens(Scene3dView *v, float share) {
  if (v != NULL) {
    v->camera.lens = (share > 0.0f && share < 1.0f) ? share : 0.0f;
  }
}

void scene3dViewSetGunsightShown(Scene3dView *v, bool shown) {
  if (v != NULL) {
    v->sightHidden = !shown;
  }
}

void scene3dViewCameraPutBack(Scene3dView *v, const Scene3dCamera *saved) {
  if (v != NULL && saved != NULL) {
    scene3dPhotoCameraPutBack(&v->camera, saved);
  }
}

struct Scene3dViewShot *scene3dViewShotStart(Scene3dView *v) {
  if (v == NULL || v->target == NULL || !v->haveLast) {
    return NULL;
  }
  return (struct Scene3dViewShot *)scene3dGpuTargetReadStart(v->gpu,
                                                             v->target);
}

int scene3dViewShotPoll(Scene3dView *v, struct Scene3dViewShot *shot,
                        uint8_t **rgba, int *width, int *height) {
  Scene3dGpuRead *read = (Scene3dGpuRead *)shot;
  if (v == NULL || read == NULL || rgba == NULL) {
    return -1;
  }
  int w = scene3dGpuReadWidth(read), h = scene3dGpuReadHeight(read);
  if (w < 1 || h < 1) {
    return -1;
  }
  int ready = scene3dGpuReadPoll(v->gpu, read, NULL);
  if (ready != 1) {
    return ready;
  }
  uint8_t *pixels = malloc((size_t)w * (size_t)h * 4);
  if (pixels == NULL) {
    return -1;
  }
  int done = scene3dGpuReadPoll(v->gpu, read, pixels);
  if (done != 1) {
    free(pixels);
    return done;
  }
  *rgba = pixels;
  if (width != NULL) *width = w;
  if (height != NULL) *height = h;
  return 1;
}

void scene3dViewShotDrop(Scene3dView *v, struct Scene3dViewShot *shot) {
  if (shot != NULL) {
    scene3dGpuReadDrop(v != NULL ? v->gpu : NULL, (Scene3dGpuRead *)shot);
  }
}

/* ---- the target ---- */

/* A target's colour image as a texture of the view's 2D renderer. */
static SDL_Texture *viewWrapTarget(Scene3dView *v, Scene3dGpuTarget *target,
                                   int width, int height) {
  SDL_PropertiesID props = SDL_CreateProperties();
  SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER,
                         scene3dGpuTargetColourTexture(target));
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER,
                        SDL_PIXELFORMAT_RGBA32);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER,
                        SDL_TEXTUREACCESS_STATIC);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, width);
  SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, height);
  SDL_Texture *tex = SDL_CreateTextureWithProperties(v->renderer, props);
  SDL_DestroyProperties(props);
  if (tex == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d view: wrap target: %s",
                 SDL_GetError());
  }
  return tex;
}

static bool viewEnsureTarget(Scene3dView *v, int width, int height) {
  if (v->target != NULL && v->targetW == width && v->targetH == height) {
    return true;
  }
  /* Anything the 2D renderer has queued against the old picture is handed
   * to the GPU before the picture goes. */
  SDL_FlushRenderer(v->renderer);
  viewDropTarget(v);
  v->target = scene3dGpuTargetCreate(v->gpu, width, height);
  if (v->target == NULL) {
    return false;
  }
  v->targetTex = viewWrapTarget(v, v->target, width, height);
  if (v->targetTex == NULL) {
    viewDropTarget(v);
    return false;
  }
  SDL_SetTextureBlendMode(v->targetTex, SDL_BLENDMODE_NONE);
  v->targetW = width;
  v->targetH = height;
  return true;
}

/* ---- models ---- */

/* Every ViewShared in the process, and the lock over the list, which is
 * the process's whatever window or thread a view draws on. What is in one
 * is used on the thread that draws, as every view that holds it is. */
static ViewShared *gViewShared = NULL;

static SDL_Mutex *viewSharedLock(void) {
  static SDL_Mutex   *lock = NULL;
  static SDL_SpinLock making = 0;
  SDL_LockSpinlock(&making);
  if (lock == NULL) {
    lock = SDL_CreateMutex();
  }
  SDL_UnlockSpinlock(&making);
  return lock;
}

/* The look a view's models are built in, as a number: the palette and the
 * boat's deck (see ViewShared). */
static uint32_t viewLookStamp(const Scene3dView *v) {
  const Scene3dPalette *palette = scene3dLookPalette(&v->look);
  const float deck = v->look.points.boatDeck;
  uint32_t h = 2166136261u;
  const uint8_t *bytes = (const uint8_t *)&deck;
  for (size_t i = 0; i < sizeof deck; i++) {
    h = (h ^ bytes[i]) * 16777619u;
  }
  h = (h ^ (palette != NULL ? 1u : 0u)) * 16777619u;
  if (palette != NULL) {
    bytes = (const uint8_t *)palette;
    for (size_t i = 0; i < sizeof *palette; i++) {
      h = (h ^ bytes[i]) * 16777619u;
    }
  }
  return h;
}

/* The models and textures the view draws with, held now where they are not:
 * those of its skin and look on its device, made empty where no other view
 * has them. NULL with no memory. */
static ViewShared *viewShared(Scene3dView *v) {
  if (v->shared != NULL) {
    return v->shared;
  }
  uint32_t stamp = viewLookStamp(v);
  SDL_Mutex *lock = viewSharedLock();
  ViewShared *s;
  SDL_LockMutex(lock);
  for (s = gViewShared; s != NULL; s = s->next) {
    if (s->share == v->share && s->device == v->device && s->stamp == stamp) {
      break;
    }
  }
  if (s == NULL) {
    s = calloc(1, sizeof *s);
    if (s != NULL) {
      s->share = v->share;
      s->device = v->device;
      s->stamp = stamp;
      s->next = gViewShared;
      gViewShared = s;
    }
  }
  if (s != NULL) {
    s->holders++;
  }
  SDL_UnlockMutex(lock);
  v->shared = s;
  return s;
}

/* Lets go of the models and textures the view holds, destroying them where
 * it was the last view to hold them. Its chunks drawn with their textures
 * are built again, since those may go with another view. A view lets go of
 * these before its skin's share. */
static void viewLetGoShared(Scene3dView *v) {
  ViewShared *s = v->shared;
  if (s == NULL) {
    return;
  }
  v->shared = NULL;
  for (int i = 0; i < SCENE3D_CHUNK_COUNT; i++) {
    if (v->chunkImages[i] != NULL || v->subImages[i] != NULL) {
      viewDropChunks(v);
      break;
    }
  }
  SDL_Mutex *lock = viewSharedLock();
  bool last;
  SDL_LockMutex(lock);
  last = --s->holders <= 0;
  if (last) {
    for (ViewShared **at = &gViewShared; *at != NULL; at = &(*at)->next) {
      if (*at == s) {
        *at = s->next;
        break;
      }
    }
  }
  SDL_UnlockMutex(lock);
  if (!last) {
    return;
  }
  for (int i = 0; i < s->modelCount; i++) {
    scene3dGpuMeshDestroy(v->gpu, s->models[i].mesh);
  }
  for (int i = 0; i < s->textureCount; i++) {
    scene3dGpuTextureDestroy(v->gpu, s->textures[i].texture);
    scene3dGpuTextureDestroy(v->gpu, s->textures[i].normal);
    scene3dGpuTextureDestroy(v->gpu, s->textures[i].finish);
  }
  free(s);
}

/* The GPU texture of a skin file's image, made the first time a model from
 * that file is built and kept for every other, and for every view that
 * shares the models. NULL where it cannot be made, and the model is then
 * drawn in its vertex colours. */
static const ViewTexture *viewTexture(Scene3dView *v,
                                      const Scene3dSkinImage *image) {
  ViewShared *s = viewShared(v);
  if (s == NULL) {
    return NULL;
  }
  for (int i = 0; i < s->textureCount; i++) {
    if (s->textures[i].id == image->id) {
      return &s->textures[i];
    }
  }
  if (s->textureCount >= VIEW_MAX_TEXTURES) {
    return NULL;
  }
  ViewTexture *t = &s->textures[s->textureCount++];
  /* Remembered even where it could not be made, so it is not tried for
   * every colour. A map that cannot be made leaves the model drawn without
   * it. */
  memset(t, 0, sizeof *t);
  t->id = image->id;
  Scene3dVramKind vramWas = scene3dGpuVramUse(v->gpu, SCENE3D_VRAM_SKIN);
  t->texture = scene3dGpuTextureCreateModel(v->gpu, image->rgba, image->width,
                                            image->height);
  if (t->texture != NULL && image->normal != NULL) {
    t->normal = scene3dGpuTextureCreateModel(v->gpu, image->normal,
                                             image->width, image->height);
  }
  if (t->texture != NULL && image->finish != NULL) {
    t->finish = scene3dGpuTextureCreateModel(v->gpu, image->finish,
                                             image->width, image->height);
  }
  scene3dGpuVramUse(v->gpu, vramWas);
  t->normalScale = image->normalScale;
  return t;
}

/* Puts a texture's maps on a draw, or takes them off for NULL. */
static void viewDrawMaps(Scene3dGpuDraw *draw, const ViewTexture *maps) {
  draw->normalMap = maps != NULL ? maps->normal : NULL;
  draw->finishMap = maps != NULL ? maps->finish : NULL;
  draw->normalScale = maps != NULL ? maps->normalScale : 0.0f;
}

/* Uploads what a chunk build put beside the chunk's own mesh into the
 * chunk's meshes of models with images, reusing those it has, and finds each
 * one's texture. A chunk with none left gives up what it had. With hash,
 * each built mesh's hash, a mesh whose hash and image are those of the one
 * already in its place is not uploaded again; prepared, which may be NULL,
 * holds what was worked out for each upload, used up here. */
static void viewSetChunkImages(Scene3dView *v, ViewChunkImages **slot,
                               const Scene3dGroundImages *built,
                               const uint64_t *hash, void **prepared) {
  if (built->count == 0) {
    viewDropChunkImages(v, slot);
    return;
  }
  if (*slot == NULL) {
    *slot = calloc(1, sizeof **slot);
    if (*slot == NULL) {
      return;
    }
  }
  ViewChunkImages *images = *slot;
  int kept = 0;
  for (int i = 0; i < built->count; i++) {
    Scene3dSkinImage image;
    Scene3dGpuMesh *mesh = kept < images->count ? images->mesh[kept] : NULL;
    Scene3dGpuMeshOrder *order =
        prepared != NULL ? (Scene3dGpuMeshOrder *)prepared[i] : NULL;
    if (prepared != NULL) {
      prepared[i] = NULL;
    }
    if (mesh != NULL && hash != NULL && images->hashKnown[kept] &&
        images->hash[kept] == hash[i] &&
        images->image[kept] == built->image[i]) {
      /* What it holds already. */
      scene3dGpuMeshOrderFree(order);
    } else if (mesh == NULL) {
      Scene3dVramKind vramWas = scene3dGpuVramUse(v->gpu, SCENE3D_VRAM_GROUND);
      mesh = scene3dGpuMeshCreateOrdered(v->gpu, &built->mesh[i], order);
      scene3dGpuVramUse(v->gpu, vramWas);
    } else if (!scene3dGpuMeshUpdateOrdered(v->gpu, mesh, &built->mesh[i],
                                            order)) {
      images->hashKnown[kept] = false;
      continue;
    }
    if (mesh == NULL) {
      continue;
    }
    images->mesh[kept] = mesh;
    images->image[kept] = built->image[i];
    images->hashKnown[kept] = hash != NULL;
    images->hash[kept] = hash != NULL ? hash[i] : 0;
    /* Where the image cannot be had or made, the models are drawn in their
     * vertex colours. */
    images->maps[kept] =
        scene3dSkinImageOf(v->skin, built->image[i], &image)
            ? viewTexture(v, &image)
            : NULL;
    images->texture[kept] =
        images->maps[kept] != NULL ? images->maps[kept]->texture : NULL;
    kept++;
  }
  for (int i = kept; i < images->count; i++) {
    scene3dGpuMeshDestroy(v->gpu, images->mesh[i]);
  }
  images->count = kept;
}

/* Draws a chunk's models with images after the chunk, as the chunk is drawn
 * but each with its own texture. */
static void viewDrawChunkImages(Scene3dView *v, const ViewChunkImages *images,
                                Scene3dGpuDraw *draw) {
  if (images == NULL) {
    return;
  }
  const Scene3dGpuTexture *chunkTexture = draw->texture;
  for (int i = 0; i < images->count; i++) {
    draw->mesh = images->mesh[i];
    draw->texture = images->texture[i];
    viewDrawMaps(draw, images->maps[i]);
    scene3dGpuFrameDraw(v->gpu, draw);
  }
  draw->texture = chunkTexture;
  viewDrawMaps(draw, NULL);
}

static uint32_t viewModelHash(uint8_t kind, uint8_t param,
                              const uint8_t rgba[4]) {
  uint32_t h = 2166136261u;
  const uint8_t key[6] = {kind, param, rgba[0], rgba[1], rgba[2], rgba[3]};
  for (int i = 0; i < 6; i++) {
    h = (h ^ key[i]) * 16777619u;
  }
  return h;
}

/* The model of a kind, param and colour from the table the view shares,
 * built and uploaded the first time any view that shares it asks for it.
 * NULL where it cannot be built or the table is full. */
static const ViewModel *viewModel(Scene3dView *v, uint8_t kind, uint8_t param,
                                  const uint8_t rgba[4]) {
  /* In the miniature look every model that has a fuller one is that. */
  param = (uint8_t)scene3dModelFullParam(
      (Scene3dModelKind)kind, param,
      v->look.style == SCENE3D_STYLE_MINIATURE);
  ViewShared *s = viewShared(v);
  if (s == NULL) {
    return NULL;
  }
  uint32_t at = viewModelHash(kind, param, rgba) % VIEW_MODEL_SLOTS;
  while (s->modelSlot[at] != 0) {
    const ViewModel *m = &s->models[s->modelSlot[at] - 1];
    if (m->kind == kind && m->param == param &&
        memcmp(m->rgba, rgba, 4) == 0) {
      return m;
    }
    at = (at + 1) % VIEW_MODEL_SLOTS;
  }
  if (s->modelCount >= VIEW_MAX_MODELS) {
    return NULL;
  }
  Scene3dSkinImage image;
  scene3dMeshClear(&v->scratch);
  if (scene3dSkinBuildImage(v->skin, &v->scratch, (Scene3dModelKind)kind,
                            param, rgba, &image) == SCENE3D_SKIN_FAILED) {
    return NULL;
  }
  const ViewTexture *maps = image.id != 0 ? viewTexture(v, &image) : NULL;
  Scene3dGpuTexture *tex = maps != NULL ? maps->texture : NULL;
  Scene3dVramKind vramWas = scene3dGpuVramUse(v->gpu, SCENE3D_VRAM_MODELS);
  Scene3dGpuMesh *mesh = scene3dGpuMeshCreate(v->gpu, &v->scratch);
  scene3dGpuVramUse(v->gpu, vramWas);
  if (mesh == NULL) {
    return NULL;
  }
  ViewModel *m = &s->models[s->modelCount++];
  s->modelSlot[at] = (uint16_t)s->modelCount;
  memset(m, 0, sizeof *m);
  m->kind = kind;
  m->param = param;
  memcpy(m->rgba, rgba, 4);
  m->mesh = mesh;
  m->texture = tex;
  m->maps = maps;
  if (tex != NULL) {
    scene3dGltfTrackAdvance(&v->scratch, m->advance);
  }
  m->gun = scene3dMeshGunPivot(&v->scratch, &m->gunPivot[0], &m->gunPivot[1]);
  m->turret = scene3dMeshTurret(&v->scratch, m->turretPivot);
  return m;
}

/* Tells the entity builder where things go on the models, the look's
 * points, with where the barrel of the tank it draws turns about, from that
 * model's gun parts: a model with none is never raised. Built here if no
 * tank has been drawn yet. */
static void viewTellPoints(Scene3dView *v) {
  Scene3dFixedPoints points = v->look.points;
  const ViewModel *tank =
      viewModel(v, SCENE3D_MODEL_TANK, 0, kScene3dColourSelf);
  if (tank != NULL) {
    points.gunTurns = tank->gun;
    if (tank->gun) {
      points.gunPivotHeight = tank->gunPivot[0];
      points.gunPivotAhead = tank->gunPivot[1];
    }
  }
  /* Which of the tank's models, on land and on a boat, has a turret: a tank
     drawn with one may keep its hull to the way it travels
     (scene3dEntitiesSetTurretsIn). */
  {
    const ViewModel *boat =
        viewModel(v, SCENE3D_MODEL_TANK_BOAT, 0, kScene3dColourSelf);
    scene3dEntitiesSetTurretsIn(v->entities, tank != NULL && tank->turret,
                                boat != NULL && boat->turret);
  }
  /* And how high a wreck's top half lies once it has come down: measured
     once for the skin and look. */
  if (v->topRest == 0.0f || v->topRestStyle != (int)v->look.style) {
    float rest = scene3dSkinTopRest(
        v->skin, v->look.style == SCENE3D_STYLE_MINIATURE);
    v->topRest = rest > 0.0f ? rest : -1.0f; /* -1: not to be had */
    v->topRestStyle = (int)v->look.style;
  }
  if (v->topRest > 0.0f) points.topRest = v->topRest;
  scene3dEntitiesSetPointsIn(v->entities, &points);
}

/* How many models the table the view shares holds: one more after a model
 * was built and not found there. */
static int viewModelCount(const Scene3dView *v) {
  return v->shared != NULL ? v->shared->modelCount : 0;
}

/* Builds the effects' models a game at this quality may place, before it
 * places them: a few in each frame, from the first frame of a game and again
 * from the first after the quality, the skin or the models change, so that an
 * explosion's first stages and what it throws are never built in the middle
 * of a fight. One drawn before its turn here is built then, as any model
 * is. */
static void viewBuildAhead(Scene3dView *v) {
  bool bursts = scene3dSkinBursts(v->skin);
  if (v->aheadCount == 0 || !scene3dDetailSame(&v->aheadDetail, &v->detail) ||
      v->aheadBursts != bursts) {
    scene3dEntitiesSetSkinBurstsIn(v->entities, bursts);
    v->aheadCount = scene3dEntitiesEffectModelsForIn(
        v->entities, &v->detail, v->ahead, SCENE3D_EFFECT_MODELS_MAX);
    if (v->aheadCount > SCENE3D_EFFECT_MODELS_MAX) {
      v->aheadCount = SCENE3D_EFFECT_MODELS_MAX;
    }
    v->aheadDetail = v->detail;
    v->aheadBursts = bursts;
    v->aheadDone = 0;
  }
  Uint64 began = SDL_GetTicksNS();
  for (int n = 0; n < VIEW_AHEAD_A_FRAME && v->aheadDone < v->aheadCount;
       n++) {
    const Scene3dModelKey *k = &v->ahead[v->aheadDone++];
    viewModel(v, k->kind, k->param, k->rgba);
    if (!v->steady && SDL_GetTicksNS() - began > VIEW_AHEAD_NS) {
      break;
    }
  }
  /* In the miniature look the fuller tanks, on land and on a boat, in every
   * colour a tank is drawn in, once the effects are built: one a frame, so
   * that none is built when a tank first comes into sight. */
  if (v->look.style == SCENE3D_STYLE_MINIATURE &&
      v->aheadDone >= v->aheadCount) {
    static const uint8_t kinds[2] = {SCENE3D_MODEL_TANK,
                                     SCENE3D_MODEL_TANK_BOAT};
    int colours = v->havePlayerRgba ? MAX_TANKS : 3;
    int had = viewModelCount(v);
    for (int c = 0; c < colours && viewModelCount(v) == had; c++) {
      const uint8_t *rgba = v->havePlayerRgba ? v->playerRgba[c]
                            : c == 0          ? viewOwnColour(v)
                            : c == 1          ? kScene3dColourAlly
                                              : kScene3dColourEnemy;
      for (int k = 0; k < 2 && viewModelCount(v) == had; k++) {
        viewModel(v, kinds[k], 0, rgba);
      }
    }
    /* Then the builder in each pose and under his parachute, and the empty
     * boat a tank's sinks on, which are drawn in the plain colour. */
    for (int k = 0; k <= SCENE3D_BUILDER_POSES && viewModelCount(v) == had;
         k++) {
      viewModel(v,
                k < SCENE3D_BUILDER_POSES ? SCENE3D_MODEL_BUILDER
                                          : SCENE3D_MODEL_BUILDER_CHUTE,
                (uint8_t)(k < SCENE3D_BUILDER_POSES ? k : 0),
                kScene3dColourPlain);
    }
    if (viewModelCount(v) == had) {
      viewModel(v, SCENE3D_MODEL_BOAT, 0, kScene3dColourPlain);
    }
  }
}

/* Who builds the pillboxes, bases, boats and mines of the view's ground: the
 * skin while it has a provider, and in the miniature look the built-in's
 * fuller models for whatever the skin does not give. Otherwise the ground
 * builds its own. */
static void viewSupplyChunkModels(Scene3dView *v) {
  bool have = scene3dSkinHasProvider(v->skin);
  scene3dGroundSeenSetModels(v->seen,
                             v->look.style == SCENE3D_STYLE_MINIATURE
                                 ? scene3dSkinBuildModelFull
                             : have ? scene3dSkinBuildModel
                                    : NULL,
                             v->skin);
}

/* Lets go of the table of models and the textures they are drawn with, for
 * a new skin or look: the next model wanted takes those of the skin and look
 * then. */
static void viewDropModels(Scene3dView *v) {
  viewLetGoShared(v);
  v->topRest = 0.0f;
  /* What was built ahead may not be there for the next. */
  v->aheadDone = 0;
}

void scene3dViewSetSkinModels(Scene3dView *v,
                              const Scene3dSkinProvider *provider,
                              uint64_t share) {
  if (v == NULL) {
    if (provider != NULL && provider->drop != NULL) {
      provider->drop(provider->ctx);
    }
    return;
  }
  Scene3dSkinShare *now = scene3dSkinShareHold(share, provider);
  if (now == NULL) {
    return;
  }
  /* The models and textures go first, and the chunks, which the ground's
   * builder may still be building through the skin before. */
  viewDropModels(v);
  viewDropChunks(v);
  scene3dSkinShareLetGo(v->share);
  v->share = now;
  v->skin = scene3dSkinShareSkin(now);
  /* A skin this view alone holds is given this view's look now; one other
   * views hold already has theirs, which is the same skin's look and comes to
   * this view with its next scene3dViewSetLook. */
  if (scene3dSkinShareHolders(now) == 1) {
    scene3dSkinSetPalette(v->skin, scene3dLookPalette(&v->look));
    scene3dSkinSetBoatDeck(v->skin, v->look.points.boatDeck);
  }
  /* The pillboxes, bases, boats and mines are built into the ground's
   * chunks, and through the skin only while it has a provider or in the
   * miniature look, so a view with neither builds the ground's own. */
  viewSupplyChunkModels(v);
  v->modelsGen++;
  /* Its images for the ground come through the same provider, read before
   * the next chunk is built. */
  v->groundImagesStale = true;
}

void scene3dViewReadSkinImages(Scene3dView *v) {
  if (v != NULL) {
    viewSyncGroundImages(v);
  }
}

/* The kinds of tree the skin's forests pick between
 * (scene3dSkinTreeSlots), with SCENE3D_TREE_SINGLE where its look plants
 * one tree to a square (TreePlanting Single). */
static int viewTreeSlots(const Scene3dView *v, uint32_t *given) {
  int slots = scene3dSkinTreeSlots(v->skin, given);
  if (v->look.treeByTile) slots |= SCENE3D_TREE_BY_TILE;
  return v->look.treeSingle ? slots | SCENE3D_TREE_SINGLE : slots;
}

void scene3dViewSetLook(Scene3dView *v, const Scene3dLook *look) {
  Scene3dLook now;
  if (v == NULL) {
    return;
  }
  if (look != NULL) {
    now = *look;
  } else {
    scene3dLookBuiltIn(&now);
  }
  if (scene3dLookSame(&now, &v->look)) {
    return;
  }
  if (now.landing != v->look.landing) {
    /* The craft's models are built ahead for a craft, and the parachute's
     * for a parachute. */
    v->aheadCount = 0;
  }
  v->look = now;
  v->lookOwn = !scene3dLookIsBuiltIn(&v->look);
  /* How a builder lands. */
  scene3dEntitiesSetLandingIn(v->entities, v->look.landing);
  /* And where the water's surface and a river's bed lie. */
  scene3dEntitiesSetWaterIn(v->entities, v->look.ground.seaDrop,
                            v->look.ground.riverBedDepth);
  /* And what of the world's small happenings the skin turns off. */
  scene3dEntitiesSetAliveOffIn(v->entities, v->look.aliveOff);
  /* And whether a tank rides up on a base. */
  scene3dEntitiesSetBaseRiseIn(v->entities, v->look.baseRise);
  v->modelsGen++;
  /* The look of the world: the miniature one builds its own buildings,
   * ground and trees into the chunks, and the fuller models. */
  viewSupplyChunkModels(v);
  if (scene3dGroundSeenSetMiniature(
          v->seen, v->look.style == SCENE3D_STYLE_MINIATURE)) {
    viewDropChunks(v);
  }
  /* The palette is in the chunks' vertices too, and in the felled trees the
   * models are built with outside the chunks. */
  gPaletteView = NULL;
  viewTakePalette(v);
  if (scene3dGroundSeenSetPalette(v->seen, scene3dLookPalette(&v->look))) {
    viewDropChunks(v);
  }
  /* And in the effects: the entity builder colours its dust, smoke and
   * marks from it as it builds, and the effects' models are built in it,
   * so those built so far are built again. The list built ahead holds the
   * effects' colours too, so it is worked out again in the new ones. */
  scene3dEntitiesSetPaletteIn(v->entities, scene3dLookPalette(&v->look));
  viewDropModels(v);
  v->aheadCount = 0;
  /* And in the skin's trees' colour classes, which are read again. */
  scene3dSkinSetPalette(v->skin, scene3dLookPalette(&v->look));
  /* And the rules its buildings are laid out by. */
  if (scene3dGroundSeenSetBuildings(v->seen,
                                    scene3dLookBuildings(&v->look))) {
    viewDropChunks(v);
  }
  /* And how its ground cover grows. */
  if (scene3dGroundSeenSetCover(v->seen, scene3dLookCover(&v->look))) {
    viewDropChunks(v);
  }
  /* And which built-in trees stand in its forests. */
  if (scene3dGroundSeenSetTrees(v->seen, v->look.trees,
                                viewTreeSlots(v, NULL))) {
    viewDropChunks(v);
  }
  /* How the ground's images repeat is the drawer's alone. */
  viewSetGroundRepeats(v);
  /* Where things are put on the models: the entity builder places the
   * flash, the aerial and the smoke by them, and the skin stands its tank on
   * its boat by the deck's height, so the tanks on boats built so far are
   * built again. The beams read them as they are drawn. */
  scene3dEntitiesSetPointsIn(v->entities, &v->look.points);
  if (scene3dSkinBoatDeck(v->skin) != v->look.points.boatDeck) {
    scene3dSkinSetBoatDeck(v->skin, v->look.points.boatDeck);
    viewDropModels(v);
    /* The chunks hold the textures of the models built into them, which
       are gone with the models. */
    viewDropChunks(v);
  }
  /* The ground's colours are in its chunks' vertices, so a change of them
   * builds every chunk again. The sky, light and haze are the frame's, and
   * the next frame has them. */
  if (scene3dGroundSeenSetColours(v->seen, scene3dLookGround(&v->look))) {
    viewDropChunks(v);
  }
}

/* ---- the ground ---- */

/* A sum over the heights that changes when they do. */
static uint32_t viewHeightsSum(const uint8_t *heights) {
  uint32_t sum = 2166136261u;
  if (heights != NULL) {
    for (int i = 0; i < MAP_ARRAY_SIZE * MAP_ARRAY_SIZE; i++) {
      sum = (sum ^ heights[i]) * 16777619u;
    }
  }
  return sum;
}

/* ---- the bases' flags ---- */

/* The squares whose tiles are a base's, up to SCENE3D_FLAGS_BASES. */
static void viewFlagsFindBases(Scene3dView *v, const OverviewMap *om) {
  int n = 0;
  for (int x = 0; x < MAP_ARRAY_SIZE && n < SCENE3D_FLAGS_BASES; x++) {
    for (int y = 0; y < MAP_ARRAY_SIZE && n < SCENE3D_FLAGS_BASES; y++) {
      if (scene3dGroundBaseColour(om->tile[x][y], NULL)) {
        v->flagSquares[n][0] = (uint8_t)x;
        v->flagSquares[n][1] = (uint8_t)y;
        n++;
      }
    }
  }
  v->flagSquareCount = n;
}

/* Hands the ground's record the host's colours for the pillboxes and bases
 * with the held bases' colours in place of theirs. A chunk whose colours
 * change is built again. */
static void viewApplyItemColours(Scene3dView *v) {
  Scene3dGroundItemColour items[SCENE3D_GROUND_ITEM_COLOURS];
  int n = v->hostItemCount;
  memcpy(items, v->hostItems, sizeof(items[0]) * (size_t)n);
  for (int h = 0; h < v->heldCount; h++) {
    int at = 0;
    while (at < n && (items[at].mx != v->heldSquares[h][0] ||
                      items[at].my != v->heldSquares[h][1])) {
      at++;
    }
    if (at == n) {
      if (n >= SCENE3D_GROUND_ITEM_COLOURS) {
        continue;
      }
      n++;
    }
    items[at].mx = v->heldSquares[h][0];
    items[at].my = v->heldSquares[h][1];
    memcpy(items[at].rgba, v->heldRgba[h], 4);
  }
  scene3dGroundSeenSetItemColours(v->seen, items, n, v->dirty);
}

/* How far the flag of the base model the chunks are built with comes down,
 * measured again when the models or who builds them change. */
static float viewFlagDrop(Scene3dView *v) {
  Scene3dGroundModelFn fn = v->seen->modelFn;
  if (v->flagDropKnown && v->flagDropGen == v->modelsGen &&
      v->flagDropFn == fn) {
    return v->flagDrop;
  }
  uint8_t rgba[4];
  Scene3dMesh base;
  bool built;
  scene3dGroundBaseColour(BASE_NEUTRAL, rgba);
  scene3dMeshInit(&base);
  built = fn != NULL
              ? fn(v->seen->modelCtx, &base, SCENE3D_MODEL_BASE, 0, rgba, NULL)
              : scene3dModelBuild(&base, SCENE3D_MODEL_BASE, 0, rgba);
  v->flagDrop = built ? scene3dFlagDropOf(&base) : 0.0f;
  scene3dMeshFree(&base);
  v->flagDropKnown = true;
  v->flagDropGen = v->modelsGen;
  v->flagDropFn = fn;
  return v->flagDrop;
}

/* Whether the host listed the base on (x, y) as dead. */
static bool viewBaseDead(const Scene3dView *v, int x, int y) {
  for (int i = 0; i < v->deadCount; i++) {
    if (v->deadSquares[i][0] == x && v->deadSquares[i][1] == y) return true;
  }
  return false;
}

/* The bases on the ground as the flags take them: each base's square, its
 * colour (the host's where it gave one), whether it is in sight, and
 * whether its flag is kept down: a dead base someone holds, while the look
 * lowers dead bases' flags. Returns how many. */
static int viewFlagBases(const Scene3dView *v, const OverviewMap *om,
                         Scene3dFlagBase *now) {
  int n = 0;
  for (int i = 0; i < v->flagSquareCount; i++) {
    int x = v->flagSquares[i][0], y = v->flagSquares[i][1];
    uint8_t tile = om->tile[x][y];
    Scene3dFlagBase *b = &now[n];
    if (!scene3dGroundBaseColour(tile, b->rgba)) {
      continue;
    }
    /* The host's colour for it where it gave one. */
    for (int k = 0; k < v->hostItemCount; k++) {
      if (v->hostItems[k].mx == x && v->hostItems[k].my == y) {
        memcpy(b->rgba, v->hostItems[k].rgba, 4);
      }
    }
    b->mx = (uint8_t)x;
    b->my = (uint8_t)y;
    b->live = !scene3dGroundIsRemembered(om->flags[x][y]);
    b->dead = !v->look.deadFlagsUp && tile != BASE_NEUTRAL &&
              viewBaseDead(v, x, y);
    n++;
  }
  return n;
}

/* Moves the bases' flags on by dt, starts those of bases that changed hands
 * or died in sight, holds the bases whose flags are coming down in the
 * colour they had, and tells the frame how far each flag is lowered, with
 * the full effects. With high effects no flag moves: a base changes colour
 * at once, and a dead base's flag is simply down. With fewer every flag is
 * up. */
static void viewFlagsStep(Scene3dView *v, const OverviewMap *om, float dt) {
  uint8_t squares[SCENE3D_FLAGS_DOWN][2];
  uint8_t rgba[SCENE3D_FLAGS_DOWN][4];
  Scene3dFlagBase now[SCENE3D_FLAGS_BASES];
  int held = 0;
  if (v->detail.effects >= SCENE3D_EFFECTS_FULL) {
    int n = viewFlagBases(v, om, now);
    scene3dFlagsStep(&v->flags, dt);
    scene3dFlagsSee(&v->flags, now, n);
    held = scene3dFlagsHeldIn(&v->flags, squares, rgba, SCENE3D_FLAGS_DOWN);
  } else if (v->flags.primed) {
    scene3dFlagsReset(&v->flags);
  }
  if (v->detail.effects == SCENE3D_EFFECTS_HIGH && v->deadCount > 0 &&
      !v->look.deadFlagsUp) {
    float down[SCENE3D_FLAGS_DOWN][4];
    int n = viewFlagBases(v, om, now);
    int count = scene3dFlagsKeptIn(now, n, viewFlagDrop(v), down,
                                   SCENE3D_FLAGS_KEPT);
    scene3dGpuSetFlagsDown(v->gpu, (const float (*)[4])down, count);
  }
  if (held != v->heldCount ||
      memcmp(squares, v->heldSquares, sizeof(squares[0]) * (size_t)held) !=
          0 ||
      memcmp(rgba, v->heldRgba, sizeof(rgba[0]) * (size_t)held) != 0) {
    memcpy(v->heldSquares, squares, sizeof(squares[0]) * (size_t)held);
    memcpy(v->heldRgba, rgba, sizeof(rgba[0]) * (size_t)held);
    v->heldCount = held;
    viewApplyItemColours(v);
  }
  if (scene3dFlagsMoving(&v->flags)) {
    float down[SCENE3D_FLAGS_DOWN][4];
    int count = scene3dFlagsDownIn(&v->flags, viewFlagDrop(v), down,
                                   SCENE3D_FLAGS_DOWN);
    scene3dGpuSetFlagsDown(v->gpu, (const float (*)[4])down, count);
  }
}

static void viewSyncGround(Scene3dView *v, const OverviewMap *om,
                           const uint8_t *heights) {
  /* The generation says when the memory changed. It restarts with a new
   * round and can then repeat a value already seen, so the comparison is
   * also made every so often regardless. */
  if (!scene3dGroundPaceDue(&v->pace, om->generation)) {
    return;
  }
  /* The ground sync compares tiles, and the heights under them can differ
   * from one map to the next with the tiles alike: every chunk is built
   * again when they do. */
  uint32_t sum = viewHeightsSum(heights);
  if (v->pace.synced && !v->heightsTold &&
      (sum != v->heightsSum || (heights != NULL) != v->hadHeights)) {
    viewDropChunks(v);
  }
  v->heightsTold = false;
  v->heightsSum = sum;
  v->hadHeights = heights != NULL;
  /* With the full effects a crater filling with water is built with the
     ground round it as it was, which the drawer plays the water coming in
     over. */
  scene3dGroundSeenSetFloods(v->seen,
                             v->detail.effects >= SCENE3D_EFFECTS_FULL);
  /* With ambient life on a swamp's reeds stand thick along the water and
     sway in the plain look too, which every chunk is built again for. */
  if (scene3dGroundSeenSetMarsh(v->seen, v->detail.ambient != 0)) {
    viewDropChunks(v);
  }
  /* And where the look draws a wet band along a shore, the ground beside
     water says how far it stands over it. */
  if (scene3dGroundSeenSetShoreBand(
          v->seen, scene3dLookShoreBandOfDetail(&v->look, &v->detail) > 0.0f)) {
    viewDropChunks(v);
  }
  scene3dGroundSync(v->seen, om, v->dirty);
  if (v->detail.effects >= SCENE3D_EFFECTS_HIGH) {
    viewFlagsFindBases(v, om);
  }
  scene3dRevealAim(v->reveal, om);
  scene3dGroundPaceDone(&v->pace, om->generation);
}

/* Whether chunks with nothing built yet are built on the ground builder's
 * threads, all but those under what the camera looks at
 * (viewStartFirstBuilds): with no build budget, in a view that goes by the
 * clock, and with threads to build on. A steady view builds them all here,
 * so every frame it draws has all its ground. */
static bool viewFirstBuildsAway(const Scene3dView *v) {
  return v->buildBudgetNs == 0 && !v->steady &&
         scene3dGroundBuilderThreads(v->builder) > 0;
}

/* The camera as scene3d_chunk_reach.h takes it. */
static void viewChunkReachCamera(const Scene3dView *v, const float forward[3],
                                 float drawReach,
                                 Scene3dChunkReachCamera *out) {
  memcpy(out->target, v->camera.target, sizeof out->target);
  memcpy(out->eye, v->camera.eye, sizeof out->eye);
  memcpy(out->forward, forward, sizeof out->forward);
  out->drawReach = drawReach;
  out->behind = VIEW_CHUNK_RADIUS;
  out->ring = VIEW_AHEAD_RING;
  out->hereReach = VIEW_HERE_REACH;
}

static Scene3dChunkReach viewChunkReachOf(const Scene3dChunkReachCamera *cam,
                                          int cx, int cy) {
  return scene3dChunkReachOf(cam, ((float)cx + 0.5f) * SCENE3D_CHUNK_SQUARES,
                             ((float)cy + 0.5f) * SCENE3D_CHUNK_SQUARES,
                             (float)SCENE3D_CHUNK_SQUARES);
}

/* Starts the first builds of the chunks with nothing built yet on the
 * ground builder's threads while it has room: the drawn ones nearest what
 * the camera looks at first, then those a chunk past the draw and behind
 * the eye, nearest first. Those under what the camera looks at are left to
 * viewChunkReady, which builds them here. */
static void viewStartFirstBuilds(Scene3dView *v, const OverviewMap *om,
                                 const uint8_t *heights,
                                 const Scene3dChunkReachCamera *cam) {
  int order[SCENE3D_CHUNK_COUNT];
  float key[SCENE3D_CHUNK_COUNT];
  int count = 0;
  Scene3dGroundStyle style = v->groundTiles ? SCENE3D_GROUND_STYLE_TILES
                                            : SCENE3D_GROUND_STYLE_PAINTED;
  for (int cy = 0; cy < SCENE3D_CHUNKS_ACROSS; cy++) {
    for (int cx = 0; cx < SCENE3D_CHUNKS_ACROSS; cx++) {
      int index = SCENE3D_CHUNK_INDEX(cx, cy);
      if (!v->dirty[index] || v->chunk[index] != NULL || v->building[index]) {
        continue;
      }
      Scene3dChunkReach reach = viewChunkReachOf(cam, cx, cy);
      if (reach != SCENE3D_CHUNK_SHOWN && reach != SCENE3D_CHUNK_AHEAD) {
        continue;
      }
      float dx = ((float)cx + 0.5f) * SCENE3D_CHUNK_SQUARES - cam->target[0];
      float dz = ((float)cy + 0.5f) * SCENE3D_CHUNK_SQUARES - cam->target[2];
      /* The drawn ones before any of the others. */
      float k = dx * dx + dz * dz +
                (reach == SCENE3D_CHUNK_AHEAD ? 1.0e6f : 0.0f);
      int at = count++;
      while (at > 0 && key[at - 1] > k) {
        order[at] = order[at - 1];
        key[at] = key[at - 1];
        at--;
      }
      order[at] = index;
      key[at] = k;
    }
  }
  for (int i = 0; i < count; i++) {
    int index = order[i];
    int cx = index % SCENE3D_CHUNKS_ACROSS, cy = index / SCENE3D_CHUNKS_ACROSS;
    if (!scene3dGroundBuilderStart(v->builder, v->seen, om,
                                   v->haveAtlas ? &v->atlas : NULL, heights,
                                   cx, cy, style, true)) {
      break;
    }
    v->building[index] = 1;
    v->dirty[index] = 0;
  }
}

/* Builds the chunk if it has nothing built yet, here and now, or, when it
 * is one to build again in this frame, starts it being built on the ground
 * builder's threads; and says whether there is anything of it to draw.
 * With a build budget (scene3dViewSetBuildBudget), a chunk with nothing
 * built yet is handed to the builder's threads while they have room, and
 * built here only while this frame's budget lasts. Without one, where
 * viewFirstBuildsAway, only a chunk under what the camera looks at (here)
 * is built here; any other waits for the threads (viewStartFirstBuilds). */
static bool viewChunkReady(Scene3dView *v, const OverviewMap *om,
                           const uint8_t *heights, int cx, int cy,
                           bool mayRebuild, bool here) {
  int index = SCENE3D_CHUNK_INDEX(cx, cy);
  Scene3dGroundStyle style = v->groundTiles ? SCENE3D_GROUND_STYLE_TILES
                                            : SCENE3D_GROUND_STYLE_PAINTED;
  bool first = v->dirty[index] && v->chunk[index] == NULL &&
               !v->building[index];
  if (v->chunk[index] == NULL && v->building[index]) {
    /* Its first build is on the builder's threads. */
    v->statWaiting++;
    return false;
  }
  if (first && !here && viewFirstBuildsAway(v)) {
    /* The threads had no room for it this frame. */
    v->statWaiting++;
    return false;
  }
  if (first && v->buildBudgetNs > 0 &&
      scene3dGroundBuilderThreads(v->builder) > 0 &&
      scene3dGroundBuilderStart(v->builder, v->seen, om,
                                v->haveAtlas ? &v->atlas : NULL, heights, cx,
                                cy, style, true)) {
    v->building[index] = 1;
    v->dirty[index] = 0;
    v->statWaiting++;
    return false;
  }
  if (first && v->buildBudgetNs > 0 && v->buildsThisFrame > 0 &&
      SDL_GetTicksNS() - v->buildFrameNs > v->buildBudgetNs) {
    /* Over this frame's budget: built in a later frame. */
    v->statWaiting++;
    return false;
  }
  if (first) {
    Uint64 builtFrom = SDL_GetTicksNS();
    v->buildsThisFrame++;
    scene3dMeshClear(&v->scratch);
    if (scene3dGroundBuilderBuildNow(v->builder, v->seen, &v->scratch,
                                     &v->scratchImages, om,
                                     v->haveAtlas ? &v->atlas : NULL, heights,
                                     cx, cy, style)) {
      uint64_t hash[SCENE3D_GROUND_IMAGES_MAX];
      for (int i = 0; i < v->scratchImages.count; i++) {
        hash[i] = scene3dGroundMeshHash(&v->scratchImages.mesh[i]);
      }
      Scene3dVramKind vramWas = scene3dGpuVramUse(v->gpu, SCENE3D_VRAM_GROUND);
      v->chunk[index] = scene3dGpuMeshCreate(v->gpu, &v->scratch);
      scene3dGpuVramUse(v->gpu, vramWas);
      v->chunkHash[index] = scene3dGroundMeshHash(&v->scratch);
      v->chunkHashKnown[index] = v->chunk[index] != NULL;
      viewSetChunkImages(v, &v->chunkImages[index], &v->scratchImages, hash,
                         NULL);
      v->dirty[index] = 0;
      v->chunkBuilds++;
      scene3dChimneySmokeSetChunk(
          &v->chimneys, index, (const float (*)[3])v->scratchImages.smoke,
          v->scratchImages.smokeCount);
      scene3dOverlayGroundChanged(&v->overlay, index);
    }
    v->countBuiltHere++;
    v->countBuiltHereNs += SDL_GetTicksNS() - builtFrom;
  } else if (v->dirty[index] && mayRebuild && !v->building[index] &&
             scene3dGroundBuilderStart(v->builder, v->seen, om,
                                       v->haveAtlas ? &v->atlas : NULL,
                                       heights, cx, cy, style, true)) {
    /* Changed again while it is built, it is built again after. */
    v->building[index] = 1;
    v->dirty[index] = 0;
  }
  return v->chunk[index] != NULL;
}

/* Uploads the chunks the ground builder has finished, in the order they
 * were started, until VIEW_TAKE_NS has gone, or with a build budget until
 * that much of the frame has; a mesh that came out the same as the one it
 * replaces is left as it is, and a chunk with nothing built yet gets its
 * first. A build that wanted a model the builder lacked, or ran out of
 * memory, leaves its chunk to be built again. */
static void viewTakeChunks(Scene3dView *v) {
  Uint64 began = SDL_GetTicksNS();
  Scene3dGroundBuilt *built;
  /* A steady view takes every build the last frame started, however long
     they take, and nothing that came sooner or later by the clock. */
  if (v->steady) {
    while (scene3dGroundBuilderBusy(v->builder) > 0) {
      SDL_DelayNS(100000);
    }
  }
  while ((built = scene3dGroundBuilderTake(v->builder)) != NULL) {
    int index = SCENE3D_CHUNK_INDEX(built->chunkX, built->chunkY);
    v->building[index] = 0;
    if (built->ok && v->chunk[index] == NULL) {
      Scene3dVramKind vramWas = scene3dGpuVramUse(v->gpu, SCENE3D_VRAM_GROUND);
      v->chunk[index] = scene3dGpuMeshCreateOrdered(
          v->gpu, &built->mesh, (Scene3dGpuMeshOrder *)built->meshPrepared);
      scene3dGpuVramUse(v->gpu, vramWas);
      built->meshPrepared = NULL;
      v->chunkHash[index] = built->meshHash;
      v->chunkHashKnown[index] = v->chunk[index] != NULL;
      if (v->chunk[index] == NULL) {
        v->dirty[index] = 1;
      } else {
        viewSetChunkImages(v, &v->chunkImages[index], &built->images,
                           built->imageHash, built->imagePrepared);
        v->chunkBuilds++;
        scene3dChimneySmokeSetChunk(&v->chimneys, index,
                                    (const float (*)[3])built->images.smoke,
                                    built->images.smokeCount);
        scene3dOverlayGroundChanged(&v->overlay, index);
      }
      v->buildsThisFrame++;
    } else if (!built->ok || v->chunk[index] == NULL) {
      v->dirty[index] = 1;
    } else {
      if (!v->chunkHashKnown[index] ||
          v->chunkHash[index] != built->meshHash) {
        v->chunkHashKnown[index] = scene3dGpuMeshUpdateOrdered(
            v->gpu, v->chunk[index], &built->mesh,
            (Scene3dGpuMeshOrder *)built->meshPrepared);
        v->chunkHash[index] = built->meshHash;
        built->meshPrepared = NULL;
      }
      viewSetChunkImages(v, &v->chunkImages[index], &built->images,
                         built->imageHash, built->imagePrepared);
      v->chunkBuilds++;
      scene3dChimneySmokeSetChunk(&v->chimneys, index,
                                  (const float (*)[3])built->images.smoke,
                                  built->images.smokeCount);
      scene3dOverlayGroundChanged(&v->overlay, index);
    }
    scene3dGroundBuilderGive(v->builder, built);
    v->countTaken++;
    Uint64 now = SDL_GetTicksNS();
    if (v->steady) {
      continue;
    }
    if (v->buildBudgetNs > 0 ? now - v->buildFrameNs > v->buildBudgetNs
                             : now - began > VIEW_TAKE_NS) {
      break;
    }
  }
  v->countTakenNs += SDL_GetTicksNS() - began;
}

/* Builds the chunks over substitute squares whose builds are out of date,
 * nearest what the camera looks at first, for as long as
 * VIEW_SUBSTITUTE_BUDGET_NS allows; chunks no longer under any substitute
 * give theirs up. Leaves out chunks the draw leaves out, as the map's own
 * rebuilds do. */
static void viewBuildSubstitutes(Scene3dView *v, const OverviewMap *om,
                                 const uint8_t *heights, float drawReach,
                                 const float forward[3]) {
  const Scene3dCamera *cam = &v->camera;
  int order[SCENE3D_CHUNK_COUNT];
  float dist[SCENE3D_CHUNK_COUNT];
  int wanted = 0;
  v->subWanted = 0;
  v->subBuilt = 0;
  v->subMs = 0.0f;
  /* A host that never gives substitutes, the game's own view, stops here. */
  if (!scene3dOverlayActive(&v->overlay) && !v->subHeld) {
    return;
  }
  v->subHeld = scene3dOverlayActive(&v->overlay);
  for (int index = 0; index < SCENE3D_CHUNK_COUNT; index++) {
    if (!v->overlay.used[index]) {
      v->overlay.stale[index] = 0;
      if (v->subChunk[index] != NULL) {
        scene3dGpuMeshDestroy(v->gpu, v->subChunk[index]);
        v->subChunk[index] = NULL;
      }
      viewDropChunkImages(v, &v->subImages[index]);
      continue;
    }
    if (!v->overlay.stale[index]) {
      continue;
    }
    int cx = index % SCENE3D_CHUNKS_ACROSS, cy = index / SCENE3D_CHUNKS_ACROSS;
    float mx = ((float)cx + 0.5f) * SCENE3D_CHUNK_SQUARES;
    float mz = ((float)cy + 0.5f) * SCENE3D_CHUNK_SQUARES;
    float dx = mx - cam->target[0], dz = mz - cam->target[2];
    float d = dx * dx + dz * dz;
    float along = (mx - cam->eye[0]) * forward[0] +
                  (0.0f - cam->eye[1]) * forward[1] +
                  (mz - cam->eye[2]) * forward[2];
    if (d > drawReach * drawReach || along < -VIEW_CHUNK_RADIUS) {
      continue;
    }
    int at = wanted++;
    while (at > 0 && dist[at - 1] > d) {
      order[at] = order[at - 1];
      dist[at] = dist[at - 1];
      at--;
    }
    order[at] = index;
    dist[at] = d;
  }
  v->subWanted = wanted;
  if (wanted == 0) {
    return;
  }
  if (v->subMap == NULL) {
    v->subMap = malloc(sizeof *v->subMap);
  }
  if (v->subHeights == NULL) {
    v->subHeights = malloc(MAP_ARRAY_SIZE * MAP_ARRAY_SIZE);
  }
  if (v->subMap == NULL || v->subHeights == NULL) {
    return;
  }
  Uint64 start = SDL_GetTicksNS();
  scene3dOverlayApply(&v->overlay, om, heights, v->subMap, v->subHeights);
  for (int k = 0; k < wanted; k++) {
    if (k > 0 && !v->steady &&
        SDL_GetTicksNS() - start > VIEW_SUBSTITUTE_BUDGET_NS) {
      break;
    }
    int index = order[k];
    int cx = index % SCENE3D_CHUNKS_ACROSS, cy = index / SCENE3D_CHUNKS_ACROSS;
    scene3dMeshClear(&v->scratch);
    if (!scene3dGroundBuildChunkImages(v->seen, &v->scratch,
                                       &v->scratchImages, v->subMap,
                                       v->haveAtlas ? &v->atlas : NULL,
                                       v->subHeights, cx, cy,
                                       v->groundTiles
                                           ? SCENE3D_GROUND_STYLE_TILES
                                           : SCENE3D_GROUND_STYLE_PAINTED)) {
      continue;
    }
    if (v->subChunk[index] == NULL) {
      Scene3dVramKind vramWas = scene3dGpuVramUse(v->gpu, SCENE3D_VRAM_GROUND);
      v->subChunk[index] = scene3dGpuMeshCreate(v->gpu, &v->scratch);
      scene3dGpuVramUse(v->gpu, vramWas);
    } else {
      scene3dGpuMeshUpdate(v->gpu, v->subChunk[index], &v->scratch);
    }
    viewSetChunkImages(v, &v->subImages[index], &v->scratchImages, NULL,
                       NULL);
    v->overlay.stale[index] = 0;
    v->subBuilt++;
  }
  v->subMs = (float)(SDL_GetTicksNS() - start) / 1.0e6f;
}

/* ---- the camera ---- */

static bool viewKindIsTank(uint8_t kind) {
  return kind == SCENE3D_MODEL_TANK || kind == SCENE3D_MODEL_TANK_BOAT;
}

/* Raises the chase camera's eye where a hill behind the tank would otherwise
 * put it under the ground, and works the matrices out again from there. */
static void viewLiftEye(const Scene3dView *v, Scene3dCamera *cam,
                        const uint8_t *heights) {
  static const float up[3] = {0.0f, 1.0f, 0.0f};
  if (heights == NULL || cam->pitch > VIEW_EYE_LIFT_MAX_PITCH) {
    return;
  }
  float floor = scene3dGroundHeightAtIn(v->seen, heights, cam->eye[0], cam->eye[2]) +
                VIEW_EYE_CLEARANCE;
  if (cam->eye[1] >= floor) {
    return;
  }
  cam->eye[1] = floor;
  scene3dMatLookAt(cam->view, cam->eye, cam->target, up);
  scene3dMatMul(cam->viewProj, cam->proj, cam->view);
  if (!scene3dMatInvert(cam->invViewProj, cam->viewProj)) {
    scene3dMatIdentity(cam->invViewProj);
  }
}

/* How many squares round those a window covers the map it is drawn from
 * keeps. The picture is cut to the window to the pixel by the drawer, and
 * ground already built round it means a scroll, which the smooth scroll keys
 * make many squares a second, never shows squares whose ground is still
 * being built. */
#define VIEW_WINDOW_MAP_MARGIN 2

/* The map the picture is drawn from while it is kept to a window: om with
 * every square more than VIEW_WINDOW_MAP_MARGIN from the window taken out,
 * so nothing on them is built, placed, smoked over or labelled. Its
 * generation moves on whenever om's does or the squares kept do, which is
 * when the ground is synced again. NULL where there is no room for it. */
static const OverviewMap *viewWindowMap(Scene3dView *v, const OverviewMap *om) {
  if (v->windowMap == NULL) {
    v->windowMap = malloc(sizeof *v->windowMap);
    if (v->windowMap == NULL) {
      return NULL;
    }
    v->windowGeneration = 0x80000000u;
    v->windowMapped[0] = -1;
  }
  /* A window part way through a scroll covers the same squares until an edge
     crosses into the next one, and the ground is built again only then. */
  const int covered[4] = {v->window.x0, v->window.y0, v->window.x1,
                          v->window.y1};
  if (om->generation != v->windowFrom ||
      memcmp(covered, v->windowMapped, sizeof covered) != 0) {
    v->windowGeneration++;
    v->windowFrom = om->generation;
    memcpy(v->windowMapped, covered, sizeof covered);
  }
  scene3dWindowMaskMap(&v->window, VIEW_WINDOW_MAP_MARGIN, om, v->windowMap);
  v->windowMap->generation = v->windowGeneration;
  return v->windowMap;
}

static void viewMoveCamera(Scene3dView *v, const Scene3dViewInput *in,
                           const Scene3dPlacement *self, int total,
                           float dt) {
  const OverviewMap *om = in->om;
  const uint8_t *heights = in->heights;
  float x, z, heading;
  bool item = false;

  heading = v->haveLast ? v->lastHeading : 0.0f;
  if (v->focusFirst && v->haveFocus) {
    x = v->focusX;
    z = v->focusZ;
    heading = v->focusHeading;
  } else if (in->inItemView) {
    x = (float)in->itemViewX + 0.5f;
    z = (float)in->itemViewY + 0.5f;
    item = in->itemViewPlace;
    /* An ally's view follows the ally's tank itself where it is in the
     * lists, and not the square it is on, which moves a square at a time. */
    for (int i = 0; i < total && !item; i++) {
      const Scene3dPlacement *p = &v->placements[i];
      /* Only where the lists have it by the square the view is on: an ally
       * that is dead comes in them at a place off the map. */
      if (viewKindIsTank(p->kind) && !(p->flags & SCENE3D_ENT_EFFECT) &&
          (int)p->playerNum == in->itemViewPlayer &&
          fabsf(p->pos[0] - x) < 3.0f && fabsf(p->pos[2] - z) < 3.0f) {
        x = p->pos[0];
        z = p->pos[2];
        heading = p->heading + p->turret; /* where it aims */
        break;
      }
    }
  } else if (self != NULL) {
    x = self->pos[0];
    z = self->pos[2];
    /* Where it aims, which its hull may not face (scene3dViewSetHullFollows). */
    heading = self->heading + self->turret;
    v->camera.fireFollowed = false;
  } else if (in->haveOwnFire) {
    /* The player's own tank has blown up: the camera goes with its fireball
       where the classic view would centre, facing the way it did, and
       stays where the fireball ends rather than going back to the wreck. */
    x = in->ownFireX;
    z = in->ownFireY;
    v->camera.fireFollowed = true;
  } else if (v->haveFocus) {
    x = v->focusX;
    z = v->focusZ;
    heading = v->focusHeading;
  } else if (v->haveLast) {
    x = v->lastX;
    z = v->lastZ;
  } else if (in->haveWindowCentre) {
    x = in->windowCentreX;
    z = in->windowCentreY;
  } else if (om != NULL && om->haveLastTank) {
    x = (float)om->lastTankMX + 0.5f;
    z = (float)om->lastTankMY + 0.5f;
  } else {
    x = z = (float)MAP_ARRAY_SIZE * 0.5f;
  }
  v->lastX = x;
  v->lastZ = z;
  v->lastHeading = heading;
  v->haveLast = true;
  /* A pillbox or a base is looked at from the north-up, raised place the
   * camera keeps for a thing that has no heading. */
  v->camera.item = item;
  /* A pan or a raise is the player's rig, which keeps to the tank's own
   * frame (Scene3dCamera.rigSet); not in an item view, where no pan is
   * applied below. */
  v->camera.rigSet = !in->inItemView &&
                     (v->panAcross != 0.0f || v->panAhead != 0.0f ||
                      v->panUp != 0.0f);
  scene3dCameraUpdate(&v->camera, x, scene3dGroundHeightAtIn(v->seen, heights, x, z), z,
                      heading, dt);
  /* Kept to a window, the picture is the window's squares from straight
   * above with north up, whatever the rig, its zoom, a look round or a turn
   * to the map would make of it: the window fills the shorter side and its
   * middle is the picture's. The squares fit at the height of level ground,
   * as the classic view draws every square the same size. The rig is still
   * updated, so the camera it follows with is where it was left when the
   * window goes. */
  if (v->window.on) {
    float mx = 0.0f, mz = 0.0f;
    scene3dWindowMiddle(&v->window, &mx, &mz);
    scene3dCameraOverSquares(&v->camera, mx, mz, 0.0f, v->window.size);
    return;
  }
  scene3dCameraZoom(&v->camera, v->zoom);
  /* The pan, turned with the camera: across to its right, ahead the way it
   * faces along the ground, and up. */
  if (!in->inItemView &&
      (v->panAcross != 0.0f || v->panAhead != 0.0f || v->panUp != 0.0f)) {
    scene3dCameraShift(&v->camera, v->panAcross, v->panAhead, v->panUp);
  }
  /* The eye is never under the ground, whatever the rig. */
  scene3dCameraKeepAbove(&v->camera,
                         scene3dGroundHeightAtIn(v->seen, heights,
                                                 v->camera.eye[0],
                                                 v->camera.eye[2]));
  scene3dCameraTowardsTopDown(&v->camera, v->topDown, v->topDownX,
                              v->topDownZ, v->topDownDistance);
  if (v->topDownLooks) {
    scene3dCameraLookFromTopDown(&v->camera, v->topDown);
  }
  viewLiftEye(v, &v->camera, heights);
}

/* Puts the camera's eye where scene3dViewSetEye said, looking at its target
 * with its field of view, and works the matrices out again from there. The
 * eye's distance from the target is the camera's distance, which the haze
 * and the shadows are laid out by. */
static void viewFixEye(Scene3dView *v) {
  Scene3dCamera *cam = &v->camera;
  float d[3], up[3] = {0.0f, 1.0f, 0.0f};
  for (int c = 0; c < 3; c++) {
    cam->eye[c] = v->eyeAt[c];
    cam->target[c] = v->eyeTarget[c];
    d[c] = v->eyeTarget[c] - v->eyeAt[c];
  }
  float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
  if (!(dist > 0.0f)) {
    return;
  }
  if (v->eyeUp[0] != 0.0f || v->eyeUp[1] != 0.0f || v->eyeUp[2] != 0.0f) {
    memcpy(up, v->eyeUp, sizeof up);
  } else if (fabsf(d[1]) > 0.999f * dist) {
    /* Straight up or down "up" means nothing: north is up the picture. */
    up[1] = 0.0f;
    up[2] = -1.0f;
  }
  cam->distance = dist;
  cam->pitch = asinf(-d[1] / dist);
  if (d[0] != 0.0f || d[2] != 0.0f) {
    cam->yaw = atan2f(d[0], -d[2]);
  }
  cam->fovY = v->eyeFov * 0.017453292f;
  cam->nearZ = VIEW_EYE_NEAR;
  cam->farZ = VIEW_EYE_FAR;
  float aspect = cam->viewH > 0.0f ? cam->viewW / cam->viewH : 1.0f;
  scene3dMatLookAt(cam->view, cam->eye, cam->target, up);
  scene3dMatPerspective(cam->proj, cam->fovY, aspect, cam->nearZ, cam->farZ);
  scene3dMatMul(cam->viewProj, cam->proj, cam->view);
  if (!scene3dMatInvert(cam->invViewProj, cam->viewProj)) {
    scene3dMatIdentity(cam->invViewProj);
  }
}

/* The zoom that what is drawn, hazed and shadowed reaches out by: the
 * view's own, taken towards the height a turn to straight down is going to
 * (scene3dViewSetTopDown), and never less than 1. */
static float viewReach(const Scene3dView *v) {
  float zoom = v->zoom;
  if (v->topDown > 0.0f) {
    float top = scene3dCameraTopDistance(v->camera.viewW, v->camera.viewH);
    float wanted = top > 0.0f ? v->topDownDistance / top : zoom;
    zoom += (wanted - zoom) * (v->topDown < 1.0f ? v->topDown : 1.0f);
  }
  return zoom > 1.0f ? zoom : 1.0f;
}

/* Moves the chimneys' smoke on by dt and, with the full effects, places the
 * puffs of the chimneys nearest the eye in the drawn area after the `total`
 * placements there are, in FxSmokeChimney. The camera is placed after the
 * placements, so this goes by where it was in the last frame. Gives how
 * many it placed. */
static int viewChimneySmoke(Scene3dView *v, int total, float dt) {
  scene3dChimneySmokeAdvance(&v->chimneys, dt);
  if (v->detail.effects < SCENE3D_EFFECTS_FULL || !v->haveLast ||
      total >= VIEW_MAX_PLACEMENTS || !(v->camera.distance > 0.0f)) {
    return 0;
  }
  const Scene3dCamera *cam = &v->camera;
  const Scene3dPalette *palette = scene3dLookPalette(&v->look);
  const uint8_t *rgb = (palette != NULL ? palette : &kScene3dPaletteBuiltIn)
                           ->colour[SCENE3D_PALI_FX_SMOKE_CHIMNEY];
  uint8_t rgba[4] = {rgb[0], rgb[1], rgb[2], 255};
  float forward[3];
  for (int c = 0; c < 3; c++) {
    forward[c] = (cam->target[c] - cam->eye[c]) / cam->distance;
  }
  return scene3dChimneySmokePlace(&v->chimneys, cam->eye, cam->target, forward,
                                  VIEW_DRAW_RADIUS * viewReach(v), rgba,
                                  v->placements + total,
                                  VIEW_MAX_PLACEMENTS - total);
}

/* ---- motion between sim ticks ---- */

static bool viewKindMoves(uint8_t kind) {
  return viewKindIsTank(kind) || kind == SCENE3D_MODEL_BUILDER ||
         kind == SCENE3D_MODEL_BUILDER_CHUTE || kind == SCENE3D_MODEL_SHELL;
}

/* The track a placement carries on from: a tank's by its player, anything
 * else's the nearest of its kind that nothing has claimed yet. */
static ViewTrack *viewFindTrack(Scene3dView *v, const Scene3dPlacement *p) {
  ViewTrack *best = NULL;
  float bestD = VIEW_TRACK_CUT * VIEW_TRACK_CUT;
  bool tank = viewKindIsTank(p->kind);
  for (int i = 0; i < v->trackCount; i++) {
    ViewTrack *t = &v->tracks[i];
    if (t->taken) {
      continue;
    }
    if (tank ? (!viewKindIsTank(t->kind) || t->playerNum != p->playerNum)
             : t->kind != p->kind) {
      continue;
    }
    float dx = t->pos[0] - p->pos[0], dz = t->pos[2] - p->pos[2];
    float d = dx * dx + dz * dz;
    if (d < bestD) {
      bestD = d;
      best = t;
    }
  }
  return best;
}

/* A track with nothing yet known of how its thing moves, listed at
 * `listed`. */
static void viewGlideStart(ViewTrack *n, const float listed[2]) {
  for (int c = 0; c < 2; c++) {
    n->listed[c] = listed[c];
    n->from[c] = listed[c];
    n->vel[c] = 0.0f;
  }
  n->fromAge = 0.0f;
  n->since = 0.0f;
}

/* Places p, a builder under his parachute that the lists have at `listed`
 * and that was drawn last frame as track t, flying on from where t drew him
 * at the speed he is measured to fly at, and keeps in n what the next frame
 * goes on from. p's place has already been eased the usual way, which
 * stands while he is too newly seen to be measured, has jumped, has stopped
 * or the world stands still. */
static void viewGlide(const ViewTrack *t, ViewTrack *n, Scene3dPlacement *p,
                      const float listed[2], float dt, bool still) {
  float step[2] = {listed[0] - t->listed[0], listed[1] - t->listed[1]};
  if (still) {
    *n = *t;
    return;
  }
  if (step[0] * step[0] + step[1] * step[1] >
      VIEW_GLIDE_JUMP * VIEW_GLIDE_JUMP) {
    return;
  }
  n->since = (step[0] != 0.0f || step[1] != 0.0f) ? 0.0f : t->since + dt;
  n->fromAge = t->fromAge + dt;
  for (int c = 0; c < 2; c++) {
    n->from[c] = t->from[c];
  }
  if (n->fromAge > VIEW_GLIDE_SPAN) {
    /* The place measured from moves along at the speed he flies, so the
       span stays VIEW_GLIDE_SPAN long. */
    float keep = VIEW_GLIDE_SPAN / n->fromAge;
    for (int c = 0; c < 2; c++) {
      n->from[c] = listed[c] - (listed[c] - n->from[c]) * keep;
    }
    n->fromAge = VIEW_GLIDE_SPAN;
  }
  float fastest = 0.0f;
  for (int c = 0; c < 2; c++) {
    n->vel[c] = n->fromAge > 0.0f ? (listed[c] - n->from[c]) / n->fromAge
                                  : 0.0f;
    if (fabsf(n->vel[c]) > fastest) {
      fastest = fabsf(n->vel[c]);
    }
  }
  /* The lists have not moved him for well over the time a pixel takes at
     his speed: he has stopped, and is measured again from here. */
  if (fastest > 0.0f && n->since > 2.5f * VIEW_PIXEL / fastest + 0.05f) {
    viewGlideStart(n, listed);
    return;
  }
  if (n->fromAge < VIEW_GLIDE_WARM) {
    return;
  }
  float pull = 1.0f - expf(-VIEW_GLIDE_PULL * dt);
  for (int c = 0, i = 0; c < 2; c++, i += 2) {
    float at = t->pos[i] + n->vel[c] * dt;
    at += (listed[c] - at) * pull;
    float off = at - listed[c];
    if (off > VIEW_GLIDE_SLACK) at = listed[c] + VIEW_GLIDE_SLACK;
    if (off < -VIEW_GLIDE_SLACK) at = listed[c] - VIEW_GLIDE_SLACK;
    p->pos[i] = at;
  }
}

/* The sim moves things once a tick, and a recording in sixteenths of a
 * square and of a turn; the picture is drawn more often than either. Each
 * moving thing is drawn part of the way from where it was drawn last frame
 * to where the lists now have it, so it moves every frame. While the world
 * stands still each is held where it was drawn, part way there or not, and
 * goes on from there when it moves again. */
static void viewSmoothPlacements(Scene3dView *v, int total, float dt,
                                 bool still) {
  const float pi = 3.14159265f;
  ViewTrack next[VIEW_MAX_PLACEMENTS];
  int nextCount = 0;
  bool blend = scene3dWorldClockGlides(v->smoothMotion, dt, still);
  float move = scene3dWorldClockGlide(VIEW_TRACK_RATE, dt, still);
  float shell = scene3dWorldClockGlide(VIEW_TRACK_SHELL_RATE, dt, still);
  float turn = scene3dWorldClockGlide(VIEW_TRACK_TURN_RATE, dt, still);

  for (int i = 0; i < v->trackCount; i++) {
    v->tracks[i].taken = false;
  }
  for (int i = 0; i < total; i++) {
    Scene3dPlacement *p = &v->placements[i];
    if (!viewKindMoves(p->kind) || (p->flags & SCENE3D_ENT_EFFECT)) {
      continue;
    }
    ViewTrack *t = blend ? viewFindTrack(v, p) : NULL;
    ViewTrack *n = &next[nextCount++];
    float listed[2] = {p->pos[0], p->pos[2]};
    viewGlideStart(n, listed);
    if (t != NULL) {
      float a = p->kind == SCENE3D_MODEL_SHELL ? shell : move;
      t->taken = true;
      for (int c = 0; c < 3; c++) {
        p->pos[c] = t->pos[c] + (p->pos[c] - t->pos[c]) * a;
      }
      if (p->kind == SCENE3D_MODEL_BUILDER_CHUTE) {
        viewGlide(t, n, p, listed, dt, still);
      }
      float aim = p->heading + p->turret;
      float gap = p->heading - t->heading;
      while (gap > pi) gap -= 2.0f * pi;
      while (gap < -pi) gap += 2.0f * pi;
      p->heading = t->heading + gap * (p->kind == SCENE3D_MODEL_SHELL ? 1.0f : turn);
      if (p->turret != 0.0f || t->aim != t->heading) {
        /* A turret turned apart from its hull: its aim eased the same way,
           and the turret's turn what is left of it past the hull. */
        gap = aim - t->aim;
        while (gap > pi) gap -= 2.0f * pi;
        while (gap < -pi) gap += 2.0f * pi;
        aim = t->aim + gap * turn;
        gap = aim - p->heading;
        while (gap > pi) gap -= 2.0f * pi;
        while (gap < -pi) gap += 2.0f * pi;
        p->turret = gap;
      }
      /* The lean follows the ground under the listed place; it is eased the
         same way so a tank does not snap as it crosses a ridge. */
      p->pitch = t->pitch + (p->pitch - t->pitch) * turn;
      p->roll = t->roll + (p->roll - t->roll) * turn;
    }
    n->kind = p->kind;
    n->playerNum = p->playerNum;
    n->taken = false;
    memcpy(n->pos, p->pos, sizeof n->pos);
    n->heading = p->heading;
    n->aim = p->heading + p->turret;
    n->pitch = p->pitch;
    n->roll = p->roll;
  }
  memcpy(v->tracks, next, (size_t)nextCount * sizeof next[0]);
  v->trackCount = nextCount;
}

/* ---- labels ---- */

/* The box in the picture round a thing `half` squares each way from `pos`
 * along the ground and `height` squares tall, as left, top, right, bottom.
 * False when any of it is behind the camera. */
static bool viewOwnerBox(const Scene3dCamera *cam, const float pos[3],
                         float half, float height, float box[4]) {
  box[0] = box[1] = 1.0e9f;
  box[2] = box[3] = -1.0e9f;
  for (int i = 0; i < 8; i++) {
    const float world[3] = {pos[0] + ((i & 1) ? half : -half),
                            pos[1] + ((i & 2) ? height : 0.0f),
                            pos[2] + ((i & 4) ? half : -half)};
    float sx = 0.0f, sy = 0.0f;
    if (!scene3dCameraWorldToScreen(cam, world, &sx, &sy)) {
      return false;
    }
    if (sx < box[0]) box[0] = sx;
    if (sy < box[1]) box[1] = sy;
    if (sx > box[2]) box[2] = sx;
    if (sy > box[3]) box[3] = sy;
  }
  return true;
}

/* Records a thing's box. Every label keeps off a tank's; a pillbox's or a
 * base's is kept off by its own number alone, since a name over a base hides
 * nothing that matters. Returns its index, or -1. */
static int viewAddLabelOwner(Scene3dView *v, const float pos[3], float half,
                             float height, bool tank) {
  float box[4];
  if (v->labelOwnerCount >= VIEW_MAX_LABELS + MAX_TANKS ||
      !viewOwnerBox(&v->camera, pos, half, height, box)) {
    return -1;
  }
  memcpy(v->labelOwners[v->labelOwnerCount], box, sizeof box);
  v->labelOwnerTank[v->labelOwnerCount] = tank;
  return v->labelOwnerCount++;
}

/* Collects a label centred on where `world` is in the picture, moved `raise`
 * pixels up it. key names its owner from frame to frame and owner is the
 * owner's box from viewAddLabelOwner. viewLayoutLabels gives it its place. */
static void viewAddLabel(Scene3dView *v, const float world[3], float raise,
                         uint8_t kind, const uint8_t rgba[4], const char *text,
                         uint16_t key, int owner) {
  float sx = 0.0f, sy = 0.0f;
  if (v->labelCount >= VIEW_MAX_LABELS || text == NULL || text[0] == '\0') {
    return;
  }
  /* Nothing outside a window the picture is kept to is named. */
  if (!scene3dWindowHasPoint(&v->window, world[0], world[2])) {
    return;
  }
  if (!scene3dCameraWorldToScreen(&v->camera, world, &sx, &sy)) {
    return;
  }
  if (sx < 0.0f || sy < 0.0f || sx > v->camera.viewW || sy > v->camera.viewH) {
    return;
  }
  float dx = world[0] - v->camera.eye[0];
  float dy = world[1] - v->camera.eye[1];
  float dz = world[2] - v->camera.eye[2];
  float dist2 = dx * dx + dy * dy + dz * dz;
  if (!scene3dLabelInReach(v->camera.slide, v->camera.distance, dist2)) {
    return;
  }
  ViewLabelWant *w = &v->labelWants[v->labelCount];
  w->key = key;
  w->dist = dist2;
  w->owner = owner;
  Scene3dViewLabel *l = &v->labels[v->labelCount++];
  memset(l, 0, sizeof *l);
  l->x = sx;
  l->y = sy - raise;
  l->ownerX = l->x;
  l->ownerY = l->y;
  l->kind = kind;
  if (kind == SCENE3D_LABEL_TANK) {
    l->playerNum = (uint8_t)key;
  }
  memcpy(l->rgba, rgba, 4);
  snprintf(l->text, sizeof l->text, "%s", text);
}

static bool viewBoxesMeet(const float a[4], const float b[4], float gap) {
  return a[0] < b[2] + gap && b[0] < a[2] + gap && a[1] < b[3] + gap &&
         b[1] < a[3] + gap;
}

/* The middle of a label in place `slot`: 0 is its own place over its owner,
 * the others are further up, to either side and last of all below. */
static void viewLabelSlot(const Scene3dViewLabel *l, const float *owner,
                          float halfW, float halfH, int slot, float *cx,
                          float *cy) {
  float line = halfH * 2.0f + VIEW_LABEL_GAP + 1.0f;
  float ax = l->ownerX, ay = l->ownerY;
  float left = owner != NULL ? owner[0] : ax - halfH;
  float right = owner != NULL ? owner[2] : ax + halfH;
  float mid = owner != NULL ? (owner[1] + owner[3]) * 0.5f : ay + line;
  float bottom = owner != NULL ? owner[3] : ay + line * 2.0f;
  switch (slot) {
    default:
    case 0: *cx = ax; *cy = ay; break;
    case 1: *cx = ax; *cy = ay - line; break;
    case 2: *cx = right + 8.0f + halfW; *cy = mid; break;
    case 3: *cx = left - 8.0f - halfW; *cy = mid; break;
    case 4: *cx = ax; *cy = ay - line * 2.0f; break;
    case 5: *cx = ax + halfW + 10.0f; *cy = ay - line; break;
    case 6: *cx = ax - halfW - 10.0f; *cy = ay - line; break;
    case 7: *cx = ax; *cy = ay - line * 3.0f; break;
    case 8: *cx = ax; *cy = bottom + 4.0f + halfH; break;
  }
}

/* Whether a label with its middle at (cx, cy) lies clear of the labels
 * already placed, of every tank's box and its own owner's, of the
 * rectangles the host keeps clear and, for a place other than its own, of the picture's edge. In its
 * own place a label is over its owner by the way that place is chosen, so
 * its owner's box is not held against it there. */
static bool viewLabelFits(const Scene3dView *v, const float (*placed)[4],
                          int placedCount, int ownOwner, int slot, float cx,
                          float cy, float halfW, float halfH, float gap) {
  const float box[4] = {cx - halfW, cy - halfH, cx + halfW, cy + halfH};
  if (slot != 0 && (box[0] < 0.0f || box[1] < 0.0f ||
                    box[2] > v->camera.viewW || box[3] > v->camera.viewH)) {
    return false;
  }
  for (int i = 0; i < placedCount; i++) {
    if (viewBoxesMeet(box, placed[i], gap)) {
      return false;
    }
  }
  for (int i = 0; i < v->labelOwnerCount; i++) {
    if (i == ownOwner ? slot == 0 : !v->labelOwnerTank[i]) {
      continue;
    }
    if (viewBoxesMeet(box, v->labelOwners[i], gap)) {
      return false;
    }
  }
  for (int i = 0; i < v->labelAvoidCount; i++) {
    if (viewBoxesMeet(box, v->labelAvoid[i], gap)) {
      return false;
    }
  }
  return true;
}

/* The point where the way from a box's middle towards (tx, ty) leaves it. */
static void viewBoxEdge(float cx, float cy, float halfW, float halfH, float tx,
                        float ty, float *x, float *y) {
  float dx = tx - cx, dy = ty - cy;
  float t = 1.0f;
  if (fabsf(dx) * halfH > fabsf(dy) * halfW) {
    t = fabsf(dx) > 0.001f ? halfW / fabsf(dx) : 1.0f;
  } else {
    t = fabsf(dy) > 0.001f ? halfH / fabsf(dy) : 1.0f;
  }
  if (t > 1.0f) t = 1.0f;
  *x = cx + dx * t;
  *y = cy + dy * t;
}

/* Gives every collected label its place, so that none lies on another or on
 * a tank, pillbox or base. Names come before numbers and the nearest to the
 * eye before the further. A label keeps the place it had in the last frame
 * while that is still clear, and goes back to its own place only once that
 * has been well clear for a while, so it does not go to and fro as tanks
 * move. A label moved from its own place gets a line back to its owner. A
 * number with no clear place is left out. */
static void viewLayoutLabels(Scene3dView *v, float dt) {
  int   order[VIEW_MAX_LABELS];
  float placed[VIEW_MAX_LABELS][4];
  bool  keep[VIEW_MAX_LABELS];
  int   placedCount = 0;
  int   count = v->labelCount;

  for (int i = 0; i < count; i++) {
    int at = i;
    bool name = v->labels[i].kind == SCENE3D_LABEL_TANK;
    while (at > 0) {
      int other = order[at - 1];
      bool otherName = v->labels[other].kind == SCENE3D_LABEL_TANK;
      if (otherName != name ? otherName
                            : v->labelWants[other].dist <= v->labelWants[i].dist) {
        break;
      }
      order[at] = other;
      at--;
    }
    order[at] = i;
  }
  for (int m = 0; m < v->labelMemoCount; m++) {
    v->labelMemos[m].seen = false;
  }

  float ease = (v->smoothMotion && dt > 0.0f)
                   ? 1.0f - expf(-VIEW_LABEL_MOVE_RATE * dt) : 1.0f;
  for (int n = 0; n < count; n++) {
    int i = order[n];
    Scene3dViewLabel *l = &v->labels[i];
    const ViewLabelWant *w = &v->labelWants[i];
    const float *owner = w->owner >= 0 ? v->labelOwners[w->owner] : NULL;
    float halfW = (float)strlen(l->text) * v->labelCharW * 0.5f + 4.0f;
    float halfH = v->labelLineH * 0.5f + 1.0f;

    ViewLabelMemo *memo = NULL;
    for (int m = 0; m < v->labelMemoCount; m++) {
      if (v->labelMemos[m].key == w->key) {
        memo = &v->labelMemos[m];
        break;
      }
    }
    if (memo == NULL && v->labelMemoCount < VIEW_MAX_LABELS) {
      memo = &v->labelMemos[v->labelMemoCount++];
      memset(memo, 0, sizeof *memo);
      memo->key = w->key;
      memo->fresh = true;
    }
    int slot = memo != NULL ? memo->slot : 0;
    float cx = 0.0f, cy = 0.0f;
    viewLabelSlot(l, owner, halfW, halfH, slot, &cx, &cy);
    bool fits = viewLabelFits(v, placed, placedCount, w->owner, slot, cx, cy,
                              halfW, halfH, VIEW_LABEL_GAP);
    if (fits && slot != 0 && memo != NULL) {
      /* Back to its own place once that has stayed well clear. */
      if (viewLabelFits(v, placed, placedCount, w->owner, 0, l->ownerX,
                        l->ownerY, halfW, halfH, VIEW_LABEL_BACK_GAP)) {
        memo->freeFor += dt;
        if (memo->freeFor >= VIEW_LABEL_BACK_AFTER || dt <= 0.0f) {
          slot = 0;
          cx = l->ownerX;
          cy = l->ownerY;
        }
      } else {
        memo->freeFor = 0.0f;
      }
    }
    if (!fits) {
      for (slot = 0; slot < VIEW_LABEL_SLOTS; slot++) {
        viewLabelSlot(l, owner, halfW, halfH, slot, &cx, &cy);
        if (viewLabelFits(v, placed, placedCount, w->owner, slot, cx, cy,
                          halfW, halfH, VIEW_LABEL_GAP)) {
          fits = true;
          break;
        }
      }
    }
    keep[i] = fits || l->kind == SCENE3D_LABEL_TANK;
    if (!fits) {
      slot = 0;
      cx = l->ownerX;
      cy = l->ownerY;
    }
    if (memo != NULL) {
      memo->seen = keep[i];
      if (slot != memo->slot) {
        memo->freeFor = 0.0f;
      }
      memo->slot = (uint8_t)slot;
    }
    if (!keep[i]) {
      continue;
    }
    placed[placedCount][0] = cx - halfW;
    placed[placedCount][1] = cy - halfH;
    placed[placedCount][2] = cx + halfW;
    placed[placedCount][3] = cy + halfH;
    placedCount++;

    /* The label is drawn part of the way to a new place each frame. */
    float ox = cx - l->ownerX, oy = cy - l->ownerY;
    if (memo != NULL) {
      if (memo->fresh) {
        memo->fresh = false;
        memo->ox = ox;
        memo->oy = oy;
      } else {
        memo->ox += (ox - memo->ox) * ease;
        memo->oy += (oy - memo->oy) * ease;
      }
      ox = memo->ox;
      oy = memo->oy;
    }
    l->x = l->ownerX + ox;
    l->y = l->ownerY + oy;
    if (slot != 0 && owner != NULL) {
      float ocx = (owner[0] + owner[2]) * 0.5f, ocy = (owner[1] + owner[3]) * 0.5f;
      viewBoxEdge(ocx, ocy, (owner[2] - owner[0]) * 0.5f + 1.0f,
                  (owner[3] - owner[1]) * 0.5f + 1.0f, l->x, l->y, &l->lineX0,
                  &l->lineY0);
      viewBoxEdge(l->x, l->y, halfW, halfH, ocx, ocy, &l->lineX1, &l->lineY1);
      float lx = l->lineX1 - l->lineX0, ly = l->lineY1 - l->lineY0;
      l->moved = lx * lx + ly * ly >=
                 VIEW_LABEL_LEADER_MIN * VIEW_LABEL_LEADER_MIN;
    }
  }

  int out = 0;
  for (int i = 0; i < count; i++) {
    if (keep[i]) {
      if (out != i) {
        v->labels[out] = v->labels[i];
      }
      out++;
    }
  }
  v->labelCount = out;
  out = 0;
  for (int m = 0; m < v->labelMemoCount; m++) {
    if (v->labelMemos[m].seen) {
      if (out != m) {
        v->labelMemos[out] = v->labelMemos[m];
      }
      out++;
    }
  }
  v->labelMemoCount = out;
}

/* How far up the picture, in pixels, a name over a tank is moved so that it
 * sits clear of the hull when the camera looks down on it. */
static float viewNameRaise(const Scene3dCamera *cam) {
  float above = sinf(cam->pitch);
  return above * above * above * VIEW_NAME_TOP_RAISE * cam->viewH /
         (cam->distance * tanf(cam->fovY * 0.5f) * 2.0f);
}

static void viewAddTank(Scene3dView *v, const Scene3dPlacement *p) {
  /* Kept to a window, a tank on a square it covers is drawn, and the part
     of it past the window's edge is not. */
  if (v->tankCount >= MAX_TANKS ||
      !scene3dWindowHas(&v->window, (int)floorf(p->pos[0]),
                        (int)floorf(p->pos[2]))) {
    return;
  }
  const Scene3dCamera *cam = &v->camera;
  const float world[3] = {p->pos[0], p->pos[1] + VIEW_NAME_HEIGHT, p->pos[2]};
  Scene3dViewTank *t = &v->tanks[v->tankCount++];
  memset(t, 0, sizeof *t);
  t->mapX = p->pos[0];
  t->mapY = p->pos[2];
  t->inFront = scene3dCameraWorldToScreen(cam, world, &t->x, &t->y);
  if (t->inFront) {
    t->y -= viewNameRaise(cam);
  }
  t->inView = t->inFront && t->x >= 0.0f && t->y >= 0.0f &&
              t->x <= cam->viewW && t->y <= cam->viewH;
  {
    float dx = world[0] - cam->eye[0];
    float dy = world[1] - cam->eye[1];
    float dz = world[2] - cam->eye[2];
    t->inReach = scene3dLabelInReach(cam->slide, cam->distance,
                                      dx * dx + dy * dy + dz * dz);
  }
  t->relation = (p->flags & SCENE3D_ENT_SELF) ? SCENE3D_VIEW_TANK_SELF
              : (p->flags & SCENE3D_ENT_ALLY) ? SCENE3D_VIEW_TANK_ALLY
              : (p->flags & SCENE3D_ENT_ENEMY) ? SCENE3D_VIEW_TANK_ENEMY
              : SCENE3D_VIEW_TANK_OTHER;
  t->playerNum = p->playerNum;
  memcpy(t->rgba, p->rgba, 4);
  snprintf(t->name, sizeof t->name, "%s", p->name);
}

static void viewItemLabels(Scene3dView *v, const Scene3dViewInput *in) {
  static const uint8_t white[4] = {255, 255, 255, 255};
  const OverviewMap *om = in->om;
  const uint8_t *heights = in->heights;
  int count = in->itemLabelCount;
  const OverviewItemLabel *items = in->itemLabels;
  for (int i = 0; i < count && items != NULL; i++) {
    const OverviewItemLabel *l = &items[i];
    /* Only the remembered tile decides the number, as on the full screen map:
     * a pill or base in the fog keeps its number on the tile the player last
     * saw. The armour list below still takes only squares in sight. */
    bool live = (om->flags[l->mapX][l->mapY] & OVERVIEW_F_LIVE) != 0;
    Scene3dGroundKind kind = scene3dGroundKindOfTile(om->tile[l->mapX][l->mapY]);
    if (kind != (l->isBase ? SCENE3D_GROUND_BASE : SCENE3D_GROUND_PILL)) {
      continue;
    }
    float world[3];
    world[0] = (float)l->mapX + 0.5f;
    world[2] = (float)l->mapY + 0.5f;
    float dx = world[0] - v->camera.focus[0];
    float dz = world[2] - v->camera.focus[2];
    if (dx * dx + dz * dz > VIEW_NUMBER_RANGE * VIEW_NUMBER_RANGE) {
      continue;
    }
    /* A pillbox in sight is listed with the armour its tile shows, which is
     * what the classic view draws it with. */
    if (live && !l->isBase && v->pillCount < MAX_PILLS) {
      int armour = 0;
      bool friendly = false;
      if (scene3dGroundPillOfTile(om->tile[l->mapX][l->mapY], &armour, &friendly)) {
        Scene3dViewPill *pill = &v->pills[v->pillCount++];
        pill->mapX = world[0];
        pill->mapY = world[2];
        pill->armour = (uint8_t)armour;
        pill->friendly = friendly;
      }
    }
    if (l->isBase ? v->hideBaseNumbers : v->hidePillNumbers) {
      continue;
    }
    world[1] = scene3dGroundHeightAtIn(v->seen, heights, world[0], world[2]) +
               VIEW_NUMBER_HEIGHT;
    char text[8];
    snprintf(text, sizeof text, "%d", (int)l->number);
    const float ground[3] = {world[0], world[1] - VIEW_NUMBER_HEIGHT, world[2]};
    int owner = viewAddLabelOwner(v, ground, 0.5f, 0.7f, false);
    /* From above the number would lie on the pillbox or base itself and hide
     * whose it is: it is moved up the picture as a tank's name is. */
    viewAddLabel(v, world, viewNameRaise(&v->camera),
                 l->isBase ? SCENE3D_LABEL_BASE : SCENE3D_LABEL_PILL, white,
                 text,
                 (uint16_t)((l->isBase ? 0x200 : 0x100) | l->number), owner);
  }
}

/* How high above the ground the top of a square's own building is, so a
 * marker on the square lies on the roof and not inside the walls. */
static float viewSquareTop(const OverviewMap *om, int mx, int my) {
  switch (scene3dGroundKindOfTile(om->tile[mx][my])) {
    case SCENE3D_GROUND_BUILDING:
      return SCENE3D_WALL_HEIGHT;
    case SCENE3D_GROUND_HALF_BUILDING:
      return SCENE3D_HALF_WALL_HEIGHT;
    default:
      return 0.0f;
  }
}

/* ---- one frame ---- */

/* How far the view's light travels level for each 0.8 it falls: about 53
 * degrees up. */
#define VIEW_LIGHT_ACROSS 0.6103278f
#define VIEW_LIGHT_DOWN   0.8f

/* The view's light, which its pictures of single squares are drawn in too.
 * It comes from SCENE3D_LIGHT_BEARING, the side of the sky the sun's mark is
 * on, so shadows fall away from the sun a player sees. */
static void viewFrameLight(Scene3dGpuFrame *frame) {
  scene3dLookLightDir(SCENE3D_LIGHT_BEARING, VIEW_LIGHT_ACROSS,
                      VIEW_LIGHT_DOWN, frame->lightDir);
  for (int i = 0; i < 3; i++) {
    frame->lightColour[i] = 0.60f;
    frame->ambient[i] = 0.50f;
  }
}

/* scene3dViewFrameBase, with the haze and shadows reaching out by reach
 * (viewReach) where the view's own zoom alone does not say how far. */
static void viewFrameBaseReach(Scene3dGpuFrame *frame,
                               const Scene3dCamera *cam, float zoom,
                               float reach, uint32_t quality) {
  /* The sky takes its horizon from this. */
  static const float sky[3] = {0.62f, 0.74f, 0.86f};
  memset(frame, 0, sizeof *frame);
  memcpy(frame->viewProj, cam->viewProj, sizeof frame->viewProj);
  memcpy(frame->cameraPos, cam->eye, sizeof frame->cameraPos);
  viewFrameLight(frame);
  for (int i = 0; i < 3; i++) {
    frame->clearColour[i] = sky[i];
    frame->fogColour[i] = sky[i];
  }
  frame->clearColour[3] = 1.0f;
  /* Measured from the eye, so it is pushed out by the eye's own distance
   * from what it looks at: the chase view hazes over within a few tens of
   * squares, and from straight above nothing in the picture is hazed. */
  float clearing = cam->slide > 0.6f ? (cam->slide - 0.6f) / 0.4f : 0.0f;
  clearing *= clearing * 400.0f;
  frame->fogStart =
      cam->distance + (13.0f + 12.0f * cam->slide + clearing) * reach;
  frame->fogEnd =
      cam->distance + (30.0f + 30.0f * cam->slide + clearing * 2.0f) * reach;
  /* The water moves by the drawer's own clock, which comes round at a point
   * where every motion in the shaders meets its start. Shadows lie on the
   * ground round what the camera looks at. */
  frame->time = 0.0f;
  frame->shadowStrength = VIEW_SHADOW_STRENGTH;
  memcpy(frame->shadowCentre, cam->target, sizeof frame->shadowCentre);
  frame->shadowRadius = (16.0f + 10.0f * cam->slide) * reach;
  frame->quality = quality;
  /* The blur at the top and bottom of the picture is for a camera pulled
   * back to look at the land. At the rig's own distance the picture is what
   * a player reads the game from, edge to edge, and stays sharp. */
  if (zoom < 1.5f) {
    frame->flags |= SCENE3D_FRAME_NO_TILT_SHIFT;
  }
  /* The place the focus blurs by distance keep sharp, and the tank the blur
   * of ground out of sight leaves alone: what the camera follows. */
  memcpy(frame->followed, cam->focus, sizeof frame->followed);
}

void scene3dViewFrameBase(Scene3dGpuFrame *frame, const Scene3dCamera *cam,
                          float zoom, uint32_t quality) {
  viewFrameBaseReach(frame, cam, zoom, zoom > 1.0f ? zoom : 1.0f, quality);
}

void scene3dViewBlursFrame(const Scene3dViewBlurs *blurs,
                           Scene3dGpuFrame *frame) {
  float dim = blurs->sightDim < 0.0f ? 0.0f
              : blurs->sightDim > 1.0f ? 1.0f
                                       : blurs->sightDim;
  frame->sightUndim = 1.0f - dim;
  frame->sightBlur = blurs->sightBlur > 0.0f ? blurs->sightBlur : 0.0f;
  if (blurs->sightLine) {
    frame->flags |= SCENE3D_FRAME_SIGHT_LINE;
  }
  frame->focusBlur = blurs->focusBlur < SCENE3D_FOCUS_KINDS
                         ? blurs->focusBlur
                         : SCENE3D_FOCUS_BUILT_IN;
  frame->focusStrength = blurs->focusStrength;
  if (frame->focusBlur != SCENE3D_FOCUS_OFF && blurs->focusStrength <= 0.0f) {
    frame->focusBlur = SCENE3D_FOCUS_OFF;
  }
}

const uint8_t *scene3dViewOwnColour(void) {
  return kViewOwnColour;
}

/* A host's own light over the frame's (scene3dViewSetLight). */
static void viewFrameHostLight(const Scene3dViewLight *l,
                               Scene3dGpuFrame *frame) {
  if (l->height > 0.0f) {
    float up = l->height * 0.017453292f;
    scene3dLookLightDir(l->bearing, cosf(up), sinf(up), frame->lightDir);
  } else {
    scene3dLookLightDir(l->bearing, VIEW_LIGHT_ACROSS, VIEW_LIGHT_DOWN,
                        frame->lightDir);
  }
  if (l->colours) {
    memcpy(frame->lightColour, l->sun, sizeof frame->lightColour);
    memcpy(frame->ambient, l->sky, sizeof frame->ambient);
  }
  if (l->fogEnd > l->fogStart) {
    frame->fogStart = l->fogStart;
    frame->fogEnd = l->fogEnd;
  }
  if (l->dusk) {
    for (int i = 0; i < 3; i++) {
      frame->lightColour[i] *= 0.22f;
      frame->ambient[i] *= 0.38f;
      frame->clearColour[i] *= 0.30f;
      frame->fogColour[i] *= 0.30f;
      frame->skyTop[i] *= 0.30f;
      frame->skyHorizon[i] *= 0.30f;
      frame->cloudColour[i] *= 0.40f;
    }
  }
}

static void viewFrameSetup(const Scene3dView *v, Scene3dGpuFrame *frame) {
  const Scene3dCamera *cam = &v->camera;
  viewFrameBaseReach(frame, cam, v->zoom, viewReach(v), v->quality);
  frame->detail = &v->detail;
  /* A turn to straight down is on its way to a flat map, which has no blur
   * and no clouds: both go as it turns. */
  frame->tiltShiftCut = v->topDown;
  if (v->grid) {
    frame->flags |= SCENE3D_FRAME_GRID;
    frame->gridStrength = v->gridStrength;
  }
  if (v->blursSet) {
    scene3dViewBlursFrame(&v->blurs, frame);
  }
  if (v->haveMarks) {
    frame->flags |= SCENE3D_FRAME_MARKS;
  }
  /* A skin's colours, with its haze laid about the eye's own distance as the
   * view's is. */
  scene3dLookFrame(&v->look, frame, cam->distance);
  /* The wet band along a shore, where the look and the quality draw one. */
  frame->shoreBand = scene3dLookShoreBandOfDetail(&v->look, &v->detail);
  /* With the eye above their sheet, clouds drift between it and the
     ground; below it, they are overhead. */
  if (v->clouds) {
    frame->clouds = scene3dCameraClouds(cam);
    frame->cloudsOverhead =
        v->cloudsOverhead ? scene3dCameraCloudsOverhead(cam) : 0.0f;
    frame->cloudLevel = scene3dCameraCloudLevel(cam);
    frame->cloudSize = scene3dCameraCloudSize();
    if (v->topDown > 0.0f) {
      float keep = v->topDown < 1.0f ? 1.0f - v->topDown : 0.0f;
      frame->clouds *= keep;
      frame->cloudsOverhead *= keep;
    }
  }
  if (v->lightSet) {
    viewFrameHostLight(&v->light, frame);
  }
  /* Kept to a window: nothing outside it is drawn, and its colour is there
     in place of the sky. A frame with no finish has nothing to put it over
     the sky with, so it has no sky and is cleared to it. */
  if (v->window.on) {
    frame->flags |= SCENE3D_FRAME_WINDOW;
    scene3dWindowEdges(&v->window, frame->window);
    memcpy(frame->windowColour, v->windowColour, sizeof frame->windowColour);
    if (!v->detail.finish) {
      frame->flags |= SCENE3D_FRAME_NO_SKY;
      memcpy(frame->clearColour, v->windowColour, 3 * sizeof(float));
      frame->clearColour[3] = 1.0f;
    }
  }
}

/* The beams built so far, all of them. */
static void viewDropBeams(Scene3dView *v) {
  for (int c = 0; c < v->beamColours; c++) {
    for (int step = 0; step < SCENE3D_BEAM_STEPS; step++) {
      if (v->beamMesh[c][step] != NULL) {
        scene3dGpuMeshDestroy(v->gpu, v->beamMesh[c][step]);
        v->beamMesh[c][step] = NULL;
      }
    }
  }
  v->beamColours = 0;
}

/* Which row of beamMesh holds the beams of this colour. A colour not met
 * before takes the next free row; -1 with none free, and that base has no
 * beam. A beam already drawn in the picture may not be dropped, so no row is
 * given up for another. */
static int viewBeamColour(Scene3dView *v, const uint8_t rgba[4]) {
  for (int c = 0; c < v->beamColours; c++) {
    if (memcmp(v->beamRgba[c], rgba, 4) == 0) {
      return c;
    }
  }
  if (v->beamColours == VIEW_BEAM_COLOURS) {
    return -1;
  }
  memcpy(v->beamRgba[v->beamColours], rgba, 4);
  return v->beamColours++;
}

/* A beam of light over each base within SCENE3D_BEAM_RANGE of the focus, in
 * the colour the base's own model is drawn in, rising from the middle of its
 * pad. The base squares are read from the map memory as the ground's
 * are, so a beam is drawn where the base is and says nothing of its owner
 * that its model and the status panel do not. Each beam is see-through and
 * is blended with the smoke, furthest first; the solid picture's depth hides
 * the part of it behind a wall, so over a wall in front of the base its upper
 * part still shows. A whole map's beams (scene3dViewSetBaseBeamsMap) are over
 * every base there is, and grow as the camera goes away. */
static void viewDrawBeams(Scene3dView *v, const OverviewMap *om,
                          const uint8_t *heights) {
  const Scene3dCamera *cam = &v->camera;
  /* Nothing to draw once the camera is high enough for every beam to have
   * faded. */
  const bool whole = v->baseBeamsMap;
  const float most = whole ? scene3dBeamMapStrength(cam->slide)
                           : scene3dBeamStrength(SCENE3D_BEAM_NEAR_FULL,
                                                 cam->slide);
  if (scene3dBeamStep(most) == 0) {
    return;
  }
  float fx = cam->focus[0], fz = cam->focus[2];
  int reach = whole ? MAP_ARRAY_SIZE : (int)SCENE3D_BEAM_RANGE + 1;
  int x0 = (int)floorf(fx) - reach, x1 = (int)floorf(fx) + reach;
  int y0 = (int)floorf(fz) - reach, y1 = (int)floorf(fz) + reach;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > MAP_ARRAY_SIZE - 1) x1 = MAP_ARRAY_SIZE - 1;
  if (y1 > MAP_ARRAY_SIZE - 1) y1 = MAP_ARRAY_SIZE - 1;
  for (int x = x0; x <= x1; x++) {
    for (int y = y0; y <= y1; y++) {
      uint8_t tile = om->tile[x][y];
      uint8_t rgba[4];
      if (!scene3dGroundBaseColour(tile, rgba)) {
        continue;
      }
      float dx = (float)x + 0.5f - fx, dz = (float)y + 0.5f - fz;
      int step = scene3dBeamStep(
          whole ? most
                : scene3dBeamStrength(sqrtf(dx * dx + dz * dz), cam->slide));
      if (step == 0) {
        continue;
      }
      scene3dGroundItemColourIn(v->seen, x, y, rgba);
      int colour = viewBeamColour(v, rgba);
      if (colour < 0) {
        continue;
      }
      Scene3dGpuMesh **mesh = &v->beamMesh[colour][step - 1];
      if (*mesh == NULL) {
        scene3dMeshClear(&v->scratch);
        if (!scene3dModelBeam(&v->scratch, rgba,
                              (float)step / (float)SCENE3D_BEAM_STEPS)) {
          continue;
        }
        Scene3dVramKind vramWas =
            scene3dGpuVramUse(v->gpu, SCENE3D_VRAM_MODELS);
        *mesh = scene3dGpuMeshCreate(v->gpu, &v->scratch);
        scene3dGpuVramUse(v->gpu, vramWas);
        if (*mesh == NULL) {
          continue;
        }
      }
      float px = (float)x + 0.5f;
      float pz = (float)y + 0.5f;
      float py = scene3dGroundHeightAtIn(v->seen, heights, px, pz) +
                 v->look.points.beamFoot;
      Scene3dGpuDraw draw;
      memset(&draw, 0, sizeof draw);
      draw.mesh = *mesh;
      scene3dMatModel(draw.model, px, py, pz, 0.0f, 1.0f);
      if (whole) {
        /* How big a square is drawn where this base is. */
        const float sp = sinf(cam->pitch), cp = cosf(cam->pitch);
        float off = (px - cam->eye[0]) * sinf(cam->yaw) * cp -
                    (py - cam->eye[1]) * sp -
                    (pz - cam->eye[2]) * cosf(cam->yaw) * cp;
        float wide = 1.0f, tall = 1.0f;
        if (!(off > 0.0f)) {
          continue;
        }
        scene3dBeamMapScale(1.0f / (2.0f * off * tanf(cam->fovY * 0.5f)),
                            &wide, &tall);
        for (int c = 0; c < 3; c++) {
          draw.model[c] *= wide;
          draw.model[4 + c] *= tall;
          draw.model[8 + c] *= wide;
        }
      }
      draw.flags = SCENE3D_DRAW_TWO_SIDED | SCENE3D_DRAW_NO_SHADOW;
      scene3dGpuFrameDraw(v->gpu, &draw);
    }
  }
}

/* How far an outline's line reaches into its square from the edge, and how
 * many pieces each side is laid in so that it follows the ground's slope. */
#define VIEW_OUTLINE_WIDTH  0.06f
#define VIEW_OUTLINE_PIECES 4

/* One side of an outlined square: a thin band on the ground from (ax, az)
 * to (bx, bz), reaching (nx, nz) into the square, each piece's corners
 * lifted to the ground under them. */
static void viewOutlineSide(Scene3dView *v, Scene3dMesh *m,
                            const uint8_t *heights, float lift, float ax,
                            float az, float bx, float bz, float nx, float nz,
                            const uint8_t rgba[4]) {
  float prev[2][3];
  for (int i = 0; i <= VIEW_OUTLINE_PIECES; i++) {
    float f = (float)i / (float)VIEW_OUTLINE_PIECES;
    float x = ax + (bx - ax) * f, z = az + (bz - az) * f;
    float edge[3] = {x, 0.0f, z};
    float inner[3] = {x + nx, 0.0f, z + nz};
    edge[1] = scene3dGroundHeightAtIn(v->seen, heights, edge[0], edge[2]) + lift;
    inner[1] = scene3dGroundHeightAtIn(v->seen, heights, inner[0], inner[2]) + lift;
    if (i > 0) {
      scene3dMeshAddQuad(m, prev[0], prev[1], inner, edge, NULL, rgba);
    }
    memcpy(prev[0], edge, sizeof edge);
    memcpy(prev[1], inner, sizeof inner);
  }
}

/* Lays the outlines of the squares the host asked for, in world space, when
 * the squares or the ground have changed since they were last laid. */
static void viewBuildOutlines(Scene3dView *v, const OverviewMap *om,
                              const uint8_t *heights) {
  static const uint8_t colour[4] = {255, 255, 255, 170};
  const float w = VIEW_OUTLINE_WIDTH;
  if (!v->outlinedStale && v->outlinedAtBuild == v->chunkBuilds) {
    return;
  }
  v->outlinedStale = false;
  v->outlinedAtBuild = v->chunkBuilds;
  scene3dMeshClear(&v->scratch);
  for (int i = 0; i < v->outlinedCount; i++) {
    int mx = v->outlined[i][0], my = v->outlined[i][1];
    float x0 = (float)mx, z0 = (float)my;
    float x1 = x0 + 1.0f, z1 = z0 + 1.0f;
    float lift = viewSquareTop(om, mx, my) + VIEW_MARKER_LIFT;
    viewOutlineSide(v, &v->scratch, heights, lift, x0, z0, x1, z0, 0.0f, w, colour);
    viewOutlineSide(v, &v->scratch, heights, lift, x1, z0 + w, x1, z1 - w, -w, 0.0f, colour);
    viewOutlineSide(v, &v->scratch, heights, lift, x1, z1, x0, z1, 0.0f, -w, colour);
    viewOutlineSide(v, &v->scratch, heights, lift, x0, z1 - w, x0, z0 + w, w, 0.0f, colour);
  }
  if (v->outlineMesh == NULL) {
    v->outlineMesh = scene3dGpuMeshCreate(v->gpu, &v->scratch);
  } else {
    scene3dGpuMeshUpdate(v->gpu, v->outlineMesh, &v->scratch);
  }
}

/* The Bubble camera's bubble on the ground (scene3dViewSetCameraBubbleShown):
 * how many pieces its circle is laid in, how wide its line and the dot at
 * its middle are, and how long a pop's flash lasts, in seconds. */
#define VIEW_BUBBLE_PIECES 64
#define VIEW_BUBBLE_LINE   0.07f
#define VIEW_BUBBLE_DOT    0.12f
#define VIEW_BUBBLE_FLASH  0.4f

/* Lays the bubble round the bubble's centre (cx, cz) on the ground in
 * v->bubbleMesh: a circle of SCENE3D_CAM_BUBBLE_RADIUS and a dot at the
 * middle, white while the tank is inside, orange while it pushes on the
 * edge and red while a pop's flash lasts. Gives whether there is a mesh to
 * draw. */
static bool viewBuildBubble(Scene3dView *v, const uint8_t *heights,
                            const Scene3dCamBubble *b, float dt) {
  static const uint8_t inside[4] = {255, 255, 255, 190};
  static const uint8_t pushing[4] = {255, 150, 30, 230};
  static const uint8_t popped[4] = {255, 40, 40, 255};
  const float r = SCENE3D_CAM_BUBBLE_RADIUS;
  const float w = VIEW_BUBBLE_LINE;
  const float lift = VIEW_MARKER_LIFT;
  const uint8_t *colour;
  if (b->popped) {
    v->bubbleFlash = VIEW_BUBBLE_FLASH;
  } else if (dt > 0.0f) {
    v->bubbleFlash -= dt;
    if (v->bubbleFlash < 0.0f) v->bubbleFlash = 0.0f;
  }
  colour = v->bubbleFlash > 0.0f ? popped : b->pushing ? pushing : inside;
  scene3dMeshClear(&v->scratch);
  for (int i = 0; i < VIEW_BUBBLE_PIECES; i++) {
    const float a0 = 2.0f * 3.14159265f * (float)i / (float)VIEW_BUBBLE_PIECES;
    const float a1 = 2.0f * 3.14159265f * (float)(i + 1) / (float)VIEW_BUBBLE_PIECES;
    const float s0 = sinf(a0), c0 = cosf(a0), s1 = sinf(a1), c1 = cosf(a1);
    /* Each piece a band from the circle inwards, the ground under each
       corner. */
    viewOutlineSide(v, &v->scratch, heights, lift, b->cx + s0 * r,
                    b->cz - c0 * r, b->cx + s1 * r, b->cz - c1 * r,
                    -sinf(0.5f * (a0 + a1)) * w, cosf(0.5f * (a0 + a1)) * w,
                    colour);
  }
  {
    /* The dot: a square on the ground at the middle. */
    const float d = VIEW_BUBBLE_DOT;
    const float y = scene3dGroundHeightAtIn(v->seen, heights, b->cx, b->cz) +
                    lift;
    float p0[3] = {b->cx - d, y, b->cz - d};
    float p1[3] = {b->cx + d, y, b->cz - d};
    float p2[3] = {b->cx + d, y, b->cz + d};
    float p3[3] = {b->cx - d, y, b->cz + d};
    scene3dMeshAddQuad(&v->scratch, p0, p1, p2, p3, NULL, colour);
  }
  if (v->bubbleMesh == NULL) {
    v->bubbleMesh = scene3dGpuMeshCreate(v->gpu, &v->scratch);
  } else {
    scene3dGpuMeshUpdate(v->gpu, v->bubbleMesh, &v->scratch);
  }
  return v->bubbleMesh != NULL;
}

static void viewDrawMarker(Scene3dView *v, const Scene3dGpuMesh *mesh, float x,
                           float y, float z) {
  Scene3dGpuDraw draw;
  if (mesh == NULL) {
    return;
  }
  memset(&draw, 0, sizeof draw);
  draw.mesh = mesh;
  scene3dMatModel(draw.model, x, y, z, 0.0f, 1.0f);
  draw.flags = SCENE3D_DRAW_BLEND | SCENE3D_DRAW_TWO_SIDED |
               SCENE3D_DRAW_NO_SHADOW;
  scene3dGpuFrameDraw(v->gpu, &draw);
}

SDL_Texture *scene3dViewRenderInput(Scene3dView *v, const Scene3dViewInput *in,
                                    int width, int height, float dt) {
  if (v == NULL || in == NULL || width < 1 || height < 1) {
    return NULL;
  }
  /* Nothing is built or drawn for a lost device. */
  if (scene3dGpuLost(v->gpu)) {
    return NULL;
  }
  Uint64 startNs = SDL_GetTicksNS();
  if (!viewEnsureTarget(v, width, height)) {
    return NULL;
  }
  viewTakePalette(v);
  /* The rig goes on from where it was, not from an eye put elsewhere. */
  if (v->rigKept) {
    v->camera = v->rigCamera;
    v->rigKept = false;
  }

  /* Kept to a window, the camera is straight above it (viewMoveCamera), and
   * everything that goes by the camera's slide, zoom or a turn to the map
   * goes by that: the top of the slide, no zoom and no turn. The host gives
   * its own again every frame, so they are back once the window goes. And
   * the picture is drawn from the map with every other square taken out. */
  Scene3dViewInput kept;
  if (v->window.on) {
    scene3dCameraSetSlide(&v->camera, 1.0f);
    v->zoom = 1.0f;
    v->topDown = 0.0f;
  }
  if (v->window.on && in->om != NULL) {
    const OverviewMap *masked = viewWindowMap(v, in->om);
    if (masked != NULL) {
      kept = *in;
      kept.om = masked;
      in = &kept;
    }
  }
  const OverviewMap *om = in->om;
  const uint8_t *heights = in->heights;
  v->lastHeights = heights;
  bool blackout = in->blackout;

  /* A stretch in which the view was not drawn, or drew only the black of a
   * player waiting to come back, leaves the entity builder comparing the
   * lists with what it remembers from before the stretch: every shell in
   * flight would be new and flash, every changed square fall at once, and a
   * tank that has gone could be given a wreck. The builder is told, and its
   * first build after the stretch compares nothing with the one before. */
  bool gap = !v->steady && v->lastRenderNs != 0 &&
             startNs - v->lastRenderNs > VIEW_GAP_NS;
  if (gap || (v->lastBlackout && !blackout)) {
    scene3dEntitiesNoteGapIn(v->entities);
    v->trackCount = 0;
  }
  if (gap) {
    /* The ground is shown as it is now, not faded into from how it was
     * when the view was last drawn. */
    scene3dRevealSettle(v->reveal);
  }
  v->lastRenderNs = startNs;
  v->lastBlackout = blackout;

  v->sightDrawn = false;
  v->labelCount = 0;
  v->labelOwnerCount = 0;
  v->tankCount = 0;
  v->builderCount = 0;
  v->pillCount = 0;
  v->statChunks = 0;
  v->statWaiting = 0;
  v->buildsThisFrame = 0;
  v->buildFrameNs = SDL_GetTicksNS();
  v->statModels = 0;

  int total = 0;
  /* What the world moves on by in this frame: nothing while the game is
   * paused, the host's step where it gave one (a replay's pace), and else
   * the frame's dt. Everything in the world that moves by itself goes by it,
   * and the smoothing of things towards where the lists have them stands
   * still with it; the camera and the labels go by dt and answer the player
   * while the world stands still. */
  bool still = v->paused || (v->worldStepGiven && !(v->worldStep > 0.0f));
  float worldDt = still               ? 0.0f
                  : v->worldStepGiven ? v->worldStep
                                      : dt;
  v->worldStepGiven = false;
  /* The time the frame is drawn at, which the water's waves move by, read
   * once so that a boat riding them is placed by the same. A host's own
   * clock (scene3dViewSetClock) is its to hold still. */
  float frameTime = scene3dGpuClock(v->clock);
  if (v->clock == 0.0f) {
    frameTime = scene3dWorldClockFrame(&v->world, frameTime, dt, worldDt, still);
  }
  /* The camera's shake runs down by the world's time too. */
  v->camera.shakeStepGiven = true;
  v->camera.shakeStep = worldDt;
  if (om != NULL && !blackout) {
    scene3dEntitiesAdvanceIn(v->entities, worldDt);
    scene3dEntitiesSetSwellTimeIn(v->entities, frameTime);
    if (in->haveSelfAlive) {
      scene3dEntitiesNoteSelfAliveIn(v->entities, in->selfAlive);
    }
    scene3dEntitiesSetDamageIn(v->entities, v->playerDamage, MAX_TANKS);
    /* A skin's explosion is drawn as it is, at any quality. */
    scene3dEntitiesSetSkinBurstsIn(v->entities, scene3dSkinBursts(v->skin));
    /* The gulls and ducks: the built-in ones for no skin or one of 2D art
     * alone, and otherwise only those the skin's files give. */
    {
      bool gulls, ducks;
      scene3dSkinWaterBirds(v->skin, v->lookOwn, &gulls, &ducks);
      scene3dEntitiesSetWaterBirdsIn(v->entities, gulls, ducks);
    }
    /* Where the swamp shows water, for its bubbles. Ground drawn from the
     * tile sheet shows the sheet's swamp and none of the view's pools, so it
     * counts as a swamp image of which nothing is known. */
    scene3dEntitiesSetSwampIn(
        v->entities,
        v->groundTiles ? (1u << SCENE3D_SURFACE_SWAMP) : v->groundSurfaces,
        v->groundTiles ? NULL : v->swampWater, v->swampSide,
        scene3dLookRepeat(&v->look, SCENE3D_SURFACE_SWAMP));
    /* The skin's trees, each variant it gives from its files and the rest
     * built in: the forests pick among as many, and the felled ones fall
     * as their kind does. */
    {
      uint32_t given = 0u;
      int slots = viewTreeSlots(v, &given);
      if (scene3dGroundSeenSetTrees(v->seen, v->look.trees, slots)) {
        viewDropChunks(v);
      }
      scene3dEntitiesSetTreesIn(
          v->entities, slots, given,
          v->look.trees == SCENE3D_TREES_FIRS ||
              (v->look.trees == SCENE3D_TREES_OWN &&
               v->look.style == SCENE3D_STYLE_MINIATURE));
    }
    /* The camera is placed after the build, from what it places, so the
     * builder goes by where the eye was in the last frame. */
    scene3dEntitiesSetEyeIn(v->entities, v->haveLast ? v->camera.eye : NULL);
    /* The tanks' barrels turn about their model's gun parts. */
    if (in->tanks != NULL && in->tanks->numTanksScreen > 0) {
      viewTellPoints(v);
    }
    total = scene3dEntitiesBuildIn(v->entities, v->placements,
                                   VIEW_MAX_PLACEMENTS,
                                 in->tanks, in->lgms, in->bullets, om, heights);
    {
      /* The craters the ground was built round that the drawer no longer
         plays filling are built as they are now. */
      float rows[SCENE3D_FLOODING_MAX * SCENE3D_FLOOD_ROWS][4];
      int playing = scene3dEntitiesFloodingIn(v->entities, rows,
                                              SCENE3D_FLOODING_MAX);
      scene3dGroundSeenKeepFloods(v->seen, (const float (*)[4])rows, playing,
                                  v->dirty);
    }
    if (total > VIEW_MAX_PLACEMENTS) {
      total = VIEW_MAX_PLACEMENTS;
    }
    if (v->havePlayerRgba) {
      for (int i = 0; i < total; i++) {
        Scene3dPlacement *p = &v->placements[i];
        if (p->playerNum < MAX_TANKS &&
            (p->kind == SCENE3D_MODEL_TANK ||
             p->kind == SCENE3D_MODEL_TANK_BOAT)) {
          memcpy(p->rgba, v->playerRgba[p->playerNum], 4);
        }
      }
    }
  }
  if (!v->havePlayerRgba) {
    for (int i = 0; i < total; i++) {
      Scene3dPlacement *p = &v->placements[i];
      if ((p->flags & SCENE3D_ENT_SELF) && viewKindIsTank(p->kind) &&
          memcmp(p->rgba, kScene3dColourSelf, 4) == 0) {
        memcpy(p->rgba, viewOwnColour(v), 4);
      }
    }
  }
  if (om != NULL && !blackout) {
    total += viewChimneySmoke(v, total, worldDt);
  }
  viewSmoothPlacements(v, total, dt, still);
  const Scene3dPlacement *self = NULL;
  for (int i = 0; i < total; i++) {
    if ((v->placements[i].flags & SCENE3D_ENT_SELF) &&
        viewKindIsTank(v->placements[i].kind)) {
      self = &v->placements[i];
      break;
    }
  }

  scene3dCameraSetViewport(&v->camera, (float)width, (float)height);
  viewMoveCamera(v, in, self, total, dt);
  if (v->eyeFixed) {
    v->rigCamera = v->camera;
    v->rigKept = true;
    viewFixEye(v);
  }

  Scene3dGpuFrame frame;
  viewFrameSetup(v, &frame);
  frame.time = frameTime;
  if (blackout) {
    /* Nothing of the world is drawn while the player waits to come back, and
     * the picture is black, not an empty sky: the sky, its sun, moon, stars
     * and clouds and the sea beyond the map go with the ground and come back
     * with it. */
    scene3dLookBlackout(&frame);
  }
  {
    /* The blur at the top and bottom of a picture taken from far above
     * leaves the tank the view is about sharp: the player's own, or the one
     * a host marked. */
    const Scene3dPlacement *sharp =
        v->markPlayer == SCENE3D_VIEW_MARK_SELF ? self : NULL;
    for (int i = 0; i < total && v->markPlayer >= 0; i++) {
      const Scene3dPlacement *p = &v->placements[i];
      if ((p->kind == SCENE3D_MODEL_TANK || p->kind == SCENE3D_MODEL_TANK_BOAT) &&
          !(p->flags & SCENE3D_ENT_EFFECT) && (int)p->playerNum == v->markPlayer) {
        sharp = p;
        break;
      }
    }
    if (sharp == NULL) sharp = self;
    if (sharp != NULL) {
      frame.flags |= SCENE3D_FRAME_FOCUS;
      memcpy(frame.focus, sharp->pos, sizeof frame.focus);
    }
  }
  /* A new skin's images for the ground go to the drawer before the frame
   * that draws them begins. */
  viewSyncGroundImages(v);
  if (!scene3dGpuFrameBegin(v->gpu, v->target, &frame)) {
    return NULL;
  }

  if (om != NULL && !blackout) {
    const Scene3dCamera *cam = &v->camera;
    float forward[3];
    for (int c = 0; c < 3; c++) {
      forward[c] = (cam->target[c] - cam->eye[c]) / cam->distance;
    }

    viewSyncGround(v, om, heights);
    if (v->revealSettleOwed) {
      scene3dRevealSettle(v->reveal);
      v->revealSettleOwed = false;
    }
    viewFlagsStep(v, om, worldDt);
    /* Squares coming into sight brighten and those going out of it dim, in
     * the drawer, so no chunk is built again for it. Nothing comes into
     * sight or goes out of it while the game is paused, so a change made
     * before it stands half done until the world goes on. A skin's
     * RevealSpeed runs this clock faster (Scene3dLook.revealSpeed). */
    scene3dRevealStepAt(v->reveal, worldDt, v->look.revealSpeed);
    bool revealed = scene3dRevealTexels(v->reveal, v->litTexels);
    if (revealed) {
      v->litSent = false;
    }
    /* The marks are the lit map's blue, which the reveal writes as 255 on
     * every texel it changes. */
    if (v->marksStale || (revealed && v->haveMarks)) {
      scene3dOverlayMarkTexels(v->haveMarks ? v->marks : NULL, v->litTexels);
      v->marksStale = false;
      v->litSent = false;
    }
    if (!v->litSent || v->litTiles != v->groundTiles) {
      v->litSent = scene3dGpuSetLitMap(v->gpu, v->litTexels, v->groundTiles);
      v->litTiles = v->groundTiles;
    }
    Scene3dGpuDraw draw;
    memset(&draw, 0, sizeof draw);
    scene3dMatIdentity(draw.model);
    draw.texture = v->groundTiles ? v->atlasTex : NULL;
    draw.flags = SCENE3D_DRAW_LIT | SCENE3D_DRAW_GROUND;
    /* A chunk whose ground changed is built again, and a tank crossing a
     * square changes several at once. Only the VIEW_REBUILDS_A_FRAME nearest
     * what the camera looks at are started this frame, on the ground
     * builder's threads, and drawn as they were until they are done, a
     * frame or two later; the others wait for a later frame. A builder with
     * no threads builds one a frame, here. A chunk with nothing built yet
     * does not wait for these: it is started on the threads before them
     * (viewStartFirstBuilds), or built here and now (viewChunkReady). */
    int rebuild[VIEW_REBUILDS_A_FRAME];
    float rebuildDist[VIEW_REBUILDS_A_FRAME];
    int rebuildCount = 0;
    int rebuildMax = scene3dGroundBuilderThreads(v->builder) > 0
                         ? VIEW_REBUILDS_A_FRAME
                         : VIEW_REBUILDS_A_FRAME_HERE;
    /* What the builder finished since the last frame goes in first. */
    viewTakeChunks(v);
    float drawReach = VIEW_DRAW_RADIUS * viewReach(v) + VIEW_CHUNK_RADIUS;
    Scene3dChunkReachCamera reachCam;
    viewChunkReachCamera(v, forward, drawReach, &reachCam);
    if (viewFirstBuildsAway(v)) {
      viewStartFirstBuilds(v, om, heights, &reachCam);
    }
    bool substitutes = scene3dOverlayActive(&v->overlay);
    viewBuildSubstitutes(v, om, heights, drawReach, forward);
    for (int cy = 0; cy < SCENE3D_CHUNKS_ACROSS; cy++) {
      for (int cx = 0; cx < SCENE3D_CHUNKS_ACROSS; cx++) {
        int index = SCENE3D_CHUNK_INDEX(cx, cy);
        if (!v->dirty[index] || v->chunk[index] == NULL ||
            v->building[index]) {
          continue;
        }
        float mx = ((float)cx + 0.5f) * SCENE3D_CHUNK_SQUARES;
        float mz = ((float)cy + 0.5f) * SCENE3D_CHUNK_SQUARES;
        float dx = mx - cam->target[0], dz = mz - cam->target[2];
        float dist = dx * dx + dz * dz;
        if (dist > drawReach * drawReach) {
          continue;
        }
        /* The draw below leaves out a chunk behind the eye, and one it
         * leaves out is not built: listed here it would stay changed and
         * hold its place in the list every frame, in front of changed
         * ground the camera does show. */
        float along = (mx - cam->eye[0]) * forward[0] +
                      (0.0f - cam->eye[1]) * forward[1] +
                      (mz - cam->eye[2]) * forward[2];
        if (along < -VIEW_CHUNK_RADIUS) {
          continue;
        }
        int at = rebuildCount;
        while (at > 0 && rebuildDist[at - 1] > dist) {
          at--;
        }
        if (at >= rebuildMax) {
          continue;
        }
        if (rebuildCount < rebuildMax) {
          rebuildCount++;
        }
        for (int k = rebuildCount - 1; k > at; k--) {
          rebuild[k] = rebuild[k - 1];
          rebuildDist[k] = rebuildDist[k - 1];
        }
        rebuild[at] = index;
        rebuildDist[at] = dist;
      }
    }
    for (int cy = 0; cy < SCENE3D_CHUNKS_ACROSS; cy++) {
      for (int cx = 0; cx < SCENE3D_CHUNKS_ACROSS; cx++) {
        /* Out of the draw's reach, or behind the eye by more than its own
         * size: none of it shows. */
        Scene3dChunkReach reach = viewChunkReachOf(&reachCam, cx, cy);
        if (reach != SCENE3D_CHUNK_SHOWN && reach != SCENE3D_CHUNK_HERE) {
          continue;
        }
        bool mayRebuild = false;
        for (int k = 0; k < rebuildCount; k++) {
          if (rebuild[k] == SCENE3D_CHUNK_INDEX(cx, cy)) {
            mayRebuild = true;
          }
        }
        int index = SCENE3D_CHUNK_INDEX(cx, cy);
        bool ready = viewChunkReady(v, om, heights, cx, cy, mayRebuild,
                                    reach == SCENE3D_CHUNK_HERE);
        /* A chunk over substitute squares is drawn from its build with them
         * in, once there is one; the map's own is kept up to date for when
         * they go. */
        draw.mesh = ready ? v->chunk[index] : NULL;
        const ViewChunkImages *images = v->chunkImages[index];
        if (substitutes && v->overlay.used[index] &&
            v->subChunk[index] != NULL) {
          draw.mesh = v->subChunk[index];
          images = v->subImages[index];
        }
        if (draw.mesh == NULL) {
          continue;
        }
        scene3dGpuFrameDraw(v->gpu, &draw);
        viewDrawChunkImages(v, images, &draw);
        v->statChunks++;
      }
    }

    for (int i = 0; i < total; i++) {
      const Scene3dPlacement *p = &v->placements[i];
      const ViewModel *model = viewModel(v, p->kind, p->param, p->rgba);
      Scene3dPlacement whole;
      if (model == NULL) {
        continue;
      }
      if (p->turret != 0.0f && !model->turret) {
        /* A model with no turret is drawn whole, facing where it aims. */
        whole = *p;
        whole.heading += whole.turret;
        whole.turret = 0.0f;
        p = &whole;
      }
      memset(&draw, 0, sizeof draw);
      draw.mesh = model->mesh;
      draw.texture = model->texture;
      viewDrawMaps(&draw, model->maps);
      if (model->texture != NULL) {
        /* A textured track's coordinates run round it as the built-in's
         * links do. */
        for (int side = 0; side < 2; side++) {
          scene3dTrackShift(model->advance[side], p->trackLinks[side],
                            draw.track[side]);
          draw.track[side][2] = model->advance[side][0];
          draw.track[side][3] = model->advance[side][1];
        }
      }
      scene3dEntityPlaceMatrixIn(v->entities, p, draw.model);
      memcpy(draw.anim, p->anim, sizeof draw.anim);
      /* A track with no texture of its own is drawn one steady colour, its
       * links at full blur: otherwise the shader's light and dark links
       * (0.55 and 1.75 of the track's colour, bright enough to bloom) would
       * run along the tread as the tank drives and flash white and grey. A
       * textured track keeps its links' motion and smear. */
      for (int side = 0; side < 2; side++) {
        if (model->texture == NULL ||
            (model->advance[side][0] == 0.0f &&
             model->advance[side][1] == 0.0f)) {
          draw.anim[side == 0 ? SCENE3D_ANIM_TRACK_LEFT
                              : SCENE3D_ANIM_TRACK_RIGHT] =
              scene3dAnimTrack(0.0f, 1.0f);
        }
      }
      memcpy(draw.swell, p->swell, sizeof p->swell);
      if (p->gun != 0.0f && model->gun) {
        /* The barrel raised about its gun parts' back end. */
        draw.gun[0] = p->gun;
        draw.gun[1] = model->gunPivot[0];
        draw.gun[2] = -model->gunPivot[1];
      }
      if (p->turret != 0.0f) {
        /* The turret and gun turned apart from the hull, to the aim. */
        draw.turret[0] = p->turret;
        draw.turret[1] = model->turretPivot[0];
        draw.turret[2] = model->turretPivot[1];
      }
      draw.flags |= SCENE3D_DRAW_ANIM;
      if (p->kind == SCENE3D_MODEL_EXPLOSION ||
          (p->flags & SCENE3D_ENT_EFFECT)) {
        draw.flags |= SCENE3D_DRAW_NO_SHADOW;
      }
      /* A shell shows over smoke and fire, which are drawn all at once, and
       * so do the streamers a big blast throws. */
      if (p->kind == SCENE3D_MODEL_SHELL ||
          (p->kind == SCENE3D_MODEL_DEBRIS && p->param >= SCENE3D_STREAMERS &&
           p->param < SCENE3D_STREAMERS + SCENE3D_STREAMER_STAGES)) {
        draw.flags |= SCENE3D_DRAW_OVER_SMOKE;
      } else if (p->kind == SCENE3D_MODEL_DEBRIS ||
                 p->kind == SCENE3D_MODEL_SPARKS) {
        draw.flags |= SCENE3D_DRAW_FADES;
      }
      /* The boarding a builder works inside hides him as a wall does. */
      if (p->kind == SCENE3D_MODEL_SCAFFOLD) {
        draw.flags |= SCENE3D_DRAW_WALL;
      }
      /* The trees are cut away where they hide a tank or a builder, the
       * ones the entity builder clears them for. */
      if (!(p->flags & SCENE3D_ENT_EFFECT)) {
        if (p->kind == SCENE3D_MODEL_TANK ||
            p->kind == SCENE3D_MODEL_TANK_BOAT) {
          draw.cut = (p->flags & SCENE3D_ENT_ENEMY)  ? SCENE3D_CUT_ENEMY
                     : (p->flags & SCENE3D_ENT_ALLY) ? SCENE3D_CUT_ALLY
                                                     : SCENE3D_CUT_SELF;
        } else if (p->kind == SCENE3D_MODEL_BUILDER ||
                   p->kind == SCENE3D_MODEL_BUILDER_CHUTE) {
          /* The player's own builder yellow like his tank, and every
           * other builder white, an ally's or an enemy's alike: the 2D
           * view does not show whose a builder is either. */
          draw.cut = (p->flags & SCENE3D_ENT_SELF) ? SCENE3D_CUT_SELF
                                                   : SCENE3D_CUT_BUILDER;
        }
      }
      scene3dGpuFrameDraw(v->gpu, &draw);
      v->statModels++;
      /* A tank's aerial, which shows where it is over a wall, flying its
       * player's picture where the host gave one and the pennant
       * otherwise. */
      Scene3dAerialPiece aerial[SCENE3D_AERIAL_PIECES + 1];
      int pieces = scene3dEntityAerialIn(v->entities, p, aerial);
      const Scene3dGpuTexture *picture =
          pieces > 0 && p->playerNum < MAX_TANKS ? v->tankPicture[p->playerNum]
                                                 : NULL;
      if (picture != NULL) {
        scene3dEntityAerialFlagIn(v->entities, aerial, &aerial[pieces]);
        pieces++;
      }
      for (int k = 0; k < pieces; k++) {
        const ViewModel *piece =
            viewModel(v, SCENE3D_MODEL_AERIAL, aerial[k].param, aerial[k].rgba);
        if (piece == NULL) {
          continue;
        }
        memset(&draw, 0, sizeof draw);
        draw.mesh = piece->mesh;
        if (k == SCENE3D_AERIAL_PIECES) {
          draw.texture = picture;
        }
        memcpy(draw.model, aerial[k].model, sizeof draw.model);
        scene3dGpuFrameDraw(v->gpu, &draw);
        v->statModels++;
      }

      bool tank =(p->kind == SCENE3D_MODEL_TANK ||
                   p->kind == SCENE3D_MODEL_TANK_BOAT) &&
                  !(p->flags & SCENE3D_ENT_EFFECT);
      if (p->kind == SCENE3D_MODEL_BUILDER && v->builderCount < MAX_TANKS) {
        float *b = v->builderLift[v->builderCount++];
        b[0] = p->pos[0];
        b[1] = p->pos[2];
        b[2] = p->pos[1] - scene3dGroundHeightAtIn(v->seen, v->lastHeights,
                                                   p->pos[0], p->pos[2]);
      }
      if (tank) {
        viewAddTank(v, p);
        int owner = viewAddLabelOwner(v, p->pos, 0.65f, 0.75f, true);
        if (v->labelSelf || !(p->flags & SCENE3D_ENT_SELF)) {
          float world[3] = {p->pos[0], p->pos[1] + VIEW_NAME_HEIGHT, p->pos[2]};
          /* From above, a point over the tank is drawn on the tank: the name
           * is moved up the picture so it sits clear of the hull. */
          viewAddLabel(v, world, viewNameRaise(cam), SCENE3D_LABEL_TANK,
                       p->rgba, p->name, (uint16_t)p->playerNum, owner);
        }
      }
    }
    if (v->baseBeams) {
      viewDrawBeams(v, om, heights);
    }
    viewItemLabels(v, in);
    viewLayoutLabels(v, dt);

    const Scene3dPlacement *marked =
        v->markPlayer == SCENE3D_VIEW_MARK_SELF ? self : NULL;
    for (int i = 0; i < total && v->markPlayer >= 0; i++) {
      const Scene3dPlacement *p = &v->placements[i];
      if ((p->kind == SCENE3D_MODEL_TANK || p->kind == SCENE3D_MODEL_TANK_BOAT) &&
          (int)p->playerNum == v->markPlayer) {
        marked = p;
        break;
      }
    }
    if (marked != NULL) {
      viewDrawMarker(v, v->selfMesh, marked->pos[0],
                     scene3dGroundHeightAtIn(v->seen, heights, marked->pos[0],
                                           marked->pos[2]) +
                         VIEW_MARKER_LIFT,
                     marked->pos[2]);
    }

    if (self != NULL && in->haveGunsight && !v->sightHidden) {
      float x = (float)in->gunsightX + (float)in->gunsightPx / 16.0f +
                VIEW_GUNSIGHT_HALF;
      float z = (float)in->gunsightY + (float)in->gunsightPy / 16.0f +
                VIEW_GUNSIGHT_HALF;
      /* On the ground, at the foot of a wall, half wall or pillbox on the
         square, as the hover marker is: it marks the spot and does not jump
         up onto a roof as its middle crosses into the square. A wall in
         front or the square's own wall hides it; the host's outline over
         the picture (scene3dViewGunsightOutline) still shows it there. */
      viewDrawMarker(v, v->gunsightMesh, x,
                     scene3dGroundHeightAtIn(v->seen, heights, x, z) +
                         VIEW_MARKER_LIFT,
                     z);
      v->sightDrawn = true;
      v->sightX = x;
      v->sightZ = z;
    }
    if (v->hoverX >= 0) {
      /* On the ground, at the foot of a wall on the square, as the square is
         picked (scene3dViewPickSquare). A wall in front or the square's own
         wall hides it; the host's outline over the picture
         (scene3dViewHoverOutline) still shows it there. */
      float x = (float)v->hoverX, z = (float)v->hoverY;
      viewDrawMarker(v, v->hoverFaint ? v->hoverFaintMesh : v->hoverMesh, x,
                     scene3dGroundHeightAtIn(v->seen, heights, x + 0.5f, z + 0.5f) +
                         VIEW_MARKER_LIFT,
                     z);
    }
    if (v->outlinedCount > 0) {
      viewBuildOutlines(v, om, heights);
      /* The outlines are laid in world space already. */
      viewDrawMarker(v, v->outlineMesh, 0.0f, 0.0f, 0.0f);
    }
    /* The Bubble camera's bubble, while it is the camera's way of facing:
       it is laid in world space. */
    if (v->bubbleShown && v->camera.bubble.valid &&
        v->camera.headingMode == SCENE3D_CAM_HEADING_BUBBLE) {
      if (viewBuildBubble(v, heights, &v->camera.bubble, dt)) {
        viewDrawMarker(v, v->bubbleMesh, 0.0f, 0.0f, 0.0f);
      }
    } else {
      v->bubbleFlash = 0.0f;
    }
  }

  if (om != NULL && !blackout) {
    viewBuildAhead(v);
  }
  if (!scene3dGpuFrameEnd(v->gpu)) {
    return NULL;
  }
  v->statMs = (float)(SDL_GetTicksNS() - startNs) / 1.0e6f;
  if (!v->firstFrameDrawn) {
    /* With the view's making, the time from the switch to the first
     * picture: what the frame built of the ground is in it. */
    v->firstFrameDrawn = true;
    SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
                 "scene3d: a view's first frame drawn in %.1f ms, %.1f ms "
                 "after the view was made; %u ground chunks built, %d left "
                 "to the builder's threads",
                 (double)v->statMs, (double)(startNs - v->madeNs) / 1.0e6,
                 v->chunkBuilds, v->statWaiting);
  }
  return v->targetTex;
}

SDL_Texture *scene3dViewRenderParts(Scene3dView *v,
                                    const Scene3dViewParts *parts, int width,
                                    int height, float dt) {
  Scene3dViewInput in;
  if (parts == NULL) {
    return NULL;
  }
  memset(&in, 0, sizeof in);
  in.om = parts->map;
  in.tanks = parts->tanks;
  in.lgms = parts->lgms;
  in.bullets = parts->bullets;
  in.heights = parts->heights;
  return scene3dViewRenderInput(v, &in, width, height, dt);
}

/* ---- pictures of single squares ---- */

/* Where in an otherwise empty map memory the square is built: the middle of
 * a chunk, so that chunk is the only one with anything in it. */
#define VIEW_PICTURE_SQUARE 104
/* The way the eye looks at the square: its angle above the ground, and how
 * far round from the light's bearing (SCENE3D_LIGHT_BEARING) it stands,
 * clockwise, in radians. Standing nearly where the light comes from it sees
 * the sides the light falls on. */
#define VIEW_PICTURE_PITCH 0.62f
#define VIEW_PICTURE_TURN  (-0.061f)
/* The part of the picture's side left clear beyond what is drawn, at each
 * edge. */
#define VIEW_PICTURE_MARGIN 0.04f
/* The clock the picture is drawn at, so a tree's sway is the same each time
 * the picture is made. */
#define VIEW_PICTURE_TIME 1.0f

static void viewDropSquarePicture(Scene3dView *v, ViewSquarePicture *p) {
  if (p->tex != NULL) {
    SDL_DestroyTexture(p->tex);
    p->tex = NULL;
  }
  if (p->target != NULL) {
    scene3dGpuTargetDestroy(v->gpu, p->target);
    p->target = NULL;
  }
  p->size = 0;
  p->drawn = false;
}

static void viewDropSquarePictures(Scene3dView *v) {
  for (int i = 0; i < SCENE3D_VIEW_SQUARE_PICTURES; i++) {
    viewDropSquarePicture(v, &v->squarePics[i]);
  }
}

/* Keeps the triangles of a mesh that belong to the square whose north west
 * corner is (x0, z0): those whose middle is on it, and those standing up off
 * the ground whose middle is near it, which is a tree's crown reaching past
 * the square's edge. The rest are the ground round it. Sets the bounds of
 * what is kept; false when nothing is. */
static bool viewKeepSquare(Scene3dMesh *m, float x0, float z0, float lo[3],
                           float hi[3]) {
  const float edge = 0.001f, reach = 0.3f, standing = 0.02f;
  uint32_t kept = 0;
  for (uint32_t i = 0; i + 2 < m->indexCount; i += 3) {
    const Scene3dVertex *a = &m->verts[m->indices[i]];
    const Scene3dVertex *b = &m->verts[m->indices[i + 1]];
    const Scene3dVertex *c = &m->verts[m->indices[i + 2]];
    float cx = (a->pos[0] + b->pos[0] + c->pos[0]) / 3.0f - x0;
    float cy = (a->pos[1] + b->pos[1] + c->pos[1]) / 3.0f;
    float cz = (a->pos[2] + b->pos[2] + c->pos[2]) / 3.0f - z0;
    float out = cy > standing ? reach : edge;
    if (cx < -out || cz < -out || cx > 1.0f + out || cz > 1.0f + out) {
      continue;
    }
    for (int k = 0; k < 3; k++) {
      const Scene3dVertex *vert = &m->verts[m->indices[i + k]];
      for (int axis = 0; axis < 3; axis++) {
        float at = vert->pos[axis];
        if (kept == 0 && k == 0) {
          lo[axis] = hi[axis] = at;
        } else {
          if (at < lo[axis]) lo[axis] = at;
          if (at > hi[axis]) hi[axis] = at;
        }
      }
      m->indices[kept + (uint32_t)k] = m->indices[i + (uint32_t)k];
    }
    kept += 3;
  }
  m->indexCount = kept;
  return kept > 0;
}

/* The point a fraction t of the way from a to b, every part of the vertex
 * taken along with it. */
static void viewLerpVertex(Scene3dVertex *out, const Scene3dVertex *a,
                           const Scene3dVertex *b, float t) {
  for (int k = 0; k < 3; k++) {
    out->pos[k] = a->pos[k] + (b->pos[k] - a->pos[k]) * t;
    out->normal[k] = a->normal[k] + (b->normal[k] - a->normal[k]) * t;
  }
  for (int k = 0; k < 2; k++) {
    out->uv[k] = a->uv[k] + (b->uv[k] - a->uv[k]) * t;
    out->tag[k] = a->tag[k] + (b->tag[k] - a->tag[k]) * t;
  }
  for (int k = 0; k < 4; k++) {
    out->rgba[k] = (uint8_t)((float)a->rgba[k] +
                             ((float)b->rgba[k] - (float)a->rgba[k]) * t +
                             0.5f);
  }
}

/* The most corners a triangle cut to a square can have. */
#define VIEW_CLIP_MAX 8

/* Adds to the mesh the part over the square whose north west corner is
 * (x0, z0) of each triangle lying on the ground whose middle is off the
 * square but which reaches over it: the ground of a run of level squares is
 * built as a few long triangles, whose middles may all lie off any one
 * square of it. viewKeepSquare then keeps the parts and drops the rest. */
static void viewCutToSquare(Scene3dMesh *m, float x0, float z0) {
  const float edge = 0.001f, standing = 0.02f;
  const uint32_t count = m->indexCount;
  for (uint32_t i = 0; i + 2 < count; i += 3) {
    Scene3dVertex poly[VIEW_CLIP_MAX], next[VIEW_CLIP_MAX];
    int n = 3;
    for (int k = 0; k < 3; k++) {
      poly[k] = m->verts[m->indices[i + (uint32_t)k]];
    }
    float cx = (poly[0].pos[0] + poly[1].pos[0] + poly[2].pos[0]) / 3.0f - x0;
    float cy = (poly[0].pos[1] + poly[1].pos[1] + poly[2].pos[1]) / 3.0f;
    float cz = (poly[0].pos[2] + poly[1].pos[2] + poly[2].pos[2]) / 3.0f - z0;
    if (cy > standing || (cx >= -edge && cz >= -edge && cx <= 1.0f + edge &&
                          cz <= 1.0f + edge)) {
      continue;
    }
    /* Cut against x >= x0, x <= x0 + 1, z >= z0 and z <= z0 + 1 in turn. */
    for (int side = 0; side < 4 && n >= 3; side++) {
      int axis = side < 2 ? 0 : 2;
      float bound = (side & 1) ? (axis == 0 ? x0 : z0) + 1.0f
                               : (axis == 0 ? x0 : z0);
      float sign = (side & 1) ? -1.0f : 1.0f;
      int m2 = 0;
      for (int k = 0; k < n; k++) {
        const Scene3dVertex *a = &poly[k];
        const Scene3dVertex *b = &poly[(k + 1) % n];
        float da = (a->pos[axis] - bound) * sign;
        float db = (b->pos[axis] - bound) * sign;
        if (da >= 0.0f && m2 < VIEW_CLIP_MAX) {
          next[m2++] = *a;
        }
        if (((da >= 0.0f) != (db >= 0.0f)) && m2 < VIEW_CLIP_MAX) {
          viewLerpVertex(&next[m2++], a, b, da / (da - db));
        }
      }
      n = m2;
      memcpy(poly, next, sizeof(Scene3dVertex) * (size_t)n);
    }
    if (n < 3) {
      continue;
    }
    float area = 0.0f;
    for (int k = 0; k < n; k++) {
      const Scene3dVertex *a = &poly[k];
      const Scene3dVertex *b = &poly[(k + 1) % n];
      area += a->pos[0] * b->pos[2] - b->pos[0] * a->pos[2];
    }
    if (fabsf(area) < 1.0e-5f ||
        !scene3dMeshReserve(m, (uint32_t)n, (uint32_t)(n - 2) * 3u)) {
      continue;
    }
    uint32_t first = m->vertCount;
    for (int k = 0; k < n; k++) {
      m->verts[m->vertCount++] = poly[k];
    }
    for (int k = 1; k + 1 < n; k++) {
      m->indices[m->indexCount++] = first;
      m->indices[m->indexCount++] = first + (uint32_t)k;
      m->indices[m->indexCount++] = first + (uint32_t)k + 1u;
    }
  }
}

/* Builds the square into v->scratch and draws it into the picture's target,
 * which is already the right size. */
static bool viewDrawSquarePicture(Scene3dView *v, ViewSquarePicture *p,
                                  uint8_t tile, uint8_t flags,
                                  uint8_t beside) {
  const int sq = VIEW_PICTURE_SQUARE;
  bool tiles = v->groundTiles && v->haveAtlas;
  OverviewMap *om = malloc(sizeof *om);
  /* Zeroed, so that what a reset keeps is the built-in. */
  Scene3dGroundSeen *seen = calloc(1, sizeof *seen);
  if (om == NULL || seen == NULL) {
    free(om);
    free(seen);
    return false;
  }
  /* The square among grass but for the two squares beside it, so its own
   * ground has nothing else's colour run into it at its edges, all of it in
   * sight so none of it is drawn as remembered. Only the square is kept. A
   * record of its own keeps the small things on open ground off it, which at
   * this size are noise. */
  memset(om, 0, sizeof *om);
  memset(om->tile, GRASS, sizeof om->tile);
  memset(om->flags, OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT, sizeof om->flags);
  om->tile[sq][sq] = tile;
  om->tile[sq - 1][sq] = beside;
  om->tile[sq + 1][sq] = beside;
  om->flags[sq][sq] = (uint8_t)(flags | OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT);
  om->flags[sq][sq] &= (uint8_t)~OVERVIEW_F_HIDDEN;
  om->seenCount = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
  scene3dGroundSeenReset(seen);
  scene3dGroundSeenSetDetail(seen, false);
  scene3dGroundSeenSetLitByDrawer(seen, false);
  /* The skin's images, as the view's own ground wears them. */
  viewSyncGroundImages(v);
  scene3dGroundSeenSetSurfaces(seen, v->seen->surfaces);
  /* Built as the view's own chunks are, so that in the miniature look the
   * picture has the fuller pillbox, base, boat and mine and the miniature
   * look's own buildings and ground, as the map beside it does. Built here,
   * on the frame's thread, not by the ground's workers. */
  bool miniature = v->look.style == SCENE3D_STYLE_MINIATURE;
  scene3dGroundSeenSetMiniature(seen, miniature);
  scene3dGroundSeenSetPalette(seen, scene3dLookPalette(&v->look));
  scene3dGroundSeenSetBuildings(seen, scene3dLookBuildings(&v->look));
  scene3dGroundSeenSetCover(seen, scene3dLookCover(&v->look));
  scene3dGroundSeenSetTrees(seen, v->look.trees, viewTreeSlots(v, NULL));
  scene3dGroundSeenSetPieces(seen, &v->seen->pieces);
  scene3dGroundSeenSetModels(seen,
                             miniature ? scene3dSkinBuildModelFull
                             : scene3dSkinHasProvider(v->skin)
                                 ? scene3dSkinBuildModel
                                 : NULL,
                             v->skin);
  scene3dMeshClear(&v->scratch);
  Scene3dGroundImages *images = &v->scratchImages;
  bool ok = scene3dGroundBuildChunkImages(
      seen, &v->scratch, images, om, tiles ? &v->atlas : NULL, NULL,
      sq / SCENE3D_CHUNK_SQUARES, sq / SCENE3D_CHUNK_SQUARES,
      tiles ? SCENE3D_GROUND_STYLE_TILES : SCENE3D_GROUND_STYLE_PAINTED);
  free(om);
  free(seen);
  if (ok && miniature) {
    viewCutToSquare(&v->scratch, (float)sq, (float)sq);
    for (int i = 0; i < images->count; i++) {
      viewCutToSquare(&images->mesh[i], (float)sq, (float)sq);
    }
  }
  float lo[3], hi[3];
  bool any = ok && viewKeepSquare(&v->scratch, (float)sq, (float)sq, lo, hi);
  /* The square's models with images are kept as its ground is, and the
   * picture is drawn round them too. */
  for (int i = 0; ok && i < images->count; i++) {
    float partLo[3], partHi[3];
    if (!viewKeepSquare(&images->mesh[i], (float)sq, (float)sq, partLo,
                        partHi)) {
      continue;
    }
    for (int c = 0; c < 3; c++) {
      if (!any || partLo[c] < lo[c]) lo[c] = partLo[c];
      if (!any || partHi[c] > hi[c]) hi[c] = partHi[c];
    }
    any = true;
  }
  if (!any) {
    return false;
  }

  /* The eye looks at the middle of what was built from far enough off to be
   * outside it, and the picture is a square drawn without perspective round
   * everything built, as it lies in the picture. */
  float centre[3], radius = 0.0f;
  for (int c = 0; c < 3; c++) {
    centre[c] = (lo[c] + hi[c]) * 0.5f;
    radius += (hi[c] - lo[c]) * (hi[c] - lo[c]);
  }
  radius = sqrtf(radius) * 0.5f;
  float along = radius + 1.0f;
  /* Its bearing from the square, clockwise from north, which is -z. */
  const float bearing =
      SCENE3D_LIGHT_BEARING * 0.017453292519943295f + VIEW_PICTURE_TURN;
  float eye[3] = {
      centre[0] + sinf(bearing) * cosf(VIEW_PICTURE_PITCH) * along,
      centre[1] + sinf(VIEW_PICTURE_PITCH) * along,
      centre[2] - cosf(bearing) * cosf(VIEW_PICTURE_PITCH) * along};
  static const float up[3] = {0.0f, 1.0f, 0.0f};
  float view[16];
  scene3dMatLookAt(view, eye, centre, up);
  float x0 = 0.0f, x1 = 0.0f, y0 = 0.0f, y1 = 0.0f;
  for (int k = 0; k < 8; k++) {
    float at[4];
    scene3dMatTransform(at, view, (k & 1) ? hi[0] : lo[0],
                        (k & 2) ? hi[1] : lo[1], (k & 4) ? hi[2] : lo[2], 1.0f);
    if (k == 0 || at[0] < x0) x0 = at[0];
    if (k == 0 || at[0] > x1) x1 = at[0];
    if (k == 0 || at[1] < y0) y0 = at[1];
    if (k == 0 || at[1] > y1) y1 = at[1];
  }
  float half = (x1 - x0 > y1 - y0 ? x1 - x0 : y1 - y0) * 0.5f /
               (1.0f - 2.0f * VIEW_PICTURE_MARGIN);
  float mx = (x0 + x1) * 0.5f, my = (y0 + y1) * 0.5f;
  float nearZ = along - radius - 0.5f, farZ = along + radius + 0.5f;
  if (nearZ < 0.05f) nearZ = 0.05f;
  if (half <= 0.0f) {
    return false;
  }
  /* Right-handed, looking down -Z, depth 0..1, as scene3dMatPerspective. */
  float proj[16];
  memset(proj, 0, sizeof proj);
  proj[0] = 1.0f / half;
  proj[5] = 1.0f / half;
  proj[10] = 1.0f / (nearZ - farZ);
  proj[12] = -mx / half;
  proj[13] = -my / half;
  proj[14] = nearZ / (nearZ - farZ);
  proj[15] = 1.0f;

  Scene3dVramKind vramWas = scene3dGpuVramUse(v->gpu, SCENE3D_VRAM_GROUND);
  Scene3dGpuMesh *mesh = scene3dGpuMeshCreate(v->gpu, &v->scratch);
  scene3dGpuVramUse(v->gpu, vramWas);
  if (mesh == NULL) {
    return false;
  }
  ViewChunkImages *parts = NULL;
  viewSetChunkImages(v, &parts, images, NULL, NULL);
  Scene3dGpuFrame frame;
  memset(&frame, 0, sizeof frame);
  scene3dMatMul(frame.viewProj, proj, view);
  memcpy(frame.cameraPos, eye, sizeof frame.cameraPos);
  viewFrameLight(&frame);
  /* Clear where nothing is drawn: no sky and no haze, and the picture left
   * as drawn, since the finishing would make every pixel of it solid. */
  frame.time = VIEW_PICTURE_TIME;
  frame.shadowStrength = VIEW_SHADOW_STRENGTH;
  memcpy(frame.shadowCentre, centre, sizeof frame.shadowCentre);
  frame.shadowRadius = radius + 1.0f;
  frame.quality = v->quality;
  frame.detail = &v->detail;
  frame.flags = SCENE3D_FRAME_NO_SKY | SCENE3D_FRAME_NO_FINISH |
                SCENE3D_FRAME_NO_TILT_SHIFT | SCENE3D_FRAME_NO_CLOUDS;
  /* In the world's light, as the square is in the scene, but still clear
   * where nothing is drawn: the haze's colour is left out. */
  scene3dLookFrame(&v->look, &frame, 0.0f);
  memset(frame.clearColour, 0, sizeof frame.clearColour);
  memset(frame.fogColour, 0, sizeof frame.fogColour);
  /* The marks on the ground belong to the scene, not to this square. */
  scene3dGpuSetMarks(v->gpu, false);
  ok = scene3dGpuFrameBegin(v->gpu, p->target, &frame);
  if (ok) {
    Scene3dGpuDraw draw;
    memset(&draw, 0, sizeof draw);
    draw.mesh = mesh;
    draw.texture = tiles ? v->atlasTex : NULL;
    scene3dMatIdentity(draw.model);
    scene3dGpuFrameDraw(v->gpu, &draw);
    viewDrawChunkImages(v, parts, &draw);
    ok = scene3dGpuFrameEnd(v->gpu);
  }
  scene3dGpuSetMarks(v->gpu, true);
  scene3dGpuMeshDestroy(v->gpu, mesh);
  viewDropChunkImages(v, &parts);
  return ok;
}

SDL_Texture *scene3dViewSquarePicture(Scene3dView *v, int slot, uint8_t tile,
                                      uint8_t flags, uint8_t beside,
                                      int size) {
  if (v == NULL || slot < 0 || slot >= SCENE3D_VIEW_SQUARE_PICTURES ||
      size < 1) {
    return NULL;
  }
  ViewSquarePicture *p = &v->squarePics[slot];
  viewTakePalette(v);
  bool tiles = v->groundTiles && v->haveAtlas;
  if (p->drawn && p->size == size && p->tile == tile && p->flags == flags &&
      p->beside == beside && scene3dDetailSame(&p->detail, &v->detail) &&
      p->tiles == tiles &&
      (!tiles || p->atlasGen == v->atlasGen) &&
      p->modelsGen == v->modelsGen) {
    return p->tex;
  }
  if (p->target == NULL || p->size != size) {
    /* Anything the 2D renderer has queued against the old picture is handed
     * to the GPU before the picture goes. */
    SDL_FlushRenderer(v->renderer);
    viewDropSquarePicture(v, p);
    p->target = scene3dGpuTargetCreate(v->gpu, size, size);
    if (p->target == NULL) {
      return NULL;
    }
    p->tex = viewWrapTarget(v, p->target, size, size);
    if (p->tex == NULL) {
      viewDropSquarePicture(v, p);
      return NULL;
    }
    SDL_SetTextureBlendMode(p->tex, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
    SDL_SetTextureScaleMode(p->tex, SDL_SCALEMODE_LINEAR);
    p->size = size;
  }
  p->drawn = viewDrawSquarePicture(v, p, tile, flags, beside);
  p->tile = tile;
  p->flags = flags;
  p->beside = beside;
  p->detail = v->detail;
  p->tiles = tiles;
  p->atlasGen = v->atlasGen;
  p->modelsGen = v->modelsGen;
  return p->drawn ? p->tex : NULL;
}

void scene3dViewSetClouds(Scene3dView *v, bool on) {
  if (v != NULL) {
    v->clouds = on;
  }
}

void scene3dViewSetClock(Scene3dView *v, float seconds) {
  if (v != NULL) {
    v->clock = seconds > 0.0f ? seconds : 0.0f;
  }
}

void scene3dViewSetPaused(Scene3dView *v, bool paused) {
  if (v != NULL) {
    v->paused = paused;
  }
}

void scene3dViewSetWorldStep(Scene3dView *v, float seconds) {
  if (v != NULL) {
    v->worldStepGiven = true;
    v->worldStep = seconds > 0.0f ? seconds : 0.0f;
  }
}

void scene3dViewSetBirds(Scene3dView *v, bool on) {
  if (v != NULL) {
    scene3dEntitiesSetBirdsIn(v->entities, on);
  }
}

void scene3dViewSetWind(Scene3dView *v, bool on) {
  if (v != NULL) {
    scene3dGpuSetWind(v->gpu, on);
  }
}

void scene3dViewSetHullFollows(Scene3dView *v, bool on) {
  if (v != NULL) {
    scene3dEntitiesSetHullFollowsIn(v->entities, on);
  }
}

void scene3dViewSetHurtSmoke(Scene3dView *v, bool on) {
  if (v != NULL) {
    scene3dEntitiesSetHurtSmokeIn(v->entities, on);
  }
}

void scene3dViewSetCloudsOverhead(Scene3dView *v, bool on) {
  if (v != NULL) {
    v->cloudsOverhead = on;
  }
}

void scene3dViewSetFocusFirst(Scene3dView *v, bool first) {
  if (v != NULL) {
    v->focusFirst = first;
  }
}

void scene3dViewSetBuildBudget(Scene3dView *v, float ms) {
  if (v != NULL) {
    v->buildBudgetNs = ms > 0.0f ? (Uint64)(ms * 1.0e6f) : 0u;
  }
}

void scene3dViewSetSteady(Scene3dView *v, bool on) {
  if (v != NULL) {
    v->steady = on;
    scene3dEntitiesSetWallClockIn(v->entities, !on);
  }
}

void scene3dViewSetBuildThreads(Scene3dView *v, int threads) {
  if (v != NULL) {
    scene3dGroundBuilderSetThreads(v->builder, threads);
  }
}

int scene3dViewBuildThreads(const Scene3dView *v) {
  return v != NULL ? scene3dGroundBuilderThreads(v->builder) : 0;
}

int scene3dViewChunksWaiting(const Scene3dView *v) {
  return v != NULL ? v->statWaiting : 0;
}

void scene3dViewBuildCounts(const Scene3dView *v, Scene3dViewBuildCounts *out) {
  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof *out);
  if (v == NULL) {
    return;
  }
  out->builtHere = v->countBuiltHere;
  out->builtHereNs = v->countBuiltHereNs;
  out->takenFromThreads = v->countTaken;
  out->takenNs = v->countTakenNs;
  out->models = viewModelCount(v);
}

void scene3dViewSetZoom(Scene3dView *v, float zoom) {
  if (v == NULL) {
    return;
  }
  if (!(zoom > SCENE3D_VIEW_ZOOM_MIN)) zoom = SCENE3D_VIEW_ZOOM_MIN;
  if (zoom > SCENE3D_VIEW_ZOOM_MAX) zoom = SCENE3D_VIEW_ZOOM_MAX;
  v->zoom = zoom;
}

float scene3dViewZoom(const Scene3dView *v) {
  return v != NULL ? v->zoom : 1.0f;
}

void scene3dViewSetPan(Scene3dView *v, float across, float ahead) {
  if (v == NULL) {
    return;
  }
  if (!isfinite(across) || !isfinite(ahead)) {
    across = ahead = 0.0f;
  }
  v->panAcross = across;
  v->panAhead = ahead;
}

void scene3dViewSetPanUp(Scene3dView *v, float up) {
  if (v == NULL) {
    return;
  }
  v->panUp = isfinite(up) ? up : 0.0f;
}

void scene3dViewSetTopDown(Scene3dView *v, float share, float mapX, float mapY,
                           float distance) {
  if (v == NULL) {
    return;
  }
  v->topDownLooks = false;
  if (!(share > 0.0f) || !(distance > 0.0f) || !isfinite(mapX) ||
      !isfinite(mapY)) {
    v->topDown = 0.0f;
    return;
  }
  v->topDown = share > 1.0f ? 1.0f : share;
  v->topDownX = mapX;
  v->topDownZ = mapY;
  v->topDownDistance = distance;
}

void scene3dViewHandover(Scene3dView *v, const Scene3dHandoverShow *show,
                         const Scene3dHandoverMap *map) {
  if (show != NULL && map != NULL && show->active) {
    scene3dViewSetTopDown(v, show->turn, map->centreX, map->centreY,
                          show->distance);
  } else {
    scene3dViewSetTopDown(v, 0.0f, 0.0f, 0.0f, 0.0f);
  }
}

void scene3dViewStraightDown(Scene3dView *v, float share,
                             const Scene3dHandoverMap *map, float viewH) {
  if (v == NULL) {
    return;
  }
  if (map == NULL || !(share > 0.0f)) {
    scene3dViewSetTopDown(v, 0.0f, 0.0f, 0.0f, 0.0f);
    return;
  }
  scene3dViewSetTopDown(
      v, share, map->centreX, map->centreY,
      scene3dHandoverDistance(map->squarePx,
                              SCENE3D_CAM_TOP_FOV * 0.017453292f, viewH));
  v->topDownLooks = v->topDown > 0.0f;
}

void scene3dViewCrossFade(SDL_Renderer *renderer, SDL_Texture *over,
                          const SDL_FRect *dest, float share) {
  if (renderer == NULL || over == NULL || !(share > 0.0f)) {
    return;
  }
  Uint8 alpha = (Uint8)((share < 1.0f ? share : 1.0f) * 255.0f + 0.5f);
  /* target * (1 - share) + over * share. */
  SDL_BlendMode drawBlend = SDL_BLENDMODE_NONE;
  SDL_GetRenderDrawBlendMode(renderer, &drawBlend);
  SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
  SDL_SetRenderDrawColor(renderer, 0, 0, 0, alpha);
  SDL_BlendMode add = SDL_ComposeCustomBlendMode(
      SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
      SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
  if (SDL_SetTextureBlendMode(over, add)) {
    SDL_RenderFillRect(renderer, dest);
    SDL_SetTextureColorMod(over, alpha, alpha, alpha);
    SDL_RenderTexture(renderer, over, NULL, dest);
    SDL_SetTextureColorMod(over, 255, 255, 255);
  } else {
    SDL_SetTextureBlendMode(over, SDL_BLENDMODE_BLEND);
    SDL_SetTextureAlphaMod(over, alpha);
    SDL_RenderTexture(renderer, over, NULL, dest);
    SDL_SetTextureAlphaMod(over, 255);
  }
  SDL_SetTextureBlendMode(over, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawBlendMode(renderer, drawBlend);
}

void scene3dViewSetPlayerColours(Scene3dView *v, const uint8_t (*rgba)[4],
                                 int count) {
  if (v == NULL) {
    return;
  }
  v->havePlayerRgba = rgba != NULL && count > 0;
  if (!v->havePlayerRgba) {
    return;
  }
  for (int i = 0; i < MAX_TANKS; i++) {
    static const uint8_t grey[4] = {160, 160, 160, 255};
    memcpy(v->playerRgba[i], i < count ? rgba[i] : grey, 4);
  }
}

bool scene3dViewSetTankPicture(Scene3dView *v, int playerNum,
                               const uint8_t *rgba) {
  if (v == NULL || playerNum < 0 || playerNum >= MAX_TANKS) {
    return false;
  }
  if (v->tankPicture[playerNum] != NULL) {
    scene3dGpuTextureDestroy(v->gpu, v->tankPicture[playerNum]);
    v->tankPicture[playerNum] = NULL;
  }
  if (rgba == NULL || v->gpu == NULL) {
    return rgba == NULL;
  }
  Scene3dVramKind vramWas = scene3dGpuVramUse(v->gpu, SCENE3D_VRAM_SKIN);
  v->tankPicture[playerNum] = scene3dGpuTextureCreateModel(
      v->gpu, rgba, SCENE3D_TANK_PICTURE_W, SCENE3D_TANK_PICTURE_H);
  scene3dGpuVramUse(v->gpu, vramWas);
  return v->tankPicture[playerNum] != NULL;
}

void scene3dViewSetPlayerDamage(Scene3dView *v, const float *damage,
                                int count) {
  if (v == NULL) {
    return;
  }
  for (int i = 0; i < MAX_TANKS; i++) {
    v->playerDamage[i] = (damage != NULL && i < count) ? damage[i]
                                                       : SCENE3D_DAMAGE_UNKNOWN;
  }
}

void scene3dViewSetItemColours(Scene3dView *v, const uint8_t (*squares)[2],
                               const uint8_t (*rgba)[4], int count) {
  int n = 0;
  if (v == NULL) {
    return;
  }
  for (int i = 0; squares != NULL && rgba != NULL && i < count &&
                  n < SCENE3D_GROUND_ITEM_COLOURS;
       i++) {
    v->hostItems[n].mx = squares[i][0];
    v->hostItems[n].my = squares[i][1];
    memcpy(v->hostItems[n].rgba, rgba[i], 4);
    n++;
  }
  v->hostItemCount = n;
  viewApplyItemColours(v);
}

void scene3dViewSetDeadBases(Scene3dView *v, const uint8_t (*squares)[2],
                             int count) {
  int n = 0;
  if (v == NULL) {
    return;
  }
  for (int i = 0; squares != NULL && i < count && n < SCENE3D_FLAGS_BASES;
       i++) {
    v->deadSquares[n][0] = squares[i][0];
    v->deadSquares[n][1] = squares[i][1];
    n++;
  }
  v->deadCount = n;
}

void scene3dViewSetGroundTiles(Scene3dView *v, bool tiles) {
  if (v != NULL && v->groundTiles != tiles) {
    v->groundTiles = tiles;
    viewDropChunks(v);
  }
}

bool scene3dViewGroundTiles(const Scene3dView *v) {
  return v != NULL && v->groundTiles;
}

void scene3dViewSetQuality(Scene3dView *v, int level) {
  if (v != NULL) {
    /* A quality forced on the drawer from the environment is the view's
     * too, so the effects and the frame are built for the level the frame
     * is drawn at. The look of the ground and the models is the skin's
     * (scene3dViewSetLook), whatever the quality. */
    uint32_t forced = scene3dGpuForcedQuality(v->gpu);
    Scene3dDetail detail;
    v->quality = forced != SCENE3D_QUALITY_DEFAULT ? forced
               : level <= SCENE3D_VIEW_QUALITY_LOW     ? SCENE3D_QUALITY_LOW
               : level >= SCENE3D_VIEW_QUALITY_ULTRA ? SCENE3D_QUALITY_ULTRA
               : level == SCENE3D_VIEW_QUALITY_HIGH  ? SCENE3D_QUALITY_HIGH
                                                      : SCENE3D_QUALITY_MEDIUM;
    scene3dDetailOfQuality(v->quality, &detail);
    scene3dGroundPaceDetail(&v->pace, &v->detail, &detail);
  }
}

void scene3dViewSetDetail(Scene3dView *v, const Scene3dDetail *detail) {
  if (v == NULL || detail == NULL) {
    return;
  }
  /* A quality forced on the drawer wins here too. */
  uint32_t forced = scene3dGpuForcedQuality(v->gpu);
  if (forced != SCENE3D_QUALITY_DEFAULT) {
    Scene3dDetail own;
    v->quality = forced;
    scene3dDetailOfQuality(forced, &own);
    scene3dGroundPaceDetail(&v->pace, &v->detail, &own);
    return;
  }
  scene3dGroundPaceDetail(&v->pace, &v->detail, detail);
}

void scene3dViewSetShadowSideMost(Scene3dView *v, int most) {
  if (v != NULL) {
    scene3dGpuSetShadowSideMost(v->gpu, most > 0 ? (uint32_t)most : 0u);
  }
}

const Scene3dDetail *scene3dViewDetail(const Scene3dView *v) {
  return v != NULL ? &v->detail : NULL;
}

int scene3dViewSamplesAsked(const Scene3dView *v) {
  return v != NULL ? v->samplesAsked : 0;
}

int scene3dViewSamples(const Scene3dView *v) {
  return v != NULL ? scene3dGpuSamples(v->gpu) : 0;
}

void scene3dViewSetBaseBeamsMap(Scene3dView *v, bool on) {
  if (v != NULL) {
    v->baseBeamsMap = on;
  }
}

void scene3dViewSetBaseBeams(Scene3dView *v, bool on) {
  if (v != NULL) {
    v->baseBeams = on;
  }
}

void scene3dViewSetGridStrength(Scene3dView *v, float strength) {
  if (v != NULL) {
    v->gridStrength = strength > 0.0f ? strength : 1.0f;
  }
}

void scene3dViewSetWindow(Scene3dView *v, const Scene3dWindow *window,
                          const float colour[3]) {
  if (v == NULL) {
    return;
  }
  if (window == NULL || !window->on) {
    memset(&v->window, 0, sizeof v->window);
    return;
  }
  v->window = *window;
  if (colour != NULL) {
    memcpy(v->windowColour, colour, sizeof v->windowColour);
  }
}

bool scene3dViewWindowHas(const Scene3dView *v, float mapX, float mapY) {
  return v == NULL || scene3dWindowHasPoint(&v->window, mapX, mapY);
}

void scene3dViewSetGrid(Scene3dView *v, bool on) {
  if (v != NULL) {
    v->grid = on;
  }
}

bool scene3dViewSkinGrid(const Scene3dView *v, bool setting) {
  return scene3dLookGrid(v != NULL ? &v->look : NULL, setting);
}

void scene3dViewSetBlurs(Scene3dView *v, const Scene3dViewBlurs *blurs) {
  if (v != NULL && blurs != NULL) {
    v->blurs = *blurs;
    v->blursSet = true;
  }
}

void scene3dViewSquaresChanged(Scene3dView *v, int x0, int y0, int x1,
                               int y1) {
  if (v == NULL || x1 < x0 || y1 < y0) {
    return;
  }
  scene3dGroundMarkRect(v->dirty, x0, y0, x1, y1);
  v->heightsTold = true;
  v->outlinedStale = true;
}

void scene3dViewSetOutlinedSquares(Scene3dView *v, const uint8_t *squares,
                                   int count) {
  if (v == NULL) {
    return;
  }
  if (squares == NULL || count < 0) {
    count = 0;
  }
  if (count > SCENE3D_VIEW_OUTLINED_MAX) {
    count = SCENE3D_VIEW_OUTLINED_MAX;
  }
  if (count == v->outlinedCount &&
      (count == 0 || memcmp(v->outlined, squares, (size_t)count * 2) == 0)) {
    return;
  }
  if (count > 0) {
    memcpy(v->outlined, squares, (size_t)count * 2);
  }
  v->outlinedCount = count;
  v->outlinedStale = true;
}

void scene3dViewSetSquareMarks(Scene3dView *v, const uint8_t *marks) {
  const size_t size = MAP_ARRAY_SIZE * MAP_ARRAY_SIZE;
  if (v == NULL) {
    return;
  }
  if (marks == NULL) {
    if (v->haveMarks) {
      v->haveMarks = false;
      v->marksStale = true;
    }
    return;
  }
  if (v->marks == NULL) {
    v->marks = malloc(size);
    if (v->marks == NULL) {
      return;
    }
  } else if (v->haveMarks && memcmp(v->marks, marks, size) == 0) {
    return;
  }
  memcpy(v->marks, marks, size);
  v->haveMarks = true;
  v->marksStale = true;
}

void scene3dViewSetSubstitutes(Scene3dView *v,
                               const Scene3dSubstitute *squares, int count) {
  if (v != NULL) {
    scene3dOverlaySet(&v->overlay, squares, count);
  }
}

void scene3dViewSubstituteStats(const Scene3dView *v, int *wanted, int *built,
                                float *ms) {
  if (wanted != NULL) *wanted = v != NULL ? v->subWanted : 0;
  if (built != NULL) *built = v != NULL ? v->subBuilt : 0;
  if (ms != NULL) *ms = v != NULL ? v->subMs : 0.0f;
}

void scene3dViewSetMarkedPlayer(Scene3dView *v, int playerNum) {
  if (v != NULL) {
    v->markPlayer = playerNum;
  }
}

void scene3dViewSetSmoothMotion(Scene3dView *v, bool on) {
  if (v != NULL) {
    v->smoothMotion = on;
  }
}

bool scene3dViewGunsightOutline(const Scene3dView *v, float xy[16]) {
  /* The marker's four arms (buildGunsightMesh): west, east, north, south. */
  static const float arm[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
  const float inner = 0.12f, outer = 0.5f;
  if (v == NULL || !v->sightDrawn ||
      !scene3dWindowHasPoint(&v->window, v->sightX, v->sightZ)) {
    return false;
  }
  /* On the ground, as the marker is, and not on the roof of a wall there. */
  for (int i = 0; i < 4; i++) {
    if (!scene3dViewProject(v, v->sightX + arm[i][0] * inner,
                            v->sightZ + arm[i][1] * inner, VIEW_MARKER_LIFT,
                            &xy[i * 4], &xy[i * 4 + 1]) ||
        !scene3dViewProject(v, v->sightX + arm[i][0] * outer,
                            v->sightZ + arm[i][1] * outer, VIEW_MARKER_LIFT,
                            &xy[i * 4 + 2], &xy[i * 4 + 3])) {
      return false;
    }
  }
  return true;
}

bool scene3dViewHoverOutline(const Scene3dView *v, float xy[8]) {
  static const float corner[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
  if (v == NULL || v->hoverX < 0) {
    return false;
  }
  /* On the ground, as the marker is, and not on the roof of a wall there. */
  for (int i = 0; i < 4; i++) {
    if (!scene3dViewProject(v, (float)v->hoverX + corner[i][0],
                            (float)v->hoverY + corner[i][1], VIEW_MARKER_LIFT,
                            &xy[i * 2], &xy[i * 2 + 1])) {
      return false;
    }
  }
  return true;
}

void scene3dViewSetShake(Scene3dView *v, bool on) {
  if (v != NULL) {
    v->camera.shakeOff = !on;
  }
}

void scene3dViewSetCameraTopDown(Scene3dView *v, bool topDown) {
  if (v != NULL) {
    scene3dCameraSetTopDown(&v->camera, topDown);
  }
}

void scene3dViewSetCameraTopPitch(Scene3dView *v, float degrees) {
  if (v != NULL) {
    scene3dCameraSetTopPitch(&v->camera, degrees);
  }
}

void scene3dViewSetCameraTurnTime(Scene3dView *v, float seconds) {
  if (v != NULL) {
    scene3dCameraSetTurnTime(&v->camera, seconds);
  }
}

void scene3dViewSetCameraHeadingMode(Scene3dView *v, int mode) {
  if (v != NULL) {
    scene3dCameraSetHeadingMode(&v->camera, mode);
  }
}

void scene3dViewCameraManualToAim(Scene3dView *v) {
  if (v != NULL) {
    scene3dCameraManualToAim(&v->camera);
  }
}

bool scene3dViewCameraManualOffAim(const Scene3dView *v) {
  return v != NULL && scene3dCameraManualOffAim(&v->camera);
}

void scene3dViewSetCameraBubbleShown(Scene3dView *v, bool shown) {
  if (v != NULL) {
    v->bubbleShown = shown;
  }
}

void scene3dViewForgetEffects(Scene3dView *v) {
  if (v != NULL) {
    scene3dEntitiesResetIn(v->entities);
    v->trackCount = 0;
    /* The squares in sight at the moment jumped to are lit at once, once the
       next render has aimed the reveal at them, and the flags start again
       from the bases as they are then: the first look after a reset moves
       no flag. */
    v->revealSettleOwed = true;
    scene3dFlagsReset(&v->flags);
  }
}

void scene3dViewSetLabelSelf(Scene3dView *v, bool on) {
  if (v != NULL) {
    v->labelSelf = on;
  }
}

void scene3dViewSetNumberLabels(Scene3dView *v, bool pills, bool bases) {
  if (v != NULL) {
    v->hidePillNumbers = !pills;
    v->hideBaseNumbers = !bases;
  }
}

bool scene3dViewPickPoint(const Scene3dView *v, float px, float py,
                          float *mapX, float *mapY) {
  float hit[3];
  if (v == NULL || !v->camera.placed) {
    return false;
  }
  /* The ground alone, through any wall on it: a drag held on the ground goes
   * on smoothly as walls pass under the pointer, and the point is where a
   * tank or a ping would be. The plane y = 0 when the ray misses the ground
   * or meets it off the map, so a drag that leaves the map still has a point
   * to hold on to. */
  if (!scene3dCameraPickSurface(&v->camera, px, py, v->lastHeights, NULL, hit,
                                NULL, NULL)) {
    float origin[3], dir[3];
    scene3dCameraRay(&v->camera, px, py, origin, dir);
    if (dir[1] > -1.0e-4f) {
      return false;
    }
    float t = -origin[1] / dir[1];
    hit[0] = origin[0] + dir[0] * t;
    hit[2] = origin[2] + dir[2] * t;
  }
  if (mapX != NULL) *mapX = hit[0];
  if (mapY != NULL) *mapY = hit[2];
  return true;
}

const Scene3dCamera *scene3dViewCamera(const Scene3dView *v) {
  return v != NULL ? &v->camera : NULL;
}

bool scene3dViewPickSquare(const Scene3dView *v, float px, float py,
                           int *mapX, int *mapY) {
  if (v == NULL || !v->camera.placed) {
    return false;
  }
  /* Kept to a window, the square is the one under the pixel on level
     ground, which is where the classic view has it at that pixel, and one
     outside the window's picture is not there to be picked. */
  if (v->window.on) {
    float hit[3];
    return scene3dCameraPickSurface(&v->camera, px, py, NULL, NULL, hit,
                                    mapX, mapY) &&
           scene3dWindowHasPoint(&v->window, hit[0], hit[2]);
  }
  /* The ground alone: a ray that passes a wall's side or roof goes on to the
     ground behind, so the square just behind a wall can be picked, and a
     wall's own square is picked at its foot. A hill in the way still stops
     it. */
  return scene3dCameraPickSurface(&v->camera, px, py, v->lastHeights, NULL,
                                  NULL, mapX, mapY);
}

int scene3dViewPillCount(const Scene3dView *v) {
  return v != NULL ? v->pillCount : 0;
}

const Scene3dViewPill *scene3dViewPills(const Scene3dView *v) {
  return v != NULL ? v->pills : NULL;
}

int scene3dViewTankCount(const Scene3dView *v) {
  return v != NULL ? v->tankCount : 0;
}

const Scene3dViewTank *scene3dViewTanks(const Scene3dView *v) {
  return v != NULL ? v->tanks : NULL;
}

float scene3dViewBuilderLift(const Scene3dView *v, float mapX, float mapY) {
  float lift = 0.0f, best = 0.5f * 0.5f;
  for (int i = 0; v != NULL && i < v->builderCount; i++) {
    float dx = v->builderLift[i][0] - mapX, dz = v->builderLift[i][1] - mapY;
    if (dx * dx + dz * dz <= best) {
      best = dx * dx + dz * dz;
      lift = v->builderLift[i][2];
    }
  }
  return lift > 0.0f ? lift : 0.0f;
}

bool scene3dViewProject(const Scene3dView *v, float mapX, float mapY,
                        float lift, float *sx, float *sy) {
  float x = 0.0f, y = 0.0f;
  if (v == NULL || !v->camera.placed) {
    return false;
  }
  const float world[3] = {
      mapX, scene3dGroundHeightAtIn(v->seen, v->lastHeights, mapX, mapY) + lift, mapY};
  if (!scene3dCameraWorldToScreen(&v->camera, world, &x, &y)) {
    return false;
  }
  if (sx != NULL) *sx = x;
  if (sy != NULL) *sy = y;
  return true;
}

bool scene3dViewNumberPoint(const Scene3dView *v, float mapX, float mapY,
                            float *sx, float *sy) {
  float y = 0.0f;
  /* As viewItemLabels places a number: VIEW_NUMBER_HEIGHT above the ground,
   * then moved up the picture by viewNameRaise. */
  if (!scene3dViewProject(v, mapX, mapY, VIEW_NUMBER_HEIGHT, sx, &y)) {
    return false;
  }
  if (sy != NULL) *sy = y - viewNameRaise(&v->camera);
  return true;
}

bool scene3dViewDirection(const Scene3dView *v, float mapX, float mapY,
                          float *dx, float *dy) {
  float x = 0.0f, y = 0.0f;
  if (v == NULL || !v->camera.placed) {
    return false;
  }
  const Scene3dCamera *cam = &v->camera;
  if (scene3dViewProject(v, mapX, mapY, 0.0f, &x, &y)) {
    /* In front of the camera: the way to where it would be drawn. */
    x -= cam->viewW * 0.5f;
    y -= cam->viewH * 0.5f;
  } else {
    /* Behind it: the way round, turned so that up is the way the camera
       looks, and always towards the bottom of the picture. */
    float gx = mapX - cam->eye[0], gz = mapY - cam->eye[2];
    float cy = cosf(cam->yaw), sy = sinf(cam->yaw);
    x = gx * cy + gz * sy;
    y = -(gx * sy - gz * cy);
    if (y < 0.0f) y = -y;
  }
  float len = sqrtf(x * x + y * y);
  if (len < 1.0e-4f) {
    return false;
  }
  if (dx != NULL) *dx = x / len;
  if (dy != NULL) *dy = y / len;
  return true;
}

void scene3dViewSetLabelMetrics(Scene3dView *v, float charWidth,
                                float lineHeight) {
  if (v != NULL && charWidth > 0.0f && lineHeight > 0.0f) {
    v->labelCharW = charWidth;
    v->labelLineH = lineHeight;
  }
}

void scene3dViewSetLabelAvoid(Scene3dView *v, const float (*rects)[4],
                              int count) {
  if (v == NULL) {
    return;
  }
  v->labelAvoidCount = 0;
  for (int i = 0; i < count && rects != NULL; i++) {
    if (v->labelAvoidCount < VIEW_LABEL_AVOID && rects[i][2] > rects[i][0] &&
        rects[i][3] > rects[i][1]) {
      memcpy(v->labelAvoid[v->labelAvoidCount++], rects[i], sizeof rects[i]);
    }
  }
}

int scene3dViewLabelCount(const Scene3dView *v) {
  return v != NULL ? v->labelCount : 0;
}

const Scene3dViewLabel *scene3dViewLabels(const Scene3dView *v) {
  return v != NULL ? v->labels : NULL;
}

void scene3dViewStats(const Scene3dView *v, float *renderMs, int *chunksDrawn,
                      int *modelsDrawn) {
  if (renderMs != NULL) *renderMs = v != NULL ? v->statMs : 0.0f;
  if (chunksDrawn != NULL) *chunksDrawn = v != NULL ? v->statChunks : 0;
  if (modelsDrawn != NULL) *modelsDrawn = v != NULL ? v->statModels : 0;
}

void scene3dViewGpuStats(const Scene3dView *v, Scene3dGpuStats *out) {
  if (out == NULL) return;
  if (v == NULL || v->gpu == NULL) {
    memset(out, 0, sizeof *out);
    return;
  }
  scene3dGpuFrameStats(v->gpu, out);
}

void scene3dViewSetEye(Scene3dView *v, const float eye[3],
                       const float target[3], const float up[3],
                       float fovDegrees) {
  if (v == NULL) {
    return;
  }
  v->eyeFixed = eye != NULL && target != NULL && fovDegrees > 0.0f;
  if (!v->eyeFixed) {
    return;
  }
  memcpy(v->eyeAt, eye, sizeof v->eyeAt);
  memcpy(v->eyeTarget, target, sizeof v->eyeTarget);
  if (up != NULL) {
    memcpy(v->eyeUp, up, sizeof v->eyeUp);
  } else {
    memset(v->eyeUp, 0, sizeof v->eyeUp);
  }
  v->eyeFov = fovDegrees;
}

void scene3dViewSetLight(Scene3dView *v, const Scene3dViewLight *light) {
  if (v == NULL) {
    return;
  }
  v->lightSet = light != NULL;
  if (light != NULL) {
    v->light = *light;
  }
}

void scene3dViewSetOwnColour(Scene3dView *v, const uint8_t rgba[4]) {
  if (v == NULL) {
    return;
  }
  v->ownSet = rgba != NULL;
  if (rgba != NULL) {
    memcpy(v->ownRgba, rgba, sizeof v->ownRgba);
  }
}
