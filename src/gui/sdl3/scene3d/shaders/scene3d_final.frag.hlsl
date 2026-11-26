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

/* The last step of a frame: the scene, drawn with brightness that may go
 * over white, becomes the picture. The top and bottom of the frame are
 * blurred a little for the look of a model photographed close up, creases
 * are darkened, the glow is added, and brightness over white is folded back
 * under it. Clouds drift on a level sheet: with the eye above it they are
 * between the eye and the ground, over everything drawn, with a faint shadow
 * on the ground beneath them; with the eye below it they are overhead,
 * seen from below where the eye looks up, with no shadow, gathered in the
 * east and kept off the marks in the sky. The uniform block
 * is Scene3dFinalUniforms in scene3d_gpu.c and must match it byte for byte.
 *
 * Regenerate scene3d_shaders.inc with tools/build_scene3d_shaders.py after
 * any change. */

Texture2D    uScene        : register(t0, space2);
SamplerState uSceneSampler : register(s0, space2);
Texture2D    uGlow         : register(t1, space2);
SamplerState uGlowSampler  : register(s1, space2);
Texture2D    uOpen         : register(t2, space2);
SamplerState uOpenSampler  : register(s2, space2);

cbuffer FinalUniforms : register(b0, space3) {
  float4 uPicture; /* x: width over height; y: how much glow is added;
                      z: the brightness the fold begins at; w: exposure */
  float4 uBlur;    /* x: the blur's widest radius as a part of the height,
                      0 for none; y: half the height of the sharp band across
                      the middle, as a part of the height; zw: the place kept
                      sharp, in uv */
  float4 uSharp;   /* x: the radius round that place that stays sharp, as a
                      part of the height; y: one over the width of a cloud,
                      in squares; z: 1 when the sheet is above the eye */
  float4 uCloudEye;  /* xyz: the eye; w: the height of the clouds' sheet */
  float4 uCloudLook; /* xyz: the way the eye looks, unit; w: how thick the
                        clouds are, 0 for none */
  float4 uCloudSun;  /* xyz: towards the sun, unit; w: the time in seconds */
  float4x4 uInvViewProj; /* clip space back to world space */
  float4 uCloudColour;   /* rgb: what multiplies the clouds' colour, white
                            unless a skin gives another; w: how far the
                            clouds overhead gather in the east, 0 spread
                            evenly to 1 none elsewhere */
  float4 uMarkClear[2];  /* xyz: unit, towards each mark in the sky; w: the
                            cosine of how far round it the clouds overhead
                            are kept off it */
  float4 uTone;          /* x: 1 folds brightness over white back as ultra
                            quality does (filmFold); yzw not used */
};

struct FragmentInput {
  float2 uv : TEXCOORD0;
};

/* The same whole-number hash and noise as scene3d_sky.frag.hlsl. */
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

/* How much cloud covers a point of the sheet, given in squares across the
 * map, 0..1. The pattern drifts with the time, a square and a bit a second.
 * Past 0.66 is cloud, which is a small part of the sheet: separate little
 * clouds with clear ground between them, and not a covering. */
float cloudCover(float2 at) {
  float2 p = (at + float2(1.2, 0.4) * uCloudSun.w) * uSharp.y;
  float n = valueNoise(p) * 0.60 + valueNoise(p * 2.3 + 7.1) * 0.28 +
            valueNoise(p * 5.1 + 3.7) * 0.12;
  return n;
}

/* cloudCover with its two finer layers of detail each kept by 0..1 and the
 * rest of them evened out, for where a pixel covers more than that detail. */
float cloudCoverKept(float2 at, float middle, float fine) {
  float2 p = (at + float2(1.2, 0.4) * uCloudSun.w) * uSharp.y;
  return valueNoise(p) * 0.60 +
         lerp(0.5, valueNoise(p * 2.3 + 7.1), middle) * 0.28 +
         lerp(0.5, valueNoise(p * 5.1 + 3.7), fine) * 0.12;
}

/* Ultra quality's fold, as film takes light: up to knee a colour is left as
 * it was drawn; above it the brightest of its three parts comes towards
 * white along a long shoulder and the other two keep their share of it, so
 * a bright colour stays its colour where it would have gone flat white.
 * Only the very brightest is bleached part of the way to white, as the
 * middle of a fire is. */
float3 filmFold(float3 colour, float knee) {
  float peak = max(colour.r, max(colour.g, colour.b));
  if (peak <= knee) {
    return colour;
  }
  float over = (peak - knee) / (1.0 - knee);
  float folded = knee + (1.0 - knee) * over / (1.0 + over);
  float3 kept = colour * (folded / peak);
  float bleach = 0.7 * smoothstep(1.4, 3.6, peak);
  return lerp(kept, float3(folded, folded, folded), bleach);
}

float4 main(FragmentInput input) : SV_Target0 {
  float2 uv = input.uv;
  float4 here = uScene.SampleLevel(uSceneSampler, uv, 0.0);
  float3 colour = here.rgb;
  /* A tree thinned round a tank or a builder has its distance as less than
   * nothing (scene3d.frag.hlsl). */
  here.a = abs(here.a);

  if (uBlur.x > 0.0) {
    float amount = smoothstep(uBlur.y, 0.5, abs(uv.y - 0.5));
    float2 fromSharp = (uv - uBlur.zw) * float2(uPicture.x, 1.0);
    amount *= smoothstep(uSharp.x, uSharp.x * 1.8, length(fromSharp));
    float radius = amount * uBlur.x;
    if (radius > 0.0004) {
      /* Twelve more samples on two rings. */
      static const float2 kRing[6] = {
        float2(1.0, 0.0),   float2(0.5, 0.866),   float2(-0.5, 0.866),
        float2(-1.0, 0.0),  float2(-0.5, -0.866), float2(0.5, -0.866)
      };
      float2 reach = float2(radius / uPicture.x, radius);
      float3 sum = colour;
      for (int i = 0; i < 6; i++) {
        sum += uScene.SampleLevel(uSceneSampler, uv + kRing[i] * reach, 0.0).rgb;
        sum += uScene.SampleLevel(uSceneSampler,
                                  uv + kRing[i].yx * reach * 0.5, 0.0).rgb;
      }
      colour = sum / 13.0;
    }
  }

  /* Creases: 1 in the open, less where things meet. */
  colour *= uOpen.SampleLevel(uOpenSampler, uv, 0.0).r;

  /* The clouds. The scene's alpha is how far along the way the eye looks
   * each pixel's surface is, and a cloud is drawn only where the sheet is
   * nearer than that. Nothing of this is done without them. */
  float cloud = 0.0;
  float thick = 0.0;
  bool overhead = uSharp.z > 0.5;
  if (uCloudLook.w > 0.0) {
    float4 farPoint = mul(uInvViewProj, float4(uv.x * 2.0 - 1.0,
                                               1.0 - uv.y * 2.0, 1.0, 1.0));
    float3 ray = normalize(farPoint.xyz / farPoint.w - uCloudEye.xyz);
    float facing = max(dot(ray, uCloudLook.xyz), 0.001);
    /* A faint shadow on the ground under a cloud: the sheet looked at from
     * the ground towards the sun. Not on the sky, and not with the clouds
     * overhead. */
    if (!overhead && here.a < 50000.0) {
      float3 at = uCloudEye.xyz + ray * (here.a / facing);
      float rise = max(uCloudEye.w - at.y, 0.0);
      float2 under = at.xz + uCloudSun.xz * (rise / max(uCloudSun.y, 0.3));
      float shade = smoothstep(0.66, 0.74, cloudCover(under));
      colour *= 1.0 - 0.22 * uCloudLook.w * shade;
    }
    float drop = uCloudEye.y - uCloudEye.w;
    if (overhead) {
      /* Seen from below, only where the eye looks up. Low down the sheet is
       * seen nearly edge on and far off, where a pixel covers more of it
       * than the noise's finer detail: that detail is left out and the
       * clouds' edges softened by as much as a pixel covers, so the far ones
       * run together into a faint haze and not into specks and streaks, and
       * they fade out towards the horizon. How much a pixel covers comes
       * from how much the ray turns from one pixel to the next, worked out
       * here where every pixel still takes the same path. */
      float turn = length(fwidth(ray));
      if (ray.y > 0.001) {
        float along = -drop / ray.y;
        if (along * facing < here.a) {
          /* A pixel's reach on the sheet, in clouds. */
          float spread = along * turn / ray.y * uSharp.y;
          float n = cloudCoverKept(uCloudEye.xz + ray.xz * along,
                                   1.0 - smoothstep(0.12, 0.45, spread),
                                   1.0 - smoothstep(0.05, 0.20, spread));
          float soft = smoothstep(0.30, 1.20, spread);
          cloud = smoothstep(0.66 - 0.16 * soft, 0.74 + 0.06 * soft, n);
          cloud *= 1.0 - 0.5 * soft;
          thick = smoothstep(0.70, 0.86, n);
          cloud *= smoothstep(0.004, 0.10, ray.y);
          cloud *= 0.70 * uCloudLook.w;
          /* Gathered in the east, as the sky's own are, and kept off the
           * marks in the sky that tell the way round. */
          float level = max(length(ray.xz), 1e-4);
          float east = smoothstep(0.05, 0.85, ray.x / level);
          cloud *= lerp(1.0, east, uCloudColour.w);
          [unroll] for (int m = 0; m < 2; m++) {
            float towards = dot(ray, uMarkClear[m].xyz);
            cloud *= 1.0 - smoothstep(uMarkClear[m].w,
                                      lerp(uMarkClear[m].w, 1.0, 0.5),
                                      towards);
          }
        }
      }
    } else if (ray.y < -0.001) {
      float along = drop / -ray.y;
      if (along * facing < here.a) {
        float n = cloudCover(uCloudEye.xz + ray.xz * along);
        cloud = smoothstep(0.66, 0.74, n);
        thick = smoothstep(0.70, 0.86, n);
        /* Thinning out far off, where the sheet is seen edge on, and round
         * the place the picture keeps sharp, the player's tank, so what
         * is played stays in sight. */
        cloud *= 1.0 - smoothstep(3.0 * drop, 7.0 * drop, along);
        float2 fromSharp = (uv - uBlur.zw) * float2(uPicture.x, 1.0);
        cloud *= lerp(0.40, 1.0, smoothstep(0.08, 0.30, length(fromSharp)));
        cloud *= 0.62 * uCloudLook.w;
      }
    }
  }
  colour += uGlow.SampleLevel(uGlowSampler, uv, 0.0).rgb * uPicture.y;
  colour *= uPicture.w;
  /* Up to uPicture.z a colour is left exactly as it was drawn; above it the
   * rest of the way to white is approached and never passed. */
  float knee = uPicture.z;
  if (uTone.x > 0.5) {
    colour = filmFold(colour, knee);
  } else {
    float3 over = max(colour - knee, 0.0);
    colour = min(colour, knee) +
             (1.0 - knee) * (1.0 - exp(-over / (1.0 - knee)));
  }
  /* From above, white where the clouds are thick, a little blue-grey at
   * their edges; from below, a little greyer where they are thick. */
  float3 white = overhead
      ? lerp(float3(0.92, 0.94, 0.97), float3(0.80, 0.82, 0.86), thick)
      : lerp(float3(0.84, 0.88, 0.94), float3(1.0, 1.0, 1.0), thick);
  colour = lerp(colour, white * uCloudColour.rgb, cloud);
  return float4(colour, 1.0);
}
