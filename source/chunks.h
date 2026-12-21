#pragma once
#include "common.h"

void generate_chunk_terrain(WorldChunk *chunk);
void generate_chunk_carve(WorldChunk *chunk);
void generate_chunk_decorate(WorldChunk *chunk);
void unload_chunk(WorldChunk *chunk);
void load_chunk_window(void);
f32 surface_height_at(int x, int z);
