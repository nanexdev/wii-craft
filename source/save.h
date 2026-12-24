#pragma once
#include "common.h"

extern const char *const game_mode_names[GAME_MODE_COUNT] ;
extern const char *const difficulty_names[DIFFICULTY_COUNT] ;
u32 make_world_seed(void);
void scan_saved_worlds(void);
void reset_world_state(void);
int save_world(void);
int load_world(u32 seed);
int switch_dimension(int dimension, int forced); /* leaves the player where they are: see portal.h for travelling */
int delete_world(u32 seed);
void load_options(void);
int save_options(void);
