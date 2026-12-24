#include "decor.h"
#include "redstone.h"
#include "blocks.h"
#include "blockdata.h"
#include "world.h"
#include <string.h>

/* Block table, one entry per block and item, in block_list.h order. Unset fields are zero. */
#define BDEF(...) { __VA_ARGS__ }
#define BLOCK_ENTRY(id, def) [BLOCK_##id] = def,

#include "block_models.h"

const BlockDef block_defs[BLOCK_COUNT] = {
#include "block_list.h"
};

/* One spare entry keeps the array from being empty. */
const BlockDef block2_defs[BLOCK2_COUNT + 1] = {
#undef BLOCK_ENTRY
#define BLOCK_ENTRY(id, def) [BLOCK_##id - BLOCK2_FIRST] = def,
#include "block2_list.h"
};

#undef BLOCK_ENTRY
#undef BDEF

/* Source id of each fluid kind. Flow levels follow the source in table order. */
static const u8 fluid_source_block[FLUID_COUNT] = {
	[FLUID_WATER] = BLOCK_WATER_SOURCE,
	[FLUID_LAVA] = BLOCK_LAVA_SOURCE,
};

const BlockId pot_plants[POT_PLANT_COUNT] = {
	BLOCK_ROSE, BLOCK_DANDELION, BLOCK_BLUE_ORCHID, BLOCK_ALLIUM, BLOCK_HOUSTONIA, BLOCK_RED_TULIP, BLOCK_ORANGE_TULIP, BLOCK_WHITE_TULIP, BLOCK_PINK_TULIP, BLOCK_OXEYE_DAISY,
	BLOCK_OAK_SAPLING, BLOCK_SPRUCE_SAPLING, BLOCK_BIRCH_SAPLING, BLOCK_JUNGLE_SAPLING, BLOCK_DARK_OAK_SAPLING, BLOCK_ACACIA_SAPLING, BLOCK_DEAD_BUSH, BLOCK_BROWN_MUSHROOM, BLOCK_RED_MUSHROOM
};

int fluid_source(int kind) { return fluid_source_block[kind]; }

/* How easily fire takes a block: Blocks.fire.setFireInfo(block, encouragement, flammability) of 1.7.10. Returns the flammability, 0 when the block does not burn, and the encouragement through the pointer. */
int block_fire_info(int block, int *encouragement)
{
	int enc = 0, flam = 0;
	if (block >= BLOCK_SPRUCE_STAIRS && block <= BLOCK_DARK_OAK_STAIRS_SOUTH_TOP) { enc = 5; flam = 20; }
	else if (block >= BLOCK_WHITE_CARPET && block <= BLOCK_BLACK_CARPET) { enc = 60; flam = 20; }
	else if (is_double_plant(block)) { enc = 60; flam = 100; }
	/* 1.7.10 leaves these out: acacia and dark oak stairs, gates and dead bushes do not burn */
	if (block >= BLOCK_ACACIA_STAIRS && block <= BLOCK_DARK_OAK_STAIRS_SOUTH_TOP) enc = flam = 0;
	switch (block) {
	case BLOCK_LOG: case BLOCK_BIRCH_LOG: case BLOCK_SPRUCE_LOG: case BLOCK_JUNGLE_LOG: case BLOCK_ACACIA_LOG: case BLOCK_DARK_OAK_LOG:
		enc = 5; flam = 5; break;
	case BLOCK_LEAVES: case BLOCK_BIRCH_LEAVES: case BLOCK_SPRUCE_LEAVES: case BLOCK_JUNGLE_LEAVES: case BLOCK_ACACIA_LEAVES: case BLOCK_DARK_OAK_LEAVES:
		enc = 30; flam = 60; break;
	case BLOCK_OAK_PLANKS: case BLOCK_SPRUCE_PLANKS: case BLOCK_BIRCH_PLANKS: case BLOCK_JUNGLE_PLANKS: case BLOCK_ACACIA_PLANKS: case BLOCK_DARK_OAK_PLANKS:
	case BLOCK_OAK_FENCE:
		enc = 5; flam = 20; break;
	case BLOCK_BOOKSHELF: enc = 30; flam = 20; break;
	case BLOCK_HAY_BLOCK: enc = 60; flam = 20; break;
	case BLOCK_COAL_BLOCK: enc = 5; flam = 5; break;
	case BLOCK_TNT: enc = 15; flam = 100; break;
	case BLOCK_TALL_GRASS: case BLOCK_FERN: enc = 60; flam = 100; break;
	default:
		if (block >= BLOCK_OAK_SLAB && block <= BLOCK_DARK_OAK_SLAB_TOP) { enc = 5; flam = 20; }
		else if (block >= BLOCK_OAK_STAIRS && block <= BLOCK_OAK_STAIRS_SOUTH_TOP) { enc = 5; flam = 20; }
		else if (is_vine(block)) { enc = 15; flam = 100; }
		else if (block == BLOCK_ROSE || block == BLOCK_DANDELION || (block >= BLOCK_BLUE_ORCHID && block <= BLOCK_OXEYE_DAISY)) { enc = 60; flam = 100; }
		else if (block >= BLOCK_WHITE_WOOL && block <= BLOCK_BLACK_WOOL) { enc = 30; flam = 60; }
		break;
	}
	if (encouragement) *encouragement = enc;
	return flam;
}

int block_flammable(int block) { return block_fire_info(block, 0) > 0; }

int is_plant(int block) { return (block_def(block)->flags & BF_PLANT) != 0; }

/* Ground under a plant cell. Cacti and cane also stack on their own kind. */
int plant_ground_ok(int block, int ground)
{
	switch (block) {
	case BLOCK_TALL_GRASS: case BLOCK_FERN:
		return ground == BLOCK_GRASS || ground == BLOCK_SNOWY_GRASS;
	case BLOCK_ROSE: case BLOCK_DANDELION: case BLOCK_BLUE_ORCHID: case BLOCK_ALLIUM:
	case BLOCK_HOUSTONIA: case BLOCK_RED_TULIP: case BLOCK_ORANGE_TULIP: case BLOCK_WHITE_TULIP: case BLOCK_PINK_TULIP: case BLOCK_OXEYE_DAISY:
	case BLOCK_PUMPKIN: case BLOCK_MELON:
		return ground == BLOCK_GRASS;
	case BLOCK_SUNFLOWER: case BLOCK_LILAC: case BLOCK_DOUBLE_TALLGRASS: case BLOCK_LARGE_FERN: case BLOCK_ROSE_BUSH: case BLOCK_PEONY:
		return ground == BLOCK_GRASS || ground == BLOCK_SNOWY_GRASS || ground == BLOCK_DIRT;
	case BLOCK_SUNFLOWER_TOP: case BLOCK_LILAC_TOP: case BLOCK_DOUBLE_TALLGRASS_TOP: case BLOCK_LARGE_FERN_TOP: case BLOCK_ROSE_BUSH_TOP: case BLOCK_PEONY_TOP:
		return ground == block - 1;
	case BLOCK_COBWEB:
		return 1;
	case BLOCK_ACACIA_SAPLING: case BLOCK_OAK_SAPLING: case BLOCK_SPRUCE_SAPLING: case BLOCK_BIRCH_SAPLING: case BLOCK_JUNGLE_SAPLING: case BLOCK_DARK_OAK_SAPLING:
	case BLOCK_RED_MUSHROOM: case BLOCK_BROWN_MUSHROOM:
		return ground == BLOCK_GRASS || ground == BLOCK_PODZOL || ground == BLOCK_MYCELIUM;
	case BLOCK_DEAD_BUSH:
		return ground == BLOCK_SAND || ground == BLOCK_RED_SAND;
	case BLOCK_WHEAT: case BLOCK_CARROTS: case BLOCK_POTATOES: case BLOCK_PUMPKIN_STEM: case BLOCK_MELON_STEM:
		return ground == BLOCK_FARMLAND;
	case BLOCK_NETHER_WART_CROP:
		return ground == BLOCK_SOUL_SAND;
	case BLOCK_CACTUS:
		return ground == BLOCK_SAND || ground == BLOCK_RED_SAND || ground == BLOCK_CACTUS;
	case BLOCK_SUGAR_CANE:
		return is_solid(ground) || ground == BLOCK_SUGAR_CANE;
	default:
		return is_solid(ground);
	}
}

/* BlockBush.canPlaceBlockOn and its children: the ground a plant set down by hand takes, and holds on to. Wider than what the generator plants on. */
int plant_ground_holds(int block, int ground)
{
	switch (block) {
	case BLOCK_TALL_GRASS: case BLOCK_FERN: case BLOCK_ROSE: case BLOCK_DANDELION: case BLOCK_BLUE_ORCHID: case BLOCK_ALLIUM:
	case BLOCK_HOUSTONIA: case BLOCK_RED_TULIP: case BLOCK_ORANGE_TULIP: case BLOCK_WHITE_TULIP: case BLOCK_PINK_TULIP: case BLOCK_OXEYE_DAISY:
	case BLOCK_SUNFLOWER: case BLOCK_LILAC: case BLOCK_DOUBLE_TALLGRASS: case BLOCK_LARGE_FERN: case BLOCK_ROSE_BUSH: case BLOCK_PEONY:
	case BLOCK_ACACIA_SAPLING: case BLOCK_OAK_SAPLING: case BLOCK_SPRUCE_SAPLING: case BLOCK_BIRCH_SAPLING: case BLOCK_JUNGLE_SAPLING: case BLOCK_DARK_OAK_SAPLING:
		return ground == BLOCK_GRASS || ground == BLOCK_SNOWY_GRASS || ground == BLOCK_DIRT || ground == BLOCK_PODZOL || ground == BLOCK_FARMLAND;
	case BLOCK_RED_MUSHROOM: case BLOCK_BROWN_MUSHROOM:
		return is_opaque(ground);
	case BLOCK_DEAD_BUSH:
		return ground == BLOCK_SAND || ground == BLOCK_RED_SAND || ground == BLOCK_DIRT || ground == BLOCK_PODZOL || ground == BLOCK_TERRACOTTA || (ground >= BLOCK_WHITE_CLAY && ground <= BLOCK_BLACK_CLAY);
	case BLOCK_SUGAR_CANE:
		return ground == BLOCK_SUGAR_CANE || ground == BLOCK_GRASS || ground == BLOCK_SNOWY_GRASS || ground == BLOCK_DIRT || ground == BLOCK_PODZOL || ground == BLOCK_SAND || ground == BLOCK_RED_SAND;
	default:
		return plant_ground_ok(block, ground);
	}
}

int is_sprite(int block) { return (block_def(block)->flags & (BF_CROSS | BF_WALL | BF_WALL_ITEM | BF_FLAT)) != 0; }

int is_climbable(int block) { return (block_def(block)->flags & BF_CLIMB) != 0; }

int is_vine(int block) { return (block_def(block)->flags & BF_VINE) != 0; }

/* Quarter turns that turn a wall sprite's north-wall box to face its wall, indexed by wall side. */
static const u8 wall_turns[4] = { 3, 1, 0, 2 };

/* Bounds of one model box in block units. Wall sprites rotate the box about the cell centre. */
void model_bounds(int block, const ModelBox *box, f32 lo[3], f32 hi[3])
{
	int turns = is_wall_sprite(block) ? wall_turns[wall_side(block)] : 0;
	int xs[4] = { box->min[0], box->min[0], box->max[0], box->max[0] };
	int zs[4] = { box->min[2], box->max[2], box->min[2], box->max[2] };
	int i, t, min_x, max_x, min_z, max_z;
	for (t = 0; t < turns; ++t) {
		for (i = 0; i < 4; ++i) {
			int x = xs[i];
			xs[i] = 16 - zs[i];
			zs[i] = x;
		}
	}
	min_x = max_x = xs[0];
	min_z = max_z = zs[0];
	for (i = 1; i < 4; ++i) {
		if (xs[i] < min_x) min_x = xs[i];
		if (xs[i] > max_x) max_x = xs[i];
		if (zs[i] < min_z) min_z = zs[i];
		if (zs[i] > max_z) max_z = zs[i];
	}
	lo[0] = min_x / 16.0f; hi[0] = max_x / 16.0f;
	lo[1] = box->min[1] / 16.0f; hi[1] = box->max[1] / 16.0f;
	lo[2] = min_z / 16.0f; hi[2] = max_z / 16.0f;
}

/* Corners of each box face as lo (0) or hi (1) picks per axis, in the order of box_face_tc. Faces: top, bottom, +z, -z, -x, +x. */
const u8 box_face_corners[6][4][3] = {
	{{0,1,0},{0,1,1},{1,1,1},{1,1,0}}, {{0,0,1},{0,0,0},{1,0,0},{1,0,1}},
	{{0,0,1},{1,0,1},{1,1,1},{0,1,1}}, {{1,0,0},{0,0,0},{0,1,0},{1,1,0}},
	{{0,0,0},{0,0,1},{0,1,1},{0,1,0}}, {{1,0,1},{1,0,0},{1,1,0},{1,1,1}}
};

/* Texture coordinates of each corner of a box face, 0 or 1 across the face. */
const u8 box_face_tc[6][4][2] = {
	{{0,0},{0,1},{1,1},{1,0}}, {{0,0},{0,1},{1,1},{1,0}},
	{{0,1},{1,1},{1,0},{0,0}}, {{0,1},{1,1},{1,0},{0,0}},
	{{0,1},{1,1},{1,0},{0,0}}, {{0,1},{1,1},{1,0},{0,0}}
};

/* Box axis across each face's texture (s and t), and whether the texture runs against that axis. */
static const u8 face_s_axis[6] = { 0, 0, 0, 0, 2, 2 };
static const u8 face_t_axis[6] = { 2, 2, 1, 1, 1, 1 };
static const u8 face_t_flip[6] = { 0, 1, 1, 1, 1, 1 };

/* Texel range of a box face on its 16 texel tile, as RenderBlocks does it: the range of the box along the face's s axis, so a thin face shows the strip at its own position. st[0] and st[1] are the s texels at texcoord 0 and 1, st[2] and st[3] the t texels. lo and hi are in block units. Bit face of mirror swaps the s texels, which is the flipped icon BlockDoor hands to the faces it mirrors. */
void model_face_texels(const f32 lo[3], const f32 hi[3], int face, int mirror, f32 st[4])
{
	int a = face_s_axis[face], b = face_t_axis[face];
	if (mirror & 128) {
		/* a torch's picture, wherever the stick stands: the two columns in the middle, from the tip down */
		st[0] = 7.0f;
		st[1] = 9.0f;
		st[2] = face == 1 ? 13.0f : 6.0f;
		st[3] = st[2] + (face < 2 ? 2.0f : 16.0f * (hi[1] - lo[1]));
		return;
	}
	if (mirror & 64) {
		/* the whole tile on the face, whatever its size */
		int back = (mirror >> face) & 1;
		st[0] = back ? 16.0f : 0.0f;
		st[1] = back ? 0.0f : 16.0f;
		st[2] = 0.0f;
		st[3] = 16.0f;
		return;
	}
	if ((mirror >> face) & 1) {
		st[0] = 16.0f * hi[a];
		st[1] = 16.0f * lo[a];
	} else {
		st[0] = 16.0f * lo[a];
		st[1] = 16.0f * hi[a];
	}
	if (face_t_flip[face]) {
		st[2] = 16.0f * (1.0f - hi[b]);
		st[3] = 16.0f * (1.0f - lo[b]);
	} else {
		st[2] = 16.0f * lo[b];
		st[3] = 16.0f * hi[b];
	}
}

/* The sheet's art sits in each tile where a south facing box maps it, see tools/prepare_chest_tiles.py. Vanilla mirrors nothing on the back and right, so those two faces set ModelBox.flip to undo the block convention. */
int chest_face_tile(int part, int face)
{
	if (part == CHEST_PART_LATCH) return CHEST_LATCH_TILE;
	if (face == 0) return part == CHEST_PART_OPEN ? CHEST_INNER_TILE : CHEST_TOP_TILE;
	if (face == 1) return part == CHEST_PART_LID ? CHEST_LID_INNER_TILE : CHEST_BOTTOM_TILE;
	if (face == 2) return CHEST_FRONT_TILE;
	return face == 4 ? CHEST_SIDE_TILE : CHEST_BACK_TILE;
}

/* Turns the point and the face back to the south facing frame, so the texture turns with the chest as TileEntityChestRenderer rotates the whole model. */
int chest_texel(const ModelBox *box, int face, const f32 p[3], f32 *s, f32 *t)
{
	/* the model face seen on each world face, by facing (2 south, 3 north, 4 west, 5 east) */
	static const u8 local_face[4][6] = { { 0, 1, 2, 3, 4, 5 }, { 0, 1, 3, 2, 5, 4 }, { 0, 1, 5, 4, 2, 3 }, { 0, 1, 4, 5, 3, 2 } };
	f32 cx = p[0] - 0.5f, cz = p[2] - 0.5f, x = cx, z = cz;
	int f = local_face[box->turn - 2][face];
	if (box->turn == 3) { x = -cx; z = -cz; }
	else if (box->turn == 4) { x = cz; z = -cx; }
	else if (box->turn == 5) { x = -cz; z = cx; }
	x += 0.5f;
	z += 0.5f;
	*s = f >= 4 ? z : x;
	if (f == 3 || f == 5) *s = 1.0f - *s;
	*t = f == 0 ? z : (f == 1 ? 1.0f - z : 1.0f - p[1]);
	return chest_face_tile(box->chest, f);
}

int model_bound_boxes(int block, unsigned links, ModelBox *out)
{
	if (block == BLOCK_LEVER) return lever_bounds(links, out);
	if (block != BLOCK_CHEST && block != BLOCK_TRAPPED_CHEST) return model_boxes(block, links, out);
	model_boxes(block, links & 7u, out);
	return 1;
}

/* Stairs: the eight variants of a kind follow its item in facing * 2 + top order, and the other variants drop the item. Returns the item id, or -1 for other blocks. */
static int stair_base(int block)
{
	const BlockDef *def = block_def(block);
	if (def->model_count != 2) return -1;
	if (def->flags & BF_STAIRS) return block;
	if (def->drop && (block_def(def->drop)->flags & BF_STAIRS)) return def->drop;
	return -1;
}

static int is_stairs(int block) { return stair_base(block) >= 0; }

/* Corner shapes of a stairs block. */
enum { STAIR_STRAIGHT, STAIR_OUTER, STAIR_INNER };

/* Facing of a stairs block on the same half and a perpendicular axis, or -1. */
static int perpendicular_stair(int block, int facing, int top)
{
	int base = stair_base(block), index, other;
	if (base < 0) return -1;
	index = block - base;
	other = index >> 1;
	if ((index & 1) != top || (other >> 1) == (facing >> 1)) return -1;
	return other;
}

/* Corner shape from the stairs on the same half: a stairs block behind on a perpendicular axis makes an outer corner, one in front makes an inner corner. Bits 0..1 hold the shape, bits 2..3 the facing of that neighbour. */
static unsigned stair_links(int block, int x, int y, int z)
{
	int index = block - stair_base(block);
	int facing = index >> 1, top = index & 1;
	int other = perpendicular_stair(block_at(x + wall_dx[facing], y, z + wall_dz[facing]), facing, top);
	if (other >= 0) return STAIR_OUTER | ((unsigned)other << 2);
	other = perpendicular_stair(block_at(x - wall_dx[facing], y, z - wall_dz[facing]), facing, top);
	if (other >= 0) return STAIR_INNER | ((unsigned)other << 2);
	return STAIR_STRAIGHT;
}

/* Sign of the canonical +z side for each facing and world side (west, east, north, south): +1 if it maps there, -1 if the -z side does, 0 if parallel. */
static const int stair_side_sign[4][4] = {
	{ 0, 0, 1, -1 },
	{ 0, 0, -1, 1 },
	{ -1, 1, 0, 0 },
	{ 1, -1, 0, 0 },
};

/* One canonical stairs box (high side +x, bottom half, extra on the +z side) placed for a facing and half. mirror moves it to the -z side. */
static ModelBox stair_box(const u8 lo[3], const u8 hi[3], int facing, int top, int mirror, const u16 tile[3])
{
	int z0 = mirror ? 16 - hi[2] : lo[2], z1 = mirror ? 16 - lo[2] : hi[2];
	int y0 = top ? 16 - hi[1] : lo[1], y1 = top ? 16 - lo[1] : hi[1];
	int xs[4] = { lo[0], hi[0], lo[0], hi[0] };
	int zs[4] = { z0, z0, z1, z1 };
	int i, min_x, max_x, min_z, max_z;
	ModelBox box = { 0 }; /* every field: a stray faces pointer took the game down at a stair corner */
	for (i = 0; i < 4; ++i) {
		int rx = xs[i] - 8, rz = zs[i] - 8, t = 0;
		switch (facing) {
		case 0: rx = -rx; rz = -rz; break;
		case 2: t = rx; rx = rz; rz = -t; break;
		case 3: t = rx; rx = -rz; rz = t; break;
		default: break;
		}
		xs[i] = rx + 8;
		zs[i] = rz + 8;
	}
	min_x = max_x = xs[0];
	min_z = max_z = zs[0];
	for (i = 1; i < 4; ++i) {
		if (xs[i] < min_x) min_x = xs[i];
		if (xs[i] > max_x) max_x = xs[i];
		if (zs[i] < min_z) min_z = zs[i];
		if (zs[i] > max_z) max_z = zs[i];
	}
	box.min[0] = (u8)min_x; box.min[1] = (u8)y0; box.min[2] = (u8)min_z;
	box.max[0] = (u8)max_x; box.max[1] = (u8)y1; box.max[2] = (u8)max_z;
	box.tile[0] = tile[0]; box.tile[1] = tile[1]; box.tile[2] = tile[2];
	box.flip = 0;
	return box;
}

/* Boxes of a stairs block: the lower half and the straight step from the model, with the corner piece from links. */
static int stair_boxes(int block, unsigned links, ModelBox *out)
{
	static const u8 outer_lo[3] = { 8, 8, 8 }, outer_hi[3] = { 16, 16, 16 };
	static const u8 inner_lo[3] = { 0, 8, 8 }, inner_hi[3] = { 8, 16, 16 };
	const BlockDef *def = block_def(block);
	int index = block - stair_base(block), facing = index >> 1, top = index & 1;
	int shape = (int)(links & 3u), side = (int)((links >> 2) & 3u);
	int mirror = stair_side_sign[facing][side] < 0;
	out[0] = def->model[0];
	out[1] = def->model[1];
	if (shape == STAIR_OUTER) {
		out[1] = stair_box(outer_lo, outer_hi, facing, top, mirror, def->tile);
		return 2;
	}
	if (shape == STAIR_INNER) {
		out[2] = stair_box(inner_lo, inner_hi, facing, top, mirror, def->tile);
		return 3;
	}
	return 2;
}

static void set_box(ModelBox *box, int x0, int y0, int z0, int x1, int y1, int z1)
{
	box->min[0] = (u8)x0; box->min[1] = (u8)y0; box->min[2] = (u8)z0;
	box->max[0] = (u8)x1; box->max[1] = (u8)y1; box->max[2] = (u8)z1;
}

/* A slab of depth d against wall side s (0 west, 1 east, 2 north, 3 south), spanning a0 to a1 along the wall and y0 to y1. */
static void wall_box(ModelBox *box, int side, int d, int a0, int a1, int y0, int y1)
{
	if (side == 0) set_box(box, 0, y0, a0, d, y1, a1);
	else if (side == 1) set_box(box, 16 - d, y0, a0, 16, y1, a1);
	else if (side == 2) set_box(box, a0, y0, 0, a1, y1, d);
	else set_box(box, a0, y0, 16 - d, a1, y1, 16);
}

/* BlockFenceGate as RenderBlocks draws it: two posts, then the closed bars across the gap or the two leaves swung toward the facing. Built across x, then turned for a gate that spans z. */
static int gate_boxes(const BlockDef *def, unsigned data, ModelBox *out)
{
	static const u8 closed[5][6] = { {6,6,7,10,15,9}, {2,6,7,6,9,9}, {2,12,7,6,15,9}, {10,6,7,14,9,9}, {10,12,7,14,15,9} };
	static const u8 opened[6][6] = { {0,6,13,2,15,15}, {0,6,9,2,9,13}, {0,12,9,2,15,13}, {14,6,13,16,15,15}, {14,6,9,16,9,13}, {14,12,9,16,15,13} };
	int facing = (int)(data & 3u), open = (int)(data & 4u), count = open ? 8 : 7, i;
	out[0] = def->model[0];
	out[1] = def->model[1];
	for (i = 2; i < count; ++i) {
		const u8 *b = open ? opened[i - 2] : closed[i - 2];
		out[i] = def->model[0];
		set_box(&out[i], b[0], b[1], b[2], b[3], b[4], b[5]);
		if (open && !(facing & 1)) { out[i].min[2] = (u8)(16 - b[5]); out[i].max[2] = (u8)(16 - b[2]); }
	}
	if (facing < 2)
		for (i = 0; i < count; ++i) {
			u8 t = out[i].min[0]; out[i].min[0] = out[i].min[2]; out[i].min[2] = t;
			t = out[i].max[0]; out[i].max[0] = out[i].max[2]; out[i].max[2] = t;
		}
	return count;
}

/* Boxes of a model cell. Stairs take their corner from links. A fence is its post plus two rails for each linked side. Other models are fixed. */
int model_boxes(int block, unsigned links, ModelBox *out)
{
	const BlockDef *def = block_def(block);
	int count = def->model_count, i, side;
	if (redstone_is_part(block) && (count = redstone_boxes(block, links, out))) return count;
	if (block >= BLOCK_SKULL_BLOCK_CREEPER && block <= BLOCK_SKULL_BLOCK_ZOMBIE) return skull_boxes(block, links, out);
	count = def->model_count;
	if (is_stairs(block)) return stair_boxes(block, links, out);
	if (is_door(block)) {
		/* the data picks facing, open and half; iron swaps the two tiles */
		out[0] = def->model[links & 15u];
		if (block == BLOCK_IRON_DOOR) out[0].tile[0] = out[0].tile[1] = out[0].tile[2] = (links & 1u) ? DOOR_IRON_UPPER_TILE : DOOR_IRON_LOWER_TILE;
		return 1;
	}
	if (block == BLOCK_ANVIL || block == BLOCK_ANVIL_X) {
		/* the data holds the damage stage, which changes the top face */
		for (i = 0; i < count; ++i) {
			out[i] = def->model[i];
			if (links && out[i].tile[0] == ANVIL_TOP_TILE) out[i].tile[0] = (u8)(ANVIL_DAMAGED_TILE + (links > 1 ? 1 : 0));
		}
		return count;
	}
	if (block == BLOCK_TRAPDOOR) {
		out[0] = def->model[0];
		if (links & 4u) wall_box(&out[0], (int)(links & 3u), 3, 0, 16, 0, 16);
		else if (links & 8u) { out[0].min[1] = 13; out[0].max[1] = 16; }
		return 1;
	}
	if (block == BLOCK_FENCE_GATE) return gate_boxes(def, links, out);
	if (block == BLOCK_STONE_BUTTON) {
		out[0] = def->model[0];
		wall_box(&out[0], (int)(links & 3u), (links & 8u) ? 1 : 2, 5, 11, 6, 10);
		return 1;
	}
	if (block == BLOCK_SIGN_WALL) {
		out[0] = def->model[0];
		wall_box(&out[0], (int)(links & 3u), 2, 0, 16, 4, 13);
		return 1;
	}
	if (block == BLOCK_FURNACE || block == BLOCK_FURNACE_LIT) {
		out[0] = def->model[0];
		if (links >= 2 && links <= 5) out[0].front_mask = (u8)(1u << links); /* the facing, a face number */
		return 1;
	}
	if (block == BLOCK_CHEST || block == BLOCK_TRAPPED_CHEST) {
		/* the facing in the low bits and 8 while the lid is up. The model faces south: other facings turn the boxes about the middle of the block. */
		int dir = (int)(links & 7u), open = (int)((links >> 3) & 1u), n = open ? 1 : 2, i;
		out[0] = def->model[0];
		out[1] = def->model[1];
		if (open) {
			/* the lid is drawn apart, so the box stops where it hinges and shows the inside */
			out[0].max[1] = 10;
			out[0].chest = CHEST_PART_OPEN;
		}
		if (dir < 2 || dir > 5) dir = 2;
		for (i = 0; i < n; ++i) {
			int lo[3], hi[3];
			int k;
			for (k = 0; k < 3; ++k) { lo[k] = out[i].min[k]; hi[k] = out[i].max[k]; }
			if (dir == 3) {
				out[i].min[0] = 16 - hi[0]; out[i].max[0] = 16 - lo[0];
				out[i].min[2] = 16 - hi[2]; out[i].max[2] = 16 - lo[2];
			} else if (dir == 4) { /* (x, z) to (-z, x) */
				out[i].min[0] = 16 - hi[2]; out[i].max[0] = 16 - lo[2];
				out[i].min[2] = lo[0]; out[i].max[2] = hi[0];
			} else if (dir == 5) { /* (x, z) to (z, -x) */
				out[i].min[0] = lo[2]; out[i].max[0] = hi[2];
				out[i].min[2] = 16 - hi[0]; out[i].max[2] = 16 - lo[0];
			}
			out[i].turn = (u8)dir;
		}
		return n;
	}
	if (block == BLOCK_FARMLAND) {
		out[0] = def->model[0];
		if (links & 1u) out[0].tile[0] = FARMLAND_WET_TILE;
		return 1;
	}
	if (block == BLOCK_BED) {
		/* links: the direction from the foot to the head as a face number (2 +z, 3 -z, 4 -x, 5 +x), plus 8 for the head half */
		static const u8 head_top[6] = { 0, 0, BED_HEAD_TOP_PZ_TILE, BED_HEAD_TOP_NZ_TILE, BED_HEAD_TOP_TILE, BED_HEAD_TOP_TILE };
		static const u8 feet_top[6] = { 0, 0, BED_FEET_TOP_PZ_TILE, BED_FEET_TOP_NZ_TILE, BED_FEET_TOP_TILE, BED_FEET_TOP_TILE };
		static const u8 opposite[6] = { 0, 1, 3, 2, 5, 4 };
		int dir = (int)(links & 7u), head = (int)((links >> 3) & 1u);
		if (dir < 2 || dir > 5) dir = 5;
		out[0] = def->model[0];
		out[0].tile[0] = head ? head_top[dir] : feet_top[dir];
		out[0].tile[1] = head ? BED_HEAD_SIDE_TILE : BED_FEET_SIDE_TILE;
		out[0].flip = (u8)(dir == 4 ? (1u | (1u << 2)) : dir == 5 ? (1u << 3) : dir == 3 ? (1u << 4) : (1u << 5)); /* the top mirrors for -x, a side face for each facing, so the texture runs from the foot to the head */
		if (dir == 5 || dir == 3 || dir == 2) out[0].flip = (u8)(out[0].flip & ~1u);
		out[0].front_mask = (u8)(1u << (head ? dir : opposite[dir]));
		out[0].front_tile = head ? BED_HEAD_END_TILE : BED_FEET_END_TILE;
		/* the legs: the lower 3/16, drawn from the same side and end art, with nothing on its top and bottom */
		out[1] = def->model[1];
		out[1].tile[1] = out[0].tile[1];
		out[1].flip = out[0].flip;
		out[1].front_mask = out[0].front_mask;
		out[1].front_tile = out[0].front_tile;
		return 2;
	}
	if (block == BLOCK_END_PORTAL_FRAME) {
		/* RenderBlocks.renderBlockEndPortalFrame turns the top, and the eye's, to where it faces: west, east, north, south */
		static const u8 turns[4] = { 3, 1, 0, 2 };
		out[0] = def->model[0];
		out[0].rot = turns[links & 3u];
		if (!(links & 4u)) return 1;
		out[1] = out[0];
		set_box(&out[1], 4, 13, 4, 12, 16, 12);
		out[1].tile[0] = out[1].tile[1] = out[1].tile[2] = ENDFRAME_EYE_TILE;
		return 2;
	}
	if (block == BLOCK_NETHER_PORTAL) {
		out[0] = def->model[0];
		if (links == 2u) set_box(&out[0], 6, 0, 0, 10, 16, 16);
		return 1;
	}
	if (block == BLOCK_CAKE) {
		/* each slice eaten takes 2/16 off the west side, which shows the inside */
		out[0] = def->model[0];
		out[0].min[0] = (u8)(1 + 2 * (links > 5 ? 5 : links));
		if (links) { out[0].front_mask = 1u << 4; out[0].front_tile = CAKE_INNER_TILE; }
		return 1;
	}
	if (block == BLOCK_CAULDRON) {
		for (i = 0; i < count; ++i) out[i] = def->model[i];
		if (links) {
			int top = 6 + 3 * (int)(links > 3 ? 3 : links);
			memset(&out[count], 0, sizeof out[count]);
			set_box(&out[count], 2, top - 1, 2, 14, top, 14);
			out[count].tile[0] = out[count].tile[1] = out[count].tile[2] = CAULDRON_WATER_TILE;
			++count;
		}
		return count;
	}
	if (block == BLOCK_FLOWER_POT) {
		out[0] = def->model[0];
		if (!links || links > POT_PLANT_COUNT) return 1;
		for (i = 1; i <= 2; ++i) {
			int plant = pot_plants[links - 1];
			memset(&out[i], 0, sizeof out[i]);
			if (i == 1) set_box(&out[i], 2, 6, 8, 14, 16, 8);
			else set_box(&out[i], 8, 6, 2, 8, 16, 14);
			out[i].tile[0] = out[i].tile[1] = out[i].tile[2] = block_def(plant)->tile[plant == BLOCK_CACTUS ? 1 : 0];
		}
		return 3;
	}
	if (block == BLOCK_COCOA) {
		/* the data holds the side of the log it hangs on and its age */
		int side_on = (int)(links & 3u), age = (int)((links >> 2) & 3u);
		int w, h, lo, hi;
		if (age > 2) age = 2;
		w = 4 + 2 * age;
		h = 5 + 2 * age;
		lo = 8 - w / 2;
		hi = 8 + w / 2;
		out[0] = def->model[0];
		out[0].tile[0] = out[0].tile[1] = out[0].tile[2] = (u16)(COCOA_TILE + age);
		if (side_on == 0) set_box(&out[0], 1, 12 - h, lo, 1 + w, 12, hi);
		else if (side_on == 1) set_box(&out[0], 15 - w, 12 - h, lo, 15, 12, hi);
		else if (side_on == 2) set_box(&out[0], lo, 12 - h, 1, hi, 12, 1 + w);
		else set_box(&out[0], lo, 12 - h, 15 - w, hi, 12, 15);
		return 1;
	}
	if (block == BLOCK_JACK_O_LANTERN || block == BLOCK_PUMPKIN || block == BLOCK_ENDER_CHEST) {
		int dir = (int)(links & 7u);
		if (dir < 2 || dir > 5) dir = 2;
		for (i = 0; i < count; ++i) out[i] = def->model[i];
		out[0].front_mask = (u8)(1u << dir);
		if (block == BLOCK_ENDER_CHEST) {
			if (dir == 3) set_box(&out[1], 7, 7, 0, 9, 11, 1);
			else if (dir == 4) set_box(&out[1], 0, 7, 7, 1, 11, 9);
			else if (dir == 5) set_box(&out[1], 15, 7, 7, 16, 11, 9);
		}
		return count;
	}
	if (def->flags & BF_PANE) {
		/* a pane with nothing to join shows all four arms */
		out[0] = def->model[0];
		count = 1;
		for (side = 0; side < 4; ++side)
			if (!links || ((links >> side) & 1u)) {
				out[count] = pane_arm_model[side];
				out[count].tile[0] = out[count].tile[2] = def->model[0].tile[0];
				out[count].tile[1] = def->model[0].tile[1];
				++count;
			}
		return count;
	}
	if (def->flags & BF_WALLBLOCK) {
		/* BlockWall: a straight run with nothing on it has no post */
		unsigned sides = links & 15u;
		out[0] = def->model[0];
		if ((sides == 3u || sides == 12u) && !(links & 16u)) {
			if (sides == 3u) set_box(&out[0], 0, 0, 5, 16, 13, 11);
			else set_box(&out[0], 5, 0, 0, 11, 13, 16);
			return 1;
		}
		count = 1;
		for (side = 0; side < 4; ++side) {
			if (!((sides >> side) & 1u)) continue;
			out[count] = def->model[0];
			if (side == 0) set_box(&out[count], 0, 0, 5, 4, 13, 11);
			else if (side == 1) set_box(&out[count], 12, 0, 5, 16, 13, 11);
			else if (side == 2) set_box(&out[count], 5, 0, 0, 11, 13, 4);
			else set_box(&out[count], 5, 0, 12, 11, 13, 16);
			++count;
		}
		return count;
	}
	if (!is_fence(block)) {
		for (i = 0; i < count; ++i) out[i] = def->model[i];
		return count;
	}
	out[0] = def->model[0];
	for (side = 0; side < 4; ++side) {
		if (!((links >> side) & 1u)) continue;
		for (i = 0; i < 2; ++i) {
			out[count] = fence_rail_model[side][i];
			out[count].tile[0] = out[count].tile[1] = out[count].tile[2] = def->tile[0];
			++count;
		}
	}
	return count;
}

/* BlockFence.canConnectFenceTo and BlockWall.canConnectWallTo past their own kinds: a solid cube of an opaque material that is no gourd. */
static int post_joins(int block)
{
	switch (block) {
	case BLOCK_PUMPKIN: case BLOCK_JACK_O_LANTERN: case BLOCK_MELON: case BLOCK_ICE: case BLOCK_TNT: case BLOCK_GLOWSTONE: case BLOCK_PISTON: case BLOCK_STICKY_PISTON:
		return 0;
	case BLOCK_MOB_SPAWNER: case BLOCK_END_PORTAL_FRAME:
		return 1;
	default:
		return is_opaque(block) && !is_leaves(block);
	}
}

/* Links of a model cell: stairs corner shape, or the fence sides that join a fence or a solid block. */
unsigned model_links(int block, int x, int y, int z)
{
	unsigned links = 0;
	int side;
	if (is_stairs(block)) return stair_links(block, x, y, z);
	if (redstone_is_part(block) && block != BLOCK_TRAPPED_CHEST) return redstone_links(block, x, y, z);
	if (block >= BLOCK_SKULL_BLOCK_CREEPER && block <= BLOCK_SKULL_BLOCK_ZOMBIE) return bdata_get(x, y, z);
	if (is_door(block) || block == BLOCK_TRAPDOOR || block == BLOCK_FENCE_GATE || block == BLOCK_STONE_BUTTON || block == BLOCK_SIGN_WALL || block == BLOCK_ANVIL || block == BLOCK_ANVIL_X) return bdata_get(x, y, z);
	if (is_pane(block)) {
		for (side = 0; side < 4; ++side) {
			int neighbour = block_at(x + wall_dx[side], y, z + wall_dz[side]);
			/* BlockPane.canPaneConnectToBlock: other panes, glass and full opaque cubes */
			if (is_pane(neighbour) || is_opaque(neighbour) || neighbour == BLOCK_GLASS || (neighbour >= BLOCK_WHITE_STAINED_GLASS && neighbour <= BLOCK_BLACK_STAINED_GLASS)) links |= 1u << side;
		}
		return links;
	}
	if (is_wall_block(block)) {
		for (side = 0; side < 4; ++side) {
			int neighbour = block_at(x + wall_dx[side], y, z + wall_dz[side]);
			if (is_wall_block(neighbour) || neighbour == BLOCK_FENCE_GATE || post_joins(neighbour)) links |= 1u << side;
		}
		/* bit 4 keeps the post under anything resting on the wall */
		return links | (block_at(x, y + 1, z) != BLOCK_AIR ? 16u : 0u);
	}
	if (block == BLOCK_PUMPKIN) {
		/* one that grew here faces any way; one set down keeps its facing */
		int data = bdata_get(x, y, z);
		return data ? (unsigned)data : 2u + ((((u32)x * 73428767u ^ (u32)z * 912931u ^ (u32)y * 42317861u) * 2654435769u) >> 30);
	}
	if (block == BLOCK_CAKE || block == BLOCK_CAULDRON || block == BLOCK_FLOWER_POT || block == BLOCK_COCOA || block == BLOCK_JACK_O_LANTERN || block == BLOCK_ENDER_CHEST || block == BLOCK_END_PORTAL_FRAME || block == BLOCK_NETHER_PORTAL) return bdata_get(x, y, z);
	if (block == BLOCK_FURNACE || block == BLOCK_FURNACE_LIT || block == BLOCK_CHEST || block == BLOCK_TRAPPED_CHEST) return bdata_get(x, y, z);
	if (block == BLOCK_FARMLAND) return bdata_get(x, y, z) > 0;
	if (block == BLOCK_BED) return bdata_get(x, y, z);
	if (!is_fence(block)) return 0;
	for (side = 0; side < 4; ++side) {
		int neighbour = block_at(x + wall_dx[side], y, z + wall_dz[side]);
		/* a fence joins its own kind, not the other wood or brick one */
		if (neighbour == block || neighbour == BLOCK_FENCE_GATE || post_joins(neighbour)) links |= 1u << side;
	}
	return links;
}

/* How a block looks as an item (RenderItem and ItemBlock of 1.7.10): in its own shape, or as a flat picture off one of the three atlases. */
int block_item_art(int block, int *tile)
{
	*tile = 0;
	switch (block) {
	case BLOCK_SUGAR_CANE: *tile = REEDS_ICON; return ITEM_ART_ITEM;
	case BLOCK_HOPPER: *tile = HOPPER_ICON; return ITEM_ART_ITEM;
	case BLOCK_BREWING_STAND: *tile = BREWING_STAND_ICON; return ITEM_ART_ITEM;
	case BLOCK_LEVER: *tile = LEVER_TILE; return ITEM_ART_BLOCK;
	case BLOCK_TRIPWIRE_HOOK: *tile = TRIPWIRE_HOOK_TILE; return ITEM_ART_BLOCK;
	case BLOCK_REDSTONE_TORCH_ON: case BLOCK_RAIL: case BLOCK_POWERED_RAIL: case BLOCK_DETECTOR_RAIL: case BLOCK_ACTIVATOR_RAIL:
		*tile = block_def(block)->tile[0];
		return ITEM_ART_BLOCK;
	case BLOCK_SNOW_LAYER: return ITEM_ART_SHAPE;
	default: break;
	}
	if (is_pane(block)) {
		*tile = block_def(block)->tile[1];
		return ITEM_ART_BLOCK;
	}
	if (is_sprite(block)) {
		*tile = sprite_tile(block);
		return is_tinted_layer(sprite_layer(block)) ? ITEM_ART_TINT : ITEM_ART_BLOCK;
	}
	return ITEM_ART_SHAPE;
}

/* The boxes of a block drawn in its own shape as an item, or 0 for a plain cube. Each kind has the pose RenderBlocks.renderBlockAsItem and setBlockBoundsForItemRender give it. */
int block_item_boxes(int block, ModelBox *out)
{
	const BlockDef *def = block_def(block);
	int count, i;
	if (block == BLOCK_SNOW_LAYER) {
		memset(out, 0, sizeof *out);
		set_box(out, 0, 0, 0, 16, 2, 16);
		out->tile[0] = out->tile[1] = out->tile[2] = def->tile[0];
		return 1;
	}
	if (!def->model_count) return 0;
	if (def->flags & BF_STAIRS) return model_boxes(block + 4, 0, out); /* the high side at the back */
	if (def->flags & BF_WALLBLOCK) return model_boxes(block, 3u | 16u, out);
	if (is_fence(block)) {
		for (i = 0; i < 4; ++i) out[i] = def->model[0];
		set_box(&out[0], 6, 0, 0, 10, 16, 4);
		set_box(&out[1], 6, 0, 12, 10, 16, 16);
		set_box(&out[2], 7, 13, 0, 9, 15, 16);
		set_box(&out[3], 7, 5, 0, 9, 7, 16);
		return 4;
	}
	if (block == BLOCK_FENCE_GATE) {
		for (i = 0; i < 3; ++i) out[i] = def->model[0];
		set_box(&out[0], 7, 5, 0, 9, 16, 2);
		set_box(&out[1], 7, 5, 14, 9, 16, 16);
		set_box(&out[2], 7, 8, 0, 9, 15, 16);
		return 3;
	}
	count = model_boxes(block, 0, out);
	switch (block) {
	case BLOCK_STONE_BUTTON: case BLOCK_WOOD_BUTTON: set_box(out, 5, 6, 6, 11, 10, 10); break;
	case BLOCK_TRAPDOOR: set_box(out, 0, 6, 0, 16, 9, 16); break;
	case BLOCK_STONE_PLATE: case BLOCK_WOOD_PLATE: case BLOCK_GOLD_PLATE: case BLOCK_IRON_PLATE: set_box(out, 0, 6, 0, 16, 10, 16); break;
	default: break;
	}
	return count;
}

/* RenderBlocks turns most blocks a quarter in the inventory, which shows their west and south sides; the shapes it draws on their own show south and east. */
int block_item_turned(int block)
{
	const BlockDef *def = block_def(block);
	return !(def->flags & (BF_STAIRS | BF_FENCE | BF_WALLBLOCK)) && block != BLOCK_FENCE_GATE && block != BLOCK_CACTUS && block != BLOCK_DRAGON_EGG && block != BLOCK_BEACON && block != BLOCK_ANVIL;
}

/* Items that need a wall to hang on. */
int is_wall_item(int block) { return (block_def(block)->flags & BF_WALL_ITEM) != 0; }

/* Side of the wall a wall sprite hangs on: 0 west, 1 east, 2 north, 3 south. Returns -1 for other blocks. */
int wall_side(int block) { return is_wall_sprite(block) ? block_def(block)->wall_side : -1; }

/* Wall variant of a wall item for one side. */
int wall_variant(int item, int side) { return block_def(item)->wall_variant + side; }

const int wall_dx[4] = { -1, 1, 0, 0 };

const int wall_dz[4] = { 0, 0, -1, 1 };

int replaceable_block(int block) { return !is_collidable(block); }


u8 fluid_for_amount(int kind, int amount)
{
	if (amount <= 0) return BLOCK_AIR;
	if (amount >= 8) return (u8)fluid_source(kind);
	return (u8)(fluid_source(kind) + amount);
}

int is_fluid_layer(int layer) { return layer == LAYER_LAVA || layer == LAYER_LAVA_FLOW || layer == LAYER_WATER; }

/* Layers whose vertices use 16-bit positions (VTXFMT1 or VTXFMT5). Wall sprites need the fractional offsets of their plate, plants that of their place in the cell. */
int is_wide_layer(int layer) { return is_fluid_layer(layer) || layer == LAYER_CUTOUT || layer == LAYER_WALL || layer == LAYER_VINE || layer == LAYER_BLEND || layer == LAYER_PANE; }

/* Tinted layers write a per-vertex tint in CLR1. */
int is_tinted_layer(int layer) { return layer == LAYER_TINT || layer == LAYER_TINT_OPAQUE || layer == LAYER_WATER || layer == LAYER_VINE; }

/* Which layer draws a face. Fluids use their own layer. Other blocks use the tint layer for the faces in tint_faces, and the opaque layer for the rest. */
int face_in_layer(int block, int face, int layer)
{
	const BlockDef *def = block_def(block);
	if (def->flags & BF_FLUID) return layer == def->layer;
	if (is_fluid_layer(layer)) return 0;
	if (layer == LAYER_TINT) return ((def->tint_faces & ~def->tint_opaque_faces) >> face) & 1;
	if (layer == LAYER_TINT_OPAQUE) return ((def->tint_faces & def->tint_opaque_faces) >> face) & 1;
	if (layer == LAYER_OPAQUE) return !((def->skip_opaque >> face) & 1);
	return 0;
}

/* Atlas tile of one face in a layer. Face 0 is top, 1 bottom, 2 to 5 sides. */
int layer_tile(int block, int face, int layer)
{
	const BlockDef *def = block_def(block);
	if (layer == LAYER_TINT || layer == LAYER_TINT_OPAQUE) return def->tint_tile[face == 0 ? 0 : 1];
	return def->tile[face == 0 ? 0 : (face == 1 ? 2 : 1)];
}



int block_suffocates(int block)
{
	switch (block) {
	case BLOCK_LEAVES: case BLOCK_BIRCH_LEAVES: case BLOCK_SPRUCE_LEAVES: case BLOCK_JUNGLE_LEAVES: case BLOCK_ACACIA_LEAVES: case BLOCK_DARK_OAK_LEAVES:
	case BLOCK_REDSTONE_BLOCK: /* it gives power, so the game does not count it */
	case BLOCK_ICE: case BLOCK_TNT: case BLOCK_GLOWSTONE: case BLOCK_PISTON: case BLOCK_STICKY_PISTON:
		return 0;
	case BLOCK_MOB_SPAWNER: case BLOCK_END_PORTAL_FRAME: /* seen through, yet Block.isNormalCube counts them */
		return 1;
	default:
		return is_opaque(block);
	}
}

int cell_block(int cell)
{
	int i;
	if (cell < CELL_FIXED) return cell;
	for (i = 0; i < BLOCK2_COUNT; ++i)
		if (block2_defs[i].cell == cell) return BLOCK2_FIRST + i;
	return BLOCK_AIR;
}

/* BlockTorch.canPlaceTorchOn: an opaque top, a fence, a wall or glass. */
int torch_floor_ok(int ground)
{
	if (is_fence(ground) || (block_def(ground)->flags & BF_WALLBLOCK)) return 1;
	return is_solid(ground) && !is_leaves(ground) && ground != BLOCK_ICE;
}

/* What a torch, a ladder or a vine hangs on: a vine takes any cube, the others only a whole opaque one. */
int wall_holds(int block, int wall)
{
	return block == BLOCK_VINE || is_vine(block) ? is_solid(wall) : is_solid(wall) && block_suffocates(wall);
}
