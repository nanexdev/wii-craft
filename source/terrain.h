#pragma once
#include "common.h"

/* Fills the chunk's blocks and biomes. tops receives the surface height of each column, heights the surface of the ring of RING_SIDE
 * columns around the chunk (HEIGHT_RING wide), which plants use to check neighbours. */
int terrain_chunk_step(WorldChunk *chunk);

/* Surface heights of the ring around a chunk, without filling blocks. */
void terrain_ring_heights(int chunk_x, int chunk_z, int heights[RING_SIDE][RING_SIDE]);

/* Surface height of one column from the noise alone. */
int terrain_height_at(int wx, int wz);

/* Computes one cold density column of the ring around a chunk. Returns 0 when the ring is fully cached. */
int terrain_prefetch_step(int chunk_x, int chunk_z);
