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

/* The two steps that make a frame's glow, chosen by uParams.z. The first
 * takes the bright part of the finished scene, what is brighter than white,
 * into a picture a quarter the size. The second smears that along one
 * direction; run across and then down it is an even blur. The uniform block
 * is Scene3dBloomUniforms in scene3d_gpu.c and must match it byte for byte.
 *
 * Regenerate scene3d_shaders.inc with tools/build_scene3d_shaders.py after
 * any change. */

Texture2D    uSource  : register(t0, space2);
SamplerState uSampler : register(s0, space2);

cbuffer BloomUniforms : register(b0, space3) {
  float4 uParams; /* xy: one pixel of the source in uv; z: 0 takes the bright
                     part, 1 smears; w: the brightness glow starts at */
  float4 uStep;   /* xy: the smear's step in uv */
};

struct FragmentInput {
  float2 uv : TEXCOORD0;
};

float4 main(FragmentInput input) : SV_Target0 {
  if (uParams.z < 0.5) {
    float3 sum = float3(0.0, 0.0, 0.0);
    for (int dy = 0; dy < 2; dy++) {
      for (int dx = 0; dx < 2; dx++) {
        float2 at = input.uv + (float2(dx, dy) * 2.0 - 1.0) * uParams.xy;
        float3 c = uSource.SampleLevel(uSampler, at, 0.0).rgb;
        float bright = max(c.r, max(c.g, c.b));
        /* One very bright pixel must not flicker as it moves: cap it. */
        c = min(c, float3(8.0, 8.0, 8.0));
        sum += c * smoothstep(uParams.w, uParams.w + 0.7, bright);
      }
    }
    return float4(sum * 0.25, 1.0);
  }
  static const float kWeight[5] = { 0.2270, 0.1946, 0.1216, 0.0541, 0.0162 };
  float3 sum = uSource.SampleLevel(uSampler, input.uv, 0.0).rgb * kWeight[0];
  for (int i = 1; i < 5; i++) {
    float2 off = uStep.xy * float(i);
    sum += uSource.SampleLevel(uSampler, input.uv + off, 0.0).rgb * kWeight[i];
    sum += uSource.SampleLevel(uSampler, input.uv - off, 0.0).rgb * kWeight[i];
  }
  return float4(sum, 1.0);
}
