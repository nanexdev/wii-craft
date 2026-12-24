#pragma once
#include "common.h"

void survival_mine(u32 held, f32 seconds);
extern const ButtonMap wpad_map[13] ;
extern const ButtonMap pad_map[10] ;
void reset_survival_state(void);
void reset_place_state(void);
void update_survival(f32 dt);
void player_revive(void);
extern f32 player_air;
#define PLAYER_AIR_MAX 300.0f
