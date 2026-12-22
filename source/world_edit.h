#pragma once
#include "common.h"

void queue_fluid_neighbors(int kind, int x, int y, int z);
void set_block(int world_x, int y, int world_z, BlockId block);
int kind_amount(int kind, int block);
void process_fluid_queues(u32 budget_us);
void queue_boundary_water(int chunk_x, int chunk_z);
void defer_boundary_water(int chunk_x, int chunk_z);
int plant_can_stand(int block, int x, int y, int z);
