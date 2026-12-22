#include "caves.h"
#include "blocks.h"
#include "state.h"
#include "world.h"

/*
 * Cave culling. Each chunk is cut into CAVE_BANDS height bands. cave_update_step flood fills the air of a band into groups
 * and records, per face, which band faces that face's groups touch (cave_conn). cave_update_visibility walks bands from the
 * eye through those links. A band is skipped only when no chain of air reaches it. Every link is an over-estimate, so no
 * band that air can show is dropped.
 *
 * Open by default: a chunk not yet searched, or changed since its last search, passes every face. Unloaded chunks are closed,
 * since they lie past the fog.
 */

#define CAVE_ALL_FACES 0x3Fu
#define CAVE_BAND_CELLS (CHUNK_SIZE * CAVE_BAND_HEIGHT * CHUNK_SIZE)
#define CAVE_NODES (CHUNK_SLOT_COUNT * CAVE_BANDS)
/* A node is queued again only for faces it has not been entered through yet, so each node is queued at most 6 times. */
#define CAVE_QUEUE_SIZE (CAVE_NODES * 6 + 1)

/* Faces in mesh_face_group order: top, bottom, +z, -z, -x, +x. Opposite faces are face and face ^ 1. Columns are x, y, z steps. */
static const int face_step[6][3] = { {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {-1, 0, 0}, {1, 0, 0} };

/* Flood fill scratch. Air is kept as rows of bits: bit z of row x * CHUNK_SIZE + y, y local to the band. */
#define BAND_ROWS (CHUNK_SIZE * CAVE_BAND_HEIGHT)
static u16 band_open[BAND_ROWS]; /* air no group has claimed yet */
static u16 band_pending[BAND_ROWS]; /* cells reached but not expanded; nonzero means the row is on the stack */
static u8 band_stack[BAND_ROWS];
_Static_assert(CHUNK_SLOT_COUNT <= 127, "slots fit the s8 table of neighbours");
_Static_assert(CHUNK_SIZE == 16 && CAVE_BAND_HEIGHT == 16, "rows are u16 and a row index is a u8");

/* What the search asks about a block, one byte per id. Wall bits follow wall_block_face. */
#define CLASS_OPAQUE 1u
#define CLASS_TOP 2u
#define CLASS_WALL(face) (4u << (face))
static u8 block_class[256];
static int block_class_ready;

/* Search state, rebuilt by every cave_update_visibility. */
static u8 cave_visible[CHUNK_SLOT_COUNT];
static u8 cave_entered[CHUNK_SLOT_COUNT][CAVE_BANDS]; /* faces each band has been entered through */
static u8 cave_pending[CHUNK_SLOT_COUNT][CAVE_BANDS]; /* entries not yet expanded; nonzero means the node is queued */
static u16 cave_queue[CAVE_QUEUE_SIZE];
static u32 cave_tail;

/* Bits of one row of 16 blocks along z that are not opaque. Most rows hold one kind of block, which one compare of words settles. */
static u32 open_row(const u8 *blocks)
{
	const u32 *w = (const u32 *)blocks;
	u32 first = w[0], bits = 0;
	int z;
	if (first == w[1] && first == w[2] && first == w[3] && first == ((first << 8) | (first >> 24))) return (block_class[first & 255u] & CLASS_OPAQUE) ? 0 : 0xFFFFu;
	for (z = CHUNK_SIZE - 1; z >= 0; --z) bits = (bits << 1) | ((block_class[blocks[z]] & CLASS_OPAQUE) ^ CLASS_OPAQUE);
	return bits;
}

/* Every bit of open joined to a bit of seed by a run of set bits. */
static u32 fill_row(u32 seed, u32 open)
{
	u32 up = seed, down = seed, p = open;
	up |= p & (up << 1); p &= p << 1;
	up |= p & (up << 2); p &= p << 2;
	up |= p & (up << 4); p &= p << 4;
	up |= p & (up << 8);
	p = open;
	down |= p & (down >> 1); p &= p >> 1;
	down |= p & (down >> 2); p &= p >> 2;
	down |= p & (down >> 4); p &= p >> 4;
	down |= p & (down >> 8);
	return up | down;
}

static int band_reach(int row, u32 cells, int sp)
{
	cells &= band_open[row];
	if (!cells) return sp;
	if (!band_pending[row]) band_stack[sp++] = (u8)row;
	band_pending[row] |= (u16)cells;
	return sp;
}

/* Flood fills one band, a row of cells at a time. conn[face] gets the faces of every group that touches face. */
static void flood_band(const WorldChunk *chunk, int band, u8 conn[6])
{
	const int base_y = band * CAVE_BAND_HEIGHT;
	u32 any = 0, all = 0xFFFFu;
	int x, y, start, face;
	for (x = 0; x < CHUNK_SIZE; ++x)
		for (y = 0; y < CAVE_BAND_HEIGHT; ++y) {
			u32 open = open_row(chunk->blocks[x][base_y + y]);
			band_open[x * CHUNK_SIZE + y] = (u16)open;
			any |= open;
			all &= open;
		}
	memset(conn, any && all == 0xFFFFu ? CAVE_ALL_FACES : 0, 6);
	if (!any || all == 0xFFFFu) return;
	for (start = 0; start < BAND_ROWS; ++start)
		while (band_open[start]) {
			u32 faces = 0;
			int sp = band_reach(start, band_open[start] & (0u - band_open[start]), 0);
			while (sp) {
				int row = band_stack[--sp];
				u32 cells = fill_row(band_pending[row], band_open[row]);
				band_pending[row] = 0;
				band_open[row] ^= (u16)cells;
				x = row / CHUNK_SIZE;
				y = row % CHUNK_SIZE;
				/* where the row leaves the band, the group touches that face */
				if (cells & 0x8000u) faces |= 1u << 2;
				if (cells & 1u) faces |= 1u << 3;
				if (y == CAVE_BAND_HEIGHT - 1) faces |= 1u << 0; else sp = band_reach(row + 1, cells, sp);
				if (y == 0) faces |= 1u << 1; else sp = band_reach(row - 1, cells, sp);
				if (x == 0) faces |= 1u << 4; else sp = band_reach(row - CHUNK_SIZE, cells, sp);
				if (x == CHUNK_SIZE - 1) faces |= 1u << 5; else sp = band_reach(row + CHUNK_SIZE, cells, sp);
			}
			for (face = 0; face < 6; ++face)
				if (faces & (1u << face)) conn[face] |= (u8)faces;
		}
}

/* Outer wall face: 0 is +x, 1 is -x, 2 is +z, 3 is -z. The block face it shows is wall_block_face[face]. */
static const u8 wall_block_face[4] = { 5, 4, 2, 3 };

/* Block of an outer wall at column i and height y. i runs along the wall. */
static int wall_block(const WorldChunk *chunk, int face, int i, int y)
{
	switch (face) {
	case 0: return chunk->blocks[CHUNK_SIZE - 1][y][i];
	case 1: return chunk->blocks[0][y][i];
	case 2: return chunk->blocks[i][y][CHUNK_SIZE - 1];
	default: return chunk->blocks[i][y][0];
	}
}

/* Solid with an opaque layer on the face toward the outside. Alpha-tested faces such as leaves have holes and never occlude. */
static int wall_solid(int block, int face)
{
	return is_opaque(block) && !is_partial(block) && !((block_def(block)->skip_opaque >> wall_block_face[face]) & 1u);
}

/* Extends each outer wall column's solid run from y = 0 through this band. A run that stops early stays fixed. */
static void wall_scan_band(WorldChunk *chunk, int band)
{
	const int base_y = band * CAVE_BAND_HEIGHT;
	int face, i, y;
	if (band == 0) memset(chunk->wall_top, 0, sizeof(chunk->wall_top));
	for (face = 0; face < 4; ++face)
		for (i = 0; i < CHUNK_SIZE; ++i) {
			if (chunk->wall_top[face][i] != base_y) continue;
			y = base_y;
			while (y < base_y + CAVE_BAND_HEIGHT && (block_class[wall_block(chunk, face, i, y)] & CLASS_WALL(face))) ++y;
			chunk->wall_top[face][i] = (u8)y;
		}
}

/* Top faces are face 0 (+y). Solid with an opaque top, so a whole layer of them hides what lies beneath. */
static int top_solid(int block)
{
	return is_opaque(block) && !is_partial(block) && !((block_def(block)->skip_opaque >> 0) & 1u);
}

/* Records the highest layer of this band that is solid across the whole chunk. Bands run upward, so later bands overwrite. */
static void sheet_scan_band(WorldChunk *chunk, int band)
{
	const int base_y = band * CAVE_BAND_HEIGHT;
	int x, y, z;
	if (band == 0) chunk->sheet_top = 0;
	for (y = base_y + CAVE_BAND_HEIGHT - 1; y >= base_y; --y) {
		int full = 1;
		for (x = 0; x < CHUNK_SIZE && full; ++x)
			for (z = 0; z < CHUNK_SIZE && full; ++z)
				if (!(block_class[chunk->blocks[x][y][z]] & CLASS_TOP)) full = 0;
		if (full) {
			chunk->sheet_top = (u8)(y + 1);
			break;
		}
	}
}

static void init_block_class(void)
{
	int block, face;
	for (block = 0; block < 256; ++block) {
		block_class[block] = (u8)((is_opaque(block) ? CLASS_OPAQUE : 0u) | (top_solid(block) ? CLASS_TOP : 0u));
		for (face = 0; face < 4; ++face)
			if (wall_solid(block, face)) block_class[block] |= (u8)CLASS_WALL(face);
	}
	block_class_ready = 1;
}

/* Lowest column of each outer wall, which is as high as the wall hides anything. Read every frame by the occluder pass. */
static void store_wall_min(WorldChunk *chunk)
{
	int face, i;
	for (face = 0; face < 4; ++face) {
		u8 low = CHUNK_HEIGHT;
		for (i = 0; i < CHUNK_SIZE; ++i)
			if (chunk->wall_top[face][i] < low) low = chunk->wall_top[face][i];
		chunk->wall_min[face] = low;
	}
}

/* Counts changes to what the visibility walk reads from the chunks, so an unchanged walk is not repeated. */
static u32 cave_version;

/* Blocks of the chunk changed, so air may have opened or closed. Its bands are searched again. Light changes do not matter here. */
void cave_mark_dirty(WorldChunk *chunk)
{
	chunk->cave_dirty = 1;
	chunk->cave_band = 0;
	++cave_version;
}

/*
 * Searches the next band of the chunk's air. Returns 1 while bands remain. The chunk stays open to the visibility walk
 * until the last band clears cave_dirty, so a half-searched chunk never drops a band.
 */
int cave_update_step(WorldChunk *chunk)
{
	int band = chunk->cave_band;
	if (!block_class_ready) init_block_class();
	wall_scan_band(chunk, band);
	sheet_scan_band(chunk, band);
	flood_band(chunk, band, chunk->cave_conn[band]);
	if (++band < CAVE_BANDS) {
		chunk->cave_band = (u8)band;
		return 1;
	}
	chunk->cave_band = 0;
	store_wall_min(chunk);
	chunk->cave_dirty = 0;
	chunk->cave_ready = 1;
	++cave_version;
	return 0;
}

/* Slots beside each slot for faces 2 to 5, -1 where nothing is loaded. Loading and unloading both move chunk_stage_serial. */
static s8 cave_beside[CHUNK_SLOT_COUNT][4];
static u32 cave_beside_serial;
static int cave_beside_ready;

static void find_beside(void)
{
	int slot, side;
	if (cave_beside_ready && cave_beside_serial == chunk_stage_serial) return;
	for (slot = 0; slot < CHUNK_SLOT_COUNT; ++slot) {
		if (!world_chunks[slot].valid) continue;
		for (side = 0; side < 4; ++side) {
			const WorldChunk *near = find_loaded_chunk(world_chunks[slot].chunk_x + face_step[side + 2][0], world_chunks[slot].chunk_z + face_step[side + 2][2]);
			cave_beside[slot][side] = (s8)(near ? near - world_chunks : -1);
		}
	}
	cave_beside_serial = chunk_stage_serial;
	cave_beside_ready = 1;
}

/* Marks a band as reached through the given entry faces, and queues it for expansion if it has new ones. */
static void visit_band(int slot, int band, u8 faces)
{
	u8 fresh = (u8)(faces & (u8)~cave_entered[slot][band]);
	if (!fresh) return;
	cave_entered[slot][band] |= fresh;
	cave_visible[slot] |= (u8)(1u << band);
	if (!cave_pending[slot][band]) cave_queue[cave_tail++] = (u16)(slot * CAVE_BANDS + band);
	cave_pending[slot][band] |= fresh;
}

/* Faces the search may leave a band through. The start band and unsearched or changed chunks are open. */
static u8 band_exits(const WorldChunk *chunk, int band, u8 entries, int open)
{
	u8 exits = 0;
	int face;
	if (open || !chunk->cave_ready || chunk->cave_dirty) return CAVE_ALL_FACES;
	for (face = 0; face < 6; ++face)
		if (entries & (1u << face)) exits |= chunk->cave_conn[band][face];
	return exits;
}

void cave_update_visibility(f32 eye_x, f32 eye_y, f32 eye_z)
{
	const int cx = chunk_coordinate(floor_to_int(eye_x)), cz = chunk_coordinate(floor_to_int(eye_z));
	int by = floor_to_int(eye_y), start_band, start_slot, head = 0, slot;
	WorldChunk *start;
	int start_node;
	static int last_node = -1;
	static u32 last_version, last_serial;
	start = find_loaded_chunk(cx, cz);
	start_band = by < 0 ? 0 : by / CAVE_BAND_HEIGHT;
	if (start_band >= CAVE_BANDS) start_band = CAVE_BANDS - 1;
	start_node = start ? (int)(start - world_chunks) * CAVE_BANDS + start_band : -1;
	/* The walk depends on nothing but the band the eye is in and the chunks, so it is kept until one of them changes. */
	if (start && start_node == last_node && last_version == cave_version && last_serial == chunk_stage_serial) return;
	last_node = start_node;
	last_version = cave_version;
	last_serial = chunk_stage_serial;
	memset(cave_visible, 0, sizeof(cave_visible));
	memset(cave_entered, 0, sizeof(cave_entered));
	memset(cave_pending, 0, sizeof(cave_pending));
	cave_tail = 0;
	if (!start) {
		/* The eye is not in a loaded chunk: draw everything that is loaded. */
		for (slot = 0; slot < CHUNK_SLOT_COUNT; ++slot)
			cave_visible[slot] = world_chunks[slot].valid ? 0xFFu : 0u;
		return;
	}
	start_slot = (int)(start - world_chunks);
	find_beside();
	visit_band(start_slot, start_band, CAVE_ALL_FACES);
	while (head < (int)cave_tail) {
		int node = cave_queue[head++];
		int nslot = node / CAVE_BANDS, band = node % CAVE_BANDS, face;
		const WorldChunk *here = &world_chunks[nslot];
		u8 entries = cave_pending[nslot][band];
		u8 exits;
		cave_pending[nslot][band] = 0;
		exits = band_exits(here, band, entries, node == start_node);
		for (face = 0; face < 6; ++face) {
			int nband = band + face_step[face][1], neighbour;
			if (!(exits & (1u << face)) || nband < 0 || nband >= CAVE_BANDS) continue;
			neighbour = face < 2 ? nslot : cave_beside[nslot][face - 2];
			if (neighbour < 0) continue; /* unloaded: past the fog */
			visit_band(neighbour, nband, (u8)(1u << (face ^ 1)));
		}
	}
}

u8 cave_visible_bands(int slot)
{
	return cave_visible[slot];
}
