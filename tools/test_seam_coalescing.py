import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parent.parent
world = (root / "source/world.c").read_text()
mesh = (root / "source/mesh.c").read_text()
lighting = (root / "source/lighting.c").read_text()
mark = world[world.index("void mark_chunk_slices("):world.index("static void mark_slices(")]
slice_step = mesh[mesh.index("static WorldChunk *mesh_chunk;"):mesh.index("/* Stage name shown", mesh.index("static WorldChunk *mesh_chunk;"))]
promotion = mesh[mesh.index("static int promote_seam_dirty("):mesh.index("/*\n * Each step picks", mesh.index("static int promote_seam_dirty("))]
light_step = lighting[lighting.index("int light_init_step("):]

source = r"""
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32;
typedef uint64_t u64;
#define CHUNK_SLOT_COUNT 4
#define CHUNK_SIZE 16
#define LAYER_COUNT 8
#define SEAM_DEFER_MS 500
typedef struct { int unused; } SliceMesh;
typedef struct {
	int valid, mesh_ready, light_cursor;
	u32 slice_dirty, seam_dirty;
	u64 seam_dirty_since;
	SliceMesh slice_mesh[LAYER_COUNT][CHUNK_SIZE];
} WorldChunk;
static WorldChunk world_chunks[CHUNK_SLOT_COUNT];
static u64 clock_ms;
static u64 gettime(void) { return clock_ms; }
static u64 diff_ticks(u64 start, u64 end) { return end - start; }
static u64 ticks_to_millisecs(u64 ticks) { return ticks; }
static void build_slice_masks(WorldChunk *chunk, int x, u32 *quads) { (void)chunk; (void)x; memset(quads, 0, sizeof(u32) * LAYER_COUNT); }
static void fill_slice_light_cache(WorldChunk *chunk, int x) { (void)chunk; (void)x; }
static void fill_slice_tint(WorldChunk *chunk, int x) { (void)chunk; (void)x; }
static void build_display_list(SliceMesh *mesh, WorldChunk *chunk, int x, u32 quads, int layer)
{ (void)mesh; (void)chunk; (void)x; (void)quads; (void)layer; }
static int light_initializing, flood_pending;
#define LIGHT_SLAB_HEIGHT 8
#define LIGHT_FEED_STEPS 16
#define LIGHT_SIDE_STEPS 4
#define LIGHT_FLOOD_NODES 1024
static void light_seed_columns(WorldChunk *chunk) { (void)chunk; if (!light_initializing) __builtin_trap(); }
static void light_feed_slab(WorldChunk *chunk, int lo, int hi) { (void)chunk; (void)lo; (void)hi; if (!light_initializing) __builtin_trap(); }
static void light_seed_side(WorldChunk *chunk, int side) { (void)chunk; (void)side; if (!light_initializing) __builtin_trap(); }
static int light_flood(u32 count) { (void)count; if (!light_initializing) __builtin_trap(); return flood_pending; }
""" + mark + slice_step + promotion + light_step + r"""
int main(void)
{
	WorldChunk *chunk = &world_chunks[0];
	chunk->valid = 1;
	clock_ms = 100;
	mark_chunk_slices(chunk, 1, 1);
	if (chunk->slice_dirty != 1 || chunk->seam_dirty) return 1;
	chunk->slice_dirty = 0;
	chunk->mesh_ready = 1;
	mark_chunk_slices(chunk, 1, 1);
	clock_ms = 300;
	mark_chunk_slices(chunk, 2, 1);
	if (chunk->seam_dirty != 3 || chunk->seam_dirty_since != 100) return 2;
	mark_chunk_slices(chunk, 4, 0);
	if (chunk->slice_dirty != 4 || chunk->seam_dirty != 3) return 3;
	if (promote_seam_dirty(599, 0) || chunk->slice_dirty != 4) return 4;
	if (!promote_seam_dirty(600, 0) || chunk->slice_dirty != 7 || chunk->seam_dirty) return 5;
	clock_ms = 700;
	mark_chunk_slices(chunk, 1, 1);
	mesh_chunk = chunk;
	mesh_local_x = 0;
	mesh_layer = -3;
	if (!build_slice_step() || chunk->slice_dirty != 6 || chunk->seam_dirty) return 6;
	mark_chunk_slices(chunk, 1, 1);
	mark_chunk_slices(chunk, 1, 0);
	if (chunk->slice_dirty != 7 || chunk->seam_dirty != 1) return 7;
	if (!promote_seam_dirty(701, 1) || chunk->slice_dirty != 7 || chunk->seam_dirty) return 8;
	cancel_slice_mesh(chunk);
	if (mesh_chunk) return 9;
	chunk->valid = 0;
	mark_chunk_slices(chunk, 8, 1);
	if (promote_seam_dirty(2000, 1)) return 10;
	chunk->light_cursor = 0;
	for (int step = 0; step <= LIGHT_FEED_STEPS + LIGHT_SIDE_STEPS; ++step) {
		if (!light_init_step(chunk) || chunk->light_cursor != step + 1 || light_initializing) return 11;
	}
	flood_pending = 1;
	if (!light_init_step(chunk) || light_initializing || chunk->light_cursor != 21) return 12;
	flood_pending = 0;
	if (light_init_step(chunk) || light_initializing || chunk->light_cursor != 21) return 13;
	puts("seam coalescing cases passed");
	return 0;
}
"""

with tempfile.TemporaryDirectory() as directory:
	executable = pathlib.Path(directory) / "seam_coalescing_test"
	subprocess.run(["cc", "-std=c99", "-O2", "-Wall", "-Werror", "-x", "c", "-", "-o", str(executable)],
		input=source, text=True, check=True)
	subprocess.run([str(executable)], check=True)