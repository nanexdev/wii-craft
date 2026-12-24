#include "structures.h"
#include "blockdata.h"
#include "blocks.h"
#include "carts.h"
#include "enchant.h"
#include "farming.h"
#include "genlayer.h"
#include "items.h"
#include "javarand.h"
#include "lighting.h"
#include "particles.h"
#include "rails.h"
#include "state.h"
#include "terrain.h"
#include "trade.h"
#include "worldgen.h"
#include "mobs.h"
#include "world.h"
#include "world_edit.h"

typedef struct { s32 x0, y0, z0, x1, y1, z1; } Box;

/* One StructureComponent. dir is vanilla's coordBaseMode: 0 south, 1 west, 2 north, 3 east, -1 for pieces placed by absolute position. */
typedef struct {
	u8 type, depth, flags, extra;
	s8 dir;
	s32 seed; /* of the ragged end of a fortress bridge */
	Box box;
} Piece;

/* One StructureStart: every piece of one mineshaft, village or stronghold. */
typedef struct {
	u8 kind, used, variant;
	s32 cx, cz;
	Piece *pieces;
	u16 count, capacity;
	Box box;
	u32 stamp;
} Start;

/* A piece being written into one chunk. */
typedef struct {
	WorldChunk *chunk;
	const Piece *p;
	Start *start;
	Box clip;
	JavaRandom rng;
} Ctx;

enum { ST_MINESHAFT, ST_VILLAGE, ST_STRONGHOLD, ST_TEMPLE, ST_FORTRESS };

#define STARTS_CACHED 12
static Start starts[STARTS_CACHED];
static u32 start_clock, starts_seed;

typedef struct {
	u16 item;
	u8 min, max, weight;
} LootEntry;

/* Chests written by generation whose contents have not been made yet. */
typedef struct {
	s32 x, z;
	u8 y, used, rolls, count;
	const LootEntry *table;
	u32 seed;
} LootChest;

#define LOOT_CHESTS 128
static LootChest loot_chests[LOOT_CHESTS];
static int loot_next;

/* ---- random and boxes ---- */

static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }

static f32 rand_float(JavaRandom *rng) { return (f32)jrand_next(rng, 24) * (1.0f / 16777216.0f); }
static int rand_int(JavaRandom *rng, int bound) { return jrand_next_int(rng, bound); }
static s64 rand_long(JavaRandom *rng) { s64 hi = jrand_next(rng, 32); return (hi << 32) + jrand_next(rng, 32); }

/* MapGenBase: the stream of one origin chunk. */
static void origin_seed(JavaRandom *rng, int cx, int cz)
{
	static s64 xs, zs;
	static u32 seed;
	static int known;
	/* the two factors depend on the world only, and a mineshaft step asks for 289 origins */
	if (!known || seed != world_seed) {
		jrand_set_seed(rng, (u64)world_seed);
		xs = rand_long(rng);
		zs = rand_long(rng);
		seed = world_seed;
		known = 1;
	}
	jrand_set_seed(rng, ((u64)(s64)cx * (u64)xs) ^ ((u64)(s64)cz * (u64)zs) ^ (u64)world_seed);
}

static u64 cell_seed(int x, int y, int z, u32 salt)
{
	u32 h = (u32)x * 0x8da6b343u ^ (u32)y * 0xcb1ab31fu ^ (u32)z * 0xd8163841u ^ salt * 0x27d4eb2du ^ world_seed * 0x9e3779b9u;
	h ^= h >> 15;
	h *= 0x2c1b3c6du;
	h ^= h >> 13;
	return ((u64)h << 16) ^ salt;
}

static int box_hits(const Box *a, const Box *b) { return a->x1 >= b->x0 && a->x0 <= b->x1 && a->z1 >= b->z0 && a->z0 <= b->z1 && a->y1 >= b->y0 && a->y0 <= b->y1; }
static int box_holds(const Box *b, int x, int y, int z) { return x >= b->x0 && x <= b->x1 && y >= b->y0 && y <= b->y1 && z >= b->z0 && z <= b->z1; }

static Box chunk_box(const WorldChunk *chunk)
{
	Box b = { chunk->chunk_x * CHUNK_SIZE, 1, chunk->chunk_z * CHUNK_SIZE, chunk->chunk_x * CHUNK_SIZE + CHUNK_SIZE - 1, CHUNK_HEIGHT - 1, chunk->chunk_z * CHUNK_SIZE + CHUNK_SIZE - 1 };
	return b;
}

/* StructureBoundingBox.getComponentToAddBoundingBox: offset and size turned to face dir. */
static Box box_facing(int x, int y, int z, int ox, int oy, int oz, int w, int h, int d, int dir)
{
	Box b;
	b.y0 = y + oy;
	b.y1 = y + h - 1 + oy;
	switch (dir) {
	case 2: b.x0 = x + ox; b.x1 = x + w - 1 + ox; b.z0 = z - d + 1 + oz; b.z1 = z + oz; break;
	case 1: b.x0 = x - d + 1 + oz; b.x1 = x + oz; b.z0 = z + ox; b.z1 = z + w - 1 + ox; break;
	case 3: b.x0 = x + oz; b.x1 = x + d - 1 + oz; b.z0 = z + ox; b.z1 = z + w - 1 + ox; break;
	default: b.x0 = x + ox; b.x1 = x + w - 1 + ox; b.z0 = z + oz; b.z1 = z + d - 1 + oz; break;
	}
	return b;
}

/* ---- world cells ---- */

/* Reads and writes of the chunk being made; everything outside it is air and takes no writes. */
static int cell_get(const Ctx *c, int x, int y, int z)
{
	if (!box_holds(&c->clip, x, y, z)) return BLOCK_AIR;
	return chunk_block(c->chunk, x - c->clip.x0, y, z - c->clip.z0);
}

static void cell_put(const Ctx *c, int x, int y, int z, int block)
{
	if (box_holds(&c->clip, x, y, z)) chunk_set_block(c->chunk, x - c->clip.x0, y, z - c->clip.z0, (BlockId)block);
}

/* Block data goes with a generated block only while the player has not changed the cell, and never over data the cell already has: a crop that grew or an eye in a frame stays. */
static void cell_data(const Ctx *c, int x, int y, int z, int value)
{
	if (box_holds(&c->clip, x, y, z) && !block_edited(x, y, z) && !bdata_get(x, y, z)) bdata_set(x, y, z, (u8)value);
}

/* 1 the first time this world makes the cell: the edit it records answers for every time after. */
static int cell_claim(const Ctx *c, int x, int y, int z)
{
	if (!box_holds(&c->clip, x, y, z) || block_edited(x, y, z)) return 0;
	return record_block_edit(x, y, z, (BlockId)cell_get(c, x, y, z));
}

/* ---- piece-local coordinates ---- */

static int wx(const Piece *p, int x, int z)
{
	switch (p->dir) {
	case 0: case 2: return p->box.x0 + x;
	case 1: return p->box.x1 - z;
	case 3: return p->box.x0 + z;
	default: return x;
	}
}

static int wy(const Piece *p, int y) { return p->dir == -1 ? y : y + p->box.y0; }

static int wz(const Piece *p, int x, int z)
{
	switch (p->dir) {
	case 0: return p->box.z0 + z;
	case 2: return p->box.z1 - z;
	case 1: case 3: return p->box.z0 + x;
	default: return z;
	}
}

static int get(const Ctx *c, int x, int y, int z) { return cell_get(c, wx(c->p, x, z), wy(c->p, y), wz(c->p, x, z)); }
static void put(const Ctx *c, int x, int y, int z, int block) { cell_put(c, wx(c->p, x, z), wy(c->p, y), wz(c->p, x, z), block); }
static int inside(const Ctx *c, int x, int y, int z) { return box_holds(&c->clip, wx(c->p, x, z), wy(c->p, y), wz(c->p, x, z)); }

/* StructureComponent.fillWithBlocks: outer on the faces of the box, inner within it; keep_air leaves air as it is. */
static void fill(const Ctx *c, int x0, int y0, int z0, int x1, int y1, int z1, int outer, int inner, int keep_air)
{
	int x, y, z;
	for (y = y0; y <= y1; ++y)
		for (x = x0; x <= x1; ++x)
			for (z = z0; z <= z1; ++z) {
				if (keep_air && get(c, x, y, z) == BLOCK_AIR) continue;
				put(c, x, y, z, y != y0 && y != y1 && x != x0 && x != x1 && z != z0 && z != z1 ? inner : outer);
			}
}

static void clear(const Ctx *c, int x0, int y0, int z0, int x1, int y1, int z1) { fill(c, x0, y0, z0, x1, y1, z1, BLOCK_AIR, BLOCK_AIR, 0); }

/* randomlyFillWithBlocks: each cell with chance p. */
static void fill_chance(Ctx *c, f32 p, int x0, int y0, int z0, int x1, int y1, int z1, int block)
{
	int x, y, z;
	for (y = y0; y <= y1; ++y)
		for (x = x0; x <= x1; ++x)
			for (z = z0; z <= z1; ++z)
				if (rand_float(&c->rng) <= p) put(c, x, y, z, block);
}

/* randomlyPlaceBlock */
static void put_chance(Ctx *c, f32 p, int x, int y, int z, int block)
{
	if (rand_float(&c->rng) < p) put(c, x, y, z, block);
}

/* func_151547_a: the upper half of an ellipsoid. */
static void fill_dome(const Ctx *c, int x0, int y0, int z0, int x1, int y1, int z1, int block)
{
	int w = x1 - x0 + 1, h = y1 - y0 + 1, d = z1 - z0 + 1, mx = x0 + w / 2, mz = z0 + d / 2, x, y, z;
	for (y = y0; y <= y1; ++y) {
		f32 fy = (f32)(y - y0) / (f32)h;
		for (x = x0; x <= x1; ++x) {
			f32 fx = (f32)(x - mx) / ((f32)w * 0.5f);
			for (z = z0; z <= z1; ++z) {
				f32 fz = (f32)(z - mz) / ((f32)d * 0.5f);
				if (fx * fx + fy * fy + fz * fz <= 1.05f) put(c, x, y, z, block);
			}
		}
	}
}

/* isLiquidInStructureBoundingBox: any liquid on the shell one wider than the piece, inside this chunk. */
/* Liquid that keeps a piece from being built. The lava that fills this world's deep caves does not count: the game has none as high as the port's structures reach down to. */
static int wet_cell(const Ctx *c, int x, int y, int z)
{
	int block = cell_get(c, x, y, z);
	return is_fluid(block) && !(y <= CARVE_LAVA_Y && fluid_kind(block) == fluid_kind(BLOCK_LAVA_SOURCE));
}

static int piece_wet(const Ctx *c)
{
	const Box *b = &c->p->box;
	int x0 = imax(b->x0 - 1, c->clip.x0), y0 = imax(b->y0 - 1, c->clip.y0), z0 = imax(b->z0 - 1, c->clip.z0);
	int x1 = imin(b->x1 + 1, c->clip.x1), y1 = imin(b->y1 + 1, c->clip.y1), z1 = imin(b->z1 + 1, c->clip.z1);
	int x, y, z;
	for (x = x0; x <= x1; ++x)
		for (z = z0; z <= z1; ++z)
			if (wet_cell(c, x, y0, z) || wet_cell(c, x, y1, z)) return 1;
	for (x = x0; x <= x1; ++x)
		for (y = y0; y <= y1; ++y)
			if (wet_cell(c, x, y, z0) || wet_cell(c, x, y, z1)) return 1;
	for (z = z0; z <= z1; ++z)
		for (y = y0; y <= y1; ++y)
			if (wet_cell(c, x0, y, z) || wet_cell(c, x1, y, z)) return 1;
	return 0;
}

/* ---- directions ---- */

/* The face number (2 south, 3 north, 4 west, 5 east) a step of the piece's own x and z points to in the world. */
static int face_of(const Piece *p, int lx, int lz)
{
	int dx = wx(p, lx, lz) - wx(p, 0, 0), dz = wz(p, lx, lz) - wz(p, 0, 0);
	return dx > 0 ? 5 : dx < 0 ? 4 : dz > 0 ? 2 : 3;
}

/* The same as a side number: 0 west, 1 east, 2 north, 3 south, the order of stair, torch, hook and diode variants. */
static int side_of(const Piece *p, int lx, int lz)
{
	static const u8 sides[6] = { 0, 0, 3, 2, 0, 1 };
	return sides[face_of(p, lx, lz)];
}

/* A stair climbing toward the piece's (lx, lz). */
static void put_stairs(const Ctx *c, int base, int lx, int lz, int x, int y, int z) { put(c, x, y, z, base + side_of(c->p, lx, lz) * 2); }

static void put_data(const Ctx *c, int x, int y, int z, int block, int data)
{
	put(c, x, y, z, block);
	cell_data(c, wx(c->p, x, z), wy(c->p, y), wz(c->p, x, z), data);
}

/* StructureComponent.func_151554_b: down through air and liquid until there is ground. */
static void fill_down(const Ctx *c, int x, int y, int z, int block)
{
	int px = wx(c->p, x, z), py = wy(c->p, y), pz = wz(c->p, x, z);
	if (!box_holds(&c->clip, px, py, pz)) return;
	while (py > 1) {
		int at = cell_get(c, px, py, pz);
		if (at != BLOCK_AIR && !is_fluid(at)) return;
		cell_put(c, px, py, pz, block);
		--py;
	}
}

/* ---- chests, spawners ---- */

/* WeightedRandomChestContent.generateChestContents */
static void loot_roll(JavaRandom *rng, const LootEntry *table, int count, int rolls, ItemStack *slots, int size)
{
	int i, k, total = 0;
	/* ItemEnchantedBook's entry is made once for a chest: every book in it is the same */
	ItemStack book = { 0 };
	book.item = ITEM_ENCHANTED_BOOK;
	book.count = 1;
	ench_random_book(&book);
	for (k = 0; k < count; ++k) total += table[k].weight;
	for (i = 0; i < rolls; ++i) {
		int r = rand_int(rng, total), n;
		ItemStack stack = { 0 };
		for (k = 0; r >= table[k].weight; ++k) r -= table[k].weight;
		n = table[k].min + rand_int(rng, table[k].max - table[k].min + 1);
		stack.item = table[k].item;
		stack.count = 1;
		if (stack.item == ITEM_ENCHANTED_BOOK) stack = book;
		if (item_stack_max(stack.item) >= n) {
			stack.count = (u8)n;
			slots[rand_int(rng, size)] = stack;
		} else {
			while (n-- > 0) slots[rand_int(rng, size)] = stack;
		}
	}
}

static LootChest *loot_find(int x, int y, int z)
{
	int i;
	for (i = 0; i < LOOT_CHESTS; ++i)
		if (loot_chests[i].used && loot_chests[i].x == x && loot_chests[i].z == z && loot_chests[i].y == y) return &loot_chests[i];
	return NULL;
}

/* Contents still to be rolled for the container at a cell. */
static void loot_at(const Ctx *c, int x, int y, int z, const LootEntry *table, int count, int rolls)
{
	LootChest *chest;
	if (!box_holds(&c->clip, x, y, z) || block_edited(x, y, z) || loot_find(x, y, z)) return;
	/* a chest already emptied gives up its place before one still waiting to be opened */
	{
		int i;
		for (i = 0; i < LOOT_CHESTS && loot_chests[loot_next].used; ++i) loot_next = (loot_next + 1) % LOOT_CHESTS;
	}
	chest = &loot_chests[loot_next];
	loot_next = (loot_next + 1) % LOOT_CHESTS;
	chest->x = x;
	chest->y = (u8)y;
	chest->z = z;
	chest->used = 1;
	chest->table = table;
	chest->count = (u8)count;
	chest->rolls = (u8)rolls;
	chest->seed = (u32)cell_seed(x, y, z, 771);
}

/* A chest block with contents still to be rolled, facing away from the wall beside it. */
static void chest_at(const Ctx *c, int x, int y, int z, const LootEntry *table, int count, int rolls)
{
	int face = 3;
	if (!box_holds(&c->clip, x, y, z)) return;
	cell_put(c, x, y, z, BLOCK_CHEST);
	if (is_opaque(cell_get(c, x, y, z - 1))) face = 2;
	else if (is_opaque(cell_get(c, x, y, z + 1))) face = 3;
	else if (is_opaque(cell_get(c, x - 1, y, z))) face = 5;
	else if (is_opaque(cell_get(c, x + 1, y, z))) face = 4;
	cell_data(c, x, y, z, face);
	loot_at(c, x, y, z, table, count, rolls);
}

int structure_loot_waiting(int x, int y, int z) { return loot_find(x, y, z) != NULL; }

void structure_loot_open(TileEntity *tile)
{
	LootChest *chest = loot_find(tile->x, tile->y, tile->z);
	JavaRandom rng;
	if (!chest) return;
	jrand_set_seed(&rng, ((u64)chest->seed << 16) ^ (u64)world_seed);
	loot_roll(&rng, chest->table, chest->count, chest->rolls, tile->slots, tile_slot_count(tile->type));
	chest->used = 0;
	if (!block_edited(tile->x, tile->y, tile->z)) record_block_edit(tile->x, tile->y, tile->z, block_at(tile->x, tile->y, tile->z));
}

/* ---- entities ---- */

/* Mobs a structure brings, waiting for their chunk to be ready to stand in. */
typedef struct {
	s32 x, z;
	u8 y, kind, used, variant;
} Arrival;

#define ARRIVALS 128 /* they wait until their chunk is in play */
static Arrival arrivals[ARRIVALS];

/* A mob that comes with a structure, once for the world. */
static void mob_at(const Ctx *c, int x, int y, int z, int kind)
{
	int i;
	if (!box_holds(&c->clip, x, y, z) || block_edited(x, y, z)) return;
	for (i = 0; i < ARRIVALS; ++i)
		if (arrivals[i].used && arrivals[i].x == x && arrivals[i].y == y && arrivals[i].z == z) return;
	for (i = 0; i < ARRIVALS; ++i)
		if (!arrivals[i].used) break;
	if (i == ARRIVALS) return;
	arrivals[i].x = x;
	arrivals[i].y = (u8)y;
	arrivals[i].z = z;
	arrivals[i].kind = (u8)kind;
	arrivals[i].variant = 0xff;
	arrivals[i].used = 1;
}

/* A villager of a set profession that comes with a house. */
static void villager_at(const Ctx *c, int x, int y, int z, int profession)
{
	int i;
	if (!box_holds(&c->clip, x, y, z)) return;
	mob_at(c, x, y, z, MOB_VILLAGER);
	for (i = 0; i < ARRIVALS; ++i)
		if (arrivals[i].used && arrivals[i].x == x && arrivals[i].y == y && arrivals[i].z == z) arrivals[i].variant = (u8)profession;
}

void structures_update(void)
{
	int i;
	for (i = 0; i < ARRIVALS; ++i) {
		Arrival *a = &arrivals[i];
		if (!a->used || !find_chunk(chunk_coordinate(a->x), chunk_coordinate(a->z))) continue;
		if (a->variant != 0xff) {
			/* with no free slot the villager waits its turn */
			if (!mobs_spawn_villager(a->x + 0.5f, (f32)a->y, a->z + 0.5f, a->variant)) continue;
		} else mobs_spawn_egg(a->kind, a->x + 0.5f, (f32)a->y, a->z + 0.5f);
		a->used = 0;
		/* the edit recorded here keeps it from being made again; one lost with the game before this comes back with its chunk */
		record_block_edit(a->x, a->y, a->z, (BlockId)block_at(a->x, a->y, a->z));
	}
}

static void spawner_at(const Ctx *c, int x, int y, int z, int mob)
{
	if (!box_holds(&c->clip, x, y, z)) return;
	cell_put(c, x, y, z, BLOCK_MOB_SPAWNER);
	if (!block_edited(x, y, z) && !bdata_get(x, y, z)) bdata_set(x, y, z, (u8)(mob + 1));
	spawner_register(x, y, z);
}

/* ---- starts ---- */

static int add_piece(Start *s, const Piece *p)
{
	if (s->count == s->capacity) {
		int capacity = s->capacity ? s->capacity * 2 : 32;
		Piece *grown = realloc(s->pieces, (size_t)capacity * sizeof *grown);
		if (!grown) return -1;
		s->pieces = grown;
		s->capacity = (u16)capacity;
	}
	s->pieces[s->count] = *p;
	return s->count++;
}

/* StructureComponent.findIntersecting */
static int intersects(const Start *s, const Box *box)
{
	int i;
	for (i = 0; i < s->count; ++i)
		if (box_hits(&s->pieces[i].box, box)) return 1;
	return 0;
}

/* StructureStart.updateBoundingBox */
static void start_bounds(Start *s)
{
	int i;
	s->box = s->pieces[0].box;
	for (i = 1; i < s->count; ++i) {
		const Box *b = &s->pieces[i].box;
		s->box.x0 = imin(s->box.x0, b->x0); s->box.y0 = imin(s->box.y0, b->y0); s->box.z0 = imin(s->box.z0, b->z0);
		s->box.x1 = imax(s->box.x1, b->x1); s->box.y1 = imax(s->box.y1, b->y1); s->box.z1 = imax(s->box.z1, b->z1);
	}
}

static void start_shift(Start *s, int dy)
{
	int i;
	for (i = 0; i < s->count; ++i) {
		s->pieces[i].box.y0 += dy;
		s->pieces[i].box.y1 += dy;
	}
	s->box.y0 += dy;
	s->box.y1 += dy;
}

/* The cached start at an origin chunk, or the slot to build it in (used is 0), taking the one longest unused. */
static Start *start_slot(int kind, int cx, int cz)
{
	int i, oldest = 0;
	if (starts_seed != world_seed) {
		for (i = 0; i < STARTS_CACHED; ++i) starts[i].used = 0;
		starts_seed = world_seed;
	}
	for (i = 0; i < STARTS_CACHED; ++i) {
		if (starts[i].used && starts[i].kind == kind && starts[i].cx == cx && starts[i].cz == cz) {
			starts[i].stamp = ++start_clock;
			return &starts[i];
		}
		if (!starts[i].used) oldest = i;
		else if (starts[oldest].used && starts[i].stamp < starts[oldest].stamp) oldest = i;
	}
	starts[oldest].used = 0;
	starts[oldest].count = 0;
	starts[oldest].kind = (u8)kind;
	starts[oldest].cx = cx;
	starts[oldest].cz = cz;
	starts[oldest].stamp = ++start_clock;
	return &starts[oldest];
}

/* The cached start at an origin chunk, or NULL: unlike start_slot, this gives up no slot. */
static Start *start_cached(int kind, int cx, int cz)
{
	int i;
	if (starts_seed != world_seed) return NULL;
	for (i = 0; i < STARTS_CACHED; ++i)
		if (starts[i].used && starts[i].kind == kind && starts[i].cx == cx && starts[i].cz == cz) {
			starts[i].stamp = ++start_clock;
			return &starts[i];
		}
	return NULL;
}

/* The biome at a column, of the block layer or (cells) the four-block one. Running the biome layers is costly and the same few spots are asked for every chunk. */
static int spot_biome(int x, int z, int cells)
{
	static struct { int x, z; u32 seed; u8 cells, biome, used; } spots[256];
	u32 i = ((u32)x * 73856093u ^ (u32)z * 19349663u ^ (u32)cells) >> 4 & 255;
	if (!spots[i].used || spots[i].x != x || spots[i].z != z || spots[i].cells != cells || spots[i].seed != world_seed) {
		if (cells) biome_cells(x >> 2, z >> 2, 1, 1, &spots[i].biome);
		else biome_blocks(x, z, 1, 1, &spots[i].biome);
		spots[i].x = x;
		spots[i].z = z;
		spots[i].cells = (u8)cells;
		spots[i].seed = world_seed;
		spots[i].used = 1;
	}
	return spots[i].biome;
}

/* A square of four-block biome cells, filled in one run of the layers. */
#define BIOME_GRID_MAX 81
static u8 biome_grid[BIOME_GRID_MAX * BIOME_GRID_MAX];
/* The village whose cells the grid holds, by the grid's first cell, and how many of its tiles are in. 0 when something else is in it. */
static struct { u32 seed; int x, z, tiles; } grid_fill;

/* What stands on the ground about one chunk: see structure_footprint_step. */
#define FOOTPRINT_MAX 96
static struct {
	u32 seed;
	int cx, cz, known, count;
	struct { s32 x0, z0, x1, z1; u8 road, village; } at[FOOTPRINT_MAX];
} footprint;

void structures_reset(void)
{
	int i;
	for (i = 0; i < STARTS_CACHED; ++i) starts[i].used = 0;
	memset(loot_chests, 0, sizeof loot_chests);
	memset(arrivals, 0, sizeof arrivals);
	loot_next = 0;
	grid_fill.tiles = 0;
	footprint.known = 0;
}

#include "structure_mineshaft.inc"
#include "structure_small.inc"
#include "structure_temple.inc"
#include "structure_stronghold.inc"
#include "structure_village.inc"
#include "structure_fortress.inc"

/* ---- what stands on the ground ---- */


static void footprint_add(const WorldChunk *chunk, const Box *b, int road, int village)
{
	int x = chunk->chunk_x * CHUNK_SIZE, z = chunk->chunk_z * CHUNK_SIZE, reach = CHUNK_SIZE + 8;
	if (b->x1 < x - reach || b->x0 > x + CHUNK_SIZE + reach || b->z1 < z - reach || b->z0 > z + CHUNK_SIZE + reach || footprint.count == FOOTPRINT_MAX) return;
	footprint.at[footprint.count].x0 = b->x0;
	footprint.at[footprint.count].z0 = b->z0;
	footprint.at[footprint.count].x1 = b->x1;
	footprint.at[footprint.count].z1 = b->z1;
	footprint.at[footprint.count].road = (u8)road;
	footprint.at[footprint.count++].village = (u8)village;
}

int structure_footprint_step(const WorldChunk *chunk)
{
	int n, i, cx, cz, found;
	if (footprint.known && footprint.seed == world_seed && footprint.cx == chunk->chunk_x && footprint.cz == chunk->chunk_z) return 0;
	footprint.known = 0;
	footprint.count = 0;
	for (n = 0; (found = village_origin(chunk, n, &cx, &cz)) >= 0; ++n) {
		int busy = 0;
		const Start *s;
		if (!found) continue;
		s = village_start(cx, cz, &busy);
		if (busy) return 1;
		for (i = 0; i < s->count; ++i) footprint_add(chunk, &s->pieces[i].box, s->pieces[i].type == VG_ROAD, 1);
	}
	for (cx = chunk->chunk_x - 4; cx <= chunk->chunk_x + 2; ++cx)
		for (cz = chunk->chunk_z - 4; cz <= chunk->chunk_z + 2; ++cz) {
			Piece p = { 0 };
			if (temple_plan(cx, cz, &p) >= 0) footprint_add(chunk, &p.box, 0, 0);
		}
	footprint.seed = world_seed;
	footprint.cx = chunk->chunk_x;
	footprint.cz = chunk->chunk_z;
	footprint.known = 1;
	return 0;
}

int structure_footprint_hits(int x, int z, int margin)
{
	int i;
	for (i = 0; i < footprint.count; ++i) {
		int m = footprint.at[i].road ? 0 : margin;
		if (x >= footprint.at[i].x0 - m && x <= footprint.at[i].x1 + m && z >= footprint.at[i].z0 - m && z <= footprint.at[i].z1 + m) return 1;
	}
	return 0;
}

int structure_village_hits(int x, int z, int size)
{
	int i;
	for (i = 0; i < footprint.count; ++i)
		if (footprint.at[i].village && x + size > footprint.at[i].x0 && x <= footprint.at[i].x1 && z + size > footprint.at[i].z0 && z <= footprint.at[i].z1) return 1;
	return 0;
}

void structure_tidy_plants(WorldChunk *chunk)
{
	Box clip = chunk_box(chunk);
	int i, x, y, z;
	while (structure_footprint_step(chunk)) {} /* laid out long before, so this only gathers the boxes */
	for (i = 0; i < footprint.count; ++i)
		for (x = imax(footprint.at[i].x0 - 1, clip.x0); x <= imin(footprint.at[i].x1 + 1, clip.x1); ++x)
			for (z = imax(footprint.at[i].z0 - 1, clip.z0); z <= imin(footprint.at[i].z1 + 1, clip.z1); ++z) {
				int lx = x - clip.x0, lz = z - clip.z0, top = chunk->tops[lx][lz];
				/* upwards, so that what stood on a plant goes with it */
				for (y = imax(top - 2, 1); y <= imin(top + 6, CHUNK_HEIGHT - 1); ++y) {
					int block = chunk_block(chunk, lx, y, lz), below;
					if (block == BLOCK_AIR || !(block_def(block)->flags & BF_PLANT || block == BLOCK_CACTUS || block == BLOCK_SNOW_LAYER)) continue;
					below = chunk_block(chunk, lx, y - 1, lz);
					if (block == BLOCK_SNOW_LAYER ? !is_solid(below) : !plant_ground_holds(block, below)) chunk_set_block(chunk, lx, y, lz, BLOCK_AIR);
				}
			}
}

/*
 * Structure steps are cut into calls: each lays out one structure, does one part of the noise or biomes it needs, or writes one piece.
 * Laying a village out and setting its houses on the ground in one go took a good part of a second. Such a function returns 1 while it
 * has more to do, and goes on from structure_origin (which start) and structure_piece (which of its pieces). The pieces are written in
 * the same order as in one go, each from its own random stream, so the blocks are the same.
 */

/* MapGenStructure.generateStructuresInChunk for one kind: every start within 8 chunks that reaches this one. */
static int mineshafts(WorldChunk *chunk)
{
	Box clip = chunk_box(chunk);
	int n, i;
	for (n = chunk->structure_origin; n < 17 * 17; ++n) {
		int cx = chunk->chunk_x - 8 + n / 17, cz = chunk->chunk_z - 8 + n % 17;
		JavaRandom rng;
		Start *s;
		Ctx c;
		origin_seed(&rng, cx, cz);
		jrand_next(&rng, 32);
		if (jrand_next_double(&rng) >= 0.004 || rand_int(&rng, 80) >= imax(abs(cx), abs(cz))) continue;
		s = start_slot(ST_MINESHAFT, cx, cz);
		if (!s->used) {
			mineshaft_build(s, &rng);
			if (!s->used) continue;
			chunk->structure_origin = (u16)n;
			return 1;
		}
		if (box_hits(&s->box, &clip)) {
			c.chunk = chunk;
			c.clip = clip;
			c.start = s;
			for (i = chunk->structure_piece; i < s->count; ++i) {
				const Piece *p = &s->pieces[i];
				if (!box_hits(&p->box, &clip)) continue;
				c.p = p;
				jrand_set_seed(&c.rng, cell_seed(p->box.x0, p->box.y0, p->box.z0, 100 + p->type));
				mineshaft_place(&c);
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

int structure_step(WorldChunk *chunk, int step)
{
	if (step == 0) return mineshafts(chunk);
	if (step == 1) return strongholds(chunk);
	if (step == 2) return villages(chunk, 0);
	if (step == 3) return temples(chunk, 0);
	if (step == 4) dungeons(chunk);
	else desert_well(chunk);
	return 0;
}

int structure_surface_prepare(WorldChunk *chunk)
{
	return villages_prepare(chunk) || temples_prepare(chunk);
}

void structure_surface_replay(WorldChunk *chunk)
{
	villages(chunk, 1);
	temples(chunk, 1);
	desert_well(chunk);
	structure_tidy_plants(chunk);
}
