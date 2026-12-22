#pragma once
/* Box models for non-cube blocks, in 1/16 block units. Included by blocks.c only. */

/* Standing torch: the vanilla selection box (0.4..0.6 wide, 0.6 tall). It is only used for picking and counting: the mesher draws the real shape, see emit_torch. */
static const ModelBox torch_standing_model[1] = {
	{ {6, 0, 6}, {10, 10, 10}, {TORCH_TILE, TORCH_TILE, TORCH_TILE} },
};

/* Wall torch selection box on a north wall (vanilla 0.35..0.65 wide, 0.2..0.8 high, 0.3 deep). Wall variants rotate this box (see model_bounds). */
static const ModelBox torch_wall_model[1] = {
	{ {6, 3, 0}, {10, 13, 5}, {TORCH_TILE, TORCH_TILE, TORCH_TILE} },
};

/* Cactus: 14x16x14 column at native texture scale. Sides sample texels 1..15, top texels 1..15. */
static const ModelBox cactus_model[1] = {
	{ {1, 0, 1}, {15, 16, 15}, {CACTUS_TOP_TILE, CACTUS_SIDE_TILE, CACTUS_BOTTOM_TILE} },
};

/* Anvil, vanilla renderBlockAnvilOrient: base 12x4x12, step 8x1x10, waist 4x5x8 and a 10x6x16 top whose top face uses the anvil top tile. This form runs along Z; the X form follows. */
static const ModelBox anvil_model[4] = {
	{ {2, 0, 2}, {14, 4, 14}, {ANVIL_BASE_TILE, ANVIL_BASE_TILE, ANVIL_BASE_TILE} },
	{ {4, 4, 3}, {12, 5, 13}, {ANVIL_BASE_TILE, ANVIL_BASE_TILE, ANVIL_BASE_TILE} },
	{ {6, 5, 4}, {10, 10, 12}, {ANVIL_BASE_TILE, ANVIL_BASE_TILE, ANVIL_BASE_TILE} },
	{ {3, 10, 0}, {13, 16, 16}, {ANVIL_TOP_TILE, ANVIL_BASE_TILE, ANVIL_BASE_TILE} },
};

static const ModelBox anvil_x_model[4] = {
	{ {2, 0, 2}, {14, 4, 14}, {ANVIL_BASE_TILE, ANVIL_BASE_TILE, ANVIL_BASE_TILE} },
	{ {3, 4, 4}, {13, 5, 12}, {ANVIL_BASE_TILE, ANVIL_BASE_TILE, ANVIL_BASE_TILE} },
	{ {4, 5, 6}, {12, 10, 10}, {ANVIL_BASE_TILE, ANVIL_BASE_TILE, ANVIL_BASE_TILE} },
	{ {0, 10, 3}, {16, 16, 13}, {ANVIL_TOP_TILE, ANVIL_BASE_TILE, ANVIL_BASE_TILE}, 0, 1 },
};

/* Bottom stone slab: half a cell. */
static const ModelBox stone_slab_model[1] = {
	{ {0, 0, 0}, {16, 8, 16}, {STONE_SLAB_TOP_TILE, STONE_SLAB_SIDE_TILE, STONE_SLAB_TOP_TILE} },
};

/* Top stone slab: the upper half of a cell. */
static const ModelBox stone_slab_top_model[1] = {
	{ {0, 8, 0}, {16, 16, 16}, {STONE_SLAB_TOP_TILE, STONE_SLAB_SIDE_TILE, STONE_SLAB_TOP_TILE} },
};

/* Box helpers for the shape families below. Tiles are top, side, bottom. */
#define MODEL_BOX3(x0, y0, z0, x1, y1, z1, t, s, b) { {x0, y0, z0}, {x1, y1, z1}, {t, s, b} }
#define MODEL_BOX(x0, y0, z0, x1, y1, z1, t) MODEL_BOX3(x0, y0, z0, x1, y1, z1, t, t, t)
#define MODEL_BOX_MIRROR(x0, y0, z0, x1, y1, z1, t, m) { {x0, y0, z0}, {x1, y1, z1}, {t, t, t}, m }

/* Slab kind: bottom half and top half, each one box. Each kind has its own tiles, so its own models. */
#define SLAB_MODELS(name, t, s, b) \
	static const ModelBox name##_slab_model[1] = { MODEL_BOX3(0, 0, 0, 16, 8, 16, t, s, b) }; \
	static const ModelBox name##_slab_top_model[1] = { MODEL_BOX3(0, 8, 0, 16, 16, 16, t, s, b) };

/* Stairs kind: eight variants indexed facing * 2 + top, with facing 0 west, 1 east, 2 north, 3 south (the high side).
 * Each variant is a full slab half and a step box in the high half on that side. */
#define STAIR_MODELS(name, t, s, b) \
	static const ModelBox name##_stairs_model[8][2] = { \
		{ MODEL_BOX3(0, 0, 0, 16, 8, 16, t, s, b), MODEL_BOX3(0, 8, 0, 8, 16, 16, t, s, b) }, \
		{ MODEL_BOX3(0, 8, 0, 16, 16, 16, t, s, b), MODEL_BOX3(0, 0, 0, 8, 8, 16, t, s, b) }, \
		{ MODEL_BOX3(0, 0, 0, 16, 8, 16, t, s, b), MODEL_BOX3(8, 8, 0, 16, 16, 16, t, s, b) }, \
		{ MODEL_BOX3(0, 8, 0, 16, 16, 16, t, s, b), MODEL_BOX3(8, 0, 0, 16, 8, 16, t, s, b) }, \
		{ MODEL_BOX3(0, 0, 0, 16, 8, 16, t, s, b), MODEL_BOX3(0, 8, 0, 16, 16, 8, t, s, b) }, \
		{ MODEL_BOX3(0, 8, 0, 16, 16, 16, t, s, b), MODEL_BOX3(0, 0, 0, 16, 8, 8, t, s, b) }, \
		{ MODEL_BOX3(0, 0, 0, 16, 8, 16, t, s, b), MODEL_BOX3(0, 8, 8, 16, 16, 16, t, s, b) }, \
		{ MODEL_BOX3(0, 8, 0, 16, 16, 16, t, s, b), MODEL_BOX3(0, 0, 8, 16, 8, 16, t, s, b) } \
	};

SLAB_MODELS(oak, PLANKS_OAK_TILE, PLANKS_OAK_TILE, PLANKS_OAK_TILE)
SLAB_MODELS(spruce, PLANKS_SPRUCE_TILE, PLANKS_SPRUCE_TILE, PLANKS_SPRUCE_TILE)
SLAB_MODELS(birch, PLANKS_BIRCH_TILE, PLANKS_BIRCH_TILE, PLANKS_BIRCH_TILE)
SLAB_MODELS(jungle, PLANKS_JUNGLE_TILE, PLANKS_JUNGLE_TILE, PLANKS_JUNGLE_TILE)
SLAB_MODELS(acacia, PLANKS_ACACIA_TILE, PLANKS_ACACIA_TILE, PLANKS_ACACIA_TILE)
SLAB_MODELS(dark_oak, PLANKS_DARK_OAK_TILE, PLANKS_DARK_OAK_TILE, PLANKS_DARK_OAK_TILE)
SLAB_MODELS(cobble, COBBLESTONE_TILE, COBBLESTONE_TILE, COBBLESTONE_TILE)
SLAB_MODELS(sandstone, SANDSTONE_TOP_TILE, SANDSTONE_SIDE_TILE, SANDSTONE_BOTTOM_TILE)
SLAB_MODELS(brick, BRICK_TILE, BRICK_TILE, BRICK_TILE)

STAIR_MODELS(oak, PLANKS_OAK_TILE, PLANKS_OAK_TILE, PLANKS_OAK_TILE)
STAIR_MODELS(cobble, COBBLESTONE_TILE, COBBLESTONE_TILE, COBBLESTONE_TILE)
STAIR_MODELS(sandstone, SANDSTONE_TOP_TILE, SANDSTONE_SIDE_TILE, SANDSTONE_BOTTOM_TILE)
STAIR_MODELS(brick, BRICK_TILE, BRICK_TILE, BRICK_TILE)

/* Fence post: centre 4x16x4 column. Rails are added per connecting side by model_boxes. */
static const ModelBox fence_post_model[1] = {
	MODEL_BOX(6, 0, 6, 10, 16, 10, PLANKS_OAK_TILE),
};

/* Fence rails, two per side, indexed by side: 0 west, 1 east, 2 north, 3 south. */
static const ModelBox fence_rail_model[4][2] = {
	{ MODEL_BOX(0, 6, 7, 6, 9, 9, PLANKS_OAK_TILE), MODEL_BOX(0, 12, 7, 6, 15, 9, PLANKS_OAK_TILE) },
	{ MODEL_BOX(10, 6, 7, 16, 9, 9, PLANKS_OAK_TILE), MODEL_BOX(10, 12, 7, 16, 15, 9, PLANKS_OAK_TILE) },
	{ MODEL_BOX(7, 6, 0, 9, 9, 6, PLANKS_OAK_TILE), MODEL_BOX(7, 12, 0, 9, 15, 6, PLANKS_OAK_TILE) },
	{ MODEL_BOX(7, 6, 10, 9, 9, 16, PLANKS_OAK_TILE), MODEL_BOX(7, 12, 10, 9, 15, 16, PLANKS_OAK_TILE) },
};

/* Oak door: one 3/16 plate per cell, indexed facing * 4 + open * 2 + upper (facing 0 west, 1 east, 2 north, 3 south). Open plates swing to the placer's left. Lower cells use the lower tile, upper cells the upper tile. The mirror mask flips the single face vanilla's BlockDoor.getIcon mirrors, so the grain never reads backwards. */
static const ModelBox oak_door_model[16][1] = {
	{ MODEL_BOX_MIRROR(0, 0, 0, 3, 16, 16, DOOR_WOOD_LOWER_TILE, 32) },
	{ MODEL_BOX_MIRROR(0, 0, 0, 3, 16, 16, DOOR_WOOD_UPPER_TILE, 32) },
	{ MODEL_BOX_MIRROR(0, 0, 0, 16, 16, 3, DOOR_WOOD_LOWER_TILE, 8) },
	{ MODEL_BOX_MIRROR(0, 0, 0, 16, 16, 3, DOOR_WOOD_UPPER_TILE, 8) },
	{ MODEL_BOX_MIRROR(13, 0, 0, 16, 16, 16, DOOR_WOOD_LOWER_TILE, 16) },
	{ MODEL_BOX_MIRROR(13, 0, 0, 16, 16, 16, DOOR_WOOD_UPPER_TILE, 16) },
	{ MODEL_BOX_MIRROR(0, 0, 13, 16, 16, 16, DOOR_WOOD_LOWER_TILE, 4) },
	{ MODEL_BOX_MIRROR(0, 0, 13, 16, 16, 16, DOOR_WOOD_UPPER_TILE, 4) },
	{ MODEL_BOX_MIRROR(0, 0, 0, 16, 16, 3, DOOR_WOOD_LOWER_TILE, 4) },
	{ MODEL_BOX_MIRROR(0, 0, 0, 16, 16, 3, DOOR_WOOD_UPPER_TILE, 4) },
	{ MODEL_BOX_MIRROR(13, 0, 0, 16, 16, 16, DOOR_WOOD_LOWER_TILE, 32) },
	{ MODEL_BOX_MIRROR(13, 0, 0, 16, 16, 16, DOOR_WOOD_UPPER_TILE, 32) },
	{ MODEL_BOX_MIRROR(0, 0, 13, 16, 16, 16, DOOR_WOOD_LOWER_TILE, 8) },
	{ MODEL_BOX_MIRROR(0, 0, 13, 16, 16, 16, DOOR_WOOD_UPPER_TILE, 8) },
	{ MODEL_BOX_MIRROR(0, 0, 0, 3, 16, 16, DOOR_WOOD_LOWER_TILE, 16) },
	{ MODEL_BOX_MIRROR(0, 0, 0, 3, 16, 16, DOOR_WOOD_UPPER_TILE, 16) },
};

/* Crafting table: planks under it, the tool faces toward the north and the west (vanilla BlockWorkbench icons). */
static const ModelBox crafting_table_model[1] = {
	{ {0, 0, 0}, {16, 16, 16}, {CRAFTING_TABLE_TOP_TILE, CRAFTING_TABLE_SIDE_TILE, PLANKS_OAK_TILE}, 0, 0, (1u << 3) | (1u << 4), CRAFTING_TABLE_FRONT_TILE },
};

/* Furnaces and chests turn their front to the player, see model_boxes. The model faces south. */
static const ModelBox furnace_model[1] = {
	{ {0, 0, 0}, {16, 16, 16}, {FURNACE_TOP_TILE, FURNACE_SIDE_TILE, FURNACE_TOP_TILE}, 0, 0, 1u << 2, FURNACE_FRONT_TILE },
};

static const ModelBox furnace_lit_model[1] = {
	{ {0, 0, 0}, {16, 16, 16}, {FURNACE_TOP_TILE, FURNACE_SIDE_TILE, FURNACE_TOP_TILE}, 0, 0, 1u << 2, FURNACE_FRONT_ON_TILE },
};

/* Chest: 14 wide and 14 tall, as vanilla's model. */
static const ModelBox chest_model[2] = {
	{ {1, 0, 1}, {15, 14, 15}, {CHEST_TOP_TILE, CHEST_SIDE_TILE, CHEST_BOTTOM_TILE}, (1u << 3) | (1u << 5), 0, 0, 0, CHEST_PART_BODY, 2 },
	/* the latch on the front, 2 wide, 4 tall and 1 deep, as vanilla's model has it */
	{ {7, 7, 15}, {9, 11, 16}, {CHEST_LATCH_TILE, CHEST_LATCH_TILE, CHEST_LATCH_TILE}, (1u << 3) | (1u << 5), 0, 0, 0, CHEST_PART_LATCH, 2 },
};

/* Farmland is 15/16 high. Its top tile follows the moisture, see model_boxes. */
static const ModelBox farmland_model[1] = {
	{ {0, 0, 0}, {16, 15, 16}, {FARMLAND_DRY_TILE, DIRT_TILE, DIRT_TILE} },
};

/* Bed half, 9/16 high. The tiles, flips and end face follow the facing and the half, see model_boxes. */
static const ModelBox bed_model[2] = {
	{ {0, 3, 0}, {16, 9, 16}, {BED_FEET_TOP_TILE, BED_FEET_SIDE_TILE, PLANKS_OAK_TILE} },
	{ {0, 0, 0}, {16, 3, 16}, {BED_EMPTY_TILE, BED_FEET_SIDE_TILE, BED_EMPTY_TILE} },
};

/* Crops pick like a quarter block. The mesher draws the planes, see emit_crop. */
static const ModelBox crop_model[1] = {
	{ {0, 0, 0}, {16, 4, 16}, {WHEAT_TILE, WHEAT_TILE, WHEAT_TILE} },
};

/* Glass pane: the middle post, then the arm toward each side (west, east, north, south) that model_boxes adds for every link. Thin edges take the pane edge tile. */
static const ModelBox pane_model[1] = { MODEL_BOX3(7, 0, 7, 9, 16, 9, GLASS_PANE_TOP_TILE, GLASS_TILE, GLASS_PANE_TOP_TILE) };
static const ModelBox pane_arm_model[4] = {
	MODEL_BOX3(0, 0, 7, 7, 16, 9, GLASS_PANE_TOP_TILE, GLASS_TILE, GLASS_PANE_TOP_TILE),
	MODEL_BOX3(9, 0, 7, 16, 16, 9, GLASS_PANE_TOP_TILE, GLASS_TILE, GLASS_PANE_TOP_TILE),
	MODEL_BOX3(7, 0, 0, 9, 16, 7, GLASS_PANE_TOP_TILE, GLASS_TILE, GLASS_PANE_TOP_TILE),
	MODEL_BOX3(7, 0, 9, 9, 16, 16, GLASS_PANE_TOP_TILE, GLASS_TILE, GLASS_PANE_TOP_TILE),
};
/* The closed bottom trapdoor; model_boxes moves it for the other states. */
static const ModelBox trapdoor_model[1] = { MODEL_BOX(0, 0, 0, 16, 3, 16, TRAPDOOR_TILE) };
/* Fence gate: the two posts of a gate that spans x; the rest is built by model_boxes. */
static const ModelBox gate_model[2] = { MODEL_BOX(0, 5, 7, 2, 16, 9, PLANKS_OAK_TILE), MODEL_BOX(14, 5, 7, 16, 16, 9, PLANKS_OAK_TILE) };
static const ModelBox button_model[1] = { MODEL_BOX(0, 6, 5, 2, 10, 11, STONE_TILE) };
/* Signs are drawn each frame with their text; these boxes are only what the crosshair outlines. */
static const ModelBox sign_post_model[1] = { MODEL_BOX(4, 0, 4, 12, 16, 12, PLANKS_OAK_TILE) };
static const ModelBox sign_wall_model[1] = { MODEL_BOX(0, 4, 0, 2, 12, 16, PLANKS_OAK_TILE) };
static const ModelBox enchanting_model[1] = { MODEL_BOX3(0, 0, 0, 16, 12, 16, ENCHANT_TOP_TILE, ENCHANT_SIDE_TILE, ENCHANT_BOTTOM_TILE) };
static const ModelBox brewing_model[4] = {
	MODEL_BOX(7, 0, 7, 9, 14, 9, BREWING_STAND_TILE),
	MODEL_BOX(9, 0, 5, 15, 2, 11, BREWING_BASE_TILE),
	MODEL_BOX(2, 0, 1, 8, 2, 7, BREWING_BASE_TILE),
	MODEL_BOX(2, 0, 9, 8, 2, 15, BREWING_BASE_TILE),
};
