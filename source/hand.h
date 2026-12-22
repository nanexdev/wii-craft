#pragma once

#include "common.h"

/* Draws the skinned first-person arm and the held block or item. */
void draw_first_person_hand(void);
/* Advances the swing and equip animations by ticks of simulation. Call once per frame. */
void hand_update(f32 ticks);
/* Where the tip of the cast fishing rod is, in view space, as the hand draws it. */
void hand_rod_tip(f32 out[3]);
/* Starts the arm swing for a mine, punch or place. */
void hand_swing(void);
f32 hand_swing_amount(void); /* 0 to 1 through the swing */
