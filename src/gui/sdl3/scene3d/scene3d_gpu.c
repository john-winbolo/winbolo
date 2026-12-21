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
 *Filename:      scene3d_gpu.c
 *Purpose:
 *  The 3D view's drawer on the SDL3 GPU API. See
 *  scene3d_gpu.h for the calls and scene3d_types.h for the
 *  world space, matrix and winding rules they follow.
 *
 *  A mesh's triangles are sorted when it is uploaded
 *  (scene3dGpuMeshUpdate): the small things on the ground
 *  and whole trees' leaves into a grid of cells, each drawn
 *  only near the eye; then level ground and the middle of a
 *  forest, which cast no shadow; then everything else
 *  solid; then the crowns that stand in for trees; then
 *  what is see-through.
 *
 *  A frame (scene3dGpuFrameBegin, FrameDraw, FrameEnd) is
 *  two passes recorded side by side: the picture, and the
 *  shadow map as the sun sees it, in a command buffer of
 *  its own with the same shaders. A draw is left out when
 *  it is outside both. Solid triangles are drawn as they
 *  come. The trees that may stand in front of a tank or a
 *  builder are left out of them, and at the frame's end
 *  drawn again solid wherever they do not hide one. Then
 *  the sky, and the see-through draws, which are kept and
 *  drawn furthest first after the marks on the ground,
 *  smoke and the like gathered into one buffer and turned
 *  to face the eye. Last the trees' pixels over a tank's or
 *  a builder's silhouette, see-through, and the line round
 *  the hidden part of it. A frame that is finished then
 *  goes through the screen passes: the glow round bright
 *  things, the darkened creases, and the last pass that
 *  folds the brightness back and blurs the far edges.
 *
 *  What each quality draws is in scene3d_detail.c;
 *  scene3dGpuFrameBegin takes the frame's own detail values,
 *  or its quality's, and sets the frame up by them. The
 *  vertex shader moves tracks, guns, flags and leaves and
 *  shrinks a far tree into its crown; its uniform block and
 *  the fragment shader's are the two structs below, byte
 *  for byte.
 *********************************************************/

#include "scene3d_gpu.h"

#include <stddef.h>

#include "../../../common/debug_switches.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>

#include "scene3d_camera.h"
#include "scene3d_entities.h"
#include "scene3d_flags.h"
#include "scene3d_flood.h"
#include "scene3d_ground.h"
#include "scene3d_gpu_plain.h"
#include "scene3d_look.h"
#include "scene3d_shared_table.h"
#include "scene3d_palette.h"
#include "scene3d_reveal.h"
#if defined(SCENE3D_SHADERS_WGSL)
/* The web build's shaders: WGSL alone (src/wasm/scene3d_shaders_wgsl.inc). */
#include "scene3d_shaders_wgsl.inc"
#else
#include "scene3d_shaders.inc"
#if defined(SDL_PLATFORM_APPLE)
/* Metal draws the scene with its fragment shader built as three, each
 * drawing its own materials: everything but water and white water, water,
 * and white water (the top of scene3d.frag.hlsl says why). Scene3dGpu.splits
 * is 3 on a device that takes MSL, and a range of triangles is then drawn
 * once with each (scene3dDrawRange). */
#define SCENE3D_SPLIT_METAL 1
#include "scene3d_shaders_metal.inc"
#endif
#endif
#include "scene3d_vram.h"

/* The most fragment shaders the scene's own is built as (Scene3dGpu.splits),
 * and how many pieces of a drawer's making the pipelines of those after the
 * first are: for each, the three sets of SCENE3D_PIPELINE_COUNT. */
#define SCENE3D_SPLITS 3
#if defined(SCENE3D_SPLIT_METAL)
#define SCENE3D_SPLIT_PIECES ((SCENE3D_SPLITS - 1) * 3 * 4)
#else
#define SCENE3D_SPLIT_PIECES 0
#endif

/* Pipelines are picked by the draw's flags: bit 0 two-sided, bit 1 blend. */
#define SCENE3D_PIPELINE_COUNT 4
/* Beside those flags, for scene3dCreatePipeline alone: depth and no colour. */
#define SCENE3D_PIPELINE_DEPTH_ONLY 0x100u

/* A tree's pixels over a tank's or a builder's silhouette are drawn
 * see-through and grey (the fragment shader's THIN_GREY): how much of the
 * tree shows there; and in the shadow map, where trees are thinned round
 * where each one stands (scene3dEntitiesClearings), how far past its reach,
 * in squares, the thinning dies away to nothing. Grey, they are told from
 * the rest at a glance, so they can show enough to keep the forest's
 * shape. */
#define SCENE3D_THIN_KEEP 0.40f
#define SCENE3D_THIN_SOFT 0.80f
/* But over the player's own tank, a tree between it and the eye
 * (scene3d.vert.hlsl, occluderAt) is drawn as a tinge of its own colour in
 * place of the grey, so the tank reads as inside the forest: how much of
 * the tree shows there. The line round the tank is drawn over it,
 * untinged. */
#define SCENE3D_OCCLUDER_TANK_TINT 0.5f

/* The trees cut away in front of a tank or a builder (Scene3dGpuDraw.cut):
 * those within a clearing's reach and SCENE3D_CUT_MARGIN more of the line
 * from it towards the eye, as far as SCENE3D_CUT_RISE above it and no
 * further than SCENE3D_CUT_LONGEST squares along it. The fragment shader's
 * CUT_MARGIN, CUT_RISE and CUT_LONGEST must stay the same. */
#define SCENE3D_CUT_MARGIN  0.25f
#define SCENE3D_CUT_RISE    3.0f
#define SCENE3D_CUT_LONGEST 8.0f
/* The cut mask (scene3dCutMask): r a silhouette, g a cut tree's pixel in
 * front of what is there, b the colour of the line round it. */
#define SCENE3D_CUT_FORMAT SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
/* Beside the pipeline flags, for scene3dCreatePipeline alone: into the cut
 * mask, a silhouette (with depth) or a cut tree's pixels (tested only). */
#define SCENE3D_PIPELINE_CUT_TANK 0x200u
#define SCENE3D_PIPELINE_CUT_TREE 0x400u
/* And into the half-size image of smoke and fire (scene3dHalfSmoke). */
#define SCENE3D_PIPELINE_HALF 0x800u
/* How far off that smoke is, times how much of what is behind it it hides. */
#define SCENE3D_HALF_AWAY_FORMAT SDL_GPU_TEXTUREFORMAT_R16_FLOAT
/* The line round a tank or a builder where trees hide it: its colours for
 * the player's own tank or builder, an ally's tank, an enemy's tank and any
 * other builder, how much of its colour the darker pixel outside it keeps,
 * and how wide it is, a pixel for every SCENE3D_CUT_LINE_PER pixels of the
 * picture's height, from SCENE3D_CUT_LINE_LEAST to SCENE3D_CUT_LINE_MOST. */
static const float kScene3dCutColour[4][3] = {
    {1.00f, 0.86f, 0.10f}, /* the player's own: yellow */
    {0.20f, 0.95f, 0.40f}, /* an ally's tank: green */
    {1.00f, 0.22f, 0.16f}, /* an enemy's tank: red */
    {1.00f, 1.00f, 1.00f}, /* any other builder: white */
};
#define SCENE3D_CUT_EDGE      0.25f
#define SCENE3D_CUT_LINE_PER  360
#define SCENE3D_CUT_LINE_LEAST 2
#define SCENE3D_CUT_LINE_MOST  5

#define SCENE3D_COLOUR_FORMAT SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
/* What a frame that is finished afterwards is drawn into: colours that may
 * go over white. */
#define SCENE3D_BRIGHT_FORMAT SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT
/* In such a frame the alpha of what is solid is its distance from the eye,
 * for finding creases, and this is the alpha where nothing solid is. */
#define SCENE3D_DISTANCE_NOTHING 60000.0f
/* At ultra quality the same distances again, as full floats, in an image of
 * their own (Scene3dGpuTarget.distance): the alpha above keeps eleven bits,
 * too few for the pass that finds creases to tell the slope of flat ground
 * from one pixel to the next. */
#define SCENE3D_DISTANCE_FORMAT SDL_GPU_TEXTUREFORMAT_R32_FLOAT

/* How many times over its own colour a glowing surface is drawn in a frame
 * that is finished afterwards. */
#define SCENE3D_GLOW_TIMES 2.8f
/* The level of the sea drawn behind the scene, outside the map: the ground
 * builder's sea level, less the skin's SeaDrop (Scene3dGpuFrame.seaDrop). */
#define SCENE3D_BACKDROP_SEA_LEVEL (-0.10f)

/* 200 pi seconds, about ten and a half minutes. The vertex shader's rates
 * (0.29, 0.47, 0.83, 1.47, 1.9, 2.3, 2.9, 3.1, 5 and 7 radians a second)
 * are all whole hundredths, so each makes a whole number of turns in it. A
 * rate added to scene3d.vert.hlsl must be a whole hundredth too. */
#define SCENE3D_SWAY_PERIOD 628.3185307179586

/* The most things that push small things on the ground aside a frame at
 * ultra quality is drawn with (scene3dEntitiesPushesIn). scene3d.vert.hlsl
 * has as many. */
#define SCENE3D_GPU_PUSHES 8

/* The vertex shader's cbuffer, byte for byte. */
typedef struct Scene3dVertexUniforms {
  float viewProj[16];
  float model[16];
  float anim[4];  /* the draw's own motion: SCENE3D_ANIM_* */
  float clock[4]; /* the time, how far the wind moves trees and ground
                     cover (1, or 0 with the wind turned off: see where it is
                     set), the water's own time (the fragment shader's
                     shadow[2], unwrapped), 1 to leave out the spare trees */
  float eye[4];   /* the eye, and the distance at which a whole tree has
                     shrunk away into what stands in for it; 0 for none */
  float more[4];  /* x: the distance at which the small things on the ground
                     have shrunk into it; 0 for none. y and w: below. z: 1
                     at ultra quality, where boats moored in the ground ride
                     the swell (scene3d_swell.h) */
  float track[2][4]; /* a textured track's, left then right: the shift of
                        its coordinates and how far they move per square
                        round the loop (Scene3dGpuDraw.track) */
  /* What pushes small things on the ground aside at ultra quality
   * (Scene3dPush), the nearest the eye: x, z and reach, and 1 for a tank or
   * -1 for an explosion, 0 for an empty slot; then for a tank the x and z
   * of the end of its trail, and how hard it pushes, not used. */
  float push[SCENE3D_GPU_PUSHES][4];
  float pushTail[SCENE3D_GPU_PUSHES][4];
  /* The bases' flags on their way down their poles or back up at ultra
   * quality, and those kept down for dead bases at high and ultra
   * (scene3dGpuSetFlagsDown): x and y the base's square, z how far its cloth
   * is lowered. more[1] says how many there are, in a draw of the ground,
   * and is 0 in any other. */
  float flags[SCENE3D_FLAGS_DOWN][4];
  /* The draw's own ride on the swell (Scene3dGpuDraw.swell): how far it is
   * lifted, its nose up and its right side down. And the picture's height
   * in pixels, which a seam's pipe is kept about a pixel wide by
   * (SCENE3D_MATERIAL_SEAM), 0 as the light sees the mesh. */
  float swell[4];
  /* Trees growing on squares that have just become forest
   * (scene3dEntitiesGrowingIn): x and y the square, z how far grown, w the
   * ground's height at its middle. more[3] says how many there are, in a
   * draw of the ground, and is 0 in any other. */
  float grow[SCENE3D_GROWING_MAX][4];
  /* Craters filling with water at ultra quality: x 1 in a draw of the
   * ground while any square is filling, 0 otherwise; y 1 in a draw of the
   * ground, whose vertices alone may carry the ground builder's mark
   * (Craters filling with water in scene3d_ground.h), 0 in any other; z the
   * entity builder's clock the flood map's times are on. And the flood
   * map's window (scene3dEntitiesFloodMapIn): x and y its north west
   * corner, z its side in points. */
  float floodInfo[4];
  float floodWindow[4];
  /* The draw's barrel raised (Scene3dGpuDraw.gun): how far, and the height
   * and z it turns about; 0 turns nothing. */
  float gun[4];
  /* The draw's turret turned (Scene3dGpuDraw.turret): how far, and the x
   * and z it turns about; 0 turns nothing. */
  float turret[4];
  /* The player's own tank, for the trees between it and the eye: its
   * middle, and SCENE3D_OCCLUDER_TANK_TINT; all 0 in a frame with no such
   * tank, and as the light sees the mesh. */
  float occluder[4];
} Scene3dVertexUniforms;

/* Rows of four that hold a number for each of painted ground's surfaces. */
#define SCENE3D_GPU_SURFACE_ROWS ((SCENE3D_SURFACE_COUNT + 3) / 4)

/* The most lights from blasts a frame is lit with
 * (SCENE3D_BLAST_LIGHTS_FULL): the brightest and nearest of what the entity
 * builder gives (scene3dEntitiesLightsIn). scene3d.frag.hlsl has as many. */
#define SCENE3D_GPU_BLASTS 8
typedef char scene3dGpuBlastsAreTheFullNumber[
    SCENE3D_GPU_BLASTS == SCENE3D_BLAST_LIGHTS_FULL ? 1 : -1];

/* The fragment shader's cbuffer, byte for byte. */
typedef struct Scene3dFragmentUniforms {
  float lightDir[4]; /* w: for a draw with small things on the ground, the
                        distance they end at; the fragment shader does not
                        read it */
  float lightColour[4];
  float ambient[4];
  float fogColour[4];
  float cameraPos[4]; /* the eye; how much brighter the haze is due north */
  float params[4]; /* fog start, fog end, alpha cutoff, haze */
  float shadow[4]; /* strength, one shadow map texel in uv, time, and 1 to
                      draw the squares' edges on the ground */
  float sky[4];    /* the sky overhead; how many times over a glow is drawn */
  float more[4];   /* shadow samples each side, haze lying low, 1 for a solid
                      draw whose alpha is its distance, 1 for a blended draw */
  float shadowViewProj[16];
  float lit[4];     /* 1 for a SCENE3D_DRAW_LIT draw, 1 to read each square's
                       own amount (ground from a tile sheet), how much of its
                       colour remembered ground loses, and either how much
                       brighter the front of light coming into sight makes
                       the ground or 2 to show the squares marked in the lit
                       map's blue */
  float litTint[4]; /* what multiplies remembered ground's colour, 0..1 */
  float fade[4];    /* how many of fadeAt; 0 to leave out a tree's cut
                       pixels, 1 to draw them alone and see-through, 2 to
                       leave out those more than a fifth thinned (the
                       shadow map), -1 to -6 the passes that write or read
                       the cut mask (scene3d.frag.hlsl); SCENE3D_THIN_KEEP,
                       or the line's colour in the cut mask;
                       SCENE3D_THIN_SOFT */
  float fadeAt[SCENE3D_CLEARINGS_MAX][4]; /* the middle of a tank or a
                                             builder, x, y, z, and its
                                             reach */
  float foam[4];    /* what multiplies white water's colour */
  /* For each of painted ground's surfaces (Scene3dGroundSurface), four to a
   * row: the layer of the ground's images it is drawn with, -1 for none,
   * and one over how many squares a copy of it covers. */
  float groundLayer[SCENE3D_GPU_SURFACE_ROWS][4];
  float groundScale[SCENE3D_GPU_SURFACE_ROWS][4];
  /* A model's maps at ultra quality (Scene3dGpuDraw.normalMap): 1 where the
   * draw has a normal map, 1 where it has a finish map, the normal map's
   * scale; and, for the whole frame, how far the sky's layout is turned
   * clockwise round (SkyBearing), in radians, so the haze and the water's
   * mirrored sky brighten the way the sky does. */
  float maps[4];
  /* Ultra quality's light: 1 to light surfaces as ultra does, 1 to draw
   * the miniature look's surfaces, palette and finish, how much less ground
   * out of sight is dimmed, how strong the wet band and the breathing foam
   * along a shore are (0 for neither); and the sky at the horizon, which
   * metal and paint reflect. */
  float rich[4];
  float horizon[4];
  /* The sea beyond the map as the sky colours it, which ultra quality's
   * water turns into far off; not used. */
  float farSea[4];
  /* The way to the sun as the sky draws it, which ultra quality's water
   * glints towards; 1 with a sky, 0 to glint towards the light instead. */
  float sunWay[4];
  /* The light from blasts, at high and ultra quality, and ultra quality's
   * soft lobes: how many of blastAt are lit with, 1 while soft lobes fade
   * where they meet the solid picture (its distances are then the seventh
   * texture), and one over the picture's width and height. */
  float blast[4];
  /* Each light from a blast: where it is and how far it reaches; its
   * colour times how bright it is, and not used. */
  float blastAt[SCENE3D_GPU_BLASTS][4];
  float blastColour[SCENE3D_GPU_BLASTS][4];
  /* The walls that stop each light from a blast (Scene3dBlastLight.walls),
   * SCENE3D_BLAST_WALLS to a light: west, north, east and south edges; and
   * how high each of a light's walls stands. blastColour's w is how many of
   * a light's walls are used. */
  float blastWall[SCENE3D_GPU_BLASTS * SCENE3D_BLAST_WALLS][4];
  float blastTop[SCENE3D_GPU_BLASTS][4];
  /* Craters filling with water at ultra quality, as the vertex uniforms'. */
  float floodInfo[4];
  float floodWindow[4];
  /* The squares the picture is kept to (SCENE3D_FRAME_WINDOW): west, north,
   * east and south edges, the east below the west for none. */
  float window[4];
  /* Under the deep sea: how fast what lies on its bed darkens per square
   * of depth (0 for not at all) and the sea's surface; how far a river's
   * bed lies under a river's surface, and that surface; and the colour the
   * deep sea's bed darkens to. */
  float deep[4];
  float abyss[4];
  /* A river's bed of dirt: what its dark and its fleck multiply the bed's
   * colour by, and 1 where there is one; how fast it darkens under a
   * river's surface. */
  float dirtDark[4];
  float dirtSpeck[4];
  /* How much of the water's ripples, glints and blotches show: 1 as built
   * in, 0 a plain flat surface; over a river's bed of dirt, how much light
   * foam lies along its banks, what its wet bank's colour is multiplied
   * by, and how many steps its bed goes down in. */
  float water[4];
  /* How much of the water's pale blotches show: 1 as built in, 0 none. */
  float waterMore[4];
  /* Under a river's bed of dirt: the bed's own colours, the river's and the
   * deep sea's, 0..1. */
  float dirtBed[4];
  float dirtSeaBed[4];
  /* x: the shadow map's side in pixels, which the sun's shadow test allows
   * half a pixel of for a surface the light meets at a slant. y: 1 has
   * Metal's shader for everything but water (SCENE3D_SPLIT_REST) keep
   * water's pixels, for the shadow map, which it draws alone; no other
   * shader reads it. */
  float shadowMapSize[4];
} Scene3dFragmentUniforms;

/* The fragment shader's second cbuffer, byte for byte: what stays the same
 * for a whole frame, pushed once into each command buffer that draws with
 * it. */
typedef struct Scene3dPaletteUniforms {
  /* The miniature look's palette: each colour 0..1 and its lightness; and
   * the colours times fixed numbers the shader takes (SCENE3D_PALS_*). */
  float palette[SCENE3D_PAL_SHADER_COLOURS][4];
  float paletteScaled[SCENE3D_PAL_SCALED][4];
  /* The palette's numbers, four to a row, then DustSpare less a tenth and
   * plus a tenth. */
  float paletteNumbers[(SCENE3D_PAL_NUMBERS + 2 + 3) / 4][4];
  /* The miniature look's material for each slot (SCENE3D_MATSLOT_*), four
   * to a row. */
  float materials[2][4];
} Scene3dPaletteUniforms;

/* scene3d.frag.hlsl keeps a light's wall tops in one row of four. */
typedef char scene3dGpuBlastWallsAreFour[SCENE3D_BLAST_WALLS == 4 ? 1 : -1];

/* The textures scene3d.frag.hlsl reads: the draw's own, the shadow map, the
 * lit map, the ground's images, a model's normal map and finish map, the
 * solid picture's distances, which soft lobes fade against at ultra quality,
 * or the cut mask in the passes that read it, and the flood map. */
#define SCENE3D_FRAG_SAMPLERS 8

/* scene3d.frag.hlsl has five rows of each. */
typedef char scene3dGpuSurfaceRowsAreFive[SCENE3D_GPU_SURFACE_ROWS == 5 ? 1
                                                                       : -1];

/* The arrays the shaders' cbuffers are written with: scene3d.vert.hlsl has
 * uPush[8], uPushTail[8], uFlag[24] and uGrow[8], and scene3d.frag.hlsl and
 * scene3d_contact.frag.hlsl have uFadeAt[16]. A change to any of these
 * numbers needs the shaders changed with it. */
typedef char scene3dGpuPushesAreEight[SCENE3D_GPU_PUSHES == 8 ? 1 : -1];
typedef char scene3dGpuFlagsDownAre24[SCENE3D_FLAGS_DOWN == 24 ? 1 : -1];
typedef char scene3dGpuGrowingAreEight[SCENE3D_GROWING_MAX == 8 ? 1 : -1];
typedef char scene3dGpuClearingsAre16[SCENE3D_CLEARINGS_MAX == 16 ? 1 : -1];

/* How much more a frame in the miniature look with the rich lighting is
 * exposed than the others. */
#define SCENE3D_ULTRA_EXPOSURE 1.15f

/* A colour with only `keep` of its strength of colour left, its brightness
 * kept. */
static void scene3dKeepColour(float rgb[3], float keep) {
  float grey = rgb[0] * 0.30f + rgb[1] * 0.59f + rgb[2] * 0.11f;
  for (int i = 0; i < 3; i++) {
    rgb[i] = grey + (rgb[i] - grey) * keep;
  }
}

/* The sky and the haze of a frame in the miniature look, or of one whose skin
 * asks for it, held to the palette (scene3d_palette.h): the sky overhead and
 * at the horizon, the haze and the clear colour keep the palette's SkyColour
 * of their colour, so that a strong blue does not stand apart from the earthy
 * ground under it. The sky overhead is worked out from the haze, as the
 * frame's uniforms would, where the frame does not give it. */
static void scene3dUltraSky(Scene3dGpuFrame *frame,
                            const Scene3dPalette *palette) {
  const float keep = (float)palette->number[SCENE3D_PALN_SKY_COLOUR];
  if (!(frame->flags & SCENE3D_FRAME_SKY_TOP)) {
    frame->skyTop[0] = frame->fogColour[0] * 0.42f + 0.02f;
    frame->skyTop[1] = frame->fogColour[1] * 0.62f + 0.06f;
    frame->skyTop[2] = frame->fogColour[2] * 0.95f + 0.16f;
    frame->flags |= SCENE3D_FRAME_SKY_TOP;
  }
  scene3dKeepColour(frame->skyTop, keep);
  if (frame->flags & SCENE3D_FRAME_SKY_HORIZON) {
    scene3dKeepColour(frame->skyHorizon, keep);
  }
  scene3dKeepColour(frame->fogColour, keep);
  scene3dKeepColour(frame->clearColour, keep);
}

/* The miniature look's colours for the shaders, 0..1: the frame's palette,
 * or the built-in for none. Each colour's lightness (lumaOf in
 * scene3d.frag.hlsl) goes in its w, and each product the shader takes
 * (PALS) is worked out here: the lightness in single precision a part at a
 * time and the products in double precision, as a shader compiler works out
 * fixed numbers. */
static void scene3dFillPalette(Scene3dPaletteUniforms *fu,
                               const Scene3dPalette *palette) {
  float (*out)[4] = fu->palette;
  float (*scaled)[4] = fu->paletteScaled;
  for (int i = 0; i < SCENE3D_PAL_SHADER_COLOURS; i++) {
    for (int c = 0; c < 3; c++) {
      out[i][c] = (float)palette->colour[i][c] / 255.0f;
    }
    volatile float light = out[i][0] * 0.30f;
    light = light + out[i][1] * 0.59f;
    light = light + out[i][2] * 0.11f;
    out[i][3] = light;
  }
  int at = 0;
#define PALETTE_SCALED(name, key, k)                                        \
  for (int c = 0; c < 3; c++) {                                             \
    scaled[at][c] =                                                         \
        (float)((double)palette->colour[SCENE3D_PALI_##key][c] / 255.0 * k); \
  }                                                                         \
  scaled[at][3] = 0.0f;                                                     \
  at++;
  SCENE3D_PALETTE_SCALED_LIST(PALETTE_SCALED)
#undef PALETTE_SCALED
  SDL_assert(at == SCENE3D_PAL_SCALED);
  /* The numbers, four to a row, and DustSpare's edges after them. */
  float *numbers = &fu->paletteNumbers[0][0];
  for (int i = 0; i < SCENE3D_PAL_NUMBERS; i++) {
    numbers[i] = (float)palette->number[i];
  }
  double spare = palette->number[SCENE3D_PALN_DUST_SPARE];
  numbers[SCENE3D_PAL_NUMBERS] = (float)(spare - 0.10);
  numbers[SCENE3D_PAL_NUMBERS + 1] = (float)(spare + 0.10);
}

/* The sea beyond the map in the miniature look where no skin gives it, before
 * the light: the palette's (scene3d_palette.h). */
static void scene3dUltraFarSea(float out[3], const Scene3dPalette *palette) {
  for (int i = 0; i < 3; i++) {
    out[i] = (float)palette->colour[SCENE3D_PALI_SEA_FAR][i] / 255.0f;
  }
}

/* The cbuffers of the sky, glow, contact and final shaders, byte for byte. */
typedef struct Scene3dSkyUniforms {
  float invViewProj[16];
  float cameraPos[4];     /* xyz; how much brighter the sky is due north */
  /* The marks in the sky, north then south. */
  float markWay[2][4];    /* unit, towards it; the tangent of half its width */
  float markRight[2][4];  /* unit, across it; how strong its glow is */
  float markUp[2][4];     /* unit, up it; 0 a sun, 1 a moon, 2 its image */
  float markColour[2][4]; /* rgb; how bright its disc is */
  float horizon[4];   /* rgb; how strongly clouds are drawn, 0..1 */
  float zenith[4];    /* rgb; the time */
  float sea[4];       /* rgb; its level */
  float write[4];     /* x: the alpha to write; y: the bank of cloud; z: the
                         south-cloud layout, 0..1 */
  float cloud[4];     /* rgb: the clouds' colour; how far they gather in the
                         east */
  float ultra[4];     /* 1 for the fuller sky of ultra quality; the
                         palette's WaterSkyColour, WaterSky and WaterGlint */
  float turn[4];      /* the cosine and sine of how far the sky's layout is
                         turned clockwise round (SkyBearing); where the
                         haze begins and where it is whole, for the sea
                         below the horizon (HorizonSea), or 0, 0 */
} Scene3dSkyUniforms;

typedef struct Scene3dBloomUniforms {
  float params[4]; /* a source pixel in uv (2), which step, where glow starts */
  float step[4];   /* the smear's step in uv (2) */
  float ultra[4];  /* 1 to take the bright part as ultra quality does; where
                      the sun is, in uv (2); how strong its shafts are */
  float sun[4];    /* the sun's colour (3); width over height */
} Scene3dBloomUniforms;

typedef struct Scene3dContactUniforms {
  float reach[4]; /* a sample's distance in uv at one unit (2), least, most */
  float depth[4]; /* full crease, ignore beyond, leave alone beyond, strength */
  float invViewProj[16];
  float eye[4];   /* the eye */
  float look[4];  /* the way the eye looks, unit */
  float fade[4];  /* the fragment shader's: how many of fadeAt; not used;
                     not used; SCENE3D_THIN_SOFT */
  float fadeAt[SCENE3D_CLEARINGS_MAX][4]; /* as the fragment shader's */
  float ultra[4]; /* 1 to shade corners as ultra quality does; how far round
                     a pixel it looks, in squares; strength; 1 when the image
                     read is the image of distances, 0 the bright image */
  float size[4];  /* the image read in pixels (2); the reach in v of one
                     square one unit from the eye; not used */
} Scene3dContactUniforms;

typedef struct Scene3dFinalUniforms {
  float picture[4]; /* width over height, glow added, fold start, exposure */
  float blur[4];    /* widest radius, half the sharp band, sharp place (2) */
  float sharp[4];   /* the sharp place's radius; one over the width of a
                       cloud, in squares; 1 when the clouds are overhead */
  float cloudEye[4];  /* the eye; the height of the clouds' sheet */
  float cloudLook[4]; /* the way the eye looks, unit; how thick the clouds
                         are, 0 for none */
  float cloudSun[4];  /* towards the sun, unit; the time */
  float invViewProj[16];
  float cloudColour[4]; /* rgb: what multiplies the clouds' colour; how far
                           the clouds overhead gather in the east */
  float markClear[2][4]; /* towards each mark in the sky, unit; the cosine of
                            how far round it clouds overhead are kept off */
  float tone[4];         /* 1 to fold brightness over white back as ultra
                            quality does; the palette's GradeColour; the
                            rest not used */
  /* Ultra quality's finish. */
  float air[4];      /* the sky's colour at the horizon; 1 to finish as ultra
                        quality does */
  float airHigh[4];  /* the sky's colour overhead; where the haze begins */
  float sunLight[4]; /* the sun's colour, 1 at its strongest; where the haze
                        is whole */
  float sunWay[4];   /* towards the sun's disc, unit; how strongly the air
                        glows towards it */
  float texel[4];    /* a pixel of the corners' image in uv (2), and of the
                        wider glow's (2) */
  float grade[4];    /* how much wider glow; how much the picture's corners
                        darken; 1 grades the colour as the miniature look
                        does; the height mist lies on */
  /* The blur of ground out of sight, the line round what is in sight and
   * the focus blurs by distance (scene3dFinishBlurs), all 0 for none. */
  float focus[4];     /* the focus blur by distance, 0 for none; how much of
                         it is taken; the half width of what it keeps sharp,
                         in squares; how fast it grows past that */
  float focusAt[4];   /* the place followed; its distance along the way the
                         eye looks */
  float focusWay[4];  /* the way up the picture along the ground, unit (x,
                         z); how far round the place followed the focus blur
                         keeps sharp, in squares; the picture's height in
                         pixels */
  float sight[4];     /* 1 blurs ground out of sight; that blur's standard
                         deviation and the focus blur's, as parts of the
                         picture's height; 1 draws the line */
  float softStep[4];  /* one pixel of the scene in uv (2) while this draws the
                         first step of a blur, 0 otherwise; 1 for the blur of
                         ground out of sight, 2 for the focus blur; not used */
  /* The squares the picture is kept to (SCENE3D_FRAME_WINDOW), as the
   * fragment uniforms' window, and the colour everywhere else. */
  float window[4];
  float windowColour[4];
} Scene3dFinalUniforms;

/* scene3d_half.frag.hlsl's. */
typedef struct Scene3dHalfUniforms {
  float size[4]; /* the picture's width and height in pixels, and the
                    half-size images' */
  float how[4];  /* nothing; the two numbers a distance is turned into a depth
                    with; which of scene3dHalfLay's two draws it is */
} Scene3dHalfUniforms;

/* The shadow map is square, one for each of the frame's shadow levels: low,
 * medium, high. Its side is scene3dDetailShadowSide's. */
#define SCENE3D_SHADOW_SIZES 3

struct Scene3dGpu {
  SDL_GPUDevice           *device;
  /* The device's shaders' pipelines, samplers, white texture and formats
   * below are this one's (an entry of gShared): every drawer on the device
   * for the same sample count reads the same ones, and none owns them. NULL
   * in the one that does, which is that entry's own. */
  struct Scene3dSharedEntry *shared;
  /* [0] draws straight into the picture, [1] into the bright image a
   * finished frame starts as, and [2] into that and the image of distances
   * as well, at ultra quality (NULL where that image cannot be drawn into
   * with this many samples). */
  SDL_GPUGraphicsPipeline *pipelines[3][SCENE3D_PIPELINE_COUNT];
  /* How many fragment shaders the scene's own is built as: 1, or
   * SCENE3D_SPLITS on Metal, where `pipelines` are those of the first
   * (everything but water and white water) and splitPipelines those of the
   * rest (water, then white water), set for set. Depth alone, the cut mask
   * and the shadow map are drawn with the first's alone: the first two leave
   * water out before the shader comes to its materials, and for the shadow
   * map the shader is told to keep it (shadowMapSize[1]). */
  int                      splits;
  SDL_GPUGraphicsPipeline *splitPipelines[SCENE3D_SPLITS - 1][3]
                                         [SCENE3D_PIPELINE_COUNT];
  SDL_GPUGraphicsPipeline *skyPipelines[3];
  /* What finishes a frame. NULL on a device that cannot draw into the
   * bright format with this many samples; frames then go straight into the
   * picture. */
  SDL_GPUGraphicsPipeline *bloomPipeline;
  SDL_GPUGraphicsPipeline *finalPipeline;
  /* The last pass's shader drawing into the bright format: the first step
   * of the blur of ground out of sight and of the focus blurs by distance
   * (scene3dSoftBlur). NULL without it. */
  SDL_GPUGraphicsPipeline *softPipeline;
  SDL_GPUGraphicsPipeline *contactPipeline;
  /* Depth alone, one-sided and two-sided, for each of the three sets above:
   * what finds the nearest of the thinned trees. NULL where they could not
   * be made; trees are then never thinned. */
  SDL_GPUGraphicsPipeline *thinPipelines[3][2];
  /* Into the cut mask: [0] a silhouette, [1] a cut tree's pixels; each
   * one-sided and two-sided. And the line round a silhouette, for each of
   * the three sets. NULL where they could not be made: the trees are then
   * see-through all the way round a tank, with no line. */
  SDL_GPUGraphicsPipeline *cutPipelines[2][2];
  SDL_GPUGraphicsPipeline *outlinePipelines[3];
  /* For each of the three sets, the outline's shader setting the depth to
   * the farthest wherever a wall hides a silhouette, and no colour
   * (scene3dWallsSeeThrough). NULL where it could not be made: a tank behind
   * a wall then has its line and no more. */
  SDL_GPUGraphicsPipeline *punchPipelines[3];
  /* The half-size image of smoke and fire (scene3dHalfSmoke): the solid
   * picture's distances brought down to its size; a soft lobe into it,
   * one-sided and two-sided; and laying it over the picture, for the last
   * two of the three sets. All NULL with halfOn false,
   * where smoke and fire are drawn at the picture's size, among the rest. */
  bool                     halfOn;
  SDL_GPUGraphicsPipeline *halfDistancePipeline;
  SDL_GPUGraphicsPipeline *halfLobePipelines[2];
  SDL_GPUGraphicsPipeline *halfLayPipelines[3];
  SDL_GPUSampler          *samplerNearest;
  SDL_GPUSampler          *samplerLinear;
  SDL_GPUSampler          *samplerAtlas; /* nearest, blending between sizes */
  SDL_GPUSampler          *samplerModel; /* linear, blending between sizes,
                                            repeating */
  SDL_GPUTexture          *white; /* bound where a draw has no texture */
  /* How lit each square is drawn, for SCENE3D_DRAW_LIT draws: one texel to a
   * square, smoothed between them. NULL until scene3dGpuSetLitMap; white
   * stands in for it, which is every square in sight. */
  Scene3dGpuTexture       *litMap;
  bool                     litSquares;
  /* A skin's images for painted ground, one layer each, with what each
   * surface is drawn with: scene3dGpuSetGroundImages and
   * scene3dGpuSetGroundRepeats. groundNone, one white layer, is bound where
   * there are none. */
  SDL_GPUTexture          *groundImages;
  SDL_GPUTexture          *groundNone;
  /* A skin's images for the marks in the sky, north and south; NULL for the
   * built-in sun and moon (scene3dGpuSetSkyImage). */
  Scene3dGpuTexture       *skyImages[2];
  float                    groundLayer[SCENE3D_GPU_SURFACE_ROWS][4];
  float                    groundScale[SCENE3D_GPU_SURFACE_ROWS][4];
  /* Shadows. All NULL on a device with no depth format that can be both
   * drawn to and sampled; frames then draw without them. */
  SDL_GPUGraphicsPipeline *shadowPipeline;
  SDL_GPUTexture          *shadowMaps[SCENE3D_SHADOW_SIZES]; /* made when a
                                                frame first asks for one */
  Uint32                   shadowSides[SCENE3D_SHADOW_SIZES]; /* each one's */
  Uint32                   shadowSideMost; /* scene3dGpuSetShadowSideMost */
  SDL_GPUTexture          *shadowMap; /* the one this frame uses */
  Uint32                   shadowSize;
  SDL_GPUTextureFormat     shadowFormat;
  SDL_GPUTextureFormat     depthFormat;
  SDL_GPUSampleCount       sampleCount;
  /* Frames the GPU would not take, which once enough of them run says the
   * device is lost (scene3dGpuLost). */
  Scene3dLossCount         loss;

  /* The frame in progress, between FrameBegin and FrameEnd. */
  SDL_GPUCommandBuffer   *cmd;
  SDL_GPURenderPass      *pass;
  Scene3dVertexUniforms   vertexUniforms;
  Scene3dFragmentUniforms fragmentUniforms;
  int                     boundPipeline;
  Scene3dGpuTarget       *target;
  uint32_t                forcedQuality; /* from the environment; 0 for none */
  Scene3dDetail           detail;        /* what this frame is drawn with:
                                            the frame's own values, or its
                                            quality's (scene3d_detail.h) */
  bool                    miniature;     /* this frame is drawn in the
                                            miniature look
                                            (SCENE3D_STYLE_MINIATURE) */
  bool                    finish;  /* this frame is drawn bright and finished
                                      when it ends */
  /* Which of the sets of pipelines above this frame draws with: 2 when it
   * also draws the distances into the target's `distance` image. */
  int                     drawSet;
  /* With the full effects in a frame that is finished: the solid picture is
   * drawn in a pass of its own, its distances are kept in the target's
   * `solid` image, and what is see-through is drawn over it in a second
   * pass that reads them, so soft lobes fade where they meet it. softOn
   * says so while the second pass is drawn. */
  bool                    softPass;
  bool                    softOn;
  /* This frame has smoke or fire for the half-size image; it is being drawn
   * into; and the part of the picture it may cover, as cutRect. */
  bool                    halfMade;
  bool                    halving;
  float                   halfRect[4];
  Scene3dHalfThing       *halfThings; /* the kept draws as the sort left them,
                                         with room for halfThingCap */
  Scene3dHalfVeil        *halfVeils;  /* room for as many */
  int                     halfThingCount;
  int                     halfThingCap;
  bool                    skyOn;
  bool                    glowOn;
  int                     glowRounds;
  bool                    contactOn;
  /* The standard deviations of this frame's blur of ground out of sight and
   * focus blur by distance, in pixels of the picture, 0 for none. */
  float                   sightSigma;
  float                   focusSigma;
  Scene3dContactUniforms  contactUniforms;
  Scene3dBloomUniforms    brightUniforms; /* with high bloom, the shafts of
                                             light that taking the bright
                                             part adds */
  Scene3dSkyUniforms      skyUniforms;
  Scene3dFinalUniforms    finalUniforms;
  /* The same frame as the light sees it, recorded beside the frame itself
   * and handed to the GPU first. NULL in a frame with no shadows. */
  SDL_GPUCommandBuffer   *shadowCmd;
  SDL_GPURenderPass      *shadowPass;
  Scene3dVertexUniforms   shadowVertexUniforms;
  Scene3dFragmentUniforms shadowFragmentUniforms;
  /* How many of the bases' flags this frame lowers, in both sets of vertex
   * uniforms' flags: scene3dGpuSetFlagsDown. */
  int                     flagsDown;
  /* How many of the vertex uniforms' grow are in use: the entity builder's
   * (scene3dEntitiesGrowingIn), read as the frame begins. */
  int                     growing;
  /* How many squares are filling: the entity builder's
   * (scene3dEntitiesFloodMapIn), read as the frame begins. */
  int                     flooding;
  /* The flood map the shaders read their times from: its texels as last
   * laid out, the texture they are in (made the first time a square
   * fills), and what they were laid out from. */
  float                 (*floodTexels)[4];
  SDL_GPUTexture         *floodMap;
  int                     floodX, floodY;
  uint32_t                floodRevision;
  float                   floodClock;
  /* What is blended once the solid picture is done: the see-through part of
   * each mesh drawn this frame and every draw that asked for blending. */
  struct Scene3dKept     *kept;
  int                     keptCount;
  int                     keptCap;
  /* The draws the kept ones are put together into as the frame ends, in the
   * order they are drawn (scene3dGroupKept). */
  struct Scene3dKeptGroup *groups;
  int                     groupCap;
  /* What of the solid picture had trees in it near a tank or a builder: the
   * same ranges are drawn again at the end, the thinned trees alone. */
  struct Scene3dKept     *thinned;
  int                     thinnedCount;
  int                     thinnedCap;
  bool                    thinning;  /* the draw in hand goes in that list */
  bool                    thinDepth; /* drawing depth alone for that list */
  /* The tanks and builders the trees are cut away for (Scene3dGpuDraw.cut),
   * drawn again into the cut mask at the end. */
  struct Scene3dKept     *cuts;
  int                     cutCount;
  int                     cutCap;
  bool                    cutting;  /* the draw in hand goes in that list */
  /* The ground near a tank or a builder the trees are cut away for, drawn
   * again into the cut mask at the end, where its walls hide one. */
  struct Scene3dKept     *walled;
  int                     walledCount;
  int                     walledCap;
  bool                    walling;  /* the draw in hand goes in that list */
  int                     masking;  /* drawing into the cut mask: 1 a
                                       silhouette, 2 a cut tree or a wall */
  bool                    cutBound; /* the cut mask is bound in uSolid's
                                       place */
  bool                    cutMade;  /* this frame has a cut mask */
  /* The part of the picture the tanks and builders in `cuts` may cover, in
   * pixels from its top left: the least x and y and one past the most.
   * Empty while x0 >= x1. */
  float                   cutRect[4];
  float                   cameraPos[3];
  float                   planes[6][4]; /* the picture's six sides, each with
                                           its inside where the value is
                                           positive */
  float                   shadowRadius; /* what the shadow map covers */
  Scene3dGpuStats         stats; /* the frame in progress, then the last one */
  /* Scene3dGpuStats' counts since the drawer was made. */
  uint32_t                buffersMade, transfersMade, texturesMade;
  uint32_t                uploadSubmits;
  float                   detailDistance; /* detail is drawn nearer than
                                             this, shrinking over the last
                                             part of the way */
  bool                    fewerTrees;     /* leave out the spare part of what
                                             stands in for detail */
  bool                    windOff;        /* trees and ground cover stand
                                             still (scene3dGpuSetWind) */
  float                   tuftDistance;   /* the small things on the ground
                                             are drawn nearer than this; 0
                                             for not at all */
  /* The marks on the ground, which the entity builder keeps as a mesh. */
  bool                    marksOff;
  bool                    marksThisFrame;
  struct Scene3dGpuMesh  *marksMesh;
  uint32_t                marksRevision;
  /* The vertices and indices its buffers were last made for
   * (scene3dEntitiesMarksMostIn). */
  uint32_t                marksMostVerts, marksMostIndices;
  /* Small see-through things, smoke and fire and flying bits, are not
   * drawn one by one: when the frame ends their triangles are put where
   * each draw places them, from the furthest to the nearest for each
   * texture they are drawn with, and drawn from one buffer, a draw for each
   * texture and little more (scene3dGroupKept). */
  Scene3dVertex          *batchVerts;
  Uint32                  batchCount, batchCap;
  SDL_GPUBuffer          *batchBuffer;
  Uint32                  batchBytes;
  /* What the batch is uploaded through, kept at the most it has needed, so
   * that a busy frame makes none of its own (scene3dUploadBatch). */
  SDL_GPUTransferBuffer  *batchTransfer;
  Uint32                  batchTransferBytes;
  /* What models and textures made while a frame is drawn record their
   * uploads into, one command buffer for all of them, handed to the GPU
   * before the frame's own. NULL until one is wanted. */
  SDL_GPUCommandBuffer   *uploadCmd;
  /* What every small upload goes through, SCENE3D_TRANSFER_KEEP bytes, and
   * where in it the next one goes (scene3dStagePlace). */
  SDL_GPUTransferBuffer  *transfer;
  Scene3dStage            stage;
#if defined(WINBOLO_DEBUG_SWITCHES)
  /* For the log as the drawer goes: how often the kept transfer buffer was
   * given fresh storage, and how many small uploads went through one of
   * their own because the frame's had already had fresh storage. */
  uint32_t                stageCycles, stageOwn;
#endif
  /* What uploads made as a frame ends are recorded into: handed to the GPU
   * before the frame itself. The shadow map's command buffer when the frame
   * has one, since that goes first anyway. NULL until one is wanted. */
  SDL_GPUCommandBuffer   *lateCmd;
  /* The entity state asked for marks, clearings and whether it was built,
   * and told the quality. NULL is the one the process keeps. */
  Scene3dEntityState     *entities;
  Scene3dPalette          paletteBuiltIn; /* scene3d_palette.h's */
  const Scene3dPalette   *palette;       /* this frame's palette: its own,
                                            or paletteBuiltIn */
  Scene3dPaletteUniforms  paletteUniforms; /* the fragment shader's second
                                              cbuffer for this frame */
  bool                    palettePushed;  /* into the frame's command
                                             buffer */
  bool                    palettePushedShadow; /* into the shadow map's */
  /* The kind of video memory the meshes and textures made now are counted
   * as (scene3d_vram.h); a mesh keeps the kind it was made with. */
  Scene3dVramKind         vramKind;
};

/* One blended draw waiting for the frame's end. */
typedef struct Scene3dKept {
  Scene3dGpuDraw draw;
  Uint32         first, count; /* the indices of the mesh to draw; for a run
                                  of batched ones, the vertices of the batch */
  float          rank;         /* bigger is drawn sooner */
  float          anim[SCENE3D_ANIM_COUNT];
  bool           batch;        /* its triangles go into the frame's batch */
  const Scene3dMesh *wakes;    /* or, in place of a mesh of its own, these
                                  white water triangles in world space go
                                  into the batch */
  /* Where it shows in the picture: the way from the eye to the middle of
   * the ball round it, and the sine and cosine of the angle out from that
   * which the ball reaches; or anywhere, for one round the eye or of no
   * known size. */
  float          way[3];
  float          sinReach, cosReach;
  bool           anywhere;
  int            group;        /* the draw it is put into as the frame ends */
  int            nextInGroup;  /* the next kept one in that draw, or -1 */
  int            veiled;       /* its place in gpu->halfThings where smoke may
                                  hide its pieces as they go in the batch,
                                  or -1 */
  int            stage;        /* SCENE3D_HALF_*: before, in or after the
                                  half-size image of smoke; before it all,
                                  in the one order, where there is none */
} Scene3dKept;

/* Kept draws put together as the frame ends: one draw of the batch, or one
 * kept draw by itself. */
typedef struct Scene3dKeptGroup {
  int                      first, last; /* its kept draws, by nextInGroup */
  bool                     batch;       /* drawn from the batch */
  const Scene3dGpuTexture *texture;     /* what a batch draw is drawn with */
  bool                     textured;    /* a kept draw in it reads texture:
                                           no other may join it */
  uint32_t                 sides;       /* SCENE3D_DRAW_TWO_SIDED or 0 */
  int                      stage;       /* its kept draws' */
} Scene3dKeptGroup;

/* A mesh's detail is kept in a grid this many cells across and down. */
#define SCENE3D_DETAIL_ACROSS 4
#define SCENE3D_DETAIL_CELLS  (SCENE3D_DETAIL_ACROSS * SCENE3D_DETAIL_ACROSS)
/* Two grids' worth of parts: the small things on the ground, which show only
 * from very close, and then the leaves. */
#define SCENE3D_DETAIL_PARTS  (2 * SCENE3D_DETAIL_CELLS)

struct Scene3dGpuMesh {
  SDL_GPUBuffer *vertexBuffer;
  SDL_GPUBuffer *indexBuffer;
  Uint32         vertexBytes; /* buffer sizes, not what is in use */
  Uint32         indexBytes;
  Uint32         indexCount;
  /* The indices in the order they are kept: what is drawn only from close
   * by, the solid ground too level to cast a shadow, everything else solid,
   * what stands in for the first from far off and casts its shadow, and
   * last the see-through triangles. */
  Uint32         detailCount;
  Uint32         levelCount;
  Uint32         casterCount;
  Uint32         simpleCount; /* all of what stands in */
  Uint32         simpleSpare; /* the last part of it: what a frame that draws
                                 fewer trees leaves out */
  Uint32         solidCount;  /* the four together: where the blended start */
  /* The detail is kept in SCENE3D_DETAIL_PARTS parts, for the small things on
   * the ground and then for the leaves one for each cell of a grid over the
   * mesh from above, so that a frame draws only the parts close to the eye:
   * where each part ends, and a ball round it. */
  Uint32         detailEnd[SCENE3D_DETAIL_PARTS];
  float          detailCentre[SCENE3D_DETAIL_PARTS][3];
  float          detailRadius[SCENE3D_DETAIL_PARTS];
  float          centre[3];   /* a ball round every vertex, in the mesh's */
  float          radius;      /* own space, for leaving out what cannot show */
  bool           trees;       /* it has leaves or a forest's middle */
  /* The see-through triangles again, three vertices each, kept on this side
   * when there are few of them and none moves by itself: what the frame's
   * batch is made from. NULL otherwise. */
  Scene3dVertex *soft;
  Uint32         softCount;
  bool           softUv;      /* some of them have texture coordinates */
  /* How thick the thickest of them is, 0..1, where every one is part of a
   * soft lobe of smoke or fire; 0 otherwise. */
  float          lobes;
  Scene3dVramKind vramKind;   /* what its buffers are counted as */
};

/* The most see-through triangles a mesh may have and still be batched; at
 * ultra quality more, so that a blast's many soft lobes go into the batch
 * as well. */
#define SCENE3D_BATCH_TRIANGLES 160u
#define SCENE3D_BATCH_TRIANGLES_ULTRA 640u

struct Scene3dGpuTexture {
  SDL_GPUTexture *texture;
  SDL_GPUSampler *sampler; /* one of the drawer's; not owned */
};

struct Scene3dGpuTarget {
  SDL_GPUTexture *colour;     /* single sample; what readers take */
  /* What a frame drawn straight into the picture draws into before it is
   * resolved into `colour`: NULL without multisampling, and while the
   * target's frames are finished (scene3dTargetKeepDrawn). */
  SDL_GPUTexture *msaaColour;
  SDL_GPUTexture *depth;
  /* The bright image a finished frame is drawn into, and two quarter-size
   * images for its glow. Made the first time a frame is finished, and let
   * go of once its frames are not (scene3dTargetKeepDrawn); all NULL where
   * frames are not finished or the images could not be made. */
  SDL_GPUTexture *bright;     /* single sample */
  SDL_GPUTexture *msaaBright; /* NULL without multisampling */
  SDL_GPUTexture *glow[2];
  int             glowWidth;
  int             glowHeight;
  /* Two half-size images for the creases found in the bright image's
   * distances. Present whenever `bright` is. */
  SDL_GPUTexture *open[2];
  int             openWidth;
  int             openHeight;
  /* Two eighth-size images for the wider glow of ultra quality. Present
   * whenever `bright` is. */
  SDL_GPUTexture *wide[2];
  int             wideWidth;
  int             wideHeight;
  /* The bright images could not be made: its frames are drawn straight
   * into the picture until they stop asking to be finished. */
  bool            finishFailed;
  int             width;
  int             height;
  /* At ultra quality: the solid picture's distances, read while what is
   * see-through is drawn over it (Scene3dGpu.softPass). Made the first time
   * a frame wants it. */
  SDL_GPUTexture *solid;
  /* At ultra quality: each pixel's distance as a full float, the alpha of
   * the bright image again (SCENE3D_DISTANCE_FORMAT), for the pass that
   * finds creases. Made the first time a frame wants it; msaaDistance is
   * NULL without multisampling. */
  SDL_GPUTexture *distance;
  SDL_GPUTexture *msaaDistance;
  /* Two half-size images each for the blur of ground out of sight and the
   * focus blur by distance ([0] holds the result), made the first time a
   * frame wants them. */
  SDL_GPUTexture *sightSoft[2];
  SDL_GPUTexture *focusSoft[2];
  /* The cut mask (SCENE3D_CUT_FORMAT) and the depth it is drawn with,
   * single sample, made the first frame a tank or a builder is in view: the
   * ground he stands on is always near enough to him to be drawn into it. */
  SDL_GPUTexture *cutMask;
  SDL_GPUTexture *cutDepth;
  /* The half-size image of smoke and fire: the solid picture's distances,
   * the smoke, and how far off it is. Made the first frame that has any. */
  SDL_GPUTexture *halfDistance;
  SDL_GPUTexture *halfSmoke;
  SDL_GPUTexture *halfAway;
  /* Which of those its frames' detail values last needed
   * (scene3dDetailTargetNeeds): the rest is let go of when that changes. */
  uint32_t        needs;
};

static int scene3dSampleCountNumber(SDL_GPUSampleCount count) {
  switch (count) {
    case SDL_GPU_SAMPLECOUNT_2: return 2;
    case SDL_GPU_SAMPLECOUNT_4: return 4;
    case SDL_GPU_SAMPLECOUNT_8: return 8;
    default:                    return 1;
  }
}

/* The most the drawer's kept transfer buffer holds. Mapping it with cycling
 * while an earlier copy is still waiting makes the GPU driver another buffer
 * of its whole size, and on Direct3D 12 every one of those is kept until the
 * transfer buffer is released: a kept buffer big enough for a tile sheet,
 * cycled once for each ground chunk of a big map in one frame, would take
 * ten gigabytes. So it stays small, and anything bigger goes through a
 * transfer buffer of its own that is released as soon as its copy is
 * recorded. */
#define SCENE3D_TRANSFER_KEEP (512u * 1024u)
/* The most pixels a side an image handed to the drawer may have: four times
 * a 4096 image's bytes, still well inside a 32-bit count. */
#define SCENE3D_IMAGE_SIDE_MOST 8192
/* The least the batch's buffer is made at: a busy fight at ultra quality. */
#define SCENE3D_BATCH_BYTES_LEAST (2u * 1024u * 1024u)

/* Copies bytes into a GPU buffer or texture. Small uploads, which is what a
 * frame makes many of, go one after another into the drawer's one kept
 * transfer buffer: making one for each costs a third of a millisecond a frame
 * on Direct3D 12. It is given fresh storage (mapped with cycling) only when
 * the next upload does not fit, and at most once for the frame's command
 * buffer; past that, and for a big upload (a ground chunk or a texture, made
 * once), the upload has a transfer buffer of its own (SCENE3D_TRANSFER_KEEP,
 * scene3dStagePlace). The copy is recorded into `into`, which is the frame's
 * upload command buffer (scene3dUploadInto) and is handed to the GPU before
 * anything that reads the result, or with NULL into a command buffer of its
 * own that is handed over here. Exactly one of buffer and texture is set;
 * cycleTexture gives the texture fresh storage when a frame already handed
 * over still reads the old one. */
static bool scene3dUploadCycling(Scene3dGpu *gpu, const void *bytes,
                                 Uint32 size, SDL_GPUBuffer *buffer,
                                 SDL_GPUTexture *texture, Uint32 width,
                                 Uint32 height, Uint32 mipLevel,
                                 SDL_GPUCommandBuffer *into,
                                 bool cycleTexture) {
  if (gpu->transfer == NULL && size <= SCENE3D_TRANSFER_KEEP) {
    SDL_GPUTransferBufferCreateInfo tbInfo;
    SDL_zero(tbInfo);
    tbInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbInfo.size = SCENE3D_TRANSFER_KEEP;
    gpu->transfer = scene3dVramCreateTransfer(gpu->device, &tbInfo);
    if (gpu->transfer == NULL) {
      SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: transfer buffer: %s",
                   SDL_GetError());
      return false;
    }
    gpu->transfersMade++;
    SDL_zero(gpu->stage);
  }
  Uint32 offset = 0;
  Scene3dStageWay way = scene3dStagePlace(&gpu->stage, SCENE3D_TRANSFER_KEEP,
                                          size, into != NULL, &offset);
  const bool ownTransfer = way == SCENE3D_STAGE_OWN;
  SDL_GPUTransferBuffer *transfer = gpu->transfer;
  if (ownTransfer) {
    SDL_GPUTransferBufferCreateInfo tbInfo;
    SDL_zero(tbInfo);
    tbInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbInfo.size = size;
    transfer = scene3dVramCreateTransfer(gpu->device, &tbInfo);
    if (transfer == NULL) {
      SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: transfer buffer: %s",
                   SDL_GetError());
      return false;
    }
    gpu->transfersMade++;
#if defined(WINBOLO_DEBUG_SWITCHES)
    if (size <= SCENE3D_TRANSFER_KEEP) gpu->stageOwn++;
#endif
  }
#if defined(WINBOLO_DEBUG_SWITCHES)
  if (way == SCENE3D_STAGE_CYCLE) gpu->stageCycles++;
#endif
  /* Packed, the storage in use is mapped as it is: what earlier copies still
   * waiting read lies before offset, and nothing there is written. */
  Uint8 *mapped = SDL_MapGPUTransferBuffer(gpu->device, transfer,
                                           way == SCENE3D_STAGE_CYCLE);
  if (mapped == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: map transfer buffer: %s",
                 SDL_GetError());
    if (ownTransfer) {
      scene3dVramReleaseTransfer(gpu->device, transfer);
    } else {
      /* The room was taken and nothing written, and fresh storage asked
       * for may not have been had: the next upload asks for it again. */
      gpu->stage.used = SCENE3D_TRANSFER_KEEP;
    }
    return false;
  }
  SDL_memcpy(mapped + offset, bytes, size);
  SDL_UnmapGPUTransferBuffer(gpu->device, transfer);

  bool ok = false;
  SDL_GPUCommandBuffer *cmd =
      into != NULL ? into : SDL_AcquireGPUCommandBuffer(gpu->device);
  if (cmd != NULL) {
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    if (buffer != NULL) {
      SDL_GPUTransferBufferLocation src;
      SDL_GPUBufferRegion dst;
      SDL_zero(src);
      SDL_zero(dst);
      src.transfer_buffer = transfer;
      src.offset = offset;
      dst.buffer = buffer;
      dst.size = size;
      /* Cycling gives the buffer fresh storage when a frame already
       * submitted still reads the old contents. */
      SDL_UploadToGPUBuffer(copy, &src, &dst, true);
    } else {
      SDL_GPUTextureTransferInfo src;
      SDL_GPUTextureRegion dst;
      SDL_zero(src);
      SDL_zero(dst);
      src.transfer_buffer = transfer;
      src.offset = offset;
      dst.texture = texture;
      dst.mip_level = mipLevel;
      dst.w = width;
      dst.h = height;
      dst.d = 1;
      SDL_UploadToGPUTexture(copy, &src, &dst, cycleTexture);
    }
    SDL_EndGPUCopyPass(copy);
    ok = into != NULL ? true : SDL_SubmitGPUCommandBuffer(cmd);
    if (into == NULL) gpu->uploadSubmits++;
  }
  if (!ok) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: upload: %s",
                 SDL_GetError());
  }
  /* The copy recorded keeps it alive until the GPU has run it. */
  if (ownTransfer) scene3dVramReleaseTransfer(gpu->device, transfer);
  return ok;
}

/* scene3dUploadCycling for a texture that no frame handed over reads yet, or
 * a buffer. */
static bool scene3dUpload(Scene3dGpu *gpu, const void *bytes, Uint32 size,
                          SDL_GPUBuffer *buffer, SDL_GPUTexture *texture,
                          Uint32 width, Uint32 height, Uint32 mipLevel,
                          SDL_GPUCommandBuffer *into) {
  return scene3dUploadCycling(gpu, bytes, size, buffer, texture, width, height,
                              mipLevel, into, false);
}

/* The command buffer a model or a texture made now records its uploads
 * into: while a frame is drawn, the one all of that frame's go into
 * (Scene3dGpu.uploadCmd), and otherwise NULL, for one of their own. */
static SDL_GPUCommandBuffer *scene3dUploadInto(Scene3dGpu *gpu) {
  if (gpu->cmd == NULL) {
    return NULL;
  }
  if (gpu->uploadCmd == NULL) {
    gpu->uploadCmd = SDL_AcquireGPUCommandBuffer(gpu->device);
  }
  return gpu->uploadCmd;
}

/* The frame's batch into its buffer, through a transfer buffer of its own
 * that is made again only when the batch outgrows it, and then with room for
 * twice as much; mapped with cycling, as the shared one is. */
static bool scene3dUploadBatch(Scene3dGpu *gpu, Uint32 size,
                               SDL_GPUCommandBuffer *into) {
  if (gpu->batchTransfer == NULL || gpu->batchTransferBytes < size) {
    SDL_GPUTransferBufferCreateInfo tbInfo;
    SDL_zero(tbInfo);
    tbInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbInfo.size = size * 2u;
    SDL_GPUTransferBuffer *grown =
        scene3dVramCreateTransfer(gpu->device, &tbInfo);
    if (grown == NULL) {
      SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: transfer buffer: %s",
                   SDL_GetError());
      return false;
    }
    gpu->transfersMade++;
    scene3dVramReleaseTransfer(gpu->device, gpu->batchTransfer);
    gpu->batchTransfer = grown;
    gpu->batchTransferBytes = tbInfo.size;
  }
  void *mapped = SDL_MapGPUTransferBuffer(gpu->device, gpu->batchTransfer, true);
  if (mapped == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: map transfer buffer: %s",
                 SDL_GetError());
    return false;
  }
  SDL_memcpy(mapped, gpu->batchVerts, size);
  SDL_UnmapGPUTransferBuffer(gpu->device, gpu->batchTransfer);
  SDL_GPUCommandBuffer *cmd =
      into != NULL ? into : SDL_AcquireGPUCommandBuffer(gpu->device);
  if (cmd == NULL) {
    return false;
  }
  SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
  SDL_GPUTransferBufferLocation src;
  SDL_GPUBufferRegion dst;
  SDL_zero(src);
  SDL_zero(dst);
  src.transfer_buffer = gpu->batchTransfer;
  dst.buffer = gpu->batchBuffer;
  dst.size = size;
  SDL_UploadToGPUBuffer(copy, &src, &dst, true);
  SDL_EndGPUCopyPass(copy);
  if (into == NULL) {
    gpu->uploadSubmits++;
    return SDL_SubmitGPUCommandBuffer(cmd);
  }
  return true;
}

#if defined(SCENE3D_SHADERS_WGSL)
/* One shader in the one form the web build carries: WGSL text for WebGPU. */
typedef struct Scene3dShaderCode {
  const char *wgsl;
  Uint32      samplers, uniformBuffers;
} Scene3dShaderCode;

#define SCENE3D_SHADER_CODE(stem, samplers, uniforms)                    \
  { stem##Wgsl, samplers, uniforms }
#else
/* One shader in the three forms this module carries: SPIR-V for Vulkan,
 * DXIL for Direct3D 12 and MSL source for Metal. */
typedef struct Scene3dShaderCode {
  const unsigned char *spirv, *dxil, *msl;
  size_t               spirvSize, dxilSize, mslSize;
  Uint32               samplers, uniformBuffers;
} Scene3dShaderCode;

#define SCENE3D_SHADER_CODE(stem, samplers, uniforms)                    \
  { stem##Spirv, stem##Dxil, stem##Msl,                                  \
    sizeof stem##Spirv, sizeof stem##Dxil, sizeof stem##Msl,             \
    samplers, uniforms }
#endif

static SDL_GPUShader *scene3dCreateShader(SDL_GPUDevice *device,
                                          SDL_GPUShaderFormat format,
                                          SDL_GPUShaderStage stage,
                                          const Scene3dShaderCode *code) {
  SDL_GPUShaderCreateInfo info;
  SDL_zero(info);
  info.entrypoint = "main";
#if defined(SCENE3D_SHADERS_WGSL)
  info.code = (const Uint8 *)code->wgsl;
  info.code_size = SDL_strlen(code->wgsl);
#else
  if (format == SDL_GPU_SHADERFORMAT_SPIRV) {
    info.code = code->spirv;
    info.code_size = code->spirvSize;
  } else if (format == SDL_GPU_SHADERFORMAT_DXIL) {
    info.code = code->dxil;
    info.code_size = code->dxilSize;
  } else {
    /* spirv-cross names the entry point main0: main is taken in MSL. */
    info.code = code->msl;
    info.code_size = code->mslSize;
    info.entrypoint = "main0";
  }
#endif
  info.num_samplers = code->samplers;
  info.num_uniform_buffers = code->uniformBuffers;
  info.format = format;
  info.stage = stage;
  SDL_GPUShader *shader = SDL_CreateGPUShader(device, &info);
  if (shader == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: shader: %s",
                 SDL_GetError());
  }
  return shader;
}

/* A pipeline that draws one triangle over the whole target with no vertex
 * buffer. With depth it is for the scene's own pass and is drawn only where
 * nothing nearer has been; without, it is one of the passes that finish a
 * frame. */
static SDL_GPUGraphicsPipeline *scene3dCreateScreenPipeline(
    Scene3dGpu *gpu, SDL_GPUShader *vertex, SDL_GPUShader *fragment,
    SDL_GPUTextureFormat format, bool depth, bool distanceImage) {
  /* With the image of distances as a second target, which it leaves as it
   * is: where it draws, nothing solid is, and the image was cleared to
   * SCENE3D_DISTANCE_NOTHING. */
  SDL_GPUColorTargetDescription colourDesc[2];
  SDL_zeroa(colourDesc);
  colourDesc[0].format = format;
  colourDesc[1].format = SCENE3D_DISTANCE_FORMAT;
  colourDesc[1].blend_state.enable_color_write_mask = true;
  colourDesc[1].blend_state.color_write_mask = 0;

  SDL_GPUGraphicsPipelineCreateInfo info;
  SDL_zero(info);
  info.vertex_shader = vertex;
  info.fragment_shader = fragment;
  info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
  info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  info.multisample_state.sample_count =
      depth ? gpu->sampleCount : SDL_GPU_SAMPLECOUNT_1;
  info.target_info.color_target_descriptions = colourDesc;
  info.target_info.num_color_targets = distanceImage ? 2 : 1;
  if (depth) {
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    info.depth_stencil_state.enable_depth_test = true;
    info.depth_stencil_state.enable_depth_write = false;
    info.target_info.depth_stencil_format = gpu->depthFormat;
    info.target_info.has_depth_stencil_target = true;
  }
  SDL_GPUGraphicsPipeline *pipeline =
      SDL_CreateGPUGraphicsPipeline(gpu->device, &info);
  if (pipeline == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: screen pipeline: %s",
                 SDL_GetError());
  }
  return pipeline;
}

/* The line round a tank or a builder where trees or walls hide it
 * (scene3d_outline.frag.hlsl): one triangle over the whole picture, cut
 * down by the scissor to the part a tank or a builder may be in, in the
 * scene's own pass, over everything, its colour alone: the alpha, which in a
 * frame that is finished is how far each pixel is, and the image of
 * distances where distanceImage adds it, are left as they are. With punch
 * it is instead the pipeline that sets the depth alone, wherever the shader
 * leaves a pixel, whatever is there. */
static SDL_GPUGraphicsPipeline *scene3dCreateOutlinePipeline(
    Scene3dGpu *gpu, SDL_GPUShader *vertex, SDL_GPUShader *fragment,
    SDL_GPUTextureFormat format, bool distanceImage, bool punch) {
  SDL_GPUColorTargetDescription colourDesc[2];
  SDL_zeroa(colourDesc);
  colourDesc[0].format = format;
  colourDesc[0].blend_state.enable_color_write_mask = true;
  colourDesc[0].blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R |
                                               SDL_GPU_COLORCOMPONENT_G |
                                               SDL_GPU_COLORCOMPONENT_B;
  colourDesc[1].format = SCENE3D_DISTANCE_FORMAT;
  colourDesc[1].blend_state.enable_color_write_mask = true;
  colourDesc[1].blend_state.color_write_mask = 0;

  SDL_GPUGraphicsPipelineCreateInfo info;
  SDL_zero(info);
  info.vertex_shader = vertex;
  info.fragment_shader = fragment;
  info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
  info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  info.multisample_state.sample_count = gpu->sampleCount;
  info.target_info.color_target_descriptions = colourDesc;
  info.target_info.num_color_targets = distanceImage ? 2 : 1;
  info.target_info.depth_stencil_format = gpu->depthFormat;
  info.target_info.has_depth_stencil_target = true;
  if (punch) {
    colourDesc[0].blend_state.color_write_mask = 0;
    info.depth_stencil_state.enable_depth_test = true;
    info.depth_stencil_state.enable_depth_write = true;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_ALWAYS;
  }
  SDL_GPUGraphicsPipeline *pipeline =
      SDL_CreateGPUGraphicsPipeline(gpu->device, &info);
  if (pipeline == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: outline pipeline: %s",
                 SDL_GetError());
  }
  return pipeline;
}

/* Lays the half-size image of smoke and fire over the picture
 * (scene3d_half.frag.hlsl): one triangle, cut down by the scissor to the
 * part the smoke may be in, in the scene's own pass, over each sample that
 * is no nearer than the depth the shader gives the smoke.
 * The colour alone is drawn, as rgb and the picture times the alpha; the
 * picture's own alpha, how far each pixel is, and the image of distances
 * are left as they are. */
static SDL_GPUGraphicsPipeline *scene3dCreateLayPipeline(
    Scene3dGpu *gpu, SDL_GPUShader *vertex, SDL_GPUShader *fragment,
    bool distanceImage) {
  SDL_GPUColorTargetDescription colourDesc[2];
  SDL_zeroa(colourDesc);
  colourDesc[0].format = SCENE3D_BRIGHT_FORMAT;
  colourDesc[0].blend_state.enable_blend = true;
  colourDesc[0].blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
  colourDesc[0].blend_state.dst_color_blendfactor =
      SDL_GPU_BLENDFACTOR_SRC_ALPHA;
  colourDesc[0].blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
  colourDesc[0].blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
  colourDesc[0].blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
  colourDesc[0].blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
  colourDesc[0].blend_state.enable_color_write_mask = true;
  colourDesc[0].blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R |
                                               SDL_GPU_COLORCOMPONENT_G |
                                               SDL_GPU_COLORCOMPONENT_B;
  colourDesc[1].format = SCENE3D_DISTANCE_FORMAT;
  colourDesc[1].blend_state.enable_color_write_mask = true;
  colourDesc[1].blend_state.color_write_mask = 0;

  SDL_GPUGraphicsPipelineCreateInfo info;
  SDL_zero(info);
  info.vertex_shader = vertex;
  info.fragment_shader = fragment;
  info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
  info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  info.multisample_state.sample_count = gpu->sampleCount;
  info.target_info.color_target_descriptions = colourDesc;
  info.target_info.num_color_targets = distanceImage ? 2 : 1;
  info.target_info.depth_stencil_format = gpu->depthFormat;
  info.target_info.has_depth_stencil_target = true;
  info.depth_stencil_state.enable_depth_test = true;
  info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
  SDL_GPUGraphicsPipeline *pipeline =
      SDL_CreateGPUGraphicsPipeline(gpu->device, &info);
  if (pipeline == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: smoke pipeline: %s",
                 SDL_GetError());
  }
  return pipeline;
}

/* shadow makes the pipeline that draws depth alone into the shadow map.
 * distanceImage adds the image of distances as a second target, which the
 * fragment shader built with SCENE3D_DISTANCE_TARGET writes. */
static SDL_GPUGraphicsPipeline *scene3dCreatePipeline(
    Scene3dGpu *gpu, SDL_GPUShader *vertex, SDL_GPUShader *fragment,
    uint32_t flags, bool shadow, SDL_GPUTextureFormat colourFormat,
    bool distance, bool distanceImage) {
  SDL_GPUVertexBufferDescription bufferDesc;
  SDL_zero(bufferDesc);
  bufferDesc.slot = 0;
  bufferDesc.pitch = sizeof(Scene3dVertex);
  bufferDesc.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

  SDL_GPUVertexAttribute attrs[5];
  SDL_zeroa(attrs);
  attrs[0].location = 0;
  attrs[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
  attrs[0].offset = offsetof(Scene3dVertex, pos);
  attrs[1].location = 1;
  attrs[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
  attrs[1].offset = offsetof(Scene3dVertex, normal);
  attrs[2].location = 2;
  attrs[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
  attrs[2].offset = offsetof(Scene3dVertex, uv);
  attrs[3].location = 3;
  attrs[3].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
  attrs[3].offset = offsetof(Scene3dVertex, rgba);
  attrs[4].location = 4;
  attrs[4].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
  attrs[4].offset = offsetof(Scene3dVertex, tag);

  SDL_GPUColorTargetDescription colourDescs[2];
  SDL_zeroa(colourDescs);
  SDL_GPUColorTargetDescription *colourDesc = &colourDescs[0];
  colourDesc->format = colourFormat;
  /* The image of distances takes what the alpha takes: everything a solid
   * surface writes, a thinned tree's distance alone, and nothing of what is
   * see-through. */
  colourDescs[1].format = SCENE3D_DISTANCE_FORMAT;
  if (flags & SCENE3D_PIPELINE_DEPTH_ONLY) {
    /* In a frame that is finished afterwards, alpha is how far each pixel's
     * surface is, and this writes that alone. */
    colourDesc->blend_state.enable_color_write_mask = true;
    colourDesc->blend_state.color_write_mask =
        distance ? SDL_GPU_COLORCOMPONENT_A : 0;
  } else if (flags & SCENE3D_DRAW_BLEND) {
    colourDesc->blend_state.enable_blend = true;
    colourDesc->blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    colourDesc->blend_state.dst_color_blendfactor =
        SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    colourDesc->blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    colourDesc->blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    colourDesc->blend_state.dst_alpha_blendfactor =
        SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    colourDesc->blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    if (distance) {
      /* Alpha here is the distance of what is solid, and what is
       * see-through leaves it as it is. */
      colourDesc->blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
      colourDesc->blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    }
    colourDescs[1].blend_state.enable_color_write_mask = true;
    colourDescs[1].blend_state.color_write_mask = 0;
  }

  SDL_GPUGraphicsPipelineCreateInfo info;
  SDL_zero(info);
  info.vertex_shader = vertex;
  info.fragment_shader = fragment;
  info.vertex_input_state.vertex_buffer_descriptions = &bufferDesc;
  info.vertex_input_state.num_vertex_buffers = 1;
  info.vertex_input_state.vertex_attributes = attrs;
  info.vertex_input_state.num_vertex_attributes = SDL_arraysize(attrs);
  info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  info.rasterizer_state.cull_mode = (flags & SCENE3D_DRAW_TWO_SIDED)
                                        ? SDL_GPU_CULLMODE_NONE
                                        : SDL_GPU_CULLMODE_BACK;
  /* scene3d_types.h: a front face is counter-clockwise seen from outside. */
  info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  info.rasterizer_state.enable_depth_clip = true;
  info.multisample_state.sample_count = gpu->sampleCount;
  info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
  info.depth_stencil_state.enable_depth_test = true;
  info.depth_stencil_state.enable_depth_write = !(flags & SCENE3D_DRAW_BLEND);
  info.target_info.color_target_descriptions = colourDescs;
  info.target_info.num_color_targets = distanceImage ? 2 : 1;
  info.target_info.depth_stencil_format = gpu->depthFormat;
  info.target_info.has_depth_stencil_target = true;
  if (shadow) {
    /* Both sides of every face cast, and depth is pushed away from the
     * light a little so a lit face does not shadow itself. */
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.rasterizer_state.enable_depth_bias = true;
    info.rasterizer_state.depth_bias_constant_factor = 1.5f;
    info.rasterizer_state.depth_bias_slope_factor = 2.0f;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.target_info.color_target_descriptions = NULL;
    info.target_info.num_color_targets = 0;
    info.target_info.depth_stencil_format = gpu->shadowFormat;
  }
  if (flags & SCENE3D_PIPELINE_HALF) {
    /* Into the half-size image of smoke, single sample and with no depth,
     * as the shader hides a lobe behind what is solid: rgb gathers the
     * smoke's light as it is drawn over what is there, and alpha, 1 at
     * first, what of the picture behind still shows. With distanceImage a
     * second image gathers how far off it is the same way. */
    SDL_zeroa(colourDescs);
    colourDesc->format = colourFormat;
    colourDesc->blend_state.enable_blend = true;
    colourDesc->blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    colourDesc->blend_state.dst_color_blendfactor =
        SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    colourDesc->blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    colourDesc->blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
    colourDesc->blend_state.dst_alpha_blendfactor =
        SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    colourDesc->blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    colourDescs[1] = colourDescs[0];
    colourDescs[1].format = SCENE3D_HALF_AWAY_FORMAT;
    colourDescs[1].blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_zero(info.depth_stencil_state);
    info.target_info.has_depth_stencil_target = false;
    info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_INVALID;
  }
  if (flags & (SCENE3D_PIPELINE_CUT_TANK | SCENE3D_PIPELINE_CUT_TREE)) {
    /* Into the cut mask, single sample with depth of its own: each channel
     * the most anything drawn there wrote. A silhouette writes its depth,
     * and a cut tree's pixel is drawn only in front of what is there. */
    SDL_zero(colourDescs[0].blend_state);
    colourDesc->format = SCENE3D_CUT_FORMAT;
    colourDesc->blend_state.enable_blend = true;
    colourDesc->blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    colourDesc->blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    colourDesc->blend_state.color_blend_op = SDL_GPU_BLENDOP_MAX;
    colourDesc->blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    colourDesc->blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    colourDesc->blend_state.alpha_blend_op = SDL_GPU_BLENDOP_MAX;
    info.target_info.num_color_targets = 1;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.depth_stencil_state.compare_op = (flags & SCENE3D_PIPELINE_CUT_TANK)
                                              ? SDL_GPU_COMPAREOP_LESS_OR_EQUAL
                                              : SDL_GPU_COMPAREOP_LESS;
    info.depth_stencil_state.enable_depth_write =
        (flags & SCENE3D_PIPELINE_CUT_TANK) != 0;
  }

  SDL_GPUGraphicsPipeline *pipeline =
      SDL_CreateGPUGraphicsPipeline(gpu->device, &info);
  if (pipeline == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: pipeline %u: %s",
                 (unsigned)flags, SDL_GetError());
  }
  return pipeline;
}

/* The depth format a drawer on the device draws with. */
static SDL_GPUTextureFormat scene3dDepthFormat(SDL_GPUDevice *device) {
  if (SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                                   SDL_GPU_TEXTURETYPE_2D,
                                   SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) {
    return SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
  }
  return SDL_GPU_TEXTUREFORMAT_D24_UNORM;
}

/* The sample count for `wanted` samples on the device: the most the picture
 * and its depth can both be drawn with that is not more than wanted. */
static SDL_GPUSampleCount scene3dSampleCount(SDL_GPUDevice *device,
                                             SDL_GPUTextureFormat depth,
                                             int wanted) {
  unsigned supported = 1u;
  for (int level = 1; level <= 3; level++) {
    SDL_GPUSampleCount count = (SDL_GPUSampleCount)level;
    if (SDL_GPUTextureSupportsSampleCount(device, SCENE3D_COLOUR_FORMAT,
                                          count) &&
        SDL_GPUTextureSupportsSampleCount(device, depth, count)) {
      supported |= 1u << level;
    }
  }
  int samples = scene3dDetailSamplesUsable(wanted, supported);
  return samples >= 8   ? SDL_GPU_SAMPLECOUNT_8
         : samples >= 4 ? SDL_GPU_SAMPLECOUNT_4
         : samples >= 2 ? SDL_GPU_SAMPLECOUNT_2
                        : SDL_GPU_SAMPLECOUNT_1;
}

int scene3dGpuSamplesFor(SDL_GPUDevice *device, int wanted) {
  if (device == NULL) {
    return 1;
  }
  SDL_GPUSampleCount count =
      scene3dSampleCount(device, scene3dDepthFormat(device), wanted);
  return 1 << (int)count;
}

/* The pieces a device's shared drawer is made in, in order. Each makes one
 * pipeline, or a run of calls that are quick, so that a host can spread the
 * making over frames (scene3dGpuMaking*); scene3dGpuBuild makes them all at
 * once. A piece whose pipeline is not wanted (an earlier one failed, or the
 * device lacks a format) does nothing. */
enum {
  MAKE_SHADERS = 0,
  MAKE_MAIN, /* pipelines[0][i] */
  MAKE_THIN = MAKE_MAIN + SCENE3D_PIPELINE_COUNT, /* thinPipelines[0][i] */
  MAKE_SKY = MAKE_THIN + 2,
  MAKE_BRIGHT, /* pipelines[1][i] */
  MAKE_BRIGHT_THIN = MAKE_BRIGHT + SCENE3D_PIPELINE_COUNT,
  MAKE_BRIGHT_SKY = MAKE_BRIGHT_THIN + 2,
  MAKE_EXACT, /* pipelines[2][i], then thinPipelines[2][i] */
  MAKE_EXACT_SKY = MAKE_EXACT + SCENE3D_PIPELINE_COUNT + 2,
  MAKE_SPLIT, /* splitPipelines, one each; none where there is no split */
  MAKE_EXACT_SETTLE = MAKE_SPLIT + SCENE3D_SPLIT_PIECES,
  MAKE_BLOOM,
  MAKE_FINAL,
  MAKE_SOFT,
  MAKE_CONTACT,
  MAKE_BRIGHT_SETTLE,
  MAKE_SHADOW,
  MAKE_CUT, /* cutPipelines */
  MAKE_CUT_LINE, /* outlinePipelines */
  MAKE_HALF, /* the half-size image of smoke's, with halfOn */
  MAKE_FINISH,
  MAKE_PIECES
};

struct Scene3dGpuMaking {
  SDL_GPUDevice *device;
  int            msaaSamples;
  /* The table's entry for the device: registered as building by this
     making (MAKING_BUILD), or held while another drawer's making of it is
     waited for (MAKING_WAIT). */
  struct Scene3dSharedEntry *entry;
  int            mode;
  bool           there;   /* MAKING_WAIT: the other making made them */
  Scene3dGpu    *gpu;     /* what is made so far; NULL once it failed */
  int            next;    /* the next piece, MAKE_PIECES when finished */
  bool           ok;      /* the main pipelines are all there */
  bool           bright;  /* frames can be drawn bright and finished */
  bool           all;     /* every bright pipeline is there */
  bool           exactAll; /* every pipeline with distances is there */
  SDL_GPUShader *vertex, *fragment, *screen, *sky, *bloom, *final, *contact,
                *fragmentDistance, *outline;
  /* The scene's fragment shader's other builds where it is split
   * (Scene3dGpu.splits): `fragment` and `fragmentDistance` are the first. */
  SDL_GPUShader *splitFragment[SCENE3D_SPLITS - 1];
  SDL_GPUShader *splitFragmentDistance[SCENE3D_SPLITS - 1];
  SDL_GPUShaderFormat format;
  Uint64         workNs;   /* time spent in the pieces */
  int            calls;    /* scene3dGpuMakingStep calls that made some */
};

/* Whether the bright frames' pipelines are made: decided once the main ones
 * are, and the same for every piece after. */
static bool makingBright(const Scene3dGpuMaking *m) {
  return m->ok && m->bright && m->screen != NULL && m->bloom != NULL &&
         m->final != NULL;
}

/* The formats, sample count and shaders. False where the device takes none
 * of the shader formats, or there is no memory. */
static bool makingShaders(Scene3dGpuMaking *m) {
  SDL_GPUDevice *device = m->device;
  SDL_GPUShaderFormat formats = SDL_GetGPUShaderFormats(device);
  SDL_GPUShaderFormat format;
#if defined(SCENE3D_SHADERS_WGSL)
  if (formats & SDL_GPU_SHADERFORMAT_WGSL) {
    format = SDL_GPU_SHADERFORMAT_WGSL;
  } else {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER,
                 "scene3d: GPU driver %s takes no WGSL shaders",
                 SDL_GetGPUDeviceDriver(device));
    return false;
  }
#else
  if (formats & SDL_GPU_SHADERFORMAT_SPIRV) {
    format = SDL_GPU_SHADERFORMAT_SPIRV;
  } else if (formats & SDL_GPU_SHADERFORMAT_DXIL) {
    format = SDL_GPU_SHADERFORMAT_DXIL;
  } else if (formats & SDL_GPU_SHADERFORMAT_MSL) {
    format = SDL_GPU_SHADERFORMAT_MSL;
  } else {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER,
                 "scene3d: GPU driver %s takes none of SPIR-V, DXIL or MSL "
                 "shaders",
                 SDL_GetGPUDeviceDriver(device));
    return false;
  }
#endif

  Scene3dGpu *gpu = SDL_calloc(1, sizeof *gpu);
  if (gpu == NULL) {
    return false;
  }
  m->gpu = gpu;
  gpu->device = device;
  /* WINBOLO_SCENE3D_QUALITY=low|medium|high|ultra draws every frame at that
   * quality whatever the frame asks for: for measuring, and for trying a
   * quality before anything sets one. The view builds its ground and models
   * at the same quality (scene3dGpuForcedQuality). */
  const char *forced = SDL_getenv("WINBOLO_SCENE3D_QUALITY");
  if (forced != NULL) {
    gpu->forcedQuality = SDL_strcasecmp(forced, "low") == 0      ? SCENE3D_QUALITY_LOW
                         : SDL_strcasecmp(forced, "medium") == 0 ? SCENE3D_QUALITY_MEDIUM
                         : SDL_strcasecmp(forced, "high") == 0   ? SCENE3D_QUALITY_HIGH
                         : SDL_strcasecmp(forced, "ultra") == 0  ? SCENE3D_QUALITY_ULTRA
                                                                 : 0;
  }

  /* Smoke and fire are drawn at half size with the full effects. Never in a
   * browser: the most it draws is high quality, which has no use for it, and
   * the page stutters for as long as each more shader takes to build. For
   * comparing, the debug switch WINBOLO_SCENE3D_HALF_SMOKE=0 draws them at
   * the picture's size. */
#ifndef SDL_PLATFORM_EMSCRIPTEN
  const char *half = debugSwitchGet("WINBOLO_SCENE3D_HALF_SMOKE");
  gpu->halfOn = half == NULL || SDL_strcmp(half, "0") != 0;
#endif
  m->format = format;

  gpu->depthFormat = scene3dDepthFormat(device);
  SDL_GPUSampleCount count = scene3dSampleCount(device, gpu->depthFormat,
                                                m->msaaSamples);
  gpu->sampleCount = count;

  static const Scene3dShaderCode kVertCode =
      SCENE3D_SHADER_CODE(kScene3dVert, 1, 1);
  static const Scene3dShaderCode kFragCode =
      SCENE3D_SHADER_CODE(kScene3dFrag, SCENE3D_FRAG_SAMPLERS, 2);
  static const Scene3dShaderCode kScreenCode =
      SCENE3D_SHADER_CODE(kScene3dScreenVert, 0, 0);
  static const Scene3dShaderCode kSkyCode =
      SCENE3D_SHADER_CODE(kScene3dSkyFrag, 2, 1);
  static const Scene3dShaderCode kBloomCode =
      SCENE3D_SHADER_CODE(kScene3dBloomFrag, 1, 1);
  static const Scene3dShaderCode kFinalCode =
      SCENE3D_SHADER_CODE(kScene3dFinalFrag, 7, 1);
  static const Scene3dShaderCode kContactCode =
      SCENE3D_SHADER_CODE(kScene3dContactFrag, 1, 1);
  static const Scene3dShaderCode kOutlineCode =
      SCENE3D_SHADER_CODE(kScene3dOutlineFrag, 1, 1);
  static const Scene3dShaderCode kFragDistanceCode =
      SCENE3D_SHADER_CODE(kScene3dFragDistance, SCENE3D_FRAG_SAMPLERS, 2);
  const Scene3dShaderCode *fragCode = &kFragCode;
  const Scene3dShaderCode *fragDistanceCode = &kFragDistanceCode;
  gpu->splits = 1;
#if defined(SCENE3D_SPLIT_METAL)
  /* The three Metal draws with, in MSL alone: [0] takes the place of the
   * one above. */
#define SCENE3D_SPLIT_CODE(stem)                                         \
  { NULL, NULL, stem##Msl, 0, 0, sizeof stem##Msl, SCENE3D_FRAG_SAMPLERS, 2 }
  static const Scene3dShaderCode kSplitCode[SCENE3D_SPLITS] = {
      SCENE3D_SPLIT_CODE(kScene3dFragRest),
      SCENE3D_SPLIT_CODE(kScene3dFragWater),
      SCENE3D_SPLIT_CODE(kScene3dFragWhite)};
  static const Scene3dShaderCode kSplitDistanceCode[SCENE3D_SPLITS] = {
      SCENE3D_SPLIT_CODE(kScene3dFragRestDistance),
      SCENE3D_SPLIT_CODE(kScene3dFragWaterDistance),
      SCENE3D_SPLIT_CODE(kScene3dFragWhiteDistance)};
#undef SCENE3D_SPLIT_CODE
  if (format == SDL_GPU_SHADERFORMAT_MSL) {
    gpu->splits = SCENE3D_SPLITS;
    fragCode = &kSplitCode[0];
    fragDistanceCode = &kSplitDistanceCode[0];
  }
#endif

  /* Whether frames can be drawn bright and finished afterwards. */
  m->bright =
      SDL_GPUTextureSupportsFormat(device, SCENE3D_BRIGHT_FORMAT,
                                   SDL_GPU_TEXTURETYPE_2D,
                                   SDL_GPU_TEXTUREUSAGE_COLOR_TARGET |
                                       SDL_GPU_TEXTUREUSAGE_SAMPLER) &&
      SDL_GPUTextureSupportsSampleCount(device, SCENE3D_BRIGHT_FORMAT, count);

  m->vertex = scene3dCreateShader(device, format, SDL_GPU_SHADERSTAGE_VERTEX,
                                  &kVertCode);
  m->fragment = scene3dCreateShader(
      device, format, SDL_GPU_SHADERSTAGE_FRAGMENT, fragCode);
  m->screen = scene3dCreateShader(device, format, SDL_GPU_SHADERSTAGE_VERTEX,
                                  &kScreenCode);
  m->sky = scene3dCreateShader(device, format, SDL_GPU_SHADERSTAGE_FRAGMENT,
                               &kSkyCode);
  m->bloom = scene3dCreateShader(device, format, SDL_GPU_SHADERSTAGE_FRAGMENT,
                                 &kBloomCode);
  m->final = scene3dCreateShader(device, format, SDL_GPU_SHADERSTAGE_FRAGMENT,
                                 &kFinalCode);
  m->contact = scene3dCreateShader(
      device, format, SDL_GPU_SHADERSTAGE_FRAGMENT, &kContactCode);
  m->outline = scene3dCreateShader(
      device, format, SDL_GPU_SHADERSTAGE_FRAGMENT, &kOutlineCode);
  /* Whether ultra quality's frames can draw their distances as full floats
   * as well; they are drawn without where not. */
  bool exact =
      SDL_GPUTextureSupportsFormat(device, SCENE3D_DISTANCE_FORMAT,
                                   SDL_GPU_TEXTURETYPE_2D,
                                   SDL_GPU_TEXTUREUSAGE_COLOR_TARGET |
                                       SDL_GPU_TEXTUREUSAGE_SAMPLER) &&
      SDL_GPUTextureSupportsSampleCount(device, SCENE3D_DISTANCE_FORMAT, count);
  m->fragmentDistance =
      exact ? scene3dCreateShader(device, format, SDL_GPU_SHADERSTAGE_FRAGMENT,
                                  fragDistanceCode)
            : NULL;
  m->ok = (m->vertex != NULL && m->fragment != NULL);
  m->all = true;
  /* The pipelines with distances are made all or none. */
  m->exactAll = m->fragmentDistance != NULL && m->sky != NULL;
#if defined(SCENE3D_SPLIT_METAL)
  for (int s = 1; s < gpu->splits; s++) {
    m->splitFragment[s - 1] = scene3dCreateShader(
        device, format, SDL_GPU_SHADERSTAGE_FRAGMENT, &kSplitCode[s]);
    m->splitFragmentDistance[s - 1] =
        exact ? scene3dCreateShader(device, format,
                                    SDL_GPU_SHADERSTAGE_FRAGMENT,
                                    &kSplitDistanceCode[s])
              : NULL;
    m->ok = m->ok && m->splitFragment[s - 1] != NULL;
    m->exactAll = m->exactAll && m->splitFragmentDistance[s - 1] != NULL;
  }
#endif
  return true;
}

/* A pipeline keeps what it needs of its shaders. */
static void makingDropShaders(Scene3dGpuMaking *m) {
  SDL_ReleaseGPUShader(m->device, m->vertex);
  SDL_ReleaseGPUShader(m->device, m->fragment);
  SDL_ReleaseGPUShader(m->device, m->screen);
  SDL_ReleaseGPUShader(m->device, m->sky);
  SDL_ReleaseGPUShader(m->device, m->bloom);
  SDL_ReleaseGPUShader(m->device, m->final);
  SDL_ReleaseGPUShader(m->device, m->contact);
  SDL_ReleaseGPUShader(m->device, m->fragmentDistance);
  SDL_ReleaseGPUShader(m->device, m->outline);
  for (int s = 0; s < SCENE3D_SPLITS - 1; s++) {
    SDL_ReleaseGPUShader(m->device, m->splitFragment[s]);
    SDL_ReleaseGPUShader(m->device, m->splitFragmentDistance[s]);
    m->splitFragment[s] = m->splitFragmentDistance[s] = NULL;
  }
  m->vertex = m->fragment = m->screen = m->sky = NULL;
  m->bloom = m->final = m->contact = m->fragmentDistance = NULL;
  m->outline = NULL;
}

/* Lets go of the half-size image of smoke's pipelines. */
static void scene3dHalfRelease(Scene3dGpu *gpu) {
  SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->halfDistancePipeline);
  gpu->halfDistancePipeline = NULL;
  for (int i = 0; i < 2; i++) {
    SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->halfLobePipelines[i]);
    gpu->halfLobePipelines[i] = NULL;
  }
  for (int i = 0; i < 3; i++) {
    SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->halfLayPipelines[i]);
    gpu->halfLayPipelines[i] = NULL;
  }
}

/* The pipelines of the half-size image of smoke and fire, all or none: with
 * none, gpu->halfOn is false. */
static void makingHalf(Scene3dGpuMaking *m, bool brightOn) {
  static const Scene3dShaderCode kDistanceCode =
      SCENE3D_SHADER_CODE(kScene3dHalfDistanceFrag, 1, 1);
  static const Scene3dShaderCode kLayCode =
      SCENE3D_SHADER_CODE(kScene3dHalfLayFrag, 4, 1);
  static const Scene3dShaderCode kLobesCode =
      SCENE3D_SHADER_CODE(kScene3dFragLobes, SCENE3D_FRAG_SAMPLERS, 2);
  Scene3dGpu *gpu = m->gpu;
  SDL_GPUDevice *device = m->device;
  if (!brightOn) {
    gpu->halfOn = false;
  }
  if (!gpu->halfOn) {
    return;
  }
  bool made = false;
  SDL_GPUShader *distance = NULL, *lay = NULL, *lobes = NULL;
  if (SDL_GPUTextureSupportsFormat(device, SCENE3D_HALF_AWAY_FORMAT,
                                   SDL_GPU_TEXTURETYPE_2D,
                                   SDL_GPU_TEXTUREUSAGE_COLOR_TARGET |
                                       SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
    distance = scene3dCreateShader(
        device, m->format, SDL_GPU_SHADERSTAGE_FRAGMENT, &kDistanceCode);
    lay = scene3dCreateShader(device, m->format, SDL_GPU_SHADERSTAGE_FRAGMENT,
                              &kLayCode);
    lobes = scene3dCreateShader(device, m->format,
                                SDL_GPU_SHADERSTAGE_FRAGMENT, &kLobesCode);
    made = distance != NULL && lay != NULL && lobes != NULL;
    if (made) {
      gpu->halfDistancePipeline = scene3dCreateScreenPipeline(
          gpu, m->screen, distance, SCENE3D_HALF_AWAY_FORMAT, false, false);
      made = gpu->halfDistancePipeline != NULL;
    }
    for (int i = 0; made && i < 2; i++) {
      gpu->halfLobePipelines[i] = scene3dCreatePipeline(
          gpu, m->vertex, lobes, (uint32_t)i | SCENE3D_PIPELINE_HALF, false,
          SCENE3D_BRIGHT_FORMAT, false, true);
      made = gpu->halfLobePipelines[i] != NULL;
    }
    if (made) {
      gpu->halfLayPipelines[1] =
          scene3dCreateLayPipeline(gpu, m->screen, lay, false);
      made = gpu->halfLayPipelines[1] != NULL;
    }
    if (made && m->exactAll) {
      gpu->halfLayPipelines[2] =
          scene3dCreateLayPipeline(gpu, m->screen, lay, true);
      made = gpu->halfLayPipelines[2] != NULL;
    }
  }
  SDL_ReleaseGPUShader(device, distance);
  SDL_ReleaseGPUShader(device, lay);
  SDL_ReleaseGPUShader(device, lobes);
  if (!made) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER,
                 "scene3d: smoke cannot be drawn at half size here");
    scene3dHalfRelease(gpu);
    gpu->halfOn = false;
  }
}

/* The samplers and the white textures. */
static bool makingFinish(Scene3dGpuMaking *m) {
  Scene3dGpu *gpu = m->gpu;
  SDL_GPUDevice *device = m->device;
  SDL_GPUSamplerCreateInfo samplerInfo;
  SDL_zero(samplerInfo);
  samplerInfo.min_filter = SDL_GPU_FILTER_NEAREST;
  samplerInfo.mag_filter = SDL_GPU_FILTER_NEAREST;
  samplerInfo.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
  samplerInfo.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  samplerInfo.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  samplerInfo.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  gpu->samplerNearest = SDL_CreateGPUSampler(device, &samplerInfo);
  samplerInfo.min_filter = SDL_GPU_FILTER_LINEAR;
  samplerInfo.mag_filter = SDL_GPU_FILTER_LINEAR;
  gpu->samplerLinear = SDL_CreateGPUSampler(device, &samplerInfo);
  /* A tile sheet: the nearest pixel of the two nearest sizes, mixed. */
  samplerInfo.min_filter = SDL_GPU_FILTER_NEAREST;
  samplerInfo.mag_filter = SDL_GPU_FILTER_NEAREST;
  samplerInfo.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
  samplerInfo.max_lod = 16.0f;
  gpu->samplerAtlas = SDL_CreateGPUSampler(device, &samplerInfo);
  samplerInfo.min_filter = SDL_GPU_FILTER_LINEAR;
  samplerInfo.mag_filter = SDL_GPU_FILTER_LINEAR;
  samplerInfo.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
  samplerInfo.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
  samplerInfo.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
  gpu->samplerModel = SDL_CreateGPUSampler(device, &samplerInfo);

  SDL_GPUTextureCreateInfo texInfo;
  SDL_zero(texInfo);
  texInfo.type = SDL_GPU_TEXTURETYPE_2D;
  texInfo.format = SCENE3D_COLOUR_FORMAT;
  texInfo.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
  texInfo.width = 1;
  texInfo.height = 1;
  texInfo.layer_count_or_depth = 1;
  texInfo.num_levels = 1;
  gpu->white = scene3dVramCreateTexture(device, &texInfo, SCENE3D_VRAM_OTHER);
  /* The same as a set of ground images with one layer. */
  texInfo.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
  gpu->groundNone = scene3dVramCreateTexture(
      device, &texInfo, SCENE3D_VRAM_OTHER);

  static const Uint8 whitePixel[4] = {255, 255, 255, 255};
  bool ok = (gpu->samplerNearest != NULL && gpu->samplerLinear != NULL &&
             gpu->samplerAtlas != NULL && gpu->samplerModel != NULL &&
             gpu->white != NULL && gpu->groundNone != NULL &&
             scene3dUpload(gpu, whitePixel, sizeof whitePixel, NULL, gpu->white,
                           1, 1, 0, NULL) &&
             scene3dUpload(gpu, whitePixel, sizeof whitePixel, NULL,
                           gpu->groundNone, 1, 1, 0, NULL));
  if (!ok) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: samplers: %s",
                 SDL_GetError());
  }
  return ok;
}

/* Makes piece m->next and moves on. Once a piece fails in a way that leaves
 * no drawer, the rest are passed over and m->gpu is NULL. */
static void makingPiece(Scene3dGpuMaking *m) {
  int piece = m->next++;
  Scene3dGpu *gpu = m->gpu;
  SDL_GPUDevice *device = m->device;
  if (piece == MAKE_SHADERS) {
    if (!makingShaders(m)) {
      makingDropShaders(m);
      scene3dGpuDestroy(m->gpu);
      m->gpu = NULL;
      m->next = MAKE_PIECES;
    }
    return;
  }
  if (gpu == NULL) {
    return;
  }
  bool brightOn = makingBright(m);
  if (piece >= MAKE_MAIN && piece < MAKE_THIN) {
    uint32_t i = (uint32_t)(piece - MAKE_MAIN);
    if (m->ok) {
      gpu->pipelines[0][i] = scene3dCreatePipeline(
          gpu, m->vertex, m->fragment, i, false, SCENE3D_COLOUR_FORMAT, false,
          false);
      m->ok = (gpu->pipelines[0][i] != NULL);
    }
  } else if (piece >= MAKE_THIN && piece < MAKE_SKY) {
    uint32_t i = (uint32_t)(piece - MAKE_THIN);
    if (m->ok) {
      gpu->thinPipelines[0][i] = scene3dCreatePipeline(
          gpu, m->vertex, m->fragment, i | SCENE3D_PIPELINE_DEPTH_ONLY, false,
          SCENE3D_COLOUR_FORMAT, false, false);
    }
  } else if (piece == MAKE_SKY) {
    /* The sky and the finishing passes are extras: without them a frame is
     * drawn with a plain background and no glow, creases or blur. */
    if (m->ok && m->screen != NULL && m->sky != NULL) {
      gpu->skyPipelines[0] = scene3dCreateScreenPipeline(
          gpu, m->screen, m->sky, SCENE3D_COLOUR_FORMAT, true, false);
    }
  } else if (piece >= MAKE_BRIGHT && piece < MAKE_BRIGHT_THIN) {
    uint32_t i = (uint32_t)(piece - MAKE_BRIGHT);
    if (brightOn) {
      gpu->pipelines[1][i] = scene3dCreatePipeline(
          gpu, m->vertex, m->fragment, i, false, SCENE3D_BRIGHT_FORMAT, true,
          false);
      m->all = m->all && gpu->pipelines[1][i] != NULL;
    }
  } else if (piece >= MAKE_BRIGHT_THIN && piece < MAKE_BRIGHT_SKY) {
    uint32_t i = (uint32_t)(piece - MAKE_BRIGHT_THIN);
    if (brightOn) {
      gpu->thinPipelines[1][i] = scene3dCreatePipeline(
          gpu, m->vertex, m->fragment, i | SCENE3D_PIPELINE_DEPTH_ONLY, false,
          SCENE3D_BRIGHT_FORMAT, true, false);
    }
  } else if (piece == MAKE_BRIGHT_SKY) {
    if (brightOn && m->sky != NULL) {
      gpu->skyPipelines[1] = scene3dCreateScreenPipeline(
          gpu, m->screen, m->sky, SCENE3D_BRIGHT_FORMAT, true, false);
    }
  } else if (piece >= MAKE_EXACT && piece < MAKE_EXACT_SKY) {
    /* The same again with the image of distances, all or none. */
    uint32_t i = (uint32_t)(piece - MAKE_EXACT);
    if (brightOn && m->exactAll) {
      SDL_GPUGraphicsPipeline **made =
          i < SCENE3D_PIPELINE_COUNT
              ? &gpu->pipelines[2][i]
              : &gpu->thinPipelines[2][i - SCENE3D_PIPELINE_COUNT];
      uint32_t flags = i < SCENE3D_PIPELINE_COUNT
                           ? i
                           : (i - SCENE3D_PIPELINE_COUNT) |
                                 SCENE3D_PIPELINE_DEPTH_ONLY;
      *made = scene3dCreatePipeline(gpu, m->vertex, m->fragmentDistance, flags,
                                    false, SCENE3D_BRIGHT_FORMAT, true, true);
      m->exactAll = *made != NULL;
    }
  } else if (piece == MAKE_EXACT_SKY) {
    if (brightOn && m->exactAll) {
      gpu->skyPipelines[2] = scene3dCreateScreenPipeline(
          gpu, m->screen, m->sky, SCENE3D_BRIGHT_FORMAT, true, true);
      m->exactAll = gpu->skyPipelines[2] != NULL;
    }
  } else if (piece >= MAKE_SPLIT && piece < MAKE_EXACT_SETTLE) {
    /* The same three sets again for each of the scene's fragment shader's
     * other builds, where it is split: a frame is drawn with all of them
     * or not at all. */
    int k = piece - MAKE_SPLIT;
    int s = k / (3 * SCENE3D_PIPELINE_COUNT);
    int set = k / SCENE3D_PIPELINE_COUNT % 3;
    uint32_t i = (uint32_t)(k % SCENE3D_PIPELINE_COUNT);
    if (s + 1 < gpu->splits) {
      SDL_GPUGraphicsPipeline **made = &gpu->splitPipelines[s][set][i];
      if (set == 0 && m->ok) {
        *made = scene3dCreatePipeline(gpu, m->vertex, m->splitFragment[s], i,
                                      false, SCENE3D_COLOUR_FORMAT, false,
                                      false);
        m->ok = *made != NULL;
      } else if (set == 1 && brightOn) {
        *made = scene3dCreatePipeline(gpu, m->vertex, m->splitFragment[s], i,
                                      false, SCENE3D_BRIGHT_FORMAT, true,
                                      false);
        m->all = m->all && *made != NULL;
      } else if (set == 2 && brightOn && m->exactAll) {
        *made = scene3dCreatePipeline(gpu, m->vertex,
                                      m->splitFragmentDistance[s], i, false,
                                      SCENE3D_BRIGHT_FORMAT, true, true);
        m->exactAll = *made != NULL;
      }
    }
  } else if (piece == MAKE_EXACT_SETTLE) {
    if (brightOn && !m->exactAll) {
      for (int i = 0; i < SCENE3D_PIPELINE_COUNT; i++) {
        SDL_ReleaseGPUGraphicsPipeline(device, gpu->pipelines[2][i]);
        gpu->pipelines[2][i] = NULL;
        for (int s = 0; s < SCENE3D_SPLITS - 1; s++) {
          SDL_ReleaseGPUGraphicsPipeline(device,
                                         gpu->splitPipelines[s][2][i]);
          gpu->splitPipelines[s][2][i] = NULL;
        }
      }
      for (int i = 0; i < 2; i++) {
        SDL_ReleaseGPUGraphicsPipeline(device, gpu->thinPipelines[2][i]);
        gpu->thinPipelines[2][i] = NULL;
      }
      SDL_ReleaseGPUGraphicsPipeline(device, gpu->skyPipelines[2]);
      gpu->skyPipelines[2] = NULL;
    }
  } else if (piece == MAKE_BLOOM) {
    if (brightOn) {
      gpu->bloomPipeline = scene3dCreateScreenPipeline(
          gpu, m->screen, m->bloom, SCENE3D_BRIGHT_FORMAT, false, false);
    }
  } else if (piece == MAKE_FINAL) {
    if (brightOn) {
      gpu->finalPipeline = scene3dCreateScreenPipeline(
          gpu, m->screen, m->final, SCENE3D_COLOUR_FORMAT, false, false);
    }
  } else if (piece == MAKE_SOFT) {
    if (brightOn) {
      gpu->softPipeline = scene3dCreateScreenPipeline(
          gpu, m->screen, m->final, SCENE3D_BRIGHT_FORMAT, false, false);
    }
  } else if (piece == MAKE_CONTACT) {
    if (brightOn && m->contact != NULL) {
      gpu->contactPipeline = scene3dCreateScreenPipeline(
          gpu, m->screen, m->contact, SCENE3D_BRIGHT_FORMAT, false, false);
    }
  } else if (piece == MAKE_BRIGHT_SETTLE) {
    if (brightOn && (!m->all || gpu->bloomPipeline == NULL ||
                     gpu->finalPipeline == NULL)) {
      SDL_ReleaseGPUGraphicsPipeline(device, gpu->bloomPipeline);
      SDL_ReleaseGPUGraphicsPipeline(device, gpu->finalPipeline);
      gpu->bloomPipeline = NULL;
      gpu->finalPipeline = NULL;
    }
  } else if (piece == MAKE_SHADOW) {
    /* The shadow map: a depth image the light draws into and the frame
     * reads. Without a format that does both there are no shadows. */
    static const SDL_GPUTextureFormat shadowFormats[] = {
        SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTUREFORMAT_D16_UNORM};
    gpu->shadowFormat = SDL_GPU_TEXTUREFORMAT_INVALID;
    for (size_t i = 0; m->ok && i < SDL_arraysize(shadowFormats); i++) {
      if (SDL_GPUTextureSupportsFormat(
              device, shadowFormats[i], SDL_GPU_TEXTURETYPE_2D,
              SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET |
                  SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
        gpu->shadowFormat = shadowFormats[i];
        break;
      }
    }
    if (m->ok && gpu->shadowFormat != SDL_GPU_TEXTUREFORMAT_INVALID) {
      gpu->shadowPipeline = scene3dCreatePipeline(
          gpu, m->vertex, m->fragment, 0, true, SCENE3D_COLOUR_FORMAT, false,
          false);
    }
  } else if (piece == MAKE_CUT) {
    /* The cut mask's are extras too: without them trees are see-through
     * all the way round a tank. */
    for (int i = 0; m->ok && i < 4; i++) {
      gpu->cutPipelines[i / 2][i % 2] = scene3dCreatePipeline(
          gpu, m->vertex, m->fragment,
          (uint32_t)(i % 2) | (i / 2 == 0 ? SCENE3D_PIPELINE_CUT_TANK
                                          : SCENE3D_PIPELINE_CUT_TREE),
          false, SCENE3D_CUT_FORMAT, false, false);
    }
  } else if (piece == MAKE_CUT_LINE) {
    if (m->ok && m->screen != NULL && m->outline != NULL) {
      for (int punch = 0; punch < 2; punch++) {
        SDL_GPUGraphicsPipeline **made =
            punch ? gpu->punchPipelines : gpu->outlinePipelines;
        made[0] = scene3dCreateOutlinePipeline(
            gpu, m->screen, m->outline, SCENE3D_COLOUR_FORMAT, false, punch);
        if (brightOn) {
          made[1] = scene3dCreateOutlinePipeline(
              gpu, m->screen, m->outline, SCENE3D_BRIGHT_FORMAT, false, punch);
        }
        if (brightOn && m->exactAll) {
          made[2] = scene3dCreateOutlinePipeline(
              gpu, m->screen, m->outline, SCENE3D_BRIGHT_FORMAT, true, punch);
        }
      }
    }
  } else if (piece == MAKE_HALF) {
    makingHalf(m, brightOn);
  } else if (piece == MAKE_FINISH) {
    makingDropShaders(m);
    if (!m->ok || !makingFinish(m)) {
      scene3dGpuDestroy(m->gpu);
      m->gpu = NULL;
    }
  }
}

static Scene3dGpuMaking *makingCreate(SDL_GPUDevice *device, int msaaSamples) {
  Scene3dGpuMaking *m = SDL_calloc(1, sizeof *m);
  if (m != NULL) {
    m->device = device;
    m->msaaSamples = msaaSamples;
  }
  return m;
}

/* Lets go of m and of whatever of a drawer it made. */
static void makingFree(Scene3dGpuMaking *m) {
  if (m == NULL) {
    return;
  }
  makingDropShaders(m);
  scene3dGpuDestroy(m->gpu);
  SDL_free(m);
}

/* Makes a drawer with shaders, pipelines and samplers of its own, all at
 * once: what an entry of gShared holds for every drawer on its device.
 * made follows it, for the drawers waiting for it. */
static Scene3dGpu *scene3dGpuBuild(SDL_GPUDevice *device, int msaaSamples,
                                   SDL_AtomicInt *made) {
  Scene3dGpuMaking *m = makingCreate(device, msaaSamples);
  if (m == NULL) {
    return NULL;
  }
  while (m->next < MAKE_PIECES) {
    makingPiece(m);
    SDL_SetAtomicInt(made, m->next * 1000 / MAKE_PIECES);
  }
  Scene3dGpu *gpu = m->gpu;
  m->gpu = NULL;
  makingFree(m);
  return gpu;
}

/* What a drawer made for itself: its frames' images, buffers and lists. */
static void scene3dGpuReleaseOwn(Scene3dGpu *gpu) {
#if defined(WINBOLO_DEBUG_SWITCHES)
  SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
               "scene3d: the kept transfer buffer was given fresh storage %u "
               "times; %u small uploads had a transfer buffer of their own",
               (unsigned)gpu->stageCycles, (unsigned)gpu->stageOwn);
#endif
  scene3dVramReleaseTexture(gpu->device, gpu->groundImages);
  scene3dVramReleaseTexture(gpu->device, gpu->floodMap);
  gpu->floodMap = NULL;
  SDL_free(gpu->floodTexels);
  gpu->floodTexels = NULL;
  scene3dGpuTextureDestroy(gpu, gpu->litMap);
  scene3dGpuTextureDestroy(gpu, gpu->skyImages[0]);
  scene3dGpuTextureDestroy(gpu, gpu->skyImages[1]);
  for (int i = 0; i < SCENE3D_SHADOW_SIZES; i++) {
    scene3dVramReleaseTexture(gpu->device, gpu->shadowMaps[i]);
  }
  scene3dGpuMeshDestroy(gpu, gpu->marksMesh);
  scene3dVramReleaseBuffer(gpu->device, gpu->batchBuffer);
  scene3dVramReleaseTransfer(gpu->device, gpu->transfer);
  scene3dVramReleaseTransfer(gpu->device, gpu->batchTransfer);
  SDL_free(gpu->batchVerts);
  SDL_free(gpu->kept);
  SDL_free(gpu->halfThings);
  SDL_free(gpu->halfVeils);
  SDL_free(gpu->groups);
  SDL_free(gpu->thinned);
  SDL_free(gpu->cuts);
  SDL_free(gpu->walled);
}

/* What scene3dGpuBuild made, which an entry of gShared lends to the drawers
 * on its device. */
static void scene3dGpuReleaseBuilt(Scene3dGpu *gpu) {
  for (int i = 0; i < SCENE3D_PIPELINE_COUNT; i++) {
    SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->pipelines[0][i]);
    SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->pipelines[1][i]);
    SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->pipelines[2][i]);
    for (int s = 0; s < SCENE3D_SPLITS - 1; s++) {
      for (int set = 0; set < 3; set++) {
        SDL_ReleaseGPUGraphicsPipeline(gpu->device,
                                       gpu->splitPipelines[s][set][i]);
      }
    }
  }
  for (int i = 0; i < 2; i++) {
    SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->thinPipelines[0][i]);
    SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->thinPipelines[1][i]);
    SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->thinPipelines[2][i]);
  }
  SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->skyPipelines[0]);
  SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->skyPipelines[1]);
  SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->skyPipelines[2]);
  SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->bloomPipeline);
  SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->finalPipeline);
  SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->softPipeline);
  SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->contactPipeline);
  SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->shadowPipeline);
  for (int i = 0; i < 4; i++) {
    SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->cutPipelines[i / 2][i % 2]);
  }
  for (int i = 0; i < 3; i++) {
    SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->outlinePipelines[i]);
    SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->punchPipelines[i]);
  }
  scene3dHalfRelease(gpu);
  SDL_ReleaseGPUSampler(gpu->device, gpu->samplerNearest);
  SDL_ReleaseGPUSampler(gpu->device, gpu->samplerLinear);
  SDL_ReleaseGPUSampler(gpu->device, gpu->samplerAtlas);
  SDL_ReleaseGPUSampler(gpu->device, gpu->samplerModel);
  scene3dVramReleaseTexture(gpu->device, gpu->white);
  scene3dVramReleaseTexture(gpu->device, gpu->groundNone);
}

/* ---- what the drawers on one device share ---- */

/* The shaders' pipelines, samplers and white textures of one device for one
 * sample count, made once and lent to every drawer on it: they take seconds
 * to make on some drivers and are the same for all. An entry's set is a
 * Scene3dGpu from scene3dGpuBuild or a making, which owns them. Each entry
 * is held by its drawers and goes with the last of them, unless its device
 * is kept (scene3dGpuKeepShared), when it stays for the next. Whoever finds
 * no entry registers one and makes the set; everyone else waits for that
 * making, a drawer on its own thread and the game's preparation in short
 * waits (scene3d_shared_table.h), so a set is never made twice. */
static Scene3dSharedTable gShared;

/* The modes of a Scene3dGpuMaking. */
#define MAKING_BUILD 0
#define MAKING_WAIT  1

static void scene3dSharedFree(Scene3dSharedEntry *s) {
  if (s == NULL) {
    return;
  }
  Scene3dGpu *built = s->built;
  if (built != NULL) {
    SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
                 "scene3d: the device's shared pipelines let go of");
    scene3dGpuReleaseOwn(built);
    scene3dGpuReleaseBuilt(built);
    SDL_free(built);
  }
  SDL_free(s);
}

/* The entry for device and msaaSamples with one more holder, made here
 * where nobody has made or is making it; a making under way on another
 * thread is waited for. NULL where it cannot be made. */
static Scene3dSharedEntry *scene3dSharedHold(SDL_GPUDevice *device,
                                             int msaaSamples) {
  bool build = false;
  Scene3dSharedEntry *s =
      scene3dSharedTableHold(&gShared, device, msaaSamples, &build);
  if (s == NULL || !build) {
    return s;
  }
  Uint64 began = SDL_GetTicksNS();
  Scene3dGpu *built = scene3dGpuBuild(device, msaaSamples, &s->made);
  if (built != NULL) {
    SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
                 "scene3d: the device's pipelines made in %.1f ms",
                 (double)(SDL_GetTicksNS() - began) / 1.0e6);
  }
  scene3dSharedTablePublish(&gShared, s, built, true);
  if (built == NULL) {
    (void)scene3dSharedTableLetGo(&gShared, s);
    return NULL;
  }
  return s;
}

static void scene3dSharedLetGo(Scene3dSharedEntry *s) {
  scene3dSharedFree(scene3dSharedTableLetGo(&gShared, s));
}

void scene3dGpuKeepShared(SDL_GPUDevice *device, bool keep) {
  Scene3dSharedEntry *idle[SCENE3D_SHARED_KEPT_MAX];
  if (device == NULL) {
    return;
  }
  int count = scene3dSharedTableKeep(&gShared, device, keep, idle,
                                     SCENE3D_SHARED_KEPT_MAX);
  for (int i = 0; i < count; i++) {
    scene3dSharedFree(idle[i]);
  }
}

bool scene3dGpuSharedMade(SDL_GPUDevice *device, int msaaSamples) {
  return device != NULL &&
         scene3dSharedTableMade(&gShared, device, msaaSamples);
}

bool scene3dGpuSharedBuilding(SDL_GPUDevice *device, int msaaSamples) {
  return device != NULL &&
         scene3dSharedTableBuilding(&gShared, device, msaaSamples);
}

/* Registers m's making in the table, or finds another under way to wait
 * for: false where they are made already, or with no memory. */
static bool makingClaim(Scene3dGpuMaking *m) {
  Scene3dSharedEntry *e = NULL;
  int answer = scene3dSharedTableClaim(&gShared, m->device, m->msaaSamples, &e);
  m->entry = e;
  m->there = false;
  if (answer == SCENE3D_SHARED_BUILD) {
    m->mode = MAKING_BUILD;
    return true;
  }
  if (answer == SCENE3D_SHARED_WAIT) {
    m->mode = MAKING_WAIT;
    SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
                 "scene3d: the device's pipelines are being made by another "
                 "drawer; waiting for those");
    return true;
  }
  return false;
}

Scene3dGpuMaking *scene3dGpuMakingBegin(SDL_GPUDevice *device,
                                        int msaaSamples) {
  if (device == NULL) {
    return NULL;
  }
  Scene3dGpuMaking *m = makingCreate(device, msaaSamples);
  if (m == NULL) {
    return NULL;
  }
  if (!makingClaim(m)) {
    makingFree(m);
    return NULL;
  }
  return m;
}

/* The longest a waiting making waits in one Step, so that its thread can be
 * stopped. */
#define MAKING_WAIT_MS 20

bool scene3dGpuMakingStep(Scene3dGpuMaking *m, uint64_t budgetNs) {
  if (m == NULL) {
    return true;
  }
  if (m->next >= MAKE_PIECES) {
    return true;
  }
  Uint64 began = SDL_GetTicksNS();
  if (m->mode == MAKING_WAIT) {
    Sint32 ms = (Sint32)SDL_min(budgetNs / 1000000u, (uint64_t)MAKING_WAIT_MS);
    int answer = scene3dSharedTableWait(&gShared, m->entry, ms > 0 ? ms
                                                                : MAKING_WAIT_MS);
    if (answer == SCENE3D_SHARED_WAITING) {
      return false;
    }
    (void)scene3dSharedTableLetGo(&gShared, m->entry);
    m->entry = NULL;
    if (answer == SCENE3D_SHARED_DROPPED) {
      /* Its maker gave up: made here instead, unless another drawer has
         started on it meanwhile. */
      if (makingClaim(m)) {
        return false;
      }
      answer = scene3dSharedTableMade(&gShared, m->device, m->msaaSamples)
                   ? SCENE3D_SHARED_THERE
                   : SCENE3D_SHARED_FAILED;
    }
    m->there = answer == SCENE3D_SHARED_THERE;
    m->next = MAKE_PIECES;
    return true;
  }
  do {
    makingPiece(m);
  } while (m->next < MAKE_PIECES && SDL_GetTicksNS() - began < budgetNs);
  SDL_SetAtomicInt(&m->entry->made, m->next * 1000 / MAKE_PIECES);
  m->workNs += SDL_GetTicksNS() - began;
  m->calls++;
  return m->next >= MAKE_PIECES;
}

float scene3dGpuMakingDone(const Scene3dGpuMaking *m) {
  if (m == NULL) {
    return 1.0f;
  }
  if (m->mode == MAKING_WAIT && m->entry != NULL) {
    /* How far the other drawer's making has got. */
    return (float)SDL_GetAtomicInt(&m->entry->made) / 1000.0f;
  }
  return (float)m->next / (float)MAKE_PIECES;
}

bool scene3dGpuMakingEnd(Scene3dGpuMaking *m) {
  bool there;
  if (m == NULL) {
    return false;
  }
  if (m->mode == MAKING_WAIT) {
    /* Stopped while waiting, or after: the other making carries on. */
    if (m->entry != NULL) {
      (void)scene3dSharedTableLetGo(&gShared, m->entry);
    }
    there = m->there;
    makingFree(m);
    return there;
  }
  if (m->next < MAKE_PIECES || m->gpu == NULL) {
    /* Let go of before it finished, which a drawer waiting for it makes
       itself instead; or it could not be made. */
    scene3dSharedTablePublish(&gShared, m->entry, NULL, m->next >= MAKE_PIECES);
    makingFree(m);
    return false;
  }
  /* Held by no drawer yet: the first drawer made takes it, and a kept
     device keeps it until then. */
  SDL_LogDebug(SDL_LOG_CATEGORY_RENDER,
               "scene3d: the device's pipelines made in %.1f ms over %d "
               "frames",
               (double)m->workNs / 1.0e6, m->calls);
  scene3dSharedTablePublish(&gShared, m->entry, m->gpu, true);
  m->gpu = NULL;
  makingFree(m);
  return true;
}

Scene3dGpu *scene3dGpuCreate(SDL_GPUDevice *device, int msaaSamples) {
  if (device == NULL) {
    return NULL;
  }
  Scene3dSharedEntry *s = scene3dSharedHold(device, msaaSamples);
  if (s == NULL) {
    return NULL;
  }
  Scene3dGpu *gpu = SDL_calloc(1, sizeof *gpu);
  if (gpu == NULL) {
    scene3dSharedLetGo(s);
    return NULL;
  }
  const Scene3dGpu *built = (const Scene3dGpu *)s->built;
  gpu->device = device;
  gpu->shared = s;
  SDL_memcpy(gpu->pipelines, built->pipelines, sizeof gpu->pipelines);
  gpu->splits = built->splits;
  SDL_memcpy(gpu->splitPipelines, built->splitPipelines,
             sizeof gpu->splitPipelines);
  SDL_memcpy(gpu->skyPipelines, built->skyPipelines, sizeof gpu->skyPipelines);
  gpu->bloomPipeline = built->bloomPipeline;
  gpu->finalPipeline = built->finalPipeline;
  gpu->softPipeline = built->softPipeline;
  gpu->contactPipeline = built->contactPipeline;
  SDL_memcpy(gpu->thinPipelines, built->thinPipelines,
             sizeof gpu->thinPipelines);
  SDL_memcpy(gpu->cutPipelines, built->cutPipelines,
             sizeof gpu->cutPipelines);
  SDL_memcpy(gpu->outlinePipelines, built->outlinePipelines,
             sizeof gpu->outlinePipelines);
  SDL_memcpy(gpu->punchPipelines, built->punchPipelines,
             sizeof gpu->punchPipelines);
  gpu->halfOn = built->halfOn;
  gpu->halfDistancePipeline = built->halfDistancePipeline;
  SDL_memcpy(gpu->halfLobePipelines, built->halfLobePipelines,
             sizeof gpu->halfLobePipelines);
  SDL_memcpy(gpu->halfLayPipelines, built->halfLayPipelines,
             sizeof gpu->halfLayPipelines);
  gpu->shadowPipeline = built->shadowPipeline;
  gpu->samplerNearest = built->samplerNearest;
  gpu->samplerLinear = built->samplerLinear;
  gpu->samplerAtlas = built->samplerAtlas;
  gpu->samplerModel = built->samplerModel;
  gpu->white = built->white;
  gpu->groundNone = built->groundNone;
  gpu->shadowFormat = built->shadowFormat;
  gpu->depthFormat = built->depthFormat;
  gpu->sampleCount = built->sampleCount;
  gpu->forcedQuality = built->forcedQuality;
  for (int i = 0; i < SCENE3D_GPU_SURFACE_ROWS * 4; i++) {
    gpu->groundLayer[i / 4][i % 4] = -1.0f;
  }
  /* WINBOLO_DEBUG_GPU_LOSE=n, in a build with debug switches: after n frames
   * handed over, every later one is taken as failed, as on a lost device. */
  const char *lose = debugSwitchGet("WINBOLO_DEBUG_GPU_LOSE");
  scene3dLossInit(&gpu->loss, scene3dLossAfterFromText(lose));
  return gpu;
}

bool scene3dGpuLost(const Scene3dGpu *gpu) {
  return gpu != NULL &&
         (gpu->loss.lost || scene3dSharedEntryLost(gpu->shared));
}

/* Counts the end of a frame, handed over or not; once the device is taken as
 * lost it is said once in the log, and marked so in what the drawers on the
 * device share, so that the others stop at once too. Returns whether it
 * counts as handed over. */
static bool scene3dGpuCountFrame(Scene3dGpu *gpu, bool ok) {
  bool wasLost = gpu->loss.lost;
  ok = scene3dLossFrame(&gpu->loss, ok, SDL_GetTicks());
  if (gpu->loss.lost && !wasLost) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER,
                 "scene3d: the GPU device looks lost: %d frames running over "
                 "%.1f s could not be handed to it; the 3D views on it stop "
                 "drawing",
                 gpu->loss.run,
                 (double)(SDL_GetTicks() - gpu->loss.firstMs) / 1000.0);
    scene3dSharedTableMarkLost(&gShared, gpu->device);
  }
  return ok;
}

void scene3dGpuDestroy(Scene3dGpu *gpu) {
  if (gpu == NULL) {
    return;
  }
  scene3dGpuReleaseOwn(gpu);
  if (gpu->shared != NULL) {
    scene3dSharedLetGo(gpu->shared);
  } else {
    scene3dGpuReleaseBuilt(gpu);
  }
  SDL_free(gpu);
}

Scene3dVramKind scene3dGpuVramUse(Scene3dGpu *gpu, Scene3dVramKind kind) {
  if (gpu == NULL) {
    return SCENE3D_VRAM_OTHER;
  }
  Scene3dVramKind was = gpu->vramKind;
  gpu->vramKind = kind;
  return was;
}

int scene3dGpuSamples(const Scene3dGpu *gpu) {
  return gpu != NULL ? scene3dSampleCountNumber(gpu->sampleCount) : 1;
}

void scene3dGpuSetShadowSideMost(Scene3dGpu *gpu, uint32_t most) {
  if (gpu != NULL) {
    gpu->shadowSideMost = most;
  }
}

uint32_t scene3dGpuForcedQuality(const Scene3dGpu *gpu) {
  return gpu != NULL ? gpu->forcedQuality : SCENE3D_QUALITY_DEFAULT;
}

/* Makes one of a mesh's two buffers again, `size` bytes, in place of the
 * one it had. */
static bool scene3dMeshBufferMake(Scene3dGpu *gpu, SDL_GPUBuffer **buffer,
                                  Uint32 *capacity, Uint32 size,
                                  SDL_GPUBufferUsageFlags usage,
                                  Scene3dVramKind kind) {
  SDL_GPUBufferCreateInfo info;
  SDL_zero(info);
  info.usage = usage;
  info.size = size;
  SDL_GPUBuffer *grown = scene3dVramCreateBuffer(gpu->device, &info, kind);
  if (grown == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: mesh buffer: %s",
                 SDL_GetError());
    return false;
  }
  gpu->buffersMade++;
  /* A frame already submitted keeps the old buffer alive until it is done. */
  scene3dVramReleaseBuffer(gpu->device, *buffer);
  *buffer = grown;
  *capacity = info.size;
  return true;
}

/* Makes one of a mesh's two buffers at least `needed` bytes, with room to
 * grow so a mesh that gains a few triangles does not reallocate each time. */
static bool scene3dMeshReserve(Scene3dGpu *gpu, SDL_GPUBuffer **buffer,
                               Uint32 *capacity, Uint32 needed,
                               SDL_GPUBufferUsageFlags usage,
                               Scene3dVramKind kind) {
  if (needed <= *capacity) {
    return true;
  }
  return scene3dMeshBufferMake(gpu, buffer, capacity, needed + needed / 4,
                               usage, kind);
}

/* Makes the marks' buffers the size of the most the entity builder says its
 * mesh can have, when that is not what they were last made for: once for a
 * quality, not again as marks are added. A mesh that is somehow larger
 * still grows them as any other mesh's are grown. */
static void scene3dMarksBuffersSize(Scene3dGpu *gpu, Scene3dGpuMesh *mesh) {
  uint32_t verts = 0, indices = 0;
  scene3dEntitiesMarksMostIn(gpu->entities, &verts, &indices);
  if (verts == 0 || indices == 0 ||
      (verts == gpu->marksMostVerts && indices == gpu->marksMostIndices)) {
    return;
  }
  mesh->indexCount = 0;
  if (scene3dMeshBufferMake(gpu, &mesh->vertexBuffer, &mesh->vertexBytes,
                            verts * (Uint32)sizeof(Scene3dVertex),
                            SDL_GPU_BUFFERUSAGE_VERTEX, mesh->vramKind) &&
      scene3dMeshBufferMake(gpu, &mesh->indexBuffer, &mesh->indexBytes,
                            indices * (Uint32)sizeof(uint32_t),
                            SDL_GPU_BUFFERUSAGE_INDEX, mesh->vramKind)) {
    gpu->marksMostVerts = verts;
    gpu->marksMostIndices = indices;
  }
}

/* Six kinds of triangle, each kept together in the order the mesh has them:
 * detail drawn only from close by, one part for each cell of the grid; solid
 * ground too level to cast a shadow; everything else solid; what stands in
 * for the detail, the spare part of it last; and the see-through ones. */
enum {
  MESH_KIND_LEVEL = SCENE3D_DETAIL_PARTS,
  MESH_KIND_CASTER,
  MESH_KIND_SIMPLE,
  MESH_KIND_SPARE,
  MESH_KIND_SOFT,
  MESH_KIND_COUNT
};

struct Scene3dGpuMeshOrder {
  bool           empty;   /* nothing to draw: the rest is not filled in */
  uint32_t      *ordered; /* the indices in the order they are kept */
  Uint32         ends[MESH_KIND_COUNT];
  Uint32         total;
  float          detailCentre[SCENE3D_DETAIL_PARTS][3];
  float          detailRadius[SCENE3D_DETAIL_PARTS];
  float          centre[3];
  float          radius;
  bool           trees;
  Scene3dVertex *soft;    /* as Scene3dGpuMesh.soft */
  Uint32         softCount;
  bool           softUv;
  float          lobes;   /* as Scene3dGpuMesh.lobes */
};

void scene3dGpuMeshOrderFree(Scene3dGpuMeshOrder *order) {
  if (order == NULL) {
    return;
  }
  SDL_free(order->ordered);
  SDL_free(order->soft);
  SDL_free(order);
}

/* Whether a vertex is ground or swamp beside water at ultra quality, which
 * carries in tag[1] how far it stands over that water: from 1 to 3, plus 4
 * by the sea (shoreAbove in scene3d_ground.c). Level ground like that casts
 * on nothing but itself, as level ground that carries nothing. */
#define SCENE3D_SHORE_LEAST 1.0f
#define SCENE3D_SHORE_MOST  7.0f
static bool scene3dVertexShore(const Scene3dVertex *v) {
  return (v->tag[0] == SCENE3D_MATERIAL_GROUND ||
          v->tag[0] == SCENE3D_MATERIAL_SWAMP) &&
         v->tag[1] >= SCENE3D_SHORE_LEAST - 0.01f &&
         v->tag[1] <= SCENE3D_SHORE_MOST + 0.01f;
}

/* Whether a vertex is a river's bed of dirt (SCENE3D_BED_DIRT, less the
 * deep sea's share), which is level ground as one that carries nothing is;
 * or ground or a dot under the deep sea marked for WaterAbsorption
 * (SCENE3D_BED_SEA), which is too. */
static bool scene3dVertexBedDirt(const Scene3dVertex *v) {
  if (v->tag[0] == SCENE3D_MATERIAL_GROUND &&
      v->tag[1] <= SCENE3D_BED_DIRT + 0.01f &&
      v->tag[1] >= SCENE3D_BED_DIRT - 1.01f) {
    return true;
  }
  return v->tag[0] < SCENE3D_MATERIAL_GLOW &&
         v->tag[1] < SCENE3D_BED_SEA + 0.01f &&
         v->tag[1] >= SCENE3D_BED_SEA - 1.01f;
}

/* Fills in an order for a mesh with something in it. False where memory ran
 * out. */
static bool scene3dMeshOrderFill(Scene3dGpuMeshOrder *o,
                                 const Scene3dMesh *mesh) {
  Uint32 indexBytes = mesh->indexCount * (Uint32)sizeof(uint32_t);
  /* The mesh's box, for the ball round it and for the grid its detail is
   * kept in. */
  float lo[3], hi[3];
  for (int k = 0; k < 3; k++) {
    lo[k] = hi[k] = mesh->verts[0].pos[k];
  }
  for (Uint32 i = 1; i < mesh->vertCount; i++) {
    for (int k = 0; k < 3; k++) {
      float v = mesh->verts[i].pos[k];
      if (v < lo[k]) lo[k] = v;
      if (v > hi[k]) hi[k] = v;
    }
  }
  /* A soft lobe reaches its radius round its middle, which is lifted. */
  for (Uint32 i = 0; i < mesh->vertCount; i++) {
    const Scene3dVertex *v = &mesh->verts[i];
    if (SCENE3D_VERTEX_NAMED(v) && v->tag[0] == SCENE3D_MATERIAL_SOFT) {
      float r = v->normal[2];
      for (int k = 0; k < 3; k++) {
        float at = v->pos[k] + (k == 1 ? v->uv[1] : 0.0f);
        if (at - r < lo[k]) lo[k] = at - r;
        if (at + r > hi[k]) hi[k] = at + r;
      }
    }
  }
  /* Ground here is a triangle whose vertices name their material in their
   * tag; it casts when it is steeper than the sun is ever likely to be
   * high. */
  uint32_t *ordered = SDL_malloc(indexBytes);
  uint8_t *kinds = SDL_malloc(mesh->indexCount / 3 + 1);
  if (ordered == NULL || kinds == NULL) {
    SDL_free(ordered);
    SDL_free(kinds);
    return false;
  }
  Uint32 total = 0;
  float cellLo[SCENE3D_DETAIL_PARTS][3], cellHi[SCENE3D_DETAIL_PARTS][3];
  bool cellUsed[SCENE3D_DETAIL_PARTS];
  SDL_zeroa(cellUsed);
  /* Leaves are detail only in a mesh that has something to stand in for
   * them. */
  bool standIns = false, trees = false;
  for (Uint32 i = 0; i < mesh->vertCount; i++) {
    float material = SCENE3D_VERTEX_MATERIAL(mesh->verts[i].tag[0]);
    if (!SCENE3D_VERTEX_NAMED(&mesh->verts[i])) {
      continue;
    }
    standIns = standIns || material == SCENE3D_MATERIAL_LEAVES_FAR;
    trees = trees || material == SCENE3D_MATERIAL_LEAVES ||
            material == SCENE3D_MATERIAL_LEAVES_FAR ||
            material == SCENE3D_MATERIAL_CANOPY;
  }
  o->trees = trees;
  float cellW = (hi[0] - lo[0]) / (float)SCENE3D_DETAIL_ACROSS;
  float cellD = (hi[2] - lo[2]) / (float)SCENE3D_DETAIL_ACROSS;
  for (Uint32 i = 0; i + 2 < mesh->indexCount; i += 3) {
    const uint32_t *t = &mesh->indices[i];
    int kind = MESH_KIND_CASTER;
    if (t[0] >= mesh->vertCount || t[1] >= mesh->vertCount ||
        t[2] >= mesh->vertCount) {
      kinds[i / 3] = (uint8_t)MESH_KIND_COUNT;
      continue;
    }
    const Scene3dVertex *v0 = &mesh->verts[t[0]], *v1 = &mesh->verts[t[1]],
                        *v2 = &mesh->verts[t[2]];
    /* Its first corner as it would be if it did not turn with a turret:
       a turret's level parts are kept with the rest as they were built. */
    Scene3dVertex plain;
    scene3dVertexUnmarked(v0, &plain);
    if (scene3dVertexSeeThrough(v0) || scene3dVertexSeeThrough(v1) ||
        scene3dVertexSeeThrough(v2)) {
      kind = MESH_KIND_SOFT;
    } else if (SCENE3D_VERTEX_NAMED(v0) &&
               SCENE3D_VERTEX_MATERIAL(v0->tag[0]) == SCENE3D_MATERIAL_CANOPY &&
               v0->tag[1] >= SCENE3D_CARRY_NO_SHADOW - 0.5f) {
      /* The middle of a forest casts on nothing but itself: drawn with the
         level ground, which is not in the shadow map. */
      kind = MESH_KIND_LEVEL;
    } else if (SCENE3D_VERTEX_NAMED(v0) &&
               (SCENE3D_VERTEX_MATERIAL(v0->tag[0]) == SCENE3D_MATERIAL_TUFT ||
                (standIns && SCENE3D_VERTEX_MATERIAL(v0->tag[0]) ==
                                SCENE3D_MATERIAL_LEAVES))) {
      int cx = cellW > 1e-6f ? (int)((v0->pos[0] - lo[0]) / cellW) : 0;
      int cz = cellD > 1e-6f ? (int)((v0->pos[2] - lo[2]) / cellD) : 0;
      if (cx < 0) cx = 0;
      if (cz < 0) cz = 0;
      if (cx >= SCENE3D_DETAIL_ACROSS) cx = SCENE3D_DETAIL_ACROSS - 1;
      if (cz >= SCENE3D_DETAIL_ACROSS) cz = SCENE3D_DETAIL_ACROSS - 1;
      kind = cz * SCENE3D_DETAIL_ACROSS + cx +
             (SCENE3D_VERTEX_MATERIAL(v0->tag[0]) == SCENE3D_MATERIAL_TUFT
                  ? 0
                  : SCENE3D_DETAIL_CELLS);
      for (int corner = 0; corner < 3; corner++) {
        const float *p = mesh->verts[t[corner]].pos;
        for (int k = 0; k < 3; k++) {
          if (!cellUsed[kind] || p[k] < cellLo[kind][k]) cellLo[kind][k] = p[k];
          if (!cellUsed[kind] || p[k] > cellHi[kind][k]) cellHi[kind][k] = p[k];
        }
        cellUsed[kind] = true;
      }
    } else if (SCENE3D_VERTEX_NAMED(v0) &&
               SCENE3D_VERTEX_MATERIAL(v0->tag[0]) ==
                   SCENE3D_MATERIAL_LEAVES_FAR) {
      kind = v0->tag[1] >= SCENE3D_CARRY_SPARE - 0.5f ? MESH_KIND_SPARE
                                                      : MESH_KIND_SIMPLE;
    } else if (SCENE3D_VERTEX_NAMED(&plain) &&
               ((plain.tag[1] == 0.0f && plain.tag[0] < SCENE3D_MATERIAL_GLOW) ||
                scene3dVertexShore(&plain) || scene3dVertexBedDirt(&plain))) {
      float e1[3], e2[3];
      for (int k = 0; k < 3; k++) {
        e1[k] = v1->pos[k] - v0->pos[k];
        e2[k] = v2->pos[k] - v0->pos[k];
      }
      float nx = e1[1] * e2[2] - e1[2] * e2[1];
      float ny = e1[2] * e2[0] - e1[0] * e2[2];
      float nz = e1[0] * e2[1] - e1[1] * e2[0];
      if (ny > 0.0f && ny * ny > 0.5f * (nx * nx + ny * ny + nz * nz)) {
        kind = MESH_KIND_LEVEL;
      }
    }
    kinds[i / 3] = (uint8_t)kind;
  }
  for (int pass = 0; pass < MESH_KIND_COUNT; pass++) {
    for (Uint32 i = 0; i + 2 < mesh->indexCount; i += 3) {
      if (kinds[i / 3] == pass) {
        ordered[total++] = mesh->indices[i];
        ordered[total++] = mesh->indices[i + 1];
        ordered[total++] = mesh->indices[i + 2];
      }
    }
    o->ends[pass] = total;
  }
  SDL_free(kinds);
  for (int cell = 0; cell < SCENE3D_DETAIL_PARTS; cell++) {
    float square = 0.0f;
    for (int k = 0; k < 3; k++) {
      float a = cellUsed[cell] ? cellLo[cell][k] : 0.0f;
      float b = cellUsed[cell] ? cellHi[cell][k] : 0.0f;
      o->detailCentre[cell][k] = (a + b) * 0.5f;
      square += (b - a) * (b - a) * 0.25f;
    }
    o->detailRadius[cell] = SDL_sqrtf(square);
  }
  o->ordered = ordered;
  o->total = total;
  /* Whether everything see-through in it is soft lobes, and how thick the
   * thickest is. */
  o->lobes = 0.0f;
  for (Uint32 i = o->ends[MESH_KIND_SPARE]; i < total; i++) {
    const Scene3dVertex *v = &mesh->verts[ordered[i]];
    if (!SCENE3D_VERTEX_NAMED(v) || v->tag[0] != SCENE3D_MATERIAL_SOFT) {
      o->lobes = 0.0f;
      break;
    }
    o->lobes = SDL_max(o->lobes, (float)v->rgba[3] / 255.0f);
  }
  /* A copy of the see-through triangles for batching. */
  o->soft = NULL;
  o->softCount = 0;
  o->softUv = false;
  {
    Uint32 softIndices = total - o->ends[MESH_KIND_SPARE];
    /* Kept up to ultra quality's limit; a frame at any other quality
     * batches only those within its own (scene3dBatches). */
    bool still = softIndices > 0 &&
                 softIndices <= SCENE3D_BATCH_TRIANGLES_ULTRA * 3u;
    for (Uint32 i = o->ends[MESH_KIND_SPARE]; still && i < total; i++) {
      const Scene3dVertex *v = &mesh->verts[ordered[i]];
      /* Tracks, leaves, cloth, a gun and a bow wave are moved by the
       * vertex shader with the draw's own motion. */
      still = !(SCENE3D_VERTEX_NAMED(v) &&
                v->tag[0] >= SCENE3D_MATERIAL_TRACK &&
                v->tag[0] != SCENE3D_MATERIAL_FACING &&
                v->tag[0] != SCENE3D_MATERIAL_FOAM &&
                v->tag[0] != SCENE3D_MATERIAL_SOFT);
    }
    if (still) {
      o->soft = SDL_malloc(softIndices * sizeof(Scene3dVertex));
      if (o->soft != NULL) {
        for (Uint32 i = 0; i < softIndices; i++) {
          o->soft[i] = mesh->verts[ordered[o->ends[MESH_KIND_SPARE] + i]];
          o->softUv = o->softUv || o->soft[i].uv[0] > -0.5f;
        }
        o->softCount = softIndices;
      }
    }
  }
  float square = 0.0f;
  for (int k = 0; k < 3; k++) {
    o->centre[k] = (lo[k] + hi[k]) * 0.5f;
    square += (hi[k] - lo[k]) * (hi[k] - lo[k]) * 0.25f;
  }
  o->radius = SDL_sqrtf(square);
  return true;
}

Scene3dGpuMeshOrder *scene3dGpuMeshOrderMake(const Scene3dMesh *mesh) {
  if (mesh == NULL) {
    return NULL;
  }
  Scene3dGpuMeshOrder *o = SDL_calloc(1, sizeof *o);
  if (o == NULL) {
    return NULL;
  }
  o->empty = mesh->vertCount == 0 || mesh->indexCount == 0;
  if (!o->empty && !scene3dMeshOrderFill(o, mesh)) {
    SDL_free(o);
    return NULL;
  }
  return o;
}

/* Copies a mesh to the GPU in its order, recording the copies into `into`,
 * or handing them to the GPU by themselves for NULL. */
static bool scene3dMeshSend(Scene3dGpu *gpu, Scene3dGpuMesh *gpuMesh,
                            const Scene3dMesh *mesh, Scene3dGpuMeshOrder *o,
                            SDL_GPUCommandBuffer *into) {
  gpuMesh->indexCount = 0;
  if (mesh->vertCount == 0 || mesh->indexCount == 0) {
    return true;
  }
  Uint32 vertexBytes = mesh->vertCount * (Uint32)sizeof(Scene3dVertex);
  Uint32 indexBytes = mesh->indexCount * (Uint32)sizeof(uint32_t);
  if (!scene3dMeshReserve(gpu, &gpuMesh->vertexBuffer, &gpuMesh->vertexBytes,
                          vertexBytes, SDL_GPU_BUFFERUSAGE_VERTEX,
                          gpuMesh->vramKind) ||
      !scene3dMeshReserve(gpu, &gpuMesh->indexBuffer, &gpuMesh->indexBytes,
                          indexBytes, SDL_GPU_BUFFERUSAGE_INDEX,
                          gpuMesh->vramKind)) {
    return false;
  }
  if (o == NULL || o->empty) {
    return false;
  }
  gpuMesh->trees = o->trees;
  for (int cell = 0; cell < SCENE3D_DETAIL_PARTS; cell++) {
    gpuMesh->detailEnd[cell] = o->ends[cell];
    for (int k = 0; k < 3; k++) {
      gpuMesh->detailCentre[cell][k] = o->detailCentre[cell][k];
    }
    gpuMesh->detailRadius[cell] = o->detailRadius[cell];
  }
  bool ok = scene3dUpload(gpu, mesh->verts, vertexBytes, gpuMesh->vertexBuffer,
                          NULL, 0, 0, 0, into) &&
            scene3dUpload(gpu, o->ordered, o->total * (Uint32)sizeof(uint32_t),
                          gpuMesh->indexBuffer, NULL, 0, 0, 0, into);
  if (!ok) {
    return false;
  }
  SDL_free(gpuMesh->soft);
  gpuMesh->soft = o->soft;
  gpuMesh->softCount = o->softCount;
  gpuMesh->softUv = o->softUv;
  gpuMesh->lobes = o->lobes;
  o->soft = NULL;
  Uint32 total = o->total;
  const Uint32 *ends = o->ends;
  gpuMesh->indexCount = total;
  gpuMesh->detailCount = ends[SCENE3D_DETAIL_PARTS - 1];
  gpuMesh->levelCount = ends[MESH_KIND_LEVEL] - ends[SCENE3D_DETAIL_PARTS - 1];
  gpuMesh->casterCount = ends[MESH_KIND_CASTER] - ends[MESH_KIND_LEVEL];
  gpuMesh->simpleCount = ends[MESH_KIND_SPARE] - ends[MESH_KIND_CASTER];
  gpuMesh->simpleSpare = ends[MESH_KIND_SPARE] - ends[MESH_KIND_SIMPLE];
  gpuMesh->solidCount = ends[MESH_KIND_SPARE];
  for (int k = 0; k < 3; k++) {
    gpuMesh->centre[k] = o->centre[k];
  }
  gpuMesh->radius = o->radius;
  return true;
}

/* scene3dGpuMeshUpdate with its copies recorded into `into`, or handed to the
 * GPU by themselves for NULL, and with an order made from the mesh, or NULL
 * to make it here. The order is freed. */
static bool scene3dMeshUpload(Scene3dGpu *gpu, Scene3dGpuMesh *gpuMesh,
                              const Scene3dMesh *mesh,
                              Scene3dGpuMeshOrder *order,
                              SDL_GPUCommandBuffer *into) {
  if (gpu == NULL || gpuMesh == NULL || mesh == NULL) {
    scene3dGpuMeshOrderFree(order);
    return false;
  }
  bool ok;
  if (mesh->vertCount == 0 || mesh->indexCount == 0) {
    ok = scene3dMeshSend(gpu, gpuMesh, mesh, NULL, into);
  } else if (order != NULL) {
    ok = scene3dMeshSend(gpu, gpuMesh, mesh, order, into);
  } else {
    /* As made on another thread, but here; the buffers are made ready
     * before the mesh is worked out. */
    Uint32 vertexBytes = mesh->vertCount * (Uint32)sizeof(Scene3dVertex);
    Uint32 indexBytes = mesh->indexCount * (Uint32)sizeof(uint32_t);
    gpuMesh->indexCount = 0;
    ok = scene3dMeshReserve(gpu, &gpuMesh->vertexBuffer,
                            &gpuMesh->vertexBytes, vertexBytes,
                            SDL_GPU_BUFFERUSAGE_VERTEX, gpuMesh->vramKind) &&
         scene3dMeshReserve(gpu, &gpuMesh->indexBuffer, &gpuMesh->indexBytes,
                            indexBytes, SDL_GPU_BUFFERUSAGE_INDEX,
                            gpuMesh->vramKind);
    if (ok) {
      order = scene3dGpuMeshOrderMake(mesh);
      ok = order != NULL && scene3dMeshSend(gpu, gpuMesh, mesh, order, into);
    }
  }
  scene3dGpuMeshOrderFree(order);
  return ok;
}

bool scene3dGpuMeshUpdate(Scene3dGpu *gpu, Scene3dGpuMesh *gpuMesh,
                          const Scene3dMesh *mesh) {
  return scene3dMeshUpload(gpu, gpuMesh, mesh, NULL,
                           gpu != NULL ? scene3dUploadInto(gpu) : NULL);
}

bool scene3dGpuMeshUpdateOrdered(Scene3dGpu *gpu, Scene3dGpuMesh *gpuMesh,
                                 const Scene3dMesh *mesh,
                                 Scene3dGpuMeshOrder *order) {
  return scene3dMeshUpload(gpu, gpuMesh, mesh, order,
                           gpu != NULL ? scene3dUploadInto(gpu) : NULL);
}

Scene3dGpuMesh *scene3dGpuMeshCreateOrdered(Scene3dGpu *gpu,
                                            const Scene3dMesh *mesh,
                                            Scene3dGpuMeshOrder *order) {
  if (gpu == NULL || mesh == NULL) {
    scene3dGpuMeshOrderFree(order);
    return NULL;
  }
  Scene3dGpuMesh *gpuMesh = SDL_calloc(1, sizeof *gpuMesh);
  if (gpuMesh == NULL) {
    scene3dGpuMeshOrderFree(order);
    return NULL;
  }
  gpuMesh->vramKind = gpu->vramKind;
  if (!scene3dGpuMeshUpdateOrdered(gpu, gpuMesh, mesh, order)) {
    scene3dGpuMeshDestroy(gpu, gpuMesh);
    return NULL;
  }
  return gpuMesh;
}

Scene3dGpuMesh *scene3dGpuMeshCreate(Scene3dGpu *gpu, const Scene3dMesh *mesh) {
  if (gpu == NULL || mesh == NULL) {
    return NULL;
  }
  Scene3dGpuMesh *gpuMesh = SDL_calloc(1, sizeof *gpuMesh);
  if (gpuMesh == NULL) {
    return NULL;
  }
  gpuMesh->vramKind = gpu->vramKind;
  if (!scene3dGpuMeshUpdate(gpu, gpuMesh, mesh)) {
    scene3dGpuMeshDestroy(gpu, gpuMesh);
    return NULL;
  }
  return gpuMesh;
}

void scene3dGpuMeshDestroy(Scene3dGpu *gpu, Scene3dGpuMesh *gpuMesh) {
  if (gpu == NULL || gpuMesh == NULL) {
    return;
  }
  scene3dVramReleaseBuffer(gpu->device, gpuMesh->vertexBuffer);
  scene3dVramReleaseBuffer(gpu->device, gpuMesh->indexBuffer);
  SDL_free(gpuMesh->soft);
  SDL_free(gpuMesh);
}

/* Halves a picture: each pixel of dst is the mean of a 2x2 block of src,
 * colours weighted by alpha so that clear pixels add no colour. */
static void scene3dHalve(uint8_t *dst, const uint8_t *src, int srcW, int srcH) {
  int dstW = srcW / 2, dstH = srcH / 2;
  for (int y = 0; y < dstH; y++) {
    for (int x = 0; x < dstW; x++) {
      unsigned sum[3] = {0, 0, 0}, alpha = 0;
      for (int k = 0; k < 4; k++) {
        const uint8_t *px =
            &src[((size_t)(y * 2 + (k >> 1)) * (size_t)srcW +
                  (size_t)(x * 2 + (k & 1))) * 4];
        sum[0] += (unsigned)px[0] * px[3];
        sum[1] += (unsigned)px[1] * px[3];
        sum[2] += (unsigned)px[2] * px[3];
        alpha += px[3];
      }
      uint8_t *out = &dst[((size_t)y * (size_t)dstW + (size_t)x) * 4];
      for (int c = 0; c < 3; c++) {
        out[c] = alpha > 0 ? (uint8_t)((sum[c] + alpha / 2) / alpha) : 0;
      }
      out[3] = (uint8_t)((alpha + 2) / 4);
    }
  }
}

/* A texture with `levels` sizes, each half the one before, made here from
 * the full-size pixels. */
static Scene3dGpuTexture *scene3dTextureCreateLevels(Scene3dGpu *gpu,
                                                     const uint8_t *rgba,
                                                     int width, int height,
                                                     int levels,
                                                     SDL_GPUSampler *sampler) {
  if (gpu == NULL || rgba == NULL || width <= 0 || height <= 0) {
    return NULL;
  }
  /* Bigger than any skin's image, and its bytes would not fit the count. */
  if (width > SCENE3D_IMAGE_SIDE_MOST || height > SCENE3D_IMAGE_SIDE_MOST) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER,
                 "scene3d: texture %dx%d is bigger than %d a side", width,
                 height, SCENE3D_IMAGE_SIDE_MOST);
    return NULL;
  }
  Scene3dGpuTexture *texture = SDL_calloc(1, sizeof *texture);
  if (texture == NULL) {
    return NULL;
  }
  SDL_GPUTextureCreateInfo info;
  SDL_zero(info);
  info.type = SDL_GPU_TEXTURETYPE_2D;
  info.format = SCENE3D_COLOUR_FORMAT;
  info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.width = (Uint32)width;
  info.height = (Uint32)height;
  info.layer_count_or_depth = 1;
  info.num_levels = (Uint32)levels;
  texture->texture = scene3dVramCreateTexture(
      gpu->device, &info, gpu->vramKind);
  texture->sampler = sampler;
  gpu->texturesMade++;
  bool ok = texture->texture != NULL &&
            scene3dUpload(gpu, rgba, (Uint32)width * (Uint32)height * 4, NULL,
                          texture->texture, (Uint32)width, (Uint32)height, 0,
                          scene3dUploadInto(gpu));
  if (ok && levels > 1) {
    /* Two buffers, each level made from the one before. */
    uint8_t *a = SDL_malloc((size_t)width * (size_t)height);
    uint8_t *b = SDL_malloc((size_t)width * (size_t)height / 4);
    const uint8_t *from = rgba;
    int w = width, h = height;
    ok = (a != NULL && b != NULL);
    for (int level = 1; ok && level < levels; level++) {
      uint8_t *to = (level & 1) ? a : b;
      scene3dHalve(to, from, w, h);
      w /= 2;
      h /= 2;
      ok = scene3dUpload(gpu, to, (Uint32)w * (Uint32)h * 4, NULL,
                         texture->texture, (Uint32)w, (Uint32)h,
                         (Uint32)level, scene3dUploadInto(gpu));
      from = to;
    }
    SDL_free(a);
    SDL_free(b);
  }
  if (!ok) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: texture %dx%d: %s", width,
                 height, SDL_GetError());
    scene3dGpuTextureDestroy(gpu, texture);
    return NULL;
  }
  return texture;
}

Scene3dGpuTexture *scene3dGpuTextureCreate(Scene3dGpu *gpu,
                                           const uint8_t *rgba, int width,
                                           int height, bool smooth) {
  if (gpu == NULL) {
    return NULL;
  }
  return scene3dTextureCreateLevels(
      gpu, rgba, width, height, 1,
      smooth ? gpu->samplerLinear : gpu->samplerNearest);
}

Scene3dGpuTexture *scene3dGpuTextureCreateAtlas(Scene3dGpu *gpu,
                                                const uint8_t *rgba, int width,
                                                int height, int cellSize) {
  if (gpu == NULL) {
    return NULL;
  }
  /* One level for each halving of a tile, down to a single pixel. */
  int levels = 1;
  if (cellSize > 1 && (cellSize & (cellSize - 1)) == 0 && width > 0 &&
      height > 0 && width % cellSize == 0 && height % cellSize == 0) {
    for (int size = cellSize; size > 1; size /= 2) {
      levels++;
    }
  }
  return scene3dTextureCreateLevels(
      gpu, rgba, width, height, levels,
      levels > 1 ? gpu->samplerAtlas : gpu->samplerNearest);
}

Scene3dGpuTexture *scene3dGpuTextureCreateModel(Scene3dGpu *gpu,
                                                const uint8_t *rgba, int width,
                                                int height) {
  if (gpu == NULL) {
    return NULL;
  }
  /* A level for each halving of both sides, down to where one of them is
   * odd or a single pixel. */
  int levels = 1;
  for (int w = width, h = height; w > 1 && h > 1 && w % 2 == 0 && h % 2 == 0;
       w /= 2, h /= 2) {
    levels++;
  }
  return scene3dTextureCreateLevels(gpu, rgba, width, height, levels,
                                    gpu->samplerModel);
}

void scene3dGpuTextureDestroy(Scene3dGpu *gpu, Scene3dGpuTexture *texture) {
  if (gpu == NULL || texture == NULL) {
    return;
  }
  scene3dVramReleaseTexture(gpu->device, texture->texture);
  SDL_free(texture);
}

bool scene3dGpuSetLitMap(Scene3dGpu *gpu, const uint8_t *rgba, bool squares) {
  const Uint32 side = SCENE3D_LIT_MAP_SIDE;
  if (gpu == NULL || rgba == NULL) {
    return false;
  }
  gpu->litSquares = squares;
  if (gpu->litMap == NULL) {
    Scene3dVramKind was = scene3dGpuVramUse(gpu, SCENE3D_VRAM_GROUND);
    gpu->litMap = scene3dGpuTextureCreate(gpu, rgba, (int)side, (int)side,
                                          true);
    scene3dGpuVramUse(gpu, was);
    return gpu->litMap != NULL;
  }
  /* The whole map at once, on a command buffer of its own handed to the GPU
   * straight away, so it is there before the frame that reads it. Cycling
   * gives the texture fresh storage while a frame already handed over still
   * reads the old one. */
  const Uint32 size = side * side * 4;
  return scene3dUploadCycling(gpu, rgba, size, NULL, gpu->litMap->texture,
                              side, side, 0, NULL, true);
}

bool scene3dGpuSetGroundImages(Scene3dGpu *gpu, const uint8_t *rgba,
                               int count, int side, const int *layer,
                               int surfaces) {
  if (gpu == NULL) {
    return false;
  }
  /* A frame already handed over keeps the old images until it is done. */
  scene3dVramReleaseTexture(gpu->device, gpu->groundImages);
  gpu->groundImages = NULL;
  for (int i = 0; i < SCENE3D_GPU_SURFACE_ROWS * 4; i++) {
    gpu->groundLayer[i / 4][i % 4] = -1.0f;
  }
  if (rgba == NULL || count <= 0 || side <= 0 || layer == NULL ||
      (side & (side - 1)) != 0) {
    return rgba == NULL || count <= 0;
  }
  /* A level for each halving, down to a single pixel. */
  int levels = 1;
  for (int s = side; s > 1; s /= 2) {
    levels++;
  }
  /* Every size of every layer, one after another, through one transfer
   * buffer of their own released as soon as the copy is recorded: the
   * drawer's kept one, cycled for each, would leave a buffer behind for
   * every copy on Direct3D 12 (SCENE3D_TRANSFER_KEEP). All of it must fit a
   * 32-bit count, checked before anything is made. */
  size_t total = 0;
  if (side <= SCENE3D_IMAGE_SIDE_MOST) {
    for (int s = side; s >= 1; s /= 2) {
      total += (size_t)s * (size_t)s * 4u;
    }
  }
  if (total == 0 || total > (size_t)0xFFFFFFFFu / (size_t)count) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER,
                 "scene3d: ground images, %d of %dx%d, are too big", count,
                 side, side);
    return false;
  }
  total *= (size_t)count;
  SDL_GPUTextureCreateInfo info;
  SDL_zero(info);
  info.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
  info.format = SCENE3D_COLOUR_FORMAT;
  info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.width = (Uint32)side;
  info.height = (Uint32)side;
  info.layer_count_or_depth = (Uint32)count;
  info.num_levels = (Uint32)levels;
  SDL_GPUTexture *texture = scene3dVramCreateTexture(gpu->device, &info,
                                                    SCENE3D_VRAM_GROUND);
  const size_t each = (size_t)side * (size_t)side * 4u;
  SDL_GPUTransferBuffer *transfer = NULL;
  uint8_t *mapped = NULL;
  uint8_t *a = SDL_malloc(each / 4u > 0 ? each / 4u : 4u);
  uint8_t *b = SDL_malloc(each / 16u > 0 ? each / 16u : 4u);
  bool ok = texture != NULL && a != NULL && b != NULL;
  if (ok) {
    SDL_GPUTransferBufferCreateInfo tbInfo;
    SDL_zero(tbInfo);
    tbInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbInfo.size = (Uint32)total;
    transfer = scene3dVramCreateTransfer(gpu->device, &tbInfo);
    mapped = transfer != NULL
                 ? SDL_MapGPUTransferBuffer(gpu->device, transfer, false)
                 : NULL;
    ok = mapped != NULL;
  }
  /* Each layer at full size, then each smaller copy made from the one
   * before. */
  size_t at = 0;
  for (int k = 0; ok && k < count; k++) {
    const uint8_t *from = rgba + (size_t)k * each;
    int s = side;
    SDL_memcpy(mapped + at, from, each);
    at += each;
    for (int level = 1; level < levels; level++) {
      uint8_t *to = (level & 1) ? a : b;
      scene3dHalve(to, from, s, s);
      s /= 2;
      SDL_memcpy(mapped + at, to, (size_t)s * (size_t)s * 4u);
      at += (size_t)s * (size_t)s * 4u;
      from = to;
    }
  }
  if (mapped != NULL) {
    SDL_UnmapGPUTransferBuffer(gpu->device, transfer);
  }
  SDL_GPUCommandBuffer *cmd =
      ok ? SDL_AcquireGPUCommandBuffer(gpu->device) : NULL;
  ok = ok && cmd != NULL;
  if (ok) {
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    at = 0;
    for (int k = 0; k < count; k++) {
      int s = side;
      for (int level = 0; level < levels; level++, s /= 2) {
        SDL_GPUTextureTransferInfo src;
        SDL_GPUTextureRegion dst;
        SDL_zero(src);
        SDL_zero(dst);
        src.transfer_buffer = transfer;
        src.offset = (Uint32)at;
        dst.texture = texture;
        dst.mip_level = (Uint32)level;
        dst.layer = (Uint32)k;
        dst.w = (Uint32)s;
        dst.h = (Uint32)s;
        dst.d = 1;
        SDL_UploadToGPUTexture(copy, &src, &dst, false);
        at += (size_t)s * (size_t)s * 4u;
      }
    }
    SDL_EndGPUCopyPass(copy);
    ok = SDL_SubmitGPUCommandBuffer(cmd);
  }
  /* The copy recorded keeps it alive until the GPU has run it. */
  scene3dVramReleaseTransfer(gpu->device, transfer);
  SDL_free(a);
  SDL_free(b);
  if (!ok) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER,
                 "scene3d: ground images, %d of %dx%d: %s", count, side,
                 side, SDL_GetError());
    scene3dVramReleaseTexture(gpu->device, texture);
    return false;
  }
  gpu->groundImages = texture;
  for (int i = 0; i < surfaces && i < SCENE3D_SURFACE_COUNT; i++) {
    if (layer[i] >= 0 && layer[i] < count) {
      gpu->groundLayer[i / 4][i % 4] = (float)layer[i];
    }
  }
  return true;
}

void scene3dGpuSetGroundRepeats(Scene3dGpu *gpu, const float *repeat,
                                int surfaces) {
  if (gpu == NULL) {
    return;
  }
  for (int i = 0; i < SCENE3D_GPU_SURFACE_ROWS * 4; i++) {
    float r = repeat != NULL && i < surfaces ? repeat[i] : 0.0f;
    gpu->groundScale[i / 4][i % 4] = r > 0.0f ? 1.0f / r : 0.0f;
  }
}

bool scene3dGpuSetSkyImage(Scene3dGpu *gpu, int mark, const uint8_t *rgba,
                           int side) {
  if (gpu == NULL || mark < 0 || mark > 1) {
    return false;
  }
  scene3dGpuTextureDestroy(gpu, gpu->skyImages[mark]);
  gpu->skyImages[mark] = NULL;
  if (rgba == NULL || side <= 0) {
    return true;
  }
  /* Smooth, and from smaller copies of itself as it is drawn a few dozen
   * pixels across. */
  Scene3dVramKind was = scene3dGpuVramUse(gpu, SCENE3D_VRAM_SKIN);
  gpu->skyImages[mark] = scene3dGpuTextureCreateModel(gpu, rgba, side, side);
  scene3dGpuVramUse(gpu, was);
  return gpu->skyImages[mark] != NULL;
}

Scene3dGpuTarget *scene3dGpuTargetCreate(Scene3dGpu *gpu, int width,
                                         int height) {
  if (gpu == NULL || width <= 0 || height <= 0) {
    return NULL;
  }
  Scene3dGpuTarget *target = SDL_calloc(1, sizeof *target);
  if (target == NULL) {
    return NULL;
  }
  target->width = width;
  target->height = height;

  SDL_GPUTextureCreateInfo info;
  SDL_zero(info);
  info.type = SDL_GPU_TEXTURETYPE_2D;
  info.format = SCENE3D_COLOUR_FORMAT;
  info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.width = (Uint32)width;
  info.height = (Uint32)height;
  info.layer_count_or_depth = 1;
  info.num_levels = 1;
  info.sample_count = SDL_GPU_SAMPLECOUNT_1;
  target->colour = scene3dVramCreateTexture(
      gpu->device, &info, SCENE3D_VRAM_TARGETS);

  /* The multisampled colour image, and what finishing a frame draws into,
   * are made by the first frame that draws into them
   * (scene3dTargetKeepDrawn). */
  bool ok = (target->colour != NULL);
  if (ok) {
    info.format = gpu->depthFormat;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    info.sample_count = gpu->sampleCount;
    target->depth = scene3dVramCreateTexture(
        gpu->device, &info, SCENE3D_VRAM_TARGETS);
    ok = (target->depth != NULL);
  }
  if (!ok) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: target %dx%d: %s", width,
                 height, SDL_GetError());
    scene3dGpuTargetDestroy(gpu, target);
    return NULL;
  }
  target->glowWidth = width / 4 > 0 ? width / 4 : 1;
  target->glowHeight = height / 4 > 0 ? height / 4 : 1;
  target->openWidth = width / 2 > 0 ? width / 2 : 1;
  target->openHeight = height / 2 > 0 ? height / 2 : 1;
  target->wideWidth = width / 8 > 0 ? width / 8 : 1;
  target->wideHeight = height / 8 > 0 ? height / 8 : 1;
  return target;
}

/* Lets go of the images finishing a frame draws into. A frame already handed
 * over keeps what it reads until the GPU is done with it. */
static void scene3dTargetDropFinish(Scene3dGpu *gpu, Scene3dGpuTarget *target) {
  scene3dVramReleaseTexture(gpu->device, target->bright);
  scene3dVramReleaseTexture(gpu->device, target->msaaBright);
  for (int i = 0; i < 2; i++) {
    scene3dVramReleaseTexture(gpu->device, target->glow[i]);
    scene3dVramReleaseTexture(gpu->device, target->open[i]);
    scene3dVramReleaseTexture(gpu->device, target->wide[i]);
    target->glow[i] = target->open[i] = target->wide[i] = NULL;
  }
  target->bright = target->msaaBright = NULL;
}

/* Makes what finishing a frame needs: the bright image, multisampled too
 * with multisampling, and the quarter, half and eighth-size images of the
 * glow and the creases. All of them, or none. */
static bool scene3dTargetMakeFinish(Scene3dGpu *gpu, Scene3dGpuTarget *target) {
  SDL_GPUTextureCreateInfo info;
  SDL_zero(info);
  info.type = SDL_GPU_TEXTURETYPE_2D;
  info.format = SCENE3D_BRIGHT_FORMAT;
  info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.width = (Uint32)target->width;
  info.height = (Uint32)target->height;
  info.layer_count_or_depth = 1;
  info.num_levels = 1;
  info.sample_count = SDL_GPU_SAMPLECOUNT_1;
  target->bright = scene3dVramCreateTexture(
      gpu->device, &info, SCENE3D_VRAM_TARGETS);
  gpu->texturesMade++;
  bool all = target->bright != NULL;
  if (all && gpu->sampleCount != SDL_GPU_SAMPLECOUNT_1) {
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.sample_count = gpu->sampleCount;
    target->msaaBright = scene3dVramCreateTexture(
        gpu->device, &info, SCENE3D_VRAM_TARGETS);
    gpu->texturesMade++;
    all = target->msaaBright != NULL;
  }
  info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.sample_count = SDL_GPU_SAMPLECOUNT_1;
  SDL_GPUTexture **pairs[3] = {target->glow, target->open, target->wide};
  const int widths[3] = {target->glowWidth, target->openWidth,
                         target->wideWidth};
  const int heights[3] = {target->glowHeight, target->openHeight,
                          target->wideHeight};
  for (int p = 0; all && p < 3; p++) {
    info.width = (Uint32)widths[p];
    info.height = (Uint32)heights[p];
    for (int i = 0; all && i < 2; i++) {
      pairs[p][i] = scene3dVramCreateTexture(gpu->device, &info,
                                             SCENE3D_VRAM_EFFECTS);
      gpu->texturesMade++;
      all = pairs[p][i] != NULL;
    }
  }
  if (!all) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER,
                 "scene3d: images for finishing a %dx%d frame: %s",
                 target->width, target->height, SDL_GetError());
    scene3dTargetDropFinish(gpu, target);
  }
  return all;
}

/* Keeps the images a frame draws its scene into, and lets go of the others:
 * with `finish` the bright ones finishing needs, made the first time, and
 * not the multisampled colour image, which only a frame drawn straight into
 * the picture uses; without, that one and none of the bright ones. A target
 * whose bright images could not be made draws its frames straight into the
 * picture, and tries them again once its frames have stopped asking. False
 * where the multisampled colour image is needed and cannot be made. */
static bool scene3dTargetKeepDrawn(Scene3dGpu *gpu, Scene3dGpuTarget *target,
                                   bool finish) {
  if (finish && target->bright == NULL && !target->finishFailed) {
    target->finishFailed = !scene3dTargetMakeFinish(gpu, target);
  }
  if (finish && target->bright != NULL) {
    scene3dVramReleaseTexture(gpu->device, target->msaaColour);
    target->msaaColour = NULL;
    return true;
  }
  if (!finish) {
    scene3dTargetDropFinish(gpu, target);
    target->finishFailed = false;
  }
  if (gpu->sampleCount != SDL_GPU_SAMPLECOUNT_1 &&
      target->msaaColour == NULL) {
    SDL_GPUTextureCreateInfo info;
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SCENE3D_COLOUR_FORMAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = (Uint32)target->width;
    info.height = (Uint32)target->height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.sample_count = gpu->sampleCount;
    target->msaaColour = scene3dVramCreateTexture(gpu->device, &info,
                                                  SCENE3D_VRAM_TARGETS);
    gpu->texturesMade++;
    if (target->msaaColour == NULL) {
      SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: target %dx%d: %s",
                   target->width, target->height, SDL_GetError());
      return false;
    }
  }
  return true;
}

/* Lets go of the half-size image of smoke and fire. */
static void scene3dTargetDropHalf(Scene3dGpu *gpu, Scene3dGpuTarget *target) {
  scene3dVramReleaseTexture(gpu->device, target->halfDistance);
  scene3dVramReleaseTexture(gpu->device, target->halfSmoke);
  scene3dVramReleaseTexture(gpu->device, target->halfAway);
  target->halfDistance = target->halfSmoke = target->halfAway = NULL;
}

/* Makes the half-size image of smoke and fire, the distances it is drawn
 * against and how far off it is. All of them, or none. */
static bool scene3dTargetMakeHalf(Scene3dGpu *gpu, Scene3dGpuTarget *target) {
  if (target->halfSmoke != NULL) {
    return true;
  }
  SDL_GPUTextureCreateInfo info;
  SDL_zero(info);
  info.type = SDL_GPU_TEXTURETYPE_2D;
  info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
  info.width = (Uint32)scene3dHalfSide(target->width);
  info.height = (Uint32)scene3dHalfSide(target->height);
  info.layer_count_or_depth = 1;
  info.num_levels = 1;
  info.sample_count = SDL_GPU_SAMPLECOUNT_1;
  info.format = SCENE3D_BRIGHT_FORMAT;
  target->halfSmoke = scene3dVramCreateTexture(gpu->device, &info,
                                               SCENE3D_VRAM_EFFECTS);
  info.format = SCENE3D_HALF_AWAY_FORMAT;
  target->halfDistance = scene3dVramCreateTexture(gpu->device, &info,
                                                  SCENE3D_VRAM_EFFECTS);
  target->halfAway = scene3dVramCreateTexture(gpu->device, &info,
                                              SCENE3D_VRAM_EFFECTS);
  gpu->texturesMade += 3;
  if (target->halfSmoke == NULL || target->halfDistance == NULL ||
      target->halfAway == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER,
                 "scene3d: half-size images for smoke: %s", SDL_GetError());
    scene3dTargetDropHalf(gpu, target);
    return false;
  }
  return true;
}

void scene3dGpuTargetDestroy(Scene3dGpu *gpu, Scene3dGpuTarget *target) {
  if (gpu == NULL || target == NULL) {
    return;
  }
  scene3dVramReleaseTexture(gpu->device, target->colour);
  scene3dVramReleaseTexture(gpu->device, target->msaaColour);
  scene3dVramReleaseTexture(gpu->device, target->depth);
  scene3dVramReleaseTexture(gpu->device, target->bright);
  scene3dVramReleaseTexture(gpu->device, target->msaaBright);
  scene3dVramReleaseTexture(gpu->device, target->glow[0]);
  scene3dVramReleaseTexture(gpu->device, target->glow[1]);
  scene3dVramReleaseTexture(gpu->device, target->open[0]);
  scene3dVramReleaseTexture(gpu->device, target->open[1]);
  scene3dVramReleaseTexture(gpu->device, target->wide[0]);
  scene3dVramReleaseTexture(gpu->device, target->wide[1]);
  scene3dVramReleaseTexture(gpu->device, target->solid);
  scene3dVramReleaseTexture(gpu->device, target->distance);
  scene3dVramReleaseTexture(gpu->device, target->msaaDistance);
  scene3dVramReleaseTexture(gpu->device, target->cutMask);
  scene3dVramReleaseTexture(gpu->device, target->cutDepth);
  scene3dTargetDropHalf(gpu, target);
  for (int i = 0; i < 2; i++) {
    scene3dVramReleaseTexture(gpu->device, target->sightSoft[i]);
    scene3dVramReleaseTexture(gpu->device, target->focusSoft[i]);
  }
  SDL_free(target);
}

int scene3dGpuTargetWidth(const Scene3dGpuTarget *target) {
  return target != NULL ? target->width : 0;
}

int scene3dGpuTargetHeight(const Scene3dGpuTarget *target) {
  return target != NULL ? target->height : 0;
}

SDL_GPUTexture *scene3dGpuTargetColourTexture(const Scene3dGpuTarget *target) {
  return target != NULL ? target->colour : NULL;
}

bool scene3dGpuTargetReadPixels(Scene3dGpu *gpu,
                                const Scene3dGpuTarget *target,
                                uint8_t *rgbaOut) {
  if (gpu == NULL || target == NULL || rgbaOut == NULL) {
    return false;
  }
  Uint32 size = (Uint32)target->width * (Uint32)target->height * 4;
  SDL_GPUTransferBufferCreateInfo tbInfo;
  SDL_zero(tbInfo);
  tbInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
  tbInfo.size = size;
  SDL_GPUTransferBuffer *transfer =
      scene3dVramCreateTransfer(gpu->device, &tbInfo);
  if (transfer == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: read pixels: %s",
                 SDL_GetError());
    return false;
  }

  bool ok = false;
  SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu->device);
  if (cmd != NULL) {
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion src;
    SDL_GPUTextureTransferInfo dst;
    SDL_zero(src);
    SDL_zero(dst);
    src.texture = target->colour;
    src.w = (Uint32)target->width;
    src.h = (Uint32)target->height;
    src.d = 1;
    dst.transfer_buffer = transfer;
    SDL_DownloadFromGPUTexture(copy, &src, &dst);
    SDL_EndGPUCopyPass(copy);

    /* The bytes are in the transfer buffer only once the GPU has run the
     * copy, so wait for it. */
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence != NULL) {
      ok = SDL_WaitForGPUFences(gpu->device, true, &fence, 1);
      SDL_ReleaseGPUFence(gpu->device, fence);
    }
  }
  if (ok) {
    void *mapped = SDL_MapGPUTransferBuffer(gpu->device, transfer, false);
    ok = (mapped != NULL);
    if (ok) {
      SDL_memcpy(rgbaOut, mapped, size);
      SDL_UnmapGPUTransferBuffer(gpu->device, transfer);
    }
  }
  if (!ok) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: read pixels: %s",
                 SDL_GetError());
  }
  scene3dVramReleaseTransfer(gpu->device, transfer);
  return ok;
}

struct Scene3dGpuRead {
  SDL_GPUTransferBuffer *transfer; /* its own, made for this read alone */
  SDL_GPUFence          *fence;
  int                    width, height;
};

Scene3dGpuRead *scene3dGpuTargetReadStart(Scene3dGpu *gpu,
                                          const Scene3dGpuTarget *target) {
  if (gpu == NULL || target == NULL || target->colour == NULL) {
    return NULL;
  }
  Scene3dGpuRead *read = SDL_calloc(1, sizeof *read);
  if (read == NULL) return NULL;
  read->width = target->width;
  read->height = target->height;
  /* A buffer of its own for this one picture, released as soon as the bytes
   * are out: never a shared one cycled, which keeps a full-size copy alive
   * for each time it is cycled on some drivers. */
  SDL_GPUTransferBufferCreateInfo tbInfo;
  SDL_zero(tbInfo);
  tbInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
  tbInfo.size = (Uint32)target->width * (Uint32)target->height * 4;
  read->transfer = scene3dVramCreateTransfer(gpu->device, &tbInfo);
  SDL_GPUCommandBuffer *cmd =
      read->transfer != NULL ? SDL_AcquireGPUCommandBuffer(gpu->device) : NULL;
  if (cmd != NULL) {
    /* The colour image is the single-sample one the frame resolved into,
     * and this command buffer goes after the frame's, so the copy reads the
     * finished picture. */
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion src;
    SDL_GPUTextureTransferInfo dst;
    SDL_zero(src);
    SDL_zero(dst);
    src.texture = target->colour;
    src.w = (Uint32)target->width;
    src.h = (Uint32)target->height;
    src.d = 1;
    dst.transfer_buffer = read->transfer;
    SDL_DownloadFromGPUTexture(copy, &src, &dst);
    SDL_EndGPUCopyPass(copy);
    read->fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
  }
  if (read->fence == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: start a read: %s",
                 SDL_GetError());
    scene3dGpuReadDrop(gpu, read);
    return NULL;
  }
  return read;
}

int scene3dGpuReadWidth(const Scene3dGpuRead *read) {
  return read != NULL ? read->width : 0;
}

int scene3dGpuReadHeight(const Scene3dGpuRead *read) {
  return read != NULL ? read->height : 0;
}

int scene3dGpuReadPoll(Scene3dGpu *gpu, Scene3dGpuRead *read,
                       uint8_t *rgbaOut) {
  if (gpu == NULL || read == NULL || read->fence == NULL) {
    return -1;
  }
  /* Asked, not waited for: the frames go on being drawn meanwhile. */
  if (!SDL_QueryGPUFence(gpu->device, read->fence)) {
    return 0;
  }
  if (rgbaOut == NULL) {
    return 1;
  }
  void *mapped = SDL_MapGPUTransferBuffer(gpu->device, read->transfer, false);
  if (mapped == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: read a picture: %s",
                 SDL_GetError());
    return -1;
  }
  SDL_memcpy(rgbaOut, mapped,
             (size_t)read->width * (size_t)read->height * 4);
  SDL_UnmapGPUTransferBuffer(gpu->device, read->transfer);
  return 1;
}

void scene3dGpuReadDrop(Scene3dGpu *gpu, Scene3dGpuRead *read) {
  if (read == NULL) return;
  if (gpu != NULL) {
    if (read->fence != NULL) {
      /* A copy not yet done is waited for before its buffer goes. After a
       * poll that found it done this costs nothing; otherwise it comes only
       * with a picture no longer wanted, its view going away. */
      SDL_WaitForGPUFences(gpu->device, true, &read->fence, 1);
      SDL_ReleaseGPUFence(gpu->device, read->fence);
    }
    if (read->transfer != NULL) {
      scene3dVramReleaseTransfer(gpu->device, read->transfer);
    }
  }
  SDL_free(read);
}

bool scene3dGpuWaitIdle(Scene3dGpu *gpu) {
  if (gpu == NULL) return false;
  if (!SDL_WaitForGPUIdle(gpu->device)) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: wait for the GPU: %s",
                 SDL_GetError());
    return false;
  }
  return true;
}

/* Works out the matrix that looks along the light at the ground within
 * `radius` of `centre` and opens the pass that draws the shadow map. On any
 * failure the frame simply has no shadows. fu->lightDir is already unit
 * length. */
static void scene3dShadowBegin(Scene3dGpu *gpu, float strength,
                               const float centre[3], float radius) {
  Scene3dFragmentUniforms *fu = &gpu->fragmentUniforms;
  /* Far enough along the light to hold anything that can cast into the
   * area or be cast on inside it. */
  float reach = radius * 3.0f + 40.0f;
  const float *f = fu->lightDir;
  /* The map's x and y: square to the light and to each other. */
  float ux = 0.0f, uy = 1.0f, uz = 0.0f;
  if (SDL_fabsf(f[1]) > 0.98f) {
    uy = 0.0f;
    uz = -1.0f;
  }
  float rx = f[1] * uz - f[2] * uy;
  float ry = f[2] * ux - f[0] * uz;
  float rz = f[0] * uy - f[1] * ux;
  float rl = SDL_sqrtf(rx * rx + ry * ry + rz * rz);
  rx /= rl;
  ry /= rl;
  rz /= rl;
  ux = ry * f[2] - rz * f[1];
  uy = rz * f[0] - rx * f[2];
  uz = rx * f[1] - ry * f[0];

  /* The centre moves a whole map pixel at a time, so a shadow's edge does
   * not shimmer as the camera glides. */
  float texel = 2.0f * radius / (float)gpu->shadowSize;
  const float *c = centre;
  float cr = SDL_floorf((rx * c[0] + ry * c[1] + rz * c[2]) / texel) * texel;
  float cu = SDL_floorf((ux * c[0] + uy * c[1] + uz * c[2]) / texel) * texel;
  float cf = f[0] * c[0] + f[1] * c[1] + f[2] * c[2];

  float *m = fu->shadowViewProj;
  SDL_memset(m, 0, 16 * sizeof(float));
  m[0] = rx / radius;
  m[4] = ry / radius;
  m[8] = rz / radius;
  m[12] = -cr / radius;
  m[1] = ux / radius;
  m[5] = uy / radius;
  m[9] = uz / radius;
  m[13] = -cu / radius;
  m[2] = f[0] / (2.0f * reach);
  m[6] = f[1] / (2.0f * reach);
  m[10] = f[2] / (2.0f * reach);
  m[14] = 0.5f - cf / (2.0f * reach);
  m[15] = 1.0f;
  gpu->shadowRadius = radius;

  gpu->shadowCmd = SDL_AcquireGPUCommandBuffer(gpu->device);
  if (gpu->shadowCmd == NULL) {
    return;
  }
  SDL_GPUDepthStencilTargetInfo depth;
  SDL_zero(depth);
  depth.texture = gpu->shadowMap;
  depth.clear_depth = 1.0f;
  depth.load_op = SDL_GPU_LOADOP_CLEAR;
  depth.store_op = SDL_GPU_STOREOP_STORE;
  depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
  depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  /* Not cycled: cleared, and drawn by the GPU after the last frame that
   * read it, as the frame's own images are (scene3dGpuFrameBegin). */
  gpu->shadowPass = SDL_BeginGPURenderPass(gpu->shadowCmd, NULL, 0, &depth);
  if (gpu->shadowPass == NULL) {
    SDL_CancelGPUCommandBuffer(gpu->shadowCmd);
    gpu->shadowCmd = NULL;
    return;
  }
  SDL_BindGPUGraphicsPipeline(gpu->shadowPass, gpu->shadowPipeline);

  /* The light's own pass uses the same shaders with the light's matrix and
   * everything but the alpha test turned off. */
  SDL_memcpy(gpu->shadowVertexUniforms.viewProj, m, 16 * sizeof(float));
  SDL_memcpy(gpu->shadowVertexUniforms.clock, gpu->vertexUniforms.clock,
             sizeof gpu->shadowVertexUniforms.clock);
  /* Whole trees are not in the shadow map, so nothing in it shrinks; a shape
   * that faces the eye faces it there too, so that it casts the shadow of
   * what the picture shows. */
  SDL_zeroa(gpu->shadowVertexUniforms.eye);
  SDL_memcpy(gpu->shadowVertexUniforms.eye, gpu->vertexUniforms.eye,
             3 * sizeof(float));
  SDL_zeroa(gpu->shadowVertexUniforms.more);
  /* Moored boats ride the swell there as in the picture. */
  gpu->shadowVertexUniforms.more[2] = gpu->vertexUniforms.more[2];
  /* Small things on the ground are pushed aside there as in the picture. */
  SDL_memcpy(gpu->shadowVertexUniforms.push, gpu->vertexUniforms.push,
             sizeof gpu->shadowVertexUniforms.push);
  SDL_memcpy(gpu->shadowVertexUniforms.pushTail, gpu->vertexUniforms.pushTail,
             sizeof gpu->shadowVertexUniforms.pushTail);
  SDL_zero(gpu->shadowFragmentUniforms);
  /* Where the scene's fragment shader is split, the shadow map is drawn
   * with the first alone, which keeps water's pixels for it. */
  gpu->shadowFragmentUniforms.shadowMapSize[1] = 1.0f;
  /* Trees thinned round a tank or a builder cast little on it, so it is not
   * lost in their shade: what is more than a fifth thinned casts nothing. */
  SDL_memcpy(gpu->shadowFragmentUniforms.fade, fu->fade, sizeof fu->fade);
  SDL_memcpy(gpu->shadowFragmentUniforms.fadeAt, fu->fadeAt,
             sizeof fu->fadeAt);
  gpu->shadowFragmentUniforms.fade[1] = 2.0f;
  /* Nothing outside the window casts a shadow into it. */
  SDL_memcpy(gpu->shadowFragmentUniforms.window, fu->window,
             sizeof fu->window);

  fu->shadow[0] = strength > 1.0f ? 1.0f : strength;
  /* How far apart the fragment shader's samples of the map are: as wide on
   * the ground whatever the radius, so a shadow's edge is as soft when the
   * radius steps as the camera slides, and never closer than the map's own
   * pixels. */
  fu->shadow[1] = 0.13f / (5.6f * radius);
  if (fu->shadow[1] < 1.0f / (float)gpu->shadowSize) {
    fu->shadow[1] = 1.0f / (float)gpu->shadowSize;
  }
  fu->shadowMapSize[0] = (float)gpu->shadowSize;
}

/* Which way the middle of the picture looks, and how far along that line the
 * level y = 0 is (a fixed way when it looks at the sky). False for a frame
 * whose matrix cannot be undone. `spread` is how far a corner of the picture
 * is from the middle for each unit of distance. */
static bool scene3dFrameLook(const Scene3dGpuFrame *frame, float inverse[16],
                             float dir[3], float *along, float *spread) {
  float farPoint[4], corner[4];
  const float *eye = frame->cameraPos;
  if (!scene3dMatInvert(inverse, frame->viewProj)) {
    return false;
  }
  scene3dMatTransform(farPoint, inverse, 0.0f, 0.0f, 1.0f, 1.0f);
  scene3dMatTransform(corner, inverse, 1.0f, 1.0f, 1.0f, 1.0f);
  if (SDL_fabsf(farPoint[3]) < 1e-12f || SDL_fabsf(corner[3]) < 1e-12f) {
    return false;
  }
  float len = 0.0f, across = 0.0f;
  for (int i = 0; i < 3; i++) {
    dir[i] = farPoint[i] / farPoint[3] - eye[i];
    float side = corner[i] / corner[3] - farPoint[i] / farPoint[3];
    len += dir[i] * dir[i];
    across += side * side;
  }
  len = SDL_sqrtf(len);
  if (len < 1e-6f) {
    return false;
  }
  for (int i = 0; i < 3; i++) {
    dir[i] /= len;
  }
  *spread = SDL_sqrtf(across) / len;
  *along = 40.0f;
  if (dir[1] < -1e-4f) {
    *along = -eye[1] / dir[1];
    if (*along > 400.0f) {
      *along = 400.0f;
    }
  }
  return true;
}

/* The ground that gets shadows in a frame that names none: a ball round the
 * part of the picture's own wedge that holds the ground the eye can see,
 * whatever the ground's height. Looking along the ground that is the wedge
 * from the eye out to a fixed distance; looking down from high up it is the
 * slab the ground lies in. The radius moves in whole steps and the centre is
 * later moved a whole shadow map pixel at a time, so shadows keep still as
 * the camera moves. */
static void scene3dShadowFit(const float eye[3], const float dir[3],
                             float along, float spread, float centre[3],
                             float *radius) {
  float down = -dir[1] > 0.2f ? -dir[1] : 0.2f;
  float farEnd = along + 6.0f;
  if (farEnd < 22.0f) farEnd = 22.0f;
  if (farEnd > 70.0f) farEnd = 70.0f;
  float nearEnd = farEnd - 6.0f - 12.0f / down;
  if (nearEnd < 0.0f) nearEnd = 0.0f;
  /* The ball through the corners of both ends, its centre on the line. */
  float k2 = spread * spread;
  float c = (farEnd * farEnd * (1.0f + k2) - nearEnd * nearEnd * (1.0f + k2)) /
            (2.0f * (farEnd - nearEnd));
  if (c > farEnd) c = farEnd;
  float r = SDL_sqrtf((farEnd - c) * (farEnd - c) + k2 * farEnd * farEnd);
  r = SDL_ceilf(r / 2.0f) * 2.0f;
  if (r < 12.0f) r = 12.0f;
  if (r > 48.0f) r = 48.0f;
  for (int i = 0; i < 3; i++) {
    centre[i] = eye[i] + dir[i] * c;
  }
  *radius = r;
}

/* How high a mark stands over the horizon in a frame, in degrees: its own
 * height, else both marks' height, else the built-in. */
static float scene3dSkyMarkHeight(const Scene3dGpuFrame *frame, int m) {
  const uint32_t own = m == SCENE3D_SKY_NORTH ? SCENE3D_SKY_NORTH_HEIGHT
                                              : SCENE3D_SKY_SOUTH_HEIGHT;
  if (frame->skyFlags & own) return frame->markHeights[m];
  if (frame->skyFlags & SCENE3D_SKY_HEIGHT) return frame->markHeight;
  return SCENE3D_SKY_BUILT_IN_HEIGHT;
}

/* How far round the sky a frame turns its marks, in degrees clockwise. */
static float scene3dSkyMarkBearing(const Scene3dGpuFrame *frame) {
  return (frame->skyFlags & SCENE3D_SKY_BEARING) ? frame->markBearing : 0.0f;
}

/* The marks in the sky for a frame: due north the sun, due south a pale
 * moon, each in the frame's own colour, size and glow where it gives them,
 * and each drawn from the skin's image where there is one. The sun is the
 * light's colour, tinted warm, and in a finished frame bright enough over
 * white to glow. */
static void scene3dSkyMarks(const Scene3dGpu *gpu, const Scene3dGpuFrame *frame,
                            Scene3dSkyUniforms *su, const float sunTint[3],
                            float brightest) {
  static const float kMoon[3] = {SCENE3D_SKY_MOON_R, SCENE3D_SKY_MOON_G,
                                 SCENE3D_SKY_MOON_B};
  static const uint32_t kColour[2] = {SCENE3D_SKY_NORTH_COLOUR,
                                      SCENE3D_SKY_SOUTH_COLOUR};
  static const uint32_t kSize[2] = {SCENE3D_SKY_NORTH_SIZE,
                                    SCENE3D_SKY_SOUTH_SIZE};
  static const uint32_t kGlow[2] = {SCENE3D_SKY_NORTH_GLOW,
                                    SCENE3D_SKY_SOUTH_GLOW};
  static const float kSizeBuiltIn[2] = {SCENE3D_SKY_BUILT_IN_NORTH_SIZE,
                                        SCENE3D_SKY_BUILT_IN_SOUTH_SIZE};
  static const float kGlowBuiltIn[2] = {SCENE3D_SKY_BUILT_IN_NORTH_GLOW,
                                        SCENE3D_SKY_BUILT_IN_SOUTH_GLOW};
  for (int m = 0; m < 2; m++) {
    const bool image = gpu->skyImages[m] != NULL;
    const float height = scene3dSkyMarkHeight(frame, m);
    const float size = (frame->skyFlags & kSize[m]) ? frame->markSize[m]
                                                     : kSizeBuiltIn[m];
    scene3dLookSkyMarkWayAt(m, height, scene3dSkyMarkBearing(frame),
                            su->markWay[m], su->markRight[m], su->markUp[m]);
    su->markWay[m][3] = SDL_tanf(size * 0.5f * 0.017453292519943295f);
    su->markRight[m][3] = (frame->skyFlags & kGlow[m]) ? frame->markGlow[m]
                                                        : kGlowBuiltIn[m];
    su->markUp[m][3] = image ? 2.0f : (float)m;
    for (int i = 0; i < 3; i++) {
      float built;
      if (image) {
        built = 1.0f;
      } else if (m == SCENE3D_SKY_NORTH) {
        built = sunTint[i] * (brightest > 0.0f
                                  ? frame->lightColour[i] / brightest
                                  : 1.0f);
      } else {
        built = kMoon[i];
      }
      su->markColour[m][i] =
          (frame->skyFlags & kColour[m]) ? frame->markColour[m][i] : built;
    }
    /* A finished frame glows round what is brighter than white: the sun's
     * disc is made so, the moon's a little, an image not at all. */
    su->markColour[m][3] = image || !gpu->finish ? 1.0f
                           : m == SCENE3D_SKY_NORTH ? 2.5f
                                                    : 1.2f;
  }
}

static void scene3dSunShafts(Scene3dGpu *gpu, const Scene3dGpuFrame *frame,
                             float aspect, const float *way, float shine,
                             const float sunLight[3]);

/* The rich lighting's finish for a frame (the air's colours, the sun, the
 * wider glow and the darkened corners of the picture) and high bloom's
 * shafts of light from the sun, over what the plain finish has filled.
 * Without a sky there is no sun to glow towards. */
static void scene3dFinishUltra(Scene3dGpu *gpu, const Scene3dGpuFrame *frame,
                               const Scene3dGpuTarget *target,
                               Scene3dFinalUniforms *ff, const float inverse[16],
                               const float look[3], const float zenith[3],
                               const float horizon[4]) {
  const float *way = gpu->skyUniforms.markWay[0];
  float shine = 0.0f;
  if (gpu->skyOn) {
    /* Strongest with the sun up, and nothing once it is below the
     * horizon. */
    shine = (way[1] + 0.05f) / 0.20f;
    shine = shine < 0.0f ? 0.0f : shine > 1.0f ? 1.0f : shine;
  }
  float brightest = 0.0f, sunLight[3];
  for (int i = 0; i < 3; i++) {
    sunLight[i] = gpu->skyOn ? gpu->skyUniforms.markColour[0][i]
                             : frame->lightColour[i];
    if (sunLight[i] > brightest) brightest = sunLight[i];
  }
  for (int i = 0; i < 3; i++) {
    sunLight[i] = brightest > 0.0f ? sunLight[i] / brightest : 1.0f;
  }
  if (gpu->detail.bloom >= SCENE3D_BLOOM_HIGH) {
    scene3dSunShafts(gpu, frame, ff->picture[0], way, shine, sunLight);
  }
  if (!gpu->detail.lighting) {
    return;
  }
  SDL_memcpy(ff->invViewProj, inverse, sizeof ff->invViewProj);
  for (int i = 0; i < 3; i++) {
    ff->cloudEye[i] = frame->cameraPos[i];
    ff->cloudLook[i] = look[i];
    ff->air[i] = horizon[i];
    ff->airHigh[i] = zenith[i];
    ff->sunWay[i] = gpu->skyOn ? way[i] : ff->cloudSun[i];
  }
  /* The way to the sun for the clouds' light, where the clouds left it. */
  if (ff->cloudSun[0] == 0.0f && ff->cloudSun[1] == 0.0f &&
      ff->cloudSun[2] == 0.0f) {
    for (int i = 0; i < 3; i++) {
      ff->cloudSun[i] = ff->sunWay[i];
    }
  }
  for (int i = 0; i < 3; i++) {
    ff->sunLight[i] = sunLight[i];
  }
  ff->air[3] = 1.0f;
  bool fogged = frame->fogEnd > frame->fogStart;
  ff->airHigh[3] = fogged ? frame->fogStart : 60.0f;
  ff->sunLight[3] = fogged ? frame->fogEnd : 120.0f;
  ff->sunWay[3] = shine;
  ff->texel[0] = 1.0f / (float)target->openWidth;
  ff->texel[1] = 1.0f / (float)target->openHeight;
  ff->texel[2] = 1.0f / (float)target->wideWidth;
  ff->texel[3] = 1.0f / (float)target->wideHeight;
  /* The wider glow, which high bloom makes. */
  ff->grade[0] = gpu->glowOn && gpu->detail.bloom >= SCENE3D_BLOOM_HIGH
                     ? 0.50f
                     : 0.0f;
  ff->grade[1] = 0.20f;
  ff->grade[2] = gpu->miniature ? 1.0f : 0.0f;
  ff->grade[3] = SCENE3D_BACKDROP_SEA_LEVEL - frame->seaDrop;
}

/* What takes the bright part with high bloom: shafts of light from the sun
 * where it is in front of the eye, by where it is in the picture. aspect is
 * the picture's width over its height, way the way to the sun, shine how
 * strong it is and sunLight its colour, 1 at its strongest. */
static void scene3dSunShafts(Scene3dGpu *gpu, const Scene3dGpuFrame *frame,
                             float aspect, const float *way, float shine,
                             const float sunLight[3]) {
  Scene3dBloomUniforms *bu = &gpu->brightUniforms;
  SDL_zerop(bu);
  bu->ultra[0] = 1.0f;
  bu->sun[3] = aspect;
  if (shine > 0.0f) {
    float clip[4];
    scene3dMatTransform(clip, frame->viewProj,
                        frame->cameraPos[0] + way[0] * 1000.0f,
                        frame->cameraPos[1] + way[1] * 1000.0f,
                        frame->cameraPos[2] + way[2] * 1000.0f, 1.0f);
    if (clip[3] > 1e-4f) {
      bu->ultra[1] = clip[0] / clip[3] * 0.5f + 0.5f;
      bu->ultra[2] = 0.5f - clip[1] / clip[3] * 0.5f;
      bu->ultra[3] = 0.45f * shine;
      for (int i = 0; i < 3; i++) {
        bu->sun[i] = sunLight[i];
      }
    }
  }
}

/* The standard deviations of the blur of ground out of sight at a
 * sightBlur of 1, a little out of focus, and of the focus blurs by distance
 * at their own strength, as parts of the picture's height. */
#define SCENE3D_SIGHT_SPREAD 0.0018f
#define SCENE3D_FOCUS_SPREAD 0.008f

/* Which focus blur a frame is drawn with (SCENE3D_FOCUS_*), and how strong:
 * a frame's strength of 0 is the blur's own. */
static uint32_t scene3dFrameFocus(const Scene3dGpu *gpu,
                                  const Scene3dGpuFrame *frame,
                                  float *strength) {
  *strength = frame->focusStrength > 0.0f ? frame->focusStrength : 1.0f;
  return scene3dDetailFocusDrawn(&gpu->detail, frame->focusBlur, *strength);
}

/* The blur of ground out of sight, the line round what is in sight, and
 * where the frame's kind is drawn (Scene3dDetail.focusKinds) the focus blurs
 * by distance, for a finished frame. Each is a
 * smooth blur of one width (scene3dSoftBlur), of which each pixel takes a
 * part (sightAmount and focusAmount in scene3d_final.frag.hlsl). The focus
 * blurs keep the place followed and the ground within three squares of it
 * sharp:
 *   SCENE3D_FOCUS_DEPTH  blurs what is more than two squares nearer or
 *     further than the place followed, by how far beyond that it is over its
 *     own distance from the eye, as a lens does: the ground near the eye
 *     most, the far ground and the sky the most it goes.
 *   SCENE3D_FOCUS_CLOSE  the same, a third wider, with the sharp distance a
 *     square and a half either way, with the camera low; looking further
 *     down it weakens and the sharp distance widens, to nothing looking
 *     straight down.
 *   SCENE3D_FOCUS_BAND  blurs by how far a point is from the place followed
 *     along the ground, up or down the picture, over its own distance from
 *     the eye, as a lens tilted to stand its sharp plane upright across the
 *     picture would: sharp across the picture in a band through that place
 *     a seventh of the picture's height in the ground it shows, and whole by
 *     the top of a picture looking straight down. */
static void scene3dFinishBlurs(Scene3dGpu *gpu, const Scene3dGpuFrame *frame,
                               const Scene3dGpuTarget *target,
                               Scene3dFinalUniforms *ff,
                               const float inverse[16], const float look[3],
                               float spread) {
  float height = (float)target->height;
  bool sightOn = frame->sightBlur > 0.0f;
  bool lineOn = (frame->flags & SCENE3D_FRAME_SIGHT_LINE) != 0;
  float strength;
  uint32_t focusKind = scene3dFrameFocus(gpu, frame, &strength);
  bool focusOn = focusKind != SCENE3D_FOCUS_BUILT_IN &&
                 focusKind != SCENE3D_FOCUS_OFF;
  if (!sightOn && !lineOn && !focusOn) {
    return;
  }
  /* The place each pixel shows is worked out from these. */
  SDL_memcpy(ff->invViewProj, inverse, sizeof ff->invViewProj);
  for (int i = 0; i < 3; i++) {
    ff->cloudEye[i] = frame->cameraPos[i];
    ff->cloudLook[i] = look[i];
  }
  float focusAlong = 0.0f;
  for (int i = 0; i < 3; i++) {
    focusAlong += (frame->followed[i] - frame->cameraPos[i]) * look[i];
  }
  if (focusAlong < 0.5f) focusAlong = 0.5f;
  SDL_memcpy(ff->focusAt, frame->followed, 3 * sizeof(float));
  ff->focusAt[3] = focusAlong;
  ff->focusWay[3] = height;
  if (sightOn) {
    float blur = frame->sightBlur > 2.0f ? 2.0f : frame->sightBlur;
    gpu->sightSigma = SCENE3D_SIGHT_SPREAD * height * blur;
    ff->sight[0] = 1.0f;
    ff->sight[1] = SCENE3D_SIGHT_SPREAD * blur;
  }
  ff->sight[3] = lineOn ? 1.0f : 0.0f;
  if (!focusOn) {
    return;
  }
  float aspect = ff->picture[0];
  float halfUp = spread / SDL_sqrtf(1.0f + aspect * aspect);
  float sigma = SCENE3D_FOCUS_SPREAD * height * strength;
  float band = 2.0f, grow = 2.0f, part = 1.0f;
  if (focusKind == SCENE3D_FOCUS_CLOSE) {
    float down = (-look[1] - 0.45f) / 0.52f;
    down = down < 0.0f ? 0.0f : down > 1.0f ? 1.0f : down;
    float low = 1.0f - down * down * (3.0f - 2.0f * down);
    sigma *= 1.35f;
    part = low;
    band = 4.5f - 3.0f * low;
    grow = 1.0f + 1.5f * low;
  } else if (focusKind == SCENE3D_FOCUS_BAND) {
    /* Half the picture's height in squares at the place followed: the sharp
     * band is a little of it, and the blur is whole by the top of a picture
     * looking straight down. */
    float shown = focusAlong * halfUp;
    band = 0.15f * shown > 2.5f ? 0.15f * shown : 2.5f;
    grow = 1.0f / (0.85f * (halfUp > 0.05f ? halfUp : 0.05f));
  }
  /* A turn to straight down takes these away as it takes the blur at the
   * top and bottom away. */
  float cut = frame->tiltShiftCut;
  cut = cut < 0.0f ? 0.0f : cut > 1.0f ? 1.0f : cut;
  part *= 1.0f - cut;
  if (part <= 0.0f) {
    return;
  }
  gpu->focusSigma = sigma;
  ff->focus[0] = (float)focusKind;
  ff->focus[1] = part;
  ff->focus[2] = band;
  ff->focus[3] = grow;
  ff->sight[2] = sigma / height;
  /* Up the picture along the ground: between two points above and below its
   * middle, which looking straight down is the way the top of the picture
   * faces and otherwise the way the eye looks. */
  float upper[4], lower[4];
  scene3dMatTransform(upper, inverse, 0.0f, 0.5f, 1.0f, 1.0f);
  scene3dMatTransform(lower, inverse, 0.0f, -0.5f, 1.0f, 1.0f);
  float wx = look[0], wz = look[2];
  if (SDL_fabsf(upper[3]) > 1e-12f && SDL_fabsf(lower[3]) > 1e-12f) {
    wx = upper[0] / upper[3] - lower[0] / lower[3];
    wz = upper[2] / upper[3] - lower[2] / lower[3];
  }
  float wlen = SDL_sqrtf(wx * wx + wz * wz);
  ff->focusWay[0] = wlen > 1e-6f ? wx / wlen : 0.0f;
  ff->focusWay[1] = 3.0f;
  ff->focusWay[2] = wlen > 1e-6f ? wz / wlen : -1.0f;
}

/* The lights from blasts a frame is lit with: of those the entity builder
 * gives, the ones whose reach comes into the picture, picked by how bright
 * each is and how near the eye (scene3dBlastLightsPick), up to `most`. */
static void scene3dBlastLights(const Scene3dGpu *gpu,
                               Scene3dFragmentUniforms *fu, int most) {
  Scene3dBlastLight all[SCENE3D_BLAST_LIGHTS_MAX];
  int picked[SCENE3D_GPU_BLASTS];
  int count = scene3dEntitiesLightsIn(gpu->entities, all,
                                      SCENE3D_BLAST_LIGHTS_MAX);
  int used;
  if (most > SCENE3D_GPU_BLASTS) most = SCENE3D_GPU_BLASTS;
  used = scene3dBlastLightsPick(all, count, gpu->cameraPos, gpu->planes, most,
                                picked);
  for (int i = 0; i < used; i++) {
    const Scene3dBlastLight *l = &all[picked[i]];
    for (int c = 0; c < 3; c++) {
      fu->blastAt[i][c] = l->pos[c];
      fu->blastColour[i][c] = l->rgb[c];
    }
    fu->blastAt[i][3] = l->reach;
    fu->blastColour[i][3] = (float)l->wallCount;
    for (int w = 0; w < SCENE3D_BLAST_WALLS; w++) {
      for (int c = 0; c < 4; c++) {
        fu->blastWall[i * SCENE3D_BLAST_WALLS + w][c] = l->walls[w][c];
      }
      fu->blastTop[i][w] = l->wallTop[w];
    }
  }
  fu->blast[0] = (float)used;
}

/* What pushes small things on the ground aside in a frame with the full
 * effects: of those the entity builder gives, the nearest the eye, up to
 * SCENE3D_GPU_PUSHES; tanks before explosions at the same distance. None
 * with fewer effects. */
static void scene3dPushes(const Scene3dGpu *gpu, Scene3dVertexUniforms *vu) {
  Scene3dPush all[SCENE3D_PUSHES_MAX];
  float score[SCENE3D_PUSHES_MAX];
  int count = 0, used = 0;
  SDL_zeroa(vu->push);
  SDL_zeroa(vu->pushTail);
  if (gpu->detail.effects < SCENE3D_EFFECTS_FULL) return;
  count = scene3dEntitiesPushesIn(gpu->entities, all, SCENE3D_PUSHES_MAX);
  for (int i = 0; i < count; i++) {
    float dx = all[i].pos[0] - gpu->cameraPos[0];
    float dz = all[i].pos[2] - gpu->cameraPos[2];
    score[i] = dx * dx + dz * dz + (all[i].blast ? 0.5f : 0.0f);
  }
  while (used < SCENE3D_GPU_PUSHES) {
    int best = -1;
    for (int i = 0; i < count; i++) {
      if (score[i] >= 0.0f && (best < 0 || score[i] < score[best])) best = i;
    }
    if (best < 0) break;
    vu->push[used][0] = all[best].pos[0];
    vu->push[used][1] = all[best].pos[2];
    vu->push[used][2] = all[best].reach;
    vu->push[used][3] = all[best].blast ? -1.0f : 1.0f;
    vu->pushTail[used][0] = all[best].tail[0];
    vu->pushTail[used][1] = all[best].tail[1];
    vu->pushTail[used][2] = all[best].power;
    score[best] = -1.0f;
    used++;
  }
}

float scene3dGpuClock(float frameTime) {
  /* A frame that gives no time is drawn by this clock, kept under an hour so
   * the float holds a millisecond. */
  return frameTime != 0.0f ? frameTime
                           : (float)(SDL_GetTicks() % 3600000u) / 1000.0f;
}

/* Lays the squares filling out as the flood map (scene3dEntitiesFloodMapIn)
 * and sends it to its texture when it has changed: a grid of 129 by 129
 * points of four floats, 266 KB, sent only as a square starts or a body
 * stops filling, never every frame. The texture is made the first time a
 * square fills, and is bound for every draw of the scene's own shaders,
 * read with Load (no filtering, so any format support will do). */
static void scene3dFloodMapSend(Scene3dGpu *gpu) {
  const Uint32 side = SCENE3D_FLOOD_MAP_SIDE;
  const Uint32 size = side * side * 4u * (Uint32)sizeof(float);
  uint32_t revision = gpu->floodRevision;
  int x = gpu->floodX, y = gpu->floodY;
  if (gpu->floodTexels == NULL) {
    gpu->floodTexels = (float (*)[4])SDL_calloc(side * side, sizeof(float) * 4);
    if (gpu->floodTexels == NULL) {
      gpu->flooding = 0;
      return;
    }
    revision = gpu->floodRevision = UINT32_MAX;
  }
  gpu->flooding = scene3dEntitiesFloodMapIn(gpu->entities, gpu->floodTexels,
                                            &gpu->floodX, &gpu->floodY,
                                            &gpu->floodClock,
                                            &gpu->floodRevision);
  if (gpu->flooding == 0) {
    return;
  }
  if (gpu->floodMap == NULL) {
    SDL_GPUTextureCreateInfo info;
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = side;
    info.height = side;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    gpu->floodMap = scene3dVramCreateTexture(gpu->device, &info,
                                             SCENE3D_VRAM_GROUND);
    if (gpu->floodMap == NULL) {
      SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: flood map: %s",
                   SDL_GetError());
      gpu->flooding = 0;
      return;
    }
    revision = gpu->floodRevision + 1u;
  }
  if (revision != gpu->floodRevision || x != gpu->floodX ||
      y != gpu->floodY) {
    if (!scene3dUpload(gpu, gpu->floodTexels, size, NULL, gpu->floodMap,
                       side, side, 0, scene3dUploadInto(gpu))) {
      gpu->flooding = 0;
    }
  }
}

/* The flood map's binding, or plain white before there is one (read only
 * while a square is filling, when there is). */
static void scene3dFloodBinding(const Scene3dGpu *gpu,
                                SDL_GPUTextureSamplerBinding *binding) {
  binding->texture = gpu->floodMap != NULL ? gpu->floodMap : gpu->white;
  binding->sampler = gpu->samplerNearest;
}

/* Lets go of the images of a target that frames drawn with the detail values
 * in use no longer draw into, once, when what they need changes: a drop from
 * ultra quality gives back the distances and the blurs' images. The cut mask
 * and its depth go at any such change too, as every quality may draw them
 * but most frames do not. They are made again the first time a frame wants
 * them. A frame already handed over keeps what it reads until the GPU is
 * done with it. */
static void scene3dTargetKeepNeeded(Scene3dGpu *gpu, Scene3dGpuTarget *target,
                                    uint32_t needs) {
  if (needs == target->needs) {
    return;
  }
  target->needs = needs;
  scene3dVramReleaseTexture(gpu->device, target->cutMask);
  scene3dVramReleaseTexture(gpu->device, target->cutDepth);
  target->cutMask = NULL;
  target->cutDepth = NULL;
  if (!(needs & SCENE3D_NEEDS_SOLID)) {
    scene3dVramReleaseTexture(gpu->device, target->solid);
    target->solid = NULL;
    scene3dTargetDropHalf(gpu, target);
  }
  if (!(needs & SCENE3D_NEEDS_DISTANCE)) {
    scene3dVramReleaseTexture(gpu->device, target->distance);
    scene3dVramReleaseTexture(gpu->device, target->msaaDistance);
    target->distance = NULL;
    target->msaaDistance = NULL;
  }
  if (!(needs & SCENE3D_NEEDS_BLURS)) {
    for (int i = 0; i < 2; i++) {
      scene3dVramReleaseTexture(gpu->device, target->sightSoft[i]);
      scene3dVramReleaseTexture(gpu->device, target->focusSoft[i]);
      target->sightSoft[i] = NULL;
      target->focusSoft[i] = NULL;
    }
  }
}

/* Lets go of the shadow maps the detail values in use do not draw into, once
 * the one they do is there (until then a frame may fall back on another), or
 * of all of them with shadows off. */
static void scene3dShadowMapsKeepNeeded(Scene3dGpu *gpu, int shadows) {
  int keep = scene3dDetailShadowMap(shadows);
  if (keep >= 0 && gpu->shadowMaps[keep] == NULL) {
    return;
  }
  for (int i = 0; i < SCENE3D_SHADOW_SIZES; i++) {
    if (i != keep && gpu->shadowMaps[i] != NULL) {
      scene3dVramReleaseTexture(gpu->device, gpu->shadowMaps[i]);
      gpu->shadowMaps[i] = NULL;
    }
  }
}

bool scene3dGpuFrameBegin(Scene3dGpu *gpu, Scene3dGpuTarget *target,
                          const Scene3dGpuFrame *frame) {
  if (gpu == NULL || target == NULL || frame == NULL || gpu->cmd != NULL) {
    return false;
  }
  /* A lost device is not asked again. */
  if (scene3dGpuLost(gpu)) {
    return false;
  }
  gpu->cmd = SDL_AcquireGPUCommandBuffer(gpu->device);
  if (gpu->cmd == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: command buffer: %s",
                 SDL_GetError());
    scene3dGpuCountFrame(gpu, false);
    return false;
  }

  /* What the frame is drawn with: its own values, or its quality's; a
   * quality forced from the environment wins over both. */
  if (frame->detail != NULL && gpu->forcedQuality == 0) {
    gpu->detail = *frame->detail;
  } else {
    scene3dDetailOfQuality(gpu->forcedQuality != 0 ? gpu->forcedQuality
                                                   : frame->quality,
                           &gpu->detail);
  }
  const Scene3dDetail *detail = &gpu->detail;
  gpu->miniature = frame->style == SCENE3D_STYLE_MINIATURE;
  if (frame->palette != NULL) {
    gpu->palette = frame->palette;
  } else {
    scene3dPaletteBuiltIn(&gpu->paletteBuiltIn);
    gpu->palette = &gpu->paletteBuiltIn;
  }
  /* In the miniature look the frame is drawn with its sky and haze held to
   * the palette, and in any look a skin asks for it in. */
  Scene3dGpuFrame held;
  if ((gpu->miniature && !(frame->flags & SCENE3D_FRAME_SKY_FREE)) ||
      (frame->flags & SCENE3D_FRAME_SKY_HELD)) {
    held = *frame;
    scene3dUltraSky(&held, gpu->palette);
    frame = &held;
  }
  /* The entity builder makes the effects these values ask for, and its
   * marks are drawn in a frame it was built for. */
  scene3dEntitiesSetDetailIn(gpu->entities, detail);
  scene3dEntitiesSetStyleIn(gpu->entities, frame->style);
  gpu->detailDistance = detail->trees == SCENE3D_TREES_LOW    ? 8.0f
                        : detail->trees == SCENE3D_TREES_HIGH ? 18.0f
                                                              : 12.0f;
  gpu->fewerTrees = detail->trees == SCENE3D_TREES_LOW;
  gpu->tuftDistance = detail->trees == SCENE3D_TREES_LOW    ? 0.0f
                      : detail->trees == SCENE3D_TREES_HIGH ? 16.0f
                                                            : 11.0f;
  bool built = scene3dEntitiesTakeBuiltIn(gpu->entities);
  gpu->marksThisFrame = built && !gpu->marksOff;
  gpu->target = target;
  bool finish = gpu->finalPipeline != NULL && detail->finish &&
                !(frame->flags & SCENE3D_FRAME_NO_FINISH);
  if (!scene3dTargetKeepDrawn(gpu, target, finish)) {
    SDL_CancelGPUCommandBuffer(gpu->cmd);
    gpu->cmd = NULL;
    scene3dGpuCountFrame(gpu, false);
    return false;
  }
  gpu->finish = finish && target->bright != NULL;
  gpu->contactOn = false;
  SDL_GPUTexture *single = gpu->finish ? target->bright : target->colour;
  SDL_GPUTexture *multi = gpu->finish ? target->msaaBright : target->msaaColour;
  /* With the full effects, whose puffs are soft, the solid picture is a pass
   * of its own (softPass), and the image its distances are kept in is made
   * the first time. */
  scene3dTargetKeepNeeded(gpu, target, scene3dDetailTargetNeeds(detail));
  gpu->softOn = false;
  gpu->softPass = detail->effects >= SCENE3D_EFFECTS_FULL && gpu->finish;
  if (gpu->softPass && target->solid == NULL) {
    SDL_GPUTextureCreateInfo solidInfo;
    SDL_zero(solidInfo);
    solidInfo.type = SDL_GPU_TEXTURETYPE_2D;
    solidInfo.format = SCENE3D_BRIGHT_FORMAT;
    solidInfo.usage =
        SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    solidInfo.width = (Uint32)target->width;
    solidInfo.height = (Uint32)target->height;
    solidInfo.layer_count_or_depth = 1;
    solidInfo.num_levels = 1;
    solidInfo.sample_count = SDL_GPU_SAMPLECOUNT_1;
    target->solid = scene3dVramCreateTexture(gpu->device, &solidInfo,
                                             SCENE3D_VRAM_TARGETS);
    gpu->texturesMade++;
  }
  gpu->softPass = gpu->softPass && target->solid != NULL;
  gpu->halfMade = false;
  /* For the detailed corner shading the distances are drawn as full floats
   * as well, into an image made the first time, multisampled as the picture
   * is. */
  bool exact = detail->contact >= SCENE3D_CONTACT_DETAILED && gpu->finish &&
               gpu->pipelines[2][0] != NULL;
  if (exact && target->distance == NULL) {
    SDL_GPUTextureCreateInfo info;
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SCENE3D_DISTANCE_FORMAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = (Uint32)target->width;
    info.height = (Uint32)target->height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    target->distance = scene3dVramCreateTexture(gpu->device, &info,
                                                SCENE3D_VRAM_TARGETS);
    gpu->texturesMade++;
    if (target->distance != NULL && gpu->sampleCount != SDL_GPU_SAMPLECOUNT_1) {
      info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
      info.sample_count = gpu->sampleCount;
      target->msaaDistance = scene3dVramCreateTexture(gpu->device, &info,
                                                      SCENE3D_VRAM_TARGETS);
      gpu->texturesMade++;
      if (target->msaaDistance == NULL) {
        scene3dVramReleaseTexture(gpu->device, target->distance);
        target->distance = NULL;
      }
    }
  }
  exact = exact && target->distance != NULL;
  gpu->drawSet = !gpu->finish ? 0 : exact ? 2 : 1;

  SDL_GPUColorTargetInfo colour[2];
  SDL_zeroa(colour);
  colour[0].clear_color.r = frame->clearColour[0];
  colour[0].clear_color.g = frame->clearColour[1];
  colour[0].clear_color.b = frame->clearColour[2];
  colour[0].clear_color.a =
      gpu->finish ? SCENE3D_DISTANCE_NOTHING : frame->clearColour[3];
  /* None of the target's images is cycled, here or in any later pass of the
   * frame. Each is cleared or drawn over whole every frame, and only by
   * command buffers of this device, which the 2D renderer that shows
   * `colour` uses as well, so the GPU writes it only after the last frame's
   * reads are done. Cycled, SDL would keep a full-size copy of each for
   * every frame still on the GPU, and of a blur's images for every time a
   * frame draws into them, until the target goes. */
  colour[0].load_op = SDL_GPU_LOADOP_CLEAR;
  if (multi != NULL) {
    colour[0].texture = multi;
    colour[0].store_op = SDL_GPU_STOREOP_RESOLVE;
    colour[0].resolve_texture = single;
  } else {
    colour[0].texture = single;
    colour[0].store_op = SDL_GPU_STOREOP_STORE;
  }

  SDL_GPUDepthStencilTargetInfo depth;
  SDL_zero(depth);
  depth.texture = target->depth;
  depth.clear_depth = 1.0f;
  depth.load_op = SDL_GPU_LOADOP_CLEAR;
  depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
  depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
  depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  if (gpu->softPass) {
    /* The solid picture is kept for the second pass, and resolved into the
     * image of its distances; the second pass resolves into the bright
     * image. Without multisampling the bright image is drawn into and
     * copied. */
    depth.store_op = SDL_GPU_STOREOP_STORE;
    if (multi != NULL) {
      colour[0].store_op = SDL_GPU_STOREOP_RESOLVE_AND_STORE;
      colour[0].resolve_texture = target->solid;
    }
  }
  if (exact) {
    /* Kept for the second pass where there is one, which resolves it. */
    colour[1].clear_color.r = SCENE3D_DISTANCE_NOTHING;
    colour[1].load_op = SDL_GPU_LOADOP_CLEAR;
    if (target->msaaDistance != NULL) {
      colour[1].texture = target->msaaDistance;
      colour[1].store_op =
          gpu->softPass ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_RESOLVE;
      colour[1].resolve_texture = target->distance;
    } else {
      colour[1].texture = target->distance;
      colour[1].store_op = SDL_GPU_STOREOP_STORE;
    }
  }

  gpu->pass = SDL_BeginGPURenderPass(gpu->cmd, colour, exact ? 2 : 1, &depth);
  if (gpu->pass == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: render pass: %s",
                 SDL_GetError());
    SDL_CancelGPUCommandBuffer(gpu->cmd);
    gpu->cmd = NULL;
    return false;
  }
  gpu->boundPipeline = -1;
  gpu->keptCount = 0;
  SDL_zero(gpu->stats);
  SDL_memcpy(gpu->cameraPos, frame->cameraPos, sizeof gpu->cameraPos);

  /* The six sides of what the picture shows, from the rows of viewProj:
   * left, right, bottom, top, near and far. */
  {
    const float *m = frame->viewProj;
    for (int side = 0; side < 6; side++) {
      int row = side / 2;
      float sign = (side & 1) ? -1.0f : 1.0f;
      float *plane = gpu->planes[side];
      for (int k = 0; k < 4; k++) {
        float w = m[k * 4 + 3], v = m[k * 4 + row];
        /* Depth runs 0..1, so the near side is the depth row alone. */
        plane[k] = side == 4 ? v : w + sign * v;
      }
      float len = SDL_sqrtf(plane[0] * plane[0] + plane[1] * plane[1] +
                            plane[2] * plane[2]);
      if (len > 1e-12f) {
        for (int k = 0; k < 4; k++) {
          plane[k] /= len;
        }
      }
    }
  }

  SDL_memcpy(gpu->vertexUniforms.viewProj, frame->viewProj,
             sizeof gpu->vertexUniforms.viewProj);

  Scene3dFragmentUniforms *fu = &gpu->fragmentUniforms;
  SDL_zerop(fu);
  float lx = frame->lightDir[0], ly = frame->lightDir[1], lz = frame->lightDir[2];
  float len = SDL_sqrtf(lx * lx + ly * ly + lz * lz);
  if (len > 0.0f) {
    fu->lightDir[0] = lx / len;
    fu->lightDir[1] = ly / len;
    fu->lightDir[2] = lz / len;
  }
  for (int i = 0; i < 3; i++) {
    fu->lightColour[i] = frame->lightColour[i];
    fu->ambient[i] = frame->ambient[i];
    fu->fogColour[i] = frame->fogColour[i];
    fu->cameraPos[i] = frame->cameraPos[i];
  }
  /* The skin's SunCurve (scene3d.frag.hlsl's sunFacing), 0 for none. */
  fu->lightColour[3] = frame->sunCurve;
  fu->deep[0] = frame->waterAbsorption;
  fu->deep[1] = frame->waterLevel;
  fu->deep[2] = frame->riverBedDepth > 0.0f ? frame->riverBedDepth
                                            : SCENE3D_RIVER_DEPTH;
  fu->deep[3] = SCENE3D_RIVER_LEVEL;
  for (int i = 0; i < 3; i++) fu->abyss[i] = frame->waterAbyss[i];
  for (int i = 0; i < 3; i++) {
    fu->dirtDark[i] = frame->riverDirtDark[i];
    fu->dirtSpeck[i] = frame->riverDirtSpeck[i];
    fu->dirtBed[i] = frame->riverDirtBed[i];
    fu->dirtSeaBed[i] = frame->riverDirtSeaBed[i];
  }
  fu->dirtDark[3] = frame->riverDirt ? 1.0f : 0.0f;
  fu->dirtSpeck[3] = frame->riverAbsorption;
  fu->water[0] = 1.0f - frame->waterFlat;
  fu->water[1] = frame->riverEdge;
  fu->water[2] = 0.35f + 0.65f * frame->riverBankDry;
  fu->water[3] = frame->riverBankSteps;
  fu->waterMore[0] = 1.0f - frame->waterUnblotched;
  /* No window: the east edge below the west. */
  fu->window[2] = -1.0f;
  if (frame->flags & SCENE3D_FRAME_WINDOW) {
    SDL_memcpy(fu->window, frame->window, sizeof fu->window);
  }
  fu->params[0] = frame->fogStart;
  fu->params[1] = frame->fogEnd;
  /* The look of remembered ground, as the ground builder gives it
   * (scene3d_ground.h), for the draws that are coloured by the lit map. A
   * tint that darkens nothing takes none of the colour away, as there. */
  fu->lit[2] = SCENE3D_REMEMBERED_GREY;
  if (frame->flags & SCENE3D_FRAME_REMEMBERED) {
    for (int i = 0; i < 3; i++) {
      fu->litTint[i] = frame->rememberedTint[i];
    }
    if (fu->litTint[0] >= 1.0f && fu->litTint[1] >= 1.0f &&
        fu->litTint[2] >= 1.0f) {
      fu->lit[2] = 0.0f;
    }
  } else {
    fu->litTint[0] = (float)SCENE3D_REMEMBERED_R / 255.0f;
    fu->litTint[1] = (float)SCENE3D_REMEMBERED_G / 255.0f;
    fu->litTint[2] = (float)SCENE3D_REMEMBERED_B / 255.0f;
  }
  /* w: what see-through water's alpha is multiplied by, so that the
   * deepest water hides as much as the skin's WaterOpacity says; 1 for the
   * built-in SCENE3D_WATER_OPACITY. */
  fu->litTint[3] = frame->waterOpacity > 0.0f
                       ? frame->waterOpacity / SCENE3D_WATER_OPACITY
                       : 1.0f;
  /* And a river's water over a bed of dirt, as the skin's RiverOpacity
   * says; without it, as the rest. */
  fu->abyss[3] = frame->riverOpacity > 0.0f
                     ? frame->riverOpacity / SCENE3D_WATER_OPACITY
                     : fu->litTint[3];
  /* White water's colour. */
  for (int i = 0; i < 3; i++) {
    fu->foam[i] = (frame->flags & SCENE3D_FRAME_FOAM_COLOUR)
                      ? frame->foamColour[i]
                      : 1.0f;
  }
  /* w: 1 where the grid is drawn on water as on the ground, 0 where the
   * skin keeps it off water (WaterGrid=Off). */
  fu->foam[3] = (frame->flags & SCENE3D_FRAME_NO_WATER_GRID) ? 0.0f : 1.0f;
  /* What each surface of painted ground is drawn with. */
  SDL_memcpy(fu->groundLayer, gpu->groundLayer, sizeof fu->groundLayer);
  SDL_memcpy(fu->groundScale, gpu->groundScale, sizeof fu->groundScale);
  fu->shadow[2] = scene3dGpuClock(frame->time);
  SDL_zeroa(gpu->vertexUniforms.anim);
  /* The vertex shader takes sines of the time at several rates, and a float
   * holding hours of seconds steps too coarsely for those to run smoothly.
   * It is handed the time wrapped to SCENE3D_SWAY_PERIOD, which every one of
   * its rates goes into a whole number of times, so nothing jumps at the
   * wrap. */
  gpu->vertexUniforms.clock[0] =
      (float)SDL_fmod((double)fu->shadow[2], SCENE3D_SWAY_PERIOD);
  /* The wind on trees and ground cover: the shader's own amount, or none
   * with the player's wind setting off. Flags fly either way. Smoke, dust
   * and leaves drift by FX_WIND_X and FX_WIND_Z of scene3d_entities.c and
   * chimney smoke by SCENE3D_CHIMNEY_WIND_* of scene3d_chimney.h, on the
   * CPU, and none of them reads this. */
  gpu->vertexUniforms.clock[1] = gpu->windOff ? 0.0f : 1.0f;
  gpu->vertexUniforms.clock[2] = fu->shadow[2];
  gpu->vertexUniforms.clock[3] = gpu->fewerTrees ? 1.0f : 0.0f;
  /* A whole tree has shrunk into its far crown by the distance at which it
   * is no longer drawn. */
  gpu->vertexUniforms.eye[0] = frame->cameraPos[0];
  gpu->vertexUniforms.eye[1] = frame->cameraPos[1];
  gpu->vertexUniforms.eye[2] = frame->cameraPos[2];
  gpu->vertexUniforms.eye[3] = gpu->detailDistance;
  gpu->vertexUniforms.more[0] = gpu->tuftDistance;
  gpu->vertexUniforms.more[2] =
      detail->water >= SCENE3D_WATER_SWELL ? 1.0f : 0.0f;
  scene3dPushes(gpu, &gpu->vertexUniforms);
  /* No flag is lowered until the frame is told of one. */
  gpu->flagsDown = 0;
  SDL_zeroa(gpu->vertexUniforms.flags);
  SDL_zeroa(gpu->shadowVertexUniforms.flags);
  /* Trees growing where squares have just become forest. */
  SDL_zeroa(gpu->vertexUniforms.grow);
  gpu->growing = scene3dEntitiesGrowingIn(gpu->entities,
                                          gpu->vertexUniforms.grow,
                                          SCENE3D_GROWING_MAX);
  SDL_memcpy(gpu->shadowVertexUniforms.grow, gpu->vertexUniforms.grow,
             sizeof gpu->shadowVertexUniforms.grow);
  /* Craters filling with water: their times, laid out again and sent when
     they change. */
  scene3dFloodMapSend(gpu);
  for (int i = 0; i < 4; i++) {
    float w = i == 0   ? (float)gpu->floodX
              : i == 1 ? (float)gpu->floodY
              : i == 2 ? (float)SCENE3D_FLOOD_MAP_SIDE
                       : 0.0f;
    gpu->vertexUniforms.floodWindow[i] = w;
    gpu->fragmentUniforms.floodWindow[i] = w;
    gpu->shadowVertexUniforms.floodWindow[i] = w;
    gpu->shadowFragmentUniforms.floodWindow[i] = w;
  }
  gpu->vertexUniforms.floodInfo[2] = gpu->floodClock;
  gpu->fragmentUniforms.floodInfo[2] = gpu->floodClock;
  gpu->shadowVertexUniforms.floodInfo[2] = gpu->floodClock;
  gpu->shadowFragmentUniforms.floodInfo[2] = gpu->floodClock;
  /* Where the entity builder has tanks and builders standing, the trees are
   * thinned. Only what the build placed this frame is there: a frame drawn
   * with no build before it thins nothing. */
  SDL_zeroa(fu->fadeAt);
  fu->fade[0] =
      (gpu->marksThisFrame || built) && gpu->thinPipelines[0][0] != NULL &&
              gpu->thinPipelines[0][1] != NULL &&
              (!gpu->finish || (gpu->thinPipelines[gpu->drawSet][0] != NULL &&
                                gpu->thinPipelines[gpu->drawSet][1] != NULL))
          ? (float)scene3dEntitiesClearingsIn(gpu->entities, fu->fadeAt,
                                              SCENE3D_CLEARINGS_MAX)
          : 0.0f;
  /* And which of them is the player's own tank, whose trees between it and
   * the eye are tinged over it rather than grey. */
  SDL_zeroa(gpu->vertexUniforms.occluder);
  {
    int count = (int)(fu->fade[0] + 0.5f);
    int self = count > 0 ? scene3dEntitiesSelfClearingIn(gpu->entities) : -1;
    if (self >= 0 && self < count) {
      for (int k = 0; k < 3; k++) {
        gpu->vertexUniforms.occluder[k] = fu->fadeAt[self][k];
      }
      gpu->vertexUniforms.occluder[3] = SCENE3D_OCCLUDER_TANK_TINT;
    }
  }
  fu->fade[1] = 0.0f;
  fu->fade[2] = SCENE3D_THIN_KEEP;
  fu->fade[3] = SCENE3D_THIN_SOFT;
  gpu->thinnedCount = 0;
  gpu->thinning = false;
  gpu->thinDepth = false;
  gpu->cutCount = 0;
  gpu->cutting = false;
  gpu->walledCount = 0;
  gpu->walling = false;
  gpu->masking = 0;
  gpu->cutBound = false;
  gpu->cutMade = false;
  gpu->cutRect[0] = gpu->cutRect[1] = 1e9f;
  gpu->cutRect[2] = gpu->cutRect[3] = -1e9f;

  /* The sky overhead is the haze's colour made deeper and bluer, unless the
   * frame gives it. */
  float zenith[3];
  if (frame->flags & SCENE3D_FRAME_SKY_TOP) {
    zenith[0] = frame->skyTop[0];
    zenith[1] = frame->skyTop[1];
    zenith[2] = frame->skyTop[2];
  } else {
    zenith[0] = frame->fogColour[0] * 0.42f + 0.02f;
    zenith[1] = frame->fogColour[1] * 0.62f + 0.06f;
    zenith[2] = frame->fogColour[2] * 0.95f + 0.16f;
  }
  for (int i = 0; i < 3; i++) {
    fu->sky[i] = zenith[i];
  }
  fu->sky[3] = gpu->finish ? SCENE3D_GLOW_TIMES : 1.0f;
  fu->more[0] = detail->shadows >= SCENE3D_SHADOWS_HIGH ? 2.0f : 1.0f;
  fu->more[1] = (frame->flags & SCENE3D_FRAME_NO_SKY) ? 0.0f : 1.0f;
  /* With a sky, it and the haze are brighter due north and darker due
   * south, the same at the horizon, so the far ground meets the sky behind
   * it. */
  if (!(frame->flags & SCENE3D_FRAME_NO_SKY)) {
    fu->cameraPos[3] = (frame->skyFlags & SCENE3D_SKY_BRIGHTENING)
                           ? frame->skyBrightening
                           : SCENE3D_SKY_BUILT_IN_BRIGHTENING;
  }
  fu->maps[3] = (frame->skyFlags & SCENE3D_SKY_TURN)
                    ? frame->skyBearing * 0.017453292519943295f
                    : 0.0f;
  fu->shadow[3] = !(frame->flags & SCENE3D_FRAME_GRID) ? 0.0f
                  : frame->gridStrength > 0.0f      ? frame->gridStrength
                                                    : 1.0f;
  /* The lit map's blue is the front of light coming into sight, or, in a
   * frame that shows a host's marks, those marks: 2 says marks. */
  fu->lit[3] = (frame->flags & SCENE3D_FRAME_MARKS) ? 2.0f
                                                    : SCENE3D_REVEAL_FRONT_GLOW;

  /* The rich lighting, and the sky's horizon it reflects; and the
   * miniature look's surfaces, palette and finish. */
  fu->rich[0] = detail->lighting ? 1.0f : 0.0f;
  fu->rich[1] = gpu->miniature ? 1.0f : 0.0f;
  scene3dFillPalette(&gpu->paletteUniforms, gpu->palette);
  for (int i = 0; i < 8; i++) {
    (&gpu->paletteUniforms.materials[0][0])[i] =
        i < SCENE3D_MATSLOTS ? (float)frame->materials[i] : 0.0f;
  }
  gpu->palettePushed = false;
  gpu->palettePushedShadow = false;
  /* Ground out of sight dimmed less, or not at all, at every quality. */
  fu->rich[2] = frame->sightUndim < 0.0f ? 0.0f
                : frame->sightUndim > 1.0f ? 1.0f
                                           : frame->sightUndim;
  /* The wet band and the breathing foam along a shore, as strong as the
   * frame says. */
  fu->rich[3] = frame->shoreBand < 0.0f ? 0.0f
                : frame->shoreBand > 2.0f ? 2.0f
                                          : frame->shoreBand;
  /* Light from blasts, as much of it as the quality's values get. */
  int blastLights =
      scene3dBlastLightsMost(scene3dBlastLightOfDetail(detail));
  if (blastLights > 0) scene3dBlastLights(gpu, fu, blastLights);
  if (detail->lighting) {
    fu->blast[2] = 1.0f / (float)target->width;
    fu->blast[3] = 1.0f / (float)target->height;
  }
  for (int i = 0; i < 3; i++) {
    fu->horizon[i] = (frame->flags & SCENE3D_FRAME_SKY_HORIZON)
                         ? frame->skyHorizon[i]
                         : frame->fogColour[i];
  }
  /* w: 1 where the grid is drawn lighter than dark ground (a skin's
   * Grid=On). */
  fu->horizon[3] = (frame->flags & SCENE3D_FRAME_GRID_LIGHT) ? 1.0f : 0.0f;
  /* The sea beyond the map, coloured as the sky below does it. */
  {
    static const float kFarSea[3] = {SCENE3D_FAR_SEA_R, SCENE3D_FAR_SEA_G,
                                     SCENE3D_FAR_SEA_B};
    float ultraSea[3];
    scene3dUltraFarSea(ultraSea, gpu->palette);
    const float *farSea = (frame->flags & SCENE3D_FRAME_FAR_SEA)
                              ? frame->farSea
                          : gpu->miniature ? ultraSea
                                           : kFarSea;
    for (int i = 0; i < 3; i++) {
      fu->farSea[i] = farSea[i] * (frame->ambient[i] +
                                   0.6f * frame->lightColour[i]);
    }
    /* w: 1 where the skin keeps the grid off plain level tops
     * (RoofGrid=Off). */
    fu->farSea[3] = (frame->flags & SCENE3D_FRAME_NO_ROOF_GRID) ? 1.0f : 0.0f;
  }
  /* The sun the sky draws, which the water's glint runs towards. */
  if (!(frame->flags & SCENE3D_FRAME_NO_SKY)) {
    float right[3], up[3];
    scene3dLookSkyMarkWayAt(SCENE3D_SKY_NORTH,
                            scene3dSkyMarkHeight(frame, SCENE3D_SKY_NORTH),
                            scene3dSkyMarkBearing(frame), fu->sunWay, right,
                            up);
    fu->sunWay[3] = 1.0f;
  }

  float inverse[16], look[3], along = 0.0f, spread = 0.0f;
  bool haveLook = scene3dFrameLook(frame, inverse, look, &along, &spread);

  /* Clouds on their sheet, under the eye or overhead, when the frame asks
   * for them and is finished. Overhead ones take the place of the sky's own
   * by as much as they are drawn. */
  bool cloudsOn = haveLook && gpu->finish &&
                  !(frame->flags & SCENE3D_FRAME_NO_CLOUDS);
  float cloudsUnder = 0.0f, cloudsOver = 0.0f;
  if (cloudsOn && frame->cloudLevel < frame->cameraPos[1] - 0.5f) {
    cloudsUnder = frame->clouds > 1.0f ? 1.0f : frame->clouds;
  } else if (cloudsOn && frame->cloudLevel > frame->cameraPos[1] + 0.5f) {
    cloudsOver = frame->cloudsOverhead > 1.0f ? 1.0f : frame->cloudsOverhead;
  }

  /* What is drawn behind the scene. */
  gpu->skyOn = haveLook && !(frame->flags & SCENE3D_FRAME_NO_SKY) &&
               gpu->skyPipelines[gpu->drawSet] != NULL;
  if (gpu->skyOn) {
    Scene3dSkyUniforms *su = &gpu->skyUniforms;
    SDL_zerop(su);
    SDL_memcpy(su->invViewProj, inverse, sizeof su->invViewProj);
    float brightest = 0.0f;
    for (int i = 0; i < 3; i++) {
      su->cameraPos[i] = frame->cameraPos[i];
      su->horizon[i] = (frame->flags & SCENE3D_FRAME_SKY_HORIZON)
                           ? frame->skyHorizon[i]
                           : frame->fogColour[i];
      su->zenith[i] = zenith[i];
      if (frame->lightColour[i] > brightest) brightest = frame->lightColour[i];
    }
    static const float kSeaColour[3] = {SCENE3D_FAR_SEA_R, SCENE3D_FAR_SEA_G,
                                        SCENE3D_FAR_SEA_B};
    static const float kSunTint[3] = {1.0f, 0.95f, 0.84f};
    float ultraSea[3];
    scene3dUltraFarSea(ultraSea, gpu->palette);
    const float *sea = (frame->flags & SCENE3D_FRAME_FAR_SEA) ? frame->farSea
                       : gpu->miniature                       ? ultraSea
                                                              : kSeaColour;
    for (int i = 0; i < 3; i++) {
      su->sea[i] = sea[i] * (frame->ambient[i] + 0.6f * frame->lightColour[i]);
      su->cloud[i] = (frame->flags & SCENE3D_FRAME_CLOUD_COLOUR)
                         ? frame->cloudColour[i]
                         : 1.0f;
    }
    scene3dSkyMarks(gpu, frame, su, kSunTint, brightest);
    su->write[0] = gpu->finish ? SCENE3D_DISTANCE_NOTHING : 1.0f;
    /* The bank of cloud low in the east goes with the sky's clouds, but
     * the clouds overhead, which fade out low down, do not stand for it. */
    /* The sky's own clouds go with the frame's finishing, as low quality
     * has neither. */
    su->write[1] = (detail->finish &&
                    !(frame->flags & SCENE3D_FRAME_NO_CLOUDS))
                       ? 1.0f
                       : 0.0f;
    su->write[2] = (frame->skyFlags & SCENE3D_SKY_CLOUDS_SOUTH)
                       ? frame->cloudsSouth
                       : 0.0f;
    su->cameraPos[3] = fu->cameraPos[3];
    su->cloud[3] = (frame->skyFlags & SCENE3D_SKY_CLOUDS_EAST)
                       ? frame->cloudsEast
                       : SCENE3D_SKY_BUILT_IN_CLOUDS_EAST;
    su->horizon[3] = (detail->finish &&
                      !(frame->flags & SCENE3D_FRAME_NO_CLOUDS))
                         ? 1.0f - cloudsOver
                         : 0.0f;
    su->zenith[3] = fu->shadow[2];
    su->sea[3] = SCENE3D_BACKDROP_SEA_LEVEL - frame->seaDrop;
    su->ultra[0] = detail->lighting ? 1.0f : 0.0f;
    su->ultra[1] = (float)gpu->palette->number[SCENE3D_PALN_WATER_SKY_COLOUR];
    su->ultra[2] = (float)gpu->palette->number[SCENE3D_PALN_WATER_SKY];
    su->ultra[3] = (float)gpu->palette->number[SCENE3D_PALN_WATER_GLINT];
    su->turn[0] = SDL_cosf(fu->maps[3]);
    su->turn[1] = SDL_sinf(fu->maps[3]);
    /* The skin's HorizonSea: the haze's distances, for the sea below the
     * horizon to be hazed as the ground is; 0, 0 for the sky's own. */
    bool horizonSea = (frame->flags & SCENE3D_FRAME_HORIZON_SEA) &&
                      frame->fogEnd > frame->fogStart;
    su->turn[2] = horizonSea ? frame->fogStart : 0.0f;
    su->turn[3] = horizonSea ? frame->fogEnd : 0.0f;
  }

  /* How the frame is finished. */
  if (gpu->finish) {
    Scene3dFinalUniforms *ff = &gpu->finalUniforms;
    SDL_zerop(ff);
    gpu->glowOn = !(frame->flags & SCENE3D_FRAME_NO_BLOOM) &&
                  detail->bloom != SCENE3D_BLOOM_OFF;
    gpu->sightSigma = 0.0f;
    gpu->focusSigma = 0.0f;
    gpu->glowRounds = detail->bloom >= SCENE3D_BLOOM_MEDIUM ? 2 : 1;
    ff->picture[0] = (float)target->width / (float)target->height;
    ff->picture[1] = gpu->glowOn ? 0.60f : 0.0f;
    ff->picture[2] = 0.72f;
    ff->picture[3] = frame->exposure > 0.0f ? frame->exposure : 1.0f;
    /* The miniature look's ground and colour grade with the rich lighting's
     * shading of corners leave the middle of the picture about a seventh
     * darker than without; it is exposed that much more, and the rich
     * lighting's tone curve keeps the bright things from burning out. */
    if (detail->lighting && gpu->miniature) {
      ff->picture[3] *= SCENE3D_ULTRA_EXPOSURE;
    }
    ff->tone[0] = detail->lighting ? 1.0f : 0.0f;
    ff->tone[1] = (float)gpu->palette->number[SCENE3D_PALN_GRADE_COLOUR];
    /* The blur at the top and bottom comes in as the camera turns to look
     * down and pulls away, and is nothing in the chase view. */
    float amount = 0.0f;
    if (haveLook && !(frame->flags & SCENE3D_FRAME_NO_TILT_SHIFT)) {
      float down = (-look[1] - 0.50f) / 0.42f;
      float away = (along - 10.0f) / 20.0f;
      down = down < 0.0f ? 0.0f : down > 1.0f ? 1.0f : down;
      away = away < 0.0f ? 0.0f : away > 1.0f ? 1.0f : away;
      amount = down * down * (3.0f - 2.0f * down) * away;
      float cut = frame->tiltShiftCut;
      cut = cut < 0.0f ? 0.0f : cut > 1.0f ? 1.0f : cut;
      amount *= 1.0f - cut;
    }
    /* The frame may ask for it stronger or weaker, for none, or for another
     * kind, which is drawn by scene3dFinishBlurs. */
    float focusStrength;
    if (scene3dFrameFocus(gpu, frame, &focusStrength) ==
        SCENE3D_FOCUS_BUILT_IN) {
      amount *= focusStrength;
    } else {
      amount = 0.0f;
    }
    /* Creases are looked for half a square round each pixel. */
    gpu->contactOn = gpu->contactPipeline != NULL && haveLook &&
                     detail->contact != SCENE3D_CONTACT_OFF &&
                     !(frame->flags & SCENE3D_FRAME_NO_CONTACT);
    if (gpu->contactOn) {
      Scene3dContactUniforms *cu = &gpu->contactUniforms;
      float aspect = ff->picture[0];
      float halfUp = spread / SDL_sqrtf(1.0f + aspect * aspect);
      SDL_zerop(cu);
      cu->reach[1] = 0.30f / (2.0f * halfUp);
      cu->reach[0] = cu->reach[1] / aspect;
      cu->reach[2] = 3.0f / (float)target->height;
      cu->reach[3] = 0.05f;
      cu->depth[0] = 0.30f;
      cu->depth[1] = 0.6f;
      cu->depth[2] = frame->fogEnd > frame->fogStart ? frame->fogEnd : 200.0f;
      cu->depth[3] = 0.50f;
      /* Where trees are thinned round a tank or a builder the creases they
       * make are left out with them, so none is drawn over what shows
       * through. */
      SDL_memcpy(cu->invViewProj, inverse, sizeof cu->invViewProj);
      for (int i = 0; i < 3; i++) {
        cu->eye[i] = frame->cameraPos[i];
        cu->look[i] = look[i];
      }
      SDL_memcpy(cu->fade, fu->fade, sizeof cu->fade);
      SDL_memcpy(cu->fadeAt, fu->fadeAt, sizeof cu->fadeAt);
      /* Detailed, the corners are shaded from eight places within three
       * quarters of a square round each pixel. */
      if (detail->contact >= SCENE3D_CONTACT_DETAILED) {
        cu->ultra[0] = 1.0f;
        cu->ultra[1] = 0.75f;
        cu->ultra[2] = 0.80f;
        cu->size[0] = (float)target->width;
        cu->size[1] = (float)target->height;
        cu->size[2] = cu->reach[1] / 0.30f;
        /* The distances from the image of them, full floats, where this
         * frame draws one (scene3dFinish binds it in the bright image's
         * place). */
        cu->ultra[3] = gpu->drawSet == 2 ? 1.0f : 0.0f;
      }
    }
    ff->blur[0] = amount * 0.0050f;
    ff->blur[1] = 0.29f;
    ff->blur[2] = 0.5f;
    ff->blur[3] = 0.5f;
    ff->sharp[0] = 0.22f;
    for (int i = 0; i < 3; i++) {
      ff->cloudColour[i] = (frame->flags & SCENE3D_FRAME_CLOUD_COLOUR)
                               ? frame->cloudColour[i]
                               : 1.0f;
    }
    /* The clouds overhead gather in the east as the sky's own do, and are
     * kept off the marks in the sky out to a mark's width from its
     * middle. Without a sky there are no marks: a way of nothing keeps
     * nothing clear. */
    ff->cloudColour[3] = gpu->skyOn ? gpu->skyUniforms.cloud[3] : 0.0f;
    for (int m = 0; m < 2; m++) {
      float tanHalf = gpu->skyUniforms.markWay[m][3];
      if (gpu->skyOn) {
        SDL_memcpy(ff->markClear[m], gpu->skyUniforms.markWay[m],
                   3 * sizeof(float));
        ff->markClear[m][3] = SDL_cosf(2.0f * SDL_atanf(tanHalf));
      } else {
        ff->markClear[m][3] = 0.5f;
      }
    }
    /* Clouds under the eye or overhead. */
    if (cloudsUnder > 0.0f || cloudsOver > 0.0f) {
      SDL_memcpy(ff->invViewProj, inverse, sizeof ff->invViewProj);
      for (int i = 0; i < 3; i++) {
        ff->cloudEye[i] = frame->cameraPos[i];
        ff->cloudLook[i] = look[i];
        ff->cloudSun[i] = len > 0.0f ? -fu->lightDir[i] : (i == 1 ? 1.0f : 0.0f);
      }
      ff->cloudEye[3] = frame->cloudLevel;
      ff->cloudLook[3] = cloudsOver > 0.0f ? cloudsOver : cloudsUnder;
      ff->cloudSun[3] = fu->shadow[2];
      ff->sharp[1] = 1.0f / (frame->cloudSize > 0.5f ? frame->cloudSize : 16.0f);
      ff->sharp[2] = cloudsOver > 0.0f ? 1.0f : 0.0f;
    }
    if (frame->flags & SCENE3D_FRAME_FOCUS) {
      float clip[4];
      scene3dMatTransform(clip, frame->viewProj, frame->focus[0],
                          frame->focus[1], frame->focus[2], 1.0f);
      if (clip[3] > 1e-4f) {
        ff->blur[2] = clip[0] / clip[3] * 0.5f + 0.5f;
        ff->blur[3] = 0.5f - clip[1] / clip[3] * 0.5f;
      }
    }
    if ((detail->lighting || detail->bloom >= SCENE3D_BLOOM_HIGH) &&
        haveLook) {
      scene3dFinishUltra(gpu, frame, target, ff, inverse, look, zenith,
                         fu->horizon);
    }
    if (haveLook) {
      scene3dFinishBlurs(gpu, frame, target, ff, inverse, look, spread);
    }
    /* Kept to a window: every pixel whose place is outside it, the sky's
     * included, is drawn in its colour, and the place each pixel shows is
     * worked out from these. */
    ff->window[2] = -1.0f;
    if ((frame->flags & SCENE3D_FRAME_WINDOW) && haveLook) {
      SDL_memcpy(ff->window, frame->window, sizeof ff->window);
      for (int i = 0; i < 3; i++) {
        ff->windowColour[i] = frame->windowColour[i];
      }
      ff->windowColour[3] = 1.0f;
      SDL_memcpy(ff->invViewProj, inverse, sizeof ff->invViewProj);
      for (int i = 0; i < 3; i++) {
        ff->cloudEye[i] = frame->cameraPos[i];
        ff->cloudLook[i] = look[i];
      }
    }
  }

  float strength = frame->shadowStrength;
  float radius = frame->shadowRadius;
  float centre[3];
  SDL_memcpy(centre, frame->shadowCentre, sizeof centre);
  if (radius <= 0.0f) {
    if (strength <= 0.0f) {
      strength = SCENE3D_SHADOW_STRENGTH;
    }
    if (haveLook) {
      scene3dShadowFit(frame->cameraPos, look, along, spread, centre, &radius);
    } else {
      SDL_memcpy(centre, frame->cameraPos, sizeof centre);
    }
  }
  if (radius <= 0.0f) {
    radius = SCENE3D_SHADOW_RADIUS;
  }
  gpu->shadowMap = NULL;
  if (!(frame->flags & SCENE3D_FRAME_NO_SHADOWS) &&
      detail->shadows != SCENE3D_SHADOWS_OFF && strength > 0.0f &&
      gpu->shadowPipeline != NULL && len > 0.0f) {
    /* The map for these shadows, made the first time it is asked for, and
     * made again when the most its side may be has changed it; if it cannot
     * be made, any that was. */
    int want = detail->shadows == SCENE3D_SHADOWS_LOW    ? 0
               : detail->shadows == SCENE3D_SHADOWS_HIGH ? 2
                                                         : 1;
    Uint32 side = scene3dDetailShadowSide(detail->shadows, gpu->shadowSideMost);
    if (gpu->shadowMaps[want] != NULL && gpu->shadowSides[want] != side) {
      scene3dVramReleaseTexture(gpu->device, gpu->shadowMaps[want]);
      gpu->shadowMaps[want] = NULL;
    }
    if (gpu->shadowMaps[want] == NULL) {
      SDL_GPUTextureCreateInfo mapInfo;
      SDL_zero(mapInfo);
      mapInfo.type = SDL_GPU_TEXTURETYPE_2D;
      mapInfo.format = gpu->shadowFormat;
      mapInfo.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET |
                      SDL_GPU_TEXTUREUSAGE_SAMPLER;
      mapInfo.width = side;
      mapInfo.height = side;
      mapInfo.layer_count_or_depth = 1;
      mapInfo.num_levels = 1;
      gpu->shadowMaps[want] = scene3dVramCreateTexture(
          gpu->device, &mapInfo, SCENE3D_VRAM_SHADOW);
      gpu->shadowSides[want] = side;
      gpu->texturesMade++;
    }
    for (int i = 0; i < SCENE3D_SHADOW_SIZES && gpu->shadowMaps[want] == NULL;
         i++) {
      if (gpu->shadowMaps[i] != NULL) want = i;
    }
    gpu->shadowMap = gpu->shadowMaps[want];
    gpu->shadowSize = gpu->shadowSides[want];
    if (gpu->shadowMap != NULL) {
      scene3dShadowBegin(gpu, strength, centre, radius);
    }
  }
  scene3dShadowMapsKeepNeeded(gpu, detail->shadows);
  return true;
}

/* The lit map's binding, or white, which reads as every square in sight. */
static void scene3dLitBinding(const Scene3dGpu *gpu,
                              SDL_GPUTextureSamplerBinding *binding) {
  binding->texture = gpu->litMap != NULL ? gpu->litMap->texture : gpu->white;
  binding->sampler = gpu->samplerLinear;
}

/* The ground's images' binding, or one white layer where there are none. */
static void scene3dGroundBinding(const Scene3dGpu *gpu,
                                 SDL_GPUTextureSamplerBinding *binding) {
  binding->texture =
      gpu->groundImages != NULL ? gpu->groundImages : gpu->groundNone;
  binding->sampler = gpu->samplerModel;
}

/* The solid picture's distances while soft lobes fade against them
 * (Scene3dGpu.softOn), or white, which the shader then does not read. */
static void scene3dSolidBinding(const Scene3dGpu *gpu,
                                SDL_GPUTextureSamplerBinding *binding) {
  binding->texture = gpu->cutBound ? gpu->target->cutMask
                     : gpu->halving ? gpu->target->halfDistance
                     : gpu->softOn  ? gpu->target->solid
                                    : gpu->white;
  binding->sampler = gpu->samplerNearest;
}

/* A draw's own motion and the matrix that places it. A draw that says its
 * motion is in its own field is taken at its word and its matrix left as it
 * is, whatever its bottom row holds; any other may carry the motion in that
 * row, as scene3dMatSetAnim puts it there, and has it taken out. */
static void scene3dDrawMotion(const Scene3dGpuDraw *draw, float model[16],
                              float anim[SCENE3D_ANIM_COUNT]) {
  SDL_memcpy(model, draw->model, 16 * sizeof(float));
  if (draw->flags & SCENE3D_DRAW_ANIM) {
    SDL_memcpy(anim, draw->anim, SCENE3D_ANIM_COUNT * sizeof(float));
  } else {
    scene3dMatTakeAnim(model, anim);
  }
}

static bool scene3dThinnedAdd(Scene3dGpu *gpu, const Scene3dGpuDraw *draw,
                              Uint32 first, Uint32 count);
static bool scene3dCutAdd(Scene3dGpu *gpu, const Scene3dGpuDraw *draw,
                          Uint32 first, Uint32 count);

/* A draw's normal map and finish map into two bindings, white for one it
 * does not have. */
static void scene3dMapsBinding(Scene3dGpu *gpu, const Scene3dGpuDraw *draw,
                               SDL_GPUTextureSamplerBinding binding[2]) {
  const Scene3dGpuTexture *maps[2] = {draw->normalMap, draw->finishMap};
  for (int i = 0; i < 2; i++) {
    binding[i].texture = maps[i] != NULL ? maps[i]->texture : gpu->white;
    binding[i].sampler =
        maps[i] != NULL ? maps[i]->sampler : gpu->samplerNearest;
  }
}

static bool scene3dListAdd(Scene3dKept **list, int *listCount, int *listCap,
                           const Scene3dGpuDraw *draw, Uint32 first,
                           Uint32 count);

/* Draws `count` indices of a draw's mesh from `first` into the frame, through
 * the pipeline its flags pick, with `blend` added to them, or depth alone
 * while gpu->thinDepth. A solid draw whose trees are thinned is kept to be
 * drawn again at the end. */
static void scene3dDrawRange(Scene3dGpu *gpu, const Scene3dGpuDraw *draw,
                             uint32_t blend, Uint32 first, Uint32 count,
                             SDL_GPUTextureSamplerBinding
                                 samplers[SCENE3D_FRAG_SAMPLERS],
                             SDL_GPUBufferBinding *vertexBinding,
                             SDL_GPUBufferBinding *indexBinding) {
  int pipeline =
      (int)((draw->flags | blend) & (SCENE3D_PIPELINE_COUNT - 1));
  bool split = false;
  if (gpu->masking > 0) {
    SDL_BindGPUGraphicsPipeline(
        gpu->pass, gpu->cutPipelines[gpu->masking - 1]
                                    [draw->flags & SCENE3D_DRAW_TWO_SIDED]);
    gpu->boundPipeline = -1;
  } else if (gpu->thinDepth) {
    SDL_BindGPUGraphicsPipeline(
        gpu->pass, gpu->thinPipelines[gpu->drawSet]
                                     [draw->flags & SCENE3D_DRAW_TWO_SIDED]);
    gpu->boundPipeline = -1;
  } else if (gpu->halving) {
    int sides = (int)(draw->flags & SCENE3D_DRAW_TWO_SIDED);
    if (gpu->boundPipeline != SCENE3D_PIPELINE_COUNT + sides) {
      SDL_BindGPUGraphicsPipeline(gpu->pass, gpu->halfLobePipelines[sides]);
      gpu->boundPipeline = SCENE3D_PIPELINE_COUNT + sides;
    }
  } else {
    /* Where the scene's fragment shader is split the range is drawn once
     * with each, below; this is the first. */
    split = true;
    if (pipeline != gpu->boundPipeline) {
      SDL_BindGPUGraphicsPipeline(gpu->pass,
                                  gpu->pipelines[gpu->drawSet][pipeline]);
      gpu->boundPipeline = pipeline;
    }
  }
  if (gpu->thinning && blend == 0) {
    scene3dThinnedAdd(gpu, draw, first, count);
  }
  if (gpu->cutting && blend == 0) {
    scene3dCutAdd(gpu, draw, first, count);
  }
  if (gpu->walling && blend == 0) {
    scene3dListAdd(&gpu->walled, &gpu->walledCount, &gpu->walledCap, draw,
                   first, count);
  }

  scene3dDrawMotion(draw, gpu->vertexUniforms.model, gpu->vertexUniforms.anim);
  SDL_memcpy(gpu->vertexUniforms.track, draw->track,
             sizeof gpu->vertexUniforms.track);
  SDL_memcpy(gpu->vertexUniforms.swell, draw->swell,
             sizeof gpu->vertexUniforms.swell);
  gpu->vertexUniforms.swell[3] =
      gpu->target != NULL ? (float)gpu->target->height : 0.0f;
  SDL_memcpy(gpu->vertexUniforms.gun, draw->gun,
             sizeof gpu->vertexUniforms.gun);
  gpu->vertexUniforms.turret[0] = draw->turret[0];
  gpu->vertexUniforms.turret[1] = draw->turret[1];
  gpu->vertexUniforms.turret[2] = draw->turret[2];
  gpu->vertexUniforms.turret[3] = 0.0f;
  gpu->vertexUniforms.more[1] =
      (draw->flags & SCENE3D_DRAW_GROUND) ? (float)gpu->flagsDown : 0.0f;
  gpu->vertexUniforms.more[3] =
      (draw->flags & SCENE3D_DRAW_GROUND) ? (float)gpu->growing : 0.0f;
  gpu->vertexUniforms.floodInfo[0] =
      (draw->flags & SCENE3D_DRAW_GROUND) && gpu->flooding > 0 ? 1.0f : 0.0f;
  gpu->vertexUniforms.floodInfo[1] =
      (draw->flags & SCENE3D_DRAW_GROUND) ? 1.0f : 0.0f;
  gpu->fragmentUniforms.floodInfo[0] = gpu->vertexUniforms.floodInfo[0];
  gpu->fragmentUniforms.params[2] = draw->alphaCutoff;
  gpu->fragmentUniforms.params[3] = draw->haze;
  gpu->fragmentUniforms.more[2] =
      gpu->finish && (gpu->thinDepth || !(pipeline & SCENE3D_DRAW_BLEND))
          ? 1.0f
          : 0.0f;
  gpu->fragmentUniforms.more[3] = (pipeline & SCENE3D_DRAW_BLEND) ? 1.0f : 0.0f;
  gpu->fragmentUniforms.lit[0] = (draw->flags & SCENE3D_DRAW_LIT) ? 1.0f : 0.0f;
  gpu->fragmentUniforms.lit[1] = gpu->litSquares ? 1.0f : 0.0f;
  /* A model's maps, read with the rich lighting alone. */
  gpu->fragmentUniforms.maps[0] =
      gpu->detail.lighting && draw->normalMap != NULL ? 1.0f : 0.0f;
  gpu->fragmentUniforms.maps[1] =
      gpu->detail.lighting && draw->finishMap != NULL ? 1.0f : 0.0f;
  gpu->fragmentUniforms.maps[2] = draw->normalScale;
  SDL_PushGPUVertexUniformData(gpu->cmd, 0, &gpu->vertexUniforms,
                               sizeof gpu->vertexUniforms);
  if (!gpu->palettePushed) {
    SDL_PushGPUFragmentUniformData(gpu->cmd, 1, &gpu->paletteUniforms,
                                   sizeof gpu->paletteUniforms);
    gpu->palettePushed = true;
  }
  SDL_PushGPUFragmentUniformData(gpu->cmd, 0, &gpu->fragmentUniforms,
                                 sizeof gpu->fragmentUniforms);

  /* The draw's texture, then the shadow map (plain white, which reads as
   * nothing in the way, in a frame without shadows), then how lit each
   * square is, then the ground's images, then a model's maps (white where it
   * has none, which the shader then does not read). */
  SDL_memset(samplers, 0, SCENE3D_FRAG_SAMPLERS * sizeof samplers[0]);
  if (draw->texture != NULL) {
    samplers[0].texture = draw->texture->texture;
    samplers[0].sampler = draw->texture->sampler;
  } else {
    samplers[0].texture = gpu->white;
    samplers[0].sampler = gpu->samplerNearest;
  }
  samplers[1].texture = gpu->shadowCmd != NULL ? gpu->shadowMap : gpu->white;
  samplers[1].sampler = gpu->samplerNearest;
  scene3dLitBinding(gpu, &samplers[2]);
  scene3dGroundBinding(gpu, &samplers[3]);
  scene3dMapsBinding(gpu, draw, &samplers[4]);
  scene3dSolidBinding(gpu, &samplers[6]);
  scene3dFloodBinding(gpu, &samplers[7]);
  SDL_BindGPUFragmentSamplers(gpu->pass, 0, samplers, SCENE3D_FRAG_SAMPLERS);
  SDL_BindGPUVertexSamplers(gpu->pass, 0, &samplers[7], 1);

  SDL_zerop(vertexBinding);
  SDL_zerop(indexBinding);
  if (draw->mesh == NULL) {
    /* The frame's batch: plain triangles, three vertices each. */
    vertexBinding->buffer = gpu->batchBuffer;
    SDL_BindGPUVertexBuffers(gpu->pass, 0, vertexBinding, 1);
    SDL_DrawGPUPrimitives(gpu->pass, count, 1, first, 0);
  } else {
    vertexBinding->buffer = draw->mesh->vertexBuffer;
    indexBinding->buffer = draw->mesh->indexBuffer;
    SDL_BindGPUVertexBuffers(gpu->pass, 0, vertexBinding, 1);
    SDL_BindGPUIndexBuffer(gpu->pass, indexBinding,
                           SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_DrawGPUIndexedPrimitives(gpu->pass, count, 1, first, 0, 0);
  }
  gpu->stats.draws++;
  gpu->stats.triangles += count / 3;
  /* The same again with the scene's fragment shader's other builds, where
   * it is split: each draws its own materials' pixels of the range and
   * discards the rest, so every pixel is drawn once. What is bound stays
   * bound from one pipeline to the next. */
  for (int s = 1; split && s < gpu->splits; s++) {
    SDL_BindGPUGraphicsPipeline(
        gpu->pass, gpu->splitPipelines[s - 1][gpu->drawSet][pipeline]);
    gpu->boundPipeline = -1;
    if (draw->mesh == NULL) {
      SDL_DrawGPUPrimitives(gpu->pass, count, 1, first, 0);
    } else {
      SDL_DrawGPUIndexedPrimitives(gpu->pass, count, 1, first, 0, 0);
    }
    gpu->stats.draws++;
  }
}

/* Keeps part of a draw for the end of the frame. centre and radius are the
 * ball round it in world space; a radius below 0 is one that may show
 * anywhere in the picture. Where it shows is taken as a ball round the place
 * the draw puts the mesh's origin, wide enough for that ball turned any way
 * about it, as a shape that faces the eye is turned. */
static bool scene3dKeep(Scene3dGpu *gpu, const Scene3dGpuDraw *draw,
                        Uint32 first, Uint32 count, float rank,
                        const float centre[3], float radius) {
  if (gpu->keptCount == gpu->keptCap) {
    int cap = gpu->keptCap > 0 ? gpu->keptCap * 2 : 64;
    Scene3dKept *grown = SDL_realloc(gpu->kept, (size_t)cap * sizeof *grown);
    if (grown == NULL) {
      return false;
    }
    gpu->kept = grown;
    gpu->keptCap = cap;
  }
  Scene3dKept *k = &gpu->kept[gpu->keptCount++];
  k->draw = *draw;
  k->first = first;
  k->count = count;
  k->rank = rank;
  k->batch = false;
  k->wakes = NULL;
  k->group = -1;
  k->nextInGroup = -1;
  k->stage = SCENE3D_HALF_BEFORE;
  k->veiled = -1;
  k->anywhere = true;
  k->sinReach = 1.0f;
  k->cosReach = 0.0f;
  k->way[0] = k->way[2] = 0.0f;
  k->way[1] = 1.0f;
  if (radius >= 0.0f) {
    float way[3], reach, off = 0.0f;
    for (int c = 0; c < 3; c++) {
      float d = centre[c] - draw->model[12 + c];
      off += d * d;
      way[c] = draw->model[12 + c] - gpu->cameraPos[c];
    }
    radius += SDL_sqrtf(off);
    reach = SDL_sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
    if (reach > radius && reach > 1e-6f) {
      k->anywhere = false;
      for (int c = 0; c < 3; c++) {
        k->way[c] = way[c] / reach;
      }
      k->sinReach = radius / reach;
      k->cosReach = SDL_sqrtf(1.0f - k->sinReach * k->sinReach);
    }
  }
  return true;
}

/* Whether two kept draws may cover a pixel in common (scene3dWaysMeet). */
static bool scene3dKeptMeet(const Scene3dKept *a, const Scene3dKept *b) {
  if (a->anywhere || b->anywhere) {
    return true;
  }
  return scene3dWaysMeet(a->way, a->sinReach, a->cosReach, b->way, b->sinReach,
                         b->cosReach);
}

/* Keeps a range of a solid draw in a list for the end of the frame. */
static bool scene3dListAdd(Scene3dKept **list, int *listCount, int *listCap,
                           const Scene3dGpuDraw *draw, Uint32 first,
                           Uint32 count) {
  if (*listCount == *listCap) {
    int cap = *listCap > 0 ? *listCap * 2 : 16;
    Scene3dKept *grown = SDL_realloc(*list, (size_t)cap * sizeof *grown);
    if (grown == NULL) {
      return false;
    }
    *list = grown;
    *listCap = cap;
  }
  Scene3dKept *k = &(*list)[(*listCount)++];
  SDL_zerop(k);
  k->draw = *draw;
  k->first = first;
  k->count = count;
  return true;
}

/* Keeps a range of a solid draw whose trees are thinned for the end of the
 * frame. With no memory for it those trees are left out of the picture. */
static bool scene3dThinnedAdd(Scene3dGpu *gpu, const Scene3dGpuDraw *draw,
                              Uint32 first, Uint32 count) {
  return scene3dListAdd(&gpu->thinned, &gpu->thinnedCount, &gpu->thinnedCap,
                        draw, first, count);
}

/* Keeps a range of a tank's or a builder's draw for the cut mask. With no
 * memory for it there is no silhouette, and the trees in front of it stay
 * solid. */
static bool scene3dCutAdd(Scene3dGpu *gpu, const Scene3dGpuDraw *draw,
                          Uint32 first, Uint32 count) {
  return scene3dListAdd(&gpu->cuts, &gpu->cutCount, &gpu->cutCap, draw, first,
                        count);
}

/* How far past the ball round a tank's or a builder's mesh the vertex shader
 * may move a part of it (a barrel raised, a boat on the swell), as a part of
 * the ball's radius. */
#define SCENE3D_CUT_RECT_SPARE 0.10f

/* Grows rect, least x and y and the most, to take in the part of the picture
 * the ball at `centre` of radius r may cover: the corners of the box round
 * the ball, each where the picture has it, or the whole picture where any
 * corner is level with the eye or behind it. */
static void scene3dRectAdd(const Scene3dGpu *gpu, float rect[4],
                           const float centre[3], float r) {
  const float *m = gpu->vertexUniforms.viewProj;
  float width = (float)gpu->target->width, height = (float)gpu->target->height;
  for (int i = 0; i < 8; i++) {
    float clip[4];
    scene3dMatTransform(clip, m, centre[0] + ((i & 1) ? r : -r),
                        centre[1] + ((i & 2) ? r : -r),
                        centre[2] + ((i & 4) ? r : -r), 1.0f);
    if (clip[3] < 1e-4f) {
      rect[0] = rect[1] = 0.0f;
      rect[2] = width;
      rect[3] = height;
      return;
    }
    float x = (clip[0] / clip[3] * 0.5f + 0.5f) * width;
    float y = (0.5f - clip[1] / clip[3] * 0.5f) * height;
    rect[0] = SDL_min(rect[0], x);
    rect[1] = SDL_min(rect[1], y);
    rect[2] = SDL_max(rect[2], x);
    rect[3] = SDL_max(rect[3], y);
  }
}

/* Grows gpu->cutRect to take in the ball at `centre` of `radius`. */
static void scene3dCutRectAdd(Scene3dGpu *gpu, const float centre[3],
                              float radius) {
  scene3dRectAdd(gpu, gpu->cutRect, centre,
                 radius * (1.0f + SCENE3D_CUT_RECT_SPARE));
}

/* How wide the line round a tank or a builder is, in pixels. */
static int scene3dCutLineWidth(const Scene3dGpu *gpu) {
  int width = (gpu->target->height + SCENE3D_CUT_LINE_PER / 2) /
              SCENE3D_CUT_LINE_PER;
  return width < SCENE3D_CUT_LINE_LEAST  ? SCENE3D_CUT_LINE_LEAST
         : width > SCENE3D_CUT_LINE_MOST ? SCENE3D_CUT_LINE_MOST
                                         : width;
}

/* gpu->cutRect grown by the line's width and a pixel more, in whole pixels
 * and kept inside the picture: the scissor for the cut mask's draws and the
 * passes that read it over the picture, as neither a silhouette nor the
 * line round one can be outside it. False where nothing is left. */
static bool scene3dCutScissor(const Scene3dGpu *gpu, SDL_Rect *out) {
  float grow = (float)scene3dCutLineWidth(gpu) + 1.0f;
  float width = (float)gpu->target->width;
  float height = (float)gpu->target->height;
  if (!(gpu->cutRect[0] <= gpu->cutRect[2])) {
    return false;
  }
  int x0 = (int)SDL_floorf(SDL_clamp(gpu->cutRect[0] - grow, 0.0f, width));
  int y0 = (int)SDL_floorf(SDL_clamp(gpu->cutRect[1] - grow, 0.0f, height));
  int x1 = (int)SDL_ceilf(SDL_clamp(gpu->cutRect[2] + grow, 0.0f, width));
  int y1 = (int)SDL_ceilf(SDL_clamp(gpu->cutRect[3] + grow, 0.0f, height));
  if (x0 >= x1 || y0 >= y1) {
    return false;
  }
  out->x = x0;
  out->y = y0;
  out->w = x1 - x0;
  out->h = y1 - y0;
  return true;
}

/* The scissor back over the whole picture. */
static void scene3dScissorAll(Scene3dGpu *gpu) {
  SDL_Rect all = {0, 0, gpu->target->width, gpu->target->height};
  SDL_SetGPUScissor(gpu->pass, &all);
}

/* Whether the ball at `centre` of `radius` comes close enough to a tank or a
 * builder the trees are cut away for to hide it. */
static bool scene3dNearCut(const Scene3dGpu *gpu, const float centre[3],
                           float radius) {
  const Scene3dFragmentUniforms *fu = &gpu->fragmentUniforms;
  int count = (int)(fu->fade[0] + 0.5f);
  for (int i = 0; i < count; i++) {
    /* The line from it towards the eye, as the fragment shader's cutAway
     * lays it, and the nearest point of it to the ball's middle. */
    const float *at = fu->fadeAt[i];
    float way[3], most = 0.0f;
    for (int k = 0; k < 3; k++) {
      way[k] = gpu->cameraPos[k] - at[k];
      most += way[k] * way[k];
    }
    most = SDL_sqrtf(most);
    float along = 0.0f;
    if (most > 1e-4f) {
      for (int k = 0; k < 3; k++) {
        way[k] /= most;
      }
      float rise = SCENE3D_CUT_RISE / (way[1] > 0.05f ? way[1] : 0.05f);
      if (rise > SCENE3D_CUT_LONGEST) rise = SCENE3D_CUT_LONGEST;
      if (most > rise) most = rise;
      along = (centre[0] - at[0]) * way[0] + (centre[1] - at[1]) * way[1] +
              (centre[2] - at[2]) * way[2];
      along = along < 0.0f ? 0.0f : along > most ? most : along;
    } else {
      way[0] = way[1] = way[2] = 0.0f;
    }
    float away = 0.0f;
    for (int k = 0; k < 3; k++) {
      float d = centre[k] - (at[k] + way[k] * along);
      away += d * d;
    }
    float reach = radius + at[3] + SCENE3D_CUT_MARGIN;
    if (away < reach * reach) {
      return true;
    }
  }
  return false;
}

/* Whether a mesh, where a draw puts it inside the ball at `centre` of
 * `radius`, has trees close enough to a tank or a builder to be thinned. */
static bool scene3dThinsTrees(const Scene3dGpu *gpu, const Scene3dGpuMesh *mesh,
                              const float centre[3], float radius) {
  return mesh->trees && scene3dNearCut(gpu, centre, radius);
}

/* Whether the see-through part of a draw can go into the frame's batch: a
 * mesh that kept its triangles, drawn with nothing the batch cannot carry,
 * which is a cutoff, haze of its own, motion of its own or the lit map. Its
 * texture, where it has one, is drawn with it. */
static bool scene3dBatches(const Scene3dGpu *gpu, const Scene3dGpuDraw *draw) {
  float model[16], anim[SCENE3D_ANIM_COUNT];
  Uint32 most = gpu->detail.effects >= SCENE3D_EFFECTS_FULL
                    ? SCENE3D_BATCH_TRIANGLES_ULTRA
                           : SCENE3D_BATCH_TRIANGLES;
  if (draw->mesh->soft == NULL || draw->mesh->softCount > most * 3u ||
      draw->alphaCutoff != 0.0f ||
      draw->haze != 0.0f ||
      (draw->flags & SCENE3D_DRAW_LIT) != 0) {
    return false;
  }
  scene3dDrawMotion(draw, model, anim);
  return anim[0] == 0.0f && anim[1] == 0.0f && anim[2] == 0.0f &&
         anim[3] == 0.0f && draw->swell[0] == 0.0f &&
         draw->swell[1] == 0.0f && draw->swell[2] == 0.0f &&
         draw->gun[0] == 0.0f && draw->turret[0] == 0.0f;
}

/* The same for a mesh that has no tracks, whatever the draw says of how far
 * they have run. */
static bool scene3dBatchesStill(const Scene3dGpu *gpu,
                                const Scene3dGpuDraw *draw) {
  Scene3dGpuDraw still = *draw;
  if (still.flags & SCENE3D_DRAW_ANIM) {
    still.anim[SCENE3D_ANIM_TRACK_LEFT] = 0.0f;
    still.anim[SCENE3D_ANIM_TRACK_RIGHT] = 0.0f;
  }
  return scene3dBatches(gpu, &still);
}

/* Puts a kept draw's see-through triangles into the batch where the draw
 * places them, each triangle fainter for the smoke in front of it where the
 * draw is veiled. A SCENE3D_MATERIAL_FACING vertex is turned to face the eye:
 * its x and y are laid across and up the picture round the place the draw
 * puts the mesh's origin, turned in that plane by the draw's heading. */
static bool scene3dBatchAdd(Scene3dGpu *gpu, const Scene3dKept *k) {
  const Scene3dGpuMesh *mesh = k->draw.mesh;
  float m[16], anim[SCENE3D_ANIM_COUNT];
  if (gpu->batchCount + mesh->softCount > gpu->batchCap) {
    Uint32 cap = gpu->batchCap > 0 ? gpu->batchCap * 2 : 4096;
    while (cap < gpu->batchCount + mesh->softCount) cap *= 2;
    Scene3dVertex *grown =
        SDL_realloc(gpu->batchVerts, (size_t)cap * sizeof *grown);
    if (grown == NULL) {
      return false;
    }
    gpu->batchVerts = grown;
    gpu->batchCap = cap;
  }
  scene3dDrawMotion(&k->draw, m, anim);
  float scale = SDL_sqrtf(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
  float inverse = scale > 1e-9f ? 1.0f / scale : 1.0f;
  /* Across and up the picture at the mesh's origin, as the eye sees it. */
  float toEye[3], right[3], up[3];
  for (int c = 0; c < 3; c++) {
    toEye[c] = gpu->cameraPos[c] - m[12 + c];
  }
  float len = SDL_sqrtf(toEye[0] * toEye[0] + toEye[1] * toEye[1] +
                        toEye[2] * toEye[2]);
  if (len < 1e-6f) {
    toEye[0] = 0.0f;
    toEye[1] = 1.0f;
    toEye[2] = 0.0f;
    len = 1.0f;
  }
  for (int c = 0; c < 3; c++) {
    toEye[c] /= len;
  }
  /* right = up-of-the-world x toEye, or east when looking straight down. */
  right[0] = toEye[2];
  right[1] = 0.0f;
  right[2] = -toEye[0];
  len = SDL_sqrtf(right[0] * right[0] + right[2] * right[2]);
  if (len < 1e-4f) {
    right[0] = 1.0f;
    right[2] = 0.0f;
    len = 1.0f;
  }
  right[0] /= len;
  right[2] /= len;
  up[0] = toEye[1] * right[2] - toEye[2] * right[1];
  up[1] = toEye[2] * right[0] - toEye[0] * right[2];
  up[2] = toEye[0] * right[1] - toEye[1] * right[0];
  float turnCos = m[0] * inverse, turnSin = m[2] * inverse;

  for (Uint32 i = 0; i < mesh->softCount; i++) {
    const Scene3dVertex *in = &mesh->soft[i];
    Scene3dVertex *out = &gpu->batchVerts[gpu->batchCount++];
    *out = *in;
    if (SCENE3D_VERTEX_NAMED(in) && in->tag[0] == SCENE3D_MATERIAL_FACING) {
      float x = (in->pos[0] * turnCos - in->pos[1] * turnSin) * scale;
      float y = (in->pos[0] * turnSin + in->pos[1] * turnCos) * scale;
      float z = in->pos[2] * scale;
      for (int c = 0; c < 3; c++) {
        out->pos[c] = m[12 + c] + right[c] * x + up[c] * y + toEye[c] * z;
      }
      /* Lit as something that faces the sky, so smoke is one brightness
       * from every side, or glowing where it says so; what its image's
       * alpha does is kept. */
      out->normal[0] = 0.0f;
      out->normal[1] = 1.0f;
      out->normal[2] = 0.0f;
      out->tag[0] = in->tag[1] >= SCENE3D_FACING_GLOW - 0.5f
                        ? SCENE3D_MATERIAL_GLOW
                        : SCENE3D_MATERIAL_PLAIN;
      out->tag[1] = scene3dVertexImageAlpha(in);
      continue;
    }
    if (SCENE3D_VERTEX_NAMED(in) && in->tag[0] == SCENE3D_MATERIAL_SOFT) {
      /* A soft lobe: its middle laid out as a facing shape's is and lifted,
       * and its corner across and up the picture round that, as the vertex
       * shader places one drawn by itself. */
      float x = (in->pos[0] * turnCos - in->pos[1] * turnSin) * scale;
      float y = (in->pos[0] * turnSin + in->pos[1] * turnCos) * scale;
      float z = in->pos[2] * scale;
      float r = in->normal[2] * scale;
      for (int c = 0; c < 3; c++) {
        out->pos[c] = m[12 + c] + right[c] * (x + in->normal[0] * r) +
                      up[c] * (y + in->normal[1] * r) + toEye[c] * z;
      }
      out->pos[1] += in->uv[1] * scale;
      out->normal[2] = r;
      out->uv[1] = SCENE3D_UV_NONE;
      out->tag[0] = SCENE3D_MATERIAL_SOFT_PLACED;
      continue;
    }
    for (int c = 0; c < 3; c++) {
      out->pos[c] = m[c] * in->pos[0] + m[4 + c] * in->pos[1] +
                    m[8 + c] * in->pos[2] + m[12 + c];
      /* Turned and not stretched: a normal's length may be its material. */
      out->normal[c] = (m[c] * in->normal[0] + m[4 + c] * in->normal[1] +
                        m[8 + c] * in->normal[2]) * inverse;
    }
  }
  int veils = k->veiled < 0
                  ? 0
                  : scene3dHalfVeils(&gpu->halfThings[k->veiled],
                                     gpu->halfThings, gpu->halfThingCount,
                                     gpu->halfVeils);
  for (Uint32 i = 0; veils > 0 && i + 2 < mesh->softCount; i += 3) {
    Scene3dVertex *v = &gpu->batchVerts[gpu->batchCount - mesh->softCount + i];
    float way[3];
    for (int c = 0; c < 3; c++) {
      way[c] = (v[0].pos[c] + v[1].pos[c] + v[2].pos[c]) / 3.0f -
               gpu->cameraPos[c];
    }
    float away =
        SDL_sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
    for (int c = 0; c < 3; c++) {
      way[c] /= SDL_max(away, 1e-6f);
    }
    float shows = scene3dHalfShows(gpu->halfVeils, veils, way);
    for (int c = 0; c < 3; c++) {
      v[c].rgba[3] = (uint8_t)((float)v[c].rgba[3] * shows + 0.5f);
    }
  }
  return true;
}

/* Puts the white water the entity builder keeps (scene3dEntitiesWakes) into
 * the batch, three vertices to a triangle. It is in world space already. */
static bool scene3dBatchAddWakes(Scene3dGpu *gpu, const Scene3dMesh *wakes) {
  Uint32 count = wakes->indexCount - wakes->indexCount % 3u;
  if (gpu->batchCount + count > gpu->batchCap) {
    Uint32 cap = gpu->batchCap > 0 ? gpu->batchCap * 2 : 4096;
    while (cap < gpu->batchCount + count) cap *= 2;
    Scene3dVertex *grown =
        SDL_realloc(gpu->batchVerts, (size_t)cap * sizeof *grown);
    if (grown == NULL) {
      return false;
    }
    gpu->batchVerts = grown;
    gpu->batchCap = cap;
  }
  for (Uint32 i = 0; i < count; i++) {
    uint32_t at = wakes->indices[i];
    if (at >= wakes->vertCount) {
      at = 0;
    }
    gpu->batchVerts[gpu->batchCount++] = wakes->verts[at];
  }
  return true;
}

/* Ranks that put the ground's water first and a caller's own blended draws
 * last, with the see-through parts of models between them by distance. */
#define SCENE3D_RANK_GROUND 1.0e30f
#define SCENE3D_RANK_ASKED  (-1.0f)

void scene3dGpuSetFlagsDown(Scene3dGpu *gpu, const float (*down)[4],
                            int count) {
  if (gpu == NULL || gpu->cmd == NULL) {
    return;
  }
  if (down == NULL || count < 0) {
    count = 0;
  }
  if (count > SCENE3D_FLAGS_DOWN) {
    count = SCENE3D_FLAGS_DOWN;
  }
  SDL_zeroa(gpu->vertexUniforms.flags);
  for (int i = 0; i < count; i++) {
    SDL_memcpy(gpu->vertexUniforms.flags[i], down[i], 4 * sizeof(float));
  }
  SDL_memcpy(gpu->shadowVertexUniforms.flags, gpu->vertexUniforms.flags,
             sizeof gpu->shadowVertexUniforms.flags);
  gpu->flagsDown = count;
}

void scene3dGpuFrameDraw(Scene3dGpu *gpu, const Scene3dGpuDraw *draw) {
  if (gpu == NULL || gpu->pass == NULL || draw == NULL ||
      draw->mesh == NULL || draw->mesh->indexCount == 0) {
    return;
  }
  const Scene3dGpuMesh *mesh = draw->mesh;

  /* The ball round the mesh, where the draw puts it. A mesh wholly outside
   * the picture is not drawn, and one wholly outside the shadow map's
   * ground casts nothing that could be seen. */
  const float *mm = draw->model;
  float centre[3];
  for (int k = 0; k < 3; k++) {
    centre[k] = mm[k] * mesh->centre[0] + mm[4 + k] * mesh->centre[1] +
                mm[8 + k] * mesh->centre[2] + mm[12 + k];
  }
  float grow = 0.0f;
  for (int col = 0; col < 3; col++) {
    float len = SDL_sqrtf(mm[col * 4] * mm[col * 4] +
                          mm[col * 4 + 1] * mm[col * 4 + 1] +
                          mm[col * 4 + 2] * mm[col * 4 + 2]);
    if (len > grow) grow = len;
  }
  float radius = mesh->radius * grow;
  if (draw->turret[0] != 0.0f) {
    /* A turned turret's parts may leave the ball: each stays as far from
     * the point it turns about as it was, and moves no further than a chord
     * of the turn at that distance. */
    float px = draw->turret[1] - mesh->centre[0];
    float pz = draw->turret[2] - mesh->centre[2];
    float off = SDL_sqrtf(px * px + pz * pz);
    float turn = SDL_min(SDL_fabsf(draw->turret[0]), SDL_PI_F);
    float chord = 2.0f * SDL_sinf(turn * 0.5f) * (mesh->radius + off);
    radius += SDL_min(chord, 2.0f * off) * grow;
  }
  bool inView = true;
  for (int side = 0; side < 6 && inView; side++) {
    const float *plane = gpu->planes[side];
    inView = plane[0] * centre[0] + plane[1] * centre[1] +
             plane[2] * centre[2] + plane[3] >= -radius;
  }
  /* What stands in for the detail, less the spare part in a frame that draws
   * fewer trees. */
  Uint32 simpleCount =
      mesh->simpleCount - (gpu->fewerTrees ? mesh->simpleSpare : 0);
  Uint32 castCount = mesh->casterCount + simpleCount;
  bool casts = gpu->shadowPass != NULL &&
               (draw->flags & SCENE3D_DRAW_NO_SHADOW) == 0 && castCount > 0;
  if (casts) {
    const float *sm = gpu->fragmentUniforms.shadowViewProj;
    float reach = 1.0f + radius / gpu->shadowRadius;
    float sx = sm[0] * centre[0] + sm[4] * centre[1] + sm[8] * centre[2] + sm[12];
    float sy = sm[1] * centre[0] + sm[5] * centre[1] + sm[9] * centre[2] + sm[13];
    casts = SDL_fabsf(sx) <= reach && SDL_fabsf(sy) <= reach;
  }
  if (!inView && !casts) {
    gpu->stats.leftOut++;
    return;
  }

  if (draw->flags & SCENE3D_DRAW_BLEND) {
    /* Later ones get a lower rank, so they keep the order they came in. */
    scene3dKeep(gpu, draw, 0, mesh->indexCount,
                SCENE3D_RANK_ASKED - (float)gpu->keptCount, centre, radius);
    return;
  }
  if (inView && mesh->indexCount > mesh->solidCount) {
    /* A mesh that is not moved is ground, already in world space. */
    const float *m = draw->model;
    float rank = SCENE3D_RANK_GROUND;
    if (m[12] != 0.0f || m[13] != 0.0f || m[14] != 0.0f) {
      float dx = m[12] - gpu->cameraPos[0], dy = m[13] - gpu->cameraPos[1];
      float dz = m[14] - gpu->cameraPos[2];
      rank = dx * dx + dy * dy + dz * dz;
    }
    /* Only the entry just kept is marked: with no memory for it there is
       none, and the last one in the list is some other draw. */
    if (scene3dKeep(gpu, draw, mesh->solidCount,
                    mesh->indexCount - mesh->solidCount, rank, centre,
                    radius) &&
        rank != SCENE3D_RANK_GROUND && scene3dBatches(gpu, draw)) {
      gpu->kept[gpu->keptCount - 1].batch = true;
    }
  }
  if (mesh->solidCount == 0) {
    return;
  }

  SDL_GPUTextureSamplerBinding samplers[SCENE3D_FRAG_SAMPLERS];
  SDL_GPUBufferBinding vertexBinding, indexBinding;
  bool drew = false;
  gpu->thinning = inView && scene3dThinsTrees(gpu, mesh, centre, radius);
  /* The ground, whose walls may hide a tank or a builder too, and the
   * models that stand as walls do. */
  gpu->walling = inView &&
                 (draw->flags & (SCENE3D_DRAW_GROUND | SCENE3D_DRAW_WALL)) &&
                 draw->cut == 0 && gpu->punchPipelines[gpu->drawSet] != NULL &&
                 scene3dNearCut(gpu, centre, radius);
  gpu->cutting = inView && draw->cut != 0 &&
                 gpu->fragmentUniforms.fade[0] > 0.5f &&
                 gpu->cutPipelines[0][0] != NULL &&
                 gpu->cutPipelines[0][1] != NULL &&
                 gpu->cutPipelines[1][0] != NULL &&
                 gpu->cutPipelines[1][1] != NULL;
  int cutsBefore = gpu->cutCount;
  if (inView) {
    /* Everything solid but the detail, with what stands in for it. Where the
     * mesh comes within the detail's distance the two are drawn together.
     * The vertex shader shrinks a whole tree into the crown that stands in
     * for it over the last part of that distance, and shrinks the small
     * things on the ground into it over the last part of theirs, so neither
     * a tree nor a whole mesh changes at once. */
    float ex = centre[0] - gpu->cameraPos[0], ey = centre[1] - gpu->cameraPos[1];
    float ez = centre[2] - gpu->cameraPos[2];
    float reachOut = gpu->tuftDistance > gpu->detailDistance
                         ? gpu->tuftDistance
                         : gpu->detailDistance;
    bool close = mesh->detailCount > 0 &&
                 SDL_sqrtf(ex * ex + ey * ey + ez * ez) - radius < reachOut;
    Uint32 first = mesh->detailCount;
    Uint32 count = mesh->levelCount + mesh->casterCount + simpleCount;
    gpu->fragmentUniforms.lightDir[3] = close ? gpu->tuftDistance : 0.0f;
    if (close) {
      /* The detail's parts that come within its distance, each run of them
       * one draw, the last run in one with the rest when it reaches it. */
      Uint32 runFirst = 0, runEnd = 0;
      for (int cell = 0; cell < SCENE3D_DETAIL_PARTS; cell++) {
        /* The small things first, then the leaves, each to its own
         * distance. */
        float within = cell < SCENE3D_DETAIL_CELLS ? gpu->tuftDistance
                                                   : gpu->detailDistance;
        Uint32 start = cell > 0 ? mesh->detailEnd[cell - 1] : 0;
        Uint32 end = mesh->detailEnd[cell];
        const float *c = mesh->detailCentre[cell];
        float at[3], away = 0.0f;
        if (end == start) {
          continue;
        }
        for (int k = 0; k < 3; k++) {
          at[k] = mm[k] * c[0] + mm[4 + k] * c[1] + mm[8 + k] * c[2] +
                  mm[12 + k] - gpu->cameraPos[k];
          away += at[k] * at[k];
        }
        /* A distance of nothing draws none of them, not those the eye is
         * inside. */
        if (within <= 0.0f ||
            SDL_sqrtf(away) - mesh->detailRadius[cell] * grow >= within) {
          continue;
        }
        if (runEnd > runFirst && start != runEnd) {
          scene3dDrawRange(gpu, draw, 0, runFirst, runEnd - runFirst, samplers,
                           &vertexBinding, &indexBinding);
          runFirst = start;
        } else if (runEnd == runFirst) {
          runFirst = start;
        }
        runEnd = end;
      }
      if (runEnd > runFirst) {
        if (runEnd == mesh->detailCount) {
          first = runFirst;
          count += runEnd - runFirst;
        } else {
          scene3dDrawRange(gpu, draw, 0, runFirst, runEnd - runFirst, samplers,
                           &vertexBinding, &indexBinding);
        }
      }
    }
    if (count > 0) {
      scene3dDrawRange(gpu, draw, 0, first, count, samplers, &vertexBinding,
                       &indexBinding);
      drew = true;
    }
    gpu->fragmentUniforms.lightDir[3] = 0.0f;
  }
  if (gpu->cutCount > cutsBefore) {
    scene3dCutRectAdd(gpu, centre, radius);
  }
  gpu->thinning = false;
  gpu->cutting = false;
  gpu->walling = false;
  if (!drew) {
    SDL_memset(samplers, 0, sizeof samplers);
    samplers[0].texture =
        draw->texture != NULL ? draw->texture->texture : gpu->white;
    samplers[0].sampler =
        draw->texture != NULL ? draw->texture->sampler : gpu->samplerNearest;
    samplers[1].sampler = gpu->samplerNearest;
    scene3dLitBinding(gpu, &samplers[2]);
    scene3dGroundBinding(gpu, &samplers[3]);
    scene3dMapsBinding(gpu, draw, &samplers[4]);
    scene3dSolidBinding(gpu, &samplers[6]);
    SDL_zero(vertexBinding);
    SDL_zero(indexBinding);
    vertexBinding.buffer = mesh->vertexBuffer;
    indexBinding.buffer = mesh->indexBuffer;
  }

  if (!casts) {
    return;
  }
  /* The same mesh as the light sees it. */
  scene3dDrawMotion(draw, gpu->shadowVertexUniforms.model,
                    gpu->shadowVertexUniforms.anim);
  SDL_memcpy(gpu->shadowVertexUniforms.track, draw->track,
             sizeof gpu->shadowVertexUniforms.track);
  SDL_memcpy(gpu->shadowVertexUniforms.swell, draw->swell,
             sizeof gpu->shadowVertexUniforms.swell);
  gpu->shadowVertexUniforms.swell[3] = 0.0f;
  SDL_memcpy(gpu->shadowVertexUniforms.gun, draw->gun,
             sizeof gpu->shadowVertexUniforms.gun);
  gpu->shadowVertexUniforms.turret[0] = draw->turret[0];
  gpu->shadowVertexUniforms.turret[1] = draw->turret[1];
  gpu->shadowVertexUniforms.turret[2] = draw->turret[2];
  gpu->shadowVertexUniforms.turret[3] = 0.0f;
  gpu->shadowVertexUniforms.more[1] =
      (draw->flags & SCENE3D_DRAW_GROUND) ? (float)gpu->flagsDown : 0.0f;
  gpu->shadowVertexUniforms.more[3] =
      (draw->flags & SCENE3D_DRAW_GROUND) ? (float)gpu->growing : 0.0f;
  gpu->shadowVertexUniforms.floodInfo[0] =
      (draw->flags & SCENE3D_DRAW_GROUND) && gpu->flooding > 0 ? 1.0f : 0.0f;
  gpu->shadowVertexUniforms.floodInfo[1] =
      (draw->flags & SCENE3D_DRAW_GROUND) ? 1.0f : 0.0f;
  gpu->shadowFragmentUniforms.floodInfo[0] =
      gpu->shadowVertexUniforms.floodInfo[0];
  gpu->shadowFragmentUniforms.params[2] = draw->alphaCutoff;
  SDL_PushGPUVertexUniformData(gpu->shadowCmd, 0, &gpu->shadowVertexUniforms,
                               sizeof gpu->shadowVertexUniforms);
  if (!gpu->palettePushedShadow) {
    SDL_PushGPUFragmentUniformData(gpu->shadowCmd, 1, &gpu->paletteUniforms,
                                   sizeof gpu->paletteUniforms);
    gpu->palettePushedShadow = true;
  }
  SDL_PushGPUFragmentUniformData(gpu->shadowCmd, 0,
                                 &gpu->shadowFragmentUniforms,
                                 sizeof gpu->shadowFragmentUniforms);
  samplers[1].texture = gpu->white;
  scene3dFloodBinding(gpu, &samplers[7]);
  SDL_BindGPUFragmentSamplers(gpu->shadowPass, 0, samplers,
                              SCENE3D_FRAG_SAMPLERS);
  SDL_BindGPUVertexSamplers(gpu->shadowPass, 0, &samplers[7], 1);
  SDL_BindGPUVertexBuffers(gpu->shadowPass, 0, &vertexBinding, 1);
  SDL_BindGPUIndexBuffer(gpu->shadowPass, &indexBinding,
                         SDL_GPU_INDEXELEMENTSIZE_32BIT);
  /* What casts: everything solid that is not level ground, with what stands
   * in for the detail in the detail's place. */
  SDL_DrawGPUIndexedPrimitives(gpu->shadowPass, castCount, 1,
                               mesh->detailCount + mesh->levelCount, 0, 0);
  gpu->stats.shadowDraws++;
  gpu->stats.shadowTriangles += castCount / 3;
}

/* One pass that covers the whole of `into` with a screen pipeline reading
 * `count` images, at most seven. */
static void scene3dScreenPass(Scene3dGpu *gpu, SDL_GPUTexture *into,
                              SDL_GPUGraphicsPipeline *pipeline,
                              SDL_GPUTexture *const *images, Uint32 count,
                              const void *uniforms, Uint32 uniformSize) {
  SDL_GPUColorTargetInfo colour;
  SDL_zero(colour);
  colour.texture = into;
  colour.load_op = SDL_GPU_LOADOP_DONT_CARE;
  colour.store_op = SDL_GPU_STOREOP_STORE;
  /* Not cycled: the pass draws over all of `into`, after whatever read it
   * last, so the smears that draw into one image twice in a frame keep one
   * copy of it. */
  SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(gpu->cmd, &colour, 1, NULL);
  if (pass == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: finishing pass: %s",
                 SDL_GetError());
    return;
  }
  SDL_GPUTextureSamplerBinding samplers[7];
  SDL_zeroa(samplers);
  if (count > 7) count = 7;
  for (Uint32 i = 0; i < count; i++) {
    samplers[i].texture = images[i];
    samplers[i].sampler = gpu->samplerLinear;
  }
  SDL_BindGPUGraphicsPipeline(pass, pipeline);
  SDL_BindGPUFragmentSamplers(pass, 0, samplers, count);
  SDL_PushGPUFragmentUniformData(gpu->cmd, 0, uniforms, uniformSize);
  SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
  SDL_EndGPURenderPass(pass);
}

/* Smears `image` across and then down by way of `spare`, both `width` by
 * `height`, `reach` pixels at a step. */
static void scene3dSmear(Scene3dGpu *gpu, SDL_GPUTexture *image,
                         SDL_GPUTexture *spare, int width, int height,
                         float reach) {
  Scene3dBloomUniforms bu;
  SDL_zero(bu);
  bu.params[2] = 1.0f;
  bu.step[0] = reach / (float)width;
  scene3dScreenPass(gpu, spare, gpu->bloomPipeline, &image, 1, &bu, sizeof bu);
  bu.step[0] = 0.0f;
  bu.step[1] = reach / (float)height;
  scene3dScreenPass(gpu, image, gpu->bloomPipeline, &spare, 1, &bu, sizeof bu);
}

/* A blurred picture into pair[0], by way of pair[1], both made the first
 * time at half the target's size: the scene at half the size, each pixel by
 * how much it is to be blurred (blurSource in scene3d_final.frag.hlsl; which
 * 1 for ground out of sight, 2 for the focus blur), then smeared across and
 * down twice, the second time twice as far, to a standard deviation of
 * sigma pixels of the picture. False, with nothing drawn, where the images
 * cannot be made. */
static bool scene3dSoftBlur(Scene3dGpu *gpu, Scene3dGpuTarget *target,
                            SDL_GPUTexture *pair[2],
                            SDL_GPUTexture *const images[7], float which,
                            float sigma) {
  int width = target->width / 2 > 0 ? target->width / 2 : 1;
  int height = target->height / 2 > 0 ? target->height / 2 : 1;
  if (gpu->softPipeline == NULL) {
    return false;
  }
  if (pair[0] == NULL) {
    SDL_GPUTextureCreateInfo info;
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SCENE3D_BRIGHT_FORMAT;
    info.usage =
        SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = (Uint32)width;
    info.height = (Uint32)height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    pair[0] = scene3dVramCreateTexture(
        gpu->device, &info, SCENE3D_VRAM_EFFECTS);
    pair[1] = scene3dVramCreateTexture(
        gpu->device, &info, SCENE3D_VRAM_EFFECTS);
    gpu->texturesMade += 2;
    if (pair[0] == NULL || pair[1] == NULL) {
      scene3dVramReleaseTexture(gpu->device, pair[0]);
      scene3dVramReleaseTexture(gpu->device, pair[1]);
      pair[0] = pair[1] = NULL;
      return false;
    }
  }
  Scene3dFinalUniforms first = gpu->finalUniforms;
  first.softStep[0] = 1.0f / (float)target->width;
  first.softStep[1] = 1.0f / (float)target->height;
  first.softStep[2] = which;
  scene3dScreenPass(gpu, pair[0], gpu->softPipeline, images, 7, &first,
                    sizeof first);
  /* The smear's nine samples make a standard deviation of 1.75 steps; two
   * rounds of a step and of two steps, 1.75 times the square root of five.
   * A step is in the half-size image's pixels. */
  float step = sigma * 0.5f / 3.913f;
  Scene3dBloomUniforms bu;
  SDL_zero(bu);
  bu.params[2] = 4.0f;
  for (int round = 1; round <= 2; round++) {
    bu.step[0] = step * (float)round / (float)width;
    bu.step[1] = 0.0f;
    scene3dScreenPass(gpu, pair[1], gpu->bloomPipeline, &pair[0], 1, &bu,
                      sizeof bu);
    bu.step[0] = 0.0f;
    bu.step[1] = step * (float)round / (float)height;
    scene3dScreenPass(gpu, pair[0], gpu->bloomPipeline, &pair[1], 1, &bu,
                      sizeof bu);
  }
  return true;
}

/* Turns the bright image of the scene into the picture: the glow of what is
 * brighter than white, the creases where things meet, the blur at the top
 * and bottom, and the fold back under white. */
static void scene3dFinish(Scene3dGpu *gpu, Scene3dGpuTarget *target) {
  if (gpu->glowOn) {
    Scene3dBloomUniforms bu;
    SDL_zero(bu);
    bu.params[0] = 1.0f / (float)target->width;
    bu.params[1] = 1.0f / (float)target->height;
    bu.params[2] = 0.0f;
    bu.params[3] = 1.0f;
    /* High bloom adds shafts of light from the sun. */
    if (gpu->detail.bloom >= SCENE3D_BLOOM_HIGH) {
      SDL_memcpy(bu.ultra, gpu->brightUniforms.ultra, sizeof bu.ultra);
      SDL_memcpy(bu.sun, gpu->brightUniforms.sun, sizeof bu.sun);
    }
    scene3dScreenPass(gpu, target->glow[0], gpu->bloomPipeline,
                      &target->bright, 1, &bu, sizeof bu);
    /* From medium bloom smeared twice, the second time wider. */
    for (int round = 0; round < gpu->glowRounds; round++) {
      scene3dSmear(gpu, target->glow[0], target->glow[1], target->glowWidth,
                   target->glowHeight, round == 0 ? 1.4f : 2.6f);
    }
    /* High bloom has a wider glow too, from that shrunk to half its size
     * and smeared twice more, which the rich lighting's finish adds. */
    if (gpu->detail.bloom >= SCENE3D_BLOOM_HIGH && gpu->detail.lighting) {
      Scene3dBloomUniforms hu;
      SDL_zero(hu);
      hu.params[0] = 1.0f / (float)target->glowWidth;
      hu.params[1] = 1.0f / (float)target->glowHeight;
      hu.params[2] = 3.0f;
      scene3dScreenPass(gpu, target->wide[0], gpu->bloomPipeline,
                        &target->glow[0], 1, &hu, sizeof hu);
      scene3dSmear(gpu, target->wide[0], target->wide[1], target->wideWidth,
                   target->wideHeight, 1.5f);
      scene3dSmear(gpu, target->wide[0], target->wide[1], target->wideWidth,
                   target->wideHeight, 3.0f);
    }
  }
  if (gpu->contactOn) {
    /* Read from the image of distances where the frame drew one, and from
     * the bright image's alpha where not (Scene3dContactUniforms.ultra). */
    scene3dScreenPass(gpu, target->open[0], gpu->contactPipeline,
                      gpu->drawSet == 2 ? &target->distance : &target->bright,
                      1, &gpu->contactUniforms, sizeof gpu->contactUniforms);
    if (gpu->detail.contact >= SCENE3D_CONTACT_DETAILED) {
      /* Smoothed a pixel and then two at a step, keeping to one
       * distance, so the shading of one thing does not spread onto
       * another. */
      Scene3dBloomUniforms ku;
      SDL_zero(ku);
      ku.params[2] = 2.0f;
      for (int round = 1; round <= 2; round++) {
        ku.step[0] = (float)round / (float)target->openWidth;
        ku.step[1] = 0.0f;
        scene3dScreenPass(gpu, target->open[1], gpu->bloomPipeline,
                          &target->open[0], 1, &ku, sizeof ku);
        ku.step[0] = 0.0f;
        ku.step[1] = (float)round / (float)target->openHeight;
        scene3dScreenPass(gpu, target->open[0], gpu->bloomPipeline,
                          &target->open[1], 1, &ku, sizeof ku);
      }
    } else {
      /* Smeared, or each sample would show as a faint copy of whatever it
       * found. */
      scene3dSmear(gpu, target->open[0], target->open[1], target->openWidth,
                   target->openHeight, 0.8f);
    }
  }
  SDL_GPUTexture *images[7];
  images[0] = target->bright;
  images[1] = gpu->glowOn ? target->glow[0] : gpu->white;
  images[2] = gpu->contactOn ? target->open[0] : gpu->white;
  images[3] = gpu->detail.bloom >= SCENE3D_BLOOM_HIGH &&
                      gpu->detail.lighting && gpu->glowOn
                  ? target->wide[0]
                  : gpu->white;
  /* The blurs of ground out of sight and by distance, each bound in its
   * place only once drawn, the image drawn into being bound nowhere. */
  images[4] = gpu->white;
  images[5] = gpu->litMap != NULL ? gpu->litMap->texture : gpu->white;
  images[6] = gpu->white;
  if (gpu->sightSigma > 0.0f &&
      scene3dSoftBlur(gpu, target, target->sightSoft, images, 1.0f,
                      gpu->sightSigma)) {
    images[4] = target->sightSoft[0];
  }
  if (gpu->focusSigma > 0.0f &&
      scene3dSoftBlur(gpu, target, target->focusSoft, images, 2.0f,
                      gpu->focusSigma)) {
    images[6] = target->focusSoft[0];
  }
  scene3dScreenPass(gpu, target->colour, gpu->finalPipeline, images, 7,
                    &gpu->finalUniforms, sizeof gpu->finalUniforms);
}

/* Puts the kept draws, sorted, together into the draws they are drawn in,
 * and fills the batch: a kept draw that is not batched is a draw by itself,
 * and each batched one joins the latest draw of the batch with its texture
 * and sides drawn, unless a draw between that one and its own place in the
 * order may cover a pixel it covers, when it starts a draw of its own. A
 * kept draw whose triangles have no texture coordinates draws the same with
 * any texture bound, and joins a draw of any; a texture of NULL, which is
 * drawn as white, is a texture like any other to one that has them. Two
 * see-through things that share no pixel can be drawn in either order, so
 * nothing drawn changes, and a frame's draws of the batch come to about as
 * many as the different textures among them. The first kept draw of each
 * draw of the batch is left to draw all its triangles, and the rest draw
 * none; one that cannot be put in the batch for want of memory is drawn by
 * itself at its own place, or, for white water, not at all. Returns how many
 * draws there are. */
static int scene3dGroupKept(Scene3dGpu *gpu) {
  int groupCount = 0, drawn = 0;
  if (gpu->groupCap < gpu->keptCount) {
    Scene3dKeptGroup *grown =
        SDL_realloc(gpu->groups, (size_t)gpu->keptCap * sizeof *grown);
    if (grown == NULL) {
      /* No memory to put them together: each is drawn by itself. */
      for (int i = 0; i < gpu->keptCount; i++) {
        Scene3dKept *k = &gpu->kept[i];
        if (k->wakes != NULL) {
          k->count = 0;
        }
        k->batch = false;
        drawn += k->count > 0 ? 1 : 0;
      }
      return drawn;
    }
    gpu->groups = grown;
    gpu->groupCap = gpu->keptCap;
  }
  for (int i = 0; i < gpu->keptCount; i++) {
    Scene3dKept *k = &gpu->kept[i];
    uint32_t sides = k->draw.flags & SCENE3D_DRAW_TWO_SIDED;
    /* Whether it reads its texture: one whose triangles have no texture
     * coordinates draws the same whatever texture is bound, and joins a
     * draw of any. */
    bool reads = k->batch && k->wakes == NULL && k->draw.mesh->softUv;
    int join = -1;
    for (int g = groupCount - 1; k->batch && g >= 0; g--) {
      const Scene3dKeptGroup *group = &gpu->groups[g];
      if (group->stage != k->stage) {
        break;
      }
      if (group->batch && group->sides == sides &&
          (!reads || !group->textured || group->texture == k->draw.texture)) {
        join = g;
        break;
      }
      bool meets = false;
      for (int m = group->first; m >= 0 && !meets;
           m = gpu->kept[m].nextInGroup) {
        meets = scene3dKeptMeet(k, &gpu->kept[m]);
      }
      if (meets) {
        break;
      }
    }
    if (join < 0) {
      Scene3dKeptGroup *group = &gpu->groups[groupCount];
      group->first = group->last = i;
      group->batch = k->batch;
      group->texture = NULL;
      group->textured = false;
      group->sides = sides;
      group->stage = k->stage;
      join = groupCount++;
    } else {
      gpu->kept[gpu->groups[join].last].nextInGroup = i;
      gpu->groups[join].last = i;
    }
    if (reads) {
      gpu->groups[join].texture = k->draw.texture;
      gpu->groups[join].textured = true;
    }
    k->group = join;
  }

  for (int g = 0; g < groupCount; g++) {
    const Scene3dKeptGroup *group = &gpu->groups[g];
    if (!group->batch) {
      continue;
    }
    Uint32 first = gpu->batchCount;
    bool full = false;
    for (int m = group->first; m >= 0; m = gpu->kept[m].nextInGroup) {
      Scene3dKept *k = &gpu->kept[m];
      if (!full) {
        full = k->wakes != NULL ? !scene3dBatchAddWakes(gpu, k->wakes)
                                : !scene3dBatchAdd(gpu, k);
      }
      if (full) {
        k->batch = false;
        if (k->wakes != NULL) {
          k->count = 0;
        }
      } else {
        k->count = 0;
      }
    }
    /* The first was put in the batch, or nothing of the draw was. */
    if (gpu->batchCount > first) {
      Scene3dKept *lead = &gpu->kept[group->first];
      lead->first = first;
      lead->count = gpu->batchCount - first;
      lead->draw.mesh = NULL;
      lead->draw.flags = group->sides;
      lead->draw.texture = group->texture;
      SDL_zeroa(lead->draw.track);
      scene3dMatIdentity(lead->draw.model);
    }
  }
  for (int i = 0; i < gpu->keptCount; i++) {
    drawn += gpu->kept[i].count > 0 ? 1 : 0;
  }
  return drawn;
}

/* By stage, and furthest first within each. */
static int scene3dKeptStageCompare(const void *a, const void *b) {
  const Scene3dKept *ka = a, *kb = b;
  if (ka->stage != kb->stage) {
    return ka->stage - kb->stage;
  }
  return ka->rank > kb->rank ? -1 : ka->rank < kb->rank ? 1 : 0;
}

/* Picks the kept draws, sorted, that go into the half-size image of smoke
 * and fire: those of soft lobes alone. What else is see-through is put
 * before it or after it (scene3dHalfStages): the ground's marks, water and
 * white water always before, a caller's own markers always after, as they
 * are drawn without it, and shells and streamers always after it as well.
 * The bits and sparks a blast throws go after it too, through the batch,
 * where each is made as much fainter as the smoke in front of it would have
 * made it; but not those with an image, whose alpha may cut them out.
 * Everything else is drawn as it is, before or after. The list is then
 * sorted by that. A shell's solid parts are drawn again with the rest of it,
 * over the smoke, as the smoke is laid over what was solid. Sets gpu->halfMade where there is any such smoke and the
 * images for it could be had, with halfRect the part of the picture it may
 * cover; with none, nothing is changed. */
static void scene3dHalfPick(Scene3dGpu *gpu) {
  gpu->halfMade = false;
  if (!gpu->halfOn || !gpu->softPass ||
      gpu->halfLayPipelines[gpu->drawSet] == NULL) {
    return;
  }
  int smokes = 0;
  if (gpu->halfThingCap < gpu->keptCount) {
    Scene3dHalfThing *grown = SDL_realloc(
        gpu->halfThings, (size_t)gpu->keptCap * sizeof *grown);
    if (grown == NULL) {
      return;
    }
    gpu->halfThings = grown;
    Scene3dHalfVeil *veils = SDL_realloc(
        gpu->halfVeils, (size_t)gpu->keptCap * sizeof *veils);
    if (veils == NULL) {
      return;
    }
    gpu->halfVeils = veils;
    gpu->halfThingCap = gpu->keptCap;
  }
  gpu->halfRect[0] = gpu->halfRect[1] = 1.0e9f;
  gpu->halfRect[2] = gpu->halfRect[3] = -1.0e9f;
  for (int i = 0; i < gpu->keptCount; i++) {
    const Scene3dKept *k = &gpu->kept[i];
    Scene3dHalfThing *t = &gpu->halfThings[i];
    SDL_zerop(t);
    SDL_memcpy(t->way, k->way, sizeof t->way);
    t->sinReach = k->sinReach;
    t->cosReach = k->cosReach;
    t->anywhere = k->anywhere;
    t->away = k->rank > 0.0f ? SDL_sqrtf(k->rank) : 0.0f;
    t->fades = (k->draw.flags & SCENE3D_DRAW_FADES) != 0 &&
               k->draw.texture == NULL && scene3dBatchesStill(gpu, &k->draw);
    t->first = k->rank >= SCENE3D_RANK_GROUND * 0.5f ? -1
               : k->rank < 0.0f                      ? 1
                                                     : 0;
    if (t->first != 0) {
      continue;
    }
    if ((k->draw.flags & SCENE3D_DRAW_OVER_SMOKE) != 0) {
      t->over = true;
      continue;
    }
    if (k->draw.mesh == NULL || k->draw.mesh->lobes <= 0.0f ||
        k->draw.alphaCutoff != 0.0f ||
        (k->draw.flags & (SCENE3D_DRAW_LIT | SCENE3D_DRAW_GROUND)) != 0) {
      continue;
    }
    t->smoke = true;
    t->thick = k->draw.mesh->lobes;
    smokes++;
    if (k->anywhere) {
      gpu->halfRect[0] = gpu->halfRect[1] = 0.0f;
      gpu->halfRect[2] = (float)gpu->target->width;
      gpu->halfRect[3] = (float)gpu->target->height;
    } else {
      scene3dRectAdd(gpu, gpu->halfRect, &k->draw.model[12],
                     k->sinReach * SDL_sqrtf(k->rank));
    }
  }
  if (smokes == 0 || !scene3dTargetMakeHalf(gpu, gpu->target)) {
    return;
  }
  gpu->halfThingCount = gpu->keptCount;
  scene3dHalfStages(gpu->halfThings, gpu->keptCount);
  for (int i = 0; i < gpu->keptCount; i++) {
    Scene3dKept *k = &gpu->kept[i];
    k->stage = gpu->halfThings[i].stage;
    if (gpu->halfThings[i].fades && !gpu->halfThings[i].over &&
        k->stage == SCENE3D_HALF_AFTER) {
      k->batch = true;
      k->veiled = i;
    }
    if (gpu->halfThings[i].over && k->draw.mesh->solidCount > 0 &&
        k->draw.mesh->detailCount == 0 && k->draw.mesh->simpleCount == 0) {
      /* The whole of it, on its own: the depths its solid parts left are
       * their own, so they show just where they did. */
      k->first = 0;
      k->count = k->draw.mesh->indexCount;
      k->batch = false;
    }
  }
  SDL_qsort(gpu->kept, (size_t)gpu->keptCount, sizeof *gpu->kept,
            scene3dKeptStageCompare);
  gpu->halfMade = true;
}

static int scene3dKeptCompare(const void *a, const void *b) {
  float ra = ((const Scene3dKept *)a)->rank, rb = ((const Scene3dKept *)b)->rank;
  return ra > rb ? -1 : ra < rb ? 1 : 0;
}

/* The command buffer for an upload made as the frame ends. Nothing more is
 * drawn into the shadow map by then, so its pass is closed and its command
 * buffer, which goes to the GPU before the frame's, takes the copies; a frame
 * with no shadows gets one for the purpose. NULL when none can be had, which
 * leaves the upload to hand itself over. */
static SDL_GPUCommandBuffer *scene3dLateCmd(Scene3dGpu *gpu) {
  if (gpu->lateCmd == NULL) {
    if (gpu->shadowCmd != NULL) {
      if (gpu->shadowPass != NULL) {
        SDL_EndGPURenderPass(gpu->shadowPass);
        gpu->shadowPass = NULL;
      }
      gpu->lateCmd = gpu->shadowCmd;
    } else {
      gpu->lateCmd = SDL_AcquireGPUCommandBuffer(gpu->device);
    }
  }
  return gpu->lateCmd;
}

/* halfRect grown by `grow` pixels, in whole pixels of the picture, or of the
 * half-size images with `half`, and kept inside them. False where nothing is
 * left. */
static bool scene3dHalfScissor(const Scene3dGpu *gpu, float grow, bool half,
                               SDL_Rect *out) {
  int width = gpu->target->width, height = gpu->target->height;
  float by = 1.0f;
  if (half) {
    width = scene3dHalfSide(width);
    height = scene3dHalfSide(height);
    by = 0.5f;
  }
  const float *rect = gpu->halfRect;
  int x0 = (int)SDL_floorf(SDL_clamp(rect[0] * by - grow, 0.0f, (float)width));
  int y0 = (int)SDL_floorf(SDL_clamp(rect[1] * by - grow, 0.0f, (float)height));
  int x1 = (int)SDL_ceilf(SDL_clamp(rect[2] * by + grow, 0.0f, (float)width));
  int y1 = (int)SDL_ceilf(SDL_clamp(rect[3] * by + grow, 0.0f, (float)height));
  if (x0 >= x1 || y0 >= y1) {
    return false;
  }
  out->x = x0;
  out->y = y0;
  out->w = x1 - x0;
  out->h = y1 - y0;
  return true;
}

/* What scene3d_half.frag.hlsl is told. */
static Scene3dHalfUniforms scene3dHalfUniformsOf(const Scene3dGpu *gpu) {
  Scene3dHalfUniforms hu;
  SDL_zero(hu);
  hu.size[0] = (float)gpu->target->width;
  hu.size[1] = (float)gpu->target->height;
  hu.size[2] = (float)scene3dHalfSide(gpu->target->width);
  hu.size[3] = (float)scene3dHalfSide(gpu->target->height);
  /* A point's depth is how[1] + how[2] / its distance: the matrix's row for
   * z is the row for w times the one, and the other more. */
  const float *m = gpu->vertexUniforms.viewProj;
  float along = m[3] * m[3] + m[7] * m[7] + m[11] * m[11];
  if (along > 0.0f) {
    hu.how[1] = (m[2] * m[3] + m[6] * m[7] + m[10] * m[11]) / along;
    hu.how[2] = m[14] - hu.how[1] * m[15];
  }
  return hu;
}

/* Draws the kept smoke and fire (SCENE3D_HALF_SMOKE) furthest first into an
 * image of half the picture's width and height, single sample: first the
 * solid picture's distances are brought down to its size, then each lobe is
 * faded and hidden against those as it is against the full-size ones. Two
 * passes of their own, between the solid picture's and the see-through
 * one's, with gpu->pass NULL before and after. None of the images is cycled
 * (scene3dGpuFrameBegin). With no pass to be had, gpu->halfMade is cleared
 * and the smoke is drawn among the rest. */
static void scene3dHalfSmoke(Scene3dGpu *gpu) {
  Scene3dGpuTarget *target = gpu->target;
  Scene3dHalfUniforms hu = scene3dHalfUniformsOf(gpu);
  SDL_Rect scissor;
  if (!scene3dHalfScissor(gpu, 4.0f, true, &scissor)) {
    gpu->halfMade = false;
    return;
  }
  SDL_GPUColorTargetInfo colour[2];
  SDL_zeroa(colour);
  colour[0].texture = target->halfDistance;
  colour[0].load_op = SDL_GPU_LOADOP_DONT_CARE;
  colour[0].store_op = SDL_GPU_STOREOP_STORE;
  SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(gpu->cmd, colour, 1, NULL);
  if (pass == NULL) {
    gpu->halfMade = false;
    return;
  }
  SDL_GPUTextureSamplerBinding solid;
  solid.texture = target->solid;
  solid.sampler = gpu->samplerNearest;
  SDL_BindGPUGraphicsPipeline(pass, gpu->halfDistancePipeline);
  SDL_SetGPUScissor(pass, &scissor);
  SDL_BindGPUFragmentSamplers(pass, 0, &solid, 1);
  SDL_PushGPUFragmentUniformData(gpu->cmd, 0, &hu, sizeof hu);
  SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
  SDL_EndGPURenderPass(pass);

  colour[0].texture = target->halfSmoke;
  colour[0].load_op = SDL_GPU_LOADOP_CLEAR;
  colour[0].clear_color.a = 1.0f;
  colour[1].texture = target->halfAway;
  colour[1].load_op = SDL_GPU_LOADOP_CLEAR;
  colour[1].store_op = SDL_GPU_STOREOP_STORE;
  gpu->pass = SDL_BeginGPURenderPass(gpu->cmd, colour, 2, NULL);
  if (gpu->pass == NULL) {
    gpu->halfMade = false;
    return;
  }
  /* Half the picture to the last part of a pixel, where its sides are odd. */
  SDL_GPUViewport view;
  SDL_zero(view);
  view.w = hu.size[0] * 0.5f;
  view.h = hu.size[1] * 0.5f;
  view.max_depth = 1.0f;
  SDL_SetGPUViewport(gpu->pass, &view);
  float blast[4];
  SDL_memcpy(blast, gpu->fragmentUniforms.blast, sizeof blast);
  gpu->fragmentUniforms.blast[1] = 1.0f;
  gpu->fragmentUniforms.blast[2] = 1.0f / hu.size[2];
  gpu->fragmentUniforms.blast[3] = 1.0f / hu.size[3];
  gpu->boundPipeline = -1;
  gpu->palettePushed = false;
  gpu->halving = true;
  for (int i = 0; i < gpu->keptCount; i++) {
    const Scene3dKept *k = &gpu->kept[i];
    SDL_GPUTextureSamplerBinding samplers[SCENE3D_FRAG_SAMPLERS];
    SDL_GPUBufferBinding vertexBinding, indexBinding;
    if (k->stage != SCENE3D_HALF_SMOKE || k->count == 0 ||
        (k->draw.mesh == NULL && gpu->batchCount == 0)) {
      continue;
    }
    scene3dDrawRange(gpu, &k->draw, SCENE3D_DRAW_BLEND, k->first, k->count,
                     samplers, &vertexBinding, &indexBinding);
  }
  gpu->halving = false;
  gpu->boundPipeline = -1;
  SDL_memcpy(gpu->fragmentUniforms.blast, blast, sizeof blast);
  SDL_EndGPURenderPass(gpu->pass);
  gpu->pass = NULL;
}

/* Lays the half-size image of smoke and fire over the picture, in the
 * see-through pass, in two draws: what there is of it behind the nearer of
 * two things in a pixel, over the samples of the further alone, and then
 * the rest of it over all of them (scene3d_half.frag.hlsl). */
static void scene3dHalfLay(Scene3dGpu *gpu) {
  Scene3dGpuTarget *target = gpu->target;
  Scene3dHalfUniforms hu = scene3dHalfUniformsOf(gpu);
  SDL_Rect scissor;
  if (gpu->pass == NULL || !scene3dHalfScissor(gpu, 3.0f, false, &scissor)) {
    return;
  }
  SDL_GPUTextureSamplerBinding images[4];
  SDL_zeroa(images);
  images[0].texture = target->halfSmoke;
  images[1].texture = target->halfDistance;
  images[2].texture = target->halfAway;
  images[3].texture = target->solid;
  for (int i = 0; i < 4; i++) {
    images[i].sampler = gpu->samplerNearest;
  }
  SDL_SetGPUScissor(gpu->pass, &scissor);
  SDL_BindGPUGraphicsPipeline(gpu->pass, gpu->halfLayPipelines[gpu->drawSet]);
  SDL_BindGPUFragmentSamplers(gpu->pass, 0, images, 4);
  for (int i = 0; i < 2; i++) {
    hu.how[3] = (float)i;
    SDL_PushGPUFragmentUniformData(gpu->cmd, 0, &hu, sizeof hu);
    SDL_DrawGPUPrimitives(gpu->pass, 3, 1, 0, 0);
    gpu->stats.draws++;
  }
  gpu->boundPipeline = -1;
  gpu->palettePushed = false;
  scene3dScissorAll(gpu);
}

/* Ends the pass the solid picture was drawn in and begins the one what is
 * see-through is drawn in, over it, at ultra quality (Scene3dGpu.softPass).
 * The image of the solid picture's distances holds them by then: resolved
 * into it with multisampling, copied into it from the bright image without.
 * The second pass goes on with the same colour and depth, and resolves into
 * the bright image as the first would have. Leaves gpu->pass NULL where it
 * cannot be begun. */
static void scene3dSoftPassBegin(Scene3dGpu *gpu) {
  Scene3dGpuTarget *target = gpu->target;
  SDL_GPUTexture *multi = target->msaaBright;
  SDL_EndGPURenderPass(gpu->pass);
  gpu->pass = NULL;
  if (multi == NULL) {
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(gpu->cmd);
    if (copy != NULL) {
      SDL_GPUTextureLocation from, to;
      SDL_zero(from);
      SDL_zero(to);
      from.texture = target->bright;
      to.texture = target->solid;
      SDL_CopyGPUTextureToTexture(copy, &from, &to, (Uint32)target->width,
                                  (Uint32)target->height, 1, false);
      SDL_EndGPUCopyPass(copy);
    }
  }
  if (gpu->halfMade) {
    scene3dHalfSmoke(gpu);
  }
  SDL_GPUColorTargetInfo colour[2];
  SDL_zeroa(colour);
  colour[0].load_op = SDL_GPU_LOADOP_LOAD;
  if (multi != NULL) {
    colour[0].texture = multi;
    colour[0].store_op = SDL_GPU_STOREOP_RESOLVE;
    colour[0].resolve_texture = target->bright;
  } else {
    colour[0].texture = target->bright;
    colour[0].store_op = SDL_GPU_STOREOP_STORE;
  }
  /* The image of distances goes on too, and is resolved here: the thinned
   * trees drawn last write theirs into it. */
  bool exact = gpu->drawSet == 2;
  colour[1].load_op = SDL_GPU_LOADOP_LOAD;
  if (target->msaaDistance != NULL) {
    colour[1].texture = target->msaaDistance;
    colour[1].store_op = SDL_GPU_STOREOP_RESOLVE;
    colour[1].resolve_texture = target->distance;
  } else {
    colour[1].texture = target->distance;
    colour[1].store_op = SDL_GPU_STOREOP_STORE;
  }
  SDL_GPUDepthStencilTargetInfo depth;
  SDL_zero(depth);
  depth.texture = target->depth;
  depth.load_op = SDL_GPU_LOADOP_LOAD;
  depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
  depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
  depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  gpu->pass = SDL_BeginGPURenderPass(gpu->cmd, colour, exact ? 2 : 1, &depth);
  if (gpu->pass == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: see-through pass: %s",
                 SDL_GetError());
    return;
  }
  gpu->boundPipeline = -1;
  gpu->softOn = true;
  gpu->fragmentUniforms.blast[1] = 1.0f;
}

/* Draws each range of a list with the pipeline gpu->masking, gpu->thinDepth
 * and `blend` pick. */
static void scene3dDrawList(Scene3dGpu *gpu, const Scene3dKept *list,
                            int count, uint32_t blend) {
  for (int i = 0; i < count && gpu->pass != NULL; i++) {
    const Scene3dKept *k = &list[i];
    SDL_GPUTextureSamplerBinding samplers[SCENE3D_FRAG_SAMPLERS];
    SDL_GPUBufferBinding vertexBinding, indexBinding;
    if (gpu->masking == 1) {
      gpu->fragmentUniforms.fade[2] = (float)k->draw.cut / 4.0f;
    }
    scene3dDrawRange(gpu, &k->draw, blend, k->first, k->count, samplers,
                     &vertexBinding, &indexBinding);
  }
}

/* The cut mask: the tanks and builders the trees are cut away for, each
 * whole (only the other silhouettes hide it), then the trees the solid
 * picture left out wherever they stand in front of a silhouette or of
 * nothing (scene3d.frag.hlsl, uFade.y -3 and -4). It is drawn into the
 * target's cutMask with depth of its own, in the command buffer that goes to
 * the GPU before the frame's (scene3dLateCmd), as the frame's own pass is
 * still open. The whole mask is cleared, so a pixel outside `scissor`,
 * where its draws are kept to, reads as no silhouette. False where there is
 * none: no tank, no tree or wall near one, no pipelines, or no image or
 * command buffer could be had. */
static bool scene3dCutMask(Scene3dGpu *gpu, const SDL_Rect *scissor) {
  Scene3dGpuTarget *target = gpu->target;
  if (gpu->cutCount == 0 || (gpu->thinnedCount == 0 && gpu->walledCount == 0) ||
      target == NULL) {
    return false;
  }
  if (target->cutMask == NULL || target->cutDepth == NULL) {
    SDL_GPUTextureCreateInfo info;
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.width = (Uint32)target->width;
    info.height = (Uint32)target->height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    if (target->cutMask == NULL) {
      info.format = SCENE3D_CUT_FORMAT;
      info.usage =
          SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
      target->cutMask = scene3dVramCreateTexture(gpu->device, &info,
                                                 SCENE3D_VRAM_TARGETS);
      gpu->texturesMade++;
    }
    if (target->cutDepth == NULL) {
      info.format = gpu->depthFormat;
      info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
      target->cutDepth = scene3dVramCreateTexture(gpu->device, &info,
                                                  SCENE3D_VRAM_TARGETS);
      gpu->texturesMade++;
    }
    if (target->cutMask == NULL || target->cutDepth == NULL) {
      return false;
    }
  }
  SDL_GPUCommandBuffer *late = scene3dLateCmd(gpu);
  if (late == NULL) {
    return false;
  }
  SDL_GPUColorTargetInfo colour;
  SDL_zero(colour);
  colour.texture = target->cutMask;
  colour.load_op = SDL_GPU_LOADOP_CLEAR;
  colour.store_op = SDL_GPU_STOREOP_STORE;
  /* Neither is cycled: both are cleared, and the GPU draws them after the
   * last frame has read the mask (scene3dGpuFrameBegin). */
  SDL_GPUDepthStencilTargetInfo depth;
  SDL_zero(depth);
  depth.texture = target->cutDepth;
  depth.clear_depth = 1.0f;
  depth.load_op = SDL_GPU_LOADOP_CLEAR;
  depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
  depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
  depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(late, &colour, 1, &depth);
  if (pass == NULL) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: cut mask pass: %s",
                 SDL_GetError());
    return false;
  }
  SDL_SetGPUScissor(pass, scissor);
  /* Drawn as the frame's own draws are, into the other command buffer: its
   * uniforms, the palette among them, are pushed into that one again. */
  SDL_GPUCommandBuffer *frameCmd = gpu->cmd;
  SDL_GPURenderPass *framePass = gpu->pass;
  float fade[4];
  SDL_memcpy(fade, gpu->fragmentUniforms.fade, sizeof fade);
  gpu->cmd = late;
  gpu->pass = pass;
  gpu->palettePushed = false;
  gpu->masking = 1;
  gpu->fragmentUniforms.fade[1] = -3.0f;
  scene3dDrawList(gpu, gpu->cuts, gpu->cutCount, 0);
  gpu->masking = 2;
  gpu->fragmentUniforms.fade[1] = -4.0f;
  scene3dDrawList(gpu, gpu->thinned, gpu->thinnedCount, 0);
  /* And the walls and the ground in front of a silhouette, high enough to
   * hide it (uFade.y -5). */
  gpu->fragmentUniforms.fade[1] = -5.0f;
  scene3dDrawList(gpu, gpu->walled, gpu->walledCount, 0);
  gpu->masking = 0;
  SDL_EndGPURenderPass(pass);
  SDL_memcpy(gpu->fragmentUniforms.fade, fade, sizeof fade);
  gpu->cmd = frameCmd;
  gpu->pass = framePass;
  gpu->palettePushed = false;
  gpu->boundPipeline = -1;
  gpu->stats.cutDraws = gpu->cutCount;
  return true;
}

/* Whether the cut mask's pipelines were made: without them the trees are
 * see-through all the way round a tank, with no line. */
static bool scene3dCanCut(const Scene3dGpu *gpu) {
  return gpu->cutPipelines[0][0] != NULL && gpu->cutPipelines[0][1] != NULL &&
         gpu->cutPipelines[1][0] != NULL && gpu->cutPipelines[1][1] != NULL;
}

/* The trees the solid picture left out where they may hide a tank or a
 * builder, drawn solid wherever no tank's or builder's silhouette is, as in
 * the solid picture; their pixels inside one are drawn last, see-through
 * (scene3dCutTreesThrough). With no silhouette at all in the picture, as
 * for a tank just outside it, they are drawn solid all over. The cut mask
 * is made here too, for them and for the walls that hide a tank or a
 * builder. */
static void scene3dCutTrees(Scene3dGpu *gpu) {
  if ((gpu->thinnedCount == 0 && gpu->walledCount == 0) || gpu->pass == NULL) {
    gpu->cutCount = 0;
    gpu->walledCount = 0;
    return;
  }
  SDL_Rect scissor;
  bool kept = gpu->cutCount > 0 && scene3dCutScissor(gpu, &scissor);
  gpu->cutMade = kept && scene3dCutMask(gpu, &scissor);
  if (gpu->thinnedCount == 0) {
    /* Walls alone: drawn through once the sky is in. */
    return;
  }
  if (gpu->cutMade) {
    gpu->cutBound = true;
    gpu->fragmentUniforms.fade[1] = -1.0f;
    scene3dDrawList(gpu, gpu->thinned, gpu->thinnedCount, 0);
    gpu->cutBound = false;
  } else if (!kept && scene3dCanCut(gpu)) {
    /* No tank or builder left a silhouette: as if no tree were cut. */
    float clearings = gpu->fragmentUniforms.fade[0];
    gpu->fragmentUniforms.fade[0] = 0.0f;
    gpu->fragmentUniforms.fade[1] = 0.0f;
    scene3dDrawList(gpu, gpu->thinned, gpu->thinnedCount, 0);
    gpu->fragmentUniforms.fade[0] = clearings;
    gpu->stats.thinnedDraws = gpu->thinnedCount;
    gpu->thinnedCount = 0;
  }
  gpu->boundPipeline = -1;
  gpu->fragmentUniforms.fade[1] = 0.0f;
}

/* Last of all but the line, the cut trees' pixels over a tank's or a
 * builder's silhouette: first their depth alone, so that only the nearest
 * of them is left, then that one see-through over everything else, smoke
 * and bursts on the tank among it. One layer and no more, so they need no
 * sorting, and what is behind them shows the same however many trees stand
 * in the way. Over the player's own tank one between it and the eye is a
 * tinge of its own colour (SCENE3D_OCCLUDER_TANK_TINT), not grey. Without
 * the mask's pipelines the same two passes take every pixel of them. In a
 * frame that is finished the depth pass also writes their distance, marked
 * as theirs, so the creases run on round them as round the rest and are let
 * go by over what shows through them. */
static void scene3dCutTreesThrough(Scene3dGpu *gpu) {
  if (gpu->thinnedCount == 0 || gpu->pass == NULL) {
    gpu->thinnedCount = 0;
    return;
  }
  gpu->cutBound = gpu->cutMade;
  gpu->fragmentUniforms.fade[1] = gpu->cutMade ? -2.0f : 1.0f;
  for (int pass = 0; pass < 2; pass++) {
    gpu->thinDepth = pass == 0;
    scene3dDrawList(gpu, gpu->thinned, gpu->thinnedCount, SCENE3D_DRAW_BLEND);
  }
  gpu->thinDepth = false;
  gpu->cutBound = false;
  gpu->boundPipeline = -1;
  gpu->fragmentUniforms.fade[1] = 0.0f;
  gpu->stats.thinnedDraws = gpu->thinnedCount;
  gpu->thinnedCount = 0;
}

/* The tanks and builders walls hide, drawn through them as through a cut
 * tree: first the depth is set to the farthest wherever the cut mask has a
 * wall in front of a silhouette (scene3d_outline.frag.hlsl, uLine.x below
 * 0), then they are drawn again there, depth alone and then see-through
 * (scene3d.frag.hlsl, uFade.y -6), so only the nearest of them shows. Drawn
 * once the sky is in, as the sky fills only the farthest depth, and kept by
 * the scissor to the part of the picture the silhouettes are in. */
static void scene3dWallsSeeThrough(Scene3dGpu *gpu) {
  SDL_GPUGraphicsPipeline *punch = gpu->punchPipelines[gpu->drawSet];
  SDL_Rect scissor;
  if (gpu->cutMade && gpu->walledCount > 0 && gpu->cutCount > 0 &&
      punch != NULL && gpu->pass != NULL &&
      gpu->thinPipelines[gpu->drawSet][0] != NULL &&
      gpu->thinPipelines[gpu->drawSet][1] != NULL &&
      scene3dCutScissor(gpu, &scissor)) {
    struct {
      float colour[4][4];
      float line[4];
    } uniforms;
    SDL_zero(uniforms);
    uniforms.line[0] = -1.0f;
    uniforms.line[2] = (float)gpu->target->width;
    uniforms.line[3] = (float)gpu->target->height;
    SDL_SetGPUScissor(gpu->pass, &scissor);
    SDL_BindGPUGraphicsPipeline(gpu->pass, punch);
    gpu->boundPipeline = -1;
    SDL_PushGPUFragmentUniformData(gpu->cmd, 0, &uniforms, sizeof uniforms);
    SDL_GPUTextureSamplerBinding mask;
    mask.texture = gpu->target->cutMask;
    mask.sampler = gpu->samplerNearest;
    SDL_BindGPUFragmentSamplers(gpu->pass, 0, &mask, 1);
    SDL_DrawGPUPrimitives(gpu->pass, 3, 1, 0, 0);
    gpu->stats.draws++;
    gpu->palettePushed = false;
    gpu->cutBound = true;
    gpu->fragmentUniforms.fade[1] = -6.0f;
    for (int pass = 0; pass < 2; pass++) {
      gpu->thinDepth = pass == 0;
      scene3dDrawList(gpu, gpu->cuts, gpu->cutCount, SCENE3D_DRAW_BLEND);
    }
    gpu->thinDepth = false;
    gpu->cutBound = false;
    gpu->boundPipeline = -1;
    gpu->fragmentUniforms.fade[1] = 0.0f;
    if (gpu->pass != NULL) {
      scene3dScissorAll(gpu);
    }
  }
  gpu->walledCount = 0;
  gpu->cutCount = 0;
}

/* The line round each tank and builder where trees or walls hide it, from
 * the cut mask, over the part of the picture the silhouettes and their
 * lines can be in (scene3d_outline.frag.hlsl, scene3dCutScissor). */
static void scene3dCutLine(Scene3dGpu *gpu) {
  SDL_GPUGraphicsPipeline *pipeline = gpu->outlinePipelines[gpu->drawSet];
  SDL_Rect scissor;
  if (!gpu->cutMade || pipeline == NULL || gpu->pass == NULL ||
      !scene3dCutScissor(gpu, &scissor)) {
    gpu->cutMade = false;
    return;
  }
  struct {
    float colour[4][4];
    float line[4];
  } uniforms;
  SDL_zero(uniforms);
  for (int i = 0; i < 4; i++) {
    for (int c = 0; c < 3; c++) {
      uniforms.colour[i][c] = kScene3dCutColour[i][c];
    }
  }
  uniforms.line[0] = (float)scene3dCutLineWidth(gpu);
  uniforms.line[1] = SCENE3D_CUT_EDGE;
  uniforms.line[2] = (float)gpu->target->width;
  uniforms.line[3] = (float)gpu->target->height;
  SDL_SetGPUScissor(gpu->pass, &scissor);
  SDL_BindGPUGraphicsPipeline(gpu->pass, pipeline);
  gpu->boundPipeline = -1;
  SDL_PushGPUFragmentUniformData(gpu->cmd, 0, &uniforms, sizeof uniforms);
  SDL_GPUTextureSamplerBinding mask;
  mask.texture = gpu->target->cutMask;
  mask.sampler = gpu->samplerNearest;
  SDL_BindGPUFragmentSamplers(gpu->pass, 0, &mask, 1);
  SDL_DrawGPUPrimitives(gpu->pass, 3, 1, 0, 0);
  gpu->stats.draws++;
  scene3dScissorAll(gpu);
  gpu->cutMade = false;
}

bool scene3dGpuFrameEnd(Scene3dGpu *gpu) {
  if (gpu == NULL || gpu->cmd == NULL) {
    return false;
  }
  /* The trees the solid picture left out where they may hide a tank or a
   * builder, solid wherever they do not, before anything see-through is
   * drawn over them. */
  scene3dCutTrees(gpu);
  /* The sky and the sea beyond the map, wherever nothing solid was drawn. */
  if (gpu->skyOn) {
    SDL_BindGPUGraphicsPipeline(gpu->pass,
                                gpu->skyPipelines[gpu->drawSet]);
    gpu->boundPipeline = -1;
    SDL_PushGPUFragmentUniformData(gpu->cmd, 0, &gpu->skyUniforms,
                                   sizeof gpu->skyUniforms);
    /* The marks' images, white where a mark has none. */
    SDL_GPUTextureSamplerBinding marks[2];
    for (int m = 0; m < 2; m++) {
      const Scene3dGpuTexture *image = gpu->skyImages[m];
      marks[m].texture = image != NULL ? image->texture : gpu->white;
      marks[m].sampler = image != NULL ? image->sampler : gpu->samplerLinear;
    }
    SDL_BindGPUFragmentSamplers(gpu->pass, 0, marks, 2);
    SDL_DrawGPUPrimitives(gpu->pass, 3, 1, 0, 0);
    gpu->stats.draws++;
  }
  /* The tanks and builders walls hide, drawn through them. */
  scene3dWallsSeeThrough(gpu);
  /* The marks on the ground, under everything else see-through. */
  if (gpu->marksThisFrame) {
    uint32_t revision = 0;
    const Scene3dMesh *marks = scene3dEntitiesMarksIn(gpu->entities, &revision);
    if (marks != NULL && (gpu->marksMesh == NULL ||
                          revision != gpu->marksRevision)) {
      if (gpu->marksMesh == NULL) {
        gpu->marksMesh = SDL_calloc(1, sizeof *gpu->marksMesh);
        if (gpu->marksMesh != NULL) {
          gpu->marksMesh->vramKind = SCENE3D_VRAM_GROUND;
        }
      }
      if (gpu->marksMesh != NULL) {
        scene3dMarksBuffersSize(gpu, gpu->marksMesh);
        scene3dMeshUpload(gpu, gpu->marksMesh, marks, NULL,
                          scene3dLateCmd(gpu));
      }
      gpu->marksRevision = revision;
    }
    if (marks != NULL && gpu->marksMesh != NULL &&
        gpu->marksMesh->indexCount > 0) {
      Scene3dGpuDraw draw;
      SDL_zero(draw);
      draw.mesh = gpu->marksMesh;
      draw.model[0] = draw.model[5] = draw.model[10] = draw.model[15] = 1.0f;
      draw.flags = SCENE3D_DRAW_TWO_SIDED;
      scene3dKeep(gpu, &draw, 0, gpu->marksMesh->indexCount,
                  SCENE3D_RANK_GROUND * 2.0f, gpu->marksMesh->centre,
                  gpu->marksMesh->radius);
    }
  }
  /* The white water boats leave, over the water and under everything else
   * see-through, drawn as part of the frame's batch. */
  if (gpu->marksThisFrame) {
    const Scene3dMesh *wakes = scene3dEntitiesWakesIn(gpu->entities);
    if (wakes != NULL && wakes->indexCount >= 3 && wakes->vertCount > 0) {
      Scene3dGpuDraw draw;
      SDL_zero(draw);
      draw.model[0] = draw.model[5] = draw.model[10] = draw.model[15] = 1.0f;
      if (scene3dKeep(gpu, &draw, 0, 0, SCENE3D_RANK_GROUND * 0.5f, NULL,
                      -1.0f)) {
        gpu->kept[gpu->keptCount - 1].batch = true;
        gpu->kept[gpu->keptCount - 1].wakes = wakes;
      }
    }
  }
  /* Everything see-through, over the finished solid picture. */
  if (gpu->keptCount > 1) {
    SDL_qsort(gpu->kept, (size_t)gpu->keptCount, sizeof *gpu->kept,
              scene3dKeptCompare);
  }
  scene3dHalfPick(gpu);
  /* The batched ones are put together into a draw for each texture and
   * sides drawn, near enough (scene3dGroupKept): their triangles go into the
   * batch and the first of each draw is left to draw them all. */
  gpu->batchCount = 0;
  Uint64 batchBegan = SDL_GetTicksNS();
  int blended = scene3dGroupKept(gpu);
  Uint64 batchFilled = SDL_GetTicksNS();
  if (gpu->batchCount > 0) {
    Uint32 bytes = gpu->batchCount * (Uint32)sizeof(Scene3dVertex);
    /* Kept at the most a frame has needed, and grown to twice that and at
     * least SCENE3D_BATCH_BYTES_LEAST, so a fight that gets busier does not
     * make it again frame after frame. */
    Uint32 room = bytes <= gpu->batchBytes ? bytes
                  : bytes * 2u > SCENE3D_BATCH_BYTES_LEAST
                      ? bytes * 2u
                      : SCENE3D_BATCH_BYTES_LEAST;
    if (!scene3dMeshReserve(gpu, &gpu->batchBuffer, &gpu->batchBytes, room,
                            SDL_GPU_BUFFERUSAGE_VERTEX, SCENE3D_VRAM_MODELS) ||
        !scene3dUploadBatch(gpu, bytes, scene3dLateCmd(gpu))) {
      gpu->batchCount = 0;
    }
  }
  gpu->stats.batchVerts = gpu->batchCount;
  gpu->stats.batchNs = batchFilled - batchBegan;
  gpu->stats.batchSendNs = SDL_GetTicksNS() - batchFilled;
  if (gpu->softPass) {
    scene3dSoftPassBegin(gpu);
  }
  bool layHalf = gpu->halfMade;
  for (int i = 0; i < gpu->keptCount && gpu->pass != NULL; i++) {
    const Scene3dKept *k = &gpu->kept[i];
    SDL_GPUTextureSamplerBinding samplers[SCENE3D_FRAG_SAMPLERS];
    SDL_GPUBufferBinding vertexBinding, indexBinding;
    if (gpu->halfMade && k->stage == SCENE3D_HALF_SMOKE) {
      continue;
    }
    if (layHalf && k->stage == SCENE3D_HALF_AFTER) {
      scene3dHalfLay(gpu);
      layHalf = false;
    }
    if (k->count == 0 || (k->draw.mesh == NULL && gpu->batchCount == 0)) {
      continue;
    }
    scene3dDrawRange(gpu, &k->draw, SCENE3D_DRAW_BLEND, k->first, k->count,
                     samplers, &vertexBinding, &indexBinding);
  }
  if (layHalf) {
    scene3dHalfLay(gpu);
  }
  gpu->stats.blendedDraws = blended;
  gpu->keptCount = 0;

  /* Then, over everything else, the cut trees' pixels over a tank or a
   * builder, see-through, and last the line round each tank and builder
   * where trees or walls hide it. */
  scene3dCutTreesThrough(gpu);
  scene3dCutLine(gpu);

  /* The models and textures made in the frame go to the GPU before
   * anything that draws them. Then the shadow map: the frame reads it. So
   * does anything uploaded as the frame ended. */
  if (gpu->uploadCmd != NULL) {
    if (!SDL_SubmitGPUCommandBuffer(gpu->uploadCmd)) {
      SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: submit uploads: %s",
                   SDL_GetError());
    }
    gpu->uploadCmd = NULL;
  }
  scene3dStageOpenDone(&gpu->stage);
  if (gpu->shadowCmd != NULL) {
    if (gpu->shadowPass != NULL) {
      SDL_EndGPURenderPass(gpu->shadowPass);
      gpu->shadowPass = NULL;
    }
    if (!SDL_SubmitGPUCommandBuffer(gpu->shadowCmd)) {
      SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: submit shadows: %s",
                   SDL_GetError());
    }
    gpu->shadowCmd = NULL;
  } else if (gpu->lateCmd != NULL) {
    if (!SDL_SubmitGPUCommandBuffer(gpu->lateCmd)) {
      SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: submit uploads: %s",
                   SDL_GetError());
    }
  }
  gpu->lateCmd = NULL;
  if (gpu->pass != NULL) {
    SDL_EndGPURenderPass(gpu->pass);
  }
  gpu->pass = NULL;
  gpu->softOn = false;
  if (gpu->finish) {
    scene3dFinish(gpu, gpu->target);
  }
  bool ok = SDL_SubmitGPUCommandBuffer(gpu->cmd);
  gpu->cmd = NULL;
  if (!ok) {
    SDL_LogError(SDL_LOG_CATEGORY_RENDER, "scene3d: submit: %s",
                 SDL_GetError());
  }
  return scene3dGpuCountFrame(gpu, ok);
}

void scene3dGpuSetEntities(Scene3dGpu *gpu, Scene3dEntityState *state) {
  if (gpu != NULL && gpu->entities != state) {
    gpu->entities = state;
    /* Another state's marks: its revisions are not this one's. */
    gpu->marksRevision = 0xFFFFFFFFu;
  }
}

void scene3dGpuSetWind(Scene3dGpu *gpu, bool on) {
  if (gpu != NULL) {
    gpu->windOff = !on;
  }
}

void scene3dGpuSetMarks(Scene3dGpu *gpu, bool on) {
  if (gpu != NULL) {
    gpu->marksOff = !on;
  }
}

void scene3dGpuFrameStats(const Scene3dGpu *gpu, Scene3dGpuStats *out) {
  if (out == NULL) {
    return;
  }
  if (gpu == NULL) {
    SDL_zerop(out);
    return;
  }
  *out = gpu->stats;
  out->buffersMade = gpu->buffersMade;
  out->transfersMade = gpu->transfersMade;
  out->texturesMade = gpu->texturesMade;
  out->uploadSubmits = gpu->uploadSubmits;
}
