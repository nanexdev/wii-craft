/* WorldGenDungeons and WorldGenDesertWells of 1.7.10. */

#define DUNGEON_TRIES 8

/* WorldGenDungeons.field_111189_a with the random enchanted book it adds. */
static const LootEntry dungeon_loot[] = {
	{ ITEM_SADDLE, 1, 1, 10 }, { ITEM_IRON_INGOT, 1, 4, 10 }, { ITEM_BREAD, 1, 1, 10 }, { ITEM_WHEAT, 1, 4, 10 }, { ITEM_GUNPOWDER, 1, 4, 10 },
	{ ITEM_STRING, 1, 4, 10 }, { ITEM_BUCKET, 1, 1, 10 }, { ITEM_GOLDEN_APPLE, 1, 1, 1 }, { ITEM_REDSTONE, 1, 4, 10 }, { ITEM_RECORD_13, 1, 1, 10 },
	{ ITEM_RECORD_CAT, 1, 1, 10 }, { ITEM_NAME_TAG, 1, 1, 10 }, { ITEM_GOLD_HORSE_ARMOR, 1, 1, 2 }, { ITEM_IRON_HORSE_ARMOR, 1, 1, 5 },
	{ ITEM_DIAMOND_HORSE_ARMOR, 1, 1, 1 }, { ITEM_ENCHANTED_BOOK, 1, 1, 1 },
};
#define DUNGEON_LOOT ((int)(sizeof dungeon_loot / sizeof dungeon_loot[0]))

/* One room with its floor at y - 1, around (x, y, z). Unlike vanilla it lies within its own chunk, so the test for it reads nothing that another chunk could change. */
static void dungeon(Ctx *c, int x, int y, int z, int rx, int rz)
{
	int open = 0, i, j, k, tries;
	for (i = x - rx - 1; i <= x + rx + 1; ++i)
		for (j = y - 1; j <= y + 4; ++j)
			for (k = z - rz - 1; k <= z + rz + 1; ++k) {
				int block = cell_get(c, i, j, k);
				if ((j == y - 1 || j == y + 4) && !is_solid(block)) return;
				if ((i == x - rx - 1 || i == x + rx + 1 || k == z - rz - 1 || k == z + rz + 1) && j == y && block == BLOCK_AIR && cell_get(c, i, j + 1, k) == BLOCK_AIR) ++open;
			}
	if (open < 1 || open > 5) return;
	for (i = x - rx - 1; i <= x + rx + 1; ++i)
		for (j = y + 3; j >= y - 1; --j)
			for (k = z - rz - 1; k <= z + rz + 1; ++k) {
				if (i != x - rx - 1 && j != y - 1 && k != z - rz - 1 && i != x + rx + 1 && k != z + rz + 1) cell_put(c, i, j, k, BLOCK_AIR);
				else if (j >= 1 && !is_solid(cell_get(c, i, j - 1, k))) cell_put(c, i, j, k, BLOCK_AIR);
				else if (is_solid(cell_get(c, i, j, k))) cell_put(c, i, j, k, j == y - 1 && rand_int(&c->rng, 4) != 0 ? BLOCK_MOSSY_COBBLESTONE : BLOCK_COBBLESTONE);
			}
	/* two chests, each against exactly one wall */
	for (i = 0; i < 2; ++i)
		for (tries = 0; tries < 3; ++tries) {
			int px = x + rand_int(&c->rng, rx * 2 + 1) - rx, pz = z + rand_int(&c->rng, rz * 2 + 1) - rz, walls;
			if (cell_get(c, px, y, pz) != BLOCK_AIR) continue;
			walls = is_solid(cell_get(c, px - 1, y, pz)) + is_solid(cell_get(c, px + 1, y, pz)) + is_solid(cell_get(c, px, y, pz - 1)) + is_solid(cell_get(c, px, y, pz + 1));
			if (walls != 1) continue;
			chest_at(c, px, y, pz, dungeon_loot, DUNGEON_LOOT, 8);
			break;
		}
	i = rand_int(&c->rng, 4);
	spawner_at(c, x, y, z, i == 0 ? MOB_SKELETON : i == 3 ? MOB_SPIDER : MOB_ZOMBIE);
}

static void dungeons(WorldChunk *chunk)
{
	JavaRandom rng;
	Ctx c;
	int i;
	c.chunk = chunk;
	c.clip = chunk_box(chunk);
	origin_seed(&rng, chunk->chunk_x, chunk->chunk_z);
	jrand_set_seed(&rng, rng.seed ^ 0x64756e67u);
	for (i = 0; i < DUNGEON_TRIES; ++i) {
		int x = (rand_int(&rng, 16) + 8) & 15, y = rand_int(&rng, 256) - VANILLA_Y_OFFSET, z = (rand_int(&rng, 16) + 8) & 15;
		int rx = rand_int(&rng, 2) + 2, rz = rand_int(&rng, 2) + 2;
		if (y < 2 || y + 5 >= CHUNK_HEIGHT) continue;
		x = c.clip.x0 + imax(rx + 1, imin(x, CHUNK_SIZE - 2 - rx));
		z = c.clip.z0 + imax(rz + 1, imin(z, CHUNK_SIZE - 2 - rz));
		jrand_set_seed(&c.rng, cell_seed(x, y, z, 201));
		dungeon(&c, x, y, z, rx, rz);
	}
}

/* BiomeGenDesert.decorate: a well in one desert chunk in a thousand, kept within the chunk. */
static void desert_well(WorldChunk *chunk)
{
	JavaRandom rng;
	Ctx c;
	u8 biome;
	int x, y, z, i, j, k;
	c.chunk = chunk;
	c.clip = chunk_box(chunk);
	origin_seed(&rng, chunk->chunk_x, chunk->chunk_z);
	jrand_set_seed(&rng, rng.seed ^ 0x77656c6cu);
	if (rand_int(&rng, 1000) != 0) return;
	biome_blocks((chunk->chunk_x + 1) * CHUNK_SIZE, (chunk->chunk_z + 1) * CHUNK_SIZE, 1, 1, &biome);
	if (biome != 2 && biome != 17 && biome != 130) return;
	x = c.clip.x0 + imax(2, imin((rand_int(&rng, 16) + 8) & 15, CHUNK_SIZE - 3));
	z = c.clip.z0 + imax(2, imin((rand_int(&rng, 16) + 8) & 15, CHUNK_SIZE - 3));
	for (y = CHUNK_HEIGHT - 8; y > 2 && cell_get(&c, x, y, z) == BLOCK_AIR; --y) {}
	if (cell_get(&c, x, y, z) != BLOCK_SAND) return;
	for (i = -2; i <= 2; ++i)
		for (j = -2; j <= 2; ++j)
			if (cell_get(&c, x + i, y - 1, z + j) == BLOCK_AIR && cell_get(&c, x + i, y - 2, z + j) == BLOCK_AIR) return;
	for (k = -1; k <= 0; ++k)
		for (i = -2; i <= 2; ++i)
			for (j = -2; j <= 2; ++j) cell_put(&c, x + i, y + k, z + j, BLOCK_SANDSTONE);
	cell_put(&c, x, y, z, BLOCK_WATER_SOURCE);
	cell_put(&c, x - 1, y, z, BLOCK_WATER_SOURCE);
	cell_put(&c, x + 1, y, z, BLOCK_WATER_SOURCE);
	cell_put(&c, x, y, z - 1, BLOCK_WATER_SOURCE);
	cell_put(&c, x, y, z + 1, BLOCK_WATER_SOURCE);
	for (i = -2; i <= 2; ++i)
		for (j = -2; j <= 2; ++j)
			if (i == -2 || i == 2 || j == -2 || j == 2) cell_put(&c, x + i, y + 1, z + j, BLOCK_SANDSTONE);
	cell_put(&c, x + 2, y + 1, z, BLOCK_SANDSTONE_SLAB);
	cell_put(&c, x - 2, y + 1, z, BLOCK_SANDSTONE_SLAB);
	cell_put(&c, x, y + 1, z + 2, BLOCK_SANDSTONE_SLAB);
	cell_put(&c, x, y + 1, z - 2, BLOCK_SANDSTONE_SLAB);
	for (i = -1; i <= 1; ++i)
		for (j = -1; j <= 1; ++j) cell_put(&c, x + i, y + 4, z + j, i == 0 && j == 0 ? BLOCK_SANDSTONE : BLOCK_SANDSTONE_SLAB);
	for (k = 1; k <= 3; ++k)
		for (i = -1; i <= 1; i += 2)
			for (j = -1; j <= 1; j += 2) cell_put(&c, x + i, y + k, z + j, BLOCK_SANDSTONE);
}
