#include <math.h>
#include <string.h>
#include "fishing.h"
#include "blocks.h"
#include "gameplay.h"
#include "hand.h"
#include "items.h"
#include "lighting.h"
#include "mesh.h"
#include "mobs.h"
#include "particles.h"
#include "recipes.h"
#include "sound.h"
#include "state.h"
#include "world.h"
#include "world_edit.h"

#define HOOK_SPEED 1.5f /* blocks per tick */
#define HOOK_GRAVITY 0.04f
#define HOOK_DRAG 0.92f
#define HOOK_HEIGHT 0.25f
#define HOOK_REACH 32.0f /* the line breaks past this */
#define LINE_SEGMENTS 16

static struct {
	u8 active, stuck;
	s16 hooked; /* mob index, or -1 */
	f32 x, y, z, vx, vy, vz; /* blocks, blocks per tick; y is the underside */
	f32 owed, angle;
	int wait, approach, bite; /* ticks to a fish noticing, to it arriving, and left to reel it in */
} hook;

static u32 seed = 0x6C078965u;

static int rnd(int n)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return (int)((seed >> 8) % (u32)n);
}

static f32 rndf(void)
{
	return (f32)rnd(4096) / 4096.0f;
}

static int water_at(f32 x, f32 y, f32 z)
{
	int b = block_at((int)floorf(x), (int)floorf(y), (int)floorf(z));
	return is_fluid(b) && fluid_kind(b) == FLUID_WATER;
}

void fishing_reset(void)
{
	memset(&hook, 0, sizeof hook);
}

int fishing_active(void)
{
	return hook.active;
}

static void cast(void)
{
	fishing_reset();
	hook.active = 1;
	hook.hooked = -1;
	hook.x = player_x - cosf(yaw) * 0.16f;
	hook.y = player_y - 0.1f;
	hook.z = player_z + sinf(yaw) * 0.16f;
	hook.vx = sinf(yaw) * cosf(pitch) * HOOK_SPEED;
	hook.vy = sinf(pitch) * HOOK_SPEED;
	hook.vz = cosf(yaw) * cosf(pitch) * HOOK_SPEED;
	sound_play_bow(0.4f / (rndf() * 0.4f + 0.8f));
}

/* One entry of EntityFishHook's loot: what, how many, its weight, and the share of a tool's life that may already be used. */
typedef struct {
	u16 item;
	u8 count, weight, wear_percent;
} Loot;

static const Loot fish_loot[] = {
	{ ITEM_RAW_COD, 1, 60, 0 }, { ITEM_RAW_SALMON, 1, 25, 0 }, { ITEM_CLOWNFISH, 1, 2, 0 }, { ITEM_PUFFERFISH, 1, 13, 0 }
};
static const Loot junk_loot[] = {
	{ ITEM_LEATHER_BOOTS, 1, 10, 90 }, { ITEM_LEATHER, 1, 10, 0 }, { ITEM_BONE, 1, 10, 0 }, { ITEM_POTION, 1, 10, 0 }, { ITEM_STRING, 1, 5, 0 },
	{ ITEM_FISHING_ROD, 1, 2, 90 }, { ITEM_BOWL, 1, 10, 0 }, { ITEM_STICK, 1, 5, 0 }, { ITEM_DYE_BLACK, 10, 1, 0 }, { ITEM_ROTTEN_FLESH, 1, 10, 0 }
};
/* the bow and rod come enchanted in vanilla; there is no enchanting here */
static const Loot treasure_loot[] = {
	{ BLOCK_LILY_PAD, 1, 1, 0 }, { ITEM_NAME_TAG, 1, 1, 0 }, { ITEM_SADDLE, 1, 1, 0 }, { ITEM_BOW, 1, 1, 25 }, { ITEM_FISHING_ROD, 1, 1, 25 }, { ITEM_ENCHANTED_BOOK, 1, 1, 0 }
};

static ItemStack pick_loot(void)
{
	const Loot *table = fish_loot;
	int count = (int)(sizeof fish_loot / sizeof fish_loot[0]), total = 0, roll, i, kind = rnd(100);
	ItemStack out;
	/* one catch in twenty is treasure and one in ten junk */
	if (kind < 5) { table = treasure_loot; count = (int)(sizeof treasure_loot / sizeof treasure_loot[0]); }
	else if (kind < 15) { table = junk_loot; count = (int)(sizeof junk_loot / sizeof junk_loot[0]); }
	for (i = 0; i < count; ++i) total += table[i].weight;
	roll = rnd(total);
	for (i = 0; roll >= table[i].weight; ++i) roll -= table[i].weight;
	out.item = table[i].item;
	out.count = table[i].count;
	out.wear = 0;
	if (table[i].wear_percent) {
		int max = stack_durability(out.item), used = rnd(max * table[i].wear_percent / 100 + 1);
		out.wear = (u8)(max <= 255 ? used : used * 255 / max);
	}
	return out;
}

/* EntityFishHook.func_146034_e: what reeling in does, and what it costs the rod. */
static void reel(void)
{
	f32 dx = player_x - hook.x, dy = player_y - hook.y, dz = player_z - hook.z;
	f32 lift = sqrtf(sqrtf(dx * dx + dy * dy + dz * dz)) * 0.08f;
	int cost = 0;
	if (hook.hooked >= 0) {
		mobs_push(hook.hooked, dx * 0.1f, dy * 0.1f + lift, dz * 0.1f);
		cost = 3;
	} else if (hook.bite > 0) {
		ItemStack catch = pick_loot();
		spawn_entity_flung(hook.x, hook.y + 0.3f, hook.z, &catch, dx * 0.1f, dy * 0.1f + lift, dz * 0.1f);
		spawn_entity_xp(player_x, player_y - PLAYER_EYE_HEIGHT + 0.5f, player_z, 1 + rnd(6));
		cost = 1;
	} else if (hook.stuck) {
		cost = 2;
	}
	hook.active = 0;
	if (cost && survival_active) hand_item_damage(cost);
}

void fishing_use(void)
{
	if (hook.active) reel();
	else cast();
	hand_swing();
}

/* The wait for a fish, its approach and the bite, one tick of it. */
static void fish_tick(void)
{
	int i;
	if (hook.bite > 0) {
		--hook.bite;
		return;
	}
	if (hook.approach > 0) {
		if (--hook.approach > 0) {
			/* the wake closing in on the bobber */
			f32 a, px, pz;
			hook.angle += (rndf() - 0.5f) * 16.0f;
			a = hook.angle * 0.0174533f;
			px = hook.x + sinf(a) * (f32)hook.approach * 0.1f;
			pz = hook.z + cosf(a) * (f32)hook.approach * 0.1f;
			if (water_at(px, hook.y - 0.2f, pz)) spawn_splash(px, floorf(hook.y) + 1.0f, pz, 0.0f, 0.01f, 0.0f);
			return;
		}
		hook.vy -= 0.2f;
		hook.bite = 10 + rnd(21);
		sound_play_splash();
		for (i = 0; i < 6; ++i) {
			spawn_bubble(hook.x + rndf() - 0.5f, hook.y, hook.z + rndf() - 0.5f, 0.0f, 0.05f, 0.0f);
			spawn_splash(hook.x + rndf() * 0.6f - 0.3f, hook.y + 0.3f, hook.z + rndf() * 0.6f - 0.3f, 0.0f, 0.1f, 0.0f);
		}
		return;
	}
	if (hook.wait > 0) {
		/* without open sky over the water a fish is half as quick */
		if (light_level_at(LIGHT_SKY, (int)floorf(hook.x), (int)floorf(hook.y) + 1, (int)floorf(hook.z)) < 15 && rnd(2)) return;
		if (--hook.wait == 0) {
			hook.angle = rndf() * 360.0f;
			hook.approach = 20 + rnd(61);
		}
		return;
	}
	hook.wait = 100 + rnd(801);
}

static void tick_hook(void)
{
	f32 wet = 0.0f, nx, ny, nz, drag = HOOK_DRAG;
	if (hook.hooked >= 0) {
		if (!mobs[hook.hooked].active) hook.hooked = -1;
		else {
			hook.x = mobs[hook.hooked].x;
			hook.y = mobs[hook.hooked].y + mobs_height(hook.hooked) * 0.8f;
			hook.z = mobs[hook.hooked].z;
			return;
		}
	}
	nx = hook.x + hook.vx;
	ny = hook.y + hook.vy;
	nz = hook.z + hook.vz;
	{
		f32 a[3] = { hook.x, hook.y, hook.z }, b[3] = { nx, ny, nz }, t = 2.0f;
		int mob = mobs_segment_hit(a, b, 0.3f, -1, &t);
		if (mob >= 0) {
			hook.hooked = (s16)mob;
			return;
		}
	}
	/* a fast cast is walked along so it does not pass through a wall */
	{
		int steps = (int)(sqrtf(hook.vx * hook.vx + hook.vy * hook.vy + hook.vz * hook.vz) / 0.2f) + 1, i;
		for (i = 1; i <= steps; ++i) {
			f32 t = (f32)i / (f32)steps, sx = hook.x + hook.vx * t, sy = hook.y + hook.vy * t, sz = hook.z + hook.vz * t;
			if (!solid_at((int)floorf(sx), (int)floorf(sy), (int)floorf(sz))) continue;
			t = (f32)(i - 1) / (f32)steps;
			nx = hook.x + hook.vx * t;
			ny = hook.y + hook.vy * t;
			nz = hook.z + hook.vz * t;
			hook.stuck = !water_at(nx, ny, nz);
			hook.vx = hook.vy = hook.vz = 0.0f;
			break;
		}
	}
	if (!water_at(hook.x, hook.y, hook.z) && water_at(nx, ny, nz)) spawn_water_entry(nx, ny, nz, 0.25f, hook.vx, hook.vy, hook.vz);
	hook.x = nx;
	hook.y = ny;
	hook.z = nz;
	if (water_at(hook.x, hook.y, hook.z)) {
		f32 top = floorf(hook.y) + (water_at(hook.x, floorf(hook.y) + 1.5f, hook.z) ? 2.0f : 0.89f);
		wet = (top - hook.y) / HOOK_HEIGHT;
		wet = wet < 0.0f ? 0.0f : (wet > 1.0f ? 1.0f : wet);
		hook.stuck = 0;
	}
	/* Buoyancy balances with the bobber half under. */
	hook.vy += HOOK_GRAVITY * (wet * 2.0f - 1.0f);
	if (wet > 0.0f) {
		drag *= 0.9f;
		hook.vy *= 0.8f;
		fish_tick();
	}
	hook.vx *= drag;
	hook.vy *= drag;
	hook.vz *= drag;
}

void fishing_update(f32 ticks)
{
	f32 dx, dy, dz;
	if (!hook.active) return;
	dx = hook.x - player_x;
	dy = hook.y - player_y;
	dz = hook.z - player_z;
	if (hand_item() != ITEM_FISHING_ROD || dx * dx + dy * dy + dz * dz > HOOK_REACH * HOOK_REACH) {
		hook.active = 0;
		return;
	}
	hook.owed += ticks;
	if (hook.owed > 4.0f) hook.owed = 4.0f;
	for (; hook.owed >= 1.0f; hook.owed -= 1.0f) tick_hook();
}

static void line_vertex(f32 x, f32 y, f32 z, GXColor c)
{
	GX_Position3f32(x, y, z);
	GX_Color4u8(c.r, c.g, c.b, c.a);
}

void fishing_draw(void)
{
	GXColor light, red = { 200, 40, 30, 255 }, white = { 230, 230, 230, 255 }, black = { 0, 0, 0, 255 };
	f32 fx = sinf(yaw) * cosf(pitch), fy = sinf(pitch), fz = cosf(yaw) * cosf(pitch);
	f32 rx = -cosf(yaw), rz = sinf(yaw);
	f32 ux = -sinf(yaw) * sinf(pitch), uy = cosf(pitch), uz = -cosf(yaw) * sinf(pitch);
	f32 tx, ty, tz, w = 0.09f, mid;
	int i;
	if (!hook.active) return;
	light = light_color_at((int)floorf(hook.x), (int)floorf(hook.y + 0.3f), (int)floorf(hook.z));
	red.r = (u8)(red.r * light.r / 255); red.g = (u8)(red.g * light.g / 255); red.b = (u8)(red.b * light.b / 255);
	white.r = (u8)(white.r * light.r / 255); white.g = (u8)(white.g * light.g / 255); white.b = (u8)(white.b * light.b / 255);
	/* the tip of the rod as the first-person hand shows it */
	tx = player_x + fx * 0.8f + rx * 0.44f + ux * 0.04f;
	ty = player_y + fy * 0.8f + uy * 0.04f;
	tz = player_z + fz * 0.8f + rz * 0.44f + uz * 0.04f;
	mid = hook.y + HOOK_HEIGHT * 0.5f;
	setup_color_pipeline();
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetLineWidth(12, GX_TO_ZERO);
	GX_Begin(GX_LINES, GX_VTXFMT2, LINE_SEGMENTS * 2);
	for (i = 0; i < LINE_SEGMENTS; ++i) {
		int k;
		for (k = i; k <= i + 1; ++k) {
			f32 t = (f32)k / LINE_SEGMENTS;
			/* RenderFish: the line sags, rising as the square of the way along it */
			line_vertex(hook.x + (tx - hook.x) * t, mid + (ty - mid) * (t * t + t) * 0.5f + HOOK_HEIGHT * 0.5f * (1.0f - t), hook.z + (tz - hook.z) * t, black);
		}
	}
	GX_End();
	GX_Begin(GX_QUADS, GX_VTXFMT2, 8);
	for (i = 0; i < 2; ++i) {
		f32 y0 = hook.y + (i ? HOOK_HEIGHT * 0.5f : 0.0f), y1 = y0 + HOOK_HEIGHT * 0.5f;
		GXColor c = i ? red : white;
		line_vertex(hook.x - rx * w, y1, hook.z - rz * w, c);
		line_vertex(hook.x + rx * w, y1, hook.z + rz * w, c);
		line_vertex(hook.x + rx * w, y0, hook.z + rz * w, c);
		line_vertex(hook.x - rx * w, y0, hook.z - rz * w, c);
	}
	GX_End();
}
