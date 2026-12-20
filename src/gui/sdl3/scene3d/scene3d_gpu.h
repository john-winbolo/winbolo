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
 *Name:          Scene3D GPU
 *Filename:      scene3d_gpu.h
 *Purpose:
 *  The 3D view's drawer. It takes the plain triangle meshes
 *  of scene3d_types.h, uploads them and draws them into an
 *  off-screen colour target with a depth buffer. Every SDL
 *  GPU call the 3D view makes is in scene3d_gpu.c, or in
 *  scene3d_vram.c, which creates and releases its textures
 *  and buffers, so a different backend can replace those two
 *  files.
 *
 *  One frame:
 *    scene3dGpuFrameBegin(gpu, target, &frame);
 *    scene3dGpuFrameDraw(gpu, &draw);      any number of times
 *    scene3dGpuFrameEnd(gpu);
 *  Mesh and texture uploads may happen at any time, between
 *  frames or inside one.
 *
 *  What a frame looks like. Behind the scene the drawer puts
 *  a sky, and outside the map a sea, in the haze's colour at
 *  the horizon. The sky tells the way round: a sun low due
 *  north, a moon low due south, clouds gathered in the east,
 *  and it and the haze brighter to the north
 *  (Scene3dGpuFrame.skyFlags). The scene itself is drawn with brightness
 *  that may go over white and is then finished into the
 *  picture: a glow round what is brighter than white, the
 *  creases where things meet the ground darkened, a slight
 *  blur at the top and bottom when the camera looks down
 *  from far off, and the brightness folded back under white.
 *  A frame that sets none of the fields for this gets all of
 *  it at medium quality; Scene3dGpuFrame.quality and the
 *  SCENE3D_FRAME_NO_* flags turn parts of it off. On a
 *  device that cannot draw into a 16-bit float image, a
 *  frame is drawn straight into the picture as at low
 *  quality.
 *
 *  Every call here belongs on the thread that created the
 *  device, but for scene3dGpuCreate, scene3dGpuDestroy, the
 *  calls about what a device's drawers share
 *  (scene3dGpuKeepShared, scene3dGpuShared* and
 *  scene3dGpuMaking*) and scene3dGpuMeshOrderMake and
 *  scene3dGpuMeshOrderFree. Failures are logged through
 *  SDL_LogError.
 *********************************************************/

#ifndef SCENE3D_GPU_H
#define SCENE3D_GPU_H

#include <stdbool.h>
#include <stdint.h>

#include "scene3d_types.h"
#include "scene3d_vram.h"

#ifdef __cplusplus
extern "C" {
#endif

struct SDL_GPUDevice;
struct SDL_GPUTexture;

typedef struct Scene3dGpu        Scene3dGpu;
typedef struct Scene3dGpuMesh    Scene3dGpuMesh;
typedef struct Scene3dGpuTexture Scene3dGpuTexture;
typedef struct Scene3dGpuTarget  Scene3dGpuTarget;

/* What stays the same for every draw in one frame. Directions and positions
 * are in world space; colours are 0..1. */
typedef struct Scene3dGpuFrame {
  float viewProj[16];   /* proj * view, column-major */
  float cameraPos[3];   /* fog distance is measured from here */
  float lightDir[3];    /* the direction the light travels; any length */
  float lightColour[3]; /* added where a face looks straight at the light */
  float ambient[3];     /* the brightness of a face turned away from it */
  float clearColour[4]; /* what the target shows where nothing is drawn */
  float fogColour[3];
  float fogStart;       /* distance at which haze begins */
  float fogEnd;         /* distance at which it is complete; at or below
                           fogStart turns distance haze off */
  /* Everything below may be left at zero, and zero is what a caller that
   * does not care should leave: the water moves by the drawer's own clock and
   * shadows are drawn at SCENE3D_SHADOW_STRENGTH round the ground the middle
   * of the picture looks at. */
  float sunCurve;       /* a skin's SunCurve: above 0, faces turned towards
                           the sun get more of it than level ground and
                           faces turned away less, the sun's share raised
                           to this power about level ground's own; 0 (or 1)
                           plain light */
  float time;           /* seconds, any origin; moves the water. 0 means the
                           drawer's own clock. Keep it under an hour or so
                           (wrap it): a float holding many hours of seconds
                           moves in steps the water shows */
  float shadowStrength; /* how much of the light a shadow takes away, 0..1.
                           0 with a shadowRadius of 0 means
                           SCENE3D_SHADOW_STRENGTH; 0 with a radius draws no
                           shadows */
  float shadowCentre[3]; /* the middle of the ground that gets shadows:
                            where the camera looks */
  float shadowRadius;   /* how far from the centre shadows reach, in
                           squares; 0 means a centre and a reach the drawer
                           works out, and shadowCentre is not read */
  uint32_t flags;       /* SCENE3D_FRAME_* */
  float    gridStrength; /* with SCENE3D_FRAME_GRID, how strong the lines
                            are; 0 and 1 are both the game's faint line */
  uint32_t quality;     /* SCENE3D_QUALITY_*; 0 is medium */
  const Scene3dDetail *detail; /* what the frame spends, value by value, in
                                  place of the quality's (scene3d_detail.h);
                                  NULL for the quality's. Read while the
                                  frame is begun */
  uint32_t style;       /* SCENE3D_STYLE_*, the skin's look; 0 is plain */
  const Scene3dPalette *palette; /* the miniature look's palette, NULL for
                                    the built-in; read while the frame is
                                    begun */
  uint8_t materials[SCENE3D_MATSLOTS]; /* the miniature look's
                                    material for each slot
                                    (SCENE3D_MATSLOT_*), 0 the built-in */
  float focus[3];       /* with SCENE3D_FRAME_FOCUS, a place the blur at the
                           top and bottom of the picture leaves sharp: the
                           player's tank. Without it, the middle of the
                           picture */
  float exposure;       /* multiplies a finished frame's brightness; 0 is 1 */
  float clouds;         /* how thick the clouds drifting between the eye and
                           the ground are, 0..1: 0, as a frame that does not
                           care leaves it, for none. They lie on a level
                           sheet at cloudLevel, which must be below the eye,
                           cast a faint shadow on the ground, and are drawn
                           only in a finished frame that does not turn
                           clouds off (SCENE3D_FRAME_NO_CLOUDS, low
                           quality). scene3dCameraClouds and
                           scene3dCameraCloudLevel give these for a camera,
                           and scene3dCameraCloudSize the one size every
                           camera has */
  float cloudLevel;     /* the height of their sheet */
  float cloudSize;      /* how wide a cloud is, in squares; 0 is 16 */
  float cloudsOverhead; /* how thick the same clouds are seen from below,
                           0..1, when cloudLevel is above the eye: 0 for
                           none. They cast no shadow, are drawn under the
                           same conditions as clouds, and take the place of
                           the sky's own clouds by as much as they are
                           drawn. scene3dCameraCloudsOverhead gives this for
                           a camera */
  /* Colours of the world in place of the drawer's own, each read only when
   * its flag is set, 0..1 (scene3d_look.h fills them from a skin). */
  float skyTop[3];      /* SCENE3D_FRAME_SKY_TOP: the sky overhead. Without
                           it, fogColour made deeper and bluer */
  float skyHorizon[3];  /* SCENE3D_FRAME_SKY_HORIZON: the sky at the
                           horizon, and the ground below it where nothing is
                           drawn. Without it, fogColour */
  float cloudColour[3]; /* SCENE3D_FRAME_CLOUD_COLOUR: the clouds, in the
                           sky and on their sheet. Without it, white */
  float farSea[3];      /* SCENE3D_FRAME_FAR_SEA: the sea beyond the map,
                           before the light. Without it, SCENE3D_FAR_SEA */
  float waterOpacity;   /* how much the deepest see-through water hides,
                           0 for the built-in, SCENE3D_WATER_OPACITY */
  float waterAbsorption; /* how fast what lies under the deep sea's
                            surface (waterLevel) goes towards waterAbyss,
                            per square of depth, and its shadows fade out;
                            0 for none */
  float waterLevel;
  float waterAbyss[3];
  float seaDrop;        /* how far the deep sea's surface, and the sea
                           drawn beyond the map, lie below a river's
                           (SeaDrop), 0 for none */
  /* A river's bed of dirt (RiverBedDark): whether there is one, its dark
     and its fleck, the bed's own colours under it (the river's and the deep
     sea's), each 0..1, and how fast it goes darker (e^-k per square) under
     a river's surface, 0 for not at all. */
  bool  riverDirt;
  float riverDirtDark[3];
  float riverDirtSpeck[3];
  float riverDirtBed[3];
  float riverDirtSeaBed[3];
  float riverAbsorption;
  float riverBedDepth;  /* how far a river's bed lies under its surface
                           (RiverBedDepth), 0 for SCENE3D_RIVER_DEPTH */
  float riverEdge;      /* how much light foam lies along a river's
                           banks over a bed of dirt (RiverEdge), 0 none */
  float riverBankDry;   /* 1 less RiverBankWet: 0 its bank as dark as
                           built in, 1 not darkened */
  float riverBankSteps; /* how many blocky steps its bed goes down in
                           (BankSteps), 0 for none */
  float waterUnblotched; /* 1 less WaterBlotches: 0 as built in, 1 no
                            pale blotches */
  float waterFlat;      /* how much less of the water's ripples, glints
                           and blotches show (1 less WaterRipples): 0 as
                           built in, 1 flat */
  float riverOpacity;   /* how much a river's deepest water over it hides
                           (RiverOpacity), 0 for as waterOpacity */
  float foamColour[3];  /* SCENE3D_FRAME_FOAM_COLOUR: multiplies white
                           water, along shores and in a wake. Without it,
                           white */
  float rememberedTint[3]; /* SCENE3D_FRAME_REMEMBERED: what multiplies
                              remembered ground in a SCENE3D_DRAW_LIT draw,
                              as Scene3dGroundColours.remembered does for the
                              ground builder. Without it,
                              SCENE3D_REMEMBERED_R, _G and _B */
  /* The sky's way round, each read only when its SCENE3D_SKY_* flag is set
   * in skyFlags; without, the SCENE3D_SKY_* built-ins below. Two marks stand
   * low in the sky, one due north and one due south, at markHeight degrees
   * over the horizon: [0] the north's, which is the sun, and [1] the south's,
   * a pale moon, or each the image scene3dGpuSetSkyImage gives it. */
  uint32_t skyFlags;
  float markColour[2][3]; /* the disc's colour, or what multiplies the image;
                             0..1 */
  float markSize[2];      /* how wide it looks, in degrees */
  float markGlow[2];      /* how strong the glow round it is, 1 the sun's */
  float markHeight;       /* degrees over the horizon */
  float markHeights[2];   /* one mark's own height (SCENE3D_SKY_NORTH_HEIGHT,
                             _SOUTH_HEIGHT), in place of markHeight */
  float markBearing;      /* SCENE3D_SKY_BEARING: both marks turned this many
                             degrees clockwise round the sky */
  float skyBearing;       /* SCENE3D_SKY_TURN: the sky's own layout (clouds,
                             brightening) turned this many degrees clockwise
                             round the sky */
  float skyBrightening;   /* the sky and the haze are this much brighter due
                             north and darker due south, 0 for none */
  float cloudsEast;       /* how far the sky's clouds gather into the east,
                             0 spread evenly to 1 none outside it */
  float cloudsSouth;      /* how far the sky takes the south-cloud layout
                             (CloudsSouth), 0 none to 1 all */
  float tiltShiftCut;     /* how much of the blur at the top and bottom is
                             taken away, 0 none to 1 all of it */
  /* Ground out of sight and the focus blur. Each is left at zero, as a frame
   * that does not care leaves it, for the built-in look: ground out of sight
   * dimmed, nothing blurred for it, and the blur at the top and bottom. */
  float sightUndim;     /* how much less ground out of sight is dimmed, greyed
                           and cooled, 0..1: 1 draws it as in sight. Every
                           quality */
  float shoreBand;      /* how strongly the ground just above a shore is
                           drawn wet and the foam along it comes and goes,
                           0 for neither, 1 the built-in, up to 2
                           (scene3dLookShoreBand says). The ground is to be
                           built for it: scene3dGroundSeenSetShoreBand */
  float sightBlur;      /* how much ground out of sight is blurred, 0 for
                           none, 1 a little out of focus, up to 2. Medium
                           quality and up, in a finished frame */
  uint32_t focusBlur;   /* SCENE3D_FOCUS_*, in a finished frame. Its blurs
                           by distance need Scene3dDetail.focusKinds (ultra
                           quality); without it the blur at the top and bottom
                           is drawn for them (scene3dDetailFocusDrawn) */
  float focusStrength;  /* how strong the focus blur is, 0 for 1, its own;
                           a focus blur of none is SCENE3D_FOCUS_OFF */
  float followed[3];    /* where the camera follows: the place the focus blurs
                           by distance keep sharp, and the player's own tank,
                           which the blur of ground out of sight leaves alone */
  /* With SCENE3D_FRAME_WINDOW, the squares the picture is kept to as their
   * west, north, east and south edges in map squares (scene3dWindowEdges),
   * and the colour of the picture everywhere else, 0..1. A frame with no
   * sky (SCENE3D_FRAME_NO_SKY) wants it as clearColour too. */
  float window[4];
  float windowColour[3];
} Scene3dGpuFrame;

/* Scene3dGpuFrame.focusBlur */
#define SCENE3D_FOCUS_BUILT_IN 0u /* the blur at the top and bottom */
#define SCENE3D_FOCUS_OFF      1u /* none */
#define SCENE3D_FOCUS_DEPTH    2u /* by distance from the eye, nearer or
                                     further than the place followed */
#define SCENE3D_FOCUS_BAND     3u /* by distance along the ground, up or down
                                     the picture, from the place followed */
#define SCENE3D_FOCUS_CLOSE    4u /* SCENE3D_FOCUS_DEPTH, strongest with the
                                     camera low and nothing looking straight
                                     down */
#define SCENE3D_FOCUS_KINDS    5u

/* Scene3dGpuFrame.skyFlags */
#define SCENE3D_SKY_NORTH_COLOUR 0x1u
#define SCENE3D_SKY_SOUTH_COLOUR 0x2u
#define SCENE3D_SKY_NORTH_SIZE   0x4u
#define SCENE3D_SKY_SOUTH_SIZE   0x8u
#define SCENE3D_SKY_NORTH_GLOW   0x10u
#define SCENE3D_SKY_SOUTH_GLOW   0x20u
#define SCENE3D_SKY_HEIGHT       0x40u
#define SCENE3D_SKY_BRIGHTENING  0x80u
#define SCENE3D_SKY_CLOUDS_EAST  0x100u
#define SCENE3D_SKY_CLOUDS_SOUTH 0x200u
#define SCENE3D_SKY_NORTH_HEIGHT 0x400u
#define SCENE3D_SKY_SOUTH_HEIGHT 0x800u
#define SCENE3D_SKY_BEARING      0x1000u
#define SCENE3D_SKY_TURN         0x2000u

/* The marks and the way round as built in. The marks stand where the chase
 * camera, which sees only a few degrees above the horizon, has them in the
 * top of the picture when it faces their way. */
#define SCENE3D_SKY_BUILT_IN_HEIGHT       2.6f  /* degrees */
#define SCENE3D_SKY_BUILT_IN_NORTH_SIZE   2.4f  /* degrees */
#define SCENE3D_SKY_BUILT_IN_SOUTH_SIZE   2.0f
#define SCENE3D_SKY_BUILT_IN_NORTH_GLOW   0.35f
#define SCENE3D_SKY_BUILT_IN_SOUTH_GLOW   0.25f
#define SCENE3D_SKY_BUILT_IN_BRIGHTENING  0.15f
#define SCENE3D_SKY_BUILT_IN_CLOUDS_EAST  0.85f
/* The moon's colour. */
#define SCENE3D_SKY_MOON_R 0.86f
#define SCENE3D_SKY_MOON_G 0.90f
#define SCENE3D_SKY_MOON_B 1.00f

/* Which mark: Scene3dGpuFrame.markColour's first index and
 * scene3dGpuSetSkyImage's. */
#define SCENE3D_SKY_NORTH 0
#define SCENE3D_SKY_SOUTH 1

/* The sea beyond the map before it is lit, R, G, B. */
#define SCENE3D_FAR_SEA_R 0.10f
#define SCENE3D_FAR_SEA_G 0.28f
#define SCENE3D_FAR_SEA_B 0.54f

/* Scene3dGpuFrame.quality: what a frame spends on its looks.
 *   low     no finishing (see SCENE3D_FRAME_NO_FINISH: no glow, no creases
 *           darkened, no blur), no clouds, a 1024-pixel shadow map
 *   medium  everything, with a 2048-pixel shadow map
 *   high    the same with a 4096-pixel shadow map, smoother shadow edges, a
 *           wider glow, trees detailed further off, more effects, and birds
 *           and bubbles
 *   ultra   everything high has, plus the showier lighting, water, sky and
 *           effects
 */
#define SCENE3D_QUALITY_DEFAULT 0u /* medium */
#define SCENE3D_QUALITY_LOW     1u
#define SCENE3D_QUALITY_MEDIUM  2u
#define SCENE3D_QUALITY_HIGH    3u
#define SCENE3D_QUALITY_ULTRA   4u

/* Scene3dGpuFrame.style: the look of the world, which the skin decides
 * (Look in its [Scene3d] section), while the quality decides how much of it
 * is drawn.
 *   plain      the built-in look: block buildings, the built-in models and
 *              the ground's plain colours
 *   miniature  a painted tabletop model: brick lots with pitched roofs,
 *              rubble, firs, ground cover, the fuller built-in models and
 *              the palette of scene3d_palette.h, with its surfaces, matt
 *              finish and colour grade
 */
#define SCENE3D_STYLE_PLAIN     0u
#define SCENE3D_STYLE_MINIATURE 1u

#define SCENE3D_SHADOW_RADIUS   24.0f
#define SCENE3D_SHADOW_STRENGTH 0.62f

/* Scene3dGpuFrame.flags */
#define SCENE3D_FRAME_NO_SHADOWS 0x1u /* draw no shadows whatever the shadow
                                         fields hold */
#define SCENE3D_FRAME_NO_SKY     0x2u /* leave clearColour where nothing is
                                         drawn, with no sky, no sea beyond
                                         the map and no haze lying low */
#define SCENE3D_FRAME_NO_FINISH  0x4u /* draw straight into the picture: no
                                         glow, no blur and colours cut off at
                                         white, as at low quality */
#define SCENE3D_FRAME_NO_BLOOM   0x8u /* no glow round what is brighter than
                                         white */
#define SCENE3D_FRAME_NO_TILT_SHIFT 0x10u /* no blur at the top and bottom */
#define SCENE3D_FRAME_NO_CLOUDS  0x20u /* no clouds in the sky and none
                                         under the eye (clouds) */
#define SCENE3D_FRAME_FOCUS      0x40u /* focus is set */
#define SCENE3D_FRAME_GRID       0x100u /* a faint line along the edges of
                                           the map's squares, on the ground */
#define SCENE3D_FRAME_NO_CONTACT 0x80u /* no darkening of the creases where
                                          things meet the ground */
#define SCENE3D_FRAME_MARKS      0x200u /* SCENE3D_DRAW_LIT draws show the
                                           squares marked in the lit map's
                                           blue (scene3dGpuSetLitMap) */
#define SCENE3D_FRAME_SKY_TOP      0x400u  /* skyTop is set */
#define SCENE3D_FRAME_SKY_HORIZON  0x800u  /* skyHorizon is set */
#define SCENE3D_FRAME_CLOUD_COLOUR 0x1000u /* cloudColour is set */
#define SCENE3D_FRAME_FAR_SEA      0x2000u /* farSea is set */
/* How much the deepest see-through water hides, as the shader draws it. */
#define SCENE3D_WATER_OPACITY 0.93f
#define SCENE3D_FRAME_FOAM_COLOUR  0x4000u /* foamColour is set */
#define SCENE3D_FRAME_REMEMBERED   0x8000u /* rememberedTint is set */
#define SCENE3D_FRAME_SIGHT_LINE   0x10000u /* a thin line round what is in
                                               sight, medium quality and up,
                                               in a finished frame */
#define SCENE3D_FRAME_SKY_HELD     0x20000u /* the sky and the haze held to
                                               the palette's SkyColour in any
                                               look */
#define SCENE3D_FRAME_SKY_FREE     0x40000u /* and not held, even in the
                                               miniature look, where they are
                                               held otherwise */
#define SCENE3D_FRAME_NO_WATER_GRID 0x100000u /* the grid (SCENE3D_FRAME_GRID)
                                                is not drawn on water */
#define SCENE3D_FRAME_HORIZON_SEA  0x200000u /* the sky's sea below the
                                                horizon runs under the far
                                                map too, hazed from fogStart
                                                to fogEnd as the ground is */
#define SCENE3D_FRAME_NO_ROOF_GRID 0x400000u /* the grid (SCENE3D_FRAME_GRID)
                                                is not drawn on plain level
                                                tops: roofs, wall tops and
                                                the rest built on the ground */
#define SCENE3D_FRAME_GRID_LIGHT 0x800000u /* the grid (SCENE3D_FRAME_GRID)
                                              is drawn lighter than the
                                              ground where the ground is
                                              dark, so it shows on black, in
                                              the plain look (a skin's
                                              Grid=On or Grid=Light) */
#define SCENE3D_FRAME_WINDOW       0x80000u /* nothing outside window is
                                               drawn, into the picture or the
                                               shadows, and windowColour is
                                               there in its place */

/* Scene3dGpuDraw.flags */
#define SCENE3D_DRAW_TWO_SIDED 0x1u /* draw back faces too (cut-out sprites) */
#define SCENE3D_DRAW_BLEND     0x2u /* alpha blend the whole mesh and leave
                                       depth unwritten. The drawer keeps it
                                       until the frame ends and draws it
                                       after everything solid, in the order
                                       these were given. Casts no shadow */
#define SCENE3D_DRAW_NO_SHADOW 0x4u /* casts no shadow (a marker, a flash) */
#define SCENE3D_DRAW_ANIM      0x8u /* the draw's own motion is in `anim`, and
                                       `model` is used whole, bottom row and
                                       all */
#define SCENE3D_DRAW_LIT       0x10u /* coloured as the lit map says the
                                       ground under each pixel is lit:
                                       remembered ground darker and greyer,
                                       as the ground builder makes it. For
                                       chunks built with every square live
                                       (scene3dGroundSeenSetLitByDrawer) */
#define SCENE3D_DRAW_GROUND    0x20u /* a mesh of the ground's chunks, whose
                                       bases' flags are lowered as
                                       scene3dGpuSetFlagsDown says */
#define SCENE3D_DRAW_WALL      0x40u /* a model, not part of the ground,
                                       that hides a tank or a builder as
                                       the ground's walls do, so he is
                                       drawn through it with his line round
                                       him: the boarding round a wall or a
                                       pillbox being built. Walls, pillboxes
                                       and boats are in the ground's chunks
                                       and need no flag */
#define SCENE3D_DRAW_OVER_SMOKE 0x80u /* a shell or a big blast's streamers:
                                       where smoke and fire are drawn at half
                                       size it is drawn over all of them, its
                                       solid parts as well as its tracer and
                                       its trail, and hidden only by what is
                                       solid. Nothing where they are not */
#define SCENE3D_DRAW_FADES 0x1000u /* the bits and sparks a blast throws:
                                       where smoke and fire are drawn at half
                                       size they are drawn over them, fainter
                                       for what is nearer. Nothing where they
                                       are not */

/* One mesh drawn once.
 *
 * A mesh may hold see-through triangles among its solid ones: any triangle
 * with a vertex whose alpha is under 255, or whose image's alpha is blended
 * (Image alpha in scene3d_types.h). The drawer draws the solid ones when
 * asked and keeps the others until the frame ends, when it blends them over
 * the finished solid picture, ground first and then models from the furthest
 * to the nearest, leaving depth unwritten. That is how painted water shows
 * its bed and how smoke and dust are drawn, with nothing for the caller to
 * do. See-through triangles cast no shadow. A texture's alpha multiplies the
 * pixel's, so it shows on see-through triangles; on solid ones a skin
 * file's image may cut pixels out where its alpha is low, in the picture
 * and in the shadow alike.
 *
 * Small see-through things are batched. A mesh with no more than 160
 * see-through triangles (640 at ultra quality), none of a material the vertex
 * shader moves, drawn with no cutoff, haze or motion of its own, is not drawn
 * by itself: the drawer puts its triangles where the draw places them and
 * draws them from one buffer, a draw for each texture they are drawn with
 * (none being one), furthest first within each. A thing joins the draw of the
 * last one with its texture before it, furthest first, unless something
 * between them in that order may cover the same pixels, when it starts a draw
 * of its own; two see-through things that share no pixel look the same drawn
 * in either order. A frame with a hundred puffs of smoke and explosions
 * painted from one image is a draw or two more than a frame with none.
 *
 * A SCENE3D_MATERIAL_FACING vertex is turned to face the eye round the place
 * the draw puts the mesh's origin, and lit as something facing the sky (or
 * glowing, where it says so: Image alpha), in every draw: batched, by
 * itself, or into the shadow map.
 *
 * A mesh may have detail: its SCENE3D_MATERIAL_LEAVES triangles are drawn
 * only within a distance of the eye that goes with the frame's quality, 8,
 * 12 or 18 squares, and its SCENE3D_MATERIAL_LEAVES_FAR triangles stand in
 * for them at every distance, a little inside them. Over the last third of
 * that distance a whole tree whose vertices say where its trunk is
 * (SCENE3D_LEAF_ANCHOR) shrinks into its stand-in, so no tree changes at
 * once: to a point, or, where it carries SCENE3D_CARRY_SETTLE, a little,
 * into a stand-in that has every part of it. The stand-ins are also what casts the leaves' shadow
 * at any distance. A forest's trees are built that way. A frame at low
 * quality leaves out the trees marked SCENE3D_CARRY_SPARE.
 *
 * The drawer keeps a ball round each mesh and leaves out a draw that is
 * wholly outside the picture, so a caller may draw everything near the
 * camera without working out what shows. */
typedef struct Scene3dGpuDraw {
  const Scene3dGpuMesh    *mesh;
  const Scene3dGpuTexture *texture;     /* NULL: vertex colours alone */
  float                    model[16];   /* column-major. Without
                                           SCENE3D_DRAW_ANIM its bottom row,
                                           which a matrix that places a model
                                           leaves at 0 0 0 1, may carry the
                                           draw's own motion (see
                                           scene3dMatSetAnim in
                                           scene3d_camera.h), and the drawer
                                           takes that out before it uses the
                                           matrix: such a matrix must be one
                                           that only turns, scales and moves.
                                           With the flag the matrix is used
                                           as it is */
  float                    alphaCutoff; /* a pixel with alpha below this is
                                           not drawn; 0 keeps every pixel */
  float                    haze;        /* 0..1 mixed toward the fog colour
                                           on top of distance haze */
  uint32_t                 flags;
  float                    anim[4];     /* with SCENE3D_DRAW_ANIM, the draw's
                                           own motion, SCENE3D_ANIM_* of
                                           scene3d_camera.h. Without the flag
                                           it is not read, so a zeroed draw
                                           needs to set nothing here */
  float                    track[2][4]; /* for a model with a texture, each
                                           track's (left, x < 0, then right):
                                           how far its textured vertices'
                                           coordinates are moved, u and v
                                           (scene3dTrackShift), and how far
                                           they move for each square round
                                           the loop, u and v
                                           (scene3dGltfTrackAdvance), which
                                           is the way a fast track's texture
                                           is smeared. A track vertex with no
                                           texture coordinates has the
                                           built-in links and reads none of
                                           this; zero moves nothing */
  /* For a model with a texture, a skin file's normal map and finish map
   * (Maps in scene3d_gltf.h), each made as the texture is
   * (scene3dGpuTextureCreateModel) and read by the same coordinates, or
   * NULL for none; normalScale is the normal map's scale. Drawn at ultra
   * quality only: at any other a draw with maps is drawn as with none. */
  const Scene3dGpuTexture *normalMap;
  const Scene3dGpuTexture *finishMap;
  float                    normalScale;
  /* A boat riding the swell (scene3d_swell.h): how far the model is lifted,
   * its nose up and its right side down, radians, about its origin, before
   * the matrix places it; the white water round it (bow wave and foam)
   * stays on the flat water. Zero for anything else, and a draw with any of
   * it never goes into the frame's batch. */
  float                    swell[4];
  /* A tank's barrel raised (Scene3dPlacement.gun): how far, radians, up at
   * the front, and the point in the model's own space its gun parts
   * (SCENE3D_MATERIAL_GUN) turn about, its height and its z (behind the
   * middle; ahead is less than 0). The gun slides back along the raised
   * barrel as it fires. A first number of 0 turns nothing, and a draw with
   * one that is not 0 never goes into the frame's batch. */
  float                    gun[4];
  /* A tank's turret turned apart from its hull, to where the tank aims
   * (Scene3dPlacement.turret): how far, radians clockwise seen from above,
   * and the x and z in the model's own space it turns about. Its turret's
   * parts (SCENE3D_TURRET_MARK) and its gun parts turn about the model's up
   * axis through that point. A first number of 0 turns nothing, and a draw
   * with one that is not 0 never goes into the frame's batch. */
  float                    turret[3];
  /* A tank or a builder the trees are cut away for where they hide it, its
   * silhouette see-through trees and a line round it, in the colour this
   * names: SCENE3D_CUT_SELF, _ALLY, _ENEMY or _BUILDER. 0 for anything
   * else. */
  uint8_t                  cut;
} Scene3dGpuDraw;

/* Scene3dGpuDraw.cut */
#define SCENE3D_CUT_SELF    1 /* the player's own tank or builder */
#define SCENE3D_CUT_ALLY    2 /* an ally's tank */
#define SCENE3D_CUT_ENEMY   3 /* an enemy's tank */
#define SCENE3D_CUT_BUILDER 4 /* any builder not the player's own, whoever's
                                 he is */

/* The time a frame whose Scene3dGpuFrame.time is frameTime is drawn at,
 * in seconds: frameTime, or for 0 the drawer's own clock, which comes round
 * once an hour. The water's waves move by it, and a boat riding them is
 * placed by the same (scene3d_swell.h). */
float scene3dGpuClock(float frameTime);

/* A drawer on a device the caller owns and keeps alive until
 * scene3dGpuDestroy. msaaSamples is 1, 2, 4 or 8 and is lowered to what the
 * device supports. NULL when the device takes none of the shader formats
 * this module carries (SPIR-V, DXIL and MSL, or WGSL alone in the web
 * client).
 *
 * The shaders, pipelines and samplers are the device's, not the drawer's:
 * the first drawer made on a device for a sample count builds them, which
 * takes seconds on some drivers, and every other drawer made on it for that
 * count while one is alive uses the same ones. They go with the last of
 * those drawers, unless the device is kept (scene3dGpuKeepShared). Drawers
 * may be made and destroyed on any thread; a second made while the first is
 * still building them waits for it. */
Scene3dGpu *scene3dGpuCreate(struct SDL_GPUDevice *device, int msaaSamples);
void scene3dGpuDestroy(Scene3dGpu *gpu);

/* While keep is set, a device's shaders, pipelines and samplers stay made
 * after its last drawer is destroyed, so that the next drawer made on it is
 * quick. Cleared, they go with its last drawer, at once where it has none.
 * A caller that keeps a device clears it before it destroys the device. */
void scene3dGpuKeepShared(struct SDL_GPUDevice *device, bool keep);

/* Whether the device's shaders, pipelines and samplers for msaaSamples are
 * made, so that the next drawer made on it does not make them. */
bool scene3dGpuSharedMade(struct SDL_GPUDevice *device, int msaaSamples);

/* Whether they are being made now, on whatever thread: a drawer made
 * meanwhile waits for that making to end. */
bool scene3dGpuSharedBuilding(struct SDL_GPUDevice *device, int msaaSamples);

/* The same shaders, pipelines and samplers made a few at a time, for a host
 * that shows how far it has got (the game's bar and loading screen). Begin
 * registers the making in the device's table at once, so that a drawer made
 * meanwhile, on any thread, waits for it rather than making its own; where
 * another drawer is making them already, this making waits for that one
 * instead and makes nothing. Begin is NULL where they are made already, or
 * with no memory. Step makes the next pieces, at least one, until budgetNs
 * has gone (one with 0), each piece one pipeline or a run of quick calls: a
 * pipeline that takes a driver seconds to make still blocks for that long.
 * Waiting, Step waits at most 20 ms (or budgetNs, if less) so its thread can
 * be stopped. It is true once there is nothing more to make or wait for.
 * Done is how far it has got, 0 to 1, the other making's while waiting. End
 * hands what was made to every drawer made on the device after
 * (scene3dGpuCreate then makes nothing) and wakes those waiting, and frees
 * m; true where the device has them now. Called before Step is true it lets
 * go of what was made, and a drawer waiting for it makes them itself. A
 * making is used by one thread at a time, which need not be the one that
 * draws: the game makes them on a thread of its own, as SDL's GPU device
 * takes shaders and pipelines made on any thread, and the one upload here
 * acquires and submits its command buffer on the thread it runs on. The
 * device is kept (scene3dGpuKeepShared) so that what End hands over stays
 * until the first drawer takes it. */
typedef struct Scene3dGpuMaking Scene3dGpuMaking;
Scene3dGpuMaking *scene3dGpuMakingBegin(struct SDL_GPUDevice *device,
                                        int msaaSamples);
bool scene3dGpuMakingStep(Scene3dGpuMaking *m, uint64_t budgetNs);
float scene3dGpuMakingDone(const Scene3dGpuMaking *m);
bool scene3dGpuMakingEnd(Scene3dGpuMaking *m);
/* The kind of video memory (scene3d_vram.h) the meshes and textures the
 * drawer makes from now on are counted as, until it is set again. Returns
 * the kind it was, for the caller to put back. A mesh keeps its kind when
 * it is updated. The drawer's own targets, shadow maps, ground images and
 * effects are counted as their own kinds whatever this is. */
Scene3dVramKind scene3dGpuVramUse(Scene3dGpu *gpu, Scene3dVramKind kind);

/* The sample count in use after the device's limits were applied. */
int scene3dGpuSamples(const Scene3dGpu *gpu);

/* The sample count a drawer made on the device for `wanted` would use:
 * the most of 1, 2, 4 and 8 the device can draw the picture and its depth
 * with that is not more than wanted. */
int scene3dGpuSamplesFor(struct SDL_GPUDevice *device, int wanted);

/* The most a side of the drawer's shadow maps may be, in pixels, for a
 * picture too small to need the full size; 0, as a drawer starts, for the
 * side the frame's shadow level gives (scene3dDetailShadowSide). A map made
 * at another side is made again when a frame next draws shadows with it. */
void scene3dGpuSetShadowSideMost(Scene3dGpu *gpu, uint32_t most);

/* The SCENE3D_QUALITY_* every frame is drawn at whatever it asks for, from
 * WINBOLO_SCENE3D_QUALITY=low|medium|high|ultra when the drawer was created;
 * SCENE3D_QUALITY_DEFAULT when that is not set. */
uint32_t scene3dGpuForcedQuality(const Scene3dGpu *gpu);

/* Uploads a mesh. The Scene3dMesh is copied and may be freed or reused
 * straight after. An empty mesh is allowed and draws nothing. */
Scene3dGpuMesh *scene3dGpuMeshCreate(Scene3dGpu *gpu, const Scene3dMesh *mesh);
/* Replaces the whole contents, growing the buffers when the mesh has. */
bool scene3dGpuMeshUpdate(Scene3dGpu *gpu, Scene3dGpuMesh *gpuMesh,
                          const Scene3dMesh *mesh);
void scene3dGpuMeshDestroy(Scene3dGpu *gpu, Scene3dGpuMesh *gpuMesh);

/* What an upload works out from a mesh before it copies it to the GPU: the
 * order its triangles are kept in and the balls round its parts. It needs no
 * device, so a mesh built on another thread can have it made there, and the
 * upload on the drawer's thread is then the copying alone. NULL where memory
 * ran out. */
typedef struct Scene3dGpuMeshOrder Scene3dGpuMeshOrder;
Scene3dGpuMeshOrder *scene3dGpuMeshOrderMake(const Scene3dMesh *mesh);
void scene3dGpuMeshOrderFree(Scene3dGpuMeshOrder *order);
/* scene3dGpuMeshCreate and scene3dGpuMeshUpdate with an order made from this
 * same mesh, unchanged since, which they use up; NULL works it out here. The
 * result is the same either way. The order is freed in any case. */
Scene3dGpuMesh *scene3dGpuMeshCreateOrdered(Scene3dGpu *gpu,
                                            const Scene3dMesh *mesh,
                                            Scene3dGpuMeshOrder *order);
bool scene3dGpuMeshUpdateOrdered(Scene3dGpu *gpu, Scene3dGpuMesh *gpuMesh,
                                 const Scene3dMesh *mesh,
                                 Scene3dGpuMeshOrder *order);

/* A texture from width * height * 4 bytes of R, G, B, A, top row first.
 * smooth picks linear filtering; pass false for pixel art. */
Scene3dGpuTexture *scene3dGpuTextureCreate(Scene3dGpu *gpu,
                                           const uint8_t *rgba, int width,
                                           int height, bool smooth);
/* A sheet of square pixel-art tiles, each cellSize pixels across and packed
 * edge to edge, as R, G, B, A bytes like scene3dGpuTextureCreate. It is drawn
 * crisp close up and, from smaller copies of itself, steady far away. The
 * copies stop at one pixel for each tile and every pixel of a copy is made
 * from one tile alone, so neighbouring tiles never mix. A sheet whose width
 * or height is not a multiple of cellSize, or a cellSize that is not a power
 * of two, gets no copies and draws as scene3dGpuTextureCreate(.., false). */
Scene3dGpuTexture *scene3dGpuTextureCreateAtlas(Scene3dGpu *gpu,
                                                const uint8_t *rgba, int width,
                                                int height, int cellSize);
/* A model's texture, as R, G, B, A bytes like scene3dGpuTextureCreate: drawn
 * smooth, repeating each way, and from smaller copies of itself further
 * off, which halve it for as long as both sides halve evenly. */
Scene3dGpuTexture *scene3dGpuTextureCreateModel(Scene3dGpu *gpu,
                                                const uint8_t *rgba, int width,
                                                int height);
void scene3dGpuTextureDestroy(Scene3dGpu *gpu, Scene3dGpuTexture *texture);

/* The lit map: how lit each square of the map is drawn, for SCENE3D_DRAW_LIT
 * draws. SCENE3D_LIT_MAP_SIDE rows of as many texels, R, G, B, A, row y
 * holding squares (0, y) onwards, as scene3dRevealTexels writes it: R the
 * share of the ground round the square that is lit, G the square's own. A
 * pixel reads the map smoothed between the middles of squares: painted ground
 * reads R, eased, and ground drawn from a tile sheet (squares) reads G. B is
 * 255 less the front of light coming into sight, or, in a frame with
 * SCENE3D_FRAME_MARKS, 255 less the marks a host has put on the square
 * (SCENE3D_VIEW_SQUARE_* in scene3d_view.h). As the ground builder does, a
 * vertex colour is darkened and loses some of its colour, and a texture's
 * colours are only darkened; where there is a front the colour is made
 * brighter, by up to SCENE3D_REVEAL_FRONT_GLOW of it. Copied to the GPU at
 * once, so it may be called while a frame is being drawn and that frame reads
 * it. Until it is first called every square reads as in sight. */
#define SCENE3D_LIT_MAP_SIDE 256
bool scene3dGpuSetLitMap(Scene3dGpu *gpu, const uint8_t *rgba, bool squares);

/* A skin's images for painted ground (Ground images in scene3d_types.h), in
 * place of any given before: count images of side by side pixels, side a
 * power of two, as R, G, B, A bytes one after another, top row first, and
 * for each of `surfaces` surfaces (Scene3dGroundSurface in
 * scene3d_ground.h) the image it is drawn with, layer[surface], or -1 for
 * none. Copied to the GPU at once with smaller copies of each down to a
 * pixel, which a pixel of ground reads as it is far off; the pixels may be
 * freed straight after. NULL rgba, or a count of 0, takes them all away. A
 * surface with no image is drawn as it is built in. False where the GPU
 * could not take them, and there are then none.
 *
 * How the drawer lays them: by world position, flat on level faces, along
 * and up an upright face from the top edge its vertices give, and on a slant
 * the two mixed by how the face leans, so that each repeats over the ground
 * with no seam at a square's or a chunk's edge. A vertex that blends between
 * squares mixes each square's image by how near its middle is, as the
 * colours blend, and the built-in look stands for any square whose surface
 * has none. An image multiplies the vertex's colour, which is the
 * surface's built-in or skin's colour with its shading, so white in an
 * image keeps the colour as it is: a pale image is a pattern over the
 * colour, and an image in full colour wants the surface's [Scene3d] colour
 * set to white. The built-in pattern of the surface's material (the mottle
 * of ground, a swamp's mud and reeds, brick courses, slabs, beds of rock) is
 * not drawn over an image; the light, shadow, haze, remembered ground's
 * dimming, the grid, and on ground the tint of height and slope and the
 * contour lines still are. */
bool scene3dGpuSetGroundImages(Scene3dGpu *gpu, const uint8_t *rgba,
                               int count, int side, const int *layer,
                               int surfaces);
/* How many squares one copy of each surface's image covers, each way, for
 * `surfaces` surfaces. A surface given none, or 0, is drawn with one pixel
 * of its image all over: give every surface its repeat
 * (scene3dLookRepeat). Kept until set again; the next frame has it. */
void scene3dGpuSetGroundRepeats(Scene3dGpu *gpu, const float *repeat,
                                int surfaces);

/* A skin's image for a mark in the sky (SCENE3D_SKY_NORTH or _SOUTH), drawn
 * in place of the built-in sun or moon: side by side pixels, side a power of
 * two, as R, G, B, A bytes, top row first, its alpha kept. It stands upright
 * facing the eye, as wide as the mark, and is drawn from smaller copies of
 * itself as it is small. Copied to the GPU at once. NULL rgba takes it away.
 * False where the GPU could not take it, and the mark is then built in. */
bool scene3dGpuSetSkyImage(Scene3dGpu *gpu, int mark, const uint8_t *rgba,
                           int side);

/* An off-screen colour target with its depth buffer. To change size, destroy
 * it and create another. */
Scene3dGpuTarget *scene3dGpuTargetCreate(Scene3dGpu *gpu, int width,
                                         int height);
void scene3dGpuTargetDestroy(Scene3dGpu *gpu, Scene3dGpuTarget *target);
int scene3dGpuTargetWidth(const Scene3dGpuTarget *target);
int scene3dGpuTargetHeight(const Scene3dGpuTarget *target);
/* The colour image as an SDL GPU texture, R8G8B8A8_UNORM, usable as a
 * sampler source. sdl3DrawWrapGpuTexture wraps it for the 2D renderer. */
struct SDL_GPUTexture *scene3dGpuTargetColourTexture(
    const Scene3dGpuTarget *target);
/* Copies the colour image out as width * height * 4 bytes of R, G, B, A, top
 * row first. Waits for the GPU, so it is for screenshots and tests. */
bool scene3dGpuTargetReadPixels(Scene3dGpu *gpu,
                                const Scene3dGpuTarget *target,
                                uint8_t *rgbaOut);
/* The same copy without the wait, for a picture taken while frames go on
 * being drawn: ReadStart hands the GPU a copy of the colour image as the
 * frames handed to it so far leave it, into a buffer of the read's own, and
 * returns at once. ReadPoll asks whether the copy is done: 1 with the
 * width * height * 4 bytes (ReadWidth, ReadHeight) written to rgbaOut
 * (or none, for a NULL rgbaOut, which only asks), 0 while it is still on
 * its way, -1 when it failed. ReadDrop lets go of the
 * read and its buffer, done or not. NULL when the copy could not be asked
 * for. */
typedef struct Scene3dGpuRead Scene3dGpuRead;
Scene3dGpuRead *scene3dGpuTargetReadStart(Scene3dGpu *gpu,
                                          const Scene3dGpuTarget *target);
int scene3dGpuReadWidth(const Scene3dGpuRead *read);
int scene3dGpuReadHeight(const Scene3dGpuRead *read);
int scene3dGpuReadPoll(Scene3dGpu *gpu, Scene3dGpuRead *read,
                       uint8_t *rgbaOut);
void scene3dGpuReadDrop(Scene3dGpu *gpu, Scene3dGpuRead *read);
/* Waits until the GPU has run every frame handed to it. A tool that draws
 * frame after frame to a target shows nothing on screen to pace it, and each
 * frame still waiting keeps its own copies of the targets: call this after a
 * frame that is not read back. */
bool scene3dGpuWaitIdle(Scene3dGpu *gpu);

/* Starts a frame: clears the target's colour and depth. Unless the frame
 * turns shadows off, every solid draw is also drawn into a shadow map as the
 * light sees it, which the frame's own picture then reads. */
bool scene3dGpuFrameBegin(Scene3dGpu *gpu, Scene3dGpuTarget *target,
                          const Scene3dGpuFrame *frame);
void scene3dGpuFrameDraw(Scene3dGpu *gpu, const Scene3dGpuDraw *draw);

/* The bases' flags the frame in progress draws on their way down their poles
 * or back up, or kept down (scene3d_flags.h): for each, down[i][0] and [1]
 * its base's square and down[i][2] how far its cloth is lowered, as
 * scene3dFlagsDownIn and scene3dFlagsKeptIn give them, up to
 * SCENE3D_FLAGS_DOWN. The cloth (SCENE3D_MATERIAL_CLOTH) on those squares of
 * every draw marked SCENE3D_DRAW_GROUND from then on is drawn that much
 * lower, in the picture and in the shadows. A frame starts with none; the
 * caller gives them only at the qualities that draw them. */
void scene3dGpuSetFlagsDown(Scene3dGpu *gpu, const float (*down)[4],
                            int count);
/* Ends the frame and hands it to the GPU. The target's colour image holds
 * the picture for anything submitted after this returns. */
bool scene3dGpuFrameEnd(Scene3dGpu *gpu);

/* What a frame cost. */
typedef struct Scene3dGpuStats {
  int      draws;        /* draw calls into the picture, blended ones too */
  int      blendedDraws; /* how many of them were blended at the end */
  int      thinnedDraws; /* solid draws whose trees that may hide a tank or
                            a builder were drawn again at the end: into the
                            cut mask, solid outside its silhouettes, and
                            inside them depth and then see-through colour */
  int      cutDraws;     /* tanks and builders drawn into the cut mask */
  int      shadowDraws;  /* draw calls into the shadow map */
  uint32_t triangles;    /* triangles sent to the picture */
  uint32_t shadowTriangles; /* triangles sent to the shadow map */
  int      leftOut;      /* draws asked for that were wholly outside both
                            the picture and the shadow map's ground */
  uint32_t batchVerts;   /* vertices put into the frame's batch */
  uint64_t batchNs;      /* time spent putting them there, in nanoseconds */
  uint64_t batchSendNs;  /* and sending them to the GPU */
  /* Counted since the drawer was made, not by frame: GPU buffers, transfer
   * buffers and textures made, and command buffers handed over for an
   * upload by itself. */
  uint32_t buffersMade;
  uint32_t transfersMade;
  uint32_t texturesMade;
  uint32_t uploadSubmits;
} Scene3dGpuStats;

/* The drawer works with the entity builder by itself, so a caller has nothing
 * to do for it. As a frame begins it reads the lights from blasts, what
 * pushes the ground cover aside, the craters filling, the trees growing and
 * where trees are cut away. When a frame ends it draws the marks on the
 * ground (scene3dEntitiesMarks) and the boats' white water
 * (scene3dEntitiesWakesIn) if the entities were built since the frame
 * before; scene3dGpuSetMarks(gpu, false) stops that for a caller that draws
 * them itself or wants none. And when a frame begins it tells the builder
 * the detail values and the look in use (scene3dEntitiesSetDetailIn,
 * scene3dEntitiesSetStyleIn), which is how low quality gets fewer effects and
 * no camera shake. */
void scene3dGpuSetMarks(Scene3dGpu *gpu, bool on);

/* Whether the wind moves trees and ground cover: the player's setting. On
 * unless set; off, they stand still. Flags fly either way. */
void scene3dGpuSetWind(Scene3dGpu *gpu, bool on);

/* Which entity state the drawer asks and tells those things. NULL, which is
 * how a drawer starts, is the one the process keeps; a view that builds its
 * placements with a state of its own (scene3d_entities.h) names it here once,
 * and names NULL again before it destroys the state. */
void scene3dGpuSetEntities(Scene3dGpu *gpu, Scene3dEntityState *state);

/* The frame in progress so far, or the last one once it has ended. */
void scene3dGpuFrameStats(const Scene3dGpu *gpu, Scene3dGpuStats *out);

/* Whether the drawer takes its GPU device as lost: frames running could not
 * be had or handed over for SCENE3D_LOST_MS (scene3d_gpu_plain.h), by this
 * drawer or another on the same device, which marks it for all. From then
 * on scene3dGpuFrameBegin returns false at once without asking the device;
 * the host lets go of the drawer and draws without it. */
bool scene3dGpuLost(const Scene3dGpu *gpu);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_GPU_H */
