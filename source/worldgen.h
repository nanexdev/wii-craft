#pragma once
#include "common.h"

u32 noise_hash(int x, int z);
void apply_block_edits(WorldChunk *chunk);
const BiomeDef *biome_def(int biome);
int carve_chunk_step(WorldChunk *chunk);
void place_ore_spec(WorldChunk *chunk, int spec);
void record_root_blocks(WorldChunk *chunk);
int decorate_chunk_step(WorldChunk *chunk);
int retree_chunk_step(WorldChunk *chunk);
void retree_chunk_finish(WorldChunk *chunk);
