#include <math.h>
#include <stdlib.h>
#include <ogc/lwp_watchdog.h>
#include "spawn.h"
#include "blocks.h"
#include "chunks.h"
#include "gameplay.h"
#include "genlayer.h"
#include "gui.h"
#include "javarand.h"
#include "menu.h"
#include "mesh.h"
#include "sound.h"
#include "state.h"
#include "terrain.h"
#include "world.h"
#include "worldgen.h"

#define SEARCH_RANGE 256 /* findBiomePosition: blocks each way from the origin */
#define SCATTER 10 /* EntityPlayerMP: max(5, spawn protection 16 - 6) */
#define SETTLE_MS 5000

static u64 settle_from;

/* WorldChunkManager.allowedBiomes: forest, plains, taiga, taiga hills, forest hills, jungle, jungle hills (legacy ids). */
static int is_spawn_biome(int id)
{
	return id == 1 || id == 4 || id == 5 || id == 18 || id == 19 || id == 21 || id == 22;
}

/* WorldProvider.canCoordinateBeSpawn: the ground at sea level or above is grass. Read from the terrain so building on it later does not move the spawn. */
static int grass_at(int x, int z)
{
	int heights[RING_SIDE][RING_SIDE], cx = chunk_coordinate(x), cz = chunk_coordinate(z), i;
	u8 biome;
	biome_blocks(x, z, 1, 1, &biome);
	for (i = 0; i < BIOME_COUNT; ++i)
		if (biome_def(i)->legacy_id == biome) break;
	if (i == BIOME_COUNT || biome_def(i)->top != BLOCK_GRASS || biome == 0 || biome == 10 || biome == 24) return 0; /* oceans have no land to stand on */
	terrain_ring_heights(cx, cz, heights);
	return heights[HEIGHT_RING + x - cx * CHUNK_SIZE][HEIGHT_RING + z - cz * CHUNK_SIZE] >= SEA_LEVEL;
}

/* For the biome presets, whose seeds were picked for this: the chunk centre above the sea nearest the origin, searched outward in rings. */
static void choose_nearest_land(void)
{
	int radius, cx, cz, best = -1, heights[RING_SIDE][RING_SIDE];
	for (radius = 0; radius <= 16 && best < 0; radius += 2)
		for (cx = -radius; cx <= radius; cx += 2)
			for (cz = -radius; cz <= radius; cz += 2) {
				int x = cx * CHUNK_SIZE + CHUNK_SIZE / 2, z = cz * CHUNK_SIZE + CHUNK_SIZE / 2;
				if (abs(cx) != radius && abs(cz) != radius) continue;
				terrain_ring_heights(cx, cz, heights);
				if (heights[HEIGHT_RING + CHUNK_SIZE / 2][HEIGHT_RING + CHUNK_SIZE / 2] <= SEA_LEVEL + 2) continue;
				if (best >= 0 && x * x + z * z >= best) continue;
				best = x * x + z * z;
				spawn_x = (f32)x + 0.5f;
				spawn_z = (f32)z + 0.5f;
			}
}

/* WorldServer.createSpawnPosition. */
void choose_spawn(void)
{
	const int first = (-SEARCH_RANGE) >> 2, side = ((SEARCH_RANGE) >> 2) - first + 1;
	JavaRandom rand;
	u8 *cells = malloc((size_t)side * side);
	int x = 0, z = 0, found = 0, k, tries;
	if (world_settings.reserved[0]) {
		free(cells);
		choose_nearest_land();
		return;
	}
	jrand_set_seed(&rand, (u64)world_seed);
	if (cells) {
		biome_cells(first, first, side, side, cells);
		for (k = 0; k < side * side; ++k) {
			if (!is_spawn_biome(cells[k]) || (found && jrand_next_int(&rand, found + 1) != 0)) continue;
			x = (first + k % side) * 4;
			z = (first + k / side) * 4;
			++found;
		}
		free(cells);
	}
	for (tries = 0; tries < 1000 && !grass_at(x, z); ++tries) {
		int a = jrand_next_int(&rand, 64), b = jrand_next_int(&rand, 64);
		x += a - b;
		a = jrand_next_int(&rand, 64);
		b = jrand_next_int(&rand, 64);
		z += a - b;
		sound_update(1);
	}
	spawn_x = (f32)x + 0.5f;
	spawn_z = (f32)z + 0.5f;
}

/* Brings the chunks about a column in behind the loading screen, so no frame stalls on them. */
static void load_around(f32 x, f32 z, const char *loading_text)
{
	player_x = x;
	player_z = z;
	player_y = SEA_LEVEL + 16.0f;
	load_chunk_window();
	wait_for_world_chunks(loading_text);
	load_world_near(SPAWN_LOAD_DISTANCE_SQ);
}

/* Feet at this height, then up until nothing is in the way. */
static void stand_at(f32 feet)
{
	player_y = feet + PLAYER_EYE_HEIGHT;
	player_reset_motion();
	unstick_player();
	settle_from = gettime();
}

static int is_leaves(int b)
{
	return b == BLOCK_LEAVES || b == BLOCK_BIRCH_LEAVES || b == BLOCK_SPRUCE_LEAVES || b == BLOCK_JUNGLE_LEAVES || b == BLOCK_ACACIA_LEAVES || b == BLOCK_DARK_OAK_LEAVES;
}

/* World.getTopSolidOrLiquidBlock: just above the highest block that stops movement, leaves aside. Water does not count. */
static int top_of_ground(int x, int z)
{
	int y;
	for (y = CHUNK_HEIGHT - 1; y > 0; --y) {
		int b = block_at(x, y, z);
		if ((block_def(b)->flags & (BF_SOLID | BF_COLLIDE)) && !is_leaves(b)) return y + 1;
	}
	return SEA_LEVEL;
}

void spawn_at_world(const char *loading_text)
{
	static JavaRandom rand;
	static int seeded;
	int x, z;
	if (!seeded) {
		jrand_set_seed(&rand, gettime());
		seeded = 1;
	}
	x = floor_to_int(spawn_x) + jrand_next_int(&rand, SCATTER * 2) - SCATTER;
	z = floor_to_int(spawn_z) + jrand_next_int(&rand, SCATTER * 2) - SCATTER;
	load_around(x + 0.5f, z + 0.5f, loading_text);
	stand_at((f32)top_of_ground(x, z));
}

/* BlockBed.func_149977_a: the first of the cells about the bed with ground under it and room for a body. */
static int beside_bed(int *out_x, int *out_z)
{
	int x, z;
	for (x = bed_x - 1; x <= bed_x + 1; ++x)
		for (z = bed_z - 1; z <= bed_z + 1; ++z) {
			if (!is_solid(block_at(x, bed_y - 1, z)) || is_solid(block_at(x, bed_y, z)) || is_solid(block_at(x, bed_y + 1, z))) continue;
			*out_x = x;
			*out_z = z;
			return 1;
		}
	return 0;
}

void respawn_player(void)
{
	static const char *const text = "Downloading terrain";
	if (bed_set) {
		int x, z;
		load_around(bed_x + 0.5f, bed_z + 0.5f, text);
		if (block_at(bed_x, bed_y, bed_z) == BLOCK_BED && beside_bed(&x, &z)) {
			player_x = x + 0.5f;
			player_z = z + 0.5f;
			stand_at(bed_y + 0.1f);
			return;
		}
		bed_set = 0;
		show_status("Your home bed was missing or obstructed");
	}
	spawn_at_world(text);
}

void spawn_settle(void)
{
	if (settle_from && ticks_to_millisecs(diff_ticks(settle_from, gettime())) < SETTLE_MS) unstick_player();
	else settle_from = 0;
}
