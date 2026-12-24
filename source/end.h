#pragma once
#include "common.h"

/*
 * The End of Minecraft 1.7.10, ChunkProviderEnd: one island of end stone in nothing, with obsidian pillars on it. It takes the place of terrain.c
 * and worldgen.c while the player is there. Heights are the game's own.
 *
 * The island is the same as the game's for a seed. The pillars follow its rules from a stream of their own: the game draws them from one that
 * depends on the order chunks were visited in.
 */

#define END_SOURCES 4 /* chunks whose pillars can reach into one: itself and those before it */

/* One part of a cold density column for the chunk. 0 when all are there. */
int end_prefetch_step(int chunk_x, int chunk_z);
/* For land drawn far off, see farland.c. Where the island begins and ends at a place, whose nodes end_prefetch_step has made. 0 when there is only the void. */
int end_far_column(f32 x, f32 z, f32 *top, f32 *bottom);
int end_far_void(int chunk_x, int chunk_z); /* no part of the island is in the chunk or next to it */
/* Half of the fill. 0 when done. */
int end_terrain_step(WorldChunk *chunk);
int end_decorate_step(WorldChunk *chunk);

typedef struct {
	int x, y, z; /* the middle of its lowest layer */
	int height, radius;
} EndPillar;
/* The pillar a chunk brings, whose middle lies 8 to 23 blocks from its corner. 0 when it has none. */
int end_pillar(int chunk_x, int chunk_z, EndPillar *out);
