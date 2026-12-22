/* EntityPainting, EntityItemFrame, ItemMap with MapData, and EntityFireworkRocket of 1.7.10. */
#include "relics.h"
#include "blocks.h"
#include "enchant.h"
#include "gameplay.h"
#include "gui.h"
#include "hand.h"
#include "items.h"
#include "lighting.h"
#include "mobs.h"
#include "mob_models.h"
#include "particles.h"
#include "render.h"
#include "sd_assets.h"
#include "sound.h"
#include "state.h"
#include "survival.h"
#include "world.h"
#include <malloc.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define ROCKET_MAX 12
#define REACH 4.5f
enum { HANG_PAINTING, HANG_FRAME };

/* EnumArt: size and place on the sheet, in pixels */
typedef struct { u8 w, h, u, v; } Art;
static const Art arts[] = {
	{ 16, 16, 0, 0 }, { 16, 16, 16, 0 }, { 16, 16, 32, 0 }, { 16, 16, 48, 0 }, { 16, 16, 64, 0 }, { 16, 16, 80, 0 }, { 16, 16, 96, 0 },
	{ 32, 16, 0, 32 }, { 32, 16, 32, 32 }, { 32, 16, 64, 32 }, { 32, 16, 96, 32 }, { 32, 16, 128, 32 },
	{ 16, 32, 0, 64 }, { 16, 32, 16, 64 },
	{ 32, 32, 0, 128 }, { 32, 32, 32, 128 }, { 32, 32, 64, 128 }, { 32, 32, 96, 128 }, { 32, 32, 128, 128 }, { 32, 32, 160, 128 },
	{ 64, 32, 0, 96 }, { 64, 64, 0, 192 }, { 64, 64, 64, 192 }, { 64, 64, 128, 192 }, { 64, 48, 192, 64 }, { 64, 48, 192, 112 }
};
#define ART_COUNT ((int)(sizeof arts / sizeof arts[0]))

static Hanging hangings[HANGING_MAX];
static MapData *maps[MAP_MAX];
static struct { f32 x, y, z, vx, vy, vz; int age, life, wear; u8 active; } rockets[ROCKET_MAX];
static f32 tick_part;
static u32 relic_ticks;
static int map_column;

static TPLFile art_tpl;
static GXTexObj art_tex;
static u16 *map_texels;
static GXTexObj map_tex;
static int map_shown = -1, map_stale;

/* The view direction of a face, from the wall toward the room. */
static const s8 face_x[6] = { 0, 0, 0, 0, -1, 1 }, face_z[6] = { 0, 0, 1, -1, 0, 0 };

int relics_load_textures(void)
{
	if (!sd_asset_open_tpl(&art_tpl, "painting.tpl", NULL)) return 0;
	if (TPL_GetTexture(&art_tpl, 0, &art_tex) < 0) return 0;
	GX_InitTexObjFilterMode(&art_tex, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&art_tex, GX_CLAMP, GX_CLAMP);
	return 1;
}

void relics_reset(void)
{
	int i;
	memset(hangings, 0, sizeof hangings);
	memset(rockets, 0, sizeof rockets);
	for (i = 0; i < MAP_MAX; ++i) {
		free(maps[i]);
		maps[i] = NULL;
	}
	map_shown = -1;
	tick_part = 0.0f;
}

/* ---- maps ---- */

/* MapColor: the colours a map is drawn in */
static const u32 map_colours[] = { 0x000000, 0x7FB238, 0xF7E9A3, 0xA7A7A7, 0xFF0000, 0xA0A0FF, 0x007C00, 0xFFFFFF, 0xA4A8B8, 0x976D4D, 0x707070, 0x4040FF, 0x8F7748, 0xD87F33, 0x7F3F33, 0x667F33 };
enum { MC_NONE, MC_GRASS, MC_SAND, MC_CLOTH, MC_TNT, MC_ICE, MC_FOLIAGE, MC_SNOW, MC_CLAY, MC_DIRT, MC_STONE, MC_WATER, MC_WOOD, MC_ORANGE, MC_BROWN, MC_GREEN };

static int map_colour_of(int block)
{
	if (is_fluid(block)) return fluid_kind(block) == FLUID_WATER ? MC_WATER : MC_TNT;
	if (is_leaves(block)) return MC_FOLIAGE;
	switch (block) {
	case BLOCK_GRASS: return MC_GRASS;
	case BLOCK_SAND: case BLOCK_SANDSTONE: case BLOCK_GLOWSTONE: return MC_SAND;
	case BLOCK_DIRT: case BLOCK_FARMLAND: return MC_DIRT;
	case BLOCK_SNOWY_GRASS: case BLOCK_SNOW_LAYER: case BLOCK_SNOW: return MC_SNOW;
	case BLOCK_ICE: case BLOCK_PACKED_ICE: return MC_ICE;
	case BLOCK_CLAY: return MC_CLAY;
	case BLOCK_TNT: return MC_TNT;
	case BLOCK_OAK_PLANKS: case BLOCK_LOG: case BLOCK_CRAFTING_TABLE: case BLOCK_CHEST: return MC_WOOD;
	case BLOCK_PUMPKIN: case BLOCK_TERRACOTTA: case BLOCK_RED_SAND: return MC_ORANGE;
	case BLOCK_CACTUS: case BLOCK_MELON: return MC_FOLIAGE;
	default: break;
	}
	if (block >= BLOCK_WHITE_WOOL && block <= BLOCK_BLACK_WOOL) return MC_CLOTH;
	return MC_STONE;
}

/* The top block of a column that shows on a map, and its height. */
static int surface_at(int x, int z, int *height)
{
	int y, block;
	for (y = CHUNK_HEIGHT - 1; y > 0; --y) {
		block = block_at(x, y, z);
		if (block != BLOCK_AIR && (is_fluid(block) || is_solid(block) || block == BLOCK_SNOW_LAYER)) {
			*height = y;
			return block;
		}
	}
	*height = 0;
	return BLOCK_AIR;
}

/* ItemMap.updateMapData: a sixteenth of the columns each tick, within 128 blocks of the holder. */
static void survey(MapData *m, int index)
{
	int size = 1 << m->scale, px = ((floor_to_int(player_x) - m->x) >> m->scale) + MAP_SIDE / 2, pz = ((floor_to_int(player_z) - m->z) >> m->scale) + MAP_SIDE / 2;
	int reach = 128 >> m->scale, col, row;
	map_column = (map_column + 1) & 15;
	for (col = px - reach + 1; col < px + reach; ++col) {
		int last = -1;
		if ((col & 15) != map_column || col < 0 || col >= MAP_SIDE) continue;
		for (row = pz - reach - 1; row < pz + reach; ++row) {
			int x, z, height, block, shade;
			if (row < -1 || row >= MAP_SIDE) continue;
			x = m->x + (col - MAP_SIDE / 2) * size + size / 2;
			z = m->z + (row - MAP_SIDE / 2) * size + size / 2;
			if (!find_loaded_chunk(chunk_coordinate(x), chunk_coordinate(z))) { last = -1; continue; }
			block = surface_at(x, z, &height);
			shade = last < 0 || height == last ? 1 : height > last ? 2 : 0;
			last = height;
			if (row < 0 || (col - px) * (col - px) + (row - pz) * (row - pz) >= reach * reach) continue;
			{
				u8 value = (u8)(map_colour_of(block) * 4 + shade);
				if (m->pixels[row * MAP_SIDE + col] != value) {
					m->pixels[row * MAP_SIDE + col] = value;
					if (index == map_shown) map_stale = 1;
				}
			}
		}
	}
}

/* A new map centred on the grid cell the player is in, ItemEmptyMap. -1 when there is no room for one. */
static int new_map(int scale, int x, int z)
{
	int i, span = MAP_SIDE << scale;
	for (i = 0; i < MAP_MAX; ++i) {
		if (maps[i]) continue;
		maps[i] = calloc(1, sizeof *maps[i]);
		if (!maps[i]) return -1;
		maps[i]->used = 1;
		maps[i]->scale = (u8)scale;
		maps[i]->x = (s32)floorf((f32)x / (f32)span + 0.5f) * span;
		maps[i]->z = (s32)floorf((f32)z / (f32)span + 0.5f) * span;
		return i;
	}
	return -1;
}

/* The held map's number, making a crafted zoom real the first time. */
static int held_map(void)
{
	ItemStack *s = &inventory[hotbar_selection];
	int id;
	if (!s->count || s->item != ITEM_MAP) return -1;
	id = s->wear & 7;
	if (s->wear & MAP_ZOOM) {
		const MapData *from = maps[id];
		int made = from && from->scale < 4 ? new_map(from->scale + 1, from->x, from->z) : -1;
		s->wear = (u8)(made >= 0 ? made : id);
		id = s->wear;
	}
	return maps[id] ? id : -1;
}

static void upload_map(int id)
{
	const MapData *m = maps[id];
	static const u16 shades[4] = { 180, 220, 255, 135 };
	int x, y;
	if (!map_texels) {
		map_texels = memalign(32, MAP_SIDE * MAP_SIDE * 2);
		if (!map_texels) return;
		GX_InitTexObj(&map_tex, map_texels, MAP_SIDE, MAP_SIDE, GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
		GX_InitTexObjFilterMode(&map_tex, GX_NEAR, GX_NEAR);
	}
	for (y = 0; y < MAP_SIDE; ++y)
		for (x = 0; x < MAP_SIDE; ++x) {
			u8 value = m->pixels[y * MAP_SIDE + x];
			u32 rgb = value >> 2 ? map_colours[value >> 2] : 0xD6BE96; /* bare parchment */
			u32 k = value >> 2 ? shades[value & 3] : 255;
			u32 r = ((rgb >> 16) & 255) * k / 255, g = ((rgb >> 8) & 255) * k / 255, b = (rgb & 255) * k / 255;
			map_texels[((y / 4) * (MAP_SIDE / 4) + x / 4) * 16 + (y % 4) * 4 + x % 4] = (u16)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
		}
	DCFlushRange(map_texels, MAP_SIDE * MAP_SIDE * 2);
	GX_InvalidateTexAll();
	map_shown = id;
	map_stale = 0;
}

void relics_draw_map(f32 x, f32 y, f32 size)
{
	int id = held_map(), dot_x, dot_z;
	const MapData *m;
	if (id < 0) return;
	m = maps[id];
	if (map_shown != id || (map_stale && (relic_ticks & 7) == 0)) upload_map(id);
	if (!map_texels) return;
	dot_x = ((floor_to_int(player_x) - m->x) >> m->scale) + MAP_SIDE / 2;
	dot_z = ((floor_to_int(player_z) - m->z) >> m->scale) + MAP_SIDE / 2;
	gui_map(&map_tex, x, y, size, (f32)(dot_x < 0 ? 0 : dot_x >= MAP_SIDE ? MAP_SIDE - 1 : dot_x) / MAP_SIDE, (f32)(dot_z < 0 ? 0 : dot_z >= MAP_SIDE ? MAP_SIDE - 1 : dot_z) / MAP_SIDE, yaw);
}

int maps_pack(MapData *out)
{
	int i, n = 0;
	for (i = 0; i < MAP_MAX; ++i) {
		if (!maps[i]) continue;
		out[n] = *maps[i];
		out[n].spare[0] = (u8)i;
		++n;
	}
	return n;
}

void maps_unpack(const MapData *in, int count)
{
	int i;
	for (i = 0; i < count; ++i) {
		int id = in[i].spare[0];
		if (id >= MAP_MAX || maps[id] || in[i].scale > 4) continue;
		maps[id] = malloc(sizeof *maps[id]);
		if (maps[id]) *maps[id] = in[i];
	}
}

/* ---- paintings and frames ---- */

static void hang_size(const Hanging *h, int *w, int *t)
{
	*w = h->kind == HANG_PAINTING ? arts[h->art].w / 16 : 1;
	*t = h->kind == HANG_PAINTING ? arts[h->art].h / 16 : 1;
}

/* The way across a hanging as its viewer sees it: to their right. */
static void right_of(int face, int *x, int *z)
{
	*x = face_z[face];
	*z = -face_x[face];
}

static int covers(const Hanging *h, int x, int y, int z, int face)
{
	int w, t, i, rx, rz;
	if (!h->active || h->face != face) return 0;
	hang_size(h, &w, &t);
	right_of(face, &rx, &rz);
	for (i = 0; i < w; ++i)
		if (x == h->x + rx * i && z == h->z + rz * i && y >= h->y && y < h->y + t) return 1;
	return 0;
}

/* EntityHanging.onValidSurface: wall behind every cell, nothing in front of it and no other hanging there. */
static int fits(const Hanging *h, const Hanging *self)
{
	int w, t, i, j, k, rx, rz;
	hang_size(h, &w, &t);
	right_of(h->face, &rx, &rz);
	for (i = 0; i < w; ++i)
		for (j = 0; j < t; ++j) {
			int x = h->x + rx * i, y = h->y + j, z = h->z + rz * i;
			if (!is_solid(block_at(x - face_x[h->face], y, z - face_z[h->face])) || is_solid(block_at(x, y, z))) return 0;
			for (k = 0; k < HANGING_MAX; ++k)
				if (&hangings[k] != self && covers(&hangings[k], x, y, z, h->face)) return 0;
		}
	return 1;
}

static void unhang(Hanging *h)
{
	f32 x = h->x + 0.5f, y = h->y + 0.3f, z = h->z + 0.5f;
	if (survival_active) {
		spawn_entity_item(x, y, z, h->kind == HANG_PAINTING ? ITEM_PAINTING : ITEM_FRAME, 1);
		if (h->kind == HANG_FRAME && h->held.count) spawn_entity_item(x, y, z, h->held.item, 1);
	}
	h->active = 0;
}

/* The clicked side face, or 0 when a top or bottom was clicked. */
static int wall_face(void)
{
	int dx = place_x - target_x, dz = place_z - target_z;
	if (place_y != target_y) return 0;
	return dz == 1 ? 2 : dz == -1 ? 3 : dx == -1 ? 4 : dx == 1 ? 5 : 0;
}

static int hang(int kind)
{
	Hanging h, *slot = NULL;
	int i, best = 0, n = 0, pick = -1, face = wall_face();
	if (!face || !target_valid) return 1;
	for (i = 0; i < HANGING_MAX; ++i)
		if (!hangings[i].active) { slot = &hangings[i]; break; }
	if (!slot) return 1;
	memset(&h, 0, sizeof h);
	h.active = 1;
	h.kind = (u8)kind;
	h.face = (u8)face;
	h.x = place_x;
	h.y = place_y;
	h.z = place_z;
	if (kind == HANG_PAINTING) {
		/* one of the largest pictures that fit, centred on the cell clicked */
		Hanging best_h = h;
		for (i = 0; i < ART_COUNT; ++i) {
			Hanging c = h;
			int w = arts[i].w / 16, t = arts[i].h / 16, rx, rz, area = w * t;
			c.art = (u8)i;
			right_of(face, &rx, &rz);
			c.x -= rx * ((w - 1) / 2);
			c.z -= rz * ((w - 1) / 2);
			c.y -= (t - 1) / 2;
			if (area < best || !fits(&c, NULL)) continue;
			if (area > best) { best = area; n = 0; }
			if (rand() % ++n == 0) { pick = i; best_h = c; }
		}
		if (pick < 0) return 1;
		h = best_h;
	} else if (!fits(&h, NULL)) return 1;
	*slot = h;
	hand_swing();
	if (survival_active) consume_hand_item();
	return 1;
}

/* The hanging crossed by the view ray, nearer than the targeted block. */
static Hanging *under_crosshair(void)
{
	f32 origin[3] = { player_x, player_y, player_z };
	f32 dir[3] = { sinf(yaw) * cosf(pitch), sinf(pitch), cosf(yaw) * cosf(pitch) };
	f32 limit = REACH;
	Hanging *best = NULL;
	int i, k;
	if (spectator_mode) return NULL;
	if (target_valid) {
		f32 bx = target_x + 0.5f - origin[0], by = target_y + 0.5f - origin[1], bz = target_z + 0.5f - origin[2];
		f32 d = sqrtf(bx * bx + by * by + bz * bz);
		if (d < limit) limit = d;
	}
	for (i = 0; i < HANGING_MAX; ++i) {
		Hanging *h = &hangings[i];
		f32 low[3], high[3], near = 0.0f, far = limit;
		int w, t, rx, rz;
		if (!h->active) continue;
		hang_size(h, &w, &t);
		right_of(h->face, &rx, &rz);
		low[0] = (f32)(h->x + (rx < 0 ? -(w - 1) : 0)); high[0] = (f32)(h->x + 1 + (rx > 0 ? w - 1 : 0));
		low[1] = (f32)h->y; high[1] = (f32)(h->y + t);
		low[2] = (f32)(h->z + (rz < 0 ? -(w - 1) : 0)); high[2] = (f32)(h->z + 1 + (rz > 0 ? w - 1 : 0));
		/* a slab an eighth of a block thick against the wall */
		if (face_x[h->face] > 0) high[0] = low[0] + 0.125f;
		if (face_x[h->face] < 0) low[0] = high[0] - 0.125f;
		if (face_z[h->face] > 0) high[2] = low[2] + 0.125f;
		if (face_z[h->face] < 0) low[2] = high[2] - 0.125f;
		for (k = 0; k < 3; ++k) {
			f32 d = fabsf(dir[k]) < 1.0e-6f ? 1.0e-6f : dir[k];
			f32 a = (low[k] - origin[k]) / d, b = (high[k] - origin[k]) / d;
			if (a > b) { f32 swap = a; a = b; b = swap; }
			if (a > near) near = a;
			if (b < far) far = b;
		}
		if (near <= far) { best = h; limit = near; }
	}
	return best;
}

int relics_in_view(void) { return under_crosshair() != NULL; }

void relics_attack_view(void)
{
	Hanging *h = under_crosshair();
	if (!h) return;
	/* a frame gives up its item before it comes off the wall */
	if (h->kind == HANG_FRAME && h->held.count) {
		if (survival_active) spawn_entity_item(h->x + 0.5f, h->y + 0.3f, h->z + 0.5f, h->held.item, 1);
		h->held.count = 0;
	} else unhang(h);
}

int relics_use_view(void)
{
	Hanging *h = under_crosshair();
	if (!h || h->kind != HANG_FRAME) return 0;
	if (h->held.count) h->art = (u8)((h->art + 1) & 3);
	else if (inventory[hotbar_selection].count) {
		h->held = inventory[hotbar_selection];
		h->held.count = 1;
		h->art = 0;
		if (survival_active) consume_hand_item();
	}
	return 1;
}

int hangings_pack(Hanging *out)
{
	int i, n = 0;
	for (i = 0; i < HANGING_MAX; ++i)
		if (hangings[i].active) out[n++] = hangings[i];
	return n;
}

void hangings_unpack(const Hanging *in, int count)
{
	int i, n = 0;
	for (i = 0; i < count && n < HANGING_MAX; ++i)
		if (in[i].kind <= HANG_FRAME && in[i].face >= 2 && in[i].face <= 5 && (in[i].kind == HANG_FRAME || in[i].art < ART_COUNT)) hangings[n++] = in[i];
}

/* ---- fireworks ---- */

/* The dyes' firework colours, ItemDye.field_150922_c, in wool order */
static const u32 firework_colours[16] = { 0xF0F0F0, 0xEB8844, 0xC354CD, 0x6689D3, 0xDECF2A, 0x41CD34, 0xD88198, 0x434343, 0xABABAB, 0x287697, 0x7B2FBE, 0x253192, 0x51301A, 0x3B511A, 0xB3312C, 0x1E1B1B };

void rocket_launch(f32 x, f32 y, f32 z, int wear)
{
	int i;
	for (i = 0; i < ROCKET_MAX; ++i) {
		f32 r = (f32)(rand() & 0x7FFF) / 32768.0f, s = (f32)(rand() & 0x7FFF) / 32768.0f;
		if (rockets[i].active) continue;
		rockets[i].active = 1;
		rockets[i].x = x; rockets[i].y = y; rockets[i].z = z;
		rockets[i].vx = (r - 0.5f) * 0.002f;
		rockets[i].vy = 0.05f;
		rockets[i].vz = (s - 0.5f) * 0.002f;
		rockets[i].age = 0;
		/* the bits above the colour are the flight duration past one */
		rockets[i].life = 10 * ((wear >> 5) + 1) + rand() % 6 + rand() % 7;
		rockets[i].wear = wear;
		sound_play_bow(0.7f);
		return;
	}
}

static void burst(int i)
{
	int colour = (rockets[i].wear & 31) - 1, a, b;
	rockets[i].active = 0;
	/* a rocket with no star only goes out */
	if (colour < 0 || colour > 15) return;
	sound_play_explosion();
	/* EntityFireworkStarterFX: a ball of sparks two points out from the middle on each axis */
	for (a = -2; a <= 2; ++a)
		for (b = 0; b < 12; ++b) {
			f32 up = (f32)a / 2.5f, round = (f32)b * 0.5236f + (f32)a, level = sqrtf(1.0f - up * up);
			spawn_spark(rockets[i].x, rockets[i].y, rockets[i].z, cosf(round) * level * 0.25f, up * 0.25f, sinf(round) * level * 0.25f, firework_colours[colour]);
		}
	{
		f32 dx = player_x - rockets[i].x, dy = player_y - rockets[i].y, dz = player_z - rockets[i].z, d = sqrtf(dx * dx + dy * dy + dz * dz);
		if (d < 5.0f && survival_active) {
			damage_kind = DMG_FIRE;
			hurt_player_raw(floorf(7.0f * sqrtf((5.0f - d) / 5.0f)));
		}
	}
}

int relics_use_item(int pressed)
{
	int item = hand_item();
	if (!(pressed & IN_PLACE) || !inventory[hotbar_selection].count) return 0;
	if (item == ITEM_PAINTING) return hang(HANG_PAINTING);
	if (item == ITEM_FRAME) return hang(HANG_FRAME);
	if (item == ITEM_FIREWORKS) {
		/* ItemFirework.onItemUse: it goes up from the point clicked */
		if (!target_valid) return 1;
		rocket_launch(place_x + 0.5f, place_y + 0.1f, place_z + 0.5f, inventory[hotbar_selection].wear);
		hand_swing();
		if (survival_active) consume_hand_item();
		return 1;
	}
	if (item == ITEM_EMPTY_MAP) {
		ItemStack made;
		int id = new_map(0, floor_to_int(player_x), floor_to_int(player_z));
		if (id < 0) return 1;
		memset(&made, 0, sizeof made);
		made.item = ITEM_MAP;
		made.count = 1;
		made.wear = (u8)id;
		if (survival_active && inventory[hotbar_selection].count == 1) inventory[hotbar_selection] = made;
		else {
			if (survival_active) consume_hand_item();
			if (inventory_give_stack(&made)) spawn_entity_item(player_x, player_y - 1.0f, player_z, ITEM_MAP, 1);
		}
		hand_swing();
		return 1;
	}
	return 0;
}

void relics_update(f32 ticks)
{
	int i;
	tick_part += ticks;
	if (tick_part > 4.0f) tick_part = 4.0f;
	while (tick_part >= 1.0f) {
		int id = held_map();
		tick_part -= 1.0f;
		++relic_ticks;
		if (id >= 0) survey(maps[id], id);
		for (i = 0; i < ROCKET_MAX; ++i) {
			if (!rockets[i].active) continue;
			rockets[i].vx *= 1.15f;
			rockets[i].vz *= 1.15f;
			rockets[i].vy += 0.04f;
			rockets[i].x += rockets[i].vx;
			rockets[i].y += rockets[i].vy;
			rockets[i].z += rockets[i].vz;
			spawn_spark(rockets[i].x, rockets[i].y, rockets[i].z, 0.0f, -rockets[i].vy * 0.5f, 0.0f, 0xC0C0C0);
			if (++rockets[i].age > rockets[i].life || is_solid(block_at(floor_to_int(rockets[i].x), floor_to_int(rockets[i].y), floor_to_int(rockets[i].z)))) burst(i);
		}
		if (relic_ticks % 20 == 0)
			for (i = 0; i < HANGING_MAX; ++i)
				if (hangings[i].active && find_loaded_chunk(chunk_coordinate(hangings[i].x), chunk_coordinate(hangings[i].z)) && !fits(&hangings[i], &hangings[i])) unhang(&hangings[i]);
	}
}

/* ---- drawing ---- */

/* A corner of a hanging: across and up in blocks from its lower left, out from the wall. */
static void hang_point(const Hanging *h, f32 across, f32 up, f32 out, f32 p[3])
{
	int rx, rz;
	right_of(h->face, &rx, &rz);
	p[0] = h->x + 0.5f - face_x[h->face] * (0.5f - out) + rx * (across - 0.5f);
	p[1] = h->y + up;
	p[2] = h->z + 0.5f - face_z[h->face] * (0.5f - out) + rz * (across - 0.5f);
}

static void hang_quad(const Hanging *h, f32 x0, f32 y0, f32 x1, f32 y1, f32 out, int u, int v, int tw, int th, GXColor light)
{
	const f32 at[4][4] = { { x0, y1, 0, 0 }, { x1, y1, 1, 0 }, { x1, y0, 1, 1 }, { x0, y0, 0, 1 } };
	int i;
	GX_Begin(GX_QUADS, GX_VTXFMT6, 4);
	for (i = 0; i < 4; ++i) {
		f32 p[3];
		hang_point(h, at[i][0], at[i][1], out, p);
		GX_Position3f32(p[0], p[1], p[2]);
		GX_Color4u8(light.r, light.g, light.b, light.a);
		GX_TexCoord2f32((u + at[i][2] * tw) / 256.0f, (v + at[i][3] * th) / 256.0f);
	}
	GX_End();
}

void relics_draw(void)
{
	int i, any = 0;
	for (i = 0; i < HANGING_MAX; ++i) {
		const Hanging *h = &hangings[i];
		GXColor light;
		int w, t;
		f32 dx, dz;
		if (!h->active) continue;
		dx = h->x - player_x;
		dz = h->z - player_z;
		if (dx * dx + dz * dz > MOB_DRAW_RANGE * MOB_DRAW_RANGE) continue;
		setup_mob_pipeline();
		GX_LoadTexObj(&art_tex, GX_TEXMAP0);
		any = 1;
		light = light_color_at(h->x, h->y, h->z);
		hang_size(h, &w, &t);
		if (h->kind == HANG_PAINTING) hang_quad(h, 0.0f, 0.0f, (f32)w, (f32)t, 0.04f, arts[h->art].u, arts[h->art].v, arts[h->art].w, arts[h->art].h, light);
		else {
			/* the frame's art sits in a free tile of the sheet, see tools/prepare_painting_sheet.py */
			hang_quad(h, 0.125f, 0.125f, 0.875f, 0.875f, 0.04f, 128, 64, 16, 16, light);
			if (h->held.count) {
				f32 p[3];
				hang_point(h, 0.5f, 0.5f, 0.09f, p);
				GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
				GX_SetZCompLoc(GX_TRUE);
				draw_framed_item(&h->held, p[0], p[1], p[2], atan2f((f32)face_x[h->face], (f32)face_z[h->face]), h->art);
			}
		}
	}
	if (any) {
		GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
		GX_SetZCompLoc(GX_TRUE);
	}
}
