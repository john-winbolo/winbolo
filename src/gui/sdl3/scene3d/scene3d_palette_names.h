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
 *Name:          Scene3D Palette Names
 *Filename:      scene3d_palette_names.h
 *Purpose:
 *  Every entry of scene3d_palette.h by number and by the
 *  name a skin gives it in its skin.ini's [Scene3dPalette]
 *  section, where it may replace any of them: a colour as
 *  #rrggbb, a number as a number, LightKey and LightFill as
 *  three numbers. The numbers say where each entry is in
 *  the palette the 3D view hands its drawer
 *  (Scene3dPalette in scene3d_look.h), which the shaders
 *  read by them: PAL(SCENE3D_PALI_GRASS) and the rest.
 *
 *  Read both by C and by the HLSL shaders, so it holds
 *  nothing but #defines. A new entry of scene3d_palette.h
 *  goes in here too, at the end of its list, and in that
 *  list's count.
 *********************************************************/

#ifndef SCENE3D_PALETTE_NAMES_H
#define SCENE3D_PALETTE_NAMES_H

/* ---- the colours, in the order scene3d_palette.h has them ---- */

#define SCENE3D_PALI_GRASS              0
#define SCENE3D_PALI_GRASS_LIGHT        1
#define SCENE3D_PALI_GRASS_SHADE        2
#define SCENE3D_PALI_GRASS_DRY          3
#define SCENE3D_PALI_SOIL               4
#define SCENE3D_PALI_SOIL_DARK          5
#define SCENE3D_PALI_LITTER             6
#define SCENE3D_PALI_DUST               7
#define SCENE3D_PALI_SAND               8
#define SCENE3D_PALI_REED               9
#define SCENE3D_PALI_SWAMP_MUD          10
#define SCENE3D_PALI_SWAMP_WATER        11
#define SCENE3D_PALI_BURNT              12
#define SCENE3D_PALI_CHAR               13
#define SCENE3D_PALI_MOSS               14
#define SCENE3D_PALI_ASH                15
#define SCENE3D_PALI_STONE              16
#define SCENE3D_PALI_STONE_LIGHT        17
#define SCENE3D_PALI_CONCRETE           18
#define SCENE3D_PALI_RUBBLE             19
#define SCENE3D_PALI_ASPHALT            20
#define SCENE3D_PALI_OIL                21
#define SCENE3D_PALI_PAVING             22
#define SCENE3D_PALI_PAVING_WARM        23
#define SCENE3D_PALI_PAVING_COOL        24
#define SCENE3D_PALI_LINE_PAINT         25
#define SCENE3D_PALI_BRICK              26
#define SCENE3D_PALI_BRICK_DARK         27
#define SCENE3D_PALI_BRICK_BUFF         28
#define SCENE3D_PALI_BRICK_BURNT        29
#define SCENE3D_PALI_RENDER             30
#define SCENE3D_PALI_ROOF_TERRACOTTA    31
#define SCENE3D_PALI_ROOF_SLATE         32
#define SCENE3D_PALI_ROOF_FELT          33
#define SCENE3D_PALI_GLASS              34
#define SCENE3D_PALI_GLASS_GREY         35
#define SCENE3D_PALI_GLASS_DARK         36
#define SCENE3D_PALI_DOOR_RED           37
#define SCENE3D_PALI_DOOR_GREEN         38
#define SCENE3D_PALI_DOOR_BLUE          39
#define SCENE3D_PALI_WOOD               40
#define SCENE3D_PALI_WOOD_PALE          41
#define SCENE3D_PALI_BARK_PALE          42
#define SCENE3D_PALI_STEEL              43
#define SCENE3D_PALI_RUST               44
#define SCENE3D_PALI_LEAF               45
#define SCENE3D_PALI_LEAF_DARK          46
#define SCENE3D_PALI_LEAF_LIGHT         47
#define SCENE3D_PALI_LEAF_AUTUMN        48
#define SCENE3D_PALI_LEAF_RUST          49
#define SCENE3D_PALI_FLOWER_PALE        50
#define SCENE3D_PALI_FLOWER_YELLOW      51
#define SCENE3D_PALI_FLOWER_RED         52
#define SCENE3D_PALI_RIVER              53
#define SCENE3D_PALI_RIVER_SHALLOW      54
#define SCENE3D_PALI_SEA                55
#define SCENE3D_PALI_SEA_SHALLOW        56
#define SCENE3D_PALI_SEA_FAR            57
#define SCENE3D_PALI_FOAM               58
#define SCENE3D_PALI_TANK_OLIVE         59
#define SCENE3D_PALI_DUST_COLOUR        60
#define SCENE3D_PALI_FX_DUST              61
#define SCENE3D_PALI_FX_MUD               62
#define SCENE3D_PALI_FX_GRIT              63
#define SCENE3D_PALI_FX_WAKE              64
#define SCENE3D_PALI_FX_SMOKE_HANG        65
#define SCENE3D_PALI_FX_SMOKE_PILL        66
#define SCENE3D_PALI_FX_SMOKE_PILL_DEAD   67
#define SCENE3D_PALI_FX_SMOKE_HURT_PALE   68
#define SCENE3D_PALI_FX_SMOKE_HURT_GREY   69
#define SCENE3D_PALI_FX_SMOKE_HURT_BLACK  70
#define SCENE3D_PALI_FX_BITS_BRICK        71
#define SCENE3D_PALI_FX_BITS_TIMBER       72
#define SCENE3D_PALI_FX_BITS_CHIPS        73
#define SCENE3D_PALI_FX_BITS_EARTH        74
#define SCENE3D_PALI_FX_BITS_CONCRETE     75
#define SCENE3D_PALI_FX_BITS_METAL        76
#define SCENE3D_PALI_FX_BLAST_SMOKE       77
#define SCENE3D_PALI_FX_BLAST_SOOT        78
#define SCENE3D_PALI_FX_GUN_SMOKE         79
#define SCENE3D_PALI_FX_BURN_SMOKE        80
#define SCENE3D_PALI_FX_CHAR              81
#define SCENE3D_PALI_FX_EXHAUST           82
#define SCENE3D_PALI_FX_DUST_ROAD         83
#define SCENE3D_PALI_FX_DUST_EARTH        84
#define SCENE3D_PALI_FX_DUST_FLOOR        85
#define SCENE3D_PALI_FX_LEAF_GREEN        86
#define SCENE3D_PALI_FX_LEAF_AUTUMN       87
#define SCENE3D_PALI_FX_WAKE_FOAM         88
#define SCENE3D_PALI_TRACK_GRASS          89
#define SCENE3D_PALI_TRACK_SWAMP          90
#define SCENE3D_PALI_TRACK_RUBBLE         91
#define SCENE3D_PALI_TREAD                92
#define SCENE3D_PALI_TREAD_FLOOR          93
#define SCENE3D_PALI_TREAD_GRIT           94
#define SCENE3D_PALI_TREAD_WET            95
#define SCENE3D_PALI_SCORCH               96
#define SCENE3D_PALI_SCORCH_RICH          97
#define SCENE3D_PALI_FX_FLASH             98
#define SCENE3D_PALI_FX_FIRE              99
#define SCENE3D_PALI_FX_EMBER             100
#define SCENE3D_PALI_FX_SMOKE             101
#define SCENE3D_PALI_FX_SOOT              102
#define SCENE3D_PALI_FX_DEBRIS            103
#define SCENE3D_PALI_FX_RING              104
#define SCENE3D_PALI_FX_MUZZLE_HOT        105
#define SCENE3D_PALI_FX_MUZZLE_WARM       106
#define SCENE3D_PALI_FX_SPRAY             107
#define SCENE3D_PALI_FX_SPLASH_FOAM       108
#define SCENE3D_PALI_FX_FLAME_CORE        109
#define SCENE3D_PALI_FX_FLAME             110
#define SCENE3D_PALI_FX_FLAME_TIP         111
#define SCENE3D_PALI_FX_RIPPLE            112
#define SCENE3D_PALI_FX_RIPPLE_TROUGH     113
#define SCENE3D_PALI_FX_SPARK_HOT         114
#define SCENE3D_PALI_FX_SPARK_WARM        115
#define SCENE3D_PALI_FX_HEAT_0            116
#define SCENE3D_PALI_FX_HEAT_1            117
#define SCENE3D_PALI_FX_HEAT_2            118
#define SCENE3D_PALI_FX_HEAT_3            119
#define SCENE3D_PALI_FX_HEAT_4            120
#define SCENE3D_PALI_FX_HEAT_5            121
#define SCENE3D_PALI_FX_BLAST_DUST        122
#define SCENE3D_PALI_FX_BLAST_DUST_OLD    123
#define SCENE3D_PALI_FX_BLAST_SMOKE_NEW   124
#define SCENE3D_PALI_FX_BLAST_SMOKE_OLD   125
#define SCENE3D_PALI_FX_BLAST_SOOT_DARK   126
#define SCENE3D_PALI_FX_BLAST_HALO        127
#define SCENE3D_PALI_FX_BLAST_RING_HOT    128
#define SCENE3D_PALI_FX_BLAST_RING_DUST   129
#define SCENE3D_PALI_FX_FLASH_CORE        130
#define SCENE3D_PALI_FX_FLASH_SHEATH      131
#define SCENE3D_PALI_FX_FLASH_BURST       132
#define SCENE3D_PALI_FX_FLASH_JET         133
#define SCENE3D_PALI_FX_FLASH_WHITE       134
#define SCENE3D_PALI_FX_FLASH_GLOW        135
#define SCENE3D_PALI_FX_FLASH_KICKED      136
#define SCENE3D_PALI_FX_SPLASH_SPRAY      137
#define SCENE3D_PALI_FX_SPLASH_MIST       138
#define SCENE3D_PALI_FX_FIRE_OUTER        139
#define SCENE3D_PALI_FX_FIRE_MIDDLE       140
#define SCENE3D_PALI_FX_FIRE_CORE         141
#define SCENE3D_PALI_FX_FIRE_HALO         142
#define SCENE3D_PALI_FX_BILLOW_PALE       143
#define SCENE3D_PALI_FX_STREAMER          144
#define SCENE3D_PALI_PLAIN_TUFT_LOW       145
#define SCENE3D_PALI_PLAIN_TUFT_TIP       146
#define SCENE3D_PALI_PLAIN_REED_LOW       147
#define SCENE3D_PALI_PLAIN_REED_TIP       148
#define SCENE3D_PALI_PLAIN_STONE          149
#define SCENE3D_PALI_PLAIN_PETAL_WHITE    150
#define SCENE3D_PALI_PLAIN_PETAL_YELLOW   151
#define SCENE3D_PALI_PLAIN_PETAL_MAUVE    152
#define SCENE3D_PALI_PLAIN_VENT           153
#define SCENE3D_PALI_PLAIN_SKYLIGHT       154
#define SCENE3D_PALI_PLAIN_PANEL          155
#define SCENE3D_PALI_PLAIN_FLOOR          156
#define SCENE3D_PALI_PLAIN_BLOCK_BRICK    157
#define SCENE3D_PALI_PLAIN_BLOCK_STONE    158
#define SCENE3D_PALI_PLAIN_BLOCK_DARK     159
#define SCENE3D_PALI_CLIFF_LIP            160
#define SCENE3D_PALI_ROCK_FOAM            161
#define SCENE3D_PALI_SHORE_ROCK           162
#define SCENE3D_PALI_SHORE_ROCK_COOL      163
#define SCENE3D_PALI_FX_SMOKE_CHIMNEY     164
#define SCENE3D_PALI_FX_PILL_GUN_SMOKE    165
#define SCENE3D_PALI_FX_CHUTE_CLOTH       166
#define SCENE3D_PALI_FX_CHUTE_STRIPE      167
#define SCENE3D_PALI_FX_GULL              168
#define SCENE3D_PALI_FX_GULL_WING         169
#define SCENE3D_PALI_FX_DUCK              170
#define SCENE3D_PALI_FX_DUCK_HEAD         171
#define SCENE3D_PALI_FX_BUBBLE            172
#define SCENE3D_PALI_FX_CRATER_SMOKE      173
#define SCENE3D_PALI_FX_ROAD_FRESH        174
#define SCENE3D_PALI_FX_DAMP              175
#define SCENE3D_PAL_COLOURS 176
/* The colours the shaders read, the first of them; the rest are the
 * builders' alone. */
#define SCENE3D_PAL_SHADER_COLOURS 61

/* Each colour with its name in a skin file and its built-in value. */
#define SCENE3D_PALETTE_COLOUR_LIST(X) \
  X(GRASS, "Grass", SCENE3D_PAL_GRASS) \
  X(GRASS_LIGHT, "GrassLight", SCENE3D_PAL_GRASS_LIGHT) \
  X(GRASS_SHADE, "GrassShade", SCENE3D_PAL_GRASS_SHADE) \
  X(GRASS_DRY, "GrassDry", SCENE3D_PAL_GRASS_DRY) \
  X(SOIL, "Soil", SCENE3D_PAL_SOIL) \
  X(SOIL_DARK, "SoilDark", SCENE3D_PAL_SOIL_DARK) \
  X(LITTER, "Litter", SCENE3D_PAL_LITTER) \
  X(DUST, "Dust", SCENE3D_PAL_DUST) \
  X(SAND, "Sand", SCENE3D_PAL_SAND) \
  X(REED, "Reed", SCENE3D_PAL_REED) \
  X(SWAMP_MUD, "SwampMud", SCENE3D_PAL_SWAMP_MUD) \
  X(SWAMP_WATER, "SwampWater", SCENE3D_PAL_SWAMP_WATER) \
  X(BURNT, "Burnt", SCENE3D_PAL_BURNT) \
  X(CHAR, "Char", SCENE3D_PAL_CHAR) \
  X(MOSS, "Moss", SCENE3D_PAL_MOSS) \
  X(ASH, "Ash", SCENE3D_PAL_ASH) \
  X(STONE, "Stone", SCENE3D_PAL_STONE) \
  X(STONE_LIGHT, "StoneLight", SCENE3D_PAL_STONE_LIGHT) \
  X(CONCRETE, "Concrete", SCENE3D_PAL_CONCRETE) \
  X(RUBBLE, "Rubble", SCENE3D_PAL_RUBBLE) \
  X(ASPHALT, "Asphalt", SCENE3D_PAL_ASPHALT) \
  X(OIL, "Oil", SCENE3D_PAL_OIL) \
  X(PAVING, "Paving", SCENE3D_PAL_PAVING) \
  X(PAVING_WARM, "PavingWarm", SCENE3D_PAL_PAVING_WARM) \
  X(PAVING_COOL, "PavingCool", SCENE3D_PAL_PAVING_COOL) \
  X(LINE_PAINT, "LinePaint", SCENE3D_PAL_LINE_PAINT) \
  X(BRICK, "Brick", SCENE3D_PAL_BRICK) \
  X(BRICK_DARK, "BrickDark", SCENE3D_PAL_BRICK_DARK) \
  X(BRICK_BUFF, "BrickBuff", SCENE3D_PAL_BRICK_BUFF) \
  X(BRICK_BURNT, "BrickBurnt", SCENE3D_PAL_BRICK_BURNT) \
  X(RENDER, "Render", SCENE3D_PAL_RENDER) \
  X(ROOF_TERRACOTTA, "RoofTerracotta", SCENE3D_PAL_ROOF_TERRACOTTA) \
  X(ROOF_SLATE, "RoofSlate", SCENE3D_PAL_ROOF_SLATE) \
  X(ROOF_FELT, "RoofFelt", SCENE3D_PAL_ROOF_FELT) \
  X(GLASS, "Glass", SCENE3D_PAL_GLASS) \
  X(GLASS_GREY, "GlassGrey", SCENE3D_PAL_GLASS_GREY) \
  X(GLASS_DARK, "GlassDark", SCENE3D_PAL_GLASS_DARK) \
  X(DOOR_RED, "DoorRed", SCENE3D_PAL_DOOR_RED) \
  X(DOOR_GREEN, "DoorGreen", SCENE3D_PAL_DOOR_GREEN) \
  X(DOOR_BLUE, "DoorBlue", SCENE3D_PAL_DOOR_BLUE) \
  X(WOOD, "Wood", SCENE3D_PAL_WOOD) \
  X(WOOD_PALE, "WoodPale", SCENE3D_PAL_WOOD_PALE) \
  X(BARK_PALE, "BarkPale", SCENE3D_PAL_BARK_PALE) \
  X(STEEL, "Steel", SCENE3D_PAL_STEEL) \
  X(RUST, "Rust", SCENE3D_PAL_RUST) \
  X(LEAF, "Leaf", SCENE3D_PAL_LEAF) \
  X(LEAF_DARK, "LeafDark", SCENE3D_PAL_LEAF_DARK) \
  X(LEAF_LIGHT, "LeafLight", SCENE3D_PAL_LEAF_LIGHT) \
  X(LEAF_AUTUMN, "LeafAutumn", SCENE3D_PAL_LEAF_AUTUMN) \
  X(LEAF_RUST, "LeafRust", SCENE3D_PAL_LEAF_RUST) \
  X(FLOWER_PALE, "FlowerPale", SCENE3D_PAL_FLOWER_PALE) \
  X(FLOWER_YELLOW, "FlowerYellow", SCENE3D_PAL_FLOWER_YELLOW) \
  X(FLOWER_RED, "FlowerRed", SCENE3D_PAL_FLOWER_RED) \
  X(RIVER, "River", SCENE3D_PAL_RIVER) \
  X(RIVER_SHALLOW, "RiverShallow", SCENE3D_PAL_RIVER_SHALLOW) \
  X(SEA, "Sea", SCENE3D_PAL_SEA) \
  X(SEA_SHALLOW, "SeaShallow", SCENE3D_PAL_SEA_SHALLOW) \
  X(SEA_FAR, "SeaFar", SCENE3D_PAL_SEA_FAR) \
  X(FOAM, "Foam", SCENE3D_PAL_FOAM) \
  X(TANK_OLIVE, "TankOlive", SCENE3D_PAL_TANK_OLIVE) \
  X(DUST_COLOUR, "DustColour", SCENE3D_DUST_COLOUR) \
  X(FX_DUST, "FxDust", SCENE3D_PAL_FX_DUST) \
  X(FX_MUD, "FxMud", SCENE3D_PAL_FX_MUD) \
  X(FX_GRIT, "FxGrit", SCENE3D_PAL_FX_GRIT) \
  X(FX_WAKE, "FxWake", SCENE3D_PAL_FX_WAKE) \
  X(FX_SMOKE_HANG, "FxSmokeHang", SCENE3D_PAL_FX_SMOKE_HANG) \
  X(FX_SMOKE_PILL, "FxSmokePill", SCENE3D_PAL_FX_SMOKE_PILL) \
  X(FX_SMOKE_PILL_DEAD, "FxSmokePillDead", SCENE3D_PAL_FX_SMOKE_PILL_DEAD) \
  X(FX_SMOKE_HURT_PALE, "FxSmokeHurtPale", SCENE3D_PAL_FX_SMOKE_HURT_PALE) \
  X(FX_SMOKE_HURT_GREY, "FxSmokeHurtGrey", SCENE3D_PAL_FX_SMOKE_HURT_GREY) \
  X(FX_SMOKE_HURT_BLACK, "FxSmokeHurtBlack", SCENE3D_PAL_FX_SMOKE_HURT_BLACK) \
  X(FX_BITS_BRICK, "FxBitsBrick", SCENE3D_PAL_FX_BITS_BRICK) \
  X(FX_BITS_TIMBER, "FxBitsTimber", SCENE3D_PAL_FX_BITS_TIMBER) \
  X(FX_BITS_CHIPS, "FxBitsChips", SCENE3D_PAL_FX_BITS_CHIPS) \
  X(FX_BITS_EARTH, "FxBitsEarth", SCENE3D_PAL_FX_BITS_EARTH) \
  X(FX_BITS_CONCRETE, "FxBitsConcrete", SCENE3D_PAL_FX_BITS_CONCRETE) \
  X(FX_BITS_METAL, "FxBitsMetal", SCENE3D_PAL_FX_BITS_METAL) \
  X(FX_BLAST_SMOKE, "FxBlastSmoke", SCENE3D_PAL_FX_BLAST_SMOKE) \
  X(FX_BLAST_SOOT, "FxBlastSoot", SCENE3D_PAL_FX_BLAST_SOOT) \
  X(FX_GUN_SMOKE, "FxGunSmoke", SCENE3D_PAL_FX_GUN_SMOKE) \
  X(FX_BURN_SMOKE, "FxBurnSmoke", SCENE3D_PAL_FX_BURN_SMOKE) \
  X(FX_CHAR, "FxChar", SCENE3D_PAL_FX_CHAR) \
  X(FX_EXHAUST, "FxExhaust", SCENE3D_PAL_FX_EXHAUST) \
  X(FX_DUST_ROAD, "FxDustRoad", SCENE3D_PAL_FX_DUST_ROAD) \
  X(FX_DUST_EARTH, "FxDustEarth", SCENE3D_PAL_FX_DUST_EARTH) \
  X(FX_DUST_FLOOR, "FxDustFloor", SCENE3D_PAL_FX_DUST_FLOOR) \
  X(FX_LEAF_GREEN, "FxLeafGreen", SCENE3D_PAL_FX_LEAF_GREEN) \
  X(FX_LEAF_AUTUMN, "FxLeafAutumn", SCENE3D_PAL_FX_LEAF_AUTUMN) \
  X(FX_WAKE_FOAM, "FxWakeFoam", SCENE3D_PAL_FX_WAKE_FOAM) \
  X(TRACK_GRASS, "TrackGrass", SCENE3D_PAL_TRACK_GRASS) \
  X(TRACK_SWAMP, "TrackSwamp", SCENE3D_PAL_TRACK_SWAMP) \
  X(TRACK_RUBBLE, "TrackRubble", SCENE3D_PAL_TRACK_RUBBLE) \
  X(TREAD, "Tread", SCENE3D_PAL_TREAD) \
  X(TREAD_FLOOR, "TreadFloor", SCENE3D_PAL_TREAD_FLOOR) \
  X(TREAD_GRIT, "TreadGrit", SCENE3D_PAL_TREAD_GRIT) \
  X(TREAD_WET, "TreadWet", SCENE3D_PAL_TREAD_WET) \
  X(SCORCH, "Scorch", SCENE3D_PAL_SCORCH) \
  X(SCORCH_RICH, "ScorchRich", SCENE3D_PAL_SCORCH_RICH) \
  X(FX_FLASH, "FxFlash", SCENE3D_PAL_FX_FLASH) \
  X(FX_FIRE, "FxFire", SCENE3D_PAL_FX_FIRE) \
  X(FX_EMBER, "FxEmber", SCENE3D_PAL_FX_EMBER) \
  X(FX_SMOKE, "FxSmoke", SCENE3D_PAL_FX_SMOKE) \
  X(FX_SOOT, "FxSoot", SCENE3D_PAL_FX_SOOT) \
  X(FX_DEBRIS, "FxDebris", SCENE3D_PAL_FX_DEBRIS) \
  X(FX_RING, "FxRing", SCENE3D_PAL_FX_RING) \
  X(FX_MUZZLE_HOT, "FxMuzzleHot", SCENE3D_PAL_FX_MUZZLE_HOT) \
  X(FX_MUZZLE_WARM, "FxMuzzleWarm", SCENE3D_PAL_FX_MUZZLE_WARM) \
  X(FX_SPRAY, "FxSpray", SCENE3D_PAL_FX_SPRAY) \
  X(FX_SPLASH_FOAM, "FxSplashFoam", SCENE3D_PAL_FX_SPLASH_FOAM) \
  X(FX_FLAME_CORE, "FxFlameCore", SCENE3D_PAL_FX_FLAME_CORE) \
  X(FX_FLAME, "FxFlame", SCENE3D_PAL_FX_FLAME) \
  X(FX_FLAME_TIP, "FxFlameTip", SCENE3D_PAL_FX_FLAME_TIP) \
  X(FX_RIPPLE, "FxRipple", SCENE3D_PAL_FX_RIPPLE) \
  X(FX_RIPPLE_TROUGH, "FxRippleTrough", SCENE3D_PAL_FX_RIPPLE_TROUGH) \
  X(FX_SPARK_HOT, "FxSparkHot", SCENE3D_PAL_FX_SPARK_HOT) \
  X(FX_SPARK_WARM, "FxSparkWarm", SCENE3D_PAL_FX_SPARK_WARM) \
  X(FX_HEAT_0, "FxHeat0", SCENE3D_PAL_FX_HEAT_0) \
  X(FX_HEAT_1, "FxHeat1", SCENE3D_PAL_FX_HEAT_1) \
  X(FX_HEAT_2, "FxHeat2", SCENE3D_PAL_FX_HEAT_2) \
  X(FX_HEAT_3, "FxHeat3", SCENE3D_PAL_FX_HEAT_3) \
  X(FX_HEAT_4, "FxHeat4", SCENE3D_PAL_FX_HEAT_4) \
  X(FX_HEAT_5, "FxHeat5", SCENE3D_PAL_FX_HEAT_5) \
  X(FX_BLAST_DUST, "FxBlastDust", SCENE3D_PAL_FX_BLAST_DUST) \
  X(FX_BLAST_DUST_OLD, "FxBlastDustOld", SCENE3D_PAL_FX_BLAST_DUST_OLD) \
  X(FX_BLAST_SMOKE_NEW, "FxBlastSmokeNew", SCENE3D_PAL_FX_BLAST_SMOKE_NEW) \
  X(FX_BLAST_SMOKE_OLD, "FxBlastSmokeOld", SCENE3D_PAL_FX_BLAST_SMOKE_OLD) \
  X(FX_BLAST_SOOT_DARK, "FxBlastSootDark", SCENE3D_PAL_FX_BLAST_SOOT_DARK) \
  X(FX_BLAST_HALO, "FxBlastHalo", SCENE3D_PAL_FX_BLAST_HALO) \
  X(FX_BLAST_RING_HOT, "FxBlastRingHot", SCENE3D_PAL_FX_BLAST_RING_HOT) \
  X(FX_BLAST_RING_DUST, "FxBlastRingDust", SCENE3D_PAL_FX_BLAST_RING_DUST) \
  X(FX_FLASH_CORE, "FxFlashCore", SCENE3D_PAL_FX_FLASH_CORE) \
  X(FX_FLASH_SHEATH, "FxFlashSheath", SCENE3D_PAL_FX_FLASH_SHEATH) \
  X(FX_FLASH_BURST, "FxFlashBurst", SCENE3D_PAL_FX_FLASH_BURST) \
  X(FX_FLASH_JET, "FxFlashJet", SCENE3D_PAL_FX_FLASH_JET) \
  X(FX_FLASH_WHITE, "FxFlashWhite", SCENE3D_PAL_FX_FLASH_WHITE) \
  X(FX_FLASH_GLOW, "FxFlashGlow", SCENE3D_PAL_FX_FLASH_GLOW) \
  X(FX_FLASH_KICKED, "FxFlashKicked", SCENE3D_PAL_FX_FLASH_KICKED) \
  X(FX_SPLASH_SPRAY, "FxSplashSpray", SCENE3D_PAL_FX_SPLASH_SPRAY) \
  X(FX_SPLASH_MIST, "FxSplashMist", SCENE3D_PAL_FX_SPLASH_MIST) \
  X(FX_FIRE_OUTER, "FxFireOuter", SCENE3D_PAL_FX_FIRE_OUTER) \
  X(FX_FIRE_MIDDLE, "FxFireMiddle", SCENE3D_PAL_FX_FIRE_MIDDLE) \
  X(FX_FIRE_CORE, "FxFireCore", SCENE3D_PAL_FX_FIRE_CORE) \
  X(FX_FIRE_HALO, "FxFireHalo", SCENE3D_PAL_FX_FIRE_HALO) \
  X(FX_BILLOW_PALE, "FxBillowPale", SCENE3D_PAL_FX_BILLOW_PALE) \
  X(FX_STREAMER, "FxStreamer", SCENE3D_PAL_FX_STREAMER) \
  X(PLAIN_TUFT_LOW, "PlainTuftLow", SCENE3D_PAL_PLAIN_TUFT_LOW) \
  X(PLAIN_TUFT_TIP, "PlainTuftTip", SCENE3D_PAL_PLAIN_TUFT_TIP) \
  X(PLAIN_REED_LOW, "PlainReedLow", SCENE3D_PAL_PLAIN_REED_LOW) \
  X(PLAIN_REED_TIP, "PlainReedTip", SCENE3D_PAL_PLAIN_REED_TIP) \
  X(PLAIN_STONE, "PlainStone", SCENE3D_PAL_PLAIN_STONE) \
  X(PLAIN_PETAL_WHITE, "PlainPetalWhite", SCENE3D_PAL_PLAIN_PETAL_WHITE) \
  X(PLAIN_PETAL_YELLOW, "PlainPetalYellow", SCENE3D_PAL_PLAIN_PETAL_YELLOW) \
  X(PLAIN_PETAL_MAUVE, "PlainPetalMauve", SCENE3D_PAL_PLAIN_PETAL_MAUVE) \
  X(PLAIN_VENT, "PlainVent", SCENE3D_PAL_PLAIN_VENT) \
  X(PLAIN_SKYLIGHT, "PlainSkylight", SCENE3D_PAL_PLAIN_SKYLIGHT) \
  X(PLAIN_PANEL, "PlainPanel", SCENE3D_PAL_PLAIN_PANEL) \
  X(PLAIN_FLOOR, "PlainFloor", SCENE3D_PAL_PLAIN_FLOOR) \
  X(PLAIN_BLOCK_BRICK, "PlainBlockBrick", SCENE3D_PAL_PLAIN_BLOCK_BRICK) \
  X(PLAIN_BLOCK_STONE, "PlainBlockStone", SCENE3D_PAL_PLAIN_BLOCK_STONE) \
  X(PLAIN_BLOCK_DARK, "PlainBlockDark", SCENE3D_PAL_PLAIN_BLOCK_DARK) \
  X(CLIFF_LIP, "CliffLip", SCENE3D_PAL_CLIFF_LIP) \
  X(ROCK_FOAM, "RockFoam", SCENE3D_PAL_ROCK_FOAM) \
  X(SHORE_ROCK, "ShoreRock", SCENE3D_PAL_SHORE_ROCK) \
  X(SHORE_ROCK_COOL, "ShoreRockCool", SCENE3D_PAL_SHORE_ROCK_COOL) \
  X(FX_SMOKE_CHIMNEY, "FxSmokeChimney", SCENE3D_PAL_FX_SMOKE_CHIMNEY) \
  X(FX_PILL_GUN_SMOKE, "FxPillGunSmoke", SCENE3D_PAL_FX_PILL_GUN_SMOKE) \
  X(FX_CHUTE_CLOTH, "FxChuteCloth", SCENE3D_PAL_FX_CHUTE_CLOTH) \
  X(FX_CHUTE_STRIPE, "FxChuteStripe", SCENE3D_PAL_FX_CHUTE_STRIPE) \
  X(FX_GULL, "FxGull", SCENE3D_PAL_FX_GULL) \
  X(FX_GULL_WING, "FxGullWing", SCENE3D_PAL_FX_GULL_WING) \
  X(FX_DUCK, "FxDuck", SCENE3D_PAL_FX_DUCK) \
  X(FX_DUCK_HEAD, "FxDuckHead", SCENE3D_PAL_FX_DUCK_HEAD) \
  X(FX_BUBBLE, "FxBubble", SCENE3D_PAL_FX_BUBBLE) \
  X(FX_CRATER_SMOKE, "FxCraterSmoke", SCENE3D_PAL_FX_CRATER_SMOKE) \
  X(FX_ROAD_FRESH, "FxRoadFresh", SCENE3D_PAL_FX_ROAD_FRESH) \
  X(FX_DAMP, "FxDamp", SCENE3D_PAL_FX_DAMP)

/* ---- the numbers: each its place among the palette's numbers, a
 * three-number entry (LightKey, LightFill) taking three places ---- */
#define SCENE3D_PALN_CEILING            0
#define SCENE3D_PALN_VALUE_TOP          1
#define SCENE3D_PALN_VALUE_FLOOR        2
#define SCENE3D_PALN_GREEN_TOP          3
#define SCENE3D_PALN_GREEN_KEEP         4
#define SCENE3D_PALN_WATER_SKY          5
#define SCENE3D_PALN_WATER_SKY_COLOUR   6
#define SCENE3D_PALN_WATER_GLINT        7
#define SCENE3D_PALN_FINISH_ROUGH       8
#define SCENE3D_PALN_FINISH_METAL       9
#define SCENE3D_PALN_FINISH_SHINE       10
#define SCENE3D_PALN_FINISH_WET         11
#define SCENE3D_PALN_DUST_MODEL         12
#define SCENE3D_PALN_DUST_MODEL_HIGH    13
#define SCENE3D_PALN_DUST_WALL          14
#define SCENE3D_PALN_DUST_WALL_HIGH     15
#define SCENE3D_PALN_DUST_SPARE         16
#define SCENE3D_PALN_LIGHT_SHADOW       17
#define SCENE3D_PALN_SKY_COLOUR         18
#define SCENE3D_PALN_GRADE_COLOUR       19
#define SCENE3D_PALN_LIGHT_KEY          20
#define SCENE3D_PALN_LIGHT_FILL         23
#define SCENE3D_PALN_WATER_CAPS         26
#define SCENE3D_PAL_NUMBERS 27

/* Each number with its name in a skin file, how many numbers it is, and
 * its built-in value. */
#define SCENE3D_PALETTE_NUMBER_LIST(X) \
  X(CEILING, "Ceiling", 1, SCENE3D_PAL_CEILING) \
  X(VALUE_TOP, "ValueTop", 1, SCENE3D_PAL_VALUE_TOP) \
  X(VALUE_FLOOR, "ValueFloor", 1, SCENE3D_PAL_VALUE_FLOOR) \
  X(GREEN_TOP, "GreenTop", 1, SCENE3D_PAL_GREEN_TOP) \
  X(GREEN_KEEP, "GreenKeep", 1, SCENE3D_PAL_GREEN_KEEP) \
  X(WATER_SKY, "WaterSky", 1, SCENE3D_PAL_WATER_SKY) \
  X(WATER_SKY_COLOUR, "WaterSkyColour", 1, SCENE3D_PAL_WATER_SKY_COLOUR) \
  X(WATER_GLINT, "WaterGlint", 1, SCENE3D_PAL_WATER_GLINT) \
  X(FINISH_ROUGH, "FinishRough", 1, SCENE3D_FINISH_ROUGH) \
  X(FINISH_METAL, "FinishMetal", 1, SCENE3D_FINISH_METAL) \
  X(FINISH_SHINE, "FinishShine", 1, SCENE3D_FINISH_SHINE) \
  X(FINISH_WET, "FinishWet", 1, SCENE3D_FINISH_WET) \
  X(DUST_MODEL, "DustModel", 1, SCENE3D_DUST_MODEL) \
  X(DUST_MODEL_HIGH, "DustModelHigh", 1, SCENE3D_DUST_MODEL_HIGH) \
  X(DUST_WALL, "DustWall", 1, SCENE3D_DUST_WALL) \
  X(DUST_WALL_HIGH, "DustWallHigh", 1, SCENE3D_DUST_WALL_HIGH) \
  X(DUST_SPARE, "DustSpare", 1, SCENE3D_DUST_SPARE) \
  X(LIGHT_SHADOW, "LightShadow", 1, SCENE3D_LIGHT_SHADOW) \
  X(SKY_COLOUR, "SkyColour", 1, SCENE3D_PAL_SKY_COLOUR) \
  X(GRADE_COLOUR, "GradeColour", 1, SCENE3D_GRADE_COLOUR) \
  X(LIGHT_KEY, "LightKey", 3, SCENE3D_LIGHT_KEY) \
  X(LIGHT_FILL, "LightFill", 3, SCENE3D_LIGHT_FILL) \
  X(WATER_CAPS, "WaterCaps", 1, SCENE3D_PAL_WATER_CAPS)

/* ---- palette colours times fixed numbers ----
 * The shaders' palette colours scaled by a fixed number (PALS), each worked
 * out with the palette before a frame, in double precision as the shader
 * compiler worked it out when the palette was fixed numbers, so the
 * built-in palette draws exactly as it did then. A new product in a shader
 * goes in here, with its colour and its number. */
#define SCENE3D_PALS_GRASS_SHADE_06         0
#define SCENE3D_PALS_DUST_085               1
#define SCENE3D_PALS_STONE_075              2
#define SCENE3D_PALS_LITTER_080             3
#define SCENE3D_PALS_LEAF_AUTUMN_085        4
#define SCENE3D_PALS_MOSS_085               5
#define SCENE3D_PALS_LEAF_RUST_080          6
#define SCENE3D_PALS_LITTER_110             7
#define SCENE3D_PALS_SOIL_DARK_06           8
#define SCENE3D_PALS_GRASS_SHADE_115        9
#define SCENE3D_PALS_GRASS_DRY_080          10
#define SCENE3D_PALS_REED_08                11
#define SCENE3D_PALS_CONCRETE_08            12
#define SCENE3D_PALS_ASH_085                13
#define SCENE3D_PALS_CHAR_12                14
#define SCENE3D_PALS_SAND_092               15
#define SCENE3D_PALS_STONE_07               16
#define SCENE3D_PALS_DUST_092               17
#define SCENE3D_PALS_STONE_065              18
#define SCENE3D_PALS_SOIL_105               19
#define SCENE3D_PALS_DUST_062               20
#define SCENE3D_PALS_ASPHALT_078            21
#define SCENE3D_PALS_WOOD_08                22
#define SCENE3D_PALS_WOOD_PALE_08           23
#define SCENE3D_PALS_DUST_055               24
#define SCENE3D_PALS_STONE_055              25
#define SCENE3D_PALS_DUST_070               26
#define SCENE3D_PALS_DUST_045               27
#define SCENE3D_PALS_SOIL_11                28
#define SCENE3D_PAL_SCALED 29

/* Each product: its colour (SCENE3D_PALI_*) and its number. */
#define SCENE3D_PALETTE_SCALED_LIST(X) \
  X(GRASS_SHADE_06, GRASS_SHADE, 0.6) \
  X(DUST_085, DUST, 0.85) \
  X(STONE_075, STONE, 0.75) \
  X(LITTER_080, LITTER, 0.80) \
  X(LEAF_AUTUMN_085, LEAF_AUTUMN, 0.85) \
  X(MOSS_085, MOSS, 0.85) \
  X(LEAF_RUST_080, LEAF_RUST, 0.80) \
  X(LITTER_110, LITTER, 1.10) \
  X(SOIL_DARK_06, SOIL_DARK, 0.6) \
  X(GRASS_SHADE_115, GRASS_SHADE, 1.15) \
  X(GRASS_DRY_080, GRASS_DRY, 0.80) \
  X(REED_08, REED, 0.8) \
  X(CONCRETE_08, CONCRETE, 0.8) \
  X(ASH_085, ASH, 0.85) \
  X(CHAR_12, CHAR, 1.2) \
  X(SAND_092, SAND, 0.92) \
  X(STONE_07, STONE, 0.7) \
  X(DUST_092, DUST, 0.92) \
  X(STONE_065, STONE, 0.65) \
  X(SOIL_105, SOIL, 1.05) \
  X(DUST_062, DUST, 0.62) \
  X(ASPHALT_078, ASPHALT, 0.78) \
  X(WOOD_08, WOOD, 0.8) \
  X(WOOD_PALE_08, WOOD_PALE, 0.8) \
  X(DUST_055, DUST, 0.55) \
  X(STONE_055, STONE, 0.55) \
  X(DUST_070, DUST, 0.70) \
  X(DUST_045, DUST, 0.45) \
  X(SOIL_11, SOIL, 1.1)

#endif /* SCENE3D_PALETTE_NAMES_H */
