/* StructureNetherBridgePieces and MapGenNetherBridge of 1.7.10. */

enum { NF_STRAIGHT, NF_CROSSING, NF_ROOM, NF_STAIRS_ROOM, NF_THRONE, NF_ENTRANCE, NF_CORRIDOR, NF_CORRIDOR_CROSSING, NF_RIGHT, NF_LEFT, NF_CORRIDOR_STAIRS, NF_BALCONY, NF_WART, NF_END, NF_TYPES };
#define NF_CORRIDORS NF_CORRIDOR /* the weights from here on make up the corridors' list, the ones before it the bridges' */
#define NF_WEIGHTS NF_END
#define NF_PENDING 512
#define NF_CHEST 1 /* Piece.flags */

static const LootEntry fortress_loot[] = {
	{ ITEM_DIAMOND, 1, 3, 5 }, { ITEM_IRON_INGOT, 1, 5, 5 }, { ITEM_GOLD_INGOT, 1, 3, 15 }, { ITEM_GOLD_SWORD, 1, 1, 5 }, { ITEM_GOLD_CHESTPLATE, 1, 1, 5 },
	{ ITEM_FLINT_AND_STEEL, 1, 1, 5 }, { ITEM_NETHER_WART, 3, 7, 5 }, { ITEM_SADDLE, 1, 1, 10 }, { ITEM_GOLD_HORSE_ARMOR, 1, 1, 8 }, { ITEM_IRON_HORSE_ARMOR, 1, 1, 5 },
	{ ITEM_DIAMOND_HORSE_ARMOR, 1, 1, 3 },
};

/* By type: weight, how many at most (0 for any), whether one may follow another, then the box about the way in. */
static const struct { u8 weight, limit, repeats; s8 box[6]; } nf_types[NF_TYPES] = {
	{ 30, 0, 1, { -1, -3, 0, 5, 10, 19 } }, { 10, 4, 0, { -8, -3, 0, 19, 10, 19 } }, { 10, 4, 0, { -2, 0, 0, 7, 9, 7 } }, { 10, 3, 0, { -2, 0, 0, 7, 11, 7 } },
	{ 5, 2, 0, { -2, 0, 0, 7, 8, 9 } }, { 5, 1, 0, { -5, -3, 0, 13, 14, 13 } },
	{ 25, 0, 1, { -1, 0, 0, 5, 7, 5 } }, { 15, 5, 0, { -1, 0, 0, 5, 7, 5 } }, { 5, 10, 0, { -1, 0, 0, 5, 7, 5 } }, { 5, 10, 0, { -1, 0, 0, 5, 7, 5 } },
	{ 10, 3, 1, { -1, -7, 0, 5, 14, 10 } }, { 7, 2, 0, { -3, 0, 0, 9, 7, 9 } }, { 5, 2, 0, { -5, -3, 0, 13, 14, 13 } },
	{ 0, 0, 0, { -1, -3, 0, 5, 10, 8 } },
};

/* The state of one fortress while it is laid out. */
static struct {
	u8 count[NF_WEIGHTS], gone[NF_WEIGHTS];
	int last;
	u16 pending[NF_PENDING];
	int pending_count;
} nf;

static int nf_make(Start *s, JavaRandom *rng, int type, int x, int y, int z, int dir, int depth)
{
	const s8 *d = nf_types[type].box;
	Piece p = { 0 };
	p.box = box_facing(x, y, z, d[0], d[1], d[2], d[3], d[4], d[5], dir);
	if (p.box.y0 <= 10 || intersects(s, &p.box)) return -1;
	p.type = (u8)type;
	p.dir = (s8)dir;
	p.depth = (u8)depth;
	if (type == NF_END) p.seed = jrand_next(rng, 32);
	if ((type == NF_LEFT || type == NF_RIGHT) && rand_int(rng, 3) == 0) p.flags = NF_CHEST;
	return add_piece(s, &p);
}

/* Piece.getNextPiece: up to five draws by weight, and a broken end where nothing fits. */
static int nf_pick(Start *s, JavaRandom *rng, int corridor, int x, int y, int z, int dir, int depth)
{
	const int first = corridor ? NF_CORRIDORS : 0, end = corridor ? NF_WEIGHTS : NF_CORRIDORS;
	int total = 0, more = 0, i, tries;
	for (i = first; i < end; ++i) {
		if (nf.gone[i]) continue;
		if (nf_types[i].limit && nf.count[i] < nf_types[i].limit) more = 1;
		total += nf_types[i].weight;
	}
	if (more && total > 0 && depth <= 30)
		for (tries = 0; tries < 5; ++tries) {
			int k = rand_int(rng, total);
			for (i = first; i < end; ++i) {
				int made;
				if (nf.gone[i]) continue;
				k -= nf_types[i].weight;
				if (k >= 0) continue;
				if ((nf_types[i].limit && nf.count[i] >= nf_types[i].limit) || (i == nf.last && !nf_types[i].repeats)) break;
				made = nf_make(s, rng, i, x, y, z, dir, depth);
				if (made < 0) continue;
				++nf.count[i];
				nf.last = i;
				if (nf_types[i].limit && nf.count[i] >= nf_types[i].limit) nf.gone[i] = 1;
				return made;
			}
		}
	return nf_make(s, rng, NF_END, x, y, z, dir, depth);
}

static void nf_next(Start *s, JavaRandom *rng, int x, int y, int z, int dir, int depth, int corridor)
{
	int made;
	if (abs(x - s->pieces[0].box.x0) > 112 || abs(z - s->pieces[0].box.z0) > 112) {
		/* an end is made and thrown away, for the number it draws */
		Box box = box_facing(x, y, z, -1, -3, 0, 5, 10, 8, dir);
		if (box.y0 > 10 && !intersects(s, &box)) jrand_next(rng, 32);
		return;
	}
	made = nf_pick(s, rng, corridor, x, y, z, dir, depth + 1);
	if (made >= 0 && nf.pending_count < NF_PENDING) nf.pending[nf.pending_count++] = (u16)made;
}

/* On ahead, to the left and to the right of a piece, at an offset across and up. */
static void nf_ahead(Start *s, JavaRandom *rng, int piece, int across, int up, int corridor)
{
	const Piece p = s->pieces[piece];
	const Box *b = &p.box;
	switch (p.dir) {
	case 2: nf_next(s, rng, b->x0 + across, b->y0 + up, b->z0 - 1, 2, p.depth, corridor); break;
	case 0: nf_next(s, rng, b->x0 + across, b->y0 + up, b->z1 + 1, 0, p.depth, corridor); break;
	case 1: nf_next(s, rng, b->x0 - 1, b->y0 + up, b->z0 + across, 1, p.depth, corridor); break;
	default: nf_next(s, rng, b->x1 + 1, b->y0 + up, b->z0 + across, 3, p.depth, corridor); break;
	}
}

static void nf_aside(Start *s, JavaRandom *rng, int piece, int right, int up, int along, int corridor)
{
	const Piece p = s->pieces[piece];
	const Box *b = &p.box;
	if (p.dir == 0 || p.dir == 2) nf_next(s, rng, right ? b->x1 + 1 : b->x0 - 1, b->y0 + up, b->z0 + along, right ? 3 : 1, p.depth, corridor);
	else nf_next(s, rng, b->x0 + along, b->y0 + up, right ? b->z1 + 1 : b->z0 - 1, right ? 0 : 2, p.depth, corridor);
}

static void nf_extend(Start *s, JavaRandom *rng, int i)
{
	const int dir = s->pieces[i].dir;
	switch (s->pieces[i].type) {
	case NF_STRAIGHT: nf_ahead(s, rng, i, 1, 3, 0); break;
	case NF_CROSSING:
		nf_ahead(s, rng, i, 8, 3, 0);
		nf_aside(s, rng, i, 0, 3, 8, 0);
		nf_aside(s, rng, i, 1, 3, 8, 0);
		break;
	case NF_ROOM:
		nf_ahead(s, rng, i, 2, 0, 0);
		nf_aside(s, rng, i, 0, 0, 2, 0);
		nf_aside(s, rng, i, 1, 0, 2, 0);
		break;
	case NF_STAIRS_ROOM: nf_aside(s, rng, i, 1, 6, 2, 0); break;
	case NF_ENTRANCE: nf_ahead(s, rng, i, 5, 3, 1); break;
	case NF_CORRIDOR: case NF_CORRIDOR_STAIRS: nf_ahead(s, rng, i, 1, 0, 1); break;
	case NF_CORRIDOR_CROSSING:
		nf_ahead(s, rng, i, 1, 0, 1);
		nf_aside(s, rng, i, 0, 0, 1, 1);
		nf_aside(s, rng, i, 1, 0, 1, 1);
		break;
	case NF_RIGHT: nf_aside(s, rng, i, 1, 0, 1, 1); break;
	case NF_LEFT: nf_aside(s, rng, i, 0, 0, 1, 1); break;
	case NF_BALCONY: {
		const int along = dir == 1 || dir == 2 ? 5 : 1;
		int corridor = rand_int(rng, 8) > 0;
		nf_aside(s, rng, i, 0, 0, along, corridor);
		corridor = rand_int(rng, 8) > 0;
		nf_aside(s, rng, i, 1, 0, along, corridor);
		break;
	}
	case NF_WART:
		nf_ahead(s, rng, i, 5, 3, 1);
		nf_ahead(s, rng, i, 5, 11, 1);
		break;
	default: break;
	}
}

/* StructureStart: a crossing at 64, everything that grows from it in random order, then the whole set at 48 to 70. */
static void fortress_build(Start *s, JavaRandom *rng)
{
	Piece p = { 0 };
	int span;
	memset(&nf, 0, sizeof nf);
	nf.last = -1;
	s->count = 0;
	p.type = NF_CROSSING;
	p.dir = (s8)rand_int(rng, 4);
	p.box = (Box){ s->cx * 16 + 2, 64, s->cz * 16 + 2, s->cx * 16 + 20, 73, s->cz * 16 + 20 };
	if (add_piece(s, &p) < 0) return;
	nf_extend(s, rng, 0);
	while (nf.pending_count) {
		const int k = rand_int(rng, nf.pending_count), i = nf.pending[k];
		--nf.pending_count;
		memmove(&nf.pending[k], &nf.pending[k + 1], (size_t)(nf.pending_count - k) * sizeof nf.pending[0]);
		nf_extend(s, rng, i);
	}
	start_bounds(s);
	span = 70 - 48 + 1 - (s->box.y1 - s->box.y0 + 1);
	start_shift(s, (span > 1 ? 48 + rand_int(rng, span) : 48) - s->box.y0);
	s->used = 1;
}

/* ---- the pieces ---- */

#define NB BLOCK_NETHER_BRICK
#define NBF BLOCK_NETHER_BRICK_FENCE
#define NBS BLOCK_NETHER_BRICK_STAIRS

static void nf_feet(const Ctx *c, int x0, int x1, int z0, int z1)
{
	int x, z;
	for (x = x0; x <= x1; ++x)
		for (z = z0; z <= z1; ++z) fill_down(c, x, -1, z, NB);
}

static void nf_brick(const Ctx *c, int x0, int y0, int z0, int x1, int y1, int z1) { fill(c, x0, y0, z0, x1, y1, z1, NB, NB, 0); }
static void nf_fence(const Ctx *c, int x0, int y0, int z0, int x1, int y1, int z1) { fill(c, x0, y0, z0, x1, y1, z1, NBF, NBF, 0); }

/* The shell the entrance and the wart room have in common. */
static void nf_hall(const Ctx *c)
{
	int i;
	nf_brick(c, 0, 3, 0, 12, 4, 12);
	clear(c, 0, 5, 0, 12, 13, 12);
	nf_brick(c, 0, 5, 0, 1, 12, 12);
	nf_brick(c, 11, 5, 0, 12, 12, 12);
	nf_brick(c, 2, 5, 11, 4, 12, 12);
	nf_brick(c, 8, 5, 11, 10, 12, 12);
	nf_brick(c, 5, 9, 11, 7, 12, 12);
	nf_brick(c, 2, 5, 0, 4, 12, 1);
	nf_brick(c, 8, 5, 0, 10, 12, 1);
	nf_brick(c, 5, 9, 0, 7, 12, 1);
	nf_brick(c, 2, 11, 2, 10, 12, 10);
	if (c->p->type == NF_ENTRANCE) nf_fence(c, 5, 8, 0, 7, 8, 0);
	for (i = 1; i <= 11; i += 2) {
		nf_fence(c, i, 10, 0, i, 11, 0);
		nf_fence(c, i, 10, 12, i, 11, 12);
		nf_fence(c, 0, 10, i, 0, 11, i);
		nf_fence(c, 12, 10, i, 12, 11, i);
		put(c, i, 13, 0, NB);
		put(c, i, 13, 12, NB);
		put(c, 0, 13, i, NB);
		put(c, 12, 13, i, NB);
		put(c, i + 1, 13, 0, NBF);
		put(c, i + 1, 13, 12, NBF);
		put(c, 0, 13, i + 1, NBF);
		put(c, 12, 13, i + 1, NBF);
	}
	put(c, 0, 13, 0, NBF);
	put(c, 0, 13, 12, NBF);
	put(c, 12, 13, 0, NBF);
	for (i = 3; i <= 9; i += 2) {
		nf_fence(c, 1, 7, i, 1, 8, i);
		nf_fence(c, 11, 7, i, 11, 8, i);
	}
}

static void nf_hall_feet(const Ctx *c)
{
	nf_brick(c, 4, 2, 0, 8, 2, 12);
	nf_brick(c, 0, 2, 4, 12, 2, 8);
	nf_brick(c, 4, 0, 0, 8, 1, 3);
	nf_brick(c, 4, 0, 9, 8, 1, 12);
	nf_brick(c, 0, 0, 4, 3, 1, 8);
	nf_brick(c, 9, 0, 4, 12, 1, 8);
	nf_feet(c, 4, 8, 0, 2);
	nf_feet(c, 4, 8, 10, 12);
	nf_feet(c, 0, 2, 4, 8);
	nf_feet(c, 10, 12, 4, 8);
}

static void fortress_place(Ctx *c)
{
	int i, j;
	switch (c->p->type) {
	case NF_STRAIGHT:
		nf_brick(c, 0, 3, 0, 4, 4, 18);
		clear(c, 1, 5, 0, 3, 7, 18);
		nf_brick(c, 0, 5, 0, 0, 5, 18);
		nf_brick(c, 4, 5, 0, 4, 5, 18);
		nf_brick(c, 0, 2, 0, 4, 2, 5);
		nf_brick(c, 0, 2, 13, 4, 2, 18);
		nf_brick(c, 0, 0, 0, 4, 1, 3);
		nf_brick(c, 0, 0, 15, 4, 1, 18);
		nf_feet(c, 0, 4, 0, 2);
		nf_feet(c, 0, 4, 16, 18);
		for (i = 0; i <= 4; i += 4) {
			nf_fence(c, i, 1, 1, i, 4, 1);
			nf_fence(c, i, 3, 4, i, 4, 4);
			nf_fence(c, i, 3, 14, i, 4, 14);
			nf_fence(c, i, 1, 17, i, 4, 17);
		}
		break;
	case NF_CROSSING:
		nf_brick(c, 7, 3, 0, 11, 4, 18);
		nf_brick(c, 0, 3, 7, 18, 4, 11);
		clear(c, 8, 5, 0, 10, 7, 18);
		clear(c, 0, 5, 8, 18, 7, 10);
		nf_brick(c, 7, 5, 0, 7, 5, 7);
		nf_brick(c, 7, 5, 11, 7, 5, 18);
		nf_brick(c, 11, 5, 0, 11, 5, 7);
		nf_brick(c, 11, 5, 11, 11, 5, 18);
		nf_brick(c, 0, 5, 7, 7, 5, 7);
		nf_brick(c, 11, 5, 7, 18, 5, 7);
		nf_brick(c, 0, 5, 11, 7, 5, 11);
		nf_brick(c, 11, 5, 11, 18, 5, 11);
		nf_brick(c, 7, 2, 0, 11, 2, 5);
		nf_brick(c, 7, 2, 13, 11, 2, 18);
		nf_brick(c, 7, 0, 0, 11, 1, 3);
		nf_brick(c, 7, 0, 15, 11, 1, 18);
		nf_feet(c, 7, 11, 0, 2);
		nf_feet(c, 7, 11, 16, 18);
		nf_brick(c, 0, 2, 7, 5, 2, 11);
		nf_brick(c, 13, 2, 7, 18, 2, 11);
		nf_brick(c, 0, 0, 7, 3, 1, 11);
		nf_brick(c, 15, 0, 7, 18, 1, 11);
		nf_feet(c, 0, 2, 7, 11);
		nf_feet(c, 16, 18, 7, 11);
		break;
	case NF_ROOM:
		nf_brick(c, 0, 0, 0, 6, 1, 6);
		clear(c, 0, 2, 0, 6, 7, 6);
		nf_brick(c, 0, 2, 0, 1, 6, 0);
		nf_brick(c, 0, 2, 6, 1, 6, 6);
		nf_brick(c, 5, 2, 0, 6, 6, 0);
		nf_brick(c, 5, 2, 6, 6, 6, 6);
		nf_brick(c, 0, 2, 0, 0, 6, 1);
		nf_brick(c, 0, 2, 5, 0, 6, 6);
		nf_brick(c, 6, 2, 0, 6, 6, 1);
		nf_brick(c, 6, 2, 5, 6, 6, 6);
		nf_brick(c, 2, 6, 0, 4, 6, 0);
		nf_fence(c, 2, 5, 0, 4, 5, 0);
		nf_brick(c, 2, 6, 6, 4, 6, 6);
		nf_fence(c, 2, 5, 6, 4, 5, 6);
		nf_brick(c, 0, 6, 2, 0, 6, 4);
		nf_fence(c, 0, 5, 2, 0, 5, 4);
		nf_brick(c, 6, 6, 2, 6, 6, 4);
		nf_fence(c, 6, 5, 2, 6, 5, 4);
		nf_feet(c, 0, 6, 0, 6);
		break;
	case NF_STAIRS_ROOM:
		nf_brick(c, 0, 0, 0, 6, 1, 6);
		clear(c, 0, 2, 0, 6, 10, 6);
		nf_brick(c, 0, 2, 0, 1, 8, 0);
		nf_brick(c, 5, 2, 0, 6, 8, 0);
		nf_brick(c, 0, 2, 1, 0, 8, 6);
		nf_brick(c, 6, 2, 1, 6, 8, 6);
		nf_brick(c, 1, 2, 6, 5, 8, 6);
		nf_fence(c, 0, 3, 2, 0, 5, 4);
		nf_fence(c, 6, 3, 2, 6, 5, 2);
		nf_fence(c, 6, 3, 4, 6, 5, 4);
		put(c, 5, 2, 5, NB);
		nf_brick(c, 4, 2, 5, 4, 3, 5);
		nf_brick(c, 3, 2, 5, 3, 4, 5);
		nf_brick(c, 2, 2, 5, 2, 5, 5);
		nf_brick(c, 1, 2, 5, 1, 6, 5);
		nf_brick(c, 1, 7, 1, 5, 7, 4);
		clear(c, 6, 8, 2, 6, 8, 4);
		nf_brick(c, 2, 6, 0, 4, 8, 0);
		nf_fence(c, 2, 5, 0, 4, 5, 0);
		nf_feet(c, 0, 6, 0, 6);
		break;
	case NF_THRONE:
		clear(c, 0, 2, 0, 6, 7, 7);
		nf_brick(c, 1, 0, 0, 5, 1, 7);
		nf_brick(c, 1, 2, 1, 5, 2, 7);
		nf_brick(c, 1, 3, 2, 5, 3, 7);
		nf_brick(c, 1, 4, 3, 5, 4, 7);
		nf_brick(c, 1, 2, 0, 1, 4, 2);
		nf_brick(c, 5, 2, 0, 5, 4, 2);
		nf_brick(c, 1, 5, 2, 1, 5, 3);
		nf_brick(c, 5, 5, 2, 5, 5, 3);
		nf_brick(c, 0, 5, 3, 0, 5, 8);
		nf_brick(c, 6, 5, 3, 6, 5, 8);
		nf_brick(c, 1, 5, 8, 5, 5, 8);
		put(c, 1, 6, 3, NBF);
		put(c, 5, 6, 3, NBF);
		nf_fence(c, 0, 6, 3, 0, 6, 8);
		nf_fence(c, 6, 6, 3, 6, 6, 8);
		nf_fence(c, 1, 6, 8, 5, 7, 8);
		nf_fence(c, 2, 8, 8, 4, 8, 8);
		spawner_at(c, wx(c->p, 3, 5), wy(c->p, 5), wz(c->p, 3, 5), MOB_BLAZE);
		nf_feet(c, 0, 6, 0, 6);
		break;
	case NF_ENTRANCE:
		nf_hall(c);
		nf_hall_feet(c);
		nf_brick(c, 5, 5, 5, 7, 5, 7);
		clear(c, 6, 1, 6, 6, 4, 6);
		put(c, 6, 0, 6, NB);
		/* the well: its lava has already run down to the brick at the bottom */
		put(c, 6, 5, 6, BLOCK_LAVA_SOURCE);
		for (i = 1; i <= 4; ++i) put(c, 6, i, 6, fluid_for_amount(FLUID_LAVA, i == 1 ? 7 : 1));
		break;
	case NF_CORRIDOR:
		nf_brick(c, 0, 0, 0, 4, 1, 4);
		clear(c, 0, 2, 0, 4, 5, 4);
		for (i = 0; i <= 4; i += 4) {
			nf_brick(c, i, 2, 0, i, 5, 4);
			nf_fence(c, i, 3, 1, i, 4, 1);
			nf_fence(c, i, 3, 3, i, 4, 3);
		}
		nf_brick(c, 0, 6, 0, 4, 6, 4);
		nf_feet(c, 0, 4, 0, 4);
		break;
	case NF_CORRIDOR_CROSSING:
		nf_brick(c, 0, 0, 0, 4, 1, 4);
		clear(c, 0, 2, 0, 4, 5, 4);
		nf_brick(c, 0, 2, 0, 0, 5, 0);
		nf_brick(c, 4, 2, 0, 4, 5, 0);
		nf_brick(c, 0, 2, 4, 0, 5, 4);
		nf_brick(c, 4, 2, 4, 4, 5, 4);
		nf_brick(c, 0, 6, 0, 4, 6, 4);
		nf_feet(c, 0, 4, 0, 4);
		break;
	case NF_RIGHT: case NF_LEFT: {
		const int left = c->p->type == NF_LEFT, wall = left ? 4 : 0, post = left ? 0 : 4;
		nf_brick(c, 0, 0, 0, 4, 1, 4);
		clear(c, 0, 2, 0, 4, 5, 4);
		nf_brick(c, wall, 2, 0, wall, 5, 4);
		nf_fence(c, wall, 3, 1, wall, 4, 1);
		nf_fence(c, wall, 3, 3, wall, 4, 3);
		nf_brick(c, post, 2, 0, post, 5, 0);
		if (left) nf_brick(c, 0, 2, 4, 3, 5, 4);
		else nf_brick(c, 1, 2, 4, 4, 5, 4);
		nf_fence(c, 1, 3, 4, 1, 4, 4);
		nf_fence(c, 3, 3, 4, 3, 4, 4);
		if (c->p->flags & NF_CHEST) {
			const int x = left ? 3 : 1, px = wx(c->p, x, 3), py = wy(c->p, 2), pz = wz(c->p, x, 3);
			JavaRandom rolls;
			jrand_set_seed(&rolls, cell_seed(px, py, pz, 640));
			chest_at(c, px, py, pz, fortress_loot, LOOT_COUNT(fortress_loot), 2 + rand_int(&rolls, 4));
		}
		nf_brick(c, 0, 6, 0, 4, 6, 4);
		nf_feet(c, 0, 4, 0, 4);
		break;
	}
	case NF_CORRIDOR_STAIRS:
		for (i = 0; i <= 9; ++i) {
			const int floor = imax(1, 7 - i), roof = imin(imax(floor + 5, 14 - i), 13);
			nf_brick(c, 0, 0, i, 4, floor, i);
			clear(c, 1, floor + 1, i, 3, roof - 1, i);
			if (i <= 6) for (j = 1; j <= 3; ++j) put_stairs(c, NBS, 0, -1, j, floor + 1, i);
			nf_brick(c, 0, roof, i, 4, roof, i);
			nf_brick(c, 0, floor + 1, i, 0, roof - 1, i);
			nf_brick(c, 4, floor + 1, i, 4, roof - 1, i);
			if (!(i & 1)) {
				nf_fence(c, 0, floor + 2, i, 0, floor + 3, i);
				nf_fence(c, 4, floor + 2, i, 4, floor + 3, i);
			}
			nf_feet(c, 0, 4, i, i);
		}
		break;
	case NF_BALCONY:
		nf_brick(c, 0, 0, 0, 8, 1, 8);
		clear(c, 0, 2, 0, 8, 5, 8);
		nf_brick(c, 0, 6, 0, 8, 6, 5);
		nf_brick(c, 0, 2, 0, 2, 5, 0);
		nf_brick(c, 6, 2, 0, 8, 5, 0);
		nf_fence(c, 1, 3, 0, 1, 4, 0);
		nf_fence(c, 7, 3, 0, 7, 4, 0);
		nf_brick(c, 0, 2, 4, 8, 2, 8);
		clear(c, 1, 1, 4, 2, 2, 4);
		clear(c, 6, 1, 4, 7, 2, 4);
		nf_fence(c, 0, 3, 8, 8, 3, 8);
		nf_fence(c, 0, 3, 6, 0, 3, 7);
		nf_fence(c, 8, 3, 6, 8, 3, 7);
		nf_brick(c, 0, 3, 4, 0, 5, 5);
		nf_brick(c, 8, 3, 4, 8, 5, 5);
		nf_brick(c, 1, 3, 5, 2, 5, 5);
		nf_brick(c, 6, 3, 5, 7, 5, 5);
		nf_fence(c, 1, 4, 5, 1, 5, 5);
		nf_fence(c, 7, 4, 5, 7, 5, 5);
		nf_feet(c, 0, 8, 0, 5);
		break;
	case NF_WART:
		nf_hall(c);
		for (i = 0; i <= 6; ++i) {
			const int z = i + 4;
			for (j = 5; j <= 7; ++j) put_stairs(c, NBS, 0, 1, j, 5 + i, z);
			if (z >= 5 && z <= 8) nf_brick(c, 5, 5, z, 7, i + 4, z);
			else if (z >= 9) nf_brick(c, 5, 8, z, 7, i + 4, z);
			if (i >= 1) clear(c, 5, 6 + i, z, 7, 9 + i, z);
		}
		for (j = 5; j <= 7; ++j) put_stairs(c, NBS, 0, 1, j, 12, 11);
		nf_fence(c, 5, 6, 7, 5, 7, 7);
		nf_fence(c, 7, 6, 7, 7, 7, 7);
		clear(c, 5, 13, 12, 7, 13, 12);
		nf_brick(c, 2, 5, 2, 3, 5, 3);
		nf_brick(c, 2, 5, 9, 3, 5, 10);
		nf_brick(c, 2, 5, 4, 2, 5, 8);
		nf_brick(c, 9, 5, 2, 10, 5, 3);
		nf_brick(c, 9, 5, 9, 10, 5, 10);
		nf_brick(c, 10, 5, 4, 10, 5, 8);
		for (i = 0; i < 4; ++i) {
			const int z = i < 2 ? 2 + i : 7 + i;
			put_stairs(c, NBS, -1, 0, 4, 5, z);
			put_stairs(c, NBS, 1, 0, 8, 5, z);
		}
		fill(c, 3, 4, 4, 4, 4, 8, BLOCK_SOUL_SAND, BLOCK_SOUL_SAND, 0);
		fill(c, 8, 4, 4, 9, 4, 8, BLOCK_SOUL_SAND, BLOCK_SOUL_SAND, 0);
		fill(c, 3, 5, 4, 4, 5, 8, BLOCK_NETHER_WART_CROP, BLOCK_NETHER_WART_CROP, 0);
		fill(c, 8, 5, 4, 9, 5, 8, BLOCK_NETHER_WART_CROP, BLOCK_NETHER_WART_CROP, 0);
		nf_hall_feet(c);
		break;
	case NF_END: {
		JavaRandom rng;
		jrand_set_seed(&rng, (u64)(s64)c->p->seed);
		for (i = 0; i <= 4; ++i)
			for (j = 3; j <= 4; ++j) nf_brick(c, i, j, 0, i, j, rand_int(&rng, 8));
		nf_brick(c, 0, 5, 0, 0, 5, rand_int(&rng, 8));
		nf_brick(c, 4, 5, 0, 4, 5, rand_int(&rng, 8));
		for (i = 0; i <= 4; ++i) nf_brick(c, i, 2, 0, i, 2, rand_int(&rng, 5));
		for (i = 0; i <= 4; ++i)
			for (j = 0; j <= 1; ++j) nf_brick(c, i, j, 0, i, j, rand_int(&rng, 3));
		break;
	}
	default: break;
	}
}

#undef NB
#undef NBF
#undef NBS

/* ---- where they are ---- */

/*
 * MapGenNetherBridge.canSpawnStructureAtCoords: one in three squares of 16 by 16 chunks holds a fortress, 4 to 11 chunks in. On purpose not as in the
 * game from there on: that is four of them within 500 blocks of the middle, which was far too many here. Of every FORTRESS_GROUP by FORTRESS_GROUP
 * squares only one fortress is built, picked among those the game has there, so that they are spread evenly and one is never far. 1 is the game's rate.
 */
#define FORTRESS_GROUP 3

static int fortress_in_square(int region_x, int region_z, JavaRandom *r)
{
	jrand_set_seed(r, (u64)(s64)(s32)((u32)region_x ^ (u32)region_z << 4) ^ (u64)world_seed);
	jrand_next(r, 32);
	return rand_int(r, 3) == 0;
}

static int floor_group(int region) { return (region + FORTRESS_GROUP / 2 >= 0 ? region + FORTRESS_GROUP / 2 : region + FORTRESS_GROUP / 2 - FORTRESS_GROUP + 1) / FORTRESS_GROUP; }

/* Whether the fortress of this square is the one its group keeps. */
static int fortress_kept(int region_x, int region_z)
{
	const int group_x = floor_group(region_x), group_z = floor_group(region_z);
	JavaRandom r;
	int i, x, z, count = 0, pick;
	for (i = 0; i < FORTRESS_GROUP * FORTRESS_GROUP; ++i)
		count += fortress_in_square(group_x * FORTRESS_GROUP - FORTRESS_GROUP / 2 + i / FORTRESS_GROUP, group_z * FORTRESS_GROUP - FORTRESS_GROUP / 2 + i % FORTRESS_GROUP, &r);
	if (count < 2) return 1;
	jrand_set_seed(&r, (u64)(s64)group_x * 341873128712ull + (u64)(s64)group_z * 132897987541ull + (u64)world_seed + 10387312ull);
	pick = rand_int(&r, count);
	for (i = 0; i < FORTRESS_GROUP * FORTRESS_GROUP; ++i) {
		x = group_x * FORTRESS_GROUP - FORTRESS_GROUP / 2 + i / FORTRESS_GROUP;
		z = group_z * FORTRESS_GROUP - FORTRESS_GROUP / 2 + i % FORTRESS_GROUP;
		if (fortress_in_square(x, z, &r) && pick-- == 0) return x == region_x && z == region_z;
	}
	return 0;
}

/* rng, if given, is left where the layout goes on from. */
static int fortress_place_of(int region_x, int region_z, int *cx, int *cz, JavaRandom *rng)
{
	static struct { s32 x, z, cx, cz; u32 seed; u64 rng; u8 known, there; } known[8];
	const u32 slot = (u32)(region_x * 3 + region_z) & 7;
	if (!known[slot].known || known[slot].x != region_x || known[slot].z != region_z || known[slot].seed != world_seed) {
		JavaRandom r;
		known[slot].there = fortress_in_square(region_x, region_z, &r);
		known[slot].cx = region_x * 16 + 4 + rand_int(&r, 8);
		known[slot].cz = region_z * 16 + 4 + rand_int(&r, 8);
		known[slot].rng = r.seed;
		if (known[slot].there) known[slot].there = fortress_kept(region_x, region_z);
		known[slot].x = region_x;
		known[slot].z = region_z;
		known[slot].seed = world_seed;
		known[slot].known = 1;
	}
	*cx = known[slot].cx;
	*cz = known[slot].cz;
	if (rng) rng->seed = known[slot].rng;
	return known[slot].there;
}

/* The four squares whose fortress can come within eight chunks of a chunk. */
static int fortress_near(int chunk_x, int chunk_z, int n, int *cx, int *cz, JavaRandom *rng)
{
	const int region_x = (chunk_x - 8 + (n & 1) * 16) >> 4, region_z = (chunk_z - 8 + (n >> 1) * 16) >> 4;
	return fortress_place_of(region_x, region_z, cx, cz, rng) && abs(*cx - chunk_x) <= 8 && abs(*cz - chunk_z) <= 8;
}

int fortress_step(WorldChunk *chunk)
{
	const Box clip = chunk_box(chunk);
	int n, i;
	for (n = chunk->structure_origin; n < 4; ++n) {
		JavaRandom rng;
		Start *s;
		Ctx c;
		int cx, cz;
		if (!fortress_near(chunk->chunk_x, chunk->chunk_z, n, &cx, &cz, &rng)) continue;
		s = start_slot(ST_FORTRESS, cx, cz);
		if (!s->used) {
			fortress_build(s, &rng);
			chunk->structure_origin = (u16)n;
			if (s->used) return 1;
			continue;
		}
		if (box_hits(&s->box, &clip)) {
			c.chunk = chunk;
			c.clip = clip;
			c.start = s;
			for (i = chunk->structure_piece; i < s->count; ++i) {
				if (!box_hits(&s->pieces[i].box, &clip)) continue;
				c.p = &s->pieces[i];
				fortress_place(&c);
				chunk->structure_origin = (u16)n;
				chunk->structure_piece = (u16)(i + 1);
				return 1;
			}
		}
		chunk->structure_piece = 0;
	}
	chunk->structure_origin = 0;
	chunk->structure_piece = 0;
	return 0;
}

int fortress_at(int x, int y, int z)
{
	int n, i, cx, cz;
	if (!in_nether()) return 0;
	for (n = 0; n < 4; ++n) {
		const Start *s;
		if (!fortress_near(chunk_coordinate(x), chunk_coordinate(z), n, &cx, &cz, NULL)) continue;
		s = start_cached(ST_FORTRESS, cx, cz);
		if (!s || !box_holds(&s->box, x, y, z)) continue;
		for (i = 0; i < s->count; ++i)
			if (box_holds(&s->pieces[i].box, x, y, z)) return 1;
		return 2;
	}
	return 0;
}
