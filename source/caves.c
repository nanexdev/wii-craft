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

/* Flood fill scratch. Cells are indexed (y * CHUNK_SIZE + z) * CHUNK_SIZE + x with y local to the band. */
static u16 band_label[CAVE_BAND_CELLS];
static u16 band_stack[CAVE_BAND_CELLS];
static u8 band_solid[CAVE_BAND_CELLS];
static u8 group_faces[CAVE_BAND_CELLS + 1];

/* Search state, rebuilt by every cave_update_visibility. */
static u8 cave_visible[CHUNK_SLOT_COUNT];
static u8 cave_entered[CHUNK_SLOT_COUNT][CAVE_BANDS]; /* faces each band has been entered through */
static u8 cave_pending[CHUNK_SLOT_COUNT][CAVE_BANDS]; /* entries not yet expanded; nonzero means the node is queued */
static u16 cave_queue[CAVE_QUEUE_SIZE];
static u32 cave_tail;

static int cell_index(int x, int y, int z)
{
	return (y * CHUNK_SIZE + z) * CHUNK_SIZE + x;
}

/* Flood fills one band. conn[face] gets the faces of every group that touches face. */
static void flood_band(const WorldChunk *chunk, int band, u8 conn[6])
{
	const int base_y = band * CAVE_BAND_HEIGHT;
	int x, y, z, face, label, groups = 0;
	memset(band_label, 0, sizeof(band_label));
	memset(conn, 0, 6);
	/* blocks is x-major, so the band is copied in that order; the flood then reads the local copy. */
	for (x = 0; x < CHUNK_SIZE; ++x)
		for (y = 0; y < CAVE_BAND_HEIGHT; ++y)
			for (z = 0; z < CHUNK_SIZE; ++z)
				band_solid[cell_index(x, y, z)] = (u8)is_opaque(chunk->blocks[x][base_y + y][z]);
	for (y = 0; y < CAVE_BAND_HEIGHT; ++y)
		for (z = 0; z < CHUNK_SIZE; ++z)
			for (x = 0; x < CHUNK_SIZE; ++x) {
				int start = cell_index(x, y, z), sp = 0;
				if (band_label[start] || band_solid[start]) continue;
				label = ++groups;
				group_faces[label] = 0;
				band_label[start] = (u16)label;
				band_stack[sp++] = (u16)start;
				while (sp) {
					int cell = band_stack[--sp];
					int cx = cell % CHUNK_SIZE, cz = cell / CHUNK_SIZE % CHUNK_SIZE, cy = cell / (CHUNK_SIZE * CHUNK_SIZE);
					for (face = 0; face < 6; ++face) {
						int nx = cx + face_step[face][0], ny = cy + face_step[face][1], nz = cz + face_step[face][2];
						int next;
						if (nx < 0 || nx >= CHUNK_SIZE || ny < 0 || ny >= CAVE_BAND_HEIGHT || nz < 0 || nz >= CHUNK_SIZE) {
							/* leaves the band: the group touches this face */
							group_faces[label] |= (u8)(1u << face);
							continue;
						}
						next = cell_index(nx, ny, nz);
						if (band_label[next] || band_solid[next]) continue;
						band_label[next] = (u16)label;
						band_stack[sp++] = (u16)next;
					}
				}
			}
	for (label = 1; label <= groups; ++label)
		for (face = 0; face < 6; ++face)
			if (group_faces[label] & (1u << face)) conn[face] |= group_faces[label];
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
			while (y < base_y + CAVE_BAND_HEIGHT && wall_solid(wall_block(chunk, face, i, y), face)) ++y;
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
				if (!top_solid(chunk->blocks[x][y][z])) full = 0;
		if (full) {
			chunk->sheet_top = (u8)(y + 1);
			break;
		}
	}
}

/*
 * Searches the next band of the chunk's air. Returns 1 while bands remain. The chunk stays open to the visibility walk
 * until the last band clears cave_dirty, so a half-searched chunk never drops a band.
 */
int cave_update_step(WorldChunk *chunk)
{
	int band = chunk->cave_band;
	wall_scan_band(chunk, band);
	sheet_scan_band(chunk, band);
	flood_band(chunk, band, chunk->cave_conn[band]);
	if (++band < CAVE_BANDS) {
		chunk->cave_band = (u8)band;
		return 1;
	}
	chunk->cave_band = 0;
	chunk->cave_dirty = 0;
	chunk->cave_ready = 1;
	return 0;
}

/* Slot of the loaded chunk at these chunk coordinates, or -1. */
static int loaded_slot(int chunk_x, int chunk_z)
{
	WorldChunk *chunk = find_loaded_chunk(chunk_x, chunk_z);
	return chunk ? (int)(chunk - world_chunks) : -1;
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
	const int cx = chunk_coordinate((int)floorf(eye_x)), cz = chunk_coordinate((int)floorf(eye_z));
	int by = (int)floorf(eye_y), start_band, start_slot, head = 0, slot;
	WorldChunk *start;
	int start_node;
	memset(cave_visible, 0, sizeof(cave_visible));
	memset(cave_entered, 0, sizeof(cave_entered));
	memset(cave_pending, 0, sizeof(cave_pending));
	cave_tail = 0;
	start = find_loaded_chunk(cx, cz);
	if (!start) {
		/* The eye is not in a loaded chunk: draw everything that is loaded. */
		for (slot = 0; slot < CHUNK_SLOT_COUNT; ++slot)
			cave_visible[slot] = world_chunks[slot].valid ? 0xFFu : 0u;
		return;
	}
	start_slot = (int)(start - world_chunks);
	start_band = by < 0 ? 0 : by / CAVE_BAND_HEIGHT;
	if (start_band >= CAVE_BANDS) start_band = CAVE_BANDS - 1;
	start_node = start_slot * CAVE_BANDS + start_band;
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
			neighbour = loaded_slot(here->chunk_x + face_step[face][0], here->chunk_z + face_step[face][2]);
			if (neighbour < 0) continue; /* unloaded: past the fog */
			visit_band(neighbour, nband, (u8)(1u << (face ^ 1)));
		}
	}
}

u8 cave_visible_bands(int slot)
{
	return cave_visible[slot];
}
