#pragma once

#include "common.h"

/* Draws the skinned first-person arm and the held block or item. */
void draw_first_person_hand(void);
/* Advances the swing and equip animations by ticks of simulation. Call once per frame. */
void hand_update(f32 ticks);
/* Starts the arm swing for a mine, punch or place. */
void hand_swing(void);
