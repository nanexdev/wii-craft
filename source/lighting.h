#pragma once
#include "common.h"

int block_emission(int block);
int light_level_at(int channel, int world_x, int y, int world_z);
extern u8 light_curve_lut[16];
void update_light_curve(void);
u8 light_curve(int level);
GXColor light_color_at(int world_x, int y, int world_z);
extern u64 day_epoch;
int sky_subtracted(void); /* World.skylightSubtracted: the levels the hour, rain and thunder take off the sky's light */
extern f32 frame_sun_dir[3];
GXColor scale_color(GXColor color, f32 scale);
/* Light multiplier per face, in face order top, bottom, +z, -z, -x, +x. */
extern const f32 face_shades[6];
/* Applies a face shade and biome tint to the light, with full alpha. */
GXColor shade_colour(GXColor light, f32 shade, u32 rgb);
void update_daylight(void);
f32 day_phase(void); /* time of day in [0, 1): 0 dawn, 0.25 noon */
f32 daylight_level(f32 phase); /* how bright the sky is at that time, 0 to 1 */
void update_eye_fluid(void);
void mark_neighbourhood_dirty(int world_x, int world_z);
void light_relight_cell(int channel, int world_x, int y, int world_z);
int light_init_step(WorldChunk *chunk);
/* Puts light in a cell that began to glow outside of play. It spreads when light_spread_raised is called until it returns 0. */
void light_raise(WorldChunk *chunk, int local_x, int y, int local_z, int level);
int light_spread_raised(void);
