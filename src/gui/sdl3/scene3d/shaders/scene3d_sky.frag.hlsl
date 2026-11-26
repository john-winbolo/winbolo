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
                             take the place of */
  float4   uCloud;        /* rgb: the clouds' colour, white unless a skin
                             gives another; w: how far they gather in the
                             east, 0 spread evenly to 1 none elsewhere */
};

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

/* How much brighter the sky and the haze are looking along dir: more due
 * north, less due south, as much as overhead to the east and west. */
float brightening(float3 dir) {
  return 1.0 + uCameraPos.w * -dir.z;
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

float3 skyColour(float3 dir, float4 north, float4 south) {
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
  if ((uHorizon.w > 0.0 || uWrite.y > 0.0) && dir.y > 0.002) {
    /* How far round to the east dir looks: 1 due east, 0 due north and due
     * south and anywhere west. Clouds gather there by uCloud.w. */
    float level = max(length(dir.xz), 1e-4);
    float east = smoothstep(0.05, 0.85, dir.x / level);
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
    float around = atan2(dir.x, -dir.z);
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
  /* The marks over everything else in the sky, the clouds too, so the way
   * round is never hidden. */
  sky = lerp(sky, north.rgb, saturate(north.a));
  sky = lerp(sky, south.rgb, saturate(south.a));
  return sky;
}

float3 groundColour(float3 dir) {
  float down = max(-dir.y, 1e-4);
  float distance = (uCameraPos.y - uSea.w) / down;
  float3 horizon = uHorizon.rgb * brightening(dir);
  if (distance <= 0.0) {
    return horizon;
  }
  float2 at = uCameraPos.xz + dir.xz * distance;
  /* How far outside the map the point is, in squares. */
  float2 beyond = max(max(-at, at - 256.0), 0.0);
  float outside = saturate(max(beyond.x, beyond.y) / 3.0);
  float ripple = valueNoise(at * 0.9 + float2(uZenith.w * 0.21, uZenith.w * 0.15));
  ripple = lerp(0.5, ripple, saturate(1.0 - distance / 70.0));
  float3 sea = uSea.rgb * (0.92 + 0.16 * ripple);
  /* At a low angle the sea shows more of the sky. */
  float low = 1.0 - saturate(down);
  sea = lerp(sea, horizon, 0.45 * low * low * low);
  float haze = 1.0 - exp(-distance / 150.0);
  sea = lerp(sea, horizon, haze);
  return lerp(horizon, sea, outside);
}

float4 main(FragmentInput input) : SV_Target0 {
  float4 far = mul(uInvViewProj, float4(input.uv.x * 2.0 - 1.0,
                                        1.0 - input.uv.y * 2.0, 1.0, 1.0));
  float3 dir = normalize(far.xyz / far.w - uCameraPos.xyz);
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
