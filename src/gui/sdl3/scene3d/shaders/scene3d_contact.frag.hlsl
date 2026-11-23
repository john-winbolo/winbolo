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

/* Finds the creases of a finished scene from how far each pixel is from the
 * eye, which the scene's alpha holds: where a wall, a cliff, a tree or a tank meets the ground, the ground
 * on one side of a pixel and the thing on the other are both nearer than a
 * flat surface through the pixel would be, by an amount that is large for
 * how far off they are. The answer is 1 in the open and
 * less in a crease, and the last pass darkens the picture by it. The uniform
 * block is Scene3dContactUniforms in scene3d_gpu.c and must match it byte
 * for byte.
 *
 * One over the distance changes evenly across a flat surface seen at any
 * angle, so a pair of samples either side of a pixel cancel on flat ground
 * and nothing level is ever darkened.
 *
 * A tree thinned round a tank or a builder (the fragment shader's uFadeAt)
 * has its distance in the alpha as less than nothing. A crease found on one
 * is let go by as much as it is thinned, so none is drawn over what shows
 * through it, and none where the thinning begins.
 *
 * Regenerate scene3d_shaders.inc with tools/build_scene3d_shaders.py after
 * any change. */

Texture2D    uDistance : register(t0, space2);
SamplerState uSampler  : register(s0, space2);

cbuffer ContactUniforms : register(b0, space3) {
  float4 uReach; /* xy: how far in uv a sample lies from a pixel one unit
                    from the eye; z: the smallest reach in uv (v);
                    w: the largest */
  float4 uDepth; /* x: the reach at one unit in squares, which turns how much
                    nearer a sample is into how steeply it stands over the
                    pixel; y: a sample further than this from the pixel in
                    distance is something else and is ignored; z: pixels
                    beyond this distance are left alone; w: strength */
  float4x4 uInvViewProj;
  float4 uEye;    /* xyz: the eye */
  float4 uLook;   /* xyz: the way the eye looks, unit */
  float4 uFade;   /* x: how many of uFadeAt; w: how far past its reach the
                     thinning dies away */
  float4 uFadeAt[16]; /* xz: where trees are thinned; w: how far round */
};

/* How thinned trees are at a pixel `here` from the eye, as the fragment
 * shader works it out. */
float thinnedHere(float2 uv, float here) {
  int count = int(uFade.x + 0.5);
  if (count == 0) {
    return 0.0;
  }
  float4 farPoint = mul(uInvViewProj, float4(uv.x * 2.0 - 1.0,
                                             1.0 - uv.y * 2.0, 1.0, 1.0));
  float3 ray = normalize(farPoint.xyz / farPoint.w - uEye.xyz);
  float facing = max(dot(ray, uLook.xyz), 0.001);
  float2 at = uEye.xz + ray.xz * (here / facing);
  float most = 0.0;
  for (int i = 0; i < count && i < 16; i++) {
    float away = length(at - uFadeAt[i].xz);
    most = max(most, 1.0 - smoothstep(uFadeAt[i].w, uFadeAt[i].w + uFade.w,
                                       away));
  }
  return most;
}

struct FragmentInput {
  float2 uv : TEXCOORD0;
};

float4 main(FragmentInput input) : SV_Target0 {
  float marked = uDistance.SampleLevel(uSampler, input.uv, 0.0).a;
  float here = abs(marked);
  if (here <= 0.0 || here > uDepth.z) {
    return float4(1.0, 1.0, 1.0, 1.0);
  }
  static const float2 kWay[4] = {
    float2(1.0, 0.0), float2(0.707, 0.707), float2(0.0, 1.0),
    float2(-0.707, 0.707)
  };
  float scale = clamp(uReach.y / here, uReach.z, uReach.w) / uReach.y;
  float2 reach = uReach.xy * scale;
  float crease = 0.0;
  for (int i = 0; i < 4; i++) {
    /* Two rings: every other direction reaches half as far. */
    float ring = (i & 1) ? 0.55 : 1.0;
    float2 off = kWay[i] * reach * ring;
    float a = abs(uDistance.SampleLevel(uSampler, input.uv + off, 0.0).a);
    float b = abs(uDistance.SampleLevel(uSampler, input.uv - off, 0.0).a);
    if (a <= 0.0 || b <= 0.0 || abs(a - here) > uDepth.y ||
        abs(b - here) > uDepth.y) {
      continue;
    }
    float nearer = ((1.0 / a + 1.0 / b) * 0.5 - 1.0 / here) * here * here;
    /* How steeply the two stand over the pixel, less a little so that
     * gentle ground and the grain of the numbers count for nothing. */
    float steep = nearer / (uDepth.x * scale * here * ring);
    crease += saturate((steep - 0.24) * 2.0);
  }
  if (marked < 0.0) {
    crease *= 1.0 - thinnedHere(input.uv, here);
  }
  float open = 1.0 - uDepth.w * saturate(crease * 0.4);
  return float4(open, open, open, 1.0);
}
