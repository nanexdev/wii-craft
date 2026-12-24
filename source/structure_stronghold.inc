/* StructureStrongholdPieces and MapGenStronghold of 1.7.10. */

enum { SH_STRAIGHT, SH_PRISON, SH_LEFT, SH_RIGHT, SH_CROSSING, SH_STAIRS_STRAIGHT, SH_STAIRS, SH_FIVE, SH_CHEST, SH_LIBRARY, SH_PORTAL, SH_FILLER, SH_TYPES };
enum { DOOR_OPENING, DOOR_WOOD, DOOR_GRATES, DOOR_IRON };
enum { SH_EXIT_LEFT = 1, SH_EXIT_RIGHT = 2, SH_EXIT_LEFT_HIGH = 4, SH_EXIT_RIGHT_HIGH = 8, SH_TALL = 1 };

#define STRONGHOLDS 3
#define SH_PENDING 256

static const LootEntry corridor_loot[] = {
	{ ITEM_ENDER_PEARL, 1, 1, 10 }, { ITEM_DIAMOND, 1, 3, 3 }, { ITEM_IRON_INGOT, 1, 5, 10 }, { ITEM_GOLD_INGOT, 1, 3, 5 }, { ITEM_REDSTONE, 4, 9, 5 },
	{ ITEM_BREAD, 1, 3, 15 }, { ITEM_APPLE, 1, 3, 15 }, { ITEM_IRON_PICKAXE, 1, 1, 5 }, { ITEM_IRON_SWORD, 1, 1, 5 }, { ITEM_IRON_CHESTPLATE, 1, 1, 5 },
	{ ITEM_IRON_HELMET, 1, 1, 5 }, { ITEM_IRON_LEGGINGS, 1, 1, 5 }, { ITEM_IRON_BOOTS, 1, 1, 5 }, { ITEM_GOLDEN_APPLE, 1, 1, 1 }, { ITEM_SADDLE, 1, 1, 1 },
	{ ITEM_IRON_HORSE_ARMOR, 1, 1, 1 }, { ITEM_GOLD_HORSE_ARMOR, 1, 1, 1 }, { ITEM_DIAMOND_HORSE_ARMOR, 1, 1, 1 }, { ITEM_ENCHANTED_BOOK, 1, 1, 1 },
};
static const LootEntry crossing_loot[] = {
	{ ITEM_IRON_INGOT, 1, 5, 10 }, { ITEM_GOLD_INGOT, 1, 3, 5 }, { ITEM_REDSTONE, 4, 9, 5 }, { ITEM_COAL, 3, 8, 10 }, { ITEM_BREAD, 1, 3, 15 },
	{ ITEM_APPLE, 1, 3, 15 }, { ITEM_IRON_PICKAXE, 1, 1, 1 }, { ITEM_ENCHANTED_BOOK, 1, 1, 1 },
};
static const LootEntry library_loot[] = {
	{ ITEM_BOOK, 1, 3, 20 }, { ITEM_PAPER, 2, 7, 20 }, { ITEM_EMPTY_MAP, 1, 1, 1 }, { ITEM_COMPASS, 1, 1, 1 }, { ITEM_ENCHANTED_BOOK, 1, 5, 2 },
};
#define LOOT_COUNT(table) ((int)(sizeof table / sizeof table[0]))

/* PieceWeight, in the order of the list: the type, its weight, how many at most (0 for any), and the depth it must be beyond. */
static const struct { u8 type, weight, limit, depth; } sh_weights[] = {
	{ SH_STRAIGHT, 40, 0, 0 }, { SH_PRISON, 5, 5, 0 }, { SH_LEFT, 20, 0, 0 }, { SH_RIGHT, 20, 0, 0 }, { SH_CROSSING, 10, 6, 0 }, { SH_STAIRS_STRAIGHT, 5, 5, 0 },
	{ SH_STAIRS, 5, 5, 0 }, { SH_FIVE, 5, 4, 0 }, { SH_CHEST, 5, 4, 0 }, { SH_LIBRARY, 10, 2, 4 }, { SH_PORTAL, 20, 1, 5 },
};
#define SH_WEIGHTS ((int)(sizeof sh_weights / sizeof sh_weights[0]))

/* The state of one stronghold while it is laid out. */
static struct {
	u8 count[SH_WEIGHTS], gone[SH_WEIGHTS];
	int last, imposed, portal;
	u16 pending[SH_PENDING];
	int pending_count;
} sh;

static int sh_box(const Start *s, JavaRandom *rng, int type, int x, int y, int z, int dir, Box *box, int *tall)
{
	static const s8 shape[SH_PORTAL + 1][6] = {
		{ -1, -1, 0, 5, 5, 7 }, { -1, -1, 0, 9, 5, 11 }, { -1, -1, 0, 5, 5, 5 }, { -1, -1, 0, 5, 5, 5 }, { -4, -1, 0, 11, 7, 11 }, { -1, -7, 0, 5, 11, 8 },
		{ -1, -7, 0, 5, 11, 5 }, { -4, -3, 0, 10, 9, 11 }, { -1, -1, 0, 5, 5, 7 }, { -4, -1, 0, 14, 11, 15 }, { -4, -1, 0, 11, 8, 16 },
	};
	const s8 *d = shape[type];
	(void)rng;
	*box = box_facing(x, y, z, d[0], d[1], d[2], d[3], d[4], d[5], dir);
	*tall = 1;
	if (box->y0 > 10 && !intersects(s, box)) return 1;
	if (type != SH_LIBRARY) return 0;
	/* a library that does not fit comes without its gallery */
	*box = box_facing(x, y, z, d[0], d[1], d[2], d[3], 6, d[5], dir);
	*tall = 0;
	return box->y0 > 10 && !intersects(s, box);
}

/* One piece of the given weight entry, or 0 when it does not fit. */
static int sh_make(Start *s, JavaRandom *rng, int type, int x, int y, int z, int dir, int depth)
{
	Piece p = { 0 };
	int tall;
	if (!sh_box(s, rng, type, x, y, z, dir, &p.box, &tall)) return 0;
	p.type = (u8)type;
	p.dir = (s8)dir;
	p.depth = (u8)depth;
	if (type != SH_PORTAL) {
		int roll = rand_int(rng, 5);
		p.extra = (u8)(roll <= 1 ? DOOR_OPENING : roll - 1);
	} else sh.portal = 1;
	if (type == SH_STRAIGHT) {
		if (rand_int(rng, 2) == 0) p.flags |= SH_EXIT_LEFT;
		if (rand_int(rng, 2) == 0) p.flags |= SH_EXIT_RIGHT;
	} else if (type == SH_CROSSING) {
		p.flags = (u8)rand_int(rng, 5);
	} else if (type == SH_FIVE) {
		if (jrand_next(rng, 1)) p.flags |= SH_EXIT_LEFT;
		if (jrand_next(rng, 1)) p.flags |= SH_EXIT_LEFT_HIGH;
		if (jrand_next(rng, 1)) p.flags |= SH_EXIT_RIGHT;
		if (rand_int(rng, 3) > 0) p.flags |= SH_EXIT_RIGHT_HIGH;
	} else if (type == SH_LIBRARY) {
		p.flags = tall ? SH_TALL : 0;
	}
	return add_piece(s, &p) >= 0;
}

/* The next piece by weight, after StructureStrongholdPieces.getNextValidComponent. */
static int sh_pick(Start *s, JavaRandom *rng, int x, int y, int z, int dir, int depth)
{
	int i, total = 0, limited = 0, tries;
	for (i = 0; i < SH_WEIGHTS; ++i) {
		if (sh.gone[i]) continue;
		if (sh_weights[i].limit && sh.count[i] < sh_weights[i].limit) limited = 1;
		total += sh_weights[i].weight;
	}
	if (!limited) return 0;
	if (sh.imposed >= 0) {
		int type = sh.imposed;
		sh.imposed = -1;
		if (sh_make(s, rng, type, x, y, z, dir, depth)) return 1;
	}
	for (tries = 0; tries < 5; ++tries) {
		int roll = rand_int(rng, total);
		for (i = 0; i < SH_WEIGHTS; ++i) {
			if (sh.gone[i]) continue;
			roll -= sh_weights[i].weight;
			if (roll >= 0) continue;
			if ((sh_weights[i].limit && sh.count[i] >= sh_weights[i].limit) || depth <= sh_weights[i].depth - (sh_weights[i].depth == 0) || i == sh.last) break;
			if (sh_make(s, rng, sh_weights[i].type, x, y, z, dir, depth)) {
				++sh.count[i];
				sh.last = i;
				if (sh_weights[i].limit && sh.count[i] >= sh_weights[i].limit) sh.gone[i] = 1;
				return 1;
			}
		}
	}
	/* nothing fits: a stub of corridor that runs into what is in the way */
	{
		Box box = box_facing(x, y, z, -1, -1, 0, 5, 5, 4, dir);
		int k, len;
		for (k = 0; k < s->count && !box_hits(&s->pieces[k].box, &box); ++k) {}
		if (k == s->count || s->pieces[k].box.y0 != box.y0) return 0;
		for (len = 3; len >= 1; --len) {
			Box shorter = box_facing(x, y, z, -1, -1, 0, 5, 5, len - 1, dir);
			if (!box_hits(&s->pieces[k].box, &shorter)) {
				Piece p = { 0 };
				p.type = SH_FILLER;
				p.dir = (s8)dir;
				p.depth = (u8)depth;
				p.box = box_facing(x, y, z, -1, -1, 0, 5, 5, len, dir);
				if (p.box.y0 <= 1) return 0;
				p.extra = (u8)(dir == 2 || dir == 0 ? p.box.z1 - p.box.z0 + 1 : p.box.x1 - p.box.x0 + 1);
				return add_piece(s, &p) >= 0;
			}
		}
	}
	return 0;
}

static void sh_extend(Start *s, JavaRandom *rng, int x, int y, int z, int dir, int depth)
{
	if (depth > 50 || abs(x - s->pieces[0].box.x0) > 112 || abs(z - s->pieces[0].box.z0) > 112 || sh.pending_count >= SH_PENDING) return;
	if (sh_pick(s, rng, x, y, z, dir, depth + 1)) sh.pending[sh.pending_count++] = (u16)(s->count - 1);
}

/* getNextComponentNormal, X and Z: onward, to the low side and to the high side, ox along the wall and oy up. */
static void sh_forward(Start *s, JavaRandom *rng, const Piece *p, int ox, int oy)
{
	const Box *b = &p->box;
	switch (p->dir) {
	case 2: sh_extend(s, rng, b->x0 + ox, b->y0 + oy, b->z0 - 1, 2, p->depth); break;
	case 0: sh_extend(s, rng, b->x0 + ox, b->y0 + oy, b->z1 + 1, 0, p->depth); break;
	case 1: sh_extend(s, rng, b->x0 - 1, b->y0 + oy, b->z0 + ox, 1, p->depth); break;
	default: sh_extend(s, rng, b->x1 + 1, b->y0 + oy, b->z0 + ox, 3, p->depth); break;
	}
}

static void sh_low_side(Start *s, JavaRandom *rng, const Piece *p, int oy, int oz)
{
	const Box *b = &p->box;
	if (p->dir == 2 || p->dir == 0) sh_extend(s, rng, b->x0 - 1, b->y0 + oy, b->z0 + oz, 1, p->depth);
	else sh_extend(s, rng, b->x0 + oz, b->y0 + oy, b->z0 - 1, 2, p->depth);
}

static void sh_high_side(Start *s, JavaRandom *rng, const Piece *p, int oy, int oz)
{
	const Box *b = &p->box;
	if (p->dir == 2 || p->dir == 0) sh_extend(s, rng, b->x1 + 1, b->y0 + oy, b->z0 + oz, 3, p->depth);
	else sh_extend(s, rng, b->x0 + oz, b->y0 + oy, b->z1 + 1, 0, p->depth);
}

static void sh_grow(Start *s, JavaRandom *rng, const Piece p)
{
	switch (p.type) {
	case SH_STRAIGHT:
		sh_forward(s, rng, &p, 1, 1);
		if (p.flags & SH_EXIT_LEFT) sh_low_side(s, rng, &p, 1, 2);
		if (p.flags & SH_EXIT_RIGHT) sh_high_side(s, rng, &p, 1, 2);
		break;
	case SH_PRISON: case SH_STAIRS_STRAIGHT: case SH_STAIRS: case SH_CHEST:
		sh_forward(s, rng, &p, 1, 1);
		break;
	case SH_LEFT:
		if (p.dir == 2 || p.dir == 3) sh_low_side(s, rng, &p, 1, 1);
		else sh_high_side(s, rng, &p, 1, 1);
		break;
	case SH_RIGHT:
		if (p.dir == 2 || p.dir == 3) sh_high_side(s, rng, &p, 1, 1);
		else sh_low_side(s, rng, &p, 1, 1);
		break;
	case SH_CROSSING:
		sh_forward(s, rng, &p, 4, 1);
		sh_low_side(s, rng, &p, 1, 4);
		sh_high_side(s, rng, &p, 1, 4);
		break;
	case SH_FIVE: {
		int low = 3, high = 5;
		if (p.dir == 1 || p.dir == 2) { low = 5; high = 3; }
		sh_forward(s, rng, &p, 5, 1);
		if (p.flags & SH_EXIT_LEFT) sh_low_side(s, rng, &p, low, 1);
		if (p.flags & SH_EXIT_LEFT_HIGH) sh_low_side(s, rng, &p, high, 7);
		if (p.flags & SH_EXIT_RIGHT) sh_high_side(s, rng, &p, low, 1);
		if (p.flags & SH_EXIT_RIGHT_HIGH) sh_high_side(s, rng, &p, high, 7);
		break;
	}
	}
}

/* StructureStronghold.Start: lays it out again until it has its portal room. */
static void stronghold_build(Start *s, JavaRandom *rng)
{
	int attempt, height, top;
	for (attempt = 0; attempt < 32; ++attempt) {
		Piece start = { 0 };
		s->count = 0;
		memset(&sh, 0, sizeof sh);
		sh.last = -1;
		sh.imposed = -1;
		start.type = SH_STAIRS;
		start.dir = (s8)rand_int(rng, 4);
		start.box.x0 = (s->cx << 4) + 2;
		start.box.z0 = (s->cz << 4) + 2;
		start.box.x1 = start.box.x0 + 4;
		start.box.z1 = start.box.z0 + 4;
		start.box.y0 = 64;
		start.box.y1 = 74;
		start.extra = DOOR_OPENING;
		if (add_piece(s, &start) < 0) return;
		sh.imposed = SH_FIVE;
		sh_forward(s, rng, &start, 1, 1);
		while (sh.pending_count) {
			int i = rand_int(rng, sh.pending_count), piece = sh.pending[i];
			memmove(&sh.pending[i], &sh.pending[i + 1], (size_t)(sh.pending_count - i - 1) * sizeof sh.pending[0]);
			--sh.pending_count;
			sh_grow(s, rng, s->pieces[piece]);
		}
		if (sh.portal) break;
	}
	start_bounds(s);
	height = s->box.y1 - s->box.y0 + 1;
	top = height + 1;
	if (top < SEA_LEVEL - 10) top += rand_int(rng, SEA_LEVEL - 10 - top);
	start_shift(s, top - s->box.y1);
	s->used = 1;
}

/* StructureStrongholdPieces.Stones: the walls of a filled box, some cracked, mossy or with a silverfish inside; the inside is air. */
static void masonry(Ctx *c, int x0, int y0, int z0, int x1, int y1, int z1, int keep_air)
{
	int x, y, z;
	for (y = y0; y <= y1; ++y)
		for (x = x0; x <= x1; ++x)
			for (z = z0; z <= z1; ++z) {
				int block = BLOCK_AIR;
				if (keep_air && get(c, x, y, z) == BLOCK_AIR) continue;
				if (y == y0 || y == y1 || x == x0 || x == x1 || z == z0 || z == z1) {
					f32 r = rand_float(&c->rng);
					block = r < 0.2f ? BLOCK_CRACKED_STONEBRICK : r < 0.5f ? BLOCK_MOSSY_STONEBRICK : r < 0.55f ? BLOCK_STONE_BRICK_MONSTER_EGG : BLOCK_STONEBRICK;
				}
				put(c, x, y, z, block);
			}
}

static void box_of(const Ctx *c, int x0, int y0, int z0, int x1, int y1, int z1, int block) { fill(c, x0, y0, z0, x1, y1, z1, block, block, 0); }

/* Both halves of a door as vanilla leaves them in these frames: unturned, on the west edge of the cell. */
static void sh_door_leaf(const Ctx *c, int x, int y, int z, int block, int side)
{
	put_data(c, x, y, z, block, side * 4);
	put_data(c, x, y + 1, z, block, side * 4 | 1);
}

/* Stronghold.placeDoor */
static void sh_door(const Ctx *c, int type, int x, int y, int z)
{
	int i;
	static const s8 frame[7][2] = { { 0, 0 }, { 0, 1 }, { 0, 2 }, { 1, 2 }, { 2, 2 }, { 2, 1 }, { 2, 0 } };
	if (type == DOOR_OPENING) {
		clear(c, x, y, z, x + 2, y + 2, z);
		return;
	}
	if (type == DOOR_GRATES) {
		put(c, x + 1, y, z, BLOCK_AIR);
		put(c, x + 1, y + 1, z, BLOCK_AIR);
	}
	for (i = 0; i < 7; ++i) put(c, x + frame[i][0], y + frame[i][1], z, type == DOOR_GRATES ? BLOCK_IRON_BARS : BLOCK_STONEBRICK);
	if (type == DOOR_WOOD) sh_door_leaf(c, x + 1, y, z, BLOCK_OAK_DOOR, 0);
	if (type == DOOR_IRON) {
		sh_door_leaf(c, x + 1, y, z, BLOCK_IRON_DOOR, 0);
		put_data(c, x + 2, y + 1, z + 1, BLOCK_STONE_BUTTON, side_of(c->p, 0, -1));
		put_data(c, x + 2, y + 1, z - 1, BLOCK_STONE_BUTTON, side_of(c->p, 0, 1));
	}
}

static void sh_torch(const Ctx *c, int x, int y, int z, int lx, int lz) { put(c, x, y, z, BLOCK_TORCH_WEST + side_of(c->p, lx, lz)); }

/* A torch hung at random on the wall toward (lx, 0). */
static void sh_torch_chance(Ctx *c, int x, int y, int z, int lx) { put_chance(c, 0.1f, x, y, z, BLOCK_TORCH_WEST + side_of(c->p, lx, 0)); }

/* ComponentStronghold's room crossing: a torch pillar, a fountain, or a store with a loft. */
static void sh_crossing(Ctx *c)
{
	const Piece *p = c->p;
	int i;
	masonry(c, 0, 0, 0, 10, 6, 10, 1);
	sh_door(c, p->extra, 4, 1, 0);
	clear(c, 4, 1, 10, 6, 3, 10);
	clear(c, 0, 1, 4, 0, 3, 6);
	clear(c, 10, 1, 4, 10, 3, 6);
	if (p->flags == 0) {
		put(c, 5, 1, 5, BLOCK_STONEBRICK);
		put(c, 5, 2, 5, BLOCK_STONEBRICK);
		put(c, 5, 3, 5, BLOCK_STONEBRICK);
		sh_torch(c, 4, 3, 5, 1, 0);
		sh_torch(c, 6, 3, 5, -1, 0);
		sh_torch(c, 5, 3, 4, 0, 1);
		sh_torch(c, 5, 3, 6, 0, -1);
		for (i = 4; i <= 6; ++i) {
			put(c, 4, 1, i, BLOCK_STONE_SLAB);
			put(c, 6, 1, i, BLOCK_STONE_SLAB);
		}
		put(c, 5, 1, 4, BLOCK_STONE_SLAB);
		put(c, 5, 1, 6, BLOCK_STONE_SLAB);
	} else if (p->flags == 1) {
		for (i = 0; i < 5; ++i) {
			put(c, 3, 1, 3 + i, BLOCK_STONEBRICK);
			put(c, 7, 1, 3 + i, BLOCK_STONEBRICK);
			put(c, 3 + i, 1, 3, BLOCK_STONEBRICK);
			put(c, 3 + i, 1, 7, BLOCK_STONEBRICK);
		}
		put(c, 5, 1, 5, BLOCK_STONEBRICK);
		put(c, 5, 2, 5, BLOCK_STONEBRICK);
		put(c, 5, 3, 5, BLOCK_STONEBRICK);
		put(c, 5, 4, 5, BLOCK_WATER_SOURCE);
	} else if (p->flags == 2) {
		int x, z, rolls;
		for (i = 1; i <= 9; ++i) {
			put(c, 1, 3, i, BLOCK_COBBLESTONE);
			put(c, 9, 3, i, BLOCK_COBBLESTONE);
			put(c, i, 3, 1, BLOCK_COBBLESTONE);
			put(c, i, 3, 9, BLOCK_COBBLESTONE);
		}
		for (i = 1; i <= 3; i += 2) {
			put(c, 5, i, 4, BLOCK_COBBLESTONE);
			put(c, 5, i, 6, BLOCK_COBBLESTONE);
			put(c, 4, i, 5, BLOCK_COBBLESTONE);
			put(c, 6, i, 5, BLOCK_COBBLESTONE);
		}
		for (i = 1; i <= 3; ++i) {
			put(c, 4, i, 4, BLOCK_COBBLESTONE);
			put(c, 6, i, 4, BLOCK_COBBLESTONE);
			put(c, 4, i, 6, BLOCK_COBBLESTONE);
			put(c, 6, i, 6, BLOCK_COBBLESTONE);
		}
		sh_torch(c, 5, 3, 5, 0, 1);
		for (z = 2; z <= 8; ++z) {
			put(c, 2, 3, z, BLOCK_OAK_PLANKS);
			put(c, 3, 3, z, BLOCK_OAK_PLANKS);
			if (z <= 3 || z >= 7)
				for (x = 4; x <= 6; ++x) put(c, x, 3, z, BLOCK_OAK_PLANKS);
			put(c, 7, 3, z, BLOCK_OAK_PLANKS);
			put(c, 8, 3, z, BLOCK_OAK_PLANKS);
		}
		for (i = 1; i <= 3; ++i) put(c, 9, i, 3, BLOCK_LADDER_WEST + side_of(p, 1, 0));
		rolls = 1 + rand_int(&c->rng, 4);
		chest_at(c, wx(p, 3, 8), wy(p, 4), wz(p, 3, 8), crossing_loot, LOOT_COUNT(crossing_loot), rolls);
	}
}

static void sh_library(Ctx *c)
{
	const Piece *p = c->p;
	int tall = p->flags & SH_TALL, height = tall ? 11 : 6, x, y, z, i, rolls;
	masonry(c, 0, 0, 0, 13, height - 1, 14, 1);
	sh_door(c, p->extra, 4, 1, 0);
	fill_chance(c, 0.07f, 2, 1, 1, 11, 4, 13, BLOCK_COBWEB);
	for (z = 1; z <= 13; ++z) {
		int wall = (z - 1) % 4 == 0;
		box_of(c, 1, 1, z, 1, 4, z, wall ? BLOCK_OAK_PLANKS : BLOCK_BOOKSHELF);
		box_of(c, 12, 1, z, 12, 4, z, wall ? BLOCK_OAK_PLANKS : BLOCK_BOOKSHELF);
		if (wall) {
			sh_torch(c, 2, 3, z, -1, 0);
			sh_torch(c, 11, 3, z, 1, 0);
		}
		if (tall) {
			box_of(c, 1, 6, z, 1, 9, z, wall ? BLOCK_OAK_PLANKS : BLOCK_BOOKSHELF);
			box_of(c, 12, 6, z, 12, 9, z, wall ? BLOCK_OAK_PLANKS : BLOCK_BOOKSHELF);
		}
	}
	for (z = 3; z < 12; z += 2) {
		box_of(c, 3, 1, z, 4, 3, z, BLOCK_BOOKSHELF);
		box_of(c, 6, 1, z, 7, 3, z, BLOCK_BOOKSHELF);
		box_of(c, 9, 1, z, 10, 3, z, BLOCK_BOOKSHELF);
	}
	if (tall) {
		box_of(c, 1, 5, 1, 3, 5, 13, BLOCK_OAK_PLANKS);
		box_of(c, 10, 5, 1, 12, 5, 13, BLOCK_OAK_PLANKS);
		box_of(c, 4, 5, 1, 9, 5, 2, BLOCK_OAK_PLANKS);
		box_of(c, 4, 5, 12, 9, 5, 13, BLOCK_OAK_PLANKS);
		put(c, 9, 5, 11, BLOCK_OAK_PLANKS);
		put(c, 8, 5, 11, BLOCK_OAK_PLANKS);
		put(c, 9, 5, 10, BLOCK_OAK_PLANKS);
		box_of(c, 3, 6, 2, 3, 6, 12, BLOCK_OAK_FENCE);
		box_of(c, 10, 6, 2, 10, 6, 10, BLOCK_OAK_FENCE);
		box_of(c, 4, 6, 2, 9, 6, 2, BLOCK_OAK_FENCE);
		box_of(c, 4, 6, 12, 8, 6, 12, BLOCK_OAK_FENCE);
		put(c, 9, 6, 11, BLOCK_OAK_FENCE);
		put(c, 8, 6, 11, BLOCK_OAK_FENCE);
		put(c, 9, 6, 10, BLOCK_OAK_FENCE);
		for (y = 1; y <= 7; ++y) put(c, 10, y, 13, BLOCK_LADDER_WEST + side_of(p, 0, 1));
		/* the hanging lamp */
		for (y = 7; y <= 9; ++y) {
			put(c, 6, y, 7, BLOCK_OAK_FENCE);
			put(c, 7, y, 7, BLOCK_OAK_FENCE);
		}
		put(c, 5, 7, 7, BLOCK_OAK_FENCE);
		put(c, 8, 7, 7, BLOCK_OAK_FENCE);
		for (x = 6; x <= 7; ++x) {
			put(c, x, 7, 6, BLOCK_OAK_FENCE);
			put(c, x, 7, 8, BLOCK_OAK_FENCE);
		}
		/* a torch on each arm's end */
		put(c, 5, 8, 7, BLOCK_TORCH);
		put(c, 8, 8, 7, BLOCK_TORCH);
		for (i = 6; i <= 7; ++i) {
			put(c, i, 8, 6, BLOCK_TORCH);
			put(c, i, 8, 8, BLOCK_TORCH);
		}
	}
	rolls = 1 + rand_int(&c->rng, 4);
	chest_at(c, wx(p, 3, 5), wy(p, 3), wz(p, 3, 5), library_loot, LOOT_COUNT(library_loot), rolls);
	if (tall) {
		put(c, 12, 9, 1, BLOCK_AIR);
		rolls = 1 + rand_int(&c->rng, 4);
		chest_at(c, wx(p, 12, 1), wy(p, 8), wz(p, 12, 1), library_loot, LOOT_COUNT(library_loot), rolls);
	}
}

/* The twelve frames of the End portal, three to a side, each facing the middle; one in ten has its eye already. */
static void sh_frame(Ctx *c, int x, int z, int lx, int lz)
{
	int eye = rand_float(&c->rng) > 0.9f;
	put_data(c, x, 3, z, BLOCK_END_PORTAL_FRAME, side_of(c->p, lx, lz) | eye << 2);
}

static void sh_portal_room(Ctx *c)
{
	const Piece *p = c->p;
	int i;
	masonry(c, 0, 0, 0, 10, 7, 15, 0);
	sh_door(c, DOOR_GRATES, 4, 1, 0);
	masonry(c, 1, 6, 1, 1, 6, 14, 0);
	masonry(c, 9, 6, 1, 9, 6, 14, 0);
	masonry(c, 2, 6, 1, 8, 6, 2, 0);
	masonry(c, 2, 6, 14, 8, 6, 14, 0);
	masonry(c, 1, 1, 1, 2, 1, 4, 0);
	masonry(c, 8, 1, 1, 9, 1, 4, 0);
	box_of(c, 1, 1, 1, 1, 1, 3, BLOCK_LAVA_SOURCE);
	box_of(c, 9, 1, 1, 9, 1, 3, BLOCK_LAVA_SOURCE);
	masonry(c, 3, 1, 8, 7, 1, 12, 0);
	box_of(c, 4, 1, 9, 6, 1, 11, BLOCK_LAVA_SOURCE);
	for (i = 3; i < 14; i += 2) {
		box_of(c, 0, 3, i, 0, 4, i, BLOCK_IRON_BARS);
		box_of(c, 10, 3, i, 10, 4, i, BLOCK_IRON_BARS);
	}
	for (i = 2; i < 9; i += 2) box_of(c, i, 3, 15, i, 4, 15, BLOCK_IRON_BARS);
	masonry(c, 4, 1, 5, 6, 1, 7, 0);
	masonry(c, 4, 2, 6, 6, 2, 7, 0);
	masonry(c, 4, 3, 7, 6, 3, 7, 0);
	for (i = 4; i <= 6; ++i) {
		put_stairs(c, BLOCK_STONE_BRICK_STAIRS, 0, 1, i, 1, 4);
		put_stairs(c, BLOCK_STONE_BRICK_STAIRS, 0, 1, i, 2, 5);
		put_stairs(c, BLOCK_STONE_BRICK_STAIRS, 0, 1, i, 3, 6);
	}
	for (i = 4; i <= 6; ++i) sh_frame(c, i, 8, 0, 1);
	for (i = 4; i <= 6; ++i) sh_frame(c, i, 12, 0, -1);
	for (i = 9; i <= 11; ++i) sh_frame(c, 3, i, 1, 0);
	for (i = 9; i <= 11; ++i) sh_frame(c, 7, i, -1, 0);
	spawner_at(c, wx(p, 5, 6), wy(p, 3), wz(p, 5, 6), MOB_SILVERFISH);
}

static void stronghold_place(Ctx *c)
{
	const Piece *p = c->p;
	int i, y, z;
	if (p->type != SH_PORTAL && piece_wet(c)) return;
	switch (p->type) {
	case SH_STRAIGHT:
		masonry(c, 0, 0, 0, 4, 4, 6, 1);
		sh_door(c, p->extra, 1, 1, 0);
		sh_door(c, DOOR_OPENING, 1, 1, 6);
		sh_torch_chance(c, 1, 2, 1, -1);
		sh_torch_chance(c, 3, 2, 1, 1);
		sh_torch_chance(c, 1, 2, 5, -1);
		sh_torch_chance(c, 3, 2, 5, 1);
		if (p->flags & SH_EXIT_LEFT) clear(c, 0, 1, 2, 0, 3, 4);
		if (p->flags & SH_EXIT_RIGHT) clear(c, 4, 1, 2, 4, 3, 4);
		break;
	case SH_PRISON:
		masonry(c, 0, 0, 0, 8, 4, 10, 1);
		sh_door(c, p->extra, 1, 1, 0);
		clear(c, 1, 1, 10, 3, 3, 10);
		masonry(c, 4, 1, 1, 4, 3, 1, 0);
		masonry(c, 4, 1, 3, 4, 3, 3, 0);
		masonry(c, 4, 1, 7, 4, 3, 7, 0);
		masonry(c, 4, 1, 9, 4, 3, 9, 0);
		box_of(c, 4, 1, 4, 4, 3, 6, BLOCK_IRON_BARS);
		box_of(c, 5, 1, 5, 7, 3, 5, BLOCK_IRON_BARS);
		put(c, 4, 3, 2, BLOCK_IRON_BARS);
		put(c, 4, 3, 8, BLOCK_IRON_BARS);
		sh_door_leaf(c, 4, 1, 2, BLOCK_IRON_DOOR, side_of(p, 0, -1));
		sh_door_leaf(c, 4, 1, 8, BLOCK_IRON_DOOR, side_of(p, 0, -1));
		break;
	case SH_LEFT:
	case SH_RIGHT: {
		int low = p->dir == 2 || p->dir == 3;
		if (p->type == SH_RIGHT) low = !low;
		masonry(c, 0, 0, 0, 4, 4, 4, 1);
		sh_door(c, p->extra, 1, 1, 0);
		if (low) clear(c, 0, 1, 1, 0, 3, 3);
		else clear(c, 4, 1, 1, 4, 3, 3);
		break;
	}
	case SH_CROSSING:
		sh_crossing(c);
		break;
	case SH_STAIRS_STRAIGHT:
		masonry(c, 0, 0, 0, 4, 10, 7, 1);
		sh_door(c, p->extra, 1, 7, 0);
		sh_door(c, DOOR_OPENING, 1, 1, 7);
		for (i = 0; i < 6; ++i)
			for (z = 1; z <= 3; ++z) {
				put_stairs(c, BLOCK_COBBLE_STAIRS, 0, -1, z, 6 - i, 1 + i);
				if (i < 5) put(c, z, 5 - i, 1 + i, BLOCK_STONEBRICK);
			}
		break;
	case SH_STAIRS: {
		/* the steps wind down, x y z and whether it is a half step */
		static const s8 spiral[17][4] = {
			{ 2, 6, 1, 0 }, { 1, 5, 1, 0 }, { 1, 6, 1, 1 }, { 1, 5, 2, 0 }, { 1, 4, 3, 0 }, { 1, 5, 3, 1 }, { 2, 4, 3, 0 }, { 3, 3, 3, 0 }, { 3, 4, 3, 1 },
			{ 3, 3, 2, 0 }, { 3, 2, 1, 0 }, { 3, 3, 1, 1 }, { 2, 2, 1, 0 }, { 1, 1, 1, 0 }, { 1, 2, 1, 1 }, { 1, 1, 2, 0 }, { 1, 1, 3, 1 },
		};
		masonry(c, 0, 0, 0, 4, 10, 4, 1);
		sh_door(c, p->extra, 1, 7, 0);
		sh_door(c, DOOR_OPENING, 1, 1, 4);
		for (i = 0; i < 17; ++i) put(c, spiral[i][0], spiral[i][1], spiral[i][2], spiral[i][3] ? BLOCK_STONE_SLAB : BLOCK_STONEBRICK);
		break;
	}
	case SH_FIVE: {
		/* In two of the four facings the corridor of one side flag is built at the other flag's end of the wall. 1.7.10 still opens the wall by the flag, which walls off rooms and often the portal; here each opening follows the corridor. */
		int turned = p->dir == 1 || p->dir == 2;
		masonry(c, 0, 0, 0, 9, 8, 10, 1);
		sh_door(c, p->extra, 4, 3, 0);
		if (p->flags & (turned ? SH_EXIT_LEFT_HIGH : SH_EXIT_LEFT)) clear(c, 0, 3, 1, 0, 5, 3);
		if (p->flags & (turned ? SH_EXIT_RIGHT_HIGH : SH_EXIT_RIGHT)) clear(c, 9, 3, 1, 9, 5, 3);
		if (p->flags & (turned ? SH_EXIT_LEFT : SH_EXIT_LEFT_HIGH)) clear(c, 0, 5, 7, 0, 7, 9);
		if (p->flags & (turned ? SH_EXIT_RIGHT : SH_EXIT_RIGHT_HIGH)) clear(c, 9, 5, 7, 9, 7, 9);
		clear(c, 5, 1, 10, 7, 3, 10);
		masonry(c, 1, 2, 1, 8, 2, 6, 0);
		masonry(c, 4, 1, 5, 4, 4, 9, 0);
		masonry(c, 8, 1, 5, 8, 4, 9, 0);
		masonry(c, 1, 4, 7, 3, 4, 9, 0);
		masonry(c, 1, 3, 5, 3, 3, 6, 0);
		box_of(c, 1, 3, 4, 3, 3, 4, BLOCK_STONE_SLAB);
		box_of(c, 1, 4, 6, 3, 4, 6, BLOCK_STONE_SLAB);
		masonry(c, 5, 1, 7, 7, 1, 8, 0);
		box_of(c, 5, 1, 9, 7, 1, 9, BLOCK_STONE_SLAB);
		box_of(c, 5, 2, 7, 7, 2, 7, BLOCK_STONE_SLAB);
		box_of(c, 4, 5, 7, 4, 5, 9, BLOCK_STONE_SLAB);
		box_of(c, 8, 5, 7, 8, 5, 9, BLOCK_STONE_SLAB);
		box_of(c, 5, 5, 7, 7, 5, 9, BLOCK_DOUBLE_STONE_SLAB);
		sh_torch(c, 6, 5, 6, 0, 1);
		break;
	}
	case SH_CHEST:
		masonry(c, 0, 0, 0, 4, 4, 6, 1);
		sh_door(c, p->extra, 1, 1, 0);
		sh_door(c, DOOR_OPENING, 1, 1, 6);
		box_of(c, 3, 1, 2, 3, 1, 4, BLOCK_STONEBRICK);
		put(c, 3, 1, 1, BLOCK_STONE_BRICK_SLAB);
		put(c, 3, 1, 5, BLOCK_STONE_BRICK_SLAB);
		put(c, 3, 2, 2, BLOCK_STONE_BRICK_SLAB);
		put(c, 3, 2, 4, BLOCK_STONE_BRICK_SLAB);
		for (z = 2; z <= 4; ++z) put(c, 2, 1, z, BLOCK_STONE_BRICK_SLAB);
		i = 2 + rand_int(&c->rng, 2);
		chest_at(c, wx(p, 3, 3), wy(p, 2), wz(p, 3, 3), corridor_loot, LOOT_COUNT(corridor_loot), i);
		break;
	case SH_LIBRARY:
		sh_library(c);
		break;
	case SH_PORTAL:
		sh_portal_room(c);
		break;
	case SH_FILLER:
		for (z = 0; z < p->extra; ++z) {
			for (i = 0; i <= 4; ++i) {
				put(c, i, 0, z, BLOCK_STONEBRICK);
				put(c, i, 4, z, BLOCK_STONEBRICK);
			}
			for (y = 1; y <= 3; ++y)
				for (i = 0; i <= 4; ++i) put(c, i, y, z, i == 0 || i == 4 ? BLOCK_STONEBRICK : BLOCK_AIR);
		}
		break;
	}
}

/* MapGenStronghold.canSpawnStructureAtCoords: three in a ring 40 to 72 chunks out, each drawn to land of some height within 112 blocks. */
static void stronghold_places(int out_x[STRONGHOLDS], int out_z[STRONGHOLDS])
{
	static int at_x[STRONGHOLDS], at_z[STRONGHOLDS];
	static u32 seed;
	static int known;
	if (!known || seed != world_seed) {
		JavaRandom rng;
		f64 angle;
		int i;
		jrand_set_seed(&rng, (u64)world_seed);
		angle = jrand_next_double(&rng) * 3.141592653589793 * 2.0;
		for (i = 0; i < STRONGHOLDS; ++i) {
			f64 dist = (1.25 + jrand_next_double(&rng)) * 32.0;
			int cx = (int)floor(cos(angle) * dist + 0.5), cz = (int)floor(sin(angle) * dist + 0.5);
			int x0 = ((cx << 4) + 8 - 112) >> 2, z0 = ((cz << 4) + 8 - 112) >> 2, x1 = ((cx << 4) + 8 + 112) >> 2, z1 = ((cz << 4) + 8 + 112) >> 2;
			int w = x1 - x0 + 1, row, k, found = 0;
			biome_cells(x0, z0, w, z1 - z0 + 1, biome_grid);
			for (row = z0; row <= z1; ++row) {
				for (k = 0; k < w; ++k) {
					int b = biome_grid[(row - z0) * w + k];
					/* every biome that stands above the water: not the oceans, rivers, swamps and flat shores */
					if (b == 0 || b == 24 || b == 10 || b == 7 || b == 11 || b == 6 || b == 134 || b == 16 || b == 26 || b == 15) continue;
					if (found && rand_int(&rng, found + 1) != 0) continue;
					cx = (x0 + k) * 4 >> 4;
					cz = row * 4 >> 4;
					++found;
				}
			}
			at_x[i] = cx;
			at_z[i] = cz;
			angle += 6.283185307179586 / STRONGHOLDS;
		}
		known = 1;
		seed = world_seed;
		grid_fill.tiles = 0; /* the grid held a village's cells */
	}
	memcpy(out_x, at_x, sizeof at_x);
	memcpy(out_z, at_z, sizeof at_z);
}

/*
 * The world's three strongholds, kept for good: finding their places and laying one out takes far longer than a frame, so
 * structures_prepare does it behind the loading screen, and nothing may push one out as it could from starts[].
 */
static Start held_strongholds[STRONGHOLDS];
static u8 stronghold_tried[STRONGHOLDS];
static u32 held_seed;

/* The world's nth stronghold, laid out if it is not yet. used is 0 for one that could not be. */
static Start *stronghold_start(int n)
{
	Start *s = &held_strongholds[n];
	if (held_seed != world_seed) {
		memset(stronghold_tried, 0, sizeof stronghold_tried);
		held_seed = world_seed;
	}
	if (!stronghold_tried[n]) {
		int at_x[STRONGHOLDS], at_z[STRONGHOLDS];
		JavaRandom rng;
		stronghold_places(at_x, at_z);
		s->used = 0;
		s->count = 0;
		s->kind = ST_STRONGHOLD;
		s->cx = at_x[n];
		s->cz = at_z[n];
		origin_seed(&rng, s->cx, s->cz);
		jrand_next(&rng, 32);
		stronghold_build(s, &rng);
		stronghold_tried[n] = 1;
	}
	return s;
}

/* What is worked out once for a world and is too slow for play. Call it with the loading screen up, once world_seed is set. */
void structures_prepare(void)
{
	int n;
	for (n = 0; n < STRONGHOLDS; ++n) stronghold_start(n);
}

static int strongholds(WorldChunk *chunk)
{
	Box clip = chunk_box(chunk);
	int at_x[STRONGHOLDS], at_z[STRONGHOLDS], n, i;
	stronghold_places(at_x, at_z);
	for (n = chunk->structure_origin; n < STRONGHOLDS; ++n) {
		Start *s;
		Ctx c;
		/* it reaches 112 blocks from its start at most, and a little over */
		if (abs(chunk->chunk_x - at_x[n]) > 9 || abs(chunk->chunk_z - at_z[n]) > 9) continue;
		s = stronghold_start(n);
		if (s->used && box_hits(&s->box, &clip)) {
			c.chunk = chunk;
			c.clip = clip;
			c.start = s;
			for (i = chunk->structure_piece; i < s->count; ++i) {
				const Piece *p = &s->pieces[i];
				if (!box_hits(&p->box, &clip)) continue;
				c.p = p;
				jrand_set_seed(&c.rng, cell_seed(p->box.x0, p->box.y0, p->box.z0, 400 + p->type));
				stronghold_place(&c);
				chunk->structure_origin = (u16)n;
				chunk->structure_piece = (u16)(i + 1);
				return 1;
			}
		}
		chunk->structure_piece = 0;
	}
	chunk->structure_origin = 0;
	return 0;
}

/* ---- the Eye of Ender ---- */

/* The middle of the start stairs of the nearest stronghold, what World.findClosestStructure gives. */
void structures_nearest_stronghold(f32 x, f32 z, f32 *out_x, f32 *out_y, f32 *out_z)
{
	int at_x[STRONGHOLDS], at_z[STRONGHOLDS], i, nearest = 0;
	f32 best = 0.0f;
	Start *s;
	stronghold_places(at_x, at_z);
	for (i = 0; i < STRONGHOLDS; ++i) {
		f32 dx = (f32)(at_x[i] * CHUNK_SIZE + 4) - x, dz = (f32)(at_z[i] * CHUNK_SIZE + 4) - z, d = dx * dx + dz * dz;
		if (i && d >= best) continue;
		best = d;
		nearest = i;
	}
	*out_x = (f32)(at_x[nearest] * CHUNK_SIZE + 4);
	*out_z = (f32)(at_z[nearest] * CHUNK_SIZE + 4);
	s = stronghold_start(nearest);
	*out_y = s->used && s->count ? (f32)(s->pieces[0].box.y0 + 5) : (f32)(64 - VANILLA_Y_OFFSET);
}

/* ItemEnderEye.onItemUse: the eye goes in, and the ring of frames is looked over from this one. Twelve with eyes open the portal between them. */
int structures_place_eye(int x, int y, int z)
{
	static const s8 step[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
	int data, d, ax, az, fx, fz, k, depth, first = 0, last = 0, found = 0, i;
	if (block_at(x, y, z) != BLOCK_END_PORTAL_FRAME || (bdata_get(x, y, z) & 4)) return 0;
	data = bdata_get(x, y, z);
	bdata_set(x, y, z, (u8)(data | 4));
	mark_neighbourhood_dirty(x, z);
	for (i = 0; i < 16; ++i)
		spawn_smoke((f32)x + (5.0f + (f32)(rand() % 1000) * 0.006f) / 16.0f, (f32)y + 0.8125f, (f32)z + (5.0f + (f32)(rand() % 1000) * 0.006f) / 16.0f, 0.0f, 0.0f, 0.0f, 1.0f);
	d = data & 3;
	fx = step[d][0];
	fz = step[d][1];
	/* along the row this frame stands in */
	ax = fz ? 1 : 0;
	az = fx ? 1 : 0;
#define EYED(px, pz) (block_at((px), y, (pz)) == BLOCK_END_PORTAL_FRAME && (bdata_get((px), y, (pz)) & 4))
	for (k = -2; k <= 2; ++k) {
		if (block_at(x + ax * k, y, z + az * k) != BLOCK_END_PORTAL_FRAME) continue;
		if (!(bdata_get(x + ax * k, y, z + az * k) & 4)) return 1;
		last = k;
		if (!found) first = k;
		found = 1;
	}
	if (!found || last != first + 2) return 1;
	/* the row across */
	for (k = first; k <= last; ++k)
		if (!EYED(x + ax * k + fx * 4, z + az * k + fz * 4)) return 1;
	/* and the two sides */
	for (k = first - 1; k <= last + 1; k += 4)
		for (depth = 1; depth <= 3; ++depth)
			if (!EYED(x + ax * k + fx * depth, z + az * k + fz * depth)) return 1;
#undef EYED
	for (k = first; k <= last; ++k)
		for (depth = 1; depth <= 3; ++depth) set_block(x + ax * k + fx * depth, y, z + az * k + fz * depth, BLOCK_END_PORTAL);
	return 1;
}
