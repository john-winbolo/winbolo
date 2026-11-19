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
 * alone where uv is SCENE3D_UV_NONE), an alpha test, the surface pattern its
 * material asks for, one directional light plus ambient with a shadow map,
 * then haze toward the fog colour by distance from the camera and by the
 * draw's own haze amount. The uniform block is Scene3dFragmentUniforms in
 * scene3d_gpu.c and must match it byte for byte.
 *
 * A vertex's material is the length of its normal, a SCENE3D_MATERIAL_*
 * value from scene3d_types.h: 0 unlit, 1 plain, 2 water, 3 ground, 4 masonry,
 * 5 swamp.
 *
 * Regenerate scene3d_shaders.inc with tools/build_scene3d_shaders.py after
 * any change. */

Texture2D    uTexture       : register(t0, space2);
SamplerState uSampler       : register(s0, space2);
Texture2D    uShadowMap     : register(t1, space2);
SamplerState uShadowSampler : register(s1, space2);

cbuffer FragmentUniforms : register(b0, space3) {
  float4   uLightDir;    /* xyz: the direction the light travels, world space */
  float4   uLightColour; /* rgb */
  float4   uAmbient;     /* rgb */
  float4   uFogColour;   /* rgb */
  float4   uCameraPos;   /* xyz */
  float4   uParams;      /* x fog start, y fog end, z alpha cutoff, w haze */
  float4   uShadow;      /* x strength (0: no shadows), y one shadow map
                            texel in uv, z the time in seconds */
  float4x4 uShadowViewProj; /* world to the shadow map's clip space */
};

struct FragmentInput {
  float3 worldPos : TEXCOORD0;
  float3 normal   : TEXCOORD1;
  float2 uv       : TEXCOORD2;
  float4 colour   : TEXCOORD3;
};

float hash21(float2 p) {
  p = frac(p * float2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return frac(p.x * p.y);
}

/* Smooth noise, 0..1, one lump to a unit. */
float valueNoise(float2 p) {
  float2 i = floor(p);
  float2 f = frac(p);
  f = f * f * (3.0 - 2.0 * f);
  float a = hash21(i);
  float b = hash21(i + float2(1.0, 0.0));
  float c = hash21(i + float2(0.0, 1.0));
  float d = hash21(i + float2(1.0, 1.0));
  return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

/* How much of the sun reaches a point: 1 in the open, 0 in full shadow. */
float sunReaching(float3 worldPos, float3 normal) {
  float4 clip = mul(uShadowViewProj, float4(worldPos + normal * 0.035, 1.0));
  float edge = max(abs(clip.x), abs(clip.y));
  if (edge >= 1.0 || clip.z >= 1.0 || clip.z <= 0.0) {
    return 1.0;
  }
  float2 uv = float2(clip.x * 0.5 + 0.5, 0.5 - clip.y * 0.5);
  float lit = 0.0;
  for (int dy = -1; dy <= 1; dy++) {
    for (int dx = -1; dx <= 1; dx++) {
      float2 at = uv + float2(dx, dy) * uShadow.y * 1.4;
      float nearest = uShadowMap.SampleLevel(uShadowSampler, at, 0.0).r;
      lit += (clip.z - 0.00015 <= nearest) ? 1.0 : 0.0;
    }
  }
  /* Shadows fade out towards the edge of the area the map covers. */
  return lerp(lit / 9.0, 1.0, smoothstep(0.86, 1.0, edge));
}

float4 main(FragmentInput input) : SV_Target0 {
  float4 colour = input.colour;
  /* SCENE3D_UV_NONE is -1; a real coordinate is never below 0. */
  if (input.uv.x > -0.5) {
    colour *= uTexture.Sample(uSampler, input.uv);
  }
  if (colour.a < uParams.z) {
    discard;
  }

  float normalLength = length(input.normal);
  float material = floor(normalLength + 0.5);
  float3 normal = normalLength > 0.001 ? input.normal / normalLength
                                       : float3(0.0, 1.0, 0.0);
  float3 toCamera = uCameraPos.xyz - input.worldPos;
  float distance = length(toCamera);
  /* How much of a square one pixel covers here: patterns finer than a pixel
   * fade to their average so they do not crawl. */
  float2 across = fwidth(input.worldPos.xz);
  float pixel = max(max(across.x, across.y), fwidth(input.worldPos.y));

  if (material > 2.5 && material < 3.5) {
    /* Ground: a soft mottle and a finer grain. */
    float broad = valueNoise(input.worldPos.xz * 1.9);
    float fine = valueNoise(input.worldPos.xz * 11.0);
    fine = lerp(0.5, fine, saturate(1.0 - pixel * 14.0));
    colour.rgb *= 0.90 + 0.13 * broad + 0.09 * fine;
  } else if (material > 4.5 && material < 5.5) {
    /* Swamp: mud with pools of dark water lying in it wherever a slow noise
     * runs high, so the pools ignore the squares' edges. */
    float2 p = input.worldPos.xz;
    float lie = valueNoise(p * 1.25 + 31.7) * 0.7 + valueNoise(p * 3.1) * 0.3;
    float pool = smoothstep(0.62, 0.67, lie);
    float fine = valueNoise(p * 11.0);
    fine = lerp(0.5, fine, saturate(1.0 - pixel * 14.0));
    float3 mud = colour.rgb * (0.90 + 0.20 * fine);
    float time = uShadow.z;
    float ripple = valueNoise(p * 4.0 + float2(time * 0.2, -time * 0.15));
    /* The water takes the mud's brightness, so remembered swamp dims
     * with the rest of its square. */
    float3 water = colour.rgb * float3(0.34, 0.60, 0.96) * (0.85 + 0.35 * ripple);
    /* A darker wet rim round each pool. */
    float rim = smoothstep(0.54, 0.62, lie) * (1.0 - pool);
    colour.rgb = lerp(mud * (1.0 - 0.22 * rim), water, pool);
  } else if (material > 3.5 && material < 4.5) {
    if (abs(normal.y) < 0.5) {
      /* Masonry: courses of bricks, every other course half a brick along. */
      float along = abs(normal.x) > 0.5 ? input.worldPos.z : input.worldPos.x;
      float2 brick = float2(along * 5.0, input.worldPos.y * 10.0);
      float2 width = fwidth(brick);
      brick.x += 0.5 * fmod(floor(brick.y) + 64.0, 2.0);
      float2 cell = floor(brick);
      float2 within = frac(brick);
      float2 toEdge = min(within, 1.0 - within);
      float2 joint = float2(0.045, 0.085);
      float2 solid = smoothstep(joint - width, joint + width, toEdge);
      float face = 0.93 + 0.14 * hash21(cell);
      float pattern = lerp(0.70, face, solid.x * solid.y);
      float show = saturate(1.0 - max(width.x, width.y) * 1.3);
      colour.rgb *= lerp(0.94, pattern, show);
    } else {
      float fine = valueNoise(input.worldPos.xz * 9.0);
      colour.rgb *= 0.94 + 0.10 * lerp(0.5, fine, saturate(1.0 - pixel * 12.0));
    }
  } else if (material > 1.5 && material < 2.5) {
    /* Water: two sheets of ripples sliding over each other, a glint where
     * they pile up, and more of the sky's colour at a low angle. */
    float time = uShadow.z;
    float2 p = input.worldPos.xz;
    float slow = valueNoise(p * 1.6 + float2(time * 0.21, time * 0.15));
    float quick = valueNoise(p * 4.3 + float2(-time * 0.34, time * 0.27));
    quick = lerp(0.5, quick, saturate(1.0 - pixel * 6.0));
    float ripple = slow * 0.6 + quick * 0.4;
    colour.rgb *= 0.90 + 0.20 * ripple;
    float glint = smoothstep(0.66, 0.74, ripple) * saturate(1.0 - pixel * 4.0);
    colour.rgb += 0.07 * glint;
    float low = 1.0 - saturate(toCamera.y / max(distance, 0.001));
    colour.rgb = lerp(colour.rgb, uFogColour.rgb, 0.38 * low * low * low);
    normal = float3(0.0, 1.0, 0.0);
  }

  /* A vertex with no normal (a sprite facing the camera, a marker) is drawn
   * at full brightness. */
  if (normalLength > 0.001) {
    float facing = max(dot(normal, -uLightDir.xyz), 0.0);
    if (uShadow.x > 0.0 && facing > 0.0) {
      facing *= 1.0 - uShadow.x * (1.0 - sunReaching(input.worldPos, normal));
    }
    /* Faces turned from the sky get a little less of the ambient light, and
     * the two shaded sides of a box differ slightly. */
    float sky = 0.86 + 0.14 * normal.y +
                0.05 * dot(normal, float3(0.6, 0.0, -0.8));
    colour.rgb *= saturate(uAmbient.rgb * sky + uLightColour.rgb * facing);
  }

  float haze = uParams.w;
  if (uParams.y > uParams.x) {
    float fog = saturate((distance - uParams.x) / (uParams.y - uParams.x));
    haze = 1.0 - (1.0 - haze) * (1.0 - fog);
  }
  colour.rgb = lerp(colour.rgb, uFogColour.rgb, saturate(haze));
  return colour;
}
