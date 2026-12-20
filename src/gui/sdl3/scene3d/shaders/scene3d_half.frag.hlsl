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

/* The two passes round the half-size image of smoke and fire
 * (scene3d_gpu.c, scene3dHalfSmoke and scene3dHalfLay).
 *
 * Built with SCENE3D_HALF_DISTANCE defined (kScene3dHalfDistanceFrag) it
 * brings the solid picture's distances down to half the width and height: a
 * pixel stands for four, and takes the nearest of the four or the farthest
 * of them in turn, as the squares of a chessboard, so that both sides of
 * every edge are there in any two pixels side by side. The smoke is faded
 * and hidden against these.
 *
 * Without it (kScene3dHalfLayFrag) it lays the smoke over the full-size
 * picture. Where the solid things under a pixel's four nearest half-size
 * pixels are about as far off as each other the smoke is simply smoothed
 * between them. Where they are not, as along the outline of a tank, what
 * shows the nearer thing takes the smoke that was drawn against it, and what
 * shows the further one takes the smoke behind the nearer one too.
 *
 * Which of the two a pixel shows is not one answer but one for each of its
 * samples, and their distances can only be read averaged: a wing thinner
 * than a pixel reads as something between itself and the ground behind it.
 * So the depth test tells the samples apart, as it does for smoke drawn at
 * full size. The pass is drawn twice (uHow.w). The first time it is the
 * smoke behind the nearer thing, at a depth between the two things. The
 * second time it is the rest, at the depth of the smoke itself, so that a
 * sample nearer than the smoke keeps clear of it however its pixel reads.
 *
 * Regenerate scene3d_shaders.inc with tools/build_scene3d_shaders.py after
 * any change. */

struct FragmentInput {
  float2 uv    : TEXCOORD0;
  float4 pixel : SV_Position;
};

#ifdef SCENE3D_HALF_DISTANCE

Texture2D<float4> uSolid        : register(t0, space2);
SamplerState      uSolidSampler : register(s0, space2);

cbuffer HalfUniforms : register(b0, space3) {
  float4 uSize; /* the picture's width and height in pixels, and the
                   half-size images' */
  float4 uHow;
};

float4 main(FragmentInput input) : SV_Target0 {
  int2 at = int2(input.pixel.xy);
  int2 last = int2(uSize.xy) - 1;
  float near = 1.0e9;
  float far = 0.0;
  [unroll] for (int i = 0; i < 4; i++) {
    float d = abs(uSolid.Load(int3(min(at * 2 + int2(i & 1, i >> 1), last),
                                   0)).a);
    near = min(near, d);
    far = max(far, d);
  }
  float pick = ((at.x + at.y) & 1) != 0 ? near : far;
  return float4(pick, pick, pick, pick);
}

#else

/* The smoke: rgb its light, a how much of what is behind it shows. */
Texture2D<float4> uSmoke        : register(t0, space2);
SamplerState      uSmokeSampler : register(s0, space2);
/* The half-size distances the smoke was drawn against. */
Texture2D<float4> uNear         : register(t1, space2);
SamplerState      uNearSampler  : register(s1, space2);
/* How far off the smoke is, times how much it hides. */
Texture2D<float4> uAway         : register(t2, space2);
SamplerState      uAwaySampler  : register(s2, space2);
/* The solid picture's distances at full size, in alpha. */
Texture2D<float4> uSolid        : register(t3, space2);
SamplerState      uSolidSampler : register(s3, space2);

cbuffer HalfUniforms : register(b0, space3) {
  float4 uSize;
  float4 uHow;  /* y, z: a point's depth is y + z / its distance; w: 0 for the
                   smoke behind the nearer of two things, 1 for the rest */
};

/* Two things are taken as about as far off as each other within half of
 * this part of their distance, and less and less so to one and a half. */
#define SAME_PART 0.08
/* Where two things are in a pixel the smoke is taken as this part nearer
 * than its middle, so that smoke against a thing is not lost in it. */
#define SMOKE_NEARER 0.04

struct LayOutput {
  float4 colour : SV_Target0;
  float  depth  : SV_Depth;
};

/* The depth of a point `d` off. */
float depthAt(float d) {
  return saturate(uHow.y + uHow.z / max(d, 0.001));
}

/* 1 for two distances about the same, 0 for two that are not. */
float sameAs(float a, float b) {
  return saturate(1.5 - abs(a - b) / (max(min(a, b), 0.01) * SAME_PART));
}

/* The smoke drawn against things about `d` off, of four half-size pixels
 * whose shares of this pixel are `share`. */
float4 smokeAt(float d, float4 smoke[4], float away[4], float4 nears,
               float4 share, out float middle) {
  float4 sum = float4(0.0, 0.0, 0.0, 0.0);
  float far = 0.0, total = 0.0;
  [unroll] for (int i = 0; i < 4; i++) {
    float w = (share[i] + 0.001) * sameAs(nears[i], d);
    sum += smoke[i] * w;
    far += away[i] * w;
    total += w;
  }
  sum /= max(total, 1.0e-6);
  far /= max(total, 1.0e-6);
  middle = far / max(1.0 - sum.a, 1.0e-4);
  return sum;
}

/* Laid over the picture as rgb + picture * a. */
LayOutput main(FragmentInput input) {
  LayOutput output;
  int2 pixel = int2(input.pixel.xy);
  int2 last = int2(uSize.zw) - 1;
  float2 place = (float2(pixel) + 0.5) * 0.5 - 0.5;
  int2 corner = int2(floor(place));
  float2 part = place - float2(corner);
  int3 spots[4];
  float4 nears;
  [unroll] for (int i = 0; i < 4; i++) {
    spots[i] = int3(clamp(corner + int2(i & 1, i >> 1), int2(0, 0), last), 0);
    nears[i] = uNear.Load(spots[i]).r;
  }
  float solid = abs(uSolid.Load(int3(pixel, 0)).a);

  /* The four's distance just short of this pixel's and the one just past
   * it. */
  float below = -1.0, above = 1.0e9;
  [unroll] for (int j = 0; j < 4; j++) {
    if (nears[j] <= solid) {
      below = max(below, nears[j]);
    }
    if (nears[j] >= solid) {
      above = min(above, nears[j]);
    }
  }
  bool two = below >= 0.0 && above < 9.0e8 && sameAs(below, above) < 1.0;
  if (uHow.w < 0.5 && !two) {
    discard;
  }

  float4 smoke[4];
  float away[4];
  float most = 0.0;
  [unroll] for (int k = 0; k < 4; k++) {
    smoke[k] = uSmoke.Load(spots[k]);
    most = max(most, max(1.0 - smoke[k].a,
                         max(smoke[k].r, max(smoke[k].g, smoke[k].b))));
  }
  if (most < 0.0005) {
    discard;
  }
  [unroll] for (int m = 0; m < 4; m++) {
    away[m] = uAway.Load(spots[m]).r;
  }
  float4 share = float4((1.0 - part.x) * (1.0 - part.y),
                        part.x * (1.0 - part.y), (1.0 - part.x) * part.y,
                        part.x * part.y);
  float middle;
  /* With nothing short of this pixel, what is in it is nearer than all the
   * four saw, such as an aerial thinner than a pixel. */
  float4 front = smokeAt(below < 0.0 ? above : below, smoke, away, nears,
                         share, middle);
  if (uHow.w < 0.5) {
    float unused;
    float4 back = smokeAt(above, smoke, away, nears, share, unused);
    /* What has to be there for `front` over it to come to `back`. */
    float through = max(front.a, 0.002);
    output.colour = float4(max(back.rgb - front.rgb, 0.0) / through,
                           saturate(back.a / through));
    output.depth = depthAt((below + above) * 0.5);
    return output;
  }
  output.colour = front;
  /* Over every sample where all there is in the pixel is about as far off. */
  float4 apart = abs(nears - solid);
  bool flat = max(max(apart.x, apart.y), max(apart.z, apart.w)) <
              solid * SAME_PART * 0.5;
  output.depth = flat ? 0.0 : depthAt(middle * (1.0 - SMOKE_NEARER));
  return output;
}

#endif
