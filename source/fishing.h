#pragma once
#include "common.h"

/* The fishing rod: ItemFishingRod and EntityFishHook from 1.7.10. There is one hook, the player's. */
void fishing_reset(void);
int fishing_active(void);
void fishing_use(void); /* a use press with the rod: casts, or reels in */
void fishing_update(f32 ticks);
void fishing_draw(void); /* the bobber and its line */
