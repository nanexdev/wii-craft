#include "chunks.h"
#include "farland.h"
#include "blocks.h"
#include "caves.h"
#include "mem2.h"
#include "mesh.h"
#include "state.h"
#include "world.h"
#include "world_edit.h"
#include "terrain.h"
#include "nether.h"
#include "end.h"
#include "structures.h"
#include "worldgen.h"

/* Stage 1: base terrain, one cursor step per call. Writes stone, water and surface blocks, and keeps the surface data for later stages. */
void generate_chunk_terrain(WorldChunk *chunk)
{
	if (!(in_nether() ? nether_terrain_step(chunk) : in_end() ? end_terrain_step(chunk) : terrain_chunk_step(chunk))) {
		chunk->terrain_ready = 1;
		++chunk_stage_serial;
	}
}

/* Stage 2: caves and ravines, and in the Nether its fortresses, which stand before anything grows. Runs after terrain so ores, trees and plants only fill what is left. */
void generate_chunk_carve(WorldChunk *chunk)
{
	if (chunk->fortress_due) {
		if (fortress_step(chunk)) return;
		chunk->fortress_due = 0;
		nether_snapshot(chunk);
		chunk->carve_ready = 1;
		++chunk_stage_serial;
		return;
	}
	if (in_end()) {
		/* solid land and nothing under it */
		chunk->carve_ready = 1;
		++chunk_stage_serial;
		return;
	}
	if (!carve_chunk_step(chunk)) {
		if (in_nether()) {
			chunk->fortress_due = 1;
			return;
		}
		record_root_blocks(chunk);
		chunk->carve_ready = 1;
		++chunk_stage_serial;
	}
}

/* Stage 3: ores, vegetation and block edits, one cursor step per call. Publishes the chunk to neighbours when done. */
void generate_chunk_decorate(WorldChunk *chunk)
{
	if (chunk->data_ready) {
		if (in_nether()) nether_regrow_step(chunk);
		else if (!retree_chunk_step(chunk)) retree_chunk_finish(chunk);
		return;
	}
	if (chunk->decorate_cursor == 0) {
		chunk_tree_neighbourhood_ready(chunk);
		chunk->tree_level = chunk->tree_gate_level;
	}
	if (in_nether() ? nether_decorate_step(chunk) : in_end() ? end_decorate_step(chunk) : decorate_chunk_step(chunk)) return;
	memset(chunk->light, 0, sizeof(chunk->light)); /* of the chunk that had this memory before: a neighbour's light must not pick it up */
	chunk->data_ready = 1;
	cave_mark_dirty(chunk);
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
	chunk->carve_leg = 0;
	chunk->carve_begun = chunk->carve_lost = 0;
	chunk->fortress_due = 0;
	chunk->data_ready = 0;
	chunk->herd_checked = 0;
	chunk->decorate_cursor = 0;
	chunk->structure_origin = 0;
	chunk->structure_piece = 0;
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

/*
 * The window is a circle of load_radius() chunks. Inside CHUNK_RADIUS the world is in play. The ring past it holds chunks that are made,
 * lit, meshed and drawn like the others and that nothing ticks, spawns or flows in: find_chunk does not know them, so whatever asks it
 * whether a place is loaded leaves them alone. Only the code that makes, lights and draws chunks asks find_ready_chunk or
 * find_loaded_chunk. A chunk walked up to is already complete and only starts to be simulated.
 */
static WorldChunk play_slots[CHUNK_PLAY_COUNT]; /* in MEM1. The others are made in MEM2 when a wider view first asks for them. */

#define FAR_CHUNK_MESH_BYTES (112u * 1024u) /* room a further chunk's meshes are given when the memory is counted */
#define FAR_POOL_KEEP (4u * 1024u * 1024u) /* of the pool, left to sounds and to the meshes of the near chunks */

static int slots_for_radius(int radius)
{
	int x, z, count = 0;
	for (x = -radius; x <= radius; ++x)
		for (z = -radius; z <= radius; ++z) count += x * x + z * z <= radius * radius;
	return count;
}

/* Makes the slots a radius needs. Returns 0 when MEM2 has no room for them. */
static int make_slots(int radius)
{
	const int wanted = slots_for_radius(radius);
	if (!chunk_slot_count)
		for (; chunk_slot_count < CHUNK_PLAY_COUNT; ++chunk_slot_count) {
			chunk_slots[chunk_slot_count] = &play_slots[chunk_slot_count];
			play_slots[chunk_slot_count].slot = chunk_slot_count;
		}
	if (wanted <= chunk_slot_count) return 1;
	if (mem2_pool_size() - mem2_pool_used() < (size_t)(wanted - chunk_slot_count) * (sizeof(WorldChunk) + FAR_CHUNK_MESH_BYTES) + FAR_POOL_KEEP) return 0;
	while (chunk_slot_count < wanted) {
		WorldChunk *chunk = mem2_alloc(sizeof(WorldChunk));
		if (!chunk) return 0;
		memset(chunk, 0, sizeof *chunk);
		chunk->slot = chunk_slot_count;
		chunk_slots[chunk_slot_count++] = chunk;
	}
	return 1;
}

/* The radius the window has now: the setting, as far as the memory goes. The Nether ends at its own fog. */
static int window_radius = CHUNK_RADIUS;

int load_radius(void) { return window_radius; }

static void set_window_radius(void)
{
	int radius = in_nether() ? CHUNK_RADIUS : view_radius;
	if (radius < CHUNK_RADIUS) radius = CHUNK_RADIUS;
	if (radius > VIEW_RADIUS_MAX) radius = VIEW_RADIUS_MAX;
	while (!make_slots(radius) && radius > CHUNK_RADIUS) --radius;
	window_radius = radius;
}

static WorldChunk *claim_chunk_slot(int chunk_x, int chunk_z)
{
	int slot;
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		WorldChunk *chunk = chunk_slots[slot];
		if (chunk->valid) continue;
		chunk->valid = 1;
		chunk->chunk_x = chunk_x;
		chunk->chunk_z = chunk_z;
		return chunk;
	}
	return NULL;
}

static void rebuild_chunk_grid(void)
{
	int slot;
	memset(chunk_grid, 0, sizeof(chunk_grid));
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		WorldChunk *chunk = chunk_slots[slot];
		int dx, dz;
		if (!chunk->valid) continue;
		dx = chunk->chunk_x - loaded_center_x + VIEW_RADIUS_MAX;
		dz = chunk->chunk_z - loaded_center_z + VIEW_RADIUS_MAX;
		if (dx < 0 || dx >= CHUNK_GRID_SIDE || dz < 0 || dz >= CHUNK_GRID_SIDE) continue;
		chunk_grid[dx][dz] = chunk;
	}
}

/* Lists the window nearest first, slots in order at the same distance, and notes which chunks are past the ones in play. */
static void order_chunks(void)
{
	int first[VIEW_RADIUS_MAX * VIEW_RADIUS_MAX + 2] = { 0 }, slot, i;
	u8 away[CHUNK_SLOT_COUNT];
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		const WorldChunk *chunk = chunk_slots[slot];
		const int dx = chunk->chunk_x - loaded_center_x, dz = chunk->chunk_z - loaded_center_z;
		if (!chunk->valid) continue;
		away[slot] = (u8)(dx * dx + dz * dz); /* unload_chunk has been through all that lie further out */
		chunk_far[slot] = away[slot] > CHUNK_RADIUS * CHUNK_RADIUS;
		++first[away[slot] + 1];
	}
	for (i = 1; i < VIEW_RADIUS_MAX * VIEW_RADIUS_MAX + 2; ++i) first[i] += first[i - 1];
	chunk_order_count = first[VIEW_RADIUS_MAX * VIEW_RADIUS_MAX + 1];
	for (slot = 0; slot < chunk_slot_count; ++slot)
		if (chunk_slots[slot]->valid) chunk_order[first[away[slot]]++] = (u8)slot;
}

#define VIEW_CUT_CHUNKS 2 /* nobody walks or flies this far between two frames */
static int view_cut = 1; /* the next picture is of another place, see view_update */

void load_chunk_window(void)
{
	static int last_radius;
	int center_x = chunk_coordinate(floor_to_int(player_x));
	int center_z = chunk_coordinate(floor_to_int(player_z));
	const int old_x = loaded_center_x, old_z = loaded_center_z, was_loaded = world_chunks_initialized;
	int slot, x, z, ring;
	set_window_radius();
	if (was_loaded && center_x == old_x && center_z == old_z && last_radius == window_radius) return;
	last_radius = window_radius;
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		WorldChunk *chunk = chunk_slots[slot];
		x = chunk->chunk_x - center_x;
		z = chunk->chunk_z - center_z;
		if (chunk->valid && x * x + z * z > window_radius * window_radius) unload_chunk(chunk);
	}
	loaded_center_x = center_x;
	loaded_center_z = center_z;
	rebuild_chunk_grid();
	/* those in play first, so that a world just entered has them in MEM1 */
	for (ring = 0; ring < 2; ++ring)
		for (x = -window_radius; x <= window_radius; ++x)
			for (z = -window_radius; z <= window_radius; ++z) {
				WorldChunk **cell = &chunk_grid[x + VIEW_RADIUS_MAX][z + VIEW_RADIUS_MAX];
				if (*cell || x * x + z * z > window_radius * window_radius || (!ring && !chunk_in_play_circle(center_x + x, center_z + z))) continue;
				*cell = claim_chunk_slot(center_x + x, center_z + z);
			}
	++chunk_stage_serial;
	order_chunks();
	world_chunks_initialized = 1;
	if (!was_loaded) {
		view_fog_end = VIEW_CLEAR(CHUNK_RADIUS);
		view_cut = 1;
		return;
	}
	if (abs(center_x - old_x) > VIEW_CUT_CHUNKS || abs(center_z - old_z) > VIEW_CUT_CHUNKS) view_cut = 1;
	/* water held back at the edge of what was in play goes on into the chunks that have just come into it */
	for (slot = 0; slot < chunk_slot_count; ++slot) {
		const WorldChunk *chunk = chunk_slots[slot];
		x = chunk->chunk_x - old_x;
		z = chunk->chunk_z - old_z;
		if (chunk->valid && chunk->data_ready && !chunk_far[slot] && x * x + z * z > CHUNK_RADIUS * CHUNK_RADIUS) defer_boundary_water(chunk->chunk_x, chunk->chunk_z);
	}
}

/* How the fog moves, in shares of its distance a tick, since a long view has further to go. */
#define VIEW_GROW 0.010f
#define VIEW_SHRINK 0.008f /* at 16 chunks about 2 blocks: still faster than anyone flies, so what ends in front of the player stays behind it */
#define VIEW_EASE 0.0012f /* how much faster or slower it may get in a tick */
#define VIEW_LAG 25.0f /* ticks in which it would reach its place, near to it. It slows down on the way there */
#define VIEW_PATIENCE 10.0f /* ticks something has to be missing before the fog comes in for it */
#define VIEW_STRAIN_SHRINK 0.004f
#define VIEW_STRAIN_GROW 0.004f

/*
 * The fog ends before the nearest chunk without a mesh, so that the edge of the world does not show. When the rest of the frame fills most of
 * its time it also moves in on its own account, which leaves the GPU less to draw, and out again slowly once things have calmed down. It never
 * comes nearer than the view the game always had.
 * With distant land the same goes for that: it ends before the nearest place that has neither a chunk nor a tile of it.
 *
 * It never jumps while the player goes anywhere on foot, by boat or in the air. A place that is missing is mostly made within a few frames, more often than
 * not behind the player, and a hole in the distance for a moment is nothing next to the whole view drawing shut. Only somewhere else altogether does it
 * begin anew, see view_cut.
 */
void view_update(f32 ticks)
{
	static f32 allowed, speed, missing;
	static int far_was = -1, radius_was;
	const f32 land = far_land_clear(), least = VIEW_CLEAR(CHUNK_RADIUS);
	const f32 most = land > 0.0f ? (f32)(FAR_VIEW_MAX * CHUNK_SIZE) : VIEW_CLEAR(window_radius);
	f32 target = most, wish;
	int i;
	if (far_was != far_view || radius_was != window_radius) view_cut = 1; /* the player has changed it and wants to see what it does */
	far_was = far_view;
	radius_was = window_radius;
	if (view_cut) allowed = most;
	else if (view_load_us > frame_budget_us * 9u / 10u) allowed = fminf(allowed, view_fog_end) * (1.0f - VIEW_STRAIN_SHRINK * ticks);
	else if (view_load_us < frame_budget_us * 3u / 4u) allowed *= 1.0f + VIEW_STRAIN_GROW * ticks;
	allowed = fminf(fmaxf(allowed, least), most);
	if (land > 0.0f) target = land;
	else for (i = 0; i < chunk_order_count; ++i) {
		const WorldChunk *chunk = chunk_slots[chunk_order[i]];
		f32 dx, dz, away;
		if (!chunk->valid || chunk->mesh_ready) continue;
		dx = fabsf((f32)(chunk->chunk_x * CHUNK_SIZE + CHUNK_SIZE / 2) - player_x) - CHUNK_SIZE / 2;
		dz = fabsf((f32)(chunk->chunk_z * CHUNK_SIZE + CHUNK_SIZE / 2) - player_z) - CHUNK_SIZE / 2;
		dx = fmaxf(dx, 0.0f);
		dz = fmaxf(dz, 0.0f);
		away = dx * dx + dz * dz;
		if (away < target * target) target = sqrtf(away);
		if (target <= least) break;
	}
	target = fmaxf(target, least);
	if (target >= view_fog_end) missing = 0.0f;
	else if (!view_cut && (missing += ticks) < VIEW_PATIENCE) target = view_fog_end;
	target = fminf(target, allowed);
	if (view_cut) {
		if (target < view_fog_end) view_fog_end = target;
		speed = missing = 0.0f;
		view_cut = 0;
		return;
	}
	wish = fminf(fmaxf((target - view_fog_end) / (view_fog_end * VIEW_LAG), -VIEW_SHRINK), VIEW_GROW);
	speed += fminf(fmaxf(wish - speed, -VIEW_EASE * ticks), VIEW_EASE * ticks);
	view_fog_end = fminf(fmaxf(view_fog_end * (1.0f + speed * ticks), least), most);
}

f32 surface_height_at(int x, int z)
{
	int y;
	for (y = CHUNK_HEIGHT - 1; y >= 0; --y)
		if (is_solid(block_at(x, y, z))) return (f32)y + 1.0f;
	return 0.0f;
}
