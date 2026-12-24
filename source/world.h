#pragma once
#include "common.h"
#include "blocks.h"

/* Hot per-cell accessors, kept inline so worldgen and lighting loops do not pay a call per block. */
/* The ids behind the cells of CELL_FIXED and up, see common.h. */
BlockId chunk_block_high(const WorldChunk *chunk, int local_x, int y, int local_z, int cell);
void chunk_set_block_high(WorldChunk *chunk, int local_x, int y, int local_z, BlockId block);

static inline BlockId chunk_block(const WorldChunk *chunk, int local_x, int y, int local_z)
{
	int cell = chunk->blocks[local_x][y][local_z];
	return cell < CELL_FIXED ? (BlockId)cell : chunk_block_high(chunk, local_x, y, local_z, cell);
}

static inline void chunk_set_block(WorldChunk *chunk, int local_x, int y, int local_z, BlockId block)
{
	if (block < BLOCK_COUNT) chunk->blocks[local_x][y][local_z] = (u8)block;
	else chunk_set_block_high(chunk, local_x, y, local_z, block);
}

void configure_game_viewport(void);
/* Floor division by CHUNK_SIZE, which is 16. Inline because every cell lookup across chunks starts here. */
_Static_assert(CHUNK_SIZE == 16, "chunk_coordinate shifts by 4");
static inline int chunk_coordinate(int world_coordinate) { return world_coordinate >> 4; }
int load_radius(void); /* of the window, in chunks */
int chunk_in_play_circle(int chunk_x, int chunk_z);
WorldChunk *find_slot(int chunk_x, int chunk_z); /* in whatever state, also while the window moves */
WorldChunk *find_chunk(int chunk_x, int chunk_z); /* in play and finished */
WorldChunk *find_ready_chunk(int chunk_x, int chunk_z); /* finished, also those that are only drawn */
WorldChunk *find_loaded_chunk(int chunk_x, int chunk_z);
int chunk_in_play(f32 x, f32 z); /* the chunk over a place is in play, finished or not */
int chunk_tree_neighbourhood_ready(WorldChunk *chunk);
void mark_seams_dirty(int chunk_x, int chunk_z);
void mark_all_loaded_dirty(void);
void mark_chunk_slices(WorldChunk *chunk, u32 slice_bits, int defer);
int block_edit_at(int x, int y, int z); /* the block an edit put there, or -1. Works for places that are not loaded. */
int block_edited(int x, int y, int z); /* whether the player or a structure has set this cell */
int record_block_edit(int x, int y, int z, BlockId block);
void rebuild_block_edit_index(void);
int first_chunk_edit(int chunk_x, int chunk_z);
int next_chunk_edit(int entry);
void reset_block_edits(void);
BlockId block_at(int world_x, int y, int world_z);
int ground_ready(f32 x, f32 z, f32 reach); /* the blocks within reach of x, z exist; before that they all read as air */
extern GXColor frame_daylight_color;
extern GXColor frame_sky_color;
extern GXColor frame_water_fog_color;
extern int frame_underwater;
extern int frame_in_lava;
extern const int neighbour_offsets[6][3] ;
extern LightQueue light_add_queue;
extern LightQueue light_remove_queue;
static inline int light_passable(int block) { return !blocks_light(block); }
