#pragma once
#include "common.h"

/* Lava runs faster and farther in the Nether. Call when the dimension changes. */
void set_fluid_rules(void);
/* Water poured out in the Nether: a hiss and eight puffs, and nothing is left of it. */
void water_steams(int x, int y, int z);

void queue_fluid_neighbors(int kind, int x, int y, int z);
void set_block(int world_x, int y, int world_z, BlockId block);
int kind_amount(int kind, int block);
void process_fluid_queues(u32 budget_us);
void queue_boundary_water(int chunk_x, int chunk_z);
void defer_boundary_water(int chunk_x, int chunk_z);
int plant_can_stand(int block, int x, int y, int z);
/* The way water runs at a cell, a unit vector. 0 where there is none or it stands still. It pushes what is in it 0.014 a tick. */
int water_current(int x, int y, int z, f32 out[3]);
#define WATER_PUSH 0.014f
