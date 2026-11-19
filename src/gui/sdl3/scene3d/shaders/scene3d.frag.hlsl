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

/* The 3D view's fragment shader: texture times vertex colour (vertex colour
 * alone where uv is SCENE3D_UV_NONE), an alpha test, one directional light
 * plus ambient, then haze toward the fog colour by distance from the camera
 * and by the draw's own haze amount. The uniform block is
 * Scene3dFragmentUniforms in scene3d_gpu.c and must match it byte for byte.
 *
 * Regenerate scene3d_shaders.inc with build_shaders.sh after any change. */

Texture2D    uTexture : register(t0, space2);
SamplerState uSampler : register(s0, space2);

cbuffer FragmentUniforms : register(b0, space3) {
  float4 uLightDir;    /* xyz: the direction the light travels, world space */
  float4 uLightColour; /* rgb */
  float4 uAmbient;     /* rgb */
  float4 uFogColour;   /* rgb */
  float4 uCameraPos;   /* xyz */
  float4 uParams;      /* x fog start, y fog end, z alpha cutoff, w haze */
};

struct FragmentInput {
  float3 worldPos : TEXCOORD0;
  float3 normal   : TEXCOORD1;
  float2 uv       : TEXCOORD2;
  float4 colour   : TEXCOORD3;
};

float4 main(FragmentInput input) : SV_Target0 {
  float4 colour = input.colour;
  /* SCENE3D_UV_NONE is -1; a real coordinate is never below 0. */
  if (input.uv.x > -0.5) {
    colour *= uTexture.Sample(uSampler, input.uv);
  }
  if (colour.a < uParams.z) {
    discard;
  }

  /* A vertex with no normal (a sprite facing the camera, a marker) is drawn
   * at full brightness. */
  float normalLength = length(input.normal);
  if (normalLength > 0.001) {
    float facing = max(dot(input.normal / normalLength, -uLightDir.xyz), 0.0);
    colour.rgb *= saturate(uAmbient.rgb + uLightColour.rgb * facing);
  }

  float haze = uParams.w;
  if (uParams.y > uParams.x) {
    float distance = length(input.worldPos - uCameraPos.xyz);
    float fog = saturate((distance - uParams.x) / (uParams.y - uParams.x));
    haze = 1.0 - (1.0 - haze) * (1.0 - fog);
  }
  colour.rgb = lerp(colour.rgb, uFogColour.rgb, saturate(haze));
  return colour;
}
