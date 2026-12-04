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
 *  Its last sections hold the colours of both looks that
 *  a skin may name as well: the effects (explosions, fire,
 *  smoke, dust, splashes and the marks tracks leave), the
 *  plain look's small things and bits on the ground, white
 *  water and rocks along a shore, and, read by no skin, the
 *  plain look's colours of the ground built in, which a
 *  skin's [Scene3d] section sets. Only the first
 *  SCENE3D_PAL_SHADER_COLOURS colours reach the shaders.
 *  Otherwise the plain look reads nothing here but for
 *  ultra quality's water and the sea beyond the map.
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
/* What multiplies the whitecaps on open sea; a dark sea (Sea) takes fewer
 * of them as well, so that they do not glare on it. */
#define SCENE3D_PAL_WATER_CAPS    1.0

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

/* Effects at every quality and in both looks: what a tank, a shell or a fall
 * throws up and leaves (scene3d_entities.c). */
/* dust a tank or a shell throws up */
#define SCENE3D_PAL_FX_DUST              176, 156, 118
#define SCENE3D_PAL_FX_MUD               96, 90, 62 /* mud thrown up in swamp */
/* grit off rubble and craters */
#define SCENE3D_PAL_FX_GRIT              146, 136, 124
/* white water off a boat */
#define SCENE3D_PAL_FX_WAKE              232, 240, 246
#define SCENE3D_PAL_FX_SMOKE_HANG        148, 142, 136 /* smoke left hanging */
/* a damaged pillbox's smoke */
#define SCENE3D_PAL_FX_SMOKE_PILL        104, 100, 98
#define SCENE3D_PAL_FX_SMOKE_PILL_DEAD   12, 11, 11 /* a dead pillbox's */
/* a hurt tank's, a little hurt */
#define SCENE3D_PAL_FX_SMOKE_HURT_PALE   200, 198, 194
#define SCENE3D_PAL_FX_SMOKE_HURT_GREY   96, 92, 90 /* badly hurt */
#define SCENE3D_PAL_FX_SMOKE_HURT_BLACK  46, 44, 43 /* nearly dead */
/* bits of a wall flung out */
#define SCENE3D_PAL_FX_BITS_BRICK        150, 96, 74
#define SCENE3D_PAL_FX_BITS_TIMBER       176, 140, 92 /* bits of a tree */
#define SCENE3D_PAL_FX_BITS_CHIPS        150, 112, 66 /* wood chips */
#define SCENE3D_PAL_FX_BITS_EARTH        104, 82, 56 /* clods flung out */
/* bits of a pillbox or road */
#define SCENE3D_PAL_FX_BITS_CONCRETE     156, 152, 144
#define SCENE3D_PAL_FX_BITS_METAL        70, 66, 62 /* bits of a tank */
#define SCENE3D_PAL_FX_BLAST_SMOKE       140, 128, 116 /* a blast's smoke */
#define SCENE3D_PAL_FX_BLAST_SOOT        46, 42, 40 /* its soot */
#define SCENE3D_PAL_FX_GUN_SMOKE         206, 198, 186 /* a gun's smoke */
#define SCENE3D_PAL_FX_BURN_SMOKE        100, 88, 78 /* a big blast's smoke */
#define SCENE3D_PAL_FX_CHAR              34, 31, 30 /* a wreck's burnt black */
#define SCENE3D_PAL_FX_EXHAUST           62, 60, 60 /* a tank's exhaust */
/* dust off a road or rubble */
#define SCENE3D_PAL_FX_DUST_ROAD         200, 192, 176
#define SCENE3D_PAL_FX_DUST_EARTH        182, 164, 132 /* dust off grass */
/* dust off a forest's floor */
#define SCENE3D_PAL_FX_DUST_FLOOR        136, 118, 90
#define SCENE3D_PAL_FX_LEAF_GREEN        76, 118, 46 /* leaves knocked off */
/* turned leaves knocked off */
#define SCENE3D_PAL_FX_LEAF_AUTUMN       164, 112, 44
/* a wake's foam at ultra quality */
#define SCENE3D_PAL_FX_WAKE_FOAM         236, 243, 248
/* a track's mark on grass */
#define SCENE3D_PAL_TRACK_GRASS          52, 44, 26
#define SCENE3D_PAL_TRACK_SWAMP          36, 32, 22 /* in swamp */
#define SCENE3D_PAL_TRACK_RUBBLE         66, 62, 58 /* on rubble */
/* a track's links pressed in at ultra */
#define SCENE3D_PAL_TREAD                44, 36, 22
#define SCENE3D_PAL_TREAD_FLOOR          34, 28, 18 /* on a forest's floor */
#define SCENE3D_PAL_TREAD_GRIT           58, 54, 50 /* on rubble and craters */
/* filled with water in swamp */
#define SCENE3D_PAL_TREAD_WET            14, 20, 17
/* a scorch where a shell burst */
#define SCENE3D_PAL_SCORCH               46, 42, 38
#define SCENE3D_PAL_SCORCH_RICH          40, 33, 26 /* at ultra quality */

/* Effects at every quality and in both looks: the explosions, flashes, fire,
 * splashes and sparks (scene3d_models.c). */
/* an explosion's flash */
#define SCENE3D_PAL_FX_FLASH             255, 250, 214
#define SCENE3D_PAL_FX_FIRE              255, 164, 48 /* its fire */
#define SCENE3D_PAL_FX_EMBER             206, 76, 30 /* its embers */
#define SCENE3D_PAL_FX_SMOKE             150, 144, 138 /* its smoke */
#define SCENE3D_PAL_FX_SOOT              74, 70, 70 /* its soot */
#define SCENE3D_PAL_FX_DEBRIS            58, 50, 44 /* what it throws */
#define SCENE3D_PAL_FX_RING              255, 236, 190 /* its ring */
/* a gun's flash, its heart */
#define SCENE3D_PAL_FX_MUZZLE_HOT        255, 252, 224
#define SCENE3D_PAL_FX_MUZZLE_WARM       255, 190, 70 /* its edge */
#define SCENE3D_PAL_FX_SPRAY             238, 246, 252 /* a splash's spray */
#define SCENE3D_PAL_FX_SPLASH_FOAM       232, 242, 250 /* a splash's foam */
#define SCENE3D_PAL_FX_FLAME_CORE        255, 236, 150 /* a fire's heart */
#define SCENE3D_PAL_FX_FLAME             255, 150, 40 /* its flames */
#define SCENE3D_PAL_FX_FLAME_TIP         232, 84, 26 /* their tips */
/* rings spreading on water */
#define SCENE3D_PAL_FX_RIPPLE            236, 244, 250
#define SCENE3D_PAL_FX_RIPPLE_TROUGH     44, 74, 98 /* between them */
#define SCENE3D_PAL_FX_SPARK_HOT         255, 246, 200 /* sparks */
#define SCENE3D_PAL_FX_SPARK_WARM        255, 176, 60 /* cooling sparks */
#define SCENE3D_PAL_FX_HEAT_0            96, 24, 8 /* fire from dull red */
#define SCENE3D_PAL_FX_HEAT_1            176, 50, 14
#define SCENE3D_PAL_FX_HEAT_2            238, 100, 26
#define SCENE3D_PAL_FX_HEAT_3            255, 154, 46
#define SCENE3D_PAL_FX_HEAT_4            255, 210, 110
/* to white, at ultra quality */
#define SCENE3D_PAL_FX_HEAT_5            255, 248, 228
/* a blast's dust at ultra */
#define SCENE3D_PAL_FX_BLAST_DUST        156, 134, 106
#define SCENE3D_PAL_FX_BLAST_DUST_OLD    138, 126, 112 /* as it settles */
#define SCENE3D_PAL_FX_BLAST_SMOKE_NEW   118, 96, 80 /* its new smoke */
#define SCENE3D_PAL_FX_BLAST_SMOKE_OLD   142, 132, 122 /* its old smoke */
#define SCENE3D_PAL_FX_BLAST_SOOT_DARK   58, 50, 46 /* its soot */
#define SCENE3D_PAL_FX_BLAST_HALO        255, 222, 160 /* its glow */
#define SCENE3D_PAL_FX_BLAST_RING_HOT    255, 214, 150 /* its ring, hot */
#define SCENE3D_PAL_FX_BLAST_RING_DUST   198, 178, 148 /* its ring of dust */
/* a gun's flash at ultra */
#define SCENE3D_PAL_FX_FLASH_CORE        255, 248, 214
#define SCENE3D_PAL_FX_FLASH_SHEATH      255, 176, 70
#define SCENE3D_PAL_FX_FLASH_BURST       255, 136, 40
#define SCENE3D_PAL_FX_FLASH_JET         255, 206, 120
#define SCENE3D_PAL_FX_FLASH_WHITE       255, 253, 244
/* its glow on the ground */
#define SCENE3D_PAL_FX_FLASH_GLOW        255, 186, 104
/* the dust it kicks up */
#define SCENE3D_PAL_FX_FLASH_KICKED      178, 160, 128
#define SCENE3D_PAL_FX_SPLASH_SPRAY      238, 245, 252 /* a splash at ultra */
#define SCENE3D_PAL_FX_SPLASH_MIST       226, 236, 244 /* its mist */
/* a fire at ultra, outside */
#define SCENE3D_PAL_FX_FIRE_OUTER        232, 78, 20
#define SCENE3D_PAL_FX_FIRE_MIDDLE       255, 156, 46
#define SCENE3D_PAL_FX_FIRE_CORE         255, 236, 168
#define SCENE3D_PAL_FX_FIRE_HALO         255, 130, 44 /* its glow */
#define SCENE3D_PAL_FX_BILLOW_PALE       172, 168, 162 /* a billow of smoke */
/* a big blast's streamers */
#define SCENE3D_PAL_FX_STREAMER          176, 170, 164
/* the thin smoke from some of the chimneys at ultra */
#define SCENE3D_PAL_FX_SMOKE_CHIMNEY     196, 190, 182
/* the puff out of a pillbox's slit as it fires, at ultra */
#define SCENE3D_PAL_FX_PILL_GUN_SMOKE    186, 180, 170
/* a builder's parachute coming down round him as he lands: its cloth and
 * the stripes between, as the built-in builder's parachute has them */
#define SCENE3D_PAL_FX_CHUTE_CLOTH       242, 240, 230
#define SCENE3D_PAL_FX_CHUTE_STRIPE      228, 100, 48
/* The life about the water at high and ultra quality (scene3d_entities.c):
 * a gull's body and the grey of its wings, a duck's plain brown, near the
 * forest bird's, and its head only a shade darker and greener, and a bubble
 * coming up through a swamp's standing water. Small and pale or drab, so none
 * of them can be taken for anything in the game. */
#define SCENE3D_PAL_FX_GULL              226, 228, 224
#define SCENE3D_PAL_FX_GULL_WING         164, 170, 174
#define SCENE3D_PAL_FX_DUCK              88, 78, 64
#define SCENE3D_PAL_FX_DUCK_HEAD         72, 70, 58
#define SCENE3D_PAL_FX_BUBBLE            124, 128, 112
/* The thin smoke off a fresh crater at medium quality and up
 * (scene3d_entities.c): a warm grey paler than a blast's smoke, so it reads
 * as what is left of one and hides nothing. */
#define SCENE3D_PAL_FX_CRATER_SMOKE      186, 178, 166
/* A road just laid: the dark of its new surface, which fades as it
 * settles. */
#define SCENE3D_PAL_FX_ROAD_FRESH        28, 28, 32
/* Ground left damp by a wake lapping at a bank or by tracks just out of
 * the water: it dries in a few seconds. */
#define SCENE3D_PAL_FX_DAMP              34, 40, 34

/* The small things on the plain look's ground, and the plain look's
 * buildings' and ground's bits (scene3d_ground.c). Each goes with the
 * plain look's colour of the ground or the walls it is on, which a skin's
 * [Scene3d] section sets. */
/* a tuft's foot, with Grass */
#define SCENE3D_PAL_PLAIN_TUFT_LOW       56, 106, 44
#define SCENE3D_PAL_PLAIN_TUFT_TIP       156, 196, 92 /* its tips */
/* a reed's foot, with Swamp */
#define SCENE3D_PAL_PLAIN_REED_LOW       84, 100, 50
#define SCENE3D_PAL_PLAIN_REED_TIP       150, 150, 84 /* its tips */
#define SCENE3D_PAL_PLAIN_STONE          138, 134, 126 /* a stone, with Rock */
#define SCENE3D_PAL_PLAIN_PETAL_WHITE    244, 240, 226 /* a flower */
#define SCENE3D_PAL_PLAIN_PETAL_YELLOW   240, 214, 96
#define SCENE3D_PAL_PLAIN_PETAL_MAUVE    176, 150, 214
#define SCENE3D_PAL_PLAIN_VENT           150, 148, 142 /* a vent on a roof */
#define SCENE3D_PAL_PLAIN_SKYLIGHT       104, 116, 124 /* a skylight */
#define SCENE3D_PAL_PLAIN_PANEL          160, 128, 96 /* a panel */
#define SCENE3D_PAL_PLAIN_FLOOR          52, 104, 50 /* a forest's floor */
#define SCENE3D_PAL_PLAIN_BLOCK_BRICK    150, 104, 80 /* rubble, with Wall */
#define SCENE3D_PAL_PLAIN_BLOCK_STONE    156, 150, 142
#define SCENE3D_PAL_PLAIN_BLOCK_DARK     118, 100, 88
/* the pale lip of a cliff */
#define SCENE3D_PAL_CLIFF_LIP            232, 226, 196
/* white water round a shore's rock */
#define SCENE3D_PAL_ROCK_FOAM            255, 255, 255
#define SCENE3D_PAL_SHORE_ROCK           162, 157, 146 /* rocks along a shore */
#define SCENE3D_PAL_SHORE_ROCK_COOL      125, 122, 114 /* their cooler side */

/* The ring of sea the game mines round the map's edge, as a map preview
 * marks it (SCENE3D_VIEW_SQUARE_MINED): the sea there darkened towards
 * MineRing, a mine's yellow cross on each block of three squares by three
 * close up, and the yellow along the ring's inner edge. The cross is the
 * plain mine's (scene3dModelMine). Built in for both looks and named in no skin: like
 * the mines themselves, it is not scenery. */
#define SCENE3D_PAL_MINE_RING           16, 20, 28
#define SCENE3D_PAL_MINE_CROSS          255, 226, 40
#define SCENE3D_PAL_MINE_CROSS_EDGE     34, 28, 8

/* A tank's flag on its aerial (SCENE3D_AERIAL_FLAG in scene3d_models.h): its
 * cloth, white, which the player's picture multiplies, and the cloth a bot's
 * chip is laid on where the chip does not cover it
 * (scene3dTankPictureCompose). Built in for both looks and named in no skin:
 * the picture is the player's, not scenery. */
#define SCENE3D_PAL_TANK_FLAG_CLOTH     255, 255, 255
#define SCENE3D_PAL_TANK_FLAG_BACKING   226, 222, 208

/* The plain look's colours of the ground, the water and the buildings,
 * built in (kBuiltIn in scene3d_ground.c), which a skin's [Scene3d] section
 * replaces one by one. The miniature look's drawer measures what a skin
 * changes against them. */
#define SCENE3D_PAL_BASE_GRASS          104, 152, 70
#define SCENE3D_PAL_BASE_SWAMP          92, 126, 92
#define SCENE3D_PAL_BASE_RUBBLE         132, 118, 100
#define SCENE3D_PAL_BASE_CRATER         124, 104, 76
#define SCENE3D_PAL_BASE_CRATER_FLOOR   70, 56, 44
#define SCENE3D_PAL_BASE_CRATER_RIM     172, 148, 108
#define SCENE3D_PAL_BASE_ROAD           86, 90, 98
#define SCENE3D_PAL_BASE_ROAD_LINES     214, 208, 182
#define SCENE3D_PAL_BASE_PAVING         116, 112, 106
#define SCENE3D_PAL_BASE_KERB           186, 182, 170
#define SCENE3D_PAL_BASE_BASE_PAD       170, 166, 150
#define SCENE3D_PAL_BASE_FOREST_FLOOR   62, 104, 52
#define SCENE3D_PAL_BASE_FOREST_SHADE   26, 58, 36
#define SCENE3D_PAL_BASE_ROCK           168, 152, 132
#define SCENE3D_PAL_BASE_ROCK_FOOT      62, 56, 52
#define SCENE3D_PAL_BASE_EARTH          116, 94, 68
#define SCENE3D_PAL_BASE_RIVER          58, 132, 186
#define SCENE3D_PAL_BASE_DEEP_SEA       20, 58, 124
#define SCENE3D_PAL_BASE_SHORE          184, 170, 122
#define SCENE3D_PAL_BASE_RIVER_BED      104, 118, 96
#define SCENE3D_PAL_BASE_SEA_BED        34, 54, 84
#define SCENE3D_PAL_BASE_WALL           172, 112, 82
#define SCENE3D_PAL_BASE_WALL_FOOT      112, 78, 62
#define SCENE3D_PAL_BASE_WALL_TOP       204, 192, 170
#define SCENE3D_PAL_BASE_ROOF           192, 156, 116
#define SCENE3D_PAL_BASE_HALF_WALL      146, 100, 76
#define SCENE3D_PAL_BASE_HALF_WALL_TOP  168, 146, 124
#define SCENE3D_PAL_BASE_BRIDGE_EDGE    168, 164, 154
#define SCENE3D_PAL_BASE_BRIDGE_RAIL    206, 200, 186
#define SCENE3D_PAL_BASE_BRIDGE_PIER    112, 108, 102
#define SCENE3D_PAL_BASE_UNSEEN         44, 50, 58

#endif /* SCENE3D_PALETTE_H */
