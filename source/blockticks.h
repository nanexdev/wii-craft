#pragma once
#include "common.h"

/* Blocks that move or change on their own: sand, gravel and anvils fall (BlockFalling), leaves that lost their log decay
 * (BlockLeaves) and grass creeps over bare dirt (BlockGrass). */

#define FALL_MAX 96

typedef struct {
	u8 active, block, data;
	s32 x, z;
	f32 y, vy, start; /* y is the underside */
} FallingBlock;

extern FallingBlock falling_blocks[FALL_MAX];

/* One leaf waiting for its decay check, as saved. */
typedef struct {
	s32 x, z;
	u8 y, pad[3];
} DecayCell;

#define DECAY_MAX 1536

void blockticks_reset(void);
/* Called for every block the game changes. */
void blockticks_changed(int x, int y, int z, int old, int block);
void blockticks_update(f32 ticks);
/* Puts every falling block down where it would land, so a save holds it. */
void blockticks_settle(void);
int is_leaf_block(int block);
int is_log_block(int block);
int leaf_decay_pack(DecayCell *out);
void leaf_decay_load(const DecayCell *in, int count);
void dragon_egg_teleport(int x, int y, int z);
