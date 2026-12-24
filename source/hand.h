#pragma once

#include "common.h"

/* What is drawn before the eyes in first person: the arm or the held item, unless with_hand is 0, and the flames of a burning player. */
void draw_first_person_view(int with_hand);
/* Advances the swing and equip animations by ticks of simulation. Call once per frame. */
void hand_update(f32 ticks);
/* Where the tip of the cast fishing rod is, in view space, as the hand draws it. */
void hand_rod_tip(f32 out[3]);
/* Starts the arm swing for a mine, punch or place. */
void hand_swing(void);
f32 hand_swing_amount(void); /* 0 to 1 through the swing */
