#pragma once
#include "common.h"
#include "blocks.h"

/* Hot per-cell accessors, kept inline so worldgen and lighting loops do not pay a call per block. */
static inline u8 chunk_block(const WorldChunk *chunk, int local_x, int y, int local_z)
{
	return chunk->blocks[local_x][y][local_z];
}

static inline void chunk_set_block(WorldChunk *chunk, int local_x, int y, int local_z, u8 block)
{
	chunk->blocks[local_x][y][local_z] = block;
}

void configure_game_viewport(void);
/* Floor division by CHUNK_SIZE, which is 16. Inline because every cell lookup across chunks starts here. */
_Static_assert(CHUNK_SIZE == 16, "chunk_coordinate shifts by 4");
static inline int chunk_coordinate(int world_coordinate) { return world_coordinate >> 4; }
WorldChunk *find_slot(int chunk_x, int chunk_z);
WorldChunk *find_chunk(int chunk_x, int chunk_z);
WorldChunk *find_loaded_chunk(int chunk_x, int chunk_z);
int chunk_tree_neighbourhood_ready(WorldChunk *chunk);
void mark_seams_dirty(int chunk_x, int chunk_z);
void mark_all_loaded_dirty(void);
void mark_chunk_slices(WorldChunk *chunk, u32 slice_bits, int defer);
int record_block_edit(int x, int y, int z, u8 block);
void rebuild_block_edit_index(void);
int first_chunk_edit(int chunk_x, int chunk_z);
int next_chunk_edit(int entry);
void reset_block_edits(void);
u8 block_at(int world_x, int y, int world_z);
extern GXColor frame_daylight_color;
extern GXColor frame_sky_color;
extern GXColor frame_water_fog_color;
extern int frame_underwater;
extern int frame_in_lava;
extern const int neighbour_offsets[6][3] ;
extern LightQueue light_add_queue;
extern LightQueue light_remove_queue;
static inline int light_passable(int block) { return !blocks_light(block); }
