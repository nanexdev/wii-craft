/* StructureMineshaftPieces of 1.7.10. */

enum { MS_ROOM, MS_ENTRANCE, MS_CORRIDOR, MS_CROSSING, MS_STAIRS };
enum { MS_RAILS = 1, MS_SPIDERS = 2, MS_TWO_FLOORS = 1 };

/* StructureMineshaftPieces.field_78818_a: the chest carts' contents, and one enchanted book. */
static const LootEntry mineshaft_loot[] = {
	{ ITEM_IRON_INGOT, 1, 5, 10 }, { ITEM_GOLD_INGOT, 1, 3, 5 }, { ITEM_REDSTONE, 4, 9, 5 }, { ITEM_DYE_BLUE, 4, 9, 5 }, { ITEM_DIAMOND, 1, 2, 3 },
	{ ITEM_COAL, 3, 8, 10 }, { ITEM_BREAD, 1, 3, 15 }, { ITEM_IRON_PICKAXE, 1, 1, 1 }, { BLOCK_RAIL, 4, 8, 1 }, { ITEM_MELON_SEEDS, 2, 4, 10 },
	{ ITEM_PUMPKIN_SEEDS, 2, 4, 10 }, { ITEM_SADDLE, 1, 1, 3 }, { ITEM_IRON_HORSE_ARMOR, 1, 1, 1 }, { ITEM_ENCHANTED_BOOK, 1, 1, 1 },
};
#define MINESHAFT_LOOT ((int)(sizeof mineshaft_loot / sizeof mineshaft_loot[0]))

static void mineshaft_extend(Start *s, JavaRandom *rng, int x, int y, int z, int dir, int depth);

/* The box a new piece would take, by its kind; 0 when another piece is in the way. */
static int mineshaft_box(const Start *s, JavaRandom *rng, int type, int x, int y, int z, int dir, Box *box)
{
	Box b = { x, y, z, x, y + 2, z };
	if (type == MS_CROSSING) {
		if (rand_int(rng, 4) == 0) b.y1 += 4;
		switch (dir) {
		case 2: b.x0 = x - 1; b.x1 = x + 3; b.z0 = z - 4; break;
		case 0: b.x0 = x - 1; b.x1 = x + 3; b.z1 = z + 4; break;
		case 1: b.x0 = x - 4; b.z0 = z - 1; b.z1 = z + 3; break;
		default: b.x1 = x + 4; b.z0 = z - 1; b.z1 = z + 3; break;
		}
	} else if (type == MS_STAIRS) {
		b.y0 = y - 5;
		switch (dir) {
		case 2: b.x1 = x + 2; b.z0 = z - 8; break;
		case 0: b.x1 = x + 2; b.z1 = z + 8; break;
		case 1: b.x0 = x - 8; b.z1 = z + 2; break;
		default: b.x1 = x + 8; b.z1 = z + 2; break;
		}
	} else {
		int n;
		for (n = rand_int(rng, 3) + 2; n > 0; --n) {
			int len = n * 5;
			b.x0 = x; b.x1 = x; b.z0 = z; b.z1 = z;
			switch (dir) {
			case 2: b.x1 = x + 2; b.z0 = z - (len - 1); break;
			case 0: b.x1 = x + 2; b.z1 = z + (len - 1); break;
			case 1: b.x0 = x - (len - 1); b.z1 = z + 2; break;
			default: b.x1 = x + (len - 1); b.z1 = z + 2; break;
			}
			if (!intersects(s, &b)) break;
		}
		if (n <= 0) return 0;
	}
	*box = b;
	return !intersects(s, box);
}

/* The ways on from a piece, as its buildComponent takes them. The piece is a copy: the list moves as it grows. */
static void mineshaft_grow(Start *s, JavaRandom *rng, const Piece p)
{
	const Box b = p.box;
	int depth = p.depth, i;
	if (p.type == MS_STAIRS) {
		if (p.dir == 2) mineshaft_extend(s, rng, b.x0, b.y0, b.z0 - 1, 2, depth);
		else if (p.dir == 0) mineshaft_extend(s, rng, b.x0, b.y0, b.z1 + 1, 0, depth);
		else if (p.dir == 1) mineshaft_extend(s, rng, b.x0 - 1, b.y0, b.z0, 1, depth);
		else mineshaft_extend(s, rng, b.x1 + 1, b.y0, b.z0, 3, depth);
	} else if (p.type == MS_CROSSING) {
		/* every side but the one it was entered by */
		if (p.extra != 0) mineshaft_extend(s, rng, b.x0 + 1, b.y0, b.z0 - 1, 2, depth);
		if (p.extra != 2) mineshaft_extend(s, rng, b.x0 + 1, b.y0, b.z1 + 1, 0, depth);
		if (p.extra != 3) mineshaft_extend(s, rng, b.x0 - 1, b.y0, b.z0 + 1, 1, depth);
		if (p.extra != 1) mineshaft_extend(s, rng, b.x1 + 1, b.y0, b.z0 + 1, 3, depth);
		if (p.flags & MS_TWO_FLOORS) {
			if (jrand_next(rng, 1)) mineshaft_extend(s, rng, b.x0 + 1, b.y0 + 4, b.z0 - 1, 2, depth);
			if (jrand_next(rng, 1)) mineshaft_extend(s, rng, b.x0 - 1, b.y0 + 4, b.z0 + 1, 1, depth);
			if (jrand_next(rng, 1)) mineshaft_extend(s, rng, b.x1 + 1, b.y0 + 4, b.z0 + 1, 3, depth);
			if (jrand_next(rng, 1)) mineshaft_extend(s, rng, b.x0 + 1, b.y0 + 4, b.z1 + 1, 0, depth);
		}
	} else {
		int turn = rand_int(rng, 4), y = b.y0 - 1 + rand_int(rng, 3);
		switch (p.dir) {
		case 2:
			if (turn <= 1) mineshaft_extend(s, rng, b.x0, y, b.z0 - 1, 2, depth);
			else if (turn == 2) mineshaft_extend(s, rng, b.x0 - 1, y, b.z0, 1, depth);
			else mineshaft_extend(s, rng, b.x1 + 1, y, b.z0, 3, depth);
			break;
		case 0:
			if (turn <= 1) mineshaft_extend(s, rng, b.x0, y, b.z1 + 1, 0, depth);
			else if (turn == 2) mineshaft_extend(s, rng, b.x0 - 1, y, b.z1 - 3, 1, depth);
			else mineshaft_extend(s, rng, b.x1 + 1, y, b.z1 - 3, 3, depth);
			break;
		case 1:
			if (turn <= 1) mineshaft_extend(s, rng, b.x0 - 1, y, b.z0, 1, depth);
			else if (turn == 2) mineshaft_extend(s, rng, b.x0, y, b.z0 - 1, 2, depth);
			else mineshaft_extend(s, rng, b.x0, y, b.z1 + 1, 0, depth);
			break;
		default:
			if (turn <= 1) mineshaft_extend(s, rng, b.x1 + 1, y, b.z0, 3, depth);
			else if (turn == 2) mineshaft_extend(s, rng, b.x1 - 3, y, b.z0 - 1, 2, depth);
			else mineshaft_extend(s, rng, b.x1 - 3, y, b.z1 + 1, 0, depth);
			break;
		}
		if (depth >= 8) return;
		/* side passages every five blocks */
		if (p.dir == 2 || p.dir == 0) {
			for (i = b.z0 + 3; i + 3 <= b.z1; i += 5) {
				int side = rand_int(rng, 5);
				if (side == 0) mineshaft_extend(s, rng, b.x0 - 1, b.y0, i, 1, depth + 1);
				else if (side == 1) mineshaft_extend(s, rng, b.x1 + 1, b.y0, i, 3, depth + 1);
			}
		} else {
			for (i = b.x0 + 3; i + 3 <= b.x1; i += 5) {
				int side = rand_int(rng, 5);
				if (side == 0) mineshaft_extend(s, rng, i, b.y0, b.z0 - 1, 2, depth + 1);
				else if (side == 1) mineshaft_extend(s, rng, i, b.y0, b.z1 + 1, 0, depth + 1);
			}
		}
	}
}

static void mineshaft_extend(Start *s, JavaRandom *rng, int x, int y, int z, int dir, int depth)
{
	Piece p = { 0 };
	int roll;
	/* no more than eight deep, nor 80 blocks from the room */
	if (depth > 8 || abs(x - s->pieces[0].box.x0) > 80 || abs(z - s->pieces[0].box.z0) > 80) return;
	roll = rand_int(rng, 100);
	p.type = roll >= 80 ? MS_CROSSING : roll >= 70 ? MS_STAIRS : MS_CORRIDOR;
	if (!mineshaft_box(s, rng, p.type, x, y, z, dir, &p.box)) return;
	p.depth = (u8)(depth + 1);
	p.dir = (s8)dir;
	if (p.type == MS_CROSSING) {
		p.dir = -1;
		p.extra = (u8)dir;
		if (p.box.y1 - p.box.y0 + 1 > 3) p.flags = MS_TWO_FLOORS;
	} else if (p.type == MS_CORRIDOR) {
		if (rand_int(rng, 3) == 0) p.flags = MS_RAILS;
		else if (rand_int(rng, 23) == 0) p.flags = MS_SPIDERS;
		p.extra = (u8)((dir == 2 || dir == 0 ? p.box.z1 - p.box.z0 + 1 : p.box.x1 - p.box.x0 + 1) / 5);
	}
	if (add_piece(s, &p) >= 0) mineshaft_grow(s, rng, p);
}

/* StructureMineshaftStart: the dirt room, what leads out of it, and the whole lowered under the sea. */
static void mineshaft_build(Start *s, JavaRandom *rng)
{
	Piece room = { 0 };
	Box b;
	int side, at, rise, top, height;
	room.type = MS_ROOM;
	room.dir = -1;
	room.box.x0 = (s->cx << 4) + 2;
	room.box.z0 = (s->cz << 4) + 2;
	room.box.y0 = 50;
	room.box.x1 = room.box.x0 + 7 + rand_int(rng, 6);
	room.box.y1 = 54 + rand_int(rng, 6);
	room.box.z1 = room.box.z0 + 7 + rand_int(rng, 6);
	if (add_piece(s, &room) < 0) return;
	b = room.box;
	rise = b.y1 - b.y0 + 1 - 4;
	if (rise <= 0) rise = 1;
	for (side = 0; side < 4; ++side) {
		int width = side < 2 ? b.x1 - b.x0 + 1 : b.z1 - b.z0 + 1;
		for (at = 0; at < width; at += 4) {
			int before = s->count, y, x, z, dir;
			Piece door = { 0 };
			const Box *next;
			at += rand_int(rng, width);
			if (at + 3 > width) break;
			y = b.y0 + rand_int(rng, rise) + 1;
			if (side == 0) { x = b.x0 + at; z = b.z0 - 1; dir = 2; }
			else if (side == 1) { x = b.x0 + at; z = b.z1 + 1; dir = 0; }
			else if (side == 2) { x = b.x0 - 1; z = b.z0 + at; dir = 1; }
			else { x = b.x1 + 1; z = b.z0 + at; dir = 3; }
			mineshaft_extend(s, rng, x, y, z, dir, 0);
			if (s->count == before) continue;
			/* the doorway the piece leaves in the room's wall */
			next = &s->pieces[before].box;
			door.type = MS_ENTRANCE;
			door.dir = -1;
			door.box = *next;
			if (side == 0) { door.box.z0 = b.z0; door.box.z1 = b.z0 + 1; }
			else if (side == 1) { door.box.z0 = b.z1 - 1; door.box.z1 = b.z1; }
			else if (side == 2) { door.box.x0 = b.x0; door.box.x1 = b.x0 + 1; }
			else { door.box.x0 = b.x1 - 1; door.box.x1 = b.x1; }
			add_piece(s, &door);
		}
	}
	start_bounds(s);
	/* markAvailableHeight with 10, taken from this world's sea level */
	height = s->box.y1 - s->box.y0 + 1;
	top = height + 1;
	if (top < SEA_LEVEL - 10) top += rand_int(rng, SEA_LEVEL - 10 - top);
	start_shift(s, top - s->box.y1);
	s->used = 1;
}

/* A torch on the beam at (1, 2, beam), seen from (1, 2, z) beside it. */
static void mineshaft_torch(Ctx *c, int z, int beam)
{
	int dx = wx(c->p, 1, beam) - wx(c->p, 1, z), dz = wz(c->p, 1, beam) - wz(c->p, 1, z);
	int torch = dx < 0 ? BLOCK_TORCH_WEST : dx > 0 ? BLOCK_TORCH_EAST : dz < 0 ? BLOCK_TORCH_NORTH : BLOCK_TORCH_SOUTH;
	put_chance(c, 0.05f, 1, 2, z, torch);
}

/* Corridor.generateStructureChestContents: a rail with a chest cart on it. */
static void mineshaft_cart(Ctx *c, int x, int y, int z)
{
	int cx = wx(c->p, x, z), cy = wy(c->p, y), cz = wz(c->p, x, z), shape = jrand_next(&c->rng, 1), rolls = 3 + rand_int(&c->rng, 4);
	ItemStack slots[27];
	JavaRandom rng;
	if (!inside(c, x, y, z) || get(c, x, y, z) != BLOCK_AIR || !carts_room()) return;
	/* the rail lies along x in pieces turned east or west */
	if (c->p->dir == 1 || c->p->dir == 3) shape ^= 1;
	put(c, x, y, z, BLOCK_RAIL);
	cell_data(c, cx, cy, cz, shape);
	if (!cell_claim(c, cx, cy, cz)) return;
	memset(slots, 0, sizeof slots);
	jrand_set_seed(&rng, cell_seed(cx, cy, cz, 772) ^ (u64)world_seed);
	loot_roll(&rng, mineshaft_loot, MINESHAFT_LOOT, rolls, slots, 27);
	carts_add_chest(cx + 0.5f, cy + 0.5f, cz + 0.5f, shape, slots);
}

static void mineshaft_corridor(Ctx *c)
{
	const Piece *p = c->p;
	int last = p->extra * 5 - 1, i, x, z;
	clear(c, 0, 0, 0, 2, 1, last);
	fill_chance(c, 0.8f, 0, 2, 0, 2, 2, last, BLOCK_AIR);
	if (p->flags & MS_SPIDERS) fill_chance(c, 0.6f, 0, 0, 0, 2, 1, last, BLOCK_COBWEB);
	for (i = 0; i < p->extra; ++i) {
		int at = 2 + i * 5, full;
		fill(c, 0, 0, at, 0, 1, at, BLOCK_OAK_FENCE, BLOCK_AIR, 0);
		fill(c, 2, 0, at, 2, 1, at, BLOCK_OAK_FENCE, BLOCK_AIR, 0);
		full = rand_int(&c->rng, 4) != 0;
		if (full) {
			fill(c, 0, 2, at, 2, 2, at, BLOCK_OAK_PLANKS, BLOCK_AIR, 0);
		} else {
			put(c, 0, 2, at, BLOCK_OAK_PLANKS);
			put(c, 2, 2, at, BLOCK_OAK_PLANKS);
		}
		for (x = 0; x <= 2; x += 2) put_chance(c, 0.1f, x, 2, at - 1, BLOCK_COBWEB);
		for (x = 0; x <= 2; x += 2) put_chance(c, 0.1f, x, 2, at + 1, BLOCK_COBWEB);
		for (x = 0; x <= 2; x += 2) put_chance(c, 0.05f, x, 2, at - 2, BLOCK_COBWEB);
		for (x = 0; x <= 2; x += 2) put_chance(c, 0.05f, x, 2, at + 2, BLOCK_COBWEB);
		/* a torch needs the beam to hang on */
		if (full) {
			mineshaft_torch(c, at - 1, at);
			mineshaft_torch(c, at + 1, at);
		}
		if (rand_int(&c->rng, 100) == 0) mineshaft_cart(c, 2, 0, at - 1);
		if (rand_int(&c->rng, 100) == 0) mineshaft_cart(c, 0, 0, at + 1);
		if (i == 0 && (p->flags & MS_SPIDERS)) {
			z = at - 1 + rand_int(&c->rng, 3);
			spawner_at(c, wx(p, 1, z), wy(p, 0), wz(p, 1, z), MOB_CAVE_SPIDER);
		}
	}
	for (x = 0; x <= 2; ++x)
		for (z = 0; z <= last; ++z)
			if (get(c, x, -1, z) == BLOCK_AIR) put(c, x, -1, z, BLOCK_OAK_PLANKS);
	if (!(p->flags & MS_RAILS)) return;
	for (z = 0; z <= last; ++z) {
		int lay = rand_float(&c->rng) < 0.7f;
		if (lay && inside(c, 1, 0, z) && is_opaque(get(c, 1, -1, z))) {
			put(c, 1, 0, z, BLOCK_RAIL);
			cell_data(c, wx(p, 1, z), wy(p, 0), wz(p, 1, z), p->dir == 1 || p->dir == 3);
		}
	}
}

static void mineshaft_place(Ctx *c)
{
	const Box *b = &c->p->box;
	int x, z;
	if (piece_wet(c)) return;
	switch (c->p->type) {
	case MS_ROOM:
		fill(c, b->x0, b->y0, b->z0, b->x1, b->y0, b->z1, BLOCK_DIRT, BLOCK_AIR, 1);
		clear(c, b->x0, b->y0 + 1, b->z0, b->x1, imin(b->y0 + 3, b->y1), b->z1);
		fill_dome(c, b->x0, b->y0 + 4, b->z0, b->x1, b->y1, b->z1, BLOCK_AIR);
		break;
	case MS_ENTRANCE:
		clear(c, b->x0, b->y1 - 2, b->z0, b->x1, b->y1, b->z1);
		break;
	case MS_CORRIDOR:
		mineshaft_corridor(c);
		break;
	case MS_STAIRS: {
		int i;
		clear(c, 0, 5, 0, 2, 7, 1);
		clear(c, 0, 0, 7, 2, 2, 8);
		for (i = 0; i < 5; ++i) clear(c, 0, 5 - i - (i < 4), 2 + i, 2, 7 - i, 2 + i);
		break;
	}
	case MS_CROSSING:
		if (c->p->flags & MS_TWO_FLOORS) {
			clear(c, b->x0 + 1, b->y0, b->z0, b->x1 - 1, b->y0 + 2, b->z1);
			clear(c, b->x0, b->y0, b->z0 + 1, b->x1, b->y0 + 2, b->z1 - 1);
			clear(c, b->x0 + 1, b->y1 - 2, b->z0, b->x1 - 1, b->y1, b->z1);
			clear(c, b->x0, b->y1 - 2, b->z0 + 1, b->x1, b->y1, b->z1 - 1);
			clear(c, b->x0 + 1, b->y0 + 3, b->z0 + 1, b->x1 - 1, b->y0 + 3, b->z1 - 1);
		} else {
			clear(c, b->x0 + 1, b->y0, b->z0, b->x1 - 1, b->y1, b->z1);
			clear(c, b->x0, b->y0, b->z0 + 1, b->x1, b->y1, b->z1 - 1);
		}
		for (x = 0; x < 2; ++x)
			for (z = 0; z < 2; ++z) {
				int px = x ? b->x1 - 1 : b->x0 + 1, pz = z ? b->z1 - 1 : b->z0 + 1;
				fill(c, px, b->y0, pz, px, b->y1, pz, BLOCK_OAK_PLANKS, BLOCK_AIR, 0);
			}
		for (x = b->x0; x <= b->x1; ++x)
			for (z = b->z0; z <= b->z1; ++z)
				if (get(c, x, b->y0 - 1, z) == BLOCK_AIR) put(c, x, b->y0 - 1, z, BLOCK_OAK_PLANKS);
		break;
	}
}
