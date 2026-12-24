/* ComponentScatteredFeaturePieces of 1.7.10: the desert pyramid, the jungle temple and the witch hut. */

enum { TEMPLE_DESERT, TEMPLE_JUNGLE, TEMPLE_HUT };

#define TEMPLE_SPACING 32
#define TEMPLE_SEPARATION 8

static const LootEntry temple_loot[] = {
	{ ITEM_DIAMOND, 1, 3, 3 }, { ITEM_IRON_INGOT, 1, 5, 10 }, { ITEM_GOLD_INGOT, 2, 7, 15 }, { ITEM_EMERALD, 1, 3, 2 }, { ITEM_BONE, 4, 6, 20 },
	{ ITEM_ROTTEN_FLESH, 3, 7, 16 }, { ITEM_SADDLE, 1, 1, 3 }, { ITEM_IRON_HORSE_ARMOR, 1, 1, 1 }, { ITEM_GOLD_HORSE_ARMOR, 1, 1, 1 },
	{ ITEM_DIAMOND_HORSE_ARMOR, 1, 1, 1 }, { ITEM_ENCHANTED_BOOK, 1, 1, 1 },
};
#define TEMPLE_LOOT ((int)(sizeof temple_loot / sizeof temple_loot[0]))
static const LootEntry temple_arrows[] = { { ITEM_ARROW, 2, 7, 30 } };

/* The stream of a scattered feature's region: World.setRandomSeed with the salt 14357617 picks the one chunk of each 32 by 32. */
static int region_chunk(int cx, int cz, int spacing, int separation, int salt, int *out_x, int *out_z)
{
	JavaRandom rng;
	int rx = (cx < 0 ? cx - spacing + 1 : cx) / spacing, rz = (cz < 0 ? cz - spacing + 1 : cz) / spacing;
	jrand_set_seed(&rng, (u64)((s64)rx * 341873128712LL + (s64)rz * 132897987541LL + (s64)world_seed + salt));
	*out_x = rx * spacing + rand_int(&rng, spacing - separation);
	*out_z = rz * spacing + rand_int(&rng, spacing - separation);
	return *out_x == cx && *out_z == cz;
}

/* The average height of the ground under a box: StructureComponent.func_74935_a, taken from the noise so every chunk agrees. */
static int average_ground(const Box *b)
{
	int cx, cz, x, z, sum = 0, n = 0;
	/* a chunk at a time: the noise is held for one chunk, and going back and forth would reload it at every sample */
	for (cx = b->x0 >> 4; cx <= b->x1 >> 4; ++cx)
		for (cz = b->z0 >> 4; cz <= b->z1 >> 4; ++cz) {
			int x0 = imax(b->x0, cx * CHUNK_SIZE), z0 = imax(b->z0, cz * CHUNK_SIZE);
			x0 += (x0 - b->x0) & 1;
			z0 += (z0 - b->z0) & 1;
			for (x = x0; x <= imin(b->x1, cx * CHUNK_SIZE + CHUNK_SIZE - 1); x += 2)
				for (z = z0; z <= imin(b->z1, cz * CHUNK_SIZE + CHUNK_SIZE - 1); z += 2) {
					sum += imax(terrain_height_at(x, z) + 1, SEA_LEVEL + 1);
					++n;
				}
		}
	return sum / n;
}

/* One part of the noise that average_ground reads for a box. Returns 0 when all of it is held, which makes average_ground quick. */
static int ground_prefetch(const Box *b)
{
	int cx, cz;
	for (cx = b->x0 >> 4; cx <= b->x1 >> 4; ++cx)
		for (cz = b->z0 >> 4; cz <= b->z1 >> 4; ++cz)
			if (terrain_prefetch_step(cx, cz)) return 1;
	return 0;
}

/* The kind of scattered feature whose chunk this is and where it stands, all but its height. -1 when there is none. */
static int temple_plan(int cx, int cz, Piece *p)
{
	JavaRandom rng;
	int biome, sx, sz, type, w, d;
	if (!region_chunk(cx, cz, TEMPLE_SPACING, TEMPLE_SEPARATION, 14357617, &sx, &sz)) return -1;
	biome = spot_biome(cx * CHUNK_SIZE + 8, cz * CHUNK_SIZE + 8, 0);
	if (biome == 2 || biome == 17) type = TEMPLE_DESERT;
	else if (biome == 21 || biome == 22) type = TEMPLE_JUNGLE;
	else if (biome == 6) type = TEMPLE_HUT;
	else return -1;
	origin_seed(&rng, cx, cz);
	jrand_next(&rng, 32);
	p->type = (u8)type;
	p->dir = (s8)rand_int(&rng, 4);
	w = type == TEMPLE_DESERT ? 21 : type == TEMPLE_JUNGLE ? 12 : 7;
	d = type == TEMPLE_DESERT ? 21 : type == TEMPLE_JUNGLE ? 15 : 9;
	p->box.x0 = cx * CHUNK_SIZE;
	p->box.z0 = cz * CHUNK_SIZE;
	p->box.x1 = p->box.x0 + (p->dir == 0 || p->dir == 2 ? w : d) - 1;
	p->box.z1 = p->box.z0 + (p->dir == 0 || p->dir == 2 ? d : w) - 1;
	return type;
}

/* The scattered feature whose chunk this is, or NULL. With busy, a feature that needs noise first does one part of that and sets it. */
static Start *temple_start(int cx, int cz, int *busy)
{
	Piece p = { 0 };
	Start *s = start_cached(ST_TEMPLE, cx, cz);
	int type, h;
	if (s) return s;
	type = temple_plan(cx, cz, &p);
	if (type < 0) return NULL;
	h = type == TEMPLE_DESERT ? 15 : type == TEMPLE_JUNGLE ? 10 : 5;
	/* the pyramid sits at a fixed height, the others on the ground */
	if (busy && type != TEMPLE_DESERT && ground_prefetch(&p.box)) {
		*busy = 1;
		return NULL;
	}
	s = start_slot(ST_TEMPLE, cx, cz);
	p.box.y0 = type == TEMPLE_DESERT ? 64 - VANILLA_Y_OFFSET : average_ground(&p.box);
	p.box.y1 = p.box.y0 + h - 1;
	if (add_piece(s, &p) < 0) return NULL;
	s->variant = (u8)type;
	/* the pyramid reaches 14 under its floor, the others a few blocks */
	s->box = p.box;
	s->box.y0 = 1;
	s->used = 1;
	return s;
}

static void desert_temple(Ctx *c)
{
	const Piece *p = c->p;
	const int w = 21, d = 21;
	int i, x, z;
	fill(c, 0, -4, 0, w - 1, 0, d - 1, BLOCK_SANDSTONE, BLOCK_SANDSTONE, 0);
	for (i = 1; i <= 9; ++i) {
		fill(c, i, i, i, w - 1 - i, i, d - 1 - i, BLOCK_SANDSTONE, BLOCK_SANDSTONE, 0);
		clear(c, i + 1, i, i + 1, w - 2 - i, i, d - 2 - i);
	}
	for (x = 0; x < w; ++x)
		for (z = 0; z < d; ++z) fill_down(c, x, -5, z, BLOCK_SANDSTONE);
	/* the two towers */
	for (i = 0; i < 2; ++i) {
		int at = i ? w - 5 : 0;
		fill(c, at, 0, 0, at + 4, 9, 4, BLOCK_SANDSTONE, BLOCK_AIR, 0);
		fill(c, at + 1, 10, 1, at + 3, 10, 3, BLOCK_SANDSTONE, BLOCK_SANDSTONE, 0);
		put_stairs(c, BLOCK_SANDSTONE_STAIRS, 0, 1, at + 2, 10, 0);
		put_stairs(c, BLOCK_SANDSTONE_STAIRS, 0, -1, at + 2, 10, 4);
		put_stairs(c, BLOCK_SANDSTONE_STAIRS, 1, 0, at, 10, 2);
		put_stairs(c, BLOCK_SANDSTONE_STAIRS, -1, 0, at + 4, 10, 2);
	}
	fill(c, 8, 0, 0, 12, 4, 4, BLOCK_SANDSTONE, BLOCK_AIR, 0);
	clear(c, 9, 1, 0, 11, 3, 4);
	put(c, 9, 1, 1, BLOCK_SMOOTH_SANDSTONE);
	put(c, 9, 2, 1, BLOCK_SMOOTH_SANDSTONE);
	put(c, 9, 3, 1, BLOCK_SMOOTH_SANDSTONE);
	put(c, 10, 3, 1, BLOCK_SMOOTH_SANDSTONE);
	put(c, 11, 3, 1, BLOCK_SMOOTH_SANDSTONE);
	put(c, 11, 2, 1, BLOCK_SMOOTH_SANDSTONE);
	put(c, 11, 1, 1, BLOCK_SMOOTH_SANDSTONE);
	fill(c, 4, 1, 1, 8, 3, 3, BLOCK_SANDSTONE, BLOCK_AIR, 0);
	clear(c, 4, 1, 2, 8, 2, 2);
	fill(c, 12, 1, 1, 16, 3, 3, BLOCK_SANDSTONE, BLOCK_AIR, 0);
	clear(c, 12, 1, 2, 16, 2, 2);
	fill(c, 5, 4, 5, w - 6, 4, d - 6, BLOCK_SANDSTONE, BLOCK_SANDSTONE, 0);
	clear(c, 9, 4, 9, 11, 4, 11);
	for (x = 8; x <= 12; x += 4)
		for (z = 8; z <= 12; z += 4) fill(c, x, 1, z, x, 3, z, BLOCK_SMOOTH_SANDSTONE, BLOCK_SMOOTH_SANDSTONE, 0);
	fill(c, 1, 1, 5, 4, 4, 11, BLOCK_SANDSTONE, BLOCK_SANDSTONE, 0);
	fill(c, w - 5, 1, 5, w - 2, 4, 11, BLOCK_SANDSTONE, BLOCK_SANDSTONE, 0);
	fill(c, 6, 7, 9, 6, 7, 11, BLOCK_SANDSTONE, BLOCK_SANDSTONE, 0);
	fill(c, w - 7, 7, 9, w - 7, 7, 11, BLOCK_SANDSTONE, BLOCK_SANDSTONE, 0);
	fill(c, 5, 5, 9, 5, 7, 11, BLOCK_SMOOTH_SANDSTONE, BLOCK_SMOOTH_SANDSTONE, 0);
	fill(c, w - 6, 5, 9, w - 6, 7, 11, BLOCK_SMOOTH_SANDSTONE, BLOCK_SMOOTH_SANDSTONE, 0);
	put(c, 5, 5, 10, BLOCK_AIR);
	put(c, 5, 6, 10, BLOCK_AIR);
	put(c, 6, 6, 10, BLOCK_AIR);
	put(c, w - 6, 5, 10, BLOCK_AIR);
	put(c, w - 6, 6, 10, BLOCK_AIR);
	put(c, w - 7, 6, 10, BLOCK_AIR);
	clear(c, 2, 4, 4, 2, 6, 4);
	clear(c, w - 3, 4, 4, w - 3, 6, 4);
	put_stairs(c, BLOCK_SANDSTONE_STAIRS, 0, 1, 2, 4, 5);
	put_stairs(c, BLOCK_SANDSTONE_STAIRS, 0, 1, 2, 3, 4);
	put_stairs(c, BLOCK_SANDSTONE_STAIRS, 0, 1, w - 3, 4, 5);
	put_stairs(c, BLOCK_SANDSTONE_STAIRS, 0, 1, w - 3, 3, 4);
	fill(c, 1, 1, 3, 2, 2, 3, BLOCK_SANDSTONE, BLOCK_SANDSTONE, 0);
	fill(c, w - 3, 1, 3, w - 2, 2, 3, BLOCK_SANDSTONE, BLOCK_SANDSTONE, 0);
	put_stairs(c, BLOCK_SANDSTONE_STAIRS, 1, 0, 1, 1, 2);
	put_stairs(c, BLOCK_SANDSTONE_STAIRS, 1, 0, w - 2, 1, 2);
	put(c, 1, 2, 2, BLOCK_SANDSTONE_SLAB);
	put(c, w - 2, 2, 2, BLOCK_SANDSTONE_SLAB);
	put_stairs(c, BLOCK_SANDSTONE_STAIRS, -1, 0, 2, 1, 2);
	put_stairs(c, BLOCK_SANDSTONE_STAIRS, 1, 0, w - 3, 1, 2);
	fill(c, 4, 3, 5, 4, 3, 18, BLOCK_SANDSTONE, BLOCK_SANDSTONE, 0);
	fill(c, w - 5, 3, 5, w - 5, 3, 17, BLOCK_SANDSTONE, BLOCK_SANDSTONE, 0);
	clear(c, 3, 1, 5, 4, 2, 16);
	clear(c, w - 6, 1, 5, w - 5, 2, 16);
	for (z = 5; z <= 17; z += 2) {
		put(c, 4, 1, z, BLOCK_SMOOTH_SANDSTONE);
		put(c, 4, 2, z, BLOCK_CARVED_SANDSTONE);
		put(c, w - 5, 1, z, BLOCK_SMOOTH_SANDSTONE);
		put(c, w - 5, 2, z, BLOCK_CARVED_SANDSTONE);
	}
	/* the orange cross on the floor, a blue block at its heart */
	{
		static const s8 cross[12][2] = { { 10, 7 }, { 10, 8 }, { 9, 9 }, { 11, 9 }, { 8, 10 }, { 12, 10 }, { 7, 10 }, { 13, 10 }, { 9, 11 }, { 11, 11 }, { 10, 12 }, { 10, 13 } };
		for (i = 0; i < 12; ++i) put(c, cross[i][0], 0, cross[i][1], BLOCK_ORANGE_WOOL);
		put(c, 10, 0, 10, BLOCK_BLUE_WOOL);
	}
	/* the faces of the towers, sides then front: W orange wool, S smooth sandstone, C chiselled */
	for (x = 0; x < w; x += w - 1) {
		static const char *const rows[7] = { "SWS", "SWS", "WCW", "SWS", "WCW", "WWW", "SSS" };
		for (i = 0; i < 7; ++i)
			for (z = 0; z < 3; ++z)
				put(c, x, 2 + i, 1 + z, rows[i][z] == 'W' ? BLOCK_ORANGE_WOOL : rows[i][z] == 'C' ? BLOCK_CARVED_SANDSTONE : BLOCK_SMOOTH_SANDSTONE);
	}
	for (x = 2; x <= w - 3; x += w - 5) {
		static const char *const rows[7] = { "SWS", "SWS", "WCW", "SWS", "WCW", "WWW", "SSS" };
		for (i = 0; i < 7; ++i)
			for (z = 0; z < 3; ++z)
				put(c, x - 1 + z, 2 + i, 0, rows[i][z] == 'W' ? BLOCK_ORANGE_WOOL : rows[i][z] == 'C' ? BLOCK_CARVED_SANDSTONE : BLOCK_SMOOTH_SANDSTONE);
	}
	fill(c, 8, 4, 0, 12, 6, 0, BLOCK_SMOOTH_SANDSTONE, BLOCK_SMOOTH_SANDSTONE, 0);
	put(c, 8, 6, 0, BLOCK_AIR);
	put(c, 12, 6, 0, BLOCK_AIR);
	put(c, 9, 5, 0, BLOCK_ORANGE_WOOL);
	put(c, 10, 5, 0, BLOCK_CARVED_SANDSTONE);
	put(c, 11, 5, 0, BLOCK_ORANGE_WOOL);
	/* the shaft, its chamber and the trap */
	fill(c, 8, -14, 8, 12, -11, 12, BLOCK_SMOOTH_SANDSTONE, BLOCK_SMOOTH_SANDSTONE, 0);
	fill(c, 8, -10, 8, 12, -10, 12, BLOCK_CARVED_SANDSTONE, BLOCK_CARVED_SANDSTONE, 0);
	fill(c, 8, -9, 8, 12, -9, 12, BLOCK_SMOOTH_SANDSTONE, BLOCK_SMOOTH_SANDSTONE, 0);
	fill(c, 8, -8, 8, 12, -1, 12, BLOCK_SANDSTONE, BLOCK_SANDSTONE, 0);
	clear(c, 9, -11, 9, 11, -1, 11);
	put(c, 10, -11, 10, BLOCK_STONE_PLATE);
	fill(c, 9, -13, 9, 11, -13, 11, BLOCK_TNT, BLOCK_AIR, 0);
	for (i = 0; i < 4; ++i) {
		/* the alcove of each chest, on the four sides of the chamber */
		int ox = i == 0 ? -1 : i == 1 ? 1 : 0, oz = i == 2 ? -1 : i == 3 ? 1 : 0;
		put(c, 10 + ox * 2, -11, 10 + oz * 2, BLOCK_AIR);
		put(c, 10 + ox * 2, -10, 10 + oz * 2, BLOCK_AIR);
		put(c, 10 + ox * 3, -10, 10 + oz * 3, BLOCK_CARVED_SANDSTONE);
		put(c, 10 + ox * 3, -11, 10 + oz * 3, BLOCK_SMOOTH_SANDSTONE);
	}
	for (i = 0; i < 4; ++i) {
		static const s8 at[4][2] = { { 10, 12 }, { 8, 10 }, { 10, 8 }, { 12, 10 } };
		int rolls = 2 + rand_int(&c->rng, 5);
		chest_at(c, wx(p, at[i][0], at[i][1]), wy(p, -11), wz(p, at[i][0], at[i][1]), temple_loot, TEMPLE_LOOT, rolls);
	}
}

/* ComponentScatteredFeaturePieces.Stones: mossy six times in ten. */
static void stones(Ctx *c, int x0, int y0, int z0, int x1, int y1, int z1)
{
	int x, y, z;
	for (y = y0; y <= y1; ++y)
		for (x = x0; x <= x1; ++x)
			for (z = z0; z <= z1; ++z) put(c, x, y, z, rand_float(&c->rng) < 0.4f ? BLOCK_COBBLESTONE : BLOCK_MOSSY_COBBLESTONE);
}

/* A hook on the wall at (-lx, -lz) from it, facing along (lx, lz). */
static void trip_hook(const Ctx *c, int x, int y, int z, int lx, int lz) { put_data(c, x, y, z, BLOCK_TRIPWIRE_HOOK, side_of(c->p, -lx, -lz)); }

static void jungle_temple(Ctx *c)
{
	const Piece *p = c->p;
	const int w = 12, d = 15;
	int i, x, z, rolls;
	stones(c, 0, -4, 0, w - 1, 0, d - 1);
	stones(c, 2, 1, 2, 9, 2, 2);
	stones(c, 2, 1, 12, 9, 2, 12);
	stones(c, 2, 1, 3, 2, 2, 11);
	stones(c, 9, 1, 3, 9, 2, 11);
	stones(c, 1, 3, 1, 10, 6, 1);
	stones(c, 1, 3, 13, 10, 6, 13);
	stones(c, 1, 3, 2, 1, 6, 12);
	stones(c, 10, 3, 2, 10, 6, 12);
	stones(c, 2, 3, 2, 9, 3, 12);
	stones(c, 2, 6, 2, 9, 6, 12);
	stones(c, 3, 7, 3, 8, 7, 11);
	stones(c, 4, 8, 4, 7, 8, 10);
	clear(c, 3, 1, 3, 8, 2, 11);
	clear(c, 4, 3, 6, 7, 3, 9);
	clear(c, 2, 4, 2, 9, 5, 12);
	clear(c, 4, 6, 5, 7, 6, 9);
	clear(c, 5, 7, 6, 6, 7, 8);
	clear(c, 5, 1, 2, 6, 2, 2);
	clear(c, 5, 2, 12, 6, 2, 12);
	clear(c, 5, 5, 1, 6, 5, 1);
	clear(c, 5, 5, 13, 6, 5, 13);
	put(c, 1, 5, 5, BLOCK_AIR);
	put(c, 10, 5, 5, BLOCK_AIR);
	put(c, 1, 5, 9, BLOCK_AIR);
	put(c, 10, 5, 9, BLOCK_AIR);
	for (z = 0; z <= 14; z += 14) {
		stones(c, 2, 4, z, 2, 5, z);
		stones(c, 4, 4, z, 4, 5, z);
		stones(c, 7, 4, z, 7, 5, z);
		stones(c, 9, 4, z, 9, 5, z);
	}
	stones(c, 5, 6, 0, 6, 6, 0);
	for (x = 0; x <= 11; x += 11) {
		for (z = 2; z <= 12; z += 2) stones(c, x, 4, z, x, 5, z);
		stones(c, x, 6, 5, x, 6, 5);
		stones(c, x, 6, 9, x, 6, 9);
	}
	stones(c, 2, 7, 2, 2, 9, 2);
	stones(c, 9, 7, 2, 9, 9, 2);
	stones(c, 2, 7, 12, 2, 9, 12);
	stones(c, 9, 7, 12, 9, 9, 12);
	stones(c, 4, 9, 4, 4, 9, 4);
	stones(c, 7, 9, 4, 7, 9, 4);
	stones(c, 4, 9, 10, 4, 9, 10);
	stones(c, 7, 9, 10, 7, 9, 10);
	stones(c, 5, 9, 7, 6, 9, 7);
	put_stairs(c, BLOCK_COBBLE_STAIRS, 0, 1, 5, 9, 6);
	put_stairs(c, BLOCK_COBBLE_STAIRS, 0, 1, 6, 9, 6);
	put_stairs(c, BLOCK_COBBLE_STAIRS, 0, -1, 5, 9, 8);
	put_stairs(c, BLOCK_COBBLE_STAIRS, 0, -1, 6, 9, 8);
	for (x = 4; x <= 7; ++x) put_stairs(c, BLOCK_COBBLE_STAIRS, 0, 1, x, 0, 0);
	for (i = 1; i <= 3; ++i) {
		put_stairs(c, BLOCK_COBBLE_STAIRS, 0, 1, 4, i, 7 + i);
		put_stairs(c, BLOCK_COBBLE_STAIRS, 0, 1, 7, i, 7 + i);
	}
	stones(c, 4, 1, 9, 4, 1, 9);
	stones(c, 7, 1, 9, 7, 1, 9);
	stones(c, 4, 1, 10, 7, 2, 10);
	stones(c, 5, 4, 5, 6, 4, 5);
	put_stairs(c, BLOCK_COBBLE_STAIRS, 1, 0, 4, 4, 5);
	put_stairs(c, BLOCK_COBBLE_STAIRS, -1, 0, 7, 4, 5);
	for (i = 0; i < 4; ++i) {
		put_stairs(c, BLOCK_COBBLE_STAIRS, 0, -1, 5, -i, 6 + i);
		put_stairs(c, BLOCK_COBBLE_STAIRS, 0, -1, 6, -i, 6 + i);
		clear(c, 5, -i, 7 + i, 6, -i, 9 + i);
	}
	clear(c, 1, -3, 12, 10, -1, 13);
	clear(c, 1, -3, 1, 3, -1, 13);
	clear(c, 1, -3, 1, 9, -1, 5);
	for (z = 1; z <= 13; z += 2) stones(c, 1, -3, z, 1, -2, z);
	for (z = 2; z <= 12; z += 2) stones(c, 1, -1, z, 3, -1, z);
	stones(c, 2, -2, 1, 5, -2, 1);
	stones(c, 7, -2, 1, 9, -2, 1);
	stones(c, 6, -3, 1, 6, -3, 1);
	stones(c, 6, -1, 1, 6, -1, 1);
	/* the first wire across the corridor, and its dispenser */
	trip_hook(c, 1, -3, 8, 1, 0);
	trip_hook(c, 4, -3, 8, -1, 0);
	put_data(c, 2, -3, 8, BLOCK_TRIPWIRE, 0);
	put_data(c, 3, -3, 8, BLOCK_TRIPWIRE, 0);
	for (z = 1; z <= 7; ++z) put(c, 5, -3, z, BLOCK_REDSTONE_WIRE);
	put(c, 4, -3, 1, BLOCK_REDSTONE_WIRE);
	put(c, 3, -3, 1, BLOCK_MOSSY_COBBLESTONE);
	rolls = 2;
	if (inside(c, 3, -2, 1)) {
		put_data(c, 3, -2, 1, BLOCK_DISPENSER, face_of(p, 0, 1) | 16);
		loot_at(c, wx(p, 3, 1), wy(p, -2), wz(p, 3, 1), temple_arrows, 1, rolls);
	}
	put(c, 3, -2, 2, BLOCK_VINE_WEST + side_of(p, 0, -1));
	/* the second wire before the chest */
	trip_hook(c, 7, -3, 1, 0, 1);
	trip_hook(c, 7, -3, 5, 0, -1);
	for (z = 2; z <= 4; ++z) put_data(c, 7, -3, z, BLOCK_TRIPWIRE, 0);
	put(c, 8, -3, 6, BLOCK_REDSTONE_WIRE);
	put(c, 9, -3, 6, BLOCK_REDSTONE_WIRE);
	put(c, 9, -3, 5, BLOCK_REDSTONE_WIRE);
	put(c, 9, -3, 4, BLOCK_MOSSY_COBBLESTONE);
	put(c, 9, -2, 4, BLOCK_REDSTONE_WIRE);
	if (inside(c, 9, -2, 3)) {
		put_data(c, 9, -2, 3, BLOCK_DISPENSER, face_of(p, -1, 0) | 16);
		loot_at(c, wx(p, 9, 3), wy(p, -2), wz(p, 9, 3), temple_arrows, 1, rolls);
	}
	put(c, 8, -1, 3, BLOCK_VINE_WEST + side_of(p, 1, 0));
	put(c, 8, -2, 3, BLOCK_VINE_WEST + side_of(p, 1, 0));
	rolls = 2 + rand_int(&c->rng, 5);
	chest_at(c, wx(p, 8, 3), wy(p, -3), wz(p, 8, 3), temple_loot, TEMPLE_LOOT, rolls);
	put(c, 9, -3, 2, BLOCK_MOSSY_COBBLESTONE);
	put(c, 8, -3, 1, BLOCK_MOSSY_COBBLESTONE);
	put(c, 4, -3, 5, BLOCK_MOSSY_COBBLESTONE);
	put(c, 5, -2, 5, BLOCK_MOSSY_COBBLESTONE);
	put(c, 5, -1, 5, BLOCK_MOSSY_COBBLESTONE);
	put(c, 6, -3, 5, BLOCK_MOSSY_COBBLESTONE);
	put(c, 7, -2, 5, BLOCK_MOSSY_COBBLESTONE);
	put(c, 7, -1, 5, BLOCK_MOSSY_COBBLESTONE);
	put(c, 8, -3, 5, BLOCK_MOSSY_COBBLESTONE);
	stones(c, 9, -1, 1, 9, -1, 5);
	/* the lever puzzle and the hidden chest */
	clear(c, 8, -3, 8, 10, -1, 10);
	for (x = 8; x <= 10; ++x) {
		put(c, x, -2, 11, BLOCK_CARVED_STONEBRICK);
		put_data(c, x, -2, 12, BLOCK_LEVER, face_of(p, 0, -1));
	}
	stones(c, 8, -3, 8, 8, -3, 10);
	stones(c, 10, -3, 8, 10, -3, 10);
	put(c, 10, -2, 9, BLOCK_MOSSY_COBBLESTONE);
	put(c, 8, -2, 9, BLOCK_REDSTONE_WIRE);
	put(c, 8, -2, 10, BLOCK_REDSTONE_WIRE);
	put(c, 10, -1, 9, BLOCK_REDSTONE_WIRE);
	put_data(c, 9, -2, 8, BLOCK_STICKY_PISTON, 0 | 16); /* up */
	put_data(c, 10, -2, 8, BLOCK_STICKY_PISTON, face_of(p, -1, 0) | 16);
	put_data(c, 10, -1, 8, BLOCK_STICKY_PISTON, face_of(p, -1, 0) | 16);
	put_data(c, 10, -2, 10, BLOCK_REPEATER_OFF, side_of(p, 0, -1));
	rolls = 2 + rand_int(&c->rng, 5);
	chest_at(c, wx(p, 9, 10), wy(p, -3), wz(p, 9, 10), temple_loot, TEMPLE_LOOT, rolls);
}

static void witch_hut(Ctx *c)
{
	const Piece *p = c->p;
	int x, z;
	fill(c, 1, 1, 1, 5, 1, 7, BLOCK_SPRUCE_PLANKS, BLOCK_SPRUCE_PLANKS, 0);
	fill(c, 1, 4, 2, 5, 4, 7, BLOCK_SPRUCE_PLANKS, BLOCK_SPRUCE_PLANKS, 0);
	fill(c, 2, 1, 0, 4, 1, 0, BLOCK_SPRUCE_PLANKS, BLOCK_SPRUCE_PLANKS, 0);
	fill(c, 2, 2, 2, 3, 3, 2, BLOCK_SPRUCE_PLANKS, BLOCK_SPRUCE_PLANKS, 0);
	fill(c, 1, 2, 3, 1, 3, 6, BLOCK_SPRUCE_PLANKS, BLOCK_SPRUCE_PLANKS, 0);
	fill(c, 5, 2, 3, 5, 3, 6, BLOCK_SPRUCE_PLANKS, BLOCK_SPRUCE_PLANKS, 0);
	fill(c, 2, 2, 7, 4, 3, 7, BLOCK_SPRUCE_PLANKS, BLOCK_SPRUCE_PLANKS, 0);
	for (x = 1; x <= 5; x += 4)
		for (z = 2; z <= 7; z += 5) fill(c, x, 0, z, x, 3, z, BLOCK_LOG, BLOCK_LOG, 0);
	put(c, 2, 3, 2, BLOCK_OAK_FENCE);
	put(c, 3, 3, 7, BLOCK_OAK_FENCE);
	put(c, 1, 3, 4, BLOCK_AIR);
	put(c, 5, 3, 4, BLOCK_AIR);
	put(c, 5, 3, 5, BLOCK_AIR);
	put_data(c, 1, 3, 5, BLOCK_FLOWER_POT, POT_PLANT_COUNT); /* a red mushroom */
	put(c, 3, 2, 6, BLOCK_CRAFTING_TABLE);
	put_data(c, 4, 2, 6, BLOCK_CAULDRON, 0);
	put(c, 1, 2, 1, BLOCK_OAK_FENCE);
	put(c, 5, 2, 1, BLOCK_OAK_FENCE);
	for (x = 0; x <= 6; ++x) {
		put_stairs(c, BLOCK_SPRUCE_STAIRS, 0, 1, x, 4, 1);
		put_stairs(c, BLOCK_SPRUCE_STAIRS, 0, -1, x, 4, 8);
	}
	for (z = 2; z <= 7; ++z) {
		put_stairs(c, BLOCK_SPRUCE_STAIRS, 1, 0, 0, 4, z);
		put_stairs(c, BLOCK_SPRUCE_STAIRS, -1, 0, 6, 4, z);
	}
	for (z = 2; z <= 7; z += 5)
		for (x = 1; x <= 5; x += 4) fill_down(c, x, -1, z, BLOCK_LOG);
	mob_at(c, wx(p, 2, 5), wy(p, 2), wz(p, 2, 5), MOB_WITCH);
}

/* The scattered features within reach of the chunk: none is wider than two. */
#define TEMPLE_ORIGINS 9

static Start *temple_near(const WorldChunk *chunk, int n, int *busy) { return temple_start(chunk->chunk_x - 2 + n / 3, chunk->chunk_z - 2 + n % 3, busy); }

/* Finds the temples in reach, a part at a time. Returns 1 while there is more to do. */
static int temples_prepare(const WorldChunk *chunk)
{
	int n, busy = 0;
	for (n = 0; n < TEMPLE_ORIGINS; ++n) {
		temple_near(chunk, n, &busy);
		if (busy) return 1;
	}
	return 0;
}

/* Writes the temples: one a call, or all when whole is set. */
static int temples(WorldChunk *chunk, int whole)
{
	Box clip = chunk_box(chunk);
	int n;
	for (n = chunk->structure_origin; n < TEMPLE_ORIGINS; ++n) {
		int busy = 0;
		Start *s = temple_near(chunk, n, whole ? NULL : &busy);
		Ctx c;
		if (busy) {
			chunk->structure_origin = (u16)n;
			return 1;
		}
		if (!s || !box_hits(&s->box, &clip)) continue;
		c.chunk = chunk;
		c.clip = clip;
		c.start = s;
		c.p = &s->pieces[0];
		jrand_set_seed(&c.rng, cell_seed(c.p->box.x0, 0, c.p->box.z0, 300));
		if (s->variant == TEMPLE_DESERT) desert_temple(&c);
		else if (s->variant == TEMPLE_JUNGLE) jungle_temple(&c);
		else witch_hut(&c);
		if (!whole) {
			chunk->structure_origin = (u16)(n + 1);
			return 1;
		}
	}
	chunk->structure_origin = 0;
	return 0;
}

/* While the ground under a hut is not known yet, this answers no and works out one part of it. */
int structure_witch_hut(int x, int y, int z)
{
	int cx, cz, busy = 0;
	for (cx = chunk_coordinate(x) - 1; cx <= chunk_coordinate(x); ++cx)
		for (cz = chunk_coordinate(z) - 1; cz <= chunk_coordinate(z); ++cz) {
			Start *s = temple_start(cx, cz, &busy);
			if (busy) return 0;
			if (s && s->variant == TEMPLE_HUT && box_holds(&s->pieces[0].box, x, y, z)) return 1;
		}
	return 0;
}
