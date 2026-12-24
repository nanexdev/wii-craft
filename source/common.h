#pragma once

#include <gccore.h>
#include <math.h>
#include <ogc/conf.h>
#include <ogc/gx.h>
#include <ogc/gu.h>
#include <ogc/system.h>
#include <ogc/tpl.h>
#include <ogc/video.h>
#include <ogc/lwp_watchdog.h>
#include <wiiuse/wpad.h>
#include <malloc.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <fat.h>
#include <sys/stat.h>

#define CHUNK_SIZE 16

#define CHUNK_HEIGHT 128

#define TERRAIN_MAX_HEIGHT 96 /* terrain generation stops here, air above */

#define UNDERGROUND_TOP 72 /* cave, ore and blob ranges, unchanged from the 72-block world */

#define SEA_LEVEL 48
#define VANILLA_Y_OFFSET 15 /* vanilla heights are this much above the port's; the Nether has vanilla's own */

/* world_dimension. Kept in saves and in maps. */
#define DIM_OVERWORLD 0
#define DIM_NETHER 1
#define DIM_END 2
#define DIM_COUNT 3
#define NETHER_SEA 32 /* lava fills what is open below this */

#define HEIGHT_RING 3 /* heights kept past each chunk edge, enough for beach reach */

#define RING_SIDE (CHUNK_SIZE + 2 * HEIGHT_RING)

#define CHUNK_RADIUS 5 /* chunks in play: what ticks, spawns and flows does so inside this circle */

#define VIEW_RADIUS_MAX 7 /* chunks past CHUNK_RADIUS are the same chunks, made and drawn but left out of the simulation, see chunks.c */

/* Distant land, see farland.h: how many chunks away it can end, at most and in the End, whose fog the game never lets go further than that. */
#define FAR_VIEW_MAX 24
#define END_FAR_VIEW 12
#define FAR_VIEW_CHOICES 5

#define CHUNK_PLAY_COUNT 81 /* chunks inside a circle of CHUNK_RADIUS */

#define CHUNK_SLOT_COUNT 149 /* chunks inside a circle of VIEW_RADIUS_MAX */

#define CHUNK_GRID_SIDE (2 * VIEW_RADIUS_MAX + 1) /* square of chunk coordinates around the loaded centre */

#define PROJECTION_FOV 65.0f /* base vertical field of view in degrees */

#define FOV_SPRINT_BOOST 5.0f /* degrees added while sprinting */

#define FOV_SMOOTH_PER_TICK 0.2f /* share of the remaining FOV change closed each tick */

/* Walk bob constants from 1.7.10 setupViewBobbing. Walk speed is capped per tick. */
#define VIEW_BOB_WALK_CAP 0.1f /* blocks per tick */

#define VIEW_BOB_EASE 0.25f /* share of the remaining bob amount closed each tick */

#define VIEW_BOB_DISTANCE_PER_BLOCK 0.6f

#define VIEW_BOB_SWAY 0.5f

#define VIEW_BOB_ROLL_DEG 3.0f

#define VIEW_BOB_TILT_DEG 5.0f

#define VIEW_BOB_TILT_PHASE 0.2f

#define PROJECTION_NEAR 0.1f

#define PROJECTION_FAR 420.0f /* past the last of the distant land */

#define VIEW_CLEAR(radius) ((float)(((radius) - 1) * CHUNK_SIZE)) /* nearest unloaded block on a load circle of that radius */
#define FOG_END view_fog_end /* at least VIEW_CLEAR(CHUNK_RADIUS), see view_update */

#define NETHER_FOG_START 6.4f /* and the End's. EntityRenderer.setupFog: from a twentieth of the view of a hundred and twenty-eight blocks to half of it */
#define NETHER_FOG_END FOG_END
#define END_FOG_START 24.0f /* the game starts at a twentieth of the view and is done at half of it, 96 blocks at its usual 12 chunks. Ours ends sooner, so it starts later: at 40 blocks as much is left as there */
#define NETHER_FOG_COLOR ((GXColor){ 51, 8, 8, 255 })
#define END_FOG_COLOR ((GXColor){ 24, 19, 24, 255 }) /* WorldProviderEnd.getFogColor: 0xA080A0 at 0.15 */
#define FOG_START fog_start() /* see state.h */

#define SKY_COLOR ((GXColor){ 135, 190, 235, 255 })

#define SKY_ZENITH_COLOR ((GXColor){ 70, 125, 225, 255 })

#define SKY_DOME_RINGS 6

#define SKY_DOME_SEGMENTS 16

#define SKY_DOME_RADIUS 76.0f

#define CLOUD_HEIGHT 112.0f

#define CLOUD_TEXEL 8.0f /* blocks per cloud texel */

#define CLOUD_TILE (128.0f * CLOUD_TEXEL) /* blocks per texture repeat */

#define CLOUD_CELL 8.0f /* blocks per cloud quad. This and the two below are for the shortest view, and grow with it */

#define CLOUD_REACH 72.0f /* grid half-size */

#define CLOUD_STRETCH_MAX 3.0f

#define CLOUD_FADE_START 56.0f

#define CLOUD_DRIFT 0.015f /* blocks per frame, toward +x */

#define WATER_FOG_COLOR ((GXColor){ 36, 88, 176, 255 })

#define WATER_FOG_START FOG_START /* same range as terrain fog, so water and seabed fade together */

#define UNDERWATER_FOG_END 32.0f

#define LAVA_FOG_COLOR ((GXColor){ 153, 26, 0, 255 })

#define LAVA_FOG_END 2.0f

#define PLAYER_START_X 8.0f

#define PLAYER_START_Z 8.0f

#define GX_FIFO_SIZE (256 * 1024)

#define PI 3.14159265358979323846f

#define MINECRAFT_VERSION "W.7.10"

#define ASPECT_4_3 (4.0f / 3.4f)

#define ASPECT_16_9 (16.0f / 10.0f)

#define PLAYER_EYE_HEIGHT 1.62f

#define PLAYER_HEIGHT 1.8f

#define PLAYER_RADIUS 0.28f

#define STEP_HEIGHT 0.6f /* tallest ledge walked onto without jumping, as in Minecraft */

#define JUMP_IMPULSE 0.50f

#define PITCH_LIMIT (PI * 0.5f - 0.02f) /* guLookAt degenerates at exactly straight up or down */

#define MOVE_SPEED 0.08f /* blocks per frame walking */

#define SPRINT_MULTIPLIER 1.3f /* Minecraft sprint is 1.3x walk */

#define SPRINT_JUMP_BOOST 0.2f /* blocks per game tick added along the look on a sprint jump, as in Minecraft */

#define AIR_DRAG 0.91f /* per game tick, Minecraft air drag */

#define AIR_ACCEL 0.02f /* blocks per game tick squared of airborne steering, Minecraft air factor */

#define SWIM_DRAG 0.8f /* per game tick, Minecraft drag on the vertical sink in water */

#define SWIM_H_DRAG 0.85f /* per game tick, drag on forward momentum in water. Above Minecraft so swimming keeps its momentum. */

#define SWIM_ACCEL 0.02f /* blocks per game tick squared of swimming steering, Minecraft water factor */

#define SWIM_GRAVITY 0.02f /* blocks per game tick squared pulling down in water, Minecraft value */

#define SWIM_UP_ACCEL 0.04f /* blocks per game tick squared added while jump is held in water */

#define LAVA_DRAG 0.5f /* per game tick, Minecraft drag on the vertical sink in lava */

#define LAVA_H_DRAG 0.7f /* per game tick, drag on forward momentum in lava. Above Minecraft so lava is less sticky. */

#define LAVA_DAMAGE 4.0f /* health lost per lava hit in survival, two hearts as in Minecraft */

#define LAVA_HURT_TICKS 10 /* game ticks between lava hits, the Minecraft invulnerable time */

#define FLY_MULTIPLIER 2.5f /* Minecraft creative flight is about 2.5x walk */

#define FLY_SPRINT_MULTIPLIER 2.0f /* sprinting doubles flight speed */

#define FLY_SPEED 0.60f /* blocks per game tick up or down while flying, matches flight speed */

#define DOUBLE_TAP_FRAMES 20 /* a second tap within this many frames toggles flight or starts sprint */

#define CLIMB_SPEED 0.1176f /* blocks per game tick while on a ladder or vine */

#define CLIMB_IDLE_SPEED 0.15f /* blocks per game tick sliding down while holding still on a ladder or vine */

#define WORLD_JOB_BUDGET_US 3000 /* minimum world-job time per frame */
#define WORLD_JOB_BUDGET_MAX_US 6000
#define WORLD_JOB_FAR_MAX_US 5000 /* most a frame gives to chunks that are only drawn */
#define WORLD_JOB_FAR_SPARE_US 2000 /* kept free besides, for what the player may do next */
#define FAR_LAND_SHARE_US 500 /* least of it that distant land has */
#define WORLD_JOB_FAR_LEAST_US 1000 /* with less than this it leaves them alone */
#define WORLD_JOB_URGENT_MAX_US 12000 /* ceiling while a chunk near the player has no mesh; the frame room caps it below this */
#define URGENT_LOAD_DISTANCE_SQ 16 /* squared distance in chunks that counts as near */
#define SPAWN_LOAD_DISTANCE_SQ 4 /* chunks this near are loaded before the player appears */
#define WORLD_STEP_MARGIN_US 4500 /* most one step may overrun the budget by; the margin follows the longest recent step below this */
#define WORLD_STEP_MARGIN_MIN_US 1500
#define WORLD_JOB_STEP_UP_US 250 /* budget regained for each frame under the target */
#define WORLD_JOB_KEEPALIVE_US 1000 /* minimum while a chunk near the player has no mesh, even when the frame is full */

#define SEAM_DEFER_MS 500

/* Vertex = position + RGBA8 light (RGB sky, A block) + UV. */
#define TEXTURED_VERTEX_BYTES 11

#define WATER_VERTEX_BYTES 14

#define TINT_VERTEX_BYTES 3 /* tinted layers add an RGB tint in CLR1 */

#define LIGHT_QUEUE_SIZE 32768 /* one chunk load can queue a few thousand cells per channel */

#define DAY_LENGTH_MS 1440000u /* 24 minutes per full day, as in Minecraft (24000 ticks) */

#define DAYLIGHT_NIGHT 0.10f /* sky light multiplier at midnight */

#define NETHER_MIN_BRIGHTNESS 0.10f
#define LIGHT_MIN_BRIGHTNESS 0.05f /* brightness of light level 0, so unlit caves are dim rather than black */

#define LOOK_SPEED_MIN 20
#define LOOK_SPEED_MAX 250
#define LOOK_SPEED_STEP 10

#define BRIGHTNESS_LEVELS 11

#define BRIGHTNESS_PERCENT_STEP 10 /* shown per step */
#define BRIGHTNESS_LIFT_STEP 0.01f /* light lift per step: the full slider is a tenth */
#define FULLBRIGHT_LIFT 0.5f
#define BRIGHTNESS_SAVE_MARK 0x40 /* set in the saved byte; without it the byte is from the old 0 to 50 percent scale */

/* Bit per pass in render_world: 0 opaque, 1 tint, 2 cutout, 3 lava, 4 lava flow, 5 water, 6 wall sprites, 7 vines. */
#define RENDER_PASS_MASK 0xFFu

/* Block atlas tile order must match tools/prepare_block_atlas.py. Grid of 16 px tiles, row by row, 256 tiles max. */
#define TILE_COLUMNS 32 /* the block atlas */
#define TILE_ROWS 32
#define ITEM_COLUMNS 16 /* the item atlas */
#define ITEM_ROWS 32
/* Each cell of the block atlas holds its tile TILE_REPEAT by TILE_REPEAT times, which keeps a neighbouring tile off its edges. */
#define TILE_REPEAT 2
#define TINT_REPEAT 2 /* the tint atlas, see tools/prepare_tint_textures.py */

#define DIRT_TILE 0

#define STONE_TILE 1

#define SAND_TILE 2

#define COAL_ORE_TILE 3

#define IRON_ORE_TILE 4

#define GOLD_ORE_TILE 5

#define DIAMOND_ORE_TILE 6

#define REDSTONE_ORE_TILE 7

#define LAPIS_ORE_TILE 8

#define LOG_SIDE_TILE 9

#define LOG_TOP_TILE 10

#define ROSE_TILE 11

#define DANDELION_TILE 12

#define SNOW_TILE 13

#define BEDROCK_TILE 14

#define GRAVEL_TILE 15

#define CLAY_TILE 16

#define SANDSTONE_TOP_TILE 17

#define SANDSTONE_SIDE_TILE 18

#define SANDSTONE_BOTTOM_TILE 19

#define RED_SAND_TILE 20

#define CACTUS_TOP_TILE 21

#define CACTUS_SIDE_TILE 22

#define CACTUS_BOTTOM_TILE 23

#define PUMPKIN_TOP_TILE 24

#define PUMPKIN_SIDE_TILE 25

#define MELON_TOP_TILE 26

#define MELON_SIDE_TILE 27

#define ICE_TILE 28

#define PACKED_ICE_TILE 29

#define GRASS_SIDE_SNOWED_TILE 30

#define MYCELIUM_TOP_TILE 31

#define MYCELIUM_SIDE_TILE 32

#define PODZOL_TOP_TILE 33

#define PODZOL_SIDE_TILE 34

#define COBBLESTONE_TILE 35

#define TERRACOTTA_TILE 36

#define BIRCH_LOG_SIDE_TILE 37

#define BIRCH_LOG_TOP_TILE 38

#define SPRUCE_LOG_SIDE_TILE 39

#define SPRUCE_LOG_TOP_TILE 40

#define JUNGLE_LOG_SIDE_TILE 41

#define JUNGLE_LOG_TOP_TILE 42

#define ACACIA_LOG_SIDE_TILE 43

#define ACACIA_LOG_TOP_TILE 44

#define DARK_OAK_LOG_SIDE_TILE 45

#define DARK_OAK_LOG_TOP_TILE 46

#define OAK_LEAVES_TILE 47

#define BIRCH_LEAVES_TILE 48

#define SPRUCE_LEAVES_TILE 49

#define JUNGLE_LEAVES_TILE 50

#define ACACIA_LEAVES_TILE 51

#define DARK_OAK_LEAVES_TILE 52

#define DEAD_BUSH_TILE 53

#define RED_MUSHROOM_TILE 54

#define BROWN_MUSHROOM_TILE 55

#define SUGAR_CANE_TILE 56

#define TORCH_TILE 57 /* alpha tested */

#define LADDER_TILE 58 /* alpha tested */
#define CRAFTING_TABLE_TOP_TILE 160
#define CRAFTING_TABLE_SIDE_TILE 161
#define CRAFTING_TABLE_FRONT_TILE 162
#define FURNACE_TOP_TILE 163
#define FURNACE_SIDE_TILE 164
#define FURNACE_FRONT_TILE 165
#define FURNACE_FRONT_ON_TILE 166
#define FARMLAND_DRY_TILE 167
#define FARMLAND_WET_TILE 168
#define WHEAT_TILE 169 /* eight growth stages */
#define CARROTS_TILE 177 /* four stages */
#define POTATOES_TILE 181 /* four stages */
#define CHEST_TOP_TILE 185
#define CHEST_SIDE_TILE 186
#define CHEST_FRONT_TILE 187
#define BED_FEET_TOP_TILE 188 /* top tiles: along +x as drawn, then turned for heads toward +z and -z */
#define BED_HEAD_TOP_TILE 189
#define BED_FEET_TOP_PZ_TILE 190
#define BED_FEET_TOP_NZ_TILE 191
#define BED_HEAD_TOP_PZ_TILE 192
#define BED_HEAD_TOP_NZ_TILE 193
#define BED_FEET_SIDE_TILE 194
#define BED_HEAD_SIDE_TILE 195
#define BED_FEET_END_TILE 196
#define BED_HEAD_END_TILE 197
#define BED_EMPTY_TILE 198 /* fully transparent */
#define CHEST_INNER_TILE 199
#define CHEST_LATCH_TILE 200
#define CHEST_BACK_TILE 201
#define CHEST_BOTTOM_TILE 202
#define CHEST_LID_INNER_TILE 203
#define PUMPKIN_STEM_TILE 204 /* eight growth stages */
#define MELON_STEM_TILE 212 /* eight growth stages */
#define GLASS_TILE 220
#define GLASS_PANE_TOP_TILE 221
#define TRAPDOOR_TILE 222
#define DOOR_IRON_LOWER_TILE 223
#define DOOR_IRON_UPPER_TILE 224
#define ENCHANT_TOP_TILE 225
#define ENCHANT_SIDE_TILE 226
#define ENCHANT_BOTTOM_TILE 227
#define BREWING_BASE_TILE 228
#define BREWING_STAND_TILE 229
#define NETHER_WART_TILE 230
/* later blocks, see block2_list.h */
#define STAINED_GLASS_TILE 235
#define STAINED_PANE_TOP_TILE 251
#define IRON_BARS_TILE 267
#define COBWEB_TILE 268
#define SAPLING_ACACIA_TILE 269
#define JACK_FRONT_TILE 270
#define SUNFLOWER_BOTTOM_TILE 271
#define SUNFLOWER_TOP_TILE 272
#define SUNFLOWER_FRONT_TILE 273
#define SUNFLOWER_BACK_TILE 274
#define LILAC_BOTTOM_TILE 275
#define LILAC_TOP_TILE 276
#define ROSE_BUSH_BOTTOM_TILE 277
#define ROSE_BUSH_TOP_TILE 278
#define PEONY_BOTTOM_TILE 279
#define PEONY_TOP_TILE 280
#define CAKE_TOP_TILE 281
#define CAKE_SIDE_TILE 282
#define CAKE_INNER_TILE 283
#define CAKE_BOTTOM_TILE 284
#define CAULDRON_TOP_TILE 285
#define CAULDRON_SIDE_TILE 286
#define CAULDRON_BOTTOM_TILE 287
#define CAULDRON_INNER_TILE 288
#define FLOWER_POT_TILE 289
#define COCOA_TILE 290
#define CAULDRON_WATER_TILE 293
#define ENDER_CHEST_TILE 294
#define DUST_TILE 341 /* four strengths of the cross */
#define DUST_LINE_TILE 345 /* four strengths, along x then along z */
#define RS_TORCH_ON_TILE 303
#define RS_TORCH_OFF_TILE 304
#define LEVER_TILE 305
#define REPEATER_OFF_TILE 306
#define REPEATER_ON_TILE 310
#define COMPARATOR_OFF_TILE 314
#define COMPARATOR_ON_TILE 318
#define PISTON_TOP_TILE 322
#define PISTON_STICKY_TILE 323
#define PISTON_BOTTOM_TILE 324
#define PISTON_INNER_TILE 325
#define PISTON_SIDE_TILE 326
#define DISPENSER_FRONT_TILE 330
#define DROPPER_FRONT_TILE 332
#define HOPPER_OUTSIDE_TILE 334
#define HOPPER_TOP_TILE 335
#define HOPPER_INSIDE_TILE 336
#define DAYLIGHT_TOP_TILE 337
#define DAYLIGHT_SIDE_TILE 338
#define TRIPWIRE_TILE 339
#define TRIPWIRE_HOOK_TILE 340
#define RAIL_TILE 353 /* along z, then along x */
#define RAIL_CURVE_TILE 355 /* south-east, south-west, north-west, north-east */
#define GOLDEN_RAIL_TILE 359 /* off along z and x, then powered */
#define DETECTOR_RAIL_TILE 363
#define ACTIVATOR_RAIL_TILE 367
#define SKULL_TILE 371 /* per head: top, bottom, front, back, right, left */
#define DRAGON_EGG_TILE 401
#define ENDFRAME_TOP_TILE 402
#define ENDFRAME_SIDE_TILE 403
#define ENDFRAME_EYE_TILE 404
#define END_PORTAL_TILE 405
#define BEACON_TILE 406 /* the core inside a beacon */
#define PUMPKIN_FACE_TILE 407
#define PUMPKIN_STEM_BENT_TILE 408 /* a grown stem leaning to its fruit */
#define MELON_STEM_BENT_TILE 409
#define QUARTZ_CHISELED_TILE 410
#define QUARTZ_CHISELED_TOP_TILE 411
#define QUARTZ_LINES_TILE 412
#define QUARTZ_LINES_TOP_TILE 413
#define FIRE_TILE 159 /* the first frame of the fire, for the inventory icon; the block itself draws from fire_strip.tpl */
#define FIRE_MAX 1024 /* fire blocks known at once: the Nether has some ten to a chunk */

/* 1.7.10 solid blocks, in the order of TILE_SOURCES after LADDER_TILE */
#define SPONGE_TILE 59
#define LAPIS_BLOCK_TILE 60
#define SANDSTONE_SMOOTH_TILE 61
#define SANDSTONE_CARVED_TILE 62
#define GOLD_BLOCK_TILE 63
#define IRON_BLOCK_TILE 64
#define BRICK_TILE 65
#define TNT_TOP_TILE 66
#define TNT_SIDE_TILE 67
#define TNT_BOTTOM_TILE 68
#define BOOKSHELF_TILE 69
#define PLANKS_OAK_TILE 70
#define MOSSY_COBBLESTONE_TILE 71
#define OBSIDIAN_TILE 72
#define SPAWNER_TILE 73
#define JUKEBOX_TOP_TILE 74
#define JUKEBOX_SIDE_TILE 75
#define NETHERRACK_TILE 76
#define SOUL_SAND_TILE 77
#define GLOWSTONE_TILE 78
#define NETHER_BRICK_TILE 79
#define END_STONE_TILE 80
#define REDSTONE_LAMP_OFF_TILE 81
#define REDSTONE_LAMP_ON_TILE 82
#define EMERALD_ORE_TILE 83
#define EMERALD_BLOCK_TILE 84
#define REDSTONE_BLOCK_TILE 85
#define QUARTZ_TOP_TILE 86
#define QUARTZ_SIDE_TILE 87
#define QUARTZ_BOTTOM_TILE 88
#define QUARTZ_ORE_TILE 89
#define COAL_BLOCK_TILE 90
#define DIAMOND_BLOCK_TILE 91
#define HAY_TOP_TILE 92
#define HAY_SIDE_TILE 93
#define NOTEBLOCK_TILE 94
#define STONEBRICK_TILE 95
#define STONEBRICK_MOSSY_TILE 96
#define STONEBRICK_CRACKED_TILE 97
#define STONEBRICK_CARVED_TILE 98
#define WOOL_WHITE_TILE 99
#define WOOL_ORANGE_TILE 100
#define WOOL_MAGENTA_TILE 101
#define WOOL_LIGHT_BLUE_TILE 102
#define WOOL_YELLOW_TILE 103
#define WOOL_LIME_TILE 104
#define WOOL_PINK_TILE 105
#define WOOL_GRAY_TILE 106
#define WOOL_SILVER_TILE 107
#define WOOL_CYAN_TILE 108
#define WOOL_PURPLE_TILE 109
#define WOOL_BLUE_TILE 110
#define WOOL_BROWN_TILE 111
#define WOOL_GREEN_TILE 112
#define WOOL_RED_TILE 113
#define WOOL_BLACK_TILE 114
#define STAINED_CLAY_WHITE_TILE 115
#define STAINED_CLAY_ORANGE_TILE 116
#define STAINED_CLAY_MAGENTA_TILE 117
#define STAINED_CLAY_LIGHT_BLUE_TILE 118
#define STAINED_CLAY_YELLOW_TILE 119
#define STAINED_CLAY_LIME_TILE 120
#define STAINED_CLAY_PINK_TILE 121
#define STAINED_CLAY_GRAY_TILE 122
#define STAINED_CLAY_SILVER_TILE 123
#define STAINED_CLAY_CYAN_TILE 124
#define STAINED_CLAY_PURPLE_TILE 125
#define STAINED_CLAY_BLUE_TILE 126
#define STAINED_CLAY_BROWN_TILE 127
#define STAINED_CLAY_GREEN_TILE 128
#define STAINED_CLAY_RED_TILE 129
#define STAINED_CLAY_BLACK_TILE 130
#define PLANKS_SPRUCE_TILE 131
#define PLANKS_BIRCH_TILE 132
#define PLANKS_JUNGLE_TILE 133
#define PLANKS_ACACIA_TILE 134
#define PLANKS_DARK_OAK_TILE 135

/* 1.7.10 plants, alpha tested */
#define SAPLING_OAK_TILE 136
#define SAPLING_SPRUCE_TILE 137
#define SAPLING_BIRCH_TILE 138
#define SAPLING_JUNGLE_TILE 139
#define SAPLING_DARK_OAK_TILE 140
#define FLOWER_BLUE_ORCHID_TILE 141
#define FLOWER_ALLIUM_TILE 142
#define FLOWER_HOUSTONIA_TILE 143
#define FLOWER_TULIP_RED_TILE 144
#define FLOWER_TULIP_ORANGE_TILE 145
#define FLOWER_TULIP_WHITE_TILE 146
#define FLOWER_TULIP_PINK_TILE 147
#define FLOWER_OXEYE_DAISY_TILE 148
#define ANVIL_BASE_TILE 149
#define ANVIL_TOP_TILE 150
#define ANVIL_DAMAGED_TILE 233 /* and 234, the two damaged tops */
/* The last tiles of the item atlas, under and over some icons: the liquid of a potion and the burst of a firework star, to be tinted, and the four leather overlays. */
#define POTION_OVERLAY_ICON (ITEM_COLUMNS * ITEM_ROWS - 1)
#define CHARGE_OVERLAY_ICON (ITEM_COLUMNS * ITEM_ROWS - 2)
#define LEATHER_OVERLAY_ICON (ITEM_COLUMNS * ITEM_ROWS - 6)
/* blocks whose item has a picture of its own */
#define REEDS_ICON (ITEM_COLUMNS * ITEM_ROWS - 9)
#define HOPPER_ICON (ITEM_COLUMNS * ITEM_ROWS - 8)
#define BREWING_STAND_ICON (ITEM_COLUMNS * ITEM_ROWS - 7)
#define STONE_SLAB_TOP_TILE 151
#define STONE_SLAB_SIDE_TILE 152
#define DOOR_WOOD_LOWER_TILE 153
#define DOOR_WOOD_UPPER_TILE 154
#define MUSHROOM_BLOCK_SKIN_BROWN_TILE 155
#define MUSHROOM_BLOCK_SKIN_RED_TILE 156
#define MUSHROOM_BLOCK_INSIDE_TILE 157
#define MUSHROOM_BLOCK_STEM_TILE 158

/* Grass tint atlas order must match tools/prepare_tint_textures.py */
#define TINT_TILE_COUNT 32 /* grass, grass overlay, tall grass, fern, four leaf tiles, vine, lily pad, glass, double plants, mob spawner, sugar cane, side by side: 1024 texels, the widest GX takes */
#define GLASS_TINT_TILE 10
#define SPAWNER_TINT_TILE 15
#define SUGAR_CANE_TINT_TILE 16
#define DOUBLE_GRASS_TINT_TILE 11 /* bottom, then top */
#define DOUBLE_FERN_TINT_TILE 13

#define GRASS_TOP_TILE 0

#define GRASS_OVERLAY_TILE 1

#define TALL_GRASS_TILE 2

#define FERN_TINT_TILE 3

#define OAK_LEAVES_TINT_TILE 4

#define JUNGLE_LEAVES_TINT_TILE 5

#define ACACIA_LEAVES_TINT_TILE 6

#define DARK_OAK_LEAVES_TINT_TILE 7

#define VINE_TINT_TILE 8 /* grayscale, multiplied by the foliage tint */

#define LILY_PAD_TINT_TILE 9 /* in its fixed green, under a white tint */

/* Biome tint is averaged over a (2 * TINT_RADIUS + 1) square of columns, so biome edges blend over 7 blocks. */
#define TINT_RADIUS 3

#define TINT_SAMPLES ((2 * TINT_RADIUS + 1) * (2 * TINT_RADIUS + 1))

#define TINT_KIND_COUNT 4

enum { TINT_GRASS, TINT_FOLIAGE, TINT_WATER, TINT_PLAIN };

/* Slices 0 to 2 read columns from the chunk at -x, slices 13 to 15 read from the chunk at +x (tint blend radius 3). */
#define SLICE_EDGE_LOW 0x0007u

#define SLICE_EDGE_HIGH 0xE000u

#define TREE_MAX_HEIGHT 32 /* base to top of the tallest canopy (mega pine), must fit in the chunk */

#define WATER_FRAME_COUNT 32

#define WATER_FRAME_TICKS 6 /* video frames per water animation frame */

#define LAVA_FRAME_COUNT 20

#define LAVA_FRAME_TICKS 8 /* video frames per lava animation frame */

#define WATER_LEVELS 9.0f /* a source fills 8/9 of a block at the surface */

#define WATER_FLOW_MS 250 /* 5 game ticks per flow step */

#define NETHER_LAVA_FLOW_MS 500 /* 10 ticks in the Nether, where it also goes twice as far */
#define NETHER_LAVA_DROP 1
#define LAVA_FLOW_MS 1500 /* 30 game ticks per flow step, overworld */

#define WATER_DROP 1 /* level lost per flow step */

#define LAVA_DROP 2 /* BlockDynamicLiquid: lava loses 2 levels a step in the overworld, so it spreads 3 blocks; water loses 1 and spreads 7 */

#define FLUID_QUEUE_SIZE 8192
#define FLUID_DEDUPE_LOOKBACK 48 /* newest queue entries checked for the same cell before another is added */

#define FLUID_JOB_BUDGET_US 1500 /* time per frame for fluid updates */
#define FIRE_CHANGE_BUDGET_US 1200 /* time per frame for fire and lava ignition to change blocks, which relights */

/* Adds the time of a statement to one part of the frame's update, for the debug overlay. */
#define TIME_UPDATE(stage, statement) do { u64 time_update_start_ = gettime(); statement; update_stage_ticks[stage] += gettime() - time_update_start_; } while (0)

/* Parts of the frame's world update, timed for the debug overlay. */
enum { UPD_ENTITIES, UPD_MOBS, UPD_PATH, UPD_SHOTS, UPD_PARTICLES, UPD_AMBIENCE, UPD_FIRE, UPD_FLUID, UPD_COUNT };

#define TORCH_LIGHT 14 /* block light emitted by a torch */

#define LAVA_LIGHT 15 /* block light emitted by lava */

/* A block id. The ids of block_list.h fit the one byte a chunk cell has; those of block2_list.h start above every item id and are kept beside the cells, see world.h. */
typedef u16 BlockId;
#define BLOCK2_FIRST 1024
#define CELL_FIXED 250 /* cells from here up stand for a block2_list.h id: 250 to 254 for one opaque cube each, 255 for any other */
#define CELL_EXT 255
#define EXT_SECTIONS (CHUNK_HEIGHT / 16)

/* Block and item ids. Generated from block_list.h, in table order. */
typedef enum {
#define BLOCK_ENTRY(id, def) BLOCK_##id,
#include "block_list.h"
#undef BLOCK_ENTRY
	BLOCK_COUNT
} Block;
_Static_assert(BLOCK_COUNT <= CELL_FIXED, "block_list.h is full, add to block2_list.h");

typedef enum {
	BLOCK2_BEFORE_FIRST = BLOCK2_FIRST - 1,
#define BLOCK_ENTRY(id, def) BLOCK_##id,
#include "block2_list.h"
#undef BLOCK_ENTRY
	BLOCK2_END
} Block2;
#define BLOCK2_COUNT (BLOCK2_END - BLOCK2_FIRST)

/* Item ids. Block items keep their Block id; other items follow from ITEM_FIRST, one per line in item_list.h. */
typedef enum {
	ITEM_BEFORE_FIRST = BLOCK_COUNT - 1, /* makes the first non-block item id BLOCK_COUNT */
#define ITEM_ENTRY(id, def) ITEM_##id,
#include "item_list.h"
#undef ITEM_ENTRY
	ITEM_COUNT
} Item;
#define ITEM_FIRST BLOCK_COUNT

/* BlockDef.flags */
#define BF_SOLID (1u << 0) /* full cube: blocks movement and light, hides the faces behind it */
#define BF_FLUID (1u << 1) /* water or lava, with a level from 1 to 8 */
#define BF_PLANT (1u << 2) /* plant: flows over it and does not need a solid base to be replaced */
#define BF_CROSS (1u << 3) /* drawn as two crossed quads: plants. TORCH also keeps it for its GUI icon, models are drawn first. */
#define BF_TORCH (1u << 4) /* torch, standing or on a wall */
#define BF_WALL (1u << 5) /* flat sprite on one wall, see wall_side */
#define BF_WALL_ITEM (1u << 6) /* item that becomes a wall variant when placed against a wall */
#define BF_STANDS (1u << 7) /* item that can stand on top of a solid block */
#define BF_CLIMB (1u << 8) /* ladders and vines */
#define BF_VINE (1u << 9) /* vines, which tree generation must not overwrite */
#define BF_FLOATING (1u << 10) /* wall sprite that needs no support */
#define BF_TOOL (1u << 11) /* needs a tool to drop anything */
#define BF_NO_DROP (1u << 12) /* breaking it drops nothing */
#define BF_PLACEABLE (1u << 13) /* listed in the creative menu, as in 1.7.10 */
#define BF_FLAT (1u << 14) /* flat plate on the floor of its cell, drawn by emit_flat_plate. Lily pads use it. */
#define BF_PARTIAL (1u << 15) /* partial box of the given height, drawn by emit_slice_faces. Snow layers use it. Supports the feet but does not block walking. */
#define BF_COLLIDE (1u << 16) /* model boxes block the player. Solid cubes always block. */
#define BF_FENCE (1u << 17) /* fence: post plus rails toward connecting neighbours, see model_boxes */
#define BF_SLAB (1u << 18) /* slab item: its top half is placed under a block, see shape_for_placement */
#define BF_STAIRS (1u << 19) /* stairs item: its eight variants follow it in facing and half order */
#define BF_CROP (1u << 21) /* crop: four crossed planes, tile from the growth age in block data */
#define BF_PANE (1u << 24) /* a thin post with arms toward what it joins: glass panes and iron bars */
#define BF_WALLBLOCK (1u << 25) /* cobblestone wall */
#define BF_DATA (1u << 22) /* the cell keeps a data byte (facing, age, moisture) in the block data table, cleared when the block goes */
#define BF_CLEAR (1u << 23) /* full cube that light passes through, hiding only the faces between two of its kind: glass */
#define BF_AXIS (1u << 26) /* a log or bale: the data says which way it lies, 0 upright, 1 along x, 2 along z */
#define BF_DOOR (1u << 20) /* door half: 16 variants follow the item, see block_list.h. Lower half needs solid ground and opens on place. */

/* One box of a block model, in 1/16 block units. tile is (top, side, bottom). flip is a bitmask of faces whose s texels are mirrored. Texels follow the box, see model_face_texels; bit 6 puts the whole tile on a face and bit 7 a torch's stick. */
typedef struct {
	u8 min[3];
	u8 max[3];
	u16 tile[3];
	u8 flip;
	u8 rot; /* the top face samples its texture turned: 1 a quarter, as the anvil's X-aligned form does, 2 a half, 3 the other quarter */
	u8 front_mask; /* faces (bit per face) that use front_tile instead of the side tile: furnace and chest fronts */
	u16 front_tile;
	u8 chest; /* CHEST_PART_*: the faces take the chest's own tiles, see chest_face_tile. 0 for every other box */
	u8 turn; /* a chest's facing, a face number: its texels turn with it */
	const u16 *faces; /* six tiles in face order, in place of all the above, or NULL */
} ModelBox;
enum { CHEST_PART_BODY = 1, CHEST_PART_OPEN, CHEST_PART_LID, CHEST_PART_LATCH };

/* One entry per block, filled from block_list.h. See that file for the field meanings. */
typedef struct {
	const char *name;
	u32 flags;
	u8 layer; /* RenderLayer for fluids, cross sprites and wall sprites */
	u8 fluid; /* FluidKind */
	u8 level; /* fluid amount, 8 for a source */
	u16 tile[3]; /* atlas tiles: top, side, bottom */
	u8 tint; /* TINT_KIND */
	u16 tint_tile[2]; /* tint atlas tile for face 0 and for the other faces */
	u8 tint_faces; /* bit per face drawn in the tint layer */
	u8 tint_opaque_faces; /* subset of tint_faces with no alpha test, drawn in LAYER_TINT_OPAQUE */
	u8 skip_opaque; /* bit per face not drawn in the opaque layer */
	u8 wall_side; /* side of a wall sprite: 0 west, 1 east, 2 north, 3 south */
	BlockId wall_variant; /* wall item: first wall variant id */
	BlockId drop; /* block left behind when broken, 0 for itself */
	u8 cell; /* block2_list.h: the fixed cell byte of an opaque cube, 0 for CELL_EXT */
	u8 xp; /* experience orbs when broken */
	u8 emission; /* block light, 0 to 15 */
	u8 model_count; /* boxes in model, 0 for none */
	const ModelBox *model; /* non-cube shape, see block_models.h */
	f32 hardness; /* break time factor, -1 is unbreakable */
	f32 height; /* top of a partial block in block units (snow layer, lily pad, model), 0 for none. Solids are always 1. */
} BlockDef;

/* Overworld biome ids of Minecraft 1.7.10, generated from biome_list.h in table order. The End is not included. The Nether's one biome comes last. */
typedef enum {
#define BIOME_ENTRY(id, def) BIOME_##id,
#include "biome_list.h"
#undef BIOME_ENTRY
	BIOME_COUNT
} Biome;

typedef enum { FLUID_WATER, FLUID_LAVA, FLUID_COUNT } FluidKind;

typedef enum { LAYER_OPAQUE, LAYER_TINT, LAYER_TINT_OPAQUE, LAYER_CUTOUT, LAYER_LAVA, LAYER_LAVA_FLOW, LAYER_WATER, LAYER_WALL, LAYER_VINE, LAYER_BLEND, LAYER_PANE, LAYER_COUNT } RenderLayer; /* LAYER_BLEND: stained glass, drawn over the world without writing depth. LAYER_PANE: clear glass panes, cut out like the wall layer but with back faces culled */

/*
 * The cube layers (the first MESH_CUBE_LAYERS) draw with back faces culled, but the GPU still transforms every vertex of a
 * culled face. Their lists are split by face direction so the ones facing away from the camera are never submitted.
 * Group 0 holds the top and bottom faces (and everything of the other layers); the rest hold one side direction each.
 */
/* OTHER holds non-face geometry (plants, models, snow) and is always drawn. UP and DOWN are culled by eye height. */
typedef enum { MESH_GROUP_OTHER, MESH_GROUP_UP, MESH_GROUP_DOWN, MESH_GROUP_XP, MESH_GROUP_XN, MESH_GROUP_ZP, MESH_GROUP_ZN, MESH_GROUP_COUNT } MeshGroup;
#define MESH_CUBE_LAYERS 3
/* The cube lists are also split into height bands, so the cave search (caves.c) can skip bands no open air reaches. */
#define CAVE_BANDS 8
#define CAVE_BAND_HEIGHT (CHUNK_HEIGHT / CAVE_BANDS)
#define MESH_CUBE_PASS_COUNT (MESH_CUBE_LAYERS * MESH_GROUP_COUNT * CAVE_BANDS)
#define MESH_PASS_COUNT (MESH_CUBE_PASS_COUNT + LAYER_COUNT - MESH_CUBE_LAYERS)
/* One list per cube layer and group holds all of its bands in order. Other layers have one list each. */
#define MESH_CUBE_LIST_COUNT (MESH_CUBE_LAYERS * MESH_GROUP_COUNT)
#define MESH_LIST_COUNT (MESH_CUBE_LIST_COUNT + LAYER_COUNT - MESH_CUBE_LAYERS)

/* Pending cave or ravine worm, saved between carve steps. Its random stream is kept as the raw Java seed. */
#define CARVE_STACK_MAX 4
#define CARVE_WIDTH_COUNT 256
typedef struct {
	u64 rng;
	f64 x, y, z, y_scale;
	f32 radius, yaw, pitch, yaw_rate, pitch_rate;
	int step, end, fork, wobbly, room, ravine;
} CarveWorm;

typedef struct {
	u8 *list;
	/* Band b is bytes band_at[b] * MESH_UNIT up to band_at[b + 1] * MESH_UNIT of list. Small, because the renderer reads hundreds of these a frame. */
	u16 band_at[CAVE_BANDS + 1];
	u8 bands; /* bit per band that holds anything */
} SliceMesh;
#define MESH_UNIT 32u /* display lists are built from blocks of this many bytes */
#define SLICE_MESH_PACKED 1

typedef struct {
	int slot; /* its place in chunk_slots */
	int chunk_x;
	int chunk_z;
	int valid;
	int terrain_ready;
	int terrain_cursor;
	int columns_ready;
	int carve_ready;
	int carve_cursor;
	int carve_worm;
	int fortress_due; /* the Nether: caves are done and fortresses are being written */
	u8 carve_begun, carve_lost; /* carve_wet is made; the running worm has gone too far off to come back, see path_carve */
	int carve_leg; /* of the running worm */
	u16 node_solid[4][4], node_open[4][4]; /* bit per 8 heights of each 4 by 4 columns that the noise filled with stone, or left without any: see fill_terrain */
	u32 carve_wet[CHUNK_HEIGHT / 32]; /* a bit for each height with water in it (lava in the Nether), which is where a cave may have to stop */
	int carve_depth; /* worms waiting in carve_stack, the top one runs next: only without the store of paths */
	CarveWorm carve_stack[CARVE_STACK_MAX];
	f32 carve_width[CARVE_WIDTH_COUNT]; /* ravine width table of the running ravine */
	int decorate_cursor;
	u8 rock_top; /* see highest_stone */
	u16 structure_origin, structure_piece; /* where the running structure step goes on, see structures.c */
	int data_ready;
	u8 herd_checked; /* the animals this land comes with have been seen to, see mobs.c */
	u32 tree_gate_serial;
	int tree_gate_open;
	int tree_gate_level; /* 2 * widest ring of chunks around this one that is generated, plus 1 when the whole loadable 7x7 is */
	int tree_level; /* tree_gate_level the trees were last built with */
	int retree_cursor;
	int light_ready;
	int light_cursor;
	int mesh_ready;
	u32 slice_dirty;
	u32 seam_dirty;
	u64 seam_dirty_since;
	/* Cave search data, see caves.c. cave_conn[band][face] is the set of faces air in that band, entered through face, reaches. */
	u8 cave_conn[CAVE_BANDS][6];
	u32 cave_through[6][2]; /* the same by the face entered through: a byte for each face it can be left by, of which each bit is a band */
	u8 cave_ready; /* 0 until the first search, and after unload */
	u8 cave_dirty; /* blocks changed since the last search */
	u8 cave_band; /* next band the running search floods; 0 when none is running */
	u8 wall_min[4]; /* lowest wall_top of each wall, kept when a search ends */
	u8 wall_top[4][CHUNK_SIZE]; /* solid run from y = 0 per outer wall column (+x, -x, +z, -z), see caves.c */
	u8 sheet_top; /* top of the highest layer solid across the whole chunk, 0 if none, see caves.c */
	u8 wall_low[4], wall_high[4]; /* of each outer wall, the highest heights over which it is solid from end to end: wall_low <= y < wall_high */
	u8 wall_from[4]; /* where the solid run the search is in began, or WALL_BROKEN */
	SliceMesh slice_mesh[MESH_LIST_COUNT][CHUNK_SIZE]; /* indexed by mesh_list(layer, group) */
	void *cube_arena[MESH_LIST_COUNT]; /* all slices of a list, band by band, then an ArenaTable, see mesh.c */
	u32 cube_arena_size[MESH_LIST_COUNT]; /* bytes of display list, without the table */
	u32 arena_stale; /* bit per list with a slice committed since its arena was last joined */
	u8 arena_descends; /* side the camera was on when an arena was last joined; the water list depends on it */
	u8 mesh_y_lo, mesh_y_hi; /* range over every slice that has geometry, hi below lo when none has */
	u8 slice_y_lo[CHUNK_SIZE], slice_y_hi[CHUNK_SIZE]; /* geometry height range per slice, for culling */
	u8 blocks[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE] __attribute__((aligned(32))); /* read a word at a time */
	BlockId *ext[EXT_SECTIONS]; /* ids of the CELL_EXT cells, one array per 16 layers, made when first needed */
	/* High nibble is sky light, low nibble is block light, both 0-15. */
	u8 light[CHUNK_SIZE][CHUNK_HEIGHT][CHUNK_SIZE] __attribute__((aligned(32)));
	/* Lowest y of the full-strength sky light that fills each column down from the top, CHUNK_HEIGHT when the top is blocked. Set when light starts. */
	u8 sky_open[CHUNK_SIZE][CHUNK_SIZE];
	/* Biome per column, read by neighbours when they blend grass, foliage and water tint. */
	u8 biome[CHUNK_SIZE][CHUNK_SIZE];
	/* What the terrain stage leaves for the later ones. A chunk of either dimension has only its own half. */
	union {
		struct {
			/* Pre-carve surface per column and ring heights, kept from the terrain stage for the decorate stage. */
			int tops[CHUNK_SIZE][CHUNK_SIZE];
			/* Block at each column's top, snapshotted when carving ends. Tree root ground reads it so shape never depends on decorated neighbours. */
			BlockId root_block[CHUNK_SIZE][CHUNK_SIZE];
			/* Terrain scratch kept between cursor steps: chunk random seed, legacy biome ids and surface noise per column. */
			u64 rng_seed;
			u8 legacy_biome[CHUNK_SIZE * CHUNK_SIZE];
			f64 surface_noise[CHUNK_SIZE * CHUNK_SIZE];
			int heights[RING_SIDE][RING_SIDE];
		};
		/* The Nether before its decorations, a bit per z: air, and netherrack. What is neither is lava below NETHER_SEA and some other solid above. See nether.c. */
		struct {
			u16 bare_open[CHUNK_SIZE][CHUNK_HEIGHT];
			u16 bare_rock[CHUNK_SIZE][CHUNK_HEIGHT];
		};
		/* The same place while its terrain is made: soul sand, gravel and depth noise per column, and the stream of its surface. */
		struct {
			f64 nether_noise[3][CHUNK_SIZE * CHUNK_SIZE];
			u64 nether_seed;
		};
	};
} WorldChunk;

typedef struct {
	s32 x;
	s32 z;
	u8 y;
	BlockId block; /* worlds before version 14 had a single byte here, right after y */
} BlockEdit;

/* Positions are whole numbers a float can still tell apart, so 25 bits hold x and z. */
typedef struct {
	s32 x : 25;
	u32 y : 7;
	s32 z;
	u64 due;
} FluidUpdate;

typedef struct {
	FluidUpdate entries[FLUID_QUEUE_SIZE];
	u32 head;
	u32 count;
} FluidQueue;

typedef enum { LIGHT_SKY, LIGHT_BLOCK, LIGHT_CHANNEL_COUNT } LightChannel;

typedef struct {
	s32 x : 25;
	u32 y : 7;
	s32 z : 25;
	u32 level : 4;
	u32 channel : 1;
} LightNode;

typedef struct {
	LightNode nodes[LIGHT_QUEUE_SIZE];
	u32 head;
	u32 count;
} LightQueue;

/* One update reads the same cells many times. Each cell is cached on first read; writes happen only after the update. */
#define FLUID_VIEW_RADIUS 8

#define FLUID_VIEW_SIDE (2 * FLUID_VIEW_RADIUS + 1)

/* One kind per 1.7.10 tree generator. TREE_SPRUCE = WorldGenTaiga1, TREE_TAIGA_TALL = WorldGenTaiga2, TREE_BIG_OAK = WorldGenBigTree, TREE_MEGA_PINE = small WorldGenMegaPineTree, TREE_MEGA_PINE_BIG = big one, TREE_SWAMP = WorldGenSwamp. */
enum { TREE_NONE, TREE_OAK, TREE_BIRCH, TREE_SPRUCE, TREE_TAIGA_TALL, TREE_JUNGLE, TREE_ACACIA, TREE_DARK_OAK, TREE_BIG_OAK, TREE_SHRUB, TREE_MEGA_JUNGLE, TREE_MEGA_PINE, TREE_MEGA_PINE_BIG, TREE_SWAMP };

#define TREE_MIX_MAX 5
#define TREE_MIX_BASE 1000 /* tree_cut weights are cumulative out of this, as 1.7.10 picker chances */

/* One entry per biome, filled from biome_list.h. Chances are of 256. */
typedef struct {
	const char *name;
	u16 legacy_id; /* 1.7.10 biome id; mutants are parent + 128 */
	f32 min_height; /* 1.7.10 BiomeGenBase minHeight (am) */
	f32 max_height; /* 1.7.10 BiomeGenBase maxHeight (an) */
	f32 temperature; /* 1.7.10 BiomeGenBase temperature */
	u32 tint[TINT_KIND_COUNT]; /* TINT_GRASS, TINT_FOLIAGE, TINT_WATER as 0xRRGGBB. Water is blue in its own texture: the tint is waterColorMultiplier, white but in the swamp */
	u8 water; /* holds water below sea level */
	u8 snow_above; /* top becomes snow this far above sea level, 0 for never */
	u8 top, filler, under, filler_depth, under_depth;
	u8 tree_kind[TREE_MIX_MAX]; /* generator per mix slot */
	u16 tree_cut[TREE_MIX_MAX]; /* cumulative weight out of TREE_MIX_BASE per slot; slot 0 at 0 means no trees */
	u8 tree_attempts; /* 1.7.10 treesPerChunk, capped at the 16 candidate cells */
	u8 tree_extra; /* 1: one more attempt in 1 chunk of 10 (1.7.10 decorator nextInt(10) bonus) */
	u16 tree_chance; /* of 256 per candidate cell */
	u8 ice_spikes; /* 1: 1.7.10 BiomeGenSnow spiky decorate, 3 ice spikes and 2 ice paths per source chunk */
	u8 mesa_clay; /* 1: 1.7.10 BiomeGenMesa genTerrainBlocks, banded stained clay and terracotta in place of the filler */
	u8 stone_patch; /* 1: stone replaces the surface and filler inside noise patches */
	u8 tall_grass, flower, dead_bush, cactus, lily_pad; /* 1.7.10 grassPerChunk, flowersPerChunk, deadBushPerChunk, cactiPerChunk and waterlilyPerChunk: patches a chunk */
	u8 fern; /* of 20 patches of grass, how many are fern */
	u8 melon; /* a try for melons in every chunk */
	u8 reeds; /* 1.7.10 reed calls per chunk on top of the fixed 10 */
	u8 mushroom_patches; /* 1.7.10 mushroomsPerChunk: patch rolls per chunk */
	u8 big_mushrooms; /* 1.7.10 bigMushroomsPerChunk: uniform random big mushroom placements per chunk */
	u8 big_mushroom_odds; /* 1.7.10 BiomeGenForest roofed override: 1 in this many on each 4x4 subcell */
	u8 sand_patches, gravel_patches, clay_patches; /* 1.7.10 sandPerChunk, sandPerChunk2 (gravel) and clayPerChunk */
} BiomeDef;

/* (int)floorf(value) without the library call, which costs far more than the rest of a block lookup. Same result for every value whose floor fits an int. */
static inline int floor_to_int(f32 value)
{
	int whole = (int)value;
	return whole - (value < (f32)whole);
}

/* Clamps value to the closed range [low, high]. */
static inline int clamp_int(int value, int low, int high) { return value < low ? low : (value > high ? high : value); }

/* One decorate ore pass. triangular: 1 for lapis, which peaks at the middle of [min_y, max_y) as 1.7.10 triangular placement does. */
typedef struct {
	u8 block;
	u8 count;
	u8 min_y;
	u16 max_y;
	u8 size;
	u8 triangular;
} OreSpec;

#define ORE_SPEC_COUNT ((int)(sizeof(ore_specs) / sizeof(ore_specs[0])))

typedef enum { JOB_NONE, JOB_PREFETCH, JOB_TERRAIN, JOB_CARVE, JOB_DECORATE, JOB_LIGHT, JOB_CAVE, JOB_MESH } WorldJob;

/* Actions shared by the Wii Remote and the GameCube pad. */
enum {
	IN_UP = 1u << 0, IN_DOWN = 1u << 1, IN_LEFT = 1u << 2, IN_RIGHT = 1u << 3,
	IN_SELECT = 1u << 4, IN_BACK = 1u << 5, IN_JUMP = 1u << 6, IN_DESTROY = 1u << 7,
	IN_PLACE = 1u << 8, IN_CYCLE = 1u << 9, IN_CLIMB_DOWN = 1u << 10, IN_DEBUG = 1u << 11,
	IN_SAVE = 1u << 12, IN_PAUSE = 1u << 13, IN_INVENTORY = 1u << 14,
	IN_QUICK = 1u << 15, IN_DROP = 1u << 16, IN_TAB_PREV = 1u << 17, IN_TAB_NEXT = 1u << 18, IN_CYCLE_BACK = 1u << 19, IN_VIEW = 1u << 20,
	IN_USE_AGAIN = 1u << 21 /* the place button is still down and it is time to use the item once more; only the uses that go on by themselves look at it */
};

/* Survival rules: items, hearts, hunger, mining time and dropped items. Creative and adventure skip them. */
#define ITEM_STACK_MAX 64

#define HOTBAR_SLOTS 9

#define INVENTORY_SLOTS 36 /* slots 0 to 8 are the hotbar, 9 to 35 the grid, top row first */

#define HEALTH_MAX 20.0f /* two units per heart */

#define FOOD_MAX 20.0f

#define FOOD_REGEN_MIN 18.0f /* healing needs at least this much food */

#define HEAL_INTERVAL 4.0f /* seconds per healed or starved unit */

#define EXHAUSTION_LIMIT 4.0f /* each full limit costs one food point */

#define EXHAUSTION_PER_BLOCK 0.01f

#define EXHAUSTION_PER_JUMP 0.2f

#define EXHAUSTION_PER_BREAK 0.025f

#define EXHAUSTION_PER_HEAL 3.0f

#define FALL_SAFE_DISTANCE 3.0f /* falls up to this many blocks cost nothing */

#define ENTITY_MAX 256

#define ENTITY_PICKUP_DELAY 0.5f /* seconds: 10 ticks, EntityItem.delayBeforeCanPickup */

#define ENTITY_XP_DELAY 0.0f /* an orb can be taken at once: EntityXPOrb has no pickup delay */

#define ENTITY_PICKUP_RANGE 1.2f

#define ENTITY_CLUMP_RANGE 1.5f

#define ENTITY_CLUMP_SPEED 20.0f /* blocks per second */

#define ENTITY_MERGE_RANGE 0.25f

#define ENTITY_MERGE_HEIGHT 0.5f

#define ENTITY_HOVER 0.1f

#define ENTITY_BOB_AMPLITUDE 0.1f /* RenderItem: sin(age / 10 + start) * 0.1 + 0.1 */

#define ENTITY_BOB_SPEED 2.0f /* radians per second: a tenth of a radian a tick */

#define ENTITY_SPIN_SPEED 1.0f /* radians per second */

#define ENTITY_LIFETIME 300.0f /* seconds: 6000 ticks */

#define ENTITY_GRAVITY 0.04f /* blocks per tick, per tick */

#define ENTITY_FALL_MAX 0.9f /* blocks per tick */

#define PARTICLE_MAX 1024

#define PARTICLE_BREAK_COUNT 64 /* chips per broken block: vanilla 4x4x4 grid */

#define PARTICLE_LAND_MAX 150 /* chips per landing, where the game goes to 375 */

#define PARTICLE_GRAVITY 0.04f /* blocks per tick, per tick */

#define PARTICLE_DRAG 0.98f /* velocity kept per tick */

#define PARTICLE_HALF_SIZE 0.1f /* half edge of a chip in blocks, scaled by 0.5 to 1 per chip as vanilla */

#define PARTICLE_BOX_HALF 0.1f /* half width of a chip's collision box, vanilla 0.2 wide */

#define PARTICLE_GROUND_FRICTION 0.7f /* x and z velocity kept per tick while on the ground */

#define HARDNESS_HAND_FACTOR 1.5f /* seconds per hardness point when bare-handed */

#define HARDNESS_TOOL_FACTOR 5.0f /* seconds per hardness point when the block needs a pickaxe */

#define ENCH_SLOTS 5 /* no 1.7.10 item can hold more: a sword or a bow or a helmet at most five */
typedef struct {
	u16 item;
	u8 count;
	u8 wear; /* tool and armour wear, 0 for new: up to 255 uses it counts exactly, longer lived items count one step per max/255 uses at random. */
	u8 ench[ENCH_SLOTS]; /* enchantments, see enchant.c; 0 for an empty place */
	u8 repair; /* levels that earlier anvil work adds to the next price, vanilla's RepairCost */
	u8 name, tag; /* the numbers of a name given on an anvil and of other data (a dye colour, a firework), both in the table of names.h; 0 for none */
} ItemStack;

/* A stack as version 12 saved it. */
typedef struct {
	u16 item;
	u8 count;
	u8 wear;
	u8 ench[ENCH_SLOTS];
	u8 repair;
} ItemStackV12;

/* A stack as worlds before version 12 saved it. */
typedef struct {
	u16 item;
	u8 count;
	u8 wear;
} ItemStackV11;

/* One entry per non-block item, filled from item_list.h. */
/* ItemDef.tool: what a tool is. Mining speed applies to the blocks that tool class works, see block_tool. */
enum { TOOL_NONE, TOOL_PICKAXE, TOOL_AXE, TOOL_SHOVEL, TOOL_HOE, TOOL_SWORD, TOOL_SHEARS };

/* ItemDef.flags */
#define IF_ALWAYS_EAT (1u << 0) /* edible with a full food bar */

/* One entry per non-block item, filled from item_list.h. Values are the 1.7.10 ones: tier is the harvest level (wood and gold 0, stone 1, iron 2, diamond 3), speed the mining efficiency, attack the damage in half hearts, durability the uses, armor_slot 1 helmet to 4 boots with armor in defence points, food in half drumsticks with saturation as the vanilla modifier times 10, fuel in smelting ticks. */
typedef struct {
	const char *texture; /* file name in textures/items, packed into the item atlas */
	u8 stack_max;
	u8 tool;
	u8 tier;
	u8 speed;
	u8 attack;
	u8 armor_slot;
	u8 armor;
	u8 food;
	u8 saturation;
	u8 flags;
	u16 durability;
	u16 fuel;
} ItemDef;

/* Entity types, one per line in entity_list.h. */
typedef enum {
#define ENTITY_ENTRY(id, def) ENTITY_##id,
#include "entity_list.h"
#undef ENTITY_ENTRY
	ENTITY_COUNT
} EntityKind;

/* EntityDef.carry: what the player gets when the entity is collected */
enum { CARRY_NONE, CARRY_ITEM, CARRY_XP };

/* EntityDef.draw: how the entity is drawn */
enum { DRAW_NONE, DRAW_BLOCK_CUBE, DRAW_COLOR_CUBE, DRAW_ITEM };

/* One entry per entity type, filled from entity_list.h. */
typedef struct {
	const char *name;
	f32 size; /* cube edge in blocks */
	f32 attract_range; /* the player pulls it in from this far, once the pickup delay has passed */
	f32 pull_accel; /* blocks per second, per second */
	f32 pull_max; /* blocks per second */
	u8 carry;
	u8 draw;
	u8 merge_same_block; /* only joins entities with the same item */
	u8 color[3]; /* colour for DRAW_COLOR_CUBE */
} EntityDef;

/* One pool for everything that moves on its own. kind decides which fields are used. */
typedef struct {
	f32 x, y, z; /* y is the underside */
	f32 vx, vy, vz; /* blocks per tick */
	u8 wet; /* has gone into the water */
	f32 age, spin; /* age in seconds */
	u32 count; /* items in the stack: stacks merge without limit */
	u32 xp; /* value of an experience orb: orbs merge without limit */
	u16 item;
	u8 kind, active, ground;
	u8 wear; /* of a dropped tool or armour piece */
	u8 ench[ENCH_SLOTS], repair, name, tag; /* and its enchantments, name and data */
} Entity;

/* Player state, written as the SECTION_PLAYER section. */
typedef struct {
	f32 health, food, exhaustion;
	u32 experience;
	u8 hotbar_selection;
	u8 reserved[3];
	ItemStack items[INVENTORY_SLOTS];
	ItemStack held_stack;
} PlayerSave;

/* Each section follows the block edits: id and payload size, then the payload. Readers skip ids they do not know. */
typedef struct {
	u32 id;
	u32 bytes;
} SectionHeader;

/* Section ids. A chest or other block entity adds its own id here with its own payload. */
enum { SECTION_PLAYER = 1, SECTION_BDATA = 2, SECTION_TILES = 3, SECTION_ARMOR = 4, SECTION_BED = 5, SECTION_BOATS = 6, SECTION_PIGS = 7, SECTION_SIGNS = 8, SECTION_MOBS = 9, SECTION_WEATHER = 10, SECTION_NAMES = 11, SECTION_WORLD_NAME = 12, SECTION_EFFECTS = 13, SECTION_LEAF_DECAY = 14, SECTION_ACHIEVEMENTS = 15, SECTION_ABSORPTION = 16, SECTION_PETS = 17, SECTION_LEASHED_PETS = 18, SECTION_PACKS = 19, SECTION_CARTS = 20, SECTION_HANGINGS = 21, SECTION_MAPS = 22, SECTION_TRADERS = 23, SECTION_STATS = 24, SECTION_BOOKS = 25, SECTION_GEARED_MOBS = 26, SECTION_VILLAGES = 27, SECTION_PLACE = 28 };

/* Button edges and held bits, plus movement and look rates in -1..1. */
typedef struct {
	u32 pressed, held;
	f32 forward, strafe, yaw_rate, pitch_rate;
} InputState;

typedef struct {
	u32 button;
	u32 action;
} ButtonMap;

#define STICK_RANGE 80.0f

#define STICK_DEAD 0.15f

/*
 * Crack overlay: a slightly enlarged cube around the target block, textured with the stage matching break progress.
 * Alpha blended, depth tested but not written, so it never hides the terrain behind it.
 */
#define BREAK_OVERLAY_OFFSET 0.003f

/* Debug text uses the vanilla font sheet. Glyphs are drawn at GUI_SCALE screen pixels per font pixel. */
#define FONT_CELL 8

#define FONT_SIZE 128

#define GUI_SCALE 2.0f

/* Column sizes and spacing in GUI units, as in the 1.7.10 F3 screen. */
#define DEBUG_LEFT_LINES 26

/* Pass slots for the per-pass GPU timing, filled only while the debug overlay is on. */
enum { GPU_PASS_OPAQUE, GPU_PASS_TINT, GPU_PASS_CUTOUT, GPU_PASS_LAVA, GPU_PASS_SKY, GPU_PASS_WATER, GPU_PASS_POST, GPU_PASS_GUI, GPU_PASS_COPY, GPU_PASS_COUNT, GPU_PASS_START = GPU_PASS_COUNT, GPU_PASS_IDLE };

#define DEBUG_RIGHT_LINES 11

#define DEBUG_LINE_LEN 64

#define DEBUG_LINE_STEP 10

#define DEBUG_MARGIN 2

/* Save files: one per seed under the SD card. Block edits and player state are stored; terrain regenerates from the seed. */
#define WORLD_DIRECTORY "sd:/wii-blocks"

#define WORLD_MAGIC 0x574c4b42u

/* Settings file: one byte per option in the order of the OPT_ enum. */
#define OPTIONS_FILE WORLD_DIRECTORY "/options.cfg"

/* Version 6 adds sections after the block edits. Version 5 has none. */
#define WORLD_VERSION 14u /* 14: block edits carry two byte ids. 13: stacks carry a name number. 12: doors keep their state in block data, their old ids went to new blocks; stacks carry enchantments. 11: the pumpkin and melon stems took ids, moving item ids up by two. 10: nine blocks (table, furnaces, chest, farmland, crops, bed) took ids, moving item ids up. 9: stacks carry a wear byte (older saves had padding there). 8: the fire block took an id, moving every item id up by one */
#define WORLD_VERSION_SETTINGS 5u

#define WORLD_MAX_EDITS (1u << 18)

#define MAX_SAVED_WORLDS 32

#define STATUS_MS 2000u

#define WORLD_VISIBLE_ROWS 5

#define MENU_MAX_SLOTS 32

#define MENU_LABEL_LEN 48

#define WORLD_NAME_CHARS 32

/* Game modes and difficulties are saved with each world. Only the names are used so far. */
enum { GAME_MODE_SURVIVAL, GAME_MODE_CREATIVE, GAME_MODE_ADVENTURE, GAME_MODE_COUNT };

enum { DIFFICULTY_PEACEFUL, DIFFICULTY_EASY, DIFFICULTY_NORMAL, DIFFICULTY_HARD, DIFFICULTY_COUNT };

typedef struct {
	u32 magic;
	u32 version;
	u32 seed;
	u32 edit_count;
	f32 player_x, player_y, player_z;
	f32 yaw, pitch;
	s32 selected_block;
} WorldFileHeader;

/* Written after the header in version 2 files. Version 1 files have none and load as survival on normal. */
typedef struct {
	u8 game_mode;
	u8 difficulty;
	u8 reserved[2];
} WorldSettings;

typedef struct {
	u32 seed;
	WorldSettings settings;
	char name[WORLD_NAME_CHARS + 1];
} SavedWorld;

/* Screens. The world only updates and renders while ui_screen is UI_GAME. */
enum { UI_GAME, UI_TITLE, UI_SELECT_WORLD, UI_CREATE_WORLD, UI_PAUSE, UI_CONTROLS, UI_OPTIONS, UI_SOUND_OPTIONS, UI_DEATH, UI_DEATH_QUIT, UI_ACHIEVEMENTS, UI_STATS, UI_CAMERA_OPTIONS };

/* Settings toggles on the options screen. Each one's work is skipped while it is off. */
enum {
	OPT_DEBUG_OVERLAY, OPT_VIEW_BOBBING, OPT_SPRINT_FOV, OPT_CLOUDS, OPT_TARGET_OUTLINE, OPT_BREAK_OVERLAY, OPT_ENTITY_BOB, OPT_COUNT
};

/* A button uses the wide sheet, a globe the round icon, and a list the saved world rows. */
enum { SLOT_BUTTON, SLOT_GLOBE, SLOT_LIST, SLOT_DISABLED, SLOT_FIELD }; /* disabled: a greyed button the cursor passes over */

enum {
	ACT_NONE, ACT_SINGLEPLAYER, ACT_UNAVAILABLE, ACT_QUIT, ACT_PLAY_WORLD, ACT_OPEN_CREATE, ACT_TO_TITLE, ACT_TO_SELECT,
	ACT_NAME_FIELD, ACT_SEED_FIELD, ACT_MORE_OPTIONS, ACT_GAME_MODE, ACT_DIFFICULTY, ACT_CREATE_NOW, ACT_RESUME, ACT_SAVE_GAME, ACT_SAVE_QUIT,
	ACT_OPEN_CONTROLS, ACT_CONTROLS_TAB, ACT_CONTROLS_DONE, ACT_DELETE_WORLD, ACT_BIOME_PRESET,
	ACT_OPEN_OPTIONS, ACT_OPTION_TOGGLE, ACT_SPECTATOR_TOGGLE, ACT_BRIGHTNESS, ACT_FULLBRIGHT_TOGGLE, ACT_SNEAK_TOGGLE, ACT_VIEW_CYCLE, ACT_OPEN_ACHIEVEMENTS, ACT_OPEN_STATS, ACT_OPTIONS_DONE,
	ACT_OPEN_SOUND_OPTIONS, ACT_SOUND_VOLUME, ACT_SOUND_OPTIONS_DONE, ACT_RESPAWN, ACT_DEATH_TITLE, ACT_DEATH_QUIT,
	ACT_OPEN_CAMERA_OPTIONS, ACT_LOOK_SPEED, ACT_VIEW_DISTANCE, ACT_DISTANT_LAND
};

/* Menu colours. Named apart from the libogc COLOR_ macros. */
#define MENU_WHITE ((GXColor){ 255, 255, 255, 255 })

#define MENU_TEXT ((GXColor){ 224, 224, 224, 255 })

#define MENU_TEXT_HOVER ((GXColor){ 255, 255, 160, 255 })

#define MENU_YELLOW ((GXColor){ 255, 255, 0, 255 })

#define MENU_DIRT_TINT ((GXColor){ 64, 64, 64, 255 })

#define MENU_LIST_SHADE ((GXColor){ 0, 0, 0, 110 })

/* Button and globe positions inside the 200 x 100 widget crop. */
#define WIDGET_SHEET_W 200.0f

#define WIDGET_SHEET_H 100.0f

#define WIDGET_NORMAL_V 20.0f
#define WIDGET_DISABLED_V 0.0f
#define MENU_TEXT_DISABLED ((GXColor){ 160, 160, 160, 255 })

#define WIDGET_HOVER_V 40.0f

#define WIDGET_GLOBE_V 60.0f

#define WIDGET_GLOBE_HOVER_V 80.0f

#define PANORAMA_TICK_MS 50.0f /* Vanilla runs 20 menu ticks per second */

#define PANORAMA_YAW_DEG_PER_TICK 0.1f /* Steady turn, one full circle every 180 seconds */

#define PANORAMA_PITCH_BASE_DEG 20.0f /* Pitch wobbles between -5 and 45 degrees */

#define PANORAMA_PITCH_AMP_DEG 1.0f

#define PANORAMA_PITCH_PERIOD_TICKS 400.0f

#define PANORAMA_FACE_PX 256 /* Square tile of each panorama face */

#define PANORAMA_ATLAS_W (3 * PANORAMA_FACE_PX)

#define PANORAMA_ATLAS_H (2 * PANORAMA_FACE_PX)

#define PANORAMA_FOV 120.0f /* Vanilla skybox field of view on a square view */

#define PANORAMA_CROP_PX 240.0f /* Central part of the square view that reaches the screen */

#define PANORAMA_NEAR 0.05f

#define PANORAMA_FAR 10.0f

#define PANORAMA_BLUR_TEXELS 1.0f /* Vertical shift of each blur pass, in texels of the square view */

#define LOGO_SHEET_W 312.0f

#define LOGO_SHEET_H 50.0f

#define LOGO_CONTENT_W 310.0f

#define LOGO_WIDTH_RATIO 0.9f /* Logo width as a share of the menu width */

#define LOGO_OFFSET_X 13.0f /* Horizontal logo shift in GUI units; positive moves right */

typedef struct {
	f32 x, y, w, h;
	int row, col, value;
	u8 kind, action;
	char label[MENU_LABEL_LEN];
} MenuSlot;

/* Menu art is held in RAM only while a menu is open. */
#define MENU_ASSET_COUNT 6

#define SPLASH_COUNT (sizeof(splash_texts) / sizeof(splash_texts[0]))

/* Heart and food icons in icons.png: empty container, half and full, as in vanilla. */
#define HUD_ICONS_SIZE 256.0f

#define HUD_ICON_SIZE 9.0f

#define HUD_ICON_STEP 8.0f

#define HUD_ICON_COUNT 10

#define HUD_HEART_V 0.0f

#define HUD_FOOD_V 27.0f

#define HUD_ICON_EMPTY_U 16.0f

#define HUD_ICON_HALF_U 61.0f

#define HUD_ICON_FULL_U 52.0f

#define HUD_WIDGETS_SIZE 256.0f

#define HUD_HOTBAR_W 182.0f

#define HUD_HOTBAR_H 22.0f

#define HUD_SLOT_STEP 20.0f

#define HUD_SELECT_SIZE 24.0f

#define HUD_ITEM_SIZE 16.0f

#define HUD_XP_BAR_W 182.0f

#define HUD_XP_BAR_H 5.0f

#define HUD_XP_EMPTY_V 64.0f

#define HUD_XP_FULL_V 69.0f

#define HUD_XP_GAP 7.0f /* XP bar top sits this far above the hotbar */
