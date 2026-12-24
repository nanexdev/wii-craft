/* EntityPainting, EntityItemFrame, ItemMap with MapData, and EntityFireworkRocket of 1.7.10. */
#include "relics.h"
#include "stack_data.h"
#include "blocks.h"
#include "enchant.h"
#include "gameplay.h"
#include "gui.h"
#include "hand.h"
#include "items.h"
#include "lighting.h"
#include "mem2.h"
#include "mobs.h"
#include "mob_models.h"
#include "particles.h"
#include "projectiles.h"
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
/* stars: the explosions it carries, shown: how many have gone off, one every other tick */
static struct { f32 x, y, z, vx, vy, vz; int age, life, shown; u8 active, count, stars[ROCKET_STARS]; } rockets[ROCKET_MAX];
static f32 tick_part;
static u32 relic_ticks;
static int map_column;

static TPLFile art_tpl;
static GXTexObj art_tex;
static u16 *map_texels[MAP_MAX]; /* one picture a map, made when it is first looked at and kept */
static GXTexObj map_tex[MAP_MAX];
static u8 map_stale[MAP_MAX]; /* 1 for changes to show, 2 for another map altogether */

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

void maps_reset(void)
{
	int i;
	for (i = 0; i < MAP_MAX; ++i) {
		free(maps[i]);
		maps[i] = NULL;
	}
	memset(map_stale, 2, sizeof map_stale);
}

void relics_reset(void)
{
	memset(hangings, 0, sizeof hangings);
	memset(rockets, 0, sizeof rockets);
	tick_part = 0.0f;
}

/* ---- maps ---- */

/* MapColor: the colours a map is drawn in, in the game's own order */
static const u32 map_colours[] = { 0x000000, 0x7FB238, 0xF7E9A3, 0xA7A7A7, 0xFF0000, 0xA0A0FF, 0xA7A7A7, 0x007C00, 0xFFFFFF, 0xA4A8B8, 0xB76A2F, 0x707070, 0x4040FF, 0x685332, 0xFFFCF5, 0xD87F33, 0xB24CD8, 0x6699D8, 0xE5E533, 0x7FCC19, 0xF27FA5, 0x4C4C4C, 0x999999, 0x4C7F99, 0x7F3FB2, 0x334CB2, 0x664C33, 0x667F33, 0x993333, 0x191919, 0xFAEE4D, 0x5CDBD5, 0x4A80FF, 0x00D93A, 0x15141F, 0x700200 };
enum { MC_NONE, MC_GRASS, MC_SAND, MC_CLOTH, MC_TNT, MC_ICE, MC_IRON, MC_FOLIAGE, MC_SNOW, MC_CLAY, MC_DIRT, MC_STONE, MC_WATER, MC_WOOD, MC_QUARTZ, MC_ADOBE, MC_MAGENTA, MC_LIGHT_BLUE, MC_YELLOW, MC_LIME, MC_PINK, MC_GRAY, MC_SILVER, MC_CYAN, MC_PURPLE, MC_BLUE, MC_BROWN, MC_GREEN, MC_RED, MC_BLACK, MC_GOLD, MC_DIAMOND, MC_LAPIS, MC_EMERALD, MC_OBSIDIAN, MC_NETHERRACK };

/* Block.getMapColor of every block, read out of the 1.7.10 jar. What maps to nothing is looked through. */
static int map_colour_of(int block)
{
	switch (block) {
	case BLOCK_AIR: case BLOCK_REDSTONE_LAMP_OFF ... BLOCK_REDSTONE_LAMP_ON: case BLOCK_TORCH ... BLOCK_LADDER_SOUTH: case BLOCK_GLASS ... BLOCK_GLASS_PANE:
	case BLOCK_STONE_BUTTON: case BLOCK_RESERVED_1 ... BLOCK_RESERVED_4: case BLOCK_WHITE_STAINED_GLASS ... BLOCK_BLACK_STAINED_PANE: case BLOCK_CAKE:
	case BLOCK_FLOWER_POT: case BLOCK_REDSTONE_WIRE ... BLOCK_WOOD_BUTTON: case BLOCK_REPEATER_OFF ... BLOCK_COMPARATOR_ON:
	case BLOCK_TRIPWIRE_HOOK ... BLOCK_TRIPWIRE: case BLOCK_RAIL ... BLOCK_SKULL_BLOCK_ZOMBIE: case BLOCK_BEACON: return MC_NONE;
	case BLOCK_GRASS: case BLOCK_SNOWY_GRASS: case BLOCK_MYCELIUM: case BLOCK_HAY_BLOCK: return MC_GRASS;
	case BLOCK_SAND: case BLOCK_GRAVEL: case BLOCK_SOUL_SAND ... BLOCK_GLOWSTONE: return MC_SAND;
	case BLOCK_SPONGE: case BLOCK_BED: case BLOCK_WHITE_CARPET ... BLOCK_BLACK_CARPET: case BLOCK_COBWEB: return MC_CLOTH;
	case BLOCK_TNT: case BLOCK_REDSTONE_BLOCK: case BLOCK_LAVA_SOURCE ... BLOCK_LAVA_FLOW_7: case BLOCK_FIRE: return MC_TNT;
	case BLOCK_ICE ... BLOCK_PACKED_ICE: return MC_ICE;
	case BLOCK_IRON_BLOCK: case BLOCK_ANVIL: case BLOCK_IRON_DOOR: case BLOCK_BREWING_STAND: case BLOCK_ANVIL_X: case BLOCK_IRON_BARS: case BLOCK_CAULDRON:
	case BLOCK_GOLD_PLATE ... BLOCK_IRON_PLATE: case BLOCK_HOPPER: return MC_IRON;
	case BLOCK_LEAVES: case BLOCK_CACTUS ... BLOCK_MELON: case BLOCK_BIRCH_LEAVES ... BLOCK_OXEYE_DAISY: case BLOCK_VINE ... BLOCK_VINE_SOUTH: case BLOCK_LILY_PAD:
	case BLOCK_NETHER_WART_CROP: case BLOCK_WHEAT ... BLOCK_POTATOES: case BLOCK_PUMPKIN_STEM ... BLOCK_MELON_STEM: case BLOCK_JACK_O_LANTERN:
	case BLOCK_ACACIA_SAPLING ... BLOCK_PEONY_TOP: case BLOCK_COCOA: case BLOCK_DRAGON_EGG: return MC_FOLIAGE;
	case BLOCK_SNOW: case BLOCK_WHITE_WOOL: case BLOCK_WHITE_CLAY: case BLOCK_SNOW_LAYER: return MC_SNOW;
	case BLOCK_CLAY: case BLOCK_STONE_MONSTER_EGG ... BLOCK_CHISELED_STONE_BRICK_MONSTER_EGG: return MC_CLAY;
	case BLOCK_DIRT: case BLOCK_RED_SAND: case BLOCK_PODZOL: case BLOCK_FARMLAND: return MC_DIRT;
	case BLOCK_WATER_SOURCE ... BLOCK_WATER_FLOW_7: return MC_WATER;
	case BLOCK_LOG: case BLOCK_OAK_PLANKS ... BLOCK_DARK_OAK_PLANKS: case BLOCK_NOTEBLOCK: case BLOCK_BOOKSHELF: case BLOCK_JUKEBOX:
	case BLOCK_BIRCH_LOG ... BLOCK_DARK_OAK_LOG: case BLOCK_OAK_SLAB ... BLOCK_DARK_OAK_SLAB_TOP: case BLOCK_OAK_STAIRS ... BLOCK_OAK_STAIRS_SOUTH_TOP:
	case BLOCK_OAK_FENCE ... BLOCK_OAK_DOOR: case BLOCK_TRAPDOOR ... BLOCK_FENCE_GATE: case BLOCK_SIGN_STANDING ... BLOCK_SIGN_WALL:
	case BLOCK_BROWN_MUSHROOM_BLOCK ... BLOCK_MUSHROOM_STEM: case BLOCK_CRAFTING_TABLE: case BLOCK_CHEST: case BLOCK_SPRUCE_STAIRS ... BLOCK_DARK_OAK_STAIRS_SOUTH_TOP:
	case BLOCK_WOOD_PLATE: case BLOCK_DAYLIGHT_SENSOR: case BLOCK_TRAPPED_CHEST: return MC_WOOD;
	case BLOCK_QUARTZ_BLOCK: case BLOCK_CHISELED_QUARTZ: case BLOCK_QUARTZ_PILLAR: case BLOCK_QUARTZ_STAIRS ... BLOCK_QUARTZ_STAIRS_SOUTH_TOP: return MC_QUARTZ;
	case BLOCK_TERRACOTTA: case BLOCK_ORANGE_WOOL: case BLOCK_ORANGE_CLAY: return MC_ADOBE;
	case BLOCK_MAGENTA_WOOL: case BLOCK_MAGENTA_CLAY: return MC_MAGENTA;
	case BLOCK_LIGHT_BLUE_WOOL: case BLOCK_LIGHT_BLUE_CLAY: return MC_LIGHT_BLUE;
	case BLOCK_YELLOW_WOOL: case BLOCK_YELLOW_CLAY: return MC_YELLOW;
	case BLOCK_LIME_WOOL: case BLOCK_LIME_CLAY: return MC_LIME;
	case BLOCK_PINK_WOOL: case BLOCK_PINK_CLAY: return MC_PINK;
	case BLOCK_GRAY_WOOL: case BLOCK_GRAY_CLAY: return MC_GRAY;
	case BLOCK_SILVER_WOOL: case BLOCK_SILVER_CLAY: return MC_SILVER;
	case BLOCK_CYAN_WOOL: case BLOCK_CYAN_CLAY: return MC_CYAN;
	case BLOCK_PURPLE_WOOL: case BLOCK_PURPLE_CLAY: return MC_PURPLE;
	case BLOCK_BLUE_WOOL: case BLOCK_BLUE_CLAY: return MC_BLUE;
	case BLOCK_BROWN_WOOL: case BLOCK_BROWN_CLAY: return MC_BROWN;
	case BLOCK_GREEN_WOOL: case BLOCK_GREEN_CLAY: return MC_GREEN;
	case BLOCK_RED_WOOL: case BLOCK_RED_CLAY: return MC_RED;
	case BLOCK_BLACK_WOOL: case BLOCK_BLACK_CLAY: return MC_BLACK;
	case BLOCK_GOLD_BLOCK: return MC_GOLD;
	case BLOCK_DIAMOND_BLOCK: return MC_DIAMOND;
	case BLOCK_LAPIS_BLOCK: return MC_LAPIS;
	case BLOCK_EMERALD_BLOCK: return MC_EMERALD;
	case BLOCK_OBSIDIAN: case BLOCK_END_PORTAL: return MC_OBSIDIAN;
	case BLOCK_NETHERRACK: return MC_NETHERRACK;
	default: return MC_STONE;
	}
}

/* ItemMap.updateMapData: a sixteenth of the columns each tick, within 128 blocks of the holder. A zoomed out map looks at four of the columns under a pixel, where the game looks at all of them. */
static void survey(MapData *m, int index)
{
	const int size = 1 << m->scale, px = ((floor_to_int(player_x) - m->x) >> m->scale) + MAP_SIDE / 2, pz = ((floor_to_int(player_z) - m->z) >> m->scale) + MAP_SIDE / 2;
	const int reach = 128 >> m->scale, samples = size > 1 ? 2 : 1, apart = size / 2;
	int col, row;
	map_column = (map_column + 1) & 15;
	for (col = px - reach + 1; col < px + reach; ++col) {
		f32 last = 0.0f;
		if ((col & 15) != map_column || col < 0 || col >= MAP_SIDE) continue;
		for (row = pz - reach - 1; row < pz + reach; ++row) {
			const int x = m->x + (col - MAP_SIDE / 2) * size, z = m->z + (row - MAP_SIDE / 2) * size, odd = (col + row) & 1;
			const int away = (col - px) * (col - px) + (row - pz) * (row - pz);
			const WorldChunk *chunk;
			int i, k, depth = 0, colour = MC_NONE, votes = 0, shade, seen[4];
			f32 height = 0.0f, slope;
			if (row < -1 || row >= MAP_SIDE) continue;
			chunk = find_loaded_chunk(chunk_coordinate(x), chunk_coordinate(z));
			if (!chunk) continue;
			if (in_nether()) {
				/* under a roof of rock there is nothing to see: the game fills the map with a pattern of dirt and stone */
				u32 h = (u32)x + (u32)z * 231871u;
				h = h * h * 31287121u + h * 11u;
				for (i = 0; i < samples * samples; ++i) seen[i] = (h >> 20) & 1u ? MC_STONE : MC_DIRT;
				height = 100.0f * (f32)(samples * samples);
			} else for (i = 0; i < samples * samples; ++i) {
				const int lx = (x + (i & 1) * apart) & (CHUNK_SIZE - 1), lz = (z + (i >> 1) * apart) & (CHUNK_SIZE - 1);
				int y = chunk->mesh_ready && chunk->mesh_y_hi + 2 < CHUNK_HEIGHT ? chunk->mesh_y_hi + 2 : CHUNK_HEIGHT - 1, block = BLOCK_AIR, hue = MC_NONE;
				for (; y > 0; --y) {
					if (chunk->blocks[lx][y][lz] == BLOCK_AIR) continue;
					block = chunk_block(chunk, lx, y, lz);
					hue = map_colour_of(block);
					if (hue != MC_NONE) break;
				}
				height += (f32)y;
				seen[i] = hue;
				if (y > 0 && is_fluid(block))
					for (; y > 0 && is_fluid(chunk_block(chunk, lx, y, lz)); --y) ++depth;
			}
			height /= (f32)(samples * samples);
			for (i = 0; i < samples * samples; ++i) {
				int same = 0;
				for (k = 0; k < samples * samples; ++k) same += seen[k] == seen[i];
				if (same > votes) { votes = same; colour = seen[i]; }
			}
			/* light where the ground climbs to the south, dark where it falls, with a checker of the two between; water by its depth */
			slope = (height - last) * 4.0f / (f32)(size + 4) + ((f32)odd - 0.5f) * 0.4f;
			shade = slope > 0.6f ? 2 : slope < -0.6f ? 0 : 1;
			if (colour == MC_WATER) {
				slope = (f32)(depth / (samples * samples)) * 0.1f + (f32)odd * 0.2f;
				shade = slope < 0.5f ? 2 : slope > 0.9f ? 0 : 1;
			}
			last = height;
			if (row < 0 || away >= reach * reach || (away > (reach - 2) * (reach - 2) && !odd)) continue;
			{
				u8 value = (u8)(colour * 4 + shade);
				if (m->pixels[row * MAP_SIDE + col] != value) {
					m->pixels[row * MAP_SIDE + col] = value;
					if (!map_stale[index]) map_stale[index] = 1;
				}
			}
		}
	}
}

/* spare[1]: the colours are in the game's own order, and above that the dimension the map is of */
#define MAP_COLOURS 1
static int map_dimension(const MapData *m) { return m->spare[1] >> 1; }

/* A new map centred on the grid cell the player is in, ItemEmptyMap. -1 when there is no room for one. */
static int new_map(int scale, int x, int z, int dimension)
{
	int i, span = MAP_SIDE << scale;
	for (i = 0; i < MAP_MAX; ++i) {
		if (maps[i]) continue;
		maps[i] = calloc(1, sizeof *maps[i]);
		if (!maps[i]) return -1;
		maps[i]->used = 1;
		map_stale[i] = 2;
		maps[i]->scale = (u8)scale;
		maps[i]->spare[1] = (u8)(MAP_COLOURS | dimension << 1);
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
		int made = from && from->scale < 4 ? new_map(from->scale + 1, from->x, from->z, map_dimension(from)) : -1;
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
	u16 *texels = map_texels[id];
	if (!texels) {
		texels = map_texels[id] = mem2_alloc(MAP_SIDE * MAP_SIDE * 2);
		if (!texels) return;
		GX_InitTexObj(&map_tex[id], texels, MAP_SIDE, MAP_SIDE, GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
		GX_InitTexObjFilterMode(&map_tex[id], GX_NEAR, GX_NEAR);
	}
	for (y = 0; y < MAP_SIDE; ++y)
		for (x = 0; x < MAP_SIDE; ++x) {
			u8 value = m->pixels[y * MAP_SIDE + x];
			u32 rgb = value >> 2 ? map_colours[value >> 2] : 0xD6BE96; /* bare parchment */
			u32 k = value >> 2 ? shades[value & 3] : 255;
			u32 r = ((rgb >> 16) & 255) * k / 255, g = ((rgb >> 8) & 255) * k / 255, b = (rgb & 255) * k / 255;
			texels[((y / 4) * (MAP_SIDE / 4) + x / 4) * 16 + (y % 4) * 4 + x % 4] = (u16)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
		}
	DCFlushRange(texels, MAP_SIDE * MAP_SIDE * 2);
	GX_InvalidateTexAll();
	map_stale[id] = 0;
}

/* MapData.updatePlayersVisible: in the Nether the pointer spins. NAN hides it on a map of the other dimension. */
static f32 map_heading(const MapData *m)
{
	u32 t;
	if (map_dimension(m) != world_dimension) return NAN;
	if (!in_nether()) return yaw;
	t = relic_ticks / 10u;
	return (f32)((t * t * 34187121u + t * 121u) >> 15 & 15u) * (PI / 8.0f);
}

void relics_draw_map(f32 x, f32 y, f32 size)
{
	int id = held_map(), dot_x, dot_z;
	const MapData *m;
	if (id < 0) return;
	m = maps[id];
	if (map_stale[id] == 2 || (map_stale[id] && (relic_ticks & 7) == 0)) upload_map(id);
	if (!map_texels[id]) return;
	dot_x = ((floor_to_int(player_x) - m->x) >> m->scale) + MAP_SIDE / 2;
	dot_z = ((floor_to_int(player_z) - m->z) >> m->scale) + MAP_SIDE / 2;
	gui_map(&map_tex[id], x, y, size, (f32)(dot_x < 0 ? 0 : dot_x >= MAP_SIDE ? MAP_SIDE - 1 : dot_x) / MAP_SIDE, (f32)(dot_z < 0 ? 0 : dot_z >= MAP_SIDE ? MAP_SIDE - 1 : dot_z) / MAP_SIDE, map_heading(m));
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
		if (!maps[id]) continue;
		*maps[id] = in[i];
		map_stale[id] = 2;
		if (!in[i].spare[1]) {
			/* saved with the sixteen colours of an earlier build */
			static const u8 now[16] = { MC_NONE, MC_GRASS, MC_SAND, MC_CLOTH, MC_TNT, MC_ICE, MC_FOLIAGE, MC_SNOW, MC_CLAY, MC_DIRT, MC_STONE, MC_WATER, MC_WOOD, MC_ADOBE, MC_BROWN, MC_GREEN };
			int k;
			maps[id]->spare[1] = MAP_COLOURS;
			for (k = 0; k < MAP_SIDE * MAP_SIDE; ++k) maps[id]->pixels[k] = (u8)(now[maps[id]->pixels[k] >> 2 & 15] * 4 + (maps[id]->pixels[k] & 3));
		}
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
		if (h->kind == HANG_FRAME && h->held.count) spawn_entity_flung(x, y, z, &h->held, 0.0f, 0.1f, 0.0f);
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
	int i, n = 0, pick = -1, face = wall_face();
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
		/* EntityPainting: any one of the pictures that fit, big or small, centred on the cell clicked */
		Hanging best_h = h;
		for (i = 0; i < ART_COUNT; ++i) {
			Hanging c = h;
			int w = arts[i].w / 16, t = arts[i].h / 16, rx, rz;
			c.art = (u8)i;
			right_of(face, &rx, &rz);
			c.x -= rx * ((w - 1) / 2);
			c.z -= rz * ((w - 1) / 2);
			c.y -= (t - 1) / 2;
			if (!fits(&c, NULL)) continue;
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

/* The box of a hanging, reaching depth out from its wall. */
static void hang_box(const Hanging *h, f32 depth, f32 low[3], f32 high[3])
{
	int w, t, rx, rz;
	hang_size(h, &w, &t);
	right_of(h->face, &rx, &rz);
	low[0] = (f32)(h->x + (rx < 0 ? -(w - 1) : 0)); high[0] = (f32)(h->x + 1 + (rx > 0 ? w - 1 : 0));
	low[1] = (f32)h->y; high[1] = (f32)(h->y + t);
	low[2] = (f32)(h->z + (rz < 0 ? -(w - 1) : 0)); high[2] = (f32)(h->z + 1 + (rz > 0 ? w - 1 : 0));
	if (face_x[h->face] > 0) high[0] = low[0] + depth;
	if (face_x[h->face] < 0) low[0] = high[0] - depth;
	if (face_z[h->face] > 0) high[2] = low[2] + depth;
	if (face_z[h->face] < 0) low[2] = high[2] - depth;
	if (h->kind == HANG_FRAME) {
		/* a frame leaves two pixels free all round */
		low[1] += 0.125f; high[1] -= 0.125f;
		if (rx) { low[0] += 0.125f; high[0] -= 0.125f; }
		else { low[2] += 0.125f; high[2] -= 0.125f; }
	}
}

int relics_segment_hit(const f32 a[3], const f32 b[3], f32 margin, f32 *t)
{
	int i, k, best = -1;
	for (i = 0; i < HANGING_MAX; ++i) {
		f32 low[3], high[3], at;
		const Hanging *h = &hangings[i];
		if (!h->active || fabsf(h->x - a[0]) > 8.0f || fabsf(h->z - a[2]) > 8.0f) continue;
		hang_box(h, 0.0625f, low, high);
		for (k = 0; k < 3; ++k) { low[k] -= margin; high[k] += margin; }
		at = segment_box_hit(a, b, low, high);
		if (at >= 0.0f && at < *t) { *t = at; best = i; }
	}
	return best;
}

static void knock(Hanging *h)
{
	if (!h->active) return;
	/* a frame gives up its item before it comes off the wall */
	if (h->kind == HANG_FRAME && h->held.count) {
		if (survival_active) spawn_entity_flung(h->x + 0.5f, h->y + 0.3f, h->z + 0.5f, &h->held, 0.0f, 0.1f, 0.0f);
		h->held.count = 0;
	} else unhang(h);
}

void relics_knock(int index)
{
	if (index >= 0 && index < HANGING_MAX) knock(&hangings[index]);
}

int relics_place_of(int index, f32 at[3])
{
	f32 low[3], high[3];
	int k;
	if (!hangings[index].active) return 0;
	hang_box(&hangings[index], 0.0625f, low, high);
	for (k = 0; k < 3; ++k) at[k] = (low[k] + high[k]) * 0.5f;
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
		if (!h->active) continue;
		hang_box(h, 0.125f, low, high);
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
	if (h) knock(h);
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

static f32 gauss(void);

void rocket_launch(f32 x, f32 y, f32 z, const ItemStack *stack)
{
	int i;
	for (i = 0; i < ROCKET_MAX; ++i) {
		if (rockets[i].active) continue;
		rockets[i].active = 1;
		rockets[i].x = x; rockets[i].y = y; rockets[i].z = z;
		rockets[i].vx = gauss() * 0.001f;
		rockets[i].vy = 0.05f;
		rockets[i].vz = gauss() * 0.001f;
		rockets[i].age = 0;
		rockets[i].shown = 0;
		/* EntityFireworkRocket: ten ticks for one more than the gunpowder, and up to eleven more */
		rockets[i].life = 10 * ((stack->wear > 3 ? (stack->wear >> 5) + 1 : stack->wear) + 1) + rand() % 6 + rand() % 7; /* above 3 is a rocket saved by an earlier build */
		rockets[i].count = (u8)rocket_read(stack->tag, rockets[i].stars);
		sound_play_firework(FIREWORK_LAUNCH, x, y, z);
		return;
	}
}

/* the difference of two evens, and roughly Java's nextGaussian from the sum of twelve evens */
static f32 spread(void) { return (f32)((rand() & 0x7FFF) - (rand() & 0x7FFF)) / 32768.0f; }
static f32 gauss(void)
{
	f32 sum = 0.0f;
	int i;
	for (i = 0; i < 12; ++i) sum += (f32)(rand() & 0x7FFF) / 32768.0f;
	return sum - 6.0f;
}

/* one of the colours of a mask */
static u32 pick_colour(u16 mask, u32 none)
{
	int i, n = 0, want;
	for (i = 0; i < 16; ++i) n += (mask >> i) & 1;
	if (!n) return none;
	want = rand() % n;
	for (i = 0; i < 16; ++i)
		if ((mask & (1u << i)) && want-- == 0) return firework_rgb[i];
	return none;
}

static void spark(const Star *star, f32 x, f32 y, f32 z, f32 vx, f32 vy, f32 vz)
{
	int fades = star->fades != 0;
	spawn_firework_spark(x, y, z, vx, vy, vz, pick_colour(star->colours, 0x1E1B1B), pick_colour(star->fades, 0),
		(star->flags & STAR_TRAIL ? SPARK_TRAIL : 0) | (star->flags & STAR_FLICKER ? SPARK_FLICKER : 0) | (fades ? SPARK_FADE : 0));
}

/* EntityFireworkStarterFX: a ball is every point of the faces of a cube, pushed out to a sphere */
static void burst_ball(const Star *star, f32 x, f32 y, f32 z, f32 speed, int n)
{
	int i, j, k;
	for (i = -n; i <= n; ++i)
		for (j = -n; j <= n; ++j)
			for (k = -n; k <= n; ++k) {
				f32 dx = j + spread() * 0.5f, dy = i + spread() * 0.5f, dz = k + spread() * 0.5f;
				f32 length = sqrtf(dx * dx + dy * dy + dz * dz) / speed + gauss() * 0.05f;
				spark(star, x, y, z, dx / length, dy / length, dz / length);
				if (i != -n && i != n && j != -n && j != n) k += n * 2 - 1;
			}
}

/* the star and the creeper: half an outline, spun to three angles and mirrored */
static void burst_outline(const Star *star, f32 x, f32 y, f32 z, const f32 (*points)[2], int count, int flat)
{
	const f32 speed = 0.5f;
	f32 turn = (f32)(rand() & 0x7FFF) / 32768.0f * PI, step = flat ? 0.034f : 0.34f;
	int a, i, m;
	spark(star, x, y, z, points[0][0] * speed, points[0][1] * speed, 0.0f);
	for (a = 0; a < 3; ++a) {
		f32 angle = turn + a * PI * step, px = points[0][0], py = points[0][1];
		for (i = 1; i < count; ++i) {
			f32 t;
			for (t = 0.25f; t <= 1.0f; t += 0.25f) {
				f32 out = (px + (points[i][0] - px) * t) * speed, up = (py + (points[i][1] - py) * t) * speed;
				f32 ox = out * cosf(angle), oz = out * sinf(angle);
				for (m = -1; m <= 1; m += 2) spark(star, x, y, z, ox * m, up, oz * m);
			}
			px = points[i][0];
			py = points[i][1];
		}
	}
}

/* the colour of the flash, that of the star's first dye */
static u32 star_first_colour(const Star *star)
{
	int i;
	for (i = 0; i < 16; ++i)
		if (star->colours & (1u << i)) return firework_rgb[i];
	return 0x1E1B1B;
}

static void explode_star(int i, u8 tag)
{
	static const f32 star_points[6][2] = { { 0.0f, 1.0f }, { 0.3455f, 0.309f }, { 0.9511f, 0.309f }, { 0.37959f, -0.12653f }, { 0.61224f, -0.80408f }, { 0.0f, -0.35918f } };
	static const f32 creeper_points[12][2] = { { 0.0f, 0.2f }, { 0.2f, 0.2f }, { 0.2f, 0.6f }, { 0.6f, 0.6f }, { 0.6f, 0.2f }, { 0.2f, 0.2f }, { 0.2f, 0.0f }, { 0.4f, 0.0f }, { 0.4f, -0.6f }, { 0.2f, -0.6f }, { 0.2f, -0.4f }, { 0.0f, -0.4f } };
	f32 x = rockets[i].x, y = rockets[i].y, z = rockets[i].z;
	Star star;
	int k;
	if (!star_read(tag, &star)) return;
	if (star.shape == STAR_LARGE) burst_ball(&star, x, y, z, 0.5f, 4);
	else if (star.shape == STAR_STAR) burst_outline(&star, x, y, z, star_points, 6, 0);
	else if (star.shape == STAR_CREEPER) burst_outline(&star, x, y, z, creeper_points, 12, 1);
	else if (star.shape == STAR_BURST) {
		f32 ox = gauss() * 0.05f, oz = gauss() * 0.05f;
		for (k = 0; k < 70; ++k)
			spark(&star, x, y, z, rockets[i].vx * 0.5f + gauss() * 0.15f + ox, rockets[i].vy * 0.5f + (f32)(rand() & 0x7FFF) / 65536.0f, rockets[i].vz * 0.5f + gauss() * 0.15f + oz);
	} else burst_ball(&star, x, y, z, 0.25f, 2);
	spawn_firework_flash(x, y, z, star_first_colour(&star));
}

/* One tick of a rocket in flight, or of the stars going off where it ended. EntityFireworkRocket harms nobody, and a ceiling only holds it back. */
static void rocket_tick(int i)
{
	const f32 x = rockets[i].x, y = rockets[i].y, z = rockets[i].z;
	if (rockets[i].age > rockets[i].life) {
		if (!rockets[i].count) { rockets[i].active = 0; return; }
		if (!rockets[i].shown) {
			/* EntityFireworkStarterFX: the deep report is for three stars or a large ball */
			int k, big = rockets[i].count > 2;
			Star star;
			for (k = 0; k < rockets[i].count; ++k) big |= star_read(rockets[i].stars[k], &star) && star.shape == STAR_LARGE;
			sound_play_firework(big ? FIREWORK_LARGE_BLAST : FIREWORK_BLAST, x, y, z);
		}
		if (rockets[i].shown < rockets[i].count * 2) {
			if (!(rockets[i].shown & 1)) explode_star(i, rockets[i].stars[rockets[i].shown / 2]);
			++rockets[i].shown;
			return;
		}
		{
			/* the crackle of the twinkling ones comes fifteen ticks later */
			int k, twinkles = 0;
			Star star;
			for (k = 0; k < rockets[i].count; ++k) twinkles |= star_read(rockets[i].stars[k], &star) && (star.flags & STAR_FLICKER);
			if (twinkles && ++rockets[i].shown <= rockets[i].count * 2 + 15) return;
			if (twinkles) sound_play_firework(FIREWORK_TWINKLE, x, y, z);
		}
		rockets[i].active = 0;
		return;
	}
	rockets[i].vx *= 1.15f;
	rockets[i].vz *= 1.15f;
	rockets[i].vy += 0.04f;
	if (!solid_at(floor_to_int(x + rockets[i].vx), floor_to_int(y), floor_to_int(z))) rockets[i].x += rockets[i].vx;
	else rockets[i].vx = 0.0f;
	if (!solid_at(floor_to_int(rockets[i].x), floor_to_int(y + rockets[i].vy + 0.25f), floor_to_int(z))) rockets[i].y += rockets[i].vy;
	else rockets[i].vy = 0.0f;
	if (!solid_at(floor_to_int(rockets[i].x), floor_to_int(rockets[i].y), floor_to_int(z + rockets[i].vz))) rockets[i].z += rockets[i].vz;
	else rockets[i].vz = 0.0f;
	spawn_firework_spark(rockets[i].x, rockets[i].y - 0.3f, rockets[i].z, gauss() * 0.05f, -rockets[i].vy * 0.5f, gauss() * 0.05f, 0xFFFFFF, 0, 0);
	++rockets[i].age;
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
		rocket_launch(place_x + 0.5f, place_y + 0.1f, place_z + 0.5f, &inventory[hotbar_selection]);
		hand_swing();
		if (survival_active) consume_hand_item();
		return 1;
	}
	if (item == ITEM_EMPTY_MAP) {
		ItemStack made;
		int id = new_map(0, floor_to_int(player_x), floor_to_int(player_z), world_dimension);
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
		if (id >= 0 && map_dimension(maps[id]) == world_dimension) survey(maps[id], id);
		if (hand_item() == ITEM_FIREWORKS) sound_mob_prefetch(SOUND_KIND_FIREWORK);
		for (i = 0; i < ROCKET_MAX; ++i)
			if (rockets[i].active) rocket_tick(i);
		if (relic_ticks % 100 == 0)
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
		world_vertex(p[0], p[1], p[2]);
		GX_Color4u8(light.r, light.g, light.b, light.a);
		GX_TexCoord2f32((u + at[i][2] * tw) / 256.0f, (v + at[i][3] * th) / 256.0f);
	}
	GX_End();
}

/* One face of a box on the wall: four corners as across, up and out, all showing one spot of the sheet or a strip of it. */
static void hang_side(const Hanging *h, const f32 at[4][3], f32 u0, f32 v0, f32 u1, f32 v1, GXColor light, f32 shade)
{
	int i;
	GX_Begin(GX_QUADS, GX_VTXFMT6, 4);
	for (i = 0; i < 4; ++i) {
		f32 p[3];
		hang_point(h, at[i][0], at[i][1], at[i][2], p);
		world_vertex(p[0], p[1], p[2]);
		GX_Color4u8((u8)(light.r * shade), (u8)(light.g * shade), (u8)(light.b * shade), light.a);
		GX_TexCoord2f32((i == 1 || i == 2 ? u1 : u0) / 256.0f, (i >= 2 ? v1 : v0) / 256.0f);
	}
	GX_End();
}

/* The four rims of a box from depth in to out: top, bottom, left and right. */
static void hang_rims(const Hanging *h, f32 x0, f32 y0, f32 x1, f32 y1, f32 in, f32 out, int u, int v, int tw, GXColor light)
{
	const f32 top[4][3] = { { x0, y1, in }, { x1, y1, in }, { x1, y1, out }, { x0, y1, out } };
	const f32 low[4][3] = { { x0, y0, in }, { x1, y0, in }, { x1, y0, out }, { x0, y0, out } };
	const f32 left[4][3] = { { x0, y0, in }, { x0, y1, in }, { x0, y1, out }, { x0, y0, out } };
	const f32 right[4][3] = { { x1, y0, in }, { x1, y1, in }, { x1, y1, out }, { x1, y0, out } };
	hang_side(h, top, u, v, u + tw, v + 1, light, 1.0f);
	hang_side(h, low, u, v, u + tw, v + 1, light, 0.5f);
	hang_side(h, left, u, v, u + tw, v + 1, light, 0.7f);
	hang_side(h, right, u, v, u + tw, v + 1, light, 0.7f);
}

/* RenderItemFrame: a leather plate half a pixel thick in a wooden border a pixel thick and wide */
static void draw_frame(const Hanging *h, int full, GXColor light)
{
	const f32 a = full ? 0.0f : 0.125f, b = 1.0f - a, w = 0.0625f;
	hang_quad(h, a + w, a + w, b - w, b - w, 0.03125f, 129, 65, 14, 14, light);
	hang_quad(h, a, b - w, b, b, w, 128, 64, 16, 1, light);
	hang_quad(h, a, a, b, a + w, w, 128, 79, 16, 1, light);
	hang_quad(h, a, a + w, a + w, b - w, w, 128, 65, 1, 14, light);
	hang_quad(h, b - w, a + w, b, b - w, w, 143, 65, 1, 14, light);
	hang_rims(h, a, a, b, b, 0.0f, w, 128, 64, 16, light);
	hang_rims(h, a + w, a + w, b - w, b - w, 0.03125f, w, 128, 64, 16, light);
}

/* A framed map is drawn over the whole block, turned with the frame. Returns 0 when there is nothing to show. */
static int draw_framed_map(const Hanging *h, GXColor light)
{
	static const f32 at[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } }, st[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
	int id = h->held.wear & 7, i;
	if (h->held.item != ITEM_MAP || !maps[id]) return 0;
	if (map_stale[id] == 2 || (map_stale[id] && (relic_ticks & 7) == 0)) upload_map(id);
	if (!map_texels[id]) return 0;
	GX_LoadTexObj(&map_tex[id], GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT6, 4);
	for (i = 0; i < 4; ++i) {
		const f32 *uv = st[(i - h->art) & 3];
		f32 p[3];
		hang_point(h, at[i][0], at[i][1], 0.07f, p);
		world_vertex(p[0], p[1], p[2]);
		GX_Color4u8(light.r, light.g, light.b, light.a);
		GX_TexCoord2f32(uv[0], uv[1]);
	}
	GX_End();
	return 1;
}

/* RenderPainting: a board a pixel thick, a sixteenth off the wall, lit a block at a time */
static void draw_painting(const Hanging *h, int w, int t, GXColor light)
{
	const Art *art = &arts[h->art];
	int i, j, rx, rz;
	right_of(h->face, &rx, &rz);
	for (i = 0; i < w; ++i)
		for (j = 0; j < t; ++j)
			hang_quad(h, (f32)i, (f32)j, (f32)(i + 1), (f32)(j + 1), 0.09375f, art->u + i * 16, art->v + (t - 1 - j) * 16, 16, 16, i || j ? light_color_at(h->x + rx * i, h->y + j, h->z + rz * i) : light);
	hang_rims(h, 0.0f, 0.0f, (f32)w, (f32)t, 0.03125f, 0.09375f, 192, 0, 16, light);
}

void relics_draw(void)
{
	int i, any = 0;
	for (i = 0; i < ROCKET_MAX; ++i)
		if (rockets[i].active && rockets[i].age <= rockets[i].life) projectile_sprite(ITEM_FIREWORKS, rockets[i].x, rockets[i].y, rockets[i].z);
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
		if (h->kind == HANG_PAINTING) draw_painting(h, w, t, light);
		else {
			/* the frame's art sits in a free tile of the sheet, see tools/prepare_painting_sheet.py */
			draw_frame(h, h->held.count && h->held.item == ITEM_MAP, light);
			if (h->held.count && !draw_framed_map(h, light)) {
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
