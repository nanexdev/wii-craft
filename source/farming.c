#include "weather.h"
#include "farming.h"
#include "javarand.h"
#include "mesh.h"
#include "blocks.h"
#include "blockdata.h"
#include "items.h"
#include "lighting.h"
#include "sound.h"
#include "state.h"
#include "world.h"
#include "world_edit.h"
#include "worldgen.h"

#define FARM_MAX 1536

typedef struct {
	s32 x, z;
	u8 y;
} FarmCell;

static FarmCell cells[FARM_MAX];
static int cell_count;
static u32 seed = 0x2545F491u;

static u32 rnd(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

static int rnd_int(int n)
{
	return (int)((rnd() >> 8) % (u32)n);
}

static int farm_is_stem(int block)
{
	return block == BLOCK_PUMPKIN_STEM || block == BLOCK_MELON_STEM;
}

int farm_is_crop(int block)
{
	return block == BLOCK_WHEAT || block == BLOCK_CARROTS || block == BLOCK_POTATOES || block == BLOCK_NETHER_WART_CROP || farm_is_stem(block);
}

static int farm_is_sapling(int block)
{
	return (block >= BLOCK_OAK_SAPLING && block <= BLOCK_DARK_OAK_SAPLING) || block == BLOCK_ACACIA_SAPLING;
}

/* Plants that grow by themselves and are not crops: saplings, sugar cane and cactus. */
int farm_is_grower(int block)
{
	return farm_is_sapling(block) || block == BLOCK_SUGAR_CANE || block == BLOCK_CACTUS;
}

/* Blocks a registered cell is kept for. */
static int farm_ticks(int block)
{
	return block == BLOCK_FARMLAND || block == BLOCK_COCOA || farm_is_crop(block) || farm_is_grower(block);
}

void farm_register(int x, int y, int z)
{
	int i;
	for (i = 0; i < cell_count; ++i)
		if (cells[i].x == x && cells[i].z == z && cells[i].y == y) return;
	if (cell_count >= FARM_MAX) {
		/* a generated crop far off gives up its place: it is registered again when its chunk is made again */
		for (i = 0; i < cell_count; ++i)
			if (!block_edited(cells[i].x, cells[i].y, cells[i].z) && !find_ready_chunk(chunk_coordinate(cells[i].x), chunk_coordinate(cells[i].z))) break;
		if (i == cell_count) return;
		cells[i] = cells[--cell_count];
	}
	cells[cell_count].x = x; cells[cell_count].z = z; cells[cell_count].y = (u8)y;
	++cell_count;
}

void farm_rescan(void)
{
	u32 i;
	cell_count = 0;
	for (i = 0; i < block_edit_count; ++i) {
		int b = block_edits[i].block;
		if (farm_ticks(b)) farm_register(block_edits[i].x, block_edits[i].y, block_edits[i].z);
	}
}

/* Maximum growth age of a crop: wheat has eight stages, carrots and potatoes four with the textures spread over eight ages. */
static int max_age(int block)
{
	return block == BLOCK_NETHER_WART_CROP ? 3 : 7;
}

static int crop_tile_for(int block, int age)
{
	if (block == BLOCK_WHEAT) return WHEAT_TILE + age;
	if (block == BLOCK_NETHER_WART_CROP) return NETHER_WART_TILE + (age >= 3 ? 2 : age >= 1 ? 1 : 0);
	if (farm_is_stem(block)) return (block == BLOCK_PUMPKIN_STEM ? PUMPKIN_STEM_TILE : MELON_STEM_TILE) + age;
	return (block == BLOCK_CARROTS ? CARROTS_TILE : POTATOES_TILE) + (age >= 7 ? 3 : age >= 5 ? 2 : age >= 3 ? 1 : 0);
}

int crop_tile(int block, int age)
{
	return crop_tile_for(block, age);
}

static int cell_loaded(int x, int z)
{
	return find_chunk(chunk_coordinate(x), chunk_coordinate(z)) != NULL;
}

static void set_age(int x, int y, int z, int age)
{
	bdata_set(x, y, z, (u8)age);
	mark_neighbourhood_dirty(x, z);
}

/* Light the crop sees: the brighter of block light and sky light scaled by the time of day. */
static int crop_light(int x, int y, int z)
{
	int sky = light_level_at(LIGHT_SKY, x, y, z), blk = light_level_at(LIGHT_BLOCK, x, y, z);
	sky = (int)((f32)sky * (f32)frame_daylight_color.r / 255.0f + 0.5f);
	return sky > blk ? sky : blk;
}

/* BlockCrops.func_149864_n: how fast the crop grows, from the farmland under and around it. */
static f32 growth_rate(int block, int x, int y, int z)
{
	f32 rate = 1.0f;
	int dx, dz;
	int row = block_at(x - 1, y, z) == block || block_at(x + 1, y, z) == block;
	int col = block_at(x, y, z - 1) == block || block_at(x, y, z + 1) == block;
	int diag = block_at(x - 1, y, z - 1) == block || block_at(x + 1, y, z - 1) == block || block_at(x + 1, y, z + 1) == block || block_at(x - 1, y, z + 1) == block;
	for (dx = -1; dx <= 1; ++dx)
		for (dz = -1; dz <= 1; ++dz) {
			f32 f = 0.0f;
			if (block_at(x + dx, y - 1, z + dz) == BLOCK_FARMLAND) {
				f = 1.0f;
				if (bdata_get(x + dx, y - 1, z + dz) > 0) f = 3.0f;
			}
			if (dx || dz) f /= 4.0f;
			rate += f;
		}
	if (diag || (row && col)) rate /= 2.0f;
	return rate;
}

static int water_near(int x, int y, int z)
{
	int dx, dy, dz;
	for (dx = -4; dx <= 4; ++dx)
		for (dy = 0; dy <= 1; ++dy)
			for (dz = -4; dz <= 4; ++dz) {
				int b = block_at(x + dx, y + dy, z + dz);
				if (is_fluid(b) && fluid_kind(b) == FLUID_WATER) return 1;
			}
	return 0;
}

/* BlockStem.updateTick on a grown stem: one fruit at a time, on a random side with ground to lie on. */
static void stem_fruit(int stem, int x, int y, int z)
{
	static const int side_x[4] = { -1, 1, 0, 0 }, side_z[4] = { 0, 0, -1, 1 };
	int fruit = stem == BLOCK_PUMPKIN_STEM ? BLOCK_PUMPKIN : BLOCK_MELON, i, ground;
	for (i = 0; i < 4; ++i)
		if (block_at(x + side_x[i], y, z + side_z[i]) == fruit) return;
	i = rnd_int(4);
	x += side_x[i];
	z += side_z[i];
	ground = block_at(x, y - 1, z);
	if (block_at(x, y, z) == BLOCK_AIR && (ground == BLOCK_FARMLAND || ground == BLOCK_DIRT || ground == BLOCK_GRASS)) set_block(x, y, z, (u8)fruit);
}

static void sapling_advance(int x, int y, int z)
{
	if (!bdata_get(x, y, z)) bdata_set(x, y, z, 1);
	else grow_sapling(x, y, z);
}

static void tick_cell(const FarmCell *c)
{
	int block = block_at(c->x, c->y, c->z);
	if (!cell_loaded(c->x, c->z)) return;
	if (block == BLOCK_FARMLAND) {
		int moisture = bdata_get(c->x, c->y, c->z);
		if (water_near(c->x, c->y, c->z) || weather_rains_on(c->x, c->y + 1, c->z)) {
			if (moisture != 7) set_age(c->x, c->y, c->z, 7);
		} else if (moisture > 0) {
			set_age(c->x, c->y, c->z, moisture - 1);
		} else if (!farm_is_crop(block_at(c->x, c->y + 1, c->z))) {
			set_block(c->x, c->y, c->z, BLOCK_DIRT);
		}
	} else if (block == BLOCK_COCOA) {
		/* BlockCocoa.updateTick: one tick in five ripens the pod a step; the age sits above the side bits */
		int data = bdata_get(c->x, c->y, c->z);
		if ((data >> 2) < 2 && rnd_int(5) == 0) set_age(c->x, c->y, c->z, data + 4);
	} else if (block == BLOCK_NETHER_WART_CROP) {
		/* BlockNetherWart.updateTick: one tick in ten ripens it a step, in any light */
		int age = bdata_get(c->x, c->y, c->z);
		if (age < 3 && rnd_int(10) == 0) set_age(c->x, c->y, c->z, age + 1);
	} else if (farm_is_crop(block)) {
		int age = bdata_get(c->x, c->y, c->z);
		if ((age < max_age(block) || farm_is_stem(block)) && crop_light(c->x, c->y + 1, c->z) >= 9) {
			f32 rate = growth_rate(block, c->x, c->y, c->z);
			if (rnd_int((int)(25.0f / rate) + 1) != 0) return;
			if (age < max_age(block)) set_age(c->x, c->y, c->z, age + 1);
			else stem_fruit(block, c->x, c->y, c->z);
		}
	} else if (farm_is_sapling(block)) {
		/* BlockSapling.updateTick: with light 9 above, one tick in seven advances it; the first marks it, the next grows the tree */
		if (crop_light(c->x, c->y + 1, c->z) >= 9 && rnd_int(7) == 0) sapling_advance(c->x, c->y, c->z);
	} else if (block == BLOCK_SUGAR_CANE || block == BLOCK_CACTUS) {
		/* BlockReed and BlockCactus.updateTick: the top of a column under three high counts to 15, then puts another on it */
		int height = 1, age;
		if (block_at(c->x, c->y + 1, c->z) != BLOCK_AIR) return;
		while (height < 3 && block_at(c->x, c->y - height, c->z) == block) ++height;
		if (height >= 3) return;
		age = bdata_get(c->x, c->y, c->z);
		if (age < 15) {
			bdata_set(c->x, c->y, c->z, (u8)(age + 1));
			return;
		}
		bdata_set(c->x, c->y, c->z, 0);
		set_block(c->x, c->y + 1, c->z, (BlockId)block);
		bdata_set(c->x, c->y + 1, c->z, 0);
		farm_register(c->x, c->y + 1, c->z);
	}
}

void farm_wild_tick(int block, int x, int y, int z)
{
	int height = 1;
	if (block_at(x, y + 1, z) != BLOCK_AIR) return;
	while (height < 3 && block_at(x, y - height, z) == block) ++height;
	/* one planted or grown here counts its sixteen ticks on the list; a wild one takes one tick in sixteen, which keeps nothing in the block data */
	if (height >= 3 || rnd_int(16) || block_edited(x, y, z)) return;
	set_block(x, y + 1, z, (BlockId)block);
	farm_register(x, y + 1, z);
}

/* Every cell gets BlockCrops and BlockFarmland.updateTick at vanilla's rate: 3 random ticks in 4096 per game tick. */
void farm_update(f32 ticks)
{
	static f32 owed;
	int i;
	owed += (f32)cell_count * ticks * 3.0f / 4096.0f;
	if (owed > 8.0f) owed = 8.0f;
	while (owed >= 1.0f && cell_count) {
		owed -= 1.0f;
		i = rnd_int(cell_count);
		if (!cell_loaded(cells[i].x, cells[i].z)) continue; /* an unloaded chunk reads as air: keep the cell for when it is back */
		if (!farm_ticks(block_at(cells[i].x, cells[i].y, cells[i].z))) {
			cells[i] = cells[--cell_count];
			continue;
		}
		tick_cell(&cells[i]);
	}
}

int farm_use_hoe(int x, int y, int z)
{
	int block = block_at(x, y, z);
	if (block != BLOCK_GRASS && block != BLOCK_DIRT && block != BLOCK_PODZOL) return 0;
	if (block_at(x, y + 1, z) != BLOCK_AIR) return 0;
	set_block(x, y, z, BLOCK_FARMLAND);
	farm_register(x, y, z);
	sound_play_place(BLOCK_GRAVEL);
	hand_item_damage(1);
	return 1;
}

static int crop_block_for(int item)
{
	if (item == ITEM_WHEAT_SEEDS) return BLOCK_WHEAT;
	if (item == ITEM_CARROT) return BLOCK_CARROTS;
	if (item == ITEM_POTATO) return BLOCK_POTATOES;
	if (item == ITEM_PUMPKIN_SEEDS) return BLOCK_PUMPKIN_STEM;
	if (item == ITEM_MELON_SEEDS) return BLOCK_MELON_STEM;
	if (item == ITEM_NETHER_WART) return BLOCK_NETHER_WART_CROP;
	return 0;
}

int farm_plant(int item, int x, int y, int z)
{
	int crop = crop_block_for(item);
	if (!crop || block_at(x, y - 1, z) != (crop == BLOCK_NETHER_WART_CROP ? BLOCK_SOUL_SAND : BLOCK_FARMLAND) || block_at(x, y, z) != BLOCK_AIR) return 0;
	set_block(x, y, z, (u8)crop);
	farm_register(x, y, z);
	if (survival_active) consume_hand_item();
	return 1;
}

/* BlockMushroom.func_149884_c with WorldGenBigMushroom: the mushroom gives way to a huge one of its colour, where there is ground under it and room */
static void grow_huge_mushroom(int x, int y, int z, int cap)
{
	int h = rnd_int(3) + 4, under = block_at(x, y - 1, z), top = y + h, first = cap == BLOCK_RED_MUSHROOM_BLOCK ? top - 3 : top, yy, dx, dz;
	if (under != BLOCK_DIRT && under != BLOCK_GRASS && under != BLOCK_MYCELIUM) return;
	if (y + h + 1 >= CHUNK_HEIGHT) return;
	for (yy = y; yy <= y + h + 1; ++yy) {
		int r = yy <= y + 3 ? 0 : 3;
		for (dx = -r; dx <= r; ++dx)
			for (dz = -r; dz <= r; ++dz) {
				int at = block_at(x + dx, yy, z + dz);
				if (at != BLOCK_AIR && !(yy == y && !dx && !dz) && at != BLOCK_LEAVES && !(at >= BLOCK_BIRCH_LEAVES && at <= BLOCK_DARK_OAK_LEAVES)) return;
			}
	}
	for (yy = first; yy <= top; ++yy) {
		int upper = yy == top, r = cap == BLOCK_BROWN_MUSHROOM_BLOCK ? 3 : upper ? 1 : 2;
		for (dx = -r; dx <= r; ++dx)
			for (dz = -r; dz <= r; ++dz) {
				int edge_x = dx == -r || dx == r, edge_z = dz == -r || dz == r;
				if ((cap == BLOCK_BROWN_MUSHROOM_BLOCK || !upper) && edge_x && edge_z) continue;
				if (!upper && !edge_x && !edge_z) continue;
				if (!is_opaque(block_at(x + dx, yy, z + dz))) set_block(x + dx, yy, z + dz, cap);
			}
	}
	for (yy = y; yy < top; ++yy) set_block(x, yy, z, BLOCK_MUSHROOM_STEM);
}

static int biome_flower_at(int x, int z)
{
	const WorldChunk *chunk = find_chunk(chunk_coordinate(x), chunk_coordinate(z));
	return biome_flower(chunk ? column_biome(chunk, x, z) : BIOME_FOREST, x, z, (u32)rnd_int(36));
}

int farm_bonemeal(int x, int y, int z)
{
	int block = block_at(x, y, z), age;
	if (farm_is_sapling(block)) {
		/* BlockSapling.func_149852_a: the bone meal is used up either way, and takes 45 times in 100 */
		if (rnd_int(100) < 45) sapling_advance(x, y, z);
		if (survival_active) consume_hand_item();
		return 1;
	}
	if (block == BLOCK_RED_MUSHROOM || block == BLOCK_BROWN_MUSHROOM) {
		/* four times in ten, and the bone meal is used up either way */
		if (rnd_int(10) < 4) grow_huge_mushroom(x, y, z, block == BLOCK_RED_MUSHROOM ? BLOCK_RED_MUSHROOM_BLOCK : BLOCK_BROWN_MUSHROOM_BLOCK);
		if (survival_active) consume_hand_item();
		return 1;
	}
	if ((block == BLOCK_TALL_GRASS || block == BLOCK_FERN) && block_at(x, y + 1, z) == BLOCK_AIR) {
		/* BlockTallGrass.func_149853_b: it grows into the double plant */
		set_block(x, y, z, block == BLOCK_FERN ? BLOCK_LARGE_FERN : BLOCK_DOUBLE_TALLGRASS);
		set_block(x, y + 1, z, block == BLOCK_FERN ? BLOCK_LARGE_FERN_TOP : BLOCK_DOUBLE_TALLGRASS_TOP);
		if (survival_active) consume_hand_item();
		return 1;
	}
	if (block == BLOCK_GRASS && block_at(x, y + 1, z) == BLOCK_AIR) {
		/* BlockGrass.func_149853_b: 128 short walks from above the block, each leaving tall grass or, one time in eight, a flower */
		int i, j;
		for (i = 0; i < 128; ++i) {
			int px = x, py = y + 1, pz = z;
			for (j = 0; j < i / 16; ++j) {
				px += rnd_int(3) - 1;
				py += (rnd_int(3) - 1) * rnd_int(3) / 2;
				pz += rnd_int(3) - 1;
				if (block_at(px, py - 1, pz) != BLOCK_GRASS || is_opaque(block_at(px, py, pz))) break;
			}
			if (j < i / 16 || block_at(px, py - 1, pz) != BLOCK_GRASS || block_at(px, py, pz) != BLOCK_AIR) continue;
			set_block(px, py, pz, rnd_int(8) ? BLOCK_TALL_GRASS : biome_flower_at(px, pz));
		}
		if (survival_active) consume_hand_item();
		return 1;
	}
	if (!farm_is_crop(block) || block == BLOCK_NETHER_WART_CROP) return 0; /* bone meal does nothing to nether wart */
	age = bdata_get(x, y, z);
	if (age >= max_age(block)) return 0;
	age += 2 + rnd_int(4);
	if (age > max_age(block)) age = max_age(block);
	set_age(x, y, z, age);
	if (survival_active) consume_hand_item();
	return 1;
}

void farm_harvest(int block, int x, int y, int z)
{
	int age = bdata_get(x, y, z), seed_item = block == BLOCK_WHEAT ? ITEM_WHEAT_SEEDS : block == BLOCK_CARROTS ? ITEM_CARROT : ITEM_POTATO;
	f32 fx = x + 0.5f, fz = z + 0.5f;
	if (farm_is_stem(block)) {
		/* BlockStem.dropBlockAsItemWithChance: three tries at a seed, likelier the older the stem */
		int n = 0, k;
		for (k = 0; k < 3; ++k)
			if (rnd_int(15) <= age) ++n;
		if (n) spawn_entity_item(fx, y + 0.3f, fz, block == BLOCK_PUMPKIN_STEM ? ITEM_PUMPKIN_SEEDS : ITEM_MELON_SEEDS, n);
		return;
	}
	if (block == BLOCK_NETHER_WART_CROP) {
		/* BlockNetherWart.dropBlockAsItemWithChance: one, or 2 to 4 when ripe */
		spawn_entity_item(fx, y + 0.3f, fz, ITEM_NETHER_WART, age >= 3 ? 2 + rnd_int(3) : 1);
		return;
	}
	/* BlockCrops.getDrops: the seed or vegetable always, and a ripe plant three more tries each worth a seed when nextInt(15) <= age; wheat gives its wheat item when ripe */
	int count = 1, i;
	if (age >= max_age(block)) {
		for (i = 0; i < 3; ++i)
			if (rnd_int(15) <= age) ++count;
		if (block == BLOCK_WHEAT) spawn_entity_item(fx, y + 0.3f, fz, ITEM_WHEAT, 1);
		if (block == BLOCK_POTATOES && rnd_int(50) == 0) spawn_entity_item(fx, y + 0.3f, fz, ITEM_POISONOUS_POTATO, 1);
	}
	spawn_entity_item(fx, y + 0.3f, fz, seed_item, count);
}

void farm_trample(int x, int y, int z, f32 fall)
{
	if (block_at(x, y, z) != BLOCK_FARMLAND) return;
	if ((f32)rnd_int(1000) / 1000.0f < fall - 0.5f) set_block(x, y, z, BLOCK_DIRT);
}
