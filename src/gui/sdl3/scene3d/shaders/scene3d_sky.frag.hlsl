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

/* What lies behind the scene. Above the horizon a sky: the haze's colour at
 * the horizon rising to a deeper blue, two marks low in it that tell the way
 * round, a sun due north with a glow round it and a pale moon due south (or
 * a skin's image for either), and a few soft clouds that gather in the east.
 * The whole sky is a little brighter towards the north and darker towards
 * the south, as the haze over the ground is (scene3d.frag.hlsl), so the west
 * runs from dark to bright. Below it, outside the map, the sea running out to
 * the horizon; inside the map, where nothing has been drawn because nothing
 * is known, the haze's colour alone. The uniform block is Scene3dSkyUniforms
 * in scene3d_gpu.c and must match it byte for byte.
 *
 * Regenerate scene3d_shaders.inc with tools/build_scene3d_shaders.py after
 * any change. */

#include "../scene3d_palette.h"

Texture2D<float4> uNorthImage   : register(t0, space2);
SamplerState      uNorthSampler : register(s0, space2);
Texture2D<float4> uSouthImage   : register(t1, space2);
SamplerState      uSouthSampler : register(s1, space2);

cbuffer SkyUniforms : register(b0, space3) {
  float4x4 uInvViewProj;  /* clip space back to world space */
  float4   uCameraPos;    /* xyz; w: how much brighter the sky is due north,
                             and darker due south */
  /* The two marks, north then south. */
  float4   uMarkWay[2];   /* xyz: unit, towards it; w: the tangent of half
                             its width */
  float4   uMarkRight[2]; /* xyz: unit, across it to the right; w: how
                             strong its glow is, 1 the sun's */
  float4   uMarkUp[2];    /* xyz: unit, up it; w: 0 a sun, 1 a moon, 2 drawn
                             from its image */
  float4   uMarkColour[2]; /* rgb; w: how bright its disc is */
  float4   uHorizon;      /* rgb: the sky at the horizon, the haze's colour;
                             w: how strongly clouds are drawn, 0..1 */
  float4   uZenith;       /* rgb: the sky overhead; w: the time in seconds */
  float4   uSea;          /* rgb: the sea; w: its level */
  float4   uWrite;        /* x: the alpha to write, which in a frame finished
                             afterwards is a distance beyond everything; y:
                             how strongly the bank of cloud low in the east
                             is drawn, 0..1, which the clouds overhead do not
                             take the place of; z: how far the south-cloud
                             layout (southCloudSky) takes the place of the
                             sky's own clouds, 0..1, the moon then drawn
                             under its clouds */
  float4   uCloud;        /* rgb: the clouds' colour, white unless a skin
                             gives another; w: how far they gather in the
                             east, 0 spread evenly to 1 none elsewhere */
  float4   uUltra;        /* x: 1 to draw the fuller sky of ultra quality
                             (ultraMain), 0 for the plain one; y, z and w:
                             the palette's WaterSkyColour, WaterSky and
                             WaterGlint (scene3d_palette_names.h), the
                             skin's or the built-in */
  float4   uTurn;         /* x, y: the cosine and sine of how far the sky's
                             layout is turned clockwise round (a skin's
                             SkyBearing), 1, 0 for not at all; z, w: where
                             the ground's haze begins and where it is
                             whole, for a skin's HorizonSea (seaHaze), or
                             0, 0 for the sky's own */
};

/* Built with SCENE3D_QUALITY_MOST defined (as scene3d.frag.hlsl explains),
 * the shader keeps only the plain sky the quality levels below ultra draw:
 * uUltra.x, which only ultra's rich lighting sets, is read as 0, so the
 * shader compiler leaves out ultraMain. Without the define the shader is
 * the same as it always was. */
#if defined(SCENE3D_QUALITY_MOST) && SCENE3D_QUALITY_MOST < 3
#define uUltra float4(0.0, uUltra.yzw)
#endif

struct FragmentInput {
  float2 uv : TEXCOORD0;
};

/* The same whole-number hash as scene3d.frag.hlsl. */
float hash21(float2 p) {
  uint2 q = asuint(int2(floor(p))) * uint2(1597334673u, 3812015801u);
  uint n = (q.x ^ q.y) * 1597334673u;
  return float(n >> 8) * (1.0 / 16777216.0);
}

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

/* dir as the sky's layout sees it: turned back by SkyBearing, so that
 * what the layout puts due north stands that far clockwise round. Only the
 * layout is turned (the clouds, the bank in the east, the south-cloud
 * layout and the brightening); the marks stand where uMarkWay puts them. */
float3 laid(float3 dir) {
  return float3(dir.x * uTurn.x + dir.z * uTurn.y, dir.y,
                dir.z * uTurn.x - dir.x * uTurn.y);
}

/* How much brighter the sky and the haze are looking along dir: more due
 * north, less due south, as much as overhead to the east and west (the
 * layout's, as laid turns them). */
float brightening(float3 dir) {
  return 1.0 + uCameraPos.w * -laid(dir).z;
}

/* Where along a mark's face dir points, -1..1 each way across it, and how
 * far towards it dir looks (0 for away). */
float2 markAt(float3 dir, int m, out float along) {
  along = dot(dir, uMarkWay[m].xyz);
  float2 at = float2(dot(dir, uMarkRight[m].xyz), dot(dir, uMarkUp[m].xyz));
  return at / (max(along, 1e-3) * uMarkWay[m].w);
}

/* A mark's colour and how much of the sky it covers, from where on it dir
 * points (markAt) and, for one with an image, what the image has there. */
float4 markColour(int m, float2 at, float along, float4 image) {
  float kind = uMarkUp[m].w;
  float d = length(at);
  float edge = max(fwidth(d), 1e-4);
  float4 colour;
  if (kind > 1.5) {
    /* The skin's image, stood upright facing the eye. Its outermost pixels
     * are left out: the image repeats, and they would pick up the far
     * side's. */
    float2 within = 1.0 - smoothstep(0.96, 0.99, abs(at));
    colour = float4(image.rgb * uMarkColour[m].rgb,
                    image.a * within.x * within.y);
  } else if (kind > 0.5) {
    /* The moon: a soft edge, darker towards its rim, and grey patches. */
    float cover = 1.0 - smoothstep(1.0 - 0.10 - edge, 1.0 + edge, d);
    float rim = sqrt(saturate(1.0 - d * d));
    float patches = smoothstep(0.45, 0.75,
                               valueNoise(at * 1.7 + float2(3.1, 7.7)));
    float shade = lerp(0.74, 1.0, rim) * (1.0 - 0.14 * patches);
    colour = float4(uMarkColour[m].rgb * uMarkColour[m].w * shade, cover);
  } else {
    /* The sun: a bright disc. */
    float cover = 1.0 - smoothstep(1.0 - 0.06 - edge, 1.0 + edge, d);
    colour = float4(uMarkColour[m].rgb * uMarkColour[m].w, cover);
  }
  /* Only looking towards it: far round from it the steps between pixels
   * are too big to give an edge by. */
  return colour * float4(1.0, 1.0, 1.0, along > 0.5 ? 1.0 : 0.0);
}

/* The south-cloud layout (a skin's CloudsSouth): the sky clear due north,
 * all white cloud due south; to the east no clouds but a fade from the
 * clear sky in the north to white in the south, even all the way round;
 * to the west the clear sky with clouds that cover more and more of it,
 * evenly all the way round, the further south. The ways round are the
 * world's, not the camera's. clear is the sky with no clouds; cloudAt where
 * dir meets the clouds' sheet; moon the south mark (markColour), which
 * shows through the cloud: round it the cloud thins and breaks, so the
 * moon is seen through thin cloud and in the gaps between. */
float3 southCloudSky(float3 dir, float3 clear, float2 cloudAt, float4 moon) {
  float3 way = laid(dir);
  float level = max(length(way.xz), 1e-4);
  /* How far round from due north dir looks, 0 due north to 1 due south,
   * the same step for every degree; and 1 on the west side, 0 on the
   * east. */
  float south = acos(clamp(-way.z / level, -1.0, 1.0)) * 0.3183099;
  float west = smoothstep(0.20, -0.20, way.x / level);
  float eastWhite = south;
  /* Low down, where the sheet's pattern runs too fine to see, the west
   * takes the share of cloud the pattern would have. */
  float westCloud = south;
  float cover = 0.6;
  if (dir.y > 0.002) {
    cover = valueNoise(cloudAt) * 0.60 + valueNoise(cloudAt * 2.3 + 7.1) * 0.28 +
            valueNoise(cloudAt * 5.1 + 3.7) * 0.12;
    /* Where the clouds start in the pattern, so that the share of the sky
     * they cover is south itself (fitted to the pattern's spread). */
    float start = 0.7462 + south * (-0.9953 + south * (1.2660 - 0.8437 * south));
    float c = max(smoothstep(start, start + 0.08, cover),
                  smoothstep(0.92, 1.0, south));
    c *= smoothstep(0.0, 0.06, south);
    westCloud = lerp(south, c, smoothstep(0.02, 0.15, dir.y));
  }
  float amount = lerp(eastWhite, westCloud, west);
  /* The west's clouds a little grey where thin; the south's cover even. */
  float3 white = uCloud.rgb *
                 lerp(1.0, 0.90 + 0.10 * smoothstep(0.55, 0.85, cover),
                      west * (1.0 - smoothstep(0.70, 1.0, south)));
  /* Within a couple of the moon's half widths the cloud thins into a
   * broken veil: a gap with a ragged edge, which the pattern pushes in and
   * out, and in it thin cloud where the pattern is low and thicker where
   * it is high, never quite gone, drifting across the moon as the clouds
   * do. */
  float chord = sqrt(max(2.0 - 2.0 * dot(dir, uMarkWay[1].xyz), 0.0));
  float widths = chord / max(uMarkWay[1].w, 1e-4);
  float near = (1.0 - smoothstep(1.0, 2.6, widths + (cover - 0.5) * 3.0)) *
               smoothstep(0.002, 0.03, dir.y);
  float veil = lerp(0.30, 0.90, smoothstep(0.40, 0.75, cover));
  amount *= lerp(1.0, veil, near);
  float3 behind = lerp(clear, moon.rgb, saturate(moon.a));
  return lerp(behind, white, amount);
}

/* Where the eye's line meets the clouds' sheet, as both skies place it. */
float2 cloudSheetAt(float3 dir) {
  return dir.xz / max(dir.y, 0.012) * 3.2 + uCameraPos.xz * 0.004 +
         float2(uZenith.w * 0.006, uZenith.w * 0.002);
}

float3 skyColour(float3 dir, float4 north, float4 south) {
  /* The south-cloud layout draws the south mark under its clouds itself;
   * over the clouds, only as much of it as the layout does not take. */
  float4 southOver = float4(south.rgb, south.a * (1.0 - uWrite.z));
  float up = saturate(dir.y);
  float3 horizon = uHorizon.rgb * brightening(dir);
  float3 zenith = uZenith.rgb * brightening(dir);
  float3 sky = lerp(horizon, zenith, 1.0 - pow(1.0 - up, 2.4));
  /* A glow round each mark: a wide one and a tight one, the sun's warm. */
  [unroll] for (int m = 0; m < 2; m++) {
    float towards = saturate(dot(dir, uMarkWay[m].xyz));
    float glow = 0.22 * pow(towards, 12.0) + 0.55 * pow(towards, 180.0);
    sky += uMarkColour[m].rgb * glow * uMarkRight[m].w;
  }
  float3 clear = sky;
  if ((uHorizon.w > 0.0 || uWrite.y > 0.0) && dir.y > 0.002 &&
      uWrite.z < 1.0) {
    /* How far round to the east dir looks: 1 due east, 0 due north and due
     * south and anywhere west. Clouds gather there by uCloud.w. */
    float level = max(length(dir.xz), 1e-4);
    float east = smoothstep(0.05, 0.85, laid(dir).x / level);
    float gather = lerp(1.0, east, uCloud.w);
    float cloud = 0.0;
    float cover = 0.0;
    if (dir.y > 0.012) {
      /* Clouds lie on a level sheet far overhead and drift with the time.
       * They are placed by where the eye's line meets the sheet, measured
       * from the eye, so the numbers stay small. */
      float2 at = dir.xz / dir.y * 3.2 + uCameraPos.xz * 0.004 +
                  float2(uZenith.w * 0.006, uZenith.w * 0.002);
      cover = valueNoise(at) * 0.60 + valueNoise(at * 2.3 + 7.1) * 0.28 +
              valueNoise(at * 5.1 + 3.7) * 0.12;
      cloud = smoothstep(0.52 - 0.10 * east * uCloud.w, 0.74, cover);
      /* They thin out to nothing towards the horizon. */
      cloud *= smoothstep(0.012, 0.16, dir.y) * gather;
    }
    /* A bank of cloud low over the eastern horizon, where the sheet's thin
     * out, placed by the way round and the height in the sky so it stays
     * the same size however far off: wide and flat, drifting slowly.
     * The way round runs from -pi due south through 0 due north, so its
     * one jump is due south, where there is none of the bank. */
    float around = atan2(laid(dir).x, -laid(dir).z);
    float2 low = float2(around * 7.0 - uZenith.w * 0.002, dir.y * 34.0);
    float bankCover = valueNoise(low) * 0.62 +
                      valueNoise(low * 2.3 + 5.3) * 0.26 +
                      valueNoise(low * 5.7 + 1.9) * 0.12;
    float bank = smoothstep(0.40, 0.62, bankCover) * east * uCloud.w *
                 (1.0 - smoothstep(0.07, 0.24, dir.y)) *
                 smoothstep(0.002, 0.02, dir.y) * uWrite.y;
    cloud *= uHorizon.w;
    if (bank > cloud) {
      cloud = bank;
      cover = bankCover;
    }
    float3 white = lerp(horizon, uCloud.rgb * brightening(dir), 0.80) *
                   (0.92 + 0.12 * smoothstep(0.60, 0.90, cover));
    sky = lerp(sky, white, cloud * 0.85);
  }
  if (uWrite.z > 0.0) {
    sky = lerp(sky, southCloudSky(dir, clear, cloudSheetAt(dir), south),
               uWrite.z);
  }
  /* The marks over everything else in the sky, the clouds too, so the way
   * round is never hidden. */
  sky = lerp(sky, north.rgb, saturate(north.a));
  sky = lerp(sky, southOver.rgb, saturate(southOver.a));
  return sky;
}

/* A skin's HorizonSea (uTurn.w > uTurn.z): the sea below the horizon runs
 * under the far map as well as outside it, past where the map is drawn,
 * hazed by distance just as the ground is (scene3d.frag.hlsl), so the last
 * of the drawn map, the far map and the sea outside it fade into the
 * horizon together. Otherwise the sky's own: inside the map the haze's
 * colour alone, and outside it the sea hazed over 150 squares. */
bool horizonSea() {
  return uTurn.w > uTurn.z;
}

float3 seaHaze(float3 sea, float3 horizon, float distance, float2 at) {
  if (horizonSea()) {
    return lerp(sea, horizon,
                saturate((distance - uTurn.z) / (uTurn.w - uTurn.z)));
  }
  float2 beyond = max(max(-at, at - 256.0), 0.0);
  float outside = saturate(max(beyond.x, beyond.y) / 3.0);
  float haze = 1.0 - exp(-distance / 150.0);
  return lerp(horizon, lerp(sea, horizon, haze), outside);
}

float3 groundColour(float3 dir) {
  float down = max(-dir.y, 1e-4);
  float distance = (uCameraPos.y - uSea.w) / down;
  float3 horizon = uHorizon.rgb * brightening(dir);
  if (distance <= 0.0) {
    return horizon;
  }
  float2 at = uCameraPos.xz + dir.xz * distance;
  float ripple = valueNoise(at * 0.9 + float2(uZenith.w * 0.21, uZenith.w * 0.15));
  ripple = lerp(0.5, ripple, saturate(1.0 - distance / 70.0));
  float3 sea = uSea.rgb * (0.92 + 0.16 * ripple);
  /* At a low angle the sea shows more of the sky. */
  float low = 1.0 - saturate(down);
  sea = lerp(sea, horizon, 0.45 * low * low * low);
  return seaHaze(sea, horizon, distance, at);
}

/* ------------------------------------------------------------------------
 * The fuller sky of ultra quality: air that deepens overhead and pales and
 * warms towards the horizon, a sun that glows with rays round it, a moon with
 * stars on the dark side of the sky round it, and clouds with shape, lit from
 * the sun's side. Every colour comes from the same uniforms as the plain sky,
 * so a skin's colours carry through, and at the horizon itself the sky is the
 * haze's colour exactly, as the plain sky's is, so far ground and sea melt
 * into it in every direction.
 * ---------------------------------------------------------------------- */

/* A quarter turn and a little, between one layer of noise and the next, so
 * the layers' squares do not line up. */
static const float2x2 kLayerTurn = float2x2(0.80, -0.60, 0.60, 0.80);

float lightness(float3 c) {
  return dot(c, float3(0.2126, 0.7152, 0.0722));
}

/* Four layers of noise, 0..1; fine evens out the two finest, 0 to 1, where a
 * pixel covers more than their detail. */
float layeredNoise(float2 p, float fine) {
  float n = valueNoise(p) * 0.5333;
  p = mul(kLayerTurn, p) * 2.03 + float2(17.1, 3.4);
  n += valueNoise(p) * 0.2667;
  p = mul(kLayerTurn, p) * 2.01 + float2(5.2, 31.7);
  n += lerp(0.5, valueNoise(p), fine) * 0.1333;
  p = mul(kLayerTurn, p) * 2.04 + float2(23.9, 11.3);
  n += lerp(0.5, valueNoise(p), fine) * 0.0667;
  return n;
}

/* The first two layers of layeredNoise alone, for working out which side of
 * a cloud faces the sun. */
float roughNoise(float2 p) {
  float n = valueNoise(p) * 0.5333;
  p = mul(kLayerTurn, p) * 2.03 + float2(17.1, 3.4);
  n += valueNoise(p) * 0.2667;
  return n + 0.2;
}

/* The sun's colour with its brightness taken out, 1 at its strongest. */
float3 sunHue() {
  float3 c = max(uMarkColour[0].rgb, 0.0);
  return c / max(max(c.r, max(c.g, c.b)), 1e-3);
}

/* How far round the horizon dir is from a mark: 1 facing it, 0 facing away,
 * not counting how high either is. */
float facingRound(float3 dir, float3 way) {
  float2 a = dir.xz / max(length(dir.xz), 1e-4);
  float2 b = way.xz / max(length(way.xz), 1e-4);
  /* Held to 0..1: a rounding just under 0 would be raised to a power. */
  return saturate(0.5 + 0.5 * dot(a, b));
}

/* The air: the plain sky's horizon and overhead colours, made deeper
 * overhead and paler and warmer low down, warmest round the sun and cooler
 * and darker round the moon. At the horizon it is the haze's colour
 * exactly. */
float3 ultraAir(float3 dir) {
  float up = saturate(dir.y);
  float b = brightening(dir);
  float3 horizon = uHorizon.rgb * b;
  float3 zenith = uZenith.rgb * b;
  /* Overhead the sky's colour runs deeper than the plain sky's: darker, and
   * further from the horizon's colour. */
  float3 deep = max(zenith * 0.80 + (zenith - horizon) * 0.22, 0.0);
  float3 air = lerp(horizon, zenith, 1.0 - pow(1.0 - up, 2.4));
  air = lerp(air, deep, smoothstep(0.20, 1.0, up));
  /* Low down the air is paler: the light has come through more of it. */
  float low = exp(-up / 0.10);
  air = lerp(air, horizon * 1.06 + 0.015, 0.45 * low);
  /* Warm towards the sun, most of all low down round it; a broad warmth on
   * that whole side of the sky and a stronger one close to it. */
  float3 hue = sunHue();
  float towardsSun = saturate(dot(dir, uMarkWay[0].xyz));
  float sunSide = facingRound(dir, uMarkWay[0].xyz);
  float warm = (0.12 * pow(sunSide, 3.0) + 0.30 * pow(towardsSun, 6.0)) *
               pow(1.0 - up, 3.0);
  float3 deepHue = hue * hue;
  float3 warmed = air * deepHue / max(lightness(deepHue), 1e-3);
  air = lerp(air, warmed * 0.97, saturate(warm * 2.2));
  /* Cooler and darker round the moon, more so higher up. */
  float moonSide = pow(facingRound(dir, uMarkWay[1].xyz), 2.0);
  float cool = moonSide * (0.25 + 0.45 * smoothstep(0.0, 0.5, up));
  air *= lerp(float3(1.0, 1.0, 1.0), float3(0.66, 0.73, 0.92), cool);
  /* Opposite the low sun, a faint warm band some way above the horizon over
   * the cooler sky below it. */
  float belt = smoothstep(0.04, 0.10, up) * (1.0 - smoothstep(0.12, 0.26, up));
  air = lerp(air, air * lerp(float3(1.0, 1.0, 1.0), sunHue(), 0.6) * 1.08,
             belt * moonSide * 0.45);
  /* The haze band: the last few degrees above the horizon turn into the
   * haze's own colour, which the far ground and the sea also turn into. */
  float band = smoothstep(0.0, 0.045, up);
  return lerp(horizon, air, band * band * (3.0 - 2.0 * band));
}

/* Stars, a fixed scatter in the sky round the eye: the way dir looks picks
 * a square on one of the six faces of a cube round the eye, and the square,
 * a whole number, picks whether it has a star, where in it and how bright.
 * Each star is drawn as a soft spot about a pixel wide whatever the
 * picture's size (pixel: how far dir turns from one pixel to the next), so
 * one keeps its brightness as the camera turns and does not sparkle. */
float3 ultraStars(float3 dir, float pixel) {
  static const float kSquares = 100.0; /* across a face from middle to edge */
  float3 a = abs(dir);
  float2 uv;
  float face;
  if (a.x >= a.y && a.x >= a.z) {
    uv = dir.yz / a.x;
    face = dir.x > 0.0 ? 0.0 : 1.0;
  } else if (a.y >= a.z) {
    uv = dir.xz / a.y;
    face = dir.y > 0.0 ? 2.0 : 3.0;
  } else {
    uv = dir.xy / a.z;
    face = dir.z > 0.0 ? 4.0 : 5.0;
  }
  float2 at = uv * kSquares;
  float2 square = floor(at) + float2(face * 401.0, face * 173.0);
  float pick = hash21(square);
  if (pick > 0.07) {
    return float3(0.0, 0.0, 0.0);
  }
  float2 place = 0.30 + 0.40 * float2(hash21(square + float2(17.0, 3.0)),
                                      hash21(square + float2(5.0, 29.0)));
  float2 off = frac(at) - place;
  /* A pixel's width in squares. */
  float width = pixel * kSquares;
  float radius = max(0.75 * width, 0.02);
  float spot = exp(-dot(off, off) / (2.0 * radius * radius));
  /* Most are faint; a few are bright. Too small to draw cleanly where a
   * pixel covers much of a square. */
  float bright = 0.08 + 1.4 * pow(1.0 - pick / 0.07, 8.0);
  bright *= 1.0 - smoothstep(0.18, 0.40, width);
  float tint = hash21(square + float2(41.0, 7.0));
  float3 colour = lerp(float3(0.80, 0.88, 1.0), float3(1.0, 0.92, 0.80), tint);
  return colour * bright * spot;
}

/* How much of the sky is the sun's or the moon's glow, added over all else
 * in it: for the sun a bright ring close round it that blooms, a wide soft
 * halo and faint rays; for the moon a softer, smaller glow. */
float3 ultraGlow(float3 dir, int m) {
  float towards = dot(dir, uMarkWay[m].xyz);
  /* How far round from the mark's middle dir is, as an angle (near enough:
   * the chord), and that in the mark's half widths. */
  float chord = sqrt(max(2.0 - 2.0 * towards, 0.0));
  float widths = chord / max(uMarkWay[m].w, 1e-4);
  float3 colour = uMarkColour[m].rgb;
  float kind = uMarkUp[m].w;
  float3 glow;
  if (kind > 1.5) {
    /* An image: a plain glow in the mark's colour, as strong as the skin's
     * glow asks. */
    glow = colour * uMarkRight[m].w *
           (0.30 * exp(-chord / 0.10) + 0.10 * exp(-chord / 0.40));
  } else if (m == 0) {
    float strength = uMarkRight[0].w / 0.35;
    float ring = 0.70 * exp(-max(widths - 1.0, 0.0) * 1.8);
    float halo = 0.12 * exp(-chord / 0.05) + 0.04 * exp(-chord / 0.30);
    /* Rays: brighter and darker spokes round the sun, from noise round a
     * circle, so they join up all the way round; one set turns slowly. */
    float2 across = float2(dot(dir, uMarkRight[0].xyz),
                           dot(dir, uMarkUp[0].xyz));
    float2 circle = across / max(length(across), 1e-5);
    float spokes = valueNoise(circle * 6.0 + float2(11.3, 4.1)) * 0.55 +
                   valueNoise(circle * 13.0 + float2(3.1, 17.9) +
                              uZenith.w * 0.015) * 0.45;
    float rays = pow(saturate(spokes), 4.0) * 0.30 * exp(-chord / 0.22) *
                 smoothstep(1.3, 3.0, widths) * step(0.0, towards);
    /* The glow further out is warmer than the sun itself. */
    float3 warmer = colour * lerp(float3(1.0, 1.0, 1.0), sunHue(),
                                  smoothstep(1.0, 6.0, widths));
    glow = warmer * strength * (ring + halo + rays);
  } else {
    float strength = uMarkRight[1].w / 0.25;
    glow = colour * strength *
           (0.35 * exp(-max(widths - 1.0, 0.0) * 1.4) +
            0.10 * exp(-chord / 0.12));
  }
  return glow;
}

/* A mark's disc at ultra quality: as markColour, with the sun's disc much
 * brighter than white and darker towards its rim. */
float4 ultraMarkColour(int m, float2 at, float along, float4 image) {
  float4 colour = markColour(m, at, along, image);
  if (uMarkUp[m].w < 0.5) {
    float d = length(at);
    float rim = sqrt(saturate(1.0 - d * d));
    colour.rgb *= 2.2 * lerp(0.72, 1.0, rim);
  }
  return colour;
}

/* A cloud's colour from how thick it is where dir looks and how much
 * thicker it is a little towards the sun (lit, -1..1): the side facing the
 * sun bright and warm, the side away and the underside shaded towards the
 * sky's colour, and its thin edges bright when it is close in front of the
 * sun. */
float3 ultraCloudColour(float3 dir, float thick, float lit, float3 air) {
  float b = brightening(dir);
  float3 white = lerp(uHorizon.rgb * b, uCloud.rgb * b, 0.82);
  float3 hue = sunHue();
  float3 sunny = white * (1.06 + 0.10 * hue) + hue * 0.06;
  float3 shade = lerp(white * 0.70, air * 0.85, 0.35);
  float light = saturate(0.55 + 0.75 * lit - 0.40 * thick);
  float3 colour = lerp(shade, sunny, light);
  float towardsSun = saturate(dot(dir, uMarkWay[0].xyz));
  colour += uMarkColour[0].rgb * pow(towardsSun, 10.0) * (1.0 - thick) * 0.9;
  return colour;
}

/* The fuller sky above the horizon at ultra quality (pixel: as ultraStars;
 * sheetFine: how much of the finest detail the clouds overhead keep). */
float3 ultraSkyColour(float3 dir, float pixel, float2 sheetAt,
                      float sheetFine, float4 south) {
  float3 air = ultraAir(dir);
  float up = saturate(dir.y);
  float3 sky = air;

  /* Stars on the dark side of the sky round the moon, fading out towards
   * the bright side, down into the haze and where the sky is too light. */
  float moonSide = facingRound(dir, uMarkWay[1].xyz);
  float starry = smoothstep(0.62, 0.97, moonSide) *
                 smoothstep(0.015, 0.10, up) *
                 saturate(1.25 - 1.6 * lightness(air));
  if (starry > 0.0) {
    sky += ultraStars(dir, pixel) * starry;
  }
  float3 clear = air;

  if ((uHorizon.w > 0.0 || uWrite.y > 0.0) && dir.y > 0.002 &&
      uWrite.z < 1.0) {
    float level = max(length(dir.xz), 1e-4);
    float east = smoothstep(0.05, 0.85, laid(dir).x / level);
    float gather = lerp(1.0, east, uCloud.w);
    float time = uZenith.w;
    /* Which way along the sky a step towards the sun is. */
    float2 sunFlat = uMarkWay[0].xz / max(length(uMarkWay[0].xz), 1e-4);

    /* High thin wisps over all the sky, drawn out in long streaks: a layer
     * above the clouds' sheet, so they stay with any clouds at all. */
    if (uWrite.y > 0.0 && dir.y > 0.02) {
      float2 high = dir.xz / (dir.y + 0.10) * 1.6 +
                    float2(time * 0.004, time * 0.0013);
      high = mul(float2x2(0.94, 0.34, -0.34, 0.94), high) *
             float2(0.55, 2.6);
      float streak = roughNoise(high) - 0.2;
      streak *= 0.65 + 0.35 * valueNoise(high * float2(3.0, 0.9) + 9.1);
      float wisp = smoothstep(0.48, 0.80, streak) *
                   smoothstep(0.02, 0.22, dir.y) * 0.30 * uWrite.y *
                   lerp(0.6, 1.0, gather);
      float3 wispColour = lerp(air, ultraCloudColour(dir, 0.0, 0.4, air),
                               0.8);
      sky = lerp(sky, wispColour, wisp);
    }

    /* Clouds on a level sheet overhead, as the plain sky's, with shape:
     * the sheet's pattern pushed about by a coarser one so they are not
     * round blobs, thicker and more of them in the east. */
    if (uHorizon.w > 0.0 && dir.y > 0.012) {
      float2 at = sheetAt;
      at += (float2(valueNoise(at * 0.45 + 2.3),
                    valueNoise(at * 0.45 + 8.7)) - 0.5) * 0.9;
      float n = layeredNoise(at, sheetFine);
      float start = 0.55 - 0.12 * east * uCloud.w;
      /* Far off, where a pixel covers more than the finest detail, the
       * edges are softer and the clouds fainter, so they run together into
       * a haze and not into specks. */
      float soft = 1.0 - sheetFine;
      float cloud = smoothstep(start - 0.06 * soft, start + 0.16 + 0.10 * soft,
                               n) * (1.0 - 0.35 * soft);
      float thick = smoothstep(start + 0.06, start + 0.30, n);
      float lit = (n - roughNoise(at + sunFlat * 0.30)) * 4.0;
      cloud *= smoothstep(0.012, 0.16, dir.y) * gather * uHorizon.w;
      sky = lerp(sky, ultraCloudColour(dir, thick, lit, air), cloud * 0.92);
    }

    /* The bank of cloud low over the eastern horizon, heaped up: its top
     * rises and falls along the horizon and is billowed by finer noise. The
     * sun is to its north, so its north sides and tops are lit. */
    float around = atan2(laid(dir).x, -laid(dir).z);
    float bankOn = east * uCloud.w * uWrite.y *
                   (1.0 - smoothstep(0.12, 0.30, dir.y));
    if (bankOn > 0.0) {
      float2 low = float2(around * 13.0 - time * 0.003, dir.y * 15.0);
      float top = 0.05 + 0.19 * pow(valueNoise(float2(around * 2.4 -
                                                      time * 0.0007, 4.7)),
                                    1.5);
      float n = layeredNoise(low, 1.0);
      /* Thick low down, thinning to nothing at the top of the heap. */
      float heap = n + 0.55 - 0.85 * smoothstep(0.0, 1.0, dir.y / top);
      float cloud = smoothstep(0.50, 0.58, heap);
      float thick = smoothstep(0.55, 0.85, heap);
      /* Towards the sun is towards the north, back round the way. */
      float lit = (n - roughNoise(low + float2(-0.30, -0.15))) * 4.0 +
                  0.6 * smoothstep(0.2, 1.0, dir.y / top) - 0.30 *
                  (1.0 - smoothstep(0.0, 0.03, dir.y));
      float3 colour = ultraCloudColour(dir, thick * 0.4, lit, air);
      /* Far off, so hazy, and more so low down. */
      colour = lerp(colour, air, 0.10 + 0.40 * (1.0 - smoothstep(0.0, 0.03,
                                                                 dir.y)));
      cloud *= bankOn * smoothstep(0.002, 0.02, dir.y);
      sky = lerp(sky, colour, cloud * 0.95);
    }
  }
  if (uWrite.z > 0.0) {
    sky = lerp(sky, southCloudSky(dir, clear, sheetAt, south), uWrite.z);
  }
  return sky;
}

/* The far sea at ultra quality is the same water as ultra quality's water
 * on the map (scene3d.frag.hlsl): the same ripples, the sky reflected off
 * them and the sun's glint, so the two meet without a line. These are that
 * shader's functions of the same names. */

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

float2 waterLayer(float2 p, float f, float2 turn, float2 drift, float weight,
                  float time, float pixel, inout float lost) {
  float fade = 1.0 - smoothstep(0.10, 0.40, pixel * f);
  lost += weight * weight * (1.0 - fade);
  if (fade <= 0.0) {
    return float2(0.0, 0.0);
  }
  float2 q = float2(p.x * turn.x - p.y * turn.y, p.x * turn.y + p.y * turn.x);
  float2 g = noiseSlope(q * f + drift * time).yz;
  return float2(g.x * turn.x + g.y * turn.y, -g.x * turn.y + g.y * turn.x) *
         (weight * fade);
}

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

float3 waterSkyAlong(float3 dir, float3 horizon, float3 overhead,
                     float3 sunWay, float3 sunColour, float brightening) {
  float up = saturate(abs(dir.y));
  float brighter = 1.0 + brightening * -laid(dir).z;
  float3 sky = lerp(horizon, overhead, 1.0 - pow(1.0 - up, 2.4));
  sky = lerp(sky, horizon * 1.06 + 0.015, 0.45 * exp(-up / 0.10));
  float towards = saturate(dot(dir, sunWay));
  return sky * brighter + sunColour * (0.30 * pow(towards, 12.0));
}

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

float waterFresnel(float3 n, float3 toEye) {
  return 0.02 + 0.98 * pow(1.0 - saturate(dot(n, toEye)), 5.0);
}

/* The far sea at ultra quality (pixel: how far dir turns from one pixel to
 * the next): open water with the sky and the sun's glitter on it, hazy far
 * off, and inside the map the haze alone, as the plain one. */
float3 ultraGroundColour(float3 dir, float pixel) {
  float down = max(-dir.y, 1e-4);
  float distance = (uCameraPos.y - uSea.w) / down;
  float3 horizon = uHorizon.rgb * brightening(dir);
  if (distance <= 0.0) {
    return horizon;
  }
  float2 at = uCameraPos.xz + dir.xz * distance;
  /* How much of the sea a pixel covers there, the longest way. */
  float footprint = distance * pixel / max(down, 1e-3);
  float rough;
  float2 slope = waterSlope(at, uZenith.w, 1.0, 1.0, footprint, rough);
  float3 n = normalize(float3(-slope.x, 1.0, -slope.y));
  float3 toEye = -dir;
  float3 sunWay = uMarkWay[0].xyz;
  float3 sunColour = uMarkColour[0].rgb * float3(1.06, 1.05, 1.07) *
                     (uMarkRight[0].w / 0.35);
  float3 mirrored = waterSkyAlong(reflect(dir, n), uHorizon.rgb, uZenith.rgb,
                                  sunWay, sunColour, uCameraPos.w);
  /* As soft a reflection as the water on the map gives (scene3d_palette.h). */
  mirrored = lerp(lightness(mirrored).xxx, mirrored, uUltra.y);
  float fresnel = waterFresnel(n, toEye);
  /* The sea's colour as it is given, the palette's unless a skin gives
   * another, as the far water on the map turns into. */
  float3 body = uSea.rgb;
  float3 sea = lerp(body, mirrored, max(fresnel, uUltra.z)) +
               sunColour * waterGlint(n, toEye, sunWay, rough, at, uZenith.w) *
                   uUltra.w;
  return seaHaze(sea, horizon, distance, at);
}

float4 ultraMain(float3 dir) {
  /* How far dir turns from one pixel to the next, worked out here where every
   * pixel still takes the same path. */
  float pixel = length(fwidth(dir));
  /* Where the eye's line meets the clouds' sheet, as the plain sky's, and
   * how much of the sheet a pixel covers there. */
  float rise = max(dir.y, 0.012);
  float2 sheetAt = dir.xz / rise * 3.2 + uCameraPos.xz * 0.004 +
                   float2(uZenith.w * 0.006, uZenith.w * 0.002);
  float2 reach = fwidth(sheetAt);
  float sheetFine = 1.0 - smoothstep(0.06, 0.20, max(reach.x, reach.y));

  float northAlong, southAlong;
  float2 northAt = markAt(dir, 0, northAlong);
  float2 southAt = markAt(dir, 1, southAlong);
  float4 northImage = uNorthImage.Sample(uNorthSampler,
                                         float2(0.5, 0.5) +
                                             northAt * float2(0.5, -0.5));
  float4 southImage = uSouthImage.Sample(uSouthSampler,
                                         float2(0.5, 0.5) +
                                             southAt * float2(0.5, -0.5));
  float4 north = ultraMarkColour(0, northAt, northAlong, northImage);
  float4 south = ultraMarkColour(1, southAt, southAlong, southImage);
  /* The south-cloud layout draws the south mark under its clouds. */
  float4 southUnder = south;
  south.a *= 1.0 - uWrite.z;

  float above = smoothstep(-0.004, 0.004, dir.y);
  float3 colour = float3(0.0, 0.0, 0.0);
  if (above > 0.0) {
    colour += ultraSkyColour(dir, pixel, sheetAt, sheetFine, southUnder) *
              above;
  }
  if (above < 1.0) {
    colour += ultraGroundColour(dir, pixel) * (1.0 - above);
  }
  /* The glows over everything, the clouds too, fading out a little below
   * the horizon, where the far sea is hazy. */
  float glowDown = lerp(0.30, 1.0, smoothstep(-0.03, 0.03, dir.y));
  colour += (ultraGlow(dir, 0) + ultraGlow(dir, 1)) * glowDown;
  /* The marks over everything else, so the way round is never hidden. */
  colour = lerp(colour, north.rgb, saturate(north.a) * above);
  colour = lerp(colour, south.rgb, saturate(south.a) * above);
  return float4(colour, uWrite.x);
}

float4 main(FragmentInput input) : SV_Target0 {
  float4 far = mul(uInvViewProj, float4(input.uv.x * 2.0 - 1.0,
                                        1.0 - input.uv.y * 2.0, 1.0, 1.0));
  float3 dir = normalize(far.xyz / far.w - uCameraPos.xyz);
  if (uUltra.x > 0.5) {
    return ultraMain(dir);
  }
  /* The marks are worked out for every pixel, so their images are read with
   * the steps between neighbouring pixels known. */
  float northAlong, southAlong;
  float2 northAt = markAt(dir, 0, northAlong);
  float2 southAt = markAt(dir, 1, southAlong);
  float4 northImage = uNorthImage.Sample(uNorthSampler,
                                         float2(0.5, 0.5) +
                                             northAt * float2(0.5, -0.5));
  float4 southImage = uSouthImage.Sample(uSouthSampler,
                                         float2(0.5, 0.5) +
                                             southAt * float2(0.5, -0.5));
  float4 north = markColour(0, northAt, northAlong, northImage);
  float4 south = markColour(1, southAt, southAlong, southImage);
  /* The two halves run into each other across the horizon. */
  float above = smoothstep(-0.004, 0.004, dir.y);
  float3 colour = float3(0.0, 0.0, 0.0);
  if (above > 0.0) {
    colour += skyColour(dir, north, south) * above;
  }
  if (above < 1.0) {
    colour += groundColour(dir) * (1.0 - above);
  }
  return float4(colour, uWrite.x);
}
