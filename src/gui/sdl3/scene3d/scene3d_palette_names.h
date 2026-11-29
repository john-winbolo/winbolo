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
#define SCENE3D_PAL_COLOURS 61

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
  X(DUST_COLOUR, "DustColour", SCENE3D_DUST_COLOUR)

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
#define SCENE3D_PAL_NUMBERS 26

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
  X(LIGHT_FILL, "LightFill", 3, SCENE3D_LIGHT_FILL)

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
