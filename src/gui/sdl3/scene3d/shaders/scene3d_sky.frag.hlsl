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
 * the horizon rising to a deeper blue, a sun with a glow round it where the
 * light comes from, and a few soft clouds. Below it, outside the map, the
 * sea running out to the horizon; inside the map, where nothing has been
 * drawn because nothing is known, the haze's colour alone. The uniform block
 * is Scene3dSkyUniforms in scene3d_gpu.c and must match it byte for byte.
 *
 * Regenerate scene3d_shaders.inc with tools/build_scene3d_shaders.py after
 * any change. */

cbuffer SkyUniforms : register(b0, space3) {
  float4x4 uInvViewProj; /* clip space back to world space */
  float4   uCameraPos;   /* xyz */
  float4   uToSun;       /* xyz: unit, towards the sun; w: how bright its
                            disc is */
  float4   uHorizon;     /* rgb: the sky at the horizon, the haze's colour;
                            w: how strongly clouds are drawn, 0..1 */
  float4   uZenith;      /* rgb: the sky overhead; w: the time in seconds */
  float4   uSea;         /* rgb: the sea; w: its level */
  float4   uSunColour;   /* rgb; w: the alpha to write, which in a frame
                            finished afterwards is a distance beyond
                            everything */
  float4   uCloud;       /* rgb: the clouds' colour, white unless a skin
                            gives another */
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

float3 skyColour(float3 dir) {
  float up = saturate(dir.y);
  float3 sky = lerp(uHorizon.rgb, uZenith.rgb, 1.0 - pow(1.0 - up, 2.4));
  float towards = saturate(dot(dir, uToSun.xyz));
  /* A wide warm glow, a tight one, and the disc. */
  float glow = 0.22 * pow(towards, 12.0) + 0.55 * pow(towards, 180.0);
  sky += uSunColour.rgb * glow;
  sky += uSunColour.rgb * uToSun.w * smoothstep(0.99935, 0.99965, towards);
  if (uHorizon.w > 0.0 && dir.y > 0.012) {
    /* Clouds lie on a level sheet far overhead and drift with the time. They
     * are placed by where the eye's line meets the sheet, measured from the
     * eye, so the numbers stay small. */
    float2 at = dir.xz / dir.y * 3.2 + uCameraPos.xz * 0.004 +
                float2(uZenith.w * 0.006, uZenith.w * 0.002);
    float cover = valueNoise(at) * 0.60 + valueNoise(at * 2.3 + 7.1) * 0.28 +
                  valueNoise(at * 5.1 + 3.7) * 0.12;
    float cloud = smoothstep(0.52, 0.74, cover);
    /* They thin out to nothing towards the horizon. */
    cloud *= smoothstep(0.012, 0.16, dir.y);
    float3 white = lerp(uHorizon.rgb, uCloud.rgb, 0.80) *
                   (0.92 + 0.12 * smoothstep(0.60, 0.90, cover));
    sky = lerp(sky, white, cloud * 0.85 * uHorizon.w);
  }
  return sky;
}

float3 groundColour(float3 dir) {
  float down = max(-dir.y, 1e-4);
  float distance = (uCameraPos.y - uSea.w) / down;
  if (distance <= 0.0) {
    return uHorizon.rgb;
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
  sea = lerp(sea, uHorizon.rgb, 0.45 * low * low * low);
  float haze = 1.0 - exp(-distance / 150.0);
  sea = lerp(sea, uHorizon.rgb, haze);
  return lerp(uHorizon.rgb, sea, outside);
}

float4 main(FragmentInput input) : SV_Target0 {
  float4 far = mul(uInvViewProj, float4(input.uv.x * 2.0 - 1.0,
                                        1.0 - input.uv.y * 2.0, 1.0, 1.0));
  float3 dir = normalize(far.xyz / far.w - uCameraPos.xyz);
  /* The two halves run into each other across the horizon. */
  float above = smoothstep(-0.004, 0.004, dir.y);
  float3 colour = float3(0.0, 0.0, 0.0);
  if (above > 0.0) {
    colour += skyColour(dir) * above;
  }
  if (above < 1.0) {
    colour += groundColour(dir) * (1.0 - above);
  }
  return float4(colour, uSunColour.w);
}
