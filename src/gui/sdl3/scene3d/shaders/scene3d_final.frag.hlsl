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
 * are darkened, the glow is added, and brightness over white is folded back under it. The uniform
 * block is Scene3dFinalUniforms in scene3d_gpu.c and must match it byte for
 * byte.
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
                      part of the height */
};

struct FragmentInput {
  float2 uv : TEXCOORD0;
};

float4 main(FragmentInput input) : SV_Target0 {
  float2 uv = input.uv;
  float3 colour = uScene.SampleLevel(uSceneSampler, uv, 0.0).rgb;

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
  colour += uGlow.SampleLevel(uGlowSampler, uv, 0.0).rgb * uPicture.y;
  colour *= uPicture.w;
  /* Up to uPicture.z a colour is left exactly as it was drawn; above it the
   * rest of the way to white is approached and never passed. */
  float knee = uPicture.z;
  float3 over = max(colour - knee, 0.0);
  colour = min(colour, knee) + (1.0 - knee) * (1.0 - exp(-over / (1.0 - knee)));
  return float4(colour, 1.0);
}
