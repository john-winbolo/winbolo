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

/* The 3D view's fragment shader: texture times vertex colour (vertex colour
 * alone where uv is SCENE3D_UV_NONE), an alpha test, the surface pattern its
 * material asks for, one directional light plus ambient with a shadow map,
 * then haze toward the fog colour by distance from the camera and by the
 * draw's own haze amount. The uniform block is Scene3dFragmentUniforms in
 * scene3d_gpu.c and must match it byte for byte.
 *
 * A vertex's material is the length of its normal, a SCENE3D_MATERIAL_*
 * value from scene3d_types.h: 0 unlit, 1 plain, 2 water, 3 ground, 4 masonry,
 * 5 swamp, 6 rock, 7 glow, 8 track, 9 leaves, 10 cloth, 11 gun, 12 bow wave,
 * 13 leaves from far off, 14 a flat shape facing the eye, 15 a forest's middle,
 * 16 small things on the ground, 17 paving, 18 foam, 20 and 21 a soft lobe of
 * smoke or fire (scene3d_models.h), 23 a seam's pipe. A vertex that names its
 * material in its tag (SCENE3D_TAG_NONE) has it in tag.x instead, as the vertex
 * shader passes it on, and what it carries in tag.y. Leaves, cloth and a gun
 * are moved by the vertex shader and drawn here as plain.
 *
 * Colours may come out brighter than white: a face in full sun, a glint on
 * water, anything that glows. A frame drawn for finishing keeps that and the
 * last pass folds it back; a frame drawn straight to the picture loses it at
 * white.
 *
 * Trees (leaves, leaves from far off and a forest's middle) are cut away
 * where they hide a tank or a builder at the places uFadeAt names: the solid
 * picture leaves out every pixel of a tree that could stand between the eye
 * and one (cutAt), and the drawer draws those pixels again once the picture
 * is done: solid where the cut mask holds no tank's silhouette, and inside
 * one see-through, the nearest of them alone (uFade.y). Where a pixel is
 * cut comes from where it is and nothing else, so a tree needs nothing in
 * its vertices for it. Over the player's own tank, a tree between it and
 * the eye is drawn as a tinge of its own colour in place of the grey
 * (tinge), which the vertex shader works out for the whole tree.
 *
 * Walls and the ground that hide one are marked in the cut mask too
 * (uFade.y -5, wallAt), and once the sky is drawn the tank or the builder is
 * drawn again there, through them, as much as through a cut tree (-6).
 *
 * A draw of ground built with every square live (SCENE3D_DRAW_LIT) is
 * coloured here as the ground builder would have coloured remembered ground,
 * by how lit the lit map says the ground under the pixel is, so that it can
 * brighten and dim as it comes into sight and goes out of it, and made a
 * little brighter where the lit map's blue says light coming into sight has
 * just reached it. In a frame that shows a host's marks the blue is the
 * squares marked instead (markSquares).
 *
 * Painted ground may wear a skin's images (Ground images in
 * scene3d_types.h), one layer of uGround for each, laid by world position:
 * the image multiplies the colour in place of the material's own pattern,
 * and where a triangle blends between squares each square's image is mixed
 * by how near its middle is, the built-in pattern standing for any square
 * that has none.
 *
 * A texture multiplies the colour, alpha and all, so its alpha shows on a
 * see-through triangle and is lost on a solid one; a skin file's image may
 * also cut its part out where its alpha is low, as the vertex shader passes
 * on (Image alpha in scene3d_types.h).
 *
 * The miniature look takes its colours and its finish from scene3d_palette.h.
 *
 * Regenerate scene3d_shaders.inc with tools/build_scene3d_shaders.py after
 * any change. */

#include "../scene3d_palette.h"
#include "../scene3d_palette_names.h"
#include "../scene3d_swamp_pool.h"

/* A colour of the miniature look's palette as a float3, 0..1, by its
 * number (SCENE3D_PALI_* in scene3d_palette_names.h): the built-in
 * scene3d_palette.h's, or the skin's in its place. */
#define PAL(i) (uPalette[i].rgb)
/* A palette colour times a fixed number (SCENE3D_PALS_* in
 * scene3d_palette_names.h), worked out with the palette before the frame,
 * and not here for each pixel. */
#define PALS(i) (uPaletteScaled[i].rgb)
/* A number of the palette (SCENE3D_PALN_*), and one of three numbers. */
#define PALN(i) (uPaletteNumbers[(i) >> 2][(i) & 3])
#define PALN3(i) float3(PALN(i), PALN((i) + 1), PALN((i) + 2))
/* Where DustSpare's edges, a tenth either side of it, come among the
 * numbers: worked out with the palette before the frame, and not here for
 * each pixel. */
#define PALN_SPARE_LOW  SCENE3D_PAL_NUMBERS
#define PALN_SPARE_HIGH (SCENE3D_PAL_NUMBERS + 1)
/* lerp between two palette colours, in the one way the compiler takes when
 * both are fixed numbers: from a, the way to b times t. */
float3 palMix(float3 a, float3 b, float t) {
  return a + t * (b - a);
}
float palMix1(float a, float b, float t) {
  return a + t * (b - a);
}

Texture2D      uTexture       : register(t0, space2);
SamplerState   uSampler       : register(s0, space2);
Texture2D      uShadowMap     : register(t1, space2);
SamplerState   uShadowSampler : register(s1, space2);
Texture2D      uLitMap        : register(t2, space2);
SamplerState   uLitSampler    : register(s2, space2);
Texture2DArray uGround        : register(t3, space2);
SamplerState   uGroundSampler : register(s3, space2);
/* A model's maps, for ultra quality's light (mapNormal, mapFinish). */
Texture2D      uNormalMap     : register(t4, space2);
SamplerState   uNormalSampler : register(s4, space2);
Texture2D      uFinishMap     : register(t5, space2);
SamplerState   uFinishSampler : register(s5, space2);
/* The solid picture's distances, which ultra quality's soft lobes fade
 * against (uBlast.y). */
Texture2D      uSolid         : register(t6, space2);
SamplerState   uSolidSampler  : register(s6, space2);
/* The flood map (scene3d.vert.hlsl), read with Load alone. */
Texture2D<float4> uFloodMap   : register(t7, space2);
SamplerState   uFloodSampler  : register(s7, space2);

cbuffer FragmentUniforms : register(b0, space3) {
  float4   uLightDir;    /* xyz: the direction the light travels, world
                            space; w: not used (the vertex shader ends small
                            things on the ground) */
  float4   uLightColour; /* rgb; w the skin's SunCurve, 0 for none */
  float4   uAmbient;     /* rgb */
  float4   uFogColour;   /* rgb */
  float4   uCameraPos;   /* xyz; w: with a sky, how much brighter the haze
                            is looking due north, and darker due south */
  float4   uParams;      /* x fog start, y fog end, z alpha cutoff, w haze */
  float4   uShadow;      /* x strength (0: no shadows), y how far apart the
                            shadow map is sampled, in uv, z the time in seconds, w
                            1 draws the squares' edges on the ground */
  float4   uSky;         /* rgb: the sky overhead; w: how many times over its
                            colour a glowing surface is drawn */
  float4   uMore;        /* x: shadow samples each side of the middle one,
                            1 or 2; y: 1 thickens haze in low ground; z: 1
                            writes the distance from the eye as alpha */
  float4x4 uShadowViewProj; /* world to the shadow map's clip space */
  float4   uLit;         /* x: 1 colours this draw by the lit map; y: 1 reads
                            each square's own amount (green) in place of the
                            share round it (red), for ground from a tile
                            sheet; z: how much of its colour remembered ground
                            loses; w: how much brighter the front of light
                            coming into sight (255 less the blue) makes it,
                            or 2 when the blue is the squares a host has
                            marked */
  float4   uLitTint;     /* rgb: what multiplies remembered ground's colour;
                            w: what multiplies see-through water's alpha,
                            1 for the built-in (a skin's WaterOpacity) */
  float4   uFade;        /* x: how many of uFadeAt are in use; y: what this
                            draw does with a tree's pixels that are thinned:
                            0 leaves them out, 1 draws them alone,
                            see-through, and leaves out everything else, 2
                            (into the shadow map) leaves out those more than
                            a fifth thinned. With the cut mask (uSolid holds
                            it then, CUT_* below): -1 draws them solid where
                            the mask has no tank, -2 see-through where it
                            has one, -3 writes a tank's silhouette into the
                            mask, z its colour, -4 writes where they are
                            into it. z: how much of a tree shows where it is
                            thinned all the way; w: how far past its reach
                            the thinning dies away (in the shadow map). With
                            -2 a tree between the eye and the player's own
                            tank shows over that tank as a tinge of its own
                            colour in place of this (tinge, below) */
  float4   uFadeAt[16];  /* xyz: where a tank or a builder stands, in
                            world space, at its middle's height; w: how far
                            round it trees are thinned all the way */
  float4   uFoam;        /* rgb: what multiplies white water's colour, white
                            unless a skin gives another; w: 1 where the
                            grid is drawn on water, 0 where a skin keeps it
                            off (WaterGrid=Off) */
  float4   uGroundLayer[5]; /* for each of painted ground's surfaces, four
                               to a row: the layer of uGround it is drawn
                               with, -1 for none */
  float4   uGroundScale[5]; /* and one over how many squares a copy of its
                               image covers */
  /* A model's maps at ultra quality (mapNormal, mapFinish). */
  float4   uMaps;        /* x: 1 where the draw has a normal map; y: 1 where
                            it has a finish map; z: the normal map's scale;
                            w: how far the sky's layout is turned clockwise
                            round (SkyBearing), in radians */
  /* Ultra quality's light (richLight). */
  float4   uRich;        /* x: 1 lights surfaces as ultra quality does; y:
                            1 draws the miniature look's surfaces, its
                            palette, its finish and its dust (the skin's
                            look, SCENE3D_STYLE_MINIATURE, at any quality);
                            z: how much less ground out of sight
                            is dimmed, greyed and cooled (rememberedAt), at
                            every quality: 0 in full, 1 drawn as in sight;
                            w: how strong the wet band on the ground just
                            above a shore and the foam that comes and goes
                            along it are, 0 for neither, 1 the built-in */
  float4   uHorizon;     /* rgb: the sky at the horizon, as the sky behind
                            the scene is drawn; w: 1 where the grid is drawn
                            lighter than dark ground (a skin's Grid=On) */
  float4   uFarSea;      /* rgb: the sea beyond the map as the sky behind the
                            scene colours it, before its reflections; w: 1
                            where a skin keeps the grid off plain level tops
                            and masonry (RoofGrid=Off), 0 otherwise */
  float4   uSunWay;      /* xyz: the way to the sun the sky draws, unit; w:
                            1 with a sky, 0 for none (the light's way) */
  /* The light from blasts, at high and ultra quality, and ultra quality's
     soft lobes (blastLight, softLobe). */
  float4   uBlast;       /* x: how many of uBlastAt are lit with; y: 1 while
                            soft lobes fade against uSolid; zw: one over the
                            picture's width and height */
  float4   uBlastAt[8];  /* xyz: where a light from a blast is; w: how far
                            it reaches */
  float4   uBlastColour[8]; /* rgb: its colour times how bright it is; w: how
                               many of its walls stop it (blastPast) */
  /* The walls that stop each light from a blast, four to a light: x and y
     the west and north edges of a box of building squares, z and w its east
     and south ones. */
  float4   uBlastWall[32];
  float4   uBlastTop[8];  /* how high each of a light's four walls stands */
  /* Craters filling with water at ultra quality (scene3d_flood.h): x 1 in
     a draw of the ground while any square is filling, 0 otherwise; z the
     entity builder's clock the flood map's times are on. And the flood
     map's window: x and y its north west corner, z its side in points. */
  float4   uFloodInfo;
  float4   uFloodWindow;
  /* The squares the picture is kept to: x and y the west and north edges of
     the window, z and w its east and south ones, on level ground (y = 0) in
     world space. With z below x there is no window. Nothing whose line of
     sight meets level ground outside it is drawn, into the picture or into
     the shadow map. */
  float4   uWindow;
  /* Under the deep sea (a skin's WaterAbsorption): x how fast what lies
     on its bed (seaBedShare) goes towards uAbyss per square of depth under
     its surface, 0 for not at all; y the surface's height. z how far a
     river's bed lies under its surface (RiverBedDepth), for its dirt; w
     a river's surface's height. */
  float4   uDeep;
  float4   uAbyss;
  /* A river's bed of dirt (a skin's RiverBedDark), on a vertex of ground
   * that carries SCENE3D_BED_DIRT: rgb its dark (uDirtDark) and its flecks
   * (uDirtSpeck), 0..1, which take the place of the bed's own colour
   * (uDirtBed's, uDirtSeaBed's by the deep sea's share) with its dimming
   * and tint; uDirtDark.w 1 where there is one; uDirtSpeck.w how fast the bed darkens, e to the minus it
   * per square under a river's surface (uDeep.w), 0 for not at all; and
   * uAbyss.w how much a river's water over it hides at its deepest, as
   * uLitTint.w for the rest. */
  float4   uDirtDark;
  float4   uDirtSpeck;
  /* x: how much of the water's ripples, glints and blotches show
   * (WaterRipples), 1 as built in, 0 a plain flat surface. Over a river's
   * bed of dirt: y how much light foam lies along its banks (RiverEdge),
   * z what its wet bank's colour is multiplied by (0.35 as built in, 1
   * for not darkened), w how many blocky steps it goes down in
   * (BankSteps), 0 for none. */
  float4   uWater;
  /* x: how much of the water's pale blotches show (WaterBlotches): its
   * shading in soft patches and its pale patches, and at ultra quality
   * the bed's banks and weed under it; 1 as built in, 0 none, with its
   * glints and reflections left as they are. */
  float4   uWaterMore;
  /* The bed's own colours under a river's bed of dirt, 0..1: rgb the
   * river's (RiverBed) and the deep sea's (SeaBed). */
  float4   uDirtBed;
  float4   uDirtSeaBed;
  /* x: the shadow map's side in pixels (sunReaching); y: 1 has Metal's
   * SCENE3D_SPLIT_REST build keep water's pixels (see below); zw: not
   * used. */
  float4   uShadowMapSize;
};

/* What stays the same for a whole frame (Scene3dPaletteUniforms in
 * scene3d_gpu.c, byte for byte). */
cbuffer PaletteUniforms : register(b1, space3) {
  /* The miniature look's palette (PAL): each colour of scene3d_palette.h,
   * or the skin's in its place, 0..1, and in w its lightness (lumaOf). */
  float4   uPalette[SCENE3D_PAL_SHADER_COLOURS];
  /* Palette colours times fixed numbers (PALS), 0..1. */
  float4   uPaletteScaled[SCENE3D_PAL_SCALED];
  /* The palette's numbers (PALN), four to a row, and after them DustSpare
   * less a tenth and plus a tenth. */
  float4   uPaletteNumbers[(SCENE3D_PAL_NUMBERS + 2 + 3) / 4];
  /* The miniature look's named materials a skin chooses
   * (SCENE3D_MATSLOT_* in scene3d_types.h), 0 for the built-in one of
   * each: x a building's faces (0 brick, rendered where the builder says; 1
   * render; 2 plain), y a pitched roof (0 tiles, 1 plain), z a flat roof (0
   * felt, 1 plain), w dressed stone and the tops of walls (0 stone, 1
   * plain); then x a road (0 asphalt, 1 plain), y paving (0 slabs, 1
   * plain), z a bridge's deck (0 planks, 1 plain), w not used. */
  float4   uMaterials[2];
};

/* Built with SCENE3D_QUALITY_MOST defined, the shader keeps only what the
 * quality levels up to that one draw (SCENE3D_PRESET_* of scene3d_detail.h:
 * 0 low, 1 medium, 2 high; 3, ultra, keeps everything), for a build that is
 * smaller and quicker to make ready. The uniforms that only higher levels set (scene3dGpuFrameBegin and
 * the draw's own in scene3d_gpu.c) are read as the values those levels give
 * them, so the shader compiler leaves out the code behind them: the rich
 * lighting (uRich.x), a model's maps (uMaps.x and y), the soft lobes'
 * fading (uBlast.y) and craters filling with water (uFloodInfo.x) are ultra
 * quality's alone; light from blasts (uBlast.x) and the wider shadow
 * sampling (uMore.x 2) begin at high. Low and medium give them all the same
 * values. Everything else, the miniature look included, which a skin
 * chooses at any quality, is left as it is. Without the define the shader
 * reads them all. */
#if defined(SCENE3D_QUALITY_MOST) && SCENE3D_QUALITY_MOST < 3
#define uRich float4(0.0, uRich.y, uRich.z, uRich.w)
#define uMaps float4(0.0, 0.0, uMaps.z, uMaps.w)
#define uFloodInfo float4(0.0, uFloodInfo.y, uFloodInfo.z, uFloodInfo.w)
#if SCENE3D_QUALITY_MOST >= 2
#define uBlast float4(uBlast.x, 0.0, uBlast.z, uBlast.w)
#define uMore float4(2.0, uMore.y, uMore.z, uMore.w)
#else
#define uBlast float4(0.0, 0.0, uBlast.z, uBlast.w)
#define uMore float4(1.0, uMore.y, uMore.z, uMore.w)
#endif
#endif

/* Only for measuring how long a browser takes to make the shader ready
 * without the miniature look: built with SCENE3D_MEASURE_PLAIN_LOOK
 * defined, uRich.y is read as 0, as it is for a skin without that look, and
 * the code for the look is left out. Such a build draws a miniature skin
 * wrongly and is never shipped. */
#ifdef SCENE3D_MEASURE_PLAIN_LOOK
#ifdef uRich
#undef uRich
#define uRich float4(0.0, 0.0, uRich.z, uRich.w)
#else
#define uRich float4(uRich.x, 0.0, uRich.z, uRich.w)
#endif
#endif

/* For Metal alone the shader is built as three in place of the one
 * (scene3d_shaders_metal.inc; scene3d_gpu.c draws with all three there, one
 * after another): Apple's compiler for its own GPUs stops while it builds the
 * one, with water and white water at ultra quality in it beside everything
 * else. Each draws the pixels of its own materials and discards the rest:
 *   SCENE3D_SPLIT_REST   everything but water and white water, whose code is
 *                        left out;
 *   SCENE3D_SPLIT_WATER  water (SCENE3D_MATERIAL_WATER) alone;
 *   SCENE3D_SPLIT_WHITE  white water (SCENE3D_MATERIAL_BOW_WAVE and
 *                        SCENE3D_MATERIAL_FOAM, which this shader draws
 *                        alike) alone.
 * The last two read the material as a fixed number, which every compiler
 * then leaves the other materials out for. Without any of the three defined
 * the shader is the same as it always was. */

/* Built a third time with SCENE3D_LOBES_ALONE defined (kScene3dFragLobes in
 * scene3d_shaders.inc), for the half-size image of smoke and fire
 * (scene3d_gpu.c, scene3dHalfSmoke): only soft lobes are drawn with it, so
 * what they never use is read here as the value it has for them, and the
 * shader compiler leaves out the code behind it. It also writes how far off
 * the smoke is (LobeOutput) and reads the solid picture's distances from an
 * image of one channel. */
#ifdef SCENE3D_LOBES_ALONE
#define uFade float4(0.0, 0.0, uFade.z, uFade.w)
#define uLit float4(0.0, uLit.y, uLit.z, 0.0)
#define uMaps float4(0.0, 0.0, uMaps.z, uMaps.w)
#define uParams float4(uParams.x, uParams.y, 0.0, uParams.w)
#define uMore float4(uMore.x, uMore.y, 0.0, 1.0)
#define uShadow float4(uShadow.x, uShadow.y, uShadow.z, 0.0)
#define uBlast float4(uBlast.x, 1.0, uBlast.z, uBlast.w)
#endif

struct FragmentInput {
  float3 worldPos : TEXCOORD0;
  float3 normal   : TEXCOORD1;
  float2 uv       : TEXCOORD2;
  float4 colour   : TEXCOORD3;
  float  distance : TEXCOORD4;
  float2 extra    : TEXCOORD5; /* a track's links and their blur; a tree's
                                  tinge over the player's own tank and how
                                  far it stands between the eye and it */
  float2 tag      : TEXCOORD6; /* the material named, -1 for none, and what
                                  it carries */
  float2 smear    : TEXCOORD7; /* a textured track's smear at full blur */
  nointerpolation float2 ground : TEXCOORD8; /* the vertex's texture
                                  coordinates as they are: a skin's image
                                  for painted ground, where below -1 */
  float  imageCut : TEXCOORD9; /* where a skin file's image's alpha cuts
                                  the part: under it a pixel is not drawn */
  float3 local    : TEXCOORD10; /* the point in the model's own space */
  nointerpolation float4 floodLayer : TEXCOORD11; /* ground round a crater
                                  filling with water: x 1 for its ground, 0
                                  for anything else; y which of the nine
                                  squares round the crater, 4 its own; z 1
                                  for the ground as it is now round one, 2
                                  for the ground as it was, 3 for ground as
                                  it is now drawn always, 0 for anything
                                  else; w 1 for a crater's own water, 0 for
                                  anything else */
  float4 pixelPos : SV_Position;
};

/* A hash of whole numbers, done in integers: every GPU gets the same value
 * for the same cell, so two noise cells that share a corner agree on it. */
float hash21(float2 p) {
  uint2 q = asuint(int2(floor(p))) * uint2(1597334673u, 3812015801u);
  uint n = (q.x ^ q.y) * 1597334673u;
  return float(n >> 8) * (1.0 / 16777216.0);
}

/* Smooth noise, 0..1, one lump to a unit. */
float valueNoise(float2 p) {
  float2 i = floor(p);
  float2 f = frac(p);
  f = f * f * (3.0 - 2.0 * f);
  float a = hash21(i);
  float b = hash21(i + float2(1.0, 0.0));
  float c = hash21(i + float2(0.0, 1.0));
  float d = hash21(i + float2(1.0, 1.0));
  return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

/* How much of a point white water covers, from how much the vertices ask
 * for (amount, 0..1) and how broken it is (0..1): an even wash, or patches
 * that thin out from their edges as the amount falls, with small bubbles
 * round them, all drifting slowly. Patches finer than a pixel go back to the
 * even wash so they do not crawl. */
float foamCover(float2 p, float amount, float broken, float pixel) {
  float time = uShadow.z;
  float fineness = saturate(1.0 - pixel * 7.0);
  float2 drift = float2(time * 0.11, -time * 0.08);
  /* Each layer turned its own way, so no grid shows in them. */
  float2 turned = float2(p.x * 0.8 - p.y * 0.6, p.x * 0.6 + p.y * 0.8);
  float2 slant = float2(p.x * 0.28 + p.y * 0.96, p.y * 0.28 - p.x * 0.96);
  float lumps = valueNoise(turned * 5.0 + drift);
  float bubbles = lerp(0.5, valueNoise(slant * 17.0 - drift * 2.5), fineness);
  float n = saturate((lumps * 0.55 + bubbles * 0.45 - 0.5) * 2.2 + 0.5);
  float edge = 0.16 + 0.30 * (1.0 - fineness);
  float patches = smoothstep(n - edge, n + edge, amount * 1.2);
  float show = broken * saturate(1.0 - pixel * 3.0);
  float cover = lerp(amount, patches * (0.45 + 0.55 * amount), show);
  /* Close to, fine flecks all through it. */
  float fleck = lerp(1.0, 0.75 + 0.5 * valueNoise(turned * 34.0 + drift * 3.0),
                     fineness * fineness);
  return saturate(cover * fleck);
}

/* How much of a point of ground or a dot under the deep sea is the deep
 * sea's (SCENE3D_BED_SEA, or SCENE3D_BED_DIRT less it, in its tag[1]), for
 * WaterAbsorption: 0 for anything else, a crater's floor, a river's bed or
 * a tank that lies as low. */
float seaBedShare(float tagY) {
  if (tagY < -3.5) return saturate(-tagY - 4.0);
  if (tagY < -1.5) return saturate(-tagY - 2.0);
  return 0.0;
}

/* How much of the sun reaches a point: 1 in the open, 0 in full shadow.
 * seaBed: how much of it lies on the deep sea's bed (seaBedShare). */
float sunReaching(float3 worldPos, float3 normal, float seaBed) {
  float4 clip = mul(uShadowViewProj, float4(worldPos + normal * 0.035, 1.0));
  float edge = max(abs(clip.x), abs(clip.y));
  if (edge >= 1.0 || clip.z >= 1.0 || clip.z <= 0.0) {
    return 1.0;
  }
  float2 uv = float2(clip.x * 0.5 + 0.5, 0.5 - clip.y * 0.5);
  float lit = 0.0;
  int each = uMore.x > 1.5 ? 2 : 1;
  /* The samples reach the same way out whatever their number, so more of
   * them make a smoother edge of the same width. */
  float spread = uShadow.y * 2.8 / float(each);
  /* A surface the light strikes at a slant lies deeper in the map the
   * further a sample reaches across it. Each sample allows for the depth the
   * surface can sink by on this slant over its own reach, and half a map
   * pixel more, so a flat roof or a slope does not shadow itself in bands
   * (without this it does with a map 2048 across). The middle sample keeps
   * the small fixed allowance, so a shadow still meets what casts it. */
  float mapSide = max(uShadowMapSize.x, 1.0);
  float perWorld = max(length(mul(uShadowViewProj, float4(1.0, 0.0, 0.0, 0.0)).xy),
                       length(mul(uShadowViewProj, float4(0.0, 0.0, 1.0, 0.0)).xy));
  float facing = saturate(dot(normal, -uLightDir.xyz));
  float slant = min(sqrt(1.0 - facing * facing) / max(facing, 0.05), 4.0);
  float deep = abs(mul(uShadowViewProj, float4(uLightDir.xyz, 0.0)).z);
  /* the depth sunk per unit of the map's uv reached, on this slant */
  float sink = 2.0 / max(perWorld, 1e-6) * slant * deep;
  for (int dy = -each; dy <= each; dy++) {
    for (int dx = -each; dx <= each; dx++) {
      float2 step = float2(dx, dy) * spread;
      float2 at = uv + step;
      float nearest = uShadowMap.SampleLevel(uShadowSampler, at, 0.0).r;
      float bias = 0.00015 + (length(step) + 0.5 / mapSide) * sink;
      lit += (clip.z - bias <= nearest) ? 1.0 : 0.0;
    }
  }
  lit /= float((2 * each + 1) * (2 * each + 1));
  lit = smoothstep(0.0, 1.0, lit);
  /* Under the deep sea a shadow is lost in the dark water, all of it a
   * square down. */
  if (uDeep.x > 0.0 && seaBed > 0.0) {
    lit = lerp(lit, 1.0, saturate(uDeep.y - worldPos.y) * seaBed);
  }
  /* Shadows fade out towards the edge of the area the map covers. */
  return lerp(lit, 1.0, smoothstep(0.86, 1.0, edge));
}

/* How much of the sun reaches a point in the air, as smoke takes it: one
 * read of the shadow map with nothing spread round it, 1 in the open and
 * past the map's edge, fading in towards that edge as sunReaching does. */
float sunAt(float3 worldPos) {
  float4 clip = mul(uShadowViewProj, float4(worldPos, 1.0));
  float edge = max(abs(clip.x), abs(clip.y));
  if (edge >= 1.0 || clip.z >= 1.0 || clip.z <= 0.0) {
    return 1.0;
  }
  float2 uv = float2(clip.x * 0.5 + 0.5, 0.5 - clip.y * 0.5);
  float nearest = uShadowMap.SampleLevel(uShadowSampler, uv, 0.0).r;
  float lit = (clip.z - 0.0006 <= nearest) ? 1.0 : 0.0;
  return lerp(lit, 1.0, smoothstep(0.86, 1.0, edge));
}

/* How remembered the ground under a point is, 0 in sight to 1 remembered,
 * from the lit map read there: one texel to a square, read between the
 * squares' middles. Painted ground reads the share of the ground round it
 * that is lit, eased as the ground builder eases it, so the change runs over
 * several squares; ground from a tile sheet reads its square's own. */
float rememberedAt(float4 lit) {
  float part = 1.0 - lit.g;
  if (uLit.y < 0.5) {
    /* Painted ground: a square out of sight is dimmed all the way whatever
     * is round it, so a strip one square wide behind a pillbox shows as
     * plainly as a whole field, and the eased share only carries the
     * dimming a little way out over the ground beside it. */
    float eased = 1.0 - lit.r;
    eased = eased * eased * (3.0 - 2.0 * eased);
    part = max(part, eased);
  }
  return saturate(part) * (1.0 - uRich.z);
}

/* The marks a host has put on squares (scene3dViewSetSquareMarks), read
 * from the lit map's blue as 255 less the SCENE3D_VIEW_SQUARE_* bits, so a
 * map with none reads 255 as the reveal writes it. Squares off the map read
 * as their nearest one on it. */
uint marksAt(int2 sq) {
  sq = clamp(sq, int2(0, 0), int2(255, 255));
  float blue = uLitMap.Load(int3(sq, 0)).b;
  return 255u - (uint)(blue * 255.0 + 0.5);
}

/* How near a point is to the edge of the marked squares of one kind, 1 on
 * the edge to 0 more than a band's width inside: a side of its square whose
 * neighbour lacks the mark, or the corner of one whose two neighbours there
 * have it and whose corner neighbour does not. f is the point within its
 * square, soft how far the band's edge is softened and width how wide the
 * band is, in squares. */
float markEdge(uint bit, uint w, uint e, uint n, uint s, uint nw, uint ne,
               uint sw, uint se, float2 f, float2 soft, float width) {
  float2 nearLow = 1.0 - smoothstep(width, width + soft, f);
  float2 nearHigh = 1.0 - smoothstep(width, width + soft, 1.0 - f);
  float edge = 0.0;
  if ((w & bit) == 0u) edge = max(edge, nearLow.x);
  if ((e & bit) == 0u) edge = max(edge, nearHigh.x);
  if ((n & bit) == 0u) edge = max(edge, nearLow.y);
  if ((s & bit) == 0u) edge = max(edge, nearHigh.y);
  if ((nw & bit) == 0u) edge = max(edge, nearLow.x * nearLow.y);
  if ((ne & bit) == 0u) edge = max(edge, nearHigh.x * nearLow.y);
  if ((sw & bit) == 0u) edge = max(edge, nearLow.x * nearHigh.y);
  if ((se & bit) == 0u) edge = max(edge, nearHigh.x * nearHigh.y);
  return edge;
}

/* How much of a mine's cross covers the point f within its square, or its
 * block of squares, the plain mine's sign (scene3dModelMine): two bars
 * corner to corner, each a bright one on a dark one. x is the bright bar's share, y the dark one's
 * outside it; soft how far their edges are softened. */
float2 mineCross(float2 f, float2 soft) {
  float2 p = f - 0.5;
  float along1 = abs(p.x + p.y) * 0.70711, off1 = abs(p.x - p.y) * 0.70711;
  float along2 = abs(p.x - p.y) * 0.70711, off2 = abs(p.x + p.y) * 0.70711;
  float blur = max(soft.x, soft.y);
  float bright = max(
      (1.0 - smoothstep(0.42 - blur, 0.42, along1)) *
          (1.0 - smoothstep(0.052 - blur, 0.052, off1)),
      (1.0 - smoothstep(0.42 - blur, 0.42, along2)) *
          (1.0 - smoothstep(0.052 - blur, 0.052, off2)));
  float dark = max(
      (1.0 - smoothstep(0.45 - blur, 0.45, along1)) *
          (1.0 - smoothstep(0.085 - blur, 0.085, off1)),
      (1.0 - smoothstep(0.45 - blur, 0.45, along2)) *
          (1.0 - smoothstep(0.085 - blur, 0.085, off2)));
  return float2(bright, max(dark - bright, 0.0));
}

/* A marked square's colour: a selected one tinted blue with a diagonal
 * hatch, ground waiting to be placed tinted amber, and each with a bright
 * band along the edge of its kind's squares; and a square of the ring the
 * game mines round the map's edge darkened, with a mine's cross on each
 * block of three squares by three where it is big enough on screen to
 * show, and the mines' yellow along the ring's inner edge, at least a
 * couple of pixels wide. at is the point a little way back along the
 * surface's normal, so a wall's face counts as its own square's; hatch is
 * how much of the hatch shows there, pixel how many squares across a pixel
 * is there. */
float3 markSquares(float3 rgb, float3 at, float2 across, float hatch,
                   float pixel) {
  int2 sq = int2(floor(at.xz));
  uint own = marksAt(sq);
  if (own == 0u) {
    return rgb;
  }
  float2 f = at.xz - floor(at.xz);
  float2 soft = across * 1.5 + 0.002;
  uint w = marksAt(sq + int2(-1, 0)), e = marksAt(sq + int2(1, 0));
  uint n = marksAt(sq + int2(0, -1)), s = marksAt(sq + int2(0, 1));
  uint nw = marksAt(sq + int2(-1, -1)), ne = marksAt(sq + int2(1, -1));
  uint sw = marksAt(sq + int2(-1, 1)), se = marksAt(sq + int2(1, 1));
  if ((own & 1u) != 0u) {
    float edge = markEdge(1u, w, e, n, s, nw, ne, sw, se, f, soft, 0.075);
    rgb = lerp(rgb, float3(0.30, 0.55, 1.00), 0.30 + 0.20 * hatch);
    rgb = lerp(rgb, float3(0.70, 0.88, 1.00), 0.85 * edge);
  }
  if ((own & 2u) != 0u) {
    float edge = markEdge(2u, w, e, n, s, nw, ne, sw, se, f, soft, 0.075);
    rgb = lerp(rgb, float3(1.00, 0.74, 0.25), 0.36);
    rgb = lerp(rgb, float3(1.00, 0.92, 0.25), 0.90 * edge);
  }
  if ((own & 4u) != 0u) {
    float edge = markEdge(4u, w, e, n, s, nw, ne, sw, se, f, soft,
                          clamp(pixel * 2.0, 0.075, 0.9));
    rgb = lerp(rgb, float3(SCENE3D_PAL_MINE_RING) / 255.0, 0.5);
    /* One cross to each block of three squares by three, so that it shows
     * from further off than a square's own would. */
    float2 block = at.xz / 3.0;
    float2 crossShare = mineCross(block - floor(block), soft / 3.0) *
                        (1.0 - smoothstep(0.15, 0.3, pixel));
    rgb = lerp(rgb, float3(SCENE3D_PAL_MINE_CROSS_EDGE) / 255.0, 0.8 * crossShare.y);
    rgb = lerp(rgb, float3(SCENE3D_PAL_MINE_CROSS) / 255.0, 0.9 * crossShare.x);
    rgb = lerp(rgb, float3(SCENE3D_PAL_MINE_CROSS) / 255.0, 0.85 * edge);
  }
  return rgb;
}

/* How much of its colour a tree thinned all the way loses. */
#define THIN_GREY 1.0
/* The trees that may stand between the eye and a tank: those within its
 * reach (uFadeAt[i].w) and CUT_MARGIN more of the line from its middle
 * towards the eye, as far as CUT_RISE above its middle, where no tree's top
 * reaches, and no further than CUT_LONGEST squares along it. scene3d_gpu.c
 * picks the draws to leave out of the solid picture by the same rule
 * (scene3dThinsTrees). */
#define CUT_MARGIN  0.25
#define CUT_RISE    3.0
#define CUT_LONGEST 8.0

/* A surface in front of a tank or a builder hides it only where it stands
 * higher than CUT_WALL_FOOT below its middle: the ground it stands on does
 * not. */
#define CUT_WALL_FOOT 0.05

/* How far point p is from the line that runs from a tank or a builder at
 * `at` towards the eye, as far as a tree could hide it from there. */
float cutAway(float3 p, float3 at) {
  float3 toEye = uCameraPos.xyz - at;
  float most = length(toEye);
  if (most < 1e-4) {
    return length(p - at);
  }
  float3 way = toEye / most;
  most = min(most, min(CUT_LONGEST, CUT_RISE / max(way.y, 0.05)));
  float along = clamp(dot(p - at, way), 0.0, most);
  return length(p - (at + way * along));
}

/* 1 where a tree's pixel at p may stand between the eye and a place
 * uFadeAt names, 0 elsewhere. */
float cutAt(float3 p) {
  int count = int(uFade.x + 0.5);
  for (int i = 0; i < count && i < 16; i++) {
    if (cutAway(p, uFadeAt[i].xyz) < uFadeAt[i].w + CUT_MARGIN) {
      return 1.0;
    }
  }
  return 0.0;
}

/* 1 where a pixel of a wall or the ground at p may stand between the eye
 * and a place uFadeAt names, high enough to hide it, 0 elsewhere. */
float wallAt(float3 p) {
  int count = int(uFade.x + 0.5);
  for (int i = 0; i < count && i < 16; i++) {
    if (p.y > uFadeAt[i].y - CUT_WALL_FOOT &&
        cutAway(p, uFadeAt[i].xyz) < uFadeAt[i].w + CUT_MARGIN) {
      return 1.0;
    }
  }
  return 0.0;
}

/* How thinned a tree is at a point on the ground's plane: 1 within the reach
 * of a place uFadeAt names, easing to exactly 0 over uFade.w beyond it. */
float thinnedAt(float2 p) {
  float most = 0.0;
  int count = int(uFade.x + 0.5);
  for (int i = 0; i < count && i < 16; i++) {
    float away = length(p - uFadeAt[i].xz);
    most = max(most, 1.0 - smoothstep(uFadeAt[i].w, uFadeAt[i].w + uFade.w,
                                       away));
  }
  return most;
}

/* The layer of uGround a surface of painted ground is drawn with, -1 for
 * none, and one over how many squares a copy covers. */
float groundLayerOf(uint surface) {
  return uGroundLayer[surface >> 2][surface & 3u];
}

float groundScaleOf(uint surface) {
  return uGroundScale[surface >> 2][surface & 3u];
}

/* One layer of uGround at coordinates uv, which change by across and down
 * from one pixel to the next: smaller copies far off, so that it does not
 * shimmer. */
float3 groundSample(float layer, float2 uv, float2 across, float2 down) {
  return uGround.SampleGrad(uGroundSampler, float3(uv, layer), across, down)
      .rgb;
}

/* A surface's image laid flat, as seen from above with north up, or turned
 * a quarter so that its left to right runs north to south. p is the point
 * in the world, dx and dy how it changes across a pixel. */
float3 groundLevel(float layer, float scale, float3 p, float3 dx, float3 dy,
                   bool turned) {
  float2 uv = turned ? float2(p.z, -p.x) : p.xz;
  float2 across = turned ? float2(dx.z, -dx.x) : dx.xz;
  float2 down = turned ? float2(dy.z, -dy.x) : dy.xz;
  return groundSample(layer, uv * scale, across * scale, down * scale);
}

/* A surface's image on a face that looks east or west (alongZ) or north or
 * south: left to right as seen from in front of the face, and down from its
 * top edge at height top. Two faces that meet at a corner of the squares
 * meet in the image as well. */
float3 groundUpright(float layer, float scale, float3 p, float3 dx, float3 dy,
                     float facing, bool alongZ, float top) {
  /* Seen from the south, east runs to the right; from the north, west; from
   * the east, north; from the west, south. */
  float side = alongZ ? (facing > 0.0 ? -1.0 : 1.0)
                      : (facing > 0.0 ? 1.0 : -1.0);
  float2 uv = float2(side * (alongZ ? p.z : p.x), top - p.y);
  float2 across = float2(side * (alongZ ? dx.z : dx.x), -dx.y);
  float2 down = float2(side * (alongZ ? dy.z : dy.x), -dy.y);
  return groundSample(layer, uv * scale, across * scale, down * scale);
}

/* One surface's image on a face that turns any way: laid flat on a level
 * face and upright on an upright one, and on a slant the three ways mixed
 * by how much the face looks along each, so that a cliff's faces, which
 * lean every way, show no line where one way gives over to the next. */
float3 groundOne(float layer, float scale, float3 p, float3 n, float3 dx,
                 float3 dy, bool turned, float top) {
  float3 w = n * n;
  w = w * w;
  w /= max(w.x + w.y + w.z, 1e-6);
  float3 sum = float3(0.0, 0.0, 0.0);
  float used = 0.0;
  if (w.y > 0.02) {
    sum += w.y * groundLevel(layer, scale, p, dx, dy, turned);
    used += w.y;
  }
  if (w.x > 0.02) {
    sum += w.x * groundUpright(layer, scale, p, dx, dy, n.x, true, top);
    used += w.x;
  }
  if (w.z > 0.02) {
    sum += w.z * groundUpright(layer, scale, p, dx, dy, n.z, false, top);
    used += w.z;
  }
  return sum / max(used, 1e-6);
}

/* Ground that blends between squares: the four squares whose middles are
 * round the point, each weighed by how near its middle is, and each square's
 * surface read from the triangle's slots (SCENE3D_GROUND_SLOT). A square
 * whose ground blends into nothing weighs nothing. rgb is the images, each
 * already multiplied by its share; a the share left to the built-in look. */
float4 groundBlend(float2 code, float3 p, float3 dx, float3 dy) {
  uint slots = (uint)(-code.x - 2.0 + 0.5) | ((uint)(code.y + 0.5) << 15);
  float2 g = p.xz - 0.5;
  float2 cell = floor(g);
  float2 f = g - cell;
  int2 at = int2(cell);
  float weight[4];
  float layer[4];
  uint surface[4];
  float total = 0.0;
  [unroll] for (int k = 0; k < 4; k++) {
    int2 sq = at + int2(k & 1, k >> 1);
    uint slot = (uint)((sq.x + 300) % 3) * 3u + (uint)((sq.y + 300) % 3);
    uint held = (slots >> (3u * slot)) & 7u;
    float2 near = float2((k & 1) != 0 ? f.x : 1.0 - f.x,
                         (k >> 1) != 0 ? f.y : 1.0 - f.y);
    weight[k] = held != 0u ? near.x * near.y : 0.0;
    surface[k] = held != 0u ? held - 1u : 0u;
    layer[k] = held != 0u ? groundLayerOf(held - 1u) : -1.0;
    total += weight[k];
  }
  if (total <= 0.0) {
    return float4(0.0, 0.0, 0.0, 1.0);
  }
  /* A layer that comes more than once is read once with their weights
   * together. */
  [unroll] for (int a = 1; a < 4; a++) {
    [unroll] for (int b = 0; b < a; b++) {
      if (layer[b] >= 0.0 && layer[b] == layer[a] && weight[b] > 0.0) {
        weight[b] += weight[a];
        weight[a] = 0.0;
      }
    }
  }
  float3 sum = float3(0.0, 0.0, 0.0);
  float builtIn = 0.0;
  [unroll] for (int m = 0; m < 4; m++) {
    if (weight[m] <= 0.0) {
      continue;
    }
    if (layer[m] < 0.0) {
      builtIn += weight[m];
    } else {
      sum += weight[m] * groundLevel(layer[m], groundScaleOf(surface[m]), p,
                                     dx, dy, false);
    }
  }
  return float4(sum / total, builtIn / total);
}

/* Ultra quality's light. A surface has a finish: how much of it is bare
 * metal, how rough it is, how much it shines at all and how much clear coat
 * lies over paint. Metal takes its shine's colour from its own; paint, stone
 * and cloth shine white and little, most at a low angle. Both are lit by the
 * sun, by the sky above and by the ground below, and reflect the sky's own
 * colours in the way the eye's line bounces off them. */
struct Finish {
  float metal; /* 0 paint, stone or cloth to 1 bare metal */
  float rough; /* 0 a mirror to 1 chalk */
  float shine; /* how much of its shine shows, 0..1 */
  float coat;  /* a sharp glint and a sheen at the edges, over paint, 0..1 */
};

Finish finishOf(float metal, float rough, float shine, float coat) {
  Finish f;
  f.metal = metal;
  f.rough = rough;
  f.shine = shine;
  f.coat = coat;
  return f;
}

float lumaOf(float3 c) {
  return dot(c, float3(0.30, 0.59, 0.11));
}


/* How strong a colour is, as HSV's saturation, 0..1. */
float strengthOf(float3 c) {
  float top = max(c.r, max(c.g, c.b));
  float low = min(c.r, min(c.g, c.b));
  return top > 1e-5 ? (top - low) / top : 0.0;
}

/* A colour's hue in degrees, 0..360, its strength and its brightness, as
 * HSV has them, and back. */
float3 hsvOf(float3 c) {
  float top = max(c.r, max(c.g, c.b));
  float low = min(c.r, min(c.g, c.b));
  float span = top - low;
  float hue = 0.0;
  if (span > 1e-5) {
    if (top == c.r) {
      hue = 60.0 * (c.g - c.b) / span;
    } else if (top == c.g) {
      hue = 60.0 * (c.b - c.r) / span + 120.0;
    } else {
      hue = 60.0 * (c.r - c.g) / span + 240.0;
    }
  }
  hue = hue < 0.0 ? hue + 360.0 : hue;
  return float3(hue, top > 1e-5 ? span / top : 0.0, top);
}

float3 rgbOf(float3 hsv) {
  float3 k = frac(hsv.x / 360.0 + float3(1.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0;
  return hsv.z * lerp(float3(1.0, 1.0, 1.0), saturate(abs(k) - 1.0), hsv.y);
}

/* A scenery colour held to the miniature look's palette (scene3d_palette.h): no
 * stronger than its ceiling, a green bluer than the palette's leaves and
 * grass drawn back towards them (SCENE3D_PAL_GREEN_*), and its brightness
 * (HSV's value) kept within the palette's band. */
float3 paletteHold(float3 c) {
  float3 hsv = hsvOf(c);
  if (hsv.z <= 1e-5) {
    return float3(1.0, 1.0, 1.0) * PALN(SCENE3D_PALN_VALUE_FLOOR);
  }
  if (hsv.x > PALN(SCENE3D_PALN_GREEN_TOP)) {
    float pulled = PALN(SCENE3D_PALN_GREEN_TOP) +
                   (hsv.x - PALN(SCENE3D_PALN_GREEN_TOP)) *
                       PALN(SCENE3D_PALN_GREEN_KEEP);
    hsv.x = lerp(pulled, hsv.x, smoothstep(150.0, 190.0, hsv.x));
  }
  hsv.y = min(hsv.y, PALN(SCENE3D_PALN_CEILING));
  hsv.z = clamp(hsv.z, PALN(SCENE3D_PALN_VALUE_FLOOR),
                PALN(SCENE3D_PALN_VALUE_TOP));
  return rgbOf(hsv);
}

/* The dust a thing picks up where it meets the ground, in the miniature look:
 * albedo goes over to the palette's dust by as much as `amount` at its foot,
 * fading out by `high` over it (over: the height over its foot, in squares),
 * a little patchy along it (at). A colour as strong as a team's keeps its
 * own. Below the foot, in the ground, there is none. */
float3 groundDust(float3 albedo, float3 own, float over, float amount,
                  float high, float2 at) {
  float spare = 1.0 - smoothstep(PALN(PALN_SPARE_LOW), PALN(PALN_SPARE_HIGH),
                                 strengthOf(own));
  float foot = (1.0 - smoothstep(0.0, high, over)) *
               smoothstep(-0.04, -0.005, over);
  float patchy = 0.70 + 0.60 * valueNoise(at * 9.0 + 3.7);
  float d = saturate(amount * foot * patchy * spare);
  return lerp(albedo, PAL(SCENE3D_PALI_DUST_COLOUR), d);
}

/* The miniature look's finish on a surface: matt. Nothing is smoother than the
 * palette's least roughness, little of it is bare metal, its shine is held
 * down and paint has no clear coat. Ground that is wet by `wet` (0..1)
 * keeps part of its own smoothness and shine, as water does. */
void ultraMatt(inout Finish f, float wet) {
  float keep = saturate(wet) * PALN(SCENE3D_PALN_FINISH_WET);
  f.rough = lerp(max(f.rough, PALN(SCENE3D_PALN_FINISH_ROUGH)), f.rough, keep);
  f.metal = min(f.metal, PALN(SCENE3D_PALN_FINISH_METAL));
  f.shine *= palMix1(PALN(SCENE3D_PALN_FINISH_SHINE), 1.0, keep);
  f.coat = 0.0;
}

/* The ground round a surface as a reflection shows it: a dull green-brown,
 * lit by the sun and the sky. */
float3 groundSeen() {
  return float3(0.30, 0.33, 0.22) *
         (uAmbient.rgb + uLightColour.rgb * saturate(-uLightDir.y));
}

/* The sky looking along dir, from the colours scene3d_sky.frag.hlsl draws
 * it with: the horizon's rising to the sky overhead, brighter towards the
 * north, with a warm glow round the sun. Below the horizon, the ground. */
float3 skyAlong(float3 dir) {
  float up = saturate(dir.y);
  float brighter = 1.0 + uCameraPos.w * -dir.z;
  float3 sky = lerp(uHorizon.rgb, uSky.rgb, 1.0 - pow(1.0 - up, 2.4)) *
               brighter;
  float towards = saturate(dot(dir, -uLightDir.xyz));
  sky += uLightColour.rgb * float3(1.0, 0.95, 0.84) *
         (0.35 * pow(towards, 12.0) + 0.9 * pow(towards, 180.0));
  return lerp(sky, groundSeen(), smoothstep(0.02, -0.10, dir.y));
}

/* A model's finish from its material and its colour, where the material
 * says no more than plain. Greys are bare metal, dark ones rougher than
 * light; colours are paint, glossy where they are bright, dull where they
 * are dark (cloth) or brown and tan (wood, leather, skin); white is paint. */
Finish modelFinish(float material, float3 c) {
  if (material > 7.5 && material < 8.5) {
    return finishOf(0.85, 0.55, 0.85, 0.0); /* track */
  }
  if (material > 10.5 && material < 11.5) {
    return finishOf(1.0, 0.30, 1.0, 0.0); /* gun */
  }
  if (material > 8.5 && material < 16.5) {
    return finishOf(0.0, 0.90, 0.20, 0.0); /* leaves, cloth, small things */
  }
  float top = max(c.r, max(c.g, c.b));
  float low = min(c.r, min(c.g, c.b));
  float chroma = top - low;
  /* Brown and tan: red the strongest, its hue 10 to 50 degrees. */
  float hue = 60.0 * (c.g - c.b) / max(chroma, 1e-4);
  float earth = (c.r >= top ? 1.0 : 0.0) * smoothstep(8.0, 16.0, hue) *
                (1.0 - smoothstep(46.0, 56.0, hue)) *
                smoothstep(0.03, 0.08, chroma);
  float grey = 1.0 - smoothstep(0.045, 0.065, chroma);
  float dark = 1.0 - smoothstep(0.42, 0.56, top);
  float metal = grey * (1.0 - smoothstep(0.70, 0.82, top)) *
                lerp(0.55, 1.0, dark);
  float dull = max(earth, (1.0 - smoothstep(0.30, 0.50, top)) * (1.0 - grey));
  /* Paint is a satin coat, not a polished one, so that a painted tank sits
   * with the ground round it. */
  float rough = lerp(lerp(0.50, 0.85, dull), lerp(0.42, 0.34, dark), metal);
  float shine = lerp(lerp(0.60, 0.25, dull), 1.0, metal);
  float coat = 0.45 * (1.0 - dull) * (1.0 - metal);
  return finishOf(metal, rough, shine, coat);
}

/* The ground's finish: stone, roads and roofs have a faint dull sheen,
 * grass and earth none. */
Finish groundFinish(float material, float3 normal) {
  bool level = normal.y > 0.5;
  if ((material > 16.5 && material < 17.5) ||
      (material > 0.5 && material < 1.5 && level)) {
    return finishOf(0.0, 0.62, 0.40, 0.0); /* paving, roads, roofs */
  }
  if (material > 3.5 && material < 4.5 && level) {
    return finishOf(0.0, 0.70, 0.40, 0.0); /* tops of walls */
  }
  if (material > 5.5 && material < 6.5) {
    return finishOf(0.0, 0.68, 0.35, 0.0); /* rock */
  }
  return finishOf(0.0, 0.95, 0.0, 0.0);
}

/* Fine wear on a model's metal and paint, laid by the point in the model's
 * own space so that it keeps to the model as it moves and turns: scuffs,
 * streaks brushed along the face, faint seams between panels, a chip of
 * paint off here and there and grime low down. Each fades to its average
 * where it would be finer than a pixel. Returns what multiplies the shine. */
float wear(float3 p, float3 across, float3 down, inout Finish f,
           inout float3 albedo) {
  float3 faceNormal = cross(across, down);
  float size = length(faceNormal);
  float3 n = size > 1e-14 ? abs(faceNormal / size) : float3(0.0, 1.0, 0.0);
  /* Across the face and along it: along runs up an upright face and from
   * front to back of a level one. */
  float2 uv = n.y >= max(n.x, n.z) ? p.xz
              : n.x >= n.z          ? p.zy
                                    : p.xy;
  float pixel = max(length(across), length(down));

  float brushed = lerp(0.5, valueNoise(float2(uv.x * 150.0, uv.y * 5.0)),
                       saturate(1.0 - pixel * 110.0));
  float fine = lerp(0.5, valueNoise(uv * 64.0 + 9.7),
                    saturate(1.0 - pixel * 45.0));
  float scuff = valueNoise(uv * 19.0 + 3.1) * 0.65 + fine * 0.35;
  /* Panels a quarter of a square across, their seams a hundredth wide. */
  float2 panel = uv * 4.0 + 0.5;
  float2 toSeam = abs(panel - floor(panel) - 0.5) * 2.0;
  float soft = pixel * 4.0 * 2.0 + 1e-4;
  float2 onSeam = smoothstep(1.0 - 0.04 - soft, 1.0 - 0.04 + soft, toSeam);
  float seam = max(onSeam.x, onSeam.y) * saturate(1.0 - pixel * 30.0) * 0.6;
  float chip = smoothstep(0.86, 0.90, valueNoise(uv * 30.0 + 17.3)) *
               saturate(1.0 - pixel * 45.0) * (1.0 - f.metal) * f.coat;
  float grime = saturate((1.0 - smoothstep(0.02, 0.20, p.y)) * 0.7 +
                         (valueNoise(uv * 7.0 + 5.3) - 0.62) * 1.3);

  /* Chipped paint shows the metal under it. */
  albedo = lerp(albedo, float3(0.30, 0.30, 0.32), chip);
  f.metal = lerp(f.metal, 1.0, chip);
  f.rough = lerp(f.rough, 0.40, chip);
  f.coat *= 1.0 - chip;
  f.rough = clamp(f.rough + (scuff - 0.5) * 0.20 +
                      (brushed - 0.5) * 0.16 * f.metal + grime * 0.30,
                  0.22, 1.0);
  albedo *= (1.0 - 0.20 * grime) * (1.0 - 0.08 * seam) *
            (1.0 + (brushed - 0.5) * 0.12 * f.metal);
  return (0.70 + 0.6 * scuff) * (1.0 - 0.55 * grime) * (1.0 - 0.6 * seam);
}

/* A model's normal at a point of a part a skin's normal map covers: the map
 * read at uv, its red along the way u grows across the face and its green
 * up the image, the way v shrinks, as glTF lays a normal map, and its blue
 * out along n. The ways u and v run are found from how the point and the
 * coordinates change across a pixel (p and uv, each across and down), so a
 * model needs nothing more in its vertices, and a part whose coordinates
 * are mirrored is bent the right way too. */
float3 mapNormal(float3 n, float3 pAcross, float3 pDown, float2 uv,
                 float2 uvAcross, float2 uvDown) {
  float3 m = uNormalMap.SampleGrad(uNormalSampler, uv, uvAcross, uvDown).rgb *
                 2.0 - 1.0;
  m.xy *= uMaps.z;
  float3 downSide = cross(pDown, n);
  float3 acrossSide = cross(n, pAcross);
  float3 alongU = downSide * uvAcross.x + acrossSide * uvDown.x;
  float3 alongV = downSide * uvAcross.y + acrossSide * uvDown.y;
  float most = max(dot(alongU, alongU), dot(alongV, alongV));
  if (!(most > 1e-30)) {
    return n;
  }
  /* The pixel's two sides turn one way or the other round the face's
   * normal as the picture's rows run down or up, and the ways u and v run
   * are found turned with them. */
  float scale = dot(cross(pAcross, pDown), n) < 0.0 ? -rsqrt(most)
                                                    : rsqrt(most);
  float3 bent = alongU * (scale * m.x) - alongV * (scale * m.y) + n * m.z;
  float size = length(bent);
  return size > 1e-6 ? bent / size : n;
}

/* A model's finish where a skin's finish map covers it: green how rough,
 * blue how much is bare metal. Everything shines, the roughest least; smooth
 * paint has a clear coat. */
Finish mapFinish(float2 uv, float2 uvAcross, float2 uvDown) {
  float4 f = uFinishMap.SampleGrad(uFinishSampler, uv, uvAcross, uvDown);
  float rough = clamp(f.g, 0.04, 1.0);
  float metal = saturate(f.b);
  float coat = (1.0 - metal) * (1.0 - smoothstep(0.18, 0.45, rough));
  return finishOf(metal, rough, 1.0, coat);
}

/* How much of the sun a face gets, from how squarely it faces the sun
 * (facing, 0 to 1). A skin's SunCurve (uLightColour.w, 0 for none) bends
 * it about level ground's own: a face turned towards the sun more than
 * level ground gets more, one turned away less, and level ground keeps
 * just what it had. */
float sunFacing(float facing) {
  if (uLightColour.w <= 0.0) {
    return facing;
  }
  float level = max(-uLightDir.y, 0.05);
  return level * pow(max(facing, 1e-5) / level, uLightColour.w);
}

/* How much light leaves a surface towards the eye. albedo is its colour,
 * n the normal it shines by and lightN the one it is lit by (ground leans
 * further), toEye unit, sun how much of the sun reaches it (1 in the open),
 * shineBy what multiplies its shine. */
float3 richLight(float3 albedo, float3 n, float3 lightN, float3 toEye,
                 float sun, Finish f, float shineBy) {
  float3 l = -uLightDir.xyz;
  float lit = sunFacing(saturate(dot(lightN, l)));
  float seen = saturate(dot(n, toEye));
  /* The sky's own colour at the brightness of the ambient light, and a warm
   * bounce from the ground under a surface turned down. A cast shadow takes
   * more of the sky's colour, and is a little lighter than plain
   * darkening. */
  float3 skyTint = lerp(float3(1.0, 1.0, 1.0),
                        uSky.rgb / max(lumaOf(uSky.rgb), 0.05), 0.15);
  float shadowed = (1.0 - sun) * saturate(lit * 4.0);
  skyTint = lerp(skyTint, skyTint * skyTint, shadowed * 0.6) *
            (1.0 + 0.08 * shadowed);
  float3 bounce = float3(1.08, 0.97, 0.76) * 0.74;
  float up = lightN.y * 0.5 + 0.5;
  /* The sky's light is the palette's cool soft fill. */
  float3 ambient = uAmbient.rgb *
                   (lerp(bounce, skyTint * PALN3(SCENE3D_PALN_LIGHT_FILL), up) +
                    0.05 * dot(lightN, float3(0.6, 0.0, -0.8)));
  /* The sun is the palette's warm key light, which the fill evens out; a
   * cast shadow keeps a little of it, so it is soft and not black. */
  float3 sunColour = uLightColour.rgb * PALN3(SCENE3D_PALN_LIGHT_KEY);
  sun = palMix1(PALN(SCENE3D_PALN_LIGHT_SHADOW), 1.0, sun);
  float3 colour = albedo * (ambient + sunColour * lit * sun) *
                  (1.0 - 0.72 * f.metal);
  if (f.shine <= 0.0) {
    return colour;
  }

  float3 f0 = lerp(float3(0.04, 0.04, 0.04), saturate(albedo * 1.1 + 0.08),
                   f.metal);
  float shine = f.shine * shineBy;
  /* The sun's highlight: normalised Blinn-Phong, as sharp as the surface is
   * smooth, with its share growing towards a low angle. */
  float3 halfway = normalize(l + toEye);
  float facingHalf = saturate(dot(n, halfway));
  float edgeHalf = pow(1.0 - saturate(dot(toEye, halfway)), 5.0);
  float a = max(f.rough * f.rough, 0.02);
  /* Never nothing: a power of 0 on a face turned from the light would be 0
   * to the power 0, which a GPU may make not a number. */
  float power = max(2.0 / (a * a) - 2.0, 1e-3);
  float3 fresnel = f0 + (1.0 - f0) * edgeHalf;
  float spot = (power + 8.0) / 25.13 * pow(max(facingHalf, 1e-4), power);
  /* Metal also has a broad sheen round the highlight, so faces turned
   * nearly towards it brighten too. */
  spot += 0.35 * f.metal * 20.0 / 25.13 * pow(facingHalf, 12.0);
  colour += sunColour * fresnel * (spot * lit * sun * shine);
  /* The sky bounced off it: sharp on a smooth surface, the sky's average
   * on a rough one, more of it at a low angle (Schlick, with the edge held
   * down on a rough surface). */
  float3 bounced = reflect(-toEye, n);
  float3 mirrored = skyAlong(bounced);
  /* Paler than the sky itself, or every metal face turns blue. */
  mirrored = lerp(lumaOf(mirrored).xxx, mirrored, 0.55);
  float3 average = lerp(groundSeen(), (uHorizon.rgb + uSky.rgb) * 0.5,
                        saturate(bounced.y * 0.5 + 0.5));
  average = lerp(lumaOf(average).xxx, average, 0.55);
  float3 env = lerp(mirrored, average, saturate(f.rough * 1.5));
  float edge = pow(1.0 - seen, 5.0);
  float3 envFresnel =
      f0 + (max((1.0 - f.rough) * lerp(0.5, 1.0, f.metal), f0) - f0) * edge;
  colour += env * envFresnel * shine;
  if (f.coat > 0.0) {
    /* Clear coat over paint: a sharp glint of the sun and the sky's sheen
     * along the edges. */
    float coatSpot = 1900.0 / 25.13 * pow(facingHalf, 1900.0);
    colour += sunColour * (0.04 + 0.96 * edgeHalf) *
              (coatSpot * lit * sun * f.coat * shineBy);
    colour += mirrored * ((0.02 + 0.16 * edge) * f.coat * shineBy);
  }
  return colour;
}

/* Ultra quality's water. The far sea in scene3d_sky.frag.hlsl is worked out
 * the same way (waterSlope, waterSkyAlong, the glint), so the two meet
 * without a line. */

/* Smooth noise as valueNoise, with how it changes along x and along y. */
float3 noiseSlope(float2 p) {
  float2 i = floor(p);
  float2 f = p - i;
  float2 u = f * f * (3.0 - 2.0 * f);
  float2 du = 6.0 * f * (1.0 - f);
  float a = hash21(i);
  float b = hash21(i + float2(1.0, 0.0));
  float c = hash21(i + float2(0.0, 1.0));
  float d = hash21(i + float2(1.0, 1.0));
  float k = a - b - c + d;
  return float3(a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y,
                du * float2(b - a + k * u.y, c - a + k * u.x));
}

/* One layer of the water's ripples: noise f lumps to a square, turned by
 * (turn.x, turn.y) and drifting by drift lumps a second, its slope weighed
 * by weight. A layer finer than a pixel fades out, and what it would have
 * added to the slope goes into lost. */
float2 waterLayer(float2 p, float f, float2 turn, float2 drift, float weight,
                  float time, float pixel, inout float lost) {
  float fade = 1.0 - smoothstep(0.10, 0.40, pixel * f);
  lost += weight * weight * (1.0 - fade);
  if (fade <= 0.0) {
    return float2(0.0, 0.0);
  }
  float2 q = float2(p.x * turn.x - p.y * turn.y, p.x * turn.y + p.y * turn.x);
  float2 g = noiseSlope(q * f + drift * time).yz;
  /* Back into the world's way round. */
  return float2(g.x * turn.x + g.y * turn.y, -g.x * turn.y + g.y * turn.x) *
         (weight * fade);
}

/* The slope of the water's surface east and south at p: a long swell and
 * shorter waves on open water (open 1) over ripples, finer ripples, and
 * close to, cat's paws, each drifting its own way. calm (0..1) evens it all
 * out. rough comes back as how much of the surface is too fine for a pixel,
 * 0..1, which spreads the sun's glint. */
float2 waterSlope(float2 p, float time, float open, float calm, float pixel,
                  out float rough) {
  float lost = 0.0;
  float2 s = float2(0.0, 0.0);
  s += waterLayer(p, 0.31, float2(0.80, 0.60), float2(0.12, 0.20),
                  0.075 * open, time, pixel, lost);
  s += waterLayer(p, 0.83, float2(-0.47, 0.88), float2(-0.28, 0.22),
                  0.070 * lerp(0.30, 1.0, open), time, pixel, lost);
  s += waterLayer(p, 2.1, float2(0.96, -0.28), float2(0.25, 0.22),
                  0.075 * lerp(0.55, 1.0, open), time, pixel, lost);
  s += waterLayer(p, 5.3, float2(-0.71, -0.70), float2(-0.42, 0.38),
                  0.070, time, pixel, lost);
  s += waterLayer(p, 12.7, float2(0.28, 0.96), float2(0.70, -0.62),
                  0.060, time, pixel, lost);
  rough = saturate(sqrt(lost) / 0.10);
  return s * calm;
}

/* Craters filling with water (scene3d_flood.h). floodSample and floodFill
 * are the vertex shader's, and blend and fill as scene3dFloodTimeAt and
 * scene3dFloodLocalAt of scene3d_flood.c do; the three files must stay the
 * same. */
#define FLOOD_POUR_REACH 0.15 /* SCENE3D_FLOOD_POUR_REACH */
#define FLOOD_WHITE_MOST 0.55 /* SCENE3D_FLOOD_WHITE_MOST */
#define FLOOD_FOAM_TIME  0.30 /* SCENE3D_FLOOD_FOAM_TIME */
#define FLOOD_NEW_AT     0.80 /* SCENE3D_FLOOD_NEW_AT */
#define FLOOD_CHOP_HOLD  0.3  /* SCENE3D_FLOOD_CHOP_HOLD */
#define FLOOD_CHOP_FADE  2.7  /* SCENE3D_FLOOD_CHOP_FADE */
#define FLOOD_FILL_DEPTH 0.20 /* SCENE3D_FLOOD_FILL_DEPTH */
#define FLOOD_POOL       0.25 /* SCENE3D_FLOOD_POOL */
#define FLOOD_RISE_RATE  2.4  /* SCENE3D_FLOOD_RISE_RATE */
#define FLOOD_RISE_DAMP  0.55 /* SCENE3D_FLOOD_RISE_DAMP */
#define FLOOD_SETTLE     3.2  /* SCENE3D_FLOOD_SETTLE */
#define FLOOD_REST_FADE  1.2  /* SCENE3D_FLOOD_REST_FADE */
#define FLOOD_WET_RIM    0.10 /* how far out on the bank the ground darkens */
#define FLOOD_RIVER_LEVEL (-0.10) /* SCENE3D_RIVER_LEVEL */
/* How far either way, in seconds, the front's edge and the edge where the
 * ground as it was gives way wander from place to place, so that neither
 * is a ruled line. */
#define FLOOD_RAGGED     0.10
#define FLOOD_NEW_RAGGED 0.35

float4 floodSample(float2 p) {
  float side = uFloodWindow.z;
  float2 u = (p - uFloodWindow.xy) * 2.0;
  if (any(u < 0.0) || any(u > side - 1.0)) {
    return float4(0.0, 0.0, 0.0, 0.0);
  }
  float2 i0 = min(floor(u), side - 2.0);
  float2 f = u - i0;
  int2 a = int2(i0);
  float4 nw = uFloodMap.Load(int3(a, 0));
  float4 ne = uFloodMap.Load(int3(a + int2(1, 0), 0));
  float4 sw = uFloodMap.Load(int3(a + int2(0, 1), 0));
  float4 se = uFloodMap.Load(int3(a + int2(1, 1), 0));
  return lerp(lerp(nw, ne, f.x), lerp(sw, se, f.x), f.y);
}

/* How long ago the water reached point p, wandering a little from place to
 * place by `ragged` seconds either way: below 0 for not yet, and far in the
 * past where no square filling is near. */
float floodAgeAt(float2 p, float ragged) {
  float4 m = floodSample(p);
  if (m.w < 0.49) {
    return 1000.0;
  }
  return uFloodInfo.z - m.x +
         ((valueNoise(p * 4.3 + 1.37) - 0.5) * 2.0 +
          (valueNoise(p * 13.0 - 0.71) - 0.5) * 0.5) * ragged;
}

float floodFill(float age) {
  if (age < 0.0) {
    return 0.0;
  }
  if (age >= FLOOD_SETTLE) {
    return 1.0;
  }
  float root = sqrt(1.0 - FLOOD_RISE_DAMP * FLOOD_RISE_DAMP);
  float wd = FLOOD_RISE_RATE * root;
  float rise = 1.0 - exp(-FLOOD_RISE_DAMP * FLOOD_RISE_RATE * age) *
                         (cos(wd * age) + FLOOD_RISE_DAMP / root * sin(wd * age));
  float fill = FLOOD_POOL + (1.0 - FLOOD_POOL) * rise;
  float rest = 1.0 - smoothstep(FLOOD_SETTLE - FLOOD_REST_FADE, FLOOD_SETTLE, age);
  return 1.0 + (fill - 1.0) * rest;
}

/* Where the line of sight through w (in the shadow map, the light's) meets
 * the level y: the same for every surface drawn on one pixel, so that the
 * ground as it was and the ground as it is now, and the water over them,
 * which lie at different heights, are judged at one and the same place and
 * at each pixel exactly one of the two grounds is drawn. */
float2 floodSeenAt(float3 w, float y) {
  float3 way = uFade.y > 1.5 ? uLightDir.xyz : w - uCameraPos.xyz;
  if (abs(way.y) < 1e-4) {
    return w.xz;
  }
  return w.xz + way.xz * ((y - w.y) / way.y);
}

/* The level the ground as it was is judged at: a little under the river's,
 * by the square filling nearest the point seen. */
#define FLOOD_JUDGE_DROP 0.15

/* Whether the ground as it was is drawn at the pixel through w: until a
 * ragged edge, following the water FLOOD_NEW_AT behind its front, reaches the
 * place it is judged at. The same for every surface drawn on one pixel,
 * whichever square's ground it is, so that the ground as it was and as it is
 * now never both show, nor neither. */
bool floodWasHere(float3 w) {
  float4 m = floodSample(w.xz);
  if (m.w < 0.49) {
    return false;
  }
  float2 p = floodSeenAt(w, m.y - FLOOD_JUDGE_DROP);
  return floodAgeAt(p, FLOOD_NEW_RAGGED) < FLOOD_NEW_AT;
}

/* The sky as water reflects it, looking along dir: the horizon's colour
 * rising to the sky overhead, paler low down, brighter to the north and
 * warm round the sun. A line bounced down off the side of a wave sees the
 * sky low down. */
/* How far towards the sky's brighter side dir looks, -1..1: due north,
 * or wherever the sky's layout is turned to (uMaps.w, SkyBearing). */
float skyNorthward(float3 dir) {
  return dir.x * sin(uMaps.w) - dir.z * cos(uMaps.w);
}

float3 waterSkyAlong(float3 dir, float3 horizon, float3 overhead,
                     float3 sunWay, float3 sunColour, float brightening) {
  float up = saturate(abs(dir.y));
  float brighter = 1.0 + brightening * skyNorthward(dir);
  float3 sky = lerp(horizon, overhead, 1.0 - pow(1.0 - up, 2.4));
  sky = lerp(sky, horizon * 1.06 + 0.015, 0.45 * exp(-up / 0.10));
  float towards = saturate(dot(dir, sunWay));
  return sky * brighter + sunColour * (0.30 * pow(towards, 12.0));
}

/* The sun's glint off the water: very sharp where the ripples are seen
 * whole, so it breaks into sparkles, and broader where they are finer than
 * a pixel, so a far path of glitter keeps its brightness. */
float waterGlint(float3 n, float3 toEye, float3 sunWay, float rough,
                 float2 p, float time) {
  float3 halfway = normalize(sunWay + toEye);
  float power = lerp(1600.0, 70.0, rough);
  float spot = (power + 8.0) / 25.13 * pow(saturate(dot(n, halfway)), power);
  float edge = pow(1.0 - saturate(dot(toEye, halfway)), 5.0);
  /* Where the ripples are too fine to draw, the broad glint is broken into
   * glitter by a noise of their size. */
  float s = valueNoise(p * 1.7 + float2(time * 0.33, time * 0.12));
  spot *= lerp(1.0, 0.2 + 2.2 * s * s * s, rough);
  return spot * (0.02 + 0.98 * edge) * step(0.0, sunWay.y + 0.05);
}

/* How much of the sky a water surface reflects (Schlick's, water's 2%). */
float waterFresnel(float3 n, float3 toEye) {
  return 0.02 + 0.98 * pow(1.0 - saturate(dot(n, toEye)), 5.0);
}

/* How much of a water vertex's colour is the deep sea's and not a
 * river's: the green's place between the red and the blue, which the
 * ground builder's river and deep sea colours set apart and remembered
 * ground's greying leaves alone. */
float seaShare(float3 c) {
  float ratio = (c.g - c.r) / max(c.b - c.r, 1e-3);
  return saturate((0.58 - ratio) / 0.21);
}

/* The water's own colour, seen into it: the palette's river, a muddy olive,
 * or its sea, a deeper grey-green, paler over the shallows, as much of each
 * as the colour its vertex gives says (seaShare). The vertex's colour
 * against the builder's own river and deep sea colours (kBuiltIn in
 * scene3d_ground.c), which a skin's water colours and remembered ground's
 * dimming move, moves it the same way. */
float3 waterTint(float3 c, float sea) {
  float3 builtIn = lerp(float3(SCENE3D_PAL_BASE_RIVER), float3(SCENE3D_PAL_BASE_DEEP_SEA),
                        sea) / 255.0;
  return clamp(c / builtIn, 0.0, 2.0);
}

float3 waterBody(float3 c, float deep) {
  float sea = seaShare(c);
  float3 shallow = palMix(PAL(SCENE3D_PALI_RIVER_SHALLOW), PAL(SCENE3D_PALI_SEA_SHALLOW), sea);
  float3 body = palMix(PAL(SCENE3D_PALI_RIVER), PAL(SCENE3D_PALI_SEA), sea);
  return lerp(shallow, body, deep) * waterTint(c, sea);
}

/* A layer of colour c covering cover of a pixel laid over one of colour
 * rgb covering a, as the blend would lay one draw over the other. */
float4 waterOver(float4 under, float3 c, float cover) {
  float a = cover + under.a * (1.0 - cover);
  float3 rgb = (c * cover + under.rgb * under.a * (1.0 - cover)) /
               max(a, 1e-4);
  return float4(rgb, a);
}

/* White water's look at ultra quality: lit by the sun and the sky through
 * the slope of the water it lies on, and where it is thin a pale aerated
 * aqua and not plain white. */
float3 foamLit(float3 white, float3 n, float sun, float cover) {
  float3 l = -uLightDir.xyz;
  float3 sunColour = uLightColour.rgb * float3(1.06, 1.0, 0.90);
  float3 sky = uAmbient.rgb * lerp(float3(1.0, 1.0, 1.0),
                                   uSky.rgb / max(lumaOf(uSky.rgb), 0.05),
                                   0.20);
  float3 lit = sky * 1.10 + sunColour * (0.25 + 0.85 * saturate(dot(n, l))) *
                                sun;
  float3 aerated = lerp(float3(0.80, 0.84, 0.80), float3(1.0, 1.0, 1.0),
                        saturate(cover * 1.4));
  return white * PAL(SCENE3D_PALI_FOAM) * aerated * lit;
}

/* The water's own colour over a shore's shallows, where the ground builder
 * says how far each point lies from land: waterBody's colour, deep as deep
 * says, with the bed showing through it as the water clears towards the
 * shore, pale sand in ripples with darker patches of weed and rock on it,
 * more of them further out. Every pattern comes from hashes of whole-numbered
 * cells. */
float3 waterShallows(float3 c, float2 p, float deep, float pixel) {
  float3 body = waterBody(c, deep);
  float clear = 1.0 - deep;
  clear *= clear;
  if (clear <= 0.002) {
    return body;
  }
  /* How bright the vertex's colour is against the builder's own river and
   * deep sea colours, which remembered ground's dimming lowers. */
  float bright = max(c.r, max(c.g, c.b)) / lerp(0.73, 0.49, seaShare(c));
  /* Sand in low ripples across the way the waves come in. */
  float2 q = float2(p.x * 0.80 + p.y * 0.60, p.y * 0.80 - p.x * 0.60);
  float bend = valueNoise(p * 0.9 + 13.0) * 2.0;
  float ripple = lerp(0.5, valueNoise(float2(q.x * 7.0 + bend, q.y * 1.4)),
                      saturate(1.0 - pixel * 10.0));
  float grain = valueNoise(p * 2.6 + 9.0);
  float3 sand = PAL(SCENE3D_PALI_SAND) * bright *
                (0.90 + 0.18 * ripple) * (0.94 + 0.12 * grain);
  /* Weed and rock in patches that grow and run together further out. */
  float lie = (bend * 0.5) * 0.65 + grain * 0.35;
  float weed = smoothstep(0.60, 0.70, lie + (1.0 - clear) * 0.16);
  float3 dark = PALS(SCENE3D_PALS_GRASS_SHADE_06) * bright * (0.85 + 0.3 * grain);
  float3 bed = lerp(sand, dark, weed * 0.85);
  /* Seen through the water: the bed in the water's own shallow colour,
   * more of the water's colour the deeper it is. */
  float sea = seaShare(c);
  float3 seenTint = palMix(PAL(SCENE3D_PALI_RIVER_SHALLOW), PAL(SCENE3D_PALI_SEA_SHALLOW), sea);
  seenTint *= 0.95 / max(seenTint.r, max(seenTint.g, seenTint.b));
  float3 seen = lerp(bed * seenTint, body, 0.15 + 0.55 * (1.0 - clear));
  return lerp(body, seen, saturate(clear * 1.1));
}

/* The miniature look's painted ground ("painted ground in the miniature
 * look" in scene3d_ground.c). A triangle of it carries in its texture
 * coordinates the kinds of ground of the nine squares round its own, three bits
 * each in the slots a skin's blend uses (groundBlend), and in the second
 * number, at ULTRA_OWN_STEP and above, what its own square is. Its colour is
 * its own square's base colour (ultraBaseOf) times whatever shade and tint lie
 * on it, which is what is kept of it. The kinds are mixed pixel by pixel, with
 * borders that wander and blend, and each is given its own look. Every
 * pattern comes from hashes of whole-numbered cells, so it is the same on
 * every GPU and holds still as the eye moves. */
#define ULTRA_OWN_STEP 4096.0
#define U_KIND_GRASS   1u
#define U_KIND_SWAMP   2u
#define U_KIND_RUBBLE  3u
#define U_KIND_CRATER  4u
#define U_KIND_FOREST  5u
#define U_KIND_WATER   6u
#define U_KIND_ROAD    7u
#define U_OWN_BASE     8u
#define U_OWN_DECK_X   9u
#define U_OWN_DECK_Z   10u
#define U_OWN_DECK     11u
#define U_OWN_KERB     12u
/* ROAD_EDGE in scene3d_ground.c: the verge each side of a road. */
#define U_ROAD_EDGE    0.18

/* The kind of ground of square sq, which must be within one square of the
 * triangle's own. */
uint ultraKindAt(uint slots, int2 sq) {
  uint slot = (uint)((sq.x + 300) % 3) * 3u + (uint)((sq.y + 300) % 3);
  return (slots >> (3u * slot)) & 7u;
}

/* The same, nothing for a square further from own than the code reaches. */
uint ultraKindNear(uint slots, int2 own, int2 sq) {
  int2 off = abs(sq - own);
  return max(off.x, off.y) > 1 ? 0u : ultraKindAt(slots, sq);
}

/* The colour the builder gives every vertex of a square whose own kind is
 * own (kBuiltIn in scene3d_ground.c, over 255): asphalt for a road's
 * asphalt and a bridge's deck, grass for a road's verge. */
float3 ultraBaseOf(uint own, bool asphalt) {
  if (asphalt || (own >= U_OWN_DECK_X && own <= U_OWN_DECK)) {
    return float3(SCENE3D_PAL_BASE_ROAD) / 255.0;
  }
  if (own == U_KIND_SWAMP) return float3(SCENE3D_PAL_BASE_SWAMP) / 255.0;
  if (own == U_KIND_RUBBLE) return float3(SCENE3D_PAL_BASE_RUBBLE) / 255.0;
  if (own == U_KIND_CRATER) return float3(SCENE3D_PAL_BASE_CRATER) / 255.0;
  if (own == U_KIND_FOREST) return float3(SCENE3D_PAL_BASE_FOREST_FLOOR) / 255.0;
  if (own == U_KIND_WATER) return float3(SCENE3D_PAL_BASE_SHORE) / 255.0;
  if (own == U_OWN_BASE) return float3(SCENE3D_PAL_BASE_BASE_PAD) / 255.0;
  if (own == U_OWN_KERB) return float3(SCENE3D_PAL_BASE_BRIDGE_EDGE) / 255.0;
  return float3(SCENE3D_PAL_BASE_GRASS) / 255.0;
}

/* Remembered ground's colour in the miniature look, part of the way remembered:
 * it loses most of its colour and turns a little cool, as in the plain
 * look, but in place of being darkened all over its brightness is
 * drawn towards a middle grey and lowered a little, so dark leaves and
 * forest floor stay readable and fine light and dark detail is flattened,
 * as something not seen now is remembered without its detail. A colour
 * that is black stays black; one nearly so is lifted at most threefold. */
float3 ultraForget(float3 rgb, float part) {
  const float3 greyOf = float3(0.30, 0.59, 0.11);
  float3 cool = uLitTint.rgb / max(dot(uLitTint.rgb, greyOf), 1e-3);
  float grey = dot(rgb, greyOf);
  float3 c = grey + (rgb - grey) * (1.0 - uLit.z * part);
  c *= lerp(float3(1.0, 1.0, 1.0), cool, part);
  float target = lerp(grey, (0.22 + (grey - 0.22) * 0.6) * 0.78, part);
  float now = dot(c, greyOf);
  return c * min(target / max(now, 1e-4), 3.0);
}

/* What the start of main() does to remembered ground, done to a colour that
 * the look below has worked out from the vertex's colour as it was built. */
float3 ultraRemembered(float3 rgb, float2 at) {
  if (uLit.x < 0.5) {
    return rgb;
  }
  float4 litHere = uLitMap.SampleLevel(uLitSampler, at / 256.0, 0.0);
  float part = rememberedAt(litHere);
  if (part > 0.0) {
    rgb = ultraForget(rgb, part);
  }
  float glow = uLit.w < 1.5 ? (1.0 - litHere.b) * uLit.w : 0.0;
  if (glow > 0.0) {
    rgb = lerp(rgb * (1.0 + glow), float3(1.0, 0.95, 0.82), glow * 0.12);
  }
  return rgb;
}

/* A look worked out in the builder's built-in colours, given the shade and
 * the remembering that lie on a vertex whose colour as built is raw and
 * whose square's base colour is base. Ground the builder dims as remembered
 * loses some of its colour and takes remembered ground's tint
 * (rememberedGrey in scene3d_ground.c, SCENE3D_REMEMBERED_* in
 * scene3d_ground.h); how far remembered it is is found again as the share
 * whose colour comes nearest raw's, and the shade as what is left over. */
float3 ultraAsBuilt(float3 look, float3 raw, float3 base, out float part) {
  const float3 greyOf = float3(0.30, 0.59, 0.11);
  const float3 tint = float3(150.0, 158.0, 176.0) / 255.0;
  float baseGrey = dot(base, greyOf);
  float3 rawWay = raw / max(dot(raw, greyOf), 1e-3);
  float best = 0.0;
  float bestMiss = 1e9;
  [unroll] for (int k = 0; k <= 8; k++) {
    float part = (float)k / 8.0;
    float3 m = (baseGrey + (base - baseGrey) * (1.0 - 0.72 * part)) *
               (1.0 + (tint - 1.0) * part);
    float3 miss = rawWay - m / max(dot(m, greyOf), 1e-3);
    float size = dot(miss, miss);
    if (size < bestMiss) {
      bestMiss = size;
      best = part;
    }
  }
  float3 built = (baseGrey + (base - baseGrey) * (1.0 - 0.72 * best)) *
                 (1.0 + (tint - 1.0) * best);
  float shade = min(dot(raw, greyOf) / max(dot(built, greyOf), 1e-3), 1.6);
  part = best;
  return (best > 0.0 ? ultraForget(look, best) : look) * shade;
}

/* Smooth noise `scale` lumps to a square, going over to its average, 0.5,
 * where the lumps would be finer than a pixel. */
float ultraLayer(float2 p, float scale, float seed, float pixel) {
  float show = saturate(1.0 - pixel * scale * 1.4);
  if (show <= 0.0) {
    return 0.5;
  }
  return lerp(0.5, valueNoise(p * scale + seed), show);
}

/* Small round dots, at most one in each cell of a grid `cells` to a square,
 * in a share of the cells, each at its own place in its cell: how much of a
 * dot covers p, 0..1, gone where a dot would be finer than a pixel. pick is
 * the dot's own hash, for its shade. */
float ultraDots(float2 p, float cells, float share, float radius, float seed,
                float pixel, out float pick) {
  float2 g = p * cells + seed;
  float2 cell = floor(g);
  pick = hash21(cell + 37.0);
  float show = saturate(1.0 - pixel * cells * 2.5);
  if (show <= 0.0 || hash21(cell + 71.0) > share) {
    return 0.0;
  }
  float2 at = float2(hash21(cell), hash21(cell + 17.0)) * 0.6 + 0.2;
  float soft = pixel * cells * 1.2 + 0.02;
  float blob = 1.0 - smoothstep(radius - soft, radius + soft,
                                length(g - cell - at));
  return blob * show;
}

/* A slow change over several squares, 0..1 and about 0.5 on average: two
 * layers of smooth noise on axes turned off the map's, so that a wide field
 * of one kind of ground changes across it and its squares never show as a
 * repeat. */
float ultraBroad(float2 p, float seed) {
  float2 r = float2(p.x * 0.80 + p.y * 0.60, p.y * 0.80 - p.x * 0.60);
  return valueNoise(r * 0.19 + seed) * 0.6 +
         valueNoise(p * 0.47 + seed * 1.37) * 0.4;
}

/* Lumpy blobs, each of its own size and squashed its own way with a ragged
 * edge, at most one in each cell of a grid `cells` to a square, in a share of
 * the cells: how much of one covers p, 0..1, gone where a blob would be finer
 * than a pixel. radius is a typical blob's, in cells, at most 0.17. pick is
 * the blob's own hash, for its shade. */
float ultraBlobs(float2 p, float cells, float share, float radius, float seed,
                 float pixel, out float pick) {
  float2 g = p * cells + seed;
  float2 cell = floor(g);
  pick = hash21(cell + 37.0);
  float show = saturate(1.0 - pixel * cells * 2.0);
  if (show <= 0.0 || hash21(cell + 71.0) > share) {
    return 0.0;
  }
  float2 at = float2(hash21(cell), hash21(cell + 17.0)) * 0.5 + 0.25;
  float size = radius * (0.55 + 0.9 * hash21(cell + 29.0));
  float2 d = g - cell - at;
  d *= float2(0.75 + 0.5 * hash21(cell + 53.0), 0.75 + 0.5 * hash21(cell + 59.0));
  float2 turned = float2(g.x * 0.80 - g.y * 0.60, g.x * 0.60 + g.y * 0.80);
  float ragged = (valueNoise(turned * 2.3 + seed) - 0.5) * size * 0.85;
  float soft = pixel * cells * 1.2 + 0.03;
  return (1.0 - smoothstep(size - soft, size + soft, length(d) + ragged)) * show;
}

/* Flock, as a modeller scatters it over a board: patches of colour a and
 * colour b, close to each other, some several squares across and some within
 * a square, and a speckle with colour c in it. a and b are always palette
 * colours, mixed with palMix. */
float3 ultraFlock(float2 p, float pixel, float3 a, float3 b, float3 c,
                  float seed) {
  float broad = ultraBroad(p, seed);
  float mid = valueNoise(p * 1.7 + seed + 3.1) * 0.6 +
              ultraLayer(p, 4.3, seed + 7.0, pixel) * 0.4;
  float3 col = palMix(a, b, smoothstep(0.30, 0.70, broad * 0.55 + mid * 0.45));
  float2 turned = float2(p.x * 0.80 - p.y * 0.60, p.x * 0.60 + p.y * 0.80);
  float speck = ultraLayer(turned, 31.0, seed + 11.0, pixel);
  col = lerp(col, c, smoothstep(0.62, 0.80, speck) * 0.55);
  return col * (0.92 + 0.16 * ultraLayer(turned, 67.0, seed + 5.0, pixel));
}

/* How plainly the bed of open water shows through it past the shallows
 * waterShallows draws, and how much shallower it looks there: on the sea,
 * broad banks of sand, plain near land and fading out as the water deepens
 * away from it (fromLand, in squares, up to 4), with here and there a bank
 * of its own further out, which needs nothing from the builder. lift is how
 * much nearer the surface the bed comes (0..1); the share it shows comes
 * back. Every pattern comes from hashes of whole-numbered cells. */
float waterBedShows(float2 p, float fromLand, float sea, out float lift) {
  float bank = smoothstep(0.56, 0.74, valueNoise(p * 0.085 + 41.0) * 0.7 +
                                          valueNoise(p * 0.31 + 7.0) * 0.3);
  float show = lerp(0.90, 0.22, smoothstep(0.6, 4.0, fromLand));
  show = max(show, bank * 0.85 * smoothstep(1.5, 4.0, fromLand));
  float sand = smoothstep(0.40, 0.72, valueNoise(p * 0.42 + 17.0) * 0.6 +
                                         valueNoise(p * 1.25 + 5.0) * 0.4);
  sand = max(sand, bank * smoothstep(1.5, 4.0, fromLand));
  lift = sand * show * lerp(0.35, 0.70, sea);
  return show;
}

/* What the bed under open water does to the colour the water shows, where
 * it shows as much as waterBedShows says: on the sea, darker patches of weed
 * and reef with ragged edges and channels winding between the banks; on a
 * river, pale bars of gravel and darker pools. sea is how much of the water
 * is the sea's. */
float3 waterBed(float2 p, float show, float sea, float pixel) {
  float reef = smoothstep(0.58, 0.68, valueNoise(p * 0.78 + 31.0) * 0.6 +
                                          valueNoise(p * 2.6 + 9.0) * 0.28 +
                                          ultraLayer(p, 7.0, 3.0, pixel) * 0.12);
  float wind = abs(valueNoise(p * 0.33 + 3.0) - 0.5);
  float channel = 1.0 - smoothstep(0.03, 0.08 + pixel * 0.3, wind);
  float3 seaBed = lerp(float3(1.0, 1.0, 1.0), float3(0.62, 0.66, 0.60), reef * 0.9);
  seaBed = lerp(seaBed, float3(0.82, 0.86, 0.86), channel * (1.0 - reef) * 0.6);
  float bar = smoothstep(0.60, 0.72, valueNoise(p * 1.6 + 11.0) * 0.7 +
                                         valueNoise(p * 5.0 + 2.0) * 0.3);
  float pool = smoothstep(0.62, 0.76, valueNoise(p * 1.1 + 51.0));
  float pick;
  float pebble = ultraDots(p, 24.0, 0.6, 0.32, 13.0, pixel, pick);
  float3 riverBed = lerp(float3(1.0, 1.0, 1.0),
                         float3(1.22, 1.16, 1.0) * lerp(1.0, 0.85 + 0.3 * pick, pebble),
                         bar);
  riverBed = lerp(riverBed, float3(0.70, 0.72, 0.70), pool * (1.0 - bar));
  float3 bed = lerp(riverBed, seaBed, sea);
  return lerp(float3(1.0, 1.0, 1.0), bed, saturate(show));
}

/* How far a point in a square, f (0..1 each way), is from a rectangle
 * from lo to hi, 0 inside it. */
float ultraBoxGap(float2 f, float2 lo, float2 hi) {
  return length(max(max(lo - f, f - hi), 0.0));
}

/* How dry the grass is at a point, 0 lush to 1 straw, changing over many
 * squares: ultraDryness in scene3d_ground.c, which colours tufts by it. */
float ultraDryness(float2 p) {
  float d = valueNoise(p * 0.11 + 3.7) * 0.6 + valueNoise(p * 0.29 + 11.3) * 0.4;
  return smoothstep(0.25, 0.75, d);
}

/* A short stroke tapering to its tip in a share of the cells of a grid
 * cells.x along and cells.y across q to a square, each set at its own place
 * in its cell and leaning its own way: how much of one covers q, 0..1, gone
 * where it would be finer than a pixel. pick is the stroke's own hash. */
float ultraStroke(float2 q, float2 cells, float share, float seed, float pixel,
                  out float pick) {
  float2 g = q * cells + seed;
  float2 cell = floor(g);
  pick = hash21(cell + 37.0);
  float show = saturate(1.0 - pixel * cells.y * 1.8);
  if (show <= 0.0 || hash21(cell + 71.0) > share) {
    return 0.0;
  }
  float2 f = g - cell;
  float2 at = float2(hash21(cell), hash21(cell + 17.0)) * float2(0.3, 0.5) +
              float2(0.1, 0.25);
  float lean = (hash21(cell + 53.0) - 0.5) * 1.4;
  float along = (f.x - at.x) / 0.8;
  float off = abs(f.y - at.y - along * lean);
  float width = 0.24 * (1.0 - 0.75 * saturate(along));
  float soft = pixel * cells.y * 1.2 + 0.10;
  return (1.0 - smoothstep(width - soft, width + soft, off)) *
         smoothstep(-0.05, 0.20, along) * (1.0 - smoothstep(0.70, 1.0, along)) * show;
}

/* How far a point of the ground at p is from the eye, taking the ground to
 * lie level at nothing. */
float ultraAway(float2 p) {
  return length(float3(p.x, 0.0, p.y) - uCameraPos.xyz);
}

/* Grass seen close to: blades in streaks of lighter and darker leaning the
 * way the wind blows (west and a little north, as scene3d.vert.hlsl sways
 * the tufts), clumps with small shadows between them, now and then a dry
 * stalk lying across it, and patches of darker clover. It all fades to the
 * grass's look from further off between four and nine squares from the eye,
 * and where a pixel grows too large for it, and costs nothing past that. */
float3 ultraGrassNear(float2 p, float pixel, float3 c) {
  float close = (1.0 - smoothstep(4.0, 9.0, ultraAway(p))) *
                saturate(1.0 - pixel * 70.0);
  if (close <= 0.0) {
    return c;
  }
  /* Along the wind and across it. */
  float2 q = float2(dot(p, float2(-0.95, -0.32)), dot(p, float2(0.32, -0.95)));
  /* Blades, each a short tapering stroke leaning its own way off the
   * wind's, paler where it catches the light and darker where it is in the
   * shade of the next: a coarser layer and, closer, a finer one. */
  float pick;
  float blade = ultraStroke(q, float2(12.0, 48.0), 0.85, 0.0, pixel, pick);
  float shade = blade * (pick > 0.45 ? 0.26 * pick : -0.26 * (1.0 - pick));
  float fine = saturate(1.0 - pixel * 180.0);
  if (fine > 0.0) {
    /* Turned a little from the coarser, so they do not all lie one way. */
    float2 turned = float2(q.x * 0.94 + q.y * 0.34, q.y * 0.94 - q.x * 0.34);
    float finer = ultraStroke(turned, float2(22.0, 95.0), 0.8, 5.5, pixel, pick);
    shade += finer * fine * (pick > 0.5 ? 0.20 * pick : -0.22 * (1.0 - pick));
  }
  /* Clumps, shadowed in the small gaps between them and catching the light
   * on top. */
  float clump = valueNoise(p * 11.0 + 5.7) * 0.6 + valueNoise(p * 26.0 + 1.3) * 0.4;
  float gap = 1.0 - smoothstep(0.18, 0.38, clump);
  float crown = smoothstep(0.62, 0.82, clump);
  float3 g = c * (1.0 + shade) * (1.0 - 0.26 * gap) * (1.0 + 0.08 * crown);
  /* Lit blade tips are yellower, the shade between them bluer. */
  g *= lerp(float3(0.95, 0.99, 1.05), float3(1.05, 1.03, 0.91),
            saturate(shade * 2.0 + 0.5 + 0.3 * crown - 0.3 * gap));
  /* Patches of clover: darker, bluer leaves in small rounds. */
  float clover = smoothstep(0.64, 0.74, valueNoise(p * 1.9 + 71.0) * 0.7 +
                                            valueNoise(p * 6.0 + 3.0) * 0.3);
  if (clover > 0.0) {
    float leaf = ultraDots(p, 36.0, 0.85, 0.36, 19.0, pixel, pick);
    float3 dark = c * float3(0.62, 0.84, 0.80);
    dark *= lerp(0.92, 1.0 + 0.25 * pick, leaf);
    g = lerp(g, dark, clover * 0.85);
  }
  /* A dry stalk lying with the wind, in one cell in fifty of a grid long
   * along it. */
  float stalkShow = saturate(1.0 - pixel * 90.0);
  if (stalkShow > 0.0) {
    float2 sg = float2(q.x * 5.0, q.y * 28.0) + 0.5;
    float2 cell = floor(sg);
    if (hash21(cell + 91.0) < 0.02) {
      float2 f = sg - cell;
      float mid = 0.25 + 0.5 * hash21(cell + 13.0);
      float lean = (hash21(cell + 29.0) - 0.5) * 0.8;
      float across = abs(f.y - mid - (f.x - 0.5) * lean);
      float stalk = (1.0 - smoothstep(0.06, 0.06 + pixel * 28.0 * 1.5, across)) *
                    smoothstep(0.05, 0.15, f.x) * (1.0 - smoothstep(0.75, 0.95, f.x));
      g = lerp(g, PAL(SCENE3D_PALI_GRASS_DRY) * (0.85 + 0.3 * hash21(cell + 7.0)),
               stalk * 0.8 * stalkShow);
    }
  }
  return lerp(c, g, close);
}

/* Grass: lush to dry over many squares, worn patches of earth, a mottle
 * within a few squares and a grain within one, and close to, single darker
 * and paler blades. */
float3 ultraGrass(float2 p, float pixel) {
  float dry = ultraDryness(p);
  float3 c = lerp(palMix(PAL(SCENE3D_PALI_GRASS), PAL(SCENE3D_PALI_GRASS_LIGHT),
                       saturate(dry * 2.0)),
                  PAL(SCENE3D_PALI_GRASS_DRY), saturate(dry * 2.0 - 1.0));
  float m = valueNoise(p * 1.3 + 2.1) * 0.55 + ultraLayer(p, 3.7, 7.7, pixel) * 0.45;
  c *= 0.82 + 0.34 * m;
  /* Patches a few squares across, a little darker and bluer or paler and
   * yellower. */
  float patchy = valueNoise(p * 0.55 + 41.3);
  c *= lerp(float3(0.86, 0.92, 0.95), float3(1.10, 1.05, 0.92), patchy);
  c.r *= 0.92 + 0.16 * ultraLayer(p, 2.3, 13.1, pixel);
  /* Flock: a speckle of the paler and the drier grass through it, and the
   * field a little lighter or darker over several squares. */
  float2 turned = float2(p.x * 0.80 - p.y * 0.60, p.x * 0.60 + p.y * 0.80);
  float speck = ultraLayer(turned, 29.0, 6.3, pixel);
  c = lerp(c, PAL(SCENE3D_PALI_GRASS_DRY) * (0.85 + 0.3 * m),
           smoothstep(0.64, 0.82, speck) * 0.35);
  c *= 0.90 + 0.20 * ultraBroad(p, 3.3);
  /* Clumps of tufts a little apart from the grass round them, darker or
   * yellower, more where the grass is lush, none on bare earth. */
  float pick;
  float tuft = ultraBlobs(p, 5.0, 0.45, 0.15, 21.0, pixel, pick);
  float3 tuftCol = pick > 0.55 ? PAL(SCENE3D_PALI_GRASS_DRY) * (0.9 + 0.2 * pick)
                               : PAL(SCENE3D_PALI_GRASS_SHADE) * (0.9 + 0.3 * pick);
  float worn = smoothstep(0.58, 0.80, valueNoise(p * 0.43 + 19.1) * 0.7 +
                                          ultraLayer(p, 1.9, 5.3, pixel) * 0.3);
  c = lerp(c, tuftCol, tuft * 0.40 * (1.0 - worn));
  /* Bare earth in patches, with its own clods and stones. */
  float3 earth = ultraFlock(p, pixel, PAL(SCENE3D_PALI_SOIL), PALS(SCENE3D_PALS_DUST_085),
                            PAL(SCENE3D_PALI_SOIL_DARK), 19.0);
  float stone = ultraBlobs(p, 11.0, 0.40, 0.14, 33.0, pixel, pick);
  earth = lerp(earth, palMix(PAL(SCENE3D_PALI_STONE), PAL(SCENE3D_PALI_STONE_LIGHT), pick),
               stone * 0.85);
  c = lerp(c, earth * (0.88 + 0.24 * m), smoothstep(0.15, 0.85, worn) * 0.85);
  float grain = ultraLayer(p, 9.0, 1.7, pixel) * 0.5 +
                ultraLayer(p, 23.0, 4.1, pixel) * 0.5;
  c *= 0.84 + 0.32 * grain;
  float blade = ultraDots(p, 48.0, 0.5, 0.18, 0.0, pixel, pick);
  c *= lerp(1.0, pick > 0.5 ? 1.10 : 0.86, blade);
  return ultraGrassNear(p, pixel, c);
}

/* How much higher up a sea's beach the sand is wet at p as each wave runs
 * up it and drains away, in step with the wash the water draws there. */
float ultraWashed(float2 p) {
  float waveStart = valueNoise(p * 0.35) * 1.7 + valueNoise(p * 0.9 + 4.1) * 0.3;
  float cycle = frac(uShadow.z * 0.16 + waveStart);
  return 0.028 * smoothstep(0.25, 0.55, cycle) * (1.0 - smoothstep(0.55, 1.0, cycle));
}

/* Where a shore at p is in its slow wave, 0..1: nothing for a while, a
 * rise as the wave runs in and a slower fall as it drains, each place along
 * the shore at its own point in it, in step with the wash ultra quality's
 * water draws there (the same start and the same clock). */
float shoreBreath(float2 p) {
  float waveStart = valueNoise(p * 0.35) * 1.7 + valueNoise(p * 0.9 + 4.1) * 0.3;
  float cycle = frac(uShadow.z * 0.16 + waveStart);
  return smoothstep(0.25, 0.55, cycle) * (1.0 - smoothstep(0.55, 1.0, cycle));
}

/* The wet band on the ground just above a shore, 0..1, where the builder
 * says how far the point stands over the water beside it (said: tag.y, as
 * shoreAbove in scene3d_ground.c makes it): a narrow strip from the
 * waterline up, a little wider by the sea, whose top wanders along the
 * shore and climbs and falls with shoreBreath. It stays under level ground,
 * a tenth over the water, so the flat beside a river is never wet. */
float shoreBandWet(float2 p, float said) {
  float seaSide = saturate((said - 3.0) * 0.5);
  float above = said - 1.5 - 4.0 * seaSide;
  float top = lerp(0.038, 0.046, seaSide);
  if (above > top + 0.045 || above < -0.06) {
    return 0.0;
  }
  float topLine = top + (valueNoise(p * 3.3) - 0.5) * 0.018 +
                  lerp(0.012, 0.018, seaSide) * shoreBreath(p);
  return (1.0 - smoothstep(topLine - 0.014, topLine + 0.005, above)) *
         smoothstep(-0.05, -0.01, above);
}

/* A sea's beach seen close to: low ripple marks in the sand, shells and
 * pebbles scattered over it, and along the line the highest waves reach
 * (sandTop, against the height over the water, above), dark weed and pale
 * sticks of driftwood. Fades out from four to nine squares from the eye. */
float3 ultraBeachNear(float3 sand, float2 p, float above, float sandTop,
                      float pixel) {
  float close = (1.0 - smoothstep(4.0, 9.0, ultraAway(p))) *
                saturate(1.0 - pixel * 45.0);
  if (close <= 0.0) {
    return sand;
  }
  float2 q = float2(p.x * 0.80 + p.y * 0.60, p.y * 0.80 - p.x * 0.60);
  float bend = valueNoise(p * 1.3 + 5.0) * 1.6;
  float ripple = valueNoise(float2(q.x * 1.8, q.y * 18.0 + bend));
  float3 c = sand * (0.92 + 0.16 * ripple);
  float pick;
  float shell = ultraDots(p, 52.0, 0.22, 0.30, 23.0, pixel, pick);
  c = lerp(c, pick < 0.5 ? PAL(SCENE3D_PALI_FLOWER_PALE) : PALS(SCENE3D_PALS_STONE_075) * (1.0 + pick * 0.4),
           shell * 0.8);
  float strand = exp(-abs(above - sandTop + 0.01) / 0.02);
  float weed = ultraDots(p, 16.0, 0.55, 0.42, 27.0, pixel, pick) *
               smoothstep(0.3, 0.6, valueNoise(p * 5.0 + 3.0));
  c = lerp(c, PALS(SCENE3D_PALS_GRASS_SHADE_06) * (0.8 + 0.4 * pick), weed * strand * 0.85);
  float2 r = float2(p.x * 0.38 - p.y * 0.92, p.x * 0.92 + p.y * 0.38);
  float wood = ultraStroke(r, float2(4.0, 26.0), 0.3, 9.0, pixel, pick);
  c = lerp(c, PAL(SCENE3D_PALI_WOOD_PALE) * (0.85 + 0.3 * pick), wood * strand * 0.9);
  return lerp(sand, c, close);
}

/* Whether a pixel of a small thing on the ground in the miniature look is
 * drawn: one the builder puts only round the eye (ultraNearOnly in
 * scene3d_ground.c) carries in its second texture coordinate how near the
 * eye it must be, made negative and less one, and is left out further off. */
bool ultraTuftKept(float said, float away) {
  return said > -1.5 || away < -said - 1.0;
}

/* Forest floor: dark earth and leaf litter in patches, drifts of moss some
 * squares across, fallen leaves lying in lumps of their own sizes, twigs,
 * roots, a pale stone here and there, and towards its edge (edge 1) clumps
 * of undergrowth. */
float3 ultraForest(float2 p, float pixel, float edge) {
  float m = valueNoise(p * 1.1 + 41.0) * 0.6 + ultraLayer(p, 3.1, 17.0, pixel) * 0.4;
  float3 c = ultraFlock(p, pixel, PAL(SCENE3D_PALI_SOIL_DARK),
                        PALS(SCENE3D_PALS_LITTER_080),
                        PALS(SCENE3D_PALS_LEAF_AUTUMN_085), 41.0);
  float mossy = smoothstep(0.42, 0.68, ultraBroad(p, 7.0) * 0.55 + m * 0.45);
  float3 moss = ultraFlock(p, pixel, PAL(SCENE3D_PALI_GRASS_SHADE),
                           PALS(SCENE3D_PALS_MOSS_085),
                           PAL(SCENE3D_PALI_LEAF_DARK), 13.0);
  c = lerp(c, moss, mossy * 0.85);
  float pick;
  float leaf = ultraBlobs(p, 8.0, 0.55, 0.16, 3.0, pixel, pick);
  c = lerp(c, palMix(PAL(SCENE3D_PALI_LITTER), PALS(SCENE3D_PALS_LEAF_AUTUMN_085), pick) *
                  (0.85 + 0.3 * pick),
           leaf * 0.75 * (1.0 - 0.6 * mossy));
  float fallen = ultraBlobs(p, 19.0, 0.40, 0.15, 9.0, pixel, pick);
  c = lerp(c, palMix(PALS(SCENE3D_PALS_LEAF_RUST_080), PALS(SCENE3D_PALS_LITTER_110), pick),
           fallen * 0.6 * (1.0 - 0.5 * mossy));
  /* Twigs, lying every way. */
  float2 r = float2(p.x * 0.60 - p.y * 0.80, p.x * 0.80 + p.y * 0.60);
  float twig = ultraStroke(r, float2(3.0, 15.0), 0.30, 5.0, pixel, pick);
  c = lerp(c, PAL(SCENE3D_PALI_WOOD) * (0.55 + 0.3 * pick), twig * 0.85);
  float stone = ultraBlobs(p, 4.0, 0.16, 0.12, 61.0, pixel, pick);
  c = lerp(c, palMix(PAL(SCENE3D_PALI_STONE), PAL(SCENE3D_PALI_STONE_LIGHT), pick) * 0.85,
           stone * 0.9);
  float rootShow = saturate(1.0 - pixel * 22.0);
  if (rootShow > 0.0) {
    float r = abs(valueNoise(p * 2.6 + 61.0) - 0.5);
    float root = (1.0 - smoothstep(0.012, 0.032, r)) *
                 smoothstep(0.45, 0.65, valueNoise(p * 0.8 + 3.0));
    c = lerp(c, PALS(SCENE3D_PALS_SOIL_DARK_06), root * 0.75 * rootShow);
  }
  float clumps = smoothstep(0.30, 0.58, valueNoise(p * 3.4 + 29.0) * 0.7 +
                                            ultraLayer(p, 8.0, 2.0, pixel) * 0.3);
  float3 under = PALS(SCENE3D_PALS_GRASS_SHADE_115) *
                 (0.75 + 0.5 * ultraLayer(p, 11.0, 5.0, pixel));
  c = lerp(c, under, saturate(edge * 1.3) * clumps);
  return c * (0.88 + 0.24 * ultraLayer(p, 15.0, 8.0, pixel));
}

/* Swamp: mud with green scum, tussocks of reed, and pools of dark standing
 * water, fewer towards its edge (edge 1), where the reeds are thicker. pool
 * is how much of the point is standing water. */
float3 ultraSwamp(float2 p, float pixel, float edge, out float pool) {
  float time = uShadow.z;
  float lie = valueNoise(p * SCENE3D_SWAMP_POOL_A_SCALE + SCENE3D_SWAMP_POOL_A_SEED) *
                  SCENE3D_SWAMP_POOL_A_SHARE +
              valueNoise(p * SCENE3D_SWAMP_POOL_B_SCALE + SCENE3D_SWAMP_POOL_B_SEED) *
                  SCENE3D_SWAMP_POOL_B_SHARE;
  float level = SCENE3D_SWAMP_POOL_LEVEL + SCENE3D_SWAMP_POOL_EDGE_RISE * edge;
  pool = smoothstep(level, level + SCENE3D_SWAMP_POOL_SOFT +
                               pixel * SCENE3D_SWAMP_POOL_PIXEL_SOFT,
                    lie);
  float3 mud = PAL(SCENE3D_PALI_SWAMP_MUD) *
               (0.82 + 0.25 * valueNoise(p * 1.3 + 7.0) +
                0.2 * (ultraLayer(p, 11.0, 0.0, pixel) - 0.5));
  float scum = smoothstep(0.5, 0.75, valueNoise(p * 2.2 + 13.0));
  mud = lerp(mud, PAL(SCENE3D_PALI_GRASS_SHADE), scum * 0.6);
  /* Drier tussocks of pale dead grass and moss, and the bog a little
   * greener or browner over several squares. */
  mud *= lerp(float3(0.92, 0.96, 0.92), float3(1.08, 1.02, 0.94), ultraBroad(p, 29.0));
  float tussockPick;
  float tussock = ultraBlobs(p, 6.0, 0.40, 0.16, 47.0, pixel, tussockPick);
  mud = lerp(mud, tussockPick > 0.5 ? PALS(SCENE3D_PALS_GRASS_DRY_080)
                                    : PALS(SCENE3D_PALS_MOSS_085),
             tussock * 0.35);
  /* Faint ragged patches of reed litter on the mud; the reeds themselves
   * stand on it as scatter. Far off, an even reed tint. */
  float reedPick;
  float clump = ultraBlobs(p, 4.0, 0.45 + 0.35 * edge, 0.16, 61.0, pixel, reedPick);
  float sharp = saturate(1.0 - pixel * 9.0);
  float3 reed = PALS(SCENE3D_PALS_REED_08) * (0.85 + 0.3 * reedPick);
  mud = lerp(mud, reed, lerp(0.12, 0.08 + clump * 0.30, sharp));
  float rim = smoothstep(level - 0.06, level, lie) * (1.0 - pool);
  mud *= 1.0 - 0.3 * rim;
  float ripple = valueNoise(p * 5.0 + float2(time * 0.2, -time * 0.15));
  float3 water = PAL(SCENE3D_PALI_SWAMP_WATER) * (0.9 + 0.2 * ripple);
  return lerp(mud, water, pool);
}

/* Rubble's ground: gravel and dust in patches, lumps of brick and stone of
 * many sizes, and weeds come up through it here and there. */
float3 ultraRubbleGround(float2 p, float pixel) {
  float3 c = ultraFlock(p, pixel, PAL(SCENE3D_PALI_RUBBLE), PAL(SCENE3D_PALI_DUST),
                        PAL(SCENE3D_PALI_SOIL_DARK), 51.0) *
             (0.85 + 0.3 * valueNoise(p * 2.1 + 51.0));
  float pick;
  float lump = ultraBlobs(p, 7.0, 0.55, 0.16, 17.0, pixel, pick);
  float3 lumpCol = pick < 0.4 ? PAL(SCENE3D_PALI_BRICK) * (0.8 + 0.4 * pick)
                   : pick < 0.75 ? PAL(SCENE3D_PALI_STONE_LIGHT) * (0.75 + 0.3 * pick)
                                 : PALS(SCENE3D_PALS_CONCRETE_08);
  c = lerp(c, lumpCol, lump * 0.85);
  float bit = ultraDots(p, 26.0, 0.6, 0.30, 7.0, pixel, pick);
  float3 bitCol = pick < 0.3 ? PAL(SCENE3D_PALI_BRICK)
                  : pick < 0.6 ? PAL(SCENE3D_PALI_STONE_LIGHT)
                               : PAL(SCENE3D_PALI_SOIL_DARK);
  c = lerp(c, bitCol, bit * 0.85);
  float weedy = smoothstep(0.55, 0.75, ultraBroad(p, 37.0));
  float weed = ultraBlobs(p, 9.0, 0.5, 0.15, 23.0, pixel, pick);
  c = lerp(c, PAL(SCENE3D_PALI_GRASS_SHADE) * (0.85 + 0.35 * pick), weed * weedy * 0.8);
  return c * (0.9 + 0.2 * ultraLayer(p, 17.0, 3.0, pixel));
}

/* Burnt earth, the ground of a crater's square round its dish: scorched
 * earth in patches, black char, pale ash and clods. */
float3 ultraBurnt(float2 p, float pixel) {
  float3 c = ultraFlock(p, pixel, PAL(SCENE3D_PALI_BURNT), PAL(SCENE3D_PALI_SOIL),
                        PAL(SCENE3D_PALI_CHAR), 3.0) *
             (0.8 + 0.3 * valueNoise(p * 2.7 + 3.0) +
              0.15 * (ultraLayer(p, 12.0, 9.0, pixel) - 0.5));
  float pick;
  float clod = ultraBlobs(p, 9.0, 0.45, 0.15, 31.0, pixel, pick);
  c = lerp(c, pick > 0.6 ? PALS(SCENE3D_PALS_ASH_085) : PALS(SCENE3D_PALS_CHAR_12),
           clod * 0.7);
  return c;
}

/* A bank: sand, with shingle and pebbles in drifts, clumps of coarse grass
 * along its top, and paler or darker over several squares. */
float3 ultraShore(float2 p, float pixel) {
  float3 sand = ultraFlock(p, pixel, PALS(SCENE3D_PALS_SAND_092), PAL(SCENE3D_PALI_DUST),
                           PAL(SCENE3D_PALI_STONE_LIGHT), 21.0) *
                (0.9 + 0.15 * valueNoise(p * 1.7 + 21.0));
  float shingle = smoothstep(0.5, 0.7, valueNoise(p * 1.1 + 8.0) * 0.7 +
                                           ultraLayer(p, 4.0, 1.0, pixel) * 0.3);
  float3 c = lerp(sand, PAL(SCENE3D_PALI_STONE), shingle * 0.8);
  float pick;
  float pebble = ultraBlobs(p, 10.0, 0.35 + 0.4 * shingle, 0.14, 43.0, pixel, pick);
  c = lerp(c, palMix(PALS(SCENE3D_PALS_STONE_075), PAL(SCENE3D_PALI_STONE_LIGHT), pick),
           pebble * 0.85);
  float stone = ultraDots(p, 30.0, 0.5 + 0.4 * shingle, 0.30, 11.0, pixel, pick);
  c = lerp(c, palMix(PALS(SCENE3D_PALS_STONE_07), PAL(SCENE3D_PALI_STONE_LIGHT), pick),
           stone * 0.8);
  float grassy = smoothstep(0.5, 0.7, ultraBroad(p, 53.0)) * (1.0 - shingle);
  float clump = ultraBlobs(p, 6.0, 0.5, 0.16, 7.0, pixel, pick);
  c = lerp(c, PAL(SCENE3D_PALI_GRASS_DRY) * (0.75 + 0.3 * pick), clump * grassy * 0.7);
  return c * (0.92 + 0.16 * ultraLayer(p, 19.0, 2.0, pixel));
}

/* How far a point is from the asphalt of road square sq as the builder lays
 * it (buildSquareSoft): the middle, an arm to each side the road goes on
 * from, and a corner inside a field of road. own is the triangle's own
 * square: a side further off than the code reaches is taken for no road. */
float ultraAsphaltGap(float2 p, uint slots, int2 own, int2 sq) {
  float2 f = p - float2(sq);
  const float e = U_ROAD_EDGE;
  bool n = ultraKindNear(slots, own, sq + int2(0, -1)) == U_KIND_ROAD;
  bool s = ultraKindNear(slots, own, sq + int2(0, 1)) == U_KIND_ROAD;
  bool w = ultraKindNear(slots, own, sq + int2(-1, 0)) == U_KIND_ROAD;
  bool east = ultraKindNear(slots, own, sq + int2(1, 0)) == U_KIND_ROAD;
  float d = ultraBoxGap(f, float2(e, e), float2(1.0 - e, 1.0 - e));
  if (n) d = min(d, ultraBoxGap(f, float2(e, 0.0), float2(1.0 - e, e)));
  if (s) d = min(d, ultraBoxGap(f, float2(e, 1.0 - e), float2(1.0 - e, 1.0)));
  if (w) d = min(d, ultraBoxGap(f, float2(0.0, e), float2(e, 1.0 - e)));
  if (east) d = min(d, ultraBoxGap(f, float2(1.0 - e, e), float2(1.0, 1.0 - e)));
  if (n && w && ultraKindNear(slots, own, sq + int2(-1, -1)) == U_KIND_ROAD) {
    d = min(d, ultraBoxGap(f, float2(0.0, 0.0), float2(e, e)));
  }
  if (n && east && ultraKindNear(slots, own, sq + int2(1, -1)) == U_KIND_ROAD) {
    d = min(d, ultraBoxGap(f, float2(1.0 - e, 0.0), float2(1.0, e)));
  }
  if (s && w && ultraKindNear(slots, own, sq + int2(-1, 1)) == U_KIND_ROAD) {
    d = min(d, ultraBoxGap(f, float2(0.0, 1.0 - e), float2(e, 1.0)));
  }
  if (s && east && ultraKindNear(slots, own, sq + int2(1, 1)) == U_KIND_ROAD) {
    d = min(d, ultraBoxGap(f, float2(1.0 - e, 1.0 - e), float2(1.0, 1.0)));
  }
  return d;
}

/* How ragged a road's edge is at a point, added to a distance from it. */
float ultraRoadJag(float2 p, float pixel) {
  return (valueNoise(p * 8.0 + 1.0) - 0.5) * 0.06 +
         (ultraLayer(p, 21.0, 7.0, pixel) - 0.5) * 0.03;
}

/* Dust and grit blown off a road. */
float3 ultraDust(float2 p, float pixel) {
  float3 c = PALS(SCENE3D_PALS_DUST_092) * (0.88 + 0.24 * ultraLayer(p, 13.0, 4.0, pixel));
  float pick;
  float grit = ultraDots(p, 40.0, 0.5, 0.3, 9.0, pixel, pick);
  return lerp(c, palMix(PALS(SCENE3D_PALS_STONE_065), PAL(SCENE3D_PALI_STONE_LIGHT), pick),
              grit * 0.7);
}

/* Whether square sq is open ground to a crater beside it: neither a crater
 * nor water, so that the crater has a rim on that side. */
bool ultraCraterDry(uint slots, int2 sq) {
  uint kind = ultraKindAt(slots, sq);
  return kind != U_KIND_CRATER && kind != U_KIND_WATER;
}

/* How far a point lies inside or outside the craters round it, the ground
 * builder's shape for them (softEval in scene3d_ground.c): craters that
 * share an edge are one hollow, with a rim only on the sides of open
 * ground, its corners rounded, and none where one opens onto water. Below
 * 0 inside, by how far the point is from the rim (at most 0.5); above 0
 * outside, by how far it is from the nearest crater. own is the point's
 * own square. */
float ultraCraterField(float2 p, uint slots, int2 own) {
  const float rounding = 0.5;
  if (ultraKindAt(slots, own) == U_KIND_CRATER) {
    float2 f = p - float2(own);
    float ax = 9.0, bz = 9.0;
    if (ultraCraterDry(slots, own + int2(-1, 0))) ax = min(ax, f.x);
    if (ultraCraterDry(slots, own + int2(1, 0))) ax = min(ax, 1.0 - f.x);
    if (ultraCraterDry(slots, own + int2(0, -1))) bz = min(bz, f.y);
    if (ultraCraterDry(slots, own + int2(0, 1))) bz = min(bz, 1.0 - f.y);
    float r = rounding - length(max(rounding - float2(ax, bz), 0.0));
    [unroll] for (int k = 0; k < 4; k++) {
      int2 way = int2((k & 1) != 0 ? 1 : -1, (k & 2) != 0 ? 1 : -1);
      if (ultraCraterDry(slots, own + way) &&
          !ultraCraterDry(slots, own + int2(way.x, 0)) &&
          !ultraCraterDry(slots, own + int2(0, way.y))) {
        /* An inner corner, where the hollow turns round open ground. */
        float2 corner = float2(way.x > 0 ? 1.0 : 0.0, way.y > 0 ? 1.0 : 0.0);
        r = min(r, length(f - corner));
      }
    }
    return -min(r, rounding);
  }
  float d = 9.0;
  [unroll] for (int k = 0; k < 9; k++) {
    int2 sq = own + int2(k % 3 - 1, k / 3 - 1);
    if (ultraKindAt(slots, sq) == U_KIND_CRATER) {
      /* From the crater's square with the corner towards the point rounded
       * as its rim is, where open ground lies along both sides of it. The
       * two squares beside that corner are always within the code's reach
       * of the point's own. */
      float2 c = float2(sq) + 0.5;
      int2 way = int2(p.x < c.x ? -1 : 1, p.y < c.y ? -1 : 1);
      float r = ultraCraterDry(slots, sq + int2(way.x, 0)) &&
                        ultraCraterDry(slots, sq + int2(0, way.y))
                    ? rounding
                    : 0.0;
      float2 q = abs(p - c) - (0.5 - r);
      d = min(d, length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r);
    }
  }
  return max(d, 0.0);
}

/* Craters round a point: inside a scorched dish, cracked and charred where
 * it is deepest, under a crumbled pale rim, and round the outside earth
 * thrown out and scorched. Craters side by side are one dish (with one rim
 * round them all), and one that opens onto water has no rim on that side.
 * Neither bump nor pool is changed: the dish's shape is the ground's own. */
float3 ultraCraters(float2 p, uint slots, int2 own, float pixel, float3 c,
                    inout float2 bump, inout float pool) {
  float field = ultraCraterField(p, slots, own);
  if (field > 1.0) {
    return c;
  }
  /* The edge wanders a little, so that no rim is a ruled line. */
  float lumpy = field + (valueNoise(p * 3.0 + 1.7) - 0.5) * 0.10;
  if (lumpy < 0.0) {
    /* The dish: charred towards the bottom, cracked all over. */
    float t = 1.0 - saturate(-lumpy / 0.42);
    float3 dish = palMix(PAL(SCENE3D_PALI_CHAR), PAL(SCENE3D_PALI_BURNT), t * t) *
                  (0.85 + 0.3 * ultraLayer(p, 9.0, 4.0, pixel));
    float crackShow = saturate(1.0 - pixel * 40.0);
    if (crackShow > 0.0) {
      float crack = (1.0 - smoothstep(0.010, 0.028,
                                      abs(valueNoise(p * 5.5 + 13.0) - 0.5))) *
                    (0.4 + 0.6 * t);
      dish *= 1.0 - 0.6 * crack * crackShow;
    }
    /* Clods and stones fallen back into it. No rain lies in it: water in a
     * crater is the flood's, when the game fills it. */
    float clodPick;
    float clodIn = ultraBlobs(p, 10.0, 0.5, 0.15, 77.0, pixel, clodPick);
    dish = lerp(dish, palMix(PAL(SCENE3D_PALI_SOIL), PAL(SCENE3D_PALI_STONE), clodPick) *
                          (0.75 + 0.3 * clodPick),
                clodIn * 0.7 * smoothstep(0.3, 0.7, t));
    c = dish;
  }
  /* The rim: a ridge of pale crumbled earth with clods on it. */
  float rim = exp(-(lumpy - 0.02) * (lumpy - 0.02) / (0.07 * 0.07));
  float pick;
  float clod = ultraDots(p, 28.0, 0.7, 0.35, 21.0, pixel, pick);
  float3 rimCol = PAL(SCENE3D_PALI_DUST) * (0.85 + 0.3 * ultraLayer(p, 14.0, 6.0, pixel));
  rimCol = lerp(rimCol, PAL(SCENE3D_PALI_SOIL) * (0.8 + 0.4 * pick), clod * 0.7);
  if (lumpy >= 0.0) {
    /* Thrown earth and scorch beyond it, in blotches that thin out. */
    float reach = lumpy + (valueNoise(p * 4.1 + 5.0) - 0.5) * 0.30;
    float thrown = (1.0 - smoothstep(0.05, 0.48, reach)) *
                   smoothstep(0.30, 0.55, valueNoise(p * 5.3 + 7.0) * 0.7 +
                                              ultraLayer(p, 13.0, 3.0, pixel) * 0.3);
    float scorch = 1.0 - smoothstep(0.0, 0.38, reach);
    c *= 1.0 - 0.45 * scorch;
    c = lerp(c, PALS(SCENE3D_PALS_SOIL_105) * (0.85 + 0.3 * pick), thrown * 0.85);
  }
  return lerp(c, rimCol, rim * 0.85);
}

/* The miniature look of a pixel of painted ground other than a road's
 * asphalt or a bridge's deck: the kinds of the squares round it mixed with
 * borders that wander and blend, each with its own look, and craters and
 * the verges of roads over them. wet is how much of it is swamp, pool how
 * much is standing water, bump how the light leans. */
float3 ultraGroundLook(float2 p, uint slots, uint own, float pixel,
                       out float wet, out float pool, out float2 bump) {
  wet = 0.0;
  pool = 0.0;
  bump = float2(0.0, 0.0);
  int2 ownSq = int2(floor(p));
  if (own == U_OWN_BASE) {
    /* A base's pad: concrete in slabs, stained. */
    float3 pad = PAL(SCENE3D_PALI_CONCRETE) *
                 (0.90 + 0.14 * valueNoise(p * 1.7 + 3.0)) *
                 (0.92 + 0.16 * ultraLayer(p, 7.0, 2.0, pixel));
    float2 slab = p * 2.0;
    float2 within = slab - floor(slab);
    float2 toJoint = min(within, 1.0 - within);
    float joint = 1.0 - smoothstep(0.02, 0.02 + pixel * 3.0, min(toJoint.x, toJoint.y));
    pad *= 1.0 - 0.25 * joint * saturate(1.0 - pixel * 6.0);
    float stain = smoothstep(0.62, 0.75, valueNoise(p * 2.3 + 17.0));
    return pad * (1.0 - 0.25 * stain);
  }
  /* Where the kinds are read: the point moved a wandering way, so that the
   * borders between them wander. */
  float2 warp = (float2(valueNoise(p * SCENE3D_KINDS_WARP_SCALE + SCENE3D_KINDS_WARP_SEED_X),
                       valueNoise(p * SCENE3D_KINDS_WARP_SCALE + SCENE3D_KINDS_WARP_SEED_Z)) -
                0.5) * SCENE3D_KINDS_WARP_AMOUNT +
               (float2(ultraLayer(p, SCENE3D_KINDS_WARP_FINE_SCALE,
                                  SCENE3D_KINDS_WARP_FINE_SEED_X, pixel),
                       ultraLayer(p, SCENE3D_KINDS_WARP_FINE_SCALE,
                                  SCENE3D_KINDS_WARP_FINE_SEED_Z, pixel)) -
                0.5) * SCENE3D_KINDS_WARP_FINE_AMOUNT;
  float2 g = p + warp - 0.5;
  float2 cell = floor(g);
  float2 f = g - cell;
  int2 at = int2(cell);
  /* How much of each kind is there, from the four squares whose middles are
   * round the point: x, y, z, w kinds 0 to 3 and 4 to 7. A road's own ground
   * is its verge, which is grass. */
  float4 wa = float4(0.0, 0.0, 0.0, 0.0), wb = float4(0.0, 0.0, 0.0, 0.0);
  [unroll] for (int k = 0; k < 4; k++) {
    uint kind = ultraKindAt(slots, at + int2(k & 1, k >> 1));
    if (kind == U_KIND_ROAD) {
      kind = U_KIND_GRASS;
    }
    float2 near = float2((k & 1) != 0 ? f.x : 1.0 - f.x,
                         (k >> 1) != 0 ? f.y : 1.0 - f.y);
    float w = near.x * near.y;
    wa += w * float4((float)(kind == 0u), (float)(kind == 1u),
                     (float)(kind == 2u), (float)(kind == 3u));
    wb += w * float4((float)(kind == 4u), (float)(kind == 5u),
                     (float)(kind == 6u), 0.0);
  }
  wa.x = 0.0;
  float total = dot(wa, float4(1.0, 1.0, 1.0, 1.0)) + dot(wb, float4(1.0, 1.0, 1.0, 1.0));
  if (total <= 1e-4) {
    uint mine = own == U_KIND_ROAD ? U_KIND_GRASS : own;
    wa = float4(0.0, (float)(mine == 1u), (float)(mine == 2u), (float)(mine == 3u));
    wb = float4((float)(mine == 4u), (float)(mine == 5u), (float)(mine == 6u), 0.0);
    total = 1.0;
  }
  wa /= total;
  wb /= total;
  /* Each kind stands higher or lower at each point by a noise of its own,
   * and the highest takes the point, blending only with those close to it:
   * a forest's undergrowth creeps out further than the rest. */
  float na = valueNoise(p * SCENE3D_KINDS_NA_SCALE + SCENE3D_KINDS_NA_SEED) *
                 SCENE3D_KINDS_NA_SHARE +
             ultraLayer(p, SCENE3D_KINDS_NA_LAYER_SCALE, SCENE3D_KINDS_NA_LAYER_SEED,
                        pixel) * SCENE3D_KINDS_NA_LAYER_SHARE;
  float nb = valueNoise(p * SCENE3D_KINDS_NB_SCALE + SCENE3D_KINDS_NB_SEED) *
                 SCENE3D_KINDS_NB_SHARE +
             ultraLayer(p, SCENE3D_KINDS_NB_LAYER_SCALE, SCENE3D_KINDS_NB_LAYER_SEED,
                        pixel) * SCENE3D_KINDS_NB_LAYER_SHARE;
  float4 ha = wa + float4(0.0, SCENE3D_KINDS_RISE_GRASS, SCENE3D_KINDS_RISE_SWAMP,
                          SCENE3D_KINDS_RISE_RUBBLE) *
                       (float4(0.5, na, nb, 1.0 - na) - 0.5);
  float4 hb = wb + float4(SCENE3D_KINDS_RISE_BURNT, SCENE3D_KINDS_RISE_FOREST,
                          SCENE3D_KINDS_RISE_SHORE, 0.0) *
                       (float4(0.5 * (na + nb), 1.0 - nb, nb, 0.5) - 0.5) +
              float4(0.0, SCENE3D_KINDS_FOREST_LIFT, 0.0, 0.0);
  /* A kind that is not there at all does not take part. */
  ha = lerp(float4(-9.0, -9.0, -9.0, -9.0), ha, step(1e-6, wa));
  hb = lerp(float4(-9.0, -9.0, -9.0, -9.0), hb, step(1e-6, wb));
  float top = max(max(max(ha.y, ha.z), ha.w), max(max(hb.x, hb.y), hb.z));
  float band = SCENE3D_KINDS_BAND + pixel * SCENE3D_KINDS_BAND_PIXEL;
  float4 ta = saturate((ha - top + band) / band);
  float4 tb = saturate((hb - top + band) / band);
  float sum = dot(ta, float4(1.0, 1.0, 1.0, 1.0)) + dot(tb, float4(1.0, 1.0, 1.0, 1.0));
  ta /= sum;
  tb /= sum;
  /* Towards the edge of a kind's own ground: 1 where it gives over. */
  float4 ea = 1.0 - smoothstep(SCENE3D_KINDS_EDGE_FROM, SCENE3D_KINDS_EDGE_TO, wa);
  float4 eb = 1.0 - smoothstep(SCENE3D_KINDS_EDGE_FROM, SCENE3D_KINDS_EDGE_TO, wb);

  float3 c = float3(0.0, 0.0, 0.0);
  if (ta.y > 0.002) {
    c += ta.y * ultraGrass(p, pixel);
  }
  if (ta.z > 0.002) {
    float swampPool;
    c += ta.z * ultraSwamp(p, pixel, ea.z, swampPool);
    pool = ta.z * swampPool;
  }
  if (ta.w > 0.002) {
    c += ta.w * ultraRubbleGround(p, pixel);
  }
  if (tb.x > 0.002) {
    c += tb.x * ultraBurnt(p, pixel);
  }
  if (tb.y > 0.002) {
    c += tb.y * ultraForest(p, pixel, eb.y);
  }
  if (tb.z > 0.002) {
    c += tb.z * ultraShore(p, pixel);
  }
  wet = ta.z;

  /* Beside a road: a worn verge of dust and grit at the asphalt's ragged
   * edge, and trodden, dried grass beyond it. */
  float gap = 9.0;
  [unroll] for (int r = 0; r < 9; r++) {
    int2 sq = ownSq + int2(r % 3 - 1, r / 3 - 1);
    if (ultraKindAt(slots, sq) == U_KIND_ROAD) {
      gap = min(gap, ultraAsphaltGap(p, slots, ownSq, sq));
    }
  }
  if (gap < 0.5) {
    float jag = ultraRoadJag(p, pixel);
    float worn = 1.0 - smoothstep(0.05, 0.30, gap + jag * 2.0 +
                                                 (valueNoise(p * 2.1 + 33.0) - 0.5) * 0.14);
    float dirt = 1.0 - smoothstep(0.035, 0.07 + pixel, gap + jag);
    c = lerp(c, c * float3(1.06, 0.92, 0.78), worn * 0.55 * (1.0 - wet));
    c = lerp(c, ultraDust(p, pixel), max(dirt, worn * 0.25));
  }
  return ultraCraters(p, slots, ownSq, pixel, c, bump, pool);
}

/* A road's asphalt in the miniature look: worn tarmac, darker in two ruts where
 * the tyres run, stains, patched repairs, cracks, a faded and chipped centre
 * line, and a ragged edge with dust blown in over it. */
float3 ultraRoadLook(float2 p, uint slots, float pixel) {
  int2 sq = int2(floor(p));
  float2 f = p - floor(p);
  const float e = U_ROAD_EDGE;
  bool n = ultraKindAt(slots, sq + int2(0, -1)) == U_KIND_ROAD;
  bool s = ultraKindAt(slots, sq + int2(0, 1)) == U_KIND_ROAD;
  bool w = ultraKindAt(slots, sq + int2(-1, 0)) == U_KIND_ROAD;
  bool east = ultraKindAt(slots, sq + int2(1, 0)) == U_KIND_ROAD;
  /* How far the point is from the verge the builder leaves in the square. */
  float d = 2.0;
  if (!w) d = min(d, ultraBoxGap(f, float2(0.0, e), float2(e, 1.0 - e)));
  if (!east) d = min(d, ultraBoxGap(f, float2(1.0 - e, e), float2(1.0, 1.0 - e)));
  if (!n) d = min(d, ultraBoxGap(f, float2(e, 0.0), float2(1.0 - e, e)));
  if (!s) d = min(d, ultraBoxGap(f, float2(e, 1.0 - e), float2(1.0 - e, 1.0)));
  if (!(n && w && ultraKindAt(slots, sq + int2(-1, -1)) == U_KIND_ROAD)) {
    d = min(d, ultraBoxGap(f, float2(0.0, 0.0), float2(e, e)));
  }
  if (!(n && east && ultraKindAt(slots, sq + int2(1, -1)) == U_KIND_ROAD)) {
    d = min(d, ultraBoxGap(f, float2(1.0 - e, 0.0), float2(1.0, e)));
  }
  if (!(s && w && ultraKindAt(slots, sq + int2(-1, 1)) == U_KIND_ROAD)) {
    d = min(d, ultraBoxGap(f, float2(0.0, 1.0 - e), float2(e, 1.0)));
  }
  if (!(s && east && ultraKindAt(slots, sq + int2(1, 1)) == U_KIND_ROAD)) {
    d = min(d, ultraBoxGap(f, float2(1.0 - e, 1.0 - e), float2(1.0, 1.0)));
  }

  float grain = ultraLayer(p, 21.0, 3.0, pixel) * 0.5 + ultraLayer(p, 47.0, 6.0, pixel) * 0.5;
  float3 c = PAL(SCENE3D_PALI_ASPHALT) * (0.86 + 0.26 * valueNoise(p * 0.9 + 5.0)) *
             (0.88 + 0.24 * grain);
  float pick;
  float stone = ultraDots(p, 55.0, 0.5, 0.3, 2.0, pixel, pick);
  c *= lerp(1.0, lerp(0.75, 1.3, pick), stone);
  /* Older, paler and newer, darker lengths several squares long, and dark
   * stains where vehicles stood. */
  float age = ultraBroad(p, 61.0);
  c *= 0.80 + 0.40 * age;
  /* Worn pale and dusty in stretches, where the binder has gone. */
  float bare = smoothstep(0.55, 0.75, valueNoise(p * 0.8 + 17.0) * 0.6 + age * 0.4);
  c = lerp(c, PALS(SCENE3D_PALS_DUST_062) * (0.85 + 0.3 * grain), bare * 0.45);
  float stain = smoothstep(0.66, 0.82, valueNoise(p * 0.9 + 83.0) * 0.6 +
                                          valueNoise(p * 3.1 + 7.0) * 0.4);
  c = lerp(c, PAL(SCENE3D_PALI_OIL) * (0.9 + 0.2 * grain), stain * 0.45);

  /* Which way it runs, where it runs straight on or ends. */
  bool alongZ = (n || s) && !east && !w;
  bool alongX = (east || w) && !n && !s;
  float across = alongZ ? f.x : f.y;
  float along = alongZ ? f.y : f.x;
  if (alongZ || alongX) {
    float rut = exp(-(across - 0.345) * (across - 0.345) / (0.05 * 0.05)) +
                 exp(-(across - 0.655) * (across - 0.655) / (0.05 * 0.05));
    c *= 1.0 - 0.22 * rut * (0.6 + 0.4 * valueNoise(p * 1.4 + 3.0));
  }

  /* Patches: a darker, newer rectangle here and there, with its seam. */
  float2 patchGrid = p * 1.6 + 0.3;
  float2 patchCell = floor(patchGrid);
  if (hash21(patchCell + 101.0) < 0.28) {
    float2 lo = float2(hash21(patchCell + 3.0), hash21(patchCell + 9.0)) * 0.35 + 0.08;
    float2 hi = lo + float2(hash21(patchCell + 5.0), hash21(patchCell + 13.0)) * 0.35 + 0.2;
    float2 inPatch = patchGrid - patchCell;
    float soft = pixel * 1.6 * 1.5 + 0.004;
    float2 inside = smoothstep(lo - soft, lo + soft, inPatch) *
                    (1.0 - smoothstep(hi - soft, hi + soft, inPatch));
    float cover = inside.x * inside.y;
    float seam = cover * (1.0 - smoothstep(0.0, 0.025 + soft,
                                           min(min(inPatch.x - lo.x, hi.x - inPatch.x),
                                               min(inPatch.y - lo.y, hi.y - inPatch.y))));
    c = lerp(c, PALS(SCENE3D_PALS_ASPHALT_078) * (0.9 + 0.2 * grain), cover);
    c *= 1.0 - 0.35 * seam * saturate(1.0 - pixel * 30.0);
  }

  /* Cracks: thin wandering lines, more of them near the edge. */
  float crackShow = saturate(1.0 - pixel * 70.0);
  if (crackShow > 0.0) {
    float crack = 1.0 - smoothstep(0.008, 0.022, abs(valueNoise(p * 2.9 + 41.0) - 0.5));
    float many = max(smoothstep(0.55, 0.72, valueNoise(p * 0.7 + 9.0)),
                     1.0 - smoothstep(0.03, 0.15, d));
    float fine = 1.0 - smoothstep(0.010, 0.026, abs(valueNoise(p * 7.1 + 3.0) - 0.5));
    crack = max(crack * many, fine * (1.0 - smoothstep(0.02, 0.10, d)));
    c *= 1.0 - 0.55 * crack * crackShow;
    /* Weeds come up through the cracks near the edge, in small clumps. */
    float weedPick;
    float weed = ultraBlobs(p, 14.0, 0.6, 0.16, 91.0, pixel, weedPick) *
                 smoothstep(0.2, 0.6, crack) * (1.0 - smoothstep(0.05, 0.22, d));
    c = lerp(c, PAL(SCENE3D_PALI_GRASS_SHADE) * (0.9 + 0.4 * weedPick),
             weed * 0.85 * crackShow);
  }

  /* The centre line, where the builder would have drawn one: one dash to a
   * square, faded and chipped. */
  if (alongZ || alongX) {
    float soft = pixel * 1.2;
    float dash = smoothstep(0.25 - soft, 0.25 + soft, along) *
                 (1.0 - smoothstep(0.75 - soft, 0.75 + soft, along));
    float onLine = 1.0 - smoothstep(0.03 - soft, 0.03 + soft, abs(across - 0.5));
    float chips = ultraDots(p, 42.0, 0.55, 0.42, 5.0, pixel, pick);
    float faded = 0.50 + 0.40 * valueNoise(p * 2.0 + 19.0);
    float paint = dash * onLine * faded * (1.0 - 0.9 * chips);
    c = lerp(c, PAL(SCENE3D_PALI_LINE_PAINT), paint);
  }

  /* The ragged edge, and dust blown in over it. */
  float jag = ultraRoadJag(p, pixel);
  float crumble = 1.0 - smoothstep(0.0, 0.012 + pixel, d + jag - 0.03);
  float dust = (1.0 - smoothstep(0.0, 0.16, d + jag)) *
               (0.35 + 0.45 * valueNoise(p * 3.7 + 2.0));
  return lerp(c, ultraDust(p, pixel), saturate(max(crumble, dust * 0.6)));
}

/* A bridge's deck in the miniature look: weathered planks laid across the way
 * it runs, with dark gaps between them, worn paler where wheels run; steel
 * plates where it runs neither way; and a concrete kerb. */
float3 ultraDeckLook(float2 p, uint own, float pixel) {
  if (own == U_OWN_KERB) {
    float3 kerb = PAL(SCENE3D_PALI_CONCRETE) * (0.88 + 0.24 * ultraLayer(p, 9.0, 4.0, pixel));
    float2 seg = p * 3.0;
    float2 within = seg - floor(seg);
    float joint = 1.0 - smoothstep(0.03, 0.03 + pixel * 4.5,
                                   min(min(within.x, 1.0 - within.x),
                                       min(within.y, 1.0 - within.y)));
    return kerb * (1.0 - 0.3 * joint * saturate(1.0 - pixel * 9.0));
  }
  if (own == U_OWN_DECK) {
    float2 plate = p * 2.0;
    float2 cell = floor(plate);
    float2 within = plate - cell;
    float3 steel = PAL(SCENE3D_PALI_STEEL) * (0.88 + 0.2 * hash21(cell + 7.0)) *
                   (0.9 + 0.2 * ultraLayer(p, 13.0, 1.0, pixel));
    float rust = smoothstep(0.6, 0.8, valueNoise(p * 3.1 + 5.0));
    steel = lerp(steel, PAL(SCENE3D_PALI_RUST), rust * 0.5);
    float2 toSeam = min(within, 1.0 - within);
    float seam = 1.0 - smoothstep(0.015, 0.015 + pixel * 3.0, min(toSeam.x, toSeam.y));
    float2 rivetAt = toSeam - 0.06;
    float rivet = 1.0 - smoothstep(0.012, 0.02 + pixel * 2.0,
                                   min(length(float2(rivetAt.x, frac(within.y * 4.0) * 0.25 - 0.125)),
                                       length(float2(frac(within.x * 4.0) * 0.25 - 0.125, rivetAt.y))));
    float show = saturate(1.0 - pixel * 10.0);
    steel *= 1.0 - 0.45 * seam * show;
    return steel * (1.0 + 0.35 * rivet * show);
  }
  float along = own == U_OWN_DECK_X ? p.x : p.y;
  float across = own == U_OWN_DECK_X ? p.y : p.x;
  float boards = along * 9.0;
  float board = floor(boards);
  float within = boards - board;
  float h = hash21(float2(board, 3.0));
  float3 wood = palMix(PALS(SCENE3D_PALS_WOOD_08), PALS(SCENE3D_PALS_WOOD_PALE_08), h);
  float grainShow = saturate(1.0 - pixel * 40.0);
  float woodGrain = lerp(0.5, valueNoise(float2(within * 6.0 + board * 5.0,
                                                (across - floor(across)) * 22.0 + h * 9.0)),
                         grainShow);
  wood *= 0.82 + 0.36 * woodGrain;
  float acrossIn = across - floor(across);
  float worn = exp(-(acrossIn - 0.345) * (acrossIn - 0.345) / (0.06 * 0.06)) +
               exp(-(acrossIn - 0.655) * (acrossIn - 0.655) / (0.06 * 0.06));
  wood = lerp(wood, wood * float3(1.25, 1.22, 1.18), worn * 0.35);
  float gapLine = 1.0 - smoothstep(0.05, 0.05 + pixel * 9.0 * 1.5,
                                   min(within, 1.0 - within));
  return lerp(wood, PAL(SCENE3D_PALI_CHAR), gapLine * saturate(1.0 - pixel * 18.0));
}

/* A paved field in the miniature look, in the palette's colours: slabs two rows
 * to a square, every other row half a slab along as in the plain look, but
 * each slab its own stone, buff, grey or between, a little tipped so it
 * catches the light its own way (tilt), some cracked and a few broken into
 * pieces with grit between; joints dark, filled with grit and in places moss
 * and weeds; wide worn and dirty tracks and paler or darker stretches several
 * squares across, and stains. */
float3 ultraPavingLook(float2 p, float pixel, out float2 tilt) {
  float2 slab = p * 2.0;
  float2 width = max(fwidth(slab), 1e-4);
  slab.x += 0.5 * fmod(floor(slab.y) + 64.0, 2.0);
  float2 cell = floor(slab);
  float2 within = frac(slab);
  float show = saturate(1.0 - max(width.x, width.y) * 2.2);
  float broad = ultraBroad(p, 71.0);
  float h = hash21(cell + 211.0);
  /* The slab's stone: buff where the field runs warm, grey where it runs
   * cool, and each its own. */
  float warmth = saturate(broad * 1.4 - 0.2 + (h - 0.5) * 0.8);
  float3 stone = palMix(PAL(SCENE3D_PALI_PAVING_COOL), PAL(SCENE3D_PALI_PAVING_WARM), warmth);
  stone = lerp(stone, PAL(SCENE3D_PALI_PAVING), 0.4 + 0.3 * hash21(cell + 223.0));
  stone *= 0.88 + 0.22 * hash21(cell + 227.0);
  float fine = ultraLayer(p, 9.0, 4.0, pixel) * 0.6 + ultraLayer(p, 27.0, 2.0, pixel) * 0.4;
  stone *= 0.92 + 0.16 * fine;
  /* Tipped a little, and darker at its low edge. */
  tilt = (float2(hash21(cell + 233.0), hash21(cell + 239.0)) - 0.5) * 0.16 * show;
  stone *= 1.0 + dot(within - 0.5, tilt) * 1.2 * show;
  /* Cracked across now and then, and broken into pieces in a few. */
  float h2 = hash21(cell + 241.0);
  float crackShow = saturate(1.0 - pixel * 50.0);
  if (h2 < 0.22 && crackShow > 0.0) {
    float toCrack = abs(valueNoise(slab * 2.3 + h2 * 50.0) - 0.5);
    float crack = 1.0 - smoothstep(0.012, 0.035, toCrack);
    if (h2 < 0.05) {
      /* Broken: more cracks, grit between the pieces, sunk and darker. */
      float more = abs(valueNoise(slab * 4.1 + 7.0) - 0.5);
      crack = max(crack * 1.4, 1.0 - smoothstep(0.02, 0.06, more));
      stone *= 0.84;
    }
    stone = lerp(stone, PALS(SCENE3D_PALS_DUST_055), saturate(crack) * 0.8 * crackShow);
  }
  /* The joints, with grit and in damp stretches moss and weeds in them. */
  float2 toEdge = min(within, 1.0 - within);
  float jointWidth = 0.022 + 0.020 * valueNoise(p * 3.0 + 5.0);
  float2 inJoint = 1.0 - smoothstep(jointWidth - width, jointWidth + width, toEdge);
  float joint = max(inJoint.x, inJoint.y) * show;
  float pick;
  float mossy = smoothstep(0.42, 0.66, ultraBroad(p, 97.0) * 0.7 +
                                          valueNoise(p * 1.3 + 11.0) * 0.3);
  float weed = ultraBlobs(p, 9.0, 0.7, 0.16, 13.0, pixel, pick);
  float3 gap = palMix(PALS(SCENE3D_PALS_STONE_055), PALS(SCENE3D_PALS_DUST_070),
                    valueNoise(p * 7.0 + 3.0));
  gap = lerp(gap, PAL(SCENE3D_PALI_MOSS) * (0.75 + 0.35 * pick), mossy * (0.4 + 0.6 * weed));
  /* Moss and weeds creep out over the slabs' edges where it is damp. */
  float creep = (1.0 - smoothstep(jointWidth, jointWidth + 0.10 + 0.06 * pick,
                                  min(toEdge.x, toEdge.y))) * weed * mossy * show;
  float3 c = lerp(stone, gap, saturate(joint * 0.8 + creep * 0.8));
  /* Worn tracks, a little paler and dustier, and dirty stretches. */
  float worn = smoothstep(0.55, 0.80, valueNoise(p * 0.31 + 41.0) * 0.6 +
                                          valueNoise(p * 1.1 + 3.0) * 0.4);
  c = lerp(c, c * 0.6 + PALS(SCENE3D_PALS_DUST_045), worn * 0.45);
  c *= 0.86 + 0.28 * broad;
  /* Broad, ragged damp stains, never round spots. */
  float stain = smoothstep(0.66, 0.82, valueNoise(p * 0.73 + 29.0) * 0.6 +
                                          valueNoise(p * 2.9 + 3.0) * 0.4);
  c = lerp(c, lerp(c, PAL(SCENE3D_PALI_OIL), 0.6), stain * 0.45);
  return c;
}

/* The miniature look's buildings ("buildings, wrecks and rubble in the
 * miniature look" in scene3d_ground.c), where no skin's image is drawn on them.
 * A vertex of a building carries in tag[1] which part of it it is (U_PART_*)
 * plus U_PART_STEP times the building's own height in height units, so that its
 * look knows how high over the building's foot a point is: the storeys,
 * sills and roof are at fixed heights over it. Each part is given fifty
 * years of weather: brick of many tones in recessed mortar, grime rising
 * from the foot, rain streaks under sills and copings, soot, salts and
 * moss, stained stone, dirty glass, worn felt and gravel on flat roofs and
 * tiles of many tones on pitched ones. Every change multiplies the vertex's
 * colour or moves it towards a tint of its own brightness, so a remembered
 * building stays as dim as the builder made it. A wreck's masonry carries
 * nothing and is scorched brick. */
#define U_PART_STEP  32.0
#define U_PART_WALL  1u
#define U_PART_TOP   2u
#define U_PART_STONE 3u
#define U_PART_GLASS 4u
#define U_PART_FRAME 5u
#define U_PART_DOOR  6u
#define U_PART_TILES 8u
#define U_PART_KIT   9u
#define U_PART_FORT  10u
/* Not carried: a wreck's masonry. */
#define U_PART_WRECK 11u
/* A wall broken down to a stump: its faces, its broken core, and the brick
 * fallen from it, heaped or strewn. */
#define U_PART_BREACH 12u
#define U_PART_CORE   13u
#define U_PART_RUBBLE 14u
/* A flat roof, plus 1, 2, 4 and 8 for a parapet along its west, east, north
 * and south side. */
#define U_PART_ROOF  16u
/* The builder's heights over a building's foot (U_* in scene3d_ground.c). */
#define U_B_LOW_SILL  0.20
#define U_B_LOW_HEAD  0.42
#define U_B_HIGH_SILL 0.61
#define U_B_HIGH_HEAD 0.84
#define U_B_ROOF_RIM  0.12
/* How much a building's colours are brought down to sit with the ground. */
#define U_B_LEVEL      0.95
#define U_B_GREY       0.20
#define U_B_FACE_LEVEL 1.05
#define U_B_FACE_GREY  0.05

/* A point on an upright face: along it and up it, and a number for the way
 * it faces, so that faces back to back differ. */
float2 uFaceAt(float3 p, float3 n, out float facing) {
  bool alongZ = abs(n.x) > abs(n.z);
  facing = alongZ ? (n.x > 0.0 ? 1.0 : 2.0) : (n.z > 0.0 ? 3.0 : 4.0);
  return float2(alongZ ? p.z : p.x, p.y);
}

/* A colour moved towards grey by `part`. */
float3 uGreyer(float3 c, float part) {
  return lerp(c, lumaOf(c).xxx, part);
}

/* How much of a column of the face lies under a window, as the builder sets
 * one or two to a square's side. */
float uUnderWindow(float along, float pixel) {
  float s = along - floor(along);
  float one = 1.0 - smoothstep(0.10, 0.16 + pixel, abs(s - 0.5));
  float two = 1.0 - smoothstep(0.06, 0.11 + pixel, min(abs(s - 0.29), abs(s - 0.71)));
  return max(one, two);
}

/* Brick: courses a fortieth of a square high, each brick three times
 * as long, every other course half a brick along; each brick its own tone,
 * some burnt dark, some pale, now and then a patch of newer brick, and the
 * mortar between them grey and set back, darkest in the shadow of the
 * course above. Finer than a pixel it goes over to its average. */
float3 ultraBrick(float3 c, float2 f, float facing, float pixel) {
  const float course = 1.0 / 40.0;
  const float len = 0.075;
  float3 mortar = uGreyer(c, 0.75) * float3(1.0, 0.98, 0.92) * 1.02;
  float3 average = lerp(c * 0.95, mortar * 0.86, 0.22);
  float show = saturate(1.7 - (pixel / course) * 1.4);
  if (show <= 0.0) {
    return average;
  }
  float2 b = float2(f.x / len, f.y / course);
  float row = floor(b.y);
  b.x += 0.5 * (row - 2.0 * floor(row * 0.5));
  float2 cell = floor(b);
  float2 within = b - cell;
  float seed = facing * 7919.0;
  float h1 = hash21(cell + seed);
  float h2 = hash21(cell + float2(31.0, 57.0) + seed);
  float h3 = hash21(cell + float2(-13.0, 91.0) + seed);
  float3 brick = c * (0.85 + 0.22 * h1) *
                 (1.0 + (h3 - 0.5) * float3(0.16, 0.03, -0.12));
  if (h2 < 0.08) {
    /* Burnt in the kiln: dark and a little purple. */
    brick *= float3(0.70, 0.63, 0.68);
  } else if (h2 > 0.91) {
    /* Faded by the weather. */
    brick = uGreyer(brick, 0.45) * 1.10;
  }
  float2 patch = floor(float2(b.x / 7.0, b.y / 6.0));
  if (hash21(patch + seed + 401.0) < 0.07) {
    /* A patch of newer brick: redder and cleaner. */
    brick *= float3(1.08, 0.95, 0.88);
  }
  brick *= 0.94 + 0.12 * lerp(0.5, valueNoise(b * float2(3.0, 1.5) + seed),
                              saturate(1.0 - pixel / course * 3.0));
  float2 soft = float2(pixel / len, pixel / course) * 1.2 + 1e-4;
  float2 toEdge = min(within, 1.0 - within);
  float2 halfJoint = float2(0.025, 0.08);
  float2 solid = smoothstep(halfJoint - soft, halfJoint + soft, toEdge);
  /* The joint at the top of a cell lies under the brick of the course
   * above, in its shadow. */
  float3 joint = mortar * (within.y > 0.5 ? 0.70 : 0.92);
  float3 detail = lerp(joint, brick, solid.x * solid.y);
  return lerp(average, detail, show);
}

/* Render: a cream coat with a mottle, patches where it was mended, and
 * fine cracks. */
float3 ultraRender(float3 c, float2 f, float over, float facing, float pixel) {
  float seed = facing * 13.0;
  /* A pale coat greys and darkens more than a dark one. */
  c = uGreyer(c, 0.15) * (1.02 - 0.22 * lumaOf(c));
  c *= 0.80 + 0.26 * valueNoise(f * float2(2.2, 3.0) + seed) +
       0.10 * (ultraLayer(f, 7.0, seed + 1.0, pixel) - 0.5) +
       0.08 * (ultraLayer(f, 18.0, seed + 3.0, pixel) - 0.5);
  float2 g = float2(f.x * 3.3, over * 4.0) +
             (valueNoise(f * 9.0 + seed) - 0.5) * 0.35;
  float pick = hash21(floor(g) + seed + 211.0);
  if (pick < 0.12) {
    c *= pick < 0.06 ? 1.07 : 0.90;
  }
  float crackShow = saturate(1.0 - pixel * 50.0);
  if (crackShow > 0.0) {
    float crk = abs(valueNoise(float2(f.x * 7.0, over * 5.0) + seed + 5.0) - 0.5);
    float crack = 1.0 - smoothstep(0.012, 0.012 + pixel * 9.0, crk);
    float where = smoothstep(0.55, 0.75, valueNoise(f * 1.7 + seed + 9.0));
    c *= 1.0 - 0.45 * crack * where * crackShow;
  }
  return c;
}

/* Weather on a building's face: grime and damp rising from the foot, rain
 * streaks running down from under the sills and the coping, soot over the
 * openings of some buildings, pale salts, moss low on a south face, and a
 * broad dirt over all of it. over is the height over the building's foot;
 * windows says whether the face has them. */
float3 ultraWeather(float3 c, float3 p, float2 f, float over, float facing,
                    float3 n, float pixel, bool windows) {
  float seed = facing * 29.0;
  /* Broad dirt. */
  c *= 0.86 + 0.22 * valueNoise(f * float2(1.3, 2.2) + seed);
  /* Damp and grime from the foot, its top edge wandering. */
  float reach = 0.12 + 0.16 * valueNoise(float2(f.x * 2.7 + seed, 3.0));
  float damp = 1.0 - smoothstep(0.0, reach, over);
  damp *= 0.75 + 0.25 * ultraLayer(f, 14.0, seed + 1.0, pixel);
  c = lerp(c, uGreyer(c, 0.15) * float3(0.64, 0.63, 0.56), saturate(damp) * 0.85);
  /* Moss and green staining low on a face that looks south, which the sun
   * never dries. */
  if (n.z > 0.5) {
    float moss = smoothstep(0.42, 0.72, valueNoise(f * float2(6.0, 9.0) + seed + 11.0)) *
                 (1.0 - smoothstep(0.04, 0.30, over));
    c = lerp(c, lumaOf(c) * float3(0.72, 0.95, 0.52) * 0.85, moss * 0.65);
  }
  /* Rain streaks: columns of stain that thin out downwards, from under
   * the coping everywhere, and from under the sills where there are
   * windows. */
  float streakShow = saturate(1.0 - pixel * 30.0);
  float wobble = valueNoise(float2(f.x * 3.0, over * 6.0) + seed) * 0.6;
  float columns = lerp(0.4, smoothstep(0.40, 0.90,
                                       valueNoise(float2(f.x * 14.0 + wobble + seed,
                                                         over * 1.4))),
                       streakShow);
  float fromTop = 0.93 - over;
  float runTop = 0.12 + 0.30 * valueNoise(float2(f.x * 8.0 + seed, 7.0));
  float streak = smoothstep(0.0, 0.02, fromTop) * (1.0 - smoothstep(0.0, runTop, fromTop));
  if (windows) {
    float under = uUnderWindow(f.x, pixel);
    float sill = (over < U_B_HIGH_SILL - 0.02) ? U_B_LOW_SILL - 0.03
                                               : U_B_HIGH_SILL - 0.03;
    float below = sill - over;
    float runSill = 0.08 + 0.22 * valueNoise(float2(f.x * 8.0 + seed, sill * 9.0));
    streak = max(streak, under * smoothstep(0.0, 0.015, below) *
                             (1.0 - smoothstep(0.0, runSill, below)));
    /* Soot over the openings on some buildings, from fires long ago. */
    /* Read a little way into the building, not on the face, which may lie
     * on the line between two of the regions. */
    float sooty = hash21(floor((p.xz - n.xz * 0.05) / 3.0) + 77.0);
    if (sooty < 0.35) {
      float head = over < U_B_HIGH_SILL ? U_B_LOW_HEAD + 0.035
                                        : U_B_HIGH_HEAD + 0.035;
      float up = over - head;
      float plume = smoothstep(-0.01, 0.01, up) *
                    (1.0 - smoothstep(0.02, 0.13 * (0.6 + valueNoise(f * 11.0 + seed)), up));
      c *= 1.0 - 0.55 * plume * under * (1.0 - sooty * 1.5);
    }
  }
  c *= 1.0 - 0.32 * streak * columns;
  /* Pale salts coming out of the wall, low down. */
  float salt = smoothstep(0.70, 0.88, valueNoise(f * float2(5.0, 7.0) + seed + 23.0)) *
               (1.0 - smoothstep(0.15, 0.55, over));
  c = lerp(c, lumaOf(c) * float3(1.22, 1.22, 1.17), salt * 0.45);
  return c;
}

/* Stone: a coping, a parapet, a sill, a lintel, a step. Stained darker, with
 * dark lichen spots on its top and paler chips, darker under it, and on its
 * faces the streaks and grime of the wall. */
float3 ultraStone(float3 c, float3 p, float3 n, float over, float pixel) {
  c = uGreyer(c, 0.25) * 0.80;
  if (n.y > 0.5) {
    /* Tops are washed by the rain and stay paler, so a building's outline
     * reads from above. */
    c *= 1.06 * 0.84 + 0.22 * valueNoise(p.xz * 5.0 + 3.0) +
         0.10 * (ultraLayer(p.xz, 23.0, 7.0, pixel) - 0.5);
    /* Lichen and stains in patches each of its own size and shape, gathered
     * along some stretches of stone and nearly gone from others. */
    float pick;
    float gather = smoothstep(0.35, 0.75, valueNoise(p.xz * 1.6 + 41.0));
    float spot = ultraBlobs(p.xz, 9.0, 0.15 + 0.55 * gather, 0.15, 5.0, pixel, pick);
    c = lerp(c, c * (pick > 0.6 ? float3(0.80, 0.88, 0.64) : float3(0.55, 0.55, 0.52)),
             spot * 0.55);
  } else if (n.y < -0.5) {
    c *= 0.55;
  } else {
    float facing;
    float2 f = uFaceAt(p, n, facing);
    c *= 0.82 + 0.22 * valueNoise(f * float2(9.0, 5.0) + facing * 3.0);
    float drip = smoothstep(0.45, 0.90, lerp(0.5, valueNoise(float2(f.x * 14.0, over * 3.0) + facing * 7.0),
                                             saturate(1.0 - pixel * 12.0)));
    c *= 1.0 - 0.25 * drip;
    float pick;
    float chip = ultraDots(f, 28.0, 0.25, 0.22, facing * 5.0, pixel, pick);
    c = lerp(c, uGreyer(c, 0.4) * 1.25, chip * 0.6 * step(0.5, pick));
    /* Grime gathered at the foot of a parapet's inner face, on the roof. */
    float onRoof = over - 1.0;
    if (onRoof > -0.01 && onRoof < 0.2) {
      c *= lerp(0.58, 1.0, smoothstep(0.0, 0.06, onRoof));
    }
  }
  if (over > 1.05) {
    /* A chimney's cap, black with soot. */
    c *= 0.40;
  }
  return c;
}

/* The top of a wall or a coping, over its stone's look: big coping stones
 * laid along it, each its own tone; cushions of moss and tufts of grass
 * rooted in the joints, more in damp stretches some squares long; dark damp
 * patches where rain lies, which are wet; and the stone paler or darker over
 * several squares, so a long run of wall is not the same all along. Every
 * change is in proportion to the stone's colour, so a remembered wall stays
 * as dim as it was built. */
float3 ultraWallTop(float3 c, float2 q, float pixel, out float wet) {
  /* How bright the stone is against the palette's stone: moss and grass on
   * it are as much brighter or darker against their own colours. */
  float dim = clamp(lumaOf(c) / uPalette[SCENE3D_PALI_STONE].w, 0.0, 1.6);
  float broad = ultraBroad(q, 113.0);
  c *= 0.86 + 0.28 * broad;
  /* Coping stones, a third of a square each way, every other row half a
   * stone along. */
  float2 block = q * 3.0;
  float2 width = max(fwidth(block), 1e-4);
  block.x += 0.5 * fmod(floor(block.y) + 64.0, 2.0);
  float2 cell = floor(block);
  float2 within = frac(block);
  float show = saturate(1.0 - max(width.x, width.y) * 2.5);
  c *= lerp(1.0, 0.88 + 0.22 * hash21(cell + 307.0), show);
  float2 toEdge = min(within, 1.0 - within);
  float2 inJoint = 1.0 - smoothstep(0.04 - width, 0.04 + width, toEdge);
  c *= 1.0 - 0.35 * max(inJoint.x, inJoint.y) * show;
  /* Moss and grass where it is damp. */
  float damp = smoothstep(0.45, 0.72, broad * 0.6 + valueNoise(q * 1.4 + 5.0) * 0.4);
  float pick;
  float cushion = ultraBlobs(q, 6.0, 0.25 + 0.55 * damp, 0.16, 17.0, pixel, pick);
  float3 green = pick > 0.6 ? PAL(SCENE3D_PALI_GRASS_DRY) : PAL(SCENE3D_PALI_MOSS);
  green *= (0.8 + 0.35 * pick) * dim;
  /* Each patch broken up inside and at its edge, so it reads as moss
   * growing over the stone and not as a painted spot. */
  float mottle = smoothstep(0.30, 0.70, ultraLayer(q, 17.0, 71.0, pixel));
  c = lerp(c, green, cushion * (0.35 + 0.45 * mottle));
  float tuft = ultraBlobs(q, 15.0, 0.5 * damp, 0.14, 41.0, pixel, pick);
  c = lerp(c, PAL(SCENE3D_PALI_GRASS_SHADE) * dim, tuft * (0.25 + 0.35 * mottle));
  /* Rain lying in hollows. */
  float lie = valueNoise(q * 2.7 + 23.0) * 0.7 + valueNoise(q * 7.3 + 1.0) * 0.3;
  wet = smoothstep(0.74, 0.76 + pixel * 2.0, lie) * 0.8;
  c *= 1.0 - 0.30 * smoothstep(0.60, 0.74, lie);
  c = lerp(c, c * float3(0.55, 0.57, 0.60), wet);
  return c;
}

/* A flat roof: felt laid in strips, dull and grey with gravel on it,
 * stained in broad patches, with dark puddles where the water lies and dirt
 * blown up against its parapets. wet is how much of it is a puddle. */
float3 ultraFlatRoof(float3 c, float3 p, uint rims, float pixel, out float wet) {
  float2 q = p.xz;
  /* A pale roof weathers darker than a dark one. */
  c = uGreyer(c, 0.25) * (1.10 - 0.36 * lumaOf(c));
  c *= 0.86 + 0.22 * valueNoise(q * 3.1 + 5.0) +
       0.14 * (ultraLayer(q, 40.0, 3.0, pixel) - 0.5) +
       0.10 * (ultraLayer(q, 110.0, 9.0, pixel) - 0.5);
  float pick;
  float grit = ultraDots(q, 70.0, 0.5, 0.25, 2.0, pixel, pick);
  c *= lerp(1.0, pick > 0.5 ? 1.25 : 0.70, grit);
  /* The strips' laps. */
  float v = q.y * 3.0;
  float toSeam = abs(v - floor(v + 0.5)) / 3.0;
  float seam = (1.0 - smoothstep(0.004, 0.004 + pixel * 1.5, toSeam)) *
               saturate(1.0 - pixel * 40.0);
  c *= 1.0 - 0.28 * seam;
  /* Stains, a little green. */
  float stain = smoothstep(0.52, 0.80, valueNoise(q * 1.7 + 41.0) * 0.7 +
                                           ultraLayer(q, 5.0, 13.0, pixel) * 0.3);
  c = lerp(c, lumaOf(c) * float3(0.84, 0.88, 0.70) * 0.80, stain * 0.6);
  /* Dirt against the parapets. */
  float2 s = q - floor(q);
  float toRim = 1.0;
  if ((rims & 1u) != 0u) toRim = min(toRim, s.x - U_B_ROOF_RIM);
  if ((rims & 2u) != 0u) toRim = min(toRim, 1.0 - U_B_ROOF_RIM - s.x);
  if ((rims & 4u) != 0u) toRim = min(toRim, s.y - U_B_ROOF_RIM);
  if ((rims & 8u) != 0u) toRim = min(toRim, 1.0 - U_B_ROOF_RIM - s.y);
  float drift = 1.0 - smoothstep(0.0, 0.07 + 0.08 * valueNoise(q * 7.0 + 3.0),
                                 max(toRim, 0.0));
  c = lerp(c, uGreyer(c, 0.2) * float3(0.56, 0.52, 0.44), drift * 0.85);
  /* Moss and a tuft or two rooted in that dirt, and each roof of a row a
   * little paler or darker. */
  float rootPick;
  float rooted = ultraBlobs(q, 8.0, 0.45, 0.16, 59.0, pixel, rootPick) * drift;
  float dim = clamp(lumaOf(c) / uPalette[SCENE3D_PALI_ROOF_FELT].w, 0.0, 1.6);
  c = lerp(c, (rootPick > 0.6 ? PAL(SCENE3D_PALI_GRASS_DRY) : PAL(SCENE3D_PALI_MOSS)) *
                  0.8 * dim,
           rooted * 0.8);
  c *= 0.90 + 0.20 * ultraBroad(q, 131.0);
  /* Puddles. */
  float lie = valueNoise(q * 2.3 + 17.0) * 0.7 + valueNoise(q * 6.1 + 3.0) * 0.3;
  wet = smoothstep(0.70, 0.72 + pixel * 2.0, lie);
  float rim = smoothstep(0.58, 0.66, lie) * (1.0 - wet);
  c *= 1.0 - 0.25 * rim;
  c = lerp(c, c * float3(0.55, 0.57, 0.62), wet);
  return c;
}

/* A pitched roof: tiles in rows up the slope, each its own tone, a few
 * slipped dark or new; the shadow of each row on the one below, lichen
 * spots, moss towards the eaves and on the slope that looks north, which
 * stays wet, and dirt washed down to the eaves. up is the height over the
 * eaves. */
float3 ultraTiles(float3 c, float3 p, float3 n, float up, float pixel) {
  c = uGreyer(c, 0.18) * 0.86;
  if (n.y < 0.3 || n.y > 0.97) {
    /* A lip, the ridge's cap. */
    return c * (0.80 + 0.18 * valueNoise(p.xz * 13.0 + p.y * 5.0));
  }
  float along = abs(n.x) > abs(n.z) ? p.z : p.x;
  float2 t = float2(along / 0.055, up / 0.030);
  float row = floor(t.y);
  t.x += 0.5 * (row - 2.0 * floor(row * 0.5));
  float2 cell = floor(t);
  float2 within = t - cell;
  float show = saturate(1.6 - pixel / 0.030 * 1.3);
  float h1 = hash21(cell + 501.0);
  float h2 = hash21(cell + float2(77.0, 13.0));
  float3 tile = c * (0.80 + 0.30 * h1);
  if (h2 < 0.07) {
    tile *= 0.58;
  } else if (h2 > 0.95) {
    tile *= float3(1.12, 1.0, 0.92);
  }
  float2 soft = float2(pixel / 0.055, pixel / 0.030) * 1.2 + 1e-4;
  float lap = smoothstep(0.16 - soft.y, 0.16 + soft.y, within.y);
  float gap = smoothstep(0.03 - soft.x, 0.03 + soft.x, min(within.x, 1.0 - within.x));
  tile *= lerp(0.62, 1.0, lap) * lerp(0.78, 1.0, gap);
  c = lerp(c * 0.90, tile, show);
  float pick;
  float lichen = ultraDots(float2(along, up * 3.0), 18.0, 0.30, 0.30, 9.0, pixel, pick);
  c = lerp(c, lumaOf(c) * float3(1.20, 1.18, 0.88) * 1.15, lichen * 0.55 * step(0.4, pick));
  float mossy = smoothstep(0.45, 0.75, valueNoise(float2(along, up * 4.0) * 5.0 + 3.0)) *
                ((n.z < -0.2 ? 0.8 : 0.25) + (1.0 - smoothstep(0.0, 0.08, up)) * 0.5);
  c = lerp(c, lumaOf(c) * float3(0.70, 0.92, 0.50) * 0.85, saturate(mossy) * 0.6);
  c *= lerp(0.72, 1.0, smoothstep(0.0, 0.10, up));
  return c;
}

/* The look of a building's part at a point, from its colour as built. wet
 * is how much of it lies under standing water. */
/* A building's face in the material the skin chooses (uMaterials[0].x):
 * brick, or render where the builder says so; render; or plain, its colour
 * as it is. */
float3 ultraWallFace(float3 c, float2 f, float over, float facing,
                     float pixel, bool render) {
  if (uMaterials[0].x > 1.5) {
    return c;
  }
  return render || uMaterials[0].x > 0.5
             ? ultraRender(c, f, over, facing, pixel)
             : ultraBrick(c, float2(f.x, over), facing, pixel);
}

float3 ultraBuildingLook(float3 c, uint part, bool render, float3 p, float3 n,
                         float over, float pixel, out float wet) {
  wet = 0.0;
  float3 rgb = c;
  if (part == U_PART_CORE || part == U_PART_RUBBLE) {
    /* Broken brick and mortar: lumps of many tones, flecks of mortar and of
     * brick's red, and pale dust settled on what faces up. No soot: the
     * fire that guts a house does not reach a wall knocked down by a
     * shell. */
    float facing;
    float2 f = abs(n.y) > 0.6 ? p.xz : uFaceAt(p, n, facing);
    if (abs(n.y) > 0.6) {
      facing = 5.0;
    }
    float lumps = valueNoise(f * 11.0 + facing * 3.0) * 0.6 +
                  ultraLayer(f, 37.0, facing, pixel) * 0.4;
    rgb = c * (0.74 + 0.42 * lumps);
    float pick;
    float fleck = ultraDots(f, 46.0, 0.45, 0.24, facing * 7.0, pixel, pick);
    float3 mortar = uGreyer(c, 0.8) * float3(1.12, 1.08, 1.0);
    rgb = lerp(rgb, pick > 0.5 ? mortar : c * float3(1.10, 0.86, 0.78),
               fleck * 0.55);
    float dust = saturate(n.y) * (part == U_PART_RUBBLE ? 0.38 : 0.26) *
                 (0.6 + 0.4 * valueNoise(f * 5.0 + 9.0));
    rgb = lerp(rgb, lumaOf(c) * float3(1.30, 1.22, 1.08), dust);
    return uGreyer(rgb, U_B_FACE_GREY) * U_B_FACE_LEVEL;
  }
  if (part >= U_PART_ROOF) {
    rgb = uMaterials[0].z > 0.5 ? c
                                : ultraFlatRoof(c, p, part - U_PART_ROOF, pixel,
                                                wet);
  } else if (part == U_PART_TILES) {
    rgb = uMaterials[0].y > 0.5 ? c : ultraTiles(c, p, n, over - 1.0, pixel);
  } else if (part == U_PART_TOP || part == U_PART_STONE) {
    rgb = uMaterials[0].w > 0.5 ? c : ultraStone(c, p, n, over, pixel);
    if (part == U_PART_TOP && n.y > 0.5 && uMaterials[0].w < 0.5) {
      rgb = ultraWallTop(rgb, p.xz, pixel, wet);
    }
  } else if (part == U_PART_GLASS) {
    float sill = over < U_B_HIGH_SILL - 0.02 ? U_B_LOW_SILL : U_B_HIGH_SILL;
    float facing;
    float2 f = uFaceAt(p, n, facing);
    float dirt = (1.0 - smoothstep(0.0, 0.07, over - sill)) * 0.7 +
                 smoothstep(0.55, 0.85, valueNoise(f * 18.0 + facing * 5.0)) * 0.35;
    rgb = uGreyer(c, 0.3) * 0.72;
    rgb = lerp(rgb, lumaOf(c) * float3(1.45, 1.35, 1.15), saturate(dirt) * 0.45);
  } else if (part == U_PART_FRAME) {
    float facing;
    float2 f = uFaceAt(p, n, facing);
    rgb = uGreyer(c, 0.35) * (0.70 + 0.18 * valueNoise(f * 30.0 + facing));
  } else if (part == U_PART_DOOR) {
    float facing;
    float2 f = uFaceAt(p, n, facing);
    float grain = lerp(0.5, valueNoise(float2(f.x * 90.0, over * 4.0) + facing * 3.0),
                       saturate(1.0 - pixel * 60.0));
    rgb = uGreyer(c, 0.2) * (0.72 + 0.22 * grain);
    rgb *= lerp(0.65, 1.0, smoothstep(0.0, 0.10, over));
  } else if (part == U_PART_KIT) {
    float3 d = p * float3(9.0, 7.0, 9.0);
    float rust = smoothstep(0.5, 0.8, valueNoise(d.xz + d.y));
    rgb = uGreyer(c, 0.2) * (0.70 + 0.20 * valueNoise(d.xz * 0.5 + d.y + 3.0));
    rgb = lerp(rgb, lumaOf(rgb) * float3(1.30, 0.88, 0.62), rust * 0.45);
  } else if (abs(n.y) < 0.5) {
    /* A face: brick or render, then the weather on it. */
    float facing;
    float2 f = uFaceAt(p, n, facing);
    if (part == U_PART_WALL && over > 1.0 &&
        abs(facing < 2.5 ? p.x - floor(p.x + 0.5) : p.z - floor(p.z + 0.5)) > 0.01) {
      /* A chimney, black with soot towards its top. */
      rgb = ultraWallFace(c, f, over, facing, pixel, render) *
            lerp(0.85, 0.30, smoothstep(1.05, 1.36, over));
    } else {
      rgb = ultraWallFace(c, f, over, facing, pixel, render);
      if (part == U_PART_WRECK) {
        /* Scorched by the fire that gutted it. */
        float soot = smoothstep(0.30, 0.70, valueNoise(f * float2(3.0, 2.5) + facing * 9.0) * 0.7 +
                                                ultraLayer(f, 9.0, facing, pixel) * 0.3);
        rgb = uGreyer(rgb, 0.25) * lerp(0.72, 0.25, soot);
      } else if (part == U_PART_BREACH) {
        /* The wall's own brick and weather, with a little scorching from
         * the blast in patches, and dust from the break settled low on it. */
        rgb = ultraWeather(rgb, p, f, over, facing, n, pixel, false);
        float soot = smoothstep(0.58, 0.82, valueNoise(f * float2(4.0, 3.0) + facing * 9.0) * 0.7 +
                                                ultraLayer(f, 9.0, facing, pixel) * 0.3);
        rgb *= lerp(1.0, 0.62, soot);
        float dust = (1.0 - smoothstep(0.0, 0.22, over)) *
                     (0.5 + 0.5 * valueNoise(f * 7.0 + facing));
        rgb = lerp(rgb, lumaOf(rgb) * float3(1.25, 1.18, 1.05), dust * 0.30);
      } else {
        rgb = ultraWeather(rgb, p, f, over, facing, n, pixel,
                           part == U_PART_WALL && over < 1.0);
      }
    }
  } else {
    rgb = c * 0.8;
  }
  bool face = part == U_PART_WALL || part == U_PART_FORT ||
              part == U_PART_WRECK || part == U_PART_BREACH;
  return uGreyer(rgb, face ? U_B_FACE_GREY : U_B_GREY) *
         (face ? U_B_FACE_LEVEL : U_B_LEVEL);
}

/* How much of light i reaches p past the walls that stop it: 1 where none
 * stands between them, 0 behind one, softening where the way between only
 * clips the corner of a wall, by how far of it runs inside. Each wall is a
 * box from far below the ground to its top, a little smaller than its
 * squares so that a wall's own face is outside it, and stops nothing inside
 * itself. */
float blastPast(int i, float3 p, float3 light) {
  int walls = int(uBlastColour[i].w + 0.5);
  float3 d = light - p;
  float span = length(d);
  float3 way = step(0.0, d) * 2.0 - 1.0;
  float3 inv = way / max(abs(d), 1e-5);
  float pass = 1.0;
  for (int k = 0; k < walls && k < 4; k++) {
    float4 box = uBlastWall[i * 4 + k];
    float3 lo = float3(box.x + 0.02, -64.0, box.y + 0.02);
    float3 hi = float3(box.z - 0.02, uBlastTop[i][k] - 0.02, box.w - 0.02);
    float3 t0 = (lo - p) * inv;
    float3 t1 = (hi - p) * inv;
    float3 tIn = min(t0, t1);
    float3 tOut = max(t0, t1);
    float first = max(max(tIn.x, tIn.y), tIn.z);
    float enter = max(first, 0.0);
    float leave = min(min(tOut.x, tOut.y), min(tOut.z, 1.0));
    /* A point inside a box is part of what stands there, a step of broken
       wall or a sill, and is not stopped by it. */
    if (first > 0.0) {
      pass *= 1.0 - saturate((leave - enter) * span * 5.0);
    }
  }
  return pass;
}

/* The light from blasts: what the lights uBlastAt names add to
 * a surface at p turned to n, as a multiple of its colour. Each fades with
 * distance and to nothing at its reach, and stops at the walls between
 * (blastPast). wrap lets light round onto faces turned a little away, as it
 * passes into smoke. */
float3 blastLight(float3 p, float3 n, float wrap) {
  float3 sum = float3(0.0, 0.0, 0.0);
  int count = int(uBlast.x + 0.5);
  for (int i = 0; i < count && i < 8; i++) {
    float3 to = uBlastAt[i].xyz - p;
    float near2 = dot(to, to);
    float reach = uBlastAt[i].w;
    float part = near2 / max(reach * reach, 1e-4);
    if (part >= 1.0) {
      continue;
    }
    float window = 1.0 - part * part;
    float along = sqrt(near2);
    float facing = saturate((dot(n, to / max(along, 1e-4)) + wrap) /
                            (1.0 + wrap));
    if (facing <= 0.0) {
      continue;
    }
    facing *= blastPast(i, p + n * 0.03, uBlastAt[i].xyz);
    sum += uBlastColour[i].rgb * (facing * window * window /
                                  (1.0 + 4.0 * near2));
  }
  return sum;
}

/* High quality's light from blasts, the plain form: the first four of the
 * same lights on a surface at p turned to n, fading with distance and to
 * nothing at each one's reach as blastLight's do, with no walls looked for
 * and nothing left out by a test, so that it costs the same few sums
 * whatever is near. */
float3 blastLightPlain(float3 p, float3 n) {
  float3 sum = float3(0.0, 0.0, 0.0);
  int count = int(uBlast.x + 0.5);
  for (int i = 0; i < count && i < 4; i++) {
    float3 to = uBlastAt[i].xyz - p;
    float near2 = dot(to, to);
    float reach = uBlastAt[i].w;
    float part = saturate(near2 / max(reach * reach, 1e-4));
    float window = 1.0 - part * part;
    float facing = saturate(dot(n, to) * rsqrt(max(near2, 1e-8)));
    sum += uBlastColour[i].rgb * (facing * window * window /
                                  (1.0 + 4.0 * near2));
  }
  return sum;
}

/* The same lights seen in a smooth surface turned to n, such as water: a
 * glint of each where the eye's line bounces towards it. */
float3 blastShine(float3 p, float3 n, float3 toEye, float power) {
  float3 sum = float3(0.0, 0.0, 0.0);
  float3 bounced = reflect(-toEye, n);
  int count = int(uBlast.x + 0.5);
  for (int i = 0; i < count && i < 8; i++) {
    float3 to = uBlastAt[i].xyz - p;
    float near2 = dot(to, to);
    float reach = uBlastAt[i].w * 1.6;
    float part = near2 / max(reach * reach, 1e-4);
    if (part >= 1.0) {
      continue;
    }
    float window = 1.0 - part * part;
    float towards = saturate(dot(bounced, to * rsqrt(max(near2, 1e-8))));
    if (towards <= 0.0) {
      continue;
    }
    sum += uBlastColour[i].rgb *
           (pow(max(towards, 1e-4), power) * window * window * 2.0 /
            (1.0 + near2)) * blastPast(i, p, uBlastAt[i].xyz);
  }
  return sum;
}

/* Smooth noise in three layers, 0..1, for the billows of a soft lobe. */
float softNoise(float2 p) {
  return valueNoise(p) * 0.55 + valueNoise(p * 2.03 + 17.1) * 0.30 +
         valueNoise(p * 4.07 + 31.7) * 0.15;
}

/* Ultra quality's soft lobe of smoke or fire (Soft lobes in
 * scene3d_models.h) at a pixel: corner is the point across and up the lobe
 * in its radii and the radius, carried what its tag carries. A round body
 * whose edge billows by a noise laid in the lobe's own plane, so it keeps
 * to the lobe, and churns slowly with the time, the lumps rising. Smoke is
 * shaded as a ball: lit on the sun's side, darker underneath, and glowing
 * where a blast's light is in or behind it. Fire glows, hottest at its
 * heart. Where uBlast.y says so, it fades out as it comes to anything solid
 * behind it, so no hard line shows where it meets the ground or a wall.
 * Returns the colour and alpha, before haze. */
float4 softLobe(float4 colour, float3 corner, float carried, float3 p,
                float viewDistance, float2 pixel, float3 toEye) {
  bool glow = carried > 3.5;
  float seed = glow ? carried - 4.0 : carried;
  float2 at = corner.xy;
  float d = length(at);
#ifdef SCENE3D_LOBES_ALONE
  /* Nothing of the lobe shows past its radius, or behind what is solid: the
   * two fades below are nothing there, and what they would fade is not
   * worked out. */
  if (d >= 1.0 || abs(uSolid.SampleLevel(uSolidSampler, pixel * uBlast.zw,
                                         0.0).r) <= viewDistance) {
    discard;
  }
#endif
  float time = uShadow.z;
  float churn = time * (glow ? 0.80 : 0.30);
  float2 lay = at * 1.7 + float2(seed * 37.0, seed * 11.0);
  float n = softNoise(lay + float2(churn * 0.35, -churn));
  float fine = valueNoise(at * 4.6 + float2(seed * 53.0, -churn * 1.8));
  /* The body: full in the middle, its edge pushed in and out by the
   * billows, nothing past the lobe's radius. */
  float edge = d + (n - 0.5) * 0.60 + (fine - 0.5) * 0.14;
  float body = (1.0 - smoothstep(0.28, 0.96, edge)) *
               (1.0 - smoothstep(0.80, 1.0, d));
  body *= lerp(0.78, 1.0, n);

  /* A ball's way out of the picture, the billows tipping it. */
  float3 right = float3(toEye.z, 0.0, -toEye.x);
  float wide = length(right);
  right = wide < 1e-4 ? float3(1.0, 0.0, 0.0) : right / wide;
  float3 up = cross(toEye, right);
  float bulge = sqrt(saturate(1.0 - d * d));
  float2 tip = (float2(n, fine) - 0.5) * 0.9;
  float3 ball = normalize(right * (at.x + tip.x) + up * (at.y + tip.y) +
                           toEye * (bulge + 0.35));

  float3 rgb;
  if (glow) {
    /* Fire: hotter at its heart and in the thick of the billows. */
    float hot = 1.0 - smoothstep(0.0, 0.85, edge);
    rgb = colour.rgb * uSky.w * lerp(0.55, 1.30, hot) * (0.80 + 0.45 * fine);
    body = saturate(body * 1.08);
  } else {
    float3 l = -uLightDir.xyz;
    float sunSide = saturate(dot(ball, l) * 0.55 + 0.50);
    float under = saturate(ball.y * 0.5 + 0.5);
    float3 sky = uAmbient.rgb * lerp(0.62, 1.15, under);
    float3 sunColour = uLightColour.rgb * float3(1.06, 1.0, 0.90);
    /* In the shade of a building or a tree the sun's share is lost, read
     * round the lobe's middle, the same for the whole lobe, so that a lobe
     * half in shade is half lit and no edge of shadow crosses it. */
    float3 middle = p - (right * at.x + up * at.y) * corner.z;
    float reachOut = corner.z * 0.45;
    float shaded = sunAt(middle + float3(reachOut, 0.0, 0.0)) +
                   sunAt(middle - float3(reachOut, 0.0, 0.0)) +
                   sunAt(middle + float3(0.0, 0.0, reachOut)) +
                   sunAt(middle - float3(0.0, 0.0, reachOut));
    float sun = lerp(1.0, shaded * 0.25, saturate(uShadow.x));
    rgb = colour.rgb * (sky + sunColour * sunSide * 0.95 * lerp(0.12, 1.0, sun));
    /* Thin smoke at the edge lets more light through than its middle. */
    rgb *= lerp(1.08, 0.92, body);
    if (uBlast.x > 0.5) {
      rgb += colour.rgb * blastLight(p, ball, 0.8) * 1.6;
    }
  }

  float alpha = colour.a * body;
  if (uBlast.y > 0.5) {
    /* The solid picture's distance at this pixel, as far along the way the
     * eye looks as viewDistance is; a thinned tree's is written less than
     * nothing. Faded over most of a radius in front of it. */
#ifdef SCENE3D_LOBES_ALONE
    float solid = abs(uSolid.SampleLevel(uSolidSampler, pixel * uBlast.zw,
                                         0.0).r);
#else
    float solid = abs(uSolid.SampleLevel(uSolidSampler, pixel * uBlast.zw,
                                         0.0).a);
#endif
    float span = max(corner.z * 0.75, 0.03);
    alpha *= smoothstep(0.0, 1.0, saturate((solid - viewDistance) / span));
  }
  return float4(rgb, alpha);
}

/* For the line along the edges of the map's squares on a paved field: the
 * paving's joints as the built-in look lays them above, two rows of slabs to a
 * square and every other row half a slab along. x is how much of the point is
 * in a joint that runs along a square's edge, y how much in one that runs
 * across a square's middle, and z how much of the joints shows at all, as the
 * pattern fades to its average far off. across is how much of a square a
 * pixel covers. The joints lie every half square one way and every quarter
 * the other, so the one nearest a square's edge is the one on it. */
float3 pavingJointsAt(float2 p, float2 across) {
  float2 slab = p * 2.0;
  float2 width = max(across * 2.0, 1e-4);
  slab.x += 0.5 * fmod(floor(slab.y) + 64.0, 2.0);
  float2 within = frac(slab);
  float2 toEdge = min(within, 1.0 - within);
  float2 inJoint = 1.0 - smoothstep(0.03 - width, 0.03 + width, toEdge);
  float2 off = abs(frac(p + 0.5) - 0.5);
  float2 onEdge = float2(off.x < 0.125 ? 1.0 : 0.0, off.y < 0.25 ? 1.0 : 0.0);
  return float3(max(inJoint.x * onEdge.x, inJoint.y * onEdge.y),
                max(inJoint.x * (1.0 - onEdge.x), inJoint.y * (1.0 - onEdge.y)),
                saturate(1.0 - max(width.x, width.y) * 2.2));
}

/* Built a second time with SCENE3D_DISTANCE_TARGET defined (kScene3dFragDistance
 * in scene3d_shaders.inc), for ultra quality: that one also writes the alpha,
 * the distance, as a full float into a second image (Scene3dGpuTarget.distance),
 * which the pass that finds creases reads, and the scene's alpha is only half
 * a float. Without the define there is no second image. */
#if defined(SCENE3D_DISTANCE_TARGET) || defined(SCENE3D_LOBES_ALONE)
#define SCENE3D_SHADE shadeFragment
#else
#define SCENE3D_SHADE main
#endif

float4 SCENE3D_SHADE(FragmentInput input) : SV_Target0 {
#ifdef SCENE3D_LOBES_ALONE
  /* What every vertex of a lobe says: its material (SCENE3D_MATERIAL_SOFT_PLACED),
   * no texture, no painted ground and no crater filling. */
  input.tag.x = 21.0;
  input.uv = float2(-1.0, -1.0);
  input.ground = float2(0.0, 0.0);
  input.extra = float2(0.0, 0.0);
  input.floodLayer = float4(0.0, 0.0, 0.0, 0.0);
#endif
  /* How the point in the world changes across a pixel, for a skin's images
   * on painted ground: taken first, while every pixel takes it. */
  float3 posAcross = ddx(input.worldPos);
  float3 posDown = ddy(input.worldPos);
  /* And the point in the model's own space, for ultra quality's wear. */
  float3 localAcross = ddx(input.local);
  float3 localDown = ddy(input.local);
  /* Outside the window the picture is kept to, nothing at all. A surface is
     judged by where the line of sight through it (in the shadow map, the
     light's) meets level ground, which is where the camera looking down on
     the window fits its squares to the picture: so the window is the same
     part of the picture for water below that level and a roof above it. */
  if (uWindow.z > uWindow.x) {
    float2 seen = floodSeenAt(input.worldPos, 0.0);
    if (seen.x < uWindow.x || seen.y < uWindow.y || seen.x >= uWindow.z ||
        seen.y >= uWindow.w) {
      discard;
    }
  }
  /* A vertex's colour is 0..1. With multisampling a pixel only partly
   * covered by a triangle is shaded at its middle, which may lie well
   * outside a thin one, a blade of grass or a stalk, where the colour is
   * carried on past its corners to far below nothing or far over white: it
   * is held to what a corner can have. */
  input.colour = saturate(input.colour);

  /* A tree's pixel thinned round a tank or a builder, as uFade.y says: in
   * the shadow map round where it stands, in the picture along the line
   * from it to the eye. */
  float thin = 0.0;
  /* And how much of a tree over the player's own tank is a tinge of its
   * colour rather than the cut trees' grey (uFade.y -2). */
  float tinge = 0.0;
  if (uFade.x > 0.5 && input.tag.x > -0.5) {
    float named = floor(input.tag.x + 0.5);
    if ((named > 8.5 && named < 9.5) || (named > 12.5 && named < 13.5) ||
        (named > 14.5 && named < 15.5)) {
      thin = uFade.y > 1.5 ? thinnedAt(input.worldPos.xz)
                           : cutAt(input.worldPos);
    }
  }
  /* What a pass into the cut mask writes, once the pixel has passed the
   * same tests of its image's alpha as the solid picture's: a pixel the
   * picture leaves out writes nothing there either. */
  bool toMask = false;
  float4 maskOut = float4(0.0, 0.0, 0.0, 0.0);
  if (uFade.y < -4.5) {
    if (uFade.y > -5.5) {
      /* Into the cut mask: a pixel of a wall or the ground, never of a tree
       * or the small things on the ground, in front of a silhouette. */
      float named = input.tag.x > -0.5 ? floor(input.tag.x + 0.5) : -1.0;
      if ((named > 8.5 && named < 9.5) || (named > 12.5 && named < 13.5) ||
          named > 14.5 || wallAt(input.worldPos) <= 0.0) {
        discard;
      }
      toMask = true;
      maskOut = float4(0.0, 1.0, 0.0, 1.0);
    } else {
      /* A tank or a builder drawn again where a wall hides it. */
      float4 cut = uSolid.Load(int3(int2(input.pixelPos.xy), 0));
      if (cut.r < 0.5 || cut.a < 0.5) {
        discard;
      }
      thin = 0.0;
    }
  } else if (uFade.y < -2.5) {
    /* The cut mask: r a tank's or a builder's silhouette, g a cut tree's or
     * a wall's pixel in front of it, b which colour its line is, and a 1
     * where that pixel in front is a wall's. */
    toMask = true;
    if (uFade.y > -3.5) {
      maskOut = float4(1.0, 0.0, uFade.z, 0.0);
    } else {
      if (thin <= 0.0) {
        discard;
      }
      maskOut = float4(0.0, 1.0, 0.0, 0.0);
    }
  } else if (uFade.y < -0.5) {
    float4 cut = uSolid.Load(int3(int2(input.pixelPos.xy), 0));
    bool tank = cut.r > 0.5;
    if (thin <= 0.0 || tank != (uFade.y < -1.5)) {
      discard;
    }
    /* Solid outside a silhouette, see-through all the way inside one. */
    thin = tank ? 1.0 : 0.0;
    /* Over the player's own tank (b a quarter, SCENE3D_CUT_SELF), a tree
     * between it and the eye is drawn as a tinge of its own colour in place
     * of the cut trees' grey, as much of it as the vertex shader's
     * occluderAt says it is such a tree (extra.y, with how much of it shows
     * in extra.x). */
    if (tank && cut.b > 0.125 && cut.b < 0.375) {
      tinge = saturate(input.extra.y);
    }
  } else if (uFade.y < 0.5) {
    if (thin > 0.0) {
      discard;
    }
  } else if (uFade.y < 1.5) {
    if (thin <= 0.0) {
      discard;
    }
  } else if (thin > 0.2) {
    discard;
  }

  /* The miniature look's painted ground names the kinds round it in its texture
   * coordinates; the look below works from its colour as it was built. */
  float4 rawColour = input.colour;
  bool ultraLook = uRich.y > 0.5 && input.ground.x < -1.5 &&
                   input.ground.y > ULTRA_OWN_STEP - 0.5;
  uint ultraSlots = 0u;
  uint ultraOwn = 0u;
  if (ultraLook) {
    uint high = (uint)(input.ground.y + 0.5);
    ultraSlots = (uint)(-input.ground.x - 2.0 + 0.5) | ((high & 4095u) << 15);
    ultraOwn = (high >> 12) - 1u;
  }
  /* How wet and how much standing water the miniature look's ground is. */
  float ultraPool = 0.0;
  /* How remembered the ground under the pixel is, 0 in sight to 1, for
   * the miniature look, which tones down its detail there. */
  float forgotten = 0.0;

  if (uLit.x > 0.5 && !toMask) {
    /* Remembered ground: the vertex colour loses some of its colour and is
     * darkened, a little towards blue, before any texture, so a tile sheet's
     * own colours are only darkened. Changed where it comes in, as the
     * ground builder's colour was, for everything below that reads it. */
    float4 litHere = uLitMap.SampleLevel(uLitSampler,
                                         input.worldPos.xz / 256.0, 0.0);
    float part = rememberedAt(litHere);
    if (part > 0.0 && uRich.y > 0.5) {
      forgotten = part;
      input.colour.rgb = ultraForget(input.colour.rgb, part);
    } else if (part > 0.0) {
      float3 rgb = input.colour.rgb;
      float grey = dot(rgb, float3(0.30, 0.59, 0.11));
      rgb = grey + (rgb - grey) * (1.0 - uLit.z * part);
      input.colour.rgb = rgb * lerp(float3(1.0, 1.0, 1.0), uLitTint.rgb, part);
    }
    /* The front of the light coming into sight: brighter, a touch warm,
     * fading behind it. */
    float glow = uLit.w < 1.5 ? (1.0 - litHere.b) * uLit.w : 0.0;
    if (glow > 0.0) {
      input.colour.rgb = lerp(input.colour.rgb * (1.0 + glow),
                              float3(1.0, 0.95, 0.82), glow * 0.12);
    }
  }
  float4 colour = input.colour;
  /* How the coordinates change across a pixel, for the smeared samples
   * below, taken here where every pixel of the triangle takes them. */
  float2 uvAcross = ddx(input.uv);
  float2 uvDown = ddy(input.uv);
  /* SCENE3D_UV_NONE is -1; a real coordinate is never below 0. */
  if (input.uv.x > -0.5) {
    float4 texel = uTexture.Sample(uSampler, input.uv);
    if (input.extra.y > 0.0 && dot(input.smear, input.smear) > 0.0) {
      /* A textured track running fast: the texture goes over to its average
       * along the way it runs as its blur grows, as the built-in links go
       * over to one grey. */
      float4 sum = float4(0.0, 0.0, 0.0, 0.0);
      [unroll] for (int i = 0; i < 8; i++) {
        float along = (float(i) + 0.5) / 8.0 - 0.5;
        sum += uTexture.SampleGrad(uSampler, input.uv + input.smear * along,
                                   uvAcross, uvDown);
      }
      texel = lerp(texel, sum / 8.0, saturate(input.extra.y));
    }
    /* A skin file's image whose alpha cuts the part out (Image alpha in
     * scene3d_types.h). */
    if (texel.a < input.imageCut) {
      discard;
    }
    colour *= texel;
  }
  if (colour.a < uParams.z) {
    discard;
  }
  if (toMask) {
    return maskOut;
  }
  if (input.floodLayer.z > 0.5 && input.floodLayer.z < 2.5) {
    /* Round a crater filling with water, the ground as it was or the ground
     * as it is now, one at each point and never both, here and in the
     * shadow map alike. With no crater playing there, as it is now. Ground
     * marked to be drawn always (3) is never left out. */
    bool was = uFloodInfo.x > 0.5 && floodWasHere(input.worldPos);
    if (input.floodLayer.z > 1.5 ? !was : was) {
      discard;
    }
  }
  /* The surface's own colour, before any pattern: what ultra quality tells
   * a model's metal from its paint by. */
  float3 surfaceColour = colour.rgb;

  float normalLength = length(input.normal);
  float material = floor(normalLength + 0.5);
  if (input.tag.x > -0.5) {
    /* The material is named in the tag. */
    material = floor(input.tag.x + 0.5);
  }
#ifdef SCENE3D_MEASURE_MATERIAL
  /* Only for measuring how long a browser takes to make the shader ready
   * when it draws one material alone: every surface is drawn as material
   * SCENE3D_MEASURE_MATERIAL (SCENE3D_MATERIAL_* of scene3d_types.h), so
   * the code for the others is left out. Such a build draws the scene
   * wrongly and is never shipped. */
  material = float(SCENE3D_MEASURE_MATERIAL);
#endif
#ifdef SCENE3D_LOBES_ALONE
  /* As the tag says, but as a fixed number, which every compiler then leaves
   * the other materials out for. */
  material = 21.0;
#endif
#if defined(SCENE3D_SPLIT_REST) || defined(SCENE3D_SPLIT_WATER) || \
    defined(SCENE3D_SPLIT_WHITE)
  /* One of Metal's three (see the top of the file): only its own materials'
   * pixels are drawn. */
  {
    bool splitWater = material > 1.5 && material < 2.5;
    bool splitWhite = (material > 11.5 && material < 12.5) ||
                      (material > 17.5 && material < 18.5);
#if defined(SCENE3D_SPLIT_REST)
    /* Kept for the shadow map, which this one draws alone: there a pixel
     * of water is only its depth, and its own code is not missed. */
    if ((splitWater || splitWhite) && uShadowMapSize.y < 0.5) {
      discard;
    }
#elif defined(SCENE3D_SPLIT_WATER)
    if (!splitWater) {
      discard;
    }
    material = 2.0;
#else
    if (!splitWhite) {
      discard;
    }
    material = 18.0;
#endif
  }
#endif
  float3 normal = normalLength > 0.001 ? input.normal / normalLength
                                       : float3(0.0, 1.0, 0.0);
  float3 toCamera = uCameraPos.xyz - input.worldPos;
  float distance = length(toCamera);
  /* How much of a square one pixel covers here: patterns finer than a pixel
   * fade to their average so they do not crawl. */
  float2 across = fwidth(input.worldPos.xz);
  float pixel = max(max(across.x, across.y), fwidth(input.worldPos.y));
  if (uRich.y > 0.5 && material > 15.5 && material < 16.5 &&
      !ultraTuftKept(input.uv.y, distance)) {
    discard;
  }

  /* A skin's image for painted ground: what it draws, and how much of the
   * built-in pattern is left, all of it where there is no image. */
  float3 groundImage = float3(1.0, 1.0, 1.0);
  float builtIn = 1.0;
  if (input.ground.x < -1.5 && !ultraLook) {
    if (input.ground.y < -1.5) {
      /* One surface: SCENE3D_GROUND_ONE_U and _V, the top edge's height
       * after 2 and SCENE3D_GROUND_TOP_BIAS, 64. */
      uint code = (uint)(-input.ground.x - 2.0 + 0.5);
      uint surface = code & 31u;
      float layer = groundLayerOf(surface);
      if (layer >= 0.0) {
        groundImage = groundOne(layer, groundScaleOf(surface),
                                input.worldPos, normal, posAcross, posDown,
                                code >= 32u, -input.ground.y - 66.0);
        builtIn = 0.0;
      }
    } else {
      float4 blend = groundBlend(input.ground, input.worldPos, posAcross,
                                 posDown);
      groundImage = blend.rgb;
      builtIn = blend.a;
    }
  }
  /* The miniature look's buildings: which part of one a pixel is (U_PART_*), 0
   * for none, and how high it is over the building's foot. Only where no
   * skin's image or tile sheet draws it. */
  uint buildingPart = 0u;
  float buildingOver = 0.0;
  /* How much of its weathering a building shows: all of it, but for a skin's
   * piece that carries less after its part, from 0.02 for nearly all to 0.4
   * for none (U_PART_LESS in scene3d_ground.c); what the tag picks up as it
   * is carried across a face stays under 0.02. */
  float buildingAmount = 1.0;
  float buildingWet = 0.0;
  if (uRich.y > 0.5 && input.tag.x < -0.5 && input.uv.x < -0.5 &&
      builtIn > 0.5 && !ultraLook) {
    /* A part's number comes with 1024 added, which keeps it clear of what
     * water and the ground beside it carry in the same place (how far a
     * point of water is from land, how high a bank stands over the
     * water). */
    if (input.tag.y > 1000.0) {
      float code = input.tag.y - 1024.0;
      float storey = floor(code / U_PART_STEP);
      buildingPart = (uint)(code - storey * U_PART_STEP + 0.5);
      buildingAmount = 1.0 - saturate((code - storey * U_PART_STEP -
                                        float(buildingPart) - 0.02) / 0.38);
      buildingOver = input.worldPos.y - storey * 0.125;
    } else if (abs(input.tag.y) < 0.5 && material > 3.5 && material < 4.5 &&
               abs(normal.y) < 0.3) {
      buildingPart = U_PART_WRECK;
      buildingOver = input.worldPos.y;
    }
  }
  /* Whether the image is in the colour already. */
  bool imageDrawn = false;
  /* Ultra quality's water and white water come out already lit. */
  bool waterDone = false;
  /* How wet the ground is just above the water, in the miniature look, 0..1. */
  float shoreWet = 0.0;

  /* The normal the light is worked out from. Ground leans further than it
   * is built, so a gentle slope is lit like a steeper one. */
  float3 lightNormal = normal;
  if (material > 15.5 && material < 16.5) {
    lightNormal = normalize(normal + float3(0.0, 1.6, 0.0));
  }

  if ((material > 2.5 && material < 3.5) ||
      (material > 4.5 && material < 5.5)) {
    /* Ground, and swamp, which is ground with mud and reeds on it. How much
     * of a swamp a place is comes in the length of the normal of a vertex
     * that names its material, 1 for none to 2 for all, and runs from a
     * swamp into the squares beside it, so no line shows where one square
     * ends. A vertex whose material is its normal's length is all one or
     * the other. */
    float wet = material > 4.5 ? 1.0 : 0.0;
    if (input.tag.x > -0.5) {
      wet = saturate(normalLength - 1.0);
      wet = wet * wet * (3.0 - 2.0 * wet);
    }
    if (ultraLook) {
      /* Swamp is among the kinds below. */
      wet = 0.0;
    }
    if (uDirtDark.w > 0.5 && input.tag.y < -1.5 && input.tag.y > -3.5) {
      /* A river's bed of dirt: each sixteenth of a square, as a 2D tile's
       * pixel, is the bed's own brown or its dark, with a fleck here and
       * there. The dark lies in blotches, blocky as the pixels are, and
       * there is more of it the deeper the bed lies, so the light dirt by
       * the banks goes down into dark silt in the channel. Finer than a
       * pixel, the cells give way to what they average to. */
      float2 cell = floor(input.worldPos.xz * 16.0);
      float2 jitter = floor(float2(hash21(cell + 311.0),
                                   hash21(cell + 517.0)) * 3.0) - 1.0;
      float blot = hash21(floor((cell + jitter) / 5.0) + 91.0) * 0.6 +
                   hash21(floor((cell + jitter * 2.0) / 13.0) + 37.0) * 0.4;
      /* A river's bed's depth (uDeep.z): these numbers are for a bed 0.22
       * deep, with the dark coming in by 0.2. */
      float under = saturate((uDeep.w - input.worldPos.y) /
                             (uDeep.z * (0.2 / 0.22)));
      float darkShare = saturate(smoothstep(0.3, 0.7, blot) * 0.7 + 0.08 +
                                 under * 0.35);
      /* What the dark and the fleck multiply the vertex's colour by: each
       * against the bed's own colour there, the river's or the deep sea's
       * as much as the place is its, no more than 4 times it. */
      float3 bedOwn = lerp(uDirtBed.rgb, uDirtSeaBed.rgb,
                           saturate(-input.tag.y - 2.0));
      float3 bedHas = step(0.004, bedOwn);
      float3 darkBy = lerp(float3(1.0, 1.0, 1.0),
                           min(uDirtDark.rgb / max(bedOwn, 0.004), 4.0),
                           bedHas);
      float3 speckBy = lerp(float3(1.0, 1.0, 1.0),
                            min(uDirtSpeck.rgb / max(bedOwn, 0.004), 4.0),
                            bedHas);
      float3 dirt = hash21(cell + 7.0) < darkShare ? darkBy
                                                    : float3(1.0, 1.0, 1.0);
      float speckShare = 0.05;
      if (hash21(cell + 123.0) < speckShare) {
        dirt = speckBy;
      }
      float3 average = lerp(lerp(float3(1.0, 1.0, 1.0), darkBy, darkShare),
                            speckBy, speckShare);
      dirt = lerp(dirt, average, saturate((pixel * 16.0 - 0.6) / 0.8));
      /* The bank over the water, and the first 0.04 under it, is wet and
       * dark, so neither the sunlit strip between the land's edge and the
       * water nor the thinnest water reads as a pale line. */
      dirt *= lerp(1.0, uWater.z,
                   saturate((input.worldPos.y - uDeep.w + 0.04) / 0.05));
      if (uWater.w > 0.5) {
        /* BankSteps: the bed goes down in steps, each darker than the one
         * above, their edges ragged by the sixteenth of a square as a
         * blocky skin's ground pixels are, with a dark line where one drops to the
         * next. */
        float down = saturate((uDeep.w - input.worldPos.y) / uDeep.z) *
                     uWater.w;
        float stair = floor(down + (hash21(cell + 733.0) - 0.5) * 0.7);
        stair = clamp(stair, 0.0, uWater.w);
        dirt *= 1.0 - 0.55 * stair / uWater.w;
        float lip = frac(down);
        float edgeWidth = max(fwidth(down) * 1.5, 0.02);
        dirt *= lerp(1.0, 0.82, (1.0 - smoothstep(0.0, edgeWidth, lip)) *
                                    saturate(1.0 - pixel * 16.0));
      }
      colour.rgb *= dirt;
    }
    float3 bare0 = colour.rgb;
    /* A soft mottle and a finer grain. */
    float broad = valueNoise(input.worldPos.xz * 1.9);
    /* The grain is only worked out where it is coarser than a pixel. */
    float fine = 0.5;
    float grain = saturate(1.0 - pixel * 14.0);
    if (grain > 0.0) {
      fine = lerp(0.5, valueNoise(input.worldPos.xz * 11.0), grain);
    }
    colour.rgb *= 0.90 + 0.13 * broad + 0.09 * fine;

    /* Close to, grass shows tufts: a few darker and paler flecks to a
     * square, gone before they would be smaller than a pixel. */
    float closeBy = saturate(1.0 - pixel * 45.0);
    if (closeBy > 0.0 && colour.g > colour.r * 1.15 &&
        colour.g > colour.b * 1.25) {
      float2 grid = input.worldPos.xz * 7.0;
      float2 cell = floor(grid);
      float pick = hash21(cell);
      float2 at = float2(hash21(cell + 17.0), hash21(cell + 43.0)) * 0.6 + 0.2;
      float2 from = (frac(grid) - at) * float2(1.0, 1.8);
      float tuft = 1.0 - smoothstep(0.06, 0.17, length(from));
      float tone = pick > 0.65 ? 1.17 : 0.82;
      colour.rgb *= lerp(1.0, tone, tuft * closeBy * step(0.30, pick));
    }

    if (wet > 0.004) {
      /* Swamp: wet ground a tank drives over, not water. Dark mud with
       * tussocks of reed standing in it and, here and there, a small dull
       * puddle the colour of the mud itself, which nobody could take for a
       * river. The puddles lie wherever a slow noise runs high, so they
       * ignore the squares' edges. */
      float2 p = input.worldPos.xz;
      float lie = valueNoise(p * SCENE3D_SWAMP_PUDDLE_A_SCALE + SCENE3D_SWAMP_PUDDLE_A_SEED) *
                      SCENE3D_SWAMP_PUDDLE_A_SHARE +
                  valueNoise(p * SCENE3D_SWAMP_PUDDLE_B_SCALE) * SCENE3D_SWAMP_PUDDLE_B_SHARE;
      float pool = smoothstep(SCENE3D_SWAMP_PUDDLE_FROM, SCENE3D_SWAMP_PUDDLE_TO, lie);
      float mudFine = valueNoise(p * 11.0);
      mudFine = lerp(0.5, mudFine, saturate(1.0 - pixel * 14.0));
      float mudBroad = valueNoise(p * 1.3 + 7.0);
      /* The mud has a dull purple cast, so a swamp is told from the grass
       * round it at a glance. The cast keeps the ground's own brightness, so
       * remembered swamp stays as dim as its square. */
      float bareBright = dot(bare0, float3(0.30, 0.50, 0.20));
      float3 muddy = lerp(bare0, float3(1.12, 0.76, 1.16) * bareBright, 0.75);
      float3 mud = muddy * (0.80 + 0.20 * mudFine + 0.16 * mudBroad);
      /* Tussocks: a clump in most cells of a grid, each off centre, fading
       * to the average of mud and reed before they are finer than a pixel. */
      float2 reedGrid = p * 4.0;
      float2 reedCell = floor(reedGrid);
      float reedPick = hash21(reedCell + 71.0);
      float2 reedAt = float2(hash21(reedCell + 5.0), hash21(reedCell + 23.0)) *
                          0.5 + 0.25;
      float clump = 1.0 - smoothstep(0.13, 0.26, length(frac(reedGrid) - reedAt));
      clump *= step(0.30, reedPick);
      float sharp = saturate(1.0 - pixel * 9.0);
      float3 reed = bare0 * float3(0.66, 1.06, 0.50) * (0.85 + 0.3 * reedPick);
      mud = lerp(mud, reed, lerp(0.16, clump, sharp) * (1.0 - pool));
      float time = uShadow.z;
      float ripple = valueNoise(p * 5.0 + float2(time * 0.2, -time * 0.15));
      /* The puddle takes the mud's own colour, darker and a little greyer,
       * so remembered swamp dims with the rest of its square. */
      float3 puddle = muddy * float3(0.50, 0.60, 0.62) * (0.9 + 0.2 * ripple);
      float rim = smoothstep(SCENE3D_SWAMP_PUDDLE_RIM, SCENE3D_SWAMP_PUDDLE_FROM, lie) *
                  (1.0 - pool);
      float3 marsh = lerp(mud * (1.0 - 0.18 * rim), puddle, pool);
      colour.rgb = lerp(colour.rgb, marsh, wet);
    }

    float2 ultraBump = float2(0.0, 0.0);
    if (ultraLook) {
      /* The miniature look: the look of the kinds of ground round the point, in
       * place of the mottle, the tufts and the swamp above, kept as the
       * shade and tint on the built colour were. */
      float3 look = ultraGroundLook(input.worldPos.xz, ultraSlots, ultraOwn, pixel,
                                    wet, ultraPool, ultraBump);
      if (input.tag.y > 0.5) {
        /* A beach or bank, where the builder says how far the point stands
         * over the water beside it: a sea's beach is pale sand up to a
         * wandering line, with a darker line of wrack along its top; a
         * river's bank is mud and gravel, narrower. */
        float seaSide = saturate((input.tag.y - 3.0) * 0.5);
        float above = input.tag.y - 1.5 - 4.0 * seaSide;
        float2 p = input.worldPos.xz;
        float sandTop = lerp(0.045, 0.13, seaSide);
        float beach = 0.0;
        if (above < sandTop + 0.05) {
          sandTop += (valueNoise(p * 1.7 + 61.0) - 0.5) * lerp(0.03, 0.07, seaSide);
          beach = 1.0 - smoothstep(sandTop - 0.025, sandTop + 0.015, above);
        }
        if (beach > 0.0) {
          float3 sand = PAL(SCENE3D_PALI_SAND) *
                        (0.93 + 0.12 * valueNoise(p * 2.1 + 3.0)) *
                        (0.95 + 0.10 * ultraLayer(p, 23.0, 5.0, pixel));
          float pick;
          float shell = ultraDots(p, 34.0, 0.35, 0.25, 4.0, pixel, pick);
          sand = lerp(sand, palMix(PAL(SCENE3D_PALI_STONE), PAL(SCENE3D_PALI_FLOWER_PALE), pick),
                      shell * 0.5);
          float wrack = exp(-abs(above - sandTop + 0.012) / 0.008) *
                        smoothstep(0.35, 0.6, valueNoise(p * 3.1 + 17.0)) *
                        saturate(1.0 - pixel * 8.0);
          sand *= 1.0 - 0.35 * wrack;
          sand = ultraBeachNear(sand, p, above, sandTop, pixel);
          float3 mud = PALS(SCENE3D_PALS_SOIL_11) *
                       (0.88 + 0.24 * valueNoise(p * 3.7 + 8.0));
          float gravel = ultraDots(p, 26.0, 0.45, 0.30, 15.0, pixel, pick);
          mud = lerp(mud, palMix(PALS(SCENE3D_PALS_STONE_07), PAL(SCENE3D_PALI_STONE_LIGHT), pick),
                     gravel * 0.6);
          look = lerp(look, lerp(mud, sand, seaSide), beach);
        }
      }
      /* A water square's bed keeps the colours the builder gives it by
       * depth. */
      float3 ownBase = ultraBaseOf(ultraOwn, false);
      /* How remembered the builder made the square, 0 in the game's view,
       * which draws every square live and remembers it by the lit map. */
      float built = 0.0;
      colour.rgb = ultraRemembered(
          ultraOwn == U_KIND_WATER ? look * min(rawColour.rgb / ownBase, 1.6)
                                   : ultraAsBuilt(look, rawColour.rgb, ownBase, built),
          input.worldPos.xz);
      forgotten = max(forgotten, built);
    }

    if (builtIn < 1.0) {
      /* A skin's image in place of the mottle, the tufts and the swamp, for
       * its share of the ground; what is left is the built-in look. The
       * tints of height and slope below go over both. */
      colour.rgb = bare0 * groundImage + colour.rgb * builtIn;
      imageDrawn = true;
    }

    /* Height: level ground at 0 keeps its colour, higher ground dries out
     * to a pale olive and then goes to grey stone. The tints keep the
     * colour's own brightness so remembered ground stays dim. */
    float height = input.worldPos.y + (broad - 0.5) * 0.5;
    float bright = dot(colour.rgb, float3(0.30, 0.50, 0.20));
    float dry = smoothstep(1.0, 4.0, height) * (1.0 - wet);
    float stone = smoothstep(4.4, 7.0, height) * (1.0 - wet);
    colour.rgb = lerp(colour.rgb, float3(1.14, 1.16, 0.72) * bright, 0.32 * dry);
    colour.rgb = lerp(colour.rgb, float3(1.04, 1.02, 0.98) * bright * 1.12,
                      0.75 * stone);

    /* Slope: steep ground shows bare earth and is darker. */
    float slope = 1.0 - normal.y;
    float bare = smoothstep(0.05, 0.20, slope);
    colour.rgb = lerp(colour.rgb, float3(1.10, 0.92, 0.70) * bright, 0.55 * bare);
    colour.rgb *= 1.0 - 0.14 * saturate(slope * 2.2);

    /* Contours: a faint dark line every four height units, set between the
     * whole units so that level ground never lies on one. */
    float units = input.worldPos.y * 8.0;
    /* Never nothing: level ground has no change from pixel to pixel, and a
     * smoothstep between two equal edges is undefined. */
    float spread = max(fwidth(units), 1e-4);
    float toLine = abs(frac((units - 2.5) / 4.0 + 0.5) - 0.5) * 4.0;
    float contour = 1.0 - smoothstep(0.6 * spread, 1.6 * spread, toLine);
    contour *= saturate(slope * 60.0) * saturate(1.0 - spread * 0.6);
    colour.rgb *= 1.0 - 0.20 * contour;

    /* The wet band along a shore, where the frame draws one and the builder
     * says how far the point stands over the water: never on swamp, which
     * is wet all over, and on nothing but ground. */
    float shoreBand = 0.0;
    if (uRich.w > 0.0 && input.tag.x > -0.5 && input.tag.y > 0.5 &&
        input.tag.y < 8.0) {
      shoreBand = shoreBandWet(input.worldPos.xz, input.tag.y) * (1.0 - wet);
    }
    if (shoreBand > 0.0 && uRich.y < 0.5) {
      /* Darker and a little richer, as wet earth is; a strength over 1
       * darkens it further. */
      float bright = lumaOf(colour.rgb);
      float3 richer = bright + (colour.rgb - bright) * 1.25;
      shoreWet = shoreBand * saturate(uRich.w);
      colour.rgb = lerp(colour.rgb,
                        max(richer, 0.0) * lerp(0.62, 0.46, saturate(uRich.w - 1.0)),
                        shoreWet);
    }

    if (uRich.y > 0.5) {
      /* The miniature look: the bank just above the water (its surface lies at
       * SCENE3D_RIVER_LEVEL, a tenth under level ground) and the bed under
       * it are wet, darker and a little richer, the wet line wandering. */
      float wetTop = -0.050 + (valueNoise(input.worldPos.xz * 3.3) - 0.5) * 0.020;
      shoreWet = (1.0 - smoothstep(wetTop - 0.012, wetTop + 0.004,
                                   input.worldPos.y)) *
                 smoothstep(-0.60, -0.40, input.worldPos.y) * (1.0 - wet);
      if (ultraLook && input.tag.y > 0.5) {
        /* Where the builder says how far the point stands over the water
         * beside it, the wet band follows that water at any height, and is
         * wider on a sea's beach, where the waves run further up. */
        float seaSide = saturate((input.tag.y - 3.0) * 0.5);
        float above = input.tag.y - 1.5 - 4.0 * seaSide;
        float wetLine = wetTop + 0.10 + lerp(0.0, 0.025, seaSide) +
                        seaSide * ultraWashed(input.worldPos.xz);
        shoreWet = (1.0 - smoothstep(wetLine - 0.012, wetLine + 0.004, above)) *
                   smoothstep(-0.50, -0.30, above) * (1.0 - wet);
      }
      /* And the band a skin of this look asks for (ShoreBand On). */
      shoreWet = max(shoreWet, shoreBand * saturate(uRich.w));
      float bright = lumaOf(colour.rgb);
      float3 richer = bright + (colour.rgb - bright) * 1.25;
      colour.rgb = lerp(colour.rgb, max(richer, 0.0) * 0.62, shoreWet);
    }

    lightNormal = normalize(float3(normal.x * 1.7, normal.y, normal.z * 1.7));
    if (ultraLook) {
      /* Remembered ground keeps little of its fine relief. */
      ultraBump *= 1.0 - 0.7 * forgotten;
      lightNormal = normalize(lightNormal + float3(ultraBump.x, 0.0, ultraBump.y));
    }
  } else if (material > 5.5 && material < 6.5 && builtIn > 0.5) {
    /* Rock: level beds that wander a little, and darker cracks down it. A
     * skin's image stands in for them, as for the masonry and paving
     * below. */
    float2 p = abs(normal.x) > abs(normal.z) ? input.worldPos.zy
                                             : input.worldPos.xy;
    float show = saturate(1.0 - pixel * 9.0);
    float wander = valueNoise(p * float2(1.3, 0.7)) * 0.30;
    float beds = valueNoise(float2(p.x * 0.8, (p.y + wander) * 7.5));
    float lumps = valueNoise(p * 2.3 + 9.1);
    float crack = smoothstep(0.64, 0.74, valueNoise(p * float2(5.5, 1.6) + 17.0));
    colour.rgb *= 0.80 + 0.30 * lerp(0.5, beds, show) + 0.12 * (lumps - 0.5);
    colour.rgb *= 1.0 - 0.28 * crack * show;
    if (uRich.y > 0.5 && input.uv.x < -0.5 && input.tag.x > -0.5 &&
        input.tag.y > 0.5) {
      /* The miniature look's rock by the water, where the builder says how far
       * it stands over the water beside it: dark and wet, a little green,
       * up to where the waves reach, higher on the sea, with white water
       * lapping round it at the waterline. */
      float seaSide = saturate((input.tag.y - 3.0) * 0.5);
      float above = input.tag.y - 1.5 - 4.0 * seaSide;
      float time = uShadow.z;
      float2 at = input.worldPos.xz;
      float reach = lerp(0.02, 0.045, seaSide) + (valueNoise(at * 4.3) - 0.5) * 0.02;
      float wetRock = 1.0 - smoothstep(reach - 0.012, reach + 0.008, above);
      colour.rgb = lerp(colour.rgb, colour.rgb * float3(0.58, 0.62, 0.55), wetRock);
      shoreWet = max(shoreWet, wetRock);
      float lap = (valueNoise(at * 3.0 + float2(time * 0.55, -time * 0.4)) - 0.5) *
                  lerp(0.02, 0.05, seaSide);
      float collar = exp(-abs(above - lap - 0.006) / lerp(0.006, 0.014, seaSide)) *
                     lerp(0.45, 0.9, seaSide) *
                     (0.6 + 0.4 * valueNoise(at * 11.0 + time * 0.3)) *
                     (1.0 - smoothstep(14.0, 26.0, distance));
      colour.rgb = lerp(colour.rgb, uFoam.rgb * 0.92, saturate(collar));
    }
  } else if (buildingPart != 0u) {
    /* A remembered building keeps only half of its weathering. */
    float3 plainBuilding = colour.rgb;
    colour.rgb = ultraBuildingLook(colour.rgb, buildingPart, material < 1.5,
                                   input.worldPos, normal, buildingOver, pixel,
                                   buildingWet);
    /* And a skin's piece only as much of it as the skin says. */
    colour.rgb = lerp(colour.rgb, plainBuilding,
                      max(0.5 * forgotten, 1.0 - buildingAmount));
  } else if (ultraLook && normal.y > 0.5 &&
             ((material > 3.5 && material < 4.5) ||
              (material > 0.5 && material < 1.5))) {
    /* The miniature look: a road's asphalt, or a bridge's deck or kerb. */
    bool asphalt = material > 3.5;
    float3 look = asphalt
                      ? (uMaterials[1].x > 0.5
                             ? PAL(SCENE3D_PALI_ASPHALT)
                             : ultraRoadLook(input.worldPos.xz, ultraSlots,
                                             pixel))
                      : (uMaterials[1].z > 0.5
                             ? PAL(SCENE3D_PALI_WOOD_PALE)
                             : ultraDeckLook(input.worldPos.xz, ultraOwn,
                                             pixel));
    float built = 0.0;
    colour.rgb = ultraRemembered(
        ultraAsBuilt(look, rawColour.rgb, ultraBaseOf(ultraOwn, asphalt), built),
        input.worldPos.xz);
    forgotten = max(forgotten, built);
  } else if (material > 3.5 && material < 4.5 && builtIn > 0.5) {
    if (abs(normal.y) < 0.5) {
      /* Masonry: courses of bricks, every other course half a brick along. */
      float along = abs(normal.x) > 0.5 ? input.worldPos.z : input.worldPos.x;
      float2 brick = float2(along * 5.0, input.worldPos.y * 10.0);
      float2 width = max(fwidth(brick), 1e-4);
      brick.x += 0.5 * fmod(floor(brick.y) + 64.0, 2.0);
      float2 cell = floor(brick);
      float2 within = frac(brick);
      float2 toEdge = min(within, 1.0 - within);
      float2 joint = float2(0.045, 0.085);
      float2 solid = smoothstep(joint - width, joint + width, toEdge);
      float face = 0.93 + 0.14 * hash21(cell);
      float pattern = lerp(0.70, face, solid.x * solid.y);
      float show = saturate(1.0 - max(width.x, width.y) * 1.3);
      colour.rgb *= lerp(0.94, pattern, show);
    } else {
      float fine = valueNoise(input.worldPos.xz * 9.0);
      colour.rgb *= 0.94 + 0.10 * lerp(0.5, fine, saturate(1.0 - pixel * 12.0));
    }
  } else if (material > 16.5 && material < 17.5 && builtIn > 0.5 &&
             uRich.y > 0.5 && normal.y > 0.5) {
    /* Paving in the miniature look, moved as the vertex's colour is moved from
     * the builder's own paving colour (kBuiltIn in scene3d_ground.c) by a
     * skin's paving colour and by remembered ground's dimming. */
    float2 tilt = float2(0.0, 0.0);
    float3 look = uMaterials[1].y > 0.5
                      ? PAL(SCENE3D_PALI_PAVING)
                      : ultraPavingLook(input.worldPos.xz, pixel, tilt);
    float3 builtPaving = float3(SCENE3D_PAL_BASE_PAVING) / 255.0;
    colour.rgb = look * clamp(colour.rgb / builtPaving, 0.0, 2.0);
    lightNormal = normalize(lightNormal +
                            float3(tilt.x, 0.0, tilt.y) * (1.0 - 0.7 * forgotten));
  } else if (material > 16.5 && material < 17.5 && builtIn > 0.5) {
    if (normal.y > 0.5) {
      /* Paving: two rows of slabs to a square, every other row half a slab
       * along, each slab a little paler or darker than the next, with a dark
       * joint between them. Squares are small whole numbers, so the slabs
       * are counted in integers. Finer than a pixel, it is its average. */
      float2 slab = input.worldPos.xz * 2.0;
      float2 width = max(fwidth(slab), 1e-4);
      slab.x += 0.5 * fmod(floor(slab.y) + 64.0, 2.0);
      float2 cell = floor(slab);
      float2 within = frac(slab);
      float2 toEdge = min(within, 1.0 - within);
      float2 joint = float2(0.03, 0.03);
      float2 solid = smoothstep(joint - width, joint + width, toEdge);
      float tone = 0.95 + 0.10 * hash21(cell);
      float pattern = lerp(0.76, tone, solid.x * solid.y);
      float show = saturate(1.0 - max(width.x, width.y) * 2.2);
      float fine = valueNoise(input.worldPos.xz * 9.0);
      colour.rgb *= lerp(0.972, pattern, show) *
                    (0.97 + 0.06 * lerp(0.5, fine, saturate(1.0 - pixel * 12.0)));
    }
#ifndef SCENE3D_SPLIT_REST
  } else if (material > 1.5 && material < 2.5 && uRich.x > 0.5) {
    /* Water at ultra quality: a moving surface of ripples over a swell,
     * lively on open sea and calm on rivers and in the shallows; the sky
     * reflected off it, more at a low angle, and the sun's glint broken up
     * by the ripples; under that, the water's own colour, a clear pale aqua
     * over the shallows deepening to blue-green, through which the bed
     * shows where it is shallow; and white water washing in and out along
     * the shore. The colour comes out lit and the light below is not
     * applied again. */
    float time = uShadow.z;
    float2 p = input.worldPos.xz;
    float3 toEye = toCamera / max(distance, 0.001);
    float3 lightWay = -uLightDir.xyz;
    float3 sunWay = uSunWay.w > 0.5 ? uSunWay.xyz : lightWay;
    float3 sunColour = uLightColour.rgb * float3(1.06, 1.0, 0.90);
    bool solid = input.uv.x > -0.5 || input.colour.a > 0.998;
    float depth = solid ? 0.30
                        : input.colour.a * (254.0 / 255.0) * 0.70 - 0.10;
    /* Craters filling with water: the crater's own water is not there
     * until the front reaches it, and is as deep as the bed is under it
     * where the vertex shader has let it down; a narrow broken band of white
     * lies along the front and a ragged one where it pours in from water
     * that was there; the new water is choppy for a while, and its line
     * along the bank comes back as it settles. */
    float floodFoam = 0.0;
    float floodChop = 0.0;
    float floodShore = 1.0;
    bool flooding = false;
    if (uFloodInfo.x > 0.5 && !solid && input.floodLayer.w > 0.5) {
      float4 m = floodSample(p);
      float age = floodAgeAt(p, FLOOD_RAGGED);
      if (age < 0.0) {
        discard;
      }
      /* The ground under it: the river's bed, which is the crater's own, as
       * the ground builder shapes a crater. */
      depth = input.worldPos.y - (m.y + FLOOD_RIVER_LEVEL - depth);
      float bandTime = FLOOD_FOAM_TIME *
                       (0.4 + 1.2 * valueNoise(p * 9.0 + 3.1));
      float edge = (1.0 - smoothstep(0.0, bandTime, age)) * 0.5;
      /* Where it pours in from water that was there: brief, and broken
       * along the side, so that it is never a line along the square's
       * edge. */
      float lip = smoothstep(0.55, 0.95, m.z) *
                  (1.0 - smoothstep(0.1, 0.7, age)) *
                  smoothstep(0.35, 0.65, valueNoise(p * 5.0 + 1.9)) * 0.45;
      floodFoam = min(max(edge, lip), FLOOD_WHITE_MOST);
      /* Calm towards the water it pours in from, so that the chop has no
       * edge of its own there. */
      floodChop = (1.0 - smoothstep(FLOOD_CHOP_HOLD,
                                    FLOOD_CHOP_HOLD + FLOOD_CHOP_FADE, age)) *
                  (1.0 - saturate(m.z));
      floodShore = smoothstep(0.6, FLOOD_SETTLE, age);
      flooding = true;
    }
    float sea = seaShare(input.colour.rgb);
    /* The waterline wanders a little with the ripples, so that it is not
     * the straight line where the surface cuts the bank. */
    float wander = (valueNoise(p * 2.3 + float2(time * 0.21, -time * 0.17)) -
                    0.5) * 0.024 +
                   (valueNoise(p * 6.1 - float2(time * 0.33, time * 0.12)) -
                    0.5) * 0.010;
    float wet = depth + wander;
    float deep = smoothstep(0.0, 0.24, wet);
    /* How far the point lies from land, in squares, where the builder says
     * (tag.y, one more than that): a shore's shallows reach out wide over
     * the sea and less on a river, so a narrow river is clear across but
     * for a darker channel down its middle. open is how far into open water
     * it is, 0..1. */
    bool told = !solid && input.tag.y > 0.5;
    float fromLand = told ? input.tag.y - 1.0 : 4.0;
    float offShore = saturate(fromLand / lerp(1.4, 3.4, sea));
    float openWater = told ? smoothstep(0.25, 0.9, offShore) : smoothstep(0.10, 0.24, wet);
    if (told) {
      float outward = smoothstep(0.0, 1.0, offShore);
      deep = min(deep, outward + (1.0 - outward) * 0.38 * (1.0 - sea) *
                                     smoothstep(0.10, 0.20, wet));
      deep = max(deep, smoothstep(0.85, 1.0, offShore));
    }
    float calm = lerp(0.65, 1.0, sea) * lerp(0.45, 1.0, smoothstep(0.0, 0.18, wet));
    float rough;
    float2 slope = waterSlope(p, time, sea * openWater, calm,
                              pixel, rough);
    if (floodChop > 0.0) {
      float lostChop = 0.0;
      slope += (waterLayer(p, 3.7, float2(0.60, -0.80), float2(0.9, -0.7),
                           0.16, time, pixel, lostChop) +
                waterLayer(p, 8.9, float2(-0.28, 0.96), float2(-1.1, 0.8),
                           0.12, time, pixel, lostChop)) * floodChop;
      rough = saturate(rough + sqrt(lostChop) * floodChop / 0.10);
    }
    if (uWater.x < 1.0) {
      /* Less of the ripples and swell, to a flat surface. */
      slope *= uWater.x;
      rough *= uWater.x;
    }
    float3 n = normalize(float3(-slope.x, 1.0, -slope.y));

    float sun = 1.0;
    if (uShadow.x > 0.0 && lightWay.y > 0.0) {
      sun = 1.0 - uShadow.x * (1.0 - sunReaching(input.worldPos, normal, 0.0));
    }
    /* Seen into: the water's own colour lit from above, lighter where a
     * ripple leans to the light and darker where it leans away; far off it turns into the sea beyond
     * the map. */
    /* Past the shallows, the bed in banks, weed and channels. */
    float bedLift = 0.0;
    float bedShows = solid ? 0.0 : waterBedShows(p, fromLand, sea, bedLift);
    if (uWaterMore.x < 1.0) {
      bedShows *= uWaterMore.x;
      bedLift *= uWaterMore.x;
    }
    deep *= 1.0 - bedLift;
    float3 body = told ? waterShallows(colour.rgb, p, deep, pixel)
                       : waterBody(colour.rgb, deep);
    float3 bed = solid ? float3(1.0, 1.0, 1.0) : waterBed(p, bedShows, sea, pixel);
    if (uWaterMore.x < 1.0) {
      /* WaterBlotches: less of the sand ripples and the bed's patches, to
       * one colour. */
      body = lerp(waterBody(colour.rgb, deep), body, uWaterMore.x);
      bed = lerp(float3(1.0, 1.0, 1.0), bed, uWaterMore.x);
    }
    body *= bed;
    float3 skyLight = uAmbient.rgb *
                      lerp(float3(1.0, 1.0, 1.0),
                           uSky.rgb / max(lumaOf(uSky.rgb), 0.05), 0.15);
    float3 bodyLit = body * (skyLight * 1.05 + sunColour * 0.80 *
                             saturate(lightWay.y) * lerp(0.55, 1.0, sun)) *
                     clamp(1.0 + 3.5 * dot(-slope, lightWay.xz), 0.70, 1.35);
    float far = smoothstep(25.0, 70.0, distance) * sea;
    bodyLit = lerp(bodyLit, uFarSea.rgb, far);
    /* The bed's banks and reefs still show a while into that, near land
     * furthest, and are gone well before the sea beyond the map. */
    float bedFar = far * (1.0 - smoothstep(1.5, 4.0, fromLand) * 0.35) *
                   (1.0 - smoothstep(45.0, 90.0, distance));
    bodyLit *= lerp(float3(1.0, 1.0, 1.0),
                    bed * lerp(float3(1.0, 1.0, 1.0), float3(0.94, 1.04, 1.0), bedLift),
                    bedFar);
    if (uBlast.x > 0.5) {
      /* Light from blasts near by, into the water. */
      bodyLit += body * blastLight(input.worldPos, n, 0.3) * 0.6;
    }
    /* How much of the bed it hides: little in the shallows, nearly all of
     * it where deep. */
    float hides = solid ? 1.0 : 1.0 - exp(-max(wet, 0.0) * 9.0);
    /* Over a river's bed of dirt the water carries SCENE3D_BED_DIRT less
     * how much of it is the deep sea's (as below, at lower quality). */
    float riverShare = !solid && input.tag.y < -1.5
                           ? 1.0 - saturate(-input.tag.y - 2.0) : 0.0;
    if (!solid) {
      /* As much less as WaterOpacity says, and RiverOpacity for a river's
       * share: both 1 as built in. Past 0.93 a river's water goes solid
       * all the way to its banks. */
      hides = saturate(hides * lerp(uLitTint.w, uAbyss.w, riverShare));
      if (uAbyss.w > 1.0) {
        hides = lerp(hides, 1.0,
                     saturate((uAbyss.w - 1.0) / (1.0 / 0.93 - 1.0)) *
                         riverShare);
      }
    }
    /* Reflected: the sky, as much as Fresnel says, fading out right at the
     * waterline so that the edge is soft. */
    float3 bounced = reflect(-toEye, n);
    float3 mirrored = waterSkyAlong(bounced, uHorizon.rgb, uSky.rgb, sunWay,
                                    sunColour, uCameraPos.w);
    /* A soft reflection: the sky as the palette's muddy water gives it back,
     * with less of its colour. */
    mirrored = lerp(lumaOf(mirrored).xxx, mirrored,
                    PALN(SCENE3D_PALN_WATER_SKY_COLOUR));
    /* Water is scenery that mostly shows the sky: never less of it than the
     * palette says, even looked down into. */
    float fresnel = max(waterFresnel(n, toEye), PALN(SCENE3D_PALN_WATER_SKY)) *
                    (solid ? 1.0 : smoothstep(0.0, 0.05, wet));
    float a = fresnel + (1.0 - fresnel) * hides;
    float3 rgb = (mirrored * fresnel + bodyLit * hides * (1.0 - fresnel)) /
                 max(a, 1e-4);
    /* The sun's glint, added over whatever shows. */
    /* The glint runs towards the sun the sky draws; the light that falls
     * on the scene from higher up catches the ripples as well. */
    float glint = (waterGlint(n, toEye, sunWay, rough, p, time) +
                   (uSunWay.w > 0.5
                        ? 0.6 * waterGlint(n, toEye, lightWay, max(rough, 0.25),
                                           p + 7.3, time)
                        : 0.0)) * sun *
                  (solid ? 1.0 : smoothstep(0.0, 0.04, wet));
    glint *= PALN(SCENE3D_PALN_WATER_GLINT);
    if (uWater.x < 1.0) {
      glint *= uWater.x;
    }
    rgb += sunColour * glint / max(a, 0.05);
    a = saturate(a + glint * 0.5);
    if (uBlast.x > 0.5) {
      /* Blasts and gunfire near by, caught in the ripples. */
      float3 shine = blastShine(input.worldPos, n, toEye, 36.0) *
                     (solid ? 1.0 : smoothstep(0.0, 0.04, wet));
      float most = max(shine.r, max(shine.g, shine.b));
      rgb += shine / max(a, 0.05);
      a = saturate(a + most * 0.3);
    }
    float4 water = float4(rgb, a);

    /* Whitecaps: a few short broken flecks of white water on the crests of
     * open sea, drawn out across the wind and drifting with it, fading out
     * a little way off. The palette's WaterCaps says how strong they are,
     * and a dark sea takes less of them, so that white on it does not
     * glare. */
    float open = sea * (told ? smoothstep(0.35, 1.0, offShore)
                             : smoothstep(0.12, 0.24, wet));
    float capsStrength = PALN(SCENE3D_PALN_WATER_CAPS) *
                         lerp(0.45, 1.0, smoothstep(0.03, 0.30,
                                                    lumaOf(PAL(SCENE3D_PALI_SEA))));
    if (open > 0.0 && capsStrength > 0.0) {
      float2 streak = float2(p.x * 0.70 + p.y * 0.39, p.y * 3.4 - p.x * 1.8);
      float crest = valueNoise(streak * 1.1 + float2(time * 0.12, time * 0.05)) *
                    valueNoise(p * 0.29 - float2(time * 0.03, time * 0.05));
      /* Each streak broken up into ragged patches along its length. */
      float dashes = valueNoise(p * 1.9 + float2(time * 0.15, 5.0)) * 0.6 +
                     valueNoise(p * 4.7 - float2(time * 0.10, time * 0.08)) * 0.4;
      float caps = smoothstep(0.58, 0.80, crest) * smoothstep(0.32, 0.62, dashes) *
                   open * (1.0 - smoothstep(6.0, 15.0, distance));
      if (caps > 0.0) {
        float fleck = lerp(0.50, valueNoise(p * 9.0 + float2(time * 0.4, 0.0)),
                           saturate(1.0 - pixel * 6.0));
        float cover = saturate(caps * (0.15 + 1.0 * fleck)) * 0.55 * capsStrength;
        water = waterOver(water, foamLit(uFoam.rgb, n, sun, cover), cover);
      }
    }
    if (!solid && floodShore > 0.001) {
      /* Along the shore: a thin lace of white at the waterline, and waves
       * that run up the bank, a line of foam in front and a fading wash
       * behind, each place along the shore at its own point in the wave so
       * the line is not straight. Weaker on rivers. */
      float waveStart = valueNoise(p * 0.35) * 1.7 + valueNoise(p * 0.9 + 4.1) * 0.3;
      float cycle = frac(time * 0.16 + waveStart);
      float run = smoothstep(0.0, 0.55, cycle);
      float startAt = lerp(0.035, 0.085, sea);
      float front = lerp(startAt, -0.004, run);
      float strength = smoothstep(0.0, 0.08, cycle) *
                       (1.0 - smoothstep(0.50, 1.0, cycle)) *
                       lerp(0.45, 1.0, sea);
      float toFront = wet - front;
      float foamLine = exp(-abs(toFront) / 0.007) * (1.0 - 0.35 * run);
      float wash = smoothstep(0.0, 0.004, toFront) *
                   (1.0 - smoothstep(0.0, 0.040, toFront)) * 0.55;
      float lace = (1.0 - smoothstep(0.0, 0.016, wet)) * smoothstep(-0.03, 0.0, wet) *
                   lerp(0.55, 0.9, sea);
      /* Along a river's bed of dirt, as much as RiverEdge says. */
      float amount = saturate(max((foamLine + wash) * strength, lace)) *
                     floodShore * (1.0 - riverShare * (1.0 - uWater.y));
      if (told && sea > 0.0 && fromLand < 1.8) {
        /* On the sea, breakers rolling in over the shallows: a broken line
         * of white that forms out past the shelf, runs in to the beach and
         * dies there, each stretch of shore at its own point in it. */
        float roll = frac(time * 0.11 + waveStart * 0.7 + 0.37);
        float crestAt = lerp(1.6, 0.12, roll);
        float crest = exp(-abs(fromLand - crestAt) / 0.035) *
                      smoothstep(0.0, 0.18, roll) * (1.0 - smoothstep(0.70, 1.0, roll)) *
                      smoothstep(0.3, 0.7, valueNoise(p * 0.8 + 3.0)) * sea * 0.42;
        float behind = smoothstep(0.0, 0.04, fromLand - crestAt) *
                       (1.0 - smoothstep(0.04, 0.35, fromLand - crestAt)) *
                       smoothstep(0.0, 0.18, roll) * (1.0 - smoothstep(0.6, 1.0, roll)) *
                       sea * 0.16;
        amount = saturate(max(amount, crest + behind));
      }
      if (amount > 0.01) {
        /* foamCover leaves a few patches even at nothing at all. */
        float cover = foamCover(p, amount, 1.0, pixel) *
                      smoothstep(0.01, 0.08, amount) *
                      smoothstep(-0.02, 0.0, wet) *
                      (1.0 - smoothstep(14.0, 26.0, distance));
        water = waterOver(water, foamLit(uFoam.rgb, n, sun, cover), cover);
      }
      if (told && sea > 0.0 && fromLand < 3.2) {
        /* Streaks of foam drawn out downwind (west and a little north) from
         * the shore, its rocks and the breakers, drifting slowly with the
         * wind and thinning out away from land. */
        float2 q = float2(dot(p, float2(-0.95, -0.32)), dot(p, float2(0.32, -0.95)));
        float along = q.x - time * 0.06;
        /* Each streak wanders a little from side to side as it runs. */
        float sideways = q.y + (valueNoise(p * 0.8 + 21.0) - 0.5) * 0.7;
        float lines = valueNoise(float2(along * 0.9, sideways * 3.6) + 13.0);
        float broken = valueNoise(float2(along * 2.4, sideways * 9.0) + 3.0) * 0.55 +
                       valueNoise(p * 4.0 + 8.0) * 0.45;
        float trail = smoothstep(0.58, 0.80, lines) * smoothstep(0.38, 0.68, broken) *
                      (1.0 - smoothstep(0.2, 1.9, fromLand)) * sea;
        float cover = trail * 0.55 * saturate(1.0 - pixel * 6.0) *
                      (1.0 - smoothstep(30.0, 55.0, distance)) *
                      smoothstep(0.0, 0.05, wet);
        if (cover > 0.01) {
          float fleck = lerp(0.6, valueNoise(p * 11.0 + float2(time * 0.2, 0.0)),
                             saturate(1.0 - pixel * 8.0));
          cover = saturate(cover * (0.5 + 0.7 * fleck));
          water = waterOver(water, foamLit(uFoam.rgb, n, sun, cover), cover);
        }
      }
    }
    if (flooding) {
      /* The front and the pour, never more than FLOOD_WHITE_MOST of a
       * pixel. */
      float amount = min(floodFoam, FLOOD_WHITE_MOST);
      if (amount > 0.01) {
        float cover = foamCover(p, amount, 1.0, pixel) *
                      smoothstep(0.01, 0.08, amount);
        water = waterOver(water, foamLit(uFoam.rgb, n, sun, cover), cover);
      }
    }
    colour = water;
    normal = float3(0.0, 1.0, 0.0);
    lightNormal = normal;
    waterDone = true;
  } else if (material > 1.5 && material < 2.5) {
    /* Water: two sheets of ripples sliding over each other, a glint where
     * they pile up, and more of the sky's colour at a low angle. */
    float time = uShadow.z;
    float2 p = input.worldPos.xz;
    float slow = valueNoise(p * 1.6 + float2(time * 0.21, time * 0.15));
    float quick = 0.5;
    float fineness = saturate(1.0 - pixel * 6.0);
    if (fineness > 0.0) {
      quick = lerp(0.5, valueNoise(p * 4.3 + float2(-time * 0.34, time * 0.27)),
                   fineness);
    }
    float ripple = slow * 0.6 + quick * 0.4;
    float glint = smoothstep(0.66, 0.74, ripple) * saturate(1.0 - pixel * 4.0);
    float low = 1.0 - saturate(toCamera.y / max(distance, 0.001));
    /* The sun's glitter: where the level water would throw the sun at the
     * eye, the tops of the ripples flash brighter than white. */
    float3 halfway = normalize(toCamera / max(distance, 0.001) - uLightDir.xyz);
    /* Kept under white: any brighter, and the glow round it would join the
     * flashes into white patches on the water. */
    float sun = pow(saturate(halfway.y), 120.0) * glint * 0.45 * input.colour.b;
    if (uWater.x < 1.0) {
      /* Less of the ripples, glints and blotches, to none at all. */
      ripple = lerp(0.5, ripple, uWater.x);
      glint *= uWater.x;
      sun *= uWater.x;
    }
    /* What shades the water in soft patches and lays pale patches on it:
     * the ripples and their glints, less as WaterBlotches says. */
    bool blotchy = uWaterMore.x >= 1.0;
    float patches = lerp(0.5, ripple, uWaterMore.x);
    float paleGlint = glint * uWaterMore.x;
    float3 mirrored = lerp(uFogColour.rgb, uSky.rgb, 0.5 * saturate(1.0 - low));
    float open = 1.0; /* how far from a shore's shallows this water is */
    if (input.uv.x > -0.5 || input.colour.a > 0.998) {
      /* Solid water, as a tile sheet's is. */
      if (blotchy) {
        colour.rgb *= 0.90 + 0.20 * ripple;
        colour.rgb += 0.07 * glint + sun;
      } else {
        colour.rgb *= 0.90 + 0.20 * patches;
        colour.rgb += 0.07 * paleGlint + sun;
      }
      colour.rgb = lerp(colour.rgb, mirrored, 0.38 * low * low * low);
    } else {
      /* See-through water over its bed. The alpha is the depth:
       * SCENE3D_WATER_ALPHA in scene3d_types.h. Shallow water is pale and
       * clear, deep water keeps its colour and hides the bed, and foam
       * lies along the line where the bed comes up through the surface. */
      float depth = input.colour.a * (254.0 / 255.0) * 0.70 - 0.10;
      float deep = saturate(depth / 0.36);
      open = deep;
      /* Over a river's bed of dirt the water carries SCENE3D_BED_DIRT less
       * how much of it is the deep sea's: a river's share of it is as
       * clear as uAbyss.w says, and not paled over the shallows, so the
       * brown of its bed shows through. */
      float riverShare = input.tag.y < -1.5
                             ? 1.0 - saturate(-input.tag.y - 2.0) : 0.0;
      float3 pale = saturate(colour.rgb * float3(1.75, 1.42, 1.12));
      colour.rgb = lerp(pale, colour.rgb, max(deep, riverShare));
      if (blotchy) {
        colour.rgb *= 0.90 + 0.20 * ripple;
        colour.rgb += (0.07 * glint + sun) * deep;
      } else {
        colour.rgb *= 0.90 + 0.20 * patches;
        colour.rgb += (0.07 * paleGlint + sun) * deep;
      }
      colour.rgb = lerp(colour.rgb, mirrored, 0.38 * low * low * low);
      float wash = valueNoise(p * 3.1 + float2(time * 0.25, -time * 0.19));
      float reach = 0.035 + 0.045 * wash + 0.012 * sin(time * 1.3 + p.x + p.y);
      if (uRich.w > 0.0) {
        /* The foam along the shore comes out and draws back with the slow
         * wave the wet band on the bank climbs and falls with. */
        reach += 0.030 * min(uRich.w, 2.0) * shoreBreath(p);
      }
      /* None over a river's bed of dirt, where a pale line along the
       * bank would look like a kerb. */
      float foam = (1.0 - smoothstep(reach * 0.5, reach, depth)) *
                   (0.55 + 0.45 * valueNoise(p * 13.0 + time * 0.4)) *
                   (1.0 - riverShare * (1.0 - uWater.y));
      float brightness = dot(input.colour.rgb, float3(0.3, 0.5, 0.2));
      colour.rgb = lerp(colour.rgb, saturate(uFoam.rgb *
                                             (0.45 + 1.1 * brightness)),
                        foam * 0.85);
      colour.a = max(lerp(0.34, 0.93, sqrt(deep)) *
                         lerp(uLitTint.w, uAbyss.w, riverShare),
                     foam * 0.9);
      if (uAbyss.w > 1.0) {
        /* RiverOpacity past 0.93: a river's water goes solid all the way
         * to its banks, all of it at 1. */
        colour.a = lerp(colour.a, 1.0,
                        saturate((uAbyss.w - 1.0) / (1.0 / 0.93 - 1.0)) *
                            riverShare);
      }
    }
    normal = float3(0.0, 1.0, 0.0);
    lightNormal = normal;
    if (uMore.x > 1.5) {
      /* At high quality open water has a slow swell: two long waves that
       * cross, which lean the surface the light falls on and move nothing.
       * It dies away towards a shore, where waves finer than a pixel would
       * crawl, and with distance, so the sea beyond the map, which has
       * none, joins on. */
      float swell = open * saturate(1.0 - pixel * 2.5) *
                    (1.0 - smoothstep(16.0, 30.0, distance));
      if (swell > 0.0) {
        float2 one = float2(0.62, 0.78), two = float2(-0.81, 0.59);
        float2 lean = one * (cos(dot(p, one) * 0.85 + time * 0.55) * 0.42) +
                      two * (cos(dot(p, two) * 1.35 - time * 0.42) * 0.28);
        lightNormal = normalize(float3(-lean.x * swell, 1.0, -lean.y * swell));
      }
    }
#endif
  } else if (material > 7.5 && material < 8.5 && input.uv.x <= -0.5) {
    /* Track: a dark gap between each link and the next, where it has no
     * texture to show its own. The links smear
     * into one grey as the track runs faster than a frame can show, and
     * where they are finer than a pixel. */
    float along = input.extra.x;
    float width = max(fwidth(along), 1e-4);
    float within = abs(frac(along) - 0.5) * 2.0;
    float link = smoothstep(0.30 - width, 0.30 + width, within);
    float show = saturate(1.0 - width * 1.2) * (1.0 - saturate(input.extra.y));
    colour.rgb *= lerp(1.25, lerp(0.55, 1.75, link), show);
  } else if (material > 14.5 && material < 15.5) {
    /* The middle of a forest, its crowns and the shade under them: leaves
     * in clumps, a little paler here and darker there. */
    float2 p = input.worldPos.xz;
    float clump = valueNoise(p * 1.7 + 11.0);
    float leaf = lerp(0.5, valueNoise(p * 5.3 + 3.0), saturate(1.0 - pixel * 7.0));
    colour.rgb *= 0.80 + 0.40 * (clump * 0.6 + leaf * 0.4);
#ifndef SCENE3D_SPLIT_REST
  } else if ((material > 11.5 && material < 12.5) ||
             (material > 17.5 && material < 18.5)) {
    /* Bow wave and foam: white water lying on the surface, its alpha how
     * much of the place it covers, broken as much as it carries. */
    float broken = input.tag.x > -0.5 ? saturate(input.tag.y) : 0.0;
    colour.a = foamCover(input.worldPos.xz, colour.a, broken, pixel);
    colour.rgb *= uFoam.rgb;
    normal = float3(0.0, 1.0, 0.0);
    lightNormal = normal;
    if (uRich.x > 0.5) {
      /* At ultra quality white water lies on the moving surface: lit
       * through the slope of the ripples under it, shaded where a wave
       * leans from the sun, and a pale aerated aqua where it is thin, with
       * a faint glint of the sun off the wet foam. */
      float rough;
      float2 slope = waterSlope(input.worldPos.xz, uShadow.z, 0.6, 0.8, pixel,
                                rough);
      float3 n = normalize(float3(-slope.x, 1.0, -slope.y));
      float sun = 1.0;
      if (uShadow.x > 0.0 && uLightDir.y < 0.0) {
        sun = 1.0 - uShadow.x * (1.0 - sunReaching(input.worldPos, normal, 0.0));
      }
      float3 toEye = toCamera / max(distance, 0.001);
      float3 white = colour.rgb;
      colour.rgb = foamLit(colour.rgb, n, sun, colour.a);
      if (uBlast.x > 0.5) {
        /* Light from blasts near by on the foam. */
        colour.rgb += white * blastLight(input.worldPos, n, 0.3);
      }
      colour.rgb += uLightColour.rgb * 0.25 * sun *
                    waterGlint(n, toEye,
                               uSunWay.w > 0.5 ? uSunWay.xyz : -uLightDir.xyz,
                               max(rough, 0.6), input.worldPos.xz, uShadow.z);
      waterDone = true;
    }
#endif
  }
  if (builtIn < 1.0 && !imageDrawn) {
    /* Any other surface with a skin's image: the image over its colour,
     * where its material's pattern would have been. */
    colour.rgb *= groundImage;
  }
  if (input.floodLayer.x > 0.5 && input.floodLayer.z > 0.5 && !waterDone) {
    /* Ground round a crater filling with water, as it was or as it is now
     * (the vertex shader's floodLayer), alike, so that where the one gives
     * way to the other no patch shows: wet and dark where the water has
     * reached it, just above its surface, and on the bank in a rim the
     * water's coming leaves, fading as it settles. */
    float2 p = input.worldPos.xz;
    float4 m = floodSample(p);
    if (uFloodInfo.x > 0.5 && m.w > 0.49) {
      float age = floodAgeAt(p, FLOOD_RAGGED);
      float surface = m.y + FLOOD_RIVER_LEVEL -
                      (1.0 - floodFill(age)) * FLOOD_FILL_DEPTH;
      /* Only on the squares filling: a crater beside that has not turned
       * stays dry under the water's level. */
      float on = m.w > 0.999 ? 1.0 : 0.0;
      float wet = on * smoothstep(-0.05, 0.05, age) *
                  (1.0 - smoothstep(2.0, 3.0, age)) *
                  (1.0 - smoothstep(0.0, 0.035 + 0.02 * valueNoise(p * 11.0),
                                    input.worldPos.y - surface));
      /* The rim on the bank round them: how far out of the squares
       * filling the point is, read from the map, which falls from 1 on
       * their edge to 0.5 half a square out. */
      float away = 1.0 - min(m.w, 1.0);
      float rim = (1.0 - smoothstep(0.0, FLOOD_WET_RIM *
                                             (0.35 + valueNoise(p * 7.0 + 2.0)),
                                    away)) *
                  smoothstep(-0.1, 0.4, age) * (1.0 - smoothstep(2.0, 3.0, age));
      wet = max(wet, rim * 0.55);
      float grey = lumaOf(colour.rgb);
      float3 richer = grey + (colour.rgb - grey) * 1.2;
      colour.rgb = lerp(colour.rgb, max(richer, 0.0) * 0.58, wet);
    }
  }

  if (uShadow.w > 0.0 && uRich.y > 0.5) {
    /* The miniature look's line along the edges of the map's squares: thinner
     * and fainter than the line below, on the ground, roads and a paved field,
     * and on the level tops of a bridge's deck and rails, a kerb and the dark
     * face over squares nobody has seen, but not on water, a water square's
     * bed or the tops of walls. On a slope it fades out as the slope
     * steepens, so that it does not run down a steep face. It is strongest
     * round the point the camera looks at and gone ten squares from it, and
     * only a trace on remembered ground. Where the ground is dark the line
     * is a little lighter than it, elsewhere a little darker, so it shows on
     * both. The point looked at is the middle of the screen: the way to it
     * is the way to this pixel less the pixel's distance from the middle
     * times how the way changes from one pixel to the next, and it meets
     * the ground, taken to lie level at nothing, ahead of the eye. */
    float3 way = normalize(input.worldPos - uCameraPos.xyz);
    float2 fromMiddle = input.pixelPos.xy - 0.5 / max(uBlast.zw, 1e-6);
    float3 ahead = normalize(way - ddx(way) * fromMiddle.x -
                             ddy(way) * fromMiddle.y);
    float2 aim = uCameraPos.xz +
                 ahead.xz * (max(uCameraPos.y, 0.0) / max(-ahead.y, 0.05));
    bool paving = material > 16.5 && material < 17.5;
    bool onGround = (material > 2.5 && material < 3.5) ||
                    (material > 4.5 && material < 5.5) || paving ||
                    (((material > 3.5 && material < 4.5) ||
                      (material > 5.5 && material < 6.5)) &&
                     input.worldPos.y < 0.25);
    /* A bridge's deck and a kerb are named in the ground's code; a bridge's
     * rails and the dark face are plain, solid parts built into the ground
     * with no image on them and not part of a building. */
    bool deck = ultraLook && ultraOwn >= U_OWN_DECK_X && ultraOwn <= U_OWN_KERB;
    bool plainTop = material > 0.5 && material < 1.5 && buildingPart == 0u &&
                    input.uv.x < -0.5 && rawColour.a > 0.99 &&
                    !any(abs(input.local - input.worldPos) > 0.001);
    float level = (deck || plainTop) && normal.y > 0.7 ? 1.0
                  : onGround && !(ultraLook && ultraOwn == U_KIND_WATER)
                      ? smoothstep(0.5, 0.65, normal.y)
                      : 0.0;
    if (level > 0.0) {
      float strength = uShadow.w;
      float reach = clamp(strength, 1.0, 2.5);
      float fromAim = length(input.worldPos.xz - aim);
      float show = (1.0 - smoothstep(3.0 * reach, 10.0 * reach, fromAim)) *
                   (1.0 - smoothstep(0.03 * reach, 0.08 * reach, pixel)) *
                   (1.0 - 0.85 * forgotten);
      if (show > 0.0) {
        /* Half a hundredth of a square each side of the edge, or half a
         * pixel where that is wider, its sides softened over a pixel so it
         * does not step or crawl. */
        float2 off = abs(frac(input.worldPos.xz + 0.5) - 0.5);
        float2 soft = max(across, float2(1e-4, 1e-4)) * 0.5;
        float2 width = max(float2(0.005, 0.005), soft);
        float2 edge = 1.0 - smoothstep(width - soft, width + soft, off);
        float lines = max(edge.x, edge.y) * show * level;
        float grey = dot(colour.rgb, float3(0.30, 0.59, 0.11));
        float shift = lerp(0.12, -0.09, smoothstep(0.10, 0.22, grey));
        colour.rgb *= 1.0 + clamp(shift * strength, -0.6, 0.5) * lines;
      }
    }
  } else if (uShadow.w > 0.0) {
    /* A faint line along the edges of the map's squares, on the ground, the
     * water, a paved field and the tops of walls, to judge distance by. It
     * is a hundredth of a square each side of the edge, softened over a
     * pixel, and fades out far off where the lines would run together.
     * uShadow.w is how strong it is: 1 is the game's faint line, and more is
     * darker and holds further off, for the map editor.
     * The ground takes it where it lies level or slopes as a crater's bowl or
     * a river's bank does, fading out as the slope steepens so that it does
     * not run down a steep face. Of the plain parts built into the ground
     * with no image on them, only their solid level tops take it: a bridge's
     * deck, a paved field's kerb, a roof's parapet and the dark face over
     * squares nobody has seen, which run to the edges of their squares. A
     * pillbox, a base or a boat is of the same material, but stands inside
     * its square, where the line hardly reaches. A puff of smoke, or the dark
     * face where it fades out, is see-through and takes none. */
    bool paving = material > 16.5 && material < 17.5;
    bool ground = (material > 1.5 && material < 6.5) || paving;
    /* A skin may keep the line off water (uFoam.w 0, WaterGrid=Off). */
    if (material > 1.5 && material < 2.5 && uFoam.w < 0.5) {
      ground = false;
    }
    bool plainTop = material > 0.5 && material < 1.5 && normal.y > 0.7 &&
                    input.uv.x < -0.5 && rawColour.a > 0.99 &&
                    !any(abs(input.local - input.worldPos) > 0.001);
    /* A skin may keep the line off what is built (uFarSea.w 1,
     * RoofGrid=Off): the plain level tops, and masonry, a flat roof's and a
     * wall top's material. The ground keeps it. With the skin's Grid=On
     * (uHorizon.w 1), so does what lies on the ground, under a quarter of a
     * square up: a road's asphalt, which is masonry for its grain, and its
     * kerbs, which are plain tops. */
    if (uFarSea.w > 0.5 &&
        !(uHorizon.w > 0.5 && input.worldPos.y < 0.25)) {
      plainTop = false;
      if (material > 3.5 && material < 4.5) {
        ground = false;
      }
    }
    /* With a skin's Grid=On (uHorizon.w 1), the forest floor seen between
     * the trees takes the line too, where something lies over the ground:
     * the shade under a forest's crowns, a flat sheet with no image at most
     * ROOF_SHADE_HEIGHT (0.3) over it, and a skin's tree's own floor, a
     * flat face of its leaves within a twentieth of a square of the ground.
     * The crowns over them are higher. */
    bool forestFloor =
        uHorizon.w > 0.5 && normal.y > 0.9 &&
        ((material > 14.5 && material < 15.5 && input.uv.x < -0.5 &&
          input.worldPos.y < 0.4) ||
         (((material > 8.5 && material < 9.5) ||
           (material > 12.5 && material < 13.5)) &&
          input.worldPos.y < 0.05));
    float level = plainTop || forestFloor ? 1.0
                  : ground                ? smoothstep(0.5, 0.65, normal.y)
                                          : 0.0;
    if (level > 0.0) {
      float strength = uShadow.w;
      float reach = clamp(strength, 1.0, 2.5);
      float2 off = abs(frac(input.worldPos.xz + 0.5) - 0.5);
      float2 edge = 1.0 - smoothstep(float2(0.010, 0.010),
                                     float2(0.010, 0.010) + across * 1.5, off);
      float near = 1.0 - smoothstep(0.02 * reach, 0.09 * reach, pixel);
      float lines = max(edge.x, edge.y) * level * near;
      float darker = min(0.09 * strength, 0.6);
      if (paving) {
        /* A paved field's slabs already have a dark joint along each
         * square's edge, as well as across its middle. The line is left off
         * the edge joints, which would only grow heavier under it, and drawn
         * only where an edge runs across a slab; the joints across the
         * squares' middles are made fainter instead, so the edges are the
         * joints that stand out. */
        float3 joints = pavingJointsAt(input.worldPos.xz, across);
        lines = lerp(lines, lines * (1.0 - joints.x), joints.z);
        colour.rgb *= 1.0 + 0.15 * joints.y * joints.z * near;
      }
      if (uHorizon.w > 0.5) {
        /* A skin's Grid=On: a darker line cannot show on black, so where
         * the ground is dark (black tarmac, black grass) the line is a
         * little lighter than it instead, added to the colour; elsewhere
         * it is darker, as below. */
        float grey = dot(colour.rgb, float3(0.30, 0.59, 0.11));
        float dark = 1.0 - smoothstep(0.14, 0.20, grey);
        colour.rgb = colour.rgb * (1.0 - darker * lines * (1.0 - dark)) +
                     dark * lines * min(0.12 * strength, 0.5);
      } else {
        colour.rgb *= 1.0 - darker * lines;
      }
    }
  }

  bool leaves = (material > 8.5 && material < 9.5) ||
                (material > 12.5 && material < 13.5) ||
                (material > 14.5 && material < 15.5);
  if (uRich.y > 0.5 && !waterDone && normalLength > 0.001 &&
      !(material > 6.5 && material < 7.5) &&
      !(material > 19.5 && material < 21.5) &&
      (leaves || !any(abs(input.local - input.worldPos) > 0.001))) {
    /* The miniature look: scenery built where it lies (the ground, buildings,
     * trees, and what stands on the ground) is held to the palette. Models
     * drawn by themselves keep their colours, a team's or a skin's, and so
     * do the colours of play on a pillbox or a base built into the ground,
     * which are far stronger than any of the palette's. Leaves, which sway
     * away from where they were built, are always scenery, a skin's trees
     * too. */
    float play = leaves ? 0.0 : smoothstep(0.62, 0.72, strengthOf(surfaceColour));
    colour.rgb = lerp(paletteHold(colour.rgb), colour.rgb, play);
  }

  /* A vertex with no normal (a sprite facing the camera, a marker) is drawn
   * at full brightness. */
  if (waterDone) {
    /* Lit already. */
  } else if (material > 19.5 && material < 21.5) {
    /* Ultra quality's soft lobe of smoke or fire. */
    colour = softLobe(colour, input.normal, input.tag.y, input.worldPos,
                      input.distance, input.pixelPos.xy,
                      toCamera / max(distance, 0.001));
  } else if (material > 6.5 && material < 7.5) {
    /* Glow: its own colour, several times over, whatever the light. */
    colour.rgb *= uSky.w;
  } else if (normalLength > 0.001 && uRich.x > 0.5 &&
             input.colour.a > 0.99 && !(material > 1.5 && material < 2.5) &&
             !(material > 11.5 && material < 12.5) &&
             !(material > 17.5 && material < 18.5)) {
    /* Ultra quality: solid surfaces other than water and white water. The
     * ground has the ground's finish; a model has a model's, with wear on
     * its metal and paint. */
    float sun = 1.0;
    if (uShadow.x > 0.0 && dot(lightNormal, -uLightDir.xyz) > 0.0) {
      sun = 1.0 - uShadow.x * (1.0 - sunReaching(input.worldPos, normal,
                                                  seaBedShare(input.tag.y)));
    }
    float3 toEye = toCamera / max(distance, 0.001);
    /* A face seen from behind (a two-sided part) shines from its front. */
    float3 shineNormal = dot(normal, toEye) < 0.0 && material < 1.5
                             ? -normal : normal;
    float shineBy = 1.0;
    Finish finish;
    /* The ground is built where it lies and drawn as it is; a model is
     * placed, so its own space is not the world's. */
    bool placed = any(abs(input.local - input.worldPos) > 0.001);
    bool groundMaterial = (material > 2.5 && material < 6.5) ||
                          (material > 14.5 && material < 17.5);
    /* A skin's maps, on the parts of a model its image covers, whether the
     * model is drawn by itself or built into the ground's chunks: only the
     * draw of a skin's model has them. */
    bool mapped = input.uv.x > -0.5;
    if (mapped && uMaps.x > 0.5 && dot(shineNormal, normal) > 0.0) {
      float3 bumped = mapNormal(normal, posAcross, posDown, input.uv,
                                uvAcross, uvDown);
      /* A bump lights no face turned from the sun. */
      sun *= smoothstep(-0.02, 0.12, dot(normal, -uLightDir.xyz));
      lightNormal = bumped;
      shineNormal = bumped;
    }
    if (mapped && uMaps.y > 0.5) {
      /* The finish the author painted, with no wear added over it. */
      finish = mapFinish(input.uv, uvAcross, uvDown);
    } else if (!placed || groundMaterial) {
      finish = groundFinish(material, normal);
      /* Wet ground by the water shines a little. */
      finish.rough = lerp(finish.rough, 0.32, shoreWet);
      finish.shine = lerp(finish.shine, 0.55, shoreWet);
      /* Standing water in a swamp in the miniature look is smooth and
       * shines. */
      finish.rough = lerp(finish.rough, 0.10, ultraPool);
      finish.shine = lerp(finish.shine, 1.0, ultraPool);
      if (buildingPart == U_PART_GLASS) {
        /* Old glass: a faint, slightly broken reflection of the sky. */
        finish = finishOf(0.45, 0.14, 1.0, 0.0);
      } else if (buildingPart >= U_PART_ROOF) {
        finish = finishOf(0.0, lerp(0.86, 0.20, buildingWet),
                          lerp(0.15, 0.90, buildingWet), 0.0);
      } else if (buildingPart == U_PART_TILES) {
        finish = finishOf(0.0, 0.74, 0.28, 0.0);
      } else if (buildingPart == U_PART_TOP || buildingPart == U_PART_STONE) {
        finish = finishOf(0.0, 0.82, 0.20, 0.0);
      } else if (buildingPart != 0u) {
        finish = finishOf(0.0, 0.95, 0.0, 0.0);
      }
    } else {
      finish = modelFinish(material, surfaceColour);
      if (finish.shine > 0.3) {
        shineBy = wear(input.local, localAcross, localDown, finish,
                       colour.rgb);
      }
    }
    if (uRich.y > 0.5) {
      /* The miniature look: the palette's matt finish (scene3d_palette.h),
       * on models, skins' models and the ground alike: only wet ground
       * keeps some shine. */
      ultraMatt(finish, max(shoreWet, ultraPool));
      /* Dust where a thing meets the ground. */
      if (placed && !groundMaterial) {
        colour.rgb = groundDust(colour.rgb, surfaceColour, input.local.y,
                                PALN(SCENE3D_PALN_DUST_MODEL),
                                PALN(SCENE3D_PALN_DUST_MODEL_HIGH),
                                input.local.xz);
      } else if (buildingPart != 0u && buildingPart < U_PART_ROOF &&
                 abs(normal.y) < 0.5) {
        colour.rgb = groundDust(colour.rgb, surfaceColour, buildingOver,
                                PALN(SCENE3D_PALN_DUST_WALL) * (1.0 - 0.6 * forgotten),
                                PALN(SCENE3D_PALN_DUST_WALL_HIGH), input.worldPos.xz);
      } else if (!placed && !groundMaterial && material < 8.5 &&
                 abs(normal.y) < 0.7) {
        /* A trunk, a post, a rock's side: built on level ground. */
        colour.rgb = groundDust(colour.rgb, surfaceColour, input.worldPos.y,
                                PALN(SCENE3D_PALN_DUST_WALL) * (1.0 - 0.6 * forgotten),
                                PALN(SCENE3D_PALN_DUST_WALL_HIGH), input.worldPos.xz);
      }
    }
    float3 albedo = colour.rgb;
    colour.rgb = richLight(colour.rgb, shineNormal, lightNormal, toEye, sun,
                           finish, shineBy);
    if (uBlast.x > 0.5) {
      /* Light from blasts, gunfire and fires near by. */
      colour.rgb += albedo * blastLight(input.worldPos, lightNormal, 0.0);
    }
  } else if (normalLength > 0.001) {
    float facing = sunFacing(max(dot(lightNormal, -uLightDir.xyz), 0.0));
    if (uShadow.x > 0.0 && facing > 0.0) {
      facing *= 1.0 - uShadow.x * (1.0 - sunReaching(input.worldPos, normal,
                                                      seaBedShare(input.tag.y)));
    }
    /* Faces turned from the sky get a little less of the ambient light, and
     * the two shaded sides of a box differ slightly. */
    float sky = 0.86 + 0.14 * lightNormal.y +
                0.05 * dot(lightNormal, float3(0.6, 0.0, -0.8));
    float3 lightOn = uAmbient.rgb * sky + uLightColour.rgb * facing;
    if (uBlast.x > 0.5) {
      /* High quality's light from blasts and gunfire near by, on the ground
       * and on whatever stands on it: the few lights the frame names, with
       * no walls to stop them. */
      lightOn += blastLightPlain(input.worldPos, lightNormal);
    }
    colour.rgb *= lightOn;
  }

  if (forgotten > 0.0 && !(material > 6.5 && material < 7.5)) {
    /* The miniature look's remembered ground, lit: its shade and its shadows
     * are lifted towards a middle grey, so that what lies in them, a forest's
     * undersides above all, does not go black; light parts are left as
     * they are. Water loses some of its colour too, keeping the sky in it. */
    if (waterDone) {
      float waterGrey = lumaOf(colour.rgb);
      colour.rgb = lerp(colour.rgb, waterGrey * float3(0.94, 1.0, 1.08),
                        0.45 * forgotten);
    }
    float litGrey = lumaOf(colour.rgb);
    float lifted = max(litGrey, 0.30 + (litGrey - 0.30) * 0.55);
    float gain = min(lerp(litGrey, lifted, forgotten) / max(litGrey, 1e-4), 2.5);
    colour.rgb *= gain;
  }

  if (uLit.x > 0.5 && uLit.w > 1.5) {
    /* Squares the host has marked: a selection, or ground waiting to be
     * placed. The hatch's stripes run corner to corner, three to a square,
     * and fade out where they would be finer than a pixel. */
    float stripe = (input.worldPos.x + input.worldPos.z) * 3.0;
    float stripeWidth = max(fwidth(stripe), 0.0001);
    float hatch = smoothstep(0.5 - stripeWidth, 0.5 + stripeWidth,
                             abs(frac(stripe) - 0.5) * 2.0) *
                  (1.0 - smoothstep(0.05, 0.15, pixel));
    colour.rgb = markSquares(colour.rgb, input.worldPos - normal * 0.02,
                             across, hatch, pixel);
  }

  float seaBed = uDeep.x > 0.0 && !waterDone ? seaBedShare(input.tag.y) : 0.0;
  if (seaBed > 0.0) {
    /* What lies on the deep sea's bed loses its light and its contrast the
     * deeper it lies under the deep sea's surface, going towards the dark
     * of deep water: not a crater's floor, a river's bed or a tank. */
    float under = uDeep.y - input.worldPos.y;
    if (under > 0.0) {
      colour.rgb = lerp(colour.rgb, uAbyss.rgb,
                        (1.0 - exp(-uDeep.x * under)) * seaBed);
    }
  }
  if (uDirtSpeck.w > 0.0 && !waterDone && input.tag.y < -1.5 &&
      input.tag.y > -3.5 && material > 2.5 && material < 3.5) {
    /* A river's bed of dirt darkens the deeper it lies under the river's
     * surface, keeping its brown: the channel's middle more than the
     * shallows by its banks. */
    float under = uDeep.w - input.worldPos.y;
    if (under > 0.0) {
      colour.rgb *= exp(-uDirtSpeck.w * under);
    }
  }

  float haze = uParams.w;
  if (uParams.y > uParams.x) {
    float fog = saturate((distance - uParams.x) / (uParams.y - uParams.x));
    if (uMore.y > 0.5) {
      /* Haze lies in low ground: it begins sooner in a valley and later on
       * a ridge, and all of it is complete at the same distance. */
      float lying = exp(-max(input.worldPos.y, 0.0) * 0.30);
      fog = saturate(fog * (0.55 + 0.85 * lying));
      fog = max(fog, saturate((distance - uParams.x) / (uParams.y - uParams.x) *
                              4.0 - 3.0));
    }
    haze = 1.0 - (1.0 - haze) * (1.0 - fog);
  }
  float3 hazeColour = uFogColour.rgb;
  if (uMore.y > 0.5) {
    /* What stands up past the horizon fades into the sky behind it, which
     * is bluer the higher it is, and not into the horizon's colour: a far
     * flag or wall would otherwise show as a pale shape against the sky. */
    float up = saturate(-toCamera.y / max(distance, 0.001));
    hazeColour = lerp(hazeColour, uSky.rgb, 1.0 - pow(1.0 - up, 2.4));
    /* Brighter looking north and darker looking south, as the sky behind
     * it is (scene3d_sky.frag.hlsl). */
    hazeColour *= 1.0 + uCameraPos.w * -skyNorthward(toCamera) /
                            max(distance, 0.001);
  }
  colour.rgb = lerp(colour.rgb, hazeColour, saturate(haze));
  if (uMore.w > 0.5 && (material < 1.5 || (material > 6.5 && material < 7.5) ||
                        (material > 19.5 && material < 21.5))) {
    /* Smoke, dust and fire thin out as they come close to the eye, where a
     * puff would otherwise fill the picture and hide what the player is
     * looking at. */
    colour.a *= smoothstep(0.7, 2.6, distance);
  }
  if (uMore.z > 0.5) {
    /* A solid surface in a frame that is finished afterwards: its alpha is
     * how far it is from the eye, which the pass that finds creases reads.
     * A thinned tree's is written as less than nothing, which tells that
     * pass what it is. */
    colour.a = thin > 0.0 ? -input.distance : input.distance;
  } else if (uFade.y < -5.5) {
    /* Through a wall as much as through a cut tree: the wall keeps what a
     * tree keeps. */
    colour.a = 1.0 - uFade.z;
  } else if ((uFade.y > 0.5 && uFade.y < 1.5) ||
             (uFade.y < -1.5 && uFade.y > -2.5)) {
    colour.a = lerp(lerp(1.0, uFade.z, thin), input.extra.x, tinge);
    /* A thinned tree loses its colour as well, by THIN_GREY, but for the
     * tinge over the player's own tank, which keeps it. */
    float grey = dot(colour.rgb, float3(0.299, 0.587, 0.114));
    colour.rgb = lerp(colour.rgb, float3(grey, grey, grey),
                      saturate(thin * THIN_GREY * (1.0 - tinge)));
  }
  /* Nothing is darker than black. A colour below nothing in any part would
   * be spread by the glow, and the final pass's grade, which keeps a
   * colour's balance by its lightness, would turn it bright. */
  colour.rgb = max(colour.rgb, 0.0);
  return colour;
}

#ifdef SCENE3D_DISTANCE_TARGET
struct FragmentOutput {
  float4 colour   : SV_Target0;
  /* The alpha again: the distance where uMore.z says so, unrounded. What is
   * see-through is drawn with this image left as it is. */
  float  distance : SV_Target1;
};

FragmentOutput main(FragmentInput input) {
  FragmentOutput output;
  output.colour = shadeFragment(input);
  output.distance = output.colour.a;
  return output;
}
#endif

#ifdef SCENE3D_LOBES_ALONE
struct LobeOutput {
  float4 colour : SV_Target0;
  /* How far off the lobe is, times how much it hides, with that in alpha,
   * which is what the image is blended by: the image ends up with the
   * distance of the smoke over a pixel, times how much all of it hides. */
  float4 away   : SV_Target1;
};

LobeOutput main(FragmentInput input) {
  LobeOutput output;
  output.colour = shadeFragment(input);
  output.away = float4(input.distance * output.colour.a, 0.0, 0.0,
                       output.colour.a);
  return output;
}
#endif
