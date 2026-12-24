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
 * Open by default: a chunk not loaded, not yet searched, or changed since its last search passes every face.
 */

#define CAVE_ALL_FACES 0x3Fu
#define CAVE_BAND_CELLS (CHUNK_SIZE * CAVE_BAND_HEIGHT * CHUNK_SIZE)

/* Faces are in mesh_face_group order: top, bottom, +z, -z, -x, +x. Opposite faces are face and face ^ 1. */

/* Flood fill scratch. Air is kept as rows of bits: bit z of row x * CHUNK_SIZE + y, y local to the band. */
#define BAND_ROWS (CHUNK_SIZE * CAVE_BAND_HEIGHT)
static u16 band_open[BAND_ROWS]; /* air no group has claimed yet */
static u16 band_pending[BAND_ROWS]; /* cells reached but not expanded; nonzero means the row is on the stack */
static u8 band_stack[BAND_ROWS];
_Static_assert(CHUNK_SLOT_COUNT <= 32767, "slots fit walk_slot");
_Static_assert(CHUNK_SIZE == 16 && CAVE_BAND_HEIGHT == 16, "rows are u16 and a row index is a u8");

/* What the search asks about a block, one byte per id. Wall bits follow wall_block_face. */
#define CLASS_OPAQUE 1u
#define CLASS_TOP 2u
#define CLASS_WALL(face) (4u << (face))
static u8 block_class[256];
static int block_class_ready;

/* Bands of each slot in sight, rebuilt by cave_update_visibility. */
static u8 cave_visible[CHUNK_SLOT_COUNT];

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

#define WALL_BROKEN 255u
#define WALL_RUN 4 /* fewer rows than this hide nothing worth a test */

/* Whether an outer wall is solid all along at a height. */
static int wall_row(const WorldChunk *chunk, int face, int y)
{
	int i;
	if (face < 2) {
		const u32 *w = (const u32 *)chunk->blocks[face ? 0 : CHUNK_SIZE - 1][y];
		if (w[0] == w[1] && w[0] == w[2] && w[0] == w[3] && w[0] == ((w[0] << 8) | (w[0] >> 24))) return block_class[w[0] & 255u] & CLASS_WALL(face);
	}
	for (i = 0; i < CHUNK_SIZE; ++i)
		if (!(block_class[wall_block(chunk, face, i, y)] & CLASS_WALL(face))) return 0;
	return 1;
}

/* Finds the highest rows of each wall that are solid from end to end, a band after the other. */
static void wall_rows_band(WorldChunk *chunk, int band)
{
	const int base_y = band * CAVE_BAND_HEIGHT;
	int face, y;
	if (band == 0) {
		memset(chunk->wall_low, 0, sizeof(chunk->wall_low));
		memset(chunk->wall_high, 0, sizeof(chunk->wall_high));
		memset(chunk->wall_from, WALL_BROKEN, sizeof(chunk->wall_from));
	}
	for (face = 0; face < 4; ++face)
		for (y = base_y; y < base_y + CAVE_BAND_HEIGHT; ++y) {
			if (wall_row(chunk, face, y)) {
				if (chunk->wall_from[face] == WALL_BROKEN) chunk->wall_from[face] = (u8)y;
				if (y + 1 - chunk->wall_from[face] < WALL_RUN) continue;
				chunk->wall_low[face] = chunk->wall_from[face];
				chunk->wall_high[face] = (u8)(y + 1);
			} else chunk->wall_from[face] = WALL_BROKEN;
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
	for (int cell = 0; cell < 256; ++cell) {
		block = cell_block(cell);
		block_class[cell] = (u8)((is_opaque(block) ? CLASS_OPAQUE : 0u) | (top_solid(block) ? CLASS_TOP : 0u));
		for (face = 0; face < 4; ++face)
			if (wall_solid(block, face)) block_class[cell] |= (u8)CLASS_WALL(face);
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

/* Turns the links of all bands about, so that the visibility walk takes a whole column at once. */
static void store_through(WorldChunk *chunk)
{
	int band, in, out;
	memset(chunk->cave_through, 0, sizeof chunk->cave_through);
	for (band = 0; band < CAVE_BANDS; ++band)
		for (in = 0; in < 6; ++in)
			for (out = 0; out < 6; ++out)
				if (chunk->cave_conn[band][in] >> out & 1) chunk->cave_through[in][out >> 2] |= 1u << (band + (out & 3) * 8);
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
	wall_rows_band(chunk, band);
	sheet_scan_band(chunk, band);
	flood_band(chunk, band, chunk->cave_conn[band]);
	if (++band < CAVE_BANDS) {
		chunk->cave_band = (u8)band;
		return 1;
	}
	chunk->cave_band = 0;
	store_wall_min(chunk);
	store_through(chunk);
	chunk->cave_dirty = 0;
	chunk->cave_ready = 1;
	++cave_version;
	return 0;
}

/*
 * The search works on a square of chunk columns around the eye, loaded or not. Sight runs in straight lines, so along each axis it only
 * ever moves away from the band the eye is in: the search never steps back toward it. And whatever lies on the way to something in
 * view is in view itself, so it never leaves the view either. Both rules only drop bands that no line of sight can reach, such as
 * caves that join the open air somewhere behind a hill. A column that is not loaded lets everything through.
 * All bands of a column are followed together, a bit each.
 */
#define WALK_REACH (VIEW_RADIUS_MAX + 1)
#define WALK_SIDE (2 * WALK_REACH + 1)
#define WALK_COLUMNS (WALK_SIDE * WALK_SIDE)
#define WALK_PAD 4.0f /* blocks the view is widened by for bands passed through: the camera bobs and tilts a little off the eye */
#define WALK_VIEW_UNKNOWN 0x100u
#define WALK_EYE_SWAY 0.5f /* the camera may sit on the other side of a border this near, so the search may start from there too */

static s16 walk_slot[WALK_COLUMNS]; /* slot of each column, -1 while not loaded */
static u16 walk_view[WALK_COLUMNS]; /* bands of the column in view, WALK_VIEW_UNKNOWN until asked */
static u8 walk_entered[WALK_COLUMNS][6]; /* bands of the column that have been entered, by the face it was through */
static u8 walk_queued[WALK_COLUMNS];
static u16 walk_queue[512]; /* columns with entries that have not been followed. It goes round, and a column is in it once at most */
static u32 walk_tail;
_Static_assert(WALK_COLUMNS <= 512 && CAVE_BANDS == 8, "the queue has room, and the bands of a column are a byte");

/* Loading and unloading both move chunk_stage_serial. */
static void find_walk_slots(int cx, int cz)
{
	static int last_cx, last_cz, ready;
	static u32 last_serial;
	int dx, dz, i = 0;
	if (ready && last_cx == cx && last_cz == cz && last_serial == chunk_stage_serial) return;
	for (dx = -WALK_REACH; dx <= WALK_REACH; ++dx)
		for (dz = -WALK_REACH; dz <= WALK_REACH; ++dz) {
			const WorldChunk *chunk = find_loaded_chunk(cx + dx, cz + dz);
			walk_slot[i++] = (s16)(chunk ? chunk->slot : -1);
		}
	last_cx = cx;
	last_cz = cz;
	last_serial = chunk_stage_serial;
	ready = 1;
}

/* Marks bands of a column as reached through a face, and queues it if any of them is new. */
static inline void enter_column(int column, int face, u32 bands)
{
	if (!(bands & ~(u32)walk_entered[column][face])) return;
	walk_entered[column][face] |= (u8)bands;
	if (walk_queued[column]) return;
	walk_queued[column] = 1;
	walk_queue[walk_tail++ & 511u] = (u16)column;
}

/* The bands of a column in view. */
static inline u32 column_view(const ViewFrustum *frustum, int column, int cx, int cz)
{
	if (walk_view[column] == WALK_VIEW_UNKNOWN) {
		const f32 x0 = (f32)((cx + column / WALK_SIDE - WALK_REACH) * CHUNK_SIZE), z0 = (f32)((cz + column % WALK_SIDE - WALK_REACH) * CHUNK_SIZE);
		walk_view[column] = (u16)column_bands_in_view(frustum, x0, x0 + CHUNK_SIZE, z0, z0 + CHUNK_SIZE, WALK_PAD);
	}
	return walk_view[column];
}

#define EVERY_BYTE 0x01010101u

void cave_update_visibility(f32 eye_x, f32 eye_y, f32 eye_z, const ViewFrustum *frustum)
{
	static ViewFrustum last_frustum;
	static f32 last_eye[3];
	static u32 last_version, last_serial;
	static int last_valid;
	const int cx = chunk_coordinate(floor_to_int(eye_x)), cz = chunk_coordinate(floor_to_int(eye_z)), by = floor_to_int(eye_y);
	const int start_band = by < 0 ? 0 : by >= CHUNK_HEIGHT ? CAVE_BANDS - 1 : by / CAVE_BAND_HEIGHT;
	const int start_column = WALK_REACH * WALK_SIDE + WALK_REACH;
	/* offsets from the eye's own band and column that the camera may be at */
	const int x_lo = chunk_coordinate(floor_to_int(eye_x - WALK_EYE_SWAY)) - cx, x_hi = chunk_coordinate(floor_to_int(eye_x + WALK_EYE_SWAY)) - cx;
	const int z_lo = chunk_coordinate(floor_to_int(eye_z - WALK_EYE_SWAY)) - cz, z_hi = chunk_coordinate(floor_to_int(eye_z + WALK_EYE_SWAY)) - cz;
	const int band_lo = (by & (CAVE_BAND_HEIGHT - 1)) == 0 ? start_band - 1 : start_band, band_hi = (by & (CAVE_BAND_HEIGHT - 1)) == CAVE_BAND_HEIGHT - 1 ? start_band + 1 : start_band;
	/* bands that may be left upwards and downwards */
	const u32 up = (0xFFu << (band_lo < 0 ? 0 : band_lo)) & 0x7Fu, down = (0xFFu >> (band_hi > 7 ? 0 : 7 - band_hi)) & 0xFEu;
	int slot, i;
	u32 head = 0;
	/* The walk depends on nothing but the view and the chunks, so it is kept while both stay the same. */
	if (last_valid && last_version == cave_version && last_serial == chunk_stage_serial && last_eye[0] == eye_x && last_eye[1] == eye_y && last_eye[2] == eye_z
		&& !memcmp(&last_frustum, frustum, sizeof(last_frustum))) return;
	last_valid = 1;
	last_version = cave_version;
	last_serial = chunk_stage_serial;
	last_eye[0] = eye_x;
	last_eye[1] = eye_y;
	last_eye[2] = eye_z;
	last_frustum = *frustum;
	memset(cave_visible, 0, sizeof(cave_visible));
	if (!find_loaded_chunk(cx, cz)) {
		/* The eye is not in a loaded chunk: draw everything that is loaded. */
		for (slot = 0; slot < chunk_slot_count; ++slot)
			cave_visible[slot] = chunk_slots[slot]->valid ? 0xFFu : 0u;
		return;
	}
	find_walk_slots(cx, cz);
	memset(walk_entered, 0, sizeof(walk_entered));
	memset(walk_queued, 0, sizeof(walk_queued));
	for (i = 0; i < WALK_COLUMNS; ++i) walk_view[i] = WALK_VIEW_UNKNOWN;
	walk_tail = 0;
	/* chunks still loaded from a place the eye has left lie outside the square */
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		const WorldChunk *chunk = chunk_slots[slot];
		int dx = chunk->chunk_x - cx, dz = chunk->chunk_z - cz;
		if (chunk->valid && (dx < -WALK_REACH || dx > WALK_REACH || dz < -WALK_REACH || dz > WALK_REACH)) cave_visible[slot] = 0xFFu;
	}
	for (i = 0; i < 6; ++i) enter_column(start_column, i, 1u << start_band);
	/* From above or below the world, sight enters any column through its top or its foot. */
	if (by < 0 || by >= CHUNK_HEIGHT)
		for (i = 0; i < WALK_COLUMNS; ++i) enter_column(i, by < 0, 1u << start_band);
	while (head != walk_tail) {
		const int column = walk_queue[head++ & 511u];
		const int dx = column / WALK_SIDE - WALK_REACH, dz = column % WALK_SIDE - WALK_REACH;
		const WorldChunk *chunk;
		u8 *entered = walk_entered[column];
		u32 any = 0, out = 0, out_x = 0; /* bands that can be left through each face, a byte each: the first four, and the two along x */
		int open;
		walk_queued[column] = 0;
		slot = walk_slot[column];
		chunk = slot >= 0 ? chunk_slots[slot] : NULL;
		/* unsearched, changed or missing chunks are open, and so is the band the search starts in */
		open = !chunk || !chunk->cave_ready || chunk->cave_dirty;
		for (i = 0; i < 6; ++i) {
			const u32 bands = entered[i] * EVERY_BYTE;
			any |= entered[i];
			if (!bands || open) continue;
			out |= bands & chunk->cave_through[i][0];
			out_x |= bands & chunk->cave_through[i][1];
		}
		if (open) out = out_x = any * EVERY_BYTE;
		else if (column == start_column) {
			out |= (1u << start_band) * EVERY_BYTE;
			out_x |= (1u << start_band) * EVERY_BYTE;
		}
		/* up and down inside the column, until there is nothing new */
		while ((out & up) | (out >> 8 & down)) {
			const u32 view = column_view(frustum, column, cx, cz);
			const u32 above = (out & up) << 1 & view & ~(u32)entered[1], below = (out >> 8 & down) >> 1 & view & ~(u32)entered[0];
			if (!(above | below)) break;
			entered[1] |= (u8)above;
			entered[0] |= (u8)below;
			any |= above | below;
			if (open) out = out_x = any * EVERY_BYTE;
			else {
				out |= (above * EVERY_BYTE & chunk->cave_through[1][0]) | (below * EVERY_BYTE & chunk->cave_through[0][0]);
				out_x |= (above * EVERY_BYTE & chunk->cave_through[1][1]) | (below * EVERY_BYTE & chunk->cave_through[0][1]);
			}
		}
		if (slot >= 0) cave_visible[slot] |= (u8)any;
		/* and on through the sides that lead away from the eye and stay inside the square */
#define LEAVE(may, bands, step, face) if ((may) && (bands)) enter_column(column + (step), face, (bands) & column_view(frustum, column + (step), cx, cz))
		LEAVE(dz >= z_lo && dz < WALK_REACH, out >> 16 & 0xFFu, 1, 3);
		LEAVE(dz <= z_hi && dz > -WALK_REACH, out >> 24, -1, 2);
		LEAVE(dx <= x_hi && dx > -WALK_REACH, out_x & 0xFFu, -WALK_SIDE, 5);
		LEAVE(dx >= x_lo && dx < WALK_REACH, out_x >> 8 & 0xFFu, WALK_SIDE, 4);
#undef LEAVE
	}
}

u8 cave_visible_bands(int slot)
{
	return cave_visible[slot];
}
