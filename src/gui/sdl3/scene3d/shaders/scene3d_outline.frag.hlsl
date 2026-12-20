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

/* The line round a tank or a builder where trees or walls hide it, drawn
 * over the whole picture once everything else is in it. It reads the cut
 * mask (scene3d_gpu.c, scene3dCutMask): r 1 inside a tank's or a builder's
 * silhouette, g 1 where a thinned tree's or a wall's pixel stands in front
 * of what is there, b which colour the line is, a quarter for each of
 * uColour's four. Its alpha is 1 where that pixel is a wall's.
 * A pixel outside every silhouette is drawn in that colour when a pixel of
 * a silhouette with a tree in front of it lies within uLine.x pixels, and
 * darker when one lies within a pixel more, so the line stands out from
 * light and dark trees alike. Everything else is left as it is.
 *
 * With uLine.x below 0 it instead sets the depth to the farthest wherever a
 * wall hides a silhouette, and nothing else, so the tank or the builder
 * can be drawn again there (scene3dWallsSeeThrough); its pipeline writes no
 * colour. The line's own pipeline takes no depth. */

Texture2D<float4> uMask        : register(t0, space2);
SamplerState      uMaskSampler : register(s0, space2);

cbuffer OutlineUniforms : register(b0, space3) {
  float4 uColour[4]; /* rgb: the line's colour for b of 1, 2, 3 and 4
                        quarters: the player's own tank, an ally's, an
                        enemy's, a builder */
  float4 uLine;      /* x: how wide the line is, pixels; y: how much of
                        its colour the darker edge keeps; zw: the mask's
                        width and height */
};

struct FragmentInput {
  float2 uv    : TEXCOORD0;
  float4 pixel : SV_Position;
};

struct FragmentOutput {
  float4 colour : SV_Target0;
  float  depth  : SV_Depth;
};

FragmentOutput main(FragmentInput input) {
  FragmentOutput o;
  int2 at = int2(input.pixel.xy);
  int2 last = int2(uLine.zw) - 1;
  o.depth = 1.0;
  if (uLine.x < 0.0) {
    float4 cut = uMask.Load(int3(at, 0));
    if (cut.r < 0.5 || cut.a < 0.5) {
      discard;
    }
    o.colour = float4(0.0, 0.0, 0.0, 0.0);
    return o;
  }
  if (uMask.Load(int3(at, 0)).r > 0.5) {
    discard;
  }
  float width = uLine.x;
  int reach = int(width + 1.5);
  float nearest = 1e9;
  float which = 0.0;
  for (int dy = -reach; dy <= reach; dy++) {
    for (int dx = -reach; dx <= reach; dx++) {
      float away = float(dx * dx + dy * dy);
      if (away >= nearest) {
        continue;
      }
      float4 m = uMask.Load(int3(clamp(at + int2(dx, dy), int2(0, 0), last), 0));
      if (m.r > 0.5 && m.g > 0.5) {
        nearest = away;
        which = m.b;
      }
    }
  }
  float across = sqrt(nearest);
  if (across > width + 1.0) {
    discard;
  }
  int k = clamp(int(which * 4.0 + 0.5) - 1, 0, 3);
  float3 rgb = uColour[k].rgb;
  if (across > width) {
    rgb *= uLine.y;
  }
  o.colour = float4(rgb, 1.0);
  return o;
}
