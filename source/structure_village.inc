/* StructureVillagePieces and MapGenVillage of 1.7.10. */

enum { VG_HUT_GARDEN, VG_CHURCH, VG_LIBRARY, VG_WOOD_HUT, VG_HALL, VG_FIELD_BIG, VG_FIELD, VG_SMITH, VG_HOUSE, VG_LAMP, VG_WELL, VG_ROAD };
#define VG_WEIGHTED 9
#define VILLAGE_SPACING 32
#define VILLAGE_SEPARATION 8
#define VG_REACH 10 /* chunks a village may stretch from its start */
#define VG_GRID_HALF 160 /* blocks of biome looked up about the well: the farthest piece and its margin */
#define VG_SETTLED 0xff /* in a building's depth: it has been set on the ground */
#define VG_PENDING 128
#define VG_TILE_W 27 /* biome_grid is filled in tiles of this size */
#define VG_TILE_H 9
#define VG_TILES_X (BIOME_GRID_MAX / VG_TILE_W)
#define VG_TILES (VG_TILES_X * (BIOME_GRID_MAX / VG_TILE_H))

static const LootEntry smith_loot[] = {
	{ ITEM_DIAMOND, 1, 3, 3 }, { ITEM_IRON_INGOT, 1, 5, 10 }, { ITEM_GOLD_INGOT, 1, 3, 5 }, { ITEM_BREAD, 1, 3, 15 }, { ITEM_APPLE, 1, 3, 15 },
	{ ITEM_IRON_PICKAXE, 1, 1, 5 }, { ITEM_IRON_SWORD, 1, 1, 5 }, { ITEM_IRON_CHESTPLATE, 1, 1, 5 }, { ITEM_IRON_HELMET, 1, 1, 5 }, { ITEM_IRON_LEGGINGS, 1, 1, 5 },
	{ ITEM_IRON_BOOTS, 1, 1, 5 }, { BLOCK_OBSIDIAN, 3, 7, 5 }, { BLOCK_OAK_SAPLING, 3, 7, 5 }, { ITEM_SADDLE, 1, 1, 3 }, { ITEM_IRON_HORSE_ARMOR, 1, 1, 1 },
	{ ITEM_GOLD_HORSE_ARMOR, 1, 1, 1 }, { ITEM_DIAMOND_HORSE_ARMOR, 1, 1, 1 },
};

/* width, height and depth of each building */
static const u8 village_sizes[][3] = { { 5, 6, 5 }, { 5, 12, 9 }, { 9, 9, 6 }, { 4, 6, 5 }, { 9, 7, 11 }, { 13, 4, 9 }, { 7, 4, 9 }, { 10, 6, 7 }, { 9, 7, 12 }, { 3, 4, 2 }, { 6, 15, 6 } };

/* The list of PieceWeight: weight, and the bounds its limit is drawn between. */
static const u8 village_weights[VG_WEIGHTED][3] = { { 4, 2, 4 }, { 20, 0, 1 }, { 20, 0, 2 }, { 3, 2, 5 }, { 15, 0, 2 }, { 3, 1, 4 }, { 3, 2, 4 }, { 15, 0, 1 }, { 8, 0, 3 } };

static struct {
	u8 count[VG_WEIGHTED], limit[VG_WEIGHTED];
	int last, roads;
	int grid_x, grid_z; /* first cell of biome_grid */
	u16 pending[VG_PENDING];
} vg;

static int village_biome(int biome) { return biome == 1 || biome == 2 || biome == 35; }

/* WorldChunkManager.areBiomesViable, over the cells looked up for the whole village */
static int village_viable(int x, int z, int radius)
{
	int x0 = ((x - radius) >> 2) - vg.grid_x, x1 = ((x + radius) >> 2) - vg.grid_x, z0 = ((z - radius) >> 2) - vg.grid_z, z1 = ((z + radius) >> 2) - vg.grid_z, row, k;
	if (x0 < 0 || z0 < 0 || x1 >= BIOME_GRID_MAX || z1 >= BIOME_GRID_MAX) return 0;
	for (row = z0; row <= z1; ++row)
		for (k = x0; k <= x1; ++k)
			if (!village_biome(biome_grid[row * BIOME_GRID_MAX + k])) return 0;
	return 1;
}

static int village_add(Start *s, JavaRandom *rng, int type, int x, int y, int z, int dir, int depth)
{
	Piece p = { 0 };
	const u8 *size = village_sizes[type];
	int i;
	p.box = box_facing(x, y, z, 0, 0, 0, size[0], size[1], size[2], dir);
	if (intersects(s, &p.box)) return -1;
	p.type = (u8)type;
	p.dir = (s8)dir;
	p.depth = (u8)depth;
	if (type == VG_HUT_GARDEN) p.flags = (u8)jrand_next(rng, 1); /* a fenced roof with a ladder to it */
	else if (type == VG_WOOD_HUT) {
		p.flags = (u8)jrand_next(rng, 1); /* a low roof */
		p.extra = (u8)rand_int(rng, 3); /* where the table stands, or none */
	} else if (type == VG_FIELD_BIG || type == VG_FIELD) {
		for (i = 0; i < (type == VG_FIELD_BIG ? 4 : 2); ++i) {
			int crop = rand_int(rng, 5);
			p.extra |= (u8)((crop == 0 ? 1 : crop == 1 ? 2 : 0) << (i * 2));
		}
	}
	return add_piece(s, &p);
}

/* getNextVillageStructureComponent: a building by weight, or a lamp post when none will go. Returns the piece, or -1. */
static int village_pick(Start *s, JavaRandom *rng, int x, int y, int z, int dir, int depth)
{
	int i, total = 0, left = 0, tries;
	for (i = 0; i < VG_WEIGHTED; ++i)
		if (vg.count[i] < vg.limit[i]) {
			total += village_weights[i][0];
			++left;
		}
	if (!total) return -1;
	for (tries = 0; tries < 5; ++tries) {
		int roll = rand_int(rng, total);
		for (i = 0; i < VG_WEIGHTED; ++i) {
			int made;
			if (vg.count[i] >= vg.limit[i]) continue;
			roll -= village_weights[i][0];
			if (roll >= 0) continue;
			if (i == vg.last && left > 1) break;
			made = village_add(s, rng, i, x, y, z, dir, depth);
			if (made >= 0) {
				++vg.count[i];
				vg.last = i;
				return made;
			}
		}
	}
	return village_add(s, rng, VG_LAMP, x, y, z, dir, depth);
}

static int village_in_range(const Start *s, int x, int z) { return abs(x - s->pieces[0].box.x0) <= 112 && abs(z - s->pieces[0].box.z0) <= 112; }

static int village_piece_viable(const Start *s, int piece)
{
	const Box *b = &s->pieces[piece].box;
	return village_viable((b->x0 + b->x1) / 2, (b->z0 + b->z1) / 2, imax(b->x1 - b->x0, b->z1 - b->z0) / 2 + 4);
}

/* A building beside a road; returns its piece or -1. */
static int village_build_at(Start *s, JavaRandom *rng, int x, int y, int z, int dir, int depth)
{
	int made;
	if (depth > 50 || !village_in_range(s, x, z)) return -1;
	made = village_pick(s, rng, x, y, z, dir, depth + 1);
	if (made >= 0 && !village_piece_viable(s, made)) {
		--s->count;
		return -1;
	}
	return made;
}

static void village_road_at(Start *s, JavaRandom *rng, int x, int y, int z, int dir, int depth)
{
	int length;
	if (depth > 3 || !village_in_range(s, x, z) || vg.roads >= VG_PENDING) return;
	for (length = 7 * (3 + rand_int(rng, 3)); length >= 7; length -= 7) {
		Piece p = { 0 };
		p.box = box_facing(x, y, z, 0, 0, 0, 3, 3, length, dir);
		if (intersects(s, &p.box)) continue;
		if (p.box.y0 <= 10) return;
		p.type = VG_ROAD;
		p.dir = (s8)dir;
		p.depth = (u8)depth;
		if (add_piece(s, &p) < 0) return;
		if (!village_piece_viable(s, s->count - 1)) --s->count;
		else vg.pending[vg.roads++] = (u16)(s->count - 1);
		return;
	}
}

/* Path.buildComponent: houses along both sides, then maybe a road off each. */
static void village_grow_road(Start *s, JavaRandom *rng, const Piece p)
{
	const Box *b = &p.box;
	int length = imax(b->x1 - b->x0, b->z1 - b->z0) + 1, side, i, placed = 0;
	for (side = 0; side < 2; ++side)
		for (i = rand_int(rng, 5); i < length - 8; i += 2 + rand_int(rng, 5)) {
			int made;
			if (p.dir == 0 || p.dir == 2) made = village_build_at(s, rng, side ? b->x1 + 1 : b->x0 - 1, b->y0, b->z0 + i, side ? 3 : 1, p.depth);
			else made = village_build_at(s, rng, b->x0 + i, b->y0, side ? b->z1 + 1 : b->z0 - 1, side ? 0 : 2, p.depth);
			if (made >= 0) {
				const Box *h = &s->pieces[made].box;
				i += imax(h->x1 - h->x0, h->z1 - h->z0) + 1;
				placed = 1;
			}
		}
	if (placed && rand_int(rng, 3) > 0) {
		if (p.dir == 0) village_road_at(s, rng, b->x0 - 1, b->y0, b->z1 - 2, 1, p.depth);
		else if (p.dir == 1) village_road_at(s, rng, b->x0, b->y0, b->z0 - 1, 2, p.depth);
		else if (p.dir == 2) village_road_at(s, rng, b->x0 - 1, b->y0, b->z0, 1, p.depth);
		else village_road_at(s, rng, b->x1 - 2, b->y0, b->z0 - 1, 2, p.depth);
	}
	if (placed && rand_int(rng, 3) > 0) {
		if (p.dir == 0) village_road_at(s, rng, b->x1 + 1, b->y0, b->z1 - 2, 3, p.depth);
		else if (p.dir == 1) village_road_at(s, rng, b->x0, b->y0, b->z1 + 1, 0, p.depth);
		else if (p.dir == 2) village_road_at(s, rng, b->x1 + 1, b->y0, b->z0, 3, p.depth);
		else village_road_at(s, rng, b->x1 - 2, b->y0, b->z1 + 1, 0, p.depth);
	}
}

/* First biome cell looked up for the village of an origin chunk, along either axis. */
static int village_grid_at(int c) { return ((c << 4) + 2 - VG_GRID_HALF) >> 2; }

/* Looks up one more tile of the biomes around a village. Returns 0 when biome_grid holds them all. The whole grid at once takes longer than a frame. */
static int village_grid_step(int cx, int cz)
{
	u8 tile[VG_TILE_W * VG_TILE_H];
	int x = village_grid_at(cx), z = village_grid_at(cz), tx, tz, row;
	if (grid_fill.seed != world_seed || grid_fill.x != x || grid_fill.z != z) {
		grid_fill.seed = world_seed;
		grid_fill.x = x;
		grid_fill.z = z;
		grid_fill.tiles = 0;
	}
	if (grid_fill.tiles == VG_TILES) return 0;
	tx = grid_fill.tiles % VG_TILES_X * VG_TILE_W;
	tz = grid_fill.tiles / VG_TILES_X * VG_TILE_H;
	biome_cells(x + tx, z + tz, VG_TILE_W, VG_TILE_H, tile);
	for (row = 0; row < VG_TILE_H; ++row) memcpy(&biome_grid[(tz + row) * BIOME_GRID_MAX + tx], &tile[row * VG_TILE_W], VG_TILE_W);
	++grid_fill.tiles;
	return 1;
}

/* MapGenVillage.Start: the well, the roads from it and what stands along them. biome_grid must hold the village's cells. */
static void village_build(Start *s, JavaRandom *rng)
{
	Piece well = { 0 };
	int i, others = 0, biome;
	memset(&vg, 0, sizeof vg);
	vg.last = -1;
	for (i = 0; i < VG_WEIGHTED; ++i) vg.limit[i] = (u8)(village_weights[i][1] + rand_int(rng, village_weights[i][2] - village_weights[i][1] + 1));
	well.type = VG_WELL;
	well.box.x0 = (s->cx << 4) + 2;
	well.box.z0 = (s->cz << 4) + 2;
	well.dir = (s8)rand_int(rng, 4);
	well.box.x1 = well.box.x0 + 5;
	well.box.z1 = well.box.z0 + 5;
	well.box.y0 = 64;
	well.box.y1 = 78;
	s->count = 0;
	s->used = 1;
	if (add_piece(s, &well) < 0) return;
	vg.grid_x = village_grid_at(s->cx);
	vg.grid_z = village_grid_at(s->cz);
	biome = spot_biome(well.box.x0, well.box.z0, 0);
	s->variant = biome == 2 || biome == 17;
	village_road_at(s, rng, well.box.x0 - 1, 74, well.box.z0 + 1, 1, 0);
	village_road_at(s, rng, well.box.x1 + 1, 74, well.box.z0 + 1, 3, 0);
	village_road_at(s, rng, well.box.x0 + 1, 74, well.box.z0 - 1, 2, 0);
	village_road_at(s, rng, well.box.x0 + 1, 74, well.box.z1 + 1, 0, 0);
	/* buildings grow nothing, so only the order of the roads matters */
	while (vg.roads) {
		int at = rand_int(rng, vg.roads), piece = vg.pending[at];
		memmove(&vg.pending[at], &vg.pending[at + 1], (size_t)(vg.roads - at - 1) * sizeof vg.pending[0]);
		--vg.roads;
		village_grow_road(s, rng, s->pieces[piece]);
	}
	for (i = 0; i < s->count; ++i)
		if (s->pieces[i].type != VG_ROAD) ++others;
	if (others <= 2) {
		s->count = 0;
		return;
	}
	start_bounds(s);
}

/* Each building settles to the average height of the ground under it, as it is first needed: all at once would mean the noise for the whole village in one go. */
static void village_settle(Piece *p)
{
	int height, ground;
	if (p->type == VG_ROAD || p->depth == VG_SETTLED) return;
	height = p->box.y1 - p->box.y0;
	ground = average_ground(&p->box);
	p->box.y0 = p->type == VG_WELL ? ground - 11 : ground;
	p->box.y1 = p->box.y0 + height;
	p->depth = VG_SETTLED;
}

/* ---- placing ---- */

/* a desert village is the same one in sandstone */
static int village_block(const Ctx *c, int block)
{
	if (!c->start->variant || c->p->type == VG_WELL) return block; /* the well comes before the village knows its biome, and stays cobblestone */
	if (block == BLOCK_LOG || block == BLOCK_COBBLESTONE || block == BLOCK_GRAVEL) return BLOCK_SANDSTONE;
	if (block == BLOCK_OAK_PLANKS) return BLOCK_SMOOTH_SANDSTONE;
	if (block == BLOCK_OAK_STAIRS || block == BLOCK_COBBLE_STAIRS) return BLOCK_SANDSTONE_STAIRS;
	return block;
}

static void vput(const Ctx *c, int x, int y, int z, int block) { put(c, x, y, z, village_block(c, block)); }
static void vfill(const Ctx *c, int x0, int y0, int z0, int x1, int y1, int z1, int block)
{
	int b = village_block(c, block);
	fill(c, x0, y0, z0, x1, y1, z1, b, b, 0);
}
static void vair(const Ctx *c, int x0, int y0, int z0, int x1, int y1, int z1) { clear(c, x0, y0, z0, x1, y1, z1); }
static void vstairs(const Ctx *c, int base, int lx, int lz, int x, int y, int z) { put_stairs(c, village_block(c, base), lx, lz, x, y, z); }
/* a pane or bar and the like, row by row: each entry is x, y, z */
static void vputs(const Ctx *c, int block, const s8 (*at)[3], int n)
{
	int i;
	for (i = 0; i < n; ++i) vput(c, at[i][0], at[i][1], at[i][2], block);
}
#define VPUTS(c, block, at) vputs(c, block, at, (int)(sizeof at / sizeof at[0]))

/* A torch on the wall toward (lx, lz). */
static void vtorch(const Ctx *c, int x, int y, int z, int lx, int lz) { put(c, x, y, z, BLOCK_TORCH_WEST + side_of(c->p, lx, lz)); }

/* A wooden door shut on the inner side of the front wall, and a step up to it where the ground falls away. */
static void vdoor(const Ctx *c, int x, int y, int z)
{
	int side = side_of(c->p, 0, 1);
	put_data(c, x, y, z, BLOCK_OAK_DOOR, side * 4);
	put_data(c, x, y + 1, z, BLOCK_OAK_DOOR, side * 4 | 1);
}

static void vstep(const Ctx *c, int x)
{
	if (get(c, x, 0, -1) == BLOCK_AIR && get(c, x, -1, -1) != BLOCK_AIR) vstairs(c, BLOCK_COBBLE_STAIRS, 0, 1, x, 0, -1);
}

/* clearCurrentPositionBlocksUpwards over an area, and footings under it down to the ground */
static void vsettle(const Ctx *c, int x0, int z0, int x1, int z1, int top, int footing)
{
	int x, z;
	for (z = z0; z <= z1; ++z)
		for (x = x0; x <= x1; ++x) {
			int px = wx(c->p, x, z), py = wy(c->p, top), pz = wz(c->p, x, z);
			while (py < CHUNK_HEIGHT && box_holds(&c->clip, px, py, pz) && cell_get(c, px, py, pz) != BLOCK_AIR) cell_put(c, px, py++, pz, BLOCK_AIR);
			fill_down(c, x, -1, z, village_block(c, footing));
		}
}

/* The villagers that come with a building, standing in a row. */
static void village_folk(const Ctx *c, int x, int y, int z, int count, int profession, int other)
{
	int i;
	for (i = 0; i < count; ++i) villager_at(c, wx(c->p, x + i, z), wy(c->p, y), wz(c->p, x + i, z), i == 0 ? profession : other);
}

static void village_crops(Ctx *c, int strip, int x, int z)
{
	int kind = c->p->extra >> (strip * 2) & 3, px = wx(c->p, x, z), py = wy(c->p, 1), pz = wz(c->p, x, z);
	/* a generated crop grows like a sown one */
	if (box_holds(&c->clip, px, py, pz) && !block_edited(px, py, pz)) farm_register(px, py, pz);
	put_data(c, x, 1, z, kind == 1 ? BLOCK_CARROTS : kind == 2 ? BLOCK_POTATOES : BLOCK_WHEAT, 2 + rand_int(&c->rng, 6));
}

/* Path: gravel in place of the top of the ground along it. */
static void village_path(const Ctx *c)
{
	const Box *b = &c->p->box;
	int x, z, gravel = village_block(c, BLOCK_GRAVEL);
	for (x = imax(b->x0, c->clip.x0); x <= imin(b->x1, c->clip.x1); ++x)
		for (z = imax(b->z0, c->clip.z0); z <= imin(b->z1, c->clip.z1); ++z) {
			/* the chunk kept the heights it was made from */
			int y = c->chunk->heights[x - c->clip.x0 + HEIGHT_RING][z - c->clip.z0 + HEIGHT_RING], above;
			cell_put(c, x, y, z, gravel);
			above = cell_get(c, x, y + 1, z);
			if (above != BLOCK_AIR && block_def(above)->flags & BF_PLANT) cell_put(c, x, y + 1, z, BLOCK_AIR);
		}
}

static void village_well(const Ctx *c)
{
	int x, z;
	fill(c, 1, 0, 1, 4, 12, 4, village_block(c, BLOCK_COBBLESTONE), BLOCK_WATER_SOURCE, 0);
	vair(c, 2, 12, 2, 3, 12, 3);
	for (x = 1; x <= 4; x += 3)
		for (z = 1; z <= 4; z += 3) vfill(c, x, 13, z, x, 14, z, BLOCK_OAK_FENCE);
	vfill(c, 1, 15, 1, 4, 15, 4, BLOCK_COBBLESTONE);
	for (z = 0; z <= 5; ++z)
		for (x = 0; x <= 5; ++x) {
			if (x != 0 && x != 5 && z != 0 && z != 5) continue;
			vput(c, x, 11, z, BLOCK_GRAVEL);
			vair(c, x, 12, z, x, 14, z);
		}
}

static void village_lamp(const Ctx *c)
{
	vair(c, 0, 0, 0, 2, 3, 1);
	vfill(c, 1, 0, 0, 1, 2, 0, BLOCK_OAK_FENCE);
	vput(c, 1, 3, 0, BLOCK_BLACK_WOOL);
	vtorch(c, 0, 3, 0, 1, 0);
	vtorch(c, 1, 3, 1, 0, -1);
	vtorch(c, 2, 3, 0, -1, 0);
	vtorch(c, 1, 3, -1, 0, 1);
}

static void village_church(const Ctx *c)
{
	static const s8 cobble[9][3] = { { 0, 11, 2 }, { 4, 11, 2 }, { 2, 11, 0 }, { 2, 11, 4 }, { 1, 1, 6 }, { 1, 1, 7 }, { 2, 1, 7 }, { 3, 1, 6 }, { 3, 1, 7 } };
	static const s8 panes[15][3] = { { 0, 2, 2 }, { 0, 3, 2 }, { 4, 2, 2 }, { 4, 3, 2 }, { 0, 6, 2 }, { 0, 7, 2 }, { 4, 6, 2 }, { 4, 7, 2 }, { 2, 6, 0 }, { 2, 7, 0 }, { 2, 6, 4 }, { 2, 7, 4 }, { 0, 3, 6 }, { 4, 3, 6 }, { 2, 3, 8 } };
	static const s8 walls[11][6] = { { 1, 0, 0, 3, 0, 8 }, { 1, 1, 0, 3, 10, 0 }, { 0, 1, 1, 0, 10, 3 }, { 4, 1, 1, 4, 10, 3 }, { 0, 0, 4, 0, 4, 7 }, { 4, 0, 4, 4, 4, 7 }, { 1, 1, 8, 3, 4, 8 }, { 1, 5, 4, 3, 10, 4 }, { 1, 5, 5, 3, 5, 7 }, { 0, 9, 0, 4, 9, 4 }, { 0, 4, 0, 4, 4, 4 } };
	int i;
	vair(c, 1, 1, 1, 3, 3, 7);
	vair(c, 1, 5, 1, 3, 9, 3);
	for (i = 0; i < 11; ++i) vfill(c, walls[i][0], walls[i][1], walls[i][2], walls[i][3], walls[i][4], walls[i][5], BLOCK_COBBLESTONE);
	VPUTS(c, BLOCK_COBBLESTONE, cobble);
	vstairs(c, BLOCK_COBBLE_STAIRS, 0, 1, 1, 1, 5);
	vstairs(c, BLOCK_COBBLE_STAIRS, 0, 1, 2, 1, 6);
	vstairs(c, BLOCK_COBBLE_STAIRS, 0, 1, 3, 1, 5);
	vstairs(c, BLOCK_COBBLE_STAIRS, -1, 0, 1, 2, 7);
	vstairs(c, BLOCK_COBBLE_STAIRS, 1, 0, 3, 2, 7);
	VPUTS(c, BLOCK_GLASS_PANE, panes);
	vtorch(c, 2, 4, 7, 0, 1);
	vtorch(c, 1, 4, 6, -1, 0);
	vtorch(c, 3, 4, 6, 1, 0);
	vtorch(c, 2, 4, 5, 0, -1);
	for (i = 1; i <= 9; ++i) put(c, 3, i, 3, BLOCK_LADDER_WEST + side_of(c->p, 1, 0));
	vair(c, 2, 1, 0, 2, 2, 0);
	vdoor(c, 2, 1, 0);
	vstep(c, 2);
	vsettle(c, 0, 0, 4, 8, 12, BLOCK_COBBLESTONE);
	village_folk(c, 2, 1, 2, 1, 2, 2);
}

/* the steep roof over the library and the hall */
static void village_gable(const Ctx *c, int y)
{
	int i, x;
	for (i = -1; i <= 2; ++i)
		for (x = 0; x <= 8; ++x) {
			vstairs(c, BLOCK_OAK_STAIRS, 0, 1, x, y + i, i);
			vstairs(c, BLOCK_OAK_STAIRS, 0, -1, x, y + i, 5 - i);
		}
}

static void village_library(const Ctx *c)
{
	static const s8 shell[16][6] = { { 0, 0, 0, 8, 0, 5 }, { 0, 5, 0, 8, 5, 5 }, { 0, 6, 1, 8, 6, 4 }, { 0, 7, 2, 8, 7, 3 }, { 0, 1, 0, 0, 1, 5 }, { 1, 1, 5, 8, 1, 5 }, { 8, 1, 0, 8, 1, 4 }, { 2, 1, 0, 7, 1, 0 }, { 0, 2, 0, 0, 4, 0 }, { 0, 2, 5, 0, 4, 5 }, { 8, 2, 5, 8, 4, 5 }, { 8, 2, 0, 8, 4, 0 }, { 0, 2, 1, 0, 4, 4 }, { 1, 2, 5, 7, 4, 5 }, { 8, 2, 1, 8, 4, 4 }, { 1, 2, 0, 7, 4, 0 } };
	static const s8 panes[18][3] = { { 4, 2, 0 }, { 5, 2, 0 }, { 6, 2, 0 }, { 4, 3, 0 }, { 5, 3, 0 }, { 6, 3, 0 }, { 0, 2, 2 }, { 0, 2, 3 }, { 0, 3, 2 }, { 0, 3, 3 }, { 8, 2, 2 }, { 8, 2, 3 }, { 8, 3, 2 }, { 8, 3, 3 }, { 2, 2, 5 }, { 3, 2, 5 }, { 5, 2, 5 }, { 6, 2, 5 } };
	int i;
	vair(c, 1, 1, 1, 7, 5, 4);
	for (i = 0; i < 4; ++i) vfill(c, shell[i][0], shell[i][1], shell[i][2], shell[i][3], shell[i][4], shell[i][5], BLOCK_COBBLESTONE);
	village_gable(c, 6);
	for (i = 4; i < 12; ++i) vfill(c, shell[i][0], shell[i][1], shell[i][2], shell[i][3], shell[i][4], shell[i][5], BLOCK_COBBLESTONE);
	for (i = 12; i < 16; ++i) vfill(c, shell[i][0], shell[i][1], shell[i][2], shell[i][3], shell[i][4], shell[i][5], BLOCK_OAK_PLANKS);
	VPUTS(c, BLOCK_GLASS_PANE, panes);
	vfill(c, 1, 4, 1, 7, 4, 1, BLOCK_OAK_PLANKS);
	vfill(c, 1, 4, 4, 7, 4, 4, BLOCK_OAK_PLANKS);
	vfill(c, 1, 3, 4, 7, 3, 4, BLOCK_BOOKSHELF);
	vput(c, 7, 1, 4, BLOCK_OAK_PLANKS);
	vstairs(c, BLOCK_OAK_STAIRS, 1, 0, 7, 1, 3);
	for (i = 3; i <= 6; ++i) vstairs(c, BLOCK_OAK_STAIRS, 0, 1, i, 1, 4);
	vput(c, 6, 1, 3, BLOCK_OAK_FENCE);
	vput(c, 6, 2, 3, BLOCK_WOOD_PLATE);
	vput(c, 4, 1, 3, BLOCK_OAK_FENCE);
	vput(c, 4, 2, 3, BLOCK_WOOD_PLATE);
	vput(c, 7, 1, 1, BLOCK_CRAFTING_TABLE);
	vair(c, 1, 1, 0, 1, 2, 0);
	vdoor(c, 1, 1, 0);
	vstep(c, 1);
	vsettle(c, 0, 0, 8, 5, 9, BLOCK_COBBLESTONE);
	village_folk(c, 2, 1, 2, 1, 1, 1);
}

static void village_garden_hut(const Ctx *c)
{
	static const s8 posts[12][3] = { { 0, 1, 0 }, { 0, 2, 0 }, { 0, 3, 0 }, { 4, 1, 0 }, { 4, 2, 0 }, { 4, 3, 0 }, { 0, 1, 4 }, { 0, 2, 4 }, { 0, 3, 4 }, { 4, 1, 4 }, { 4, 2, 4 }, { 4, 3, 4 } };
	static const s8 front[7][3] = { { 1, 1, 0 }, { 1, 2, 0 }, { 1, 3, 0 }, { 2, 3, 0 }, { 3, 3, 0 }, { 3, 2, 0 }, { 3, 1, 0 } };
	int i;
	vfill(c, 0, 0, 0, 4, 0, 4, BLOCK_COBBLESTONE);
	vfill(c, 0, 4, 0, 4, 4, 4, BLOCK_LOG);
	vfill(c, 1, 4, 1, 3, 4, 3, BLOCK_OAK_PLANKS);
	VPUTS(c, BLOCK_COBBLESTONE, posts);
	vfill(c, 0, 1, 1, 0, 3, 3, BLOCK_OAK_PLANKS);
	vfill(c, 4, 1, 1, 4, 3, 3, BLOCK_OAK_PLANKS);
	vfill(c, 1, 1, 4, 3, 3, 4, BLOCK_OAK_PLANKS);
	vput(c, 0, 2, 2, BLOCK_GLASS_PANE);
	vput(c, 2, 2, 4, BLOCK_GLASS_PANE);
	vput(c, 4, 2, 2, BLOCK_GLASS_PANE);
	VPUTS(c, BLOCK_OAK_PLANKS, front);
	vstep(c, 2);
	vair(c, 1, 1, 1, 3, 3, 3);
	if (c->p->flags) {
		for (i = 0; i <= 4; ++i) {
			vput(c, i, 5, 0, BLOCK_OAK_FENCE);
			vput(c, i, 5, 4, BLOCK_OAK_FENCE);
		}
		for (i = 1; i <= 3; ++i) {
			vput(c, 0, 5, i, BLOCK_OAK_FENCE);
			vput(c, 4, 5, i, BLOCK_OAK_FENCE);
		}
		for (i = 1; i <= 4; ++i) put(c, 3, i, 3, BLOCK_LADDER_WEST + side_of(c->p, 0, 1));
	}
	vtorch(c, 2, 3, 1, 0, -1);
	vsettle(c, 0, 0, 4, 4, 6, BLOCK_COBBLESTONE);
	village_folk(c, 1, 1, 2, 1, 0, 0);
}

static void village_wood_hut(const Ctx *c)
{
	static const s8 logs[10][3] = { { 1, 4, 0 }, { 2, 4, 0 }, { 1, 4, 4 }, { 2, 4, 4 }, { 0, 4, 1 }, { 0, 4, 2 }, { 0, 4, 3 }, { 3, 4, 1 }, { 3, 4, 2 }, { 3, 4, 3 } };
	int roof = c->p->flags ? 4 : 5;
	vair(c, 1, 1, 1, 3, 5, 4);
	vfill(c, 0, 0, 0, 3, 0, 4, BLOCK_COBBLESTONE);
	vfill(c, 1, 0, 1, 2, 0, 3, BLOCK_DIRT);
	vfill(c, 1, roof, 1, 2, roof, 3, BLOCK_LOG);
	VPUTS(c, BLOCK_LOG, logs);
	vfill(c, 0, 1, 0, 0, 3, 0, BLOCK_LOG);
	vfill(c, 3, 1, 0, 3, 3, 0, BLOCK_LOG);
	vfill(c, 0, 1, 4, 0, 3, 4, BLOCK_LOG);
	vfill(c, 3, 1, 4, 3, 3, 4, BLOCK_LOG);
	vfill(c, 0, 1, 1, 0, 3, 3, BLOCK_OAK_PLANKS);
	vfill(c, 3, 1, 1, 3, 3, 3, BLOCK_OAK_PLANKS);
	vfill(c, 1, 1, 0, 2, 3, 0, BLOCK_OAK_PLANKS);
	vfill(c, 1, 1, 4, 2, 3, 4, BLOCK_OAK_PLANKS);
	vput(c, 0, 2, 2, BLOCK_GLASS_PANE);
	vput(c, 3, 2, 2, BLOCK_GLASS_PANE);
	if (c->p->extra > 0) {
		vput(c, c->p->extra, 1, 3, BLOCK_OAK_FENCE);
		vput(c, c->p->extra, 2, 3, BLOCK_WOOD_PLATE);
	}
	vair(c, 1, 1, 0, 1, 2, 0);
	vdoor(c, 1, 1, 0);
	vstep(c, 1);
	vsettle(c, 0, 0, 3, 4, 6, BLOCK_COBBLESTONE);
	village_folk(c, 1, 1, 2, 1, 0, 0);
}

static void village_hall(const Ctx *c)
{
	static const s8 planks[4][3] = { { 0, 4, 2 }, { 0, 4, 3 }, { 8, 4, 2 }, { 8, 4, 3 } };
	static const s8 logs[4][3] = { { 0, 2, 1 }, { 0, 2, 4 }, { 8, 2, 1 }, { 8, 2, 4 } };
	static const s8 panes[8][3] = { { 0, 2, 2 }, { 0, 2, 3 }, { 8, 2, 2 }, { 8, 2, 3 }, { 2, 2, 5 }, { 3, 2, 5 }, { 5, 2, 0 }, { 6, 2, 5 } };
	vair(c, 1, 1, 1, 7, 4, 4);
	vair(c, 2, 1, 6, 8, 4, 10);
	vfill(c, 2, 0, 6, 8, 0, 10, BLOCK_DIRT);
	vput(c, 6, 0, 6, BLOCK_COBBLESTONE);
	vfill(c, 2, 1, 6, 2, 1, 10, BLOCK_OAK_FENCE);
	vfill(c, 8, 1, 6, 8, 1, 10, BLOCK_OAK_FENCE);
	vfill(c, 3, 1, 10, 7, 1, 10, BLOCK_OAK_FENCE);
	vfill(c, 1, 0, 1, 7, 0, 4, BLOCK_OAK_PLANKS);
	vfill(c, 0, 0, 0, 0, 3, 5, BLOCK_COBBLESTONE);
	vfill(c, 8, 0, 0, 8, 3, 5, BLOCK_COBBLESTONE);
	vfill(c, 1, 0, 0, 7, 1, 0, BLOCK_COBBLESTONE);
	vfill(c, 1, 0, 5, 7, 1, 5, BLOCK_COBBLESTONE);
	vfill(c, 1, 2, 0, 7, 3, 0, BLOCK_OAK_PLANKS);
	vfill(c, 1, 2, 5, 7, 3, 5, BLOCK_OAK_PLANKS);
	vfill(c, 0, 4, 1, 8, 4, 1, BLOCK_OAK_PLANKS);
	vfill(c, 0, 4, 4, 8, 4, 4, BLOCK_OAK_PLANKS);
	vfill(c, 0, 5, 2, 8, 5, 3, BLOCK_OAK_PLANKS);
	VPUTS(c, BLOCK_OAK_PLANKS, planks);
	village_gable(c, 4);
	VPUTS(c, BLOCK_LOG, logs);
	VPUTS(c, BLOCK_GLASS_PANE, panes);
	vput(c, 2, 1, 3, BLOCK_OAK_FENCE);
	vput(c, 2, 2, 3, BLOCK_WOOD_PLATE);
	vput(c, 1, 1, 4, BLOCK_OAK_PLANKS);
	vstairs(c, BLOCK_OAK_STAIRS, 0, 1, 2, 1, 4);
	vstairs(c, BLOCK_OAK_STAIRS, -1, 0, 1, 1, 3);
	vfill(c, 5, 0, 1, 7, 0, 3, BLOCK_DOUBLE_STONE_SLAB);
	vput(c, 6, 1, 1, BLOCK_DOUBLE_STONE_SLAB);
	vput(c, 6, 1, 2, BLOCK_DOUBLE_STONE_SLAB);
	vair(c, 2, 1, 0, 2, 2, 0);
	vtorch(c, 2, 3, 1, 0, -1);
	vdoor(c, 2, 1, 0);
	vstep(c, 2);
	vair(c, 6, 1, 5, 6, 2, 5);
	vtorch(c, 6, 3, 4, 0, 1);
	vdoor(c, 6, 1, 5);
	vsettle(c, 0, 0, 8, 4, 7, BLOCK_COBBLESTONE);
	village_folk(c, 4, 1, 2, 2, 4, 0);
}

static void village_farm(Ctx *c, int strips)
{
	int width = strips * 3 + 1, strip, x, z;
	vair(c, 0, 1, 0, width - 1, 4, 8);
	for (strip = 0; strip < strips; ++strip)
		for (x = strip * 3 + 1; x <= strip * 3 + 2; ++x)
			for (z = 1; z <= 7; ++z) put_data(c, x, 0, z, BLOCK_FARMLAND, 1);
	for (x = 0; x < width; x += 6) vfill(c, x, 0, 0, x, 0, 8, BLOCK_LOG);
	vfill(c, 1, 0, 0, width - 2, 0, 0, BLOCK_LOG);
	vfill(c, 1, 0, 8, width - 2, 0, 8, BLOCK_LOG);
	for (x = 3; x < width; x += 6) vfill(c, x, 0, 1, x, 0, 7, BLOCK_WATER_SOURCE);
	for (z = 1; z <= 7; ++z)
		for (strip = 0; strip < strips; ++strip)
			for (x = strip * 3 + 1; x <= strip * 3 + 2; ++x) village_crops(c, strip, x, z);
	vsettle(c, 0, 0, width - 1, 8, 4, BLOCK_DIRT);
}

static void village_smithy(Ctx *c)
{
	static const s8 panes[4][3] = { { 0, 2, 2 }, { 0, 2, 4 }, { 2, 2, 6 }, { 4, 2, 6 } };
	int x, rolls, face;
	vair(c, 0, 1, 0, 9, 4, 6);
	vfill(c, 0, 0, 0, 9, 0, 6, BLOCK_COBBLESTONE);
	vfill(c, 0, 4, 0, 9, 4, 6, BLOCK_COBBLESTONE);
	vfill(c, 0, 5, 0, 9, 5, 6, BLOCK_STONE_SLAB);
	vair(c, 1, 5, 1, 8, 5, 5);
	vfill(c, 1, 1, 0, 2, 3, 0, BLOCK_OAK_PLANKS);
	vfill(c, 0, 1, 0, 0, 4, 0, BLOCK_LOG);
	vfill(c, 3, 1, 0, 3, 4, 0, BLOCK_LOG);
	vfill(c, 0, 1, 6, 0, 4, 6, BLOCK_LOG);
	vput(c, 3, 3, 1, BLOCK_OAK_PLANKS);
	vfill(c, 3, 1, 2, 3, 3, 2, BLOCK_OAK_PLANKS);
	vfill(c, 4, 1, 3, 5, 3, 3, BLOCK_OAK_PLANKS);
	vfill(c, 0, 1, 1, 0, 3, 5, BLOCK_OAK_PLANKS);
	vfill(c, 1, 1, 6, 5, 3, 6, BLOCK_OAK_PLANKS);
	vfill(c, 5, 1, 0, 5, 3, 0, BLOCK_OAK_FENCE);
	vfill(c, 9, 1, 0, 9, 3, 0, BLOCK_OAK_FENCE);
	vfill(c, 6, 1, 4, 9, 4, 6, BLOCK_COBBLESTONE);
	vput(c, 7, 1, 5, BLOCK_LAVA_SOURCE);
	vput(c, 8, 1, 5, BLOCK_LAVA_SOURCE);
	vput(c, 9, 2, 5, BLOCK_IRON_BARS);
	vput(c, 9, 2, 4, BLOCK_IRON_BARS);
	vair(c, 7, 2, 4, 8, 2, 5);
	vput(c, 6, 1, 3, BLOCK_COBBLESTONE);
	face = face_of(c->p, 0, -1);
	put_data(c, 6, 2, 3, BLOCK_FURNACE, face);
	put_data(c, 6, 3, 3, BLOCK_FURNACE, face);
	vput(c, 8, 1, 1, BLOCK_DOUBLE_STONE_SLAB);
	VPUTS(c, BLOCK_GLASS_PANE, panes);
	vput(c, 2, 1, 4, BLOCK_OAK_FENCE);
	vput(c, 2, 2, 4, BLOCK_WOOD_PLATE);
	vput(c, 1, 1, 5, BLOCK_OAK_PLANKS);
	vstairs(c, BLOCK_OAK_STAIRS, 0, 1, 2, 1, 5);
	vstairs(c, BLOCK_OAK_STAIRS, -1, 0, 1, 1, 4);
	rolls = 3 + rand_int(&c->rng, 6);
	chest_at(c, wx(c->p, 5, 5), wy(c->p, 1), wz(c->p, 5, 5), smith_loot, LOOT_COUNT(smith_loot), rolls);
	for (x = 6; x <= 8; ++x) vstep(c, x);
	vsettle(c, 0, 0, 9, 6, 6, BLOCK_COBBLESTONE);
	village_folk(c, 7, 1, 1, 1, 3, 3);
}

static void village_house(const Ctx *c)
{
	static const s8 walls[13][7] = {
		{ 0, 0, 0, 0, 3, 5, 0 }, { 8, 0, 0, 8, 3, 10, 0 }, { 1, 0, 0, 7, 2, 0, 0 }, { 1, 0, 5, 2, 1, 5, 0 }, { 2, 0, 6, 2, 3, 10, 0 }, { 3, 0, 10, 7, 3, 10, 0 },
		{ 1, 2, 0, 7, 3, 0, 1 }, { 1, 2, 5, 2, 3, 5, 1 }, { 0, 4, 1, 8, 4, 1, 1 }, { 0, 4, 4, 3, 4, 4, 1 }, { 0, 5, 2, 8, 5, 3, 1 },
		{ 0, 4, 2, 0, 4, 3, 1 }, { 8, 4, 2, 8, 4, 4, 1 },
	};
	static const s8 logs[12][3] = { { 0, 2, 1 }, { 0, 2, 4 }, { 4, 2, 0 }, { 6, 2, 0 }, { 8, 2, 1 }, { 8, 2, 4 }, { 8, 2, 6 }, { 8, 2, 9 }, { 2, 2, 6 }, { 2, 2, 9 }, { 4, 4, 10 }, { 6, 4, 10 } };
	static const s8 panes[10][3] = { { 0, 2, 2 }, { 0, 2, 3 }, { 5, 2, 0 }, { 8, 2, 2 }, { 8, 2, 3 }, { 8, 2, 7 }, { 8, 2, 8 }, { 2, 2, 7 }, { 2, 2, 8 }, { 5, 4, 10 } };
	int i, x, z;
	vair(c, 1, 1, 1, 7, 4, 4);
	vair(c, 2, 1, 6, 8, 4, 10);
	vfill(c, 2, 0, 5, 8, 0, 10, BLOCK_OAK_PLANKS);
	vfill(c, 1, 0, 1, 7, 0, 4, BLOCK_OAK_PLANKS);
	for (i = 0; i < 13; ++i) vfill(c, walls[i][0], walls[i][1], walls[i][2], walls[i][3], walls[i][4], walls[i][5], walls[i][6] ? BLOCK_OAK_PLANKS : BLOCK_COBBLESTONE);
	for (i = -1; i <= 2; ++i)
		for (x = 0; x <= 8; ++x) {
			vstairs(c, BLOCK_OAK_STAIRS, 0, 1, x, 4 + i, i);
			if ((i > -1 || x <= 1) && (i > 0 || x <= 3) && (i > 1 || x <= 4 || x >= 6)) vstairs(c, BLOCK_OAK_STAIRS, 0, -1, x, 4 + i, 5 - i);
		}
	vfill(c, 3, 4, 5, 3, 4, 10, BLOCK_OAK_PLANKS);
	vfill(c, 7, 4, 2, 7, 4, 10, BLOCK_OAK_PLANKS);
	vfill(c, 4, 5, 4, 4, 5, 10, BLOCK_OAK_PLANKS);
	vfill(c, 6, 5, 4, 6, 5, 10, BLOCK_OAK_PLANKS);
	vfill(c, 5, 6, 3, 5, 6, 10, BLOCK_OAK_PLANKS);
	for (x = 4; x >= 1; --x) {
		vput(c, x, 2 + x, 7 - x, BLOCK_OAK_PLANKS);
		for (z = 8 - x; z <= 10; ++z) vstairs(c, BLOCK_OAK_STAIRS, 1, 0, x, 2 + x, z);
	}
	vput(c, 6, 6, 3, BLOCK_OAK_PLANKS);
	vput(c, 7, 5, 4, BLOCK_OAK_PLANKS);
	vstairs(c, BLOCK_OAK_STAIRS, -1, 0, 6, 6, 4);
	for (x = 6; x <= 8; ++x)
		for (z = 5; z <= 10; ++z) vstairs(c, BLOCK_OAK_STAIRS, -1, 0, x, 12 - x, z);
	VPUTS(c, BLOCK_LOG, logs);
	VPUTS(c, BLOCK_GLASS_PANE, panes);
	vput(c, 8, 2, 5, BLOCK_OAK_PLANKS);
	vput(c, 5, 5, 10, BLOCK_OAK_PLANKS);
	vair(c, 2, 1, 0, 2, 2, 0);
	vtorch(c, 2, 3, 1, 0, -1);
	vdoor(c, 2, 1, 0);
	vair(c, 1, 0, -1, 3, 2, -1);
	vstep(c, 2);
	vsettle(c, 0, 0, 8, 4, 7, BLOCK_COBBLESTONE);
	vsettle(c, 2, 5, 8, 10, 7, BLOCK_COBBLESTONE);
	village_folk(c, 4, 1, 2, 2, 0, 0);
}

static void village_place(Ctx *c)
{
	switch (c->p->type) {
	case VG_ROAD: village_path(c); break;
	case VG_WELL: village_well(c); break;
	case VG_LAMP: village_lamp(c); break;
	case VG_CHURCH: village_church(c); break;
	case VG_LIBRARY: village_library(c); break;
	case VG_HUT_GARDEN: village_garden_hut(c); break;
	case VG_WOOD_HUT: village_wood_hut(c); break;
	case VG_HALL: village_hall(c); break;
	case VG_FIELD_BIG: village_farm(c, 4); break;
	case VG_FIELD: village_farm(c, 2); break;
	case VG_SMITH: village_smithy(c); break;
	case VG_HOUSE: village_house(c); break;
	}
}

static int village_region(int c) { return (c < 0 ? c - VILLAGE_SPACING + 1 : c) / VILLAGE_SPACING; }

/* The n-th village origin that may reach the chunk. Returns 1 with its chunk, 0 when there is no village there, -1 past the last. */
static int village_origin(const WorldChunk *chunk, int n, int *cx, int *cz)
{
	int rx0 = village_region(chunk->chunk_x - VG_REACH), rx1 = village_region(chunk->chunk_x + VG_REACH);
	int rz0 = village_region(chunk->chunk_z - VG_REACH), rz1 = village_region(chunk->chunk_z + VG_REACH);
	int across = rz1 - rz0 + 1;
	if (n >= (rx1 - rx0 + 1) * across) return -1;
	region_chunk((rx0 + n / across) * VILLAGE_SPACING, (rz0 + n % across) * VILLAGE_SPACING, VILLAGE_SPACING, VILLAGE_SEPARATION, 10387312, cx, cz);
	if (abs(chunk->chunk_x - *cx) > VG_REACH || abs(chunk->chunk_z - *cz) > VG_REACH) return 0;
	return village_biome(spot_biome(*cx * CHUNK_SIZE + 8, *cz * CHUNK_SIZE + 8, 1)) != 0;
}

/* Steps and torches reach one cell past a building's box. */
static int village_reaches(const Piece *p, const Box *clip) { return p->box.x1 + 1 >= clip->x0 && p->box.x0 - 1 <= clip->x1 && p->box.z1 + 1 >= clip->z0 && p->box.z0 - 1 <= clip->z1; }

/* The village of an origin chunk, laid out a part at a time. busy is set while there is more to do. */
static Start *village_start(int cx, int cz, int *busy)
{
	Start *s = start_slot(ST_VILLAGE, cx, cz);
	JavaRandom rng;
	if (s->used) return s;
	*busy = 1;
	if (village_grid_step(cx, cz)) return NULL;
	origin_seed(&rng, cx, cz);
	jrand_next(&rng, 32);
	village_build(s, &rng);
	return NULL;
}

/* Lays out the villages in reach and settles their buildings that touch the chunk, a part at a time. Returns 1 while there is more to do. */
static int villages_prepare(const WorldChunk *chunk)
{
	Box clip = chunk_box(chunk);
	int n, i, cx, cz, found;
	for (n = 0; (found = village_origin(chunk, n, &cx, &cz)) >= 0; ++n) {
		Start *s;
		int busy = 0;
		if (!found) continue;
		s = village_start(cx, cz, &busy);
		if (busy) return 1;
		for (i = 0; i < s->count; ++i) {
			Piece *p = &s->pieces[i];
			if (p->type == VG_ROAD || p->depth == VG_SETTLED || !village_reaches(p, &clip)) continue;
			if (!ground_prefetch(&p->box)) village_settle(p);
			return 1;
		}
	}
	return 0;
}

/* Writes the villages: one piece a call, or all of them when whole is set. */
static int villages(WorldChunk *chunk, int whole)
{
	Box clip = chunk_box(chunk);
	int n, i, cx, cz, found;
	while (villages_prepare(chunk))
		if (!whole) return 1;
	for (n = chunk->structure_origin; (found = village_origin(chunk, n, &cx, &cz)) >= 0; ++n) {
		Start *s;
		Ctx c;
		if (!found) continue;
		s = start_slot(ST_VILLAGE, cx, cz);
		c.chunk = chunk;
		c.clip = clip;
		c.start = s;
		for (i = chunk->structure_piece; i < s->count; ++i) {
			const Piece *p = &s->pieces[i];
			if (!village_reaches(p, &clip)) continue;
			c.p = p;
			jrand_set_seed(&c.rng, cell_seed(p->box.x0, p->type, p->box.z0, 500));
			village_place(&c);
			if (!whole) {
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
