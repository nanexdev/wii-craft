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
/* Whether a boat stands in the way of the player's box; one it already overlaps does not. */
int boats_block(f32 x, f32 feet, f32 z);
/* The boat the segment a to b runs into, with the fraction in t, or -1; and a blow to one. */
int boats_segment_hit(const f32 a[3], const f32 b[3], f32 margin, f32 *t);
void boats_hurt(int index, f32 amount);
int boats_place_of(int index, f32 at[3]); /* 0 when there is no such boat */
void boats_push(int index, f32 vx, f32 vy, f32 vz);
void boats_unpack(const f32 in[BOAT_MAX][4], int count);
