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
                      sways trees, ground cover and flags, always 1 (nothing
                      sets the wind's strength; smoke drifts on the CPU and
                      does not read it);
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
     is lifted, y its nose up and z its right side down, radians. */
  float4   uSwell;
  /* Trees growing on a square that has just become forest: x and y the
     square, z how far grown, 0..1, w the height of the ground at its
     middle. */
  float4   uGrow[8];
  /* Craters filling with water at ultra quality (scene3d_flood.h): x how
     many of uFlood a draw of the ground plays, 0 in any other draw, and y 1
     in a draw of the ground, whose vertices alone may carry the mark below,
     0 in any other. Two
     rows for each: x and y the square, z the sides the water comes in from
     plus 256 times which of its neighbours are water, w the ground's height
     at its middle; then how far the front has come, how far the surface
     lies below the river's level, the white water and how much of the bowl
     is still held up. */
  float4   uFloodInfo;
  float4   uFlood[16];
};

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
                                  they are by speed, 0..1 */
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
  nointerpolation float4 floodLayer : TEXCOORD11; /* ground as it was round
                                  a crater filling with water: x one more
                                  than the crater's place in uFlood, 0 for
                                  any other; y which of its nine squares,
                                  4 its own; z 1 for the ground as it is
                                  now round one, 2 for the ground as it
                                  was, 3 for ground as it is now drawn
                                  always, 0 for anything else; w one more
                                  than the crater's place for its own
                                  water, 0 for anything else */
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

/* A crater filling with water (scene3d_flood.h). floodReach and floodEdge
 * are scene3dFloodReach and scene3dFloodEdge of scene3d_flood.c, and the
 * fragment shader has the same; the three must stay the same. sides holds
 * the SCENE3D_FLOOD_* bits the water comes in from, f the point in the
 * square, 0..1 from its north west corner. */
#define FLOOD_FRONT_BOW  0.22 /* SCENE3D_FLOOD_FRONT_BOW */
#define FLOOD_POUR_SLOPE 0.40 /* SCENE3D_FLOOD_POUR_SLOPE */
#define FLOOD_MARK       32.0 /* SCENE3D_GROUND_FLOOD_MARK */
#define FLOOD_PAD        4.0  /* SCENE3D_GROUND_FLOOD_PAD */
#define FLOOD_NOW        144.0 /* SCENE3D_GROUND_FLOOD_NOW */
#define FLOOD_LIFT_STEP  16.0   /* SCENE3D_GROUND_FLOOD_LIFT_STEP */
#define FLOOD_LIFT_ZERO  1024.0 /* SCENE3D_GROUND_FLOOD_LIFT_ZERO */
#define FLOOD_LIFT_UNIT  1000.0 /* SCENE3D_GROUND_FLOOD_LIFT_UNIT */

/* How far the ground round the craters filling has gone from its shape as
 * it was to its shape as it is now at point p, 0..1: each crater's own
 * amount by how far its front has come, quickly, so that a sill holding
 * water out of a crater beside is up before the water rises against it
 * and one that held the water out is gone as the water pours in, and
 * between craters a blend of theirs by how near each is, the same for
 * every surface at the point. */
float floodShapeAt(float2 p) {
  float sum = 0.0, weight = 0.0;
  for (int k = 0; k < 8; k++) {
    if (float(k) < uFloodInfo.x) {
      float4 at = uFlood[k * 2];
      float4 now = uFlood[k * 2 + 1];
      float w = saturate(1.6 - length(p - (at.xy + 0.5)));
      w *= w;
      sum += w * smoothstep(0.0, 0.75, now.x);
      weight += w;
    }
  }
  return weight > 1e-6 ? sum / weight : 1.0;
}
float floodReach(uint sides, float2 f) {
  float alongX = 4.0 * f.x * (1.0 - f.x), alongZ = 4.0 * f.y * (1.0 - f.y);
  float d = 8.0;
  if ((sides & 1u) != 0u) d = min(d, f.y - FLOOD_FRONT_BOW * alongX);
  if ((sides & 4u) != 0u) d = min(d, 1.0 - f.y - FLOOD_FRONT_BOW * alongX);
  if ((sides & 8u) != 0u) d = min(d, f.x - FLOOD_FRONT_BOW * alongZ);
  if ((sides & 2u) != 0u) d = min(d, 1.0 - f.x - FLOOD_FRONT_BOW * alongZ);
  if ((sides & 16u) != 0u) d = min(d, 0.70710678 * length(float2(1.0 - f.x, f.y)));
  if ((sides & 32u) != 0u) d = min(d, 0.70710678 * length(1.0 - f));
  if ((sides & 64u) != 0u) d = min(d, 0.70710678 * length(float2(f.x, 1.0 - f.y)));
  if ((sides & 128u) != 0u) d = min(d, 0.70710678 * length(f));
  return d;
}

/* How far f lies from the sides and corners the water comes in from, with
 * no bow. */
float floodEdge(uint sides, float2 f) {
  float d = 8.0;
  if ((sides & 1u) != 0u) d = min(d, f.y);
  if ((sides & 4u) != 0u) d = min(d, 1.0 - f.y);
  if ((sides & 8u) != 0u) d = min(d, f.x);
  if ((sides & 2u) != 0u) d = min(d, 1.0 - f.x);
  if ((sides & 16u) != 0u) d = min(d, length(float2(1.0 - f.x, f.y)));
  if ((sides & 32u) != 0u) d = min(d, length(1.0 - f));
  if ((sides & 64u) != 0u) d = min(d, length(float2(f.x, 1.0 - f.y)));
  if ((sides & 128u) != 0u) d = min(d, length(f));
  return d;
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
   * (SCENE3D_GROUND_FLOOD_LIFT), which floodLift keeps. */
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
        float q = floor(tagY / FLOOD_LIFT_STEP);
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
  if (input.tag.x > -0.5) {
    float named = floor(input.tag.x + 0.5);
    anchor = floor(named / 32.0);
    material = named - anchor * 32.0;
    carried = tagY;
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
    /* Gun: the barrel slides back into its mount. */
    pos.z += uAnim.z * 0.09 * carried;
  } else if (material > 11.5 && material < 12.5) {
    /* Bow wave: nothing of it shows on a boat that is not moving. */
    colour.a *= saturate(uAnim.w);
    pos.x *= 0.55 + 0.45 * saturate(uAnim.w);
  }
  output.local = pos;
  /* A gun going off rocks the whole model back on its tracks. */
  pos.y -= pos.z * uAnim.z * 0.05;
  pos.z += uAnim.z * 0.025;
  float3 modelNormal = inNormal;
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
    /* Leaves, whole, as they are drawn far off, or in a forest's middle: the
     * wind leans a crown one way and back, more the higher up it is, in
     * gusts that cross the map. Squares are small numbers, so the sines here
     * are of small numbers too. */
    float t = uClock.x;
    float gust = 0.6 + 0.4 * sin(t * 0.31 + world.x * 0.11 + world.z * 0.07);
    float2 lean = float2(sin(t * 1.7 + world.x * 0.9 + world.z * 0.5),
                         cos(t * 1.3 + world.x * 0.4 - world.z * 0.8));
    world.xz += lean * (carried * 0.045 * gust * uClock.y);
  } else if (material > 15.5 && material < 16.5) {
    /* Small things on the ground shrink into it over the last part of the
     * way to uMore.x, each to a point just under its foot: where that is
     * comes as a tree's trunk does, and how far up the vertex is in what it
     * carries. */
    float east = floor(anchor / 128.0);
    float south = anchor - east * 128.0;
    /* Grass, reeds, flowers, ferns and bushes at ultra quality carry 8 more
     * (U_TUFT_SWAY in scene3d_ground.c): the wind sways them, in gusts that
     * run across the field the way the clouds drift, each stem in its own
     * time as a hash of where its foot is says, and the more the higher the
     * vertex stands over its foot. The time alone moves it, so a frame
     * drawn at the same time is drawn the same. */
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
      /* Gusts: a slow swell that runs downwind, west and a little north,
       * over a few squares, and a quicker flutter of each stem's own. */
      float along = foot2.x * 0.95 + foot2.y * 0.32;
      float gust = 0.5 + 0.5 * sin(t * 0.83 + along * 0.9);
      gust = gust * gust;
      float flutter = sin(t * 2.9 + own * 6.2832) * (0.35 + 0.65 * gust);
      float side = sin(t * 2.3 + own * 4.1 + 1.3);
      float bend = carried * uClock.y;
      float2 wind = float2(-0.95, -0.32);
      float2 across = float2(0.32, -0.95);
      float2 push = wind * (0.10 + 0.32 * gust + 0.10 * flutter) +
                    across * (0.07 * side * (0.4 + 0.6 * gust));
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
    /* Cloth: a wave runs along a flag from its pole, which stays still. */
    float t = uClock.x;
    float wave = sin(t * 7.0 - carried * 24.0 + world.x * 1.3);
    world.z += wave * carried * 0.32 * uClock.y;
    world.y += cos(t * 5.0 - carried * 17.0) * carried * 0.10 * uClock.y;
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
    float low = floor(code / 9.0);
    float lowX = floor(low / 4.0), lowY = low - 4.0 * lowX;
    float2 off = float2(floor(nine / 3.0) - 1.0,
                        nine - 3.0 * floor(nine / 3.0) - 1.0);
    int found = -1;
    for (int k = 0; k < 8; k++) {
      if (float(k) < uFloodInfo.x && found < 0) {
        float4 at = uFlood[k * 2];
        float2 into = world.xz - (at.xy + off);
        /* Anything a square's build lays on it reaches a little way past
           its edges; a crater with the same place modulo 4 is four squares
           off. */
        if (at.x - 4.0 * floor(at.x / 4.0) == lowX &&
            at.y - 4.0 * floor(at.y / 4.0) == lowY && all(into > -1.5) &&
            all(into < 2.5)) {
          found = k;
        }
      }
    }
    if (band > 1.5 && band < 2.5) {
      /* The crater's own water, while the drawer plays it filling: let down
       * into the bowl, sloping up to the river's level at a ragged lip
       * where it pours in, and rising as the surface does. Water the
       * ground builder did not mark as a crater's own is never moved. */
      if (found >= 0) {
        float4 at = uFlood[found * 2];
        float4 now = uFlood[found * 2 + 1];
        float2 into = saturate(world.xz - at.xy);
        float reach = FLOOD_POUR_SLOPE *
                      (0.8 + 0.4 * swellHash(world.xz * 19.0 + 11.0));
        /* Water on the land round it, at the new river's bank, follows
         * the surface down, but rises over the river's level with it only
         * at the crater's edge, where the two meet: further up the bank it
         * would lie over the grass. */
        float2 outside = max(abs(world.xz - (at.xy + 0.5)) - 0.5, 0.0);
        float drop = now.y < 0.0 ? now.y * (1.0 - smoothstep(0.0, 0.12,
                                                              length(outside)))
                                 : now.y;
        world.y -= drop * smoothstep(0.0, reach,
                                     floodEdge((uint)(at.z + 0.5) & 255u,
                                               into));
        floodLayer = float4(0.0, 0.0, 0.0, float(found) + 1.0);
      }
    } else {
      /* The ground as it was, as it is now (1) or as it is now and drawn
       * always (3), moved between its shape as it was and as it is now by
       * how far the ground round the crater has changed (floodShapeAt). */
      float shape = floodShapeAt(world.xz);
      world.y += floodLift * (band < 0.5 ? shape : 1.0 - shape);
      floodLayer = float4(float(found) + 1.0, nine,
                          band > 2.5 ? 3.0 : band > 0.5 ? 1.0 : 2.0, 0.0);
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
