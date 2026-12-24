#pragma once
#include "common.h"
#include "javarand.h"

/* Fills the chunk's blocks and biomes. tops receives the surface height of each column, heights the surface of the ring of RING_SIDE
 * columns around the chunk (HEIGHT_RING wide), which plants use to check neighbours. */
int terrain_chunk_step(WorldChunk *chunk);

/* Surface heights of the ring around a chunk, without filling blocks. */
void terrain_ring_heights(int chunk_x, int chunk_z, int heights[RING_SIDE][RING_SIDE]);

/* Surface height of one column from the noise alone. */
int terrain_height_at(int wx, int wz);

/* For land drawn far off, see farland.c. The top of the land over node (nx, nz), which lies at block nx * 4, nz * 4: what is below it is solid. cells is the 5 by 5 biome cells round the node as biome_cells gives them.
 * slope is how fast the density changes there: between nodes the land's height is the mean of theirs, each counted by its slope. */
f32 terrain_far_height(int nx, int nz, const u8 *cells, f32 *slope);
int terrain_biome(int legacy); /* the Biome of a 1.7.10 id */
int terrain_far_top(int biome, int wx, int wz, int y); /* the block that covers land whose highest block is at y */

/*
 * The Nether's terrain, and the End's, need the same tables as this one, some hundreds of kilobytes, and a world is in one dimension at a time: so it borrows
 * them. columns holds density columns by COL_SLOT, tagged as here.
 */
typedef struct {
	OctaveNoise *min, *max, *main, *patches, *depth;
	f64 (*columns)[CHUNK_HEIGHT / 8 + 1];
	int *column_x, *column_z;
	u8 *column_valid;
} TerrainLoan;
#define COL_CACHE_SIDE 64
#define COL_CACHE_MASK (COL_CACHE_SIDE - 1)
#define COL_SLOT(nx, nz) ((((nx) & COL_CACHE_MASK) * COL_CACHE_SIDE) + ((nz) & COL_CACHE_MASK))
/* 1 when the tables were the Overworld's or another world's until now, and are to be made anew. */
int terrain_borrow(TerrainLoan *loan);

/* Computes one cold density column of the ring around a chunk. Returns 0 when the ring is fully cached. */
int terrain_prefetch_step(int chunk_x, int chunk_z);
