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

/* The vertex shader of every pass that covers the whole picture: the sky and
 * the passes that finish a frame. It takes no vertex buffer; three vertices
 * make one triangle that covers the target. uv is 0..1 with v down, and the
 * triangle lies on the far plane so the sky is drawn only where nothing else
 * was.
 *
 * Regenerate scene3d_shaders.inc with tools/build_scene3d_shaders.py after
 * any change. */

struct VertexOutput {
  float2 uv      : TEXCOORD0;
  float4 clipPos : SV_Position;
};

VertexOutput main(uint id : SV_VertexID) {
  VertexOutput output;
  float2 p = float2(float((id << 1) & 2u), float(id & 2u));
  output.uv = float2(p.x, 1.0 - p.y);
  output.clipPos = float4(p * 2.0 - 1.0, 1.0, 1.0);
  return output;
}
