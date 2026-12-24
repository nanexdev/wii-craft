#pragma once
#include "common.h"

void update_target(void);
void interact_with_target(u32 pressed, u32 held, f32 seconds);
int solid_at(int x, int y, int z);
void player_struck(void); /* by lightning */
const char *placeable_block_name(int block);
void player_dismount_beside(f32 x, f32 y, f32 z, f32 top);
void player_teleport(f32 x, f32 feet, f32 z);
int hurt_player(f32 amount); /* 1 when the hit counted: armour and resistance apply */
extern int bed_set, bed_x, bed_y, bed_z; /* respawn point set by sleeping */
void update_sleep(f32 ticks);
int player_sleeping(void);
void leave_bed(void);
int bed_safe_exit(int x, int y, int z, int *out_x, int *out_z); /* from the head half */
void jukebox_removed(int x, int y, int z, int data);
void jukebox_update(void);
f32 eating_ticks(void); /* ticks of the meal so far, 0 when not eating: drives the hand's bite animation */
f32 sleep_fade(void); /* opacity of the dark laid over the screen while sleeping */
int hurt_player_raw(f32 amount); /* the same for damage that ignores armour: falling, hunger, poison, drowning */
void player_hurt_tick(f32 ticks);
/* Collision for any body: whether a model block's boxes overlap a box in a cell, and the top of the surface under a box. */
int block_model_hits(int bx, int by, int bz, f32 x, f32 feet, f32 z, f32 hw, f32 h);
f32 body_surface_below(f32 x, f32 feet, f32 z, f32 hw);
void player_knockback(f32 from_x, f32 from_z);
/* Adds motion to the player, as an explosion does. */
void player_push(f32 vx, f32 vy, f32 vz);
/* Camera roll of the hit just taken, radians (EntityRenderer.hurtCameraEffect). */
f32 player_hurt_roll(void);
f32 player_hurt_tilt(void);
int player_sprinting(void);
int player_can_crit(void); /* falling free: off the ground, out of water and off any ladder */
int player_sneaking(void);
/* The head is inside an opaque block. */
int player_in_block(void);
void player_stop_sprint(void);
f32 difficulty_scaled_damage(f32 amount);
extern f32 player_burn_ticks;
void update_player(const InputState *in);
void unstick_player(void);
int player_blocking(void);
void update_blocking(u32 held); /* raises or lowers a sword, once the target is known */
void player_reset_motion(void);
void player_arrive(void); /* through a portal: standing still, but still on fire if so */
void set_spectator_mode(int on);
void update_view_fov(void);
void place_player(f32 x, f32 z);
int facing_to_player(void); /* the face number of the side turned to the player, for placing furnaces and chests */
void play_note(int x, int y, int z); /* a note block sounds */
