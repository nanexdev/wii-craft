#include "beacon.h"
#include "blockdata.h"
#include "blocks.h"
#include "world.h"
#include "effects.h"
#include "mobs.h"
#include "mob_models.h"
#include "sd_assets.h"
#include "state.h"
#include "worldgen.h"
#include <math.h>

const u8 beacon_powers[5] = { FX_SPEED, FX_HASTE, FX_RESIST, FX_JUMP, FX_STRENGTH };
const u8 beacon_power_level[5] = { 1, 1, 2, 2, 3 };

static TPLFile beam_tpl;
static GXTexObj beam_tex;
static int beam_ready;
static f32 beacon_clock; /* ticks, for the four second beat and the beam's turning */

int beacon_payment(int item)
{
	return item == ITEM_EMERALD || item == ITEM_DIAMOND || item == ITEM_GOLD_INGOT || item == ITEM_IRON_INGOT;
}

/* Nothing that dims light stands above it: canBlockSeeTheSky */
static int sees_sky(int x, int y, int z)
{
	for (++y; y < CHUNK_HEIGHT; ++y) {
		int block = block_at(x, y, z);
		if (is_opaque(block) || is_fluid(block) || is_leaves(block)) return 0;
	}
	return 1;
}

/* Whole squares of iron, gold, diamond or emerald blocks under it, 3 by 3 and wider by 2 each level down, four at most */
static int pyramid_levels(int x, int y, int z)
{
	int level;
	for (level = 1; level <= 4 && y - level >= 0; ++level) {
		int dx, dz;
		for (dx = -level; dx <= level; ++dx)
			for (dz = -level; dz <= level; ++dz) {
				int block = block_at(x + dx, y - level, z + dz);
				if (block != BLOCK_IRON_BLOCK && block != BLOCK_GOLD_BLOCK && block != BLOCK_DIAMOND_BLOCK && block != BLOCK_EMERALD_BLOCK) return level - 1;
			}
	}
	return level - 1;
}

static void beat(TileEntity *t)
{
	f32 radius, px = player_x, py = player_y - PLAYER_EYE_HEIGHT, pz = player_z;
	int levels = sees_sky(t->x, t->y, t->z) ? pyramid_levels(t->x, t->y, t->z) : 0;
	t->cook = (u16)levels;
	if (!levels || !t->burn || t->burn >= FX_COUNT) return;
	radius = (f32)(levels * 10 + 10);
	/* the box round the block, stretched to the top of the world */
	if (px + 0.3f < t->x - radius || px - 0.3f > t->x + 1.0f + radius || pz + 0.3f < t->z - radius || pz - 0.3f > t->z + 1.0f + radius || py + 1.8f < t->y - radius) return;
	effect_add(t->burn, 180, levels >= 4 && t->burn == t->burn_max ? 1 : 0);
	if (levels >= 4 && t->burn != t->burn_max && t->burn_max && t->burn_max < FX_COUNT) effect_add(t->burn_max, 180, 0);
}

static int chunk_here(const TileEntity *t)
{
	return chunk_in_play((f32)t->x, (f32)t->z);
}

void beacon_placed(int x, int y, int z)
{
	TileEntity *t = tile_open(x, y, z, TILE_BEACON);
	if (t) beat(t);
}

void beacon_update(f32 ticks)
{
	int i, due = (int)((beacon_clock + ticks) / 80.0f) != (int)(beacon_clock / 80.0f);
	beacon_clock = fmodf(beacon_clock + ticks, 24000.0f);
	if (!due) return;
	for (i = 0; i < TILE_MAX; ++i)
		if (tiles[i].used && tiles[i].type == TILE_BEACON && chunk_here(&tiles[i])) beat(&tiles[i]);
}

static void beam_corner(f32 x, f32 y, f32 z, f32 u, f32 v, u8 alpha)
{
	world_vertex(x, y, z);
	GX_Color4u8(255, 255, 255, alpha);
	GX_TexCoord2f32(u, v);
}

/* Four walls of a column: corner n of the ring is at (cx[n], cz[n]) */
static void beam_walls(const TileEntity *t, const f32 cx[4], const f32 cz[4], f32 v0, f32 v1, u8 alpha)
{
	int i;
	GX_Begin(GX_QUADS, GX_VTXFMT6, 16);
	for (i = 0; i < 4; ++i) {
		int j = (i + 1) & 3;
		beam_corner(t->x + cx[i], t->y + 256.0f, t->z + cz[i], 1.0f, v1, alpha);
		beam_corner(t->x + cx[i], (f32)t->y, t->z + cz[i], 1.0f, v0, alpha);
		beam_corner(t->x + cx[j], (f32)t->y, t->z + cz[j], 0.0f, v0, alpha);
		beam_corner(t->x + cx[j], t->y + 256.0f, t->z + cz[j], 0.0f, v1, alpha);
	}
	GX_End();
}

/* RenderBeacon: a turning core a fifth of a block out from the middle, in a still, faint outer square */
void beacon_draw(void)
{
	static const f32 outer_x[4] = { 0.2f, 0.8f, 0.8f, 0.2f }, outer_z[4] = { 0.2f, 0.2f, 0.8f, 0.8f };
	f32 turn = beacon_clock * -0.0375f, scroll = -beacon_clock * 0.2f - floorf(-beacon_clock * 0.1f), cx[4], cz[4];
	int i, k, any = 0;
	for (i = 0; i < TILE_MAX; ++i) {
		const TileEntity *t = &tiles[i];
		f32 dx, dz;
		if (!t->used || t->type != TILE_BEACON || !t->cook) continue;
		dx = t->x - player_x;
		dz = t->z - player_z;
		if (dx * dx + dz * dz > 160.0f * 160.0f || !chunk_here(t)) continue;
		if (!beam_ready) {
			if (!sd_asset_open_tpl(&beam_tpl, "beacon_beam.tpl", NULL) || TPL_GetTexture(&beam_tpl, 0, &beam_tex) < 0) return;
			GX_InitTexObjFilterMode(&beam_tex, GX_NEAR, GX_NEAR);
			GX_InitTexObjWrapMode(&beam_tex, GX_REPEAT, GX_REPEAT);
			beam_ready = 1;
		}
		setup_mob_pipeline();
		GX_LoadTexObj(&beam_tex, GX_TEXMAP0);
		GX_SetCullMode(GX_CULL_NONE);
		any = 1;
		for (k = 0; k < 4; ++k) {
			f32 angle = turn + 0.785398f + (f32)k * 1.570796f;
			cx[k] = 0.5f + cosf(angle) * 0.2f;
			cz[k] = 0.5f + sinf(angle) * 0.2f;
		}
		GX_SetAlphaCompare(GX_GREATER, 25, GX_AOP_AND, GX_ALWAYS, 0);
		GX_SetZCompLoc(GX_FALSE);
		GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
		GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
		beam_walls(t, cx, cz, -1.0f + scroll, -1.0f + scroll + 640.0f, 255);
		GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
		GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
		GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
		beam_walls(t, outer_x, outer_z, -1.0f + scroll, -1.0f + scroll + 256.0f, 32);
	}
	if (any) {
		GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
		GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
		GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
		GX_SetZCompLoc(GX_TRUE);
	}
}
