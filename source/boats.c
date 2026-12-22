/* EntityBoat, ItemBoat, ModelBoat and RenderBoat of 1.7.10. */
#include <math.h>
#include <string.h>
#include "boats.h"
#include "blocks.h"
#include "effects.h"
#include "gameplay.h"
#include "items.h"
#include "lighting.h"
#include "mobs.h"
#include "mob_models.h"
#include "particles.h"
#include "sd_assets.h"
#include "state.h"
#include "survival.h"
#include "world.h"
#include "world_edit.h"

#define BOAT_HALF_WIDTH 0.75f
#define BOAT_HEIGHT 0.6f
#define BOAT_Y_OFFSET 0.3f /* the entity position is this far above the bottom of the hull */
#define BOAT_SEAT_EYE 1.12f /* rider's eye above the bottom of the hull */
#define BOAT_SEAT_BACK 0.4f /* the rider sits this far behind the centre */
#define BOAT_REACH 4.5f

typedef struct {
	u8 active, on_ground;
	f32 x, y, z, vx, vy, vz; /* blocks and blocks per tick */
	f32 yaw; /* heading, forward is (sin, cos) */
	f32 old_x, old_y, old_z, old_yaw; /* last tick, for drawing between ticks */
	f32 speed; /* speedMultiplier, how hard paddling pushes */
	f32 damage, hit_time, fall;
	int rock_dir;
} Boat;

static Boat boats[BOAT_MAX];
static int ridden = -1;
static f32 tick_part;
static TPLFile boat_tpl;
static GXTexObj boat_tex;

int boats_load_textures(void)
{
	if (!sd_asset_open_tpl(&boat_tpl, "boat.tpl", NULL)) return 0;
	if (TPL_GetTexture(&boat_tpl, 0, &boat_tex) < 0) return 0;
	GX_InitTexObjFilterMode(&boat_tex, GX_NEAR, GX_NEAR);
	GX_InitTexObjWrapMode(&boat_tex, GX_CLAMP, GX_CLAMP);
	return 1;
}

void boats_reset(void)
{
	memset(boats, 0, sizeof boats);
	ridden = -1;
	tick_part = 0.0f;
}

int boats_riding(void) { return ridden >= 0; }
void boats_leave(void) { ridden = -1; }

static Boat *add_boat(f32 x, f32 y, f32 z, f32 heading)
{
	int i;
	for (i = 0; i < BOAT_MAX; ++i) {
		Boat *b = &boats[i];
		if (b->active) continue;
		memset(b, 0, sizeof *b);
		b->active = 1;
		b->x = b->old_x = x;
		b->y = b->old_y = y;
		b->z = b->old_z = z;
		b->yaw = b->old_yaw = heading;
		b->speed = 0.07f;
		b->rock_dir = 1;
		return b;
	}
	return NULL;
}

static int box_blocked(f32 x, f32 bottom, f32 z, f32 hw, f32 h)
{
	const f32 e = 0.001f;
	int x0 = (int)floorf(x - hw + e), x1 = (int)floorf(x + hw - e);
	int y0 = (int)floorf(bottom + e), y1 = (int)floorf(bottom + h - e);
	int z0 = (int)floorf(z - hw + e), z1 = (int)floorf(z + hw - e);
	int ix, iy, iz;
	if (y0 < 0) return 0;
	for (ix = x0; ix <= x1; ++ix)
		for (iy = y0; iy <= y1 && iy < CHUNK_HEIGHT; ++iy)
			for (iz = z0; iz <= z1; ++iz)
				if (is_solid(block_at(ix, iy, iz)) || block_model_hits(ix, iy, iz, x, bottom, z, hw, h)) return 1;
	return 0;
}

static int water_at(int x, int y, int z)
{
	int block = block_at(x, y, z);
	return is_fluid(block) && fluid_kind(block) == FLUID_WATER;
}

/* World.isAABBInMaterial over one slice of the hull: a source block counts as full. */
static int slice_in_water(const Boat *b, f32 low, f32 high)
{
	int ix, iy, iz;
	for (ix = (int)floorf(b->x - BOAT_HALF_WIDTH); ix <= (int)floorf(b->x + BOAT_HALF_WIDTH); ++ix)
		for (iz = (int)floorf(b->z - BOAT_HALF_WIDTH); iz <= (int)floorf(b->z + BOAT_HALF_WIDTH); ++iz)
			for (iy = (int)floorf(low); iy <= (int)floorf(high); ++iy)
				if (water_at(ix, iy, iz) && (f32)iy + fluid_amount(block_at(ix, iy, iz)) / 8.0f >= low) return 1;
	return 0;
}

/* Planks and sticks, not the boat: hitting land fast or falling too far wrecks it. */
static void wreck(int index)
{
	Boat *b = &boats[index];
	int i;
	for (i = 0; i < 3; ++i) spawn_entity_item(b->x, b->y, b->z, BLOCK_OAK_PLANKS, 1);
	for (i = 0; i < 2; ++i) spawn_entity_item(b->x, b->y, b->z, ITEM_STICK, 1);
	b->active = 0;
	if (ridden == index) boats_dismount();
}

/* Moves one axis, stopping at the first block in the way. Returns 1 when it was stopped. */
static int move_axis(Boat *b, int axis, f32 distance)
{
	f32 *at = axis == 0 ? &b->x : axis == 1 ? &b->y : &b->z;
	while (distance != 0.0f) {
		f32 step = distance > 0.4f ? 0.4f : distance < -0.4f ? -0.4f : distance, start = *at, low = 0.0f, high = 1.0f;
		int k;
		*at = start + step;
		if (!box_blocked(b->x, b->y - BOAT_Y_OFFSET, b->z, BOAT_HALF_WIDTH, BOAT_HEIGHT)) {
			distance -= step;
			continue;
		}
		for (k = 0; k < 8; ++k) {
			f32 mid = (low + high) * 0.5f;
			*at = start + step * mid;
			if (box_blocked(b->x, b->y - BOAT_Y_OFFSET, b->z, BOAT_HALF_WIDTH, BOAT_HEIGHT)) high = mid;
			else low = mid;
		}
		*at = start + step * low;
		return 1;
	}
	return 0;
}

/* Snow layers and lily pads under the hull give way. */
static void clear_path(const Boat *b)
{
	int i, l;
	for (i = 0; i < 4; ++i) {
		int x = (int)floorf(b->x + ((i % 2) - 0.5f) * 0.8f), z = (int)floorf(b->z + ((i / 2) - 0.5f) * 0.8f);
		for (l = 0; l < 2; ++l) {
			int y = (int)floorf(b->y) + l, block = block_at(x, y, z);
			if (block != BLOCK_SNOW_LAYER && block != BLOCK_LILY_PAD) continue;
			set_block(x, y, z, BLOCK_AIR);
			if (block == BLOCK_LILY_PAD) spawn_entity_item(x + 0.5f, y + 0.2f, z + 0.5f, BLOCK_LILY_PAD, 1);
		}
	}
}

static void push_apart(Boat *a, Boat *b)
{
	f32 dx = b->x - a->x, dz = b->z - a->z, d = fabsf(dx) > fabsf(dz) ? fabsf(dx) : fabsf(dz), scale;
	if (d < 0.01f || d > 2.0f * BOAT_HALF_WIDTH + 0.2f || fabsf(b->y - a->y) > BOAT_HEIGHT) return;
	d = sqrtf(d);
	scale = d > 1.0f ? 1.0f / d : 1.0f;
	dx *= scale * 0.05f / d;
	dz *= scale * 0.05f / d;
	a->vx -= dx; a->vz -= dz;
	b->vx += dx; b->vz += dz;
}

static void boat_tick(int index, f32 forward, f32 strafe)
{
	Boat *b = &boats[index];
	f32 water = 0.0f, before, now, bottom = b->y - BOAT_Y_OFFSET, fell;
	int i, stopped;
	b->old_x = b->x; b->old_y = b->y; b->old_z = b->z; b->old_yaw = b->yaw;
	if (b->hit_time > 0.0f) b->hit_time -= 1.0f;
	if (b->damage > 0.0f) b->damage -= 1.0f;
	for (i = 0; i < 5; ++i)
		if (slice_in_water(b, bottom + BOAT_HEIGHT * i / 5.0f - 0.125f, bottom + BOAT_HEIGHT * (i + 1) / 5.0f - 0.125f)) water += 0.2f;
	before = sqrtf(b->vx * b->vx + b->vz * b->vz);
	if (before > 0.2625f) {
		f32 c = cosf(b->yaw), s = sinf(b->yaw);
		for (i = 0; i < (int)(1.0f + before * 60.0f); i += 4) { /* a quarter of the vanilla spray, which the particle pool could not hold */
			f32 side = ((i >> 2) & 1) ? 0.7f : -0.7f, along = (f32)((i * 37) % 17) / 8.0f - 1.0f;
			spawn_splash(b->x + s * along * 0.8f + c * side, b->y - 0.125f, b->z + c * along * 0.8f - s * side, b->vx, b->vy, b->vz);
		}
	}
	if (water < 0.99f) b->vy += 0.04f * (water * 2.0f - 1.0f);
	else {
		if (b->vy < 0.0f) b->vy *= 0.5f;
		b->vy += 0.007f;
	}
	if (ridden == index) {
		/* paddling goes where the rider looks; sideways input swings that by up to a quarter turn */
		f32 heading = yaw + strafe * PI * 0.5f;
		b->vx += sinf(heading) * b->speed * forward * 0.05f;
		b->vz += cosf(heading) * b->speed * forward * 0.05f;
	}
	now = sqrtf(b->vx * b->vx + b->vz * b->vz);
	if (now > 0.35f) {
		b->vx *= 0.35f / now;
		b->vz *= 0.35f / now;
		now = 0.35f;
	}
	if (now > before && b->speed < 0.35f) {
		b->speed += (0.35f - b->speed) / 35.0f;
		if (b->speed > 0.35f) b->speed = 0.35f;
	} else {
		b->speed -= (b->speed - 0.07f) / 35.0f;
		if (b->speed < 0.07f) b->speed = 0.07f;
	}
	clear_path(b);
	if (b->on_ground) {
		b->vx *= 0.5f;
		b->vy *= 0.5f;
		b->vz *= 0.5f;
	}
	fell = b->y;
	b->on_ground = 0;
	if (move_axis(b, 1, b->vy)) {
		b->on_ground = b->vy < 0.0f;
		b->vy = 0.0f;
	}
	fell -= b->y;
	stopped = 0;
	if (move_axis(b, 0, b->vx)) { stopped = 1; b->vx = 0.0f; }
	if (move_axis(b, 2, b->vz)) { stopped = 1; b->vz = 0.0f; }
	if (b->on_ground) {
		if (b->fall > 3.0f) {
			if (ridden == index) hurt_player_raw(ceilf(b->fall - 3.0f));
			wreck(index);
			return;
		}
		b->fall = 0.0f;
	} else if (water > 0.0f) b->fall = 0.0f;
	else if (fell > 0.0f) b->fall += fell;
	if (stopped && before > 0.2f) {
		wreck(index);
		return;
	}
	b->vx *= 0.99f;
	b->vy *= 0.95f;
	b->vz *= 0.99f;
	{
		/* the hull turns toward the way it moves, 20 degrees a tick at most */
		f32 dx = b->x - b->old_x, dz = b->z - b->old_z;
		if (dx * dx + dz * dz > 0.001f) {
			f32 turn = fmodf(atan2f(dx, dz) - b->yaw, 2.0f * PI), most = PI / 9.0f;
			if (turn > PI) turn -= 2.0f * PI;
			if (turn < -PI) turn += 2.0f * PI;
			b->yaw += turn > most ? most : turn < -most ? -most : turn;
		}
	}
	for (i = 0; i < BOAT_MAX; ++i)
		if (i != index && boats[i].active) push_apart(b, &boats[i]);
	if (b->y < -8.0f) {
		b->active = 0;
		if (ridden == index) ridden = -1;
	}
}

static void drawn_position(const Boat *b, f32 *x, f32 *y, f32 *z, f32 *heading)
{
	f32 turn = fmodf(b->yaw - b->old_yaw, 2.0f * PI);
	if (turn > PI) turn -= 2.0f * PI;
	if (turn < -PI) turn += 2.0f * PI;
	*x = b->old_x + (b->x - b->old_x) * tick_part;
	*y = b->old_y + (b->y - b->old_y) * tick_part;
	*z = b->old_z + (b->z - b->old_z) * tick_part;
	*heading = b->old_yaw + turn * tick_part;
}

void boats_update(f32 forward, f32 strafe, f32 ticks)
{
	int i, steps;
	tick_part += ticks;
	for (steps = 0; tick_part >= 1.0f && steps < 4; ++steps, tick_part -= 1.0f)
		for (i = 0; i < BOAT_MAX; ++i) {
			Boat *b = &boats[i];
			/* a boat whose ground is not loaded waits */
			if (!b->active || !find_loaded_chunk(chunk_coordinate((int)floorf(b->x)), chunk_coordinate((int)floorf(b->z)))) continue;
			boat_tick(i, forward, strafe);
		}
	if (tick_part >= 1.0f) tick_part = 0.0f;
	if (ridden >= 0) {
		f32 x, y, z, heading;
		drawn_position(&boats[ridden], &x, &y, &z, &heading);
		player_x = x - sinf(heading) * BOAT_SEAT_BACK;
		player_y = y - BOAT_Y_OFFSET + BOAT_SEAT_EYE;
		player_z = z - cosf(heading) * BOAT_SEAT_BACK;
	}
}

void boats_dismount(void)
{
	const Boat *b;
	f32 best_x, best_y, best_z;
	int i, j;
	if (ridden < 0) return;
	b = &boats[ridden];
	ridden = -1;
	best_x = b->x;
	best_y = b->y - BOAT_Y_OFFSET + BOAT_HEIGHT;
	best_z = b->z;
	for (i = -1; i <= 1; ++i)
		for (j = -1; j <= 1; ++j) {
			int x = (int)floorf(b->x + i), y = (int)floorf(b->y), z = (int)floorf(b->z + j);
			if ((!i && !j) || box_blocked(b->x + i, b->y + 1.0f, b->z + j, 0.3f, PLAYER_HEIGHT)) continue;
			if (is_solid(block_at(x, y, z))) {
				player_teleport(b->x + i, b->y + 1.0f, b->z + j);
				return;
			}
			if (is_solid(block_at(x, y - 1, z)) || water_at(x, y - 1, z)) {
				best_x = b->x + i;
				best_y = b->y + 1.0f;
				best_z = b->z + j;
			}
		}
	player_teleport(best_x, best_y, best_z);
}

void boats_place(void)
{
	f32 dx = sinf(yaw) * cosf(pitch), dy = sinf(pitch), dz = cosf(yaw) * cosf(pitch), t;
	for (t = 0.0f; t <= 5.0f; t += 0.05f) {
		f32 x = player_x + dx * t, y = player_y + dy * t, z = player_z + dz * t;
		int bx = (int)floorf(x), by = (int)floorf(y), bz = (int)floorf(z), block = block_at(bx, by, bz);
		f32 bottom;
		if (is_fluid(block)) {
			if (y > by + fluid_amount(block) / 8.0f) continue;
		} else if (block != BLOCK_SNOW_LAYER && !is_solid(block) && !block_model_hits(bx, by, bz, x, y, z, 0.01f, 0.01f)) continue;
		if (block == BLOCK_SNOW_LAYER) --by;
		bottom = by + 1.0f;
		if (box_blocked(bx + 0.5f, bottom + 0.1f, bz + 0.5f, BOAT_HALF_WIDTH - 0.1f, BOAT_HEIGHT - 0.2f)) return;
		/* faces the nearest of the four directions the player looks */
		if (!add_boat(bx + 0.5f, bottom + BOAT_Y_OFFSET, bz + 0.5f, floorf(yaw / (PI * 0.5f) + 0.5f) * PI * 0.5f)) return;
		if (survival_active) consume_hand_item();
		return;
	}
}

/* The boat crossed by the view ray within reach and before the targeted block, or -1. The ridden one is left out. */
static int boat_under_crosshair(void)
{
	f32 origin[3] = { player_x, player_y, player_z };
	f32 dir[3] = { sinf(yaw) * cosf(pitch), sinf(pitch), cosf(yaw) * cosf(pitch) };
	f32 limit = BOAT_REACH;
	int i, k, best = -1;
	if (spectator_mode) return -1;
	if (target_valid) {
		f32 bx = target_x + 0.5f - origin[0], by = target_y + 0.5f - origin[1], bz = target_z + 0.5f - origin[2];
		f32 block_dist = sqrtf(bx * bx + by * by + bz * bz);
		if (block_dist < limit) limit = block_dist;
	}
	for (i = 0; i < BOAT_MAX; ++i) {
		const Boat *b = &boats[i];
		f32 low[3], high[3], near = 0.0f, far = limit;
		if (!b->active || i == ridden) continue;
		low[0] = b->x - BOAT_HALF_WIDTH; high[0] = b->x + BOAT_HALF_WIDTH;
		low[1] = b->y - BOAT_Y_OFFSET; high[1] = low[1] + BOAT_HEIGHT;
		low[2] = b->z - BOAT_HALF_WIDTH; high[2] = b->z + BOAT_HALF_WIDTH;
		for (k = 0; k < 3; ++k) {
			f32 a = (low[k] - origin[k]) / (fabsf(dir[k]) < 1.0e-6f ? 1.0e-6f : dir[k]);
			f32 c = (high[k] - origin[k]) / (fabsf(dir[k]) < 1.0e-6f ? 1.0e-6f : dir[k]);
			if (a > c) { f32 swap = a; a = c; c = swap; }
			if (a > near) near = a;
			if (c < far) far = c;
		}
		if (near <= far) {
			best = i;
			limit = near;
		}
	}
	return best;
}

int boats_in_view(void)
{
	return boat_under_crosshair() >= 0;
}

void boats_attack_view(void)
{
	int index = boat_under_crosshair(), instant = !survival_active;
	const ItemDef *def = item_def(hand_item());
	Boat *b;
	if (index < 0) return;
	b = &boats[index];
	b->rock_dir = -b->rock_dir;
	b->hit_time = 10.0f;
	b->damage += (def->attack ? (f32)def->attack : 1.0f) * effect_damage_scale() * 10.0f;
	if (!instant && b->damage <= 40.0f) return;
	if (!instant) spawn_entity_item(b->x, b->y, b->z, ITEM_BOAT, 1);
	b->active = 0;
}

int boats_use_view(void)
{
	int index = boat_under_crosshair();
	if (index < 0) return 0;
	if (ridden >= 0) return 1;
	ridden = index;
	player_flying = 0;
	return 1;
}

int boats_pack(f32 out[BOAT_MAX][4])
{
	int i, count = 0;
	for (i = 0; i < BOAT_MAX; ++i) {
		if (!boats[i].active) continue;
		out[count][0] = boats[i].x;
		out[count][1] = boats[i].y;
		out[count][2] = boats[i].z;
		out[count][3] = boats[i].yaw;
		++count;
	}
	return count;
}

void boats_unpack(const f32 in[BOAT_MAX][4], int count)
{
	int i;
	boats_reset();
	for (i = 0; i < count && i < BOAT_MAX; ++i) add_boat(in[i][0], in[i][1], in[i][2], in[i][3]);
}

/* ModelBoat: the floor and four sides, pixels, y down. */
typedef struct {
	f32 pivot[3], min[3];
	int size[3], u, v;
	f32 rx, ry;
} BoatPart;

static const BoatPart parts[5] = {
	{ { 0, 4, 0 }, { -12, -8, -3 }, { 24, 16, 4 }, 0, 8, PI * 0.5f, 0.0f },
	{ { -11, 4, 0 }, { -10, -7, -1 }, { 20, 6, 2 }, 0, 0, 0.0f, PI * 1.5f },
	{ { 11, 4, 0 }, { -10, -7, -1 }, { 20, 6, 2 }, 0, 0, 0.0f, PI * 0.5f },
	{ { 0, 4, -9 }, { -10, -7, -1 }, { 20, 6, 2 }, 0, 0, 0.0f, PI },
	{ { 0, 4, 9 }, { -10, -7, -1 }, { 20, 6, 2 }, 0, 0, 0.0f, 0.0f }
};

static void draw_boat(const Boat *b)
{
	f32 x, y, z, heading, hs, hc, roll, damage = b->damage - tick_part, hit = b->hit_time - tick_part;
	GXColor light;
	int p, c, k, face, i;
	drawn_position(b, &x, &y, &z, &heading);
	hs = sinf(heading);
	hc = cosf(heading);
	/* RenderBoat: a hit sets it rocking */
	roll = hit > 0.0f ? sinf(hit) * hit * (damage > 0.0f ? damage : 0.0f) / 10.0f * b->rock_dir * PI / 180.0f : 0.0f;
	light = light_color_at((int)floorf(x), (int)floorf(y + 0.3f), (int)floorf(z));
	GX_Begin(GX_QUADS, GX_VTXFMT6, 5 * 24);
	for (p = 0; p < 5; ++p) {
		const BoatPart *part = &parts[p];
		f32 world[8][3], centre[3] = { 0.0f, 0.0f, 0.0f };
		f32 sx = sinf(part->rx), cx = cosf(part->rx), sy = sinf(part->ry), cy = cosf(part->ry);
		for (c = 0; c < 8; ++c) {
			f32 lx = part->min[0] + ((c & 1) ? part->size[0] : 0);
			f32 ly = part->min[1] + ((c & 2) ? part->size[1] : 0);
			f32 lz = part->min[2] + ((c & 4) ? part->size[2] : 0);
			f32 y1 = ly * cx - lz * sx, z1 = ly * sx + lz * cx;
			f32 along = -(lx * cy + z1 * sy + part->pivot[0]) / 16.0f;
			f32 up = -(y1 + part->pivot[1]) / 16.0f;
			f32 side = (-lx * sy + z1 * cy + part->pivot[2]) / 16.0f;
			f32 up2 = up * cosf(roll) - side * sinf(roll);
			side = up * sinf(roll) + side * cosf(roll);
			world[c][0] = x + hs * along - hc * side;
			world[c][1] = y + up2;
			world[c][2] = z + hc * along + hs * side;
			for (k = 0; k < 3; ++k) centre[k] += world[c][k] * 0.125f;
		}
		for (face = 0; face < 6; ++face) {
			f32 uv[4][2], n[3] = { 0.0f, 0.0f, 0.0f }, length, shade;
			GXColor colour;
			for (i = 0; i < 4; ++i)
				for (k = 0; k < 3; ++k) n[k] += world[model_box_corners[face][i]][k] * 0.25f - centre[k] * 0.25f;
			length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
			shade = length > 0.0f ? (0.6f * fabsf(n[0]) + 0.8f * fabsf(n[2]) + (n[1] > 0.0f ? 1.0f : 0.5f) * fabsf(n[1])) / (fabsf(n[0]) + fabsf(n[1]) + fabsf(n[2])) : 1.0f;
			colour = shade_colour(light, shade, 0xFFFFFF);
			model_box_uv(part->u, part->v, part->size[0], part->size[1], part->size[2], face, 64.0f, 32.0f, uv);
			for (i = 0; i < 4; ++i) {
				int corner = model_box_corners[face][i];
				GX_Position3f32(world[corner][0], world[corner][1], world[corner][2]);
				GX_Color4u8(colour.r, colour.g, colour.b, colour.a);
				GX_TexCoord2f32(uv[i][0], uv[i][1]);
			}
		}
	}
	GX_End();
}

void boats_draw(void)
{
	int i, drawn = 0;
	for (i = 0; i < BOAT_MAX; ++i) {
		const Boat *b = &boats[i];
		f32 dx, dz;
		if (!b->active) continue;
		dx = b->x - player_x;
		dz = b->z - player_z;
		if (dx * dx + dz * dz > MOB_DRAW_RANGE * MOB_DRAW_RANGE) continue;
		if (!drawn) {
			setup_mob_pipeline();
			GX_LoadTexObj(&boat_tex, GX_TEXMAP0);
			drawn = 1;
		}
		draw_boat(b);
	}
	if (drawn) {
		GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
		GX_SetZCompLoc(GX_TRUE);
	}
}
