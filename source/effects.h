#pragma once
#include "common.h"

/* Status effects of the player, numbered as vanilla's potion ids. */
enum {
	FX_NONE, FX_SPEED, FX_SLOWNESS, FX_HASTE, FX_FATIGUE, FX_STRENGTH, FX_HEAL, FX_HARM, FX_JUMP, FX_NAUSEA, FX_REGEN, FX_RESIST,
	FX_FIRE_RES, FX_WATER_BREATH, FX_INVIS, FX_BLIND, FX_NIGHT_VISION, FX_HUNGER, FX_WEAKNESS, FX_POISON, FX_WITHER, FX_HEALTH_BOOST, FX_ABSORPTION, FX_COUNT
};

typedef struct {
	s32 ticks;
	s8 amp;
} Effect;

extern Effect effects[FX_COUNT];
extern f32 absorption; /* yellow hearts left, spent before health */
void effect_add(int id, int ticks, int amp);
int effect_amp(int id); /* -1 when the effect is not active */
void effects_clear(void);
void effects_update(f32 ticks);
f32 effect_speed_scale(void); /* walking speed factor from speed and slowness */
f32 effect_dig_scale(void); /* mining speed factor from haste and fatigue */
f32 effect_damage_scale(void); /* attack damage factor from strength and weakness */
/* Status icon cell in the inventory sheet for an effect, as column and row of 18 texel icons. */
void effect_icon(int id, int *col, int *row);
