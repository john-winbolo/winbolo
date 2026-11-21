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

/* The 3D view's vertex shader. The input is a Scene3dVertex; the uniform
 * block is Scene3dVertexUniforms in scene3d_gpu.c and must match it byte for
 * byte. Matrices arrive column-major and multiply column vectors.
 *
 * Regenerate scene3d_shaders.inc with tools/build_scene3d_shaders.py after
 * any change. */

cbuffer VertexUniforms : register(b0, space1) {
  float4x4 uViewProj;
  float4x4 uModel;
  float4   uAnim;  /* this draw's own motion: x and y how far the left and
                      right tracks have run (see SCENE3D_ANIM_* in
                      scene3d_gpu.h), z the gun's recoil 0..1, w how hard a
                      boat is pushing through the water 0..1 */
  float4   uClock; /* x: the time in seconds; y: how hard the wind blows;
                      z: how many of uClear are in use; w: 1 leaves out
                      the spare trees */
  float4   uClear[16]; /* places where trees are pushed over so that what
                          stands among them shows: x and z in world space,
                          in y the way it faces (radians clockwise from
                          north, or under -50 for no way at all), and in w
                          how far out the trees are pushed right over */
  float4   uEye;   /* xyz: the eye, in world space; w: how far from it a
                      whole tree has shrunk away into the crown that stands
                      in for it (0: trees are not shrunk) */
  float4   uMore;  /* x: how far from the eye the small things on the ground
                      have shrunk into it (0: they are not shrunk) */
};

struct VertexInput {
  float3 pos    : TEXCOORD0;
  float3 normal : TEXCOORD1;
  float2 uv     : TEXCOORD2;
  float4 colour : TEXCOORD3;
};

struct VertexOutput {
  float3 worldPos : TEXCOORD0;
  float3 normal   : TEXCOORD1;
  float2 uv       : TEXCOORD2;
  float4 colour   : TEXCOORD3;
  float  distance : TEXCOORD4; /* from the eye, along the way it looks */
  float2 extra    : TEXCOORD5; /* a track's links: how far round the loop this
                                  point has come, in links, and how blurred
                                  they are by speed, 0..1 */
  float4 clipPos  : SV_Position;
};

VertexOutput main(VertexInput input) {
  VertexOutput output;
  float3 pos = input.pos;
  float4 colour = input.colour;
  /* A vertex that names its material in v (SCENE3D_UV_MATERIAL) carries one
   * more number in u, counted down from -2: what it is depends on the
   * material. */
  float material = -1.0;
  float carried = 0.0;
  /* Leaves may have where their tree's trunk is added to v
   * (SCENE3D_LEAF_ANCHOR): 32 times a whole number, read back here by a
   * division by a power of two, which is exact on any hardware. */
  float anchor = 0.0;
  float2 uv = input.uv;
  if (input.uv.x < -1.5) {
    float named = floor(input.uv.y + 0.5);
    anchor = floor(named / 32.0);
    material = named - anchor * 32.0;
    carried = -2.0 - input.uv.x;
    uv.y = material;
  }
  output.extra = float2(0.0, 0.0);

  if (material > 7.5 && material < 8.5) {
    /* Track: the links run round the loop as the track does. */
    float run = pos.x < 0.0 ? uAnim.x : uAnim.y;
    float blur = floor(run * 0.5);
    output.extra = float2(carried * 12.0 + (run - 2.0 * blur), blur / 8.0);
  } else if (material > 10.5 && material < 11.5) {
    /* Gun: the barrel slides back into its mount. */
    pos.z += uAnim.z * 0.09 * carried;
  } else if (material > 11.5 && material < 12.5) {
    /* Bow wave: nothing of it shows on a boat that is not moving. */
    colour.a *= saturate(uAnim.w);
    pos.x *= 0.55 + 0.45 * saturate(uAnim.w);
  }
  /* A gun going off rocks the whole model back on its tracks. */
  pos.y -= pos.z * uAnim.z * 0.05;
  pos.z += uAnim.z * 0.025;

  float4 world = mul(uModel, float4(pos, 1.0));
  /* Where this vertex's tree stands, for a vertex that says (see anchor
   * above), and the vertex's own place for one that does not. */
  float anchorEast = floor(anchor / 128.0);
  float anchorSouth = anchor - anchorEast * 128.0;
  bool rooted = anchorEast > 0.5;
  float2 fromTrunk = rooted ? float2((anchorEast - 64.0) / 128.0,
                                     (anchorSouth - 64.0) / 128.0)
                            : float2(0.0, 0.0);
  float2 trunkAt = world.xz - fromTrunk;
  bool hidden = false;
  bool canopy = material > 14.5 && material < 15.5;
  bool leaves = material > 8.5 && material < 9.5;
  if (leaves || (material > 12.5 && material < 13.5) || canopy) {
    /* SCENE3D_CARRY_NO_SHADOW is for whoever sorts the triangles. */
    if (canopy && carried > 3.5) {
      carried -= 4.0;
    }
    /* A spare tree (SCENE3D_CARRY_SPARE) is left out of a frame that draws
     * fewer of them. */
    if (carried > 1.5) {
      carried -= 2.0;
      hidden = uClock.w > 0.5;
    }
    if (leaves && uEye.w > 0.0) {
      /* A whole tree shrinks towards the middle of its crown over the last
       * part of the way to uEye.w, where it is no longer drawn, so that it
       * goes into the crown that stands in for it and nothing changes at
       * once. Where its trunk is comes beside its material: two whole
       * numbers under 128. */
      float east = floor(anchor / 128.0);
      float south = anchor - east * 128.0;
      if (east > 0.5) {
        float up = 0.08 + 0.72 * pow(carried, 0.6667);
        float3 trunk = world.xyz - float3((east - 64.0) / 128.0,
                                           (up - 0.5) * 0.93,
                                           (south - 64.0) / 128.0);
        float away = length(trunk - uEye.xyz);
        float keep = 1.0 - smoothstep(uEye.w * 0.65, uEye.w, away);
        world.xyz = lerp(trunk, world.xyz, keep);
      }
    }
    /* Leaves, whole, as they are drawn far off, or in a forest's middle: the
     * wind leans a crown one way and back, more the higher up it is, in
     * gusts that cross the map. Squares are small numbers, so the sines here
     * are of small numbers too. */
    float t = uClock.x;
    float gust = 0.6 + 0.4 * sin(t * 0.31 + world.x * 0.11 + world.z * 0.07);
    float2 lean = float2(sin(t * 1.7 + world.x * 0.9 + world.z * 0.5),
                         cos(t * 1.3 + world.x * 0.4 - world.z * 0.8));
    world.xz += lean * (carried * 0.045 * gust * uClock.y);
    /* A tank or a builder among the trees is one the player may see, so
     * the trees round it are pushed over, away from it, each turning about
     * its own foot as a whole tree, and stand up again a little way off.
     * Round a tank they go over mostly to its two sides, as trees a tank
     * drives between would. `carried` rises with height, which gives back
     * how far up the tree this vertex is. */
    float low = 0.0;
    float2 from = float2(0.0, 0.0);
    float facing = -100.0;
    int count = int(uClock.z + 0.5);
    for (int i = 0; i < count && i < 16; i++) {
      float2 off = trunkAt - uClear[i].xz;
      float close = 1.0 - smoothstep(uClear[i].w, uClear[i].w + 0.75,
                                     length(off));
      if (close > low) {
        low = close;
        from = off;
        facing = uClear[i].y;
      }
    }
    if (low > 0.0 && canopy && !rooted) {
      /* The shade under a forest's crowns is no tree: it goes right down
       * to the ground, and says how dark it is in the length of its normal,
       * 1 for the ground's own colour to 2 for full shade. Lowered, it goes
       * back to the ground's colour, so the hollow round a tank has no dark
       * edge. */
      float up = pow(carried, 0.6667) * 0.72;
      world.y -= up * 0.97 * low;
      float shade = saturate(length(input.normal) - 1.0);
      colour.rgb *= lerp(float3(1.0, 1.0, 1.0), float3(2.0, 1.8, 1.4),
                         low * shade);
    } else if (low > 0.0) {
      /* Which way it goes over: straight away from a builder; from a tank,
       * with what lies ahead of it or behind counting for a third as much
       * as what lies to its side. */
      float2 way = from;
      float2 side = float2(1.0, 0.0);
      if (facing > -50.0) {
        float2 ahead = float2(sin(facing), -cos(facing));
        side = float2(cos(facing), sin(facing));
        way = side * dot(from, side) + ahead * (dot(from, ahead) * 0.35);
      }
      float span = length(way);
      way = span > 0.0001 ? way / span : side;
      /* How far up its tree the vertex is, and how far out from the trunk
       * the way the tree goes over. */
      float up = pow(carried, 0.6667) * (canopy ? 0.70 : 0.66);
      if (canopy && carried > 0.0) {
        up += 0.10;
      }
      float outward = dot(fromTrunk, way);
      float turn = low * 1.15;
      float c = cos(turn), s = sin(turn);
      world.xz += way * (outward * c + up * s - outward);
      world.y += up * c - outward * s - up;
    }
  } else if (material > 15.5 && material < 16.5) {
    /* Small things on the ground shrink into it over the last part of the
     * way to uMore.x, each to a point just under its foot: where that is
     * comes as a tree's trunk does, and how far up the vertex is in what it
     * carries. */
    float east = floor(anchor / 128.0);
    float south = anchor - east * 128.0;
    if (east > 0.5 && uMore.x > 0.0) {
      float3 foot = world.xyz - float3((east - 64.0) / 128.0, carried,
                                       (south - 64.0) / 128.0);
      float away = length(foot - uEye.xyz);
      float gone = smoothstep(uMore.x * 0.6, uMore.x, away);
      world.xyz = lerp(world.xyz, foot, gone);
    }
  } else if (material > 9.5 && material < 10.5) {
    /* Cloth: a wave runs along a flag from its pole, which stays still. */
    float t = uClock.x;
    float wave = sin(t * 7.0 - carried * 24.0 + world.x * 1.3);
    world.z += wave * carried * 0.32 * uClock.y;
    world.y += cos(t * 5.0 - carried * 17.0) * carried * 0.10 * uClock.y;
  }
  output.worldPos = world.xyz;
  /* The model matrices the view uses turn, move and scale evenly, so the
   * upper 3x3 is enough for a normal. */
  output.normal = mul((float3x3)uModel, input.normal);
  output.uv = uv;
  output.colour = colour;
  output.clipPos = mul(uViewProj, world);
  output.distance = output.clipPos.w;
  if (hidden) {
    /* Every corner of its triangles at one point outside the picture. */
    output.clipPos = float4(2.0, 2.0, 2.0, 1.0);
  }
  return output;
}
