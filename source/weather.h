#pragma once
#include "common.h"

/* Rain, snow and thunder as 1.7.10 runs them: WorldInfo's timers, the sky going dark, lightning, and snow and ice settling in cold biomes. */
typedef struct {
	s32 rain_ticks, thunder_ticks;
	u8 raining, thundering, pad[2];
} WeatherRecord;

void weather_reset(void);
int weather_load_textures(void);
void weather_update(f32 ticks);
void weather_draw(void);
void weather_clear(void); /* a night slept through */
f32 weather_rain(void); /* 0 to 1 */
f32 weather_thunder(void); /* 0 to 1 */
f32 weather_flash(void); /* above 0 while lightning lights the sky */
/* What falls on a cell while it rains, by biome and height: 0 nothing, 1 rain, 2 snow. */
int weather_precip(int x, int y, int z);
/* 1 when rain reaches this cell right now. */
int weather_rains_on(int x, int y, int z);
void weather_save(WeatherRecord *out);
void weather_load(const WeatherRecord *in);
