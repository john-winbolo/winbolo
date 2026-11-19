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
  float4 clipPos  : SV_Position;
};

VertexOutput main(VertexInput input) {
  VertexOutput output;
  float4 world = mul(uModel, float4(input.pos, 1.0));
  output.worldPos = world.xyz;
  /* The model matrices the view uses turn, move and scale evenly, so the
   * upper 3x3 is enough for a normal. */
  output.normal = mul((float3x3)uModel, input.normal);
  output.uv = input.uv;
  output.colour = input.colour;
  output.clipPos = mul(uViewProj, world);
  output.distance = output.clipPos.w;
  return output;
}
