#pragma once
#include "common.h"

void generate_chunk_terrain(WorldChunk *chunk);
void generate_chunk_carve(WorldChunk *chunk);
void generate_chunk_decorate(WorldChunk *chunk);
void unload_chunk(WorldChunk *chunk);
void load_chunk_window(void);
void view_update(f32 ticks); /* once a frame: moves the fog to what is loaded and to what the frame can bear */
f32 surface_height_at(int x, int z);
