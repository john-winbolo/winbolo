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
 * Ultra quality shades corners its own way (ultraOpen), and passes the
 * distance on in green for the smoothing that follows. It reads the
 * distances from an image of their own where the frame drew one (uUltra.w):
 * the same numbers as the alpha, but full floats. The alpha's half floats
 * keep eleven bits, a step of a 256th of a square at four squares off,
 * which is about what flat ground changes by from one row of pixels to the
 * next, and the slope ultraOpen takes from neighbouring pixels then tilts
 * row by row and shades flat ground in bands.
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
  float4 uUltra;  /* x: 1 shades corners as ultra quality does
                     (ultraOpen); y: how far round a pixel it looks, in
                     squares; z: strength; w: 1 when the image read is the
                     image of distances, whose red is the distance, and 0
                     when it is the scene, whose alpha is */
  float4 uSize;   /* xy: the width and height in pixels of the image read,
                     twice this one's; z: the
                     reach in v of one square one unit from the eye; w: not
                     used */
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

/* The distance at uv, mixed from the four pixels round it as the sampler
 * mixes them. The image of distances is mixed here, in full floats, from
 * the pixels themselves: not every device filters an image of 32-bit floats,
 * and one that does may round what it returns. */
float distanceAt(float2 uv) {
  if (uUltra.w < 0.5) {
    return uDistance.SampleLevel(uSampler, uv, 0.0).a;
  }
  float2 pos = uv * uSize.xy - 0.5;
  float2 base = floor(pos);
  float2 f = pos - base;
  int2 most = int2(uSize.xy) - 1;
  int2 p0 = clamp(int2(base), int2(0, 0), most);
  int2 p1 = clamp(int2(base) + 1, int2(0, 0), most);
  float a = uDistance.Load(int3(p0.x, p0.y, 0)).r;
  float b = uDistance.Load(int3(p1.x, p0.y, 0)).r;
  float c = uDistance.Load(int3(p0.x, p1.y, 0)).r;
  float d = uDistance.Load(int3(p1.x, p1.y, 0)).r;
  return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

/* Where in the world the surface at uv is, `along` from the eye along the
 * way the eye looks. */
float3 ultraPlace(float2 uv, float along) {
  float4 farPoint = mul(uInvViewProj, float4(uv.x * 2.0 - 1.0,
                                             1.0 - uv.y * 2.0, 1.0, 1.0));
  float3 ray = normalize(farPoint.xyz / farPoint.w - uEye.xyz);
  return uEye.xyz + ray * (along / max(dot(ray, uLook.xyz), 0.001));
}

/* Ultra quality's corners: how much of the open sky above a pixel's surface
 * the things round it hide. The surface's slope comes from the distances of
 * the pixels beside it, from whichever side is nearer to it so an edge does
 * not bend it. Eight places in a small ball round it, turned by a fixed
 * pattern of the pixel's place on the screen, each count by how far it rises
 * over the surface and nothing when it is further from the pixel than the
 * ball reaches, so a tank in front of far ground darkens nothing round it.
 * Returns 1 in the open; the next pass smooths it, keeping to one distance. */
float ultraOpen(float2 uv, float here) {
  float2 texel = 1.0 / uSize.xy;
  float3 at = ultraPlace(uv, here);
  float right = abs(distanceAt(uv + float2(texel.x, 0.0)));
  float left  = abs(distanceAt(uv - float2(texel.x, 0.0)));
  float down  = abs(distanceAt(uv + float2(0.0, texel.y)));
  float up    = abs(distanceAt(uv - float2(0.0, texel.y)));
  float3 across = abs(right - here) < abs(left - here)
      ? ultraPlace(uv + float2(texel.x, 0.0), right) - at
      : at - ultraPlace(uv - float2(texel.x, 0.0), left);
  float3 downward = abs(down - here) < abs(up - here)
      ? ultraPlace(uv + float2(0.0, texel.y), down) - at
      : at - ultraPlace(uv - float2(0.0, texel.y), up);
  float3 facing = normalize(cross(downward, across));
  if (dot(facing, uEye.xyz - at) < 0.0) {
    facing = -facing;
  }
  float reach = uUltra.y;
  /* The ball's radius on the screen, in v, kept to a few pixels at least and
   * a twentieth of the picture at most. */
  float spread = clamp(reach * uSize.z / here, 2.5 * texel.y, 0.05);
  float2 squash = float2(uSize.y / uSize.x, 1.0);
  /* A fixed pattern of 4 by 4 of this image's pixels turns each pixel's
   * eight places. */
  uint2 pixel = uint2(uv * uSize.xy * 0.5) & 3u;
  static const float kTurn[16] = {
    0.0,    0.5,    0.125,  0.625,
    0.75,   0.25,   0.875,  0.375,
    0.1875, 0.6875, 0.0625, 0.5625,
    0.9375, 0.4375, 0.8125, 0.3125
  };
  float turn = kTurn[pixel.y * 4u + pixel.x] * 6.2831853;
  float hidden = 0.0;
  [unroll] for (int i = 0; i < 8; i++) {
    float angle = turn + float(i) * 2.3999632;
    float outward = sqrt((float(i) + 0.5) / 8.0);
    float2 off = float2(cos(angle), sin(angle)) * outward * spread * squash;
    float2 there = uv + off;
    float along = abs(distanceAt(there));
    if (along <= 0.0 || along > 50000.0) {
      continue;
    }
    float3 way = ultraPlace(there, along) - at;
    float apart2 = dot(way, way);
    float rise = dot(facing, way) * rsqrt(max(apart2, 1e-6));
    float within = saturate(1.0 - apart2 / (reach * reach));
    hidden += saturate(rise - 0.12) * within;
  }
  return 1.0 - uUltra.z * saturate(hidden * (3.0 / 8.0));
}

float4 main(FragmentInput input) : SV_Target0 {
  float marked = distanceAt(input.uv);
  float here = abs(marked);
  if (uUltra.x > 0.5) {
    /* The distance goes along for the smoothing that follows. */
    if (here <= 0.0 || here > uDepth.z) {
      return float4(1.0, here, 0.0, 1.0);
    }
    /* Where a tree is thinned the distance is the tree's and not that of
     * what shows through it: the shading there is unknown, -1 in green,
     * and blue says so, which the smoothing spreads round it so that the
     * last pass leaves the shading out round the thinned trees, and does
     * not draw their outline over what shows through. */
    if (marked < 0.0) {
      return float4(1.0, -1.0, 1.0, 1.0);
    }
    return float4(ultraOpen(input.uv, here), here, 0.0, 1.0);
  }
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
