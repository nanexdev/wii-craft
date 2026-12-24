#pragma once
#include "common.h"

/* The third person views of 1.7.10 (F5): behind the player, or in front looking back. */
enum { VIEW_FIRST, VIEW_BACK, VIEW_FRONT, VIEW_COUNT };
extern int view_mode;

void view_cycle(void);
void player_view_update(f32 ticks);
/* Around the world's drawing: the eye and look are moved to the camera, then put back. */
void camera_begin(void);
void camera_end(void);
void player_view_draw(void);
void player_view_portrait(f32 x, f32 y, f32 z, f32 unit_x, f32 unit_y, f32 across, f32 up); /* in the inventory screens */
/* Seen from outside, where the body holds the rod, for the fishing line; 0 in first person. */
int player_view_rod_tip(f32 out[3]);
