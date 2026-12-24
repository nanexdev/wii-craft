#pragma once
#include "common.h"

/*
 * The Nether of Minecraft 1.7.10, ChunkProviderHell. It takes the place of terrain.c and most of worldgen.c while the player is there. Heights are
 * the game's own, unlike the Overworld's: the lava stands up to NETHER_SEA and the roof is bedrock at 127.
 *
 * Terrain, surface, caves and fortresses are the same as the game's for a seed. What grows on them (glowstone, fire, mushrooms, quartz, lava springs)
 * is placed by the game's rules but from streams of its own: the game draws it from a stream that depends on the order chunks were visited in.
 */

/* One part of a cold density column of the chunk. 0 when all are there. */
int nether_prefetch_step(int chunk_x, int chunk_z);
/* A quarter of the fill, the surface noise, or one row of the surface. 0 when done. */
int nether_terrain_step(WorldChunk *chunk);
/* Keeps what stands before the decorations, which neighbours read. Called when caves and fortresses are in. */
void nether_snapshot(WorldChunk *chunk);
int nether_decorate_step(WorldChunk *chunk);
const char *nether_decorate_name(const WorldChunk *chunk);
/* Glowstone of neighbours that were not there yet when the chunk was decorated. 0 when done. */
int nether_regrow_step(WorldChunk *chunk);
