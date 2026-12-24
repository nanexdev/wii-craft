#pragma once
#include "common.h"

/* The beacon, TileEntityBeacon. Its tile keeps the payment in slots[0], the chosen effects in burn (primary) and burn_max (secondary) and the levels of the pyramid under it in cook. */
void beacon_placed(int x, int y, int z);
void beacon_update(f32 ticks);
void beacon_draw(void);
int beacon_payment(int item);
/* The effects a level of pyramid opens: primary 0..4 is speed, haste, resistance, jump boost and strength. */
extern const u8 beacon_powers[5], beacon_power_level[5];
