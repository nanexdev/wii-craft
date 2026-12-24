#pragma once
#include "common.h"

/* Farming: hoes make farmland, seeds and vegetables plant crops on it, crops grow by random ticks, bone meal speeds them up. */
void farm_register(int x, int y, int z);
void farm_rescan(void); /* after a world loads: finds farmland and crops among the block edits */
void farm_update(f32 ticks);
/* A random tick of a cane or cactus the land came with: those are not on the list of growing cells. */
void farm_wild_tick(int block, int x, int y, int z);
int farm_use_hoe(int x, int y, int z);
int farm_plant(int item, int x, int y, int z); /* x, y, z is the air cell above the farmland */
int farm_bonemeal(int x, int y, int z);
int farm_is_crop(int block);
int farm_is_grower(int block); /* saplings, sugar cane, cactus */
int crop_tile(int block, int age); /* atlas tile of a crop at an age */
void farm_harvest(int block, int x, int y, int z); /* the drops of a broken crop */
void farm_trample(int x, int y, int z, f32 fall); /* a landing on farmland */
