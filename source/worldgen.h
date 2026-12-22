#pragma once
#include "common.h"

u32 noise_hash(int x, int z);
/* Grows the tree of the sapling at a world cell. Returns 0 when there is no room. */
int grow_sapling(int x, int y, int z);
void apply_block_edits(WorldChunk *chunk);
const BiomeDef *biome_def(int biome);
/* 0xRRGGBB of a tint kind in a biome. Glass and other untinted tint layer faces are white. */
static inline u32 biome_tint(int biome, int kind) { return kind == TINT_PLAIN ? 0xFFFFFF : biome_def(biome)->tint[kind]; }
int carve_chunk_step(WorldChunk *chunk);
void place_ore_spec(WorldChunk *chunk, int spec);
void record_root_blocks(WorldChunk *chunk);
int decorate_chunk_step(WorldChunk *chunk);
int retree_chunk_step(WorldChunk *chunk);
void retree_chunk_finish(WorldChunk *chunk);
