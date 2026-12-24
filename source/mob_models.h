#pragma once
#include "common.h"

/* The vanilla box unwrap, shared by the entity models. Corner bits of a box are x = 1, y = 2, z = 4. */
extern const u8 model_box_corners[6][4];
void model_box_uv(f32 u, f32 v, f32 w, f32 h, f32 d, int face, f32 tex_w, f32 tex_h, f32 uv[4][2]);

/* The player's own body as seen in third person. Angles in radians, the game's own sense; head_turn is the body's yaw less the look's. */
typedef struct {
	f32 x, y, z, body_yaw, head_turn, head_pitch, walk, walk_amount, age, swing;
	u8 sneaking, riding, blocking, aiming, invisible;
	s8 armour[4]; /* material of the helmet, chestplate, leggings and boots, -1 for none */
	u32 dye[4]; /* the colour of a dyed leather piece, 0 for one that is not */
	int held, held_wear, held_tag, head_block;
	const u8 *held_ench;
} PlayerPose;
void draw_player_model(const PlayerPose *p);
/* The same in a screen, unit_x and unit_y to a block, feet at x, y, z in view space, tilted back by some degrees and fully lit. */
void draw_player_model_flat(const PlayerPose *p, f32 x, f32 y, f32 z, f32 unit_x, f32 unit_y, f32 tilt);
