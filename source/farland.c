#include "farland.h"
#include "blocks.h"
#include "end.h"
#include "genlayer.h"
#include "lighting.h"
#include "effects.h"
#include "mem2.h"
#include "portal.h"
#include "render.h"
#include "state.h"
#include "terrain.h"
#include "world.h"
#include "worldgen.h"

/*
 * Four kinds of detail: steps one block wide, two, four and eight. The first two take the terrain's own density nodes, which lie four blocks apart, and the
 * others every other one of them in each direction, a quarter of the work. Trees are boxes of leaves on trunks at all of them, fewer to a tree further off.
 */
#define LEVELS 4
#define TILE_CELLS(level) (16 >> (level))
#define CELL_BLOCKS(level) (1 << (level))
#define CELLS_MAX 16
static const u8 level_reach[LEVELS] = { 9, 15, 22, 255 }; /* chunks */
/* A tile's outer walls go this much further down than the ground beside them: next to it may be a coarser tile, whose steps lie elsewhere.
 * The nearest go down all the way: next to them are the last real chunks, whose caves would be open to the sky at that end. */
static const u8 level_skirt[LEVELS] = { CHUNK_HEIGHT - 1, 3, 4, 6 };

/* What a tile is made of, a column each. ground and top are the heights at which a column ends, 0 when it has no such part. */
typedef struct {
	u8 ground;
	u8 bottom, top; /* what hangs above the ground: leaves no tree of the world's own has, or the End's island */
	u16 ground_colour, side_colour, deep_colour, over_colour, over_side; /* RGB565 */
} Cell;

typedef struct {
	u8 x, z, low, high, width;
	u8 pad;
	u16 colour;
} Trunk;
#define TRUNK_MAX 12

/* A column of cells more on each side, to know how far down the outer walls go. */
typedef struct {
	Cell cell[CELLS_MAX + 2][CELLS_MAX + 2];
	Trunk trunk[TRUNK_MAX];
	int trunk_count;
} Field;

/* The plants the nearest tiles show. */
static const BlockId plant_kinds[] = {
	BLOCK_AIR, BLOCK_TALL_GRASS, BLOCK_FERN, BLOCK_DEAD_BUSH, BLOCK_ROSE, BLOCK_DANDELION, BLOCK_BLUE_ORCHID, BLOCK_ALLIUM, BLOCK_HOUSTONIA, BLOCK_RED_TULIP,
	BLOCK_ORANGE_TULIP, BLOCK_WHITE_TULIP, BLOCK_PINK_TULIP, BLOCK_OXEYE_DAISY, BLOCK_SUNFLOWER, BLOCK_LILAC, BLOCK_DOUBLE_TALLGRASS, BLOCK_LARGE_FERN,
	BLOCK_ROSE_BUSH, BLOCK_PEONY, BLOCK_SUGAR_CANE, BLOCK_CACTUS, BLOCK_BROWN_MUSHROOM, BLOCK_RED_MUSHROOM
};
#define PLANT_KINDS ((int)(sizeof plant_kinds / sizeof plant_kinds[0]))
#define PLANT_TALL 32
#ifndef PLANTS_VEIL
#define PLANTS_VEIL 200.0f
#define PLANTS_REACH 2.5f
#endif
_Static_assert(sizeof plant_kinds / sizeof plant_kinds[0] <= PLANT_TALL, "a plant and its height are a byte");

/* What a finished chunk looked like when it was last seen, builds and all. The colours are few: each cell has the number of its own. */
#define LOOKS 40
typedef struct {
	u8 ground[CHUNK_SIZE][CHUNK_SIZE], bottom[CHUNK_SIZE][CHUNK_SIZE], top[CHUNK_SIZE][CHUNK_SIZE];
	u8 ground_look[CHUNK_SIZE][CHUNK_SIZE], over_look[CHUNK_SIZE][CHUNK_SIZE];
	u16 look[LOOKS][3];
	u8 looks, trunk_count;
	u8 foot[16]; /* the ground under each of the world's own trees that stand, or 0 */
	u8 plant[CHUNK_SIZE][CHUNK_SIZE]; /* what grows on the ground: a number of plant_kinds, and from PLANT_TALL on how high */
	Trunk trunk[TRUNK_MAX];
} Kept;

/* A tile is five lists: what faces up, and the walls towards +z, -z, -x and +x. Of the walls only those that can face the player are drawn. */
#define PARTS 5
typedef struct {
	s32 cx, cz;
	u8 built, level;
	u8 fresh; /* kept is from after the player was last near */
	u8 stale; /* the lists are from before that. They stay until there are new ones, so that no place is ever left bare */
	u8 kept_units;
	u8 y_lo, y_hi;
	u8 floor; /* the lowest of its ground, 0 where some of it has none */
	u16 list, list_units, kept; /* places in the arena */
	u16 part[PARTS]; /* how long each of its lists is, in 32 bytes */
} Tile;

/* ---- memory ---- */

/*
 * Everything is one block of MEM2, taken when distant land is first wanted. The tiles and the ground under them are kept in tables that wrap round, so a
 * place always has the same entry and walking on only makes what is new. The lists lie in an arena of their own: hundreds of small ones would leave
 * the pool in pieces, and the meshes of the chunks need it whole.
 */
#define SIDE 64 /* tiles, more than twice the furthest view */
#define NODE_SIDE 256 /* nodes and biome cells, both four blocks apart */
#define PATCH 16 /* biome cells are made in squares of this many */
#define PATCHES (NODE_SIDE / PATCH)
#define UNIT 128u /* bytes */
#define ARENA_UNITS 53248u /* 6.5 MB: the thickest woods take 5.8 at the furthest view */
#define VERTEX_BYTES 5u /* a byte for each of x, y and z in half blocks, and a colour */
#define QUAD_BYTES (4 * VERTEX_BYTES)
#define QUAD_MAX 3200
#define POOL_KEEP (3u * 1024u * 1024u) /* of the pool, left to everything else */
#define NO_HEIGHT 0xFFFFu
/*
 * Tiles are made this many chunks further than the view goes. The first is for what is nearer than the last tile, as the player is not in the middle of a chunk.
 * The second is time: a step over the edge of a chunk asks for a new ring, and without it the fog had to come in each time until that was made.
 */
#define FAR_SPARE_RINGS 2
#define PLACE_REACH (FAR_VIEW_MAX + 3) /* past the last tile whichever chunk next to the player's the picture is taken from */
#define PLACES 2289 /* chunks inside a circle of that */
#define BLOCKS ((2 * PLACE_REACH + 2) / 4) /* squares of sixteen places, along each side of the circle */

typedef struct {
	u16 tag; /* which turn of the table it belongs to */
	u16 height; /* in 256ths of a block, or NO_HEIGHT */
	u16 slope; /* in 64ths, see terrain_far_height */
} Node;

typedef struct {
	Tile tile[SIDE][SIDE];
	Node node[NODE_SIDE][NODE_SIDE];
	u8 biome[NODE_SIDE][NODE_SIDE]; /* 1.7.10 ids */
	s32 patch_x[PATCHES][PATCHES], patch_z[PATCHES][PATCHES];
	u8 patch_made[PATCHES][PATCHES];
	s8 place[PLACES][2]; /* chunks of the circle, nearest first */
	u8 place_block[PLACES]; /* the square each is in */
	u32 used[ARENA_UNITS / 32];
	u8 drawn[QUAD_MAX * QUAD_BYTES], drawn_part[QUAD_MAX]; /* the tile that is being made, a rectangle after the other */
	u8 arena[ARENA_UNITS * UNIT] __attribute__((aligned(32)));
} FarStore;
_Static_assert((FAR_VIEW_MAX + FAR_SPARE_RINGS + 3) * 2 < SIDE && (FAR_VIEW_MAX + FAR_SPARE_RINGS + 1) * 8 + 2 * PATCH < NODE_SIDE && FAR_VIEW_MAX + FAR_SPARE_RINGS <= PLACE_REACH, "distant land would wrap onto itself");
_Static_assert((2 * PLACE_REACH + 2) % 4 == 0 && BLOCKS * BLOCKS <= 256, "a square is a byte");
_Static_assert(ARENA_UNITS < 65536u && ARENA_UNITS % 32u == 0, "places in the arena are 16 bits");

static FarStore *store;
static int store_refused; /* no room; asked again when the setting changes */

u32 debug_far_tiles, debug_far_missing, debug_far_kb, debug_far_hidden;

static u32 arena_at, arena_in_use;
#define GIVEN_UP_MAX 1024
static u16 given_up[GIVEN_UP_MAX][2];
static u32 given_up_count;
static int arena_full; /* until something is given back */
static int arena_shut; /* after far_land_forget, until the GPU is done with all of it */

static int unit_used(u32 at) { return (store->used[at >> 5] >> (at & 31u)) & 1u; }

static void mark_units(u32 at, u32 count, int used)
{
	for (; count; --count, ++at) {
		if (used) store->used[at >> 5] |= 1u << (at & 31u);
		else store->used[at >> 5] &= ~(1u << (at & 31u));
	}
}

/* The first place with room at or after the last one given out, once round. Returns 0 when there is none; place 0 is never used. */
static u32 arena_take(u32 units)
{
	u32 looked = 0, run = 0;
	if (!units || arena_in_use + units > ARENA_UNITS - 1) return 0;
	while (looked < ARENA_UNITS + units) {
		if (arena_at == 0 || arena_at >= ARENA_UNITS) {
			looked += arena_at ? 0 : 1;
			arena_at = 1;
			run = 0;
		}
		if (!run && !(arena_at & 31u) && store->used[arena_at >> 5] == 0xFFFFFFFFu) {
			arena_at += 32;
			looked += 32;
			continue;
		}
		run = unit_used(arena_at) ? 0 : run + 1;
		++arena_at;
		++looked;
		if (run == units) {
			mark_units(arena_at - units, units, 1);
			arena_in_use += units;
			return arena_at - units;
		}
	}
	return 0;
}

static void arena_give(u32 at, u32 units)
{
	mark_units(at, units, 0);
	arena_in_use -= units;
}

static Tile *tile_slot(int cx, int cz) { return &store->tile[cx & (SIDE - 1)][cz & (SIDE - 1)]; }

static int tile_is(const Tile *tile, int cx, int cz) { return tile->cx == cx && tile->cz == cz; }

/*
 * What the drawing asks of a tile before it draws it, together and in MEM1: it goes through all there are every frame. A place where a chunk is shown
 * has REAL for its low and nothing else. Two tiles that are built never share an entry: they all lie within half a turn of the table.
 */
typedef struct {
	u8 high; /* the top of all it draws, 0 when that is nothing */
	u8 low; /* and the bottom */
	u8 floor; /* its ground is closed below this height */
	u8 around; /* and that of the eight round it and its own below this one */
} Brief;
#define REAL 255u
static Brief brief[SIDE][SIDE];

static Brief *brief_slot(int cx, int cz) { return &brief[cx & (SIDE - 1)][cz & (SIDE - 1)]; }

static void brief_tile(int cx, int cz, int real)
{
	const Tile *tile = tile_slot(cx, cz);
	Brief *b = brief_slot(cx, cz);
	int x, z, i, j;
	b->high = b->floor = 0;
	b->low = real ? REAL : 0;
	if (!real && tile->built && tile_is(tile, cx, cz)) {
		b->high = tile->list_units ? tile->y_hi : 0;
		b->low = tile->list_units ? tile->y_lo : 0;
		b->floor = tile->floor;
	}
	for (x = cx - 1; x <= cx + 1; ++x)
		for (z = cz - 1; z <= cz + 1; ++z) {
			u8 low = 255;
			for (i = x - 1; i <= x + 1; ++i)
				for (j = z - 1; j <= z + 1; ++j)
					if (brief_slot(i, j)->floor < low) low = brief_slot(i, j)->floor;
			brief_slot(x, z)->around = low;
		}
}

/* A tile has got another list, or none. */
static void brief_changed(const Tile *tile) { brief_tile(tile->cx, tile->cz, brief_slot(tile->cx, tile->cz)->low == REAL); }

/* The chunks that are drawn themselves, a place for each slot. */
static struct { s32 cx, cz; u8 shown; } real_at[CHUNK_SLOT_COUNT];

static void brief_chunks(void)
{
	int slot, pass;
	/* those that are gone before those that have come, which may stand where another did */
	for (pass = 0; pass < 2; ++pass)
		for (slot = 0; slot < chunk_slot_count; ++slot) {
			const WorldChunk *chunk = chunk_slots[slot];
			const int shown = chunk->valid && chunk->mesh_ready;
			if (real_at[slot].shown && (!shown || real_at[slot].cx != chunk->chunk_x || real_at[slot].cz != chunk->chunk_z)) {
				real_at[slot].shown = 0;
				brief_tile(real_at[slot].cx, real_at[slot].cz, 0);
			}
			if (!pass || !shown || real_at[slot].shown) continue;
			real_at[slot].cx = chunk->chunk_x;
			real_at[slot].cz = chunk->chunk_z;
			real_at[slot].shown = 1;
			brief_tile(chunk->chunk_x, chunk->chunk_z, 1);
		}
}

/* A list the GPU may still be reading. */
static void give_up_list(Tile *tile)
{
	const int was_built = tile->built;
	if (tile->list_units) {
		if (given_up_count == GIVEN_UP_MAX) {
			GX_DrawDone();
			far_land_drain();
		}
		given_up[given_up_count][0] = tile->list;
		given_up[given_up_count++][1] = tile->list_units;
	}
	tile->list_units = 0;
	tile->built = tile->stale = 0;
	if (was_built) brief_changed(tile);
}

static void drop_kept(Tile *tile)
{
	if (tile->kept_units) arena_give(tile->kept, tile->kept_units);
	tile->kept_units = 0;
	tile->fresh = 0;
}

void far_land_drain(void)
{
	if (!store) return;
	if (arena_shut) {
		memset(store->used, 0, sizeof store->used);
		arena_in_use = 0;
		arena_at = 0;
		arena_shut = 0;
	} else {
		u32 i;
		for (i = 0; i < given_up_count; ++i) arena_give(given_up[i][0], given_up[i][1]);
		if (given_up_count) arena_full = 0;
	}
	given_up_count = 0;
}

static int reach_now; /* chunks from the middle one to the last tile, 0 when there is no distant land */
static int middle_x, middle_z;
static int scan_shown, scan_work; /* places before these are shown, and have nothing to do */
static int far_shown, far_work; /* and so have those from NEAR_PLACES up to these, while the first ones are gone through again */
#define NEAR_PLACES 253 /* all that a chunk of the window may be at, and two more all round: inside a circle of VIEW_RADIUS_MAX + 2 */
static u32 scan_serial, scan_age;
static int far_dimension = -1;
static u32 far_seed;

#define NODE_FIRST (-2) /* of the nodes a tile needs, counted from its corner */
#define NODE_LAST 6
#define NODE_ROW (NODE_LAST - NODE_FIRST + 1)

/* How far ground_step has come with a tile. It goes on from there while it is asked for the same one, and then looks through all of it once more. */
static struct { s32 cx, cz; u8 level, i, j, under_way; } ground_at;
/* The nodes of the tile land_top was last asked about. */
static struct { s32 cx, cz; u8 level, ready; f32 height[NODE_ROW][NODE_ROW], slope[NODE_ROW][NODE_ROW]; } ground_of;

void far_land_forget(void)
{
	reach_now = 0;
	scan_shown = scan_work = far_shown = far_work = 0;
	ground_at.under_way = ground_of.ready = 0;
	memset(brief, 0, sizeof brief);
	memset(real_at, 0, sizeof real_at);
	if (!store) return;
	memset(store->tile, 0, sizeof store->tile);
	memset(store->node, 0xFF, sizeof store->node);
	memset(store->patch_made, 0, sizeof store->patch_made);
	arena_shut = 1;
	given_up_count = 0;
}

static int make_store(void)
{
	static u8 last_asked;
	int x, z, d, count = 0;
	if (store) return 1;
	if (store_refused && last_asked == far_view) return 0;
	last_asked = far_view;
	store_refused = 1;
	if (mem2_pool_size() - mem2_pool_used() < sizeof(FarStore) + POOL_KEEP) return 0;
	store = mem2_alloc(sizeof(FarStore));
	if (!store) return 0;
	store_refused = 0;
	memset(store->used, 0, sizeof store->used);
	arena_at = arena_in_use = 0;
	for (d = 0; d <= PLACE_REACH * PLACE_REACH; ++d)
		for (x = -PLACE_REACH; x <= PLACE_REACH; ++x) {
			if (x * x > d) continue;
			for (z = 0; z * z < d - x * x; ++z) {}
			if (z * z != d - x * x) continue;
			if (count < PLACES) { store->place[count][0] = (s8)x; store->place[count++][1] = (s8)z; }
			if (z && count < PLACES) { store->place[count][0] = (s8)x; store->place[count++][1] = (s8)-z; }
		}
	for (d = 0; d < count; ++d) store->place_block[d] = (u8)(((store->place[d][0] + PLACE_REACH + 1) >> 2) * BLOCKS + ((store->place[d][1] + PLACE_REACH + 1) >> 2));
	far_land_forget();
	arena_shut = 0;
	return 1;
}

/* The chunk of a place, when it is drawn itself. */
static const WorldChunk *shown_chunk(int cx, int cz)
{
	const WorldChunk *chunk;
	chunk = find_loaded_chunk(cx, cz);
	return chunk && chunk->mesh_ready ? chunk : NULL;
}

/* ---- colours ---- */

static u32 mix(u32 a, u32 b, u32 of_256) /* of_256 parts of b */
{
	const u32 red_blue = (((a & 0xFF00FFu) * (256u - of_256) + (b & 0xFF00FFu) * of_256) >> 8) & 0xFF00FFu;
	return red_blue | ((((a & 0xFF00u) * (256u - of_256) + (b & 0xFF00u) * of_256) >> 8) & 0xFF00u);
}

static u32 multiply(u32 a, u32 b)
{
	const u32 r = (a >> 16) * (b >> 16) / 255u, g = (a >> 8 & 255u) * (b >> 8 & 255u) / 255u;
	return r << 16 | g << 8 | (a & 255u) * (b & 255u) / 255u;
}

static u32 brighten(u32 rgb, u32 by_256)
{
	const u32 r = (rgb >> 16) * by_256 >> 8, g = (rgb >> 8 & 255u) * by_256 >> 8, b = (rgb & 255u) * by_256 >> 8;
	return (r > 255u ? 255u : r) << 16 | (g > 255u ? 255u : g) << 8 | (b > 255u ? 255u : b);
}

static u16 pack(u32 rgb) { return (u16)((rgb >> 8 & 0xF800u) | (rgb >> 5 & 0x7E0u) | (rgb >> 3 & 0x1Fu)); }

static u32 unpack(u16 c)
{
	const u32 r = c >> 11, g = c >> 5 & 63u, b = c & 31u;
	return (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
}

/* The mean of a tile's texels takes a while, and a world shows few kinds of block. */
static u32 tone(int tile, const AtlasGrid *grid)
{
	static struct { u16 tile; u8 grid, known; u32 rgb; } kept[128];
	const int which = grid == &tint_grid;
	const u32 at = (u32)(tile * 2 + which) & 127u;
	if (!kept[at].known || kept[at].tile != tile || kept[at].grid != which) {
		kept[at].tile = (u16)tile;
		kept[at].grid = (u8)which;
		kept[at].known = 1;
		kept[at].rgb = texture_tone(tile, grid);
	}
	return kept[at].rgb;
}

#define WATER_TONE 0xB1B1B1u /* the mean of water_still.png, which is 0.706 opaque */
#define WATER_COVER 181u /* of 256 */

static u32 find_block_colour(int block, int face, int biome)
{
	const BlockDef *def = block_def(block);
	if (def->flags & BF_FLUID) {
		if (def->fluid == FLUID_LAVA) return 0xD8611Bu;
		return mix(0x2A2620u, multiply(WATER_TONE, biome_tint(biome, TINT_WATER)), WATER_COVER); /* over a bed little light gets down to */
	}
	if ((def->tint_faces >> face) & 1) {
		const u32 tinted = multiply(tone(def->tint_tile[face ? 1 : 0], &tint_grid), biome_tint(biome, def->tint));
		/* the grass that hangs over the side of its block covers a fifth of it */
		return (def->skip_opaque >> face) & 1 ? tinted : mix(tone(def->tile[face ? 1 : 0], &block_grid), tinted, 51u);
	}
	return tone(def->tile[face == 0 ? 0 : face == 1 ? 2 : 1], &block_grid);
}

/* The same few come up again and again. */
static u32 block_colour(int block, int face, int biome)
{
	static struct { u32 of, rgb; } kept[256];
	const u32 of = 0x80000000u | (u32)block << 12 | (u32)biome << 3 | (u32)face, at = (of * 0x9E3779B1u) >> 24;
	if (kept[at].of != of) {
		kept[at].of = of;
		kept[at].rgb = find_block_colour(block, face, biome);
	}
	return kept[at].rgb;
}
_Static_assert(BIOME_COUNT <= 512, "a biome and a face take 12 bits");

/* ---- ground ---- */

static u16 node_tag(int nx, int nz) { return (u16)((nx >> 8 & 0xFF) << 8 | (nz >> 8 & 0xFF)); }

static Node *node_slot(int nx, int nz) { return &store->node[nx & (NODE_SIDE - 1)][nz & (NODE_SIDE - 1)]; }

static int cell_biome(int x, int z) { return store->biome[x & (NODE_SIDE - 1)][z & (NODE_SIDE - 1)]; }

enum { STEP_NONE, STEP_BIOMES, STEP_NODE, STEP_BUILD, STEP_LOOK, STEP_KINDS };

/* Makes one square of the biome map if any under these cells is missing. */
static int biomes_step(int x0, int z0, int x1, int z1)
{
	int px, pz, x, z;
	for (px = x0 >> 4; px <= x1 >> 4; ++px)
		for (pz = z0 >> 4; pz <= z1 >> 4; ++pz) {
			const int i = px & (PATCHES - 1), j = pz & (PATCHES - 1);
			u8 made[PATCH * PATCH];
			if (store->patch_made[i][j] && store->patch_x[i][j] == px && store->patch_z[i][j] == pz) continue;
			biome_cells(px * PATCH, pz * PATCH, PATCH, PATCH, made);
			for (x = 0; x < PATCH; ++x)
				for (z = 0; z < PATCH; ++z) store->biome[i * PATCH + x][j * PATCH + z] = made[z * PATCH + x];
			store->patch_x[i][j] = px;
			store->patch_z[i][j] = pz;
			store->patch_made[i][j] = 1;
			return STEP_BIOMES;
		}
	return STEP_NONE;
}

/* One step towards the heights a tile needs: those of its own nodes and of a row more all round. */
static int ground_step(int cx, int cz, int level)
{
	const int apart = level > 1 ? 2 : 1, first = NODE_FIRST, last = NODE_LAST; /* past the second ring every other node does: half a block off, a pixel there */
	const int on = ground_at.under_way && ground_at.cx == cx && ground_at.cz == cz && ground_at.level == level;
	int i, j, step;
	if (in_end()) {
		if (end_far_void(cx, cz)) return STEP_NONE;
		for (i = 0; i < END_SOURCES; ++i)
			if (end_prefetch_step(cx - (i & 1), cz - (i >> 1))) return STEP_NODE;
		return STEP_NONE;
	}
	step = on ? STEP_NONE : biomes_step(cx * 4 + first - 2, cz * 4 + first - 2, cx * 4 + last + 2, cz * 4 + last + 2);
	if (step) return step;
	for (i = on ? ground_at.i + first : first; i <= last; i += apart)
		for (j = on && i == ground_at.i + first ? ground_at.j + first : first; j <= last; j += apart) {
			const int nx = cx * 4 + i, nz = cz * 4 + j;
			Node *node = node_slot(nx, nz);
			u8 cells[25];
			f32 slope;
			int x, z;
			if (node->height != NO_HEIGHT && node->tag == node_tag(nx, nz)) continue;
			for (z = 0; z < 5; ++z)
				for (x = 0; x < 5; ++x) cells[z * 5 + x] = (u8)cell_biome(nx + x - 2, nz + z - 2);
			node->height = (u16)(terrain_far_height(nx, nz, cells, &slope) * 256.0f);
			node->slope = (u16)(slope > 1000.0f ? 64000.0f : slope * 64.0f + 1.0f);
			node->tag = node_tag(nx, nz);
			ground_at.cx = cx;
			ground_at.cz = cz;
			ground_at.level = (u8)level;
			ground_at.i = (u8)(i - first);
			ground_at.j = (u8)(j - first);
			ground_at.under_way = 1;
			return STEP_NODE;
		}
	ground_at.under_way = 0;
	return on ? ground_step(cx, cz, level) : STEP_NONE;
}

static void gather_nodes(int cx, int cz, int level)
{
	const int apart = level > 1 ? 2 : 1;
	int i, j;
	for (i = 0; i < NODE_ROW; i += apart)
		for (j = 0; j < NODE_ROW; j += apart) {
			const Node *node = node_slot(cx * 4 + i + NODE_FIRST, cz * 4 + j + NODE_FIRST);
			ground_of.height[i][j] = (f32)node->height;
			ground_of.slope[i][j] = (f32)node->slope;
		}
	ground_of.cx = cx;
	ground_of.cz = cz;
	ground_of.level = (u8)level;
	ground_of.ready = 1;
}

/* How much each of the four nodes round a place counts, by the place between them in half blocks, for nodes four blocks apart and eight. */
static f32 shares[2][16][16][4];

static void make_shares(int wide)
{
	const int apart = wide ? 32 : 16;
	int i, j;
	for (i = 0; i < apart / 2; ++i)
		for (j = 0; j < apart / 2; ++j) {
			const int fx = i * 2, fz = j * 2;
			shares[wide][i][j][0] = (f32)((apart - fx) * (apart - fz));
			shares[wide][i][j][1] = (f32)(fx * (apart - fz));
			shares[wide][i][j][2] = (f32)((apart - fx) * fz);
			shares[wide][i][j][3] = (f32)(fx * fz);
		}
}

/* The highest block of land at a place, in quarters of a block from the tile's corner. Only even ones are asked for. */
static int land_top(int cx, int cz, int level, int qx, int qz)
{
	const int shift = level > 1 ? 5 : 4, apart = 1 << shift; /* quarters of a block between nodes */
	const int i = qx >> shift, j = qz >> shift, fx = qx - i * apart, fz = qz - j * apart;
	const int ni = i * (apart / 16) - NODE_FIRST, nj = j * (apart / 16) - NODE_FIRST, next = apart / 16;
	const f32 (*s)[NODE_ROW] = ground_of.slope + ni, (*h)[NODE_ROW] = ground_of.height + ni;
	const f32 *w = shares[level > 1][fx >> 1][fz >> 1];
	f32 wa, wb, wc, wd, height;
	if (w[0] + w[1] + w[2] + w[3] == 0.0f) make_shares(level > 1);
	if (!ground_of.ready || ground_of.cx != cx || ground_of.cz != cz || ground_of.level != level) gather_nodes(cx, cz, level);
	wa = w[0] * s[0][nj];
	wb = w[1] * s[next][nj];
	wc = w[2] * s[0][nj + next];
	wd = w[3] * s[next][nj + next];
	height = (wa * h[0][nj] + wb * h[next][nj] + wc * h[0][nj + next] + wd * h[next][nj + next]) / (wa + wb + wc + wd);
	return ((int)height + 254) / 256 - 1;
}

static int is_trunk(int block)
{
	return block == BLOCK_LOG || block == BLOCK_BIRCH_LOG || block == BLOCK_SPRUCE_LOG || block == BLOCK_JUNGLE_LOG || block == BLOCK_ACACIA_LOG || block == BLOCK_DARK_OAK_LOG;
}

static int is_soil(int block) { return block == BLOCK_GRASS || block == BLOCK_SNOWY_GRASS || block == BLOCK_DIRT || block == BLOCK_PODZOL; }

/*
 * A plant is one upright quad from corner to corner of its block, along either diagonal, in the mean colours of the lower and the upper part of its picture.
 * It is as wide at the foot and at the top as the picture is dense there, half a block or a whole one.
 */
typedef struct {
	u8 known, tinted;
	u8 foot, head; /* widths, in half blocks along either side */
	u8 high; /* of the uppermost block, in half blocks */
	u32 rgb[2];
} PlantLook;

static int width_of(u32 cover) { return cover >= 128u ? 2 : cover >= 26u; }

static const PlantLook *plant_look(int kind)
{
	static PlantLook kept[sizeof plant_kinds / sizeof plant_kinds[0]];
	PlantLook *look = &kept[kind];
	const int block = plant_kinds[kind], upper = is_double_plant(block) ? block + 1 : block;
	const AtlasGrid *grid;
	TileShape low, high;
	if (look->known) return look;
	look->known = 1;
	look->tinted = (u8)is_tinted_layer(block_def(block)->layer);
	grid = look->tinted ? &tint_grid : &block_grid;
	texture_shape(block_def(block)->tile[0], grid, &low);
	texture_shape(block_def(upper)->tile[0], grid, &high);
	look->foot = (u8)width_of(upper == block ? low.cover[0] : ((u32)low.cover[0] + low.cover[1]) / 2u);
	look->head = (u8)width_of(high.cover[1]);
	if (!look->foot && !look->head) look->foot = 1;
	look->high = high.high > 9 ? 2 : 1;
	look->rgb[0] = low.rgb[0];
	look->rgb[1] = high.rgb[1];
	return look;
}

/*
 * Tiles of the wider steps have no plants of their own, but the colour the plants give the land: from the ground one looks along it, and even a few of them hide
 * much of what is behind. in_1024: how many of so many blocks of ground have one. Returns how much of the ground they cover, of 256.
 */
static u32 plants_cover(u32 in_1024)
{
	static u8 kept[33]; /* one more than it is */
	const u32 at = in_1024 > 1024u ? 32u : in_1024 / 32u;
	if (!kept[at]) kept[at] = (u8)(1.0f + PLANTS_VEIL * (1.0f - expf(-PLANTS_REACH * (f32)at / 32.0f)));
	return kept[at] - 1u;
}

/* The mean colour of the grass and ferns of a biome. */
static u32 plants_tone(int biome)
{
	static u32 kept[BIOME_COUNT];
	if (!kept[biome]) {
		const PlantLook *grass = plant_look(1), *fern = plant_look(2);
		const u32 of_fern = (u32)biome_def(biome)->fern * 256u / 20u;
		kept[biome] = 0x80000000u | multiply(mix(mix(grass->rgb[0], grass->rgb[1], 128), mix(fern->rgb[0], fern->rgb[1], 128), of_fern > 256u ? 256u : of_fern), biome_tint(biome, TINT_GRASS));
	}
	return kept[biome] & 0xFFFFFFu;
}

/* What the patches of a biome come to: half lie too deep, most tries of the others end in the air and many where a plant is already. */
static u32 plants_of(int biome) { return (u32)(1024.0f * (1.0f - expf((f32)biome_def(biome)->tall_grass * (-6.5f / 256.0f)))); }

/* The colours of a column of ground. grown: with what its plants add to them. */
static void colour_ground(Cell *cell, int block, int biome, int snow, int grown)
{
	static struct { u32 of; u16 ground, side, deep; } kept[128];
	const u32 of = 0x80000000u | (u32)grown << 30 | (u32)snow << 29 | (u32)block << 12 | (u32)biome, at = (of * 0x9E3779B1u) >> 25;
	if (kept[at].of != of) {
		u32 top = block_colour(snow ? BLOCK_SNOW : block, 0, biome), side = top, deep = top;
		if (!is_fluid(block) && block != BLOCK_ICE) {
			side = block_colour(snow && block == BLOCK_GRASS ? BLOCK_SNOWY_GRASS : block, 2, biome);
			deep = is_soil(block) || block == BLOCK_GRAVEL ? block_colour(BLOCK_STONE, 2, biome) : side;
			if (grown && is_soil(block)) {
				const u32 cover = plants_cover(plants_of(biome));
				top = mix(top, plants_tone(biome), cover);
				side = mix(side, plants_tone(biome), cover * 3u / 4u);
			}
		}
		kept[at].of = of;
		kept[at].ground = pack(top);
		kept[at].side = pack(side);
		kept[at].deep = pack(deep);
	}
	cell->ground_colour = kept[at].ground;
	cell->side_colour = kept[at].side;
	cell->deep_colour = kept[at].deep;
}
_Static_assert(BLOCK_COUNT <= 1 << 17 && BIOME_COUNT <= 256, "they take 29 bits");

/* The land under one step, without what grows on it. x and z are its middle, in quarters of a block from the tile's corner. Returns the block that covers it. */
static int land_cell(Cell *cell, int cx, int cz, int level, int qx, int qz, int *biome)
{
	const int wx = cx * CHUNK_SIZE + (qx >> 2), wz = cz * CHUNK_SIZE + (qz >> 2);
	const int top = land_top(cx, cz, level, qx, qz);
	int block;
	memset(cell, 0, sizeof *cell);
	*biome = terrain_biome(cell_biome(wx >> 2, wz >> 2));
	if (top < SEA_LEVEL - 1) {
		block = biome_def(*biome)->temperature < 0.3f && biome_freezes(*biome, wx, SEA_LEVEL, wz) ? BLOCK_ICE : BLOCK_WATER_SOURCE;
		cell->ground = SEA_LEVEL;
		colour_ground(cell, block, *biome, 0, 0);
		return block;
	}
	block = terrain_far_top(*biome, wx, wz, top);
	cell->ground = (u8)(top + 1);
	colour_ground(cell, block, *biome, biome_def(*biome)->temperature < 0.3f && biome_freezes(*biome, wx, top + 1, wz), level > 0);
	return block;
}

/* Whether the tree of one of the sixteen places of a chunk stands, where that is known: 1 or 0, with the ground under it, or -1. */
static int tree_seen(int chunk_x, int chunk_z, int cell, int lx, int lz, int *base)
{
	const Tile *tile = tile_slot(chunk_x, chunk_z);
	const WorldChunk *chunk = shown_chunk(chunk_x, chunk_z);
	if (chunk) {
		*base = chunk->tops[lx][lz];
		return *base > 0 && *base < CHUNK_HEIGHT - 1 && is_trunk(chunk_block(chunk, lx, *base + 1, lz));
	}
	if (!tile_is(tile, chunk_x, chunk_z) || !tile->kept_units) return -1;
	*base = ((const Kept *)(store->arena + tile->kept * UNIT))->foot[cell];
	return *base != 0;
}

/* The tree of one of the sixteen places of a chunk. x and z count blocks from the corner of tile (cx, cz). */
static int tree_near(int cx, int cz, int level, int x, int z, int *foot_x, int *foot_z, int *base, int *biome, FarTree *tree)
{
	const int chunk_x = cx + (x >> 4), chunk_z = cz + (z >> 4), cell = (x & 15) >> 2 | (z & 15 & ~3);
	int lx, lz, seen, wx, wz;
	far_tree_site(chunk_x, chunk_z, cell, &lx, &lz);
	*foot_x = (x & ~15) + lx;
	*foot_z = (z & ~15) + lz;
	wx = cx * CHUNK_SIZE + *foot_x;
	wz = cz * CHUNK_SIZE + *foot_z;
	*biome = terrain_biome(cell_biome(wx >> 2, wz >> 2));
	if (!far_tree_grows(chunk_x, chunk_z, cell, *biome)) return 0;
	seen = tree_seen(chunk_x, chunk_z, cell, lx, lz, base);
	if (!seen) return 0;
	if (seen < 0) *base = land_top(cx, cz, level, *foot_x * 4, *foot_z * 4);
	if (!far_tree_at(chunk_x, chunk_z, cell, *biome, *base, tree)) return 0;
	return seen > 0 || is_soil(terrain_far_top(*biome, wx, wz, *base));
}

/* The End: an island with a top and an underside, and what stands on it. */
static void end_field(Field *field, int cx, int cz, int level)
{
	const int n = TILE_CELLS(level), size = CELL_BLOCKS(level);
	const u16 stone = pack(block_colour(BLOCK_END_STONE, 0, BIOME_SKY)), obsidian = pack(block_colour(BLOCK_OBSIDIAN, 0, BIOME_SKY));
	int i, j, s;
	for (i = -1; i <= n; ++i)
		for (j = -1; j <= n; ++j) {
			Cell *cell = &field->cell[i + 1][j + 1];
			f32 top, bottom;
			memset(cell, 0, sizeof *cell);
			if (!end_far_column((f32)(cx * CHUNK_SIZE) + ((f32)i + 0.5f) * (f32)size - 0.5f, (f32)(cz * CHUNK_SIZE) + ((f32)j + 0.5f) * (f32)size - 0.5f, &top, &bottom)) continue;
			cell->bottom = (u8)bottom;
			cell->top = (u8)(top + 1.0f);
			cell->over_colour = cell->over_side = stone;
		}
	for (s = 0; s < END_SOURCES; ++s) {
		EndPillar p;
		if (!end_pillar(cx - (s & 1), cz - (s >> 1), &p)) continue;
		for (i = -1; i <= n; ++i)
			for (j = -1; j <= n; ++j) {
				Cell *cell = &field->cell[i + 1][j + 1];
				const f32 dx = (f32)(cx * CHUNK_SIZE) + ((f32)i + 0.5f) * (f32)size - 0.5f - (f32)p.x, dz = (f32)(cz * CHUNK_SIZE) + ((f32)j + 0.5f) * (f32)size - 0.5f - (f32)p.z;
				const f32 reach = (f32)p.radius + 0.5f + (level > 1 ? 1.0f : 0.0f);
				if (dx * dx + dz * dz > reach * reach) continue;
				if (!cell->top) cell->bottom = (u8)p.y;
				cell->top = (u8)(p.y + p.height < CHUNK_HEIGHT ? p.y + p.height : CHUNK_HEIGHT);
				cell->over_colour = cell->over_side = obsidian;
			}
	}
}

/* What players and villages have put on the ground of a place no chunk has been seen of, from the list of changed blocks. A quarter of a step has to be covered to show. */
static void add_edits(Field *field, int cx, int cz, int level)
{
	const int n = TILE_CELLS(level), size = CELL_BLOCKS(level);
	u8 count[CELLS_MAX][CELLS_MAX];
	u8 high[CELLS_MAX][CELLS_MAX];
	BlockId block[CELLS_MAX][CELLS_MAX] = { { 0 } };
	int entry = first_chunk_edit(cx, cz), i, j, any = 0;
	if (entry < 0) return;
	memset(count, 0, sizeof count);
	memset(high, 0, sizeof high);
	for (; entry >= 0; entry = next_chunk_edit(entry)) {
		const BlockEdit *edit = &block_edits[entry];
		const int x = edit->x - cx * CHUNK_SIZE, z = edit->z - cz * CHUNK_SIZE;
		if ((unsigned)x >= CHUNK_SIZE || (unsigned)z >= CHUNK_SIZE || !is_solid(edit->block)) continue;
		i = x / size;
		j = z / size;
		if (edit->y < field->cell[i + 1][j + 1].ground) continue;
		if (count[i][j] < 255) ++count[i][j];
		if (edit->y >= high[i][j]) {
			high[i][j] = edit->y;
			block[i][j] = edit->block;
		}
		any = 1;
	}
	if (!any) return;
	for (i = 0; i < n; ++i)
		for (j = 0; j < n; ++j) {
			Cell *cell = &field->cell[i + 1][j + 1];
			if (count[i][j] * 4 < size * size) continue;
			cell->ground = (u8)(high[i][j] + 1);
			cell->ground_colour = pack(block_colour(block[i][j], 0, BIOME_PLAINS));
			cell->side_colour = cell->deep_colour = pack(block_colour(block[i][j], 2, BIOME_PLAINS));
			if (cell->top <= cell->ground) cell->top = cell->bottom = 0;
		}
}

/* ---- plants ---- */

/* The number a block has among the plants, 0 for all others. */
static int plant_kind(int block)
{
	int i;
	if (!(block_def(block)->flags & BF_CROSS) && block != BLOCK_CACTUS) return 0;
	for (i = 1; i < PLANT_KINDS; ++i)
		if (plant_kinds[i] == block) return i;
	return 0;
}

static u8 plant_byte(int kind, int tall) { return kind ? (u8)(kind + (tall > 7 ? 7 : tall) * PLANT_TALL) : 0; }

/* What grows on the ground of a tile, and where. */
static struct {
	u8 plant[CHUNK_SIZE][CHUNK_SIZE]; /* as a Kept has them */
	u8 biome[CHUNK_SIZE][CHUNK_SIZE];
	FarPlants told; /* where no chunk was seen */
} garden;

static int plant_top(int cx, int cz, int x, int z) { return land_top(cx, cz, 0, x * 4, z * 4); }

/* The plants of a place no chunk has been seen of. What stands in their way is in told.plant already, the ground in told.ground and told.base. */
static void foretell_plants(int cx, int cz)
{
	FarPlants *told = &garden.told;
	int i, x, z, entry;
	told->chunk_x = cx;
	told->chunk_z = cz;
	told->top = plant_top;
	for (i = 0; i < FAR_PLANT_SOURCES; ++i) told->biome[i] = terrain_biome(cell_biome((cx - (i & 1)) * 4 + 2, (cz - (i >> 1)) * 4 + 2));
	far_plants(told);
	for (x = 0; x < CHUNK_SIZE; ++x)
		for (z = 0; z < CHUNK_SIZE; ++z) garden.plant[x][z] = told->plant[x][z] ? plant_byte(plant_kind(told->plant[x][z]), told->tall[x][z]) : 0;
	/* those the player has cut or set */
	for (entry = first_chunk_edit(cx, cz); entry >= 0; entry = next_chunk_edit(entry)) {
		const BlockEdit *edit = &block_edits[entry];
		x = edit->x - cx * CHUNK_SIZE;
		z = edit->z - cz * CHUNK_SIZE;
		if ((unsigned)x >= CHUNK_SIZE || (unsigned)z >= CHUNK_SIZE) continue;
		if (edit->y == told->base[x][z]) garden.plant[x][z] = plant_byte(plant_kind(edit->block), is_double_plant(edit->block) ? 2 : 1);
		else if (edit->y == told->base[x][z] - 1 && !is_solid(edit->block)) garden.plant[x][z] = 0;
	}
}

/* ---- what chunks looked like ---- */

/* The number of a set of colours, or of the one most like it when there are too many. */
static u8 look_number(Kept *kept, u16 a, u16 b, u16 c)
{
	int i, best = 0;
	u32 least = 0xFFFFFFFFu;
	for (i = 0; i < kept->looks; ++i) {
		const u32 p = unpack(kept->look[i][0]), q = unpack(a);
		const u32 off = (u32)(abs((int)(p >> 16) - (int)(q >> 16)) + abs((int)(p >> 8 & 255u) - (int)(q >> 8 & 255u)) + abs((int)(p & 255u) - (int)(q & 255u)));
		if (kept->look[i][0] == a && kept->look[i][1] == b && kept->look[i][2] == c) return (u8)i;
		if (off < least) {
			least = off;
			best = i;
		}
	}
	if (kept->looks == LOOKS) return (u8)best;
	kept->look[kept->looks][0] = a;
	kept->look[kept->looks][1] = b;
	kept->look[kept->looks][2] = c;
	return kept->looks++;
}

/* Looks at a finished chunk from above, a column of blocks at a time. The world's own trees are only ticked off, for they are drawn from what is known of them. */
static void look_at_chunk(const WorldChunk *chunk, Kept *kept)
{
	const int from = chunk->mesh_y_hi < CHUNK_HEIGHT ? chunk->mesh_y_hi : CHUNK_HEIGHT - 1;
	u8 own[CHUNK_SIZE][CHUNK_SIZE];
	int x, z, i, j, k;
	memset(kept, 0, sizeof *kept);
	memset(own, 0, sizeof own);
	if (!in_end())
		for (x = -FAR_TREE_REACH; x < CHUNK_SIZE + FAR_TREE_REACH; x += 4)
			for (z = -FAR_TREE_REACH; z < CHUNK_SIZE + FAR_TREE_REACH; z += 4) {
				FarTree tree;
				int foot_x, foot_z, base, biome;
				if (!tree_near(chunk->chunk_x, chunk->chunk_z, 0, x, z, &foot_x, &foot_z, &base, &biome, &tree)) continue;
				if (x >= 0 && x < CHUNK_SIZE && z >= 0 && z < CHUNK_SIZE) kept->foot[x >> 2 | (z & ~3)] = (u8)base;
				for (k = 0; k < tree.count; ++k) {
					/* and a block all round, for the leaves the boxes do not have */
					const FarClump *c = &tree.clump[k];
					for (i = foot_x + c->x0 - 1; i < foot_x + c->x1 + 1; ++i)
						for (j = foot_z + c->z0 - 1; j < foot_z + c->z1 + 1; ++j)
							if ((unsigned)i < CHUNK_SIZE && (unsigned)j < CHUNK_SIZE) own[i][j] = 1;
				}
			}
	for (x = 0; x < CHUNK_SIZE; ++x)
		for (z = 0; z < CHUNK_SIZE; ++z) {
			const int biome = chunk->biome[x][z];
			int y, snow = 0, lowest = 0, trunk_top = 0, plant = 0, plant_y = 0, tall = 0;
			for (y = from; y > 0; --y) {
				Cell cell;
				int block;
				if (!chunk->blocks[x][y][z]) continue; /* air, the most of it */
				block = chunk_block(chunk, x, y, z);
				if (block == BLOCK_SNOW_LAYER) {
					snow = 1;
					continue;
				}
				if (is_leaves(block) && !in_end()) {
					const u16 side = pack(block_colour(block, 0, biome));
					if (own[x][z]) {
						snow = 0;
						continue;
					}
					if (!lowest) {
						kept->top[x][z] = (u8)(y + 1);
						kept->over_look[x][z] = look_number(kept, snow ? pack(block_colour(BLOCK_SNOW, 0, biome)) : side, side, 0);
						lowest = y;
					} else if (lowest - y <= 2) lowest = y; /* what hangs lower than that is another tree */
					snow = 0;
					continue;
				}
				if (is_trunk(block) && (own[x][z] || lowest)) {
					if (!trunk_top) trunk_top = y + 1;
					continue;
				}
				if (!is_solid(block) && !is_fluid(block)) {
					const int kind = plant_kind(block);
					if (!kind) continue;
					tall = is_double_plant(block) ? 2 : kind == plant && y == plant_y - 1 ? tall + 1 : 1;
					plant = kind;
					plant_y = y;
					continue;
				}
				if (in_end()) {
					/* an island hangs in nothing: look for its underside too */
					const u16 colour = pack(block_colour(block, 0, biome));
					int down = y;
					while (down > 0 && chunk->blocks[x][down - 1][z]) --down;
					kept->top[x][z] = (u8)(y + 1);
					kept->over_look[x][z] = look_number(kept, colour, colour, 0);
					lowest = down;
					break;
				}
				if (trunk_top && !own[x][z] && kept->trunk_count < TRUNK_MAX && y + 1 < lowest)
					kept->trunk[kept->trunk_count++] = (Trunk){ (u8)x, (u8)z, (u8)(y + 1), (u8)(lowest < trunk_top ? lowest : trunk_top), 1, 0, pack(block_colour(chunk_block(chunk, x, y + 1, z), 2, biome)) };
				kept->ground[x][z] = (u8)(y + 1);
				if (plant && plant_y == y + 1) kept->plant[x][z] = plant_byte(plant, tall);
				colour_ground(&cell, block, biome, snow, 0);
				kept->ground_look[x][z] = look_number(kept, cell.ground_colour, cell.side_colour, cell.deep_colour);
				break;
			}
			kept->bottom[x][z] = (u8)(lowest > kept->ground[x][z] ? lowest : kept->ground[x][z]);
			if (kept->bottom[x][z] >= kept->top[x][z]) kept->top[x][z] = kept->bottom[x][z] = 0;
		}
}

/* Puts what was seen in place of what the noise says, in steps as wide as the tile has them. */
static void use_kept(Field *field, const Kept *kept, int cx, int cz, int level)
{
	const int n = TILE_CELLS(level), wide = CELL_BLOCKS(level);
	int i, j, x, z;
	memcpy(field->trunk, kept->trunk, sizeof field->trunk);
	field->trunk_count = kept->trunk_count;
	for (i = 0; i < n; ++i)
		for (j = 0; j < n; ++j) {
			Cell *cell = &field->cell[i + 1][j + 1];
			const int mid_x = i * wide + wide / 2, mid_z = j * wide + wide / 2;
			int ground = 0, tops = 0, covered = 0, lowest = 255, land = 0, look = -1, over = 0, crown = 0, plants = 0;
			for (x = i * wide; x < (i + 1) * wide; ++x)
				for (z = j * wide; z < (j + 1) * wide; ++z) {
					if (kept->ground[x][z]) {
						ground += kept->ground[x][z];
						++land;
						if (look < 0 || (x == mid_x && z == mid_z)) look = kept->ground_look[x][z];
						plants += kept->plant[x][z] != 0;
					}
					if (!kept->top[x][z]) continue;
					tops += kept->top[x][z];
					++covered;
					if (kept->bottom[x][z] < lowest) lowest = kept->bottom[x][z];
					if (kept->top[x][z] > crown) {
						crown = kept->top[x][z];
						over = kept->over_look[x][z];
					}
				}
			memset(cell, 0, sizeof *cell);
			if (land) {
				cell->ground = (u8)((ground + land / 2) / land);
				cell->ground_colour = kept->look[look][0];
				cell->side_colour = kept->look[look][1];
				cell->deep_colour = kept->look[look][2];
				if (level && plants) {
					const u32 cover = plants_cover((u32)(plants * 1024 / land)), tone = plants_tone(terrain_biome(cell_biome(cx * 4 + (mid_x >> 2), cz * 4 + (mid_z >> 2))));
					cell->ground_colour = pack(mix(unpack(cell->ground_colour), tone, cover));
					cell->side_colour = pack(mix(unpack(cell->side_colour), tone, cover * 3u / 4u));
				}
			}
			if (covered * 5 < wide * wide * 2) continue;
			cell->top = (u8)(tops / covered);
			cell->bottom = (u8)lowest;
			cell->over_colour = kept->look[over][0];
			cell->over_side = kept->look[over][1];
			if (cell->bottom < cell->ground) cell->bottom = cell->ground;
			if (cell->bottom >= cell->top) cell->top = cell->bottom = 0;
		}
}

/* ---- lists ---- */

static u8 *drawn_at;
static int drawn_quads, drawn_low, drawn_high;
static u32 drawn_in[PARTS]; /* rectangles of each part */
static int corner_x, corner_z; /* of the tile among the sixteen that share a matrix, in half blocks */

static const u8 face_part[4] = { 205, 205, 154, 154 }; /* of 256: the walls towards +z, -z, -x and +x, as face_shades has them */
static int plain_walls; /* the End's own light has no direction */

static u16 shaded(u16 colour, int side)
{
	static struct { u16 of, is; } kept[2][64]; /* black, which all of it begins as, is black in any light */
	const u32 at = (colour ^ colour >> 6) & 63u;
	const int across = side > 1;
	if (plain_walls) return colour;
	if (kept[across][at].of != colour) {
		kept[across][at].of = colour;
		kept[across][at].is = pack(mix(0, unpack(colour), face_part[side]));
	}
	return kept[across][at].is;
}

static void put_vertex(int x, int y, int z, u16 colour)
{
	drawn_at[0] = (u8)(corner_x + x);
	drawn_at[1] = (u8)y;
	drawn_at[2] = (u8)(corner_z + z);
	drawn_at[3] = (u8)(colour >> 8);
	drawn_at[4] = (u8)colour;
	drawn_at += VERTEX_BYTES;
}

static int quad_room(int part, int low, int high)
{
	if (drawn_quads == QUAD_MAX) return 0;
	store->drawn_part[drawn_quads++] = (u8)part;
	++drawn_in[part];
	if (low < drawn_low) drawn_low = low;
	if (high > drawn_high) drawn_high = high;
	return 1;
}

/* All in half blocks, but for heights, which are whole. */
static void put_top(int x0, int z0, int x1, int z1, int y, u16 colour)
{
	if (!quad_room(0, y, y)) return;
	put_vertex(x0, y * 2, z0, colour);
	put_vertex(x1, y * 2, z0, colour);
	put_vertex(x1, y * 2, z1, colour);
	put_vertex(x0, y * 2, z1, colour);
}

/* side: as the walls of a field have them, or -1 for one that is seen from all of them. */
static void put_wall(int side, int x0, int z0, int x1, int z1, int low, int high, u16 upper, u16 lower)
{
	if (low >= high || !quad_room(side + 1, low, high)) return;
	put_vertex(x0, high * 2, z0, upper);
	put_vertex(x1, high * 2, z1, upper);
	put_vertex(x1, low * 2, z1, lower);
	put_vertex(x0, low * 2, z0, lower);
}

/* The level parts of a field, as few rectangles as a simple search finds. over: those that hang above the ground. */
static void put_tops(const Field *field, int n, int size, int over)
{
	u8 done[CELLS_MAX][CELLS_MAX];
	int i, j, a, b, wide, deep;
	memset(done, 0, sizeof done);
#define SAME(c) (over ? (c)->top == first->top && (c)->over_colour == first->over_colour : (c)->ground == first->ground && (c)->ground_colour == first->ground_colour)
	for (i = 0; i < n; ++i)
		for (j = 0; j < n; ++j) {
			const Cell *first = &field->cell[i + 1][j + 1];
			if (done[i][j] || !(over ? first->top : first->ground)) continue;
			for (deep = 1; j + deep < n && !done[i][j + deep] && SAME(&field->cell[i + 1][j + 1 + deep]); ++deep) {}
			for (wide = 1; i + wide < n; ++wide) {
				for (b = 0; b < deep; ++b)
					if (done[i + wide][j + b] || !SAME(&field->cell[i + 1 + wide][j + 1 + b])) break;
				if (b < deep) break;
			}
			for (a = 0; a < wide; ++a)
				for (b = 0; b < deep; ++b) done[i + a][j + b] = 1;
			put_top(i * size, j * size, (i + wide) * size, (j + deep) * size, over ? first->top : first->ground, over ? first->over_colour : first->ground_colour);
		}
#undef SAME
}

typedef struct {
	int low, high;
	u16 upper, lower;
} Wall;

static void ground_wall(const Cell *c, const Cell *beside, int side, int skirt, Wall *w)
{
	w->low = w->high = 0;
	w->upper = w->lower = 0;
	if (!c->ground || (!skirt && beside->ground >= c->ground)) return; /* the most of them */
	w->high = c->ground;
	w->low = beside->ground < c->ground ? beside->ground : c->ground;
	if (skirt) w->low = w->low > skirt ? w->low - skirt : 0;
	if (w->low >= w->high) return;
	w->upper = shaded(c->side_colour, side);
	w->lower = w->high - w->low > 3 ? shaded(c->deep_colour, side) : w->upper;
}

static void over_wall(const Cell *c, const Cell *beside, int side, Wall *w)
{
	w->low = w->high = 0;
	w->upper = w->lower = 0;
	if (!c->top) return;
	w->high = c->top;
	w->low = c->bottom;
	if (beside->ground > w->low) w->low = beside->ground;
	if (beside->top && beside->bottom <= w->low && beside->top > w->low) w->low = beside->top;
	else if (beside->top >= w->high && beside->bottom < w->high) w->high = beside->bottom;
	w->upper = w->lower = shaded(c->over_side, side);
}

/* The walls towards one side. Those in a line that are alike are one. */
static void put_walls(const Field *field, int n, int size, int side, int skirt, int over)
{
	static const s8 step[4][2] = { { 0, 1 }, { 0, -1 }, { -1, 0 }, { 1, 0 } };
	const int dx = step[side][0], dz = step[side][1], beside = dx * (CELLS_MAX + 2) + dz, next = dx ? 1 : CELLS_MAX + 2;
	int line, along;
	for (line = 0; line < n; ++line) {
		const int edge = (line + (dx + dz > 0)) * size;
		const int outer = (dx + dz > 0 ? line == n - 1 : line == 0) ? skirt : 0;
		const Cell *c = dx ? &field->cell[line + 1][1] : &field->cell[1][line + 1];
		Wall run = { 0, 0, 0, 0 };
		int from = 0;
		for (along = 0; along <= n; ++along, c += next) {
			Wall w = { 0, 0, 0, 0 };
			if (along < n) {
				if (over) over_wall(c, c + beside, side, &w);
				else if (outer || c[beside].ground < c->ground) ground_wall(c, c + beside, side, outer, &w);
				if (w.low >= w.high && run.low >= run.high) continue;
				if (along > from && w.low == run.low && w.high == run.high && w.upper == run.upper && w.lower == run.lower) continue;
			}
			if (run.low < run.high) {
				if (dx) put_wall(side, edge, from * size, edge, along * size, run.low, run.high, run.upper, run.lower);
				else put_wall(side, from * size, edge, along * size, edge, run.low, run.high, run.upper, run.lower);
			}
			run = w;
			from = along;
		}
	}
}

/* Four walls, or two across each other further off. */
static void put_trunk(const Trunk *t, int level)
{
	const int x0 = t->x * 2, z0 = t->z * 2, x1 = x0 + t->width * 2, z1 = z0 + t->width * 2;
	const u16 a = shaded(t->colour, 0), b = shaded(t->colour, 2);
	if (level) {
		put_wall(-1, x0, z0 + t->width, x1, z0 + t->width, t->low, t->high, a, a);
		put_wall(-1, x0 + t->width, z0, x0 + t->width, z1, t->low, t->high, b, b);
		return;
	}
	put_wall(1, x0, z0, x1, z0, t->low, t->high, a, a);
	put_wall(0, x0, z1, x1, z1, t->low, t->high, a, a);
	put_wall(2, x0, z0, x0, z1, t->low, t->high, b, b);
	put_wall(3, x1, z0, x1, z1, t->low, t->high, b, b);
}

static void put_plants(const Field *field, int cx, int cz)
{
	static struct { u16 of, low[4], high[4]; } dyed[64]; /* a kind and a biome, in four shades: a picture seen from afar is grain */
	static const u16 shades[4] = { 208, 240, 272, 304 }; /* 256ths */
	int x, z, i;
	for (x = 0; x < CHUNK_SIZE; ++x)
		for (z = 0; z < CHUNK_SIZE; ++z) {
			const int plant = garden.plant[x][z], kind = plant % PLANT_TALL, tall = plant / PLANT_TALL, biome = garden.biome[x][z], base = field->cell[x + 1][z + 1].ground;
			const PlantLook *look;
			int foot, head, high, foot_at, head_at, across;
			u32 at, h;
			if (!plant || !base || base + tall >= CHUNK_HEIGHT) continue;
			if (plant_kinds[kind] == BLOCK_CACTUS) {
				const Trunk stem = { (u8)x, (u8)z, (u8)base, (u8)(base + tall), 1, 0, pack(block_colour(BLOCK_CACTUS, 2, biome)) };
				put_trunk(&stem, 0);
				put_top(x * 2, z * 2, x * 2 + 2, z * 2 + 2, base + tall, pack(block_colour(BLOCK_CACTUS, 0, biome)));
				continue;
			}
			look = plant_look(kind);
			at = (u32)(kind + biome * 11) & 63u;
			if (dyed[at].of != (u16)(kind << 8 | biome)) {
				const u32 tint = look->tinted ? biome_tint(biome, block_def(plant_kinds[kind])->tint) : 0xFFFFFFu;
				dyed[at].of = (u16)(kind << 8 | biome);
				for (i = 0; i < 4; ++i) {
					dyed[at].low[i] = pack(brighten(multiply(look->rgb[0], tint), shades[i]));
					dyed[at].high[i] = pack(brighten(multiply(look->rgb[1], tint), shades[3 - i]));
				}
			}
			if (!quad_room(0, base, base + tall)) return;
			h = (u32)(cx * CHUNK_SIZE + x) * 3129871u ^ (u32)(cz * CHUNK_SIZE + z) * 116129781u;
			h = (h * h * 42317861u + h * 11u) >> 16;
			foot = look->foot;
			head = look->head;
			high = base * 2 + (tall - 1) * 2 + look->high;
			foot_at = foot == 2 ? 0 : (int)(h & 1u);
			head_at = head == 2 ? 0 : head == foot ? foot_at : (int)(h >> 1 & 1u);
			across = h >> 2 & 1u;
			i = h >> 3 & 3u;
#define ALONG(t) x * 2 + (t), across ? z * 2 + 2 - (t) : z * 2 + (t)
			{
				const int c[4][2] = { { ALONG(head_at) }, { ALONG(head_at + head) }, { ALONG(foot_at + foot) }, { ALONG(foot_at) } };
				put_vertex(c[0][0], high, c[0][1], dyed[at].high[i]);
				put_vertex(c[1][0], high, c[1][1], dyed[at].high[i]);
				put_vertex(c[2][0], base * 2, c[2][1], dyed[at].low[i]);
				put_vertex(c[3][0], base * 2, c[3][1], dyed[at].low[i]);
			}
#undef ALONG
		}
}

/* Whether trees grow in any biome that has a site in reach of the tile. */
static int trees_about(int cx, int cz)
{
	int x, z, last = -1;
	for (x = -FAR_TREE_REACH / 4; x < (CHUNK_SIZE + FAR_TREE_REACH) / 4; ++x)
		for (z = -FAR_TREE_REACH / 4; z < (CHUNK_SIZE + FAR_TREE_REACH) / 4; ++z) {
			const int id = cell_biome(cx * 4 + x, cz * 4 + z);
			const BiomeDef *rule;
			if (id == last) continue;
			last = id;
			rule = biome_def(terrain_biome(id));
			if (rule->tree_attempts || rule->tree_extra) return 1;
		}
	return 0;
}

/*
 * The trees that reach into a tile, from its own chunk and those round it. Each tile draws the part that lies in it, so that a tree on the edge of a real
 * chunk is whole. Boxes have no undersides: from below one sees the inside of the top, which looks the same.
 */
static void put_trees(int cx, int cz, int level)
{
	int x, z, k, i, j;
	if (!trees_about(cx, cz)) return;
	for (x = -FAR_TREE_REACH; x < CHUNK_SIZE + FAR_TREE_REACH; x += 4)
		for (z = -FAR_TREE_REACH; z < CHUNK_SIZE + FAR_TREE_REACH; z += 4) {
			FarTree tree;
			int foot_x, foot_z, base, biome;
			u32 leaves;
			u16 top, side_z, side_x;
			if (!tree_near(cx, cz, level, x, z, &foot_x, &foot_z, &base, &biome, &tree)) continue;
			++base;
			if (!level) {
				/* where it stands no plant does, nor in leaves that lie on the ground */
				for (i = foot_x; i < foot_x + tree.width; ++i)
					for (j = foot_z; j < foot_z + tree.width; ++j)
						if ((unsigned)i < CHUNK_SIZE && (unsigned)j < CHUNK_SIZE) garden.told.plant[i][j] = tree.log;
				for (k = 0; k < tree.count; ++k) {
					const FarClump *c = &tree.clump[k];
					if (c->low > 2 || level < c->nearest) continue;
					for (i = foot_x + c->x0; i < foot_x + c->x1; ++i)
						for (j = foot_z + c->z0; j < foot_z + c->z1; ++j)
							if ((unsigned)i < CHUNK_SIZE && (unsigned)j < CHUNK_SIZE && garden.told.base[i][j] >= base + c->low && garden.told.base[i][j] < base + c->high) garden.told.plant[i][j] = tree.leaves;
				}
			}
			leaves = block_colour(tree.leaves, 0, biome);
			top = biome_def(biome)->temperature < 0.3f && biome_freezes(biome, cx * CHUNK_SIZE + foot_x, base + tree.trunk, cz * CHUNK_SIZE + foot_z) ? pack(block_colour(BLOCK_SNOW, 0, biome)) : pack(leaves);
			side_z = shaded(pack(leaves), 0);
			side_x = shaded(pack(leaves), 2);
			for (k = 0; k < tree.count; ++k) {
				const FarClump *c = &tree.clump[k];
				const int low = base + c->low, high = base + c->high;
				int x0 = foot_x + c->x0, z0 = foot_z + c->z0, x1 = foot_x + c->x1, z1 = foot_z + c->z1, cut_x0, cut_z0, cut_x1, cut_z1;
				if (level < c->nearest || level > c->furthest || x0 >= CHUNK_SIZE || z0 >= CHUNK_SIZE || x1 <= 0 || z1 <= 0 || high >= CHUNK_HEIGHT) continue;
				cut_x0 = x0 < 0;
				cut_z0 = z0 < 0;
				cut_x1 = x1 > CHUNK_SIZE;
				cut_z1 = z1 > CHUNK_SIZE;
				x0 = cut_x0 ? 0 : x0 * 2;
				z0 = cut_z0 ? 0 : z0 * 2;
				x1 = cut_x1 ? CHUNK_SIZE * 2 : x1 * 2;
				z1 = cut_z1 ? CHUNK_SIZE * 2 : z1 * 2;
				put_top(x0, z0, x1, z1, high, top);
				if (!cut_x0) put_wall(2, x0, z0, x0, z1, low, high, side_x, side_x);
				if (!cut_x1) put_wall(3, x1, z0, x1, z1, low, high, side_x, side_x);
				if (!cut_z0) put_wall(1, x0, z0, x1, z0, low, high, side_z, side_z);
				if (!cut_z1) put_wall(0, x0, z1, x1, z1, low, high, side_z, side_z);
			}
			/* a trunk one block wide is less than a pixel past the second ring */
			if (x >= 0 && x < CHUNK_SIZE && z >= 0 && z < CHUNK_SIZE && tree.trunk && level < (tree.width > 1 ? 4 : 2)) {
				const Trunk trunk = { (u8)foot_x, (u8)foot_z, (u8)base, (u8)(base + tree.trunk), tree.width, 0, pack(block_colour(tree.log, 2, biome)) };
				put_trunk(&trunk, level);
			}
		}
}

/* Makes the list of a tile whose ground is there. Returns 0 when the arena has no room, and leaves the tile as it was. */
static int build_tile(Tile *tile, int cx, int cz, int level)
{
	static Field field;
	const int n = TILE_CELLS(level), size = CELL_BLOCKS(level) * 2;
	int i, j, side, biome, lowest = 0, hangs = 0;
	u32 units = 0, at = 0, part_bytes[PARTS];
	field.trunk_count = 0;
	plain_walls = in_end();
	corner_x = (cx & 3) * CHUNK_SIZE * 2;
	corner_z = (cz & 3) * CHUNK_SIZE * 2;
	drawn_at = store->drawn;
	drawn_quads = 0;
	memset(drawn_in, 0, sizeof drawn_in);
	drawn_low = CHUNK_HEIGHT;
	drawn_high = 0;
	if (!in_end() || !end_far_void(cx, cz) || tile->kept_units) {
		if (in_end()) {
			if (end_far_void(cx, cz)) memset(field.cell, 0, sizeof field.cell);
			else end_field(&field, cx, cz, level);
		} else {
			for (i = -1; i <= n; ++i)
				for (j = -1; j <= n; ++j) {
					const int block = land_cell(&field.cell[i + 1][j + 1], cx, cz, level, (2 * i + 1) * size - 2, (2 * j + 1) * size - 2, &biome);
					if (level || i < 0 || j < 0 || i == n || j == n) continue;
					garden.biome[i][j] = (u8)biome;
					garden.told.ground[i][j] = (BlockId)block;
					garden.told.base[i][j] = block == BLOCK_WATER_SOURCE || block == BLOCK_ICE ? 0 : field.cell[i + 1][j + 1].ground;
				}
			if (!level) memset(garden.told.plant, 0, sizeof garden.told.plant);
			if (!tile->kept_units) add_edits(&field, cx, cz, level);
		}
		if (tile->kept_units) use_kept(&field, (const Kept *)(store->arena + tile->kept * UNIT), cx, cz, level);
		lowest = 255;
		for (i = 1; i <= n; ++i)
			for (j = 1; j <= n; ++j) {
				if (field.cell[i][j].ground < lowest) lowest = field.cell[i][j].ground;
				hangs |= field.cell[i][j].top;
			}
		put_tops(&field, n, size, 0);
		for (side = 0; side < 4; ++side) put_walls(&field, n, size, side, level_skirt[level], 0);
		if (hangs) {
			put_tops(&field, n, size, 1);
			for (side = 0; side < 4; ++side) put_walls(&field, n, size, side, 0, 1);
		}
		if (level < 2)
			for (i = 0; i < field.trunk_count; ++i) put_trunk(&field.trunk[i], level);
		if (!in_end()) put_trees(cx, cz, level);
		if (!in_end() && !level) {
			if (tile->kept_units) memcpy(garden.plant, ((const Kept *)(store->arena + tile->kept * UNIT))->plant, sizeof garden.plant);
			else foretell_plants(cx, cz);
			put_plants(&field, cx, cz);
		}
	}
	for (i = 0; i < PARTS; ++i) {
		part_bytes[i] = drawn_in[i] ? (3 + drawn_in[i] * QUAD_BYTES + 31) & ~31u : 0;
		units += part_bytes[i];
	}
	units = (units + UNIT - 1) / UNIT;
	if (units) {
		u8 *to, *end[PARTS];
		at = arena_take(units);
		if (!at) return 0;
		to = store->arena + at * UNIT;
		memset(to, 0, units * UNIT); /* nothing to the GPU */
		for (i = 0; i < PARTS; ++i) {
			end[i] = to + 3;
			if (part_bytes[i]) {
				to[0] = GX_QUADS | GX_VTXFMT6;
				to[1] = (u8)(drawn_in[i] * 4 >> 8);
				to[2] = (u8)(drawn_in[i] * 4);
			}
			to += part_bytes[i];
		}
		for (i = 0; i < drawn_quads; ++i) {
			u8 **p = &end[store->drawn_part[i]];
			memcpy(*p, store->drawn + (u32)i * QUAD_BYTES, QUAD_BYTES);
			*p += QUAD_BYTES;
		}
		DCStoreRange(store->arena + at * UNIT, units * UNIT);
	}
	give_up_list(tile);
	tile->list = (u16)at;
	tile->list_units = (u16)units;
	for (i = 0; i < PARTS; ++i) tile->part[i] = (u16)(part_bytes[i] / 32u);
	tile->built = 1;
	tile->level = (u8)level;
	tile->y_lo = (u8)drawn_low;
	tile->y_hi = (u8)drawn_high;
	tile->floor = (u8)lowest;
	brief_changed(tile);
	return 1;
}

/* ---- what to do next ---- */

static int distance_sq(int cx, int cz) { return (cx - middle_x) * (cx - middle_x) + (cz - middle_z) * (cz - middle_z); }

static int level_at(int d) { return d <= level_reach[0] * level_reach[0] ? 0 : d <= level_reach[1] * level_reach[1] ? 1 : 2; }

/* At the rim of the loaded chunks, from where the next step away unloads one. */
static int at_rim(int d)
{
	const f32 rim = (f32)load_radius() - 1.5f;
	return (f32)d > rim * rim;
}

enum { WANT_NOTHING, WANT_TILE, WANT_LOOK };

/* What a place needs. The level comes back in level. */
static int wanted(int cx, int cz, int *level)
{
	const Tile *tile = tile_slot(cx, cz);
	const int here = tile_is(tile, cx, cz), d = distance_sq(cx, cz);
	const WorldChunk *chunk = shown_chunk(cx, cz);
	*level = level_at(d);
	if (chunk) {
		if (!at_rim(d)) return WANT_NOTHING;
		if (!here || !tile->fresh) return WANT_LOOK;
	}
	if (!here || !tile->built || tile->stale) return WANT_TILE;
	if (tile->level == *level) return WANT_NOTHING;
	/* a tile the player walks away from keeps its detail a little longer, so that going to and fro makes nothing twice */
	if (tile->level < *level) {
		const f32 reach = (f32)level_reach[tile->level] + 1.5f;
		if ((f32)d <= reach * reach) return WANT_NOTHING;
	}
	return WANT_TILE;
}

static void claim(Tile *tile, int cx, int cz)
{
	if (tile_is(tile, cx, cz)) return;
	give_up_list(tile);
	drop_kept(tile);
	tile->cx = cx;
	tile->cz = cz;
}

static int shows(int cx, int cz)
{
	const Tile *tile = tile_slot(cx, cz);
	return (tile->built && tile_is(tile, cx, cz)) || shown_chunk(cx, cz) != NULL;
}

/* Moves scan_shown to the nearest place that shows nothing. Returns 0 when there is none. */
static int find_bare(void)
{
	for (; scan_shown < PLACES; ++scan_shown) {
		const s8 *p;
		if (scan_shown == NEAR_PLACES && far_shown > scan_shown) scan_shown = far_shown;
		if (scan_shown >= PLACES) return 0;
		p = store->place[scan_shown];
		if (p[0] * p[0] + p[1] * p[1] > reach_now * reach_now) return 0;
		if (!shows(middle_x + p[0], middle_z + p[1])) return 1;
	}
	return 0;
}

/* One piece of work for the nearest place that needs any. A place that shows nothing goes before one that only is to look better. */
static int far_step(void)
{
	int cx, cz, level, want, step;
	Tile *tile;
	for (;; ++scan_work) {
		if (scan_work == NEAR_PLACES && far_work > scan_work) scan_work = far_work;
		if (scan_work >= PLACES) return STEP_NONE;
		cx = middle_x + store->place[scan_work][0];
		cz = middle_z + store->place[scan_work][1];
		if (distance_sq(cx, cz) > reach_now * reach_now) return STEP_NONE;
		want = wanted(cx, cz, &level);
		if (want != WANT_NOTHING) break;
	}
	tile = tile_slot(cx, cz);
	if (want == WANT_TILE && tile->built && tile_is(tile, cx, cz) && find_bare()) {
		cx = middle_x + store->place[scan_shown][0];
		cz = middle_z + store->place[scan_shown][1];
		wanted(cx, cz, &level);
	}
	step = ground_step(cx, cz, level);
	if (step) return step;
	tile = tile_slot(cx, cz);
	claim(tile, cx, cz);
	if (want == WANT_LOOK) {
		Kept seen;
		const u32 units = (sizeof(Kept) + UNIT - 1) / UNIT;
		look_at_chunk(shown_chunk(cx, cz), &seen);
		if (!tile->kept_units) {
			tile->kept = (u16)arena_take(units);
			tile->kept_units = tile->kept ? (u8)units : 0;
		}
		if (tile->kept_units) memcpy(store->arena + tile->kept * UNIT, &seen, sizeof seen);
		tile->fresh = 1;
		tile->stale = tile->built;
		return STEP_LOOK;
	}
	if (!build_tile(tile, cx, cz, level)) arena_full = 1;
	return STEP_BUILD;
}

/*
 * What a step of each kind takes, as a rule. It used to be the most one had taken of late, and a single slow tile then left the work at one small step a
 * frame until a dozen others had been made, which took seconds. A step that runs over is what the frame keeps some time free for.
 */
static u32 cost_us[STEP_KINDS];

/* The kind of the step that most likely follows one. */
static int kind_after(int kind)
{
	if (kind == STEP_BIOMES || (kind == STEP_NODE && ground_at.under_way && (ground_at.i < NODE_LAST - NODE_FIRST || ground_at.j < NODE_LAST - NODE_FIRST))) return STEP_NODE;
	return STEP_BUILD;
}

u32 far_land_work(u32 budget_us)
{
	const u64 start = gettime();
	u32 spent = 0;
	int kind;
	if (!store || !reach_now || arena_shut || !budget_us || arena_full) return 0;
	/* chunks that the player waits for take what only makes tiles look better. Not what fills bare places: a tile costs far less than a chunk, and shows as much of the view */
	if (budget_us > FAR_LAND_SHARE_US && !find_bare() && world_load_urgent()) budget_us = FAR_LAND_SHARE_US;
	do {
		const u32 before = spent;
		kind = far_step();
		if (!kind) break;
		spent = (u32)ticks_to_microsecs(diff_ticks(start, gettime()));
		cost_us[kind] = (cost_us[kind] * 7u + (spent - before) + 7u) / 8u;
	} while (!arena_full && given_up_count < GIVEN_UP_MAX / 2 && spent + cost_us[kind_after(kind)] < budget_us);
	return spent;
}

static void drop_far_tiles(void)
{
	const int keep = (reach_now + 2) * (reach_now + 2);
	int i, j;
	for (i = 0; i < SIDE; ++i)
		for (j = 0; j < SIDE; ++j) {
			Tile *tile = &store->tile[i][j];
			if ((!tile->built && !tile->kept_units) || distance_sq(tile->cx, tile->cz) <= keep) continue;
			give_up_list(tile);
			drop_kept(tile);
		}
}

/* A chunk only makes a difference to the places in the window, so of the others what is known stays. */
static void scan_again(void)
{
	if (scan_work > far_work) far_work = scan_work;
	if (scan_shown > far_shown) far_shown = scan_shown;
	scan_work = scan_shown = 0;
}

void far_land_update(void)
{
	int reach = far_view, slot;
	if (in_nether()) reach = 0;
	if (in_end() && reach > END_FAR_VIEW) reach = END_FAR_VIEW;
	if (reach && !make_store()) reach = 0;
	if (!store) return;
	if (far_dimension != world_dimension || far_seed != world_seed) {
		if (far_dimension >= 0) far_land_forget();
		far_dimension = world_dimension;
		far_seed = world_seed;
	}
	if (reach) reach += FAR_SPARE_RINGS;
	if (reach != reach_now || middle_x != loaded_center_x || middle_z != loaded_center_z) {
		reach_now = reach;
		middle_x = loaded_center_x;
		middle_z = loaded_center_z;
		scan_shown = scan_work = far_shown = far_work = 0;
		arena_full = 0;
		drop_far_tiles();
		/* a chunk the player is near again may change, so it will have to be looked at anew */
		for (slot = 0; slot < chunk_slot_count; ++slot) {
			const WorldChunk *chunk = chunk_slots[slot];
			Tile *tile;
			if (!chunk->valid || at_rim(distance_sq(chunk->chunk_x, chunk->chunk_z))) continue;
			tile = tile_slot(chunk->chunk_x, chunk->chunk_z);
			if (tile_is(tile, chunk->chunk_x, chunk->chunk_z)) tile->fresh = 0;
		}
	}
	/* chunks finish and go, each of which may leave something to do near by */
	if (scan_serial != chunk_stage_serial || ++scan_age >= 60) {
		scan_serial = chunk_stage_serial;
		scan_age = 0;
		scan_again();
	}
}

f32 far_land_clear(void)
{
	f32 clear;
	int i, limit = 0;
	if (!store || !reach_now) return 0.0f;
	clear = (f32)((reach_now - FAR_SPARE_RINGS) * CHUNK_SIZE);
	if (!find_bare()) return clear;
	/* the places go by their distance from the player's chunk, so one a little further down the list may be nearer to the player */
	for (i = scan_shown; i < PLACES; ++i) {
		const s8 *p = store->place[i];
		const int d = p[0] * p[0] + p[1] * p[1];
		f32 dx, dz;
		if (d > reach_now * reach_now) break;
		if (i == scan_shown) limit = (int)((sqrtf((f32)d) + 1.5f) * (sqrtf((f32)d) + 1.5f));
		if (d > limit) break;
		if (shows(middle_x + p[0], middle_z + p[1])) continue;
		dx = fmaxf(fabsf((f32)((middle_x + p[0]) * CHUNK_SIZE + CHUNK_SIZE / 2) - player_x) - CHUNK_SIZE / 2, 0.0f);
		dz = fmaxf(fabsf((f32)((middle_z + p[1]) * CHUNK_SIZE + CHUNK_SIZE / 2) - player_z) - CHUNK_SIZE / 2, 0.0f);
		if (dx * dx + dz * dz < clear * clear) clear = sqrtf(dx * dx + dz * dz);
	}
	return fmaxf(clear, 1.0f); /* 0 is for no distant land at all */
}

/* ---- what hides behind what ---- */

/*
 * Ground stands in the way of the ground behind it. The view is cut into upright strips, and for each strip is kept between which slopes, as seen from the
 * eye, everything is known to end at something solid. The land goes in from near to far: a tile whose strips are shut from its lowest to its highest
 * point shows nowhere, and any other shuts what it covers itself. A tile's ground is closed, so that whatever would pass below its lowest point has met it.
 * Of the chunks it is the outer walls, over the heights at which they are solid from end to end.
 *
 * All of this errs to one side: a strip counts as shut only when all of it is.
 */
#define STRIPS 128
#define STRIP_ONE 256 /* a place among the strips is kept in 256ths of one */
#define STRIP_SLACK 5
#define SLOPE 8192.0f /* and slopes in whole numbers, this many to 1 */
#define SLOPE_SLACK 10 /* more than the GPU rounds the corners by */
#define SLOPE_NONE 0x7FFFFFFF
#define WIDEST_VIEW 2.2f /* a strip may not be wider than a tile, see shut_tile */

static struct { s32 low, high; } shut[STRIPS];
static u32 to_draw[SIDE][SIDE / 32]; /* tiles that may show in this frame */
static f32 strip_scale; /* 256ths of a strip to a sideways slope of 1 */
static f32 eye_height;

/* A corner as the strips see it. */
typedef struct {
	s32 strip;
	f32 inverse; /* 1 / how far ahead it is */
} Sight;

static inline Sight sight(f32 across, f32 ahead)
{
	const f32 inverse = 1.0f / ahead;
	return (Sight){ (s32)(across * inverse * strip_scale + (f32)(STRIPS / 2 * STRIP_ONE)), inverse };
}

static inline int first_strip(s32 at) { return at < 0 ? 0 : at / STRIP_ONE; }
static inline int last_strip(s32 at) { return at >= STRIPS * STRIP_ONE ? STRIPS - 1 : at / STRIP_ONE; }

static f32 lesser(f32 a, f32 b) { return a < b ? a : b; }
static f32 greater(f32 a, f32 b) { return a > b ? a : b; }

/* Everything below a slope. */
static inline void shut_below(int from, int to, s32 high)
{
	for (; from <= to; ++from)
		if (high >= shut[from].low) {
			shut[from].low = -SLOPE_NONE;
			if (high > shut[from].high) shut[from].high = high;
		}
}

/* What lies between two slopes. It joins what is shut already, or takes its place when it lies higher. */
static void shut_strips(int from, int to, s32 low, s32 high)
{
	if (low >= high) return;
	for (; from <= to; ++from) {
		if (low <= shut[from].high && high >= shut[from].low) {
			if (low < shut[from].low) shut[from].low = low;
			if (high > shut[from].high) shut[from].high = high;
		} else if (high > shut[from].high) {
			shut[from].low = low;
			shut[from].high = high;
		}
	}
}

/* Whether the walls of a chunk can be relied on: the search has been through it since it last changed. */
static const WorldChunk *walled_chunk(int cx, int cz)
{
	const WorldChunk *chunk = shown_chunk(cx, cz);
	return chunk && chunk->cave_ready && !chunk->cave_dirty ? chunk : NULL;
}

/*
 * The walls of a chunk towards the eye. Where the next chunk's wall of the same side meets it, the strip that holds the corner is shut by the two of
 * them, once the further one of the two is there.
 */
static void shut_walls(int cx, int cz, int px, int pz, f32 across, f32 ahead, const f32 half[2][2])
{
	const WorldChunk *chunk = walled_chunk(cx, cz), *beside;
	int side, k;
	if (!chunk) return;
	for (side = 0; side < 2; ++side) {
		/* side 0 is the wall across x, 1 that across z */
		const int out = side ? pz : px, along = side ? px : pz, face = side * 2 + (out > 0);
		const f32 near = out > 0 ? -1.0f : 1.0f, first = along > 0 ? -1.0f : 1.0f; /* first is the end nearer to the eye */
		const f32 mid_across = across + near * half[side][0], mid_ahead = ahead + near * half[side][1], *way = half[!side];
		int from, to, low = chunk->wall_low[face], high = chunk->wall_high[face];
		Sight s[3];
		if (!out || low >= high) continue;
		for (k = 0; k < 2; ++k) {
			const f32 step = k ? -first : first;
			if (mid_ahead + step * way[1] < 0.5f) break;
			s[k] = sight(mid_across + step * way[0], mid_ahead + step * way[1]);
		}
		if (k < 2) continue;
		{
			const s32 left = s[0].strip < s[1].strip ? s[0].strip : s[1].strip, right = s[0].strip < s[1].strip ? s[1].strip : s[0].strip;
			const f32 bottom = (f32)low - eye_height, top = (f32)high - eye_height;
			from = left + STRIP_SLACK < 0 ? 0 : (left + STRIP_SLACK + STRIP_ONE - 1) / STRIP_ONE;
			to = right - STRIP_SLACK < STRIP_ONE ? -1 : last_strip(right - STRIP_SLACK - STRIP_ONE);
			shut_strips(from, to, (s32)(greater(bottom * s[0].inverse, bottom * s[1].inverse) * SLOPE) + 1, (s32)(lesser(top * s[0].inverse, top * s[1].inverse) * SLOPE) - 1);
		}
		if (!along || mid_ahead + 3.0f * first * way[1] < 0.5f) continue;
		beside = walled_chunk(cx + (side ? (int)first : 0), cz + (side ? 0 : (int)first));
		if (!beside) continue;
		if (beside->wall_low[face] > low) low = beside->wall_low[face];
		if (beside->wall_high[face] < high) high = beside->wall_high[face];
		if (low >= high) continue;
		s[2] = sight(mid_across + 3.0f * first * way[0], mid_ahead + 3.0f * first * way[1]);
		{
			const s32 left = s[2].strip < s[1].strip ? s[2].strip : s[1].strip, right = s[2].strip < s[1].strip ? s[1].strip : s[2].strip;
			const f32 bottom = (f32)low - eye_height, top = (f32)high - eye_height;
			from = first_strip(s[0].strip - STRIP_SLACK);
			to = last_strip(s[0].strip + STRIP_SLACK);
			if (from * STRIP_ONE < left + STRIP_SLACK) from = first_strip(left + STRIP_SLACK) + 1;
			if ((to + 1) * STRIP_ONE > right - STRIP_SLACK) to = right - STRIP_SLACK < STRIP_ONE ? -1 : last_strip(right - STRIP_SLACK - STRIP_ONE);
			shut_strips(from, to, (s32)(greater(greater(bottom * s[0].inverse, bottom * s[1].inverse), bottom * s[2].inverse) * SLOPE) + 1,
				(s32)(lesser(lesser(top * s[0].inverse, top * s[1].inverse), top * s[2].inverse) * SLOPE) - 1);
		}
	}
}

/* Finds the tiles that can be seen from where the picture is taken, by the view itself with all its bobbing. Returns 0 when that cannot be told. */
static int find_hidden(const ViewFrustum *frustum)
{
	/* the outermost corners of a tile, the one of the lower strips first, by the side of the eye it is on along x and z. Bit 0 is the end of x, bit 1 of z */
	static const u8 outermost[3][3][2] = { { { 2, 1 }, { 3, 1 }, { 3, 0 } }, { { 2, 3 }, { 0, 0 }, { 1, 0 } }, { { 0, 3 }, { 0, 2 }, { 1, 2 } } };
	const f32 limit = (view_fog_end + 1.0f) * 1.27f / CHUNK_SIZE + 1.5f; /* see far_land_draw */
	f32 origin[3], ahead_x, ahead_z, right_x, right_z, length, widest = 0.0f, out_across, out_ahead;
	f32 column[2 * PLACE_REACH + 1][2], row[2 * PLACE_REACH + 1][2], corner[4][2], half[2][2];
	f32 in_x, in_z;
	u8 block_seen[BLOCKS * BLOCKS];
	int i, k, eye_cx, eye_cz, whole, hidden = 0, limit_sq;
	ahead_x = -world_matrix[2][0];
	ahead_z = -world_matrix[2][2];
	length = sqrtf(ahead_x * ahead_x + ahead_z * ahead_z);
	if (length < 0.2f || portal_view() > 0.0f) return 0; /* looking straight up or down there are no strips, and a portal bends them */
	ahead_x /= length;
	ahead_z /= length;
	right_x = -ahead_z;
	right_z = ahead_x;
	for (k = 0; k < 4; ++k) {
		const f32 h = k & 1 ? frustum->tan_h : -frustum->tan_h, v = k & 2 ? frustum->tan_v : -frustum->tan_v;
		const f32 x = h * world_matrix[0][0] + v * world_matrix[1][0] - world_matrix[2][0], z = h * world_matrix[0][2] + v * world_matrix[1][2] - world_matrix[2][2];
		const f32 ahead = x * ahead_x + z * ahead_z;
		if (ahead < 0.15f) return 0;
		widest = greater(widest, fabsf(x * right_x + z * right_z) / ahead);
	}
	widest = widest * 1.001f + 0.002f;
	if (widest > WIDEST_VIEW) return 0;
	strip_scale = (f32)(STRIPS / 2 * STRIP_ONE) / widest;
	for (i = 0; i < 3; ++i) origin[i] = -(world_matrix[0][i] * world_matrix[0][3] + world_matrix[1][i] * world_matrix[1][3] + world_matrix[2][i] * world_matrix[2][3]);
	eye_height = draw_origin[1] + origin[1];
	whole = (int)draw_origin[0] + floor_to_int(origin[0]);
	eye_cx = chunk_coordinate(whole);
	in_x = (f32)((int)draw_origin[0] - eye_cx * CHUNK_SIZE) + origin[0];
	whole = (int)draw_origin[2] + floor_to_int(origin[2]);
	eye_cz = chunk_coordinate(whole);
	in_z = (f32)((int)draw_origin[2] - eye_cz * CHUNK_SIZE) + origin[2];
	if (abs(eye_cx - middle_x) > 1 || abs(eye_cz - middle_z) > 1) return 0;
	if (is_opaque(block_at((int)draw_origin[0] + floor_to_int(origin[0]), floor_to_int(eye_height), whole))) return 0; /* from within a block one sees out of it, and into the hills */
	for (i = -PLACE_REACH; i <= PLACE_REACH; ++i) {
		const f32 x = (f32)(i * CHUNK_SIZE + CHUNK_SIZE / 2) - in_x, z = (f32)(i * CHUNK_SIZE + CHUNK_SIZE / 2) - in_z;
		column[i + PLACE_REACH][0] = x * right_x;
		column[i + PLACE_REACH][1] = x * ahead_x;
		row[i + PLACE_REACH][0] = z * right_z;
		row[i + PLACE_REACH][1] = z * ahead_z;
	}
	half[0][0] = right_x * (CHUNK_SIZE / 2);
	half[0][1] = ahead_x * (CHUNK_SIZE / 2);
	half[1][0] = right_z * (CHUNK_SIZE / 2);
	half[1][1] = ahead_z * (CHUNK_SIZE / 2);
	for (k = 0; k < 4; ++k) {
		corner[k][0] = (k & 1 ? half[0][0] : -half[0][0]) + (k & 2 ? half[1][0] : -half[1][0]);
		corner[k][1] = (k & 1 ? half[0][1] : -half[0][1]) + (k & 2 ? half[1][1] : -half[1][1]);
	}
	out_across = fabsf(half[0][0]) + fabsf(half[1][0]);
	out_ahead = fabsf(half[0][1]) + fabsf(half[1][1]);
	/* most of the circle is behind the eye or beside the view, sixteen places at a time */
	for (i = 0; i < BLOCKS; ++i)
		for (k = 0; k < BLOCKS; ++k) {
			const f32 x = (f32)((i * 4 - PLACE_REACH + 1) * CHUNK_SIZE) - in_x, z = (f32)((k * 4 - PLACE_REACH + 1) * CHUNK_SIZE) - in_z;
			block_seen[i * BLOCKS + k] = fabsf(x * right_x + z * right_z) - 4.0f * out_across <= widest * (x * ahead_x + z * ahead_z + 4.0f * out_ahead);
		}
	for (i = 0; i < STRIPS; ++i) shut[i].low = shut[i].high = -SLOPE_NONE;
	memset(to_draw, 0, sizeof to_draw);
	limit_sq = (int)(limit * limit);
	/* nearest first, by whole places: on its way out a line of sight only ever goes from a place to one that is further */
	for (i = 0; i < PLACES; ++i) {
		int px, pz, cx, cz, from, to, inner_from, inner_to;
		const Brief *b;
		const u8 *ends;
		f32 across, ahead, nearest, furthest, up;
		Sight left, right;
		s32 high;
		if (!block_seen[store->place_block[i]]) continue;
		px = store->place[i][0];
		pz = store->place[i][1];
		across = column[px + PLACE_REACH][0] + row[pz + PLACE_REACH][0];
		ahead = column[px + PLACE_REACH][1] + row[pz + PLACE_REACH][1];
		if (fabsf(across) - out_across > widest * (ahead + out_ahead)) continue; /* and all that is behind the eye */
		if (px * px + pz * pz > limit_sq) break;
		cx = eye_cx + px;
		cz = eye_cz + pz;
		b = brief_slot(cx, cz);
		if (b->low == REAL) {
			shut_walls(cx, cz, px, pz, across, ahead, half);
			continue;
		}
		if (!b->high) continue; /* a tile that draws nothing has no ground either */
		if (i == 0 || ahead - out_ahead < 1.0f) {
			to_draw[cx & (SIDE - 1)][(cz & (SIDE - 1)) >> 5] |= 1u << (cz & 31);
			continue;
		}
		ends = outermost[(px > 0) - (px < 0) + 1][(pz > 0) - (pz < 0) + 1];
		left = sight(across + corner[ends[0]][0], ahead + corner[ends[0]][1]);
		right = sight(across + corner[ends[1]][0], ahead + corner[ends[1]][1]);
		from = first_strip(left.strip - STRIP_SLACK);
		to = last_strip(right.strip + STRIP_SLACK);
		nearest = 1.0f / (ahead - out_ahead);
		furthest = 1.0f / (ahead + out_ahead);
		up = (f32)b->high - eye_height;
		high = (s32)(up * (up > 0.0f ? nearest : furthest) * SLOPE) + SLOPE_SLACK;
		for (k = from; k <= to && shut[k].high >= high; ++k) {}
		if (k > to) {
			s32 low;
			up = (f32)(b->around > b->low ? b->around : b->low) - eye_height;
			low = (s32)(up * (up < 0.0f ? nearest : furthest) * SLOPE) - SLOPE_SLACK;
			for (k = from; k <= to && shut[k].low <= low; ++k) {}
			if (k > to) {
				++hidden;
				continue;
			}
		}
		to_draw[cx & (SIDE - 1)][(cz & (SIDE - 1)) >> 5] |= 1u << (cz & 31);
		++debug_far_tiles;
		if (!b->floor) continue;
		/*
		 * On the way to a place between the outermost corners everything crosses the line that joins them, and it lies in the tile. A strip that also
		 * holds a corner sees past it, less than a tile to the side: there the ground is one of the eight round it.
		 */
		inner_from = left.strip + STRIP_SLACK < 0 ? 0 : (left.strip + STRIP_SLACK + STRIP_ONE - 1) / STRIP_ONE;
		inner_to = right.strip - STRIP_SLACK < STRIP_ONE ? -1 : last_strip(right.strip - STRIP_SLACK - STRIP_ONE);
		up = (f32)b->floor - eye_height;
		high = (s32)(lesser(up * left.inverse, up * right.inverse) * SLOPE) - 1;
		if (b->around == b->floor) {
			shut_below(from, to, high);
			continue;
		}
		shut_below(inner_from, inner_to, high);
		if (!b->around) continue;
		up = (f32)b->around - eye_height;
		high = (s32)(lesser(up * left.inverse, up * right.inverse) * SLOPE) - 1;
		if (inner_from > inner_to) shut_below(from, to, high);
		else {
			shut_below(from, inner_from > to ? to : inner_from - 1, high);
			shut_below(inner_to + 1, to, high);
		}
	}
	debug_far_hidden = (u32)hidden;
	return 1;
}

/* ---- drawing ---- */

/* What the tiles of a row along x or along z have in common, for one frame. */
typedef struct {
	f32 away_sq; /* the square of how far the player is from them that way */
	u32 parts; /* the walls that can face the player, a bit each. The camera may be some blocks off. */
	f32 inside[4]; /* their part of how far within each side of the view a tile reaches */
} FarRow;
#define SIDE_SLACK 8.0f

static void find_rows(const ViewFrustum *frustum, FarRow rows[2][SIDE], int first_x, int first_z, int count)
{
	int k, i, side;
	for (k = 0; k < 2; ++k) {
		const f32 eye = k ? player_z : player_x;
		const int first = k ? first_z : first_x;
		for (i = first; i < first + count; ++i) {
			FarRow *row = &rows[k][i & (SIDE - 1)];
			const f32 at = (f32)(i * CHUNK_SIZE);
			f32 away = fabsf(at + CHUNK_SIZE / 2 - eye) - CHUNK_SIZE / 2;
			if (away < 0.0f) away = 0.0f;
			row->away_sq = away * away;
			if (k) row->parts = 1u | (u32)(eye > at - SIDE_SLACK) << 1 | (u32)(eye < at + CHUNK_SIZE + SIDE_SLACK) << 2;
			else row->parts = 1u | (u32)(eye < at + CHUNK_SIZE + SIDE_SLACK) << 3 | (u32)(eye > at - SIDE_SLACK) << 4;
			for (side = 0; side < 4; ++side) {
				const f32 n = frustum->plane[side][k * 2];
				row->inside[side] = n * ((n > 0.0f ? at + CHUNK_SIZE : at) - eye);
			}
		}
	}
}

/* box_planes for a tile, against the sides of the view its group is not well inside of. */
static int tile_outside(const ViewFrustum *frustum, u32 sides, const FarRow *across, const FarRow *along, const Brief *b)
{
	for (; sides; sides &= sides - 1) {
		const int side = __builtin_ctz(sides);
		const f32 up = frustum->plane[side][1];
		if (across->inside[side] + along->inside[side] + up * ((f32)(up > 0.0f ? b->high : b->low) - player_y) < -0.01f) return 1;
	}
	return 0;
}

static void setup_far_pipeline(void)
{
	/* the light of the open: the sky's at its full, by the hour, over what there is without any. In the End it is the End's own, see update_daylight */
	const int sky = light_curve_lut[has_sky() ? 15 : 0], none = light_curve_lut[0] + (effect_amp(FX_NIGHT_VISION) >= 0 ? 128 : 0);
	const int r = sky * frame_daylight_color.r / 255 + none, g = sky * frame_daylight_color.g / 255 + none, b = sky * frame_daylight_color.b / 255 + none;
	setup_color_pipeline();
	GX_SetVtxAttrFmt(GX_VTXFMT6, GX_VA_POS, GX_POS_XYZ, GX_U8, 1);
	GX_SetVtxAttrFmt(GX_VTXFMT6, GX_VA_CLR0, GX_CLR_RGB, GX_RGB565, 0);
	GX_SetTevKColor(GX_KCOLOR2, (GXColor){ (u8)(r > 255 ? 255 : r), (u8)(g > 255 ? 255 : g), (u8)(b > 255 ? 255 : b), 255 });
	GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K2);
	GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_RASC, GX_CC_KONST, GX_CC_ZERO);
	GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetZCompLoc(GX_TRUE);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	/*
	 * Both sides are drawn. Quads of many sizes meet along these edges, and where a corner of one lies on the side of another the GPU leaves a pixel
	 * out now and then. The land is closed, so behind such a hole there is the inside of its other face, of much the same colour, and not the sky.
	 */
	GX_SetCullMode(GX_CULL_NONE);
	set_world_fog(0);
}

#define HIDDEN_WORTH 8 /* looking for what is hidden pays when it is one tile in this many */
#define HIDDEN_REST 8 /* frames before it is tried again when it was less */

/* Drawn after the chunks, whose depth hides what lies behind them, and before the sky. Sixteen tiles share a matrix.
 * The nearest go first, square after square round the player, so that what they hide costs the GPU next to nothing. */
void far_land_draw(const ViewFrustum *frustum)
{
	static int rest;
	const int mid_x = middle_x >> 2, mid_z = middle_z >> 2, rings = (reach_now + 3) / 4;
	const f32 past = view_fog_end + 1.0f, last = (f32)((reach_now - FAR_SPARE_RINGS + 1) * CHUNK_SIZE), past_sq = fminf(past * past * 1.6f, last * last); /* last: the spare ring is not to be looked at */
	FarRow rows[2][SIDE];
	int gx, gz, i, part, ring, ready = 0;
	debug_far_tiles = debug_far_kb = debug_far_hidden = 0;
	if (!store || !reach_now || frame_underwater || frame_in_lava || arena_shut) return;
	brief_chunks();
	if (rest > 0) --rest;
	else if (!find_hidden(frustum) || debug_far_hidden * HIDDEN_WORTH < debug_far_tiles) rest = HIDDEN_REST;
	if (rest) memset(to_draw, 0xFF, sizeof to_draw);
	debug_far_tiles = 0;
	find_rows(frustum, rows, (mid_x - rings) * 4, (mid_z - rings) * 4, (2 * rings + 1) * 4 < SIDE ? (2 * rings + 1) * 4 : SIDE);
	for (ring = 0; ring <= rings; ++ring)
	for (gx = mid_x - ring; gx <= mid_x + ring; ++gx)
		for (gz = mid_z - ring; gz <= mid_z + ring; gz += abs(gx - mid_x) == ring || !ring ? 1 : ring * 2) {
			const int far_x = gx < mid_x ? 3 : 0, far_z = gz < mid_z ? 3 : 0; /* the tile to begin with, on the player's side */
			const f32 x0 = (f32)(gx * 4 * CHUNK_SIZE), z0 = (f32)(gz * 4 * CHUNK_SIZE);
			const int column = gx * 4 & (SIDE - 1), shift = gz * 4 & 31, word = (gz * 4 & (SIDE - 1)) >> 5;
			int loaded = 0;
			u32 planes;
			if (!((to_draw[column][word] | to_draw[column + 1][word] | to_draw[column + 2][word] | to_draw[column + 3][word]) >> shift & 15u)) continue;
			planes = box_planes(frustum, VIEW_SIDES, x0, x0 + 4 * CHUNK_SIZE, 0.0f, (f32)CHUNK_HEIGHT, z0, z0 + 4 * CHUNK_SIZE);
			if (planes == VIEW_OUTSIDE) continue;
			for (i = 0; i < 16; ++i) {
				const int cx = gx * 4 + ((i & 3) ^ far_x), cz = gz * 4 + ((i >> 2) ^ far_z);
				const Brief *b = brief_slot(cx, cz);
				const FarRow *across, *along;
				const Tile *tile;
				u8 *list;
				u32 seen, run;
				if (!b->high || !(to_draw[cx & (SIDE - 1)][word] >> (cz & 31) & 1u)) continue;
				across = &rows[0][cx & (SIDE - 1)];
				along = &rows[1][cz & (SIDE - 1)];
				if (across->away_sq + along->away_sq > past_sq) continue; /* fog counts no height, so looking up or down it takes what is at the edge of the view for nearer than it is */
				if (tile_outside(frustum, planes, across, along, b)) continue;
				tile = tile_slot(cx, cz);
				if (!ready) {
					setup_far_pipeline();
					ready = 1;
				}
				if (!loaded) {
					load_corner_matrix(x0, z0);
					loaded = 1;
				}
				list = store->arena + tile->list * UNIT;
				seen = across->parts | along->parts;
				/* parts that follow each other go out as one */
				for (part = 0, run = 0; part < PARTS; ++part) {
					const u32 bytes = tile->part[part] * 32u;
					if (seen >> part & 1u) {
						run += bytes;
						continue;
					}
					if (run) GX_CallDispList(list, run);
					debug_far_kb += run;
					list += run + bytes;
					run = 0;
				}
				if (run) GX_CallDispList(list, run);
				debug_far_kb += run;
				++debug_far_tiles;
			}
		}
	debug_far_kb /= 1024u;
}
