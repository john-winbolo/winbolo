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

/* The last step of a frame: the scene, drawn with brightness that may go
 * over white, becomes the picture. The top and bottom of the frame are
 * blurred a little for the look of a model photographed close up, creases
 * are darkened, the glow is added, and brightness over white is folded back
 * under it. Clouds drift on a level sheet: with the eye above it they are
 * between the eye and the ground, over everything drawn, with a faint shadow
 * on the ground beneath them; with the eye below it they are overhead,
 * seen from below where the eye looks up, with no shadow, gathered in the
 * east and kept off the marks in the sky. Ultra quality finishes the frame
 * its own way (ultraMain). The uniform block
 * is Scene3dFinalUniforms in scene3d_gpu.c and must match it byte for byte.
 *
 * Regenerate scene3d_shaders.inc with tools/build_scene3d_shaders.py after
 * any change. */

#include "../scene3d_palette.h"

Texture2D    uScene        : register(t0, space2);
SamplerState uSceneSampler : register(s0, space2);
Texture2D    uGlow         : register(t1, space2);
SamplerState uGlowSampler  : register(s1, space2);
Texture2D    uOpen         : register(t2, space2);
SamplerState uOpenSampler  : register(s2, space2);
/* The wider glow of ultra quality, at an eighth of the size. */
Texture2D    uWide         : register(t3, space2);
SamplerState uWideSampler  : register(s3, space2);
/* The blurred pictures of what is out of sight and of the focus blur
 * (blurSource, smeared), and the lit map, one texel to a square, whose green
 * is 1 where a square is in sight. */
Texture2D    uSightSoft    : register(t4, space2);
SamplerState uSightSampler : register(s4, space2);
Texture2D    uLitMap       : register(t5, space2);
SamplerState uLitSampler   : register(s5, space2);
Texture2D    uFocusSoft    : register(t6, space2);
SamplerState uFocusSampler : register(s6, space2);

cbuffer FinalUniforms : register(b0, space3) {
  float4 uPicture; /* x: width over height; y: how much glow is added;
                      z: the brightness the fold begins at; w: exposure */
  float4 uBlur;    /* x: the blur's widest radius as a part of the height,
                      0 for none; y: half the height of the sharp band across
                      the middle, as a part of the height; zw: the place kept
                      sharp, in uv */
  float4 uSharp;   /* x: the radius round that place that stays sharp, as a
                      part of the height; y: one over the width of a cloud,
                      in squares; z: 1 when the sheet is above the eye */
  float4 uCloudEye;  /* xyz: the eye; w: the height of the clouds' sheet */
  float4 uCloudLook; /* xyz: the way the eye looks, unit; w: how thick the
                        clouds are, 0 for none */
  float4 uCloudSun;  /* xyz: towards the sun, unit; w: the time in seconds */
  float4x4 uInvViewProj; /* clip space back to world space */
  float4 uCloudColour;   /* rgb: what multiplies the clouds' colour, white
                            unless a skin gives another; w: how far the
                            clouds overhead gather in the east, 0 spread
                            evenly to 1 none elsewhere */
  float4 uMarkClear[2];  /* xyz: unit, towards each mark in the sky; w: the
                            cosine of how far round it the clouds overhead
                            are kept off it */
  float4 uTone;          /* x: 1 folds brightness over white back as ultra
                            quality does (filmFold); y: the palette's
                            GradeColour (SCENE3D_GRADE_COLOUR, or the
                            skin's); zw not used */
  /* Ultra quality's finish (ultraMain). With it the eye, the way it looks,
   * the way to the sun and uInvViewProj are filled whether there are clouds
   * or not. */
  float4 uAir;      /* rgb: the sky's colour at the horizon; w: 1 finishes
                       the frame as ultra quality does */
  float4 uAirHigh;  /* rgb: the sky's colour overhead; w: how far from the
                       eye the scene's own haze begins */
  float4 uSunLight; /* rgb: the sun's colour, 1 at its strongest; w: how far
                       from the eye the scene's own haze is whole */
  float4 uSunWay;   /* xyz: towards the sun's disc, unit; w: how strongly the
                       air glows towards it, 0 for not at all */
  float4 uTexel;    /* xy: one pixel of the corners' image in uv; zw: one
                       pixel of the wider glow's */
  float4 uGrade;    /* x: how much of the wider glow is added; y: how much
                       the corners of the picture darken; z: 1 grades the
                       colour (ultraGrade), in the miniature look; w: the
                       height the mist lies on */
  /* The blur of what is out of sight, the line round what is in sight and
   * the focus blurs by distance (scene3dFinishBlurs in scene3d_gpu.c), all 0
   * for none of them. With any of them the eye, the way it looks and
   * uInvViewProj are filled whether there are clouds or not. */
  float4 uFocus;    /* x: the focus blur by distance, SCENE3D_FOCUS_DEPTH,
                       _BAND or _CLOSE, 0 for none; y: how much of it is
                       taken; z: the half width of what it keeps sharp, in
                       squares; w: how fast it grows past that */
  float4 uFocusAt;  /* xyz: the place the camera follows; w: its distance
                       along the way the eye looks */
  float4 uFocusWay; /* xz: the way up the picture along the ground, unit; y:
                       how far round the place followed the focus blur keeps
                       sharp, in squares; w: the picture's height in pixels */
  float4 uSight;    /* x: 1 blurs what is out of sight; y: that blur's
                       standard deviation, as a part of the picture's height;
                       z: the focus blur's; w: 1 draws the line round what is
                       in sight */
  float4 uSoftStep; /* xy: one pixel of the scene in uv while this draws the
                       first step of a blur (blurSource), 0 otherwise; z: 1
                       for the blur of what is out of sight, 2 for the focus
                       blur */
  /* The squares the picture is kept to, as scene3d.frag.hlsl's uWindow: z
     below x for none. With one the eye, the way it looks and uInvViewProj
     are filled, and a pixel is judged by where its line of sight meets level
     ground. */
  float4 uWindow;
  float4 uWindowColour; /* rgb: the picture everywhere outside the window */
};

/* Built with SCENE3D_QUALITY_MOST defined (as scene3d.frag.hlsl explains),
 * the shader keeps only what the quality levels below ultra draw: ultra
 * quality's finish (uAir.w), its tone fold (uTone.x) and the focus blurs
 * by distance (uFocus.x, which only ultra's focusKinds turns on) are read
 * as 0, so the shader compiler leaves out the code behind them. Without the
 * define the shader is the same as it always was. */
#if defined(SCENE3D_QUALITY_MOST) && SCENE3D_QUALITY_MOST < 3
#define uAir float4(uAir.xyz, 0.0)
#define uTone float4(0.0, uTone.yzw)
#define uFocus float4(0.0, uFocus.yzw)
#endif

struct FragmentInput {
  float2 uv : TEXCOORD0;
};

/* The same whole-number hash and noise as scene3d_sky.frag.hlsl. */
float hash21(float2 p) {
  uint2 q = asuint(int2(floor(p))) * uint2(1597334673u, 3812015801u);
  uint n = (q.x ^ q.y) * 1597334673u;
  return float(n >> 8) * (1.0 / 16777216.0);
}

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

/* How much cloud covers a point of the sheet, given in squares across the
 * map, 0..1. The pattern drifts with the time, a square and a bit a second.
 * Past 0.66 is cloud, which is a small part of the sheet: separate little
 * clouds with clear ground between them, and not a covering. */
float cloudCover(float2 at) {
  float2 p = (at + float2(1.2, 0.4) * uCloudSun.w) * uSharp.y;
  float n = valueNoise(p) * 0.60 + valueNoise(p * 2.3 + 7.1) * 0.28 +
            valueNoise(p * 5.1 + 3.7) * 0.12;
  return n;
}

/* cloudCover with its two finer layers of detail each kept by 0..1 and the
 * rest of them evened out, for where a pixel covers more than that detail. */
float cloudCoverKept(float2 at, float middle, float fine) {
  float2 p = (at + float2(1.2, 0.4) * uCloudSun.w) * uSharp.y;
  return valueNoise(p) * 0.60 +
         lerp(0.5, valueNoise(p * 2.3 + 7.1), middle) * 0.28 +
         lerp(0.5, valueNoise(p * 5.1 + 3.7), fine) * 0.12;
}

/* Ultra quality's fold, as film takes light: up to knee a colour is left as
 * it was drawn; above it the brightest of its three parts comes towards
 * white along a long shoulder and the other two keep their share of it, so
 * a bright colour stays its colour where it would have gone flat white.
 * Only the very brightest is bleached part of the way to white, as the
 * middle of a fire is. */
float3 filmFold(float3 colour, float knee) {
  float peak = max(colour.r, max(colour.g, colour.b));
  if (peak <= knee) {
    return colour;
  }
  float over = (peak - knee) / (1.0 - knee);
  float folded = knee + (1.0 - knee) * over / (1.0 + over);
  float3 kept = colour * (folded / peak);
  float bleach = 0.7 * smoothstep(1.4, 3.6, peak);
  return lerp(kept, float3(folded, folded, folded), bleach);
}

/* ------------------------------------------------------------------------
 * Ultra quality's finish: everything above, done more carefully, with more
 * on top. Shading in the corners where things meet from the corners' image,
 * a glow that spreads wide from what is very bright, air that thickens with
 * distance and lies as mist in low ground far off and glows warm towards the
 * sun, clouds shaped and lit as the sky's own are, and a colour grade that
 * warms the light, cools the shade and darkens the corners of the picture a
 * little. The middle of the picture, where the player's tank is, is left
 * clear of the air and of the darkening.
 * ---------------------------------------------------------------------- */

static const float2x2 kLayerTurn = float2x2(0.80, -0.60, 0.60, 0.80);

float lightness(float3 c) {
  return dot(c, float3(0.2126, 0.7152, 0.0722));
}

/* As the sky's (scene3d_sky.frag.hlsl): four layers of noise, 0..1; fine
 * evens out the two finest, 0 to 1. */
float layeredNoise(float2 p, float fine) {
  float n = valueNoise(p) * 0.5333;
  p = mul(kLayerTurn, p) * 2.03 + float2(17.1, 3.4);
  n += valueNoise(p) * 0.2667;
  p = mul(kLayerTurn, p) * 2.01 + float2(5.2, 31.7);
  n += lerp(0.5, valueNoise(p), fine) * 0.1333;
  p = mul(kLayerTurn, p) * 2.04 + float2(23.9, 11.3);
  n += lerp(0.5, valueNoise(p), fine) * 0.0667;
  return n;
}

/* The first two layers of layeredNoise alone. */
float roughNoise(float2 p) {
  float n = valueNoise(p) * 0.5333;
  p = mul(kLayerTurn, p) * 2.03 + float2(17.1, 3.4);
  n += valueNoise(p) * 0.2667;
  return n + 0.2;
}

/* The sun's colour with its brightness taken out. */
float3 sunHue() {
  float3 c = max(uSunLight.rgb, 0.0);
  return c / max(max(c.r, max(c.g, c.b)), 1e-3);
}

/* Where a point of the clouds' sheet is in the clouds' own pattern: drifting
 * with the time and pushed about by a coarser pattern, so the clouds are
 * ragged and not round. */
float2 ultraCloudAt(float2 at) {
  float2 p = (at + float2(1.2, 0.4) * uCloudSun.w) * uSharp.y;
  return p + (float2(valueNoise(p * 0.6 + 2.3),
                     valueNoise(p * 0.6 + 8.7)) - 0.5) * 0.7;
}

/* How much cloud covers a point of the pattern, 0..1, and in lit how much
 * thicker it is a little towards the sun, -1..1. */
float ultraCloudCover(float2 p, float fine, out float lit) {
  float n = layeredNoise(p, fine);
  float2 sunFlat = uCloudSun.xz / max(length(uCloudSun.xz), 1e-4);
  lit = saturate((n - roughNoise(p + sunFlat * 0.30)) * 4.0 * 0.5 + 0.5) *
        2.0 - 1.0;
  return n;
}

/* Where clouds start in ultraCloudCover's numbers: as few as the plain
 * clouds, a part of the sheet with clear sky between. */
static const float kCloudStart = 0.62;

/* A cloud's colour after the fold (lit as ultraCloudCover's; from below for
 * clouds overhead): the side facing the sun bright and a little warm, the
 * side away and the underside grey-blue towards the sky overhead, and thin
 * edges bright where the cloud is in front of the sun. */
float3 ultraCloudColour(float3 ray, float thick, float lit, bool below) {
  float3 white = uCloudColour.rgb;
  float3 hue = sunHue();
  float3 sunny = white * (1.02 + 0.06 * hue);
  float3 sky = saturate(uAirHigh.rgb);
  float3 shade = lerp(white * 0.72, sky * 0.9 + 0.06, 0.40);
  float light = below ? saturate(0.42 + 0.60 * lit - 0.35 * thick)
                      : saturate(0.72 + 0.50 * lit - 0.10 * thick);
  float3 colour = lerp(shade, sunny, light);
  float towardsSun = saturate(dot(ray, uSunWay.xyz));
  colour += hue * pow(towardsSun, 10.0) * (1.0 - thick) * 0.35;
  return colour;
}

/* The corners' shading at a pixel from the half-size image, which has the
 * shading in red, the distance in green and how near thinned trees are in
 * blue: of the four nearest of its pixels, those at the pixel's own
 * distance count, so the shading of a tank does not spill onto the ground
 * far behind it. Behind a thinned tree (thinned) the distance is the
 * tree's, and the four count alike. Round thinned trees, which are round
 * the player's tank, the shading is left out. */
float ultraCorners(float2 uv, float along, bool thinned) {
  if (along > 50000.0) {
    return 1.0;
  }
  float2 pos = uv / uTexel.xy - 0.5;
  float2 base = floor(pos);
  float2 f = pos - base;
  float sum = 0.0, weights = 0.0, near = 0.0;
  [unroll] for (int i = 0; i < 4; i++) {
    float2 corner = float2(float(i & 1), float(i >> 1));
    float3 s = uOpen.SampleLevel(uOpenSampler,
                                 (base + corner + 0.5) * uTexel.xy, 0.0).rgb;
    float2 bi = lerp(1.0 - f, f, corner);
    float w = thinned ? bi.x * bi.y + 1e-5
                      : bi.x * bi.y / (0.02 + abs(s.y - along) / along) + 1e-5;
    sum += s.x * w;
    weights += w;
    near += s.z * bi.x * bi.y;
  }
  return lerp(sum / weights, 1.0, thinned ? 1.0 : saturate(near * 4.0));
}

/* The blur at the top and bottom, smoother than high quality's and kept to
 * one distance: how much a pixel blurs grows with how far it is from the
 * distance of the place kept sharp, and a sample counts by how much it blurs
 * itself, so a sharp edge does not smear over what is behind it. */
float ultraBlurOf(float along, float focus) {
  return lerp(0.45, 1.0, saturate(abs(min(along, 4.0 * focus) - focus) /
                                  (0.35 * focus)));
}

float3 ultraTilt(float2 uv, float3 colour, float along) {
  float amount = smoothstep(uBlur.y, 0.5, abs(uv.y - 0.5));
  float2 fromSharp = (uv - uBlur.zw) * float2(uPicture.x, 1.0);
  amount *= smoothstep(uSharp.x, uSharp.x * 1.8, length(fromSharp));
  if (amount * uBlur.x <= 0.0004) {
    return colour;
  }
  float focus = max(abs(uScene.SampleLevel(uSceneSampler, uBlur.zw, 0.0).a),
                    0.5);
  float mine = ultraBlurOf(along, focus);
  float radius = amount * uBlur.x * 1.35 * mine;
  float2 reach = float2(radius / uPicture.x, radius);
  float3 sum = colour;
  float weights = 1.0;
  [unroll] for (int i = 0; i < 16; i++) {
    float angle = float(i) * 2.3999632;
    float outward = sqrt((float(i) + 0.5) / 16.0);
    float4 s = uScene.SampleLevel(uSceneSampler,
                                  uv + float2(cos(angle), sin(angle)) *
                                           outward * reach, 0.0);
    float w = saturate(ultraBlurOf(abs(s.a), focus) / mine);
    sum += s.rgb * w;
    weights += w;
  }
  return sum / weights;
}

/* The place a pixel shows, from its place in the picture and its distance
 * along the way the eye looks. */
float3 blurPoint(float2 uv, float along) {
  float4 farPoint = mul(uInvViewProj, float4(uv.x * 2.0 - 1.0,
                                             1.0 - uv.y * 2.0, 1.0, 1.0));
  float3 ray = normalize(farPoint.xyz / farPoint.w - uCloudEye.xyz);
  float facing = max(dot(ray, uCloudLook.xyz), 0.001);
  return uCloudEye.xyz + ray * (along / facing);
}

/* How much in sight the ground under a pixel is, the lit map's green read
 * there between the squares' middles: 1 in sight and for the sky, a half on
 * the edge between a square in sight and one out of it. */
float sightSeen(float2 uv, float along) {
  if (along > 50000.0) {
    return 1.0;
  }
  return uLitMap.SampleLevel(uLitSampler, blurPoint(uv, along).xz / 256.0,
                             0.0).g;
}

/* How much of the blur of what is out of sight a pixel takes, 0 to 1:
 * nothing on the side of the edge in sight, coming in over the half square
 * past it, and never on the player's own tank or the sky. */
float sightAmount(float2 uv, float along) {
  if (along > 50000.0) {
    return 0.0;
  }
  float3 at = blurPoint(uv, along);
  float seen = uLitMap.SampleLevel(uLitSampler, at.xz / 256.0, 0.0).g;
  return smoothstep(0.5, 1.0, 1.0 - seen) *
         smoothstep(0.8, 1.3, length(at.xz - uFocusAt.xz));
}

/* How much of the focus blur a pixel takes, 0 to 1, by how far past the
 * part kept sharp it is: along the ground up or down the picture
 * (SCENE3D_FOCUS_BAND), or nearer or further from the eye, over its own
 * distance, as a lens blurs. The sky takes it all; the ground round the
 * place followed none. */
float focusAmount(float2 uv, float along) {
  if (along > 50000.0) {
    return uFocus.y;
  }
  float2 off = blurPoint(uv, along).xz - uFocusAt.xz;
  float past = uFocus.x > 2.5 && uFocus.x < 3.5
                   ? abs(dot(off, uFocusWay.xz)) - uFocus.z
                   : abs(along - uFocusAt.w) - uFocus.z;
  past = max(past, 0.0);
  float amount =
      saturate(past * past / (past + 1.0) / max(along, 0.5) * uFocus.w);
  return amount * smoothstep(uFocusWay.y, uFocusWay.y + 1.5, length(off)) *
         uFocus.y;
}

/* A thin light line along the edge of what is in sight, where the lit map's
 * green crosses a half: about a pixel and a half wide whatever the distance,
 * faded out where a square is under a few pixels across and where the
 * ground breaks, as at the edge of a roof, so it does not crawl. */
float3 sightLine(float3 colour, float seen) {
  float change = fwidth(seen);
  float apart = abs(seen - 0.5) / max(change, 1e-4);
  float mark = 1.0 - smoothstep(0.6, 1.6, apart);
  mark *= 1.0 - smoothstep(0.12, 0.35, change);
  return lerp(colour, float3(0.96, 0.94, 0.86), 0.45 * mark);
}

/* Kept to a window: a pixel whose line of sight meets level ground (y = 0)
 * outside it is the window's colour, whatever it shows, the sky included.
 * The camera looking down on the window fits its squares to the picture at
 * that level, so this is the window's part of the picture to the pixel. */
float3 windowKept(float2 uv, float3 colour) {
  if (!(uWindow.z > uWindow.x)) {
    return colour;
  }
  float4 farPoint = mul(uInvViewProj, float4(uv.x * 2.0 - 1.0,
                                             1.0 - uv.y * 2.0, 1.0, 1.0));
  float3 ray = farPoint.xyz / farPoint.w - uCloudEye.xyz;
  if (!(ray.y < -1e-6)) {
    return uWindowColour.rgb;
  }
  float2 at = uCloudEye.xz + ray.xz * (-uCloudEye.y / ray.y);
  if (at.x < uWindow.x || at.y < uWindow.y || at.x >= uWindow.z ||
      at.y >= uWindow.w) {
    return uWindowColour.rgb;
  }
  return colour;
}

/* The first step of a blur, drawn into a picture half the size: the scene
 * there, each part of it by how much it is to be blurred, with that amount
 * in alpha, from the four of the scene's pixels it covers. What is to stay
 * sharp counts for nothing, so it never spreads into the blur, and the
 * brightest is capped, so one bright point does not stand out of it. The
 * blur itself is this smeared across and down (scene3d_bloom.frag.hlsl). */
float4 blurSource(float2 uv) {
  float4 sum = float4(0.0, 0.0, 0.0, 0.0);
  for (int dy = 0; dy < 2; dy++) {
    for (int dx = 0; dx < 2; dx++) {
      float2 at = uv + (float2(dx, dy) - 0.5) * uSoftStep.xy;
      float4 s = uScene.SampleLevel(uSceneSampler, at, 0.0);
      float amount = uSoftStep.z > 1.5 ? focusAmount(at, abs(s.a))
                                       : sightAmount(at, abs(s.a));
      sum += float4(clamp(s.rgb, 0.0, 4.0) * amount, amount);
    }
  }
  return sum * 0.25;
}

/* How wide the blur at the top and bottom is at a pixel, as a part of the
 * picture's height, before what it keeps to one distance. */
float builtInBlurOf(float2 uv) {
  float amount = smoothstep(uBlur.y, 0.5, abs(uv.y - 0.5));
  float2 fromSharp = (uv - uBlur.zw) * float2(uPicture.x, 1.0);
  amount *= smoothstep(uSharp.x, uSharp.x * 1.8, length(fromSharp));
  return amount * uBlur.x;
}

/* The blur of what is out of sight and the focus blur at a pixel, whichever
 * is the wider there, given how wide the blur at the top and bottom already
 * done (colour) is, as a standard deviation in parts of the height: where
 * that is the widest, colour is kept. A blur at a pixel is as much of its
 * blurred picture as the pixel's own amount, the blurred picture being the
 * scene round it that is itself blurred, and nothing of what stays sharp. */
float3 blurBlend(float2 uv, float3 sharp, float3 colour, float along,
                 float builtIn) {
  float sightPart = uSight.x > 0.5 ? sightAmount(uv, along) : 0.0;
  float focusPart = uFocus.x > 0.5 ? focusAmount(uv, along) : 0.0;
  float sightWide = sightPart * uSight.y;
  float focusWide = focusPart * uSight.z;
  if (max(sightWide, focusWide) <= builtIn) {
    return colour;
  }
  bool focusWider = focusWide >= sightWide;
  float4 soft = focusWider ? uFocusSoft.SampleLevel(uFocusSampler, uv, 0.0)
                           : uSightSoft.SampleLevel(uSightSampler, uv, 0.0);
  if (soft.a < 1e-3) {
    return colour;
  }
  float part = focusWider ? focusPart : sightPart;
  return lerp(sharp, soft.rgb / soft.a, part * saturate(soft.a * 8.0));
}

/* The air between the eye and what it sees, over what the scene's own haze
 * has done: the sky's colour in that direction, warmer towards the sun,
 * thickening with distance from about half way to where the scene's haze
 * begins, more in low ground (a mist far off), and glowing warm towards the
 * sun. Nothing near the eye. */
float3 ultraAir(float3 colour, float3 ray, float distance, float height) {
  float up = saturate(ray.y);
  float3 air = lerp(uAir.rgb, uAirHigh.rgb, 1.0 - pow(1.0 - up, 2.4));
  float3 hue = sunHue();
  float sunward = saturate(dot(ray, uSunWay.xyz));
  float3 warmed = air * hue / max(lightness(hue), 1e-3);
  air = lerp(air, warmed, 0.45 * pow(sunward, 3.0) * saturate(uSunWay.w));
  float begin = uAirHigh.w * 0.55;
  float deep = 1.0 - exp(-max(distance - begin, 0.0) / max(uSunLight.w, 1.0));
  float low = exp(-max(height - uGrade.w, 0.0) / 1.5);
  float haze = deep * (0.12 + 0.20 * low);
  colour = lerp(colour, air, haze);
  colour += uSunLight.rgb * (0.10 * pow(sunward, 4.0) + 0.25 * pow(sunward, 24.0)) *
            deep * uSunWay.w;
  return colour;
}

/* The colour grade, on the folded colour: a little more contrast in the
 * middle tones, kept off the darkest so dark greens stay green, the
 * strength of colour in the middle tones changed by the palette's
 * SCENE3D_GRADE_COLOUR (a little less, so the picture stays earthy), light a
 * touch warmer and shade a touch cooler, and the corners of the picture a
 * little darker. */
float3 ultraGrade(float3 colour, float2 uv) {
  float l = lightness(colour);
  float curve = l * l * (3.0 - 2.0 * l);
  float graded = lerp(l, curve, 0.14 * smoothstep(0.05, 0.30, l));
  colour *= graded / max(l, 1e-4);
  l = graded;
  float middle = saturate(4.0 * l * (1.0 - l));
  colour = max(l + (colour - l) * (1.0 + uTone.y * middle), 0.0);
  float lightPart = smoothstep(0.45, 1.0, l);
  float shadePart = 1.0 - smoothstep(0.04, 0.40, l);
  colour *= lerp(float3(1.0, 1.0, 1.0), float3(1.035, 1.005, 0.955), lightPart);
  colour *= lerp(float3(1.0, 1.0, 1.0), float3(0.955, 0.99, 1.05), shadePart);
  float2 fromMiddle = (uv - 0.5) * float2(uPicture.x, 1.0);
  float edge = length(fromMiddle) / length(float2(uPicture.x, 1.0) * 0.5);
  colour *= 1.0 - uGrade.y * smoothstep(0.50, 1.10, edge);
  return colour;
}

float4 ultraMain(float2 uv) {
  float4 here = uScene.SampleLevel(uSceneSampler, uv, 0.0);
  float3 colour = here.rgb;
  float along = abs(here.a);

  float3 sharp = colour;
  if (uBlur.x > 0.0) {
    colour = ultraTilt(uv, colour, along);
  }
  /* ultraTilt's disc is about as wide as a smear 0.95 times its radius. */
  if (uSight.x > 0.5 || uFocus.x > 0.5) {
    float builtIn = uBlur.x > 0.0 ? builtInBlurOf(uv) * 0.95 : 0.0;
    colour = blurBlend(uv, sharp, colour, along, builtIn);
  }
  if (uSight.w > 0.5) {
    colour = sightLine(colour, sightSeen(uv, along));
  }
  /* Half as much round the place kept sharp, the player's tank, which
   * stays clean, and which thinned trees are seen round. */
  float2 fromFocus = (uv - uBlur.zw) * float2(uPicture.x, 1.0);
  colour *= lerp(1.0, ultraCorners(uv, along, here.a < 0.0),
                 lerp(0.5, 1.0, smoothstep(0.06, 0.18, length(fromFocus))));

  float4 farPoint = mul(uInvViewProj, float4(uv.x * 2.0 - 1.0,
                                             1.0 - uv.y * 2.0, 1.0, 1.0));
  float3 ray = normalize(farPoint.xyz / farPoint.w - uCloudEye.xyz);
  float facing = max(dot(ray, uCloudLook.xyz), 0.001);
  bool ground = along < 50000.0;
  float3 at = uCloudEye.xyz + ray * (along / facing);

  /* The clouds, as the plain finish's, shaped and lit. */
  float cloud = 0.0;
  float thick = 0.0;
  float lit = 0.0;
  bool overhead = uSharp.z > 0.5;
  /* How much a pixel turns, worked out where every pixel takes the same
   * path. */
  float turn = length(fwidth(ray));
  if (uCloudLook.w > 0.0) {
    if (!overhead && ground) {
      /* Soft shadows on the ground under them, a little cool. */
      float rise = max(uCloudEye.w - at.y, 0.0);
      float2 under = at.xz + uCloudSun.xz * (rise / max(uCloudSun.y, 0.3));
      float shadowLit;
      float n = ultraCloudCover(ultraCloudAt(under), 0.0, shadowLit);
      float shade = smoothstep(kCloudStart - 0.10, kCloudStart + 0.14, n) *
                    uCloudLook.w;
      colour *= lerp(float3(1.0, 1.0, 1.0), float3(0.70, 0.74, 0.84), shade);
    }
    float drop = uCloudEye.y - uCloudEye.w;
    if (overhead) {
      if (ray.y > 0.001) {
        float sheet = -drop / ray.y;
        if (sheet * facing < along) {
          float spread = sheet * turn / ray.y * uSharp.y;
          float fine = 1.0 - smoothstep(0.05, 0.20, spread);
          float soft = smoothstep(0.30, 1.20, spread);
          float n = ultraCloudCover(ultraCloudAt(uCloudEye.xz + ray.xz * sheet),
                                    fine, lit);
          cloud = smoothstep(kCloudStart - 0.06 - 0.10 * soft,
                             kCloudStart + 0.16 + 0.10 * soft, n);
          cloud *= 1.0 - 0.4 * soft;
          thick = smoothstep(kCloudStart + 0.06, kCloudStart + 0.30, n);
          cloud *= smoothstep(0.004, 0.10, ray.y);
          cloud *= 0.80 * uCloudLook.w;
          float level = max(length(ray.xz), 1e-4);
          float east = smoothstep(0.05, 0.85, ray.x / level);
          cloud *= lerp(1.0, east, uCloudColour.w);
          [unroll] for (int m = 0; m < 2; m++) {
            float towards = dot(ray, uMarkClear[m].xyz);
            cloud *= 1.0 - smoothstep(uMarkClear[m].w,
                                      lerp(uMarkClear[m].w, 1.0, 0.5),
                                      towards);
          }
        }
      }
    } else if (ray.y < -0.001) {
      float sheet = drop / -ray.y;
      if (sheet * facing < along) {
        float n = ultraCloudCover(ultraCloudAt(uCloudEye.xz + ray.xz * sheet),
                                  0.45, lit);
        cloud = smoothstep(kCloudStart - 0.05, kCloudStart + 0.15, n);
        thick = smoothstep(kCloudStart + 0.06, kCloudStart + 0.30, n);
        cloud *= 1.0 - smoothstep(3.0 * drop, 7.0 * drop, sheet);
        float2 fromSharp = (uv - uBlur.zw) * float2(uPicture.x, 1.0);
        cloud *= lerp(0.40, 1.0, smoothstep(0.08, 0.30, length(fromSharp)));
        cloud *= 0.66 * uCloudLook.w;
      }
    }
  }

  if (ground) {
    colour = ultraAir(colour, ray, along / facing, at.y);
  }

  /* The glow: high quality's close round what is bright, and a wider one
   * from a picture half its size again, read between its pixels so its
   * squares do not show. */
  colour += uGlow.SampleLevel(uGlowSampler, uv, 0.0).rgb * uPicture.y;
  float3 wide = float3(0.0, 0.0, 0.0);
  [unroll] for (int i = 0; i < 4; i++) {
    float2 off = (float2(float(i & 1), float(i >> 1)) - 0.5) * uTexel.zw;
    wide += uWide.SampleLevel(uWideSampler, uv + off, 0.0).rgb;
  }
  colour += wide * 0.25 * uGrade.x;
  colour *= uPicture.w;
  /* The grade keeps a colour's balance by its lightness, and would turn
   * one whose lightness is below nothing bright: there is none. */
  colour = max(colour, 0.0);
  colour = filmFold(colour, uPicture.z);

  if (cloud > 0.0) {
    colour = lerp(colour, ultraCloudColour(ray, thick, lit, overhead), cloud);
  }
  if (uGrade.z > 0.5) {
    colour = ultraGrade(colour, uv);
  }
  colour = windowKept(uv, colour);
  return float4(colour, 1.0);
}

float4 main(FragmentInput input) : SV_Target0 {
  if (uSoftStep.x > 0.0) {
    return blurSource(input.uv);
  }
  if (uAir.w > 0.5) {
    return ultraMain(input.uv);
  }
  float2 uv = input.uv;
  float4 here = uScene.SampleLevel(uSceneSampler, uv, 0.0);
  float3 colour = here.rgb;
  /* A tree's pixel drawn see-through over a tank or a builder has its
   * distance as less than nothing (scene3d.frag.hlsl). */
  here.a = abs(here.a);

  if (uBlur.x > 0.0) {
    float amount = smoothstep(uBlur.y, 0.5, abs(uv.y - 0.5));
    float2 fromSharp = (uv - uBlur.zw) * float2(uPicture.x, 1.0);
    amount *= smoothstep(uSharp.x, uSharp.x * 1.8, length(fromSharp));
    float radius = amount * uBlur.x;
    if (radius > 0.0004) {
      /* Twelve more samples on two rings. */
      static const float2 kRing[6] = {
        float2(1.0, 0.0),   float2(0.5, 0.866),   float2(-0.5, 0.866),
        float2(-1.0, 0.0),  float2(-0.5, -0.866), float2(0.5, -0.866)
      };
      float2 reach = float2(radius / uPicture.x, radius);
      float3 sum = colour;
      for (int i = 0; i < 6; i++) {
        sum += uScene.SampleLevel(uSceneSampler, uv + kRing[i] * reach, 0.0).rgb;
        sum += uScene.SampleLevel(uSceneSampler,
                                  uv + kRing[i].yx * reach * 0.5, 0.0).rgb;
      }
      colour = sum / 13.0;
    }
  }
  /* What is out of sight blurred, and the line round what is in sight. The
   * rings above are about as wide as a smear 0.6 times their radius. */
  if (uSight.x > 0.5) {
    float builtIn = uBlur.x > 0.0 ? builtInBlurOf(uv) * 0.6 : 0.0;
    colour = blurBlend(uv, here.rgb, colour, here.a, builtIn);
  }
  if (uSight.w > 0.5) {
    colour = sightLine(colour, sightSeen(uv, here.a));
  }

  /* Creases: 1 in the open, less where things meet. */
  colour *= uOpen.SampleLevel(uOpenSampler, uv, 0.0).r;

  /* The clouds. The scene's alpha is how far along the way the eye looks
   * each pixel's surface is, and a cloud is drawn only where the sheet is
   * nearer than that. Nothing of this is done without them. */
  float cloud = 0.0;
  float thick = 0.0;
  bool overhead = uSharp.z > 0.5;
  if (uCloudLook.w > 0.0) {
    float4 farPoint = mul(uInvViewProj, float4(uv.x * 2.0 - 1.0,
                                               1.0 - uv.y * 2.0, 1.0, 1.0));
    float3 ray = normalize(farPoint.xyz / farPoint.w - uCloudEye.xyz);
    float facing = max(dot(ray, uCloudLook.xyz), 0.001);
    /* A faint shadow on the ground under a cloud: the sheet looked at from
     * the ground towards the sun. Not on the sky, and not with the clouds
     * overhead. */
    if (!overhead && here.a < 50000.0) {
      float3 at = uCloudEye.xyz + ray * (here.a / facing);
      float rise = max(uCloudEye.w - at.y, 0.0);
      float2 under = at.xz + uCloudSun.xz * (rise / max(uCloudSun.y, 0.3));
      float shade = smoothstep(0.66, 0.74, cloudCover(under));
      colour *= 1.0 - 0.22 * uCloudLook.w * shade;
    }
    float drop = uCloudEye.y - uCloudEye.w;
    if (overhead) {
      /* Seen from below, only where the eye looks up. Low down the sheet is
       * seen nearly edge on and far off, where a pixel covers more of it
       * than the noise's finer detail: that detail is left out and the
       * clouds' edges softened by as much as a pixel covers, so the far ones
       * run together into a faint haze and not into specks and streaks, and
       * they fade out towards the horizon. How much a pixel covers comes
       * from how much the ray turns from one pixel to the next, worked out
       * here where every pixel still takes the same path. */
      float turn = length(fwidth(ray));
      if (ray.y > 0.001) {
        float along = -drop / ray.y;
        if (along * facing < here.a) {
          /* A pixel's reach on the sheet, in clouds. */
          float spread = along * turn / ray.y * uSharp.y;
          float n = cloudCoverKept(uCloudEye.xz + ray.xz * along,
                                   1.0 - smoothstep(0.12, 0.45, spread),
                                   1.0 - smoothstep(0.05, 0.20, spread));
          float soft = smoothstep(0.30, 1.20, spread);
          cloud = smoothstep(0.66 - 0.16 * soft, 0.74 + 0.06 * soft, n);
          cloud *= 1.0 - 0.5 * soft;
          thick = smoothstep(0.70, 0.86, n);
          cloud *= smoothstep(0.004, 0.10, ray.y);
          cloud *= 0.70 * uCloudLook.w;
          /* Gathered in the east, as the sky's own are, and kept off the
           * marks in the sky that tell the way round. */
          float level = max(length(ray.xz), 1e-4);
          float east = smoothstep(0.05, 0.85, ray.x / level);
          cloud *= lerp(1.0, east, uCloudColour.w);
          [unroll] for (int m = 0; m < 2; m++) {
            float towards = dot(ray, uMarkClear[m].xyz);
            cloud *= 1.0 - smoothstep(uMarkClear[m].w,
                                      lerp(uMarkClear[m].w, 1.0, 0.5),
                                      towards);
          }
        }
      }
    } else if (ray.y < -0.001) {
      float along = drop / -ray.y;
      if (along * facing < here.a) {
        float n = cloudCover(uCloudEye.xz + ray.xz * along);
        cloud = smoothstep(0.66, 0.74, n);
        thick = smoothstep(0.70, 0.86, n);
        /* Thinning out far off, where the sheet is seen edge on, and round
         * the place the picture keeps sharp, the player's tank, so what
         * is played stays in sight. */
        cloud *= 1.0 - smoothstep(3.0 * drop, 7.0 * drop, along);
        float2 fromSharp = (uv - uBlur.zw) * float2(uPicture.x, 1.0);
        cloud *= lerp(0.40, 1.0, smoothstep(0.08, 0.30, length(fromSharp)));
        cloud *= 0.62 * uCloudLook.w;
      }
    }
  }
  colour += uGlow.SampleLevel(uGlowSampler, uv, 0.0).rgb * uPicture.y;
  colour *= uPicture.w;
  /* Up to uPicture.z a colour is left exactly as it was drawn; above it the
   * rest of the way to white is approached and never passed. */
  float knee = uPicture.z;
  if (uTone.x > 0.5) {
    colour = filmFold(colour, knee);
  } else {
    float3 over = max(colour - knee, 0.0);
    colour = min(colour, knee) +
             (1.0 - knee) * (1.0 - exp(-over / (1.0 - knee)));
  }
  /* From above, white where the clouds are thick, a little blue-grey at
   * their edges; from below, a little greyer where they are thick. */
  float3 white = overhead
      ? lerp(float3(0.92, 0.94, 0.97), float3(0.80, 0.82, 0.86), thick)
      : lerp(float3(0.84, 0.88, 0.94), float3(1.0, 1.0, 1.0), thick);
  colour = lerp(colour, white * uCloudColour.rgb, cloud);
  colour = windowKept(uv, colour);
  return float4(colour, 1.0);
}
