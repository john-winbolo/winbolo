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
 * 13 leaves from far off, 15 a forest's middle, 16 small things on the ground,
 * 17 paving, 18 foam.
 * A vertex that names its material in its tag (SCENE3D_TAG_NONE) has it in
 * tag.x instead, as the vertex shader passes it on, and what it carries in
 * tag.y. Leaves, cloth and a gun are moved by the vertex shader and drawn
 * here as plain.
 *
 * Colours may come out brighter than white: a face in full sun, a glint on
 * water, anything that glows. A frame drawn for finishing keeps that and the
 * last pass folds it back; a frame drawn straight to the picture loses it at
 * white.
 *
 * Trees (leaves, leaves from far off and a forest's middle) are thinned
 * round the places uFadeAt names, where tanks and builders stand: the solid
 * picture leaves out every pixel of a tree that is thinned at all, and the
 * drawer draws those pixels again once the picture is done, see-through,
 * the nearest of them alone (uFade.y). How thinned a pixel is comes from
 * where it is and nothing else, so a tree needs nothing in its vertices for
 * it.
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
 * Regenerate scene3d_shaders.inc with tools/build_scene3d_shaders.py after
 * any change. */

Texture2D      uTexture       : register(t0, space2);
SamplerState   uSampler       : register(s0, space2);
Texture2D      uShadowMap     : register(t1, space2);
SamplerState   uShadowSampler : register(s1, space2);
Texture2D      uLitMap        : register(t2, space2);
SamplerState   uLitSampler    : register(s2, space2);
Texture2DArray uGround        : register(t3, space2);
SamplerState   uGroundSampler : register(s3, space2);

cbuffer FragmentUniforms : register(b0, space3) {
  float4   uLightDir;    /* xyz: the direction the light travels, world
                            space; w: where small things on the ground end,
                            which the vertex shader now sees to: not used */
  float4   uLightColour; /* rgb */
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
  float4   uLitTint;     /* rgb: what multiplies remembered ground's colour */
  float4   uFade;        /* x: how many of uFadeAt are in use; y: what this
                            draw does with a tree's pixels that are thinned:
                            0 leaves them out, 1 draws them alone,
                            see-through, and leaves out everything else, 2
                            (into the shadow map) leaves out those more than
                            a fifth thinned; z: how much of a tree shows where
                            it is thinned all the way; w: how far past its
                            reach the thinning dies away */
  float4   uFadeAt[16];  /* x and z: where a tank or a builder stands, in
                            world space; w: how far round it trees are
                            thinned all the way; the first one's y: how much
                            of its colour a tree thinned all the way loses */
  float4   uFoam;        /* rgb: what multiplies white water's colour, white
                            unless a skin gives another */
  float4   uGroundLayer[5]; /* for each of painted ground's surfaces, four
                               to a row: the layer of uGround it is drawn
                               with, -1 for none */
  float4   uGroundScale[5]; /* and one over how many squares a copy of its
                               image covers */
};

struct FragmentInput {
  float3 worldPos : TEXCOORD0;
  float3 normal   : TEXCOORD1;
  float2 uv       : TEXCOORD2;
  float4 colour   : TEXCOORD3;
  float  distance : TEXCOORD4;
  float2 extra    : TEXCOORD5; /* a track's links and their blur */
  float2 tag      : TEXCOORD6; /* the material named, -1 for none, and what
                                  it carries */
  float2 smear    : TEXCOORD7; /* a textured track's smear at full blur */
  nointerpolation float2 ground : TEXCOORD8; /* the vertex's texture
                                  coordinates as they are: a skin's image
                                  for painted ground, where below -1 */
  float  imageCut : TEXCOORD9; /* where a skin file's image's alpha cuts
                                  the part: under it a pixel is not drawn */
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

/* How much of the sun reaches a point: 1 in the open, 0 in full shadow. */
float sunReaching(float3 worldPos, float3 normal) {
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
  for (int dy = -each; dy <= each; dy++) {
    for (int dx = -each; dx <= each; dx++) {
      float2 at = uv + float2(dx, dy) * spread;
      float nearest = uShadowMap.SampleLevel(uShadowSampler, at, 0.0).r;
      lit += (clip.z - 0.00015 <= nearest) ? 1.0 : 0.0;
    }
  }
  lit /= float((2 * each + 1) * (2 * each + 1));
  lit = smoothstep(0.0, 1.0, lit);
  /* Shadows fade out towards the edge of the area the map covers. */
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
  return saturate(part);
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
 * square, soft how far the band's edge is softened. */
float markEdge(uint bit, uint w, uint e, uint n, uint s, uint nw, uint ne,
               uint sw, uint se, float2 f, float2 soft) {
  const float width = 0.075;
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

/* A marked square's colour: a selected one tinted blue with a diagonal
 * hatch, ground waiting to be placed tinted amber, and each with a bright
 * band along the edge of its kind's squares. at is the point a little way
 * back along the surface's normal, so a wall's face counts as its own
 * square's; hatch is how much of the hatch shows there. */
float3 markSquares(float3 rgb, float3 at, float2 across, float hatch) {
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
    float edge = markEdge(1u, w, e, n, s, nw, ne, sw, se, f, soft);
    rgb = lerp(rgb, float3(0.30, 0.55, 1.00), 0.30 + 0.20 * hatch);
    rgb = lerp(rgb, float3(0.70, 0.88, 1.00), 0.85 * edge);
  }
  if ((own & 2u) != 0u) {
    float edge = markEdge(2u, w, e, n, s, nw, ne, sw, se, f, soft);
    rgb = lerp(rgb, float3(1.00, 0.74, 0.25), 0.36);
    rgb = lerp(rgb, float3(1.00, 0.92, 0.25), 0.90 * edge);
  }
  return rgb;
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

float4 main(FragmentInput input) : SV_Target0 {
  /* How the point in the world changes across a pixel, for a skin's images
   * on painted ground: taken first, while every pixel takes it. */
  float3 posAcross = ddx(input.worldPos);
  float3 posDown = ddy(input.worldPos);

  /* A tree's pixel thinned round a tank or a builder, as uFade.y says. */
  float thin = 0.0;
  if (uFade.x > 0.5 && input.tag.x > -0.5) {
    float named = floor(input.tag.x + 0.5);
    if ((named > 8.5 && named < 9.5) || (named > 12.5 && named < 13.5) ||
        (named > 14.5 && named < 15.5)) {
      thin = thinnedAt(input.worldPos.xz);
    }
  }
  if (uFade.y < 0.5) {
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

  if (uLit.x > 0.5) {
    /* Remembered ground: the vertex colour loses some of its colour and is
     * darkened, a little towards blue, before any texture, so a tile sheet's
     * own colours are only darkened. Changed where it comes in, as the
     * ground builder's colour was, for everything below that reads it. */
    float4 litHere = uLitMap.SampleLevel(uLitSampler,
                                         input.worldPos.xz / 256.0, 0.0);
    float part = rememberedAt(litHere);
    if (part > 0.0) {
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

  float normalLength = length(input.normal);
  float material = floor(normalLength + 0.5);
  if (input.tag.x > -0.5) {
    /* The material is named in the tag. */
    material = floor(input.tag.x + 0.5);
  }
  float3 normal = normalLength > 0.001 ? input.normal / normalLength
                                       : float3(0.0, 1.0, 0.0);
  float3 toCamera = uCameraPos.xyz - input.worldPos;
  float distance = length(toCamera);
  /* How much of a square one pixel covers here: patterns finer than a pixel
   * fade to their average so they do not crawl. */
  float2 across = fwidth(input.worldPos.xz);
  float pixel = max(max(across.x, across.y), fwidth(input.worldPos.y));

  /* A skin's image for painted ground: what it draws, and how much of the
   * built-in pattern is left, all of it where there is no image. */
  float3 groundImage = float3(1.0, 1.0, 1.0);
  float builtIn = 1.0;
  if (input.ground.x < -1.5) {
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
  /* Whether the image is in the colour already. */
  bool imageDrawn = false;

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
      float lie = valueNoise(p * 1.9 + 31.7) * 0.7 + valueNoise(p * 4.3) * 0.3;
      float pool = smoothstep(0.735, 0.765, lie);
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
      float rim = smoothstep(0.68, 0.735, lie) * (1.0 - pool);
      float3 marsh = lerp(mud * (1.0 - 0.18 * rim), puddle, pool);
      colour.rgb = lerp(colour.rgb, marsh, wet);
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

    lightNormal = normalize(float3(normal.x * 1.7, normal.y, normal.z * 1.7));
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
    /* Kept under white: brighter, the glow round it joined the flashes into
     * white patches that lay on the water like ice. */
    float sun = pow(saturate(halfway.y), 120.0) * glint * 0.45 * input.colour.b;
    float3 mirrored = lerp(uFogColour.rgb, uSky.rgb, 0.5 * saturate(1.0 - low));
    float open = 1.0; /* how far from a shore's shallows this water is */
    if (input.uv.x > -0.5 || input.colour.a > 0.998) {
      /* Solid water, as a tile sheet's is. */
      colour.rgb *= 0.90 + 0.20 * ripple;
      colour.rgb += 0.07 * glint + sun;
      colour.rgb = lerp(colour.rgb, mirrored, 0.38 * low * low * low);
    } else {
      /* See-through water over its bed. The alpha is the depth:
       * SCENE3D_WATER_ALPHA in scene3d_types.h. Shallow water is pale and
       * clear, deep water keeps its colour and hides the bed, and foam
       * lies along the line where the bed comes up through the surface. */
      float depth = input.colour.a * (254.0 / 255.0) * 0.70 - 0.10;
      float deep = saturate(depth / 0.36);
      open = deep;
      float3 pale = saturate(colour.rgb * float3(1.75, 1.42, 1.12));
      colour.rgb = lerp(pale, colour.rgb, deep);
      colour.rgb *= 0.90 + 0.20 * ripple;
      colour.rgb += (0.07 * glint + sun) * deep;
      colour.rgb = lerp(colour.rgb, mirrored, 0.38 * low * low * low);
      float wash = valueNoise(p * 3.1 + float2(time * 0.25, -time * 0.19));
      float reach = 0.035 + 0.045 * wash + 0.012 * sin(time * 1.3 + p.x + p.y);
      float foam = (1.0 - smoothstep(reach * 0.5, reach, depth)) *
                   (0.55 + 0.45 * valueNoise(p * 13.0 + time * 0.4));
      float brightness = dot(input.colour.rgb, float3(0.3, 0.5, 0.2));
      colour.rgb = lerp(colour.rgb, saturate(uFoam.rgb *
                                             (0.45 + 1.1 * brightness)),
                        foam * 0.85);
      colour.a = max(lerp(0.34, 0.93, sqrt(deep)), foam * 0.9);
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
  } else if ((material > 11.5 && material < 12.5) ||
             (material > 17.5 && material < 18.5)) {
    /* Bow wave and foam: white water lying on the surface, its alpha how
     * much of the place it covers, broken as much as it carries. */
    float broken = input.tag.x > -0.5 ? saturate(input.tag.y) : 0.0;
    colour.a = foamCover(input.worldPos.xz, colour.a, broken, pixel);
    colour.rgb *= uFoam.rgb;
    normal = float3(0.0, 1.0, 0.0);
    lightNormal = normal;
  }
  if (builtIn < 1.0 && !imageDrawn) {
    /* Any other surface with a skin's image: the image over its colour,
     * where its material's pattern would have been. */
    colour.rgb *= groundImage;
  }

  if (uShadow.w > 0.0 && material > 1.5 && material < 6.5 && normal.y > 0.7) {
    /* A faint line along the edges of the map's squares, on the ground, the
     * water and the tops of walls, to judge distance by. It is a hundredth
     * of a square each side of the edge, softened over a pixel, and fades
     * out far off where the lines would run together. uShadow.w is how
     * strong it is: 1 is the game's faint line, and more is darker and
     * holds further off, for the map editor. */
    float strength = uShadow.w;
    float reach = clamp(strength, 1.0, 2.5);
    float2 off = abs(frac(input.worldPos.xz + 0.5) - 0.5);
    float2 edge = 1.0 - smoothstep(float2(0.010, 0.010),
                                   float2(0.010, 0.010) + across * 1.5, off);
    float lines = max(edge.x, edge.y) *
                  (1.0 - smoothstep(0.02 * reach, 0.09 * reach, pixel));
    colour.rgb *= 1.0 - min(0.09 * strength, 0.6) * lines;
  }

  /* A vertex with no normal (a sprite facing the camera, a marker) is drawn
   * at full brightness. */
  if (material > 6.5 && material < 7.5) {
    /* Glow: its own colour, several times over, whatever the light. */
    colour.rgb *= uSky.w;
  } else if (normalLength > 0.001) {
    float facing = max(dot(lightNormal, -uLightDir.xyz), 0.0);
    if (uShadow.x > 0.0 && facing > 0.0) {
      facing *= 1.0 - uShadow.x * (1.0 - sunReaching(input.worldPos, normal));
    }
    /* Faces turned from the sky get a little less of the ambient light, and
     * the two shaded sides of a box differ slightly. */
    float sky = 0.86 + 0.14 * lightNormal.y +
                0.05 * dot(lightNormal, float3(0.6, 0.0, -0.8));
    colour.rgb *= uAmbient.rgb * sky + uLightColour.rgb * facing;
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
                             across, hatch);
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
    hazeColour *= 1.0 + uCameraPos.w * toCamera.z / max(distance, 0.001);
  }
  colour.rgb = lerp(colour.rgb, hazeColour, saturate(haze));
  if (uMore.w > 0.5 && (material < 1.5 || (material > 6.5 && material < 7.5))) {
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
  } else if (uFade.y > 0.5 && uFade.y < 1.5) {
    colour.a = lerp(1.0, uFade.z, thin);
    /* A thinned tree may lose its colour as well, by as much as the first
     * of uFadeAt says in its y. */
    float grey = dot(colour.rgb, float3(0.299, 0.587, 0.114));
    colour.rgb = lerp(colour.rgb, float3(grey, grey, grey),
                      saturate(thin * uFadeAt[0].y));
  }
  return colour;
}
