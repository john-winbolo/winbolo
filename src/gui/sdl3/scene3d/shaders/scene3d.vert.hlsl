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
  float4   uClock; /* x: the time in seconds; y: a scale on how far the wind
                      moves trees and ground cover, 1 with the player's wind
                      setting on and 0 with it off (flags fly either way;
                      smoke drifts on the CPU and does not read it);
                      z: the water's own time, as the fragment shader's
                      uShadow.z; w: 1 leaves out the spare trees */
  float4   uEye;   /* xyz: the eye, in world space; w: how far from it a
                      whole tree has shrunk away into the crown that stands
                      in for it (0: trees are not shrunk) */
  float4   uMore;  /* x: how far from the eye the small things on the ground
                      have shrunk into it (0: they are not shrunk); y: how
                      many of uFlag a draw of the ground lowers, 0 in any
                      other draw; z: 1 at ultra quality, where boats moored
                      in the ground ride the swell; w: how many of uGrow a
                      draw of the ground grows, 0 in any other draw */
  float4   uTrackLeft;  /* a textured track's, x < 0: xy how far its
                           coordinates are moved, zw how far they move for
                           each square round the loop */
  float4   uTrackRight; /* the same for the track at x >= 0 */
  /* What pushes grass, reeds and flowers aside at ultra quality: x and y the
     world x and z of a tank or an explosion, z how far round it reaches, w 1
     for a tank, -1 for an explosion, 0 for none. */
  float4   uPush[8];
  /* For a tank: xy the world x and z where its trail ends, z how hard it
     pushes; for an explosion z alone, falling as it ages. */
  float4   uPushTail[8];
  /* A base's flag on its way down its pole or back up at ultra quality, or
     kept down for a dead base at high and ultra: x and y the base's square,
     z how far its cloth is lowered (SCENE3D_FLAGS_DOWN of them). */
  float4   uFlag[24];
  /* This draw's ride on the swell, a boat's at ultra quality: x how far it
     is lifted, y its nose up and z its right side down, radians. w the
     picture's height in pixels, for a seam's pipe (SCENE3D_MATERIAL_SEAM);
     0 as the light sees the mesh. */
  float4   uSwell;
  /* Trees growing on a square that has just become forest: x and y the
     square, z how far grown, 0..1, w the height of the ground at its
     middle. */
  float4   uGrow[8];
  /* Craters filling with water at ultra quality (scene3d_flood.h): x 1 in
     a draw of the ground while any square is filling, 0 otherwise; y 1 in a
     draw of the ground, whose vertices alone may carry the mark below, 0 in
     any other; z the entity builder's clock the flood map's times are on.
     And the flood map's window: x and y its north west corner, z its side
     in points. */
  float4   uFloodInfo;
  float4   uFloodWindow;
  /* A tank's barrel raised: x how far, radians, up at the front; y and z
     the height and z in the model's own space its gun parts turn about. x
     0 turns nothing. */
  float4   uGun;
  /* A tank's turret turned apart from its hull, to where the tank aims: x
     how far, radians clockwise seen from above; y and z the x and z in the
     model's own space it turns about. x 0 turns nothing. */
  float4   uTurret;
  /* The player's own tank, for the trees between it and the eye
     (occluderAt, below): xyz its middle, w how much of such a tree shows
     over the tank where trees hide it, which is more than 0; all 0 for no
     such tank, and as the light sees the mesh. */
  float4   uOccluder;
};

/* The flood map (scene3dFloodMapFill in scene3d_flood.h): for each point
 * half a square apart over its window, the time the water reaches it, the
 * ground's height, whether it is on a side the water pours in over, and 1
 * on a square filling, 0.5 round one, 0 elsewhere. Read with Load alone. */
Texture2D<float4> uFloodMap     : register(t0, space0);
SamplerState      uFloodSampler : register(s0, space0);

struct VertexInput {
  float3 pos    : TEXCOORD0;
  float3 normal : TEXCOORD1;
  float2 uv     : TEXCOORD2;
  float4 colour : TEXCOORD3;
  float2 tag    : TEXCOORD4;
};

struct VertexOutput {
  float3 worldPos : TEXCOORD0;
  float3 normal   : TEXCOORD1;
  float2 uv       : TEXCOORD2;
  float4 colour   : TEXCOORD3;
  float  distance : TEXCOORD4; /* from the eye, along the way it looks */
  float2 extra    : TEXCOORD5; /* a track's links: how far round the loop this
                                  point has come, in links, and how blurred
                                  they are by speed, 0..1; for a tree, x how
                                  much of it shows over the player's own
                                  tank (uOccluder.w) and y how far it stands
                                  between the eye and that tank, 0..1
                                  (occluderAt) */
  float2 tag      : TEXCOORD6; /* the material the vertex names, without
                                  where its tree's trunk is, or -1 for none;
                                  and what it carries */
  float2 smear    : TEXCOORD7; /* a textured track's: the way its texture is
                                  smeared at full blur, half a square of the
                                  loop in its coordinates; zero for anything
                                  else */
  nointerpolation float2 ground : TEXCOORD8; /* the texture coordinates as
                                  they are, for painted ground that names a
                                  skin's image in them (Ground images in
                                  scene3d_types.h): the same at every corner
                                  of such a triangle, and never blended */
  float  imageCut : TEXCOORD9; /* where a skin file's image's alpha cuts
                                  the part (Image alpha in scene3d_types.h):
                                  a pixel whose image alpha is under it is
                                  not drawn; 0 for none */
  float3 local    : TEXCOORD10; /* the point in the model's own space, the
                                  gun slid back with it, so that marks laid
                                  on a model by where they are move with
                                  it */
  nointerpolation float4 floodLayer : TEXCOORD11; /* ground round a crater
                                  filling with water: x 1 for its ground, 0
                                  for anything else; y which of the nine
                                  squares round the crater, 4 its own; z 1
                                  for the ground as it is now round one, 2
                                  for the ground as it was, 3 for ground as
                                  it is now drawn always, 0 for anything
                                  else; w 1 for a crater's own water, 0 for
                                  anything else */
  float4 clipPos  : SV_Position;
};

/* The long swell of the water at ultra quality: the first two layers of
 * waterSlope in scene3d.frag.hlsl, its long waves and its shorter ones, by
 * the same clock. Their height is each layer's noise less a half over its
 * size, so that their slope is how that height changes. scene3d_swell.c
 * works the same out for a tank's boat and must stay the same. */
float swellHash(float2 p) {
  uint2 q = asuint(int2(floor(p))) * uint2(1597334673u, 3812015801u);
  uint n = (q.x ^ q.y) * 1597334673u;
  return float(n >> 8) * (1.0 / 16777216.0);
}

float3 swellNoise(float2 p) {
  float2 i = floor(p);
  float2 f = p - i;
  float2 u = f * f * (3.0 - 2.0 * f);
  float2 du = 6.0 * f * (1.0 - f);
  float a = swellHash(i);
  float b = swellHash(i + float2(1.0, 0.0));
  float c = swellHash(i + float2(0.0, 1.0));
  float d = swellHash(i + float2(1.0, 1.0));
  float k = a - b - c + d;
  return float3(a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y,
                du * float2(b - a + k * u.y, c - a + k * u.x));
}

/* One layer: its height, and its slope east and south. */
float3 swellLayer(float2 p, float time, float f, float2 turn, float2 drift,
                  float weight) {
  float2 q = float2(p.x * turn.x - p.y * turn.y, p.x * turn.y + p.y * turn.x);
  float3 n = swellNoise(q * f + drift * time);
  return float3((n.x - 0.5) / f, n.y * turn.x + n.z * turn.y,
                -n.y * turn.y + n.z * turn.x) * weight;
}

/* How a boat with its middle at p rides the swell: how far it is lifted,
 * and the slope of its deck east and south, each held under its limit
 * (SCENE3D_SWELL_* in scene3d_swell.h). open and sea as waterSlope has
 * them: both 0 on a river, both 1 out on open sea. */
float3 boatSwell(float2 p, float time, float open, float sea) {
  float3 s = swellLayer(p, time, 0.31, float2(0.80, 0.60), float2(0.12, 0.20),
                        0.075 * open) +
             swellLayer(p, time, 0.83, float2(-0.47, 0.88),
                        float2(-0.28, 0.22), 0.070 * (0.30 + 0.70 * open));
  s *= 0.65 + 0.35 * sea;
  float lift = s.x * (0.25 / 0.03);
  float lean2 = dot(s.yz, s.yz) / (0.06 * 0.06);
  return float3(0.03 * lift / sqrt(1.0 + lift * lift),
                s.yz / sqrt(1.0 + lean2));
}

/* v leaned as scene3dModelLeanMatrix leans it: nose up by pitch about the x
 * axis, after right side down by roll about the z axis. */
float3 swellLean(float3 v, float pitch, float roll) {
  float cp = cos(pitch), sp = sin(pitch);
  float cr = cos(-roll), sr = sin(-roll);
  return float3(cr * v.x - sr * v.y,
                cp * sr * v.x + cp * cr * v.y - sp * v.z,
                sp * sr * v.x + sp * cr * v.y + cp * v.z);
}

/* Craters filling with water (scene3d_flood.h). floodSample blends the
 * flood map as scene3dFloodTimeAt blends a square's nine times, and
 * floodFill is scene3dFloodLocalAt's fill; the fragment shader has the
 * same, and they must stay the same. */
/* A seam's pipe (SCENE3D_MATERIAL_SEAM) is drawn no thinner than this many
 * pixels across. */
#define SEAM_MIN_PIXELS 1.0
#define FLOOD_FILL_DEPTH 0.20 /* SCENE3D_FLOOD_FILL_DEPTH */
#define FLOOD_POOL       0.25 /* SCENE3D_FLOOD_POOL */
#define FLOOD_RISE_RATE  2.4  /* SCENE3D_FLOOD_RISE_RATE */
#define FLOOD_RISE_DAMP  0.55 /* SCENE3D_FLOOD_RISE_DAMP */
#define FLOOD_SHAPE_LEAD 0.35 /* SCENE3D_FLOOD_SHAPE_LEAD */
#define FLOOD_SHAPE_LAG  0.25 /* SCENE3D_FLOOD_SHAPE_LAG */
#define FLOOD_NEW_AT     0.80 /* SCENE3D_FLOOD_NEW_AT */
#define FLOOD_SETTLE     3.2  /* SCENE3D_FLOOD_SETTLE */
#define FLOOD_REST_FADE  1.2  /* SCENE3D_FLOOD_REST_FADE */
#define FLOOD_MARK       32.0 /* SCENE3D_GROUND_FLOOD_MARK */
#define FLOOD_PAD        4.0  /* SCENE3D_GROUND_FLOOD_PAD */
#define FLOOD_NOW        144.0 /* SCENE3D_GROUND_FLOOD_NOW */
#define FLOOD_LIFT_STEP  16.0   /* SCENE3D_GROUND_FLOOD_LIFT_STEP */
#define FLOOD_LIFT_ZERO  1024.0 /* SCENE3D_GROUND_FLOOD_LIFT_ZERO */
#define FLOOD_LIFT_UNIT  1000.0 /* SCENE3D_GROUND_FLOOD_LIFT_UNIT */

/* The flood map blended between the four points round point p of the
 * world; all 0 outside its window. */
float4 floodSample(float2 p) {
  float side = uFloodWindow.z;
  float2 u = (p - uFloodWindow.xy) * 2.0;
  if (any(u < 0.0) || any(u > side - 1.0)) {
    return float4(0.0, 0.0, 0.0, 0.0);
  }
  float2 i0 = min(floor(u), side - 2.0);
  float2 f = u - i0;
  int2 a = int2(i0);
  float4 nw = uFloodMap.Load(int3(a, 0));
  float4 ne = uFloodMap.Load(int3(a + int2(1, 0), 0));
  float4 sw = uFloodMap.Load(int3(a + int2(0, 1), 0));
  float4 se = uFloodMap.Load(int3(a + int2(1, 1), 0));
  return lerp(lerp(nw, ne, f.x), lerp(sw, se, f.x), f.y);
}

/* How full the water is at a point it reached `age` seconds ago, from the
 * bed (0) to the river's level (1): low at first, then rising past the
 * level a little and settling back. */
float floodFill(float age) {
  if (age < 0.0) {
    return 0.0;
  }
  if (age >= FLOOD_SETTLE) {
    return 1.0;
  }
  float root = sqrt(1.0 - FLOOD_RISE_DAMP * FLOOD_RISE_DAMP);
  float wd = FLOOD_RISE_RATE * root;
  float rise = 1.0 - exp(-FLOOD_RISE_DAMP * FLOOD_RISE_RATE * age) *
                         (cos(wd * age) + FLOOD_RISE_DAMP / root * sin(wd * age));
  float fill = FLOOD_POOL + (1.0 - FLOOD_POOL) * rise;
  float rest = 1.0 - smoothstep(FLOOD_SETTLE - FLOOD_REST_FADE, FLOOD_SETTLE, age);
  return 1.0 + (fill - 1.0) * rest;
}

/* How far the top of a tree's crown is moved by the wind, in squares, and
 * where a gust starts and is at its full: the same as scene3dTreeWind and
 * scene3dWindGust in scene3d_tree_wind.c work them out. The two must stay
 * the same. */
#define TREE_SWAY 0.20      /* SCENE3D_TREE_SWAY */
#define WIND_GUST_LOW 0.28  /* SCENE3D_WIND_GUST_LOW */
#define WIND_GUST_HIGH 0.80 /* SCENE3D_WIND_GUST_HIGH */

/* How hard a gust blows at `foot` at time `t`: 0 in the calm between gusts,
 * which is most of the time, rising to 1 as a gust passes and falling back.
 * Gusts are bands that run downwind, west and a little north, at about one
 * square a second, so neighbouring trees and grass move together and then
 * rest together. Two swells of different times add up to it, so no gust is
 * quite like the one before. */
float windGust(float t, float2 foot) {
  float along = foot.x * 0.95 + foot.y * 0.32;
  float across = foot.x * 0.32 - foot.y * 0.95;
  float swell = 0.65 * sin(t * 0.47 + along * 0.3) +
                0.35 * sin(t * 0.29 + along * 0.17 + across * 0.13 + 2.1);
  return smoothstep(WIND_GUST_LOW, WIND_GUST_HIGH, swell);
}

/* The trees between the eye and the player's own tank, which the fragment
 * shader draws over the tank as a tinge of their own colour where they hide
 * it (SCENE3D_OCCLUDER_TANK_TINT in scene3d_gpu.c): those whose trunk
 * stands within OCCLUDER_NEAR of the line from the tank's middle towards the
 * eye, seen from above, easing to none at OCCLUDER_FAR; not those more than
 * OCCLUDER_BEHIND behind the tank; and only where that line is still lower
 * than OCCLUDER_TOP over the ground under the tank, which a tree's top
 * reaches. The line is as long as the fragment shader's cutAway lays it. A
 * whole tree, its far crown and a crown in a forest's middle all say where
 * their trunk is, so each is all of it such a tree or none of it. */
#define OCCLUDER_RISE        3.0  /* CUT_RISE, SCENE3D_CUT_RISE */
#define OCCLUDER_LONGEST     8.0  /* CUT_LONGEST, SCENE3D_CUT_LONGEST */
#define OCCLUDER_NEAR        0.45
#define OCCLUDER_FAR         0.70
#define OCCLUDER_BEHIND      0.15
#define OCCLUDER_BEHIND_SOFT 0.15
#define OCCLUDER_TOP         1.0
#define OCCLUDER_TOP_SOFT    0.15
#define OCCLUDER_MIDDLE      0.25 /* SCENE3D_CLEARING_TANK_MIDDLE */

/* 1 where a tree whose trunk meets the ground at `foot` stands all the way
 * between the eye and the player's own tank, 0 where it does not. */
float occluderAt(float2 foot) {
  float3 at = uOccluder.xyz;
  float3 toEye = uEye.xyz - at;
  float most = length(toEye);
  if (most < 1e-4) {
    return 0.0;
  }
  float3 way = toEye / most;
  most = min(most, min(OCCLUDER_LONGEST, OCCLUDER_RISE / max(way.y, 0.05)));
  float2 rel = foot - at.xz;
  float flat2 = dot(way.xz, way.xz);
  float along = 0.0;
  float hit = 1.0;
  if (flat2 > 1e-6) {
    along = clamp(dot(rel, way.xz) / flat2, 0.0, most);
    hit = smoothstep(-OCCLUDER_BEHIND - OCCLUDER_BEHIND_SOFT, -OCCLUDER_BEHIND,
                     dot(rel, way.xz) * rsqrt(flat2));
  }
  hit *= 1.0 - smoothstep(OCCLUDER_NEAR, OCCLUDER_FAR,
                          length(rel - way.xz * along));
  float over = way.y * along + OCCLUDER_MIDDLE;
  hit *= 1.0 - smoothstep(OCCLUDER_TOP - OCCLUDER_TOP_SOFT,
                          OCCLUDER_TOP + OCCLUDER_TOP_SOFT, over);
  return hit;
}

/* The wind on a tree whose trunk meets the ground at `foot`, at time `t`:
 * how far its crown's top (a vertex carrying 1) is moved east and south. In
 * the calm it stands still, leaning downwind a little. As a gust passes
 * (windGust) it leans further downwind and sways to and fro and from side to
 * side in a time of its own, then settles. A tree's own time is worked out
 * from where its foot is (`anchored`) with no more than a gentle slope,
 * never a hash: the foot a vertex reads back is a 256th of a square out
 * either way, and a hash of it could split one tree into parts that move
 * apart. Leaves that do not say where their foot is all keep the one
 * time. */
float2 treeWind(float t, float2 foot, bool anchored) {
  float2 wind = float2(-0.95, -0.32);
  float2 across = float2(0.32, -0.95);
  float gust = windGust(t, foot);
  float own = anchored ? foot.x * 5.3 + foot.y * 7.9 +
                             2.0 * sin(foot.x * 2.3 - foot.y * 3.1) +
                             1.7 * sin(foot.y * 4.1 + foot.x * 1.3)
                       : 0.0;
  float to = 0.75 * sin(t * 1.9 + own) + 0.25 * sin(t * 3.1 + own * 1.7);
  float side = sin(t * 1.47 + own * 1.3 + 1.3);
  return (wind * (0.10 + gust * (0.38 + 0.22 * to)) +
          across * (0.18 * side * gust)) *
         TREE_SWAY;
}

VertexOutput main(VertexInput input) {
  VertexOutput output;
  /* Ground built round a crater filling with water carries a mark in the
   * length of its normal (Craters filling with water in scene3d_ground.h),
   * read in a draw of the ground alone: taken off here, and kept as which
   * of the crater's nine squares it is and the crater's place, modulo 4. */
  float3 inNormal = input.normal;
  float floodCode = -1.0;
  /* What tag[1] says, less any lift a marked vertex of the ground carries
   * (SCENE3D_GROUND_FLOOD_LIFT_STEP), which floodLift keeps. */
  float tagY = input.tag.y;
  float floodLift = 0.0;
  if (uFloodInfo.y > 0.5) {
    float len = length(inNormal);
    float marked = floor(len / FLOOD_MARK);
    if (marked > 0.5) {
      float rest = max(len - marked * FLOOD_MARK - FLOOD_PAD, 0.0);
      inNormal = rest > 1e-5 ? inNormal * (rest / len) : float3(0.0, 0.0, 0.0);
      floodCode = marked - 1.0;
      if (input.tag.x > -0.5 && tagY >= FLOOD_LIFT_STEP * 0.5) {
        /* Rounded: what tag[1] says otherwise may be below 0 (the beds
         * of SCENE3D_BED_DIRT and SCENE3D_BED_SEA). */
        float q = floor(tagY / FLOOD_LIFT_STEP + 0.5);
        tagY -= q * FLOOD_LIFT_STEP;
        floodLift = (q - FLOOD_LIFT_ZERO) / FLOOD_LIFT_UNIT;
      }
    }
  }
  float3 pos = input.pos;
  float4 colour = input.colour;
  /* A vertex that names its material in its tag (SCENE3D_TAG_NONE) carries
   * one more number beside it: what it is depends on the material. */
  float material = -1.0;
  float carried = 0.0;
  /* Leaves may have where their tree's trunk is added to the material
   * (SCENE3D_LEAF_ANCHOR): 32 times a whole number, read back here by a
   * division by a power of two, which is exact on any hardware. */
  float anchor = 0.0;
  /* A part of a tank's turret carries 16384 or more there in place of an
   * anchor (SCENE3D_TURRET_MARK), and nothing of a tree; 16384 more again
   * says its material is its normal's length, and it is drawn as a vertex
   * that names nothing is. */
  bool turret = false;
  if (input.tag.x > -0.5) {
    float named = floor(input.tag.x + 0.5);
    anchor = floor(named / 32.0);
    material = named - anchor * 32.0;
    carried = tagY;
    if (anchor > 16383.5) {
      turret = true;
      if (anchor > 32767.5) {
        material = -1.0;
        carried = 0.0;
      }
      anchor = 0.0;
    }
  }
  output.extra = float2(0.0, 0.0);
  float2 uv = input.uv;
  output.smear = float2(0.0, 0.0);

  if (material > 7.5 && material < 8.5) {
    /* Track: the links run round the loop as the track does. */
    float run = pos.x < 0.0 ? uAnim.x : uAnim.y;
    float blur = floor(run * 0.5);
    output.extra = float2(carried * 12.0 + (run - 2.0 * blur), blur / 8.0);
    if (uv.x > -0.5) {
      /* A textured track has its texture run round the loop in place of the
       * links, moved as far as they are, and smeared the way it runs. */
      float4 way = pos.x < 0.0 ? uTrackLeft : uTrackRight;
      uv += way.xy;
      output.smear = way.zw * 0.5;
    }
  } else if (material > 10.5 && material < 11.5) {
    /* Gun: the barrel slides back into its mount, along the barrel raised
     * about the back of its gun parts. */
    pos.z += uAnim.z * 0.09 * carried;
    if (uGun.x != 0.0) {
      float c = cos(uGun.x), s = sin(uGun.x);
      float dy = pos.y - uGun.y, dz = pos.z - uGun.z;
      pos.y = uGun.y + dy * c - dz * s;
      pos.z = uGun.z + dy * s + dz * c;
    }
  } else if (material > 11.5 && material < 12.5) {
    /* Bow wave: nothing of it shows on a boat that is not moving. */
    colour.a *= saturate(uAnim.w);
    pos.x *= 0.55 + 0.45 * saturate(uAnim.w);
  }
  /* A turret and the gun turned apart from the hull, to where the tank
   * aims: about the model's up axis through the turret's pivot, clockwise
   * seen from above as the model's own heading turns it (forward is -z).
   * Each part keeps its own material's look. */
  bool turned = uTurret.x != 0.0 &&
                (turret || (material > 10.5 && material < 11.5));
  float turretCos = 1.0, turretSin = 0.0;
  if (turned) {
    turretCos = cos(uTurret.x);
    turretSin = sin(uTurret.x);
    float dx = pos.x - uTurret.y, dz = pos.z - uTurret.z;
    pos.x = uTurret.y + dx * turretCos - dz * turretSin;
    pos.z = uTurret.z + dx * turretSin + dz * turretCos;
  }
  output.local = pos;
  /* A gun going off rocks the whole model back on its tracks. */
  pos.y -= pos.z * uAnim.z * 0.05;
  pos.z += uAnim.z * 0.025;
  float3 modelNormal = inNormal;
  if (material > 10.5 && material < 11.5 && uGun.x != 0.0) {
    /* The raised barrel's faces turn with it. */
    float c = cos(uGun.x), s = sin(uGun.x);
    modelNormal = float3(modelNormal.x, modelNormal.y * c - modelNormal.z * s,
                         modelNormal.y * s + modelNormal.z * c);
  }
  if (turned) {
    /* And a turned turret's and gun's faces turn with them. */
    modelNormal = float3(modelNormal.x * turretCos - modelNormal.z * turretSin,
                         modelNormal.y,
                         modelNormal.x * turretSin + modelNormal.z * turretCos);
  }
  /* A boat riding the swell is lifted and leaned about its origin, at the
   * waterline, by what the draw says; the white water round it, its bow
   * wave and foam, stays on the flat water, and a facing shape or a soft
   * lobe is placed by the draw's origin alone. A lean keeps a normal's
   * length, which may name the material. */
  bool stays = (material > 11.5 && material < 12.5) ||
               (material > 13.5 && material < 14.5) ||
               (material > 17.5 && material < 18.5) ||
               (material > 19.5 && material < 20.5);
  if (any(uSwell.xyz != 0.0) && !stays) {
    pos = swellLean(pos, uSwell.y, uSwell.z) + float3(0.0, uSwell.x, 0.0);
    modelNormal = swellLean(modelNormal, uSwell.y, uSwell.z);
  }

  float4 world = mul(uModel, float4(pos, 1.0));
  float3 normal = mul((float3x3)uModel, modelNormal);
  float2 placed = world.xz;
  float imageCut = 0.0;
  if (uv.x > -0.5 && uv.y > -0.5 &&
      (material < 7.5 || (material > 13.5 && material < 14.5) ||
       (material > 16.5 && material < 17.5))) {
    /* What tag[1] says of the image's alpha, where the material carries
     * nothing else there, less a facing shape's glow: the cut, where it is
     * one. A part whose image's alpha is blended needs nothing here: it is
     * drawn see-through, and the image's alpha multiplies the pixel's. */
    float said = tagY;
    if (said > 3.5) {
      said -= 4.0;
    }
    if (said > 1.5) {
      imageCut = said - 2.0;
    }
  }
  if (material > 13.5 && material < 14.5) {
    /* A flat shape drawn in its x and y that faces the eye, turned round
     * the place the draw puts its origin by the draw's heading, as the
     * drawer's batch turns it (scene3dBatchAdd in scene3d_gpu.c), so that
     * one drawn by itself faces the eye too. Lit as something that faces
     * the sky, or glowing where tag[1] says so. */
    float3 origin = mul(uModel, float4(0.0, 0.0, 0.0, 1.0)).xyz;
    float3 across = mul(uModel, float4(1.0, 0.0, 0.0, 0.0)).xyz;
    float scale = length(across);
    float inverse = scale > 1e-9 ? 1.0 / scale : 1.0;
    float turnCos = across.x * inverse, turnSin = across.z * inverse;
    float3 toEye = uEye.xyz - origin;
    float away = length(toEye);
    toEye = away < 1e-6 ? float3(0.0, 1.0, 0.0) : toEye / away;
    float3 right = float3(toEye.z, 0.0, -toEye.x);
    float wide = length(right);
    right = wide < 1e-4 ? float3(1.0, 0.0, 0.0) : right / wide;
    float3 up = cross(toEye, right);
    float x = (pos.x * turnCos - pos.y * turnSin) * scale;
    float y = (pos.x * turnSin + pos.y * turnCos) * scale;
    world.xyz = origin + right * x + up * y + toEye * (pos.z * scale);
    normal = float3(0.0, 1.0, 0.0);
    material = tagY > 3.5 ? 7.0 : 1.0;
  }
  if (material > 19.5 && material < 20.5) {
    /* A soft lobe (Soft lobes in scene3d_models.h), drawn at ultra quality:
     * its middle laid out as a facing shape's is and lifted straight up by
     * uv.y, and its corner across and up the picture round that, as the
     * drawer's batch places it. The fragment shader is handed the corner in
     * radii and the radius, and the lobe as placed. */
    float3 origin = mul(uModel, float4(0.0, 0.0, 0.0, 1.0)).xyz;
    float3 across = mul(uModel, float4(1.0, 0.0, 0.0, 0.0)).xyz;
    float scale = length(across);
    float inverse = scale > 1e-9 ? 1.0 / scale : 1.0;
    float turnCos = across.x * inverse, turnSin = across.z * inverse;
    float3 toEye = uEye.xyz - origin;
    float away = length(toEye);
    toEye = away < 1e-6 ? float3(0.0, 1.0, 0.0) : toEye / away;
    float3 right = float3(toEye.z, 0.0, -toEye.x);
    float wide = length(right);
    right = wide < 1e-4 ? float3(1.0, 0.0, 0.0) : right / wide;
    float3 up = cross(toEye, right);
    float x = (pos.x * turnCos - pos.y * turnSin) * scale;
    float y = (pos.x * turnSin + pos.y * turnCos) * scale;
    float r = input.normal.z * scale;
    world.xyz = origin + right * (x + input.normal.x * r) +
                up * (y + input.normal.y * r) + toEye * (pos.z * scale);
    world.y += input.uv.y * scale;
    normal = float3(input.normal.xy, r);
    uv = float2(-1.0, -1.0);
    material = 21.0;
  }
  bool hidden = false;
  bool canopy = material > 14.5 && material < 15.5;
  bool leaves = material > 8.5 && material < 9.5;
  if (leaves || (material > 12.5 && material < 13.5) || canopy) {
    /* Where the tree's trunk meets the ground, for the wind below, taken
     * before anything moves the vertex: a whole tree, its far crown and a
     * crown in a forest's middle all say it beside their material
     * (SCENE3D_LEAF_ANCHOR), so all three move alike. Leaves that do not
     * say it take where they are. */
    float treeEast = floor(anchor / 128.0);
    float treeSouth = anchor - treeEast * 128.0;
    bool treeAnchored = treeEast > 0.5;
    float2 treeFoot = treeAnchored
        ? world.xz - float2((treeEast - 64.0) / 128.0,
                            (treeSouth - 64.0) / 128.0)
        : world.xz;
    /* Between the eye and the player's own tank: how far, the same at each
     * of the tree's vertices, and how much of it shows over the tank, for
     * the fragment shader beside a track's links, which a tree has none
     * of. */
    if (uOccluder.w > 0.0) {
      output.extra = float2(uOccluder.w, occluderAt(treeFoot));
    }
    /* SCENE3D_CARRY_NO_SHADOW is for whoever sorts the triangles. */
    if (canopy && carried > 3.5) {
      carried -= 4.0;
    }
    /* A whole tree whose far crown has every part of it carries 4 more
     * (SCENE3D_CARRY_SETTLE): it shrinks only a little into that crown. */
    bool settles = false;
    if (leaves && carried > 3.5) {
      carried -= 4.0;
      settles = true;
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
       * numbers under 128. One that settles shrinks to 0.9 of its size
       * (SCENE3D_LEAF_SETTLED), which its far crown, the same tree a little
       * inside, then stands just outside of. */
      float east = floor(anchor / 128.0);
      float south = anchor - east * 128.0;
      if (east > 0.5) {
        float up = 0.08 + 0.72 * (carried > 0.0 ? pow(carried, 0.6667) : 0.0);
        float3 trunk = world.xyz - float3((east - 64.0) / 128.0,
                                           (up - 0.5) * 0.93,
                                           (south - 64.0) / 128.0);
        float away = length(trunk - uEye.xyz);
        float keep = 1.0 - (settles ? 0.1 : 1.0) *
                               smoothstep(uEye.w * 0.65, uEye.w, away);
        world.xyz = lerp(trunk, world.xyz, keep);
      }
    }
    /* Trees on a square that has just become forest grow up out of the
     * ground: a whole tree towards the foot of its trunk, and what stands in
     * for trees far off or in a forest's middle towards the square's middle,
     * on the ground. */
    for (int g = 0; g < 8; g++) {
      if (float(g) < uMore.w) {
        float east = floor(anchor / 128.0);
        float south = anchor - east * 128.0;
        bool anchored = leaves && east > 0.5;
        float2 trunk = anchored
            ? world.xz - float2((east - 64.0) / 128.0, (south - 64.0) / 128.0)
            : world.xz;
        float2 into = trunk - uGrow[g].xy;
        if (into.x >= 0.0 && into.x < 1.0 && into.y >= 0.0 && into.y < 1.0) {
          float3 foot = anchored ? float3(trunk.x, uGrow[g].w, trunk.y)
                                 : float3(uGrow[g].x + 0.5, uGrow[g].w,
                                          uGrow[g].y + 0.5);
          world.xyz = lerp(foot, world.xyz, uGrow[g].z);
        }
      }
    }
    /* Leaves, whole, as they are drawn far off, or in a forest's middle,
     * moved by the wind (treeWind, above) by as much as the vertex carries:
     * the crown's top most and the foot not at all. Every vertex of a tree,
     * whole or far, has the same foot and so moves with the others, and
     * nothing jumps where the one form gives way to the other. */
    world.xz += treeWind(uClock.x, treeFoot, treeAnchored) *
                (carried * uClock.y);
  } else if (material > 15.5 && material < 16.5) {
    /* Small things on the ground shrink into it over the last part of the
     * way to uMore.x, each to a point just under its foot: where that is
     * comes as a tree's trunk does, and how far up the vertex is in what it
     * carries. */
    float east = floor(anchor / 128.0);
    float south = anchor - east * 128.0;
    /* Grass, reeds, flowers, ferns and bushes at ultra quality carry 8 more
     * (U_TUFT_SWAY in scene3d_ground.c): the wind sways them in the gusts
     * that move the trees, each stem in its own time as a hash of where its
     * foot is says, and the more the higher the vertex stands over its
     * foot. The time alone moves it, so a frame drawn at the same time is
     * drawn the same. */
    bool sways = carried > 7.5;
    float3 swayBy = float3(0.0, 0.0, 0.0);
    if (sways) {
      carried -= 8.0;
    }
    if (sways && east > 0.5) {
      float2 foot2 = world.xz - float2((east - 64.0) / 128.0,
                                       (south - 64.0) / 128.0);
      int2 cell = int2(floor(foot2 * 64.0));
      uint h = (uint)cell.x * 1597334673u ^ (uint)cell.y * 3812015801u;
      h = (h ^ (h >> 15)) * 2246822519u;
      h ^= h >> 13;
      float own = (float)(h & 1023u) / 1023.0;
      float t = uClock.x;
      /* The trees' gusts (windGust): in the calm a stem stands still,
       * leaning downwind a little; as a gust passes it bends further and
       * flutters in a time of its own, then settles. */
      float gust = windGust(t, foot2);
      float flutter = sin(t * 2.9 + own * 6.2832);
      float side = sin(t * 2.3 + own * 4.1 + 1.3);
      float bend = carried * uClock.y;
      float2 wind = float2(-0.95, -0.32);
      float2 across = float2(0.32, -0.95);
      float2 push = wind * (0.10 + gust * (0.30 + 0.08 * flutter)) +
                    across * (0.06 * side * gust);
      /* Bent over, a stem stands a little lower. */
      swayBy = float3(push.x * bend, -dot(push, push) * bend * 0.6,
                      push.y * bend);
      /* Pressed flat under a tank and along the trail it has just left,
       * springing back towards the trail's end, and leaning out round it;
       * thrown outward round a fresh explosion. Where each is comes with
       * the frame, so a frame drawn at the same time is drawn the same. */
      float2 shove = float2(0.0, 0.0);
      for (int i = 0; i < 8; i++) {
        float kind = uPush[i].w;
        if (abs(kind) < 0.5) {
          continue;
        }
        float2 at = uPush[i].xy;
        float reach = max(uPush[i].z, 0.05);
        float2 run = kind > 0.0 ? uPushTail[i].xy - at : float2(0.0, 0.0);
        float runLength2 = dot(run, run);
        float part = runLength2 > 1e-6
                         ? saturate(dot(foot2 - at, run) / runLength2)
                         : 0.0;
        float2 away = foot2 - (at + run * part);
        float apart = length(away);
        float2 back = runLength2 > 1e-6 ? run * rsqrt(runLength2)
                                        : float2(0.0, 0.0);
        if (kind > 0.0) {
          /* Close in it lies back along the trail; further out, away from
             it. */
          float2 lie = away + back * 0.08;
          float lieLength = length(lie);
          float2 way = lieLength > 1e-5 ? lie / lieLength : float2(0.0, 0.0);
          float amount = (1.0 - smoothstep(reach * 0.55, reach, apart)) *
                         (1.0 - part * part * (3.0 - 2.0 * part));
          shove += way * amount * uPushTail[i].z;
        } else {
          float2 way = apart > 1e-5 ? away / apart : float2(0.0, 0.0);
          float amount = 1.0 - smoothstep(reach * 0.15, reach, apart);
          shove += way * amount * uPushTail[i].z * 0.8;
        }
      }
      float flat = length(shove);
      if (flat > 1e-4) {
        float2 way = shove / flat;
        flat = min(flat, 1.0);
        float lean = flat * 1.4;
        float stem = carried;
        /* A stem laid over does not sway with the wind. */
        swayBy *= 1.0 - flat;
        swayBy += float3(way.x * stem * sin(lean), -stem * (1.0 - cos(lean)),
                         way.y * stem * sin(lean));
      }
    }
    float gone = 0.0;
    if (east > 0.5 && uMore.x > 0.0) {
      float3 foot = world.xyz - float3((east - 64.0) / 128.0, carried,
                                       (south - 64.0) / 128.0);
      float away = length(foot - uEye.xyz);
      gone = smoothstep(uMore.x * 0.6, uMore.x, away);
      world.xyz = lerp(world.xyz, foot, gone);
    }
    world.xyz += swayBy * (1.0 - gone);
  } else if (material > 9.5 && material < 10.5) {
    /* Cloth on a base's square whose flag is on its way down or up, or kept
     * down: lowered down the pole, whatever model the base is. */
    for (int f = 0; f < 24; f++) {
      if (float(f) < uMore.y) {
        float2 into = world.xz - uFlag[f].xy;
        if (into.x >= 0.0 && into.x < 1.0 && into.y >= 0.0 && into.y < 1.0) {
          world.y -= uFlag[f].z;
        }
      }
    }
    /* Cloth: a wave runs along a flag from its pole, which stays still. A
     * flag flies whatever the wind setting (uClock.y) says. */
    float t = uClock.x;
    float wave = sin(t * 7.0 - carried * 24.0 + world.x * 1.3);
    world.z += wave * carried * 0.32;
    world.y += cos(t * 5.0 - carried * 17.0) * carried * 0.10;
  }
  /* A boat or a mine moored in the ground rides the swell at ultra quality:
   * its vertices are marked by a fraction added to their tag
   * (scene3dSwellMark in scene3d_swell.h), which says the square whose
   * middle it turns about from the square the vertex was placed over, and
   * how far out into open sea and how much the sea's the water it rides is,
   * in quarters: a river's short waves or the open sea's long swell, as the
   * water there is drawn. It is lifted, and leaned by moving each point up
   * or down by the slope times how far it lies from that middle; its normal
   * is leaned to match and keeps its length. */
  float mark = input.tag.x - floor(input.tag.x + 0.5);
  if (uMore.z > 0.5 && mark > 0.5 / 512.0) {
    float code = floor(mark * 512.0 + 0.5) - 1.0;
    float water = floor(code / 9.0);
    float place = code - water * 9.0;
    float seaStep = floor(water / 5.0);
    float openStep = water - seaStep * 5.0;
    float east = floor(place / 3.0);
    float2 middle = floor(placed) +
                    float2(east - 1.0, place - east * 3.0 - 1.0) + 0.5;
    float3 ride = boatSwell(middle, uClock.z, openStep * 0.25,
                            seaStep * 0.25);
    float rise = ride.x + dot(ride.yz, world.xz - middle);
    world.y += rise;
    /* What is built into the ground has the world's space for its own, which
     * the fragment shader takes for scenery built where it lies (held to
     * the palette in the miniature look, with the ground's finish); it rides
     * as that, or a band of it, where the two parted, would be drawn as a
     * placed model's. */
    output.local.y += rise;
    float was = length(normal);
    float3 leaned = float3(normal.x - ride.y * normal.y, normal.y,
                           normal.z - ride.z * normal.y);
    float now = length(leaned);
    normal = now > 1e-6 ? leaned * (was / now) : normal;
  }
  float4 floodLayer = float4(0.0, 0.0, 0.0, 0.0);
  if (floodCode >= 0.0) {
    /* Ground round a crater filling with water: as it was, as it is now
     * (FLOOD_NOW more) or the crater's own water (twice FLOOD_NOW more),
     * each marked with the crater it goes with. Of the first two the
     * fragment shader draws at each point the one or the other, by where
     * the point is alone, so that every triangle of them is drawn whole and
     * left out pixel by pixel there. */
    float band = floor(floodCode / FLOOD_NOW);
    float code = floodCode - band * FLOOD_NOW;
    float nine = code - 9.0 * floor(code / 9.0);
    if (band > 1.5 && band < 2.5) {
      /* A crater's own water, while the drawer plays it filling: let down
       * towards the bed where the water has only just come, and rising as
       * it fills, the same at every point on the time the water reached
       * it, so that one body of water fills as one; at the river's level
       * where it pours in from water that was there. Water the ground
       * builder did not mark as a crater's own is never moved. */
      if (uFloodInfo.x > 0.5) {
        float4 m = floodSample(world.xz);
        float age = m.w > 0.49 ? uFloodInfo.z - m.x : 1000.0;
        float drop = max(1.0 - floodFill(age), 0.0) * FLOOD_FILL_DEPTH;
        world.y -= drop * (1.0 - saturate(m.z));
        floodLayer = float4(0.0, 0.0, 0.0, 1.0);
      }
    } else {
      /* The ground as it was, as it is now (1) or as it is now and drawn
       * always (3), moved between its shape as it was and as it is now as
       * the water comes: a sill that held it out goes down just ahead of
       * it; on a road whose look changes neither layer moves, the road
       * staying until the bridge's deck takes its place
       * (scene3dFloodShapeAt). The same at
       * every point for every surface there. */
      float shape = 1.0, keep = 0.0;
      if (uFloodInfo.x > 0.5) {
        float4 m = floodSample(world.xz);
        float age = m.w > 0.49 ? uFloodInfo.z - m.x : 1000.0;
        shape = smoothstep(-FLOOD_SHAPE_LEAD, FLOOD_SHAPE_LAG, age);
        keep = saturate(m.w - 1.0);
      }
      world.y += floodLift * (band < 0.5 ? shape : 1.0 - shape) * (1.0 - keep);
      floodLayer = float4(1.0, nine,
                          band > 2.5 ? 3.0 : band > 0.5 ? 1.0 : 2.0, 0.0);
    }
  }
  if (material > 22.5 && material < 23.5 && carried > 0.0 &&
      uSwell.w > 0.5) {
    /* A seam's pipe (SCENE3D_MATERIAL_SEAM), carrying its radius: pushed
     * out along its normal so that it is never less than SEAM_MIN_PIXELS
     * across. A world unit at this depth spans p11 / w of the picture's
     * half height, p11 the length of the view-projection's y row (the
     * projection's own y scale, the view's rows being of unit length),
     * w = 1 in an orthographic view; uSwell.w the picture's height in
     * pixels, 0 (left as it is) as the light sees the mesh. */
    float w = max(mul(uViewProj, world).w, 1e-4);
    float p11 = length(uViewProj[1].xyz);
    float perPixel = 2.0 * w / max(p11 * uSwell.w, 1e-6);
    float want = 0.5 * SEAM_MIN_PIXELS * perPixel;
    float len = length(normal);
    if (want > carried && len > 1e-6) {
      world.xyz += normal * ((want - carried) / len);
    }
  }
  output.worldPos = world.xyz;
  /* The model matrices the view uses turn, move and scale evenly, so the
   * upper 3x3 is enough for a normal. */
  output.normal = normal;
  output.uv = uv;
  output.ground = input.uv;
  output.tag = float2(material, tagY);
  output.imageCut = imageCut;
  output.colour = colour;
  output.clipPos = mul(uViewProj, world);
  output.distance = output.clipPos.w;
  output.floodLayer = floodLayer;
  if (hidden) {
    /* Every corner of its triangles at one point outside the picture. */
    output.clipPos = float4(2.0, 2.0, 2.0, 1.0);
  }
  return output;
}
