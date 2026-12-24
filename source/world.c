#include "world.h"
#include "blocks.h"
#include "state.h"


void configure_game_viewport(void)
{
	viewport_x = 0;
	viewport_y = 0;
	viewport_width = video_mode->fbWidth;
	viewport_height = video_mode->efbHeight;
	GX_SetViewport(viewport_x, viewport_y, viewport_width, viewport_height, 0, 1);
	GX_SetScissor(viewport_x, viewport_y, viewport_width, viewport_height);
}

WorldChunk *find_slot(int chunk_x, int chunk_z)
{
	int slot;
	for (slot = 0; slot < chunk_slot_count; ++slot)
		if (chunk_slots[slot]->valid && chunk_slots[slot]->chunk_x == chunk_x && chunk_slots[slot]->chunk_z == chunk_z) return chunk_slots[slot];
	return NULL;
}

/* chunk_grid is rebuilt whenever the loaded window moves. The coordinate check covers slots reused during a window update. */
static inline WorldChunk *ready_chunk(int chunk_x, int chunk_z)
{
	int dx = chunk_x - loaded_center_x + VIEW_RADIUS_MAX, dz = chunk_z - loaded_center_z + VIEW_RADIUS_MAX;
	WorldChunk *chunk;
	if (dx < 0 || dx >= CHUNK_GRID_SIDE || dz < 0 || dz >= CHUNK_GRID_SIDE) return NULL;
	chunk = chunk_grid[dx][dz];
	if (!chunk || !chunk->valid || !chunk->data_ready || chunk->chunk_x != chunk_x || chunk->chunk_z != chunk_z) return NULL;
	return chunk;
}

int chunk_in_play_circle(int chunk_x, int chunk_z)
{
	const int dx = chunk_x - loaded_center_x, dz = chunk_z - loaded_center_z;
	return dx * dx + dz * dz <= CHUNK_RADIUS * CHUNK_RADIUS;
}

/* A finished chunk that is in play. What lies further out counts as not loaded to everything that simulates the world. */
WorldChunk *find_chunk(int chunk_x, int chunk_z)
{
	return chunk_in_play_circle(chunk_x, chunk_z) ? ready_chunk(chunk_x, chunk_z) : NULL;
}

/* A finished chunk anywhere in the window. */
WorldChunk *find_ready_chunk(int chunk_x, int chunk_z)
{
	return ready_chunk(chunk_x, chunk_z);
}

/* Like find_chunk, but returns the chunk at any generation stage. Tree generation reads neighbours before they are decorated. */
WorldChunk *find_loaded_chunk(int chunk_x, int chunk_z)
{
	int dx = chunk_x - loaded_center_x + VIEW_RADIUS_MAX, dz = chunk_z - loaded_center_z + VIEW_RADIUS_MAX;
	WorldChunk *chunk;
	if (dx < 0 || dx >= CHUNK_GRID_SIDE || dz < 0 || dz >= CHUNK_GRID_SIDE) return NULL;
	chunk = chunk_grid[dx][dz];
	if (!chunk || !chunk->valid || chunk->chunk_x != chunk_x || chunk->chunk_z != chunk_z) return NULL;
	return chunk;
}

int chunk_in_play(f32 x, f32 z)
{
	const int chunk_x = chunk_coordinate(floor_to_int(x)), chunk_z = chunk_coordinate(floor_to_int(z));
	return chunk_in_play_circle(chunk_x, chunk_z) && find_loaded_chunk(chunk_x, chunk_z) != NULL;
}

/* Chunks outside the load circle never load, so they hold no data and are skipped. */
static int chunk_in_load_circle(int chunk_x, int chunk_z)
{
	int dx = chunk_x - loaded_center_x, dz = chunk_z - loaded_center_z;
	return dx * dx + dz * dz <= load_radius() * load_radius();
}

/* Trees need terrain 2 chunks out, to place canopies across source chunks, and carve snapshots from the 3x3. Chunks at the load edge start with less and rebuild their trees as the ring around them fills in, see retree_chunk_step. */
#define TREE_GATE_RING 2

/* Cached per chunk until chunk_stage_serial changes. Also sets tree_gate_level: twice the widest complete ring, plus 1 when every loadable chunk of the 7x7 is generated. */
int chunk_tree_neighbourhood_ready(WorldChunk *chunk)
{
	int dx, dz, ready = 1, level = 3, full = 1;
	if (chunk->tree_gate_serial == chunk_stage_serial) return chunk->tree_gate_open;
	if (in_end()) {
		/* a pillar follows from the seed alone, whoever is there */
		chunk->tree_gate_serial = chunk_stage_serial;
		chunk->tree_gate_level = chunk->tree_gate_open = 1;
		return 1;
	}
	if (in_nether()) {
		/* decorations hang from terrain up to eight blocks into the next chunk. The level is 1 when all eight neighbours are there. */
		for (dx = -1; dx <= 1; ++dx)
			for (dz = -1; dz <= 1; ++dz) {
				const WorldChunk *near = find_loaded_chunk(chunk->chunk_x + dx, chunk->chunk_z + dz);
				if (near && near->carve_ready) continue;
				full = 0;
				if (chunk_in_load_circle(chunk->chunk_x + dx, chunk->chunk_z + dz)) ready = 0;
			}
		chunk->tree_gate_serial = chunk_stage_serial;
		chunk->tree_gate_level = full;
		chunk->tree_gate_open = ready;
		return ready;
	}
	for (dx = -3; dx <= 3; ++dx)
		for (dz = -3; dz <= 3; ++dz) {
			int cx = chunk->chunk_x + dx, cz = chunk->chunk_z + dz;
			int ring = abs(dx) > abs(dz) ? abs(dx) : abs(dz);
			WorldChunk *near;
			if (!chunk_in_load_circle(cx, cz)) {
				if (ring - 1 < level) level = ring - 1;
				continue;
			}
			near = find_loaded_chunk(cx, cz);
			if (near && near->terrain_ready && (ring > 1 || near->carve_ready)) continue;
			if (ring - 1 < level) level = ring - 1;
			full = 0;
			if (ring <= TREE_GATE_RING) ready = 0;
		}
	chunk->tree_gate_serial = chunk_stage_serial;
	chunk->tree_gate_level = (level < 0 ? 0 : level) * 2 + full;
	chunk->tree_gate_open = ready;
	return ready;
}

void mark_chunk_slices(WorldChunk *chunk, u32 slice_bits, int defer)
{
	if (!defer || !chunk->mesh_ready) {
		chunk->slice_dirty |= slice_bits;
	} else {
		if (!chunk->seam_dirty) chunk->seam_dirty_since = gettime();
		chunk->seam_dirty |= slice_bits;
	}
}

static void mark_slices(int chunk_x, int chunk_z, u32 slice_bits)
{
	WorldChunk *chunk = ready_chunk(chunk_x, chunk_z);
	if (chunk) mark_chunk_slices(chunk, slice_bits, 1);
}

/* Queues a full remesh of every loaded chunk. Old meshes stay drawn until the new ones are ready. */
void mark_all_loaded_dirty(void)
{
	int slot;
	for (slot = 0; slot < chunk_slot_count; ++slot)
		if (chunk_slots[slot]->valid && chunk_slots[slot]->data_ready) chunk_slots[slot]->slice_dirty = 0xFFFFu;
}

void mark_seams_dirty(int chunk_x, int chunk_z)
{
	mark_slices(chunk_x - 1, chunk_z, SLICE_EDGE_HIGH);
	mark_slices(chunk_x + 1, chunk_z, SLICE_EDGE_LOW);
	mark_slices(chunk_x, chunk_z - 1, 0xFFFFu);
	mark_slices(chunk_x, chunk_z + 1, 0xFFFFu);
	mark_slices(chunk_x - 1, chunk_z - 1, SLICE_EDGE_HIGH);
	mark_slices(chunk_x + 1, chunk_z - 1, SLICE_EDGE_LOW);
	mark_slices(chunk_x - 1, chunk_z + 1, SLICE_EDGE_HIGH);
	mark_slices(chunk_x + 1, chunk_z + 1, SLICE_EDGE_LOW);
}

/* Open-addressing index over block_edits: each slot holds an edit index + 1, 0 means empty. Every edit is in the index. */
static u32 *edit_index;
static u32 edit_index_size;

/*
 * The edits again, chained by chunk in the order they were made, so a chunk that loads reads its own edits and not all of them.
 * Links hold the edit number + 1, and 0 ends a chain. A bucket can hold several chunks. Without memory for the links edit_next is
 * NULL and every edit is walked instead, which is slower but gives the same result.
 */
#define EDIT_BUCKETS 1024 /* power of two */
static u32 edit_first[EDIT_BUCKETS], edit_last[EDIT_BUCKETS];
static u32 *edit_next;

static u32 edit_bucket(int chunk_x, int chunk_z)
{
	u32 h = (u32)chunk_x * 0x9E3779B1u ^ (u32)chunk_z * 0x85EBCA77u;
	return (h ^ h >> 15) & (EDIT_BUCKETS - 1);
}

static void link_edit(u32 entry)
{
	u32 bucket = edit_bucket(chunk_coordinate(block_edits[entry].x), chunk_coordinate(block_edits[entry].z));
	edit_next[entry] = 0;
	if (edit_last[bucket]) edit_next[edit_last[bucket] - 1] = entry + 1;
	else edit_first[bucket] = entry + 1;
	edit_last[bucket] = entry + 1;
}

/* Sizes the links for `capacity` edits and chains the ones there are. */
static void relink_edits(u32 capacity)
{
	u32 i;
	free(edit_next);
	edit_next = capacity ? malloc(capacity * sizeof(u32)) : NULL;
	memset(edit_first, 0, sizeof edit_first);
	memset(edit_last, 0, sizeof edit_last);
	if (edit_next) for (i = 0; i < block_edit_count; ++i) link_edit(i);
}

/* Walks the edits that may lie in a chunk, oldest first: `for (i = first_chunk_edit(..); i >= 0; i = next_chunk_edit(i))`. Other chunks' edits can come up too. */
int first_chunk_edit(int chunk_x, int chunk_z)
{
	if (edit_next) return (int)edit_first[edit_bucket(chunk_x, chunk_z)] - 1;
	return block_edit_count ? 0 : -1;
}

int next_chunk_edit(int entry)
{
	if (edit_next) return (int)edit_next[entry] - 1;
	return (u32)entry + 1 < block_edit_count ? entry + 1 : -1;
}

static u32 edit_hash(int x, int y, int z)
{
	u32 h = (u32)x * 0x9E3779B1u ^ (u32)z * 0x85EBCA77u ^ (u32)y * 0xC2B2AE3Du;
	h ^= h >> 15;
	h *= 0x2C1B3C6Du;
	h ^= h >> 12;
	return h;
}

static void edit_index_insert(u32 entry)
{
	const BlockEdit *edit = &block_edits[entry];
	u32 mask = edit_index_size - 1;
	u32 slot = edit_hash(edit->x, edit->y, edit->z) & mask;
	while (edit_index[slot]) slot = (slot + 1) & mask;
	edit_index[slot] = entry + 1;
}

/* Returns the index of the edit at this world cell, or -1. */
static int find_block_edit(int x, int y, int z)
{
	u32 mask, slot;
	if (!edit_index_size) return -1;
	mask = edit_index_size - 1;
	slot = edit_hash(x, y, z) & mask;
	while (edit_index[slot]) {
		const BlockEdit *edit = &block_edits[edit_index[slot] - 1];
		if (edit->x == x && edit->y == y && edit->z == z) return (int)(edit_index[slot] - 1);
		slot = (slot + 1) & mask;
	}
	return -1;
}

/* Makes sure the index can hold `entries` edits at no more than half load. Rebuilds from block_edits when it grows. */
static int reserve_block_edit_index(u32 entries)
{
	u32 size, i;
	u32 *table;
	if (edit_index_size && entries * 2 <= edit_index_size) return 1;
	size = edit_index_size ? edit_index_size : 1024;
	while (entries * 2 > size) size *= 2;
	table = calloc(size, sizeof(u32));
	if (!table) return 0;
	free(edit_index);
	edit_index = table;
	edit_index_size = size;
	for (i = 0; i < block_edit_count; ++i) edit_index_insert(i);
	return 1;
}

/* Rebuilds the index for block_edits that were just loaded from a save. */
void rebuild_block_edit_index(void)
{
	free(edit_index);
	edit_index = NULL;
	edit_index_size = 0;
	if (block_edit_count) reserve_block_edit_index(block_edit_count);
	relink_edits(block_edit_capacity);
}

/* Frees all edits and the index, leaving the world with no block changes. */
void reset_block_edits(void)
{
	free(block_edits);
	block_edits = NULL;
	block_edit_count = 0;
	block_edit_capacity = 0;
	free(edit_index);
	edit_index = NULL;
	edit_index_size = 0;
	relink_edits(0);
}

/* Stores a block change for this world cell, replacing any earlier change to the same cell. Returns 0 if the edit list is full or out of memory,
 * in which case the change must not be applied, so the saved world and the loaded world stay the same. */
int block_edit_at(int x, int y, int z)
{
	int edit = find_block_edit(x, y, z);
	return edit >= 0 ? (int)block_edits[edit].block : -1;
}

int block_edited(int x, int y, int z) { return find_block_edit(x, y, z) >= 0; }

int record_block_edit(int x, int y, int z, BlockId block)
{
	BlockEdit *edit;
	BlockEdit *grown;
	u32 capacity;
	int existing;
	/* An index that found no memory when the world loaded would report this cell as new and store it twice. */
	if (block_edit_count && !edit_index_size && !reserve_block_edit_index(block_edit_count)) return 0;
	existing = find_block_edit(x, y, z);
	if (existing >= 0) {
		block_edits[existing].block = block;
		world_edits_dirty = 1;
		return 1;
	}
	if (block_edit_count >= WORLD_MAX_EDITS) return 0;
	if (block_edit_count == block_edit_capacity) {
		capacity = block_edit_capacity ? block_edit_capacity * 2 : 256;
		if (capacity > WORLD_MAX_EDITS) capacity = WORLD_MAX_EDITS;
		grown = realloc(block_edits, capacity * sizeof(BlockEdit));
		if (!grown) {
			/* no room for twice as many: a smaller step still lets the player build on */
			capacity = block_edit_capacity + 4096;
			if (capacity > WORLD_MAX_EDITS) capacity = WORLD_MAX_EDITS;
			grown = realloc(block_edits, capacity * sizeof(BlockEdit));
		}
		if (!grown) return 0;
		block_edits = grown;
		block_edit_capacity = capacity;
		relink_edits(capacity);
	}
	if (!reserve_block_edit_index(block_edit_count + 1)) return 0;
	edit = &block_edits[block_edit_count];
	edit->x = x;
	edit->y = (u8)y;
	edit->z = z;
	edit->block = block;
	++block_edit_count;
	edit_index_insert(block_edit_count - 1);
	if (edit_next) link_edit(block_edit_count - 1);
	world_edits_dirty = 1;
	return 1;
}

BlockId chunk_block_high(const WorldChunk *chunk, int local_x, int y, int local_z, int cell)
{
	const BlockId *section;
	if (cell != CELL_EXT) return (BlockId)cell_block(cell);
	section = chunk->ext[y >> 4];
	return section ? section[(local_x << 8) | ((y & 15) << 4) | local_z] : BLOCK_AIR;
}

void chunk_set_block_high(WorldChunk *chunk, int local_x, int y, int local_z, BlockId block)
{
	const BlockDef *def = block_def(block);
	BlockId **section = &chunk->ext[y >> 4];
	if (def->cell) {
		chunk->blocks[local_x][y][local_z] = def->cell;
		return;
	}
	if (!*section) *section = calloc(16 * 16 * 16, sizeof(BlockId));
	if (!*section) { chunk->blocks[local_x][y][local_z] = BLOCK_AIR; return; }
	(*section)[(local_x << 8) | ((y & 15) << 4) | local_z] = block;
	chunk->blocks[local_x][y][local_z] = CELL_EXT;
}

int ground_ready(f32 x, f32 z, f32 reach)
{
	const int x0 = chunk_coordinate(floor_to_int(x - reach)), x1 = chunk_coordinate(floor_to_int(x + reach));
	const int z0 = chunk_coordinate(floor_to_int(z - reach)), z1 = chunk_coordinate(floor_to_int(z + reach));
	return ready_chunk(x0, z0) && (x1 == x0 || ready_chunk(x1, z0)) && (z1 == z0 || (ready_chunk(x0, z1) && (x1 == x0 || ready_chunk(x1, z1))));
}

BlockId block_at(int world_x, int y, int world_z)
{
	int chunk_x, chunk_z, local_x, local_z;
	WorldChunk *chunk;
	if (y < 0 || y >= CHUNK_HEIGHT) return BLOCK_AIR;
	chunk_x = chunk_coordinate(world_x);
	chunk_z = chunk_coordinate(world_z);
	chunk = ready_chunk(chunk_x, chunk_z);
	if (!chunk) return BLOCK_AIR;
	local_x = world_x - chunk_x * CHUNK_SIZE;
	local_z = world_z - chunk_z * CHUNK_SIZE;
	return chunk_block(chunk, local_x, y, local_z);
}

/* Daylight constant for this frame, and the sky colour used for fog and the clear colour. */
GXColor frame_daylight_color;

GXColor frame_sky_color;

GXColor frame_water_fog_color;

int frame_underwater;

int frame_in_lava;

/*
 * Light is stored per cell for two channels. Sky light falls straight down through air at full strength and loses 1 per
 * step through water and sideways. Block light starts at emitters (lava) and loses 1 per step. Opaque blocks stop both.
 */
const int neighbour_offsets[6][3] = { {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}, {-1,0,0}, {1,0,0} };

LightQueue light_add_queue;

LightQueue light_remove_queue;
