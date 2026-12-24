#include "effects.h"
#include "items.h"
#include "gameplay.h"
#include "particles.h"
#include "state.h"
#include <string.h>

Effect effects[FX_COUNT];
f32 absorption;

void effect_add(int id, int ticks, int amp)
{
	if (id <= FX_NONE || id >= FX_COUNT) return;
	if (id == FX_HEAL) {
		health += (f32)(4 << amp);
		if (health > HEALTH_MAX) health = HEALTH_MAX;
		return;
	}
	if (id == FX_HARM) {
		hurt_player_raw((f32)(6 << amp));
		return;
	}
	/* a stronger effect replaces a weaker one, a longer one of the same strength extends it */
	if (effects[id].ticks > 0 && (effects[id].amp > amp || (effects[id].amp == amp && effects[id].ticks >= ticks))) return;
	effects[id].ticks = ticks;
	effects[id].amp = (s8)amp;
	if (id == FX_ABSORPTION) absorption = (f32)(4 * (amp + 1));
}

int effect_amp(int id)
{
	return effects[id].ticks > 0 ? effects[id].amp : -1;
}

void effects_clear(void)
{
	memset(effects, 0, sizeof effects);
	absorption = 0.0f;
}

/* PotionHelper.calcPotionLiquidColor: the mean of the colours of all that works on the player, each counted once a level. 0 with none. */
static u32 effects_colour(void)
{
	static const u32 colour[FX_COUNT] = { 0, 0x7CAFC6, 0x5A6C81, 0xD9C043, 0x4A4217, 0x932423, 0xF82423, 0x430A09, 0x786297, 0x551D4A, 0xCD5CAB, 0x99453A,
		0xE49A3A, 0x2E5299, 0x7F8392, 0x1F1F23, 0x1F1FA1, 0x587653, 0x484D48, 0x4E9331, 0x352A27, 0xF87D23, 0x2552A5 };
	u32 r = 0, g = 0, b = 0, n = 0;
	int id;
	for (id = 1; id < FX_COUNT; ++id) {
		u32 weight = (u32)(effects[id].amp + 1);
		if (effects[id].ticks <= 0) continue;
		r += (colour[id] >> 16 & 255u) * weight;
		g += (colour[id] >> 8 & 255u) * weight;
		b += (colour[id] & 255u) * weight;
		n += weight;
	}
	return n ? (r / n) << 16 | (g / n) << 8 | b / n : 0;
}

/* EntityLivingBase.updatePotionEffects: swirls round the body every other tick, or one tick in fifteen when unseen */
static void effect_swirls(void)
{
	static u32 seed = 0x3C6EF372u;
	const u32 colour = effects_colour();
	f32 r[3];
	int i;
	if (!colour) return;
	for (i = 0; i < 3; ++i) {
		seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
		r[i] = (f32)(seed >> 8) * (1.0f / 16777216.0f);
	}
	seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
	if ((seed >> 8) % (effects[FX_INVIS].ticks > 0 ? 15u : 2u)) return;
	spawn_spell(player_x + (r[0] - 0.5f) * PLAYER_RADIUS * 2.0f, player_y - PLAYER_EYE_HEIGHT + r[1] * PLAYER_HEIGHT, player_z + (r[2] - 0.5f) * PLAYER_RADIUS * 2.0f, 0.0f, 0.0f, 0.0f, colour, 0);
}

static int due(int id, int base)
{
	int interval = base >> effects[id].amp;
	if (interval < 1) interval = 1;
	return effects[id].ticks % interval == 0;
}

void effects_update(f32 ticks)
{
	static f32 carry;
	int steps, id;
	if (spectator_mode) return;
	carry += ticks;
	steps = (int)carry;
	carry -= (f32)steps;
	if (steps > 10) steps = 10;
	while (steps-- > 0) {
		effect_swirls();
		for (id = 1; id < FX_COUNT; ++id) {
			if (effects[id].ticks <= 0) continue;
			switch (id) {
			case FX_REGEN: if (health < HEALTH_MAX && due(id, 50)) health += 1.0f; break;
			case FX_POISON: if (health > 1.0f && due(id, 25)) hurt_player_raw(1.0f); break;
			case FX_WITHER: if (due(id, 40)) hurt_player_raw(1.0f); break;
			case FX_HUNGER: exhaustion += 0.025f * (f32)(effects[id].amp + 1); break;
			default: break;
			}
			if (--effects[id].ticks <= 0 && id == FX_ABSORPTION) absorption = 0.0f;
		}
	}
	if (health > HEALTH_MAX) health = HEALTH_MAX;
}

f32 effect_speed_scale(void)
{
	f32 scale = 1.0f;
	if (effect_amp(FX_SPEED) >= 0) scale *= 1.0f + 0.2f * (f32)(effects[FX_SPEED].amp + 1);
	if (effect_amp(FX_SLOWNESS) >= 0) scale *= 1.0f - 0.15f * (f32)(effects[FX_SLOWNESS].amp + 1);
	return scale < 0.0f ? 0.0f : scale;
}

f32 effect_dig_scale(void)
{
	f32 scale = 1.0f;
	if (effect_amp(FX_HASTE) >= 0) scale *= 1.0f + 0.2f * (f32)(effects[FX_HASTE].amp + 1);
	if (effect_amp(FX_FATIGUE) >= 0) scale *= 1.0f - 0.2f * (f32)(effects[FX_FATIGUE].amp + 1);
	return scale < 0.05f ? 0.05f : scale;
}

f32 effect_attack(f32 base)
{
	/* Weakness takes half a point a level off the attack attribute, then Strength adds 130 per cent a level */
	if (effect_amp(FX_WEAKNESS) >= 0) base -= 0.5f * (f32)(effects[FX_WEAKNESS].amp + 1);
	if (base < 0.0f) base = 0.0f;
	if (effect_amp(FX_STRENGTH) >= 0) base *= 1.0f + 1.3f * (f32)(effects[FX_STRENGTH].amp + 1);
	return base;
}

void effect_icon(int id, int *col, int *row)
{
	static const u8 icon[FX_COUNT][2] = {
		{0, 0}, {0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}, {0, 3}, {1, 3}, {2, 1}, {3, 1}, {7, 0}, {6, 1},
		{7, 1}, {0, 2}, {0, 1}, {5, 1}, {4, 1}, {1, 1}, {5, 0}, {6, 0}, {1, 2}, {2, 2}, {2, 2}
	};
	*col = icon[id][0];
	*row = icon[id][1];
}
