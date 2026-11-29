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

/*********************************************************
 *Name:          Scene3D Palette
 *Filename:      scene3d_palette.h
 *Purpose:
 *  The colours and the finish of the 3D view's miniature
 *  look (SCENE3D_STYLE_MINIATURE, which a skin chooses), in
 *  one place: every part drawn in that look takes its
 *  colours from here, so that the ground, the
 *  water, the buildings, the trees and the models look
 *  painted by the same hand, as a tabletop model is.
 *
 *  The palette is narrow and earthy. No scenery colour is
 *  stronger than SCENE3D_PAL_CEILING (saturation, as HSV has
 *  it) or brighter or darker than SCENE3D_PAL_VALUE_TOP and
 *  _FLOOR; the shaders hold the scenery to that whatever
 *  colour it is built with. What matters in play is left
 *  out of the hold and keeps its own colours: team colours
 *  on tanks, pillboxes and bases, shells, the flash of an
 *  explosion, mines and the marks over the map.
 *
 *  Everything is matt (SCENE3D_FINISH_*): no glossy paint
 *  and no mirror highlights on models, buildings or roads.
 *  Only water shines, and softly. Where a thing meets the
 *  ground it picks up the ground's dust, fading out with
 *  height (SCENE3D_DUST_*).
 *
 *  This file is read both by C and by the HLSL shaders in
 *  shaders/, which include it, so it holds nothing but
 *  #defines of plain numbers. A colour is three whole
 *  numbers 0..255, red, green and blue, as written in a
 *  colour picker. These are the built-in values: a skin may
 *  replace any of them by name in its skin.ini's
 *  [Scene3dPalette] section (scene3d_palette_names.h), so
 *  the ground builder reads them through the palette it
 *  builds with (PALRGB) and the shaders through their
 *  uniforms (PAL(SCENE3D_PALI_X) and the rest).
 *
 *  A skin's [Scene3d] colours still change what they change:
 *  the colours below are the built-in ones, which a skin's
 *  colour moves as it moved the colours these replace.
 *
 *  The plain look does not read this file, at any quality,
 *  but for ultra quality's water and the sea beyond the
 *  map.
 *********************************************************/

#ifndef SCENE3D_PALETTE_H
#define SCENE3D_PALETTE_H

/* ---- the hold on scenery ---- */

/* The most saturation (HSV, 0..1) any scenery colour has. */
#define SCENE3D_PAL_CEILING     0.45
/* The brightest and darkest (HSV value, 0..1) a scenery colour is. */
#define SCENE3D_PAL_VALUE_TOP   0.78
#define SCENE3D_PAL_VALUE_FLOOR 0.07
/* The palette's greens are olive: a scenery green bluer than
 * SCENE3D_PAL_GREEN_TOP (an HSV hue in degrees) keeps only
 * SCENE3D_PAL_GREEN_KEEP of how far past it it is, dying away towards cyan
 * and blue, which are left alone. */
#define SCENE3D_PAL_GREEN_TOP   88.0
#define SCENE3D_PAL_GREEN_KEEP  0.40

/* ---- grass and earth ---- */

#define SCENE3D_PAL_GRASS         95, 106, 58  /* grass flock, mid */
#define SCENE3D_PAL_GRASS_LIGHT  138, 138, 78  /* its highlight */
#define SCENE3D_PAL_GRASS_SHADE   65, 74, 43   /* its shade, moss */
#define SCENE3D_PAL_GRASS_DRY    166, 150, 92  /* dry grass, ochre */
#define SCENE3D_PAL_SOIL          91, 74, 54   /* earth */
#define SCENE3D_PAL_SOIL_DARK     59, 49, 39   /* dark earth, forest floor */
#define SCENE3D_PAL_LITTER       110, 90, 62   /* fallen leaves */
#define SCENE3D_PAL_DUST         138, 117, 86  /* dust, grit, trodden earth */
#define SCENE3D_PAL_SAND         171, 156, 124 /* a beach */
#define SCENE3D_PAL_REED         106, 106, 64  /* reeds and rushes */
#define SCENE3D_PAL_SWAMP_MUD     74, 70, 54   /* a swamp's mud */
#define SCENE3D_PAL_SWAMP_WATER   44, 48, 41   /* its standing water */
#define SCENE3D_PAL_BURNT         74, 62, 50   /* scorched earth */
#define SCENE3D_PAL_CHAR          38, 34, 30   /* charred, a crater's middle */
#define SCENE3D_PAL_MOSS         110, 116, 66  /* moss cushions, on stone too */
#define SCENE3D_PAL_ASH          150, 142, 128 /* ash, pale grit */

/* ---- stone, roads and buildings ---- */

#define SCENE3D_PAL_STONE        125, 122, 114 /* stone and concrete */
#define SCENE3D_PAL_STONE_LIGHT  162, 157, 146 /* washed stone, copings */
#define SCENE3D_PAL_CONCRETE     142, 138, 128 /* a base's pad, kerbs */
#define SCENE3D_PAL_RUBBLE       122, 112, 100 /* gravel and broken stone */
#define SCENE3D_PAL_ASPHALT       85, 83, 77   /* a road */
#define SCENE3D_PAL_OIL           58, 56, 52   /* a stain on a road or slabs */
#define SCENE3D_PAL_PAVING       128, 124, 116 /* a paved field's slabs */
#define SCENE3D_PAL_PAVING_WARM  142, 130, 110 /* its buff slabs */
#define SCENE3D_PAL_PAVING_COOL  110, 112, 112 /* its grey slabs */
#define SCENE3D_PAL_LINE_PAINT   179, 171, 146 /* a road's worn centre line */
#define SCENE3D_PAL_BRICK        140, 100, 80  /* brick */
#define SCENE3D_PAL_BRICK_DARK   110, 80, 64   /* darker brick */
#define SCENE3D_PAL_BRICK_BUFF   160, 140, 110 /* buff brick */
#define SCENE3D_PAL_BRICK_BURNT   92, 68, 56   /* brick burnt dark */
#define SCENE3D_PAL_RENDER       178, 167, 143 /* a rendered wall */
#define SCENE3D_PAL_ROOF_TERRACOTTA 154, 108, 85 /* tiles */
#define SCENE3D_PAL_ROOF_SLATE   107, 112, 120 /* slate */
#define SCENE3D_PAL_ROOF_FELT     94, 92, 88   /* a flat roof's felt */
#define SCENE3D_PAL_GLASS         46, 50, 54   /* old glass */
#define SCENE3D_PAL_GLASS_GREY    56, 60, 60
#define SCENE3D_PAL_GLASS_DARK    34, 37, 41
#define SCENE3D_PAL_DOOR_RED      98, 60, 50   /* painted doors */
#define SCENE3D_PAL_DOOR_GREEN    62, 74, 58
#define SCENE3D_PAL_DOOR_BLUE     64, 72, 84
#define SCENE3D_PAL_WOOD         110, 90, 68   /* timber, bark */
#define SCENE3D_PAL_WOOD_PALE    154, 140, 116 /* weathered planks */
#define SCENE3D_PAL_BARK_PALE    184, 178, 164 /* a birch's bark */
#define SCENE3D_PAL_STEEL         94, 95, 96   /* steel plate */
#define SCENE3D_PAL_RUST         122, 90, 68   /* rust */

/* ---- trees and plants ---- */

#define SCENE3D_PAL_LEAF          84, 96, 58   /* leaves */
#define SCENE3D_PAL_LEAF_DARK     59, 70, 48   /* conifer needles */
#define SCENE3D_PAL_LEAF_LIGHT   120, 120, 74  /* birch, young leaves */
#define SCENE3D_PAL_LEAF_AUTUMN  140, 122, 78  /* turned leaves */
#define SCENE3D_PAL_LEAF_RUST    132, 96, 74   /* turned leaves, red */
#define SCENE3D_PAL_FLOWER_PALE  196, 188, 166 /* small flowers */
#define SCENE3D_PAL_FLOWER_YELLOW 180, 162, 102
#define SCENE3D_PAL_FLOWER_RED   148, 104, 84

/* ---- water ---- */

/* Water is scenery: a river is muddy and mostly shows the sky, the sea a
 * deeper grey-green. */
#define SCENE3D_PAL_RIVER         72, 76, 60   /* a river, seen into */
#define SCENE3D_PAL_RIVER_SHALLOW 104, 104, 80 /* over its shallows */
#define SCENE3D_PAL_SEA           63, 90, 90   /* the sea, seen into */
#define SCENE3D_PAL_SEA_SHALLOW   93, 114, 106 /* over its shallows */
#define SCENE3D_PAL_SEA_FAR       58, 80, 82   /* the sea beyond the map */
#define SCENE3D_PAL_FOAM         214, 210, 198 /* white water */
/* The least share of the sky reflected off water, however steeply it is
 * looked into. */
#define SCENE3D_PAL_WATER_SKY     0.42
/* How much of the sky's colour the reflection keeps. */
#define SCENE3D_PAL_WATER_SKY_COLOUR 0.60
/* What multiplies the sun's glint on water: it shines, softly. */
#define SCENE3D_PAL_WATER_GLINT   0.60

/* ---- models ---- */

#define SCENE3D_PAL_TANK_OLIVE    92, 95, 60   /* olive drab */

/* ---- the finish ---- */

/* The least roughness anything but water has (0 a mirror, 1 chalk). */
#define SCENE3D_FINISH_ROUGH      0.80
/* The most of a surface that is bare metal, which shines most. */
#define SCENE3D_FINISH_METAL      0.25
/* What multiplies how much of its shine a surface shows. */
#define SCENE3D_FINISH_SHINE      0.45
/* Ground that is wet (a bank by the water, a swamp's pools, a puddle on a
 * roof) keeps this much of its own shine and smoothness. */
#define SCENE3D_FINISH_WET        0.55

/* ---- dust where things meet the ground ---- */

#define SCENE3D_DUST_COLOUR      138, 117, 86  /* SCENE3D_PAL_DUST */
/* How much of a model's foot takes the dust's colour, and how high over its
 * foot it has faded out, in squares. */
#define SCENE3D_DUST_MODEL        0.36
#define SCENE3D_DUST_MODEL_HIGH   0.12
/* The same for the foot of a wall, a tree's trunk, a rock. */
#define SCENE3D_DUST_WALL         0.38
#define SCENE3D_DUST_WALL_HIGH    0.14
/* A colour this saturated (HSV) or more, a team's colour, takes none. */
#define SCENE3D_DUST_SPARE        0.55

/* ---- the light ---- */

/* The sun: one soft warm key light, as a lamp over a model. */
#define SCENE3D_LIGHT_KEY         1.10, 1.00, 0.84
/* The light from the sky: a cool soft fill. */
#define SCENE3D_LIGHT_FILL        0.97, 0.99, 1.04
/* How much of the sun a cast shadow keeps, so a shadow is soft, not black. */
#define SCENE3D_LIGHT_SHADOW      0.16
/* How much of their strength of colour the sky, the haze and the air keep,
 * so the sky sits with the ground. */
#define SCENE3D_PAL_SKY_COLOUR    0.72
/* How much the frame's finish adds to the strength of colour in the middle
 * tones (it added 0.16). */
#define SCENE3D_GRADE_COLOUR      -0.04

#endif /* SCENE3D_PALETTE_H */
