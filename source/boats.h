#pragma once
#include "common.h"

#define BOAT_MAX 16

int boats_load_textures(void);
void boats_reset(void);
/* Runs the 20 Hz boat ticks and carries the rider. forward and strafe are the movement input, strafe positive to the left. */
void boats_update(f32 forward, f32 strafe, f32 ticks);
void boats_draw(void);
/* Places a boat where the player looks, on water or a block top, as ItemBoat does. */
void boats_place(void);
/* A boat is under the crosshair, nearer than the targeted block. */
int boats_in_view(void);
void boats_attack_view(void);
/* Gets into the boat under the crosshair. Returns 1 when the press was used. */
int boats_use_view(void);
int boats_riding(void);
/* Sneak: steps out beside the boat. */
void boats_dismount(void);
/* Forgets the rider without moving the player, for teleports and death. */
void boats_leave(void);
/* Save data, four floats a boat: position and heading. Returns the number of boats. */
int boats_pack(f32 out[BOAT_MAX][4]);
void boats_unpack(const f32 in[BOAT_MAX][4], int count);
