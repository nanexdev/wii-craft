#include "chunks.h"
#include "blocks.h"
#include "mem2.h"
#include "mesh.h"
#include "state.h"
#include "world.h"
#include "world_edit.h"
#include "terrain.h"
#include "worldgen.h"

/* Stage 1: base terrain, one cursor step per call. Writes stone, water and surface blocks, and keeps the surface data for later stages. */
void generate_chunk_terrain(WorldChunk *chunk)
{
	if (!terrain_chunk_step(chunk)) {
		chunk->terrain_ready = 1;
		++chunk_stage_serial;
	}
}

/* Stage 2: caves and ravines. Runs after terrain so ores, trees and plants only fill what is left. */
void generate_chunk_carve(WorldChunk *chunk)
{
	if (!carve_chunk_step(chunk)) {
		record_root_blocks(chunk);
		chunk->carve_ready = 1;
		++chunk_stage_serial;
	}
}

/* Stage 3: ores, vegetation and block edits, one cursor step per call. Publishes the chunk to neighbours when done. */
void generate_chunk_decorate(WorldChunk *chunk)
{
	if (chunk->data_ready) {
		if (!retree_chunk_step(chunk)) retree_chunk_finish(chunk);
		return;
	}
	if (chunk->decorate_cursor == 0) {
		chunk_tree_neighbourhood_ready(chunk);
		chunk->tree_level = chunk->tree_gate_level;
	}
	if (decorate_chunk_step(chunk)) return;
	chunk->data_ready = 1;
	chunk->cave_dirty = 1;
	chunk->cave_band = 0;
	chunk->slice_dirty = 0xFFFFu;
	defer_boundary_water(chunk->chunk_x, chunk->chunk_z);
}

void unload_chunk(WorldChunk *chunk)
{
	cancel_slice_mesh(chunk);
	mark_seams_dirty(chunk->chunk_x, chunk->chunk_z);
	defer_boundary_water(chunk->chunk_x, chunk->chunk_z);
	retire_chunk_lists(chunk);
	chunk->valid = 0;
	++chunk_stage_serial;
	chunk->terrain_ready = 0;
	chunk->terrain_cursor = 0;
	chunk->columns_ready = 0;
	chunk->carve_ready = 0;
	chunk->carve_cursor = 0;
	chunk->carve_worm = 0;
	chunk->carve_depth = 0;
	chunk->data_ready = 0;
	chunk->decorate_cursor = 0;
	chunk->tree_level = 0;
	chunk->retree_cursor = 0;
	chunk->light_ready = 0;
	chunk->light_cursor = 0;
	chunk->mesh_ready = 0;
	chunk->slice_dirty = 0;
	chunk->seam_dirty = 0;
	chunk->seam_dirty_since = 0;
	chunk->cave_ready = 0;
	chunk->cave_dirty = 0;
	chunk->cave_band = 0;
}

static void claim_chunk_slot(int chunk_x, int chunk_z)
{
	int slot;
	for (slot = 0; slot < CHUNK_SLOT_COUNT; ++slot) {
		WorldChunk *chunk = &world_chunks[slot];
		if (chunk->valid) continue;
		chunk->valid = 1;
		chunk->chunk_x = chunk_x;
		chunk->chunk_z = chunk_z;
		return;
	}
}

static int in_load_radius(int dx, int dz)
{
	return dx * dx + dz * dz <= CHUNK_RADIUS * CHUNK_RADIUS;
}

static void rebuild_chunk_grid(void)
{
	int slot;
	memset(chunk_grid, 0, sizeof(chunk_grid));
	for (slot = 0; slot < CHUNK_SLOT_COUNT; ++slot) {
		WorldChunk *chunk = &world_chunks[slot];
		int dx, dz;
		if (!chunk->valid) continue;
		dx = chunk->chunk_x - loaded_center_x + CHUNK_RADIUS;
		dz = chunk->chunk_z - loaded_center_z + CHUNK_RADIUS;
		if (dx < 0 || dx >= CHUNK_GRID_SIDE || dz < 0 || dz >= CHUNK_GRID_SIDE) continue;
		chunk_grid[dx][dz] = chunk;
	}
}

void load_chunk_window(void)
{
	int center_x = chunk_coordinate((int)floorf(player_x));
	int center_z = chunk_coordinate((int)floorf(player_z));
	int slot, x, z;
	if (world_chunks_initialized && center_x == loaded_center_x && center_z == loaded_center_z) return;
	for (slot = 0; slot < CHUNK_SLOT_COUNT; ++slot) {
		WorldChunk *chunk = &world_chunks[slot];
		if (chunk->valid && !in_load_radius(chunk->chunk_x - center_x, chunk->chunk_z - center_z))
			unload_chunk(chunk);
	}
	for (x = center_x - CHUNK_RADIUS; x <= center_x + CHUNK_RADIUS; ++x)
		for (z = center_z - CHUNK_RADIUS; z <= center_z + CHUNK_RADIUS; ++z)
			if (in_load_radius(x - center_x, z - center_z) && !find_slot(x, z)) claim_chunk_slot(x, z);
	loaded_center_x = center_x;
	loaded_center_z = center_z;
	++chunk_stage_serial;
	rebuild_chunk_grid();
	world_chunks_initialized = 1;
}

f32 surface_height_at(int x, int z)
{
	int y;
	for (y = CHUNK_HEIGHT - 1; y >= 0; --y)
		if (is_solid(block_at(x, y, z))) return (f32)y + 1.0f;
	return 0.0f;
}
