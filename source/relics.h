#pragma once
#include "common.h"

/* Paintings, item frames, filled maps and firework rockets: the items of 1.7.10 that put something in the world or on the screen. */
#define HANGING_MAX 64
#define MAP_MAX 8
#define MAP_SIDE 128
#define MAP_ZOOM 128 /* in a map stack's wear: a zoom still to be made from the map in the low bits */

/* As saved. A painting's x, y, z is its lowest cell at the viewer's left, in front of the wall. */
typedef struct {
	s32 x, y, z;
	u8 active, kind, face, art; /* face: 2 to 5, the way it looks. art: a painting's picture, or a frame's quarter turns */
	ItemStack held; /* a frame's item */
} Hanging;

typedef struct {
	s32 x, z;
	u8 used, scale, spare[2];
	u8 pixels[MAP_SIDE * MAP_SIDE]; /* colour * 4 + shade, 0 for unexplored */
} MapData;

void relics_reset(void);
void maps_reset(void); /* maps go through portals with the player, the rest stays */
int relics_load_textures(void);
void relics_update(f32 ticks);
void relics_draw(void);
void relics_draw_map(f32 x, f32 y, f32 size); /* on the HUD, for the held map */
/* Using the held item: paintings, frames, empty maps and rockets. 1 when the press was used. */
int relics_use_item(int pressed);
int relics_in_view(void); /* a painting or frame is under the crosshair */
void relics_attack_view(void);
int relics_use_view(void);
int relics_segment_hit(const f32 a[3], const f32 b[3], f32 margin, f32 *t); /* as boats_segment_hit */
void relics_knock(int index); /* any blow takes the item out of a frame, or the hanging off its wall */
int relics_place_of(int index, f32 at[3]);
void rocket_launch(f32 x, f32 y, f32 z, const ItemStack *stack);

int hangings_pack(Hanging *out);
void hangings_unpack(const Hanging *in, int count);
int maps_pack(MapData *out);
void maps_unpack(const MapData *in, int count);
