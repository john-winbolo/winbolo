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
 * direction; run across and then down it is an even blur. Ultra quality has
 * two more: 2 smears the corners' shading, keeping to one distance, and 3
 * shrinks a picture to half its size for the wider glow. And 4 smears as 1
 * does, alpha too, for the final pass's blurs of ground out of sight and by
 * distance, at any quality that finishes its frames. The uniform block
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
  float4 uUltra;  /* x: 1 takes the bright part as ultra quality does
                     (ultraBright); yz: where the sun is, in uv; w: how
                     strong the shafts of light from it are, 0 for none */
  float4 uSun;    /* rgb: the sun's colour; w: width over height */
};

/* A pixel of the scene as the bright part takes it: capped at 8, so one
 * very bright pixel does not flicker as it moves, and nothing below
 * nothing or not a number, which the smears would spread into a disc. Of
 * the two sides of each comparison the number is kept, so a part that is
 * not a number comes out 0 on Direct3D. */
float3 usable(float3 c) {
  return min(max(c, float3(0.0, 0.0, 0.0)), float3(8.0, 8.0, 8.0));
}

/* Ultra quality's bright part: what is brighter than white, as the plain
 * step takes it, and with the sun near the picture, shafts of its light:
 * the open sky between a pixel and the sun, less where something stands in
 * the way, brightest close round it, and over what is drawn in front of
 * the sky more than over the sky. */
float3 ultraBright(float2 uv) {
  float3 sum = float3(0.0, 0.0, 0.0);
  for (int dy = 0; dy < 2; dy++) {
    for (int dx = 0; dx < 2; dx++) {
      float2 at = uv + (float2(dx, dy) * 2.0 - 1.0) * uParams.xy;
      float3 c = usable(uSource.SampleLevel(uSampler, at, 0.0).rgb);
      float bright = max(c.r, max(c.g, c.b));
      sum += c * smoothstep(uParams.w, uParams.w + 0.7, bright);
    }
  }
  float3 bright = sum * 0.25;
  if (uUltra.w > 0.0) {
    float2 toSun = uUltra.yz - uv;
    float2 square = toSun * float2(uSun.w, 1.0);
    float apart = length(square);
    /* Further than this from the sun nothing shines. */
    float reach = 1.0 - smoothstep(0.15, 0.85, apart);
    if (reach > 0.0) {
      /* The first step a fixed part of the way along, by where the pixel
       * is, so the steps' edges do not show as rings. */
      uint2 cell = uint2(uv / uParams.xy * 0.25) & 3u;
      float start = float((cell.x * 2u + cell.y * 3u) & 3u) * 0.25;
      float clear = 0.0;
      [unroll] for (int i = 0; i < 12; i++) {
        float t = (float(i) + start) / 12.0;
        float along = uSource.SampleLevel(uSampler, uv + toSun * t, 0.0).a;
        clear += along > 50000.0 ? 1.0 : 0.0;
      }
      clear /= 12.0;
      /* Over the open sky itself, which draws its own glow round the sun,
       * only a little. */
      float sky = uSource.SampleLevel(uSampler, uv, 0.0).a > 50000.0 ? 0.15
                                                                     : 1.0;
      float shaft = clear * clear * reach * reach * exp(-apart * 4.0) * sky;
      bright += uSun.rgb * shaft * uUltra.w;
    }
  }
  return bright;
}

struct FragmentInput {
  float2 uv : TEXCOORD0;
};

float4 main(FragmentInput input) : SV_Target0 {
  if (uParams.z > 3.5) {
    /* The smear below, of all four of a picture's parts: a blurred picture
     * that keeps how much of it there is in alpha (blurSource). */
    static const float kEven[5] = { 0.2270, 0.1946, 0.1216, 0.0541, 0.0162 };
    float4 all = uSource.SampleLevel(uSampler, input.uv, 0.0) * kEven[0];
    for (int i = 1; i < 5; i++) {
      float2 off = uStep.xy * float(i);
      all += uSource.SampleLevel(uSampler, input.uv + off, 0.0) * kEven[i];
      all += uSource.SampleLevel(uSampler, input.uv - off, 0.0) * kEven[i];
    }
    return all;
  }
  if (uParams.z > 2.5) {
    /* Half the size: four samples between the source's pixels. */
    float3 sum = float3(0.0, 0.0, 0.0);
    for (int dy = 0; dy < 2; dy++) {
      for (int dx = 0; dx < 2; dx++) {
        float2 at = input.uv + (float2(dx, dy) - 0.5) * uParams.xy;
        sum += uSource.SampleLevel(uSampler, at, 0.0).rgb;
      }
    }
    return float4(sum * 0.25, 1.0);
  }
  if (uParams.z > 1.5) {
    /* The corners' shading in red and its distance in green: a sample at
     * a different distance is something else, and counts for nothing. A
     * distance of -1 is shading not known, which counts for nothing and is
     * filled in from what is known round it, as -2 once it is, which counts
     * for half as much again. Blue, where a tree is thinned, is smeared
     * evenly. */
    static const float kNear[5] = { 0.2270, 0.1946, 0.1216, 0.0541, 0.0162 };
    float3 centre = uSource.SampleLevel(uSampler, input.uv, 0.0).rgb;
    float2 middle = centre.rg;
    float thinned = centre.b * kNear[0];
    bool unknown = middle.y < 0.0;
    float tolerance = 0.03 * middle.y + 0.05;
    float shade = unknown ? 0.0 : middle.x * kNear[0];
    float weights = unknown ? 0.0 : kNear[0];
    for (int i = 1; i < 5; i++) {
      float2 off = uStep.xy * float(i);
      float3 a = uSource.SampleLevel(uSampler, input.uv + off, 0.0).rgb;
      float3 b = uSource.SampleLevel(uSampler, input.uv - off, 0.0).rgb;
      thinned += (a.b + b.b) * kNear[i];
      float wa, wb;
      if (unknown) {
        wa = kNear[i] * (a.y >= 0.0 ? 1.0 : a.y < -1.5 ? 0.5 : 0.0);
        wb = kNear[i] * (b.y >= 0.0 ? 1.0 : b.y < -1.5 ? 0.5 : 0.0);
      } else {
        wa = a.y < 0.0 ? 0.0
             : kNear[i] * saturate(1.0 - abs(a.y - middle.y) / tolerance);
        wb = b.y < 0.0 ? 0.0
             : kNear[i] * saturate(1.0 - abs(b.y - middle.y) / tolerance);
      }
      shade += a.x * wa + b.x * wb;
      weights += wa + wb;
    }
    if (unknown) {
      return weights > 0.0 ? float4(shade / weights, -2.0, thinned, 1.0)
                           : float4(middle, thinned, 1.0);
    }
    return float4(shade / weights, middle.y, thinned, 1.0);
  }
  if (uParams.z < 0.5 && uUltra.x > 0.5) {
    return float4(ultraBright(input.uv), 1.0);
  }
  if (uParams.z < 0.5) {
    float3 sum = float3(0.0, 0.0, 0.0);
    for (int dy = 0; dy < 2; dy++) {
      for (int dx = 0; dx < 2; dx++) {
        float2 at = input.uv + (float2(dx, dy) * 2.0 - 1.0) * uParams.xy;
        /* One very bright pixel must not flicker as it moves: capped
         * (usable). */
        float3 c = usable(uSource.SampleLevel(uSampler, at, 0.0).rgb);
        float bright = max(c.r, max(c.g, c.b));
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
