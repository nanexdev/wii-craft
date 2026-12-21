#pragma once
#include "common.h"

/* Ambient water and lava: random flowing-water and lava sounds, and lava sparks, around the player. Call once per frame in the game loop. */
void update_ambience(f32 ticks);
/* Sets a cell on fire with a fresh age, as flint and steel and the fire charge do. */
void fire_light(int x, int y, int z);
